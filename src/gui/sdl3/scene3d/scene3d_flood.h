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
 *  A crater in sight filling with water at ultra quality.
 *  The game turns the square from crater to river at once;
 *  the 3D view builds its ground as river at once too, and
 *  the drawer then plays the water arriving over it for a
 *  few seconds, from one small record for the square: when
 *  it flooded and which of its eight neighbours were water
 *  then, the sides the water comes in from.
 *
 *  While it plays, the chunks round the square are built
 *  with the ground as it was as well, the crater and the
 *  open ground beside it (Craters filling with water in
 *  scene3d_ground.h), which the drawer draws in place of
 *  the river's ground, on the crater's square and the open
 *  ground round it, one or the other at each point: at
 *  first exactly as it was. The ground builder shapes a
 *  crater as a dry river bed, with a low sill where it
 *  opens onto water, so the two differ little: the drawer
 *  moves the ground of both from its shape as it was to
 *  its shape as it is now (the sill sinking, or rising
 *  against a dry crater beside) as the water comes in, and
 *  the two then differ in colour alone. A front sweeps
 *  across the square from the sides the water comes from,
 *  bowed and ragged, with a narrow broken band of white on
 *  it; behind it the surface rises from the crater's bed to
 *  the river's level, a little past it, and bobs back down
 *  to rest, the ground it reaches and the ground round the
 *  crater darkening wet; then a ragged edge runs out from
 *  the crater's middle, under the water first and over its
 *  rim and the ground round it last, past which the ground
 *  is drawn as it is now; the white water fades and the
 *  new water's extra chop calms, while a ring of ripples
 *  runs out into the water beside it. At the end every
 *  amount is at rest, the ground as it was is gone and the
 *  square is drawn as any river square is. A square beside
 *  one still filling that fills as well adds its side to
 *  that one's record, so that a row of craters filling one
 *  after another reads as water running along it.
 *
 *  This file says how far each part has got at an age, and
 *  how far a point of the square lies from the water it
 *  comes from; scene3d.vert.hlsl and scene3d.frag.hlsl work
 *  the same out (floodReach and floodEdge, with the sizes
 *  copied as FLOOD_*) and must stay the same. The
 *  entity builder (scene3d_entities.c) keeps the records:
 *  scene3dEntitiesFloodingIn hands them to the drawer.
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

/* The most squares filling at once that the drawer is told of; the shaders
 * have as many. */
#define SCENE3D_FLOODING_MAX 8

/* The sides of a square the water comes in from, a bit for each of its
 * eight neighbours that was water. North is towards lower y. */
#define SCENE3D_FLOOD_NORTH      0x01u
#define SCENE3D_FLOOD_EAST       0x02u
#define SCENE3D_FLOOD_SOUTH      0x04u
#define SCENE3D_FLOOD_WEST       0x08u
#define SCENE3D_FLOOD_NORTH_EAST 0x10u
#define SCENE3D_FLOOD_SOUTH_EAST 0x20u
#define SCENE3D_FLOOD_SOUTH_WEST 0x40u
#define SCENE3D_FLOOD_NORTH_WEST 0x80u

/* ---- the timings and sizes, all in seconds and squares ---- */

/* How long the front takes to cross the square from the sides the water
 * comes from to the furthest point of it. */
#define SCENE3D_FLOOD_FRONT_TIME   1.35f
/* How far the front's middle runs ahead of its ends, coming in from a
 * side, so that it is curved and not a straight line. */
#define SCENE3D_FLOOD_FRONT_BOW    0.22f
/* How far either way the front's edge wanders, so that it is ragged. */
#define SCENE3D_FLOOD_FRONT_RAGGED 0.10f
/* How wide the white water along the front is, at most: it is broken, and
 * from place to place narrower. And the most white water there is on any
 * point of the water, 0..1, so that it never lies as a sheet. */
#define SCENE3D_FLOOD_FRONT_FOAM   0.045f
#define SCENE3D_FLOOD_WHITE_MOST   0.55f
/* How far in from the sides the water comes from the surface slopes down
 * from the river's level to the rising level in the bowl, more or less from
 * place to place. */
#define SCENE3D_FLOOD_POUR_REACH   0.15f
/* How far in from those sides the surface takes to come down from the
 * river's level to the rising level in the crater: wide enough that water
 * pouring in is a slope and not a wall. */
#define SCENE3D_FLOOD_POUR_SLOPE   0.40f
/* How far out round the crater, past its own square, the edge where the
 * ground as it was gives way runs: the whole of each square beside it that
 * is built again as it was (scene3d_ground.h), whose bank and colours the
 * river's ground changes as far as its far side. And how far out round the
 * crater the ground darkens wet. */
#define SCENE3D_FLOOD_STRIP        0.999f
#define SCENE3D_FLOOD_WET_RIM      0.10f
/* How far below the river's level the crater's floor lies: the ground
 * builder gives a crater a river's bed (SCENE3D_RIVER_DEPTH under the
 * river's level), so that it fills to be a river square without changing
 * its shape. */
#define SCENE3D_FLOOD_FILL_DEPTH   0.20f
/* The rise of the surface as a spring let go: how fast it bobs, in radians
 * a second (pi puts the first high point at one second), and how much each
 * bob is damped, 0..1. 0.35 rises past the river's level by about a third
 * of SCENE3D_FLOOD_FILL_DEPTH, and each bob after is about a third of the
 * one before. */
#define SCENE3D_FLOOD_BOB_RATE     3.1415927f
#define SCENE3D_FLOOD_BOB_DAMPING  0.35f
/* When the edge where the ground as it was gives way to the ground as it
 * is now starts out from the crater's middle, and how long it takes to
 * pass the strip round it (the stage's bowl going from 1 to 0). */
#define SCENE3D_FLOOD_SINK_AT      1.6f
#define SCENE3D_FLOOD_SINK_TIME    2.0f
/* How long the white water lasts after the front has crossed. */
#define SCENE3D_FLOOD_FOAM_FADE    1.5f
/* The new water's extra chop: whole until this age, gone this much later. */
#define SCENE3D_FLOOD_CHOP_HOLD    0.5f
#define SCENE3D_FLOOD_CHOP_FADE    3.5f
/* The ring of ripples running out into the water beside the square: when
 * it sets off from the square's edge, how fast it runs and how long it
 * lasts. scene3d.frag.hlsl says how wide it is and how far it leans the
 * water (FLOOD_RING_WIDTH, FLOOD_RING_LEAN). */
#define SCENE3D_FLOOD_RING_AT      0.3f
#define SCENE3D_FLOOD_RING_SPEED   0.9f
#define SCENE3D_FLOOD_RING_TIME    2.6f
/* How long the whole plays: past it the square is plain river. The last
 * part of the bob is faded out over SCENE3D_FLOOD_REST_FADE before it. */
#define SCENE3D_FLOOD_TIME         5.0f
#define SCENE3D_FLOOD_REST_FADE    1.2f

/* How far each part has got at an age. */
typedef struct Scene3dFloodStage {
  float front; /* 0..1: how far the front has come, 1 the whole square */
  float fill;  /* how far the surface has risen from the bowl's floor to
                  the river's level, 0..1, and past 1 when above it */
  float drop;  /* how far the surface lies below the river's level, in
                  squares: (1 - fill) times SCENE3D_FLOOD_FILL_DEPTH, below
                  0 when above it */
  float foam;  /* 0..1: how much white water there is */
  float bowl;  /* 0..1: how much of the ground as it was is still drawn:
                  1 all of it, 0 none */
  float chop;  /* 0..1: how much extra chop the new water has */
  float ring;  /* how far the ring of ripples has run out from the
                  square's edge */
  float ringStrength; /* 0..1, 0 for no ring */
} Scene3dFloodStage;

/* The stage at `age` seconds after the square flooded. False when it has
 * finished playing (and for an age below 0), with *out all at rest: front,
 * fill and nothing else at 1, everything else 0, which draws the square as
 * plain river. */
bool scene3dFloodStageAt(float age, Scene3dFloodStage *out);

/* The sides the water comes in from: a bit for each neighbour whose
 * water[dx + 1][dy + 1] is true, dx and dy -1..1 (water[1][1], the square
 * itself, is not read). A corner counts only where neither side beside it
 * does, so that water along a side is not also counted round its ends. */
uint8_t scene3dFloodSides(const bool water[3][3]);

/* How far the point lies from the sides and corners the water comes in
 * from, with no bow: where the surface pours in over the lip. A large number
 * for no sides. */
float scene3dFloodEdge(uint8_t sides, float fx, float fz);

/* Which of the eight neighbours are water, a bit each as above, corners
 * counted whatever the sides beside them are. */
uint8_t scene3dFloodNeighbours(const bool water[3][3]);

/* How far the point (fx, fz) of the square, each 0..1 from its north west
 * corner, lies from the water coming in from `sides`, as the front reaches
 * it: the front has reached it when this is under front times (1 plus
 * SCENE3D_FLOOD_FRONT_BOW). From a side it is how far in the point is,
 * less the bow towards the side's middle; from a corner, how far the point
 * is from the corner over the square root of 2, so that the far corner is
 * 1 away as the far side is from a side. A large number for no sides. The
 * shaders' floodReach adds the ragged edge to it. */
float scene3dFloodReach(uint8_t sides, float fx, float fz);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_FLOOD_H */
