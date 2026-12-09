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
 *Name:          Scene3D world clock
 *Filename:      scene3d_world_clock.c
 *Purpose:
 *  See scene3d_world_clock.h.
 *********************************************************/

#include "scene3d_world_clock.h"

#include <math.h>
#include <string.h>

bool scene3dWorldClockGlides(bool smooth, float dt, bool still) {
  return smooth && (still || dt > 0.0f);
}

float scene3dWorldClockGlide(float rate, float dt, bool still) {
  return still ? 0.0f : 1.0f - expf(-rate * dt);
}

/* t brought under a period, at or above 0; 0 for a t that is not finite. */
static float wrapPeriod(float t) {
  if (!isfinite(t)) return 0.0f;
  t = fmodf(t, SCENE3D_WORLD_CLOCK_PERIOD);
  if (t < 0.0f) t += SCENE3D_WORLD_CLOCK_PERIOD;
  /* A small negative t comes to the period itself once added to. */
  if (t >= SCENE3D_WORLD_CLOCK_PERIOD) t -= SCENE3D_WORLD_CLOCK_PERIOD;
  return t;
}

/* A time of 0 is the period, the same moment of the wrapped clock. */
static float notZero(float t) {
  return t > 0.0f ? t : SCENE3D_WORLD_CLOCK_PERIOD;
}

void scene3dWorldClockReset(Scene3dWorldClock *c) {
  if (c != NULL) memset(c, 0, sizeof *c);
}

/* The time of this frame, kept as the last drawn. */
static float drawnAt(Scene3dWorldClock *c, float at) {
  c->drawnOnce = true;
  c->lastAt = at;
  return at;
}

float scene3dWorldClockFrame(Scene3dWorldClock *c, float drawn, float dt,
                             float world, bool still) {
  if (c == NULL) return drawn;
  if (still) {
    if (!c->held) {
      /* Where the last frame was drawn, which the world stands at. */
      c->heldAt = c->drawnOnce ? c->lastAt
                  : notZero(c->behind == 0.0f ? drawn
                                              : wrapPeriod(drawn - c->behind));
      c->held = true;
    }
    return drawnAt(c, c->heldAt);
  }
  if (c->held) {
    /* Going on from the time held, by this frame's step. */
    float at = notZero(wrapPeriod(c->heldAt + world));
    c->behind = wrapPeriod(drawn - at);
    c->held = false;
    return drawnAt(c, at);
  }
  if (world != dt) {
    c->behind = wrapPeriod(c->behind + dt - world);
  }
  return drawnAt(c, c->behind == 0.0f ? drawn
                                      : notZero(wrapPeriod(drawn - c->behind)));
}

void scene3dReplayPaceReset(Scene3dReplayPace *p) {
  if (p != NULL) memset(p, 0, sizeof *p);
}

Scene3dReplayFrame scene3dReplayPaceFrame(Scene3dReplayPace *p, uint32_t ms,
                                          uint32_t seek, float rate, float dt) {
  Scene3dReplayFrame f;
  f.world = 0.0f;
  f.still = true;
  f.forget = false;
  if (p == NULL) return f;
  if (!(dt > 0.0f)) dt = 0.0f;
  int64_t moved = p->known ? (int64_t)ms - (int64_t)p->ms : 0;
  bool stepped =
      moved > 0 && moved <= (int64_t)(SCENE3D_REPLAY_STEP_MOST * 1000.0f + 0.5f);
  if (seek != p->seek) {
    /* A jump: a short one forward plays the time it crossed, as a step does;
       any other is forgotten. */
    if (stepped) {
      f.world = (float)moved / 1000.0f;
    } else {
      f.forget = true;
    }
    p->stillFor = 0.0f;
  } else if (rate > 0.0f) {
    p->stillFor = moved != 0 ? 0.0f : p->stillFor + dt;
    if (p->stillFor < SCENE3D_REPLAY_STILL) {
      f.world = dt * rate;
      if (f.world > SCENE3D_REPLAY_STEP_MOST) f.world = SCENE3D_REPLAY_STEP_MOST;
    }
  } else if (stepped) {
    /* Paused, and moved on by a step that is no jump. */
    f.world = (float)moved / 1000.0f;
    p->stillFor = 0.0f;
  }
  f.still = !(f.world > 0.0f);
  p->known = true;
  p->ms = ms;
  p->seek = seek;
  return f;
}
