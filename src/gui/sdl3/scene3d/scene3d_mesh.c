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
 *Name:          Scene3D Mesh
 *Filename:      scene3d_mesh.c
 *Purpose:
 *  Growing a Scene3dMesh and appending simple solids to it.
 *  See scene3d_mesh.h.
 *********************************************************/

#include "scene3d_mesh.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t kWhite[4] = { 255, 255, 255, 255 };

void scene3dMeshInit(Scene3dMesh *m) {
  memset(m, 0, sizeof(*m));
}

void scene3dMeshFree(Scene3dMesh *m) {
  free(m->verts);
  free(m->indices);
  memset(m, 0, sizeof(*m));
}

void scene3dMeshClear(Scene3dMesh *m) {
  m->vertCount = 0;
  m->indexCount = 0;
}

/* The most vertices or indices a mesh may hold: a room under it doubles
 * without passing what a uint32_t holds. */
#define MESH_COUNT_MAX 0x80000000u

bool scene3dMeshReserve(Scene3dMesh *m, uint32_t extraVerts,
                        uint32_t extraIndices) {
  uint32_t needVerts, needIndices;

  if (m->vertCount > MESH_COUNT_MAX ||
      extraVerts > MESH_COUNT_MAX - m->vertCount ||
      m->indexCount > MESH_COUNT_MAX ||
      extraIndices > MESH_COUNT_MAX - m->indexCount) {
    return false;
  }
  needVerts = m->vertCount + extraVerts;
  needIndices = m->indexCount + extraIndices;

  if (needVerts > m->vertCap) {
    uint32_t cap = m->vertCap < 64 ? 64 : m->vertCap;
    Scene3dVertex *grown;
    while (cap < needVerts) cap *= 2;
    if ((double)cap * (double)sizeof(*grown) > (double)SIZE_MAX) return false;
    grown = (Scene3dVertex *)realloc(m->verts, (size_t)cap * sizeof(*grown));
    if (grown == NULL) return false;
    m->verts = grown;
    m->vertCap = cap;
  }
  if (needIndices > m->indexCap) {
    uint32_t cap = m->indexCap < 96 ? 96 : m->indexCap;
    uint32_t *grown;
    while (cap < needIndices) cap *= 2;
    if ((double)cap * (double)sizeof(*grown) > (double)SIZE_MAX) return false;
    grown = (uint32_t *)realloc(m->indices, (size_t)cap * sizeof(*grown));
    if (grown == NULL) return false;
    m->indices = grown;
    m->indexCap = cap;
  }
  return true;
}

static void vecSub(float out[3], const float a[3], const float b[3]) {
  out[0] = a[0] - b[0];
  out[1] = a[1] - b[1];
  out[2] = a[2] - b[2];
}

static void vecCross(float out[3], const float a[3], const float b[3]) {
  out[0] = a[1] * b[2] - a[2] * b[1];
  out[1] = a[2] * b[0] - a[0] * b[2];
  out[2] = a[0] * b[1] - a[1] * b[0];
}

/* Unit length, or straight up for a vector too short to have a direction. */
static void vecNormalise(float v[3]) {
  float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (len < 1e-12f) {
    v[0] = 0.0f;
    v[1] = 1.0f;
    v[2] = 0.0f;
    return;
  }
  v[0] /= len;
  v[1] /= len;
  v[2] /= len;
}

/* Writes one vertex into room the caller has already reserved. */
static uint32_t putVertex(Scene3dMesh *m, const float pos[3],
                          const float normal[3], float u, float v,
                          const uint8_t rgba[4]) {
  Scene3dVertex *out = &m->verts[m->vertCount];
  out->pos[0] = pos[0];
  out->pos[1] = pos[1];
  out->pos[2] = pos[2];
  out->normal[0] = normal[0];
  out->normal[1] = normal[1];
  out->normal[2] = normal[2];
  out->uv[0] = u;
  out->uv[1] = v;
  out->tag[0] = SCENE3D_TAG_NONE;
  out->tag[1] = 0.0f;
  out->rgba[0] = rgba[0];
  out->rgba[1] = rgba[1];
  out->rgba[2] = rgba[2];
  out->rgba[3] = rgba[3];
  return m->vertCount++;
}

bool scene3dMeshAddTri(Scene3dMesh *m, const float p0[3], const float p1[3],
                       const float p2[3], const float (*uv)[2],
                       const uint8_t rgba[4]) {
  float e1[3], e2[3], n[3];
  uint32_t base;

  if (!scene3dMeshReserve(m, 3, 3)) return false;
  vecSub(e1, p1, p0);
  vecSub(e2, p2, p0);
  vecCross(n, e1, e2);
  vecNormalise(n);
  if (rgba == NULL) rgba = kWhite;

  if (uv != NULL) {
    base = putVertex(m, p0, n, uv[0][0], uv[0][1], rgba);
    putVertex(m, p1, n, uv[1][0], uv[1][1], rgba);
    putVertex(m, p2, n, uv[2][0], uv[2][1], rgba);
  } else {
    base = putVertex(m, p0, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
    putVertex(m, p1, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
    putVertex(m, p2, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
  }
  m->indices[m->indexCount++] = base;
  m->indices[m->indexCount++] = base + 1;
  m->indices[m->indexCount++] = base + 2;
  return true;
}

bool scene3dMeshAddQuad(Scene3dMesh *m, const float p0[3], const float p1[3],
                        const float p2[3], const float p3[3],
                        const Scene3dUvRect *uv, const uint8_t rgba[4]) {
  float d1[3], d2[3], n[3];
  uint32_t base;

  if (!scene3dMeshReserve(m, 4, 6)) return false;
  /* The cross of the diagonals: the plain normal of a flat quad and a fair
     one for a quad whose corners are not quite in a plane. */
  vecSub(d1, p2, p0);
  vecSub(d2, p3, p1);
  vecCross(n, d1, d2);
  vecNormalise(n);
  if (rgba == NULL) rgba = kWhite;

  if (uv != NULL) {
    base = putVertex(m, p0, n, uv->u0, uv->v0, rgba);
    putVertex(m, p1, n, uv->u0, uv->v1, rgba);
    putVertex(m, p2, n, uv->u1, uv->v1, rgba);
    putVertex(m, p3, n, uv->u1, uv->v0, rgba);
  } else {
    base = putVertex(m, p0, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
    putVertex(m, p1, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
    putVertex(m, p2, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
    putVertex(m, p3, n, SCENE3D_UV_NONE, SCENE3D_UV_NONE, rgba);
  }
  m->indices[m->indexCount++] = base;
  m->indices[m->indexCount++] = base + 1;
  m->indices[m->indexCount++] = base + 2;
  m->indices[m->indexCount++] = base;
  m->indices[m->indexCount++] = base + 2;
  m->indices[m->indexCount++] = base + 3;
  return true;
}

void scene3dMeshSetMaterial(Scene3dMesh *m, uint32_t firstVert,
                            float material) {
  uint32_t i;
  for (i = firstVert; i < m->vertCount; i++) {
    float *n = m->verts[i].normal;
    float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len < 1e-12f) continue;
    n[0] *= material / len;
    n[1] *= material / len;
    n[2] *= material / len;
  }
}

bool scene3dMeshAddBox(Scene3dMesh *m, const float lo[3], const float hi[3],
                       const uint8_t rgba[4], unsigned faces) {
  float p[4][3];
  unsigned count = 0;
  unsigned bit;

  for (bit = 1; bit <= SCENE3D_FACE_SOUTH; bit <<= 1) {
    if (faces & bit) count++;
  }
  if (!scene3dMeshReserve(m, count * 4, count * 6)) return false;

#define SET(i, x, y, z) (p[i][0] = (x), p[i][1] = (y), p[i][2] = (z))
  if (faces & SCENE3D_FACE_UP) {
    SET(0, lo[0], hi[1], lo[2]);
    SET(1, lo[0], hi[1], hi[2]);
    SET(2, hi[0], hi[1], hi[2]);
    SET(3, hi[0], hi[1], lo[2]);
    scene3dMeshAddQuad(m, p[0], p[1], p[2], p[3], NULL, rgba);
  }
  if (faces & SCENE3D_FACE_DOWN) {
    SET(0, lo[0], lo[1], lo[2]);
    SET(1, hi[0], lo[1], lo[2]);
    SET(2, hi[0], lo[1], hi[2]);
    SET(3, lo[0], lo[1], hi[2]);
    scene3dMeshAddQuad(m, p[0], p[1], p[2], p[3], NULL, rgba);
  }
  if (faces & SCENE3D_FACE_NORTH) {
    SET(0, hi[0], hi[1], lo[2]);
    SET(1, hi[0], lo[1], lo[2]);
    SET(2, lo[0], lo[1], lo[2]);
    SET(3, lo[0], hi[1], lo[2]);
    scene3dMeshAddQuad(m, p[0], p[1], p[2], p[3], NULL, rgba);
  }
  if (faces & SCENE3D_FACE_SOUTH) {
    SET(0, lo[0], hi[1], hi[2]);
    SET(1, lo[0], lo[1], hi[2]);
    SET(2, hi[0], lo[1], hi[2]);
    SET(3, hi[0], hi[1], hi[2]);
    scene3dMeshAddQuad(m, p[0], p[1], p[2], p[3], NULL, rgba);
  }
  if (faces & SCENE3D_FACE_EAST) {
    SET(0, hi[0], hi[1], hi[2]);
    SET(1, hi[0], lo[1], hi[2]);
    SET(2, hi[0], lo[1], lo[2]);
    SET(3, hi[0], hi[1], lo[2]);
    scene3dMeshAddQuad(m, p[0], p[1], p[2], p[3], NULL, rgba);
  }
  if (faces & SCENE3D_FACE_WEST) {
    SET(0, lo[0], hi[1], lo[2]);
    SET(1, lo[0], lo[1], lo[2]);
    SET(2, lo[0], lo[1], hi[2]);
    SET(3, lo[0], hi[1], hi[2]);
    scene3dMeshAddQuad(m, p[0], p[1], p[2], p[3], NULL, rgba);
  }
#undef SET
  return true;
}

/* Where outline point (u, v) at distance a along the axis sits in space. */
static void prismPoint(float out[3], int axis, float u, float v, float a) {
  switch (axis) {
    case SCENE3D_AXIS_X:
      out[0] = a;
      out[1] = u;
      out[2] = v;
      break;
    case SCENE3D_AXIS_Y:
      out[0] = v;
      out[1] = a;
      out[2] = u;
      break;
    default:
      out[0] = u;
      out[1] = v;
      out[2] = a;
      break;
  }
}

bool scene3dMeshAddPrism(Scene3dMesh *m, const float (*outline)[2], int n,
                         int axis, float a0, float a1, const uint8_t rgba[4],
                         unsigned caps) {
  uint32_t verts, indices;
  int capCount = ((caps & SCENE3D_CAP_START) ? 1 : 0) +
                 ((caps & SCENE3D_CAP_END) ? 1 : 0);
  int i;

  if (n < 3 || n > SCENE3D_MAX_RING) return false;
  verts = (uint32_t)(n * 4 + capCount * (n - 2) * 3);
  indices = (uint32_t)(n * 6 + capCount * (n - 2) * 3);
  if (!scene3dMeshReserve(m, verts, indices)) return false;

  for (i = 0; i < n; i++) {
    int j = (i + 1) % n;
    float p0[3], p1[3], p2[3], p3[3];
    prismPoint(p0, axis, outline[i][0], outline[i][1], a1);
    prismPoint(p1, axis, outline[i][0], outline[i][1], a0);
    prismPoint(p2, axis, outline[j][0], outline[j][1], a0);
    prismPoint(p3, axis, outline[j][0], outline[j][1], a1);
    scene3dMeshAddQuad(m, p0, p1, p2, p3, NULL, rgba);
  }
  for (i = 1; i + 1 < n; i++) {
    float c[3], a[3], b[3];
    if (caps & SCENE3D_CAP_END) {
      prismPoint(c, axis, outline[0][0], outline[0][1], a1);
      prismPoint(a, axis, outline[i][0], outline[i][1], a1);
      prismPoint(b, axis, outline[i + 1][0], outline[i + 1][1], a1);
      scene3dMeshAddTri(m, c, a, b, NULL, rgba);
    }
    if (caps & SCENE3D_CAP_START) {
      prismPoint(c, axis, outline[0][0], outline[0][1], a0);
      prismPoint(a, axis, outline[i + 1][0], outline[i + 1][1], a0);
      prismPoint(b, axis, outline[i][0], outline[i][1], a0);
      scene3dMeshAddTri(m, c, a, b, NULL, rgba);
    }
  }
  return true;
}

bool scene3dMeshAddFrustum(Scene3dMesh *m, float cx, float cz, float y0,
                           float y1, float r0, float r1, int sides,
                           float turn, const uint8_t rgba[4], unsigned caps) {
  float ringX[SCENE3D_MAX_RING + 1], ringZ[SCENE3D_MAX_RING + 1];
  float bottomC[3], topC[3];
  int i;

  if (sides < 3 || sides > SCENE3D_MAX_RING) return false;
  /* Room for the most this can add: a quad a side and a triangle a side at
     each end. */
  if (!scene3dMeshReserve(m, (uint32_t)(sides * 10), (uint32_t)(sides * 12))) {
    return false;
  }

  for (i = 0; i <= sides; i++) {
    float a = turn + (float)(i % sides) * (6.28318530718f / (float)sides);
    ringX[i] = cosf(a);
    ringZ[i] = sinf(a);
  }
  bottomC[0] = cx;
  bottomC[1] = y0;
  bottomC[2] = cz;
  topC[0] = cx;
  topC[1] = y1;
  topC[2] = cz;

  /* Corner i + 1 is clockwise of corner i seen from above, so a face seen
     from outside has i + 1 on its left. */
  for (i = 0; i < sides; i++) {
    float topL[3], botL[3], botR[3], topR[3];
    topL[0] = cx + ringX[i + 1] * r1;
    topL[1] = y1;
    topL[2] = cz + ringZ[i + 1] * r1;
    botL[0] = cx + ringX[i + 1] * r0;
    botL[1] = y0;
    botL[2] = cz + ringZ[i + 1] * r0;
    botR[0] = cx + ringX[i] * r0;
    botR[1] = y0;
    botR[2] = cz + ringZ[i] * r0;
    topR[0] = cx + ringX[i] * r1;
    topR[1] = y1;
    topR[2] = cz + ringZ[i] * r1;

    if (r1 <= 0.0f && r0 <= 0.0f) continue;
    if (r1 <= 0.0f) {
      scene3dMeshAddTri(m, topC, botL, botR, NULL, rgba);
    } else if (r0 <= 0.0f) {
      scene3dMeshAddTri(m, topL, bottomC, topR, NULL, rgba);
    } else {
      scene3dMeshAddQuad(m, topL, botL, botR, topR, NULL, rgba);
    }
    if ((caps & SCENE3D_CAP_END) && r1 > 0.0f) {
      scene3dMeshAddTri(m, topC, topL, topR, NULL, rgba);
    }
    if ((caps & SCENE3D_CAP_START) && r0 > 0.0f) {
      scene3dMeshAddTri(m, bottomC, botR, botL, NULL, rgba);
    }
  }
  return true;
}

bool scene3dMeshAppend(Scene3dMesh *dst, const Scene3dMesh *src,
                       const float *mat, const uint8_t *tint) {
  uint32_t base = dst->vertCount;
  uint32_t i;

  /* A mesh appended to itself would be read while it is moved to grow. */
  if (dst == src) return false;
  if (src->vertCount == 0) return true;
  if (!scene3dMeshReserve(dst, src->vertCount, src->indexCount)) return false;

  for (i = 0; i < src->vertCount; i++) {
    Scene3dVertex v = src->verts[i];
    if (mat != NULL) {
      const float x = v.pos[0], y = v.pos[1], z = v.pos[2];
      const float nx = v.normal[0], ny = v.normal[1], nz = v.normal[2];
      v.pos[0] = mat[0] * x + mat[4] * y + mat[8] * z + mat[12];
      v.pos[1] = mat[1] * x + mat[5] * y + mat[9] * z + mat[13];
      v.pos[2] = mat[2] * x + mat[6] * y + mat[10] * z + mat[14];
      v.normal[0] = mat[0] * nx + mat[4] * ny + mat[8] * nz;
      v.normal[1] = mat[1] * nx + mat[5] * ny + mat[9] * nz;
      v.normal[2] = mat[2] * nx + mat[6] * ny + mat[10] * nz;
      /* No normal is the unlit material, and stays none. */
      if (nx != 0.0f || ny != 0.0f || nz != 0.0f) vecNormalise(v.normal);
    }
    if (tint != NULL) {
      int c;
      for (c = 0; c < 4; c++) {
        v.rgba[c] = (uint8_t)(((unsigned)v.rgba[c] * tint[c] + 127u) / 255u);
      }
    }
    dst->verts[dst->vertCount++] = v;
  }
  for (i = 0; i < src->indexCount; i++) {
    dst->indices[dst->indexCount++] = base + src->indices[i];
  }
  return true;
}

bool scene3dMeshAppendAt(Scene3dMesh *dst, const Scene3dMesh *src, float x,
                         float y, float z, float heading, float scale,
                         const uint8_t *tint) {
  /* A turn of `heading` clockwise seen from above takes north (-Z) round
     towards east (+X). */
  const float c = cosf(heading), s = sinf(heading);
  float mat[16];

  mat[0] = c * scale;
  mat[1] = 0.0f;
  mat[2] = s * scale;
  mat[3] = 0.0f;
  mat[4] = 0.0f;
  mat[5] = scale;
  mat[6] = 0.0f;
  mat[7] = 0.0f;
  mat[8] = -s * scale;
  mat[9] = 0.0f;
  mat[10] = c * scale;
  mat[11] = 0.0f;
  mat[12] = x;
  mat[13] = y;
  mat[14] = z;
  mat[15] = 1.0f;
  return scene3dMeshAppend(dst, src, mat, tint);
}

void scene3dMeshBakeLight(Scene3dMesh *m, const float toLight[3],
                          float ambient) {
  float l[3];
  uint32_t i;

  l[0] = toLight[0];
  l[1] = toLight[1];
  l[2] = toLight[2];
  vecNormalise(l);
  for (i = 0; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    float d = v->normal[0] * l[0] + v->normal[1] * l[1] + v->normal[2] * l[2];
    float k;
    int c;
    if (d < 0.0f) d = 0.0f;
    k = ambient + (1.0f - ambient) * d;
    for (c = 0; c < 3; c++) {
      float value = (float)v->rgba[c] * k;
      v->rgba[c] = (uint8_t)(value > 255.0f ? 255.0f : value + 0.5f);
    }
  }
}

bool scene3dMeshBounds(const Scene3dMesh *m, float lo[3], float hi[3]) {
  uint32_t i;
  int c;

  if (m->vertCount == 0) return false;
  for (c = 0; c < 3; c++) {
    lo[c] = hi[c] = m->verts[0].pos[c];
  }
  for (i = 1; i < m->vertCount; i++) {
    for (c = 0; c < 3; c++) {
      float value = m->verts[i].pos[c];
      if (value < lo[c]) lo[c] = value;
      if (value > hi[c]) hi[c] = value;
    }
  }
  return true;
}

uint32_t scene3dMeshKeepPart(Scene3dMesh *m, uint32_t firstVert,
                             uint32_t firstIndex, float cut, bool above) {
  uint32_t *to;
  uint32_t i, kept = 0, verts = 0, at;

  if (firstVert > m->vertCount || firstIndex > m->indexCount) return 0;
  to = (uint32_t *)malloc(((size_t)(m->vertCount - firstVert) + 1u) *
                          sizeof(*to));
  if (to == NULL) return 0;
  for (i = firstVert; i < m->vertCount; i++) to[i - firstVert] = UINT32_MAX;
  /* The triangles kept are moved down over those dropped, and the vertices
     they use are marked. */
  at = firstIndex;
  for (i = firstIndex; i + 2 < m->indexCount; i += 3) {
    const uint32_t *t = &m->indices[i];
    float middle = (m->verts[t[0]].pos[1] + m->verts[t[1]].pos[1] +
                    m->verts[t[2]].pos[1]) / 3.0f;
    int c;
    if ((middle > cut) != above) continue;
    for (c = 0; c < 3; c++) {
      m->indices[at + (uint32_t)c] = t[c];
      if (t[c] >= firstVert) to[t[c] - firstVert] = 0;
    }
    at += 3;
    kept++;
  }
  m->indexCount = at;
  /* The vertices marked keep their order, closed up. */
  for (i = firstVert; i < m->vertCount; i++) {
    if (to[i - firstVert] == UINT32_MAX) continue;
    to[i - firstVert] = firstVert + verts;
    m->verts[firstVert + verts] = m->verts[i];
    verts++;
  }
  for (i = firstIndex; i < m->indexCount; i++) {
    if (m->indices[i] >= firstVert) {
      m->indices[i] = to[m->indices[i] - firstVert];
    }
  }
  m->vertCount = firstVert + verts;
  free(to);
  return kept;
}

bool scene3dMeshCentreFrom(Scene3dMesh *m, uint32_t firstVert,
                           float moved[3]) {
  float lo[3], hi[3], by[3];
  uint32_t i;
  int c;

  if (firstVert >= m->vertCount) return false;
  for (c = 0; c < 3; c++) lo[c] = hi[c] = m->verts[firstVert].pos[c];
  for (i = firstVert + 1; i < m->vertCount; i++) {
    for (c = 0; c < 3; c++) {
      float value = m->verts[i].pos[c];
      if (value < lo[c]) lo[c] = value;
      if (value > hi[c]) hi[c] = value;
    }
  }
  for (c = 0; c < 3; c++) by[c] = -(lo[c] + hi[c]) * 0.5f;
  for (i = firstVert; i < m->vertCount; i++) {
    for (c = 0; c < 3; c++) m->verts[i].pos[c] += by[c];
  }
  if (moved != NULL) memcpy(moved, by, sizeof(by));
  return true;
}

/* ---- open edges and the holes round them ---- */

/* A corner's place to SCENE3D_MESH_WELD. */
typedef struct MeshPoint {
  int32_t at[3];
} MeshPoint;

/* An edge one way round a triangle, its ends in order, and the same edge
 * either way round (lo, hi) for finding its other side. */
typedef struct MeshEdge {
  MeshPoint from, to, lo, hi;
} MeshEdge;

/* The furthest a MeshPoint is kept from 0, in welds, well within an int32_t
 * and a long; a place past it, or not a number, is held at it. */
#define MESH_POINT_MOST 1.0e9f

static MeshPoint meshPointOf(const float pos[3]) {
  MeshPoint p;
  int c;
  for (c = 0; c < 3; c++) {
    float q = pos[c] / SCENE3D_MESH_WELD;
    if (!(q >= -MESH_POINT_MOST && q <= MESH_POINT_MOST)) {
      q = q > 0.0f ? MESH_POINT_MOST : -MESH_POINT_MOST;
    }
    p.at[c] = (int32_t)lroundf(q);
  }
  return p;
}

static int meshPointCompare(const MeshPoint *a, const MeshPoint *b) {
  int c;
  for (c = 0; c < 3; c++) {
    if (a->at[c] != b->at[c]) return a->at[c] < b->at[c] ? -1 : 1;
  }
  return 0;
}

static int meshEdgeCompare(const void *x, const void *y) {
  const MeshEdge *a = (const MeshEdge *)x, *b = (const MeshEdge *)y;
  int by = meshPointCompare(&a->lo, &b->lo);
  return by != 0 ? by : meshPointCompare(&a->hi, &b->hi);
}

static int meshPointSort(const void *x, const void *y) {
  return meshPointCompare((const MeshPoint *)x, (const MeshPoint *)y);
}

/* The edges round the triangles from firstIndex on that only one triangle
 * has, each the way round its triangle goes, sorted. NULL with *count 0 for
 * none, and NULL with *count 1 where memory ran out. */
static MeshEdge *meshOpenEdges(const Scene3dMesh *m, uint32_t firstIndex,
                               uint32_t *count) {
  MeshEdge *all, *open;
  uint32_t n = 0, i, j, kept = 0;
  *count = 0;
  if (m == NULL || firstIndex >= m->indexCount) return NULL;
  all = (MeshEdge *)malloc((size_t)(m->indexCount - firstIndex) *
                           sizeof(*all));
  if (all == NULL) {
    *count = 1;
    return NULL;
  }
  for (i = firstIndex; i + 2 < m->indexCount; i += 3) {
    int c;
    for (c = 0; c < 3; c++) {
      MeshEdge *e = &all[n];
      e->from = meshPointOf(m->verts[m->indices[i + (uint32_t)c]].pos);
      e->to = meshPointOf(m->verts[m->indices[i + (uint32_t)(c + 1) % 3]].pos);
      if (meshPointCompare(&e->from, &e->to) == 0) continue;
      if (meshPointCompare(&e->from, &e->to) < 0) {
        e->lo = e->from;
        e->hi = e->to;
      } else {
        e->lo = e->to;
        e->hi = e->from;
      }
      n++;
    }
  }
  qsort(all, n, sizeof(*all), meshEdgeCompare);
  open = all;
  for (i = 0; i < n; i = j) {
    for (j = i + 1; j < n && meshEdgeCompare(&all[i], &all[j]) == 0; j++) {
    }
    if (j == i + 1) open[kept++] = all[i];
  }
  if (kept == 0) {
    free(all);
    return NULL;
  }
  *count = kept;
  return open;
}

uint32_t scene3dMeshOpenEdges(const Scene3dMesh *m, uint32_t firstIndex) {
  uint32_t count;
  MeshEdge *open = meshOpenEdges(m, firstIndex, &count);
  if (open == NULL) return 0;
  free(open);
  return count;
}

/* Which run of open edges each end is in: joined where they meet. */
static uint32_t meshRoot(uint32_t *parent, uint32_t i) {
  while (parent[i] != i) {
    parent[i] = parent[parent[i]];
    i = parent[i];
  }
  return i;
}

static uint32_t meshPointIndex(const MeshPoint *points, uint32_t n,
                               const MeshPoint *p) {
  const MeshPoint *found =
      (const MeshPoint *)bsearch(p, points, n, sizeof(*points), meshPointSort);
  return (uint32_t)(found - points);
}

bool scene3dMeshCloseHoles(Scene3dMesh *m, uint32_t firstIndex,
                           const Scene3dMesh *keep, uint32_t keepFirst,
                           const uint8_t rgba[4], uint32_t *added) {
  MeshEdge *open, *old = NULL;
  MeshPoint *points = NULL;
  uint32_t *parent = NULL;
  float (*middle)[4] = NULL;
  uint32_t count, oldCount = 0, n = 0, i, made = 0, points0;
  bool ok = false;

  if (added != NULL) *added = 0;
  open = meshOpenEdges(m, firstIndex, &count);
  if (open == NULL) return count == 0;
  if (keep != NULL) {
    old = meshOpenEdges(keep, keepFirst, &oldCount);
    if (old == NULL && oldCount != 0) goto done;
    /* Left open: what was open before. Both lists are sorted. */
    for (i = 0; i < count; i++) {
      MeshEdge *was = old == NULL ? NULL
                                  : (MeshEdge *)bsearch(&open[i], old, oldCount,
                                                        sizeof(*old),
                                                        meshEdgeCompare);
      if (was == NULL) open[n++] = open[i];
    }
    count = n;
    if (count == 0) {
      ok = true;
      goto done;
    }
  }
  /* The ends, each once, and the runs they make. */
  points = (MeshPoint *)malloc((size_t)count * 2u * sizeof(*points));
  parent = (uint32_t *)malloc((size_t)count * 2u * sizeof(*parent));
  middle = (float (*)[4])calloc((size_t)count * 2u, sizeof(*middle));
  if (points == NULL || parent == NULL || middle == NULL) goto done;
  for (i = 0; i < count; i++) {
    points[2 * i] = open[i].from;
    points[2 * i + 1] = open[i].to;
  }
  qsort(points, (size_t)count * 2u, sizeof(*points), meshPointSort);
  points0 = 0;
  for (i = 0; i < count * 2u; i++) {
    if (points0 == 0 ||
        meshPointCompare(&points[points0 - 1], &points[i]) != 0) {
      points[points0++] = points[i];
    }
  }
  for (i = 0; i < points0; i++) parent[i] = i;
  for (i = 0; i < count; i++) {
    uint32_t a = meshRoot(parent, meshPointIndex(points, points0, &open[i].from));
    uint32_t b = meshRoot(parent, meshPointIndex(points, points0, &open[i].to));
    if (a != b) parent[a] = b;
  }
  /* The middle of each run: the mean of its ends. */
  for (i = 0; i < points0; i++) {
    uint32_t r = meshRoot(parent, i);
    int c;
    for (c = 0; c < 3; c++) {
      middle[r][c] += (float)points[i].at[c] * SCENE3D_MESH_WELD;
    }
    middle[r][3] += 1.0f;
  }
  if (!scene3dMeshReserve(m, count * 3u, count * 3u)) goto done;
  for (i = 0; i < count; i++) {
    uint32_t r = meshRoot(parent, meshPointIndex(points, points0, &open[i].from));
    float mid[3], from[3], to[3], e1[3], e2[3], cross[3];
    int c;
    for (c = 0; c < 3; c++) {
      mid[c] = middle[r][c] / middle[r][3];
      from[c] = (float)open[i].from.at[c] * SCENE3D_MESH_WELD;
      to[c] = (float)open[i].to.at[c] * SCENE3D_MESH_WELD;
      e1[c] = to[c] - mid[c];
      e2[c] = from[c] - mid[c];
    }
    cross[0] = e1[1] * e2[2] - e1[2] * e2[1];
    cross[1] = e1[2] * e2[0] - e1[0] * e2[2];
    cross[2] = e1[0] * e2[1] - e1[1] * e2[0];
    if (cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2] <
        1e-14f) {
      continue; /* the middle is on this edge's line: nothing to fill */
    }
    /* The other way round from the face it closes against. */
    if (!scene3dMeshAddTri(m, mid, to, from, NULL, rgba)) goto done;
    made++;
  }
  if (added != NULL) *added = made;
  ok = true;
done:
  free(open);
  free(old);
  free(points);
  free(parent);
  free(middle);
  return ok;
}

float scene3dMeshSignedVolume(const Scene3dMesh *m) {
  double total = 0.0;
  uint32_t i;

  for (i = 0; i + 2 < m->indexCount; i += 3) {
    const float *a = m->verts[m->indices[i]].pos;
    const float *b = m->verts[m->indices[i + 1]].pos;
    const float *c = m->verts[m->indices[i + 2]].pos;
    float bc[3];
    vecCross(bc, b, c);
    total += (double)(a[0] * bc[0] + a[1] * bc[1] + a[2] * bc[2]);
  }
  return (float)(total / 6.0);
}

bool scene3dVertexHasImageAlpha(const Scene3dVertex *v) {
  float material;
  if (v->uv[0] < 0.0f || v->uv[1] < 0.0f) return false;
  if (!SCENE3D_VERTEX_NAMED(v)) return true;
  material = SCENE3D_VERTEX_MATERIAL(v->tag[0]);
  return material < SCENE3D_MATERIAL_TRACK ||
         material == SCENE3D_MATERIAL_FACING ||
         material == SCENE3D_MATERIAL_PAVING;
}

float scene3dVertexImageAlpha(const Scene3dVertex *v) {
  float said;
  if (!scene3dVertexHasImageAlpha(v)) return 0.0f;
  said = v->tag[1];
  if (said >= SCENE3D_FACING_GLOW - 0.5f) said -= SCENE3D_FACING_GLOW;
  return said > 0.0f ? said : 0.0f;
}

bool scene3dVertexSeeThrough(const Scene3dVertex *v) {
  float said;
  if (v->rgba[3] < 255) return true;
  said = scene3dVertexImageAlpha(v);
  return said > 0.5f && said < SCENE3D_IMAGE_ALPHA_CUT - 0.5f;
}

/* A pivot's x or z as its step, 0 to SCENE3D_TURRET_STEPS - 1, from half a
 * square one way to just under half the other. */
static int turretStep(float at) {
  const float half = SCENE3D_TURRET_STEPS * 0.5f;
  float q = at * SCENE3D_TURRET_STEPS;
  if (!(q > -half)) return 0;
  if (q >= half - 1.0f) return (int)SCENE3D_TURRET_STEPS - 1;
  return (int)floorf(q + 0.5f) + (int)half;
}

void scene3dVertexMarkTurret(Scene3dVertex *v, float pivotX, float pivotZ) {
  const int steps = (int)SCENE3D_TURRET_STEPS;
  float material;
  int mark;
  scene3dVertexUnmarked(v, v);
  if (SCENE3D_VERTEX_NAMED(v)) {
    material = SCENE3D_VERTEX_MATERIAL(floorf(v->tag[0] + 0.5f));
    mark = 0;
  } else {
    /* The material is in the normal's length, which stays as it is; the
       mark says so, and the tag names it too. */
    float len = sqrtf(v->normal[0] * v->normal[0] +
                      v->normal[1] * v->normal[1] +
                      v->normal[2] * v->normal[2]);
    material = floorf(len + 0.5f);
    mark = steps * steps;
  }
  mark += turretStep(pivotX) * steps + turretStep(pivotZ);
  v->tag[0] = material + SCENE3D_LEAF_ANCHOR_STEP *
                             (SCENE3D_TURRET_MARK + (float)mark);
}

/* The number a marked vertex carries after SCENE3D_TURRET_MARK, or -1 for a
 * vertex with no mark. */
static int turretMarkOf(const Scene3dVertex *v) {
  float named, anchor;
  if (!SCENE3D_VERTEX_NAMED(v)) return -1;
  named = floorf(v->tag[0] + 0.5f);
  anchor = floorf(named / SCENE3D_LEAF_ANCHOR_STEP);
  if (anchor < SCENE3D_TURRET_MARK) return -1;
  return (int)(anchor - SCENE3D_TURRET_MARK);
}

bool scene3dVertexTurretOf(const Scene3dVertex *v, float *pivotX,
                           float *pivotZ) {
  const int steps = (int)SCENE3D_TURRET_STEPS;
  int mark = turretMarkOf(v);
  if (mark < 0) return false;
  mark %= steps * steps;
  if (pivotX != NULL) {
    *pivotX = (float)(mark / steps) / SCENE3D_TURRET_STEPS - 0.5f;
  }
  if (pivotZ != NULL) {
    *pivotZ = (float)(mark % steps) / SCENE3D_TURRET_STEPS - 0.5f;
  }
  return true;
}

void scene3dVertexUnmarked(const Scene3dVertex *v, Scene3dVertex *out) {
  int mark = turretMarkOf(v);
  if (out != v) *out = *v;
  if (mark < 0) return;
  out->tag[0] = mark >= (int)(SCENE3D_TURRET_STEPS * SCENE3D_TURRET_STEPS)
                    ? SCENE3D_TAG_NONE
                    : SCENE3D_VERTEX_MATERIAL(floorf(v->tag[0] + 0.5f));
}

bool scene3dMeshWriteObj(const Scene3dMesh *m, const char *path) {
  FILE *f = fopen(path, "w");
  uint32_t i;

  if (f == NULL) return false;
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    fprintf(f, "v %.5f %.5f %.5f %.4f %.4f %.4f\n", (double)v->pos[0],
            (double)v->pos[1], (double)v->pos[2], (double)v->rgba[0] / 255.0,
            (double)v->rgba[1] / 255.0, (double)v->rgba[2] / 255.0);
  }
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    fprintf(f, "vn %.4f %.4f %.4f\n", (double)v->normal[0],
            (double)v->normal[1], (double)v->normal[2]);
  }
  for (i = 0; i + 2 < m->indexCount; i += 3) {
    unsigned a = m->indices[i] + 1, b = m->indices[i + 1] + 1,
             c = m->indices[i + 2] + 1;
    fprintf(f, "f %u//%u %u//%u %u//%u\n", a, a, b, b, c, c);
  }
  return fclose(f) == 0;
}
