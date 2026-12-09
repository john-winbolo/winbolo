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
 *Name:          Skin Turntable 3D
 *Filename:      skin_turntable_3d.c
 *Purpose:
 *  See skin_turntable_3d.h.
 *********************************************************/

#include "skin_turntable_3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"

#include "../gamefront.h"
#include "sdl3draw.h"
#include "skin_source.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_skin.h"
#include "scene3d/scene3d_skin_share.h"
#include "scene3d/scene3d_view.h"
#include "scene3d/scene3d_view_parts.h"
#include "scene3d/scene3d_world_clock.h"
#include "scene3d_skin_host.h"

/* The camera: how far along the slide from behind to straight down, and how
 * near, as the view takes them (scene3dViewSetSlide, scene3dViewSetZoom):
 * high enough over the patch to see the base's pad and the pillbox past the
 * tank, near enough for the four to fill the square picture. */
#define TURNTABLE_SLIDE 0.38f
#define TURNTABLE_ZOOM  0.44f
/* How many milliseconds of a frame a new view may build its ground for
 * (scene3dViewSetBuildBudget): the patch is a chunk or two, built in a frame
 * or two, but never in one long one. */
#define TURNTABLE_BUILD_MS 4.0f
/* The most frames a new view's first picture waits for its ground and
 * models to stop changing once its ground is all built, and how many frames
 * running they must have stayed the same (as map_preview_3d.c). */
#define TURNTABLE_SETTLE_MAX 30
#define TURNTABLE_SETTLED    2
/* The view's own clock starts here, not at 0, which it takes for none. */
#define TURNTABLE_CLOCK_START 1.0f

/* A view made on the maker's thread for a skin. */
typedef struct TurntableJob {
  SkinTurntableTarget target;
  SDL_GPUDevice      *device;
  SDL_Renderer       *renderer;
  SDL_Thread         *thread;
  SDL_AtomicInt       done;
  SDL_AtomicInt       callOff;
  Scene3dView        *view;
  bool                only2d;  /* the skin is 2D art alone */
  bool                haveLook;
  Scene3dLook         look;    /* given on the window's thread */
  Uint64              startedNs;
} TurntableJob;

/* A view in use: shown, or being made ready to be. */
typedef struct TurntableView {
  Scene3dView        *view;
  SDL_Renderer       *renderer;
  Scene3dSkinHost     host;    /* for the active skin's */
  SkinTurntableKind   kind;
  bool                note;
  bool                ready;
  int                 settleFrames;
  int                 sameFrames;
  int                 lastChunks, lastModels;
  SDL_Texture        *tex;
  int                 texSide;
  Uint64              lastNs;
} TurntableView;

static struct {
  SkinTurntablePlan plan;
  TurntableJob      job;
  bool              jobRunning;
  TurntableView     shown;
  TurntableView     incoming;
  OverviewMap      *map;
  screenTanks       tanks;
  float             cx, cy;
  Uint64            clockNs;   /* when the clocks were last moved on */
  float             clock;     /* the world's, seconds */
  float             turn;      /* seconds of turning */
  uint32_t          lastPicMs;
  uint32_t          lastDrawnMs;
  SDL_GPUDevice    *failedDevice;
  SDL_Renderer     *renderer;   /* the window drawn in last */
  float             cpuMs;
  uint32_t          triangles;
  int               draws;
} s;

bool skinTurntable3dCanDraw(void) {
  if (!sdl3DrawScene3dMayBeAvailable()) {
    return false;
  }
  SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
  return device != NULL && device != s.failedDevice;
}

/* ---- on the maker's thread ---- */

/* Reads the models the turntable draws into the skin, so that the window's
 * thread builds them from bytes and images already decoded: the tank, the
 * whole pillbox, the base and every tree the skin gives, in each of the
 * forms a forest plants. */
static void jobWarmModels(TurntableJob *job, Scene3dSkin *skin) {
  static const int kinds[][2] = {
    {SCENE3D_MODEL_TANK, 0},
    {SCENE3D_MODEL_PILL, 0},
    {SCENE3D_MODEL_BASE, 0},
  };
  Scene3dMesh mesh;
  Scene3dSkinImage image;
  for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
    if (SDL_GetAtomicInt(&job->callOff) != 0) {
      return;
    }
    scene3dMeshInit(&mesh);
    scene3dSkinBuildImage(skin, &mesh, (Scene3dModelKind)kinds[i][0],
                          kinds[i][1], NULL, &image);
    scene3dMeshFree(&mesh);
  }
  int trees = scene3dSkinTreeSlots(skin, NULL);
  for (int t = 0; t < trees; t++) {
    if (SDL_GetAtomicInt(&job->callOff) != 0) {
      return;
    }
    scene3dMeshInit(&mesh);
    scene3dSkinBuildImage(skin, &mesh, SCENE3D_MODEL_TREE, t, NULL, &image);
    scene3dMeshFree(&mesh);
    scene3dMeshInit(&mesh);
    scene3dSkinBuildImage(skin, &mesh, (Scene3dModelKind)SCENE3D_GLTF_TREE_FAR,
                          t, NULL, &image);
    scene3dMeshFree(&mesh);
  }
}

/* A skin other than the active one: read for the turntable alone, through a
 * brief share keyed by a source of its own, which no other view holds and
 * which goes with the turntable's view. The look is handed to the view on
 * the window's thread, since giving it sets the process's palette. */
static void jobReadOther(TurntableJob *job) {
  SkinSource *src = skinSourceOpen(job->target.path);
  if (src == NULL) {
    /* Not a skin that opens: the game would draw the built-in look. */
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "skin preview: %s does not open as a skin", job->target.path);
    return;
  }
  SkinInfo info;
  skinSourceReadIni(src, &info);
  int keys = skinScene3dCount(&info.scene3d) +
             skinScene3dPaletteCount(&info.scene3dPalette) +
             skinScene3dBuildingsCount(&info.scene3dBuildings) +
             skinScene3dCoverCount(&info.scene3dCover);
  job->only2d = skinTurntableIs2dOnly(skinSourceHasFolder(src, "3d"), keys);
  if (job->only2d) {
    /* Drawn as the built-in look, which is what it leaves the game. */
    skinSourceClose(src);
    return;
  }
  scene3dSkinHostLookOf(src, &job->look);
  job->haveLook = true;
  Scene3dSkinProvider provider;
  if (SDL_GetAtomicInt(&job->callOff) == 0 &&
      scene3dSkinHostProvider(job->target.path, &provider)) {
    uint64_t key = skinSourceSerial(src);
    Scene3dSkinShare *share = scene3dSkinShareHoldBrief(key, &provider);
    Scene3dSkin *skin = scene3dSkinShareSkin(share);
    if (skin != NULL) {
      /* What a view alone on a skin gives it (scene3dViewSetSkinModels),
         given here because the share has two holders when the view is. */
      scene3dSkinSetPalette(skin, scene3dLookPalette(&job->look));
      scene3dSkinSetBoatDeck(skin, job->look.points.boatDeck);
      /* The view finds the share by its key; it has its own provider. */
      Scene3dSkinProvider byKey = provider;
      byKey.ctx = NULL;
      byKey.drop = NULL;
      scene3dViewSetSkinModels(job->view, &byKey, key);
      jobWarmModels(job, skin);
    }
    scene3dSkinShareLetGo(share);
    if (SDL_GetAtomicInt(&job->callOff) == 0) {
      scene3dViewReadSkinImages(job->view);
    }
  }
  skinSourceClose(src);
}

static int SDLCALL jobMain(void *data) {
  TurntableJob *job = (TurntableJob *)data;
  job->view = scene3dViewCreate(job->device, job->renderer);
  if (job->view != NULL && SDL_GetAtomicInt(&job->callOff) == 0 &&
      job->target.kind == SKIN_TURNTABLE_OTHER) {
    jobReadOther(job);
  }
  SDL_SetAtomicInt(&job->done, 1);
  return 0;
}

/* ---- on the window's thread ---- */

static void viewDrop(TurntableView *tv) {
  scene3dViewDestroy(tv->view);
  scene3dSkinHostRelease(&tv->host);
  memset(tv, 0, sizeof *tv);
}

static void jobStart(const SkinTurntableTarget *target, SDL_Renderer *renderer) {
  TurntableJob *job = &s.job;
  memset(job, 0, sizeof *job);
  job->target = *target;
  job->device = sdl3DrawGetGpuDevice();
  job->renderer = renderer;
  job->startedNs = SDL_GetTicksNS();
  SDL_SetAtomicInt(&job->done, 0);
  SDL_SetAtomicInt(&job->callOff, 0);
  s.jobRunning = true;
  job->thread = SDL_CreateThread(jobMain, "skin preview 3D", job);
  if (job->thread == NULL) {
    jobMain(job);
  }
}

/* Waits for a finished job's thread and hands back its view in *view, NULL
 * where none could be made. False while it is still running. */
static bool jobReap(Scene3dView **view) {
  if (!s.jobRunning || SDL_GetAtomicInt(&s.job.done) == 0) {
    return false;
  }
  if (s.job.thread != NULL) {
    SDL_WaitThread(s.job.thread, NULL);
    s.job.thread = NULL;
  }
  s.jobRunning = false;
  *view = s.job.view;
  s.job.view = NULL;
  return true;
}

/* Whether the active skin is 2D art alone, for the note. */
static bool activeOnly2d(void) {
  bool only2d = false;
  skinSourceLock();
  SkinSource *src = skinGetActiveSource();
  if (src != NULL) {
    SkinInfo info;
    skinSourceReadIni(src, &info);
    int keys = skinScene3dCount(&info.scene3d) +
               skinScene3dPaletteCount(&info.scene3dPalette) +
               skinScene3dBuildingsCount(&info.scene3dBuildings) +
               skinScene3dCoverCount(&info.scene3dCover);
    only2d = skinTurntableIs2dOnly(skinSourceHasFolder(src, "3d"), keys);
  }
  skinSourceUnlock();
  return only2d;
}

/* Makes a view the job made ready to draw: the settings every turntable
 * view has, and its skin's look, or the active skin through the game's
 * share. */
static void viewTake(TurntableView *tv, Scene3dView *view,
                     SDL_Renderer *renderer) {
  memset(tv, 0, sizeof *tv);
  tv->view = view;
  tv->renderer = renderer;
  tv->kind = s.job.target.kind;
  scene3dViewSetFocusFirst(view, true);
  scene3dViewSetOffTank(view, true);
  scene3dViewSetShake(view, false);
  scene3dViewSetClouds(view, false);
  scene3dViewSetBirds(view, false);
  scene3dViewSetHurtSmoke(view, false);
  scene3dViewSetBaseBeams(view, false);
  scene3dViewSetMarkedPlayer(view, SCENE3D_VIEW_MARK_NONE);
  scene3dViewSetHoverSquare(view, -1, -1);
  scene3dViewSetNumberLabels(view, false, false);
  scene3dViewSetLabelSelf(view, false);
  scene3dViewSetSmoothMotion(view, false);
  scene3dViewSetGroundTiles(view, false);
  scene3dViewSetBuildBudget(view, TURNTABLE_BUILD_MS);
  switch (tv->kind) {
    case SKIN_TURNTABLE_ACTIVE:
      scene3dSkinHostSync(&tv->host, view, "skin preview");
      tv->note = !scene3dSkinHostStandIn() &&
                 skinTurntableNote(tv->kind, activeOnly2d());
      break;
    case SKIN_TURNTABLE_OTHER:
      if (s.job.haveLook) {
        scene3dViewSetLook(view, &s.job.look);
      }
      tv->note = skinTurntableNote(tv->kind, s.job.only2d);
      break;
    default:
      break;
  }
  SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION,
               "skin preview: view made and the skin read on its own thread "
               "in %.1f ms",
               (double)(SDL_GetTicksNS() - s.job.startedNs) / 1.0e6);
}

/* The player's 3D quality, any of the four levels. */
static int turntableQuality(void) {
  int q = gameFrontView3dQuality;
  if (q < SCENE3D_VIEW_QUALITY_LOW) q = SCENE3D_VIEW_QUALITY_LOW;
  if (q > SCENE3D_VIEW_QUALITY_ULTRA) q = SCENE3D_VIEW_QUALITY_ULTRA;
  return q;
}

/* Draws tv's picture at side pixels, turned to heading. True when it is one
 * to show: the view's ground is all built and its models have come in. */
static bool viewDraw(TurntableView *tv, int side, float heading) {
  Uint64 now = SDL_GetTicksNS();
  float dt = tv->lastNs == 0 ? 0.0f : (float)(now - tv->lastNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  tv->lastNs = now;
  scene3dViewSetQuality(tv->view, turntableQuality());
  scene3dViewSetWind(tv->view, gameFrontView3dWind);
  /* A shadow map no bigger than the picture needs. */
  scene3dViewSetShadowSideMost(tv->view, skinTurntableShadowSide(side));
  scene3dViewSetSlide(tv->view, TURNTABLE_SLIDE);
  scene3dViewSetZoom(tv->view, TURNTABLE_ZOOM);
  scene3dViewSetFocus(tv->view, s.cx, s.cy, heading);
  scene3dViewSetClock(tv->view, s.clock);
  Scene3dViewParts parts;
  memset(&parts, 0, sizeof parts);
  parts.map = s.map;
  parts.tanks = &s.tanks;
  SDL_Texture *tex = scene3dViewRenderParts(tv->view, &parts, side, side, dt);
  if (tex == NULL) {
    if (scene3dViewLost(tv->view)) {
      /* Its GPU device is lost: the view is let go of, and the device is
         not drawn on again, as one a view could not be made on. */
      s.failedDevice = sdl3DrawGetGpuDevice();
      viewDrop(tv);
    }
    return false;
  }
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  tv->tex = tex;
  tv->texSide = side;
  Scene3dGpuStats stats;
  memset(&stats, 0, sizeof stats);
  scene3dViewStats(tv->view, &s.cpuMs, NULL, NULL);
  scene3dViewGpuStats(tv->view, &stats);
  s.triangles = stats.triangles;
  s.draws = stats.draws;
  if (tv->ready) {
    return true;
  }
  int chunks = 0, models = 0;
  scene3dViewStats(tv->view, NULL, &chunks, &models);
  if (scene3dViewChunksWaiting(tv->view) > 0) {
    tv->sameFrames = 0;
  } else {
    tv->settleFrames++;
    if (tv->settleFrames > 1 && chunks == tv->lastChunks &&
        models == tv->lastModels) {
      tv->sameFrames++;
    } else {
      tv->sameFrames = 0;
    }
    if (tv->sameFrames >= TURNTABLE_SETTLED ||
        tv->settleFrames >= TURNTABLE_SETTLE_MAX) {
      tv->ready = true;
    }
  }
  tv->lastChunks = chunks;
  tv->lastModels = models;
  return tv->ready;
}

/* Builds the scene the first time it is wanted. */
static bool sceneMake(void) {
  if (s.map != NULL) {
    return true;
  }
  s.map = (OverviewMap *)malloc(sizeof *s.map);
  if (s.map == NULL) {
    return false;
  }
  skinTurntableScene(s.map, &s.tanks, &s.cx, &s.cy);
  s.clock = TURNTABLE_CLOCK_START;
  s.turn = 0.0f;
  s.clockNs = 0;
  return true;
}

/* Takes a finished job's view, or throws it away. */
static void jobFinish(SDL_Renderer *renderer) {
  Scene3dView *view = NULL;
  if (!jobReap(&view)) {
    return;
  }
  bool keep = skinTurntablePlanDone(&s.plan);
  if (view == NULL) {
    if (s.job.device == sdl3DrawGetGpuDevice()) {
      s.failedDevice = s.job.device;
    }
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "skin preview: the 3D view could not be made on this device");
    return;
  }
  if (!keep || renderer != s.job.renderer ||
      s.job.device != sdl3DrawGetGpuDevice()) {
    scene3dViewDestroy(view);
    return;
  }
  /* One made ready before and not yet shown is passed over. */
  viewDrop(&s.incoming);
  viewTake(&s.incoming, view, renderer);
}

SDL_Texture *skinTurntable3dRender(const SkinTurntableTarget *want,
                                   SDL_Renderer *renderer, int side,
                                   float handTurn, bool turning,
                                   SkinTurntable3dShown *shown) {
  SkinTurntable3dShown none;
  if (shown == NULL) shown = &none;
  memset(shown, 0, sizeof *shown);
  if (want == NULL || renderer == NULL || side < 8 ||
      !skinTurntable3dCanDraw() || !sceneMake()) {
    return NULL;
  }
  if (s.renderer != NULL && s.renderer != renderer) {
    /* Another window: nothing made for the last one is any good. */
    skinTurntable3dRelease();
    if (!sceneMake()) {
      return NULL;
    }
  }
  s.renderer = renderer;
  uint32_t nowMs = (uint32_t)SDL_GetTicks();
  if (nowMs == 0) nowMs = 1;
  s.lastDrawnMs = nowMs;

  /* The turntable's own clocks: the world's, and the turn, which stops
     while the player has stopped it. */
  Uint64 nowNs = SDL_GetTicksNS();
  float dt = s.clockNs == 0 ? 0.0f : (float)(nowNs - s.clockNs) / 1.0e9f;
  if (dt > 0.25f) dt = 0.25f;
  s.clockNs = nowNs;
  s.clock += dt;
  if (s.clock >= SCENE3D_WORLD_CLOCK_PERIOD) {
    s.clock -= SCENE3D_WORLD_CLOCK_PERIOD - TURNTABLE_CLOCK_START;
  }
  if (turning) {
    s.turn += dt;
  }
  float heading = skinTurntableHeading(s.turn) + handTurn;

  skinTurntablePlanWant(&s.plan, want, nowMs);
  jobFinish(renderer);
  switch (skinTurntablePlanStep(&s.plan, nowMs)) {
    case SKIN_TURNTABLE_START:
      jobStart(&s.plan.making, renderer);
      break;
    case SKIN_TURNTABLE_CALL_OFF:
      SDL_SetAtomicInt(&s.job.callOff, 1);
      break;
    default:
      break;
  }

  /* A view being made ready is drawn, not shown, until its first picture is
     whole; the one shown before stands still meanwhile. */
  if (s.incoming.view != NULL) {
    if (viewDraw(&s.incoming, side, heading)) {
      viewDrop(&s.shown);
      s.shown = s.incoming;
      memset(&s.incoming, 0, sizeof s.incoming);
      s.lastPicMs = nowMs;
    }
  } else if (s.shown.view != NULL &&
             (skinTurntableDue(s.lastPicMs, nowMs) || s.shown.texSide != side)) {
    viewDraw(&s.shown, side, heading);
    s.lastPicMs = nowMs;
  }

  shown->loading = s.jobRunning || s.incoming.view != NULL ||
                   skinTurntablePlanLoading(&s.plan);
  if (s.shown.view == NULL || s.shown.tex == NULL || !s.shown.ready) {
    return NULL;
  }
  shown->note = s.shown.note;
  shown->picture = true;
  return s.shown.tex;
}

void skinTurntable3dRelease(void) {
  viewDrop(&s.shown);
  viewDrop(&s.incoming);
  if (s.jobRunning) {
    /* Left to finish: waiting would stop the window for as long as the
       making would have. Reaped by skinTurntable3dReleaseIfUnseen. */
    SDL_SetAtomicInt(&s.job.callOff, 1);
  }
  bool running = s.jobRunning;
  TurntableJob job = s.job;
  skinTurntablePlanReset(&s.plan);
  if (running) {
    /* The plan forgets everything but that a view is being made, which the
       next call reaps and throws away. */
    s.plan.busy = true;
    s.plan.calledOff = true;
    s.plan.making = job.target;
  }
  free(s.map);
  s.map = NULL;
  s.renderer = NULL;
  s.lastDrawnMs = 0;
  s.lastPicMs = 0;
  s.cpuMs = 0.0f;
  s.triangles = 0;
  s.draws = 0;
}

void skinTurntable3dReleaseIfUnseen(void) {
  if (s.jobRunning && s.shown.view == NULL && s.incoming.view == NULL &&
      s.lastDrawnMs == 0) {
    /* Released with a view still being made: let go of it once it is. */
    Scene3dView *view = NULL;
    if (jobReap(&view)) {
      skinTurntablePlanDone(&s.plan);
      scene3dViewDestroy(view);
    }
    return;
  }
  if (skinTurntableUnseen(s.lastDrawnMs, (uint32_t)SDL_GetTicks())) {
    skinTurntable3dRelease();
  }
}

void skinTurntable3dStats(float *cpuMs, uint32_t *triangles, int *draws) {
  if (cpuMs != NULL) *cpuMs = s.cpuMs;
  if (triangles != NULL) *triangles = s.triangles;
  if (draws != NULL) *draws = s.draws;
}
