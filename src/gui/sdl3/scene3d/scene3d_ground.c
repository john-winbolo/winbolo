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
static const uint8_t kWallNS[4] = { 150, 144, 138, 255 };
static const uint8_t kWallEW[4] = { 124, 119, 114, 255 };
static const uint8_t kStump[4] = { 136, 130, 124, 255 };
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
  int               height;    /* the square's own height units */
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

static float levelOfKind(Scene3dGroundKind kind) {
  if (kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_BOAT) {
    return SCENE3D_RIVER_LEVEL;
  }
  if (kind == SCENE3D_GROUND_DEEP_SEA) return SCENE3D_SEA_LEVEL;
  return 0.0f;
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

/* Reads one square. Off the map and never seen both come back as unseen. */
static void readSquare(GroundSquare *sq, const OverviewMap *om,
                       const uint8_t *heights, int mx, int my) {
  float level;
  int i;

  sq->height = 0;
  sq->corner[NW] = sq->corner[SW] = sq->corner[SE] = sq->corner[NE] = 0.0f;
  if (!inMap(mx, my)) {
    sq->kind = SCENE3D_GROUND_UNSEEN;
    return;
  }
  sq->kind = scene3dGroundKindOfTile(om->tile[mx][my]);
  if (sq->kind == SCENE3D_GROUND_UNSEEN) return;
  level = levelOfKind(sq->kind);
  if (heights != NULL) {
    sq->height = SCENE3D_HEIGHT_AT(heights, mx, my);
    scene3dGroundCornerHeights(heights, mx, my, sq->corner);
  }
  if (level != 0.0f) {
    for (i = 0; i < 4; i++) sq->corner[i] += level;
  }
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

/* The atlas rect for a tile, or NULL when there is none to use. */
static const Scene3dUvRect *rectOf(const Scene3dAtlas *atlas, uint8_t tile) {
  const Scene3dUvRect *r;
  if (atlas == NULL) return NULL;
  r = &atlas->tile[tile];
  if (r->u1 == r->u0 || r->v1 == r->v0) return NULL;
  return r;
}

/* What a square is painted when the atlas has no tile for it. */
static const uint8_t *flatColour(Scene3dGroundKind kind) {
  static const uint8_t grass[4] = { 86, 140, 62, 255 };
  static const uint8_t swamp[4] = { 72, 112, 92, 255 };
  static const uint8_t road[4] = { 112, 112, 114, 255 };
  static const uint8_t bridge[4] = { 134, 122, 104, 255 };
  static const uint8_t crater[4] = { 104, 90, 70, 255 };
  static const uint8_t rubble[4] = { 132, 126, 118, 255 };
  static const uint8_t forest[4] = { 52, 106, 52, 255 };
  static const uint8_t river[4] = { 62, 112, 192, 255 };
  static const uint8_t sea[4] = { 32, 72, 152, 255 };
  static const uint8_t roof[4] = { 164, 160, 156, 255 };
  static const uint8_t pad[4] = { 196, 186, 96, 255 };

  switch (kind) {
    case SCENE3D_GROUND_SWAMP:
      return swamp;
    case SCENE3D_GROUND_ROAD:
      return road;
    case SCENE3D_GROUND_BRIDGE:
      return bridge;
    case SCENE3D_GROUND_CRATER:
      return crater;
    case SCENE3D_GROUND_RUBBLE:
      return rubble;
    case SCENE3D_GROUND_FOREST:
      return forest;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_BOAT:
      return river;
    case SCENE3D_GROUND_DEEP_SEA:
      return sea;
    case SCENE3D_GROUND_BUILDING:
    case SCENE3D_GROUND_HALF_BUILDING:
      return roof;
    case SCENE3D_GROUND_BASE:
      return pad;
    default:
      return grass;
  }
}

static void cornerPoint(float out[3], int mx, int my, int corner, float y) {
  out[0] = (float)(mx + ((corner == SE || corner == NE) ? 1 : 0));
  out[1] = y;
  out[2] = (float)(my + ((corner == SW || corner == SE) ? 1 : 0));
}

/* The square's surface as one quad. */
static bool addSurface(Scene3dMesh *out, int mx, int my, const float corner[4],
                       const Scene3dUvRect *uv, const uint8_t rgba[4]) {
  float p[4][3];
  int i;
  for (i = 0; i < 4; i++) cornerPoint(p[i], mx, my, i, corner[i]);
  return scene3dMeshAddQuad(out, p[NW], p[SW], p[SE], p[NE], uv, rgba);
}

/* The square's surface as a patch whose inside is pushed up (a mound) or
 * down (a dish) by hashed amounts between lowAmount and highAmount. The edge
 * stays level with the neighbours' edges. */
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
      if (uv != NULL) {
        tex[i][j][0] = uv->u0 + (uv->u1 - uv->u0) * fx;
        tex[i][j][1] = uv->v0 + (uv->v1 - uv->v0) * fz;
      } else {
        tex[i][j][0] = SCENE3D_UV_NONE;
        tex[i][j][1] = SCENE3D_UV_NONE;
      }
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

static bool addBuilding(Scene3dMesh *out, int mx, int my,
                        const GroundSquare *mine, const GroundSquare next[4],
                        const uint8_t *heights, const Scene3dUvRect *uv,
                        const uint8_t tint[4]) {
  bool half = mine->kind == SCENE3D_GROUND_HALF_BUILDING;
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float roofY = baseY + (half ? SCENE3D_HALF_WALL_HEIGHT : SCENE3D_WALL_HEIGHT);
  float lowY = mine->corner[0]; /* readSquare levelled the four */
  float roof[4], lo[3], hi[3];
  uint8_t roofCol[4], nsCol[4], ewCol[4];
  unsigned ns = 0, ew = 0;
  bool ok;
  int i;

  for (i = 0; i < 4; i++) {
    if (wallHidden(mine, &next[i], heights)) continue;
    if (kEdges[i].face & (SCENE3D_FACE_NORTH | SCENE3D_FACE_SOUTH)) {
      ns |= kEdges[i].face;
    } else {
      ew |= kEdges[i].face;
    }
  }

  roof[NW] = roof[SW] = roof[SE] = roof[NE] = roofY;
  tinted(roofCol, uv != NULL ? kWhite : flatColour(mine->kind), tint);
  tinted(nsCol, kWallNS, tint);
  tinted(ewCol, kWallEW, tint);
  lo[0] = (float)mx;
  lo[1] = lowY;
  lo[2] = (float)my;
  hi[0] = (float)mx + 1.0f;
  hi[1] = roofY;
  hi[2] = (float)my + 1.0f;

  ok = addSurface(out, mx, my, roof, uv, roofCol);
  ok = ok && scene3dMeshAddBox(out, lo, hi, nsCol, ns);
  ok = ok && scene3dMeshAddBox(out, lo, hi, ewCol, ew);

  if (half && ok) {
    /* Two stumps of wall left standing, in corners picked by the square. */
    uint32_t h = hashSquare(mx, my, 31u);
    int first = (int)(h & 3u);
    int second = (first + 1 + (int)((h >> 2) % 3u)) & 3;
    int which[2];
    uint8_t stumpCol[4];
    int s;
    which[0] = first;
    which[1] = second;
    tinted(stumpCol, kStump, tint);
    for (s = 0; s < 2 && ok; s++) {
      uint32_t hs = hashSquare(mx, my, 37u + (uint32_t)s);
      float size = 0.26f + 0.14f * hashUnit(hs);
      float top = roofY + 0.14f + 0.34f * hashUnit(hs >> 8);
      bool east = which[s] == SE || which[s] == NE;
      bool south = which[s] == SW || which[s] == SE;
      lo[0] = east ? (float)mx + 1.0f - size : (float)mx;
      hi[0] = east ? (float)mx + 1.0f : (float)mx + size;
      lo[2] = south ? (float)my + 1.0f - size : (float)my;
      hi[2] = south ? (float)my + 1.0f : (float)my + size;
      lo[1] = roofY;
      hi[1] = top;
      ok = scene3dMeshAddBox(out, lo, hi, stumpCol,
                             SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
    }
  }
  return ok;
}

static bool addTrees(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                     const float corner[4], const uint8_t tint[4]) {
  static const float kSlot[4][2] = {
    { 0.27f, 0.27f }, { 0.74f, 0.30f }, { 0.70f, 0.74f }, { 0.28f, 0.72f }
  };
  uint32_t h = hashSquare(mx, my, 11u);
  int count = 2 + (int)(h % 3u);
  int firstSlot = (int)((h >> 4) & 3u);
  int t;

  for (t = 0; t < count; t++) {
    uint32_t ht = hashSquare(mx, my, 17u + (uint32_t)t);
    const float *slot = kSlot[(firstSlot + t) & 3];
    unsigned variant = (ht >> 3) % SCENE3D_TREE_VARIANTS;
    float fx = slot[0] + (hashUnit(ht) - 0.5f) * 0.18f;
    float fz = slot[1] + (hashUnit(ht >> 8) - 0.5f) * 0.18f;
    float scale = 0.74f + 0.36f * hashUnit(ht >> 16);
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

static bool buildSquare(Scene3dMesh *out, GroundScratch *scratch,
                        const OverviewMap *om, const Scene3dAtlas *atlas,
                        const uint8_t *heights, int mx, int my) {
  uint8_t tile = om->tile[mx][my];
  uint8_t flags = om->flags[mx][my];
  const uint8_t *tint = scene3dGroundIsRemembered(flags) ? kRemembered : kWhite;
  const Scene3dUvRect *uv;
  GroundSquare mine, next[4];
  uint8_t surfaceCol[4], earthCol[4];
  float midY;
  bool ok = true;
  int i;

  readSquare(&mine, om, heights, mx, my);
  if (mine.kind == SCENE3D_GROUND_UNSEEN) return true;
  for (i = 0; i < 4; i++) {
    readSquare(&next[i], om, heights, mx + kEdges[i].dx, my + kEdges[i].dy);
  }
  midY = withinSquare(mine.corner, 0.5f, 0.5f);

  /* A pillbox stands on grass and a boat floats on plain river; everything
     else is painted with its own tile. */
  if (mine.kind == SCENE3D_GROUND_PILL) {
    uv = rectOf(atlas, GRASS);
  } else if (mine.kind == SCENE3D_GROUND_BOAT) {
    uv = rectOf(atlas, RIVER_SOLID);
  } else {
    uv = rectOf(atlas, tile);
  }
  tinted(surfaceCol, uv != NULL ? kWhite : flatColour(mine.kind), tint);

  switch (mine.kind) {
    case SCENE3D_GROUND_BUILDING:
    case SCENE3D_GROUND_HALF_BUILDING:
      ok = addBuilding(out, mx, my, &mine, next, heights, uv, tint);
      break;
    case SCENE3D_GROUND_RUBBLE:
      ok = addPatch(out, mx, my, mine.corner, uv, surfaceCol, 0.05f, 0.20f,
                    101u);
      break;
    case SCENE3D_GROUND_CRATER:
      ok = addPatch(out, mx, my, mine.corner, uv, surfaceCol, -0.15f, -0.08f,
                    103u);
      break;
    case SCENE3D_GROUND_FOREST:
      ok = addSurface(out, mx, my, mine.corner, uv, surfaceCol) &&
           addTrees(out, scratch, mx, my, mine.corner, tint);
      break;
    case SCENE3D_GROUND_PILL: {
      int armour = 15;
      bool friendly = false;
      scene3dGroundPillOfTile(tile, &armour, &friendly);
      ok = addSurface(out, mx, my, mine.corner, uv, surfaceCol) &&
           addModel(out, scratch, mx, my, midY, SCENE3D_MODEL_PILL,
                    SCENE3D_PILL_DAMAGE_MAX - armour,
                    friendly ? kFriendly : kHostile, 0.0f, tint);
      break;
    }
    case SCENE3D_GROUND_BASE: {
      const uint8_t *owner = tile == BASE_GOOD ? kFriendly
                             : tile == BASE_EVIL ? kHostile
                                                 : kNeutral;
      ok = addSurface(out, mx, my, mine.corner, uv, surfaceCol) &&
           addModel(out, scratch, mx, my, midY, SCENE3D_MODEL_BASE, 0, owner,
                    0.0f, tint);
      break;
    }
    case SCENE3D_GROUND_BOAT:
      ok = addSurface(out, mx, my, mine.corner, uv, surfaceCol) &&
           addModel(out, scratch, mx, my, midY, SCENE3D_MODEL_BOAT, 0, NULL,
                    boatHeading(tile), tint);
      break;
    default:
      ok = addSurface(out, mx, my, mine.corner, uv, surfaceCol);
      break;
  }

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
  GroundScratch scratch;
  bool ok = true;
  int x, y, i;

  scene3dMeshClear(out);
  if (chunkX < 0 || chunkX >= SCENE3D_CHUNKS_ACROSS || chunkY < 0 ||
      chunkY >= SCENE3D_CHUNKS_ACROSS) {
    return true;
  }
  memset(&scratch, 0, sizeof(scratch));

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
