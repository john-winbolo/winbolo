/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Map Preview 3D
 *Filename:      map_preview_3d.c
 *Purpose:
 *  See map_preview_3d.h. Hosted as the map editor's 3D
 *  view and the menu's background game are: the map as
 *  overview memory handed to scene3dViewRenderParts, the
 *  tile sheet and the skin's models synced each frame, the
 *  camera set from a free camera of its own.
 *********************************************************/

#include "map_preview_3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"

#include "../gamefront.h"
#include "frame_limit.h"
#include "map_preview_build.h"
#include "mapview.h"
#include "sdl3draw.h"
#include "tileloader.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_view.h"
#include "view3d_detail.h"
#include "scene3d/scene3d_view_parts.h"
#include "scene3d/scene3d_palette.h"
#include "scene3d_skin_host.h"

/* The tile sheet is built this many times the game's 16 pixel tile, as the
 * menu's background game builds it. */
#define PREVIEW3D_SHEET_SCALE 2
/* The most frames a new map's first picture waits for the ground and the
 * models to stop changing, once all of its ground is built, before it is
 * handed out anyway; and how many frames running they must have stayed the
 * same. */
#define PREVIEW3D_SETTLE_MAX  60
#define PREVIEW3D_SETTLED     3
/* The view builds a chunk of ground in the frame that first draws it, and
 * a whole map is every chunk at once: far too much for one frame. So the
 * preview's view builds new ground on its builder's threads, and on this
 * one for no more than this long a frame (scene3dViewSetBuildBudget), and
 * the rest in the frames after, while the host shows its flat picture.
 * With nothing else wanting the time it builds for longer and on more
 * threads (syncBuildSpeed). */
#define PREVIEW3D_BUILD_MS    6.0f
/* A still picture is drawn again only this often: the camera has not moved
 * for PREVIEW3D_STILL_MS (the view eases it for a moment after each move)
 * and the size, tiles, skin and quality are what they were. A preview sits
 * in a dialog for as long as the player reads it, and a whole map is far
 * more to draw than the game's own view ever is. */
#define PREVIEW3D_STILL_MS         1500u
#define PREVIEW3D_STILL_REDRAW_MS  500u

struct MapPreview3d {
  Scene3dView    *view;
  SDL_Renderer   *viewRenderer;
  /* The view being made on a thread of its own (makeView): its shaders and
   * pipelines take long enough to build that the whole window would stop
   * for them. madeDone is set by the thread once made holds its result. */
  SDL_Thread     *maker;
  SDL_AtomicInt   madeDone;
  Scene3dView    *made;
  SDL_GPUDevice  *makerDevice;
  SDL_Renderer   *makerRenderer;
  int             makerSamples;  /* the samples a pixel it is made for */
  bool            making;
  Uint64          makerNs;
  Scene3dSkinHost skin;
  bool            haveTiles;
  unsigned int    tilesGen;
  Uint64          lastNs;

  OverviewMap    *map;
  uint8_t        *heights;
  bool            haveHeights;
  bool            haveMap;
  bool            mapNew;      /* the view has not drawn this map yet */
  int             box[4];

  MapPreviewCam   cam;
  int             framedW, framedH;

  /* A tank on its boat at each start (mapPreview3dShowStartTanks), listed
   * as the view reads tanks; kept here because the view reads the list
   * until the next picture. */
  MapPreviewStart starts[MAX_TANKS];
  int             startCount;
  bool            startTanks;
  screenTanks     tanks;

  /* The first picture of a map: frames drawn so far while ground was still
   * being built and once it was all built, the counts of the last one to
   * tell when the ground and models have stopped coming in, and whether it
   * has been handed out. */
  int             buildFrames;
  int             settleFrames;
  int             lastChunks, lastModels, sameFrames;
  bool            ready;
  Uint64          mapGivenNs;
  float           firstMs, longestMs;
  /* For the debug log lines that time a map's first picture: when it was
   * asked for (askedNext until it is given), when its ground began to be
   * built and when all of it was, the time this thread spent drawing in the
   * frames of each, what the view had counted and made before the first,
   * and how often the counts the settling goes by changed. */
  Uint64          askedNext, askedNs;
  Uint64          buildBeganNs, settleBeganNs;
  double          buildWorkMs, settleWorkMs;
  Scene3dViewBuildCounts countsBefore;
  uint32_t        texturesBefore, buffersBefore;
  int             chunkChanges, modelChanges;
  /* What the view was last told to build for a frame and on how many
     threads (0, the number it was made with). */
  float           buildMs;
  int             buildThreads;

  bool            havePicture;
  /* The last picture and what it was drawn from, to tell a still one. */
  SDL_Texture    *lastTex;
  int             lastW, lastH;
  Scene3dFreeCam  lastCam;
  int             lastQuality;
  Scene3dDetail   lastDetail;
  bool            lastTiles;
  bool            lastBeams;
  bool            baseBeams; /* mapPreview3dShowBaseBeams */
  unsigned int    lastTilesGen;
  uint64_t        lastSkinSerial;
  bool            lastStartTanks;
  Uint64          movedNs, drawnNs;

  /* A scene held for a benchmark (mapPreview3dSetFixed): its camera,
   * quality and clock in place of the preview's own. */
  bool              fixedOn;
  MapPreview3dFixed fixed;
};

/* A device the preview's view could not be made on, so it is not tried on
 * every frame. */
static SDL_GPUDevice *s_failedDevice = NULL;

/* Whether a lobby is shown (mapPreview3dSetLobbyShown). */
static bool s_lobbyShown = false;

void mapPreview3dSetLobbyShown(bool shown) {
  s_lobbyShown = shown;
}

bool mapPreview3dCanDraw(void) {
  if (!sdl3DrawScene3dMayBeAvailable()) {
    return false;
  }
  SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
  return device != NULL && device != s_failedDevice;
}

MapPreview3d *mapPreview3dCreate(void) {
  MapPreview3d *p = calloc(1, sizeof *p);
  if (p == NULL) {
    return NULL;
  }
  mapPreviewCamInit(&p->cam);
  return p;
}

/* Waits for a view being made and gives it up. */
static void dropMaker(MapPreview3d *p) {
  if (!p->making) {
    return;
  }
  if (p->maker != NULL) {
    SDL_WaitThread(p->maker, NULL);
    p->maker = NULL;
  }
  p->making = false;
  scene3dViewDestroy(p->made);
  p->made = NULL;
}

void mapPreview3dRelease(MapPreview3d *p) {
  if (p == NULL) {
    return;
  }
  /* A view still being made is left to finish, for the next picture to
     take or mapPreview3dDestroy to give up: waiting here would stop the
     window for as long as the making would have. One already made goes. */
  if (p->making && SDL_GetAtomicInt(&p->madeDone) != 0) {
    dropMaker(p);
  }
  scene3dViewDestroy(p->view);
  p->view = NULL;
  p->viewRenderer = NULL;
  scene3dSkinHostRelease(&p->skin);
  p->haveTiles = false;
  p->lastNs = 0;
  p->havePicture = false;
  p->lastTex = NULL;
  /* The next view draws the map from the start. */
  p->mapNew = p->haveMap;
  p->ready = false;
  p->settleFrames = 0;
  p->buildFrames = 0;
  p->sameFrames = 0;
  /* The next view counts from nothing. */
  p->buildBeganNs = p->settleBeganNs = 0;
  p->buildWorkMs = p->settleWorkMs = 0.0;
  p->chunkChanges = p->modelChanges = 0;
}

void mapPreview3dDestroy(MapPreview3d *p) {
  if (p == NULL) {
    return;
  }
  mapPreview3dRelease(p);
  dropMaker(p);
  free(p->map);
  free(p->heights);
  free(p);
}

void mapPreview3dSetMap(MapPreview3d *p, const OverviewMap *map,
                        const uint8_t *heights, const int box[4]) {
  if (p == NULL || map == NULL) {
    return;
  }
  if (p->map == NULL) {
    p->map = malloc(sizeof *p->map);
  }
  if (p->heights == NULL) {
    p->heights = malloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  }
  if (p->map == NULL || p->heights == NULL) {
    p->haveMap = false;
    return;
  }
  unsigned generation = p->haveMap ? p->map->generation : 0;
  memcpy(p->map, map, sizeof *p->map);
  /* A new generation makes the view look at every square again. */
  p->map->generation = generation + 1;
  p->map->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
  p->haveHeights = heights != NULL;
  if (heights != NULL) {
    memcpy(p->heights, heights, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  } else {
    memset(p->heights, 0, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  }
  for (int i = 0; i < 4; i++) {
    p->box[i] = box != NULL ? box[i] : (i < 2 ? 0 : MAP_ARRAY_SIZE - 1);
  }
  p->haveMap = true;
  p->mapNew = true;
  p->ready = false;
  p->settleFrames = 0;
  p->buildFrames = 0;
  p->sameFrames = 0;
  p->firstMs = p->longestMs = 0.0f;
  p->mapGivenNs = SDL_GetTicksNS();
  p->askedNs = p->askedNext != 0 ? p->askedNext : p->mapGivenNs;
  p->askedNext = 0;
  p->buildBeganNs = p->settleBeganNs = 0;
  p->buildWorkMs = p->settleWorkMs = 0.0;
  p->chunkChanges = p->modelChanges = 0;
  /* A new map is seen whole, from the south, whatever was done to the last
     one's camera. */
  p->cam.moved = false;
  p->framedW = p->framedH = 0;
}

void mapPreview3dNoteAsked(MapPreview3d *p, Uint64 askedNs) {
  if (p != NULL) {
    p->askedNext = askedNs;
  }
}

/* Milliseconds since the map being drawn was asked for, for the log lines. */
static double sinceAsked(const MapPreview3d *p) {
  return (double)(SDL_GetTicksNS() - p->askedNs) / 1.0e6;
}

void mapPreview3dSetStarts(MapPreview3d *p, const MapPreviewStart *starts,
                           int count) {
  if (p == NULL) {
    return;
  }
  if (starts == NULL || count < 0) {
    count = 0;
  }
  if (count > MAX_TANKS) {
    count = MAX_TANKS;
  }
  if (count > 0) {
    memcpy(p->starts, starts, (size_t)count * sizeof(*starts));
  }
  p->startCount = count;
  mapPreviewStartTanks(p->starts, p->startCount, &p->tanks);
}

void mapPreview3dShowBaseBeams(MapPreview3d *p, bool on) {
  if (p != NULL) p->baseBeams = on;
}

/* Whether the next picture has beams over its bases: where the host asked,
   by the game's own setting; none in a held scene. */
static bool drawnBeams(const MapPreview3d *p) {
  return p->baseBeams && !p->fixedOn && gameFrontView3dHudBaseBeams;
}

void mapPreview3dShowStartTanks(MapPreview3d *p, bool on) {
  if (p != NULL) {
    p->startTanks = on;
  }
}

bool mapPreview3dHasMap(const MapPreview3d *p) {
  return p != NULL && p->haveMap;
}

MapPreviewCam *mapPreview3dCamera(MapPreview3d *p) {
  return p != NULL ? &p->cam : NULL;
}

/* Hands the view the tile sheet, for the classic-tiles ground setting, and
 * the active skin's models and colours. */
static void syncTiles(MapPreview3d *p) {
  unsigned int gen = sdl3DrawGetTilesGeneration();
  scene3dSkinHostSync(&p->skin, p->view, "map preview");
  if (p->haveTiles && p->tilesGen == gen) {
    return;
  }
  p->haveTiles = true;
  p->tilesGen = gen;
  Uint64 sheetFrom = SDL_GetTicksNS();
  SDL_Surface *sheet = tileLoaderBuildSheet(16 * PREVIEW3D_SHEET_SCALE);
  if (sheet == NULL) {
    return;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(sheet, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(sheet);
  if (rgba == NULL) {
    return;
  }
  uint8_t *pixels = SDL_malloc((size_t)rgba->w * (size_t)rgba->h * 4);
  if (pixels != NULL) {
    for (int y = 0; y < rgba->h; y++) {
      SDL_memcpy(pixels + (size_t)y * (size_t)rgba->w * 4,
                 (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                 (size_t)rgba->w * 4);
    }
    mapViewInit();
    scene3dViewSetTileSheet(p->view, pixels, rgba->w, rgba->h, mapViewPosX,
                            mapViewPosY, PREVIEW3D_SHEET_SCALE);
    SDL_free(pixels);
  }
  SDL_DestroySurface(rgba);
  /* A texture made for the view, and its ground let go of to be built
     again on the new sheet. */
  SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
               "map preview 3D: the tile sheet made and handed to the view in "
               "%.1f ms, %.1f ms after the map was asked for",
               (double)(SDL_GetTicksNS() - sheetFrom) / 1.0e6, sinceAsked(p));
}

static int SDLCALL makerMain(void *data) {
  MapPreview3d *p = (MapPreview3d *)data;
  p->made = scene3dViewCreateSamples(p->makerDevice, p->makerRenderer,
                                     p->makerSamples);
  SDL_SetAtomicInt(&p->madeDone, 1);
  return 0;
}

/* Starts making a view for renderer on a thread of its own; made here and
 * now where no thread can be had. */
static int wantedSamples(const MapPreview3d *p);

static void startMaker(MapPreview3d *p, SDL_Renderer *renderer) {
  p->makerSamples = wantedSamples(p);
  p->makerDevice = sdl3DrawGetGpuDevice();
  p->makerRenderer = renderer;
  p->made = NULL;
  p->makerNs = SDL_GetTicksNS();
  SDL_SetAtomicInt(&p->madeDone, 0);
  p->making = true;
  SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
               "map preview 3D: a view being made on its own thread, %.1f ms "
               "after the map was asked for",
               sinceAsked(p));
  p->maker = SDL_CreateThread(makerMain, "map preview 3D", p);
  if (p->maker == NULL) {
    makerMain(p);
  }
}

/* Takes the view the maker made, once it is done: true when there is one,
 * made for this renderer on the window's device as it is now. */
static bool takeMade(MapPreview3d *p, SDL_Renderer *renderer) {
  if (SDL_GetAtomicInt(&p->madeDone) == 0) {
    return false;
  }
  if (p->maker != NULL) {
    SDL_WaitThread(p->maker, NULL);
    p->maker = NULL;
  }
  p->making = false;
  Scene3dView *view = p->made;
  p->made = NULL;
  if (view == NULL) {
    s_failedDevice = p->makerDevice;
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "map preview: the 3D view could not be made on this device");
    return false;
  }
  if (p->makerRenderer != renderer || p->makerDevice != sdl3DrawGetGpuDevice()) {
    /* Made for a window that has since gone. */
    scene3dViewDestroy(view);
    return false;
  }
  mapPreview3dRelease(p);
  p->view = view;
  p->viewRenderer = renderer;
  SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
               "map preview 3D: view made on its own thread in %.1f ms",
               (double)(SDL_GetTicksNS() - p->makerNs) / 1.0e6);
  return true;
}

/* Makes the view on the window's GPU device, once per renderer. Its shaders
 * and pipelines take long enough to build that the whole window would stop
 * for them, so it is made on a thread of its own, as SDL's GPU device
 * allows, and until it is there no picture is drawn: the host shows its
 * flat one. True once there is a view to draw with. */
static bool makeView(MapPreview3d *p, SDL_Renderer *renderer) {
  if (p->view != NULL && p->viewRenderer == renderer) {
    return true;
  }
  if (!p->making) {
    if (!mapPreview3dCanDraw()) {
      return false;
    }
    startMaker(p, renderer);
  }
  if (!takeMade(p, renderer)) {
    return false;
  }
  scene3dSkinHostForget(&p->skin);
  scene3dViewSetFocusFirst(p->view, true);
  scene3dViewSetOffTank(p->view, true);
  scene3dViewSetShake(p->view, false);
  /* Clouds and birds would only hide the map a preview is for. */
  scene3dViewSetClouds(p->view, false);
  scene3dViewSetBirds(p->view, false);
  scene3dViewSetHurtSmoke(p->view, false);
  scene3dViewSetBaseBeamsMap(p->view, true);
  scene3dViewSetMarkedPlayer(p->view, SCENE3D_VIEW_MARK_NONE);
  scene3dViewSetHoverSquare(p->view, -1, -1);
  scene3dViewSetBuildBudget(p->view, PREVIEW3D_BUILD_MS);
  p->buildMs = PREVIEW3D_BUILD_MS;
  p->buildThreads = 0;
  /* The ring of sea the game mines round the map's edge, as the flat
     preview darkens it: marked on the squares, which the drawer shows in
     the picture at no cost but a copy of the marks, where a mine on each of
     its nineteen thousand squares would take seconds to build. */
  {
    static uint8_t ring[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
    static bool haveRing = false;
    if (!haveRing) {
      mapPreviewEdgeMineMarks(ring, (uint8_t)SCENE3D_VIEW_SQUARE_MINED);
      haveRing = true;
    }
    scene3dViewSetSquareMarks(p->view, ring);
  }
  /* The tanks on the starts belong to nobody, so every one is drawn in the
     same plain colour rather than an ally's. */
  {
    static const uint8_t olive[4] = {SCENE3D_PAL_TANK_OLIVE, 255};
    uint8_t colours[MAX_TANKS][4];
    for (int i = 0; i < MAX_TANKS; i++) {
      memcpy(colours[i], olive, 4);
    }
    scene3dViewSetPlayerColours(p->view, (const uint8_t(*)[4])colours,
                                MAX_TANKS);
  }
  p->mapNew = p->haveMap;
  return true;
}

/* The player's quality, held to high: ultra's chimney smoke and lights from
   blasts are for a game, and a preview may sit beside one. */
static int previewQuality(void) {
  int q = gameFrontView3dQuality;
  if (q < SCENE3D_VIEW_QUALITY_LOW) q = SCENE3D_VIEW_QUALITY_LOW;
  if (q > SCENE3D_VIEW_QUALITY_HIGH) q = SCENE3D_VIEW_QUALITY_HIGH;
  return q;
}

/* The quality the next picture is drawn at: a held scene's own, any of the
   four, or the preview's. */
static int drawnQuality(const MapPreview3d *p) {
  if (!p->fixedOn) {
    return previewQuality();
  }
  int q = p->fixed.quality;
  if (q < SCENE3D_VIEW_QUALITY_LOW) q = SCENE3D_VIEW_QUALITY_LOW;
  if (q > SCENE3D_VIEW_QUALITY_ULTRA) q = SCENE3D_VIEW_QUALITY_ULTRA;
  return q;
}

/* The values the next picture is drawn with in place of its quality's, when
   there are any: a held scene's own, or else the player's Custom ones held
   to high's, as the quality is. */
static bool drawnDetail(const MapPreview3d *p, Scene3dDetail *out) {
  if (p->fixedOn) {
    if (!p->fixed.detailOn) return false;
    *out = p->fixed.detail;
    return true;
  }
  if (gameFrontView3dQuality < VIEW3D_QUALITY_CUSTOM) return false;
  Scene3dDetail high;
  gameFrontView3dDetailInEffect(out);
  scene3dDetailPreset(SCENE3D_PRESET_HIGH, &high);
  scene3dDetailCap(out, &high);
  return true;
}

/* The samples a pixel the view is made for: a held scene's own, its values'
   or its level's, or the four every other preview is drawn with (high's,
   which a preview is held to). */
#define PREVIEW3D_SAMPLES 4
static int wantedSamples(const MapPreview3d *p) {
  if (!p->fixedOn) return PREVIEW3D_SAMPLES;
  if (p->fixed.detailOn) return p->fixed.detail.samples;
  Scene3dDetail level;
  scene3dDetailPreset(p->fixed.quality - SCENE3D_VIEW_QUALITY_LOW, &level);
  return level.samples;
}

int mapPreview3dSamples(const MapPreview3d *p) {
  return p != NULL && p->view != NULL ? scene3dViewSamples(p->view) : 0;
}

void mapPreview3dSetFixed(MapPreview3d *p, const MapPreview3dFixed *fixed) {
  if (p == NULL) {
    return;
  }
  p->fixedOn = fixed != NULL;
  if (fixed != NULL) {
    p->fixed = *fixed;
  }
}

void mapPreview3dFrameStats(const MapPreview3d *p, float *cpuMs,
                            uint32_t *triangles, int *draws) {
  Scene3dGpuStats stats;
  memset(&stats, 0, sizeof stats);
  float ms = 0.0f;
  if (p != NULL && p->view != NULL) {
    scene3dViewStats(p->view, &ms, NULL, NULL);
    scene3dViewGpuStats(p->view, &stats);
  }
  if (cpuMs != NULL) *cpuMs = ms;
  if (triangles != NULL) *triangles = stats.triangles;
  if (draws != NULL) *draws = stats.draws;
}

/* The refresh rate of the display renderer's window is on, in Hz; 60 where
 * it is not known (framePacingRefreshHz). */
static double refreshHzOf(SDL_Renderer *renderer) {
  return framePacingRefreshHz(
      frameLimitWindowRefreshHz(SDL_GetRenderWindow(renderer)));
}

/* While a new map's ground is built and no game or Log Viewer session runs
 * (frameLimitIsEntered), the builder's threads have the machine's cores to
 * themselves but one (mapPreviewBuildThreads); and where no lobby is shown
 * either, only the menu, which has little else to draw, this thread builds
 * for most of a frame at the display's refresh rate
 * (mapPreviewBuildBudgetMs). Otherwise, once the ground is built, and for a
 * held scene, the view builds as it was made to. */
static void syncBuildSpeed(MapPreview3d *p, SDL_Renderer *renderer) {
  bool building = !p->ready && !p->fixedOn && !frameLimitIsEntered();
  int threads =
      building ? mapPreviewBuildThreads(SDL_GetNumLogicalCPUCores()) : 0;
  float ms = building && !s_lobbyShown
                 ? mapPreviewBuildBudgetMs(refreshHzOf(renderer),
                                           PREVIEW3D_BUILD_MS)
                 : PREVIEW3D_BUILD_MS;
  if (threads != p->buildThreads) {
    scene3dViewSetBuildThreads(p->view, threads);
    p->buildThreads = threads;
  }
  if (ms != p->buildMs) {
    scene3dViewSetBuildBudget(p->view, ms);
    p->buildMs = ms;
  }
}

SDL_Texture *mapPreview3dRender(MapPreview3d *p, SDL_Renderer *renderer,
                                int w, int h) {
  if (p != NULL && p->view != NULL &&
      scene3dViewSamplesAsked(p->view) != wantedSamples(p)) {
    /* The anti-aliasing is fixed when a view is made: another is made. */
    mapPreview3dRelease(p);
  }
  if (p == NULL || renderer == NULL || !p->haveMap || w < 1 || h < 1 ||
      !makeView(p, renderer)) {
    return NULL;
  }
  Scene3dDetail detail;
  bool haveDetail = drawnDetail(p, &detail);
  if (!haveDetail) {
    memset(&detail, 0, sizeof detail);
  }
  if (p->mapNew) {
    /* Nothing built for another map is kept. */
    Uint64 resetFrom = SDL_GetTicksNS();
    scene3dViewReset(p->view);
    scene3dViewSetOffTank(p->view, true);
    p->mapNew = false;
    p->lastNs = 0;
    /* The reset waits for any chunk of the last map still being built on
       the ground builder's threads. */
    SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                 "map preview 3D: the last map's ground let go of in %.1f ms, "
                 "%.1f ms after the map was asked for",
                 (double)(SDL_GetTicksNS() - resetFrom) / 1.0e6,
                 sinceAsked(p));
  }
  if (!p->fixedOn && (w != p->framedW || h != p->framedH)) {
    mapPreviewCamFrame(&p->cam, p->box[0], p->box[1], p->box[2], p->box[3],
                       (float)w, (float)h);
    p->framedW = w;
    p->framedH = h;
  }
  syncTiles(p);
  syncBuildSpeed(p, renderer);

  Uint64 now = SDL_GetTicksNS();
  if (!p->fixedOn && p->ready && p->lastTex != NULL) {
    bool same = w == p->lastW && h == p->lastH &&
                memcmp(&p->cam.cam, &p->lastCam, sizeof p->lastCam) == 0 &&
                drawnQuality(p) == p->lastQuality &&
                scene3dDetailSame(&detail, &p->lastDetail) &&
                gameFrontView3dTiles == p->lastTiles &&
                drawnBeams(p) == p->lastBeams &&
                p->tilesGen == p->lastTilesGen &&
                p->skin.serial == p->lastSkinSerial &&
                p->startTanks == p->lastStartTanks;
    if (!same) {
      p->movedNs = now;
    } else if (now - p->movedNs > (Uint64)PREVIEW3D_STILL_MS * 1000000u &&
               now - p->drawnNs < (Uint64)PREVIEW3D_STILL_REDRAW_MS * 1000000u) {
      return p->lastTex;
    }
  }
  float dt = (p->lastNs == 0) ? 0.0f : (float)(now - p->lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  p->lastNs = now;
  /* A held scene: the host's camera, time and step, painted ground and the
     clouds, the same whatever the player has chosen. */
  const Scene3dFreeCam *cam = p->fixedOn ? &p->fixed.cam : &p->cam.cam;
  if (p->fixedOn) {
    dt = p->fixed.dt;
  }
  scene3dViewSetClouds(p->view, p->fixedOn);
  scene3dViewSetClock(p->view, p->fixedOn ? p->fixed.clock : 0.0f);

  scene3dViewSetGroundTiles(p->view, p->fixedOn ? false : gameFrontView3dTiles);
  scene3dViewSetWind(p->view, p->fixedOn || gameFrontView3dWind);
  scene3dViewSetBaseBeams(p->view, drawnBeams(p));
  scene3dViewSetQuality(p->view, drawnQuality(p));
  if (haveDetail) {
    scene3dViewSetDetail(p->view, &detail);
  }
  scene3dViewSetSlide(p->view, cam->slide);
  scene3dViewSetZoom(p->view, cam->zoom);
  /* A held scene keeps the rig's own lens, as its host framed it. */
  scene3dViewHoldFov(p->view, p->fixedOn ? 0.0f : mapPreviewCamFov());
  scene3dViewSetFocus(p->view, cam->x, cam->y, cam->heading);

  Scene3dViewParts parts;
  memset(&parts, 0, sizeof parts);
  parts.map = p->map;
  parts.heights = p->haveHeights ? p->heights : NULL;
  parts.tanks = !p->fixedOn && p->startTanks && p->startCount > 0
                    ? &p->tanks : NULL;
  if (!p->ready && p->buildBeganNs == 0) {
    /* The first frame of a new map's ground: what the view had counted and
       made before it, for the line that says what the build took. */
    Scene3dGpuStats made;
    scene3dViewBuildCounts(p->view, &p->countsBefore);
    scene3dViewGpuStats(p->view, &made);
    p->texturesBefore = made.texturesMade;
    p->buffersBefore = made.buffersMade;
    p->buildBeganNs = SDL_GetTicksNS();
  }
  Uint64 began = SDL_GetTicksNS();
  SDL_Texture *tex = scene3dViewRenderParts(p->view, &parts, w, h, dt);
  float frameMs = (float)(SDL_GetTicksNS() - began) / 1.0e6f;
  if (tex == NULL) {
    if (scene3dViewLost(p->view)) {
      /* Its GPU device is lost: let go of the view, and the device is not
         tried again, as one the view could not be made on. */
      SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                  "map preview: the 3D view's GPU device was lost");
      s_failedDevice = sdl3DrawGetGpuDevice();
      mapPreview3dRelease(p);
    }
    return NULL;
  }
  p->havePicture = true;
  if (!p->ready) {
    /* Handed out once the ground in the picture is all built and some
       frames running drew the same ground and models: what the frames
       before built is all there. */
    int chunks = 0, models = 0;
    scene3dViewStats(p->view, NULL, &chunks, &models);
    if (frameMs > p->longestMs) p->longestMs = frameMs;
    int waiting = scene3dViewChunksWaiting(p->view);
    if (p->buildFrames == 0 && p->settleFrames == 0) {
      SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                   "map preview 3D: ground build begun, %d chunks in the "
                   "picture left waiting by the first frame (%.1f ms), "
                   "built for %.1f ms a frame here and on %d builder's "
                   "threads; %.1f ms after the map was asked for",
                   waiting, (double)frameMs, (double)p->buildMs,
                   scene3dViewBuildThreads(p->view), sinceAsked(p));
    }
    if (waiting > 0) {
      p->buildFrames++;
      p->buildWorkMs += frameMs;
      p->sameFrames = 0;
      p->lastChunks = chunks;
      p->lastModels = models;
      return NULL;
    }
    if (p->settleFrames == 0) {
      /* All of the ground in the picture is built: the wall time against
         the time this thread spent drawing, and where the chunks were
         built, from the view's counts since the build began. */
      Scene3dViewBuildCounts counts;
      Scene3dGpuStats made;
      scene3dViewBuildCounts(p->view, &counts);
      scene3dViewGpuStats(p->view, &made);
      Uint64 nowNs = SDL_GetTicksNS();
      double wallMs = (double)(nowNs - p->buildBeganNs) / 1.0e6;
      p->settleBeganNs = nowNs;
      SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                   "map preview 3D: ground built over %d frames in %.1f ms "
                   "(%.1f frames a second), %.1f ms of it drawing on this "
                   "thread; %u chunks built here in %.1f ms, %u taken from "
                   "the builder's threads with %.1f ms of uploads; %d models, "
                   "%u textures and %u buffers made; %.1f ms after the map "
                   "was asked for",
                   p->buildFrames + 1, wallMs,
                   wallMs > 0.0 ? (double)(p->buildFrames + 1) * 1000.0 / wallMs
                                : 0.0,
                   p->buildWorkMs + (double)frameMs,
                   counts.builtHere - p->countsBefore.builtHere,
                   (double)(counts.builtHereNs - p->countsBefore.builtHereNs) /
                       1.0e6,
                   counts.takenFromThreads - p->countsBefore.takenFromThreads,
                   (double)(counts.takenNs - p->countsBefore.takenNs) / 1.0e6,
                   counts.models - p->countsBefore.models,
                   made.texturesMade - p->texturesBefore,
                   made.buffersMade - p->buffersBefore, sinceAsked(p));
    } else {
      p->settleWorkMs += frameMs;
    }
    p->settleFrames++;
    if (p->settleFrames > 1 && chunks != p->lastChunks) p->chunkChanges++;
    if (p->settleFrames > 1 && models != p->lastModels) p->modelChanges++;
    if (p->settleFrames > 1 && chunks == p->lastChunks &&
        models == p->lastModels) {
      p->sameFrames++;
    } else {
      p->sameFrames = 0;
    }
    p->lastChunks = chunks;
    p->lastModels = models;
    if (p->sameFrames >= PREVIEW3D_SETTLED ||
        p->settleFrames >= PREVIEW3D_SETTLE_MAX) {
      p->ready = true;
      p->movedNs = now;
      p->firstMs = (float)(SDL_GetTicksNS() - p->mapGivenNs) / 1.0e6f;
      SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                   "map preview 3D: settled over %d frames after the ground "
                   "was built, in %.1f ms (%.1f ms of it drawing), ended by "
                   "%s; the chunks drawn changed %d times and the models "
                   "drawn %d times, %d chunks and %d models in the last; "
                   "%.1f ms after the map was asked for",
                   p->settleFrames - 1,
                   (double)(SDL_GetTicksNS() - p->settleBeganNs) / 1.0e6,
                   p->settleWorkMs + (double)frameMs,
                   p->sameFrames >= PREVIEW3D_SETTLED
                       ? "the counts staying the same"
                       : "the most frames it waits",
                   p->chunkChanges, p->modelChanges, chunks, models,
                   sinceAsked(p));
      SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
                   "map preview 3D: first picture %d x %d after %.1f ms over "
                   "%d frames, longest frame %.1f ms, %d chunks, %d models",
                   w, h, (double)p->firstMs, p->buildFrames + p->settleFrames,
                   (double)p->longestMs, chunks, models);
    } else {
      return NULL;
    }
  }
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  p->lastTex = tex;
  p->lastW = w;
  p->lastH = h;
  p->lastCam = p->cam.cam;
  p->lastQuality = drawnQuality(p);
  p->lastDetail = detail;
  p->lastTiles = gameFrontView3dTiles;
  p->lastBeams = drawnBeams(p);
  p->lastTilesGen = p->tilesGen;
  p->lastSkinSerial = p->skin.serial;
  p->lastStartTanks = p->startTanks;
  p->drawnNs = now;
  return tex;
}

bool mapPreview3dDragGround(MapPreview3d *p, float ax, float ay, float bx,
                            float by) {
  if (p == NULL || p->view == NULL || !p->havePicture) {
    return false;
  }
  float fx = 0.0f, fy = 0.0f, tx = 0.0f, ty = 0.0f;
  if (!scene3dViewPickPoint(p->view, ax, ay, &fx, &fy) ||
      !scene3dViewPickPoint(p->view, bx, by, &tx, &ty)) {
    return false;
  }
  Scene3dFreeCamRules rules;
  mapPreviewCamRules(&rules);
  scene3dFreeCamMoveBy(&p->cam.cam, &rules, fx, fy, tx, ty);
  p->cam.moved = true;
  return true;
}

bool mapPreview3dProject(const MapPreview3d *p, float mapX, float mapY,
                         float lift, float *sx, float *sy) {
  if (p == NULL || p->view == NULL || !p->havePicture) {
    return false;
  }
  return scene3dViewProject(p->view, mapX, mapY, lift, sx, sy);
}

bool mapPreview3dPick(const MapPreview3d *p, float px, float py, int *mapX,
                      int *mapY) {
  if (p == NULL || p->view == NULL || !p->havePicture) {
    return false;
  }
  return scene3dViewPickSquare(p->view, px, py, mapX, mapY);
}

void mapPreview3dFirstPictureMs(const MapPreview3d *p, float *totalMs,
                                float *longestFrameMs) {
  if (totalMs != NULL) *totalMs = p != NULL ? p->firstMs : 0.0f;
  if (longestFrameMs != NULL) *longestFrameMs = p != NULL ? p->longestMs : 0.0f;
}
