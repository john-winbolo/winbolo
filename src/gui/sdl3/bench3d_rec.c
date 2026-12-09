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
 *Name:          3D Benchmark Recording Player
 *Filename:      bench3d_rec.c
 *Purpose:
 *  See bench3d_rec.h.
 *********************************************************/

#include "bench3d_rec.h"

#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"

#include "map_preview_cam.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_view.h"
#include "../../logviewer/game_view3d.h"

/* The embedded Log Viewer's entry points (lv_embed.c), declared here as the
 * lobby's replay declares them: its header's types are the viewer's own. */
extern bool lvEmbedBegin(SDL_Window *window, SDL_Renderer *renderer,
                         uint8_t *zipData, size_t zipLen, int viewW, int viewH);
extern void lvEmbedEnd(void);
extern bool lvEmbedIsActive(void);
extern void lvEmbedPause(void);
extern void lvEmbedGetProgress(uint32_t *outCurMs, uint32_t *outTotalMs);
extern void lvEmbedSeekToTime(uint32_t roundRelMs);
extern void lvEmbedStepTicks(int ticks);
/* lv_host.h: with it set a replay that is opened starts no timer of its own,
 * and whoever opened it steps it. */
extern void lv_windowSetHostRunsTicks(bool on);

/* The size of the viewer's 2D map, which is never drawn here. */
#define REC_MAP_W 320
#define REC_MAP_H 240
/* The time the view's clock stands at on a run's first frame, in seconds:
 * not 0, which the view takes as its own clock. */
#define REC_CLOCK_START 1.0f
/* How far round the land the ground is built before a run starts, in
 * squares, the slide of the camera that sees it all while it is built, and
 * how many frames that camera draws before the ground counts as built. */
#define REC_BUILD_MARGIN  48
#define REC_PREPARE_SLIDE 0.6f
#define REC_PREPARE_FRAMES 3

static struct {
  bool        open;
  Bench3dPlay play;
  uint32_t    totalMs;
  int         savedQuality;

  Bench3dSpan span;
  uint32_t    atMs;        /* the moment the recording stands at */
  int         drawnFrame;  /* the frame the world in the picture stands at,
                              for a run of a fixed number of ticks a frame */
  int         landFrames;  /* frames drawn with the whole land in sight */
  float       cpuMs;
  uint32_t    triangles;
  int         draws;
} s_rec;

/* A file of the game's own, from the folder the program is in, as the
 * client's other data files are found (tileloader.c): never from the folder
 * it was started in, unless SDL cannot say where the program is. NULL when it
 * is not there. */
static void *loadData(const char *path, size_t *len) {
  const char *base = SDL_GetBasePath();
  char full[1024];
  void *bytes;
  *len = 0;
  SDL_snprintf(full, sizeof full, "%s%s", base != NULL ? base : "", path);
  bytes = SDL_LoadFile(full, len);
  if (bytes == NULL) {
    *len = 0;
  }
  return bytes;
}

bool bench3dRecIsOpen(void) {
  return s_rec.open;
}

const Bench3dPlay *bench3dRecPlay(void) {
  return s_rec.open ? &s_rec.play : NULL;
}

uint32_t bench3dRecTotalMs(void) {
  return s_rec.open ? s_rec.totalMs : 0;
}

int bench3dRecOpen(SDL_Renderer *renderer) {
  if (s_rec.open) {
    return BENCH3D_REC_OK;
  }
  if (renderer == NULL) {
    return BENCH3D_REC_UNREADABLE;
  }
  if (lvEmbedIsActive()) {
    return BENCH3D_REC_BUSY;
  }
  size_t len = 0;
  void *bytes = loadData(BENCH3D_REC_PATH, &len);
  if (bytes == NULL || len == 0) {
    SDL_free(bytes);
    return BENCH3D_REC_MISSING;
  }
  /* The viewer takes the bytes over, and frees them as its own. */
  uint8_t *zip = malloc(len);
  if (zip == NULL) {
    SDL_free(bytes);
    return BENCH3D_REC_UNREADABLE;
  }
  memcpy(zip, bytes, len);
  SDL_free(bytes);

  lv_windowSetHostRunsTicks(true);
  if (!lvEmbedBegin(SDL_GetRenderWindow(renderer), renderer, zip, len,
                    REC_MAP_W, REC_MAP_H)) {
    lv_windowSetHostRunsTicks(false);
    return BENCH3D_REC_UNREADABLE;
  }
  lvEmbedPause();
  uint32_t total = 0;
  lvEmbedGetProgress(NULL, &total);

  memset(&s_rec, 0, sizeof s_rec);
  size_t textLen = 0;
  char *text = loadData(BENCH3D_REC_PLAY_PATH, &textLen);
  int badLine = 0;
  int bad = bench3dPlayParse(text, textLen, &s_rec.play, &badLine);
  const bool described = text != NULL;
  SDL_free(text);
  if (bad > 0) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "3D benchmark: %d line(s) of %s could not be read, the first "
                "line %d", bad, BENCH3D_REC_PLAY_PATH, badLine);
  }

  s_rec.savedQuality = lv_view3dQuality();
  const bool wasOn = lv_view3dIsOn();
  lv_view3dSetOn(true);
  Bench3dSpan span;
  if (!lv_view3dIsOn() ||
      !bench3dPlaySpan(&s_rec.play, BENCH3D_QUICK, total, &span)) {
    /* No 3D view to draw it with, or too short to play a run from: the
       view is left as it was found. */
    lv_view3dSetOn(wasOn);
    lv_view3dSetQuality(s_rec.savedQuality);
    lvEmbedEnd();
    lv_windowSetHostRunsTicks(false);
    return BENCH3D_REC_UNREADABLE;
  }
  s_rec.totalMs = total;
  s_rec.open = true;
  SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
              "3D benchmark: recording %s open, %u ms, %d camera line(s)%s",
              BENCH3D_REC_PATH, (unsigned)total, s_rec.play.keyCount,
              described ? "" : ", no description");
  return BENCH3D_REC_OK;
}

void bench3dRecClose(void) {
  if (!s_rec.open) {
    return;
  }
  s_rec.open = false;
  lv_view3dSetHostCamera(NULL);
  lv_view3dSetQuality(s_rec.savedQuality);
  lvEmbedEnd();
  lv_windowSetHostRunsTicks(false);
}

void bench3dRecBeginRun(const Bench3dSpan *span, int quality,
                        const struct Scene3dDetail *detail) {
  if (!s_rec.open || span == NULL) {
    return;
  }
  s_rec.span = *span;
  s_rec.atMs = span->seekMs;
  s_rec.drawnFrame = 0;
  s_rec.landFrames = 0;
  lvEmbedPause();
  lvEmbedSeekToTime(span->seekMs);
  lv_view3dSetOn(true);
  lv_view3dSetQuality(quality);
  if (detail != NULL) lv_view3dSetDetail(detail);
  /* The ground from nothing, so every run builds the same; the jump makes
     the view forget its smoke, wrecks and marks at its next frame. */
  lv_view3dReset();
}

uint32_t bench3dRecMomentMs(void) {
  uint32_t cur = 0;
  if (s_rec.open) {
    lvEmbedGetProgress(&cur, NULL);
  }
  return cur;
}

static void noteStats(void) {
  Scene3dView *view = lv_view3dView();
  Scene3dGpuStats stats;
  memset(&stats, 0, sizeof stats);
  float ms = 0.0f;
  scene3dViewStats(view, &ms, NULL, NULL);
  scene3dViewGpuStats(view, &stats);
  s_rec.cpuMs = ms;
  s_rec.triangles = stats.triangles;
  s_rec.draws = stats.draws;
}

SDL_Texture *bench3dRecPrepareFrame(int width, int height) {
  if (!s_rec.open) {
    return NULL;
  }
  /* The land and the sea round it, from part of the way up. */
  int box[4] = { 0, 0, MAP_ARRAY_SIZE - 1, MAP_ARRAY_SIZE - 1 };
  bool haveLand = lv_view3dLandBox(box);
  int minX = box[0] - REC_BUILD_MARGIN, minY = box[1] - REC_BUILD_MARGIN;
  int maxX = box[2] + REC_BUILD_MARGIN, maxY = box[3] + REC_BUILD_MARGIN;
  if (minX < 0) minX = 0;
  if (minY < 0) minY = 0;
  if (maxX > MAP_ARRAY_SIZE - 1) maxX = MAP_ARRAY_SIZE - 1;
  if (maxY > MAP_ARRAY_SIZE - 1) maxY = MAP_ARRAY_SIZE - 1;
  LvView3dHostCam cam;
  memset(&cam, 0, sizeof cam);
  cam.fromSlot = cam.toSlot = -1;
  cam.share = 1.0f;
  cam.toX = (float)(minX + maxX + 1) * 0.5f;
  cam.toY = (float)(minY + maxY + 1) * 0.5f;
  cam.slide = REC_PREPARE_SLIDE;
  cam.zoom = mapPreviewCamFitZoom(cam.toX, cam.toY, cam.slide, 0.0f, minX,
                                  minY, maxX, maxY, (float)width,
                                  (float)height);
  lv_view3dSetHostCamera(&cam);
  SDL_Texture *tex = lv_view3dHostFrame(width, height, 0.0f, REC_CLOCK_START);
  /* The first frame of a log is drawn before its land is known. */
  s_rec.landFrames = haveLand ? s_rec.landFrames + 1 : 0;
  if (tex == NULL || s_rec.landFrames < REC_PREPARE_FRAMES) {
    return NULL;
  }
  return tex;
}

/* The recording at the moment ms, ms of it, drawn with the description's
 * camera there, the world moved on by world seconds. */
static SDL_Texture *recDraw(double ms, float world, int width, int height) {
  uint32_t tick = ms > 0.0 ? (uint32_t)ms / BENCH3D_TICK_MS * BENCH3D_TICK_MS
                           : 0u;
  if (tick > s_rec.atMs) {
    lvEmbedStepTicks((int)((tick - s_rec.atMs) / BENCH3D_TICK_MS));
    s_rec.atMs = tick;
  }
  Bench3dPlayCam at;
  bench3dPlayCamAt(&s_rec.play, (float)(ms / 1000.0), &at);
  LvView3dHostCam cam;
  cam.fromSlot = at.fromSlot;
  cam.fromX = at.fromX;
  cam.fromY = at.fromY;
  cam.fromHeading = at.fromHeading;
  cam.toSlot = at.toSlot;
  cam.toX = at.toX;
  cam.toY = at.toY;
  cam.toHeading = at.toHeading;
  cam.share = at.share;
  cam.slide = at.slide;
  cam.zoom = at.zoom;
  lv_view3dSetHostCamera(&cam);
  /* The view's clock (smoke, water, clouds) keeps the game's time from the
     run's first moment. */
  double since = ms - (double)s_rec.span.seekMs;
  SDL_Texture *tex = lv_view3dHostFrame(
      width, height, world,
      REC_CLOCK_START + (float)(since > 0.0 ? since / 1000.0 : 0.0));
  if (tex == NULL) {
    return NULL;
  }
  noteStats();
  return tex;
}

SDL_Texture *bench3dRecFrame(int frame, int width, int height) {
  if (!s_rec.open || frame < 0) {
    return NULL;
  }
  /* The world moves on once for a frame, however often it is asked for. */
  const float step = bench3dSpanStepSeconds(&s_rec.span);
  float world = frame > s_rec.drawnFrame
                    ? (float)(frame - s_rec.drawnFrame) * step : 0.0f;
  SDL_Texture *tex = recDraw((double)bench3dSpanFrameMs(&s_rec.span, frame),
                             world, width, height);
  /* The view has taken the step whether or not it gave a picture. */
  s_rec.drawnFrame = frame;
  return tex;
}

SDL_Texture *bench3dRecFrameAt(double ms, float worldS, int width,
                               int height) {
  if (!s_rec.open) {
    return NULL;
  }
  return recDraw(ms, worldS > 0.0f ? worldS : 0.0f, width, height);
}

void bench3dRecFrameStats(float *cpuMs, uint32_t *triangles, int *draws) {
  if (cpuMs != NULL) *cpuMs = s_rec.cpuMs;
  if (triangles != NULL) *triangles = s_rec.triangles;
  if (draws != NULL) *draws = s_rec.draws;
}
