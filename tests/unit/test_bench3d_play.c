/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The recorded game the 3D benchmark plays (src/gui/sdl3/bench3d_play.h).
 *
 * The first cases need no recording: the description's text, the frames of a
 * run, the camera at a time, and what is played and compared when the
 * recording cannot be. The last three go through the viewer's own reader
 * (lv_screenLoadMapFromMemory, lv_screenSeekToTimeMs, lv_screenLogTick), the
 * one the benchmark plays the recording with: the shipped recording and its
 * description, bytes that are no recording this build reads, and two passes
 * over a run's frames, which must show the same world frame for frame.
 *
 * WB_BENCH_DATA_DIR names the folder of the shipped recording; it is
 * data/benchmark of the source tree unless the environment says otherwise.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lv_global.h"
#include "backend.h"
#include "logviewer.h"
#include "lv_log.h"
#include "lv_scene_feed.h"
#include "bench3d_play.h"
#include "test_harness.h"
#include "zip.h"

#ifndef WB_BENCH_DATA_DIR
#define WB_BENCH_DATA_DIR "data/benchmark"
#endif

#define BP_PI 3.14159265358979f

static bool bpSame(float a, float b) {
  return fabsf(a - b) < 0.0005f;
}

/* ------------------------------------------------------------------ */
/* The description                                                     */
/* ------------------------------------------------------------------ */

int run_bench3d_play_parse(void) {
  static const char text[] =
      "# a note\r\n"
      "name   Some Island, four players  \r\n"
      "\r\n"
      "quick 10 20.5 2\n"
      "full  1.5 41\n"
      "check 30 32.25 real\n"
      "camera 30 look 114.5 143 90 top 2 0\n"
      "camera 0 follow 3 chase 1\n"
      "  camera 12.25 follow 0 0.3 1.5 2.5\n"
      "camera 31 look 10 20 -90 0.5 1.25\n";
  Bench3dPlay p;
  int badLine = -1;
  int bad = bench3dPlayParse(text, sizeof text - 1, &p, &badLine);
  UT_ASSERT_MSG(bad == 0 && badLine == 0, "bad %d, first line %d", bad, badLine);
  UT_ASSERT_MSG(strcmp(p.name, "Some Island, four players") == 0, "name '%s'",
                p.name);
  UT_ASSERT(p.haveSpan[BENCH3D_QUICK] && p.haveSpan[BENCH3D_FULL]);
  UT_ASSERT(bpSame(p.spanFrom[BENCH3D_QUICK], 10.0f));
  UT_ASSERT(bpSame(p.spanTo[BENCH3D_QUICK], 20.5f));
  UT_ASSERT(p.spanTicks[BENCH3D_QUICK] == 2);
  UT_ASSERT(bpSame(p.spanFrom[BENCH3D_FULL], 1.5f));
  UT_ASSERT(bpSame(p.spanTo[BENCH3D_FULL], 41.0f));
  /* With no ticks a frame given a run plays at the game's own speed, as it
     does with "real" or 0. */
  UT_ASSERT(p.spanTicks[BENCH3D_FULL] == BENCH3D_STEP_REAL);
  UT_ASSERT(p.haveSpan[BENCH3D_CHECK]);
  UT_ASSERT(p.spanTicks[BENCH3D_CHECK] == BENCH3D_STEP_REAL);
  {
    static const char zero[] = "quick 1 9 0\nfull 1 9 5\n";
    Bench3dPlay z;
    UT_ASSERT(bench3dPlayParse(zero, sizeof zero - 1, &z, NULL) == 0);
    UT_ASSERT(z.spanTicks[BENCH3D_QUICK] == BENCH3D_STEP_REAL);
    UT_ASSERT(z.spanTicks[BENCH3D_FULL] == 5);
  }

  /* The camera's lines in order of time, whatever order they were written
     in. */
  UT_ASSERT_MSG(p.keyCount == 4, "%d camera lines", p.keyCount);
  UT_ASSERT(bpSame(p.keys[0].t, 0.0f) && p.keys[0].slot == 3);
  UT_ASSERT(bpSame(p.keys[0].slide, 0.0f) && bpSame(p.keys[0].zoom, 1.0f));
  UT_ASSERT(bpSame(p.keys[0].glide, BENCH3D_PLAY_DEFAULT_GLIDE));
  UT_ASSERT(bpSame(p.keys[1].t, 12.25f) && p.keys[1].slot == 0);
  UT_ASSERT(bpSame(p.keys[1].slide, 0.3f) && bpSame(p.keys[1].zoom, 1.5f));
  UT_ASSERT(bpSame(p.keys[1].glide, 2.5f));
  UT_ASSERT(bpSame(p.keys[2].t, 30.0f) && p.keys[2].slot == -1);
  UT_ASSERT(bpSame(p.keys[2].x, 114.5f) && bpSame(p.keys[2].y, 143.0f));
  UT_ASSERT(bpSame(p.keys[2].heading, BP_PI * 0.5f));
  UT_ASSERT(bpSame(p.keys[2].slide, 1.0f) && bpSame(p.keys[2].zoom, 2.0f));
  UT_ASSERT(bpSame(p.keys[2].glide, 0.0f));
  /* A facing below 0 is brought round. */
  UT_ASSERT(bpSame(p.keys[3].heading, BP_PI * 1.5f));
  UT_ASSERT(bpSame(p.keys[3].glide, BENCH3D_PLAY_DEFAULT_GLIDE));

  /* Lines that cannot be read are left out and counted, and the rest is
     still read. */
  static const char faulty[] =
      "name Fine\n"
      "quick 20 10\n"              /* 2: ends before it starts */
      "full 5 30 9\n"              /* 3: more ticks a frame than allowed */
      "camera 5 follow 16 chase 1\n" /* 4: no such player */
      "camera 6 look 10 10 0 1.5 1\n" /* 5: tilt past straight down */
      "camera 7 orbit 0 chase 1\n" /* 6: no such kind */
      "sideways 1 2\n"             /* 7: no such line */
      "camera 8 follow 2 top 3\n"
      "quick 1,5 9\n"              /* 9: a comma is not a point */
      "check 1 9 -1\n"             /* 10: fewer than no ticks a frame */
      "check 1 9 realtime\n";      /* 11: "real" is the word */
  bad = bench3dPlayParse(faulty, sizeof faulty - 1, &p, &badLine);
  UT_ASSERT_MSG(bad == 9 && badLine == 2, "bad %d, first line %d", bad, badLine);
  UT_ASSERT(strcmp(p.name, "Fine") == 0);
  UT_ASSERT(!p.haveSpan[BENCH3D_QUICK] && !p.haveSpan[BENCH3D_FULL]);
  UT_ASSERT(!p.haveSpan[BENCH3D_CHECK]);
  UT_ASSERT(p.keyCount == 1 && p.keys[0].slot == 2);
  UT_ASSERT(bpSame(p.keys[0].slide, 1.0f) && bpSame(p.keys[0].zoom, 3.0f));

  /* A line too long to hold is one bad line, not several. */
  char longText[1200];
  memset(longText, 'x', sizeof longText);
  memcpy(longText, "name ", 5);
  longText[sizeof longText - 2] = '\n';
  longText[sizeof longText - 1] = '\0';
  bad = bench3dPlayParse(longText, sizeof longText - 1, &p, &badLine);
  UT_ASSERT_MSG(bad == 1 && badLine == 1, "bad %d, first line %d", bad, badLine);

  /* More camera lines than there is room for: the first ones are kept. */
  char many[BENCH3D_PLAY_KEYS_MAX * 40 + 400];
  size_t n = 0;
  for (int i = 0; i < BENCH3D_PLAY_KEYS_MAX + 3; i++) {
    n += (size_t)snprintf(many + n, sizeof many - n,
                          "camera %d follow 1 chase 1\n", i);
  }
  bad = bench3dPlayParse(many, n, &p, &badLine);
  UT_ASSERT_MSG(bad == 3 && badLine == BENCH3D_PLAY_KEYS_MAX + 1,
                "bad %d, first line %d", bad, badLine);
  UT_ASSERT(p.keyCount == BENCH3D_PLAY_KEYS_MAX);
  return 0;
}

int run_bench3d_play_defaults(void) {
  Bench3dPlay p, q;
  memset(&p, 0x5a, sizeof p);
  bench3dPlayDefaults(&p);
  UT_ASSERT(p.name[0] == '\0');
  UT_ASSERT(!p.haveSpan[BENCH3D_QUICK] && !p.haveSpan[BENCH3D_FULL]);
  UT_ASSERT(p.spanTicks[BENCH3D_QUICK] == BENCH3D_STEP_REAL &&
            p.spanTicks[BENCH3D_FULL] == BENCH3D_STEP_REAL &&
            p.spanTicks[BENCH3D_CHECK] == BENCH3D_STEP_REAL);
  /* No description: the camera follows player 0 as the Log Viewer opens. */
  UT_ASSERT(p.keyCount == 1 && p.keys[0].slot == 0);
  UT_ASSERT(bpSame(p.keys[0].slide, BENCH3D_PLAY_DEFAULT_SLIDE));
  UT_ASSERT(bpSame(p.keys[0].zoom, BENCH3D_PLAY_DEFAULT_ZOOM));

  /* No text, empty text, and text with no line that says anything are the
     defaults. */
  int badLine = 7;
  memset(&q, 0x5a, sizeof q);
  UT_ASSERT(bench3dPlayParse(NULL, 0, &q, &badLine) == 0 && badLine == 0);
  UT_ASSERT(memcmp(&p, &q, sizeof p) == 0);
  memset(&q, 0x5a, sizeof q);
  UT_ASSERT(bench3dPlayParse("", 0, &q, NULL) == 0);
  UT_ASSERT(memcmp(&p, &q, sizeof p) == 0);
  static const char notes[] = "# nothing here\n\n   \n# or here";
  memset(&q, 0x5a, sizeof q);
  UT_ASSERT(bench3dPlayParse(notes, sizeof notes - 1, &q, NULL) == 0);
  UT_ASSERT(memcmp(&p, &q, sizeof p) == 0);

  Bench3dPlayCam cam;
  for (float t = 0.0f; t < 100.0f; t += 12.5f) {
    bench3dPlayCamAt(&p, t, &cam);
    UT_ASSERT(cam.toSlot == 0 && cam.fromSlot == 0 && bpSame(cam.share, 1.0f));
    UT_ASSERT(bpSame(cam.slide, BENCH3D_PLAY_DEFAULT_SLIDE));
    UT_ASSERT(bpSame(cam.zoom, BENCH3D_PLAY_DEFAULT_ZOOM));
  }
  /* Nothing to read from: still a camera that can be drawn with. */
  bench3dPlayCamAt(NULL, 3.0f, &cam);
  UT_ASSERT(cam.toSlot == -1 && bpSame(cam.zoom, BENCH3D_PLAY_DEFAULT_ZOOM));
  return 0;
}

/* ------------------------------------------------------------------ */
/* The frames of a run                                                 */
/* ------------------------------------------------------------------ */

int run_bench3d_play_span(void) {
  Bench3dPlay p;
  Bench3dSpan s;
  static const char text[] = "quick 19.5 39.5 2\nfull 3 43 1\n";
  UT_ASSERT(bench3dPlayParse(text, sizeof text - 1, &p, NULL) == 0);

  /* A fixed number of ticks a frame. Quick: 20 s at two ticks a frame is
     500 frames, after a warm-up of the 1.5 s before it. */
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 61000u, &s));
  UT_ASSERT(!bench3dSpanRealTime(&s));
  UT_ASSERT_MSG(s.stepTicks == 2 && s.measureFrames == 500 &&
                s.warmupFrames == 37,
                "ticks %d, %d + %d frames", s.stepTicks, s.warmupFrames,
                s.measureFrames);
  UT_ASSERT_MSG(s.fromMs == 19500u && s.seekMs == 19500u - 37u * 40u &&
                s.toMs == 19500u + 499u * 40u,
                "seek %u from %u to %u", s.seekMs, s.fromMs, s.toMs);
  UT_ASSERT(bench3dSpanFrames(&s) == 537);
  UT_ASSERT(bpSame(bench3dSpanStepSeconds(&s), 0.04f));
  UT_ASSERT(bpSame(bench3dSpanSeconds(&s), 537.0f * 0.04f));
  /* Each frame is one step on from the last, the warm-up's last frame one
     step before the first measured one. */
  UT_ASSERT(bench3dSpanFrameMs(&s, 0) == s.seekMs);
  UT_ASSERT(bench3dSpanFrameMs(&s, 1) == s.seekMs + 40u);
  UT_ASSERT(bench3dSpanFrameMs(&s, s.warmupFrames) == s.fromMs);
  UT_ASSERT(bench3dSpanFrameMs(&s, 536) == s.toMs);
  UT_ASSERT(bench3dSpanFrameMs(&s, -4) == s.seekMs);
  UT_ASSERT(bench3dSpanFrameMs(&s, 9999) == s.toMs);
  /* Every moment is a whole tick, and inside the recording. */
  for (int i = 0; i < bench3dSpanFrames(&s); i++) {
    uint32_t ms = bench3dSpanFrameMs(&s, i);
    UT_ASSERT(ms % BENCH3D_TICK_MS == 0 && ms <= 61000u);
  }

  /* Full: 40 s at a tick a frame is 2000 frames; the 3 s warm-up fits
     exactly in what is before it. */
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_FULL, 61000u, &s));
  UT_ASSERT_MSG(s.stepTicks == 1 && s.measureFrames == 2000 &&
                s.warmupFrames == 150 && s.seekMs == 0 && s.fromMs == 3000u &&
                s.toMs == 3000u + 1999u * 20u,
                "ticks %d, %d + %d frames, seek %u from %u to %u", s.stepTicks,
                s.warmupFrames, s.measureFrames, s.seekMs, s.fromMs, s.toMs);

  /* Two calls give the same frames: a run is a function of the description,
     the length and the recording's length alone. */
  Bench3dSpan again;
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_FULL, 61000u, &again));
  UT_ASSERT(memcmp(&s, &again, sizeof s) == 0);

  /* The automatic quality check: with no line of its own, the middle 2.25 s
     of Quick's part at Quick's two ticks a frame, 56 frames after a warm-up
     of the 0.75 s before them; with one, its own part. */
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_CHECK, 61000u, &s));
  UT_ASSERT_MSG(s.stepTicks == 2 && s.measureFrames == 56 &&
                s.warmupFrames == 18 && s.fromMs == 28340u &&
                s.toMs == 28340u + 55u * 40u,
                "ticks %d, %d + %d frames from %u to %u", s.stepTicks,
                s.warmupFrames, s.measureFrames, s.fromMs, s.toMs);
  {
    static const char check[] = "quick 19.5 39.5 2\ncheck 30 35 1\n";
    Bench3dPlay own;
    UT_ASSERT(bench3dPlayParse(check, sizeof check - 1, &own, NULL) == 0);
    UT_ASSERT(bench3dPlaySpan(&own, BENCH3D_CHECK, 61000u, &s));
    UT_ASSERT_MSG(s.stepTicks == 1 && s.measureFrames == 250 &&
                  s.warmupFrames == 37 && s.fromMs == 30000u,
                  "ticks %d, %d + %d frames from %u", s.stepTicks,
                  s.warmupFrames, s.measureFrames, s.fromMs);
  }

  /* At the game's own speed a run is a stretch of the game, not frames: the
     span's moments in whole ticks, the warm-up the 1.5 s before it. */
  {
    static const char real[] = "quick 19.5 27.51 real\nfull 3 23\n";
    Bench3dPlay rp;
    UT_ASSERT(bench3dPlayParse(real, sizeof real - 1, &rp, NULL) == 0);
    UT_ASSERT(bench3dPlaySpan(&rp, BENCH3D_QUICK, 61000u, &s));
    UT_ASSERT(bench3dSpanRealTime(&s) && s.stepTicks == BENCH3D_STEP_REAL);
    UT_ASSERT_MSG(s.seekMs == 18000u && s.fromMs == 19500u &&
                  s.toMs == 27500u && s.warmupFrames == 0 &&
                  s.measureFrames == 0,
                  "seek %u from %u to %u, %d + %d", s.seekMs, s.fromMs,
                  s.toMs, s.warmupFrames, s.measureFrames);
    UT_ASSERT(bpSame(bench3dSpanSeconds(&s), 9.5f));
    UT_ASSERT(bench3dSpanFrames(&s) == 0);
    UT_ASSERT(bench3dPlaySpan(&rp, BENCH3D_FULL, 61000u, &s));
    UT_ASSERT(s.seekMs == 0 && s.fromMs == 3000u && s.toMs == 23000u);
    /* The check's part inside Quick's keeps Quick's speed. */
    UT_ASSERT(bench3dPlaySpan(&rp, BENCH3D_CHECK, 61000u, &s));
    UT_ASSERT_MSG(bench3dSpanRealTime(&s) && s.fromMs == 22360u &&
                  s.toMs == 24620u && s.seekMs == 21620u,
                  "seek %u from %u to %u", s.seekMs, s.fromMs, s.toMs);
    /* Cut at the recording's end. */
    UT_ASSERT(bench3dPlaySpan(&rp, BENCH3D_FULL, 15010u, &s));
    UT_ASSERT(s.fromMs == 3000u && s.toMs == 15000u);
  }

  /* A span that runs past the recording's end is cut at it; the warm-up is
     what there is before the span when that is less than its length. */
  static const char late[] = "quick 0.5 100 1\n";
  UT_ASSERT(bench3dPlayParse(late, sizeof late - 1, &p, NULL) == 0);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 10010u, &s));
  UT_ASSERT_MSG(s.seekMs == 0 && s.fromMs == 500u && s.warmupFrames == 25 &&
                s.measureFrames == 475 && s.toMs == 500u + 474u * 20u,
                "seek %u from %u to %u, %d + %d", s.seekMs, s.fromMs, s.toMs,
                s.warmupFrames, s.measureFrames);
  static const char lateReal[] = "quick 0.5 100\n";
  UT_ASSERT(bench3dPlayParse(lateReal, sizeof lateReal - 1, &p, NULL) == 0);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 10010u, &s));
  UT_ASSERT_MSG(s.seekMs == 0 && s.fromMs == 500u && s.toMs == 10000u,
                "seek %u from %u to %u", s.seekMs, s.fromMs, s.toMs);

  /* A span that is not in this recording at all (a description left beside
     a shorter recording) is not used: the run falls back to the part chosen
     by the recording's length. */
  static const char stale[] = "quick 80 95\nfull 70 99 2\n";
  UT_ASSERT(bench3dPlayParse(stale, sizeof stale - 1, &p, NULL) == 0);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 30000u, &s));
  UT_ASSERT(s.toMs <= 30000u && s.fromMs >= 1500u);

  /* No description: at the game's own speed, Quick the 8 s in the middle of
     what the warm-up leaves and Full 20 s from the warm-up's end, as long as
     the fixed scene's runs, or what there is. */
  bench3dPlayDefaults(&p);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 61000u, &s));
  UT_ASSERT_MSG(bench3dSpanRealTime(&s) && s.fromMs == 27240u &&
                s.toMs == 35240u && s.seekMs == 25740u,
                "seek %u from %u to %u", s.seekMs, s.fromMs, s.toMs);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_FULL, 61000u, &s));
  UT_ASSERT(s.fromMs == 3000u && s.toMs == 23000u && s.seekMs == 0);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_FULL, 20000u, &s));
  UT_ASSERT(s.fromMs == 3000u && s.toMs == 20000u);
  /* A short recording: the warm-up takes no more than half of it. */
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_FULL, 4000u, &s));
  UT_ASSERT_MSG(s.fromMs == 2000u && s.toMs == 4000u && s.seekMs == 0,
                "seek %u from %u to %u", s.seekMs, s.fromMs, s.toMs);

  /* Too short to measure: no run, and the benchmark draws its fixed scene. */
  UT_ASSERT(!bench3dPlaySpan(&p, BENCH3D_QUICK, 1999u, &s));
  UT_ASSERT(s.measureFrames == 0 && s.warmupFrames == 0 && s.toMs == 0);
  UT_ASSERT(!bench3dPlaySpan(&p, BENCH3D_QUICK, 0u, &s));
  UT_ASSERT(!bench3dPlaySpan(NULL, BENCH3D_QUICK, 61000u, &s));
  UT_ASSERT(!bench3dPlaySpan(&p, BENCH3D_QUICK, 61000u, NULL));

  /* How long the runs are reckoned to take, with the time to get ready: at
     a fixed number of ticks a frame their frames at the plan's rate; at the
     game's own speed the seconds of the game they play, which is what the
     fixed scene's runs of the same length take. */
  UT_ASSERT(bench3dPlayParse(text, sizeof text - 1, &p, NULL) == 0);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 61000u, &s));
  UT_ASSERT(bench3dSpanPlanSeconds(&s, 0) == 0);
  UT_ASSERT_MSG(bench3dSpanPlanSeconds(&s, 1) ==
                    (int)ceilf(537.0f / BENCH3D_SPAN_PLAN_FPS +
                               BENCH3D_READY_ALLOW_S),
                "%d s", bench3dSpanPlanSeconds(&s, 1));
  UT_ASSERT(bench3dSpanPlanSeconds(&s, 4) >= 4 * 13 &&
            bench3dSpanPlanSeconds(&s, 4) <= 4 * 14);
  bench3dPlayDefaults(&p);
  for (int length = BENCH3D_QUICK; length <= BENCH3D_FULL; length++) {
    UT_ASSERT(bench3dPlaySpan(&p, length, 61000u, &s));
    for (int runs = 1; runs <= 5; runs++) {
      UT_ASSERT_MSG(bench3dSpanPlanSeconds(&s, runs) ==
                        bench3dPlanSeconds(runs, length),
                    "length %d, %d runs: %d s, the fixed scene %d s", length,
                    runs, bench3dSpanPlanSeconds(&s, runs),
                    bench3dPlanSeconds(runs, length));
    }
  }
  return 0;
}

int run_bench3d_play_clock(void) {
  static const char text[] = "quick 10 12\n";
  Bench3dPlay p;
  Bench3dSpan s;
  Bench3dPlayClock c;
  float world = -1.0f;
  UT_ASSERT(bench3dPlayParse(text, sizeof text - 1, &p, NULL) == 0);
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, 61000u, &s));
  UT_ASSERT(s.seekMs == 8500u && s.fromMs == 10000u && s.toMs == 12000u);

  /* It starts at the warm-up's first moment, which is not measured. */
  bench3dPlayClockStart(&s, &c);
  UT_ASSERT(c.tickMs == 8500u && c.ms == 8500.0);
  UT_ASSERT(!bench3dPlayClockMeasures(&s, &c) && !bench3dPlayClockDone(&s, &c));

  /* The first frame: no time, no tick, the world still. */
  UT_ASSERT(bench3dPlayClockStep(&s, &c, 0.0f, &world) == 0);
  UT_ASSERT(world == 0.0f && c.tickMs == 8500u);

  /* Frames faster than ticks: the world goes on by each frame's time and
     the recording steps a tick once 20 ms of them have gone by. */
  int ticks = 0;
  for (int i = 0; i < 4; i++) {
    ticks += bench3dPlayClockStep(&s, &c, 0.007f, &world);
    UT_ASSERT(bpSame(world, 0.007f));
  }
  UT_ASSERT_MSG(ticks == 1 && c.tickMs == 8520u, "%d ticks, at %u", ticks,
                c.tickMs);
  UT_ASSERT(fabs(c.ms - 8528.0) < 0.01);

  /* A slow frame steps several ticks; one longer than the most a frame may
     catch up moves the game on by that much and no more. */
  UT_ASSERT(bench3dPlayClockStep(&s, &c, 0.065f, &world) == 3);
  UT_ASSERT(c.tickMs == 8580u && bpSame(world, 0.065f));
  int most = BENCH3D_STEP_TICKS_MAX;
  UT_ASSERT(bench3dPlayClockStep(&s, &c, 5.0f, &world) == most);
  UT_ASSERT(bpSame(world, (float)(most * BENCH3D_TICK_MS) / 1000.0f));
  UT_ASSERT(c.tickMs == 8580u + (uint32_t)most * BENCH3D_TICK_MS);
  /* And no time, or time going back, moves nothing. */
  double was = c.ms;
  UT_ASSERT(bench3dPlayClockStep(&s, &c, -1.0f, &world) == 0);
  UT_ASSERT(world == 0.0f && c.ms == was);

  /* At 64 frames a second (a frame time a float holds exactly) the game
     keeps its own pace: the measured part starts at fromMs and the last
     frame shows toMs exactly. */
  bench3dPlayClockStart(&s, &c);
  int frames = 0, measured = 0, stepped = 0;
  double worldSum = 0.0;
  while (!bench3dPlayClockDone(&s, &c) && frames < 100000) {
    stepped += bench3dPlayClockStep(&s, &c, 1.0f / 64.0f, &world);
    worldSum += world;
    frames++;
    if (bench3dPlayClockMeasures(&s, &c)) measured++;
    UT_ASSERT(c.tickMs <= c.ms && c.ms - c.tickMs < BENCH3D_TICK_MS);
  }
  UT_ASSERT(c.ms == 12000.0 && c.tickMs == 12000u);
  UT_ASSERT(stepped == (12000 - 8500) / BENCH3D_TICK_MS);
  UT_ASSERT(fabs(worldSum - 3.5) < 0.001);
  /* 3.5 s at 64 a second; the measured part from the frame that shows
     10 s exactly to the one that shows 12 s. */
  UT_ASSERT_MSG(frames == 224 && measured == 129, "%d frames, %d measured",
                frames, measured);

  /* At 4 frames a second the game is held to 10 a second's worth of
     catching up: the same stretch, in more of the computer's time. */
  bench3dPlayClockStart(&s, &c);
  frames = 0;
  while (!bench3dPlayClockDone(&s, &c) && frames < 100000) {
    UT_ASSERT(bench3dPlayClockStep(&s, &c, 0.25f, NULL) <=
              BENCH3D_STEP_TICKS_MAX);
    frames++;
  }
  UT_ASSERT_MSG(frames == 35, "%d frames", frames);
  UT_ASSERT(c.ms == 12000.0);

  /* Nothing to step. */
  UT_ASSERT(bench3dPlayClockStep(NULL, &c, 0.1f, &world) == 0 && world == 0.0f);
  UT_ASSERT(bench3dPlayClockDone(NULL, &c));
  return 0;
}

/* ------------------------------------------------------------------ */
/* The camera at a time                                                */
/* ------------------------------------------------------------------ */

int run_bench3d_play_camera(void) {
  static const char text[] =
      "camera 0 follow 0 0.2 1 0\n"
      "camera 10 look 100 50 90 1 3 2\n"
      "camera 20 follow 4 0.4 2 0\n";
  Bench3dPlay p;
  Bench3dPlayCam c, d;
  UT_ASSERT(bench3dPlayParse(text, sizeof text - 1, &p, NULL) == 0);

  /* Before and at the first line, and up to the second: on player 0. */
  bench3dPlayCamAt(&p, -5.0f, &c);
  UT_ASSERT(c.toSlot == 0 && bpSame(c.share, 1.0f) && bpSame(c.slide, 0.2f));
  bench3dPlayCamAt(&p, 9.99f, &c);
  UT_ASSERT(c.toSlot == 0 && bpSame(c.share, 1.0f) && bpSame(c.zoom, 1.0f));

  /* The second line's glide: from the tank to the place over 2 s, level at
     both ends and half way in the middle, the tilt and zoom with it. */
  bench3dPlayCamAt(&p, 10.0f, &c);
  UT_ASSERT(c.fromSlot == 0 && c.toSlot == -1 && bpSame(c.share, 0.0f));
  UT_ASSERT(bpSame(c.toX, 100.0f) && bpSame(c.toY, 50.0f));
  UT_ASSERT(bpSame(c.toHeading, BP_PI * 0.5f));
  UT_ASSERT(bpSame(c.slide, 0.2f) && bpSame(c.zoom, 1.0f));
  bench3dPlayCamAt(&p, 11.0f, &c);
  UT_ASSERT(bpSame(c.share, 0.5f) && bpSame(c.slide, 0.6f) &&
            bpSame(c.zoom, 2.0f));
  bench3dPlayCamAt(&p, 10.5f, &c);
  UT_ASSERT(c.share > 0.1f && c.share < 0.2f);
  bench3dPlayCamAt(&p, 12.0f, &c);
  UT_ASSERT(bpSame(c.share, 1.0f) && bpSame(c.slide, 1.0f) &&
            bpSame(c.zoom, 3.0f));
  bench3dPlayCamAt(&p, 19.0f, &c);
  UT_ASSERT(c.toSlot == -1 && bpSame(c.share, 1.0f));

  /* A glide of 0 is a cut. */
  bench3dPlayCamAt(&p, 20.0f, &c);
  UT_ASSERT(c.toSlot == 4 && bpSame(c.share, 1.0f) && bpSame(c.slide, 0.4f) &&
            bpSame(c.zoom, 2.0f));
  bench3dPlayCamAt(&p, 500.0f, &c);
  UT_ASSERT(c.toSlot == 4 && bpSame(c.share, 1.0f));

  /* The same time gives the same camera, every time. */
  for (float t = 0.0f; t < 25.0f; t += 0.37f) {
    bench3dPlayCamAt(&p, t, &c);
    bench3dPlayCamAt(&p, t, &d);
    UT_ASSERT(memcmp(&c, &d, sizeof c) == 0);
    UT_ASSERT(c.share >= 0.0f && c.share <= 1.0f);
    UT_ASSERT(c.slide >= 0.2f - 0.0005f && c.slide <= 1.0f + 0.0005f);
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* What is played, and what may be compared                            */
/* ------------------------------------------------------------------ */

int run_bench3d_play_source(void) {
  /* The recording only when it was asked for and opened; the fixed scene in
     its place for every reason it could not be. */
  UT_ASSERT(bench3dSourcePlayed(BENCH3D_SOURCE_RECORDING, BENCH3D_REC_OK) ==
            BENCH3D_SOURCE_RECORDING);
  UT_ASSERT(bench3dSourcePlayed(BENCH3D_SOURCE_RECORDING,
                                BENCH3D_REC_MISSING) == BENCH3D_SOURCE_SCENE);
  UT_ASSERT(bench3dSourcePlayed(BENCH3D_SOURCE_RECORDING,
                                BENCH3D_REC_UNREADABLE) == BENCH3D_SOURCE_SCENE);
  UT_ASSERT(bench3dSourcePlayed(BENCH3D_SOURCE_RECORDING, BENCH3D_REC_BUSY) ==
            BENCH3D_SOURCE_SCENE);
  UT_ASSERT(bench3dSourcePlayed(BENCH3D_SOURCE_SCENE, BENCH3D_REC_OK) ==
            BENCH3D_SOURCE_SCENE);
  UT_ASSERT(bench3dSourcePlayed(BENCH3D_SOURCE_SCENE, BENCH3D_REC_MISSING) ==
            BENCH3D_SOURCE_SCENE);

  UT_ASSERT(bench3dSourcesComparable(BENCH3D_SOURCE_RECORDING,
                                     BENCH3D_SOURCE_RECORDING));
  UT_ASSERT(bench3dSourcesComparable(BENCH3D_SOURCE_SCENE,
                                     BENCH3D_SOURCE_SCENE));
  UT_ASSERT(!bench3dSourcesComparable(BENCH3D_SOURCE_RECORDING,
                                      BENCH3D_SOURCE_SCENE));
  UT_ASSERT(!bench3dSourcesComparable(BENCH3D_SOURCE_SCENE,
                                      BENCH3D_SOURCE_RECORDING));
  UT_ASSERT(!bench3dSourcesComparable(7, 7));
  UT_ASSERT(!bench3dSourcesComparable(-1, -1));

  /* The "last run" of one source is never a run of the other. */
  Bench3dResult rows[5];
  memset(rows, 0, sizeof rows);
  rows[0].ok = true;  rows[0].source = BENCH3D_SOURCE_RECORDING;
  rows[1].ok = true;  rows[1].source = BENCH3D_SOURCE_SCENE;
  rows[2].ok = true;  rows[2].source = BENCH3D_SOURCE_RECORDING;
  rows[3].ok = false; rows[3].source = BENCH3D_SOURCE_RECORDING;
  rows[4].ok = true;  rows[4].source = BENCH3D_SOURCE_SCENE;
  UT_ASSERT(bench3dLastFinished(rows, 5) == 4);
  UT_ASSERT(bench3dLastFinishedOf(rows, 5, BENCH3D_SOURCE_SCENE) == 4);
  UT_ASSERT(bench3dLastFinishedOf(rows, 5, BENCH3D_SOURCE_RECORDING) == 2);
  UT_ASSERT(bench3dLastFinishedOf(rows, 4, BENCH3D_SOURCE_SCENE) == 1);
  UT_ASSERT(bench3dLastFinishedOf(rows, 1, BENCH3D_SOURCE_SCENE) == -1);
  UT_ASSERT(bench3dLastFinishedOf(rows, 0, BENCH3D_SOURCE_RECORDING) == -1);
  UT_ASSERT(bench3dLastFinishedOf(NULL, 5, BENCH3D_SOURCE_RECORDING) == -1);
  rows[2].ok = false;
  rows[0].ok = false;
  UT_ASSERT(bench3dLastFinishedOf(rows, 5, BENCH3D_SOURCE_RECORDING) == -1);
  return 0;
}

/* ------------------------------------------------------------------ */
/* Through the viewer's reader                                         */
/* ------------------------------------------------------------------ */

static const char *bpDataDir(void) {
  const char *dir = getenv("WB_BENCH_DATA_DIR");
  return (dir != NULL && dir[0] != '\0') ? dir : WB_BENCH_DATA_DIR;
}

static uint8_t *bpReadFile(const char *path, size_t *outLen) {
  FILE *f = fopen(path, "rb");
  long sz;
  uint8_t *buf;

  *outLen = 0;
  if (f == NULL) return NULL;
  fseek(f, 0, SEEK_END);
  sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0) {
    fclose(f);
    return NULL;
  }
  buf = (uint8_t *)malloc((size_t)sz);
  if (buf != NULL && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
    free(buf);
    buf = NULL;
  }
  fclose(f);
  if (buf != NULL) *outLen = (size_t)sz;
  return buf;
}

/* Opens bytes as the benchmark's player does through the embedded viewer:
 * a reader with the lobby hidden. The bytes are the reader's from the call
 * on, whether or not it takes them. NULL when they are no recording. */
static LogViewerState *bpOpen(uint8_t *bytes, size_t len) {
  LogViewerState *lv = lv_decoderCreate(false);
  if (lv == NULL) {
    free(bytes);
    return NULL;
  }
  lv_screenSetSizeX(20);
  lv_screenSetSizeY(15);
  lv_screenSetHideLobby(1);
  if (lv_screenLoadMapFromMemory(bytes, len) != TRUE) {
    lv_decoderDestroy(lv);
    return NULL;
  }
  return lv;
}

static LogViewerState *bpOpenShipped(void) {
  char path[600];
  size_t len = 0;
  snprintf(path, sizeof path, "%s/benchmark.wbv", bpDataDir());
  uint8_t *bytes = bpReadFile(path, &len);
  if (bytes == NULL) {
    fprintf(stderr, "  %s could not be read\n", path);
    return NULL;
  }
  return bpOpen(bytes, len);
}

/* The length of the open recording as the embedded viewer reports it. */
static uint32_t bpTotalMs(void) {
  size_t pos = 0, size = 0;
  uint32_t cur = 0, total = 0;
  lv_screenGetLogProgress(&pos, &size, &cur, &total);
  return total;
}

static uint32_t bpNowMs(void) {
  size_t pos = 0, size = 0;
  uint32_t cur = 0, total = 0;
  lv_screenGetLogProgress(&pos, &size, &cur, &total);
  return cur;
}

int run_bench3d_play_shipped(void) {
  /* The description that ships beside the recording reads whole. */
  char path[600];
  size_t len = 0;
  snprintf(path, sizeof path, "%s/benchmark.txt", bpDataDir());
  uint8_t *text = bpReadFile(path, &len);
  UT_ASSERT_MSG(text != NULL, "%s could not be read", path);
  Bench3dPlay p;
  int badLine = 0;
  int bad = bench3dPlayParse((const char *)text, len, &p, &badLine);
  free(text);
  UT_ASSERT_MSG(bad == 0, "%d line(s) of %s not read, the first line %d", bad,
                path, badLine);
  UT_ASSERT(p.name[0] != '\0');
  UT_ASSERT(p.haveSpan[BENCH3D_QUICK] && p.haveSpan[BENCH3D_FULL] &&
            p.haveSpan[BENCH3D_CHECK]);
  UT_ASSERT(p.keyCount >= 1);

  /* The recording opens in this build's reader, and every length of run is
     inside it as the description gives it: at the game's own speed, and as
     long as the fixed scene's run of that length, so the box's "about 10 s"
     and "about 25 s" and its reckoning of minutes hold for both. */
  LogViewerState *lv = bpOpenShipped();
  UT_ASSERT_MSG(lv != NULL, "the shipped recording did not open");
  uint32_t total = bpTotalMs();
  UT_ASSERT_MSG(total >= 30000u, "the recording is %u ms long", total);
  for (int length = BENCH3D_QUICK; length <= BENCH3D_CHECK; length++) {
    Bench3dSpan s;
    UT_ASSERT(bench3dPlaySpan(&p, length, total, &s));
    UT_ASSERT_MSG(s.fromMs == (uint32_t)(p.spanFrom[length] * 1000.0f + 0.5f),
                  "length %d measures from %u ms", length, s.fromMs);
    UT_ASSERT(s.toMs <= total && s.toMs > s.fromMs);
    UT_ASSERT(s.stepTicks == p.spanTicks[length]);
    UT_ASSERT(bench3dSpanRealTime(&s));
    uint32_t measureMs =
        (uint32_t)(bench3dMeasureSeconds(length) * 1000.0f + 0.5f);
    uint32_t warmMs =
        (uint32_t)(bench3dWarmupSeconds(length) * 1000.0f + 0.5f);
    /* To the tick: the check's 2.25 s and 0.75 s are not whole ticks. */
    UT_ASSERT_MSG(s.toMs - s.fromMs <= measureMs &&
                      s.toMs - s.fromMs + BENCH3D_TICK_MS > measureMs &&
                      s.fromMs - s.seekMs <= warmMs &&
                      s.fromMs - s.seekMs + BENCH3D_TICK_MS > warmMs,
                  "length %d plays %u ms after %u ms of warm-up, the fixed "
                  "scene %u after %u", length, s.toMs - s.fromMs,
                  s.fromMs - s.seekMs, measureMs, warmMs);
    /* The camera's lines are all inside the recording, and none is so near
       the one before that its glide is cut short. */
    for (int i = 0; i < p.keyCount; i++) {
      UT_ASSERT(p.keys[i].t * 1000.0f <= (float)total);
      if (i > 0) {
        UT_ASSERT_MSG(p.keys[i].t >= p.keys[i - 1].t + p.keys[i - 1].glide,
                      "camera line at %g s starts inside the glide before it",
                      (double)p.keys[i].t);
      }
    }
  }
  /* The player the camera follows by default is in the game. */
  char name[64];
  UT_ASSERT(lv_screenGetLoggedPlayerName(0, name, sizeof name) == TRUE);
  lv_decoderDestroy(lv);
  return 0;
}

/* A recording's header and one snapshot with nothing on the map, as the
 * reader takes them (test_replay_version_compat.c has the layout). */
typedef struct {
  uint8_t buf[512];
  size_t  len;
} BpLog;

static void bpPut(BpLog *b, const void *bytes, size_t n) {
  memcpy(b->buf + b->len, bytes, n);
  b->len += n;
}

static void bpPutU8(BpLog *b, uint8_t v) {
  bpPut(b, &v, 1);
}

static void bpPutZeros(BpLog *b, size_t n) {
  memset(b->buf + b->len, 0, n);
  b->len += n;
}

static void bpPutLog(BpLog *b, uint8_t version) {
  static const uint8_t mapRun[5] = {5, 0, 0, 2, (8 << 4) | GRASS};
  static const uint8_t mapTerminator[4] = {4, 255, 255, 255};
  b->len = 0;
  bpPut(b, "WBOLOMOV", 8);
  bpPutU8(b, version);
  bpPutU8(b, 4);
  bpPut(b, "Test", 4);
  bpPutU8(b, 1);            /* game type */
  bpPutU8(b, 0);            /* hidden mines */
  bpPutU8(b, 0);            /* ai */
  bpPutU8(b, 0);            /* password */
  bpPutU8(b, MAX_TANKS);    /* max players */
  bpPutU8(b, 2); bpPutU8(b, 2); bpPutU8(b, 2);   /* game version */
  bpPutZeros(b, 4 + 2);     /* ip + port */
  bpPutZeros(b, 4);         /* create time */
  bpPutZeros(b, 32);        /* WBN key */
  bpPutU8(b, LOG_SNAPSHOT);
  bpPutZeros(b, 8);         /* start delay + length */
  bpPutU8(b, 1); bpPutU8(b, 0);   /* pillboxes: count 0 */
  bpPutU8(b, 1); bpPutU8(b, 0);   /* bases: count 0 */
  bpPutU8(b, 1); bpPutU8(b, 0);   /* starts: count 0 */
  bpPut(b, mapRun, sizeof mapRun);
  bpPut(b, mapTerminator, sizeof mapTerminator);
  for (int i = 0; i < MAX_TANKS; i++) {   /* every slot not in use */
    bpPutU8(b, 2); bpPutU8(b, 0); bpPutU8(b, 0);
  }
  bpPutU8(b, LOG_QUIT);
}

/* The bytes as log.dat in a .wbv, read back into a buffer the reader takes
 * over. */
static uint8_t *bpZip(const BpLog *b, const char *leaf, size_t *outLen) {
  char path[600];
  zip_fileinfo zi;
  zipFile zf;

  *outLen = 0;
  if (!utScratchPath(path, sizeof path, leaf)) return NULL;
  remove(path);
  memset(&zi, 0, sizeof zi);
  zf = zipOpen(path, 0);
  if (zf == NULL) return NULL;
  if (zipOpenNewFileInZip(zf, "log.dat", &zi, NULL, 0, NULL, 0, "",
                          Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK ||
      zipWriteInFileInZip(zf, (void *)b->buf, (unsigned)b->len) != ZIP_OK ||
      zipCloseFileInZip(zf) != ZIP_OK) {
    zipClose(zf, NULL);
    return NULL;
  }
  if (zipClose(zf, NULL) != ZIP_OK) return NULL;
  return bpReadFile(path, outLen);
}

int run_bench3d_play_unreadable(void) {
  BpLog b;
  size_t len = 0;
  uint8_t *bytes;
  LogViewerState *lv;

  /* The newest version this build writes opens: the bytes below are a
     recording, so what follows fails for its version and nothing else. */
  bpPutLog(&b, LOG_VERSION);
  bytes = bpZip(&b, "bench_now.wbv", &len);
  UT_ASSERT(bytes != NULL);
  lv = bpOpen(bytes, len);
  UT_ASSERT_MSG(lv != NULL, "a recording of this build's version did not open");
  UT_ASSERT(lv->loadedLogVersion == LOG_VERSION);
  /* One snapshot and nothing after it: far too short for a run, so the
     benchmark would draw its fixed scene. */
  Bench3dPlay p;
  Bench3dSpan s;
  bench3dPlayDefaults(&p);
  UT_ASSERT(!bench3dPlaySpan(&p, BENCH3D_QUICK, bpTotalMs(), &s));
  lv_decoderDestroy(lv);

  /* A version this build does not know, one on from its newest and the
     highest a byte holds: refused, with nothing left open. */
  bpPutLog(&b, (uint8_t)(LOG_VERSION + 1));
  bytes = bpZip(&b, "bench_next.wbv", &len);
  UT_ASSERT(bytes != NULL);
  UT_ASSERT(bpOpen(bytes, len) == NULL);
  bpPutLog(&b, 255);
  bytes = bpZip(&b, "bench_far.wbv", &len);
  UT_ASSERT(bytes != NULL);
  UT_ASSERT(bpOpen(bytes, len) == NULL);

  /* Bytes that are no .wbv at all, and the shipped recording cut short at
     several lengths: each refused or opened, none a crash, and the reader
     opens the whole recording again afterwards. */
  bytes = (uint8_t *)malloc(4096);
  UT_ASSERT(bytes != NULL);
  for (int i = 0; i < 4096; i++) bytes[i] = (uint8_t)(i * 31 + 7);
  UT_ASSERT(bpOpen(bytes, 4096) == NULL);

  char path[600];
  size_t wholeLen = 0;
  snprintf(path, sizeof path, "%s/benchmark.wbv", bpDataDir());
  uint8_t *whole = bpReadFile(path, &wholeLen);
  UT_ASSERT_MSG(whole != NULL, "%s could not be read", path);
  static const size_t cuts[] = {1, 22, 100, 4096};
  for (size_t i = 0; i < sizeof cuts / sizeof cuts[0]; i++) {
    size_t cut = cuts[i] < wholeLen ? cuts[i] : wholeLen / 2;
    bytes = (uint8_t *)malloc(cut);
    UT_ASSERT(bytes != NULL);
    memcpy(bytes, whole, cut);
    lv = bpOpen(bytes, cut);
    UT_ASSERT_MSG(lv == NULL, "the first %zu bytes opened as a recording", cut);
  }
  bytes = (uint8_t *)malloc(wholeLen / 2);
  UT_ASSERT(bytes != NULL);
  memcpy(bytes, whole, wholeLen / 2);
  lv = bpOpen(bytes, wholeLen / 2);
  if (lv != NULL) lv_decoderDestroy(lv);
  free(whole);

  lv = bpOpenShipped();
  UT_ASSERT_MSG(lv != NULL, "the shipped recording did not open afterwards");
  UT_ASSERT(bpTotalMs() >= 30000u);
  lv_decoderDestroy(lv);
  return 0;
}

/* What one pass over a run's frames saw. */
typedef struct {
  uint32_t *frame;      /* a number for the world at each frame */
  int       frames;
  int       things;     /* shells and explosions on the map, frame by frame */
  int       tanks;
  int       changed;    /* squares whose tile changed from one frame to the
                           next */
  uint32_t  startMs, endMs;
} BpPass;

static uint32_t bpFold(uint32_t h, const void *bytes, size_t n) {
  const uint8_t *c = (const uint8_t *)bytes;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ c[i]) * 16777619u;
  }
  return h;
}

/* Plays one run as the benchmark's player does: a jump to the span's first
 * moment, then a step of the span's ticks before every frame after the
 * first, reading the world the 3D view is drawn from at each. */
static bool bpPlayPass(const Bench3dSpan *span, BpPass *out) {
  static LvSceneFeed feed, before;
  int frames = bench3dSpanFrames(span);

  memset(out, 0, sizeof *out);
  out->frame = (uint32_t *)calloc((size_t)frames, sizeof *out->frame);
  if (out->frame == NULL) return false;
  out->frames = frames;
  lv_screenSeekToTimeMs(lv_screenWindowStartMs() + span->seekMs);
  out->startMs = bpNowMs();
  for (int i = 0; i < frames; i++) {
    if (i > 0) {
      for (int t = 0; t < span->stepTicks; t++) {
        lv_screenLogTick();
      }
    }
    if (!lv_screenSceneFeed(&feed, true)) return false;
    uint32_t h = 2166136261u;
    h = bpFold(h, feed.tile, sizeof feed.tile);
    h = bpFold(h, feed.mine, sizeof feed.mine);
    h = bpFold(h, &feed.tankCount, sizeof feed.tankCount);
    for (int k = 0; k < feed.tankCount; k++) {
      const LvSceneTank *tank = &feed.tanks[k];
      uint8_t place[9] = { tank->mx, tank->my, tank->px, tank->py, tank->wx,
                           tank->wy, tank->angle, tank->frame, tank->slot };
      h = bpFold(h, place, sizeof place);
    }
    h = bpFold(h, &feed.lgmCount, sizeof feed.lgmCount);
    h = bpFold(h, feed.lgms, (size_t)feed.lgmCount * sizeof feed.lgms[0]);
    h = bpFold(h, &feed.bulletCount, sizeof feed.bulletCount);
    h = bpFold(h, feed.bullets,
               (size_t)feed.bulletCount * sizeof feed.bullets[0]);
    out->frame[i] = h;
    out->things += feed.bulletCount;
    out->tanks += feed.tankCount;
    if (i > 0) {
      for (int x = 0; x < LV_SCENE_MAP; x++) {
        for (int y = 0; y < LV_SCENE_MAP; y++) {
          if (feed.tile[x][y] != before.tile[x][y]) out->changed++;
        }
      }
    }
    memcpy(before.tile, feed.tile, sizeof feed.tile);
  }
  out->endMs = bpNowMs();
  return true;
}

int run_bench3d_play_same_events(void) {
  char path[600];
  size_t len = 0;
  snprintf(path, sizeof path, "%s/benchmark.txt", bpDataDir());
  uint8_t *text = bpReadFile(path, &len);
  UT_ASSERT_MSG(text != NULL, "%s could not be read", path);
  Bench3dPlay p;
  bench3dPlayParse((const char *)text, len, &p, NULL);
  free(text);

  /* The runs play at the game's own speed, so how many ticks one frame
     steps depends on the computer. Played a tick a frame, every tick the
     run can stand at is seen, so whatever steps a run takes it finds the
     same world at every moment. */
  p.spanTicks[BENCH3D_QUICK] = 1;
  p.spanTicks[BENCH3D_FULL] = 1;

  LogViewerState *lv = bpOpenShipped();
  UT_ASSERT_MSG(lv != NULL, "the shipped recording did not open");
  Bench3dSpan span;
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_QUICK, bpTotalMs(), &span));

  BpPass first, second, third;
  UT_ASSERT(bpPlayPass(&span, &first));
  UT_ASSERT(bpPlayPass(&span, &second));

  /* The jump lands on the span's first moment and the steps end on its
     last: the frames' moments are the ones the span gives. */
  UT_ASSERT_MSG(first.startMs == span.seekMs && first.endMs == span.toMs,
                "the pass ran from %u ms to %u ms, the span from %u to %u",
                first.startMs, first.endMs, span.seekMs, span.toMs);
  UT_ASSERT(second.startMs == first.startMs && second.endMs == first.endMs);

  /* The same world at every frame of both passes, from the same start. */
  UT_ASSERT(first.frames == second.frames && first.frames > 100);
  int differ = -1;
  for (int i = 0; i < first.frames && differ < 0; i++) {
    if (first.frame[i] != second.frame[i]) differ = i;
  }
  UT_ASSERT_MSG(differ < 0, "frame %d of the two passes differs", differ);
  UT_ASSERT(first.things == second.things && first.tanks == second.tanks &&
            first.changed == second.changed);

  /* And it is a game being played, not one picture: tanks on the map,
     shells and explosions in the air, squares changing (craters and the
     water that floods them), and the frames differing from each other. */
  UT_ASSERT_MSG(first.tanks >= first.frames, "%d tanks over %d frames",
                first.tanks, first.frames);
  UT_ASSERT_MSG(first.things > 200, "%d shells and explosions", first.things);
  UT_ASSERT_MSG(first.changed >= 20, "%d squares changed", first.changed);
  int moved = 0;
  for (int i = 1; i < first.frames; i++) {
    if (first.frame[i] != first.frame[i - 1]) moved++;
  }
  UT_ASSERT_MSG(moved > first.frames / 2, "%d of %d frames moved on", moved,
                first.frames);

  /* A pass after a run of the other length, which leaves the recording
     somewhere else, still starts from the same state. */
  Bench3dSpan full;
  BpPass other;
  UT_ASSERT(bench3dPlaySpan(&p, BENCH3D_FULL, bpTotalMs(), &full));
  full.measureFrames = 60;   /* its start is enough to move the recording */
  UT_ASSERT(bpPlayPass(&full, &other));
  UT_ASSERT(bpPlayPass(&span, &third));
  UT_ASSERT(third.frames == first.frames);
  UT_ASSERT(memcmp(third.frame, first.frame,
                   (size_t)first.frames * sizeof first.frame[0]) == 0);

  free(first.frame);
  free(second.frame);
  free(third.frame);
  free(other.frame);
  lv_decoderDestroy(lv);
  return 0;
}
