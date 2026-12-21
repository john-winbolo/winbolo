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
#include <stdlib.h>
#include <string.h>

#include "scene3d_camera.h"
#include "scene3d_ground.h"
#include "scene3d_mesh.h"
#include "scene3d_palette.h"

#define PI_F 3.14159265359f

static const uint8_t kGrey[4] = { 128, 128, 128, 255 };

/* The palette's colours (scene3d_palette.h) the effects are built in, each
 * with an alpha of 255: the palette scene3dModelSetPalette last gave, the
 * built-in one before that. */
static uint8_t gFxColour[SCENE3D_PAL_COLOURS][4];
static bool gFxReady = false;

void scene3dModelSetPalette(const Scene3dPalette *palette) {
  const Scene3dPalette *use = palette != NULL ? palette : &kScene3dPaletteBuiltIn;
  int i;
  for (i = 0; i < SCENE3D_PAL_COLOURS; i++) {
    memcpy(gFxColour[i], use->colour[i], 3);
    gFxColour[i][3] = 255;
  }
  gFxReady = true;
}

static const uint8_t *fxColour(int i) {
  if (!gFxReady) scene3dModelSetPalette(NULL);
  return gFxColour[i];
}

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

/* Marks every vertex from firstVert on as the turret's, turning about
 * (pivotX, pivotZ) to where the tank aims, with the gun parts
 * (SCENE3D_TURRET_MARK). Each keeps its own material and colour. */
static void setTurretFrom(Scene3dMesh *m, uint32_t firstVert, float pivotX,
                          float pivotZ) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) {
    scene3dVertexMarkTurret(&m->verts[i], pivotX, pivotZ);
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
  /* The turret turns about the middle of its foot, front to back. */
  const float turretMiddle = (turret[0][0] + turret[3][0]) * 0.5f;
  uint32_t first, turretFirst;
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
  /* The turret, its hatch, the mantlet and the barrel turn to where the tank
     aims. */
  turretFirst = out->vertCount;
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
  if (ok) setTurretFrom(out, turretFirst, 0.0f, turretMiddle);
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

/* ---- the fuller tank of the miniature look ----
 *
 * The same vehicle as tankAt, in the same box and with the same fixed points
 * (the muzzle, the aerial's foot, the exhausts, the deck the smoke rises
 * from), built from bevelled plates, round wheels and a profiled track. Big
 * painted faces are cut into a grid so that a camouflage of darker and paler
 * patches of the team colour can be laid on them by vertex colour; round
 * parts are lit smoothly round their axis, which their vertices' tags allow
 * (SCENE3D_TAG_NONE). */

/* The paint of a part: three shades, one for each patch of camouflage, and
 * whether the part takes the patches at all. lift is taken off a point's
 * height before the patches are worked out, so the tank on a boat wears
 * the same pattern as on land. */
typedef struct TankCoat {
  uint8_t shade[3][4];
  bool    camo;
  float   lift;
} TankCoat;

/* Everything a fuller tank is painted with. */
typedef struct TankPaint {
  TankCoat hull;  /* hull and turret, camouflaged */
  TankCoat guard; /* the track guards and the boxes on them, a paler coat */
  uint8_t  team[4];
  uint8_t  dark[4];      /* the team colour in shadow: drums, launchers */
  uint8_t  low[4];       /* the lower hull between the tracks: dust */
  uint8_t  steel[4];     /* bare metal: rims, rings, tools, hooks */
  uint8_t  darkSteel[4]; /* blackened metal: mounts, the roof gun */
  uint8_t  rubber[4];
  uint8_t  dust[4];      /* the dish of a road wheel */
  uint8_t  recess[4];    /* the dark inside of a grille or a port */
  uint8_t  track[4];
  uint8_t  trackIn[4];   /* the inside of the track and its groove */
  uint8_t  glass[4];
  uint8_t  lens[4];
  uint8_t  red[4];
  uint8_t  amber[4];
  uint8_t  wood[4];
  uint8_t  canvas[4];
  uint8_t  gun[4];
  uint8_t  muffler[4];
  float    lift;
  bool     burnt; /* the wreck: no glass, no lights, no tyres */
} TankPaint;

#define FT_CELL       0.090f /* the most a camouflaged face's cell spans */
#define FT_TRACK_IN   0.178f /* the track's edges, either side */
#define FT_TRACK_OUT  0.308f
#define FT_TRACK_T    0.016f /* how thick the track is */
#define FT_WHEEL_R    0.050f
#define FT_WHEELS     6
#define FT_HULL_HALF  0.250f /* the upper hull's sides */
#define FT_TURRET_Z   (-0.020f) /* how far back the turret's middle is */
#define FT_GUN_BACK   (-0.07f) /* the breech end of the barrel, inside the
                                  turret so that the barrel can slide back */

static void coatSet(TankCoat *c, const uint8_t mid[4], const uint8_t dark[4],
                    const uint8_t pale[4], bool camo, float lift) {
  memcpy(c->shade[0], dark, 4);
  memcpy(c->shade[1], mid, 4);
  memcpy(c->shade[2], pale, 4);
  c->camo = camo;
  c->lift = lift;
}

static float ftHash(int x, int y, int z) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u +
               (uint32_t)z * 2246822519u + 3266489917u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return (float)(h & 0xFFFFu) / 65535.0f;
}

static float ftSmooth(float t) { return t * t * (3.0f - 2.0f * t); }

/* Value noise 0..1 with a whole-number lattice. */
static float ftNoise(float x, float y, float z) {
  float fx = floorf(x), fy = floorf(y), fz = floorf(z);
  int ix = (int)fx, iy = (int)fy, iz = (int)fz;
  float tx = ftSmooth(x - fx), ty = ftSmooth(y - fy), tz = ftSmooth(z - fz);
  float c[2][2];
  int a, b;
  for (a = 0; a < 2; a++) {
    for (b = 0; b < 2; b++) {
      float v0 = ftHash(ix, iy + a, iz + b), v1 = ftHash(ix + 1, iy + a, iz + b);
      c[a][b] = v0 + (v1 - v0) * tx;
    }
  }
  return (c[0][0] + (c[1][0] - c[0][0]) * ty) +
         ((c[0][1] + (c[1][1] - c[0][1]) * ty) -
          (c[0][0] + (c[1][0] - c[0][0]) * ty)) * tz;
}

/* The shade of a coat at a point: the camouflage's patches are where a slow
 * noise runs low (dark) or high (pale). */
static const uint8_t *coatAt(const TankCoat *c, const float p[3]) {
  float x, y, z, n;
  if (!c->camo) return c->shade[1];
  x = p[0] * 6.5f + 3.1f;
  y = (p[1] - c->lift) * 6.5f + 7.7f;
  z = p[2] * 6.5f + 1.3f;
  n = 0.68f * ftNoise(x, y, z) + 0.32f * ftNoise(x * 2.3f, y * 2.3f, z * 2.3f);
  return n < 0.45f ? c->shade[0] : n > 0.62f ? c->shade[2] : c->shade[1];
}

static void ftSub(float out[3], const float a[3], const float b[3]) {
  out[0] = a[0] - b[0];
  out[1] = a[1] - b[1];
  out[2] = a[2] - b[2];
}

static void ftCross(float out[3], const float a[3], const float b[3]) {
  out[0] = a[1] * b[2] - a[2] * b[1];
  out[1] = a[2] * b[0] - a[0] * b[2];
  out[2] = a[0] * b[1] - a[1] * b[0];
}

static float ftDot(const float a[3], const float b[3]) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static float ftLength(const float a[3]) { return sqrtf(ftDot(a, a)); }

static void ftNormalise(float a[3]) {
  float l = ftLength(a);
  if (l > 1e-9f) {
    a[0] /= l;
    a[1] /= l;
    a[2] /= l;
  }
}

/* One vertex; room must have been made. */
static void ftVert(Scene3dMesh *out, const float p[3], const float n[3],
                   const uint8_t rgba[4], float material, float carried) {
  Scene3dVertex *v = &out->verts[out->vertCount++];
  memcpy(v->pos, p, sizeof v->pos);
  memcpy(v->normal, n, sizeof v->normal);
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  v->tag[0] = material;
  v->tag[1] = carried;
  memcpy(v->rgba, rgba, 4);
}

static int ftCells(float length) {
  int n = (int)ceilf(length / FT_CELL - 0.25f);
  return n < 1 ? 1 : n > 9 ? 9 : n;
}

/* A flat quad p0 p1 p2 p3 (in order round it, either way) facing away from
 * `inside`, cut into cells where its coat is camouflaged. */
static bool ftFace(Scene3dMesh *out, const float p0[3], const float p1[3],
                   const float p2[3], const float p3[3], const float inside[3],
                   const TankCoat *coat) {
  const float *q[4];
  float d1[3], d2[3], n[3], to[3], e[3];
  int nu = 1, nv = 1, i, j;
  uint32_t first;
  q[0] = p0;
  q[1] = p1;
  q[2] = p2;
  q[3] = p3;
  ftSub(d1, p2, p0);
  ftSub(d2, p3, p1);
  ftCross(n, d1, d2);
  if (ftLength(n) < 1e-12f) return true;
  ftNormalise(n);
  ftSub(to, p0, inside);
  if (ftDot(n, to) < 0.0f) {
    q[1] = p3;
    q[3] = p1;
    n[0] = -n[0];
    n[1] = -n[1];
    n[2] = -n[2];
  }
  if (coat->camo) {
    ftSub(e, q[1], q[0]);
    nu = ftCells(ftLength(e));
    ftSub(e, q[3], q[0]);
    nv = ftCells(ftLength(e));
  }
  if (!scene3dMeshReserve(out, (uint32_t)((nu + 1) * (nv + 1)),
                          (uint32_t)(nu * nv * 6))) {
    return false;
  }
  first = out->vertCount;
  for (j = 0; j <= nv; j++) {
    float v = (float)j / (float)nv;
    for (i = 0; i <= nu; i++) {
      float u = (float)i / (float)nu, p[3];
      int c;
      for (c = 0; c < 3; c++) {
        float a = q[0][c] + (q[1][c] - q[0][c]) * u;
        float b = q[3][c] + (q[2][c] - q[3][c]) * u;
        p[c] = a + (b - a) * v;
      }
      ftVert(out, p, n, coatAt(coat, p), SCENE3D_TAG_NONE, 0.0f);
    }
  }
  for (j = 0; j < nv; j++) {
    for (i = 0; i < nu; i++) {
      uint32_t a = first + (uint32_t)(j * (nu + 1) + i);
      uint32_t b = a + 1u, d = a + (uint32_t)(nu + 1), c = d + 1u;
      out->indices[out->indexCount++] = a;
      out->indices[out->indexCount++] = b;
      out->indices[out->indexCount++] = c;
      out->indices[out->indexCount++] = a;
      out->indices[out->indexCount++] = c;
      out->indices[out->indexCount++] = d;
    }
  }
  return true;
}

/* A flat triangle facing away from `inside`, each corner in its coat's shade
 * there. */
static bool ftTri(Scene3dMesh *out, const float p0[3], const float p1[3],
                  const float p2[3], const float inside[3],
                  const TankCoat *coat) {
  float e1[3], e2[3], n[3], to[3];
  const float *b = p1, *c = p2;
  ftSub(e1, p1, p0);
  ftSub(e2, p2, p0);
  ftCross(n, e1, e2);
  if (ftLength(n) < 1e-12f) return true;
  ftNormalise(n);
  ftSub(to, p0, inside);
  if (ftDot(n, to) < 0.0f) {
    b = p2;
    c = p1;
    n[0] = -n[0];
    n[1] = -n[1];
    n[2] = -n[2];
  }
  if (!scene3dMeshReserve(out, 3, 3)) return false;
  out->indices[out->indexCount++] = out->vertCount;
  ftVert(out, p0, n, coatAt(coat, p0), SCENE3D_TAG_NONE, 0.0f);
  out->indices[out->indexCount++] = out->vertCount;
  ftVert(out, b, n, coatAt(coat, b), SCENE3D_TAG_NONE, 0.0f);
  out->indices[out->indexCount++] = out->vertCount;
  ftVert(out, c, n, coatAt(coat, c), SCENE3D_TAG_NONE, 0.0f);
  return true;
}

/* A flat convex outline closed by a fan from its middle, facing away from
 * `inside`, in rings where the coat is camouflaged. */
static bool ftCap(Scene3dMesh *out, const float (*ring)[3], int n,
                  const float inside[3], const TankCoat *coat) {
  float mid[3] = { 0.0f, 0.0f, 0.0f }, reach = 0.0f;
  int i, k, levels = 1;
  bool ok = true;
  for (i = 0; i < n; i++) {
    mid[0] += ring[i][0] / (float)n;
    mid[1] += ring[i][1] / (float)n;
    mid[2] += ring[i][2] / (float)n;
  }
  for (i = 0; i < n; i++) {
    float d[3];
    ftSub(d, ring[i], mid);
    if (ftLength(d) > reach) reach = ftLength(d);
  }
  if (coat->camo) levels = ftCells(reach);
  if (levels == 1) {
    for (i = 1; i + 1 < n && ok; i++) {
      ok = ftTri(out, ring[0], ring[i], ring[i + 1], inside, coat);
    }
    return ok;
  }
  for (i = 0; i < n && ok; i++) {
    const float *a = ring[i], *b = ring[(i + 1) % n];
    for (k = 0; k < levels && ok; k++) {
      float t0 = (float)k / (float)levels, t1 = (float)(k + 1) / (float)levels;
      float a0[3], b0[3], a1[3], b1[3];
      int c;
      for (c = 0; c < 3; c++) {
        a0[c] = mid[c] + (a[c] - mid[c]) * t0;
        b0[c] = mid[c] + (b[c] - mid[c]) * t0;
        a1[c] = mid[c] + (a[c] - mid[c]) * t1;
        b1[c] = mid[c] + (b[c] - mid[c]) * t1;
      }
      ok = k == 0 ? ftTri(out, mid, a1, b1, inside, coat)
                  : ftFace(out, a0, b0, b1, a1, inside, coat);
    }
  }
  return ok;
}

/* A point of an outline (u, v) at `a` along an axis: (z, y) for X, (x, z)
 * for Y and (x, y) for Z. */
static void ftAt(int axis, float u, float v, float a, float out[3]) {
  if (axis == SCENE3D_AXIS_X) {
    out[0] = a;
    out[1] = v;
    out[2] = u;
  } else if (axis == SCENE3D_AXIS_Y) {
    out[0] = u;
    out[1] = a;
    out[2] = v;
  } else {
    out[0] = u;
    out[1] = v;
    out[2] = a;
  }
}

/* A convex outline moved in by d on every side, as its edges would be. */
static void ftInset(const float (*in)[2], int n, float d, float (*out)[2]) {
  float area = 0.0f, turn;
  int i;
  for (i = 0; i < n; i++) {
    int j = (i + 1) % n;
    area += in[i][0] * in[j][1] - in[j][0] * in[i][1];
  }
  turn = area > 0.0f ? 1.0f : -1.0f;
  for (i = 0; i < n; i++) {
    const float *pa = in[(i + n - 1) % n], *pb = in[i], *pc = in[(i + 1) % n];
    float e1u = pb[0] - pa[0], e1v = pb[1] - pa[1];
    float e2u = pc[0] - pb[0], e2v = pc[1] - pb[1];
    float l1 = sqrtf(e1u * e1u + e1v * e1v), l2 = sqrtf(e2u * e2u + e2v * e2v);
    float n1u, n1v, n2u, n2v, k;
    if (l1 < 1e-9f || l2 < 1e-9f) {
      out[i][0] = pb[0];
      out[i][1] = pb[1];
      continue;
    }
    /* Inward normals of the two edges. */
    n1u = -e1v / l1 * turn;
    n1v = e1u / l1 * turn;
    n2u = -e2v / l2 * turn;
    n2v = e2u / l2 * turn;
    k = 1.0f + n1u * n2u + n1v * n2v;
    if (k < 0.2f) k = 0.2f;
    out[i][0] = pb[0] + (n1u + n2u) * d / k;
    out[i][1] = pb[1] + (n1v + n2v) * d / k;
  }
}

/* A convex outline pushed along an axis through rings: ring k is the outline
 * moved in by rings[k][0] at rings[k][1] along the axis. Sides join each ring
 * to the next, and caps (SCENE3D_CAP_*) says which of the first and last
 * rings are closed. */
static bool ftPrism(Scene3dMesh *out, int axis, const float (*outline)[2],
                    int n, const float (*rings)[2], int ringCount,
                    const TankCoat *coat, unsigned caps) {
  float at[6][SCENE3D_MAX_RING][3], in2[SCENE3D_MAX_RING][2];
  float inside[3], mu = 0.0f, mv = 0.0f;
  bool ok = true;
  int i, k;
  if (n > SCENE3D_MAX_RING || ringCount > 6 || ringCount < 2) return false;
  for (i = 0; i < n; i++) {
    mu += outline[i][0] / (float)n;
    mv += outline[i][1] / (float)n;
  }
  ftAt(axis, mu, mv, (rings[0][1] + rings[ringCount - 1][1]) * 0.5f, inside);
  for (k = 0; k < ringCount; k++) {
    ftInset(outline, n, rings[k][0], in2);
    for (i = 0; i < n; i++) {
      ftAt(axis, in2[i][0], in2[i][1], rings[k][1], at[k][i]);
    }
  }
  for (k = 0; k + 1 < ringCount && ok; k++) {
    for (i = 0; i < n && ok; i++) {
      int j = (i + 1) % n;
      ok = ftFace(out, at[k][i], at[k][j], at[k + 1][j], at[k + 1][i], inside,
                  coat);
    }
  }
  if (ok && (caps & SCENE3D_CAP_START)) {
    ok = ftCap(out, (const float (*)[3])at[0], n, inside, coat);
  }
  if (ok && (caps & SCENE3D_CAP_END)) {
    ok = ftCap(out, (const float (*)[3])at[ringCount - 1], n, inside, coat);
  }
  return ok;
}

/* The same with a bevel of b0 round the low end and b1 round the high end. */
static bool ftSlab(Scene3dMesh *out, int axis, const float (*outline)[2],
                   int n, float a0, float a1, float b0, float b1,
                   const TankCoat *coat, unsigned caps) {
  float rings[4][2];
  int count = 0;
  if (b0 > 0.0f) {
    rings[count][0] = b0;
    rings[count++][1] = a0;
  }
  rings[count][0] = 0.0f;
  rings[count++][1] = a0 + b0;
  rings[count][0] = 0.0f;
  rings[count++][1] = a1 - b1;
  if (b1 > 0.0f) {
    rings[count][0] = b1;
    rings[count++][1] = a1;
  }
  return ftPrism(out, axis, outline, n, (const float (*)[2])rings, count, coat,
                 caps);
}

/* A box with every edge cut back by b, its foot left open: it stands on
 * something. */
static bool ftBox(Scene3dMesh *out, float x0, float y0, float z0, float x1,
                  float y1, float z1, float b, const TankCoat *coat) {
  float plan[8][2];
  if (b <= 0.0f) {
    float lo[3], hi[3];
    lo[0] = x0;
    lo[1] = y0;
    lo[2] = z0;
    hi[0] = x1;
    hi[1] = y1;
    hi[2] = z1;
    if (!coat->camo) {
      return scene3dMeshAddBox(out, lo, hi, coat->shade[1],
                               SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
    }
    plan[0][0] = x0;
    plan[0][1] = z0;
    plan[1][0] = x1;
    plan[1][1] = z0;
    plan[2][0] = x1;
    plan[2][1] = z1;
    plan[3][0] = x0;
    plan[3][1] = z1;
    return ftSlab(out, SCENE3D_AXIS_Y, (const float (*)[2])plan, 4, y0, y1,
                  0.0f, 0.0f, coat, SCENE3D_CAP_END);
  }
  plan[0][0] = x0 + b;
  plan[0][1] = z0;
  plan[1][0] = x1 - b;
  plan[1][1] = z0;
  plan[2][0] = x1;
  plan[2][1] = z0 + b;
  plan[3][0] = x1;
  plan[3][1] = z1 - b;
  plan[4][0] = x1 - b;
  plan[4][1] = z1;
  plan[5][0] = x0 + b;
  plan[5][1] = z1;
  plan[6][0] = x0;
  plan[6][1] = z1 - b;
  plan[7][0] = x0;
  plan[7][1] = z0 + b;
  return ftSlab(out, SCENE3D_AXIS_Y, (const float (*)[2])plan, 8, y0, y1, 0.0f,
                b, coat, SCENE3D_CAP_END);
}

/* A plain-coloured coat. */
static TankCoat ftPlain(const uint8_t rgba[4]) {
  TankCoat c;
  coatSet(&c, rgba, rgba, rgba, false, 0.0f);
  return c;
}

static bool ftBoxIn(Scene3dMesh *out, float x0, float y0, float z0, float x1,
                    float y1, float z1, float b, const uint8_t rgba[4]) {
  TankCoat c = ftPlain(rgba);
  float lo[3], hi[3];
  if (b >= 0.004f) return ftBox(out, x0, y0, z0, x1, y1, z1, b, &c);
  /* A bevel too small to see: a plain box, closed all round. */
  lo[0] = x0;
  lo[1] = y0;
  lo[2] = z0;
  hi[0] = x1;
  hi[1] = y1;
  hi[2] = z1;
  return scene3dMeshAddBox(out, lo, hi, rgba, SCENE3D_FACE_ALL);
}

/* A solid turned round an axis from `from` along `dir`: profile is (t, r)
 * pairs, t along the axis and r out from it. Each band of the profile is lit
 * smoothly round the axis and flat along it, so a flat end stays flat. Every
 * vertex names `material` in its tag and carries `carried`. */
static bool ftLathe(Scene3dMesh *out, const float from[3], const float dir[3],
                    const float (*profile)[2], int count, int sides,
                    float turn, const uint8_t rgba[4], float material,
                    float carried) {
  float d[3], side[3], up[3];
  int k, s;
  memcpy(d, dir, sizeof d);
  ftNormalise(d);
  if (fabsf(d[1]) < 0.9f) {
    float y[3] = { 0.0f, 1.0f, 0.0f };
    ftCross(side, y, d);
  } else {
    float x[3] = { 1.0f, 0.0f, 0.0f };
    ftCross(side, d, x);
  }
  ftNormalise(side);
  ftCross(up, d, side);
  for (k = 0; k + 1 < count; k++) {
    float dt = profile[k + 1][0] - profile[k][0];
    float dr = profile[k + 1][1] - profile[k][1];
    float len = sqrtf(dt * dt + dr * dr), na, nr;
    uint32_t first;
    bool flip = false;
    if (len < 1e-7f) continue;
    na = -dr / len;
    nr = dt / len;
    if (!scene3dMeshReserve(out, (uint32_t)(2 * (sides + 1)),
                            (uint32_t)(sides * 6))) {
      return false;
    }
    first = out->vertCount;
    for (s = 0; s <= sides; s++) {
      float a = turn + 2.0f * PI_F * (float)s / (float)sides;
      float rad[3], n[3], p[3];
      int c, r;
      for (c = 0; c < 3; c++) {
        rad[c] = side[c] * cosf(a) + up[c] * sinf(a);
        n[c] = rad[c] * nr + d[c] * na;
      }
      for (r = 0; r < 2; r++) {
        for (c = 0; c < 3; c++) {
          p[c] = from[c] + d[c] * profile[k + r][0] + rad[c] * profile[k + r][1];
        }
        ftVert(out, p, n, rgba, material, carried);
      }
    }
    /* Each quad is a0 a1 round the ring at k and b1 b0 back round the ring
       at k + 1: the triangles a0 a1 b1 and a0 b1 b0, the first of which is
       not there where the ring at k is a point and the second where the ring
       at k + 1 is. Which way round they go is found from the first quad. */
    {
      const float *a0 = out->verts[first].pos, *a1 = out->verts[first + 2].pos;
      const float *b0 = out->verts[first + 1].pos, *b1 = out->verts[first + 3].pos;
      float e1[3], e2[3], fn[3];
      if (profile[k][1] > 1e-6f) {
        ftSub(e1, a1, a0);
        ftSub(e2, b1, a0);
      } else {
        ftSub(e1, b1, a0);
        ftSub(e2, b0, a0);
      }
      ftCross(fn, e1, e2);
      flip = ftDot(fn, out->verts[first].normal) < 0.0f;
    }
    for (s = 0; s < sides; s++) {
      uint32_t a0 = first + (uint32_t)(s * 2), b0 = a0 + 1u;
      uint32_t a1 = a0 + 2u, b1 = a0 + 3u;
      if (profile[k][1] > 1e-6f) {
        out->indices[out->indexCount++] = a0;
        out->indices[out->indexCount++] = flip ? b1 : a1;
        out->indices[out->indexCount++] = flip ? a1 : b1;
      }
      if (profile[k + 1][1] > 1e-6f) {
        out->indices[out->indexCount++] = a0;
        out->indices[out->indexCount++] = flip ? b0 : b1;
        out->indices[out->indexCount++] = flip ? b1 : b0;
      }
    }
  }
  return true;
}

static bool ftLatheAt(Scene3dMesh *out, float x, float y, float z, int axis,
                      float way, const float (*profile)[2], int count,
                      int sides, const uint8_t rgba[4]) {
  float from[3], dir[3] = { 0.0f, 0.0f, 0.0f };
  from[0] = x;
  from[1] = y;
  from[2] = z;
  dir[axis] = way;
  return ftLathe(out, from, dir, profile, count, sides, 0.0f, rgba,
                 SCENE3D_MATERIAL_PLAIN, 0.0f);
}

/* A plain cylinder of radius r along an axis from a to a + length, both ends
 * closed. */
static bool ftCylinder(Scene3dMesh *out, float x, float y, float z, int axis,
                       float way, float length, float r, int sides,
                       const uint8_t rgba[4]) {
  float pr[4][2];
  pr[0][0] = 0.0f;
  pr[0][1] = 0.0f;
  pr[1][0] = 0.0f;
  pr[1][1] = r;
  pr[2][0] = length;
  pr[2][1] = r;
  pr[3][0] = length;
  pr[3][1] = 0.0f;
  return ftLatheAt(out, x, y, z, axis, way, (const float (*)[2])pr, 4, sides,
                   rgba);
}

static bool ftRod(Scene3dMesh *out, float x0, float y0, float z0, float x1,
                  float y1, float z1, float half, const uint8_t rgba[4]) {
  float a[3], b[3];
  a[0] = x0;
  a[1] = y0;
  a[2] = z0;
  b[0] = x1;
  b[1] = y1;
  b[2] = z1;
  return addRod(out, a, b, half, rgba);
}

/* A box turned by `pitch` about x and `heading` about y round its own
 * middle, then moved to (x, y, z). */
static bool ftBoxTurned(Scene3dMesh *out, float hx, float hy, float hz,
                        float pitch, float heading, float x, float y, float z,
                        const uint8_t rgba[4]) {
  Scene3dMesh box;
  float lo[3], hi[3], m[16], lean[16];
  bool ok;
  lo[0] = -hx;
  lo[1] = -hy;
  lo[2] = -hz;
  hi[0] = hx;
  hi[1] = hy;
  hi[2] = hz;
  scene3dMeshInit(&box);
  scene3dMatModel(m, x, y, z, heading, 1.0f);
  scene3dModelLeanMatrix(lean, pitch, 0.0f);
  scene3dMatMul(m, m, lean);
  ok = scene3dMeshAddBox(&box, lo, hi, rgba, SCENE3D_FACE_ALL) &&
       scene3dMeshAppend(out, &box, m, NULL);
  scene3dMeshFree(&box);
  return ok;
}

/* The loop the inside of a track runs round, seen from the side as (z, y):
 * tight round the bottoms of the road wheels, the front idler, the drive
 * sprocket at the back and the tops of the return rollers, counter-clockwise
 * with z to the right, so that its bottom runs from front to back as
 * tankAt's track does. */
#define FT_LOOP_MAX 64
static const float kFtIdler[3] = { -0.344f, 0.100f, 0.040f };   /* z, y, r */
static const float kFtSprocket[3] = { 0.341f, 0.106f, 0.044f };
static const float kFtRollerY = 0.128f, kFtRollerR = 0.013f;

static float ftWheelZ(int i) { return -0.270f + 0.108f * (float)i; }

static int ftLoopCompare(const void *a, const void *b) {
  const float *p = (const float *)a, *q = (const float *)b;
  if (p[0] != q[0]) return p[0] < q[0] ? -1 : 1;
  return p[1] < q[1] ? -1 : p[1] > q[1] ? 1 : 0;
}

static float ftTurnOf(const float o[2], const float a[2], const float b[2]) {
  return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
}

static int ftTrackLoop(float (*loop)[2]) {
  static float pts[16 * 20][2];
  float hull[2 * 16 * 20][2];
  float circle[12][3];
  int count = 0, circles = 0, h = 0, i, k, n = 0;
  const int samples = 20;
  for (i = 0; i < FT_WHEELS; i++) {
    circle[circles][0] = ftWheelZ(i);
    circle[circles][1] = FT_TRACK_T + FT_WHEEL_R;
    circle[circles++][2] = FT_WHEEL_R;
  }
  memcpy(circle[circles++], kFtIdler, sizeof circle[0]);
  memcpy(circle[circles++], kFtSprocket, sizeof circle[0]);
  for (i = -1; i <= 1; i++) {
    circle[circles][0] = 0.216f * (float)i;
    circle[circles][1] = kFtRollerY;
    circle[circles++][2] = kFtRollerR;
  }
  for (i = 0; i < circles; i++) {
    for (k = 0; k < samples; k++) {
      float a = 2.0f * PI_F * ((float)k + 0.5f) / (float)samples;
      pts[count][0] = circle[i][0] + circle[i][2] * cosf(a);
      pts[count++][1] = circle[i][1] + circle[i][2] * sinf(a);
    }
  }
  qsort(pts, (size_t)count, sizeof pts[0], ftLoopCompare);
  /* Andrew's monotone chain: the lower run front to back, then the upper
     back to front. */
  for (i = 0; i < count; i++) {
    while (h >= 2 && ftTurnOf(hull[h - 2], hull[h - 1], pts[i]) <= 0.0f) h--;
    memcpy(hull[h++], pts[i], sizeof hull[0]);
  }
  for (i = count - 2, k = h + 1; i >= 0; i--) {
    while (h >= k && ftTurnOf(hull[h - 2], hull[h - 1], pts[i]) <= 0.0f) h--;
    memcpy(hull[h++], pts[i], sizeof hull[0]);
  }
  h--; /* the last is the first again */
  /* Points closer than a few thousandths are one. */
  for (i = 0; i < h && n < FT_LOOP_MAX; i++) {
    if (n > 0) {
      float dz = hull[i][0] - loop[n - 1][0], dy = hull[i][1] - loop[n - 1][1];
      if (dz * dz + dy * dy < 0.008f * 0.008f) continue;
    }
    memcpy(loop[n++], hull[i], sizeof loop[0]);
  }
  /* Start at the front of the bottom run, as tankAt's loop does. */
  {
    float turned[FT_LOOP_MAX][2];
    int start = 0;
    for (i = 0; i < n; i++) {
      if (loop[i][1] < FT_TRACK_T + 0.002f &&
          (loop[start][1] >= FT_TRACK_T + 0.002f || loop[i][0] < loop[start][0])) {
        start = i;
      }
    }
    for (i = 0; i < n; i++) memcpy(turned[i], loop[(start + i) % n], sizeof turned[0]);
    memcpy(loop, turned, sizeof(float) * 2u * (size_t)n);
  }
  return n;
}

/* One track at the side `side` (-1 left, 1 right): a band of links round
 * the loop, its outside two treads either side of a groove, all of
 * SCENE3D_MATERIAL_TRACK carrying how far round the loop each corner is, as
 * addTrack's do, so that the drawer runs the links round it. The distance is
 * taken half way through the band, so the links keep their length round the
 * bends as near as they can. With `flat`, the bottom run alone lies on the
 * ground, as a thrown track does, from the front as far as `flat` reaches
 * back. */
static bool ftTrack(Scene3dMesh *out, float side, float baseY,
                    const TankPaint *paint, float shiftX, float flat) {
  float loop[FT_LOOP_MAX][2], outw[FT_LOOP_MAX][2], at[FT_LOOP_MAX + 1];
  float cz = 0.0f, cy = 0.0f, round = 0.0f, fit;
  float xi = side * FT_TRACK_IN + shiftX, xo = side * FT_TRACK_OUT + shiftX;
  float xa = xi + (xo - xi) * 0.42f, xb = xi + (xo - xi) * 0.58f;
  const float groove = FT_TRACK_T * 0.45f;
  int n, i, segs;
  bool ok = true;

  if (flat > 0.0f) {
    /* The bottom run, straight, lying on the ground. */
    n = 0;
    for (i = 0; i <= 10; i++) {
      loop[n][0] = -0.40f + (flat + 0.40f) * (float)i / 10.0f;
      loop[n++][1] = FT_TRACK_T;
    }
    segs = n - 1;
  } else {
    n = ftTrackLoop(loop);
    segs = n;
  }
  for (i = 0; i < n; i++) {
    cz += loop[i][0] / (float)n;
    cy += loop[i][1] / (float)n;
  }
  for (i = 0; i < n; i++) {
    /* Out from the loop: the two edges' outward normals added. */
    int a = (i + n - 1) % n, b = (i + 1) % n;
    float o[2] = { 0.0f, -1.0f }, l;
    if (flat <= 0.0f) {
      float e1z = loop[i][0] - loop[a][0], e1y = loop[i][1] - loop[a][1];
      float e2z = loop[b][0] - loop[i][0], e2y = loop[b][1] - loop[i][1];
      float l1 = sqrtf(e1z * e1z + e1y * e1y), l2 = sqrtf(e2z * e2z + e2y * e2y);
      o[1] = 0.0f;
      if (l1 > 1e-7f) {
        o[0] += e1y / l1;
        o[1] -= e1z / l1;
      }
      if (l2 > 1e-7f) {
        o[0] += e2y / l2;
        o[1] -= e2z / l2;
      }
    }
    l = sqrtf(o[0] * o[0] + o[1] * o[1]);
    if (l < 1e-7f) {
      o[0] = 0.0f;
      o[1] = -1.0f;
      l = 1.0f;
    }
    outw[i][0] = o[0] / l;
    outw[i][1] = o[1] / l;
  }
  for (i = 0; i < segs; i++) {
    int j = (i + 1) % n;
    float mz0 = loop[i][0] + outw[i][0] * FT_TRACK_T * 0.5f;
    float my0 = loop[i][1] + outw[i][1] * FT_TRACK_T * 0.5f;
    float mz1 = loop[j][0] + outw[j][0] * FT_TRACK_T * 0.5f;
    float my1 = loop[j][1] + outw[j][1] * FT_TRACK_T * 0.5f;
    at[i] = round;
    round += sqrtf((mz1 - mz0) * (mz1 - mz0) + (my1 - my0) * (my1 - my0));
  }
  at[segs] = round;
  /* A whole number of links round the loop, so the last meets the first. */
  fit = flat > 0.0f ? 1.0f
                    : floorf(round * 12.0f + 0.5f) / (round * 12.0f);
  for (i = 0; i <= segs; i++) at[i] *= fit;

  for (i = 0; i < segs && ok; i++) {
    int j = (i + 1) % n;
    float pi[3], pj[3], qi[3], qj[3], gi[3], gj[3];
    float p0[3], p1[3], p2[3], p3[3], inside[3], away[3];
    float y0 = baseY;
    /* The inner face's and outer face's (z, y) at i and j, and the groove's
       floor. */
    pi[0] = loop[i][0];
    pi[1] = loop[i][1] + y0;
    pj[0] = loop[j][0];
    pj[1] = loop[j][1] + y0;
    qi[0] = loop[i][0] + outw[i][0] * FT_TRACK_T;
    qi[1] = loop[i][1] + outw[i][1] * FT_TRACK_T + y0;
    qj[0] = loop[j][0] + outw[j][0] * FT_TRACK_T;
    qj[1] = loop[j][1] + outw[j][1] * FT_TRACK_T + y0;
    gi[0] = loop[i][0] + outw[i][0] * (FT_TRACK_T - groove);
    gi[1] = loop[i][1] + outw[i][1] * (FT_TRACK_T - groove) + y0;
    gj[0] = loop[j][0] + outw[j][0] * (FT_TRACK_T - groove);
    gj[1] = loop[j][1] + outw[j][1] * (FT_TRACK_T - groove) + y0;
    inside[0] = (xi + xo) * 0.5f;
    inside[1] = cy + y0;
    inside[2] = cz;
    if (flat > 0.0f) inside[1] = y0 + 1.0f;
#define FT_P(dst, x, zy) \
  ((dst)[0] = (x), (dst)[1] = (zy)[1], (dst)[2] = (zy)[0])
    /* The two treads and the groove between them. */
    FT_P(p0, xi, qi);
    FT_P(p1, xi, qj);
    FT_P(p2, xa, qj);
    FT_P(p3, xa, qi);
    ok = addTrackQuad(out, p0, p1, p2, p3, inside, at[i], at[i + 1],
                      paint->track);
    FT_P(p0, xb, qi);
    FT_P(p1, xb, qj);
    FT_P(p2, xo, qj);
    FT_P(p3, xo, qi);
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, inside, at[i], at[i + 1],
                            paint->track);
    FT_P(p0, xa, gi);
    FT_P(p1, xa, gj);
    FT_P(p2, xb, gj);
    FT_P(p3, xb, gi);
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, inside, at[i], at[i + 1],
                            paint->trackIn);
    /* The groove's walls, each facing into the groove. */
    away[1] = inside[1];
    away[2] = inside[2];
    FT_P(p0, xa, qi);
    FT_P(p1, xa, qj);
    FT_P(p2, xa, gj);
    FT_P(p3, xa, gi);
    away[0] = xa - (xb - xa) * 4.0f;
    away[1] = (qi[1] + gi[1]) * 0.5f;
    away[2] = (qi[0] + gi[0]) * 0.5f;
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, away, at[i], at[i + 1],
                            paint->trackIn);
    FT_P(p0, xb, qi);
    FT_P(p1, xb, qj);
    FT_P(p2, xb, gj);
    FT_P(p3, xb, gi);
    away[0] = xb + (xb - xa) * 4.0f;
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, away, at[i], at[i + 1],
                            paint->trackIn);
    /* The inside, against the wheels: it faces the loop's middle. */
    FT_P(p0, xi, pi);
    FT_P(p1, xi, pj);
    FT_P(p2, xo, pj);
    FT_P(p3, xo, pi);
    away[0] = (xi + xo) * 0.5f;
    away[1] = pi[1] + outw[i][1] * 2.0f;
    away[2] = pi[0] + outw[i][0] * 2.0f;
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, away, at[i], at[i + 1],
                            paint->trackIn);
    /* The two edges, where the links show their ends. */
    FT_P(p0, xo, pi);
    FT_P(p1, xo, pj);
    FT_P(p2, xo, qj);
    FT_P(p3, xo, qi);
    away[0] = xo - side * 1.0f;
    away[1] = (pi[1] + qi[1]) * 0.5f;
    away[2] = (pi[0] + qi[0]) * 0.5f;
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, away, at[i], at[i + 1],
                            paint->track);
    FT_P(p0, xi, pi);
    FT_P(p1, xi, pj);
    FT_P(p2, xi, qj);
    FT_P(p3, xi, qi);
    away[0] = xi + side * 1.0f;
    ok = ok && addTrackQuad(out, p0, p1, p2, p3, away, at[i], at[i + 1],
                            paint->track);
#undef FT_P
  }
  if (flat > 0.0f) {
    /* Two loose ends: the front and back of the strip, closed. */
    float e[4][3];
    float in2[3];
    int end;
    for (end = 0; end < 2 && ok; end++) {
      int k = end == 0 ? 0 : segs;
      float z = loop[k][0];
      e[0][0] = xi;
      e[0][1] = baseY + loop[k][1];
      e[0][2] = z;
      e[1][0] = xo;
      e[1][1] = e[0][1];
      e[1][2] = z;
      e[2][0] = xo;
      e[2][1] = baseY + loop[k][1] - FT_TRACK_T;
      e[2][2] = z;
      e[3][0] = xi;
      e[3][1] = e[2][1];
      e[3][2] = z;
      in2[0] = (xi + xo) * 0.5f;
      in2[1] = e[0][1];
      in2[2] = end == 0 ? z + 1.0f : z - 1.0f;
      {
        TankCoat c = ftPlain(paint->track);
        ok = ftFace(out, e[0], e[1], e[2], e[3], in2, &c);
      }
    }
  }
  return ok;
}

/* A road wheel, or with `idler` the steel idler, on its axle at (z, y) on
 * the side `side`, from the inner face at |x| = xIn out to xOut. */
static bool ftWheel(Scene3dMesh *out, float side, float z, float y, float r,
                    float xIn, float xOut, bool idler, const TankPaint *paint) {
  const int sides = 11;
  float w = xOut - xIn, tyre[4][2], rim[3][2], hub[4][2];
  bool ok;
  tyre[0][0] = 0.0f;
  tyre[0][1] = 0.0f;
  tyre[1][0] = 0.0f;
  tyre[1][1] = r;
  tyre[2][0] = w - 0.007f;
  tyre[2][1] = r;
  tyre[3][0] = w;
  tyre[3][1] = r * 0.88f;
  /* The rim's lip and the dish sunk inside it. */
  rim[0][0] = w;
  rim[0][1] = r * 0.88f;
  rim[1][0] = w;
  rim[1][1] = r * 0.74f;
  rim[2][0] = w - 0.007f;
  rim[2][1] = r * 0.64f;
  hub[0][0] = w - 0.007f;
  hub[0][1] = r * 0.64f;
  hub[1][0] = w - 0.007f;
  hub[1][1] = r * 0.30f;
  hub[2][0] = w + 0.003f;
  hub[2][1] = r * 0.22f;
  hub[3][0] = w + 0.004f;
  hub[3][1] = 0.0f;
  {
    float from[3], dir[3];
    const uint8_t *tyreCol = idler || paint->burnt ? paint->steel : paint->rubber;
    from[0] = side * xIn;
    from[1] = y;
    from[2] = z;
    dir[0] = side;
    dir[1] = 0.0f;
    dir[2] = 0.0f;
    ok = ftLathe(out, from, dir, (const float (*)[2])tyre, 4, sides, 0.0f,
                 tyreCol, SCENE3D_MATERIAL_PLAIN, 0.0f) &&
         ftLathe(out, from, dir, (const float (*)[2])rim, 3, sides, 0.0f,
                 paint->steel, SCENE3D_MATERIAL_PLAIN, 0.0f);
    /* The dish in the hull's paint gone dusty; the idler's in steel. */
    ok = ok && ftLathe(out, from, dir, (const float (*)[2])hub, 2, sides, 0.0f,
                       idler ? paint->steel : paint->dust,
                       SCENE3D_MATERIAL_PLAIN, 0.0f);
    ok = ok && ftLathe(out, from, dir, (const float (*)[2])hub + 1, 3, 7, 0.0f,
                       paint->darkSteel, SCENE3D_MATERIAL_PLAIN, 0.0f);
  }
  return ok;
}

/* The drive sprocket at the back of the side `side`: a drum, a ring of teeth
 * at its outer end that stop inside the track, and a hub. */
static bool ftSprocket(Scene3dMesh *out, float side, float baseY,
                       const TankPaint *paint) {
  const float z = kFtSprocket[0], y = kFtSprocket[1] + baseY;
  const float r = kFtSprocket[2];
  const int teeth = 9;
  float drum[4][2], ring[4][2], from[3], dir[3];
  bool ok;
  int k;
  drum[0][0] = 0.0f;
  drum[0][1] = 0.0f;
  drum[1][0] = 0.0f;
  drum[1][1] = r * 0.55f;
  drum[2][0] = 0.105f;
  drum[2][1] = r * 0.55f;
  drum[3][0] = 0.112f;
  drum[3][1] = 0.0f;
  ring[0][0] = 0.072f;
  ring[0][1] = 0.0f;
  ring[1][0] = 0.072f;
  ring[1][1] = r * 0.76f;
  ring[2][0] = 0.094f;
  ring[2][1] = r * 0.76f;
  ring[3][0] = 0.094f;
  ring[3][1] = 0.0f;
  from[0] = side * 0.186f;
  from[1] = y;
  from[2] = z;
  dir[0] = side;
  dir[1] = 0.0f;
  dir[2] = 0.0f;
  ok = ftLathe(out, from, dir, (const float (*)[2])drum, 4, 10, 0.0f,
               paint->darkSteel, SCENE3D_MATERIAL_PLAIN, 0.0f) &&
       ftLathe(out, from, dir, (const float (*)[2])ring, 4, 14, 0.0f,
               paint->steel, SCENE3D_MATERIAL_PLAIN, 0.0f);
  for (k = 0; k < teeth && ok; k++) {
    float a = 2.0f * PI_F * (float)k / (float)teeth + 0.2f;
    float ca = cosf(a), sa = sinf(a);
    float tooth[4][2];
    const float r0 = r * 0.70f, r1 = r * 0.96f, w0 = 0.0085f, w1 = 0.0035f;
    TankCoat c = ftPlain(paint->steel);
    /* (z, y): out from the middle along (sa, ca), across along (ca, -sa). */
    tooth[0][0] = z + sa * r0 - ca * w0;
    tooth[0][1] = y + ca * r0 + sa * w0;
    tooth[1][0] = z + sa * r0 + ca * w0;
    tooth[1][1] = y + ca * r0 - sa * w0;
    tooth[2][0] = z + sa * r1 + ca * w1;
    tooth[2][1] = y + ca * r1 - sa * w1;
    tooth[3][0] = z + sa * r1 - ca * w1;
    tooth[3][1] = y + ca * r1 + sa * w1;
    {
      float x0 = side * (0.186f + 0.074f), x1 = side * (0.186f + 0.092f);
      ok = ftSlab(out, SCENE3D_AXIS_X, (const float (*)[2])tooth, 4,
                  x0 < x1 ? x0 : x1, x0 < x1 ? x1 : x0, 0.0f, 0.0f, &c,
                  side > 0.0f ? SCENE3D_CAP_END : SCENE3D_CAP_START);
    }
  }
  return ok;
}

/* Everything under the hull on one side: track, six road wheels, the idler,
 * the sprocket and three return rollers. A wreck's thrown track (`thrown`)
 * lies on the ground beside it and two of its road wheels are gone. */
static bool ftRunningGear(Scene3dMesh *out, float side, float baseY,
                          const TankPaint *paint, bool thrown) {
  const float wy = FT_TRACK_T + FT_WHEEL_R + baseY;
  bool ok;
  int i;
  ok = thrown ? ftTrack(out, side, 0.002f, paint, side * 0.04f,
                        0.36f)
              : ftTrack(out, side, baseY, paint, 0.0f, 0.0f);
  for (i = 0; i < FT_WHEELS && ok; i++) {
    if (thrown && (i == 1 || i == 4)) continue;
    ok = ftWheel(out, side, ftWheelZ(i), wy, FT_WHEEL_R, 0.200f, 0.292f,
                 false, paint);
  }
  ok = ok && ftWheel(out, side, kFtIdler[0], kFtIdler[1] + baseY,
                     kFtIdler[2] - 0.002f, 0.204f, 0.286f, true, paint);
  ok = ok && ftSprocket(out, side, baseY, paint);
  for (i = -1; i <= 1 && ok; i++) {
    ok = ftCylinder(out, side * 0.212f, kFtRollerY + baseY, 0.216f * (float)i,
                    SCENE3D_AXIS_X, side, 0.058f, kFtRollerR, 8,
                    paint->darkSteel);
  }
  return ok;
}

/* The hull: the upper hull with its sloped glacis and back, the lower hull
 * between the tracks, the guards over the tracks and everything stowed on
 * and hung from them. */
static bool ftHull(Scene3dMesh *out, float y0, const TankPaint *paint) {
  float upper[7][2] = {
    { -0.372f, 0.166f }, { -0.396f, 0.200f }, { -0.386f, 0.214f },
    { -0.235f, 0.262f }, { 0.345f, 0.268f },  { 0.392f, 0.244f },
    { 0.392f, 0.166f }
  };
  float lower[5][2] = {
    { -0.370f, 0.170f }, { -0.325f, 0.058f }, { 0.325f, 0.058f },
    { 0.384f, 0.118f },  { 0.384f, 0.170f }
  };
  TankCoat lowCoat = ftPlain(paint->low);
  bool ok;
  int i, s;
  for (i = 0; i < 7; i++) upper[i][1] += y0;
  for (i = 0; i < 5; i++) lower[i][1] += y0;
  ok = ftSlab(out, SCENE3D_AXIS_X, (const float (*)[2])upper, 7,
              -FT_HULL_HALF, FT_HULL_HALF, 0.012f, 0.012f, &paint->hull,
              SCENE3D_CAP_BOTH) &&
       ftSlab(out, SCENE3D_AXIS_X, (const float (*)[2])lower, 5, -0.172f,
              0.172f, 0.006f, 0.006f, &lowCoat, SCENE3D_CAP_BOTH);

  for (s = -1; s <= 1 && ok; s += 2) {
    float fs = (float)s;
    float gi = fs * (FT_HULL_HALF - 0.006f), go = fs * 0.302f;
    float g0 = gi < go ? gi : go, g1 = gi < go ? go : gi;
    float front[4][2] = { { -0.408f, 0.150f }, { -0.355f, 0.170f },
                          { -0.355f, 0.178f }, { -0.408f, 0.158f } };
    float back[4][2] = { { 0.360f, 0.170f }, { 0.402f, 0.156f },
                         { 0.402f, 0.164f }, { 0.360f, 0.178f } };
    for (i = 0; i < 4; i++) {
      front[i][1] += y0;
      back[i][1] += y0;
    }
    /* The guard over the track, its ends turned down. */
    ok = ftBox(out, g0, y0 + 0.170f, -0.355f, g1, y0 + 0.178f, 0.360f, 0.0f,
               &paint->guard) &&
         ftSlab(out, SCENE3D_AXIS_X, (const float (*)[2])front, 4, g0, g1,
                0.0f, 0.0f, &paint->guard, SCENE3D_CAP_BOTH) &&
         ftSlab(out, SCENE3D_AXIS_X, (const float (*)[2])back, 4, g0, g1,
                0.0f, 0.0f, &paint->guard, SCENE3D_CAP_BOTH);
    /* Stays from the guard's edge up to the hull's side. */
    for (i = 0; i < 4 && ok; i++) {
      static const float kStayZ[4] = { -0.385f, -0.15f, 0.125f, 0.385f };
      float z = kStayZ[i];
      float ya = y0 + (i == 0 ? 0.158f : i == 3 ? 0.162f : 0.178f);
      ok = ftRod(out, fs * 0.296f, ya, z, fs * (FT_HULL_HALF - 0.002f),
                 y0 + (i == 0 || i == 3 ? 0.195f : 0.215f), z, 0.004f,
                 paint->darkSteel);
    }
    /* Stowage boxes on the guard, with steel latches. */
    {
      static const float kBoxZ[2][2] = { { -0.330f, -0.175f },
                                         { 0.150f, 0.335f } };
      float b0 = fs * 0.256f, b1 = fs * 0.298f;
      for (i = 0; i < 2 && ok; i++) {
        float lo = b0 < b1 ? b0 : b1, hi = b0 < b1 ? b1 : b0;
        float zl = kBoxZ[i][0], zh = kBoxZ[i][1];
        int k;
        ok = ftBox(out, lo, y0 + 0.178f, zl, hi, y0 + 0.228f, zh, 0.006f,
                   &paint->guard);
        /* The lid's line and two latches. */
        ok = ok && ftBoxIn(out, fs > 0 ? hi - 0.001f : lo - 0.002f,
                           y0 + 0.214f, zl + 0.008f,
                           fs > 0 ? hi + 0.002f : lo + 0.001f, y0 + 0.217f,
                           zh - 0.008f, 0.0f, paint->recess);
        for (k = 0; k < 2 && ok; k++) {
          float z = zl + (zh - zl) * (k == 0 ? 0.25f : 0.75f);
          ok = ftBoxIn(out, fs > 0 ? hi : lo - 0.004f, y0 + 0.203f, z - 0.008f,
                       fs > 0 ? hi + 0.004f : lo, y0 + 0.222f, z + 0.008f, 0.0f,
                       paint->steel);
        }
      }
    }
    /* Tools between the boxes: a shovel on the left, a crowbar and a pick
       on the right, in clamps. */
    if (s < 0) {
      ok = ok && ftRod(out, -0.282f, y0 + 0.186f, -0.155f, -0.282f,
                       y0 + 0.186f, 0.060f, 0.0055f, paint->wood) &&
           ftBoxIn(out, -0.296f, y0 + 0.179f, 0.060f, -0.268f, y0 + 0.187f,
                   0.120f, 0.0f, paint->steel);
    } else {
      ok = ok && ftRod(out, 0.268f, y0 + 0.184f, -0.160f, 0.268f, y0 + 0.184f,
                       0.135f, 0.0045f, paint->steel) &&
           ftRod(out, 0.290f, y0 + 0.186f, -0.140f, 0.290f, y0 + 0.186f,
                 0.090f, 0.005f, paint->wood) &&
           ftBoxIn(out, 0.282f, y0 + 0.178f, 0.090f, 0.298f, y0 + 0.200f,
                   0.104f, 0.0f, paint->steel);
    }
    for (i = 0; i < 2 && ok; i++) {
      float z = i == 0 ? -0.10f : 0.03f;
      ok = ftBoxIn(out, fs > 0 ? 0.262f : -0.300f, y0 + 0.178f, z - 0.007f,
                   fs > 0 ? 0.300f : -0.262f, y0 + 0.194f, z + 0.007f, 0.0f,
                   paint->darkSteel);
    }
    /* Headlights in guards on the nose, and a small marker light. */
    {
      float x = fs * 0.200f, y = y0 + 0.236f, z = -0.372f;
      float housing[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.017f },
                              { 0.024f, 0.017f }, { 0.024f, 0.0f } };
      float lens[3][2] = { { 0.0f, 0.0135f }, { 0.002f, 0.010f },
                           { 0.004f, 0.0f } };
      ok = ok && ftBoxIn(out, x - 0.010f, y0 + 0.212f, z - 0.004f, x + 0.010f,
                         y - 0.010f, z + 0.018f, 0.0f, paint->darkSteel) &&
           ftLatheAt(out, x, y, z + 0.006f, SCENE3D_AXIS_Z, -1.0f,
                     (const float (*)[2])housing, 4, 10, paint->darkSteel) &&
           ftLatheAt(out, x, y, z - 0.018f, SCENE3D_AXIS_Z, -1.0f,
                     (const float (*)[2])lens, 3, 10,
                     paint->burnt ? paint->recess : paint->lens);
      ok = ok &&
           ftRod(out, x - 0.022f, y - 0.016f, z - 0.004f, x - 0.022f,
                 y + 0.020f, z - 0.026f, 0.0028f, paint->darkSteel) &&
           ftRod(out, x + 0.022f, y - 0.016f, z - 0.004f, x + 0.022f,
                 y + 0.020f, z - 0.026f, 0.0028f, paint->darkSteel) &&
           ftRod(out, x - 0.024f, y + 0.020f, z - 0.026f, x + 0.024f,
                 y + 0.020f, z - 0.026f, 0.0028f, paint->darkSteel);
      ok = ok && ftBoxIn(out, x - fs * 0.040f - 0.006f, y0 + 0.206f,
                         -0.394f, x - fs * 0.040f + 0.006f, y0 + 0.216f,
                         -0.386f, 0.0f,
                         paint->burnt ? paint->recess : paint->amber);
    }
    /* Tow hooks on the nose plate, each with a shackle hanging from it. */
    {
      float x = fs * 0.118f;
      ok = ok && ftBoxIn(out, x - 0.020f, y0 + 0.168f, -0.398f, x + 0.020f,
                         y0 + 0.188f, -0.378f, 0.003f, paint->steel) &&
           ftRod(out, x - 0.012f, y0 + 0.176f, -0.402f, x - 0.012f,
                 y0 + 0.148f, -0.410f, 0.004f, paint->darkSteel) &&
           ftRod(out, x + 0.012f, y0 + 0.176f, -0.402f, x + 0.012f,
                 y0 + 0.148f, -0.410f, 0.004f, paint->darkSteel) &&
           ftRod(out, x - 0.015f, y0 + 0.148f, -0.410f, x + 0.015f,
                 y0 + 0.148f, -0.410f, 0.004f, paint->darkSteel);
    }
    /* Tail lights and tow hooks on the back plate. */
    {
      float x = fs * 0.222f;
      ok = ok && ftBoxIn(out, x - 0.016f, y0 + 0.222f, 0.392f, x + 0.016f,
                         y0 + 0.248f, 0.400f, 0.0f, paint->darkSteel) &&
           ftBoxIn(out, x - 0.011f, y0 + 0.236f, 0.398f, x + 0.011f,
                   y0 + 0.245f, 0.404f, 0.0f,
                   paint->burnt ? paint->recess : paint->red) &&
           ftBoxIn(out, x - 0.011f, y0 + 0.226f, 0.398f, x + 0.011f,
                   y0 + 0.233f, 0.404f, 0.0f,
                   paint->burnt ? paint->recess : paint->amber);
      x = fs * 0.150f;
      ok = ok && ftBoxIn(out, x - 0.018f, y0 + 0.140f, 0.384f, x + 0.018f,
                         y0 + 0.160f, 0.400f, 0.003f, paint->steel) &&
           ftRod(out, x, y0 + 0.150f, 0.398f, x, y0 + 0.130f, 0.414f, 0.0055f,
                 paint->darkSteel);
    }
  }

  /* The driver's hatch on the front deck and his periscopes before it. */
  {
    float hatch[4][2] = { { 0.0f, 0.034f }, { 0.006f, 0.034f },
                          { 0.010f, 0.028f }, { 0.010f, 0.0f } };
    ok = ok && ftLatheAt(out, -0.125f, y0 + 0.262f, -0.200f, SCENE3D_AXIS_Y,
                         1.0f, (const float (*)[2])hatch, 4, 14,
                         paint->hull.shade[1]) &&
         ftRod(out, -0.140f, y0 + 0.275f, -0.200f, -0.110f, y0 + 0.275f,
               -0.200f, 0.003f, paint->steel);
    for (i = 0; i < 2 && ok; i++) {
      float x = -0.140f + 0.030f * (float)i;
      ok = ftBoxIn(out, x - 0.010f, y0 + 0.256f, -0.248f, x + 0.010f,
                   y0 + 0.272f, -0.236f, 0.0f, paint->darkSteel) &&
           ftBoxIn(out, x - 0.008f, y0 + 0.259f, -0.250f, x + 0.008f,
                   y0 + 0.268f, -0.247f, 0.0f,
                   paint->burnt ? paint->recess : paint->glass);
    }
  }
  /* Spare track links laid on the glacis, right of the middle. */
  for (i = 0; i < 3 && ok; i++) {
    const float slope = atan2f(0.048f, 0.151f);
    float t = 0.040f + 0.030f * (float)i;
    float z = -0.386f + t * cosf(slope), y = y0 + 0.214f + t * sinf(slope);
    ok = ftBoxTurned(out, 0.052f, 0.004f, 0.0125f, slope, 0.0f, 0.110f,
                     y + 0.003f, z, paint->steel) &&
         ftBoxTurned(out, 0.010f, 0.006f, 0.008f, slope, 0.0f, 0.110f,
                     y + 0.006f, z, paint->darkSteel);
  }
  /* The engine deck, raised, with two grilles over dark louvres. */
  {
    TankCoat recess = ftPlain(paint->recess);
    ok = ok && ftBox(out, -0.236f, y0 + 0.262f, 0.150f, 0.236f, y0 + 0.282f,
                     0.338f, 0.008f, &paint->hull);
    for (s = -1; s <= 1 && ok; s += 2) {
      float xa = s > 0 ? 0.030f : -0.215f, xb = s > 0 ? 0.215f : -0.030f;
      const float za = 0.206f, zb = 0.272f;
      float lo[3], hi[3];
      int k;
      ok = ftBoxIn(out, xa, y0 + 0.282f, za, xb, y0 + 0.291f, za + 0.012f,
                   0.0f, paint->hull.shade[1]) &&
           ftBoxIn(out, xa, y0 + 0.282f, zb - 0.012f, xb, y0 + 0.291f, zb,
                   0.0f, paint->hull.shade[1]) &&
           ftBoxIn(out, xa, y0 + 0.282f, za + 0.012f, xa + 0.012f,
                   y0 + 0.291f, zb - 0.012f, 0.0f, paint->hull.shade[1]) &&
           ftBoxIn(out, xb - 0.012f, y0 + 0.282f, za + 0.012f, xb,
                   y0 + 0.291f, zb - 0.012f, 0.0f, paint->hull.shade[1]);
      lo[0] = xa + 0.012f;
      lo[1] = y0 + 0.282f;
      lo[2] = za + 0.012f;
      hi[0] = xb - 0.012f;
      hi[1] = y0 + 0.2825f;
      hi[2] = zb - 0.012f;
      ok = ok && scene3dMeshAddBox(out, lo, hi, recess.shade[1],
                                   SCENE3D_FACE_UP);
      for (k = 0; k < 3 && ok; k++) {
        float z = za + 0.021f + 0.012f * (float)k;
        ok = ftBoxIn(out, xa + 0.012f, y0 + 0.283f, z - 0.004f, xb - 0.012f,
                     y0 + 0.288f, z + 0.004f, 0.0f, paint->darkSteel);
      }
    }
    /* An access plate on the deck behind the grilles, where a fire on a
       badly hurt tank stands (SCENE3D_HURT_SMOKE_Z), with two handles. */
    ok = ok && ftBox(out, -0.085f, y0 + 0.282f, SCENE3D_HURT_SMOKE_Z - 0.036f,
                     0.085f, y0 + SCENE3D_HURT_SMOKE_HEIGHT - 0.044f,
                     SCENE3D_HURT_SMOKE_Z + 0.022f, 0.005f, &paint->hull);
    for (s = -1; s <= 1 && ok; s += 2) {
      float x = (float)s * 0.050f;
      ok = ftRod(out, x - 0.012f, y0 + 0.300f, SCENE3D_HURT_SMOKE_Z - 0.010f,
                 x + 0.012f, y0 + 0.300f, SCENE3D_HURT_SMOKE_Z - 0.010f,
                 0.0028f, paint->steel);
    }
    /* The aerial's mount, whose top is where the aerial stands. */
    {
      float mount[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.022f },
                            { SCENE3D_AERIAL_FOOT - 0.282f - 0.004f, 0.019f },
                            { SCENE3D_AERIAL_FOOT - 0.282f, 0.0f } };
      ok = ok && ftLatheAt(out, SCENE3D_AERIAL_X, y0 + 0.282f,
                           SCENE3D_AERIAL_Z, SCENE3D_AXIS_Y, 1.0f,
                           (const float (*)[2])mount, 4, 10,
                           paint->darkSteel);
    }
    /* Two silencers across the back of the deck on brackets, each with its
       pipe turned up and back, the exhaust leaving where the puffs start. */
    for (s = -1; s <= 1 && ok; s += 2) {
      float fs = (float)s;
      float x0 = fs * 0.056f, y = y0 + 0.286f, z = 0.362f;
      float can[6][2] = { { 0.0f, 0.0f },     { 0.0f, 0.009f },
                          { 0.005f, 0.013f }, { 0.113f, 0.013f },
                          { 0.118f, 0.009f }, { 0.118f, 0.0f } };
      float from[3], to[3], pipe[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0085f },
                                           { 0.0f, 0.0085f },
                                           { 0.0f, 0.0f } };
      float dir[3], len;
      float outlet[3][2] = { { 0.0f, 0.0105f }, { 0.004f, 0.0105f },
                             { 0.004f, 0.0f } };
      ok = ftLatheAt(out, x0, y, z, SCENE3D_AXIS_X, fs,
                     (const float (*)[2])can, 6, 9, paint->muffler) &&
           ftBoxIn(out, fs * 0.075f - 0.006f, y0 + 0.256f, z - 0.010f,
                   fs * 0.075f + 0.006f, y - 0.010f, z + 0.010f, 0.0f,
                   paint->darkSteel) &&
           ftBoxIn(out, fs * 0.165f - 0.006f, y0 + 0.256f, z - 0.010f,
                   fs * 0.165f + 0.006f, y - 0.010f, z + 0.010f, 0.0f,
                   paint->darkSteel);
      from[0] = fs * SCENE3D_EXHAUST_X;
      from[1] = y + 0.004f;
      from[2] = z + 0.010f;
      to[0] = fs * SCENE3D_EXHAUST_X;
      to[1] = y0 + SCENE3D_EXHAUST_HEIGHT - 0.008f;
      to[2] = SCENE3D_EXHAUST_Z - 0.004f;
      ftSub(dir, to, from);
      len = ftLength(dir);
      pipe[2][0] = len;
      pipe[3][0] = len;
      ok = ok && ftLathe(out, from, dir, (const float (*)[2])pipe, 4, 8, 0.0f,
                         paint->muffler, SCENE3D_MATERIAL_PLAIN, 0.0f) &&
           ftLathe(out, to, dir, (const float (*)[2])outlet, 3, 8, 0.0f,
                   paint->recess, SCENE3D_MATERIAL_PLAIN, 0.0f);
    }
  }
  /* Two spare fuel drums across the back on brackets. */
  for (s = -1; s <= 1 && ok; s += 2) {
    float fs = (float)s;
    float drum[6][2] = { { 0.0f, 0.0f },     { 0.0f, 0.024f },
                         { 0.004f, 0.027f }, { 0.166f, 0.027f },
                         { 0.170f, 0.024f }, { 0.170f, 0.0f } };
    float hoop[2][2] = { { 0.0f, 0.0285f }, { 0.006f, 0.0285f } };
    int k;
    ok = ftLatheAt(out, fs * 0.030f, y0 + 0.200f, 0.420f, SCENE3D_AXIS_X, fs,
                   (const float (*)[2])drum, 6, 11, paint->dark);
    for (k = 0; k < 2 && ok; k++) {
      float x = fs * (0.030f + (k == 0 ? 0.045f : 0.119f));
      ok = ftLatheAt(out, x, y0 + 0.200f, 0.420f, SCENE3D_AXIS_X, fs,
                     (const float (*)[2])hoop, 2, 11, paint->dark) &&
           ftBoxIn(out, x - 0.005f, y0 + 0.168f, 0.390f, x + 0.005f,
                   y0 + 0.176f, 0.440f, 0.0f, paint->darkSteel);
    }
  }
  return ok;
}

/* The turret: a cast housing of two tiers, set back on the hull on its
 * ring, with the cupola, a hatch, a roof gun, smoke dischargers on its
 * cheeks, a rail round its back with stowage in it, and the mantlet. */
/* The turret housing's outline seen from above, where it stands on the
 * hull. */
static void ftTurretPlan(float plan[10][2]) {
  static const float kPlan[10][2] = {
    { -0.110f, -0.155f }, { 0.110f, -0.155f }, { 0.180f, -0.112f },
    { 0.204f, -0.040f },  { 0.206f, 0.105f },  { 0.165f, 0.200f },
    { -0.165f, 0.200f },  { -0.206f, 0.105f }, { -0.204f, -0.040f },
    { -0.180f, -0.112f }
  };
  int i;
  for (i = 0; i < 10; i++) {
    plan[i][0] = kPlan[i][0];
    plan[i][1] = kPlan[i][1] + FT_TURRET_Z;
  }
}

static bool ftTurret(Scene3dMesh *out, float y0, const TankPaint *paint) {
  float plan[10][2], rings[5][2];
  const float tz = FT_TURRET_Z;
  bool ok;
  int i, s;
  ftTurretPlan(plan);
  /* The ring it turns on, bare steel. */
  {
    float ring[3][2] = { { 0.0f, 0.192f }, { 0.020f, 0.188f },
                         { 0.020f, 0.0f } };
    ok = ftLatheAt(out, 0.0f, y0 + 0.264f, tz, SCENE3D_AXIS_Y, 1.0f,
                   (const float (*)[2])ring, 3, 24, paint->steel);
  }
  /* The housing: a bevel at its foot, a lower tier that stands straight and
     an upper one that leans in to a bevelled roof edge. */
  rings[0][0] = 0.012f;
  rings[0][1] = y0 + 0.280f;
  rings[1][0] = 0.0f;
  rings[1][1] = y0 + 0.292f;
  rings[2][0] = 0.0f;
  rings[2][1] = y0 + 0.328f;
  rings[3][0] = 0.022f;
  rings[3][1] = y0 + 0.354f;
  rings[4][0] = 0.036f;
  rings[4][1] = y0 + 0.366f;
  ok = ok && ftPrism(out, SCENE3D_AXIS_Y, (const float (*)[2])plan, 10,
                     (const float (*)[2])rings, 5, &paint->hull,
                     SCENE3D_CAP_END);
  /* The mantlet on its face. */
  {
    float face[8][2] = {
      { -0.060f, 0.300f }, { 0.060f, 0.300f }, { 0.075f, 0.314f },
      { 0.075f, 0.364f },  { 0.060f, 0.378f }, { -0.060f, 0.378f },
      { -0.075f, 0.364f }, { -0.075f, 0.314f }
    };
    float collar[4][2] = { { 0.0f, 0.033f }, { 0.014f, 0.031f },
                           { 0.020f, 0.026f }, { 0.020f, 0.0f } };
    for (i = 0; i < 8; i++) face[i][1] += y0;
    ok = ok && ftSlab(out, SCENE3D_AXIS_Z, (const float (*)[2])face, 8,
                      -0.156f + tz, -0.102f + tz, 0.010f, 0.0f,
                      &paint->hull, SCENE3D_CAP_START) &&
         ftLatheAt(out, 0.0f, y0 + SCENE3D_TANK_MUZZLE_HEIGHT, -0.152f + tz,
                   SCENE3D_AXIS_Z, -1.0f, (const float (*)[2])collar, 4, 14,
                   paint->darkSteel);
    /* The coaxial gun's port and the gunner's sight window. */
    ok = ok && ftBoxIn(out, 0.040f, y0 + 0.316f, -0.160f + tz, 0.054f,
                       y0 + 0.326f, -0.154f + tz, 0.0f, paint->recess) &&
         ftBoxIn(out, -0.058f, y0 + 0.356f, -0.159f + tz, -0.036f,
                 y0 + 0.368f, -0.154f + tz, 0.0f,
                 paint->burnt ? paint->recess : paint->glass);
  }
  /* Smoke dischargers: three tubes on a bracket on each cheek. */
  for (s = -1; s <= 1 && ok; s += 2) {
    float fs = (float)s, dir[3];
    float tube[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0095f },
                         { 0.034f, 0.0095f }, { 0.034f, 0.0f } };
    float mouth[2][2] = { { 0.0f, 0.007f }, { 0.0f, 0.0f } };
    dir[0] = fs * 0.62f;
    dir[1] = 0.42f;
    dir[2] = -0.66f;
    ftNormalise(dir);
    ok = ftBoxIn(out, fs > 0 ? 0.190f : -0.214f, y0 + 0.326f, -0.090f + tz,
                 fs > 0 ? 0.214f : -0.190f, y0 + 0.336f, -0.010f + tz, 0.003f,
                 paint->darkSteel);
    for (i = 0; i < 3 && ok; i++) {
      float from[3], end[3];
      from[0] = fs * 0.203f;
      from[1] = y0 + 0.342f;
      from[2] = -0.078f + 0.026f * (float)i + tz;
      end[0] = from[0] + dir[0] * 0.0342f;
      end[1] = from[1] + dir[1] * 0.0342f;
      end[2] = from[2] + dir[2] * 0.0342f;
      ok = ftLathe(out, from, dir, (const float (*)[2])tube + 1, 3, 7, 0.0f,
                   paint->dark, SCENE3D_MATERIAL_PLAIN, 0.0f) &&
           ftLathe(out, end, dir, (const float (*)[2])mouth, 2, 7, 0.0f,
                   paint->recess, SCENE3D_MATERIAL_PLAIN, 0.0f);
    }
  }
  /* The commander's cupola, back left: a ring with vision blocks round it
     under a low dome. */
  {
    const float cx = -0.088f, cz = 0.070f + tz, cy = y0 + 0.360f;
    float base[3][2] = { { 0.0f, 0.058f }, { 0.014f, 0.058f },
                         { 0.014f, 0.049f } };
    float dome[6][2] = { { 0.014f, 0.049f }, { 0.022f, 0.046f },
                         { 0.029f, 0.038f }, { 0.034f, 0.026f },
                         { 0.036f, 0.012f }, { 0.0365f, 0.0f } };
    ok = ok && ftLatheAt(out, cx, cy, cz, SCENE3D_AXIS_Y, 1.0f,
                         (const float (*)[2])base, 3, 14,
                         paint->hull.shade[1]) &&
         ftLatheAt(out, cx, cy, cz, SCENE3D_AXIS_Y, 1.0f,
                   (const float (*)[2])dome, 6, 14, paint->hull.shade[2]);
    for (i = 0; i < 6 && ok; i++) {
      float a = (float)i * PI_F / 3.0f + 0.4f;
      ok = ftBoxTurned(out, 0.010f, 0.0045f, 0.004f, 0.0f, a,
                       cx + 0.057f * sinf(a), cy + 0.007f,
                       cz - 0.057f * cosf(a),
                       paint->burnt ? paint->recess : paint->glass);
    }
  }
  /* The loader's hatch, back right, and the roof gun on its post before
     it. */
  {
    const float hx = 0.085f, hz = 0.095f + tz, hy = y0 + 0.362f;
    float hatch[4][2] = { { 0.0f, 0.046f }, { 0.006f, 0.046f },
                          { 0.009f, 0.040f }, { 0.009f, 0.0f } };
    float post[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.007f },
                         { 0.020f, 0.006f }, { 0.020f, 0.0f } };
    float jacket[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0055f },
                           { 0.085f, 0.0050f }, { 0.085f, 0.0f } };
    float from[3], dir[3];
    ok = ok && ftLatheAt(out, hx, hy, hz, SCENE3D_AXIS_Y, 1.0f,
                         (const float (*)[2])hatch, 4, 14,
                         paint->hull.shade[1]) &&
         ftRod(out, hx - 0.022f, hy + 0.013f, hz, hx + 0.022f, hy + 0.013f,
               hz, 0.003f, paint->steel) &&
         ftLatheAt(out, hx, hy, 0.005f + tz, SCENE3D_AXIS_Y, 1.0f,
                   (const float (*)[2])post, 4, 8, paint->darkSteel) &&
         ftBoxIn(out, hx - 0.010f, hy + 0.018f, -0.040f + tz, hx + 0.010f,
                 hy + 0.030f, 0.030f + tz, 0.002f, paint->darkSteel) &&
         ftBoxIn(out, hx + 0.010f, hy + 0.014f, -0.010f + tz, hx + 0.026f,
                 hy + 0.030f, 0.012f + tz, 0.002f, paint->dark);
    from[0] = hx;
    from[1] = hy + 0.025f;
    from[2] = -0.040f + tz;
    dir[0] = 0.0f;
    dir[1] = 0.0f;
    dir[2] = -1.0f;
    ok = ok && ftLathe(out, from, dir, (const float (*)[2])jacket, 4, 8, 0.0f,
                       paint->darkSteel, SCENE3D_MATERIAL_PLAIN, 0.0f);
  }
  /* The gunner's sight, front left of the roof. */
  ok = ok && ftBoxIn(out, -0.165f, y0 + 0.362f, -0.120f + tz, -0.110f,
                     y0 + 0.384f, -0.070f + tz, 0.005f, paint->darkSteel) &&
       ftBoxIn(out, -0.158f, y0 + 0.367f, -0.1215f + tz, -0.117f,
               y0 + 0.379f, -0.118f + tz, 0.0f,
               paint->burnt ? paint->recess : paint->glass);
  /* Lifting eyes. */
  for (s = -1; s <= 1 && ok; s += 2) {
    ok = ftRod(out, (float)s * 0.150f, y0 + 0.364f, -0.090f + tz,
               (float)s * 0.150f, y0 + 0.376f, -0.078f + tz, 0.004f,
               paint->steel);
  }
  /* A rail round the back on posts, with a rolled sheet and a box in it. */
  {
    const float zb = 0.227f + tz, ya = y0 + 0.300f, yb = y0 + 0.350f;
    for (i = 0; i < 2 && ok; i++) {
      float y = i == 0 ? ya : yb;
      ok = ftRod(out, -0.172f, y, zb, 0.172f, y, zb, 0.0035f, paint->steel) &&
           ftRod(out, -0.172f, y, zb, -0.190f, y, 0.150f + tz, 0.0035f,
                 paint->steel) &&
           ftRod(out, 0.172f, y, zb, 0.190f, y, 0.150f + tz, 0.0035f,
                 paint->steel);
    }
    for (i = 0; i < 4 && ok; i++) {
      float x = -0.172f + 0.1147f * (float)i;
      ok = ftRod(out, x, y0 + 0.292f, zb, x, yb + 0.003f, zb, 0.003f,
                 paint->steel);
    }
    ok = ok && ftCylinder(out, -0.160f, y0 + 0.336f, 0.209f + tz,
                          SCENE3D_AXIS_X, 1.0f, 0.190f, 0.016f, 10,
                          paint->canvas) &&
         ftBoxIn(out, 0.045f, y0 + 0.300f, 0.192f + tz, 0.150f, y0 + 0.344f,
                 0.222f + tz, 0.004f, paint->dark);
  }
  return ok;
}

/* The gun: from inside the turret, so that it may slide back 0.09 without a
 * gap opening at the mantlet, out through the collar to the muzzle brake,
 * with a fume extractor half way. With `recoils` every vertex is
 * SCENE3D_MATERIAL_GUN, which the drawer slides back when the gun fires. */
static bool ftGun(Scene3dMesh *out, float y0, const TankPaint *paint,
                  bool recoils) {
  const float gy = y0 + SCENE3D_TANK_MUZZLE_HEIGHT;
  const float tip = -0.560f;
  float barrel[11][2] = {
    { 0.000f, 0.0185f }, { 0.262f, 0.0177f }, { 0.272f, 0.0262f },
    { 0.278f, 0.0270f }, { 0.318f, 0.0270f }, { 0.324f, 0.0262f },
    { 0.334f, 0.0170f }, { 0.404f, 0.0164f }, { 0.404f, 0.0236f },
    { 0.488f, 0.0236f }, { 0.488f, 0.0100f }
  };
  float bore[2][2] = { { 0.488f, 0.0100f }, { 0.488f, 0.0f } };
  float from[3], dir[3];
  float material = recoils ? SCENE3D_MATERIAL_GUN : SCENE3D_MATERIAL_PLAIN;
  float carried = recoils ? 1.0f : 0.0f;
  uint32_t first = out->vertCount;
  bool ok;
  int k;
  barrel[9][0] = barrel[10][0] = bore[0][0] = bore[1][0] = -tip + FT_GUN_BACK;
  barrel[8][0] = barrel[9][0] - 0.084f;
  barrel[7][0] = barrel[8][0];
  from[0] = 0.0f;
  from[1] = gy;
  from[2] = FT_GUN_BACK;
  dir[0] = 0.0f;
  dir[1] = 0.0f;
  dir[2] = -1.0f;
  ok = ftLathe(out, from, dir, (const float (*)[2])barrel, 11, 14, 0.0f,
               paint->gun, material, carried) &&
       ftLathe(out, from, dir, (const float (*)[2])bore, 2, 14, 0.0f,
               paint->recess, material, carried);
  /* The muzzle brake's ports, either side. */
  for (k = 0; k < 2 && ok; k++) {
    float z = tip + 0.020f + 0.030f * (float)k;
    ok = ftBoxIn(out, 0.0195f, gy - 0.008f, z - 0.008f, 0.0250f, gy + 0.008f,
                 z + 0.008f, 0.0f, paint->recess) &&
         ftBoxIn(out, -0.0250f, gy - 0.008f, z - 0.008f, -0.0195f,
                 gy + 0.008f, z + 0.008f, 0.0f, paint->recess);
  }
  if (ok && recoils) setCarry(out, first, SCENE3D_MATERIAL_GUN, 1.0f);
  return ok;
}

static void ftPaint(TankPaint *p, const uint8_t team[4], float lift) {
  uint8_t dark[4], pale[4], paler[4], guard[4];
  if (team == NULL) team = kGrey;
  memset(p, 0, sizeof *p);
  memcpy(p->team, team, 4);
  darken(dark, team, 0.42f);
  lighten(pale, team, 0.32f);
  lighten(guard, team, 0.16f);
  lighten(paler, team, 0.40f);
  coatSet(&p->hull, team, dark, pale, true, lift);
  coatSet(&p->guard, guard, team, paler, true, lift);
  darken(p->dark, team, 0.42f);
  setRgb(p->low, 88, 78, 64);
  setRgb(p->steel, 124, 124, 126);
  setRgb(p->darkSteel, 70, 71, 74);
  setRgb(p->rubber, 52, 44, 36);
  setRgb(p->dust, 118, 104, 82);
  setRgb(p->recess, 26, 25, 24);
  setRgb(p->track, 80, 76, 70);
  setRgb(p->trackIn, 54, 51, 48);
  setRgb(p->glass, 48, 86, 110);
  setRgb(p->lens, 222, 226, 214);
  setRgb(p->red, 196, 36, 28);
  setRgb(p->amber, 222, 146, 36);
  setRgb(p->wood, 120, 84, 50);
  setRgb(p->canvas, 104, 96, 66);
  setRgb(p->gun, 84, 86, 82);
  setRgb(p->muffler, 64, 60, 57);
  p->lift = lift;
}

/* What is left once a tank has burnt: soot and rust, nothing of its owner's
 * colour, no glass and no rubber. */
static void ftPaintBurnt(TankPaint *p) {
  uint8_t charCol[4], soot[4], rust[4], ash[4];
  memset(p, 0, sizeof *p);
  /* Each with a little brown in it, which the drawer lights as dull: burnt
     paint does not shine as metal does. */
  setRgb(charCol, 54, 42, 34);
  setRgb(soot, 35, 26, 20);
  setRgb(rust, 100, 56, 34);
  setRgb(ash, 84, 72, 62);
  coatSet(&p->hull, charCol, soot, rust, true, 0.0f);
  coatSet(&p->guard, soot, charCol, rust, true, 0.0f);
  memcpy(p->team, charCol, 4);
  memcpy(p->dark, soot, 4);
  memcpy(p->low, soot, 4);
  setRgb(p->steel, 70, 58, 50);
  setRgb(p->darkSteel, 40, 31, 25);
  memcpy(p->rubber, soot, 4);
  memcpy(p->dust, ash, 4);
  setRgb(p->recess, 18, 14, 12);
  setRgb(p->track, 74, 54, 40);
  setRgb(p->trackIn, 38, 30, 24);
  memcpy(p->glass, soot, 4);
  memcpy(p->lens, soot, 4);
  memcpy(p->red, soot, 4);
  memcpy(p->amber, soot, 4);
  memcpy(p->wood, soot, 4);
  memcpy(p->canvas, ash, 4);
  setRgb(p->gun, 62, 48, 40);
  memcpy(p->muffler, rust, 4);
  p->burnt = true;
}

/* The fuller tank, lifted by baseY so the same parts stand on a boat's
 * deck. */
static bool tankFullAt(Scene3dMesh *out, const uint8_t team[4], float baseY,
                       bool camo) {
  TankPaint paint;
  uint32_t turretFirst;
  bool ok;
  ftPaint(&paint, team, baseY);
  paint.hull.camo = paint.guard.camo = camo;
  ok = ftRunningGear(out, -1.0f, baseY, &paint, false) &&
       ftRunningGear(out, 1.0f, baseY, &paint, false) &&
       ftHull(out, baseY, &paint);
  /* The whole turret and the gun turn to where the tank aims, about the
     ring the turret sits on. */
  turretFirst = out->vertCount;
  ok = ok && ftTurret(out, baseY, &paint) && ftGun(out, baseY, &paint, true);
  if (ok) setTurretFrom(out, turretFirst, 0.0f, FT_TURRET_Z);
  return ok;
}

bool scene3dModelTankFull(Scene3dMesh *out, const uint8_t team[4]) {
  return tankFullAt(out, team, 0.0f, true);
}

static bool boatFull(Scene3dMesh *out);
static bool addBowWaveFull(Scene3dMesh *out);

/* The fuller tank on the fuller boat's deck, with the white water that
 * boat pushes up. */
static bool tankOnBoatFull(Scene3dMesh *out, const uint8_t team[4],
                           bool camo) {
  return boatFull(out) &&
         tankFullAt(out, team, SCENE3D_BOAT_DECK_HEIGHT, camo) &&
         addBowWaveFull(out);
}

bool scene3dModelTankOnBoatFull(Scene3dMesh *out, const uint8_t team[4]) {
  return tankOnBoatFull(out, team, true);
}

bool scene3dModelWreckFull(Scene3dMesh *out) {
  return scene3dModelWreckFullPart(out, 0);
}

bool scene3dModelWreckFullPart(Scene3dMesh *out, int part) {
  const float sink = -0.022f;
  TankPaint paint;
  Scene3dMesh top;
  float m[16], lean[16], back[16];
  bool ok;
  ftPaintBurnt(&paint);
  if (part == SCENE3D_WRECK_TOP) {
    /* The turret and its gun torn off whole, round its own middle. On a
       tank its underside is never seen, so it has none: torn off and
       turning over, it is closed under the ring it turned on and under
       the housing's foot round that. */
    uint32_t first = out->vertCount;
    float plan[10][2], foot[2][2] = { { 0.012f, 0.2800f },
                                      { 0.012f, 0.2804f } };
    float under[2][2] = { { 0.0f, 0.0f }, { 0.0f, 0.192f } };
    ok = ftTurret(out, 0.0f, &paint) && ftGun(out, 0.0f, &paint, false);
    ftTurretPlan(plan);
    ok = ok &&
         ftPrism(out, SCENE3D_AXIS_Y, (const float (*)[2])plan, 10,
                 (const float (*)[2])foot, 2, &paint.hull,
                 SCENE3D_CAP_START) &&
         ftLatheAt(out, 0.0f, 0.264f, FT_TURRET_Z, SCENE3D_AXIS_Y, 1.0f,
                   (const float (*)[2])under, 2, 24, paint.recess);
    return ok && scene3dMeshCentreFrom(out, first, NULL);
  }
  /* The hull sunk on what is left of its running gear: the left track
     thrown off and lying on the ground, two wheels gone, and a dark hole
     where the turret stood. */
  ok = ftRunningGear(out, -1.0f, sink, &paint, true) &&
       ftRunningGear(out, 1.0f, sink, &paint, false) &&
       ftHull(out, sink, &paint);
  {
    float hole[2][2] = { { 0.0f, 0.180f }, { 0.0f, 0.0f } };
    float ring[3][2] = { { 0.0f, 0.192f }, { 0.012f, 0.188f },
                         { 0.012f, 0.180f } };
    ok = ok && ftLatheAt(out, 0.0f, sink + 0.264f, FT_TURRET_Z,
                         SCENE3D_AXIS_Y, 1.0f, (const float (*)[2])ring, 3, 20,
                         paint.steel) &&
         ftLatheAt(out, 0.0f, sink + 0.276f, FT_TURRET_Z, SCENE3D_AXIS_Y,
                   1.0f, (const float (*)[2])hole, 2, 20, paint.recess);
  }
  /* Broken in two, the turret has gone with the fireball. */
  if (part == SCENE3D_WRECK_HULL) return ok;
  /* The turret blown off its ring, lying askew on the back of the hull and
     tipped to its right, its gun across the front deck to the left. */
  scene3dMeshInit(&top);
  ok = ok && ftTurret(&top, 0.0f, &paint) && ftGun(&top, 0.0f, &paint, false);
  scene3dMatModel(back, 0.0f, -0.30f, -FT_TURRET_Z, 0.0f, 1.0f);
  scene3dMatModel(m, 0.12f, sink + 0.272f, 0.135f, -0.50f, 1.0f);
  scene3dModelLeanMatrix(lean, 0.05f, -0.32f);
  scene3dMatMul(m, m, lean);
  scene3dMatMul(m, m, back);
  ok = ok && scene3dMeshAppend(out, &top, m, NULL);
  scene3dMeshFree(&top);
  return ok;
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
float scene3dModelPillWallTop(int piece, float hurt) {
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
    float top = scene3dModelPillWallTop(i, hurt);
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
    float top = scene3dModelPillWallTop(kPiece[i], hurt);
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
  const float corner = 1.41421356f; /* a square's corner over its half side */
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
  /* The pad: a wide square in the owner's colour with a square pale middle,
     which is what a base looks like from straight above, where a pillbox is
     round. A four-sided frustum turned an eighth is a square along the
     map's; its radius is to its corners. */
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, 0.025f,
                                   0.35f * corner, 0.335f * corner, 4,
                                   PI_F / 4.0f, padCol, SCENE3D_CAP_END);
  ok = ok && scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.025f, 0.04f,
                                   0.15f * corner, 0.14f * corner, 4,
                                   PI_F / 4.0f, markCol, SCENE3D_CAP_END);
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
  float close, away, high;

  if (!(distance >= 0.0f)) return 0.0f;
  close = smoothUnit((distance - SCENE3D_BEAM_NEAR_GONE) /
                    (SCENE3D_BEAM_NEAR_FULL - SCENE3D_BEAM_NEAR_GONE));
  away = 1.0f - smoothUnit((distance - SCENE3D_BEAM_FULL_RANGE) /
                           (SCENE3D_BEAM_RANGE - SCENE3D_BEAM_FULL_RANGE));
  high = 1.0f - smoothUnit((slide - SCENE3D_BEAM_SLIDE_FULL) /
                           (SCENE3D_BEAM_SLIDE_GONE - SCENE3D_BEAM_SLIDE_FULL));
  return close * away * high;
}

float scene3dBeamMapStrength(float slide) {
  return 1.0f - smoothUnit((slide - SCENE3D_BEAM_MAP_SLIDE_FULL) /
                           (1.0f - SCENE3D_BEAM_MAP_SLIDE_FULL));
}

void scene3dBeamMapScale(float square, float *wide, float *tall) {
  *wide = *tall = 1.0f;
  if (!(square > 0.0f)) return;
  float w = SCENE3D_BEAM_MAP_WIDE /
            (2.0f * SCENE3D_BEAM_HALF_WIDTH * square);
  float t = SCENE3D_BEAM_MAP_TALL / (SCENE3D_BEAM_HEIGHT * square);
  if (w > 1.0f) *wide = w;
  if (t > 1.0f) *tall = t;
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
  const uint8_t *kFlash = fxColour(SCENE3D_PALI_FX_FLASH);
  const uint8_t *kFire = fxColour(SCENE3D_PALI_FX_FIRE);
  const uint8_t *kEmber = fxColour(SCENE3D_PALI_FX_EMBER);
  const uint8_t *kSmoke = fxColour(SCENE3D_PALI_FX_SMOKE);
  const uint8_t *kSoot = fxColour(SCENE3D_PALI_FX_SOOT);
  const uint8_t *kDebris = fxColour(SCENE3D_PALI_FX_DEBRIS);
  const uint8_t *kRing = fxColour(SCENE3D_PALI_FX_RING);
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
     with flat sides would show as a dark box close to. */
  return addSoftDisc(out, 0.0f, 0.0f, 0.0f, r, 9, 0.3f, low, alpha) &&
         addSoftDisc(out, r * 0.42f, r * 0.38f, 0.01f, r * 0.74f, 8, 1.1f, col,
                     alpha);
}

bool scene3dModelMuzzleFlash(Scene3dMesh *out, int stage) {
  const uint8_t *kHot = fxColour(SCENE3D_PALI_FX_MUZZLE_HOT);
  const uint8_t *kWarm = fxColour(SCENE3D_PALI_FX_MUZZLE_WARM);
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
  const uint8_t *kSpray = fxColour(SCENE3D_PALI_FX_SPRAY);
  const uint8_t *kFoam = fxColour(SCENE3D_PALI_FX_SPLASH_FOAM);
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
  const uint8_t *kCore = fxColour(SCENE3D_PALI_FX_FLAME_CORE);
  const uint8_t *kFire = fxColour(SCENE3D_PALI_FX_FLAME);
  const uint8_t *kTip = fxColour(SCENE3D_PALI_FX_FLAME_TIP);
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

bool scene3dModelCanopy(Scene3dMesh *out, int stage) {
  /* The dome's shape in the air, as scene3dModelBuilderFull's canopy: its
     rings from the vent down to the skirt, by angle from the top. */
  enum { GORES = 12, RINGS = 5 };
  static const float kPhi[RINGS] = { 0.0f, 0.45f, 0.86f, 1.20f, 1.48f };
  const float ra = 0.31f, rb = 0.23f, yc = 0.58f;
  const uint8_t *cloth = fxColour(SCENE3D_PALI_FX_CHUTE_CLOTH);
  const uint8_t *stripe = fxColour(SCENE3D_PALI_FX_CHUTE_STRIPE);
  uint8_t clothIn[4], stripeIn[4];
  float ring[RINGS][GORES][3], inside[3];
  float down, c;
  bool ok = true;
  int g, r;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_CANOPY_STAGES) stage = SCENE3D_CANOPY_STAGES - 1;
  /* How far it has come down, 0 in the air to 1 lying flat; eased so the
     dome holds for a moment and then sags quickly. */
  c = (float)stage / (float)(SCENE3D_CANOPY_STAGES - 1);
  down = c * c * (3.0f - 2.0f * c);
  darken(clothIn, cloth, 0.30f);
  darken(stripeIn, stripe, 0.30f);
  for (r = 0; r < RINGS; r++) {
    for (g = 0; g < GORES; g++) {
      float th = (float)g / (float)GORES * 2.0f * PI_F;
      float spread = ra * sinf(kPhi[r]);
      float rise = rb * cosf(kPhi[r]);
      /* Folds: the cloth bunches between its seams as it settles, more
         towards its skirt. */
      float fold = 0.035f * down * (0.4f + 0.6f * (float)r / (RINGS - 1)) *
                   (0.5f + 0.5f * sinf(3.0f * th + 1.7f * (float)r));
      float *p = ring[r][g];
      /* It tips over backwards as it falls and lies in a long heap behind
         him: narrower across, longer behind, the top, which the last of
         the air pulls, furthest off. */
      p[0] = spread * cosf(th) * (1.0f - 0.30f * down);
      p[2] = spread * sinf(th) * (1.0f + 0.55f * down) +
             down * (0.42f + 0.38f * (rise / rb));
      p[1] = (yc - 0.58f * down) + rise * (1.0f - 0.95f * down) + fold;
      if (p[1] < 0.012f) p[1] = 0.012f;
    }
  }
  /* A point inside the cloth, which the outside faces away from: the dome's
     middle in the air, sinking under the ground as it flattens. */
  inside[0] = 0.0f;
  inside[1] = yc * (1.0f - down) - 0.40f * down;
  inside[2] = 0.55f * down;
  for (g = 0; g < GORES && ok; g++) {
    int h = (g + 1) % GORES;
    const uint8_t *out1 = (g & 1) ? stripe : cloth;
    const uint8_t *in1 = (g & 1) ? stripeIn : clothIn;
    for (r = 0; r + 1 < RINGS && ok; r++) {
      const float *a = ring[r][g], *b = ring[r][h];
      const float *d = ring[r + 1][g], *e = ring[r + 1][h];
      float away[3];
      int k;
      for (k = 0; k < 3; k++) {
        away[k] = (a[k] + b[k] + d[k] + e[k]) * 0.5f - inside[k];
      }
      if (r > 0) {
        ok = addTriAwayFrom(out, a, b, e, inside, out1) &&
             addTriAwayFrom(out, a, b, e, away, in1);
      }
      ok = ok && addTriAwayFrom(out, a, e, d, inside, out1) &&
           addTriAwayFrom(out, a, e, d, away, in1);
    }
  }
  return ok;
}

bool scene3dModelPillChunk(Scene3dMesh *out, const uint8_t colour[4]) {
  /* The piece's outline from above: the wall's outer face along the north
     edge, narrowing in towards the pillbox's middle, as a wedge of the
     wall is; and a smaller lump broken off its top. */
  static const float kOutline[4][2] = {
    { -0.13f, -0.12f }, { -0.06f, 0.10f }, { 0.07f, 0.10f }, { 0.14f, -0.12f }
  };
  static const float kLump[4][2] = {
    { -0.07f, -0.09f }, { -0.03f, 0.05f }, { 0.05f, 0.04f }, { 0.08f, -0.10f }
  };
  const float h = SCENE3D_PILL_CHUNK_HEIGHT;
  uint8_t dark[4];
  if (colour == NULL) colour = kGrey;
  darken(dark, colour, 0.18f);
  return addOutlineY(out, kOutline, 4, 0.0f, h * 0.72f, colour) &&
         addOutlineY(out, kLump, 4, h * 0.72f, h, dark);
}

/* A bubble in a swamp's standing water, stage by stage: a low dome a unit
 * across that swells taller as it comes up, and is a little paler and
 * glossier at its crown. */
static bool bubble(Scene3dMesh *out, int stage) {
  const uint8_t *skin = fxColour(SCENE3D_PALI_FX_BUBBLE);
  uint8_t crown[4];
  float tall, part;
  int k;
  if (stage < 0) stage = 0;
  if (stage > SCENE3D_BUBBLE_STAGES - 1) stage = SCENE3D_BUBBLE_STAGES - 1;
  part = (float)(stage + 1) / (float)SCENE3D_BUBBLE_STAGES;
  tall = 0.18f + 0.30f * part;
  for (k = 0; k < 3; k++) {
    int c = (int)skin[k] + 30 + 20 * stage;
    crown[k] = (uint8_t)(c > 255 ? 255 : c);
  }
  crown[3] = 255;
  return scene3dMeshAddFrustum(out, 0.0f, 0.0f, -0.05f, tall * 0.55f, 0.5f,
                               0.36f, 8, 0.0f, skin, 0) &&
         scene3dMeshAddFrustum(out, 0.0f, 0.0f, tall * 0.55f, tall, 0.36f,
                               0.0f, 8, 0.0f, crown, 0);
}

bool scene3dModelRipple(Scene3dMesh *out, int param) {
  if (param >= SCENE3D_RIPPLE_BUBBLE &&
      param < SCENE3D_RIPPLE_BUBBLE + SCENE3D_BUBBLE_STAGES) {
    return bubble(out, param - SCENE3D_RIPPLE_BUBBLE);
  }
  const uint8_t *kWhite = fxColour(SCENE3D_PALI_FX_RIPPLE);
  const uint8_t *kTrough = fxColour(SCENE3D_PALI_FX_RIPPLE_TROUGH);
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
  return scene3dModelWreckPart(out, 0);
}

bool scene3dModelWreckPart(Scene3dMesh *out, int part) {
  static const uint8_t kChar[4] = { 34, 31, 30, 255 };
  static const uint8_t kAsh[4] = { 62, 58, 54, 255 };
  static const float hull[7][2] = {
    { -0.38f, 0.11f }, { -0.32f, 0.04f }, { 0.36f, 0.04f }, { 0.38f, 0.10f },
    { 0.38f, 0.20f },  { -0.14f, 0.22f }, { -0.38f, 0.15f }
  };
  Scene3dMesh top;
  float m[16], lean[16];
  bool ok = true;

  /* A burnt hull sunk on what is left of its tracks, the turret thrown off
     its ring and lying askew with the barrel down. Nothing of the owner's
     colour is left, so it cannot be taken for a tank. Broken in two, the
     hull is left without its turret, and the turret is drawn on its own
     round its middle. */
  if (part != SCENE3D_WRECK_TOP) {
    ok = addProfileX(out, hull, 7, -0.19f, 0.19f, kChar) &&
         addBox(out, -0.31f, 0.0f, -0.36f, -0.18f, 0.10f, 0.30f, kAsh) &&
         addBox(out, 0.18f, 0.0f, -0.30f, 0.31f, 0.08f, 0.38f, kAsh) &&
         scene3dMeshAddFrustum(out, 0.0f, 0.04f, 0.20f, 0.225f, 0.13f, 0.12f,
                               6, 0.0f, kAsh, SCENE3D_CAP_END);
    if (part == SCENE3D_WRECK_HULL) return ok;
  }
  scene3dMeshInit(&top);
  ok = ok && addBox(&top, -0.14f, 0.0f, -0.17f, 0.14f, 0.10f, 0.17f, kChar) &&
       addBox(&top, -0.02f, 0.03f, -0.46f, 0.02f, 0.07f, -0.17f, kAsh);
  if (part == SCENE3D_WRECK_TOP) {
    uint32_t first = out->vertCount;
    ok = ok && scene3dMeshAppend(out, &top, NULL, NULL) &&
         scene3dMeshCentreFrom(out, first, NULL);
    scene3dMeshFree(&top);
    return ok;
  }
  scene3dMatModel(m, 0.17f, 0.17f, -0.05f, 0.9f, 1.0f);
  scene3dModelLeanMatrix(lean, -0.30f, 0.35f);
  scene3dMatMul(m, m, lean);
  ok = ok && scene3dMeshAppend(out, &top, m, NULL);
  scene3dMeshFree(&top);
  return ok;
}

bool scene3dModelWreckSplit(Scene3dMesh *out, uint32_t firstVert,
                            uint32_t firstIndex, int part) {
  float lo, hi, cut;
  uint32_t i;
  if (part != SCENE3D_WRECK_HULL && part != SCENE3D_WRECK_TOP) {
    return part == 0;
  }
  if (firstVert >= out->vertCount) return false;
  lo = hi = out->verts[firstVert].pos[1];
  for (i = firstVert + 1; i < out->vertCount; i++) {
    float y = out->verts[i].pos[1];
    if (y < lo) lo = y;
    if (y > hi) hi = y;
  }
  static const uint8_t kInside[4] = SCENE3D_WRECK_CUT_RGBA;
  Scene3dMesh whole;
  bool ok;
  cut = lo + (hi - lo) * SCENE3D_WRECK_CUT_SHARE;
  /* As it was, to tell the holes the cut makes from any it had. */
  scene3dMeshInit(&whole);
  if (!scene3dMeshAppend(&whole, out, NULL, NULL)) return false;
  ok = scene3dMeshKeepPart(out, firstVert, firstIndex, cut,
                           part == SCENE3D_WRECK_TOP) != 0 &&
       scene3dMeshCloseHoles(out, firstIndex, &whole, firstIndex, kInside,
                             NULL);
  scene3dMeshFree(&whole);
  return ok && (part != SCENE3D_WRECK_TOP ||
                scene3dMeshCentreFrom(out, firstVert, NULL));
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
       standing up at each corner. Round a pillbox only the posts: its top is
       open, so that from above the pillbox shows and is not taken for a
       wall. */
    const float deck = SCENE3D_SCAFFOLD_DECK;
    const int boards = (param & SCENE3D_SCAFFOLD_SMALL) ? 0 : 5;
    for (i = 0; i < boards && ok; i++) {
      float wide = 2.0f * half / (float)boards;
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
  const uint8_t *kHot = fxColour(SCENE3D_PALI_FX_SPARK_HOT);
  const uint8_t *kWarm = fxColour(SCENE3D_PALI_FX_SPARK_WARM);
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
  const uint8_t *kRamp[6];
  int i;
  for (i = 0; i < 6; i++) kRamp[i] = fxColour(SCENE3D_PALI_FX_HEAT_0 + i);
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
 * sides is not used. */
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
  const uint8_t *kDust = fxColour(SCENE3D_PALI_FX_BLAST_DUST);
  const uint8_t *kDustOld = fxColour(SCENE3D_PALI_FX_BLAST_DUST_OLD);
  const uint8_t *kSmokeNew = fxColour(SCENE3D_PALI_FX_BLAST_SMOKE_NEW);
  const uint8_t *kSmokeOld = fxColour(SCENE3D_PALI_FX_BLAST_SMOKE_OLD);
  const uint8_t *kSoot = fxColour(SCENE3D_PALI_FX_BLAST_SOOT_DARK);
  const uint8_t *kHalo = fxColour(SCENE3D_PALI_FX_BLAST_HALO);
  const uint8_t *kRingHot = fxColour(SCENE3D_PALI_FX_BLAST_RING_HOT);
  const uint8_t *kRingDust = fxColour(SCENE3D_PALI_FX_BLAST_RING_DUST);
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

/* Appends src to out turned so that its y axis points along `dir`, which
 * need not be of unit length, and its x axis stays level where it can. */
static bool appendAlong(Scene3dMesh *out, const Scene3dMesh *src,
                        const float dir[3]) {
  float m[16], y[3], x[3], z[3], len;
  int c;
  len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
  if (len < 1e-6f) return true;
  for (c = 0; c < 3; c++) y[c] = dir[c] / len;
  /* x = y cross up, or east where y is upright. */
  x[0] = -y[2];
  x[1] = 0.0f;
  x[2] = y[0];
  len = sqrtf(x[0] * x[0] + x[2] * x[2]);
  if (len < 1e-4f) {
    x[0] = 1.0f;
    x[2] = 0.0f;
    len = 1.0f;
  }
  x[0] /= len;
  x[2] /= len;
  z[0] = x[1] * y[2] - x[2] * y[1];
  z[1] = x[2] * y[0] - x[0] * y[2];
  z[2] = x[0] * y[1] - x[1] * y[0];
  memset(m, 0, sizeof m);
  for (c = 0; c < 3; c++) {
    m[c] = x[c];
    m[4 + c] = y[c];
    m[8 + c] = z[c];
  }
  m[15] = 1.0f;
  return scene3dMeshAppend(out, src, m, NULL);
}

/* A glowing tongue of `rgb` from the origin out along `dir` (any length)
 * `length` long and `r` wide at its widest, `swell` of the way out: it
 * widens from `r0` at the origin to r there and comes to a point, its alpha
 * a0 at the origin, held to `hold` of the way and fading to clear at the
 * point. */
static bool addJet(Scene3dMesh *out, const float dir[3], float length,
                   float r0, float r, float swell, float hold, int sides,
                   float turn, const uint8_t rgb[4], float a0) {
  Scene3dMesh cone;
  uint32_t first = out->vertCount, i;
  bool ok;
  scene3dMeshInit(&cone);
  ok = scene3dMeshAddFrustum(&cone, 0.0f, 0.0f, 0.0f, length * swell, r0, r,
                             sides, turn, rgb, 0) &&
       scene3dMeshAddFrustum(&cone, 0.0f, 0.0f, length * swell, length, r,
                             0.0f, sides, turn, rgb, 0);
  if (ok) {
    for (i = 0; i < cone.vertCount; i++) {
      float part = cone.verts[i].pos[1] / length;
      float a = part <= hold ? a0 : a0 * (1.0f - (part - hold) / (1.0f - hold));
      cone.verts[i].rgba[3] = (uint8_t)(a < 0.0f ? 0.0f : a > 254.0f ? 254.0f : a);
    }
    ok = appendAlong(out, &cone, dir);
  }
  scene3dMeshFree(&cone);
  if (ok) {
    for (i = first; i < out->vertCount; i++) {
      out->verts[i].tag[0] = SCENE3D_MATERIAL_GLOW;
      out->verts[i].tag[1] = 0.0f;
    }
  }
  return ok;
}

/* The muzzle flash at ultra quality (SCENE3D_FLASH_FULL + stage): a long
 * hard-edged tongue of white-yellow fire straight out along the barrel's
 * line (north), far brighter than white, in a sheath of orange; a ragged
 * orange burst round the muzzle of soft lobes and short spikes thrown out
 * forward and to the sides; a jet out of each side of the muzzle brake,
 * swept a little back; and a white heart. It shrinks, shortens and cools
 * with its stage. The smoke it leaves is the entity builder's. */
static bool flashFull(Scene3dMesh *out, int stage) {
  const uint8_t *kCore = fxColour(SCENE3D_PALI_FX_FLASH_CORE);
  const uint8_t *kSheath = fxColour(SCENE3D_PALI_FX_FLASH_SHEATH);
  const uint8_t *kBurst = fxColour(SCENE3D_PALI_FX_FLASH_BURST);
  const uint8_t *kJet = fxColour(SCENE3D_PALI_FX_FLASH_JET);
  const uint8_t *kWhite = fxColour(SCENE3D_PALI_FX_FLASH_WHITE);
  static const float kSize[SCENE3D_MUZZLE_FLASH_STAGES] = { 1.0f, 0.78f, 0.48f };
  static const float kLong[SCENE3D_MUZZLE_FLASH_STAGES] = { 1.0f, 0.85f, 0.45f };
  float size, len, cool, dir[3];
  bool ok = true;
  int i;

  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_MUZZLE_FLASH_STAGES) stage = SCENE3D_MUZZLE_FLASH_STAGES - 1;
  size = kSize[stage];
  len = kLong[stage];
  cool = (float)stage / (float)(SCENE3D_MUZZLE_FLASH_STAGES - 1);

  /* The ragged burst: soft lobes of orange fire round the muzzle, each its
     own size and way out, cooler the further out. */
  for (i = 0; i < 8 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 7717u);
    float a = 2.0f * PI_F * (float)i / 8.0f + (bitsUnit(h, 0) - 0.5f) * 0.7f;
    float reach = (0.07f + 0.11f * bitsUnit(h, 8)) * size;
    uint8_t col[4];
    heatColour(col, 0.78f - 0.25f * bitsUnit(h, 16) - 0.3f * cool);
    ok = addLobe(out, cosf(a) * reach, sinf(a) * reach * 0.8f, -0.02f,
                 (0.055f + 0.05f * bitsUnit(h, 24)) * size, 6,
                 bitsUnit(h, 4) * 3.0f, col, 215.0f - 60.0f * cool, true);
  }
  /* Spikes of the burst thrown out forward and to the sides. */
  for (i = 0; i < 7 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 9091u);
    float round = 2.0f * PI_F * (float)i / 7.0f + bitsUnit(h, 0) * 0.6f;
    float off = 0.55f + 0.55f * bitsUnit(h, 8); /* radians off the line */
    dir[0] = cosf(round) * sinf(off);
    dir[1] = sinf(round) * sinf(off) * 0.8f;
    dir[2] = -cosf(off);
    ok = addJet(out, dir, (0.16f + 0.16f * bitsUnit(h, 16)) * size,
                0.012f * size, 0.030f * size, 0.3f, 0.2f, 4,
                bitsUnit(h, 24), kBurst, 200.0f - 60.0f * cool);
  }
  /* The muzzle brake's jets, out of each side and swept a little back. */
  for (i = 0; i < 2 && ok; i++) {
    float side = i == 0 ? 1.0f : -1.0f;
    dir[0] = side;
    dir[1] = 0.10f;
    dir[2] = 0.32f;
    ok = addJet(out, dir, 0.30f * size, 0.020f * size, 0.060f * size, 0.35f,
                0.25f, 6, 0.3f, kJet, 230.0f - 70.0f * cool) &&
         addJet(out, dir, 0.17f * size, 0.010f * size, 0.030f * size, 0.3f,
                0.45f, 5, 0.0f, kCore, 240.0f - 80.0f * cool);
  }
  /* The tongue: an orange sheath and inside it the white-yellow core,
     narrow at the muzzle, swelling and coming to a point well ahead. */
  dir[0] = 0.0f;
  dir[1] = 0.0f;
  dir[2] = -1.0f;
  ok = ok &&
       addJet(out, dir, 0.85f * len, 0.05f * size, 0.16f * size, 0.30f,
              0.15f, 8, 0.2f, kSheath, 180.0f - 50.0f * cool) &&
       addJet(out, dir, 1.10f * len, 0.034f * size, 0.088f * size, 0.28f,
              0.55f, 8, 0.0f, kCore, 254.0f);
  /* The white heart at the muzzle, far brighter than white. */
  return ok &&
         addLobe(out, 0.0f, 0.0f, 0.04f, 0.12f * size, 8, 0.0f, kWhite,
                 254.0f, true) &&
         addLobe(out, 0.0f, 0.0f, 0.05f, 0.065f * size, 8, 0.4f, kWhite,
                 254.0f, true);
}

/* The flash on the ground under a gun at ultra quality
 * (SCENE3D_FLASH_GROUND + stage): a warm glow lying on the ground round the
 * origin and dust kicked up off it, low and wide. */
static bool flashGround(Scene3dMesh *out, int stage) {
  const uint8_t *kGlow = fxColour(SCENE3D_PALI_FX_FLASH_GLOW);
  const uint8_t *kKicked = fxColour(SCENE3D_PALI_FX_FLASH_KICKED);
  bool ok;
  int i;
  float t;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_FLASH_GROUND_STAGES) stage = SCENE3D_FLASH_GROUND_STAGES - 1;
  t = (float)stage / (float)SCENE3D_FLASH_GROUND_STAGES;
  ok = addGroundRing(out, 0.015f, 0.0f, 0.10f, 0.55f + 0.25f * t, 14, kGlow,
                     70.0f * (1.0f - 0.6f * t), true);
  for (i = 0; i < 5 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 3331u);
    float x = ((float)i - 2.0f) * (0.10f + 0.06f * t) +
              (bitsUnit(h, 0) - 0.5f) * 0.05f;
    ok = addRisingLobe(out, x, 0.0f, 0.04f + 0.05f * t + 0.03f * bitsUnit(h, 8),
                       -0.02f * (float)i, (0.08f + 0.06f * t) *
                                              (0.8f + 0.4f * bitsUnit(h, 16)),
                       bitsUnit(h, 24) * 3.0f, kKicked, 110.0f - 30.0f * t,
                       false);
  }
  return ok;
}

/* The splash at ultra quality: SCENE3D_SPLASH_FULL + stage, or for a tank
 * going down SCENE3D_SPLASH_BIG + stage. */
static bool splashFull(Scene3dMesh *out, bool big, int stage) {
  const uint8_t *kSpray = fxColour(SCENE3D_PALI_FX_SPLASH_SPRAY);
  const uint8_t *kMist = fxColour(SCENE3D_PALI_FX_SPLASH_MIST);
  const uint8_t *kFoam = fxColour(SCENE3D_PALI_FX_SPLASH_FOAM);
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
  const uint8_t *kOuter = fxColour(SCENE3D_PALI_FX_FIRE_OUTER);
  const uint8_t *kMiddle = fxColour(SCENE3D_PALI_FX_FIRE_MIDDLE);
  const uint8_t *kCore = fxColour(SCENE3D_PALI_FX_FIRE_CORE);
  const uint8_t *kHalo = fxColour(SCENE3D_PALI_FX_FIRE_HALO);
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
 * at first and thinning slowly as it spreads, and as much thinner again as
 * the colour's alpha is below 255. */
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
  alpha = (150.0f * (1.0f - t) * (1.0f - t * 0.45f) + 14.0f) *
          ((float)colour[3] / 255.0f);
  return addLobe(out, -r * 0.55f, 0.0f, 0.0f, r * 0.85f, 6, 0.7f + (float)stage,
                 low, alpha * 0.85f, false) &&
         addLobe(out, r * 0.55f, -r * 0.05f, 0.01f, r * 0.80f, 6,
                 1.9f + (float)stage, low, alpha * 0.80f, false) &&
         addLobe(out, 0.0f, r * 0.30f, 0.02f, r, 6, 2.6f + (float)stage, high,
                 alpha, false);
}

/* The colour of a billow of fire `heat` hot: the colour of fire that hot,
 * darker the cooler, since it glows several times over and would otherwise
 * be drawn near white however cool. */
static void fireColour(uint8_t out[4], float heat) {
  uint8_t hot[4], black[4] = { 0, 0, 0, 255 };
  heatColour(hot, heat);
  mixRgb(out, black, hot, 0.36f + 0.50f * clampUnit(heat));
}

/* How thick a smoke billow (SCENE3D_PUFF_BILLOW) is at its middle, part of
 * the way through its stages. A billow of fire ends as thick as a smoke
 * billow SCENE3D_BILLOW_AFTER_FIRE stages in. */
static float billowAlpha(float part) {
  float left = 1.0f - clampUnit(part);
  return 8.0f + 205.0f * powf(left, 1.3f);
}

/* Where the lobes of a billow lie round its middle, in its radii, and how
 * big each is: a big middle and smaller lobes round it. */
static const float kBillowLobe[5][3] = {
  { 0.00f, 0.00f, 0.60f }, { -0.42f, -0.16f, 0.47f }, { 0.43f, -0.10f, 0.46f },
  { -0.20f, 0.38f, 0.45f }, { 0.26f, 0.35f, 0.43f }
};

/* A billow of fire at ultra quality (SCENE3D_PUFF_FIRE + stage), about a
 * radius of 1 round the origin: five soft lobes that cool with the stage
 * from white-yellow through orange to deep red, the outer ones first, each
 * turning to smoke in `colour` round a last ember as it cools, until at the
 * last stage it is all smoke. Every lobe is `thick` times as thick: 1, or
 * SCENE3D_FIRE_THIN_ALPHA for SCENE3D_PUFF_FIRE_THIN. */
static bool puffFire(Scene3dMesh *out, const uint8_t colour[4], int stage,
                     float thick) {
  float t, base, smokeAlpha;
  bool ok = true;
  int i;
  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_FIRE_STAGES) stage = SCENE3D_FIRE_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_FIRE_STAGES - 1);
  base = 1.02f - 1.12f * t;
  smokeAlpha = billowAlpha((float)SCENE3D_BILLOW_AFTER_FIRE /
                           (float)(SCENE3D_BILLOW_STAGES - 1));
  /* The outer lobes behind the middle one, so the middle burns through. */
  for (i = 4; i >= 0 && ok; i--) {
    uint32_t h = mixBits((uint32_t)i, 4421u);
    float x = kBillowLobe[i][0] * (1.0f + 0.15f * t);
    float y = kBillowLobe[i][1] * (1.0f + 0.15f * t);
    float r = kBillowLobe[i][2] * (1.0f + 0.10f * t);
    float z = i == 0 ? 0.03f : -0.01f * (float)i;
    float heat = base - (i == 0 ? 0.0f : 0.16f) - 0.05f * bitsUnit(h, 0);
    float turn = bitsUnit(h, 8) * 3.0f + (float)stage * 0.37f;
    uint8_t col[4];
    if (heat > 0.40f) {
      fireColour(col, heat);
      ok = addLobe(out, x, y, z, r, 6, turn, col, 232.0f * thick, true);
      if (ok && i == 0) {
        /* A hotter heart, so the billow reads as fire rolling out of it. */
        fireColour(col, heat + 0.08f);
        ok = addLobe(out, x - r * 0.08f, y + r * 0.08f, z + 0.005f, r * 0.80f,
                     6, turn, col, 110.0f * thick, true);
      }
    } else if (heat > -0.10f) {
      /* Smoke gathering over the cooling fire as thick as the fire goes
         thin, the two the same size, the heart's fire lasting longest. */
      float share = clampUnit((0.40f - heat) / 0.50f);
      fireColour(col, heat > 0.0f ? heat : 0.0f);
      ok = addLobe(out, x, y, z - 0.004f, r * (i == 0 ? 0.85f : 1.0f), 6, turn,
                   col,
                   232.0f * thick * (1.0f - share * (i == 0 ? 0.6f : 0.9f)),
                   true);
      darken(col, colour, 0.18f * (1.0f - share));
      ok = ok && addLobe(out, x, y + r * 0.08f, z, r * 1.12f, 6, turn, col,
                         smokeAlpha * thick * share * (i == 0 ? 0.8f : 1.0f),
                         false);
    } else {
      ok = addLobe(out, x, y + r * 0.08f, z, r * 1.12f, 6, turn, colour,
                   smokeAlpha * thick, false);
    }
  }
  return ok;
}

/* A billow of smoke at ultra quality (SCENE3D_PUFF_BILLOW + stage), about a
 * radius of 1 round the origin: four soft lobes in `colour`, darker
 * underneath, which thin, spread and pale with the stage. */
static bool puffBillow(Scene3dMesh *out, const uint8_t colour[4], int stage) {
  const uint8_t *kPale = fxColour(SCENE3D_PALI_FX_BILLOW_PALE);
  float t, alpha;
  uint8_t col[4], low[4], high[4];
  bool ok = true;
  int i;
  if (colour == NULL) colour = kGrey;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_BILLOW_STAGES) stage = SCENE3D_BILLOW_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_BILLOW_STAGES - 1);
  alpha = billowAlpha(t);
  mixRgb(col, colour, kPale, 0.55f * t);
  darken(low, col, 0.12f);
  lighten(high, col, 0.07f);
  for (i = 3; i >= 0 && ok; i--) {
    float spread = 1.0f + 0.30f * t;
    const uint8_t *c = i == 0 ? col : kBillowLobe[i][1] < 0.0f ? low : high;
    ok = addLobe(out, kBillowLobe[i][0] * spread, kBillowLobe[i][1] * spread,
                 i == 0 ? 0.02f : -0.01f * (float)i,
                 kBillowLobe[i][2] * (1.0f + 0.12f * t), 6,
                 (float)i * 1.3f + (float)stage * 0.29f, c,
                 alpha * (i == 0 ? 1.0f : 0.86f), false);
  }
  return ok;
}

/* The heart of a burning blast at ultra quality (SCENE3D_BLAST_HEART +
 * stage), about a radius of 1 round the origin: a wide faint glow round
 * three glowing lobes, cooling from yellow to deep red and thinning with
 * the stage. */
static bool blastHeart(Scene3dMesh *out, int stage) {
  float t;
  uint8_t col[4];
  bool ok;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  t = (float)stage / (float)(SCENE3D_EXPLOSION_STAGES - 1);
  fireColour(col, 0.62f - 0.55f * t);
  ok = addLobe(out, 0.0f, 0.05f, -0.05f, 1.0f, 8, 0.0f, col,
               70.0f * (1.0f - 0.7f * t), true);
  fireColour(col, 0.90f - 0.70f * t);
  ok = ok &&
       addLobe(out, -0.24f, -0.08f, 0.0f, 0.34f, 6, 1.1f, col,
               215.0f - 110.0f * t, true) &&
       addLobe(out, 0.26f, 0.02f, 0.0f, 0.32f, 6, 2.3f, col,
               215.0f - 110.0f * t, true);
  heatColour(col, 1.0f - 0.65f * t);
  return ok && addLobe(out, 0.0f, 0.10f, 0.02f, 0.40f, 6, 0.6f, col,
                       225.0f - 110.0f * t, true);
}

/* Where a streamer thrown out of a big blast is `time` seconds after it was
 * thrown (streamersFlying): out from the origin and up on an arc,
 * stopped where it comes down to `ground`. */
static void streamerAt(float out[3], uint32_t h, float time, float ground) {
  float turn = bitsUnit(h, 0) * 2.0f * PI_F;
  float rise = 0.60f + 0.60f * bitsUnit(h, 8);
  float speed = 2.6f + 1.4f * bitsUnit(h, 16);
  (void)thrownAt(out, speed, rise, turn, 3.6f, ground, time);
}

/* The streamers a big blast throws at ultra quality (SCENE3D_MODEL_DEBRIS
 * with SCENE3D_STREAMERS + stage, SCENE3D_STREAMER_STEP seconds a stage):
 * eleven bright burning heads flung out from the origin on arcs, each
 * burning out in its own time, with a short hot tail and behind it a thin
 * line of smoke along the way it came, which spreads and fades. Nothing
 * goes under SCENE3D_STREAMER_GROUND. */
static bool streamersFlying(Scene3dMesh *out, int stage) {
  const uint8_t *kTrail = fxColour(SCENE3D_PALI_FX_STREAMER);
  const int segs = 5;
  float time;
  bool ok = true;
  int i, k;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_STREAMER_STAGES) stage = SCENE3D_STREAMER_STAGES - 1;
  time = ((float)stage + 0.5f) * SCENE3D_STREAMER_STEP;
  /* Eleven, which keeps the whole under the drawer's batching limit. */
  for (i = 0; i < 11 && ok; i++) {
    uint32_t h = mixBits((uint32_t)i, 6007u);
    float burns = 0.9f + 0.8f * bitsUnit(h, 24);
    float from = time - 0.8f > 0.0f ? time - 0.8f : 0.0f;
    float head = time < burns + 0.1f ? time : burns + 0.1f;
    float at[3], prev[3];
    /* The line of smoke from where the trail starts up to the head. */
    if (head > from) {
      streamerAt(prev, h, from, SCENE3D_STREAMER_GROUND);
      for (k = 1; k <= segs && ok; k++) {
        float when = from + (head - from) * (float)k / (float)segs;
        float age = time - when;
        uint32_t seg = out->vertCount;
        streamerAt(at, h, when, SCENE3D_STREAMER_GROUND);
        ok = addRod(out, prev, at, 0.005f + 0.014f * age, kTrail);
        if (ok) {
          setUnlit(out, seg);
          setAlpha(out, seg, (int)(110.0f * clampUnit(1.0f - age / 0.85f)));
        }
        memcpy(prev, at, sizeof prev);
      }
    }
    if (!ok || time >= burns) continue;
    /* The burning head and its hot tail. */
    {
      float tail[3];
      float part = time / burns;
      uint8_t col[4];
      uint32_t seg = out->vertCount;
      streamerAt(at, h, time, SCENE3D_STREAMER_GROUND);
      streamerAt(tail, h, time - 0.09f > 0.0f ? time - 0.09f : 0.0f,
                 SCENE3D_STREAMER_GROUND);
      heatColour(col, 1.0f - 0.55f * part);
      ok = addRod(out, tail, at, 0.008f, col);
      if (ok) {
        setGlow(out, seg);
        setAlpha(out, seg, 170);
        seg = out->vertCount;
        ok = addGem(out, at[0], at[1], at[2], 0.030f * (1.0f - 0.4f * part),
                    0.030f, 3, bitsUnit(h, 4), col);
      }
      if (ok) {
        setGlow(out, seg);
        setAlpha(out, seg, 240);
      }
    }
  }
  return ok;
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

int scene3dModelLanderAlpha(int fade) {
  if (fade <= 0) return 255;
  if (fade > SCENE3D_LANDER_FADES - 1) fade = SCENE3D_LANDER_FADES - 1;
  return 255 - (255 * fade) / SCENE3D_LANDER_FADES;
}

void scene3dModelFadeFrom(Scene3dMesh *out, uint32_t first, int alpha) {
  uint32_t i;
  if (out == NULL || alpha >= 255) return;
  if (alpha < 0) alpha = 0;
  for (i = first; i < out->vertCount; i++) {
    uint8_t *a = &out->verts[i].rgba[3];
    *a = (uint8_t)(((unsigned)*a * (unsigned)alpha + 127u) / 255u);
  }
}

int scene3dModelBirdAlpha(int fade) {
  if (fade <= 0) return 255;
  if (fade > SCENE3D_BIRD_FADES - 1) fade = SCENE3D_BIRD_FADES - 1;
  return 230 - 60 * fade;
}

/* The duck sitting on the water, y = 0 its waterline: a plump body riding
 * low, its tail up a little, a darker head on a short neck, and its wings
 * folded along its back. */
static bool birdSitting(Scene3dMesh *out) {
  const uint8_t *body = fxColour(SCENE3D_PALI_FX_DUCK);
  const uint8_t *head = fxColour(SCENE3D_PALI_FX_DUCK_HEAD);
  static const float kChest[3] = { 0.0f, 0.012f, -0.055f };
  static const float kRump[3] = { 0.0f, 0.016f, 0.050f };
  static const float kMiddle[3] = { 0.0f, 0.010f, 0.0f };
  static const float kNeck[3] = { 0.0f, 0.026f, -0.040f };
  static const float kCrown[3] = { 0.0f, 0.058f, -0.058f };
  static const float kBill[3] = { 0.0f, 0.046f, -0.088f };
  uint8_t back[4];
  bool ok;
  int side, k;
  for (k = 0; k < 3; k++) back[k] = (uint8_t)(body[k] * 3 / 4);
  back[3] = 255;
  ok = addSpike(out, kMiddle, kChest, 0.024f, body) &&
       addSpike(out, kMiddle, kRump, 0.022f, body) &&
       addSpike(out, kNeck, kCrown, 0.012f, head) &&
       addSpike(out, kCrown, kBill, 0.007f, head);
  for (side = 0; side < 2 && ok; side++) {
    float s = side == 0 ? 1.0f : -1.0f;
    float front[3] = { s * 0.014f, 0.030f, -0.026f };
    float rear[3] = { s * 0.010f, 0.032f, 0.020f };
    float tip[3] = { s * 0.008f, 0.034f, 0.056f };
    ok = addWing(out, front, rear, tip, 0.006f, back);
  }
  return ok;
}

bool scene3dModelBird(Scene3dMesh *out, int param) {
  static const uint8_t kFeather[4] = { 52, 46, 42, 255 };
  static const float kHead[3] = { 0.0f, 0.0f, -0.075f };
  static const float kTail[3] = { 0.0f, 0.005f, 0.065f };
  static const float kMiddle[3] = { 0.0f, 0.0f, 0.0f };
  const uint8_t *body = kFeather, *wing = kFeather;
  float span = 0.12f, root = 0.028f, thick = 0.014f;
  uint32_t first = out->vertCount, wings;
  bool rest = param == SCENE3D_BIRD_REST || param == SCENE3D_BIRD_GULL_REST ||
              param == SCENE3D_BIRD_DUCK_REST;
  bool gull = false, duck = false;
  float raise;
  int flap, fade, side;
  bool ok;

  if (param == SCENE3D_BIRD_SITTING) return birdSitting(out);
  if (param == SCENE3D_BIRD_GULL_REST) {
    gull = true;
    param = 0;
  } else if (param == SCENE3D_BIRD_DUCK_REST) {
    duck = true;
    param = 0;
  } else if (param >= SCENE3D_BIRD_GULL && param < SCENE3D_BIRD_DUCK) {
    gull = true;
    param -= SCENE3D_BIRD_GULL;
  } else if (param >= SCENE3D_BIRD_DUCK && param < SCENE3D_BIRD_SITTING) {
    duck = true;
    param -= SCENE3D_BIRD_DUCK;
  } else if (rest || param < 0 || param >= SCENE3D_BIRD_PARAMS) {
    param = 0;
  }
  if (gull) {
    /* Long narrow wings and a pale body. */
    body = fxColour(SCENE3D_PALI_FX_GULL);
    wing = fxColour(SCENE3D_PALI_FX_GULL_WING);
    span = 0.19f;
    root = 0.022f;
    thick = 0.015f;
  } else if (duck) {
    /* A plump body on short quick wings. */
    body = fxColour(SCENE3D_PALI_FX_DUCK);
    wing = body;
    span = 0.10f;
    root = 0.030f;
    thick = 0.021f;
  }
  flap = param % SCENE3D_BIRD_FLAPS;
  fade = param / SCENE3D_BIRD_FLAPS;
  raise = rest ? 0.0f : kBirdRaise[flap];
  ok = addSpike(out, kMiddle, kHead, thick, body) &&
       addSpike(out, kMiddle, kTail, thick * 0.86f, body);
  if (ok && duck) {
    /* Its darker head, out in front. */
    static const float kNeck[3] = { 0.0f, 0.004f, -0.060f };
    static const float kBill[3] = { 0.0f, 0.002f, -0.105f };
    ok = addSpike(out, kNeck, kBill, 0.012f,
                  fxColour(SCENE3D_PALI_FX_DUCK_HEAD));
  }
  wings = out->vertCount;
  for (side = 0; side < 2 && ok; side++) {
    float s = side == 0 ? 1.0f : -1.0f;
    float front[3] = { s * 0.010f, 0.0f, -root };
    float back[3] = { s * 0.010f, 0.0f, 0.022f };
    float tip[3];
    tip[0] = s * (0.010f + span * cosf(raise));
    tip[1] = span * sinf(raise);
    tip[2] = 0.025f;
    ok = addWing(out, front, back, tip, 0.006f, wing);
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
  out->flagScale = 1.0f;
  out->aerial = true;
  out->exhaust = true;
  out->gunTurns = true;
  out->gunPivotHeight = SCENE3D_TANK_MUZZLE_HEIGHT;
  out->gunPivotAhead = SCENE3D_GUN_PIVOT_AHEAD;
  out->topRest = SCENE3D_WRECK_TOP_REST;
}

bool scene3dMeshGunPivot(const Scene3dMesh *mesh, float *height,
                         float *ahead) {
  float back = 0.0f, lo = 0.0f, hi = 0.0f;
  bool any = false;
  uint32_t i;
  if (mesh == NULL) return false;
  for (i = 0; i < mesh->vertCount; i++) {
    const Scene3dVertex *v = &mesh->verts[i];
    if (!SCENE3D_VERTEX_NAMED(v) ||
        fabsf(SCENE3D_VERTEX_MATERIAL(v->tag[0]) - SCENE3D_MATERIAL_GUN) >
            0.5f) {
      continue;
    }
    if (!any || v->pos[2] > back) back = v->pos[2];
    if (!any || v->pos[1] < lo) lo = v->pos[1];
    if (!any || v->pos[1] > hi) hi = v->pos[1];
    any = true;
  }
  if (!any) return false;
  if (height != NULL) *height = (lo + hi) * 0.5f;
  if (ahead != NULL) *ahead = -back;
  return true;
}

bool scene3dMeshTurret(const Scene3dMesh *mesh, float pivot[2]) {
  uint32_t i;
  if (mesh == NULL) return false;
  for (i = 0; i < mesh->vertCount; i++) {
    float x, z;
    if (scene3dVertexTurretOf(&mesh->verts[i], &x, &z)) {
      if (pivot != NULL) {
        pivot[0] = x;
        pivot[1] = z;
      }
      return true;
    }
  }
  return false;
}

void scene3dMeshTurretOff(Scene3dMesh *mesh, uint32_t firstVert) {
  uint32_t i;
  for (i = firstVert; i < mesh->vertCount; i++) {
    scene3dVertexUnmarked(&mesh->verts[i], &mesh->verts[i]);
  }
}

/* The aerial of the miniature look (scene3dModelAerial with SCENE3D_MODEL_FULL
 * added): a whip a third as thick on a smaller mount, and a small pennant of
 * cloth in more strips, so that it waves along its length. The pieces are as
 * long as the plain aerial's and the pennant hangs as far under the tip. */
#define AERIAL_FULL_FOOT_R    0.0048f
#define AERIAL_FULL_TIP_R     0.0022f
#define AERIAL_FULL_MOUNT     0.024f
#define AERIAL_FULL_STRIPS    5
#define AERIAL_FULL_LONG      0.110f
#define AERIAL_FULL_TALL      0.046f
#define AERIAL_FULL_CLOTH     0.0025f

static bool aerialFull(Scene3dMesh *out, const uint8_t team[4], int param,
                       bool bare) {
  uint8_t whipCol[4], mountCol[4], tipCol[4];
  bool own = param >= SCENE3D_AERIAL_PIECES;
  int piece = param % SCENE3D_AERIAL_PIECES;
  float length = scene3dModelAerialPieceLength(own);
  float r0 = AERIAL_FULL_FOOT_R + (AERIAL_FULL_TIP_R - AERIAL_FULL_FOOT_R) *
                                      (float)piece / (float)SCENE3D_AERIAL_PIECES;
  float r1 = AERIAL_FULL_FOOT_R + (AERIAL_FULL_TIP_R - AERIAL_FULL_FOOT_R) *
                                      (float)(piece + 1) /
                                      (float)SCENE3D_AERIAL_PIECES;
  bool ok;
  int i;

  setRgb(whipCol, 40, 42, 44);
  setRgb(mountCol, 30, 30, 33);
  setRgb(tipCol, 22, 22, 24);
  ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f,
                             length + (piece + 1 < SCENE3D_AERIAL_PIECES
                                           ? r1 * 1.5f
                                           : 0.0f),
                             r0, r1, 4, PI_F * 0.25f, whipCol, SCENE3D_CAP_BOTH);
  if (ok && piece == 0) {
    /* A round base with a spring over it. */
    ok = scene3dMeshAddFrustum(out, 0.0f, 0.0f, 0.0f, AERIAL_FULL_MOUNT * 0.6f,
                               AERIAL_FULL_MOUNT * 0.55f,
                               AERIAL_FULL_MOUNT * 0.45f, 6, 0.0f, mountCol,
                               SCENE3D_CAP_BOTH) &&
         scene3dMeshAddFrustum(out, 0.0f, 0.0f, AERIAL_FULL_MOUNT * 0.6f,
                               AERIAL_FULL_MOUNT * 1.6f, r0 * 2.2f, r0 * 1.6f, 6,
                               0.0f, mountCol, SCENE3D_CAP_BOTH);
  }
  if (!ok || piece != SCENE3D_AERIAL_PIECES - 1) return ok;
  /* A small ball at the tip. */
  ok = addGem(out, 0.0f, length, 0.0f, r1 * 1.8f, r1 * 1.8f, 4, 0.0f, tipCol);
  if (bare) return ok;
  /* The pennant streams back from the whip in strips the drawer waves as
     cloth: its top level, its lower edge slanting up to a point. */
  for (i = 0; i < AERIAL_FULL_STRIPS && ok; i++) {
    const float top = length - SCENE3D_AERIAL_PENNANT_DROP - r1 * 2.0f;
    const float strip = AERIAL_FULL_LONG / (float)AERIAL_FULL_STRIPS;
    float z0 = strip * (float)i, z1 = strip * (float)(i + 1);
    float h0 = AERIAL_FULL_TALL * (1.0f - 0.92f * z0 / AERIAL_FULL_LONG);
    float h1 = AERIAL_FULL_TALL * (1.0f - 0.92f * z1 / AERIAL_FULL_LONG);
    float zy[4][2];
    uint32_t first = out->vertCount, k;
    zy[0][0] = z0;
    zy[0][1] = top - h0;
    zy[1][0] = z1;
    zy[1][1] = top - h1;
    zy[2][0] = z1;
    zy[2][1] = top;
    zy[3][0] = z0;
    zy[3][1] = top;
    ok = addProfileX(out, (const float (*)[2])zy, 4, -AERIAL_FULL_CLOTH,
                     AERIAL_FULL_CLOTH, team);
    for (k = first; ok && k < out->vertCount; k++) {
      float along = out->verts[k].pos[2];
      out->verts[k].tag[0] = SCENE3D_MATERIAL_CLOTH;
      out->verts[k].tag[1] = along > 0.0f ? along : 0.0f;
    }
  }
  return ok;
}

/* The flag a tank flies its player's picture on (SCENE3D_AERIAL_FLAG): a
 * rectangle of cloth in the picture's shape, in strips that the drawer waves
 * as it waves the pennant, white, with the picture's coordinates on every
 * vertex. In the miniature look (full) it is the size of that look's flag,
 * thinner and in more strips, and starts under the tip's ball. */
#define AERIAL_FLAG_STRIPS      4
#define AERIAL_FLAG_FULL_STRIPS 6

static bool aerialFlag(Scene3dMesh *out, bool full) {
  static const uint8_t cloth[4] = { SCENE3D_PAL_TANK_FLAG_CLOTH, 255 };
  const float longest = full ? SCENE3D_AERIAL_FLAG_FULL_LONG
                             : SCENE3D_AERIAL_FLAG_LONG;
  const float tall = longest * (float)SCENE3D_TANK_PICTURE_H /
                     (float)SCENE3D_TANK_PICTURE_W;
  const float half = full ? AERIAL_FULL_CLOTH : AERIAL_CLOTH_HALF;
  const int strips = full ? AERIAL_FLAG_FULL_STRIPS : AERIAL_FLAG_STRIPS;
  /* Half a pixel in from each edge, so that the picture's smooth sampling
     never reaches round to the far edge. */
  const float inU = 0.5f / (float)SCENE3D_TANK_PICTURE_W;
  const float inV = 0.5f / (float)SCENE3D_TANK_PICTURE_H;
  bool ok = true;
  int i;
  for (i = 0; i < strips && ok; i++) {
    float z0 = longest * (float)i / (float)strips;
    float z1 = longest * (float)(i + 1) / (float)strips;
    float zy[4][2];
    uint32_t first = out->vertCount, k;
    zy[0][0] = z0;
    zy[0][1] = -tall;
    zy[1][0] = z1;
    zy[1][1] = -tall;
    zy[2][0] = z1;
    zy[2][1] = 0.0f;
    zy[3][0] = z0;
    zy[3][1] = 0.0f;
    ok = addProfileX(out, (const float (*)[2])zy, 4, -half, half, cloth);
    for (k = first; ok && k < out->vertCount; k++) {
      Scene3dVertex *v = &out->verts[k];
      float along = v->pos[2] > 0.0f ? v->pos[2] : 0.0f;
      float down = -v->pos[1];
      v->uv[0] = inU + (1.0f - 2.0f * inU) * (along / longest);
      v->uv[1] = inV + (1.0f - 2.0f * inV) * (down / tall);
      v->tag[0] = SCENE3D_MATERIAL_CLOTH;
      v->tag[1] = along;
    }
  }
  /* The miniature whip's ball stands over the tip, so its flag starts under
     the ball, as its pennant does. */
  if (ok && full) {
    uint32_t k;
    for (k = 0; k < out->vertCount; k++) {
      out->verts[k].pos[1] -= AERIAL_FULL_TIP_R * 2.0f;
    }
  }
  return ok;
}

bool scene3dModelAerial(Scene3dMesh *out, const uint8_t team[4], int param) {
  uint8_t whipCol[4], mountCol[4];
  bool own, bare = false, full = param >= SCENE3D_MODEL_FULL;
  int piece;
  float length, r0, r1;
  bool ok;
  int i;

  if (full) param -= SCENE3D_MODEL_FULL;
  if (param == SCENE3D_AERIAL_FLAG) return aerialFlag(out, full);
  if (param >= SCENE3D_AERIAL_BARE &&
      param < SCENE3D_AERIAL_BARE + SCENE3D_AERIAL_PARAMS &&
      (param - SCENE3D_AERIAL_BARE) % SCENE3D_AERIAL_PIECES ==
          SCENE3D_AERIAL_PIECES - 1) {
    /* Only the top piece carries a pennant to leave off. */
    bare = true;
    param -= SCENE3D_AERIAL_BARE;
  }
  if (param < 0 || param >= SCENE3D_AERIAL_PARAMS) return false;
  if (team == NULL) team = kGrey;
  if (full) return aerialFull(out, team, param, bare);
  own = param >= SCENE3D_AERIAL_PIECES;
  piece = param % SCENE3D_AERIAL_PIECES;
  length = scene3dModelAerialPieceLength(own);
  r0 = AERIAL_FOOT_R + (AERIAL_TIP_R - AERIAL_FOOT_R) * (float)piece /
                           (float)SCENE3D_AERIAL_PIECES;
  r1 = AERIAL_FOOT_R + (AERIAL_TIP_R - AERIAL_FOOT_R) * (float)(piece + 1) /
                           (float)SCENE3D_AERIAL_PIECES;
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
  if (!ok || piece != SCENE3D_AERIAL_PIECES - 1 || bare) return ok;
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

/* ---- the fuller pillbox, base, boat, mine, shell and builder of the
 * miniature look ----
 *
 * Built from the fuller tank's parts (bevelled slabs, turned parts, faces cut
 * into cells) and then weathered by vertex colour (fmWear): each corner is
 * darkened in blotches and in streaks down upright faces, flecked with chips,
 * dusted low down and, on a damaged pillbox, scorched, all from value noise
 * of where it is, so that the corners of neighbouring faces agree. Faces to
 * be weathered are cut into cells (fmCoat) so that there are corners to
 * colour. The builders keep everything they work on in locals and in the
 * meshes they make, so that any thread may call them. */

typedef struct FmWear {
  float   stain;  /* how much darker its blotches are, 0..1 */
  float   streak; /* how far streaks down upright faces go to streakCol */
  float   chip;   /* how far its chips go to chipCol */
  float   dust;   /* how far dust at its foot goes to the dust colour */
  float   soot;   /* how far scorched patches go to black */
  float   foot;   /* the height dust lies up from */
  float   seed;   /* moves the noise, so that two parts are not alike */
  uint8_t streakCol[4];
  uint8_t chipCol[4];
} FmWear;

static float fmUnit(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

/* rgba moved a fraction t of the way to `to`, its alpha kept. */
static void fmMix(uint8_t rgba[4], const uint8_t to[4], float t) {
  int c;
  if (t <= 0.0f) return;
  if (t > 1.0f) t = 1.0f;
  for (c = 0; c < 3; c++) {
    rgba[c] = (uint8_t)((float)rgba[c] +
                        ((float)to[c] - (float)rgba[c]) * t + 0.5f);
  }
}

static void fmWearSet(FmWear *w, float stain, float streak, float chip,
                      float dust, float seed) {
  memset(w, 0, sizeof *w);
  w->stain = stain;
  w->streak = streak;
  w->chip = chip;
  w->dust = dust;
  w->seed = seed;
  setRgb(w->streakCol, 46, 42, 38);
  setRgb(w->chipCol, 212, 206, 192);
}

/* Weathers the vertices from `from` up to `to`. Vertices that glow, are
 * unlit, see-through or of any material but plain are left alone. */
static void fmWear(Scene3dMesh *m, uint32_t from, uint32_t to,
                   const FmWear *w) {
  static const uint8_t kDust[4] = { 148, 130, 100, 255 };
  static const uint8_t kSoot[4] = { 26, 23, 20, 255 };
  uint32_t i;
  if (to > m->vertCount) to = m->vertCount;
  for (i = from; i < to; i++) {
    Scene3dVertex *v = &m->verts[i];
    float x = v->pos[0], y = v->pos[1], z = v->pos[2], s = w->seed;
    float len = ftLength(v->normal), up, n, a;
    int c;
    if (SCENE3D_VERTEX_NAMED(v) ? v->tag[0] != SCENE3D_MATERIAL_PLAIN
                                : len < 0.5f) {
      continue;
    }
    if (v->rgba[3] != 255) continue;
    up = len > 1e-6f ? fabsf(v->normal[1]) / len : 1.0f;
    n = 0.6f * ftNoise(x * 6.0f + s, y * 6.0f + 2.1f, z * 6.0f - s) +
        0.4f * ftNoise(x * 15.0f - s, y * 15.0f + 4.7f, z * 15.0f + s);
    a = 1.0f - w->stain * fmUnit((n - 0.38f) * 2.4f);
    for (c = 0; c < 3; c++) {
      v->rgba[c] = (uint8_t)((float)v->rgba[c] * a + 0.5f);
    }
    if (w->streak > 0.0f && up < 0.75f) {
      a = ftNoise(x * 37.0f + z * 33.0f + s, y * 2.0f - s, 0.5f * s);
      fmMix(v->rgba, w->streakCol, w->streak * fmUnit((a - 0.5f) * 3.2f));
    }
    if (w->chip > 0.0f) {
      a = ftNoise(x * 43.0f + s, y * 43.0f + 1.7f, z * 43.0f - s);
      fmMix(v->rgba, w->chipCol, w->chip * fmUnit((a - 0.66f) * 4.0f));
    }
    if (w->dust > 0.0f) {
      a = fmUnit(1.0f - (y - w->foot) / 0.09f);
      fmMix(v->rgba, kDust, w->dust * a * a * (0.5f + 0.5f * up));
    }
    if (w->soot > 0.0f) {
      a = ftNoise(x * 8.0f + 31.0f + s, y * 8.0f, z * 8.0f + 17.0f);
      fmMix(v->rgba, kSoot, w->soot * fmUnit(0.2f + 1.8f * (a - 0.35f)));
    }
  }
}

/* A coat of one colour whose faces are cut into cells, for weathering. */
static TankCoat fmCoat(const uint8_t rgba[4]) {
  TankCoat c;
  coatSet(&c, rgba, rgba, rgba, true, 0.0f);
  return c;
}

/* A column-major matrix taking x along u, y along v and z along w, then
 * moving to at. */
static void fmBasis(float m[16], const float u[3], const float v[3],
                    const float w[3], const float at[3]) {
  int k;
  memset(m, 0, 16 * sizeof(float));
  for (k = 0; k < 3; k++) {
    m[k] = u[k];
    m[4 + k] = v[k];
    m[8 + k] = w[k];
    m[12 + k] = at[k];
  }
  m[15] = 1.0f;
}

/* A turn by `angle` radians about the unit axis a through the origin, then
 * a move to at. */
static void fmTurnAbout(float m[16], const float a[3], float angle,
                        const float at[3]) {
  float c = cosf(angle), s = sinf(angle), t = 1.0f - c;
  memset(m, 0, 16 * sizeof(float));
  m[0] = c + a[0] * a[0] * t;
  m[1] = a[1] * a[0] * t + a[2] * s;
  m[2] = a[2] * a[0] * t - a[1] * s;
  m[4] = a[0] * a[1] * t - a[2] * s;
  m[5] = c + a[1] * a[1] * t;
  m[6] = a[2] * a[1] * t + a[0] * s;
  m[8] = a[0] * a[2] * t + a[1] * s;
  m[9] = a[1] * a[2] * t - a[0] * s;
  m[10] = c + a[2] * a[2] * t;
  m[12] = at[0];
  m[13] = at[1];
  m[14] = at[2];
  m[15] = 1.0f;
}

static void fmMove(Scene3dMesh *m, uint32_t first, float dx, float dy,
                   float dz) {
  uint32_t i;
  for (i = first; i < m->vertCount; i++) {
    m->verts[i].pos[0] += dx;
    m->verts[i].pos[1] += dy;
    m->verts[i].pos[2] += dz;
  }
}

static float fmLowest(const Scene3dMesh *m, uint32_t first) {
  float low = 1e9f;
  uint32_t i;
  for (i = first; i < m->vertCount; i++) {
    if (m->verts[i].pos[1] < low) low = m->verts[i].pos[1];
  }
  return low;
}

/* A round bar from a to b, r0 at a and r1 at b, its ends closed. */
static bool fmTube(Scene3dMesh *out, const float a[3], const float b[3],
                   float r0, float r1, int sides, const uint8_t rgba[4]) {
  float d[3], pr[4][2], len;
  ftSub(d, b, a);
  len = ftLength(d);
  if (len < 1e-6f) return true;
  pr[0][0] = 0.0f;
  pr[0][1] = 0.0f;
  pr[1][0] = 0.0f;
  pr[1][1] = r0;
  pr[2][0] = len;
  pr[2][1] = r1;
  pr[3][0] = len;
  pr[3][1] = 0.0f;
  return ftLathe(out, a, d, (const float (*)[2])pr, 4, sides, 0.0f, rgba,
                 SCENE3D_MATERIAL_PLAIN, 0.0f);
}

/* The same with its ends open, for a limb whose ends are in a joint. */
static bool fmLimb(Scene3dMesh *out, const float a[3], const float b[3],
                   float r0, float r1, int sides, const uint8_t rgba[4]) {
  float d[3], pr[2][2], len;
  ftSub(d, b, a);
  len = ftLength(d);
  if (len < 1e-6f) return true;
  pr[0][0] = 0.0f;
  pr[0][1] = r0;
  pr[1][0] = len;
  pr[1][1] = r1;
  return ftLathe(out, a, d, (const float (*)[2])pr, 2, sides, 0.0f, rgba,
                 SCENE3D_MATERIAL_PLAIN, 0.0f);
}

static bool fmTubeXyz(Scene3dMesh *out, float x0, float y0, float z0,
                      float x1, float y1, float z1, float r, int sides,
                      const uint8_t rgba[4]) {
  float a[3], b[3];
  a[0] = x0;
  a[1] = y0;
  a[2] = z0;
  b[0] = x1;
  b[1] = y1;
  b[2] = z1;
  return fmTube(out, a, b, r, r, sides, rgba);
}

/* A ball of radius r round c, in `bands` bands from its foot to its top. */
static bool fmBall(Scene3dMesh *out, const float c[3], float r, int sides,
                   int bands, const uint8_t rgba[4]) {
  float pr[9][2], up[3] = { 0.0f, 1.0f, 0.0f };
  int k;
  if (bands > 8) bands = 8;
  for (k = 0; k <= bands; k++) {
    float a = PI_F * (float)k / (float)bands;
    pr[k][0] = -r * cosf(a);
    pr[k][1] = k == 0 || k == bands ? 0.0f : r * sinf(a);
  }
  return ftLathe(out, c, up, (const float (*)[2])pr, bands + 1, sides, 0.0f,
                 rgba, SCENE3D_MATERIAL_PLAIN, 0.0f);
}

/* A turned part standing upright on (x, y, z): profile is (height, radius)
 * pairs from its foot. */
static bool fmTurned(Scene3dMesh *out, float x, float y, float z,
                     const float (*profile)[2], int count, int sides,
                     const uint8_t rgba[4]) {
  return ftLatheAt(out, x, y, z, SCENE3D_AXIS_Y, 1.0f, profile, count, sides,
                   rgba);
}

/* A flat disc, or a ring from r0 out to r1, lying at height y round (x, z)
 * and facing up. */
static bool fmDisc(Scene3dMesh *out, float x, float y, float z, float r0,
                   float r1, int sides, const uint8_t rgba[4]) {
  float pr[2][2];
  pr[0][0] = 0.0f;
  pr[0][1] = r1;
  pr[1][0] = 0.0f;
  pr[1][1] = r0;
  return fmTurned(out, x, y, z, (const float (*)[2])pr, 2, sides, rgba);
}

/* A closed box of half sizes h placed through m. */
static bool fmBoxThrough(Scene3dMesh *out, float hx, float hy, float hz,
                         const float m[16], const uint8_t rgba[4]) {
  Scene3dMesh box;
  float lo[3], hi[3];
  bool ok;
  lo[0] = -hx;
  lo[1] = -hy;
  lo[2] = -hz;
  hi[0] = hx;
  hi[1] = hy;
  hi[2] = hz;
  scene3dMeshInit(&box);
  ok = scene3dMeshAddBox(&box, lo, hi, rgba, SCENE3D_FACE_ALL) &&
       scene3dMeshAppend(out, &box, m, NULL);
  scene3dMeshFree(&box);
  return ok;
}

/* A flat quad lying at height y, facing up: p is its four corners (x, z). */
static bool fmFlat(Scene3dMesh *out, const float (*p)[2], float y,
                   const TankCoat *coat) {
  float q[4][3], below[3];
  int i;
  for (i = 0; i < 4; i++) {
    q[i][0] = p[i][0];
    q[i][1] = y;
    q[i][2] = p[i][1];
  }
  below[0] = (p[0][0] + p[2][0]) * 0.5f;
  below[1] = y - 1.0f;
  below[2] = (p[0][1] + p[2][1]) * 0.5f;
  return ftFace(out, q[0], q[1], q[2], q[3], below, coat);
}

/* A square of half width r round the middle, lying at height y, in cells by
 * cells pieces so that the weathering has corners to work on. */
static bool fmSquare(Scene3dMesh *out, float r, float y, int cells,
                     const TankCoat *coat) {
  const float step = 2.0f * r / (float)cells;
  int i, j;
  for (j = 0; j < cells; j++) {
    for (i = 0; i < cells; i++) {
      float x = -r + step * (float)i, z = -r + step * (float)j, p[4][2];
      p[0][0] = p[3][0] = x;
      p[1][0] = p[2][0] = x + step;
      p[0][1] = p[1][1] = z;
      p[2][1] = p[3][1] = z + step;
      if (!fmFlat(out, (const float (*)[2])p, y, coat)) return false;
    }
  }
  return true;
}

/* A square line round the middle, lying at height y, from half width r0 out
 * to r1: four pieces that meet at the corners. */
static bool fmSquareLine(Scene3dMesh *out, float r0, float r1, float y,
                         const TankCoat *coat) {
  static const float kTurn[4][2] = {
    { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f }
  };
  int k;
  for (k = 0; k < 4; k++) {
    const float c = kTurn[k][0], s = kTurn[k][1];
    const float at[4][2] = { { -r1, -r1 }, { r1, -r1 }, { r0, -r0 },
                             { -r0, -r0 } };
    float p[4][2];
    int i;
    for (i = 0; i < 4; i++) {
      p[i][0] = at[i][0] * c - at[i][1] * s;
      p[i][1] = at[i][0] * s + at[i][1] * c;
    }
    if (!fmFlat(out, (const float (*)[2])p, y, coat)) return false;
  }
  return true;
}

/* A strip of width 2 half lying at height y from (x0, z0) to (x1, z1). */
static bool fmStrip(Scene3dMesh *out, float x0, float z0, float x1, float z1,
                    float half, float y, const TankCoat *coat) {
  float dx = x1 - x0, dz = z1 - z0, l = sqrtf(dx * dx + dz * dz), p[4][2];
  float nx, nz;
  if (l < 1e-6f) return true;
  nx = -dz / l * half;
  nz = dx / l * half;
  p[0][0] = x0 + nx;
  p[0][1] = z0 + nz;
  p[1][0] = x1 + nx;
  p[1][1] = z1 + nz;
  p[2][0] = x1 - nx;
  p[2][1] = z1 - nz;
  p[3][0] = x0 - nx;
  p[3][1] = z0 - nz;
  return fmFlat(out, (const float (*)[2])p, y, coat);
}

/* Lumps of broken concrete or earth lying round the origin, from `inner`
 * to `outer` out, on y: `count` of them, `size` the biggest's half size. */
static bool fmRubble(Scene3dMesh *out, int count, float inner, float outer,
                     float y, float size, const uint8_t col[4], int seed) {
  bool ok = true;
  int i;
  for (i = 0; i < count && ok; i++) {
    float a = ftHash(i, seed, 1) * 2.0f * PI_F;
    float r = inner + (outer - inner) * ftHash(i, seed, 2);
    float s = size * (0.35f + 0.65f * ftHash(i, seed, 3));
    float axis[3], at[3], m[16];
    uint8_t shade[4];
    axis[0] = (ftHash(i, seed, 4) - 0.5f) * 0.9f;
    axis[1] = 1.0f;
    axis[2] = (ftHash(i, seed, 5) - 0.5f) * 0.9f;
    ftNormalise(axis);
    at[0] = cosf(a) * r;
    at[1] = y + s * 0.35f;
    at[2] = sinf(a) * r;
    fmTurnAbout(m, axis, ftHash(i, seed, 6) * 6.0f, at);
    darken(shade, col, 0.30f * ftHash(i, seed, 7));
    ok = fmBoxThrough(out, s, s * 0.65f, s * 0.8f, m, shade);
  }
  return ok;
}

/* Appends the triangles of src that glow, are unlit or name a material in
 * their tags: a shell's glow, tracer and trail, without its solid body. */
static bool fmAppendEffects(Scene3dMesh *out, const Scene3dMesh *src) {
  uint32_t t;
  for (t = 0; t + 2 < src->indexCount; t += 3) {
    const Scene3dVertex *a = &src->verts[src->indices[t]];
    int k;
    if (!SCENE3D_VERTEX_NAMED(a) && ftLength(a->normal) >= 0.5f) continue;
    if (!scene3dMeshReserve(out, 3, 3)) return false;
    for (k = 0; k < 3; k++) {
      out->indices[out->indexCount++] = out->vertCount;
      out->verts[out->vertCount++] = src->verts[src->indices[t + (uint32_t)k]];
    }
  }
  return true;
}

/* -- the pillbox --
 *
 * An eight-sided casemate on the plain pillbox's plan (its flat sides face
 * the compass), its walls leaning in from FP_FOOT at the apron to FP_TOP at
 * FP_WALL, under a roof slab to FP_ROOF and a cupola to about where the
 * plain pillbox's cap reaches. Each of the eight wall pieces is two columns,
 * which come down in the plain pillbox's order (scene3dModelPillWallTop),
 * each a little apart from the other, to jagged stumps. */
#define FP_FOOT   0.385f /* the casemate's corners at the apron */
#define FP_TOP    0.362f /* and at the top of the wall */
#define FP_IN     0.300f /* the inside of the wall */
#define FP_APRON  0.060f /* the apron's top */
#define FP_WALL   0.400f
#define FP_ROOF   0.470f
#define FP_EDGE   0.500f /* the apron's corners */
#define FP_PAD    0.412f /* the concrete inside the apron's painted edge */

/* Corner i of the plan at radius r: (x, z). */
static void fpCorner(int i, float r, float out[2]) {
  float a = PI_F / 8.0f + PI_F / 4.0f * (float)i;
  out[0] = cosf(a) * r;
  out[1] = sinf(a) * r;
}

/* How far out the wall's corners are at height y. */
static float fpReach(float y) {
  return FP_FOOT + (FP_TOP - FP_FOOT) *
                       fmUnit((y - FP_APRON) / (FP_WALL - FP_APRON));
}

/* How far a column of wall piece `piece` has come down, 0 standing to 1 a
 * stump: the pieces in scene3dModelPillWallTop's order, each column a
 * little before or after the other. */
static float fpColumnGone(int piece, int c, float hurt) {
  static const int kTurn[8] = { 2, 6, 0, 4, 7, 3, 1, 5 };
  float gone = fmUnit(hurt * 8.0f - (float)kTurn[piece & 7]);
  return fmUnit(gone * 1.35f - 0.35f * ftHash(piece, c, 11));
}

static float fpColumnTop(int piece, int c, float hurt) {
  float stump = FP_APRON + 0.045f + 0.05f * ftHash(piece, c, 12);
  return FP_WALL + (stump - FP_WALL) * fpColumnGone(piece, c, hurt);
}

/* The point on the outer face of wall piece `piece` at fraction t across it
 * and height y, pushed `push` out from the face. */
static void fpOnFace(int piece, float t, float y, float push, float p[3]) {
  float a[2], b[2], r = fpReach(y) + push;
  fpCorner(piece, 1.0f, a);
  fpCorner(piece + 1, 1.0f, b);
  p[0] = (a[0] + (b[0] - a[0]) * t) * r;
  p[1] = y;
  p[2] = (a[1] + (b[1] - a[1]) * t) * r;
}

/* Column c (0 or 1) of wall piece `piece`: its outer face leaning in, its
 * inner face upright, its top flat while it stands and jagged once broken,
 * with a bent bar or two sticking out of the break. */
static bool fpColumn(Scene3dMesh *out, int piece, int c, float hurt,
                     const TankCoat *coat, const uint8_t rust[4]) {
  const float y0 = FP_APRON - 0.008f;
  float gone = fpColumnGone(piece, c, hurt), top = fpColumnTop(piece, c, hurt);
  float u0[2], u1[2], t[2], h[4], b[4][3], q[4][3], inside[3] = { 0, 0, 0 };
  bool ok = true;
  int k;
  fpCorner(piece, 1.0f, u0);
  fpCorner(piece + 1, 1.0f, u1);
  t[0] = 0.5f * (float)c;
  t[1] = t[0] + 0.5f;
  /* Corners: outer at t[0], outer at t[1], inner at t[1], inner at t[0]. */
  for (k = 0; k < 4; k++) {
    float jag = gone > 0.0f ? (ftHash(piece * 2 + c, k, 13) - 0.5f) * 0.07f *
                                  fmUnit(gone * 3.0f)
                            : 0.0f;
    if (k >= 2 && gone > 0.0f) jag -= 0.015f;
    h[k] = top + jag;
    if (h[k] > FP_WALL) h[k] = FP_WALL;
    if (h[k] < FP_APRON + 0.03f) h[k] = FP_APRON + 0.03f;
  }
  for (k = 0; k < 4; k++) {
    float at = t[k == 0 || k == 3 ? 0 : 1];
    float ux = u0[0] + (u1[0] - u0[0]) * at, uz = u0[1] + (u1[1] - u0[1]) * at;
    float rb = k < 2 ? FP_FOOT : FP_IN, rt = k < 2 ? fpReach(h[k]) : FP_IN;
    b[k][0] = ux * rb;
    b[k][1] = y0;
    b[k][2] = uz * rb;
    q[k][0] = ux * rt;
    q[k][1] = h[k];
    q[k][2] = uz * rt;
    inside[0] += (b[k][0] + q[k][0]) * 0.125f;
    inside[1] += (b[k][1] + q[k][1]) * 0.125f;
    inside[2] += (b[k][2] + q[k][2]) * 0.125f;
  }
  /* The outer face is cut into cells for its weathering; the inside and
     the ends, which show only once the roof is off, are whole. */
  for (k = 0; k < 4 && ok; k++) {
    int j = (k + 1) % 4;
    TankCoat whole = ftPlain(coat->shade[1]);
    ok = ftFace(out, b[k], b[j], q[j], q[k], inside, k == 0 ? coat : &whole);
  }
  if (gone <= 0.0f) {
    ok = ok && ftFace(out, q[0], q[1], q[2], q[3], inside, coat);
  } else {
    ok = ok && ftTri(out, q[0], q[1], q[2], inside, coat) &&
         ftTri(out, q[0], q[2], q[3], inside, coat);
    /* The bars of the broken wall, bent where they came out of it. */
    for (k = 0; k < 2 && ok; k++) {
      float f = 0.3f + 0.4f * ftHash(piece * 2 + c, k, 14);
      float r = FP_IN + (fpReach(top) - FP_IN) * (0.35f + 0.3f * (float)k);
      float ux = u0[0] + (u1[0] - u0[0]) * (t[0] + 0.5f * f);
      float uz = u0[1] + (u1[1] - u0[1]) * (t[0] + 0.5f * f);
      float a[3], m[3], e[3];
      float rise = 0.025f + 0.035f * ftHash(piece * 2 + c, k, 15);
      float bend = (ftHash(piece * 2 + c, k, 16) - 0.5f) * 0.06f;
      if (k == 1 && ftHash(piece, c, 17) < 0.4f) break;
      a[0] = ux * r;
      a[1] = top - 0.02f;
      a[2] = uz * r;
      m[0] = a[0] + bend * 0.3f;
      m[1] = top + rise;
      m[2] = a[2] - bend * 0.2f;
      e[0] = m[0] + bend;
      e[1] = m[1] + 0.012f;
      e[2] = m[2] + (ftHash(piece * 2 + c, k, 18) - 0.5f) * 0.05f;
      ok = addRod(out, a, m, 0.0028f, rust) && addRod(out, m, e, 0.0026f, rust);
    }
  }
  return ok;
}

/* Cracks down the outer face of column c of piece `piece`: `count` dark
 * lines wandering down from near its top. */
static bool fpCracks(Scene3dMesh *out, int piece, int c, int count,
                     const uint8_t col[4]) {
  TankCoat coat = ftPlain(col);
  bool ok = true;
  int k, i;
  for (k = 0; k < count && ok; k++) {
    float u = 0.5f * (float)c + 0.08f + 0.34f * ftHash(piece * 2 + c, k, 21);
    float y = FP_WALL - 0.02f - 0.08f * ftHash(piece * 2 + c, k, 22);
    float p[3], q[3];
    fpOnFace(piece, u, y, 0.003f, p);
    for (i = 0; i < 4 && ok; i++) {
      float w0 = 0.0042f - 0.0008f * (float)i, w1 = w0 - 0.0008f;
      float d[3], side[3], up[3] = { 0.0f, 1.0f, 0.0f }, a[3], b[3], e[3], f[3];
      float mid[3] = { 0.0f, 0.0f, 0.0f };
      int n;
      u += (ftHash(piece * 8 + c * 4 + k, i, 23) - 0.5f) * 0.10f;
      if (u < 0.5f * (float)c + 0.02f) u = 0.5f * (float)c + 0.02f;
      if (u > 0.5f * (float)c + 0.48f) u = 0.5f * (float)c + 0.48f;
      y -= 0.035f + 0.03f * ftHash(piece * 8 + c * 4 + k, i, 24);
      if (y < FP_APRON + 0.03f) break;
      fpOnFace(piece, u, y, 0.003f, q);
      ftSub(d, q, p);
      ftCross(side, d, up);
      ftNormalise(side);
      for (n = 0; n < 3; n++) {
        a[n] = p[n] - side[n] * w0;
        b[n] = p[n] + side[n] * w0;
        e[n] = q[n] + side[n] * w1;
        f[n] = q[n] - side[n] * w1;
      }
      mid[1] = (p[1] + q[1]) * 0.5f;
      ok = ftFace(out, a, b, e, f, mid, &coat);
      memcpy(p, q, sizeof p);
    }
  }
  return ok;
}

/* The firing port in the outer face of piece `piece`: a dark slot in a
 * steel frame, and while `gun` a barrel out through a mantlet. */
static bool fpEmbrasure(Scene3dMesh *out, int piece, bool gun,
                        const uint8_t steel[4], const uint8_t dark[4]) {
  const float am = PI_F / 4.0f * (float)(piece + 1), ye = 0.272f;
  const float rise = FP_WALL - FP_APRON;
  const float af = FP_FOOT * 0.92388f, at = FP_TOP * 0.92388f;
  float d[3], u[3], v[3], w[3], c[3], m[16];
  Scene3dMesh part;
  bool ok;
  d[0] = cosf(am);
  d[1] = 0.0f;
  d[2] = sinf(am);
  w[0] = d[0] * rise;
  w[1] = af - at;
  w[2] = d[2] * rise;
  v[0] = -d[0] * (af - at);
  v[1] = rise;
  v[2] = -d[2] * (af - at);
  ftNormalise(w);
  ftNormalise(v);
  ftCross(u, v, w);
  c[0] = d[0] * (af + (at - af) * (ye - FP_APRON) / rise);
  c[1] = ye;
  c[2] = d[2] * (af + (at - af) * (ye - FP_APRON) / rise);
  fmBasis(m, u, v, w, c);
  scene3dMeshInit(&part);
  ok = ftBoxIn(&part, -0.078f, -0.026f, -0.03f, 0.078f, 0.026f, 0.004f, 0.0f,
               dark) &&
       ftBoxIn(&part, -0.094f, 0.024f, -0.004f, 0.094f, 0.038f, 0.014f, 0.0f,
               steel) &&
       ftBoxIn(&part, -0.094f, -0.038f, -0.004f, 0.094f, -0.024f, 0.014f, 0.0f,
               steel) &&
       ftBoxIn(&part, -0.094f, -0.024f, -0.004f, -0.078f, 0.024f, 0.014f, 0.0f,
               steel) &&
       ftBoxIn(&part, 0.078f, -0.024f, -0.004f, 0.094f, 0.024f, 0.014f, 0.0f,
               steel);
  if (ok && gun) {
    static const float kBarrel[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.012f },
                                         { 0.078f, 0.011f }, { 0.078f, 0.0f } };
    float from[3] = { 0.0f, -0.002f, 0.0f }, dir[3] = { 0.0f, 0.0f, 1.0f };
    ok = ftBoxIn(&part, -0.034f, -0.022f, -0.004f, 0.034f, 0.020f, 0.012f, 0.0f,
                 steel) &&
         ftLathe(&part, from, dir, kBarrel, 4, 8, 0.0f, dark,
                 SCENE3D_MATERIAL_PLAIN, 0.0f);
  }
  ok = ok && scene3dMeshAppend(out, &part, m, NULL);
  scene3dMeshFree(&part);
  return ok;
}

/* The roof over piece `piece`: a slab from y0 to y1 out to radius r with a
 * bevel round its top, which shows a joint between it and the next. */
static bool fpRoofSector(Scene3dMesh *out, int piece, float y0, float y1,
                         float r, const TankCoat *coat) {
  float tri[3][2];
  tri[0][0] = 0.0f;
  tri[0][1] = 0.0f;
  fpCorner(piece, r, tri[1]);
  fpCorner(piece + 1, r, tri[2]);
  return ftSlab(out, SCENE3D_AXIS_Y, (const float (*)[2])tri, 3, y0, y1, 0.0f,
                0.010f, coat, SCENE3D_CAP_END);
}

/* The steel cupola standing on y = 0: a squat drum and dome in the owner's
 * colour with vision slits round it, a hatch and a short gun to the north. */
static bool fpCupola(Scene3dMesh *out, const uint8_t paint[4],
                     const uint8_t hatch[4], const uint8_t steel[4],
                     const uint8_t dark[4]) {
  static const float kDome[8][2] = {
    { 0.000f, 0.160f }, { 0.018f, 0.160f }, { 0.022f, 0.150f },
    { 0.060f, 0.146f }, { 0.092f, 0.124f }, { 0.116f, 0.080f },
    { 0.127f, 0.035f }, { 0.130f, 0.000f }
  };
  static const float kHatch[4][2] = { { 0.000f, 0.058f }, { 0.010f, 0.056f },
                                      { 0.014f, 0.040f }, { 0.016f, 0.000f } };
  bool ok = fmTurned(out, 0.0f, 0.0f, 0.0f, kDome, 8, 14, paint) &&
            fmTurned(out, 0.02f, 0.124f, 0.01f, kHatch, 4, 8, hatch);
  int k;
  for (k = 0; k < 5 && ok; k++) {
    float a = (float)k * PI_F * 0.4f - PI_F * 0.5f, m[16];
    scene3dMatModel(m, cosf(a) * 0.146f, 0.040f, sinf(a) * 0.146f,
                    a - PI_F / 2.0f, 1.0f);
    ok = fmBoxThrough(out, 0.024f, 0.006f, 0.008f, m, dark);
  }
  ok = ok && fmTubeXyz(out, 0.0f, 0.06f, -0.10f, 0.0f, 0.06f, -0.245f, 0.0105f,
                       7, dark) &&
       ftBoxIn(out, -0.03f, 0.035f, -0.16f, 0.03f, 0.085f, -0.12f, 0.0f, steel) &&
       ftBoxIn(out, -0.06f, 0.10f, -0.05f, -0.035f, 0.15f, -0.03f, 0.0f, steel);
  return ok;
}

/* A sandbag lying along x, standing on y = 0. */
static bool fpBag(Scene3dMesh *out, const uint8_t col[4]) {
  static const float kSection[5][2] = { { -0.018f, 0.004f }, { 0.018f, 0.004f },
                                        { 0.020f, 0.016f },  { 0.0f, 0.027f },
                                        { -0.020f, 0.016f } };
  static const float kRings[3][2] = { { 0.008f, -0.032f }, { 0.0f, 0.0f },
                                      { 0.008f, 0.032f } };
  TankCoat c = ftPlain(col);
  return ftPrism(out, SCENE3D_AXIS_X, kSection, 5, kRings, 3, &c,
                 SCENE3D_CAP_BOTH);
}

bool scene3dModelPillFull(Scene3dMesh *out, const uint8_t colour[4],
                          int damage, bool oneShade) {
  static const int kFace[4] = { 7, 1, 3, 5 };
  uint8_t concrete[4], pad[4], edge[4], paintCol[4], hatch[4], steel[4];
  uint8_t dark[4], crack[4], bagCol[4], rust[4], rubble[4], curb[4];
  TankCoat conc, padCoat, edgeCoat, curbCoat;
  Scene3dMesh paint, part;
  uint32_t first = out->vertCount;
  float hurt, outline[8][2];
  FmWear w;
  bool ok = true;
  int i, c;

  if (colour == NULL) colour = kGrey;
  if (damage < 0) damage = 0;
  if (damage > SCENE3D_PILL_DAMAGE_MAX) damage = SCENE3D_PILL_DAMAGE_MAX;
  hurt = (float)damage / (float)SCENE3D_PILL_DAMAGE_MAX;
  setRgb(concrete, 158, 148, 128);
  setRgb(pad, 138, 130, 114);
  setRgb(steel, 82, 84, 86);
  setRgb(dark, 24, 23, 22);
  setRgb(crack, 46, 42, 38);
  setRgb(bagCol, 150, 128, 88);
  setRgb(rust, 116, 64, 38);
  setRgb(rubble, 146, 138, 120);
  darken(edge, colour, 0.06f);
  memcpy(paintCol, colour, 4);
  darken(hatch, colour, 0.25f);
  lighten(curb, colour, 0.08f);
  conc = fmCoat(concrete);
  padCoat = fmCoat(pad);
  edgeCoat = oneShade ? ftPlain(edge) : fmCoat(edge);
  curbCoat = ftPlain(curb);
  scene3dMeshInit(&paint);
  scene3dMeshInit(&part);

  /* The apron: an eight-sided slab whose edge is the owner's colour, with
     concrete laid inside it, so whose it is shows from above to the end. */
  for (i = 0; i < 8; i++) fpCorner(i, FP_EDGE, outline[i]);
  ok = ftSlab(&paint, SCENE3D_AXIS_Y, (const float (*)[2])outline, 8, 0.0f,
              FP_APRON, 0.0f, 0.012f, &edgeCoat, 0);
  for (i = 0; i < 8 && ok; i++) {
    /* Its top, a ring that runs in under the concrete's edge. */
    float q[4][2];
    fpCorner(i, FP_EDGE - 0.0125f, q[0]);
    fpCorner(i + 1, FP_EDGE - 0.0125f, q[1]);
    fpCorner(i + 1, FP_PAD - 0.02f, q[2]);
    fpCorner(i, FP_PAD - 0.02f, q[3]);
    ok = fmFlat(&paint, (const float (*)[2])q, FP_APRON, &edgeCoat);
  }
  for (i = 0; i < 8; i++) fpCorner(i, FP_PAD, outline[i]);
  ok = ok && ftSlab(out, SCENE3D_AXIS_Y, (const float (*)[2])outline, 8,
                    FP_APRON - 0.01f, FP_APRON + 0.002f, 0.0f, 0.004f,
                    &padCoat, SCENE3D_CAP_END);

  /* The walls, cracking before they go. */
  for (i = 0; i < 8 && ok; i++) {
    for (c = 0; c < 2 && ok; c++) {
      float gone = fpColumnGone(i, c, hurt);
      ok = fpColumn(out, i, c, hurt, &conc, rust);
      if (ok && gone <= 0.0f && hurt > 0.0f) {
        static const int kTurn[8] = { 2, 6, 0, 4, 7, 3, 1, 5 };
        float soon = hurt * 8.0f - (float)kTurn[i] + 1.2f;
        int cracks = (int)(fmUnit(soon) * 2.0f + hurt * 1.6f +
                           ftHash(i, c, 25));
        ok = fpCracks(out, i, c, cracks > 3 ? 3 : cracks, crack);
      }
    }
  }
  /* The ports in the four compass faces while the wall round them stands. */
  for (i = 0; i < 4 && ok; i++) {
    int p = kFace[i];
    if (fpColumnTop(p, 0, hurt) < 0.34f || fpColumnTop(p, 1, hurt) < 0.34f) {
      continue;
    }
    ok = fpEmbrasure(out, p, hurt < 0.5f, steel, dark);
  }
  /* The roof: a sector over each piece still standing, with a curb in the
     owner's colour round its edge while the pillbox is little hurt; a sector
     whose wall has gone lies tipped in on the floor. */
  for (i = 0; i < 8 && ok; i++) {
    bool stands = fpColumnGone(i, 0, hurt) <= 0.0f &&
                  fpColumnGone(i, 1, hurt) <= 0.0f && hurt < 0.88f;
    if (stands) {
      ok = fpRoofSector(out, i, FP_WALL - 0.004f, FP_ROOF, FP_FOOT + 0.006f,
                        &conc);
      if (ok && hurt < 0.5f) {
        float q[4][2];
        fpCorner(i, FP_FOOT + 0.002f, q[0]);
        fpCorner(i + 1, FP_FOOT + 0.002f, q[1]);
        fpCorner(i + 1, 0.335f, q[2]);
        fpCorner(i, 0.335f, q[3]);
        ok = ftSlab(&paint, SCENE3D_AXIS_Y, (const float (*)[2])q, 4,
                    FP_ROOF - 0.006f, FP_ROOF + 0.020f, 0.0f, 0.004f,
                    &curbCoat, SCENE3D_CAP_END);
      }
    } else {
      /* The slab broken off short of the middle: its outer edge down on
         the stumps, its inner edge on the floor, or once the pillbox is
         nearly dead lying almost flat among the rubble. */
      float am = PI_F / 4.0f * (float)(i + 1), axis[3], at[3] = { 0, 0, 0 };
      float m[16], q[4][2];
      float tilt = hurt < 0.93f ? 0.30f + 0.18f * ftHash(i, 3, 26)
                                : 0.08f + 0.08f * ftHash(i, 3, 26);
      uint32_t from = out->vertCount;
      axis[0] = -sinf(am);
      axis[1] = 0.0f;
      axis[2] = cosf(am);
      fpCorner(i, 0.33f, q[0]);
      fpCorner(i + 1, 0.33f, q[1]);
      fpCorner(i + 1, 0.12f + 0.05f * ftHash(i, 4, 26), q[2]);
      fpCorner(i, 0.12f + 0.05f * ftHash(i, 5, 26), q[3]);
      scene3dMeshClear(&part);
      fmTurnAbout(m, axis, -tilt, at);
      ok = ftSlab(&part, SCENE3D_AXIS_Y, (const float (*)[2])q, 4, 0.0f,
                  0.062f, 0.0f, 0.010f, &conc, SCENE3D_CAP_END) &&
           scene3dMeshAppend(out, &part, m, NULL);
      if (ok) {
        fmMove(out, from, cosf(am) * 0.02f, FP_APRON + 0.004f -
                                               fmLowest(out, from),
               sinf(am) * 0.02f);
      }
    }
  }
  /* The cupola: on the roof, then tipped and sunk as the roof gives way, and
     gone once the pillbox is nearly dead. */
  if (ok && hurt < 0.85f) {
    float m[16];
    int roof = 0;
    for (i = 0; i < 8; i++) {
      if (fpColumnGone(i, 0, hurt) <= 0.0f && fpColumnGone(i, 1, hurt) <= 0.0f) {
        roof++;
      }
    }
    scene3dMeshClear(&part);
    ok = fpCupola(&part, paintCol, hatch, steel, dark);
    if (hurt < 0.55f && roof >= 6) {
      float at[3] = { 0.0f, FP_ROOF, 0.0f };
      float axis[3] = { 0.0f, 1.0f, 0.0f };
      fmTurnAbout(m, axis, 0.0f, at);
      ok = ok && scene3dMeshAppend(&paint, &part, m, NULL);
    } else {
      float axis[3] = { 1.0f, 0.0f, 0.4f }, at[3] = { 0.03f, 0.0f, 0.02f };
      uint32_t from = paint.vertCount;
      ftNormalise(axis);
      fmTurnAbout(m, axis, 0.30f + hurt * 0.5f, at);
      ok = ok && scene3dMeshAppend(&paint, &part, m, NULL);
      if (ok) {
        /* Sunk into what is left of the roof, or down on the floor. */
        float rest = roof >= 3 ? FP_ROOF - 0.08f : FP_APRON + 0.03f;
        fmMove(&paint, from, 0.0f, rest - fmLowest(&paint, from), 0.0f);
      }
    }
  }
  /* Sandbags against the four corner faces while there is anything left to
     shelter, the top row going first. */
  if (ok && hurt < 0.8f) {
    scene3dMeshClear(&part);
    ok = fpBag(&part, bagCol);
    for (i = 0; i < 4 && ok; i++) {
      float am = PI_F / 4.0f * (float)(2 * i + 1);
      float r = FP_FOOT * 0.92388f + 0.022f;
      int b, bags = hurt < 0.45f ? 4 : 3;
      for (b = 0; b < bags && ok; b++) {
        float along = b < 3 ? ((float)b - 1.0f) * 0.068f
                            : (ftHash(i, b, 28) - 0.5f) * 0.068f;
        float y = FP_APRON + (b < 3 ? 0.0f : 0.024f);
        float yaw = (ftHash(i, b, 27) - 0.5f) * 0.25f, m[16];
        float x = cosf(am) * r - sinf(am) * along;
        float z = sinf(am) * r + cosf(am) * along;
        scene3dMatModel(m, x, y, z, am + PI_F / 2.0f + yaw, 1.0f);
        ok = scene3dMeshAppend(out, &part, m, NULL);
      }
    }
  }
  /* Weathered: the concrete stained, streaked and chipped and scorched as
     it is hurt; the owner's colour more lightly. */
  fmWearSet(&w, 0.26f, 0.38f, 0.32f, 0.30f, 3.0f);
  w.soot = hurt * 0.8f;
  setRgb(w.streakCol, 74, 66, 56);
  fmWear(out, first, out->vertCount, &w);
  /* Rubble round its foot and on its floor, more as it is beaten down,
     freshly broken and so paler and less scorched. */
  if (ok && hurt > 0.0f) {
    int lumps = (int)(hurt * 18.0f) + (hurt > 0.85f ? 10 : 0);
    uint32_t from = out->vertCount;
    ok = fmRubble(out, lumps, 0.06f, 0.40f, FP_APRON, 0.032f, rubble, 41);
    fmWearSet(&w, 0.15f, 0.0f, 0.2f, 0.2f, 4.0f);
    w.soot = hurt * 0.3f;
    fmWear(out, from, out->vertCount, &w);
  }
  if (!oneShade) {
    fmWearSet(&w, 0.10f, 0.10f, 0.25f, 0.30f, 5.0f);
    w.soot = hurt * 0.55f;
    memcpy(w.chipCol, steel, 4);
    fmWear(&paint, 0, paint.vertCount, &w);
  }
  ok = ok && scene3dMeshAppend(out, &paint, NULL, NULL);
  scene3dMeshFree(&paint);
  scene3dMeshFree(&part);
  /* A dead pillbox lies low, as the plain one's ring of stumps does. */
  if (ok && damage == SCENE3D_PILL_DAMAGE_MAX) {
    float top = 0.0f;
    uint32_t k;
    for (k = first; k < out->vertCount; k++) {
      if (out->verts[k].pos[1] > top) top = out->verts[k].pos[1];
    }
    if (top > 0.15f) {
      float s = (0.15f - FP_APRON) / (top - FP_APRON);
      for (k = first; k < out->vertCount; k++) {
        float *p = out->verts[k].pos;
        if (p[1] > FP_APRON) p[1] = FP_APRON + (p[1] - FP_APRON) * s;
      }
    }
  }
  return ok;
}

/* -- the base -- */

/* How far from the middle of the fuller base its props stand, at the least:
 * past the 0.51 that any part under 0.3 high of the fuller tank reaches from
 * its middle, at any heading. */
#define BASE_PROP_CLEAR 0.525f
/* The height of the fuller base's fuel tank. */
#define BASE_TANK_TALL 0.124f

bool scene3dModelBaseFull(Scene3dMesh *out, const uint8_t colour[4],
                          bool oneShade) {
  static const float kBollard[3][2] = { { 0.455f, -0.455f },
                                        { 0.455f, 0.455f },
                                        { -0.455f, 0.455f } };
  static const float kPost[6][2] = { { 0.000f, 0.030f }, { 0.100f, 0.027f },
                                     { 0.105f, 0.024f }, { 0.110f, 0.0275f },
                                     { 0.150f, 0.0265f }, { 0.150f, 0.0f } };
  static const float kCap[4][2] = { { 0.0f, 0.028f }, { 0.040f, 0.027f },
                                    { 0.050f, 0.018f }, { 0.054f, 0.0f } };
  /* The fuel tank stood on end: (height, radius) from its foot, domed to
     its top at BASE_TANK_TALL. */
  static const float kTank[6][2] = { { 0.000f, 0.000f }, { 0.000f, 0.029f },
                                     { 0.100f, 0.029f }, { 0.112f, 0.024f },
                                     { 0.120f, 0.014f }, { 0.124f, 0.000f } };
  uint8_t concrete[4], kerb[4], joint[4], pale[4], pad[4], steel[4];
  uint8_t dark[4], tankCol[4], band[4], cabinet[4], rubber[4], olive[4];
  uint8_t can[4], pole[4], gold[4], flagCol[4], glass[4], stencil[4];
  TankCoat conc, kerbCoat, jointCoat, paleCoat, paintCoat, padCoat, cabCoat;
  Scene3dMesh paint;
  uint32_t first = out->vertCount;
  const float padTop = 0.028f;
  FmWear w;
  bool ok;
  int i, k;

  if (colour == NULL) colour = kGrey;
  setRgb(concrete, 164, 154, 134);
  setRgb(kerb, 178, 168, 148);
  setRgb(joint, 92, 86, 76);
  setRgb(pale, 232, 226, 208);
  setRgb(steel, 92, 94, 96);
  setRgb(dark, 40, 40, 42);
  setRgb(band, 226, 222, 206);
  setRgb(cabinet, 214, 206, 176);
  setRgb(rubber, 30, 28, 26);
  setRgb(olive, 84, 92, 56);
  setRgb(can, 72, 84, 50);
  setRgb(pole, 186, 186, 184);
  setRgb(gold, 206, 172, 70);
  setRgb(glass, 210, 196, 96);
  setRgb(stencil, 214, 196, 92);
  darken(pad, colour, 0.08f);
  lighten(tankCol, colour, 0.08f);
  memcpy(flagCol, colour, 4);
  conc = fmCoat(concrete);
  kerbCoat = ftPlain(kerb);
  jointCoat = ftPlain(joint);
  paleCoat = fmCoat(pale);
  paintCoat = ftPlain(colour);
  padCoat = ftPlain(pad);
  cabCoat = fmCoat(cabinet);
  scene3dMeshInit(&paint);

  /* The pad, its joints and the kerb round it. */
  ok = ftBox(out, -0.47f, 0.0f, -0.47f, 0.47f, padTop, 0.47f, 0.008f, &conc);
  for (k = -1; k <= 1 && ok; k++) {
    float at = 0.235f * (float)k;
    ok = fmStrip(out, at, -0.455f, at, 0.455f, 0.003f, padTop + 0.0006f,
                 &jointCoat) &&
         fmStrip(out, -0.455f, at, 0.455f, at, 0.003f, padTop + 0.0006f,
                 &jointCoat);
  }
  ok = ok &&
       ftBox(out, -0.48f, 0.0f, -0.48f, 0.48f, 0.045f, -0.44f, 0.006f,
             &kerbCoat) &&
       ftBox(out, -0.48f, 0.0f, 0.44f, 0.48f, 0.045f, 0.48f, 0.006f,
             &kerbCoat) &&
       ftBox(out, -0.48f, 0.0f, -0.44f, -0.44f, 0.045f, 0.44f, 0.006f,
             &kerbCoat) &&
       ftBox(out, 0.44f, 0.0f, -0.44f, 0.48f, 0.045f, 0.44f, 0.006f,
             &kerbCoat);
  /* Every other length of the kerb's top painted in the owner's colour. */
  for (k = 0; k < 4 && ok; k++) {
    for (i = 0; i < 7 && ok; i++) {
      float a0 = -0.42f + 0.12f * (float)i, a1 = a0 + 0.12f, s, p[4][2];
      if (i & 1) continue;
      s = (k & 1) ? 1.0f : -1.0f;
      if (k < 2) {
        p[0][0] = a0;
        p[0][1] = s * 0.447f;
        p[1][0] = a1;
        p[1][1] = s * 0.447f;
        p[2][0] = a1;
        p[2][1] = s * 0.473f;
        p[3][0] = a0;
        p[3][1] = s * 0.473f;
      } else {
        p[0][0] = s * 0.447f;
        p[0][1] = a0;
        p[1][0] = s * 0.473f;
        p[1][1] = a0;
        p[2][0] = s * 0.473f;
        p[2][1] = a1;
        p[3][0] = s * 0.447f;
        p[3][1] = a1;
      }
      ok = fmFlat(&paint, (const float (*)[2])p, 0.0456f, &paintCoat);
    }
  }
  /* The square in the owner's colour, a pale square line on it, a pale
     square middle and four pale bars pointing in, as a base looks from
     straight above. Square, as a pillbox is round: the two are told apart
     by shape when they are in the same colour. */
  ok = ok && fmSquare(&paint, 0.33f, padTop + 0.0012f, 6, &padCoat);
  ok = ok &&
       fmSquareLine(out, 0.235f, 0.268f, padTop + 0.0022f, &paleCoat) &&
       fmSquare(out, 0.095f, padTop + 0.0022f, 2, &paleCoat);
  for (k = 0; k < 4 && ok; k++) {
    float a = PI_F / 2.0f * (float)k;
    ok = fmStrip(out, cosf(a) * 0.125f, sinf(a) * 0.125f, cosf(a) * 0.205f,
                 sinf(a) * 0.205f, 0.016f, padTop + 0.0022f, &paleCoat);
  }
  /* Bollards on three corners of the kerb, topped in the owner's colour. */
  for (k = 0; k < 3 && ok; k++) {
    ok = fmTurned(out, kBollard[k][0], 0.045f, kBollard[k][1], kPost, 6, 10,
                  concrete) &&
         fmTurned(&paint, kBollard[k][0], 0.045f + 0.150f, kBollard[k][1],
                  kCap, 4, 10, colour);
  }
  /* The props stand in the corners, each wholly further than
     BASE_PROP_CLEAR from the middle of the pad, so a tank standing on the
     middle turns on the spot clear of them: a fuel tank stood on end in the
     north east corner in the owner's colour with a pale band, a manhole and
     a vent on its top and a pipe into the kerb. */
  {
    const float tx = 0.403f, tz = -0.383f, foot = padTop + 0.016f;
    static const float kPlinth[3][2] = { { 0.000f, 0.026f },
                                         { 0.016f, 0.026f },
                                         { 0.016f, 0.0f } };
    static const float kBand[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0306f },
                                       { 0.014f, 0.0306f }, { 0.014f, 0.0f } };
    static const float kManhole[3][2] = { { 0.0f, 0.006f },
                                          { 0.010f, 0.006f },
                                          { 0.012f, 0.0f } };
    const float top = foot + BASE_TANK_TALL;
    ok = ok && fmTurned(out, tx, padTop, tz, kPlinth, 3, 14, steel) &&
         fmTurned(&paint, tx, foot, tz, kTank, 6, 14, tankCol) &&
         fmTurned(out, tx, foot + 0.050f, tz, kBand, 4, 14, band) &&
         fmTurned(out, tx, top - 0.004f, tz, kManhole, 3, 10, steel) &&
         fmTubeXyz(out, tx + 0.012f, top - 0.010f, tz + 0.008f, tx + 0.012f,
                   top + 0.026f, tz + 0.008f, 0.0035f, 6, steel) &&
         fmTubeXyz(out, tx + 0.024f, 0.040f, tz, 0.452f, 0.040f, tz, 0.006f,
                   6, steel);
  }
  /* The pump in the south east corner: a cabinet with a dial window, its
     hose hanging in a loop to a nozzle on a hook, and its pipe into the
     kerb. */
  ok = ok &&
       ftBox(out, 0.384f, padTop, 0.362f, 0.436f, 0.185f, 0.408f, 0.006f,
             &cabCoat) &&
       ftBox(&paint, 0.382f, 0.185f, 0.360f, 0.438f, 0.198f, 0.410f, 0.004f,
             &paintCoat) &&
       ftBoxIn(out, 0.394f, 0.118f, 0.358f, 0.426f, 0.166f, 0.363f, 0.0f,
               dark) &&
       ftBoxIn(out, 0.399f, 0.128f, 0.355f, 0.421f, 0.152f, 0.359f, 0.0f,
               glass) &&
       fmTubeXyz(out, 0.430f, 0.040f, 0.385f, 0.452f, 0.040f, 0.385f, 0.006f,
                 6, steel);
  {
    static const float kHose[6][3] = {
      { 0.398f, 0.140f, 0.410f }, { 0.393f, 0.090f, 0.422f },
      { 0.398f, 0.046f, 0.430f }, { 0.410f, 0.036f, 0.432f },
      { 0.420f, 0.070f, 0.428f }, { 0.422f, 0.118f, 0.416f }
    };
    for (k = 0; k + 1 < 6 && ok; k++) {
      ok = fmTube(out, kHose[k], kHose[k + 1], 0.0055f, 0.0055f, 6, rubber);
    }
    ok = ok && fmTubeXyz(out, 0.422f, 0.118f, 0.416f, 0.424f, 0.146f, 0.410f,
                         0.007f, 6, steel);
  }
  /* Two ammunition boxes stacked in the south west corner, and a jerrycan
     either side of them. */
  ok = ok &&
       ftBoxIn(out, -0.436f, padTop, 0.372f, -0.382f, 0.072f, 0.418f, 0.004f,
               olive) &&
       ftBoxIn(out, -0.430f, 0.072f, 0.378f, -0.388f, 0.110f, 0.412f, 0.004f,
               olive) &&
       ftBoxIn(out, -0.426f, 0.040f, 0.3704f, -0.392f, 0.050f, 0.3720f, 0.0f,
               stencil) &&
       ftBoxIn(out, -0.424f, 0.086f, 0.3764f, -0.394f, 0.096f, 0.3780f, 0.0f,
               stencil);
  for (k = 0; k < 2 && ok; k++) {
    /* South of the boxes, and west of them turned a quarter. */
    const float x0 = k == 0 ? -0.372f : -0.436f;
    const float z0 = k == 0 ? 0.404f : 0.338f;
    const float x1 = k == 0 ? -0.350f : -0.404f;
    const float z1 = k == 0 ? 0.436f : 0.360f;
    ok = ftBoxIn(out, x0, padTop, z0, x1, 0.096f, z1, 0.004f, can) &&
         ftBoxIn(out, x0 + 0.006f, 0.096f, z0 + 0.008f, x1 - 0.006f, 0.104f,
                 z0 + 0.016f, 0.0f, dark);
  }
  /* The flagpole on its footing, a gilt ball on top, and the flag: cloth in
     a grid, both faces, which the drawer waves by how far each corner is
     from the pole. */
  {
    static const float kPole[4][2] = { { 0.0f, 0.0f }, { 0.0f, 0.0095f },
                                       { 0.0f, 0.0095f }, { 0.0f, 0.0f } };
    float pr[4][2];
    const float top = SCENE3D_BASE_POLE_TOP - 0.015f, tall = 0.165f;
    const float length = 0.26f, x0 = SCENE3D_BASE_POLE_X + 0.008f;
    const int nx = 6, ny = 3;
    float ball[3];
    int face;
    memcpy(pr, kPole, sizeof pr);
    pr[2][0] = pr[3][0] = SCENE3D_BASE_POLE_TOP - 0.065f;
    pr[2][1] = 0.0062f;
    ok = ok &&
         ftBoxIn(out, SCENE3D_BASE_POLE_X - 0.032f, padTop,
                 SCENE3D_BASE_POLE_Z - 0.032f, SCENE3D_BASE_POLE_X + 0.032f,
                 0.065f, SCENE3D_BASE_POLE_Z + 0.032f, 0.006f, concrete) &&
         fmTurned(out, SCENE3D_BASE_POLE_X, 0.065f, SCENE3D_BASE_POLE_Z,
                  (const float (*)[2])pr, 4, 8, pole) &&
         ftBoxIn(out, SCENE3D_BASE_POLE_X + 0.008f, 0.30f,
                 SCENE3D_BASE_POLE_Z - 0.003f, SCENE3D_BASE_POLE_X + 0.020f,
                 0.34f, SCENE3D_BASE_POLE_Z + 0.003f, 0.0f, steel);
    ball[0] = SCENE3D_BASE_POLE_X;
    ball[1] = SCENE3D_BASE_POLE_TOP + 0.004f;
    ball[2] = SCENE3D_BASE_POLE_Z;
    ok = ok && fmBall(out, ball, 0.012f, 8, 4, gold);
    for (face = 0; face < 2 && ok; face++) {
      float n[3] = { 0.0f, 0.0f, 0.0f };
      uint32_t base;
      int j;
      n[2] = face == 0 ? -1.0f : 1.0f;
      if (!scene3dMeshReserve(out, (uint32_t)((nx + 1) * (ny + 1)),
                              (uint32_t)(nx * ny * 6))) {
        ok = false;
        break;
      }
      base = out->vertCount;
      for (j = 0; j <= ny; j++) {
        for (i = 0; i <= nx; i++) {
          float along = length * (float)i / (float)nx, p[3];
          uint8_t shade[4];
          p[0] = x0 + along;
          p[1] = top - tall * (float)j / (float)ny;
          p[2] = SCENE3D_BASE_POLE_Z;
          /* A darker hem at the fly and along the foot, but for a skin's
             file, whose triangles are each in one shade. */
          if (!oneShade && (i == nx || j == ny)) {
            darken(shade, flagCol, 0.18f);
          } else {
            memcpy(shade, flagCol, 4);
          }
          ftVert(out, p, n, shade, SCENE3D_MATERIAL_CLOTH,
                 p[0] - SCENE3D_BASE_POLE_X - 0.01f > 0.0f
                     ? p[0] - SCENE3D_BASE_POLE_X - 0.01f
                     : 0.0f);
        }
      }
      for (j = 0; j < ny; j++) {
        for (i = 0; i < nx; i++) {
          uint32_t a = base + (uint32_t)(j * (nx + 1) + i), b = a + 1u;
          uint32_t d = a + (uint32_t)(nx + 1), e = d + 1u;
          /* Front (-z) wound one way, back the other. */
          out->indices[out->indexCount++] = a;
          out->indices[out->indexCount++] = face == 0 ? b : d;
          out->indices[out->indexCount++] = e;
          out->indices[out->indexCount++] = a;
          out->indices[out->indexCount++] = e;
          out->indices[out->indexCount++] = face == 0 ? d : b;
        }
      }
    }
  }
  fmWearSet(&w, 0.18f, 0.16f, 0.28f, 0.22f, 7.0f);
  setRgb(w.streakCol, 92, 82, 70);
  fmWear(out, first, out->vertCount, &w);
  if (!oneShade) {
    fmWearSet(&w, 0.10f, 0.08f, 0.18f, 0.18f, 9.0f);
    setRgb(w.chipCol, 200, 196, 184);
    fmWear(&paint, 0, paint.vertCount, &w);
  }
  ok = ok && scene3dMeshAppend(out, &paint, NULL, NULL);
  scene3dMeshFree(&paint);
  return ok;
}

/* -- the boat -- */

/* A steel landing craft in the plain boat's box: its plan from above, bow
 * (north) first, and the top of its sides. */
static const float kFbPlan[8][2] = {
  { -0.29f, -0.50f }, { 0.29f, -0.50f },  { 0.34f, -0.44f }, { 0.34f, 0.42f },
  { 0.30f, 0.47f },   { -0.30f, 0.47f },  { -0.34f, 0.42f }, { -0.34f, -0.44f }
};
#define FB_TOP  0.185f
#define FB_SIDE 0.026f /* how thick its sides are */

static bool boatFull(Scene3dMesh *out) {
  uint8_t bottom[4], grey[4], stripe[4], rim[4], wall[4], deck[4], tread[4];
  uint8_t steel[4], frame[4], ringA[4], ringB[4], cable[4];
  float in[8][2], mid[3] = { 0.0f, 0.08f, 0.0f };
  TankCoat bottomCoat, hull, rimCoat, wallCoat, deckCoat, stripeCoat;
  uint32_t first = out->vertCount;
  FmWear w;
  bool ok;
  int i, s;

  setRgb(bottom, 120, 52, 38);
  setRgb(grey, 100, 110, 120);
  setRgb(stripe, 214, 214, 206);
  setRgb(rim, 150, 158, 166);
  setRgb(wall, 90, 99, 108);
  setRgb(deck, 82, 86, 84);
  setRgb(tread, 62, 65, 64);
  setRgb(steel, 74, 76, 78);
  setRgb(frame, 84, 93, 102);
  setRgb(ringA, 228, 98, 38);
  setRgb(ringB, 238, 236, 228);
  setRgb(cable, 48, 48, 48);
  bottomCoat = ftPlain(bottom);
  hull = fmCoat(grey);
  rimCoat = ftPlain(rim);
  wallCoat = fmCoat(wall);
  deckCoat = fmCoat(deck);
  stripeCoat = ftPlain(stripe);
  ftInset(kFbPlan, 8, FB_SIDE, in);

  /* Below the waterline, red antifouling with its chine rounded. */
  ok = ftSlab(out, SCENE3D_AXIS_Y, kFbPlan, 8, -0.06f, 0.006f, 0.025f, 0.0f,
              &bottomCoat, 0);
  /* The sides, but over the bow where the ramp is; a pale stripe at the
     waterline; the gunwale's top; and the well's walls inside. */
  for (i = 0; i < 8 && ok; i++) {
    int j = (i + 1) % 8;
    float a0[3], a1[3], b0[3], b1[3], c0[3], c1[3], away[3];
    float top = i == 0 ? 0.035f : FB_TOP;
    a0[0] = kFbPlan[i][0];
    a0[1] = 0.005f;
    a0[2] = kFbPlan[i][1];
    a1[0] = kFbPlan[j][0];
    a1[1] = 0.005f;
    a1[2] = kFbPlan[j][1];
    b0[0] = a0[0];
    b0[1] = top;
    b0[2] = a0[2];
    b1[0] = a1[0];
    b1[1] = top;
    b1[2] = a1[2];
    ok = ftFace(out, a0, a1, b1, b0, mid, &hull);
    b0[0] = a0[0] * 1.004f;
    b0[1] = 0.019f;
    b0[2] = a0[2] * 1.004f;
    b1[0] = a1[0] * 1.004f;
    b1[1] = 0.019f;
    b1[2] = a1[2] * 1.004f;
    c0[0] = a0[0] * 1.004f;
    c0[1] = 0.005f;
    c0[2] = a0[2] * 1.004f;
    c1[0] = a1[0] * 1.004f;
    c1[1] = 0.005f;
    c1[2] = a1[2] * 1.004f;
    ok = ok && ftFace(out, c0, c1, b1, b0, mid, &stripeCoat);
    if (i == 0) continue;
    /* The gunwale's top, facing up. */
    a0[1] = a1[1] = FB_TOP;
    c0[0] = in[i][0];
    c0[1] = FB_TOP;
    c0[2] = in[i][1];
    c1[0] = in[j][0];
    c1[1] = FB_TOP;
    c1[2] = in[j][1];
    away[0] = (a0[0] + c1[0]) * 0.5f;
    away[1] = FB_TOP - 1.0f;
    away[2] = (a0[2] + c1[2]) * 0.5f;
    ok = ok && ftFace(out, a0, a1, c1, c0, away, &rimCoat);
    /* The well's wall, facing in. */
    b0[0] = c0[0];
    b0[1] = SCENE3D_BOAT_DECK_HEIGHT;
    b0[2] = c0[2];
    b1[0] = c1[0];
    b1[1] = SCENE3D_BOAT_DECK_HEIGHT;
    b1[2] = c1[2];
    away[0] = (c0[0] + c1[0]) * 2.0f;
    away[1] = 0.15f;
    away[2] = (c0[2] + c1[2]) * 2.0f;
    ok = ok && ftFace(out, b0, b1, c1, c0, away, &wallCoat);
  }
  /* The well deck, with tread strips across it. */
  {
    float ring[8][3], below[3] = { 0.0f, 0.0f, 0.0f };
    for (i = 0; i < 8; i++) {
      ring[i][0] = in[i][0];
      ring[i][1] = SCENE3D_BOAT_DECK_HEIGHT;
      ring[i][2] = in[i][1];
    }
    ok = ok && ftCap(out, (const float (*)[3])ring, 8, below, &deckCoat);
  }
  for (i = 0; i < 8 && ok; i++) {
    float z = -0.40f + 0.112f * (float)i;
    ok = ftBoxIn(out, -0.27f, SCENE3D_BOAT_DECK_HEIGHT - 0.002f, z - 0.007f,
                 0.27f, SCENE3D_BOAT_DECK_HEIGHT + 0.0055f, z + 0.007f, 0.0f,
                 tread);
  }
  /* Frames standing up the well's walls, and a rubbing strake along each
     side and across the stern. */
  for (s = -1; s <= 1 && ok; s += 2) {
    float x = (float)s * (0.34f - FB_SIDE);
    for (i = 0; i < 7 && ok; i++) {
      float z = -0.36f + 0.12f * (float)i;
      float xa = x, xb = x - (float)s * 0.012f;
      ok = ftBoxIn(out, xa < xb ? xa : xb, SCENE3D_BOAT_DECK_HEIGHT,
                   z - 0.008f, xa < xb ? xb : xa, FB_TOP - 0.004f, z + 0.008f,
                   0.0f, frame);
    }
    ok = ok && fmTubeXyz(out, (float)s * 0.344f, 0.150f, -0.43f,
                         (float)s * 0.344f, 0.150f, 0.41f, 0.010f, 6, steel);
  }
  ok = ok && fmTubeXyz(out, -0.29f, 0.150f, 0.474f, 0.29f, 0.150f, 0.474f,
                       0.010f, 6, steel);
  /* The bow ramp, raised and leaning a little forward on its hinge, ribbed
     across its face, held up by cables to winches on the bow corners. */
  {
    Scene3dMesh ramp;
    float axis[3] = { 1.0f, 0.0f, 0.0f }, at[3] = { 0.0f, 0.0f, -0.497f };
    float m[16];
    scene3dMeshInit(&ramp);
    ok = ok && ftBox(&ramp, -0.30f, 0.0f, -0.018f, 0.30f, 0.205f, 0.0f,
                     0.004f, &hull);
    for (i = 0; i < 4 && ok; i++) {
      float y = 0.030f + 0.048f * (float)i;
      ok = ftBoxIn(&ramp, -0.285f, y, -0.030f, 0.285f, y + 0.012f, -0.018f,
                   0.0f, frame);
    }
    for (s = -1; s <= 1 && ok; s += 2) {
      ok = ftBoxIn(&ramp, (float)s * 0.285f - 0.010f, 0.0f, -0.030f,
                   (float)s * 0.285f + 0.010f, 0.205f, -0.018f, 0.0f, frame);
    }
    ok = ok && fmTubeXyz(&ramp, -0.29f, 0.012f, -0.006f, 0.29f, 0.012f,
                         -0.006f, 0.014f, 8, steel);
    fmTurnAbout(m, axis, -0.12f, at);
    ok = ok && scene3dMeshAppend(out, &ramp, m, NULL);
    scene3dMeshFree(&ramp);
  }
  for (s = -1; s <= 1 && ok; s += 2) {
    static const float kWinch[4][2] = { { 0.0f, 0.016f }, { 0.024f, 0.016f },
                                        { 0.028f, 0.010f }, { 0.030f, 0.0f } };
    float x = (float)s * 0.322f;
    ok = fmTurned(out, x, FB_TOP, -0.445f, kWinch, 4, 8, steel) &&
         fmTubeXyz(out, (float)s * 0.27f, 0.198f, -0.522f, x, FB_TOP + 0.02f,
                   -0.445f, 0.003f, 4, cable);
  }
  /* Bollards on the gunwale. */
  for (s = -1; s <= 1 && ok; s += 2) {
    static const float kBollard[5][2] = { { 0.0f, 0.011f }, { 0.020f, 0.010f },
                                          { 0.022f, 0.015f }, { 0.028f, 0.015f },
                                          { 0.030f, 0.0f } };
    ok = fmTurned(out, (float)s * 0.327f, FB_TOP, -0.25f, kBollard, 5, 8,
                  steel) &&
         fmTurned(out, (float)s * 0.327f, FB_TOP, 0.33f, kBollard, 5, 8,
                  steel);
  }
  /* A life ring on the stern. */
  for (i = 0; i < 12 && ok; i++) {
    float a0 = 2.0f * PI_F * (float)i / 12.0f, a1 = a0 + 2.0f * PI_F / 12.0f;
    float p[3], q[3];
    p[0] = 0.16f + 0.042f * cosf(a0);
    p[1] = 0.095f + 0.042f * sinf(a0);
    p[2] = 0.486f;
    q[0] = 0.16f + 0.042f * cosf(a1);
    q[1] = 0.095f + 0.042f * sinf(a1);
    q[2] = 0.486f;
    ok = fmTube(out, p, q, 0.011f, 0.011f, 5, (i % 3) == 0 ? ringB : ringA);
  }
  /* Rust weeping down the sides, scuffed paint and a worn deck. */
  fmWearSet(&w, 0.16f, 0.30f, 0.22f, 0.0f, 11.0f);
  setRgb(w.streakCol, 112, 64, 40);
  setRgb(w.chipCol, 150, 152, 152);
  fmWear(out, first, out->vertCount, &w);
  return ok;
}

/* The white water the fuller boat pushes up, as addBowWave lays it but
 * round that boat's square bow. */
static bool addBowWaveFull(Scene3dMesh *out) {
  static const uint8_t kWhite[3] = { 240, 246, 251 };
  static const float kSide[6][6] = {
    { 0.00f, -0.53f, 0.00f, -0.80f, 1.00f, 0.050f },
    { 0.24f, -0.52f, 0.44f, -0.68f, 1.00f, 0.044f },
    { 0.35f, -0.43f, 0.62f, -0.48f, 0.92f, 0.026f },
    { 0.35f, 0.04f, 0.60f, 0.06f, 0.75f, 0.014f },
    { 0.35f, 0.30f, 0.56f, 0.36f, 0.55f, 0.010f },
    { 0.31f, 0.48f, 0.46f, 0.58f, 0.35f, 0.010f }
  };
  const float broken = 0.30f;
  uint32_t first;
  int i, side;

  for (side = -1; side <= 1; side += 2) {
    if (!scene3dMeshReserve(out, 18, 60)) return false;
    first = out->vertCount;
    for (i = 0; i < 6; i++) {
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

bool scene3dModelBoatFull(Scene3dMesh *out) { return boatFull(out); }

/* -- the mine -- */

bool scene3dModelMineFull(Scene3dMesh *out) {
  static const float kBody[10][2] = {
    { -0.006f, 0.117f }, { 0.006f, 0.117f }, { 0.007f, 0.124f },
    { 0.014f, 0.124f },  { 0.015f, 0.117f }, { 0.034f, 0.116f },
    { 0.042f, 0.110f },  { 0.047f, 0.090f }, { 0.048f, 0.050f },
    { 0.048f, 0.000f }
  };
  static const float kPlate[5][2] = { { 0.000f, 0.068f }, { 0.004f, 0.066f },
                                      { 0.008f, 0.060f }, { 0.009f, 0.050f },
                                      { 0.010f, 0.000f } };
  static const float kFuze[5][2] = { { 0.000f, 0.020f }, { 0.006f, 0.019f },
                                     { 0.008f, 0.014f }, { 0.012f, 0.012f },
                                     { 0.014f, 0.000f } };
  static const float kBand[4][2] = { { 0.030f, 0.0f }, { 0.030f, 0.1172f },
                                     { 0.036f, 0.1166f }, { 0.036f, 0.0f } };
  uint8_t body[4], plate[4], fuze[4], band[4], earth[4], handle[4];
  uint8_t crossCol[4], edgeCol[4];
  uint32_t first = out->vertCount, mineFrom;
  FmWear w;
  bool ok = true;
  int i, k;

  setRgb(body, 80, 88, 54);
  setRgb(plate, 92, 98, 64);
  setRgb(fuze, 56, 58, 50);
  setRgb(band, 206, 176, 52);
  setRgb(earth, 100, 76, 54);
  setRgb(handle, 72, 72, 70);
  setRgb(crossCol, 255, 226, 40);
  setRgb(edgeCol, 34, 28, 8);
  /* The plain mine's cross under it, as it is, so that the mine shows from
     straight above and far off. */
  for (i = 0; i < 4 && ok; i++) {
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
    up = (p[1][2] - p[0][2]) * (p[2][0] - p[0][0]) -
         (p[1][0] - p[0][0]) * (p[2][2] - p[0][2]);
    ok = up > 0.0f ? scene3dMeshAddQuad(out, p[0], p[1], p[2], p[3], NULL,
                                        edge ? edgeCol : crossCol)
                   : scene3dMeshAddQuad(out, p[3], p[2], p[1], p[0], NULL,
                                        edge ? edgeCol : crossCol);
  }
  if (ok) scene3dMeshSetMaterial(out, first, SCENE3D_MATERIAL_UNLIT);
  /* Turned earth heaped round it, in a ring that is not quite round, and a
     few clods. */
  {
    const int sides = 14;
    float ring[3][14][3], below[3] = { 0.0f, -1.0f, 0.0f };
    TankCoat coat = ftPlain(earth);
    uint32_t from = out->vertCount, v;
    for (k = 0; k < sides; k++) {
      float a = 2.0f * PI_F * (float)k / (float)sides;
      float r1 = 0.150f * (1.0f + 0.12f * sinf(3.0f * a + 1.0f));
      float r2 = 0.225f * (1.0f + 0.10f * sinf(2.0f * a + 0.5f) +
                           0.06f * sinf(5.0f * a));
      ring[0][k][0] = cosf(a) * 0.11f;
      ring[0][k][1] = 0.024f;
      ring[0][k][2] = sinf(a) * 0.11f;
      ring[1][k][0] = cosf(a) * r1;
      ring[1][k][1] = 0.020f;
      ring[1][k][2] = sinf(a) * r1;
      ring[2][k][0] = cosf(a) * r2;
      ring[2][k][1] = 0.004f;
      ring[2][k][2] = sinf(a) * r2;
    }
    for (k = 0; k < sides && ok; k++) {
      int j = (k + 1) % sides, r;
      for (r = 0; r < 2 && ok; r++) {
        ok = ftFace(out, ring[r][k], ring[r][j], ring[r + 1][j],
                    ring[r + 1][k], below, &coat);
      }
    }
    for (v = from; ok && v < out->vertCount; v++) {
      float n = ftHash((int)(out->verts[v].pos[0] * 200.0f),
                       (int)(out->verts[v].pos[2] * 200.0f), 31);
      darken(out->verts[v].rgba, out->verts[v].rgba, 0.25f * n);
    }
    ok = ok && fmRubble(out, 5, 0.15f, 0.25f, 0.004f, 0.016f, earth, 33);
  }
  /* The mine, half out of the earth: a ribbed olive drum, its pressure
     plate and fuze, a yellow band and a carrying handle. */
  mineFrom = out->vertCount;
  ok = ok && fmTurned(out, 0.0f, 0.0f, 0.0f, kBody, 10, 14, body) &&
       fmTurned(out, 0.0f, 0.0f, 0.0f, kBand, 4, 14, band) &&
       fmTurned(out, 0.0f, 0.048f, 0.0f, kPlate, 5, 12, plate) &&
       fmTurned(out, 0.0f, 0.058f, 0.0f, kFuze, 5, 8, fuze);
  {
    float a[3] = { 0.075f, 0.046f, -0.085f }, b[3] = { 0.098f, 0.064f, -0.055f };
    float c[3] = { 0.110f, 0.046f, -0.020f };
    ok = ok && fmTube(out, a, b, 0.004f, 0.004f, 5, handle) &&
         fmTube(out, b, c, 0.004f, 0.004f, 5, handle);
  }
  fmWearSet(&w, 0.20f, 0.10f, 0.30f, 0.55f, 17.0f);
  setRgb(w.chipCol, 128, 130, 126);
  w.foot = 0.004f;
  fmWear(out, mineFrom, out->vertCount, &w);
  return ok;
}

/* -- the shell -- */

bool scene3dModelShellFull(Scene3dMesh *out, bool hot) {
  /* Along its axis from the tail (z 0.07) forward to the nose's tip. */
  static const float kBody[5][2] = { { 0.000f, 0.000f }, { 0.000f, 0.024f },
                                     { 0.010f, 0.0295f }, { 0.122f, 0.0295f },
                                     { 0.122f, 0.000f } };
  static const float kNose[7][2] = { { 0.122f, 0.0295f }, { 0.150f, 0.0278f },
                                     { 0.178f, 0.0232f }, { 0.203f, 0.0162f },
                                     { 0.222f, 0.0086f }, { 0.236f, 0.0025f },
                                     { 0.240f, 0.0000f } };
  static const float kBand[4][2] = { { 0.016f, 0.0f }, { 0.016f, 0.0318f },
                                     { 0.034f, 0.0318f }, { 0.034f, 0.0f } };
  static const float kMark[4][2] = { { 0.108f, 0.0f }, { 0.108f, 0.0300f },
                                     { 0.118f, 0.0300f }, { 0.118f, 0.0f } };
  float from[3] = { 0.0f, 0.0f, 0.07f }, dir[3] = { 0.0f, 0.0f, -1.0f };
  uint8_t body[4], nose[4], band[4], mark[4];
  Scene3dMesh trail;
  bool ok;
  setRgb(body, 210, 172, 76);
  setRgb(nose, 88, 90, 88);
  setRgb(band, 190, 104, 56);
  setRgb(mark, 196, 40, 30);
  ok = ftLathe(out, from, dir, kBody, 5, 12, 0.0f, body,
               SCENE3D_MATERIAL_PLAIN, 0.0f) &&
       ftLathe(out, from, dir, kNose, 7, 12, 0.0f, nose,
               SCENE3D_MATERIAL_PLAIN, 0.0f) &&
       ftLathe(out, from, dir, kBand, 4, 12, 0.0f, band,
               SCENE3D_MATERIAL_PLAIN, 0.0f) &&
       ftLathe(out, from, dir, kMark, 4, 12, 0.0f, mark,
               SCENE3D_MATERIAL_PLAIN, 0.0f);
  /* The plain or hot shell's glow, tracer and trail of smoke behind it. */
  scene3dMeshInit(&trail);
  ok = ok && (hot ? shellHot(&trail) : scene3dModelShell(&trail)) &&
       fmAppendEffects(out, &trail);
  scene3dMeshFree(&trail);
  return ok;
}

/* -- the builder -- */

/* A point of the builder's upper body, given standing upright, leant
 * forward by `lean` radians about his hips at height hip and lifted by
 * lift. */
static void fbAt(float out[3], float x, float y, float z, float hip,
                 float lean, float lift) {
  float c = cosf(lean), s = sinf(lean), dy = y - hip;
  out[0] = x;
  out[1] = hip + dy * c + z * s + lift;
  out[2] = -dy * s + z * c;
}

bool scene3dModelBuilderFull(Scene3dMesh *out, const uint8_t team[4],
                             bool parachute, int pose, bool oneShade) {
  static const float kHelmet[7][2] = {
    { -0.004f, 0.000f }, { -0.004f, 0.043f }, { 0.002f, 0.043f },
    { 0.006f, 0.037f },  { 0.024f, 0.035f },  { 0.044f, 0.020f },
    { 0.054f, 0.000f }
  };
  const float hip = 0.135f;
  bool walk, workUp, work;
  uint8_t cloth[4], clothDark[4], boot[4], skin[4], vest[4], stripe[4];
  uint8_t pack[4], belt[4], steel[4], wood[4], helmet[4], roll[4];
  float knee[2][3], ankle[2][3], lean, lift, low;
  float upper[16], axis[3] = { 1.0f, 0.0f, 0.0f }, at[3];
  uint32_t first = out->vertCount, helmetFrom, helmetTo;
  Scene3dMesh part;
  TankCoat clothCoat, vestCoat, packCoat;
  FmWear w;
  bool ok = true;
  int s, k;

  if (team == NULL) team = kGrey;
  if (pose < 0 || pose >= SCENE3D_BUILDER_POSES || parachute) {
    pose = SCENE3D_BUILDER_STAND;
  }
  walk = pose == SCENE3D_BUILDER_WALK_A || pose == SCENE3D_BUILDER_WALK_B;
  workUp = pose == SCENE3D_BUILDER_WORK_A;
  work = workUp || pose == SCENE3D_BUILDER_WORK_B;
  setRgb(cloth, 90, 102, 64);
  setRgb(clothDark, 72, 82, 52);
  setRgb(boot, 54, 42, 32);
  setRgb(skin, 214, 172, 132);
  setRgb(vest, 226, 112, 36);
  setRgb(stripe, 232, 232, 214);
  setRgb(pack, 116, 100, 66);
  setRgb(belt, 58, 54, 40);
  setRgb(steel, 104, 106, 108);
  setRgb(wood, 138, 96, 56);
  setRgb(roll, 76, 82, 56);
  darken(helmet, team, 0.06f);
  clothCoat = ftPlain(cloth);
  vestCoat = ftPlain(vest);
  packCoat = ftPlain(pack);
  scene3dMeshInit(&part);

  /* The legs, from each hip through the knee to the ankle, swung from the
     hip and bent at the knee: north (-z) is ahead. */
  for (s = 0; s < 2; s++) {
    float side = s == 0 ? -1.0f : 1.0f, swing = 0.03f, bend = 0.05f;
    if (walk) {
      bool ahead = (pose == SCENE3D_BUILDER_WALK_A) == (s == 0);
      swing = ahead ? -0.42f : 0.34f;
      bend = ahead ? 0.12f : 0.55f;
    } else if (work) {
      swing = s == 0 ? -0.30f : 0.22f;
      bend = s == 0 ? 0.35f : 0.08f;
    }
    knee[s][0] = side * 0.029f;
    knee[s][1] = hip - 0.052f * cosf(swing);
    knee[s][2] = 0.052f * sinf(swing);
    ankle[s][0] = side * 0.030f;
    ankle[s][1] = knee[s][1] - 0.050f * cosf(swing + bend);
    ankle[s][2] = knee[s][2] + 0.050f * sinf(swing + bend);
  }
  /* The body stands on the lower foot. */
  low = ankle[0][1] < ankle[1][1] ? ankle[0][1] : ankle[1][1];
  lift = 0.036f - low;
  for (s = 0; s < 2 && ok; s++) {
    float side = s == 0 ? -1.0f : 1.0f, h[3];
    TankCoat bootCoat = ftPlain(boot);
    knee[s][1] += lift;
    ankle[s][1] += lift;
    h[0] = side * 0.027f;
    h[1] = hip + lift;
    h[2] = 0.0f;
    ok = fmLimb(out, h, knee[s], 0.019f, 0.016f, 8, cloth) &&
         fmBall(out, knee[s], 0.0165f, 6, 3, cloth) &&
         fmLimb(out, knee[s], ankle[s], 0.016f, 0.013f, 8, cloth) &&
         ftBox(out, ankle[s][0] - 0.015f, ankle[s][1] - 0.036f,
               ankle[s][2] - 0.032f, ankle[s][0] + 0.015f,
               ankle[s][1] + 0.004f, ankle[s][2] + 0.014f, 0.006f, &bootCoat);
  }
  /* The upper body, leant forward to swing the hammer down. */
  lean = pose == SCENE3D_BUILDER_WORK_B ? 0.30f
         : workUp                      ? -0.06f
         : walk                        ? 0.08f
                                       : 0.0f;
  at[0] = 0.0f;
  at[1] = hip + lift;
  at[2] = 0.0f;
  fmTurnAbout(upper, axis, -lean, at);
  scene3dMeshClear(&part);
  ok = ok &&
       ftBox(&part, -0.043f, -0.012f, -0.027f, 0.043f, 0.097f, 0.027f, 0.012f,
             &clothCoat) &&
       ftBox(&part, -0.047f, 0.014f, -0.031f, 0.047f, 0.091f, 0.031f, 0.010f,
             &vestCoat) &&
       ftBoxIn(&part, -0.0478f, 0.040f, -0.0318f, 0.0478f, 0.048f, 0.0318f,
               0.0f, stripe) &&
       ftBoxIn(&part, -0.046f, -0.008f, -0.030f, 0.046f, 0.007f, 0.030f, 0.0f,
               belt) &&
       ftBoxIn(&part, -0.034f, -0.006f, -0.036f, -0.012f, 0.012f, -0.028f,
               0.0f, clothDark) &&
       ftBoxIn(&part, 0.012f, -0.006f, -0.036f, 0.034f, 0.012f, -0.028f, 0.0f,
               clothDark) &&
       ftBox(&part, -0.036f, 0.015f, 0.030f, 0.036f, 0.100f, 0.066f, 0.010f,
             &packCoat) &&
       fmTubeXyz(&part, -0.036f, 0.112f, 0.052f, 0.036f, 0.112f, 0.052f,
                 0.0125f, 8, roll) &&
       fmTubeXyz(&part, 0.0f, 0.095f, 0.0f, 0.0f, 0.114f, 0.0f, 0.012f, 6,
                 skin);
  {
    float head[3] = { 0.0f, 0.133f, -0.002f };
    uint8_t eye[4];
    setRgb(eye, 40, 30, 26);
    /* His head, with eyes and a nose under the helmet's brim. */
    ok = ok && fmBall(&part, head, 0.027f, 8, 5, skin) &&
         ftBoxIn(&part, -0.014f, 0.119f, -0.0262f, -0.006f, 0.125f, -0.020f,
                 0.0f, eye) &&
         ftBoxIn(&part, 0.006f, 0.119f, -0.0262f, 0.014f, 0.125f, -0.020f,
                 0.0f, eye) &&
         ftBoxIn(&part, -0.0035f, 0.109f, -0.031f, 0.0035f, 0.120f, -0.022f,
                 0.0f, skin);
  }
  ok = ok && scene3dMeshAppend(out, &part, upper, NULL);
  /* The arms, from each shoulder through the elbow to the hand: hanging,
     swinging against the legs, gripping the hammer or holding the
     parachute's cords. */
  for (s = 0; s < 2 && ok; s++) {
    float side = s == 0 ? -1.0f : 1.0f, sh[3], el[3], ha[3];
    float ex, ey, ez, hx, hy, hz;
    if (parachute) {
      ex = side * 0.082f; ey = 0.258f; ez = 0.008f;
      hx = side * 0.086f; hy = 0.300f; hz = 0.0f;
    } else if (workUp) {
      ex = side * 0.050f; ey = 0.272f; ez = -0.036f;
      hx = side * 0.013f; hy = 0.318f; hz = -0.060f;
    } else if (work) {
      ex = side * 0.050f; ey = 0.182f; ez = -0.056f;
      hx = side * 0.013f; hy = 0.148f; hz = -0.092f;
    } else if (walk) {
      bool ahead = (pose == SCENE3D_BUILDER_WALK_A) == (s == 1);
      float a = ahead ? -0.45f : 0.40f, b = ahead ? -0.85f : 0.30f;
      ex = side * 0.064f;
      ey = 0.222f - 0.052f * cosf(a);
      ez = 0.052f * sinf(a);
      hx = side * 0.066f;
      hy = ey - 0.050f * cosf(b);
      hz = ez + 0.050f * sinf(b);
    } else {
      ex = side * 0.067f; ey = 0.170f; ez = 0.006f;
      hx = side * 0.069f; hy = 0.121f; hz = -0.006f;
    }
    fbAt(sh, side * 0.058f, 0.222f, 0.0f, hip, lean, lift);
    fbAt(el, ex, ey, ez, hip, lean, lift);
    fbAt(ha, hx, hy, hz, hip, lean, lift);
    ok = fmBall(out, sh, 0.0165f, 8, 4, cloth) &&
         fmLimb(out, sh, el, 0.015f, 0.013f, 8, cloth) &&
         fmBall(out, el, 0.013f, 6, 3, cloth) &&
         fmLimb(out, el, ha, 0.013f, 0.011f, 8, cloth) &&
         fmBall(out, ha, 0.012f, 5, 3, skin);
  }
  /* The hammer: swung up over his shoulder, or brought down on the ground
     in front of him. */
  if (ok && work) {
    float grip[3], tip[3], tail[3], d[3], across[3], a[3], b[3];
    int c;
    fbAt(grip, 0.0f, workUp ? 0.318f : 0.148f, workUp ? -0.060f : -0.092f,
         hip, lean, lift);
    if (workUp) {
      fbAt(tip, 0.0f, 0.345f, 0.062f, hip, lean, lift);
    } else {
      tip[0] = 0.0f;
      tip[1] = 0.040f;
      tip[2] = -0.150f;
    }
    ftSub(d, tip, grip);
    for (c = 0; c < 3; c++) tail[c] = grip[c] - d[c] * 0.15f;
    ftNormalise(d);
    across[0] = 0.0f;
    across[1] = -d[2];
    across[2] = d[1];
    for (c = 0; c < 3; c++) {
      a[c] = tip[c] - across[c] * 0.028f;
      b[c] = tip[c] + across[c] * 0.028f;
    }
    ok = fmTube(out, tail, tip, 0.0055f, 0.0055f, 6, wood) &&
         fmTube(out, a, b, 0.013f, 0.013f, 8, steel);
  }
  /* The helmet in the team colour, over the brow. */
  helmetFrom = out->vertCount;
  scene3dMeshClear(&part);
  ok = ok && fmTurned(&part, 0.0f, 0.128f, -0.002f, kHelmet, 7, 10, helmet) &&
       scene3dMeshAppend(out, &part, upper, NULL);
  helmetTo = out->vertCount;

  if (ok && parachute) {
    /* The canopy: twelve gores alternately white and orange, billowing
       between their seams, darker inside, with a vent at the top; and the
       cords from each seam at its skirt to the shoulder on that side. */
    enum { GORES = 12, RINGS = 5 };
    static const float kPhi[RINGS] = { 0.0f, 0.45f, 0.86f, 1.20f, 1.48f };
    const float ra = 0.31f, rb = 0.23f, yc = 0.58f;
    uint8_t goreA[4], goreB[4], inA[4], inB[4], cord[4], vent[4];
    float centre[3];
    int g, r;
    setRgb(goreA, 242, 240, 230);
    setRgb(goreB, 228, 100, 48);
    darken(inA, goreA, 0.30f);
    darken(inB, goreB, 0.30f);
    setRgb(cord, 84, 80, 76);
    setRgb(vent, 70, 64, 58);
    centre[0] = 0.0f;
    centre[1] = yc;
    centre[2] = 0.0f;
    for (g = 0; g < GORES && ok; g++) {
      TankCoat outCoat = ftPlain((g & 1) ? goreB : goreA);
      TankCoat inCoat = ftPlain((g & 1) ? inB : inA);
      for (k = 0; k < 2 && ok; k++) {
        /* Half a gore: seam to middle, or middle to the next seam. */
        float t0 = ((float)g + 0.5f * (float)k) / (float)GORES * 2.0f * PI_F;
        float t1 = t0 + PI_F / (float)GORES;
        float b0 = k == 0 ? 1.0f : 1.05f, b1 = k == 0 ? 1.05f : 1.0f;
        for (r = 0; r + 1 < RINGS && ok; r++) {
          float p[4][3], mid[3], away[3];
          int n;
          for (n = 0; n < 4; n++) {
            float th = n == 0 || n == 3 ? t0 : t1;
            float ph = kPhi[n < 2 ? r : r + 1];
            float bulge = ph > 0.0f ? (n == 0 || n == 3 ? b0 : b1) : 1.0f;
            p[n][0] = ra * sinf(ph) * bulge * cosf(th);
            p[n][1] = yc + rb * cosf(ph);
            p[n][2] = ra * sinf(ph) * bulge * sinf(th);
          }
          for (n = 0; n < 3; n++) {
            mid[n] = (p[0][n] + p[1][n] + p[2][n] + p[3][n]) * 0.25f;
            away[n] = mid[n] * 2.0f - centre[n];
          }
          if (r == 0) {
            ok = ftTri(out, p[0], p[2], p[3], centre, &outCoat) &&
                 ftTri(out, p[0], p[2], p[3], away, &inCoat);
          } else {
            ok = ftFace(out, p[0], p[1], p[2], p[3], centre, &outCoat) &&
                 ftFace(out, p[0], p[1], p[2], p[3], away, &inCoat);
          }
        }
      }
    }
    {
      static const float kVent[3][2] = { { 0.0f, 0.032f }, { 0.008f, 0.026f },
                                         { 0.010f, 0.0f } };
      ok = ok && fmTurned(out, 0.0f, yc + rb - 0.004f, 0.0f, kVent, 3, 10,
                          vent);
    }
    for (g = 0; g < GORES && ok; g++) {
      float th = (float)g / (float)GORES * 2.0f * PI_F;
      float skirt[3], shoulder[3];
      skirt[0] = ra * sinf(kPhi[RINGS - 1]) * cosf(th) * 0.985f;
      skirt[1] = yc + rb * cosf(kPhi[RINGS - 1]) - 0.002f;
      skirt[2] = ra * sinf(kPhi[RINGS - 1]) * sinf(th) * 0.985f;
      fbAt(shoulder, skirt[0] < 0.0f ? -0.058f : 0.058f, 0.228f, 0.0f, hip,
           lean, lift);
      ok = addRod(out, skirt, shoulder, 0.0022f, cord);
    }
  }
  scene3dMeshFree(&part);
  /* Dust on his boots and trousers, and his clothes a little stained. */
  fmWearSet(&w, 0.12f, 0.0f, 0.0f, 0.45f, 19.0f);
  fmWear(out, first, helmetFrom, &w);
  if (!oneShade) {
    fmWearSet(&w, 0.10f, 0.0f, 0.15f, 0.0f, 23.0f);
    fmWear(out, helmetFrom, helmetTo, &w);
  }
  return ok;
}

/* The tank, plain or fuller, with or without its camouflage, leaning. */
static bool tankLevel(Scene3dMesh *out, const uint8_t team[4], bool full,
                      bool camo) {
  return full ? tankFullAt(out, team, 0.0f, camo) : scene3dModelTank(out, team);
}

static bool tankLeaning(Scene3dMesh *out, const uint8_t team[4], float pitch,
                        float roll, bool full, bool camo) {
  Scene3dMesh level;
  float m[16];
  bool ok;

  if (pitch == 0.0f && roll == 0.0f) return tankLevel(out, team, full, camo);
  scene3dMeshInit(&level);
  scene3dModelLeanMatrix(m, pitch, roll);
  ok = tankLevel(&level, team, full, camo) &&
       scene3dMeshAppend(out, &level, m, NULL);
  scene3dMeshFree(&level);
  return ok;
}

bool scene3dModelTankLeaning(Scene3dMesh *out, const uint8_t team[4],
                             float pitch, float roll) {
  return tankLeaning(out, team, pitch, roll, false, false);
}

bool scene3dModelHasFull(Scene3dModelKind kind) {
  switch (kind) {
    case SCENE3D_MODEL_TANK:
    case SCENE3D_MODEL_TANK_BOAT:
    case SCENE3D_MODEL_WRECK:
    case SCENE3D_MODEL_BOAT:
    case SCENE3D_MODEL_BUILDER:
    case SCENE3D_MODEL_BUILDER_CHUTE:
    case SCENE3D_MODEL_PILL:
    case SCENE3D_MODEL_BASE:
    case SCENE3D_MODEL_MINE:
    case SCENE3D_MODEL_SHELL:
    case SCENE3D_MODEL_AERIAL:
      return true;
    default:
      return false;
  }
}

int scene3dModelFullParam(Scene3dModelKind kind, int param, bool miniature) {
  if (!miniature || !scene3dModelHasFull(kind) || param < 0 ||
      param >= SCENE3D_MODEL_FULL) {
    return param;
  }
  return param + SCENE3D_MODEL_FULL;
}

int scene3dModelPlainParam(Scene3dModelKind kind, int param) {
  if (scene3dModelHasFull(kind) && param >= SCENE3D_MODEL_FULL &&
      param < 4 * SCENE3D_MODEL_FULL && (param & SCENE3D_MODEL_FULL)) {
    return param & (SCENE3D_MODEL_FULL - 1);
  }
  return param;
}

bool scene3dModelBuild(Scene3dMesh *out, Scene3dModelKind kind, int param,
                       const uint8_t colour[4]) {
  bool full = scene3dModelPlainParam(kind, param) != param;
  bool camo = !full || (param & SCENE3D_MODEL_FULL_ONE_SHADE) == 0;
  param = scene3dModelPlainParam(kind, param);
  switch (kind) {
    case SCENE3D_MODEL_TANK: {
      float pitch, roll;
      scene3dModelTankLeanOfParam(param, &pitch, &roll);
      return tankLeaning(out, colour, pitch, roll, full, camo);
    }
    case SCENE3D_MODEL_TANK_BOAT:
      if (full) return tankOnBoatFull(out, colour, camo);
      return scene3dModelTankOnBoat(out, colour);
    case SCENE3D_MODEL_BOAT:
      if (full) return scene3dModelBoatFull(out);
      return scene3dModelBoat(out);
    case SCENE3D_MODEL_BUILDER:
      if (full) return scene3dModelBuilderFull(out, colour, false, param, !camo);
      return scene3dModelBuilderPose(out, colour, false, param);
    case SCENE3D_MODEL_BUILDER_CHUTE: {
      /* The craft rising away is the parachute here, faded as it goes. */
      uint32_t first = out->vertCount;
      bool ok = full ? scene3dModelBuilderFull(out, colour, true, 0, !camo)
                     : scene3dModelBuilder(out, colour, true);
      if (ok && param > SCENE3D_LANDER &&
          param < SCENE3D_LANDER + SCENE3D_LANDER_FADES) {
        scene3dModelFadeFrom(out, first,
                             scene3dModelLanderAlpha(param - SCENE3D_LANDER));
      }
      return ok;
    }
    case SCENE3D_MODEL_PILL:
      if (full) return scene3dModelPillFull(out, colour, param, !camo);
      return scene3dModelPill(out, colour, param);
    case SCENE3D_MODEL_BASE:
      if (full) return scene3dModelBaseFull(out, colour, !camo);
      return scene3dModelBase(out, colour);
    case SCENE3D_MODEL_TREE:
      if (param >= SCENE3D_TREE_FELLED &&
          param < SCENE3D_TREE_FELLED + SCENE3D_FELLED_COUNT) {
        return scene3dGroundFelledModel(out, param - SCENE3D_TREE_FELLED);
      }
      return scene3dModelTree(out, (unsigned)param);
    case SCENE3D_MODEL_MINE:
      if (full) return scene3dModelMineFull(out);
      return scene3dModelMine(out);
    case SCENE3D_MODEL_SHELL:
      if (full) return scene3dModelShellFull(out, param == SCENE3D_SHELL_HOT);
      if (param == SCENE3D_SHELL_HOT) return shellHot(out);
      return scene3dModelShell(out);
    case SCENE3D_MODEL_EXPLOSION:
      if (param >= SCENE3D_EXPLOSION_STAGES && param < SCENE3D_BLAST_PARAMS) {
        int which = param / SCENE3D_EXPLOSION_STAGES - 1;
        return scene3dModelBlast(out, which / SCENE3D_BLAST_VARIANTS,
                                 which % SCENE3D_BLAST_VARIANTS,
                                 param % SCENE3D_EXPLOSION_STAGES);
      }
      if (param >= SCENE3D_BLAST_HEART &&
          param < SCENE3D_BLAST_HEART + SCENE3D_EXPLOSION_STAGES) {
        return blastHeart(out, param - SCENE3D_BLAST_HEART);
      }
      return scene3dModelExplosion(out, param);
    case SCENE3D_MODEL_PUFF:
      if (param >= SCENE3D_PUFF_FIRE &&
          param < SCENE3D_PUFF_FIRE + SCENE3D_FIRE_STAGES) {
        return puffFire(out, colour, param - SCENE3D_PUFF_FIRE, 1.0f);
      }
      if (param >= SCENE3D_PUFF_FIRE_THIN &&
          param < SCENE3D_PUFF_FIRE_THIN + SCENE3D_FIRE_STAGES) {
        return puffFire(out, colour, param - SCENE3D_PUFF_FIRE_THIN,
                        SCENE3D_FIRE_THIN_ALPHA);
      }
      if (param >= SCENE3D_PUFF_BILLOW &&
          param < SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES) {
        return puffBillow(out, colour, param - SCENE3D_PUFF_BILLOW);
      }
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
      if (param >= SCENE3D_FLASH_GROUND &&
          param < SCENE3D_FLASH_GROUND + SCENE3D_FLASH_GROUND_STAGES) {
        return flashGround(out, param - SCENE3D_FLASH_GROUND);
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
      if (param >= SCENE3D_STREAMERS &&
          param < SCENE3D_STREAMERS + SCENE3D_STREAMER_STAGES) {
        return streamersFlying(out, param - SCENE3D_STREAMERS);
      }
      if (param >= SCENE3D_CANOPY &&
          param < SCENE3D_CANOPY + SCENE3D_CANOPY_STAGES) {
        return scene3dModelCanopy(out, param - SCENE3D_CANOPY);
      }
      if (param == SCENE3D_PILL_CHUNK) {
        return scene3dModelPillChunk(out, colour);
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
      if (full) return scene3dModelWreckFullPart(out, param);
      return scene3dModelWreckPart(out, param);
    case SCENE3D_MODEL_SCAFFOLD:
      return scene3dModelScaffold(out, param);
    case SCENE3D_MODEL_SPARKS:
      if (param >= SCENE3D_EMBERS &&
          param < SCENE3D_EMBERS + SCENE3D_EMBER_PHASES) {
        return embersRising(out, param - SCENE3D_EMBERS);
      }
      return scene3dModelSparks(out, param);
    case SCENE3D_MODEL_AERIAL:
      return scene3dModelAerial(out, colour,
                                full ? param + SCENE3D_MODEL_FULL : param);
    case SCENE3D_MODEL_BIRD:
      return scene3dModelBird(out, param);
    default:
      return false;
  }
}

bool scene3dTankPictureCompose(const uint8_t *src, int srcW, int srcH,
                               int srcPitch, const uint8_t backing[3],
                               uint8_t *out) {
  const int w = SCENE3D_TANK_PICTURE_W, h = SCENE3D_TANK_PICTURE_H;
  float fit, drawnW, drawnH, left, top;
  int x, y, c;
  if (src == NULL || out == NULL || backing == NULL || srcW < 1 ||
      srcH < 1 || srcPitch < srcW * 4) {
    return false;
  }
  /* As big as fits, in the middle. */
  fit = (float)w / (float)srcW;
  if ((float)h / (float)srcH < fit) fit = (float)h / (float)srcH;
  drawnW = (float)srcW * fit;
  drawnH = (float)srcH * fit;
  left = ((float)w - drawnW) * 0.5f;
  top = ((float)h - drawnH) * 0.5f;
  for (y = 0; y < h; y++) {
    for (x = 0; x < w; x++) {
      uint8_t *o = out + ((size_t)y * (size_t)w + (size_t)x) * 4;
      float mx = (float)x + 0.5f, my = (float)y + 0.5f;
      /* src's colour times its alpha, and its alpha, read between the four
         pixels nearest this pixel's middle, the edge held past the edge. */
      float sum[3] = { 0.0f, 0.0f, 0.0f }, a = 0.0f;
      if (mx >= left && mx < left + drawnW && my >= top && my < top + drawnH) {
        float sx = (mx - left) / fit - 0.5f, sy = (my - top) / fit - 0.5f;
        int x0, y0, dx, dy;
        float fx, fy;
        if (sx < 0.0f) sx = 0.0f;
        if (sy < 0.0f) sy = 0.0f;
        if (sx > (float)(srcW - 1)) sx = (float)(srcW - 1);
        if (sy > (float)(srcH - 1)) sy = (float)(srcH - 1);
        x0 = (int)sx;
        y0 = (int)sy;
        fx = sx - (float)x0;
        fy = sy - (float)y0;
        for (dy = 0; dy < 2; dy++) {
          for (dx = 0; dx < 2; dx++) {
            int px = x0 + dx < srcW ? x0 + dx : x0;
            int py = y0 + dy < srcH ? y0 + dy : y0;
            float share = (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
            const uint8_t *p =
                src + (size_t)py * (size_t)srcPitch + (size_t)px * 4;
            float pa = (float)p[3] / 255.0f * share;
            for (c = 0; c < 3; c++) sum[c] += (float)p[c] * pa;
            a += pa;
          }
        }
      }
      if (a > 1.0f) a = 1.0f;
      for (c = 0; c < 3; c++) {
        float value = sum[c] + (float)backing[c] * (1.0f - a);
        if (value > 255.0f) value = 255.0f;
        o[c] = (uint8_t)(value + 0.5f);
      }
      o[3] = 255;
    }
  }
  return true;
}
