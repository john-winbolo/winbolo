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
 *Name:          Scene3D Models
 *Filename:      scene3d_models.c
 *Purpose:
 *  Low-poly models of the things on the map, made in code.
 *  See scene3d_models.h.
 *********************************************************/

#include "scene3d_models.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "scene3d_camera.h"
#include "scene3d_ground.h"
#include "scene3d_mesh.h"

#define PI_F 3.14159265359f

static const uint8_t kGrey[4] = { 128, 128, 128, 255 };

static void setRgb(uint8_t out[4], int r, int g, int b) {
  out[0] = (uint8_t)r;
  out[1] = (uint8_t)g;
  out[2] = (uint8_t)b;
  out[3] = 255;
}

/* a moved a fraction t of the way to b. */
static void mixRgb(uint8_t out[4], const uint8_t a[4], const uint8_t b[4],
                   float t) {
  int c;
  for (c = 0; c < 3; c++) {
    out[c] = (uint8_t)((float)a[c] + ((float)b[c] - (float)a[c]) * t + 0.5f);
  }
  out[3] = 255;
}

static void lighten(uint8_t out[4], const uint8_t in[4], float t) {
  static const uint8_t white[4] = { 255, 255, 255, 255 };
  mixRgb(out, in, white, t);
}

static void darken(uint8_t out[4], const uint8_t in[4], float t) {
  static const uint8_t black[4] = { 0, 0, 0, 255 };
  mixRgb(out, in, black, t);
}

static bool addBox(Scene3dMesh *out, float x0, float y0, float z0, float x1,
                   float y1, float z1, const uint8_t rgba[4]) {
  float lo[3], hi[3];
  lo[0] = x0;
  lo[1] = y0;
  lo[2] = z0;
  hi[0] = x1;
  hi[1] = y1;
  hi[2] = z1;
  return scene3dMeshAddBox(out, lo, hi, rgba, SCENE3D_FACE_ALL);
}

/* A side view pushed across the model from x0 to x1. The outline is (z, y)
 * pairs, counter-clockwise as drawn with z to the right and y up, which is
 * the model seen from its west side with its front (north) on the left. */
static bool addProfileX(Scene3dMesh *out, const float (*zy)[2], int n,
                        float x0, float x1, const uint8_t rgba[4]) {
  float uv[SCENE3D_MAX_RING][2];
  int i;
  if (n > SCENE3D_MAX_RING) return false;
  /* The prism reads (y, z) pairs, which is this picture mirrored, so the
     order turns round to stay counter-clockwise. */
  for (i = 0; i < n; i++) {
    uv[i][0] = zy[n - 1 - i][1];
    uv[i][1] = zy[n - 1 - i][0];
  }
  return scene3dMeshAddPrism(out, (const float (*)[2])uv, n, SCENE3D_AXIS_X,
                             x0, x1, rgba, SCENE3D_CAP_BOTH);
}

/* A view from above pushed up from y0 to y1. The outline is (x, z) pairs,
 * counter-clockwise as drawn on the map with north up. */
static bool addOutlineY(Scene3dMesh *out, const float (*xz)[2], int n, float y0,
                     float y1, const uint8_t rgba[4]) {
  float uv[SCENE3D_MAX_RING][2];
  int i;
  if (n > SCENE3D_MAX_RING) return false;
  for (i = 0; i < n; i++) {
    uv[i][0] = xz[i][1];
    uv[i][1] = xz[i][0];
  }
  return scene3dMeshAddPrism(out, (const float (*)[2])uv, n, SCENE3D_AXIS_Y,
                             y0, y1, rgba, SCENE3D_CAP_BOTH);
}

/* A triangle wound whichever way faces it away from `inside`. */
static bool addTriAwayFrom(Scene3dMesh *out, const float p0[3],
                           const float p1[3], const float p2[3],
                           const float inside[3], const uint8_t rgba[4]) {
  float e1[3], e2[3], n[3], to[3];
  int c;
  for (c = 0; c < 3; c++) {
    e1[c] = p1[c] - p0[c];
    e2[c] = p2[c] - p0[c];
    to[c] = p0[c] - inside[c];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0.0f) {
    return scene3dMeshAddTri(out, p0, p2, p1, NULL, rgba);
  }
  return scene3dMeshAddTri(out, p0, p1, p2, NULL, rgba);
}

/* A thin square rod of half-width `half` from `from` to `to`, its four sides
 * only: both ends are meant to be buried in something. */
static bool addRod(Scene3dMesh *out, const float from[3], const float to[3],
                   float half, const uint8_t rgba[4]) {
  float dir[3], side[3], up[3], mid[3], a[4][3], b[4][3], len, flat;
  bool ok = true;
  int i, k;

  for (k = 0; k < 3; k++) {
    dir[k] = to[k] - from[k];
    mid[k] = (from[k] + to[k]) * 0.5f;
  }
  len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
  if (len < 1e-6f) return true;
  for (k = 0; k < 3; k++) dir[k] /= len;
  flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
  if (flat < 1e-3f) {
    side[0] = 1.0f;
    side[1] = 0.0f;
    side[2] = 0.0f;
  } else {
    side[0] = dir[2] / flat;
    side[1] = 0.0f;
    side[2] = -dir[0] / flat;
  }
  up[0] = dir[1] * side[2] - dir[2] * side[1];
  up[1] = dir[2] * side[0] - dir[0] * side[2];
  up[2] = dir[0] * side[1] - dir[1] * side[0];
  for (i = 0; i < 4; i++) {
    float s = (i == 0 || i == 3) ? -half : half;
    float u = i < 2 ? half : -half;
    for (k = 0; k < 3; k++) {
      a[i][k] = from[k] + side[k] * s + up[k] * u;
      b[i][k] = to[k] + side[k] * s + up[k] * u;
    }
  }
  for (i = 0; i < 4 && ok; i++) {
    int j = (i + 1) % 4;
    ok = addTriAwayFrom(out, a[i], a[j], b[j], mid, rgba) &&
         addTriAwayFrom(out, a[i], b[j], b[i], mid, rgba);
  }
  return ok;
}

/* A solid that comes to a point above and below a ring round (cx, cy, cz). */
static bool addGem(Scene3dMesh *out, float cx, float cy, float cz, float r,
                   float tall, int sides, float turn, const uint8_t rgba[4]) {
  return scene3dMeshAddFrustum(out, cx, cz, cy - tall, cy, 0.0f, r, sides, turn,
                               rgba, 0) &&
         scene3dMeshAddFrustum(out, cx, cz, cy, cy + tall, r, 0.0f, sides, turn,
                               rgba, 0);
}

/* Names the material of every vertex from firstVert on in its tag, with
 * `carried` beside it (SCENE3D_TAG_NONE). */
static void setCarry(Scene3dMesh *m, uint32_t firstVert, float material,
                     float carried) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) {
    m->verts[i].tag[0] = material;
    m->verts[i].tag[1] = carried;
  }
}

/* A vertex of white water lying on the surface, facing up: `amount` (0..1)
 * is how much of the place foam covers, in `material` (SCENE3D_MATERIAL_FOAM
 * or _BOW_WAVE), carrying how broken it is. Room must have been made. */
static void addFoamVert(Scene3dMesh *out, float x, float y, float z,
                        const uint8_t rgb[3], float amount, float broken,
                        float material) {
  Scene3dVertex *v = &out->verts[out->vertCount++];
  int alpha = (int)(amount * 254.0f + 0.5f);
  v->pos[0] = x;
  v->pos[1] = y;
  v->pos[2] = z;
  v->normal[0] = 0.0f;
  v->normal[1] = 1.0f;
  v->normal[2] = 0.0f;
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  v->tag[0] = material;
  v->tag[1] = broken;
  v->rgba[0] = rgb[0];
  v->rgba[1] = rgb[1];
  v->rgba[2] = rgb[2];
  /* Never 255, which would make it solid. */
  v->rgba[3] = (uint8_t)(alpha > 254 ? 254 : alpha < 0 ? 0 : alpha);
}

/* The quad a b c d of vertices already in the mesh, as two triangles wound
 * to face up. */
static void addFoamQuad(Scene3dMesh *out, uint32_t a, uint32_t b, uint32_t c,
                        uint32_t d) {
  const float *p0 = out->verts[a].pos, *p1 = out->verts[b].pos;
  const float *p2 = out->verts[c].pos, *p3 = out->verts[d].pos;
  /* How far the quad faces up, from its two diagonals, which still works
     where two corners are one point. */
  float up = (p2[2] - p0[2]) * (p3[0] - p1[0]) -
             (p2[0] - p0[0]) * (p3[2] - p1[2]);
  if (up < 0.0f) {
    uint32_t swap = b;
    b = d;
    d = swap;
  }
  out->indices[out->indexCount++] = a;
  out->indices[out->indexCount++] = b;
  out->indices[out->indexCount++] = c;
  out->indices[out->indexCount++] = a;
  out->indices[out->indexCount++] = c;
  out->indices[out->indexCount++] = d;
}

/* Rings of white water lying flat at height y round the origin, joined
 * into bands: ring k has radius rad[k] (0 for a point in the middle), and
 * how much foam lies on it, how broken that is and its colour. Each ring is
 * pushed in and out a little round its way, the same for every ring, by
 * `wobble` of its radius, so the bands are not drawn with compasses. */
static bool addFoamRings(Scene3dMesh *out, int rings, const float *rad,
                         const float *amount, const float *broken,
                         const uint8_t (*rgb)[3], int sides, float y,
                         float wobble) {
  uint32_t first = out->vertCount;
  int k, s;
  if (!scene3dMeshReserve(out, (uint32_t)(rings * sides),
                          (uint32_t)((rings - 1) * sides * 6))) {
    return false;
  }
  for (k = 0; k < rings; k++) {
    for (s = 0; s < sides; s++) {
      float a = (float)s * (2.0f * PI_F / (float)sides);
      float r = rad[k] * (1.0f + wobble * (0.6f * sinf(3.0f * a + 0.7f) +
                                           0.4f * sinf(5.0f * a + 2.1f)));
      addFoamVert(out, cosf(a) * r, y, sinf(a) * r, rgb[k], amount[k],
                  broken[k], SCENE3D_MATERIAL_FOAM);
    }
  }
  for (k = 0; k + 1 < rings; k++) {
    for (s = 0; s < sides; s++) {
      uint32_t in = first + (uint32_t)(k * sides);
      uint32_t on = first + (uint32_t)((k + 1) * sides);
      uint32_t s1 = (uint32_t)((s + 1) % sides);
      addFoamQuad(out, in + (uint32_t)s, in + s1, on + s1, on + (uint32_t)s);
    }
  }
  return true;
}

/* A quad of track, wound whichever way faces it away from `inside`, whose
 * corners carry how far round the loop they are: `a` at p0 and p3, `b` at p1
 * and p2. */
static bool addTrackQuad(Scene3dMesh *out, const float p0[3], const float p1[3],
                         const float p2[3], const float p3[3],
                         const float inside[3], float a, float b,
                         const uint8_t rgba[4]) {
  float e1[3], e2[3], n[3], to[3];
  uint32_t first = out->vertCount;
  bool flip, ok;
  int c;
  for (c = 0; c < 3; c++) {
    e1[c] = p1[c] - p0[c];
    e2[c] = p3[c] - p0[c];
    to[c] = p0[c] - inside[c];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  flip = n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0.0f;
  ok = flip ? scene3dMeshAddQuad(out, p0, p3, p2, p1, NULL, rgba)
            : scene3dMeshAddQuad(out, p0, p1, p2, p3, NULL, rgba);
  if (!ok) return false;
  setCarry(out, first, SCENE3D_MATERIAL_TRACK, a);
  out->verts[first + (flip ? 3u : 1u)].tag[1] = b;
  out->verts[first + 2u].tag[1] = b;
  return true;
}

/* One track: the band of links that runs round the loop, and on the side
 * away from the hull the same band seen edge on round a dark plate. `loop`
 * is the track from its side, (z, y) pairs from the front of the bottom run
 * back along the ground and forward again over the top. */
static bool addTrack(Scene3dMesh *out, const float (*loop)[2], int n,
                     float inner, float outer, const uint8_t rgba[4],
                     const uint8_t plateCol[4]) {
  /* Links to a square; the shader draws this many. */
  const float perSquare = 12.0f;
  float at[SCENE3D_MAX_RING + 1], round = 0.0f, fit;
  float midZ = 0.0f, midY = 0.0f;
  float inside[3], hub[3];
  bool ok = true;
  int i;

  if (n > SCENE3D_MAX_RING) return false;
  for (i = 0; i < n; i++) {
    int j = (i + 1) % n;
    float dz = loop[j][0] - loop[i][0], dy = loop[j][1] - loop[i][1];
    at[i] = round;
    round += sqrtf(dz * dz + dy * dy);
    midZ += loop[i][0] / (float)n;
    midY += loop[i][1] / (float)n;
  }
  /* A whole number of links round the loop, so the last meets the first. */
  fit = floorf(round * perSquare + 0.5f) / (round * perSquare);
  for (i = 0; i < n; i++) at[i] *= fit;
  at[n] = round * fit;
  inside[0] = (inner + outer) * 0.5f;
  inside[1] = midY;
  inside[2] = midZ;
  hub[0] = outer;
  hub[1] = midY;
  hub[2] = midZ;

  for (i = 0; i < n && ok; i++) {
    int j = (i + 1) % n;
    float p0[3], p1[3], p2[3], p3[3], q0[3], q1[3], away[3];
    const float keep = 0.60f; /* how far in the band's inner edge is */
    p0[0] = inner;
    p0[1] = loop[i][1];
    p0[2] = loop[i][0];
    p1[0] = inner;
    p1[1] = loop[j][1];
    p1[2] = loop[j][0];
    p2[0] = outer;
    p2[1] = loop[j][1];
    p2[2] = loop[j][0];
    p3[0] = outer;
    p3[1] = loop[i][1];
    p3[2] = loop[i][0];
    ok = addTrackQuad(out, p0, p1, p2, p3, inside, at[i], at[i + 1], rgba);
    /* The band on the outer side, and the plate inside it. */
    q0[0] = q1[0] = outer;
    q0[1] = midY + (loop[i][1] - midY) * keep;
    q0[2] = midZ + (loop[i][0] - midZ) * (1.0f - (1.0f - keep) * 0.22f);
    q1[1] = midY + (loop[j][1] - midY) * keep;
    q1[2] = midZ + (loop[j][0] - midZ) * (1.0f - (1.0f - keep) * 0.22f);
    away[0] = inner;
    away[1] = midY;
    away[2] = midZ;
    ok = ok && addTrackQuad(out, p3, p2, q1, q0, away, at[i], at[i + 1], rgba);
    ok = ok && addTriAwayFrom(out, hub, q0, q1, away, plateCol);
  }
  return ok;
}

/* The tank, lifted by baseY so the same parts stand on a boat's deck. */
static bool tankAt(Scene3dMesh *out, const uint8_t team[4], float baseY) {
  static const float track[8][2] = {
    { -0.40f, 0.06f }, { -0.35f, 0.00f }, { 0.35f, 0.00f }, { 0.40f, 0.06f },
    { 0.40f, 0.13f },  { 0.36f, 0.18f },  { -0.36f, 0.18f }, { -0.40f, 0.13f }
  };
  static const float hull[7][2] = {
    { -0.38f, 0.15f }, { -0.32f, 0.08f }, { 0.36f, 0.08f }, { 0.38f, 0.14f },
    { 0.38f, 0.26f },  { -0.14f, 0.28f }, { -0.38f, 0.20f }
  };
  static const float turret[6][2] = {
    { -0.19f, 0.30f }, { -0.15f, 0.27f }, { 0.20f, 0.27f }, { 0.23f, 0.31f },
    { 0.19f, 0.385f }, { -0.12f, 0.385f }
  };
  float trackAt[8][2], hullAt[7][2], turretAt[6][2];
  uint8_t trackCol[4], wheelCol[4], gunCol[4], turretCol[4], guardCol[4];
  uint8_t deckCol[4], hatchCol[4], grilleCol[4];
  const float muzzle = baseY + SCENE3D_TANK_MUZZLE_HEIGHT;
  uint32_t first;
  bool ok = true;
  int i, side;

  if (team == NULL) team = kGrey;
  setRgb(trackCol, 40, 40, 44);
  setRgb(wheelCol, 86, 86, 92);
  setRgb(gunCol, 66, 68, 74);
  setRgb(grilleCol, 34, 34, 38);
  lighten(turretCol, team, 0.20f);
  lighten(guardCol, team, 0.34f);
  darken(deckCol, team, 0.16f);
  lighten(hatchCol, team, 0.55f);
  for (i = 0; i < 8; i++) {
    trackAt[i][0] = track[i][0];
    trackAt[i][1] = track[i][1] + baseY;
  }
  for (i = 0; i < 7; i++) {
    hullAt[i][0] = hull[i][0];
    hullAt[i][1] = hull[i][1] + baseY;
  }
  for (i = 0; i < 6; i++) {
    turretAt[i][0] = turret[i][0];
    turretAt[i][1] = turret[i][1] + baseY;
  }

  for (side = -1; side <= 1 && ok; side += 2) {
    float inner = (float)side * 0.17f, outer = (float)side * 0.31f;
    /* The track, three wheels showing through its side, and a guard over it
       in a pale shade of the team colour, which is what marks the tank out
       from above. The guard stops short of the track's outer edge, so the
       links running under it show from above too. */
    float guardEdge = (float)side * 0.275f;
    ok = addTrack(out, (const float (*)[2])trackAt, 8, inner, outer, trackCol,
                  grilleCol);
    for (i = -1; i <= 1 && ok; i++) {
      float z = (float)i * 0.24f;
      float w0 = (float)side * 0.300f, w1 = (float)side * 0.316f;
      ok = addBox(out, w0 < w1 ? w0 : w1, baseY + 0.055f, z - 0.055f,
                  w0 < w1 ? w1 : w0, baseY + 0.125f, z + 0.055f, wheelCol);
    }
    ok = ok && addBox(out, inner < guardEdge ? inner : guardEdge,
                      baseY + 0.18f, -0.39f,
                      inner < guardEdge ? guardEdge : inner, baseY + 0.205f,
                      0.39f, guardCol);
  }
  ok = ok && addProfileX(out, (const float (*)[2])hullAt, 7, -0.19f, 0.19f,
                         team);
  /* The engine deck behind the turret, with a grille. */
  ok = ok && addBox(out, -0.16f, baseY + 0.26f, 0.22f, 0.16f, baseY + 0.295f,
                    0.37f, deckCol);
  ok = ok && addBox(out, -0.11f, baseY + 0.295f, 0.25f, 0.11f, baseY + 0.305f,
                    0.34f, grilleCol);
  ok = ok && addProfileX(out, (const float (*)[2])turretAt, 6, -0.15f, 0.15f,
                         turretCol);
  ok = ok && scene3dMeshAddFrustum(out, 0.045f, 0.06f, baseY + 0.385f,
                                   baseY + SCENE3D_TANK_HEIGHT, 0.065f, 0.055f,
                                   6, 0.0f, hatchCol, SCENE3D_CAP_END);
  /* The gun: a mantlet on the turret's face, the barrel and a thicker
     muzzle. */
  ok = ok && addBox(out, -0.06f, muzzle - 0.045f, -0.215f, 0.06f,
                    muzzle + 0.04f, -0.15f, gunCol);
  first = out->vertCount;
  ok = ok && addBox(out, -0.022f, muzzle - 0.022f, -0.50f, 0.022f,
                    muzzle + 0.022f, -0.215f, gunCol);
  ok = ok && addBox(out, -0.032f, muzzle - 0.032f, -0.56f, 0.032f,
                    muzzle + 0.032f, -0.49f, gunCol);
  /* The barrel slides back when the gun fires. */
  if (ok) setCarry(out, first, SCENE3D_MATERIAL_GUN, 1.0f);
  /* Two exhaust pipes at the back of the engine deck. */
  ok = ok && addBox(out, -0.13f, baseY + 0.24f, 0.37f, -0.09f, baseY + 0.33f,
                    0.40f, grilleCol);
  ok = ok && addBox(out, 0.09f, baseY + 0.24f, 0.37f, 0.13f, baseY + 0.33f,
                    0.40f, grilleCol);
  return ok;
}

bool scene3dModelTank(Scene3dMesh *out, const uint8_t team[4]) {
  return tankAt(out, team, 0.0f);
}

bool scene3dModelBoat(Scene3dMesh *out) {
  static const float hull[7][2] = {
    { 0.00f, -0.52f }, { -0.29f, -0.24f }, { -0.34f, 0.30f }, { -0.25f, 0.48f },
    { 0.25f, 0.48f },  { 0.34f, 0.30f },   { 0.29f, -0.24f }
  };
  float deck[7][2];
  uint8_t hullCol[4], deckCol[4], rimCol[4], benchCol[4];
  bool ok;
  int i;

  setRgb(hullCol, 112, 72, 42);
  setRgb(deckCol, 176, 136, 84);
  setRgb(rimCol, 140, 94, 54);
  setRgb(benchCol, 126, 84, 50);
  for (i = 0; i < 7; i++) {
    deck[i][0] = hull[i][0] * 0.86f;
    deck[i][1] = hull[i][1] * 0.88f;
  }
  ok = addOutlineY(out, hull, 7, -0.06f, 0.09f, hullCol) &&
       addOutlineY(out, (const float (*)[2])deck, 7, 0.09f,
                   SCENE3D_BOAT_DECK_HEIGHT, deckCol);
  /* A gunwale: one low plank standing along each edge of the hull. */
  for (i = 0; i < 7 && ok; i++) {
    int j = (i + 1) % 7;
    float plank[4][2];
    plank[0][0] = hull[i][0];
    plank[0][1] = hull[i][1];
    plank[1][0] = hull[j][0];
    plank[1][1] = hull[j][1];
    plank[2][0] = deck[j][0];
    plank[2][1] = deck[j][1];
    plank[3][0] = deck[i][0];
    plank[3][1] = deck[i][1];
    ok = addOutlineY(out, (const float (*)[2])plank, 4, 0.09f, 0.165f, rimCol);
  }
  /* A bench across the stern. */
  ok = ok && addBox(out, -0.27f, SCENE3D_BOAT_DECK_HEIGHT, 0.36f, 0.27f, 0.15f,
                    0.42f, benchCol);
  return ok;
}

/* White water a boat under way pushes up: a low curl round the bow that
 * runs back down each side of the hull, thinning towards the stern, where
 * the wake the boat leaves on the water takes over. Brightest against the
 * hull and fading out away from it. The drawer shows none of it for a boat
 * lying still, and draws it in from the sides as the boat slows. */
static bool addBowWave(Scene3dMesh *out) {
  static const uint8_t kWhite[3] = { 240, 246, 251 };
  /* Down the right side from the bow: (x, z) against the hull, (x, z) out
     from it, how much white water there is against the hull, and how high
     it stands there. */
  static const float kSide[6][6] = {
    { 0.00f, -0.53f, 0.00f, -0.80f, 1.00f, 0.050f },
    { 0.15f, -0.38f, 0.38f, -0.54f, 1.00f, 0.042f },
    { 0.29f, -0.23f, 0.58f, -0.28f, 0.92f, 0.024f },
    { 0.33f, 0.04f, 0.58f, 0.06f, 0.75f, 0.014f },
    { 0.34f, 0.30f, 0.54f, 0.36f, 0.55f, 0.010f },
    { 0.26f, 0.47f, 0.42f, 0.57f, 0.35f, 0.010f }
  };
  const float broken = 0.30f;
  uint32_t first;
  int i, side;

  for (side = -1; side <= 1; side += 2) {
    if (!scene3dMeshReserve(out, 18, 60)) return false;
    first = out->vertCount;
    for (i = 0; i < 6; i++) {
      /* Three across: against the hull, part way out and the outer edge. */
      float x0 = (float)side * kSide[i][0], z0 = kSide[i][1];
      float x1 = (float)side * kSide[i][2], z1 = kSide[i][3];
      float x2 = x0 + (x1 - x0) * 0.45f, z2 = z0 + (z1 - z0) * 0.45f;
      addFoamVert(out, x0, kSide[i][5], z0, kWhite, kSide[i][4], broken,
                  SCENE3D_MATERIAL_BOW_WAVE);
      addFoamVert(out, x2, (kSide[i][5] + 0.008f) * 0.5f, z2, kWhite,
                  kSide[i][4] * 0.80f, broken, SCENE3D_MATERIAL_BOW_WAVE);
      addFoamVert(out, x1, 0.008f, z1, kWhite, 0.0f, broken,
                  SCENE3D_MATERIAL_BOW_WAVE);
    }
    for (i = 0; i < 5; i++) {
      uint32_t a = first + (uint32_t)(i * 3), b = a + 3u;
      addFoamQuad(out, a, a + 1u, b + 1u, b);
      addFoamQuad(out, a + 1u, a + 2u, b + 2u, b + 1u);
    }
  }
  return true;
}

bool scene3dModelTankOnBoat(Scene3dMesh *out, const uint8_t team[4]) {
  return scene3dModelBoat(out) && tankAt(out, team, SCENE3D_BOAT_DECK_HEIGHT) &&
         addBowWave(out);
}

bool scene3dModelBuilderPose(Scene3dMesh *out, const uint8_t team[4],
                             bool parachute, int pose) {
  uint8_t legCol[4], skinCol[4], armCol[4], canopyCol[4], cordCol[4];
  uint8_t hatCol[4], packCol[4], bootCol[4], toolCol[4];
  bool ok = true;
  int i;

  if (team == NULL) team = kGrey;
  if (pose < 0 || pose >= SCENE3D_BUILDER_POSES || parachute) {
    pose = SCENE3D_BUILDER_STAND;
  }
  /* Army greens with a red helmet, as the classic sprite is green with a
     red head. His chest is his owner's colour. */
  setRgb(legCol, 62, 96, 44);
  setRgb(bootCol, 40, 36, 34);
  setRgb(skinCol, 226, 190, 150);
  setRgb(hatCol, 208, 44, 36);
  setRgb(packCol, 112, 92, 62);
  setRgb(toolCol, 70, 70, 76);
  setRgb(armCol, 78, 118, 52);

  for (i = -1; i <= 1 && ok; i += 2) {
    float x0 = i < 0 ? -0.058f : 0.008f;
    /* Walking, one leg is a step ahead with its foot off the ground and the
       other a step behind; the arms swing the other way. North is ahead. */
    float step = 0.0f, lift = 0.0f, swing = 0.0f;
    if (pose == SCENE3D_BUILDER_WALK_A || pose == SCENE3D_BUILDER_WALK_B) {
      bool ahead = (pose == SCENE3D_BUILDER_WALK_A) == (i < 0);
      step = ahead ? -0.045f : 0.040f;
      lift = ahead ? 0.018f : 0.0f;
      swing = -step * 0.9f;
    }
    ok = addBox(out, x0, lift, -0.034f + step, x0 + 0.05f, 0.03f + lift,
                0.026f + step, bootCol) &&
         addBox(out, x0, 0.03f + lift, -0.024f + step * 0.6f, x0 + 0.05f,
                0.12f, 0.024f + step * 0.6f, legCol);
    if (pose == SCENE3D_BUILDER_WORK_A || pose == SCENE3D_BUILDER_WORK_B) {
      /* Working, both arms reach forward, up with a hammer and then down. */
      float ax = i < 0 ? -0.092f : 0.064f;
      float y = pose == SCENE3D_BUILDER_WORK_A ? 0.215f : 0.135f;
      ok = ok && addBox(out, ax, y, -0.105f, ax + 0.028f, y + 0.04f, 0.0f,
                        armCol);
    } else {
      float ax = i < 0 ? -0.092f : 0.064f;
      ok = ok && addBox(out, ax, 0.13f, -0.024f + swing, ax + 0.028f, 0.23f,
                        0.024f + swing, armCol);
    }
  }
  if (pose == SCENE3D_BUILDER_WORK_A || pose == SCENE3D_BUILDER_WORK_B) {
    float y = pose == SCENE3D_BUILDER_WORK_A ? 0.235f : 0.10f;
    ok = ok && addBox(out, -0.012f, y, -0.125f, 0.012f, y + 0.085f, -0.10f,
                      packCol);
    ok = ok && addBox(out, -0.035f, y + (pose == SCENE3D_BUILDER_WORK_A
                                             ? 0.07f : -0.02f),
                      -0.135f, 0.035f,
                      y + (pose == SCENE3D_BUILDER_WORK_A ? 0.11f : 0.02f),
                      -0.09f, toolCol);
  }
  ok = ok && addBox(out, -0.064f, 0.12f, -0.036f, 0.064f, 0.235f, 0.036f, team);
  ok = ok && addBox(out, -0.045f, 0.13f, 0.036f, 0.045f, 0.22f, 0.07f, packCol);
  ok = ok && addBox(out, -0.036f, 0.235f, -0.036f, 0.036f, 0.295f, 0.036f,
                    skinCol);
  /* A helmet, so the man can be picked out from above. */
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.285f, 0.30f, 0.068f,
                                   0.066f, 6, 0.0f, hatCol, SCENE3D_CAP_BOTH);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.30f, 0.335f, 0.05f,
                                   0.03f, 6, 0.0f, hatCol, SCENE3D_CAP_END);

  if (parachute) {
    /* Four cords, each from inside the canopy's rim, where it is 0.27 out
       on a diagonal, in to the top of the shoulder on its side, front and
       back. */
    static const float kCord[4][2] = {
      { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f }
    };
    uint8_t stripeCol[4];
    setRgb(canopyCol, 244, 242, 232);
    setRgb(stripeCol, 226, 92, 50);
    setRgb(cordCol, 84, 80, 76);
    for (i = 0; i < 4 && ok; i++) {
      float rim[3], shoulder[3];
      rim[0] = kCord[i][0] * 0.19f;
      rim[1] = 0.62f;
      rim[2] = kCord[i][1] * 0.19f;
      shoulder[0] = kCord[i][0] * 0.074f;
      shoulder[1] = 0.226f;
      shoulder[2] = kCord[i][1] * 0.018f;
      ok = addRod(out, rim, shoulder, 0.005f, cordCol);
    }
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.60f, 0.67f, 0.31f,
                                     0.29f, 8, PI_F / 8.0f, stripeCol,
                                     SCENE3D_CAP_START);
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.67f, 0.76f, 0.29f,
                                     0.19f, 8, PI_F / 8.0f, canopyCol, 0);
    ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.76f, 0.81f, 0.19f,
                                     0.06f, 8, PI_F / 8.0f, stripeCol,
                                     SCENE3D_CAP_END);
  }
  return ok;
}

bool scene3dModelBuilder(Scene3dMesh *out, const uint8_t team[4],
                         bool parachute) {
  return scene3dModelBuilderPose(out, team, parachute, SCENE3D_BUILDER_STAND);
}

/* How high one of a pillbox's eight wall pieces stands when the pillbox is
 * `hurt`, 0 whole to 1 dead. The pieces go one at a time, each down to a
 * stump, in an order that takes them from all round: how many still stand is
 * how much armour is left, and a dead pillbox is a ring of stumps. */
static float pillWallTop(int piece, float hurt) {
  static const int kTurn[8] = { 2, 6, 0, 4, 7, 3, 1, 5 };
  float stump = 0.07f + 0.035f * (float)(piece % 3);
  float gone = hurt * 8.0f - (float)kTurn[piece & 7];
  if (gone <= 0.0f) return SCENE3D_PILL_HEIGHT;
  if (gone >= 1.0f) return stump;
  return SCENE3D_PILL_HEIGHT + (stump - SCENE3D_PILL_HEIGHT) * gone;
}

bool scene3dModelPill(Scene3dMesh *out, const uint8_t colour[4], int damage) {
  static const uint8_t concrete[4] = { 162, 160, 152, 255 };
  static const uint8_t slit[4] = { 30, 30, 34, 255 };
  const float radius = 0.37f;
  uint8_t wallCol[4], skirtCol[4], capCol[4], scorchCol[4];
  float cornerX[9], cornerZ[9];
  float hurt, capTop;
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  if (damage < 0) damage = 0;
  if (damage > SCENE3D_PILL_DAMAGE_MAX) damage = SCENE3D_PILL_DAMAGE_MAX;
  hurt = (float)damage / (float)SCENE3D_PILL_DAMAGE_MAX;
  /* Damage scorches the concrete. The owner's colour is on a wide footing
     and on a cap, both of which last as long as the pillbox does, so whose
     it is can be read from straight above at any damage. */
  setRgb(scorchCol, 92, 86, 80);
  mixRgb(wallCol, concrete, scorchCol, hurt * 0.55f);
  wallCol[3] = 255;
  darken(skirtCol, colour, 0.06f);
  lighten(capCol, colour, 0.14f);

  /* Flat sides face the four compass points. Corner i + 1 is clockwise of
     corner i seen from above. */
  {
    static const float kCos[8] = { 0.92388f,  0.38268f,  -0.38268f, -0.92388f,
                                   -0.92388f, -0.38268f, 0.38268f,  0.92388f };
    static const float kSin[8] = { 0.38268f,  0.92388f,  0.92388f,  0.38268f,
                                   -0.38268f, -0.92388f, -0.92388f, -0.38268f };
    for (i = 0; i <= 8; i++) {
      cornerX[i] = kCos[i % 8] * radius;
      cornerZ[i] = kSin[i % 8] * radius;
    }
  }

  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.08f, 0.50f, 0.46f,
                                   8, PI_F / 8.0f, skirtCol, SCENE3D_CAP_END);
  for (i = 0; i < 8 && ok; i++) {
    float wedge[3][2];
    float top = pillWallTop(i, hurt);
    uint8_t col[4];
    /* Alternate pieces a shade apart so the breaks read from a distance. */
    if (i & 1) {
      darken(col, wallCol, 0.10f * hurt + 0.04f);
    } else {
      memcpy(col, wallCol, 4);
    }
    wedge[0][0] = 0.0f;
    wedge[0][1] = 0.0f;
    wedge[1][0] = cornerX[i + 1];
    wedge[1][1] = cornerZ[i + 1];
    wedge[2][0] = cornerX[i];
    wedge[2][1] = cornerZ[i];
    ok = addOutlineY(out, (const float (*)[2])wedge, 3, 0.0f, top, col);
  }
  /* A firing slit in each compass face while the wall there still stands
     above it. The faces are pieces 1, 3, 5 and 7's outer sides. */
  for (i = 0; i < 4 && ok; i++) {
    static const int kPiece[4] = { 7, 1, 3, 5 }; /* east, south, west, north */
    static const float kOut[4][2] = {
      { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f }
    };
    float top = pillWallTop(kPiece[i], hurt);
    float reach = radius * 0.92388f;
    float cx = kOut[i][0] * reach, cz = kOut[i][1] * reach;
    float hx = kOut[i][0] != 0.0f ? 0.012f : 0.10f;
    float hz = kOut[i][1] != 0.0f ? 0.012f : 0.10f;
    if (top < 0.36f) continue;
    ok = addBox(out, cx - hx, 0.25f, cz - hz, cx + hx, 0.32f, cz + hz, slit);
  }
  capTop = (SCENE3D_PILL_HEIGHT + 0.10f) * (1.0f - 0.80f * hurt);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, capTop * 0.35f, capTop,
                                   0.24f - 0.07f * hurt, 0.19f - 0.07f * hurt,
                                   8, PI_F / 8.0f, capCol, SCENE3D_CAP_BOTH);
  return ok;
}

bool scene3dModelBase(Scene3dMesh *out, const uint8_t colour[4]) {
  static const float kPost[4][2] = {
    { -0.41f, -0.41f }, { 0.41f, -0.41f }, { -0.41f, 0.41f }, { 0.41f, 0.41f }
  };
  uint8_t rimCol[4], postCol[4], padCol[4], markCol[4], poleCol[4];
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  setRgb(rimCol, 104, 104, 112);
  setRgb(postCol, 84, 84, 92);
  setRgb(poleCol, 222, 222, 214);
  darken(padCol, colour, 0.10f);
  lighten(markCol, colour, 0.62f);

  /* A kerb round the square, low enough to drive over. */
  ok = ok && addBox(out, -0.48f, 0.0f, -0.48f, 0.48f, 0.05f, -0.42f, rimCol);
  ok = ok && addBox(out, -0.48f, 0.0f, 0.42f, 0.48f, 0.05f, 0.48f, rimCol);
  ok = ok && addBox(out, -0.48f, 0.0f, -0.42f, -0.42f, 0.05f, 0.42f, rimCol);
  ok = ok && addBox(out, 0.42f, 0.0f, -0.42f, 0.48f, 0.05f, 0.42f, rimCol);
  /* A corner post with a block of the owner's colour on it. */
  for (i = 0; i < 4 && ok; i++) {
    float x = kPost[i][0], z = kPost[i][1];
    ok = addBox(out, x - 0.055f, 0.05f, z - 0.055f, x + 0.055f, 0.20f,
                z + 0.055f, postCol) &&
         addBox(out, x - 0.08f, 0.20f, z - 0.08f, x + 0.08f, 0.28f, z + 0.08f,
                colour);
  }
  /* The pad: a wide disc in the owner's colour with a pale middle, which is
     what a base looks like from straight above. */
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.025f, 0.39f, 0.37f,
                                   12, 0.0f, padCol, SCENE3D_CAP_END);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.025f, 0.04f, 0.17f,
                                   0.16f, 12, 0.0f, markCol, SCENE3D_CAP_END);
  /* A flag on the north west post. */
  ok = ok && addBox(out, SCENE3D_BASE_POLE_X - 0.01f, 0.28f,
                    SCENE3D_BASE_POLE_Z - 0.01f, SCENE3D_BASE_POLE_X + 0.01f,
                    SCENE3D_BASE_POLE_TOP, SCENE3D_BASE_POLE_Z + 0.01f, poleCol);
  /* The flag is cloth: four pieces along its length, each further from the
     pole than the last, which the drawer waves. It hangs just under the top
     of the pole. */
  for (i = 0; i < 4 && ok; i++) {
    const float piece = 0.26f / 4.0f;
    const float flagTop = SCENE3D_BASE_POLE_TOP - 0.01f;
    float x0 = -0.40f + piece * (float)i;
    uint32_t first = out->vertCount, k;
    ok = addBox(out, x0, flagTop - 0.17f, -0.414f, x0 + piece, flagTop,
                -0.406f, colour);
    for (k = first; ok && k < out->vertCount; k++) {
      float along = out->verts[k].pos[0] + 0.40f;
      out->verts[k].tag[0] = SCENE3D_MATERIAL_CLOTH;
      out->verts[k].tag[1] = along > 0.0f ? along : 0.0f;
    }
  }
  return ok;
}

/* 0 at or below 0, 1 at or above 1, and an S-curve between. */
static float smoothUnit(float t) {
  if (t <= 0.0f) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

bool scene3dModelBeam(Scene3dMesh *out, const uint8_t colour[4],
                      float strength) {
  /* Heights up the beam as fractions of SCENE3D_BEAM_HEIGHT, and how much of
     the beam's alpha its middle keeps at each: most of it low down, thinning
     faster higher up, clear at the top. */
  static const float kRise[5] = { 0.0f, 0.10f, 0.32f, 0.64f, 1.0f };
  static const float kKeep[5] = { 1.0f, 0.90f, 0.60f, 0.25f, 0.0f };
  /* The faces' directions across the y axis, in degrees from east: 60 apart
     and none along x or z. */
  static const float kTurn[3] = { 15.0f, 75.0f, 135.0f };
  uint32_t first;
  int face, row, col;

  if (out == NULL || !(strength > 0.0f)) return false;
  if (strength > 1.0f) strength = 1.0f;
  if (colour == NULL) colour = kGrey;
  if (!scene3dMeshReserve(out, 3 * 5 * 3, 3 * 4 * 2 * 6)) return false;

  for (face = 0; face < 3; face++) {
    float a = kTurn[face] * PI_F / 180.0f;
    float dx = cosf(a), dz = sinf(a);
    first = out->vertCount;
    for (row = 0; row < 5; row++) {
      float y = kRise[row] * SCENE3D_BEAM_HEIGHT;
      /* A little wider at the top, as light spreads. */
      float half = SCENE3D_BEAM_HALF_WIDTH * (1.0f + 0.4f * kRise[row]);
      float alpha = 255.0f * SCENE3D_BEAM_ALPHA * strength * kKeep[row];
      uint8_t middle = (uint8_t)(alpha > 254.0f ? 254.0f : alpha + 0.5f);
      for (col = 0; col < 3; col++) {
        Scene3dVertex *v = &out->verts[out->vertCount++];
        float across = (float)(col - 1) * half;
        v->pos[0] = dx * across;
        v->pos[1] = y;
        v->pos[2] = dz * across;
        v->normal[0] = v->normal[1] = v->normal[2] = 0.0f;
        v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
        v->tag[0] = SCENE3D_TAG_NONE;
        v->tag[1] = 0.0f;
        v->rgba[0] = colour[0];
        v->rgba[1] = colour[1];
        v->rgba[2] = colour[2];
        v->rgba[3] = col == 1 ? middle : 0;
      }
    }
    for (row = 0; row < 4; row++) {
      for (col = 0; col < 2; col++) {
        uint32_t lo = first + (uint32_t)(row * 3 + col);
        uint32_t hi = lo + 3;
        out->indices[out->indexCount++] = lo;
        out->indices[out->indexCount++] = lo + 1;
        out->indices[out->indexCount++] = hi + 1;
        out->indices[out->indexCount++] = lo;
        out->indices[out->indexCount++] = hi + 1;
        out->indices[out->indexCount++] = hi;
      }
    }
  }
  return true;
}

float scene3dBeamStrength(float distance, float slide) {
  float near, far, high;

  if (!(distance >= 0.0f)) return 0.0f;
  near = smoothUnit((distance - SCENE3D_BEAM_NEAR_GONE) /
                    (SCENE3D_BEAM_NEAR_FULL - SCENE3D_BEAM_NEAR_GONE));
  far = 1.0f - smoothUnit((distance - SCENE3D_BEAM_FULL_RANGE) /
                          (SCENE3D_BEAM_RANGE - SCENE3D_BEAM_FULL_RANGE));
  high = 1.0f - smoothUnit((slide - SCENE3D_BEAM_SLIDE_FULL) /
                           (SCENE3D_BEAM_SLIDE_GONE - SCENE3D_BEAM_SLIDE_FULL));
  return near * far * high;
}

int scene3dBeamStep(float strength) {
  if (!(strength > 0.0f)) return 0;
  if (strength >= 1.0f) return SCENE3D_BEAM_STEPS;
  return (int)(strength * (float)SCENE3D_BEAM_STEPS + 0.5f);
}

bool scene3dModelTree(Scene3dMesh *out, unsigned variant) {
  static const uint8_t kLeaf[SCENE3D_TREE_VARIANTS][4] = {
    { 66, 138, 60, 255 },
    { 44, 110, 68, 255 },
    { 92, 146, 56, 255 },
    { 56, 124, 52, 255 }
  };
  uint8_t trunkCol[4], lowCol[4], highCol[4];
  const uint8_t *leaf;
  uint32_t first = out->vertCount, k;
  bool ok;

  variant %= SCENE3D_TREE_VARIANTS;
  leaf = kLeaf[variant];
  setRgb(trunkCol, 104, 74, 46);
  darken(lowCol, leaf, 0.18f);
  lighten(highCol, leaf, 0.14f);

  /* Small enough that a tank among them still shows from behind, with the
     crown starting about where its turret roof is. A forest is thousands of
     these, so each is two or three rings of five or six faces and a square
     trunk with no ends, which the ground and the crown hide. A crown has no
     underside: the camera is never under one. */
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.40f, 0.045f, 0.03f, 4,
                             0.0f, trunkCol, 0);
  switch (variant) {
    case 0: /* a round crown */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.34f, 0.50f, 0.12f,
                                       0.25f, 5, 0.3f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.50f, 0.74f, 0.25f,
                                       0.08f, 5, 0.3f, leaf, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.74f, 0.75f, 0.08f,
                                       0.0f, 5, 0.3f, highCol, 0);
      break;
    case 1: /* a fir: two skirts */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.32f, 0.60f, 0.25f,
                                       0.07f, 5, 0.0f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.50f, 0.82f, 0.17f,
                                       0.0f, 5, 0.5f, leaf, 0);
      break;
    case 2: /* a wide low crown, flat on top */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.34f, 0.46f, 0.15f,
                                       0.28f, 6, 0.2f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.46f, 0.64f, 0.28f,
                                       0.13f, 6, 0.2f, leaf, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.64f, 0.65f, 0.13f,
                                       0.0f, 6, 0.2f, highCol, 0);
      break;
    default: /* a tall narrow crown */
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.33f, 0.48f, 0.10f,
                                       0.19f, 5, 0.9f, lowCol, 0);
      ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.48f, 0.84f, 0.19f,
                                       0.0f, 5, 0.9f, leaf, 0);
      break;
  }
  /* The wind moves a tree more the higher up it is, and its foot not at
     all. */
  for (k = first; ok && k < out->vertCount; k++) {
    float up = (out->verts[k].pos[1] - 0.08f) / 0.72f;
    if (up < 0.0f) up = 0.0f;
    if (up > 1.0f) up = 1.0f;
    out->verts[k].tag[0] = SCENE3D_MATERIAL_LEAVES;
    out->verts[k].tag[1] = up * sqrtf(up);
  }
  return ok;
}

/* How far each variant's far crown, and the trunk under it, is turned. */
static const float kTreeTurn[SCENE3D_TREE_VARIANTS] = { 0.3f, 0.0f, 0.2f,
                                                        0.9f };

/* The wind moves a far crown and its trunk as it moves the whole tree. */
static void treeFarSway(Scene3dMesh *out, uint32_t first) {
  uint32_t k;
  for (k = first; k < out->vertCount; k++) {
    float up = (out->verts[k].pos[1] - 0.08f) / 0.72f;
    if (up < 0.0f) up = 0.0f;
    if (up > 1.0f) up = 1.0f;
    out->verts[k].tag[0] = SCENE3D_MATERIAL_LEAVES_FAR;
    out->verts[k].tag[1] = up * sqrtf(up);
  }
}

bool scene3dModelTreeTrunk(Scene3dMesh *out, unsigned variant, float top) {
  uint32_t first = out->vertCount;
  uint8_t trunkCol[4];

  if (!(top > 0.0f)) return false;
  variant %= SCENE3D_TREE_VARIANTS;
  setRgb(trunkCol, 92, 66, 42);
  /* Three faces that come to a point up inside the crown, which is half
     the triangles of a trunk with a top and all that shows of one from far
     off; inside the whole tree's trunk, so it shows only once that has
     shrunk away. */
  if (!scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, top, 0.038f, 0.0f, 3,
                             kTreeTurn[variant], trunkCol, 0)) {
    return false;
  }
  treeFarSway(out, first);
  return true;
}

/* The crown that stands in for a tree: both halves, or its top half alone,
 * and under both halves a trunk where one is asked for. */
static bool treeCrown(Scene3dMesh *out, unsigned variant, bool whole,
                      bool trunk) {
  static const uint8_t kLeaf[SCENE3D_TREE_VARIANTS][4] = {
    { 62, 132, 58, 255 },
    { 42, 106, 64, 255 },
    { 86, 140, 54, 255 },
    { 52, 118, 50, 255 }
  };
  /* The widest the crown is, how high that is, and its top: each a little
     inside the whole tree's, since this is also what casts its shadow. */
  static const float kShape[SCENE3D_TREE_VARIANTS][3] = {
    { 0.23f, 0.50f, 0.73f }, { 0.22f, 0.36f, 0.79f },
    { 0.26f, 0.47f, 0.63f }, { 0.175f, 0.48f, 0.81f }
  };
  uint32_t first = out->vertCount;
  uint8_t low[4];
  bool ok = true;

  variant %= SCENE3D_TREE_VARIANTS;
  darken(low, kLeaf[variant], 0.16f);
  if (trunk) {
    ok = scene3dModelTreeTrunk(out, variant, SCENE3D_TREE_TRUNK_TOP);
  }
  /* From far off a tree is its crown: two cones of five faces, base to
     base. */
  if (whole) {
    ok = ok &&
         scene3dMeshAddFrustum(out, 0.0f, 0.0f, SCENE3D_TREE_CROWN_FOOT,
                               kShape[variant][1], 0.0f, kShape[variant][0], 5,
                               kTreeTurn[variant], low, 0);
  }
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, kShape[variant][1],
                                   kShape[variant][2], kShape[variant][0],
                                   0.0f, 5, kTreeTurn[variant], kLeaf[variant],
                                   0);
  /* It moves with the wind as the whole tree does. */
  if (ok) treeFarSway(out, first);
  return ok;
}

bool scene3dModelTreeFar(Scene3dMesh *out, unsigned variant) {
  return treeCrown(out, variant, true, false);
}

bool scene3dModelTreeFarTrunk(Scene3dMesh *out, unsigned variant) {
  return treeCrown(out, variant, true, true);
}

bool scene3dModelTreeTop(Scene3dMesh *out, unsigned variant) {
  return treeCrown(out, variant, false, false);
}

bool scene3dModelMine(Scene3dMesh *out) {
  static const float kProng[4][2] = {
    { 0.10f, 0.0f }, { -0.10f, 0.0f }, { 0.0f, 0.10f }, { 0.0f, -0.10f }
  };
  uint8_t bodyCol[4], rimCol[4], buttonCol[4], prongCol[4], crossCol[4];
  uint8_t edgeCol[4];
  uint32_t first = out->vertCount;
  bool ok = true;
  int i;

  setRgb(bodyCol, 54, 54, 58);
  setRgb(rimCol, 96, 96, 100);
  setRgb(buttonCol, 222, 48, 36);
  setRgb(prongCol, 190, 190, 184);
  setRgb(crossCol, 255, 226, 40);
  setRgb(edgeCol, 34, 28, 8);
  /* Under it, the classic view's sign for a mine: a yellow cross nearly a
     square across, flat on the ground, dark edged so that it shows on any
     ground, and unlit so that neither shade nor a low sun dulls it. From
     straight above and far off, where the mine itself is a few pixels, the
     cross is what is seen. */
  for (i = 0; i < 4 && ok; i++) {
    /* Two bars crossing, each a dark bar with a bright one lying on it. */
    bool edge = i < 2;
    float dx = (i & 1) ? 0.70711f : -0.70711f, dz = 0.70711f;
    float reach = edge ? 0.45f : 0.42f, half = edge ? 0.085f : 0.052f;
    float y = edge ? 0.010f : 0.016f;
    float ax = dx * reach, az = dz * reach, nx = dz * half, nz = -dx * half;
    float p[4][3], up;
    p[0][0] = -ax - nx; p[0][1] = y; p[0][2] = -az - nz;
    p[1][0] = -ax + nx; p[1][1] = y; p[1][2] = -az + nz;
    p[2][0] = ax + nx;  p[2][1] = y; p[2][2] = az + nz;
    p[3][0] = ax - nx;  p[3][1] = y; p[3][2] = az - nz;
    /* Wound to face up whichever way the bar runs. */
    up = (p[1][2] - p[0][2]) * (p[2][0] - p[0][0]) -
         (p[1][0] - p[0][0]) * (p[2][2] - p[0][2]);
    ok = up > 0.0f ? scene3dMeshAddQuad(out, p[0], p[1], p[2], p[3], NULL,
                                        edge ? edgeCol : crossCol)
                   : scene3dMeshAddQuad(out, p[3], p[2], p[1], p[0], NULL,
                                        edge ? edgeCol : crossCol);
  }
  if (ok) scene3dMeshSetMaterial(out, first, SCENE3D_MATERIAL_UNLIT);
  ok = ok &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.03f, 0.17f, 0.16f, 8,
                             0.0f, rimCol, SCENE3D_CAP_END) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.03f, 0.065f, 0.13f, 0.10f, 8,
                             0.0f, bodyCol, SCENE3D_CAP_END) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.065f, 0.095f, 0.05f, 0.035f,
                             6, 0.0f, buttonCol, SCENE3D_CAP_END);
  for (i = 0; i < 4 && ok; i++) {
    ok = addBox(out, kProng[i][0] - 0.012f, 0.045f, kProng[i][1] - 0.012f,
                kProng[i][0] + 0.012f, 0.085f, kProng[i][1] + 0.012f,
                prongCol);
  }
  return ok;
}

/* A four-sided spike from a square of half-width `half` round `from` to a
 * point at `tip`. The square lies across the x axis when the spike runs
 * along z, and otherwise across whichever way is level. */
static bool addSpike(Scene3dMesh *out, const float from[3], const float tip[3],
                     float half, const uint8_t rgba[4]) {
  float dir[3], side[3], up[3], ring[4][3], len;
  bool ok = true;
  int i, k;

  for (k = 0; k < 3; k++) dir[k] = tip[k] - from[k];
  len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
  if (len < 1e-6f) return true;
  for (k = 0; k < 3; k++) dir[k] /= len;
  /* A direction square to the spike: level unless the spike is upright. */
  if (fabsf(dir[1]) > 0.9f) {
    side[0] = 1.0f;
    side[1] = 0.0f;
    side[2] = 0.0f;
  } else {
    float flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
    side[0] = dir[2] / flat;
    side[1] = 0.0f;
    side[2] = -dir[0] / flat;
  }
  up[0] = dir[1] * side[2] - dir[2] * side[1];
  up[1] = dir[2] * side[0] - dir[0] * side[2];
  up[2] = dir[0] * side[1] - dir[1] * side[0];
  for (i = 0; i < 4; i++) {
    float s = (i == 0 || i == 3) ? -half : half;
    float u = i < 2 ? half : -half;
    for (k = 0; k < 3; k++) ring[i][k] = from[k] + side[k] * s + up[k] * u;
  }
  for (i = 0; i < 4 && ok; i++) {
    ok = addTriAwayFrom(out, tip, ring[i], ring[(i + 1) % 4], from, rgba);
  }
  /* The blunt end, facing back along the spike. */
  ok = ok && addTriAwayFrom(out, ring[0], ring[1], ring[2], tip, rgba) &&
       addTriAwayFrom(out, ring[0], ring[2], ring[3], tip, rgba);
  return ok;
}

/* Gives every vertex from firstVert on the same alpha. */
static void setAlpha(Scene3dMesh *m, uint32_t firstVert, int alpha) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) m->verts[i].rgba[3] = (uint8_t)alpha;
}

/* Makes every vertex from firstVert on glow: drawn brighter than its own
 * colour whatever the light and the shadows, which the drawer turns into a
 * glow round it. */
static void setGlow(Scene3dMesh *m, uint32_t firstVert) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) {
    m->verts[i].tag[0] = SCENE3D_MATERIAL_GLOW;
    m->verts[i].tag[1] = 0.0f;
  }
}

/* Makes every vertex from firstVert on unlit: drawn in its own colour
 * whatever the light and the shadows. */
static void setUnlit(Scene3dMesh *m, uint32_t firstVert) {
  scene3dMeshSetMaterial(m, firstVert, SCENE3D_MATERIAL_UNLIT);
}

bool scene3dModelShell(Scene3dMesh *out) {
  static const float kNose[3] = { 0.0f, 0.0f, -0.17f };
  static const float kShoulder[3] = { 0.0f, 0.0f, -0.07f };
  static const float kTail[3] = { 0.0f, 0.0f, 0.07f };
  static const float kTrailEnd[3] = { 0.0f, 0.0f, 1.05f };
  static const float kGlowEnd[3] = { 0.0f, 0.0f, 0.30f };
  uint8_t caseCol[4], tipCol[4], trailCol[4], glowCol[4];
  float lo[3] = { -0.035f, -0.035f, -0.07f };
  float hi[3] = { 0.035f, 0.035f, 0.07f };
  uint32_t first, i;

  setRgb(caseCol, 232, 198, 84);
  setRgb(tipCol, 80, 78, 80);
  setRgb(trailCol, 236, 232, 222);
  setRgb(glowCol, 255, 226, 150);
  /* The case and a dark nose; behind them a short bright glow and a long
     trail of smoke that thins out to nothing. */
  if (!scene3dMeshAddBox(out, lo, hi, caseCol, SCENE3D_FACE_ALL) ||
      !addSpike(out, kShoulder, kNose, 0.035f, tipCol)) {
    return false;
  }
  first = out->vertCount;
  if (!addSpike(out, kTail, kGlowEnd, 0.030f, glowCol)) return false;
  setGlow(out, first);
  first = out->vertCount;
  if (!addSpike(out, kTail, kTrailEnd, 0.045f, trailCol)) return false;
  setUnlit(out, first);
  for (i = first; i < out->vertCount; i++) {
    float along = (out->verts[i].pos[2] - kTail[2]) / (kTrailEnd[2] - kTail[2]);
    out->verts[i].rgba[3] = (uint8_t)(150.0f * (1.0f - along));
  }
  return true;
}

bool scene3dModelExplosion(Scene3dMesh *out, int stage) {
  static const uint8_t kFlash[4] = { 255, 250, 214, 255 };
  static const uint8_t kFire[4] = { 255, 164, 48, 255 };
  static const uint8_t kEmber[4] = { 206, 76, 30, 255 };
  static const uint8_t kSmoke[4] = { 150, 144, 138, 255 };
  static const uint8_t kSoot[4] = { 74, 70, 70, 255 };
  static const uint8_t kDebris[4] = { 58, 50, 44, 255 };
  static const uint8_t kRing[4] = { 255, 236, 190, 255 };
  /* Where the spikes point and where the smoke goes: spread round the
     compass and tipped up, the same every time. */
  static const float kRay[7][3] = {
    { 0.93f, 0.36f, 0.10f },   { -0.80f, 0.42f, 0.42f }, { 0.20f, 0.30f, 0.93f },
    { -0.30f, 0.34f, -0.89f }, { 0.62f, 0.60f, -0.50f }, { -0.55f, 0.70f, -0.45f },
    { 0.05f, 1.00f, 0.08f }
  };
  static const float kOrigin[3] = { 0.0f, 0.0f, 0.0f };
  /* The ground is this far under the burst's centre: where the entity
     builder puts an explosion. */
  const float ground = -0.24f;
  uint8_t fireCol[4], coreCol[4], smokeCol[4];
  float t, fire, reach, puff;
  uint32_t first;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);

  /* The fire swells until just before the middle stage and then dies; its
     spikes are longest early; the smoke starts late and keeps growing. */
  fire = t < 0.43f ? 0.13f + 0.36f * t : 0.28f * (1.0f - t) / 0.57f;
  reach = t < 0.3f ? 0.28f + 1.0f * t : 0.58f * (1.0f - t) / 0.7f;
  puff = t < 0.28f ? 0.0f : 0.12f + 0.14f * (t - 0.28f) / 0.72f;
  if (t < 0.3f) {
    mixRgb(fireCol, kFlash, kFire, t / 0.3f);
  } else {
    mixRgb(fireCol, kFire, kEmber, (t - 0.3f) / 0.7f);
  }
  lighten(coreCol, fireCol, 0.45f);
  mixRgb(smokeCol, kSmoke, kSoot, t);

  /* The fire and its spikes glow. */
  first = out->vertCount;
  if (fire > 0.02f) {
    ok = addGem(out, 0.0f, 0.0f, 0.0f, fire, fire * 0.9f, 6, 0.0f, fireCol) &&
         addGem(out, 0.0f, 0.02f, 0.0f, fire * 0.62f, fire * 1.2f, 5, 0.6f,
                coreCol);
  }
  for (i = 0; i < 7 && ok && reach > 0.06f; i++) {
    float tip[3];
    /* Alternate spikes are shorter, which keeps the outline ragged. */
    float len = reach * ((i & 1) ? 0.72f : 1.0f);
    tip[0] = kRay[i][0] * len;
    tip[1] = kRay[i][1] * len;
    tip[2] = kRay[i][2] * len;
    ok = addSpike(out, kOrigin, tip, 0.03f + fire * 0.22f,
                  (i & 1) ? fireCol : coreCol);
  }
  if (ok) setGlow(out, first);

  /* A ring of light that runs out along the ground and fades. */
  if (ok && t < 0.75f) {
    float r = 0.18f + 0.95f * t;
    first = out->vertCount;
    ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, ground + 0.02f, ground + 0.035f,
                               r, r * 0.72f, 12, 0.0f, kRing, 0);
    if (ok) {
      setUnlit(out, first);
      setAlpha(out, first, (int)(150.0f * (1.0f - t / 0.75f)));
    }
  }

  /* Bits thrown out and up, which fall back as the fire dies. */
  for (i = 0; i < 6 && ok && t > 0.05f && t < 0.9f; i++) {
    float away = 0.16f + 0.62f * t;
    float x = kRay[i][0] * away, z = kRay[i][2] * away;
    float y = (0.5f + kRay[i][1]) * 1.5f * t * (1.0f - t) - 0.06f;
    float half = 0.022f + 0.008f * (float)(i % 3);
    uint8_t col[4];
    darken(col, kDebris, 0.12f * (float)(i % 2));
    ok = addBox(out, x - half, y - half, z - half, x + half, y + half,
                z + half, col);
  }

  /* Smoke: close enough together to overlap into one cloud that lifts and
     thins as it spreads. */
  first = out->vertCount;
  for (i = 0; i < 5 && ok && puff > 0.0f; i++) {
    float out2 = 0.07f + 0.16f * t;
    uint8_t col[4];
    darken(col, smokeCol, 0.07f * (float)(i % 3));
    ok = addGem(out, kRay[i][0] * out2, 0.04f + 0.24f * t + kRay[i][1] * out2,
                kRay[i][2] * out2, puff * (1.0f + 0.15f * (float)(i % 2)),
                puff * 0.8f, 6, 0.4f * (float)i, col);
  }
  if (ok) setAlpha(out, first, (int)(215.0f - 120.0f * t));
  return ok;
}

/* A flat disc in x and y, whole at its middle and clear at its rim. */
static bool addSoftDisc(Scene3dMesh *out, float cx, float cy, float cz,
                        float r, int sides, float turn, const uint8_t rgb[4],
                        int alpha) {
  uint32_t base;
  int i;
  if (!scene3dMeshReserve(out, (uint32_t)sides + 1u, (uint32_t)sides * 3u)) {
    return false;
  }
  base = out->vertCount;
  for (i = 0; i <= sides; i++) {
    Scene3dVertex *v = &out->verts[out->vertCount++];
    float a = turn + (float)i * (2.0f * PI_F / (float)sides);
    bool middle = i == sides;
    v->pos[0] = cx + (middle ? 0.0f : cosf(a) * r);
    v->pos[1] = cy + (middle ? 0.0f : sinf(a) * r);
    v->pos[2] = cz;
    v->normal[0] = 0.0f;
    v->normal[1] = 0.0f;
    v->normal[2] = 1.0f;
    /* Turned to face the eye by the drawer. */
    v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
    v->tag[0] = SCENE3D_MATERIAL_FACING;
    v->tag[1] = 0.0f;
    v->rgba[0] = rgb[0];
    v->rgba[1] = rgb[1];
    v->rgba[2] = rgb[2];
    v->rgba[3] = (uint8_t)(middle ? alpha : 0);
  }
  for (i = 0; i < sides; i++) {
    out->indices[out->indexCount++] = base + (uint32_t)sides;
    out->indices[out->indexCount++] = base + (uint32_t)i;
    out->indices[out->indexCount++] = base + (uint32_t)((i + 1) % sides);
  }
  return true;
}

bool scene3dModelPuff(Scene3dMesh *out, const uint8_t colour[4], int stage) {
  uint8_t col[4], low[4];
  float t, r;
  int alpha;

  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_PUFF_STAGES) stage = SCENE3D_PUFF_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_PUFF_STAGES - 1);
  r = 0.10f + 0.20f * t;
  memcpy(col, colour, 4);
  darken(low, colour, 0.14f);
  /* It thins as it grows, to very little at its last stage. */
  alpha = (int)(215.0f * (1.0f - t) * (1.0f - t * 0.3f)) + 18;
  /* Two soft discs that face the eye, one a little up and to one side of
     the other and in front of it: smoke with no edge to it. A solid lump
     with flat sides, which this was, showed as a dark box close to. */
  return addSoftDisc(out, 0.0f, 0.0f, 0.0f, r, 9, 0.3f, low, alpha) &&
         addSoftDisc(out, r * 0.42f, r * 0.38f, 0.01f, r * 0.74f, 8, 1.1f, col,
                     alpha);
}

bool scene3dModelMuzzleFlash(Scene3dMesh *out, int stage) {
  static const uint8_t kHot[4] = { 255, 252, 224, 255 };
  static const uint8_t kWarm[4] = { 255, 190, 70, 255 };
  /* Forward, and four ways out to the sides. */
  static const float kRay[5][3] = {
    { 0.0f, 0.0f, -1.0f },   { 0.55f, 0.20f, -0.55f }, { -0.55f, 0.20f, -0.55f },
    { 0.0f, 0.60f, -0.45f }, { 0.0f, -0.45f, -0.50f }
  };
  static const float kOrigin[3] = { 0.0f, 0.0f, 0.0f };
  uint32_t first = out->vertCount;
  float size;
  bool ok;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) {
    stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
  }
  size = 0.46f - 0.14f * (float)stage;
  ok = addGem(out, 0.0f, 0.0f, -size * 0.18f, size * 0.20f, size * 0.20f, 5,
              0.0f, kHot);
  for (i = 0; i < 5 && ok; i++) {
    float len = size * (i == 0 ? 1.0f : 0.55f);
    float tip[3];
    tip[0] = kRay[i][0] * len;
    tip[1] = kRay[i][1] * len;
    tip[2] = kRay[i][2] * len;
    ok = addSpike(out, kOrigin, tip, size * 0.12f, i == 0 ? kHot : kWarm);
  }
  if (ok) {
    setGlow(out, first);
    setAlpha(out, first, 235 - 55 * stage);
  }
  return ok;
}

bool scene3dModelSplash(Scene3dMesh *out, int stage) {
  static const uint8_t kSpray[4] = { 238, 246, 252, 255 };
  static const uint8_t kFoam[3] = { 232, 242, 250 };
  static const float kDrop[6][2] = {
    { 0.95f, 0.20f }, { -0.70f, 0.60f }, { 0.25f, 0.95f },
    { -0.40f, -0.90f }, { 0.70f, -0.65f }, { -0.95f, -0.15f }
  };
  uint32_t first = out->vertCount;
  float t, tall, wide, ring;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);

  /* A column of spray that jumps up and falls back, drops thrown out round
     it, and white water spreading round its foot. y = 0 is the surface. */
  tall = 0.75f * sinf(PI_F * (0.12f + 0.88f * t));
  wide = 0.10f + 0.14f * t;
  if (tall > 0.05f) {
    ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, tall * 0.6f, wide,
                               wide * 0.75f, 7, 0.0f, kSpray, 0) &&
         scene3dMeshAddFrustum(out, 0.0f, 0.0f, tall * 0.6f, tall, wide * 0.75f,
                               0.0f, 7, 0.0f, kSpray, 0);
  }
  for (i = 0; i < 6 && ok && t < 0.9f; i++) {
    float away = 0.10f + 0.50f * t;
    float y = 0.05f + 2.0f * t * (1.0f - t) * (0.5f + 0.1f * (float)(i % 3));
    ok = addGem(out, kDrop[i][0] * away, y, kDrop[i][1] * away, 0.03f, 0.04f, 4,
                0.0f, kSpray);
  }
  if (ok) setAlpha(out, first, (int)(225.0f - 110.0f * t));
  /* White water churned up round the column, spreading and thinning. */
  if (ok) {
    float rad[3], amount[3], broken[3];
    uint8_t colours[3][3];
    ring = 0.14f + 0.42f * t;
    rad[0] = 0.0f;
    rad[1] = ring * 0.62f;
    rad[2] = ring;
    amount[0] = 0.90f * (1.0f - t * t);
    amount[1] = 0.80f * (1.0f - t * t);
    amount[2] = 0.0f;
    broken[0] = 0.30f + 0.5f * t;
    broken[1] = broken[2] = 0.45f + 0.5f * t;
    for (i = 0; i < 3; i++) memcpy(colours[i], kFoam, 3);
    ok = addFoamRings(out, 3, rad, amount, broken,
                      (const uint8_t (*)[3])colours, 12, 0.006f, 0.08f);
  }
  return ok;
}

bool scene3dModelFlame(Scene3dMesh *out, int stage) {
  static const uint8_t kCore[4] = { 255, 236, 150, 255 };
  static const uint8_t kFire[4] = { 255, 150, 40, 255 };
  static const uint8_t kTip[4] = { 232, 84, 26, 255 };
  /* How tall each stage stands and which way its tip leans: a flicker. */
  static const float kTall[SCENE3D_FLAME_STAGES] = { 0.30f, 0.38f, 0.26f,
                                                     0.34f };
  static const float kLean[SCENE3D_FLAME_STAGES][2] = {
    { 0.03f, 0.00f }, { -0.02f, 0.03f }, { 0.00f, -0.03f }, { -0.03f, -0.01f }
  };
  uint32_t first = out->vertCount;
  float tall;
  bool ok;

  if (stage < 0) stage = 0;
  stage %= SCENE3D_FLAME_STAGES;
  tall = kTall[stage];
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, tall * 0.35f, 0.07f, 0.11f,
                             5, 0.4f * (float)stage, kFire, 0) &&
       scene3dMeshAddFrustum(out, kLean[stage][0], kLean[stage][1],
                             tall * 0.35f, tall, 0.11f, 0.0f, 5,
                             0.4f * (float)stage, kTip, 0) &&
       addGem(out, 0.0f, tall * 0.30f, 0.0f, 0.06f, tall * 0.28f, 4,
              0.7f * (float)stage, kCore);
  if (ok) {
    setGlow(out, first);
    setAlpha(out, first, 225);
  }
  return ok;
}

bool scene3dModelDebris(Scene3dMesh *out, const uint8_t colour[4], int stage) {
  /* Which way each piece is thrown and how hard, the same every time. */
  static const float kThrow[8][3] = {
    { 0.85f, 1.00f, 0.20f },  { -0.70f, 1.30f, 0.45f }, { 0.25f, 0.80f, 0.90f },
    { -0.35f, 1.10f, -0.85f }, { 0.60f, 1.45f, -0.55f }, { -0.90f, 0.70f, -0.10f },
    { 0.10f, 1.60f, 0.15f },  { -0.20f, 0.90f, 0.60f }
  };
  uint8_t dark[4];
  float t;
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_DEBRIS_STAGES) stage = SCENE3D_DEBRIS_STAGES - 1;
  t = ((float)stage + 0.5f) / (float)SCENE3D_DEBRIS_STAGES;
  darken(dark, colour, 0.22f);
  for (i = 0; i < 8 && ok; i++) {
    float away = 0.75f * t;
    float x = kThrow[i][0] * away, z = kThrow[i][2] * away;
    /* Up and back down again by the last stage. */
    float y = 0.04f + kThrow[i][1] * 1.9f * t * (1.0f - t);
    float half = 0.028f + 0.010f * (float)(i % 3);
    ok = addBox(out, x - half, y - half * 0.7f, z - half * 0.8f, x + half,
                y + half * 0.7f, z + half * 0.8f, (i & 1) ? dark : colour);
  }
  return ok;
}

bool scene3dModelRipple(Scene3dMesh *out, int param) {
  static const uint8_t kWhite[3] = { 236, 244, 250 };
  static const uint8_t kTrough[3] = { 44, 74, 98 };
  /* Out from the middle: calm water, a fainter ring behind the first, a
     darker trough, the bright leading crest and its soft outer edge. */
  static const float kRad[5] = { 0.30f, 0.50f, 0.66f, 0.86f, 1.04f };
  const uint8_t *rgb[5];
  uint8_t colours[5][3];
  float amount[5], broken[5], t, fade;
  bool gentle = param >= SCENE3D_RIPPLE_GENTLE;
  int stage = param % SCENE3D_RIPPLE_STAGES, k;

  if (param < 0) stage = 0;
  /* How far through its life, and how strongly it shows then: it comes up
     over the first stages and dies away to nothing by the last. */
  t = ((float)stage + 0.5f) / (float)SCENE3D_RIPPLE_STAGES;
  fade = powf(1.0f - t, 1.5f) * fminf(1.0f, t * 6.0f) * (gentle ? 0.75f : 1.0f);
  rgb[0] = rgb[1] = rgb[3] = rgb[4] = kWhite;
  rgb[2] = kTrough;
  amount[0] = 0.0f;
  amount[1] = (gentle ? 0.30f : 0.42f) * fade;
  amount[2] = 0.18f * fade;
  amount[3] = 0.95f * fade;
  amount[4] = 0.0f;
  broken[0] = broken[1] = 0.25f;
  broken[2] = 0.0f;
  broken[3] = broken[4] = 0.20f + 0.30f * t;
  for (k = 0; k < 5; k++) memcpy(colours[k], rgb[k], 3);
  return addFoamRings(out, 5, kRad, amount, broken,
                      (const uint8_t (*)[3])colours, 20, 0.0f, 0.06f);
}

bool scene3dModelWreck(Scene3dMesh *out) {
  static const uint8_t kChar[4] = { 34, 31, 30, 255 };
  static const uint8_t kAsh[4] = { 62, 58, 54, 255 };
  static const float hull[7][2] = {
    { -0.38f, 0.11f }, { -0.32f, 0.04f }, { 0.36f, 0.04f }, { 0.38f, 0.10f },
    { 0.38f, 0.20f },  { -0.14f, 0.22f }, { -0.38f, 0.15f }
  };
  Scene3dMesh top;
  float m[16], lean[16];
  bool ok;

  /* A burnt hull sunk on what is left of its tracks, the turret thrown off
     its ring and lying askew with the barrel down. Nothing of the owner's
     colour is left, so it cannot be taken for a tank. */
  ok = addProfileX(out, hull, 7, -0.19f, 0.19f, kChar) &&
       addBox(out, -0.31f, 0.0f, -0.36f, -0.18f, 0.10f, 0.30f, kAsh) &&
       addBox(out, 0.18f, 0.0f, -0.30f, 0.31f, 0.08f, 0.38f, kAsh) &&
       scene3dMeshAddFrustum(out, 0.0f, 0.04f, 0.20f, 0.225f, 0.13f, 0.12f, 6,
                             0.0f, kAsh, SCENE3D_CAP_END);
  scene3dMeshInit(&top);
  ok = ok && addBox(&top, -0.14f, 0.0f, -0.17f, 0.14f, 0.10f, 0.17f, kChar) &&
       addBox(&top, -0.02f, 0.03f, -0.46f, 0.02f, 0.07f, -0.17f, kAsh);
  scene3dMatModel(m, 0.17f, 0.17f, -0.05f, 0.9f, 1.0f);
  scene3dModelLeanMatrix(lean, -0.30f, 0.35f);
  scene3dMatMul(m, m, lean);
  ok = ok && scene3dMeshAppend(out, &top, m, NULL);
  scene3dMeshFree(&top);
  return ok;
}

bool scene3dModelScaffold(Scene3dMesh *out, int param) {
  static const uint8_t kBoard[4] = { 204, 170, 118, 255 };
  static const uint8_t kPost[4] = { 124, 94, 62, 255 };
  float half = (param & SCENE3D_SCAFFOLD_SMALL) ? SCENE3D_SCAFFOLD_SMALL_HALF
                                                : SCENE3D_SCAFFOLD_HALF;
  const float post = 0.035f, board = 0.02f;
  uint8_t col[4];
  bool ok = true;
  int i;

  if (param & SCENE3D_SCAFFOLD_TOP) {
    /* Boards laid across the top, every other one a shade darker, and a post
       standing up at each corner. */
    const float deck = SCENE3D_SCAFFOLD_DECK;
    const int boards = 5;
    float wide = 2.0f * half / (float)boards;
    for (i = 0; i < boards && ok; i++) {
      float x0 = -half + wide * (float)i;
      if (i & 1) {
        darken(col, kBoard, 0.12f);
      } else {
        memcpy(col, kBoard, 4);
      }
      ok = addBox(out, x0, 0.0f, -half, x0 + wide, deck, half, col);
    }
    for (i = 0; i < 4 && ok; i++) {
      float x = (i & 1) ? half - post : -half;
      float z = (i & 2) ? half - post : -half;
      ok = addBox(out, x, 0.0f, z, x + post, 0.16f, z + post, kPost);
    }
    return ok;
  }
  /* A course: a board along each side and a post at each corner. */
  if (param & SCENE3D_SCAFFOLD_SHADE) {
    darken(col, kBoard, 0.14f);
  } else {
    memcpy(col, kBoard, 4);
  }
  {
    const float c = SCENE3D_SCAFFOLD_COURSE;
    float in = half - board;
    ok = addBox(out, -in, 0.0f, -half, in, c, -in, col) &&
         addBox(out, -in, 0.0f, in, in, c, half, col) &&
         addBox(out, -half, 0.0f, -in, -in, c, in, col) &&
         addBox(out, in, 0.0f, -in, half, c, in, col);
    for (i = 0; i < 4 && ok; i++) {
      float x = (i & 1) ? half - post : -half;
      float z = (i & 2) ? half - post : -half;
      ok = addBox(out, x - 0.004f, 0.0f, z - 0.004f, x + post + 0.004f, c,
                  z + post + 0.004f, kPost);
    }
  }
  return ok;
}

bool scene3dModelSparks(Scene3dMesh *out, int stage) {
  static const uint8_t kHot[4] = { 255, 246, 200, 255 };
  static const uint8_t kWarm[4] = { 255, 176, 60, 255 };
  /* Out and up, each its own way, the same every time. */
  static const float kFly[6][3] = {
    { 0.90f, 0.70f, 0.20f },   { -0.75f, 0.85f, 0.35f }, { 0.20f, 1.00f, -0.80f },
    { -0.35f, 0.60f, -0.90f }, { 0.65f, 0.95f, -0.45f }, { -0.15f, 0.75f, 0.95f }
  };
  uint32_t first = out->vertCount;
  float t;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_SPARK_STAGES) stage = SCENE3D_SPARK_STAGES - 1;
  t = ((float)stage + 1.0f) / (float)SCENE3D_SPARK_STAGES;
  for (i = 0; i < 6 && ok; i++) {
    /* Each a short streak along the way it flies, further out each stage. */
    float from[3], tip[3];
    float away = 0.04f + 0.16f * t;
    int k;
    for (k = 0; k < 3; k++) {
      from[k] = kFly[i][k] * away;
      tip[k] = kFly[i][k] * (away + 0.06f);
    }
    ok = addSpike(out, from, tip, 0.008f, (i & 1) ? kWarm : kHot);
  }
  if (ok) {
    setGlow(out, first);
    setAlpha(out, first, 240 - 70 * stage);
  }
  return ok;
}

/* ---- the fuller effects of ultra quality ---- */

/* Two small whole numbers mixed into bits that look unrelated, so the pieces
 * of an effect are laid out unevenly but the same way every time. */
static uint32_t mixBits(uint32_t a, uint32_t b) {
  uint32_t h = a * 0x9E3779B1u ^ (b * 0x85EBCA77u + 0x7F4A7C15u);
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 12;
  h *= 0x297A2D39u;
  h ^= h >> 15;
  return h;
}

/* Eight of those bits as 0..1. */
static float bitsUnit(uint32_t h, int shift) {
  return (float)((h >> shift) & 0xFFu) / 255.0f;
}

static float clampUnit(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

/* The colour of fire `heat` hot, 0 (dull red) to 1 (white). */
static void heatColour(uint8_t out[4], float heat) {
  static const uint8_t kRamp[6][4] = {
    { 96, 24, 8, 255 },     { 176, 50, 14, 255 },  { 238, 100, 26, 255 },
    { 255, 154, 46, 255 },  { 255, 210, 110, 255 }, { 255, 248, 228, 255 }
  };
  float f = clampUnit(heat) * 5.0f;
  int k = (int)f;
  if (k >= 5) {
    memcpy(out, kRamp[5], 4);
    return;
  }
  mixRgb(out, kRamp[k], kRamp[k + 1], f - (float)k);
}

/* A soft lobe (Soft lobes in scene3d_models.h) of radius r round (x, y, z)
 * in the picture plane, lifted `rise` straight up, glowing or lit as smoke:
 * a hexagon just round the circle the fragment shader shades, four
 * triangles. turn and the place keep its billows its own. Nothing is added
 * for one too faint or too small to show. */
static bool addRisingLobe(Scene3dMesh *out, float x, float y, float rise,
                          float z, float r, float turn, const uint8_t rgb[4],
                          float alpha, bool glow) {
  /* The hexagon's corners, in radii: its sides touch the circle. */
  const float corner = 1.0f / cosf(PI_F / 6.0f);
  float seed;
  uint32_t base;
  int a = (int)(alpha + 0.5f), i;
  if (a <= 2 || r <= 0.003f) return true;
  if (a > 254) a = 254;
  if (!scene3dMeshReserve(out, 6u, 12u)) return false;
  seed = turn * 0.618f + x * 3.7f + y * 5.3f + rise * 2.9f + z * 1.9f;
  seed -= floorf(seed);
  base = out->vertCount;
  for (i = 0; i < 6; i++) {
    Scene3dVertex *v = &out->verts[out->vertCount++];
    float ang = (float)i * (PI_F / 3.0f);
    v->pos[0] = x;
    v->pos[1] = y;
    v->pos[2] = z;
    v->normal[0] = cosf(ang) * corner;
    v->normal[1] = sinf(ang) * corner;
    v->normal[2] = r;
    v->uv[0] = SCENE3D_UV_NONE;
    v->uv[1] = rise;
    v->tag[0] = SCENE3D_MATERIAL_SOFT;
    v->tag[1] = seed + (glow ? SCENE3D_SOFT_GLOW : 0.0f);
    v->rgba[0] = rgb[0];
    v->rgba[1] = rgb[1];
    v->rgba[2] = rgb[2];
    v->rgba[3] = (uint8_t)a;
  }
  for (i = 1; i < 5; i++) {
    out->indices[out->indexCount++] = base;
    out->indices[out->indexCount++] = base + (uint32_t)i;
    out->indices[out->indexCount++] = base + (uint32_t)i + 1u;
  }
  return true;
}

/* A soft lobe with nothing lifted: its place is in the picture plane alone.
 * sides is what the flat discs these once were had, and is not needed. */
static bool addLobe(Scene3dMesh *out, float x, float y, float z, float r,
                    int sides, float turn, const uint8_t rgb[4], float alpha,
                    bool glow) {
  (void)sides;
  return addRisingLobe(out, x, y, 0.0f, z, r, turn, rgb, alpha, glow);
}

/* Gives every vertex from firstVert on an alpha that runs from a0 where its
 * coordinate on `axis` is `from` to a1 where it is `to`, held at the ends. */
static void fadeAxis(Scene3dMesh *m, uint32_t firstVert, int axis, float from,
                     float to, float a0, float a1) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) {
    float part = clampUnit((m->verts[i].pos[axis] - from) / (to - from));
    float a = a0 + (a1 - a0) * part;
    m->verts[i].rgba[3] = (uint8_t)(a < 0.0f ? 0.0f : a > 254.0f ? 254.0f : a);
  }
}

/* An upright cone of `sides` faces, see-through and glowing, standing on
 * (x, z) from y0 with radius r up to a point at (x + leanX, y1, z + leanZ),
 * its alpha a0 at its foot and a1 at its point. */
static bool addTongue(Scene3dMesh *out, float x, float z, float y0, float y1,
                      float r, float leanX, float leanZ, int sides, float turn,
                      const uint8_t rgb[4], float a0, float a1) {
  uint32_t first = out->vertCount, i;
  if (!scene3dMeshAddFrustum(out, x, z, y0, y1, r, 0.0f, sides, turn, rgb,
                             0)) {
    return false;
  }
  for (i = first; i < out->vertCount; i++) {
    float up = clampUnit((out->verts[i].pos[1] - y0) / (y1 - y0));
    out->verts[i].pos[0] += leanX * up * up;
    out->verts[i].pos[2] += leanZ * up * up;
  }
  fadeAxis(out, first, 1, y0, y1, a0, a1);
  setGlow(out, first);
  return true;
}

/* A flat ring lying level at height y, from radius `in` out to `outer`,
 * brightest (alpha) at `peak` and clear at both edges. */
static bool addGroundRing(Scene3dMesh *out, float y, float in, float peak,
                          float outer, int segs, const uint8_t rgb[4],
                          float alpha, bool glow) {
  static const float kBelow[3] = { 0.0f, -1.0f, 0.0f };
  const float rad[3] = { in, peak, outer };
  uint32_t first = out->vertCount, i;
  bool ok = true;
  int k, b;
  for (k = 0; k < segs && ok; k++) {
    float a0 = (float)k * (2.0f * PI_F / (float)segs);
    float a1 = (float)(k + 1) * (2.0f * PI_F / (float)segs);
    for (b = 0; b < 2 && ok; b++) {
      float p[4][3];
      p[0][0] = cosf(a0) * rad[b];
      p[0][2] = sinf(a0) * rad[b];
      p[1][0] = cosf(a1) * rad[b];
      p[1][2] = sinf(a1) * rad[b];
      p[2][0] = cosf(a1) * rad[b + 1];
      p[2][2] = sinf(a1) * rad[b + 1];
      p[3][0] = cosf(a0) * rad[b + 1];
      p[3][2] = sinf(a0) * rad[b + 1];
      p[0][1] = p[1][1] = p[2][1] = p[3][1] = y;
      ok = addTriAwayFrom(out, p[0], p[1], p[2], kBelow, rgb) &&
           addTriAwayFrom(out, p[0], p[2], p[3], kBelow, rgb);
    }
  }
  if (!ok) return false;
  for (i = first; i < out->vertCount; i++) {
    float x = out->verts[i].pos[0], z = out->verts[i].pos[2];
    float r = sqrtf(x * x + z * z);
    float part = r <= peak ? (r - in) / (peak - in) : (outer - r) / (outer - peak);
    out->verts[i].rgba[3] = (uint8_t)(alpha * clampUnit(part) + 0.5f);
  }
  if (glow) {
    setGlow(out, first);
  } else {
    setUnlit(out, first);
  }
  return true;
}

/* Where a thing thrown from the origin at `speed` squares a second, up at
 * `rise` radians from level and round at `turn`, is `time` seconds later
 * under gravity `fall`, stopped where it reaches `ground`. True once it has
 * landed. */
static bool thrownAt(float out[3], float speed, float rise, float turn,
                     float fall, float ground, float time) {
  float up = sinf(rise) * speed, level = cosf(rise) * speed;
  float land = (up + sqrtf(up * up - 2.0f * fall * ground)) / fall;
  bool landed = time >= land;
  if (landed) time = land;
  out[0] = cosf(turn) * level * time;
  out[1] = up * time - 0.5f * fall * time * time;
  out[2] = sinf(turn) * level * time;
  if (out[1] < ground) out[1] = ground;
  return landed;
}

/* A shard: a tetrahedron of size `half` round `at`, turned by `spin`. */
static bool addShard(Scene3dMesh *out, const float at[3], float half,
                     float spin, const uint8_t rgba[4]) {
  static const float kCorner[4][3] = { { 1.0f, 0.9f, 0.2f },
                                       { -0.9f, 0.7f, -0.6f },
                                       { 0.1f, -0.8f, 1.0f },
                                       { 0.2f, -0.6f, -1.1f } };
  float p[4][3];
  float c = cosf(spin), s = sinf(spin);
  int k;
  for (k = 0; k < 4; k++) {
    float x = kCorner[k][0], y = kCorner[k][1], z = kCorner[k][2];
    /* Turned about y and then about x. */
    float x1 = x * c + z * s, z1 = -x * s + z * c;
    float y1 = y * c - z1 * s, z2 = y * s + z1 * c;
    p[k][0] = at[0] + x1 * half;
    p[k][1] = at[1] + y1 * half;
    p[k][2] = at[2] + z2 * half;
  }
  return addTriAwayFrom(out, p[0], p[1], p[2], at, rgba) &&
         addTriAwayFrom(out, p[0], p[1], p[3], at, rgba) &&
         addTriAwayFrom(out, p[0], p[2], p[3], at, rgba) &&
         addTriAwayFrom(out, p[1], p[2], p[3], at, rgba);
}

bool scene3dModelBlast(Scene3dMesh *out, int form, int variant, int stage) {
  /* How far out the fire's lobes have rolled, how big each is and how far
     the fire has risen, stage by stage: fast at first, then slowing. */
  static const float kSpread[SCENE3D_EXPLOSION_STAGES] = {
    0.05f, 0.14f, 0.21f, 0.26f, 0.29f, 0.31f, 0.32f, 0.33f
  };
  static const float kSize[SCENE3D_EXPLOSION_STAGES] = {
    0.12f, 0.17f, 0.21f, 0.23f, 0.24f, 0.25f, 0.26f, 0.27f
  };
  static const float kRise[SCENE3D_EXPLOSION_STAGES] = {
    0.0f, 0.02f, 0.05f, 0.09f, 0.15f, 0.22f, 0.30f, 0.39f
  };
  static const float kRing[4] = { 0.26f, 0.60f, 0.92f, 1.10f };
  static const uint8_t kDust[4] = { 156, 134, 106, 255 };
  static const uint8_t kDustOld[4] = { 138, 126, 112, 255 };
  static const uint8_t kSmokeNew[4] = { 118, 96, 80, 255 };
  static const uint8_t kSmokeOld[4] = { 142, 132, 122, 255 };
  static const uint8_t kSoot[4] = { 58, 50, 46, 255 };
  static const uint8_t kHalo[4] = { 255, 222, 160, 255 };
  static const uint8_t kRingHot[4] = { 255, 214, 150, 255 };
  static const uint8_t kRingDust[4] = { 198, 178, 148, 255 };
  bool big = form == SCENE3D_BLAST_BIG;
  int lobes = big ? 11 : 9, columns = big ? 9 : 7, dusts = big ? 5 : 4;
  float grow = big ? 1.15f : 1.0f;
  float t;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  if (variant < 0) variant = 0;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);

  /* The ring of light and then dust that runs out along the ground. */
  if (stage <= (big ? 3 : 2)) {
    float r = kRing[stage] * (big ? 1.25f : 1.0f);
    ok = addGroundRing(out, -0.232f, r * 0.62f, r * 0.88f, r, 14,
                       stage == 0 ? kRingHot : kRingDust,
                       stage == 0 ? 170.0f : 150.0f - 45.0f * (float)stage,
                       stage == 0);
  }

  /* Dust rolling out low on both sides, behind the fire. */
  for (i = 0; i < dusts && ok && stage >= 1; i++) {
    uint32_t h = mixBits((uint32_t)(variant * 7 + i), 311u);
    float side = (i & 1) ? 1.0f : -1.0f;
    float reach = (0.10f + 0.36f * sqrtf(t)) * (0.55f + 0.45f * bitsUnit(h, 0));
    uint8_t col[4];
    mixRgb(col, kDust, kDustOld, t);
    ok = addRisingLobe(out, side * reach, 0.0f,
                       -0.17f + 0.05f * bitsUnit(h, 8) + 0.04f * t, -0.06f,
                       (0.09f + 0.14f * t) * grow, bitsUnit(h, 16) * 3.0f, col,
                       150.0f * powf(1.0f - t, 0.7f), false);
  }

  /* The column of smoke climbing out of the top of the fire, behind it. */
  for (i = 0; i < columns && ok && stage >= 2; i++) {
    uint32_t h = mixBits((uint32_t)(variant * 13 + form * 101 + i), 97u);
    float age = clampUnit((t - 0.2f) / 0.8f);
    float up = (float)i / (float)columns;
    float y = 0.10f + (0.22f + 0.70f * up) * age * (big ? 1.35f : 1.0f) +
              0.06f * bitsUnit(h, 0);
    float x = (bitsUnit(h, 8) - 0.5f) * (0.18f + 0.30f * age);
    float r = (0.11f + 0.20f * age) * (0.8f + 0.4f * bitsUnit(h, 16)) * grow;
    float alpha = 240.0f * clampUnit(age * 2.5f + 0.35f) * (1.0f - 0.6f * age);
    uint8_t col[4];
    mixRgb(col, kSmokeNew, kSmokeOld, age);
    if (big) mixRgb(col, col, kSoot, 0.6f);
    /* Climbing straight up, and a little taller for it: seen from the
       chase camera's height an upright climb looks shorter than one up the
       picture. */
    ok = addRisingLobe(out, x, 0.0f, y * 1.12f, -0.05f, r,
                       bitsUnit(h, 24) * 3.0f, col, alpha, false);
  }

  /* The flash: a wide faint glow round everything at first, held up off
     the ground so that little of it is cut off there. */
  if (ok && stage <= 1) {
    ok = addRisingLobe(out, 0.0f, 0.0f, 0.14f, -0.03f,
                       (stage == 0 ? 0.52f : 0.40f) * grow, 0.0f, kHalo,
                       stage == 0 ? 150.0f : 70.0f, true);
  }

  /* The fire: lobes that roll out and up, each cooling from white through
     yellow and orange to dark red, the outer ones first, and then turning
     to smoke with a last ember inside. */
  for (i = 0; i < lobes && ok; i++) {
    uint32_t h = mixBits((uint32_t)(variant * 29 + form * 977 + i), 17u);
    float a = 2.0f * PI_F * (float)i / (float)lobes +
              (bitsUnit(h, 0) - 0.5f) * 0.8f;
    float outward = 0.5f + 0.5f * bitsUnit(h, 8);
    float dist = kSpread[stage] * outward * grow;
    float x = cosf(a) * dist;
    /* Rolled out round the middle in the picture, and risen straight up. */
    float y = sinf(a) * dist * 0.8f + 0.02f;
    float rise = kRise[stage] * (0.5f + 0.8f * bitsUnit(h, 16));
    float z = (bitsUnit(h, 24) - 0.5f) * 0.08f;
    float r = kSize[stage] * (0.75f + 0.5f * bitsUnit(h, 4)) * grow;
    float heat = 1.05f - t * (big ? 1.05f : 1.25f) - (outward - 0.5f) * 0.5f -
                 bitsUnit(h, 12) * 0.15f;
    float turn = bitsUnit(h, 20) * 3.0f;
    uint8_t col[4];
    if (heat > 0.12f) {
      if (heat < 0.45f) {
        /* Smoke gathering round fire that is cooling. */
        mixRgb(col, kSmokeNew, kSoot, big ? 0.5f : 0.15f);
        ok = addRisingLobe(out, x, y + r * 0.2f, rise, z - 0.01f, r * 1.25f,
                           turn, col,
                           200.0f * clampUnit((0.45f - heat) / 0.25f), false);
      }
      heatColour(col, heat);
      ok = ok && addRisingLobe(out, x, y, rise, z, r, turn, col,
                               stage == 0 ? 245.0f : 220.0f, true);
      if (ok && heat > 0.3f) {
        /* A brighter middle, so each lobe reads as a rounded billow. */
        heatColour(col, heat + 0.25f);
        ok = addRisingLobe(out, x - r * 0.15f, y + r * 0.15f, rise,
                           z + 0.005f, r * 0.55f, turn, col, 190.0f, true);
      }
    } else {
      float age = clampUnit((0.12f - heat) / 0.5f);
      mixRgb(col, kSmokeNew, kSmokeOld, age);
      if (big) mixRgb(col, col, kSoot, 0.55f);
      ok = addRisingLobe(out, x, y, rise, z, r * 1.3f, turn, col,
                         240.0f * (1.0f - 0.55f * t), false);
      if (ok && heat > -0.18f) {
        heatColour(col, 0.12f);
        ok = addRisingLobe(out, x * 0.8f, y - r * 0.15f, rise, z + 0.01f,
                           r * 0.55f, turn, col,
                           170.0f * (heat + 0.18f) / 0.30f, true);
      }
    }
  }

  /* The white-hot heart, far brighter than white at first. */
  if (ok && stage <= (big ? 3 : 2)) {
    static const float kCore[4] = { 0.21f, 0.17f, 0.12f, 0.09f };
    static const float kCoreAlpha[4] = { 254.0f, 235.0f, 175.0f, 120.0f };
    uint8_t col[4];
    heatColour(col, 1.0f - 0.12f * (float)stage);
    ok = addRisingLobe(out, 0.0f, 0.0f, 0.03f + kRise[stage] * 0.5f, 0.05f,
                       kCore[stage] * grow, 0.0f, col, kCoreAlpha[stage],
                       true) &&
         addRisingLobe(out, 0.0f, 0.0f, 0.03f + kRise[stage] * 0.5f, 0.06f,
                       kCore[stage] * grow * 0.55f, 0.4f, col,
                       kCoreAlpha[stage], true);
  }
  return ok;
}

bool scene3dModelThrown(Scene3dMesh *out, const uint8_t colour[4], int form,
                        int stage) {
  const float ground = -0.232f, fall = 6.5f;
  bool big = form == SCENE3D_THROWN_BIG, hard = form == SCENE3D_THROWN_HARD;
  int sparks = big ? 15 : hard ? 13 : 7;
  int chunks = big ? 7 : hard ? 6 : 8;
  int embers = big ? 5 : hard ? 3 : 0;
  float time;
  uint8_t dark[4];
  bool ok = true;
  int i;

  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  /* A tank's lasts longer, as the entity builder shows it. */
  time = ((float)stage + 0.5f) * (big ? 0.065f : 0.05f);
  darken(dark, colour, 0.25f);

  /* Sparks: short streaks along the way each flies, cooling as it goes, and
     a glowing bit where one has landed. */
  for (i = 0; i < sparks && ok; i++) {
    uint32_t h = mixBits((uint32_t)(form * 31 + i), 5u);
    float turn = 2.0f * PI_F * (float)i / (float)sparks +
                 (bitsUnit(h, 0) - 0.5f) * 0.7f;
    float rise = 0.25f + 0.95f * bitsUnit(h, 8);
    float speed = (2.0f + 1.5f * bitsUnit(h, 16)) * (big ? 1.35f : 1.0f);
    float life = 0.22f + 0.22f * bitsUnit(h, 24) + (big ? 0.12f : 0.0f);
    float from[3], tip[3], heat, alpha;
    uint8_t col[4];
    uint32_t first = out->vertCount;
    bool landed;
    if (time > life) continue;
    landed = thrownAt(tip, speed, rise, turn, fall, ground, time);
    thrownAt(from, speed, rise, turn, fall, ground,
             time > 0.04f ? time - 0.04f : 0.0f);
    heat = 1.0f - 0.9f * time / life - 0.15f * bitsUnit(h, 4);
    heatColour(col, 0.2f + 0.8f * heat);
    alpha = 254.0f * (1.0f - (time / life) * (time / life));
    if (landed) {
      ok = addGem(out, tip[0], ground + 0.012f, tip[2], 0.016f, 0.010f, 3,
                  0.0f, col);
    } else {
      ok = addSpike(out, from, tip, big ? 0.013f : 0.010f, col);
    }
    if (ok) {
      setGlow(out, first);
      setAlpha(out, first, (int)alpha);
    }
  }

  /* Clods, chips or pieces of metal thrown up steeply, tumbling, and lying
     where they come down. */
  for (i = 0; i < chunks && ok; i++) {
    uint32_t h = mixBits((uint32_t)(form * 53 + i), 71u);
    float turn = 2.0f * PI_F * (float)i / (float)chunks + bitsUnit(h, 0);
    float rise = 0.75f + 0.6f * bitsUnit(h, 8);
    float speed = (1.3f + 0.9f * bitsUnit(h, 16)) * (big ? 1.25f : 1.0f);
    float half = (hard ? 0.016f : 0.021f) + 0.015f * bitsUnit(h, 24) +
                 (big ? 0.012f : 0.0f);
    float at[3];
    uint32_t first = out->vertCount;
    bool landed = thrownAt(at, speed, rise, turn, fall, ground + half * 0.6f,
                           time);
    ok = addShard(out, at, half,
                  landed ? bitsUnit(h, 4) * 3.0f
                         : time * (8.0f + 10.0f * bitsUnit(h, 4)),
                  (i & 1) ? dark : colour);
    if (ok) setAlpha(out, first, 250);
  }

  /* Embers carried up by the hot air once the fire is going. */
  for (i = 0; i < embers && ok && stage >= 2; i++) {
    uint32_t h = mixBits((uint32_t)(form * 7 + i), 233u);
    float since = time - 0.08f;
    float x = (bitsUnit(h, 0) - 0.5f) * 0.35f + (bitsUnit(h, 4) - 0.5f) * since;
    float z = (bitsUnit(h, 8) - 0.5f) * 0.35f;
    float y = 0.05f + (0.7f + 0.6f * bitsUnit(h, 16)) * since;
    uint8_t col[4];
    uint32_t first = out->vertCount;
    heatColour(col, 0.45f - 0.6f * since);
    ok = addGem(out, x, y, z, 0.013f, 0.013f, 3, 0.0f, col);
    if (ok) {
      setGlow(out, first);
      setAlpha(out, first, (int)(240.0f * (1.0f - since * 1.6f)));
    }
  }
  return ok;
}

/* The shell at ultra quality (SCENE3D_SHELL_HOT). */
static bool shellHot(Scene3dMesh *out) {
  static const float kNose[3] = { 0.0f, 0.0f, -0.17f };
  static const float kShoulder[3] = { 0.0f, 0.0f, -0.07f };
  static const float kTail[3] = { 0.0f, 0.0f, 0.07f };
  static const float kTracer[3] = { 0.0f, 0.0f, 0.62f };
  static const float kFlare[3] = { 0.0f, 0.0f, 0.40f };
  static const float kSmokeFrom[3] = { 0.0f, 0.0f, 0.12f };
  static const float kSmokeTo[3] = { 0.0f, 0.0f, 1.30f };
  static const uint8_t kCase[4] = { 236, 186, 96, 255 };
  static const uint8_t kTip[4] = { 80, 78, 80, 255 };
  static const uint8_t kHot[4] = { 255, 242, 196, 255 };
  static const uint8_t kFlareCol[4] = { 255, 140, 52, 255 };
  static const uint8_t kGlowCol[4] = { 255, 186, 110, 255 };
  static const uint8_t kSmoke[4] = { 226, 222, 214, 255 };
  float lo[3] = { -0.035f, -0.035f, -0.07f };
  float hi[3] = { 0.035f, 0.035f, 0.07f };
  uint32_t first;

  if (!scene3dMeshAddBox(out, lo, hi, kCase, SCENE3D_FACE_ALL) ||
      !addSpike(out, kShoulder, kNose, 0.035f, kTip)) {
    return false;
  }
  /* A thin trail of smoke, then the tracer's outer flare and its white-hot
     line, and a glow all round the shell. */
  first = out->vertCount;
  if (!addSpike(out, kSmokeFrom, kSmokeTo, 0.024f, kSmoke)) return false;
  setUnlit(out, first);
  fadeAxis(out, first, 2, kSmokeFrom[2], kSmokeTo[2], 95.0f, 0.0f);
  first = out->vertCount;
  if (!addSpike(out, kTail, kFlare, 0.034f, kFlareCol)) return false;
  setGlow(out, first);
  fadeAxis(out, first, 2, kTail[2], kFlare[2], 130.0f, 0.0f);
  first = out->vertCount;
  if (!addSpike(out, kTail, kTracer, 0.013f, kHot)) return false;
  setGlow(out, first);
  fadeAxis(out, first, 2, kTail[2], kTracer[2], 254.0f, 0.0f);
  return addLobe(out, 0.0f, 0.0f, 0.0f, 0.085f, 8, 0.0f, kGlowCol, 160.0f,
                 true);
}

/* Appends src to out turned so that its y axis points along `to` (one of
 * -z, +x, -x). */
static bool appendTurned(Scene3dMesh *out, const Scene3dMesh *src, int to) {
  float m[16];
  memset(m, 0, sizeof m);
  m[15] = 1.0f;
  if (to == 0) {
    /* y to -z: x stays, z to y. */
    m[0] = 1.0f;
    m[6] = -1.0f;
    m[9] = 1.0f;
  } else if (to == 1) {
    /* y to +x. */
    m[1] = -1.0f;
    m[4] = 1.0f;
    m[10] = 1.0f;
  } else {
    /* y to -x. */
    m[1] = 1.0f;
    m[4] = -1.0f;
    m[10] = 1.0f;
  }
  return scene3dMeshAppend(out, src, m, NULL);
}

/* The muzzle flash at ultra quality (SCENE3D_FLASH_FULL + stage). */
static bool flashFull(Scene3dMesh *out, int stage) {
  static const uint8_t kCloud[4] = { 238, 224, 204, 255 };
  static const uint8_t kHalo[4] = { 255, 206, 140, 255 };
  static const uint8_t kTongue[4] = { 255, 238, 176, 255 };
  static const uint8_t kOuter[4] = { 255, 140, 50, 255 };
  static const uint8_t kWhite[4] = { 255, 252, 240, 255 };
  static const float kSize[SCENE3D_MUZZLE_FLASH_STAGES] = { 1.0f, 0.72f, 0.42f };
  Scene3dMesh cone;
  float size, cloud;
  uint32_t first;
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
  size = kSize[stage];
  cloud = (float)stage / (float)(SCENE3D_MUZZLE_FLASH_STAGES - 1);

  /* A pale cloud blooming round the muzzle, growing as the flash dies. */
  for (i = 0; i < 6 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 555u);
    float a = 2.0f * PI_F * (float)i / 6.0f + bitsUnit(h, 0);
    float reach = (0.12f + 0.18f * cloud) * (0.6f + 0.6f * bitsUnit(h, 8));
    ok = addLobe(out, cosf(a) * reach, sinf(a) * reach * 0.7f + 0.04f * cloud,
                 -0.04f, (0.13f + 0.10f * cloud) * (0.8f + 0.4f * bitsUnit(h, 16)),
                 7, bitsUnit(h, 24) * 3.0f, kCloud, 170.0f + 40.0f * cloud,
                 false);
  }
  ok = ok && addLobe(out, 0.0f, 0.0f, -0.02f, 0.42f * size, 9, 0.0f, kHalo,
                     130.0f * size, true);

  /* A long bright tongue of flame ahead, a wider orange one round it and a
     short jet out of each side of the muzzle. Each is made standing up and
     turned to point its way. */
  scene3dMeshInit(&cone);
  ok = ok &&
       addTongue(&cone, 0.0f, 0.0f, 0.0f, 0.55f * size, 0.12f * size, 0.0f,
                 0.0f, 6, 0.0f, kOuter, 190.0f, 0.0f) &&
       addTongue(&cone, 0.0f, 0.0f, 0.0f, 0.85f * size, 0.065f * size, 0.0f,
                 0.0f, 6, 0.5f, kTongue, 254.0f, 40.0f);
  first = out->vertCount;
  ok = ok && appendTurned(out, &cone, 0);
  scene3dMeshClear(&cone);
  ok = ok && addTongue(&cone, 0.0f, 0.0f, 0.03f, 0.18f * size, 0.04f * size,
                       0.0f, 0.0f, 5, 0.0f, kOuter, 190.0f, 0.0f);
  ok = ok && appendTurned(out, &cone, 1) && appendTurned(out, &cone, 2);
  scene3dMeshFree(&cone);
  if (ok) setGlow(out, first);

  /* The white heart, far brighter than white. */
  return ok &&
         addLobe(out, 0.0f, 0.0f, 0.04f, 0.15f * size, 8, 0.0f, kWhite,
                 254.0f, true) &&
         addLobe(out, 0.0f, 0.0f, 0.05f, 0.08f * size, 8, 0.4f, kWhite,
                 254.0f, true);
}

/* The splash at ultra quality: SCENE3D_SPLASH_FULL + stage, or for a tank
 * going down SCENE3D_SPLASH_BIG + stage. */
static bool splashFull(Scene3dMesh *out, bool big, int stage) {
  static const uint8_t kSpray[4] = { 238, 245, 252, 255 };
  static const uint8_t kMist[4] = { 226, 236, 244, 255 };
  static const uint8_t kFoam[3] = { 232, 242, 250 };
  float t, time, tall, grow = big ? 1.4f : 1.0f;
  uint32_t first;
  bool ok = true;
  /* Kept under the drawer's batching limit, so a splash is drawn with the
     water as other see-through things are. */
  int i, lobes = big ? 7 : 6, drops = big ? 7 : 6, mists = big ? 2 : 3;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);
  time = ((float)stage + 0.5f) * (big ? 0.065f : 0.05f);
  tall = 0.85f * grow * sinf(PI_F * (0.12f + 0.88f * t));

  /* A crown of water opening out from the foot of the column. */
  if (tall > 0.05f) {
    first = out->vertCount;
    ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, tall * 0.45f,
                               0.07f * grow,
                               (0.12f + 0.20f * sqrtf(t)) * grow, 8, 0.0f,
                               kSpray, 0);
    if (ok) fadeAxis(out, first, 1, 0.0f, tall * 0.45f, 200.0f * (1.0f - 0.5f * t), 0.0f);
  }
  /* Mist left low and wide as the column falls back. */
  for (i = 0; i < mists && ok && t > 0.3f; i++) {
    float side = (float)(i - 1) + (big ? 0.5f : 0.0f);
    ok = addRisingLobe(out, side * 0.22f * t * grow, 0.0f, 0.06f, -0.03f,
                       (0.12f + 0.16f * t) * grow, (float)i, kMist,
                       120.0f * (1.0f - t), false);
  }
  /* The column: soft spray stacked straight up, thinning towards its top. */
  for (i = 0; i < lobes && ok && tall > 0.05f; i++) {
    uint32_t h = mixBits((uint32_t)i, 4049u);
    float up = ((float)i + 0.5f) / (float)lobes;
    ok = addRisingLobe(out,
                       (bitsUnit(h, 0) - 0.5f) * 0.06f * (1.0f + 3.0f * t),
                       0.0f, tall * up, (bitsUnit(h, 8) - 0.5f) * 0.04f,
                       (0.11f - 0.05f * up + 0.08f * t) * grow,
                       bitsUnit(h, 16) * 3.0f, kSpray,
                       200.0f * (1.0f - 0.5f * up) * (1.0f - 0.6f * t), false);
  }
  /* Drops thrown out on arcs, gone into the water when they land. */
  for (i = 0; i < drops && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 8191u);
    float at[3];
    float turn = 2.0f * PI_F * (float)i / (float)drops + bitsUnit(h, 0);
    if (thrownAt(at, (1.6f + 1.0f * bitsUnit(h, 8)) * (big ? 1.2f : 1.0f),
                 0.9f + 0.45f * bitsUnit(h, 16), turn, 6.5f, 0.0f, time)) {
      continue;
    }
    first = out->vertCount;
    ok = addGem(out, at[0], at[1], at[2], 0.024f, 0.028f, 3, 0.0f, kSpray);
    if (ok) {
      setUnlit(out, first);
      setAlpha(out, first, 230);
    }
  }
  /* White water churned up round the foot, spreading and thinning. */
  if (ok) {
    float rad[3], amount[3], broken[3];
    uint8_t colours[3][3];
    float ring = (0.16f + 0.46f * t) * grow;
    rad[0] = 0.0f;
    rad[1] = ring * 0.62f;
    rad[2] = ring;
    amount[0] = 0.95f * (1.0f - t * t);
    amount[1] = 0.85f * (1.0f - t * t);
    amount[2] = 0.0f;
    broken[0] = 0.30f + 0.5f * t;
    broken[1] = broken[2] = 0.45f + 0.5f * t;
    for (i = 0; i < 3; i++) memcpy(colours[i], kFoam, 3);
    ok = addFoamRings(out, 3, rad, amount, broken,
                      (const uint8_t (*)[3])colours, big ? 10 : 12, 0.006f,
                      0.08f);
  }
  return ok;
}

/* The flame at ultra quality (SCENE3D_FLAME_FULL + stage): three tongues one
 * inside another, each soft at its tip, over a glow, and now and then a
 * tongue torn off above. */
static bool flameFull(Scene3dMesh *out, int stage) {
  static const uint8_t kOuter[4] = { 232, 78, 20, 255 };
  static const uint8_t kMiddle[4] = { 255, 156, 46, 255 };
  static const uint8_t kCore[4] = { 255, 236, 168, 255 };
  static const uint8_t kHalo[4] = { 255, 130, 44, 255 };
  static const float kTall[SCENE3D_FLAME_STAGES] = { 0.42f, 0.52f, 0.37f,
                                                     0.47f };
  static const float kLean[SCENE3D_FLAME_STAGES][2] = {
    { 0.05f, 0.01f }, { -0.04f, 0.05f }, { 0.01f, -0.05f }, { -0.05f, -0.02f }
  };
  float tall;
  bool ok;

  if (stage < 0) stage = 0;
  stage %= SCENE3D_FLAME_STAGES;
  tall = kTall[stage];
  ok = addRisingLobe(out, 0.0f, 0.0f, 0.10f, 0.0f, 0.22f, (float)stage,
                     kHalo, 85.0f, true) &&
       addTongue(out, 0.0f, 0.0f, 0.0f, tall, 0.12f, kLean[stage][0],
                 kLean[stage][1], 6, 0.4f * (float)stage, kOuter, 190.0f,
                 0.0f) &&
       addTongue(out, 0.01f, -0.01f, 0.0f, tall * 0.74f, 0.085f,
                 kLean[stage][0] * 0.7f, kLean[stage][1] * 0.7f, 6,
                 0.9f + 0.4f * (float)stage, kMiddle, 220.0f, 0.0f) &&
       addTongue(out, 0.0f, 0.0f, 0.0f, tall * 0.45f, 0.045f, 0.0f, 0.0f, 5,
                 0.3f, kCore, 245.0f, 40.0f);
  if (ok && (stage & 1)) {
    ok = addTongue(out, kLean[stage][0], kLean[stage][1], tall * 0.92f,
                   tall * 1.18f, 0.04f, kLean[stage][0] * 0.5f, 0.0f, 5, 0.0f,
                   kOuter, 160.0f, 0.0f);
  }
  return ok;
}

/* Embers rising from a fire (SCENE3D_EMBERS + phase). */
static bool embersRising(Scene3dMesh *out, int phase) {
  bool ok = true;
  int i;
  if (phase < 0) phase = 0;
  phase %= SCENE3D_EMBER_PHASES;
  for (i = 0; i < 6 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 1234u);
    float cyc = (float)phase / (float)SCENE3D_EMBER_PHASES +
                (float)i / 6.0f + 0.1f * bitsUnit(h, 0);
    float x, z;
    uint8_t col[4];
    uint32_t first = out->vertCount;
    cyc -= floorf(cyc);
    x = (bitsUnit(h, 8) - 0.5f) * 0.24f + 0.10f * sinf(cyc * 6.0f + (float)i);
    z = (bitsUnit(h, 16) - 0.5f) * 0.24f + 0.08f * cosf(cyc * 5.0f + (float)i);
    heatColour(col, 0.55f - 0.45f * cyc);
    ok = addGem(out, x, 0.08f + 0.85f * cyc, z, 0.014f * (1.0f - 0.4f * cyc),
                0.014f, 3, 0.0f, col);
    if (ok) {
      setGlow(out, first);
      setAlpha(out, first, (int)(240.0f * (1.0f - cyc)));
    }
  }
  return ok;
}

/* A puff of smoke at ultra quality (SCENE3D_PUFF_SOFT + stage): the puff of
 * scene3dModelPuff as two soft lobes, one a little up and to one side of
 * the other, which the fragment shader rounds and lights. */
static bool puffSoft(Scene3dMesh *out, const uint8_t colour[4], int stage) {
  uint8_t low[4];
  float t, r, alpha;
  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_PUFF_STAGES) stage = SCENE3D_PUFF_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_PUFF_STAGES - 1);
  r = 0.09f + 0.19f * t;
  darken(low, colour, 0.10f);
  /* A soft lobe covers more of its circle than a disc clear at its rim, so
     it is thinner at its middle for the same smoke. */
  alpha = 125.0f * (1.0f - t) * (1.0f - t * 0.3f) + 12.0f;
  return addLobe(out, 0.0f, 0.0f, 0.0f, r, 6, 0.3f + (float)stage, low,
                 alpha, false) &&
         addLobe(out, r * 0.42f, r * 0.38f, 0.01f, r * 0.74f, 6,
                 1.1f + (float)stage, colour, alpha * 0.9f, false);
}

/* Tracks' dust at ultra quality (SCENE3D_PUFF_DUST + stage): a wide low
 * cloud of three soft lobes side by side, the middle one a little up, thick
 * at first and thinning slowly as it spreads. */
static bool puffDust(Scene3dMesh *out, const uint8_t colour[4], int stage) {
  uint8_t low[4], high[4];
  float t, r, alpha;
  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_PUFF_STAGES) stage = SCENE3D_PUFF_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_PUFF_STAGES - 1);
  r = 0.10f + 0.16f * t;
  darken(low, colour, 0.08f);
  lighten(high, colour, 0.10f);
  alpha = 150.0f * (1.0f - t) * (1.0f - t * 0.45f) + 14.0f;
  return addLobe(out, -r * 0.55f, 0.0f, 0.0f, r * 0.85f, 6, 0.7f + (float)stage,
                 low, alpha * 0.85f, false) &&
         addLobe(out, r * 0.55f, -r * 0.05f, 0.01f, r * 0.80f, 6,
                 1.9f + (float)stage, low, alpha * 0.80f, false) &&
         addLobe(out, 0.0f, r * 0.30f, 0.02f, r, 6, 2.6f + (float)stage, high,
                 alpha, false);
}

/* Leaves in the air (SCENE3D_LEAVES + phase): a dozen small leaves, each a
 * flat kite seen from both sides, scattered round the origin and tipped
 * their own ways, each turned on a quarter of its flutter at each phase. */
static bool leavesFlying(Scene3dMesh *out, const uint8_t colour[4],
                         int phase) {
  bool ok = true;
  int i;
  if (colour == NULL) colour = kGrey;
  if (phase < 0) phase = 0;
  phase %= SCENE3D_LEAF_PHASES;
  for (i = 0; i < 12 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 977u);
    float c[3], along[3], across[3], n[3], p[4][3], in[3];
    float spin = bitsUnit(h, 0) * 2.0f * PI_F;
    float flip = bitsUnit(h, 8) * 2.0f * PI_F +
                 (float)phase * (PI_F * 0.5f) * (0.6f + 0.8f * bitsUnit(h, 16));
    float len = 0.034f + 0.016f * bitsUnit(h, 24);
    float r = 0.20f * sqrtf(bitsUnit(h, 4)), a = bitsUnit(h, 12) * 2.0f * PI_F;
    uint8_t rgb[4];
    int k;
    c[0] = cosf(a) * r;
    c[1] = (bitsUnit(h, 20) - 0.5f) * 0.18f;
    c[2] = sinf(a) * r;
    /* The leaf's long way lies level, turned by spin; it tips about that
       way by flip. */
    along[0] = cosf(spin);
    along[1] = 0.0f;
    along[2] = sinf(spin);
    across[0] = -sinf(spin) * cosf(flip);
    across[1] = sinf(flip);
    across[2] = cosf(spin) * cosf(flip);
    n[0] = along[1] * across[2] - along[2] * across[1];
    n[1] = along[2] * across[0] - along[0] * across[2];
    n[2] = along[0] * across[1] - along[1] * across[0];
    for (k = 0; k < 3; k++) {
      p[0][k] = c[k] + along[k] * len;
      p[1][k] = c[k] + across[k] * len * 0.45f;
      p[2][k] = c[k] - along[k] * len * 0.7f;
      p[3][k] = c[k] - across[k] * len * 0.45f;
    }
    if ((i & 3) == 0) {
      lighten(rgb, colour, 0.18f);
    } else if ((i & 3) == 1) {
      darken(rgb, colour, 0.15f);
    } else {
      memcpy(rgb, colour, 4);
    }
    for (k = 0; k < 3; k++) in[k] = c[k] - n[k] * 0.01f;
    ok = addTriAwayFrom(out, p[0], p[1], p[2], in, rgb) &&
         addTriAwayFrom(out, p[0], p[2], p[3], in, rgb);
    for (k = 0; k < 3 && ok; k++) in[k] = c[k] + n[k] * 0.01f;
    ok = ok && addTriAwayFrom(out, p[0], p[1], p[2], in, rgb) &&
         addTriAwayFrom(out, p[0], p[2], p[3], in, rgb);
  }
  return ok;
}

/* A thin wing from the side of a bird's body out to a point: a triangle
 * root front, root back and tip, `thick` deep, closed all round. */
static bool addWing(Scene3dMesh *out, const float front[3],
                    const float back[3], const float tip[3], float thick,
                    const uint8_t rgba[4]) {
  float top[3][3], low[3][3], mid[3];
  const float *corner[3];
  bool ok;
  int i, c;
  corner[0] = front;
  corner[1] = back;
  corner[2] = tip;
  for (c = 0; c < 3; c++) {
    mid[c] = (front[c] + back[c] + tip[c]) / 3.0f;
  }
  for (i = 0; i < 3; i++) {
    for (c = 0; c < 3; c++) {
      top[i][c] = corner[i][c] + (c == 1 ? thick * 0.5f : 0.0f);
      low[i][c] = corner[i][c] - (c == 1 ? thick * 0.5f : 0.0f);
    }
  }
  ok = addTriAwayFrom(out, top[0], top[1], top[2], mid, rgba) &&
       addTriAwayFrom(out, low[0], low[1], low[2], mid, rgba);
  for (i = 0; i < 3 && ok; i++) {
    int j = (i + 1) % 3;
    ok = addTriAwayFrom(out, top[i], top[j], low[j], mid, rgba) &&
         addTriAwayFrom(out, top[i], low[j], low[i], mid, rgba);
  }
  return ok;
}

/* How far the bird's wings are raised at each beat, radians. */
static const float kBirdRaise[SCENE3D_BIRD_FLAPS] = { 0.80f, 0.15f, -0.45f,
                                                      0.10f };

float scene3dModelBirdRaise(int flap) {
  if (flap < 0 || flap >= SCENE3D_BIRD_FLAPS) flap = 0;
  return kBirdRaise[flap];
}

int scene3dModelBirdAlpha(int fade) {
  if (fade <= 0) return 255;
  if (fade > SCENE3D_BIRD_FADES - 1) fade = SCENE3D_BIRD_FADES - 1;
  return 230 - 60 * fade;
}

bool scene3dModelBird(Scene3dMesh *out, int param) {
  static const uint8_t kFeather[4] = { 52, 46, 42, 255 };
  static const float kHead[3] = { 0.0f, 0.0f, -0.075f };
  static const float kTail[3] = { 0.0f, 0.005f, 0.065f };
  static const float kMiddle[3] = { 0.0f, 0.0f, 0.0f };
  const float span = 0.12f;
  uint32_t first = out->vertCount, wings;
  bool rest = param == SCENE3D_BIRD_REST;
  float raise;
  int flap, fade, side;
  bool ok;

  if (rest || param < 0 || param >= SCENE3D_BIRD_PARAMS) param = 0;
  flap = param % SCENE3D_BIRD_FLAPS;
  fade = param / SCENE3D_BIRD_FLAPS;
  raise = rest ? 0.0f : kBirdRaise[flap];
  ok = addSpike(out, kMiddle, kHead, 0.014f, kFeather) &&
       addSpike(out, kMiddle, kTail, 0.012f, kFeather);
  wings = out->vertCount;
  for (side = 0; side < 2 && ok; side++) {
    float s = side == 0 ? 1.0f : -1.0f;
    float front[3] = { s * 0.010f, 0.0f, -0.028f };
    float back[3] = { s * 0.010f, 0.0f, 0.022f };
    float tip[3];
    tip[0] = s * (0.010f + span * cosf(raise));
    tip[1] = span * sinf(raise);
    tip[2] = 0.025f;
    ok = addWing(out, front, back, tip, 0.006f, kFeather);
  }
  if (ok && rest) {
    /* The wings named, for a skin's author and for the game to raise. */
    uint32_t i;
    for (i = wings; i < out->vertCount; i++) {
      out->verts[i].tag[0] = SCENE3D_MATERIAL_WING;
      out->verts[i].tag[1] = SCENE3D_MATERIAL_PLAIN;
    }
  }
  /* Fading out it thins, and is drawn see-through. */
  if (ok && fade > 0) setAlpha(out, first, scene3dModelBirdAlpha(fade));
  return ok;
}

/* How thick the whip is at its foot and at its tip, and the mount it stands
 * in. */
#define AERIAL_FOOT_R   0.016f
#define AERIAL_TIP_R    0.009f
#define AERIAL_MOUNT    0.035f
#define AERIAL_PENNANT_STRIPS 3
#define AERIAL_CLOTH_HALF     0.005f

float scene3dModelAerialPieceLength(bool own) {
  float top = own ? SCENE3D_AERIAL_TOP_OWN : SCENE3D_AERIAL_TOP;
  return (top - SCENE3D_AERIAL_FOOT) / (float)SCENE3D_AERIAL_PIECES;
}

void scene3dFixedPointsBuiltIn(Scene3dFixedPoints *out) {
  out->muzzleHeight = SCENE3D_TANK_MUZZLE_HEIGHT;
  out->muzzleAhead = SCENE3D_MUZZLE_AHEAD;
  out->aerialX = SCENE3D_AERIAL_X;
  out->aerialZ = SCENE3D_AERIAL_Z;
  out->aerialFoot = SCENE3D_AERIAL_FOOT;
  out->exhaustX = SCENE3D_EXHAUST_X;
  out->exhaustZ = SCENE3D_EXHAUST_Z;
  out->exhaustHeight = SCENE3D_EXHAUST_HEIGHT;
  out->smokeZ = SCENE3D_HURT_SMOKE_Z;
  out->smokeHeight = SCENE3D_HURT_SMOKE_HEIGHT;
  out->boatDeck = SCENE3D_BOAT_DECK_HEIGHT;
  out->beamFoot = SCENE3D_BEAM_FOOT;
  out->aerial = true;
  out->exhaust = true;
}

bool scene3dModelAerial(Scene3dMesh *out, const uint8_t team[4], int param) {
  uint8_t whipCol[4], mountCol[4];
  bool own = param >= SCENE3D_AERIAL_PIECES;
  int piece = param % SCENE3D_AERIAL_PIECES;
  float length = scene3dModelAerialPieceLength(own);
  float r0 = AERIAL_FOOT_R + (AERIAL_TIP_R - AERIAL_FOOT_R) * (float)piece /
                                 (float)SCENE3D_AERIAL_PIECES;
  float r1 = AERIAL_FOOT_R + (AERIAL_TIP_R - AERIAL_FOOT_R) *
                                 (float)(piece + 1) / (float)SCENE3D_AERIAL_PIECES;
  bool ok;
  int i;

  if (param < 0 || param >= SCENE3D_AERIAL_PARAMS) return false;
  if (team == NULL) team = kGrey;
  setRgb(whipCol, 52, 54, 58);
  setRgb(mountCol, 34, 34, 38);
  /* Each piece runs a little into the one above it, so no gap opens where
     the two turn apart. */
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f,
                             length + (piece + 1 < SCENE3D_AERIAL_PIECES
                                           ? r1 * 1.5f
                                           : 0.0f),
                             r0, r1, 4, PI_F * 0.25f, whipCol, SCENE3D_CAP_BOTH);
  if (ok && piece == 0) {
    ok = addBox(out, -AERIAL_MOUNT * 0.5f, 0.0f, -AERIAL_MOUNT * 0.5f,
                AERIAL_MOUNT * 0.5f, AERIAL_MOUNT, AERIAL_MOUNT * 0.5f,
                mountCol);
  }
  if (!ok || piece != SCENE3D_AERIAL_PIECES - 1) return ok;
  /* The pennant streams back (south) from the whip, in strips that the
     drawer waves as cloth, each further from the whip than the last and
     narrower, to a point. */
  for (i = 0; i < AERIAL_PENNANT_STRIPS && ok; i++) {
    const float top = length - SCENE3D_AERIAL_PENNANT_DROP;
    const float tall = SCENE3D_AERIAL_PENNANT_TALL;
    const float strip = SCENE3D_AERIAL_PENNANT_LONG / (float)AERIAL_PENNANT_STRIPS;
    float z0 = strip * (float)i, z1 = strip * (float)(i + 1);
    float h0 = tall * (1.0f - z0 / SCENE3D_AERIAL_PENNANT_LONG);
    float h1 = tall * (1.0f - z1 / SCENE3D_AERIAL_PENNANT_LONG);
    /* Its top runs level and its lower edge slants up to the end, which is
       left a hair tall so that the last strip is still a solid. */
    float zy[4][2];
    uint32_t first = out->vertCount, k;
    if (h1 < 0.004f) h1 = 0.004f;
    zy[0][0] = z0;
    zy[0][1] = top - h0;
    zy[1][0] = z1;
    zy[1][1] = top - h1;
    zy[2][0] = z1;
    zy[2][1] = top;
    zy[3][0] = z0;
    zy[3][1] = top;
    ok = addProfileX(out, (const float (*)[2])zy, 4, -AERIAL_CLOTH_HALF,
                     AERIAL_CLOTH_HALF, team);
    for (k = first; ok && k < out->vertCount; k++) {
      float along = out->verts[k].pos[2];
      out->verts[k].tag[0] = SCENE3D_MATERIAL_CLOTH;
      out->verts[k].tag[1] = along > 0.0f ? along : 0.0f;
    }
  }
  return ok;
}

int scene3dModelTankLeanParam(float pitch, float roll) {
  const int half = SCENE3D_TANK_LEAN_LEVELS / 2;
  int p = (int)floorf(pitch / SCENE3D_TANK_LEAN_STEP + 0.5f);
  int r = (int)floorf(roll / SCENE3D_TANK_LEAN_STEP + 0.5f);
  if (p < -half) p = -half;
  if (p > half) p = half;
  if (r < -half) r = -half;
  if (r > half) r = half;
  if (p == 0 && r == 0) return 0;
  return (p + half) * SCENE3D_TANK_LEAN_LEVELS + (r + half) + 1;
}

void scene3dModelTankLeanOfParam(int param, float *pitch, float *roll) {
  const int half = SCENE3D_TANK_LEAN_LEVELS / 2;
  int p = 0, r = 0;
  if (param > 0 &&
      param <= SCENE3D_TANK_LEAN_LEVELS * SCENE3D_TANK_LEAN_LEVELS) {
    p = (param - 1) / SCENE3D_TANK_LEAN_LEVELS - half;
    r = (param - 1) % SCENE3D_TANK_LEAN_LEVELS - half;
  }
  if (pitch != NULL) *pitch = (float)p * SCENE3D_TANK_LEAN_STEP;
  if (roll != NULL) *roll = (float)r * SCENE3D_TANK_LEAN_STEP;
}

void scene3dModelLeanMatrix(float out[16], float pitch, float roll) {
  float cp = cosf(pitch), sp = sinf(pitch);
  float cr = cosf(-roll), sr = sinf(-roll);
  /* Nose up about the x axis, times right side down about the z axis. */
  memset(out, 0, 16 * sizeof(float));
  out[0] = cr;
  out[1] = cp * sr;
  out[2] = sp * sr;
  out[4] = -sr;
  out[5] = cp * cr;
  out[6] = sp * cr;
  out[9] = -sp;
  out[10] = cp;
  out[15] = 1.0f;
}

bool scene3dModelTankLeaning(Scene3dMesh *out, const uint8_t team[4],
                             float pitch, float roll) {
  Scene3dMesh level;
  float m[16];
  bool ok;

  if (pitch == 0.0f && roll == 0.0f) return scene3dModelTank(out, team);
  scene3dMeshInit(&level);
  scene3dModelLeanMatrix(m, pitch, roll);
  ok = scene3dModelTank(&level, team) &&
       scene3dMeshAppend(out, &level, m, NULL);
  scene3dMeshFree(&level);
  return ok;
}

bool scene3dModelBuild(Scene3dMesh *out, Scene3dModelKind kind, int param,
                       const uint8_t colour[4]) {
  switch (kind) {
    case SCENE3D_MODEL_TANK: {
      float pitch, roll;
      scene3dModelTankLeanOfParam(param, &pitch, &roll);
      return scene3dModelTankLeaning(out, colour, pitch, roll);
    }
    case SCENE3D_MODEL_TANK_BOAT:
      return scene3dModelTankOnBoat(out, colour);
    case SCENE3D_MODEL_BOAT:
      return scene3dModelBoat(out);
    case SCENE3D_MODEL_BUILDER:
      return scene3dModelBuilderPose(out, colour, false, param);
    case SCENE3D_MODEL_BUILDER_CHUTE:
      return scene3dModelBuilder(out, colour, true);
    case SCENE3D_MODEL_PILL:
      return scene3dModelPill(out, colour, param);
    case SCENE3D_MODEL_BASE:
      return scene3dModelBase(out, colour);
    case SCENE3D_MODEL_TREE:
      if (param >= SCENE3D_TREE_FELLED &&
          param < SCENE3D_TREE_FELLED + SCENE3D_FELLED_COUNT) {
        return scene3dGroundFelledModel(out, param - SCENE3D_TREE_FELLED);
      }
      return scene3dModelTree(out, (unsigned)param);
    case SCENE3D_MODEL_MINE:
      return scene3dModelMine(out);
    case SCENE3D_MODEL_SHELL:
      if (param == SCENE3D_SHELL_HOT) return shellHot(out);
      return scene3dModelShell(out);
    case SCENE3D_MODEL_EXPLOSION:
      if (param >= SCENE3D_EXPLOSION_STAGES && param < SCENE3D_BLAST_PARAMS) {
        int which = param / SCENE3D_EXPLOSION_STAGES - 1;
        return scene3dModelBlast(out, which / SCENE3D_BLAST_VARIANTS,
                                 which % SCENE3D_BLAST_VARIANTS,
                                 param % SCENE3D_EXPLOSION_STAGES);
      }
      return scene3dModelExplosion(out, param);
    case SCENE3D_MODEL_PUFF:
      if (param >= SCENE3D_PUFF_DUST &&
          param < SCENE3D_PUFF_DUST + SCENE3D_PUFF_STAGES) {
        return puffDust(out, colour, param - SCENE3D_PUFF_DUST);
      }
      if (param >= SCENE3D_PUFF_SOFT &&
          param < SCENE3D_PUFF_SOFT + SCENE3D_PUFF_STAGES) {
        return puffSoft(out, colour, param - SCENE3D_PUFF_SOFT);
      }
      return scene3dModelPuff(out, colour, param);
    case SCENE3D_MODEL_MUZZLE_FLASH:
      if (param >= SCENE3D_FLASH_FULL &&
          param < SCENE3D_FLASH_FULL + SCENE3D_MUZZLE_FLASH_STAGES) {
        return flashFull(out, param - SCENE3D_FLASH_FULL);
      }
      return scene3dModelMuzzleFlash(out, param);
    case SCENE3D_MODEL_SPLASH:
      if (param >= SCENE3D_SPLASH_FULL &&
          param < SCENE3D_SPLASH_BIG + SCENE3D_EXPLOSION_STAGES) {
        return splashFull(out, param >= SCENE3D_SPLASH_BIG,
                          param % SCENE3D_EXPLOSION_STAGES);
      }
      return scene3dModelSplash(out, param);
    case SCENE3D_MODEL_FLAME:
      if (param >= SCENE3D_FLAME_FULL &&
          param < SCENE3D_FLAME_FULL + SCENE3D_FLAME_STAGES) {
        return flameFull(out, param - SCENE3D_FLAME_FULL);
      }
      return scene3dModelFlame(out, param);
    case SCENE3D_MODEL_DEBRIS:
      if (param >= SCENE3D_LEAVES &&
          param < SCENE3D_LEAVES + SCENE3D_LEAF_PHASES) {
        return leavesFlying(out, colour, param - SCENE3D_LEAVES);
      }
      if (param >= SCENE3D_DEBRIS_STAGES && param < SCENE3D_THROWN_PARAMS) {
        int which = param - SCENE3D_DEBRIS_STAGES;
        return scene3dModelThrown(out, colour,
                                  which / SCENE3D_EXPLOSION_STAGES,
                                  which % SCENE3D_EXPLOSION_STAGES);
      }
      return scene3dModelDebris(out, colour, param);
    case SCENE3D_MODEL_RIPPLE:
      return scene3dModelRipple(out, param);
    case SCENE3D_MODEL_WRECK:
      return scene3dModelWreck(out);
    case SCENE3D_MODEL_SCAFFOLD:
      return scene3dModelScaffold(out, param);
    case SCENE3D_MODEL_SPARKS:
      if (param >= SCENE3D_EMBERS &&
          param < SCENE3D_EMBERS + SCENE3D_EMBER_PHASES) {
        return embersRising(out, param - SCENE3D_EMBERS);
      }
      return scene3dModelSparks(out, param);
    case SCENE3D_MODEL_AERIAL:
      return scene3dModelAerial(out, colour, param);
    case SCENE3D_MODEL_BIRD:
      return scene3dModelBird(out, param);
    default:
      return false;
  }
}
