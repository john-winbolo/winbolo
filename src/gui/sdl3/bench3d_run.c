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
 *Name:          3D Benchmark Runs
 *Filename:      bench3d_run.c
 *Purpose:
 *  See bench3d_run.h.
 *********************************************************/

#include "bench3d_run.h"

#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "overview_types.h"

#include "bg_game3d.h"
#include "frame_graph.h"
#include "map_preview_3d.h"
#include "map_preview_cam.h"
#include "map_preview_view.h"
#include "skin_source.h"
#include "scene3d/scene3d_view.h"
#include "../lang.h"
#include "scene3d/scene3d_vram.h"

/* Where a run is. */
#define RUN_IDLE     0
#define RUN_PREPARE  1  /* the view getting ready: not shown, not counted */
#define RUN_WARMUP   2  /* drawn, not counted */
#define RUN_MEASURE  3  /* drawn and counted */

/* The most rows kept, and the most frames one run's figures are taken
 * from (over 10,000 a second for 20 seconds). */
#define RUN_MAX        BENCH3D_RUNS_MAX
#define RUN_MAX_FRAMES 200000
/* The time the view's clock starts each run at, in seconds: not 0, which
 * the view takes as its own clock (scene3dViewSetClock). */
#define RUN_CLOCK_START 1.0f
/* How far round the land the ground is built before a run starts, in
 * squares: about as far as the view draws from the camera on its path. */
#define RUN_BUILD_MARGIN 48
/* The slide of the camera that sees the whole scene while it is built. */
#define RUN_PREPARE_SLIDE 0.6f

typedef struct Bench3dRunner {
  int              state;
  Bench3dRunSpec   specs[RUN_MAX];
  int              count;
  int              index;
  int              length;
  Bench3dRunTexts  texts;
  bool             stopped;

  Bench3dResult    results[RUN_MAX];
  int              resultCount;

  /* The scene. */
  MapPreview3d    *preview;
  OverviewMap     *map;
  uint8_t         *heights;
  int              box[4];
  bool             haveMap;
  Bench3dPath      path;

  /* What is put back at the end. */
  SDL_Renderer    *renderer;
  int              savedVsync;
  bool             haveVsync;
  bool             vsyncStayedOn;  /* it could not be turned off */
  bool             isCheck;        /* started by bench3dRunCheckStart */
  char             savedSkin[BENCH3D_ID_MAX];
  char             activeSkin[BENCH3D_ID_MAX];
  bool             skinChanged;

  /* This run. */
  Uint64           prepareNs;   /* when it began getting ready */
  Uint64           startNs;     /* when its first picture came */
  float            lastT;
  float            readyS;
  Uint64           noPictureNs; /* since when there has been none; 0 */
  Uint64           lastPresentNs;
  bool             frameDrew;
  float            frameCpuMs;
  uint32_t         frameTriangles;
  int              frameDraws;
  float           *frameMs;
  int              frames;
  int              frameCap;
  double           waitNs, cpuMs, triangles, draws;
  int              statFrames;
} Bench3dRunner;

static Bench3dRunner s_run;

/* The frame-time graph of the run now, warm-up included, and each row's
 * frames gathered into the bars of its small graph. Kept beside the rows,
 * not in them: a row is figures alone. */
static FrameGraph s_graph;
static struct {
  bool  have;
  float worstMs;
  float bars[BENCH3D_SPARK_BARS];
} s_spark[RUN_MAX];

const FrameGraph *bench3dRunGraph(void) {
  return &s_graph;
}

bool bench3dRunSpark(int row, const float **bars, float *worstMs) {
  if (row < 0 || row >= s_run.resultCount || !s_spark[row].have) return false;
  if (bars != NULL) *bars = s_spark[row].bars;
  if (worstMs != NULL) *worstMs = s_spark[row].worstMs;
  return true;
}

bool bench3dRunActive(void) {
  return s_run.state != RUN_IDLE;
}

const Bench3dResult *bench3dRunResults(int *count) {
  if (count != NULL) *count = s_run.resultCount;
  return s_run.results;
}

int bench3dRunAsked(void) {
  return s_run.count;
}

int bench3dRunLength(void) {
  return s_run.length;
}

bool bench3dRunWasStopped(void) {
  return s_run.stopped;
}

void bench3dRunClearResults(void) {
  if (s_run.state == RUN_IDLE) {
    s_run.resultCount = 0;
    s_run.count = 0;
    s_run.stopped = false;
  }
}

static float runLengthS(void) {
  return bench3dWarmupSeconds(s_run.length) +
         bench3dMeasureSeconds(s_run.length);
}

/* The run's quality as its row names it: with the samples a pixel it drew
   with, after the graphics card's limits, once a picture has been drawn. */
static void rowQuality(const Bench3dRunSpec *spec, char *out, size_t cap) {
  int samples = mapPreview3dSamples(s_run.preview);
  if (samples <= 0) {
    SDL_strlcpy(out, spec->qualityName, cap);
    return;
  }
  MessageArgs args;
  SDL_zero(args);
  SDL_strlcpy(args.string1, spec->qualityName, sizeof args.string1);
  args.number = samples;
  SDL_strlcpy(out, langGetTextFmt(STR_BENCH3D_Q_SAMPLES, &args), cap);
}

/* A row for the run now, with no figures, giving why. */
static void addErrorRow(const char *why) {
  if (s_run.resultCount >= RUN_MAX || s_run.index >= s_run.count) return;
  const Bench3dRunSpec *spec = &s_run.specs[s_run.index];
  s_spark[s_run.resultCount].have = false;
  Bench3dResult *r = &s_run.results[s_run.resultCount++];
  memset(r, 0, sizeof *r);
  r->width = spec->width;
  r->height = spec->height;
  SDL_strlcpy(r->skin, spec->skinName, sizeof r->skin);
  rowQuality(spec, r->quality, sizeof r->quality);
  r->ok = false;
  SDL_strlcpy(r->error, why != NULL ? why : "", sizeof r->error);
}

/* The row for the run now, from its frames. */
static void addRow(void) {
  Bench3dStats stats;
  if (!bench3dStatsFrom(s_run.frameMs, s_run.frames, &stats)) {
    addErrorRow(s_run.texts.noPicture);
    return;
  }
  if (s_run.resultCount >= RUN_MAX) return;
  const Bench3dRunSpec *spec = &s_run.specs[s_run.index];
  s_spark[s_run.resultCount].have = true;
  s_spark[s_run.resultCount].worstMs =
      frameGraphSpark(s_run.frameMs, s_run.frames,
                      s_spark[s_run.resultCount].bars, BENCH3D_SPARK_BARS);
  Bench3dResult *r = &s_run.results[s_run.resultCount++];
  memset(r, 0, sizeof *r);
  r->width = spec->width;
  r->height = spec->height;
  SDL_strlcpy(r->skin, spec->skinName, sizeof r->skin);
  rowQuality(spec, r->quality, sizeof r->quality);
  r->ok = true;
  r->stats = stats;
  double n = s_run.frames > 0 ? (double)s_run.frames : 1.0;
  double drawn = s_run.statFrames > 0 ? (double)s_run.statFrames : 1.0;
  r->waitMs = (float)(s_run.waitNs / 1.0e6 / n);
  r->cpuMs = (float)(s_run.cpuMs / drawn);
  r->triangles = (float)(s_run.triangles / drawn);
  r->draws = (float)(s_run.draws / drawn);
  r->readyS = s_run.readyS;
  Scene3dVramFigures vram;
  scene3dVramGet(&vram);
  r->vramMb = (float)((double)vram.markPeak / (1024.0 * 1024.0));
  /* What the figure is made of at the run's end, for the log. */
  char parts[512];
  size_t used = 0;
  parts[0] = '\0';
  for (int k = 0; k < SCENE3D_VRAM_KINDS && used < sizeof parts; k++) {
    int n = SDL_snprintf(parts + used, sizeof parts - used, "%s%s %.1f",
                         k > 0 ? ", " : "",
                         scene3dVramKindName((Scene3dVramKind)k),
                         (double)vram.bytes[k] / (1024.0 * 1024.0));
    if (n < 0) break;
    used += (size_t)n;
  }
  SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
              "3D benchmark: %dx%d %s %s video memory (3D view) peak %.1f MB, "
              "at the end %.1f MB: %s (MB)",
              spec->width, spec->height, spec->skinName, spec->qualityName,
              (double)vram.markPeak / (1024.0 * 1024.0),
              (double)vram.total / (1024.0 * 1024.0), parts);
}

/* Makes skin id the active one for the run, if it is not already. False
 * when its files could not be opened (the built-in ones then stand in). */
static bool useSkin(const char *id) {
  if (SDL_strcmp(id, s_run.activeSkin) == 0) {
    return true;
  }
  s_run.skinChanged = true;
  if (skinSetActive(id) || id[0] == '\0') {
    SDL_strlcpy(s_run.activeSkin, id, sizeof s_run.activeSkin);
    return true;
  }
  /* The built-in skin stands in now, and no id names that: the next run
     asks for its skin again. */
  SDL_strlcpy(s_run.activeSkin, "\x01", sizeof s_run.activeSkin);
  return false;
}

/* The camera that sees the land and the sea round it, from part of the way
 * up, for the ground to be built before a run starts. */
static void prepareCamera(int w, int h, Scene3dFreeCam *cam) {
  int minX = s_run.box[0] - RUN_BUILD_MARGIN;
  int minY = s_run.box[1] - RUN_BUILD_MARGIN;
  int maxX = s_run.box[2] + RUN_BUILD_MARGIN;
  int maxY = s_run.box[3] + RUN_BUILD_MARGIN;
  if (minX < 0) minX = 0;
  if (minY < 0) minY = 0;
  if (maxX > MAP_ARRAY_SIZE - 1) maxX = MAP_ARRAY_SIZE - 1;
  if (maxY > MAP_ARRAY_SIZE - 1) maxY = MAP_ARRAY_SIZE - 1;
  cam->x = (float)(minX + maxX + 1) * 0.5f;
  cam->y = (float)(minY + maxY + 1) * 0.5f;
  cam->heading = 0.0f;
  cam->slide = RUN_PREPARE_SLIDE;
  cam->zoom = mapPreviewCamFitZoom(cam->x, cam->y, cam->slide, cam->heading,
                                   minX, minY, maxX, maxY, (float)w,
                                   (float)h);
}

/* Starts run s_run.index getting ready, or ends the runs after the last.
 * A run that cannot start gets its row and the next is tried. */
static void beginRun(void) {
  for (; s_run.index < s_run.count; s_run.index++) {
    const Bench3dRunSpec *spec = &s_run.specs[s_run.index];
    s_run.prepareNs = SDL_GetTicksNS();
    frameGraphClear(&s_graph);
    s_run.frames = 0;
    s_run.statFrames = 0;
    s_run.waitNs = s_run.cpuMs = s_run.triangles = s_run.draws = 0.0;
    s_run.noPictureNs = 0;
    s_run.lastPresentNs = 0;
    s_run.lastT = 0.0f;
    s_run.readyS = 0.0f;
    /* The run's peak video memory counts from here, the scene's making
       included. */
    scene3dVramMark();
    if (!s_run.haveMap) {
      addErrorRow(s_run.texts.noMap);
      continue;
    }
    if (!mapPreview3dCanDraw() || s_run.preview == NULL) {
      addErrorRow(s_run.texts.noView);
      continue;
    }
    if (!useSkin(spec->skinId)) {
      addErrorRow(s_run.texts.noSkin);
      continue;
    }
    /* The scene again from nothing, so every run builds the same. */
    mapPreview3dSetMap(s_run.preview, s_run.map, s_run.heights, s_run.box);
    s_run.state = RUN_PREPARE;
    return;
  }
  bench3dRunStop();
}

bool bench3dRunStart(SDL_Renderer *renderer, const Bench3dRunSpec *runs,
                     int count, int length, const Bench3dRunTexts *texts) {
  if (s_run.state != RUN_IDLE || renderer == NULL || runs == NULL ||
      count <= 0 || texts == NULL) {
    return false;
  }
  if (count > RUN_MAX) count = RUN_MAX;
  memcpy(s_run.specs, runs, (size_t)count * sizeof *runs);
  s_run.count = count;
  s_run.index = 0;
  s_run.length = length == BENCH3D_FULL || length == BENCH3D_CHECK
                     ? length
                     : BENCH3D_QUICK;
  s_run.isCheck = false;
  s_run.texts = *texts;
  s_run.stopped = false;
  s_run.resultCount = 0;
  s_run.renderer = renderer;

  /* Room for the frames of the longest run there can be. */
  if (s_run.frameMs == NULL) {
    s_run.frameCap = 4096;
    s_run.frameMs = malloc((size_t)s_run.frameCap * sizeof *s_run.frameMs);
    if (s_run.frameMs == NULL) {
      s_run.frameCap = 0;
      return false;
    }
  }

  /* What is put back at the end. */
  s_run.haveVsync = SDL_GetRenderVSync(renderer, &s_run.savedVsync);
  {
    int now = 0;
    bool off = SDL_SetRenderVSync(renderer, SDL_RENDERER_VSYNC_DISABLED);
    s_run.vsyncStayedOn =
        !off || (SDL_GetRenderVSync(renderer, &now) &&
                 now != SDL_RENDERER_VSYNC_DISABLED);
  }
  const char *requested = skinGetRequested();
  SDL_strlcpy(s_run.savedSkin, requested != NULL ? requested : "",
              sizeof s_run.savedSkin);
  SDL_strlcpy(s_run.activeSkin, s_run.savedSkin, sizeof s_run.activeSkin);
  s_run.skinChanged = false;

  /* The menu's background game draws through a 3D view of its own; it is
     given up for the runs, which then have the GPU to themselves, and made
     again when the menu next draws. */
  bgGame3dRelease();

  if (s_run.map == NULL) s_run.map = malloc(sizeof *s_run.map);
  if (s_run.heights == NULL) {
    s_run.heights = malloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  }
  s_run.haveMap = s_run.map != NULL && s_run.heights != NULL &&
                  mapPreviewViewRead3d(BENCH3D_SCENE_PATH, s_run.map,
                                       s_run.heights, s_run.box);
  if (s_run.haveMap) {
    bench3dPathFromBox(s_run.box, &s_run.path);
  }
  if (s_run.preview == NULL) s_run.preview = mapPreview3dCreate();

  SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
              "3D benchmark: %d run(s), %s, scene %s", count,
              s_run.length == BENCH3D_FULL
                  ? "full"
                  : s_run.length == BENCH3D_CHECK ? "check" : "quick",
              s_run.haveMap ? BENCH3D_SCENE_NAME : "(not read)");
  s_run.state = RUN_PREPARE;
  beginRun();
  return true;
}

bool bench3dRunCheckStart(SDL_Renderer *renderer, int width, int height,
                          int quality, const char *qualityName,
                          const Bench3dRunTexts *texts) {
  if (s_run.state != RUN_IDLE || width < 1 || height < 1) {
    return false;
  }
  Bench3dRunSpec spec;
  memset(&spec, 0, sizeof spec);
  spec.width = width;
  spec.height = height;
  /* The skin the player has: nothing is changed for the run. */
  const char *skin = skinGetRequested();
  SDL_strlcpy(spec.skinId, skin != NULL ? skin : "", sizeof spec.skinId);
  spec.quality = quality;
  SDL_strlcpy(spec.qualityName, qualityName != NULL ? qualityName : "",
              sizeof spec.qualityName);
  if (!bench3dRunStart(renderer, &spec, 1, BENCH3D_CHECK, texts)) {
    return false;
  }
  s_run.isCheck = true;
  return true;
}

bool bench3dRunCheckReading(Bench3dCheckReading *out) {
  if (out == NULL) return false;
  memset(out, 0, sizeof *out);
  if (!s_run.isCheck || s_run.state != RUN_IDLE) return false;
  out->vsyncOn = s_run.vsyncStayedOn;
  if (s_run.resultCount < 1 || !s_run.results[0].ok || s_run.stopped) {
    return true;
  }
  const Bench3dResult *r = &s_run.results[0];
  out->ok = true;
  out->frames = r->stats.frames;
  out->avgFps = r->stats.avgFps;
  out->medianMs = r->stats.medianMs;
  out->slowMs = r->stats.slowMs;
  out->waitMs = r->waitMs;
  return true;
}

void bench3dRunStop(void) {
  if (s_run.state == RUN_IDLE) {
    return;
  }
  /* A run part way through. */
  if (s_run.index < s_run.count) {
    s_run.stopped = true;
    addErrorRow(s_run.texts.stopped);
  }
  s_run.state = RUN_IDLE;

  /* Everything back as the player had it. The preview and its view are
     kept for the next runs until bench3dRunRelease: making the view again
     for each start costs memory that is not all given back. */
  if (s_run.skinChanged) {
    skinSetActive(s_run.savedSkin);
    s_run.skinChanged = false;
  }
  if (s_run.haveVsync && s_run.renderer != NULL) {
    SDL_SetRenderVSync(s_run.renderer, s_run.savedVsync);
  }
  free(s_run.map);
  s_run.map = NULL;
  free(s_run.heights);
  s_run.heights = NULL;
  free(s_run.frameMs);
  s_run.frameMs = NULL;
  s_run.frameCap = 0;
  s_run.frames = 0;
  SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
              "3D benchmark: ended with %d row(s)%s", s_run.resultCount,
              s_run.stopped ? ", stopped" : "");
}

void bench3dRunRelease(void) {
  bench3dRunStop();
  mapPreview3dDestroy(s_run.preview);
  s_run.preview = NULL;
}

/* This run's row from its frames, and on to the next. */
static void endRun(void) {
  addRow();
  s_run.index++;
  beginRun();
}

/* A run whose view gives no picture, for longer than it may. */
static bool noPictureTooLong(Uint64 now) {
  if (s_run.noPictureNs == 0) {
    s_run.noPictureNs = now;
    return false;
  }
  return now - s_run.noPictureNs > (Uint64)BENCH3D_NO_PICTURE_S * 1000000000u;
}

static void drawPicture(SDL_Renderer *renderer, SDL_Texture *tex, int w,
                        int h, int outW, int outH) {
  if (tex == NULL || w < 1 || h < 1 || outW < 1 || outH < 1) return;
  float scale = SDL_min((float)outW / (float)w, (float)outH / (float)h);
  SDL_FRect dest;
  dest.w = (float)w * scale;
  dest.h = (float)h * scale;
  dest.x = ((float)outW - dest.w) * 0.5f;
  dest.y = ((float)outH - dest.h) * 0.5f;
  SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
  SDL_RenderTexture(renderer, tex, NULL, &dest);
}

void bench3dRunFrame(SDL_Renderer *renderer, int outW, int outH) {
  s_run.frameDrew = false;
  if (s_run.state == RUN_IDLE || renderer == NULL) {
    return;
  }
  const Bench3dRunSpec *spec = &s_run.specs[s_run.index];
  Uint64 now = SDL_GetTicksNS();
  MapPreview3dFixed fixed;
  memset(&fixed, 0, sizeof fixed);
  fixed.quality = spec->quality;
  fixed.detailOn = spec->detailOn;
  fixed.detail = spec->detail;

  if (s_run.state == RUN_PREPARE) {
    if (!mapPreview3dCanDraw()) {
      addErrorRow(s_run.texts.noView);
      s_run.index++;
      beginRun();
      return;
    }
    if (now - s_run.prepareNs > (Uint64)BENCH3D_READY_MAX_S * 1000000000u) {
      addErrorRow(s_run.texts.notReady);
      s_run.index++;
      beginRun();
      return;
    }
    prepareCamera(spec->width, spec->height, &fixed.cam);
    fixed.clock = RUN_CLOCK_START;
    fixed.dt = 0.0f;
    mapPreview3dSetFixed(s_run.preview, &fixed);
    SDL_Texture *tex = mapPreview3dRender(s_run.preview, renderer,
                                          spec->width, spec->height);
    if (tex == NULL) {
      return;
    }
    /* Ready: the warm-up starts with the next frame, its clock at 0. */
    s_run.readyS = (float)(now - s_run.prepareNs) / 1.0e9f;
    s_run.startNs = 0;
    s_run.state = RUN_WARMUP;
    return;
  }

  if (s_run.startNs == 0) {
    s_run.startNs = now;
  }
  float t = (float)(now - s_run.startNs) / 1.0e9f;
  float length = runLengthS();
  if (t >= length) {
    endRun();
    return;
  }
  s_run.state = bench3dFrameCounts(t, s_run.length) ? RUN_MEASURE
                                                    : RUN_WARMUP;
  Bench3dCam cam;
  bench3dPathAt(&s_run.path, t, length, &cam);
  fixed.cam.x = cam.x;
  fixed.cam.y = cam.y;
  fixed.cam.heading = cam.heading;
  fixed.cam.slide = cam.slide;
  fixed.cam.zoom = cam.zoom;
  fixed.clock = RUN_CLOCK_START + t;
  fixed.dt = t - s_run.lastT;
  s_run.lastT = t;
  mapPreview3dSetFixed(s_run.preview, &fixed);
  SDL_Texture *tex = mapPreview3dRender(s_run.preview, renderer,
                                        spec->width, spec->height);
  if (tex == NULL) {
    if (noPictureTooLong(now)) {
      addErrorRow(s_run.texts.noPicture);
      s_run.index++;
      beginRun();
    }
    return;
  }
  s_run.noPictureNs = 0;
  s_run.frameDrew = true;
  mapPreview3dFrameStats(s_run.preview, &s_run.frameCpuMs,
                         &s_run.frameTriangles, &s_run.frameDraws);
  drawPicture(renderer, tex, spec->width, spec->height, outW, outH);
}

/* A measured frame's time. */
static void addFrame(float ms) {
  if (s_run.frames >= s_run.frameCap) {
    if (s_run.frameCap >= RUN_MAX_FRAMES) return;
    int cap = s_run.frameCap * 2;
    if (cap > RUN_MAX_FRAMES) cap = RUN_MAX_FRAMES;
    float *grown = realloc(s_run.frameMs, (size_t)cap * sizeof *grown);
    if (grown == NULL) return;
    s_run.frameMs = grown;
    s_run.frameCap = cap;
  }
  s_run.frameMs[s_run.frames++] = ms;
}

void bench3dRunPresent(SDL_Renderer *renderer) {
  Uint64 before = SDL_GetTicksNS();
  SDL_RenderPresent(renderer);
  Uint64 after = SDL_GetTicksNS();
  if (s_run.lastPresentNs != 0) {
    frameGraphAdd(&s_graph, (float)(after - s_run.lastPresentNs) / 1.0e6f,
                  (float)(after - before) / 1.0e6f);
  }
  if (s_run.state == RUN_MEASURE && s_run.lastPresentNs != 0) {
    addFrame((float)(after - s_run.lastPresentNs) / 1.0e6f);
    s_run.waitNs += (double)(after - before);
    if (s_run.frameDrew) {
      s_run.cpuMs += s_run.frameCpuMs;
      s_run.triangles += s_run.frameTriangles;
      s_run.draws += s_run.frameDraws;
      s_run.statFrames++;
    }
  }
  /* Getting ready is not timed: the warm-up's first frame starts from the
     present after it. */
  s_run.lastPresentNs =
      (s_run.state == RUN_WARMUP || s_run.state == RUN_MEASURE) ? after : 0;
}

bool bench3dRunStatus(Bench3dRunStatus *out) {
  if (out == NULL) return false;
  memset(out, 0, sizeof *out);
  if (s_run.state == RUN_IDLE || s_run.index >= s_run.count) return false;
  out->index = s_run.index;
  out->count = s_run.count;
  out->spec = &s_run.specs[s_run.index];
  out->ready = s_run.state != RUN_PREPARE;
  if (out->ready && s_run.startNs != 0) {
    float t = (float)(SDL_GetTicksNS() - s_run.startNs) / 1.0e9f;
    out->secondsLeft = runLengthS() - t;
    if (out->secondsLeft < 0.0f) out->secondsLeft = 0.0f;
  } else {
    out->secondsLeft = runLengthS();
  }
  return true;
}
