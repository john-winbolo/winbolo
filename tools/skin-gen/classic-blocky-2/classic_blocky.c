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

/* classic_blocky.c: writes the "Classic (blocky) 2" 3D skin for WinBolo's
 * 3D view, made from the classic 16x16 pixel art in data/tile.bmp.
 *
 *   classic_blocky <tile.bmp> <skin folder> [--slopes]
 *
 * The boat, builder, pillboxes, base, mine, shell and explosion are the
 * classic sprites' own pixels stood up as blocks: one sprite pixel is one
 * block a sixteenth of a square across (the shell's are a thirty-second,
 * the parachute's 0.06), coloured with the pixel's own colour. How tall a
 * block of the boat, pillboxes, base or mine stands, and where it starts,
 * comes from what the pixel is, by one table (kH below). Seen from straight
 * above, each of these models is its sprite, but for the builder, who
 * stands upright because his sprite is drawn from the front. The tank and
 * its wreck are the Classic (smooth) skin's solids instead.
 *
 * Trees are boxes whose faces wear the classic forest tile, which keeps
 * them well under the game's triangle limits for a tree (256, its far crown
 * 128). Ground images are the classic tiles, sixteen times larger with
 * every pixel kept square.
 *
 * Every model is read back after it is written and held to the game's size
 * rule (and the trees to their triangle and cover limits), as the alien
 * generator does. Space: one unit is one map square, y up, the model faces
 * north (-z), east is +x. */
#include <math.h>
#define PI_F 3.14159265f
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "scene3d_gltf.h"
#include "scene3d_mesh.h"
#include "scene3d_models.h"
#include "scene3d_pieces.h"
#include "scene3d_skin.h"
#include "stb_image.h"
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

static const char *gDir; /* <skin>/3d */
static int gFailures;

/* ------------------------------------------------------------------ */
/* The classic sheet                                                   */
/* ------------------------------------------------------------------ */

static uint8_t *gSheet;
static int gSW, gSH;

typedef struct Sprite {
  int w, h;
  uint8_t p[16][16][4]; /* [row][col] rgba */
  uint8_t on[16][16];
} Sprite;

static int isKey(const uint8_t *p) { return p[0] == 0 && p[1] == 255 && p[2] == 0; }
static int isWater(const uint8_t *p) { return p[0] == 0 && p[1] == 0x8c && p[2] == 0x9c; }
static int same(const uint8_t *a, const uint8_t *b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }
static int dark(const uint8_t *p) { return p[0] + p[1] + p[2] < 60; }
static int isWhite(const uint8_t *p) { return p[0] > 200 && p[1] > 200 && p[2] > 200; }
static int isGrey(const uint8_t *p) {
  return !dark(p) && !isWhite(p) && abs(p[0] - p[1]) < 12 && abs(p[1] - p[2]) < 12;
}
static int isYellow(const uint8_t *p) { return p[0] > 200 && p[1] > 200 && p[2] < 80; }

static Sprite sprite(int x, int y, int w, int h, int waterIsClear) {
  Sprite s;
  memset(&s, 0, sizeof s);
  s.w = w;
  s.h = h;
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      const uint8_t *q = &gSheet[((y + j) * gSW + (x + i)) * 4];
      memcpy(s.p[j][i], q, 4);
      s.p[j][i][3] = 255;
      s.on[j][i] = !isKey(q) && !(waterIsClear && isWater(q));
    }
  return s;
}

/* ------------------------------------------------------------------ */
/* Mesh output                                                         */
/* ------------------------------------------------------------------ */

static Scene3dMesh *M;
static float MAT = SCENE3D_MATERIAL_PLAIN;
static float CARRY = 0.0f;

static uint32_t vtx(float x, float y, float z, float nx, float ny, float nz, const uint8_t c[4], float u, float v) {
  scene3dMeshReserve(M, 1, 0);
  Scene3dVertex *p = &M->verts[M->vertCount];
  p->pos[0] = x; p->pos[1] = y; p->pos[2] = z;
  p->normal[0] = nx; p->normal[1] = ny; p->normal[2] = nz;
  p->uv[0] = u; p->uv[1] = v;
  p->tag[0] = MAT;
  p->tag[1] = CARRY;
  memcpy(p->rgba, c, 4);
  return M->vertCount++;
}

static void idx3(uint32_t a, uint32_t b, uint32_t c) {
  scene3dMeshReserve(M, 0, 3);
  M->indices[M->indexCount++] = a;
  M->indices[M->indexCount++] = b;
  M->indices[M->indexCount++] = c;
}

/* A triangle wound to face the way its normal points. */
static void triOut(uint32_t a, uint32_t b, uint32_t c) {
  const Scene3dVertex *A = &M->verts[a], *B = &M->verts[b], *C = &M->verts[c];
  float e1[3], e2[3], n[3];
  for (int k = 0; k < 3; k++) { e1[k] = B->pos[k] - A->pos[k]; e2[k] = C->pos[k] - A->pos[k]; }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  if (n[0] * A->normal[0] + n[1] * A->normal[1] + n[2] * A->normal[2] < 0) idx3(a, c, b);
  else idx3(a, b, c);
}

static void teamCol(const uint8_t team[4], uint8_t out[4]) {
  Scene3dGltfShade s;
  s.kind = 0;
  s.thousandths = 0;
  s.amount = 0;
  out[3] = 255;
  scene3dGltfShadeApply(&s, team, out);
}

/* ------------------------------------------------------------------ */
/* Blocks                                                              */
/* ------------------------------------------------------------------ */

enum { MT_PLAIN, MT_TRACK, MT_GUN, MT_GLOW };

typedef struct Vox {
  uint8_t on, mat, team;
  uint8_t c[4];
} Vox;

#define GX 40
#define GY 48
#define GZ 64
static Vox V[GX][GY][GZ];
static int NX, NY, NZ;
static float VS, VU;          /* block size across and up */
static float OX, OY, OZ;      /* where block (0,0,0)'s low corner is */
#define YB 8                  /* level 0 (the ground, or the waterline) is block row YB */

/* An empty grid of nx by nz blocks of size s, centred on the origin. */
static void gridNew(int nx, int nz, float s) {
  memset(V, 0, sizeof V);
  NX = nx; NZ = nz; NY = GY;
  VS = s; VU = s;
  OX = -nx * s / 2;
  OZ = -nz * s / 2;
  OY = -YB * s;
}

static void put(int x, int y, int z, const uint8_t c[4], int mat, int team) {
  y += YB;
  if (x < 0 || x >= NX || y < 0 || y >= NY || z < 0 || z >= NZ) {
    fprintf(stderr, "block %d %d %d outside the grid\n", x, y - YB, z);
    gFailures++;
    return;
  }
  Vox *v = &V[x][y][z];
  v->on = 1;
  v->mat = (uint8_t)mat;
  v->team = (uint8_t)team;
  memcpy(v->c, c, 4);
}

/* A column of blocks from level y0 up to (not including) y1. */
static void column(int x, int z, int y0, int y1, const uint8_t c[4], int mat, int team) {
  for (int y = y0; y < y1; y++) put(x, y, z, c, mat, team);
}

/* What a pixel is, and so how its column stands, in sixteenths of a square
 * above the ground (or the waterline, for a boat). The one rule every model
 * keeps. */
enum {
  K_PLINTH,  /* the black square a pillbox or base stands in */
  K_FLAT,    /* a mine: lies on the ground */
  K_TRACK,   /* a tank's track */
  K_HULL,    /* a tank's body, between and over its tracks */
  K_TURRET,  /* a tank's turret (its side's colour) */
  K_BARREL,  /* a tank's gun where it reaches out past the turret */
  K_GUNTOP,  /* the gun lying along the top of the turret */
  K_RIM,     /* a low wall: a base's frame, a boat's gunwale */
  K_STUD,    /* a pillbox's guns and a base's studs (its side's colour) */
  K_BODY,    /* a pillbox's body */
  K_TOWER,   /* a base's middle */
  K_DECK,    /* a boat's floor */
  K_SEAT,    /* a boat's thwarts */
  K_RUBBLE,  /* broken bits */
  K_COUNT
};
static const int kH[K_COUNT][2] = {
  [K_PLINTH] = {0, 1}, [K_FLAT] = {0, 1},   [K_TRACK] = {0, 4},  [K_HULL] = {1, 4},
  [K_TURRET] = {1, 7}, [K_BARREL] = {5, 6}, [K_GUNTOP] = {4, 7}, [K_RIM] = {0, 3},
  [K_STUD] = {0, 5},   [K_BODY] = {0, 7},   [K_TOWER] = {0, 8},  [K_DECK] = {-1, 1},
  [K_SEAT] = {-1, 2},  [K_RUBBLE] = {0, 2},
};

/* Stands a pixel's column by its kind; `drop` lowers it (a boat's tank
 * stands on the deck: negative raises it), `cap` holds its top down. */
static int gLift, gCap = 99;
static void pixel(int x, int z, int kind, const uint8_t c[4], int mat, int team) {
  int y0 = kH[kind][0] + gLift, y1 = kH[kind][1] + gLift;
  if (y1 > gCap) y1 = gCap;
  if (y0 >= y1) y0 = y1 - 1;
  column(x, z, y0, y1, c, mat, team);
}

/* ---- the track's loop: carries how far round it each corner is ---- */
static float gLoop[2][4]; /* per side: zmin zmax ymin ymax */

static void findTracks(void) {
  for (int s = 0; s < 2; s++) { gLoop[s][0] = gLoop[s][2] = 1e9f; gLoop[s][1] = gLoop[s][3] = -1e9f; }
  for (int x = 0; x < NX; x++)
    for (int y = 0; y < NY; y++)
      for (int z = 0; z < NZ; z++) {
        if (!V[x][y][z].on || V[x][y][z].mat != MT_TRACK) continue;
        int s = OX + (x + 0.5f) * VS >= 0;
        float z0 = OZ + z * VS, z1 = z0 + VS, y0 = OY + y * VU, y1 = y0 + VU;
        if (z0 < gLoop[s][0]) gLoop[s][0] = z0;
        if (z1 > gLoop[s][1]) gLoop[s][1] = z1;
        if (y0 < gLoop[s][2]) gLoop[s][2] = y0;
        if (y1 > gLoop[s][3]) gLoop[s][3] = y1;
      }
}

/* From the front of the bottom run back along the ground, up the back,
 * forward over the top and down the front. */
static float loopAt(float x, float y, float z, int axis, int sign) {
  const float *b = gLoop[x >= 0];
  float L = b[1] - b[0], H = b[3] - b[2];
  if (axis == 1 && sign < 0) return z - b[0];
  if (axis == 2 && sign > 0) return L + (y - b[2]);
  if (axis == 1 && sign > 0) return L + H + (b[1] - z);
  return 2 * L + H + (b[3] - y);
}

/* ---- greedy meshing of the blocks' outer faces ---- */
typedef struct Face {
  uint8_t on, mat, team;
  uint8_t c[4];
} Face;

static int faceSame(const Face *a, const Face *b) {
  return a->on && b->on && a->mat == b->mat && a->team == b->team && memcmp(a->c, b->c, 4) == 0;
}

static void quad(int axis, int sign, int k, int u0, int v0, int du, int dv, const Face *f, const uint8_t team[4]) {
  /* axes: 0 x, 1 y, 2 z. u and v are the other two in order. */
  int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
  float n[3] = {0, 0, 0};
  n[axis] = (float)sign;
  float size[3] = {VS, VU, VS}, org[3] = {OX, OY, OZ};
  float plane = org[axis] + (k + (sign > 0 ? 1 : 0)) * size[axis];
  uint8_t c[4];
  if (f->team) { teamCol(team, c); c[3] = f->c[3]; }
  else memcpy(c, f->c, 4);
  MAT = SCENE3D_MATERIAL_PLAIN;
  if (f->mat == MT_GUN) MAT = SCENE3D_MATERIAL_GUN;
  if (f->mat == MT_GLOW) MAT = SCENE3D_MATERIAL_GLOW;
  int track = f->mat == MT_TRACK;
  if (track) MAT = SCENE3D_MATERIAL_TRACK;
  CARRY = f->mat == MT_GUN ? 1.0f : 0.0f;
  uint32_t id[4];
  int cu[4] = {u0, u0 + du, u0 + du, u0}, cv[4] = {v0, v0, v0 + dv, v0 + dv};
  for (int i = 0; i < 4; i++) {
    float p[3];
    p[axis] = plane;
    p[ua] = org[ua] + cu[i] * size[ua];
    p[va] = org[va] + cv[i] * size[va];
    if (track) CARRY = loopAt(p[0], p[1], p[2], axis, sign);
    id[i] = vtx(p[0], p[1], p[2], n[0], n[1], n[2], c, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  }
  triOut(id[0], id[1], id[2]);
  triOut(id[0], id[2], id[3]);
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
}

static int gNoBottom; /* leave out faces looking straight down */

static void meshBlocks(const uint8_t team[4]) {
  static Face mask[GY > GZ ? (GY > GX ? GY : GX) : (GZ > GX ? GZ : GX)][GZ > GY ? GZ : GY];
  int dims[3] = {NX, NY, NZ};
  findTracks();
  for (int axis = 0; axis < 3; axis++) {
    int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    for (int sign = -1; sign <= 1; sign += 2) {
      if (gNoBottom && axis == 1 && sign < 0) continue;
      for (int k = 0; k < dims[axis]; k++) {
        for (int u = 0; u < dims[ua]; u++)
          for (int v = 0; v < dims[va]; v++) {
            int p[3], q[3];
            p[axis] = k; p[ua] = u; p[va] = v;
            memcpy(q, p, sizeof q);
            q[axis] += sign;
            Face *f = &mask[u][v];
            memset(f, 0, sizeof *f);
            const Vox *a = &V[p[0]][p[1]][p[2]];
            if (!a->on) continue;
            int outside = q[axis] < 0 || q[axis] >= dims[axis];
            if (!outside) {
              const Vox *b = &V[q[0]][q[1]][q[2]];
              /* a see-through block shows what is behind it */
              if (b->on && (b->c[3] == 255 || a->c[3] < 255)) continue;
            }
            f->on = 1;
            f->mat = a->mat;
            /* a track's links run round its loop, not across its sides */
            if (f->mat == MT_TRACK && axis == 0) f->mat = MT_PLAIN;
            f->team = a->team;
            memcpy(f->c, a->c, 4);
          }
        for (int v = 0; v < dims[va]; v++)
          for (int u = 0; u < dims[ua];) {
            Face f = mask[u][v];
            if (!f.on) { u++; continue; }
            int du = 1;
            while (u + du < dims[ua] && faceSame(&mask[u + du][v], &f)) du++;
            int dv = 1;
            for (;;) {
              if (v + dv >= dims[va]) break;
              int ok = 1;
              for (int i = 0; i < du && ok; i++) ok = faceSame(&mask[u + i][v + dv], &f);
              if (!ok) break;
              dv++;
            }
            quad(axis, sign, k, u, v, du, dv, &f, team);
            for (int j = 0; j < dv; j++)
              for (int i = 0; i < du; i++) mask[u + i][v + j].on = 0;
            u += du;
          }
      }
    }
  }
}

/* ------------------------------------------------------------------ */
/* Writing and checking (as the alien generator does)                  */
/* ------------------------------------------------------------------ */

typedef bool (*Builder)(Scene3dMesh *out, const uint8_t team[4], void *ctx);
typedef struct Job { Builder build; void *ctx; } Job;

static bool jobBuild(Scene3dMesh *out, const uint8_t colour[4], void *ctx) {
  Job *j = ctx;
  scene3dMeshClear(out);
  M = out;
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
  gLift = 0;
  gCap = 99;
  gNoBottom = 1;
  return j->build(out, colour, j->ctx);
}

static uint8_t gFile[4 << 20];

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
  printf("\n");
  scene3dGltfImageFree(&im);
  scene3dMeshFree(&m);
}

typedef struct Img { int w, h; uint8_t *p; } Img;

static void writeModel(const char *name, int what, int param, Builder build, void *ctx, const Img *image) {
  Job j = {build, ctx};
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
/* The tank and its wreck, from the Classic (smooth) skin               */
/* ------------------------------------------------------------------ */

/* The tank and wreck come from ../classic-smooth/classic_smooth.c
 * (tankBody, buildTank and buildWreck), copied here unchanged in shape and
 * colour: the classic tank sprite read as plain low-poly solids. The
 * helpers it needs are copied with an s in front of their names, so that
 * they sit beside this file's own. */

static uint8_t SC[4];          /* colour of the vertices added */

static void sCol(int r, int g, int b) { SC[0] = (uint8_t)r; SC[1] = (uint8_t)g; SC[2] = (uint8_t)b; SC[3] = 255; }
static void sPc(uint32_t h) { sCol((h >> 16) & 255, (h >> 8) & 255, h & 255); }

/* A shade of the team colour, as the game names them. kind 0 same, 1 light,
 * 2 dark; hundredths. */
static void sTeamCol(const uint8_t team[4], int kind, int hundredths) {
  Scene3dGltfShade s;
  s.kind = kind;
  s.thousandths = hundredths * 10;
  s.amount = (float)(hundredths * 10) / 1000.0f;
  SC[3] = 255;
  scene3dGltfShadeApply(&s, team, SC);
}

static uint32_t sVtx(float x, float y, float z, float nx, float ny, float nz) {
  float l = sqrtf(nx * nx + ny * ny + nz * nz);
  if (l > 1e-9f) { nx /= l; ny /= l; nz /= l; }
  return vtx(x, y, z, nx, ny, nz, SC, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
}

/* A triangle wound to face the way its vertices' normals point; one of no
 * area is left out. */
static void sTriOut(uint32_t a, uint32_t b, uint32_t c) {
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
  if (sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) < 1e-9f) return;
  if (n[0] * s[0] + n[1] * s[1] + n[2] * s[2] < 0) idx3(a, c, b);
  else idx3(a, b, c);
}

static void sQuadN(const float p0[3], const float p1[3], const float p2[3], const float p3[3], const float n[3]) {
  uint32_t a = sVtx(p0[0], p0[1], p0[2], n[0], n[1], n[2]);
  uint32_t b = sVtx(p1[0], p1[1], p1[2], n[0], n[1], n[2]);
  uint32_t c = sVtx(p2[0], p2[1], p2[2], n[0], n[1], n[2]);
  uint32_t d = sVtx(p3[0], p3[1], p3[2], n[0], n[1], n[2]);
  sTriOut(a, b, c);
  sTriOut(a, c, d);
}

static void sFaceNormal(const float a[3], const float b[3], const float c[3], float n[3]) {
  float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
}

/* A flat triangle facing away from `inside`. */
static void sTriAway(const float a[3], const float b[3], const float c[3], const float inside[3]) {
  float n[3];
  sFaceNormal(a, b, c, n);
  float to[3] = {a[0] - inside[0], a[1] - inside[1], a[2] - inside[2]};
  if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
  uint32_t i = sVtx(a[0], a[1], a[2], n[0], n[1], n[2]);
  uint32_t j = sVtx(b[0], b[1], b[2], n[0], n[1], n[2]);
  uint32_t k = sVtx(c[0], c[1], c[2], n[0], n[1], n[2]);
  sTriOut(i, j, k);
}

static void sRotAxis(float R[9], float ax, float ay, float az, float ang) {
  float l = sqrtf(ax * ax + ay * ay + az * az);
  ax /= l; ay /= l; az /= l;
  float c = cosf(ang), s = sinf(ang), t = 1 - c;
  R[0] = t * ax * ax + c;      R[1] = t * ax * ay - s * az; R[2] = t * ax * az + s * ay;
  R[3] = t * ax * ay + s * az; R[4] = t * ay * ay + c;      R[5] = t * ay * az - s * ax;
  R[6] = t * ax * az - s * ay; R[7] = t * ay * az + s * ax; R[8] = t * az * az + c;
}

/* Turns the vertices from `first` on by R about `pivot`. */
static void sXform(uint32_t first, const float R[9], const float pivot[3]) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    float *p = M->verts[i].pos, *n = M->verts[i].normal;
    float q[3] = {p[0] - pivot[0], p[1] - pivot[1], p[2] - pivot[2]};
    float m[3] = {n[0], n[1], n[2]};
    for (int k = 0; k < 3; k++) {
      p[k] = R[k * 3] * q[0] + R[k * 3 + 1] * q[1] + R[k * 3 + 2] * q[2] + pivot[k];
      n[k] = R[k * 3] * m[0] + R[k * 3 + 1] * m[1] + R[k * 3 + 2] * m[2];
    }
  }
}

static void sSetMat(uint32_t first, float mat, float carry) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    M->verts[i].tag[0] = mat;
    M->verts[i].tag[1] = carry;
  }
}

#define S_BEV 0.018f /* the chamfer on every top edge */
#define S_LMAX 16
typedef float SRing[S_LMAX][3];

static void sQuadOut(const float a[3], const float b[3], const float c[3], const float d[3], const float in[3]) {
  float n[3];
  sFaceNormal(a, b, c, n);
  if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f) sFaceNormal(a, c, d, n);
  if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f) return;
  float m[3] = {(a[0] + b[0] + c[0] + d[0]) / 4 - in[0], (a[1] + b[1] + c[1] + d[1]) / 4 - in[1],
                (a[2] + b[2] + c[2] + d[2]) / 4 - in[2]};
  if (n[0] * m[0] + n[1] * m[1] + n[2] * m[2] < 0) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
  sQuadN(a, b, c, d, n);
}

/* A flat-shaded solid through K rings of N points each: sides between the
 * rings and a flat cap over the first and the last. Convex shapes only. */
static void sLoft(int K, int N, SRing *R, int capFirst, int capLast) {
  float in[3] = {0, 0, 0};
  for (int k = 0; k < K; k++)
    for (int i = 0; i < N; i++)
      for (int c = 0; c < 3; c++) in[c] += R[k][i][c] / (K * N);
  for (int k = 0; k + 1 < K; k++)
    for (int i = 0; i < N; i++) {
      int j = (i + 1) % N;
      sQuadOut(R[k][i], R[k][j], R[k + 1][j], R[k + 1][i], in);
    }
  for (int e = 0; e < 2; e++) {
    if (!(e ? capLast : capFirst)) continue;
    int k = e ? K - 1 : 0;
    float c[3] = {0, 0, 0};
    for (int i = 0; i < N; i++)
      for (int q = 0; q < 3; q++) c[q] += R[k][i][q] / N;
    float n[3];
    sFaceNormal(R[k][0], R[k][1 % N], R[k][2 % N], n);
    if (n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-14f) continue;
    float to[3] = {c[0] - in[0], c[1] - in[1], c[2] - in[2]};
    if (fabsf(to[0]) + fabsf(to[1]) + fabsf(to[2]) < 1e-6f) continue;
    for (int i = 0; i < N; i++) sTriAway(c, R[k][i], R[k][(i + 1) % N], in);
  }
}

static void sRectRing(float (*r)[3], float x0, float z0, float x1, float z1, float y, float inset) {
  float p[4][3] = {{x0 + inset, y, z0 + inset}, {x1 - inset, y, z0 + inset}, {x1 - inset, y, z1 - inset},
                   {x0 + inset, y, z1 - inset}};
  memcpy(r, p, sizeof p);
}

/* A box with its top edges chamfered. */
static void sBlk(float x0, float y0, float z0, float x1, float y1, float z1) {
  float b = fminf(S_BEV, 0.3f * fminf(fminf(x1 - x0, z1 - z0), y1 - y0));
  SRing R[3];
  sRectRing(R[0], x0, z0, x1, z1, y0, 0);
  sRectRing(R[1], x0, z0, x1, z1, y1 - b, 0);
  sRectRing(R[2], x0, z0, x1, z1, y1, b);
  sLoft(3, 4, R, 1, 1);
}

/* A profile (z, y) pushed along x from x0 to x1. */
static void sExtrudeX(int N, const float (*zy)[2], float x0, float x1) {
  SRing R[2];
  for (int i = 0; i < N; i++) {
    R[0][i][0] = x0; R[0][i][1] = zy[i][1]; R[0][i][2] = zy[i][0];
    R[1][i][0] = x1; R[1][i][1] = zy[i][1]; R[1][i][2] = zy[i][0];
  }
  sLoft(2, N, R, 1, 1);
}

/* Turns everything from `first` by `ang` about the y axis round (px, pz). */
static void sTurnY(uint32_t first, float ang, float px, float pz) {
  float R[9], piv[3] = {px, 0, pz};
  sRotAxis(R, 0, 1, 0, -ang);
  sXform(first, R, piv);
}

/* The smooth skin's colours (each a pixel colour of the sheet, its black
 * and white held back as that skin explains). */
#define P_BLACK 0x303030
#define P_GREY  0x6f6f6f /* tank hull */
#define P_WHITE 0xb9b9b1 /* tank tracks and gun */

#define TANK_TURRET_TOP 0.300f
#define TANK_GUN_Y 0.255f
#define TANK_TURRET_Z -0.02f /* the middle of the turret, front to back */

/* TANK_SELF_0 as solids: white tracks, grey hull, dark turret with the
 * side's colour in it, white gun (classic_smooth.c's tankBody). */
static void tankBody(const uint8_t team[4]) {
  /* tracks: a raked loop seen from the side */
  static const float prof[8][2] = {{-0.34f, 0.05f}, {-0.29f, 0.0f}, {0.33f, 0.0f}, {0.38f, 0.05f},
                                   {0.38f, 0.12f},  {0.34f, 0.16f}, {-0.29f, 0.16f}, {-0.35f, 0.11f}};
  sPc(P_WHITE);
  for (int s = -1; s <= 1; s += 2) {
    uint32_t f = M->vertCount;
    if (s < 0) sExtrudeX(8, prof, -0.31f, -0.19f);
    else sExtrudeX(8, prof, 0.19f, 0.31f);
    sSetMat(f, SCENE3D_MATERIAL_TRACK, 0);
  }
  /* hull between them */
  sPc(P_GREY);
  sBlk(-0.19f, 0.03f, -0.30f, 0.19f, 0.19f, 0.36f);
  /* turret, and the side's colour let into its top */
  uint32_t turret = M->vertCount;
  sPc(P_BLACK);
  sBlk(-0.145f, 0.19f, -0.17f, 0.145f, TANK_TURRET_TOP, 0.13f);
  sTeamCol(team, 0, 0);
  sBlk(-0.085f, TANK_TURRET_TOP - 0.01f, -0.11f, 0.085f, TANK_TURRET_TOP + 0.018f, 0.07f);
  /* gun */
  sPc(P_WHITE);
  uint32_t g = M->vertCount;
  sBlk(-0.032f, TANK_GUN_Y - 0.03f, -0.56f, 0.032f, TANK_GUN_Y + 0.03f, -0.14f);
  sSetMat(g, SCENE3D_MATERIAL_GUN, 1.0f);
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

/* The wreck: the tank's own pieces, knocked apart (classic_smooth.c's
 * buildWreck). */
static bool buildWreck(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  float R[9];
  /* hull, sat down and slewed */
  uint32_t f = M->vertCount;
  sPc(P_GREY);
  sBlk(-0.19f, 0.0f, -0.30f, 0.19f, 0.15f, 0.34f);
  sTurnY(f, 0.25f, 0, 0);
  /* left track, still on; right track thrown off and lying on its side */
  static const float prof[8][2] = {{-0.34f, 0.05f}, {-0.29f, 0.0f}, {0.33f, 0.0f}, {0.38f, 0.05f},
                                   {0.38f, 0.12f},  {0.34f, 0.16f}, {-0.29f, 0.16f}, {-0.35f, 0.11f}};
  sPc(P_WHITE);
  f = M->vertCount;
  sExtrudeX(8, prof, -0.31f, -0.19f);
  sTurnY(f, 0.25f, 0, 0);
  f = M->vertCount;
  sExtrudeX(8, prof, -0.06f, 0.06f);
  {
    float piv[3] = {0, 0, 0};
    sRotAxis(R, 0, 0, 1, -PI_F / 2 + 0.15f);
    sXform(f, R, piv);
    /* now lying with its face up; move it out east */
    for (uint32_t i = f; i < M->vertCount; i++) {
      M->verts[i].pos[0] += 0.36f;
      M->verts[i].pos[1] += 0.06f;
    }
    sTurnY(f, -0.35f, 0.36f, 0);
  }
  /* turret knocked off to the east, on its side, the gun pointing away */
  f = M->vertCount;
  sPc(P_BLACK);
  sBlk(-0.145f, 0.0f, -0.15f, 0.145f, 0.11f, 0.15f);
  sPc(P_WHITE);
  sBlk(-0.03f, 0.025f, -0.42f, 0.03f, 0.085f, -0.14f);
  sTurnY(f, 2.2f, 0, 0);
  for (uint32_t i = f; i < M->vertCount; i++) {
    M->verts[i].pos[0] += 0.05f;
    M->verts[i].pos[2] += 0.12f;
    M->verts[i].pos[1] += 0.15f;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The boat, and the tank on it                                        */
/* ------------------------------------------------------------------ */

#define BOAT_X 288
#define BOAT_Y 48
#define BOAT_DECK_Y 0.0625f /* the deck's top: K_DECK's, one sixteenth */

static void standBoat(void) {
  Sprite b = sprite(BOAT_X, BOAT_Y, 16, 16, 1);
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      if (!b.on[j][i]) continue;
      int edge = 0;
      for (int d = 0; d < 4; d++) {
        int ii = i + (d == 0) - (d == 1), jj = j + (d == 2) - (d == 3);
        if (ii < 0 || ii > 15 || jj < 0 || jj > 15 || !b.on[jj][ii]) edge = 1;
      }
      int kind = isWhite(b.p[j][i]) ? K_SEAT : edge ? K_RIM : K_DECK;
      /* the gunwale stands from below the waterline */
      if (kind == K_RIM) column(i, j, -1, kH[K_RIM][1], b.p[j][i], MT_PLAIN, 0);
      else pixel(i, j, kind, b.p[j][i], MT_PLAIN, 0);
    }
}

static bool buildBoat(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  gridNew(16, 16, 1.0f / 16);
  gNoBottom = 0;
  standBoat();
  meshBlocks(team);
  return true;
}

static bool buildTankBoat(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  gridNew(16, 16, 1.0f / 16);
  gNoBottom = 0;
  standBoat();
  meshBlocks(team);
  /* the smooth tank stands on the deck, a sixteenth over the waterline
     (BoatDeckHeight in skin.ini) */
  uint32_t first = M->vertCount;
  tankBody(team);
  for (uint32_t i = first; i < M->vertCount; i++) M->verts[i].pos[1] += BOAT_DECK_Y;
  return true;
}

/* ------------------------------------------------------------------ */
/* The builder: the little man, whose sprite is drawn from the front   */
/* ------------------------------------------------------------------ */

#define LGM_X 428
#define LGM_Y 90

typedef struct Pose { int frame, work, chute; } Pose;

/* The man's 3x4 picture, standing up two blocks deep, at block x0 .. */
static void standMan(int x0, int z0, int y0, int frame, int work) {
  Sprite s = sprite(LGM_X + frame * 3, LGM_Y, 3, 4, 0);
  for (int r = 0; r < 4; r++)
    for (int i = 0; i < 3; i++) {
      if (!s.on[r][i]) continue;
      int y = y0 + 3 - r;
      /* at work: the arms (the row under the head, either side) are up,
         then forward */
      if (work && r == 1 && i != 1) {
        if (work == 1) put(x0 + i, y + 1, z0, s.p[r][i], MT_PLAIN, 0), put(x0 + i, y + 1, z0 + 1, s.p[r][i], MT_PLAIN, 0);
        else put(x0 + i, y, z0 - 1, s.p[r][i], MT_PLAIN, 0), put(x0 + i, y, z0, s.p[r][i], MT_PLAIN, 0);
        continue;
      }
      put(x0 + i, y, z0, s.p[r][i], MT_PLAIN, 0);
      put(x0 + i, y, z0 + 1, s.p[r][i], MT_PLAIN, 0);
    }
}

#define CHUTE_X 256
#define CHUTE_Y 112

static bool buildBuilder(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out;
  Pose *p = ctx;
  if (!p->chute) {
    gridNew(3, 4, 1.0f / 16);
    standMan(0, 1, 0, p->frame, p->work);
  } else {
    /* the parachute, seen from above in its sprite: a stepped dome over the
       man, its blocks 0.06 across so that it keeps within the built-in's
       room */
    gridNew(16, 16, 0.06f);
    standMan(6, 7, 0, 1, 0);
    Sprite c = sprite(CHUTE_X, CHUTE_Y, 16, 16, 0);
    for (int j = 0; j < 16; j++)
      for (int i = 0; i < 16; i++) {
        if (!c.on[j][i]) continue;
        float dx = i - 7.5f, dz = j - 7.5f, r = sqrtf(dx * dx + dz * dz) / 7.5f;
        if (r > 1) r = 1;
        int top = 10 + (int)floorf(3.0f * (1 - r * r) + 0.5f);
        column(i, j, top - 1, top + 1, c.p[j][i], MT_PLAIN, 0);
      }
    /* four lines from the canopy's edge down to the man's hands */
    static const uint8_t line[4] = {200, 200, 200, 255};
    for (int y = 4; y < 10; y++) {
      int k = 9 - y; /* 5 at the bottom .. 0 at the top, out from the man */
      put(6 - (5 - k) / 2, y, 7, line, MT_PLAIN, 0);
      put(8 + (5 - k) / 2, y, 7, line, MT_PLAIN, 0);
    }
  }
  meshBlocks(team);
  return true;
}

/* ------------------------------------------------------------------ */
/* Pillboxes and the base                                              */
/* ------------------------------------------------------------------ */

static int pillX(int armour, int good) {
  if (good) return armour * 16;
  return armour == 15 ? 144 : armour * 16;
}
static int pillY(int armour, int good) {
  if (good) return 112;
  return armour == 15 ? 16 : 80;
}

typedef struct PillStage { int damage; } PillStage;

static bool buildPill(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out;
  int armour = 15 - ((PillStage *)ctx)->damage;
  Sprite g = sprite(pillX(armour, 1), pillY(armour, 1), 16, 16, 0);
  Sprite e = sprite(pillX(armour, 0), pillY(armour, 0), 16, 16, 0);
  gridNew(16, 16, 1.0f / 16);
  if (armour == 0) gCap = 2; /* dead: flattened */
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      uint8_t *c = g.p[j][i];
      int teamPx = !same(c, e.p[j][i]) && !dark(c) && c[1] > c[0];
      int kind = teamPx ? K_STUD : dark(c) ? K_PLINTH : isGrey(c) ? K_RUBBLE : K_BODY;
      pixel(i, j, kind, c, MT_PLAIN, teamPx);
    }
  meshBlocks(team);
  return true;
}

#define BASE_NEUTRAL_X 256
#define BASE_NEUTRAL_Y 64
#define BASE_GOOD_X 160
#define BASE_GOOD_Y 16

static bool buildBase(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  Sprite n = sprite(BASE_NEUTRAL_X, BASE_NEUTRAL_Y, 16, 16, 0);
  Sprite g = sprite(BASE_GOOD_X, BASE_GOOD_Y, 16, 16, 0);
  gridNew(16, 16, 1.0f / 16);
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      uint8_t *c = n.p[j][i];
      int teamPx = !same(c, g.p[j][i]);
      int middle = (i == 7 || i == 8) && (j == 7 || j == 8);
      int kind = teamPx ? K_STUD : middle ? K_TOWER : isYellow(c) ? K_RIM : K_PLINTH;
      pixel(i, j, kind, c, MT_PLAIN, teamPx);
    }
  meshBlocks(team);
  return true;
}

#define MINE_X 304
#define MINE_Y 48

static bool buildMine(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  Sprite s = sprite(MINE_X, MINE_Y, 16, 16, 0);
  gridNew(16, 16, 1.0f / 16);
  /* the sprite's X is a pixel off the square's middle: the model is not */
  OX += 1.0f / 32;
  OZ += 1.0f / 32;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++)
      if (s.on[j][i]) pixel(i, j, K_FLAT, s.p[j][i], MT_PLAIN, 0);
  meshBlocks(team);
  return true;
}

/* ------------------------------------------------------------------ */
/* The shell and the explosion                                         */
/* ------------------------------------------------------------------ */

#define SHELL_X 452
#define SHELL_Y 72

static bool buildShell(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  /* the 3x4 sprite in blocks of a thirty-second, two deep, its middle on
     the origin; red is the glow at its tail. Behind it a trail of the
     sprite's grey, thinning out. */
  Sprite s = sprite(SHELL_X, SHELL_Y, 3, 4, 0);
  gridNew(3, 40, 1.0f / 32);
  OZ = -2.0f / 32;
  OY = -(YB + 1) * VU;
  for (int j = 0; j < 4; j++)
    for (int i = 0; i < 3; i++) {
      if (!s.on[j][i]) continue;
      uint8_t *c = s.p[j][i];
      int glow = c[0] > 200 && c[1] < 100;
      column(i, j, 0, 2, c, glow ? MT_GLOW : MT_PLAIN, 0);
    }
  for (int k = 0; k < 8; k++) {
    uint8_t c[4] = {128, 128, 128, (uint8_t)(200 - k * 22)};
    put(1, 0, 5 + k * 3, c, MT_PLAIN, 0);
    put(1, 1, 5 + k * 3, c, MT_PLAIN, 0);
  }
  gNoBottom = 0;
  meshBlocks(team);
  return true;
}

static const int kExplX[8] = {464, 480, 464, 480, 464, 480, 288, 304};
static const int kExplY[8] = {48, 48, 64, 64, 80, 80, 64, 64};

static bool buildBurst(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out;
  int k = *(int *)ctx;
  Sprite s = sprite(kExplX[k], kExplY[k], 16, 16, 0);
  gridNew(16, 16, 1.0f / 16);
  /* the origin is a quarter square up: block level 0 starts there. The
     burst's pixels stand round it, the brighter the taller; the last
     stages' smoke has risen. */
  OY = -YB * VU;
  int rise = k > 4 ? (k - 4) : 0;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      if (!s.on[j][i]) continue;
      uint8_t *c = s.p[j][i];
      int bright = c[0] > 200 && c[1] > 150;            /* yellow */
      int red = c[0] > 180 && !bright;
      int smoke = !bright && !red;
      int h = bright ? 3 : red ? 2 : 1;
      column(i, j, rise - h, rise + h, c, smoke ? MT_PLAIN : MT_GLOW, 0);
    }
  gNoBottom = 0;
  meshBlocks(team);
  return true;
}

/* ------------------------------------------------------------------ */
/* Trees: boxes that wear the forest tile                              */
/* ------------------------------------------------------------------ */

#define FOREST_X 48
#define FOREST_Y 16
#define TEX_SCALE 16
static Img gForestImg;
static float gTrunkUv[2];

static void makeForestImage(void) {
  Sprite s = sprite(FOREST_X, FOREST_Y, 16, 16, 0);
  int N = 16 * TEX_SCALE;
  gForestImg.w = gForestImg.h = N;
  gForestImg.p = malloc((size_t)N * N * 4);
  for (int y = 0; y < N; y++)
    for (int x = 0; x < N; x++) memcpy(&gForestImg.p[(y * N + x) * 4], s.p[y / TEX_SCALE][x / TEX_SCALE], 4);
  /* the trunk wears the tile's darker green */
  int best = -1;
  for (int j = 0; j < 16 && best < 0; j++)
    for (int i = 0; i < 16; i++)
      if (s.p[j][i][1] > 80 && s.p[j][i][1] < 140) { best = j * 16 + i; break; }
  gTrunkUv[0] = ((best % 16) + 0.5f) / 16;
  gTrunkUv[1] = ((best / 16) + 0.5f) / 16;
}

static const uint8_t kWhite[4] = {255, 255, 255, 255};

/* A box from (x0,y0,z0) to (x1,y1,z1) in sixteenths, its faces laid with
 * the tile by where they are in the world: a sixteenth of a square is one
 * pixel of the tile. No bottom. trunk: one colour from the tile. */
static void texBox(float x0, float y0, float z0, float x1, float y1, float z1, int trunk) {
  const float s = 1.0f / 16;
  x0 *= s; x1 *= s; y0 *= s; y1 *= s; z0 *= s; z1 *= s;
  float P[8][3];
  for (int i = 0; i < 8; i++) {
    P[i][0] = (i & 1) ? x1 : x0;
    P[i][1] = (i & 2) ? y1 : y0;
    P[i][2] = (i & 4) ? z1 : z0;
  }
  static const int f[5][4] = {{0, 2, 6, 4}, {1, 3, 7, 5}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6}};
  static const float n[5][3] = {{-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
  for (int k = 0; k < 5; k++) {
    if (trunk && k == 2) continue;
    uint32_t id[4];
    for (int c = 0; c < 4; c++) {
      const float *p = P[f[k][c]];
      float u, v;
      if (trunk) { u = gTrunkUv[0]; v = gTrunkUv[1]; }
      else if (k == 2) { u = p[0] + 0.5f; v = p[2] + 0.5f; }
      else if (k < 2) { u = p[2] + 0.5f; v = 0.5f - p[1]; }
      else { u = p[0] + 0.5f; v = 0.5f - p[1]; }
      id[c] = vtx(p[0], p[1], p[2], n[k][0], n[k][1], n[k][2], kWhite, u, v);
    }
    triOut(id[0], id[1], id[2]);
    triOut(id[0], id[2], id[3]);
  }
}

typedef struct Tier { int half, y0, y1; } Tier; /* half: half-width in half-sixteenths */
typedef struct TreeKind {
  int trunkTop;
  int nTiers;
  Tier tier[3];   /* half-widths in half-sixteenths */
  int farTiers;   /* the far crown: the first this many tiers, the last
                     reaching to the top of the tree */
} TreeKind;

static const TreeKind kTree[4] = {
  {4, 3, {{7, 4, 8}, {5, 8, 11}, {3, 11, 12}}, 2},   /* a stepped cone */
  {3, 2, {{6, 3, 12}, {4, 12, 14}}, 2},              /* tall and square */
  {3, 2, {{8, 3, 7}, {6, 7, 10}}, 2},                /* wide and low */
  {4, 2, {{5, 4, 12}, {3, 12, 14}}, 2},              /* thin */
};

typedef struct TreeJob { int kind, far; } TreeJob;

static bool buildTree(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team;
  TreeJob *t = ctx;
  const TreeKind *k = &kTree[t->kind];
  if (!t->far) {
    texBox(-1, 0, -1, 1, k->trunkTop, 1, 1);
    for (int i = 0; i < k->nTiers; i++) {
      float h = k->tier[i].half / 2.0f;
      texBox(-h, k->tier[i].y0, -h, h, k->tier[i].y1, h, 0);
    }
  } else {
    int top = k->tier[k->nTiers - 1].y1;
    for (int i = 0; i < k->farTiers; i++) {
      float h = k->tier[i].half / 2.0f;
      int y1 = i == k->farTiers - 1 ? top : k->tier[i].y1;
      /* the far crown starts no lower than five sixteenths up, as the
         built-in crowns do */
      int y0 = k->tier[i].y0 < 5 ? 5 : k->tier[i].y0;
      texBox(-h, y0, -h, h, y1, h, 0);
    }
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Ground images                                                       */
/* ------------------------------------------------------------------ */

#define GROUND_SCALE 16

/* The [Scene3d] colour keys the ground images set, written into skin.ini. */
static char gKeys[4096];

/* Writes a 16x16 tile 16 times larger, each pixel kept square.
 *
 * The image multiplies a colour key (see SKINS_3D.md, the colour rule), which
 * also colours what the 3D view puts on that ground itself: grass tufts,
 * reeds, rubble's blocks of wall, a cliff's stones. So the key is the
 * tile's brightest value in each channel, and the image is each pixel over
 * the key: drawn, the image times the key gives the tile's own colours, and
 * the tufts and blocks come out in the tile's colour, not white.
 *
 * waterTo: a colour the tile's water (the gaps in a bridge's rail) is
 * painted, or NULL. rows r0..r1-1 only, repeated down. key: the key to use
 * (one another image already set), or NULL to work it out. keys: the
 * [Scene3d] keys it multiplies, space-separated. */
static void groundFrom(const char *name, int x, int y, const uint8_t *waterTo, int r0, int r1,
                       const uint8_t *keyIn, uint8_t keyOut[3], const char *keys) {
  Sprite s = sprite(x, y, 16, 16, 0);
  uint8_t t[16][16][3];
  uint8_t key[3] = {0, 0, 0};
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      const uint8_t *c = s.p[r0 + j % (r1 - r0)][i];
      memcpy(t[j][i], c, 3);
      if (waterTo && isWater(c)) memcpy(t[j][i], waterTo, 3);
      if (isKey(c)) memset(t[j][i], 0, 3);
      for (int k = 0; k < 3; k++) if (t[j][i][k] > key[k]) key[k] = t[j][i][k];
    }
  if (keyIn) memcpy(key, keyIn, 3);
  if (keyOut) memcpy(keyOut, key, 3);
  int N = 16 * GROUND_SCALE;
  uint8_t *p = malloc((size_t)N * N * 4);
  for (int py = 0; py < N; py++)
    for (int px = 0; px < N; px++) {
      const uint8_t *c = t[py / GROUND_SCALE][px / GROUND_SCALE];
      uint8_t *o = &p[(py * N + px) * 4];
      /* a channel the key has none of: the pixel's grey from the others,
         so that ground out of sight, which loses its colour, stays the
         tile's own shade and takes no tint */
      int sum = 0, n = 0;
      for (int k = 0; k < 3; k++) {
        if (!key[k]) continue;
        int v = (c[k] * 255 + key[k] / 2) / key[k];
        o[k] = (uint8_t)(v > 255 ? 255 : v);
        sum += o[k];
        n++;
      }
      for (int k = 0; k < 3; k++)
        if (!key[k]) o[k] = (uint8_t)(n ? sum / (n > 0 ? n : 1) : 255);
      o[3] = 255;
    }
  char path[1024];
  snprintf(path, sizeof path, "%s/ground_%s.png", gDir, name);
  if (!stbi_write_png(path, N, N, 4, p, N * 4)) { printf("%s: write failed\n", path); gFailures++; }
  else printf("ground_%s.png from tile %d,%d over #%02x%02x%02x\n", name, x, y, key[0], key[1], key[2]);
  free(p);
  char list[256];
  snprintf(list, sizeof list, "%s", keys);
  for (char *k = strtok(list, " "); k; k = strtok(NULL, " "))
    snprintf(gKeys + strlen(gKeys), sizeof gKeys - strlen(gKeys), "%s=#%02x%02x%02x\n", k, key[0], key[1], key[2]);
}

static void makeGround(void) {
  static const uint8_t black[3] = {0, 0, 0};
  uint8_t road[3], wall[3];
  groundFrom("grass", 32, 16, NULL, 0, 16, NULL, NULL, "Grass");
  groundFrom("swamp", 112, 16, NULL, 0, 16, NULL, NULL, "Swamp");
  groundFrom("rubble", 64, 16, NULL, 0, 16, NULL, NULL, "Rubble");
  groundFrom("crater", 80, 16, NULL, 0, 16, NULL, NULL, "Crater CraterRim CraterFloor");
  groundFrom("forest_floor", 48, 16, NULL, 0, 16, NULL, NULL, "ForestFloor");
  /* the land runs to the water, as in 2D: the shore is grass */
  groundFrom("shore", 32, 16, NULL, 0, 16, NULL, NULL, "Shore");
  /* there are no cliffs in 2D: the rubble tile */
  groundFrom("rock", 64, 16, NULL, 0, 16, NULL, NULL, "Rock");
  /* the east-west road, kerbs and dashes, which the 3D view turns to run
     along every straight road */
  groundFrom("road", 0, 0, NULL, 0, 16, NULL, road, "Road BridgeEdge");
  /* the 2D view's solid road, no line, for a square in a two by two block
     of road or one by itself (it multiplies Road too) */
  groundFrom("road_solid", 160, 0, NULL, 0, 16, road, NULL, "");
  groundFrom("paving", 160, 0, NULL, 0, 16, NULL, NULL, "Paving");
  /* the building's chequer */
  groundFrom("wall", 272, 16, NULL, 0, 16, NULL, wall, "Wall");
  groundFrom("wall_top", 272, 16, NULL, 0, 16, NULL, NULL, "WallTop");
  groundFrom("roof", 272, 16, NULL, 0, 16, NULL, NULL, "Roof");
  /* the shot building */
  groundFrom("half_wall", 128, 16, NULL, 0, 16, NULL, NULL, "HalfWall");
  groundFrom("half_wall_top", 128, 16, NULL, 0, 16, NULL, NULL, "HalfWallTop");
  /* the east-west bridge, over the road's key (it multiplies Road) */
  groundFrom("bridge_deck", 384, 0, black, 0, 16, road, NULL, "");
  /* its rail of posts */
  groundFrom("bridge_rail", 256, 0, black, 0, 3, NULL, NULL, "BridgeRail");
  groundFrom("bridge_pier", 256, 0, black, 0, 3, NULL, NULL, "BridgePier");
  snprintf(gKeys + strlen(gKeys), sizeof gKeys - strlen(gKeys), "WallFoot=#%02x%02x%02x\n",
           wall[0] * 3 / 4, wall[1] * 3 / 4, wall[2] * 3 / 4);
}

/* ------------------------------------------------------------------ */
/* Buildings: pieces that slope as the classic building tiles draw     */
/* ------------------------------------------------------------------ */

/* The classic building tiles draw every building as a roof seen from
 * above: each square slopes up from every side that has no building next
 * to it, over half the square (eight pixels), with black lines where two
 * slopes meet (hips at outside corners, valleys at inside corners, the
 * ridge of a run one square thick) and where a slope meets the flat
 * chequered top of a filled block. Read as heights, a pixel stands as high
 * as it is far, counted in pixels and square-wise (the larger of across and
 * along), from the nearest ground that is not building, up to seven.
 *
 * The 3D view builds a skin's buildings from pieces (scene3d_pieces.h),
 * and in the plain look it chooses them like this:
 *   - a square in no two-by-two block of building (a lone building, or a
 *     line one square thick) takes ONE piece by which of its four sides
 *     join on to building: wall_post, wall_end, wall_straight, wall_corner,
 *     wall_t or wall_cross. Its diagonals then follow (where two sides at a
 *     corner join, the square across that corner cannot be building), so
 *     each of these is the classic tile exactly: single, the four ends,
 *     horizontal and vertical, L1-L4, T1-T4 and the cross.
 *   - a square of a block takes facade_bay and parapet_side on each open
 *     side, parapet_corner at each corner where a side or the diagonal is
 *     open, corner_inner where both sides join and the diagonal does not,
 *     and its roof is the 3D view's own flat (ground_roof.png) wherever
 *     none of those lie: a strip 0.12 of a square wide along each open
 *     side and a 0.12 square at each such corner. The slope along a side
 *     runs in no further than that strip. This skin does not give the
 *     pieces for a hipped outside corner (parapet_hip_w and parapet_hip_e),
 *     so there the two sides' slopes cross.
 *
 * So lone buildings and lines one square thick are the classic tiles' full
 * pyramids, ridges, hipped ends, corners, T's and crosses, eight pixel steps
 * from the eave to the ridge; a filled block has a flat top at the 3D view's
 * building height (1.0) with two pixel steps down to its eave all round,
 * and the lines one square thick stand five steps higher than a block's
 * top, so that where one runs into a block its end shows over the block's
 * top rather than leaving a gap.
 *
 * Every step is one pixel across (a sixteenth) and one tall. The eave is
 * two steps under 1.0 everywhere. Slopes are the tiles' middle brown, the
 * creases black, the walls the filled block's chequer (an image over
 * them), with a darker foot. The tiles' four facings (lit tan to the east,
 * dark red to the west and so on) are not copied: the game turns a piece a
 * quarter at a time to fit it, so a face coloured for the east would face
 * north as often as east. The 3D view's own light shades each slope by
 * where it faces. */

#define B_EAVE 14   /* the eave, in steps of a sixteenth */
#define B_STEP (1.0f / 16)
#define B_RIM 0.12f /* the 3D view's strip along a block's open side */

static uint8_t kBlack[4], kDark[4], kMid[4], kTan[4], kFoot[4];

/* The walls' chequer, the filled block tile's, as an image a square across
 * (sixteen pixels to a tile pixel, as the ground images are) laid over the
 * walls by where they are: its tan cells white, so a wall drawn in the tan
 * keeps it, and its dark cells the dark red over the tan. One image, so the
 * walls are a few large faces and not one face for every pixel. Parts that
 * are not wall take the white cell at its top left corner. */
static Img gWallImg;
#define WHITE_UV (1.0f / 32)

static void makeWallImage(void) {
  int N = 16 * TEX_SCALE;
  gWallImg.w = gWallImg.h = N;
  gWallImg.p = malloc((size_t)N * N * 4);
  for (int y = 0; y < N; y++)
    for (int x = 0; x < N; x++) {
      uint8_t *o = &gWallImg.p[(y * N + x) * 4];
      int darkCell = ((x / TEX_SCALE) + (y / TEX_SCALE)) & 1;
      for (int k = 0; k < 3; k++) o[k] = darkCell ? (uint8_t)(kDark[k] * 255 / kTan[k]) : 255;
      o[3] = 255;
    }
}

/* Lays the wall image over the upright faces in the tan or the foot's
 * colour from vertex `first` on, by where they are; every other vertex
 * takes the white cell. */
static void layWalls(uint32_t first) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    Scene3dVertex *v = &M->verts[i];
    int wall = (same(v->rgba, kTan) || same(v->rgba, kFoot)) && fabsf(v->normal[1]) < 0.5f;
    if (!wall) { v->uv[0] = v->uv[1] = WHITE_UV; continue; }
    v->uv[0] = fabsf(v->normal[2]) > 0.5f ? v->pos[0] : v->pos[2];
    v->uv[1] = 1.0f - v->pos[1];
  }
}

static void buildingColours(void) {
  Sprite single = sprite(96, 16, 16, 16, 0), horz = sprite(176, 16, 16, 16, 0);
  memcpy(kBlack, single.p[0][0], 4);
  memcpy(kDark, single.p[1][1], 4);
  memcpy(kMid, horz.p[3][0], 4);
  memcpy(kTan, single.p[8][9], 4);
  memcpy(kFoot, kTan, 4);
  for (int k = 0; k < 3; k++) kFoot[k] = (uint8_t)(kTan[k] * 3 / 4);
  makeWallImage();
}

/* An upright or level rectangle: axis 0 the plane x = k over y a0..a1 and
 * z b0..b1, axis 1 the plane y = k over x a0..a1 and z b0..b1, axis 2 the
 * plane z = k over x a0..a1 and y b0..b1; facing sign along the axis. */
static void rect(int axis, int sign, float k, float a0, float a1, float b0, float b1, const uint8_t c[4]) {
  float p[4][3], n[3] = {0, 0, 0};
  float a[4] = {a0, a1, a1, a0}, b[4] = {b0, b0, b1, b1};
  n[axis] = (float)sign;
  for (int i = 0; i < 4; i++) {
    if (axis == 0) { p[i][0] = k; p[i][1] = a[i]; p[i][2] = b[i]; }
    if (axis == 1) { p[i][0] = a[i]; p[i][1] = k; p[i][2] = b[i]; }
    if (axis == 2) { p[i][0] = a[i]; p[i][1] = b[i]; p[i][2] = k; }
  }
  uint32_t id[4];
  for (int i = 0; i < 4; i++) id[i] = vtx(p[i][0], p[i][1], p[i][2], n[0], n[1], n[2], c, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  triOut(id[0], id[1], id[2]);
  triOut(id[0], id[2], id[3]);
}

/* How many steps up a pixel of a square one square thick stands, and
 * whether it lies on a crease, by which sides join on to building (bit 0
 * north, 1 east, 2 south, 3 west, as the piece is made). */
static int wallRing(unsigned joined, int i, int j, int *crease) {
  int d[8], n = 0, diag[8] = {0}, even[8] = {0};
  if (!(joined & 1)) d[n++] = j;
  if (!(joined & 2)) d[n++] = 15 - i;
  if (!(joined & 4)) d[n++] = 15 - j;
  if (!(joined & 8)) d[n++] = i;
  /* a corner whose two sides both join: the square across it is open */
  static const int kCorner[4][2] = {{1, 2}, {2, 4}, {4, 8}, {8, 1}}; /* NE SE SW NW */
  for (int c = 0; c < 4; c++) {
    if (!((joined & kCorner[c][0]) && (joined & kCorner[c][1]))) continue;
    int dx = (c == 0 || c == 1) ? 15 - i : i;
    int dz = (c == 0 || c == 3) ? j : 15 - j;
    diag[n] = 1;
    even[n] = dx == dz;
    d[n++] = dx > dz ? dx : dz;
  }
  int best = 99, count = 0, valley = 0;
  for (int k = 0; k < n; k++) if (d[k] < best) best = d[k];
  for (int k = 0; k < n; k++)
    if (d[k] == best) { count++; if (diag[k] && even[k]) valley = 1; }
  int ring = best > 7 ? 7 : best;
  *crease = ring == 7 || count > 1 || valley;
  return ring;
}

typedef struct WallJob { unsigned joined; } WallJob;

/* A square of a line one square thick: every pixel a column on a footing,
 * its top the slope's brown (black on a crease), its sides the wall's
 * chequer. A side that joins on to building is closed too: it lies inside
 * the neighbour's own, or shows as a gable over a block's lower top. */
static void buildWallPiece(void *ctx) {
  const WallJob *w = ctx;
  gridNew(16, 16, B_STEP);
  OX = 0;
  OZ = 0;
  gNoBottom = 1;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      int crease, ring = wallRing(w->joined, i, j, &crease);
      int top = B_EAVE + ring;
      for (int level = -1; level < top; level++) {
        uint8_t c[4];
        if (level == top - 1) memcpy(c, crease ? kBlack : kMid, 4);
        else memcpy(c, level <= 1 ? kFoot : kTan, 4);
        put(i, level, j, c, MT_PLAIN, 0);
      }
    }
  static const uint8_t anyTeam[4] = {200, 40, 40, 255};
  meshBlocks(anyTeam);
  layWalls(0);
}

/* A block's open side, as the north side: the wall, chequered a pixel at a
 * time from its footing to the eave, its top course the slope's brown. And
 * a face from the eave to the top 0.12 in, which the slope in front of it
 * hides, but which closes the eave under the classic tiles' flat roof when
 * the 3D view draws the ground from the tile sheet (the side pieces alone
 * are used there). */
static void buildFacade(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP;
  rect(2, -1, 0, 0, 1, -B_STEP, 2 * B_STEP, kFoot);
  rect(2, -1, 0, 0, 1, 2 * B_STEP, e - B_STEP, kTan);
  rect(2, -1, 0, 0, 1, e - B_STEP, e, kMid);
  rect(2, -1, B_RIM, B_RIM, 1 - B_RIM, e, 1.0f, kMid);
  layWalls(0);
}

/* The slope along a block's open side, as the north side, across the
 * whole side: two pixel steps up from the eave, then the rise to the top. */
static void buildBlockSlope(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP, s = B_STEP, z1 = B_STEP, z2 = B_RIM;
  rect(1, 1, e, 0, 1, 0, z1, kMid);
  rect(2, -1, z1, 0, 1, e, e + s, kMid);
  rect(1, 1, e + s, 0, 1, z1, z2, kMid);
  rect(2, -1, z2, 0, 1, e + s, 1.0f, kMid);
  rect(2, 1, z2, 0, 1, e, e + s, kMid);
  rect(0, -1, 0, e, e + s, z1, z2, kMid);
  rect(0, 1, 1, e, e + s, z1, z2, kMid);
}

/* An inside corner of a block, as the north west: the slopes of the two
 * sides it lies between run round it, a valley from the low corner pixel. */
static void buildInsideCorner(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP, s = B_STEP, z1 = B_STEP, z2 = B_RIM;
  rect(1, 1, e, 0, z1, 0, z1, kBlack);
  rect(1, 1, e + s, z1, z2, 0, z2, kMid);
  rect(1, 1, e + s, 0, z1, z1, z2, kMid);
  rect(0, -1, z1, e, e + s, 0, z1, kMid);
  rect(2, -1, z1, 0, z1, e, e + s, kMid);
  rect(0, -1, z2, e + s, 1.0f, 0, z2, kMid);
  rect(2, -1, z2, 0, z2, e + s, 1.0f, kMid);
  rect(0, -1, 0, 0.5f, e, 0, z1, kMid);
  rect(0, -1, 0, 0.5f, e + s, z1, z2, kMid);
  rect(2, -1, 0, 0, z1, 0.5f, e, kMid);
  rect(2, -1, 0, z1, z2, 0.5f, e + s, kMid);
}

/* parapet_corner: the side slopes, which cross at an outside corner, cover
 * every corner it is put at, so it draws only one small triangle inside the
 * building where it is never seen (a piece must draw something). It must be
 * given, or the 3D view puts its own parapet there. */
static void buildHidden(void *ctx) {
  (void)ctx;
  uint32_t a = vtx(0.05f, 0.5f, 0.05f, 0, 1, 0, kMid, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  uint32_t b = vtx(0.07f, 0.5f, 0.05f, 0, 1, 0, kMid, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  uint32_t c = vtx(0.05f, 0.5f, 0.07f, 0, 1, 0, kMid, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  triOut(a, b, c);
}

/* A half building: the classic shot building tile, which is the same for
 * every neighbour, its pixels stood up as the broken stumps of the walls:
 * tan the tallest, then the middle brown, the dark red low, black the
 * floor. Seven pixels at the most, about the 3D view's own half
 * building. */
#define SHOT_X 128
#define SHOT_Y 16
static void buildHalf(void *ctx) {
  (void)ctx;
  Sprite s = sprite(SHOT_X, SHOT_Y, 16, 16, 0);
  gridNew(16, 16, B_STEP);
  OX = 0;
  OZ = 0;
  gNoBottom = 1;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      const uint8_t *c = s.p[j][i];
      int h = same(c, kTan) ? 7 : same(c, kMid) ? 4 : same(c, kDark) ? 2 : 1;
      column(i, j, -1, h, c, MT_PLAIN, 0);
    }
  static const uint8_t anyTeam[4] = {200, 40, 40, 255};
  meshBlocks(anyTeam);
}


/* ---- the other way, for comparison: true sloped faces ----
 * With --slopes the generator writes the same buildings with every slope a
 * true sloped face in place of the pixel steps: each pixel of a roof is a
 * flat face whose corners stand as high as the classic tile's distance
 * from open ground says there (no longer counted in whole pixels), split
 * along the crease where one runs through it, in the same colours. Not the
 * skin's choice: see the README. */
static int gSlopes;

/* How far (in pixels, up to eight) a point of a square one square thick is
 * from open ground, as wallRing counts it but at any point. */
static float wallDist(unsigned joined, float x, float z) {
  float d = 8;
  if (!(joined & 1)) d = fminf(d, z);
  if (!(joined & 2)) d = fminf(d, 16 - x);
  if (!(joined & 4)) d = fminf(d, 16 - z);
  if (!(joined & 8)) d = fminf(d, x);
  static const int kCorner[4][2] = {{1, 2}, {2, 4}, {4, 8}, {8, 1}};
  for (int c = 0; c < 4; c++) {
    if (!((joined & kCorner[c][0]) && (joined & kCorner[c][1]))) continue;
    float dx = (c == 0 || c == 1) ? 16 - x : x;
    float dz = (c == 0 || c == 3) ? z : 16 - z;
    d = fminf(d, fmaxf(dx, dz));
  }
  return d;
}

static float slopeY(unsigned joined, float x, float z) { return (B_EAVE + wallDist(joined, x, z)) * B_STEP; }

static void triC(const float a[3], const float b[3], const float c[3], const uint8_t col[4], const float in[3]) {
  float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
  float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
  float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (l < 1e-9f) return;
  float to[3] = {a[0] - in[0], a[1] - in[1], a[2] - in[2]};
  if (n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0) l = -l;
  for (int k = 0; k < 3; k++) n[k] /= l;
  uint32_t i = vtx(a[0], a[1], a[2], n[0], n[1], n[2], col, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  uint32_t j = vtx(b[0], b[1], b[2], n[0], n[1], n[2], col, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  uint32_t k = vtx(c[0], c[1], c[2], n[0], n[1], n[2], col, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  triOut(i, j, k);
}

static void buildWallPieceSloped(void *ctx) {
  const WallJob *w = ctx;
  const float S = B_STEP, e = B_EAVE * B_STEP;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      int crease;
      wallRing(w->joined, i, j, &crease);
      float p[4][3] = {{i * S, 0, j * S}, {(i + 1) * S, 0, j * S}, {(i + 1) * S, 0, (j + 1) * S}, {i * S, 0, (j + 1) * S}};
      for (int k = 0; k < 4; k++) p[k][1] = slopeY(w->joined, p[k][0] * 16, p[k][2] * 16);
      float mid = slopeY(w->joined, i + 0.5f, j + 0.5f);
      /* split along the diagonal whose middle stands nearer the pixel's */
      float d02 = fabsf((p[0][1] + p[2][1]) / 2 - mid), d13 = fabsf((p[1][1] + p[3][1]) / 2 - mid);
      float below[3] = {(i + 0.5f) * S, -1, (j + 0.5f) * S};
      const uint8_t *c = crease ? kBlack : kMid;
      if (d02 <= d13) { triC(p[0], p[1], p[2], c, below); triC(p[0], p[2], p[3], c, below); }
      else { triC(p[0], p[1], p[3], c, below); triC(p[1], p[2], p[3], c, below); }
    }
  /* the sides: open ones a wall to the eave, joined ones closed to the roof */
  for (int side = 0; side < 4; side++) {
    int open = !(w->joined & (1u << side));
    for (int k = 0; k < 16; k++) {
      float a[2], b[2]; /* x, z in pixels */
      if (side == 0) { a[0] = k; a[1] = 0; b[0] = k + 1; b[1] = 0; }
      if (side == 1) { a[0] = 16; a[1] = k; b[0] = 16; b[1] = k + 1; }
      if (side == 2) { a[0] = k; a[1] = 16; b[0] = k + 1; b[1] = 16; }
      if (side == 3) { a[0] = 0; a[1] = k; b[0] = 0; b[1] = k + 1; }
      float in[3] = {0.5f, 0.5f, 0.5f};
      float ya = open ? e : slopeY(w->joined, a[0], a[1]), yb = open ? e : slopeY(w->joined, b[0], b[1]);
      float q[4][3] = {{a[0] * S, -S, a[1] * S}, {b[0] * S, -S, b[1] * S}, {b[0] * S, yb, b[1] * S}, {a[0] * S, ya, a[1] * S}};
      if (open) {
        float q2[4][3];
        memcpy(q2, q, sizeof q);
        q2[2][1] = q2[3][1] = 2 * S;
        triC(q2[0], q2[1], q2[2], kFoot, in); triC(q2[0], q2[2], q2[3], kFoot, in);
        q[0][1] = q[1][1] = 2 * S;
        q2[0][1] = q2[1][1] = e - S;
        q2[2][1] = q2[3][1] = e;
        triC(q2[0], q2[1], q2[2], kMid, in); triC(q2[0], q2[2], q2[3], kMid, in);
        q[2][1] = q[3][1] = e - S;
      }
      triC(q[0], q[1], q[2], kTan, in); triC(q[0], q[2], q[3], kTan, in);
    }
  }
  layWalls(0);
}

static void buildBlockSlopeSloped(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP, z2 = B_RIM;
  float a[3] = {0, e, 0}, b[3] = {1, e, 0}, c[3] = {1, 1, z2}, d[3] = {0, 1, z2};
  float in[3] = {0.5f, 0.5f, 0.5f};
  triC(a, b, c, kMid, in); triC(a, c, d, kMid, in);
  float a0[3] = {0, e, z2}, b0[3] = {1, e, z2};
  triC(a, d, a0, kMid, in); triC(b, c, b0, kMid, in);
  float back[3] = {0.5f, 0.9f, 0};
  triC(a0, b0, c, kMid, back); triC(a0, c, d, kMid, back);
}

static void buildInsideCornerSloped(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP, z2 = B_RIM;
  float o[3] = {0, e, 0}, x1[3] = {z2, 1, 0}, xz[3] = {z2, 1, z2}, z1[3] = {0, 1, z2};
  float below[3] = {0.06f, 0, 0.06f};
  triC(o, x1, xz, kMid, below);
  triC(o, xz, z1, kMid, below);
  float in[3] = {0.5f, 0.5f, 0.5f};
  float lo0[3] = {0, 0.5f, 0}, loX[3] = {z2, 0.5f, 0}, loZ[3] = {0, 0.5f, z2};
  triC(lo0, loX, x1, kMid, in); triC(lo0, x1, o, kMid, in);
  triC(lo0, loZ, z1, kMid, in); triC(lo0, z1, o, kMid, in);
}

static int gPieceFiles, gPieceTris;

static void writePiece(int piece, void (*fn)(void *), void *ctx, const Img *image) {
  Scene3dMesh m, back;
  char rel[128], path[1300];
  const char *why = NULL;
  scene3dMeshInit(&m);
  M = &m;
  MAT = SCENE3D_MATERIAL_PLAIN;
  CARRY = 0;
  gLift = 0;
  gCap = 99;
  fn(ctx);
  scene3dPieceFile(piece, 0, rel, sizeof rel);
  snprintf(path, sizeof path, "%s/%s", gDir, rel + 3); /* rel is "3d/..." */
  Scene3dGltfImage gi;
  if (image) { gi.rgba = image->p; gi.width = image->w; gi.height = image->h; }
  bool ok = scene3dGltfWriteImageFile(path, &m, NULL, scene3dPieceName(piece), image ? &gi : NULL);
  scene3dMeshInit(&back);
  size_t n = 0;
  if (ok) {
    FILE *f = fopen(path, "rb");
    n = f ? fread(gFile, 1, sizeof gFile, f) : 0;
    if (f) fclose(f);
    ok = scene3dGltfRead(&back, gFile, n, NULL, &why) && scene3dPieceSizeCheckOf(piece, &back, &why);
  }
  float lo[3] = {0}, hi[3] = {0};
  scene3dMeshBounds(&back, lo, hi);
  printf("%-24s %6zu bytes %5u tris  x %6.3f..%6.3f y %6.3f..%6.3f z %6.3f..%6.3f%s%s%s\n", rel + 3, n,
         back.indexCount / 3, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], image ? " textured" : "", ok ? "" : "  REFUSED: ",
         ok ? "" : (why ? why : "write failed"));
  if (!ok) gFailures++;
  gPieceFiles++;
  gPieceTris += (int)(back.indexCount / 3);
  scene3dMeshFree(&back);
  scene3dMeshFree(&m);
}

static void makeBuildings(void) {
  buildingColours();
  static const struct { int piece; unsigned joined; } kWalls[6] = {
    {SCENE3D_PIECE_WALL_POST, 0x0u},     {SCENE3D_PIECE_WALL_END, 0x4u},
    {SCENE3D_PIECE_WALL_STRAIGHT, 0xAu}, {SCENE3D_PIECE_WALL_CORNER, 0x6u},
    {SCENE3D_PIECE_WALL_T, 0xEu},        {SCENE3D_PIECE_WALL_CROSS, 0xFu},
  };
  for (int k = 0; k < 6; k++) {
    WallJob w = {kWalls[k].joined};
    writePiece(kWalls[k].piece, gSlopes ? buildWallPieceSloped : buildWallPiece, &w, &gWallImg);
  }
  writePiece(SCENE3D_PIECE_FACADE_BAY, buildFacade, NULL, &gWallImg);
  writePiece(SCENE3D_PIECE_PARAPET_SIDE, gSlopes ? buildBlockSlopeSloped : buildBlockSlope, NULL, NULL);
  writePiece(SCENE3D_PIECE_PARAPET_CORNER, buildHidden, NULL, NULL);
  writePiece(SCENE3D_PIECE_CORNER_INNER, gSlopes ? buildInsideCornerSloped : buildInsideCorner, NULL, NULL);
  writePiece(SCENE3D_PIECE_WRECK_INSIDE, buildHalf, NULL, NULL);
  writePiece(SCENE3D_PIECE_WALL_BREACH, buildHalf, NULL, NULL);
  printf("%d building pieces, %d triangles in all\n", gPieceFiles, gPieceTris);
}

/* ------------------------------------------------------------------ */
/* skin.ini                                                            */
/* ------------------------------------------------------------------ */

static const char *kIni =
  "[Skin]\n"
  "Name=Classic (blocky) 2\n"
  "Notes=The classic pixel art stood up as blocks in the 3D view, with the Classic (smooth) tank and buildings that slope as the classic tiles draw them. The 2D art is the game's own.\n"
  "\n"
  "; The 3D view only: no 2D sprites, so the 2D view keeps the classic art.\n"
  "; Colours from the classic tile sheet.\n"
  "[Scene3d]\n"
  "SkyTop=#000000\n"
  "SkyHorizon=#1c2026\n"
  "Clouds=#303030\n"
  "Haze=#1c2026\n"
  "FarSea=#008c9c\n"
  "River=#008c9c\n"
  "DeepSea=#00707e\n"
  "Foam=#a5a5a5\n"
  "RiverBed=#004a52\n"
  "SeaBed=#003a42\n"
  "RoadLines=#000000\n"
  "Kerb=#805f40\n"
  "BasePad=#000000\n"
  "ForestShade=#001808\n"
  "RockFoot=#808080\n"
  "Earth=#402020\n"
  "Unseen=#000000\n"
  "\n"
  "; one classic tile to a square, as the 2D view lays them\n"
  "GrassRepeat=1\n"
  "SwampRepeat=1\n"
  "RubbleRepeat=1\n"
  "CraterRepeat=1\n"
  "ForestFloorRepeat=1\n"
  "ShoreRepeat=1\n"
  "RockRepeat=1\n"
  "\n"
  "; where things go on the tank: the Classic (smooth) skin's tank and its\n"
  "; points, as that skin sets them (it has no aerial, so no flag either)\n"
  "TankMuzzleHeight=0.255\n"
  "TankMuzzleAhead=0.56\n"
  "TankAerial=0\n"
  "TankExhaustRight=0.10\n"
  "TankExhaustAhead=-0.36\n"
  "TankExhaustHeight=0.19\n"
  "TankSmokeAhead=-0.02\n"
  "TankSmokeHeight=0.32\n"
  "; the block boat's deck, which the tank stands on\n"
  "BoatDeckHeight=0.0625\n"
  "BaseBeamFoot=0.5\n";

static const char *kIniBuildings =
  "\n"
  "; the buildings are this skin's pieces (3d/build_*.glb), which slope as the\n"
  "; classic building tiles draw them; a filled block's top is the 3D view's\n"
  "; own flat roof wearing ground_roof.png, with nothing put on it\n"
  "[Scene3dBuildings]\n"
  "RoofProps=0\n";

int main(int argc, char **argv) {
  char path[1024];
  if (argc == 4 && strcmp(argv[3], "--slopes") == 0) { gSlopes = 1; argc = 3; }
  if (argc != 3) {
    fprintf(stderr, "usage: classic_blocky <tile.bmp> <skin folder> [--slopes]\n");
    return 2;
  }
  int comp;
  gSheet = stbi_load(argv[1], &gSW, &gSH, &comp, 4);
  if (!gSheet) { fprintf(stderr, "%s: %s\n", argv[1], stbi_failure_reason()); return 1; }
  mkdir(argv[2], 0755);
  snprintf(path, sizeof path, "%s/3d", argv[2]);
  mkdir(path, 0755);
  static char dir[1024];
  snprintf(dir, sizeof dir, "%s", path);
  gDir = dir;
  snprintf(path, sizeof path, "%s/skin.ini", argv[2]);
  FILE *f = fopen(path, "w");
  if (!f) { perror(path); return 1; }
  fclose(f);

  writeModel("tank", SCENE3D_MODEL_TANK, 0, buildTank, NULL, NULL);
  writeModel("boat", SCENE3D_MODEL_BOAT, 0, buildBoat, NULL, NULL);
  writeModel("tank_boat", SCENE3D_MODEL_TANK_BOAT, 0, buildTankBoat, NULL, NULL);
  writeModel("wreck", SCENE3D_MODEL_WRECK, 0, buildWreck, NULL, NULL);

  static const char *kPose[5] = {"builder_stand", "builder_walk_a", "builder_walk_b", "builder_work_a", "builder_work_b"};
  static Pose pose[5] = {{1, 0, 0}, {0, 0, 0}, {2, 0, 0}, {1, 1, 0}, {1, 2, 0}};
  for (int i = 0; i < 5; i++) writeModel(kPose[i], SCENE3D_MODEL_BUILDER, i, buildBuilder, &pose[i], NULL);
  {
    Pose p = {1, 0, 1};
    writeModel("builder_chute", SCENE3D_MODEL_BUILDER_CHUTE, 0, buildBuilder, &p, NULL);
  }

  for (int d = 0; d < 16; d++) {
    PillStage st = {d};
    char name[16];
    snprintf(name, sizeof name, "pill_%02d", d);
    writeModel(name, SCENE3D_MODEL_PILL, d, buildPill, &st, NULL);
  }
  writeModel("base", SCENE3D_MODEL_BASE, 0, buildBase, NULL, NULL);
  writeModel("mine", SCENE3D_MODEL_MINE, 0, buildMine, NULL, NULL);
  writeModel("shell", SCENE3D_MODEL_SHELL, 0, buildShell, NULL, NULL);
  for (int k = 0; k < 8; k++) {
    char name[32];
    snprintf(name, sizeof name, "explosion_%d", k);
    writeModel(name, SCENE3D_MODEL_EXPLOSION, k, buildBurst, &k, NULL);
  }

  makeForestImage();
  for (int v = 0; v < 4; v++)
    for (int far = 0; far < 2; far++) {
      TreeJob t = {v, far};
      char name[32];
      snprintf(name, sizeof name, "tree_%d%s", v, far ? "_far" : "");
      writeModel(name, far ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE, v, buildTree, &t, &gForestImg);
    }

  makeBuildings();
  makeGround();
  snprintf(path, sizeof path, "%s/skin.ini", argv[2]);
  f = fopen(path, "w");
  if (!f) { perror(path); return 1; }
  fputs(kIni, f);
  fputs("\n; the ground: each key is its classic tile's brightest colour, and the\n"
        "; image is the tile over it (see groundFrom in the generator)\n", f);
  fputs(gKeys, f);
  fputs(kIniBuildings, f);
  fclose(f);
  printf(gFailures ? "%d PROBLEMS\n" : "all files pass the size and tree rules\n", gFailures);
  return gFailures ? 1 : 0;
}
