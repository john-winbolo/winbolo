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
 *Name:          Scene3D Ground
 *Filename:      scene3d_ground.c
 *Purpose:
 *  Turns the map memory into triangle meshes, a chunk at a
 *  time. See scene3d_ground.h.
 *********************************************************/

#include "scene3d_ground.h"

#include <math.h>
#include <string.h>

#include "global.h"
#include "tilenum.h"

#include "scene3d_mesh.h"
#include "scene3d_models.h"

#define PI_F 3.14159265359f

/* Corner order everywhere in this file. */
#define NW 0
#define SW 1
#define SE 2
#define NE 3

/* Squares along one side of a rubble mound's or a crater's patch. */
#define PATCH_CELLS 3

/* Bits kept for each square by scene3dGroundSync. */
#define LOOK_REMEMBERED 0x01
#define LOOK_MINE       0x02

static const uint8_t kWhite[4] = { 255, 255, 255, 255 };
static const uint8_t kRemembered[4] = { SCENE3D_REMEMBERED_R,
                                        SCENE3D_REMEMBERED_G,
                                        SCENE3D_REMEMBERED_B, 255 };
static const uint8_t kEarth[4] = { 116, 94, 68, 255 };
static const uint8_t kFriendly[4] = { 70, 168, 82, 255 };
static const uint8_t kHostile[4] = { 190, 60, 50, 255 };
static const uint8_t kNeutral[4] = { 188, 188, 178, 255 };

/* The models a chunk places many times, built once for each build. */
typedef struct GroundScratch {
  Scene3dMesh tree[SCENE3D_TREE_VARIANTS];
  bool        haveTree[SCENE3D_TREE_VARIANTS];
  Scene3dMesh mine;
  bool        haveMine;
  Scene3dMesh one; /* a pillbox, base or boat, rebuilt for each */
} GroundScratch;

/* One square as the builder reads it. */
typedef struct GroundSquare {
  Scene3dGroundKind kind;
  float             corner[4]; /* surface heights, water level included */
  float             ground[4]; /* the same without the water level */
  int               height;    /* the square's own height units */
  int               mx, my;
} GroundSquare;

Scene3dGroundKind scene3dGroundKindOfTile(uint8_t tile) {
  if (tile == OVERVIEW_UNSEEN) return SCENE3D_GROUND_UNSEEN;
  switch (tile) {
    case BUILDING:
      return SCENE3D_GROUND_BUILDING;
    case RIVER:
      return SCENE3D_GROUND_RIVER;
    case SWAMP:
      return SCENE3D_GROUND_SWAMP;
    case CRATER:
      return SCENE3D_GROUND_CRATER;
    case ROAD:
      return SCENE3D_GROUND_ROAD;
    case FOREST:
      return SCENE3D_GROUND_FOREST;
    case RUBBLE:
      return SCENE3D_GROUND_RUBBLE;
    case GRASS:
      return SCENE3D_GROUND_GRASS;
    case HALFBUILDING:
      return SCENE3D_GROUND_HALF_BUILDING;
    case BOAT:
      return SCENE3D_GROUND_BOAT;
    case PILL_EVIL_15:
      return SCENE3D_GROUND_PILL;
    case BASE_GOOD:
    case BASE_NEUTRAL:
    case BASE_EVIL:
      return SCENE3D_GROUND_BASE;
    default:
      break;
  }
  if (tile >= ROAD_WATER1 && tile <= ROAD_WATER11) return SCENE3D_GROUND_BRIDGE;
  if (tile >= ROAD_HORZ && tile <= ROAD_SIDE4) return SCENE3D_GROUND_ROAD;
  if (tile >= BUILD_SINGLE && tile <= BUILD_MOST4) return SCENE3D_GROUND_BUILDING;
  if (tile >= RIVER_END1 && tile <= RIVER_CORN4) return SCENE3D_GROUND_RIVER;
  if (tile >= DEEP_SEA_SOLID && tile <= DEEP_SEA_SIDE4) return SCENE3D_GROUND_DEEP_SEA;
  if (tile >= PILL_EVIL_14 && tile <= PILL_EVIL_0) return SCENE3D_GROUND_PILL;
  if (tile >= BOAT_0 && tile <= BOAT_8) return SCENE3D_GROUND_BOAT;
  if (tile >= PILL_GOOD_15 && tile <= PILL_GOOD_0) return SCENE3D_GROUND_PILL;
  if (tile >= FOREST_SINGLE && tile <= FOREST_RIGHT) return SCENE3D_GROUND_FOREST;
  if (tile >= CRATER_SINGLE && tile <= CRATER_RIGHT) return SCENE3D_GROUND_CRATER;
  return SCENE3D_GROUND_GRASS;
}

bool scene3dGroundPillOfTile(uint8_t tile, int *armour, bool *friendly) {
  int a;
  bool good;

  if (tile == PILL_EVIL_15) {
    a = 15;
    good = false;
  } else if (tile >= PILL_EVIL_14 && tile <= PILL_EVIL_0) {
    a = PILL_EVIL_0 - tile;
    good = false;
  } else if (tile >= PILL_GOOD_15 && tile <= PILL_GOOD_0) {
    a = PILL_GOOD_0 - tile;
    good = true;
  } else {
    return false;
  }
  if (armour != NULL) *armour = a;
  if (friendly != NULL) *friendly = good;
  return true;
}

bool scene3dGroundIsRemembered(uint8_t flags) {
  return (flags & OVERVIEW_F_LIVE) == 0 || (flags & OVERVIEW_F_HIDDEN) != 0;
}

static bool inMap(int mx, int my) {
  return mx >= 0 && mx < MAP_ARRAY_SIZE && my >= 0 && my < MAP_ARRAY_SIZE;
}

/* The height of the corner of (mx, my) that is cx squares east and cy south
 * of its north west corner. heights is never NULL here. */
static float cornerHeight(const uint8_t *heights, int mx, int my, int cx,
                          int cy) {
  int self = SCENE3D_HEIGHT_AT(heights, mx, my);
  int sum = 0, count = 0;
  int dx, dy;

  for (dy = -1; dy <= 0; dy++) {
    for (dx = -1; dx <= 0; dx++) {
      int x = mx + cx + dx, y = my + cy + dy;
      int value, diff;
      if (!inMap(x, y)) continue;
      value = SCENE3D_HEIGHT_AT(heights, x, y);
      diff = value - self;
      if (diff < 0) diff = -diff;
      if (diff > SCENE3D_CLIFF_STEP) continue;
      sum += value;
      count++;
    }
  }
  /* The square itself is always one of the four, so count is at least 1. */
  return (float)sum / (float)count * SCENE3D_HEIGHT_STEP;
}

void scene3dGroundCornerHeights(const uint8_t *heights, int mx, int my,
                                float corners[4]) {
  if (heights == NULL || !inMap(mx, my)) {
    corners[NW] = corners[SW] = corners[SE] = corners[NE] = 0.0f;
    return;
  }
  corners[NW] = cornerHeight(heights, mx, my, 0, 0);
  corners[SW] = cornerHeight(heights, mx, my, 0, 1);
  corners[SE] = cornerHeight(heights, mx, my, 1, 1);
  corners[NE] = cornerHeight(heights, mx, my, 1, 0);
}

/* Height inside a square at (fx, fz), each 0..1 from its north west corner. */
static float withinSquare(const float corner[4], float fx, float fz) {
  return corner[NW] * (1.0f - fx) * (1.0f - fz) + corner[NE] * fx * (1.0f - fz) +
         corner[SW] * (1.0f - fx) * fz + corner[SE] * fx * fz;
}

float scene3dGroundHeightAt(const uint8_t *heights, float x, float z) {
  float corner[4];
  int mx, my;

  if (heights == NULL) return 0.0f;
  mx = (int)floorf(x);
  my = (int)floorf(z);
  if (!inMap(mx, my)) return 0.0f;
  scene3dGroundCornerHeights(heights, mx, my, corner);
  return withinSquare(corner, x - (float)mx, z - (float)my);
}

/* ---- colours ---- */

typedef uint8_t Rgb[3];

static const Rgb kGrass = { 104, 152, 70 };
static const Rgb kSwamp = { 104, 112, 70 };
static const Rgb kForestFloor = { 62, 104, 52 };
static const Rgb kDirt = { 124, 104, 76 };
static const Rgb kCraterFloor = { 70, 58, 48 };
static const Rgb kRubbleGround = { 132, 118, 100 };
static const Rgb kSand = { 184, 170, 122 };
static const Rgb kBankLow = { 104, 118, 96 };
static const Rgb kAsphalt = { 82, 84, 90 };
static const Rgb kRoadLine = { 214, 208, 182 };
static const Rgb kPad = { 170, 166, 150 };
static const Rgb kRiver = { 58, 132, 186 };
static const Rgb kShallow = { 112, 182, 194 };
static const Rgb kSea = { 26, 72, 138 };
static const Rgb kBrick = { 172, 112, 82 };
static const Rgb kBrickBase = { 112, 78, 62 };
static const Rgb kRoof = { 192, 156, 116 };
static const Rgb kRoofRim = { 136, 92, 70 };
static const Rgb kBrokenTop = { 168, 146, 124 };
static const Rgb kBrokenSide = { 146, 100, 76 };
static const Rgb kDeckKerb = { 168, 164, 154 };
static const Rgb kDeckRail = { 206, 200, 186 };
static const Rgb kDeckUnder = { 112, 108, 102 };

/* ---- reading the map ---- */

static bool isWater(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_DEEP_SEA ||
         kind == SCENE3D_GROUND_BOAT || kind == SCENE3D_GROUND_BRIDGE;
}

/* Whether a road runs on into a square of this kind. */
static bool isRoadLike(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_ROAD || kind == SCENE3D_GROUND_BRIDGE ||
         kind == SCENE3D_GROUND_BASE;
}

/* How far below its ground a square's surface lies. A bridge is water with a
 * deck over it when the ground is painted, and a flat tile when it is drawn
 * from the tile sheet. */
static float levelOfKind(Scene3dGroundKind kind, bool painted) {
  switch (kind) {
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_BOAT:
      return SCENE3D_RIVER_LEVEL;
    case SCENE3D_GROUND_DEEP_SEA:
      return SCENE3D_SEA_LEVEL;
    case SCENE3D_GROUND_BRIDGE:
      return painted ? SCENE3D_RIVER_LEVEL : 0.0f;
    default:
      return 0.0f;
  }
}

/* Reads one square. Off the map and never seen both come back as unseen. */
static void readSquare(GroundSquare *sq, const OverviewMap *om,
                       const uint8_t *heights, bool painted, int mx, int my) {
  float level;
  int i;

  sq->height = 0;
  sq->mx = mx;
  sq->my = my;
  for (i = 0; i < 4; i++) sq->corner[i] = sq->ground[i] = 0.0f;
  if (!inMap(mx, my)) {
    sq->kind = SCENE3D_GROUND_UNSEEN;
    return;
  }
  sq->kind = scene3dGroundKindOfTile(om->tile[mx][my]);
  if (sq->kind == SCENE3D_GROUND_UNSEEN) return;
  level = levelOfKind(sq->kind, painted);
  if (heights != NULL) {
    sq->height = SCENE3D_HEIGHT_AT(heights, mx, my);
    scene3dGroundCornerHeights(heights, mx, my, sq->ground);
  }
  for (i = 0; i < 4; i++) sq->corner[i] = sq->ground[i] + level;
  if (sq->kind == SCENE3D_GROUND_BUILDING ||
      sq->kind == SCENE3D_GROUND_HALF_BUILDING) {
    /* A wall stands on a level footing at its square's lowest corner, so
       the faces below it start where the wall stops. */
    float low = sq->corner[0];
    for (i = 1; i < 4; i++) {
      if (sq->corner[i] < low) low = sq->corner[i];
    }
    for (i = 0; i < 4; i++) sq->corner[i] = low;
  }
}

static uint32_t hashSquare(int mx, int my, uint32_t salt) {
  uint32_t h = (uint32_t)mx * 0x9E3779B1u;
  h ^= (uint32_t)my * 0x85EBCA77u;
  h ^= salt * 0xC2B2AE3Du;
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 12;
  h *= 0x297A2D39u;
  h ^= h >> 15;
  return h;
}

/* 0..1 from a hash's low bits. */
static float hashUnit(uint32_t h) {
  return (float)(h & 0xFFFFu) / 65535.0f;
}

static void tinted(uint8_t out[4], const uint8_t colour[4],
                   const uint8_t tint[4]) {
  int c;
  for (c = 0; c < 4; c++) {
    out[c] = (uint8_t)(((unsigned)colour[c] * tint[c] + 127u) / 255u);
  }
}

/* A colour scaled by `shade` and by the square's tint. */
static void shaded(uint8_t out[4], const Rgb colour, float shade,
                   const uint8_t tint[4]) {
  int c;
  for (c = 0; c < 3; c++) {
    float v = (float)colour[c] * shade * (float)tint[c] / 255.0f;
    out[c] = (uint8_t)(v > 255.0f ? 255.0f : v + 0.5f);
  }
  out[3] = 255;
}

/* The atlas rect for a tile, or NULL when there is none to use. */
static const Scene3dUvRect *rectOf(const Scene3dAtlas *atlas, uint8_t tile) {
  const Scene3dUvRect *r;
  if (atlas == NULL) return NULL;
  r = &atlas->tile[tile];
  if (r->u1 == r->u0 || r->v1 == r->v0) return NULL;
  return r;
}

/* The ground colour a square lends to the corners it shares with its
 * neighbours, so that grass runs into swamp and sand lies along a shore with
 * no hard line. False for a square that lends none: a wall, or nothing seen.
 * Each square is a shade of its own. */
static bool softColour(const GroundSquare *sq, float out[3]) {
  const uint8_t *base;
  float shade;
  int c;

  switch (sq->kind) {
    case SCENE3D_GROUND_UNSEEN:
    case SCENE3D_GROUND_BUILDING:
    case SCENE3D_GROUND_HALF_BUILDING:
      return false;
    case SCENE3D_GROUND_SWAMP:
      base = kSwamp;
      break;
    case SCENE3D_GROUND_FOREST:
      base = kForestFloor;
      break;
    case SCENE3D_GROUND_CRATER:
      base = kDirt;
      break;
    case SCENE3D_GROUND_RUBBLE:
      base = kRubbleGround;
      break;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
    case SCENE3D_GROUND_BRIDGE:
      base = kSand;
      break;
    default:
      base = kGrass;
      break;
  }
  shade = 0.94f + 0.12f * hashUnit(hashSquare(sq->mx, sq->my, 7u));
  for (c = 0; c < 3; c++) out[c] = (float)base[c] * shade;
  return true;
}

/* For each corner, which of the eight neighbours share it: two across an
 * edge (indices into kEdges) and one across the corner itself. */
static const int kCornerShare[4][3] = {
  { 0, 3, 4 }, /* NW: north, west, north west */
  { 1, 3, 7 }, /* SW */
  { 1, 2, 6 }, /* SE */
  { 0, 2, 5 }  /* NE */
};

/* The neighbours across the corners, after the four across the edges. */
static const int kDiagonal[4][2] = {
  { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 }
};

/* The painted ground colour at each corner of a square and at its middle. */
static void groundColours(const GroundSquare *mine, const GroundSquare next[8],
                          const uint8_t tint[4], uint8_t cornerCol[4][4],
                          uint8_t midCol[4]) {
  float own[3], sum[3], other[3];
  Rgb mixed;
  bool haveOwn = softColour(mine, own);
  int c, i, k;

  if (!haveOwn) {
    own[0] = kGrass[0];
    own[1] = kGrass[1];
    own[2] = kGrass[2];
  }
  for (c = 0; c < 4; c++) {
    int count = 1;
    for (k = 0; k < 3; k++) sum[k] = own[k];
    for (i = 0; i < 3; i++) {
      if (softColour(&next[kCornerShare[c][i]], other)) {
        for (k = 0; k < 3; k++) sum[k] += other[k];
        count++;
      }
    }
    for (k = 0; k < 3; k++) mixed[k] = (uint8_t)(sum[k] / (float)count + 0.5f);
    shaded(cornerCol[c], mixed, 1.0f, tint);
  }
  for (k = 0; k < 3; k++) mixed[k] = (uint8_t)(own[k] + 0.5f);
  shaded(midCol, mixed, 1.0f, tint);
}

/* ---- writing geometry ---- */

static void cornerPoint(float out[3], int mx, int my, int corner, float y) {
  out[0] = (float)(mx + ((corner == SE || corner == NE) ? 1 : 0));
  out[1] = y;
  out[2] = (float)(my + ((corner == SW || corner == SE) ? 1 : 0));
}

static void putVert(Scene3dMesh *out, const float pos[3], const float n[3],
                    float material, const uint8_t rgba[4]) {
  Scene3dVertex *v = &out->verts[out->vertCount++];
  int k;
  for (k = 0; k < 3; k++) {
    v->pos[k] = pos[k];
    v->normal[k] = n[k] * material;
  }
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  memcpy(v->rgba, rgba, 4);
}

/* The unit normal of a quad from its diagonals. */
static void quadNormal(float n[3], const float p[4][3]) {
  float d1[3], d2[3], len;
  int k;
  for (k = 0; k < 3; k++) {
    d1[k] = p[2][k] - p[0][k];
    d2[k] = p[3][k] - p[1][k];
  }
  n[0] = d1[1] * d2[2] - d1[2] * d2[1];
  n[1] = d1[2] * d2[0] - d1[0] * d2[2];
  n[2] = d1[0] * d2[1] - d1[1] * d2[0];
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (len < 1e-12f) {
    n[0] = 0.0f;
    n[1] = 1.0f;
    n[2] = 0.0f;
    return;
  }
  for (k = 0; k < 3; k++) n[k] /= len;
}

/* An untextured quad with a colour for each corner, corners
 * counter-clockwise seen from its front. With faceUp the corners are taken
 * in whichever order makes the front the upper side. */
static bool addQuadCols(Scene3dMesh *out, const float p[4][3],
                        const uint8_t col[4][4], float material, bool faceUp) {
  static const int kForward[4] = { 0, 1, 2, 3 };
  static const int kBackward[4] = { 0, 3, 2, 1 };
  const int *order = kForward;
  float n[3];
  uint32_t base;
  int i;

  if (!scene3dMeshReserve(out, 4, 6)) return false;
  quadNormal(n, p);
  if (faceUp && n[1] < 0.0f) {
    order = kBackward;
    n[0] = -n[0];
    n[1] = -n[1];
    n[2] = -n[2];
  }
  base = out->vertCount;
  for (i = 0; i < 4; i++) putVert(out, p[order[i]], n, material, col[order[i]]);
  out->indices[out->indexCount++] = base;
  out->indices[out->indexCount++] = base + 1;
  out->indices[out->indexCount++] = base + 2;
  out->indices[out->indexCount++] = base;
  out->indices[out->indexCount++] = base + 2;
  out->indices[out->indexCount++] = base + 3;
  return true;
}

/* The same in one colour. */
static bool addQuadCol(Scene3dMesh *out, const float p[4][3],
                       const uint8_t rgba[4], float material, bool faceUp) {
  uint8_t col[4][4];
  int i;
  for (i = 0; i < 4; i++) memcpy(col[i], rgba, 4);
  return addQuadCols(out, p, (const uint8_t (*)[4])col, material, faceUp);
}

/* A square's whole surface as four triangles round its middle: a colour at
 * each corner and one in the middle, so a square keeps its own colour and
 * runs into its neighbours' at the edges. */
static bool addFan(Scene3dMesh *out, int mx, int my, const float corner[4],
                   const uint8_t cornerCol[4][4], const uint8_t midCol[4],
                   float material) {
  float p[4][3], mid[3], n[3];
  uint32_t base;
  int i;

  if (!scene3dMeshReserve(out, 5, 12)) return false;
  for (i = 0; i < 4; i++) cornerPoint(p[i], mx, my, i, corner[i]);
  mid[0] = (float)mx + 0.5f;
  mid[1] = withinSquare(corner, 0.5f, 0.5f);
  mid[2] = (float)my + 0.5f;
  quadNormal(n, (const float (*)[3])p);
  base = out->vertCount;
  for (i = 0; i < 4; i++) putVert(out, p[i], n, material, cornerCol[i]);
  putVert(out, mid, n, material, midCol);
  for (i = 0; i < 4; i++) {
    out->indices[out->indexCount++] = base + 4;
    out->indices[out->indexCount++] = base + (uint32_t)i;
    out->indices[out->indexCount++] = base + (uint32_t)((i + 1) & 3);
  }
  return true;
}

/* A level-sided piece of a square's surface from (fx0, fz0) to (fx1, fz1),
 * following the square's corner heights, in one colour. Nothing for a piece
 * with no area. */
static bool addCell(Scene3dMesh *out, int mx, int my, const float corner[4],
                    float fx0, float fz0, float fx1, float fz1,
                    const uint8_t rgba[4], float material) {
  float p[4][3];
  if (fx1 - fx0 < 1e-5f || fz1 - fz0 < 1e-5f) return true;
  p[0][0] = (float)mx + fx0;
  p[0][1] = withinSquare(corner, fx0, fz0);
  p[0][2] = (float)my + fz0;
  p[1][0] = (float)mx + fx0;
  p[1][1] = withinSquare(corner, fx0, fz1);
  p[1][2] = (float)my + fz1;
  p[2][0] = (float)mx + fx1;
  p[2][1] = withinSquare(corner, fx1, fz1);
  p[2][2] = (float)my + fz1;
  p[3][0] = (float)mx + fx1;
  p[3][1] = withinSquare(corner, fx1, fz0);
  p[3][2] = (float)my + fz0;
  return addQuadCol(out, (const float (*)[3])p, rgba, material, false);
}

/* The square's surface as one textured quad. */
static bool addSurface(Scene3dMesh *out, int mx, int my, const float corner[4],
                       const Scene3dUvRect *uv, const uint8_t rgba[4],
                       float material) {
  float p[4][3];
  uint32_t first = out->vertCount;
  int i;
  for (i = 0; i < 4; i++) cornerPoint(p[i], mx, my, i, corner[i]);
  if (!scene3dMeshAddQuad(out, p[NW], p[SW], p[SE], p[NE], uv, rgba)) {
    return false;
  }
  scene3dMeshSetMaterial(out, first, material);
  return true;
}

/* An axis-aligned box in fractions of the square, between two heights. */
static bool addBoxIn(Scene3dMesh *out, int mx, int my, float fx0, float fz0,
                     float fx1, float fz1, float y0, float y1,
                     const uint8_t rgba[4], unsigned faces, float material) {
  float lo[3], hi[3];
  uint32_t first = out->vertCount;
  lo[0] = (float)mx + fx0;
  lo[1] = y0;
  lo[2] = (float)my + fz0;
  hi[0] = (float)mx + fx1;
  hi[1] = y1;
  hi[2] = (float)my + fz1;
  if (!scene3dMeshAddBox(out, lo, hi, rgba, faces)) return false;
  if (material != SCENE3D_MATERIAL_PLAIN) {
    scene3dMeshSetMaterial(out, first, material);
  }
  return true;
}

/* The square's surface as a textured patch whose inside is pushed up (a
 * mound) or down (a dish) by hashed amounts between lowAmount and
 * highAmount. The edge stays level with the neighbours' edges. */
static bool addPatch(Scene3dMesh *out, int mx, int my, const float corner[4],
                     const Scene3dUvRect *uv, const uint8_t rgba[4],
                     float lowAmount, float highAmount, uint32_t salt) {
  float pos[PATCH_CELLS + 1][PATCH_CELLS + 1][3];
  float tex[PATCH_CELLS + 1][PATCH_CELLS + 1][2];
  int i, j;

  if (!scene3dMeshReserve(out, PATCH_CELLS * PATCH_CELLS * 6,
                          PATCH_CELLS * PATCH_CELLS * 6)) {
    return false;
  }
  for (i = 0; i <= PATCH_CELLS; i++) {
    for (j = 0; j <= PATCH_CELLS; j++) {
      float fx = (float)i / (float)PATCH_CELLS;
      float fz = (float)j / (float)PATCH_CELLS;
      float y = withinSquare(corner, fx, fz);
      if (i > 0 && i < PATCH_CELLS && j > 0 && j < PATCH_CELLS) {
        uint32_t h = hashSquare(mx, my, salt + (uint32_t)(i * 7 + j));
        y += lowAmount + (highAmount - lowAmount) * hashUnit(h);
      }
      pos[i][j][0] = (float)mx + fx;
      pos[i][j][1] = y;
      pos[i][j][2] = (float)my + fz;
      tex[i][j][0] = uv->u0 + (uv->u1 - uv->u0) * fx;
      tex[i][j][1] = uv->v0 + (uv->v1 - uv->v0) * fz;
    }
  }
  for (i = 0; i < PATCH_CELLS; i++) {
    for (j = 0; j < PATCH_CELLS; j++) {
      float t[3][2];
      /* North west, south west, south east; then north west, south east,
         north east. */
      memcpy(t[0], tex[i][j], sizeof(t[0]));
      memcpy(t[1], tex[i][j + 1], sizeof(t[1]));
      memcpy(t[2], tex[i + 1][j + 1], sizeof(t[2]));
      scene3dMeshAddTri(out, pos[i][j], pos[i][j + 1], pos[i + 1][j + 1],
                        (const float (*)[2])t, rgba);
      memcpy(t[1], tex[i + 1][j + 1], sizeof(t[1]));
      memcpy(t[2], tex[i + 1][j], sizeof(t[2]));
      scene3dMeshAddTri(out, pos[i][j], pos[i + 1][j + 1], pos[i + 1][j],
                        (const float (*)[2])t, rgba);
    }
  }
  return true;
}

/* A painted crater: a dish whose rim takes the ground's colours and whose
 * floor is scorched. */
static bool addCrater(Scene3dMesh *out, int mx, int my, const float corner[4],
                      const uint8_t cornerCol[4][4], const uint8_t tint[4]) {
  float pos[PATCH_CELLS + 1][PATCH_CELLS + 1][3];
  uint8_t col[PATCH_CELLS + 1][PATCH_CELLS + 1][4];
  uint8_t floorCol[4];
  bool ok = true;
  int i, j, k;

  shaded(floorCol, kCraterFloor, 1.0f, tint);
  for (i = 0; i <= PATCH_CELLS; i++) {
    for (j = 0; j <= PATCH_CELLS; j++) {
      float fx = (float)i / (float)PATCH_CELLS;
      float fz = (float)j / (float)PATCH_CELLS;
      float y = withinSquare(corner, fx, fz);
      if (i > 0 && i < PATCH_CELLS && j > 0 && j < PATCH_CELLS) {
        uint32_t h = hashSquare(mx, my, 103u + (uint32_t)(i * 7 + j));
        y -= 0.09f + 0.07f * hashUnit(h);
        memcpy(col[i][j], floorCol, 4);
      } else {
        for (k = 0; k < 3; k++) {
          float v = (float)cornerCol[NW][k] * (1.0f - fx) * (1.0f - fz) +
                    (float)cornerCol[NE][k] * fx * (1.0f - fz) +
                    (float)cornerCol[SW][k] * (1.0f - fx) * fz +
                    (float)cornerCol[SE][k] * fx * fz;
          col[i][j][k] = (uint8_t)(v + 0.5f);
        }
        col[i][j][3] = 255;
      }
      pos[i][j][0] = (float)mx + fx;
      pos[i][j][1] = y;
      pos[i][j][2] = (float)my + fz;
    }
  }
  for (i = 0; i < PATCH_CELLS && ok; i++) {
    for (j = 0; j < PATCH_CELLS && ok; j++) {
      float p[4][3];
      uint8_t c[4][4];
      memcpy(p[0], pos[i][j], sizeof(p[0]));
      memcpy(p[1], pos[i][j + 1], sizeof(p[1]));
      memcpy(p[2], pos[i + 1][j + 1], sizeof(p[2]));
      memcpy(p[3], pos[i + 1][j], sizeof(p[3]));
      memcpy(c[0], col[i][j], 4);
      memcpy(c[1], col[i][j + 1], 4);
      memcpy(c[2], col[i + 1][j + 1], 4);
      memcpy(c[3], col[i + 1][j], 4);
      ok = addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])c,
                       SCENE3D_MATERIAL_GROUND, false);
    }
  }
  return ok;
}

/* The four edges of a square: where the neighbour is, which two of this
 * square's corners the edge joins (the first is on the left for someone
 * standing in the neighbour and looking back), and which of the neighbour's
 * corners are the same two points. */
typedef struct GroundEdge {
  int      dx, dy;
  int      a, b;
  int      na, nb;
  unsigned face;
} GroundEdge;

static const GroundEdge kEdges[4] = {
  { 0, -1, NE, NW, SE, SW, SCENE3D_FACE_NORTH },
  { 0, 1, SW, SE, NW, NE, SCENE3D_FACE_SOUTH },
  { 1, 0, SE, NE, SW, NW, SCENE3D_FACE_EAST },
  { -1, 0, NW, SW, NE, SE, SCENE3D_FACE_WEST }
};

/* The vertical face that closes the gap where this square's edge stands
 * above the neighbour's: a river bank, a sea shelf or a cliff. Each square
 * closes only the part where it is the higher of the two. */
static bool addStepFace(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                        const GroundSquare *mine, const GroundSquare *next,
                        const uint8_t rgba[4]) {
  const float eps = 0.0005f;
  float topA = mine->corner[e->a], topB = mine->corner[e->b];
  float lowA = next->corner[e->na], lowB = next->corner[e->nb];
  float p0[3], p1[3], p2[3], p3[3];
  bool openA, openB;

  if (lowA > topA) lowA = topA;
  if (lowB > topB) lowB = topB;
  openA = topA - lowA > eps;
  openB = topB - lowB > eps;
  if (!openA && !openB) return true;

  cornerPoint(p0, mx, my, e->a, topA);
  cornerPoint(p1, mx, my, e->a, lowA);
  cornerPoint(p2, mx, my, e->b, lowB);
  cornerPoint(p3, mx, my, e->b, topB);
  if (!openA) return scene3dMeshAddTri(out, p0, p2, p3, NULL, rgba);
  if (!openB) return scene3dMeshAddTri(out, p0, p1, p2, NULL, rgba);
  return scene3dMeshAddQuad(out, p0, p1, p2, p3, NULL, rgba);
}

/* ---- roads and bridges ---- */

#define ROAD_EDGE 0.18f /* verge each side of a road */
#define ROAD_LINE 0.03f /* half the width of the centre line */

/* A straight piece of road across the whole square: verge (or a bridge's
 * kerb), asphalt and one dash of centre line. alongX is a road running east
 * to west. outer is where the outer strips start, 0 for a road's verge. */
static bool addRoadStraight(Scene3dMesh *out, int mx, int my,
                            const float corner[4], bool alongX, float outer,
                            const uint8_t outerCol[4],
                            const uint8_t asphaltCol[4],
                            const uint8_t lineCol[4]) {
  /* Strips across the road, then the middle strip in three along it. */
  const float across[6] = { outer,          ROAD_EDGE, 0.5f - ROAD_LINE,
                            0.5f + ROAD_LINE, 1.0f - ROAD_EDGE, 1.0f - outer };
  const float along[4] = { 0.0f, 0.25f, 0.75f, 1.0f };
  bool ok = true;
  int s, a;

  for (s = 0; s < 5 && ok; s++) {
    const uint8_t *col = (s == 0 || s == 4) ? outerCol : asphaltCol;
    float mat = (s == 0 || s == 4) && outer == 0.0f ? SCENE3D_MATERIAL_GROUND
                                                    : SCENE3D_MATERIAL_PLAIN;
    if (s == 2) {
      for (a = 0; a < 3 && ok; a++) {
        const uint8_t *c = a == 1 ? lineCol : asphaltCol;
        ok = alongX ? addCell(out, mx, my, corner, along[a], across[2],
                              along[a + 1], across[3], c,
                              SCENE3D_MATERIAL_PLAIN)
                    : addCell(out, mx, my, corner, across[2], along[a],
                              across[3], along[a + 1], c,
                              SCENE3D_MATERIAL_PLAIN);
      }
      continue;
    }
    ok = alongX ? addCell(out, mx, my, corner, 0.0f, across[s], 1.0f,
                          across[s + 1], col, mat)
                : addCell(out, mx, my, corner, across[s], 0.0f, across[s + 1],
                          1.0f, col, mat);
  }
  return ok;
}

/* A painted road square: straight where it joins one or two opposite
 * neighbours, and otherwise a middle with an arm to each neighbour it joins,
 * with verge in the corners. */
static bool addRoad(Scene3dMesh *out, int mx, int my, const GroundSquare *mine,
                    const GroundSquare next[8], const uint8_t midCol[4],
                    const uint8_t tint[4]) {
  static const float kCut[4] = { 0.0f, ROAD_EDGE, 1.0f - ROAD_EDGE, 1.0f };
  bool north = isRoadLike(next[0].kind), south = isRoadLike(next[1].kind);
  bool east = isRoadLike(next[2].kind), west = isRoadLike(next[3].kind);
  uint8_t asphaltCol[4], lineCol[4];
  bool ok = true;
  int i, j;

  shaded(asphaltCol, kAsphalt, 1.0f, tint);
  shaded(lineCol, kRoadLine, 1.0f, tint);
  if (!east && !west) {
    return addRoadStraight(out, mx, my, mine->corner, false, 0.0f, midCol,
                           asphaltCol, lineCol);
  }
  if (!north && !south) {
    return addRoadStraight(out, mx, my, mine->corner, true, 0.0f, midCol,
                           asphaltCol, lineCol);
  }
  for (i = 0; i < 3 && ok; i++) {
    for (j = 0; j < 3 && ok; j++) {
      bool road;
      if (i == 1 && j == 1) {
        road = true;
      } else if (i == 1) {
        road = j == 0 ? north : south;
      } else if (j == 1) {
        road = i == 0 ? west : east;
      } else {
        /* A corner is road only inside a field of road. */
        int diag = i == 0 ? (j == 0 ? 4 : 7) : (j == 0 ? 5 : 6);
        road = (i == 0 ? west : east) && (j == 0 ? north : south) &&
               isRoadLike(next[diag].kind);
      }
      ok = addCell(out, mx, my, mine->corner, kCut[i], kCut[j], kCut[i + 1],
                   kCut[j + 1], road ? asphaltCol : midCol,
                   road ? SCENE3D_MATERIAL_PLAIN : SCENE3D_MATERIAL_GROUND);
    }
  }
  return ok;
}

#define DECK_EDGE  0.10f /* water left showing each side of a bridge */
#define DECK_THICK 0.06f
#define RAIL_HIGH  0.14f

/* A bridge's deck, rails and piers over the water already drawn. */
static bool addBridge(Scene3dMesh *out, int mx, int my,
                      const GroundSquare *mine, const GroundSquare next[8],
                      const uint8_t tint[4]) {
  bool north = isRoadLike(next[0].kind), south = isRoadLike(next[1].kind);
  bool east = isRoadLike(next[2].kind), west = isRoadLike(next[3].kind);
  bool alongX, alongZ;
  uint8_t asphaltCol[4], lineCol[4], kerbCol[4], railCol[4], underCol[4];
  float deck[4];
  float deckY = withinSquare(mine->ground, 0.5f, 0.5f);
  float waterY = deckY + SCENE3D_RIVER_LEVEL;
  bool ok;
  int i;

  /* The deck runs the way the road does; with no road to go by, towards
     whichever banks there are. */
  alongX = east || west;
  alongZ = north || south;
  if (!alongX && !alongZ) {
    alongX = !isWater(next[2].kind) || !isWater(next[3].kind);
    alongZ = !alongX;
  }
  for (i = 0; i < 4; i++) deck[i] = deckY;
  shaded(asphaltCol, kAsphalt, 1.0f, tint);
  shaded(lineCol, kRoadLine, 1.0f, tint);
  shaded(kerbCol, kDeckKerb, 1.0f, tint);
  shaded(railCol, kDeckRail, 1.0f, tint);
  shaded(underCol, kDeckUnder, 1.0f, tint);

  if (alongX && alongZ) {
    /* A crossing over water: one slab and a pier. */
    return addCell(out, mx, my, deck, 0.0f, 0.0f, 1.0f, 1.0f, asphaltCol,
                   SCENE3D_MATERIAL_PLAIN) &&
           addBoxIn(out, mx, my, 0.0f, 0.0f, 1.0f, 1.0f, deckY - DECK_THICK,
                    deckY, underCol, SCENE3D_FACE_SIDES | SCENE3D_FACE_DOWN,
                    SCENE3D_MATERIAL_PLAIN) &&
           addBoxIn(out, mx, my, 0.38f, 0.38f, 0.62f, 0.62f, waterY - 0.3f,
                    deckY - DECK_THICK, underCol, SCENE3D_FACE_SIDES,
                    SCENE3D_MATERIAL_PLAIN);
  }

  ok = addRoadStraight(out, mx, my, deck, alongX, DECK_EDGE, kerbCol,
                       asphaltCol, lineCol);
  if (alongX) {
    ok = ok &&
         addBoxIn(out, mx, my, 0.0f, DECK_EDGE, 1.0f, 1.0f - DECK_EDGE,
                  deckY - DECK_THICK, deckY, underCol,
                  SCENE3D_FACE_NORTH | SCENE3D_FACE_SOUTH | SCENE3D_FACE_DOWN,
                  SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, 0.0f, DECK_EDGE, 1.0f, DECK_EDGE + 0.05f, deckY,
                  deckY + RAIL_HIGH, railCol,
                  SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN,
                  SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, 0.0f, 1.0f - DECK_EDGE - 0.05f, 1.0f,
                  1.0f - DECK_EDGE, deckY, deckY + RAIL_HIGH, railCol,
                  SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN,
                  SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, 0.40f, 0.16f, 0.60f, 0.84f, waterY - 0.3f,
                  deckY - DECK_THICK, underCol, SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_PLAIN);
  } else {
    ok = ok &&
         addBoxIn(out, mx, my, DECK_EDGE, 0.0f, 1.0f - DECK_EDGE, 1.0f,
                  deckY - DECK_THICK, deckY, underCol,
                  SCENE3D_FACE_EAST | SCENE3D_FACE_WEST | SCENE3D_FACE_DOWN,
                  SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, DECK_EDGE, 0.0f, DECK_EDGE + 0.05f, 1.0f, deckY,
                  deckY + RAIL_HIGH, railCol,
                  SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN,
                  SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, 1.0f - DECK_EDGE - 0.05f, 0.0f,
                  1.0f - DECK_EDGE, 1.0f, deckY, deckY + RAIL_HIGH, railCol,
                  SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN,
                  SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, 0.16f, 0.40f, 0.84f, 0.60f, waterY - 0.3f,
                  deckY - DECK_THICK, underCol, SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_PLAIN);
  }
  return ok;
}

/* ---- water ---- */

#define BANK_WIDTH 0.24f /* how far a bank reaches into its water square */
#define BANK_DROP  0.14f /* how far below the surface its foot is */

static const uint8_t *waterColour(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_DEEP_SEA ? kSea : kRiver;
}

/* Painted water: the surface, paler over the shallows along any land, and a
 * sloping bank down from each edge and corner that land stands on. */
static bool addWater(Scene3dMesh *out, int mx, int my, const GroundSquare *mine,
                     const GroundSquare next[8], const uint8_t tint[4]) {
  uint8_t cornerCol[4][4], midCol[4], sandCol[4], lowCol[4];
  bool bank[4];
  bool ok;
  int c, i, k;

  for (c = 0; c < 4; c++) {
    float sum[3];
    Rgb mixed;
    int count = 1;
    bool shallow = false;
    for (k = 0; k < 3; k++) sum[k] = (float)waterColour(mine->kind)[k];
    for (i = 0; i < 3; i++) {
      const GroundSquare *n = &next[kCornerShare[c][i]];
      if (n->kind == SCENE3D_GROUND_UNSEEN) continue;
      if (!isWater(n->kind)) {
        shallow = true;
        break;
      }
      for (k = 0; k < 3; k++) sum[k] += (float)waterColour(n->kind)[k];
      count++;
    }
    if (shallow) {
      shaded(cornerCol[c], kShallow, 1.0f, tint);
    } else {
      for (k = 0; k < 3; k++) {
        mixed[k] = (uint8_t)(sum[k] / (float)count + 0.5f);
      }
      shaded(cornerCol[c], mixed, 1.0f, tint);
    }
  }
  shaded(midCol, waterColour(mine->kind), 1.0f, tint);
  ok = addFan(out, mx, my, mine->corner, (const uint8_t (*)[4])cornerCol,
              midCol, SCENE3D_MATERIAL_WATER);

  shaded(sandCol, kSand, 1.0f, tint);
  shaded(lowCol, kBankLow, 1.0f, tint);
  for (i = 0; i < 4; i++) {
    bank[i] = next[i].kind != SCENE3D_GROUND_UNSEEN && !isWater(next[i].kind);
  }
  for (i = 0; i < 4 && ok; i++) {
    const GroundEdge *e = &kEdges[i];
    float p[4][3], along[2], inward[2];
    uint8_t col[4][4];
    bool mitreA = false, mitreB = false;
    int j;

    if (!bank[i]) continue;
    /* The edge's other ends: a bank there too means the two meet at a
       mitre. */
    for (j = 0; j < 4; j++) {
      if (j == i || !bank[j]) continue;
      if (kEdges[j].a == e->a || kEdges[j].b == e->a) mitreA = true;
      if (kEdges[j].a == e->b || kEdges[j].b == e->b) mitreB = true;
    }
    cornerPoint(p[0], mx, my, e->a,
                fmaxf(mine->corner[e->a], next[i].corner[e->na]));
    cornerPoint(p[3], mx, my, e->b,
                fmaxf(mine->corner[e->b], next[i].corner[e->nb]));
    along[0] = p[3][0] - p[0][0];
    along[1] = p[3][2] - p[0][2];
    inward[0] = -(float)e->dx;
    inward[1] = -(float)e->dy;
    p[1][0] = p[0][0] + (inward[0] + (mitreA ? along[0] : 0.0f)) * BANK_WIDTH;
    p[1][1] = mine->corner[e->a] - BANK_DROP;
    p[1][2] = p[0][2] + (inward[1] + (mitreA ? along[1] : 0.0f)) * BANK_WIDTH;
    p[2][0] = p[3][0] + (inward[0] - (mitreB ? along[0] : 0.0f)) * BANK_WIDTH;
    p[2][1] = mine->corner[e->b] - BANK_DROP;
    p[2][2] = p[3][2] + (inward[1] - (mitreB ? along[1] : 0.0f)) * BANK_WIDTH;
    memcpy(col[0], sandCol, 4);
    memcpy(col[1], lowCol, 4);
    memcpy(col[2], lowCol, 4);
    memcpy(col[3], sandCol, 4);
    ok = addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                     SCENE3D_MATERIAL_GROUND, true);
  }
  /* Land that touches at a corner alone: a small fan of bank round it. */
  for (c = 0; c < 4 && ok; c++) {
    const GroundSquare *across = &next[kCornerShare[c][2]];
    float p[4][3];
    uint8_t col[4][4];
    float sx = (c == SE || c == NE) ? -1.0f : 1.0f;
    float sz = (c == SW || c == SE) ? -1.0f : 1.0f;
    if (across->kind == SCENE3D_GROUND_UNSEEN || isWater(across->kind)) continue;
    if (bank[kCornerShare[c][0]] || bank[kCornerShare[c][1]]) continue;
    cornerPoint(p[0], mx, my, c,
                fmaxf(mine->corner[c], across->corner[(c + 2) & 3]));
    for (k = 1; k < 4; k++) memcpy(p[k], p[0], sizeof(p[0]));
    p[1][0] += sx * BANK_WIDTH;
    p[2][0] += sx * BANK_WIDTH * 0.7f;
    p[2][2] += sz * BANK_WIDTH * 0.7f;
    p[3][2] += sz * BANK_WIDTH;
    p[1][1] = p[2][1] = p[3][1] = mine->corner[c] - BANK_DROP;
    memcpy(col[0], sandCol, 4);
    for (k = 1; k < 4; k++) memcpy(col[k], lowCol, 4);
    ok = addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                     SCENE3D_MATERIAL_GROUND, true);
  }
  return ok;
}

/* ---- buildings ---- */

#define WALL_BASE_COURSE 0.14f /* the darker band at a wall's foot */
#define ROOF_RIM         0.12f /* the darker border round a roof */

/* Whether the neighbour is a wall at least as tall, so the face between the
 * two can never be seen. */
static bool wallHidden(const GroundSquare *mine, const GroundSquare *next,
                       const uint8_t *heights) {
  bool tallEnough = next->kind == SCENE3D_GROUND_BUILDING ||
                    (mine->kind == SCENE3D_GROUND_HALF_BUILDING &&
                     next->kind == SCENE3D_GROUND_HALF_BUILDING);
  if (!tallEnough) return false;
  return heights == NULL || next->height >= mine->height;
}

/* One upright wall face along an edge from y0 to y1. */
static bool addWallFace(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                        float y0, float y1, const uint8_t rgba[4]) {
  float p[4][3];
  if (y1 - y0 < 1e-5f) return true;
  cornerPoint(p[0], mx, my, e->a, y1);
  cornerPoint(p[1], mx, my, e->a, y0);
  cornerPoint(p[2], mx, my, e->b, y0);
  cornerPoint(p[3], mx, my, e->b, y1);
  return addQuadCol(out, (const float (*)[3])p, rgba, SCENE3D_MATERIAL_MASONRY,
                    false);
}

static bool addBuilding(Scene3dMesh *out, int mx, int my,
                        const GroundSquare *mine, const GroundSquare next[8],
                        const uint8_t *heights, const Scene3dUvRect *uv,
                        const uint8_t tint[4]) {
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float roofY = baseY + SCENE3D_WALL_HEIGHT;
  float lowY = mine->corner[0]; /* readSquare levelled the four */
  float roof[4], cut[2][4];
  uint8_t brickCol[4], baseCol[4], roofCol[4], rimCol[4];
  bool open[4];
  bool ok = true;
  int i, j;

  shaded(brickCol, kBrick, 1.0f, tint);
  shaded(baseCol, kBrickBase, 1.0f, tint);
  shaded(roofCol, kRoof, 1.0f, tint);
  shaded(rimCol, kRoofRim, 1.0f, tint);
  for (i = 0; i < 4 && ok; i++) {
    open[i] = !wallHidden(mine, &next[i], heights);
    if (!open[i]) continue;
    ok = addWallFace(out, mx, my, &kEdges[i], lowY, baseY + WALL_BASE_COURSE,
                     baseCol) &&
         addWallFace(out, mx, my, &kEdges[i], baseY + WALL_BASE_COURSE, roofY,
                     brickCol);
  }
  if (!ok) return false;

  roof[NW] = roof[SW] = roof[SE] = roof[NE] = roofY;
  if (uv != NULL) {
    return addSurface(out, mx, my, roof, uv, tint, SCENE3D_MATERIAL_PLAIN);
  }
  /* The roof: a paler middle inside a rim along every open side, so a run
     of wall reads as one roof from above. kEdges order is N, S, E, W. */
  cut[0][0] = 0.0f;
  cut[0][1] = open[3] ? ROOF_RIM : 0.0f;
  cut[0][2] = open[2] ? 1.0f - ROOF_RIM : 1.0f;
  cut[0][3] = 1.0f;
  cut[1][0] = 0.0f;
  cut[1][1] = open[0] ? ROOF_RIM : 0.0f;
  cut[1][2] = open[1] ? 1.0f - ROOF_RIM : 1.0f;
  cut[1][3] = 1.0f;
  for (i = 0; i < 3 && ok; i++) {
    for (j = 0; j < 3 && ok; j++) {
      ok = addCell(out, mx, my, roof, cut[0][i], cut[1][j], cut[0][i + 1],
                   cut[1][j + 1], (i == 1 && j == 1) ? roofCol : rimCol,
                   SCENE3D_MATERIAL_MASONRY);
    }
  }
  return ok;
}

/* A half building: four stumps of wall of different heights, one of them
 * down to a heap, on a floor of dust. */
static bool addHalfBuilding(Scene3dMesh *out, int mx, int my,
                            const GroundSquare *mine, const uint8_t tint[4]) {
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float lowY = mine->corner[0];
  uint32_t h = hashSquare(mx, my, 31u);
  int fallen = (int)(h & 3u);
  uint8_t topCol[4], sideCol[4], baseCol[4];
  bool ok = true;
  int q;

  shaded(baseCol, kBrickBase, 1.0f, tint);
  for (q = 0; q < 4 && ok; q++) {
    uint32_t hq = hashSquare(mx, my, 37u + (uint32_t)q);
    float fx0 = (q & 1) ? 0.5f : 0.0f, fz0 = (q & 2) ? 0.5f : 0.0f;
    float top = q == fallen ? 0.07f + 0.06f * hashUnit(hq)
                            : SCENE3D_HALF_WALL_HEIGHT - 0.20f +
                                  0.40f * hashUnit(hq);
    float shade = 0.90f + 0.16f * hashUnit(hq >> 8);
    float course = top < WALL_BASE_COURSE ? top : WALL_BASE_COURSE;

    shaded(topCol, kBrokenTop, shade, tint);
    shaded(sideCol, kBrokenSide, shade, tint);
    ok = addBoxIn(out, mx, my, fx0, fz0, fx0 + 0.5f, fz0 + 0.5f, lowY,
                  baseY + course, baseCol, SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_MASONRY) &&
         addBoxIn(out, mx, my, fx0, fz0, fx0 + 0.5f, fz0 + 0.5f,
                  baseY + course, baseY + top, sideCol, SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_MASONRY) &&
         addBoxIn(out, mx, my, fx0, fz0, fx0 + 0.5f, fz0 + 0.5f, baseY + top,
                  baseY + top, topCol, SCENE3D_FACE_UP,
                  SCENE3D_MATERIAL_GROUND);
  }
  return ok;
}

/* Broken masonry lying on a rubble square: a handful of small blocks, each
 * turned and sized by the square. */
static bool addRubbleBlocks(Scene3dMesh *out, GroundScratch *scratch, int mx,
                            int my, const float corner[4],
                            const uint8_t tint[4]) {
  static const Rgb kBlock[3] = { { 150, 104, 80 }, { 156, 150, 142 },
                                 { 118, 100, 88 } };
  bool ok = true;
  int b;

  for (b = 0; b < 7 && ok; b++) {
    uint32_t hb = hashSquare(mx, my, 211u + (uint32_t)b);
    float fx = 0.14f + 0.72f * hashUnit(hb);
    float fz = 0.14f + 0.72f * hashUnit(hb >> 7);
    float half = 0.05f + 0.07f * hashUnit(hb >> 13);
    float tall = 0.05f + 0.11f * hashUnit(hb >> 3);
    float lo[3], hi[3];
    uint8_t col[4];

    shaded(col, kBlock[b % 3], 0.9f + 0.2f * hashUnit(hb >> 17), kWhite);
    lo[0] = -half;
    lo[1] = 0.0f;
    lo[2] = -half * 0.7f;
    hi[0] = half;
    hi[1] = tall;
    hi[2] = half * 0.7f;
    scene3dMeshClear(&scratch->one);
    ok = scene3dMeshAddBox(&scratch->one, lo, hi, col,
                           SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN) &&
         scene3dMeshAppendAt(out, &scratch->one, (float)mx + fx,
                             withinSquare(corner, fx, fz), (float)my + fz,
                             hashUnit(hb >> 9) * PI_F, 1.0f, tint);
  }
  return ok;
}

/* ---- things standing on a square ---- */

static bool addTrees(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                     const float corner[4], const uint8_t tint[4]) {
  static const float kSlot[4][2] = {
    { 0.27f, 0.27f }, { 0.74f, 0.30f }, { 0.70f, 0.74f }, { 0.28f, 0.72f }
  };
  uint32_t h = hashSquare(mx, my, 11u);
  int count = 2 + (int)(h % 2u);
  int firstSlot = (int)((h >> 4) & 3u);
  int t;

  for (t = 0; t < count; t++) {
    uint32_t ht = hashSquare(mx, my, 17u + (uint32_t)t);
    const float *slot = kSlot[(firstSlot + t) & 3];
    unsigned variant = (ht >> 3) % SCENE3D_TREE_VARIANTS;
    float fx = slot[0] + (hashUnit(ht) - 0.5f) * 0.18f;
    float fz = slot[1] + (hashUnit(ht >> 8) - 0.5f) * 0.18f;
    float scale = 0.78f + 0.30f * hashUnit(ht >> 16);
    float heading = hashUnit(ht >> 5) * 2.0f * PI_F;

    if (!scratch->haveTree[variant]) {
      if (!scene3dModelTree(&scratch->tree[variant], variant)) return false;
      scratch->haveTree[variant] = true;
    }
    if (!scene3dMeshAppendAt(out, &scratch->tree[variant], (float)mx + fx,
                             withinSquare(corner, fx, fz), (float)my + fz,
                             heading, scale, tint)) {
      return false;
    }
  }
  return true;
}

/* Which way a moored boat points: its bow away from the bank the tile was
 * chosen for. */
static float boatHeading(uint8_t tile) {
  switch (tile) {
    case BOAT_0: /* bank to the south */
      return 0.0f;
    case BOAT_1: /* bank to the north, or open water */
      return PI_F;
    case BOAT_2: /* bank to the west */
      return PI_F * 0.5f;
    case BOAT_3: /* bank to the east */
      return PI_F * 1.5f;
    case BOAT_4: /* south and west */
      return PI_F * 0.25f;
    case BOAT_5: /* north and west */
      return PI_F * 0.75f;
    case BOAT_6: /* north and east */
      return PI_F * 1.25f;
    case BOAT_7: /* south and east */
      return PI_F * 1.75f;
    default:
      return 0.0f;
  }
}

/* Builds one model into the scratch mesh and places it on the square. */
static bool addModel(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                     float y, Scene3dModelKind kind, int param,
                     const uint8_t colour[4], float heading,
                     const uint8_t tint[4]) {
  scene3dMeshClear(&scratch->one);
  if (!scene3dModelBuild(&scratch->one, kind, param, colour)) return false;
  return scene3dMeshAppendAt(out, &scratch->one, (float)mx + 0.5f, y,
                             (float)my + 0.5f, heading, 1.0f, tint);
}

/* ---- one square ---- */

static bool buildSquare(Scene3dMesh *out, GroundScratch *scratch,
                        const OverviewMap *om, const Scene3dAtlas *atlas,
                        const uint8_t *heights, int mx, int my) {
  uint8_t tile = om->tile[mx][my];
  uint8_t flags = om->flags[mx][my];
  const uint8_t *tint = scene3dGroundIsRemembered(flags) ? kRemembered : kWhite;
  /* With no tile sheet the ground is painted: blended colours, roads and
     banks as shapes, a bridge as a deck over water. */
  bool painted = atlas == NULL;
  const Scene3dUvRect *uv;
  GroundSquare mine, next[8];
  uint8_t cornerCol[4][4], midCol[4], earthCol[4];
  float midY;
  bool ok = true;
  int i;

  readSquare(&mine, om, heights, painted, mx, my);
  if (mine.kind == SCENE3D_GROUND_UNSEEN) return true;
  for (i = 0; i < 4; i++) {
    readSquare(&next[i], om, heights, painted, mx + kEdges[i].dx,
               my + kEdges[i].dy);
    readSquare(&next[4 + i], om, heights, painted, mx + kDiagonal[i][0],
               my + kDiagonal[i][1]);
  }
  midY = withinSquare(mine.corner, 0.5f, 0.5f);
  groundColours(&mine, next, tint, cornerCol, midCol);

  /* A pillbox stands on grass and a boat floats on plain river; everything
     else is drawn with its own tile. A square whose tile the sheet lacks is
     painted. */
  if (mine.kind == SCENE3D_GROUND_PILL) {
    uv = rectOf(atlas, GRASS);
  } else if (mine.kind == SCENE3D_GROUND_BOAT) {
    uv = rectOf(atlas, RIVER_SOLID);
  } else {
    uv = rectOf(atlas, tile);
  }

#define SOFT_SURFACE()                                                      \
  (uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,              \
                           SCENE3D_MATERIAL_PLAIN)                          \
              : addFan(out, mx, my, mine.corner,                            \
                       (const uint8_t (*)[4])cornerCol, midCol,             \
                       SCENE3D_MATERIAL_GROUND))

  switch (mine.kind) {
    case SCENE3D_GROUND_BUILDING:
      ok = addBuilding(out, mx, my, &mine, next, heights, uv, tint);
      break;
    case SCENE3D_GROUND_HALF_BUILDING:
      ok = addHalfBuilding(out, mx, my, &mine, tint);
      break;
    case SCENE3D_GROUND_RUBBLE:
      ok = (uv != NULL ? addPatch(out, mx, my, mine.corner, uv, tint, 0.02f,
                                  0.07f, 101u)
                       : addFan(out, mx, my, mine.corner,
                                (const uint8_t (*)[4])cornerCol, midCol,
                                SCENE3D_MATERIAL_GROUND)) &&
           addRubbleBlocks(out, scratch, mx, my, mine.corner, tint);
      break;
    case SCENE3D_GROUND_CRATER:
      ok = uv != NULL ? addPatch(out, mx, my, mine.corner, uv, tint, -0.15f,
                                 -0.08f, 103u)
                      : addCrater(out, mx, my, mine.corner,
                                  (const uint8_t (*)[4])cornerCol, tint);
      break;
    case SCENE3D_GROUND_FOREST:
      ok = SOFT_SURFACE() && addTrees(out, scratch, mx, my, mine.corner, tint);
      break;
    case SCENE3D_GROUND_ROAD:
      ok = uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,
                                   SCENE3D_MATERIAL_PLAIN)
                      : addRoad(out, mx, my, &mine, next, midCol, tint);
      break;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
      ok = uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,
                                   SCENE3D_MATERIAL_WATER)
                      : addWater(out, mx, my, &mine, next, tint);
      break;
    case SCENE3D_GROUND_BRIDGE:
      if (painted) {
        ok = addWater(out, mx, my, &mine, next, tint) &&
             addBridge(out, mx, my, &mine, next, tint);
      } else {
        ok = SOFT_SURFACE();
      }
      break;
    case SCENE3D_GROUND_BOAT:
      ok = (uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,
                                    SCENE3D_MATERIAL_WATER)
                       : addWater(out, mx, my, &mine, next, tint)) &&
           addModel(out, scratch, mx, my, midY, SCENE3D_MODEL_BOAT, 0, NULL,
                    boatHeading(tile), tint);
      break;
    case SCENE3D_GROUND_PILL: {
      int armour = 15;
      bool friendly = false;
      scene3dGroundPillOfTile(tile, &armour, &friendly);
      ok = SOFT_SURFACE() &&
           addModel(out, scratch, mx, my, midY, SCENE3D_MODEL_PILL,
                    SCENE3D_PILL_DAMAGE_MAX - armour,
                    friendly ? kFriendly : kHostile, 0.0f, tint);
      break;
    }
    case SCENE3D_GROUND_BASE: {
      const uint8_t *owner = tile == BASE_GOOD ? kFriendly
                             : tile == BASE_EVIL ? kHostile
                                                 : kNeutral;
      if (uv != NULL) {
        ok = addSurface(out, mx, my, mine.corner, uv, tint,
                        SCENE3D_MATERIAL_PLAIN);
      } else {
        uint8_t padCol[4];
        shaded(padCol, kPad, 1.0f, tint);
        ok = addCell(out, mx, my, mine.corner, 0.0f, 0.0f, 1.0f, 1.0f, padCol,
                     SCENE3D_MATERIAL_GROUND);
      }
      ok = ok && addModel(out, scratch, mx, my, midY, SCENE3D_MODEL_BASE, 0,
                          owner, 0.0f, tint);
      break;
    }
    case SCENE3D_GROUND_SWAMP:
      ok = uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,
                                   SCENE3D_MATERIAL_PLAIN)
                      : addFan(out, mx, my, mine.corner,
                               (const uint8_t (*)[4])cornerCol, midCol,
                               SCENE3D_MATERIAL_SWAMP);
      break;
    default:
      ok = SOFT_SURFACE();
      break;
  }
#undef SOFT_SURFACE

  /* Close the gap to any neighbour whose ground is lower along the shared
     edge. On a flat map that is a matter of comparing two water levels. */
  tinted(earthCol, kEarth, tint);
  for (i = 0; i < 4 && ok; i++) {
    if (next[i].kind == SCENE3D_GROUND_UNSEEN) continue;
    ok = addStepFace(out, mx, my, &kEdges[i], &mine, &next[i], earthCol);
  }

  if (ok && (flags & OVERVIEW_F_MINE) != 0 &&
      mine.kind != SCENE3D_GROUND_BUILDING &&
      mine.kind != SCENE3D_GROUND_HALF_BUILDING) {
    if (!scratch->haveMine) {
      ok = scene3dModelMine(&scratch->mine);
      scratch->haveMine = ok;
    }
    ok = ok && scene3dMeshAppendAt(out, &scratch->mine, (float)mx + 0.5f,
                                   midY, (float)my + 0.5f, 0.0f, 1.0f, tint);
  }
  return ok;
}

bool scene3dGroundBuildChunk(Scene3dMesh *out, const OverviewMap *om,
                             const Scene3dAtlas *atlas, const uint8_t *heights,
                             int chunkX, int chunkY) {
  (void)atlas;
  return scene3dGroundBuildChunkStyled(out, om, NULL, heights, chunkX, chunkY,
                                       SCENE3D_GROUND_STYLE_PAINTED);
}

bool scene3dGroundBuildChunkStyled(Scene3dMesh *out, const OverviewMap *om,
                                   const Scene3dAtlas *atlas,
                                   const uint8_t *heights, int chunkX,
                                   int chunkY, Scene3dGroundStyle style) {
  GroundScratch scratch;
  bool ok = true;
  int x, y, i;

  scene3dMeshClear(out);
  if (chunkX < 0 || chunkX >= SCENE3D_CHUNKS_ACROSS || chunkY < 0 ||
      chunkY >= SCENE3D_CHUNKS_ACROSS) {
    return true;
  }
  memset(&scratch, 0, sizeof(scratch));
  if (style != SCENE3D_GROUND_STYLE_TILES) atlas = NULL;

  for (y = chunkY * SCENE3D_CHUNK_SQUARES;
       ok && y < (chunkY + 1) * SCENE3D_CHUNK_SQUARES; y++) {
    for (x = chunkX * SCENE3D_CHUNK_SQUARES;
         ok && x < (chunkX + 1) * SCENE3D_CHUNK_SQUARES; x++) {
      ok = buildSquare(out, &scratch, om, atlas, heights, x, y);
    }
  }

  for (i = 0; i < SCENE3D_TREE_VARIANTS; i++) scene3dMeshFree(&scratch.tree[i]);
  scene3dMeshFree(&scratch.mine);
  scene3dMeshFree(&scratch.one);
  return ok;
}

void scene3dGroundMarkSquare(uint8_t dirty[SCENE3D_CHUNK_COUNT], int mx,
                             int my) {
  int cx, cy, x0, x1, y0, y1;

  if (!inMap(mx, my)) return;
  /* The chunks holding the square and its eight neighbours. */
  x0 = (mx > 0 ? mx - 1 : mx) / SCENE3D_CHUNK_SQUARES;
  x1 = (mx < MAP_ARRAY_SIZE - 1 ? mx + 1 : mx) / SCENE3D_CHUNK_SQUARES;
  y0 = (my > 0 ? my - 1 : my) / SCENE3D_CHUNK_SQUARES;
  y1 = (my < MAP_ARRAY_SIZE - 1 ? my + 1 : my) / SCENE3D_CHUNK_SQUARES;
  for (cy = y0; cy <= y1; cy++) {
    for (cx = x0; cx <= x1; cx++) {
      dirty[SCENE3D_CHUNK_INDEX(cx, cy)] = 1;
    }
  }
}

void scene3dGroundSeenReset(Scene3dGroundSeen *seen) {
  memset(seen->tile, OVERVIEW_UNSEEN, sizeof(seen->tile));
  memset(seen->look, 0, sizeof(seen->look));
}

int scene3dGroundSync(Scene3dGroundSeen *seen, const OverviewMap *om,
                      uint8_t dirty[SCENE3D_CHUNK_COUNT]) {
  int changed = 0;
  int x, y;

  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      uint8_t tile = om->tile[x][y];
      uint8_t flags = om->flags[x][y];
      uint8_t look = 0;
      if (tile != OVERVIEW_UNSEEN) {
        if (scene3dGroundIsRemembered(flags)) look |= LOOK_REMEMBERED;
        if (flags & OVERVIEW_F_MINE) look |= LOOK_MINE;
      }
      if (seen->tile[x][y] == tile && seen->look[x][y] == look) continue;
      seen->tile[x][y] = tile;
      seen->look[x][y] = look;
      scene3dGroundMarkSquare(dirty, x, y);
      changed++;
    }
  }
  return changed;
}
