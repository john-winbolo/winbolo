/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The Log Viewer's 3D tanks turning steadily between the 16 directions a
 * recording holds (src/logviewer/lv_turn_track.h): the drawn angle between
 * crossings, the settle on the middle of a direction, the wrap through
 * north, the jump at a respawn, the same answer after a seek or a step
 * back, and the chase a live feed uses at its head.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "lv_turn_track.h"
#include "test_harness.h"

/* a and b are the same angle to within tol, either side of 0/256. */
static int lttNear(float a, float b, float tol) {
  float d = fmodf(a - b, 256.0f);
  if (d > 128.0f) d -= 256.0f;
  if (d < -128.0f) d += 256.0f;
  return fabsf(d) <= tol;
}

static float lttAt(const LvTurnTrack *t, uint32_t ms) {
  float a = -1.0f;
  if (!lv_turnTrackAngle(t, ms, &a)) {
    return -1.0f;
  }
  return a;
}

/* A steady turn: a direction every 160 ms from dir 0 up. */
static void lttSteady(LvTurnTrack *t, uint32_t start, uint8_t first, int dirs,
                      int way) {
  int i;
  for (i = 0; i < dirs; i++) {
    (void) lv_turnTrackAdd(t, start + (uint32_t)i * 160u,
                           (uint8_t)((first + way * i) & 15));
  }
}

/* Only changes are kept; an earlier mark is refused; a mark at the same
   time replaces the last. */
int run_lv_turn_track_add(void) {
  LvTurnTrack t;
  memset(&t, 0, sizeof(t));
  UT_ASSERT(!lv_turnTrackAdd(&t, 0, LV_TURN_GONE)); /* nothing to end */
  UT_ASSERT(lv_turnTrackAdd(&t, 100, 3));
  UT_ASSERT(!lv_turnTrackAdd(&t, 120, 3));
  UT_ASSERT(lv_turnTrackAdd(&t, 200, 4));
  UT_ASSERT(!lv_turnTrackAdd(&t, 150, 5)); /* a replay after a seek back */
  UT_ASSERT(t.count == 2);
  UT_ASSERT(lv_turnTrackAdd(&t, 200, 5));
  UT_ASSERT(t.count == 2 && t.marks[1].dir == 5);
  UT_ASSERT(lv_turnTrackAdd(&t, 200, 3)); /* back to the one before */
  UT_ASSERT(t.count == 1);
  UT_ASSERT(lv_turnTrackIndexAt(&t, 99) == -1);
  UT_ASSERT(lv_turnTrackIndexAt(&t, 100) == 0);
  UT_ASSERT(lttAt(&t, 50) < 0.0f);
  lv_turnTrackClear(&t);
  UT_ASSERT(t.count == 0 && t.marks == NULL);
  return 0;
}

/* Between two crossings the same way round the angle goes evenly from one
   line to the next, and it never jumps. */
int run_lv_turn_track_crossings(void) {
  LvTurnTrack t;
  uint32_t ms;
  float last;
  memset(&t, 0, sizeof(t));
  (void) lv_turnTrackAdd(&t, 0, 0);
  lttSteady(&t, 1000, 1, 6, 1); /* 1 at 1000, 2 at 1160 ... 6 at 1800 */
  /* At each crossing the angle is on the line between the directions. */
  UT_ASSERT(lttNear(lttAt(&t, 1160), 24.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1320), 40.0f, 0.01f));
  /* Half way between, the middle of the direction. */
  UT_ASSERT(lttNear(lttAt(&t, 1240), 32.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1200), 28.0f, 0.01f));
  /* Every 10 ms through the turn it moves on, by no more than the turn
     speed allows. */
  last = lttAt(&t, 1000);
  for (ms = 1010; ms <= 1800; ms += 10) {
    float a = lttAt(&t, ms);
    UT_ASSERT(a > last - 0.001f);
    UT_ASSERT(a - last <= 1.0f + 0.01f);
    last = a;
  }
  /* The way the other way round goes down as evenly. */
  lv_turnTrackClear(&t);
  (void) lv_turnTrackAdd(&t, 0, 12);
  lttSteady(&t, 1000, 11, 5, -1);
  UT_ASSERT(lttNear(lttAt(&t, 1160), 168.0f, 0.01f)); /* 10/11 */
  UT_ASSERT(lttNear(lttAt(&t, 1240), 160.0f, 0.01f));
  UT_ASSERT(lttAt(&t, 1300) < lttAt(&t, 1250));
  lv_turnTrackClear(&t);
  return 0;
}

/* A tank that stops turning settles on the middle of the direction it
   crossed into; one that starts turning from rest leaves the middle in time
   to cross the next line as the recording says; one with a long gap stops
   in the middle on the way. */
int run_lv_turn_track_settle(void) {
  LvTurnTrack t;
  memset(&t, 0, sizeof(t));
  (void) lv_turnTrackAdd(&t, 0, 4);          /* at rest */
  (void) lv_turnTrackAdd(&t, 2000, 5);       /* starts turning */
  (void) lv_turnTrackAdd(&t, 2160, 6);
  (void) lv_turnTrackAdd(&t, 2320, 7);       /* and stops */
  UT_ASSERT(lttNear(lttAt(&t, 0), 64.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1900), 64.0f, 0.01f));
  /* Leaves the middle 80 ms ahead at the speed of the turn it goes on to. */
  UT_ASSERT(lttNear(lttAt(&t, 1920), 64.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1960), 68.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 2000), 72.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 2320), 104.0f, 0.01f));
  /* Into 7 at the turn's speed, and still there. */
  UT_ASSERT(lttNear(lttAt(&t, 2360), 108.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 2400), 112.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 9000), 112.0f, 0.01f));
  /* Two crossings 2 s apart are a stop in the middle between them. */
  (void) lv_turnTrackAdd(&t, 4320, 8);
  UT_ASSERT(lttNear(lttAt(&t, 3000), 112.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 4320), 120.0f, 0.01f));
  lv_turnTrackClear(&t);
  return 0;
}

/* Through north the angle carries on round, 248 to 0 to 8, without going
   the long way. */
int run_lv_turn_track_wrap(void) {
  LvTurnTrack t;
  uint32_t ms;
  float last;
  memset(&t, 0, sizeof(t));
  (void) lv_turnTrackAdd(&t, 0, 14);
  lttSteady(&t, 1000, 15, 4, 1); /* 15, 0, 1, 2 */
  UT_ASSERT(lttNear(lttAt(&t, 1160), 248.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1240), 0.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1320), 8.0f, 0.01f));
  last = lttAt(&t, 1000);
  for (ms = 1010; ms <= 1480; ms += 10) {
    float a = lttAt(&t, ms);
    UT_ASSERT(a >= 0.0f && a < 256.0f);
    UT_ASSERT(lttNear(a, last, 1.01f));
    last = a;
  }
  /* And the other way round. */
  lv_turnTrackClear(&t);
  (void) lv_turnTrackAdd(&t, 0, 2);
  lttSteady(&t, 1000, 1, 4, -1); /* 1, 0, 15, 14 */
  UT_ASSERT(lttNear(lttAt(&t, 1160), 8.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1240), 0.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1320), 248.0f, 0.01f));
  lv_turnTrackClear(&t);
  return 0;
}

/* A tank that turns into a direction and back out by the same line goes
   in as far as there is time for, and is on the line again as it crosses. */
int run_lv_turn_track_turn_back(void) {
  LvTurnTrack t;
  memset(&t, 0, sizeof(t));
  (void) lv_turnTrackAdd(&t, 0, 3);
  (void) lv_turnTrackAdd(&t, 1000, 4);
  (void) lv_turnTrackAdd(&t, 1200, 3);
  UT_ASSERT(lttNear(lttAt(&t, 1000), 56.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1040), 60.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1100), 64.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1180), 58.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 1200), 56.0f, 0.01f));
  /* A quick one only goes in a little way. */
  (void) lv_turnTrackAdd(&t, 1240, 4);
  UT_ASSERT(lttNear(lttAt(&t, 1220), 54.0f, 0.01f));
  lv_turnTrackClear(&t);
  return 0;
}

/* A death, a new player in the slot and a jump of more than one direction
   are not turns: the tank is drawn at the middle of its direction at once,
   and not at all while it is off the map. */
int run_lv_turn_track_respawn(void) {
  LvTurnTrack t;
  memset(&t, 0, sizeof(t));
  (void) lv_turnTrackAdd(&t, 0, 3);
  (void) lv_turnTrackAdd(&t, 1000, 4);
  (void) lv_turnTrackAdd(&t, 1100, LV_TURN_GONE);
  (void) lv_turnTrackAdd(&t, 3000, 5); /* next to 4, but after a death */
  (void) lv_turnTrackAdd(&t, 4000, 12);
  (void) lv_turnTrackAdd(&t, 4100, 13); /* a turn again */
  UT_ASSERT(lttAt(&t, 2000) < 0.0f);
  UT_ASSERT(lttNear(lttAt(&t, 3000), 80.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 3500), 80.0f, 0.01f));
  UT_ASSERT(lttNear(lttAt(&t, 4000), 192.0f, 0.01f)); /* jumped, no line */
  UT_ASSERT(lttNear(lttAt(&t, 4100), 200.0f, 0.01f));
  UT_ASSERT(lv_turnTrackStep(&t, 3) == 0);
  UT_ASSERT(lv_turnTrackStep(&t, 4) == 0);
  UT_ASSERT(lv_turnTrackStep(&t, 5) == 1);
  lv_turnTrackClear(&t);
  return 0;
}

/* The answer at a time does not depend on how playback got there: played
   forward, stepped back a second, or jumped to. */
int run_lv_turn_track_seek(void) {
  LvTurnTrack t;
  float forward[200];
  uint32_t ms;
  int i;
  memset(&t, 0, sizeof(t));
  (void) lv_turnTrackAdd(&t, 0, 6);
  lttSteady(&t, 500, 7, 10, 1);
  (void) lv_turnTrackAdd(&t, 2500, 15);
  (void) lv_turnTrackAdd(&t, 2700, 14);
  for (i = 0; i < 200; i++) {
    forward[i] = lttAt(&t, (uint32_t)i * 20u);
  }
  /* Backwards, a step back of a second at a time, and in a scrambled
     order: the same each time. */
  for (i = 199; i >= 0; i--) {
    UT_ASSERT(lttAt(&t, (uint32_t)i * 20u) == forward[i]);
  }
  for (ms = 3980; ms >= 1000; ms -= 1000) {
    UT_ASSERT(lttAt(&t, ms) == forward[ms / 20]);
  }
  for (i = 0; i < 200; i++) {
    int j = (i * 73) % 200;
    UT_ASSERT(lttAt(&t, (uint32_t)j * 20u) == forward[j]);
  }
  lv_turnTrackClear(&t);
  return 0;
}

/* The chase at a live feed's head: it turns at the tank's speed towards
   the middle of the recorded direction, the shorter way round, keeps a
   steady turn moving every tick, settles when the turning stops, and jumps
   at a respawn, after a seek back and after a long gap. */
int run_lv_turn_track_chase(void) {
  LvTurnChase c;
  LvTurnTrack t;
  uint32_t ms;
  float last;
  int dir = 0;
  memset(&c, 0, sizeof(c));
  memset(&t, 0, sizeof(t));
  UT_ASSERT(lv_turnChaseStep(&c, 1000, 4, LV_TURN_RATE) == 64.0f);
  /* A steady turn up through north, one direction each 160 ms. */
  last = 64.0f;
  for (ms = 1020; ms <= 4000; ms += 20) {
    float a;
    if (((ms - 1000) % 160) == 0) {
      dir = (dir + 1) & 15;
    }
    a = lv_turnChaseStep(&c, ms, (uint8_t)((4 + dir) & 15), LV_TURN_RATE);
    if (ms > 1400) {
      /* Moves every tick by the turn's 2 units, never stops and never
         jumps. */
      UT_ASSERT(lttNear(a, last + 2.0f, 0.01f));
    }
    last = a;
  }
  /* Stops: settles on the middle and stays. */
  for (ms = 4020; ms <= 4400; ms += 20) {
    last = lv_turnChaseStep(&c, ms, (uint8_t)((4 + dir) & 15), LV_TURN_RATE);
  }
  UT_ASSERT(lttNear(last, (float)((4 + dir) & 15) * 16.0f, 0.01f));
  /* Paused: no time goes by and nothing moves. */
  UT_ASSERT(lv_turnChaseStep(&c, 4400, (uint8_t)((5 + dir) & 15), LV_TURN_RATE) == last);
  /* The shorter way round from 8 to 240 is down through 0, and a chase a
     direction and a half behind goes half as fast again. */
  lv_turnChaseSet(&c, 5000, 8.0f);
  UT_ASSERT(lttNear(lv_turnChaseStep(&c, 5020, 15, LV_TURN_RATE), 5.0f, 0.01f));
  /* A respawn facing the other way jumps. */
  UT_ASSERT(lv_turnChaseStep(&c, 5040, 8, LV_TURN_RATE) == 128.0f);
  /* So do a seek back and a long gap. */
  lv_turnChaseSet(&c, 6000, 130.0f);
  UT_ASSERT(lv_turnChaseStep(&c, 5000, 9, LV_TURN_RATE) == 144.0f);
  lv_turnChaseSet(&c, 6000, 130.0f);
  UT_ASSERT(lv_turnChaseStep(&c, 9000, 9, LV_TURN_RATE) == 144.0f);
  /* The chase's speed is the last steady turn's. */
  (void) lv_turnTrackAdd(&t, 0, 0);
  (void) lv_turnTrackAdd(&t, 1000, 1);
  (void) lv_turnTrackAdd(&t, 1640, 2); /* slow ground: 640 ms */
  UT_ASSERT(lttNear(lv_turnTrackRateAt(&t, 1700), 0.025f, 0.0001f));
  UT_ASSERT(lv_turnTrackRateAt(&t, 1200) == LV_TURN_RATE);
  lv_turnTrackClear(&t);
  return 0;
}
