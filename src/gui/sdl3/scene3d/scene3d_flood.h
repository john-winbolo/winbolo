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
 *Name:          Scene3D flood
 *Filename:      scene3d_flood.h
 *Purpose:
 *  Craters in sight filling with water at ultra quality.
 *  The game turns a square from crater to river at once;
 *  the 3D view builds its ground as river at once too, and
 *  the drawer then plays the water arriving over it, from
 *  one small record for each square: when its tile turned,
 *  the sides that were water then (water that was not
 *  itself still filling), and which of its neighbours were
 *  crater or water.
 *
 *  Squares filling that share an edge are one body of
 *  water, with one front. Each square has nine points, its
 *  corners, the middles of its sides and its middle, and
 *  each point a time the water reaches it: the points along
 *  a side that was water at the square's turn are reached
 *  when it turned, and from there the water runs along the
 *  bed at the square's own speed, never reaching a point
 *  before every filling square that point belongs to has
 *  turned. A point on a side shared with a square that has
 *  not turned yet is reached as the water would reach it;
 *  when that square turns, the point is reached again at
 *  that moment, and the water runs on from there into it,
 *  so that a front that had to stop at the edge sets off
 *  again from where it stopped. Points on the bank (beside
 *  land) are reached a little later than the bed's middle,
 *  so that the front is bowed. Between the nine points the
 *  time is blended, so that the front is one line across
 *  every square of the body.
 *
 *  Everything the drawer plays at a point goes by how long
 *  ago the water reached it (scene3dFloodLocalAt): the
 *  water there, low at first over the bed and filling to
 *  the river's level a second later; white water along the
 *  front; the ground moving from its shape as it was to its
 *  shape as it is now; the ground as it was giving way to
 *  the ground as it is now; the new water's extra chop. A
 *  body plays until every point of it has been at rest for
 *  SCENE3D_FLOOD_SETTLE, and every square of it then stops
 *  together, drawn as any river square is.
 *
 *  The ground builder keeps a dry crater beside a square it
 *  saw fill open to it, the bed running on at one depth,
 *  and lets that square's water down to the bed short of
 *  the edge (scene3d_ground.h, Craters filling with water),
 *  so that a front waiting for the next square to turn
 *  stops on the bed as a shallow edge, and stays so if the
 *  square never turns.
 *
 *  This file works out the times and the amounts;
 *  scene3d.vert.hlsl and scene3d.frag.hlsl blend the times
 *  and work the amounts out the same way (floodAgeAt,
 *  floodFill and the FLOOD_* sizes) and must stay the same.
 *  The entity builder (scene3d_entities.c) keeps the
 *  records: scene3dEntitiesFloodMapIn hands them to the
 *  drawer, and scene3dEntitiesFloodingIn to the view for the
 *  ground builder.
 *
 *  Plain C over the C library, with no GPU, so the unit
 *  tests run it directly.
 *********************************************************/

#ifndef SCENE3D_FLOOD_H
#define SCENE3D_FLOOD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The most squares filling at once the entity builder keeps: well past what
 * a field of mines going off together turns. A square that turns with every
 * one of them playing joins no body and is simply water. */
#define SCENE3D_FLOODING_MAX 128
/* The rows of four numbers scene3dEntitiesFloodingIn gives for each square,
 * which the ground builder reads. */
#define SCENE3D_FLOOD_ROWS 4

/* The sides of a square, a bit for each of its eight neighbours. North is
 * towards lower y. */
#define SCENE3D_FLOOD_NORTH      0x01u
#define SCENE3D_FLOOD_EAST       0x02u
#define SCENE3D_FLOOD_SOUTH      0x04u
#define SCENE3D_FLOOD_WEST       0x08u
#define SCENE3D_FLOOD_NORTH_EAST 0x10u
#define SCENE3D_FLOOD_SOUTH_EAST 0x20u
#define SCENE3D_FLOOD_SOUTH_WEST 0x40u
#define SCENE3D_FLOOD_NORTH_WEST 0x80u

/* ---- the timings and sizes, in seconds and squares ---- */

/* How fast the front runs along the bed, in squares a second, for the first
 * square of a body; each square after it takes the speed half way between
 * the one it joins and the pace at which the view saw the squares turn
 * (the square root of this times one over the time between the two
 * turning), within SPEED_LEAST and SPEED_MOST. */
#define SCENE3D_FLOOD_SPEED       1.3f
#define SCENE3D_FLOOD_SPEED_LEAST 0.7f
#define SCENE3D_FLOOD_SPEED_MOST  2.4f
/* How much later than the bed's middle a point on the bank is reached: as
 * long as the front takes to run this far at SCENE3D_FLOOD_SPEED. */
#define SCENE3D_FLOOD_BANK_LAG    0.12f
/* A point no water reaches: further off than any play. */
#define SCENE3D_FLOOD_NEVER       10000.0f

/* How far below the river's level the bed lies: the ground builder gives a
 * crater a river's bed (SCENE3D_RIVER_DEPTH under the river's level), so
 * that it fills to be a river square without changing its shape. */
#define SCENE3D_FLOOD_FILL_DEPTH  0.20f
/* How full the water is as it reaches a point, 0..1 of FILL_DEPTH: low over
 * the bed. */
#define SCENE3D_FLOOD_POOL        0.25f
/* The rise from there as a spring let go: its own rate in radians a second
 * and how much it is damped, 0..1. 2.4 and 0.55 fill it in about a second,
 * a little past the river's level, back down to it soon after. */
#define SCENE3D_FLOOD_RISE_RATE   2.4f
#define SCENE3D_FLOOD_RISE_DAMP   0.55f
/* How long the white water along the front lasts at a point. And the most
 * white water on any point of the water, 0..1, so that it never lies as a
 * sheet. */
#define SCENE3D_FLOOD_FOAM_TIME   0.30f
#define SCENE3D_FLOOD_WHITE_MOST  0.55f
/* How far in from a side that was water the surface takes to come down
 * from the river's level to the water's at the point: water pouring in is
 * a slope and not a wall. And how far from such a side the white water of
 * the pour reaches, more or less from place to place. */
#define SCENE3D_FLOOD_POUR_SLOPE  0.40f
#define SCENE3D_FLOOD_POUR_REACH  0.15f
/* When the ground moves from its shape as it was to its shape as it is now:
 * from SHAPE_LEAD before the water reaches the point to SHAPE_LAG after,
 * so that a sill that held the water out goes down just ahead of it. */
#define SCENE3D_FLOOD_SHAPE_LEAD  0.35f
#define SCENE3D_FLOOD_SHAPE_LAG   0.25f
/* When the ground as it was gives way to the ground as it is now, after
 * the water reaches the point; the drawer moves it a little either way
 * from place to place (FLOOD_NEW_RAGGED in the fragment shader). */
#define SCENE3D_FLOOD_NEW_AT      0.80f
/* The new water's extra chop: whole until this age, gone this much later. */
#define SCENE3D_FLOOD_CHOP_HOLD   0.3f
#define SCENE3D_FLOOD_CHOP_FADE   2.7f
/* How long after the water reaches a point everything there is at rest;
 * the bob of the rise is faded out over SCENE3D_FLOOD_REST_FADE before
 * it. */
#define SCENE3D_FLOOD_SETTLE      3.2f
#define SCENE3D_FLOOD_REST_FADE   1.2f

/* A square filling, as the entity builder records it. */
typedef struct Scene3dFloodSquare {
  int     x, y;
  float   born;  /* when its tile turned, on the entity builder's clock */
  float   speed; /* how fast the front runs across it */
  uint8_t sides; /* the sides that were water when it turned, water that
                    was not filling then (scene3dFloodSides) */
  uint8_t basin; /* which neighbours were crater or water then
                    (scene3dFloodNeighbours) */
  bool    road;  /* a road whose look changed as a square beside it
                    filled, a road become a bridge: its ground keeps the
                    road's shape until its look changes
                    (scene3dFloodShapeAt) */
} Scene3dFloodSquare;

/* What the water does at a point, by how long ago it reached it. */
typedef struct Scene3dFloodLocal {
  bool  wet;   /* the water has reached it */
  float fill;  /* how far the surface has risen from the bed to the river's
                  level, POOL..1 and a little past it; 0 while dry */
  float drop;  /* how far the surface lies below the river's level:
                  (1 - fill) times FILL_DEPTH, below 0 when above it */
  float foam;  /* 0..1: white water along the front */
  float shape; /* 0..1: how far the ground has moved from its shape as it
                  was to its shape as it is now */
  bool  now;   /* the ground as it is now is drawn here, not as it was */
  float chop;  /* 0..1: the new water's extra chop */
} Scene3dFloodLocal;

/* The amounts at a point the water reached `age` seconds ago (below 0: not
 * yet). False once everything there is at rest, at SCENE3D_FLOOD_SETTLE
 * and after, with *out as plain river: wet, fill 1, shape 1, now, and
 * nothing else. */
bool scene3dFloodLocalAt(float age, Scene3dFloodLocal *out);

/* How far one layer of the ground (`now` false: as it was; true: as it is
 * now) is moved toward the other's shape, 0..1, at a point the water reached
 * `age` seconds ago: off a road (`road` 0) the layer as it was by
 * Scene3dFloodLocal.shape and the layer as it is now by the rest; on a road
 * whose look changes with the flood (`road` 1, Scene3dFloodSquare.road) not
 * at all, so the road stays where it was, never sinking into the water, until
 * it gives way to the bridge's deck already standing where it will be; and
 * between the two blended. */
float scene3dFloodShapeAt(float age, float road, bool now);

/* The sides the water comes in from: a bit for each neighbour whose
 * water[dx + 1][dy + 1] is true, dx and dy -1..1 (water[1][1], the square
 * itself, is not read). A corner counts only where neither side beside it
 * does, so that water along a side is not also counted round its ends. */
uint8_t scene3dFloodSides(const bool water[3][3]);

/* Which of the eight neighbours are set, a bit each as above, corners
 * counted whatever the sides beside them are. */
uint8_t scene3dFloodNeighbours(const bool water[3][3]);

/* How far the point lies from the sides and corners the water comes in
 * from: where the surface pours in over the edge. A large number for no
 * sides. */
float scene3dFloodEdge(uint8_t sides, float fx, float fz);

/* The speed of a square that joins one whose speed is joinedSpeed, turning
 * `between` seconds after it; SCENE3D_FLOOD_SPEED for between below 0,
 * a square that joins none. */
float scene3dFloodSpeedAfter(float joinedSpeed, float between);

/* Which body each of the count squares (at most SCENE3D_FLOODING_MAX) is
 * in, squares sharing an edge being one: body[i] is the lowest index of
 * the squares of square i's body. */
void scene3dFloodBodies(const Scene3dFloodSquare *squares, int count,
                        int body[]);

/* The time the water reaches each of the nine points of each square
 * (above), on the records' clock: time[k][i * 3 + j] for the point i
 * halves of a square east and j south of square k's north west corner.
 * SCENE3D_FLOOD_NEVER for a point it never reaches. */
void scene3dFloodTimes(const Scene3dFloodSquare *squares, int count,
                       float time[][9]);

/* When the water reaches the point (fx, fz) of a square, each 0..1 from its
 * north west corner, from its nine times: blended between the four of them
 * round the point. */
float scene3dFloodTimeAt(const float time[9], float fx, float fz);

/* When each square's body has finished playing: SCENE3D_FLOOD_SETTLE after
 * the latest time any point of it is reached. */
void scene3dFloodEnds(const Scene3dFloodSquare *squares, int count,
                      const float time[][9], float end[]);

/* ---- what the drawer reads (scene3dEntitiesFloodMapIn) ----
 *
 * The times of the squares filling, laid out for the shaders as a grid of
 * SCENE3D_FLOOD_MAP_SIDE by SCENE3D_FLOOD_MAP_SIDE points half a square
 * apart over a window SCENE3D_FLOOD_MAP_SQUARES squares across, from its
 * north west corner: point (i, j) at x + i / 2, y + j / 2, texel
 * [j * SCENE3D_FLOOD_MAP_SIDE + i]. Each point: the time the water reaches
 * it, the height of the ground at the middle of its square, 1 on a side
 * that was water when its square turned (where the water pours in) and 0
 * elsewhere, and for a point of a square filling 2 if it is a point of
 * roads whose look changes with the flood (Scene3dFloodSquare.road) and of
 * no other square filling, else 1.
 * The points round the squares filling, up to
 * SCENE3D_FLOOD_MAP_RING squares out, take the first three of the nearest
 * point of the nearest square filling, so that the ground built round a
 * square reads the time where it meets it, and 0.5 for the last. Every
 * other point is all 0. The shaders blend the four points round a place as
 * scene3dFloodTimeAt blends a square's nine. */
#define SCENE3D_FLOOD_MAP_SQUARES 64
#define SCENE3D_FLOOD_MAP_SIDE    (2 * SCENE3D_FLOOD_MAP_SQUARES + 1)
#define SCENE3D_FLOOD_MAP_RING    2

/* Lays the squares that are playing (play[k]) out as above, over the window
 * whose north west corner is square (x, y). Squares outside it are left
 * out. ground[k] is the height of the ground at square k's middle. */
void scene3dFloodMapFill(const Scene3dFloodSquare *squares, int count,
                         const float time[][9], const float ground[],
                         const bool play[], int x, int y, float (*texel)[4]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_FLOOD_H */
