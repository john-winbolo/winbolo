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

bool scene3dMeshReserve(Scene3dMesh *m, uint32_t extraVerts,
                        uint32_t extraIndices) {
  uint32_t needVerts = m->vertCount + extraVerts;
  uint32_t needIndices = m->indexCount + extraIndices;

  if (needVerts > m->vertCap) {
    uint32_t cap = m->vertCap < 64 ? 64 : m->vertCap;
    Scene3dVertex *grown;
    while (cap < needVerts) cap *= 2;
    grown = (Scene3dVertex *)realloc(m->verts, (size_t)cap * sizeof(*grown));
    if (grown == NULL) return false;
    m->verts = grown;
    m->vertCap = cap;
  }
  if (needIndices > m->indexCap) {
    uint32_t cap = m->indexCap < 96 ? 96 : m->indexCap;
    uint32_t *grown;
    while (cap < needIndices) cap *= 2;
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
