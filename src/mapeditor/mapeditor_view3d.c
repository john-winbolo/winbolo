/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor 3D View
 *Filename:      mapeditor_view3d.c
 *Purpose:
 *  See mapeditor_view3d.h. The map is turned into the
 *  overview memory the 3D view reads, every square live,
 *  and drawn through scene3dViewRenderParts with no tanks,
 *  builders or shells. After an edit only the squares the
 *  editor names are read again, and the view builds only
 *  the ground that reads them.
 *********************************************************/

#include "mapeditor_view3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"
#include "pillbox.h"
#include "bases.h"
#include "screencalc.h"
#include "tilenum.h"
#include "../gui/tiles.h"
#include "../gui/sdl3/sprite_positions.h"
#include "../gui/sdl3/tileloader.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#include "../gui/sdl3/scene3d/scene3d_view_parts.h"

/* From sdl3draw.h: moves when the skin changes the tiles. */
extern unsigned int sdl3DrawGetTilesGeneration(void);

/* The tile sheet is built this many times the game's 16 pixel tile, so the
 * ground holds up with the camera close to it. */
#define ME3D_SHEET_SCALE    4
#define ME3D_DEFAULT_SLIDE  0.30f
/* Radians per pixel of a right drag. */
#define ME3D_TURN_RATE      0.008f
#define ME3D_SLIDE_STEP     0.08f
#define ME3D_ZOOM_STEP      1.15f
#define ME3D_TWO_PI         6.2831853f
/* Of the slide, per pixel of a right drag up or down the pane. */
#define ME3D_TILT_RATE      0.004f

static Scene3dView   *s_view = NULL;
static SDL_Renderer  *s_viewRenderer = NULL;
static SDL_GPUDevice *s_failedDevice = NULL;
static const char    *s_reason = "The 3D view needs the GPU renderer.";

static bool          s_haveTiles = false;
static unsigned int  s_tilesGen = 0;
static Uint64        s_lastNs = 0;

static OverviewMap  *s_map = NULL;
static uint8_t      *s_heights = NULL;
static bool          s_mapDirty = true;
static const void   *s_lastMap = NULL;
/* The squares changed since the last draw, when the whole map is not to be
 * read again. */
static bool          s_haveChanged = false;
static int           s_changedX0, s_changedY0, s_changedX1, s_changedY1;

/* The squares to outline on the ground, kept until the view is drawn. */
static uint8_t       s_outline[SCENE3D_VIEW_OUTLINED_MAX][2];
static int           s_outlineCount = 0;

static float s_slide = ME3D_DEFAULT_SLIDE;
static float s_zoom = 1.0f;
static float s_focusX = (float)MAP_ARRAY_SIZE * 0.5f;
static float s_focusY = (float)MAP_ARRAY_SIZE * 0.5f;
static float s_heading = 0.0f;

/* The size of the last picture, for panning about its middle. */
static bool  s_havePicture = false;
static float s_pictureW = 0.0f, s_pictureH = 0.0f;

bool meView3dAvailable(SDL_Renderer *renderer) {
  SDL_GPUDevice *device = renderer != NULL ? SDL_GetGPURendererDevice(renderer)
                                           : NULL;
  if (device == NULL) {
    s_reason = "The 3D view needs the GPU renderer, which could not be "
               "started here or was turned off with WINBOLO_GPU_RENDERER=0.";
    return false;
  }
  if (device == s_failedDevice) {
    s_reason = "The 3D view could not be started on this graphics device.";
    return false;
  }
  return true;
}

const char *meView3dUnavailableReason(void) {
  return s_reason;
}

void meView3dMapChanged(void) {
  s_mapDirty = true;
}

void meView3dSquaresChanged(int x0, int y0, int x1, int y1) {
  if (x1 < x0 || y1 < y0) {
    return;
  }
  if (!s_haveChanged) {
    s_haveChanged = true;
    s_changedX0 = x0;
    s_changedY0 = y0;
    s_changedX1 = x1;
    s_changedY1 = y1;
    return;
  }
  if (x0 < s_changedX0) s_changedX0 = x0;
  if (y0 < s_changedY0) s_changedY0 = y0;
  if (x1 > s_changedX1) s_changedX1 = x1;
  if (y1 > s_changedY1) s_changedY1 = y1;
}

void meView3dSetOutline(const uint8_t *squares, int count) {
  if (squares == NULL || count < 0) count = 0;
  if (count > SCENE3D_VIEW_OUTLINED_MAX) count = SCENE3D_VIEW_OUTLINED_MAX;
  if (count > 0) memcpy(s_outline, squares, (size_t)count * 2);
  s_outlineCount = count;
}

void meView3dFocusSquare(int *tileX, int *tileY) {
  int x = (int)s_focusX, y = (int)s_focusY;
  if (x > MAP_ARRAY_SIZE - 1) x = MAP_ARRAY_SIZE - 1;
  if (y > MAP_ARRAY_SIZE - 1) y = MAP_ARRAY_SIZE - 1;
  if (tileX != NULL) *tileX = x;
  if (tileY != NULL) *tileY = y;
}

void meView3dResetCamera(int tileX, int tileY) {
  if (tileX < 0) tileX = 0;
  if (tileY < 0) tileY = 0;
  if (tileX > MAP_ARRAY_SIZE - 1) tileX = MAP_ARRAY_SIZE - 1;
  if (tileY > MAP_ARRAY_SIZE - 1) tileY = MAP_ARRAY_SIZE - 1;
  s_focusX = (float)tileX + 0.5f;
  s_focusY = (float)tileY + 0.5f;
  s_heading = 0.0f;
  s_slide = ME3D_DEFAULT_SLIDE;
  s_zoom = 1.0f;
}

void meView3dShutdown(void) {
  scene3dViewDestroy(s_view);
  s_view = NULL;
  s_viewRenderer = NULL;
  s_haveTiles = false;
  s_havePicture = false;
  free(s_map);
  s_map = NULL;
  free(s_heights);
  s_heights = NULL;
  s_mapDirty = true;
  s_haveChanged = false;
  s_lastMap = NULL;
  s_lastNs = 0;
}

void meView3dPointer(float dx, float dy, bool slide, bool turn) {
  if (turn) {
    /* The ground goes the way the pointer does, and a drag up looks more
       nearly straight down. */
    s_heading = fmodf(s_heading - dx * ME3D_TURN_RATE, ME3D_TWO_PI);
    if (s_heading < 0.0f) s_heading += ME3D_TWO_PI;
    s_slide -= dy * ME3D_TILT_RATE;
    if (s_slide < 0.0f) s_slide = 0.0f;
    if (s_slide > 1.0f) s_slide = 1.0f;
    return;
  }
  if (!slide || s_view == NULL || !s_havePicture) {
    return;
  }
  /* The point of the ground under the picture's middle is moved to where the
     pointer took it, which keeps the ground under the pointer. */
  float cx = s_pictureW * 0.5f, cy = s_pictureH * 0.5f;
  float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
  if (!scene3dViewPickPoint(s_view, cx, cy, &ax, &ay) ||
      !scene3dViewPickPoint(s_view, cx + dx, cy + dy, &bx, &by)) {
    return;
  }
  /* One step is held to a few squares, so a pixel near the horizon cannot
     throw the camera across the map. */
  float mx = ax - bx, my = ay - by;
  float len = sqrtf(mx * mx + my * my);
  float most = 8.0f * (s_zoom > 1.0f ? s_zoom : 1.0f);
  if (len > most) {
    mx *= most / len;
    my *= most / len;
  }
  s_focusX += mx;
  s_focusY += my;
  if (s_focusX < 0.0f) s_focusX = 0.0f;
  if (s_focusY < 0.0f) s_focusY = 0.0f;
  if (s_focusX > (float)MAP_ARRAY_SIZE) s_focusX = (float)MAP_ARRAY_SIZE;
  if (s_focusY > (float)MAP_ARRAY_SIZE) s_focusY = (float)MAP_ARRAY_SIZE;
}

void meView3dWheel(float amount, bool tilt) {
  if (amount == 0.0f) {
    return;
  }
  if (!tilt) {
    s_zoom *= amount > 0.0f ? 1.0f / ME3D_ZOOM_STEP : ME3D_ZOOM_STEP;
    if (s_zoom < SCENE3D_VIEW_ZOOM_MIN) s_zoom = SCENE3D_VIEW_ZOOM_MIN;
    if (s_zoom > SCENE3D_VIEW_ZOOM_MAX) s_zoom = SCENE3D_VIEW_ZOOM_MAX;
  } else {
    s_slide -= amount * ME3D_SLIDE_STEP;
    if (s_slide < 0.0f) s_slide = 0.0f;
    if (s_slide > 1.0f) s_slide = 1.0f;
  }
}

bool meView3dPickSquare(float px, float py, int *tileX, int *tileY) {
  int mx = 0, my = 0;
  if (s_view == NULL || !s_havePicture ||
      !scene3dViewPickSquare(s_view, px, py, &mx, &my)) {
    return false;
  }
  if (tileX != NULL) *tileX = mx;
  if (tileY != NULL) *tileY = my;
  return true;
}

/* A neighbour's terrain for the shape of a square: a base is road and a mine
 * is the ground under it. */
static BYTE neighbourTerrain(map *mp, bases *bs, BYTE nx, BYTE ny) {
  if (basesExistPos(bs, nx, ny)) return ROAD;
  BYTE t = (*mp)->mapItem[nx][ny];
  if (t >= MINE_START && t <= MINE_END) return (BYTE)(t - MINE_SUBTRACT);
  return t;
}

/* The tile a square shows, worked out from its neighbours as the editor's 2D
 * view does. A pillbox shows by its armour and a base as a neutral one. */
static BYTE squareTile(map *mp, pillboxes *pb, bases *bs, BYTE x, BYTE y) {
  if (pb != NULL && pillsExistPos(pb, x, y)) {
    BYTE armour = pillsGetArmourPos(pb, x, y);
    /* PILL_EVIL_0 down to PILL_EVIL_14 run in order; PILL_EVIL_15 does not. */
    if (armour >= 15) return PILL_EVIL_15;
    return (BYTE)(PILL_EVIL_0 - armour);
  }
  if (basesExistPos(bs, x, y)) {
    return BASE_NEUTRAL;
  }
  BYTE terrain = (*mp)->mapItem[x][y];
  if (terrain >= MINE_START && terrain <= MINE_END) {
    terrain = (BYTE)(terrain - MINE_SUBTRACT);
  }
  BYTE aboveLeft  = neighbourTerrain(mp, bs, (BYTE)(x - 1), (BYTE)(y - 1));
  BYTE above      = neighbourTerrain(mp, bs, x, (BYTE)(y - 1));
  BYTE aboveRight = neighbourTerrain(mp, bs, (BYTE)(x + 1), (BYTE)(y - 1));
  BYTE leftPos    = neighbourTerrain(mp, bs, (BYTE)(x - 1), y);
  BYTE rightPos   = neighbourTerrain(mp, bs, (BYTE)(x + 1), y);
  BYTE belowLeft  = neighbourTerrain(mp, bs, (BYTE)(x - 1), (BYTE)(y + 1));
  BYTE below      = neighbourTerrain(mp, bs, x, (BYTE)(y + 1));
  BYTE belowRight = neighbourTerrain(mp, bs, (BYTE)(x + 1), (BYTE)(y + 1));
  switch (terrain) {
  case ROAD:
    return screenCalcRoad(aboveLeft, above, aboveRight, leftPos, rightPos,
                          belowLeft, below, belowRight);
  case BUILDING:
    return screenCalcBuilding(aboveLeft, above, aboveRight, leftPos, rightPos,
                              belowLeft, below, belowRight);
  case FOREST:
    return screenCalcForest(aboveLeft, above, aboveRight, leftPos, rightPos,
                            belowLeft, below, belowRight);
  case RIVER:
    return screenCalcRiver(aboveLeft, above, aboveRight, leftPos, rightPos,
                           belowLeft, below, belowRight);
  case DEEP_SEA:
    return screenCalcDeepSea(aboveLeft, above, aboveRight, leftPos, rightPos,
                             belowLeft, below, belowRight);
  case BOAT:
    return screenCalcBoat(aboveLeft, above, aboveRight, leftPos, rightPos,
                          belowLeft, below, belowRight);
  case CRATER:
    return screenCalcCrater(aboveLeft, above, aboveRight, leftPos, rightPos,
                            belowLeft, below, belowRight);
  default:
    return terrain;
  }
}

/* The squares from (x0, y0) to (x1, y1), corners included and held to the
 * map, into the memory and heights the view reads. The view is told of the
 * squares whose heights changed, so that it builds the ground there and
 * keeps the rest; changed tiles it finds by itself. */
static void mapToView(map *mp, pillboxes *pb, bases *bs, int x0, int y0,
                      int x1, int y1) {
  bool changed = false;
  int hx0 = MAP_ARRAY_SIZE, hy0 = MAP_ARRAY_SIZE, hx1 = -1, hy1 = -1;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > MAP_ARRAY_SIZE - 1) x1 = MAP_ARRAY_SIZE - 1;
  if (y1 > MAP_ARRAY_SIZE - 1) y1 = MAP_ARRAY_SIZE - 1;
  for (int x = x0; x <= x1; x++) {
    for (int y = y0; y <= y1; y++) {
      BYTE raw = (*mp)->mapItem[x][y];
      BYTE tile = squareTile(mp, pb, bs, (BYTE)x, (BYTE)y);
      BYTE flags = (BYTE)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                          ((raw >= MINE_START && raw <= MINE_END)
                               ? OVERVIEW_F_MINE : 0));
      if (s_map->tile[x][y] != tile || s_map->flags[x][y] != flags) {
        s_map->tile[x][y] = tile;
        s_map->flags[x][y] = flags;
        changed = true;
      }
      uint8_t height = (*mp)->height[x][y];
      if (s_heights[x * MAP_ARRAY_SIZE + y] != height) {
        s_heights[x * MAP_ARRAY_SIZE + y] = height;
        changed = true;
        if (x < hx0) hx0 = x;
        if (y < hy0) hy0 = y;
        if (x > hx1) hx1 = x;
        if (y > hy1) hy1 = y;
      }
    }
  }
  scene3dViewSquaresChanged(s_view, hx0, hy0, hx1, hy1);
  /* A new generation makes the view compare tiles and heights again. */
  if (changed) {
    s_map->generation++;
  }
  s_map->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
}

/* Hands the view the tile sheet the 2D map is drawn from, built larger. */
static void syncTiles(void) {
  unsigned int gen = sdl3DrawGetTilesGeneration();
  if (s_haveTiles && s_tilesGen == gen) {
    return;
  }
  s_haveTiles = true;
  s_tilesGen = gen;
  int scale = ME3D_SHEET_SCALE;
  SDL_Surface *sheet = tileLoaderBuildSheet(TILE_SIZE_X * scale);
  if (sheet == NULL) {
    scale = 1;
    sheet = tileLoaderBuildSheet(TILE_SIZE_X);
  }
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
    scene3dViewSetTileSheet(s_view, pixels, rgba->w, rgba->h, mapViewPosX,
                            mapViewPosY, scale);
    SDL_free(pixels);
  }
  SDL_DestroySurface(rgba);
}

/* Makes the view on the renderer's GPU device, once per renderer. */
static bool makeView(SDL_Renderer *renderer) {
  if (s_view != NULL && s_viewRenderer == renderer) {
    return true;
  }
  meView3dShutdown();
  if (!meView3dAvailable(renderer)) {
    return false;
  }
  SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer);
  s_view = scene3dViewCreate(device, renderer);
  if (s_view == NULL) {
    s_failedDevice = device;
    s_reason = "The 3D view could not be started on this graphics device.";
    return false;
  }
  s_viewRenderer = renderer;
  scene3dViewSetFocusFirst(s_view, true);
  scene3dViewSetShake(s_view, false);
  scene3dViewSetMarkedPlayer(s_view, SCENE3D_VIEW_MARK_NONE);
  scene3dViewSetHoverSquare(s_view, -1, -1);
  /* The squares' edges, to count squares by while editing. */
  scene3dViewSetGrid(s_view, true);
  return true;
}

void meView3dDraw(SDL_Renderer *renderer, map *mp, pillboxes *pb, bases *bs,
                  int x, int y, int w, int h) {
  if (renderer == NULL || mp == NULL || *mp == NULL || bs == NULL ||
      w < 1 || h < 1 || !makeView(renderer)) {
    return;
  }
  if (s_map == NULL) {
    s_map = calloc(1, sizeof *s_map);
    if (s_map == NULL) {
      return;
    }
    memset(s_map->tile, OVERVIEW_UNSEEN, sizeof s_map->tile);
    s_mapDirty = true;
  }
  if (s_heights == NULL) {
    s_heights = calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    if (s_heights == NULL) {
      return;
    }
    s_mapDirty = true;
  }
  if (s_lastMap != (const void *)*mp) {
    /* Another map: nothing built for the last one is kept. */
    scene3dViewReset(s_view);
    s_lastMap = (const void *)*mp;
    s_mapDirty = true;
  }
  if (s_mapDirty) {
    mapToView(mp, pb, bs, 0, 0, MAP_ARRAY_SIZE - 1, MAP_ARRAY_SIZE - 1);
    s_mapDirty = false;
  } else if (s_haveChanged) {
    /* A square's tile is worked out from the squares round it, so those
       are read again too. */
    mapToView(mp, pb, bs, s_changedX0 - 1, s_changedY0 - 1, s_changedX1 + 1,
              s_changedY1 + 1);
  }
  s_haveChanged = false;
  scene3dViewSetOutlinedSquares(s_view, &s_outline[0][0], s_outlineCount);
  syncTiles();

  Uint64 now = SDL_GetTicksNS();
  float dt = (s_lastNs == 0) ? 0.0f : (float)(now - s_lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s_lastNs = now;

  scene3dViewSetSlide(s_view, s_slide);
  scene3dViewSetZoom(s_view, s_zoom);
  scene3dViewSetFocus(s_view, s_focusX, s_focusY, s_heading);

  Scene3dViewParts parts;
  memset(&parts, 0, sizeof parts);
  parts.map = s_map;
  parts.heights = s_heights;
  SDL_Texture *tex = scene3dViewRenderParts(s_view, &parts, w, h, dt);
  if (tex == NULL) {
    return;
  }
  SDL_FRect dest = { (float)x, (float)y, (float)w, (float)h };
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(renderer, tex, NULL, &dest);
  s_havePicture = true;
  s_pictureW = (float)w;
  s_pictureH = (float)h;
}
