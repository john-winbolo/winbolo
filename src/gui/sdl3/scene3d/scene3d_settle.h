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
 *Name:          Scene3D Tank Settling
 *Filename:      scene3d_settle.h
 *Purpose:
 *  How a tank on land sits a little down in the standing
 *  water of a swamp and a little up on the broken pieces
 *  lying on a rubble square, on top of how it stands on the
 *  ground (Leaning in scene3d_entities.c).
 *
 *  On a swamp the tank is read at SCENE3D_SETTLE_POINTS
 *  points along its two tracks, each moved down by the
 *  water under it (SCENE3D_SETTLE_DIP at full water), and
 *  the plane through the moved points gives how far the
 *  hull goes down and how much more it pitches and rolls
 *  (scene3dSettleFit): it sinks into the soft ground.
 *
 *  On rubble it is read at SCENE3D_SETTLE_CLEAR_POINTS
 *  points under its tracks and its belly, each needing the
 *  hull's bottom there to be over the top of what lies
 *  under it (scene3dSettleLift), and the hull rests on the
 *  highest of them as low as it can (scene3dSettleRest).
 *
 *  The entity builder eases each tank towards where it is
 *  to sit (scene3dSettleEase), so driving across is a rise
 *  and fall, then holds the hull clear of every piece under
 *  it however the easing lags (scene3dSettleClear), so that
 *  nothing on the rubble shows through it.
 *
 *  What lies on a rubble square is read from what the
 *  ground builder really built there, in whichever look
 *  and with whatever pieces a skin gives: its triangles are
 *  laid on a grid of SCENE3D_SETTLE_GRID cells a side and
 *  the highest point over the ground in each cell kept
 *  (scene3dSettleTops), once for each square as it is
 *  built.
 *********************************************************/

#ifndef SCENE3D_SETTLE_H
#define SCENE3D_SETTLE_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* All the amounts a tank settles by are here, in squares (a tank is
 * SCENE3D_TANK_LENGTH long and SCENE3D_TANK_HEIGHT high) and seconds. */

/* The points a tank on a swamp is read at: SCENE3D_SETTLE_ALONG ahead of
 * its middle, at its middle and as far behind, each on the middle of its
 * left and of its right track, SCENE3D_SETTLE_ACROSS out. */
#define SCENE3D_SETTLE_POINTS 6
#define SCENE3D_SETTLE_ALONG  0.34f
#define SCENE3D_SETTLE_ACROSS 0.24f

/* How far a point goes down with the swamp's water full under it. A small
 * dip, not a hole: a tenth of the tank's height. */
#define SCENE3D_SETTLE_DIP 0.04f

/* The most a point goes up on rubble: a piece up to this high lifts it its
 * own height, a taller one (drawn where a square's ground falls away) this
 * far. Above the tallest piece any look lays on level rubble. */
#define SCENE3D_SETTLE_LIFT 0.17f

/* Seconds the hull takes to go most of the way (all but 1/e) to where it is
 * to sit: up (SCENE3D_SETTLE_RISE), down (SCENE3D_SETTLE_FALL, slower, so
 * that it drops off a piece with some weight) and in its pitch and roll
 * (SCENE3D_SETTLE_EASE). */
#define SCENE3D_SETTLE_RISE 0.05f
#define SCENE3D_SETTLE_FALL 0.11f
#define SCENE3D_SETTLE_EASE 0.08f

/* The points the hull is held clear of the rubble at: SCENE3D_SETTLE_ROWS
 * rows from SCENE3D_SETTLE_ROW_ALONG ahead of its middle to as far behind,
 * each of four, on the two tracks (SCENE3D_SETTLE_ACROSS out) and under the
 * belly between them (SCENE3D_SETTLE_BELLY_ACROSS out). A table's cell
 * round each point is felt, so they cover the tracks and the belly with no
 * gaps. A track's bottom is at the ground; the belly is
 * SCENE3D_SETTLE_BELLY over it, so it passes over a piece lower than that. */
#define SCENE3D_SETTLE_ROWS         6
#define SCENE3D_SETTLE_ROW_ALONG    0.32f
#define SCENE3D_SETTLE_BELLY_ACROSS 0.09f
#define SCENE3D_SETTLE_BELLY        0.055f
#define SCENE3D_SETTLE_CLEAR_POINTS (SCENE3D_SETTLE_ROWS * 4)

/* Rings on the swamp's water where a moving tank's track goes into it or
 * comes out of it (scene3dSettleRings): a point counts as in the water
 * with SCENE3D_SETTLE_WET of full water under it; a tank going slower than
 * SCENE3D_SETTLE_RING_PACE squares a second makes none; each track makes
 * one at most every SCENE3D_SETTLE_RING_GAP seconds. A ring is the one a
 * shell leaves, spreading to SCENE3D_SETTLE_RING_SIZE of its size (a
 * quarter of a square across: wider than a track, less than half the
 * tank), and is gone in SCENE3D_SETTLE_RING_LIFE seconds. */
#define SCENE3D_SETTLE_WET       0.5f
#define SCENE3D_SETTLE_RING_PACE 0.2f
#define SCENE3D_SETTLE_RING_GAP  0.3f
#define SCENE3D_SETTLE_RING_SIZE 0.12f
#define SCENE3D_SETTLE_RING_LIFE 0.6f

/* A rubble square's table: cells along x (east) by cells along z (south),
 * tops[x][z], each the height of what lies there over the ground, in
 * steps of SCENE3D_SETTLE_TOP_UNIT, up to 255 of them. */
#define SCENE3D_SETTLE_GRID     16
#define SCENE3D_SETTLE_TOP_UNIT 0.002f
/* A top under this is the ground itself, drawn a little off the height it
 * is read at. */
#define SCENE3D_SETTLE_TOP_LEAST 0.004f

/* Where point i (0 .. SCENE3D_SETTLE_POINTS - 1) of a tank is: how far
 * ahead of its middle, and how far to its right (below 0 to its left).
 * Front pair first, left then right in each pair. */
void scene3dSettlePoint(int i, float *along, float *across);

/* How far a point goes up for something `top` squares high under it. */
float scene3dSettleLift(float top);

/* Where clearing point i (0 .. SCENE3D_SETTLE_CLEAR_POINTS - 1) of a tank
 * is, as scene3dSettlePoint, and how high the hull's bottom is over the
 * ground there when it stands level (0 under a track). */
void scene3dSettleClearPoint(int i, float *along, float *across,
                             float *bottom);

/* From what each clearing point needs (as scene3dSettleClear's need), where
 * the hull rests: out[0] how far up, out[1] and out[2] how much more it
 * pitches and rolls, as scene3dSettleFit's. Its bottom is clear of every
 * point, and it is tilted to lie on the highest of them along and across
 * with its middle as low as that lets it. */
void scene3dSettleRest(const float need[SCENE3D_SETTLE_CLEAR_POINTS],
                       float out[3]);

/* Raises the hull at `now` (as scene3dSettleFit's out) as far as it takes
 * for the bottom at each clearing point to be at least as high as what is
 * under it: need[i], what lies under point i (scene3dSettleLift's), less
 * how high the bottom is there. Pitch and roll are kept. */
void scene3dSettleClear(const float need[SCENE3D_SETTLE_CLEAR_POINTS],
                        float now[3]);

/* From how far each point is moved (up above 0, down below), the plane
 * through them: how far the hull goes up (out[0], squares) and how much
 * more it pitches (out[1], radians, nose up above 0) and rolls (out[2],
 * radians, its left side up above 0), as the entity builder's pitch and
 * roll go. */
void scene3dSettleFit(const float moved[SCENE3D_SETTLE_POINTS], float out[3]);

/* Moves `now` towards `want`, three numbers as scene3dSettleFit's out, for
 * dt seconds. A dt of 0 (a game paused) moves nothing. */
void scene3dSettleEase(float now[3], const float want[3], float dt);

/* What a tank's rings remember from one build to the next: which of its
 * points were in the water, and how long each track (0 left, 1 right) has
 * still to wait for its next ring. All 0 is a tank not yet read. */
typedef struct Scene3dSettleRings {
  bool    known;
  uint8_t wet;     /* bit i: point i in the water */
  float   wait[2];
} Scene3dSettleRings;

/* From how far each point is moved now (scene3dSettleFit's moved), how
 * far the tank went in the last dt seconds and r, the points (bit i for
 * point i) a ring goes out from now: where a track's point has gone into
 * the water or come out of it, the front one of that track's first, as
 * often as SCENE3D_SETTLE_RING_GAP lets. None with no time passing (r
 * kept as it was), none for a tank standing or barely moving, and none on
 * its first reading. */
unsigned scene3dSettleRings(Scene3dSettleRings *r,
                            const float moved[SCENE3D_SETTLE_POINTS],
                            float travelled, float dt);

/* Whether a triangle with a vertex in material of this vertex counts as
 * something lying on the ground: not water or foam, not small things that
 * sway or shrink away (tufts, leaves), not a flag and not see-through. */
bool scene3dSettleSolid(const Scene3dVertex *v);

/* The table of square (mx, my) from the triangles of mesh between indices
 * from and to: for each cell, the highest point over ground[x][z] (the
 * ground's height at the cell's middle) of every solid triangle over the
 * cell's middle and every corner of one in the cell, then the highest of
 * each cell and the eight round it, so that a piece is felt a track's half
 * width round it. Under SCENE3D_SETTLE_TOP_LEAST is 0. */
void scene3dSettleTops(const Scene3dMesh *mesh, uint32_t from, uint32_t to,
                       int mx, int my,
                       const float ground[SCENE3D_SETTLE_GRID]
                                         [SCENE3D_SETTLE_GRID],
                       uint8_t tops[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID]);

/* The height a table gives at (fx, fz), each 0..1 across its square: the
 * tops of the cells round the point, blended. In squares. */
float scene3dSettleTopAt(const uint8_t tops[SCENE3D_SETTLE_GRID]
                                           [SCENE3D_SETTLE_GRID],
                         float fx, float fz);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SETTLE_H */
