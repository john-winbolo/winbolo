/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Log Viewer tank turning
 *Filename:      lv_turn_track.h
 *Purpose:
 *  A recording holds a tank's facing as one of 16 directions
 *  (log_PlayerLocation's frame nibble), so a tank drawn at that
 *  facing jumps a sixteenth of a turn at a time. This gives the
 *  3D view a facing that turns steadily instead, in the 0-256
 *  units of the game's angle.
 *
 *  A track holds the times one tank's recorded direction
 *  changed. A change to the next direction round is the tank's
 *  real angle crossing the line half way between the two, so
 *  between two such crossings the turn is drawn moving evenly
 *  from one line to the other. A tank that crosses into a
 *  direction and stops turning settles on the middle of it; one
 *  that starts turning from rest leaves the middle in time to
 *  reach the next line as it crosses it; one that turns back
 *  goes into the direction and back out by the line it came in
 *  by. A jump of more than one direction, a death and a new
 *  player in the slot are not turns: the tank is drawn at the
 *  middle of its direction straight away.
 *
 *  The answer at a time is worked out from the changes before
 *  and after it alone, so it is the same however playback got
 *  there: playing, paused, at any speed, after a seek or a step
 *  back.
 *
 *  Where the changes after a time are not known yet (a live
 *  feed at its head), the chase moves a drawn angle towards the
 *  middle of the recorded direction at the tank's turn speed,
 *  the shorter way round. A tank that keeps turning is then
 *  drawn turning evenly, half a direction behind.
 *
 *  Header only, with no includes but the C library's, so the
 *  viewer and the unit tests use the same code.
 *********************************************************/

#ifndef LV_TURN_TRACK_H
#define LV_TURN_TRACK_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* One track for each player the game can hold (MAX_TANKS). */
#define LV_TURN_SLOTS 16

/* A mark for a tank that is not on the map: dead, gone or new to the
   slot. The next direction starts afresh. */
#define LV_TURN_GONE 0xFF

/* One direction is this many units of the 256 in a turn. */
#define LV_TURN_DIR_UNITS 16.0f
#define LV_TURN_UNITS 256.0f

/* A tank on open ground turns 1 unit a half step, 2 a 20 ms tick: 0.1 a
   millisecond, a direction every 160 ms. Used for a start or a stop of a
   turn whose speed the recording does not show. */
#define LV_TURN_RATE 0.1f

/* Two crossings the same way round no further apart than this are one
   steady turn. The slowest ground turns a quarter as fast as open ground,
   a direction every 640 ms; a longer gap is taken as a stop in the middle
   of the direction. */
#define LV_TURN_STEADY_MS 800u

/* The chase's speed is the last steady turn's, held within these. */
#define LV_TURN_CHASE_MIN 0.02f
#define LV_TURN_CHASE_MAX 0.4f

/* A chase further behind than this (two directions) jumps: a respawn or
   a seek, not a turn. One longer than this since the last step jumps too. */
#define LV_TURN_CHASE_JUMP 32.0f
#define LV_TURN_CHASE_GAP_MS 1000u

/* The most marks one track keeps: 262144, which is several hours of a tank
   turning without a stop, and 2 MB a track. A file that holds more keeps
   the first ones, and a time past the last one kept is not answered. */
#define LV_TURN_TRACK_MAX (1 << 18)

typedef struct {
  uint32_t ms;   /* playback time the direction was recorded */
  uint8_t  dir;  /* 0..15, or LV_TURN_GONE */
} LvTurnMark;

typedef struct {
  LvTurnMark *marks;
  int         count;
  int         cap;
  bool        full;   /* a mark was dropped for want of room */
} LvTurnTrack;

typedef struct {
  float    angle;  /* 0..256 */
  uint32_t ms;     /* playback time of the last step */
  bool     have;
} LvTurnChase;

static inline void lv_turnTrackClear(LvTurnTrack *t) {
  free(t->marks);
  memset(t, 0, sizeof(*t));
}

/* Record dir at ms. Only a change is kept; a mark at the same time as the
   last replaces it. A mark earlier than the last one (a replay after a seek
   back) is not added. Returns false when it was not added. */
static inline bool lv_turnTrackAdd(LvTurnTrack *t, uint32_t ms, uint8_t dir) {
  if (dir != LV_TURN_GONE) {
    dir &= 0x0F;
  }
  if (t->count > 0) {
    LvTurnMark *last = &t->marks[t->count - 1];
    if (ms < last->ms) {
      return false;
    }
    if (ms == last->ms) {
      last->dir = dir;
      if (t->count > 1 && t->marks[t->count - 2].dir == dir) {
        t->count--;
      }
      return true;
    }
    if (last->dir == dir) {
      return false;
    }
  } else if (dir == LV_TURN_GONE) {
    return false;
  }
  if (t->count >= t->cap) {
    int cap;
    LvTurnMark *grown;
    if (t->cap >= LV_TURN_TRACK_MAX) {
      t->full = true;
      return false;
    }
    cap = t->cap == 0 ? 64 : t->cap * 2;
    if (cap > LV_TURN_TRACK_MAX) {
      cap = LV_TURN_TRACK_MAX;
    }
    grown = (LvTurnMark *)realloc(t->marks, (size_t)cap * sizeof(*grown));
    if (grown == NULL) {
      t->full = true;
      return false;
    }
    t->marks = grown;
    t->cap = cap;
  }
  t->marks[t->count].ms = ms;
  t->marks[t->count].dir = dir;
  t->count++;
  return true;
}

/* The last mark at or before ms, or -1 when there is none. */
static inline int lv_turnTrackIndexAt(const LvTurnTrack *t, uint32_t ms) {
  int lo = 0, hi = t->count;
  while (lo < hi) {
    int mid = lo + (hi - lo) / 2;
    if (t->marks[mid].ms <= ms) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo - 1;
}

/* The way round mark i was reached from mark i - 1: +1 or -1 for the next
   direction round, 0 for anything else, which is not a turn. */
static inline int lv_turnTrackStep(const LvTurnTrack *t, int i) {
  int d;
  if (i <= 0 || i >= t->count || t->marks[i].dir == LV_TURN_GONE ||
      t->marks[i - 1].dir == LV_TURN_GONE) {
    return 0;
  }
  d = ((int)t->marks[i].dir - (int)t->marks[i - 1].dir) & 15;
  return d == 1 ? 1 : (d == 15 ? -1 : 0);
}

/* Whether mark i to mark i + 1 is one steady turn, and how fast, in units
   a millisecond. */
static inline bool lv_turnTrackSteady(const LvTurnTrack *t, int i, float *rate) {
  int in, out;
  uint32_t span;
  if (i < 1 || i + 1 >= t->count) {
    return false;
  }
  in = lv_turnTrackStep(t, i);
  out = lv_turnTrackStep(t, i + 1);
  span = t->marks[i + 1].ms - t->marks[i].ms;
  if (in == 0 || in != out || span == 0 || span > LV_TURN_STEADY_MS) {
    return false;
  }
  if (rate != NULL) {
    *rate = LV_TURN_DIR_UNITS / (float)span;
  }
  return true;
}

/* off moved towards 0 by by, and no further. */
static inline float lv_turnTowardsZero(float off, float by) {
  if (off > 0.0f) {
    return off > by ? off - by : 0.0f;
  }
  if (off < 0.0f) {
    return -off > by ? off + by : 0.0f;
  }
  return 0.0f;
}

static inline float lv_turnWrap(float a) {
  a = fmodf(a, LV_TURN_UNITS);
  if (a < 0.0f) {
    a += LV_TURN_UNITS;
  }
  return a;
}

/* The drawn angle at ms, 0..256, from the marks either side of it. False
   when the track has no mark at or before ms, the tank is not on the map
   then, or ms is past the marks a full track kept. */
static inline bool lv_turnTrackAngle(const LvTurnTrack *t, uint32_t ms, float *angle) {
  int k = lv_turnTrackIndexAt(t, ms);
  const LvTurnMark *m;
  float centre, in, out, off;
  int sIn, sOut;
  uint32_t since;

  if (k < 0 || t->marks[k].dir == LV_TURN_GONE ||
      (t->full && k == t->count - 1)) {
    return false;
  }
  m = &t->marks[k];
  centre = (float)m->dir * LV_TURN_DIR_UNITS;
  sIn = lv_turnTrackStep(t, k);
  sOut = lv_turnTrackStep(t, k + 1);
  /* Where in the direction the tank came in and goes out, from its middle:
     the line it crossed, or the middle itself. */
  in = -0.5f * LV_TURN_DIR_UNITS * (float)sIn;
  out = 0.5f * LV_TURN_DIR_UNITS * (float)sOut;
  since = ms - m->ms;

  if (lv_turnTrackSteady(t, k, NULL)) {
    float span = (float)(t->marks[k + 1].ms - m->ms);
    off = in + (out - in) * ((float)since / span);
  } else {
    /* Into the middle at the speed of the steady turn that brought it, out
       of it at the speed of the one it goes on to, open ground's where
       there is none. */
    float rateIn = LV_TURN_RATE, rateOut = LV_TURN_RATE;
    float fromIn, toOut = 0.0f;
    (void)lv_turnTrackSteady(t, k - 1, &rateIn);
    (void)lv_turnTrackSteady(t, k + 1, &rateOut);
    fromIn = lv_turnTowardsZero(in, rateIn * (float)since);
    if (sOut != 0) {
      uint32_t until = t->marks[k + 1].ms - ms;
      toOut = lv_turnTowardsZero(out, rateOut * (float)until);
    }
    if (sIn != 0 && sOut == -sIn) {
      /* In and back out over the same line: as deep as there is time to
         go and come back, and no deeper than the middle. */
      float a = fabsf(fromIn), b = fabsf(toOut);
      off = (in < 0.0f ? -1.0f : 1.0f) * (a > b ? a : b);
    } else {
      off = fromIn + toOut;
    }
  }
  *angle = lv_turnWrap(centre + off);
  return true;
}

/* The speed of the last steady turn at or before ms, held within the
   chase's bounds, or open ground's when there was none. */
static inline float lv_turnTrackRateAt(const LvTurnTrack *t, uint32_t ms) {
  int k = lv_turnTrackIndexAt(t, ms);
  float rate = LV_TURN_RATE;
  if (k >= 2 && !lv_turnTrackSteady(t, k - 1, &rate)) {
    rate = LV_TURN_RATE;
  }
  if (rate < LV_TURN_CHASE_MIN) rate = LV_TURN_CHASE_MIN;
  if (rate > LV_TURN_CHASE_MAX) rate = LV_TURN_CHASE_MAX;
  return rate;
}

/* Move the chase at ms towards the middle of dir at rate units a
   millisecond, faster when it is more than a direction behind. It jumps
   there when it has no angle yet, when ms goes back, when the last step
   was long ago, or when it is more than two directions out. Gives the
   drawn angle. */
static inline float lv_turnChaseStep(LvTurnChase *c, uint32_t ms, uint8_t dir,
                                     float rate) {
  float target = (float)(dir & 0x0F) * LV_TURN_DIR_UNITS;
  float gap;
  if (!c->have || ms < c->ms || ms - c->ms > LV_TURN_CHASE_GAP_MS) {
    c->angle = target;
    c->ms = ms;
    c->have = true;
    return c->angle;
  }
  gap = target - c->angle;
  while (gap >= LV_TURN_UNITS * 0.5f) gap -= LV_TURN_UNITS;
  while (gap < -LV_TURN_UNITS * 0.5f) gap += LV_TURN_UNITS;
  if (fabsf(gap) > LV_TURN_CHASE_JUMP) {
    c->angle = target;
  } else {
    float behind = fabsf(gap) / LV_TURN_DIR_UNITS;
    float by = rate * (float)(ms - c->ms) * (behind > 1.0f ? behind : 1.0f);
    c->angle = lv_turnWrap(target - lv_turnTowardsZero(gap, by));
  }
  c->ms = ms;
  return c->angle;
}

/* Put the chase at angle at ms, so a chase that takes over from the
   track goes on from where the track drew the tank. */
static inline void lv_turnChaseSet(LvTurnChase *c, uint32_t ms, float angle) {
  c->angle = lv_turnWrap(angle);
  c->ms = ms;
  c->have = true;
}

#endif /* LV_TURN_TRACK_H */
