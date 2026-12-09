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

/*
 * The frame-time graph's figures (gui/sdl3/frame_graph.h).
 *
 *   frame_graph_ring   the ring keeps the newest FRAME_GRAPH_FRAMES frames
 *                      in order, drops the oldest, and tidies odd times
 *   frame_graph_stats  the last, the slowest, the 1% low, the averages and
 *                      the share spent waiting, over a part-filled ring, a
 *                      full one and one that has gone round
 *   frame_graph_scale  the time the top of the graph stands for
 *   frame_graph_spark  a run's frames gathered into a few bars
 *   frame_graph_key    the key's scancode kept in the preferences and read
 *                      back, its default, and the game's claim on it
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "test_harness.h"
#include "gui/sdl3/frame_graph.h"
/* The game claims the graph's key in the builds that have the graph, which
   is the build these tests stand for. */
#ifndef WINBOLO_FRAME_GRAPH
#define WINBOLO_FRAME_GRAPH 1
#endif
#include "gui/sdl3/key_claims.h"

#ifndef _WIN32
#include <unistd.h>
#include "common/prefs.h"
#endif

static bool nearly(float a, float b) {
  return fabsf(a - b) <= 0.01f + 0.0005f * fabsf(b);
}

int run_frame_graph_ring(void) {
  static FrameGraph g;
  float ms = -1.0f, wait = -1.0f;

  frameGraphClear(&g);
  UT_ASSERT(frameGraphCount(&g) == 0);
  UT_ASSERT_MSG(!frameGraphAt(&g, 0, &ms, &wait) && ms == -1.0f,
                "an empty ring has no frame 0 and writes nothing");
  UT_ASSERT(frameGraphCount(NULL) == 0);
  frameGraphAdd(NULL, 1.0f, 0.0f);

  /* Part filled: in the order added. */
  for (int i = 0; i < 10; i++) frameGraphAdd(&g, 10.0f + (float)i, (float)i);
  UT_ASSERT(frameGraphCount(&g) == 10);
  for (int i = 0; i < 10; i++) {
    UT_ASSERT(frameGraphAt(&g, i, &ms, &wait));
    UT_ASSERT_MSG(nearly(ms, 10.0f + (float)i) && nearly(wait, (float)i),
                  "frame %d read back as %.2f / %.2f", i, ms, wait);
  }
  UT_ASSERT(!frameGraphAt(&g, 10, &ms, &wait));
  UT_ASSERT(!frameGraphAt(&g, -1, &ms, &wait));

  /* Gone round: the newest FRAME_GRAPH_FRAMES, oldest first. */
  frameGraphClear(&g);
  int total = FRAME_GRAPH_FRAMES * 2 + 37;
  for (int i = 0; i < total; i++) frameGraphAdd(&g, (float)i, 0.0f);
  UT_ASSERT(frameGraphCount(&g) == FRAME_GRAPH_FRAMES);
  for (int i = 0; i < FRAME_GRAPH_FRAMES; i++) {
    UT_ASSERT(frameGraphAt(&g, i, &ms, NULL));
    UT_ASSERT_MSG(nearly(ms, (float)(total - FRAME_GRAPH_FRAMES + i)),
                  "after going round, frame %d is %.1f", i, ms);
  }

  /* Odd times: under 0 is 0, and a wait is never longer than its frame. */
  frameGraphClear(&g);
  frameGraphAdd(&g, -5.0f, -1.0f);
  frameGraphAdd(&g, 8.0f, 20.0f);
  frameGraphAdd(&g, NAN, NAN);
  UT_ASSERT(frameGraphAt(&g, 0, &ms, &wait) && ms == 0.0f && wait == 0.0f);
  UT_ASSERT(frameGraphAt(&g, 1, &ms, &wait) && ms == 8.0f && wait == 8.0f);
  UT_ASSERT(frameGraphAt(&g, 2, &ms, &wait) && ms == 0.0f && wait == 0.0f);
  return 0;
}

int run_frame_graph_stats(void) {
  static FrameGraph g;
  FrameGraphStats s;

  frameGraphClear(&g);
  memset(&s, 0x55, sizeof s);
  UT_ASSERT_MSG(!frameGraphStatsOf(&g, &s) && s.frames == 0 &&
                s.worstMs == 0.0f,
                "no frames: false, and the figures zeroed");
  UT_ASSERT(!frameGraphStatsOf(&g, NULL));

  /* One frame is its own last, slowest and 1% low. */
  frameGraphAdd(&g, 20.0f, 5.0f);
  UT_ASSERT(frameGraphStatsOf(&g, &s));
  UT_ASSERT(s.frames == 1 && nearly(s.lastMs, 20.0f) &&
            nearly(s.worstMs, 20.0f) && nearly(s.avgMs, 20.0f));
  UT_ASSERT_MSG(nearly(s.lowFps, 50.0f) && nearly(s.avgFps, 50.0f),
                "one 20 ms frame is 50 a second: low %.2f avg %.2f",
                s.lowFps, s.avgFps);
  UT_ASSERT(nearly(s.waitShare, 0.25f));

  /* 100 frames of 10 ms with one of 50 ms in the middle: the slowest 1% is
     that one frame, so the 1% low is 20 a second while the average stays
     near 96. */
  frameGraphClear(&g);
  for (int i = 0; i < 100; i++) {
    frameGraphAdd(&g, i == 40 ? 50.0f : 10.0f, 0.0f);
  }
  UT_ASSERT(frameGraphStatsOf(&g, &s));
  UT_ASSERT(s.frames == 100 && nearly(s.worstMs, 50.0f) &&
            nearly(s.lastMs, 10.0f));
  UT_ASSERT_MSG(nearly(s.lowFps, 20.0f), "1%% low %.2f, wanted 20", s.lowFps);
  UT_ASSERT_MSG(nearly(s.avgMs, 10.4f) && nearly(s.avgFps, 1000.0f / 10.4f),
                "avg %.3f ms, %.2f fps", s.avgMs, s.avgFps);

  /* A full ring: the slowest 1% is ceil(360 / 100) = 4 frames, here 40, 30,
     30 and 20 ms among 5 ms ones, so the low is 4000 / 120 a second. They
     are given out of order and at the ring's ends to check the search. */
  frameGraphClear(&g);
  for (int i = 0; i < FRAME_GRAPH_FRAMES; i++) {
    float ms = 5.0f;
    if (i == 0) ms = 30.0f;
    if (i == 7) ms = 20.0f;
    if (i == 200) ms = 40.0f;
    if (i == FRAME_GRAPH_FRAMES - 1) ms = 30.0f;
    frameGraphAdd(&g, ms, ms * 0.5f);
  }
  UT_ASSERT(frameGraphStatsOf(&g, &s));
  UT_ASSERT(s.frames == FRAME_GRAPH_FRAMES && nearly(s.worstMs, 40.0f) &&
            nearly(s.lastMs, 30.0f));
  UT_ASSERT_MSG(nearly(s.lowFps, 4000.0f / 120.0f),
                "1%% low %.3f, wanted %.3f", s.lowFps, 4000.0f / 120.0f);
  UT_ASSERT(nearly(s.waitShare, 0.5f));

  /* Gone round: frames dropped from the ring are out of the figures. The
     slow frame added first is pushed out by a ring's worth of fast ones. */
  frameGraphClear(&g);
  frameGraphAdd(&g, 500.0f, 0.0f);
  for (int i = 0; i < FRAME_GRAPH_FRAMES; i++) frameGraphAdd(&g, 4.0f, 1.0f);
  UT_ASSERT(frameGraphStatsOf(&g, &s));
  UT_ASSERT_MSG(nearly(s.worstMs, 4.0f) && nearly(s.lowFps, 250.0f),
                "a frame gone from the ring still counts: worst %.1f, "
                "low %.1f", s.worstMs, s.lowFps);

  /* All frames of no time at all: no rate, and nothing divides by 0. */
  frameGraphClear(&g);
  for (int i = 0; i < 5; i++) frameGraphAdd(&g, 0.0f, 0.0f);
  UT_ASSERT(frameGraphStatsOf(&g, &s));
  UT_ASSERT(s.lowFps == 0.0f && s.avgFps == 0.0f && s.waitShare == 0.0f);
  return 0;
}

int run_frame_graph_scale(void) {
  /* The first step the slowest frame fits under. */
  UT_ASSERT(nearly(frameGraphScaleMs(0.0f, 0.0f), 20.0f));
  UT_ASSERT(nearly(frameGraphScaleMs(16.7f, 0.0f), 20.0f));
  UT_ASSERT(nearly(frameGraphScaleMs(20.5f, 0.0f), 33.4f));
  UT_ASSERT(nearly(frameGraphScaleMs(33.3f, 0.0f), 33.4f));
  UT_ASSERT(nearly(frameGraphScaleMs(45.0f, 0.0f), 50.0f));
  UT_ASSERT(nearly(frameGraphScaleMs(99.0f, 0.0f), 100.0f));
  UT_ASSERT(nearly(frameGraphScaleMs(450.0f, 0.0f), 500.0f));
  UT_ASSERT(nearly(frameGraphScaleMs(5000.0f, 0.0f), 2000.0f));
  /* And at least twice the display's interval, so its guide line shows: a
     60 Hz display's fast frames are drawn against 33.3 ms, a 144 Hz one's
     against 20, a 30 Hz one's against 66.7. */
  UT_ASSERT(nearly(frameGraphScaleMs(5.0f, 1000.0f / 60.0f), 33.4f));
  UT_ASSERT(nearly(frameGraphScaleMs(5.0f, 1000.0f / 144.0f), 20.0f));
  UT_ASSERT(nearly(frameGraphScaleMs(5.0f, 1000.0f / 30.0f), 66.7f));
  UT_ASSERT(nearly(frameGraphScaleMs(80.0f, 1000.0f / 60.0f), 100.0f));
  return 0;
}

int run_frame_graph_spark(void) {
  float bars[8];
  float frames[64];

  /* No frames: all 0. */
  memset(bars, 0x55, sizeof bars);
  UT_ASSERT(frameGraphSpark(NULL, 0, bars, 8) == 0.0f);
  for (int i = 0; i < 8; i++) UT_ASSERT(bars[i] == 0.0f);
  UT_ASSERT(frameGraphSpark(frames, 4, NULL, 8) == 0.0f);

  /* 64 frames into 8 bars: each bar the slowest of its 8 frames. */
  for (int i = 0; i < 64; i++) frames[i] = 5.0f;
  frames[3] = 12.0f;   /* bar 0 */
  frames[8] = 9.0f;    /* bar 1 */
  frames[15] = 30.0f;  /* bar 1 */
  frames[63] = 22.0f;  /* bar 7 */
  UT_ASSERT(nearly(frameGraphSpark(frames, 64, bars, 8), 30.0f));
  UT_ASSERT(nearly(bars[0], 12.0f) && nearly(bars[1], 30.0f) &&
            nearly(bars[7], 22.0f));
  for (int i = 2; i < 7; i++) UT_ASSERT(nearly(bars[i], 5.0f));

  /* Fewer frames than bars: spread over them, in order. */
  frames[0] = 10.0f;
  frames[1] = 40.0f;
  UT_ASSERT(nearly(frameGraphSpark(frames, 2, bars, 8), 40.0f));
  for (int i = 0; i < 4; i++) UT_ASSERT(nearly(bars[i], 10.0f));
  for (int i = 4; i < 8; i++) UT_ASSERT(nearly(bars[i], 40.0f));

  /* A count that does not divide: every frame is in some bar, and the
     slowest is found. */
  for (int i = 0; i < 61; i++) frames[i] = 1.0f + (float)i;
  UT_ASSERT(nearly(frameGraphSpark(frames, 61, bars, 8), 61.0f));
  UT_ASSERT(nearly(bars[7], 61.0f));
  for (int i = 1; i < 8; i++) UT_ASSERT(bars[i] > bars[i - 1]);
  return 0;
}

#ifdef _WIN32

int run_frame_graph_key(void) { return 0; }

#else

static void cleanup(const char *path) {
  char sibling[1100];
  unlink(path);
  snprintf(sibling, sizeof sibling, "%s.tmp", path);
  unlink(sibling);
  snprintf(sibling, sizeof sibling, "%s.corrupt", path);
  unlink(sibling);
}

int run_frame_graph_key(void) {
  char path[1024];
  char buff[32];

  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  cleanup(path);

  /* A file with no such key: F2. Reading writes nothing. */
  prefsInit(path);
  UT_ASSERT_MSG(frameGraphKeyRead() == FRAME_GRAPH_KEY_DEFAULT &&
                FRAME_GRAPH_KEY_DEFAULT == 59,
                "the default is F2, scancode 59");
  prefsGetString("KEYS", "Frame Graph", "unset", buff, sizeof buff);
  UT_ASSERT(strcmp(buff, "unset") == 0);

  /* The player's key, written and read back by a new start. */
  frameGraphKeyWrite(66);  /* F9 */
  prefsFlush();
  prefsShutdown();
  prefsInit(path);
  UT_ASSERT_MSG(frameGraphKeyRead() == 66, "a chosen key comes back");
  prefsGetString("KEYS", "Frame Graph", "unset", buff, sizeof buff);
  UT_ASSERT(strcmp(buff, "66") == 0);

  /* No key at all stays no key: it does not go back to F2. */
  frameGraphKeyWrite(0);
  prefsFlush();
  prefsShutdown();
  prefsInit(path);
  UT_ASSERT_MSG(frameGraphKeyRead() == 0, "an unbound key stays unbound");

  /* A value that is not a scancode reads as the default; one out of range
     is written as no key. */
  prefsSetString("KEYS", "Frame Graph", "F2");
  UT_ASSERT(frameGraphKeyRead() == FRAME_GRAPH_KEY_DEFAULT);
  prefsSetString("KEYS", "Frame Graph", "-4");
  UT_ASSERT(frameGraphKeyRead() == FRAME_GRAPH_KEY_DEFAULT);
  prefsSetString("KEYS", "Frame Graph", "99999");
  UT_ASSERT(frameGraphKeyRead() == FRAME_GRAPH_KEY_DEFAULT);
  frameGraphKeyWrite(99999);
  UT_ASSERT(frameGraphKeyRead() == 0);

  /* The other keys are left alone. */
  prefsSetString("KEYS", "3D View", "60");
  frameGraphKeyWrite(59);
  prefsGetString("KEYS", "3D View", "unset", buff, sizeof buff);
  UT_ASSERT(strcmp(buff, "60") == 0);
  prefsShutdown();
  cleanup(path);

  /* The game claims the key, so the map overview's own keys leave it
     alone; and no key claims nothing. */
  keyItems k;
  memset(&k, 0, sizeof k);
  k.kiFrameGraph = 59;
  UT_ASSERT_MSG(keyIsClaimedByGame(&k, 59),
                "the graph's key is one of the game's");
  UT_ASSERT(!keyIsClaimedByGame(&k, 58));
  k.kiFrameGraph = 0;
  UT_ASSERT(!keyIsClaimedByGame(&k, 59));

  /* The graph is off until asked for. */
  UT_ASSERT(!frameGraphShown());
  frameGraphSetShown(true);
  UT_ASSERT(frameGraphShown());
  frameGraphSetShown(false);
  UT_ASSERT(frameGraphGame() != NULL && frameGraphCount(frameGraphGame()) == 0);
  return 0;
}

#endif
