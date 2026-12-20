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

/* classic_3d.c: writes the "Classic 3D" 3D skin for WinBolo's 3D
 * view, made from the classic 16x16 pixel art in data/tile.bmp.
 *
 *   classic_3d <tile.bmp> <skin folder> [--slopes|--steps] [--trees=blocky|round|textured|tile] [--brown=#rrggbb]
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
 * Each forest square has one tree after the bright 2x2 blocks of the forest
 * tile, in one of four styles (--trees, see buildTree): Round, upright
 * crowns on stumps (../common/round_tree.h); Textured, Blocky's balls
 * wearing the 2D forest tile; Blocky (the default), a cluster of blocky
 * green balls; or Tile, a block a square across wearing the 2D forest tile.
 * Ground images are the classic tiles, sixteen times larger with every
 * pixel kept square.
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

#include "../common/moon_image.h"
#include "../common/round_tree.h"

/* This generator also builds on Windows with MSVC:
 * the Windows headers above define far and near as empty macros, and the
 * one-argument _mkdir stands in for POSIX mkdir. */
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
  K_STUD,    /* a base's studs (its side's colour) */
  K_GUN,     /* a pillbox's guns (its side's colour): barrels out from its
                body at the height of its middle, clear of the ground */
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
  [K_STUD] = {0, 5},   [K_GUN] = {3, 5},    [K_BODY] = {0, 7},   [K_TOWER] = {0, 8},  [K_DECK] = {-1, 1},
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

/* Leave out faces looking straight down: 1 all of them, 2 only those on
 * the ground (block level 0), so that what stands clear of it, a
 * pillbox's guns, shows its underside. */
static int gNoBottom;

static void meshBlocks(const uint8_t team[4]) {
  static Face mask[GY > GZ ? (GY > GX ? GY : GX) : (GZ > GX ? GZ : GX)][GZ > GY ? GZ : GY];
  int dims[3] = {NX, NY, NZ};
  findTracks();
  for (int axis = 0; axis < 3; axis++) {
    int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    for (int sign = -1; sign <= 1; sign += 2) {
      if (gNoBottom == 1 && axis == 1 && sign < 0) continue;
      for (int k = 0; k < dims[axis]; k++) {
        if (gNoBottom == 2 && axis == 1 && sign < 0 && k == YB) continue;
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
 * (tankBody, buildTank and buildWreck), copied here unchanged in colour and,
 * but for the wreck's heights, in shape: the classic tank sprite read as
 * plain low-poly solids. The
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

/* The wreck's heights. When a tank blows up the 3D view cuts the wreck file
 * across at half its height (SCENE3D_WRECK_CUT_SHARE) and throws what is
 * above with the fireball. So the hull and the tracks are sat down below
 * WRECK_HULL_TOP and the turret rests over them from WRECK_TURRET_FOOT:
 * the cut, half of the turret's top, falls in the gap between, and the
 * turret and its gun are all that is thrown. */
#define WRECK_HULL_TOP    0.11f
#define WRECK_TURRET_FOOT 0.13f
#define WRECK_TURRET_TALL 0.11f

/* The wreck: the tank's own pieces, knocked about (classic_smooth.c's
 * buildWreck, lower, with the turret left on the hull). */
static bool buildWreck(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)team; (void)ctx;
  float R[9];
  /* hull, sat down and slewed */
  uint32_t f = M->vertCount;
  sPc(P_GREY);
  sBlk(-0.19f, 0.0f, -0.30f, 0.19f, WRECK_HULL_TOP, 0.34f);
  sTurnY(f, 0.25f, 0, 0);
  /* left track, still on, squashed as low as the hull; right track thrown
     off and lying on its side, thinner, as low again */
  static const float prof[8][2] = {{-0.34f, 0.035f}, {-0.29f, 0.0f}, {0.33f, 0.0f}, {0.38f, 0.035f},
                                   {0.38f, 0.08f},   {0.34f, 0.105f}, {-0.29f, 0.105f}, {-0.35f, 0.075f}};
  sPc(P_WHITE);
  f = M->vertCount;
  sExtrudeX(8, prof, -0.31f, -0.19f);
  sTurnY(f, 0.25f, 0, 0);
  f = M->vertCount;
  sExtrudeX(8, prof, -0.045f, 0.045f);
  {
    float piv[3] = {0, 0, 0};
    sRotAxis(R, 0, 0, 1, -PI_F / 2 + 0.15f);
    sXform(f, R, piv);
    /* now lying with its face up; move it out east, its foot on the
       ground */
    float lo = 1e9f;
    for (uint32_t i = f; i < M->vertCount; i++) lo = fminf(lo, M->verts[i].pos[1]);
    for (uint32_t i = f; i < M->vertCount; i++) {
      M->verts[i].pos[0] += 0.34f;
      M->verts[i].pos[1] -= lo;
    }
    sTurnY(f, -0.35f, 0.34f, 0);
  }
  /* turret knocked round on its ring and off the middle, resting on the
     hull's back, the gun out over the right side */
  f = M->vertCount;
  sPc(P_BLACK);
  sBlk(-0.145f, 0.0f, -0.15f, 0.145f, WRECK_TURRET_TALL, 0.15f);
  sPc(P_WHITE);
  sBlk(-0.03f, 0.025f, -0.42f, 0.03f, 0.085f, -0.14f);
  sTurnY(f, 2.2f, 0, 0);
  for (uint32_t i = f; i < M->vertCount; i++) {
    M->verts[i].pos[0] += 0.02f;
    M->verts[i].pos[2] += 0.06f;
    M->verts[i].pos[1] += WRECK_TURRET_FOOT;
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
#ifndef PILL_LAST_CAP
#define PILL_LAST_CAP 6
#endif

static bool buildPill(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out;
  int armour = 15 - ((PillStage *)ctx)->damage;
  Sprite g = sprite(pillX(armour, 1), pillY(armour, 1), 16, 16, 0);
  Sprite e = sprite(pillX(armour, 0), pillY(armour, 0), 16, 16, 0);
  /* the whole pillbox, for where the damage blacks it out */
  Sprite wg = sprite(pillX(15, 1), pillY(15, 1), 16, 16, 0);
  Sprite we = sprite(pillX(15, 0), pillY(15, 0), 16, 16, 0);
  gridNew(16, 16, 1.0f / 16);
  /* the guns stand clear of the ground: their undersides show */
  gNoBottom = 2;
  if (armour == 0) gCap = 2; /* dead: flattened */
  /* at the last armour the built-in pillbox is mostly down, and a skin's
     may stand no taller than PILL_LAST_CAP sixteenths (the size rule) */
  if (armour == 1) gCap = PILL_LAST_CAP;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      uint8_t *c = g.p[j][i];
      int teamPx = !same(c, e.p[j][i]) && !dark(c) && c[1] > c[0];
      /* The side's colour is the guns: barrels that stick out from the body
         at its middle's height, with nothing under them down to the ground.
         Where the damage shows the side's colour inside the body, the same
         band stands in the body's hollow */
      int kind = teamPx ? K_GUN : dark(c) ? K_PLINTH : isGrey(c) ? K_RUBBLE : K_BODY;
      /* A crack, a pixel the damage turns black where
         the whole pillbox has its body or a gun, stands as that body or gun
         did, in black, so the cracks are filled, not holes down to the
         plinth, and a broken gun is still a barrel clear of the ground */
      uint8_t *w = wg.p[j][i];
      if (dark(c) && !dark(w)) {
        int wasGun = !same(w, we.p[j][i]) && w[1] > w[0];
        kind = wasGun ? K_GUN : isGrey(w) ? K_RUBBLE : K_BODY;
        teamPx = 0;
      }
      pixel(i, j, kind, c, MT_PLAIN, teamPx);
    }
  meshBlocks(team);
  return true;
}

#define BASE_NEUTRAL_X 256
#define BASE_NEUTRAL_Y 64
#define BASE_GOOD_X 160
#define BASE_GOOD_Y 16

/* The base is low: each of its levels is a
 * forty-eighth of a square up, not a sixteenth, so the frame stands 3/48
 * (1/16), the studs 5/48 and the black floor 1/48. Its yellow middle is
 * flush with the yellow frame (K_RIM, not K_TOWER). */
static bool buildBase(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out; (void)ctx;
  Sprite n = sprite(BASE_NEUTRAL_X, BASE_NEUTRAL_Y, 16, 16, 0);
  Sprite g = sprite(BASE_GOOD_X, BASE_GOOD_Y, 16, 16, 0);
  gridNew(16, 16, 1.0f / 16);
  VU = 1.0f / 48;
  OY = -YB * VU;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      uint8_t *c = n.p[j][i];
      int teamPx = !same(c, g.p[j][i]);
      int kind = teamPx ? K_STUD : isYellow(c) ? K_RIM : K_PLINTH;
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
/* Trees: blocky green balls where the forest tile has its bright blocks */
/* ------------------------------------------------------------------ */

#define FOREST_X 48
#define FOREST_Y 16
#define TEX_SCALE 16 /* the wall image's pixels, 16 times larger */

/* The skin plants one tree to a square (TreePlanting=Single), and that
 * tree is a cluster of five round green balls, no trunks, after the bright
 * 2x2 blocks of the classic forest tile, read from the tile itself: a big
 * ball BALL_MID_D across in the middle of the square, where the middle block
 * is, and one BALL_OUT_D across for each other block, its middle BALL_OUT_AT
 * from the square's middle the way that block lies from the middle one, just
 * inside the big ball. Every ball rests on the ground and stands as high as
 * it is across; the cluster fills the square. The balls are built of blocks
 * a thirty-second of a square on a side (see buildTree). */
#define BALL_MID_D 0.60f
#define BALL_OUT_D 0.45f
#define BALL_OUT_AT 0.27f
static const uint8_t kBright[3] = {24, 181, 16};
/* Each ball's green, and the lighter green of its top level, a different
 * pair for each ball so that the balls read apart where they overlap: the
 * middle ball (pair 2), which the other four sit against, darkest. */
static const uint8_t kBallGreen[5][4] = {
  {0x1e, 0x94, 0x2e, 255}, {0x2a, 0xa0, 0x36, 255}, {0x0c, 0x58, 0x1a, 255},
  {0x30, 0xa8, 0x3a, 255}, {0x1e, 0x94, 0x30, 255},
};
static const uint8_t kBallTop[5][4] = {
  {0x50, 0xc4, 0x50, 255}, {0x5c, 0xc8, 0x5a, 255}, {0x1e, 0x80, 0x2a, 255},
  {0x66, 0xd0, 0x62, 255}, {0x48, 0xbc, 0x4c, 255},
};

/* The bright blocks' middles, in the tile's pixels (x east, y south). */
static int gBalls;
static float gBallAt[8][2];

static void findBalls(void) {
  Sprite s = sprite(FOREST_X, FOREST_Y, 16, 16, 0);
  gBalls = 0;
  for (int y = 0; y < 15; y++)
    for (int x = 0; x < 15; x++) {
      int all = 1;
      for (int k = 0; k < 4; k++) {
        const uint8_t *p = s.p[y + k / 2][x + k % 2];
        if (p[0] != kBright[0] || p[1] != kBright[1] || p[2] != kBright[2]) all = 0;
      }
      int seen = 0;
      for (int b = 0; b < gBalls; b++)
        if (fabsf(gBallAt[b][0] - (x + 1)) < 2 && fabsf(gBallAt[b][1] - (y + 1)) < 2) seen = 1;
      if (all && !seen && gBalls < 8) {
        gBallAt[gBalls][0] = (float)(x + 1);
        gBallAt[gBalls][1] = (float)(y + 1);
        gBalls++;
      }
    }
  if (gBalls == 0) { printf("no bright blocks in the forest tile\n"); gFailures++; }
}

static float swayOf(float y, float amount) {
  float up = (y - 0.08f) / 0.72f;
  if (up < 0) up = 0;
  if (up > 1) up = 1;
  return amount * up * sqrtf(up);
}

typedef struct TreeJob { int kind, far; } TreeJob;

/* The tree style: 0 Blocky (the balls below, the default), 1 Round
 * (round_tree.h), 2 Tile (a block the size of the square wearing the forest tile,
 * below), 3 Textured (the Blocky balls wearing the forest tile, see
 * texturedTree). */
static int gRoundTrees = 0;
/* How tall a Textured ball stands, as a share of its width (see texturedTree):
   the middle ball's top as high as the tallest building, a filled block's
   flat roof at 1.0 square, the outer balls the same share, so
   0.75 of a square. */
static float gTexturedTall = 1.0f / BALL_MID_D;

/* Fills blocks x0..x1-1, y0..y1-1, z0..z1-1 of ball b, level `top` its
 * lighter green. */
static void ballBox(int x0, int x1, int y0, int y1, int z0, int z1, int top, int b) {
  for (int y = y0; y < y1; y++)
    for (int z = z0; z < z1; z++)
      for (int x = x0; x < x1; x++)
        if (x >= 0 && x < NX && z >= 0 && z < NZ)
          put(x, y, z, y == top ? kBallTop[b % 5] : kBallGreen[b % 5], MT_PLAIN, 0);
}

/* One ball about (cx, cz), radius r, in blocks of the grid (x and z) and
 * levels (y), coloured as ball b: a core 1.2 r square from the ground to the
 * top, and two slabs 2 r by 1.2 r crossed from a fifth of its height to four
 * fifths, the round ball as blocks with few faces; the top level the ball's
 * lighter green. The far crown's ball is one block 1.5 r square. */
static void blockBall(float cx, float cz, float r, int far, int b) {
  int h = (int)lroundf(2 * r * (gRoundTrees == 3 ? gTexturedTall : 1.0f));
  int c0 = (int)lroundf(cx - (far ? 0.75f : 0.6f) * r), c1 = (int)lroundf(cx + (far ? 0.75f : 0.6f) * r);
  int d0 = (int)lroundf(cz - (far ? 0.75f : 0.6f) * r), d1 = (int)lroundf(cz + (far ? 0.75f : 0.6f) * r);
  ballBox(c0, c1, 0, h, d0, d1, h - 1, b);
  if (far) return;
  int y0 = (int)lroundf(0.2f * h), y1 = (int)lroundf(0.8f * h);
  int w0 = (int)lroundf(cx - r), w1 = (int)lroundf(cx + r), e0 = (int)lroundf(cz - r), e1 = (int)lroundf(cz + r);
  ballBox(w0, w1, y0, y1, d0, d1, -1, b);
  ballBox(c0, c1, y0, y1, e0, e1, -1, b);
}

/* The Tile style: seen from straight above the forest is the
 * 2D view's forest tile, black gaps and all, which no shape of leaves could
 * draw. One tree is a plain block a whole square across and TILE_TREE_H
 * tall, and the skin's own image for it is the classic forest tile, sixteen
 * times larger: laid flat over its top, image top to the north, one tile to
 * the square, so that from above it lies exactly where the 2D tile does; and
 * hung down each side, the tile's top row at the block's top edge. Side by
 * side, the blocks make a forest one solid canopy of the tile, as the 2D
 * forest is. White vertices, so the image keeps its own colours. */
#define TILE_TREE_H 0.55f
static Img gForestImg;

static void makeForestImage(void) {
  Sprite s = sprite(FOREST_X, FOREST_Y, 16, 16, 0);
  int N = 16 * TEX_SCALE;
  gForestImg.w = gForestImg.h = N;
  gForestImg.p = malloc((size_t)N * N * 4);
  for (int y = 0; y < N; y++)
    for (int x = 0; x < N; x++) {
      uint8_t *o = &gForestImg.p[(y * N + x) * 4];
      memcpy(o, s.p[y / TEX_SCALE][x / TEX_SCALE], 3);
      o[3] = 255;
    }
}

static void tileTreeBuild(void) {
  static const uint8_t white[4] = {255, 255, 255, 255};
  const float h = TILE_TREE_H;
  /* the top */
  uint32_t a = vtx(-0.5f, h, -0.5f, 0, 1, 0, white, 0, 0);
  uint32_t b = vtx(0.5f, h, -0.5f, 0, 1, 0, white, 1, 0);
  uint32_t c = vtx(0.5f, h, 0.5f, 0, 1, 0, white, 1, 1);
  uint32_t d = vtx(-0.5f, h, 0.5f, 0, 1, 0, white, 0, 1);
  triOut(a, b, c);
  triOut(a, c, d);
  /* the four sides, each left to right as seen from outside, the tile's top
     row along the top edge and as much of it below as the block is tall */
  static const float kSide[4][5] = {
    /* x0 z0 x1 z1 (left to right from outside), normal axis sign */
    {0.5f, -0.5f, -0.5f, -0.5f, -3}, /* north, normal -z */
    {-0.5f, 0.5f, 0.5f, 0.5f, 3},    /* south */
    {0.5f, 0.5f, 0.5f, -0.5f, 1},    /* east, normal +x */
    {-0.5f, -0.5f, -0.5f, 0.5f, -1}, /* west */
  };
  for (int k = 0; k < 4; k++) {
    float nx = fabsf(kSide[k][4]) == 1 ? kSide[k][4] : 0;
    float nz = fabsf(kSide[k][4]) == 3 ? kSide[k][4] / 3 : 0;
    uint32_t p0 = vtx(kSide[k][0], h, kSide[k][1], nx, 0, nz, white, 0, 0);
    uint32_t p1 = vtx(kSide[k][2], h, kSide[k][3], nx, 0, nz, white, 1, 0);
    uint32_t p2 = vtx(kSide[k][2], 0, kSide[k][3], nx, 0, nz, white, 1, h);
    uint32_t p3 = vtx(kSide[k][0], 0, kSide[k][1], nx, 0, nz, white, 0, h);
    triOut(p0, p1, p2);
    triOut(p0, p2, p3);
  }
}

/* The Textured style: the Blocky balls, white, wearing the forest tile as
 * the Tile style's block does. Every face looking up takes the tile laid
 * flat over the square, image top to the north, one tile to the square, so
 * that from straight above the balls' tops show the 2D tile's pixels where
 * they lie (and the forest ground, the same tile, shows between them). Every
 * side takes the tile hung down it as on the Tile block: across it as seen
 * from outside, its top row at the tree's top. No sway, so the tops stay
 * over their pixels. */
static void texturedTree(void) {
  float top = 0;
  for (uint32_t k = 0; k < M->vertCount; k++) top = fmaxf(top, M->verts[k].pos[1]);
  for (uint32_t k = 0; k < M->vertCount; k++) {
    Scene3dVertex *p = &M->verts[k];
    float x = p->pos[0], y = p->pos[1], z = p->pos[2];
    const float *n = p->normal;
    if (n[1] > 0.5f) { p->uv[0] = x + 0.5f; p->uv[1] = z + 0.5f; }
    else if (n[0] > 0.5f) { p->uv[0] = 0.5f - z; p->uv[1] = top - y; }
    else if (n[0] < -0.5f) { p->uv[0] = z + 0.5f; p->uv[1] = top - y; }
    else if (n[2] < -0.5f) { p->uv[0] = 0.5f - x; p->uv[1] = top - y; }
    else { p->uv[0] = x + 0.5f; p->uv[1] = top - y; }
    p->rgba[0] = p->rgba[1] = p->rgba[2] = p->rgba[3] = 255;
  }
}

static uint32_t rtVtx(float x, float y, float z, float nx, float ny, float nz, uint32_t rgb) {
  uint8_t c[4] = {(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb, 255};
  float l = sqrtf(nx * nx + ny * ny + nz * nz);
  if (l > 1e-9f) { nx /= l; ny /= l; nz /= l; }
  return vtx(x, y, z, nx, ny, nz, c, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
}

static bool buildTree(Scene3dMesh *out, const uint8_t team[4], void *ctx) {
  (void)out;
  TreeJob *t = ctx;
  const float n = 32;
  if (gRoundTrees == 2) {
    (void)team;
    tileTreeBuild();
    /* no sway: the block stays over its square, as the 2D tile does */
    for (uint32_t k = 0; k < M->vertCount; k++) {
      M->verts[k].tag[0] = t->far ? SCENE3D_MATERIAL_LEAVES_FAR : SCENE3D_MATERIAL_LEAVES;
      M->verts[k].tag[1] = SCENE3D_CARRY_SETTLE;
    }
    return true;
  }
  if (gRoundTrees == 1) {
    (void)team;
    roundTreeBuild(t->far, rtVtx, triOut);
    goto tag;
  }
  gridNew(32, 32, 1.0f / n);
  /* the middle block: the one nearest the tile's middle */
  int mid = 0;
  for (int b = 1; b < gBalls; b++)
    if (fabsf(gBallAt[b][0] - 8) + fabsf(gBallAt[b][1] - 8) < fabsf(gBallAt[mid][0] - 8) + fabsf(gBallAt[mid][1] - 8))
      mid = b;
  blockBall(n / 2, n / 2, BALL_MID_D / 2 * n, t->far, 2);
  for (int b = 0, k = 0; b < gBalls; b++) {
    if (b == mid) continue;
    float wx = gBallAt[b][0] - gBallAt[mid][0], wz = gBallAt[b][1] - gBallAt[mid][1];
    float l = sqrtf(wx * wx + wz * wz);
    if (l < 1e-3f) continue;
    blockBall(n / 2 + BALL_OUT_AT * n * wx / l, n / 2 + BALL_OUT_AT * n * wz / l, BALL_OUT_D / 2 * n, t->far,
              k + (k >= 2));
    k++;
  }
  gNoBottom = 1;
  meshBlocks(team);
  if (gRoundTrees == 3) {
    /* A mat over the whole square just off the ground, under the balls, so
       that between them the tile shows on the mat and not the forest
       floor's blend at the square's edge. */
    static const uint8_t white[4] = {255, 255, 255, 255};
    const float y = 0.01f;
    uint32_t a = vtx(-0.5f, y, -0.5f, 0, 1, 0, white, 0, 0), b = vtx(0.5f, y, -0.5f, 0, 1, 0, white, 0, 0);
    uint32_t c = vtx(0.5f, y, 0.5f, 0, 1, 0, white, 0, 0), d = vtx(-0.5f, y, 0.5f, 0, 1, 0, white, 0, 0);
    triOut(a, b, c);
    triOut(a, c, d);
    texturedTree();
    for (uint32_t k = 0; k < M->vertCount; k++) {
      M->verts[k].tag[0] = t->far ? SCENE3D_MATERIAL_LEAVES_FAR : SCENE3D_MATERIAL_LEAVES;
      M->verts[k].tag[1] = SCENE3D_CARRY_SETTLE;
    }
    return true;
  }
tag:
  /* Every vertex sways as leaves by its height, and carries
   * SCENE3D_CARRY_SETTLE: the far crown is the same tree in bigger blocks or
   * fewer faces, so the whole tree settles into it (SKINS_3D.md, Trees). */
  for (uint32_t k = 0; k < M->vertCount; k++) {
    M->verts[k].tag[0] = t->far ? SCENE3D_MATERIAL_LEAVES_FAR : SCENE3D_MATERIAL_LEAVES;
    M->verts[k].tag[1] = swayOf(M->verts[k].pos[1], 0.35f) + SCENE3D_CARRY_SETTLE;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Ground images                                                       */
/* ------------------------------------------------------------------ */

#define GROUND_SCALE 16

/* The one brown every wall and building is built in: sides, bevels and
 * tops alike, with no colour of its own for any face, so that all their
 * light and dark comes from the 3D view's sun, sky and shadows.
 * --brown sets it; the built-in is fitted with the sun, so that
 * under SunBearing 67.5 and SunHeight 45 the building squares come out, on
 * average, as bright as the classic tiles: the chequer's blend (#806048)
 * times 0.859, 0.823 and 0.806 by channel. */
static uint8_t kBrown[4] = {0x6e, 0x4f, 0x3a, 255};

/* Set while a ground is written as one solid colour: the average of the
 * tile's pixels, with no pattern (the wall tops: the 2D chequer's blend). */
static int gGroundSolid;
/* With gGroundSolid, the colour to write in place of the tile's average. */
static const uint8_t *gGroundBrown;

/* Set while a ground is written with its top and bottom rows (a road
 * tile's kerbs) taken from this row of the tile instead, or -1. */
static int gEdgeRowsFrom = -1;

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
      int row = r0 + j % (r1 - r0);
      if (gEdgeRowsFrom >= 0 && (row == 0 || row == 15)) row = gEdgeRowsFrom;
      const uint8_t *c = s.p[row][i];
      memcpy(t[j][i], c, 3);
      if (waterTo && isWater(c)) memcpy(t[j][i], waterTo, 3);
      if (isKey(c)) memset(t[j][i], 0, 3);
      for (int k = 0; k < 3; k++) if (t[j][i][k] > key[k]) key[k] = t[j][i][k];
    }
  if (gGroundSolid && gGroundBrown) {
    memcpy(key, gGroundBrown, 3);
    for (int j = 0; j < 16; j++)
      for (int i = 0; i < 16; i++) memcpy(t[j][i], key, 3);
  } else if (gGroundSolid) {
    int sum[3] = {0, 0, 0};
    for (int j = 0; j < 16; j++)
      for (int i = 0; i < 16; i++)
        for (int k = 0; k < 3; k++) sum[k] += t[j][i][k];
    for (int k = 0; k < 3; k++) key[k] = (uint8_t)((sum[k] + 128) / 256);
    for (int j = 0; j < 16; j++)
      for (int i = 0; i < 16; i++) memcpy(t[j][i], key, 3);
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
  /* Under Tile and Textured trees the forest floor is never seen: the block
     or the tree's mat covers its square, wearing the forest tile itself. But
     the 3D view blends a square's ground softly into its neighbours', so a
     forest-tile floor would show as a fading band over the grass beside the
     forest. There the floor is the grass tile and the grass colour, so the
     blend is grass into grass and every grass square is grass to its edge,
     as in 2D. */
  if (gRoundTrees >= 2)
    groundFrom("forest_floor", 32, 16, NULL, 0, 16, NULL, NULL, "ForestFloor");
  else
    groundFrom("forest_floor", 48, 16, NULL, 0, 16, NULL, NULL, "ForestFloor");
  /* The shore image is also the bed seen through every river and the sea
     (it multiplies RiverBed and SeaBed). The grass tile there would show
     its dots and square edges inside the water, so it is one solid colour:
     the grass tile's blend for the strip along the shore, and a plain bed
     under the water. */
  gGroundSolid = 1;
  groundFrom("shore", 32, 16, NULL, 0, 16, NULL, NULL, "Shore");
  gGroundSolid = 0;
  /* there are no cliffs in 2D: the rubble tile */
  groundFrom("rock", 64, 16, NULL, 0, 16, NULL, NULL, "Rock");
  /* the east-west road and its dashes, which the 3D view turns to run
     along every straight road. Its kerb rows are asphalt: the 3D view
     stands its own kerb along each side the road does not go on from
     (RoadTile), as the 2D tiles have one only there */
  gEdgeRowsFrom = 1;
  groundFrom("road", 0, 0, NULL, 0, 16, NULL, road, "Road BridgeEdge");
  gEdgeRowsFrom = -1;
  /* the 2D view's solid road, no line, for a square in a two by two block
     of road or one by itself (it multiplies Road too) */
  groundFrom("road_solid", 160, 0, NULL, 0, 16, road, NULL, "");
  groundFrom("paving", 160, 0, NULL, 0, 16, NULL, NULL, "Paving");
  /* the walls, their foot, their tops and a filled block's flat roof: all
     the one brown (kBrown), solid, so their light and dark is the 3D
     view's own */
  gGroundSolid = 1;
  gGroundBrown = kBrown;
  groundFrom("wall", 272, 16, NULL, 0, 16, NULL, wall, "Wall WallFoot");
  groundFrom("wall_top", 272, 16, NULL, 0, 16, NULL, NULL, "WallTop");
  groundFrom("roof", 272, 16, NULL, 0, 16, NULL, NULL, "Roof");
  gGroundBrown = NULL;
  gGroundSolid = 0;
  /* the shot building */
  groundFrom("half_wall", 128, 16, NULL, 0, 16, NULL, NULL, "HalfWall");
  groundFrom("half_wall_top", 128, 16, NULL, 0, 16, NULL, NULL, "HalfWallTop");
  /* the east-west bridge, over the road's key (it multiplies Road). Only
     its tarmac rows (3 to 12): the tile's top and bottom rows are its rails
     with water between the posts, which on the deck would stand at the
     deck's height. The 3D rails are their own model, and past them the
     real water shows at the river's level. */
  groundFrom("bridge_deck", 384, 0, black, 3, 13, road, NULL, "");
  /* its rail of posts */
  groundFrom("bridge_rail", 256, 0, black, 0, 3, NULL, NULL, "BridgeRail");
  groundFrom("bridge_pier", 256, 0, black, 0, 3, NULL, NULL, "BridgePier");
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
 *     side and a 0.12 square at each such corner. With --slopes (the
 *     default) the skin's RoofRim makes the strip half a square wide, and
 *     parapet_hip_w and parapet_hip_e give a side that ends at an outside
 *     corner a hipped end. With --steps neither is written, and the two
 *     sides' slopes cross at an outside corner.
 *
 * So lone buildings and lines one square thick are the classic tiles' full
 * pyramids, ridges, hipped ends, corners, T's and crosses, with their eave
 * half a square up. A filled block has a flat top at the 3D view's building
 * height (1.0).
 *
 * With --slopes (the default) a block's open sides are 45 degree bevels
 * from an eave half a square up (BS_RIM), and a line's ridge stands at 1.0
 * on the square's half line, so that where one runs into a block its ridge
 * meets the block's roof edge end to end. With --steps a block has two
 * pixel steps down to an eave two sixteenths under 1.0, and a line's roof
 * rises a thirty-second of a square for each pixel in from its eave.
 *
 * Every face is the one brown (kBrown), with bricks laid over the walls
 * and, with --slopes, over the slopes looking south (WallBricks). With
 * --slopes every roof seam is a black pipe (the seams, below). The tiles'
 * four facings (lit tan to the east, dark red to the west and so on) are
 * not copied: the game turns a piece a quarter at a time to fit it, so a
 * face coloured for the east would face north as often as east. The 3D
 * view's own light shades each slope by where it faces. */

#define B_EAVE 14   /* the eave, in steps of a sixteenth */
#define B_STEP (1.0f / 16)
#define B_RIM 0.12f /* the 3D view's strip along a block's open side */
/* With --slopes a filled block's open side is a bevel half a square wide
 * (BS_RIM, written as the skin's RoofRim, so the 3D view's flat roof lies
 * inside it), rising at 45 degrees from the eave, half a square under the
 * roof, to the roof. Half, as a line one square thick has its ridge on the
 * square's half line: the flat roof's edge and its pipe lie
 * on that same line on every piece, so where a line runs into a block its
 * ridge meets the block's roof edge end to end, and an inside corner's
 * pipes meet the ridge too. gRim and gEave are the strip's width and the
 * eave's height in the style the skin is made in (main sets them). */
#define BS_RIM 0.5f
static float gRim, gEave;
/* The walls: a square of a line one square thick has its eave where
 * a filled block's is, half a square up (BS_RIM), and its roof rises
 * W_RISE levels for each pixel in from the eave. At two levels (a
 * sixteenth) the slopes stand at 45 degrees, steep enough for the east sun
 * to light them as the 2D bevel is drawn: bright east faces, dark west
 * ones. The ridge, eight pixels in on the square's half line, then stands
 * half a square over the eave: at 1.0, a filled block's flat roof. So
 * where a line runs into a block, its ridge and its slopes meet the
 * block's roof edge and slopes end to end, at one height, with no step. */
#define W_UP (1.0f / 32)  /* one level of a wall piece, up */
#define W_RISE 2          /* levels of W_UP the roof rises for each pixel */
#define W_EAVE 16         /* the eave, in levels of W_UP: 1/2 */

static uint8_t kBlack[4], kDark[4], kMid[4], kTan[4], kFoot[4];

/* The bricks: the 2D tiles' chequer, as the south slope of a wall tile
 * draws it (the slope's brown and the dark red a pixel at a time), as an
 * image a square across (sixteen pixels to a tile pixel, as the ground
 * images are). Its light cells are white, so a face in the brown keeps it,
 * and its dark cells the dark red over the slope's brown. The dark cells
 * are where the tiles have them: where a pixel's across and down, added,
 * are even. The skin's WallBricks lays it on every face marked as brick
 * (all the brown, no seam) by where the face lies in the world: on the
 * upright walls, and flat from above on the slopes looking south, as the
 * 2D tiles chequer only those. The other slopes and the seams take the
 * white cell next to the top left corner. */
static Img gWallImg;
#define WHITE_U (3.0f / 32)
#define WHITE_V (1.0f / 32)

static void makeWallImage(void) {
  int N = 16 * TEX_SCALE;
  uint8_t ratio[3];
  for (int k = 0; k < 3; k++) {
    int v = kMid[k] ? (kDark[k] * 255 + kMid[k] / 2) / kMid[k] : 255;
    ratio[k] = (uint8_t)(v > 255 ? 255 : v);
  }
  gWallImg.w = gWallImg.h = N;
  gWallImg.p = malloc((size_t)N * N * 4);
  for (int y = 0; y < N; y++)
    for (int x = 0; x < N; x++) {
      uint8_t *o = &gWallImg.p[(y * N + x) * 4];
      int darkCell = (((x / TEX_SCALE) + (y / TEX_SCALE)) & 1) == 0;
      for (int k = 0; k < 3; k++) o[k] = darkCell ? ratio[k] : 255;
      o[3] = 255;
    }
}

/* Marks the faces in the brown from vertex `first` on as brick, for the
 * skin's WallBricks to lay the bricks on (SCENE3D_PIECE_BRICK_U): their
 * place, without it, the white cell. Every other vertex (the seams) takes
 * the white cell. */
static void layWalls(uint32_t first) {
  for (uint32_t i = first; i < M->vertCount; i++) {
    Scene3dVertex *v = &M->verts[i];
    int brick = same(v->rgba, kBrown) && v->tag[0] != SCENE3D_MATERIAL_SEAM;
    v->uv[0] = WHITE_U + (brick ? SCENE3D_PIECE_BRICK_U : 0.0f);
    v->uv[1] = WHITE_V;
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
 * its top the slope's brown, its sides the wall's
 * chequer. A side that joins on to building is closed too: it lies inside
 * the neighbour's own, or against a filled block's taller wall. Levels are
 * W_UP tall (see W_EAVE). */
static void buildWallPiece(void *ctx) {
  const WallJob *w = ctx;
  gridNew(16, 16, B_STEP);
  VU = W_UP;
  OY = -YB * VU;
  OX = 0;
  OZ = 0;
  gNoBottom = 1;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      int crease, ring = wallRing(w->joined, i, j, &crease);
      int top = W_EAVE + ring;
      for (int level = -1; level < top; level++) {
        uint8_t c[4];
        (void)crease;
        memcpy(c, kBrown, 4);
        put(i, level, j, c, MT_PLAIN, 0);
      }
    }
  static const uint8_t anyTeam[4] = {200, 40, 40, 255};
  meshBlocks(anyTeam);
  layWalls(0);
}

/* A block's open side, as the north side: the wall, chequered a pixel at a
 * time from its footing to the eave, its top course the slope's brown. And
 * a face from the eave to the top gRim in, which the slope in front of it
 * hides, but which closes the eave under the classic tiles' flat roof when
 * the 3D view draws the ground from the tile sheet (the side pieces alone
 * are used there). */
static void pipeXYZ(float x0, float y0, float z0, float x1, float y1, float z1);

static void buildFacade(void *ctx) {
  (void)ctx;
  const float e = gEave;
  rect(2, -1, 0, 0, 1, -B_STEP, 2 * B_STEP, kBrown);
  rect(2, -1, 0, 0, 1, 2 * B_STEP, e - B_STEP, kBrown);
  rect(2, -1, 0, 0, 1, e - B_STEP, e, kBrown);
  rect(2, -1, gRim, gRim, 1 - gRim, e, 1.0f, kBrown);
  /* the foot's seam, where the wall meets the ground (the eave's is the
     slope's) */
  pipeXYZ(0, 0, 0, 1, 0, 0);
  layWalls(0);
}

/* The slope along a block's open side, as the north side, across the
 * whole side: two pixel steps up from the eave, then the rise to the top. */
static void buildBlockSlope(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP, s = B_STEP, z1 = B_STEP, z2 = B_RIM;
  rect(1, 1, e, 0, 1, 0, z1, kBrown);
  rect(2, -1, z1, 0, 1, e, e + s, kBrown);
  rect(1, 1, e + s, 0, 1, z1, z2, kBrown);
  rect(2, -1, z2, 0, 1, e + s, 1.0f, kBrown);
  rect(2, 1, z2, 0, 1, e, e + s, kBrown);
  rect(0, -1, 0, e, e + s, z1, z2, kBrown);
  rect(0, 1, 1, e, e + s, z1, z2, kBrown);
}

/* An inside corner of a block, as the north west: the slopes of the two
 * sides it lies between run round it, a valley from the low corner pixel. */
static void buildInsideCorner(void *ctx) {
  (void)ctx;
  const float e = B_EAVE * B_STEP, s = B_STEP, z1 = B_STEP, z2 = B_RIM;
  rect(1, 1, e, 0, z1, 0, z1, kBrown);
  rect(1, 1, e + s, z1, z2, 0, z2, kBrown);
  rect(1, 1, e + s, 0, z1, z1, z2, kBrown);
  rect(0, -1, z1, e, e + s, 0, z1, kBrown);
  rect(2, -1, z1, 0, z1, e, e + s, kBrown);
  rect(0, -1, z2, e + s, 1.0f, 0, z2, kBrown);
  rect(2, -1, z2, 0, z2, e + s, 1.0f, kBrown);
  rect(0, -1, 0, 0.5f, e, 0, z1, kBrown);
  rect(0, -1, 0, 0.5f, e + s, z1, z2, kBrown);
  rect(2, -1, 0, 0, z1, 0.5f, e, kBrown);
  rect(2, -1, 0, z1, z2, 0.5f, e + s, kBrown);
}

/* parapet_corner: the side slopes, which meet (or with --steps cross) at an
 * outside corner, cover every corner it is put at, so it draws only one
 * small triangle inside the building where it is never seen (a piece must
 * draw something). It must be given, or the 3D view puts its own parapet
 * there. */
static void buildHidden(void *ctx) {
  (void)ctx;
  uint32_t a = vtx(0.05f, 0.5f, 0.05f, 0, 1, 0, kBrown, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  uint32_t b = vtx(0.07f, 0.5f, 0.05f, 0, 1, 0, kBrown, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  uint32_t c = vtx(0.05f, 0.5f, 0.07f, 0, 1, 0, kBrown, SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  triOut(a, b, c);
}

/* ---- true sloped faces, the skin's choice ----
 * The buildings are written with every slope a true sloped face in place of
 * the pixel steps: each pixel of a roof is a flat face whose corners stand
 * as high as the classic tile's distance from open ground says there (no
 * longer counted in whole pixels), split along the crease where one runs
 * through it, in the same colours. From above, pixel steps show only their
 * flat tops, all lit alike; sloped faces turn to the light, so the sun in
 * the east lights the east slopes and leaves the west ones dark, as the
 * classic tiles are drawn. --steps writes the pixel steps instead. */
static int gSlopes = 1;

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

static float slopeY(unsigned joined, float x, float z) { return (W_EAVE + W_RISE * wallDist(joined, x, z)) * W_UP; }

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

/* ---- the seams ----
 * Every seam of a wall or a building, wherever two of its
 * faces meet at an angle (eaves, ridges, hips, valleys, where a slope meets
 * a flat top, upright corners, the foot where a wall meets the ground), is
 * a black line one classic pixel wide, and the same everywhere. Each is a
 * true pipe along the seam, centred on it: eight sided, a sixteenth of a
 * square across (so seen from above it is the 2D tiles' one pixel line),
 * black, with a ball as wide at every end so that runs meeting at a corner
 * join with no gap and no bulge. No line is painted on any face. */
#define PIPE_R (1.0f / 32)
#define PIPE_SIDES 8
#define PIPE_PI 3.14159265f

static float gJoint[256][3];
static int gJoints;

/* A ball of the pipe's width at p, once however many pipes end there. */
static void pipeJoint(const float p[3]) {
  for (int k = 0; k < gJoints; k++)
    if (fabsf(gJoint[k][0] - p[0]) < 1e-4f && fabsf(gJoint[k][1] - p[1]) < 1e-4f &&
        fabsf(gJoint[k][2] - p[2]) < 1e-4f)
      return;
  if (gJoints < 256) memcpy(gJoint[gJoints++], p, sizeof(float) * 3);
  enum { RINGS = 4 };
  uint32_t ring[RINGS + 1][PIPE_SIDES];
  for (int r = 0; r <= RINGS; r++) {
    float a = PIPE_PI * r / RINGS, y = cosf(a), s = sinf(a);
    for (int k = 0; k < PIPE_SIDES; k++) {
      float b = 2.0f * PIPE_PI * k / PIPE_SIDES;
      float n[3] = {s * cosf(b), y, s * sinf(b)};
      ring[r][k] = vtx(p[0] + PIPE_R * n[0], p[1] + PIPE_R * n[1], p[2] + PIPE_R * n[2], n[0], n[1], n[2], kBlack,
                       SCENE3D_UV_NONE, SCENE3D_UV_NONE);
    }
  }
  for (int r = 0; r < RINGS; r++)
    for (int k = 0; k < PIPE_SIDES; k++) {
      int k1 = (k + 1) % PIPE_SIDES;
      if (r > 0) triOut(ring[r][k], ring[r][k1], ring[r + 1][k]);
      if (r < RINGS - 1) triOut(ring[r][k1], ring[r + 1][k1], ring[r + 1][k]);
    }
}

/* A pipe from a to b, with its two balls. Its vertices are
 * SCENE3D_MATERIAL_SEAM, carrying its radius, so that far off the 3D view
 * draws it no thinner than about a pixel. */
static void pipeTube(const float a[3], const float b[3]);

static void pipe(const float a[3], const float b[3]) {
  float mat = MAT, carry = CARRY;
  MAT = SCENE3D_MATERIAL_SEAM;
  CARRY = PIPE_R;
  pipeTube(a, b);
  MAT = mat;
  CARRY = carry;
}

static void pipeTube(const float a[3], const float b[3]) {
  float t[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  float l = sqrtf(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
  if (l < 1e-5f) return;
  for (int k = 0; k < 3; k++) t[k] /= l;
  /* two ways square to the pipe */
  float h[3] = {0, 1, 0};
  if (fabsf(t[1]) > 0.9f) { h[0] = 1; h[1] = 0; }
  float u[3] = {t[1] * h[2] - t[2] * h[1], t[2] * h[0] - t[0] * h[2], t[0] * h[1] - t[1] * h[0]};
  float ul = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
  for (int k = 0; k < 3; k++) u[k] /= ul;
  float v[3] = {t[1] * u[2] - t[2] * u[1], t[2] * u[0] - t[0] * u[2], t[0] * u[1] - t[1] * u[0]};
  uint32_t ia[PIPE_SIDES], ib[PIPE_SIDES];
  for (int k = 0; k < PIPE_SIDES; k++) {
    float c = cosf(2.0f * PIPE_PI * k / PIPE_SIDES), s = sinf(2.0f * PIPE_PI * k / PIPE_SIDES);
    float n[3] = {c * u[0] + s * v[0], c * u[1] + s * v[1], c * u[2] + s * v[2]};
    ia[k] = vtx(a[0] + PIPE_R * n[0], a[1] + PIPE_R * n[1], a[2] + PIPE_R * n[2], n[0], n[1], n[2], kBlack,
                SCENE3D_UV_NONE, SCENE3D_UV_NONE);
    ib[k] = vtx(b[0] + PIPE_R * n[0], b[1] + PIPE_R * n[1], b[2] + PIPE_R * n[2], n[0], n[1], n[2], kBlack,
                SCENE3D_UV_NONE, SCENE3D_UV_NONE);
  }
  for (int k = 0; k < PIPE_SIDES; k++) {
    int k1 = (k + 1) % PIPE_SIDES;
    triOut(ia[k], ia[k1], ib[k]);
    triOut(ia[k1], ib[k1], ib[k]);
  }
  pipeJoint(a);
  pipeJoint(b);
}

static void pipeXYZ(float x0, float y0, float z0, float x1, float y1, float z1) {
  float a[3] = {x0, y0, z0}, b[3] = {x1, y1, z1};
  pipe(a, b);
}

/* The creases of a wall piece's roof: wherever its height (slopeY) bends.
 * Found, not listed, so every wall shape gets them alike: each step of
 * half a pixel across, down or on either diagonal is a crease if the roof
 * bends across it at its quarter, half and three quarter points; the
 * steps are then joined into straight runs, one pipe each. Steps along the
 * square's own edges are not creases (they are eaves or joins). */
static int wallBends(unsigned joined, float x, float z, float nx, float nz) {
  const float d = 0.2f;
  float y0 = slopeY(joined, x - nx * d, z - nz * d), y1 = slopeY(joined, x, z), y2 = slopeY(joined, x + nx * d, z + nz * d);
  return fabsf(y0 + y2 - 2 * y1) > 1e-4f;
}

static const int kWay[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};

/* How much the roof rises over the half pixel step from lattice point
 * (a, b) the way w. */
static float stepRise(unsigned joined, int a, int b, int w) {
  return slopeY(joined, 0.5f * (a + kWay[w][0]), 0.5f * (b + kWay[w][1])) - slopeY(joined, 0.5f * a, 0.5f * b);
}

static void wallCreases(unsigned joined) {
  enum { G = 32 };            /* half pixels across */
  static unsigned char on[4][G + 1][G + 1];
  memset(on, 0, sizeof on);
  for (int w = 0; w < 4; w++) {
    float l = sqrtf((float)(kWay[w][0] * kWay[w][0] + kWay[w][1] * kWay[w][1]));
    float nx = -kWay[w][1] / l, nz = kWay[w][0] / l;
    for (int a = 0; a <= G; a++)
      for (int b = 0; b <= G; b++) {
        int a1 = a + kWay[w][0], b1 = b + kWay[w][1];
        if (a1 < 0 || a1 > G || b1 < 0 || b1 > G) continue;
        if (w == 0 && (b == 0 || b == G)) continue;
        if (w == 1 && (a == 0 || a == G)) continue;
        int all = 1;
        for (int q = 1; q <= 3 && all; q++) {
          float x = 0.5f * (a + (a1 - a) * q / 4.0f), z = 0.5f * (b + (b1 - b) * q / 4.0f);
          all = wallBends(joined, x, z, nx, nz);
        }
        on[w][a][b] = (unsigned char)all;
      }
  }
  /* join the steps into runs, straight in height too: a run stops where
     the step after rises or falls otherwise (a hip at the peak) */
  for (int w = 0; w < 4; w++)
    for (int a = 0; a <= G; a++)
      for (int b = 0; b <= G; b++) {
        if (!on[w][a][b]) continue;
        int pa = a - kWay[w][0], pb = b - kWay[w][1];
        if (pa >= 0 && pa <= G && pb >= 0 && pb <= G && on[w][pa][pb] &&
            fabsf(stepRise(joined, pa, pb, w) - stepRise(joined, a, b, w)) < 1e-5f)
          continue; /* not a run's start */
        int ea = a + kWay[w][0], eb = b + kWay[w][1];
        float rise = stepRise(joined, a, b, w);
        while (ea >= 0 && ea <= G && eb >= 0 && eb <= G && on[w][ea][eb] &&
               fabsf(stepRise(joined, ea, eb, w) - rise) < 1e-5f) {
          ea += kWay[w][0];
          eb += kWay[w][1];
        }
        float x0 = a * 0.5f, z0 = b * 0.5f, x1 = ea * 0.5f, z1 = eb * 0.5f;
        pipeXYZ(x0 / 16, slopeY(joined, x0, z0), z0 / 16, x1 / 16, slopeY(joined, x1, z1), z1 / 16);
      }
}

/* The seams of a wall piece's sides: along every open side its eave (where
 * the wall meets the roof) and its foot (where it meets the ground); an
 * upright at each corner where two open sides meet; and an upright at each
 * inside corner (both sides joined, the square across the corner open),
 * where the walls of the two squares beside it meet. */
static void wallSeams(unsigned joined) {
  const float e = W_EAVE * W_UP;
  static const float kSide[4][4] = {{0, 0, 1, 0}, {1, 0, 1, 1}, {0, 1, 1, 1}, {0, 0, 0, 1}}; /* N E S W */
  static const float kAt[4][2] = {{1, 0}, {1, 1}, {0, 1}, {0, 0}};                         /* NE SE SW NW */
  static const int kCorner[4][2] = {{1, 2}, {2, 4}, {4, 8}, {8, 1}};
  for (int s = 0; s < 4; s++) {
    if (joined & (1u << s)) continue;
    const float *p = kSide[s];
    pipeXYZ(p[0], e, p[1], p[2], e, p[3]);
    pipeXYZ(p[0], 0, p[1], p[2], 0, p[3]);
  }
  for (int c = 0; c < 4; c++) {
    int a = joined & kCorner[c][0], b = joined & kCorner[c][1];
    if ((!a && !b) || (a && b)) pipeXYZ(kAt[c][0], 0, kAt[c][1], kAt[c][0], e, kAt[c][1]);
  }
}

/* A shot wall (a half building): a plain box over the whole square as tall
 * as a wall's eave, its top flat, wearing the classic shot building tile
 * and nothing else: the tile laid over the top as the 2D view draws it,
 * image top to the north, and over each side, its top row along the side's
 * top. The engine never turns it (shot_wall), so from above it is the 2D
 * tile. Its seams are the black pipes of every wall: along the top's four
 * edges and the foot's, and up each corner (with true slopes; the pixel
 * steps draw no seams). The tile is the same for every
 * neighbour, so is the box. */
#define SHOT_X 128
#define SHOT_Y 16

/* The shot tile, sixteen pixels to a tile pixel as the wall image is, in
 * the left half of the image, and white in the right half for the pipes. */
static Img gShotImg;
#define SHOT_WHITE_U 0.75f

static void makeShotImage(void) {
  Sprite s = sprite(SHOT_X, SHOT_Y, 16, 16, 0);
  int N = 16 * TEX_SCALE;
  gShotImg.w = 2 * N;
  gShotImg.h = N;
  gShotImg.p = malloc((size_t)2 * N * N * 4);
  for (int y = 0; y < N; y++)
    for (int x = 0; x < 2 * N; x++) {
      uint8_t *o = &gShotImg.p[(y * 2 * N + x) * 4];
      if (x < N) memcpy(o, s.p[y / TEX_SCALE][x / TEX_SCALE], 3);
      else o[0] = o[1] = o[2] = 255;
      o[3] = 255;
    }
}

static void shotFace(const float p[4][3], const float n[3], const float uv[4][2]) {
  static const uint8_t kWhite[4] = {255, 255, 255, 255};
  uint32_t id[4];
  for (int k = 0; k < 4; k++)
    id[k] = vtx(p[k][0], p[k][1], p[k][2], n[0], n[1], n[2], kWhite, 0.5f * uv[k][0], uv[k][1]);
  triOut(id[0], id[1], id[2]);
  triOut(id[0], id[2], id[3]);
}

static void buildShotWall(void *ctx) {
  (void)ctx;
  const float t = W_EAVE * W_UP, b = -B_STEP;
  /* the top, seen from above: x east, z south, image top at z = 0 */
  {
    float p[4][3] = {{0, t, 0}, {0, t, 1}, {1, t, 1}, {1, t, 0}};
    float n[3] = {0, 1, 0}, uv[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    shotFace(p, n, uv);
  }
  /* each side, seen from outside: u from its left end, v down from its
     top, a world unit to the image */
  for (int d = 0; d < 4; d++) {
    /* the side's left and right ends at its foot, seen from outside */
    static const float kEnds[4][2][2] = {
        {{1, 0}, {0, 0}}, /* north, seen from the north: east on the left */
        {{0, 1}, {1, 1}}, /* south */
        {{1, 1}, {1, 0}}, /* east */
        {{0, 0}, {0, 1}}, /* west */
    };
    static const float kNormal[4][3] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {-1, 0, 0}};
    const float *l = kEnds[d][0], *r = kEnds[d][1];
    float p[4][3] = {{l[0], t, l[1]}, {l[0], b, l[1]}, {r[0], b, r[1]}, {r[0], t, r[1]}};
    float uv[4][2] = {{0, 0}, {0, t - b}, {1, t - b}, {1, 0}};
    shotFace(p, kNormal[d], uv);
  }
  /* the pipes, white in the image so their own black shows; none in the
     pixel steps (--steps), which draw no seams */
  if (!gSlopes) return;
  uint32_t first = M->vertCount;
  for (int c = 0; c < 4; c++) {
    static const float kC[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const float *a = kC[c], *e = kC[(c + 1) & 3];
    pipeXYZ(a[0], t, a[1], e[0], t, e[1]);
    pipeXYZ(a[0], 0, a[1], e[0], 0, e[1]);
    pipeXYZ(a[0], 0, a[1], a[0], t, a[1]);
  }
  for (uint32_t k = first; k < M->vertCount; k++) {
    M->verts[k].uv[0] = SHOT_WHITE_U;
    M->verts[k].uv[1] = 0.5f;
  }
}

static void buildWallPieceSloped(void *ctx) {
  const WallJob *w = ctx;
  const float S = B_STEP, e = W_EAVE * W_UP;
  for (int j = 0; j < 16; j++)
    for (int i = 0; i < 16; i++) {
      float p[4][3] = {{i * S, 0, j * S}, {(i + 1) * S, 0, j * S}, {(i + 1) * S, 0, (j + 1) * S}, {i * S, 0, (j + 1) * S}};
      for (int k = 0; k < 4; k++) p[k][1] = slopeY(w->joined, p[k][0] * 16, p[k][2] * 16);
      float mid = slopeY(w->joined, i + 0.5f, j + 0.5f);
      /* split along the diagonal whose middle stands nearer the pixel's */
      float d02 = fabsf((p[0][1] + p[2][1]) / 2 - mid), d13 = fabsf((p[1][1] + p[3][1]) / 2 - mid);
      float below[3] = {(i + 0.5f) * S, -1, (j + 0.5f) * S};
      if (d02 <= d13) { triC(p[0], p[1], p[2], kBrown, below); triC(p[0], p[2], p[3], kBrown, below); }
      else { triC(p[0], p[1], p[3], kBrown, below); triC(p[1], p[2], p[3], kBrown, below); }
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
      triC(q[0], q[1], q[2], kBrown, in); triC(q[0], q[2], q[3], kBrown, in);
    }
  }
  wallCreases(w->joined);
  wallSeams(w->joined);
  layWalls(0);
}

/* The slope along a block's north side, and its seams: the eave, where the
 * wall below meets it, and the line where it meets the flat top. hip is
 * -1 for parapet_hip_w (the west end hipped: the west side is open too and
 * its own hipped slope meets this one on the diagonal), 1 for
 * parapet_hip_e, 0 for parapet_side (both ends run on). */
static void blockSlope(int hip) {
  const float e = gEave, z2 = gRim;
  float x0 = hip < 0 ? z2 : 0, x1 = hip > 0 ? 1 - z2 : 1;
  float a[3] = {0, e, 0}, b[3] = {1, e, 0}, c[3] = {x1, 1, z2}, d[3] = {x0, 1, z2};
  float in[3] = {0.5f, 0.5f, 0.5f};
  triC(a, b, c, kBrown, in); triC(a, c, d, kBrown, in);
  /* the ends that run on: closed under the slope; the back, under the top */
  float a0[3] = {0, e, z2}, b0[3] = {1, e, z2}, d0[3] = {x0, e, z2}, c0[3] = {x1, e, z2};
  if (hip >= 0) triC(a, d, a0, kBrown, in);
  if (hip <= 0) triC(b, c, b0, kBrown, in);
  float back[3] = {0.5f, 0.9f, 0};
  triC(d0, c0, c, kBrown, back); triC(d0, c, d, kBrown, back);
  pipe(a, b);
  pipe(d, c);
  if (hip < 0) pipe(a, d);
  if (hip > 0) pipe(b, c);
  layWalls(0);
}

static void buildBlockSlopeSloped(void *ctx) { (void)ctx; blockSlope(0); }
static void buildHipWest(void *ctx) { (void)ctx; blockSlope(-1); }
static void buildHipEast(void *ctx) { (void)ctx; blockSlope(1); }

/* corner_outer, made at the north west corner where both sides are open:
 * the hipped slopes (parapet_hip_w and _e) meet over it; it adds the
 * upright corner's seam, from the ground to the eave. */
static void buildOuterCorner(void *ctx) {
  (void)ctx;
  pipeXYZ(0, 0, 0, 0, gEave, 0);
}

static void buildInsideCornerSloped(void *ctx) {
  (void)ctx;
  const float e = gEave, z2 = gRim;
  float o[3] = {0, e, 0}, x1[3] = {z2, 1, 0}, xz[3] = {z2, 1, z2}, z1[3] = {0, 1, z2};
  float below[3] = {0.06f, 0, 0.06f};
  triC(o, x1, xz, kBrown, below);
  triC(o, xz, z1, kBrown, below);
  float in[3] = {0.5f, 0.5f, 0.5f};
  float lo0[3] = {0, 0.5f, 0}, loX[3] = {z2, 0.5f, 0}, loZ[3] = {0, 0.5f, z2};
  triC(lo0, loX, x1, kBrown, in); triC(lo0, x1, o, kBrown, in);
  triC(lo0, loZ, z1, kBrown, in); triC(lo0, z1, o, kBrown, in);
  /* the seams: the valley on the diagonal, the two slopes' top lines carried
     round the corner, and the upright where the two squares' walls beside
     it meet, from the ground to the eave */
  pipe(o, xz);
  pipe(x1, xz);
  pipe(z1, xz);
  pipeXYZ(0, 0, 0, 0, e, 0);
  layWalls(0);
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
  gJoints = 0;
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
  /* the sloped style's slopes wear the bricks too (WallBricks) */
  const Img *slopeImg = gSlopes ? &gWallImg : NULL;
  writePiece(SCENE3D_PIECE_PARAPET_SIDE, gSlopes ? buildBlockSlopeSloped : buildBlockSlope, NULL, slopeImg);
  writePiece(SCENE3D_PIECE_PARAPET_CORNER, buildHidden, NULL, NULL);
  if (gSlopes) {
    writePiece(SCENE3D_PIECE_PARAPET_HIP_W, buildHipWest, NULL, slopeImg);
    writePiece(SCENE3D_PIECE_PARAPET_HIP_E, buildHipEast, NULL, slopeImg);
    writePiece(SCENE3D_PIECE_CORNER_OUTER, buildOuterCorner, NULL, NULL);
  }
  writePiece(SCENE3D_PIECE_CORNER_INNER, gSlopes ? buildInsideCornerSloped : buildInsideCorner, NULL, slopeImg);
  makeShotImage();
  writePiece(SCENE3D_PIECE_SHOT_WALL, buildShotWall, NULL, &gShotImg);
  printf("%d building pieces, %d triangles in all\n", gPieceFiles, gPieceTris);
}

/* ------------------------------------------------------------------ */
/* skin.ini                                                            */
/* ------------------------------------------------------------------ */

static const char *kIni =
  "[Skin]\n"
  "Name=Classic 3D\n"
  "Notes=The classic pixel art stood up as blocks in the 3D view, with the Classic (smooth) tank and buildings that slope as the classic tiles draw them. The 2D art is the game's own.\n"
  "\n"
  "; The 3D view only: no 2D sprites, so the 2D view keeps the classic art.\n"
  "; Colours from the classic tile sheet.\n"
  "[Scene3d]\n"
  "; the sky: bright blue, clear round the sun, the far side from it\n"
  "; all cloud, one side a fade from white to blue, the other blue with more\n"
  "; clouds further from the sun; the whole layout turned (SkyBearing) so its\n"
  "; clear part faces the sun, which stands just where the light comes from;\n"
  "; a pale full moon (3d/sky_south.png) 25 degrees up opposite the sun, seen\n"
  "; through thin cloud and in the gaps round it\n"
  "SkyTop=#1e78ff\n"
  "SkyHorizon=#6cb4ff\n"
  "Clouds=#ffffff\n"
  "NorthMark=#fff4d8\n"
  "NorthMarkSize=4\n"
  "NorthMarkGlow=1\n"
  "NorthMarkHeight=45\n"
  "SouthMarkSize=5\n"
  "SouthMarkGlow=0\n"
  "SouthMarkHeight=25\n"
  "SkyBrightening=0\n"
  "CloudsSouth=1\n"
  "; the sun and its light from east north east, 45 degrees up:\n"
  "; the height fitted at that bearing against the classic building tiles\n"
  "; (top-down, scored on the 8 bevel ways' brightness); shadows fall to the\n"
  "; west south west; the sun's disc and the sky's clear part stand there too\n"
  "SunBearing=67.5\n"
  "SunHeight=45\n"
  "SkyMarkBearing=67.5\n"
  "SkyBearing=67.5\n"
  "; the light bent (SunCurve) so the 45 degree wall slopes come out as the 2D\n"
  "; bevel: east faces as much brighter than a flat top as the tile's tan, west\n"
  "; faces dark. Sun and SkyLight keep level ground, flat tops and cast shadows\n"
  "; as bright as with no SunCurve; Shadow 1 leaves a shadow only the sky's light\n"
  "Sun=#b6b6b6\n"
  "SkyLight=#7c7c7c\n"
  "Shadow=1\n"
  "SunCurve=2.75\n"
  "; the haze the sky's horizon colour, and the sea below the horizon run under\n"
  "; the far map and hazed as the ground is (HorizonSea), so the drawn map, the\n"
  "; far map and the sea outside it all fade into the one horizon\n"
  "Haze=#6cb4ff\n"
  "HorizonSea=On\n"
  "; the water as the 2D tiles show it: rivers and the deep sea the same light\n"
  "; clear blue, each bed the same so neither shows mottled, and the deep sea\n"
  "; told by the 2D tile's blue dots, small bumps where the tile has them\n"
  "; (SeaDots; the colour is chosen to match the 2D tile's once drawn through\n"
  "; the 3D view's water and its light); the sea beyond the map comes out as\n"
  "; the drawn sea\n"
  "FarSea=#008dac\n"
  "River=#007a95\n"
  "DeepSea=#007a95\n"
  "Foam=#a5a5a5\n"
  "RiverBed=#007a95\n"
  "SeaBed=#007a95\n"
  "SeaDots=#0000d5\n"
  "; roads laid as the 2D tiles: asphalt to the square's edges, the line\n"
  "; only the image's, and a raised kerb where the road does not go on\n"
  "RoadTile=On\n"
  "; a bridge's rail as the 2D tile's row of posts\n"
  "BridgePosts=On\n"
  "; a crater as the 2D tile: a square pit, the land level to its edge\n"
  "CraterTile=On\n"
  "; a shore as the 2D tiles: the land level to its square's edge, the bank\n"
  "; inside the water's square\n"
  "ShoreTile=On\n"
  "; the 2D tiles' bricks on the buildings' walls and south slopes\n"
  "WallBricks=On\n"
  "RoadLines=#000000\n"
  "Kerb=#805f40\n"
  "BasePad=#000000\n"
  "ForestShade=#001808\n"
  "RockFoot=#808080\n"
  "Earth=#402020\n"
  "Unseen=#000000\n"
  "; building and harvesting show at once, and the ground comes into sight five times as fast\n"
  "BuildWork=Off\n"
  "; no grid line along the edges of the water's squares: 2D water has none\n"
  "WaterGrid=Off\n"
  "; and none on a filled block's flat top or any other built top: those\n"
  "; are one even colour, lighter or darker only by the light\n"
  "RoofGrid=Off\n"
  "; the faint grid only where the player turns it on, and then lighter\n"
  "; than the black tarmac and grass so it shows on them\n"
  "Grid=Light\n"
  "PillPickUp=Off\n"
  "RevealSpeed=5\n"
  "; one tree in every forest square, on the forest tile's bright blocks: the\n"
  "; generator's Blocky trees (green balls) or Round ones (crowns on stumps)\n"
  "TreePlanting=Single\n"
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
  "RoofProps=0\n"
  "; the flat roof one even colour, with no tones square to square\n"
  "RoofTones=0\n";

/* The moon due south: a pale full moon, made by moon_image.h. */
static void makeMoon(void) {
  char path[1024];
  snprintf(path, sizeof path, "%s/sky_south.png", gDir);
  if (!moonImageWrite(path, 256)) {
    printf("%s: write failed\n", path);
    gFailures++;
  } else {
    printf("sky_south.png: a full moon, 256 pixels\n");
  }
}

int main(int argc, char **argv) {
  char path[1024];
  int bad = 0;
  for (int i = 3; i < argc; i++) {
    if (strcmp(argv[i], "--slopes") == 0) gSlopes = 1;
    else if (strcmp(argv[i], "--steps") == 0) gSlopes = 0;
    else if (strcmp(argv[i], "--trees=blocky") == 0) gRoundTrees = 0;
    else if (strcmp(argv[i], "--trees=round") == 0) gRoundTrees = 1;
    else if (strcmp(argv[i], "--trees=tile") == 0) gRoundTrees = 2;
    else if (strcmp(argv[i], "--trees=textured") == 0) gRoundTrees = 3;
    else if (strncmp(argv[i], "--brown=#", 9) == 0 && strlen(argv[i]) == 15) {
      unsigned v = (unsigned)strtoul(argv[i] + 9, NULL, 16);
      kBrown[0] = (uint8_t)(v >> 16); kBrown[1] = (uint8_t)(v >> 8); kBrown[2] = (uint8_t)v;
    }
    else bad = 1;
  }
  if (argc < 3 || bad) {
    fprintf(stderr, "usage: classic_3d <tile.bmp> <skin folder> [--slopes|--steps] [--trees=blocky|round|textured|tile] [--brown=#rrggbb]\n");
    return 2;
  }
  gRim = gSlopes ? BS_RIM : B_RIM;
  gEave = gSlopes ? 1.0f - BS_RIM : B_EAVE * B_STEP;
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

  findBalls();
  makeForestImage();
  for (int v = 0; v < 4; v++)
    for (int far = 0; far < 2; far++) {
      TreeJob t = {v, far};
      char name[32];
      snprintf(name, sizeof name, "tree_%d%s", v, far ? "_far" : "");
      writeModel(name, far ? SCENE3D_GLTF_TREE_FAR : SCENE3D_MODEL_TREE, v, buildTree, &t,
                 gRoundTrees >= 2 ? &gForestImg : NULL);
    }

  makeBuildings();
  makeGround();
  makeMoon();
  snprintf(path, sizeof path, "%s/skin.ini", argv[2]);
  f = fopen(path, "w");
  if (!f) { perror(path); return 1; }
  fputs(kIni, f);
  fputs("\n; the ground: each key is its classic tile's brightest colour, and the\n"
        "; image is the tile over it (see groundFrom in the generator)\n", f);
  fputs(gKeys, f);
  fputs(kIniBuildings, f);
  if (gSlopes)
    fprintf(f, "; the strip along a filled block's open side, where its bevel lies\nRoofRim=%.3f\n", BS_RIM);
  fclose(f);
  printf(gFailures ? "%d PROBLEMS\n" : "all files pass the size and tree rules\n", gFailures);
  return gFailures ? 1 : 0;
}
