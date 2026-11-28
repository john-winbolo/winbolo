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
 *  Turns the map memory into triangle meshes, one for each
 *  16x16-square chunk. scene3d_ground.h says what the
 *  meshes are; this is how the file is laid out.
 *
 *  Reading the map: what each tile is built as, and one
 *  square with its eight neighbours (GroundSquare).
 *
 *  The soft ground: the painted style's surface. Every
 *  square is read at a five by five grid of places
 *  (softEval), which is where slopes, cliffs, banks and the
 *  water's bed come from. A square with nothing to round is
 *  drawn plain, level runs of evenly coloured squares are
 *  merged into rectangles, and the rest are drawn in full.
 *  scene3dGroundHeightAt reads the same surface, so things
 *  stand on the ground as it is drawn.
 *
 *  Roads, bridges, water, buildings and what stands on a
 *  square: a forest's trees, or its crowns over shade
 *  where it is forest two squares out all round
 *  (addCanopy), small things on open ground, and the
 *  pillbox, base, boat and mine models.
 *
 *  One square: buildSquareSoft for the painted style and
 *  buildSquare for ground drawn from a tile sheet, then the
 *  chunk builder, the dark face on squares nobody has seen
 *  beside known ground, and the record a view keeps of what
 *  its meshes were built from (Scene3dGroundSeen), which
 *  finds the chunks to build again and holds what is read
 *  back about that view's ground.
 *
 *  Kept for the process, not for a view: whether the small
 *  things on the ground are built where no record says
 *  (scene3dGroundSetDetail; a view's own choice is in its
 *  record, scene3dGroundSeenSetDetail), who builds the
 *  models on the squares where no record says
 *  (scene3dGroundSetModels), and, for a caller that names no record, a copy of the
 *  record synced last and the style built last.
 *********************************************************/

#include "scene3d_ground.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "tilenum.h"

#include "scene3d_camera.h"
#include "scene3d_gltf.h"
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
static const uint8_t kFriendly[4] = { 40, 184, 96, 255 };
static const uint8_t kHostile[4] = { 214, 50, 40, 255 };
/* A base nobody holds: the yellow the classic tiles draw one in. Grey, which
 * it was, was lost on a road and on its own pad. */
static const uint8_t kNeutral[4] = { 236, 200, 56, 255 };

/* The models a chunk places many times, built once for each build. */
typedef struct GroundScratch {
  Scene3dMesh tree[SCENE3D_TREE_VARIANTS];
  Scene3dMesh treeFar[SCENE3D_TREE_VARIANTS];
  Scene3dMesh treeEdge[SCENE3D_TREE_VARIANTS]; /* treeFar on a trunk */
  Scene3dMesh treeTop[SCENE3D_TREE_VARIANTS];
  bool        haveTree[SCENE3D_TREE_VARIANTS];
  unsigned    treeImage[SCENE3D_TREE_VARIANTS]; /* the image each variant's
                                                   forms are drawn with, or
                                                   0 */

  Scene3dMesh mine;
  bool        haveMine;
  unsigned    mineImage; /* the image the mine is drawn with, or 0 */
  Scene3dMesh one; /* a pillbox, base or boat, rebuilt for each */
  bool        detail; /* the small things on the ground are built */
  /* Where the models with an image of their own go, or NULL to put every
     model in the chunk's own mesh with no texture coordinates. */
  Scene3dGroundImages *images;
} GroundScratch;

/* One square as the builder reads it. */
typedef struct GroundSquare {
  Scene3dGroundKind kind;
  float             corner[4]; /* the solid surface: the ground, a wall's
                                  footing, painted water's bed, or a tile
                                  sheet's water at its level */
  float             ground[4]; /* the height field alone */
  float             water[4];  /* the water's surface, for a water square */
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

uint8_t scene3dGroundTileBeneath(uint8_t tile, uint8_t under) {
  if (!scene3dGroundPillOfTile(tile, NULL, NULL)) return tile;
  switch (scene3dGroundKindOfTile(under)) {
    case SCENE3D_GROUND_GRASS:
    case SCENE3D_GROUND_SWAMP:
    case SCENE3D_GROUND_ROAD:
    case SCENE3D_GROUND_BRIDGE:
    case SCENE3D_GROUND_CRATER:
    case SCENE3D_GROUND_RUBBLE:
    case SCENE3D_GROUND_FOREST:
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
      return under;
    default:
      /* Nothing known, or nothing a pillbox can be put down on. */
      return tile;
  }
}

/* The tile a square's ground is built from (scene3dGroundTileBeneath). */
static uint8_t groundTileAt(const OverviewMap *om, int mx, int my) {
  return scene3dGroundTileBeneath(om->tile[mx][my], om->under[mx][my]);
}

/* The kind of a square's ground: for a pillbox, the ground under it where
 * that is known, and SCENE3D_GROUND_PILL where it is not. */
static Scene3dGroundKind groundKindAt(const OverviewMap *om, int mx, int my) {
  return scene3dGroundKindOfTile(groundTileAt(om, mx, my));
}

/* Whether a pillbox stands on the square over ground drawn as what is
 * under it, and so is added on top of that ground. */
static bool pillOverGround(const OverviewMap *om, int mx, int my) {
  return groundTileAt(om, mx, my) != om->tile[mx][my];
}

/* The owner's colour for one of the three base tiles. */
static const uint8_t *baseOwnerColour(uint8_t tile) {
  return tile == BASE_GOOD ? kFriendly : tile == BASE_EVIL ? kHostile
                                                           : kNeutral;
}

bool scene3dGroundBaseColour(uint8_t tile, uint8_t rgba[4]) {
  if (tile != BASE_GOOD && tile != BASE_NEUTRAL && tile != BASE_EVIL) {
    return false;
  }
  if (rgba != NULL) memcpy(rgba, baseOwnerColour(tile), 4);
  return true;
}

bool scene3dGroundIsRemembered(uint8_t flags) {
  return (flags & OVERVIEW_F_LIVE) == 0 || (flags & OVERVIEW_F_HIDDEN) != 0;
}

/* Whether the chunk being built dims its remembered squares itself. False
 * while a chunk is built for a view whose drawer does it
 * (scene3dGroundSeenSetLitByDrawer): every square is then built as live. */
static bool gBuildDims = true;

/* Whether a square is built dimmed. */
static bool builtDimmed(uint8_t flags) {
  return gBuildDims && scene3dGroundIsRemembered(flags);
}

/* The record whose pillbox and base colours the chunk being built takes,
 * or NULL for a chunk built with no record. */
static const Scene3dGroundSeen *gBuildItems = NULL;

bool scene3dGroundItemColourIn(const Scene3dGroundSeen *seen, int mx, int my,
                               uint8_t rgba[4]) {
  int i;
  if (seen == NULL) return false;
  for (i = 0; i < seen->itemColourCount; i++) {
    const Scene3dGroundItemColour *c = &seen->itemColour[i];
    if (c->mx == mx && c->my == my) {
      memcpy(rgba, c->rgba, 4);
      return true;
    }
  }
  return false;
}

/* The colour the pillbox or base on (mx, my) is built in: the one the
 * chunk's record was given for it, or `own`, its tile's. */
static const uint8_t *itemColour(int mx, int my, const uint8_t *own,
                                 uint8_t keep[4]) {
  return scene3dGroundItemColourIn(gBuildItems, mx, my, keep) ? keep : own;
}

/* Who builds the models on the squares of a chunk built with no record. */
static Scene3dGroundModelFn gModelFn = NULL;
static void *gModelCtx = NULL;

void scene3dGroundSetModels(Scene3dGroundModelFn fn, void *ctx) {
  gModelFn = fn;
  gModelCtx = fn != NULL ? ctx : NULL;
}

void scene3dGroundSeenSetModels(Scene3dGroundSeen *seen,
                                Scene3dGroundModelFn fn, void *ctx) {
  if (seen == NULL) return;
  seen->modelFn = fn;
  seen->modelCtx = fn != NULL ? ctx : NULL;
}

/* Builds a model that stands on a square of the chunk being built, through
 * the builder its record names, or the process's for a chunk with none.
 * image as Scene3dGroundModelFn has it; the built-in models have none. */
static bool buildItemModel(Scene3dMesh *out, Scene3dModelKind kind, int param,
                           const uint8_t colour[4], unsigned *image) {
  Scene3dGroundModelFn fn = gBuildItems != NULL ? gBuildItems->modelFn
                                                : gModelFn;
  void *ctx = gBuildItems != NULL ? gBuildItems->modelCtx : gModelCtx;
  if (image != NULL) *image = 0;
  if (fn != NULL) return fn(ctx, out, (int)kind, param, colour, image);
  return scene3dModelBuild(out, kind, param, colour);
}

void scene3dGroundImagesInit(Scene3dGroundImages *images) {
  int i;
  if (images == NULL) return;
  images->count = 0;
  for (i = 0; i < SCENE3D_GROUND_IMAGES_MAX; i++) {
    images->image[i] = 0;
    scene3dMeshInit(&images->mesh[i]);
  }
}

void scene3dGroundImagesFree(Scene3dGroundImages *images) {
  int i;
  if (images == NULL) return;
  for (i = 0; i < SCENE3D_GROUND_IMAGES_MAX; i++) {
    scene3dMeshFree(&images->mesh[i]);
    images->image[i] = 0;
  }
  images->count = 0;
}

/* The mesh in `images` for image, taken from the free ones the first time
 * the build wants it. NULL where there is none and none free. */
static Scene3dMesh *imageMesh(Scene3dGroundImages *images, unsigned image) {
  int i;
  for (i = 0; i < images->count; i++) {
    if (images->image[i] == image) return &images->mesh[i];
  }
  if (images->count >= SCENE3D_GROUND_IMAGES_MAX) return NULL;
  i = images->count++;
  images->image[i] = image;
  scene3dMeshClear(&images->mesh[i]);
  return &images->mesh[i];
}

/* Where model, built for the chunk with *image (0 for none), is placed: the
 * mesh of its image, or out for a model with none. One whose image there is
 * no room for goes in out with its texture coordinates taken off, and
 * *image becomes 0. */
static Scene3dMesh *itemDest(Scene3dMesh *out, const GroundScratch *scratch,
                             Scene3dMesh *model, unsigned *image) {
  Scene3dMesh *dest;
  uint32_t i;
  if (*image == 0 || scratch->images == NULL) return out;
  dest = imageMesh(scratch->images, *image);
  if (dest != NULL) return dest;
  for (i = 0; i < model->vertCount; i++) {
    model->verts[i].uv[0] = model->verts[i].uv[1] = SCENE3D_UV_NONE;
  }
  *image = 0;
  return out;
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

/* ---- colours ---- */

typedef uint8_t Rgb[3];

/* The built-in colours. */
static const Scene3dGroundColours kBuiltIn = {
  /* grass */        { 104, 152, 70 },
  /* swamp */        { 92, 126, 92 },
  /* rubble */       { 132, 118, 100 },
  /* crater */       { 124, 104, 76 },
  /* craterFloor */  { 70, 56, 44 },
  /* craterRim */    { 172, 148, 108 },
  /* road */         { 86, 90, 98 },
  /* roadLines */    { 214, 208, 182 },
  /* paving */       { 116, 112, 106 },
  /* kerb */         { 186, 182, 170 },
  /* basePad */      { 170, 166, 150 },
  /* forestFloor */  { 62, 104, 52 },
  /* forestShade */  { 26, 58, 36 },
  /* rock */         { 168, 152, 132 },
  /* rockFoot */     { 62, 56, 52 },
  /* earth */        { 116, 94, 68 },
  /* river */        { 58, 132, 186 },
  /* deepSea */      { 20, 58, 124 },
  /* shore */        { 184, 170, 122 },
  /* riverBed */     { 104, 118, 96 },
  /* seaBed */       { 34, 54, 84 },
  /* wall */         { 172, 112, 82 },
  /* wallFoot */     { 112, 78, 62 },
  /* wallTop */      { 204, 192, 170 },
  /* roof */         { 192, 156, 116 },
  /* halfWall */     { 146, 100, 76 },
  /* halfWallTop */  { 168, 146, 124 },
  /* bridgeEdge */   { 168, 164, 154 },
  /* bridgeRail */   { 206, 200, 186 },
  /* bridgePier */   { 112, 108, 102 },
  /* unseen */       { 44, 50, 58 },
  /* remembered */   { SCENE3D_REMEMBERED_R, SCENE3D_REMEMBERED_G,
                       SCENE3D_REMEMBERED_B }
};

void scene3dGroundColoursBuiltIn(Scene3dGroundColours *out) {
  if (out != NULL) *out = kBuiltIn;
}

/* The colours of the chunk being built: its record's, or the process's for
 * a chunk built with no record. */
static const Scene3dGroundColours *gColours = &kBuiltIn;
/* The process's own, for chunks built with no record. */
static Scene3dGroundColours gProcessColours;
static bool gHaveProcessColours = false;
/* Remembered ground's tint with an alpha, for the chunk being built, and the
 * channel of it that falls furthest, which says how far remembered a tinted
 * colour is (rememberedGrey). */
static uint8_t gRemembered[4] = { SCENE3D_REMEMBERED_R, SCENE3D_REMEMBERED_G,
                                  SCENE3D_REMEMBERED_B, 255 };
static int gRememberedKey = 0;

void scene3dGroundSetColours(const Scene3dGroundColours *colours) {
  gHaveProcessColours = colours != NULL;
  if (colours != NULL) gProcessColours = *colours;
}

bool scene3dGroundSeenSetColours(Scene3dGroundSeen *seen,
                                 const Scene3dGroundColours *colours) {
  const Scene3dGroundColours *was;
  const Scene3dGroundColours *now;
  if (seen == NULL) return false;
  was = seen->haveColours == 1 ? &seen->colours : &kBuiltIn;
  now = colours != NULL ? colours : &kBuiltIn;
  if (memcmp(was, now, sizeof(*now)) == 0) {
    /* The same colours, given or built-in: the record keeps whichever it has,
       so that NULL and the built-in set agree. */
    return false;
  }
  if (colours != NULL) {
    seen->colours = *colours;
    seen->haveColours = 1;
  } else {
    seen->haveColours = 0;
  }
  return true;
}

/* ---- a skin's images ---- */

static const struct {
  const char *name;
  float       repeat;
} kSurfaces[SCENE3D_SURFACE_COUNT] = {
  { "grass", 2.0f },        { "swamp", 2.0f },
  { "rubble", 2.0f },       { "crater", 2.0f },
  { "forest_floor", 2.0f }, { "shore", 2.0f },
  { "rock", 2.0f },         { "road", 1.0f },
  { "paving", 1.0f },       { "kerb", 1.0f },
  { "base_pad", 1.0f },     { "wall", 1.0f },
  { "wall_top", 1.0f },     { "roof", 1.0f },
  { "half_wall", 0.5f },    { "half_wall_top", 0.5f },
  { "bridge_deck", 1.0f },  { "bridge_rail", 1.0f },
  { "bridge_pier", 1.0f }
};

const char *scene3dGroundSurfaceName(int surface) {
  if (surface < 0 || surface >= SCENE3D_SURFACE_COUNT) return NULL;
  return kSurfaces[surface].name;
}

float scene3dGroundSurfaceRepeat(int surface) {
  if (surface < 0 || surface >= SCENE3D_SURFACE_COUNT) return 0.0f;
  return kSurfaces[surface].repeat;
}

/* Every surface's bit. */
#define SURFACES_ALL ((1u << SCENE3D_SURFACE_COUNT) - 1u)
/* The blending surfaces' bits. */
#define SURFACES_BLENDING ((1u << SCENE3D_SURFACE_BLENDS) - 1u)

/* The surfaces the chunk being built marks: its record's, or the process's
 * for a chunk built with no record; none for ground from a tile sheet. */
static uint32_t gSurfaces = 0;
static uint32_t gProcessSurfaces = 0;

void scene3dGroundSetSurfaces(uint32_t surfaces) {
  gProcessSurfaces = surfaces & SURFACES_ALL;
}

bool scene3dGroundSeenSetSurfaces(Scene3dGroundSeen *seen, uint32_t surfaces) {
  if (seen == NULL) return false;
  surfaces &= SURFACES_ALL;
  if (seen->surfaces == surfaces) return false;
  seen->surfaces = surfaces;
  return true;
}

static bool surfaceHasImage(int surface) {
  return surface >= 0 && surface < SCENE3D_SURFACE_COUNT &&
         (gSurfaces & (1u << surface)) != 0;
}

/* Marks the vertices from `first` on as drawn with one surface's image, where
 * it has one: turned a quarter on level faces, and with the image's top edge
 * at `top` on upright ones. */
static void markOne(Scene3dMesh *out, uint32_t first, int surface,
                    bool turned, float top) {
  uint32_t i;
  if (!surfaceHasImage(surface)) return;
  for (i = first; i < out->vertCount; i++) {
    out->verts[i].uv[0] = SCENE3D_GROUND_ONE_U(surface, turned);
    out->verts[i].uv[1] = SCENE3D_GROUND_ONE_V(top);
  }
}

/* Makes the colours of a chunk about to be built the record's, or the
 * process's for none. */
static void useColours(const Scene3dGroundSeen *seen) {
  int c;
  if (seen != NULL) {
    gColours = seen->haveColours == 1 ? &seen->colours : &kBuiltIn;
    gSurfaces = seen->surfaces & SURFACES_ALL;
  } else {
    gColours = gHaveProcessColours ? &gProcessColours : &kBuiltIn;
    gSurfaces = gProcessSurfaces;
  }
  gRememberedKey = 0;
  for (c = 0; c < 3; c++) {
    gRemembered[c] = gColours->remembered[c];
    if (gColours->remembered[c] < gColours->remembered[gRememberedKey]) {
      gRememberedKey = c;
    }
  }
  gRemembered[3] = 255;
}

/* A colour that goes with another, its leader: own, which goes with the
 * built-in leader, changed channel by channel as the leader in use is changed
 * from that. With the built-in leader it is own exactly. */
static void follow(Rgb out, const Rgb own, const uint8_t builtInLeader[3],
                   const uint8_t leader[3]) {
  int c;
  for (c = 0; c < 3; c++) {
    float v = (float)own[c] * (float)leader[c] / (float)builtInLeader[c];
    out[c] = (uint8_t)(v >= 255.0f ? 255.0f : v + 0.5f);
  }
}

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

/* How far under its surface painted water's bed lies. */
static float depthOfKind(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_DEEP_SEA ? SCENE3D_SEA_DEPTH
                                         : SCENE3D_RIVER_DEPTH;
}

/* Reads one square. Off the map and never seen both come back as unseen. */
static void readSquare(GroundSquare *sq, const OverviewMap *om,
                       const uint8_t *heights, bool painted, int mx, int my) {
  float level;
  int i;

  sq->height = 0;
  sq->mx = mx;
  sq->my = my;
  for (i = 0; i < 4; i++) sq->corner[i] = sq->ground[i] = sq->water[i] = 0.0f;
  if (!inMap(mx, my)) {
    sq->kind = SCENE3D_GROUND_UNSEEN;
    return;
  }
  sq->kind = groundKindAt(om, mx, my);
  if (sq->kind == SCENE3D_GROUND_UNSEEN) return;
  level = levelOfKind(sq->kind, painted);
  if (heights != NULL) {
    sq->height = SCENE3D_HEIGHT_AT(heights, mx, my);
    scene3dGroundCornerHeights(heights, mx, my, sq->ground);
  }
  for (i = 0; i < 4; i++) {
    sq->water[i] = sq->corner[i] = sq->ground[i] + level;
  }
  if (painted && isWater(sq->kind)) {
    /* Painted water lies over a bed. A corner that any land shares is at the
       ground's own height, so the bed runs up into the land with no step;
       any other is as deep as the water round it. */
    for (i = 0; i < 4; i++) {
      int cx = (i == SE || i == NE) ? 1 : 0, cy = (i == SW || i == SE) ? 1 : 0;
      float depth = 0.0f;
      int count = 0, dx, dy;
      bool land = false;
      for (dy = -1; dy <= 0 && !land; dy++) {
        for (dx = -1; dx <= 0 && !land; dx++) {
          int x = mx + cx + dx, y = my + cy + dy;
          Scene3dGroundKind k;
          if (!inMap(x, y)) continue;
          k = groundKindAt(om, x, y);
          if (k == SCENE3D_GROUND_UNSEEN) continue;
          if (!isWater(k)) {
            land = true;
          } else {
            depth += depthOfKind(k);
            count++;
          }
        }
      }
      sq->corner[i] = land ? sq->ground[i]
                           : sq->water[i] - depth / (float)count;
    }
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

/* Takes from a colour the share of its colourfulness that remembered ground
 * loses. tintKey is the square's tint, 0..1, in the channel in which
 * remembered ground's tint falls furthest (gRememberedKey; red for the
 * built-in one): 1 on live ground, which keeps its colour, down to remembered
 * ground's, which loses SCENE3D_REMEMBERED_GREY of it, and between the two
 * where they meet. A tint that darkens no channel loses nothing. */
static void rememberedGrey(float rgb[3], float tintKey) {
  float drop = 1.0f - (float)gRemembered[gRememberedKey] / 255.0f;
  float part, grey, keep;
  int c;
  if (drop <= 0.0f) return;
  part = (1.0f - tintKey) / drop;
  if (part <= 0.0f) return;
  if (part > 1.0f) part = 1.0f;
  grey = 0.30f * rgb[0] + 0.59f * rgb[1] + 0.11f * rgb[2];
  keep = 1.0f - SCENE3D_REMEMBERED_GREY * part;
  for (c = 0; c < 3; c++) rgb[c] = grey + (rgb[c] - grey) * keep;
}

static void tinted(uint8_t out[4], const uint8_t colour[4],
                   const uint8_t tint[4]) {
  float rgb[3];
  int c;
  for (c = 0; c < 3; c++) rgb[c] = (float)colour[c];
  rememberedGrey(rgb, (float)tint[gRememberedKey] / 255.0f);
  for (c = 0; c < 3; c++) {
    out[c] = (uint8_t)(rgb[c] * (float)tint[c] / 255.0f + 0.5f);
  }
  out[3] = (uint8_t)(((unsigned)colour[3] * tint[3] + 127u) / 255u);
}

/* A colour scaled by `shade` and by the square's tint. */
static void shaded(uint8_t out[4], const Rgb colour, float shade,
                   const uint8_t tint[4]) {
  float rgb[3];
  int c;
  for (c = 0; c < 3; c++) rgb[c] = (float)colour[c];
  rememberedGrey(rgb, (float)tint[gRememberedKey] / 255.0f);
  for (c = 0; c < 3; c++) {
    float v = rgb[c] * shade * (float)tint[c] / 255.0f;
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
      base = gColours->swamp;
      break;
    case SCENE3D_GROUND_FOREST:
      base = gColours->forestFloor;
      break;
    case SCENE3D_GROUND_CRATER:
      base = gColours->crater;
      break;
    case SCENE3D_GROUND_RUBBLE:
      base = gColours->rubble;
      break;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
    case SCENE3D_GROUND_BRIDGE:
      base = gColours->shore;
      break;
    default:
      base = gColours->grass;
      break;
  }
  shade = 0.94f + 0.12f * hashUnit(hashSquare(sq->mx, sq->my, 7u));
  for (c = 0; c < 3; c++) out[c] = (float)base[c] * shade;
  return true;
}

/* The blending surface a square's ground is, as softColour colours it: -1
 * for a square that lends its neighbours none. */
static int blendSurfaceOf(Scene3dGroundKind kind) {
  switch (kind) {
    case SCENE3D_GROUND_UNSEEN:
    case SCENE3D_GROUND_BUILDING:
    case SCENE3D_GROUND_HALF_BUILDING:
      return -1;
    case SCENE3D_GROUND_SWAMP:
      return SCENE3D_SURFACE_SWAMP;
    case SCENE3D_GROUND_FOREST:
      return SCENE3D_SURFACE_FOREST_FLOOR;
    case SCENE3D_GROUND_CRATER:
      return SCENE3D_SURFACE_CRATER;
    case SCENE3D_GROUND_RUBBLE:
      return SCENE3D_SURFACE_RUBBLE;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
    case SCENE3D_GROUND_BRIDGE:
      return SCENE3D_SURFACE_SHORE;
    default:
      return SCENE3D_SURFACE_GRASS;
  }
}

/* The slots (SCENE3D_GROUND_SLOT) of a square and its eight neighbours, for
 * the blended ground drawn on it. False, with nothing to mark, where none of
 * the nine has an image, so that such ground is drawn as it is with none. */
static bool blendSlots(const GroundSquare *mine, const GroundSquare next[8],
                       uint32_t *slots) {
  bool any = false;
  int i;
  *slots = 0;
  for (i = 0; i < 9; i++) {
    const GroundSquare *sq = i == 8 ? mine : &next[i];
    int surface = blendSurfaceOf(sq->kind);
    if (surface < 0) continue;
    any = any || surfaceHasImage(surface);
    *slots |= (uint32_t)(surface + 1)
              << (SCENE3D_GROUND_SLOT_BITS * SCENE3D_GROUND_SLOT(sq->mx, sq->my));
  }
  return any;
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
    own[0] = gColours->grass[0];
    own[1] = gColours->grass[1];
    own[2] = gColours->grass[2];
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
  v->tag[0] = SCENE3D_TAG_NONE;
  v->tag[1] = 0.0f;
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

  shaded(floorCol, gColours->craterFloor, 1.0f, tint);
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

/* A triangle with a colour for each corner, counter-clockwise seen from its
 * front. */
static bool addTriCols(Scene3dMesh *out, const float p[3][3],
                       const uint8_t col[3][4], float material) {
  float d1[3], d2[3], n[3], len;
  uint32_t base;
  int i, k;

  if (!scene3dMeshReserve(out, 3, 3)) return false;
  for (k = 0; k < 3; k++) {
    d1[k] = p[1][k] - p[0][k];
    d2[k] = p[2][k] - p[0][k];
  }
  n[0] = d1[1] * d2[2] - d1[2] * d2[1];
  n[1] = d1[2] * d2[0] - d1[0] * d2[2];
  n[2] = d1[0] * d2[1] - d1[1] * d2[0];
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (len < 1e-12f) return true;
  for (k = 0; k < 3; k++) n[k] /= len;
  base = out->vertCount;
  for (i = 0; i < 3; i++) putVert(out, p[i], n, material, col[i]);
  for (i = 0; i < 3; i++) out->indices[out->indexCount++] = base + (uint32_t)i;
  return true;
}

#define CLIFF_FACE_MIN 0.30f /* a step this tall or taller is a rock face */
#define CLIFF_BATTER   0.15f /* how far a rock face's foot stands out */
#define CLIFF_FOOT     0.24f /* the dark band at a rock face's foot */
#define CLIFF_SINK     0.07f /* a rock face's foot goes this far into the
                                ground, which may fall away from it */
#define CLIFF_SHADE    0.55f /* how far towards the square's middle the
                                shade at a cliff's foot reaches */
#define CLIFF_LIP      0.17f /* the same for the pale edge along its top */
#define CLIFF_LIFT     0.02f /* the shade and the edge lie this far above
                                the ground they are drawn over */


/* Where the foot of one edge's rock face ends at each of the edge's two
 * corners, kept so the gap between two faces that meet at an outward corner
 * can be filled. */
typedef struct CliffFoot {
  bool  rock;
  float a[3], b[3];
} CliffFoot;

/* The face that closes the gap where this square's edge stands above the
 * neighbour's. Each square closes only the part where it is the higher of the
 * two. A short step is a plain earth face. A tall one is a cliff: rock that
 * leans out to its foot, where it darkens, so that it shows from straight
 * above as well as from the side. */
static bool addStepFace(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                        const GroundSquare *mine, const GroundSquare *next,
                        const uint8_t tint[4], CliffFoot *foot) {
  const float eps = 0.0005f;
  float topA = mine->corner[e->a], topB = mine->corner[e->b];
  float lowA = next->corner[e->na], lowB = next->corner[e->nb];
  float gapA, gapB, outA, outB, bandA, bandB;
  float p[4][3], top[2][3], mid[2][3], low[2][3];
  uint8_t col[4][4], rockCol[4], midCol[4], footCol[4], earthCol[4];
  bool lean;
  int k;

  foot->rock = false;
  if (lowA > topA) lowA = topA;
  if (lowB > topB) lowB = topB;
  gapA = topA - lowA;
  gapB = topB - lowB;
  if (gapA <= eps && gapB <= eps) return true;

  cornerPoint(top[0], mx, my, e->a, topA);
  cornerPoint(top[1], mx, my, e->b, topB);
  if (gapA < CLIFF_FACE_MIN && gapB < CLIFF_FACE_MIN) {
    uint8_t earth[4];
    earth[0] = gColours->earth[0];
    earth[1] = gColours->earth[1];
    earth[2] = gColours->earth[2];
    earth[3] = 255;
    tinted(earthCol, earth, tint);
    cornerPoint(low[0], mx, my, e->a, lowA);
    cornerPoint(low[1], mx, my, e->b, lowB);
    if (gapA <= eps) {
      return scene3dMeshAddTri(out, top[0], low[1], top[1], NULL, earthCol);
    }
    if (gapB <= eps) {
      return scene3dMeshAddTri(out, top[0], low[0], low[1], NULL, earthCol);
    }
    return scene3dMeshAddQuad(out, top[0], low[0], low[1], top[1], NULL,
                              earthCol);
  }

  /* A wall stands in the way of a foot that leans out. */
  lean = next->kind != SCENE3D_GROUND_BUILDING &&
         next->kind != SCENE3D_GROUND_HALF_BUILDING;
  outA = lean ? fminf(CLIFF_BATTER, gapA * 0.3f) : 0.0f;
  outB = lean ? fminf(CLIFF_BATTER, gapB * 0.3f) : 0.0f;
  cornerPoint(low[0], mx, my, e->a, lowA - (gapA > eps ? CLIFF_SINK : 0.0f));
  cornerPoint(low[1], mx, my, e->b, lowB - (gapB > eps ? CLIFF_SINK : 0.0f));
  low[0][0] += (float)e->dx * outA;
  low[0][2] += (float)e->dy * outA;
  low[1][0] += (float)e->dx * outB;
  low[1][2] += (float)e->dy * outB;
  /* The dark band's top, as a part of the way up from the foot. */
  bandA = gapA > eps ? fminf(CLIFF_FOOT, gapA * 0.45f) / gapA : 0.0f;
  bandB = gapB > eps ? fminf(CLIFF_FOOT, gapB * 0.45f) / gapB : 0.0f;
  for (k = 0; k < 3; k++) {
    float fromA = k == 1 ? lowA : low[0][k];
    float fromB = k == 1 ? lowB : low[1][k];
    mid[0][k] = fromA + (top[0][k] - fromA) * bandA;
    mid[1][k] = fromB + (top[1][k] - fromB) * bandB;
  }
  shaded(rockCol, gColours->rock, 1.0f, tint);
  shaded(footCol, gColours->rockFoot, 1.0f, tint);
  shaded(midCol, gColours->rock, 0.78f, tint);

  memcpy(p[0], top[0], sizeof(p[0]));
  memcpy(p[1], mid[0], sizeof(p[0]));
  memcpy(p[2], mid[1], sizeof(p[0]));
  memcpy(p[3], top[1], sizeof(p[0]));
  memcpy(col[0], rockCol, 4);
  memcpy(col[1], midCol, 4);
  memcpy(col[2], midCol, 4);
  memcpy(col[3], rockCol, 4);
  if (!addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                   SCENE3D_MATERIAL_ROCK, false)) {
    return false;
  }
  memcpy(p[0], mid[0], sizeof(p[0]));
  memcpy(p[1], low[0], sizeof(p[0]));
  memcpy(p[2], low[1], sizeof(p[0]));
  memcpy(p[3], mid[1], sizeof(p[0]));
  memcpy(col[0], midCol, 4);
  memcpy(col[1], footCol, 4);
  memcpy(col[2], footCol, 4);
  memcpy(col[3], midCol, 4);
  if (!addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                   SCENE3D_MATERIAL_ROCK, false)) {
    return false;
  }
  /* A leaning face is closed at each end, seen from either side, since the
     face that carries on from it may lean differently or not at all. */
  for (k = 0; k < 2 && lean; k++) {
    float cheek[3][3];
    uint8_t cheekCol[3][4];
    float t;
    int j;
    if ((k == 0 ? outA : outB) <= 0.0f) continue;
    memcpy(cheek[0], top[k], sizeof(cheek[0]));
    memcpy(cheek[1], low[k], sizeof(cheek[1]));
    memcpy(cheek[2], top[k], sizeof(cheek[2]));
    cheek[2][1] = low[k][1];
    memcpy(cheekCol[0], rockCol, 4);
    memcpy(cheekCol[1], footCol, 4);
    memcpy(cheekCol[2], footCol, 4);
    if (!addTriCols(out, (const float (*)[3])cheek,
                    (const uint8_t (*)[4])cheekCol, SCENE3D_MATERIAL_ROCK)) {
      return false;
    }
    for (j = 0; j < 3; j++) {
      t = cheek[1][j];
      cheek[1][j] = cheek[2][j];
      cheek[2][j] = t;
    }
    if (!addTriCols(out, (const float (*)[3])cheek,
                    (const uint8_t (*)[4])cheekCol, SCENE3D_MATERIAL_ROCK)) {
      return false;
    }
  }
  foot->rock = lean;
  memcpy(foot->a, low[0], sizeof(foot->a));
  memcpy(foot->b, low[1], sizeof(foot->b));
  return true;
}

/* Fills the wedge left open at a corner where two of a square's rock faces
 * lean out in different directions. */
static bool addCliffCorners(Scene3dMesh *out, int mx, int my,
                            const GroundSquare *mine, const CliffFoot foot[4],
                            const uint8_t tint[4]) {
  uint8_t col[3][4];
  bool ok = true;
  int c, i, j, k;

  shaded(col[0], gColours->rock, 0.9f, tint);
  shaded(col[1], gColours->rockFoot, 1.0f, tint);
  memcpy(col[2], col[1], 4);
  for (c = 0; c < 4 && ok; c++) {
    const float *feet[2];
    float p[3][3], centre[3], n[3], d1[3], d2[3];
    int found = 0;
    for (i = 0; i < 4 && found < 2; i++) {
      if (!foot[i].rock) continue;
      if (kEdges[i].a == c) feet[found++] = foot[i].a;
      else if (kEdges[i].b == c) feet[found++] = foot[i].b;
    }
    if (found < 2) continue;
    cornerPoint(p[0], mx, my, c, mine->corner[c]);
    memcpy(p[1], feet[0], sizeof(p[1]));
    memcpy(p[2], feet[1], sizeof(p[2]));
    /* Wound so that it faces away from the square. */
    centre[0] = (float)mx + 0.5f;
    centre[1] = p[0][1];
    centre[2] = (float)my + 0.5f;
    for (k = 0; k < 3; k++) {
      d1[k] = p[1][k] - p[0][k];
      d2[k] = p[2][k] - p[0][k];
    }
    n[0] = d1[1] * d2[2] - d1[2] * d2[1];
    n[2] = d1[0] * d2[1] - d1[1] * d2[0];
    if (n[0] * (p[0][0] - centre[0]) + n[2] * (p[0][2] - centre[2]) < 0.0f) {
      for (j = 0; j < 3; j++) {
        float t = p[1][j];
        p[1][j] = p[2][j];
        p[2][j] = t;
      }
    }
    ok = addTriCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                    SCENE3D_MATERIAL_ROCK);
  }
  return ok;
}

/* What shows a cliff from straight above, where its face cannot be seen: on
 * the square at its foot a shade that fades towards the square's middle, and
 * on the square at its top a pale edge. Both are see-through and lie just
 * over the ground. `towards` is how far to the middle the strip reaches. */
static bool addEdgeStrip(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                         const float corner[4], float towards,
                         const uint8_t atEdge[4], const uint8_t inside[4]) {
  float p[4][3], centre[3];
  uint8_t col[4][4];
  int k;

  centre[0] = (float)mx + 0.5f;
  centre[1] = withinSquare(corner, 0.5f, 0.5f) + CLIFF_LIFT;
  centre[2] = (float)my + 0.5f;
  /* e->a is on the left seen from outside, so from above the order b, a and
     then inward is counter-clockwise. */
  cornerPoint(p[0], mx, my, e->b, corner[e->b] + CLIFF_LIFT);
  cornerPoint(p[1], mx, my, e->a, corner[e->a] + CLIFF_LIFT);
  for (k = 0; k < 3; k++) {
    p[2][k] = p[1][k] + (centre[k] - p[1][k]) * towards;
    p[3][k] = p[0][k] + (centre[k] - p[0][k]) * towards;
  }
  memcpy(col[0], atEdge, 4);
  memcpy(col[1], atEdge, 4);
  memcpy(col[2], inside, 4);
  memcpy(col[3], inside, 4);
  return addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                     SCENE3D_MATERIAL_PLAIN, true);
}

/* The shade and the pale edge for each of a square's edges that is the foot
 * or the top of a cliff. */
static bool addCliffMarks(Scene3dMesh *out, int mx, int my,
                          const GroundSquare *mine, const GroundSquare next[8],
                          const uint8_t tint[4]) {
  static const Rgb kLip = { 232, 226, 196 };
  uint8_t shade[4] = { 0, 0, 0, 150 }, clear[4] = { 0, 0, 0, 0 };
  uint8_t lip[4], lipClear[4];
  bool ok = true;
  int i;

  if (mine->kind == SCENE3D_GROUND_BUILDING ||
      mine->kind == SCENE3D_GROUND_HALF_BUILDING || isWater(mine->kind)) {
    return true;
  }
  shaded(lip, kLip, 1.0f, tint);
  lip[3] = 150;
  memcpy(lipClear, lip, 4);
  lipClear[3] = 0;
  for (i = 0; i < 4 && ok; i++) {
    const GroundEdge *e = &kEdges[i];
    const GroundSquare *n = &next[i];
    float upA, upB;
    if (n->kind == SCENE3D_GROUND_UNSEEN) continue;
    if (n->kind == SCENE3D_GROUND_BUILDING ||
        n->kind == SCENE3D_GROUND_HALF_BUILDING) {
      continue;
    }
    /* How far the neighbour stands above this square along the edge. */
    upA = n->corner[e->na] - mine->corner[e->a];
    upB = n->corner[e->nb] - mine->corner[e->b];
    if (upA >= CLIFF_FACE_MIN || upB >= CLIFF_FACE_MIN) {
      ok = addEdgeStrip(out, mx, my, e, mine->corner, CLIFF_SHADE, shade,
                        clear);
    } else if (-upA >= CLIFF_FACE_MIN || -upB >= CLIFF_FACE_MIN) {
      ok = addEdgeStrip(out, mx, my, e, mine->corner, CLIFF_LIP, lip,
                        lipClear);
    }
  }
  return ok;
}

/* ---- roads and bridges ---- */

#define ROAD_EDGE 0.18f /* verge each side of a road */
#define ROAD_LINE 0.03f /* half the width of the centre line */

/* A straight piece of road across the whole square: verge (or a bridge's
 * kerb), asphalt and one dash of centre line. alongX is a road running east
 * to west. outer is where the outer strips start, 0 for a road's verge;
 * outerCol is the first strip's colour and outerCol2 the last's. Where
 * surface is not -1 every strip but the line is drawn with its image, which
 * runs along the road. */
static bool addRoadStraight(Scene3dMesh *out, int mx, int my,
                            const float corner[4], bool alongX, float outer,
                            const uint8_t outerCol[4],
                            const uint8_t outerCol2[4],
                            const uint8_t asphaltCol[4],
                            const uint8_t lineCol[4], int surface) {
  /* Strips across the road, then the middle strip in three along it. */
  const float across[6] = { outer,          ROAD_EDGE, 0.5f - ROAD_LINE,
                            0.5f + ROAD_LINE, 1.0f - ROAD_EDGE, 1.0f - outer };
  const float along[4] = { 0.0f, 0.25f, 0.75f, 1.0f };
  bool ok = true;
  int s, a;

  for (s = 0; s < 5 && ok; s++) {
    const uint8_t *col = s == 0 ? outerCol : s == 4 ? outerCol2 : asphaltCol;
    float mat = (s == 0 || s == 4) && outer == 0.0f ? SCENE3D_MATERIAL_GROUND
                                                    : SCENE3D_MATERIAL_PLAIN;
    uint32_t first = out->vertCount;
    if (s == 2) {
      for (a = 0; a < 3 && ok; a++) {
        const uint8_t *c = a == 1 ? lineCol : asphaltCol;
        first = out->vertCount;
        ok = alongX ? addCell(out, mx, my, corner, along[a], across[2],
                              along[a + 1], across[3], c,
                              SCENE3D_MATERIAL_PLAIN)
                    : addCell(out, mx, my, corner, across[2], along[a],
                              across[3], along[a + 1], c,
                              SCENE3D_MATERIAL_PLAIN);
        if (a != 1) markOne(out, first, surface, !alongX, 0.0f);
      }
      continue;
    }
    ok = alongX ? addCell(out, mx, my, corner, 0.0f, across[s], 1.0f,
                          across[s + 1], col, mat)
                : addCell(out, mx, my, corner, across[s], 0.0f, across[s + 1],
                          1.0f, col, mat);
    markOne(out, first, surface, !alongX, 0.0f);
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

  shaded(asphaltCol, gColours->road, 1.0f, tint);
  shaded(lineCol, gColours->roadLines, 1.0f, tint);
  if (!east && !west) {
    return addRoadStraight(out, mx, my, mine->corner, false, 0.0f, midCol,
                           midCol, asphaltCol, lineCol, -1);
  }
  if (!north && !south) {
    return addRoadStraight(out, mx, my, mine->corner, true, 0.0f, midCol,
                           midCol, asphaltCol, lineCol, -1);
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

#define RAIL_WIDE   0.05f

/* A bridge's deck, rails and pier over the water already drawn. Each side of
 * the square is settled on its own by what lies past it. Past water the deck
 * stops DECK_EDGE short and has a kerb and a rail. Past anything else,
 * another bridge, a road, a base or land, the deck runs to the edge with
 * nothing on it, so that bridges beside each other are one deck whatever
 * shape they make and the rails follow the water round it. A deck open at
 * two opposite sides and railed along the other two is a road and has a
 * centre line. */
static bool addBridge(Scene3dMesh *out, int mx, int my,
                      const GroundSquare *mine, const GroundSquare next[8],
                      const uint8_t tint[4]) {
  /* Round the square's corners: north west, north east, south east, south
     west, as next has them from 4, and the two sides that meet at each. */
  static const int kCornerSides[4][2] = { { 3, 0 }, { 2, 0 }, { 2, 1 }, { 3, 1 } };
  bool rail[4]; /* north, south, east, west, as next has them */
  uint8_t asphaltCol[4], lineCol[4], kerbCol[4], railCol[4], underCol[4];
  float deck[4], cutX[4], cutZ[4];
  float deckY = withinSquare(mine->ground, 0.5f, 0.5f);
  float waterY = deckY + SCENE3D_RIVER_LEVEL - SCENE3D_RIVER_DEPTH;
  float x0, x1, z0, z1;
  uint32_t faces = SCENE3D_FACE_DOWN, partFirst;
  bool roadX, roadZ, ok = true;
  int i, j;

  for (i = 0; i < 4; i++) {
    rail[i] = isWater(next[i].kind) && next[i].kind != SCENE3D_GROUND_BRIDGE;
    deck[i] = deckY;
  }
  z0 = rail[0] ? DECK_EDGE : 0.0f;
  z1 = rail[1] ? 1.0f - DECK_EDGE : 1.0f;
  x1 = rail[2] ? 1.0f - DECK_EDGE : 1.0f;
  x0 = rail[3] ? DECK_EDGE : 0.0f;
  roadX = rail[0] && rail[1] && !rail[2] && !rail[3];
  roadZ = rail[2] && rail[3] && !rail[0] && !rail[1];
  shaded(asphaltCol, gColours->road, 1.0f, tint);
  shaded(lineCol, gColours->roadLines, 1.0f, tint);
  shaded(kerbCol, gColours->bridgeEdge, 1.0f, tint);
  shaded(railCol, gColours->bridgeRail, 1.0f, tint);
  shaded(underCol, gColours->bridgePier, 1.0f, tint);

  /* The top: kerb along the railed sides and asphalt inside them. */
  if (roadX || roadZ) {
    ok = addRoadStraight(out, mx, my, deck, roadX, DECK_EDGE, kerbCol, kerbCol,
                         asphaltCol, lineCol, SCENE3D_SURFACE_BRIDGE_DECK);
  } else {
    cutX[0] = x0;
    cutX[1] = rail[3] ? ROAD_EDGE : x0;
    cutX[2] = rail[2] ? 1.0f - ROAD_EDGE : x1;
    cutX[3] = x1;
    cutZ[0] = z0;
    cutZ[1] = rail[0] ? ROAD_EDGE : z0;
    cutZ[2] = rail[1] ? 1.0f - ROAD_EDGE : z1;
    cutZ[3] = z1;
    uint32_t first = out->vertCount;
    for (i = 0; i < 3 && ok; i++) {
      for (j = 0; j < 3 && ok; j++) {
        if (cutX[i + 1] <= cutX[i] || cutZ[j + 1] <= cutZ[j]) continue;
        ok = addCell(out, mx, my, deck, cutX[i], cutZ[j], cutX[i + 1],
                     cutZ[j + 1], (i == 1 && j == 1) ? asphaltCol : kerbCol,
                     SCENE3D_MATERIAL_PLAIN);
      }
    }
    markOne(out, first, SCENE3D_SURFACE_BRIDGE_DECK, false, 0.0f);
  }

  /* The slab under it, with a face wherever its side shows over water. A
     skin's image hangs from the deck's top down the slab and the pier. */
  if (rail[0]) faces |= SCENE3D_FACE_NORTH;
  if (rail[1]) faces |= SCENE3D_FACE_SOUTH;
  if (rail[2]) faces |= SCENE3D_FACE_EAST;
  if (rail[3]) faces |= SCENE3D_FACE_WEST;
  partFirst = out->vertCount;
  ok = ok && addBoxIn(out, mx, my, x0, z0, x1, z1, deckY - DECK_THICK, deckY,
                      underCol, faces, SCENE3D_MATERIAL_PLAIN);
  markOne(out, partFirst, SCENE3D_SURFACE_BRIDGE_PIER, false, deckY);
  partFirst = out->vertCount;

  /* The rails: those north and south run the deck's whole width, and those
     east and west fit between them. */
  {
    float railZ0 = rail[0] ? z0 + RAIL_WIDE : z0;
    float railZ1 = rail[1] ? z1 - RAIL_WIDE : z1;
    const uint32_t all = SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN;
    if (rail[0]) {
      ok = ok && addBoxIn(out, mx, my, x0, z0, x1, z0 + RAIL_WIDE, deckY,
                          deckY + RAIL_HIGH, railCol, all,
                          SCENE3D_MATERIAL_PLAIN);
    }
    if (rail[1]) {
      ok = ok && addBoxIn(out, mx, my, x0, z1 - RAIL_WIDE, x1, z1, deckY,
                          deckY + RAIL_HIGH, railCol, all,
                          SCENE3D_MATERIAL_PLAIN);
    }
    if (rail[2]) {
      ok = ok && addBoxIn(out, mx, my, x1 - RAIL_WIDE, railZ0, x1, railZ1,
                          deckY, deckY + RAIL_HIGH, railCol, all,
                          SCENE3D_MATERIAL_PLAIN);
    }
    if (rail[3]) {
      ok = ok && addBoxIn(out, mx, my, x0, railZ0, x0 + RAIL_WIDE, railZ1,
                          deckY, deckY + RAIL_HIGH, railCol, all,
                          SCENE3D_MATERIAL_PLAIN);
    }
  }

  /* A corner with a bridge past each of its two sides and water across it:
     the rails of those two bridges stop at this square's edges, and a piece
     of rail round the corner joins them. */
  for (i = 0; i < 4 && ok; i++) {
    Scene3dGroundKind across = next[4 + i].kind;
    bool east = i == 1 || i == 2, south = i == 2 || i == 3;
    float ax0, ax1, az0, az1, bx0, bx1, bz0, bz1;
    const uint32_t all = SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN;
    if (next[kCornerSides[i][0]].kind != SCENE3D_GROUND_BRIDGE ||
        next[kCornerSides[i][1]].kind != SCENE3D_GROUND_BRIDGE ||
        !isWater(across) || across == SCENE3D_GROUND_BRIDGE) {
      continue;
    }
    /* One piece along the east-to-west rail's line out to the edge, one
       along the north-to-south rail's from there to the other edge. */
    az0 = south ? 1.0f - DECK_EDGE - RAIL_WIDE : DECK_EDGE;
    az1 = az0 + RAIL_WIDE;
    bx0 = east ? 1.0f - DECK_EDGE - RAIL_WIDE : DECK_EDGE;
    bx1 = bx0 + RAIL_WIDE;
    ax0 = east ? bx0 : 0.0f;
    ax1 = east ? 1.0f : bx1;
    bz0 = south ? az1 : 0.0f;
    bz1 = south ? 1.0f : az0;
    ok = addBoxIn(out, mx, my, ax0, az0, ax1, az1, deckY, deckY + RAIL_HIGH,
                  railCol, all, SCENE3D_MATERIAL_PLAIN) &&
         addBoxIn(out, mx, my, bx0, bz0, bx1, bz1, deckY, deckY + RAIL_HIGH,
                  railCol, all, SCENE3D_MATERIAL_PLAIN);
  }
  markOne(out, partFirst, SCENE3D_SURFACE_BRIDGE_RAIL, false,
          deckY + RAIL_HIGH);
  partFirst = out->vertCount;

  /* The pier: long across a road, square under anything else. */
  if (roadX) {
    ok = ok && addBoxIn(out, mx, my, 0.40f, 0.16f, 0.60f, 0.84f, waterY,
                        deckY - DECK_THICK, underCol, SCENE3D_FACE_SIDES,
                        SCENE3D_MATERIAL_PLAIN);
  } else if (roadZ) {
    ok = ok && addBoxIn(out, mx, my, 0.16f, 0.40f, 0.84f, 0.60f, waterY,
                        deckY - DECK_THICK, underCol, SCENE3D_FACE_SIDES,
                        SCENE3D_MATERIAL_PLAIN);
  } else {
    ok = ok && addBoxIn(out, mx, my, 0.38f, 0.38f, 0.62f, 0.62f, waterY,
                        deckY - DECK_THICK, underCol, SCENE3D_FACE_SIDES,
                        SCENE3D_MATERIAL_PLAIN);
  }
  markOne(out, partFirst, SCENE3D_SURFACE_BRIDGE_PIER, false, deckY);
  return ok;
}

/* ---- water ---- */

static const uint8_t *waterColour(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_DEEP_SEA ? gColours->deepSea : gColours->river;
}

/* One point of a water square: a corner, the middle of an edge, or the
 * square's own middle. */
typedef struct WaterPoint {
  float   x, z;
  float   bed, top;    /* heights of the bed and of the water over it */
  uint8_t bedCol[4];
  uint8_t topCol[4];   /* alpha is the depth, SCENE3D_WATER_ALPHA */
} WaterPoint;

static void waterPointFinish(WaterPoint *w, const float rgb[3],
                             const uint8_t tint[4]) {
  Rgb c;
  int k;
  for (k = 0; k < 3; k++) c[k] = (uint8_t)(rgb[k] + 0.5f);
  shaded(w->topCol, c, 1.0f, tint);
  w->topCol[3] = SCENE3D_WATER_ALPHA(w->top - w->bed);
}

/* Painted water: a bed that runs up to meet any land beside it, and over it
 * a see-through surface that knows how deep it is at every point, so the
 * drawer can make the shallows pale and put foam along the shore. A square in
 * open water is two flat quads; one beside land is a fan of eight, so that a
 * river one square wide is a channel and not a row of ponds. */
static bool addWater(Scene3dMesh *out, int mx, int my, const GroundSquare *mine,
                     const GroundSquare next[8], const uint8_t tint[4],
                     const uint8_t cornerCol[4][4]) {
  /* Round the square from the north west, counter-clockwise seen from
     above: corner, then the middle of the edge that follows it. */
  static const int kRingCorner[4] = { NW, SW, SE, NE };
  static const int kRingEdge[4] = { 3, 1, 2, 0 }; /* W, S, E, N in kEdges */
  WaterPoint ring[8], centre;
  uint8_t sandCol[4], deepCol[4];
  float own[3], rgb[3];
  float ownDepth = depthOfKind(mine->kind);
  bool anyRaised = false;
  bool ok = true;
  int i, k;

  shaded(sandCol, gColours->shore, 1.0f, tint);
  shaded(deepCol, mine->kind == SCENE3D_GROUND_DEEP_SEA ? gColours->seaBed : gColours->riverBed,
         1.0f, tint);
  for (k = 0; k < 3; k++) own[k] = (float)waterColour(mine->kind)[k];

  for (i = 0; i < 4; i++) {
    int c = kRingCorner[i];
    WaterPoint *w = &ring[i * 2];
    int count = 1, j;
    bool raised;
    w->x = (float)(mx + ((c == SE || c == NE) ? 1 : 0));
    w->z = (float)(my + ((c == SW || c == SE) ? 1 : 0));
    w->bed = mine->corner[c];
    w->top = mine->water[c];
    raised = w->bed > w->top;
    anyRaised = anyRaised || raised;
    memcpy(w->bedCol, raised ? cornerCol[c] : deepCol, 4);
    for (k = 0; k < 3; k++) rgb[k] = own[k];
    for (j = 0; j < 3; j++) {
      const GroundSquare *n = &next[kCornerShare[c][j]];
      if (n->kind == SCENE3D_GROUND_UNSEEN || !isWater(n->kind)) continue;
      for (k = 0; k < 3; k++) rgb[k] += (float)waterColour(n->kind)[k];
      count++;
    }
    for (k = 0; k < 3; k++) rgb[k] /= (float)count;
    waterPointFinish(w, rgb, tint);
  }
  for (i = 0; i < 4; i++) {
    const GroundEdge *e = &kEdges[kRingEdge[i]];
    const GroundSquare *n = &next[kRingEdge[i]];
    WaterPoint *w = &ring[i * 2 + 1];
    bool seen = n->kind != SCENE3D_GROUND_UNSEEN;
    bool land = seen && !isWater(n->kind);
    w->x = (float)mx + 0.5f + 0.5f * (float)e->dx;
    w->z = (float)my + 0.5f + 0.5f * (float)e->dy;
    w->top = (mine->water[e->a] + mine->water[e->b]) * 0.5f;
    if (land) {
      w->bed = (mine->corner[e->a] + mine->corner[e->b]) * 0.5f;
      memcpy(w->bedCol, sandCol, 4);
      anyRaised = true;
    } else {
      float depth = seen ? (ownDepth + depthOfKind(n->kind)) * 0.5f : ownDepth;
      w->bed = w->top - depth;
      memcpy(w->bedCol, deepCol, 4);
    }
    for (k = 0; k < 3; k++) {
      rgb[k] = seen && !land ? (own[k] + (float)waterColour(n->kind)[k]) * 0.5f
                             : own[k];
    }
    waterPointFinish(w, rgb, tint);
  }
  centre.x = (float)mx + 0.5f;
  centre.z = (float)my + 0.5f;
  centre.top = withinSquare(mine->water, 0.5f, 0.5f);
  centre.bed = centre.top - ownDepth;
  memcpy(centre.bedCol, deepCol, 4);
  waterPointFinish(&centre, own, tint);

  if (!anyRaised) {
    float p[4][3];
    uint8_t col[4][4];
    for (i = 0; i < 4; i++) {
      const WaterPoint *w = &ring[i * 2];
      p[i][0] = w->x;
      p[i][1] = w->bed;
      p[i][2] = w->z;
      memcpy(col[i], w->bedCol, 4);
    }
    ok = addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                     SCENE3D_MATERIAL_GROUND, false);
    for (i = 0; i < 4; i++) {
      p[i][1] = ring[i * 2].top;
      memcpy(col[i], ring[i * 2].topCol, 4);
    }
    return ok && addQuadCols(out, (const float (*)[3])p,
                             (const uint8_t (*)[4])col,
                             SCENE3D_MATERIAL_WATER, false);
  }

  /* The bed: eight flat triangles round the middle. */
  for (i = 0; i < 8 && ok; i++) {
    const WaterPoint *a = &ring[i], *b = &ring[(i + 1) & 7];
    float p[3][3];
    uint8_t col[3][4];
    p[0][0] = centre.x;
    p[0][1] = centre.bed;
    p[0][2] = centre.z;
    p[1][0] = a->x;
    p[1][1] = a->bed;
    p[1][2] = a->z;
    p[2][0] = b->x;
    p[2][1] = b->bed;
    p[2][2] = b->z;
    memcpy(col[0], centre.bedCol, 4);
    memcpy(col[1], a->bedCol, 4);
    memcpy(col[2], b->bedCol, 4);
    ok = addTriCols(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                    SCENE3D_MATERIAL_GROUND);
  }
  /* The surface: the same eight, sharing their points. */
  if (ok && scene3dMeshReserve(out, 9, 24)) {
    static const float up[3] = { 0.0f, 1.0f, 0.0f };
    uint32_t base = out->vertCount;
    float pos[3];
    for (i = 0; i < 8; i++) {
      pos[0] = ring[i].x;
      pos[1] = ring[i].top;
      pos[2] = ring[i].z;
      putVert(out, pos, up, SCENE3D_MATERIAL_WATER, ring[i].topCol);
    }
    pos[0] = centre.x;
    pos[1] = centre.top;
    pos[2] = centre.z;
    putVert(out, pos, up, SCENE3D_MATERIAL_WATER, centre.topCol);
    for (i = 0; i < 8; i++) {
      out->indices[out->indexCount++] = base + 8;
      out->indices[out->indexCount++] = base + (uint32_t)i;
      out->indices[out->indexCount++] = base + (uint32_t)((i + 1) & 7);
    }
  } else {
    ok = false;
  }
  return ok;
}

/* ---- the soft ground ---- */

/* The painted ground is one continuous surface. Each square's own height
 * (and, under water, its bed) sits at the square's middle, and the surface
 * between four middles is their blend. Squares that belong together, a
 * gentle slope or one body of water, blend evenly. Where two of them do not,
 * across a cliff or a shore, each side keeps its own level and the change
 * between them is squeezed into a short steep band that follows the line
 * where the two sides weigh the same. That line cuts across corners, so a
 * diagonal run of steps is one slanted cliff or shore and a corner is
 * rounded. A square with a road, a wall, a pillbox or a base outweighs its
 * neighbours, which moves the band off it and leaves it square.
 *
 * A square is drawn from the surface at five places along each side, closer
 * together near the edges where the bands lie. */
#define SOFT_CELLS 4
static const float kSoftAt[SOFT_CELLS + 1] = { 0.0f, 0.18f, 0.5f, 0.82f,
                                               1.0f };
#define SOFT_HARD_WEIGHT 4.0f  /* how far a square with a footing outweighs
                                  one without */
#define SOFT_ROCK_SLOPE  0.62f /* a face whose normal rises less than this
                                  is bare rock */
#define SOFT_NORMAL_STEP 0.06f /* how far apart the surface is read to find
                                  which way it faces */

/* Where the squares' kinds come from: the map being built, or a record of
 * one, or neither, which is grass everywhere. */
typedef struct SoftCtx {
  const OverviewMap *om;
  const Scene3dGroundSeen *seen; /* a view's own record of its map, read
                                    where there is no om */
  const uint8_t     *heights;
  /* The squares of the chunk being built and SOFT_KEPT_MARGIN round it,
     read once. NULL when nothing is kept. */
  const struct SoftNode *kept;
  int                    keptX, keptY; /* the first kept square */
  /* For each kept square, whether softIsPlain found it plain: 1, 0, or -1
     for not yet asked. NULL when nothing is kept. */
  signed char           *keptPlain;
  /* For the square (tintX, tintY), what softTintState found: every place on
     it is live ground's tint (1), remembered ground's (2), or must be worked
     out (0). Anything else, or any other square, is worked out. */
  int                    tintX, tintY, tintState;
} SoftCtx;

#define SOFT_KEPT_MARGIN 3
#define SOFT_KEPT_ACROSS (SCENE3D_CHUNK_SQUARES + 2 * SOFT_KEPT_MARGIN)

typedef struct SoftNode {
  int   units;  /* the square's height units */
  float h;      /* the same in world units */
  float bed;    /* the solid surface: h, or the bed under water */
  float level;  /* the water's surface, for a water square */
  float weight;
  bool  water, wall, deep;
  bool  unknown; /* nobody has seen the square: grass, unless it is beside
                    water, which it then carries on */
  bool  deck;    /* a bridge: water with a deck over it */
} SoftNode;

/* What the surface is at one point. */
typedef struct SoftSample {
  float y;      /* the solid surface */
  float ground; /* the height field among the water squares round the point,
                   for a point in water */
  float water;  /* the water's surface, where wet is above 0 */
  float wet;    /* how much of the point's surroundings is water, 0..1 */
  float sea;    /* how much of that water is deep sea, 0..1 */
  float above;  /* how far higher ground close by stands over the point */
  float below;  /* how far the point stands over lower ground close by */
  float wall;   /* how much of the point's surroundings is a wall, 0..1 */
} SoftSample;

static void softNode(const SoftCtx *ctx, int mx, int my, SoftNode *n) {
  Scene3dGroundKind kind = SCENE3D_GROUND_GRASS;
  bool pill = false; /* a pillbox stands on the square */

  if (ctx->kept != NULL) {
    int kx = mx - ctx->keptX, ky = my - ctx->keptY;
    if (kx >= 0 && kx < SOFT_KEPT_ACROSS && ky >= 0 && ky < SOFT_KEPT_ACROSS) {
      *n = ctx->kept[kx * SOFT_KEPT_ACROSS + ky];
      return;
    }
  }
  if (mx < 0) mx = 0;
  if (mx > MAP_ARRAY_SIZE - 1) mx = MAP_ARRAY_SIZE - 1;
  if (my < 0) my = 0;
  if (my > MAP_ARRAY_SIZE - 1) my = MAP_ARRAY_SIZE - 1;
  if (ctx->om != NULL) {
    kind = groundKindAt(ctx->om, mx, my);
    pill = scene3dGroundPillOfTile(ctx->om->tile[mx][my], NULL, NULL);
  } else if (ctx->seen != NULL) {
    kind = scene3dGroundKindOfTile(scene3dGroundTileBeneath(
        ctx->seen->tile[mx][my], ctx->seen->under[mx][my]));
    pill = scene3dGroundPillOfTile(ctx->seen->tile[mx][my], NULL, NULL);
  }
  /* Ground nobody has seen is taken for grass at its own height. */
  n->unknown = kind == SCENE3D_GROUND_UNSEEN;
  if (n->unknown) kind = SCENE3D_GROUND_GRASS;
  n->units = ctx->heights != NULL ? SCENE3D_HEIGHT_AT(ctx->heights, mx, my) : 0;
  n->h = (float)n->units * SCENE3D_HEIGHT_STEP;
  n->water = isWater(kind);
  n->deep = kind == SCENE3D_GROUND_DEEP_SEA;
  n->wall = kind == SCENE3D_GROUND_BUILDING ||
            kind == SCENE3D_GROUND_HALF_BUILDING;
  n->level = n->h + levelOfKind(kind, true);
  n->bed = n->water ? n->level - depthOfKind(kind) : n->h;
  /* A pillbox on land keeps its square level under it whatever the ground
     there is; one in water is water like any other. */
  n->weight = (n->wall || kind == SCENE3D_GROUND_ROAD ||
               kind == SCENE3D_GROUND_PILL || kind == SCENE3D_GROUND_BASE ||
               (pill && !n->water))
                  ? SOFT_HARD_WEIGHT
                  : 1.0f;
  n->deck = kind == SCENE3D_GROUND_BRIDGE;
}

/* ---- where a bridge lands ---- */

/* A bridge's deck rests on any land beside it: there the land keeps its own
 * height right up to the edge of its square, the whole width of the square,
 * and does not fall away into a bank as it does beside open water. The deck
 * then meets ground at its own level and a tank drives from one to the
 * other without dipping. Under the deck the ground falls from
 * that edge to the bed, and to either side of the square the bank comes
 * back within ABUT_SIDE. Only where land and bridge are at one height. */
#define ABUT_BACK 0.18f /* how far into the land its full strength holds, and
                           how far under the deck it runs out */
#define ABUT_SIDE 0.18f /* how far past the square's sides it runs out */

/* How strongly a bridge's landing holds the surface at a point between the
 * middles of a bridge square and a land square beside it: `along` is how far
 * the point is from the bridge's middle towards the land's, 0..1, and `off`
 * how far it is to one side of the line between them. */
static float abutStrength(float along, float off) {
  float s = along - 0.5f, f, g;
  if (s >= 0.0f) {
    f = s <= ABUT_BACK ? 1.0f : 1.0f - (s - ABUT_BACK) / (0.5f - ABUT_BACK);
  } else {
    f = 1.0f + s / ABUT_BACK;
  }
  g = off <= 0.5f ? 1.0f : 1.0f - (off - 0.5f) / ABUT_SIDE;
  if (f <= 0.0f || g <= 0.0f) return 0.0f;
  return f * g;
}

/* Lifts the surface at a point among four squares' middles (north west,
 * north east, south west, south east; u and v are how far the point is from
 * the first towards the east and the south) to the land wherever a bridge
 * among them lands on land among them. Gives back how strongly it did. */
static float abutLift(const SoftNode n[4], float u, float v, float *y) {
  /* Each pair of squares side by side: the two, whether they lie east to
     west, and which of u and v runs along them. */
  static const int kSide[4][3] = {
    { 0, 1, 1 }, { 2, 3, 1 }, { 0, 2, 0 }, { 1, 3, 0 }
  };
  float most = 0.0f;
  int k;

  for (k = 0; k < 4; k++) {
    const SoftNode *a = &n[kSide[k][0]], *b = &n[kSide[k][1]];
    bool eastWest = kSide[k][2] != 0;
    float along = eastWest ? u : v;
    float off = eastWest ? (k == 0 ? v : 1.0f - v) : (k == 2 ? u : 1.0f - u);
    const SoftNode *land;
    float strength;

    if (a->deck && !b->water) {
      land = b;
    } else if (b->deck && !a->water) {
      land = a;
      along = 1.0f - along;
    } else {
      continue;
    }
    if (a->units != b->units) continue;
    strength = abutStrength(along, off);
    if (strength <= 0.0f) continue;
    *y += (land->h - *y) * strength;
    if (strength > most) most = strength;
  }
  return most;
}

/* Whether two squares side by side keep their own levels: land against
 * water, or a step too tall to be a slope. */
static bool softSplit(const SoftNode *a, const SoftNode *b) {
  int diff = a->units - b->units;
  if (diff < 0) diff = -diff;
  return a->water != b->water || diff > SCENE3D_CLIFF_STEP;
}

static void softEval(const SoftCtx *ctx, float x, float z, SoftSample *s) {
  /* The four middles round the point: north west, north east, south west,
     south east. */
  static const int kPair[4][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 } };
  SoftNode n[4];
  float b[4], weigh[4], share[4], bedSum[4];
  float gx = x - 0.5f, gz = z - 0.5f;
  int i = (int)floorf(gx), j = (int)floorf(gz);
  float u = gx - (float)i, v = gz - (float)j;
  float total = 0.0f, wetGround = 0.0f, wetLevel = 0.0f, wetSea = 0.0f;
  int group[4], k, c;
  bool one;

  softNode(ctx, i, j, &n[0]);
  softNode(ctx, i + 1, j, &n[1]);
  softNode(ctx, i, j + 1, &n[2]);
  softNode(ctx, i + 1, j + 1, &n[3]);
  for (k = 0; k < 4; k++) {
    /* A square nobody has seen carries on the water beside it, so the edge
       of what is known is not drawn as a shore. */
    static const int kBeside[4][3] = {
      { 1, 2, 3 }, { 0, 3, 2 }, { 0, 3, 1 }, { 1, 2, 0 }
    };
    if (!n[k].unknown) continue;
    for (c = 0; c < 3; c++) {
      const SoftNode *from = &n[kBeside[k][c]];
      if (from->unknown) continue;
      if (from->water) {
        n[k] = *from;
        n[k].unknown = true;
        n[k].deck = false;
      }
      break;
    }
  }
  b[0] = (1.0f - u) * (1.0f - v);
  b[1] = u * (1.0f - v);
  b[2] = (1.0f - u) * v;
  b[3] = u * v;

  /* Squares that are not split from each other, directly or by way of a
     third, are one group. */
  for (k = 0; k < 4; k++) group[k] = k;
  for (c = 0; c < 3; c++) {
    for (k = 0; k < 4; k++) {
      int p = kPair[k][0], q = kPair[k][1];
      if (softSplit(&n[p], &n[q])) continue;
      if (group[p] < group[q]) group[q] = group[p];
      else group[p] = group[q];
    }
  }
  one = group[1] == 0 && group[2] == 0 && group[3] == 0;

  memset(s, 0, sizeof(*s));
  for (k = 0; k < 4; k++) {
    weigh[k] = share[k] = bedSum[k] = 0.0f;
    s->wall += n[k].wall ? b[k] : 0.0f;
    if (n[k].water) {
      s->wet += b[k];
      wetGround += b[k] * n[k].h;
      wetLevel += b[k] * n[k].level;
      wetSea += n[k].deep ? b[k] : 0.0f;
    }
  }
  if (s->wet > 0.0f) {
    s->ground = wetGround / s->wet;
    s->water = wetLevel / s->wet;
    s->sea = wetSea / s->wet;
  }
  if (one) {
    for (k = 0; k < 4; k++) s->y += b[k] * n[k].bed;
    return;
  }
  for (k = 0; k < 4; k++) {
    weigh[group[k]] += b[k] * n[k].weight;
    share[group[k]] += b[k];
    bedSum[group[k]] += b[k] * n[k].bed;
  }
  for (c = 0; c < 4; c++) {
    /* The fifth power: a group a little ahead takes nearly everything. */
    float w2 = weigh[c] * weigh[c];
    weigh[c] = w2 * w2 * weigh[c];
    total += weigh[c];
  }
  for (c = 0; c < 4; c++) {
    if (share[c] > 0.0f) s->y += weigh[c] / total * (bedSum[c] / share[c]);
  }
  for (c = 0; c < 4; c++) {
    float d;
    if (share[c] <= 0.0f || n[c].water) continue;
    d = bedSum[c] / share[c] - s->y;
    if (d > 0.0f) s->above += share[c] * (d > 1.5f ? 1.5f : d);
    else s->below += share[c] * (d < -1.5f ? 1.5f : -d);
  }
  {
    /* Where a bridge lands the ground is level, and is not a bank's lip. */
    float held = abutLift(n, u, v, &s->y);
    s->above *= 1.0f - held;
    s->below *= 1.0f - held;
  }
}

/* What a call that names no record reads: a copy of the record
 * scene3dGroundSync last compared, whole, and the style of the chunk built
 * last. Every record holds its own tiles, wall tops and style, so nothing a
 * view reads through its own record comes from here. */
static Scene3dGroundSeen gLast;
static bool gHaveLast = false;
/* Whose copy gLast is. Only ever compared, never read through, so it may
 * outlive the record. */
static const Scene3dGroundSeen *gLastOf = NULL;
static bool gLastTiles = false;

/* A record's style as it is kept in it: 0 for not said. */
#define SEEN_STYLE_OF(style) ((uint8_t)((int)(style) + 1))

/* Which of a square's SOFT_CELLS pieces along one side holds fraction f, and
 * how far through the piece it is. */
static int softPiece(float f, float *through) {
  int c = 0;
  while (c < SOFT_CELLS - 1 && f >= kSoftAt[c + 1]) c++;
  *through = (f - kSoftAt[c]) / (kSoftAt[c + 1] - kSoftAt[c]);
  return c;
}

float scene3dGroundHeightAt(const uint8_t *heights, float x, float z) {
  return scene3dGroundHeightAtIn(NULL, heights, x, z);
}

float scene3dGroundHeightAtIn(const Scene3dGroundSeen *seen,
                              const uint8_t *heights, float x, float z) {
  SoftCtx ctx;
  SoftNode own;
  SoftSample s;
  float tx, tz, y[2][2];
  int mx, my, cx, cz, a, b;
  /* Ground drawn from a tile sheet has square corners and its height is
     read the same way. A record says which its view draws; one that has not
     said, and a call with no record, go by the chunk built last. */
  bool tiles = seen != NULL && seen->style != 0
                   ? seen->style == SEEN_STYLE_OF(SCENE3D_GROUND_STYLE_TILES)
                   : gLastTiles;

  if (seen == NULL && gHaveLast) seen = &gLast;
  ctx.om = NULL;
  ctx.tintX = ctx.tintY = -1;
  ctx.tintState = 0;
  ctx.seen = seen;
  ctx.heights = heights;
  ctx.kept = NULL;
  ctx.keptX = ctx.keptY = 0;
  ctx.keptPlain = NULL;
  if (heights == NULL && seen == NULL) return 0.0f;
  /* Compared as floats first: a number too big for an int, or none at all,
     is not converted. */
  if (!(x >= 0.0f && x < (float)MAP_ARRAY_SIZE && z >= 0.0f &&
        z < (float)MAP_ARRAY_SIZE)) {
    return 0.0f;
  }
  mx = (int)x;
  my = (int)z;
  if (tiles) {
    /* Ground drawn from a tile sheet: each square a face between its four
       corners, as buildSquare makes it. */
    float corner[4];
    scene3dGroundCornerHeights(heights, mx, my, corner);
    return withinSquare(corner, x - (float)mx, z - (float)my);
  }
  softNode(&ctx, mx, my, &own);
  if (own.water) {
    softEval(&ctx, x, z, &s);
    return s.ground;
  }
  /* The ground as it is drawn: flat pieces between the places the builder
     reads the surface. */
  cx = softPiece(x - (float)mx, &tx);
  cz = softPiece(z - (float)my, &tz);
  for (a = 0; a < 2; a++) {
    for (b = 0; b < 2; b++) {
      softEval(&ctx, (float)mx + kSoftAt[cx + a], (float)my + kSoftAt[cz + b],
               &s);
      y[a][b] = s.y;
    }
  }
  return (y[0][0] * (1.0f - tx) + y[1][0] * tx) * (1.0f - tz) +
         (y[0][1] * (1.0f - tx) + y[1][1] * tx) * tz;
}

/* One place the builder reads the surface. */
typedef struct SoftVert {
  float      pos[3];
  float      n[3];    /* which way the surface faces there */
  float      tint[3]; /* 1 for live ground, the remembered colour for
                         remembered, between the two on the line where they
                         meet */
  SoftSample s;
} SoftVert;

/* How a square's surface is coloured. Colours are 0..255. */
typedef struct SoftPaint {
  float corner[4][3], mid[3]; /* the ground's colour at the corners and the
                                 middle */
  float material;             /* the ground's material */
  float wet[4], wetMid;       /* how much of a swamp the ground is at the
                                 corners and the middle, 0..1: a corner is
                                 as much swamp as the squares that share
                                 it */
  bool  flat[SOFT_CELLS][SOFT_CELLS]; /* pieces in flatCol and flatMaterial
                                         in place of the ground's */
  float flatCol[3];
  float flatMaterial;
  int   flatSurface;                  /* their surface, -1 for none */
  bool  flatTurned;                   /* its image turned a quarter */
  bool  blended;                      /* the ground is marked with blend */
  float blend[2];                     /* for the drawer's images */
  bool  crater;               /* the inside is a scorched dish */
  bool  decked;               /* a bridge's deck lies over the square: the
                                 ground inside it is held down to deckUnder,
                                 under the deck's own underside, so that none
                                 of it lies in the deck's plane */
  float deckUnder;
} SoftPaint;

/* How far from a point a square still counts towards its tint, in squares
 * from the square's middle. The line where live ground meets remembered
 * ground is not a line on the ground, so the one fades into the other over
 * several squares and reads as haze. Two squares was a soft line from
 * behind the tank and still the plain outline of a rectangle from straight
 * above, where the whole block is in the picture. */
#define SOFT_TINT_REACH 4.0f
#define SOFT_TINT_SQUARES 4 /* SOFT_TINT_REACH in whole squares: how far a
                               square's being live or not changes the ground
                               round it, which scene3dGroundMarkSquare must
                               reach as well */

/* The tint at the place (i, j) of a square's five by five, each 0..4: live
 * ground's or remembered ground's, or between the two by how much of the
 * ground close by is remembered. It depends on where the place is and not
 * on which square asks, so squares agree along their edges. */
static void softTint(const OverviewMap *om, int mx, int my, int i, int j,
                     float tint[3]) {
  float px = (float)mx + kSoftAt[i], pz = (float)my + kSoftAt[j];
  float dim = 0.0f, all = 0.0f, part;
  int x, y;

  for (x = mx - SOFT_TINT_SQUARES; x <= mx + SOFT_TINT_SQUARES; x++) {
    for (y = my - SOFT_TINT_SQUARES; y <= my + SOFT_TINT_SQUARES; y++) {
      float wx = 1.0f - fabsf(px - ((float)x + 0.5f)) / SOFT_TINT_REACH;
      float wz = 1.0f - fabsf(pz - ((float)y + 0.5f)) / SOFT_TINT_REACH;
      float w;
      if (wx <= 0.0f || wz <= 0.0f) continue;
      if (!inMap(x, y) || om->tile[x][y] == OVERVIEW_UNSEEN) continue;
      w = wx * wz;
      all += w;
      if (builtDimmed(om->flags[x][y])) dim += w;
    }
  }
  part = all > 0.0f ? dim / all : 0.0f;
  /* Eased, so the fade has no edge of its own at either end. */
  part = part * part * (3.0f - 2.0f * part);
  tint[0] = 1.0f + ((float)gRemembered[0] / 255.0f - 1.0f) * part;
  tint[1] = 1.0f + ((float)gRemembered[1] / 255.0f - 1.0f) * part;
  tint[2] = 1.0f + ((float)gRemembered[2] / 255.0f - 1.0f) * part;
}

/* Whether everything within the tint's reach of a square is live, or all of
 * it remembered: most squares, and their tint is then the same at every
 * place and needs no working out. */
static int softTintState(const OverviewMap *om, int mx, int my) {
  int x, y, live = 0, dim = 0;
  for (x = mx - SOFT_TINT_SQUARES; x <= mx + SOFT_TINT_SQUARES; x++) {
    for (y = my - SOFT_TINT_SQUARES; y <= my + SOFT_TINT_SQUARES; y++) {
      if (!inMap(x, y) || om->tile[x][y] == OVERVIEW_UNSEEN) continue;
      if (builtDimmed(om->flags[x][y])) dim++;
      else live++;
      if (dim > 0 && live > 0) return 0;
    }
  }
  return dim > 0 ? 2 : 1;
}

/* softTint for the square a SoftCtx is building. */
static void softTintOf(const SoftCtx *ctx, int mx, int my, int i, int j,
                       float tint[3]) {
  if (mx == ctx->tintX && my == ctx->tintY && ctx->tintState == 1) {
    tint[0] = tint[1] = tint[2] = 1.0f;
  } else if (mx == ctx->tintX && my == ctx->tintY && ctx->tintState == 2) {
    tint[0] = (float)gRemembered[0] / 255.0f;
    tint[1] = (float)gRemembered[1] / 255.0f;
    tint[2] = (float)gRemembered[2] / 255.0f;
  } else {
    softTint(ctx->om, mx, my, i, j, tint);
  }
}

static void softVert(const SoftCtx *ctx, int mx, int my, int i, int j,
                     SoftVert *v) {
  const float e = SOFT_NORMAL_STEP;
  SoftSample east, west, north, south;
  float x = (float)mx + kSoftAt[i], z = (float)my + kSoftAt[j];
  float nx, nz, len;

  softEval(ctx, x, z, &v->s);
  softEval(ctx, x + e, z, &east);
  softEval(ctx, x - e, z, &west);
  softEval(ctx, x, z - e, &north);
  softEval(ctx, x, z + e, &south);
  v->pos[0] = x;
  v->pos[1] = v->s.y;
  v->pos[2] = z;
  nx = -(east.y - west.y) / (2.0f * e);
  nz = -(south.y - north.y) / (2.0f * e);
  len = sqrtf(nx * nx + 1.0f + nz * nz);
  v->n[0] = nx / len;
  v->n[1] = 1.0f / len;
  v->n[2] = nz / len;
  softTintOf(ctx, mx, my, i, j, v->tint);
}

/* A vertex whose material is in its tag, so its normal can turn freely from
 * one corner of a triangle to the next. */
static void putSoftVert(Scene3dMesh *out, const float pos[3], const float n[3],
                        float material, const float rgb[3], uint8_t alpha) {
  Scene3dVertex *v = &out->verts[out->vertCount++];
  int k;
  for (k = 0; k < 3; k++) {
    float c = rgb[k];
    v->pos[k] = pos[k];
    v->normal[k] = n[k];
    v->rgba[k] = (uint8_t)(c < 0.0f ? 0.0f : c > 255.0f ? 255.0f : c + 0.5f);
  }
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  v->tag[0] = material;
  v->tag[1] = 0.0f;
  v->rgba[3] = alpha;
}

/* The ground's colour at a place in the square, before any tint: the
 * corners' colours run together and the middle keeps the square's own. */
static void softGroundColour(const SoftPaint *paint, float fx, float fz,
                             float rgb[3]) {
  float ax = 1.0f - fabsf(2.0f * fx - 1.0f), az = 1.0f - fabsf(2.0f * fz - 1.0f);
  float own = ax * az;
  int k;
  for (k = 0; k < 3; k++) {
    float edge = paint->corner[NW][k] * (1.0f - fx) * (1.0f - fz) +
                 paint->corner[NE][k] * fx * (1.0f - fz) +
                 paint->corner[SW][k] * (1.0f - fx) * fz +
                 paint->corner[SE][k] * fx * fz;
    rgb[k] = edge + (paint->mid[k] - edge) * own;
  }
}

/* How much of a swamp the ground is at a place in the square: the corners'
 * shares run together and the middle is the square's own, as its colour is.
 * It goes to the drawer as the length of the vertex's normal, 1 for none to
 * 2 for all swamp, so the mud and reeds fade out over the squares beside a
 * swamp and do not stop at a square's edge. */
static float softGroundWet(const SoftPaint *paint, float fx, float fz) {
  float ax = 1.0f - fabsf(2.0f * fx - 1.0f), az = 1.0f - fabsf(2.0f * fz - 1.0f);
  float edge = paint->wet[NW] * (1.0f - fx) * (1.0f - fz) +
               paint->wet[NE] * fx * (1.0f - fz) +
               paint->wet[SW] * (1.0f - fx) * fz + paint->wet[SE] * fx * fz;
  return edge + (paint->wetMid - edge) * ax * az;
}

/* How much of its light a place keeps beside higher ground and walls. */
static float softShade(const SoftSample *s) {
  float above = s->above * 1.2f;
  if (above > 1.0f) above = 1.0f;
  return 1.0f - 0.42f * above - 0.62f * s->wall;
}

/* The colour of the solid ground at a vertex. */
static void softSolidColour(const SoftPaint *paint, const SoftVert *v, int mx,
                            int my, bool flat, float rgb[3]) {
  float shade = softShade(&v->s);
  int k;

  if (flat) {
    for (k = 0; k < 3; k++) rgb[k] = paint->flatCol[k];
  } else {
    float fx = v->pos[0] - (float)mx, fz = v->pos[2] - (float)my;
    /* A run of even squares drawn as one rectangle is coloured as its first
       square, which reaches past that square: held to the square's own
       edge, where the colour is the one all of them have, it does not run
       on out to black or white. */
    if (fx < 0.0f) fx = 0.0f;
    if (fx > 1.0f) fx = 1.0f;
    if (fz < 0.0f) fz = 0.0f;
    if (fz > 1.0f) fz = 1.0f;
    softGroundColour(paint, fx, fz, rgb);
    if (paint->crater && fx > 0.01f && fx < 0.99f && fz > 0.01f && fz < 0.99f) {
      /* A ring of thrown-up earth, paler than the ground, round a dish
         that darkens to its middle: a hole with a lip, where one dark patch
         from edge to edge looked like a slab lying on the grass. */
      float out = sqrtf((fx - 0.5f) * (fx - 0.5f) + (fz - 0.5f) * (fz - 0.5f)) /
                  0.45f;
      float in = out >= 1.0f ? 0.0f : 1.0f - out;
      for (k = 0; k < 3; k++) {
        float earth = (float)gColours->craterRim[k] +
                      ((float)gColours->craterFloor[k] - (float)gColours->craterRim[k]) *
                          sqrtf(in);
        rgb[k] += (earth - rgb[k]) * 0.92f;
      }
    } else if (v->s.wet > 0.0f && v->s.water > v->s.y) {
      /* Under water the bed darkens with depth. */
      float t = (v->s.water - v->s.y) / 0.26f;
      if (t > 1.0f) t = 1.0f;
      for (k = 0; k < 3; k++) {
        float deep = (float)gColours->riverBed[k] +
                     ((float)gColours->seaBed[k] - (float)gColours->riverBed[k]) * v->s.sea;
        rgb[k] += (deep - rgb[k]) * t;
      }
    } else {
      /* A pale edge where the ground falls away. */
      float lip = v->s.below * 1.5f;
      shade *= 1.0f + 0.12f * (lip > 1.0f ? 1.0f : lip);
    }
  }
  rememberedGrey(rgb, v->tint[gRememberedKey]);
  for (k = 0; k < 3; k++) rgb[k] *= shade * v->tint[k];
}

/* The colour of bare rock at a vertex: dark at a cliff's foot, paler up it,
 * and a shade of its own at every place. */
static void softRockColour(const SoftVert *v, float rgb[3]) {
  float span = v->s.above + v->s.below;
  float up = span > 1e-4f ? v->s.below / span : 0.7f;
  float own = 0.88f + 0.22f * hashUnit(hashSquare((int)floorf(v->pos[0] * 50.0f),
                                                  (int)floorf(v->pos[2] * 50.0f),
                                                  91u));
  int k;
  up = up * up * (3.0f - 2.0f * up);
  for (k = 0; k < 3; k++) {
    float c = (float)gColours->rockFoot[k] + ((float)gColours->rock[k] - (float)gColours->rockFoot[k]) *
                                        (0.25f + 0.75f * up);
    rgb[k] = c * own;
  }
  rememberedGrey(rgb, v->tint[gRememberedKey]);
  for (k = 0; k < 3; k++) rgb[k] *= v->tint[k];
}

/* One triangle of the surface, counter-clockwise seen from above. A steep
 * one that is ground becomes rock. */
static bool softTri(Scene3dMesh *out, const SoftPaint *paint, int mx, int my,
                    const SoftVert *t[3], bool flat) {
  float d1[3], d2[3], face[3], len, top = t[0]->pos[1];
  float material = flat ? paint->flatMaterial : paint->material;
  bool rock = false, wet = false;
  int i, k;

  for (k = 0; k < 3; k++) {
    d1[k] = t[1]->pos[k] - t[0]->pos[k];
    d2[k] = t[2]->pos[k] - t[0]->pos[k];
  }
  face[0] = d1[1] * d2[2] - d1[2] * d2[1];
  face[1] = d1[2] * d2[0] - d1[0] * d2[2];
  face[2] = d1[0] * d2[1] - d1[1] * d2[0];
  len = sqrtf(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
  if (len < 1e-12f) return true;
  for (k = 0; k < 3; k++) face[k] /= len;
  if (!flat && face[1] < SOFT_ROCK_SLOPE) {
    /* A bank that only just clears the water stays sand. */
    float water = 0.0f;
    for (i = 0; i < 3; i++) {
      if (t[i]->pos[1] > top) top = t[i]->pos[1];
      if (t[i]->s.wet > 0.0f) {
        wet = true;
        water = t[i]->s.water;
      }
    }
    rock = !wet || top > water + 0.60f;
  }
  if (!scene3dMeshReserve(out, 3, 3)) return false;
  for (i = 0; i < 3; i++) {
    float rgb[3], n[3];
    if (rock) {
      /* Rock is cut in faces: mostly the triangle's own direction. */
      float nl = 0.0f;
      for (k = 0; k < 3; k++) {
        n[k] = face[k] * 0.65f + t[i]->n[k] * 0.35f;
        nl += n[k] * n[k];
      }
      nl = sqrtf(nl);
      for (k = 0; k < 3; k++) n[k] /= nl;
      softRockColour(t[i], rgb);
      for (k = 0; k < 3; k++) rgb[k] *= softShade(&t[i]->s) * 0.5f + 0.5f;
    } else {
      float dot = 0.0f;
      for (k = 0; k < 3; k++) {
        n[k] = paint->crater ? face[k] : t[i]->n[k];
        dot += n[k] * face[k];
      }
      if (dot < 0.6f) {
        /* At a sharp bend the surface's direction is far from the
           triangle's own; meet it half way. */
        float nl = 0.0f;
        for (k = 0; k < 3; k++) {
          n[k] += face[k];
          nl += n[k] * n[k];
        }
        nl = sqrtf(nl);
        for (k = 0; k < 3; k++) n[k] /= nl;
      }
      softSolidColour(paint, t[i], mx, my, flat, rgb);
      if (!flat) {
        float fx = t[i]->pos[0] - (float)mx, fz = t[i]->pos[2] - (float)my;
        float wet;
        fx = fx < 0.0f ? 0.0f : fx > 1.0f ? 1.0f : fx;
        fz = fz < 0.0f ? 0.0f : fz > 1.0f ? 1.0f : fz;
        wet = softGroundWet(paint, fx, fz);
        for (k = 0; k < 3; k++) n[k] *= 1.0f + wet;
      }
    }
    out->indices[out->indexCount++] = out->vertCount;
    putSoftVert(out, t[i]->pos, n, rock ? SCENE3D_MATERIAL_ROCK : material,
                rgb, 255);
    /* What a skin's images draw it with, where they draw it at all. */
    if (gSurfaces != 0) {
      Scene3dVertex *v = &out->verts[out->vertCount - 1];
      int surface = rock ? SCENE3D_SURFACE_ROCK
                         : flat ? paint->flatSurface : -1;
      if (surface >= 0) {
        if (surfaceHasImage(surface)) {
          v->uv[0] = SCENE3D_GROUND_ONE_U(surface, !rock && paint->flatTurned);
          v->uv[1] = SCENE3D_GROUND_ONE_V(0.0f);
        }
      } else if (paint->blended) {
        v->uv[0] = paint->blend[0];
        v->uv[1] = paint->blend[1];
      }
    }
  }
  return true;
}

/* The triangles that fill a rectangle from the points round its edge alone,
 * every one of which is a corner of some triangle, so that whatever shares
 * an edge with the rectangle meets it point for point. The ring runs
 * counter-clockwise seen from above from the north west corner: down the
 * west side in `down` steps, along the south side in `across`, up the east
 * and back along the north. Writes three ring numbers for each triangle and
 * returns how many triangles: two fewer than there are points. */
#define SOFT_RING_MAX 64
static int softRingTris(int across, int down, int tri[][3]) {
  int n = 2 * (across + down), count = 0, k;
  int south = down + 1;             /* the first point along the south side */
  int east = 2 * down + across - 1; /* the last point up the east side */

  /* The west side, from the first point of the south side. */
  for (k = 0; k < down; k++) {
    tri[count][0] = south;
    tri[count][1] = k;
    tri[count][2] = k + 1;
    count++;
  }
  /* The south and east sides, from the north west corner. */
  for (k = south; k < east; k++) {
    tri[count][0] = 0;
    tri[count][1] = k;
    tri[count][2] = k + 1;
    count++;
  }
  /* The north side, from the last point of the east side. */
  for (k = east + 1; k < n; k++) {
    tri[count][0] = east;
    tri[count][1] = k;
    tri[count][2] = (k + 1) % n;
    count++;
  }
  return count;
}

/* The water over the surface between some of a square's vertices, given
 * counter-clockwise seen from above. Nothing where the bed stands clear of
 * it everywhere. With `across` above 0 the vertices are the ring round a
 * rectangle that many steps wide, filled as softRingTris fills it. */
static bool softWater(Scene3dMesh *out, const SoftVert *ring[], int count,
                      const SoftVert *centre, int across) {
  static const float up[3] = { 0.0f, 1.0f, 0.0f };
  const SoftVert *all[SOFT_RING_MAX + 1];
  float level = 0.0f, deepest = -1.0f;
  uint32_t base;
  int wet = 0, total = count, i, k;

  for (i = 0; i < count; i++) all[i] = ring[i];
  if (centre != NULL) all[total++] = centre;
  for (i = 0; i < total; i++) {
    if (all[i]->s.wet <= 0.0f) continue;
    level += all[i]->s.water;
    wet++;
    if (all[i]->s.water - all[i]->s.y > deepest) {
      deepest = all[i]->s.water - all[i]->s.y;
    }
  }
  if (wet == 0 || deepest < -0.03f) return true;
  level /= (float)wet;
  if (!scene3dMeshReserve(out, (uint32_t)total, (uint32_t)count * 3)) {
    return false;
  }
  base = out->vertCount;
  for (i = 0; i < total; i++) {
    const SoftVert *v = all[i];
    Scene3dVertex *o = &out->verts[out->vertCount++];
    float y = v->s.wet > 0.0f ? v->s.water : level;
    float sea = v->s.wet > 0.0f ? v->s.sea : 0.0f;
    o->pos[0] = v->pos[0];
    o->pos[1] = y;
    o->pos[2] = v->pos[2];
    {
      float water[3];
      for (k = 0; k < 3; k++) {
        water[k] = (float)gColours->river[k] + ((float)gColours->deepSea[k] - (float)gColours->river[k]) * sea;
        o->normal[k] = up[k] * SCENE3D_MATERIAL_WATER;
      }
      rememberedGrey(water, v->tint[gRememberedKey]);
      for (k = 0; k < 3; k++) {
        o->rgba[k] = (uint8_t)(water[k] * v->tint[k] + 0.5f);
      }
    }
    o->rgba[3] = SCENE3D_WATER_ALPHA(y - v->pos[1]);
    o->uv[0] = o->uv[1] = SCENE3D_UV_NONE;
    o->tag[0] = SCENE3D_TAG_NONE;
    o->tag[1] = 0.0f;
  }
  if (across > 0) {
    int tri[SOFT_RING_MAX][3];
    int tris = softRingTris(across, count / 2 - across, tri);
    for (i = 0; i < tris; i++) {
      for (k = 0; k < 3; k++) {
        out->indices[out->indexCount++] = base + (uint32_t)tri[i][k];
      }
    }
  } else if (centre != NULL) {
    for (i = 0; i < count; i++) {
      out->indices[out->indexCount++] = base + (uint32_t)count;
      out->indices[out->indexCount++] = base + (uint32_t)i;
      out->indices[out->indexCount++] = base + (uint32_t)((i + 1) % count);
    }
  } else {
    for (i = 1; i + 1 < count; i++) {
      out->indices[out->indexCount++] = base;
      out->indices[out->indexCount++] = base + (uint32_t)i;
      out->indices[out->indexCount++] = base + (uint32_t)(i + 1);
    }
  }
  return true;
}

/* Whether nothing splits the square from any of its eight neighbours or
 * them from each other, so that its surface is a plain blend. */
static bool softIsPlain(const SoftCtx *ctx, int mx, int my) {
  SoftNode n[3][3];
  signed char *known = NULL;
  bool unknown = false, water = false;
  int i, j;

  if (ctx->keptPlain != NULL) {
    int kx = mx - ctx->keptX, ky = my - ctx->keptY;
    if (kx >= 0 && kx < SOFT_KEPT_ACROSS && ky >= 0 && ky < SOFT_KEPT_ACROSS) {
      known = &ctx->keptPlain[kx * SOFT_KEPT_ACROSS + ky];
      if (*known >= 0) return *known != 0;
      *known = 0;
    }
  }
  for (i = 0; i < 3; i++) {
    for (j = 0; j < 3; j++) {
      softNode(ctx, mx + i - 1, my + j - 1, &n[i][j]);
      unknown = unknown || n[i][j].unknown;
      water = water || n[i][j].water;
    }
  }
  /* Unseen squares beside water are read as water, which this does not
     follow: such a square is drawn in full. */
  if (unknown && water) return false;
  for (i = 0; i < 3; i++) {
    for (j = 0; j < 2; j++) {
      if (softSplit(&n[i][j], &n[i][j + 1])) return false;
      if (softSplit(&n[j][i], &n[j + 1][i])) return false;
    }
  }
  if (known != NULL) *known = 1;
  return true;
}

/* Whether a plain square and its eight neighbours are all at one level with
 * no wall among them and one kind of water or none: its surface is then
 * level and every place on it reads the same. */
static bool softIsLevel(const SoftCtx *ctx, int mx, int my, SoftNode *own) {
  SoftNode n;
  int i, j;
  softNode(ctx, mx, my, own);
  if (own->wall) return false;
  for (i = -1; i <= 1; i++) {
    for (j = -1; j <= 1; j++) {
      softNode(ctx, mx + i, my + j, &n);
      if (n.wall || n.bed != own->bed || n.deep != own->deep ||
          n.water != own->water) {
        return false;
      }
    }
  }
  return true;
}

/* softVert for a square softIsLevel passed. */
static void softVertLevel(const SoftCtx *ctx, const SoftNode *own, int mx,
                          int my, int i, int j, SoftVert *v) {
  memset(&v->s, 0, sizeof(v->s));
  v->s.y = own->bed;
  if (own->water) {
    v->s.wet = 1.0f;
    v->s.ground = own->h;
    v->s.water = own->level;
    v->s.sea = own->deep ? 1.0f : 0.0f;
  }
  v->pos[0] = (float)mx + kSoftAt[i];
  v->pos[1] = own->bed;
  v->pos[2] = (float)my + kSoftAt[j];
  v->n[0] = 0.0f;
  v->n[1] = 1.0f;
  v->n[2] = 0.0f;
  softTintOf(ctx, mx, my, i, j, v->tint);
}

/* Whether a square's ground is drawn in full, with every place along its
 * edges a vertex. */
static bool softDrawnInFull(const SoftCtx *ctx, int mx, int my) {
  Scene3dGroundKind kind;
  if (!inMap(mx, my)) return false;
  kind = groundKindAt(ctx->om, mx, my);
  switch (kind) {
    case SCENE3D_GROUND_UNSEEN:
    case SCENE3D_GROUND_BUILDING:
    case SCENE3D_GROUND_HALF_BUILDING:
      return false; /* no ground is drawn there at all */
    case SCENE3D_GROUND_ROAD:
    case SCENE3D_GROUND_CRATER:
      return true;
    default:
      return !softIsPlain(ctx, mx, my);
  }
}

/* A level square that is one colour all over, with nothing along its edges
 * but its corners: open sea, mostly. Runs of such squares that match are
 * drawn as one rectangle. */
typedef struct SoftEven {
  bool      even;
  bool      used;
  bool      flat;
  SoftPaint paint;
  SoftNode  own;
  float     tint[3];
  float     rgb[3]; /* what softTri colours every place of it */
} SoftEven;

/* Whether a plain square is level and even, and what it looks like if so. */
static bool softIsEven(const SoftCtx *ctx, const SoftPaint *paint, int mx,
                       int my, SoftEven *out) {
  static const int kAt[5][2] = { { 2, 2 }, { 0, 0 }, { 0, 4 }, { 4, 4 },
                                 { 4, 0 } };
  static const int kNext[4][2] = { { -1, 0 }, { 0, 1 }, { 1, 0 }, { 0, -1 } };
  SoftVert v;
  float rgb[3];
  int i, k;

  out->even = false;
  if (!softIsLevel(ctx, mx, my, &out->own)) return false;
  for (i = 0; i < 4; i++) {
    /* A neighbour drawn in full puts its own points along the edge. */
    if (softDrawnInFull(ctx, mx + kNext[i][0], my + kNext[i][1])) return false;
  }
  out->flat = paint->flat[0][0];
  for (i = 0; i < 5; i++) {
    softVertLevel(ctx, &out->own, mx, my, kAt[i][0], kAt[i][1], &v);
    softSolidColour(paint, &v, mx, my, out->flat, rgb);
    /* Part swamp at a corner, it is not the same all over. */
    if (i > 0 && !out->flat && paint->wet[i - 1] != paint->wetMid) return false;
    if (i == 0) {
      memcpy(out->rgb, rgb, sizeof(rgb));
      memcpy(out->tint, v.tint, sizeof(v.tint));
      continue;
    }
    for (k = 0; k < 3; k++) {
      if (fabsf(rgb[k] - out->rgb[k]) > 0.5f ||
          fabsf(v.tint[k] - out->tint[k]) > 0.002f) {
        return false;
      }
    }
  }
  out->paint = *paint;
  out->even = true;
  return true;
}

static bool softEvenMatch(const SoftEven *a, const SoftEven *b) {
  int k;
  if (!b->even || b->used || a->flat != b->flat ||
      a->own.bed != b->own.bed || a->own.water != b->own.water ||
      a->own.deep != b->own.deep || a->own.level != b->own.level ||
      a->own.h != b->own.h ||
      (a->flat ? a->paint.flatMaterial : a->paint.material) !=
          (b->flat ? b->paint.flatMaterial : b->paint.material) ||
      a->paint.blended != b->paint.blended ||
      a->paint.blend[0] != b->paint.blend[0] ||
      a->paint.blend[1] != b->paint.blend[1] ||
      a->paint.flatSurface != b->paint.flatSurface) {
    return false;
  }
  for (k = 0; k < 3; k++) {
    if (fabsf(a->rgb[k] - b->rgb[k]) > 0.5f ||
        fabsf(a->tint[k] - b->tint[k]) > 0.002f) {
      return false;
    }
  }
  return true;
}

/* The even squares of a chunk, as few rectangles as a simple search finds:
 * each filled from the points round its edge, a point at every corner of
 * every square along it, so that it meets whatever lies beside it. */
static bool addSoftEven(Scene3dMesh *out,
                        SoftEven even[SCENE3D_CHUNK_SQUARES]
                                     [SCENE3D_CHUNK_SQUARES],
                        int x0, int y0) {
  SoftVert ring[SOFT_RING_MAX];
  const SoftVert *use[SOFT_RING_MAX], *t[3];
  int tri[SOFT_RING_MAX][3];
  int x, y, i, k;
  bool ok = true;

  for (y = 0; y < SCENE3D_CHUNK_SQUARES && ok; y++) {
    for (x = 0; x < SCENE3D_CHUNK_SQUARES && ok; x++) {
      SoftEven *e = &even[x][y];
      int wide = 1, tall = 1, count = 0, tris;
      bool fits = true;
      if (!e->even || e->used) continue;
      while (x + wide < SCENE3D_CHUNK_SQUARES &&
             softEvenMatch(e, &even[x + wide][y])) {
        wide++;
      }
      while (y + tall < SCENE3D_CHUNK_SQUARES && fits) {
        for (i = x; i < x + wide; i++) {
          fits = fits && softEvenMatch(e, &even[i][y + tall]);
        }
        if (fits) tall++;
      }
      for (i = x; i < x + wide; i++) {
        for (k = y; k < y + tall; k++) even[i][k].used = true;
      }
      /* Down the west side, along the south, up the east, back along the
         north. */
      for (k = 0; k < 2 * (wide + tall); k++) {
        SoftVert *v = &ring[count];
        int px, pz;
        if (k < tall) {
          px = 0;
          pz = k;
        } else if (k < tall + wide) {
          px = k - tall;
          pz = tall;
        } else if (k < 2 * tall + wide) {
          px = wide;
          pz = tall - (k - tall - wide);
        } else {
          px = wide - (k - 2 * tall - wide);
          pz = 0;
        }
        memset(v, 0, sizeof(*v));
        v->pos[0] = (float)(x0 + x + px);
        v->pos[1] = e->own.bed;
        v->pos[2] = (float)(y0 + y + pz);
        v->n[1] = 1.0f;
        memcpy(v->tint, e->tint, sizeof(v->tint));
        v->s.y = e->own.bed;
        if (e->own.water) {
          v->s.wet = 1.0f;
          v->s.ground = e->own.h;
          v->s.water = e->own.level;
          v->s.sea = e->own.deep ? 1.0f : 0.0f;
        }
        use[count] = v;
        count++;
      }
      tris = softRingTris(wide, tall, tri);
      for (k = 0; k < tris && ok; k++) {
        t[0] = use[tri[k][0]];
        t[1] = use[tri[k][1]];
        t[2] = use[tri[k][2]];
        ok = softTri(out, &e->paint, x0 + x, y0 + y, t, e->flat);
      }
      if (ok && e->own.water) ok = softWater(out, use, count, NULL, wide);
    }
  }
  return ok;
}

/* A plain square's surface: triangles round its middle. An edge shared with
 * a square drawn in full has that square's vertices along it, so the two
 * meet point for point; any other edge has a vertex in its middle only
 * where it bends there. */
static bool addSoftPlain(Scene3dMesh *out, const SoftCtx *ctx,
                         const SoftPaint *paint, int mx, int my) {
  /* The four edges round the square counter-clockwise seen from above:
     west, south, east, north. Each starts at a corner and runs to the
     next. */
  static const int kStart[4][2] = { { 0, 0 }, { 0, 4 }, { 4, 4 }, { 4, 0 } };
  static const int kStep[4][2] = { { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } };
  static const int kNext[4][2] = { { -1, 0 }, { 0, 1 }, { 1, 0 }, { 0, -1 } };
  SoftVert ring[16], centre;
  const SoftVert *use[16], *tri[3];
  SoftNode own;
  bool level = softIsLevel(ctx, mx, my, &own);
  bool ok = true;
  int count = 0, e, k, i;

  if (level) softVertLevel(ctx, &own, mx, my, 2, 2, &centre);
  else softVert(ctx, mx, my, 2, 2, &centre);
  for (e = 0; e < 4; e++) {
    bool full = softDrawnInFull(ctx, mx + kNext[e][0], my + kNext[e][1]);
    if (level) {
      softVertLevel(ctx, &own, mx, my, kStart[e][0], kStart[e][1],
                    &ring[count]);
    } else {
      softVert(ctx, mx, my, kStart[e][0], kStart[e][1], &ring[count]);
    }
    count++;
    for (k = 1; k < SOFT_CELLS; k++) {
      int li = kStart[e][0] + kStep[e][0] * k, lj = kStart[e][1] + kStep[e][1] * k;
      if (!full) {
        SoftSample ends[2], mid;
        if (level || k != SOFT_CELLS / 2) continue;
        softEval(ctx, (float)mx + kSoftAt[kStart[e][0]],
                 (float)my + kSoftAt[kStart[e][1]], &ends[0]);
        softEval(ctx, (float)mx + kSoftAt[kStart[(e + 1) & 3][0]],
                 (float)my + kSoftAt[kStart[(e + 1) & 3][1]], &ends[1]);
        softEval(ctx, (float)mx + kSoftAt[li], (float)my + kSoftAt[lj], &mid);
        if (fabsf(mid.y - (ends[0].y + ends[1].y) * 0.5f) < 1e-4f) continue;
      }
      if (level) softVertLevel(ctx, &own, mx, my, li, lj, &ring[count]);
      else softVert(ctx, mx, my, li, lj, &ring[count]);
      count++;
    }
  }
  for (i = 0; i < count; i++) use[i] = &ring[i];
  if (count == 4 && centre.s.wet >= 1.0f &&
      fabsf(centre.pos[1] - (use[0]->pos[1] + use[2]->pos[1]) * 0.5f) < 1e-4f) {
    /* The bed of open water is one colour: two triangles. */
    tri[0] = use[0]; tri[1] = use[1]; tri[2] = use[2];
    ok = softTri(out, paint, mx, my, tri, false);
    tri[0] = use[0]; tri[1] = use[2]; tri[2] = use[3];
    ok = ok && softTri(out, paint, mx, my, tri, false);
  } else {
    for (i = 0; i < count && ok; i++) {
      tri[0] = &centre;
      tri[1] = use[i];
      tri[2] = use[(i + 1) % count];
      ok = softTri(out, paint, mx, my, tri, paint->flat[0][0]);
    }
  }
  if (ok && centre.s.wet > 0.0f) {
    /* Level water with nothing in it is two triangles. */
    ok = softWater(out, use, count, count > 4 ? &centre : NULL, 0);
  }
  return ok;
}

/* How far a place in the middle of a flat face may stand from the face, and
 * how far its colour (out of 255), its direction and its water may be from
 * the face's own there, for the face to be drawn without it. */
#define SOFT_FLAT_Y      0.0015f
#define SOFT_FLAT_RGB    2.0f
#define SOFT_FLAT_NORMAL 0.03f

/* What softTri and softWater would make of one of a square's places. */
typedef struct SoftLook {
  float a[10]; /* height, colour as ground, the way it faces, the water's
                  level, how deep, how much of it is sea */
  float flatRgb[3];
  bool  wet;
} SoftLook;

static const float kSoftLookTol[10] = {
  SOFT_FLAT_Y, SOFT_FLAT_RGB, SOFT_FLAT_RGB, SOFT_FLAT_RGB, SOFT_FLAT_NORMAL,
  SOFT_FLAT_NORMAL, SOFT_FLAT_NORMAL, SOFT_FLAT_Y, SOFT_FLAT_Y * 2.0f, 0.02f
};

/* Whether the pieces from place (i0, j0) to place (i1, j1) of a square lie
 * in one flat face: every place among them is where the four corners put
 * it, in height, colour, direction and water, and the corners are not
 * twisted out of a plane. */
static bool softRectFlat(const SoftPaint *paint,
                         SoftLook look[SOFT_CELLS + 1][SOFT_CELLS + 1], int i0,
                         int j0, int i1, int j1) {
  const SoftLook *c00 = &look[i0][j0], *c10 = &look[i1][j0];
  const SoftLook *c01 = &look[i0][j1], *c11 = &look[i1][j1];
  bool flat = paint->flat[i0][j0];
  float slopeX, slopeZ;
  int i, j, k;

  for (i = i0; i < i1; i++) {
    for (j = j0; j < j1; j++) {
      if (paint->flat[i][j] != flat) return false;
    }
  }
  for (k = 0; k < 10; k++) {
    if (fabsf(c00->a[k] + c11->a[k] - c10->a[k] - c01->a[k]) >
        kSoftLookTol[k]) {
      return false;
    }
  }
  /* Steep enough to be rock, which is coloured place by place. */
  slopeX = (c10->a[0] - c00->a[0]) / (kSoftAt[i1] - kSoftAt[i0]);
  slopeZ = (c01->a[0] - c00->a[0]) / (kSoftAt[j1] - kSoftAt[j0]);
  if (1.0f / sqrtf(1.0f + slopeX * slopeX + slopeZ * slopeZ) <
      SOFT_ROCK_SLOPE + 0.05f) {
    return false;
  }
  for (i = i0; i <= i1; i++) {
    float u = (kSoftAt[i] - kSoftAt[i0]) / (kSoftAt[i1] - kSoftAt[i0]);
    for (j = j0; j <= j1; j++) {
      float w = (kSoftAt[j] - kSoftAt[j0]) / (kSoftAt[j1] - kSoftAt[j0]);
      const SoftLook *at = &look[i][j];
      if (at->wet != c00->wet) return false;
      for (k = 0; k < 10; k++) {
        float want = (c00->a[k] * (1.0f - u) + c10->a[k] * u) * (1.0f - w) +
                     (c01->a[k] * (1.0f - u) + c11->a[k] * u) * w;
        /* A flat piece takes its colour from flatRgb, compared below. */
        if (flat && k >= 1 && k <= 3) {
          want = (c00->flatRgb[k - 1] * (1.0f - u) + c10->flatRgb[k - 1] * u) *
                     (1.0f - w) +
                 (c01->flatRgb[k - 1] * (1.0f - u) + c11->flatRgb[k - 1] * u) *
                     w;
          if (fabsf(at->flatRgb[k - 1] - want) > kSoftLookTol[k]) return false;
          continue;
        }
        if (fabsf(at->a[k] - want) > kSoftLookTol[k]) return false;
      }
    }
  }
  return true;
}

/* Finds the flat faces among a square's sixteen pieces: rect holds each as
 * the places of its north west and south east corners, and used marks the
 * pieces they cover. A face of one piece, or a single row of them, is left
 * to be drawn piece by piece, which takes no more triangles. */
static void softFlatRects(const SoftPaint *paint, int mx, int my,
                          SoftVert v[SOFT_CELLS + 1][SOFT_CELLS + 1],
                          bool used[SOFT_CELLS][SOFT_CELLS],
                          int rect[SOFT_CELLS * SOFT_CELLS][4], int *rects) {
  SoftLook look[SOFT_CELLS + 1][SOFT_CELLS + 1];
  int i, j, k, a, b;

  *rects = 0;
  memset(used, 0, sizeof(bool) * SOFT_CELLS * SOFT_CELLS);
  if (paint->crater) return;
  for (i = 0; i <= SOFT_CELLS; i++) {
    for (j = 0; j <= SOFT_CELLS; j++) {
      const SoftVert *p = &v[i][j];
      SoftLook *l = &look[i][j];
      l->a[0] = p->pos[1];
      softSolidColour(paint, p, mx, my, false, &l->a[1]);
      softSolidColour(paint, p, mx, my, true, l->flatRgb);
      for (k = 0; k < 3; k++) l->a[4 + k] = p->n[k];
      l->wet = p->s.wet > 0.0f;
      l->a[7] = l->wet ? p->s.water : 0.0f;
      l->a[8] = l->wet ? p->s.water - p->pos[1] : 0.0f;
      l->a[9] = l->wet ? p->s.sea : 0.0f;
    }
  }
  for (j = 0; j < SOFT_CELLS; j++) {
    for (i = 0; i < SOFT_CELLS; i++) {
      int wide = 1, tall = 1;
      bool clear;
      if (used[i][j]) continue;
      while (i + wide < SOFT_CELLS && !used[i + wide][j] &&
             softRectFlat(paint, look, i, j, i + wide + 1, j + 1)) {
        wide++;
      }
      for (;;) {
        if (j + tall >= SOFT_CELLS) break;
        clear = true;
        for (a = i; a < i + wide; a++) clear = clear && !used[a][j + tall];
        if (!clear || !softRectFlat(paint, look, i, j, i + wide, j + tall + 1)) {
          break;
        }
        tall++;
      }
      if (wide < 2 || tall < 2) continue;
      for (a = i; a < i + wide; a++) {
        for (b = j; b < j + tall; b++) used[a][b] = true;
      }
      rect[*rects][0] = i;
      rect[*rects][1] = j;
      rect[*rects][2] = i + wide;
      rect[*rects][3] = j + tall;
      (*rects)++;
    }
  }
}

/* One flat face of a square, from place (i0, j0) to place (i1, j1), with
 * the water over it. */
static bool softRect(Scene3dMesh *out, const SoftPaint *paint, int mx, int my,
                     SoftVert v[SOFT_CELLS + 1][SOFT_CELLS + 1], int i0, int j0,
                     int i1, int j1) {
  const SoftVert *ring[SOFT_RING_MAX], *t[3];
  int tri[SOFT_RING_MAX][3];
  int count = 0, tris, i, j, k;
  bool ok = true;

  for (j = j0; j < j1; j++) ring[count++] = &v[i0][j];
  for (i = i0; i < i1; i++) ring[count++] = &v[i][j1];
  for (j = j1; j > j0; j--) ring[count++] = &v[i1][j];
  for (i = i1; i > i0; i--) ring[count++] = &v[i][j0];
  tris = softRingTris(i1 - i0, j1 - j0, tri);
  for (k = 0; k < tris && ok; k++) {
    t[0] = ring[tri[k][0]];
    t[1] = ring[tri[k][1]];
    t[2] = ring[tri[k][2]];
    ok = softTri(out, paint, mx, my, t, paint->flat[i0][j0]);
  }
  return ok && softWater(out, ring, count, NULL, i1 - i0);
}

/* A square's surface in full: sixteen pieces, each two triangles cut along
 * whichever of its diagonals is nearer level, but for the flat faces among
 * them. */
static bool addSoftFull(Scene3dMesh *out, const SoftCtx *ctx,
                        const SoftPaint *paint, int mx, int my) {
  SoftVert v[SOFT_CELLS + 1][SOFT_CELLS + 1];
  bool used[SOFT_CELLS][SOFT_CELLS];
  int rect[SOFT_CELLS * SOFT_CELLS][4], rects = 0;
  bool ok = true, level = true, stripsX = true, stripsZ = true;
  int i, j;

  for (i = 0; i <= SOFT_CELLS; i++) {
    for (j = 0; j <= SOFT_CELLS; j++) {
      softVert(ctx, mx, my, i, j, &v[i][j]);
      if (paint->crater && i > 0 && i < SOFT_CELLS && j > 0 && j < SOFT_CELLS) {
        /* The corners of the inner ring are the lip, level with the ground;
           between them the sides fall to the middle, the deepest. Nothing
           stands above the ground: from a low camera a raised lip made the
           whole thing a mound. */
        uint32_t h = hashSquare(mx, my, 103u + (uint32_t)(i * 7 + j));
        bool across = i == SOFT_CELLS / 2, down = j == SOFT_CELLS / 2;
        float own = 0.03f * hashUnit(h);
        v[i][j].pos[1] += across && down    ? -0.20f - own
                          : across || down ? -0.11f - own
                                           : -0.01f - own;
      }
    }
  }
  if (paint->decked) {
    /* The bank beside a bridge comes up to the level of the land, which is
       the deck's own, and would lie in one plane with the deck. The places
       along the square's edges stay, to meet the squares beside it. */
    for (i = 1; i < SOFT_CELLS; i++) {
      for (j = 1; j < SOFT_CELLS; j++) {
        if (v[i][j].pos[1] > paint->deckUnder) {
          v[i][j].pos[1] = paint->deckUnder;
        }
      }
    }
  }
  /* A level square painted in strips from side to side, a straight road on
     flat ground, needs one piece for each strip. */
  for (i = 0; i <= SOFT_CELLS; i++) {
    for (j = 0; j <= SOFT_CELLS; j++) {
      level = level && fabsf(v[i][j].pos[1] - v[0][0].pos[1]) < 1e-4f &&
              v[i][j].s.wet <= 0.0f;
    }
  }
  for (i = 0; i < SOFT_CELLS; i++) {
    for (j = 1; j < SOFT_CELLS; j++) {
      stripsX = stripsX && paint->flat[i][j] == paint->flat[i][0];
      stripsZ = stripsZ && paint->flat[j][i] == paint->flat[0][i];
    }
  }
  if (level && !paint->crater && (stripsX || stripsZ)) {
    int from = 0;
    for (i = 1; i <= SOFT_CELLS && ok; i++) {
      const SoftVert *q[4], *tri[3];
      bool flat = stripsX ? paint->flat[from][0] : paint->flat[0][from];
      if (i < SOFT_CELLS &&
          (stripsX ? paint->flat[i][0] : paint->flat[0][i]) == flat) {
        continue;
      }
      q[0] = stripsX ? &v[from][0] : &v[0][from];
      q[1] = stripsX ? &v[from][SOFT_CELLS] : &v[0][i];
      q[2] = stripsX ? &v[i][SOFT_CELLS] : &v[SOFT_CELLS][i];
      q[3] = stripsX ? &v[i][0] : &v[SOFT_CELLS][from];
      tri[0] = q[0]; tri[1] = q[1]; tri[2] = q[2];
      ok = softTri(out, paint, mx, my, tri, flat);
      tri[0] = q[0]; tri[1] = q[2]; tri[2] = q[3];
      ok = ok && softTri(out, paint, mx, my, tri, flat);
      from = i;
    }
    return ok;
  }
  /* Most of a shore or cliff square is as flat as open ground: the band
     takes one side or one corner of it. Pieces that lie in one flat face,
     coloured evenly across it, are drawn as that face from the points round
     its edge, which looks the same for about half the triangles. */
  softFlatRects(paint, mx, my, v, used, rect, &rects);
  for (i = 0; i < rects && ok; i++) {
    ok = softRect(out, paint, mx, my, v, rect[i][0], rect[i][1], rect[i][2],
                  rect[i][3]);
  }
  for (i = 0; i < SOFT_CELLS && ok; i++) {
    for (j = 0; j < SOFT_CELLS && ok; j++) {
      /* North west, south west, south east, north east. */
      const SoftVert *q[4], *tri[3];
      bool flat = paint->flat[i][j];
      bool nearer;
      if (used[i][j]) continue;
      q[0] = &v[i][j];
      q[1] = &v[i][j + 1];
      q[2] = &v[i + 1][j + 1];
      q[3] = &v[i + 1][j];
      nearer = fabsf(q[0]->pos[1] - q[2]->pos[1]) <=
               fabsf(q[1]->pos[1] - q[3]->pos[1]);
      if (paint->decked && (i == 0 || i == SOFT_CELLS - 1) &&
          (j == 0 || j == SOFT_CELLS - 1)) {
        /* A corner piece under a deck is cut through its one place inside
           the square, which is held down: cut the other way, the half along
           the square's two edges could lie level at the deck's height. */
        nearer = (i == 0) == (j == 0);
      }
      if (nearer) {
        tri[0] = q[0]; tri[1] = q[1]; tri[2] = q[2];
        ok = softTri(out, paint, mx, my, tri, flat);
        tri[0] = q[0]; tri[1] = q[2]; tri[2] = q[3];
        ok = ok && softTri(out, paint, mx, my, tri, flat);
      } else {
        tri[0] = q[0]; tri[1] = q[1]; tri[2] = q[3];
        ok = softTri(out, paint, mx, my, tri, flat);
        tri[0] = q[1]; tri[1] = q[2]; tri[2] = q[3];
        ok = ok && softTri(out, paint, mx, my, tri, flat);
      }
      ok = ok && softWater(out, q, 4, NULL, 0);
    }
  }
  return ok;
}

/* The height of the drawn ground at a place in a square. */
static float softHeightIn(const SoftCtx *ctx, int mx, int my, float fx,
                          float fz) {
  SoftSample s;
  softEval(ctx, (float)mx + fx, (float)my + fz, &s);
  return s.y;
}

/* ---- buildings ---- */

#define WALL_BASE_COURSE 0.14f /* the darker band at a wall's foot */
#define ROOF_RIM         0.12f /* how wide a roof's parapet is */
#define ROOF_PARAPET     0.07f /* how far a parapet stands over its roof */
#define ROOF_VENT        0.11f /* how tall the tallest thing on a roof is */
#define WALL_CAP         0.10f /* the stone course at a building's top */
#define WALL_CAP_THIN    0.05f /* and at the top of a wall one square thick */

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
                        float y0, float y1, const uint8_t rgba[4],
                        float material) {
  float p[4][3];
  if (y1 - y0 < 1e-5f) return true;
  cornerPoint(p[0], mx, my, e->a, y1);
  cornerPoint(p[1], mx, my, e->a, y0);
  cornerPoint(p[2], mx, my, e->b, y0);
  cornerPoint(p[3], mx, my, e->b, y1);
  return addQuadCol(out, (const float (*)[3])p, rgba, material, false);
}

static bool isBuildingAt(const OverviewMap *om, int mx, int my) {
  return inMap(mx, my) && scene3dGroundKindOfTile(om->tile[mx][my]) ==
                              SCENE3D_GROUND_BUILDING;
}

/* Whether a building square is a wall and not part of a building: it lies in
 * no block of two squares by two that is all building, so it stands alone or
 * in a line one square thick. */
static bool buildingIsWall(const OverviewMap *om, int mx, int my) {
  int bx, by;

  for (by = my - 1; by <= my; by++) {
    for (bx = mx - 1; bx <= mx; bx++) {
      if (isBuildingAt(om, bx, by) && isBuildingAt(om, bx + 1, by) &&
          isBuildingAt(om, bx, by + 1) && isBuildingAt(om, bx + 1, by + 1)) {
        return false;
      }
    }
  }
  return true;
}

/* Something small on a building's roof, on one square in five that has roof
 * all round it: a vent, a skylight or a darker panel, each a low block well
 * inside the square. */
static bool addRoofFurniture(Scene3dMesh *out, int mx, int my, float roofY,
                             const uint8_t tint[4]) {
  /* Each goes with the roof. */
  static const Rgb kVentBuiltIn = { 150, 148, 142 };
  static const Rgb kSkylightBuiltIn = { 104, 116, 124 };
  static const Rgb kPanelBuiltIn = { 160, 128, 96 };
  Rgb ventRgb, skylightRgb, panelRgb;
  uint32_t h = hashSquare(mx, my, 53u);
  float cx = 0.36f + 0.28f * hashUnit(h >> 4);
  float cz = 0.36f + 0.28f * hashUnit(h >> 11);
  unsigned faces = SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN;
  uint8_t col[4];

  if (h % 5u != 0u) return true;
  follow(ventRgb, kVentBuiltIn, kBuiltIn.roof, gColours->roof);
  follow(skylightRgb, kSkylightBuiltIn, kBuiltIn.roof, gColours->roof);
  follow(panelRgb, kPanelBuiltIn, kBuiltIn.roof, gColours->roof);
  switch ((h >> 20) % 3u) {
    case 0:
      shaded(col, ventRgb, 1.0f, tint);
      return addBoxIn(out, mx, my, cx - 0.10f, cz - 0.10f, cx + 0.10f,
                      cz + 0.10f, roofY, roofY + ROOF_VENT, col, faces,
                      SCENE3D_MATERIAL_PLAIN);
    case 1:
      shaded(col, skylightRgb, 1.0f, tint);
      return addBoxIn(out, mx, my, cx - 0.20f, cz - 0.13f, cx + 0.20f,
                      cz + 0.13f, roofY, roofY + 0.05f, col, faces,
                      SCENE3D_MATERIAL_PLAIN);
    default:
      shaded(col, panelRgb, 1.0f, tint);
      return addBoxIn(out, mx, my, 0.14f, 0.14f, 0.86f, 0.86f, roofY,
                      roofY + 0.02f, col, faces, SCENE3D_MATERIAL_MASONRY);
  }
}

/* A building square. From a tile sheet it is a brick box under the sheet's
 * roof. Painted, a square that is part of a building has a roof inside a low
 * parapet along every open side, capped in stone, and a square that is a wall
 * one square thick has a level stone top and a thinner cap; om tells the two
 * apart and is not read for a tile sheet's. */
static bool addBuilding(Scene3dMesh *out, int mx, int my,
                        const GroundSquare *mine, const GroundSquare next[8],
                        const OverviewMap *om, const uint8_t *heights,
                        const Scene3dUvRect *uv, const uint8_t tint[4]) {
  static const float kCut[4] = { 0.0f, ROOF_RIM, 1.0f - ROOF_RIM, 1.0f };
  static const float kTone[4] = { 1.0f, 0.95f, 1.04f, 0.98f };
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float roofY = baseY + SCENE3D_WALL_HEIGHT;
  float lowY = mine->corner[0]; /* readSquare levelled the four */
  bool wall = uv == NULL && buildingIsWall(om, mx, my);
  float topY = roofY + (uv != NULL || wall ? 0.0f : ROOF_PARAPET);
  float capY = topY - (uv != NULL ? 0.0f : wall ? WALL_CAP_THIN : WALL_CAP);
  float roof[4];
  uint8_t brickCol[4], baseCol[4], roofCol[4], capCol[4];
  bool open[8], raised[3][3], any = false;
  bool ok = true;
  int i, j;

  shaded(brickCol, gColours->wall, 1.0f, tint);
  shaded(baseCol, gColours->wallFoot, 1.0f, tint);
  shaded(capCol, gColours->wallTop, wall ? 0.93f : 1.0f, tint);
  for (i = 0; i < 8; i++) open[i] = !wallHidden(mine, &next[i], heights);
  for (i = 0; i < 4 && ok; i++) {
    uint32_t first = out->vertCount;
    if (!open[i]) continue;
    /* A skin's wall image hangs from the wall's top, so its courses line up
       along a street whatever the ground does under it. */
    ok = addWallFace(out, mx, my, &kEdges[i], lowY, baseY + WALL_BASE_COURSE,
                     baseCol, SCENE3D_MATERIAL_MASONRY) &&
         addWallFace(out, mx, my, &kEdges[i], baseY + WALL_BASE_COURSE, capY,
                     brickCol, SCENE3D_MATERIAL_MASONRY);
    markOne(out, first, SCENE3D_SURFACE_WALL, false, topY);
    first = out->vertCount;
    ok = ok && addWallFace(out, mx, my, &kEdges[i], capY, topY, capCol,
                           SCENE3D_MATERIAL_PLAIN);
    markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
  }
  if (!ok) return false;

  roof[NW] = roof[SW] = roof[SE] = roof[NE] = roofY;
  if (uv != NULL) {
    return addSurface(out, mx, my, roof, uv, tint, SCENE3D_MATERIAL_PLAIN);
  }
  if (wall) {
    uint32_t first = out->vertCount;
    ok = addCell(out, mx, my, roof, 0.0f, 0.0f, 1.0f, 1.0f, capCol,
                 SCENE3D_MATERIAL_MASONRY);
    markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
    return ok;
  }
  /* The parapet: the strip along each open side, and a corner piece where
     either side at the corner is open or the square across the corner is no
     building, so the parapet turns an inside corner whole. kEdges order is
     N, S, E, W; the diagonals after them are NW, NE, SE, SW. */
  for (i = 0; i < 3; i++) {
    for (j = 0; j < 3; j++) {
      bool we = i == 0 ? open[3] : open[2];
      bool ns = j == 0 ? open[0] : open[1];
      int diag = i == 0 ? (j == 0 ? 4 : 7) : (j == 0 ? 5 : 6);
      if (i == 1 && j == 1) {
        raised[i][j] = false;
      } else if (i == 1) {
        raised[i][j] = ns;
      } else if (j == 1) {
        raised[i][j] = we;
      } else {
        raised[i][j] = we || ns || open[diag];
      }
      any = any || raised[i][j];
    }
  }
  /* A few tones of roof, each over a block of squares two by two. */
  shaded(roofCol, gColours->roof,
         kTone[hashSquare(mx >> 1, my >> 1, 59u) >> 7 & 3u], tint);
  if (!any) {
    uint32_t first = out->vertCount;
    ok = addCell(out, mx, my, roof, 0.0f, 0.0f, 1.0f, 1.0f, roofCol,
                 SCENE3D_MATERIAL_MASONRY);
    markOne(out, first, SCENE3D_SURFACE_ROOF, false, roofY);
    return ok && addRoofFurniture(out, mx, my, roofY, tint);
  }
  for (i = 0; i < 3 && ok; i++) {
    for (j = 0; j < 3 && ok; j++) {
      unsigned faces = SCENE3D_FACE_UP;
      uint32_t first = out->vertCount;
      if (!raised[i][j]) {
        ok = addCell(out, mx, my, roof, kCut[i], kCut[j], kCut[i + 1],
                     kCut[j + 1], roofCol, SCENE3D_MATERIAL_MASONRY);
        markOne(out, first, SCENE3D_SURFACE_ROOF, false, roofY);
        continue;
      }
      /* Its inner faces, down to the roof, and its end where the parapet
         stops against a wall one square thick, whose top is lower. An open
         side's own face is the wall's, drawn above. */
      if (i > 0 ? !raised[i - 1][j]
                : !open[3] && buildingIsWall(om, mx - 1, my)) {
        faces |= SCENE3D_FACE_WEST;
      }
      if (i < 2 ? !raised[i + 1][j]
                : !open[2] && buildingIsWall(om, mx + 1, my)) {
        faces |= SCENE3D_FACE_EAST;
      }
      if (j > 0 ? !raised[i][j - 1]
                : !open[0] && buildingIsWall(om, mx, my - 1)) {
        faces |= SCENE3D_FACE_NORTH;
      }
      if (j < 2 ? !raised[i][j + 1]
                : !open[1] && buildingIsWall(om, mx, my + 1)) {
        faces |= SCENE3D_FACE_SOUTH;
      }
      ok = addBoxIn(out, mx, my, kCut[i], kCut[j], kCut[i + 1], kCut[j + 1],
                    roofY, topY, capCol, faces, SCENE3D_MATERIAL_PLAIN);
      markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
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

  shaded(baseCol, gColours->wallFoot, 1.0f, tint);
  for (q = 0; q < 4 && ok; q++) {
    uint32_t hq = hashSquare(mx, my, 37u + (uint32_t)q);
    float fx0 = (q & 1) ? 0.5f : 0.0f, fz0 = (q & 2) ? 0.5f : 0.0f;
    float top = q == fallen ? 0.07f + 0.06f * hashUnit(hq)
                            : SCENE3D_HALF_WALL_HEIGHT - 0.20f +
                                  0.40f * hashUnit(hq);
    float shade = 0.90f + 0.16f * hashUnit(hq >> 8);
    float course = top < WALL_BASE_COURSE ? top : WALL_BASE_COURSE;

    uint32_t first = out->vertCount;

    shaded(topCol, gColours->halfWallTop, shade, tint);
    shaded(sideCol, gColours->halfWall, shade, tint);
    /* A skin's image hangs from where a whole stump's top would be, so the
       broken stumps of one wall share their courses. */
    ok = addBoxIn(out, mx, my, fx0, fz0, fx0 + 0.5f, fz0 + 0.5f, lowY,
                  baseY + course, baseCol, SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_MASONRY) &&
         addBoxIn(out, mx, my, fx0, fz0, fx0 + 0.5f, fz0 + 0.5f,
                  baseY + course, baseY + top, sideCol, SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_MASONRY);
    markOne(out, first, SCENE3D_SURFACE_HALF_WALL, false,
            baseY + SCENE3D_HALF_WALL_HEIGHT);
    first = out->vertCount;
    ok = ok && addBoxIn(out, mx, my, fx0, fz0, fx0 + 0.5f, fz0 + 0.5f,
                        baseY + top, baseY + top, topCol, SCENE3D_FACE_UP,
                        SCENE3D_MATERIAL_GROUND);
    markOne(out, first, SCENE3D_SURFACE_HALF_WALL_TOP, false, 0.0f);
  }
  return ok;
}

/* Broken masonry lying on a rubble square: a handful of small blocks, each
 * turned and sized by the square. */
static bool addRubbleBlocks(Scene3dMesh *out, GroundScratch *scratch, int mx,
                            int my, const float corner[4],
                            const SoftCtx *soft, const uint8_t tint[4]) {
  /* Broken wall, so they go with the wall. */
  static const Rgb kBlockBuiltIn[3] = { { 150, 104, 80 }, { 156, 150, 142 },
                                        { 118, 100, 88 } };
  Rgb blockRgb[3];
  bool ok = true;
  int b;

  for (b = 0; b < 3; b++) {
    follow(blockRgb[b], kBlockBuiltIn[b], kBuiltIn.wall, gColours->wall);
  }

  for (b = 0; b < 7 && ok; b++) {
    uint32_t hb = hashSquare(mx, my, 211u + (uint32_t)b);
    float fx = 0.14f + 0.72f * hashUnit(hb);
    float fz = 0.14f + 0.72f * hashUnit(hb >> 7);
    float half = 0.05f + 0.07f * hashUnit(hb >> 13);
    float tall = 0.05f + 0.11f * hashUnit(hb >> 3);
    float lo[3], hi[3];
    uint8_t col[4];

    shaded(col, blockRgb[b % 3], 0.9f + 0.2f * hashUnit(hb >> 17), kWhite);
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
                             soft != NULL ? softHeightIn(soft, mx, my, fx, fz)
                                          : withinSquare(corner, fx, fz),
                             (float)my + fz, hashUnit(hb >> 9) * PI_F, 1.0f,
                             tint);
  }
  return ok;
}

/* ---- things standing on a square ---- */

int scene3dGroundTreesAt(int mx, int my,
                         Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]) {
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
    out[t].variant = (ht >> 3) % SCENE3D_TREE_VARIANTS;
    out[t].fx = slot[0] + (hashUnit(ht) - 0.5f) * 0.18f;
    out[t].fz = slot[1] + (hashUnit(ht >> 8) - 0.5f) * 0.18f;
    out[t].scale = 0.78f + 0.30f * hashUnit(ht >> 16);
    out[t].heading = hashUnit(ht >> 5) * 2.0f * PI_F;
  }
  return count;
}

static bool isForestAt(const OverviewMap *om, int mx, int my) {
  return inMap(mx, my) &&
         scene3dGroundKindOfTile(om->tile[mx][my]) == SCENE3D_GROUND_FOREST;
}

bool scene3dGroundForestIsDeep(const OverviewMap *om, int mx, int my) {
  int dx, dy;

  for (dy = -1; dy <= 1; dy++) {
    for (dx = -1; dx <= 1; dx++) {
      if (!isForestAt(om, mx + dx, my + dy)) return false;
    }
  }
  return true;
}

/* Whether a square is forest with forest two squares out all round. Such a
 * square has no trees of its own: see addCanopy. */
static bool isRoofed(const OverviewMap *om, int mx, int my) {
  int dx, dy;

  for (dy = -2; dy <= 2; dy++) {
    for (dx = -2; dx <= 2; dx++) {
      if (!isForestAt(om, mx + dx, my + dy)) return false;
    }
  }
  return true;
}

bool scene3dGroundForestIsRoofed(const OverviewMap *om, int mx, int my) {
  return isRoofed(om, mx, my);
}

bool scene3dGroundForestWasRoofed(const OverviewMap *om, int mx, int my) {
  int dx, dy;

  for (dy = -2; dy <= 2; dy++) {
    for (dx = -2; dx <= 2; dx++) {
      if ((dx != 0 || dy != 0) && !isForestAt(om, mx + dx, my + dy)) {
        return false;
      }
    }
  }
  return true;
}

int scene3dGroundRoofTreesAt(int mx, int my,
                             Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]) {
  int count = scene3dGroundTreesAt(mx, my, out);
  int t;

  if (count < 3) {
    /* The slot the square's own trees leave free. */
    static const float kSlot[4][2] = {
      { 0.27f, 0.27f }, { 0.74f, 0.30f }, { 0.70f, 0.74f }, { 0.28f, 0.72f }
    };
    uint32_t h = hashSquare(mx, my, 11u);
    uint32_t ht = hashSquare(mx, my, 41u);
    const float *slot = kSlot[(((h >> 4) & 3u) + 2u) & 3u];
    out[2].variant = (ht >> 3) % SCENE3D_TREE_VARIANTS;
    out[2].fx = slot[0] + (hashUnit(ht) - 0.5f) * 0.18f;
    out[2].fz = slot[1] + (hashUnit(ht >> 8) - 0.5f) * 0.18f;
    out[2].scale = 0.78f + 0.30f * hashUnit(ht >> 16);
    out[2].heading = hashUnit(ht >> 5) * 2.0f * PI_F;
    count = 3;
  }
  /* Crowns in the middle of a forest stand a little taller and wider than
     at its edge, by different amounts, which is what breaks its top up. */
  for (t = 0; t < count; t++) {
    uint32_t ht = hashSquare(mx, my, 43u + (uint32_t)t);
    out[t].scale *= 1.05f + 0.30f * hashUnit(ht >> 4);
  }
  return count;
}

/* What a SCENE3D_MATERIAL_CANOPY vertex carries, `drop` being how far it
 * stands over the forest's floor: how far the wind moves it. */
static float canopyCarry(float drop) {
  float t = drop / (0.97f * 0.72f);
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  return t * sqrtf(t);
}

#define ROOF_SHADE_HEIGHT 0.30f /* how far over the ground the shade under a
                                   forest's crowns lies: below where a crown
                                   is widest, above a trunk's bare part */
#define ROOF_SCRUB_HEIGHT 0.10f /* how far up a crown the wind starts to
                                   move it */

/* A variant's four forms, built once for each build: through the model
 * builder the chunk's record names, which gives all four or none, with the
 * image the whole tree is drawn with; the crowns are drawn in the same draw,
 * so with that image or with no texture coordinates. Where the builder does
 * not give all four, or there is none, they are the built-in forms. */
static bool makeTrees(GroundScratch *scratch, unsigned variant) {
  static const int kForm[4] = { SCENE3D_MODEL_TREE, SCENE3D_GLTF_TREE_FAR,
                                SCENE3D_GLTF_TREE_FAR_TRUNK,
                                SCENE3D_GLTF_TREE_TOP };
  Scene3dGroundModelFn fn = gBuildItems != NULL ? gBuildItems->modelFn
                                                : gModelFn;
  void *ctx = gBuildItems != NULL ? gBuildItems->modelCtx : gModelCtx;
  Scene3dMesh *form[4];
  unsigned image[4] = { 0, 0, 0, 0 };
  bool ok = fn != NULL;
  uint32_t i;
  int k;

  if (scratch->haveTree[variant]) return true;
  form[0] = &scratch->tree[variant];
  form[1] = &scratch->treeFar[variant];
  form[2] = &scratch->treeEdge[variant];
  form[3] = &scratch->treeTop[variant];
  for (k = 0; ok && k < 4; k++) {
    scene3dMeshClear(form[k]);
    ok = fn(ctx, form[k], kForm[k], (int)variant, NULL,
            scratch->images != NULL ? &image[k] : NULL);
  }
  scratch->treeImage[variant] = ok ? image[0] : 0;
  if (ok) {
    /* With no image, the chunk's mesh may be drawn with the tile sheet. */
    for (k = 0; k < 4; k++) {
      if (image[0] != 0 && image[k] == image[0]) continue;
      for (i = 0; i < form[k]->vertCount; i++) {
        form[k]->verts[i].uv[0] = form[k]->verts[i].uv[1] = SCENE3D_UV_NONE;
      }
    }
  } else {
    for (k = 0; k < 4; k++) scene3dMeshClear(form[k]);
    if (!scene3dModelTree(form[0], variant) ||
        !scene3dModelTreeFar(form[1], variant) ||
        !scene3dModelTreeFarTrunk(form[2], variant) ||
        !scene3dModelTreeTop(form[3], variant)) {
      return false;
    }
  }
  scratch->haveTree[variant] = true;
  return true;
}

/* Where a variant's trees are placed: the mesh of its image, or out. Where
 * there is no room for the image, every form of the variant loses its
 * texture coordinates and goes in out from then on. */
static Scene3dMesh *treeDest(Scene3dMesh *out, GroundScratch *scratch,
                             unsigned variant) {
  Scene3dMesh *form[4], *dest;
  uint32_t i;
  int k;
  if (scratch->treeImage[variant] == 0 || scratch->images == NULL) return out;
  dest = imageMesh(scratch->images, scratch->treeImage[variant]);
  if (dest != NULL) return dest;
  form[0] = &scratch->tree[variant];
  form[1] = &scratch->treeFar[variant];
  form[2] = &scratch->treeEdge[variant];
  form[3] = &scratch->treeTop[variant];
  for (k = 0; k < 4; k++) {
    for (i = 0; i < form[k]->vertCount; i++) {
      form[k]->verts[i].uv[0] = form[k]->verts[i].uv[1] = SCENE3D_UV_NONE;
    }
  }
  scratch->treeImage[variant] = 0;
  return out;
}

/* The trees of a forest square with forest two squares out all round. A low
 * camera sees the two rows of whole trees in front of it and, behind and
 * over them, only crowns; so the square is built as its trees' crowns, each
 * where its tree would stand and as tall, over one dark face that is the
 * shade under them and hides the ground. Against the sky and against a
 * clearing its outline is the crowns'. The shade lies ROOF_SHADE_HEIGHT up
 * at a corner whose four squares are all such squares and comes down to the
 * ground, and to the ground's colour, at any other, so along the rim it is a
 * slope seen between the trunks of the whole trees and nothing stands up
 * like a wall. A square on the rim has whole crowns, since their undersides
 * show there; further in only the top halves are built. None of it is in the
 * shadow map but the rim's crowns, which is all that casts on anything but
 * the forest itself. */
static bool addCanopy(Scene3dMesh *out, GroundScratch *scratch,
                      const OverviewMap *om, int mx, int my,
                      const float corner[4], const SoftCtx *soft,
                      const uint8_t tint[4]) {
  /* The ground under the rim's crowns goes with the forest floor. */
  static const Rgb kFloorBuiltIn = { 52, 104, 50 };
  Rgb floorRgb;
  static const int kAt[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  uint32_t first = out->vertCount;
  bool rim = false;
  int count, i, t;

  follow(floorRgb, kFloorBuiltIn, kBuiltIn.forestFloor, gColours->forestFloor);

  /* Four faces round a point in the middle, which follows the ground at
     the square's middle. */
  if (!scene3dMeshReserve(out, 5, 12)) return false;
  {
    float sum = 0.0f, mid[3] = { 0.0f, 0.0f, 0.0f }, part;
    Scene3dVertex *v;
    for (i = 0; i < 4; i++) {
      int cx = mx + kAt[i][0], cy = my + kAt[i][1];
      bool high = isRoofed(om, cx - 1, cy - 1) && isRoofed(om, cx, cy - 1) &&
                  isRoofed(om, cx - 1, cy) && isRoofed(om, cx, cy);
      float up = high ? ROOF_SHADE_HEIGHT : 0.02f;
      v = &out->verts[out->vertCount++];
      v->pos[0] = (float)cx;
      v->pos[1] = corner[i] + up;
      v->pos[2] = (float)cy;
      v->normal[0] = 0.0f;
      v->normal[1] = 1.0f;
      v->normal[2] = 0.0f;
      v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
      v->tag[0] = SCENE3D_MATERIAL_CANOPY;
      v->tag[1] = canopyCarry(up - 0.02f) + SCENE3D_CARRY_NO_SHADOW;
      shaded(v->rgba, high ? gColours->forestShade : floorRgb, 1.0f, tint);
      if (high) sum += 1.0f;
      else rim = true;
    }
    part = sum / 4.0f;
    for (i = 0; i < 3; i++) {
      mid[i] = (float)gColours->forestShade[i] * part + (float)floorRgb[i] * (1.0f - part);
    }
    v = &out->verts[out->vertCount++];
    v->pos[0] = (float)mx + 0.5f;
    v->pos[1] = (soft != NULL ? softHeightIn(soft, mx, my, 0.5f, 0.5f)
                              : withinSquare(corner, 0.5f, 0.5f)) +
                0.02f + (ROOF_SHADE_HEIGHT - 0.02f) * part;
    v->pos[2] = (float)my + 0.5f;
    v->normal[0] = 0.0f;
    v->normal[1] = 1.0f;
    v->normal[2] = 0.0f;
    v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
    v->tag[0] = SCENE3D_MATERIAL_CANOPY;
    v->tag[1] = canopyCarry((ROOF_SHADE_HEIGHT - 0.02f) * part) +
                SCENE3D_CARRY_NO_SHADOW;
    {
      Rgb mixed;
      for (i = 0; i < 3; i++) mixed[i] = (uint8_t)(mid[i] + 0.5f);
      shaded(v->rgba, mixed, 1.0f, tint);
    }
    for (i = 0; i < 4; i++) {
      out->indices[out->indexCount++] = first + 4;
      out->indices[out->indexCount++] = first + (uint32_t)i;
      out->indices[out->indexCount++] = first + (uint32_t)((i + 1) & 3);
    }
  }

  /* Its trees' crowns: the same trees a square at the forest's edge has, so
     the two look alike from above, and all three of them, since from here
     in nothing else covers the ground. */
  count = scene3dGroundRoofTreesAt(mx, my, tree);
  for (t = 0; t < count; t++) {
    unsigned variant = tree[t].variant;
    float fx = tree[t].fx, fz = tree[t].fz;
    float y = soft != NULL ? softHeightIn(soft, mx, my, fx, fz)
                           : withinSquare(corner, fx, fz);
    float scale = tree[t].scale;
    Scene3dMesh *dest;
    uint32_t from, v;

    if (!makeTrees(scratch, variant)) return false;
    dest = treeDest(out, scratch, variant);
    from = dest->vertCount;
    if (!scene3dMeshAppendAt(dest,
                             rim ? &scratch->treeFar[variant]
                                 : &scratch->treeTop[variant],
                             (float)mx + fx, y, (float)my + fz,
                             tree[t].heading, scale, tint)) {
      return false;
    }
    for (v = from; v < dest->vertCount; v++) {
      dest->verts[v].tag[0] = SCENE3D_MATERIAL_CANOPY;
      dest->verts[v].tag[1] =
          canopyCarry(dest->verts[v].pos[1] - y - ROOF_SCRUB_HEIGHT) +
          (rim ? 0.0f : SCENE3D_CARRY_NO_SHADOW);
    }
  }
  return true;
}

static bool addTrees(Scene3dMesh *out, GroundScratch *scratch,
                     const OverviewMap *om, int mx, int my,
                     const float corner[4], const SoftCtx *soft,
                     const uint8_t tint[4]) {
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  bool edge = false;
  int count, t, ex, ey;

  if (isRoofed(om, mx, my)) {
    return addCanopy(out, scratch, om, mx, my, corner, soft, tint);
  }
  /* A forest's outermost row: its trees keep a trunk at any distance, so
     the edge of a forest stands on the ground from a low camera. */
  for (ey = -1; ey <= 1; ey++) {
    for (ex = -1; ex <= 1; ex++) {
      if (!isForestAt(om, mx + ex, my + ey)) edge = true;
    }
  }
  count = scene3dGroundTreesAt(mx, my, tree);
  for (t = 0; t < count; t++) {
    unsigned variant = tree[t].variant;
    float fx = tree[t].fx, fz = tree[t].fz;
    Scene3dMesh *dest;
    uint32_t first, whole, v;

    float y = soft != NULL ? softHeightIn(soft, mx, my, fx, fz)
                           : withinSquare(corner, fx, fz);

    if (!makeTrees(scratch, variant)) return false;
    /* Both forms go in one mesh, the chunk's or that of the tree's image,
       which the drawer draws with each other's detail. */
    dest = treeDest(out, scratch, variant);
    first = dest->vertCount;
    /* Whole, and as it is drawn far off and casts its shadow: the drawer
       tells the two apart by their material. */
    if (!scene3dMeshAppendAt(dest, &scratch->tree[variant],
                             (float)mx + fx, y, (float)my + fz,
                             tree[t].heading, tree[t].scale, tint)) {
      return false;
    }
    whole = dest->vertCount;
    if (!scene3dMeshAppendAt(dest,
                             edge ? &scratch->treeEdge[variant]
                                  : &scratch->treeFar[variant],
                             (float)mx + fx, y, (float)my + fz,
                             tree[t].heading, tree[t].scale, tint)) {
      return false;
    }
    /* Each vertex of the whole tree says where the trunk is, so the drawer
       can shrink it into its far crown (SCENE3D_LEAF_ANCHOR). */
    for (v = first; v < whole; v++) {
      Scene3dVertex *vert = &dest->verts[v];
      float dx = vert->pos[0] - ((float)mx + fx);
      float dz = vert->pos[2] - ((float)my + fz);
      vert->tag[0] += SCENE3D_LEAF_ANCHOR(dx, dz);
    }
    /* A square's third tree is spare: a frame at low quality leaves it
       out. */
    if (t >= 2) {
      for (v = first; v < dest->vertCount; v++) {
        dest->verts[v].tag[1] += SCENE3D_CARRY_SPARE;
      }
    }
  }
  return true;
}

/* Whether the small things on the ground are built for a chunk with no
 * record, or with a record that has not been told: on unless a caller that
 * counts triangles turns them off. */
static bool gDetail = true;

void scene3dGroundSetDetail(bool on) { gDetail = on; }

/* A record's own choice is 0 until it is told, then 1 for off and 2 for
 * on. */
void scene3dGroundSeenSetDetail(Scene3dGroundSeen *seen, bool on) {
  if (seen != NULL) seen->detail = (uint8_t)(on ? 2 : 1);
}

/* A thin upright spike of three faces, its foot at (x, y, z), leaning by
 * (lx, lz) at its tip. Each vertex says where it stands from a point just
 * under the foot, east and south beside its material (SCENE3D_LEAF_ANCHOR)
 * and up in what it carries, so the drawer can shrink the spike into the
 * ground as it nears the distance where it is no longer drawn. */
static bool addSpike(Scene3dMesh *out, float x, float y, float z, float half,
                     float tall, float lx, float lz, float turn,
                     const uint8_t foot[4], const uint8_t tip[4]) {
  float base[3][3], top[3];
  int i, k;

  if (!scene3dMeshReserve(out, 9, 9)) return false;
  for (i = 0; i < 3; i++) {
    float a = turn + (float)i * (2.0f * PI_F / 3.0f);
    base[i][0] = x + cosf(a) * half;
    base[i][1] = y - 0.01f;
    base[i][2] = z + sinf(a) * half;
  }
  top[0] = x + lx;
  top[1] = y + tall;
  top[2] = z + lz;
  for (i = 0; i < 3; i++) {
    /* Counter-clockwise seen from outside: the ring runs clockwise seen
       from above as the angle grows (z is south). */
    const float *p0 = base[(i + 1) % 3], *p1 = base[i];
    float e1[3], e2[3], n[3], len;
    const float *corner[3];
    for (k = 0; k < 3; k++) {
      e1[k] = p1[k] - p0[k];
      e2[k] = top[k] - p0[k];
    }
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len < 1e-12f) len = 1.0f;
    corner[0] = p0;
    corner[1] = p1;
    corner[2] = top;
    for (k = 0; k < 3; k++) {
      Scene3dVertex *v = &out->verts[out->vertCount];
      memcpy(v->pos, corner[k], sizeof(v->pos));
      v->normal[0] = n[0] / len;
      v->normal[1] = n[1] / len;
      v->normal[2] = n[2] / len;
      v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
      v->tag[0] = SCENE3D_MATERIAL_TUFT +
                  SCENE3D_LEAF_ANCHOR(v->pos[0] - x, v->pos[2] - z);
      v->tag[1] = v->pos[1] - (y - 0.02f);
      memcpy(v->rgba, k == 2 ? tip : foot, 4);
      out->indices[out->indexCount++] = out->vertCount++;
    }
  }
  return true;
}

/* The small things that stand on open ground, drawn only from close by
 * (SCENE3D_MATERIAL_TUFT): tufts on grass, with a flower here and there,
 * reeds in swamp, and stones at the foot of a cliff. None is as tall as a
 * builder or wide enough to hide a mine, and a square with a mine has none.
 * At most twenty one triangles to a square and about four on average. */
static bool addGroundDetail(Scene3dMesh *out, bool detail,
                            const GroundSquare *mine,
                            const GroundSquare next[8], uint8_t flags,
                            const float corner[4], const SoftCtx *soft,
                            const uint8_t tint[4]) {
  /* Tufts go with grass, reeds with swamp and stones with rock. */
  static const Rgb kTuftLowBuiltIn = { 56, 106, 44 };
  static const Rgb kTuftTipBuiltIn = { 156, 196, 92 };
  static const Rgb kReedLowBuiltIn = { 84, 100, 50 };
  static const Rgb kReedTipBuiltIn = { 150, 150, 84 };
  static const Rgb kStoneBuiltIn = { 138, 134, 126 };
  static const Rgb kPetal[3] = { { 244, 240, 226 }, { 240, 214, 96 },
                                 { 176, 150, 214 } };
  Rgb tuftLowRgb, tuftTipRgb, reedLowRgb, reedTipRgb, stoneRgb;
  int mx = mine->mx, my = mine->my;
  uint32_t h = hashSquare(mx, my, 53u);
  uint8_t low[4], tip[4];
  bool ok = true;
  int count, i;

  if (!detail || (flags & OVERVIEW_F_MINE) != 0) return true;
  follow(tuftLowRgb, kTuftLowBuiltIn, kBuiltIn.grass, gColours->grass);
  follow(tuftTipRgb, kTuftTipBuiltIn, kBuiltIn.grass, gColours->grass);
  follow(reedLowRgb, kReedLowBuiltIn, kBuiltIn.swamp, gColours->swamp);
  follow(reedTipRgb, kReedTipBuiltIn, kBuiltIn.swamp, gColours->swamp);
  follow(stoneRgb, kStoneBuiltIn, kBuiltIn.rock, gColours->rock);
#define DETAIL_Y(fx, fz)                                         \
  (soft != NULL ? softHeightIn(soft, mx, my, (fx), (fz))         \
                : withinSquare(corner, (fx), (fz)))
  if (mine->kind == SCENE3D_GROUND_SWAMP) {
    /* Reeds: on two squares in three, a clump of two or three. */
    if (hashUnit(h) > 0.66f) return true;
    count = 2 + (int)((h >> 9) & 1u);
    for (i = 0; i < count && ok; i++) {
      uint32_t hr = hashSquare(mx, my, 59u + (uint32_t)i);
      float fx = 0.2f + 0.6f * hashUnit(h >> 3) + (hashUnit(hr) - 0.5f) * 0.16f;
      float fz = 0.2f + 0.6f * hashUnit(h >> 7) + (hashUnit(hr >> 6) - 0.5f) * 0.16f;
      shaded(low, reedLowRgb, 0.9f + 0.2f * hashUnit(hr >> 3), tint);
      shaded(tip, reedTipRgb, 0.9f + 0.2f * hashUnit(hr >> 9), tint);
      ok = addSpike(out, (float)mx + fx, DETAIL_Y(fx, fz), (float)my + fz,
                    0.026f, 0.14f + 0.08f * hashUnit(hr >> 11),
                    (hashUnit(hr >> 4) - 0.5f) * 0.07f,
                    (hashUnit(hr >> 8) - 0.5f) * 0.07f, hashUnit(hr) * PI_F,
                    low, tip);
    }
  } else if (mine->kind == SCENE3D_GROUND_GRASS) {
    /* Stones where a neighbour stands a cliff above. */
    for (i = 0; i < 4 && ok; i++) {
      uint32_t hs = hashSquare(mx, my, 67u + (uint32_t)i);
      float fx, fz, size;
      if (next[i].kind == SCENE3D_GROUND_UNSEEN ||
          next[i].height - mine->height <= SCENE3D_CLIFF_STEP ||
          hashUnit(hs) > 0.6f) {
        continue;
      }
      fx = 0.5f + (float)kEdges[i].dx * 0.24f + (hashUnit(hs >> 4) - 0.5f) * 0.4f *
                                                    (kEdges[i].dx == 0 ? 1.0f : 0.2f);
      fz = 0.5f + (float)kEdges[i].dy * 0.24f + (hashUnit(hs >> 8) - 0.5f) * 0.4f *
                                                    (kEdges[i].dy == 0 ? 1.0f : 0.2f);
      size = 0.045f + 0.04f * hashUnit(hs >> 12);
      shaded(low, stoneRgb, 0.78f + 0.2f * hashUnit(hs >> 2), tint);
      shaded(tip, stoneRgb, 1.0f + 0.12f * hashUnit(hs >> 6), tint);
      ok = addSpike(out, (float)mx + fx, DETAIL_Y(fx, fz), (float)my + fz,
                    size, size * 0.9f, size * 0.3f, 0.0f, hashUnit(hs) * PI_F,
                    low, tip);
    }
    /* Tufts: on one square in three, three blades that lean apart. */
    if (hashUnit(h) < 0.34f) {
      uint32_t ht = hashSquare(mx, my, 71u);
      float fx = 0.14f + 0.72f * hashUnit(ht);
      float fz = 0.14f + 0.72f * hashUnit(ht >> 7);
      float y = DETAIL_Y(fx, fz);
      float tall = 0.11f + 0.07f * hashUnit(ht >> 11);
      float turn = hashUnit(ht >> 5) * 2.0f * PI_F;
      shaded(low, tuftLowRgb, 0.9f + 0.2f * hashUnit(ht >> 3), tint);
      shaded(tip, tuftTipRgb, 0.9f + 0.2f * hashUnit(ht >> 9), tint);
      for (i = 0; i < 3 && ok; i++) {
        float a = turn + (float)i * 2.1f;
        ok = addSpike(out, (float)mx + fx + cosf(a) * 0.03f, y,
                      (float)my + fz + sinf(a) * 0.04f, 0.045f,
                      tall * (i == 0 ? 1.0f : 0.78f), cosf(a) * 0.09f,
                      sinf(a) * 0.09f, a, low, tip);
      }
    } else if (hashUnit(h) > 0.93f) {
      /* A flower: a stalk with a small pale head. */
      float fx = 0.15f + 0.7f * hashUnit(h >> 4);
      float fz = 0.15f + 0.7f * hashUnit(h >> 10);
      float y = DETAIL_Y(fx, fz);
      shaded(low, tuftLowRgb, 1.0f, tint);
      shaded(tip, kPetal[(h >> 13) % 3u], 1.0f, tint);
      ok = addSpike(out, (float)mx + fx, y, (float)my + fz, 0.014f, 0.08f,
                    0.0f, 0.0f, 0.0f, low, low) &&
           addSpike(out, (float)mx + fx, y + 0.065f, (float)my + fz, 0.045f,
                    0.04f, 0.0f, 0.0f, 0.5f, tip, tip);
    }
  }
#undef DETAIL_Y
  return ok;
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

/* Appends a model at the middle of a square, turned to a heading and leaned
 * over to lie along the square's slope: every point keeps its place seen from
 * above and is raised or lowered by the ground under it, so the model's foot
 * meets the ground all round and its uprights stay upright. */
static bool appendOnSlope(Scene3dMesh *out, const Scene3dMesh *model, int mx,
                          int my, const float corner[4], float centreY,
                          float heading, const uint8_t tint[4]) {
  float m[16];
  float eastward = (corner[NE] + corner[SE] - corner[NW] - corner[SW]) * 0.5f;
  float southward = (corner[SW] + corner[SE] - corner[NW] - corner[NE]) * 0.5f;
  int col;

  scene3dMatModel(m, 0.0f, 0.0f, 0.0f, heading, 1.0f);
  for (col = 0; col < 3; col++) {
    m[col * 4 + 1] += eastward * m[col * 4] + southward * m[col * 4 + 2];
  }
  m[12] = (float)mx + 0.5f;
  m[13] = centreY;
  m[14] = (float)my + 0.5f;
  return scene3dMeshAppend(out, model, m, tint);
}

/* Builds one model into the scratch mesh and places it on the square, in
 * the chunk's own mesh or, where it comes with an image, in that image's. */
static bool addModel(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                     const float corner[4], float centreY,
                     Scene3dModelKind kind, int param,
                     const uint8_t colour[4], float heading,
                     const uint8_t tint[4]) {
  unsigned image = 0;
  scene3dMeshClear(&scratch->one);
  if (!buildItemModel(&scratch->one, kind, param, colour,
                      scratch->images != NULL ? &image : NULL)) {
    return false;
  }
  return appendOnSlope(itemDest(out, scratch, &scratch->one, &image),
                       &scratch->one, mx, my, corner, centreY, heading, tint);
}

/* Whether a pillbox standing in water does so on a footing: 1 stands it on
 * a plain concrete slab that comes up out of the water, 0 stands it in the
 * water with the foot of its wall under the surface. */
#define SCENE3D_PILL_WATER_FOOTING 0

/* With no footing: how much of the pillbox's wall is under the water, a
 * fifth of it, so that the rest stands clear of a bank beside it and the
 * ring in its owner's colour round its foot shows at the waterline; and how
 * far in from the square's sides the plain pier under it stops. The pier
 * fills the gap down to the bed. */
#define PILL_WATER_SUNK  (SCENE3D_PILL_HEIGHT * 0.2f)
#define PILL_PIER_INSET  0.24f

#define PILL_FOOTING_INSET 0.03f /* how far in from the square's sides the
                                    footing stops */
#define PILL_FOOTING_RISE  0.04f /* how far its top stands over the water */
#define PILL_FOOTING_SINK  0.02f /* how far it goes on down into the bed */

/* The pillbox tile shows on a square whose ground has been drawn as what is
 * under it. On land it stands on that ground as on any other. In water it
 * stands level with the foot of its wall under the surface at waterY, on a pier
 * down to the bed at the square's middle, bedY, where the bed is deeper, or
 * on a footing (SCENE3D_PILL_WATER_FOOTING). */
static bool addPillOver(Scene3dMesh *out, GroundScratch *scratch, int mx,
                        int my, uint8_t tile, const float corner[4],
                        float centreY, bool water, float bedY, float waterY,
                        const uint8_t tint[4]) {
  int armour = 15;
  bool friendly = false;
  uint8_t keep[4];
  float level[4];
  int i;

  scene3dGroundPillOfTile(tile, &armour, &friendly);
  if (water) {
    centreY = bedY;
#if SCENE3D_PILL_WATER_FOOTING
    {
      uint8_t footCol[4];
      shaded(footCol, gColours->bridgeEdge, 1.0f, tint);
      if (!addBoxIn(out, mx, my, PILL_FOOTING_INSET, PILL_FOOTING_INSET,
                    1.0f - PILL_FOOTING_INSET, 1.0f - PILL_FOOTING_INSET,
                    bedY - PILL_FOOTING_SINK, waterY + PILL_FOOTING_RISE,
                    footCol, SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN,
                    SCENE3D_MATERIAL_PLAIN)) {
        return false;
      }
      centreY = waterY + PILL_FOOTING_RISE;
    }
#else
    if (waterY - PILL_WATER_SUNK > bedY) {
      uint8_t pierCol[4];
      centreY = waterY - PILL_WATER_SUNK;
      shaded(pierCol, gColours->bridgeEdge, 0.7f, tint);
      if (!addBoxIn(out, mx, my, PILL_PIER_INSET, PILL_PIER_INSET,
                    1.0f - PILL_PIER_INSET, 1.0f - PILL_PIER_INSET, bedY,
                    centreY, pierCol,
                    SCENE3D_FACE_ALL & ~(SCENE3D_FACE_DOWN | SCENE3D_FACE_UP),
                    SCENE3D_MATERIAL_PLAIN)) {
        return false;
      }
    }
#endif
    for (i = 0; i < 4; i++) level[i] = centreY;
    corner = level;
  }
  return addModel(out, scratch, mx, my, corner, centreY, SCENE3D_MODEL_PILL,
                  SCENE3D_PILL_DAMAGE_MAX - armour,
                  itemColour(mx, my, friendly ? kFriendly : kHostile, keep),
                  0.0f, tint);
}

/* Places the chunk's mine on the square, built the first time the chunk
 * has one. */
static bool addMine(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                    const float corner[4], float centreY,
                    const uint8_t tint[4]) {
  if (!scratch->haveMine) {
    scratch->mineImage = 0;
    if (!buildItemModel(&scratch->mine, SCENE3D_MODEL_MINE, 0, NULL,
                        scratch->images != NULL ? &scratch->mineImage
                                                : NULL)) {
      return false;
    }
    scratch->haveMine = true;
  }
  return appendOnSlope(itemDest(out, scratch, &scratch->mine,
                                &scratch->mineImage),
                       &scratch->mine, mx, my, corner, centreY, 0.0f, tint);
}

/* A painted road's centre line: two thin strips lying just over the
 * surface along the middle half of the square. */
static bool addRoadLine(Scene3dMesh *out, const SoftCtx *ctx, int mx, int my,
                        bool alongX, const uint8_t rgba[4]) {
  static const float kAlong[3] = { 0.25f, 0.5f, 0.75f };
  const float lift = 0.006f;
  bool ok = true;
  int s, c;

  for (s = 0; s < 2 && ok; s++) {
    /* North west, south west, south east, north east of the strip. */
    float f[4][2], p[4][3];
    float a0 = kAlong[s], a1 = kAlong[s + 1];
    float w0 = 0.5f - ROAD_LINE, w1 = 0.5f + ROAD_LINE;
    f[0][0] = alongX ? a0 : w0;
    f[0][1] = alongX ? w0 : a0;
    f[1][0] = alongX ? a0 : w0;
    f[1][1] = alongX ? w1 : a1;
    f[2][0] = alongX ? a1 : w1;
    f[2][1] = alongX ? w1 : a1;
    f[3][0] = alongX ? a1 : w1;
    f[3][1] = alongX ? w0 : a0;
    for (c = 0; c < 4; c++) {
      p[c][0] = (float)mx + f[c][0];
      p[c][1] = softHeightIn(ctx, mx, my, f[c][0], f[c][1]) + lift;
      p[c][2] = (float)my + f[c][1];
    }
    ok = addQuadCol(out, (const float (*)[3])p, rgba, SCENE3D_MATERIAL_PLAIN,
                    true);
  }
  return ok;
}

#define KERB_WIDTH 0.07f /* the kerb along a paved field's open side */

/* Whether a road square is part of a paved field and not of a road through
 * open country: it lies in some block of three squares by three that is all
 * road, bridge, base, or a pillbox with nothing known to be under it. A road
 * two squares wide is in none. */
static bool roadIsPaved(const OverviewMap *om, int mx, int my) {
  int bx, by, dx, dy;

  for (by = my - 2; by <= my; by++) {
    for (bx = mx - 2; bx <= mx; bx++) {
      bool all = true;
      for (dy = 0; dy < 3 && all; dy++) {
        for (dx = 0; dx < 3 && all; dx++) {
          Scene3dGroundKind kind;
          if (!inMap(bx + dx, by + dy)) {
            all = false;
            break;
          }
          kind = groundKindAt(om, bx + dx, by + dy);
          all = isRoadLike(kind) || kind == SCENE3D_GROUND_PILL;
        }
      }
      if (all) return true;
    }
  }
  return false;
}

/* Whether a paved square has a kerb along the side this kind of square is
 * beside: open ground, and not more road, water, a pillbox or a wall. */
static bool kerbSide(Scene3dGroundKind beside) {
  return !(isRoadLike(beside) || isWater(beside) ||
           beside == SCENE3D_GROUND_PILL ||
           beside == SCENE3D_GROUND_BUILDING ||
           beside == SCENE3D_GROUND_HALF_BUILDING ||
           beside == SCENE3D_GROUND_UNSEEN);
}

/* The kerb along one side of a paved square, kEdges order: a pale strip
 * lying just over the paving, inside the square, from `from` to `to` along
 * the side. Two kerbs that meet at a corner of the square are at one height,
 * so the caller stops one short of the other. */
static bool addKerb(Scene3dMesh *out, const SoftCtx *ctx, int mx, int my,
                    int side, float from, float to, const uint8_t rgba[4]) {
  const float lift = 0.008f;
  bool alongX = side < 2; /* north and south sides run east to west */
  float w0 = (side == 0 || side == 3) ? 0.0f : 1.0f - KERB_WIDTH;
  float w1 = w0 + KERB_WIDTH;
  uint32_t first = out->vertCount;
  bool ok = true;
  int s, c;

  for (s = 0; s < SOFT_CELLS && ok; s++) {
    /* North west, south west, south east, north east of the piece. */
    float f[4][2], p[4][3];
    float a0 = kSoftAt[s], a1 = kSoftAt[s + 1];
    if (a0 < from) a0 = from;
    if (a1 > to) a1 = to;
    if (a1 <= a0) continue;
    f[0][0] = alongX ? a0 : w0;
    f[0][1] = alongX ? w0 : a0;
    f[1][0] = alongX ? a0 : w0;
    f[1][1] = alongX ? w1 : a1;
    f[2][0] = alongX ? a1 : w1;
    f[2][1] = alongX ? w1 : a1;
    f[3][0] = alongX ? a1 : w1;
    f[3][1] = alongX ? w0 : a0;
    for (c = 0; c < 4; c++) {
      p[c][0] = (float)mx + f[c][0];
      p[c][1] = softHeightIn(ctx, mx, my, f[c][0], f[c][1]) + lift;
      p[c][2] = (float)my + f[c][1];
    }
    ok = addQuadCol(out, (const float (*)[3])p, rgba, SCENE3D_MATERIAL_PLAIN,
                    true);
  }
  /* Its image runs along it. */
  markOne(out, first, SCENE3D_SURFACE_KERB, !alongX, 0.0f);
  return ok;
}

/* One square of painted ground. */
static bool buildSquareSoft(Scene3dMesh *out, GroundScratch *scratch,
                            const OverviewMap *om, const uint8_t *heights,
                            const SoftNode *kept, signed char *keptPlain,
                            int keptX, int keptY, int mx, int my,
                            SoftEven *even) {
  uint8_t tile = om->tile[mx][my];
  uint8_t flags = om->flags[mx][my];
  /* A pillbox over ground of its own: the ground is drawn as that, with
     no trees, rubble blocks or small things on it to stand through the
     pillbox, all of which would lie inside its footing. */
  bool pillOver = pillOverGround(om, mx, my);
  /* What stands on the square is dimmed as the ground under its middle is,
     so trees and walls fade with the ground and do not step at the edge of
     the live block. */
  uint8_t tint[4];
  float fade[3];
  GroundSquare mine, next[8];
  SoftCtx ctx;
  SoftNode own;
  SoftPaint paint;
  uint8_t cornerCol[4][4], midCol[4];
  float corner[4], level[4], centreY;
  bool plain, paved = false, ok = true;
  bool north, south, east, west;
  Scene3dGroundKind wetKind;
  int i, j, k;

  readSquare(&mine, om, heights, true, mx, my);
  if (mine.kind == SCENE3D_GROUND_UNSEEN) return true;
  ctx.om = om;
  ctx.tintX = mx;
  ctx.tintY = my;
  ctx.tintState = softTintState(om, mx, my);
  softTintOf(&ctx, mx, my, SOFT_CELLS / 2, SOFT_CELLS / 2, fade);
  for (i = 0; i < 3; i++) tint[i] = (uint8_t)(fade[i] * 255.0f + 0.5f);
  tint[3] = 255;
  for (i = 0; i < 4; i++) {
    readSquare(&next[i], om, heights, true, mx + kEdges[i].dx,
               my + kEdges[i].dy);
    readSquare(&next[4 + i], om, heights, true, mx + kDiagonal[i][0],
               my + kDiagonal[i][1]);
  }
  ctx.om = om;
  ctx.seen = NULL;
  ctx.heights = heights;
  ctx.kept = kept;
  ctx.keptX = keptX;
  ctx.keptY = keptY;
  ctx.keptPlain = kept != NULL ? keptPlain : NULL;
  softNode(&ctx, mx, my, &own);
  corner[NW] = softHeightIn(&ctx, mx, my, 0.0f, 0.0f);
  corner[SW] = softHeightIn(&ctx, mx, my, 0.0f, 1.0f);
  corner[SE] = softHeightIn(&ctx, mx, my, 1.0f, 1.0f);
  corner[NE] = softHeightIn(&ctx, mx, my, 1.0f, 0.0f);
  centreY = own.bed;
  for (i = 0; i < 4; i++) level[i] = own.level;

  if (mine.kind == SCENE3D_GROUND_BUILDING ||
      mine.kind == SCENE3D_GROUND_HALF_BUILDING) {
    /* A wall goes down to the lowest ground along its foot. */
    float low = corner[0];
    for (i = 0; i <= SOFT_CELLS; i++) {
      for (j = 0; j <= SOFT_CELLS; j++) {
        float y;
        if (i > 0 && i < SOFT_CELLS && j > 0 && j < SOFT_CELLS) continue;
        y = softHeightIn(&ctx, mx, my, kSoftAt[i], kSoftAt[j]);
        if (y < low) low = y;
      }
    }
    for (i = 0; i < 4; i++) mine.corner[i] = low;
    return mine.kind == SCENE3D_GROUND_BUILDING
               ? addBuilding(out, mx, my, &mine, next, om, heights, NULL, tint)
               : addHalfBuilding(out, mx, my, &mine, tint);
  }

  groundColours(&mine, next, kWhite, cornerCol, midCol);
  memset(&paint, 0, sizeof(paint));
  for (i = 0; i < 4; i++) {
    for (k = 0; k < 3; k++) paint.corner[i][k] = (float)cornerCol[i][k];
  }
  for (k = 0; k < 3; k++) paint.mid[k] = (float)midCol[k];
  paint.material = mine.kind == SCENE3D_GROUND_SWAMP ? SCENE3D_MATERIAL_SWAMP
                                                     : SCENE3D_MATERIAL_GROUND;
  /* Swamp that wears a skin's image is no swamp to the drawer's own look,
     which then draws no mud or reeds over it or into the ground round it. */
  wetKind = surfaceHasImage(SCENE3D_SURFACE_SWAMP) ? SCENE3D_GROUND_UNSEEN
                                                  : SCENE3D_GROUND_SWAMP;
  paint.wetMid = mine.kind == wetKind ? 1.0f : 0.0f;
  for (i = 0; i < 4; i++) {
    /* Of the squares round the corner that are ground at all, as the
       corner's colour is worked out. */
    float swamp = paint.wetMid, count = 1.0f, lent[3];
    for (k = 0; k < 3; k++) {
      const GroundSquare *other = &next[kCornerShare[i][k]];
      if (!softColour(other, lent)) continue;
      count += 1.0f;
      if (other->kind == wetKind) swamp += 1.0f;
    }
    paint.wet[i] = swamp / count;
  }
  paint.flatMaterial = SCENE3D_MATERIAL_PLAIN;
  paint.flatSurface = -1;
  if (gSurfaces & SURFACES_BLENDING) {
    uint32_t slots;
    paint.blended = blendSlots(&mine, next, &slots);
    if (paint.blended) {
      paint.blend[0] = SCENE3D_GROUND_BLEND_U(slots);
      paint.blend[1] = SCENE3D_GROUND_BLEND_V(slots);
    }
  }
  paint.crater = mine.kind == SCENE3D_GROUND_CRATER;
  if (mine.kind == SCENE3D_GROUND_BRIDGE) {
    /* Two hundredths under the deck addBridge puts over the square. */
    paint.decked = true;
    paint.deckUnder = withinSquare(mine.ground, 0.5f, 0.5f) - DECK_THICK -
                      0.02f;
  }
  north = isRoadLike(next[0].kind);
  south = isRoadLike(next[1].kind);
  east = isRoadLike(next[2].kind);
  west = isRoadLike(next[3].kind);
  if (mine.kind == SCENE3D_GROUND_BASE) {
    for (k = 0; k < 3; k++) paint.flatCol[k] = (float)gColours->basePad[k];
    paint.flatMaterial = SCENE3D_MATERIAL_GROUND;
    paint.flatSurface = SCENE3D_SURFACE_BASE_PAD;
    for (i = 0; i < SOFT_CELLS; i++) {
      for (j = 0; j < SOFT_CELLS; j++) paint.flat[i][j] = true;
    }
  } else if (mine.kind == SCENE3D_GROUND_ROAD) {
    /* Asphalt down the middle towards every neighbour the road joins, and
       verge in what is left. */
    for (k = 0; k < 3; k++) paint.flatCol[k] = (float)gColours->road[k];
    /* A fine grain, so a wide field of road is a surface and not a hole. */
    paint.flatMaterial = SCENE3D_MATERIAL_MASONRY;
    paint.flatSurface = SCENE3D_SURFACE_ROAD;
    /* A road that runs north to south, or ends, wears its image turned, so
       that the image runs along the road whichever way it goes. */
    paint.flatTurned = (north || south) && !east && !west;
    paved = roadIsPaved(om, mx, my);
    if (paved) {
      /* A paved field: slabs out to every side of the square but one that
         goes down into water, with a kerb, added below, where the paving
         stops at open ground. */
      for (k = 0; k < 3; k++) paint.flatCol[k] = (float)gColours->paving[k];
      paint.flatMaterial = SCENE3D_MATERIAL_PAVING;
      paint.flatSurface = SCENE3D_SURFACE_PAVING;
      paint.flatTurned = false;
      north = north || !isWater(next[0].kind);
      south = south || !isWater(next[1].kind);
      east = east || !isWater(next[2].kind);
      west = west || !isWater(next[3].kind);
    }
    for (i = 0; i < SOFT_CELLS; i++) {
      for (j = 0; j < SOFT_CELLS; j++) {
        int a = i == 0 ? 0 : i == SOFT_CELLS - 1 ? 2 : 1;
        int b = j == 0 ? 0 : j == SOFT_CELLS - 1 ? 2 : 1;
        bool road;
        /* The middle is always road; an arm runs out to each side the road
           goes on from, so a road stops where it ends, turns a corner as
           one piece, and a square on its own is a patch. */
        if (a == 1 && b == 1) {
          road = true;
        } else if (a == 1) {
          road = b == 0 ? north : south;
        } else if (b == 1) {
          road = a == 0 ? west : east;
        } else {
          /* A corner is road only inside a field of road. */
          int diag = a == 0 ? (b == 0 ? 4 : 7) : (b == 0 ? 5 : 6);
          road = (a == 0 ? west : east) && (b == 0 ? north : south) &&
                 (isRoadLike(next[diag].kind) ||
                  (paved && !isWater(next[diag].kind)));
        }
        paint.flat[i][j] = road;
      }
    }
  }

  plain = mine.kind != SCENE3D_GROUND_ROAD &&
          mine.kind != SCENE3D_GROUND_CRATER && softIsPlain(&ctx, mx, my);
  if (plain && even != NULL && softIsEven(&ctx, &paint, mx, my, even)) {
    /* Its surface is drawn with its like, once the chunk's squares have all
       been read. */
  } else {
    ok = plain ? addSoftPlain(out, &ctx, &paint, mx, my)
               : addSoftFull(out, &ctx, &paint, mx, my);
  }

  ok = ok && addGroundDetail(out, scratch->detail && !pillOver, &mine, next,
                             flags, corner, &ctx, tint);
  switch (mine.kind) {
    case SCENE3D_GROUND_RUBBLE:
      if (!pillOver) {
        ok = ok && addRubbleBlocks(out, scratch, mx, my, corner, &ctx, tint);
      }
      break;
    case SCENE3D_GROUND_FOREST:
      if (!pillOver) {
        ok = ok && addTrees(out, scratch, om, mx, my, corner, &ctx, tint);
      }
      break;
    case SCENE3D_GROUND_ROAD:
      if (paved) {
        uint8_t kerbCol[4];
        shaded(kerbCol, gColours->kerb, 1.0f, tint);
        for (i = 0; i < 4 && ok; i++) {
          if (!kerbSide(next[i].kind)) continue;
          /* The north and south kerbs run the whole side; an east or west
             one stops against them. */
          ok = addKerb(out, &ctx, mx, my, i,
                       i >= 2 && kerbSide(next[0].kind) ? KERB_WIDTH : 0.0f,
                       i >= 2 && kerbSide(next[1].kind) ? 1.0f - KERB_WIDTH
                                                        : 1.0f,
                       kerbCol);
        }
        break;
      }
      /* A centre line where the road runs straight on or ends, and none
         on a corner, a junction or a square by itself. */
      if (((north || south) && !east && !west) ||
          ((east || west) && !north && !south)) {
        uint8_t lineCol[4];
        shaded(lineCol, gColours->roadLines, 1.0f, tint);
        ok = ok && addRoadLine(out, &ctx, mx, my, east || west, lineCol);
      }
      break;
    case SCENE3D_GROUND_BRIDGE:
      ok = ok && addBridge(out, mx, my, &mine, next, tint);
      break;
    case SCENE3D_GROUND_BOAT:
      ok = ok && addModel(out, scratch, mx, my, level, own.level,
                          SCENE3D_MODEL_BOAT, 0, NULL, boatHeading(tile),
                          tint);
      break;
    case SCENE3D_GROUND_PILL: {
      int armour = 15;
      bool friendly = false;
      uint8_t keep[4];
      scene3dGroundPillOfTile(tile, &armour, &friendly);
      ok = ok && addModel(out, scratch, mx, my, corner, centreY,
                          SCENE3D_MODEL_PILL, SCENE3D_PILL_DAMAGE_MAX - armour,
                          itemColour(mx, my, friendly ? kFriendly : kHostile,
                                     keep),
                          0.0f, tint);
      break;
    }
    case SCENE3D_GROUND_BASE: {
      uint8_t keep[4];
      const uint8_t *owner = itemColour(mx, my, baseOwnerColour(tile), keep);
      ok = ok && addModel(out, scratch, mx, my, corner, centreY,
                          SCENE3D_MODEL_BASE, 0, owner, 0.0f, tint);
      break;
    }
    default:
      break;
  }
  if (ok && pillOver && mine.kind == SCENE3D_GROUND_BRIDGE) {
    /* On the deck, which lies level with the ground. */
    ok = addPillOver(out, scratch, mx, my, tile, mine.ground,
                     withinSquare(mine.ground, 0.5f, 0.5f), false, 0.0f, 0.0f,
                     tint);
  } else if (ok && pillOver) {
    ok = addPillOver(out, scratch, mx, my, tile, corner, centreY, own.water,
                     softHeightIn(&ctx, mx, my, 0.5f, 0.5f), own.level, tint);
  }

  if (ok && (flags & OVERVIEW_F_MINE) != 0) {
    ok = addMine(out, scratch, mx, my, own.water ? level : corner,
                 own.water ? own.level : centreY, tint);
  }
  return ok;
}

/* ---- one square ---- */

static bool buildSquare(Scene3dMesh *out, GroundScratch *scratch,
                        const OverviewMap *om, const Scene3dAtlas *atlas,
                        const uint8_t *heights, int mx, int my) {
  uint8_t tile = om->tile[mx][my];
  uint8_t flags = om->flags[mx][my];
  /* The tile the ground is drawn with, and whether a pillbox stands over it
     (pillOverGround). */
  uint8_t groundTile = groundTileAt(om, mx, my);
  bool pillOver = groundTile != tile;
  const uint8_t *tint = builtDimmed(flags) ? gRemembered : kWhite;
  /* With no tile sheet the ground is painted: blended colours, roads and
     banks as shapes, a bridge as a deck over water. */
  bool painted = atlas == NULL;
  const Scene3dUvRect *uv;
  GroundSquare mine, next[8];
  uint8_t cornerCol[4][4], midCol[4];
  CliffFoot foot[4];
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
  groundColours(&mine, next, tint, cornerCol, midCol);

  /* A pillbox with nothing known under it stands on grass and a boat floats
     on plain river; everything else, the ground under a pillbox among it, is
     drawn with its own tile. A square whose tile the sheet lacks is
     painted. */
  if (mine.kind == SCENE3D_GROUND_PILL) {
    uv = rectOf(atlas, GRASS);
  } else if (mine.kind == SCENE3D_GROUND_BOAT) {
    uv = rectOf(atlas, RIVER_SOLID);
  } else {
    uv = rectOf(atlas, groundTile);
  }

#define SOFT_SURFACE()                                                      \
  (uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,              \
                           SCENE3D_MATERIAL_PLAIN)                          \
              : addFan(out, mx, my, mine.corner,                            \
                       (const uint8_t (*)[4])cornerCol, midCol,             \
                       SCENE3D_MATERIAL_GROUND))

  switch (mine.kind) {
    case SCENE3D_GROUND_BUILDING:
      ok = addBuilding(out, mx, my, &mine, next, om, heights, uv, tint);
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
           (pillOver ||
            addRubbleBlocks(out, scratch, mx, my, mine.corner, NULL, tint));
      break;
    case SCENE3D_GROUND_CRATER:
      ok = uv != NULL ? addPatch(out, mx, my, mine.corner, uv, tint, -0.15f,
                                 -0.08f, 103u)
                      : addCrater(out, mx, my, mine.corner,
                                  (const uint8_t (*)[4])cornerCol, tint);
      break;
    case SCENE3D_GROUND_FOREST:
      ok = SOFT_SURFACE() &&
           (pillOver ||
            addTrees(out, scratch, om, mx, my, mine.corner, NULL, tint));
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
                      : addWater(out, mx, my, &mine, next, tint,
                                 (const uint8_t (*)[4])cornerCol);
      break;
    case SCENE3D_GROUND_BRIDGE:
      if (painted) {
        ok = addWater(out, mx, my, &mine, next, tint,
                      (const uint8_t (*)[4])cornerCol) &&
             addBridge(out, mx, my, &mine, next, tint);
      } else {
        ok = SOFT_SURFACE();
      }
      break;
    case SCENE3D_GROUND_BOAT:
      ok = (uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,
                                    SCENE3D_MATERIAL_WATER)
                       : addWater(out, mx, my, &mine, next, tint,
                                  (const uint8_t (*)[4])cornerCol)) &&
           addModel(out, scratch, mx, my, mine.water,
                    withinSquare(mine.water, 0.5f, 0.5f), SCENE3D_MODEL_BOAT,
                    0, NULL, boatHeading(tile), tint);
      break;
    case SCENE3D_GROUND_PILL: {
      int armour = 15;
      bool friendly = false;
      uint8_t keep[4];
      scene3dGroundPillOfTile(tile, &armour, &friendly);
      ok = SOFT_SURFACE() &&
           addModel(out, scratch, mx, my, mine.corner,
                    withinSquare(mine.corner, 0.5f, 0.5f), SCENE3D_MODEL_PILL,
                    SCENE3D_PILL_DAMAGE_MAX - armour,
                    itemColour(mx, my, friendly ? kFriendly : kHostile, keep),
                    0.0f, tint);
      break;
    }
    case SCENE3D_GROUND_BASE: {
      uint8_t keep[4];
      const uint8_t *owner = itemColour(mx, my, baseOwnerColour(tile), keep);
      if (uv != NULL) {
        ok = addSurface(out, mx, my, mine.corner, uv, tint,
                        SCENE3D_MATERIAL_PLAIN);
      } else {
        uint8_t padCol[4];
        shaded(padCol, gColours->basePad, 1.0f, tint);
        ok = addCell(out, mx, my, mine.corner, 0.0f, 0.0f, 1.0f, 1.0f, padCol,
                     SCENE3D_MATERIAL_GROUND);
      }
      ok = ok && addModel(out, scratch, mx, my, mine.corner,
                          withinSquare(mine.corner, 0.5f, 0.5f),
                          SCENE3D_MODEL_BASE, 0, owner, 0.0f, tint);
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
  if (ok && pillOver) {
    /* Water from the tile sheet has no bed under it, so a pillbox in it
       stands as deep as painted water's bed would be. */
    ok = addPillOver(out, scratch, mx, my, tile, mine.corner,
                     withinSquare(mine.corner, 0.5f, 0.5f),
                     isWater(mine.kind) && mine.kind != SCENE3D_GROUND_BRIDGE,
                     withinSquare(mine.water, 0.5f, 0.5f) -
                         depthOfKind(mine.kind),
                     withinSquare(mine.water, 0.5f, 0.5f), tint);
  }

  ok = ok && addGroundDetail(out, scratch->detail && !pillOver, &mine, next,
                             flags, mine.corner, NULL, tint);

  /* Close the gap to any neighbour whose ground is lower along the shared
     edge. On a flat map that is a matter of comparing two water levels. */
  for (i = 0; i < 4 && ok; i++) {
    foot[i].rock = false;
    if (next[i].kind == SCENE3D_GROUND_UNSEEN) continue;
    ok = addStepFace(out, mx, my, &kEdges[i], &mine, &next[i], tint, &foot[i]);
  }
  ok = ok && addCliffCorners(out, mx, my, &mine, foot, tint) &&
       addCliffMarks(out, mx, my, &mine, next, tint);

  if (ok && (flags & OVERVIEW_F_MINE) != 0 &&
      mine.kind != SCENE3D_GROUND_BUILDING &&
      mine.kind != SCENE3D_GROUND_HALF_BUILDING) {
    ok = addMine(out, scratch, mx, my,
                 isWater(mine.kind) ? mine.water : mine.corner,
                 withinSquare(isWater(mine.kind) ? mine.water : mine.corner,
                              0.5f, 0.5f),
                 tint);
  }
  return ok;
}

/* The squares of a chunk nothing has been seen of that lie within
 * SOFT_TINT_SQUARES of ground that has: a plain dark surface, so that a
 * remembered wall at the edge of what is known stands beside something and
 * not over the sea behind the map. That is as far as scene3dGroundMarkSquare
 * reaches, so a chunk is built again when a square near it is first seen. On
 * level ground each run of them along a row is one face. */
/* How many squares an unseen square lies from the nearest known one, going
 * by rows and columns: 0 for a known square, SOFT_TINT_SQUARES + 1 for one
 * further off than the dark face reaches or off the map. */
static int unseenRing(const OverviewMap *om, int mx, int my) {
  int r, dx, dy;

  if (!inMap(mx, my)) return SOFT_TINT_SQUARES + 1;
  if (om->tile[mx][my] != OVERVIEW_UNSEEN) return 0;
  for (r = 1; r <= SOFT_TINT_SQUARES; r++) {
    for (dy = -r; dy <= r; dy++) {
      for (dx = -r; dx <= r; dx++) {
        if ((dx == -r || dx == r || dy == -r || dy == r) &&
            inMap(mx + dx, my + dy) &&
            om->tile[mx + dx][my + dy] != OVERVIEW_UNSEEN) {
          return r;
        }
      }
    }
  }
  return SOFT_TINT_SQUARES + 1;
}

/* The dark face is whole out to two squares short of where it ends and fades
 * to nothing over those two, so it has no outer edge against the sea. A
 * corner is as near known ground as the nearest of its four squares. */
static bool addUnseen(Scene3dMesh *out, const OverviewMap *om,
                      const uint8_t *heights, int chunkX, int chunkY) {
  uint8_t unseenRgba[4];
  enum { ACROSS = SCENE3D_CHUNK_SQUARES + 2 };
  uint8_t ring[ACROSS * ACROSS];
  int x0 = chunkX * SCENE3D_CHUNK_SQUARES, y0 = chunkY * SCENE3D_CHUNK_SQUARES;
  int x, y;

  unseenRgba[0] = gColours->unseen[0];
  unseenRgba[1] = gColours->unseen[1];
  unseenRgba[2] = gColours->unseen[2];
  unseenRgba[3] = 255;
  for (y = 0; y < ACROSS; y++) {
    for (x = 0; x < ACROSS; x++) {
      ring[y * ACROSS + x] = (uint8_t)unseenRing(om, x0 + x - 1, y0 + y - 1);
    }
  }
#define UNSEEN_RING(sx, sy) ring[((sy) - y0 + 1) * ACROSS + ((sx) - x0 + 1)]
#define UNSEEN_WHOLE(sx, sy) \
  (UNSEEN_RING(sx, sy) >= 1 && UNSEEN_RING(sx, sy) <= SOFT_TINT_SQUARES - 2)
  for (y = y0; y < y0 + SCENE3D_CHUNK_SQUARES; y++) {
    for (x = x0; x < x0 + SCENE3D_CHUNK_SQUARES; x++) {
      float corner[4], p[4][3];
      int end = x + 1, i;
      int mine = UNSEEN_RING(x, y);

      if (mine < 1 || mine > SOFT_TINT_SQUARES) continue;
      scene3dGroundCornerHeights(heights, x, y, corner);
      if (!UNSEEN_WHOLE(x, y)) {
        /* One of the two squares it fades over: see-through by how far out
           each corner is. */
        uint8_t col[4][4], mid[4];
        int sum = 0;
        for (i = 0; i < 4; i++) {
          int cx = x + (i == NE || i == SE ? 1 : 0);
          int cy = y + (i == SW || i == SE ? 1 : 0);
          int nearest = UNSEEN_RING(cx, cy), left;
          if (UNSEEN_RING(cx - 1, cy) < nearest) nearest = UNSEEN_RING(cx - 1, cy);
          if (UNSEEN_RING(cx, cy - 1) < nearest) nearest = UNSEEN_RING(cx, cy - 1);
          if (UNSEEN_RING(cx - 1, cy - 1) < nearest) {
            nearest = UNSEEN_RING(cx - 1, cy - 1);
          }
          left = SOFT_TINT_SQUARES - nearest;
          memcpy(col[i], unseenRgba, 4);
          col[i][3] = (uint8_t)(left >= 2 ? 255 : left == 1 ? 128 : 0);
          sum += col[i][3];
        }
        memcpy(mid, unseenRgba, 4);
        mid[3] = (uint8_t)(sum / 4);
        if (!addFan(out, x, y, corner, (const uint8_t (*)[4])col, mid,
                    SCENE3D_MATERIAL_PLAIN)) {
          return false;
        }
        continue;
      }
      if (heights == NULL) {
        while (end < x0 + SCENE3D_CHUNK_SQUARES && UNSEEN_WHOLE(end, y)) {
          end++;
        }
      }
      for (i = 0; i < 4; i++) cornerPoint(p[i], x, y, i, corner[i]);
      p[SE][0] = p[NE][0] = (float)end;
      if (!addQuadCol(out, (const float (*)[3])p, unseenRgba,
                      SCENE3D_MATERIAL_PLAIN, true)) {
        return false;
      }
      x = end - 1;
    }
  }
#undef UNSEEN_WHOLE
#undef UNSEEN_RING
  return true;
}

static bool buildChunk(Scene3dMesh *out, Scene3dGroundImages *images,
                       const OverviewMap *om, const Scene3dAtlas *atlas,
                       const uint8_t *heights, int chunkX, int chunkY,
                       Scene3dGroundStyle style, bool detail, bool dims,
                       const Scene3dGroundSeen *items);

bool scene3dGroundBuildChunk(Scene3dMesh *out, const OverviewMap *om,
                             const Scene3dAtlas *atlas, const uint8_t *heights,
                             int chunkX, int chunkY) {
  (void)atlas;
  return scene3dGroundBuildChunkStyled(out, om, NULL, heights, chunkX, chunkY,
                                       SCENE3D_GROUND_STYLE_PAINTED);
}

void scene3dGroundSeenSetStyle(Scene3dGroundSeen *seen,
                               Scene3dGroundStyle style) {
  if (seen != NULL) seen->style = SEEN_STYLE_OF(style);
}

void scene3dGroundSeenSetLitByDrawer(Scene3dGroundSeen *seen, bool on) {
  if (seen != NULL) seen->litByDrawer = on ? 1 : 0;
}

bool scene3dGroundBuildChunkImages(Scene3dGroundSeen *seen, Scene3dMesh *out,
                                   Scene3dGroundImages *images,
                                   const OverviewMap *om,
                                   const Scene3dAtlas *atlas,
                                   const uint8_t *heights, int chunkX,
                                   int chunkY, Scene3dGroundStyle style) {
  /* The style the chunk is really built in: tiles need a sheet. */
  scene3dGroundSeenSetStyle(seen,
                            style == SCENE3D_GROUND_STYLE_TILES && atlas != NULL
                                ? SCENE3D_GROUND_STYLE_TILES
                                : SCENE3D_GROUND_STYLE_PAINTED);
  return buildChunk(out, images, om, atlas, heights, chunkX, chunkY, style,
                    seen != NULL && seen->detail != 0 ? seen->detail == 2
                                                      : gDetail,
                    seen == NULL || !seen->litByDrawer, seen);
}

bool scene3dGroundBuildChunkIn(Scene3dGroundSeen *seen, Scene3dMesh *out,
                               const OverviewMap *om,
                               const Scene3dAtlas *atlas,
                               const uint8_t *heights, int chunkX, int chunkY,
                               Scene3dGroundStyle style) {
  return scene3dGroundBuildChunkImages(seen, out, NULL, om, atlas, heights,
                                       chunkX, chunkY, style);
}

bool scene3dGroundBuildChunkStyled(Scene3dMesh *out, const OverviewMap *om,
                                   const Scene3dAtlas *atlas,
                                   const uint8_t *heights, int chunkX,
                                   int chunkY, Scene3dGroundStyle style) {
  return buildChunk(out, NULL, om, atlas, heights, chunkX, chunkY, style,
                    gDetail, true, NULL);
}

static bool buildChunk(Scene3dMesh *out, Scene3dGroundImages *images,
                       const OverviewMap *om, const Scene3dAtlas *atlas,
                       const uint8_t *heights, int chunkX, int chunkY,
                       Scene3dGroundStyle style, bool detail, bool dims,
                       const Scene3dGroundSeen *items) {
  GroundScratch scratch;
  SoftNode *kept = NULL;
  SoftEven *even = NULL;
  signed char *keptPlain = NULL;
  int keptX = chunkX * SCENE3D_CHUNK_SQUARES - SOFT_KEPT_MARGIN;
  int keptY = chunkY * SCENE3D_CHUNK_SQUARES - SOFT_KEPT_MARGIN;
  bool ok = true;
  int x, y, i;

  scene3dMeshClear(out);
  if (images != NULL) images->count = 0;
  if (chunkX < 0 || chunkX >= SCENE3D_CHUNKS_ACROSS || chunkY < 0 ||
      chunkY >= SCENE3D_CHUNKS_ACROSS) {
    return true;
  }
  memset(&scratch, 0, sizeof(scratch));
  scratch.detail = detail;
  scratch.images = images;
  gBuildDims = dims;
  gBuildItems = items;
  useColours(items);
  if (style != SCENE3D_GROUND_STYLE_TILES) atlas = NULL;
  /* A skin's images are painted ground's alone. */
  if (atlas != NULL) gSurfaces = 0;
  gLastTiles = atlas != NULL;
  if (atlas == NULL) {
    /* Every square the painted surface reads, read once. Without the
       memory for it each is read as it is wanted. */
    kept = (SoftNode *)malloc(sizeof(SoftNode) * SOFT_KEPT_ACROSS *
                              SOFT_KEPT_ACROSS);
    keptPlain = (signed char *)malloc(SOFT_KEPT_ACROSS * SOFT_KEPT_ACROSS);
    /* Without the memory for this, every square is drawn by itself. */
    even = (SoftEven *)calloc(SCENE3D_CHUNK_SQUARES * SCENE3D_CHUNK_SQUARES,
                              sizeof(SoftEven));
    if (keptPlain != NULL) {
      memset(keptPlain, -1, SOFT_KEPT_ACROSS * SOFT_KEPT_ACROSS);
    }
    if (kept != NULL) {
      SoftCtx ctx;
      ctx.om = om;
      ctx.tintX = ctx.tintY = -1;
      ctx.tintState = 0;
      ctx.seen = NULL;
      ctx.heights = heights;
      ctx.kept = NULL;
      ctx.keptX = ctx.keptY = 0;
  ctx.keptPlain = NULL;
      for (x = 0; x < SOFT_KEPT_ACROSS; x++) {
        for (y = 0; y < SOFT_KEPT_ACROSS; y++) {
          softNode(&ctx, keptX + x, keptY + y,
                   &kept[x * SOFT_KEPT_ACROSS + y]);
        }
      }
    }
  }

  for (y = chunkY * SCENE3D_CHUNK_SQUARES;
       ok && y < (chunkY + 1) * SCENE3D_CHUNK_SQUARES; y++) {
    for (x = chunkX * SCENE3D_CHUNK_SQUARES;
         ok && x < (chunkX + 1) * SCENE3D_CHUNK_SQUARES; x++) {
      ok = atlas != NULL ? buildSquare(out, &scratch, om, atlas, heights, x, y)
                         : buildSquareSoft(
                               out, &scratch, om, heights, kept, keptPlain,
                               keptX, keptY, x, y,
                               even != NULL
                                   ? &even[(x - chunkX * SCENE3D_CHUNK_SQUARES) *
                                               SCENE3D_CHUNK_SQUARES +
                                           (y - chunkY * SCENE3D_CHUNK_SQUARES)]
                                   : NULL);
    }
  }
  if (ok && even != NULL) {
    ok = addSoftEven(out,
                     (SoftEven (*)[SCENE3D_CHUNK_SQUARES])(void *)even,
                     chunkX * SCENE3D_CHUNK_SQUARES,
                     chunkY * SCENE3D_CHUNK_SQUARES);
  }
  free(even);
  if (ok) ok = addUnseen(out, om, heights, chunkX, chunkY);

  for (i = 0; i < SCENE3D_TREE_VARIANTS; i++) {
    scene3dMeshFree(&scratch.tree[i]);
    scene3dMeshFree(&scratch.treeFar[i]);
    scene3dMeshFree(&scratch.treeEdge[i]);
    scene3dMeshFree(&scratch.treeTop[i]);
  }
  scene3dMeshFree(&scratch.mine);
  scene3dMeshFree(&scratch.one);
  free(kept);
  free(keptPlain);
  gBuildDims = true;
  gBuildItems = NULL;
  useColours(NULL);
  return ok;
}

void scene3dGroundMarkSquare(uint8_t dirty[SCENE3D_CHUNK_COUNT], int mx,
                             int my) {
  int cx, cy, x0, x1, y0, y1;

  if (!inMap(mx, my)) return;
  /* The chunks holding the squares within four of it: side faces and corner
     heights read the squares next door, and the fade between live and
     remembered ground reaches SOFT_TINT_SQUARES. */
  x0 = (mx > SOFT_TINT_SQUARES ? mx - SOFT_TINT_SQUARES : 0) /
       SCENE3D_CHUNK_SQUARES;
  x1 = (mx < MAP_ARRAY_SIZE - SOFT_TINT_SQUARES ? mx + SOFT_TINT_SQUARES
                                                : MAP_ARRAY_SIZE - 1) /
       SCENE3D_CHUNK_SQUARES;
  y0 = (my > SOFT_TINT_SQUARES ? my - SOFT_TINT_SQUARES : 0) /
       SCENE3D_CHUNK_SQUARES;
  y1 = (my < MAP_ARRAY_SIZE - SOFT_TINT_SQUARES ? my + SOFT_TINT_SQUARES
                                                : MAP_ARRAY_SIZE - 1) /
       SCENE3D_CHUNK_SQUARES;
  for (cy = y0; cy <= y1; cy++) {
    for (cx = x0; cx <= x1; cx++) {
      dirty[SCENE3D_CHUNK_INDEX(cx, cy)] = 1;
    }
  }
}

void scene3dGroundMarkRect(uint8_t dirty[SCENE3D_CHUNK_COUNT], int x0,
                           int y0, int x1, int y1) {
  int cx, cy, cx0, cx1, cy0, cy1;

  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > MAP_ARRAY_SIZE - 1) x1 = MAP_ARRAY_SIZE - 1;
  if (y1 > MAP_ARRAY_SIZE - 1) y1 = MAP_ARRAY_SIZE - 1;
  if (x1 < x0 || y1 < y0) return;
  /* What scene3dGroundMarkSquare marks grows with the square, so the
     rectangle's chunks run from its first square's to its last's. */
  cx0 = (x0 > SOFT_TINT_SQUARES ? x0 - SOFT_TINT_SQUARES : 0) /
        SCENE3D_CHUNK_SQUARES;
  cx1 = (x1 < MAP_ARRAY_SIZE - SOFT_TINT_SQUARES ? x1 + SOFT_TINT_SQUARES
                                                 : MAP_ARRAY_SIZE - 1) /
        SCENE3D_CHUNK_SQUARES;
  cy0 = (y0 > SOFT_TINT_SQUARES ? y0 - SOFT_TINT_SQUARES : 0) /
        SCENE3D_CHUNK_SQUARES;
  cy1 = (y1 < MAP_ARRAY_SIZE - SOFT_TINT_SQUARES ? y1 + SOFT_TINT_SQUARES
                                                 : MAP_ARRAY_SIZE - 1) /
        SCENE3D_CHUNK_SQUARES;
  for (cy = cy0; cy <= cy1; cy++) {
    for (cx = cx0; cx <= cx1; cx++) {
      dirty[SCENE3D_CHUNK_INDEX(cx, cy)] = 1;
    }
  }
}

const uint8_t *scene3dGroundTops(void) {
  return gHaveLast ? gLast.tops : NULL;
}

const uint8_t *scene3dGroundTopsIn(const Scene3dGroundSeen *seen) {
  if (seen == NULL) return scene3dGroundTops();
  return seen->synced ? seen->tops : NULL;
}

uint8_t scene3dGroundTopOfTile(uint8_t tile) {
  switch (scene3dGroundKindOfTile(tile)) {
    case SCENE3D_GROUND_BUILDING:
      return (uint8_t)(SCENE3D_WALL_HEIGHT / SCENE3D_HEIGHT_STEP + 0.5f);
    case SCENE3D_GROUND_HALF_BUILDING:
      return (uint8_t)(SCENE3D_HALF_WALL_HEIGHT / SCENE3D_HEIGHT_STEP + 0.5f);
    default:
      return 0;
  }
}

void scene3dGroundSeenReset(Scene3dGroundSeen *seen) {
  memset(seen->tile, OVERVIEW_UNSEEN, sizeof(seen->tile));
  memset(seen->under, OVERVIEW_UNSEEN, sizeof(seen->under));
  memset(seen->look, 0, sizeof(seen->look));
  memset(seen->tops, 0, sizeof(seen->tops));
  seen->synced = 0;
  /* The style its chunks were built in last stays: its view goes on reading
     heights in it until it builds a chunk, where with none it would read
     them in whatever style the process built last, another view's perhaps.
     A record that was never zeroed may hold anything here; what is no style
     is cleared. */
  if (seen->style != SEEN_STYLE_OF(SCENE3D_GROUND_STYLE_TILES) &&
      seen->style != SEEN_STYLE_OF(SCENE3D_GROUND_STYLE_PAINTED)) {
    seen->style = 0;
  }
  seen->detail = 0;
  /* Kept, as the style is: it is the view's for as long as the view lasts.
     Anything but a yes is a no. */
  if (seen->litByDrawer != 1) seen->litByDrawer = 0;
  /* The colours of pillboxes and bases stay too: they are the host's, given
     again only when they change. */
  if (seen->itemColourCount > SCENE3D_GROUND_ITEM_COLOURS) {
    seen->itemColourCount = 0;
  }
  /* And so do the ground's colours. Anything but a yes is the built-in set. */
  if (seen->haveColours != 1) seen->haveColours = 0;
  /* The process's copy goes with the record it is a copy of. A reset of any
     other record leaves it alone. */
  if (gLastOf == seen || gLastOf == NULL) {
    gHaveLast = false;
    gLastOf = NULL;
  }
}

int scene3dGroundSync(Scene3dGroundSeen *seen, const OverviewMap *om,
                      uint8_t dirty[SCENE3D_CHUNK_COUNT]) {
  int changed = 0;
  int x, y;

  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      uint8_t tile = om->tile[x][y];
      uint8_t flags = om->flags[x][y];
      /* The ground under a pillbox, which is the only square it means
         anything on. */
      uint8_t under = scene3dGroundPillOfTile(tile, NULL, NULL)
                          ? om->under[x][y]
                          : OVERVIEW_UNSEEN;
      uint8_t look = 0;
      if (tile != OVERVIEW_UNSEEN) {
        if (!seen->litByDrawer && scene3dGroundIsRemembered(flags)) {
          look |= LOOK_REMEMBERED;
        }
        if (flags & OVERVIEW_F_MINE) look |= LOOK_MINE;
      }
      if (!seen->synced || seen->tile[x][y] != tile) {
        seen->tops[x * MAP_ARRAY_SIZE + y] = scene3dGroundTopOfTile(tile);
      }
      if (seen->tile[x][y] == tile && seen->look[x][y] == look &&
          seen->under[x][y] == under) {
        continue;
      }
      seen->tile[x][y] = tile;
      seen->look[x][y] = look;
      seen->under[x][y] = under;
      scene3dGroundMarkSquare(dirty, x, y);
      changed++;
    }
  }
  seen->synced = 1;
  /* What a call with no record reads is this record from now on: all of it,
     so that two views of different maps never leave a mixture of the two. */
  if (changed > 0 || gLastOf != seen || !gHaveLast) {
    memcpy(&gLast, seen, sizeof(gLast));
    gLastOf = seen;
    gHaveLast = true;
  }
  return changed;
}

/* Whether list holds an entry for (mx, my) with this colour. */
static bool hasItemColour(const Scene3dGroundItemColour *list, int count,
                          const Scene3dGroundItemColour *c) {
  int i;
  for (i = 0; i < count; i++) {
    if (list[i].mx == c->mx && list[i].my == c->my &&
        memcmp(list[i].rgba, c->rgba, 4) == 0) {
      return true;
    }
  }
  return false;
}

int scene3dGroundSeenSetItemColours(Scene3dGroundSeen *seen,
                                    const Scene3dGroundItemColour *items,
                                    int count,
                                    uint8_t dirty[SCENE3D_CHUNK_COUNT]) {
  const Scene3dGroundItemColour *was = seen->itemColour;
  int wasCount = seen->itemColourCount;
  int changed = 0;
  int i;

  if (items == NULL || count < 0) count = 0;
  if (count > SCENE3D_GROUND_ITEM_COLOURS) count = SCENE3D_GROUND_ITEM_COLOURS;
  /* A square whose colour went, or came, or is another: only the chunk it is
     in holds its model. */
  for (i = 0; i < wasCount; i++) {
    if (!hasItemColour(items, count, &was[i])) {
      dirty[SCENE3D_CHUNK_INDEX(was[i].mx / SCENE3D_CHUNK_SQUARES,
                                was[i].my / SCENE3D_CHUNK_SQUARES)] = 1;
      changed++;
    }
  }
  for (i = 0; i < count; i++) {
    if (!hasItemColour(was, wasCount, &items[i])) {
      dirty[SCENE3D_CHUNK_INDEX(items[i].mx / SCENE3D_CHUNK_SQUARES,
                                items[i].my / SCENE3D_CHUNK_SQUARES)] = 1;
      changed++;
    }
  }
  if (changed > 0) {
    if (count > 0) {
      memcpy(seen->itemColour, items, sizeof(*items) * (size_t)count);
    }
    seen->itemColourCount = (uint8_t)count;
  }
  return changed;
}
