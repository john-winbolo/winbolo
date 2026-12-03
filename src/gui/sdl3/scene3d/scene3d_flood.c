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
#include <stdlib.h>
#include <string.h>

static float floodClamp01(float v) {
  return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* 0 at a, 1 at b, smooth between: HLSL's smoothstep. */
static float floodSmooth(float a, float b, float v) {
  float t = floodClamp01((v - a) / (b - a));
  return t * t * (3.0f - 2.0f * t);
}

static void floodAtRest(Scene3dFloodLocal *out) {
  out->wet = true;
  out->fill = 1.0f;
  out->drop = 0.0f;
  out->foam = 0.0f;
  out->shape = 1.0f;
  out->now = true;
  out->chop = 0.0f;
}

bool scene3dFloodLocalAt(float age, Scene3dFloodLocal *out) {
  float zeta = SCENE3D_FLOOD_RISE_DAMP, rate = SCENE3D_FLOOD_RISE_RATE;
  float wd, rise, rest;
  if (!(age < SCENE3D_FLOOD_SETTLE)) {
    floodAtRest(out);
    return false;
  }
  out->shape = floodSmooth(-SCENE3D_FLOOD_SHAPE_LEAD, SCENE3D_FLOOD_SHAPE_LAG,
                           age);
  out->now = age >= SCENE3D_FLOOD_NEW_AT;
  if (age < 0.0f) {
    out->wet = false;
    out->fill = 0.0f;
    out->drop = SCENE3D_FLOOD_FILL_DEPTH;
    out->foam = 0.0f;
    out->chop = 0.0f;
    return true;
  }
  out->wet = true;
  /* A spring let go from the low pool: it rises past the river's level a
     little and settles back, and the last of it is faded out. */
  wd = rate * sqrtf(1.0f - zeta * zeta);
  rise = 1.0f - expf(-zeta * rate * age) *
                    (cosf(wd * age) +
                     zeta / sqrtf(1.0f - zeta * zeta) * sinf(wd * age));
  out->fill = SCENE3D_FLOOD_POOL + (1.0f - SCENE3D_FLOOD_POOL) * rise;
  rest = 1.0f - floodSmooth(SCENE3D_FLOOD_SETTLE - SCENE3D_FLOOD_REST_FADE,
                            SCENE3D_FLOOD_SETTLE, age);
  out->fill = 1.0f + (out->fill - 1.0f) * rest;
  out->drop = (1.0f - out->fill) * SCENE3D_FLOOD_FILL_DEPTH;
  out->foam = 1.0f - floodSmooth(0.0f, SCENE3D_FLOOD_FOAM_TIME, age);
  out->chop = 1.0f - floodSmooth(SCENE3D_FLOOD_CHOP_HOLD,
                                 SCENE3D_FLOOD_CHOP_HOLD +
                                     SCENE3D_FLOOD_CHOP_FADE,
                                 age);
  return true;
}

float scene3dFloodShapeAt(float age, float road, bool now) {
  float shape = floodSmooth(-SCENE3D_FLOOD_SHAPE_LEAD, SCENE3D_FLOOD_SHAPE_LAG,
                            age);
  return (now ? 1.0f - shape : shape) * (1.0f - floodClamp01(road));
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

float scene3dFloodSpeedAfter(float joinedSpeed, float between) {
  float seen, speed;
  if (!(between >= 0.0f)) return SCENE3D_FLOOD_SPEED;
  /* The pace the squares were seen turning at, one square in `between`,
     taken half way from the speed the front had, and held between the
     least and the most. */
  seen = 1.0f / (between > 0.05f ? between : 0.05f);
  speed = 0.5f * joinedSpeed + 0.5f * sqrtf(SCENE3D_FLOOD_SPEED * seen);
  if (speed < SCENE3D_FLOOD_SPEED_LEAST) speed = SCENE3D_FLOOD_SPEED_LEAST;
  if (speed > SCENE3D_FLOOD_SPEED_MOST) speed = SCENE3D_FLOOD_SPEED_MOST;
  return speed;
}

void scene3dFloodBodies(const Scene3dFloodSquare *squares, int count,
                        int body[]) {
  bool changed = true;
  int a, b;
  if (count > SCENE3D_FLOODING_MAX) count = SCENE3D_FLOODING_MAX;
  for (a = 0; a < count; a++) body[a] = a;
  /* Each takes the lowest body of the squares beside it, until none
     changes: every square of a body then has its lowest index. */
  while (changed) {
    changed = false;
    for (a = 0; a < count; a++) {
      for (b = 0; b < count; b++) {
        if (body[b] < body[a] &&
            abs(squares[a].x - squares[b].x) +
                    abs(squares[a].y - squares[b].y) ==
                1) {
          body[a] = body[b];
          changed = true;
        }
      }
    }
  }
}

/* The nine points of a square, i halves east and j halves south of its
 * north west corner: whether the side or corner bit `side` runs through
 * point (i, j). */
static bool floodOnSide(uint8_t side, int i, int j) {
  switch (side) {
    case SCENE3D_FLOOD_NORTH: return j == 0;
    case SCENE3D_FLOOD_SOUTH: return j == 2;
    case SCENE3D_FLOOD_WEST: return i == 0;
    case SCENE3D_FLOOD_EAST: return i == 2;
    case SCENE3D_FLOOD_NORTH_EAST: return i == 2 && j == 0;
    case SCENE3D_FLOOD_SOUTH_EAST: return i == 2 && j == 2;
    case SCENE3D_FLOOD_SOUTH_WEST: return i == 0 && j == 2;
    default: return i == 0 && j == 0;
  }
}

/* The bit for the neighbour dx, dy (-1..1, not both 0). */
static uint8_t floodBitOf(int dx, int dy) {
  if (dx == 0) return dy < 0 ? SCENE3D_FLOOD_NORTH : SCENE3D_FLOOD_SOUTH;
  if (dy == 0) return dx < 0 ? SCENE3D_FLOOD_WEST : SCENE3D_FLOOD_EAST;
  if (dx > 0) return dy < 0 ? SCENE3D_FLOOD_NORTH_EAST : SCENE3D_FLOOD_SOUTH_EAST;
  return dy < 0 ? SCENE3D_FLOOD_NORTH_WEST : SCENE3D_FLOOD_SOUTH_WEST;
}

#define FLOOD_POINTS (SCENE3D_FLOODING_MAX * 9)
/* Room to find a body's points by where they are: a power of two well over
 * FLOOD_POINTS. */
#define FLOOD_HASH 4096

/* The index of the body's point at lattice place (lx, ly), adding it if it
 * is not there yet. */
static int floodPoint(int *hash, int *px, int *py, int *points, int lx,
                      int ly) {
  unsigned h = ((unsigned)lx * 73856093u ^ (unsigned)ly * 19349663u) &
               (FLOOD_HASH - 1);
  while (hash[h] >= 0) {
    int q = hash[h];
    if (px[q] == lx && py[q] == ly) return q;
    h = (h + 1) & (FLOOD_HASH - 1);
  }
  hash[h] = *points;
  px[*points] = lx;
  py[*points] = ly;
  return (*points)++;
}

void scene3dFloodTimes(const Scene3dFloodSquare *squares, int count,
                       float time[][9]) {
  static const int kStep[8][2] = { { -1, -1 }, { -1, 0 }, { -1, 1 },
                                   { 0, -1 },  { 0, 1 },  { 1, -1 },
                                   { 1, 0 },   { 1, 1 } };
  int *body, *hash, *px, *py, *at;
  float *t, *from, *lag;
  int k;
  if (count > SCENE3D_FLOODING_MAX) count = SCENE3D_FLOODING_MAX;
  if (count <= 0) return;
  body = (int *)malloc(sizeof(int) * (size_t)count);
  hash = (int *)malloc(sizeof(int) * FLOOD_HASH);
  px = (int *)malloc(sizeof(int) * FLOOD_POINTS);
  py = (int *)malloc(sizeof(int) * FLOOD_POINTS);
  at = (int *)malloc(sizeof(int) * (size_t)count * 9);
  t = (float *)malloc(sizeof(float) * FLOOD_POINTS);
  from = (float *)malloc(sizeof(float) * FLOOD_POINTS);
  lag = (float *)malloc(sizeof(float) * FLOOD_POINTS);
  if (body == NULL || hash == NULL || px == NULL || py == NULL || at == NULL ||
      t == NULL || from == NULL || lag == NULL) {
    /* Without the memory: every point reached as its square turned. */
    for (k = 0; k < count; k++) {
      int p;
      for (p = 0; p < 9; p++) time[k][p] = squares[k].born;
    }
    goto done;
  }
  scene3dFloodBodies(squares, count, body);
  for (k = 0; k < count; k++) {
    int points = 0, s, p, round;
    bool any = false, changed = true;
    if (body[k] != k) continue;
    for (p = 0; p < FLOOD_HASH; p++) hash[p] = -1;
    /* The body's points, each once however many of its squares it is on. */
    for (s = k; s < count; s++) {
      if (body[s] != k) continue;
      for (p = 0; p < 9; p++) {
        int before = points;
        int q = floodPoint(hash, px, py, &points, 2 * squares[s].x + p / 3,
                           2 * squares[s].y + p % 3);
        if (q == before) {
          t[q] = SCENE3D_FLOOD_NEVER;
          from[q] = -SCENE3D_FLOOD_NEVER;
          lag[q] = 0.0f;
        }
        at[s * 9 + p] = q;
      }
    }
    /* No point is reached before every square it lies on has turned; one on
       the bank is reached a little after. A neighbour is in the body when
       the point one square that way is one of its points and lies on a
       square of it. */
    for (s = k; s < count; s++) {
      if (body[s] != k) continue;
      for (p = 0; p < 9; p++) {
        int q = at[s * 9 + p], di = p / 3 - 1, dj = p % 3 - 1, dx, dy;
        if (squares[s].born > from[q]) from[q] = squares[s].born;
        for (dx = (di < 0 ? -1 : 0); dx <= (di > 0 ? 1 : 0); dx++) {
          for (dy = (dj < 0 ? -1 : 0); dy <= (dj > 0 ? 1 : 0); dy++) {
            int o;
            bool inBody = false;
            if (dx == 0 && dy == 0) continue;
            for (o = k; o < count && !inBody; o++) {
              inBody = body[o] == k && squares[o].x == squares[s].x + dx &&
                       squares[o].y == squares[s].y + dy;
            }
            if (!inBody && !(squares[s].basin & floodBitOf(dx, dy))) {
              lag[q] = SCENE3D_FLOOD_BANK_LAG / SCENE3D_FLOOD_SPEED;
            }
          }
        }
      }
    }
    /* The water comes in along the sides that were water. */
    for (s = k; s < count; s++) {
      int b;
      if (body[s] != k) continue;
      for (b = 0; b < 8; b++) {
        uint8_t side = (uint8_t)(1u << b);
        if (!(squares[s].sides & side)) continue;
        for (p = 0; p < 9; p++) {
          if (floodOnSide(side, p / 3, p % 3)) {
            int q = at[s * 9 + p];
            if (from[q] < t[q]) t[q] = from[q];
            any = true;
          }
        }
      }
    }
    if (!any) {
      /* Water from nowhere the view saw: it rises from the middles. */
      for (s = k; s < count; s++) {
        if (body[s] == k) t[at[s * 9 + 4]] = from[at[s * 9 + 4]];
      }
    }
    /* And runs along the bed of each square at that square's speed, until
       nothing is reached any sooner. */
    for (round = 0; changed && round < FLOOD_POINTS; round++) {
      changed = false;
      for (s = k; s < count; s++) {
        if (body[s] != k) continue;
        for (p = 0; p < 9; p++) {
          float tp = t[at[s * 9 + p]];
          int n;
          if (tp >= SCENE3D_FLOOD_NEVER) continue;
          for (n = 0; n < 8; n++) {
            int i = p / 3 + kStep[n][0], j = p % 3 + kStep[n][1], q;
            float cand;
            if (i < 0 || i > 2 || j < 0 || j > 2) continue;
            q = at[s * 9 + i * 3 + j];
            cand = tp + (kStep[n][0] != 0 && kStep[n][1] != 0 ? 0.70710678f
                                                               : 0.5f) /
                            squares[s].speed;
            if (cand < from[q]) cand = from[q];
            if (cand < t[q] - 1e-6f) {
              t[q] = cand;
              changed = true;
            }
          }
        }
      }
    }
    for (s = k; s < count; s++) {
      if (body[s] != k) continue;
      for (p = 0; p < 9; p++) {
        int q = at[s * 9 + p];
        time[s][p] = t[q] >= SCENE3D_FLOOD_NEVER ? SCENE3D_FLOOD_NEVER
                                                 : t[q] + lag[q];
      }
    }
  }
done:
  free(body);
  free(hash);
  free(px);
  free(py);
  free(at);
  free(t);
  free(from);
  free(lag);
}

float scene3dFloodTimeAt(const float time[9], float fx, float fz) {
  float u = floodClamp01(fx) * 2.0f, v = floodClamp01(fz) * 2.0f;
  int i = u < 1.0f ? 0 : 1, j = v < 1.0f ? 0 : 1;
  float tu = u - (float)i, tv = v - (float)j;
  float a = time[i * 3 + j], b = time[(i + 1) * 3 + j];
  float c = time[i * 3 + j + 1], d = time[(i + 1) * 3 + j + 1];
  return (a * (1.0f - tu) + b * tu) * (1.0f - tv) +
         (c * (1.0f - tu) + d * tu) * tv;
}

void scene3dFloodEnds(const Scene3dFloodSquare *squares, int count,
                      const float time[][9], float end[]) {
  int body[SCENE3D_FLOODING_MAX];
  float latest[SCENE3D_FLOODING_MAX];
  int s, p;
  if (count > SCENE3D_FLOODING_MAX) count = SCENE3D_FLOODING_MAX;
  if (count <= 0) return;
  scene3dFloodBodies(squares, count, body);
  for (s = 0; s < count; s++) latest[s] = -SCENE3D_FLOOD_NEVER;
  for (s = 0; s < count; s++) {
    float l = squares[s].born;
    for (p = 0; p < 9; p++) {
      if (time[s][p] < SCENE3D_FLOOD_NEVER && time[s][p] > l) l = time[s][p];
    }
    if (l > latest[body[s]]) latest[body[s]] = l;
  }
  for (s = 0; s < count; s++) {
    end[s] = latest[body[s]] + SCENE3D_FLOOD_SETTLE;
  }
}

void scene3dFloodMapFill(const Scene3dFloodSquare *squares, int count,
                         const float time[][9], const float ground[],
                         const bool play[], int x, int y,
                         float (*texel)[4]) {
  const int side = SCENE3D_FLOOD_MAP_SIDE;
  int k, i, j;
  if (count > SCENE3D_FLOODING_MAX) count = SCENE3D_FLOODING_MAX;
  memset(texel, 0, sizeof(texel[0]) * (size_t)side * (size_t)side);
  /* The squares' own points. */
  for (k = 0; k < count; k++) {
    int b, p;
    int ox = 2 * (squares[k].x - x), oy = 2 * (squares[k].y - y);
    if (!play[k] || ox < 0 || oy < 0 || ox + 2 >= side || oy + 2 >= side) {
      continue;
    }
    for (p = 0; p < 9; p++) {
      float *at = texel[(oy + p % 3) * side + ox + p / 3];
      bool source = false;
      for (b = 0; b < 8; b++) {
        uint8_t bit = (uint8_t)(1u << b);
        source = source || ((squares[k].sides & bit) &&
                            floodOnSide(bit, p / 3, p % 3));
      }
      /* A point two squares share has one time; the first written keeps
         its height, and a side of either that was water marks it. It is a
         road's whose look changes with the flood only if it is no other
         square's: a crater's bank beside a road goes down with its water. */
      if (at[3] == 0.0f) at[1] = ground[k];
      at[0] = time[k][p];
      at[2] = at[2] > 0.5f || source ? 1.0f : 0.0f;
      at[3] = squares[k].road && at[3] != 1.0f ? 2.0f : 1.0f;
    }
  }
  /* The points round them: those of the nearest point of the nearest
     square, up to SCENE3D_FLOOD_MAP_RING squares out. */
  for (j = 0; j < side; j++) {
    for (i = 0; i < side; i++) {
      float *at = texel[j * side + i];
      float best = (float)SCENE3D_FLOOD_MAP_RING + 0.01f;
      int nearest = -1, ci = 0, cj = 0;
      if (at[3] != 0.0f) continue;
      for (k = 0; k < count; k++) {
        int ox = 2 * (squares[k].x - x), oy = 2 * (squares[k].y - y);
        int qi, qj;
        float d;
        if (!play[k] || ox < 0 || oy < 0 || ox + 2 >= side || oy + 2 >= side) {
          continue;
        }
        qi = i < ox ? ox : i > ox + 2 ? ox + 2 : i;
        qj = j < oy ? oy : j > oy + 2 ? oy + 2 : j;
        d = 0.5f * (float)(abs(i - qi) > abs(j - qj) ? abs(i - qi)
                                                     : abs(j - qj));
        if (d < best) {
          best = d;
          nearest = k;
          ci = qi;
          cj = qj;
        }
      }
      if (nearest >= 0) {
        const float *from = texel[cj * side + ci];
        at[0] = from[0];
        at[1] = from[1];
        at[2] = from[2];
        at[3] = 0.5f;
      }
    }
  }
}
