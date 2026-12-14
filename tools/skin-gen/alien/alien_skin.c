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

/* alien_skin.c: writes the "alien" 3D skin for WinBolo's 3D view.
 *
 *   alien_skin <skin folder>
 *
 * writes <skin folder>/skin.ini and <skin folder>/3d/: every model a skin
 * can replace (but tank_boat.glb, which the game puts together from
 * tank.glb and boat.glb), the ground images, and the [Scene3d] colours and
 * fixed points. Every model is read back after it is written and held to
 * the game's size rule, and the trees to their triangle and cover limits,
 * so a file the game would refuse is reported here first.
 *
 * Space: one unit is one map square, y up, the model faces north (-z) and
 * east is +x. Built with the repo's mesh and glTF code (see build_skin.sh). */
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

#if defined(_WIN32)
/* For WINBOLO_BUILD_SKINS on MSVC: mkdir there takes no mode
   (direct.h), and windows.h, which the headers above can pull in, makes
   far and near into macros. */
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#undef far
#undef near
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
/* The part words of the vertices added (alien_world.c): gVW[i] is the
 * index of vertex i's word in gWords, -1 for none, while gVWOn. */
static int32_t *gVW;
static uint32_t gVWCap;
static int gVWOn;
static int gWord = -1;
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
  if (gVWOn) {
    if (M->vertCount >= gVWCap) {
      gVWCap = gVWCap ? gVWCap * 2 : 4096;
      gVW = realloc(gVW, gVWCap * sizeof(int32_t));
    }
    gVW[M->vertCount] = gWord;
  }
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
/* The tank: the logo's dome                                           */
/* ------------------------------------------------------------------ */

/* Image layout, 512 square:
 *   dome            u 0..0.75, v 0..0.5   (turn across, polar angle down;
 *                                          north at u 0.375)
 *   seam band       u 0..0.75, v 0.52..0.555, white: the team colour
 *   grey metal      u 0..0.5,  v 0.59..0.99
 *   wheel face      u 0.5..0.75, v 0.75..1
 *   white           u 0.6..0.7, v 0.6..0.7
 *   track links     u 0.78..1, v 0..1 = one loop of gLinks links */
#define TANK_IMG 512
static Img gTankImg;
static int gLinks;

static const float kDomeY = 0.13f, kDomeR[3] = {0.305f, 0.30f, 0.375f};
static const float kBandT0 = 43.0f * DEG, kBandT1 = 52.0f * DEG;
static const float kGunY = 0.24f;

static void paintTank(void) {
  Img *im = &gTankImg;
  const int N = TANK_IMG;
  /* Dome. */
  for (int y = 0; y < N / 2; y++) {
    for (int x = 0; x < (N * 3) / 4; x++) {
      float az = ((float)x / (N * 0.75f) - 0.5f) * 2 * PI; /* 0 = north */
      float th = (float)y / (N / 2) * (PI / 2);
      float g = 247 - 10 * fbm(x, y, 384, 4, 3, 3) - 18 * smooth01(70 * DEG, 90 * DEG, th);
      float r = g, gg = g, b = g + 3;
      /* Panel seams: meridians every 45 degrees but not down the front, and
         two rings. */
      float adeg = az / DEG;
      float off = fmodf(adeg + 360.0f + 22.5f, 45.0f);
      float wid = 1.6f / fmaxf(sinf(th), 0.25f);
      if (th > 14 * DEG && (off < wid * 0.6f || off > 45 - wid * 0.6f) && fabsf(adeg) > 30) { r = gg = b = 168; }
      if (fabsf(th - 14 * DEG) < 0.9f * DEG) { r = gg = b = 170; }
      if (fabsf(th - 74 * DEG) < 0.9f * DEG && fabsf(adeg) > 16) { r = gg = b = 176; }
      /* A hatch on top. */
      if (th < 9 * DEG && th > 7.5f * DEG) { r = gg = b = 150; }
      /* The visor: a dark glass slit across the front over the seam. */
      if (fabsf(adeg) < 38 && th > 30 * DEG && th < 39 * DEG) {
        float e = smooth01(38, 33, fabsf(adeg));
        float k = (th - 30 * DEG) / (9 * DEG);
        r = mixf(g, 26 + 20 * k, e);
        gg = mixf(g, 44 + 60 * (1 - k) * (fabsf(th - 32 * DEG) < 1.2f * DEG), e);
        b = mixf(g, 62 + 60 * (1 - k) * (fabsf(th - 32 * DEG) < 1.2f * DEG), e);
        if (fabsf(th - 32 * DEG) < 1.0f * DEG && fabsf(adeg) < 30) { r = 120; gg = 235; b = 255; }
      }
      /* Rivets along the seams. */
      if (th > 20 * DEG && fabsf(adeg) > 30) {
        float ra = fmodf(adeg + 360.0f + 22.5f - 2.5f, 45.0f);
        float tt = fmodf(th / DEG, 8.0f);
        if (ra < 1.4f && tt > 3.5f && tt < 5.0f) { r = gg = b = 200; }
      }
      /* Two vent grilles at the back, low. */
      if (fabsf(fabsf(adeg) - 180) < 30 && fabsf(fabsf(adeg) - 180) > 8 && th > 66 * DEG && th < 80 * DEG) {
        int slot = (int)((th / DEG - 66) / 2.0f);
        r = gg = b = (slot % 2) ? 70 : 120;
      }
      /* A pale forward chevron on the crown, so the dome shows its front
         from straight above. */
      {
        float px = sinf(th) * sinf(az), pz = -sinf(th) * cosf(az); /* on a unit disc */
        float cx = fabsf(px), zz = pz + 0.05f;
        float d = fabsf(zz - (-0.16f + cx * 0.9f));
        if (cx < 0.17f && d < 0.035f && th < 28 * DEG) { r = 210; gg = 214; b = 222; }
      }
      iset(im, x, y, r, gg, b, 255);
    }
  }
  /* Seam band: white with faint joints. */
  for (int y = (int)(0.515f * N); y < (int)(0.56f * N); y++) {
    for (int x = 0; x < (N * 3) / 4; x++) {
      float g = 255;
      if (x % 32 < 2) g = 205;
      float k = ((float)y / N - 0.515f) / 0.045f;
      g -= 30 * (k < 0.12f || k > 0.88f);
      iset(im, x, y, g, g, g, 255);
    }
  }
  /* Grey metal. */
  for (int y = (int)(0.585f * N); y < N; y++) {
    for (int x = 0; x < N / 2; x++) {
      float g = 150 + 22 * fbm(x * 4, y, 1024, 8, 2, 9) - 6;
      if (x < 6 || x > N / 2 - 7) g = 95;
      if (x > 118 && x < 124) g = 110;
      if ((x % 64 > 26 && x % 64 < 32) && (y % 40) > 14 && (y % 40) < 20) g = 200;
      iset(im, x, y, g, g, g + 4, 255);
    }
  }
  /* A wheel face: tyre, rim and the logo's rings round a hub. */
  for (int y = (int)(0.75f * N); y < N; y++) {
    for (int x = N / 2; x < (N * 3) / 4; x++) {
      float cx = N * 0.625f, cy = N * 0.875f;
      float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (N * 0.125f);
      float g;
      if (d > 0.93f) g = 58;
      else if (d > 0.80f) g = 74 + 20 * (d > 0.86f);
      else if (d > 0.70f) g = 150;
      else if (d > 0.52f) g = 112 + 40 * (fmodf(d * 20, 2) > 1);
      else if (d > 0.22f) g = 128;
      else g = 190;
      float a = atan2f(y - cy, x - cx);
      if (d > 0.3f && d < 0.5f && fmodf(a / (2 * PI) * 5 + 5, 1.0f) < 0.12f) g = 70;
      iset(im, x, y, g, g, g + 2, 255);
    }
  }
  /* White. */
  irect(im, (int)(0.58f * N), (int)(0.58f * N), (int)(0.72f * N), (int)(0.72f * N), 255, 255, 255);
  /* Track links: gLinks over the whole height. */
  for (int y = 0; y < N; y++) {
    float f = fmodf((float)y * gLinks / N, 1.0f);
    for (int x = (int)(0.78f * N); x < N; x++) {
      float across = ((float)x / N - 0.78f) / 0.22f;
      float g = 92;
      if (f < 0.14f) g = 26;                     /* the gap between links */
      else if (f > 0.42f && f < 0.62f) g = 150;  /* the cleat */
      if (across < 0.08f || across > 0.92f) g *= 0.75f;
      if (fabsf(across - 0.5f) < 0.06f && f > 0.2f && f < 0.9f) g = 60; /* guide horn */
      iset(im, x, y, g, g, g + 6, 255);
    }
  }
}

static void domeUv(float t, float a, float uv[2]) {
  /* turn a is -pi..pi with north at 0 */
  uv[0] = clampf(0.375f + 0.75f * a / (2 * PI), 0.001f, 0.749f);
  uv[1] = clampf(0.5f * t / (PI / 2), 0.001f, 0.499f);
}
static void bandUv(float t, float a, float uv[2]) {
  uv[0] = clampf(0.375f + 0.75f * a / (2 * PI), 0.001f, 0.749f);
  uv[1] = 0.52f + 0.032f * (t - kBandT0) / (kBandT1 - kBandT0);
}
static void strapUv(float t, float a, float uv[2]) {
  uv[0] = 0.02f + (a + 0.2f) / 0.4f * 0.46f;
  uv[1] = 0.6f + 0.38f * (t - kBandT1) / (PI / 2 - kBandT1);
}

/* A track quad whose corners carry how far round the loop they are. */
static void trackQuad(const float p0[3], const float p1[3], const float p2[3], const float p3[3], const float inside[3],
                      float a, float b, float ua, float ub) {
  float n[3];
  faceNormal(p0, p1, p2, n);
  float to[3] = {p0[0] - inside[0], p0[1] - inside[1], p0[2] - inside[2]};
  if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
  float va = a * 12.0f / gLinks, vb = b * 12.0f / gLinks;
  MAT = SCENE3D_MATERIAL_TRACK;
  CARRY = a;
  uint32_t i0 = vtx(p0[0], p0[1], p0[2], n[0], n[1], n[2], ua, va);
  CARRY = b;
  uint32_t i1 = vtx(p1[0], p1[1], p1[2], n[0], n[1], n[2], ua, vb);
  uint32_t i2 = vtx(p2[0], p2[1], p2[2], n[0], n[1], n[2], ub, vb);
  CARRY = a;
  uint32_t i3 = vtx(p3[0], p3[1], p3[2], n[0], n[1], n[2], ub, va);
  triOut(i0, i1, i2);
  triOut(i0, i2, i3);
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
}

/* The loop of a track seen from the side, (z, y), from the front of the
 * bottom run back along the ground and forward over the top. */
#define LOOP_ARC 6
static int trackLoop(float (*out)[2]) {
  const float zf = -0.285f, zb = 0.285f, rr = 0.082f, yc = 0.082f;
  int n = 0;
  out[n][0] = zf; out[n][1] = 0; n++;
  /* back along the bottom, up round the back */
  for (int i = 0; i <= LOOP_ARC; i++) {
    float a = -PI / 2 + PI * i / LOOP_ARC; /* -90 (bottom) .. 90 (top) */
    out[n][0] = zb + rr * cosf(a);
    out[n][1] = yc + rr * sinf(a);
    n++;
  }
  for (int i = 0; i < LOOP_ARC; i++) {
    float a = PI / 2 + PI * i / LOOP_ARC; /* 90 (top) .. 270 (bottom) */
    out[n][0] = zf + rr * cosf(a);
    out[n][1] = yc + rr * sinf(a);
    n++;
  }
  /* the last point (bottom of the front) is out[0] again */
  return n;
}

static float gLoopAt[40];
static int gLoopN;
static float gLoop[40][2];

static void setupLoop(void) {
  gLoopN = trackLoop(gLoop);
  float round = 0;
  for (int i = 0; i < gLoopN; i++) {
    int j = (i + 1) % gLoopN;
    float dz = gLoop[j][0] - gLoop[i][0], dy = gLoop[j][1] - gLoop[i][1];
    gLoopAt[i] = round;
    round += sqrtf(dz * dz + dy * dy);
  }
  gLinks = (int)floorf(round * 12.0f + 0.5f);
  float fit = (float)gLinks / (round * 12.0f);
  for (int i = 0; i < gLoopN; i++) gLoopAt[i] *= fit;
  gLoopAt[gLoopN] = round * fit;
}

static void addTrack(float side, float lift) {
  const float inner = side * 0.165f, outer = side * 0.300f;
  float midZ = 0, midY = 0.082f + lift;
  float inside[3] = {(inner + outer) / 2, midY, midZ};
  const float keep = 0.74f;
  for (int i = 0; i < gLoopN; i++) {
    int j = (i + 1) % gLoopN;
    float p0[3] = {inner, gLoop[i][1] + lift, gLoop[i][0]}, p1[3] = {inner, gLoop[j][1] + lift, gLoop[j][0]};
    float p2[3] = {outer, gLoop[j][1] + lift, gLoop[j][0]}, p3[3] = {outer, gLoop[i][1] + lift, gLoop[i][0]};
    trackQuad(p0, p1, p2, p3, inside, gLoopAt[i], gLoopAt[i + 1], 0.79f, 0.99f);
    /* the links seen edge on, round the outer side */
    float q0[3] = {outer, midY + (gLoop[i][1] + lift - midY) * keep, midZ + (gLoop[i][0] - midZ) * (1 - (1 - keep) * 0.25f)};
    float q1[3] = {outer, midY + (gLoop[j][1] + lift - midY) * keep, midZ + (gLoop[j][0] - midZ) * (1 - (1 - keep) * 0.25f)};
    float away[3] = {inner, midY, midZ};
    trackQuad(p3, p2, q1, q0, away, gLoopAt[i], gLoopAt[i + 1], 0.80f, 0.86f);
    /* the dark plate inside */
    col(40, 40, 46);
    float hub[3] = {outer, midY, midZ};
    triAway(hub, q0, q1, away);
    col(255, 255, 255);
  }
}

static void wheel(float side, float z, float y, float r) {
  const int S = 14;
  float x0 = side * 0.288f, x1 = side * 0.318f;
  float a[3] = {x0, y, z}, b[3] = {x1, y, z};
  col(70, 70, 76);
  gTubeUv = NULL;
  tube(a, b, r, r, S, 0, 0);
  /* the face, laid with the wheel image */
  col(255, 255, 255);
  uint32_t mid = vtx(x1, y, z, side, 0, 0, 0.625f, 0.875f);
  uint32_t ring = M->vertCount;
  for (int i = 0; i <= S; i++) {
    float an = 2 * PI * i / S;
    vtx(x1, y + r * sinf(an), z + r * cosf(an), side, 0, 0, 0.625f + 0.12f * cosf(an) * side, 0.875f - 0.12f * sinf(an));
  }
  for (int i = 0; i < S; i++) triOut(mid, ring + i, ring + i + 1);
}

static bool buildTank(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  float lift = ctx ? *(float *)ctx : 0.0f;
  (void)out;
  /* Tracks and their four road wheels a side. */
  for (int s = -1; s <= 1; s += 2) {
    addTrack((float)s, lift);
    for (int w = 0; w < 4; w++) wheel((float)s, -0.255f + 0.17f * w, 0.078f + lift, 0.07f);
  }
  /* The dome: above the seam, the seam (a groove in the team colour), below
     it. */
  col(255, 255, 255);
  Ell top = {{0, kDomeY + lift, 0}, {kDomeR[0], kDomeR[1], kDomeR[2]}, 0, kBandT0, -PI, PI, 1, 0, domeUv};
  ell(top, 48, 10);
  Ell low = top;
  low.t0 = kBandT1;
  low.t1 = PI / 2;
  ell(low, 48, 8);
  teamCol(team, 0, 0);
  Ell band = top;
  band.t0 = kBandT0;
  band.t1 = kBandT1;
  band.inflate = 0.975f;
  band.uv = bandUv;
  ell(band, 48, 2);
  /* The groove's two steps, in shadow. */
  col(70, 72, 80);
  for (int e = 0; e < 2; e++) {
    float t = e ? kBandT1 : kBandT0;
    uint32_t base = M->vertCount;
    for (int i = 0; i <= 48; i++) {
      float a = -PI + 2 * PI * i / 48, p[3], n[3], q[3];
      Ell ee = top;
      ellAt(&ee, t, a, p, n);
      ee.inflate = 0.975f;
      ellAt(&ee, t, a, q, n);
      float ny = e ? -1.0f : 1.0f;
      vtx(p[0], p[1], p[2], 0, ny, 0, NOUV, NOUV);
      vtx(q[0], q[1], q[2], 0, ny, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 48; i++) {
      uint32_t a = base + i * 2;
      triOut(a, a + 1, a + 3);
      triOut(a, a + 3, a + 2);
    }
  }
  /* The underside, dark. */
  col(52, 52, 60);
  {
    uint32_t mid = vtx(0, kDomeY + lift, 0, 0, -1, 0, NOUV, NOUV);
    uint32_t ring = M->vertCount;
    for (int i = 0; i <= 48; i++) {
      float a = 2 * PI * i / 48;
      vtx(kDomeR[0] * sinf(a), kDomeY + lift, -kDomeR[2] * cosf(a), 0, -1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 48; i++) triOut(mid, ring + i, ring + i + 1);
  }
  /* The strap down the front, from the seam to the rim. */
  col(255, 255, 255);
  Ell strap = top;
  strap.t0 = kBandT1;
  strap.t1 = PI / 2;
  strap.a0 = -0.2f;
  strap.a1 = 0.2f;
  strap.inflate = 1.018f;
  strap.uv = strapUv;
  ell(strap, 4, 8);
  /* The gun: a ball mount on the strap, a short barrel and a muzzle ring. */
  float gt = acosf((kGunY - kDomeY) / kDomeR[1]);
  float gz = -kDomeR[2] * sinf(gt);
  col(150, 152, 158);
  {
    Ell ball = {{0, kGunY + lift, gz + 0.012f}, {0.058f, 0.058f, 0.058f}, 0, PI, -PI, PI, 1, 0, NULL};
    ell(ball, 14, 8);
  }
  uint32_t first = M->vertCount;
  {
    static const float uvB[4] = {0.05f, 0.6f, 0.45f, 0.98f};
    gTubeUv = uvB;
    col(176, 178, 184);
    float a[3] = {0, kGunY + lift, gz}, b[3] = {0, kGunY + lift, -0.50f};
    tube(a, b, 0.027f, 0.025f, 10, 0, 0);
    col(130, 132, 138);
    float c[3] = {0, kGunY + lift, -0.475f}, d[3] = {0, kGunY + lift, -0.535f};
    tube(c, d, 0.036f, 0.036f, 10, 0, 1);
    gTubeUv = NULL;
    col(20, 20, 24);
    float e[3] = {0, kGunY + lift, -0.5355f}, f[3] = {0, kGunY + lift, -0.536f};
    tube(e, f, 0.02f, 0.02f, 8, 0, 1);
  }
  setMat(first, SCENE3D_MATERIAL_GUN, 1.0f);
  /* Two exhaust vents low at the back and an aerial mount. */
  col(64, 64, 70);
  for (int s = -1; s <= 1; s += 2) {
    float a[3] = {s * 0.09f, 0.20f + lift, 0.33f}, b[3] = {s * 0.09f, 0.20f + lift, 0.375f};
    tube(a, b, 0.024f, 0.021f, 8, 0, 1);
  }
  col(120, 122, 130);
  tubeY(-0.12f, 0.15f, 0.345f + lift, 0.39f + lift, 0.022f, 0.016f, 8, 2);
  /* Two lime lamps either side of the strap. */
  col(170, 255, 90);
  first = M->vertCount;
  for (int s = -1; s <= 1; s += 2) {
    float t = 76 * DEG, a = s * 26 * DEG, p[3], n[3];
    ellAt(&top, t, a, p, n);
    sphere(p[0], p[1], p[2], 0.018f, 0.018f, 0.018f, 8, 5);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  return true;
}

/* ------------------------------------------------------------------ */
/* The boat: a hover saucer                                            */
/* ------------------------------------------------------------------ */

/* Teardrop outline radius at turn a (0 north): long at the bow. */
static float saucerR(float a, float k) {
  float c = cosf(a);
  float rz = c > 0 ? 0.66f : 0.55f; /* bow north */
  float rx = 0.48f;
  float x = sinf(a) / rx, z = c / rz;
  return k / sqrtf(x * x + z * z);
}

typedef struct SaucerPart { float y0, y1, k0, k1; int up; } SaucerPart;
static void saucerSurf(void *ctx, float s, float t, float p[3], float n[3], float uv[2]) {
  SaucerPart *sp = ctx;
  float a = -PI + 2 * PI * s;
  float r = saucerR(a, mixf(sp->k0, sp->k1, t));
  float y = mixf(sp->y0, sp->y1, t);
  p[0] = r * sinf(a);
  p[1] = y;
  p[2] = -r * cosf(a);
  float dr = sp->k1 - sp->k0, dy = sp->y1 - sp->y0;
  /* outward and up by the slope of the band */
  n[0] = sinf(a) * dy;
  n[2] = -cosf(a) * dy;
  n[1] = -dr * 0.45f;
  if (fabsf(dy) < 1e-4f) { n[0] = 0; n[2] = 0; n[1] = sp->up ? 1 : -1; }
  (void)uv;
}
static void saucerBand(float y0, float y1, float k0, float k1, int up) {
  SaucerPart sp = {y0, y1, k0, k1, up};
  grid(40, 1, saucerSurf, &sp);
}

static bool buildBoat(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  /* The hull under the water, a rim that glows, and a pale deck. */
  col(70, 74, 92);
  saucerBand(-0.06f, -0.005f, 0.70f, 0.97f, 0);
  col(150, 156, 176);
  saucerBand(-0.005f, 0.03f, 0.97f, 1.0f, 0);
  uint32_t first = M->vertCount;
  col(90, 255, 200);
  saucerBand(0.03f, 0.05f, 1.0f, 0.985f, 0);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  col(196, 200, 214);
  saucerBand(0.05f, 0.10f, 0.985f, 0.90f, 0);
  /* the deck: a ring and a darker landing disc inside */
  col(218, 222, 234);
  saucerBand(0.10f, 0.10f, 0.90f, 0.70f, 1);
  col(120, 126, 150);
  saucerBand(0.10f, 0.10f, 0.70f, 0.0f, 1);
  col(70, 74, 92);
  saucerBand(-0.06f, -0.06f, 0.70f, 0.0f, 0);
  /* Two thruster pods at the stern, glowing behind. */
  for (int s = -1; s <= 1; s += 2) {
    col(150, 156, 176);
    float a[3] = {s * 0.20f, 0.075f, 0.38f}, b[3] = {s * 0.20f, 0.075f, 0.545f};
    tube(a, b, 0.045f, 0.04f, 10, 1, 0);
    first = M->vertCount;
    col(110, 240, 255);
    float c[3] = {s * 0.20f, 0.075f, 0.545f}, d[3] = {s * 0.20f, 0.075f, 0.56f};
    tube(c, d, 0.032f, 0.026f, 10, 0, 1);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  }
  /* A pointer light at the bow. */
  first = M->vertCount;
  col(255, 120, 230);
  sphere(0, 0.105f, -0.57f, 0.025f, 0.02f, 0.035f, 8, 5);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  return true;
}

/* ------------------------------------------------------------------ */
/* The builder: a little green man                                     */
/* ------------------------------------------------------------------ */

static void limb(const float a[3], const float b[3], float r0, float r1) {
  gTubeUv = NULL;
  tube(a, b, r0, r1, 7, 0, 0);
  /* round the joints */
  sphere(a[0], a[1], a[2], r0, r0, r0, 7, 4);
  sphere(b[0], b[1], b[2], r1, r1, r1, 7, 4);
}

typedef struct Pose { int pose; int chute; } Pose;

static void greenMan(const uint8_t team[4], int pose) {
  const int walkA = pose == SCENE3D_BUILDER_WALK_A, walkB = pose == SCENE3D_BUILDER_WALK_B;
  const int workA = pose == SCENE3D_BUILDER_WORK_A, workB = pose == SCENE3D_BUILDER_WORK_B;
  const float skin[3] = {150, 228, 80};
  /* Legs and feet: the suit's dark shade. */
  for (int s = -1; s <= 1; s += 2) {
    float step = 0, lift = 0;
    if (walkA || walkB) {
      int ahead = walkA == (s < 0);
      step = ahead ? -0.034f : 0.030f;
      lift = ahead ? 0.016f : 0;
    }
    if (workA || workB) step = s < 0 ? -0.02f : 0.018f; /* braced */
    float hip[3] = {s * 0.022f, 0.088f, 0.0f}, foot[3] = {s * 0.026f, 0.022f + lift, step};
    teamCol(team, 2, 35);
    limb(hip, foot, 0.019f, 0.016f);
    col(40, 40, 52);
    box(s * 0.026f - 0.018f, lift, step - 0.03f, s * 0.026f + 0.018f, 0.02f + lift, step + 0.02f);
  }
  /* The body: a short suit in the team colour, a belt, and a backpack with a
     light. */
  teamCol(team, 0, 0);
  sphere(0, 0.135f, 0, 0.046f, 0.054f, 0.036f, 12, 7);
  teamCol(team, 2, 45);
  {
    float a[3] = {0, 0.104f, 0}, b[3] = {0, 0.114f, 0};
    tube(a, b, 0.043f, 0.044f, 12, 0, 0);
  }
  teamCol(team, 1, 40);
  box(-0.032f, 0.105f, 0.026f, 0.032f, 0.175f, 0.062f);
  uint32_t first = M->vertCount;
  col(170, 255, 90);
  sphere(0, 0.162f, 0.064f, 0.012f, 0.012f, 0.006f, 8, 4);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* Arms: sleeves in the team colour, green hands. */
  for (int s = -1; s <= 1; s += 2) {
    float sh[3] = {s * 0.048f, 0.168f, 0}, hand[3];
    if (workA) { hand[0] = s * 0.022f; hand[1] = 0.262f; hand[2] = -0.088f; }
    else if (workB) { hand[0] = s * 0.020f; hand[1] = 0.112f; hand[2] = -0.098f; }
    else if (walkA || walkB) {
      int ahead = walkA == (s > 0);
      hand[0] = s * 0.066f; hand[1] = 0.104f; hand[2] = ahead ? -0.040f : 0.036f;
    } else { hand[0] = s * 0.07f; hand[1] = 0.098f; hand[2] = -0.004f; }
    teamCol(team, 0, 0);
    limb(sh, hand, 0.014f, 0.011f);
    col((int)skin[0], (int)skin[1], (int)skin[2]);
    sphere(hand[0], hand[1], hand[2], 0.016f, 0.016f, 0.016f, 8, 5);
  }
  /* At work: a tool, a rod with a glowing head, up and then striking down. */
  if (workA || workB) {
    float h[3] = {0, workA ? 0.262f : 0.112f, workA ? -0.09f : -0.10f};
    float tip[3];
    if (workA) { tip[0] = 0; tip[1] = 0.37f; tip[2] = -0.13f; }
    else { tip[0] = 0; tip[1] = 0.045f; tip[2] = -0.150f; }
    col(110, 112, 130);
    float tail[3] = {h[0] - (tip[0] - h[0]) * 0.25f, h[1] - (tip[1] - h[1]) * 0.25f, h[2] - (tip[2] - h[2]) * 0.25f};
    gTubeUv = NULL;
    tube(tail, tip, 0.008f, 0.008f, 6, 1, 1);
    first = M->vertCount;
    col(120, 255, 240);
    sphere(tip[0], tip[1], tip[2], 0.022f, 0.022f, 0.022f, 8, 5);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  }
  /* The head: big, green, with two large dark eyes and two antennae. */
  float hy = 0.248f + (workB ? -0.01f : 0), hz = workB ? -0.012f : 0;
  col((int)skin[0], (int)skin[1], (int)skin[2]);
  sphere(0, hy, hz, 0.070f, 0.074f, 0.064f, 16, 10);
  col(150, 228, 80);
  sphere(0, hy - 0.06f, hz - 0.004f, 0.026f, 0.03f, 0.024f, 8, 5); /* chin and neck */
  col(14, 14, 22);
  for (int s = -1; s <= 1; s += 2) {
    uint32_t e0 = M->vertCount;
    sphere(0, 0, 0, 0.026f, 0.017f, 0.012f, 10, 6);
    float R1[9], R2[9], piv[3] = {0, 0, 0};
    rotAxis(R1, 0, 0, 1, -s * 0.5f); /* slanted */
    xform(e0, R1, piv, 0, 0, 0);
    rotAxis(R2, 0, 1, 0, -s * 0.48f);
    xform(e0, R2, piv, s * 0.03f, hy + 0.006f, hz - 0.054f);
  }
  /* glints */
  first = M->vertCount;
  col(255, 255, 255);
  for (int s = -1; s <= 1; s += 2) sphere(s * 0.024f, hy + 0.014f, hz - 0.066f, 0.004f, 0.004f, 0.003f, 6, 3);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  col(120, 200, 70);
  for (int s = -1; s <= 1; s += 2) {
    float a[3] = {s * 0.022f, hy + 0.06f, hz + 0.01f}, b[3] = {s * 0.052f, hy + 0.125f, hz + 0.02f};
    gTubeUv = NULL;
    tube(a, b, 0.006f, 0.004f, 5, 0, 0);
    first = M->vertCount;
    col(255, 120, 230);
    sphere(b[0], b[1], b[2], 0.013f, 0.013f, 0.013f, 8, 5);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
    col(120, 200, 70);
  }
}

/* The little flying saucer the builder rides down on (BuilderLanding=Hover):
 * a pale ceramic hull, lens-shaped, with a glowing rim band in the skin's
 * cyan and a ring of magenta and lime running lights, a glass dome on top
 * with a beacon, and under its belly a lit emitter and a soft beam of light
 * reaching down to his feet, in which he stands. Its belly is SAUCER_Y over
 * his feet: when he reaches the ground the craft is hovering just over his
 * head. With nobody aboard (builder_lander.glb, the craft rising away) the
 * beam is fainter. A stripe round the upper hull is in the team colour and
 * the collar under the dome in its dark shade, as his suit and belt are, so
 * the empty craft still shows whose it is. */
#define SAUCER_Y   0.42f /* the rim's height over the builder's feet */
#define SAUCER_R   0.235f
static void saucer(const uint8_t team[4], int aboard) {
  uint32_t first;
  const float y = SAUCER_Y;
  /* The hull: an upper shell of pale ceramic with a stripe in the team
     colour round it, and a darker, flatter belly. */
  col(226, 228, 242);
  {
    Ell top = {{0, y, 0}, {SAUCER_R, 0.062f, SAUCER_R}, 0, 0.75f, -PI, PI, 1, 0, NULL};
    ell(top, 28, 3);
  }
  teamCol(team, 0, 0);
  {
    Ell stripe = {{0, y, 0}, {SAUCER_R, 0.062f, SAUCER_R}, 0.75f, 1.05f, -PI, PI, 1, 0, NULL};
    ell(stripe, 28, 2);
  }
  col(226, 228, 242);
  {
    Ell rim = {{0, y, 0}, {SAUCER_R, 0.062f, SAUCER_R}, 1.05f, PI / 2, -PI, PI, 1, 0, NULL};
    ell(rim, 28, 2);
  }
  col(150, 152, 182);
  {
    Ell bot = {{0, y, 0}, {SAUCER_R, 0.040f, SAUCER_R}, PI / 2, PI, -PI, PI, 1, 0, NULL};
    ell(bot, 28, 4);
  }
  /* A raised collar under the dome, in the team colour's dark shade. */
  teamCol(team, 2, 45);
  tubeY(0, 0, y + 0.040f, y + 0.058f, 0.118f, 0.100f, 20, 0);
  /* The glowing rim band. */
  first = M->vertCount;
  col(90, 255, 220);
  {
    float a[3] = {0, y - 0.008f, 0}, b[3] = {0, y + 0.008f, 0};
    tube(a, b, SAUCER_R + 0.006f, SAUCER_R + 0.006f, 28, 0, 0);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* Running lights round the rim, magenta and lime by turns. */
  first = M->vertCount;
  for (int i = 0; i < 10; i++) {
    float an = (float)i * 2 * PI / 10;
    if (i & 1) col(170, 255, 90);
    else col(255, 80, 210);
    sphere((SAUCER_R - 0.03f) * sinf(an), y - 0.026f, -(SAUCER_R - 0.03f) * cosf(an), 0.016f, 0.010f, 0.016f,
           8, 4);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* The glass dome, see-through and faintly lit, and the beacon on it. */
  first = M->vertCount;
  {
    Ell dome = {{0, y + 0.054f, 0}, {0.098f, 0.085f, 0.098f}, 0, PI / 2, -PI, PI, 1, 0, NULL};
    C[0] = 150; C[1] = 236; C[2] = 255; C[3] = 120;
    ell(dome, 20, 6);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  first = M->vertCount;
  col(255, 120, 230);
  sphere(0, y + 0.150f, 0, 0.022f, 0.022f, 0.022f, 8, 5);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  col(180, 182, 206);
  tubeY(0, 0, y + 0.13f, y + 0.142f, 0.006f, 0.006f, 6, 0);
  /* The emitter under the belly. */
  first = M->vertCount;
  col(140, 255, 210);
  sphere(0, y - 0.040f, 0, 0.062f, 0.016f, 0.062f, 14, 4);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* The beam: a soft cone of light down to his feet, open at both ends. */
  first = M->vertCount;
  C[0] = 120; C[1] = 255; C[2] = 220; C[3] = aboard ? 70 : 40;
  {
    float a[3] = {0, y - 0.045f, 0}, b[3] = {0, 0.0f, 0};
    gTubeUv = NULL;
    tube(a, b, 0.060f, 0.135f, 20, 0, 0);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* A faint ring of light on the ground where the beam ends. */
  first = M->vertCount;
  C[0] = 150; C[1] = 255; C[2] = 230; C[3] = aboard ? 110 : 60;
  {
    float a[3] = {0, 0.004f, 0}, b[3] = {0, 0.010f, 0};
    tube(a, b, 0.140f, 0.140f, 20, 0, 0);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
}

static bool buildBuilder(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  Pose *p = ctx;
  (void)out;
  /* chute: 0 on foot, 1 riding his saucer, 2 the saucer with nobody on it. */
  if (p->chute != 2) greenMan(team, p->chute ? SCENE3D_BUILDER_STAND : p->pose);
  if (p->chute) saucer(team, p->chute == 1);
  return true;
}

/* ------------------------------------------------------------------ */
/* The pillbox: a pod on a platform that breaks open as it is hurt     */
/* ------------------------------------------------------------------ */

typedef struct PillStage {
  int stage;
  float tilt[8];   /* how far each petal has fallen outward, radians; <0 gone */
  float scorch;
  int core;        /* 0 whole, 1 cracked, 2 shattered */
  int flat;        /* the last stage: stumps low */
} PillStage;

static float gScorch;
static void scorchFrom(uint32_t first, int seed) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    Scene3dVertex *v = &M->verts[i];
    float n = pnoise(v->pos[0] * 18 + 50, v->pos[2] * 18 + v->pos[1] * 13 + 50, 4096, seed);
    float k = 1.0f - gScorch * clampf(0.2f + 1.4f * n, 0, 1) * 0.8f;
    for (int c = 0; c < 3; c++) v->rgba[c] = (uint8_t)(v->rgba[c] * k);
  }
}

static const float kPodY = 0.06f, kPodR = 0.32f, kPodH = 0.44f;

static void petal(const uint8_t team[4], int k, float tilt, int stump, float stumpT) {
  float a0 = -PI + k * PI / 4, a1 = a0 + PI / 4, am = (a0 + a1) / 2;
  float t0 = stump ? stumpT : 0.0f;
  uint32_t first = M->vertCount;
  col(236, 238, 244);
  Ell outer = {{0, kPodY, 0}, {kPodR, kPodH, kPodR}, t0, PI / 2, a0 + 0.012f, a1 - 0.012f, 1, 0, NULL};
  ell(outer, 4, stump ? 2 : 7);
  col(58, 56, 70);
  Ell inner = outer;
  inner.inflate = 0.93f;
  inner.inside = 1;
  ell(inner, 4, stump ? 2 : 7);
  /* the petal's edges, so its thickness shows where it is broken */
  col(150, 150, 165);
  for (int e = 0; e < 2; e++) {
    float a = e ? a1 - 0.012f : a0 + 0.012f;
    uint32_t base = M->vertCount;
    float sd = e ? 1.0f : -1.0f;
    for (int j = 0; j <= 4; j++) {
      float t = mixf(t0, PI / 2, j / 4.0f), p[3], n[3], q[3];
      ellAt(&outer, t, a, p, n);
      Ell in2 = outer;
      in2.inflate = 0.93f;
      ellAt(&in2, t, a, q, n);
      float nn[3] = {cosf(a) * sd, 0, sinf(a) * sd};
      vtx(p[0], p[1], p[2], nn[0], nn[1], nn[2], NOUV, NOUV);
      vtx(q[0], q[1], q[2], nn[0], nn[1], nn[2], NOUV, NOUV);
    }
    for (int j = 0; j < 4; j++) {
      uint32_t b = base + j * 2;
      triOut(b, b + 1, b + 3);
      triOut(b, b + 3, b + 2);
    }
  }
  if (stump && t0 > 0.01f) {
    /* the broken top edge */
    uint32_t base = M->vertCount;
    for (int i = 0; i <= 4; i++) {
      float a = mixf(a0 + 0.012f, a1 - 0.012f, i / 4.0f), p[3], n[3], q[3];
      ellAt(&outer, t0, a, p, n);
      Ell in2 = outer;
      in2.inflate = 0.93f;
      ellAt(&in2, t0, a, q, n);
      p[1] += 0.012f * (i % 2); /* jagged */
      vtx(p[0], p[1], p[2], 0, 1, 0, NOUV, NOUV);
      vtx(q[0], q[1], q[2], 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 4; i++) {
      uint32_t b = base + i * 2;
      triOut(b, b + 1, b + 3);
      triOut(b, b + 3, b + 2);
    }
  }
  scorchFrom(first, k * 7 + 3);
  if (!stump) {
    /* a gun port glowing in the owner's colour */
    uint32_t f2 = M->vertCount;
    float p[3], n[3];
    ellAt(&outer, 62 * DEG, am, p, n);
    teamCol(team, 2, 45);
    sphere(0, 0, 0, 0.045f, 0.022f, 0.012f, 10, 5);
    float R[9], piv[3] = {0, 0, 0};
    rotAxis(R, 0, 1, 0, -am);
    xform(f2, R, piv, p[0] * 0.995f, p[1], p[2] * 0.995f);
    setMat(f2, SCENE3D_MATERIAL_GLOW, 0);
  }
  if (tilt != 0) {
    /* fall outward about the hinge at the foot */
    float R[9];
    float hx = kPodR * sinf(am), hz = -kPodR * cosf(am);
    rotAxis(R, cosf(am), 0, sinf(am), tilt);
    float piv[3] = {hx, kPodY, hz};
    xform(first, R, piv, 0, 0, 0);
  }
}

static bool buildPill(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  PillStage *ps = ctx;
  (void)out;
  gScorch = ps->scorch;
  /* The platform: a low drum with the owner's ring on top and lights. */
  col(120, 124, 140);
  tubeY(0, 0, 0, kPodY, 0.445f, 0.43f, 32, 0);
  teamCol(team, 0, 0);
  {
    uint32_t base = M->vertCount;
    for (int i = 0; i <= 32; i++) {
      float a = 2 * PI * i / 32;
      vtx(0.43f * sinf(a), kPodY, -0.43f * cosf(a), 0, 1, 0, NOUV, NOUV);
      vtx(0.335f * sinf(a), kPodY, -0.335f * cosf(a), 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 32; i++) {
      uint32_t b = base + i * 2;
      triOut(b, b + 1, b + 3);
      triOut(b, b + 3, b + 2);
    }
  }
  col(46, 46, 58);
  {
    uint32_t mid = vtx(0, kPodY, 0, 0, 1, 0, NOUV, NOUV), ring = M->vertCount;
    for (int i = 0; i <= 32; i++) {
      float a = 2 * PI * i / 32;
      vtx(0.335f * sinf(a), kPodY, -0.335f * cosf(a), 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 32; i++) triOut(mid, ring + i, ring + i + 1);
  }
  uint32_t first = M->vertCount;
  teamCol(team, 2, 45);
  for (int i = 0; i < 8; i++) {
    float a = PI / 8 + i * PI / 4;
    if (ps->stage >= 12 && i % 2) continue; /* lights going out */
    sphere(0.40f * sinf(a), kPodY + 0.004f, -0.40f * cosf(a), 0.026f, 0.014f, 0.026f, 8, 4);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* The core inside: seen once the petals open. */
  if (ps->core == 0) {
    col(70, 70, 86);
    sphere(0, 0.22f, 0, 0.17f, 0.17f, 0.17f, 16, 8);
    first = M->vertCount;
    col(255, 90, 200);
    tubeY(0, 0, 0.21f, 0.235f, 0.172f, 0.172f, 16, 0);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  } else if (ps->core == 1) {
    col(56, 54, 66);
    sphere(0.02f, 0.17f, 0.01f, 0.15f, 0.12f, 0.14f, 12, 6);
    first = M->vertCount;
    col(255, 70, 140);
    sphere(0.02f, 0.19f, 0.01f, 0.09f, 0.07f, 0.085f, 10, 5);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  } else {
    /* shattered: low shards */
    col(50, 48, 60);
    float in[3] = {0, 0.0f, 0};
    for (int i = 0; i < 6; i++) {
      float a = i * 1.05f + 0.3f, r = 0.12f + 0.05f * (i % 3);
      float c[3] = {r * sinf(a), kPodY, -r * cosf(a)};
      float p1[3] = {c[0] + 0.06f * cosf(a), kPodY, c[2] + 0.06f * sinf(a)};
      float p2[3] = {c[0] * 0.8f, kPodY + 0.06f + 0.02f * (i % 2), c[2] * 0.8f};
      triAway(c, p1, p2, in);
      triAway(c, p2, p1, in);
    }
    first = M->vertCount;
    col(255, 70, 140);
    sphere(0.03f, kPodY + 0.01f, 0.02f, 0.05f, 0.025f, 0.05f, 8, 4);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  }
  /* The eight petals of the shell. */
  for (int k = 0; k < 8; k++) {
    if (ps->tilt[k] < 0) petal(team, k, 0, 1, ps->flat ? 80 * DEG : 66 * DEG);
    else petal(team, k, ps->tilt[k], 0, 0);
  }
  /* A sensor lens on top while the shell is whole. */
  if (ps->stage == 0) {
    first = M->vertCount;
    teamCol(team, 2, 45);
    sphere(0, kPodY + kPodH + 0.005f, 0, 0.05f, 0.025f, 0.05f, 12, 5);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  }
  if (ps->flat) {
    /* scattered pieces of shell on the platform */
    col(200, 200, 210);
    float in[3] = {0, -1, 0};
    for (int i = 0; i < 7; i++) {
      float a = i * 0.9f + 0.4f, r = 0.30f + 0.04f * (i % 3);
      float c[3] = {r * sinf(a), kPodY + 0.005f, -r * cosf(a)};
      float p1[3] = {c[0] + 0.07f * cosf(a + 1), kPodY + 0.03f, c[2] + 0.07f * sinf(a + 1)};
      float p2[3] = {c[0] + 0.05f * cosf(a - 1), kPodY + 0.012f, c[2] + 0.05f * sinf(a - 1)};
      triAway(c, p1, p2, in);
    }
    gScorch = 0.7f;
    scorchFrom(M->vertCount - 21, 99);
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The base: a landing pad                                             */
/* ------------------------------------------------------------------ */

static bool buildBase(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  /* The pad: an octagon with a rim, the owner's ring and four landing
     marks. */
  float oct[8][2];
  for (int i = 0; i < 8; i++) {
    float a = PI / 8 + i * PI / 4;
    oct[i][0] = 0.47f * sinf(a); oct[i][1] = -0.47f * cosf(a);
  }
  col(96, 100, 120);
  prismY((const float (*)[2])oct, 8, 0.0f, 0.035f, 0.94f, 0);
  col(176, 180, 198);
  {
    uint32_t mid = vtx(0, 0.035f, 0, 0, 1, 0, NOUV, NOUV), ring = M->vertCount;
    for (int i = 0; i <= 8; i++) {
      float a = PI / 8 + i * PI / 4;
      vtx(0.442f * sinf(a), 0.035f, -0.442f * cosf(a), 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 8; i++) triOut(mid, ring + i, ring + i + 1);
  }
  teamCol(team, 0, 0);
  {
    uint32_t base = M->vertCount;
    for (int i = 0; i <= 32; i++) {
      float a = 2 * PI * i / 32;
      vtx(0.33f * sinf(a), 0.037f, -0.33f * cosf(a), 0, 1, 0, NOUV, NOUV);
      vtx(0.27f * sinf(a), 0.037f, -0.27f * cosf(a), 0, 1, 0, NOUV, NOUV);
    }
    for (int i = 0; i < 32; i++) {
      uint32_t b = base + i * 2;
      triOut(b, b + 1, b + 3);
      triOut(b, b + 3, b + 2);
    }
  }
  col(60, 62, 76);
  for (int i = 0; i < 4; i++) {
    /* chevrons pointing in to the middle */
    float a = i * PI / 2;
    float ca = cosf(a), sa = sinf(a);
    float pts[3][2] = {{0.0f, -0.22f}, {0.05f, -0.14f}, {-0.05f, -0.14f}};
    float p[3][3];
    for (int k = 0; k < 3; k++) {
      p[k][0] = pts[k][0] * ca - pts[k][1] * sa;
      p[k][2] = pts[k][0] * sa + pts[k][1] * ca;
      p[k][1] = 0.038f;
    }
    float below[3] = {0, -1, 0};
    triAway(p[0], p[1], p[2], below);
  }
  /* Four pylons at the corners, tipped with lights in the owner's
     colour. */
  for (int i = 0; i < 4; i++) {
    float x = (i & 1) ? 0.33f : -0.33f, z = (i & 2) ? 0.33f : -0.33f;
    float sq[4][2] = {{x - 0.05f, z - 0.05f}, {x + 0.05f, z - 0.05f}, {x + 0.05f, z + 0.05f}, {x - 0.05f, z + 0.05f}};
    col(200, 204, 220);
    prismY((const float (*)[2])sq, 4, 0.035f, 0.42f, 0.45f, 1);
    teamCol(team, 2, 20);
    float band[4][2] = {{x - 0.04f, z - 0.04f}, {x + 0.04f, z - 0.04f}, {x + 0.04f, z + 0.04f}, {x - 0.04f, z + 0.04f}};
    prismY((const float (*)[2])band, 4, 0.20f, 0.26f, 0.85f, 0);
    uint32_t first = M->vertCount;
    teamCol(team, 2, 50);
    float lo[3] = {x, 0.42f, z}, hi[3] = {x, 0.52f, z};
    tube(lo, hi, 0.035f, 0.0f, 4, 0, 0);
    float lo2[3] = {x, 0.40f, z};
    tube(lo2, lo, 0.0f, 0.035f, 4, 0, 0);
    setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  }
  /* The flag's stand-in: a mast with a pennant of light in the owner's
     colour and a beacon over it. */
  col(210, 214, 230);
  tubeY(0, 0, 0.035f, 0.10f, 0.07f, 0.05f, 12, 2);
  tubeY(0, 0, 0.10f, 0.80f, 0.016f, 0.011f, 8, 2);
  uint32_t first = M->vertCount;
  teamCol(team, 0, 0);
  {
    /* the pennant: a long narrow cloth from the mast, both faces */
    const int S = 6;
    uint32_t base = M->vertCount;
    for (int i = 0; i <= S; i++) {
      float f = (float)i / S;
      float x = 0.012f + f * 0.30f, top = 0.77f, bot = 0.77f - 0.15f * (1 - f * 0.8f);
      vtx(x, top, 0, 0, 0, -1, NOUV, NOUV);
      vtx(x, bot, 0, 0, 0, -1, NOUV, NOUV);
    }
    for (int i = 0; i < S; i++) {
      uint32_t b = base + i * 2;
      triOut(b, b + 1, b + 3);
      triOut(b, b + 3, b + 2);
    }
    base = M->vertCount;
    for (int i = 0; i <= S; i++) {
      float f = (float)i / S;
      float x = 0.012f + f * 0.30f, top = 0.77f, bot = 0.77f - 0.15f * (1 - f * 0.8f);
      vtx(x, top, 0, 0, 0, 1, NOUV, NOUV);
      vtx(x, bot, 0, 0, 0, 1, NOUV, NOUV);
    }
    for (int i = 0; i < S; i++) {
      uint32_t b = base + i * 2;
      triOut(b, b + 1, b + 3);
      triOut(b, b + 3, b + 2);
    }
    /* the cloth carries how far each point is from the pole */
    for (uint32_t i = first; i < M->vertCount; i++) {
      M->verts[i].tag[0] = SCENE3D_MATERIAL_CLOTH;
      M->verts[i].tag[1] = M->verts[i].pos[0];
    }
  }
  first = M->vertCount;
  teamCol(team, 2, 50);
  {
    float a[3] = {0, 0.80f, 0}, b[3] = {0, 0.88f, 0}, c[3] = {0, 0.97f, 0};
    tube(a, b, 0.0f, 0.06f, 6, 0, 0);
    tube(b, c, 0.06f, 0.0f, 6, 0, 0);
  }
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  return true;
}

/* ------------------------------------------------------------------ */
/* The mine: a glowing orb in a ring of spikes                         */
/* ------------------------------------------------------------------ */

/* Under it, the sign every other skin's mine has: a bold yellow cross nearly
 * a square across, flat on the ground, dark edged so that it shows on any
 * ground and unlit so that no shade dulls it, the built-in mine's cross to
 * the size and colour. From high up, where the mine is a few pixels, the
 * cross is what is seen. */
static void mineCross(void) {
  uint32_t first = M->vertCount;
  for (int i = 0; i < 4; i++) {
    int edge = i < 2;
    float dx = (i & 1) ? 0.70711f : -0.70711f, dz = 0.70711f;
    float reach = edge ? 0.45f : 0.42f, half = edge ? 0.085f : 0.052f;
    float y = edge ? 0.010f : 0.016f;
    float ax = dx * reach, az = dz * reach, nx = dz * half, nz = -dx * half;
    float p0[3] = {-ax - nx, y, -az - nz}, p1[3] = {-ax + nx, y, -az + nz};
    float p2[3] = {ax + nx, y, az + nz}, p3[3] = {ax - nx, y, az - nz};
    float up[3] = {0, 1, 0};
    if (edge) col(34, 28, 8);
    else col(255, 226, 40);
    quadN(p0, p1, p2, p3, up, NULL);
  }
  setMat(first, SCENE3D_MATERIAL_UNLIT, 0);
}

static bool buildMine(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  mineCross();
  col(60, 60, 74);
  tubeY(0, 0, 0, 0.03f, 0.13f, 0.115f, 16, 2);
  col(140, 144, 160);
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4 + PI / 8;
    float d[2] = {sinf(a), -cosf(a)}, s[2] = {cosf(a), sinf(a)};
    float base0[3] = {d[0] * 0.10f + s[0] * 0.03f, 0.008f, d[1] * 0.10f + s[1] * 0.03f};
    float base1[3] = {d[0] * 0.10f - s[0] * 0.03f, 0.008f, d[1] * 0.10f - s[1] * 0.03f};
    float topp[3] = {d[0] * 0.11f, 0.04f, d[1] * 0.11f};
    float tip[3] = {d[0] * 0.205f, 0.012f, d[1] * 0.205f};
    float in[3] = {0, 0.0f, 0};
    float under[3] = {d[0] * 0.12f, -1, d[1] * 0.12f};
    triAway(base0, topp, tip, in);
    triAway(base1, tip, topp, in);
    triAway(base0, tip, base1, under);
  }
  uint32_t first = M->vertCount;
  col(255, 80, 210);
  sphere(0, 0.055f, 0, 0.058f, 0.05f, 0.058f, 14, 8);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  first = M->vertCount;
  col(170, 255, 90);
  tubeY(0, 0, 0.028f, 0.036f, 0.095f, 0.095f, 16, 0);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  return true;
}

/* ------------------------------------------------------------------ */
/* The wreck: the dome broken open                                     */
/* ------------------------------------------------------------------ */

static bool buildWreck(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  gScorch = 0.5f;
  /* A track lying flat, the other one twisted off to the east. */
  col(46, 46, 52);
  box(-0.30f, 0, -0.30f, -0.17f, 0.12f, 0.30f);
  {
    uint32_t f = M->vertCount;
    box(-0.07f, 0, -0.30f, 0.06f, 0.10f, 0.26f);
    float R[9], piv[3] = {0, 0, 0};
    rotAxis(R, 0, 1, 0, 0.5f);
    xform(f, R, piv, 0.40f, 0, 0.02f);
  }
  col(80, 80, 88);
  for (int w = 0; w < 4; w++) {
    float a[3] = {-0.31f, 0.07f, -0.24f + 0.16f * w}, b[3] = {-0.29f, 0.07f, -0.24f + 0.16f * w};
    tube(a, b, 0.062f, 0.062f, 10, 1, 0);
  }
  /* The dome in three shards: the back half lying on the hull, a piece
     fallen east, the crown tipped over. */
  for (int part = 0; part < 3; part++) {
    uint32_t first = M->vertCount;
    float a0, a1, t0, t1;
    if (part == 0) { a0 = 0.9f; a1 = 2 * PI - 0.9f; t0 = 0.5f; t1 = PI / 2; }
    else if (part == 1) { a0 = 0.1f; a1 = 0.9f; t0 = 0.4f; t1 = PI / 2; }
    else { a0 = -PI; a1 = PI; t0 = 0; t1 = 0.45f; }
    col(215, 215, 220);
    Ell o = {{0, 0.10f, 0}, {kDomeR[0], 0.26f, kDomeR[2]}, t0, t1, a0, a1, 1, 0, NULL};
    ell(o, part == 2 ? 16 : 12, 5);
    col(30, 28, 34);
    Ell in = o;
    in.inflate = 0.94f;
    in.inside = 1;
    ell(in, part == 2 ? 16 : 12, 5);
    if (part == 0) {
      /* the seam, burnt black */
      col(40, 40, 40);
      Ell b = o;
      b.t0 = kBandT0;
      b.t1 = kBandT1;
      b.inflate = 1.006f;
      ell(b, 12, 1);
    }
    scorchFrom(first, part * 11 + 5);
    float R[9], piv[3] = {0, 0.10f, 0};
    if (part == 1) {
      rotAxis(R, 0, 0, 1, -1.1f);
      xform(first, R, piv, 0.40f, -0.08f, -0.05f);
    } else if (part == 2) {
      rotAxis(R, 1, 0, 0.3f, 1.05f);
      xform(first, R, piv, 0.30f, 0.0f, 0.24f);
    } else {
      rotAxis(R, 1, 0, 0, 0.15f);
      xform(first, R, piv, -0.04f, -0.02f, 0);
    }
    float low = 1e9f;
    for (uint32_t i = first; i < M->vertCount; i++) low = fminf(low, M->verts[i].pos[1]);
    for (uint32_t i = first; i < M->vertCount; i++) M->verts[i].pos[1] -= low + 0.01f;
  }
  /* The gun, bent down into the ground at the front. */
  col(110, 112, 118);
  {
    float a[3] = {-0.02f, 0.20f, -0.30f}, b[3] = {-0.10f, 0.02f, -0.48f};
    tube(a, b, 0.028f, 0.026f, 8, 1, 1);
  }
  /* Smouldering in the middle. */
  uint32_t first = M->vertCount;
  col(255, 70, 160);
  sphere(-0.02f, 0.12f, 0.0f, 0.07f, 0.03f, 0.07f, 8, 4);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  return true;
}

/* ------------------------------------------------------------------ */
/* Trees: giant mushrooms and crystals                                 */
/* ------------------------------------------------------------------ */

/* Image: 256 square, 4 x 4 cells of 64. */
#define TREE_IMG 256
static Img gTreeImg;
static void cellUvOf(int cx, int cy, float fu, float fv, float uv[2]) {
  const float m = 3.0f / TREE_IMG, c = 0.25f;
  uv[0] = cx * c + m + clampf(fu, 0, 1) * (c - 2 * m);
  uv[1] = cy * c + m + clampf(fv, 0, 1) * (c - 2 * m);
}

static void paintTrees(void) {
  Img *im = &gTreeImg;
  for (int y = 0; y < TREE_IMG; y++) {
    for (int x = 0; x < TREE_IMG; x++) {
      int cx = x / 64, cy = y / 64;
      float u = (x % 64 + 0.5f) / 64.0f, v = (y % 64 + 0.5f) / 64.0f;
      float dx = u - 0.5f, dy = v - 0.5f, r = sqrtf(dx * dx + dy * dy) * 2;
      float R = 255, G = 255, B = 255;
      float n = fbm(x, y, TREE_IMG, 8, 3, 21);
      if (cy == 0 && cx < 2) {
        /* cap tops, seen from above: teal or orange with pale spots */
        float base[2][3] = {{40, 178, 168}, {170, 214, 60}};
        float rim[2][3] = {{20, 96, 110}, {70, 130, 40}};
        float k = smooth01(0.4f, 1.0f, r);
        R = mixf(base[cx][0], rim[cx][0], k);
        G = mixf(base[cx][1], rim[cx][1], k);
        B = mixf(base[cx][2], rim[cx][2], k);
        R *= 0.9f + 0.2f * n; G *= 0.9f + 0.2f * n; B *= 0.9f + 0.2f * n;
        static const float spots[7][3] = {{0, 0, 0.11f}, {0.22f, 0.08f, 0.07f}, {-0.2f, 0.12f, 0.08f},
                                          {0.05f, -0.24f, 0.07f}, {-0.1f, 0.3f, 0.06f}, {0.3f, -0.2f, 0.06f},
                                          {-0.3f, -0.15f, 0.065f}};
        for (int s = 0; s < 7; s++) {
          float ex = dx - spots[s][0] * (cx ? -1 : 1), ey = dy - spots[s][1];
          if (sqrtf(ex * ex + ey * ey) < spots[s][2]) {
            R = cx ? 250 : 230; G = cx ? 255 : 255; B = cx ? 200 : 200;
          }
        }
      } else if (cy == 0 && cx == 2) {
        /* gills: pale with lines running out from the middle */
        float a = atan2f(dy, dx);
        float line = fabsf(sinf(a * 24));
        float g = 225 - 70 * (line < 0.25f) * smooth01(0.15f, 0.3f, r);
        R = g * 0.96f; G = g * 0.92f; B = g;
        if (r < 0.2f) { R = 200; G = 190; B = 210; }
      } else if (cy == 0 && cx == 3) {
        /* stalk: cream, with fine lines up it and a ring */
        float g = 232 - 30 * n - 25 * (fmodf(u * 12, 1) < 0.12f);
        R = g; G = g * 0.97f; B = g * 0.86f;
        if (fabsf(v - 0.25f) < 0.04f) { R = 200; G = 170; B = 210; }
      } else if (cy == 1 && cx < 2) {
        /* crystal facets: light at the tip, deep at the foot, a bright
           edge */
        float top[2][3] = {{200, 250, 255}, {255, 240, 170}};
        float bot[2][3] = {{30, 130, 210}, {210, 110, 20}};
        R = mixf(top[cx][0], bot[cx][0], v);
        G = mixf(top[cx][1], bot[cx][1], v);
        B = mixf(top[cx][2], bot[cx][2], v);
        float e = fminf(u, 1 - u);
        if (e < 0.07f) { R = mixf(R, 255, 0.7f); G = mixf(G, 255, 0.7f); B = mixf(B, 255, 0.7f); }
        if (fabsf(u - 0.35f - 0.2f * v) < 0.03f) { R = mixf(R, 255, 0.5f); G = mixf(G, 255, 0.5f); B = mixf(B, 255, 0.5f); }
      } else if (cy == 1 && cx == 2) {
        /* rock: dark violet grey with specks */
        float g = 70 + 40 * n;
        R = g * 0.95f; G = g * 0.85f; B = g * 1.1f;
        if (hashf(x, y, 5) > 0.97f) { R = 160; G = 230; B = 255; }
      }
      iset(im, x, y, R, G, B, 255);
    }
  }
}

static float swayOf(float y, float amount) {
  float up = clampf((y - 0.08f) / 0.72f, 0, 1);
  return amount * up * sqrtf(up);
}

typedef struct Cap { float y, r, h, droop; int cell; } Cap;

/* A mushroom cap: a dome, its rim curling under, and the gills. Textured:
 * top from above, gills from below. */
static void mushroomCap(float cx, float cz, Cap c, int sides, int rings, int gills) {
  uint32_t base = M->vertCount;
  for (int j = 0; j <= rings; j++) {
    float t = (float)j / rings * (PI / 2 + c.droop);
    for (int i = 0; i <= sides; i++) {
      float a = 2 * PI * i / sides;
      float st = sinf(t), ct = cosf(t);
      float x = cx + c.r * st * sinf(a), z = cz - c.r * st * cosf(a), y = c.y + c.h * ct;
      float uv[2];
      cellUvOf(c.cell, 0, 0.5f + 0.5f * (x - cx) / c.r, 0.5f + 0.5f * (z - cz) / c.r, uv);
      vtx(x, y, z, st * sinf(a) / c.r, ct / c.h, -st * cosf(a) / c.r, uv[0], uv[1]);
    }
  }
  for (int j = 0; j < rings; j++)
    for (int i = 0; i < sides; i++) {
      uint32_t a = base + j * (sides + 1) + i, b = a + 1, cc = a + sides + 1, d = cc + 1;
      triOut(a, b, d);
      triOut(a, d, cc);
    }
  if (gills) {
    float t = PI / 2 + c.droop, yb = c.y + c.h * cosf(t), rb = c.r * sinf(t);
    float uvm[2];
    cellUvOf(2, 0, 0.5f, 0.5f, uvm);
    uint32_t mid = vtx(cx, yb + 0.03f, cz, 0, -1, 0, uvm[0], uvm[1]), ring = M->vertCount;
    for (int i = 0; i <= sides; i++) {
      float a = 2 * PI * i / sides, uv[2];
      cellUvOf(2, 0, 0.5f + 0.5f * sinf(a), 0.5f - 0.5f * cosf(a), uv);
      vtx(cx + rb * sinf(a), yb, cz - rb * cosf(a), 0, -1, 0, uv[0], uv[1]);
    }
    for (int i = 0; i < sides; i++) triOut(mid, ring + i, ring + i + 1);
  }
}

static void stalk(float cx, float cz, float y0, float y1, float r0, float r1, float lean, int sides) {
  uint32_t base = M->vertCount;
  for (int j = 0; j <= 1; j++) {
    float y = j ? y1 : y0, r = j ? r1 : r0, off = j ? lean : 0;
    for (int i = 0; i <= sides; i++) {
      float a = 2 * PI * i / sides, uv[2];
      cellUvOf(3, 0, (float)i / sides, 1 - j, uv);
      vtx(cx + off + r * sinf(a), y, cz - r * cosf(a), sinf(a), (r0 - r1) / (y1 - y0), -cosf(a), uv[0], uv[1]);
    }
  }
  for (int i = 0; i < sides; i++) {
    uint32_t a = base + i, b = a + 1, c = a + sides + 1, d = c + 1;
    triOut(a, b, d);
    triOut(a, d, c);
  }
}

/* One crystal: a faceted prism with a pointed tip, standing from (x, y0, z)
 * leaning by (lx, lz) per unit of height. Flat facets, each laid with the
 * crystal cell. */
static float gTipK = 1.8f;
static void crystal(float x, float y0, float z, float h, float r, float lx, float lz, int sides, float turn, int cell,
                    int base) {
  float tipH = r * gTipK;
  float top[3] = {x + lx * h, y0 + h, z + lz * h};
  float apex[3] = {x + lx * (h + tipH), y0 + h + tipH, z + lz * (h + tipH)};
  float axis[3] = {lx * h, h, lz * h};
  float mid[3] = {x + axis[0] / 2, y0 + h / 2, z + axis[2] / 2};
  for (int i = 0; i < sides; i++) {
    float a0 = turn + 2 * PI * i / sides, a1 = turn + 2 * PI * (i + 1) / sides;
    float b0[3] = {x + r * sinf(a0), y0, z - r * cosf(a0)}, b1[3] = {x + r * sinf(a1), y0, z - r * cosf(a1)};
    float t0[3] = {top[0] + r * sinf(a0), top[1], top[2] - r * cosf(a0)};
    float t1[3] = {top[0] + r * sinf(a1), top[1], top[2] - r * cosf(a1)};
    float n[3];
    faceNormal(b0, b1, t1, n);
    float to[3] = {b0[0] - mid[0], b0[1] - mid[1], b0[2] - mid[2]};
    if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
    float uv[4][2];
    cellUvOf(cell, 1, 0, 1, uv[0]);
    cellUvOf(cell, 1, 1, 1, uv[1]);
    cellUvOf(cell, 1, 1, 0.35f, uv[2]);
    cellUvOf(cell, 1, 0, 0.35f, uv[3]);
    quadN(b0, b1, t1, t0, n, (const float (*)[2])uv);
    /* the tip facet */
    float tn[3];
    faceNormal(t0, t1, apex, tn);
    float to2[3] = {t0[0] - top[0], t0[1] - top[1] + 0.001f, t0[2] - top[2]};
    if (tn[0] * to2[0] + tn[1] * to2[1] + tn[2] * to2[2] < 0) { tn[0] = -tn[0]; tn[1] = -tn[1]; tn[2] = -tn[2]; }
    float ua[2], ub[2], uc[2];
    cellUvOf(cell, 1, 0, 0.35f, ua);
    cellUvOf(cell, 1, 1, 0.35f, ub);
    cellUvOf(cell, 1, 0.5f, 0, uc);
    uint32_t i0 = vtx(t0[0], t0[1], t0[2], tn[0], tn[1], tn[2], ua[0], ua[1]);
    uint32_t i1 = vtx(t1[0], t1[1], t1[2], tn[0], tn[1], tn[2], ub[0], ub[1]);
    uint32_t i2 = vtx(apex[0], apex[1], apex[2], tn[0], tn[1], tn[2], uc[0], uc[1]);
    triOut(i0, i1, i2);
    if (base) {
      /* a bottom, for a crystal that floats in a far crown */
      float bn[3] = {0, -1, 0};
      float c0[3] = {x, y0, z};
      float uv0[2];
      cellUvOf(cell, 1, 0.5f, 1, uv0);
      uint32_t j0 = vtx(c0[0], c0[1], c0[2], bn[0], bn[1], bn[2], uv0[0], uv0[1]);
      uint32_t j1 = vtx(b0[0], b0[1], b0[2], bn[0], bn[1], bn[2], uv0[0], uv0[1]);
      uint32_t j2 = vtx(b1[0], b1[1], b1[2], bn[0], bn[1], bn[2], uv0[0], uv0[1]);
      triOut(j0, j1, j2);
    }
  }
}

/* Rock under a crystal cluster: a low faceted mound, textured. */
static void rockMound(float r, float h, int sides) {
  float in[3] = {0, 0, 0};
  for (int i = 0; i < sides; i++) {
    float a0 = 2 * PI * i / sides, a1 = 2 * PI * (i + 1) / sides;
    float k0 = 1 + 0.12f * sinf(i * 2.3f), k1 = 1 + 0.12f * sinf((i + 1) * 2.3f);
    float b0[3] = {r * k0 * sinf(a0), 0, -r * k0 * cosf(a0)}, b1[3] = {r * k1 * sinf(a1), 0, -r * k1 * cosf(a1)};
    float t0[3] = {b0[0] * 0.55f, h, b0[2] * 0.55f}, t1[3] = {b1[0] * 0.55f, h, b1[2] * 0.55f};
    float top[3] = {0, h * 1.15f, 0};
    float uv[2];
    cellUvOf(2, 1, 0.3f + 0.4f * hashf(i, 0, 3), 0.5f, uv);
    uint32_t first = M->vertCount;
    triAway(b0, b1, t1, in);
    triAway(b0, t1, t0, in);
    triAway(t0, t1, top, in);
    for (uint32_t k = first; k < M->vertCount; k++) {
      float u2[2];
      cellUvOf(2, 1, 0.5f + M->verts[k].pos[0], 0.5f + M->verts[k].pos[2] + M->verts[k].pos[1], u2);
      M->verts[k].uv[0] = u2[0];
      M->verts[k].uv[1] = u2[1];
    }
  }
}

typedef struct TreeJob { int variant; int far; } TreeJob;

static void tagTree(int far, float swayAmount) {
  for (uint32_t i = 0; i < M->vertCount; i++) {
    M->verts[i].tag[0] = far ? SCENE3D_MATERIAL_LEAVES_FAR : SCENE3D_MATERIAL_LEAVES;
    M->verts[i].tag[1] = swayOf(M->verts[i].pos[1], swayAmount);
  }
}

static bool buildTree(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  TreeJob *t = ctx;
  (void)out; (void)team;
  col(255, 255, 255);
  switch (t->variant) {
    case 0: /* a tall teal mushroom, a small one at its foot */
      if (!t->far) {
        stalk(0, 0, 0, 0.62f, 0.065f, 0.045f, 0.02f, 6);
        Cap c = {0.56f, 0.285f, 0.20f, 0.18f, 0};
        mushroomCap(0.02f, 0, c, 8, 3, 1);
        stalk(0.14f, 0.12f, 0, 0.18f, 0.03f, 0.022f, 0.02f, 5);
        Cap s = {0.16f, 0.095f, 0.06f, 0.2f, 0};
        mushroomCap(0.16f, 0.12f, s, 6, 2, 0);
      } else {
        Cap c = {0.54f, 0.29f, 0.21f, 0.15f, 0};
        mushroomCap(0.02f, 0, c, 6, 2, 1);
      }
      tagTree(t->far, 0.5f);
      break;
    case 2: /* a broad, low lime mushroom, leaning, with a second cap */
      if (!t->far) {
        stalk(0, 0, 0, 0.47f, 0.085f, 0.06f, -0.02f, 6);
        Cap c = {0.42f, 0.32f, 0.17f, 0.25f, 1};
        mushroomCap(-0.02f, 0, c, 8, 3, 1);
        stalk(0.16f, -0.12f, 0, 0.26f, 0.04f, 0.03f, 0.04f, 5);
        Cap s = {0.25f, 0.13f, 0.07f, 0.2f, 1};
        mushroomCap(0.2f, -0.12f, s, 6, 2, 0);
      } else {
        Cap c = {0.42f, 0.29f, 0.17f, 0.22f, 1};
        mushroomCap(-0.02f, 0, c, 6, 2, 1);
      }
      tagTree(t->far, 0.4f);
      break;
    case 1: /* a cluster of ice-blue crystals on a rock */
      if (!t->far) {
        rockMound(0.24f, 0.08f, 5);
        crystal(0.0f, 0.04f, 0.0f, 0.62f, 0.075f, 0.02f, -0.03f, 5, 0.2f, 0, 0);
        crystal(0.10f, 0.03f, 0.06f, 0.30f, 0.055f, 0.35f, 0.25f, 4, 0.5f, 0, 0);
        crystal(-0.11f, 0.03f, 0.05f, 0.36f, 0.06f, -0.38f, 0.18f, 4, 0.1f, 0, 0);
        crystal(0.02f, 0.03f, -0.11f, 0.26f, 0.05f, 0.1f, -0.45f, 4, 0.3f, 0, 0);
        crystal(-0.06f, 0.03f, -0.04f, 0.18f, 0.045f, -0.5f, -0.3f, 4, 0.0f, 0, 0);
      } else {
        gTipK = 0.9f;
        crystal(0.0f, 0.32f, 0.0f, 0.30f, 0.2f, 0.0f, -0.02f, 6, 0.0f, 0, 1);
        gTipK = 1.8f;
      }
      tagTree(t->far, 0.0f);
      break;
    default: /* a tall amber spire with two shards */
      if (!t->far) {
        rockMound(0.25f, 0.07f, 5);
        crystal(0.0f, 0.03f, 0.0f, 0.66f, 0.07f, -0.01f, 0.02f, 5, 0.0f, 1, 0);
        crystal(0.08f, 0.03f, -0.04f, 0.34f, 0.05f, 0.3f, -0.15f, 4, 0.4f, 1, 0);
        crystal(-0.08f, 0.03f, 0.04f, 0.28f, 0.05f, -0.3f, 0.2f, 4, 0.2f, 1, 0);
        crystal(0.03f, 0.03f, 0.09f, 0.20f, 0.04f, 0.15f, 0.45f, 4, 0.6f, 1, 0);
      } else {
        gTipK = 1.0f;
        crystal(0.0f, 0.30f, 0.0f, 0.32f, 0.20f, 0.0f, 0.0f, 6, 0.3f, 1, 1);
        gTipK = 1.8f;
      }
      tagTree(t->far, 0.0f);
      break;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The shell and the explosion                                         */
/* ------------------------------------------------------------------ */

#define FX_W 512
#define FX_H 256
static Img gFxImg;

static void fxPut(int x, int y, float r, float g, float b, float a) {
  iset(&gFxImg, x, y, r * 255, g * 255, b * 255, a * 255);
}

/* Cells of 128: (0,0) burst, (1,0) shock ring, (2,0) smoke, (3,0) shell
 * halo, (0,1) tail, (1,1) shard cut-out, (2,1) white. */
static void paintFx(void) {
  for (int y = 0; y < FX_H; y++) {
    for (int x = 0; x < FX_W; x++) {
      int cx = x / 128, cy = y / 128;
      float u = ((x % 128) + 0.5f) / 128.0f, v = ((y % 128) + 0.5f) / 128.0f;
      float dx = u - 0.5f, dy = v - 0.5f, r = sqrtf(dx * dx + dy * dy) * 2.0f;
      float ang = atan2f(dy, dx);
      if (cx == 0 && cy == 0) {
        /* an energy burst: white heart, lime, then violet tendrils */
        float wob = 0.85f + 0.15f * sinf(ang * 7 + 1) * sinf(ang * 3);
        float core = clampf(1.0f - r / wob, 0, 1);
        float tend = powf(fabsf(sinf(ang * 5 + r * 4)), 30.0f) * clampf(1.0f - r * 0.95f, 0, 1);
        float a = clampf(powf(core, 1.2f) * 1.2f + tend * 0.9f, 0, 1);
        /* dark, saturated colours: a glowing part is drawn several times
           brighter, so only the very heart may be near white */
        float heart = smooth01(0.55f, 0.9f, core);
        float body = smooth01(0.0f, 0.5f, core);
        float R = mixf(0.42f, 0.22f, body), G = mixf(0.06f, 0.62f, body), B = mixf(0.40f, 0.10f, body);
        R = mixf(R, 0.9f, heart); G = mixf(G, 1.0f, heart); B = mixf(B, 0.8f, heart);
        fxPut(x, y, R, G, B, a);
      } else if (cx == 1 && cy == 0) {
        /* a shock ring with arcs of lightning on it */
        float ring = expf(-powf((r - 0.74f) / 0.06f, 2.0f));
        float arcs = 0;
        for (int k = 0; k < 6; k++) {
          float ra = 0.74f + 0.08f * sinf(ang * 9 + k * 2.1f);
          float near = expf(-powf((r - ra) / 0.012f, 2)) * (fmodf(ang + PI + k, 2.0f) < 0.6f);
          arcs += near;
        }
        float a = clampf(ring * 0.9f + arcs, 0, 1) * (r < 1 ? 1 : 0);
        fxPut(x, y, 0.12f + 0.5f * arcs, 0.5f + 0.4f * arcs, 0.62f + 0.3f * arcs, a);
      } else if (cx == 2 && cy == 0) {
        /* a puff of violet smoke, lumpy */
        float lump = 0.8f + 0.12f * cosf(ang * 5) + 0.07f * cosf(ang * 11 + 1);
        float a = clampf((lump - r) / 0.4f, 0, 1);
        float shade = 0.7f + 0.3f * clampf(0.5f - dy, 0, 1);
        fxPut(x, y, 0.62f * shade, 0.50f * shade, 0.74f * shade, a * 0.95f);
      } else if (cx == 3 && cy == 0) {
        /* the shell's halo: a soft lime glow with a white heart */
        float a = clampf(powf(clampf(1 - r, 0, 1), 1.6f) * 1.4f, 0, 1);
        float h = clampf(1 - r * 2.2f, 0, 1);
        fxPut(x, y, 0.25f + 0.6f * h, 0.62f + 0.38f * h, 0.12f + 0.7f * h, a);
      } else if (cx == 0 && cy == 1) {
        /* the tail: lime at the shell, cyan and gone by the end */
        float along = clampf(1.0f - u, 0, 1);
        float across = expf(-powf(dy / (0.12f + 0.18f * (1 - along)), 2.0f));
        float twist = 0.85f + 0.15f * sinf(u * 40);
        fxPut(x, y, 0.2f * along + 0.05f, 0.62f, 0.25f + 0.45f * (1 - along), powf(along, 1.3f) * across * twist);
      } else if (cx == 1 && cy == 1) {
        /* a crystal shard, cut out */
        float star = 0.18f + 0.30f * powf(fabsf(cosf(ang * 3)), 8.0f);
        fxPut(x, y, 0.45f, 0.9f, 0.75f, r < star * 2.0f ? 1.0f : 0.0f);
      } else if (cx == 2 && cy == 1) {
        fxPut(x, y, 1, 1, 1, 1);
      } else {
        fxPut(x, y, 0, 0, 0, 0);
      }
    }
  }
}

static void fxCell(int cx, int cy, float uv[4][2]) {
  float mu = 4.0f / FX_W, mv = 4.0f / FX_H;
  float u0 = cx * 0.25f + mu, u1 = cx * 0.25f + 0.25f - mu, v0 = cy * 0.5f + mv, v1 = cy * 0.5f + 0.5f - mv;
  uv[0][0] = u0; uv[0][1] = v1;
  uv[1][0] = u1; uv[1][1] = v1;
  uv[2][0] = u1; uv[2][1] = v0;
  uv[3][0] = u0; uv[3][1] = v0;
}

/* A textured quad p0..p3 (counter-clockwise from its front), tagged with
 * material and what it carries, and its back too where twoSided. */
static void fxQuad(float p[4][3], int cx, int cy, float mat, float carry, int twoSided) {
  float uv[4][2], n[3];
  fxCell(cx, cy, uv);
  faceNormal(p[0], p[1], p[2], n);
  float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  for (int k = 0; k < 3; k++) n[k] /= l;
  MAT = mat;
  CARRY = carry;
  for (int s = 0; s < (twoSided ? 2 : 1); s++) {
    float sg = s ? -1.0f : 1.0f;
    uint32_t b = M->vertCount;
    for (int c = 0; c < 4; c++) vtx(p[c][0], p[c][1], p[c][2], n[0] * sg, n[1] * sg, n[2] * sg, uv[c][0], uv[c][1]);
    triOut(b, b + 1, b + 2);
    triOut(b, b + 2, b + 3);
  }
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
}

static void facingSq(float cyUp, float r, int cx, int cy, int glow) {
  float p[4][3] = {{-r, cyUp - r, 0}, {r, cyUp - r, 0}, {r, cyUp + r, 0}, {-r, cyUp + r, 0}};
  fxQuad(p, cx, cy, SCENE3D_MATERIAL_FACING, SCENE3D_IMAGE_ALPHA_BLEND + (glow ? SCENE3D_FACING_GLOW : 0), 0);
}

static bool buildShell(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  /* A glowing bolt, a halo that faces the eye, and a tail of two crossed
     see-through glowing planes. */
  col(200, 255, 150);
  uint32_t first = M->vertCount;
  sphere(0, 0, 0, 0.032f, 0.032f, 0.07f, 10, 6);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  col(255, 255, 255);
  facingSq(0.0f, 0.085f, 3, 0, 1);
  const float len = 1.25f, w = 0.075f;
  float up[4][3] = {{0, -w, 0.02f}, {0, -w, len}, {0, w, len}, {0, w, 0.02f}};
  float lv[4][3] = {{-w, 0, 0.02f}, {w, 0, 0.02f}, {w, 0, len}, {-w, 0, len}};
  col(220, 255, 200);
  uint32_t t0 = M->vertCount;
  fxQuad(up, 0, 1, SCENE3D_MATERIAL_GLOW, SCENE3D_IMAGE_ALPHA_BLEND, 1);
  fxQuad(lv, 0, 1, SCENE3D_MATERIAL_GLOW, SCENE3D_IMAGE_ALPHA_BLEND, 1);
  /* lay the tail's cell with u along the tail and v across it */
  for (uint32_t i = t0; i < M->vertCount; i++) {
    Scene3dVertex *v = &M->verts[i];
    float along = (v->pos[2] - 0.02f) / (len - 0.02f);
    float across = (v->pos[0] + v->pos[1]) / (2 * w) + 0.5f;
    v->uv[0] = 4.0f / FX_W + along * (0.25f - 8.0f / FX_W);
    v->uv[1] = 0.5f + 4.0f / FX_H + across * (0.5f - 8.0f / FX_H);
  }
  return true;
}

typedef struct Burst { int stage; } Burst;

static bool buildBurst(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  Burst *b = ctx;
  int k = b->stage;
  (void)out; (void)team;
  static const float kBurst[8] = {0.20f, 0.33f, 0.44f, 0.50f, 0.46f, 0.38f, 0.26f, 0.0f};
  static const int kBurstA[8] = {255, 255, 240, 210, 160, 110, 60, 0};
  static const float kRing[8] = {0.18f, 0.32f, 0.48f, 0.62f, 0.76f, 0.86f, 0.0f, 0.0f};
  static const int kRingA[8] = {220, 240, 230, 200, 150, 90, 0, 0};
  static const float kShard[8] = {0.12f, 0.2f, 0.26f, 0.28f, 0.0f, 0.0f, 0.0f, 0.0f};
  static const float kSmoke[8] = {0, 0, 0, 0, 0.26f, 0.32f, 0.38f, 0.36f};
  static const int kSmokeA[8] = {0, 0, 0, 0, 150, 190, 170, 110};
  if (kBurst[k] > 0) {
    uint8_t c[4] = {255, 255, 255, (uint8_t)kBurstA[k]};
    colA(c);
    float lift = fmaxf(kBurst[k] - 0.22f, 0.02f * k);
    facingSq(lift, kBurst[k], 0, 0, 1);
  }
  if (kRing[k] > 0) {
    uint8_t c[4] = {255, 255, 255, (uint8_t)kRingA[k]};
    colA(c);
    float y = -0.235f, r = kRing[k];
    float p[4][3] = {{-r, y, r}, {r, y, r}, {r, y, -r}, {-r, y, -r}};
    fxQuad(p, 1, 0, SCENE3D_MATERIAL_GLOW, SCENE3D_IMAGE_ALPHA_BLEND, 0);
  }
  if (kShard[k] > 0) {
    col(255, 255, 255);
    float r = kShard[k];
    float a[4][3] = {{-r, -r, 0}, {r, -r, 0}, {r, r, 0}, {-r, r, 0}};
    float bb[4][3] = {{0, -r, r}, {0, -r, -r}, {0, r, -r}, {0, r, r}};
    fxQuad(a, 1, 1, SCENE3D_MATERIAL_GLOW, SCENE3D_IMAGE_ALPHA_CUT + 0.5f, 1);
    fxQuad(bb, 1, 1, SCENE3D_MATERIAL_GLOW, SCENE3D_IMAGE_ALPHA_CUT + 0.5f, 1);
  }
  if (kSmoke[k] > 0) {
    uint8_t c[4] = {255, 255, 255, (uint8_t)kSmokeA[k]};
    colA(c);
    facingSq(0.10f + 0.07f * (k - 4), kSmoke[k], 2, 0, 0);
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Ground images                                                       */
/* ------------------------------------------------------------------ */

#define GN 256
static uint8_t gGround[GN * GN * 3];
static uint8_t gSwampCrack[GN * GN]; /* the swamp image's cracks, for its water mask */

static void gput(int x, int y, float r, float g, float b) {
  uint8_t *q = &gGround[(y * GN + x) * 3];
  q[0] = (uint8_t)clampf(r + 0.5f, 0, 255);
  q[1] = (uint8_t)clampf(g + 0.5f, 0, 255);
  q[2] = (uint8_t)clampf(b + 0.5f, 0, 255);
}
static void gsave(const char *name) {
  char path[1024];
  snprintf(path, sizeof path, "%s/ground_%s.png", gDir, name);
  if (!stbi_write_png(path, GN, GN, 3, gGround, GN * 3)) {
    printf("ground_%s: write failed\n", name);
    gFailures++;
  } else {
    printf("ground_%s.png written\n", name);
  }
}

/* Hexagon cells over the image, tiling: distance to the cell's edge (0 at
 * the edge, ~0.5 at the middle) and a number for the cell. rows must be
 * even. */
static float hexCell(int px, int py, int cols, int *id) {
  float s = (float)GN / cols;           /* cell width */
  float h = s * 0.8660254f;             /* row step */
  int rows = (int)floorf(GN / h + 0.5f);
  if (rows % 2) rows++;
  h = (float)GN / rows;
  float best = 1e9f, second = 1e9f;
  int bid = 0;
  for (int r = -1; r <= rows; r++) {
    for (int c = -1; c <= cols; c++) {
      float cx = (c + (r & 1 ? 0.5f : 0.0f)) * s, cy = r * h;
      float dx = px - cx, dy = py - cy;
      float d = sqrtf(dx * dx + dy * dy);
      if (d < best) { second = best; best = d; bid = ((r % rows + rows) % rows) * 64 + ((c % cols + cols) % cols); }
      else if (d < second) second = d;
    }
  }
  *id = bid;
  return (second - best) / s;
}

static void makeGround(void) {
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* grass: alien soil, pale with dark mottles and a faint hex crust */
      int id;
      float e = hexCell(x, y, 8, &id);
      float n = fbm(x, y, GN, 4, 4, 1);
      float g = 212 + 43 * n - 22 * (e < 0.035f) * smooth01(0.45f, 0.65f, fbm(x, y, GN, 8, 2, 5));
      float speck = hashf(x, y, 9);
      if (speck > 0.992f) { gput(x, y, 255, 255, 255); continue; }
      if (speck < 0.012f) g *= 0.55f;
      gput(x, y, g, g, g);
    }
  gsave("grass");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* swamp: cracked mud plates, darker cracks */
      Vor v = voronoi(x, y, GN, 36, 4);
      float tone = 205 + 45 * hashf(v.cell, 0, 7) - 30 * fbm(x, y, GN, 8, 2, 11);
      gSwampCrack[y * GN + x] = v.f2 - v.f1 < 3.2f;
      if (v.f2 - v.f1 < 3.2f) tone = 70;
      else if (v.f2 - v.f1 < 6) tone *= 0.85f;
      gput(x, y, tone, tone, tone);
    }
  gsave("swamp");
  /* Its water mask (ground_swamp_water.png): the dark cracks between the
     plates are where water stands, white a pixel inside their edge, black
     on the plates. Only the wider pockets where several cracks meet hold
     enough water round a point for the game to bring a bubble up there. */
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      int wet = gSwampCrack[y * GN + x];
      for (int k = 0; k < 4 && wet; k++) {
        int nx = (x + (k == 0) - (k == 1) + GN) % GN, ny = (y + (k == 2) - (k == 3) + GN) % GN;
        wet = gSwampCrack[ny * GN + nx];
      }
      gput(x, y, wet ? 255 : 0, wet ? 255 : 0, wet ? 255 : 0);
    }
  gsave("swamp_water");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      Vor v = voronoi(x, y, GN, 22, 6);
      float tone = (150 + 100 * hashf(v.cell, 0, 8)) * clampf(1.15f - v.f1 / 45.0f, 0.6f, 1.0f);
      if (v.f2 - v.f1 < 2.5f) tone = 40;
      gput(x, y, tone, tone, tone);
    }
  gsave("rubble");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* crater: ash with glassy fused splashes */
      float n = fbm(x, y, GN, 8, 4, 9);
      float g = 140 + 110 * n;
      Vor v = voronoi(x, y, GN, 18, 13);
      if (v.f1 < 7 && hashf(v.cell, 1, 3) > 0.5f) g = 250;
      gput(x, y, g, g, g);
    }
  gsave("crater");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* forest floor: moss with spore dots */
      float n = fbm(x, y, GN, 8, 3, 12);
      float g = 175 + 70 * n;
      Vor v = voronoi(x, y, GN, 60, 14);
      if (v.f1 < 3.0f) g = hashf(v.cell, 2, 1) > 0.5f ? 255 : 110;
      gput(x, y, g, g, g);
    }
  gsave("forest_floor");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* shore: rippled sand */
      float w = sinf(((float)x + 10 * sinf((float)y / GN * 2 * PI * 2)) / GN * 2 * PI * 7);
      float g = 215 + 25 * w + 15 * fbm(x, y, GN, 16, 2, 15);
      gput(x, y, g, g, g);
    }
  gsave("shore");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* rock: layered, with pale crystal veins */
      float s = sinf(((float)y + 24 * fbm(x, y, GN, 4, 2, 13)) / GN * 2 * PI * 6);
      float g = 170 + 55 * s + 25 * fbm(x, y, GN, 16, 2, 17);
      float vein = fabsf(fbm(x, y, GN, 4, 3, 19) - 0.5f);
      if (vein < 0.012f) g = 255;
      gput(x, y, g, g, g);
    }
  gsave("rock");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* road, in its own colours: dark metal plates with glowing cyan lines
         along each edge; left to right runs along the road */
      float n = fbm(x, y, GN, 16, 2, 14);
      float g = 46 + 16 * n;
      float r = g, gg = g, b = g + 12;
      if (x % 64 < 2) { r *= 0.6f; gg *= 0.6f; b *= 0.6f; }
      float edge = fminf(fabsf(y - GN * 0.22f), fabsf(y - GN * 0.78f));
      if (edge < 3) { r = 90; gg = 255; b = 235; }
      else if (edge < 7) { float k = (7 - edge) / 4; r = mixf(r, 50, k); gg = mixf(gg, 160, k); b = mixf(b, 150, k); }
      gput(x, y, r, gg, b);
    }
  gsave("road");
  /* the same plates with no lines, for a square in a two by two block of
     road or one by itself, which the 2D view draws as one block */
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float n = fbm(x, y, GN, 16, 2, 14);
      float g = 46 + 16 * n;
      float r = g, gg = g, b = g + 12;
      if (x % 64 < 2 || y % 64 < 2) { r *= 0.6f; gg *= 0.6f; b *= 0.6f; }
      gput(x, y, r, gg, b);
    }
  gsave("road_solid");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      int id;
      float e = hexCell(x, y, 4, &id);
      float tone = 205 + 40 * hashf(id, 0, 2);
      if (e < 0.03f) tone = 70;
      else if (e < 0.06f) tone *= 0.85f;
      gput(x, y, tone, tone, tone);
    }
  gsave("paving");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = 235 - 20 * fbm(x, y, GN, 8, 2, 3);
      if (x % 64 < 3) g = 90;
      if (x % 16 < 1) g *= 0.9f;
      gput(x, y, g, g, g);
    }
  gsave("kerb");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* base pad: plates with a ring of lights */
      float g = 220 + 20 * fbm(x, y, GN, 8, 2, 23);
      if (x % 64 < 2 || y % 64 < 2) g = 120;
      float dx = (x % 64) - 32, dy = (y % 64) - 32;
      if (dx * dx + dy * dy < 9) g = 255;
      gput(x, y, g, g, g);
    }
  gsave("base_pad");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* wall: metal panels, a storey tall, with rivets and a lit band */
      float g = 215 + 25 * fbm(x * 2, y, GN * 2, 4, 3, 15);
      float r = g, gg = g, b = g;
      int px = x % 128, py = y % 256;
      if (px < 3 || py < 3 || py % 128 < 2) { r = gg = b = 70; }
      if ((px == 8 || px == 120) && py % 16 == 8) { r = gg = b = 255; }
      if (y > 40 && y < 48) { r = 120; gg = 250; b = 240; }
      if (y > GN - 20) { r *= 0.7f; gg *= 0.7f; b *= 0.7f; }
      gput(x, y, r, gg, b);
    }
  gsave("wall");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = ((x % 16) < 3 || (y % 16) < 3) ? 245 : 150;
      gput(x, y, g, g, g);
    }
  gsave("wall_top");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = 205 + 30 * sinf((float)x / GN * 2 * PI * 16);
      if (y % 128 < 3) g = 90;
      gput(x, y, g, g, g);
    }
  gsave("roof");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = 200 + 30 * fbm(x, y, GN, 8, 2, 16);
      if (x % 128 < 3 || y % 128 < 3) g = 70;
      float burn = fbm(x, y, GN, 4, 3, 17);
      if (burn > 0.6f) g *= 1.0f - (burn - 0.6f) * 1.6f;
      gput(x, y, g, g, g);
    }
  gsave("half_wall");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = 120 + 120 * fbm(x, y, GN, 16, 3, 18);
      gput(x, y, g, g, g);
    }
  gsave("half_wall_top");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      /* bridge deck: plates with glowing strips along its length */
      float g = 70 + 20 * fbm(x, y, GN, 16, 2, 19);
      float r = g, gg = g, b = g + 14;
      if (x % 64 < 2) { r = gg = b = 40; }
      if (fabsf(y - GN * 0.5f) < 3) { r = 255; gg = 120; b = 230; }
      float edge = fminf(fabsf(y - GN * 0.09f), fabsf(y - GN * 0.91f));
      if (edge < 3) { r = 90; gg = 255; b = 235; }
      gput(x, y, r, gg, b);
    }
  gsave("bridge_deck");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = 235;
      if (y < 30 || y > GN - 30) g = 120;
      if (x % 32 < 3) g = 110;
      gput(x, y, g, g, g);
    }
  gsave("bridge_rail");
  for (int y = 0; y < GN; y++)
    for (int x = 0; x < GN; x++) {
      float g = 190 + 40 * fbm(x, y, GN, 8, 2, 20);
      if (x % 64 < 5) g = 80;
      gput(x, y, g, g, g);
    }
  gsave("bridge_pier");
}

/* ------------------------------------------------------------------ */

static const char kIni[] =
    "[Skin]\n"
    "Name=Alien\n"
    "\n"
    "; The 3D view: a violet world under a teal sun. The models are white,\n"
    "; lime and glowing, so the ground is kept darker and duller than they are.\n"
    "[Scene3d]\n"
    "; The miniature look's world, every part of it the skin's own: its\n"
    "; buildings, ground cover and trees are pieces in 3d/, painted by the\n"
    "; [Scene3dPalette] below. The sky keeps its own strong colours\n"
    "; (PaletteSky Off), and every tree is the skin's (Trees only names the\n"
    "; built-in one for a tree the skin would not give).\n"
    "Look=Miniature\n"
    "PaletteSky=Off\n"
    "Trees=Plain\n"
    "; The builder rides down on his little saucer (3d/builder_chute.glb),\n"
    "; which sets him on the ground and rises away (3d/builder_lander.glb).\n"
    "BuilderLanding=Hover\n"
    "; The blurs the skin recommends; the player's own are always drawn.\n"
    "FocusBlur=Depth\n"
    "FocusBlurStrength=0.7\n"
    "SightBlur=0.6\n"
    "SkyTop=#2c1850\n"
    "SkyHorizon=#6fbf8a\n"
    "Clouds=#e8d4ff\n"
    "FarSea=#145a48\n"
    "Sun=#a8d8d0\n"
    "SkyLight=#6a6a8a\n"
    "Shadow=0.8\n"
    "Haze=#6fbf8a\n"
    "HazeDistance=0.9\n"
    "River=#20c08a\n"
    "DeepSea=#0a7a5a\n"
    "Foam=#d0fff0\n"
    "NorthMarkSize=7\n"
    "NorthMarkGlow=0.6\n"
    "SouthMarkSize=8\n"
    "SouthMarkGlow=0.2\n"
    "Shore=#8a6a8c\n"
    "RiverBed=#2a4a40\n"
    "SeaBed=#0a3a30\n"
    "Grass=#5a3a78\n"
    "Swamp=#4a5a3a\n"
    "Rubble=#7a7088\n"
    "Crater=#5a4868\n"
    "CraterFloor=#2a1838\n"
    "CraterRim=#9a80b0\n"
    "Road=#ffffff\n"
    "RoadLines=#ff70d8\n"
    "Paving=#6a6880\n"
    "Kerb=#b8b8d0\n"
    "BasePad=#9a9ab8\n"
    "ForestFloor=#2e3a5a\n"
    "ForestShade=#14383e\n"
    "Rock=#8a7a98\n"
    "RockFoot=#2a2234\n"
    "Earth=#4a3450\n"
    "Wall=#a8b4c4\n"
    "WallFoot=#6a7280\n"
    "WallTop=#d8e0ea\n"
    "Roof=#8a96aa\n"
    "HalfWall=#8a94a4\n"
    "HalfWallTop=#b0b8c4\n"
    "BridgeEdge=#c8d0dc\n"
    "BridgeRail=#d0d8e4\n"
    "BridgePier=#6a7080\n"
    "Remembered=#9080b0\n"
    "Unseen=#140a20\n"
    "\n"
    "; ground images: one copy of the soil over three squares\n"
    "GrassRepeat=3\n"
    "SwampRepeat=2\n"
    "ForestFloorRepeat=2\n"
    "\n"
    "; where things go on the dome tank (see the generator for the numbers)\n"
    "TankMuzzleHeight=0.24\n"
    "TankMuzzleAhead=0.535\n"
    "TankAerial=1\n"
    "TankAerialRight=-0.12\n"
    "TankAerialAhead=-0.15\n"
    "TankAerialFoot=0.39\n"
    "TankExhaust=1\n"
    "TankExhaustRight=0.09\n"
    "TankExhaustAhead=-0.375\n"
    "TankExhaustHeight=0.20\n"
    "TankSmokeAhead=0.02\n"
    "TankSmokeHeight=0.43\n"
    "BoatDeckHeight=0.10\n"
    "BaseBeamFoot=0.97\n";

/* ------------------------------------------------------------------ */
/* The flyer, in the bird's place                                      */
/* ------------------------------------------------------------------ */

/* A small manta-like skimmer: a pale pod with two magenta eyes and a tail
 * with a glowing tip, and two swept wings (named wing, so the game beats
 * them) with lime glowing trailing edges and magenta spots that beat with
 * them. Flies north with its wings level, centred on the origin. */
#define FLY_ROOT 0.03f /* where each wing starts, inside the pod */
#define FLY_SPAN 0.17f /* and how far out it reaches past that */
static float flyLead(float t) { return -0.065f + 0.095f * t * t; }
static float flyTrail(float t) { return 0.07f - 0.03f * t; }
typedef struct FlyWing {
  float side; /* +1 east, -1 west */
  int part;   /* 0 the wing's top, 1 its underside, 2 and 3 the glowing
                 edge's top and underside */
} FlyWing;
static void flyWingSurf(void *ctx, float u, float t, float p[3], float n[3], float uv[2]) {
  const FlyWing *w = ctx;
  float h = 0.005f * (1.0f - 0.7f * t);
  float up = w->part == 0 || w->part == 2 ? 1.0f : -1.0f;
  (void)uv;
  p[0] = w->side * (FLY_ROOT + FLY_SPAN * t);
  if (w->part < 2) {
    p[2] = mixf(flyLead(t), flyTrail(t), u);
    p[1] = up * ((w->part == 0 ? h : 0.5f * h) * sinf(PI * u) + 0.001f);
  } else {
    /* A strip along the trailing edge, a little behind it. */
    p[2] = flyTrail(t) - 0.002f + 0.014f * u * (1.0f - 0.6f * t);
    p[1] = up * 0.0012f;
  }
  n[0] = 0;
  n[1] = up;
  n[2] = 0;
}

static bool buildFlyer(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  uint32_t first;
  /* The pod. */
  col(232, 232, 244);
  sphere(0, 0, -0.005f, 0.042f, 0.022f, 0.072f, 14, 8);
  /* Its tail. */
  col(176, 170, 206);
  {
    float a[3] = {0, 0.0f, 0.05f}, b[3] = {0, 0.006f, 0.112f};
    tube(a, b, 0.009f, 0.002f, 6, 0, 1);
  }
  /* Eyes and the tail's tip glow. */
  first = M->vertCount;
  col(255, 80, 210);
  sphere(0.016f, 0.009f, -0.066f, 0.008f, 0.007f, 0.008f, 8, 5);
  sphere(-0.016f, 0.009f, -0.066f, 0.008f, 0.007f, 0.008f, 8, 5);
  col(170, 255, 90);
  sphere(0, 0.006f, 0.114f, 0.006f, 0.006f, 0.006f, 8, 5);
  setMat(first, SCENE3D_MATERIAL_GLOW, 0);
  /* The wings. */
  for (int k = 0; k < 2; k++) {
    float side = k == 0 ? 1.0f : -1.0f;
    first = M->vertCount;
    col(204, 198, 236);
    for (int part = 0; part < 2; part++) {
      FlyWing w = {side, part};
      grid(4, 8, flyWingSurf, &w);
    }
    setMat(first, SCENE3D_MATERIAL_WING, SCENE3D_MATERIAL_PLAIN);
    first = M->vertCount;
    col(170, 255, 90);
    for (int part = 2; part < 4; part++) {
      FlyWing w = {side, part};
      grid(1, 8, flyWingSurf, &w);
    }
    col(255, 80, 210);
    sphere(side * 0.105f, 0.0035f, -0.004f, 0.016f, 0.0035f, 0.012f, 8, 4);
    sphere(side * 0.155f, 0.003f, 0.022f, 0.010f, 0.003f, 0.008f, 8, 4);
    setMat(first, SCENE3D_MATERIAL_WING, SCENE3D_MATERIAL_GLOW);
  }
  return true;
}

/* The 2D sprites, drawn from the meshes and images above. */
#include "alien_2d.c"

/* The two sky marks. */
#include "alien_sky.c"
#include "alien_world.c"
/* The gull and the duck (gull.glb, duck.glb, duck_sitting.glb). */
#include "alien_waterbirds.c"

int main(int argc, char **argv) {
  char path[1024];
  if (argc != 2) {
    fprintf(stderr, "usage: alien_skin <skin folder>\n");
    return 2;
  }
  mkdir(argv[1], 0755);
  snprintf(path, sizeof path, "%s/3d", argv[1]);
  mkdir(path, 0755);
  static char dir[1024];
  snprintf(dir, sizeof dir, "%s", path);
  gDir = dir;
  if (getenv("ALIEN_WATERBIRDS_ONLY") != NULL) {
    /* Only gull.glb, duck.glb and duck_sitting.glb, for a skin made
       before they were, to add to its 3d/ folder. */
    writeWaterBirds();
    printf(gFailures ? "%d PROBLEMS\n" : "all files pass the size and tree rules\n", gFailures);
    return gFailures ? 1 : 0;
  }
  snprintf(path, sizeof path, "%s/skin.ini", argv[1]);
  FILE *f = fopen(path, "w");
  if (!f) { perror(path); return 1; }
  fputs(kIni, f);
  fclose(f);

  /* Tank. */
  setupLoop();
  gTankImg = imgNew(TANK_IMG, TANK_IMG);
  paintTank();
  printf("track: %d links round a loop\n", gLinks);
  writeModel("tank", SCENE3D_MODEL_TANK, 0, buildTank, NULL, &gTankImg, 0.65f, 0.65f);
  writeModel("boat", SCENE3D_MODEL_BOAT, 0, buildBoat, NULL, NULL, 0, 0);

  /* Builder. */
  static const char *kPose[5] = {"builder_stand", "builder_walk_a", "builder_walk_b", "builder_work_a", "builder_work_b"};
  for (int i = 0; i < 5; i++) {
    Pose p = {i, 0};
    writeModel(kPose[i], SCENE3D_MODEL_BUILDER, i, buildBuilder, &p, NULL, 0, 0);
  }
  {
    Pose p = {0, 1};
    writeModel("builder_chute", SCENE3D_MODEL_BUILDER_CHUTE, 0, buildBuilder, &p, NULL, 0, 0);
  }

  /* Pillbox stages. */
  {
    static PillStage st[6] = {
      {0, {0, 0, 0, 0, 0, 0, 0, 0}, 0.0f, 0, 0},
      {3, {0, 0.35f, 0, 0, 0, 0.25f, 0, 0}, 0.2f, 0, 0},
      {6, {0, -1, 0.6f, 0, 0, -1, 0.3f, 0}, 0.4f, 1, 0},
      {9, {-1, -1, 0.85f, 0.35f, -1, -1, -1, 0.5f}, 0.6f, 1, 0},
      {12, {-1, -1, -1, 0.45f, -1, -1, -1, -1}, 0.8f, 2, 0},
      {15, {-1, -1, -1, -1, -1, -1, -1, -1}, 0.9f, 2, 1},
    };
    for (int i = 0; i < 6; i++) {
      char name[16];
      snprintf(name, sizeof name, "pill_%02d", st[i].stage);
      writeModel(name, SCENE3D_MODEL_PILL, st[i].stage, buildPill, &st[i], NULL, 0, 0);
    }
  }
  writeModel("base", SCENE3D_MODEL_BASE, 0, buildBase, NULL, NULL, 0, 0);
  writeModel("mine", SCENE3D_MODEL_MINE, 0, buildMine, NULL, NULL, 0, 0);
  writeModel("wreck", SCENE3D_MODEL_WRECK, 0, buildWreck, NULL, NULL, 0, 0);

  /* Trees. */
  gTreeImg = imgNew(TREE_IMG, TREE_IMG);
  paintTrees();
  paintTreesMore();
  for (int v = 0; v < 4; v++) {
    for (int far = 0; far < 2; far++) {
      TreeJob t = {v, far};
      char name[32];
      snprintf(name, sizeof name, "tree_%d%s", v, far ? "_far" : "");
      writeModel(name, far ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE, v, buildTree, &t, &gTreeImg, 0.875f, 0.375f);
    }
  }

  /* Shell and explosion. */
  gFxImg = imgNew(FX_W, FX_H);
  paintFx();
  writeModel("shell", SCENE3D_MODEL_SHELL, 0, buildShell, NULL, &gFxImg, 0.625f, 0.75f);
  for (int k = 0; k < 8; k++) {
    Burst b = {k};
    char name[32];
    snprintf(name, sizeof name, "explosion_%d", k);
    writeModel(name, SCENE3D_MODEL_EXPLOSION, k, buildBurst, &b, &gFxImg, 0.625f, 0.75f);
  }

  makeGround();
  write2d(argv[1]);
  /* Last, so that nothing before it changes. */
  writeModel("bird", SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST, buildFlyer, NULL, NULL, 0, 0);
  {
    /* The saucer with nobody aboard, rising away once it has set him down
       (BuilderLanding=Hover). */
    Pose p = {0, 2};
    writeModel("builder_lander", SCENE3D_MODEL_BUILDER_CHUTE, SCENE3D_LANDER, buildBuilder, &p, NULL, 0, 0);
  }
  makeSky();
  makeWorld(argv[1]);
  /* Last, so that nothing before them changes. */
  writeWaterBirds();
  printf(gFailures ? "%d PROBLEMS\n" : "all files pass the size and tree rules\n", gFailures);
  return gFailures ? 1 : 0;
}
