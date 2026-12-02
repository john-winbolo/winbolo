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
 *Filename:      scene3d_flood.c
 *Purpose:
 *  How far a crater filling with water has got: see
 *  scene3d_flood.h.
 *********************************************************/

#include "scene3d_flood.h"

#include <math.h>

static float floodClamp01(float v) {
  return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* 0 at a, 1 at b, smooth between: HLSL's smoothstep. */
static float floodSmooth(float a, float b, float v) {
  float t = floodClamp01((v - a) / (b - a));
  return t * t * (3.0f - 2.0f * t);
}

static void floodAtRest(Scene3dFloodStage *out) {
  out->front = 1.0f;
  out->fill = 1.0f;
  out->drop = 0.0f;
  out->foam = 0.0f;
  out->bowl = 0.0f;
  out->chop = 0.0f;
  out->ring = 0.0f;
  out->ringStrength = 0.0f;
}

bool scene3dFloodStageAt(float age, Scene3dFloodStage *out) {
  float zeta = SCENE3D_FLOOD_BOB_DAMPING;
  float rate = SCENE3D_FLOOD_BOB_RATE;
  float decay, bob, rest, ringAge, t;

  if (!(age >= 0.0f) || age >= SCENE3D_FLOOD_TIME) {
    floodAtRest(out);
    return false;
  }
  /* Quickly off the sides and slowing as it reaches the far side. */
  t = floodClamp01(age / SCENE3D_FLOOD_FRONT_TIME);
  out->front = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - 0.4f * t);
  /* A spring let go from the floor: its rise over-runs the river's level
     and bobs back, less each time. `rate` is how fast it bobs, and the
     spring's own rate is that over the square root of 1 less zeta
     squared. */
  decay = zeta * rate / sqrtf(1.0f - zeta * zeta);
  bob = expf(-decay * age) *
        (cosf(rate * age) +
         zeta / sqrtf(1.0f - zeta * zeta) * sinf(rate * age));
  rest = 1.0f - floodSmooth(SCENE3D_FLOOD_TIME - SCENE3D_FLOOD_REST_FADE,
                            SCENE3D_FLOOD_TIME, age);
  out->fill = 1.0f - bob * rest;
  out->drop = (1.0f - out->fill) * SCENE3D_FLOOD_FILL_DEPTH;
  out->foam = 1.0f - floodSmooth(SCENE3D_FLOOD_FRONT_TIME,
                                 SCENE3D_FLOOD_FRONT_TIME +
                                     SCENE3D_FLOOD_FOAM_FADE,
                                 age);
  out->bowl = 1.0f - floodSmooth(SCENE3D_FLOOD_SINK_AT,
                                 SCENE3D_FLOOD_SINK_AT +
                                     SCENE3D_FLOOD_SINK_TIME,
                                 age);
  out->chop = 1.0f - floodSmooth(SCENE3D_FLOOD_CHOP_HOLD,
                                 SCENE3D_FLOOD_CHOP_HOLD +
                                     SCENE3D_FLOOD_CHOP_FADE,
                                 age);
  ringAge = age - SCENE3D_FLOOD_RING_AT;
  if (ringAge > 0.0f && ringAge < SCENE3D_FLOOD_RING_TIME) {
    out->ring = ringAge * SCENE3D_FLOOD_RING_SPEED;
    out->ringStrength =
        floodSmooth(0.0f, 0.25f, ringAge) *
        (1.0f - floodSmooth(0.0f, SCENE3D_FLOOD_RING_TIME, ringAge));
  } else {
    out->ring = 0.0f;
    out->ringStrength = 0.0f;
  }
  return true;
}

uint8_t scene3dFloodSides(const bool water[3][3]) {
  uint8_t sides = 0;
  bool north = water[1][0], south = water[1][2];
  bool west = water[0][1], east = water[2][1];
  if (north) sides |= SCENE3D_FLOOD_NORTH;
  if (east) sides |= SCENE3D_FLOOD_EAST;
  if (south) sides |= SCENE3D_FLOOD_SOUTH;
  if (west) sides |= SCENE3D_FLOOD_WEST;
  if (water[2][0] && !north && !east) sides |= SCENE3D_FLOOD_NORTH_EAST;
  if (water[2][2] && !south && !east) sides |= SCENE3D_FLOOD_SOUTH_EAST;
  if (water[0][2] && !south && !west) sides |= SCENE3D_FLOOD_SOUTH_WEST;
  if (water[0][0] && !north && !west) sides |= SCENE3D_FLOOD_NORTH_WEST;
  return sides;
}

uint8_t scene3dFloodNeighbours(const bool water[3][3]) {
  uint8_t bits = 0;
  if (water[1][0]) bits |= SCENE3D_FLOOD_NORTH;
  if (water[2][1]) bits |= SCENE3D_FLOOD_EAST;
  if (water[1][2]) bits |= SCENE3D_FLOOD_SOUTH;
  if (water[0][1]) bits |= SCENE3D_FLOOD_WEST;
  if (water[2][0]) bits |= SCENE3D_FLOOD_NORTH_EAST;
  if (water[2][2]) bits |= SCENE3D_FLOOD_SOUTH_EAST;
  if (water[0][2]) bits |= SCENE3D_FLOOD_SOUTH_WEST;
  if (water[0][0]) bits |= SCENE3D_FLOOD_NORTH_WEST;
  return bits;
}

float scene3dFloodReach(uint8_t sides, float fx, float fz) {
  /* How near the middle of each side the point is, 0 at the corners. */
  float alongX = 4.0f * fx * (1.0f - fx), alongZ = 4.0f * fz * (1.0f - fz);
  float bow = SCENE3D_FLOOD_FRONT_BOW;
  /* From a corner, the far corner is as far as the far side is from a
     side. */
  float corner = 0.70710678f;
  float d = 8.0f;
  if (sides & SCENE3D_FLOOD_NORTH) d = fminf(d, fz - bow * alongX);
  if (sides & SCENE3D_FLOOD_SOUTH) d = fminf(d, 1.0f - fz - bow * alongX);
  if (sides & SCENE3D_FLOOD_WEST) d = fminf(d, fx - bow * alongZ);
  if (sides & SCENE3D_FLOOD_EAST) d = fminf(d, 1.0f - fx - bow * alongZ);
  if (sides & SCENE3D_FLOOD_NORTH_EAST) {
    d = fminf(d, corner * sqrtf((1.0f - fx) * (1.0f - fx) + fz * fz));
  }
  if (sides & SCENE3D_FLOOD_SOUTH_EAST) {
    d = fminf(d, corner * sqrtf((1.0f - fx) * (1.0f - fx) +
                                 (1.0f - fz) * (1.0f - fz)));
  }
  if (sides & SCENE3D_FLOOD_SOUTH_WEST) {
    d = fminf(d, corner * sqrtf(fx * fx + (1.0f - fz) * (1.0f - fz)));
  }
  if (sides & SCENE3D_FLOOD_NORTH_WEST) {
    d = fminf(d, corner * sqrtf(fx * fx + fz * fz));
  }
  return d;
}

float scene3dFloodEdge(uint8_t sides, float fx, float fz) {
  float d = 8.0f;
  if (sides & SCENE3D_FLOOD_NORTH) d = fminf(d, fz);
  if (sides & SCENE3D_FLOOD_SOUTH) d = fminf(d, 1.0f - fz);
  if (sides & SCENE3D_FLOOD_WEST) d = fminf(d, fx);
  if (sides & SCENE3D_FLOOD_EAST) d = fminf(d, 1.0f - fx);
  if (sides & SCENE3D_FLOOD_NORTH_EAST) {
    d = fminf(d, sqrtf((1.0f - fx) * (1.0f - fx) + fz * fz));
  }
  if (sides & SCENE3D_FLOOD_SOUTH_EAST) {
    d = fminf(d, sqrtf((1.0f - fx) * (1.0f - fx) + (1.0f - fz) * (1.0f - fz)));
  }
  if (sides & SCENE3D_FLOOD_SOUTH_WEST) {
    d = fminf(d, sqrtf(fx * fx + (1.0f - fz) * (1.0f - fz)));
  }
  if (sides & SCENE3D_FLOOD_NORTH_WEST) d = fminf(d, sqrtf(fx * fx + fz * fz));
  return d;
}
