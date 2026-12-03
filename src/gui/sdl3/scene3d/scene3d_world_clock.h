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
 *Filename:      scene3d_world_clock.h
 *Purpose:
 *  The time the 3D view's world is drawn at, which stands
 *  still while the game is paused and runs at a replay's
 *  pace in the Log Viewer.
 *
 *  Everything in the picture of the world that moves by
 *  itself goes by it: the water, the swell and the boats on
 *  it, the trees and grass in the wind, the clouds and
 *  their shadows (the drawer's frame time), and the
 *  explosions, smoke, birds, falling trees, filling
 *  craters, flags and chimneys (the seconds the world moves
 *  on in a frame, which the view hands to each of them).
 *  The camera, the labels and anything else the player
 *  works with go by the frame's own time and stay live.
 *
 *  The frame time is the drawer's own clock
 *  (scene3dGpuClock), less however long the world has stood
 *  still or run behind it. A view whose world has never
 *  stood still nor run at another pace draws at the
 *  drawer's clock exactly, as it did before it had a world
 *  clock. While it stands still the time is held; on going
 *  on it carries on from the time held, with no jump.
 *
 *  A replay's pace (Scene3dReplayPace) works out from the
 *  moment of the recording shown, its count of jumps and
 *  its playback rate how far the world moves on in a frame:
 *  nothing while the replay is paused, the time stepped
 *  for a step, the frame's time times the rate while it
 *  plays, and nothing once a playing replay has not moved
 *  for a while (the end of a live feed, a server's pause
 *  reaching the picture). A jump to another moment, other
 *  than a short step forward, is one the view forgets its
 *  effects at.
 *
 *  Nothing here draws or reads the game.
 *********************************************************/

#ifndef SCENE3D_WORLD_CLOCK_H
#define SCENE3D_WORLD_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The drawer's clock comes round after this many seconds (scene3dGpuClock),
 * and the world's with it. */
#define SCENE3D_WORLD_CLOCK_PERIOD 3600.0f

typedef struct Scene3dWorldClock {
  bool  held;   /* the world stands still at heldAt */
  float heldAt;
  bool  drawnOnce; /* a frame has been drawn, at lastAt */
  float lastAt;
  /* Seconds the world is behind the drawer's clock, under a period; 0 for a
     world that has never stood still or run at another pace. */
  float behind;
} Scene3dWorldClock;

/* A world at the drawer's clock, not standing still. */
void scene3dWorldClockReset(Scene3dWorldClock *c);

/* The time the world is drawn at in this frame. drawn is the drawer's own
 * clock now, dt the seconds since the last frame by it, world the seconds the
 * world moves on in this frame, and still true for a frame in which the world
 * stands still (world is then not read). Never 0, which the drawer takes for
 * no time given: a held time of 0 is the period. */
float scene3dWorldClockFrame(Scene3dWorldClock *c, float drawn, float dt,
                             float world, bool still);

/* The most a replay's world moves on in one frame, in seconds, and so the
 * longest jump forward that is played as a step and not forgotten: short of
 * the entity builder's own gap (scene3d_entities.c FX_GAP). */
#define SCENE3D_REPLAY_STEP_MOST 0.2f
/* A replay that plays and has not moved for this many seconds of frames
 * stands still. Longer than a tick at the slowest rate the viewer plays at. */
#define SCENE3D_REPLAY_STILL 0.4f

typedef struct Scene3dReplayPace {
  bool     known;    /* a frame has been seen */
  uint32_t ms;       /* the moment shown at the last frame, ms of the log */
  uint32_t seek;     /* the count of jumps then */
  float    stillFor; /* seconds of play in which the moment has not moved */
} Scene3dReplayPace;

typedef struct Scene3dReplayFrame {
  float world;  /* seconds the world moves on */
  bool  still;  /* the world stands still */
  bool  forget; /* a jump: the effects the view remembers are forgotten */
} Scene3dReplayFrame;

/* Nothing seen yet. */
void scene3dReplayPaceReset(Scene3dReplayPace *p);

/* This frame of a replay: ms the moment shown, seek the count of jumps that
 * moves on with every one (a step is one too), rate how many times the
 * game's own pace it plays at, 0 while it is paused, and dt the frame's
 * seconds. */
Scene3dReplayFrame scene3dReplayPaceFrame(Scene3dReplayPace *p, uint32_t ms,
                                          uint32_t seek, float rate, float dt);

/* Whether a moving thing is eased from where it was drawn last frame towards
 * where the lists now have it: with the easing on, in a frame that takes
 * time, and in every frame in which the world stands still, where it is held
 * where it was drawn. Otherwise it is drawn where the lists have it. */
bool scene3dWorldClockGlides(bool smooth, float dt, bool still);

/* The share of the way towards where the lists have a thing that it is drawn
 * at in a frame of dt seconds, easing at rate a second: none while the world
 * stands still, so a thing part way there stays where it was drawn. */
float scene3dWorldClockGlide(float rate, float dt, bool still);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_WORLD_CLOCK_H */
