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

/* classic_smooth.c: writes the "Classic (smooth)" 3D skin for WinBolo's 3D
 * view: the classic 16x16 sprites (data/tile.bmp) read as tidy low-poly
 * solids, in the classic sheet's own palette.
 *
 *   classic_smooth <skin folder>
 *
 * writes <skin folder>/skin.ini ([Scene3d] only) and <skin folder>/3d/:
 * every model a skin can replace except tank_boat.glb (the game puts
 * tank.glb on boat.glb), the ground images and the [Scene3d] colours.
 * Every model is read back after it is written and held to the game's size
 * rule, and the trees to their triangle and cover limits.
 *
 * One finish for everything: flat-shaded faces, untextured vertex colours,
 * round things eight-sided, top edges chamfered by BEV. The mesh, image and
 * checking helpers are those of ../alien/alien_skin.c.
 *
 * Space: one unit is one map square, y up, the model faces north (-z) and
 * east is +x. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "scene3d_gltf.h"
#include "scene3d_mesh.h"
#include "scene3d_models.h"
#include "scene3d_skin.h"
#include "stb_image_write.h"

/* Also builds on Windows with MSVC: the Windows
 * headers define far and near as empty macros, and the one-argument _mkdir
 * stands in for POSIX mkdir. */
#ifdef _WIN32
#undef far
#undef near
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#define PI 3.14159265358979f
#define DEG (PI / 180.0f)

static const char *gDir;   /* <skin>/3d */
static int gFailures;

/* ------------------------------------------------------------------ */
/* Images                                                              */
/* ------------------------------------------------------------------ */

typedef struct Img {
  int w, h;
  uint8_t *p;
} Img;

static Img imgNew(int w, int h) {
  Img im;
  im.w = w;
  im.h = h;
  im.p = calloc((size_t)w * h * 4, 1);
  return im;
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float mixf(float a, float b, float t) { return a + (b - a) * t; }
static float smooth01(float e0, float e1, float x) {
  float t = clampf((x - e0) / (e1 - e0), 0, 1);
  return t * t * (3 - 2 * t);
}

static void iset(Img *im, int x, int y, float r, float g, float b, float a) {
  x = ((x % im->w) + im->w) % im->w;
  y = ((y % im->h) + im->h) % im->h;
  uint8_t *q = &im->p[(y * im->w + x) * 4];
  q[0] = (uint8_t)(clampf(r, 0, 255) + 0.5f);
  q[1] = (uint8_t)(clampf(g, 0, 255) + 0.5f);
  q[2] = (uint8_t)(clampf(b, 0, 255) + 0.5f);
  q[3] = (uint8_t)(clampf(a, 0, 255) + 0.5f);
}

static void irect(Img *im, int x0, int y0, int x1, int y1, float r, float g, float b) {
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) iset(im, x, y, r, g, b, 255);
}

static uint32_t hashu(int x, int y, int s) {
  uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)s * 2246822519u;
  n = (n ^ (n >> 13)) * 1274126177u;
  return n ^ (n >> 16);
}
static float hashf(int x, int y, int s) { return (float)(hashu(x, y, s) & 0xFFFF) / 65535.0f; }

/* Value noise that repeats every `period` cells. */
static float pnoise(float x, float y, int period, int seed) {
  int ix = (int)floorf(x), iy = (int)floorf(y);
  float fx = x - ix, fy = y - iy;
  fx = fx * fx * (3 - 2 * fx);
  fy = fy * fy * (3 - 2 * fy);
  int x0 = ((ix % period) + period) % period, y0 = ((iy % period) + period) % period;
  int x1 = (x0 + 1) % period, y1 = (y0 + 1) % period;
  float a = hashf(x0, y0, seed), b = hashf(x1, y0, seed);
  float c = hashf(x0, y1, seed), d = hashf(x1, y1, seed);
  return mixf(mixf(a, b, fx), mixf(c, d, fx), fy);
}

/* Tiling fractal noise over an n-pixel image, 0..1. */
static float fbm(int px, int py, int n, int cells, int octaves, int seed) {
  float sum = 0, amp = 0.5f, norm = 0;
  for (int o = 0; o < octaves; o++) {
    int c = cells << o;
    sum += amp * pnoise((float)px / n * c, (float)py / n * c, c, seed + o * 17);
    norm += amp;
    amp *= 0.5f;
  }
  return sum / norm;
}

/* Tiling Voronoi: distances to the nearest and second-nearest of `count`
 * points, and the nearest one's index. */
typedef struct Vor { float f1, f2; int cell; } Vor;
static Vor voronoi(int px, int py, int n, int count, int seed) {
  Vor r = {1e9f, 1e9f, 0};
  for (int i = 0; i < count; i++) {
    float qx = hashf(i, 1, seed) * n, qy = hashf(i, 2, seed) * n;
    float dx = fabsf(px - qx), dy = fabsf(py - qy);
    if (dx > n / 2) dx = n - dx;
    if (dy > n / 2) dy = n - dy;
    float d = sqrtf(dx * dx + dy * dy);
    if (d < r.f1) { r.f2 = r.f1; r.f1 = d; r.cell = i; }
    else if (d < r.f2) r.f2 = d;
  }
  return r;
}

/* ------------------------------------------------------------------ */
/* Building meshes                                                     */
/* ------------------------------------------------------------------ */

static Scene3dMesh *M;        /* the mesh being built */
static uint8_t C[4];          /* colour of the vertices added */
static float MAT = SCENE3D_MATERIAL_PLAIN;
static float CARRY = 0.0f;
static int TEX;               /* the model is textured */
static float WU = 0.5f, WV = 0.5f; /* a white texel, for untextured parts */
#define NOUV (-9.0f)

static void col(int r, int g, int b) { C[0] = (uint8_t)r; C[1] = (uint8_t)g; C[2] = (uint8_t)b; C[3] = 255; }
static void colA(const uint8_t c[4]) { memcpy(C, c, 4); }
/* A shade of the team colour, as the game names them. kind 0 same, 1 light,
 * 2 dark; hundredths. */
static void teamCol(const uint8_t team[4], int kind, int hundredths) {
  Scene3dGltfShade s;
  s.kind = kind;
  s.thousandths = hundredths * 10;
  s.amount = (float)(hundredths * 10) / 1000.0f;
  C[3] = 255;
  scene3dGltfShadeApply(&s, team, C);
}

static uint32_t vtx(float x, float y, float z, float nx, float ny, float nz, float u, float v) {
  scene3dMeshReserve(M, 1, 0);
  Scene3dVertex *p = &M->verts[M->vertCount];
  float l = sqrtf(nx * nx + ny * ny + nz * nz);
  p->pos[0] = x; p->pos[1] = y; p->pos[2] = z;
  if (l > 1e-9f) { nx /= l; ny /= l; nz /= l; }
  p->normal[0] = nx; p->normal[1] = ny; p->normal[2] = nz;
  if (u == NOUV) {
    u = TEX ? WU : SCENE3D_UV_NONE;
    v = TEX ? WV : SCENE3D_UV_NONE;
  }
  if (!TEX) { u = SCENE3D_UV_NONE; v = SCENE3D_UV_NONE; }
  p->uv[0] = u; p->uv[1] = v;
  p->tag[0] = MAT;
  p->tag[1] = CARRY;
  memcpy(p->rgba, C, 4);
  return M->vertCount++;
}

static void idx3(uint32_t a, uint32_t b, uint32_t c) {
  scene3dMeshReserve(M, 0, 3);
  M->indices[M->indexCount++] = a;
  M->indices[M->indexCount++] = b;
  M->indices[M->indexCount++] = c;
}

/* A triangle wound to face the way its vertices' normals point; one of no
 * area is left out. */
static void triOut(uint32_t a, uint32_t b, uint32_t c) {
  const Scene3dVertex *A = &M->verts[a], *B = &M->verts[b], *Cc = &M->verts[c];
  float e1[3], e2[3], n[3], s[3];
  for (int k = 0; k < 3; k++) {
    e1[k] = B->pos[k] - A->pos[k];
    e2[k] = Cc->pos[k] - A->pos[k];
    s[k] = A->normal[k] + B->normal[k] + Cc->normal[k];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  float area = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (area < 1e-9f) return;
  if (n[0] * s[0] + n[1] * s[1] + n[2] * s[2] < 0) idx3(a, c, b);
  else idx3(a, b, c);
}

/* A grid of (ns+1) x (nt+1) vertices from f(s, t) for s, t in 0..1. */
typedef void (*SurfFn)(void *ctx, float s, float t, float p[3], float n[3], float uv[2]);
static void grid(int ns, int nt, SurfFn f, void *ctx) {
  uint32_t base = M->vertCount;
  for (int j = 0; j <= nt; j++) {
    for (int i = 0; i <= ns; i++) {
      float p[3], n[3], uv[2] = {NOUV, NOUV};
      f(ctx, (float)i / ns, (float)j / nt, p, n, uv);
      vtx(p[0], p[1], p[2], n[0], n[1], n[2], uv[0], uv[1]);
    }
  }
  for (int j = 0; j < nt; j++) {
    for (int i = 0; i < ns; i++) {
      uint32_t a = base + j * (ns + 1) + i, b = a + 1, c = a + ns + 1, d = c + 1;
      triOut(a, b, d);
      triOut(a, d, c);
    }
  }
}

/* An ellipsoid patch: polar angle t0..t1 from the top, turn a0..a1 from
 * north (-z) towards east. Normals smooth. inside turns it inside out. */
typedef void (*EllUv)(float t, float a, float uv[2]);
typedef struct Ell {
  float c[3], r[3];
  float t0, t1, a0, a1;
  float inflate;
  int inside;
  EllUv uv;
} Ell;

static void ellAt(const Ell *e, float t, float a, float p[3], float n[3]) {
  float st = sinf(t), ct = cosf(t), sa = sinf(a), ca = cosf(a);
  float k = e->inflate > 0 ? e->inflate : 1.0f;
  p[0] = e->c[0] + e->r[0] * k * st * sa;
  p[1] = e->c[1] + e->r[1] * k * ct;
  p[2] = e->c[2] - e->r[2] * k * st * ca;
  n[0] = st * sa / e->r[0];
  n[1] = ct / e->r[1];
  n[2] = -st * ca / e->r[2];
  if (e->inside) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
}
static void ellSurf(void *ctx, float s, float t, float p[3], float n[3], float uv[2]) {
  Ell *e = ctx;
  float th = mixf(e->t0, e->t1, t), a = mixf(e->a0, e->a1, s);
  ellAt(e, th, a, p, n);
  if (e->uv) e->uv(th, a, uv);
}
static void ell(Ell e, int na, int nt) { grid(na, nt, ellSurf, &e); }

static void sphere(float x, float y, float z, float rx, float ry, float rz, int na, int nt) {
  Ell e = {{x, y, z}, {rx, ry, rz}, 0, PI, -PI, PI, 1, 0, NULL};
  ell(e, na, nt);
}

/* A smooth tube from p0 to p1, radius r0 to r1, with flat caps. uvRect, when
 * not NULL, lays the image's rect u0 v0 u1 v1 with u along the tube and v
 * round it. */
static const float *gTubeUv;
static void tube(const float p0[3], const float p1[3], float r0, float r1, int sides, int cap0, int cap1) {
  float ax[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
  float len = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
  for (int k = 0; k < 3; k++) ax[k] /= len;
  float up[3] = {0, 1, 0};
  if (fabsf(ax[1]) > 0.9f) { up[0] = 1; up[1] = 0; }
  float b1[3] = {ax[1] * up[2] - ax[2] * up[1], ax[2] * up[0] - ax[0] * up[2], ax[0] * up[1] - ax[1] * up[0]};
  float l1 = sqrtf(b1[0] * b1[0] + b1[1] * b1[1] + b1[2] * b1[2]);
  for (int k = 0; k < 3; k++) b1[k] /= l1;
  float b2[3] = {ax[1] * b1[2] - ax[2] * b1[1], ax[2] * b1[0] - ax[0] * b1[2], ax[0] * b1[1] - ax[1] * b1[0]};
  float slope = (r0 - r1) / len;
  uint32_t base = M->vertCount;
  for (int j = 0; j <= 1; j++) {
    for (int i = 0; i <= sides; i++) {
      float a = 2 * PI * i / sides, ca = cosf(a), sa = sinf(a);
      float r = j ? r1 : r0;
      const float *c = j ? p1 : p0;
      float d[3], p[3], n[3];
      for (int k = 0; k < 3; k++) {
        d[k] = b1[k] * ca + b2[k] * sa;
        p[k] = c[k] + d[k] * r;
        n[k] = d[k] + ax[k] * slope;
      }
      float u = NOUV, v = NOUV;
      if (gTubeUv) { u = mixf(gTubeUv[0], gTubeUv[2], (float)j); v = mixf(gTubeUv[1], gTubeUv[3], (float)i / sides); }
      vtx(p[0], p[1], p[2], n[0], n[1], n[2], u, v);
    }
  }
  for (int i = 0; i < sides; i++) {
    uint32_t a = base + i, b = a + 1, c = base + sides + 1 + i, d = c + 1;
    triOut(a, b, d);
    triOut(a, d, c);
  }
  for (int e = 0; e < 2; e++) {
    if (!(e ? cap1 : cap0)) continue;
    const float *c = e ? p1 : p0;
    float r = e ? r1 : r0, s = e ? 1.0f : -1.0f;
    if (r <= 0) continue;
    uint32_t mid = vtx(c[0], c[1], c[2], ax[0] * s, ax[1] * s, ax[2] * s, NOUV, NOUV);
    uint32_t ring = M->vertCount;
    for (int i = 0; i <= sides; i++) {
      float a = 2 * PI * i / sides, ca = cosf(a), sa = sinf(a), p[3];
      for (int k = 0; k < 3; k++) p[k] = c[k] + (b1[k] * ca + b2[k] * sa) * r;
      vtx(p[0], p[1], p[2], ax[0] * s, ax[1] * s, ax[2] * s, NOUV, NOUV);
    }
    for (int i = 0; i < sides; i++) triOut(mid, ring + i, ring + i + 1);
  }
}

static void tubeY(float x, float z, float y0, float y1, float r0, float r1, int sides, int caps) {
  float a[3] = {x, y0, z}, b[3] = {x, y1, z};
  tube(a, b, r0, r1, sides, caps & 1, caps & 2);
}

/* A flat quad, p0..p3 in order round it, facing n. */
static void quadN(const float p0[3], const float p1[3], const float p2[3], const float p3[3], const float n[3],
                  const float (*uv)[2]) {
  uint32_t a = vtx(p0[0], p0[1], p0[2], n[0], n[1], n[2], uv ? uv[0][0] : NOUV, uv ? uv[0][1] : NOUV);
  uint32_t b = vtx(p1[0], p1[1], p1[2], n[0], n[1], n[2], uv ? uv[1][0] : NOUV, uv ? uv[1][1] : NOUV);
  uint32_t c = vtx(p2[0], p2[1], p2[2], n[0], n[1], n[2], uv ? uv[2][0] : NOUV, uv ? uv[2][1] : NOUV);
  uint32_t d = vtx(p3[0], p3[1], p3[2], n[0], n[1], n[2], uv ? uv[3][0] : NOUV, uv ? uv[3][1] : NOUV);
  triOut(a, b, c);
  triOut(a, c, d);
}

static void faceNormal(const float a[3], const float b[3], const float c[3], float n[3]) {
  float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
}

/* A flat triangle facing away from `inside`. */
static void triAway(const float a[3], const float b[3], const float c[3], const float inside[3]) {
  float n[3];
  faceNormal(a, b, c, n);
  float to[3] = {a[0] - inside[0], a[1] - inside[1], a[2] - inside[2]};
  if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
  uint32_t i = vtx(a[0], a[1], a[2], n[0], n[1], n[2], NOUV, NOUV);
  uint32_t j = vtx(b[0], b[1], b[2], n[0], n[1], n[2], NOUV, NOUV);
  uint32_t k = vtx(c[0], c[1], c[2], n[0], n[1], n[2], NOUV, NOUV);
  triOut(i, j, k);
}

static void box(float x0, float y0, float z0, float x1, float y1, float z1) {
  float p[8][3];
  for (int i = 0; i < 8; i++) {
    p[i][0] = (i & 1) ? x1 : x0;
    p[i][1] = (i & 2) ? y1 : y0;
    p[i][2] = (i & 4) ? z1 : z0;
  }
  static const int f[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
  static const float n[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
  for (int i = 0; i < 6; i++) quadN(p[f[i][0]], p[f[i][1]], p[f[i][2]], p[f[i][3]], n[i], NULL);
}

/* A flat-sided prism standing on y0..y1 over a convex outline in x, z, with
 * a top. Faceted (flat normals per side). */
static void prismY(const float (*xz)[2], int n, float y0, float y1, float topScale, int top) {
  float cx = 0, cz = 0;
  for (int i = 0; i < n; i++) { cx += xz[i][0] / n; cz += xz[i][1] / n; }
  float in[3] = {cx, (y0 + y1) / 2, cz};
  for (int i = 0; i < n; i++) {
    int j = (i + 1) % n;
    float a[3] = {xz[i][0], y0, xz[i][1]}, b[3] = {xz[j][0], y0, xz[j][1]};
    float c[3] = {cx + (xz[j][0] - cx) * topScale, y1, cz + (xz[j][1] - cz) * topScale};
    float d[3] = {cx + (xz[i][0] - cx) * topScale, y1, cz + (xz[i][1] - cz) * topScale};
    triAway(a, b, c, in);
    triAway(a, c, d, in);
  }
  if (top) {
    float up[3] = {cx, y1 + 1, cz};
    (void)up;
    for (int i = 0; i < n; i++) {
      int j = (i + 1) % n;
      float a[3] = {cx, y1, cz};
      float b[3] = {cx + (xz[i][0] - cx) * topScale, y1, cz + (xz[i][1] - cz) * topScale};
      float c[3] = {cx + (xz[j][0] - cx) * topScale, y1, cz + (xz[j][1] - cz) * topScale};
      float below[3] = {cx, y1 - 1, cz};
      triAway(a, b, c, below);
    }
  }
}

/* Rotation matrix about a unit axis. */
static void rotAxis(float R[9], float ax, float ay, float az, float ang) {
  float l = sqrtf(ax * ax + ay * ay + az * az);
  ax /= l; ay /= l; az /= l;
  float c = cosf(ang), s = sinf(ang), t = 1 - c;
  R[0] = t * ax * ax + c;      R[1] = t * ax * ay - s * az; R[2] = t * ax * az + s * ay;
  R[3] = t * ax * ay + s * az; R[4] = t * ay * ay + c;      R[5] = t * ay * az - s * ax;
  R[6] = t * ax * az - s * ay; R[7] = t * ay * az + s * ax; R[8] = t * az * az + c;
}

/* Turns the vertices from `first` on by R about `pivot`, then moves them. */
static void xform(uint32_t first, const float R[9], const float pivot[3], float dx, float dy, float dz) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    float *p = M->verts[i].pos, *n = M->verts[i].normal;
    float q[3] = {p[0] - pivot[0], p[1] - pivot[1], p[2] - pivot[2]};
    float m[3] = {n[0], n[1], n[2]};
    for (int k = 0; k < 3; k++) {
      p[k] = R[k * 3] * q[0] + R[k * 3 + 1] * q[1] + R[k * 3 + 2] * q[2] + pivot[k];
      n[k] = R[k * 3] * m[0] + R[k * 3 + 1] * m[1] + R[k * 3 + 2] * m[2];
    }
    p[0] += dx; p[1] += dy; p[2] += dz;
  }
}

static void setMat(uint32_t first, float mat, float carry) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    M->verts[i].tag[0] = mat;
    M->verts[i].tag[1] = carry;
  }
}

/* ------------------------------------------------------------------ */
/* Writing and checking                                                */
/* ------------------------------------------------------------------ */

typedef bool (*Builder)(Scene3dMesh *out, const uint8_t team[4], void *ctx);
typedef struct Job {
  Builder build;
  void *ctx;
  int textured;
  float wu, wv;
} Job;

static bool jobBuild(Scene3dMesh *out, const uint8_t colour[4], void *ctx) {
  Job *j = ctx;
  scene3dMeshClear(out);
  M = out;
  TEX = j->textured;
  WU = j->wu;
  WV = j->wv;
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
  col(255, 255, 255);
  return j->build(out, colour, j->ctx);
}

static uint8_t gFile[4 << 20];

/* Reads a written file back as the game does and holds it to the rules. */
static void check(const char *name, int what, int param, int tree) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.glb", gDir, name);
  FILE *f = fopen(path, "rb");
  size_t n = f ? fread(gFile, 1, sizeof gFile, f) : 0;
  if (f) fclose(f);
  Scene3dMesh m;
  Scene3dGltfImage im;
  const char *why = NULL;
  scene3dMeshInit(&m);
  memset(&im, 0, sizeof im);
  bool ok = scene3dGltfReadImage(&m, &im, true, gFile, n, NULL, &why);
  if (ok) ok = scene3dGltfSizeCheck(&m, what, param, &why);
  float lo[3] = {0}, hi[3] = {0};
  scene3dMeshBounds(&m, lo, hi);
  printf("%-16s %6zu bytes %5u tris  x %6.3f..%6.3f y %6.3f..%6.3f z %6.3f..%6.3f%s%s", name, n,
         m.indexCount / 3, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], im.width ? " textured" : "",
         ok ? "" : "  REFUSED: ");
  if (!ok) { printf("%s", why ? why : "?"); gFailures++; }
  {
    float pivot[2];
    if (ok && scene3dMeshTurret(&m, pivot)) printf("  turret at %.3f %.3f", pivot[0], pivot[1]);
  }
  if (ok && tree) {
    Scene3dMesh b;
    scene3dMeshInit(&b);
    scene3dGltfModelBuild(&b, what, param, NULL);
    float c = scene3dSkinTreeCover(&m), cb = scene3dSkinTreeCover(&b);
    unsigned cap = what == SCENE3D_MODEL_TREE ? SCENE3D_SKIN_TREE_TRIS_MAX : SCENE3D_SKIN_TREE_CROWN_TRIS_MAX;
    printf("  cover %.0f%% of built-in", 100 * c / cb);
    if (c < cb * SCENE3D_SKIN_TREE_COVER_LEAST) { printf(" TOO LITTLE COVER"); gFailures++; }
    if (m.indexCount / 3 > cap) { printf(" TOO MANY TRIANGLES (cap %u)", cap); gFailures++; }
    scene3dMeshFree(&b);
  }
  if (what == SCENE3D_MODEL_TANK && ok) {
    float adv[2][2];
    int found = scene3dGltfTrackAdvance(&m, adv);
    printf("  track advance: sides %d, left %.3f %.3f right %.3f %.3f", found, adv[0][0], adv[0][1], adv[1][0],
           adv[1][1]);
  }
  printf("\n");
  scene3dGltfImageFree(&im);
  scene3dMeshFree(&m);
}

static void writeModel(const char *name, int what, int param, Builder build, void *ctx, const Img *image,
                       float wu, float wv) {
  Job j = {build, ctx, image != NULL, wu, wv};
  Scene3dGltfTeam team;
  Scene3dMesh m;
  Scene3dGltfImage gi;
  char path[1024];
  scene3dMeshInit(&m);
  if (!scene3dGltfFindTeam(&team, &m, jobBuild, &j, NULL)) {
    printf("%s: the team colour could not be found\n", name);
    gFailures++;
    return;
  }
  snprintf(path, sizeof path, "%s/%s.glb", gDir, name);
  if (image) { gi.rgba = image->p; gi.width = image->w; gi.height = image->h; }
  if (!scene3dGltfWriteImageFile(path, &m, team.shadeCount ? &team : NULL, name, image ? &gi : NULL)) {
    printf("%s: write failed\n", name);
    gFailures++;
  } else {
    check(name, what, param, what == SCENE3D_MODEL_TREE || what == SCENE3D_GLTF_TREE_FAR);
  }
  scene3dGltfTeamFree(&team);
  scene3dMeshFree(&m);
}

/* ------------------------------------------------------------------ */
/* The classic palette                                                 */
/* ------------------------------------------------------------------ */

/* Every colour below is a pixel colour of data/tile.bmp. The sheet's pure
 * black is drawn on models as its darkest grey (0x303030, the tank sprite's
 * shadow), so a black part still shows its faces under the light. */
#define P_BLACK   0x303030
#define P_GREY    0x6f6f6f /* tank hull */
#define P_LGREY   0xa5a5a5 /* pillbox studs, road dashes */
/* The sheet's white, held back to a pale grey on models: pure white on a lit
 * surface burns out in the 3D view and reads far brighter than everything
 * round it. The shell alone keeps the full white, since it glows. */
#define P_WHITE   0xb9b9b1 /* tank tracks and gun, boat rails */
#define P_GLOW    0xffffff /* the shell */
#define P_DKGREEN 0x007321 /* grass blades, forest */
#define P_GREEN   0x18b510 /* forest highlights, the builder */
#define P_TEAL    0x008c9c /* water */
#define P_BLUE    0x0000d0 /* deep sea's dots */
#define P_BROWN   0x805f40 /* road verges, roofs' shaded faces */
#define P_TAN     0xc0a06f /* roofs' lit faces */
#define P_DKBROWN 0x402020 /* buildings' dark faces */
#define P_EARTH   0x522900 /* crater dots */
#define P_PILLTAN 0xce9c63 /* a broken pillbox's core */
#define P_RED     0xdf0000 /* explosions */
#define P_RED2    0xff3131
#define P_DKRED   0xbf0000
#define P_YELLOW  0xfff000 /* bases, mines */
#define P_SHELLGREY 0x636363

static void pc(uint32_t h) { col((h >> 16) & 255, (h >> 8) & 255, h & 255); }
static void pcA(uint32_t h, int a) {
  pc(h);
  C[3] = (uint8_t)a;
}

/* ------------------------------------------------------------------ */
/* Solids: one finish for every model                                  */
/* ------------------------------------------------------------------ */

#define BEV 0.018f /* the chamfer on every top edge */
#define LMAX 16
typedef float Ring[LMAX][3];

static void quadOut(const float a[3], const float b[3], const float c[3], const float d[3], const float in[3]) {
  float n[3];
  faceNormal(a, b, c, n);
  if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f) faceNormal(a, c, d, n);
  if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f) return;
  float m[3] = {(a[0] + b[0] + c[0] + d[0]) / 4 - in[0], (a[1] + b[1] + c[1] + d[1]) / 4 - in[1],
                (a[2] + b[2] + c[2] + d[2]) / 4 - in[2]};
  if (n[0] * m[0] + n[1] * m[1] + n[2] * m[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
  quadN(a, b, c, d, n, NULL);
}

/* A flat-shaded solid through K rings of N points each: sides between the
 * rings and a flat cap over the first and the last. Convex shapes only. */
static void loft(int K, int N, Ring *R, int capFirst, int capLast) {
  float in[3] = {0, 0, 0};
  for (int k = 0; k < K; k++)
    for (int i = 0; i < N; i++)
      for (int c = 0; c < 3; c++) in[c] += R[k][i][c] / (K * N);
  for (int k = 0; k + 1 < K; k++)
    for (int i = 0; i < N; i++) {
      int j = (i + 1) % N;
      quadOut(R[k][i], R[k][j], R[k + 1][j], R[k + 1][i], in);
    }
  for (int e = 0; e < 2; e++) {
    if (!(e ? capLast : capFirst)) continue;
    int k = e ? K - 1 : 0;
    float c[3] = {0, 0, 0};
    for (int i = 0; i < N; i++)
      for (int q = 0; q < 3; q++) c[q] += R[k][i][q] / N;
    float n[3];
    faceNormal(R[k][0], R[k][1 % N], R[k][2 % N], n);
    if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f) continue;
    /* the inside point for a cap is the solid's middle, nudged off the cap */
    float inn[3] = {in[0], in[1], in[2]};
    float to[3] = {c[0] - in[0], c[1] - in[1], c[2] - in[2]};
    if (fabsf(to[0]) + fabsf(to[1]) + fabsf(to[2]) < 1e-6f) continue;
    for (int i = 0; i < N; i++) triAway(c, R[k][i], R[k][(i + 1) % N], inn);
  }
}

static void rectRing(float (*r)[3], float x0, float z0, float x1, float z1, float y, float inset) {
  float p[4][3] = {{x0 + inset, y, z0 + inset}, {x1 - inset, y, z0 + inset}, {x1 - inset, y, z1 - inset},
                   {x0 + inset, y, z1 - inset}};
  memcpy(r, p, sizeof p);
}

/* A box with its top edges chamfered. */
static void blk(float x0, float y0, float z0, float x1, float y1, float z1) {
  float b = fminf(BEV, 0.3f * fminf(fminf(x1 - x0, z1 - z0), y1 - y0));
  Ring R[3];
  rectRing(R[0], x0, z0, x1, z1, y0, 0);
  rectRing(R[1], x0, z0, x1, z1, y1 - b, 0);
  rectRing(R[2], x0, z0, x1, z1, y1, b);
  loft(3, 4, R, 1, 1);
}

static void polyRing(float (*r)[3], int n, float cx, float cz, float rad, float y, float rot) {
  for (int i = 0; i < n; i++) {
    float a = rot + 2 * PI * i / n;
    r[i][0] = cx + rad * sinf(a);
    r[i][1] = y;
    r[i][2] = cz - rad * cosf(a);
  }
}

/* An n-sided upright prism with its top edge chamfered; flats face north
 * when rot is pi/n. */
static void cyl(float cx, float cz, float rad, float y0, float y1, int n, float rot) {
  float b = fminf(BEV, 0.3f * fminf(rad, y1 - y0));
  Ring R[3];
  polyRing(R[0], n, cx, cz, rad, y0, rot);
  polyRing(R[1], n, cx, cz, rad, y1 - b, rot);
  polyRing(R[2], n, cx, cz, rad - b, y1, rot);
  loft(3, n, R, 1, 1);
}

/* An n-sided solid of rings (y, radius); a radius of 0 is a point. */
static void lathe(float cx, float cz, int n, float rot, int K, const float (*yr)[2], int capFirst, int capLast) {
  Ring R[8];
  for (int k = 0; k < K; k++) polyRing(R[k], n, cx, cz, yr[k][1], yr[k][0], rot);
  loft(K, n, R, capFirst, capLast);
}

/* A profile (z, y) pushed along x from x0 to x1. */
static void extrudeX(int N, const float (*zy)[2], float x0, float x1) {
  Ring R[2];
  for (int i = 0; i < N; i++) {
    R[0][i][0] = x0; R[0][i][1] = zy[i][1]; R[0][i][2] = zy[i][0];
    R[1][i][0] = x1; R[1][i][1] = zy[i][1]; R[1][i][2] = zy[i][0];
  }
  loft(2, N, R, 1, 1);
}

/* Turns everything from `first` by `ang` about the y axis round (px, pz). */
static void turnY(uint32_t first, float ang, float px, float pz) {
  float R[9], piv[3] = {px, 0, pz};
  rotAxis(R, 0, 1, 0, -ang);
  xform(first, R, piv, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* The tank (TANK_SELF_0: white tracks, grey hull, dark turret with the  */
/* side's colour in it, white gun)                                      */
/* ------------------------------------------------------------------ */

#define TANK_TURRET_TOP 0.300f
#define TANK_GUN_Y 0.255f
#define TANK_TURRET_Z -0.02f /* the middle of the turret, front to back */

static void tankBody(const uint8_t team[4]) {
  /* tracks: a raked loop seen from the side */
  static const float prof[8][2] = {{-0.34f, 0.05f}, {-0.29f, 0.0f}, {0.33f, 0.0f}, {0.38f, 0.05f},
                                   {0.38f, 0.12f},  {0.34f, 0.16f}, {-0.29f, 0.16f}, {-0.35f, 0.11f}};
  pc(P_WHITE);
  for (int s = -1; s <= 1; s += 2) {
    uint32_t f = M->vertCount;
    if (s < 0) extrudeX(8, prof, -0.31f, -0.19f);
    else extrudeX(8, prof, 0.19f, 0.31f);
    setMat(f, SCENE3D_MATERIAL_TRACK, 0);
  }
  /* hull between them */
  pc(P_GREY);
  blk(-0.19f, 0.03f, -0.30f, 0.19f, 0.19f, 0.36f);
  /* turret, and the side's colour let into its top */
  uint32_t turret = M->vertCount;
  pc(P_BLACK);
  blk(-0.145f, 0.19f, -0.17f, 0.145f, TANK_TURRET_TOP, 0.13f);
  teamCol(team, 0, 0);
  blk(-0.085f, TANK_TURRET_TOP - 0.01f, -0.11f, 0.085f, TANK_TURRET_TOP + 0.018f, 0.07f);
  /* gun */
  pc(P_WHITE);
  uint32_t g = M->vertCount;
  blk(-0.032f, TANK_GUN_Y - 0.03f, -0.56f, 0.032f, TANK_GUN_Y + 0.03f, -0.14f);
  setMat(g, SCENE3D_MATERIAL_GUN, 1.0f);
  /* The turret and its gun turn together, about the middle of the
     turret's block: the writer puts them in a node named "turret" there. */
  for (uint32_t i = turret; i < M->vertCount; i++) {
    scene3dVertexMarkTurret(&M->verts[i], 0.0f, TANK_TURRET_Z);
  }
}

static bool buildTank(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  tankBody(team);
  return true;
}

/* ------------------------------------------------------------------ */
/* The boat (BOAT0: a dark hull, pointed bow, two white rails)           */
/* ------------------------------------------------------------------ */

#define BOAT_DECK 0.08f
#define BOAT_RAIL 0.11f

static bool buildBoat(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  static const float outline[7][2] = {{0, -0.50f},     {0.22f, -0.30f}, {0.30f, -0.08f}, {0.30f, 0.44f},
                                      {-0.30f, 0.44f}, {-0.30f, -0.08f}, {-0.22f, -0.30f}};
  Ring R[3];
  for (int i = 0; i < 7; i++) {
    R[0][i][0] = outline[i][0] * 0.82f; R[0][i][1] = -0.06f; R[0][i][2] = outline[i][1] * 0.86f + 0.03f;
    R[1][i][0] = outline[i][0];         R[1][i][1] = BOAT_DECK - BEV; R[1][i][2] = outline[i][1];
    R[2][i][0] = outline[i][0] * 0.94f; R[2][i][1] = BOAT_DECK; R[2][i][2] = outline[i][1] * 0.95f + 0.01f;
  }
  pc(P_BLACK);
  loft(3, 7, R, 1, 1);
  pc(P_WHITE);
  blk(-0.285f, BOAT_DECK - 0.01f, -0.12f, -0.185f, BOAT_RAIL, 0.38f);
  blk(0.185f, BOAT_DECK - 0.01f, -0.12f, 0.285f, BOAT_RAIL, 0.38f);
  return true;
}

/* ------------------------------------------------------------------ */
/* The builder (LGM: a little green man)                                */
/* ------------------------------------------------------------------ */

typedef struct Pose { int pose; int chute; } Pose;

/* A limb hanging from (x, y, z), turned by `swing` about x (positive
 * swings its foot forward, north). */
static void limb(float x, float y, float z, float w, float len, float swing) {
  uint32_t f = M->vertCount;
  blk(x - w / 2, y - len, z - w / 2, x + w / 2, y, z + w / 2);
  float R[9], piv[3] = {x, y, z};
  rotAxis(R, 1, 0, 0, swing);
  xform(f, R, piv, 0, 0, 0);
}

static void greenMan(int pose) {
  float legSw = 0, armL = 0, armR = 0;
  if (pose == SCENE3D_BUILDER_WALK_A) { legSw = 0.38f; armL = -0.4f; armR = 0.4f; }
  if (pose == SCENE3D_BUILDER_WALK_B) { legSw = -0.38f; armL = 0.4f; armR = -0.4f; }
  pc(P_DKGREEN);
  limb(-0.034f, 0.13f, 0, 0.042f, 0.13f, -legSw);
  limb(0.034f, 0.13f, 0, 0.042f, 0.13f, legSw);
  pc(P_GREEN);
  blk(-0.065f, 0.12f, -0.035f, 0.065f, 0.245f, 0.035f);
  blk(-0.042f, 0.245f, -0.04f, 0.042f, 0.325f, 0.04f);
  pc(P_DKGREEN);
  limb(-0.080f, 0.235f, 0, 0.03f, 0.105f, armL);
  if (pose == SCENE3D_BUILDER_WORK_A || pose == SCENE3D_BUILDER_WORK_B) {
    /* the right arm forward with a hammer held in line with it: raised,
       then struck down ahead */
    float sw = pose == SCENE3D_BUILDER_WORK_A ? 2.6f : 1.0f;
    float R[9], piv[3] = {0.080f, 0.235f, 0};
    uint32_t f = M->vertCount;
    limb(0.080f, 0.235f, 0, 0.03f, 0.105f, 0);
    pc(P_BROWN);
    blk(0.072f, 0.06f, -0.008f, 0.088f, 0.135f, 0.008f);  /* handle */
    pc(P_LGREY);
    blk(0.064f, 0.04f, -0.035f, 0.096f, 0.075f, 0.035f); /* head */
    rotAxis(R, 1, 0, 0, sw);
    xform(f, R, piv, 0, 0, 0);
  } else {
    limb(0.080f, 0.235f, 0, 0.03f, 0.105f, armR);
  }
}

static bool buildBuilder(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  Pose *p = ctx;
  (void)out; (void)team;
  greenMan(p->chute ? SCENE3D_BUILDER_STAND : p->pose);
  if (p->chute) {
    /* LGM_HELICOPTER: a canopy of red gores at north, east, south and west
       and white ones between, on dark lines */
    const int n = 8;
    const float yc = 0.56f;
    float yr[3][2] = {{yc, 0.27f}, {yc + 0.13f, 0.19f}, {yc + 0.19f, 0.0f}};
    for (int i = 0; i < n; i++) {
      Ring R[3];
      for (int k = 0; k < 3; k++) {
        polyRing(R[k], n, 0, 0, yr[k][1], yr[k][0], 0);
      }
      pc(i % 2 == 0 ? P_RED : P_WHITE);
      float in[3] = {0, yc + 0.03f, 0};
      int j = (i + 1) % n;
      quadOut(R[0][i], R[0][j], R[1][j], R[1][i], in);
      quadOut(R[1][i], R[1][j], R[2][j], R[2][i], in);
      /* underside, darker */
      pc(P_BLACK);
      float c[3] = {0, yc + 0.02f, 0}, up[3] = {0, yc + 1, 0};
      triAway(c, R[0][i], R[0][j], up);
    }
    pc(P_BLACK);
    for (int i = 0; i < 4; i++) {
      float a = PI / 4 + i * PI / 2;
      float top[3] = {0.25f * sinf(a), yc, -0.25f * cosf(a)};
      float bot[3] = {0.06f * sinf(a), 0.24f, -0.03f * cosf(a)};
      tube(bot, top, 0.005f, 0.005f, 4, 0, 0);
    }
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The pillbox (PILL_*_0 .. 15)                                         */
/* ------------------------------------------------------------------ */

/* Whole: a dark eight-sided block with grey studs round its rim and a ring
 * of the owner's colour on top. Hit: the studs are gone, spokes of the
 * owner's colour reach out from the middle and a tan core spreads over the
 * top. Dead: a low tan mound with eight short spikes of the owner's colour. */
static bool buildPill(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  int s = *(int *)ctx;
  (void)out;
  const float rot = PI / 8;
  if (s < 15) {
    float h = s <= 13 ? 0.26f : 0.17f;
    pc(P_BLACK);
    cyl(0, 0, 0.43f, 0, h, 8, rot);
    if (s == 0) {
      pc(P_LGREY);
      for (int i = 0; i < 8; i++) {
        float a = i * PI / 4, x = 0.33f * sinf(a), z = -0.33f * cosf(a);
        if (i % 2) { x *= 1.08f; z *= 1.08f; }
        uint32_t f = M->vertCount;
        blk(x - 0.05f, h - 0.01f, z - 0.05f, x + 0.05f, h + 0.08f, z + 0.05f);
        turnY(f, a, x, z);
      }
      teamCol(team, 0, 0);
      for (int i = 0; i < 8; i++) {
        float a = i * PI / 4, x = 0.16f * sinf(a), z = -0.16f * cosf(a);
        blk(x - 0.03f, h - 0.01f, z - 0.03f, x + 0.03f, h + 0.03f, z + 0.03f);
      }
    } else {
      teamCol(team, 0, 0);
      for (int i = 0; i < 8; i++) {
        float a = i * PI / 4;
        float len = fminf(0.31f, 0.05f + 0.045f * s) * (i % 2 ? 0.8f : 1.0f);
        uint32_t f = M->vertCount;
        blk(-0.024f, h - 0.01f, -(0.07f + len), 0.024f, h + 0.03f, -0.07f);
        turnY(f, a, 0, 0);
      }
      if (s >= 6) {
        float r = fminf(0.36f, 0.08f + 0.04f * (s - 6));
        pc(P_PILLTAN);
        cyl(0, 0, r, h - 0.01f, h + 0.045f, 8, rot);
      }
    }
  } else {
    static const float yr[3][2] = {{0, 0.40f}, {0.08f, 0.40f}, {0.13f, 0.26f}};
    pc(P_PILLTAN);
    lathe(0, 0, 8, rot, 3, yr, 1, 1);
    teamCol(team, 0, 0);
    for (int i = 0; i < 8; i++) {
      float a = i * PI / 4;
      uint32_t f = M->vertCount;
      /* a low wedge pointing out */
      float zy[3][2] = {{-0.47f, 0.0f}, {-0.36f, 0.0f}, {-0.36f, 0.07f}};
      extrudeX(3, zy, -0.025f, 0.025f);
      turnY(f, a, 0, 0);
    }
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The base (BASE_*: a yellow frame, a square of the owner's colour      */
/* inside it, a yellow cross in the middle)                             */
/* ------------------------------------------------------------------ */

static bool buildBase(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  pc(P_BLACK);
  blk(-0.46f, 0, -0.46f, 0.46f, 0.06f, 0.46f);
  /* the yellow frame */
  pc(P_YELLOW);
  const float o = 0.46f, w = 0.075f, y0 = 0.05f, y1 = 0.10f;
  blk(-o, y0, -o, o, y1, -o + w);
  blk(-o, y0, o - w, o, y1, o);
  blk(-o, y0, -o + w, -o + w, y1, o - w);
  blk(o - w, y0, -o + w, o, y1, o - w);
  /* the owner's square */
  teamCol(team, 0, 0);
  const float i0 = 0.25f, iw = 0.06f, iy = 0.085f;
  blk(-i0, y0, -i0, i0, iy, -i0 + iw);
  blk(-i0, y0, i0 - iw, i0, iy, i0);
  blk(-i0, y0, -i0 + iw, -i0 + iw, iy, i0 - iw);
  blk(i0 - iw, y0, -i0 + iw, i0, iy, i0 - iw);
  /* the yellow cross, and a mast rising from it with the owner's flag */
  pc(P_YELLOW);
  for (int k = 0; k < 2; k++) {
    uint32_t f = M->vertCount;
    blk(-0.025f, y0, -0.12f, 0.025f, 0.09f, 0.12f);
    turnY(f, PI / 4 + k * PI / 2, 0, 0);
  }
  pc(P_LGREY);
  cyl(0, 0, 0.022f, 0.08f, 0.90f, 8, PI / 8);
  uint32_t first = M->vertCount;
  teamCol(team, 0, 0);
  for (int side = 0; side < 2; side++) {
    const int S = 4;
    uint32_t b = M->vertCount;
    float nz = side ? 1.0f : -1.0f;
    for (int i = 0; i <= S; i++) {
      float x = 0.02f + 0.26f * i / S;
      vtx(x, 0.88f, 0, 0, 0, nz, NOUV, NOUV);
      vtx(x, 0.72f, 0, 0, 0, nz, NOUV, NOUV);
    }
    for (int i = 0; i < S; i++) {
      uint32_t q = b + i * 2;
      triOut(q, q + 1, q + 3);
      triOut(q, q + 3, q + 2);
    }
  }
  for (uint32_t i = first; i < M->vertCount; i++) {
    M->verts[i].tag[0] = SCENE3D_MATERIAL_CLOTH;
    M->verts[i].tag[1] = M->verts[i].pos[0];
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The mine (MINE: a yellow cross)                                      */
/* ------------------------------------------------------------------ */

static bool buildMine(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  pc(P_YELLOW);
  for (int k = 0; k < 2; k++) {
    uint32_t f = M->vertCount;
    blk(-0.05f, 0, -0.27f, 0.05f, 0.055f, 0.27f);
    turnY(f, PI / 4 + k * PI / 2, 0, 0);
  }
  blk(-0.07f, 0, -0.07f, 0.07f, 0.075f, 0.07f);
  return true;
}

/* ------------------------------------------------------------------ */
/* The wreck: the tank's own pieces, knocked apart                      */
/* ------------------------------------------------------------------ */

static bool buildWreck(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  float R[9];
  /* hull, sat down and slewed */
  uint32_t f = M->vertCount;
  pc(P_GREY);
  blk(-0.19f, 0.0f, -0.30f, 0.19f, 0.15f, 0.34f);
  turnY(f, 0.25f, 0, 0);
  /* left track, still on; right track thrown off and lying on its side */
  static const float prof[8][2] = {{-0.34f, 0.05f}, {-0.29f, 0.0f}, {0.33f, 0.0f}, {0.38f, 0.05f},
                                   {0.38f, 0.12f},  {0.34f, 0.16f}, {-0.29f, 0.16f}, {-0.35f, 0.11f}};
  pc(P_WHITE);
  f = M->vertCount;
  extrudeX(8, prof, -0.31f, -0.19f);
  turnY(f, 0.25f, 0, 0);
  f = M->vertCount;
  extrudeX(8, prof, -0.06f, 0.06f);
  {
    float piv[3] = {0, 0, 0};
    rotAxis(R, 0, 0, 1, -PI / 2 + 0.15f);
    xform(f, R, piv, 0, 0, 0);
    /* now lying with its face up; move it out east */
    for (uint32_t i = f; i < M->vertCount; i++) {
      M->verts[i].pos[0] += 0.36f;
      M->verts[i].pos[1] += 0.06f;
    }
    turnY(f, -0.35f, 0.36f, 0);
  }
  /* turret knocked off to the east, on its side, the gun pointing away */
  f = M->vertCount;
  pc(P_BLACK);
  blk(-0.145f, 0.0f, -0.15f, 0.145f, 0.11f, 0.15f);
  pc(P_WHITE);
  blk(-0.03f, 0.025f, -0.42f, 0.03f, 0.085f, -0.14f);
  turnY(f, 2.2f, 0, 0);
  for (uint32_t i = f; i < M->vertCount; i++) {
    M->verts[i].pos[0] += 0.05f;
    M->verts[i].pos[2] += 0.12f;
    M->verts[i].pos[1] += 0.15f;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Trees (FOREST: dark and bright green blocks)                         */
/* ------------------------------------------------------------------ */

static float swayOf(float y, float amount) {
  float up = clampf((y - 0.08f) / 0.72f, 0, 1);
  return amount * up * sqrtf(up);
}

typedef struct TreeJob { int variant; int far; } TreeJob;

static void tagTree(int far, float swayAmount) {
  for (uint32_t i = 0; i < M->vertCount; i++) {
    M->verts[i].tag[0] = far ? SCENE3D_MATERIAL_LEAVES_FAR : SCENE3D_MATERIAL_LEAVES;
    M->verts[i].tag[1] = swayOf(M->verts[i].pos[1], swayAmount);
  }
}

/* Colours a crown's faces: those above `split` (its top, the last band up
 * to the point) the forest tile's bright green, the rest its dark green. */
static void crownColours(uint32_t first, float split) {
  for (uint32_t t = 0; t < M->indexCount; t += 3) {
    uint32_t a = M->indices[t], b = M->indices[t + 1], c = M->indices[t + 2];
    if (a < first) continue;
    float y = (M->verts[a].pos[1] + M->verts[b].pos[1] + M->verts[c].pos[1]) / 3;
    uint32_t h = y > split ? P_GREEN : P_DKGREEN;
    uint32_t v[3] = {a, b, c};
    for (int k = 0; k < 3; k++) {
      M->verts[v[k]].rgba[0] = (h >> 16) & 255;
      M->verts[v[k]].rgba[1] = (h >> 8) & 255;
      M->verts[v[k]].rgba[2] = h & 255;
    }
  }
}

/* A crown of K rings (y, radius), the last a point: its bands dark green,
 * its top cone bright. Near crowns are closed underneath; far ones are
 * open, to keep to 24 faces. */
static void crown(int K, const float (*yr)[2], int closed) {
  uint32_t f = M->vertCount;
  pc(P_DKGREEN);
  lathe(0, 0, 8, PI / 8, K, yr, closed, 0);
  crownColours(f, yr[K - 2][0]);
}

static void trunk(float r, float h) {
  static float yr[2][2];
  yr[0][0] = 0; yr[0][1] = r;
  yr[1][0] = h; yr[1][1] = r * 0.8f;
  pc(P_DKBROWN);
  lathe(0, 0, 6, 0, 2, (const float (*)[2])yr, 0, 0);
}

/* Whole trees: a trunk of the buildings' dark brown and eight-sided crowns.
 * Far crowns: the same crown in three rings. */
static bool buildTree(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  TreeJob *t = ctx;
  (void)out; (void)team;
  switch (t->variant) {
    case 0: /* a round crown */
      if (!t->far) {
        static const float yr[4][2] = {{0.20f, 0.12f}, {0.42f, 0.27f}, {0.58f, 0.23f}, {0.76f, 0.0f}};
        trunk(0.05f, 0.28f);
        crown(4, yr, 1);
      } else {
        static const float yr[3][2] = {{0.34f, 0.20f}, {0.55f, 0.26f}, {0.72f, 0.0f}};
        crown(3, yr, 0);
      }
      break;
    case 1: /* a fir: two tiers */
      if (!t->far) {
        static const float lo[3][2] = {{0.16f, 0.26f}, {0.34f, 0.16f}, {0.56f, 0.0f}};
        static const float hi[3][2] = {{0.44f, 0.19f}, {0.60f, 0.11f}, {0.82f, 0.0f}};
        trunk(0.045f, 0.24f);
        crown(3, lo, 1);
        crown(3, hi, 1);
      } else {
        static const float yr[3][2] = {{0.34f, 0.25f}, {0.56f, 0.13f}, {0.79f, 0.0f}};
        crown(3, yr, 0);
      }
      break;
    case 2: /* a broad, low crown */
      if (!t->far) {
        static const float yr[4][2] = {{0.18f, 0.16f}, {0.34f, 0.31f}, {0.50f, 0.26f}, {0.64f, 0.0f}};
        trunk(0.055f, 0.24f);
        crown(4, yr, 1);
      } else {
        static const float yr[3][2] = {{0.33f, 0.25f}, {0.48f, 0.30f}, {0.62f, 0.0f}};
        crown(3, yr, 0);
      }
      break;
    default: /* a tall narrow cone */
      if (!t->far) {
        static const float yr[3][2] = {{0.12f, 0.22f}, {0.48f, 0.13f}, {0.86f, 0.0f}};
        trunk(0.04f, 0.18f);
        crown(3, yr, 1);
      } else {
        static const float yr[3][2] = {{0.34f, 0.21f}, {0.52f, 0.14f}, {0.82f, 0.0f}};
        crown(3, yr, 0);
      }
      break;
  }
  tagTree(t->far, 0.35f);
  return true;
}

/* ------------------------------------------------------------------ */
/* The shell (SHELL_*: a white speck) and the explosion (EXPLOSION1..8:  */
/* a speckled red and yellow ball that breaks up into red and grey)      */
/* ------------------------------------------------------------------ */

static bool buildShell(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  uint32_t f = M->vertCount;
  pc(P_GLOW);
  static const float body[5][2] = {{-0.08f, 0.0f}, {-0.05f, 0.032f}, {0.03f, 0.032f}, {0.05f, 0.0f}, {0, 0}};
  /* a short spindle along z: rings across z */
  {
    Ring R[4];
    for (int k = 0; k < 4; k++) {
      for (int i = 0; i < 6; i++) {
        float a = PI / 6 + 2 * PI * i / 6;
        R[k][i][0] = body[k][1] * sinf(a);
        R[k][i][1] = body[k][1] * cosf(a);
        R[k][i][2] = body[k][0];
      }
    }
    loft(4, 6, R, 0, 0);
  }
  setMat(f, SCENE3D_MATERIAL_GLOW, 0);
  /* a grey trail behind it, fading */
  {
    const int S = 6;
    float zs[3] = {0.05f, 0.25f, 0.55f}, rs[3] = {0.026f, 0.018f, 0.004f};
    int as[3] = {170, 90, 0};
    for (int k = 0; k < 2; k++) {
      uint32_t b = M->vertCount;
      for (int e = 0; e < 2; e++) {
        pcA(P_LGREY, as[k + e]);
        for (int i = 0; i <= S; i++) {
          float a = 2 * PI * i / S;
          vtx(rs[k + e] * sinf(a), rs[k + e] * cosf(a), zs[k + e], sinf(a), cosf(a), 0, NOUV, NOUV);
        }
      }
      for (int i = 0; i < S; i++) {
        uint32_t a = b + i, c = b + S + 1 + i;
        triOut(a, a + 1, c + 1);
        triOut(a, c + 1, c);
      }
    }
  }
  return true;
}

typedef struct Burst { int stage; } Burst;

/* A faceted ball: an octahedron cut once (32 faces), each face one of the
 * colours given, by a hash. */
static void ball(float cx, float cy, float cz, float r, const uint32_t *cols, int ncol, int seed) {
  static const float v[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  static const int fc[8][3] = {{0, 2, 4}, {4, 2, 1}, {1, 2, 5}, {5, 2, 0}, {0, 4, 3}, {4, 1, 3}, {1, 5, 3}, {5, 0, 3}};
  int t = 0;
  for (int i = 0; i < 8; i++) {
    float a[3], b[3], c[3], ab[3], bc[3], ca[3];
    for (int k = 0; k < 3; k++) { a[k] = v[fc[i][0]][k]; b[k] = v[fc[i][1]][k]; c[k] = v[fc[i][2]][k]; }
    for (int k = 0; k < 3; k++) { ab[k] = a[k] + b[k]; bc[k] = b[k] + c[k]; ca[k] = c[k] + a[k]; }
    float *tri[4][3] = {{a, ab, ca}, {ab, b, bc}, {ca, bc, c}, {ab, bc, ca}};
    for (int q = 0; q < 4; q++) {
      float p[3][3];
      for (int m = 0; m < 3; m++) {
        float *s = tri[q][m];
        float l = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        p[m][0] = cx + r * s[0] / l;
        p[m][1] = cy + r * s[1] / l;
        p[m][2] = cz + r * s[2] / l;
      }
      uint32_t h = cols[hashu(t++, seed, 5) % ncol];
      pc(h);
      float in[3] = {cx, cy, cz};
      triAway(p[0], p[1], p[2], in);
    }
  }
}

static bool buildBurst(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  int k = ((Burst *)ctx)->stage;
  (void)out; (void)team;
  static const uint32_t fire[4] = {P_RED, P_RED2, P_YELLOW, P_RED};
  static const uint32_t embers[4] = {P_RED, P_DKRED, P_GREY, P_SHELLGREY};
  static const float kBall[8] = {0.16f, 0.25f, 0.32f, 0.30f, 0.20f, 0.10f, 0, 0};
  static const float kY[8] = {0.02f, 0.06f, 0.10f, 0.08f, 0.06f, 0.05f, 0, 0};
  static const int kBits[8] = {0, 6, 12, 18, 22, 22, 18, 12};
  static const float kSpread[8] = {0, 0.30f, 0.42f, 0.55f, 0.66f, 0.76f, 0.56f, 0.42f};
  if (kBall[k] > 0) {
    uint32_t f = M->vertCount;
    ball(0, kY[k], 0, kBall[k], fire, 4, k);
    setMat(f, SCENE3D_MATERIAL_GLOW, 0);
  }
  for (int i = 0; i < kBits[k]; i++) {
    float a = hashf(i, 1, 77) * 2 * PI;
    float d = kSpread[k] * (0.45f + 0.55f * hashf(i, 2, 77));
    float y = k < 6 ? -0.15f + 0.45f * hashf(i, 3, 77) : 0.10f + 0.04f * k * hashf(i, 3, 77) + 0.05f * (k - 5);
    float s = 0.028f + 0.02f * hashf(i, 4, 77);
    if (k >= 5) s *= 1.0f - 0.15f * (k - 5);
    float x = d * sinf(a), z = -d * cosf(a);
    uint32_t f = M->vertCount;
    int hot = k < 4 || (k < 6 && hashf(i, 5, 77) > 0.5f);
    pc(hot ? fire[hashu(i, 6, 77) % 4] : embers[hashu(i, 6, 77) % 4]);
    blk(x - s, y - s, z - s, x + s, y + s, z + s);
    if (hot) setMat(f, SCENE3D_MATERIAL_GLOW, 0);
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The bird: a dark body and flat grey wings                            */
/* ------------------------------------------------------------------ */

static bool buildBird(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  pc(P_BLACK);
  {
    Ring R[4];
    static const float body[4][2] = {{-0.07f, 0.0f}, {-0.04f, 0.016f}, {0.03f, 0.014f}, {0.07f, 0.0f}};
    for (int k = 0; k < 4; k++)
      for (int i = 0; i < 4; i++) {
        float a = PI / 4 + 2 * PI * i / 4;
        R[k][i][0] = body[k][1] * sinf(a);
        R[k][i][1] = body[k][1] * cosf(a) * 0.8f;
        R[k][i][2] = body[k][0];
      }
    loft(4, 4, R, 0, 0);
  }
  for (int s = -1; s <= 1; s += 2) {
    uint32_t f = M->vertCount;
    pc(P_GREY);
    float root = 0.012f;
    for (int up = 0; up < 2; up++) {
      float ny = up ? 1.0f : -1.0f, y = up ? 0.002f : -0.002f;
      uint32_t a = vtx(s * root, y, -0.03f, 0, ny, 0, NOUV, NOUV);
      uint32_t b = vtx(s * 0.13f, y, 0.01f, 0, ny, 0, NOUV, NOUV);
      uint32_t c = vtx(s * root, y, 0.035f, 0, ny, 0, NOUV, NOUV);
      uint32_t d = vtx(s * 0.07f, y, 0.03f, 0, ny, 0, NOUV, NOUV);
      triOut(a, b, d);
      triOut(a, d, c);
    }
    setMat(f, SCENE3D_MATERIAL_WING, SCENE3D_MATERIAL_PLAIN);
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Ground images                                                       */
/* ------------------------------------------------------------------ */

/* 256 pixels, laid over two squares for the blending ground (so 8 image
 * pixels to a classic sprite pixel) and over one for the built surfaces.
 * Where a surface has one hue its image is a light grey pattern and the
 * [Scene3d] key gives the colour; where the classic tile mixes hues (grass,
 * swamp, rubble, crater, forest floor, the base pad) the image is in its
 * own colours and its key is white. */
#define GN 256
static float G[GN * GN * 3];

static void gfill(uint32_t h, float k) {
  for (int i = 0; i < GN * GN; i++) {
    G[i * 3 + 0] = ((h >> 16) & 255) * k;
    G[i * 3 + 1] = ((h >> 8) & 255) * k;
    G[i * 3 + 2] = (h & 255) * k;
  }
}
static void ggrey(int x, int y, float g) {
  x = ((x % GN) + GN) % GN;
  y = ((y % GN) + GN) % GN;
  G[(y * GN + x) * 3 + 0] = G[(y * GN + x) * 3 + 1] = G[(y * GN + x) * 3 + 2] = g;
}
static void gblend(int x, int y, uint32_t h, float a) {
  x = ((x % GN) + GN) % GN;
  y = ((y % GN) + GN) % GN;
  float *q = &G[(y * GN + x) * 3];
  q[0] = mixf(q[0], (h >> 16) & 255, a);
  q[1] = mixf(q[1], (h >> 8) & 255, a);
  q[2] = mixf(q[2], h & 255, a);
}

/* A smooth-edged stroke from (x0, y0) to (x1, y1), w wide, wrapping. */
static void gstroke(float x0, float y0, float x1, float y1, float w, uint32_t h) {
  int bx0 = (int)floorf(fminf(x0, x1) - w), bx1 = (int)ceilf(fmaxf(x0, x1) + w);
  int by0 = (int)floorf(fminf(y0, y1) - w), by1 = (int)ceilf(fmaxf(y0, y1) + w);
  float dx = x1 - x0, dy = y1 - y0, ll = dx * dx + dy * dy;
  for (int y = by0; y <= by1; y++)
    for (int x = bx0; x <= bx1; x++) {
      float px = x + 0.5f, py = y + 0.5f;
      float t = ll > 0 ? clampf(((px - x0) * dx + (py - y0) * dy) / ll, 0, 1) : 0;
      float ex = px - (x0 + t * dx), ey = py - (y0 + t * dy);
      float d = sqrtf(ex * ex + ey * ey);
      float a = clampf(w / 2 + 0.5f - d, 0, 1);
      if (a > 0) gblend(x, y, h, a);
    }
}

/* Strokes on a jittered grid: `cells` a side, each of length len along
 * (ax, ay), colour chosen from cols. */
static void gstrokes(int cells, float len, float w, float ax, float ay, const uint32_t *cols, int ncol, float keep,
                     int seed) {
  float cs = (float)GN / cells, al = sqrtf(ax * ax + ay * ay);
  ax /= al; ay /= al;
  for (int j = 0; j < cells; j++)
    for (int i = 0; i < cells; i++) {
      if (hashf(i, j, seed) > keep) continue;
      float cx = (i + 0.2f + 0.6f * hashf(i, j, seed + 1)) * cs, cy = (j + 0.2f + 0.6f * hashf(i, j, seed + 2)) * cs;
      float l = len * (0.7f + 0.6f * hashf(i, j, seed + 3));
      uint32_t h = cols[hashu(i, j, seed + 4) % ncol];
      gstroke(cx - ax * l / 2, cy - ay * l / 2, cx + ax * l / 2, cy + ay * l / 2, w, h);
    }
}

static void gsave(const char *name) {
  static uint8_t out[GN * GN * 3];
  char path[1024];
  for (int i = 0; i < GN * GN * 3; i++) out[i] = (uint8_t)clampf(G[i] + 0.5f, 0, 255);
  snprintf(path, sizeof path, "%s/ground_%s.png", gDir, name);
  if (!stbi_write_png(path, GN, GN, 3, out, GN * 3)) {
    printf("ground_%s: write failed\n", name);
    gFailures++;
  } else {
    printf("ground_%s.png written\n", name);
  }
}

/* Saves an image drawn in its own colours as a pattern under one colour:
 * the colour is the image's brightest value in each channel, and the image
 * is divided by it, so image times colour gives back the drawn colours.
 * The surface's grass tufts and reeds, which take the colour and not the
 * image, get that colour. Returns the colour. */
static char gKeys[4096];
static uint32_t gsaveKeyed(const char *name) {
  float k[3] = {0, 0, 0};
  for (int i = 0; i < GN * GN; i++)
    for (int c = 0; c < 3; c++) k[c] = fmaxf(k[c], G[i * 3 + c]);
  uint32_t h = 0;
  for (int c = 0; c < 3; c++) {
    int v = (int)ceilf(k[c]);
    if (v > 255) v = 255;
    k[c] = (float)v;
    h = (h << 8) | (uint32_t)v;
  }
  for (int i = 0; i < GN * GN; i++)
    for (int c = 0; c < 3; c++) G[i * 3 + c] = k[c] > 0 ? clampf(255.0f * G[i * 3 + c] / k[c], 0, 255) : 255;
  gsave(name);
  return h;
}
static void addKey(const char *key, uint32_t h) {
  size_t n = strlen(gKeys);
  snprintf(gKeys + n, sizeof gKeys - n, "%s=#%06x\n", key, h);
}
static uint32_t scaleHex(uint32_t h, float k) {
  uint32_t r = (uint32_t)(((h >> 16) & 255) * k), g = (uint32_t)(((h >> 8) & 255) * k), b = (uint32_t)((h & 255) * k);
  return (r << 16) | (g << 8) | b;
}

static void makeGround(void) {
  /* GRASS: dark ground with short "/" blades of the dark green */
  {
    static const uint32_t c[1] = {P_DKGREEN};
    gfill(P_DKGREEN, 0.42f);
    gstrokes(12, 18, 6.5f, 1, -1, c, 1, 0.9f, 11);
    uint32_t k = gsaveKeyed("grass");
    addKey("Grass", k);
    gsave("shore"); /* the classic sheet has no sand: land runs to the water */
    addKey("Shore", k);
  }
  /* SWAMP: darker, with blades of the water's teal and the grass green */
  {
    static const uint32_t c[2] = {P_TEAL, P_DKGREEN};
    gfill(P_TEAL, 0.30f);
    gstrokes(11, 18, 6.5f, 1, -1, c, 2, 0.95f, 21);
    addKey("Swamp", gsaveKeyed("swamp"));
  }
  /* RUBBLE: dark, scattered with tan, brown and green chips */
  {
    static const uint32_t c[4] = {P_TAN, P_BROWN, P_DKGREEN, P_BROWN};
    gfill(P_BLACK, 0.55f);
    gstrokes(14, 6, 9, 1, 0.3f, c, 4, 0.85f, 31);
    addKey("Rubble", gsaveKeyed("rubble"));
  }
  /* CRATER: dark earth with brown dots and a few green */
  {
    static const uint32_t c[4] = {P_BROWN, P_EARTH, P_BROWN, P_DKGREEN};
    gfill(P_EARTH, 0.35f);
    gstrokes(13, 3, 9, 1, 0, c, 4, 0.8f, 41);
    uint32_t k = gsaveKeyed("crater");
    addKey("Crater", k);
    addKey("CraterRim", k);
    addKey("CraterFloor", scaleHex(k, 0.6f));
  }
  /* FOREST floor: the forest tile's blocky greens, dark */
  {
    uint32_t c[1] = {scaleHex(P_DKGREEN, 0.7f)};
    gfill(P_DKGREEN, 0.30f);
    gstrokes(10, 22, 7, 1, 0, c, 1, 0.6f, 51);
    gstrokes(10, 22, 7, 0, 1, c, 1, 0.5f, 52);
    addKey("ForestFloor", gsaveKeyed("forest_floor"));
  }
  /* BASE pad: dark with the base's yellow edge, one square to an image */
  {
    gfill(P_BLACK, 1.0f);
    for (int y = 0; y < GN; y++)
      for (int x = 0; x < GN; x++) {
        int e = x < y ? x : y;
        int f = (GN - 1 - x) < (GN - 1 - y) ? GN - 1 - x : GN - 1 - y;
        if (f < e) e = f;
        if (e < 14) gblend(x, y, P_YELLOW, 1);
      }
    addKey("BasePad", gsaveKeyed("base_pad"));
  }
  /* The rest: light grey patterns under one colour each. */
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, 238 + 12 * fbm(x, y, GN, 8, 2, 61));
  gsave("road");
  gsave("bridge_deck");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, (x % 64 < 3 || y % 64 < 3) ? 175 : 240);
  gsave("paving");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, x % 64 < 3 ? 185 : 245);
  gsave("kerb");
  /* walls: brick courses, an eighth of a storey */
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      int course = y / 32, off = (course & 1) * 32;
      float g = 240;
      if (y % 32 < 3 || (x + off) % 64 < 3) g = 170;
      if (y > GN - 24) g *= 0.8f;
      ggrey(x, y, g);
    }
  gsave("wall");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, x % 64 < 3 ? 200 : 248);
  gsave("wall_top");
  /* roofs: the solid building's checker, read as large tiles */
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, (((x / 32) + (y / 32)) & 1) ? 215 : 248);
  gsave("roof");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      int course = y / 64, off = (course & 1) * 64;
      ggrey(x, y, (y % 64 < 4 || (x + off) % 128 < 4) ? 165 : 238);
    }
  gsave("half_wall");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, 200 + 45 * fbm(x, y, GN, 8, 2, 71));
  gsave("half_wall_top");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, x % 64 < 8 ? 190 : 245);
  gsave("bridge_rail");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) ggrey(x, y, (y % 64 < 3 || x % 128 < 3) ? 180 : 240);
  gsave("bridge_pier");
  /* rock: level beds */
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      int bed = (int)((y + 10 * sinf((float)x / GN * 2 * PI)) / 32);
      ggrey(x, y, 205 + 40 * hashf(bed & 7, 0, 81) + 10 * fbm(x, y, GN, 8, 2, 82));
    }
  gsave("rock");
}

/* ------------------------------------------------------------------ */

static const char kIni[] =
    "[Skin]\n"
    "Name=Classic (smooth)\n"
    "\n"
    "; Classic (smooth): the classic 16x16 sprites read as plain low-poly\n"
    "; solids, every colour taken from data/tile.bmp. Made by classic_smooth.c.\n"
    "[Scene3d]\n"
    "; the sky: the sheet has none, so its greys and its water's teal\n"
    "SkyTop=#008c9c\n"
    "SkyHorizon=#a5a5a5\n"
    "Haze=#a5a5a5\n"
    "Clouds=#ffffff\n"
    "FarSea=#00627c\n"
    "\n"
    "; water: the river tile's teal; deep sea the teal with its blue dots\n"
    "River=#008c9c\n"
    "DeepSea=#00629c\n"
    "Foam=#ffffff\n"
    "RiverBed=#406a6a\n"
    "SeaBed=#203a50\n"
    "\n"
    "ForestShade=#002a0c\n"
    "\n"
    "; ground under one colour, with a light grey pattern over it\n"
    "Road=#303030\n"
    "RoadLines=#a5a5a5\n"
    "Paving=#303030\n"
    "Kerb=#a5a5a5\n"
    "Rock=#805f40\n"
    "RockFoot=#402020\n"
    "Earth=#522900\n"
    "\n"
    "; buildings: the building tiles' browns and tan\n"
    "Wall=#805f40\n"
    "WallFoot=#402020\n"
    "WallTop=#c0a06f\n"
    "Roof=#c0a06f\n"
    "HalfWall=#805f40\n"
    "HalfWallTop=#c0a06f\n"
    "BridgeEdge=#805f40\n"
    "BridgeRail=#c0a06f\n"
    "BridgePier=#402020\n"
    "\n"
    "Unseen=#000000\n"
    "\n"
    "; where things go on the tank, boat and base\n"
    "TankMuzzleHeight=0.255\n"
    "TankMuzzleAhead=0.56\n"
    "TankAerial=0\n"
    "TankExhaustRight=0.10\n"
    "TankExhaustAhead=-0.36\n"
    "TankExhaustHeight=0.19\n"
    "TankSmokeAhead=-0.02\n"
    "TankSmokeHeight=0.32\n"
    "BoatDeckHeight=0.11\n"
    "BaseBeamFoot=0.90\n";

int main(int argc, char **argv) {
  char path[1024];
  if (argc != 2) {
    fprintf(stderr, "usage: classic_smooth <skin folder>\n");
    return 2;
  }
  mkdir(argv[1], 0755);
  snprintf(path, sizeof path, "%s/3d", argv[1]);
  mkdir(path, 0755);
  static char dir[1024];
  snprintf(dir, sizeof dir, "%s", path);
  gDir = dir;
  FILE *f;

  writeModel("tank", SCENE3D_MODEL_TANK, 0, buildTank, NULL, NULL, 0, 0);
  writeModel("boat", SCENE3D_MODEL_BOAT, 0, buildBoat, NULL, NULL, 0, 0);
  static const char *kPose[5] = {"builder_stand", "builder_walk_a", "builder_walk_b", "builder_work_a", "builder_work_b"};
  for (int i = 0; i < 5; i++) {
    Pose p = {i, 0};
    writeModel(kPose[i], SCENE3D_MODEL_BUILDER, i, buildBuilder, &p, NULL, 0, 0);
  }
  {
    Pose p = {0, 1};
    writeModel("builder_chute", SCENE3D_MODEL_BUILDER_CHUTE, 0, buildBuilder, &p, NULL, 0, 0);
  }
  for (int s = 0; s < 16; s++) {
    char name[16];
    snprintf(name, sizeof name, "pill_%02d", s);
    writeModel(name, SCENE3D_MODEL_PILL, s, buildPill, &s, NULL, 0, 0);
  }
  writeModel("base", SCENE3D_MODEL_BASE, 0, buildBase, NULL, NULL, 0, 0);
  writeModel("mine", SCENE3D_MODEL_MINE, 0, buildMine, NULL, NULL, 0, 0);
  writeModel("wreck", SCENE3D_MODEL_WRECK, 0, buildWreck, NULL, NULL, 0, 0);
  for (int v = 0; v < 4; v++)
    for (int far = 0; far < 2; far++) {
      TreeJob t = {v, far};
      char name[32];
      snprintf(name, sizeof name, "tree_%d%s", v, far ? "_far" : "");
      writeModel(name, far ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE, v, buildTree, &t, NULL, 0, 0);
    }
  writeModel("shell", SCENE3D_MODEL_SHELL, 0, buildShell, NULL, NULL, 0, 0);
  for (int k = 0; k < 8; k++) {
    Burst b = {k};
    char name[32];
    snprintf(name, sizeof name, "explosion_%d", k);
    writeModel(name, SCENE3D_MODEL_EXPLOSION, k, buildBurst, &b, NULL, 0, 0);
  }
  writeModel("bird", SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST, buildBird, NULL, NULL, 0, 0);
  makeGround();
  snprintf(path, sizeof path, "%s/skin.ini", argv[1]);
  f = fopen(path, "w");
  if (!f) { perror(path); return 1; }
  fputs(kIni, f);
  fputs("\n; the ground drawn in the classic tiles' own mixed colours: each\n"
        "; image is a pattern under its brightest colour (written by the generator)\n", f);
  fputs(gKeys, f);
  fclose(f);
  printf(gFailures ? "%d PROBLEMS\n" : "all files pass the size and tree rules\n", gFailures);
  return gFailures ? 1 : 0;
}
