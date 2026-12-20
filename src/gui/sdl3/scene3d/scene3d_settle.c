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
 *Filename:      scene3d_settle.c
 *Purpose:
 *  A tank sitting down in swamp water and up on rubble:
 *  where it is read, how the readings make a plane, the
 *  easing, and a rubble square's table of tops. See
 *  scene3d_settle.h.
 *********************************************************/

#include "scene3d_settle.h"

#include <math.h>
#include <string.h>

#define GRID SCENE3D_SETTLE_GRID

void scene3dSettlePoint(int i, float *along, float *across) {
  int row = i / 2;
  *along = row == 0 ? SCENE3D_SETTLE_ALONG
           : row == 1 ? 0.0f
                      : -SCENE3D_SETTLE_ALONG;
  *across = (i & 1) ? SCENE3D_SETTLE_ACROSS : -SCENE3D_SETTLE_ACROSS;
}

float scene3dSettleLift(float top) {
  if (!(top > 0.0f)) return 0.0f;
  return top < SCENE3D_SETTLE_LIFT ? top : SCENE3D_SETTLE_LIFT;
}

void scene3dSettleClearPoint(int i, float *along, float *across,
                             float *bottom) {
  static const float kAcross[4] = { -SCENE3D_SETTLE_ACROSS,
                                    -SCENE3D_SETTLE_BELLY_ACROSS,
                                    SCENE3D_SETTLE_BELLY_ACROSS,
                                    SCENE3D_SETTLE_ACROSS };
  int row = i / 4, col = i % 4;
  *along = SCENE3D_SETTLE_ROW_ALONG -
           2.0f * SCENE3D_SETTLE_ROW_ALONG * (float)row /
               (float)(SCENE3D_SETTLE_ROWS - 1);
  *across = kAcross[col];
  *bottom = col == 1 || col == 2 ? SCENE3D_SETTLE_BELLY : 0.0f;
}

void scene3dSettleClear(const float need[SCENE3D_SETTLE_CLEAR_POINTS],
                        float now[3]) {
  float pa = tanf(now[1]), pc = -tanf(now[2]), up = 0.0f;
  int i;
  for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
    float a, c, bottom, d;
    scene3dSettleClearPoint(i, &a, &c, &bottom);
    d = need[i] - (now[0] + pa * a + pc * c);
    if (d > up) up = d;
  }
  now[0] += up;
}

void scene3dSettleFit(const float moved[SCENE3D_SETTLE_POINTS], float out[3]) {
  float mean = 0.0f, sa = 0.0f, saa = 0.0f, sc = 0.0f, scc = 0.0f;
  int i;
  for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
    float a, c;
    scene3dSettlePoint(i, &a, &c);
    mean += moved[i];
    sa += a * moved[i];
    saa += a * a;
    sc += c * moved[i];
    scc += c * c;
  }
  /* The points lie in a grid about the middle, so the plane's height and
     its two slopes are found apart. */
  out[0] = mean / (float)SCENE3D_SETTLE_POINTS;
  out[1] = atanf(sa / saa);
  /* Higher on the left, to which `across` runs below 0, is a roll above
     0. */
  out[2] = atanf(-sc / scc);
}

/* The slope of the line that lies on or over every one of the n points
 * (x[k], y[k]) and is lowest at x = 0: through the two highest round 0, or
 * level through the highest of all. */
static float restSlope(const float *x, const float *y, int n) {
  float best = -1e30f, slope = 0.0f;
  int i, j, k;
  for (k = 0; k < n; k++) {
    if (y[k] > best) best = y[k];
  }
  for (i = 0; i < n; i++) {
    for (j = 0; j < n; j++) {
      float s, at0;
      bool over = true;
      if (!(x[i] < 0.0f && x[j] > 0.0f)) continue;
      s = (y[j] - y[i]) / (x[j] - x[i]);
      at0 = y[i] - s * x[i];
      for (k = 0; k < n && over; k++) {
        over = y[k] <= at0 + s * x[k] + 1e-6f;
      }
      if (over && at0 < best) {
        best = at0;
        slope = s;
      }
    }
  }
  return slope;
}

void scene3dSettleRest(const float need[SCENE3D_SETTLE_CLEAR_POINTS],
                       float out[3]) {
  float rowAt[SCENE3D_SETTLE_ROWS], rowMost[SCENE3D_SETTLE_ROWS];
  float colAt[4], colMost[4], pa, pc;
  int i;
  for (i = 0; i < SCENE3D_SETTLE_ROWS; i++) rowMost[i] = -1e30f;
  for (i = 0; i < 4; i++) colMost[i] = -1e30f;
  /* The highest need in each row across the tank and in each line along
     it give its pitch and its roll apart. */
  for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
    float a, c, bottom;
    scene3dSettleClearPoint(i, &a, &c, &bottom);
    rowAt[i / 4] = a;
    colAt[i % 4] = c;
    if (need[i] > rowMost[i / 4]) rowMost[i / 4] = need[i];
    if (need[i] > colMost[i % 4]) colMost[i % 4] = need[i];
  }
  pa = restSlope(rowAt, rowMost, SCENE3D_SETTLE_ROWS);
  pc = restSlope(colAt, colMost, 4);
  /* The two slopes found apart can add up to too much where what holds
     the hull up lies across a corner, so none, half and all of each are
     tried, and the hull lies where its middle is lowest, the less tilted
     of two as low. */
  {
    float bestH = 1e30f, bestA = 0.0f, bestC = 0.0f, bestTilt = 0.0f;
    int ka, kc;
    for (ka = 0; ka <= 2; ka++) {
      for (kc = 0; kc <= 2; kc++) {
        float sa = pa * 0.5f * (float)ka, sc = pc * 0.5f * (float)kc;
        float h = -1e30f, tilt = sa * sa + sc * sc;
        for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
          h = fmaxf(h, need[i] - sa * rowAt[i / 4] - sc * colAt[i % 4]);
        }
        if (h < bestH - 1e-5f || (h < bestH + 1e-5f && tilt < bestTilt)) {
          bestH = h;
          bestA = sa;
          bestC = sc;
          bestTilt = tilt;
        }
      }
    }
    out[0] = bestH;
    out[1] = atanf(bestA);
    /* Higher on the left, to which `across` runs below 0, is a roll above
       0. */
    out[2] = atanf(-bestC);
  }
}

void scene3dSettleEase(float now[3], const float want[3], float dt) {
  float k;
  int i;
  if (!(dt > 0.0f)) return;
  for (i = 0; i < 3; i++) {
    float t = i > 0                ? SCENE3D_SETTLE_EASE
              : want[0] > now[0] ? SCENE3D_SETTLE_RISE
                                 : SCENE3D_SETTLE_FALL;
    k = 1.0f - expf(-dt / t);
    now[i] += (want[i] - now[i]) * k;
  }
}

unsigned scene3dSettleRings(Scene3dSettleRings *r,
                            const float moved[SCENE3D_SETTLE_POINTS],
                            float travelled, float dt) {
  unsigned wet = 0u, changed, rings = 0u;
  int i, side;
  if (!(dt > 0.0f)) return 0u;
  for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
    if (moved[i] < -SCENE3D_SETTLE_WET * SCENE3D_SETTLE_DIP) wet |= 1u << i;
  }
  changed = r->known ? (wet ^ r->wet) : 0u;
  r->known = true;
  r->wet = (uint8_t)wet;
  for (side = 0; side < 2; side++) {
    r->wait[side] -= dt;
    if (r->wait[side] < 0.0f) r->wait[side] = 0.0f;
  }
  if (!(travelled > SCENE3D_SETTLE_RING_PACE * dt)) return 0u;
  /* Points run front to back, left then right in each pair. */
  for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
    side = i & 1;
    if ((changed & (1u << i)) == 0u || r->wait[side] > 0.0f) continue;
    rings |= 1u << i;
    r->wait[side] = SCENE3D_SETTLE_RING_GAP;
  }
  return rings;
}

bool scene3dSettleSolid(const Scene3dVertex *in) {
  Scene3dVertex plain;
  const Scene3dVertex *v = &plain;
  float m;
  int material;
  /* A turret's part as it would be if it did not turn. */
  scene3dVertexUnmarked(in, &plain);
  if (v->rgba[3] < 255) return false;
  if (SCENE3D_VERTEX_NAMED(v)) {
    m = v->tag[0];
  } else {
    m = sqrtf(v->normal[0] * v->normal[0] + v->normal[1] * v->normal[1] +
              v->normal[2] * v->normal[2]);
  }
  material = (int)(m + 0.5f);
  switch (material) {
    case (int)SCENE3D_MATERIAL_WATER:
    case (int)SCENE3D_MATERIAL_LEAVES:
    case (int)SCENE3D_MATERIAL_CLOTH:
    case (int)SCENE3D_MATERIAL_BOW_WAVE:
    case (int)SCENE3D_MATERIAL_LEAVES_FAR:
    case (int)SCENE3D_MATERIAL_CANOPY:
    case (int)SCENE3D_MATERIAL_TUFT:
    case (int)SCENE3D_MATERIAL_FOAM:
    case (int)SCENE3D_MATERIAL_WING:
      return false;
    default:
      return true;
  }
}

/* Keeps h at cell (i, j) where it is higher than what is there. */
static void topNote(float top[GRID][GRID], int i, int j, float h) {
  if (i < 0 || j < 0 || i >= GRID || j >= GRID) return;
  if (h > top[i][j]) top[i][j] = h;
}

void scene3dSettleTops(const Scene3dMesh *mesh, uint32_t from, uint32_t to,
                       int mx, int my,
                       const float ground[SCENE3D_SETTLE_GRID]
                                         [SCENE3D_SETTLE_GRID],
                       uint8_t tops[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID]) {
  float top[GRID][GRID];
  uint32_t t;
  int i, j;

  memset(top, 0, sizeof(top));
  if (to > mesh->indexCount) to = mesh->indexCount;
  for (t = from; t + 2 < to; t += 3) {
    const Scene3dVertex *v[3];
    float u[3], w[3], area;
    int k, i0, i1, j0, j1;
    bool solid = true;
    for (k = 0; k < 3; k++) {
      uint32_t at = mesh->indices[t + (uint32_t)k];
      if (at >= mesh->vertCount) {
        solid = false;
        break;
      }
      v[k] = &mesh->verts[at];
      solid = solid && scene3dSettleSolid(v[k]);
    }
    if (!solid) continue;
    /* In cells across the square. */
    for (k = 0; k < 3; k++) {
      u[k] = (v[k]->pos[0] - (float)mx) * (float)GRID;
      w[k] = (v[k]->pos[2] - (float)my) * (float)GRID;
      i = (int)floorf(u[k]);
      j = (int)floorf(w[k]);
      if (i >= 0 && j >= 0 && i < GRID && j < GRID) {
        topNote(top, i, j, v[k]->pos[1] - ground[i][j]);
      }
    }
    area = (u[1] - u[0]) * (w[2] - w[0]) - (u[2] - u[0]) * (w[1] - w[0]);
    if (fabsf(area) < 1e-6f) continue; /* upright: its corners are enough */
    i0 = (int)floorf(fminf(u[0], fminf(u[1], u[2])) - 0.5f);
    i1 = (int)ceilf(fmaxf(u[0], fmaxf(u[1], u[2])) - 0.5f);
    j0 = (int)floorf(fminf(w[0], fminf(w[1], w[2])) - 0.5f);
    j1 = (int)ceilf(fmaxf(w[0], fmaxf(w[1], w[2])) - 0.5f);
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > GRID - 1) i1 = GRID - 1;
    if (j1 > GRID - 1) j1 = GRID - 1;
    for (i = i0; i <= i1; i++) {
      for (j = j0; j <= j1; j++) {
        float cu = (float)i + 0.5f, cw = (float)j + 0.5f;
        float b1 = ((cu - u[0]) * (w[2] - w[0]) - (u[2] - u[0]) * (cw - w[0])) /
                   area;
        float b2 = ((u[1] - u[0]) * (cw - w[0]) - (cu - u[0]) * (w[1] - w[0])) /
                   area;
        float b0 = 1.0f - b1 - b2;
        if (b0 < -1e-4f || b1 < -1e-4f || b2 < -1e-4f) continue;
        topNote(top, i, j,
                b0 * v[0]->pos[1] + b1 * v[1]->pos[1] + b2 * v[2]->pos[1] -
                    ground[i][j]);
      }
    }
  }
  /* Felt a cell round, and kept in thousandths. */
  for (i = 0; i < GRID; i++) {
    for (j = 0; j < GRID; j++) {
      float h = 0.0f;
      int a, b;
      for (a = i - 1; a <= i + 1; a++) {
        for (b = j - 1; b <= j + 1; b++) {
          if (a >= 0 && b >= 0 && a < GRID && b < GRID && top[a][b] > h) {
            h = top[a][b];
          }
        }
      }
      if (h < SCENE3D_SETTLE_TOP_LEAST) h = 0.0f;
      h = h / SCENE3D_SETTLE_TOP_UNIT + 0.5f;
      tops[i][j] = (uint8_t)(h > 255.0f ? 255.0f : h);
    }
  }
}

float scene3dSettleTopAt(const uint8_t tops[SCENE3D_SETTLE_GRID]
                                           [SCENE3D_SETTLE_GRID],
                         float fx, float fz) {
  float u = fx * (float)GRID - 0.5f, w = fz * (float)GRID - 0.5f;
  float tu, tw;
  int i, j, i1, j1;
  if (!(u > 0.0f)) u = 0.0f;
  if (!(w > 0.0f)) w = 0.0f;
  if (u > (float)(GRID - 1)) u = (float)(GRID - 1);
  if (w > (float)(GRID - 1)) w = (float)(GRID - 1);
  i = (int)u;
  j = (int)w;
  i1 = i + 1 < GRID ? i + 1 : i;
  j1 = j + 1 < GRID ? j + 1 : j;
  tu = u - (float)i;
  tw = w - (float)j;
  return SCENE3D_SETTLE_TOP_UNIT *
         ((1.0f - tu) * ((1.0f - tw) * (float)tops[i][j] +
                         tw * (float)tops[i][j1]) +
          tu * ((1.0f - tw) * (float)tops[i1][j] + tw * (float)tops[i1][j1]));
}
