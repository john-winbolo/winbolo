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
 *  Roads, bridges, water, buildings (laid out by the
 *  skin's rules, and built of the skin's pieces where it
 *  gives them: scene3d_pieces.h) and what stands on a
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
 *  (scene3dGroundSetModels).
 *
 *  Kept for each thread: for a caller that names no record, a copy of
 *  the record synced last on it and the style built last on it; and what the chunk being built goes by (its colours,
 *  surfaces, quality, shores, dimming and models; GroundBuild, and the
 *  height of the building being built), so that chunks can
 *  be built on several threads at once. A builder (Scene3dGroundBuilder,
 *  at the end of the file) builds them on threads of its own, each from a
 *  copy of the map and of what its record says.
 *********************************************************/

#include "scene3d_ground.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_cpuinfo.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>

#include "global.h"
#include "tilenum.h"

#include "scene3d_camera.h"
#include "scene3d_chimney.h"
#include "scene3d_flood.h"
#include "scene3d_gltf.h"
#include "scene3d_look.h"
#include "scene3d_mesh.h"
#include "scene3d_models.h"
#include "scene3d_palette.h"
#include "scene3d_swell.h"

#define PI_F 3.14159265359f

/* What is kept for the chunk being built is kept for each thread. */
#if defined(_MSC_VER)
#define GROUND_THREAD __declspec(thread)
#else
#define GROUND_THREAD _Thread_local
#endif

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
/* A base nobody holds: the yellow the classic tiles draw one in. Grey would
 * be lost on a road and on its own pad. */
static const uint8_t kNeutral[4] = { 236, 200, 56, 255 };

/* The models a chunk places many times, built once for each build. */
typedef struct GroundScratch {
  Scene3dMesh tree[SCENE3D_TREE_SLOTS];
  Scene3dMesh treeFar[SCENE3D_TREE_SLOTS];
  Scene3dMesh treeEdge[SCENE3D_TREE_SLOTS]; /* treeFar on a trunk */
  Scene3dMesh treeTop[SCENE3D_TREE_SLOTS];
  bool        haveTree[SCENE3D_TREE_SLOTS];
  unsigned    treeImage[SCENE3D_TREE_SLOTS]; /* the image each variant's
                                                   forms are drawn with, or
                                                   0 */
  signed char ownTree[SCENE3D_TREE_SLOTS]; /* in the miniature look, 1 where
                                                 the variant is the built-in
                                                 tree and the miniature look's
                                                 own trees stand in its place,
                                                 -1 where a skin gives it, 0 not
                                                 yet known */
  bool        firForms[SCENE3D_TREE_SLOTS]; /* a built-in variant's forms
                                               made the miniature look's fir
                                               (firFill) */

  Scene3dMesh mine;
  bool        haveMine;
  unsigned    mineImage; /* the image the mine is drawn with, or 0 */
  /* The mine split in two: the sign lying flat on the ground under it (the
     yellow cross), laid over the ground's own triangles, and the rest. */
  Scene3dMesh mineSign;
  Scene3dMesh mineRest;
  /* The map being built, whose mines' signs loose pieces keep off
     (overMineSign). */
  const OverviewMap *signs;
  Scene3dMesh one; /* a pillbox, base or boat, rebuilt for each */
  /* A skin's building piece, rebuilt for each, and the same read for its
     shades and rims (SCENE3D_GLTF_PIECE_REF). */
  Scene3dMesh piece;
  Scene3dMesh pieceRef;
  /* Where each of a piece's vertices went, UINT32_MAX for one left out. */
  uint32_t   *pieceMap;
  uint32_t    pieceMapCap;
  /* A skin's ground cover pieces, each kind's variants read once for each
     build, the same read for their shades, how tall each stands, and
     whether it is read: 0 not yet, 1 read, 2 the builder's copies lack it
     for now, -1 the builder builds nothing for it. */
  Scene3dMesh cover[SCENE3D_COVERS][SCENE3D_PIECE_VARIANTS];
  Scene3dMesh coverRef[SCENE3D_COVERS][SCENE3D_PIECE_VARIANTS];
  float       coverTop[SCENE3D_COVERS][SCENE3D_PIECE_VARIANTS];
  signed char coverRead[SCENE3D_COVERS][SCENE3D_PIECE_VARIANTS];
  /* White water round the miniature look's rocks in the water, and a skin's
     dots on the deep sea (addSeaDots), put in the chunk's mesh after all of
     its water, so that no water is drawn over them. */
  Scene3dMesh shoreFoam;
  bool        detail; /* the small things on the ground are built */
  bool        marsh;  /* swamps' reeds stand thick along water and thin
                         inside, and sway in the plain look too (ambient
                         life on: scene3dGroundSeenSetMarsh) */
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
  if (tile >= CRATER_SINGLE && tile <= CRATER_MIDDLE) return SCENE3D_GROUND_CRATER;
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

bool scene3dGroundPillColour(uint8_t tile, uint8_t rgba[4]) {
  bool friendly = false;
  if (!scene3dGroundPillOfTile(tile, NULL, &friendly)) return false;
  if (rgba != NULL) memcpy(rgba, friendly ? kFriendly : kHostile, 4);
  return true;
}

bool scene3dGroundIsRemembered(uint8_t flags) {
  return (flags & OVERVIEW_F_LIVE) == 0 || (flags & OVERVIEW_F_HIDDEN) != 0;
}

typedef struct GroundModels GroundModels;
typedef struct GroundJob GroundJob;

/* What one chunk is built by, beside the map: the pillboxes' and bases'
 * colours and who builds the models on its squares, from its record or the
 * process. With models set, those models come from the builder's copies
 * (GroundModels) rather than from fn: built with fn where one is missing when
 * fill is set, and otherwise noted in job as wanted. */
typedef struct GroundBuild {
  const Scene3dGroundItemColour *itemColour;
  int                            itemColourCount;
  Scene3dGroundModelFn           fn;
  void                          *ctx;
  GroundModels                  *models;
  bool                           fill;
  GroundJob                     *job;
  /* The craters filling with water the chunk is built round
     (Scene3dGroundSeen.flood). */
  const uint8_t                (*flood)[2];
  int                            floodCount;
  /* The squares the view saw fill with water that still have a crater
     beside them (Scene3dGroundSeen.fresh). */
  const uint8_t                (*fresh)[2];
  int                            freshCount;
  /* What each square of flood had on it before it changed, its tile, or
     NULL for a crater (Scene3dGroundSeen.floodWas); and the group each is
     in (floodGroupOf), worked out once for the build. */
  const uint8_t                 *floodWas;
  uint8_t                        floodGroup[SCENE3D_GROUND_FLOODS];
} GroundBuild;

/* Whether the chunk being built dims its remembered squares itself. False
 * while a chunk is built for a view whose drawer does it
 * (scene3dGroundSeenSetLitByDrawer): every square is then built as live. */
static GROUND_THREAD bool gBuildDims = true;

/* Whether a square is built dimmed. */
static bool builtDimmed(uint8_t flags) {
  return gBuildDims && scene3dGroundIsRemembered(flags);
}

/* What the chunk being built is built by; NULL outside a build. */
static GROUND_THREAD const GroundBuild *gBuild = NULL;

/* The colours given for the pillboxes and bases of chunks built with no
 * record: scene3dGroundSetItemColours. */
static Scene3dGroundItemColour gProcessItems[SCENE3D_GROUND_ITEM_COLOURS];
static int gProcessItemCount = 0;

/* The craters filling with water that chunks built with no record are built
 * round: scene3dGroundSetFloods. */
static uint8_t gProcessFlood[SCENE3D_GROUND_FLOODS][2];
static int gProcessFloodCount = 0;
/* The same for the squares seen filling: scene3dGroundSetFresh. */
static uint8_t gProcessFresh[SCENE3D_GROUND_FRESH][2];
static int gProcessFreshCount = 0;
/* And what each square of gProcessFlood had on it before:
   scene3dGroundSetFloodsWere. */
static uint8_t gProcessFloodWas[SCENE3D_GROUND_FLOODS];
static bool gProcessFloodWasSet = false;

bool scene3dGroundSetItemColours(const Scene3dGroundItemColour *items,
                                 int count) {
  if (items == NULL || count < 0) count = 0;
  if (count > SCENE3D_GROUND_ITEM_COLOURS) count = SCENE3D_GROUND_ITEM_COLOURS;
  if (count == gProcessItemCount &&
      (count == 0 ||
       memcmp(items, gProcessItems, sizeof(*items) * (size_t)count) == 0)) {
    return false;
  }
  if (count > 0) memcpy(gProcessItems, items, sizeof(*items) * (size_t)count);
  gProcessItemCount = count;
  return true;
}

int scene3dGroundItemColoursIn(const Scene3dGroundSeen *seen,
                               const Scene3dGroundItemColour **items) {
  if (seen == NULL) {
    *items = gProcessItems;
    return gProcessItemCount;
  }
  *items = seen->itemColour;
  return seen->itemColourCount;
}

bool scene3dGroundItemColourIn(const Scene3dGroundSeen *seen, int mx, int my,
                               uint8_t rgba[4]) {
  const Scene3dGroundItemColour *list;
  int i, count = scene3dGroundItemColoursIn(seen, &list);
  for (i = 0; i < count; i++) {
    const Scene3dGroundItemColour *c = &list[i];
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
  int i;
  for (i = 0; gBuild != NULL && i < gBuild->itemColourCount; i++) {
    const Scene3dGroundItemColour *c = &gBuild->itemColour[i];
    if (c->mx == mx && c->my == my) {
      memcpy(keep, c->rgba, 4);
      return keep;
    }
  }
  return own;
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

/* What callModel found. */
#define MODEL_FAILED 0 /* the model builder built nothing */
#define MODEL_BUILT  1
#define MODEL_WANTED 2 /* the builder's copies lack it: noted for the job */

static int callModel(Scene3dMesh *out, int kind, int param,
                     const uint8_t *colour, unsigned *image);

/* Builds a model that stands on a square of the chunk being built, through
 * the builder its record names, or the process's for a chunk with none.
 * image as Scene3dGroundModelFn has it; the built-in models have none. A
 * model a builder's job lacks is left out, and the job built again. */
static bool buildItemModel(Scene3dMesh *out, Scene3dModelKind kind, int param,
                           const uint8_t colour[4], unsigned *image) {
  int got;
  if (image != NULL) *image = 0;
  if (gBuild->fn == NULL) return scene3dModelBuild(out, kind, param, colour);
  got = callModel(out, (int)kind, param, colour, image);
  if (got == MODEL_WANTED) {
    scene3dMeshClear(out);
    if (image != NULL) *image = 0;
    return true;
  }
  return got == MODEL_BUILT;
}

void scene3dGroundImagesInit(Scene3dGroundImages *images) {
  int i;
  if (images == NULL) return;
  images->count = 0;
  images->smokeCount = 0;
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
  images->smokeCount = 0;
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

/* The miniature look's palette the chunk being built is built with: its
 * record's, or the process's for a chunk built with no record and for
 * models built outside a chunk (scene3dGroundSetPalette). PALC is one of its
 * colours by number (SCENE3D_PALI_*), an Rgb; PALRGB the same as an
 * initialiser, by name. */
static GROUND_THREAD const Scene3dPalette *gPalette = &kScene3dPaletteBuiltIn;
static Scene3dPalette gProcessPalette;
static bool gHaveProcessPalette = false;
#define PALC(i) (gPalette->colour[i])
#define PALRGB(key)                                \
  {                                                \
    gPalette->colour[SCENE3D_PALI_##key][0],       \
    gPalette->colour[SCENE3D_PALI_##key][1],       \
    gPalette->colour[SCENE3D_PALI_##key][2]        \
  }

/* No padding: every byte of the colours is a named field, so that two of
 * them compare by their bytes. */
BOLO_STATIC_ASSERT(offsetof(Scene3dGroundColours, seaBedDepth) ==
                       offsetof(Scene3dGroundColours, spare) + 2,
                   ground_colours_no_pad_before_numbers);
BOLO_STATIC_ASSERT(sizeof(Scene3dGroundColours) ==
                       offsetof(Scene3dGroundColours, riverBankSlope) +
                           sizeof(float),
                   ground_colours_no_pad_at_end);

/* The built-in colours. */
static const Scene3dGroundColours kBuiltIn = {
  /* grass */ { SCENE3D_PAL_BASE_GRASS },
  /* swamp */ { SCENE3D_PAL_BASE_SWAMP },
  /* rubble */ { SCENE3D_PAL_BASE_RUBBLE },
  /* crater */ { SCENE3D_PAL_BASE_CRATER },
  /* craterFloor */ { SCENE3D_PAL_BASE_CRATER_FLOOR },
  /* craterRim */ { SCENE3D_PAL_BASE_CRATER_RIM },
  /* road */ { SCENE3D_PAL_BASE_ROAD },
  /* roadLines */ { SCENE3D_PAL_BASE_ROAD_LINES },
  /* paving */ { SCENE3D_PAL_BASE_PAVING },
  /* kerb */ { SCENE3D_PAL_BASE_KERB },
  /* basePad */ { SCENE3D_PAL_BASE_BASE_PAD },
  /* forestFloor */ { SCENE3D_PAL_BASE_FOREST_FLOOR },
  /* forestShade */ { SCENE3D_PAL_BASE_FOREST_SHADE },
  /* rock */ { SCENE3D_PAL_BASE_ROCK },
  /* rockFoot */ { SCENE3D_PAL_BASE_ROCK_FOOT },
  /* earth */ { SCENE3D_PAL_BASE_EARTH },
  /* river */ { SCENE3D_PAL_BASE_RIVER },
  /* deepSea */ { SCENE3D_PAL_BASE_DEEP_SEA },
  /* shore */ { SCENE3D_PAL_BASE_SHORE },
  /* riverBed */ { SCENE3D_PAL_BASE_RIVER_BED },
  /* seaBed */ { SCENE3D_PAL_BASE_SEA_BED },
  /* seaDots */ { SCENE3D_PAL_BASE_DEEP_SEA },
  /* wall */ { SCENE3D_PAL_BASE_WALL },
  /* wallFoot */ { SCENE3D_PAL_BASE_WALL_FOOT },
  /* wallTop */ { SCENE3D_PAL_BASE_WALL_TOP },
  /* roof */ { SCENE3D_PAL_BASE_ROOF },
  /* halfWall */ { SCENE3D_PAL_BASE_HALF_WALL },
  /* halfWallTop */ { SCENE3D_PAL_BASE_HALF_WALL_TOP },
  /* bridgeEdge */ { SCENE3D_PAL_BASE_BRIDGE_EDGE },
  /* bridgeRail */ { SCENE3D_PAL_BASE_BRIDGE_RAIL },
  /* bridgePier */ { SCENE3D_PAL_BASE_BRIDGE_PIER },
  /* unseen */ { SCENE3D_PAL_BASE_UNSEEN },
  /* remembered */   { SCENE3D_REMEMBERED_R, SCENE3D_REMEMBERED_G,
                       SCENE3D_REMEMBERED_B },
  /* roadTile .. seaBedMark */ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  /* shoreTile */ 0,
  /* spare */ { 0, 0 },
  /* seaBedDepth, riverBedDepth, seaDrop, riverBankSlope */
  0.0f, 0.0f, 0.0f, 0.0f
};

void scene3dGroundColoursBuiltIn(Scene3dGroundColours *out) {
  /* Copied byte for byte: looks compare by their bytes (scene3dLookSame). */
  if (out != NULL) memcpy(out, &kBuiltIn, sizeof *out);
}

/* The colours of the chunk being built: its record's, or the process's for
 * a chunk built with no record. */
static GROUND_THREAD const Scene3dGroundColours *gColours = &kBuiltIn;
/* The process's own, for chunks built with no record. */
static Scene3dGroundColours gProcessColours;
static bool gHaveProcessColours = false;
/* Remembered ground's tint with an alpha, for the chunk being built, and the
 * channel of it that falls furthest, which says how far remembered a tinted
 * colour is (rememberedGrey). */
static GROUND_THREAD uint8_t gRemembered[4] = {
  SCENE3D_REMEMBERED_R, SCENE3D_REMEMBERED_G, SCENE3D_REMEMBERED_B, 255
};
static GROUND_THREAD int gRememberedKey = 0;

void scene3dGroundSetPalette(const Scene3dPalette *palette) {
  gHaveProcessPalette = palette != NULL;
  if (palette != NULL) gProcessPalette = *palette;
}

bool scene3dGroundSeenSetPalette(Scene3dGroundSeen *seen,
                                 const Scene3dPalette *palette) {
  const Scene3dPalette *was;
  const Scene3dPalette *now;
  if (seen == NULL) return false;
  was = seen->havePalette == 1 ? &seen->palette : &kScene3dPaletteBuiltIn;
  now = palette != NULL ? palette : &kScene3dPaletteBuiltIn;
  if (memcmp(was, now, sizeof(*now)) == 0) return false;
  if (palette != NULL) {
    seen->palette = *palette;
    seen->havePalette = 1;
  } else {
    seen->havePalette = 0;
  }
  return true;
}

/* The palette a chunk is built with: the record's, or the process's for
 * none. */
static const Scene3dPalette *paletteOf(const Scene3dGroundSeen *seen) {
  if (seen != NULL) {
    return seen->havePalette == 1 ? &seen->palette : &kScene3dPaletteBuiltIn;
  }
  return gHaveProcessPalette ? &gProcessPalette : &kScene3dPaletteBuiltIn;
}

/* The rules the buildings of the chunk being built are laid out by, as the
 * palette is: its record's, or the process's for a chunk built with no
 * record. */
static GROUND_THREAD const Scene3dBuildings *gLayout =
    &kScene3dBuildingsBuiltIn;
static Scene3dBuildings gProcessLayout;
static bool gHaveProcessLayout = false;

void scene3dGroundSetBuildings(const Scene3dBuildings *buildings) {
  gHaveProcessLayout = buildings != NULL;
  if (buildings != NULL) gProcessLayout = *buildings;
}

bool scene3dGroundSeenSetBuildings(Scene3dGroundSeen *seen,
                                   const Scene3dBuildings *buildings) {
  const Scene3dBuildings *was;
  const Scene3dBuildings *now;
  if (seen == NULL) return false;
  was = seen->haveBuildings == 1 ? &seen->buildings : &kScene3dBuildingsBuiltIn;
  now = buildings != NULL ? buildings : &kScene3dBuildingsBuiltIn;
  if (memcmp(was, now, sizeof(*now)) == 0) return false;
  if (buildings != NULL) {
    seen->buildings = *buildings;
    seen->haveBuildings = 1;
  } else {
    seen->haveBuildings = 0;
  }
  return true;
}

static const Scene3dBuildings *layoutOf(const Scene3dGroundSeen *seen) {
  if (seen != NULL) {
    return seen->haveBuildings == 1 ? &seen->buildings
                                    : &kScene3dBuildingsBuiltIn;
  }
  return gHaveProcessLayout ? &gProcessLayout : &kScene3dBuildingsBuiltIn;
}

/* How the ground cover of the chunk being built grows, as the layout is. */
static GROUND_THREAD const Scene3dCover *gCover = &kScene3dCoverBuiltIn;
static Scene3dCover gProcessCover;
static bool gHaveProcessCover = false;

void scene3dGroundSetCover(const Scene3dCover *cover) {
  gHaveProcessCover = cover != NULL;
  if (cover != NULL) gProcessCover = *cover;
}

bool scene3dGroundSeenSetCover(Scene3dGroundSeen *seen,
                               const Scene3dCover *cover) {
  const Scene3dCover *was;
  const Scene3dCover *now;
  if (seen == NULL) return false;
  was = seen->haveCover == 1 ? &seen->cover : &kScene3dCoverBuiltIn;
  now = cover != NULL ? cover : &kScene3dCoverBuiltIn;
  if (memcmp(was, now, sizeof(*now)) == 0) return false;
  if (cover != NULL) {
    seen->cover = *cover;
    seen->haveCover = 1;
  } else {
    seen->haveCover = 0;
  }
  return true;
}

/* Which built-in trees the chunk being built has (SCENE3D_TREES_*), and
 * whether they are firs; the process's for a chunk built with no record. */
static int gProcessTrees = SCENE3D_TREES_OWN;
static GROUND_THREAD bool gFirs = false;
/* How many kinds of tree the chunk being built picks between
 * (SCENE3D_TREE_VARIANTS to SCENE3D_TREE_SLOTS), and the process's. */
static int gProcessTreeSlots = SCENE3D_TREE_VARIANTS;
static GROUND_THREAD int gTreeSlots = SCENE3D_TREE_VARIANTS;

/* A count of kinds of tree held to its range, without SCENE3D_TREE_SINGLE
 * or SCENE3D_TREE_BY_TILE. */
static int treeCountOf(int slots) {
  slots &= ~(SCENE3D_TREE_SINGLE | SCENE3D_TREE_BY_TILE);
  return slots < SCENE3D_TREE_VARIANTS ? SCENE3D_TREE_VARIANTS
         : slots > SCENE3D_TREE_SLOTS  ? SCENE3D_TREE_SLOTS
                                       : slots;
}

/* The same, keeping SCENE3D_TREE_SINGLE and SCENE3D_TREE_BY_TILE where
 * they are given. */
static int treeSlotsOf(int slots) {
  return treeCountOf(slots) |
         (slots & (SCENE3D_TREE_SINGLE | SCENE3D_TREE_BY_TILE));
}

unsigned scene3dGroundTreeOfTile(uint8_t tile, int count) {
  unsigned v = tile >= FOREST_SINGLE && tile <= FOREST_RIGHT
                   ? (unsigned)(tile - FOREST_SINGLE) + 1u
                   : 0u;
  return (int)v < count ? v : 0u;
}

static int treesOf(int trees) {
  return trees >= SCENE3D_TREES_OWN && trees <= SCENE3D_TREES_FIRS
             ? trees
             : SCENE3D_TREES_OWN;
}

void scene3dGroundSetTrees(int trees, int slots) {
  gProcessTrees = treesOf(trees);
  gProcessTreeSlots = treeSlotsOf(slots);
}

bool scene3dGroundSeenSetTrees(Scene3dGroundSeen *seen, int trees, int slots) {
  uint8_t now = (uint8_t)treesOf(trees);
  uint8_t count = (uint8_t)treeSlotsOf(slots);
  if (seen == NULL) return false;
  if (seen->trees == now && treeSlotsOf(seen->treeSlots) == count) {
    return false;
  }
  seen->trees = now;
  seen->treeSlots = count;
  return true;
}

static const Scene3dCover *coverOf(const Scene3dGroundSeen *seen) {
  if (seen != NULL) {
    return seen->haveCover == 1 ? &seen->cover : &kScene3dCoverBuiltIn;
  }
  return gHaveProcessCover ? &gProcessCover : &kScene3dCoverBuiltIn;
}

/* The building pieces the chunk being built takes from its model builder:
 * its record's, or the process's for a chunk built with no record; NULL for
 * none, and for ground from a tile sheet. */
static GROUND_THREAD const Scene3dPieceSet *gPieces = NULL;
static Scene3dPieceSet gProcessPieces;

void scene3dGroundSetPieces(const Scene3dPieceSet *pieces) {
  if (pieces != NULL) {
    gProcessPieces = *pieces;
  } else {
    memset(&gProcessPieces, 0, sizeof(gProcessPieces));
  }
}

bool scene3dGroundSeenSetPieces(Scene3dGroundSeen *seen,
                                const Scene3dPieceSet *pieces) {
  Scene3dPieceSet now;
  if (seen == NULL) return false;
  memset(&now, 0, sizeof(now));
  if (pieces != NULL) now = *pieces;
  if (memcmp(&seen->pieces, &now, sizeof(now)) == 0) return false;
  seen->pieces = now;
  return true;
}

static const Scene3dPieceSet *piecesOf(const Scene3dGroundSeen *seen) {
  const Scene3dPieceSet *set = seen != NULL ? &seen->pieces : &gProcessPieces;
  return scene3dPieceSetAny(set) ? set : NULL;
}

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
  { "bridge_pier", 1.0f },  { "road_solid", 1.0f }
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
static GROUND_THREAD uint32_t gSurfaces = 0;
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

/* Whether the chunk being built is built for the miniature look: its record's
 * choice, or the process's for a chunk built with no record. Painted ground
 * alone. */
static GROUND_THREAD bool gMiniature = false;
static bool gProcessMiniature = false;

/* Whether the chunk being built gives its shores the miniature look's beaches,
 * banks and rocks, and its water how far it lies from land: in the miniature
 * look where no skin gives the ground an image. gShoreMap is the map that
 * distance is read from. */
static GROUND_THREAD bool gShore = false;
/* The plain look's ground beside water says how far it stands over it too,
 * for the drawer's wet band: scene3dGroundSeenSetShoreBand. */
static GROUND_THREAD bool gShoreBand = false;
static GROUND_THREAD const OverviewMap *gShoreMap = NULL;

/* While a square round a crater filling with water is built, as it is now
 * or as it was (Craters filling with water in scene3d_ground.h): its
 * surface is drawn in full, in its sixteen pieces each cut along the
 * diagonal the ground as it is now (gFloodNow) gives it, so that the
 * square as it was and as it is now have the same points and triangles and
 * the drawer can move the one to the other. NULL at any other time. */
static GROUND_THREAD const OverviewMap *gFloodNow = NULL;
static GROUND_THREAD const uint8_t *gFloodNowHeights = NULL;
/* While gFloodNow is set, the chunk's room for the map as it was round a
 * crater filling with water and the group it was last made for
 * (floodWasMap), shared by everything that square's build reads it for;
 * NULL when there is none. */
static GROUND_THREAD OverviewMap *gFloodWas = NULL;
static GROUND_THREAD int *gFloodWasMade = NULL;
/* The triangles of the surface of the square built last on this thread by
 * the painted ground's builder (buildSquareSoftOwn), as indices into its
 * mesh: the ground itself, without anything standing on it. */
static GROUND_THREAD uint32_t gSurfaceFrom = 0, gSurfaceTo = 0;

void scene3dGroundSetMiniature(bool on) { gProcessMiniature = on; }

/* Whether chunks built with no record build swamps as marsh: see
 * scene3dGroundSeenSetMarsh. */
static bool gProcessMarsh = false;

void scene3dGroundSetMarsh(bool on) { gProcessMarsh = on; }

/* Whether chunks built with no record say how far ground beside water
 * stands over it: see scene3dGroundSeenSetShoreBand. */
static bool gProcessShoreBand = false;

void scene3dGroundSetShoreBand(bool on) { gProcessShoreBand = on; }

bool scene3dGroundSeenSetShoreBand(Scene3dGroundSeen *seen, bool on) {
  uint8_t flag = (uint8_t)(on ? 1 : 0);
  if (seen == NULL || seen->shoreBand == flag) return false;
  seen->shoreBand = flag;
  return true;
}

bool scene3dGroundSeenSetMiniature(Scene3dGroundSeen *seen, bool on) {
  uint8_t flag = (uint8_t)(on ? 1 : 0);
  if (seen == NULL || seen->miniature == flag) return false;
  seen->miniature = flag;
  return true;
}

bool scene3dGroundSeenSetMarsh(Scene3dGroundSeen *seen, bool on) {
  uint8_t flag = (uint8_t)(on ? 1 : 0);
  if (seen == NULL || seen->marsh == flag) return false;
  seen->marsh = flag;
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

/* The colours and surfaces a chunk is built with: the record's, or the
 * process's for none. */
static const Scene3dGroundColours *coloursOf(const Scene3dGroundSeen *seen) {
  if (seen != NULL) return seen->haveColours == 1 ? &seen->colours : &kBuiltIn;
  return gHaveProcessColours ? &gProcessColours : &kBuiltIn;
}

static uint32_t surfacesOf(const Scene3dGroundSeen *seen) {
  return seen != NULL ? seen->surfaces & SURFACES_ALL : gProcessSurfaces;
}

/* Makes the colours and surfaces of a chunk about to be built these, or the
 * process's for NULL colours. */
static void useColours(const Scene3dGroundColours *colours, uint32_t surfaces) {
  int c;
  if (colours == NULL) {
    colours = coloursOf(NULL);
    surfaces = surfacesOf(NULL);
  }
  gColours = colours;
  gSurfaces = surfaces;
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
      return SCENE3D_SEA_LEVEL - gColours->seaDrop;
    case SCENE3D_GROUND_BRIDGE:
      return painted ? SCENE3D_RIVER_LEVEL : 0.0f;
    default:
      return 0.0f;
  }
}

/* How far under its surface painted water's bed lies. */
static float depthOfKind(Scene3dGroundKind kind) {
  if (kind != SCENE3D_GROUND_DEEP_SEA) {
    return gColours->riverBedDepth > 0.0f ? gColours->riverBedDepth
                                          : SCENE3D_RIVER_DEPTH;
  }
  if (gColours->seaBedDepth > 0.0f) return gColours->seaBedDepth;
  return gColours->waterTile != 0 ? SCENE3D_SEA_TILE_DEPTH
                                  : SCENE3D_SEA_DEPTH;
}

/* WaterTile On: whether two squares lie on either side of a shore, water
 * and land, which then lend each other no colour or image: each keeps its
 * own to the edge between them, as the 2D tiles do. Never with it Off. */
static bool waterApart(Scene3dGroundKind a, Scene3dGroundKind b) {
  if (gColours->waterTile == 0) return false;
  if (a == SCENE3D_GROUND_UNSEEN || b == SCENE3D_GROUND_UNSEEN) return false;
  return isWater(a) != isWater(b);
}

/* With a SeaDrop: whether a boat lies on the deep sea, its water then at
 * the deep sea's level, as more of the squares beside it are deep sea than
 * river. kinds holds the four beside it, UNSEEN off the map. */
static bool boatOnDeepSea(const Scene3dGroundKind kinds[4]) {
  int sea = 0, river = 0, i;
  for (i = 0; i < 4; i++) {
    if (kinds[i] == SCENE3D_GROUND_DEEP_SEA) sea++;
    if (kinds[i] == SCENE3D_GROUND_RIVER || kinds[i] == SCENE3D_GROUND_BOAT) {
      river++;
    }
  }
  return sea > river;
}

bool scene3dGroundBoatOnDeepSea(const OverviewMap *om, int mx, int my) {
  static const int side[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
  Scene3dGroundKind kinds[4];
  int i;
  for (i = 0; i < 4; i++) {
    int x = mx + side[i][0], y = my + side[i][1];
    kinds[i] = om != NULL && inMap(x, y) ? groundKindAt(om, x, y)
                                         : SCENE3D_GROUND_UNSEEN;
  }
  return boatOnDeepSea(kinds);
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
  if (sq->kind == SCENE3D_GROUND_BOAT && gColours->seaDrop > 0.0f &&
      scene3dGroundBoatOnDeepSea(om, mx, my)) {
    level = levelOfKind(SCENE3D_GROUND_DEEP_SEA, painted);
  }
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
    int surface = blendSurfaceOf(waterApart(mine->kind, sq->kind) ? mine->kind
                                                                  : sq->kind);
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
      if (waterApart(mine->kind, next[kCornerShare[c][i]].kind)) continue;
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
  const Rgb kLip = PALRGB(CLIFF_LIP);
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

/* In the miniature look, with no skin's image for it, tells the drawer what
 * each vertex of a bridge's top from `first` on is, in its texture coordinates
 * as scene3d.frag.hlsl reads them (ultraGroundCode): the deck, which runs along
 * x or z or neither, or its kerb. The centre line is left as it is. */
static void ultraMarkDeck(Scene3dMesh *out, uint32_t first, bool roadX,
                          bool roadZ, const uint8_t asphaltCol[4],
                          const uint8_t kerbCol[4]) {
  /* SCENE3D_GROUND_BLEND_U and _V of no slots, and the own kind's step,
     U_OWN_STEP: 9 along x, 10 along z, 11 neither, 12 a kerb. */
  float deck = roadX ? 9.0f : roadZ ? 10.0f : 11.0f;
  uint32_t i;
  if (!gMiniature || surfaceHasImage(SCENE3D_SURFACE_BRIDGE_DECK)) return;
  for (i = first; i < out->vertCount; i++) {
    Scene3dVertex *v = &out->verts[i];
    float own;
    if (memcmp(v->rgba, asphaltCol, 4) == 0) {
      own = deck;
    } else if (memcmp(v->rgba, kerbCol, 4) == 0) {
      own = 12.0f;
    } else {
      continue;
    }
    v->uv[0] = -2.0f;
    v->uv[1] = 4096.0f * (own + 1.0f);
  }
}

#define DECK_EDGE  0.10f /* water left showing each side of a bridge */
#define DECK_THICK 0.06f
#define RAIL_HIGH  0.14f

#define RAIL_WIDE   0.05f

/* BridgePosts On: the 2D bridge tile's rail is a row of posts, each three
 * pixels deep from the square's edge and three or four along, grey with a
 * black middle, water between them in the two outer rows. The deck starts
 * at the third row (POST_DECK_EDGE). The posts stand at these pixels along
 * each railed side, as the tile has them. */
#define POST_PIXEL     (1.0f / 16.0f)
#define POST_DEEP      3
#define POST_DECK_EDGE (2.0f / 16.0f)
static const int kPostAlong[3][2] = { { 0, 3 }, { 6, 10 }, { 13, 16 } };

/* The square's rectangle (x0, z0, x1, z1) of pixels u0..u1 along a side and
 * d0..d1 in from it: side 0 north, 1 south, 2 east, 3 west, as next has
 * them. Along runs west to east on north and south, north to south on east
 * and west. */
static void postRect(int side, int u0, int u1, int d0, int d1, float r[4]) {
  float a = (float)u0 * POST_PIXEL, b = (float)u1 * POST_PIXEL;
  float c = (float)d0 * POST_PIXEL, d = (float)d1 * POST_PIXEL;
  switch (side) {
    case 0:  r[0] = a; r[1] = c; r[2] = b; r[3] = d; break;
    case 1:  r[0] = a; r[1] = 1.0f - d; r[2] = b; r[3] = 1.0f - c; break;
    case 2:  r[0] = 1.0f - d; r[1] = a; r[2] = 1.0f - c; r[3] = b; break;
    default: r[0] = c; r[1] = a; r[2] = d; r[3] = b; break;
  }
}

struct SoftCtx;
static float softHeightIn(const struct SoftCtx *ctx, int mx, int my, float fx,
                          float fz);

/* How far under the drawn bed a post goes, so that the bed's own triangles,
 * which run straight between the points it is worked out at, never leave a
 * gap under the post where they dip below the bed at the post's corners. */
#define POST_UNDER_BED 0.03f

/* One post of a bridge's rail (BridgePosts On), pixels u0..u1 along `side`
 * and POST_DEEP in from it: grey sides from the bed of the water under it,
 * at `bedY`, to RAIL_HIGH over the deck, and a grey top with a black
 * middle, as the 2D tile draws it. Its foot is in the bed, so it has no
 * bottom face. With a `ctx` the post goes to the bed as drawn under each of
 * its corners and its middle, whichever is lowest, and `bedY` is ignored. */
static bool addBridgePost(Scene3dMesh *out, const struct SoftCtx *ctx, int mx,
                          int my, int side, int u0, int u1, float deckY,
                          float bedY, const uint8_t greyCol[4],
                          const uint8_t blackCol[4]) {
  const int us[4] = { u0, u0 + 1, u1 - 1, u1 };
  const float top = deckY + RAIL_HIGH;
  float r[4], foot = bedY;
  bool ok;
  int i, j;
  postRect(side, u0, u1, 0, POST_DEEP, r);
  if (ctx != NULL) {
    const float fx[5] = { r[0], r[2], r[2], r[0], (r[0] + r[2]) * 0.5f };
    const float fz[5] = { r[1], r[1], r[3], r[3], (r[1] + r[3]) * 0.5f };
    foot = softHeightIn(ctx, mx, my, fx[4], fz[4]);
    for (i = 0; i < 4; i++) {
      float y = softHeightIn(ctx, mx, my, fx[i], fz[i]);
      if (y < foot) foot = y;
    }
  }
  foot -= POST_UNDER_BED;
  if (foot > deckY - DECK_THICK) foot = deckY - DECK_THICK;
  ok = addBoxIn(out, mx, my, r[0], r[1], r[2], r[3], foot, top, greyCol,
                SCENE3D_FACE_SIDES, SCENE3D_MATERIAL_PLAIN);
  for (i = 0; i < 3 && ok; i++) {
    for (j = 0; j < 3 && ok; j++) {
      postRect(side, us[i], us[i + 1], j, j + 1, r);
      ok = addBoxIn(out, mx, my, r[0], r[1], r[2], r[3], top, top,
                    (i == 1 && j == 1) ? blackCol : greyCol, SCENE3D_FACE_UP,
                    SCENE3D_MATERIAL_PLAIN);
    }
  }
  return ok;
}

/* A bridge's deck, rails and pier over the water already drawn. Each side of
 * the square is settled on its own by what lies past it. Past water the deck
 * stops DECK_EDGE short and has a kerb and a rail. Past anything else,
 * another bridge, a road, a base or land, the deck runs to the edge with
 * nothing on it, so that bridges beside each other are one deck whatever
 * shape they make and the rails follow the water round it. A deck open at
 * two opposite sides and railed along the other two is a road and has a
 * centre line. */
static bool addBridge(Scene3dMesh *out, const struct SoftCtx *ctx, int mx,
                      int my, const GroundSquare *mine,
                      const GroundSquare next[8], const uint8_t tint[4]) {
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

  const bool posts = gColours->bridgePosts != 0;
  const float edge = posts ? POST_DECK_EDGE : DECK_EDGE;

  for (i = 0; i < 4; i++) {
    rail[i] = isWater(next[i].kind) && next[i].kind != SCENE3D_GROUND_BRIDGE;
    deck[i] = deckY;
  }
  z0 = rail[0] ? edge : 0.0f;
  z1 = rail[1] ? 1.0f - edge : 1.0f;
  x1 = rail[2] ? 1.0f - edge : 1.0f;
  x0 = rail[3] ? edge : 0.0f;
  /* With posts the deck is all asphalt, edge to edge, as the tile's is. */
  roadX = !posts && rail[0] && rail[1] && !rail[2] && !rail[3];
  roadZ = !posts && rail[2] && rail[3] && !rail[0] && !rail[1];
  shaded(asphaltCol, gColours->road, 1.0f, tint);
  shaded(lineCol, gColours->roadLines, 1.0f, tint);
  shaded(kerbCol, gColours->bridgeEdge, 1.0f, tint);
  shaded(railCol, gColours->bridgeRail, 1.0f, tint);
  shaded(underCol, gColours->bridgePier, 1.0f, tint);

  /* The top: kerb along the railed sides and asphalt inside them. */
  uint32_t topFirst = out->vertCount;
  if (roadX || roadZ) {
    ok = addRoadStraight(out, mx, my, deck, roadX, DECK_EDGE, kerbCol, kerbCol,
                         asphaltCol, lineCol, SCENE3D_SURFACE_BRIDGE_DECK);
  } else {
    cutX[0] = x0;
    cutX[1] = rail[3] && !posts ? ROAD_EDGE : x0;
    cutX[2] = rail[2] && !posts ? 1.0f - ROAD_EDGE : x1;
    cutX[3] = x1;
    cutZ[0] = z0;
    cutZ[1] = rail[0] && !posts ? ROAD_EDGE : z0;
    cutZ[2] = rail[1] && !posts ? 1.0f - ROAD_EDGE : z1;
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
  ultraMarkDeck(out, topFirst, roadX, roadZ, asphaltCol, kerbCol);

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

  /* BridgePosts On: posts where the tile has them, in place of the rails.
     A post east or west at a corner a north or south rail also reaches is
     that rail's. A corner with a bridge past each of its two sides and
     water across it has a post of its own, where the two rails meet. */
  if (posts) {
    static const Rgb kPostMiddle = { 0, 0, 0 };
    uint8_t holeCol[4];
    /* With no drawn ground to read (ctx NULL), the posts go down to the
       deepest bed the square's water has anywhere: its own middle's, or
       halfway to that of the water past a side, the deep sea's among it. */
    float surface = withinSquare(mine->water, 0.5f, 0.5f);
    float bedY = surface - depthOfKind(mine->kind);
    for (i = 0; i < 4; i++) {
      float y;
      if (!isWater(next[i].kind)) continue;
      y = surface - (depthOfKind(mine->kind) + depthOfKind(next[i].kind)) *
                        0.5f;
      if (y < bedY) bedY = y;
    }
    for (i = 0; i < 4; i++) {
      if (mine->corner[i] < bedY) bedY = mine->corner[i];
    }
    shaded(holeCol, kPostMiddle, 1.0f, tint);
    for (i = 0; i < 4 && ok; i++) {
      if (!rail[i]) continue;
      for (j = 0; j < 3 && ok; j++) {
        if (i >= 2 && ((j == 0 && rail[0]) || (j == 2 && rail[1]))) continue;
        ok = addBridgePost(out, ctx, mx, my, i, kPostAlong[j][0],
                           kPostAlong[j][1], deckY, bedY, railCol, holeCol);
      }
    }
    for (i = 0; i < 4 && ok; i++) {
      Scene3dGroundKind across = next[4 + i].kind;
      bool east = i == 1 || i == 2, south = i == 2 || i == 3;
      if (next[kCornerSides[i][0]].kind != SCENE3D_GROUND_BRIDGE ||
          next[kCornerSides[i][1]].kind != SCENE3D_GROUND_BRIDGE ||
          !isWater(across) || across == SCENE3D_GROUND_BRIDGE) {
        continue;
      }
      ok = addBridgePost(out, ctx, mx, my, south ? 1 : 0, east ? 13 : 0,
                         east ? 16 : 3, deckY, bedY, railCol, holeCol);
    }
    /* The posts are drawn in their own colours: no rail image on them. */
    partFirst = out->vertCount;
  }

  /* The rails: those north and south run the deck's whole width, and those
     east and west fit between them. */
  if (!posts) {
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
  for (i = 0; i < 4 && ok && !posts; i++) {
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

/* The dots of the 2D deep sea tiles, as (x, y) pixels of their 16 by 16,
 * east and south from the north west corner: the open sea's, then the
 * corners' and the sides' that screenCalcDeepSea picks beside land and
 * river (DEEP_SEA_SOLID, then DEEP_SEA_CORN1 to 4 and DEEP_SEA_SIDE1 to 4,
 * read from the tile sheet). Each ends at a negative x. */
#define SEA_DOTS_MAX 13
static const signed char kSeaDots[9][SEA_DOTS_MAX][2] = {
  { { 0, 2 }, { 2, 3 }, { 14, 3 }, { 5, 4 }, { 8, 4 }, { 11, 4 }, { 7, 10 },
    { 5, 11 }, { 9, 11 }, { 2, 12 }, { 12, 12 }, { 15, 12 }, { -1, 0 } },
  { { 14, 4 }, { 10, 5 }, { 7, 11 }, { 12, 12 }, { 15, 13 }, { -1, 0 } },
  { { 0, 3 }, { 5, 5 }, { 7, 11 }, { 3, 13 }, { 12, 13 }, { -1, 0 } },
  { { 5, 2 }, { 14, 4 }, { 10, 5 }, { 13, 11 }, { -1, 0 } },
  { { 0, 3 }, { 10, 3 }, { 5, 5 }, { 7, 9 }, { 3, 12 }, { -1, 0 } },
  { { 4, 5 }, { 14, 5 }, { 10, 6 }, { 7, 12 }, { 12, 13 }, { 1, 14 },
    { 15, 14 }, { -1, 0 } },
  { { 0, 2 }, { 2, 3 }, { 14, 3 }, { 5, 4 }, { 8, 4 }, { 11, 4 }, { 7, 10 },
    { 11, 11 }, { 1, 12 }, { -1, 0 } },
  { { 0, 2 }, { 4, 3 }, { 10, 4 }, { 7, 10 }, { 5, 11 }, { 9, 11 }, { 2, 12 },
    { 12, 12 }, { 15, 12 }, { -1, 0 } },
  { { 0, 1 }, { 2, 2 }, { 5, 3 }, { 9, 3 }, { 7, 9 }, { 2, 11 }, { 12, 11 },
    { -1, 0 } }
};
#define SEA_DOT_RISE 0.01f /* how far a dot stands over the water */
#define SEA_DOT_SINK 0.01f /* and how far down into it it goes */
#define SEA_DOT_FLAT 0.002f /* how far a dot painted into the surface lies
                               over it (SeaDotsFlat), so it is drawn over
                               the water and never through it */

static void swellMarkFrom(Scene3dMesh *dest, uint32_t first, int mx, int my,
                          const float water[2]);

/* Which of kSeaDots a deep sea square shows, by screenCalcDeepSea's rules
 * on its neighbours: deep sea beside it, or river (a boat is river there).
 * A square never seen counts as deep sea. */
static int seaDotsTile(const GroundSquare next[8]) {
  bool deep[8], river[8];
  int i;
  for (i = 0; i < 8; i++) {
    Scene3dGroundKind k = next[i].kind;
    deep[i] = k == SCENE3D_GROUND_DEEP_SEA || k == SCENE3D_GROUND_UNSEEN;
    river[i] = k == SCENE3D_GROUND_RIVER || k == SCENE3D_GROUND_BOAT;
  }
  /* next: 0 above, 1 below, 2 right, 3 left, then the corners from the
     above left round to the below left (kDiagonal). */
  if (!deep[4] && !deep[0] && !deep[3] && deep[2] && deep[1]) return 1;
  if (!deep[5] && !deep[0] && !deep[2] && deep[3] && deep[1]) return 2;
  if (!deep[6] && !deep[1] && !deep[2] && deep[3] && deep[0]) return 4;
  if (!deep[7] && !deep[1] && !deep[3] && deep[2] && deep[0]) return 3;
  if (river[3] && deep[2]) return 5;
  if (river[1] && deep[0]) return 6;
  if (river[0] && deep[1]) return 7;
  if (river[2] && deep[3]) return 8;
  return 0;
}

/* The 2D deep sea's dots on a deep sea square whose water lies flat at
 * level, as small boxes of the skin's SeaDots standing out of it where the
 * 2D tile has its dots. Nothing where the skin gives no SeaDots. They are
 * drawn with what is see-through, a shade short of solid, so that the pass
 * that darkens creases does not ring each with the deep water's bed round
 * it; out is the mesh that goes in after all of the chunk's water
 * (GroundScratch.shoreFoam). In the miniature look their vertices ride the
 * swell of water (swellWater) at ultra quality. With SeaDotsShallow and
 * SeaDotsDeep they lie under the water instead, solid tops alone, and out is
 * the chunk's own mesh. */
static bool addSeaDots(Scene3dMesh *out, int mx, int my,
                       const GroundSquare next[8], float level,
                       const float water[2], const uint8_t tint[4]) {
  const signed char (*dot)[2];
  uint8_t col[4];
  uint32_t first = out->vertCount;
  int i;
  if (memcmp(gColours->seaDots, gColours->deepSea,
             sizeof(gColours->seaDots)) == 0) {
    return true;
  }
  bool under = gColours->seaDotsDeep > 0 && !gColours->seaDotsFlat;
  bool flat = gColours->seaDotsFlat != 0;
  shaded(col, gColours->seaDots, 1.0f, tint);
  /* Under the water they are solid, drawn before any water, which is then
     drawn over them and mutes them; their tops alone, which cast no
     shadow, as level ground does not. */
  col[3] = under || flat ? 255 : 254;
  dot = kSeaDots[seaDotsTile(next)];
  for (i = 0; i < SEA_DOTS_MAX && dot[i][0] >= 0; i++) {
    float fx = (float)dot[i][0] / 16.0f, fz = (float)dot[i][1] / 16.0f;
    float top = level + SEA_DOT_RISE, foot = level - SEA_DOT_SINK;
    uint8_t c[4];
    memcpy(c, col, sizeof c);
    if (flat) {
      /* SeaDotsFlat: a pixel of the 2D tile painted into the surface, its
         top alone, solid water of the dots' colour, so that it is lit,
         glints and reflects the sky as the water round it does. */
      if (!addBoxIn(out, mx, my, fx, fz, fx + 1.0f / 16.0f,
                    fz + 1.0f / 16.0f, level, level + SEA_DOT_FLAT, c,
                    SCENE3D_FACE_UP, SCENE3D_MATERIAL_WATER)) {
        return false;
      }
      continue;
    }
    if (under) {
      /* SeaDotsShallow .. SeaDotsDeep: each dot at its own depth, the same
         every build, picked by its place, as flat as a dot at the surface
         is tall. */
      float lo = (float)gColours->seaDotsShallow / 100.0f;
      float hi = (float)gColours->seaDotsDeep / 100.0f;
      float pick = (float)(hashSquare(mx * 16 + dot[i][0], my * 16 + dot[i][1],
                                      2711u) & 1023u) / 1023.0f;
      top = level - (lo + (hi - lo) * pick);
      foot = top - (SEA_DOT_RISE + SEA_DOT_SINK);
    }
    if (!addBoxIn(out, mx, my, fx, fz, fx + 1.0f / 16.0f, fz + 1.0f / 16.0f,
                  foot, top, c,
                  under ? SCENE3D_FACE_UP
                        : SCENE3D_FACE_UP | SCENE3D_FACE_SIDES,
                  SCENE3D_MATERIAL_PLAIN)) {
      return false;
    }
    if (under) {
      /* Their material named in the tag, so that the drawer keeps their
         level tops out of the shadow map, as it does level ground's. */
      uint32_t v;
      for (v = out->vertCount - 4; v < out->vertCount; v++) {
        out->verts[v].tag[0] = SCENE3D_MATERIAL_PLAIN;
        /* Under the deep sea, all of it the deep sea's, for the drawer's
           WaterAbsorption. */
        out->verts[v].tag[1] =
            gColours->seaBedMark != 0 ? SCENE3D_BED_SEA - 1.0f : 0.0f;
      }
    }
  }
  if (gMiniature) swellMarkFrom(out, first, mx, my, water);
  return true;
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
  /* Where land meets water, the shore is the miniature look's beach
     (softBeach): the land runs down into the water over a band that wanders in
     and out along the shore and is steeper in some stretches than others. */
  bool                   beach;
  /* CraterTile On (Scene3dGroundColours.craterTile): a crater among land is
     a square pit, its side falling inside its own square from the land's
     edge (softEval). */
  bool                   craterTile;
  /* WaterTile On (Scene3dGroundColours.waterTile): where land meets water
     the land keeps its height to its square's edge and the bank falls
     inside the water's square, square at the corners, as CraterTile's. */
  bool                   waterTile;
  /* ShoreTile On, or WaterTile On (Scene3dGroundColours.shoreTile,
     .waterTile): where land meets water the land keeps its height to its
     square's edge (shoreLandDistance, or as CraterTile's with WaterTile).
     Off, land and water blend across the shore as the rest of the ground
     does. */
  bool                   shoreTile;
  /* With waterTile, how far a river's bank runs down from the land before
     its bed is at its full depth, in squares (BankSlope); 0 for the
     square foot, CRATER_TILE_WALL out. */
  float                  bankSlope;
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
  bool  crater;  /* a crater: a dry basin, its bed as deep as a river's */
  bool  fresh;   /* water on a square the view saw fill from a crater, which
                    a crater beside it opens onto with no sill
                    (GroundBuild.fresh) */
} SoftNode;

/* A basin: water, or a crater, which is shaped as water is and holds none.
 * Basins side by side are one body, so that craters side by side are one
 * hollow and a crater beside water opens onto it; a basin and land keep
 * their own levels, with a bank between. */
#define SOFT_BASIN(n) ((n)->water || (n)->crater)

/* How far under its ground a crater's bed lies: a river's bed, so that a
 * crater that becomes river keeps its shape and only fills. */
#define CRATER_BED (SCENE3D_RIVER_LEVEL - SCENE3D_RIVER_DEPTH)

/* Where a crater opens onto water a low sill holds the water out of it: a
 * ridge along the line where the two meet, standing SILL_TOP over the
 * water's surface (clear of the swell's heave, SCENE3D_SWELL_HEAVE_MOST),
 * falling SILL_IN for each square of the crater's share
 * of the point into the crater and SILL_OUT for each of the water's into
 * the water, and nowhere under the bed. */
#define SILL_TOP 0.06f
/* How far under the bed the surface of water the view saw fill comes down
 * to at the edge of a dry crater beside it (softEval). */
#define MENISCUS_UNDER 0.06f
#define SILL_IN  0.60f
#define SILL_OUT 1.30f
/* How a crater's side is weighed against the land round it, as the fifth
 * power weighs a bank: lower, so that the side slopes and is a dish's. */
#define CRATER_POWER 2.5f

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

/* Whether square (mx, my) is one the view saw fill with water that the
 * chunk being built opens a crater beside onto with no sill
 * (GroundBuild.fresh). */
static bool softFresh(int mx, int my) {
  int f;
  if (gBuild == NULL) return false;
  for (f = 0; f < gBuild->freshCount; f++) {
    if (gBuild->fresh[f][0] == mx && gBuild->fresh[f][1] == my) return true;
  }
  return false;
}

/* The kind of square (mx, my), on the map, as softNode reads it; UNSEEN off
 * the map. */
static Scene3dGroundKind softKindAt(const SoftCtx *ctx, int mx, int my) {
  if (!inMap(mx, my)) return SCENE3D_GROUND_UNSEEN;
  if (ctx->om != NULL) return groundKindAt(ctx->om, mx, my);
  if (ctx->seen != NULL) {
    return scene3dGroundKindOfTile(scene3dGroundTileBeneath(
        ctx->seen->tile[mx][my], ctx->seen->under[mx][my]));
  }
  return SCENE3D_GROUND_UNSEEN;
}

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
  n->crater = kind == SCENE3D_GROUND_CRATER;
  n->fresh = n->water && softFresh(mx, my);
  n->level = n->h + levelOfKind(kind, true);
  if (kind == SCENE3D_GROUND_BOAT && gColours->seaDrop > 0.0f) {
    Scene3dGroundKind side[4] = {
      softKindAt(ctx, mx, my - 1), softKindAt(ctx, mx + 1, my),
      softKindAt(ctx, mx, my + 1), softKindAt(ctx, mx - 1, my)
    };
    if (boatOnDeepSea(side)) {
      n->level = n->h + levelOfKind(SCENE3D_GROUND_DEEP_SEA, true);
    }
  }
  n->bed = n->water    ? n->level - depthOfKind(kind)
           : n->crater ? n->h + CRATER_BED
                       : n->h;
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

    if (a->deck && !SOFT_BASIN(b)) {
      land = b;
    } else if (b->deck && !SOFT_BASIN(a)) {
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
 * a basin (water or a crater), or a step too tall to be a slope. */
static bool softSplit(const SoftNode *a, const SoftNode *b) {
  int diff = a->units - b->units;
  if (diff < 0) diff = -diff;
  return SOFT_BASIN(a) != SOFT_BASIN(b) || diff > SCENE3D_CLIFF_STEP;
}

static float ultraNoise(float x, float y);

/* How far a beach's land may stand over the ground under the water beside
 * it, in height units, and still run down into the water: higher land meets
 * it with the steep bank every quality has. */
#define BEACH_RISE 4
/* How far under the water's surface a tank wades, as SCENE3D_WADE_DEPTH in
 * scene3d_entities.h: no deeper does anything stand on a beach under the
 * water (scene3dGroundHeightAtIn). */
#define BEACH_WADE 0.06f

/* The miniature look's beach at a point among four squares' middles that are
 * one body of land and one of water, with no wall, road, pillbox, base or
 * bridge among them: those keep the built edge every quality has. Where the
 * band between land and water lies and how wide it is: the land and the
 * water are weighed to a lower power than the fifth, so the land runs down
 * into the water over the last part of its square and the first part of the
 * water's, a shelf under the surface; and the water's weight is raised or
 * lowered by a slow noise along the shore, which moves the waterline into
 * the land in coves and out a little at headlands. Neither reaches the
 * middle of a square, so every square's middle stays at its own height and
 * the map's water squares stay water. The same everywhere for the same
 * point, so squares and chunks meet. */
static bool softBeach(const SoftNode n[4], const int group[4], float x,
                      float z, float *power, float *bias) {
  int landLo = 0, landHi = 0, waterLo = 0, waterHi = 0;
  int landGroup = -1, waterGroup = -1, k;
  float steep, cove;

  for (k = 0; k < 4; k++) {
    const SoftNode *a = &n[k];
    if (a->wall || a->deck || a->weight != 1.0f) return false;
    if (SOFT_BASIN(a)) {
      if (waterGroup < 0) {
        waterGroup = group[k];
        waterLo = waterHi = a->units;
      } else if (group[k] != waterGroup) {
        return false;
      }
      if (a->units < waterLo) waterLo = a->units;
      if (a->units > waterHi) waterHi = a->units;
    } else {
      if (landGroup < 0) {
        landGroup = group[k];
        landLo = landHi = a->units;
      } else if (group[k] != landGroup) {
        return false;
      }
      if (a->units < landLo) landLo = a->units;
      if (a->units > landHi) landHi = a->units;
    }
  }
  if (landGroup < 0 || waterGroup < 0) return false;
  if (landHi - waterLo > BEACH_RISE || landLo < waterHi - 1) return false;
  steep = ultraNoise(x * 0.45f + 5.3f, z * 0.45f + 1.9f);
  cove = ultraNoise(x * 0.62f + 17.1f, z * 0.62f + 8.4f);
  *power = 2.0f + 2.8f * steep * steep;
  *bias = 0.72f + 2.9f * cove * cove;
  return true;
}

/* How steep and rocky the miniature look's shore is at a point, 0 a gentle
 * sandy beach to 1 the steepest: softBeach's power, as the builder places
 * rocks. */
static float beachSteep(float x, float z) {
  float steep = ultraNoise(x * 0.45f + 5.3f, z * 0.45f + 1.9f);
  return steep * steep;
}

/* The sill where a crater opens onto water (SILL_TOP), at a point of a
 * body of basins whose water's share is f (0..1) and whose water's surface
 * lies at level. */
static float softSill(float f, float level) {
  float top = level + SILL_TOP;
  return f <= 0.5f ? top - SILL_IN * (0.5f - f) : top - SILL_OUT * (f - 0.5f);
}

/* Among four squares' middles, craters that meet only at a corner, two or
 * more groups of them with land between: each is weighed against all the
 * land together (weigh not yet raised to its power), not against the other
 * craters, and the point takes the deepest: the corner they share stays
 * near the ground's level and they stay apart as two hollows, and where
 * one of them has no share the point is what the plain blend gives. False,
 * with *y alone, for anything
 * else. */
static bool softCraterApart(const SoftNode n[4], const float share[4],
                            const float weigh[4], const float bed[4],
                            float *y) {
  float land = 0.0f, landBed = 0.0f, best = 0.0f;
  int craters = 0, c;
  bool found = false;
  for (c = 0; c < 4; c++) {
    if (share[c] <= 0.0f) continue;
    if (n[c].crater) {
      craters++;
    } else if (!SOFT_BASIN(&n[c])) {
      land += weigh[c];
      landBed += weigh[c] * bed[c];
    }
  }
  if (craters < 2 || land <= 0.0f) return false;
  landBed /= land;
  land = powf(land, CRATER_POWER);
  for (c = 0; c < 4; c++) {
    float t, at, own;
    if (share[c] <= 0.0f || !n[c].crater) continue;
    own = powf(weigh[c], CRATER_POWER);
    t = own / (own + land);
    at = landBed + (bed[c] - landBed) * t;
    if (!found || at < best) best = at;
    found = true;
  }
  *y = best;
  return true;
}

/* Where land meets water (and no crater is among the four squares, nor the
 * miniature look's beach): the land keeps its own height right up to its
 * square's edge, as the 2D view draws it, and the bank falls to the water's
 * bed inside the water square, within SHORE_BANK of the edge, so that the
 * waterline lies just off the land square's edge and a corner of land stays
 * square. Where land lies on both sides of a corner of a water square the
 * water's corner is rounded off by SHORE_FILLET, as the 2D view's river
 * tiles draw it. The blend that weighs land and water against each other
 * cuts every corner on the slant and lets three water squares eat into a
 * land square's corner. */
#define SHORE_BANK   0.18f /* kSoftAt[1]: the bank ends on the first place
                              in from the edge */
#define SHORE_FILLET 0.40f

/* How far the point (ex, ez) from the corner the four squares share lies
 * from the nearest land among them, past which it is open water: 0 on land.
 * land[k] is whether square k (north west, north east, south west, south
 * east) is land. */
static float shoreLandDistance(const bool land[4], float ex, float ez) {
  float best = 1.0f;
  int own = (ex < 0.0f ? 0 : 1) + (ez < 0.0f ? 0 : 2), k;
  for (k = 0; k < 4; k++) {
    float dx, dz, d;
    if (!land[k]) continue;
    dx = (k & 1) ? -ex : ex;
    dz = (k & 2) ? -ez : ez;
    dx = dx > 0.0f ? dx : 0.0f;
    dz = dz > 0.0f ? dz : 0.0f;
    d = sqrtf(dx * dx + dz * dz);
    if (d < best) best = d;
  }
  /* The point's own square is water with land on both sides of the corner:
     the round the 2D river tile draws there. */
  if (!land[own] && land[own ^ 1] && land[own ^ 2]) {
    float a = fabsf(ex), c = fabsf(ez), d;
    if (a < SHORE_FILLET && c < SHORE_FILLET) {
      float qa = SHORE_FILLET - a, qc = SHORE_FILLET - c;
      d = SHORE_FILLET - sqrtf(qa * qa + qc * qc);
    } else {
      d = a < c ? a : c;
    }
    if (d < 0.0f) d = 0.0f;
    if (d < best) best = d;
  }
  return best;
}

/* CraterTile On: how far the point (ex, ez) from the corner the four
 * squares share lies from the nearest land among them, as
 * shoreLandDistance but with no round in a corner, as the 2D crater tiles
 * are square. 0 on land. */
#define CRATER_TILE_WALL 0.18f /* kSoftAt[1]: the side's foot */
static float craterTileDistance(const bool land[4], float ex, float ez) {
  float best = 1.0f;
  int k;
  for (k = 0; k < 4; k++) {
    float dx, dz, d;
    if (!land[k]) continue;
    dx = (k & 1) ? -ex : ex;
    dz = (k & 2) ? -ez : ez;
    dx = dx > 0.0f ? dx : 0.0f;
    dz = dz > 0.0f ? dz : 0.0f;
    d = sqrtf(dx * dx + dz * dz);
    if (d < best) best = d;
  }
  return best;
}

static void softEval(const SoftCtx *ctx, float x, float z, SoftSample *s) {
  /* The four middles round the point: north west, north east, south west,
     south east. */
  static const int kPair[4][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 } };
  SoftNode n[4];
  float b[4], weigh[4], raw[4], share[4], bed[4], wetOf[4], craterOf[4];
  float levelOf[4], freshOf[4];
  float gx = x - 0.5f, gz = z - 0.5f;
  int i = (int)floorf(gx), j = (int)floorf(gz);
  float u = gx - (float)i, v = gz - (float)j;
  float total = 0.0f, wetGround = 0.0f, wetLevel = 0.0f, wetSea = 0.0f;
  float craterShare = 0.0f;
  float power = 5.0f, bias = 1.0f;
  int group[4], k, c;
  bool one, beach;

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
    weigh[k] = share[k] = bed[k] = wetOf[k] = craterOf[k] = levelOf[k] = 0.0f;
    freshOf[k] = 0.0f;
    s->wall += n[k].wall ? b[k] : 0.0f;
    if (n[k].water) {
      s->wet += b[k];
      wetGround += b[k] * n[k].h;
      wetLevel += b[k] * n[k].level;
      wetSea += n[k].deep ? b[k] : 0.0f;
    }
    if (n[k].crater) craterShare += b[k];
  }
  if (s->wet > 0.0f) {
    s->ground = wetGround / s->wet;
    s->water = wetLevel / s->wet;
    s->sea = wetSea / s->wet;
  }
  /* The inside of a crater is dry up to the line where it meets the water
     beside it, the top of its sill. */
  if (craterShare > s->wet) s->wet = 0.0f;
  for (k = 0; k < 4; k++) {
    weigh[group[k]] += b[k] * n[k].weight;
    share[group[k]] += b[k];
    bed[group[k]] += b[k] * n[k].bed;
    if (n[k].fresh) {
      /* Water the view saw fill: no sill holds it from a crater beside. */
      freshOf[group[k]] += b[k];
    } else if (n[k].water) {
      wetOf[group[k]] += b[k];
      levelOf[group[k]] += b[k] * n[k].level;
    }
    if (n[k].crater) craterOf[group[k]] += b[k];
  }
  for (c = 0; c < 4; c++) {
    if (share[c] <= 0.0f) continue;
    bed[c] /= share[c];
    if (wetOf[c] > 0.0f && craterOf[c] > 0.0f) {
      /* A crater opening onto water: the sill between them, by the share
         of the water that holds one. */
      float f = freshOf[c] > 0.0f ? wetOf[c] / (wetOf[c] + craterOf[c])
                                  : wetOf[c] / share[c];
      float sill = softSill(f, levelOf[c] / wetOf[c]);
      if (sill > bed[c]) bed[c] = sill;
    }
    if (freshOf[c] > 0.0f && craterOf[c] > 0.0f && s->wet > 0.0f) {
      /* Water the view saw fill, with a dry crater beside it on one bed:
         its surface comes down to the bed short of the edge between them,
         a shallow edge that wanders along it, so that the crater holds no
         water and nothing stands across the bed. */
      float from = 0.14f * ultraNoise(x * 2.3f + 0.7f, z * 2.3f + 5.3f);
      float t = (craterOf[c] - from) / (0.5f - from);
      t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
      s->water -= (SCENE3D_RIVER_DEPTH + MENISCUS_UNDER) * t;
    }
  }
  if (one) {
    s->y = bed[0];
    return;
  }
  memcpy(raw, weigh, sizeof(raw));
  beach = ctx->beach && softBeach(n, group, x, z, &power, &bias);
  for (c = 0; c < 4 && beach; c++) {
    /* A group is named by its first square, which belongs to it. */
    weigh[c] = share[c] > 0.0f
                   ? powf(weigh[c] * (SOFT_BASIN(&n[c]) ? bias : 1.0f), power)
                   : 0.0f;
    total += weigh[c];
  }
  for (c = 0; c < 4 && !beach; c++) {
    if (craterShare > 0.0f && wetLevel == 0.0f) {
      /* A crater among land and no water: a lower power, so that its sides
         slope as a dish's and its corners are round. */
      weigh[c] = share[c] > 0.0f ? powf(weigh[c], CRATER_POWER) : 0.0f;
    } else {
      /* The fifth power: a group a little ahead takes nearly everything. */
      float w2 = weigh[c] * weigh[c];
      weigh[c] = w2 * w2 * weigh[c];
    }
    total += weigh[c];
  }
  if (!beach && ctx->craterTile && craterShare > 0.0f && wetLevel == 0.0f) {
    /* CraterTile On, a crater among land and no water: as the 2D tile
       draws it, the land keeps its own height right up to its square's
       edge, and the crater's side falls inside the crater's square, within
       CRATER_TILE_WALL of the edge, to its flat bed. A square pit with a
       sharp rim, and no dish spilling onto the land round it. */
    bool land[4];
    float landW = 0.0f, landY = 0.0f, pitW = 0.0f, pitY = 0.0f, t;
    for (k = 0; k < 4; k++) land[k] = !SOFT_BASIN(&n[k]);
    for (c = 0; c < 4; c++) {
      if (share[c] <= 0.0f) continue;
      if (land[c]) {
        landW += weigh[c];
        landY += weigh[c] * bed[c];
      } else {
        pitW += weigh[c];
        pitY += weigh[c] * bed[c];
      }
    }
    t = craterTileDistance(land, u - 0.5f, v - 0.5f) / CRATER_TILE_WALL;
    t = t > 1.0f ? 1.0f : t;
    if (landW <= 0.0f) t = 1.0f;
    if (pitW <= 0.0f) t = 0.0f;
    landY = landW > 0.0f ? landY / landW : 0.0f;
    pitY = pitW > 0.0f ? pitY / pitW : 0.0f;
    s->y = landY + (pitY - landY) * t;
  } else if (!beach && ctx->shoreTile &&
             (n[0].water || n[1].water || n[2].water || n[3].water) &&
      !(n[0].crater || n[1].crater || n[2].crater || n[3].crater) &&
      (!SOFT_BASIN(&n[0]) || !SOFT_BASIN(&n[1]) || !SOFT_BASIN(&n[2]) ||
       !SOFT_BASIN(&n[3]))) {
    /* Land meets water: the land square's edge is the shore
       (shoreLandDistance). Land and water each blend among their own.
     */
    bool land[4];
    float landW = 0.0f, landY = 0.0f, waterW = 0.0f, waterY = 0.0f, t;
    for (k = 0; k < 4; k++) land[k] = !SOFT_BASIN(&n[k]);
    for (c = 0; c < 4; c++) {
      if (share[c] <= 0.0f) continue;
      if (land[c]) {
        landW += weigh[c];
        landY += weigh[c] * bed[c];
      } else {
        waterW += weigh[c];
        waterY += weigh[c] * bed[c];
      }
    }
    if (ctx->waterTile && ctx->bankSlope > 0.0f) {
      /* BankSlope: a stream's bank, shallow by the land and falling
         ever less steeply to its full depth bankSlope out, as a channel
         is worn: 1 - (1 - d)^2. */
      t = craterTileDistance(land, u - 0.5f, v - 0.5f) / ctx->bankSlope;
      t = t > 1.0f ? 1.0f : t;
      t = 1.0f - (1.0f - t) * (1.0f - t);
    } else {
      t = ctx->waterTile
              ? craterTileDistance(land, u - 0.5f, v - 0.5f) / CRATER_TILE_WALL
              : shoreLandDistance(land, u - 0.5f, v - 0.5f) / SHORE_BANK;
    }
    t = t > 1.0f ? 1.0f : t;
    if (landW <= 0.0f) t = 1.0f;
    if (waterW <= 0.0f) t = 0.0f;
    landY = landW > 0.0f ? landY / landW : 0.0f;
    waterY = waterW > 0.0f ? waterY / waterW : 0.0f;
    s->y = landY + (waterY - landY) * t;
  } else if (!beach && craterShare > 0.0f && wetLevel == 0.0f &&
      softCraterApart(n, share, raw, bed, &s->y)) {
    /* Craters that meet only at a corner. */
  } else {
    for (c = 0; c < 4; c++) {
      if (share[c] > 0.0f) s->y += weigh[c] / total * bed[c];
    }
  }
  for (c = 0; c < 4; c++) {
    float d;
    if (share[c] <= 0.0f || n[c].water) continue;
    d = bed[c] - s->y;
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
 * scene3dGroundSync last compared on the calling thread, whole, and the
 * style of the chunk built last on it. Every record holds its own tiles,
 * wall tops and style, so nothing a view reads through its own record comes
 * from here. Each thread has a copy of its own, made the first time it syncs
 * a record and let go when the thread ends: views are made on threads of
 * their own (the map preview's, the skin preview's) while another view
 * draws, and no thread reads or writes another's. */
typedef struct GroundLast {
  Scene3dGroundSeen copy;
  bool              have;
  /* Whose copy it is. Only ever compared, never read through, so it may
     outlive the record. */
  const Scene3dGroundSeen *of;
} GroundLast;
static SDL_TLSID gLastId;
static GROUND_THREAD bool gLastTiles = false;

static void SDLCALL lastFree(void *last) { free(last); }

/* The calling thread's copy, made where make is set and it has none; NULL
 * where there is none. */
static GroundLast *lastOfThread(bool make) {
  GroundLast *last = (GroundLast *)SDL_GetTLS(&gLastId);
  if (last == NULL && make) {
    last = (GroundLast *)calloc(1, sizeof(*last));
    if (last != NULL && !SDL_SetTLS(&gLastId, last, lastFree)) {
      free(last);
      last = NULL;
    }
  }
  return last;
}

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

  if (seen == NULL) {
    const GroundLast *last = lastOfThread(false);
    if (last != NULL && last->have) seen = &last->copy;
  }
  ctx.om = NULL;
  ctx.tintX = ctx.tintY = -1;
  ctx.tintState = 0;
  ctx.seen = seen;
  ctx.heights = heights;
  ctx.kept = NULL;
  ctx.keptX = ctx.keptY = 0;
  ctx.keptPlain = NULL;
  /* The shores as the chunks were built: the miniature look's beaches where the
     record's chunks are built for the miniature look and no skin gives the
     ground an image. */
  ctx.beach = !tiles && (seen != NULL
                             ? seen->miniature == 1 &&
                                   (seen->surfaces & SURFACES_ALL) == 0
                             : gProcessMiniature && gProcessSurfaces == 0);
  ctx.craterTile = coloursOf(seen)->craterTile != 0;
  ctx.waterTile = coloursOf(seen)->waterTile != 0;
  ctx.shoreTile = ctx.waterTile || coloursOf(seen)->shoreTile != 0;
  ctx.bankSlope = coloursOf(seen)->riverBankSlope;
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
  if (ctx.beach) {
    /* Where the miniature look's beach runs down under the water, what stands
       there stands no deeper than a tank wading in the water beside it, so
       a tank drives down the beach into the water and wades on at one
       depth. */
    float drawn = (y[0][0] * (1.0f - tx) + y[1][0] * tx) * (1.0f - tz) +
                  (y[0][1] * (1.0f - tx) + y[1][1] * tx) * tz;
    softEval(&ctx, x, z, &s);
    if (s.wet > 0.0f && drawn < s.water - BEACH_WADE) {
      return s.water - BEACH_WADE;
    }
    return drawn;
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
  float craterGround;         /* a crater's ground, its rim's height, or
                                 the ground under water beside one */
  bool  craterBeside;         /* water with a crater beside it, whose sill
                                 may stand over the water's surface on the
                                 water's side of the edge */
  bool  craterAt[3][3];       /* which of the nine squares round a crater,
                                 [dx + 1][dy + 1], are craters: the dish's
                                 colour runs across an edge or a corner
                                 only where every square on it is one */
  bool  decked;               /* a bridge's deck lies over the square: the
                                 ground inside it is held down to deckUnder,
                                 under the deck's own underside, so that none
                                 of it lies in the deck's plane */
  float deckUnder;
  bool  miniature;            /* drawn in the miniature look: blend holds
                                 the kinds of the nine squares round it
                                 (ultraGroundCode), the colour is the
                                 square's own all over and the drawer does
                                 the rest */
  bool  waterBed;             /* WaterTile On, a water square: its bed and
                                 bank are the bed colour alone */
} SoftPaint;

/* How far from a point a square still counts towards its tint, in squares
 * from the square's middle. The line where live ground meets remembered
 * ground is not a line on the ground, so the one fades into the other over
 * several squares and reads as haze. A reach of two squares would still show
 * the plain outline of a rectangle from straight above, where the whole block
 * is in the picture. */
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

/* Whether a crater colours the point (fx, fz) of its square as its dish: a
 * point inside it, or on an edge or corner every square of which is a
 * crater or water, which colour it alike (water only where it stands over
 * the water's surface, the top of the crater's sill). */
static bool craterColoured(const SoftPaint *paint, float fx, float fz) {
  int dx = fx < 0.01f ? -1 : fx > 0.99f ? 1 : 0;
  int dz = fz < 0.01f ? -1 : fz > 0.99f ? 1 : 0;
  return paint->craterAt[dx + 1][1] && paint->craterAt[1][dz + 1] &&
         paint->craterAt[dx + 1][dz + 1];
}

/* The colour of the solid ground at a vertex. */
static void softSolidColour(const SoftPaint *paint, const SoftVert *v, int mx,
                            int my, bool flat, float rgb[3]) {
  float shade = softShade(&v->s);
  int k;

  if (paint->waterBed && !flat) {
    /* WaterTile On: the water's own bed, one colour from the bank's top to
       the bed, unshaded, as the 2D tile is one colour; the river's and the
       sea's run into each other as the water does. */
    for (k = 0; k < 3; k++) {
      rgb[k] = (float)gColours->riverBed[k] +
               ((float)gColours->seaBed[k] - (float)gColours->riverBed[k]) *
                   v->s.sea;
    }
    rememberedGrey(rgb, v->tint[gRememberedKey]);
    for (k = 0; k < 3; k++) rgb[k] *= v->tint[k];
    return;
  }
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
    if (!paint->miniature &&
        ((paint->crater && craterColoured(paint, fx, fz)) ||
         (paint->craterBeside && v->s.wet > 0.0f && v->s.y > v->s.water))) {
      /* A ring of thrown-up earth, paler than the ground, round a dish
         that darkens as it deepens: a hole with a lip. One dark patch from
         edge to edge would look like a slab lying on the grass. How deep the
         point lies decides it, so that craters side by side are one dish.
         Water beside a crater colours its side of the crater's sill, where
         that stands over the water, the same way. */
      float in = (paint->craterGround - v->pos[1]) / -CRATER_BED;
      in = in < 0.0f ? 0.0f : in > 1.0f ? 1.0f : in;
      for (k = 0; k < 3; k++) {
        float earth = (float)gColours->craterRim[k] +
                      ((float)gColours->craterFloor[k] - (float)gColours->craterRim[k]) *
                          sqrtf(in);
        rgb[k] += (earth - rgb[k]) * 0.92f;
      }
    } else if (v->s.wet > 0.0f && v->s.water > v->s.y) {
      /* Under water the bed darkens with depth. */
      float t = (v->s.water - v->s.y) / 0.26f;
      /* The miniature look's shallows are pale sand: the drawer colours the
         water over them by how far they lie from land. */
      if (gShore && paint->miniature) t *= 0.4f;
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

/* What a vertex of ground or rock in the miniature look carries beside its
 * material, for the drawer's beaches, banks and wet rock: how far it stands
 * over the water's surface close by, from -0.5 to 1.5 squares, plus 1.5,
 * plus 4 where that water is the sea's. Ground with no water close by is
 * taken for 1.5 over it. The drawer reads 0 as nothing said. */
#define SHORE_ABOVE_SEA 4.0f
/* How deep under the water a triangle's corner may lie for it to say so: the
 * bed further down needs nothing from the drawer, and a triangle that says
 * nothing and lies level stays out of the shadow map. */
#define SHORE_TOLD_DEPTH 0.22f
static float shoreAbove(const SoftSample *s, float y) {
  float above = s->wet > 0.0f ? y - s->water : 1.5f;
  above = above < -0.5f ? -0.5f : above > 1.5f ? 1.5f : above;
  return 1.5f + above + (s->wet > 0.0f && s->sea >= 0.5f ? SHORE_ABOVE_SEA : 0.0f);
}

/* One triangle of the surface, counter-clockwise seen from above. A steep
 * one that is ground becomes rock. */
static bool softTri(Scene3dMesh *out, const SoftPaint *paint, int mx, int my,
                    const SoftVert *t[3], bool flat) {
  float d1[3], d2[3], face[3], len, top = t[0]->pos[1];
  float material = flat ? paint->flatMaterial : paint->material;
  bool rock = false, wet = false, shore, told, bySea = false;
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
  /* In the miniature look a triangle with water close by any of its corners
     says how far each stands over it, for the drawer's beaches and banks. Any
     other says nothing, so level ground stays out of the shadow map. */
  shore = false;
  /* And in any look where the drawer draws a wet band along a shore
     (gShoreBand), ground and swamp alone. */
  told = (gShore && paint->miniature) ||
         (gShoreBand && !rock &&
          (material == SCENE3D_MATERIAL_GROUND ||
           material == SCENE3D_MATERIAL_SWAMP));
  for (i = 0; i < 3 && told; i++) {
    shore = shore || (t[i]->s.wet > 0.0f &&
                      t[i]->pos[1] > t[i]->s.water - SHORE_TOLD_DEPTH);
    bySea = bySea || (t[i]->s.wet > 0.0f && t[i]->s.sea >= 0.5f);
  }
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
        n[k] = t[i]->n[k];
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
    if (gSurfaces != 0 || paint->miniature) {
      Scene3dVertex *v = &out->verts[out->vertCount - 1];
      int surface = rock ? SCENE3D_SURFACE_ROCK
                         : flat ? paint->flatSurface : -1;
      if (surface >= 0) {
        if (surfaceHasImage(surface)) {
          v->uv[0] = SCENE3D_GROUND_ONE_U(surface, !rock && paint->flatTurned);
          v->uv[1] = SCENE3D_GROUND_ONE_V(0.0f);
        } else if (paint->miniature && !rock) {
          /* A road's asphalt or a base's pad, drawn by the miniature look's own
             look as the ground round it is. */
          v->uv[0] = paint->blend[0];
          v->uv[1] = paint->blend[1];
        }
      } else if (paint->blended) {
        v->uv[0] = paint->blend[0];
        v->uv[1] = paint->blend[1];
      }
    }
    if (shore) {
      /* For the miniature look's beaches and banks: how far the place stands
         over the water beside it (shoreAbove). */
      float said = shoreAbove(&t[i]->s, t[i]->pos[1]);
      /* For the plain look's wet band every corner of a triangle by the
         sea is told as the sea's, a dry one too: between a corner told as
         the sea's and one that is not, what the drawer reads would pass
         through the heights of the band and draw a dark line across level
         ground. */
      if (bySea && !(gShore && paint->miniature) && said < SHORE_ABOVE_SEA) {
        said += SHORE_ABOVE_SEA;
      }
      out->verts[out->vertCount - 1].tag[1] = said;
    }
    if (paint->waterBed && gColours->riverDirt != 0 && !rock) {
      /* RiverBedDark: the bed and its bank wear the drawer's dirt, less
         how much of the place is the deep sea's, as its colour has it
         (softSolidColour): the deep sea's share alone darkens with depth
         (WaterAbsorption). */
      out->verts[out->vertCount - 1].tag[1] =
          SCENE3D_BED_DIRT - t[i]->s.sea;
    } else if (gColours->seaBedMark != 0 &&
               out->verts[out->vertCount - 1].tag[1] == 0.0f &&
               t[i]->s.wet > 0.0f && t[i]->s.sea > 0.0f &&
               t[i]->pos[1] < t[i]->s.water) {
      /* WaterAbsorption: ground under the deep sea that says nothing else
         says how much of it is the deep sea's, for the drawer, which
         darkens that alone with depth: not a crater's floor or a river's
         bed that lies as low. */
      out->verts[out->vertCount - 1].tag[1] = SCENE3D_BED_SEA - t[i]->s.sea;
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

/* How far the miniature look's water tells how far it lies from land, in
 * squares: anything further is open water. */
#define SHORE_REACH 4.0f

/* How far a point lies from the nearest square of land, seen, in squares, up
 * to SHORE_REACH: 0 on land. It depends on where the point is and nothing
 * else, so squares and chunks agree along their edges. */
static float shoreDistance(float x, float z) {
  int cx = (int)floorf(x), cz = (int)floorf(z), i, j;
  float best = SHORE_REACH;
  if (gShoreMap == NULL) return best;
  for (i = cx - (int)SHORE_REACH; i <= cx + (int)SHORE_REACH; i++) {
    for (j = cz - (int)SHORE_REACH; j <= cz + (int)SHORE_REACH; j++) {
      Scene3dGroundKind kind;
      float dx, dz, d;
      if (!inMap(i, j)) continue;
      kind = scene3dGroundKindOfTile(gShoreMap->tile[i][j]);
      if (kind == SCENE3D_GROUND_UNSEEN || isWater(kind)) continue;
      dx = x < (float)i ? (float)i - x : x > (float)(i + 1) ? x - (float)(i + 1) : 0.0f;
      dz = z < (float)j ? (float)j - z : z > (float)(j + 1) ? z - (float)(j + 1) : 0.0f;
      d = sqrtf(dx * dx + dz * dz);
      if (d < best) best = d;
    }
  }
  return best;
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
    if (gColours->waterTile != 0 && gColours->riverBankSlope <= 0.0f) {
      /* WaterTile On: the water is as deep as its kind right up to the
         land, as the 2D tile is one colour to its edge: no shallows and no
         foam over the bank. With a BankSlope the water is as deep as it
         is, clear over the shallows by the bank. */
      float river = depthOfKind(SCENE3D_GROUND_RIVER);
      float full = river + (depthOfKind(SCENE3D_GROUND_DEEP_SEA) - river) * sea;
      o->rgba[3] = SCENE3D_WATER_ALPHA(y - v->pos[1] > full ? y - v->pos[1]
                                                            : full);
    } else {
      o->rgba[3] = SCENE3D_WATER_ALPHA(y - v->pos[1]);
    }
    o->uv[0] = o->uv[1] = SCENE3D_UV_NONE;
    o->tag[0] = SCENE3D_TAG_NONE;
    /* In the miniature look, one more than how far the point lies from land,
       for the drawer's shallows; none with WaterTile On, whose water has no
       shallows. */
    o->tag[1] = gShore && gColours->waterTile == 0
                    ? 1.0f + shoreDistance(v->pos[0], v->pos[2])
                    : 0.0f;
    if (gColours->waterTile != 0 && gColours->riverDirt != 0) {
      /* Over a river's bed of dirt: how much of the water is the deep
         sea's, for how clear the drawer makes it (RiverOpacity). */
      o->tag[1] = SCENE3D_BED_DIRT - sea;
    }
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
      /* Beside a crater the ground bends along the crater's sill or bank,
         which needs every place along it. */
      if (n[i][j].crater) {
        if (known != NULL) *known = 0;
        return false;
      }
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
  /* Water whose distance from land the drawer reads is drawn square by
     square, so that no long triangle runs across its shallows. */
  if (gShore && out->own.water) {
    for (i = 0; i < 4; i++) {
      if (shoreDistance((float)(mx + (i & 1)), (float)(my + (i >> 1))) <
          SHORE_REACH) {
        return false;
      }
    }
  }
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

/* The solid surface at a point. */
static float softHeightAt(const SoftCtx *ctx, float x, float z) {
  SoftSample s;
  softEval(ctx, x, z, &s);
  return s.y;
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
  if (paint->crater || gFloodNow != NULL) return;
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
  if (level && !paint->crater && gFloodNow == NULL && (stripsX || stripsZ)) {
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
      if (gFloodNow != NULL) {
        /* Cut as the ground as it is now is cut, whichever this is. */
        SoftCtx now = *ctx;
        float y[4];
        int c;
        now.om = gFloodNow;
        now.heights = gFloodNowHeights;
        now.kept = NULL;
        now.keptPlain = NULL;
        for (c = 0; c < 4; c++) {
          y[c] = softHeightAt(&now, q[c]->pos[0], q[c]->pos[2]);
        }
        nearer = fabsf(y[0] - y[2]) <= fabsf(y[1] - y[3]);
      } else {
        nearer = fabsf(q[0]->pos[1] - q[2]->pos[1]) <=
                 fabsf(q[1]->pos[1] - q[3]->pos[1]);
      }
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
      /* A crater holds no water: where it opens onto water its sill keeps
         the water on the water's own square. */
      if (!paint->crater) ok = ok && softWater(out, q, 4, NULL, 0);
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

/* What part of a building the vertices from first on are, for the drawer's
 * weathering in the miniature look: kept in tag[1] of a vertex whose material
 * is its normal's length, where nothing else is kept, and read by
 * scene3d.frag.hlsl (U_PART_* there). A vertex that names its material in
 * its tag is left alone. */
#define U_PART_WALL  1.0f  /* a building's face, its reveals and gables */
#define U_PART_TOP   2.0f  /* a coping, a parapet or the top of a wall */
#define U_PART_STONE 3.0f  /* dressed stone: sills, lintels, quoins, steps */
#define U_PART_GLASS 4.0f
#define U_PART_FRAME 5.0f  /* a window's frame */
#define U_PART_DOOR  6.0f
#define U_PART_ROOF  16.0f /* a flat roof, plus 1, 2, 4 and 8 for a parapet
                              along its west, east, north and south side */
#define U_PART_TILES 8.0f  /* a pitched roof, its lips and ridge */
#define U_PART_KIT   9.0f  /* what stands on a flat roof */
#define U_PART_FORT  10.0f /* the face of a wall one square thick */
#define U_PART_BREACH 12.0f /* the face of a wall broken down to a stump */
#define U_PART_CORE   13.0f /* the broken brick and mortar inside a wall,
                               where it is broken */
#define U_PART_RUBBLE 14.0f /* broken brick fallen from a wall, heaped or
                               strewn */

/* The building's own height, in SCENE3D_HEIGHT_STEP, which the part carries
 * too, U_PART_STEP times over, so that the drawer knows how high over its
 * foot a point of the building is. */
#define U_PART_STEP 32.0f
/* A skin's piece weathered less than the 3D view's own buildings carries, after
 * its part, U_PART_LESS_FROM plus U_PART_LESS times how much less: up to
 * U_PART_LESS_FROM + U_PART_LESS for none, and nothing for as much
 * (scene3d.frag.hlsl). */
#define U_PART_LESS_FROM 0.02f
#define U_PART_LESS      0.38f

/* What scene3dGroundCapturePiece asks for while it builds, NULL otherwise:
 * every piece is then given, and taken with nothing put in but the one it
 * asks for, which the square builds itself from gCaptureStart on. */
static GROUND_THREAD const Scene3dGroundCapture *gCapture = NULL;
static GROUND_THREAD bool gCaptureHit = false;
static GROUND_THREAD uint32_t gCaptureStart = 0;
static GROUND_THREAD uint32_t gCaptureEnd = 0;
static GROUND_THREAD int gCaptureTurn = 0;
static GROUND_THREAD float gCaptureZ0 = 0.0f, gCaptureZ1 = 1.0f;

/* ---- a skin's building pieces ----
 *
 * Where a skin gives a piece (scene3d_pieces.h), the square takes it in
 * place of the part of itself the piece stands in for. Whether it does is
 * known from the record's piece set while the square is built; the piece
 * itself is put in after the rest of the square (piecesFlush), so that what
 * the square marks on its own vertices as it goes (markOne, ultraPart) is
 * never marked on a piece's. */

/* What the lot of a building gives the pieces on its squares: the colour of
 * each class, the choices it made and those of where the piece goes, its
 * parapet and its walls' material (scene3d_pieces.h). */
typedef struct PieceLot {
  Rgb      colour[SCENE3D_PIECE_CLASSES]; /* [SCENE3D_PIECE_CLASS_TEAM] is
                                             not read */
  uint32_t choices;  /* SCENE3D_PIECE_CHOICE bits */
  float    parapet;
  float    wallMaterial;
} PieceLot;

/* Where a piece goes on a square. */
typedef struct PiecePlace {
  int     turn;     /* quarter turns clockwise seen from above, 0 facing
                       north */
  float   baseY;    /* the square's own height: the piece's y 0 */
  float   lowY;     /* the lowest ground round the square, where its
                       footing reaches */
  bool    rims;     /* its _rim points take rimWest and rimEast */
  float   rimWest;  /* over baseY, at the piece's x 0 and x 1 */
  float   rimEast;
  float   z0, z1;   /* the piece's z 0..1 drawn from z0 to z1 before it is
                       turned: 0 and 1 but for a spill strip */
  PieceLot lot;     /* what its coloured parts take, and its choices */
  int     roofBits; /* a flat roof's parapets, as U_PART_ROOF has them */
  uint8_t tint[4];
} PiecePlace;

/* A piece waiting for the rest of its square, with the ground it may lie
   on. */
typedef struct PieceJob {
  int        piece;
  uint32_t   hash;
  int        mx, my;
  PiecePlace place;
  bool       haveGround;
  SoftCtx    ground;
} PieceJob;

#define PIECE_QUEUE 48
static GROUND_THREAD PieceJob gPieceJobs[PIECE_QUEUE];
static GROUND_THREAD int gPieceJobCount = 0;

/* The way a square's side i (kEdges order: north, south, east, west) faces,
 * as quarter turns from north. */
static const int kSideTurn[4] = { 0, 2, 1, 3 };

/* Whether the skin gives a piece, for the chunk being built. */
static bool pieceGiven(int piece) {
  if (gCapture != NULL) return piece >= 0 && piece < SCENE3D_PIECES;
  return gPieces != NULL && piece >= 0 && piece < SCENE3D_PIECES &&
         gPieces->variants[piece] > 0;
}

static void pieceAt(PiecePlace *pl, int turn, float baseY, float lowY,
                    const PieceLot *lot, const uint8_t tint[4]) {
  memset(pl, 0, sizeof(*pl));
  pl->turn = turn & 3;
  pl->baseY = baseY;
  pl->lowY = lowY;
  pl->z1 = 1.0f;
  pl->lot = *lot;
  memcpy(pl->tint, tint, 4);
}

/* The plain look's lot: the skin's colours for its buildings, no choices,
 * its parapet over every roof (none for a wall, parapet 0) and walls of
 * masonry. */
static void plainPieceLot(PieceLot *lot, float parapet) {
  const Rgb kGlass = PALRGB(GLASS);
  const Rgb kDoor = PALRGB(DOOR_RED);
  memset(lot, 0, sizeof(*lot));
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_WALL], gColours->wall, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_STONE], gColours->wallTop, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_ROOF], gColours->roof, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_GLASS], kGlass, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_DOOR], kDoor, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_FOOT], gColours->wallFoot, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_RUIN], gColours->halfWall, 3);
  lot->parapet = parapet;
  lot->wallMaterial = SCENE3D_MATERIAL_MASONRY;
}

static bool addPieceNow(Scene3dMesh *out, GroundScratch *scratch,
                        const PieceJob *job);

/* Lists the smoke of the chimney on square (mx, my) beside the chunk, from
 * (x, y, z), where the chunk is built with its list and the layout's share
 * says that chimney smokes (scene3d_chimney.h). */
static void noteChimneySmoke(GroundScratch *scratch, int mx, int my, float x,
                             float y, float z) {
  Scene3dGroundImages *images = scratch->images;
  if (images == NULL || gCapture != NULL ||
      images->smokeCount >= SCENE3D_GROUND_SMOKE_MAX ||
      !scene3dChimneySmokes(mx, my, gLayout->chimneySmoke)) {
    return;
  }
  images->smoke[images->smokeCount][0] = x;
  images->smoke[images->smokeCount][1] = y;
  images->smoke[images->smokeCount][2] = z;
  images->smokeCount++;
}

/* The model builder's param for the variant of piece hash picks. */
static int pieceParam(int piece, uint32_t hash) {
  return piece * SCENE3D_PIECE_VARIANTS +
         (int)(hash % (uint32_t)gPieces->variants[piece]);
}

/* Takes piece at pl for square (mx, my) where the skin gives it and the
 * model builder builds it: true, and the square builds nothing of its own
 * there. hash picks the variant. A piece that lies on the ground is laid
 * over ctx's. One the builder lacks for now is taken and put in when the
 * chunk is built again (callModel). */
static bool pieceTake(Scene3dMesh *out, GroundScratch *scratch, int piece,
                      uint32_t hash, int mx, int my, const PiecePlace *pl,
                      const SoftCtx *ctx, bool *ok) {
  PieceJob *job;
  unsigned image = 0;
  int got, ref;
  if (gCapture != NULL) {
    /* Capturing: the one asked for is built by the square from here on;
       every other is taken with nothing put in. */
    if (!gCaptureHit && piece == gCapture->piece && mx == gCapture->mx &&
        my == gCapture->my &&
        (gCapture->turn < 0 || gCapture->turn == pl->turn)) {
      gCaptureHit = true;
      gCaptureStart = out->vertCount;
      gCaptureTurn = pl->turn;
      gCaptureZ0 = pl->z0;
      gCaptureZ1 = pl->z1;
      (void)ctx;
      return false;
    }
    return true;
  }
  if (!pieceGiven(piece)) return false;
  scene3dMeshClear(&scratch->piece);
  scene3dMeshClear(&scratch->pieceRef);
  got = callModel(&scratch->piece, SCENE3D_GLTF_PIECE,
                  pieceParam(piece, hash), NULL,
                  scratch->images != NULL ? &image : NULL);
  ref = callModel(&scratch->pieceRef, SCENE3D_GLTF_PIECE_REF,
                  pieceParam(piece, hash), NULL, NULL);
  if (got == MODEL_FAILED) return false;
  if (got == MODEL_WANTED || ref == MODEL_WANTED) return true;
  if (gPieceJobCount >= PIECE_QUEUE) {
    /* No room to wait: put in now. */
    PieceJob now;
    memset(&now, 0, sizeof(now));
    now.piece = piece;
    now.hash = hash;
    now.mx = mx;
    now.my = my;
    now.place = *pl;
    now.haveGround = ctx != NULL;
    if (ctx != NULL) now.ground = *ctx;
    if (!addPieceNow(out, scratch, &now)) *ok = false;
    return true;
  }
  job = &gPieceJobs[gPieceJobCount++];
  memset(job, 0, sizeof(*job));
  job->piece = piece;
  job->hash = hash;
  job->mx = mx;
  job->my = my;
  job->place = *pl;
  job->haveGround = ctx != NULL;
  if (ctx != NULL) job->ground = *ctx;
  return true;
}

/* Past any flags or class and weathering code the read of a piece gives a
 * vertex, and past any choice mask (a uint32_t): pieceRefOf reads nothing
 * from a number this big or bigger. */
#define PIECE_REF_MOST  16777216.0f
#define PIECE_REF_MASKS 4294967296.0f

/* What the read of a piece for its shades says of its vertex i
 * (scene3dGltfReadRims): its flags (1 rim, 2 parapet), its colour class
 * (SCENE3D_PIECE_CLASSES for none), its weathering word and whether it shows
 * where `choices` hold. With no such read, none, the piece's own class, no
 * word, and it shows. A number that is not finite or is out of range is
 * read as none. */
static void pieceRefOf(const Scene3dMesh *r, bool shades, uint32_t i,
                       uint32_t choices, int *flags, int *cls, int *weather,
                       bool *shows) {
  const Scene3dVertex *v;
  *flags = 0;
  *cls = SCENE3D_PIECE_CLASS_TEAM;
  *weather = SCENE3D_PIECE_WEATHER_UNNAMED;
  *shows = true;
  if (!shades) return;
  v = &r->verts[i];
  /* Both tests fail for NaN, and the upper one for infinity, so each number
     converted fits the type it is converted to. */
  if (v->uv[0] > 0.5f && v->uv[0] < PIECE_REF_MOST) {
    *flags = (int)(v->uv[0] + 0.5f);
  }
  if (v->uv[1] > 0.5f && v->uv[1] < PIECE_REF_MOST) {
    int code = (int)(v->uv[1] + 0.5f);
    *cls = code % 32;
    *weather = code / 32;
    if (*cls > SCENE3D_PIECE_CLASSES) *cls = SCENE3D_PIECE_CLASS_TEAM;
    if (*weather >= SCENE3D_PIECE_WEATHERS) {
      *weather = SCENE3D_PIECE_WEATHER_UNNAMED;
    }
  }
  if (v->tag[0] >= 0.0f && v->tag[0] < PIECE_REF_MASKS && v->tag[1] >= 0.0f &&
      v->tag[1] < PIECE_REF_MASKS) {
    *shows = scene3dPieceShows((uint32_t)v->tag[0], (uint32_t)v->tag[1],
                               choices);
  }
}

/* How far under the highest point of a skin's chimney, or of its _smoke
 * parts, a point still counts as at its top. */
#define PIECE_SMOKE_TOP 0.02f

/* Lists the smoke of a skin's chimney the job just put in, where it smokes:
 * from the middle of the highest points of its _smoke parts, or of the
 * whole piece where it has none, as they were put in (dest's vertices by
 * scratch->pieceMap, UINT32_MAX for one left out). */
static void pieceChimneySmoke(GroundScratch *scratch, const PieceJob *job,
                              const Scene3dMesh *dest, const Scene3dMesh *m,
                              const Scene3dMesh *r, bool shades) {
  float top[2] = {-1.0e9f, -1.0e9f};
  float sum[3] = {0.0f, 0.0f, 0.0f};
  int n = 0, use;
  uint32_t i;
  bool named = false;
  /* The highest point of the whole piece and of its _smoke parts. */
  for (i = 0; i < m->vertCount; i++) {
    int flags, cls, weather;
    bool shows;
    float y;
    if (scratch->pieceMap[i] == UINT32_MAX) continue;
    pieceRefOf(r, shades, i, job->place.lot.choices, &flags, &cls, &weather,
               &shows);
    y = dest->verts[scratch->pieceMap[i]].pos[1];
    if (y > top[0]) top[0] = y;
    if ((flags & 4) != 0) {
      named = true;
      if (y > top[1]) top[1] = y;
    }
  }
  use = named ? 1 : 0;
  for (i = 0; i < m->vertCount; i++) {
    int flags, cls, weather;
    bool shows;
    const float *p;
    if (scratch->pieceMap[i] == UINT32_MAX) continue;
    pieceRefOf(r, shades, i, job->place.lot.choices, &flags, &cls, &weather,
               &shows);
    if (named && (flags & 4) == 0) continue;
    p = dest->verts[scratch->pieceMap[i]].pos;
    if (p[1] < top[use] - PIECE_SMOKE_TOP) continue;
    sum[0] += p[0];
    sum[2] += p[2];
    n++;
  }
  if (n == 0) return;
  noteChimneySmoke(scratch, job->mx, job->my, sum[0] / (float)n, top[use],
                   sum[2] / (float)n);
}

/* Puts one piece in: from the model builder, turned, stood on the square or
 * laid on its ground, its footing stretched, its rims met, its parapet
 * raised, its coloured parts coloured and the parts its lot's choices leave
 * out left out. False only where memory ran out. A piece the builder lacks
 * for now is left out and the chunk built again (callModel); one it builds
 * nothing for is left out. */
/* WallBricks On (Scene3dGroundColours.wallBricks): lays the piece's image
 * on a face the skin marked as brick (its u SCENE3D_PIECE_BRICK_U or more)
 * by where the face lies in the world, a square of the world to the
 * image, so that the 2D tile's bricks run on unbroken from one piece to
 * the next whichever way each was turned. v is a vertex already placed:
 * its normal turned and its height the world's; tx and tz are where it
 * lies in its square, east and south.
 *   - An upright face: u along it, v down it. u is chosen by which way the
 *     face looks, so that walking round a building with it on the right,
 *     u always grows, and where two faces meet at a corner, inside or
 *     outside, one brick follows the other with no break in the pattern.
 *   - A slope looking south, as the 2D tiles chequer only that one: the
 *     image laid flat from above, as the 2D tile lies.
 *   - Any other marked face (a slope looking north, east or west, which
 *     the 2D tiles draw plain): the place the skin gave it, its u less
 *     SCENE3D_PIECE_BRICK_U.
 * The drawer takes a coordinate below 0 for none, so each is moved up by
 * BRICK_LIFT, a whole number of repeats of the image: the bricks only
 * change every sixteenth of a repeat, and every whole repeat is sixteen of
 * them, an even number, so the pattern is the same. */
#define BRICK_LIFT 64.0f
static void pieceBrickUv(Scene3dVertex *v, float tx, float tz) {
  float nx = v->normal[0], ny = v->normal[1], nz = v->normal[2];
  float len = sqrtf(nx * nx + ny * ny + nz * nz);
  if (len > 0.0f) {
    nx /= len;
    ny /= len;
    nz /= len;
  }
  if (fabsf(ny) < 0.5f) {
    float u;
    if (fabsf(nz) >= fabsf(nx)) {
      u = nz < 0.0f ? tx + tz : tz - tx;
    } else {
      u = nx > 0.0f ? tx + tz : -(tx + tz);
    }
    v->uv[0] = BRICK_LIFT + u;
    v->uv[1] = BRICK_LIFT - v->pos[1];
  } else if (ny > 0.0f && nz > 0.0f && nz > fabsf(nx)) {
    v->uv[0] = BRICK_LIFT + tx;
    v->uv[1] = BRICK_LIFT + tz;
  } else {
    v->uv[0] -= SCENE3D_PIECE_BRICK_U;
  }
}

static bool addPieceNow(Scene3dMesh *out, GroundScratch *scratch,
                        const PieceJob *job) {
  const PiecePlace *pl = &job->place;
  const PieceLot *lot = &pl->lot;
  Scene3dMesh *m = &scratch->piece, *r = &scratch->pieceRef, *dest;
  unsigned image = 0;
  int param, got, ref, own = scene3dPieceColour(job->piece);
  bool shades, lies;
  float lowest = 0.0f, across = pl->z1 - pl->z0;
  float ownWest = 0.0f, ownEast = 0.0f;
  float lift = lot->parapet - SCENE3D_PIECE_PARAPET;
  /* The weathering, where the skin has it: the building's own height, and
     how much less than the 3D view's own it shows, after the part
     (scene3d.frag.hlsl). */
  bool weathered = gMiniature && gLayout->pieceWeathering != 0;
  /* Unweathered, a building's piece is drawn as it is: marked as no part of
     a building, which the drawer would otherwise take its masonry for a
     wreck's. Wrecks, spill and rubble are left to be taken so. */
  bool asItIs = gMiniature && !weathered &&
                job->piece < SCENE3D_PIECE_WRECK_FLOOR;
  float steps = scene3dPieceLies(job->piece)
                    ? 0.0f
                    : floorf(pl->baseY / SCENE3D_HEIGHT_STEP + 0.5f);
  float less = gLayout->pieceWeatheringAmount >= 1.0f
                   ? 0.0f
                   : U_PART_LESS_FROM +
                         U_PART_LESS * (1.0f - gLayout->pieceWeatheringAmount);
  uint32_t i, kept = 0;

  if (!pieceGiven(job->piece)) return true;
  param = pieceParam(job->piece, job->hash);
  scene3dMeshClear(m);
  scene3dMeshClear(r);
  got = callModel(m, SCENE3D_GLTF_PIECE, param, NULL,
                  scratch->images != NULL ? &image : NULL);
  ref = callModel(r, SCENE3D_GLTF_PIECE_REF, param, NULL, NULL);
  if (got != MODEL_BUILT || ref == MODEL_WANTED) return true;
  shades = ref == MODEL_BUILT && r->vertCount == m->vertCount;
  lies = scene3dPieceLies(job->piece) && job->haveGround;
  dest = itemDest(out, scratch, m, &image);
  if (scratch->pieceMapCap < m->vertCount) {
    uint32_t *grown = (uint32_t *)realloc(scratch->pieceMap,
                                          m->vertCount * sizeof(uint32_t));
    if (grown == NULL) return false;
    scratch->pieceMap = grown;
    scratch->pieceMapCap = m->vertCount;
  }
  /* What shows, the lowest point of it, and the highest of its rims at
     each end. */
  for (i = 0; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    int flags, cls, weather;
    bool shows;
    pieceRefOf(r, shades, i, lot->choices, &flags, &cls, &weather, &shows);
    scratch->pieceMap[i] = shows ? 0u : UINT32_MAX;
    if (!shows) continue;
    kept++;
    if (p[1] < lowest) lowest = p[1];
    if ((flags & 1) != 0 && p[1] > 0.0f) {
      if (p[0] <= 0.02f && p[1] > ownWest) ownWest = p[1];
      if (p[0] >= 0.98f && p[1] > ownEast) ownEast = p[1];
    }
  }
  if (kept == 0) return true;
  if (!scene3dMeshReserve(dest, kept, m->indexCount)) return false;
  for (i = 0; i < m->vertCount; i++) {
    Scene3dVertex v = m->verts[i];
    float x = v.pos[0], y = v.pos[1], z = v.pos[2];
    float nx = v.normal[0], ny = v.normal[1], nz = v.normal[2];
    float tx, tz, tnx, tnz;
    uint8_t col[4];
    Rgb own3;
    const uint8_t *colour;
    int c, flags, cls, weather;
    bool shows;

    pieceRefOf(r, shades, i, lot->choices, &flags, &cls, &weather, &shows);
    if (!shows) continue;
    if (weathered && !SCENE3D_VERTEX_NAMED(&v)) {
      /* Weathered as the miniature look's own buildings, as their part
         says (U_PART_* and ultraPart), less by the skin's amount. */
      int part = scene3dPieceWeatherPart(
          weather != SCENE3D_PIECE_WEATHER_UNNAMED
              ? weather
              : scene3dPieceWeatherOf(job->piece, cls));
      if (part > 0) {
        if (part == (int)U_PART_ROOF) part += pl->roofBits;
        v.tag[1] = 1024.0f + (float)part + U_PART_STEP * steps + less;
      }
    } else if (asItIs && !SCENE3D_VERTEX_NAMED(&v) && v.tag[1] == 0.0f) {
      v.tag[1] = 1024.0f;
    }
    if (cls == SCENE3D_PIECE_CLASS_TEAM || cls >= SCENE3D_PIECE_CLASSES) {
      cls = own;
    }
    colour = lot->colour[cls];
    if ((flags & 1) != 0 && pl->rims && y > 0.0f) {
      /* Its top meets the neighbour's at each end, and nothing under it
         there stands higher; between, what stands over its foot rises or
         falls by as much, shared out along it. */
      if (x <= 0.02f && ownWest > 0.0f) {
        y = y >= ownWest - 1e-3f ? pl->rimWest : fminf(y, pl->rimWest);
      } else if (x >= 0.98f && ownEast > 0.0f) {
        y = y >= ownEast - 1e-3f ? pl->rimEast : fminf(y, pl->rimEast);
      } else if (y > SCENE3D_PIECE_RIM_FOOT && ownWest > 0.0f &&
                 ownEast > 0.0f) {
        float by = (1.0f - x) * (pl->rimWest - ownWest) +
                   x * (pl->rimEast - ownEast);
        y = fmaxf(SCENE3D_PIECE_RIM_FOOT, y + by);
      }
    }
    if ((flags & 2) != 0 && y > SCENE3D_WALL_HEIGHT + 0.01f) y += lift;
    if (cls == SCENE3D_PIECE_CLASS_WALL &&
        lot->wallMaterial != SCENE3D_MATERIAL_MASONRY) {
      /* The lot's wall in another material: its normal's length. */
      float len = sqrtf(nx * nx + ny * ny + nz * nz);
      if (len > SCENE3D_MATERIAL_MASONRY - 0.5f &&
          len < SCENE3D_MATERIAL_MASONRY + 0.5f) {
        nx *= lot->wallMaterial / len;
        ny *= lot->wallMaterial / len;
        nz *= lot->wallMaterial / len;
      }
    }
    if (pl->z0 != 0.0f || pl->z1 != 1.0f) {
      /* Squeezed along z: the normal by the inverse, its length (which
         names its material) kept. */
      float len = sqrtf(nx * nx + ny * ny + nz * nz), now;
      z = pl->z0 + across * z;
      if (across != 0.0f) nz /= across;
      now = sqrtf(nx * nx + ny * ny + nz * nz);
      if (now > 0.0f) {
        nx *= len / now;
        ny *= len / now;
        nz *= len / now;
      }
    }
    switch (pl->turn) {
      case 0:
        tx = x;
        tz = z;
        tnx = nx;
        tnz = nz;
        break;
      case 1:
        tx = 1.0f - z;
        tz = x;
        tnx = -nz;
        tnz = nx;
        break;
      case 2:
        tx = 1.0f - x;
        tz = 1.0f - z;
        tnx = -nx;
        tnz = -nz;
        break;
      default:
        tx = z;
        tz = 1.0f - x;
        tnx = nz;
        tnz = -nx;
        break;
    }
    if (lies) {
      y += softHeightIn(&job->ground, job->mx, job->my, tx, tz);
    } else if (y < 0.0f && lowest < 0.0f) {
      y = pl->baseY + (pl->baseY - pl->lowY) * (y / -lowest);
    } else {
      y += pl->baseY;
    }
    for (c = 0; c < 3; c++) {
      float rgb = (float)v.rgba[c];
      if (shades) {
        /* The coloured parts' shade, worked out from the two colours they
           were read in, white and black: the class's colour where white was
           itself, and moved towards white or black as the shade was. */
        float black = (float)r->verts[i].rgba[c];
        rgb = (float)colour[c] * (rgb - black) / 255.0f + black;
      }
      own3[c] = (uint8_t)(rgb >= 255.0f ? 255.0f : rgb < 0.0f ? 0.0f
                                                              : rgb + 0.5f);
    }
    shaded(col, own3, 1.0f, pl->tint);
    col[3] = v.rgba[3];
    v.pos[0] = (float)job->mx + tx;
    v.pos[1] = y;
    v.pos[2] = (float)job->my + tz;
    v.normal[0] = tnx;
    v.normal[1] = ny;
    v.normal[2] = tnz;
    if (gColours->wallBricks != 0 &&
        v.uv[0] >= SCENE3D_PIECE_BRICK_U) {
      pieceBrickUv(&v, tx, tz);
    }
    memcpy(v.rgba, col, 4);
    scratch->pieceMap[i] = dest->vertCount;
    dest->verts[dest->vertCount++] = v;
  }
  for (i = 0; i + 2 < m->indexCount; i += 3) {
    uint32_t a = scratch->pieceMap[m->indices[i]];
    uint32_t b = scratch->pieceMap[m->indices[i + 1]];
    uint32_t d = scratch->pieceMap[m->indices[i + 2]];
    if (a == UINT32_MAX || b == UINT32_MAX || d == UINT32_MAX) continue;
    dest->indices[dest->indexCount++] = a;
    dest->indices[dest->indexCount++] = b;
    dest->indices[dest->indexCount++] = d;
  }
  if (job->piece == SCENE3D_PIECE_ROOF_CHIMNEY) {
    pieceChimneySmoke(scratch, job, dest, m, r, shades);
  }
  return true;
}

/* Puts in the pieces the square just built took. */
static bool piecesFlush(Scene3dMesh *out, GroundScratch *scratch) {
  bool ok = true;
  int i;
  for (i = 0; i < gPieceJobCount && ok; i++) {
    ok = addPieceNow(out, scratch, &gPieceJobs[i]);
  }
  gPieceJobCount = 0;
  return ok;
}

/* The piece for a square of a wall by the sides it joins on to building
 * (joined[], kEdges order), and how far it is turned: wall_post for none,
 * wall_end for one, wall_straight for two across, wall_corner for two at a
 * corner, wall_t for three and wall_cross for four, each made as the
 * piece's table says. */
static int pieceOfWall(const bool joined[4], int *turn) {
  /* The sides clockwise from north, and each piece's sides as made. */
  static const int kClockwise[4] = { 0, 2, 1, 3 }; /* N, E, S, W */
  static const struct {
    int      piece;
    unsigned sides;
  } kShapes[6] = {
    { SCENE3D_PIECE_WALL_POST, 0x0u },     { SCENE3D_PIECE_WALL_END, 0x4u },
    { SCENE3D_PIECE_WALL_STRAIGHT, 0xAu }, { SCENE3D_PIECE_WALL_CORNER, 0x6u },
    { SCENE3D_PIECE_WALL_T, 0xEu },        { SCENE3D_PIECE_WALL_CROSS, 0xFu }
  };
  unsigned have = 0u;
  int k, t;
  for (k = 0; k < 4; k++) {
    if (joined[kClockwise[k]]) have |= 1u << k;
  }
  for (k = 0; k < 6; k++) {
    for (t = 0; t < 4; t++) {
      unsigned turned = ((kShapes[k].sides << t) | (kShapes[k].sides >> (4 - t))) & 0xFu;
      if (turned == have) {
        *turn = t;
        return kShapes[k].piece;
      }
    }
  }
  *turn = 0;
  return SCENE3D_PIECE_WALL_POST;
}

/* The corners of a square, clockwise from the north west, as quarter turns
 * of a piece made at the north west corner, and the two sides (kEdges) and
 * the square across it (next[4 + c]) that meet there. */
static const int kCornerSide[4][2] = { { 0, 3 }, { 0, 2 }, { 1, 2 }, { 1, 3 } };
static const int kCornerNext[4] = { 4, 5, 6, 7 };

/* The corner pieces of a building square: corner_outer where both sides at
 * a corner are open, corner_inner where both join on to building and the
 * square across the corner does not. */
static void pieceCorners(Scene3dMesh *out, GroundScratch *scratch, int mx,
                         int my, const bool open[8], float baseY, float lowY,
                         const PieceLot *lot, const uint8_t tint[4],
                         bool *ok) {
  int c;
  for (c = 0; c < 4; c++) {
    bool a = open[kCornerSide[c][0]], b = open[kCornerSide[c][1]];
    int piece = a && b               ? SCENE3D_PIECE_CORNER_OUTER
                : !a && !b && open[kCornerNext[c]] ? SCENE3D_PIECE_CORNER_INNER
                                                   : -1;
    PiecePlace pl;
    if (piece < 0) continue;
    pieceAt(&pl, c, baseY, lowY, lot, tint);
    pieceTake(out, scratch, piece, hashSquare(mx, my, 1621u + (uint32_t)c),
              mx, my, &pl, NULL, ok);
  }
}

/* The cells of a flat roof (the 3 by 3 of addBuilding and ultraFlatRoof)
 * that are a parapet: the piece for one and how far it is turned, the side
 * and corner pieces made along the north side and at the north west
 * corner. */
static int pieceOfParapet(int i, int j, int *turn) {
  if (i == 1) {
    *turn = j == 0 ? 0 : 2;
    return SCENE3D_PIECE_PARAPET_SIDE;
  }
  if (j == 1) {
    *turn = i == 0 ? 3 : 1;
    return SCENE3D_PIECE_PARAPET_SIDE;
  }
  *turn = i == 0 ? (j == 0 ? 0 : 3) : (j == 0 ? 1 : 2);
  return SCENE3D_PIECE_PARAPET_CORNER;
}

/* parapet_side, or parapet_hip_w or parapet_hip_e where the skin gives
 * them and the side's west or east end (as the piece is made, along the
 * north side) is an outside corner: the side at that end is open too.
 * open holds the sides' open flags in kEdges order (N, S, E, W), turn is
 * the side's quarter turns from north (pieceOfParapet). A block square
 * always joins on to building east or west of it, so at most one end of a
 * side is such a corner. */
static int parapetSideOf(int turn, const bool open[4]) {
  /* the corner cells clockwise from the north west: a turn of t puts the
     piece's west end at cell t and its east end at cell t + 1 */
  static const int kCell[4][2] = { { 0, 0 }, { 2, 0 }, { 2, 2 }, { 0, 2 } };
  int west = turn & 3, east = (turn + 1) & 3, k;
  bool outer[2];
  for (k = 0; k < 2; k++) {
    const int *c = kCell[k == 0 ? west : east];
    outer[k] = (c[0] == 0 ? open[3] : open[2]) &&
               (c[1] == 0 ? open[0] : open[1]);
  }
  if (outer[0] && pieceGiven(SCENE3D_PIECE_PARAPET_HIP_W)) {
    return SCENE3D_PIECE_PARAPET_HIP_W;
  }
  if (outer[1] && pieceGiven(SCENE3D_PIECE_PARAPET_HIP_E)) {
    return SCENE3D_PIECE_PARAPET_HIP_E;
  }
  return SCENE3D_PIECE_PARAPET_SIDE;
}

/* ---- buildings ---- */

#define WALL_BASE_COURSE 0.14f /* the darker band at a wall's foot */
#define ROOF_RIM         (gLayout->roofRim) /* how wide a roof's parapet is */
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

/* Whether a roof square of the plain look has something on it, by its hash:
 * one in five, built in (roofProps in Scene3dBuildings). */
static bool plainRoofThing(uint32_t h) {
  return (h % 5u) * 4u < (unsigned)gLayout->roofProps;
}

/* Something small on a building's roof, on the squares plainRoofThing picks
 * (one in five, built in) of those with roof all round them: a vent, a
 * skylight or a darker panel, each a low block well inside the square. */
static bool addRoofFurniture(Scene3dMesh *out, int mx, int my, float roofY,
                             const uint8_t tint[4]) {
  /* Each goes with the roof. */
  const Rgb kVentBuiltIn = PALRGB(PLAIN_VENT);
  const Rgb kSkylightBuiltIn = PALRGB(PLAIN_SKYLIGHT);
  const Rgb kPanelBuiltIn = PALRGB(PLAIN_PANEL);
  Rgb ventRgb, skylightRgb, panelRgb;
  uint32_t h = hashSquare(mx, my, 53u);
  float cx = 0.36f + 0.28f * hashUnit(h >> 4);
  float cz = 0.36f + 0.28f * hashUnit(h >> 11);
  unsigned faces = SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN;
  uint8_t col[4];

  if (!plainRoofThing(h)) return true;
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
static bool addBuilding(Scene3dMesh *out, GroundScratch *scratch, int mx,
                        int my, const GroundSquare *mine,
                        const GroundSquare next[8], const OverviewMap *om,
                        const uint8_t *heights, const Scene3dUvRect *uv,
                        const uint8_t tint[4]) {
  const float kCut[4] = { 0.0f, ROOF_RIM, 1.0f - ROOF_RIM, 1.0f };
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
  bool ok = true, surface = false;
  PiecePlace pl;
  PieceLot lot;
  int i, j;

  plainPieceLot(&lot, uv != NULL || wall ? 0.0f : ROOF_PARAPET);
  shaded(brickCol, gColours->wall, 1.0f, tint);
  shaded(baseCol, gColours->wallFoot, 1.0f, tint);
  shaded(capCol, gColours->wallTop, wall ? 0.93f : 1.0f, tint);
  for (i = 0; i < 8; i++) open[i] = !wallHidden(mine, &next[i], heights);
  if (wall) {
    /* A skin's piece for the wall square, as in the miniature look. */
    bool joined[4];
    int turn, piece;
    for (i = 0; i < 4; i++) joined[i] = !open[i];
    piece = pieceOfWall(joined, &turn);
    pieceAt(&pl, turn, baseY, lowY, &lot, tint);
    if (pieceTake(out, scratch, piece, hashSquare(mx, my, 1627u), mx, my, &pl,
                  NULL, &ok)) {
      return ok;
    }
  }
  for (i = 0; i < 4 && ok; i++) {
    uint32_t first = out->vertCount;
    if (!open[i]) continue;
    /* The plain look has no doors: every side is a skin's facade_bay. */
    pieceAt(&pl, kSideTurn[i], baseY, lowY, &lot, tint);
    if (!wall && pieceTake(out, scratch, SCENE3D_PIECE_FACADE_BAY,
                           hashSquare(mx, my, 791u + (uint32_t)i), mx, my,
                           &pl, NULL, &ok)) {
      continue;
    }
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
  /* A few tones of roof, each over a block of squares two by two, as
     strong as the skin's RoofTones (0 for one even colour). */
  shaded(roofCol, gColours->roof,
         1.0f + (kTone[hashSquare(mx >> 1, my >> 1, 59u) >> 7 & 3u] - 1.0f) *
                    gLayout->roofTones,
         tint);
  /* A skin's corners, roof surface and parapets, as in the miniature
     look. */
  pieceCorners(out, scratch, mx, my, open, baseY, lowY, &lot, tint, &ok);
  pieceAt(&pl, (int)(hashSquare(mx, my, 1641u) & 3u), baseY, lowY, &lot,
          tint);
  surface = pieceTake(out, scratch, SCENE3D_PIECE_ROOF_FLAT_MID,
                      hashSquare(mx, my, 1643u), mx, my, &pl, NULL, &ok);
  if (!any) {
    uint32_t first = out->vertCount;
    if (!surface) {
      ok = addCell(out, mx, my, roof, 0.0f, 0.0f, 1.0f, 1.0f, roofCol,
                   SCENE3D_MATERIAL_MASONRY);
      markOne(out, first, SCENE3D_SURFACE_ROOF, false, roofY);
    }
    pieceAt(&pl, (int)(hashSquare(mx, my, 1649u) & 3u), baseY, lowY, &lot,
            tint);
    if (ok && plainRoofThing(hashSquare(mx, my, 53u)) &&
        pieceTake(out, scratch, SCENE3D_PIECE_ROOF_PROP,
                  hashSquare(mx, my, 1651u), mx, my, &pl, NULL, &ok)) {
      return ok;
    }
    return ok && addRoofFurniture(out, mx, my, roofY, tint);
  }
  for (i = 0; i < 3 && ok; i++) {
    for (j = 0; j < 3 && ok; j++) {
      unsigned faces = SCENE3D_FACE_UP;
      uint32_t first = out->vertCount;
      int turn, piece;
      if (!raised[i][j] && surface) continue;
      if (raised[i][j]) {
        piece = pieceOfParapet(i, j, &turn);
        if (piece == SCENE3D_PIECE_PARAPET_SIDE) {
          piece = parapetSideOf(turn, open);
        }
        pieceAt(&pl, turn, baseY, lowY, &lot, tint);
        if (pieceTake(out, scratch, piece,
                      hashSquare(mx * 3 + i, my * 3 + j, 1647u), mx, my, &pl,
                      NULL, &ok)) {
          continue;
        }
      }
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

/* How many loose pieces lie where the built-in number is n: n times
 * rubbleAmount (Scene3dBuildings), to the nearest. */
static int rubbleCount(int n) {
  return (int)((float)n * gLayout->rubbleAmount + 0.5f);
}

/* As scene3dModelMine draws a mine's sign, the classic view's cross: two
 * bars along the square's diagonals, each MINE_SIGN_REACH from the middle to
 * its end and MINE_SIGN_HALF either side of its line. */
#define MINE_SIGN_REACH 0.45f
#define MINE_SIGN_HALF  0.085f

/* Whether a loose piece reaching `reach` round (x, z) on the map would lie
 * over the sign of a mine shown on the square there. Brick, stones and
 * rocks keep off it, so that the sign shows whole. */
static bool overMineSign(const OverviewMap *om, float x, float z,
                         float reach) {
  int sx = (int)floorf(x), sz = (int)floorf(z);
  float dx, dz, a, b;
  if (om == NULL || !inMap(sx, sz) ||
      (om->flags[sx][sz] & OVERVIEW_F_MINE) == 0) {
    return false;
  }
  dx = x - (float)sx - 0.5f;
  dz = z - (float)sz - 0.5f;
  /* Along one diagonal and along the other. */
  a = (dx + dz) * 0.70711f;
  b = (dz - dx) * 0.70711f;
  return (fabsf(a) <= MINE_SIGN_REACH + reach &&
          fabsf(b) <= MINE_SIGN_HALF + reach) ||
         (fabsf(b) <= MINE_SIGN_REACH + reach &&
          fabsf(a) <= MINE_SIGN_HALF + reach);
}

/* Broken masonry lying on a rubble square: a handful of small blocks, each
 * turned and sized by the square, none of them on a mine's sign. */
static bool addRubbleBlocks(Scene3dMesh *out, GroundScratch *scratch, int mx,
                            int my, const float corner[4],
                            const SoftCtx *soft, const uint8_t tint[4]) {
  /* Broken wall, so they go with the wall. */
  const Rgb kBlockBuiltIn[3] = { PALRGB(PLAIN_BLOCK_BRICK),
                                 PALRGB(PLAIN_BLOCK_STONE),
                                 PALRGB(PLAIN_BLOCK_DARK) };
  Rgb blockRgb[3];
  bool ok = true;
  int b;

  for (b = 0; b < 3; b++) {
    follow(blockRgb[b], kBlockBuiltIn[b], kBuiltIn.wall, gColours->wall);
  }

  for (b = 0; b < rubbleCount(7) && ok; b++) {
    uint32_t hb = hashSquare(mx, my, 211u + (uint32_t)b);
    float fx = 0.14f + 0.72f * hashUnit(hb);
    float fz = 0.14f + 0.72f * hashUnit(hb >> 7);
    float half = 0.05f + 0.07f * hashUnit(hb >> 13);
    float tall = 0.05f + 0.11f * hashUnit(hb >> 3);
    float lo[3], hi[3];
    uint8_t col[4];

    /* Turned any way, a block reaches as far as its corners. */
    if (overMineSign(scratch->signs, (float)mx + fx, (float)my + fz,
                     half * 1.23f)) {
      continue;
    }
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

/* ---- buildings, wrecks and rubble in the miniature look ----
 *
 * Built in place of the above when the chunk is built for the miniature look
 * (gMiniature), painted ground alone. Every choice comes from a hash of map
 * positions, so a square is built the same every time and for every player.
 *
 * Building squares are grouped into lots of two to four squares a side
 * (ultraLotKey); the squares of one lot share a brick, a roof and the way
 * their windows are set, so a run of squares reads as a few larger
 * buildings side by side. A building still stands SCENE3D_WALL_HEIGHT to its
 * roof; a parapet, a ridge or what stands on a roof is all that rises over
 * it. A square in a line of building one square thick and wallRun or more
 * long (five, built in) is a wall, and has no windows. The rules
 * (Scene3dBuildings) are the skin's.
 *
 * A half building is a wreck: its walls along every open side broken down
 * to a jagged rim whose height at each corner of the map's grid comes from
 * that corner alone, so the rims of neighbouring wrecks meet; the floor
 * inside, a heap of what fell, the roof come down, burnt beams, scorched
 * tops, and loose bricks and slabs spilling at its foot. */

/* Heights over a building's own height. */
#define U_PLINTH      0.12f /* the darker band at a wall's foot */
#define U_LOW_SILL    0.20f
#define U_LOW_HEAD    0.42f
#define U_DOOR_HEAD   0.47f
#define U_COURSE_LO   0.50f
#define U_COURSE_HI   0.54f
#define U_HIGH_SILL   0.61f
#define U_HIGH_HEAD   0.84f
#define U_RECESS      0.045f /* how deep a window or door is set in */
#define U_COPING      0.055f /* the stone along a wall's top */
#define U_STAND_OUT   0.018f /* how far a sill, course or coping stands out */
#define U_RIDGE       0.24f  /* a pitched roof's ridge over its eaves */
#define U_WRECK_WALL  0.11f  /* how thick a wreck's walls are */
#define U_WRECK_TOP   0.74f  /* the most a wreck's rim stands */
#define U_SPILL       0.15f  /* how far rubble lies past a wreck's side, built
                                in (rubbleSpill in Scene3dBuildings) */
#define U_PIECES_MAX  40
/* The storey the heights of a building's windows and course above were set
 * out on: half the building, two to it. A building of more or fewer
 * storeys (storeys in Scene3dBuildings) has each of them laid out the same,
 * scaled to its own storey. */
#define U_STOREY      0.5f

/* How tall a storey of a building is, and how much the heights set out on
 * U_STOREY are scaled for it: exactly 1 for the built-in two. */
static float ultraStorey(void) {
  return SCENE3D_WALL_HEIGHT / (float)gLayout->storeys;
}

static float ultraStoreyScale(void) { return ultraStorey() / U_STOREY; }

/* A height in storey `row` (0 the lowest) of a building, over its foot: one
 * of the lowest storey's (U_LOW_SILL and the rest) for row 0, or of the
 * upper's for any other, each scaled to the storey. */
static float ultraInStorey(int row, float lowest, float upper) {
  float k = ultraStoreyScale();
  if (row == 0) return lowest * k;
  return (float)row * ultraStorey() + (upper - U_STOREY) * k;
}

/* The course under storey `row`, from its foot to its top, row 1 and up. */
static float ultraCourseLo(int row) {
  return ultraInStorey(row, U_COURSE_LO, U_COURSE_LO);
}

static float ultraCourseHi(int row) {
  return ultraInStorey(row, U_COURSE_HI, U_COURSE_HI);
}

/* A building's look, the same for every square of its lot. */
typedef struct ULook {
  Rgb     brick;
  Rgb     stone;
  Rgb     roof;
  float   wallMaterial;
  int     roofKind; /* U_ROOF_* */
  float   parapet;
  int     windows;  /* to a side of a square: 1 or 2 */
  float   winWide;
  bool    course;
  bool    quoins;
  bool    lintels;
  float   grime;    /* how dark the foot and the stains under the sills */
  uint8_t glass[3];
  uint8_t door[3];
} ULook;

#define U_ROOF_FLAT   0
#define U_ROOF_TANK   1
#define U_ROOF_PITCH  2
#define U_ROOF_HUT    3

/* The column (or row) of the map the lot holding column `at` starts at.
 * Every lotSizeMax-th column starts one, and one column in lotSplit between
 * those (about one in three, built in) where that leaves no lot narrower
 * than lotSizeMin; so no lot is wider than lotSizeMax (four, built in). */
static int ultraLotStart(int at, uint32_t salt) {
  int most = gLayout->lotSizeMax, least = gLayout->lotSizeMin;
  int from = at - at % most, last = from, c;
  for (c = from + 1; c <= at; c++) {
    if (c - last >= least && from + most - c >= least &&
        hashSquare(c, 0, salt) % (uint32_t)gLayout->lotSplit == 0u) {
      last = c;
    }
  }
  return last;
}

/* The key of the lot a square is in. */
static uint32_t ultraLotKey(int mx, int my) {
  return hashSquare(ultraLotStart(mx, 401u), ultraLotStart(my, 409u), 419u);
}

static void ultraLook(ULook *look, uint32_t key) {
  /* Brick, brown, orange, buff, grey, dark and render, each going with the
     wall's colour; and the roofs with the roof's. */
  /* All of them the palette's (scene3d_palette.h). */
  const Rgb kBrick[7] = { PALRGB(BRICK),
                                 PALRGB(BRICK_DARK),
                                 PALRGB(ROOF_TERRACOTTA),
                                 PALRGB(BRICK_BUFF),
                                 PALRGB(STONE),
                                 PALRGB(BRICK_BURNT),
                                 PALRGB(RENDER) };
  const Rgb kStone[3] = { PALRGB(STONE_LIGHT),
                                 PALRGB(CONCRETE),
                                 PALRGB(RENDER) };
  const Rgb kFlat[4] = { PALRGB(DUST),
                                PALRGB(ROOF_FELT),
                                PALRGB(CONCRETE),
                                PALRGB(RUBBLE) };
  const Rgb kPitch[3] = { PALRGB(ROOF_TERRACOTTA),
                                 PALRGB(ROOF_SLATE),
                                 PALRGB(BRICK_DARK) };
  const uint8_t kGlass[3][3] = { PALRGB(GLASS),
                                        PALRGB(GLASS_GREY),
                                        PALRGB(GLASS_DARK) };
  const uint8_t kDoor[4][3] = { PALRGB(DOOR_RED),
                                       PALRGB(DOOR_GREEN),
                                       PALRGB(DOOR_BLUE),
                                       PALRGB(WOOD) };
  const Scene3dBuildings *rules = gLayout;
  unsigned flat = (unsigned)rules->flatRoofs;
  unsigned tank = flat + (unsigned)rules->tankRoofs;
  unsigned pitch = tank + (unsigned)rules->pitchedRoofs;
  unsigned roofs = pitch + (unsigned)rules->hutRoofs;
  unsigned tone = key % 7u;
  unsigned kind = roofs > 0u ? (key >> 4) % roofs : 0u;
  float shade = 0.94f + 0.12f * hashUnit(key >> 7);
  Rgb own;
  int c;

  for (c = 0; c < 3; c++) {
    float v = (float)kBrick[tone][c] * shade;
    own[c] = (uint8_t)(v > 255.0f ? 255.0f : v);
  }
  follow(look->brick, own, kBuiltIn.wall, gColours->wall);
  follow(look->stone, kStone[(key >> 11) % 3u], kBuiltIn.wallTop,
         gColours->wallTop);
  look->wallMaterial = tone == 6u ? SCENE3D_MATERIAL_PLAIN
                                  : SCENE3D_MATERIAL_MASONRY;
  look->roofKind = roofs == 0u || kind < flat ? U_ROOF_FLAT
                   : kind < tank                ? U_ROOF_TANK
                   : kind < pitch               ? U_ROOF_PITCH
                                                : U_ROOF_HUT;
  if (look->roofKind == U_ROOF_PITCH) {
    follow(look->roof, kPitch[(key >> 21) % 3u], kBuiltIn.roof,
           gColours->roof);
  } else {
    follow(look->roof, kFlat[(key >> 21) % 4u], kBuiltIn.roof,
           gColours->roof);
  }
  look->parapet = 0.05f + 0.10f * hashUnit(key >> 9);
  look->windows = 1 + (int)((key >> 13) & 1u);
  look->winWide = look->windows == 1 ? 0.24f + 0.08f * hashUnit(key >> 3)
                                     : 0.15f + 0.05f * hashUnit(key >> 3);
  look->course = ((key >> 15) & 1u) != 0u;
  look->quoins = (key >> 16) % 3u == 0u;
  look->lintels = ((key >> 18) & 1u) != 0u;
  look->grime = 0.3f + 0.7f * hashUnit(key >> 19);
  memcpy(look->glass, kGlass[(key >> 24) % 3u], 3);
  memcpy(look->door, kDoor[(key >> 26) % 4u], 3);
  if (gCapture != NULL && gCapture->haveLook) {
    const Scene3dGroundPieceLook *want = &gCapture->look;
    memcpy(look->brick, want->brick, 3);
    memcpy(look->stone, want->stone, 3);
    memcpy(look->roof, want->roof, 3);
    memcpy(look->glass, want->glass, 3);
    memcpy(look->door, want->door, 3);
    look->wallMaterial = SCENE3D_MATERIAL_MASONRY;
    look->roofKind = want->roofKind;
    look->parapet = want->parapet;
    look->windows = want->windows;
    look->winWide = want->winWide;
    look->course = want->course;
    look->quoins = want->quoins;
    look->lintels = want->lintels;
    look->grime = want->grime;
  }
}

/* The pieces' lot of a building of the miniature look (PieceLot): its
 * colours, its choices and its walls' material, its parapet `parapet` (0
 * for none). */
static void ultraPieceLot(PieceLot *lot, const ULook *look, float parapet) {
  memset(lot, 0, sizeof(*lot));
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_WALL], look->brick, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_STONE], look->stone, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_ROOF], look->roof, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_GLASS], look->glass, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_DOOR], look->door, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_FOOT], look->brick, 3);
  memcpy(lot->colour[SCENE3D_PIECE_CLASS_RUIN], look->brick, 3);
  if (look->windows == 2) lot->choices |= SCENE3D_PIECE_CHOICE(WIN2);
  if (look->course) lot->choices |= SCENE3D_PIECE_CHOICE(COURSE);
  if (look->lintels) lot->choices |= SCENE3D_PIECE_CHOICE(LINTELS);
  if (look->quoins) lot->choices |= SCENE3D_PIECE_CHOICE(QUOINS);
  if (look->grime > 0.45f) lot->choices |= SCENE3D_PIECE_CHOICE(STAINS);
  if (look->wallMaterial != SCENE3D_MATERIAL_MASONRY) {
    lot->choices |= SCENE3D_PIECE_CHOICE(RENDER);
  }
  if (look->roofKind == U_ROOF_PITCH) {
    lot->choices |= SCENE3D_PIECE_CHOICE(PITCHED);
  } else if (look->roofKind == U_ROOF_TANK) {
    lot->choices |= SCENE3D_PIECE_CHOICE(TANKS);
  } else if (look->roofKind == U_ROOF_HUT) {
    lot->choices |= SCENE3D_PIECE_CHOICE(HUTS);
  }
  lot->parapet = parapet;
  lot->wallMaterial = look->wallMaterial;
}

static bool ultraSameLotAt(const OverviewMap *om, int ax, int ay, int bx,
                           int by) {
  return isBuildingAt(om, ax, ay) && isBuildingAt(om, bx, by) &&
         ultraLotKey(ax, ay) == ultraLotKey(bx, by);
}

static bool ultraSameLot(const GroundSquare *a, const GroundSquare *b) {
  return a->kind == SCENE3D_GROUND_BUILDING &&
         b->kind == SCENE3D_GROUND_BUILDING &&
         ultraLotKey(a->mx, a->my) == ultraLotKey(b->mx, b->my);
}

/* Whether a square is building or what shooting a building leaves: a half
 * building or rubble. */
static bool ultraBuiltAt(const OverviewMap *om, int mx, int my) {
  Scene3dGroundKind kind;
  if (!inMap(mx, my)) return false;
  kind = scene3dGroundKindOfTile(om->tile[mx][my]);
  return kind == SCENE3D_GROUND_BUILDING ||
         kind == SCENE3D_GROUND_HALF_BUILDING ||
         kind == SCENE3D_GROUND_RUBBLE;
}

/* Whether a building square is part of a wall: a line one square thick that
 * runs on wallRun squares or more through it (five, built in). Half buildings and rubble count
 * as building here, so that the rest of a wall stays a wall when part of it
 * is shot down, and does not turn into a row of houses. */
static bool ultraIsWall(const OverviewMap *om, int mx, int my) {
  int reach = gLayout->wallRun;
  int run, k, bx, by;
  for (by = my - 1; by <= my; by++) {
    for (bx = mx - 1; bx <= mx; bx++) {
      if (ultraBuiltAt(om, bx, by) && ultraBuiltAt(om, bx + 1, by) &&
          ultraBuiltAt(om, bx, by + 1) && ultraBuiltAt(om, bx + 1, by + 1)) {
        return false;
      }
    }
  }
  run = 1;
  for (k = 1; k < reach && ultraBuiltAt(om, mx - k, my); k++) run++;
  for (k = 1; k < reach && ultraBuiltAt(om, mx + k, my); k++) run++;
  if (run >= reach) return true;
  run = 1;
  for (k = 1; k < reach && ultraBuiltAt(om, mx, my - k); k++) run++;
  for (k = 1; k < reach && ultraBuiltAt(om, mx, my + k); k++) run++;
  return run >= reach;
}

/* A point on a side of a square: s along it from its corner a (0) to its
 * corner b (1), d in from it (out for less than 0), at height y. */
static void ultraAt(float p[3], int mx, int my, const GroundEdge *e, float s,
                    float d, float y) {
  float a[3], b[3];
  cornerPoint(a, mx, my, e->a, y);
  cornerPoint(b, mx, my, e->b, y);
  p[0] = a[0] + (b[0] - a[0]) * s - (float)e->dx * d;
  p[1] = y;
  p[2] = a[2] + (b[2] - a[2]) * s - (float)e->dy * d;
}

/* The way along a side, from a to b. */
static void ultraAlong(float out[3], const GroundEdge *e) {
  float a[3], b[3];
  cornerPoint(a, 0, 0, e->a, 0.0f);
  cornerPoint(b, 0, 0, e->b, 0.0f);
  out[0] = b[0] - a[0];
  out[1] = 0.0f;
  out[2] = b[2] - a[2];
}

/* A quad whose front is the side `facing` points to, a colour at each corner. */
static bool ultraQuad(Scene3dMesh *out, const float p[4][3],
                      const uint8_t col[4][4], float material,
                      const float facing[3]) {
  float n[3], q[4][3];
  uint8_t c[4][4];
  int i;
  quadNormal(n, p);
  if (n[0] * facing[0] + n[1] * facing[1] + n[2] * facing[2] >= 0.0f) {
    return addQuadCols(out, p, col, material, false);
  }
  for (i = 0; i < 4; i++) {
    int from = (4 - i) & 3;
    memcpy(q[i], p[from], sizeof(q[i]));
    memcpy(c[i], col[from], 4);
  }
  return addQuadCols(out, (const float (*)[3])q, (const uint8_t (*)[4])c,
                     material, false);
}

/* The same in two colours, one along p[0] and p[3] and one along p[1] and
 * p[2]: an upright face's top and foot. */
static bool ultraQuad2(Scene3dMesh *out, const float p[4][3],
                       const uint8_t top[4], const uint8_t foot[4],
                       float material, const float facing[3]) {
  uint8_t c[4][4];
  memcpy(c[0], top, 4);
  memcpy(c[1], foot, 4);
  memcpy(c[2], foot, 4);
  memcpy(c[3], top, 4);
  return ultraQuad(out, p, (const uint8_t (*)[4])c, material, facing);
}

/* An upright piece of a side's face from s0 to s1 and y0 to y1, d in from
 * the side, facing out (or in, with inward). */
static bool ultraPanel(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                       float s0, float s1, float y0, float y1, float d,
                       bool inward, const uint8_t top[4],
                       const uint8_t foot[4], float material) {
  float p[4][3], facing[3];
  if (s1 - s0 < 1e-4f || y1 - y0 < 1e-4f) return true;
  ultraAt(p[0], mx, my, e, s0, d, y1);
  ultraAt(p[1], mx, my, e, s0, d, y0);
  ultraAt(p[2], mx, my, e, s1, d, y0);
  ultraAt(p[3], mx, my, e, s1, d, y1);
  facing[0] = (float)e->dx * (inward ? -1.0f : 1.0f);
  facing[1] = 0.0f;
  facing[2] = (float)e->dy * (inward ? -1.0f : 1.0f);
  return ultraQuad2(out, (const float (*)[3])p, top, foot, material, facing);
}

/* A level piece from s0 to s1 and d0 to d1 at height y, facing up or down. */
static bool ultraFlat(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                      float s0, float s1, float d0, float d1, float y,
                      bool up, const uint8_t rgba[4], float material) {
  float p[4][3], facing[3] = { 0.0f, up ? 1.0f : -1.0f, 0.0f };
  uint8_t c[4][4];
  int i;
  ultraAt(p[0], mx, my, e, s0, d0, y);
  ultraAt(p[1], mx, my, e, s0, d1, y);
  ultraAt(p[2], mx, my, e, s1, d1, y);
  ultraAt(p[3], mx, my, e, s1, d0, y);
  for (i = 0; i < 4; i++) memcpy(c[i], rgba, 4);
  return ultraQuad(out, (const float (*)[3])p, (const uint8_t (*)[4])c,
                   material, facing);
}

/* An upright piece across a side at s, from d0 to d1 and y0 to y1, facing
 * along the side towards b (or towards a, with back). */
static bool ultraJamb(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                      float s, float d0, float d1, float y0, float y1,
                      bool back, const uint8_t top[4], const uint8_t foot[4],
                      float material) {
  float p[4][3], facing[3];
  if (y1 - y0 < 1e-4f) return true;
  ultraAt(p[0], mx, my, e, s, d0, y1);
  ultraAt(p[1], mx, my, e, s, d0, y0);
  ultraAt(p[2], mx, my, e, s, d1, y0);
  ultraAt(p[3], mx, my, e, s, d1, y1);
  ultraAlong(facing, e);
  if (back) {
    facing[0] = -facing[0];
    facing[2] = -facing[2];
  }
  return ultraQuad2(out, (const float (*)[3])p, top, foot, material, facing);
}

/* A block standing out of a side's face: from s0 to s1 and y0 to y1, out
 * from the face by `out`, with its ends when ends is true. */
static bool ultraLedge(Scene3dMesh *mesh, int mx, int my, const GroundEdge *e,
                       float s0, float s1, float y0, float y1, float out,
                       bool ends, const uint8_t rgba[4], float material) {
  return ultraPanel(mesh, mx, my, e, s0, s1, y0, y1, -out, false, rgba, rgba,
                    material) &&
         ultraFlat(mesh, mx, my, e, s0, s1, -out, 0.0f, y1, true, rgba,
                   material) &&
         ultraFlat(mesh, mx, my, e, s0, s1, -out, 0.0f, y0, false, rgba,
                   material) &&
         (!ends ||
          (ultraJamb(mesh, mx, my, e, s0, -out, 0.0f, y0, y1, true, rgba, rgba,
                     material) &&
           ultraJamb(mesh, mx, my, e, s1, -out, 0.0f, y0, y1, false, rgba,
                     rgba, material)));
}

/* The chosen faces of a box turned to heading `turn` and tipped by `tip`
 * about its own width, its middle at (x, y, z) and half its size hx, hy,
 * hz. */
static bool ultraChunk(Scene3dMesh *out, GroundScratch *scratch, float x,
                       float y, float z, float hx, float hy, float hz,
                       float turn, float tip, const uint8_t rgba[4],
                       float material, unsigned faces) {
  float lo[3], hi[3], m[16];
  float ct = cosf(turn), st = sinf(turn), cp = cosf(tip), sp = sinf(tip);
  uint32_t first = out->vertCount;
  lo[0] = -hx;
  lo[1] = -hy;
  lo[2] = -hz;
  hi[0] = hx;
  hi[1] = hy;
  hi[2] = hz;
  scene3dMeshClear(&scratch->one);
  if (!scene3dMeshAddBox(&scratch->one, lo, hi, rgba, faces)) {
    return false;
  }
  /* Turned about y after it is tipped about x; column by column. */
  m[0] = ct;
  m[1] = 0.0f;
  m[2] = -st;
  m[3] = 0.0f;
  m[4] = st * sp;
  m[5] = cp;
  m[6] = ct * sp;
  m[7] = 0.0f;
  m[8] = st * cp;
  m[9] = -sp;
  m[10] = ct * cp;
  m[11] = 0.0f;
  m[12] = x;
  m[13] = y;
  m[14] = z;
  m[15] = 1.0f;
  if (!scene3dMeshAppend(out, &scratch->one, m, NULL)) return false;
  if (material != SCENE3D_MATERIAL_PLAIN) {
    scene3dMeshSetMaterial(out, first, material);
  }
  return true;
}

/* A colour scaled channel by channel and by the square's tint. */
static void ultraCol(uint8_t out[4], const Rgb colour, float shade,
                     const uint8_t tint[4]) {
  shaded(out, colour, shade, tint);
}

/* The same from a colour of three bytes with no leader. */
static void ultraColOf(uint8_t out[4], const uint8_t rgb[3], float shade,
                       const uint8_t tint[4]) {
  Rgb own;
  memcpy(own, rgb, 3);
  shaded(out, own, shade, tint);
}

static GROUND_THREAD float gUltraPartBase = 0.0f;

static void ultraPart(Scene3dMesh *out, uint32_t first, float part) {
  uint32_t i;
  for (i = first; i < out->vertCount; i++) {
    if (!SCENE3D_VERTEX_NAMED(&out->verts[i])) {
      /* 1024 more than the part and the height, so that the drawer can
         tell it from what water and the ground beside it keep here. */
      out->verts[i].tag[1] = 1024.0f + part + U_PART_STEP * gUltraPartBase;
    }
  }
}

/* Broken brick lying on a square, from vertex first on: the masonry among
 * them, whose look needs no building's height. A heap's earth is left to be
 * drawn as the ground is. */
static void ultraPartRubble(Scene3dMesh *out, uint32_t first) {
  uint32_t i;
  for (i = first; i < out->vertCount; i++) {
    Scene3dVertex *v = &out->verts[i];
    float material = sqrtf(v->normal[0] * v->normal[0] +
                           v->normal[1] * v->normal[1] +
                           v->normal[2] * v->normal[2]);
    if (!SCENE3D_VERTEX_NAMED(v) && material > SCENE3D_MATERIAL_MASONRY - 0.5f &&
        material < SCENE3D_MATERIAL_MASONRY + 0.5f) {
      v->tag[1] = 1024.0f + U_PART_RUBBLE;
    }
  }
}

/* One of a side's pieces that is not plain wall: a window or door's opening,
 * dressed stone, or the stain under a sill. */
typedef struct UPiece {
  float s0, s1, y0, y1;
  int   kind;
} UPiece;

#define U_PIECE_WINDOW 0
#define U_PIECE_DOOR   1
#define U_PIECE_STONE  2
#define U_PIECE_STAIN  3

static void ultraPieceAdd(UPiece *list, int *count, float s0, float s1,
                          float y0, float y1, int kind) {
  if (*count >= U_PIECES_MAX) return;
  list[*count].s0 = s0;
  list[*count].s1 = s1;
  list[*count].y0 = y0;
  list[*count].y1 = y1;
  list[*count].kind = kind;
  (*count)++;
}

/* How a side of a building is dressed. */
typedef struct USide {
  const ULook *look;
  float        lowY, baseY, capY, topY;
  bool         wall;     /* a wall's side: no windows or doors */
  bool         door;
  bool         cornerA;  /* an outside corner at a, and at b */
  bool         cornerB;
  bool         coping;   /* a coping that stands out along the top */
  uint32_t     hash;
} USide;

/* The colour of plain wall at height y. */
static void ultraWallAt(uint8_t out[4], const USide *side, float y,
                        const uint8_t tint[4]) {
  const ULook *look = side->look;
  float over = y - side->baseY;
  float shade;
  if (y >= side->capY - 1e-4f) {
    ultraCol(out, look->stone, 0.97f, tint);
    return;
  }
  if (over < U_PLINTH + 1e-4f) {
    /* The plinth, darker at the foot. */
    shade = 0.62f - 0.10f * look->grime * (1.0f - over / U_PLINTH);
    ultraCol(out, look->brick, shade < 0.3f ? 0.3f : shade, tint);
    return;
  }
  if (!side->wall && look->course) {
    int row;
    for (row = 1; row < gLayout->storeys; row++) {
      if (over > ultraCourseLo(row) - 1e-4f &&
          over < ultraCourseHi(row) + 1e-4f) {
        ultraCol(out, look->stone, 0.92f, tint);
        return;
      }
    }
  }
  /* Darker towards the foot where the weather splashes it. */
  shade = 1.0f - 0.16f * look->grime * (1.0f - fminf(over, 0.5f) / 0.5f);
  ultraCol(out, look->brick, shade, tint);
}

static int ultraPieceOrder(const void *a, const void *b) {
  float d = ((const UPiece *)a)->s0 - ((const UPiece *)b)->s0;
  return d < 0.0f ? -1 : d > 0.0f ? 1 : 0;
}

static int ultraFloatOrder(const void *a, const void *b) {
  float d = *(const float *)a - *(const float *)b;
  return d < 0.0f ? -1 : d > 0.0f ? 1 : 0;
}

/* One side of a building: its face in bands between every height a piece
 * starts or stops, the openings set into it, sills, a course and a coping
 * standing out of it. */
static bool ultraSide(Scene3dMesh *out, int mx, int my, const GroundEdge *e,
                      const USide *side, const uint8_t tint[4]) {
  const ULook *look = side->look;
  UPiece piece[U_PIECES_MAX];
  float ys[2 * U_PIECES_MAX + 2 * SCENE3D_BUILD_STOREYS_MAX + 8];
  int pieces = 0, yCount = 0, i, k, w;
  float baseY = side->baseY;
  float material = look->wallMaterial;
  uint8_t stone[4], reveal[4], top[4], foot[4];
  bool ok = true;

  ultraCol(stone, look->stone, 1.0f, tint);
  /* Openings, the stone round them and the stain under them. */
  if (!side->wall) {
    float centre[2];
    int doorAt = -1;
    if (look->windows == 1) {
      centre[0] = 0.5f;
    } else {
      centre[0] = 0.29f;
      centre[1] = 0.71f;
    }
    if (side->door) doorAt = look->windows == 1 ? 0 : (int)(side->hash & 1u);
    for (w = 0; w < look->windows; w++) {
      float half = look->winWide * 0.5f;
      int row;
      for (row = 0; row < gLayout->storeys; row++) {
        float sill = baseY + ultraInStorey(row, U_LOW_SILL, U_HIGH_SILL);
        float head = baseY + ultraInStorey(row, U_LOW_HEAD, U_HIGH_HEAD);
        float doorHead = baseY + ultraInStorey(0, U_DOOR_HEAD, U_DOOR_HEAD);
        const float dh = 0.11f;
        if (row == 0 && w == doorAt) {
          ultraPieceAdd(piece, &pieces, centre[w] - dh, centre[w] + dh,
                        baseY + 0.03f, doorHead, U_PIECE_DOOR);
          if (look->lintels) {
            ultraPieceAdd(piece, &pieces, centre[w] - dh - 0.03f,
                          centre[w] + dh + 0.03f, doorHead,
                          doorHead + 0.035f, U_PIECE_STONE);
          }
          continue;
        }
        ultraPieceAdd(piece, &pieces, centre[w] - half, centre[w] + half,
                      sill, head, U_PIECE_WINDOW);
        if (look->lintels) {
          ultraPieceAdd(piece, &pieces, centre[w] - half - 0.025f,
                        centre[w] + half + 0.025f, head, head + 0.035f,
                        U_PIECE_STONE);
        }
        /* A stain under the sill, longer on some than others. */
        if (look->grime > 0.45f) {
          float run = 0.06f + 0.10f * hashUnit(side->hash >> (w * 3 + row));
          float lowest = baseY + (row == 0 ? U_PLINTH
                                           : ultraCourseHi(row) + 0.01f);
          float from = sill - 0.035f - run;
          ultraPieceAdd(piece, &pieces, centre[w] - half * 0.8f,
                        centre[w] + half * 0.8f,
                        from < lowest ? lowest : from, sill - 0.035f,
                        U_PIECE_STAIN);
        }
      }
    }
  } else {
    /* A wall's side: a streak or two down from its top. */
    for (w = 0; w < 2; w++) {
      uint32_t h = hashSquare(mx, my, 701u + (uint32_t)w + side->hash % 7u);
      float at = 0.10f + 0.45f * (float)w + 0.28f * hashUnit(h);
      if ((h >> 20) % 3u == 0u) continue;
      ultraPieceAdd(piece, &pieces, at,
                    at + 0.04f + 0.06f * hashUnit(h >> 5),
                    side->capY - 0.25f - 0.3f * hashUnit(h >> 9),
                    side->capY, U_PIECE_STAIN);
    }
  }
  /* Quoins: blocks of stone up an outside corner, long and short in turn. */
  if (look->quoins) {
    float y = baseY + U_PLINTH;
    int n = 0;
    while (y + 0.09f < side->capY) {
      float wide = (n & 1) ? 0.07f : 0.12f;
      if (side->cornerA) {
        ultraPieceAdd(piece, &pieces, 0.0f, wide, y, y + 0.09f,
                      U_PIECE_STONE);
      }
      if (side->cornerB) {
        ultraPieceAdd(piece, &pieces, 1.0f - wide, 1.0f, y, y + 0.09f,
                      U_PIECE_STONE);
      }
      y += 0.11f;
      n++;
    }
  }

  ys[yCount++] = side->lowY;
  ys[yCount++] = side->topY;
  if (baseY + U_PLINTH > side->lowY && baseY + U_PLINTH < side->topY) {
    ys[yCount++] = baseY + U_PLINTH;
  }
  if (side->capY > side->lowY && side->capY < side->topY) {
    ys[yCount++] = side->capY;
  }
  if (!side->wall && look->course) {
    int row;
    for (row = 1; row < gLayout->storeys; row++) {
      ys[yCount++] = baseY + ultraCourseLo(row);
      ys[yCount++] = baseY + ultraCourseHi(row);
    }
  }
  for (i = 0; i < pieces; i++) {
    ys[yCount++] = piece[i].y0;
    ys[yCount++] = piece[i].y1;
  }
  qsort(ys, (size_t)yCount, sizeof(ys[0]), ultraFloatOrder);
  qsort(piece, (size_t)pieces, sizeof(piece[0]), ultraPieceOrder);

  /* Band by band. */
  for (k = 0; k + 1 < yCount && ok; k++) {
    float y0 = ys[k], y1 = ys[k + 1], s = 0.0f;
    if (y1 - y0 < 1e-4f) continue;
    if (y0 < side->lowY - 1e-4f || y1 > side->topY + 1e-4f) continue;
    ultraWallAt(top, side, y1 - 1e-3f, tint);
    ultraWallAt(foot, side, y0 + 1e-3f, tint);
    for (i = 0; i <= pieces && ok; i++) {
      const UPiece *p = i < pieces ? &piece[i] : NULL;
      float until = p != NULL ? p->s0 : 1.0f;
      uint32_t first;
      if (p != NULL && (p->y0 > y0 + 1e-4f || p->y1 < y1 - 1e-4f)) continue;
      if (until > s) {
        first = out->vertCount;
        ok = ultraPanel(out, mx, my, e, s, until, y0, y1, 0.0f, false, top,
                        foot, material);
        markOne(out, first,
                y0 >= side->capY - 1e-4f ? SCENE3D_SURFACE_WALL_TOP
                                         : SCENE3D_SURFACE_WALL,
                false, side->topY);
        ultraPart(out, first,
                  y0 >= side->capY - 1e-4f ? U_PART_TOP
                  : side->wall             ? U_PART_FORT
                                           : U_PART_WALL);
      }
      if (p == NULL) break;
      if (p->kind == U_PIECE_STONE) {
        uint8_t dressed[4];
        first = out->vertCount;
        ultraCol(dressed, look->stone,
                 0.92f + 0.12f * hashUnit(hashSquare(mx, my,
                                                     907u + (uint32_t)k)),
                 tint);
        ok = ok && ultraPanel(out, mx, my, e, p->s0, p->s1, y0, y1, 0.0f,
                              false, dressed, dressed,
                              SCENE3D_MATERIAL_MASONRY);
        markOne(out, first, SCENE3D_SURFACE_WALL, false, side->topY);
        ultraPart(out, first, U_PART_STONE);
      } else if (p->kind == U_PIECE_STAIN) {
        uint8_t dark[4], plain[4];
        float atTop = (y1 - p->y0) / fmaxf(p->y1 - p->y0, 1e-3f);
        float atFoot = (y0 - p->y0) / fmaxf(p->y1 - p->y0, 1e-3f);
        ultraWallAt(plain, side, y1 - 1e-3f, tint);
        for (w = 0; w < 3; w++) {
          dark[w] = (uint8_t)((float)plain[w] *
                              (1.0f - 0.32f * look->grime * atTop));
        }
        dark[3] = 255;
        ultraWallAt(plain, side, y0 + 1e-3f, tint);
        for (w = 0; w < 3; w++) {
          plain[w] = (uint8_t)((float)plain[w] *
                               (1.0f - 0.32f * look->grime * atFoot));
        }
        first = out->vertCount;
        ok = ok && ultraPanel(out, mx, my, e, p->s0, p->s1, y0, y1, 0.0f,
                              false, dark, plain, material);
        markOne(out, first, SCENE3D_SURFACE_WALL, false, side->topY);
        ultraPart(out, first, side->wall ? U_PART_FORT : U_PART_WALL);
      }
      s = p->s1;
    }
  }

  /* The openings: their sides, a sill, the glass or door, a frame. */
  ultraWallAt(reveal, side, baseY + 0.3f, tint);
  for (w = 0; w < 3; w++) reveal[w] = (uint8_t)((float)reveal[w] * 0.72f);
  for (i = 0; i < pieces && ok; i++) {
    const UPiece *p = &piece[i];
    uint32_t first;
    uint8_t back[4], backFoot[4], frame[4];
    if (p->kind != U_PIECE_WINDOW && p->kind != U_PIECE_DOOR) continue;
    first = out->vertCount;
    ok = ultraJamb(out, mx, my, e, p->s0, 0.0f, U_RECESS, p->y0, p->y1, false,
                   reveal, reveal, material) &&
         ultraJamb(out, mx, my, e, p->s1, 0.0f, U_RECESS, p->y0, p->y1, true,
                   reveal, reveal, material) &&
         ultraFlat(out, mx, my, e, p->s0, p->s1, 0.0f, U_RECESS, p->y1, false,
                   reveal, material) &&
         ultraFlat(out, mx, my, e, p->s0, p->s1, 0.0f, U_RECESS, p->y0, true,
                   reveal, material);
    markOne(out, first, SCENE3D_SURFACE_WALL, false, side->topY);
    ultraPart(out, first, U_PART_WALL);
    if (!ok) break;
    if (p->kind == U_PIECE_WINDOW) {
      /* Glass that holds a little of the sky at its top. */
      uint32_t h = hashSquare(mx, my, 733u + (uint32_t)i);
      float lift = 1.25f + 0.5f * hashUnit(h);
      ultraColOf(back, look->glass, lift, tint);
      ultraColOf(backFoot, look->glass, 0.8f, tint);
      first = out->vertCount;
      ok = ultraPanel(out, mx, my, e, p->s0, p->s1, p->y0, p->y1, U_RECESS,
                      false, back, backFoot, SCENE3D_MATERIAL_PLAIN);
      ultraPart(out, first, U_PART_GLASS);
      /* A frame: a bar up the middle and one across. */
      ultraCol(frame, look->stone, 1.05f, tint);
      first = out->vertCount;
      if (ok && p->s1 - p->s0 > 0.12f) {
        float mid = (p->s0 + p->s1) * 0.5f;
        ok = ultraPanel(out, mx, my, e, mid - 0.008f, mid + 0.008f, p->y0,
                        p->y1, U_RECESS - 0.006f, false, frame, frame,
                        SCENE3D_MATERIAL_PLAIN);
      }
      if (ok) {
        float bar = p->y0 + (p->y1 - p->y0) * 0.64f;
        ok = ultraPanel(out, mx, my, e, p->s0, p->s1, bar - 0.008f,
                        bar + 0.008f, U_RECESS - 0.007f, false, frame, frame,
                        SCENE3D_MATERIAL_PLAIN);
      }
      ultraPart(out, first, U_PART_FRAME);
      /* The sill. */
      first = out->vertCount;
      ok = ok && ultraLedge(out, mx, my, e, p->s0 - 0.02f, p->s1 + 0.02f,
                            p->y0 - 0.03f, p->y0, U_STAND_OUT, true, stone,
                            SCENE3D_MATERIAL_PLAIN);
      ultraPart(out, first, U_PART_STONE);
    } else {
      uint8_t step[4];
      ultraColOf(back, look->door, 1.0f, tint);
      ultraColOf(backFoot, look->door, 0.75f, tint);
      first = out->vertCount;
      ok = ultraPanel(out, mx, my, e, p->s0, p->s1, p->y0, p->y1, U_RECESS,
                      false, back, backFoot, SCENE3D_MATERIAL_PLAIN);
      /* A panel line across it, and a step at its foot. */
      ultraColOf(frame, look->door, 0.55f, tint);
      ok = ok && ultraPanel(out, mx, my, e, p->s0 + 0.02f, p->s1 - 0.02f,
                            p->y0 + (p->y1 - p->y0) * 0.55f,
                            p->y0 + (p->y1 - p->y0) * 0.58f,
                            U_RECESS - 0.004f, false, frame, frame,
                            SCENE3D_MATERIAL_PLAIN);
      ultraPart(out, first, U_PART_DOOR);
      ultraCol(step, look->stone, 0.85f, tint);
      first = out->vertCount;
      ok = ok && ultraLedge(out, mx, my, e, p->s0 - 0.03f, p->s1 + 0.03f,
                            side->lowY, p->y0, 0.04f, true, step,
                            SCENE3D_MATERIAL_MASONRY);
      ultraPart(out, first, U_PART_STONE);
    }
  }

  /* The course and the coping, standing out a little, carried round an
     outside corner. */
  if (ok && !side->wall && look->course) {
    float s0 = side->cornerA ? -U_STAND_OUT : 0.0f;
    float s1 = side->cornerB ? 1.0f + U_STAND_OUT : 1.0f;
    int row;
    for (row = 1; row < gLayout->storeys && ok; row++) {
      uint32_t first = out->vertCount;
      ok = ultraLedge(out, mx, my, e, s0, s1, baseY + ultraCourseLo(row),
                      baseY + ultraCourseHi(row), U_STAND_OUT * 0.7f, true,
                      stone, SCENE3D_MATERIAL_PLAIN);
      ultraPart(out, first, U_PART_STONE);
    }
  }
  if (ok && side->coping) {
    float s0 = side->cornerA ? -U_STAND_OUT : 0.0f;
    float s1 = side->cornerB ? 1.0f + U_STAND_OUT : 1.0f;
    uint32_t first = out->vertCount;
    ok = ultraLedge(out, mx, my, e, s0, s1, side->topY - 0.035f, side->topY,
                    U_STAND_OUT, true, stone, SCENE3D_MATERIAL_PLAIN);
    markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, side->topY);
    ultraPart(out, first, U_PART_TOP);
  }
  return ok;
}

/* The other side that meets side i at its corner c. */
static int ultraSideAt(int i, int c) {
  int j;
  for (j = 0; j < 4; j++) {
    if (j != i && (kEdges[j].a == c || kEdges[j].b == c)) return j;
  }
  return i;
}

/* What stands on a flat roof: a vent, a box of plant with its grille, a
 * skylight, a water tank on its stand or a hut over the stair. */
static bool ultraRoofThings(Scene3dMesh *out, GroundScratch *scratch, int mx,
                            int my, float roofY, const ULook *look,
                            const uint8_t tint[4]) {
  const Rgb kMetal = PALRGB(STONE_LIGHT);
  const Rgb kDark = PALRGB(STEEL);
  const Rgb kTank = PALRGB(RUST);
  uint32_t h = hashSquare(mx, my, 751u);
  float cx = (float)mx + 0.32f + 0.36f * hashUnit(h >> 4);
  float cz = (float)my + 0.32f + 0.36f * hashUnit(h >> 11);
  uint8_t col[4], dark[4];
  unsigned what = (h >> 20) % 8u;
  unsigned faces = SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN;
  float lo[3], hi[3];

  ultraCol(dark, kDark, 1.0f, tint);
  if (look->roofKind == U_ROOF_TANK && h % 3u == 0u) {
    /* A tank of staves on a stand of four legs. */
    float r = 0.13f, legY = roofY + 0.10f;
    int leg;
    ultraCol(col, kTank, 1.0f, tint);
    for (leg = 0; leg < 4; leg++) {
      float lx = cx + ((leg & 1) ? 0.09f : -0.09f);
      float lz = cz + ((leg & 2) ? 0.09f : -0.09f);
      lo[0] = lx - 0.015f;
      lo[1] = roofY;
      lo[2] = lz - 0.015f;
      hi[0] = lx + 0.015f;
      hi[1] = legY;
      hi[2] = lz + 0.015f;
      if (!scene3dMeshAddBox(out, lo, hi, dark, SCENE3D_FACE_SIDES)) {
        return false;
      }
    }
    if (!scene3dMeshAddFrustum(out, cx, cz, legY, legY + 0.17f, r, r, 8,
                               0.2f, col, SCENE3D_CAP_START)) {
      return false;
    }
    ultraCol(col, kTank, 0.8f, tint);
    return scene3dMeshAddFrustum(out, cx, cz, legY + 0.17f, legY + 0.23f, r,
                                 0.0f, 8, 0.2f, col, 0);
  }
  if (look->roofKind == U_ROOF_HUT && h % 4u == 0u) {
    /* A hut over the stair, in the wall's brick, with a door. */
    float hx0 = (float)mx + 0.30f, hz0 = (float)my + 0.30f;
    float top = roofY + 0.20f;
    uint32_t first = out->vertCount;
    uint8_t brick[4];
    ultraCol(brick, look->brick, 0.95f, tint);
    lo[0] = hx0;
    lo[1] = roofY;
    lo[2] = hz0;
    hi[0] = hx0 + 0.34f;
    hi[1] = top;
    hi[2] = hz0 + 0.30f;
    if (!scene3dMeshAddBox(out, lo, hi, brick, faces)) return false;
    scene3dMeshSetMaterial(out, first, look->wallMaterial);
    ultraCol(col, look->stone, 0.95f, tint);
    lo[0] -= 0.02f;
    lo[2] -= 0.02f;
    hi[0] += 0.02f;
    hi[2] += 0.02f;
    lo[1] = top;
    hi[1] = top + 0.025f;
    if (!scene3dMeshAddBox(out, lo, hi, col, faces)) return false;
    ultraColOf(col, look->door, 0.9f, tint);
    lo[0] = hx0 + 0.11f;
    hi[0] = hx0 + 0.23f;
    lo[1] = roofY;
    hi[1] = roofY + 0.15f;
    lo[2] = hz0 + 0.30f;
    hi[2] = hz0 + 0.303f;
    return scene3dMeshAddBox(out, lo, hi, col, SCENE3D_FACE_SOUTH);
  }
  (void)scratch;
  /* Plant, a vent or a skylight on roofProps squares in eight. */
  if (what >= (unsigned)gLayout->roofProps) return true;
  what &= 3u;
  switch (what) {
    case 0:
    case 1: {
      /* A box of plant with a dark grille along one side. */
      ultraCol(col, kMetal, 1.0f, tint);
      lo[0] = cx - 0.10f;
      lo[1] = roofY;
      lo[2] = cz - 0.07f;
      hi[0] = cx + 0.10f;
      hi[1] = roofY + 0.09f;
      hi[2] = cz + 0.07f;
      if (!scene3dMeshAddBox(out, lo, hi, col, faces)) return false;
      lo[0] = cx - 0.08f;
      hi[0] = cx + 0.08f;
      lo[1] = roofY + 0.015f;
      hi[1] = roofY + 0.075f;
      lo[2] = cz + 0.07f;
      hi[2] = cz + 0.073f;
      return scene3dMeshAddBox(out, lo, hi, dark, SCENE3D_FACE_SOUTH);
    }
    case 2:
      /* A vent: a short pipe with a cap. */
      ultraCol(col, kMetal, 0.9f, tint);
      return scene3dMeshAddFrustum(out, cx, cz, roofY, roofY + 0.10f, 0.035f,
                                   0.035f, 6, 0.0f, col, 0) &&
             scene3dMeshAddFrustum(out, cx, cz, roofY + 0.10f, roofY + 0.13f,
                                   0.06f, 0.0f, 6, 0.0f, col, 0);
    case 3: {
      /* A skylight: a low frame with glass in it. */
      uint8_t glass[4];
      ultraCol(col, look->stone, 0.9f, tint);
      ultraColOf(glass, look->glass, 1.3f, tint);
      lo[0] = cx - 0.15f;
      lo[1] = roofY;
      lo[2] = cz - 0.10f;
      hi[0] = cx + 0.15f;
      hi[1] = roofY + 0.04f;
      hi[2] = cz + 0.10f;
      if (!scene3dMeshAddBox(out, lo, hi, col, SCENE3D_FACE_SIDES)) {
        return false;
      }
      return scene3dMeshAddBox(out, lo, hi, glass, SCENE3D_FACE_UP);
    }
    default:
      return true;
  }
}

/* Whether ultraRoofThings puts anything on the square. */
static bool ultraRoofThingsAt(int mx, int my, const ULook *look) {
  uint32_t h = hashSquare(mx, my, 751u);
  if (look->roofKind == U_ROOF_TANK && h % 3u == 0u) return true;
  if (look->roofKind == U_ROOF_HUT && h % 4u == 0u) return true;
  return (h >> 20) % 8u < (unsigned)gLayout->roofProps;
}

/* A flat roof: inside a parapet along every side that is open or meets
 * another lot, whose top is the lot's own. */
static bool ultraFlatRoof(Scene3dMesh *out, GroundScratch *scratch, int mx,
                          int my, const GroundSquare *mine,
                          const GroundSquare next[8], const bool open[8],
                          float roofY, float topY, const ULook *look,
                          const uint8_t tint[4]) {
  const float kCut[4] = { 0.0f, ROOF_RIM, 1.0f - ROOF_RIM, 1.0f };
  float roof[4];
  uint8_t roofCol[4], capCol[4];
  bool rim[8], raised[3][3];
  bool ok = true, surface;
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  PiecePlace pl;
  PieceLot lot;
  int i, j;

  ultraPieceLot(&lot, look, topY - roofY);

  for (i = 0; i < 8; i++) rim[i] = open[i] || !ultraSameLot(mine, &next[i]);
  if (gCapture != NULL && gCapture->bareRoof) {
    for (i = 0; i < 8; i++) rim[i] = false;
  }
  for (i = 0; i < 3; i++) {
    for (j = 0; j < 3; j++) {
      bool we = i == 0 ? rim[3] : rim[2];
      bool ns = j == 0 ? rim[0] : rim[1];
      int diag = i == 0 ? (j == 0 ? 4 : 7) : (j == 0 ? 5 : 6);
      if (i == 1 && j == 1) {
        raised[i][j] = false;
      } else if (i == 1) {
        raised[i][j] = ns;
      } else if (j == 1) {
        raised[i][j] = we;
      } else {
        raised[i][j] = we || ns || rim[diag];
      }
    }
  }
  roof[NW] = roof[SW] = roof[SE] = roof[NE] = roofY;
  ultraCol(roofCol, look->roof,
           1.0f + (0.95f + 0.08f * hashUnit(hashSquare(mx, my, 761u)) -
                   1.0f) * gLayout->roofTones,
           tint);
  ultraCol(capCol, look->stone, 1.0f, tint);
  /* A skin's roof surface over the whole square, under its parapets. */
  pieceAt(&pl, (int)(hashSquare(mx, my, 1641u) & 3u), baseY,
          mine->corner[0], &lot, tint);
  pl.roofBits = (raised[0][1] ? 1 : 0) + (raised[2][1] ? 2 : 0) +
                (raised[1][0] ? 4 : 0) + (raised[1][2] ? 8 : 0);
  surface = pieceTake(out, scratch, SCENE3D_PIECE_ROOF_FLAT_MID,
                      hashSquare(mx, my, 1643u), mx, my, &pl, NULL, &ok);
  for (i = 0; i < 3 && ok; i++) {
    for (j = 0; j < 3 && ok; j++) {
      unsigned faces = SCENE3D_FACE_UP;
      uint32_t first = out->vertCount;
      int turn, piece;
      if (!raised[i][j] && surface) continue;
      if (raised[i][j]) {
        piece = pieceOfParapet(i, j, &turn);
        if (piece == SCENE3D_PIECE_PARAPET_SIDE) {
          piece = parapetSideOf(turn, rim);
        }
        pieceAt(&pl, turn, baseY, mine->corner[0], &lot, tint);
        if (pieceTake(out, scratch, piece,
                      hashSquare(mx * 3 + i, my * 3 + j, 1647u), mx, my, &pl,
                      NULL, &ok)) {
          continue;
        }
      }
      if (!raised[i][j]) {
        ok = addCell(out, mx, my, roof, kCut[i], kCut[j], kCut[i + 1],
                     kCut[j + 1], roofCol, SCENE3D_MATERIAL_MASONRY);
        markOne(out, first, SCENE3D_SURFACE_ROOF, false, roofY);
        ultraPart(out, first,
                  U_PART_ROOF + (raised[0][1] ? 1.0f : 0.0f) +
                      (raised[2][1] ? 2.0f : 0.0f) +
                      (raised[1][0] ? 4.0f : 0.0f) +
                      (raised[1][2] ? 8.0f : 0.0f));
        continue;
      }
      /* Its faces down to the roof inside, and its outer face where it
         stands over a neighbour that is no open ground: a lower roof, a
         lower parapet or a wall's top. An open side's own face is the
         wall's. */
      if (i > 0 ? !raised[i - 1][j] : !open[3]) faces |= SCENE3D_FACE_WEST;
      if (i < 2 ? !raised[i + 1][j] : !open[2]) faces |= SCENE3D_FACE_EAST;
      if (j > 0 ? !raised[i][j - 1] : !open[0]) faces |= SCENE3D_FACE_NORTH;
      if (j < 2 ? !raised[i][j + 1] : !open[1]) faces |= SCENE3D_FACE_SOUTH;
      if (gCapture != NULL && gCapture->wholeParapet) {
        /* Every face, those along the square's sides a little in from the
           wall's, so that a piece of it stands whole wherever it goes. */
        const float in = 0.002f;
        ok = addBoxIn(out, mx, my, kCut[i] + (i == 0 ? in : 0.0f),
                      kCut[j] + (j == 0 ? in : 0.0f),
                      kCut[i + 1] - (i == 2 ? in : 0.0f),
                      kCut[j + 1] - (j == 2 ? in : 0.0f), roofY, topY, capCol,
                      SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN,
                      SCENE3D_MATERIAL_PLAIN);
        markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
        ultraPart(out, first, U_PART_TOP);
        continue;
      }
      ok = addBoxIn(out, mx, my, kCut[i], kCut[j], kCut[i + 1], kCut[j + 1],
                    roofY, topY, capCol, faces, SCENE3D_MATERIAL_PLAIN);
      markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
      ultraPart(out, first, U_PART_TOP);
    }
  }
  pieceAt(&pl, (int)(hashSquare(mx, my, 1649u) & 3u), baseY,
          mine->corner[0], &lot, tint);
  if (ok && ultraRoofThingsAt(mx, my, look) &&
      pieceTake(out, scratch, SCENE3D_PIECE_ROOF_PROP,
                hashSquare(mx, my, 1651u), mx, my, &pl, NULL, &ok)) {
    return ok;
  }
  if (ok) {
    uint32_t first = out->vertCount;
    ok = ultraRoofThings(out, scratch, mx, my, roofY, look, tint);
    ultraPart(out, first, U_PART_KIT);
  }
  return ok;
}

/* A point of a pitched roof: u along its ridge, v across it. */
static void ultraRoofAt(float p[3], int mx, int my, bool alongX, float u,
                        float v, float y) {
  p[0] = (float)mx + (alongX ? u : v);
  p[1] = y;
  p[2] = (float)my + (alongX ? v : u);
}

/* Whether the pitched roof of a building square runs east to west: along
 * the way its lot runs on further. */
static bool ultraRidgeAlongX(const OverviewMap *om, int mx, int my) {
  int ew = (ultraSameLotAt(om, mx, my, mx + 1, my) ? 1 : 0) +
           (ultraSameLotAt(om, mx, my, mx - 1, my) ? 1 : 0);
  int ns = (ultraSameLotAt(om, mx, my, mx, my - 1) ? 1 : 0) +
           (ultraSameLotAt(om, mx, my, mx, my + 1) ? 1 : 0);
  if (ew != ns) return ew > ns;
  return ((ultraLotKey(mx, my) >> 29) & 1u) != 0u;
}

/* A low pitched roof of tiles in courses over the square, its ridge along
 * the run of its lot, with a gable at each end its ridge does not run on
 * into a neighbour's, and now and then a chimney. */
static bool ultraPitchedRoof(Scene3dMesh *out, GroundScratch *scratch,
                             int mx, int my, const GroundSquare *mine,
                             const GroundSquare next[8],
                             const OverviewMap *om, float roofY,
                             const ULook *look, const uint8_t tint[4]) {
  bool alongX = ultraRidgeAlongX(om, mx, my);
  float ridgeY = roofY + U_RIDGE;
  uint8_t tile[2][4], lip[4], ridgeCol[4], brick[4];
  bool ok = true, slopes;
  int side, k, end;
  uint32_t tiles = out->vertCount;
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  PiecePlace pl;
  PieceLot lot;

  ultraPieceLot(&lot, look, 0.0f);

  /* A skin's roof over the square, its ridge turned to run the way this
     one's does. */
  pieceAt(&pl, alongX ? 0 : 1, baseY, mine->corner[0], &lot, tint);
  slopes = pieceTake(out, scratch, SCENE3D_PIECE_ROOF_PITCH_MID,
                     hashSquare(mx, my, 1631u), mx, my, &pl, NULL, &ok);
  ultraCol(tile[0], look->roof, 1.0f, tint);
  ultraCol(tile[1], look->roof, 0.90f, tint);
  ultraCol(lip, look->roof, 0.62f, tint);
  ultraCol(ridgeCol, look->roof, 0.75f, tint);
  ultraCol(brick, look->brick, 0.96f, tint);
  for (side = 0; side < 2 && ok && !slopes; side++) {
    /* v runs from the eave (0 or 1) to the ridge (0.5). */
    float eave = side == 0 ? 0.0f : 1.0f;
    float sign = side == 0 ? 1.0f : -1.0f;
    float facing[3];
    for (k = 0; k < 4 && ok; k++) {
      float t0 = (float)k / 4.0f, t1 = (float)(k + 1) / 4.0f;
      float v0 = eave + sign * 0.5f * t0, v1 = eave + sign * 0.5f * t1;
      float y0 = roofY + U_RIDGE * t0, y1 = roofY + U_RIDGE * t1;
      float liftY = k > 0 ? 0.014f : 0.0f;
      float p[4][3];
      uint8_t c[4][4];
      uint32_t first = out->vertCount;
      int i;
      ultraRoofAt(p[0], mx, my, alongX, 0.0f, v0, y0 + liftY);
      ultraRoofAt(p[1], mx, my, alongX, 1.0f, v0, y0 + liftY);
      ultraRoofAt(p[2], mx, my, alongX, 1.0f, v1, y1);
      ultraRoofAt(p[3], mx, my, alongX, 0.0f, v1, y1);
      for (i = 0; i < 4; i++) memcpy(c[i], tile[k & 1], 4);
      facing[0] = 0.0f;
      facing[1] = 1.0f;
      facing[2] = 0.0f;
      ok = ultraQuad(out, (const float (*)[3])p, (const uint8_t (*)[4])c,
                     SCENE3D_MATERIAL_MASONRY, facing);
      markOne(out, first, SCENE3D_SURFACE_ROOF, false, ridgeY);
      if (ok && k > 0) {
        /* The lip where a course lies over the one below. */
        ultraRoofAt(p[0], mx, my, alongX, 0.0f, v0, y0 + liftY);
        ultraRoofAt(p[1], mx, my, alongX, 0.0f, v0, y0);
        ultraRoofAt(p[2], mx, my, alongX, 1.0f, v0, y0);
        ultraRoofAt(p[3], mx, my, alongX, 1.0f, v0, y0 + liftY);
        for (i = 0; i < 4; i++) memcpy(c[i], lip, 4);
        facing[0] = alongX ? 0.0f : -sign;
        facing[1] = 0.0f;
        facing[2] = alongX ? -sign : 0.0f;
        ok = ultraQuad(out, (const float (*)[3])p, (const uint8_t (*)[4])c,
                       SCENE3D_MATERIAL_PLAIN, facing);
      }
    }
  }
  /* The gables. */
  for (end = 0; end < 2 && ok; end++) {
    /* The neighbour the ridge runs on into at this end: west or east,
       north or south. */
    const GroundSquare *beyond = &next[alongX ? (end == 0 ? 3 : 2)
                                              : (end == 0 ? 0 : 1)];
    float u = end == 0 ? 0.0f : 1.0f;
    float p[3][3];
    uint8_t c[3][4];
    uint32_t first = out->vertCount;
    /* Left open only where the same roof carries on: a wall square has a
       flat top, and a square at another height has its ridge elsewhere. */
    if (ultraSameLot(mine, beyond) && beyond->height == mine->height &&
        !ultraIsWall(om, beyond->mx, beyond->my) &&
        ultraRidgeAlongX(om, beyond->mx, beyond->my) == alongX) {
      continue;
    }
    pieceAt(&pl, alongX ? (end == 0 ? 3 : 1) : (end == 0 ? 0 : 2), baseY,
            mine->corner[0], &lot, tint);
    if (pieceTake(out, scratch, SCENE3D_PIECE_ROOF_GABLE,
                  hashSquare(mx, my, 1637u + (uint32_t)end), mx, my, &pl, NULL,
                  &ok)) {
      continue;
    }
    ultraRoofAt(p[0], mx, my, alongX, u, 0.0f, roofY);
    ultraRoofAt(p[1], mx, my, alongX, u, 0.5f, ridgeY);
    ultraRoofAt(p[2], mx, my, alongX, u, 1.0f, roofY);
    memcpy(c[0], brick, 4);
    memcpy(c[1], brick, 4);
    memcpy(c[2], brick, 4);
    {
      float d1[3], d2[3], n[3], facing[3];
      int q;
      for (q = 0; q < 3; q++) {
        d1[q] = p[1][q] - p[0][q];
        d2[q] = p[2][q] - p[0][q];
      }
      n[0] = d1[1] * d2[2] - d1[2] * d2[1];
      n[1] = d1[2] * d2[0] - d1[0] * d2[2];
      n[2] = d1[0] * d2[1] - d1[1] * d2[0];
      facing[0] = alongX ? (end == 0 ? -1.0f : 1.0f) : 0.0f;
      facing[1] = 0.0f;
      facing[2] = alongX ? 0.0f : (end == 0 ? -1.0f : 1.0f);
      if (n[0] * facing[0] + n[2] * facing[2] < 0.0f) {
        float t[3];
        memcpy(t, p[1], sizeof(t));
        memcpy(p[1], p[2], sizeof(t));
        memcpy(p[2], t, sizeof(t));
      }
    }
    ok = addTriCols(out, (const float (*)[3])p, (const uint8_t (*)[4])c,
                    look->wallMaterial);
    markOne(out, first, SCENE3D_SURFACE_WALL, false, ridgeY);
    ultraPart(out, first, U_PART_WALL);
  }
  /* The ridge's cap. */
  if (ok && !slopes) {
    float lo[3], hi[3];
    float a[3], b[3];
    ultraRoofAt(a, mx, my, alongX, 0.0f, 0.48f, ridgeY - 0.012f);
    ultraRoofAt(b, mx, my, alongX, 1.0f, 0.52f, ridgeY + 0.02f);
    lo[0] = fminf(a[0], b[0]);
    lo[1] = a[1];
    lo[2] = fminf(a[2], b[2]);
    hi[0] = fmaxf(a[0], b[0]);
    hi[1] = b[1];
    hi[2] = fmaxf(a[2], b[2]);
    ok = scene3dMeshAddBox(out, lo, hi, ridgeCol,
                           SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
  }
  ultraPart(out, tiles, U_PART_TILES);
  /* A chimney on one square in `chimneys` (three, built in), up through one
     slope. */
  if (ok && gLayout->chimneys > 0 &&
      hashSquare(mx, my, 769u) % (uint32_t)gLayout->chimneys == 0u) {
    uint32_t hc = hashSquare(mx, my, 773u);
    pieceAt(&pl, (alongX ? 0 : 1) + (int)((hc >> 8) & 1u) * 2, baseY,
            mine->corner[0], &lot, tint);
    if (pieceTake(out, scratch, SCENE3D_PIECE_ROOF_CHIMNEY, hc, mx, my, &pl,
                  NULL, &ok)) {
      return ok;
    }
  }
  if (ok && gLayout->chimneys > 0 &&
      hashSquare(mx, my, 769u) % (uint32_t)gLayout->chimneys == 0u) {
    float u = 0.25f + 0.5f * hashUnit(hashSquare(mx, my, 773u));
    float c[3], lo[3], hi[3];
    uint32_t first = out->vertCount;
    ultraRoofAt(c, mx, my, alongX, u, 0.36f, roofY);
    lo[0] = c[0] - 0.06f;
    lo[1] = roofY + 0.10f;
    lo[2] = c[2] - 0.06f;
    hi[0] = c[0] + 0.06f;
    hi[1] = ridgeY + 0.12f;
    hi[2] = c[2] + 0.06f;
    ok = scene3dMeshAddBox(out, lo, hi, brick, SCENE3D_FACE_SIDES);
    scene3dMeshSetMaterial(out, first, look->wallMaterial);
    ultraPart(out, first, U_PART_WALL);
    if (ok) {
      uint8_t cap[4];
      ultraCol(cap, look->stone, 0.9f, tint);
      lo[0] -= 0.015f;
      lo[2] -= 0.015f;
      hi[0] += 0.015f;
      hi[2] += 0.015f;
      lo[1] = hi[1];
      hi[1] += 0.025f;
      first = out->vertCount;
      ok = scene3dMeshAddBox(out, lo, hi, cap, SCENE3D_FACE_ALL);
      ultraPart(out, first, U_PART_STONE);
    }
    if (ok) noteChimneySmoke(scratch, mx, my, c[0], hi[1], c[2]);
  }
  return ok;
}

/* Whether rubble may lie on a neighbour: open ground, not a road, water or
 * anything standing. */
static bool ultraTakesSpill(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_GRASS || kind == SCENE3D_GROUND_RUBBLE ||
         kind == SCENE3D_GROUND_CRATER || kind == SCENE3D_GROUND_FOREST ||
         kind == SCENE3D_GROUND_SWAMP;
}

static bool ultraWallTopDetail(Scene3dMesh *out, int mx, int my, float y,
                               const uint8_t tint[4]);

/* The stone of a building's two sides where they meet at an outside corner
 * c (as pieceCorners numbers them, clockwise from the north west): what
 * ultraSide builds there of each side that it builds no more of when the
 * corner is not an outside one. Its quoins, a little proud of the face,
 * and the ends of its courses and coping carried round the corner. For
 * scene3dGroundCapturePiece. */
static bool ultraCornerDressing(Scene3dMesh *out, int mx, int my, int c,
                                const ULook *look, float baseY, float topY,
                                float capY, bool coping,
                                const uint8_t tint[4]) {
  static const int kCornerOf[4] = { NW, NE, SE, SW };
  uint8_t stone[4];
  bool ok = true;
  int k;
  ultraCol(stone, look->stone, 1.0f, tint);
  for (k = 0; k < 2 && ok; k++) {
    int i = kCornerSide[c][k];
    const GroundEdge *e = &kEdges[i];
    bool atA = e->a == kCornerOf[c];
    float s0 = atA ? -U_STAND_OUT : 1.0f, s1 = atA ? 0.0f : 1.0f + U_STAND_OUT;
    int row;
    if (look->quoins) {
      float y = baseY + U_PLINTH;
      int n = 0;
      while (y + 0.09f < capY && ok) {
        float wide = (n & 1) ? 0.07f : 0.12f;
        uint8_t dressed[4];
        uint32_t first = out->vertCount;
        ultraCol(dressed, look->stone,
                 0.92f + 0.12f * hashUnit(hashSquare(mx * 2 + k, my * 16 + n,
                                                     907u)),
                 tint);
        ok = ultraPanel(out, mx, my, e, atA ? 0.0f : 1.0f - wide,
                        atA ? wide : 1.0f, y, y + 0.09f, -0.002f, false,
                        dressed, dressed, SCENE3D_MATERIAL_MASONRY);
        markOne(out, first, SCENE3D_SURFACE_WALL, false, topY);
        ultraPart(out, first, U_PART_STONE);
        y += 0.11f;
        n++;
      }
    }
    if (look->course) {
      for (row = 1; row < gLayout->storeys && ok; row++) {
        uint32_t first = out->vertCount;
        ok = ultraLedge(out, mx, my, e, s0, s1, baseY + ultraCourseLo(row),
                        baseY + ultraCourseHi(row), U_STAND_OUT * 0.7f, true,
                        stone, SCENE3D_MATERIAL_PLAIN);
        ultraPart(out, first, U_PART_STONE);
      }
    }
    if (ok && coping) {
      uint32_t first = out->vertCount;
      ok = ultraLedge(out, mx, my, e, s0, s1, topY - 0.035f, topY, U_STAND_OUT,
                      true, stone, SCENE3D_MATERIAL_PLAIN);
      markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
      ultraPart(out, first, U_PART_TOP);
    }
  }
  return ok;
}

/* A building square in the miniature look. */
static bool ultraBuilding(Scene3dMesh *out, GroundScratch *scratch, int mx,
                          int my, const GroundSquare *mine,
                          const GroundSquare next[8], const OverviewMap *om,
                          const uint8_t *heights, const uint8_t tint[4]) {
  ULook look;
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float roofY = baseY + SCENE3D_WALL_HEIGHT;
  float lowY = mine->corner[0];
  bool wall = ultraIsWall(om, mx, my);
  bool pitched;
  float topY;
  bool open[8];
  bool ok = true;
  uint32_t hDoor = hashSquare(mx, my, 787u);
  unsigned doors = (unsigned)gLayout->doors;
  PieceLot lot;
  int i;

  gUltraPartBase = (float)mine->height;
  /* A wall is in one brick for eight squares or so, plain to its top. */
  ultraLook(&look, wall ? hashSquare(mx >> 3, my >> 3, 431u)
                        : ultraLotKey(mx, my));
  if (wall) {
    look.roofKind = U_ROOF_FLAT;
    look.quoins = false;
  }
  pitched = !wall && look.roofKind == U_ROOF_PITCH;
  topY = wall || pitched ? roofY : roofY + look.parapet;
  ultraPieceLot(&lot, &look, topY - roofY);
  for (i = 0; i < 8; i++) open[i] = !wallHidden(mine, &next[i], heights);
  if (wall) {
    /* A skin's piece for the wall square, by the sides it joins on to
       building, in place of all of it. */
    bool joined[4];
    PiecePlace pl;
    int turn, piece;
    for (i = 0; i < 4; i++) joined[i] = !open[i];
    piece = pieceOfWall(joined, &turn);
    pieceAt(&pl, turn, baseY, lowY, &lot, tint);
    if (pieceTake(out, scratch, piece, hashSquare(mx, my, 1627u), mx, my, &pl,
                  NULL, &ok)) {
      return ok;
    }
  }
  for (i = 0; i < 4 && ok; i++) {
    USide side;
    PiecePlace pl;
    int ja = ultraSideAt(i, kEdges[i].a), jb = ultraSideAt(i, kEdges[i].b);
    if (!open[i]) continue;
    side.look = &look;
    side.lowY = lowY;
    side.baseY = baseY;
    side.topY = topY;
    side.capY = topY - (pitched ? 0.05f : U_COPING + (wall ? 0.0f : 0.02f));
    side.wall = wall;
    side.cornerA = open[ja] && !(gCapture != NULL && gCapture->noCorners);
    side.cornerB = open[jb] && !(gCapture != NULL && gCapture->noCorners);
    side.coping = !pitched;
    side.hash = hashSquare(mx, my, 791u + (uint32_t)i);
    /* A door on one side in `doors` (three, built in) that looks out over
       open ground, on twice as many over a road, and on none over water or
       ground never seen. */
    side.door = !wall && doors > 0u && !isWater(next[i].kind) &&
                next[i].kind != SCENE3D_GROUND_UNSEEN &&
                ((hDoor >> (i * 4)) % doors == 0u ||
                 (next[i].kind == SCENE3D_GROUND_ROAD &&
                  (hDoor >> (i * 4)) % doors == 1u));
    if (gCapture != NULL && gCapture->door >= 0) {
      side.door = !wall && gCapture->door == 1;
    }
    pieceAt(&pl, kSideTurn[i], baseY, lowY, &lot, tint);
    if (!wall && pieceTake(out, scratch,
                           side.door ? SCENE3D_PIECE_FACADE_DOOR
                                     : SCENE3D_PIECE_FACADE_BAY,
                           side.hash, mx, my, &pl, NULL, &ok)) {
      continue;
    }
    ok = ultraSide(out, mx, my, &kEdges[i], &side, tint);
  }
  if (!ok) return false;
  if (!wall) {
    pieceCorners(out, scratch, mx, my, open, baseY, lowY, &lot, tint, &ok);
    if (ok && gCapture != NULL && gCaptureHit &&
        gCapture->piece == SCENE3D_PIECE_CORNER_OUTER &&
        out->vertCount == gCaptureStart) {
      ok = ultraCornerDressing(out, mx, my, gCaptureTurn, &look, baseY, topY,
                               topY - (pitched ? 0.05f : U_COPING + 0.02f),
                               !pitched, tint);
    }
  }
  if (wall) {
    float roof[4];
    uint8_t capCol[4];
    uint32_t first = out->vertCount;
    roof[NW] = roof[SW] = roof[SE] = roof[NE] = roofY;
    ultraCol(capCol, look.stone, 0.93f, tint);
    ok = addCell(out, mx, my, roof, 0.0f, 0.0f, 1.0f, 1.0f, capCol,
                 SCENE3D_MATERIAL_MASONRY);
    markOne(out, first, SCENE3D_SURFACE_WALL_TOP, false, topY);
    ultraPart(out, first, U_PART_TOP);
    if (ok && scratch->detail) {
      ok = ultraWallTopDetail(out, mx, my, roofY, tint);
    }
    return ok;
  }
  if (pitched) {
    return ultraPitchedRoof(out, scratch, mx, my, mine, next, om, roofY,
                            &look, tint);
  }
  return ultraFlatRoof(out, scratch, mx, my, mine, next, open, roofY, topY,
                       &look, tint);
}

/* How high a wreck's rim stands at a corner of the map's grid, over the
 * wreck's own height: mostly low, here and there nearly the storey it
 * was. */
static float ultraRimAt(int gx, int gz) {
  uint32_t h = hashSquare(gx, gz, 601u);
  float u = hashUnit(h);
  if ((h >> 16) % 3u == 0u) return 0.45f + (U_WRECK_TOP - 0.45f) * u;
  return 0.10f + 0.30f * u;
}

/* Where a loose piece of a wreck may lie: on its own floor, or a little way
 * out over a neighbour that takes it. Returns the ground's height there. */
static float ultraGroundAt(const SoftCtx *ctx, int mx, int my, float fx,
                           float fz, const float *floorY) {
  if (floorY != NULL && fx >= 0.0f && fx <= 1.0f && fz >= 0.0f &&
      fz <= 1.0f) {
    return *floorY;
  }
  return softHeightIn(ctx, mx, my, fx, fz);
}

/* Loose bricks, lumps of wall, slabs and burnt beams strewn over part of a
 * square, from (fx0, fz0) to (fx1, fz1), `count` of them, each on the
 * ground there, or on floorY inside the square when that is given. */
static bool ultraStrew(Scene3dMesh *out, GroundScratch *scratch,
                       const SoftCtx *ctx, int mx, int my, float fx0,
                       float fz0, float fx1, float fz1, const float *floorY,
                       int count, uint32_t salt, const Rgb brick,
                       const uint8_t tint[4]) {
  const Rgb kConcrete = PALRGB(CONCRETE);
  const Rgb kCharred = PALRGB(CHAR);
  bool ok = true;
  int b;
  count = rubbleCount(count);
  for (b = 0; b < count && ok; b++) {
    uint32_t h = hashSquare(mx, my, salt + (uint32_t)b * 13u);
    float fx = fx0 + (fx1 - fx0) * hashUnit(h);
    float fz = fz0 + (fz1 - fz0) * hashUnit(h >> 7);
    float y = ultraGroundAt(ctx, mx, my, fx, fz, floorY);
    float turn = hashUnit(h >> 13) * PI_F;
    unsigned kind = (h >> 22) % 8u;
    uint8_t col[4];
    float hx, hy, hz, tip;
    if (kind < 4u) {
      /* A brick or two stuck together. */
      hx = 0.022f + 0.018f * (float)(kind & 1u);
      hy = 0.011f;
      hz = 0.013f;
      tip = (hashUnit(h >> 3) - 0.5f) * 0.6f;
      ultraCol(col, brick, 0.75f + 0.35f * hashUnit(h >> 17), tint);
    } else if (kind < 6u) {
      /* A lump of wall. */
      hx = 0.035f + 0.035f * hashUnit(h >> 5);
      hy = 0.016f + 0.016f * hashUnit(h >> 9);
      hz = 0.025f + 0.025f * hashUnit(h >> 11);
      tip = (hashUnit(h >> 3) - 0.5f) * 0.5f;
      ultraCol(col, brick, 0.70f + 0.25f * hashUnit(h >> 17), tint);
    } else if (kind < 7u) {
      /* A slab, tipped up on what lies under it. */
      hx = 0.09f + 0.05f * hashUnit(h >> 5);
      hy = 0.012f;
      hz = 0.06f + 0.04f * hashUnit(h >> 9);
      tip = 0.25f + 0.35f * hashUnit(h >> 3);
      ultraCol(col, kConcrete, 0.8f + 0.25f * hashUnit(h >> 17), tint);
    } else {
      /* A burnt beam. */
      hx = 0.16f + 0.08f * hashUnit(h >> 5);
      hy = 0.014f;
      hz = 0.014f;
      tip = (hashUnit(h >> 3) - 0.5f) * 0.4f;
      ultraCol(col, kCharred, 1.0f, tint);
    }
    if (overMineSign(scratch->signs, (float)mx + fx, (float)my + fz,
                     sqrtf(hx * hx + hz * hz))) {
      continue;
    }
    ok = ultraChunk(out, scratch, (float)mx + fx, y + hy * 0.6f, (float)my + fz,
                    hx, hy, hz, turn, tip, col, SCENE3D_MATERIAL_MASONRY,
                    kind < 6u ? SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN
                              : SCENE3D_FACE_ALL);
  }
  return ok;
}

/* A heap of fallen masonry over part of a square, from (fx0, fz0) to
 * (fx1, fz1), standing `tall` at its highest, its edge at the ground. */
static bool ultraHeap(Scene3dMesh *out, const SoftCtx *ctx, int mx, int my,
                      float fx0, float fz0, float fx1, float fz1, float tall,
                      const float *floorY, uint32_t salt, const Rgb brick,
                      const uint8_t tint[4]) {
  const Rgb kDust = PALRGB(DUST);
  /* How high each ring of the heap stands: the edge, then rounding up. */
  static const float kRise[5] = { 0.0f, 0.55f, 1.0f, 0.55f, 0.0f };
  float pos[5][5][3];
  uint8_t col[5][5][4];
  bool ok = true;
  int i, j, k;
  for (i = 0; i < 5; i++) {
    for (j = 0; j < 5; j++) {
      float u = (float)i / 4.0f, v = (float)j / 4.0f;
      float fx = fx0 + (fx1 - fx0) * u, fz = fz0 + (fz1 - fz0) * v;
      uint32_t h = hashSquare(mx * 5 + i, my * 5 + j, salt);
      float y = floorY != NULL ? *floorY : softHeightIn(ctx, mx, my, fx, fz);
      float rise = kRise[i] * kRise[j];
      Rgb mix;
      float m = hashUnit(h >> 9);
      if (rise > 0.0f) {
        y += tall * rise * (0.7f + 0.6f * hashUnit(h));
      } else {
        y -= 0.01f;
      }
      pos[i][j][0] = (float)mx + fx;
      pos[i][j][1] = y;
      pos[i][j][2] = (float)my + fz;
      for (k = 0; k < 3; k++) {
        mix[k] = (uint8_t)((float)brick[k] * m + (float)kDust[k] * (1.0f - m));
      }
      ultraCol(col[i][j], mix, 0.78f + 0.2f * rise, tint);
    }
  }
  for (i = 0; i < 4 && ok; i++) {
    for (j = 0; j < 4 && ok; j++) {
      float p[4][3];
      uint8_t c[4][4];
      uint32_t first = out->vertCount;
      memcpy(p[0], pos[i][j], sizeof(p[0]));
      memcpy(p[1], pos[i][j + 1], sizeof(p[1]));
      memcpy(p[2], pos[i + 1][j + 1], sizeof(p[2]));
      memcpy(p[3], pos[i + 1][j], sizeof(p[3]));
      memcpy(c[0], col[i][j], 4);
      memcpy(c[1], col[i][j + 1], 4);
      memcpy(c[2], col[i + 1][j + 1], 4);
      memcpy(c[3], col[i + 1][j], 4);
      ok = addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])c,
                       SCENE3D_MATERIAL_GROUND, true);
      markOne(out, first, SCENE3D_SURFACE_RUBBLE, false, 0.0f);
    }
  }
  return ok;
}

/* What a wreck's broken wall along one side is built from. */
typedef struct UWreckWall {
  const ULook *look;
  float        baseY, lowY, floorY;
  float        sa, sb;     /* where along the side it runs */
  float        endA, endB; /* its height at each end, over baseY */
  bool         capA, capB; /* an end standing free */
  bool         inner;      /* a wall inside a wreck, between two rooms */
  uint32_t     hash;
} UWreckWall;

/* A wreck's wall along side i: stretches of wall, each level or sloping,
 * up to a rim that is jagged and broken through in a place, brick outside
 * and sooty plaster inside, burnt black at the top, with the windows it had
 * gaping and the soot of the fire over them. */
static bool ultraWreckWall(Scene3dMesh *out, GroundScratch *scratch, int mx,
                           int my, int i, const UWreckWall *w,
                           const uint8_t tint[4]) {
  const Rgb kPlaster = PALRGB(RENDER);
  const Rgb kSoot = PALRGB(CHAR);
  const GroundEdge *e = &kEdges[i];
  const ULook *look = w->look;
  float node[6], at[6], tl[5], tr[5];
  float baseY = w->baseY;
  int breach = (int)(w->hash % 7u);
  float burn = 0.3f + 0.7f * hashUnit(w->hash >> 4);
  float faceFoot = w->inner ? w->floorY : w->lowY;
  uint8_t brickTop[4], brickFoot[4], plinth[4], plasterTop[4],
      plasterFoot[4], top[4], outTop[4], outFoot[4];
  float outMaterial = w->inner ? SCENE3D_MATERIAL_GROUND : look->wallMaterial;
  bool ok = true;
  int n, q;

  node[0] = w->endA;
  node[5] = w->endB;
  at[0] = w->sa;
  at[5] = w->sb;
  for (n = 1; n < 5; n++) {
    uint32_t hn = hashSquare((int)(w->hash & 0xFFFu), n, 641u);
    float t = (float)n / 5.0f + (hashUnit(hn) - 0.5f) * 0.08f;
    at[n] = w->sa + (w->sb - w->sa) * t;
    node[n] = node[0] + (node[5] - node[0]) * t +
              (hashUnit(hn >> 8) - 0.5f) * 0.30f;
    /* Never down to the floor, whose top is a little over baseY. */
    if (n == breach) node[n] = 0.06f + 0.04f * hashUnit(hn >> 16);
    if (node[n] < 0.06f) node[n] = 0.06f;
    if (node[n] > U_WRECK_TOP) node[n] = U_WRECK_TOP;
  }
  for (n = 0; n < 5; n++) {
    uint32_t hs = hashSquare((int)(w->hash & 0xFFFu), n, 653u);
    tl[n] = node[n];
    tr[n] = (hs & 1u) != 0u ? node[n] : node[n + 1];
  }
  ultraCol(plinth, look->brick, 0.55f, tint);
  ultraCol(brickFoot, look->brick, 0.85f, tint);
  ultraCol(plasterFoot, kPlaster, 0.78f, tint);
  for (n = 0; n < 5 && ok; n++) {
    uint32_t hs = hashSquare((int)(w->hash & 0xFFFu), n, 653u);
    float yl = baseY + tl[n], yr = baseY + tr[n];
    float p[4][3], facing[3];
    uint8_t c4[4][4];
    uint32_t first;
    float scorch = burn * (0.55f + 0.45f * hashUnit(hs >> 3));
    Rgb burnt;

    for (q = 0; q < 3; q++) {
      burnt[q] = (uint8_t)((float)look->brick[q] * (1.0f - 0.8f * scorch));
    }
    ultraCol(top, burnt, 0.85f, tint);
    ultraCol(brickTop, burnt, 1.0f, tint);
    for (q = 0; q < 3; q++) {
      burnt[q] = (uint8_t)((float)kPlaster[q] * (1.0f - 0.8f * scorch));
    }
    ultraCol(plasterTop, burnt, 1.0f, tint);
    memcpy(outTop, w->inner ? plasterTop : brickTop, 4);
    memcpy(outFoot, w->inner ? plasterFoot : brickFoot, 4);

    /* The face outside: the plinth, then up to the broken top. */
    first = out->vertCount;
    facing[0] = (float)e->dx;
    facing[1] = 0.0f;
    facing[2] = (float)e->dy;
    {
      float lift = w->inner ? w->floorY - baseY
                            : fminf(U_PLINTH, fminf(tl[n], tr[n]));
      if (!w->inner) {
        ok = ultraPanel(out, mx, my, e, at[n], at[n + 1], w->lowY,
                        baseY + lift, 0.0f, false, plinth, plinth,
                        look->wallMaterial);
      }
      if (ok) {
        ultraAt(p[0], mx, my, e, at[n], 0.0f, yl);
        ultraAt(p[1], mx, my, e, at[n], 0.0f, baseY + lift);
        ultraAt(p[2], mx, my, e, at[n + 1], 0.0f, baseY + lift);
        ultraAt(p[3], mx, my, e, at[n + 1], 0.0f, yr);
        ok = ultraQuad2(out, (const float (*)[3])p, outTop, outFoot,
                        outMaterial, facing);
      }
    }
    markOne(out, first, SCENE3D_SURFACE_HALF_WALL, false,
            baseY + SCENE3D_HALF_WALL_HEIGHT);
    /* The face inside. */
    if (ok) {
      for (q = 0; q < 3; q++) facing[q] = -facing[q];
      ultraAt(p[0], mx, my, e, at[n], U_WRECK_WALL, yl);
      ultraAt(p[1], mx, my, e, at[n], U_WRECK_WALL, w->floorY);
      ultraAt(p[2], mx, my, e, at[n + 1], U_WRECK_WALL, w->floorY);
      ultraAt(p[3], mx, my, e, at[n + 1], U_WRECK_WALL, yr);
      ok = ultraQuad2(out, (const float (*)[3])p, plasterTop, plasterFoot,
                      SCENE3D_MATERIAL_GROUND, facing);
    }
    /* The broken top, and the step up or down to the next stretch. */
    first = out->vertCount;
    if (ok) {
      ultraAt(p[0], mx, my, e, at[n], 0.0f, yl);
      ultraAt(p[1], mx, my, e, at[n], U_WRECK_WALL, yl);
      ultraAt(p[2], mx, my, e, at[n + 1], U_WRECK_WALL, yr);
      ultraAt(p[3], mx, my, e, at[n + 1], 0.0f, yr);
      for (q = 0; q < 4; q++) memcpy(c4[q], top, 4);
      facing[0] = 0.0f;
      facing[1] = 1.0f;
      facing[2] = 0.0f;
      ok = ultraQuad(out, (const float (*)[3])p, (const uint8_t (*)[4])c4,
                     SCENE3D_MATERIAL_MASONRY, facing);
    }
    if (ok && n < 4) {
      float nextTop = baseY + node[n + 1];
      if (fabsf(nextTop - yr) > 1e-3f) {
        ok = ultraJamb(out, mx, my, e, at[n + 1], 0.0f, U_WRECK_WALL,
                       fminf(nextTop, yr), fmaxf(nextTop, yr), nextTop > yr,
                       top, brickTop, look->wallMaterial);
      }
    }
    markOne(out, first, SCENE3D_SURFACE_HALF_WALL_TOP, false, 0.0f);
    /* A brick or two left standing on a level stretch. */
    if (ok && (hs & 1u) != 0u && tl[n] > 0.12f && (hs >> 8) % 3u != 0u) {
      float s = at[n] + (at[n + 1] - at[n]) * (0.2f + 0.6f * hashUnit(hs >> 12));
      float wide = 0.02f + 0.02f * hashUnit(hs >> 18);
      float pt[3];
      uint8_t col[4];
      ultraAt(pt, mx, my, e, s, U_WRECK_WALL * 0.5f, yl);
      ultraCol(col, look->brick, 0.55f + 0.2f * hashUnit(hs >> 22), tint);
      ok = ultraChunk(out, scratch, pt[0], yl + 0.016f, pt[2],
                      (e->dx != 0 ? U_WRECK_WALL * 0.45f : wide), 0.016f,
                      (e->dx != 0 ? wide : U_WRECK_WALL * 0.45f), 0.0f, 0.0f,
                      col, SCENE3D_MATERIAL_MASONRY,
                      SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
    }
  }
  /* An end of the wall standing free. */
  if (ok && w->capA) {
    ok = ultraJamb(out, mx, my, e, w->sa, 0.0f, U_WRECK_WALL, faceFoot,
                   baseY + node[0], true, top, outFoot, look->wallMaterial);
  }
  if (ok && w->capB) {
    ok = ultraJamb(out, mx, my, e, w->sb, 0.0f, U_WRECK_WALL, faceFoot,
                   baseY + node[5], false, top, outFoot, look->wallMaterial);
  }

  /* The windows it had, black holes through it where the wall still stands
     over them, and soot over each from the fire that came out of it. */
  if (ok && !w->inner) {
    float centre[2];
    int windows = look->windows, win, row;
    float half = look->winWide * 0.5f;
    uint8_t hole[4], soot[4], fade[4];
    ultraCol(hole, kSoot, 0.5f, tint);
    ultraCol(soot, kSoot, 1.0f, tint);
    ultraCol(fade, look->brick, 0.7f, tint);
    if (windows == 1) {
      centre[0] = 0.5f;
    } else {
      centre[0] = 0.29f;
      centre[1] = 0.71f;
    }
    for (win = 0; win < windows && ok; win++) {
      float s0 = centre[win] - half, s1 = centre[win] + half;
      float lowest = 10.0f;
      int sample;
      /* The lowest the rim is over the window. */
      for (sample = 0; sample <= 4; sample++) {
        float s = s0 + (s1 - s0) * (float)sample / 4.0f;
        for (n = 0; n < 5; n++) {
          if (s >= at[n] - 1e-4f && s <= at[n + 1] + 1e-4f) {
            float t = (s - at[n]) / fmaxf(at[n + 1] - at[n], 1e-4f);
            float y = tl[n] + (tr[n] - tl[n]) * t;
            if (y < lowest) lowest = y;
          }
        }
      }
      for (row = 0; row < gLayout->storeys && ok; row++) {
        float sill = ultraInStorey(row, U_LOW_SILL, U_HIGH_SILL);
        float head = ultraInStorey(row, U_LOW_HEAD, U_HIGH_HEAD);
        float plume;
        if (s0 < w->sa + 0.02f || s1 > w->sb - 0.02f) continue;
        if (lowest < head + 0.04f) continue;
        ok = ultraPanel(out, mx, my, e, s0, s1, baseY + sill, baseY + head,
                        -0.004f, false, hole, hole, SCENE3D_MATERIAL_PLAIN) &&
             ultraPanel(out, mx, my, e, s0, s1, baseY + sill, baseY + head,
                        U_WRECK_WALL + 0.004f, true, hole, hole,
                        SCENE3D_MATERIAL_PLAIN);
        plume = fminf(head + 0.24f, lowest - 0.01f);
        if (ok && plume > head + 0.04f) {
          float p[4][3], facing[3];
          ultraAt(p[0], mx, my, e, s0 + 0.03f, -0.004f, baseY + plume);
          ultraAt(p[1], mx, my, e, s0 - 0.01f, -0.004f, baseY + head);
          ultraAt(p[2], mx, my, e, s1 + 0.01f, -0.004f, baseY + head);
          ultraAt(p[3], mx, my, e, s1 - 0.03f, -0.004f, baseY + plume);
          facing[0] = (float)e->dx;
          facing[1] = 0.0f;
          facing[2] = (float)e->dy;
          ok = ultraQuad2(out, (const float (*)[3])p, fade, soot,
                          look->wallMaterial, facing);
        }
      }
    }
  }
  return ok;
}

/* A half building in the miniature look: a wreck. */
static bool ultraWreck(Scene3dMesh *out, GroundScratch *scratch,
                       const SoftCtx *ctx, int mx, int my,
                       const GroundSquare *mine, const GroundSquare next[8],
                       const uint8_t *heights, const uint8_t tint[4]) {
  const Rgb kFloor = PALRGB(RUBBLE);
  const Rgb kSoot = PALRGB(CHAR);
  const Rgb kBoards = PALRGB(WOOD);
  static const int kGrid[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
  ULook look;
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float lowY = mine->corner[0];
  float floorY = baseY + 0.035f;
  float rim[4];
  uint32_t h = hashSquare(mx, my, 613u);
  unsigned kind = h % 4u;
  bool open[8], spill[4], anyOpen = false;
  float standing[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
  float spillOut = gLayout->rubbleSpill;
  bool ok = true, floorPiece, inside;
  PiecePlace pl;
  PieceLot lot;
  int i, c, k;

  ultraLook(&look, ultraLotKey(mx, my));
  ultraPieceLot(&lot, &look, look.parapet);
  for (i = 0; i < 8; i++) open[i] = !wallHidden(mine, &next[i], heights);
  for (i = 0; i < 4; i++) spill[i] = ultraTakesSpill(next[i].kind);
  for (c = 0; c < 4; c++) {
    rim[c] = ultraRimAt(mx + kGrid[c][0], my + kGrid[c][1]);
    if (gCapture != NULL && gCapture->wreckRim > 0.0f) {
      rim[c] = gCapture->wreckRim;
    }
  }

  /* A skin's floor, and what lies on it, each in place of the square's
     own. */
  pieceAt(&pl, (int)(h >> 28) & 3, baseY, lowY, &lot, tint);
  floorPiece = pieceTake(out, scratch, SCENE3D_PIECE_WRECK_FLOOR,
                         hashSquare(mx, my, 1653u), mx, my, &pl, NULL, &ok);
  pieceAt(&pl, (int)(h >> 26) & 3, baseY, lowY, &lot, tint);
  inside = pieceTake(out, scratch, SCENE3D_PIECE_WRECK_INSIDE,
                     hashSquare(mx, my, 1657u), mx, my, &pl, NULL, &ok);

  /* The floor: a slab over the whole square, dust over it, burnt black and
     bare boards in places. Each point's colour comes from where it is, so
     the floors of wrecks side by side run into each other. */
  if (!floorPiece) {
    uint8_t side[4];
    uint32_t first = out->vertCount;
    ultraCol(side, look.brick, 0.55f, tint);
    ok = addBoxIn(out, mx, my, 0.0f, 0.0f, 1.0f, 1.0f, lowY, floorY, side,
                  SCENE3D_FACE_SIDES, SCENE3D_MATERIAL_MASONRY);
    markOne(out, first, SCENE3D_SURFACE_HALF_WALL, false,
            baseY + SCENE3D_HALF_WALL_HEIGHT);
  }
  if (!floorPiece) {
    uint8_t col[4][4][4];
    for (i = 0; i < 4; i++) {
      for (k = 0; k < 4; k++) {
        uint32_t hf = hashSquare(mx * 3 + i, my * 3 + k, 619u);
        float m = hashUnit(hf >> 5);
        Rgb mix;
        int q;
        for (q = 0; q < 3; q++) {
          float dust = (float)kFloor[q] * (0.85f + 0.2f * hashUnit(hf >> 11));
          float other = (hf % 4u) == 0u ? (float)kSoot[q] * 1.4f
                        : (hf % 4u) == 1u ? (float)kBoards[q]
                                          : dust;
          mix[q] = (uint8_t)(dust + (other - dust) * m);
        }
        ultraCol(col[i][k], mix, 1.0f, tint);
      }
    }
    for (i = 0; i < 3 && ok; i++) {
      for (k = 0; k < 3 && ok; k++) {
        float p[4][3];
        uint8_t qc[4][4];
        uint32_t first = out->vertCount;
        int q;
        static const int kAt[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
        for (q = 0; q < 4; q++) {
          p[q][0] = (float)mx + (float)(i + kAt[q][0]) / 3.0f;
          p[q][1] = floorY;
          p[q][2] = (float)my + (float)(k + kAt[q][1]) / 3.0f;
          memcpy(qc[q], col[i + kAt[q][0]][k + kAt[q][1]], 4);
        }
        ok = addQuadCols(out, (const float (*)[3])p, (const uint8_t (*)[4])qc,
                         SCENE3D_MATERIAL_GROUND, true);
        markOne(out, first, SCENE3D_SURFACE_HALF_WALL_TOP, false, 0.0f);
      }
    }
  }

  /* The walls along each open side, broken to a jagged rim; the north and
     south ones run the whole side and the east and west ones stop against
     them. Inside, a lower broken wall where the south or east side meets
     another wreck, on two such sides in three, so a block of wrecks is
     rooms and not one floor. */
  for (i = 0; i < 4 && ok; i++) {
    const GroundEdge *e = &kEdges[i];
    int ja = ultraSideAt(i, e->a), jb = ultraSideAt(i, e->b);
    UWreckWall wall;
    wall.look = &look;
    wall.baseY = baseY;
    wall.lowY = lowY;
    wall.floorY = floorY;
    wall.sa = i >= 2 && open[ja] ? U_WRECK_WALL : 0.0f;
    wall.sb = i >= 2 && open[jb] ? 1.0f - U_WRECK_WALL : 1.0f;
    wall.endA = rim[e->a];
    wall.endB = rim[e->b];
    wall.capA = !open[ja];
    wall.capB = !open[jb];
    wall.inner = false;
    wall.hash = hashSquare(mx * 4 + i, my, 631u);
    if (!open[i]) {
      if ((i != 1 && i != 2) ||
          next[i].kind != SCENE3D_GROUND_HALF_BUILDING ||
          wall.hash % 3u == 0u) {
        continue;
      }
      wall.inner = true;
      wall.endA *= 0.7f;
      wall.endB *= 0.7f;
      wall.capA = wall.capB = true;
    }
    pieceAt(&pl, kSideTurn[i], baseY, lowY, &lot, tint);
    /* The piece's west end is the side's corner b. */
    if (wall.capB) pl.lot.choices |= SCENE3D_PIECE_CHOICE(WEST_END);
    if (wall.capA) pl.lot.choices |= SCENE3D_PIECE_CHOICE(EAST_END);
    pl.rims = true;
    pl.rimWest = rim[e->b];
    pl.rimEast = rim[e->a];
    if (wall.inner ||
        !pieceTake(out, scratch, SCENE3D_PIECE_WRECK_WALL, wall.hash, mx, my,
                   &pl, NULL, &ok)) {
      ok = ultraWreckWall(out, scratch, mx, my, i, &wall, tint);
    }
    /* How high a wall stands at each of its corners, for what is left of
       the floor above. */
    standing[e->a] = fmaxf(standing[e->a], wall.endA);
    standing[e->b] = fmaxf(standing[e->b], wall.endB);
    anyOpen = anyOpen || open[i];
  }

  /* A floor that was over the room, left in a corner where the walls still
     stand that high, with a joist poking out of the broken edge. */
  for (c = 0; c < 4 && ok && !inside; c++) {
    float cx = (float)(mx + kGrid[c][0]), cz = (float)(my + kGrid[c][1]);
    float sx = kGrid[c][0] != 0 ? -1.0f : 1.0f;
    float sz = kGrid[c][1] != 0 ? -1.0f : 1.0f;
    float y = baseY + 0.47f;
    float reach = 0.30f + 0.12f * hashUnit(hashSquare(mx, my, 661u + (uint32_t)c));
    float outline[3][2], lo, hi;
    uint8_t col[4], joist[4];
    if (standing[c] < 0.55f) continue;
    /* The Y axis prism's outline is (z, x), counter-clockwise from above. */
    outline[0][0] = cz;
    outline[0][1] = cx;
    outline[1][0] = cz + sz * reach;
    outline[1][1] = cx;
    outline[2][0] = cz;
    outline[2][1] = cx + sx * reach;
    if ((outline[1][0] - outline[0][0]) * (outline[2][1] - outline[0][1]) -
            (outline[1][1] - outline[0][1]) * (outline[2][0] - outline[0][0]) <
        0.0f) {
      float t0 = outline[1][0], t1 = outline[1][1];
      outline[1][0] = outline[2][0];
      outline[1][1] = outline[2][1];
      outline[2][0] = t0;
      outline[2][1] = t1;
    }
    lo = y - 0.04f;
    hi = y;
    ultraCol(col, kFloor, 0.75f, tint);
    ok = scene3dMeshAddPrism(out, (const float (*)[2])outline, 3, 1, lo, hi,
                             col, SCENE3D_CAP_BOTH);
    ultraCol(joist, kSoot, 1.4f, tint);
    if (ok) {
      float jx = cx + sx * reach * 0.65f, jz = cz + sz * reach * 0.35f;
      ok = ultraChunk(out, scratch, jx + sx * 0.04f, lo - 0.01f,
                      jz + sz * 0.04f, 0.09f, 0.012f, 0.012f,
                      PI_F * 0.25f * (sx * sz > 0.0f ? -1.0f : 1.0f), -0.15f,
                      joist, SCENE3D_MATERIAL_PLAIN, SCENE3D_FACE_ALL);
    }
  }

  /* What fell: the roof come down and leaning on a wall, a heap, burnt
     beams. */
  if (ok && !inside && (kind == 0u || kind == 2u) &&
      !(gCapture != NULL && gCapture->noFallenRoof)) {
    /* The slab rests on the inside of the highest wall's rim and its other
       end on the floor. */
    int best = -1;
    float bestY = 0.0f;
    for (i = 0; i < 4; i++) {
      float y = 0.0f;
      if (!open[i]) continue;
      for (c = 0; c < 4; c++) {
        if (c == kEdges[i].a || c == kEdges[i].b) y += rim[c] * 0.5f;
      }
      if (y > bestY) {
        bestY = y;
        best = i;
      }
    }
    if (best >= 0 && bestY > 0.2f) {
      const GroundEdge *e = &kEdges[best];
      float p[4][3], q[4][3], facing[3] = { 0.0f, 1.0f, 0.0f };
      uint8_t col[4][4], under[4][4];
      float s0 = 0.18f + 0.1f * hashUnit(h >> 4);
      float s1 = 0.80f - 0.1f * hashUnit(h >> 9);
      float highY = baseY + bestY * 0.8f, farD = 0.72f + 0.15f * hashUnit(h >> 13);
      int v;
      ultraAt(p[0], mx, my, e, s0, U_WRECK_WALL + 0.01f, highY);
      ultraAt(p[1], mx, my, e, s0, farD, floorY + 0.02f);
      ultraAt(p[2], mx, my, e, s1, farD, floorY + 0.06f);
      ultraAt(p[3], mx, my, e, s1, U_WRECK_WALL + 0.01f, highY - 0.06f);
      for (v = 0; v < 4; v++) {
        /* The roof it was, dirty, and burnt where it lies on the floor. */
        ultraCol(col[v], look.roof,
                 (v == 1 || v == 2 ? 0.45f : 0.75f) *
                     (0.85f + 0.2f * hashUnit(h >> (v * 3))),
                 tint);
        ultraCol(under[v], kSoot, 1.6f, tint);
        memcpy(q[v], p[v], sizeof(q[v]));
        q[v][1] -= 0.035f;
      }
      ok = ultraQuad(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                     SCENE3D_MATERIAL_MASONRY, facing);
      facing[1] = -1.0f;
      ok = ok && ultraQuad(out, (const float (*)[3])q,
                           (const uint8_t (*)[4])under,
                           SCENE3D_MATERIAL_PLAIN, facing);
      /* Its broken edges. */
      for (v = 0; v < 4 && ok; v++) {
        float r[4][3], mid[3];
        int w2 = (v + 1) & 3, m2;
        memcpy(r[0], p[v], sizeof(r[0]));
        memcpy(r[1], q[v], sizeof(r[1]));
        memcpy(r[2], q[w2], sizeof(r[2]));
        memcpy(r[3], p[w2], sizeof(r[3]));
        for (m2 = 0; m2 < 3; m2++) {
          mid[m2] = (p[v][m2] + p[w2][m2]) * 0.5f -
                    (p[0][m2] + p[1][m2] + p[2][m2] + p[3][m2]) * 0.25f;
        }
        ok = ultraQuad(out, (const float (*)[3])r,
                       (const uint8_t (*)[4])under, SCENE3D_MATERIAL_PLAIN,
                       mid);
      }
    }
  }
  if (ok && !inside) {
    /* A heap, big where the wreck fell in on itself. */
    float hx = 0.18f + 0.3f * hashUnit(h >> 5);
    float hz = 0.18f + 0.3f * hashUnit(h >> 12);
    float wide = kind == 1u ? 0.75f : 0.45f;
    float tall = kind == 1u ? 0.22f : 0.12f;
    if (hx + wide > 0.95f) hx = 0.95f - wide;
    if (hz + wide > 0.95f) hz = 0.95f - wide;
    ok = ultraHeap(out, ctx, mx, my, hx, hz, hx + wide, hz + wide, tall,
                   &floorY, 671u, look.brick, tint);
  }
  /* Loose pieces inside, and spilling out over the open sides that take
     them. */
  if (ok && !inside) {
    float onFloor = floorY + 0.01f;
    ok = ultraStrew(out, scratch, ctx, mx, my, 0.15f, 0.15f, 0.85f, 0.85f,
                    &onFloor, (anyOpen ? 5 : 3) + (int)((h >> 20) % 4u), 677u, look.brick,
                    tint);
  }
  for (i = 0; i < 4 && ok; i++) {
    const GroundEdge *e = &kEdges[i];
    float fx0, fz0, fx1, fz1;
    if (!open[i] || !spill[i]) continue;
    pieceAt(&pl, kSideTurn[i], baseY, lowY, &lot, tint);
    pl.z0 = -spillOut;
    pl.z1 = 0.0f;
    if (pieceTake(out, scratch, SCENE3D_PIECE_SPILL_STRIP,
                  hashSquare(mx, my, 1663u + (uint32_t)i), mx, my, &pl, ctx,
                  &ok)) {
      continue;
    }
    /* A strip along the side, just outside it. */
    if (e->dx != 0) {
      fx0 = e->dx > 0 ? 1.02f : -spillOut;
      fx1 = e->dx > 0 ? 1.0f + spillOut : -0.02f;
      fz0 = 0.08f;
      fz1 = 0.92f;
    } else {
      fz0 = e->dy > 0 ? 1.02f : -spillOut;
      fz1 = e->dy > 0 ? 1.0f + spillOut : -0.02f;
      fx0 = 0.08f;
      fx1 = 0.92f;
    }
    ok = ultraStrew(out, scratch, ctx, mx, my, fx0, fz0, fx1, fz1, &floorY,
                    5 + (int)(hashSquare(mx, my, 683u + (uint32_t)i) % 5u),
                    691u + (uint32_t)i * 101u, look.brick, tint);
  }
  return ok;
}

/* Which way the wall a square is part of runs: 0 east to west, 1 north to
 * south, the way of the longer line of building through it. */
static int ultraWallWay(const OverviewMap *om, int mx, int my) {
  int reach = gLayout->wallRun;
  int runX = 1, runY = 1, k;
  for (k = 1; k < reach && ultraBuiltAt(om, mx - k, my); k++) runX++;
  for (k = 1; k < reach && ultraBuiltAt(om, mx + k, my); k++) runX++;
  for (k = 1; k < reach && ultraBuiltAt(om, mx, my - k); k++) runY++;
  for (k = 1; k < reach && ultraBuiltAt(om, mx, my + k); k++) runY++;
  return runX >= runY ? 0 : 1;
}

/* A wall's look: one brick for eight squares or so, as ultraBuilding gives
 * a wall. */
static void ultraWallLook(ULook *look, int mx, int my) {
  ultraLook(look, hashSquare(mx >> 3, my >> 3, 431u));
  look->roofKind = U_ROOF_FLAT;
  look->quoins = false;
}

/* A point of a wall square that runs `way`: u along the wall from its west
 * or north end, d across it from its north or west face, y up. */
static void ultraWallPoint(float p[3], int mx, int my, int way, float u,
                           float d, float y) {
  p[0] = (float)mx + (way == 0 ? u : d);
  p[1] = y;
  p[2] = (float)my + (way == 0 ? d : u);
}

/* The way out of a wall's face, the north or west face for side 0. */
static void ultraWallOut(float out[3], int way, int side) {
  float sign = side == 0 ? -1.0f : 1.0f;
  out[0] = way == 0 ? 0.0f : sign;
  out[1] = 0.0f;
  out[2] = way == 0 ? sign : 0.0f;
}

/* How high a breached wall stands where it meets another breached square
 * of the same wall, over its own height: from the line between them alone,
 * so both build the same. */
static float ultraBreachMeet(int gx, int gy, int way) {
  uint32_t h = hashSquare(gx, gy, 1531u + (uint32_t)way);
  return 0.22f + 0.36f * hashUnit(h);
}

/* One quad of a breached wall: p in order round it, its two top corners
 * p[0] and p[3] coloured top and its two foot corners foot. */
static bool ultraBreachQuad(Scene3dMesh *out, const float p[4][3],
                            const uint8_t top[4], const uint8_t foot[4],
                            float material, const float facing[3],
                            int surface, float surfaceTop, float part) {
  uint32_t first = out->vertCount;
  bool ok = ultraQuad2(out, p, top, foot, material, facing);
  markOne(out, first, surface, false, surfaceTop);
  ultraPart(out, first, part);
  return ok;
}

#define U_BREACH_NODES 9 /* points along a breached wall's broken top */

/* Whether the square at an end of a breached wall running `way` goes on
 * with the wall: a building, or a half building that is itself a breach in
 * a wall running the same way. A half building that is a wreck, or a breach
 * in a wall across this one, builds nothing to meet this wall's end, which
 * then stands free. */
static bool ultraBreachJoins(const OverviewMap *om, const GroundSquare *n,
                             int way) {
  if (n->kind == SCENE3D_GROUND_BUILDING) return true;
  return n->kind == SCENE3D_GROUND_HALF_BUILDING &&
         ultraIsWall(om, n->mx, n->my) && ultraWallWay(om, n->mx, n->my) == way;
}

/* How high a breached wall square stands at its two ends (endSq, its
 * neighbours there, west or north first), over its own height: a standing
 * neighbour's full height, one breached in the same wall's from the line
 * between them (ultraBreachMeet), and anything else low. standing says which ends meet
 * a standing wall, and flat how far along from such an end the top stays
 * whole. h is the square's hash (salt 1543). */
static void ultraBreachEnds(const OverviewMap *om,
                            const GroundSquare *const endSq[2], int mx, int my,
                            int way, uint32_t h, bool standing[2],
                            float endY[2], float flat[2]) {
  int e;
  for (e = 0; e < 2; e++) {
    const GroundSquare *n = endSq[e];
    int gx = way == 0 ? mx + e : mx, gy = way == 0 ? my : my + e;
    standing[e] = n->kind == SCENE3D_GROUND_BUILDING;
    if (standing[e]) {
      endY[e] = SCENE3D_WALL_HEIGHT;
      flat[e] = 0.04f + 0.08f * hashUnit(h >> (16 + e * 4));
    } else if (ultraBreachJoins(om, n, way)) {
      endY[e] = ultraBreachMeet(gx, gy, way);
      flat[e] = 0.0f;
    } else {
      endY[e] = 0.10f + 0.12f * hashUnit(hashSquare(gx, gy, 1549u));
      flat[e] = 0.0f;
    }
  }
}

/* A breach's choices for its pieces: an end whose neighbour stands whole,
 * and an end that stands free, where the wall goes on as rubble or stops;
 * endSq west or north first, which is the piece's west. */
static void breachChoices(PieceLot *lot, const OverviewMap *om,
                          const GroundSquare *const endSq[2], int way,
                          const bool standing[2]) {
  int e;
  for (e = 0; e < 2; e++) {
    bool loose = !ultraBreachJoins(om, endSq[e], way);
    if (standing[e]) {
      lot->choices |= e == 0 ? SCENE3D_PIECE_CHOICE(WEST_WHOLE)
                             : SCENE3D_PIECE_CHOICE(EAST_WHOLE);
    }
    if (loose) {
      lot->choices |= e == 0 ? SCENE3D_PIECE_CHOICE(WEST_END)
                             : SCENE3D_PIECE_CHOICE(EAST_END);
    }
  }
}

/* A half building in the line of a wall in the miniature look: the wall broken
 * down in a jagged V or in steps to a low stump, its brick and coping
 * running on unbroken from a neighbour that still stands, the rubble core
 * showing along the broken top and down each step, and bricks and coping
 * stones fallen to both sides. Its ends meet a breached neighbour at the
 * height the line between them gives (ultraBreachMeet). */
static bool ultraBreach(Scene3dMesh *out, GroundScratch *scratch,
                        const SoftCtx *ctx, int mx, int my,
                        const GroundSquare *mine, const GroundSquare next[8],
                        const OverviewMap *om, const uint8_t tint[4]) {
  /* The core: broken brick and mortar, whatever the wall's face is. */
  const Rgb kCore = PALRGB(RUBBLE);
  ULook look;
  USide face;
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float lowY = mine->corner[0];
  float topY = baseY + SCENE3D_WALL_HEIGHT;
  float capY = topY - U_COPING;
  float halfTop = baseY + SCENE3D_HALF_WALL_HEIGHT;
  int way = ultraWallWay(om, mx, my);
  uint32_t h = hashSquare(mx, my, 1543u);
  bool stepped = h % 3u != 0u;
  /* The neighbours at the wall's two ends, west or north first, and on its
     two faces. */
  const GroundSquare *endSq[2], *faceSq[2];
  float endY[2], flat[2], u[U_BREACH_NODES], y[2][U_BREACH_NODES];
  float sTop0[2][U_BREACH_NODES], sTop1[2][U_BREACH_NODES];
  float lowest = 0.08f + 0.10f * hashUnit(h >> 4);
  float dip = 0.32f + 0.36f * hashUnit(h >> 12);
  uint8_t plinth[4], capCol[4], stone[4];
  bool standing[2], ok = true, wallPiece;
  int e, k, s, c;
  uint32_t rubbleFirst;
  PieceLot lot;

  ultraWallLook(&look, mx, my);
  /* Its parts are weathered as standing on its own square. */
  gUltraPartBase = (float)mine->height;
  memset(&face, 0, sizeof(face));
  face.look = &look;
  face.baseY = baseY;
  face.lowY = lowY;
  face.capY = capY;
  face.topY = topY;
  face.wall = true;
  /* next[]: north, south, east, west. */
  endSq[0] = way == 0 ? &next[3] : &next[0];
  endSq[1] = way == 0 ? &next[2] : &next[1];
  faceSq[0] = way == 0 ? &next[0] : &next[3];
  faceSq[1] = way == 0 ? &next[1] : &next[2];
  ultraBreachEnds(om, endSq, mx, my, way, h, standing, endY, flat);
  ultraPieceLot(&lot, &look, 0.0f);
  breachChoices(&lot, om, endSq, way, standing);
  /* A skin's breached wall, its ends meeting its neighbours'. */
  {
    PiecePlace pl;
    pieceAt(&pl, way == 0 ? 0 : 1, baseY, lowY, &lot, tint);
    pl.rims = true;
    pl.rimWest = endY[0];
    pl.rimEast = endY[1];
    wallPiece = pieceTake(out, scratch, SCENE3D_PIECE_WALL_BREACH,
                          hashSquare(mx, my, 1667u), mx, my, &pl, NULL, &ok);
  }
  /* The broken top: from each end down to the stump at `dip` along it,
     ragged in a V, or level stretches stepping down a course or two at a
     time. Each face's top differs a little from the other's. */
  for (k = 0; k < U_BREACH_NODES; k++) {
    float t = (float)k / (float)(U_BREACH_NODES - 1);
    uint32_t hk = hashSquare(mx * 16 + k, my, 1553u);
    /* Ragged: up and down by turns along a V, anyhow along steps. */
    float jag = stepped ? (hashUnit(hk) - 0.5f) * 0.22f
                        : ((k & 1) != 0 ? -1.0f : 1.0f) *
                              (0.03f + 0.08f * hashUnit(hk));
    float height;
    if (k > 0 && k < U_BREACH_NODES - 1) {
      t += (hashUnit(hk >> 8) - 0.5f) * 0.06f;
    }
    u[k] = t;
    if (t <= flat[0] + 1e-4f && standing[0]) {
      height = SCENE3D_WALL_HEIGHT;
      jag = 0.0f;
    } else if (t >= 1.0f - flat[1] - 1e-4f && standing[1]) {
      height = SCENE3D_WALL_HEIGHT;
      jag = 0.0f;
    } else if (t < dip) {
      float from = standing[0] ? flat[0] : 0.0f;
      float f = (dip - t) / fmaxf(dip - from, 0.05f);
      height = lowest + (endY[0] - lowest) * powf(fminf(f, 1.0f), 1.25f);
    } else {
      float to = standing[1] ? 1.0f - flat[1] : 1.0f;
      float f = (t - dip) / fmaxf(to - dip, 0.05f);
      height = lowest + (endY[1] - lowest) * powf(fminf(f, 1.0f), 1.25f);
    }
    if (k == 0 || k == U_BREACH_NODES - 1) jag = 0.0f;
    if (k == 0) height = endY[0];
    if (k == U_BREACH_NODES - 1) height = endY[1];
    if (height < SCENE3D_WALL_HEIGHT - 1e-3f) height += jag;
    if (stepped && height < SCENE3D_WALL_HEIGHT - 1e-3f) {
      /* To a course of brick, a twelfth of the wall, and now and then
         two stretches broken to the same course. */
      height = floorf(height * 12.0f + 0.5f) / 12.0f;
      if (k > 1 && k < U_BREACH_NODES - 1 && (hk >> 24) % 3u == 0u &&
          fabsf(y[0][k - 1] - baseY - height) < 0.10f) {
        height = y[0][k - 1] - baseY;
      }
    }
    if (height < 0.06f) height = 0.06f;
    if (height > SCENE3D_WALL_HEIGHT) height = SCENE3D_WALL_HEIGHT;
    y[0][k] = baseY + height;
    y[1][k] = baseY + height;
    if (height < SCENE3D_WALL_HEIGHT - 1e-3f && k > 0 &&
        k < U_BREACH_NODES - 1) {
      y[1][k] += (hashUnit(hk >> 16) - 0.5f) * 0.06f;
    }
  }
  ultraCol(plinth, look.brick, 0.55f, tint);
  ultraCol(capCol, look.stone, 0.93f, tint);
  ultraCol(stone, look.stone, 1.0f, tint);

  /* Each stretch's top at its two ends. A stepped wall is level along each
     stretch, at the height of its end away from the stump, and stands up or
     down where the next begins. */
  for (k = 0; k + 1 < U_BREACH_NODES; k++) {
    for (s = 0; s < 2; s++) {
      if (stepped) {
        sTop0[s][k] = sTop1[s][k] = u[k + 1] <= dip ? y[s][k] : y[s][k + 1];
      } else {
        sTop0[s][k] = y[s][k];
        sTop1[s][k] = y[s][k + 1];
      }
    }
  }
  for (k = 0; k + 1 < U_BREACH_NODES && ok && !wallPiece; k++) {
    float u0 = u[k], u1 = u[k + 1];
    float t0[2], t1[2];
    bool full;
    for (s = 0; s < 2; s++) {
      t0[s] = sTop0[s][k];
      t1[s] = sTop1[s][k];
    }
    full = t0[0] >= topY - 1e-3f && t1[0] >= topY - 1e-3f;
    /* Its two faces: the plinth, the brick up to the broken top or to the
       coping, and the coping's band where it still stands. */
    for (s = 0; s < 2 && ok; s++) {
      float facing[3], p[4][3], d = (float)s;
      float bodyFoot = baseY + U_PLINTH;
      float b0 = fminf(t0[s], capY), b1 = fminf(t1[s], capY);
      uint8_t topCol[4], footCol[4];
      ultraWallOut(facing, way, s);
      if (fminf(t0[s], t1[s]) <= bodyFoot) bodyFoot = fminf(t0[s], t1[s]);
      ultraWallPoint(p[0], mx, my, way, u0, d, bodyFoot);
      ultraWallPoint(p[1], mx, my, way, u0, d, lowY);
      ultraWallPoint(p[2], mx, my, way, u1, d, lowY);
      ultraWallPoint(p[3], mx, my, way, u1, d, bodyFoot);
      ok = ultraBreachQuad(out, (const float (*)[3])p, plinth, plinth,
                           look.wallMaterial, facing,
                           SCENE3D_SURFACE_HALF_WALL, halfTop,
                           U_PART_BREACH);
      ultraWallAt(topCol, &face, fminf(fmaxf(b0, b1), capY - 1e-3f), tint);
      ultraWallAt(footCol, &face, bodyFoot + 1e-3f, tint);
      if (ok && fmaxf(b0, b1) > bodyFoot + 1e-4f) {
        ultraWallPoint(p[0], mx, my, way, u0, d, fmaxf(b0, bodyFoot));
        ultraWallPoint(p[1], mx, my, way, u0, d, bodyFoot);
        ultraWallPoint(p[2], mx, my, way, u1, d, bodyFoot);
        ultraWallPoint(p[3], mx, my, way, u1, d, fmaxf(b1, bodyFoot));
        ok = ultraBreachQuad(out, (const float (*)[3])p, topCol, footCol,
                             look.wallMaterial, facing,
                             SCENE3D_SURFACE_HALF_WALL, halfTop,
                             U_PART_BREACH);
      }
      if (ok && fmaxf(t0[s], t1[s]) > capY + 1e-4f) {
        ultraWallPoint(p[0], mx, my, way, u0, d, fmaxf(t0[s], capY));
        ultraWallPoint(p[1], mx, my, way, u0, d, capY);
        ultraWallPoint(p[2], mx, my, way, u1, d, capY);
        ultraWallPoint(p[3], mx, my, way, u1, d, fmaxf(t1[s], capY));
        ok = ultraBreachQuad(out, (const float (*)[3])p, stone, stone,
                             SCENE3D_MATERIAL_PLAIN, facing,
                             SCENE3D_SURFACE_HALF_WALL, halfTop,
                             U_PART_TOP);
      }
      /* The coping standing out where the wall stands whole. */
      if (ok && full) {
        float q[4][3], up[3] = { 0.0f, 1.0f, 0.0f };
        float out1 = s == 0 ? -U_STAND_OUT : 1.0f + U_STAND_OUT;
        ultraWallPoint(p[0], mx, my, way, u0, out1, topY);
        ultraWallPoint(p[1], mx, my, way, u0, out1, topY - 0.035f);
        ultraWallPoint(p[2], mx, my, way, u1, out1, topY - 0.035f);
        ultraWallPoint(p[3], mx, my, way, u1, out1, topY);
        ok = ultraBreachQuad(out, (const float (*)[3])p, stone, stone,
                             SCENE3D_MATERIAL_PLAIN, facing,
                             SCENE3D_SURFACE_HALF_WALL, halfTop,
                             U_PART_TOP);
        ultraWallPoint(q[0], mx, my, way, u0, d, topY);
        ultraWallPoint(q[1], mx, my, way, u0, out1, topY);
        ultraWallPoint(q[2], mx, my, way, u1, out1, topY);
        ultraWallPoint(q[3], mx, my, way, u1, d, topY);
        ok = ok && ultraBreachQuad(out, (const float (*)[3])q, stone, stone,
                                   SCENE3D_MATERIAL_PLAIN, up,
                                   SCENE3D_SURFACE_HALF_WALL_TOP, 0.0f,
                                   U_PART_TOP);
        for (c = 0; c < 3; c++) up[c] = -up[c];
        ultraWallPoint(q[0], mx, my, way, u0, d, topY - 0.035f);
        ultraWallPoint(q[1], mx, my, way, u0, out1, topY - 0.035f);
        ultraWallPoint(q[2], mx, my, way, u1, out1, topY - 0.035f);
        ultraWallPoint(q[3], mx, my, way, u1, d, topY - 0.035f);
        ok = ok && ultraBreachQuad(out, (const float (*)[3])q, stone, stone,
                                   SCENE3D_MATERIAL_PLAIN, up,
                                   SCENE3D_SURFACE_HALF_WALL, halfTop,
                                   U_PART_TOP);
      }
    }
    /* The top: the wall's top where it stands whole, and the broken core
       where it does not, rough and darker in its hollows. */
    if (ok) {
      float p[4][3], up[3] = { 0.0f, 1.0f, 0.0f };
      uint8_t col[4][4];
      uint32_t first = out->vertCount;
      ultraWallPoint(p[0], mx, my, way, u0, 0.0f, t0[0]);
      ultraWallPoint(p[1], mx, my, way, u0, 1.0f, t0[1]);
      ultraWallPoint(p[2], mx, my, way, u1, 1.0f, t1[1]);
      ultraWallPoint(p[3], mx, my, way, u1, 0.0f, t1[0]);
      for (c = 0; c < 4; c++) {
        uint32_t hc = hashSquare(mx * 16 + k, my * 4 + c, 1559u);
        Rgb mix;
        int q;
        float m = hashUnit(hc);
        if (full) {
          memcpy(col[c], capCol, 4);
          continue;
        }
        for (q = 0; q < 3; q++) {
          mix[q] = (uint8_t)((float)kCore[q] * (1.0f - m * 0.5f) +
                             (float)look.brick[q] * m * 0.5f);
        }
        ultraCol(col[c], mix, 0.62f + 0.30f * hashUnit(hc >> 8), tint);
      }
      ok = ultraQuad(out, (const float (*)[3])p, (const uint8_t (*)[4])col,
                     SCENE3D_MATERIAL_MASONRY, up);
      markOne(out, first, SCENE3D_SURFACE_HALF_WALL_TOP, false, 0.0f);
      ultraPart(out, first, full ? U_PART_TOP : U_PART_CORE);
    }
    /* A step up or down to the next stretch: the core, broken across. */
    if (ok && k + 2 < U_BREACH_NODES) {
      float n0[2], p[4][3], along[3];
      uint8_t coreTop[4], coreFoot[4];
      for (s = 0; s < 2; s++) n0[s] = sTop0[s][k + 1];
      if (fabsf(n0[0] - t1[0]) > 1e-3f || fabsf(n0[1] - t1[1]) > 1e-3f) {
        bool upward = n0[0] + n0[1] > t1[0] + t1[1];
        float hi0 = fmaxf(n0[0], t1[0]), lo0 = fminf(n0[0], t1[0]);
        float hi1 = fmaxf(n0[1], t1[1]), lo1 = fminf(n0[1], t1[1]);
        along[0] = way == 0 ? (upward ? -1.0f : 1.0f) : 0.0f;
        along[1] = 0.0f;
        along[2] = way == 0 ? 0.0f : (upward ? -1.0f : 1.0f);
        ultraCol(coreTop, kCore, 0.72f, tint);
        ultraCol(coreFoot, kCore, 0.55f, tint);
        ultraWallPoint(p[0], mx, my, way, u1, 0.0f, hi0);
        ultraWallPoint(p[1], mx, my, way, u1, 0.0f, lo0);
        ultraWallPoint(p[2], mx, my, way, u1, 1.0f, lo1);
        ultraWallPoint(p[3], mx, my, way, u1, 1.0f, hi1);
        ok = ultraBreachQuad(out, (const float (*)[3])p, coreTop, coreFoot,
                             SCENE3D_MATERIAL_MASONRY, along,
                             SCENE3D_SURFACE_HALF_WALL, halfTop,
                             U_PART_CORE);
      }
    }
  }
  /* An end standing free, where the wall goes on as rubble or stops. */
  for (e = 0; e < 2 && ok && !wallPiece; e++) {
    const GroundSquare *n = endSq[e];
    float p[4][3], along[3], at = (float)e;
    uint8_t coreTop[4];
    if (ultraBreachJoins(om, n, way)) continue;
    along[0] = way == 0 ? (e == 0 ? -1.0f : 1.0f) : 0.0f;
    along[1] = 0.0f;
    along[2] = way == 0 ? 0.0f : (e == 0 ? -1.0f : 1.0f);
    ultraCol(coreTop, kCore, 0.72f, tint);
    ultraWallPoint(p[0], mx, my, way, at, 0.0f, y[0][e == 0 ? 0 : U_BREACH_NODES - 1]);
    ultraWallPoint(p[1], mx, my, way, at, 0.0f, lowY);
    ultraWallPoint(p[2], mx, my, way, at, 1.0f, lowY);
    ultraWallPoint(p[3], mx, my, way, at, 1.0f, y[1][e == 0 ? 0 : U_BREACH_NODES - 1]);
    ok = ultraBreachQuad(out, (const float (*)[3])p, coreTop, plinth,
                         SCENE3D_MATERIAL_MASONRY, along,
                         SCENE3D_SURFACE_HALF_WALL, halfTop,
                         U_PART_CORE);
  }
  /* What fell: a low bank of broken brick along each face's foot, bricks
     and coping stones thrown out over the ground there, and a few left
     lying on the stump. */
  rubbleFirst = out->vertCount;
  for (s = 0; s < 2 && ok; s++) {
    float fx0, fz0, fx1, fz1,
        reach = (0.16f + 0.10f * hashUnit(h >> (20 + s))) *
                (gLayout->rubbleSpill / U_SPILL);
    float near0 = s == 0 ? -reach : 1.0f, near1 = s == 0 ? 0.0f : 1.0f + reach;
    float a0 = fmaxf(dip - 0.40f, 0.04f), a1 = fminf(dip + 0.40f, 0.96f);
    if (!ultraTakesSpill(faceSq[s]->kind)) continue;
    {
      /* A skin's spill along the face's foot, as far out as the bank
         and the loose bricks past it reach. */
      PiecePlace pl;
      pieceAt(&pl, way == 0 ? (s == 0 ? 0 : 2) : (s == 0 ? 3 : 1), baseY,
              lowY, &lot, tint);
      pl.lot.choices |= SCENE3D_PIECE_CHOICE(BREACH);
      pl.z0 = -(reach + 0.18f);
      pl.z1 = 0.0f;
      if (pieceTake(out, scratch, SCENE3D_PIECE_SPILL_STRIP,
                    hashSquare(mx, my, 1669u + (uint32_t)s), mx, my, &pl, ctx,
                    &ok)) {
        continue;
      }
    }
    fx0 = way == 0 ? a0 : near0;
    fx1 = way == 0 ? a1 : near1;
    fz0 = way == 0 ? near0 : a0;
    fz1 = way == 0 ? near1 : a1;
    ok = ultraHeap(out, ctx, mx, my, fx0, fz0, fx1, fz1,
                   0.05f + 0.05f * hashUnit(h >> (24 + s)), NULL,
                   1567u + (uint32_t)s, look.brick, tint);
    {
      /* Further out, loose bricks. */
      float far0 = s == 0 ? -reach - 0.18f : 1.0f, far1 = s == 0 ? 0.0f : 1.0f + reach + 0.18f;
      float gx0 = way == 0 ? a0 - 0.1f : far0, gx1 = way == 0 ? a1 + 0.1f : far1;
      float gz0 = way == 0 ? far0 : a0 - 0.1f, gz1 = way == 0 ? far1 : a1 + 0.1f;
      ok = ok && ultraStrew(out, scratch, ctx, mx, my, gx0, gz0, gx1, gz1,
                            NULL, 7 + (int)((h >> (8 + s * 3)) % 5u),
                            1571u + (uint32_t)s * 97u, look.brick, tint);
      /* Coping stones off the top. */
      for (k = 0; k < 2 && ok; k++) {
        uint32_t hs = hashSquare(mx * 2 + s, my * 2 + k, 1579u);
        float fx = gx0 + (gx1 - gx0) * hashUnit(hs);
        float fz = gz0 + (gz1 - gz0) * hashUnit(hs >> 8);
        float gy = softHeightIn(ctx, mx, my, fx, fz);
        if (overMineSign(scratch->signs, (float)mx + fx, (float)my + fz,
                         0.102f)) {
          continue;
        }
        ok = ultraChunk(out, scratch, (float)mx + fx, gy + 0.02f,
                        (float)my + fz, 0.085f, 0.022f, 0.055f,
                        hashUnit(hs >> 16) * PI_F,
                        (hashUnit(hs >> 4) - 0.5f) * 0.7f, stone,
                        SCENE3D_MATERIAL_MASONRY,
                        SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
      }
    }
  }
  /* Broken brick still lying along the broken top, part sunk in it, so its
     edge is ragged: one or two lumps on each stretch. */
  for (k = 0; k + 1 < U_BREACH_NODES && ok && !wallPiece; k++) {
    int lumps = 1 + (int)(hashSquare(mx * 16 + k, my, 1583u) % 2u), b;
    for (b = 0; b < lumps && ok; b++) {
      uint32_t hb = hashSquare(mx * 16 + k, my * 2 + b, 1589u);
      float t = 0.15f + 0.7f * hashUnit(hb);
      float d = 0.08f + 0.84f * hashUnit(hb >> 8);
      float at = u[k] + (u[k + 1] - u[k]) * t;
      float top = (sTop0[0][k] + (sTop1[0][k] - sTop0[0][k]) * t) * (1.0f - d) +
                  (sTop0[1][k] + (sTop1[1][k] - sTop0[1][k]) * t) * d;
      float size = 0.04f + 0.05f * hashUnit(hb >> 16);
      float p[3];
      uint8_t col[4];
      Rgb mix;
      if (top > topY - 0.02f) continue;
      for (c = 0; c < 3; c++) {
        mix[c] = (uint8_t)(((unsigned)kCore[c] + (unsigned)look.brick[c]) / 2u);
      }
      ultraWallPoint(p, mx, my, way, at, d, top);
      ultraCol(col, mix, 0.65f + 0.35f * hashUnit(hb >> 20), tint);
      ok = ultraChunk(out, scratch, p[0], top + size * 0.15f, p[2], size,
                      size * 0.55f, size * 0.8f, hashUnit(hb >> 24) * PI_F,
                      (hashUnit(hb >> 4) - 0.5f) * 0.8f, col,
                      SCENE3D_MATERIAL_MASONRY,
                      SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
    }
  }
  ultraPartRubble(out, rubbleFirst);
  return ok;
}

/* A rubble square in the line of a wall in the miniature look: a low bank of
 * the wall's brick along the line, joining whatever stands either side, with
 * bricks and a coping stone or two over it. */
static bool ultraWallRubble(Scene3dMesh *out, GroundScratch *scratch,
                            const SoftCtx *ctx, const OverviewMap *om, int mx,
                            int my, const uint8_t tint[4]) {
  ULook look;
  uint8_t stone[4];
  uint32_t h = hashSquare(mx, my, 1597u);
  int way = ultraWallWay(om, mx, my);
  float d0 = 0.10f + 0.08f * hashUnit(h), d1 = 0.90f - 0.08f * hashUnit(h >> 8);
  float tall = 0.10f + 0.08f * hashUnit(h >> 16);
  uint32_t first = out->vertCount;
  bool ok = true;
  int k;
  PiecePlace pl;
  PieceLot lot;
  ultraWallLook(&look, mx, my);
  ultraPieceLot(&lot, &look, 0.0f);
  pieceAt(&pl, way == 0 ? (int)(h >> 30) & 2 : 1 + ((int)(h >> 30) & 2),
          0.0f, 0.0f, &lot, tint);
  if (pieceTake(out, scratch, SCENE3D_PIECE_RUBBLE_WALL, h, mx, my, &pl, ctx,
                &ok)) {
    return ok;
  }
  ultraCol(stone, look.stone, 0.95f, tint);
  ok = ultraHeap(out, ctx, mx, my, way == 0 ? -0.04f : d0,
                 way == 0 ? d0 : -0.04f, way == 0 ? 1.04f : d1,
                 way == 0 ? d1 : 1.04f, tall, NULL, 1601u, look.brick, tint) &&
       ultraStrew(out, scratch, ctx, mx, my, 0.06f, 0.06f, 0.94f, 0.94f, NULL,
                  14 + (int)((h >> 24) % 6u), 1607u, look.brick, tint);
  for (k = 0; k < 2 && ok; k++) {
    uint32_t hs = hashSquare(mx, my * 2 + k, 1613u);
    float fx = 0.15f + 0.7f * hashUnit(hs), fz = 0.15f + 0.7f * hashUnit(hs >> 8);
    float gy = softHeightIn(ctx, mx, my, fx, fz);
    if (overMineSign(scratch->signs, (float)mx + fx, (float)my + fz, 0.102f)) {
      continue;
    }
    ok = ultraChunk(out, scratch, (float)mx + fx, gy + 0.03f, (float)my + fz,
                    0.085f, 0.022f, 0.055f, hashUnit(hs >> 16) * PI_F,
                    (hashUnit(hs >> 4) - 0.5f) * 0.6f, stone,
                    SCENE3D_MATERIAL_MASONRY,
                    SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN);
  }
  ultraPartRubble(out, first);
  return ok;
}

/* A rubble square in the miniature look: a low heap of broken masonry and
 * plenty strewn over it. */
static bool ultraRubble(Scene3dMesh *out, GroundScratch *scratch,
                        const SoftCtx *ctx, int mx, int my,
                        const uint8_t tint[4]) {
  ULook look;
  uint32_t h = hashSquare(mx, my, 811u);
  uint32_t first = out->vertCount;
  float fx = 0.15f + 0.2f * hashUnit(h), fz = 0.15f + 0.2f * hashUnit(h >> 8);
  bool ok = true;
  PiecePlace pl;
  PieceLot lot;
  ultraLook(&look, ultraLotKey(mx, my));
  ultraPieceLot(&lot, &look, look.parapet);
  pieceAt(&pl, (int)(h >> 30), 0.0f, 0.0f, &lot, tint);
  if (pieceTake(out, scratch, SCENE3D_PIECE_RUBBLE_HEAP, h, mx, my, &pl, ctx,
                &ok)) {
    return ok;
  }
  ok = ultraHeap(out, ctx, mx, my, fx, fz, fx + 0.55f, fz + 0.55f,
                 0.06f + 0.06f * hashUnit(h >> 16), NULL, 821u, look.brick,
                 tint) &&
       ultraStrew(out, scratch, ctx, mx, my, 0.08f, 0.08f, 0.92f, 0.92f,
                  NULL, 16 + (int)((h >> 24) % 7u), 827u, look.brick, tint);
  ultraPartRubble(out, first);
  return ok;
}

/* A half building as a skin's shot_wall, where it gives one, in either look
 * and in a wall's line or not: the whole square, never turned. True where
 * taken, with *ok false where it did not go in. Only a skin's own piece: a capture of
 * the pieces asked for (gCapture) keeps to the pieces it had. */
static bool shotWall(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                     const GroundSquare *mine, const uint8_t tint[4],
                     bool *ok) {
  PiecePlace pl;
  PieceLot lot;
  if (gCapture != NULL || gPieces == NULL ||
      gPieces->variants[SCENE3D_PIECE_SHOT_WALL] == 0) {
    return false;
  }
  plainPieceLot(&lot, 0.0f);
  pieceAt(&pl, 0, (float)mine->height * SCENE3D_HEIGHT_STEP, mine->corner[0],
          &lot, tint);
  return pieceTake(out, scratch, SCENE3D_PIECE_SHOT_WALL,
                   hashSquare(mx, my, 1669u), mx, my, &pl, NULL, ok);
}

/* WaterTile On: the land in a river tile's edge, as a skin's river piece
 * for the tile (river_end1 to river_corn4; the whole river tile has
 * none), where it gives one: from the land's height down to the bed under
 * the water, never turned, so it stands where the 2D tile has its land.
 * Only a skin's own piece: a capture of the pieces asked for keeps to the
 * pieces it had. */
static bool riverEdge(Scene3dMesh *out, GroundScratch *scratch, int mx,
                      int my, uint8_t tile, const GroundSquare *mine,
                      float bed, const uint8_t tint[4]) {
  Scene3dPiece piece;
  PiecePlace pl;
  PieceLot lot;
  bool ok = true;
  if (gColours->waterTile == 0 || gCapture != NULL || gPieces == NULL ||
      mine->kind != SCENE3D_GROUND_RIVER || tile < RIVER_END1 ||
      tile > RIVER_CORN4 || tile == RIVER_SOLID) {
    return true;
  }
  piece = (Scene3dPiece)(SCENE3D_PIECE_RIVER_END1 + (tile - RIVER_END1) -
                         (tile > RIVER_SOLID ? 1 : 0));
  if (gPieces->variants[piece] == 0) return true;
  plainPieceLot(&lot, 0.0f);
  pieceAt(&pl, 0, (float)mine->height * SCENE3D_HEIGHT_STEP, bed, &lot,
          tint);
  pieceTake(out, scratch, piece, hashSquare(mx, my, 1693u), mx, my, &pl, NULL,
            &ok);
  return ok;
}

/* A half building in the plain look: its four stumps (addHalfBuilding), or
 * a skin's pieces where it gives them: wall_breach in a wall's line (by the
 * miniature look's rule), and otherwise its floor, its broken walls along
 * the open sides and the spill past them, which the plain look has none of,
 * and wreck_inside in place of the stumps. */
static bool plainHalfBuilding(Scene3dMesh *out, GroundScratch *scratch,
                              const SoftCtx *ctx, int mx, int my,
                              const GroundSquare *mine,
                              const GroundSquare next[8],
                              const OverviewMap *om, const uint8_t *heights,
                              const uint8_t tint[4]) {
  static const int kGrid[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
  float baseY = (float)mine->height * SCENE3D_HEIGHT_STEP;
  float lowY = mine->corner[0];
  PiecePlace pl;
  PieceLot lot;
  bool ok = true;
  int i;

  plainPieceLot(&lot, 0.0f);
  if (gPieces != NULL && ultraIsWall(om, mx, my)) {
    int way = ultraWallWay(om, mx, my);
    const GroundSquare *endSq[2];
    bool standing[2];
    float endY[2], flat[2];
    endSq[0] = way == 0 ? &next[3] : &next[0];
    endSq[1] = way == 0 ? &next[2] : &next[1];
    ultraBreachEnds(om, endSq, mx, my, way, hashSquare(mx, my, 1543u),
                    standing, endY, flat);
    breachChoices(&lot, om, endSq, way, standing);
    pieceAt(&pl, way == 0 ? 0 : 1, baseY, lowY, &lot, tint);
    pl.rims = true;
    pl.rimWest = endY[0];
    pl.rimEast = endY[1];
    if (pieceTake(out, scratch, SCENE3D_PIECE_WALL_BREACH,
                  hashSquare(mx, my, 1667u), mx, my, &pl, NULL, &ok)) {
      return ok;
    }
  } else if (gPieces != NULL) {
    bool open[8];
    float rim[4];
    uint32_t h = hashSquare(mx, my, 613u);
    for (i = 0; i < 8; i++) open[i] = !wallHidden(mine, &next[i], heights);
    for (i = 0; i < 4; i++) {
      rim[i] = ultraRimAt(mx + kGrid[i][0], my + kGrid[i][1]);
    }
    pieceAt(&pl, (int)(h >> 28) & 3, baseY, lowY, &lot, tint);
    pieceTake(out, scratch, SCENE3D_PIECE_WRECK_FLOOR,
              hashSquare(mx, my, 1653u), mx, my, &pl, NULL, &ok);
    for (i = 0; i < 4; i++) {
      const GroundEdge *e = &kEdges[i];
      if (!open[i]) continue;
      pieceAt(&pl, kSideTurn[i], baseY, lowY, &lot, tint);
      /* Its west end, the side's corner b, stands free where the side
         there is not open; and likewise its east. */
      if (!open[ultraSideAt(i, e->b)]) {
        pl.lot.choices |= SCENE3D_PIECE_CHOICE(WEST_END);
      }
      if (!open[ultraSideAt(i, e->a)]) {
        pl.lot.choices |= SCENE3D_PIECE_CHOICE(EAST_END);
      }
      pl.rims = true;
      pl.rimWest = rim[e->b];
      pl.rimEast = rim[e->a];
      pieceTake(out, scratch, SCENE3D_PIECE_WRECK_WALL,
                hashSquare(mx * 4 + i, my, 631u), mx, my, &pl, NULL, &ok);
      if (!ultraTakesSpill(next[i].kind)) continue;
      pieceAt(&pl, kSideTurn[i], baseY, lowY, &lot, tint);
      pl.z0 = -gLayout->rubbleSpill;
      pl.z1 = 0.0f;
      pieceTake(out, scratch, SCENE3D_PIECE_SPILL_STRIP,
                hashSquare(mx, my, 1663u + (uint32_t)i), mx, my, &pl, ctx,
                &ok);
    }
    pieceAt(&pl, (int)(h >> 26) & 3, baseY, lowY, &lot, tint);
    if (pieceTake(out, scratch, SCENE3D_PIECE_WRECK_INSIDE,
                  hashSquare(mx, my, 1657u), mx, my, &pl, NULL, &ok)) {
      return ok;
    }
  }
  return ok && addHalfBuilding(out, mx, my, mine, tint);
}

/* Rubble in the plain look: its blocks (addRubbleBlocks), or a skin's
 * rubble_wall in a wall's line (by the miniature look's rule) or
 * rubble_heap. */
static bool plainRubble(Scene3dMesh *out, GroundScratch *scratch,
                        const SoftCtx *ctx, const OverviewMap *om, int mx,
                        int my, const float corner[4], const uint8_t tint[4]) {
  PiecePlace pl;
  PieceLot lot;
  bool ok = true;
  if (gPieces != NULL) {
    bool wall = ultraIsWall(om, mx, my);
    uint32_t h = hashSquare(mx, my, wall ? 1597u : 811u);
    int turn = wall ? (ultraWallWay(om, mx, my) == 0 ? 0 : 1) +
                          ((int)(h >> 30) & 2)
                    : (int)(h >> 30);
    plainPieceLot(&lot, 0.0f);
    pieceAt(&pl, turn, 0.0f, 0.0f, &lot, tint);
    if (pieceTake(out, scratch,
                  wall ? SCENE3D_PIECE_RUBBLE_WALL : SCENE3D_PIECE_RUBBLE_HEAP,
                  h, mx, my, &pl, ctx, &ok)) {
      return ok;
    }
  }
  return addRubbleBlocks(out, scratch, mx, my, corner, ctx, tint);
}

/* A crater beside a building, a wreck or rubble in the miniature look: what the
 * blast threw, lying round its rim. */
static bool ultraCraterDebris(Scene3dMesh *out, GroundScratch *scratch,
                              const SoftCtx *ctx, int mx, int my,
                              const GroundSquare next[8],
                              const uint8_t tint[4]) {
  ULook look;
  bool beside = false;
  int i;
  for (i = 0; i < 8; i++) {
    beside = beside || next[i].kind == SCENE3D_GROUND_BUILDING ||
           next[i].kind == SCENE3D_GROUND_HALF_BUILDING ||
           next[i].kind == SCENE3D_GROUND_RUBBLE;
  }
  if (!beside) return true;
  ultraLook(&look, ultraLotKey(mx, my));
  /* Only near the edge of the square, where the ground is still level. */
  return ultraStrew(out, scratch, ctx, mx, my, 0.04f, 0.04f, 0.30f, 0.96f,
                    NULL, 4, 839u, look.brick, tint) &&
         ultraStrew(out, scratch, ctx, mx, my, 0.70f, 0.04f, 0.96f, 0.96f,
                    NULL, 4, 853u, look.brick, tint);
}

/* ---- things standing on a square ---- */

int scene3dGroundTreesAt(int mx, int my,
                         Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]) {
  return scene3dGroundTreesAtIn(gTreeSlots, mx, my, out);
}

int scene3dGroundTreesAtIn(int slots, int mx, int my,
                           Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]) {
  static const float kSlot[4][2] = {
    { 0.27f, 0.27f }, { 0.74f, 0.30f }, { 0.70f, 0.74f }, { 0.28f, 0.72f }
  };
  uint32_t h = hashSquare(mx, my, 11u);
  int count = 2 + (int)(h % 2u);
  int firstSlot = (int)((h >> 4) & 3u);
  int t;

  if ((slots & SCENE3D_TREE_SINGLE) != 0) {
    /* One tree in the middle of the square, the same on every square. */
    out[0].variant = 0u;
    out[0].fx = 0.5f;
    out[0].fz = 0.5f;
    out[0].scale = 1.0f;
    out[0].heading = 0.0f;
    return 1;
  }
  for (t = 0; t < count; t++) {
    uint32_t ht = hashSquare(mx, my, 17u + (uint32_t)t);
    const float *slot = kSlot[(firstSlot + t) & 3];
    out[t].variant = (ht >> 3) % (uint32_t)treeCountOf(slots);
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

  /* One tree to a square stands whole everywhere. */
  if ((gTreeSlots & SCENE3D_TREE_SINGLE) != 0) return false;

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

  if ((gTreeSlots & SCENE3D_TREE_SINGLE) != 0) return false;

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
  return scene3dGroundRoofTreesAtIn(gTreeSlots, mx, my, out);
}

int scene3dGroundRoofTreesAtIn(int slots, int mx, int my,
                               Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]) {
  int count = scene3dGroundTreesAtIn(slots, mx, my, out);
  int t;

  /* One tree to a square stands as it does at a forest's edge. */
  if ((slots & SCENE3D_TREE_SINGLE) != 0) return count;
  if (count < 3) {
    /* The slot the square's own trees leave free. */
    static const float kSlot[4][2] = {
      { 0.27f, 0.27f }, { 0.74f, 0.30f }, { 0.70f, 0.74f }, { 0.28f, 0.72f }
    };
    uint32_t h = hashSquare(mx, my, 11u);
    uint32_t ht = hashSquare(mx, my, 41u);
    const float *slot = kSlot[(((h >> 4) & 3u) + 2u) & 3u];
    out[2].variant = (ht >> 3) % (uint32_t)treeCountOf(slots);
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
  Scene3dMesh *form[4];
  unsigned image[4] = { 0, 0, 0, 0 };
  bool ok = gBuild->fn != NULL;
  uint32_t i;
  int k;

  if (scratch->haveTree[variant]) return true;
  form[0] = &scratch->tree[variant];
  form[1] = &scratch->treeFar[variant];
  form[2] = &scratch->treeEdge[variant];
  form[3] = &scratch->treeTop[variant];
  for (k = 0; ok && k < 4; k++) {
    scene3dMeshClear(form[k]);
    ok = callModel(form[k], kForm[k], (int)variant, NULL,
                   scratch->images != NULL ? &image[k] : NULL) == MODEL_BUILT;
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

/* Whether a variant's whole tree settles into its far crown
 * (SCENE3D_CARRY_SETTLE): then its far crown has its trunk and limbs, and
 * its top form is the crown without them. */
static bool treeSettles(const GroundScratch *scratch, unsigned variant) {
  const Scene3dMesh *m = &scratch->tree[variant];
  return m->vertCount > 0 && m->verts[0].tag[1] > SCENE3D_CARRY_SETTLE - 0.5f;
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

/* ---- trees in the miniature look ----
 *
 * Built in place of the built-in tree models where the chunk has firs (gFirs:
 * the miniature look's own choice, or a skin's Trees) and the model builder
 * gives the built-in tree for every variant (ultraOwnTrees). The wood is of
 * firs: each a trunk to its top and five or six ragged tiers of drooping tips,
 * dark underneath, with the trunk showing between them, from 0.8 to 1.35 tall.
 * Among them, more in some stands than in others, stands a broadleaf whose
 * crown is six to eight separate clumps of leaves on a trunk that splits into
 * limbs, with gaps between the clumps. Every tree is made where it stands,
 * from a hash of its square, so no two stand alike and every build makes the
 * same ones. A tree is laid out first as balls of leaves, sticks of wood and
 * tiers of needles (UtPlant), then written in each form it is drawn in
 * (UT_WHOLE and the rest) through utVert, so that it sways, shrinks into its
 * far crown, casts its shadow and thins round a tank as the built-in trees do.
 * Its colours are the palette's (scene3d_palette.h), in a shade that changes
 * from tree to tree and from stand to stand, some stands darker and bluer and
 * some yellower, with now and then a broadleaf in autumn.
 *
 * A forest's two outer rows of squares stand whole trees. Further in, where
 * forest lies two squares out all round, a square's trees are a roof of
 * crowns: whole crowns along the roof's rim, where their undersides show over
 * the whole trees, and the upper tiers alone further in. Nothing is built
 * under the roof: the forest floor shows between the crowns as it does
 * between the whole trees, darker under the roof (ultraFloorShade). Wood lies
 * on the floor here and there, more at a forest's edge and where it thins:
 * a fallen fir, a stump, a fir snapped off part way up, a loose branch
 * (utDeadwoodAt). */

static float ultraNoise(float x, float y);

/* The kinds of tree the colours are worked out for. */
#define UT_BROADLEAF 0
#define UT_CONIFER   1

/* The ways a tree is built. */
#define UT_WHOLE    0 /* near the eye */
#define UT_FAR      1 /* its crown from far off */
#define UT_EDGE     2 /* that crown on a trunk, at a forest's outer row */
#define UT_ROOF     3 /* its crown on a roof's rim, underside and all */
#define UT_ROOF_TOP 4 /* the top of that crown alone, further in */
#define UT_CROWN    5 /* every ball and tier, with no wood and no tier's
                         underside: the crown in a roof of the variants a
                         model tree's forms are built for (firFill), rim
                         and middle */

/* One tree being built. */
typedef struct UTree {
  Scene3dMesh   *out;
  int            form;
  int            kind;
  uint32_t       seed;
  float          foot[3];   /* where its trunk meets the ground */
  float          turn[9];   /* column-major: its heading and lean */
  float          wide, tall; /* how much it is scaled across and up */
  float          target;    /* how far over its foot it shrinks to */
  float          carry;     /* added to what each vertex carries */
  float          leaf[3];   /* its leaves' colour */
  float          wood[3];   /* its trunk's */
  float          sun[2];    /* the way to the light, level: east, south */
  bool           autumn;
  bool           lying;     /* wood lying on the ground: it neither sways
                               nor shrinks, and carries `carry` alone */
  bool           settles;   /* whole, its far crown has every part of it:
                               it carries SCENE3D_CARRY_SETTLE more */
  const uint8_t *tint;
  float          low;       /* 1 for a tree in the open at a forest's edge,
                               whose crown comes further down, 0 for one
                               further in */
} UTree;

static uint32_t utHash(uint32_t seed, uint32_t k) {
  uint32_t h = seed ^ (k * 0x9E3779B1u);
  h ^= h >> 16;
  h *= 0x7FEB352Du;
  h ^= h >> 15;
  h *= 0x846CA68Bu;
  h ^= h >> 16;
  return h;
}

static float utUnit(uint32_t seed, uint32_t k) {
  return hashUnit(utHash(seed, k));
}

static void utNormalise(float v[3]) {
  float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (len > 1e-9f) {
    v[0] /= len;
    v[1] /= len;
    v[2] /= len;
  }
}

/* A point of the tree's own space in the world. */
static void utPoint(const UTree *t, const float p[3], float out[3]) {
  float x = p[0] * t->wide, y = p[1] * t->tall, z = p[2] * t->wide;
  int k;
  for (k = 0; k < 3; k++) {
    out[k] = t->foot[k] + t->turn[k] * x + t->turn[3 + k] * y +
             t->turn[6 + k] * z;
  }
}

/* A normal of the tree's own space in the world. */
static void utNormal(const UTree *t, const float n[3], float out[3]) {
  float x = n[0] / t->wide, y = n[1] / t->tall, z = n[2] / t->wide;
  int k;
  for (k = 0; k < 3; k++) {
    out[k] = t->turn[k] * x + t->turn[3 + k] * y + t->turn[6 + k] * z;
  }
  utNormalise(out);
}

/* What a whole tree's or a far crown's vertex `above` over its foot
 * carries: how far the wind moves it, and, as the drawer reads it back,
 * how high it stands, chosen so that the drawer shrinks the whole tree
 * towards the point `target` over its foot (scene3d.vert.hlsl). */
static float utCarry(float above, float target) {
  float up = (above + 0.465f - target) / 0.93f, s;
  if (up < 0.08f) up = 0.08f;
  if (up > 0.90f) up = 0.90f;
  s = (up - 0.08f) / 0.72f;
  return s * sqrtf(s);
}

/* Writes one vertex: p and n in the tree's own space, its colour rgb made
 * lighter by `sunny` on the side the light comes from. */
static uint32_t utVert(UTree *t, const float p[3], const float n[3],
                       const float rgb[3], float sunny) {
  Scene3dVertex *v = &t->out->verts[t->out->vertCount];
  float above, lit;
  int c;
  utPoint(t, p, v->pos);
  utNormal(t, n, v->normal);
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  above = v->pos[1] - t->foot[1];
  switch (t->form) {
    case UT_WHOLE:
      v->tag[0] = SCENE3D_MATERIAL_LEAVES;
      if (t->lying) {
        v->tag[1] = t->carry;
        break;
      }
      v->tag[0] += SCENE3D_LEAF_ANCHOR(v->pos[0] - t->foot[0],
                                       v->pos[2] - t->foot[2]);
      v->tag[1] = utCarry(above, t->target) + t->carry +
                  (t->settles ? SCENE3D_CARRY_SETTLE : 0.0f);
      break;
    case UT_FAR:
    case UT_EDGE:
      v->tag[0] = SCENE3D_MATERIAL_LEAVES_FAR;
      v->tag[1] = t->lying ? t->carry : utCarry(above, t->target) + t->carry;
      break;
    default:
      v->tag[0] = SCENE3D_MATERIAL_CANOPY;
      v->tag[1] = canopyCarry(above - ROOF_SCRUB_HEIGHT) + t->carry;
      break;
  }
  /* A far crown and a crown in a roof say where the trunk is too, so the
     wind moves them in the time of the whole tree they stand for
     (scene3d.vert.hlsl). */
  if (t->form != UT_WHOLE && !t->lying) {
    v->tag[0] += SCENE3D_LEAF_ANCHOR(v->pos[0] - t->foot[0],
                                     v->pos[2] - t->foot[2]);
  }
  lit = v->normal[0] * t->sun[0] + v->normal[2] * t->sun[1];
  for (c = 0; c < 3; c++) {
    float x = rgb[c] * (1.0f + sunny * lit);
    /* Warmer where the light falls, cooler away from it. */
    if (c == 0) x *= 1.0f + 0.6f * sunny * lit;
    if (c == 2) x *= 1.0f - 0.8f * sunny * lit;
    x = x * (float)t->tint[c] / 255.0f;
    v->rgba[c] = (uint8_t)(x > 255.0f ? 255.0f : x < 0.0f ? 0.0f : x + 0.5f);
  }
  v->rgba[3] = 255;
  return t->out->vertCount++;
}

/* One triangle, wound to face the way its corners' normals do, and begun at
 * the corner whose normal is nearest its face's. A sliver turned nearly edge
 * on to every one of its corners' normals, as where a tier's drooping tip
 * dips under the middle of its underside, would be lit as facing some other
 * way, and is left out. */
static void utTri(UTree *t, uint32_t a, uint32_t b, uint32_t c) {
  const Scene3dVertex *v = t->out->verts;
  uint32_t order[3];
  float e1[3], e2[3], n[3], best = -2.0f, len;
  int k, first = 0;
  for (k = 0; k < 3; k++) {
    e1[k] = v[b].pos[k] - v[a].pos[k];
    e2[k] = v[c].pos[k] - v[a].pos[k];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (len < 1e-12f) return;
  order[0] = a;
  if ((v[a].normal[0] + v[b].normal[0] + v[c].normal[0]) * n[0] +
          (v[a].normal[1] + v[b].normal[1] + v[c].normal[1]) * n[1] +
          (v[a].normal[2] + v[b].normal[2] + v[c].normal[2]) * n[2] >=
      0.0f) {
    order[1] = b;
    order[2] = c;
  } else {
    order[1] = c;
    order[2] = b;
    for (k = 0; k < 3; k++) n[k] = -n[k];
  }
  for (k = 0; k < 3; k++) {
    const float *vn = v[order[k]].normal;
    float d = (vn[0] * n[0] + vn[1] * n[1] + vn[2] * n[2]) / len;
    if (d > best) {
      best = d;
      first = k;
    }
  }
  if (best < 0.15f) return;
  for (k = 0; k < 3; k++) {
    t->out->indices[t->out->indexCount++] = order[(first + k) % 3];
  }
}

/* A length of trunk or branch from a, r0 across, to b, r1 across or a point
 * for 0, `sides` faces round. `flare` pulls the foot's ring out and in by
 * turns, which are roots. Coloured from rgb0 at a to rgb1 at b. */
static bool utTube(UTree *t, const float a[3], const float b[3], float r0,
                   float r1, int sides, float spin, float flare,
                   const float rgb0[3], const float rgb1[3]) {
  uint32_t foot[8], head[8];
  float d[3], u[3], w[3], ref[3] = { 0.0f, 1.0f, 0.0f }, p[3], n[3];
  int i, k;
  if (sides > 8) sides = 8;
  for (k = 0; k < 3; k++) d[k] = b[k] - a[k];
  utNormalise(d);
  if (fabsf(d[1]) > 0.9f) {
    ref[0] = 1.0f;
    ref[1] = 0.0f;
  }
  u[0] = d[1] * ref[2] - d[2] * ref[1];
  u[1] = d[2] * ref[0] - d[0] * ref[2];
  u[2] = d[0] * ref[1] - d[1] * ref[0];
  utNormalise(u);
  w[0] = d[1] * u[2] - d[2] * u[1];
  w[1] = d[2] * u[0] - d[0] * u[2];
  w[2] = d[0] * u[1] - d[1] * u[0];
  if (!scene3dMeshReserve(t->out, (uint32_t)(2 * sides),
                          (uint32_t)(6 * sides))) {
    return false;
  }
  for (i = 0; i < sides; i++) {
    float ang = spin + (float)i * (2.0f * PI_F / (float)sides);
    float ca = cosf(ang), sa = sinf(ang);
    float out0 = r0 * (flare > 0.0f ? ((i & 1) == 0 ? 1.0f + flare
                                                    : 1.0f - 0.4f * flare)
                                    : 1.0f);
    for (k = 0; k < 3; k++) {
      n[k] = u[k] * ca + w[k] * sa;
      p[k] = a[k] + n[k] * out0;
    }
    foot[i] = utVert(t, p, n, rgb0, 0.16f);
    if (r1 > 0.0f) {
      for (k = 0; k < 3; k++) p[k] = b[k] + n[k] * r1;
      head[i] = utVert(t, p, n, rgb1, 0.16f);
    }
  }
  if (r1 <= 0.0f) {
    head[0] = utVert(t, b, d, rgb1, 0.0f);
    for (i = 0; i < sides; i++) {
      utTri(t, foot[i], foot[(i + 1) % sides], head[0]);
    }
    return true;
  }
  for (i = 0; i < sides; i++) {
    int i1 = (i + 1) % sides;
    utTri(t, foot[i], foot[i1], head[i]);
    utTri(t, head[i], foot[i1], head[i1]);
  }
  return true;
}

/* ---- a tree laid out ---- */

#define UT_BALLS  14
#define UT_STICKS 24
#define UT_TIERS  7

/* A ball of leaves: its middle and half sizes in the tree's own units, how
 * light it is among the tree's three tones (0 the darkest, 1 the lightest),
 * and whether its roof keeps it. */
typedef struct UtBall {
  float   c[3], r[3];
  float   tone;
  uint8_t keep;
} UtBall;

/* A length of wood from a to b, r0 to r1 across (0 a point), how much of
 * the wood's colour at each end, and whether it is the trunk, which a
 * forest's outer row keeps from far off, or a broadleaf's limb, which its
 * far crown keeps with its trunk. */
typedef struct UtStick {
  float   a[3], b[3];
  float   r0, r1;
  int     sides;
  float   flare;
  float   shade0, shade1;
  uint8_t trunk;
  uint8_t limb;
  uint8_t pale; /* its far end is split wood: the pale colour */
} UtStick;

/* A tier of a fir: a point at the trunk yTop up, out to a ragged rim of
 * `tips` drooping tips `reach` out at yRim, each tip `droop` lower. */
typedef struct UtTier {
  float   yTop, yRim, reach, droop;
  int     tips;
  float   tone;
  uint8_t keep;
} UtTier;

typedef struct UtPlant {
  UtBall  ball[UT_BALLS];
  int     balls;
  UtStick stick[UT_STICKS];
  int     sticks;
  UtTier  tier[UT_TIERS];
  int     tiers;
  float   leaf[3][3]; /* dark, mid and light leaves */
  float   wood[3];
  float   pale[3];    /* split wood */
  float   crownLo, crownHi; /* in the tree's own units */
  float   target;     /* the middle of its far crown, own units */
} UtPlant;

static UtBall *utBall(UtPlant *p, float x, float y, float z, float rw,
                      float rh, float tone, bool keep) {
  UtBall *b;
  if (p->balls >= UT_BALLS) return NULL;
  b = &p->ball[p->balls++];
  b->c[0] = x;
  b->c[1] = y;
  b->c[2] = z;
  b->r[0] = b->r[2] = rw;
  b->r[1] = rh;
  b->tone = tone;
  b->keep = keep ? 1 : 0;
  return b;
}

static UtStick *utStick(UtPlant *p, const float a[3], const float b[3],
                        float r0, float r1, int sides, float shade0,
                        float shade1) {
  UtStick *s;
  if (p->sticks >= UT_STICKS) return NULL;
  s = &p->stick[p->sticks++];
  memcpy(s->a, a, sizeof s->a);
  memcpy(s->b, b, sizeof s->b);
  s->r0 = r0;
  s->r1 = r1;
  s->sides = sides;
  s->flare = 0.0f;
  s->shade0 = shade0;
  s->shade1 = shade1;
  s->trunk = 0;
  s->limb = 0;
  s->pale = 0;
  return s;
}

static void utTier(UtPlant *p, float yTop, float yRim, float reach,
                   float droop, int tips, float tone, bool keep) {
  UtTier *t;
  if (p->tiers >= UT_TIERS) return;
  t = &p->tier[p->tiers++];
  t->yTop = yTop;
  t->yRim = yRim;
  t->reach = reach;
  t->droop = droop;
  t->tips = tips;
  t->tone = tone;
  t->keep = keep ? 1 : 0;
}

/* The crown's extent from its balls and tiers. */
static void utExtent(UtPlant *p) {
  int k;
  p->crownLo = 10.0f;
  p->crownHi = 0.0f;
  for (k = 0; k < p->balls; k++) {
    const UtBall *b = &p->ball[k];
    if (b->c[1] - b->r[1] < p->crownLo) p->crownLo = b->c[1] - b->r[1];
    if (b->c[1] + b->r[1] > p->crownHi) p->crownHi = b->c[1] + b->r[1];
  }
  for (k = 0; k < p->tiers; k++) {
    const UtTier *t = &p->tier[k];
    if (t->yRim - t->droop < p->crownLo) p->crownLo = t->yRim - t->droop;
    if (t->yTop > p->crownHi) p->crownHi = t->yTop;
  }
  if (p->crownHi <= p->crownLo) {
    /* Bare wood: the sticks' top. */
    p->crownLo = 0.2f;
    p->crownHi = 0.3f;
    for (k = 0; k < p->sticks; k++) {
      if (p->stick[k].b[1] > p->crownHi) p->crownHi = p->stick[k].b[1];
    }
  }
  p->target = 0.5f * (p->crownLo + p->crownHi);
}

/* A colour between the tree's dark, mid and light leaves, tone 0..1. */
static void utTone(const UtPlant *p, float tone, float out[3]) {
  int c;
  tone = tone < 0.0f ? 0.0f : tone > 1.0f ? 1.0f : tone;
  for (c = 0; c < 3; c++) {
    out[c] = tone < 0.5f
                 ? p->leaf[0][c] + (p->leaf[1][c] - p->leaf[0][c]) * tone * 2.0f
                 : p->leaf[1][c] +
                       (p->leaf[2][c] - p->leaf[1][c]) * (tone - 0.5f) * 2.0f;
  }
}

/* The colour of a ball's vertex with normal n, `height` up its tree's crown
 * (0..1): light on top, dark underneath, a little darker low in the crown,
 * and speckled as flock is. */
static void utBallRgb(const UtPlant *p, const UtBall *b, const float n[3],
                      float height, float speckle, float rgb[3]) {
  float top = n[1] > 0.0f ? n[1] : 0.0f, under = n[1] < 0.0f ? -n[1] : 0.0f;
  float shade;
  int c;
  utTone(p, b->tone + 0.40f * top - 0.30f * under, rgb);
  shade = (0.80f + 0.26f * height) * (1.0f - 0.30f * under) * speckle;
  for (c = 0; c < 3; c++) rgb[c] *= shade;
}

/* A lumpy ball of leaves round c, r its half sizes, in `sides` faces round
 * and one or two rings; with `open`, no underside. `inside` shrinks it about
 * its middle. */
static bool utBallOut(UTree *t, const UtPlant *p, const UtBall *b, int sides,
                      int rings, bool open, float inside, uint32_t seed) {
  static const float kLat1[1] = { 0.05f };
  static const float kLat2[2] = { 0.50f, -0.28f };
  const float *lat = rings >= 2 ? kLat2 : kLat1;
  uint32_t ring[2][8], top, bottom = 0;
  float p3[3], n[3], rgb[3], r[3], hc;
  float span = p->crownHi - p->crownLo > 0.05f ? p->crownHi - p->crownLo : 0.05f;
  float spin = utUnit(seed, 1u) * 2.0f * PI_F;
  int k, i;
  if (sides > 8) sides = 8;
  if (rings > 2) rings = 2;
  if (!scene3dMeshReserve(t->out, (uint32_t)(2 + sides * rings),
                          (uint32_t)(3 * (2 * sides + 2 * sides * (rings - 1)))))
    return false;
  for (k = 0; k < 3; k++) r[k] = b->r[k] * inside;
  hc = (b->c[1] - p->crownLo) / span;
  p3[0] = b->c[0] + r[0] * 0.25f * (utUnit(seed, 2u) - 0.5f);
  p3[1] = b->c[1] + r[1] * (0.92f + 0.16f * utUnit(seed, 3u));
  p3[2] = b->c[2] + r[2] * 0.25f * (utUnit(seed, 4u) - 0.5f);
  n[0] = n[2] = 0.0f;
  n[1] = 1.0f;
  utBallRgb(p, b, n, hc, 1.0f + 0.10f * (utUnit(seed, 5u) - 0.5f), rgb);
  top = utVert(t, p3, n, rgb, 0.14f);
  for (k = 0; k < rings; k++) {
    float cl = cosf(lat[k]), sl = sinf(lat[k]);
    for (i = 0; i < sides; i++) {
      float a = spin + ((float)i + 0.5f * (float)k) * (2.0f * PI_F / (float)sides);
      float j = 1.0f + 0.30f * (utUnit(seed, 10u + (uint32_t)(k * 8 + i)) - 0.5f);
      float ca = cosf(a), sa = sinf(a);
      float sp = 0.86f + 0.28f * utUnit(seed, 40u + (uint32_t)(k * 8 + i));
      p3[0] = b->c[0] + cl * ca * r[0] * j;
      p3[1] = b->c[1] + sl * r[1] * (0.6f + 0.4f * j);
      p3[2] = b->c[2] + cl * sa * r[2] * j;
      n[0] = cl * ca / r[0];
      n[1] = sl / r[1];
      n[2] = cl * sa / r[2];
      utNormalise(n);
      utBallRgb(p, b, n, (p3[1] - p->crownLo) / span, sp, rgb);
      ring[k][i] = utVert(t, p3, n, rgb, 0.14f);
    }
  }
  if (!open) {
    p3[0] = b->c[0];
    p3[1] = b->c[1] - r[1] * 0.80f;
    p3[2] = b->c[2];
    n[0] = n[2] = 0.0f;
    n[1] = -1.0f;
    utBallRgb(p, b, n, hc, 0.9f, rgb);
    bottom = utVert(t, p3, n, rgb, 0.10f);
  }
  for (i = 0; i < sides; i++) {
    int i1 = (i + 1) % sides;
    utTri(t, top, ring[0][i], ring[0][i1]);
    for (k = 0; k + 1 < rings; k++) {
      utTri(t, ring[k][i], ring[k + 1][i], ring[k][i1]);
      utTri(t, ring[k][i1], ring[k + 1][i], ring[k + 1][i1]);
    }
    if (!open) utTri(t, bottom, ring[rings - 1][i1], ring[rings - 1][i]);
  }
  return true;
}

/* A stick of wood, `sides` faces round. */
static bool utStickOut(UTree *t, const UtPlant *p, const UtStick *s,
                       int sides, float thick) {
  float rgb0[3], rgb1[3];
  int c;
  for (c = 0; c < 3; c++) {
    rgb0[c] = p->wood[c] * s->shade0;
    rgb1[c] = s->pale ? p->pale[c] * s->shade1 : p->wood[c] * s->shade1;
  }
  return utTube(t, s->a, s->b, s->r0 * thick, s->r1 * thick, sides,
                utUnit(t->seed, 8u) * 2.0f * PI_F, s->flare, rgb0, rgb1);
}

/* A tier of a fir. With `under`, its underside too, coming in to the trunk
 * just under its rim, so it stands as a plate. */
static bool utTierOut(UTree *t, const UtPlant *p, const UtTier *tr, int tips,
                      bool under, float inside, uint32_t seed) {
  uint32_t rim[18], apex, foot = 0;
  float p3[3], n[3], rgb[3];
  float spin = utUnit(seed, 1u) * 2.0f * PI_F;
  int points = tips * 2, i;
  if (points > 18) points = 18;
  if (!scene3dMeshReserve(t->out, (uint32_t)(points + 2),
                          (uint32_t)(6 * points))) {
    return false;
  }
  p3[0] = p3[2] = 0.0f;
  p3[1] = tr->yTop;
  n[0] = n[2] = 0.0f;
  n[1] = 1.0f;
  utTone(p, tr->tone + 0.15f, rgb);
  apex = utVert(t, p3, n, rgb, 0.10f);
  for (i = 0; i < points; i++) {
    /* A tip out and drooping, then a notch in and higher between tips. */
    bool tip = (i & 1) == 0;
    float a = spin + ((float)i + 0.35f * (utUnit(seed, 2u + (uint32_t)i) - 0.5f)) *
                         (2.0f * PI_F / (float)points);
    float reach = tr->reach * inside *
                  (tip ? 0.88f + 0.24f * utUnit(seed, 30u + (uint32_t)i) : 0.62f);
    float ca = cosf(a), sa = sinf(a);
    float sp = 0.90f + 0.20f * utUnit(seed, 60u + (uint32_t)i);
    int c;
    p3[0] = ca * reach;
    p3[1] = tr->yRim + (tip ? -tr->droop * (0.7f + 0.6f * utUnit(seed, 90u + (uint32_t)i))
                            : 0.30f * (tr->yTop - tr->yRim));
    p3[2] = sa * reach;
    n[0] = ca;
    n[1] = tip ? 0.55f : 0.9f;
    n[2] = sa;
    utNormalise(n);
    utTone(p, tr->tone + (tip ? 0.22f : -0.10f), rgb);
    for (c = 0; c < 3; c++) rgb[c] *= sp;
    rim[i] = utVert(t, p3, n, rgb, 0.12f);
  }
  if (under) {
    int c;
    p3[0] = p3[2] = 0.0f;
    p3[1] = tr->yRim - 0.01f;
    n[0] = n[2] = 0.0f;
    n[1] = -1.0f;
    utTone(p, tr->tone - 0.6f, rgb);
    for (c = 0; c < 3; c++) rgb[c] *= 0.7f;
    foot = utVert(t, p3, n, rgb, 0.0f);
  }
  for (i = 0; i < points; i++) {
    utTri(t, apex, rim[i], rim[(i + 1) % points]);
    if (under) utTri(t, foot, rim[(i + 1) % points], rim[i]);
  }
  return true;
}

/* Writes a laid out tree in t's form: whole, with every stick, ball and tier
 * at full detail; from far off and as a roof, the balls and tiers it keeps,
 * plainer and a little inside, with its trunk at a forest's outer row; as the
 * top of a roof, the upper of those alone with no undersides. A far crown
 * has no undersides either, which are seen only from close by and below:
 * the crown that stands at a forest's outer row keeps them, since a low
 * camera sees them along the forest's edge from any distance. A leafy
 * tree's far crown keeps every ball and every tier, its trunk and a
 * broadleaf's limbs, all plainer, so that it has the whole tree's outline:
 * its whole tree settles into it (SCENE3D_CARRY_SETTLE). Its crown in a roof
 * (UT_CROWN) is those balls and tiers with no wood, since nothing stands
 * under a roof. */
static bool utOut(UTree *t, const UtPlant *p) {
  bool ok = true, leafy = p->balls > 0 || p->tiers > 0;
  bool full = leafy && t->form != UT_ROOF;
  float mid = 0.5f * (p->crownLo + p->crownHi);
  int k;
  t->target = p->target * t->tall;
  t->settles = leafy && !t->lying;
  switch (t->form) {
    case UT_WHOLE:
      for (k = 0; k < p->sticks && ok; k++) {
        ok = utStickOut(t, p, &p->stick[k], p->stick[k].sides, 1.0f);
      }
      for (k = 0; k < p->tiers && ok; k++) {
        ok = utTierOut(t, p, &p->tier[k], p->tier[k].tips, true, 1.0f,
                       utHash(t->seed, 300u + (uint32_t)k));
      }
      for (k = 0; k < p->balls && ok; k++) {
        ok = utBallOut(t, p, &p->ball[k], 6, 2, false, 1.0f,
                       utHash(t->seed, 400u + (uint32_t)k));
      }
      return ok;
    case UT_FAR:
    case UT_EDGE:
    case UT_ROOF:
    case UT_CROWN:
      for (k = 0; k < p->sticks && ok && t->form != UT_CROWN; k++) {
        /* Bare wood keeps its trunk at any distance, and a leafy tree's far
           crown its trunk and a broadleaf's limbs, thin enough to stay
           inside the whole tree's. */
        if (full && p->stick[k].limb) {
          ok = utStickOut(t, p, &p->stick[k], 3, 0.70f);
          continue;
        }
        if (!p->stick[k].trunk) continue;
        if (leafy && t->form != UT_EDGE && !full) continue;
        ok = utStickOut(t, p, &p->stick[k], 3, 0.85f);
      }
      for (k = 0; k < p->tiers && ok; k++) {
        if (!p->tier[k].keep && !full) continue;
        ok = utTierOut(t, p, &p->tier[k], p->tier[k].tips > 6 ? 5 : 4,
                       t->form != UT_FAR && t->form != UT_CROWN,
                       t->form == UT_ROOF ? 1.0f : 0.92f,
                       utHash(t->seed, 300u + (uint32_t)k));
      }
      for (k = 0; k < p->balls && ok; k++) {
        if (!p->ball[k].keep && !full) continue;
        ok = utBallOut(t, p, &p->ball[k], 5, 1, false,
                       t->form == UT_ROOF ? 1.0f : 0.90f,
                       utHash(t->seed, 400u + (uint32_t)k));
      }
      return ok;
    default: /* UT_ROOF_TOP */
      for (k = 0; k < p->tiers && ok; k++) {
        if (!p->tier[k].keep ||
            p->tier[k].yTop < p->crownLo + 0.35f * (p->crownHi - p->crownLo)) {
          continue;
        }
        ok = utTierOut(t, p, &p->tier[k], p->tier[k].tips > 6 ? 5 : 4, false,
                       1.0f, utHash(t->seed, 300u + (uint32_t)k));
      }
      for (k = 0; k < p->balls && ok; k++) {
        const UtBall *b = &p->ball[k];
        if (!b->keep || b->c[1] + b->r[1] < mid) continue;
        ok = utBallOut(t, p, b, 5, 1, true, 1.0f,
                       utHash(t->seed, 400u + (uint32_t)k));
      }
      return ok;
  }
}

/* ---- the kinds of tree ---- */

/* The colours of a kind of tree, which utSetUp moves by its stand's tone and
 * its own, the palette's (scene3d_palette.h). */
static const int kUtLeaf[2] = { SCENE3D_PALI_LEAF, SCENE3D_PALI_LEAF_DARK };
static const int kUtWood[2] = { SCENE3D_PALI_WOOD, SCENE3D_PALI_BRICK_DARK };
static const int kUtAutumn[4] = { SCENE3D_PALI_LEAF_AUTUMN,
                                  SCENE3D_PALI_GRASS_DRY,
                                  SCENE3D_PALI_LEAF_RUST, SCENE3D_PALI_REED };

/* Sets up a tree of `kind` standing at (x, y, z) on square (mx, my), the
 * built-in tree's heading and scale its own. */
static void utSetUp(UTree *t, Scene3dMesh *out, int mx, int my, int slot,
                    int kind, float x, float y, float z, float heading,
                    float scale, const uint8_t tint[4]) {
  uint32_t h = hashSquare(mx, my, 2741u + (uint32_t)slot);
  float lean = 0.055f * hashUnit(h);
  float way = hashUnit(h >> 16) * 2.0f * PI_F;
  float k3[3], ch = cosf(heading), sh = sinf(heading), cl, sl;
  float tone = ultraNoise((float)mx * 0.11f + 17.3f, (float)my * 0.11f + 2.9f) *
                   2.0f - 1.0f;
  float bright = 0.88f + 0.24f * ultraNoise((float)mx * 0.07f + 31.0f,
                                            (float)my * 0.07f + 7.0f);
  float own = 0.88f + 0.24f * hashUnit(h >> 4);
  float cool = tone < 0.0f ? -tone : 0.0f, warm = tone > 0.0f ? tone : 0.0f;
  float rt[9], hd[9];
  int i, j, c;
  const float sunBearing = SCENE3D_LIGHT_BEARING * (PI_F / 180.0f);

  memset(t, 0, sizeof(*t));
  t->out = out;
  t->kind = kind;
  t->seed = hashSquare(mx, my, 2753u + (uint32_t)slot);
  t->foot[0] = x;
  t->foot[1] = y;
  t->foot[2] = z;
  t->tint = tint;
  t->wide = scale * (0.92f + 0.16f * hashUnit(h >> 8));
  t->tall = scale * (0.90f + 0.22f * hashUnit(h >> 12));
  /* The light comes from its bearing, clockwise from north, which is -z. */
  t->sun[0] = sinf(sunBearing);
  t->sun[1] = -cosf(sunBearing);
  /* Turned to its heading as the built-in tree is (scene3dMeshAppendAt),
     and leaning a little about a level axis. */
  hd[0] = ch;
  hd[1] = 0.0f;
  hd[2] = sh;
  hd[3] = 0.0f;
  hd[4] = 1.0f;
  hd[5] = 0.0f;
  hd[6] = -sh;
  hd[7] = 0.0f;
  hd[8] = ch;
  k3[0] = cosf(way);
  k3[1] = 0.0f;
  k3[2] = sinf(way);
  cl = cosf(lean);
  sl = sinf(lean);
  for (i = 0; i < 3; i++) {
    for (j = 0; j < 3; j++) {
      /* Column j, row i, of a turn by `lean` about k3. */
      float cross = 0.0f;
      if (i == 0 && j == 1) cross = -k3[2];
      if (i == 0 && j == 2) cross = k3[1];
      if (i == 1 && j == 0) cross = k3[2];
      if (i == 1 && j == 2) cross = -k3[0];
      if (i == 2 && j == 0) cross = -k3[1];
      if (i == 2 && j == 1) cross = k3[0];
      rt[j * 3 + i] = (i == j ? cl : 0.0f) + sl * cross +
                      (1.0f - cl) * k3[i] * k3[j];
    }
  }
  for (i = 0; i < 3; i++) {
    for (j = 0; j < 3; j++) {
      t->turn[j * 3 + i] = rt[0 * 3 + i] * hd[j * 3 + 0] +
                           rt[1 * 3 + i] * hd[j * 3 + 1] +
                           rt[2 * 3 + i] * hd[j * 3 + 2];
    }
  }
  /* Its colours: its kind's, in its stand's tone and its own. */
  t->autumn = kind == UT_BROADLEAF && utUnit(h, 1u) < 0.008f + 0.025f * warm;
  for (c = 0; c < 3; c++) {
    const Rgb *leaf = t->autumn ? &PALC(kUtAutumn[(h >> 24) % 4u])
                                : &PALC(kUtLeaf[kind]);
    t->leaf[c] = (float)(*leaf)[c] * bright * own;
    t->wood[c] = (float)PALC(kUtWood[kind])[c] * (0.9f + 0.2f * hashUnit(h >> 6));
  }
  if (!t->autumn) {
    t->leaf[0] *= 1.0f - 0.22f * cool + 0.20f * warm;
    t->leaf[1] *= 1.0f - 0.08f * cool + 0.06f * warm;
    t->leaf[2] *= 1.0f + 0.30f * cool - 0.30f * warm;
    t->leaf[1] *= 0.94f + 0.12f * utUnit(h, 2u);
  }
}

/* The colours of a plant from the palette, moved as utSetUp moved the
 * tree's own leaves and wood from its kind's: by its stand's tone and its
 * own. An autumn tree keeps its autumn leaves. */
static void utColours(UtPlant *p, const UTree *t, const Rgb dark,
                      const Rgb mid, const Rgb light, const Rgb wood,
                      const Rgb pale) {
  int c;
  for (c = 0; c < 3; c++) {
    float base = (float)PALC(kUtLeaf[t->kind])[c];
    float f = base > 0.0f ? t->leaf[c] / base : 1.0f;
    float w = (float)PALC(kUtWood[t->kind])[c];
    float fw = w > 0.0f ? t->wood[c] / w : 1.0f;
    if (t->autumn) {
      p->leaf[0][c] = t->leaf[c] * 0.70f;
      p->leaf[1][c] = t->leaf[c];
      p->leaf[2][c] = t->leaf[c] * 1.18f;
    } else {
      p->leaf[0][c] = (float)dark[c] * f;
      p->leaf[1][c] = (float)mid[c] * f;
      p->leaf[2][c] = (float)light[c] * f;
    }
    p->wood[c] = (float)wood[c] * fw;
    p->pale[c] = (float)pale[c] * fw;
  }
}

#define UT_LEAF_DARK  PALC(SCENE3D_PALI_LEAF_DARK)
#define UT_LEAF_MID   PALC(SCENE3D_PALI_LEAF)
#define UT_LEAF_LIGHT PALC(SCENE3D_PALI_LEAF_LIGHT)
#define UT_BARK       PALC(SCENE3D_PALI_WOOD)
#define UT_SPLIT      PALC(SCENE3D_PALI_WOOD_PALE)
#define UT_EARTH      PALC(SCENE3D_PALI_SOIL_DARK)

/* A broadleaf: a trunk that splits into two or three limbs, each with a
 * twig or two, out to `clumps` separate balls of leaves set round a hollow
 * crown, the top one lightest and the low ones darkest, with gaps between
 * them. `reach` is the crown's half width, `split` how high the trunk
 * splits, `size` how large each ball is. */
static void utClumpTree(UtPlant *p, uint32_t s, int clumps, float split,
                        float reach, float size, float girth) {
  float spin = utUnit(s, 1u) * 2.0f * PI_F;
  float lean[2] = { 0.05f * (utUnit(s, 2u) - 0.5f), 0.05f * (utUnit(s, 3u) - 0.5f) };
  float foot[3] = { 0.0f, 0.0f, 0.0f }, top[3], ends[3][3];
  int limbs = 2 + (int)(utHash(s, 4u) % 2u), k, i, ring = clumps - 1;
  float tallC = reach * (0.85f + 0.15f * utUnit(s, 5u));
  float crownMid = split + tallC * 0.80f;
  UtStick *st;
  top[0] = lean[0];
  top[1] = split;
  top[2] = lean[1];
  st = utStick(p, foot, top, girth, girth * 0.72f, 6, 0.62f, 0.95f);
  if (st != NULL) {
    st->trunk = 1;
    st->flare = 0.45f;
  }
  for (k = 0; k < limbs; k++) {
    float a = spin + (float)k * (2.0f * PI_F / (float)limbs) +
              0.5f * (utUnit(s, 10u + (uint32_t)k) - 0.5f);
    ends[k][0] = top[0] + cosf(a) * reach * (0.45f + 0.15f * utUnit(s, 13u + (uint32_t)k));
    ends[k][1] = crownMid - 0.04f + 0.06f * utUnit(s, 16u + (uint32_t)k);
    ends[k][2] = top[2] + sinf(a) * reach * (0.45f + 0.15f * utUnit(s, 13u + (uint32_t)k));
    st = utStick(p, top, ends[k], girth * 0.62f, girth * 0.30f, 4, 0.95f, 1.0f);
    if (st != NULL) st->limb = 1;
  }
  /* The top ball, light, a little off the middle. */
  {
    float a = spin + PI_F * utUnit(s, 20u);
    utBall(p, cosf(a) * reach * 0.12f, crownMid + tallC * 0.95f,
           sinf(a) * reach * 0.12f, size * 1.15f, size * 1.0f, 0.90f, true);
  }
  /* The rest over a dome round the crown's middle, low, high and between
     by turns and each a different way round, so light and sky show
     between them. */
  for (i = 0; i < ring; i++) {
    static const float kRise[8] = { -0.50f, 0.30f, -0.10f, 0.62f,
                                    -0.38f, 0.10f, 0.45f, -0.25f };
    float a = spin + (float)i * 2.39996f +
              0.35f * (utUnit(s, 30u + (uint32_t)i) - 0.5f);
    float rise = kRise[i & 7] + 0.12f * (utUnit(s, 50u + (uint32_t)i) - 0.5f);
    float out = reach * cosf(rise) * (0.86f + 0.20f * utUnit(s, 40u + (uint32_t)i));
    bool high = rise > 0.2f;
    float y = crownMid + tallC * sinf(rise);
    float rw = size * (0.80f + 0.42f * utUnit(s, 60u + (uint32_t)i));
    float b[3], from[3];
    int closest = 0, j;
    float best = 1e9f;
    b[0] = cosf(a) * out;
    b[1] = y;
    b[2] = sinf(a) * out;
    utBall(p, b[0], b[1], b[2], rw, rw * (0.82f + 0.16f * utUnit(s, 70u + (uint32_t)i)),
           0.42f + 0.45f * sinf(rise) + 0.12f * (utUnit(s, 80u + (uint32_t)i) - 0.5f),
           rw > size * 0.9f || high);
    /* A twig to it from the nearest limb, showing in the gaps. */
    for (j = 0; j < limbs; j++) {
      float dx = ends[j][0] - b[0], dz = ends[j][2] - b[2];
      if (dx * dx + dz * dz < best) {
        best = dx * dx + dz * dz;
        closest = j;
      }
    }
    for (j = 0; j < 3; j++) from[j] = ends[closest][j];
    b[1] -= rw * 0.25f;
    utStick(p, from, b, girth * 0.30f, 0.0f, 3, 1.0f, 1.0f);
  }
}

/* A fir: a trunk to its top, and `tiers` ragged drooping tiers with the
 * trunk showing between them, narrowing to a spire, `tall` high and `wide`
 * across at its foot. */
static void utFir(UtPlant *p, uint32_t s, int tiers, float tall, float wide,
                  float foot, int tips) {
  float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { 0.0f, 0.0f, 0.0f };
  float step = (tall - foot) / ((float)tiers + 0.35f);
  UtStick *st;
  int k;
  b[1] = tall * 0.92f;
  st = utStick(p, a, b, 0.040f, 0.008f, 5, 0.55f, 0.85f);
  if (st != NULL) {
    st->trunk = 1;
    st->flare = 0.35f;
  }
  for (k = 0; k < tiers; k++) {
    float rim = foot + step * (float)k;
    float apex = k == tiers - 1 ? tall : rim + step * 0.78f;
    float part = (float)k / (float)tiers;
    float reach = wide * (1.0f - 0.78f * part) *
                  (0.90f + 0.20f * utUnit(s, 10u + (uint32_t)k));
    utTier(p, apex, rim, reach, step * (0.40f + 0.15f * utUnit(s, 20u + (uint32_t)k)),
           k == tiers - 1 ? tips - 2 : tips - (k >= tiers - 2 ? 1 : 0),
           0.20f + 0.65f * part, k == 0 || k == tiers - 1 || (k & 1) == 0);
  }
}

/* A fir snapped off: a bare trunk, dark, splintered at the top into pale
 * spikes, with branches snapped off short; `tall` high. */
static void utSnapped(UtPlant *p, uint32_t s, float tall, float girth,
                      int stubs) {
  float a[3] = { 0.0f, 0.0f, 0.0f }, b[3];
  float lean[2] = { 0.10f * (utUnit(s, 2u) - 0.5f), 0.10f * (utUnit(s, 3u) - 0.5f) };
  float spin = utUnit(s, 1u) * 2.0f * PI_F;
  float snap = tall * 0.86f;
  UtStick *st;
  int k;
  b[0] = lean[0];
  b[1] = snap;
  b[2] = lean[1];
  st = utStick(p, a, b, girth, girth * 0.50f, 5, 0.40f, 0.80f);
  if (st != NULL) {
    st->trunk = 1;
    st->flare = 0.50f;
  }
  /* Splinters round the break, of different heights. */
  for (k = 0; k < 3; k++) {
    float ang = spin + (float)k * 2.1f;
    float from[3], to[3];
    from[0] = b[0] + cosf(ang) * girth * 0.30f;
    from[1] = snap - 0.01f;
    from[2] = b[2] + sinf(ang) * girth * 0.30f;
    to[0] = from[0] + cosf(ang) * girth * 0.25f;
    to[1] = snap + tall * (0.05f + 0.13f * utUnit(s, 5u + (uint32_t)k));
    to[2] = from[2] + sinf(ang) * girth * 0.25f;
    st = utStick(p, from, to, girth * 0.36f, 0.0f, 3, 0.8f, 1.0f);
    if (st != NULL) st->pale = 1;
  }
  /* Stub branches, angled up, snapped off. */
  for (k = 0; k < stubs; k++) {
    float ang = spin + 0.8f + (float)k * 2.39996f;
    float h = 0.30f + 0.55f * ((float)k + utUnit(s, 10u + (uint32_t)k)) / (float)stubs;
    float len = tall * (0.12f + 0.14f * utUnit(s, 20u + (uint32_t)k));
    float up = 0.4f + 0.6f * utUnit(s, 30u + (uint32_t)k);
    float from[3], to[3];
    from[0] = b[0] * h;
    from[1] = snap * h;
    from[2] = b[2] * h;
    to[0] = from[0] + cosf(ang) * len;
    to[1] = from[1] + up * len;
    to[2] = from[2] + sinf(ang) * len;
    st = utStick(p, from, to, girth * 0.30f, girth * 0.14f, 3, 0.8f, 1.0f);
    if (st != NULL) st->pale = 1;
  }
}

/* A stump with a splintered top, `tall` high. */
static void utStump(UtPlant *p, uint32_t s, float tall, float girth) {
  float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { 0.0f, 0.0f, 0.0f };
  float spin = utUnit(s, 1u) * 2.0f * PI_F;
  UtStick *st;
  int k;
  b[1] = tall;
  st = utStick(p, a, b, girth, girth * 0.85f, 6, 0.50f, 0.80f);
  if (st != NULL) {
    st->trunk = 1;
    st->flare = 0.45f;
  }
  for (k = 0; k < 3; k++) {
    float ang = spin + (float)k * 2.1f;
    float from[3], to[3];
    from[0] = cosf(ang) * girth * 0.45f;
    from[1] = tall - 0.005f;
    from[2] = sinf(ang) * girth * 0.45f;
    to[0] = from[0] * 1.3f;
    to[1] = tall + 0.03f + 0.07f * utUnit(s, 5u + (uint32_t)k);
    to[2] = from[2] * 1.3f;
    st = utStick(p, from, to, girth * 0.40f, 0.0f, 3, 0.8f, 1.0f);
    if (st != NULL) st->pale = 1;
  }
}

/* What a plant is. */
#define UP_CLUMP   0 /* a broadleaf */
#define UP_FIR     1
#define UP_SNAPPED 2 /* a fir snapped off part way up */
#define UP_STUMP   3

/* Which tree stands in slot `slot` of square (mx, my): a fir, or now and
 * then a broadleaf, more of them in some stands than in others. */
static int utKindOf(int mx, int my, int slot) {
  uint32_t h = hashSquare(mx, my, 4711u + (uint32_t)slot);
  float patch = ultraNoise((float)mx * 0.12f + 3.7f, (float)my * 0.12f + 8.2f);
  return hashUnit(h) < 0.10f + 0.12f * patch ? UP_CLUMP : UP_FIR;
}

/* The kind of tree a plant's colours start from. */
static int utColourKind(int kind) {
  return kind == UP_CLUMP ? UT_BROADLEAF : UT_CONIFER;
}

/* Lays out a plant of `kind` for the tree set up in t, `low` 1 at a
 * forest's outer row, where crowns come further down. */
static void utLayOut(UtPlant *p, const UTree *t, int kind, float low) {
  uint32_t s = t->seed;
  int c;
  memset(p, 0, sizeof *p);
  switch (kind) {
    case UP_FIR: {
      float tall = 0.80f + 0.55f * utUnit(s, 900u);
      utColours(p, t, UT_LEAF_DARK, UT_LEAF_DARK, UT_LEAF_MID, UT_BARK, UT_SPLIT);
      /* Darker still underneath. */
      for (c = 0; c < 3; c++) p->leaf[0][c] *= 0.72f;
      utFir(p, s, tall > 1.05f ? 6 : 5, tall, 0.24f + 0.05f * utUnit(s, 901u),
            0.18f + 0.06f * utUnit(s, 902u) - 0.08f * low, 8);
      break;
    }
    case UP_SNAPPED:
      utColours(p, t, UT_LEAF_DARK, UT_LEAF_MID, UT_LEAF_LIGHT, UT_BARK, UT_SPLIT);
      utSnapped(p, s, 0.34f + 0.26f * utUnit(s, 900u),
                0.040f + 0.010f * utUnit(s, 901u), 2 + (int)(utHash(s, 902u) % 2u));
      break;
    case UP_STUMP:
      utColours(p, t, UT_LEAF_DARK, UT_LEAF_MID, UT_LEAF_LIGHT, UT_BARK, UT_SPLIT);
      utStump(p, s, 0.06f + 0.05f * utUnit(s, 900u), 0.045f + 0.012f * utUnit(s, 901u));
      break;
    default: /* UP_CLUMP */
      utColours(p, t, UT_LEAF_DARK, UT_LEAF_MID, UT_LEAF_LIGHT, UT_BARK, UT_SPLIT);
      utClumpTree(p, s, 6 + (int)(utHash(s, 900u) % 3u),
                  0.25f + 0.05f * utUnit(s, 901u) - 0.06f * low,
                  0.20f + 0.03f * utUnit(s, 902u), 0.095f, 0.052f);
      break;
  }
  utExtent(p);
}

/* Builds one plant of `kind` in slot `slot` of square (mx, my), standing at
 * (x, y, z): whole and from far off, or, with roof, in a roof's form. */
static bool utPlant(Scene3dMesh *out, int kind, int mx, int my, int slot,
                    float x, float y, float z, float heading, float scale,
                    bool edge, int roof, float carry, const uint8_t tint[4]) {
  UTree t;
  UtPlant p;
  utSetUp(&t, out, mx, my, slot, utColourKind(kind), x, y, z, heading, scale,
          tint);
  t.low = edge ? 1.0f : 0.0f;
  t.carry = carry;
  utLayOut(&p, &t, kind, t.low);
  if (roof != 0) {
    uint32_t h = hashSquare(mx, my, 2767u + (uint32_t)slot);
    if (roof == UT_ROOF) {
      t.wide *= 1.05f + 0.10f * hashUnit(h);
      t.tall *= 0.88f + 0.22f * hashUnit(h >> 8);
    } else {
      t.wide *= 1.15f + 0.20f * hashUnit(h);
      t.tall *= 0.85f + 0.30f * hashUnit(h >> 8);
    }
    t.form = roof;
    return utOut(&t, &p);
  }
  if (!edge) t.wide *= 1.06f;
  t.form = UT_WHOLE;
  if (!utOut(&t, &p)) return false;
  t.form = edge ? UT_EDGE : UT_FAR;
  return utOut(&t, &p);
}

/* Whether a roofed square is on the roof's rim: whether one of its corners
 * has a square round it that is not roofed. */
static bool roofRim(const OverviewMap *om, int mx, int my) {
  int cx, cy;
  for (cy = my; cy <= my + 1; cy++) {
    for (cx = mx; cx <= mx + 1; cx++) {
      if (!isRoofed(om, cx - 1, cy - 1) || !isRoofed(om, cx, cy - 1) ||
          !isRoofed(om, cx - 1, cy) || !isRoofed(om, cx, cy)) {
        return true;
      }
    }
  }
  return false;
}

/* Whether the trees of `variant` are the miniature look's own: where the
 * chunk has firs (gFirs), and the model builder gives the built-in tree for
 * it. */
static bool ultraOwnTree(GroundScratch *scratch, unsigned variant) {
  Scene3dMesh plain;
  const Scene3dMesh *got;
  bool same;
  uint32_t i;
  if (!gFirs) return false;
  variant %= SCENE3D_TREE_SLOTS;
  if (scratch->ownTree[variant] != 0) return scratch->ownTree[variant] > 0;
  if (!makeTrees(scratch, variant)) return false;
  got = &scratch->tree[variant];
  scene3dMeshInit(&plain);
  same = scene3dModelTree(&plain, variant) &&
         plain.vertCount == got->vertCount &&
         plain.indexCount == got->indexCount;
  for (i = 0; same && i < plain.vertCount; i++) {
    same = memcmp(plain.verts[i].pos, got->verts[i].pos,
                  sizeof(plain.verts[i].pos)) == 0 &&
           memcmp(plain.verts[i].rgba, got->verts[i].rgba, 4) == 0;
  }
  scene3dMeshFree(&plain);
  scratch->ownTree[variant] = (signed char)(same ? 1 : -1);
  return same;
}

/* Whether the trees of every variant are the miniature look's own. */
static bool ultraOwnTrees(GroundScratch *scratch) {
  unsigned v;
  if (!gFirs) return false;
  for (v = 0; v < (unsigned)treeCountOf(gTreeSlots); v++) {
    if (!ultraOwnTree(scratch, v)) return false;
  }
  return true;
}

/* The kind of the miniature look's tree built as variant `slot` of a model
 * tree: a broadleaf for one in five, as many as stand among the firs, and a
 * fir for the rest. */
static int utSlotKind(int slot) {
  return slot % 5 == 4 ? UP_CLUMP : UP_FIR;
}

/* Appends the miniature look's tree of variant `slot` (0 to
 * SCENE3D_TREE_SLOTS - 1) in one form (UT_WHOLE, UT_FAR, UT_EDGE or
 * UT_ROOF_TOP), standing at the origin as a model tree does, facing north
 * and at a scale of 1, coloured by the palette the chunk is built with. A
 * square of its own for each, far from any map's forest, shapes and shades
 * it. A whole tree says nothing of where its trunk is: the forest says it
 * where it plants it, as for any model tree. */
static bool utSlotForm(Scene3dMesh *out, int slot, int form) {
  UTree t;
  UtPlant p;
  int kind = utSlotKind(slot);
  bool edge = form == UT_EDGE;
  uint32_t first = out->vertCount, i;
  int c;
  utSetUp(&t, out, 320 + slot, 320, 0, utColourKind(kind), 0.0f, 0.0f, 0.0f,
          0.0f, 1.0f, kWhite);
  /* In its kind's own colours, as a stand of no tone of its own has them,
     a little lighter or darker from one variant to the next. */
  t.autumn = false;
  for (c = 0; c < 3; c++) {
    float shade = 0.92f + 0.16f * (float)(slot % 5) / 4.0f;
    t.leaf[c] = (float)PALC(kUtLeaf[utColourKind(kind)])[c] * shade;
    t.wood[c] = (float)PALC(kUtWood[utColourKind(kind)])[c];
  }
  t.low = edge ? 1.0f : 0.0f;
  utLayOut(&p, &t, kind, t.low);
  if (form == UT_WHOLE || form == UT_FAR || form == UT_CROWN) t.wide *= 1.06f;
  t.form = form;
  if (!utOut(&t, &p)) return false;
  for (i = first; i < out->vertCount; i++) {
    Scene3dVertex *v = &out->verts[i];
    v->tag[0] = SCENE3D_VERTEX_MATERIAL(v->tag[0]);
  }
  return true;
}

/* The ways a variant of the miniature look's model trees is built in its
 * four forms: whole, far crown, crown on its trunk, and in a roof, rim and
 * middle alike (addCanopy), its crown with no wood. */
static const int kUtSlot[4] = { UT_WHOLE, UT_FAR, UT_EDGE, UT_CROWN };

/* Where variant `slot` is the built-in tree and the chunk has firs, makes
 * its four forms the miniature look's fir (or broadleaf) of that variant in
 * place of the plain look's round tree, once for each build: for a forest
 * where the skin gives some of the trees, whose others are built in. */
static bool firFill(GroundScratch *scratch, unsigned slot) {
  Scene3dMesh *form[4];
  int k;
  if (!gFirs || slot >= SCENE3D_TREE_SLOTS || scratch->firForms[slot] ||
      !ultraOwnTree(scratch, slot)) {
    return true;
  }
  form[0] = &scratch->tree[slot];
  form[1] = &scratch->treeFar[slot];
  form[2] = &scratch->treeEdge[slot];
  form[3] = &scratch->treeTop[slot];
  for (k = 0; k < 4; k++) {
    scene3dMeshClear(form[k]);
    if (!utSlotForm(form[k], (int)slot, kUtSlot[k])) return false;
  }
  scratch->treeImage[slot] = 0;
  scratch->firForms[slot] = true;
  return true;
}

bool scene3dGroundFirTree(Scene3dMesh *out, int slot, int form,
                          const Scene3dPalette *palette) {
  const Scene3dPalette *was = gPalette;
  bool ok;
  if (out == NULL || slot < 0 || slot >= SCENE3D_TREE_SLOTS || form < 0 ||
      form > 3) {
    return false;
  }
  gPalette = palette != NULL ? palette : &kScene3dPaletteBuiltIn;
  ok = utSlotForm(out, slot, kUtSlot[form]);
  gPalette = was;
  return ok;
}

/* ---- wood lying in a forest in the miniature look ---- */

#define UT_DEADWOOD_MAX 2
#define DW_FALLEN 0 /* a fir lying where it fell, its top long gone, now and
                       then with the plate of earth its roots tore up */
#define DW_STUMP  1
#define DW_SNAPPED 2 /* a fir snapped off part way up, still standing */
#define DW_BRANCH 3 /* a branch lying loose */

/* A piece of wood on a forest square: where it lies, fx and fz across the
 * square, at its middle for one lying and its foot for one standing; the way
 * it lies, and half its length; how far round it keeps the rest clear. */
typedef struct UtDeadwood {
  int      kind;
  float    fx, fz;
  float    turn;
  float    half;
  float    clear;
  uint32_t seed;
} UtDeadwood;

/* How far from a trunk's middle wood on the floor keeps. */
#define DW_TRUNK_CLEAR 0.10f

/* The trunks standing on a forest square: where its trees stand. */
static int utTrunksAt(const OverviewMap *om, int mx, int my,
                      float at[SCENE3D_TREES_PER_SQUARE][2]) {
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  int count = om != NULL && isRoofed(om, mx, my)
                  ? scene3dGroundRoofTreesAt(mx, my, tree)
                  : scene3dGroundTreesAt(mx, my, tree);
  int t;
  for (t = 0; t < count; t++) {
    at[t][0] = tree[t].fx;
    at[t][1] = tree[t].fz;
  }
  return count;
}

/* How far the point (px, pz) is from the length from a to b. */
static float utFromLength(float px, float pz, const float a[2],
                          const float b[2]) {
  float dx = b[0] - a[0], dz = b[1] - a[1];
  float len2 = dx * dx + dz * dz;
  float u = len2 > 1e-9f ? ((px - a[0]) * dx + (pz - a[1]) * dz) / len2 : 0.0f;
  float ex, ez;
  u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
  ex = a[0] + dx * u - px;
  ez = a[1] + dz * u - pz;
  return sqrtf(ex * ex + ez * ez);
}

/* How far apart the lengths from a to b and from c to e are: nothing where
 * they cross. */
static float utLengthsApart(const float a[2], const float b[2],
                            const float c[2], const float e[2]) {
  float d1 = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
  float d2 = (b[0] - a[0]) * (e[1] - a[1]) - (b[1] - a[1]) * (e[0] - a[0]);
  float d3 = (e[0] - c[0]) * (a[1] - c[1]) - (e[1] - c[1]) * (a[0] - c[0]);
  float d4 = (e[0] - c[0]) * (b[1] - c[1]) - (e[1] - c[1]) * (b[0] - c[0]);
  float most, x;
  if (((d1 > 0.0f && d2 < 0.0f) || (d1 < 0.0f && d2 > 0.0f)) &&
      ((d3 > 0.0f && d4 < 0.0f) || (d3 < 0.0f && d4 > 0.0f))) {
    return 0.0f;
  }
  most = utFromLength(a[0], a[1], c, e);
  x = utFromLength(b[0], b[1], c, e);
  if (x < most) most = x;
  x = utFromLength(c[0], c[1], a, b);
  if (x < most) most = x;
  x = utFromLength(e[0], e[1], a, b);
  return x < most ? x : most;
}

/* The ends of a piece of wood across its square, the same for one standing. */
static void utDeadwoodEnds(const UtDeadwood *d, float a[2], float b[2]) {
  float cx = cosf(d->turn) * d->half, cz = sinf(d->turn) * d->half;
  a[0] = d->fx - cx;
  a[1] = d->fz - cz;
  b[0] = d->fx + cx;
  b[1] = d->fz + cz;
}

/* Whether the floor at (fx, fz) is clear by `clear` of the square's trunks
 * and of the wood lying on it. */
static bool utFloorClear(float fx, float fz, float clear,
                         const float trunk[][2], int trunks,
                         const UtDeadwood *wood, int pieces) {
  int i;
  for (i = 0; i < trunks; i++) {
    float dx = fx - trunk[i][0], dz = fz - trunk[i][1];
    if (dx * dx + dz * dz < (DW_TRUNK_CLEAR + clear) * (DW_TRUNK_CLEAR + clear)) {
      return false;
    }
  }
  for (i = 0; i < pieces; i++) {
    float a[2], b[2];
    utDeadwoodEnds(&wood[i], a, b);
    if (utFromLength(fx, fz, a, b) < wood[i].clear + clear) return false;
  }
  return true;
}

/* The wood lying on forest square (mx, my) of a wood of the miniature look's
 * own trees: none or one, now and then two, more often at the forest's edge and
 * where it is thin, and less under the roof. None on a square with a mine
 * that is known, nor on or beside a pillbox or a base, so that nothing lies
 * where a mine is looked for and nothing stands against the things fought
 * over. Each keeps clear of the square's trunks, of the other and of the
 * square's sides. */
static int utDeadwoodAt(const OverviewMap *om, int mx, int my,
                        UtDeadwood out[UT_DEADWOOD_MAX]) {
  float trunk[SCENE3D_TREES_PER_SQUARE][2];
  int trunks, open = 0, count = 0, i, dx, dy;
  bool edge = false, roofed;
  float chance;
  if (!isForestAt(om, mx, my) || (om->flags[mx][my] & OVERVIEW_F_MINE) != 0) {
    return 0;
  }
  for (dy = -2; dy <= 2; dy++) {
    for (dx = -2; dx <= 2; dx++) {
      Scene3dGroundKind kind;
      if (dx == 0 && dy == 0) continue;
      if (!isForestAt(om, mx + dx, my + dy)) {
        open++;
        if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1) edge = true;
      }
      if (dx < -1 || dx > 1 || dy < -1 || dy > 1 || !inMap(mx + dx, my + dy)) {
        continue;
      }
      kind = scene3dGroundKindOfTile(om->tile[mx + dx][my + dy]);
      if (kind == SCENE3D_GROUND_PILL || kind == SCENE3D_GROUND_BASE) return 0;
    }
  }
  roofed = open == 0;
  chance = roofed ? 0.12f
                  : 0.20f + (edge ? 0.16f : 0.0f) + 0.45f * (float)open / 24.0f;
  trunks = utTrunksAt(om, mx, my, trunk);
  for (i = 0; i < UT_DEADWOOD_MAX; i++) {
    uint32_t h = hashSquare(mx, my, 5101u + (uint32_t)i * 7u);
    float pick = hashUnit(h >> 8), length;
    UtDeadwood *d = &out[count];
    int tries;
    if (hashUnit(h) >= (i == 0 ? chance : chance * 0.35f)) continue;
    /* Under the roof a fallen fir or a branch: nothing stands up there to
       be seen but the roof. */
    if (pick < 0.42f || (roofed && pick < 0.72f)) {
      d->kind = DW_FALLEN;
    } else if (pick < 0.72f || roofed) {
      d->kind = DW_BRANCH;
    } else if (pick < 0.88f) {
      d->kind = DW_STUMP;
    } else {
      d->kind = DW_SNAPPED;
    }
    d->seed = h;
    length = d->kind == DW_FALLEN   ? 0.45f + 0.20f * hashUnit(h >> 4)
             : d->kind == DW_BRANCH ? 0.16f + 0.10f * hashUnit(h >> 4)
                                    : 0.0f;
    d->half = 0.5f * length;
    d->clear = d->kind == DW_FALLEN ? 0.08f : d->kind == DW_BRANCH ? 0.04f
                                                                    : 0.06f;
    for (tries = 0; tries < 16; tries++) {
      uint32_t ht = hashSquare(mx, my, 5141u + (uint32_t)(i * 16 + tries));
      float a[2], b[2], keep = 0.04f + d->clear;
      int k;
      bool ok = true;
      d->turn = hashUnit(ht) * PI_F;
      d->fx = 0.20f + 0.60f * hashUnit(ht >> 8);
      d->fz = 0.20f + 0.60f * hashUnit(ht >> 16);
      utDeadwoodEnds(d, a, b);
      /* Inside the square, clear of its sides. */
      if (a[0] < keep || a[0] > 1.0f - keep || a[1] < keep || a[1] > 1.0f - keep ||
          b[0] < keep || b[0] > 1.0f - keep || b[1] < keep || b[1] > 1.0f - keep) {
        continue;
      }
      for (k = 0; k < trunks && ok; k++) {
        ok = utFromLength(trunk[k][0], trunk[k][1], a, b) >=
             DW_TRUNK_CLEAR + d->clear;
      }
      for (k = 0; k < count && ok; k++) {
        float c[2], e[2];
        utDeadwoodEnds(&out[k], c, e);
        ok = utLengthsApart(a, b, c, e) >= out[k].clear + d->clear;
      }
      if (ok) break;
    }
    if (tries < 16) count++;
  }
  return count;
}

/* A fir lying on the floor, or a branch: its bark from end to end, its
 * broken stubs, and, on a fir now and then, the plate of earth and roots it
 * tore up at its foot. Its ends follow the ground. It is drawn whole near
 * the eye and as its trunk alone from further off, the same as a tree, and
 * like a tree is thinned round a tank; it neither sways nor shrinks. */
static bool utLying(Scene3dMesh *out, const UtDeadwood *d, int mx, int my,
                    const SoftCtx *soft, const uint8_t tint[4]) {
  float a2[2], b2[2], a[3], b[3], dir[3], side[3], len;
  float r0, r1, bark[3], darker[3], pale[3], earth[3];
  bool fir = d->kind == DW_FALLEN, plate;
  uint32_t s = d->seed;
  UTree t;
  int k, c;
  utDeadwoodEnds(d, a2, b2);
  utSetUp(&t, out, mx, my, 40 + (int)(s % 7u), UT_CONIFER, (float)mx + d->fx,
          softHeightIn(soft, mx, my, d->fx, d->fz), (float)my + d->fz, 0.0f,
          1.0f, tint);
  /* In the world's own units, straight, not leaning. */
  memset(t.turn, 0, sizeof t.turn);
  t.turn[0] = t.turn[4] = t.turn[8] = 1.0f;
  t.wide = t.tall = 1.0f;
  t.lying = true;
  r0 = fir ? 0.040f + 0.012f * utUnit(s, 1u) : 0.010f;
  r1 = fir ? r0 * 0.50f : 0.005f;
  plate = fir && utUnit(s, 2u) < 0.5f;
  a[0] = a2[0] - d->fx;
  a[2] = a2[1] - d->fz;
  b[0] = b2[0] - d->fx;
  b[2] = b2[1] - d->fz;
  /* Lying half sunk in the litter. */
  a[1] = softHeightIn(soft, mx, my, a2[0], a2[1]) - t.foot[1] + r0 * 0.65f;
  b[1] = softHeightIn(soft, mx, my, b2[0], b2[1]) - t.foot[1] + r1 * 0.65f;
  for (k = 0; k < 3; k++) dir[k] = b[k] - a[k];
  len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
  if (len < 1e-4f) return true;
  for (k = 0; k < 3; k++) dir[k] /= len;
  side[0] = -dir[2];
  side[1] = 0.0f;
  side[2] = dir[0];
  utNormalise(side);
  for (c = 0; c < 3; c++) {
    /* Weathered: greyer and paler than a standing trunk's bark on top. */
    float grey = 0.90f + 0.2f * utUnit(s, 3u);
    bark[c] = ((float)UT_BARK[c] * 0.6f + (float)UT_SPLIT[c] * 0.4f) * grey;
    darker[c] = (float)UT_BARK[c] * 0.70f;
    pale[c] = (float)UT_SPLIT[c];
    earth[c] = (float)UT_EARTH[c];
  }
  t.form = UT_WHOLE;
  if (!utTube(&t, a, b, r0, r1, fir ? 5 : 3, utUnit(s, 4u) * PI_F, 0.0f,
              darker, bark)) {
    return false;
  }
  /* Its broken branches: stubs out to the sides and up, most along its top
     half, where the tiers were. */
  {
    int stubs = fir ? 3 + (int)(utHash(s, 5u) % 2u) : 1;
    for (k = 0; k < stubs; k++) {
      float along = fir ? 0.25f + 0.70f * ((float)k + utUnit(s, 10u + (uint32_t)k)) /
                                       (float)stubs
                        : 0.40f + 0.30f * utUnit(s, 10u);
      float way = (k & 1) == 0 ? 1.0f : -1.0f;
      float reach = fir ? 0.05f + 0.03f * utUnit(s, 20u + (uint32_t)k)
                        : 0.05f + 0.03f * utUnit(s, 20u);
      float rise = 0.25f + 0.6f * utUnit(s, 30u + (uint32_t)k);
      float r = r0 + (r1 - r0) * along;
      float from[3], to[3];
      for (c = 0; c < 3; c++) from[c] = a[c] + (b[c] - a[c]) * along;
      for (c = 0; c < 3; c++) {
        to[c] = from[c] + side[c] * way * reach + dir[c] * reach * 0.35f;
      }
      to[1] += rise * reach;
      if (!utTube(&t, from, to, r * 0.45f, 0.0f, 3, 0.0f, 0.0f, bark,
                  fir ? pale : bark)) {
        return false;
      }
    }
  }
  if (plate) {
    /* The plate of roots and earth, standing on edge across its foot, a
       ragged ring round a point a little in from the foot, sunk in the
       ground below its middle. */
    uint32_t ring[2][7], mid[2];
    float n[3], p3[3], rgb[3], radius = 0.055f + 0.020f * utUnit(s, 6u);
    float up[3] = { 0.0f, 1.0f, 0.0f };
    int i, f;
    if (!scene3dMeshReserve(t.out, 16, 42)) return false;
    for (c = 0; c < 3; c++) p3[c] = a[c] - dir[c] * 0.01f;
    p3[1] += radius * 0.35f;
    for (f = 0; f < 2; f++) {
      /* Its face away from the trunk, then its face towards it. */
      float facing = f == 0 ? -1.0f : 1.0f;
      for (c = 0; c < 3; c++) {
        n[c] = dir[c] * facing;
        rgb[c] = earth[c] * (f == 0 ? 0.9f : 0.75f);
      }
      mid[f] = utVert(&t, p3, n, rgb, 0.10f);
      for (i = 0; i < 7; i++) {
        float ang = (float)i * (2.0f * PI_F / 7.0f) + utUnit(s, 7u);
        float r = radius * (0.75f + 0.45f * utUnit(s, 50u + (uint32_t)i));
        float q[3];
        for (c = 0; c < 3; c++) {
          q[c] = p3[c] + side[c] * cosf(ang) * r + up[c] * sinf(ang) * r;
          n[c] = side[c] * cosf(ang) + up[c] * sinf(ang) + dir[c] * facing * 1.5f;
          rgb[c] = ((i & 1) == 0 ? earth[c] : darker[c]) * (f == 0 ? 1.0f : 0.8f);
        }
        ring[f][i] = utVert(&t, q, n, rgb, 0.12f);
      }
      for (i = 0; i < 7; i++) {
        utTri(&t, mid[f], ring[f][i], ring[f][(i + 1) % 7]);
      }
    }
  }
  if (!fir) return true;
  /* From further off its trunk alone, a little inside it. */
  t.form = UT_FAR;
  return utTube(&t, a, b, r0 * 0.85f, 0.0f, 3, utUnit(s, 4u) * PI_F, 0.0f,
                darker, bark);
}

/* The wood lying on a forest square of the miniature look's own trees
 * (utDeadwoodAt), standing wood built as a tree is. */
static bool utDeadwood(Scene3dMesh *out, const OverviewMap *om, int mx,
                       int my, const SoftCtx *soft, const uint8_t tint[4]) {
  UtDeadwood wood[UT_DEADWOOD_MAX];
  int count = utDeadwoodAt(om, mx, my, wood), i;
  for (i = 0; i < count; i++) {
    const UtDeadwood *d = &wood[i];
    if (d->kind == DW_FALLEN || d->kind == DW_BRANCH) {
      if (!utLying(out, d, mx, my, soft, tint)) return false;
    } else if (!utPlant(out, d->kind == DW_STUMP ? UP_STUMP : UP_SNAPPED, mx,
                        my, 20 + i, (float)mx + d->fx,
                        softHeightIn(soft, mx, my, d->fx, d->fz),
                        (float)my + d->fz, d->turn, 1.0f, true, 0, 0.0f,
                        tint)) {
      return false;
    }
  }
  return true;
}

/* A forest square of the miniature look's own trees: whole trees in a forest's
 * two outer rows, and further in a roof of their crowns, with no shade under
 * them; and the wood lying on its floor. */
static bool utForest(Scene3dMesh *out, const OverviewMap *om, int mx, int my,
                     const float corner[4], const SoftCtx *soft,
                     const uint8_t tint[4]) {
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  bool roofed = isRoofed(om, mx, my), edge = false;
  int count, t, ex, ey;
#define UT_Y(fx, fz) (soft != NULL ? softHeightIn(soft, mx, my, (fx), (fz)) \
                                   : withinSquare(corner, (fx), (fz)))

  if (roofed) {
    /* The rim's crowns whole and in the shadow map, which is all of the
       roof that casts on anything but the forest itself; the rest their
       tops alone. */
    bool rim = roofRim(om, mx, my);
    count = scene3dGroundRoofTreesAt(mx, my, tree);
    for (t = 0; t < count; t++) {
      if (!utPlant(out, utKindOf(mx, my, t), mx, my, t,
                   (float)mx + tree[t].fx, UT_Y(tree[t].fx, tree[t].fz),
                   (float)my + tree[t].fz, tree[t].heading, tree[t].scale,
                   false, rim ? UT_ROOF : UT_ROOF_TOP,
                   rim ? 0.0f : SCENE3D_CARRY_NO_SHADOW, tint)) {
        return false;
      }
    }
  } else {
    /* A forest's outermost row: its trees keep a trunk at any distance, so
       the edge of a forest stands on the ground from a low camera. */
    for (ey = -1; ey <= 1; ey++) {
      for (ex = -1; ex <= 1; ex++) {
        if (!isForestAt(om, mx + ex, my + ey)) edge = true;
      }
    }
    count = scene3dGroundTreesAt(mx, my, tree);
    for (t = 0; t < count; t++) {
      /* A square's third tree is spare: a frame at low quality leaves it
         out. */
      if (!utPlant(out, utKindOf(mx, my, t), mx, my, t, (float)mx + tree[t].fx,
                   UT_Y(tree[t].fx, tree[t].fz), (float)my + tree[t].fz,
                   tree[t].heading, tree[t].scale, edge, 0,
                   t >= 2 ? SCENE3D_CARRY_SPARE : 0.0f, tint)) {
        return false;
      }
    }
  }
#undef UT_Y
  return soft == NULL || utDeadwood(out, om, mx, my, soft, tint);
}

/* ---- felled trees in the miniature look ----
 *
 * The trees a square of forest had, for the entity builder to throw down
 * when they go: a fir or a broadleaf snapped off just over its foot, built
 * once for every shade of leaf (SCENE3D_FELLED_LOOKS), and the stump it
 * leaves standing, with the kind and the shade of each tree that stood there
 * worked out as the square was built. */

/* How high a felled tree snaps off: its stump's top. */
#define UT_FELLED_SNAP 0.05f

/* The shade of leaf a tree set up by utSetUp has: autumn, or by how far its
 * stand's tone took its leaves towards blue or towards yellow. */
static int felledLook(const UTree *t) {
  float ratio;
  if (t->autumn) return 3;
  ratio = t->leaf[2] / (t->leaf[1] > 1.0f ? t->leaf[1] : 1.0f) /
          ((float)PALC(kUtLeaf[t->kind])[2] /
           (float)PALC(kUtLeaf[t->kind])[1]);
  return ratio > 1.12f ? 0 : ratio < 0.88f ? 2 : 1;
}

int scene3dGroundFelledAt(const OverviewMap *om, int mx, int my,
                          Scene3dGroundFelled out[SCENE3D_TREES_PER_SQUARE]) {
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  bool roof = om != NULL && scene3dGroundForestWasRoofed(om, mx, my);
  int count, t;
  count = roof ? scene3dGroundRoofTreesAt(mx, my, tree)
               : scene3dGroundTreesAt(mx, my, tree);
  for (t = 0; t < count; t++) {
    UTree u;
    int kind = utKindOf(mx, my, t);
    int look;
    utSetUp(&u, NULL, mx, my, t, utColourKind(kind), 0.0f, 0.0f, 0.0f,
            tree[t].heading, tree[t].scale, kWhite);
    if (roof) {
      uint32_t h = hashSquare(mx, my, 2767u + (uint32_t)t);
      u.tall *= 0.88f + 0.22f * hashUnit(h >> 8);
    }
    look = felledLook(&u);
    out[t].fx = tree[t].fx;
    out[t].fz = tree[t].fz;
    out[t].heading = tree[t].heading;
    out[t].scale = u.tall;
    out[t].which = kind * SCENE3D_FELLED_LOOKS + look;
    out[t].stump = SCENE3D_FELLED_STUMP * SCENE3D_FELLED_LOOKS + look;
    out[t].autumn = u.autumn;
  }
  return count;
}

bool scene3dGroundFelledModel(Scene3dMesh *out, int which) {
  /* The stand's tone each shade is made with, as utSetUp mixes it. */
  static const float kTone[SCENE3D_FELLED_LOOKS] = { -0.7f, 0.0f, 0.7f, 0.0f };
  int kind = which / SCENE3D_FELLED_LOOKS, look = which % SCENE3D_FELLED_LOOKS;
  int plant = kind == SCENE3D_FELLED_STUMP ? UP_STUMP
              : kind == 0                  ? UP_CLUMP
                                           : UP_FIR;
  int colourKind = utColourKind(plant);
  float cool, warm;
  uint32_t first = out->vertCount, i;
  UtPlant p;
  UTree t;
  int c, k;
  if (which < 0 || kind >= SCENE3D_FELLED_KINDS) return false;
  /* A square of its own for each, far from any map's forest, so each is
     shaped its own way. */
  utSetUp(&t, out, 300 + which, 300, 0, colourKind, 0.0f, 0.0f, 0.0f, 0.0f,
          1.0f, kWhite);
  t.wide = t.tall = 1.0f;
  t.low = 0.5f;
  t.autumn = look == 3 && colourKind == UT_BROADLEAF;
  cool = kTone[look] < 0.0f ? -kTone[look] : 0.0f;
  warm = kTone[look] > 0.0f ? kTone[look] : 0.0f;
  for (c = 0; c < 3; c++) {
    t.leaf[c] = (float)(t.autumn ? PALC(kUtAutumn[0])[c]
                                 : PALC(kUtLeaf[colourKind])[c]);
    t.wood[c] = (float)PALC(kUtWood[colourKind])[c];
  }
  if (!t.autumn) {
    t.leaf[0] *= 1.0f - 0.22f * cool + 0.20f * warm;
    t.leaf[1] *= 1.0f - 0.08f * cool + 0.06f * warm;
    t.leaf[2] *= 1.0f + 0.30f * cool - 0.30f * warm;
  }
  if (plant == UP_STUMP) {
    /* Its top where a felled tree snaps off. */
    memset(&p, 0, sizeof p);
    utColours(&p, &t, UT_LEAF_DARK, UT_LEAF_MID, UT_LEAF_LIGHT, UT_BARK, UT_SPLIT);
    utStump(&p, t.seed, UT_FELLED_SNAP, 0.046f);
    utExtent(&p);
  } else {
    /* The tree from where it snapped off its stump up, lighter at the
       break. */
    utLayOut(&p, &t, plant, t.low);
    for (k = 0; k < p.sticks; k++) {
      if (!p.stick[k].trunk) continue;
      p.stick[k].a[1] = UT_FELLED_SNAP;
      p.stick[k].flare = 0.0f;
      p.stick[k].shade0 = 1.1f;
    }
  }
  t.carry = 0.0f;
  t.form = UT_WHOLE;
  if (!utOut(&t, &p)) return false;
  /* It is drawn whole wherever it is: nothing says where its trunk is. */
  for (i = first; i < out->vertCount; i++) {
    out->verts[i].tag[0] = SCENE3D_VERTEX_MATERIAL(out->verts[i].tag[0]);
  }
  return true;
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
 * like a wall. In the plain look a square on the rim has whole crowns, since
 * their undersides show there; further in, and everywhere in the miniature
 * look, only the top halves are built. None of it is in the shadow map but
 * the rim's crowns, which is all that casts on anything but the forest
 * itself. */
static bool addCanopy(Scene3dMesh *out, GroundScratch *scratch,
                      const OverviewMap *om, int mx, int my,
                      const float corner[4], const SoftCtx *soft,
                      const uint8_t tint[4]) {
  /* The ground under the rim's crowns goes with the forest floor. */
  const Rgb kFloorBuiltIn = PALRGB(PLAIN_FLOOR);
  Rgb floorRgb;
  static const int kAt[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
  Scene3dGroundTree tree[SCENE3D_TREES_PER_SQUARE];
  uint32_t first = out->vertCount;
  bool rim = false;
  int count, i, t;

  follow(floorRgb, kFloorBuiltIn, kBuiltIn.forestFloor, gColours->forestFloor);

  /* Four faces round a point in the middle, which follows the ground at
     the square's middle. In the miniature look the floor shows between
     the crowns instead, darker under them (ultraFloorShade). */
  if (!gMiniature && !scene3dMeshReserve(out, 5, 12)) return false;
  if (!gMiniature) {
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

    if (!makeTrees(scratch, variant) || !firFill(scratch, variant)) {
      return false;
    }
    dest = treeDest(out, scratch, variant);
    from = dest->vertCount;
    /* A tree that settles into its far crown has its wood in that crown:
       its form for a roof, rim and middle, is the crown without it. */
    if (!scene3dMeshAppendAt(dest,
                             rim && !treeSettles(scratch, variant)
                                 ? &scratch->treeFar[variant]
                                 : &scratch->treeTop[variant],
                             (float)mx + fx, y, (float)my + fz,
                             tree[t].heading, scale, tint)) {
      return false;
    }
    /* Each crown says where its trunk is, so the wind moves it in its
       tree's own time (scene3d.vert.hlsl). */
    for (v = from; v < dest->vertCount; v++) {
      dest->verts[v].tag[0] =
          SCENE3D_MATERIAL_CANOPY +
          SCENE3D_LEAF_ANCHOR(dest->verts[v].pos[0] - ((float)mx + fx),
                              dest->verts[v].pos[2] - ((float)my + fz));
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

  if (ultraOwnTrees(scratch)) {
    return utForest(out, om, mx, my, corner, soft, tint);
  }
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
  if ((gTreeSlots & SCENE3D_TREE_BY_TILE) != 0 && count > 0) {
    tree[0].variant =
        scene3dGroundTreeOfTile(om->tile[mx][my], treeCountOf(gTreeSlots));
  }
  for (t = 0; t < count; t++) {
    unsigned variant = tree[t].variant;
    float fx = tree[t].fx, fz = tree[t].fz;
    Scene3dMesh *dest;
    uint32_t first, whole, v;

    float y = soft != NULL ? softHeightIn(soft, mx, my, fx, fz)
                           : withinSquare(corner, fx, fz);

    if (!makeTrees(scratch, variant) || !firFill(scratch, variant)) {
      return false;
    }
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
    /* So does each vertex of its far crown, so the wind moves the two in
       the same time and nothing jumps where one gives way to the other. */
    for (v = whole; v < dest->vertCount; v++) {
      Scene3dVertex *vert = &dest->verts[v];
      if (SCENE3D_VERTEX_NAMED(vert) &&
          vert->tag[0] == SCENE3D_MATERIAL_LEAVES_FAR) {
        vert->tag[0] += SCENE3D_LEAF_ANCHOR(vert->pos[0] - ((float)mx + fx),
                                            vert->pos[2] - ((float)my + fz));
      }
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

/* Added to what a SCENE3D_MATERIAL_TUFT vertex carries, this has the wind
 * sway it, more the higher it stands over the point it shrinks into: grass,
 * reeds, flowers, ferns and bushes in the miniature look, and never a stone.
 * scene3d.vert.hlsl reads it back. */
#define U_TUFT_SWAY 8.0f

/* ---- ground cover from a skin's pieces ----
 *
 * Each small thing on the ground is of a kind (SCENE3D_COVER_* in
 * scene3d_pieces.h). Where the skin gives a piece for its kind, the piece is
 * put where the built-in would stand, turned and scaled as it would be and
 * coloured as it would be; where it does not, the built-in is built. How
 * many of each kind, how big, how spread out and on what ground are the
 * skin's ways (gCover), which built in change nothing. */

/* Where one thing of ground cover stands, and its colours: its foot, its
 * turn, how much bigger than its piece is made it is, the low, tip and inner
 * colours its classes take, tinted, and how near the eye it is drawn from
 * (0 for as far as the rest, ultraNearOnly). */
typedef struct CoverAt {
  float   x, y, z;
  float   turn;
  float   scale;
  uint8_t low[4], tip[4], inner[4];
  float   drop;
} CoverAt;

/* The colours a capture for Scene3dExport builds in (scene3dGroundCaptureCover),
 * NULL otherwise: what ultraBladeColours gives every blade in place of the
 * grass's. */
static GROUND_THREAD const uint8_t (*gCoverCapture)[3] = NULL;

static bool coverOn(int kind, int ground) {
  return (gCover->kind[kind].grounds & (1u << ground)) != 0u;
}

/* 0..1 from a hash, never 1, apart from hashUnit's bits. */
static float coverUnit(uint32_t h) {
  return (float)((h >> 9) & 0xFFFFu) / 65536.0f;
}

/* How many of a kind stand where the built-in has n: n by the skin's
 * density, a fraction of one more on some squares by hash. */
static int coverCount(int kind, int n, uint32_t h) {
  float d = gCover->kind[kind].density;
  int got;
  if (d == 1.0f) return n;
  got = (int)floorf((float)n * d + coverUnit(h));
  return got < 0 ? 0 : got;
}

/* The odds of one of a kind standing where the built-in's are p. */
static float coverOdds(int kind, float p) {
  float d = gCover->kind[kind].density;
  if (d == 1.0f) return p;
  p *= d;
  return p > 1.0f ? 1.0f : p;
}

/* What the built-in's sizes are times, for a kind whose tallest is `tall`
 * built in: the skin's size, held so that it stands no taller than
 * SCENE3D_COVER_TALLEST. */
static float coverScale(int kind, float tall) {
  float s = gCover->kind[kind].size;
  if (s == 1.0f) return 1.0f;
  if (tall * s > SCENE3D_COVER_TALLEST) s = SCENE3D_COVER_TALLEST / tall;
  return s;
}

/* Where on its square a thing stands, moved in towards the middle or out
 * by the skin's spread, and kept on the square. */
static void coverSpot(int kind, float *fx, float *fz) {
  float sp = gCover->kind[kind].spread;
  if (sp == 1.0f) return;
  *fx = 0.5f + (*fx - 0.5f) * sp;
  *fz = 0.5f + (*fz - 0.5f) * sp;
  if (*fx < 0.02f) *fx = 0.02f;
  if (*fx > 0.98f) *fx = 0.98f;
  if (*fz < 0.02f) *fz = 0.02f;
  if (*fz > 0.98f) *fz = 0.98f;
}

/* Reads variant v of a kind's piece into the build's scratch, once. */
static signed char coverReadOnce(GroundScratch *scratch, int kind, int v) {
  int param = SCENE3D_COVER_PIECE(kind) * SCENE3D_PIECE_VARIANTS + v;
  Scene3dMesh *m = &scratch->cover[kind][v], *r = &scratch->coverRef[kind][v];
  int got, ref;
  uint32_t i;
  float top = 0.0f;
  if (scratch->coverRead[kind][v] != 0) return scratch->coverRead[kind][v];
  scene3dMeshClear(m);
  scene3dMeshClear(r);
  /* No image: a cover piece is drawn in its vertex colours. */
  got = callModel(m, SCENE3D_GLTF_PIECE, param, NULL, NULL);
  ref = callModel(r, SCENE3D_GLTF_PIECE_REF, param, NULL, NULL);
  if (got == MODEL_FAILED || m->vertCount == 0) {
    scratch->coverRead[kind][v] = -1;
  } else if (got == MODEL_WANTED || ref == MODEL_WANTED) {
    scratch->coverRead[kind][v] = 2;
  } else {
    for (i = 0; i < m->vertCount; i++) {
      if (m->verts[i].pos[1] > top) top = m->verts[i].pos[1];
    }
    scratch->coverTop[kind][v] = top > 0.001f ? top : 0.001f;
    scratch->coverRead[kind][v] = 1;
  }
  return scratch->coverRead[kind][v];
}

/* Whether the skin gives a kind's piece for the chunk being built. */
static bool coverGiven(int kind) {
  return gCapture == NULL && pieceGiven(SCENE3D_COVER_PIECE(kind));
}

/* Puts the skin's piece for a kind in at `at`, the variant hash picks: true
 * where the skin gives the kind, and the square builds none of its own
 * there; false where the built-in is to be built. A piece the builder's
 * copies lack for now is left out, and the chunk built again (callModel).
 * *ok goes false where memory ran out. */
static bool coverTake(Scene3dMesh *out, GroundScratch *scratch, int kind,
                      uint32_t hash, const CoverAt *at, bool *ok) {
  int piece = SCENE3D_COVER_PIECE(kind), v;
  signed char state;
  const Scene3dMesh *m, *r;
  float s, c, sn, top;
  bool shades;
  uint32_t i, base;
  if (!coverGiven(kind)) return false;
  v = (int)(hash % (uint32_t)gPieces->variants[piece]);
  state = coverReadOnce(scratch, kind, v);
  if (state < 0) return false;
  if (state == 2) return true;
  m = &scratch->cover[kind][v];
  r = &scratch->coverRef[kind][v];
  shades = r->vertCount == m->vertCount;
  top = scratch->coverTop[kind][v];
  s = at->scale;
  if (top * s > SCENE3D_COVER_TALLEST) s = SCENE3D_COVER_TALLEST / top;
  c = cosf(at->turn);
  sn = sinf(at->turn);
  if (!scene3dMeshReserve(out, m->vertCount, m->indexCount)) {
    *ok = false;
    return true;
  }
  base = out->vertCount;
  for (i = 0; i < m->vertCount; i++) {
    const Scene3dVertex *p = &m->verts[i];
    Scene3dVertex *o = &out->verts[out->vertCount++];
    float px = p->pos[0] * s, pz = p->pos[2] * s;
    float nx = p->normal[0], ny = p->normal[1], nz = p->normal[2], len, up;
    bool sways = gMiniature && SCENE3D_VERTEX_NAMED(p) &&
                 SCENE3D_VERTEX_MATERIAL(p->tag[0]) ==
                     SCENE3D_MATERIAL_TUFT;
    int flags, cls, weather, k;
    bool shows;
    const uint8_t *colour;
    uint8_t mix[3];
    o->pos[0] = at->x + px * c - pz * sn;
    o->pos[1] = at->y + p->pos[1] * s;
    o->pos[2] = at->z + px * sn + pz * c;
    len = sqrtf(nx * nx + ny * ny + nz * nz);
    if (len < 1e-12f) {
      nx = 0.0f;
      ny = 1.0f;
      nz = 0.0f;
      len = 1.0f;
    }
    o->normal[0] = (nx * c - nz * sn) / len;
    o->normal[1] = ny / len;
    o->normal[2] = (nx * sn + nz * c) / len;
    o->uv[0] = SCENE3D_UV_NONE;
    o->uv[1] = at->drop > 0.0f ? -1.0f - at->drop : SCENE3D_UV_NONE;
    up = o->pos[1] - (at->y - 0.02f);
    o->tag[0] = SCENE3D_MATERIAL_TUFT +
                SCENE3D_LEAF_ANCHOR(o->pos[0] - at->x, o->pos[2] - at->z);
    o->tag[1] = (up > 0.0f ? up : 0.0f) + (sways ? U_TUFT_SWAY : 0.0f);
    pieceRefOf(r, shades, i, 0u, &flags, &cls, &weather, &shows);
    if (cls == SCENE3D_PIECE_CLASS_LOW) {
      colour = at->low;
    } else if (cls == SCENE3D_PIECE_CLASS_TIP) {
      colour = at->tip;
    } else if (cls == SCENE3D_PIECE_CLASS_INNER) {
      colour = at->inner;
    } else {
      /* Rise, and team, and a building's class: low at the foot to tip at
         the top. */
      float t = p->pos[1] / top;
      t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
      for (k = 0; k < 3; k++) {
        float mv = (float)at->low[k] +
                   ((float)at->tip[k] - (float)at->low[k]) * t;
        mix[k] = (uint8_t)(mv + 0.5f);
      }
      colour = mix;
    }
    for (k = 0; k < 3; k++) {
      float rgb = (float)p->rgba[k];
      if (shades && cls < SCENE3D_PIECE_CLASSES) {
        /* The class's colour where white was itself, moved towards white or
           black as the part's shade was (addPieceNow). */
        float black = (float)r->verts[i].rgba[k];
        rgb = (float)colour[k] * (rgb - black) / 255.0f + black;
      }
      o->rgba[k] = (uint8_t)(rgb >= 255.0f ? 255.0f : rgb < 0.0f ? 0.0f
                                                             : rgb + 0.5f);
    }
    o->rgba[3] = p->rgba[3];
  }
  for (i = 0; i < m->indexCount; i++) {
    out->indices[out->indexCount++] = base + m->indices[i];
  }
  return true;
}

/* A CoverAt with its foot, turn, scale and two colours, and the third the
 * same as the tip. */
static void coverAt(CoverAt *at, float x, float y, float z, float turn,
                    float scale, const uint8_t low[4], const uint8_t tip[4]) {
  at->x = x;
  at->y = y;
  at->z = z;
  at->turn = turn;
  at->scale = scale;
  memcpy(at->low, low, 4);
  memcpy(at->tip, tip, 4);
  memcpy(at->inner, tip, 4);
  at->drop = 0.0f;
}

/* Things of each kind a skin has grow on ground the built-in has none of
 * them on, at places of their own (coverExtra, after the miniature look's
 * small things). */
static bool coverExtra(Scene3dMesh *out, GroundScratch *scratch, int ground,
                       int mx, int my, const SoftCtx *soft,
                       const float corner[4], const uint8_t tint[4]);

/* The ground a square of this kind is, for its cover; -1 for none. */
static int coverGroundOf(Scene3dGroundKind kind) {
  switch (kind) {
    case SCENE3D_GROUND_GRASS:
      return SCENE3D_COVER_GROUND_GRASS;
    case SCENE3D_GROUND_SWAMP:
      return SCENE3D_COVER_GROUND_SWAMP;
    case SCENE3D_GROUND_FOREST:
      return SCENE3D_COVER_GROUND_FOREST;
    case SCENE3D_GROUND_RUBBLE:
      return SCENE3D_COVER_GROUND_RUBBLE;
    case SCENE3D_GROUND_ROAD:
      return SCENE3D_COVER_GROUND_ROAD;
    case SCENE3D_GROUND_CRATER:
      return SCENE3D_COVER_GROUND_CRATER;
    default:
      return -1;
  }
}

/* Reeds a swamp square has along each of its sides that faces water, when
 * swamps are built as marsh. */
#define MARSH_EDGE_REEDS 2

/* How a swamp square's reeds go when swamps are built as marsh (ambient
 * life on), so that joined swamp squares read as one marsh rather than
 * a stamp to a square: the share of its own reeds it keeps, a half inside
 * the marsh (all eight round it swamp) and all of them elsewhere, and which
 * of its four sides (kEdges' order) face water, a bit each, where it has
 * MARSH_EDGE_REEDS more standing along that side. Only what the player has
 * seen counts: a side on a square never seen faces nothing. */
static float marshReeds(const GroundSquare next[8], unsigned *water) {
  bool inside = true;
  int i;
  *water = 0u;
  for (i = 0; i < 8; i++) {
    Scene3dGroundKind kind = next[i].kind;
    if (kind != SCENE3D_GROUND_SWAMP) inside = false;
    if (i < 4 && (kind == SCENE3D_GROUND_RIVER ||
                  kind == SCENE3D_GROUND_DEEP_SEA ||
                  kind == SCENE3D_GROUND_BOAT)) {
      *water |= 1u << i;
    }
  }
  return inside ? 0.5f : 1.0f;
}

/* Where in its square a reed along side `edge` (kEdges' order) stands: a
 * little in from that side, anywhere along it, by the hash h. */
static void marshEdgeSpot(int edge, uint32_t h, float *fx, float *fz) {
  float along = 0.08f + 0.84f * hashUnit(h >> 13);
  float in = 0.06f + 0.16f * hashUnit(h >> 21);
  if (kEdges[edge].dx == 0) {
    *fx = along;
    *fz = kEdges[edge].dy < 0 ? in : 1.0f - in;
  } else {
    *fz = along;
    *fx = kEdges[edge].dx < 0 ? in : 1.0f - in;
  }
}

/* Has the vertices from `first` on, a reed of the plain look, sway in the
 * wind as the miniature look's do (U_TUFT_SWAY). */
static void marshSway(Scene3dMesh *out, uint32_t first) {
  uint32_t i;
  for (i = first; i < out->vertCount; i++) {
    out->verts[i].tag[1] += U_TUFT_SWAY;
  }
}

/* The small things that stand on open ground, drawn only from close by
 * (SCENE3D_MATERIAL_TUFT): tufts on grass, with a flower here and there,
 * reeds in swamp, and stones at the foot of a cliff. None is as tall as a
 * builder or wide enough to hide a mine, and a square with a mine has none.
 * With the built-in cover, at most twenty one triangles to a square, or
 * thirty three to a swamp square built as marsh with water on every side, and
 * about four on average. */
static bool addGroundDetail(Scene3dMesh *out, GroundScratch *scratch,
                            bool detail, const GroundSquare *mine,
                            const GroundSquare next[8], uint8_t flags,
                            const float corner[4], const SoftCtx *soft,
                            const uint8_t tint[4]) {
  /* Tufts go with grass, reeds with swamp and stones with rock. */
  const Rgb kTuftLowBuiltIn = PALRGB(PLAIN_TUFT_LOW);
  const Rgb kTuftTipBuiltIn = PALRGB(PLAIN_TUFT_TIP);
  const Rgb kReedLowBuiltIn = PALRGB(PLAIN_REED_LOW);
  const Rgb kReedTipBuiltIn = PALRGB(PLAIN_REED_TIP);
  const Rgb kStoneBuiltIn = PALRGB(PLAIN_STONE);
  const Rgb kPetal[3] = { PALRGB(PLAIN_PETAL_WHITE), PALRGB(PLAIN_PETAL_YELLOW),
                          PALRGB(PLAIN_PETAL_MAUVE) };
  Rgb tuftLowRgb, tuftTipRgb, reedLowRgb, reedTipRgb, stoneRgb;
  int mx = mine->mx, my = mine->my;
  uint32_t h = hashSquare(mx, my, 53u);
  uint8_t low[4], tip[4];
  bool ok = true;
  int count, i;
  CoverAt at;

  if (!detail || (flags & OVERVIEW_F_MINE) != 0) return true;
  follow(tuftLowRgb, kTuftLowBuiltIn, kBuiltIn.grass, gColours->grass);
  follow(tuftTipRgb, kTuftTipBuiltIn, kBuiltIn.grass, gColours->grass);
  follow(reedLowRgb, kReedLowBuiltIn, kBuiltIn.swamp, gColours->swamp);
  follow(reedTipRgb, kReedTipBuiltIn, kBuiltIn.swamp, gColours->swamp);
  follow(stoneRgb, kStoneBuiltIn, kBuiltIn.rock, gColours->rock);
#define DETAIL_Y(fx, fz)                                         \
  (soft != NULL ? softHeightIn(soft, mx, my, (fx), (fz))         \
                : withinSquare(corner, (fx), (fz)))
  if (mine->kind == SCENE3D_GROUND_SWAMP &&
      coverOn(SCENE3D_COVER_REED, SCENE3D_COVER_GROUND_SWAMP)) {
    /* Reeds: on two squares in three, a clump of two or three. As marsh,
       on one square in three inside it, and more along water. */
    float sc = coverScale(SCENE3D_COVER_REED, 0.22f);
    unsigned water = 0u;
    float share = scratch->marsh ? marshReeds(next, &water) : 1.0f;
    int edge = 0, edges = 0;
    if (hashUnit(h) > coverOdds(SCENE3D_COVER_REED, 0.66f) * share) {
      count = 0;
    } else {
      count = coverCount(SCENE3D_COVER_REED, 2 + (int)((h >> 9) & 1u), h);
    }
    for (i = 0; i < 4; i++) {
      if (water & (1u << i)) edges += MARSH_EDGE_REEDS;
    }
    for (i = 0; i < count + edges && ok; i++) {
      uint32_t hr = hashSquare(mx, my, 59u + (uint32_t)i);
      float fx = 0.2f + 0.6f * hashUnit(h >> 3) + (hashUnit(hr) - 0.5f) * 0.16f;
      float fz = 0.2f + 0.6f * hashUnit(h >> 7) + (hashUnit(hr >> 6) - 0.5f) * 0.16f;
      float tall = (0.14f + 0.08f * hashUnit(hr >> 11)) * sc;
      uint32_t first = out->vertCount;
      if (i >= count) {
        while (!(water & (1u << edge))) edge++;
        marshEdgeSpot(edge, hr, &fx, &fz);
        tall *= 1.15f;
        if ((i - count) % MARSH_EDGE_REEDS == MARSH_EDGE_REEDS - 1) edge++;
      }
      coverSpot(SCENE3D_COVER_REED, &fx, &fz);
      shaded(low, reedLowRgb, 0.9f + 0.2f * hashUnit(hr >> 3), tint);
      shaded(tip, reedTipRgb, 0.9f + 0.2f * hashUnit(hr >> 9), tint);
      coverAt(&at, (float)mx + fx, DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hr) * PI_F,
              tall / scene3dCoverNominal(SCENE3D_COVER_REED), low, tip);
      if (coverTake(out, scratch, SCENE3D_COVER_REED, hr, &at, &ok)) {
        continue;
      }
      ok = addSpike(out, (float)mx + fx, DETAIL_Y(fx, fz), (float)my + fz,
                    0.026f * sc, tall, (hashUnit(hr >> 4) - 0.5f) * 0.07f,
                    (hashUnit(hr >> 8) - 0.5f) * 0.07f, hashUnit(hr) * PI_F,
                    low, tip);
      if (ok && scratch->marsh) marshSway(out, first);
    }
  } else if (mine->kind == SCENE3D_GROUND_GRASS) {
    /* Stones where a neighbour stands a cliff above. */
    float sc = coverScale(SCENE3D_COVER_STONE, 0.085f * 0.9f);
    for (i = 0; i < 4 && ok &&
                coverOn(SCENE3D_COVER_STONE, SCENE3D_COVER_GROUND_GRASS);
         i++) {
      uint32_t hs = hashSquare(mx, my, 67u + (uint32_t)i);
      float fx, fz, size;
      if (next[i].kind == SCENE3D_GROUND_UNSEEN ||
          next[i].height - mine->height <= SCENE3D_CLIFF_STEP ||
          hashUnit(hs) > coverOdds(SCENE3D_COVER_STONE, 0.6f)) {
        continue;
      }
      fx = 0.5f + (float)kEdges[i].dx * 0.24f + (hashUnit(hs >> 4) - 0.5f) * 0.4f *
                                                    (kEdges[i].dx == 0 ? 1.0f : 0.2f);
      fz = 0.5f + (float)kEdges[i].dy * 0.24f + (hashUnit(hs >> 8) - 0.5f) * 0.4f *
                                                    (kEdges[i].dy == 0 ? 1.0f : 0.2f);
      coverSpot(SCENE3D_COVER_STONE, &fx, &fz);
      size = (0.045f + 0.04f * hashUnit(hs >> 12)) * sc;
      shaded(low, stoneRgb, 0.78f + 0.2f * hashUnit(hs >> 2), tint);
      shaded(tip, stoneRgb, 1.0f + 0.12f * hashUnit(hs >> 6), tint);
      coverAt(&at, (float)mx + fx, DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hs) * PI_F,
              size / scene3dCoverNominal(SCENE3D_COVER_STONE), low, tip);
      if (coverTake(out, scratch, SCENE3D_COVER_STONE, hs, &at, &ok)) continue;
      ok = addSpike(out, (float)mx + fx, DETAIL_Y(fx, fz), (float)my + fz,
                    size, size * 0.9f, size * 0.3f, 0.0f, hashUnit(hs) * PI_F,
                    low, tip);
    }
    /* Tufts: on one square in three, three blades that lean apart. */
    if (coverOn(SCENE3D_COVER_TUFT, SCENE3D_COVER_GROUND_GRASS) &&
        hashUnit(h) < coverOdds(SCENE3D_COVER_TUFT, 0.34f)) {
      uint32_t ht = hashSquare(mx, my, 71u);
      float fx = 0.14f + 0.72f * hashUnit(ht);
      float fz = 0.14f + 0.72f * hashUnit(ht >> 7);
      float y, tall, turn;
      float sc = coverScale(SCENE3D_COVER_TUFT, 0.18f);
      coverSpot(SCENE3D_COVER_TUFT, &fx, &fz);
      y = DETAIL_Y(fx, fz);
      tall = (0.11f + 0.07f * hashUnit(ht >> 11)) * sc;
      turn = hashUnit(ht >> 5) * 2.0f * PI_F;
      shaded(low, tuftLowRgb, 0.9f + 0.2f * hashUnit(ht >> 3), tint);
      shaded(tip, tuftTipRgb, 0.9f + 0.2f * hashUnit(ht >> 9), tint);
      coverAt(&at, (float)mx + fx, y, (float)my + fz, turn,
              tall / scene3dCoverNominal(SCENE3D_COVER_TUFT), low, tip);
      if (!coverTake(out, scratch, SCENE3D_COVER_TUFT, ht, &at, &ok)) {
        for (i = 0; i < 3 && ok; i++) {
          float a = turn + (float)i * 2.1f;
          ok = addSpike(out, (float)mx + fx + cosf(a) * 0.03f * sc, y,
                        (float)my + fz + sinf(a) * 0.04f * sc, 0.045f * sc,
                        tall * (i == 0 ? 1.0f : 0.78f), cosf(a) * 0.09f * sc,
                        sinf(a) * 0.09f * sc, a, low, tip);
        }
      }
    } else if (coverOn(SCENE3D_COVER_FLOWER, SCENE3D_COVER_GROUND_GRASS) &&
               hashUnit(h) > (gCover->kind[SCENE3D_COVER_FLOWER].density == 1.0f
                                  ? 0.93f
                                  : 1.0f - coverOdds(SCENE3D_COVER_FLOWER,
                                                     0.07f))) {
      /* A flower: a stalk with a small pale head. */
      float fx = 0.15f + 0.7f * hashUnit(h >> 4);
      float fz = 0.15f + 0.7f * hashUnit(h >> 10);
      float y, sc = coverScale(SCENE3D_COVER_FLOWER, 0.105f);
      coverSpot(SCENE3D_COVER_FLOWER, &fx, &fz);
      y = DETAIL_Y(fx, fz);
      shaded(low, tuftLowRgb, 1.0f, tint);
      shaded(tip, kPetal[(h >> 13) % 3u], 1.0f, tint);
      coverAt(&at, (float)mx + fx, y, (float)my + fz,
              hashUnit(h >> 16) * 2.0f * PI_F,
              0.08f * sc / scene3dCoverNominal(SCENE3D_COVER_FLOWER), low, tip);
      if (!coverTake(out, scratch, SCENE3D_COVER_FLOWER, h, &at, &ok)) {
        ok = addSpike(out, (float)mx + fx, y, (float)my + fz, 0.014f * sc,
                      0.08f * sc, 0.0f, 0.0f, 0.0f, low, low) &&
             addSpike(out, (float)mx + fx, y + 0.065f * sc, (float)my + fz,
                      0.045f * sc, 0.04f * sc, 0.0f, 0.0f, 0.5f, tip, tip);
      }
    }
  }
  {
    int ground = coverGroundOf(mine->kind);
    if (ok && ground >= 0) {
      ok = coverExtra(out, scratch, ground, mx, my, soft, corner, tint);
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

/* The water a boat or a mine moored on the square mine rides at ultra
 * quality, as the drawer shows it at the square's middle: how far out into
 * open sea it is, water[0], and how much of it is the sea's, water[1]
 * (scene3dSwellSeaOf, scene3dSwellOpenOf). depth is how far the bed lies
 * under the surface there. A boat rides the water round it. */
static void swellWater(const GroundSquare *mine, const GroundSquare next[8],
                       float depth, float water[2]) {
  int seaBeside = 0, waterBeside = 0, i;
  for (i = 0; i < 8; i++) {
    if (next[i].kind == SCENE3D_GROUND_UNSEEN || !isWater(next[i].kind)) {
      continue;
    }
    waterBeside++;
    if (next[i].kind == SCENE3D_GROUND_DEEP_SEA) seaBeside++;
  }
  water[1] = scene3dSwellSeaOf(mine->kind == SCENE3D_GROUND_DEEP_SEA,
                               mine->kind == SCENE3D_GROUND_BOAT, seaBeside,
                               waterBeside);
  /* A boat's square is drawn as river; the sea round it lies deeper. */
  if (mine->kind == SCENE3D_GROUND_BOAT) {
    depth += (SCENE3D_SEA_DEPTH - SCENE3D_RIVER_DEPTH) * water[1];
  }
  water[0] = scene3dSwellOpenOf(
      water[1],
      gShore ? shoreDistance((float)mine->mx + 0.5f, (float)mine->my + 0.5f)
             : -1.0f,
      depth);
}

/* Marks the vertices of dest from first on for the vertex shader to ride
 * the swell of water (swellWater) at ultra quality, turning about the
 * middle of the square (mx, my) (scene3dSwellMark). */
static void swellMarkFrom(Scene3dMesh *dest, uint32_t first, int mx, int my,
                          const float water[2]) {
  uint32_t i;
  for (i = first; i < dest->vertCount; i++) {
    Scene3dVertex *v = &dest->verts[i];
    v->tag[0] = scene3dSwellMark(v->tag[0], v->pos[0], v->pos[2], mx, my,
                                 water[0], water[1]);
  }
}

/* A boat moored on its square, as addModel puts it there, with its vertices
 * marked for the vertex shader to ride the swell of water (swellWater) at
 * ultra quality, turning about the square's middle (scene3dSwellMark). */
static bool addBoat(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                    const float corner[4], float centreY, float heading,
                    const float water[2], const uint8_t tint[4]) {
  unsigned image = 0;
  Scene3dMesh *dest;
  uint32_t first;
  scene3dMeshClear(&scratch->one);
  if (!buildItemModel(&scratch->one, SCENE3D_MODEL_BOAT, 0, NULL,
                      scratch->images != NULL ? &image : NULL)) {
    return false;
  }
  dest = itemDest(out, scratch, &scratch->one, &image);
  first = dest->vertCount;
  if (!appendOnSlope(dest, &scratch->one, mx, my, corner, centreY, heading,
                     tint)) {
    return false;
  }
  swellMarkFrom(dest, first, mx, my, water);
  return true;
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

/* The triangles from index `from` up to `to` of mesh that are a square's own
 * surface, built before anything is put on it: what a mine's sign is laid
 * over. */
typedef struct GroundSpan {
  const Scene3dMesh *mesh;
  uint32_t           from, to;
} GroundSpan;

/* A mine model's sign lies flat under this height. */
#define MINE_SIGN_TOP 0.03f
/* How steep a slope the sign keeps its height over, measured square to the
 * ground: on a steeper one it is raised as on this one, the up part of the
 * ground's normal there. */
#define MINE_SIGN_STEEPEST 0.35f

static bool vertUnlit(const Scene3dVertex *v) {
  return v->normal[0] == 0.0f && v->normal[1] == 0.0f && v->normal[2] == 0.0f;
}

/* Whether triangle t of a mine model is part of its sign, the classic view's
 * cross: unlit and lying level just over the ground. */
static bool mineSignTri(const Scene3dMesh *m, uint32_t t) {
  const Scene3dVertex *a = &m->verts[m->indices[t]];
  const Scene3dVertex *b = &m->verts[m->indices[t + 1]];
  const Scene3dVertex *c = &m->verts[m->indices[t + 2]];
  return vertUnlit(a) && vertUnlit(b) && vertUnlit(c) &&
         a->pos[1] < MINE_SIGN_TOP && b->pos[1] < MINE_SIGN_TOP &&
         c->pos[1] < MINE_SIGN_TOP && fabsf(a->pos[1] - b->pos[1]) < 1e-4f &&
         fabsf(a->pos[1] - c->pos[1]) < 1e-4f;
}

/* Copies the triangles of model that are its sign into sign and the rest
 * into rest, each with only the vertices it uses. */
static bool splitMine(const Scene3dMesh *model, Scene3dMesh *sign,
                      Scene3dMesh *rest) {
  uint32_t *where[2];
  Scene3dMesh *to[2];
  uint32_t t;
  int k;
  bool ok = true;

  scene3dMeshClear(sign);
  scene3dMeshClear(rest);
  if (model->vertCount == 0) return true;
  to[0] = rest;
  to[1] = sign;
  where[0] = (uint32_t *)malloc(model->vertCount * sizeof(uint32_t));
  where[1] = (uint32_t *)malloc(model->vertCount * sizeof(uint32_t));
  ok = where[0] != NULL && where[1] != NULL &&
       scene3dMeshReserve(sign, model->vertCount, model->indexCount) &&
       scene3dMeshReserve(rest, model->vertCount, model->indexCount);
  if (ok) {
    memset(where[0], 0xFF, model->vertCount * sizeof(uint32_t));
    memset(where[1], 0xFF, model->vertCount * sizeof(uint32_t));
  }
  for (t = 0; ok && t + 2 < model->indexCount; t += 3) {
    int part = mineSignTri(model, t) ? 1 : 0;
    Scene3dMesh *m = to[part];
    for (k = 0; k < 3; k++) {
      uint32_t v = model->indices[t + (uint32_t)k];
      if (where[part][v] == 0xFFFFFFFFu) {
        where[part][v] = m->vertCount;
        m->verts[m->vertCount++] = model->verts[v];
      }
      m->indices[m->indexCount++] = where[part][v];
    }
  }
  free(where[0]);
  free(where[1]);
  return ok;
}

/* Where (x, z) lies in the triangle a, b, c seen from above: its weights for
 * b and c (that of a is what is left), against d, the triangle's doubled
 * area there (triArea2). */
static void triWeights(const float a[3], const float b[3], const float c[3],
                       float d, float x, float z, float w[3]) {
  w[1] = ((c[2] - a[2]) * (x - a[0]) - (c[0] - a[0]) * (z - a[2])) / d;
  w[2] = ((b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0])) / d;
  w[0] = 1.0f - w[1] - w[2];
}

static float triArea2(const float a[3], const float b[3], const float c[3]) {
  return (b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0]);
}

#define SIGN_CLIP_MAX 9

/* Whether triangle t of a square's surface is the water lying over its
 * ground (softWater), which alone is drawn less than solid. */
static bool spanWater(const Scene3dMesh *m, uint32_t t) {
  return m->verts[m->indices[t]].rgba[3] < 255;
}

/* Cuts the polygon in[] (x, z pairs, n of them) to the side of the line
 * from e0 to e1 that `side` (+1 or -1) names, into out[]; returns how many
 * points are left. */
static int clipSide(const float in[][2], int n, const float e0[3],
                    const float e1[3], float side, float out[][2]) {
  int i, count = 0;
  for (i = 0; i < n; i++) {
    const float *p = in[i], *q = in[(i + 1) % n];
    float dp = side * ((e1[0] - e0[0]) * (p[1] - e0[2]) -
                       (e1[2] - e0[2]) * (p[0] - e0[0]));
    float dq = side * ((e1[0] - e0[0]) * (q[1] - e0[2]) -
                       (e1[2] - e0[2]) * (q[0] - e0[0]));
    if (dp >= 0.0f && count < SIGN_CLIP_MAX) {
      out[count][0] = p[0];
      out[count][1] = p[1];
      count++;
    }
    if ((dp >= 0.0f) != (dq >= 0.0f) && count < SIGN_CLIP_MAX) {
      float f = dp / (dp - dq);
      out[count][0] = p[0] + (q[0] - p[0]) * f;
      out[count][1] = p[1] + (q[1] - p[1]) * f;
      count++;
    }
  }
  return count;
}

/* One of a sign's triangles as laySign lays it: its vertices, where they
 * fall on the map, and its doubled area seen from above. */
typedef struct SignTri {
  const Scene3dVertex *v[3];
  float                at[3][3];
  float                area2;
} SignTri;

/* A triangle of the ground, copied, since the sign may be laid into the
 * mesh it comes from, which can move as it grows; and its doubled area seen
 * from above. */
typedef struct SpanTri {
  float        p[3][3];
  float        area2;
  float        rise; /* the up part of its normal, at least
                        MINE_SIGN_STEEPEST */
} SpanTri;

static void spanTri(const Scene3dMesh *g, uint32_t u, SpanTri *t) {
  float e1[3], e2[3], n[3], len;
  int k;
  for (k = 0; k < 3; k++) {
    memcpy(t->p[k], g->verts[g->indices[u + (uint32_t)k]].pos,
           sizeof(t->p[k]));
  }
  t->area2 = triArea2(t->p[0], t->p[1], t->p[2]);
  for (k = 0; k < 3; k++) {
    e1[k] = t->p[1][k] - t->p[0][k];
    e2[k] = t->p[2][k] - t->p[0][k];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  t->rise = len > 0.0f ? fabsf(n[1]) / len : 1.0f;
  if (t->rise < MINE_SIGN_STEEPEST) t->rise = MINE_SIGN_STEEPEST;
}

/* The height of triangle t's plane at (x, z). */
static float spanTriY(const SpanTri *t, float x, float z) {
  float w[3];
  triWeights(t->p[0], t->p[1], t->p[2], t->area2, x, z, w);
  return w[0] * t->p[0][1] + w[1] * t->p[1][1] + w[2] * t->p[2][1];
}

/* Whether the boxes round triangle t and the points of poly seen from
 * above miss each other. */
static bool spanTriMisses(const SpanTri *t, const float poly[][2], int n) {
  float x0 = poly[0][0], x1 = poly[0][0], z0 = poly[0][1], z1 = poly[0][1];
  int i;
  for (i = 1; i < n; i++) {
    x0 = fminf(x0, poly[i][0]);
    x1 = fmaxf(x1, poly[i][0]);
    z0 = fminf(z0, poly[i][1]);
    z1 = fmaxf(z1, poly[i][1]);
  }
  return x1 < fminf(t->p[0][0], fminf(t->p[1][0], t->p[2][0])) ||
         x0 > fmaxf(t->p[0][0], fmaxf(t->p[1][0], t->p[2][0])) ||
         z1 < fminf(t->p[0][2], fminf(t->p[1][2], t->p[2][2])) ||
         z0 > fmaxf(t->p[0][2], fmaxf(t->p[1][2], t->p[2][2]));
}

/* Cuts poly (n points) to triangle t into out; returns how many points are
 * left. */
static int clipToTri(const float poly[][2], int n, const SpanTri *t,
                     float out[][2]) {
  float mid[SIGN_CLIP_MAX][2];
  float side = t->area2 > 0.0f ? 1.0f : -1.0f;
  n = clipSide(poly, n, t->p[0], t->p[1], side, out);
  n = clipSide((const float (*)[2])out, n, t->p[1], t->p[2], side, mid);
  return clipSide((const float (*)[2])mid, n, t->p[2], t->p[0], side, out);
}

static float polyArea2(const float poly[][2], int n) {
  float area = 0.0f;
  int i;
  for (i = 1; i + 1 < n; i++) {
    area += (poly[i][0] - poly[0][0]) * (poly[i + 1][1] - poly[0][1]) -
            (poly[i][1] - poly[0][1]) * (poly[i + 1][0] - poly[0][0]);
  }
  return fabsf(area);
}

/* Adds the piece poly (n points) of sign triangle st that lies over ground
 * triangle gt to dest, at the sign's own height over the ground there,
 * raised by how steep the ground is, or over the water triangle wt where
 * that lies higher. */
static bool signPiece(Scene3dMesh *dest, const float poly[][2], int n,
                      const SignTri *st, const SpanTri *gt, const SpanTri *wt,
                      const uint8_t tint[4]) {
  uint32_t base;
  int i, c;
  if (!scene3dMeshReserve(dest, (uint32_t)n, (uint32_t)(n - 2) * 3)) {
    return false;
  }
  base = dest->vertCount;
  for (i = 0; i < n; i++) {
    Scene3dVertex *o = &dest->verts[dest->vertCount++];
    float sw[3], lift, y;
    triWeights(st->at[0], st->at[1], st->at[2], st->area2, poly[i][0],
               poly[i][1], sw);
    lift = sw[0] * st->at[0][1] + sw[1] * st->at[1][1] + sw[2] * st->at[2][1];
    y = spanTriY(gt, poly[i][0], poly[i][1]) + lift / gt->rise;
    if (wt != NULL) y = fmaxf(y, spanTriY(wt, poly[i][0], poly[i][1]) + lift);
    *o = *st->v[0];
    o->pos[0] = poly[i][0];
    o->pos[1] = y;
    o->pos[2] = poly[i][1];
    for (c = 0; c < 2; c++) {
      o->uv[c] = sw[0] * st->v[0]->uv[c] + sw[1] * st->v[1]->uv[c] +
                 sw[2] * st->v[2]->uv[c];
    }
    for (c = 0; c < 4; c++) {
      float col = sw[0] * (float)st->v[0]->rgba[c] +
                  sw[1] * (float)st->v[1]->rgba[c] +
                  sw[2] * (float)st->v[2]->rgba[c];
      unsigned v = col <= 0.0f    ? 0u
                   : col >= 255.0f ? 255u
                                   : (unsigned)(col + 0.5f);
      if (tint != NULL) v = (v * tint[c] + 127u) / 255u;
      o->rgba[c] = (uint8_t)v;
    }
  }
  /* Cutting keeps the way round the sign's own triangle runs, and so which
     way it faces. */
  for (i = 1; i + 1 < n; i++) {
    dest->indices[dest->indexCount++] = base;
    dest->indices[dest->indexCount++] = base + (uint32_t)i;
    dest->indices[dest->indexCount++] = base + (uint32_t)(i + 1);
  }
  return true;
}

/* How far the sign's piece st, laid over ground triangle gt, lies over the
 * water triangle wt at (x, z) when laid on the ground: below 0 where the
 * water is the higher. */
static float signOverWater(const SignTri *st, const SpanTri *gt,
                           const SpanTri *wt, float x, float z) {
  float sw[3], lift;
  triWeights(st->at[0], st->at[1], st->at[2], st->area2, x, z, sw);
  lift = sw[0] * st->at[0][1] + sw[1] * st->at[1][1] + sw[2] * st->at[2][1];
  return spanTriY(gt, x, z) + lift / gt->rise - spanTriY(wt, x, z) - lift;
}

/* Adds the piece poly of the sign over ground triangle gt and water
 * triangle wt, split where the ground comes up through the water, so that
 * each part lies wholly on the one or the other: a part lying on both,
 * bent along that line, would be drawn flat between its corners, and cut
 * up through the narrower bar lying over it. */
static bool signPieceWet(Scene3dMesh *dest, const float poly[][2], int n,
                         const SignTri *st, const SpanTri *gt,
                         const SpanTri *wt, const uint8_t tint[4]) {
  float part[SIGN_CLIP_MAX][2], d[SIGN_CLIP_MAX];
  int side, i, count;
  bool ok = true;
  for (i = 0; i < n; i++) {
    d[i] = signOverWater(st, gt, wt, poly[i][0], poly[i][1]);
  }
  for (side = 0; side < 2 && ok; side++) {
    float want = side == 0 ? 1.0f : -1.0f;
    count = 0;
    for (i = 0; i < n; i++) {
      int j = (i + 1) % n;
      float a = want * d[i], b = want * d[j];
      if (a >= 0.0f && count < SIGN_CLIP_MAX) {
        part[count][0] = poly[i][0];
        part[count][1] = poly[i][1];
        count++;
      }
      if ((a >= 0.0f) != (b >= 0.0f) && count < SIGN_CLIP_MAX) {
        float f = a / (a - b);
        part[count][0] = poly[i][0] + (poly[j][0] - poly[i][0]) * f;
        part[count][1] = poly[i][1] + (poly[j][1] - poly[i][1]) * f;
        count++;
      }
    }
    if (count >= 3 && polyArea2((const float (*)[2])part, count) > 1e-9f) {
      ok = signPiece(dest, (const float (*)[2])part, count, st, gt, wt, tint);
    }
  }
  return ok;
}

/* Lays the mine's sign (sign, in the model's own place about the square's
 * middle) over the triangles of the square's
 * ground in span: each of its triangles cut along the ground's, so that it
 * follows every fold of the ground at the height it has over a level floor
 * in the model, raised more where the ground is steep. Where the ground
 * goes down under the water in the square, it lies on the water there, cut
 * along the water's triangles too, so that no part of it dips under the
 * water between its corners. False, with nothing added to dest, where the
 * ground in span does not lie once under the whole sign; *ok false where
 * there was no room for it. */
static bool laySign(Scene3dMesh *dest, const Scene3dMesh *sign, int mx,
                    int my, const GroundSpan *span, const uint8_t tint[4],
                    bool *ok) {
  const Scene3dMesh *g = span->mesh;
  uint32_t keepVerts = dest->vertCount, keepIndices = dest->indexCount;
  float wanted = 0.0f, laid = 0.0f;
  uint32_t t, u, w;

  *ok = true;
  for (t = 0; t + 2 < sign->indexCount && *ok; t += 3) {
    SignTri st;
    float shape[3][2];
    int k;
    for (k = 0; k < 3; k++) {
      st.v[k] = &sign->verts[sign->indices[t + (uint32_t)k]];
      st.at[k][0] = st.v[k]->pos[0] + (float)mx + 0.5f;
      st.at[k][1] = st.v[k]->pos[1];
      st.at[k][2] = st.v[k]->pos[2] + (float)my + 0.5f;
      shape[k][0] = st.at[k][0];
      shape[k][1] = st.at[k][2];
    }
    st.area2 = triArea2(st.at[0], st.at[1], st.at[2]);
    if (fabsf(st.area2) < 1e-9f) continue;
    wanted += fabsf(st.area2);
    for (u = span->from; u + 2 < span->to && *ok; u += 3) {
      float cut[SIGN_CLIP_MAX][2], wet[SIGN_CLIP_MAX][2];
      float area, under = 0.0f;
      SpanTri gt;
      int count;
      if (spanWater(g, u)) continue;
      spanTri(g, u, &gt);
      if (fabsf(gt.area2) < 1e-9f) continue;
      if (spanTriMisses(&gt, (const float (*)[2])shape, 3)) continue;
      count = clipToTri((const float (*)[2])shape, 3, &gt, cut);
      if (count < 3) continue;
      area = polyArea2((const float (*)[2])cut, count);
      if (area < 1e-9f) continue;
      laid += area;
      /* The water over it. Water lies over whole pieces of a square's
         ground, so the parts of it cut to each water triangle make up the
         piece. */
      for (w = span->from; w + 2 < span->to && *ok; w += 3) {
        SpanTri wt;
        int wn;
        if (!spanWater(g, w)) continue;
        spanTri(g, w, &wt);
        if (fabsf(wt.area2) < 1e-9f) continue;
        if (spanTriMisses(&wt, (const float (*)[2])cut, count)) continue;
        wn = clipToTri((const float (*)[2])cut, count, &wt, wet);
        if (wn < 3 || polyArea2((const float (*)[2])wet, wn) < 1e-9f) continue;
        under += polyArea2((const float (*)[2])wet, wn);
        *ok = signPieceWet(dest, (const float (*)[2])wet, wn, &st, &gt, &wt,
                           tint);
      }
      if (*ok && under < area * 0.999f) {
        /* Dry, or not all of it under water: the piece on the ground, under
           any parts of it laid on the water. */
        *ok = signPiece(dest, (const float (*)[2])cut, count, &st, &gt, NULL,
                        tint);
      }
    }
  }
  if (*ok && wanted > 0.0f && fabsf(laid - wanted) <= 0.02f * wanted) {
    return true;
  }
  dest->vertCount = keepVerts;
  dest->indexCount = keepIndices;
  return false;
}

/* How far up a triangle of what lies heaped on the ground must face, the up
 * part of its normal, for a mine's sign to be laid over it. */
#define MINE_SIGN_FACING_UP 0.25f

/* Lays the sign as laySign does over the triangles in span that
 * face up and lie over it, and nowhere else: over what lies heaped on the
 * square's ground, such as the masonry of a rubble square, which would
 * otherwise cover it. */
static bool laySignOver(Scene3dMesh *dest, const Scene3dMesh *sign, int mx,
                        int my, const GroundSpan *span,
                        const uint8_t tint[4]) {
  const Scene3dMesh *g = span->mesh;
  uint32_t t, u;
  bool ok = true;

  for (t = 0; t + 2 < sign->indexCount && ok; t += 3) {
    SignTri st;
    float shape[3][2];
    int k;
    for (k = 0; k < 3; k++) {
      st.v[k] = &sign->verts[sign->indices[t + (uint32_t)k]];
      st.at[k][0] = st.v[k]->pos[0] + (float)mx + 0.5f;
      st.at[k][1] = st.v[k]->pos[1];
      st.at[k][2] = st.v[k]->pos[2] + (float)my + 0.5f;
      shape[k][0] = st.at[k][0];
      shape[k][1] = st.at[k][2];
    }
    st.area2 = triArea2(st.at[0], st.at[1], st.at[2]);
    if (fabsf(st.area2) < 1e-9f) continue;
    for (u = span->from; u + 2 < span->to && ok; u += 3) {
      float vn[3] = { 0.0f, 0.0f, 0.0f }, cut[SIGN_CLIP_MAX][2];
      float e1[3], e2[3], face[3], len;
      SpanTri gt;
      int count, c;
      spanTri(g, u, &gt);
      if (fabsf(gt.area2) < 1e-9f) continue;
      /* Facing up: the triangle's own direction, turned the way its
         vertices' normals say its outside is. */
      for (k = 0; k < 3; k++) {
        const float *n = g->verts[g->indices[u + (uint32_t)k]].normal;
        for (c = 0; c < 3; c++) vn[c] += n[c];
      }
      for (c = 0; c < 3; c++) {
        e1[c] = gt.p[1][c] - gt.p[0][c];
        e2[c] = gt.p[2][c] - gt.p[0][c];
      }
      face[0] = e1[1] * e2[2] - e1[2] * e2[1];
      face[1] = e1[2] * e2[0] - e1[0] * e2[2];
      face[2] = e1[0] * e2[1] - e1[1] * e2[0];
      len = sqrtf(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
      if (face[0] * vn[0] + face[1] * vn[1] + face[2] * vn[2] < 0.0f) {
        face[1] = -face[1];
      }
      if (len <= 0.0f || face[1] < MINE_SIGN_FACING_UP * len) continue;
      if (spanTriMisses(&gt, (const float (*)[2])shape, 3)) continue;
      count = clipToTri((const float (*)[2])shape, 3, &gt, cut);
      if (count < 3 || polyArea2((const float (*)[2])cut, count) < 1e-9f) {
        continue;
      }
      ok = signPiece(dest, (const float (*)[2])cut, count, &st, &gt, NULL,
                     tint);
    }
  }
  return ok;
}

/* The height of the ground in span at the square's middle, where it has
 * any there: in a crater, the bottom of its dish. */
static bool spanMiddle(const GroundSpan *span, int mx, int my, float *y) {
  const Scene3dMesh *g = span->mesh;
  float x = (float)mx + 0.5f, z = (float)my + 0.5f;
  bool found = false;
  uint32_t u;
  for (u = span->from; u + 2 < span->to; u += 3) {
    SpanTri t;
    float w[3], at;
    if (spanWater(g, u)) continue;
    spanTri(g, u, &t);
    if (fabsf(t.area2) < 1e-9f) continue;
    triWeights(t.p[0], t.p[1], t.p[2], t.area2, x, z, w);
    if (w[0] < -1e-4f || w[1] < -1e-4f || w[2] < -1e-4f) continue;
    at = w[0] * t.p[0][1] + w[1] * t.p[1][1] + w[2] * t.p[2][1];
    if (!found || at > *y) *y = at;
    found = true;
  }
  return found;
}

/* Whether the ground in span is all the one plane the model is stood on
 * (appendOnSlope with corner and centreY) and dry: most squares, where the
 * whole model is placed as it is, sign and all. */
static bool signOnPlane(const GroundSpan *span, int mx, int my,
                        const float corner[4], float centreY) {
  const Scene3dMesh *g = span->mesh;
  float eastward = (corner[NE] + corner[SE] - corner[NW] - corner[SW]) * 0.5f;
  float southward = (corner[SW] + corner[SE] - corner[NW] - corner[NE]) * 0.5f;
  uint32_t u;
  int k;
  for (u = span->from; u + 2 < span->to; u += 3) {
    if (spanWater(g, u)) return false;
    for (k = 0; k < 3; k++) {
      const float *p = g->verts[g->indices[u + (uint32_t)k]].pos;
      float y = centreY + eastward * (p[0] - (float)mx - 0.5f) +
                southward * (p[2] - (float)my - 0.5f);
      if (fabsf(p[1] - y) > 1e-4f) return false;
    }
  }
  return true;
}


/* Places the chunk's mine on the square, built the first time the chunk
 * has one. One lying in a river or the sea (afloat) rides the swell of
 * water (swellWater) at ultra quality as a moored boat does, turning about
 * the square's middle. One on land with lie, the triangles of the square's
 * ground, that are not the one plane corner gives (signOnPlane), as where
 * the ground rounds over into a bank or down into a crater, has its sign
 * laid over them (laySign) and over what lies heaped on them (heap,
 * laySignOver), and the rest stood on that plane. */
static bool addMine(Scene3dMesh *out, GroundScratch *scratch, int mx, int my,
                    const float corner[4], float centreY, bool afloat,
                    const float water[2], const uint8_t tint[4],
                    const GroundSpan *lie, const GroundSpan *heap) {
  Scene3dMesh *dest;
  uint32_t first;
  unsigned image;
  bool laid = false, ok = true;
  if (!scratch->haveMine) {
    scratch->mineImage = 0;
    if (!buildItemModel(&scratch->mine, SCENE3D_MODEL_MINE, 0, NULL,
                        scratch->images != NULL ? &scratch->mineImage
                                                : NULL)) {
      return false;
    }
    scratch->haveMine = true;
    if (!splitMine(&scratch->mine, &scratch->mineSign, &scratch->mineRest)) {
      return false;
    }
  }
  image = scratch->mineImage;
  dest = itemDest(out, scratch, &scratch->mine, &scratch->mineImage);
  if (image != scratch->mineImage &&
      !splitMine(&scratch->mine, &scratch->mineSign, &scratch->mineRest)) {
    /* The model lost its image above: its parts lose it with it. */
    return false;
  }
  first = dest->vertCount;
  if (lie != NULL && !afloat && scratch->mineSign.indexCount > 0 &&
      (heap != NULL || !signOnPlane(lie, mx, my, corner, centreY))) {
    /* The mine itself stands on the ground at the square's middle, down
       in a crater's dish. */
    float middle = centreY;
    spanMiddle(lie, mx, my, &middle);
    if (!appendOnSlope(dest, &scratch->mineRest, mx, my, corner, middle,
                       0.0f, tint)) {
      return false;
    }
    /* Where water comes into the square, as round a corner of land with
       water on two sides of it or up a beach, the sign lies on the water
       there. */
    laid = laySign(dest, &scratch->mineSign, mx, my, lie, tint, &ok);
    if (!ok) return false;
    if (laid && heap != NULL &&
        !laySignOver(dest, &scratch->mineSign, mx, my, heap, tint)) {
      return false;
    }
    if (!laid && !appendOnSlope(dest, &scratch->mineSign, mx, my, corner,
                                centreY, 0.0f, tint)) {
      return false;
    }
  } else if (!appendOnSlope(dest, &scratch->mine, mx, my, corner, centreY,
                            0.0f, tint)) {
    return false;
  }
  if (afloat) swellMarkFrom(dest, first, mx, my, water);
  return true;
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

/* Whether the 2D view draws a road square as one block of asphalt with no
 * centre line (screencalc.c): it lies in a two by two block of road (two
 * sides that meet at a corner join on, and the square across that corner
 * is road too), or no side joins on at all. north to west: whether each
 * side joins on to road. */
static bool roadIsSolid(const OverviewMap *om, int mx, int my, bool north,
                        bool south, bool east, bool west) {
  static const int kDiag[4][2] = { { 1, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 } };
  int c;

  if (!north && !south && !east && !west) return true;
  for (c = 0; c < 4; c++) {
    int dx = kDiag[c][0], dy = kDiag[c][1];
    bool side = (dx > 0 ? east : west) && (dy > 0 ? south : north);
    if (side && inMap(mx + dx, my + dy) &&
        isRoadLike(groundKindAt(om, mx + dx, my + dy))) {
      return true;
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

/* A road laid as the 2D tiles (RoadTile): the kerb is the tiles' one pixel
 * wide, and stands up off the asphalt by half that. */
#define ROAD_TILE_KERB      (1.0f / 16.0f)
#define ROAD_TILE_KERB_RISE (1.0f / 32.0f)

/* Whether a road laid as the 2D tiles has a kerb along the side this kind
 * of square is beside: anything that is not more road, and is known. */
static bool roadTileKerbBeside(Scene3dGroundKind beside) {
  return !isRoadLike(beside) && beside != SCENE3D_GROUND_UNSEEN;
}

/* A plain quad whose front faces the way out points, whichever order its
 * corners come in. */
static bool addQuadFacing(Scene3dMesh *out, const float p[4][3],
                          const float outward[3], const uint8_t rgba[4]) {
  float n[3], q[4][3];
  int c, k;
  quadNormal(n, p);
  if (n[0] * outward[0] + n[1] * outward[1] + n[2] * outward[2] >= 0.0f) {
    return addQuadCol(out, p, rgba, SCENE3D_MATERIAL_PLAIN, false);
  }
  for (c = 0; c < 4; c++) {
    for (k = 0; k < 3; k++) q[c][k] = p[(4 - c) & 3][k];
  }
  return addQuadCol(out, (const float (*)[3])q, rgba, SCENE3D_MATERIAL_PLAIN,
                    false);
}

/* A raised kerb from (fx0, fz0) to (fx1, fz1) in fractions of the square:
 * a block ROAD_TILE_KERB_RISE high that follows the ground, cut where the
 * ground's pieces are cut along its length, with its top, its sides and its
 * two ends. */
static bool addKerbBox(Scene3dMesh *out, const SoftCtx *ctx, int mx, int my,
                       float fx0, float fz0, float fx1, float fz1,
                       const uint8_t rgba[4]) {
  static const float kOutX[3] = { -1.0f, 0.0f, 0.0f };
  static const float kOutXp[3] = { 1.0f, 0.0f, 0.0f };
  static const float kOutZ[3] = { 0.0f, 0.0f, -1.0f };
  static const float kOutZp[3] = { 0.0f, 0.0f, 1.0f };
  static const float kUp[3] = { 0.0f, 1.0f, 0.0f };
  bool alongX = fx1 - fx0 >= fz1 - fz0;
  float from = alongX ? fx0 : fz0, to = alongX ? fx1 : fz1;
  bool ok = true;
  int s;

  for (s = 0; s < SOFT_CELLS && ok; s++) {
    /* Its piece's corners as (x, z) fractions: 0 at the low x and z, 1 low
       x high z, 2 high x and z, 3 high x low z; each at the ground (lo)
       and at the top (hi). */
    float a0 = kSoftAt[s], a1 = kSoftAt[s + 1];
    float f[4][2], lo[4][3], hi[4][3], p[4][3];
    int c, k;
    if (a0 < from) a0 = from;
    if (a1 > to) a1 = to;
    if (a1 - a0 < 1e-5f) continue;
    {
      float x0 = alongX ? a0 : fx0, x1 = alongX ? a1 : fx1;
      float z0 = alongX ? fz0 : a0, z1 = alongX ? fz1 : a1;
      f[0][0] = x0;
      f[0][1] = z0;
      f[1][0] = x0;
      f[1][1] = z1;
      f[2][0] = x1;
      f[2][1] = z1;
      f[3][0] = x1;
      f[3][1] = z0;
    }
    for (c = 0; c < 4; c++) {
      lo[c][0] = hi[c][0] = (float)mx + f[c][0];
      lo[c][2] = hi[c][2] = (float)my + f[c][1];
      lo[c][1] = softHeightIn(ctx, mx, my, f[c][0], f[c][1]);
      hi[c][1] = lo[c][1] + ROAD_TILE_KERB_RISE;
    }
    ok = addQuadFacing(out, (const float (*)[3])hi, kUp, rgba);
    /* Each side between corners c and c + 1, and the way it faces. */
    for (c = 0; c < 4 && ok; c++) {
      int d = (c + 1) & 3;
      float mid[2];
      const float *outward;
      mid[0] = 0.5f * (f[c][0] + f[d][0]);
      mid[1] = 0.5f * (f[c][1] + f[d][1]);
      if (f[c][0] == f[d][0]) {
        outward = mid[0] <= 0.5f * (fx0 + fx1) ? kOutX : kOutXp;
        /* An end across its length only at its first and last piece. */
        if (alongX && ((outward == kOutX && f[c][0] > fx0) ||
                       (outward == kOutXp && f[c][0] < fx1))) {
          continue;
        }
      } else {
        outward = mid[1] <= 0.5f * (fz0 + fz1) ? kOutZ : kOutZp;
        if (!alongX && ((outward == kOutZ && f[c][1] > fz0) ||
                        (outward == kOutZp && f[c][1] < fz1))) {
          continue;
        }
      }
      for (k = 0; k < 3; k++) {
        p[0][k] = lo[c][k];
        p[1][k] = lo[d][k];
        p[2][k] = hi[d][k];
        p[3][k] = hi[c][k];
      }
      ok = addQuadFacing(out, (const float (*)[3])p, outward, rgba);
    }
  }
  return ok;
}

/* Whether a road square runs straight on, or ends: road on one side, or on
 * two sides across from each other, and on no other. */
static bool roadRunsStraight(bool north, bool south, bool east, bool west) {
  return ((north || south) && !east && !west) ||
         ((east || west) && !north && !south);
}

/* ---- painted ground in the miniature look ----
 *
 * In the miniature look (gMiniature) painted ground that wears none of a skin's
 * images is coloured by the drawer, pixel by pixel, from what kind of ground
 * each of the nine squares round a triangle's square is: grass that runs
 * from lush to dry over many squares, worn and mottled, borders between kinds
 * of ground that wander and blend instead of following the squares' edges,
 * worn roads, dark forest floor, swamp with standing water, scorched craters.
 * The builder gives each vertex its square's own colour all over, unblended,
 * so that the drawer can tell from it how much shade and tint lie on the
 * ground there, and the kinds in its texture coordinates (ultraGroundCode),
 * which scene3d.frag.hlsl reads back. It also puts more small things on the
 * ground: tufts in many shades, wild flowers, stones, low bushes by forests,
 * reeds in swamp and clods round craters. */

/* The kinds of ground the drawer tells apart, three bits for each of the nine
 * squares (SCENE3D_GROUND_SLOT). Keep in step with ultraKindBase and the
 * U_KIND_* values in scene3d.frag.hlsl. */
#define U_KIND_NONE   SCENE3D_LOOK_KIND_NONE
#define U_KIND_GRASS  SCENE3D_LOOK_KIND_GRASS
#define U_KIND_SWAMP  SCENE3D_LOOK_KIND_SWAMP
#define U_KIND_RUBBLE SCENE3D_LOOK_KIND_RUBBLE
#define U_KIND_CRATER SCENE3D_LOOK_KIND_CRATER
#define U_KIND_FOREST SCENE3D_LOOK_KIND_FOREST
#define U_KIND_WATER  SCENE3D_LOOK_KIND_WATER
#define U_KIND_ROAD   SCENE3D_LOOK_KIND_ROAD
/* What a square's own triangles are, beyond the kinds: a base's pad, and a
 * bridge's deck along x, along z or neither, and its kerb. */
#define U_OWN_BASE      8u
#define U_OWN_DECK_X    9u
#define U_OWN_DECK_Z    10u
#define U_OWN_DECK      11u
#define U_OWN_DECK_KERB 12u
/* What the code's second number adds for each step of the own kind, past
 * the twelve bits of slots it holds: the drawer reads a second number this
 * large or larger as the miniature look's code and not a skin's blend. */
#define U_OWN_STEP 4096.0f

static unsigned ultraKindOf(Scene3dGroundKind kind) {
  switch (kind) {
    case SCENE3D_GROUND_UNSEEN:
    case SCENE3D_GROUND_BUILDING:
    case SCENE3D_GROUND_HALF_BUILDING:
      return U_KIND_NONE;
    case SCENE3D_GROUND_SWAMP:
      return U_KIND_SWAMP;
    case SCENE3D_GROUND_RUBBLE:
      return U_KIND_RUBBLE;
    case SCENE3D_GROUND_CRATER:
      return U_KIND_CRATER;
    case SCENE3D_GROUND_FOREST:
      return U_KIND_FOREST;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
      return U_KIND_WATER;
    case SCENE3D_GROUND_ROAD:
    case SCENE3D_GROUND_BRIDGE:
    case SCENE3D_GROUND_BASE:
      return U_KIND_ROAD;
    default:
      return U_KIND_GRASS;
  }
}

unsigned scene3dGroundLookKind(Scene3dGroundKind kind) {
  return ultraKindOf(kind);
}

int scene3dGroundBlendSurface(Scene3dGroundKind kind) {
  return blendSurfaceOf(kind);
}

/* The texture coordinates that carry the kinds of a square and its eight
 * neighbours to the drawer, and what the square's own triangles are. */
static void ultraGroundCode(const GroundSquare *mine, const GroundSquare next[8],
                            unsigned own, float code[2]) {
  uint32_t slots = 0;
  int i;
  for (i = 0; i < 9; i++) {
    const GroundSquare *sq = i == 8 ? mine : &next[i];
    slots |= (uint32_t)ultraKindOf(sq->kind)
             << (SCENE3D_GROUND_SLOT_BITS * SCENE3D_GROUND_SLOT(sq->mx, sq->my));
  }
  code[0] = SCENE3D_GROUND_BLEND_U(slots);
  code[1] = SCENE3D_GROUND_BLEND_V(slots) + U_OWN_STEP * (float)(own + 1u);
}

/* The colour every vertex of a square of this kind has in the miniature look,
 * as softColour gives it but with no shade of its own: the drawer divides by it
 * to find the shade and the tint. Its own pad for a base. */
static const uint8_t *ultraKindBase(Scene3dGroundKind kind) {
  switch (kind) {
    case SCENE3D_GROUND_SWAMP:
      return gColours->swamp;
    case SCENE3D_GROUND_FOREST:
      return gColours->forestFloor;
    case SCENE3D_GROUND_CRATER:
      return gColours->crater;
    case SCENE3D_GROUND_RUBBLE:
      return gColours->rubble;
    case SCENE3D_GROUND_RIVER:
    case SCENE3D_GROUND_DEEP_SEA:
    case SCENE3D_GROUND_BOAT:
    case SCENE3D_GROUND_BRIDGE:
      return gColours->shore;
    default:
      return gColours->grass;
  }
}

/* The drawer's hash of a whole-numbered cell (hash21 in scene3d.frag.hlsl),
 * and its smooth noise, so that what the builder puts on the ground matches
 * the colour the drawer gives the ground under it. */
static float ultraHash(int x, int y) {
  uint32_t qx = (uint32_t)x * 1597334673u, qy = (uint32_t)y * 3812015801u;
  uint32_t n = (qx ^ qy) * 1597334673u;
  return (float)(n >> 8) * (1.0f / 16777216.0f);
}

static float ultraNoise(float x, float y) {
  float fx = floorf(x), fy = floorf(y);
  int ix = (int)fx, iy = (int)fy;
  float u = x - fx, v = y - fy;
  float a = ultraHash(ix, iy), b = ultraHash(ix + 1, iy);
  float c = ultraHash(ix, iy + 1), d = ultraHash(ix + 1, iy + 1);
  u = u * u * (3.0f - 2.0f * u);
  v = v * v * (3.0f - 2.0f * v);
  return (a + (b - a) * u) * (1.0f - v) + (c + (d - c) * u) * v;
}

/* How dry the grass is at a point, 0 lush to 1 straw: ultraDryness in
 * scene3d.frag.hlsl. */
static float ultraDryness(float x, float z) {
  float d = ultraNoise(x * 0.11f + 3.7f, z * 0.11f + 3.7f) * 0.6f +
            ultraNoise(x * 0.29f + 11.3f, z * 0.29f + 11.3f) * 0.4f;
  d = (d - 0.25f) / 0.5f;
  d = d < 0.0f ? 0.0f : d > 1.0f ? 1.0f : d;
  return d * d * (3.0f - 2.0f * d);
}

/* A colour between two by t, 0..1. */
static void ultraMix(Rgb out, const Rgb a, const Rgb b, float t) {
  int k;
  for (k = 0; k < 3; k++) {
    float v = (float)a[k] + ((float)b[k] - (float)a[k]) * t;
    out[k] = (uint8_t)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v + 0.5f);
  }
}

/* Writes one vertex of a small thing on the ground: its material, where the
 * point it shrinks into lies from it, and how far above that point it is
 * (SCENE3D_MATERIAL_TUFT), swaying in the wind. */
static void ultraTuftVert(Scene3dMesh *out, const float pos[3],
                          const float n[3], float ax, float ay, float az,
                          const uint8_t rgba[4]) {
  Scene3dVertex *v = &out->verts[out->vertCount++];
  float up = pos[1] - ay;
  memcpy(v->pos, pos, sizeof(v->pos));
  memcpy(v->normal, n, sizeof(v->normal));
  v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
  v->tag[0] = SCENE3D_MATERIAL_TUFT + SCENE3D_LEAF_ANCHOR(pos[0] - ax,
                                                          pos[2] - az);
  v->tag[1] = (up > 0.0f ? up : 0.0f) + U_TUFT_SWAY;
  memcpy(v->rgba, rgba, 4);
}

/* Has the vertices from `first` on sway as one stem standing on (x, y, z):
 * each says how far it is over that foot, so a flower's head goes with its
 * stalk. */
static void ultraSwayStem(Scene3dMesh *out, uint32_t first, float x, float y,
                          float z) {
  uint32_t i;
  for (i = first; i < out->vertCount; i++) {
    Scene3dVertex *v = &out->verts[i];
    float up = v->pos[1] - (y - 0.02f);
    v->tag[0] = SCENE3D_MATERIAL_TUFT +
                SCENE3D_LEAF_ANCHOR(v->pos[0] - x, v->pos[2] - z);
    v->tag[1] = (up > 0.0f ? up : 0.0f) + U_TUFT_SWAY;
  }
}

/* A blade of grass or a reed: one thin triangle seen from both sides, from
 * a foot `half` wide each way across `turn` at (x, y, z) to a tip leaning by
 * (lx, lz), `tall` high. It shrinks into the point (ax, y, az) of its clump,
 * which must be within half a square of it. */
static bool ultraBlade(Scene3dMesh *out, float x, float y, float z, float half,
                       float tall, float lx, float lz, float turn, float ax,
                       float az, const uint8_t foot[4], const uint8_t tip[4]) {
  float p[3][3], n[3], len;
  uint32_t base = out->vertCount;
  float cx = cosf(turn), cz = sinf(turn);
  if (!scene3dMeshReserve(out, 3, 6)) return false;
  p[0][0] = x - cx * half;
  p[0][1] = y - 0.01f;
  p[0][2] = z - cz * half;
  p[1][0] = x + cx * half;
  p[1][1] = y - 0.01f;
  p[1][2] = z + cz * half;
  p[2][0] = x + lx;
  p[2][1] = y + tall;
  p[2][2] = z + lz;
  /* Lit mostly as the ground under it is, leaning a little the way the
     blade faces. */
  n[0] = -cz * 0.35f;
  n[1] = 1.0f;
  n[2] = cx * 0.35f;
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  n[0] /= len;
  n[1] /= len;
  n[2] /= len;
  ultraTuftVert(out, p[0], n, ax, y - 0.02f, az, foot);
  ultraTuftVert(out, p[1], n, ax, y - 0.02f, az, foot);
  ultraTuftVert(out, p[2], n, ax, y - 0.02f, az, tip);
  out->indices[out->indexCount++] = base;
  out->indices[out->indexCount++] = base + 1;
  out->indices[out->indexCount++] = base + 2;
  out->indices[out->indexCount++] = base;
  out->indices[out->indexCount++] = base + 2;
  out->indices[out->indexCount++] = base + 1;
  return true;
}

/* A clump of `count` blades round (x, z) on the ground at y, each up to
 * `tall` high, leaning out from the middle. */
static bool ultraClump(Scene3dMesh *out, int mx, int my, float x, float y,
                       float z, int count, float tall, float width,
                       uint32_t salt, const uint8_t foot[4],
                       const uint8_t tip[4]) {
  bool ok = true;
  int i;
  float turn = hashUnit(hashSquare(mx, my, salt)) * 2.0f * PI_F;
  for (i = 0; i < count && ok; i++) {
    uint32_t h = hashSquare(mx, my, salt + 1u + (uint32_t)i * 7u);
    float a = turn + (float)i * (2.0f * PI_F / (float)count) +
              (hashUnit(h) - 0.5f) * 0.9f;
    float out1 = 0.012f + 0.02f * hashUnit(h >> 5);
    float lean = 0.04f + 0.07f * hashUnit(h >> 9);
    float t = tall * (0.6f + 0.4f * hashUnit(h >> 13));
    ok = ultraBlade(out, x + cosf(a) * out1, y, z + sinf(a) * out1, width,
                    t, cosf(a) * lean, sinf(a) * lean, a + PI_F * 0.5f, x, z,
                    foot, tip);
  }
  return ok;
}

/* Has the vertices from `first` on drawn only nearer the eye than `drop`
 * squares: their second texture coordinate is -1 less drop, and
 * scene3d.frag.hlsl (ultraTuftKept) leaves out the pixels of a small thing
 * whose second texture coordinate is under -1.5 further off than that. The
 * grass round the eye is thick, and thins to what stands everywhere as the
 * eye draws away. */
static void ultraNearOnly(Scene3dMesh *out, uint32_t first, float drop) {
  uint32_t i;
  for (i = first; i < out->vertCount; i++) {
    out->verts[i].uv[1] = -1.0f - drop;
  }
}

/* The foot's and the tip's colour of a blade of grass standing at (x, z), in
 * the shades the drawer gives the grass there (ultraGrass in
 * scene3d.frag.hlsl): lush to dry, its mottle and its patches. shade is how
 * bright the blade is against them, hue 0 a bluer green to 1 a yellower one. */
static void ultraBladeColours(float x, float z, float shade, float hue,
                              const uint8_t tint[4], uint8_t foot[4],
                              uint8_t tip[4]) {
  /* The palette's grass, lush to dry (scene3d_palette.h), 0..255. */
  const float kLushA[3] = PALRGB(GRASS);
  const float kLushB[3] = PALRGB(GRASS_LIGHT);
  const float kStraw[3] = PALRGB(GRASS_DRY);
  static const float kBluer[3] = { 0.86f, 0.92f, 0.95f };
  static const float kYellower[3] = { 1.10f, 1.05f, 0.92f };
  float dry = ultraDryness(x, z);
  float t1 = dry * 2.0f > 1.0f ? 1.0f : dry * 2.0f;
  float t2 = dry * 2.0f - 1.0f < 0.0f ? 0.0f : dry * 2.0f - 1.0f;
  float m = ultraNoise(x * 1.3f + 2.1f, z * 1.3f + 2.1f) * 0.55f + 0.225f;
  float patchy = ultraNoise(x * 0.55f + 41.3f, z * 0.55f + 41.3f);
  Rgb lowRgb, tipRgb, rgb;
  int k;
  if (gCoverCapture != NULL) {
    /* Captured for a piece: the colours asked for, in the blade's shade. */
    for (k = 0; k < 3; k++) {
      float f = (float)gCoverCapture[0][k] * shade;
      float t = (float)gCoverCapture[1][k] * shade;
      foot[k] = (uint8_t)(f > 255.0f ? 255.0f : f + 0.5f);
      tip[k] = (uint8_t)(t > 255.0f ? 255.0f : t + 0.5f);
    }
    foot[3] = tip[3] = 255;
    return;
  }
  for (k = 0; k < 3; k++) {
    float c = (kLushA[k] + (kLushB[k] - kLushA[k]) * t1) / 255.0f;
    float lean = (k == 0 ? 0.10f : k == 1 ? 0.02f : -0.18f) * (hue - 0.4f);
    float low, high;
    c += (kStraw[k] / 255.0f - c) * t2;
    c *= (0.82f + 0.34f * m) *
         (kBluer[k] + (kYellower[k] - kBluer[k]) * patchy) * shade;
    c *= 1.0f + lean;
    low = c * 0.80f * 255.0f;
    high = c * 1.60f * 255.0f;
    lowRgb[k] = (uint8_t)(low > 255.0f ? 255.0f : low + 0.5f);
    tipRgb[k] = (uint8_t)(high > 255.0f ? 255.0f : high + 0.5f);
  }
  follow(rgb, lowRgb, kBuiltIn.grass, gColours->grass);
  shaded(foot, rgb, 1.0f, tint);
  follow(rgb, tipRgb, kBuiltIn.grass, gColours->grass);
  shaded(tip, rgb, 1.0f, tint);
}

/* A clump of `count` fine blades of grass round (x, z) on the ground at y,
 * each up to `tall` high, arching out from the middle and over a little the
 * way the wind blows, each in its own shade of the grass round it. */
static bool ultraGrassClump(Scene3dMesh *out, int mx, int my, float x, float y,
                            float z, int count, float tall, uint32_t salt,
                            const uint8_t tint[4]) {
  bool ok = true;
  int i;
  float turn = hashUnit(hashSquare(mx, my, salt)) * 2.0f * PI_F;
  for (i = 0; i < count && ok; i++) {
    uint32_t h = hashSquare(mx, my, salt + 1u + (uint32_t)i * 7u);
    float a = turn + (float)i * (2.0f * PI_F / (float)count) +
              (hashUnit(h) - 0.5f) * 1.1f;
    float out1 = 0.006f + 0.022f * hashUnit(h >> 5);
    float lean = 0.03f + 0.06f * hashUnit(h >> 9);
    float t = tall * (0.55f + 0.45f * hashUnit(h >> 13));
    float half = 0.008f + 0.006f * hashUnit(h >> 17);
    float bx = x + cosf(a) * out1, bz = z + sinf(a) * out1;
    uint8_t foot[4], tip[4];
    ultraBladeColours(bx, bz, 0.84f + 0.32f * hashUnit(h >> 21),
                      hashUnit(h >> 3), tint, foot, tip);
    /* Downwind, west and a little north, as the wind sways them
       (scene3d.vert.hlsl). */
    ok = ultraBlade(out, bx, y, bz, half, t, cosf(a) * lean - 0.95f * 0.03f,
                    sinf(a) * lean - 0.32f * 0.03f, a + PI_F * 0.5f, x, z,
                    foot, tip);
  }
  return ok;
}

/* A flower's head on the top of its stem at (x, y, z): a low dome of five
 * faces `size` across each way, its rim the petals' colour and its top the
 * flower's eye, so that from above it is a round of petals round a middle
 * and from the side a small cushion. */
static bool ultraFlowerHead(Scene3dMesh *out, float x, float y, float z,
                            float size, float turn, const uint8_t petal[4],
                            const uint8_t eye[4]) {
  float ring[5][3], top[3];
  uint32_t base = out->vertCount;
  int i;
  if (!scene3dMeshReserve(out, 15, 15)) return false;
  for (i = 0; i < 5; i++) {
    float a = turn + (float)i * (2.0f * PI_F / 5.0f);
    ring[i][0] = x + cosf(a) * size;
    ring[i][1] = y - size * 0.15f;
    ring[i][2] = z + sinf(a) * size;
  }
  top[0] = x;
  top[1] = y + size * 0.45f;
  top[2] = z;
  for (i = 0; i < 5; i++) {
    /* Counter-clockwise seen from outside, as addSpike's sides. */
    const float *p0 = ring[(i + 1) % 5], *p1 = ring[i];
    float e1[3], e2[3], n[3], len;
    int k;
    for (k = 0; k < 3; k++) {
      e1[k] = p1[k] - p0[k];
      e2[k] = top[k] - p0[k];
    }
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len < 1e-12f) len = 1.0f;
    for (k = 0; k < 3; k++) n[k] /= len;
    ultraTuftVert(out, p0, n, x, y - 0.02f, z, petal);
    ultraTuftVert(out, p1, n, x, y - 0.02f, z, petal);
    ultraTuftVert(out, top, n, x, y - 0.02f, z, eye);
    out->indices[out->indexCount++] = base + (uint32_t)i * 3u;
    out->indices[out->indexCount++] = base + (uint32_t)i * 3u + 1u;
    out->indices[out->indexCount++] = base + (uint32_t)i * 3u + 2u;
  }
  return true;
}

/* A low weed lying flat on the ground at (x, y, z): four broad leaves round
 * its middle, their tips a little raised, each two faces turned to the sky,
 * the middle to each side of the leaf and on to its tip. */
static bool ultraRosette(Scene3dMesh *out, float x, float y, float z,
                         float radius, float turn, const uint8_t middle[4],
                         const uint8_t edge[4]) {
  static const float kUp[3] = { 0.0f, 1.0f, 0.0f };
  float c[3];
  int i;
  if (!scene3dMeshReserve(out, 16, 24)) return false;
  c[0] = x;
  c[1] = y + 0.004f;
  c[2] = z;
  for (i = 0; i < 4; i++) {
    float a = turn + (float)i * (0.5f * PI_F) + (float)(i & 1) * 0.3f;
    float reach = radius * (0.75f + 0.25f * (float)(i & 1));
    float side1[3], side2[3], tipAt[3];
    uint32_t base = out->vertCount;
    side1[0] = x + cosf(a + 0.42f) * reach * 0.6f;
    side1[1] = y + 0.009f;
    side1[2] = z + sinf(a + 0.42f) * reach * 0.6f;
    side2[0] = x + cosf(a - 0.42f) * reach * 0.6f;
    side2[1] = y + 0.009f;
    side2[2] = z + sinf(a - 0.42f) * reach * 0.6f;
    tipAt[0] = x + cosf(a) * reach;
    tipAt[1] = y + 0.013f;
    tipAt[2] = z + sinf(a) * reach;
    ultraTuftVert(out, c, kUp, x, y - 0.02f, z, middle);
    ultraTuftVert(out, side1, kUp, x, y - 0.02f, z, edge);
    ultraTuftVert(out, tipAt, kUp, x, y - 0.02f, z, edge);
    ultraTuftVert(out, side2, kUp, x, y - 0.02f, z, edge);
    /* Counter-clockwise seen from above: the larger angle first, as z runs
       south. */
    out->indices[out->indexCount++] = base;
    out->indices[out->indexCount++] = base + 1;
    out->indices[out->indexCount++] = base + 2;
    out->indices[out->indexCount++] = base;
    out->indices[out->indexCount++] = base + 2;
    out->indices[out->indexCount++] = base + 3;
  }
  return true;
}

/* A low bush: a rounded mound of five sides, (x, y, z) its foot's middle. */
static bool ultraBush(Scene3dMesh *out, float x, float y, float z,
                      float radius, float tall, float turn,
                      const uint8_t low[4], const uint8_t top[4]) {
  float ring[2][5][3], apex[3], n[3];
  uint8_t mid[4];
  uint32_t base = out->vertCount;
  int r, i, k;
  if (!scene3dMeshReserve(out, 11, 45)) return false;
  for (k = 0; k < 4; k++) {
    mid[k] = (uint8_t)(((unsigned)low[k] + (unsigned)top[k] + 1u) / 2u);
  }
  for (r = 0; r < 2; r++) {
    for (i = 0; i < 5; i++) {
      float a = turn + ((float)i + 0.5f * (float)r) * (2.0f * PI_F / 5.0f);
      float reach = radius * (r == 0 ? 1.0f : 0.82f);
      ring[r][i][0] = x + cosf(a) * reach;
      ring[r][i][1] = y + (r == 0 ? -0.01f : tall * 0.62f);
      ring[r][i][2] = z + sinf(a) * reach;
    }
  }
  apex[0] = x;
  apex[1] = y + tall;
  apex[2] = z;
  for (r = 0; r < 2; r++) {
    for (i = 0; i < 5; i++) {
      float dx = ring[r][i][0] - x, dz = ring[r][i][2] - z;
      float up = r == 0 ? 0.25f : 0.9f;
      float len = sqrtf(dx * dx + up * up * radius * radius + dz * dz);
      n[0] = dx / len;
      n[1] = up * radius / len;
      n[2] = dz / len;
      ultraTuftVert(out, ring[r][i], n, x, y - 0.02f, z, r == 0 ? low : mid);
    }
  }
  n[0] = 0.0f;
  n[1] = 1.0f;
  n[2] = 0.0f;
  ultraTuftVert(out, apex, n, x, y - 0.02f, z, top);
  /* Counter-clockwise seen from outside: z runs south, so the ring runs
     clockwise seen from above as its angle grows. */
  for (i = 0; i < 5; i++) {
    uint32_t a0 = base + (uint32_t)i, a1 = base + (uint32_t)((i + 1) % 5);
    uint32_t b0 = base + 5u + (uint32_t)i;
    uint32_t bPrev = base + 5u + (uint32_t)((i + 4) % 5);
    out->indices[out->indexCount++] = a1;
    out->indices[out->indexCount++] = a0;
    out->indices[out->indexCount++] = b0;
    out->indices[out->indexCount++] = a0;
    out->indices[out->indexCount++] = bPrev;
    out->indices[out->indexCount++] = b0;
    out->indices[out->indexCount++] = base + 5u + (uint32_t)((i + 1) % 5);
    out->indices[out->indexCount++] = b0;
    out->indices[out->indexCount++] = base + 10u;
  }
  return true;
}

/* Has the vertices from `first` on stand still in the wind: stones, logs and
 * cushions of moss shrink into the ground with distance as tufts do, but do
 * not sway (U_TUFT_SWAY). */
static void ultraStill(Scene3dMesh *out, uint32_t first) {
  uint32_t i;
  for (i = first; i < out->vertCount; i++) {
    if (out->verts[i].tag[1] >= U_TUFT_SWAY) out->verts[i].tag[1] -= U_TUFT_SWAY;
  }
}

/* A stone lying on the ground, or a cushion of moss: a low rounded lump of
 * five sides, `radius` across each way and `tall` high, its foot's middle at
 * (x, y, z), darker low down than on top. */
/* The colours of a lump's foot and top, `shade` bright, tinted. */
static void ultraLumpColours(uint8_t lowCol[4], uint8_t topCol[4],
                             const Rgb low, const Rgb top, float shade,
                             const uint8_t tint[4]) {
  shaded(lowCol, low, shade * 0.74f, tint);
  shaded(topCol, top, shade * 0.94f, tint);
}

static bool ultraLump(Scene3dMesh *out, float x, float y, float z,
                      float radius, float tall, float turn, const Rgb low,
                      const Rgb top, float shade, const uint8_t tint[4]) {
  uint8_t lowCol[4], topCol[4];
  uint32_t first = out->vertCount;
  ultraLumpColours(lowCol, topCol, low, top, shade, tint);
  if (!ultraBush(out, x, y, z, radius, tall, turn, lowCol, topCol)) {
    return false;
  }
  ultraStill(out, first);
  return true;
}

/* Writes a flat four-cornered face of a small thing on the ground, wound so
 * that it is seen from the side `outward` points to, shrinking into (ax, ay,
 * az). */
static void ultraOutQuad(Scene3dMesh *out, const float p[4][3],
                         const float outward[3], float ax, float ay, float az,
                         const uint8_t rgba[4]) {
  float e1[3], e2[3], n[3], len;
  uint32_t base = out->vertCount;
  int k;
  for (k = 0; k < 3; k++) {
    e1[k] = p[1][k] - p[0][k];
    e2[k] = p[2][k] - p[0][k];
  }
  n[0] = e1[1] * e2[2] - e1[2] * e2[1];
  n[1] = e1[2] * e2[0] - e1[0] * e2[2];
  n[2] = e1[0] * e2[1] - e1[1] * e2[0];
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (len < 1e-12f) len = 1.0f;
  for (k = 0; k < 3; k++) n[k] /= len;
  if (n[0] * outward[0] + n[1] * outward[1] + n[2] * outward[2] < 0.0f) {
    for (k = 0; k < 3; k++) n[k] = -n[k];
    for (k = 3; k >= 0; k--) ultraTuftVert(out, p[k], n, ax, ay, az, rgba);
  } else {
    for (k = 0; k < 4; k++) ultraTuftVert(out, p[k], n, ax, ay, az, rgba);
  }
  out->indices[out->indexCount++] = base;
  out->indices[out->indexCount++] = base + 1;
  out->indices[out->indexCount++] = base + 2;
  out->indices[out->indexCount++] = base;
  out->indices[out->indexCount++] = base + 2;
  out->indices[out->indexCount++] = base + 3;
}

/* A fallen log or a stick lying on the ground: a prism of `sides` faces
 * (3 to 6) and radius r, its middle at (x, z) on the ground at y, half its
 * length `half` (under 0.45) each way along `turn`, its bark lit from above
 * and its ends cut pale. It neither sways nor stands taller than 2r. */
static bool ultraLog(Scene3dMesh *out, float x, float y, float z, float half,
                     float r, float turn, int sides, const uint8_t bark[4],
                     const uint8_t cut[4]) {
  float ring[2][6][3], along[3], acrossWay[3];
  float ay = y - 0.02f;
  uint32_t first = out->vertCount;
  int e, i, k;
  if (sides < 3) sides = 3;
  if (sides > 6) sides = 6;
  if (!scene3dMeshReserve(out, (uint32_t)(sides * 6),
                          (uint32_t)(sides * 6 + (sides - 2) * 6))) {
    return false;
  }
  along[0] = cosf(turn);
  along[1] = 0.0f;
  along[2] = sinf(turn);
  acrossWay[0] = -along[2];
  acrossWay[1] = 0.0f;
  acrossWay[2] = along[0];
  for (e = 0; e < 2; e++) {
    float s = e == 0 ? -half : half;
    for (i = 0; i < sides; i++) {
      float a = (float)i * (2.0f * PI_F / (float)sides) + 0.3f;
      for (k = 0; k < 3; k++) {
        ring[e][i][k] = (k == 0 ? x : k == 1 ? y + r * 0.75f : z) +
                        along[k] * s + acrossWay[k] * cosf(a) * r;
      }
      ring[e][i][1] += sinf(a) * r;
    }
  }
  for (i = 0; i < sides; i++) {
    int j = (i + 1) % sides;
    float q[4][3], outward[3], mid;
    uint8_t col[4];
    for (k = 0; k < 3; k++) {
      q[0][k] = ring[0][i][k];
      q[1][k] = ring[1][i][k];
      q[2][k] = ring[1][j][k];
      q[3][k] = ring[0][j][k];
      outward[k] = (ring[0][i][k] + ring[0][j][k]) * 0.5f -
                   (k == 0 ? x - along[0] * half
                           : k == 1 ? y + r * 0.75f : z - along[2] * half);
    }
    /* Darker on its underside, the bark's own colour on top. */
    mid = outward[1] / r;
    for (k = 0; k < 3; k++) {
      float v = (float)bark[k] * (0.70f + 0.30f * (mid * 0.5f + 0.5f));
      col[k] = (uint8_t)(v > 255.0f ? 255.0f : v + 0.5f);
    }
    col[3] = bark[3];
    ultraOutQuad(out, (const float (*)[3])q, outward, x, ay, z, col);
  }
  for (e = 0; e < 2; e++) {
    /* An end: a fan of the ring, facing along the log. */
    float n[3], end[3];
    uint32_t base = out->vertCount;
    float sign = e == 0 ? -1.0f : 1.0f;
    for (k = 0; k < 3; k++) n[k] = along[k] * sign;
    for (i = 0; i < sides; i++) {
      ultraTuftVert(out, ring[e][i], n, x, ay, z, cut);
    }
    for (k = 0; k < 3; k++) end[k] = ring[e][0][k];
    for (i = 1; i + 1 < sides; i++) {
      float e1[3], e2[3], c[3];
      uint32_t b = base + (uint32_t)i, d = base + (uint32_t)i + 1u;
      for (k = 0; k < 3; k++) {
        e1[k] = ring[e][i][k] - end[k];
        e2[k] = ring[e][i + 1][k] - end[k];
      }
      c[0] = e1[1] * e2[2] - e1[2] * e2[1];
      c[1] = e1[2] * e2[0] - e1[0] * e2[2];
      c[2] = e1[0] * e2[1] - e1[1] * e2[0];
      out->indices[out->indexCount++] = base;
      if (c[0] * n[0] + c[1] * n[1] + c[2] * n[2] >= 0.0f) {
        out->indices[out->indexCount++] = b;
        out->indices[out->indexCount++] = d;
      } else {
        out->indices[out->indexCount++] = d;
        out->indices[out->indexCount++] = b;
      }
    }
  }
  ultraStill(out, first);
  return true;
}

/* One thing of a kind of ground cover as the miniature look builds it, its
 * foot at (x, y, z), `scale` times the size its piece is made at
 * (scene3dCoverNominal), turned by `turn` where its turn is not its own
 * hash's, in the colours its classes take; salt picks the rest. What a skin
 * adds on ground the built-in has none of a kind on is built so, and so is
 * each piece Scene3dExport writes. */
static bool coverBuild(Scene3dMesh *out, int kind, int mx, int my, float x,
                       float y, float z, float turn, float scale,
                       uint32_t salt, const uint8_t low[4],
                       const uint8_t tip[4], const uint8_t inner[4],
                       const uint8_t tint[4]) {
  float n = scene3dCoverNominal(kind) * scale;
  uint32_t first = out->vertCount;
  uint32_t h = hashSquare(mx, my, salt);
  switch (kind) {
    case SCENE3D_COVER_GRASS:
      return ultraGrassClump(out, mx, my, x, y, z, 3 + (int)(h % 3u), n, salt,
                             tint);
    case SCENE3D_COVER_TUFT:
      return ultraClump(out, mx, my, x, y, z, 6, n, 0.022f * scale, salt, low,
                        tip);
    case SCENE3D_COVER_FLOWER: {
      /* A drift of heads on thin stems, as on grass. */
      int heads = 2 + (int)((h >> 15) % 3u), i;
      bool ok = true;
      for (i = 0; i < heads && ok; i++) {
        uint32_t hf = hashSquare(mx, my, salt + 1u + (uint32_t)i);
        float a = hashUnit(hf) * 2.0f * PI_F, r = 0.07f * scale * hashUnit(hf >> 8);
        float hx = x + cosf(a) * r, hz = z + sinf(a) * r;
        float tall = n * (0.67f + 0.67f * hashUnit(hf >> 16));
        float lx = ((hashUnit(hf >> 20) - 0.5f) * 0.03f - 0.95f * 0.012f) * scale;
        float lz = ((hashUnit(hf >> 24) - 0.5f) * 0.03f - 0.32f * 0.012f) * scale;
        float size = (0.010f + 0.006f * hashUnit(hf >> 4)) * scale;
        uint32_t stem = out->vertCount;
        ok = ultraBlade(out, hx, y, hz, 0.003f * scale, tall, lx, lz, a, hx, hz,
                        low, low) &&
             ultraFlowerHead(out, hx + lx, y + tall, hz + lz, size,
                             hashUnit(hf >> 12) * PI_F, tip, inner);
        if (ok) ultraSwayStem(out, stem, hx, y, hz);
      }
      return ok;
    }
    case SCENE3D_COVER_SEED: {
      float tall = n * (0.81f + 0.38f * hashUnit(h >> 16));
      float a = turn;
      float lx = (cosf(a) * 0.03f - 0.95f * 0.035f) * scale;
      float lz = (sinf(a) * 0.03f - 0.32f * 0.035f) * scale;
      bool ok = ultraBlade(out, x, y, z, 0.0035f * scale, tall, lx, lz,
                           a + PI_F * 0.5f, x, z, low, tip) &&
                ultraBlade(out, x + lx * 0.72f, y + tall * 0.72f + 0.01f * scale,
                           z + lz * 0.72f, 0.008f * scale, tall * 0.32f,
                           lx * 0.4f, lz * 0.4f, a + PI_F * 0.5f, x, z, tip,
                           inner);
      if (ok) ultraSwayStem(out, first, x, y, z);
      return ok;
    }
    case SCENE3D_COVER_DOCK:
      /* Its middle lies lowest: low, and its leaves' edges tip. */
      return ultraRosette(out, x, y, z, n, turn, low, tip);
    case SCENE3D_COVER_WEED:
      return ultraClump(out, mx, my, x, y, z, 5, n, 0.022f * scale, salt, low,
                        tip);
    case SCENE3D_COVER_STONE:
    case SCENE3D_COVER_TUSSOCK:
    case SCENE3D_COVER_MOSS: {
      /* A low lump that stands still. */
      float tall = kind == SCENE3D_COVER_STONE ? n * (0.5f + 0.3f * hashUnit(h >> 2))
                   : kind == SCENE3D_COVER_TUSSOCK ? n * 0.6f
                                                    : n * 0.33f;
      if (!ultraBush(out, x, y, z, n, tall, turn, low, tip)) return false;
      ultraStill(out, first);
      return true;
    }
    case SCENE3D_COVER_BUSH:
      return ultraBush(out, x, y, z, n, n * (0.9f + 0.4f * hashUnit(h >> 20)),
                       turn, low, tip);
    case SCENE3D_COVER_FERN:
      return ultraClump(out, mx, my, x, y, z, 5, n, 0.028f * scale, salt, low,
                        tip);
    case SCENE3D_COVER_REED:
      return ultraClump(out, mx, my, x, y, z, 4 + (int)((h >> 20) % 3u), n,
                        0.016f * scale, salt, low, tip);
    case SCENE3D_COVER_LOG:
      return ultraLog(out, x, y, z, n, (0.026f + 0.01f * hashUnit(h >> 12)) * scale,
                      turn, 5, low, inner);
    case SCENE3D_COVER_STICK:
      return ultraLog(out, x, y, z, n, 0.008f * scale, turn, 3, low, low);
    case SCENE3D_COVER_CLOD:
      return addSpike(out, x, y, z, n, n * 0.6f, 0.0f, 0.0f, turn, low, tip);
    default:
      return true;
  }
}

/* The colours a kind of cover is built in at (x, z) on the ground, shade
 * bright, by the palette and the skin's colours, as the miniature look's own
 * are: what a skin adds on other ground is built in. */
static void coverColours(int kind, float x, float z, float shade,
                         const uint8_t tint[4], uint8_t low[4], uint8_t tip[4],
                         uint8_t inner[4]) {
  Rgb a, b, c, rgb;
  bool grass = false, swamp = false;
  switch (kind) {
    case SCENE3D_COVER_GRASS:
    case SCENE3D_COVER_SEED:
      ultraBladeColours(x, z, shade, 0.4f, tint, low, tip);
      {
        const Rgb kSeed = PALRGB(GRASS_DRY), kSeedTip = PALRGB(FLOWER_PALE);
        if (kind == SCENE3D_COVER_SEED) {
          follow(rgb, kSeed, kBuiltIn.grass, gColours->grass);
          shaded(tip, rgb, shade, tint);
        }
        follow(rgb, kSeedTip, kBuiltIn.grass, gColours->grass);
        shaded(inner, rgb, 1.0f, tint);
      }
      return;
    case SCENE3D_COVER_TUFT: {
      const Rgb kA = PALRGB(GRASS), kB = PALRGB(GRASS_DRY);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      grass = true;
      break;
    }
    case SCENE3D_COVER_FLOWER: {
      const Rgb kB = PALRGB(FLOWER_YELLOW), kC = PALRGB(LEAF_AUTUMN);
      ultraBladeColours(x, z, 0.95f, 0.3f, tint, low, tip);
      shaded(tip, kB, shade, tint);
      shaded(inner, kC, 1.0f, tint);
      return;
    }
    case SCENE3D_COVER_DOCK: {
      const Rgb kA = PALRGB(GRASS), kB = PALRGB(GRASS_SHADE);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      grass = true;
      break;
    }
    case SCENE3D_COVER_WEED: {
      const Rgb kA = PALRGB(GRASS_SHADE), kB = PALRGB(GRASS);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
    case SCENE3D_COVER_STONE: {
      const Rgb kA = PALRGB(STONE), kB = PALRGB(STONE_LIGHT);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
    case SCENE3D_COVER_BUSH: {
      const Rgb kA = PALRGB(GRASS_SHADE), kB = PALRGB(LEAF_LIGHT);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
    case SCENE3D_COVER_FERN: {
      const Rgb kA = PALRGB(LEAF_DARK), kB = PALRGB(LEAF);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
    case SCENE3D_COVER_REED: {
      const Rgb kA = PALRGB(REED), kB = PALRGB(GRASS_DRY);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      swamp = true;
      break;
    }
    case SCENE3D_COVER_TUSSOCK: {
      const Rgb kA = PALRGB(REED), kB = PALRGB(GRASS_DRY);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
    case SCENE3D_COVER_MOSS: {
      const Rgb kA = PALRGB(GRASS_SHADE), kB = PALRGB(MOSS);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
    case SCENE3D_COVER_LOG:
    case SCENE3D_COVER_STICK: {
      const Rgb kA = PALRGB(WOOD), kB = PALRGB(WOOD_PALE);
      memcpy(a, kA, 3);
      memcpy(b, kA, 3);
      memcpy(c, kB, 3);
      shaded(low, a, shade, tint);
      shaded(tip, b, shade, tint);
      shaded(inner, c, 1.0f, tint);
      return;
    }
    default: {
      const Rgb kA = PALRGB(SOIL), kB = PALRGB(STONE);
      memcpy(a, kA, 3);
      memcpy(b, kB, 3);
      break;
    }
  }
  if (grass) {
    follow(rgb, a, kBuiltIn.grass, gColours->grass);
    memcpy(a, rgb, 3);
    follow(rgb, b, kBuiltIn.grass, gColours->grass);
    memcpy(b, rgb, 3);
  } else if (swamp) {
    follow(rgb, a, kBuiltIn.swamp, gColours->swamp);
    memcpy(a, rgb, 3);
    follow(rgb, b, kBuiltIn.swamp, gColours->swamp);
    memcpy(b, rgb, 3);
  }
  shaded(low, a, shade * 0.85f, tint);
  shaded(tip, b, shade, tint);
  memcpy(inner, tip, 4);
}

static bool coverExtra(Scene3dMesh *out, GroundScratch *scratch, int ground,
                       int mx, int my, const SoftCtx *soft,
                       const float corner[4], const uint8_t tint[4]) {
  bool ok = true;
  int kind;
  if (scene3dCoverIsBuiltIn(gCover)) return true;
  for (kind = 0; kind < SCENE3D_COVERS && ok; kind++) {
    uint32_t bit = 1u << ground;
    uint32_t h = hashSquare(mx, my, 2101u + (uint32_t)kind * 37u);
    float want;
    int count, i;
    if ((gCover->kind[kind].grounds & bit) == 0u ||
        (scene3dCoverGroundsBuiltIn(kind) & bit) != 0u) {
      continue;
    }
    want = scene3dCoverRate(kind) * gCover->kind[kind].density;
    count = (int)floorf(want + coverUnit(h));
    for (i = 0; i < count && ok; i++) {
      uint32_t hi = hashSquare(mx, my, 2111u + (uint32_t)kind * 37u +
                                           (uint32_t)i * 7u);
      float fx = 0.12f + 0.76f * hashUnit(hi), fz = 0.12f + 0.76f * hashUnit(hi >> 8);
      float x, y, z, turn = hashUnit(hi >> 16) * 2.0f * PI_F;
      float sc = coverScale(kind, scene3dCoverNominal(kind) * 1.3f);
      float grow = sc * (0.8f + 0.4f * hashUnit(hi >> 4));
      CoverAt at;
      uint8_t low[4], tip[4], inner[4];
      coverSpot(kind, &fx, &fz);
      x = (float)mx + fx;
      z = (float)my + fz;
      y = soft != NULL ? softHeightIn(soft, mx, my, fx, fz)
                       : withinSquare(corner, fx, fz);
      coverColours(kind, x, z, 0.9f + 0.2f * hashUnit(hi >> 12), tint, low,
                   tip, inner);
      coverAt(&at, x, y, z, turn, grow, low, tip);
      memcpy(at.inner, inner, 4);
      if (coverTake(out, scratch, kind, hi, &at, &ok)) continue;
      ok = coverBuild(out, kind, mx, my, x, y, z, turn, grow,
                      2121u + (uint32_t)kind * 37u + (uint32_t)i * 7u, low,
                      tip, inner, tint);
    }
  }
  return ok;
}

/* Where on a forest's square its floor's cover is put first: the middle, and
 * the middle of each side, which are clear of its trunks where its trees
 * stand in their slots (scene3dGroundTreesAt). */
static const float kUltraForestFree[5][2] = {
  { 0.50f, 0.50f }, { 0.50f, 0.08f }, { 0.92f, 0.50f }, { 0.50f, 0.92f },
  { 0.08f, 0.50f }
};

/* A place on a forest's floor for a thing `clear` across, clear of the
 * square's trunks and of the wood lying on it: the first of the places
 * kUltraForestFree names, from the k'th on, that is clear, each moved a
 * little by a hash of the square and `salt`. False where none is. */
static bool ultraFloorSpot(int mx, int my, int k, uint32_t salt, float clear,
                           const float trunk[][2], int trunks,
                           const UtDeadwood *wood, int pieces, float *fx,
                           float *fz) {
  uint32_t hj = hashSquare(mx, my, salt);
  float jx = (hashUnit(hj) - 0.5f) * 0.14f, jz = (hashUnit(hj >> 8) - 0.5f) * 0.14f;
  int i;
  for (i = 0; i < 5; i++) {
    *fx = kUltraForestFree[(k + i) % 5][0] + jx;
    *fz = kUltraForestFree[(k + i) % 5][1] + jz;
    if (utFloorClear(*fx, *fz, clear, trunk, trunks, wood, pieces)) return true;
  }
  return false;
}

/* The forest floor's cover on a forest square in the miniature look, under its
 * trees: cushions of moss, a stone or two, low ferns, and, under trees a
 * skin gives, a fallen log on one square in six and sticks. Under the
 * miniature look's own trees (firs) the wood lying on the floor is theirs
 * (utDeadwoodAt), and nothing here lies on it. Each is in the clear ground
 * between the trunks. All of them lie low; only the ferns sway. About twenty
 * five triangles to a square on average. */
static bool ultraForestFloor(Scene3dMesh *out, GroundScratch *scratch,
                             const OverviewMap *om, int mx, int my, bool firs,
                             const SoftCtx *soft, const uint8_t tint[4]) {
  const Rgb kMoss = PALRGB(MOSS),
                   kMossLow = PALRGB(GRASS_SHADE);
  const Rgb kStone = PALRGB(STONE),
                   kStoneTop = PALRGB(STONE_LIGHT);
  const Rgb kBark = PALRGB(WOOD),
                   kCut = PALRGB(WOOD_PALE);
  const Rgb kFernLow = PALRGB(LEAF_DARK),
                   kFernTip = PALRGB(LEAF);
  float trunk[SCENE3D_TREES_PER_SQUARE][2];
  UtDeadwood wood[UT_DEADWOOD_MAX];
  uint32_t h = hashSquare(mx, my, 1801u);
  int spot = (int)(h % 5u);
  int trunks = utTrunksAt(om, mx, my, trunk);
  int pieces = firs ? utDeadwoodAt(om, mx, my, wood) : 0;
  bool ok = true;
  float fx, fz;
  int i, stones;
  CoverAt at;
  const int kForest = SCENE3D_COVER_GROUND_FOREST;
  if (coverOn(SCENE3D_COVER_MOSS, kForest) &&
      hashUnit(h >> 3) < coverOdds(SCENE3D_COVER_MOSS, 0.55f)) {
    /* A cushion of moss. */
    float sc = coverScale(SCENE3D_COVER_MOSS, 0.042f);
    float radius = (0.07f + 0.05f * hashUnit(h >> 7)) * sc;
    if (ultraFloorSpot(mx, my, spot, 1811u, radius, trunk, trunks, wood,
                       pieces, &fx, &fz)) {
      float y, tall = (0.022f + 0.02f * hashUnit(h >> 11)) * sc;
      float shade = 0.9f + 0.2f * hashUnit(h >> 15);
      coverSpot(SCENE3D_COVER_MOSS, &fx, &fz);
      y = softHeightIn(soft, mx, my, fx, fz);
      coverAt(&at, (float)mx + fx, y, (float)my + fz, hashUnit(h >> 13) * PI_F,
              radius / scene3dCoverNominal(SCENE3D_COVER_MOSS), tint, tint);
      ultraLumpColours(at.low, at.tip, kMossLow, kMoss, shade, tint);
      if (!coverTake(out, scratch, SCENE3D_COVER_MOSS, h, &at, &ok)) {
        ok = ultraLump(out, (float)mx + fx, y, (float)my + fz, radius, tall,
                       hashUnit(h >> 13) * PI_F, kMossLow, kMoss, shade, tint);
      }
    }
  }
  stones = coverOn(SCENE3D_COVER_STONE, kForest)
               ? coverCount(SCENE3D_COVER_STONE, 2, h >> 1)
               : 0;
  for (i = 0; i < stones && ok; i++) {
    /* Stones. */
    uint32_t hs = hashSquare(mx, my, 1821u + (uint32_t)i);
    float radius, y, tall, shade;
    float sc = coverScale(SCENE3D_COVER_STONE, 0.054f);
    if (hashUnit(hs) > (i == 0 ? 0.45f : 0.15f) && i < 2) continue;
    radius = (0.03f + 0.03f * hashUnit(hs >> 4)) * sc;
    if (!ultraFloorSpot(mx, my, spot + 1 + i, 1831u + (uint32_t)i, radius,
                        trunk, trunks, wood, pieces, &fx, &fz)) {
      continue;
    }
    coverSpot(SCENE3D_COVER_STONE, &fx, &fz);
    y = softHeightIn(soft, mx, my, fx, fz);
    tall = radius * (0.6f + 0.3f * hashUnit(hs >> 8));
    shade = 0.85f + 0.25f * hashUnit(hs >> 16);
    coverAt(&at, (float)mx + fx, y, (float)my + fz, hashUnit(hs >> 12) * PI_F,
            radius / scene3dCoverNominal(SCENE3D_COVER_STONE), tint, tint);
    ultraLumpColours(at.low, at.tip, kStone, kStoneTop, shade, tint);
    if (coverTake(out, scratch, SCENE3D_COVER_STONE, hs, &at, &ok)) continue;
    ok = ultraLump(out, (float)mx + fx, y, (float)my + fz, radius, tall,
                   hashUnit(hs >> 12) * PI_F, kStone, kStoneTop, shade, tint);
  }
  if (ok && !firs && coverOn(SCENE3D_COVER_LOG, kForest) &&
      hashUnit(h >> 17) < coverOdds(SCENE3D_COVER_LOG, 0.17f)) {
    /* A fallen log across the middle, where it lies clear of the trunks. */
    uint32_t hl = hashSquare(mx, my, 1841u);
    UtDeadwood log;
    uint8_t bark[4], cut[4];
    float sc = coverScale(SCENE3D_COVER_LOG, 0.08f);
    log.fx = 0.42f + 0.16f * hashUnit(hl);
    log.fz = 0.42f + 0.16f * hashUnit(hl >> 8);
    coverSpot(SCENE3D_COVER_LOG, &log.fx, &log.fz);
    log.half = (0.15f + 0.07f * hashUnit(hl >> 16)) * sc;
    log.turn = hashUnit(hl >> 24) * PI_F;
    log.clear = 0.03f;
    {
      float a[2], b[2];
      int k;
      bool clear = true;
      utDeadwoodEnds(&log, a, b);
      for (k = 0; k < trunks && clear; k++) {
        clear = utFromLength(trunk[k][0], trunk[k][1], a, b) >=
                DW_TRUNK_CLEAR + log.clear;
      }
      if (clear) {
        float y = softHeightIn(soft, mx, my, log.fx, log.fz);
        shaded(bark, kBark, 0.85f + 0.25f * hashUnit(hl >> 12), tint);
        shaded(cut, kCut, 1.0f, tint);
        coverAt(&at, (float)mx + log.fx, y, (float)my + log.fz, log.turn,
                log.half / scene3dCoverNominal(SCENE3D_COVER_LOG), bark, bark);
        memcpy(at.inner, cut, 4);
        if (!coverTake(out, scratch, SCENE3D_COVER_LOG, hl, &at, &ok)) {
          ok = ultraLog(out, (float)mx + log.fx, y, (float)my + log.fz,
                        log.half, (0.024f + 0.012f * hashUnit(hl >> 20)) * sc,
                        log.turn, 5, bark, cut);
        }
      }
    }
  }
  if (ok && !firs && coverOn(SCENE3D_COVER_STICK, kForest) &&
      hashUnit(h >> 19) < coverOdds(SCENE3D_COVER_STICK, 0.45f) &&
      ultraFloorSpot(mx, my, spot + 3, 1853u, 0.08f, trunk, trunks, wood,
                     pieces, &fx, &fz)) {
    /* A stick. */
    uint32_t hk = hashSquare(mx, my, 1851u);
    uint8_t bark[4];
    float y, half, sc = coverScale(SCENE3D_COVER_STICK, 0.02f);
    coverSpot(SCENE3D_COVER_STICK, &fx, &fz);
    y = softHeightIn(soft, mx, my, fx, fz);
    half = (0.06f + 0.04f * hashUnit(hk >> 4)) * sc;
    shaded(bark, kBark, 0.75f + 0.25f * hashUnit(hk), tint);
    coverAt(&at, (float)mx + fx, y, (float)my + fz, hashUnit(hk >> 8) * PI_F,
            half / scene3dCoverNominal(SCENE3D_COVER_STICK), bark, bark);
    if (!coverTake(out, scratch, SCENE3D_COVER_STICK, hk, &at, &ok)) {
      ok = ultraLog(out, (float)mx + fx, y, (float)my + fz, half, 0.008f * sc,
                    hashUnit(hk >> 8) * PI_F, 3, bark, bark);
    }
  }
  if (ok && coverOn(SCENE3D_COVER_FERN, kForest) &&
      hashUnit(h >> 21) < coverOdds(SCENE3D_COVER_FERN, 0.45f) &&
      ultraFloorSpot(mx, my, spot + 4, 1861u, 0.08f, trunk, trunks, wood,
                     pieces, &fx, &fz)) {
    /* A low fern. */
    uint8_t low[4], tip[4];
    float y, sc = coverScale(SCENE3D_COVER_FERN, 0.08f);
    coverSpot(SCENE3D_COVER_FERN, &fx, &fz);
    y = softHeightIn(soft, mx, my, fx, fz);
    shaded(low, kFernLow, 0.85f + 0.3f * hashUnit(h >> 23), tint);
    shaded(tip, kFernTip, 0.85f + 0.3f * hashUnit(h >> 25), tint);
    coverAt(&at, (float)mx + fx, y, (float)my + fz,
            hashUnit(hashSquare(mx, my, 1871u)) * 2.0f * PI_F,
            0.08f * sc / scene3dCoverNominal(SCENE3D_COVER_FERN), low, tip);
    if (!coverTake(out, scratch, SCENE3D_COVER_FERN, h >> 2, &at, &ok)) {
      ok = ultraClump(out, mx, my, (float)mx + fx, y, (float)my + fz, 5,
                      0.08f * sc, 0.026f * sc, 1871u, low, tip);
    }
  }
  return ok;
}

/* How much darker the forest floor is under a roof of the miniature look's own
 * trees, at a corner whose four squares are all roofed: there the crowns
 * close over it and no sun comes down, where between the whole trees the
 * shadows of their crowns darken it in patches. It goes back to the floor's
 * own colour over the roof's rim, so the floor is one floor. */
#define U_FLOOR_UNDER_ROOF 0.40f

/* Darkens a forest square's painted floor under a roof of crowns. */
static void ultraFloorShade(SoftPaint *paint, const OverviewMap *om, int mx,
                            int my) {
  static const int kAt[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
  float sum = 0.0f;
  int i, k;
  for (i = 0; i < 4; i++) {
    int cx = mx + kAt[i][0], cy = my + kAt[i][1];
    int roofed = (isRoofed(om, cx - 1, cy - 1) ? 1 : 0) +
                 (isRoofed(om, cx, cy - 1) ? 1 : 0) +
                 (isRoofed(om, cx - 1, cy) ? 1 : 0) +
                 (isRoofed(om, cx, cy) ? 1 : 0);
    float shade = 1.0f - U_FLOOR_UNDER_ROOF * (float)roofed / 4.0f;
    for (k = 0; k < 3; k++) paint->corner[i][k] *= shade;
    sum += shade;
  }
  for (k = 0; k < 3; k++) paint->mid[k] *= sum / 4.0f;
}

/* The bare-earth patches the drawer paints in grass (ultraGrass in
 * scene3d.frag.hlsl), from its broad noise alone: 0 none to 1 bare. */
static float ultraGrassWorn(float x, float z) {
  float w = ultraNoise(x * 0.43f + 19.1f, z * 0.43f + 19.1f) * 0.7f + 0.15f;
  w = (w - 0.58f) / 0.22f;
  w = w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
  return w * w * (3.0f - 2.0f * w);
}

/* The small things on a paved field's square in the miniature look: now and
 * then a weed come up in a joint between its slabs, or a cushion of moss there;
 * nothing on a square with a mine or under a pillbox. */
static bool ultraPavingDetail(Scene3dMesh *out, GroundScratch *scratch,
                              bool detail, const GroundSquare *mine,
                              uint8_t flags, const SoftCtx *soft,
                              const uint8_t tint[4]) {
  const Rgb kWeedLow = PALRGB(GRASS_SHADE),
                   kWeedTip = PALRGB(GRASS);
  const Rgb kMoss = PALRGB(MOSS);
  const int kPaving = SCENE3D_COVER_GROUND_PAVING;
  int mx = mine->mx, my = mine->my;
  uint32_t h = hashSquare(mx, my, 1901u);
  /* Along the joint between the square's two rows of slabs. */
  float fx = 0.1f + 0.8f * hashUnit(h >> 4), fz = 0.5f;
  /* A weed below the first odds, moss below the second. */
  float weedOdds = coverOn(SCENE3D_COVER_WEED, kPaving)
                       ? coverOdds(SCENE3D_COVER_WEED, 0.16f)
                       : 0.0f;
  float mossOdds = !coverOn(SCENE3D_COVER_MOSS, kPaving) ? weedOdds
                   : weedOdds == 0.16f &&
                           gCover->kind[SCENE3D_COVER_MOSS].density == 1.0f
                       ? 0.26f
                       : weedOdds + coverOdds(SCENE3D_COVER_MOSS, 0.10f);
  CoverAt at;
  bool ok = true;
  if (!detail || (flags & OVERVIEW_F_MINE) != 0) return true;
  if (hashUnit(h) < weedOdds) {
    uint8_t low[4], tip[4];
    float sc = coverScale(SCENE3D_COVER_WEED, 0.05f);
    coverSpot(SCENE3D_COVER_WEED, &fx, &fz);
    shaded(low, kWeedLow, 0.85f + 0.3f * hashUnit(h >> 12), tint);
    shaded(tip, kWeedTip, 0.95f + 0.3f * hashUnit(h >> 16), tint);
    coverAt(&at, (float)mx + fx, softHeightIn(soft, mx, my, fx, fz),
            (float)my + fz, hashUnit(hashSquare(mx, my, 1911u)) * 2.0f * PI_F,
            0.05f * sc / scene3dCoverNominal(SCENE3D_COVER_WEED), low, tip);
    if (!coverTake(out, scratch, SCENE3D_COVER_WEED, h, &at, &ok)) {
      ok = ultraClump(out, mx, my, (float)mx + fx,
                      softHeightIn(soft, mx, my, fx, fz), (float)my + fz, 4,
                      0.05f * sc, 0.018f * sc, 1911u, low, tip);
    }
  } else if (hashUnit(h) < mossOdds) {
    float sc = coverScale(SCENE3D_COVER_MOSS, 0.012f);
    float radius = (0.035f + 0.02f * hashUnit(h >> 8)) * sc;
    float shade = 0.9f + 0.2f * hashUnit(h >> 24);
    coverSpot(SCENE3D_COVER_MOSS, &fx, &fz);
    coverAt(&at, (float)mx + fx, softHeightIn(soft, mx, my, fx, fz),
            (float)my + fz, hashUnit(h >> 20) * PI_F,
            radius / scene3dCoverNominal(SCENE3D_COVER_MOSS), tint, tint);
    ultraLumpColours(at.low, at.tip, kWeedLow, kMoss, shade, tint);
    if (!coverTake(out, scratch, SCENE3D_COVER_MOSS, h, &at, &ok)) {
      ok = ultraLump(out, (float)mx + fx, softHeightIn(soft, mx, my, fx, fz),
                     (float)my + fz, radius, 0.012f * sc,
                     hashUnit(h >> 20) * PI_F, kWeedLow, kMoss, shade, tint);
    }
  }
  if (ok) ok = coverExtra(out, scratch, kPaving, mx, my, soft, NULL, tint);
  return ok;
}

/* The small things on the flat top of a wall in the miniature look, at y: on
 * one square in three a low cushion of moss rooted in its joints. No grass
 * grows up there: a sound wall's top stays clean stone. */
static bool ultraWallTopDetail(Scene3dMesh *out, int mx, int my, float y,
                               const uint8_t tint[4]) {
  const Rgb kMoss = PALRGB(MOSS),
                   kMossLow = PALRGB(GRASS_SHADE);
  uint32_t h = hashSquare(mx, my, 1931u);
  bool ok = true;
  if (hashUnit(h) < 0.33f) {
    float fx = 0.2f + 0.6f * hashUnit(h >> 4), fz = 0.2f + 0.6f * hashUnit(h >> 8);
    ok = ultraLump(out, (float)mx + fx, y, (float)my + fz,
                   0.06f + 0.05f * hashUnit(h >> 12), 0.02f + 0.015f * hashUnit(h >> 14),
                   hashUnit(h >> 16) * PI_F, kMossLow, kMoss,
                   0.9f + 0.2f * hashUnit(h >> 18), tint);
  }
  return ok;
}

/* The small things on a square of painted ground in the miniature look, in
 * place of addGroundDetail's: on grass, clumps of fine blades in the shades of
 * the grass round them, wild flowers in small clusters, stones, and low bushes
 * along a forest's edge; undergrowth at a forest's edge; reeds in swamp;
 * clods round a crater. Round the eye, grass also has a clump of blades
 * more, now and then a stalk gone to seed and a low broad-leaved weed, drawn
 * only from close by (ultraNearOnly); beside a road, a base or a pillbox it
 * is worn, with fewer clumps and none of those or the flowers. None is as
 * tall as a builder or wide enough to hide a mine, and a square with a mine
 * has none. About thirty triangles to a square of grass on average. */
static bool ultraGroundDetail(Scene3dMesh *out, GroundScratch *scratch,
                              bool detail, const GroundSquare *mine,
                              const GroundSquare next[8], uint8_t flags,
                              const SoftCtx *soft, const OverviewMap *om,
                              bool firs, const uint8_t tint[4]) {
  /* The palette's (scene3d_palette.h). */
  const Rgb kBushLow = PALRGB(GRASS_SHADE),
                   kBushTop = PALRGB(LEAF_LIGHT);
  const Rgb kFernLow = PALRGB(LEAF_DARK),
                   kFernTip = PALRGB(LEAF);
  const Rgb kReedLow = PALRGB(REED),
                   kReedTip = PALRGB(GRASS_DRY);
  const Rgb kStone = PALRGB(STONE),
                   kStoneTop = PALRGB(STONE_LIGHT);
  const Rgb kClod = PALRGB(SOIL);
  const Rgb kPetal[5] = { PALRGB(FLOWER_PALE),
                                 PALRGB(FLOWER_YELLOW),
                                 PALRGB(ROOF_SLATE),
                                 PALRGB(FLOWER_RED),
                                 PALRGB(FOAM) };
  Rgb rgb;
  int mx = mine->mx, my = mine->my;
  uint32_t h = hashSquare(mx, my, 1301u);
  uint8_t low[4], tip[4];
  bool ok = true, byForest = false;
  int count, i;
  CoverAt at;

  if (!detail || (flags & OVERVIEW_F_MINE) != 0) return true;
  for (i = 0; i < 8; i++) {
    byForest = byForest || next[i].kind == SCENE3D_GROUND_FOREST;
  }
#define U_DETAIL_Y(fx, fz) softHeightIn(soft, mx, my, (fx), (fz))
#define U_ON(kind, ground) \
  coverOn(SCENE3D_COVER_##kind, SCENE3D_COVER_GROUND_##ground)
  if (mine->kind == SCENE3D_GROUND_GRASS) {
    /* Beside a road, a base or a pillbox, where tanks drive, the grass is
       worn: fewer clumps, and none of the thick grass, weeds and flowers
       that grow round the eye elsewhere. */
    bool worn = false;
    float grassSc = coverScale(SCENE3D_COVER_GRASS, 0.18f);
    for (i = 0; i < 8; i++) {
      worn = worn || next[i].kind == SCENE3D_GROUND_ROAD ||
             next[i].kind == SCENE3D_GROUND_BASE ||
             next[i].kind == SCENE3D_GROUND_PILL ||
             next[i].kind == SCENE3D_GROUND_BRIDGE;
    }
    /* Clumps of fine blades: none to three, fewer where it is worn, taller
       where the grass is lush. */
    {
      static const int kClumps[8] = { 0, 1, 1, 1, 2, 2, 2, 3 };
      count = kClumps[h & 7u];
      if (worn) count /= 2;
      count = U_ON(GRASS, GRASS) ? coverCount(SCENE3D_COVER_GRASS, count, h)
                                 : 0;
    }
    for (i = 0; i < count && ok; i++) {
      uint32_t hc = hashSquare(mx, my, 1311u + (uint32_t)i * 17u);
      float fx = 0.1f + 0.8f * hashUnit(hc), fz = 0.1f + 0.8f * hashUnit(hc >> 8);
      float dry, tall;
      uint32_t salt = 1321u + (uint32_t)i * 31u;
      coverSpot(SCENE3D_COVER_GRASS, &fx, &fz);
      dry = ultraDryness((float)mx + fx, (float)my + fz);
      tall = (0.11f + 0.07f * (1.0f - dry)) * grassSc;
      if (coverGiven(SCENE3D_COVER_GRASS)) {
        ultraBladeColours((float)mx + fx, (float)my + fz, 1.0f, 0.4f, tint,
                          low, tip);
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hashSquare(mx, my, salt)) * 2.0f * PI_F,
                tall / scene3dCoverNominal(SCENE3D_COVER_GRASS), low, tip);
        if (coverTake(out, scratch, SCENE3D_COVER_GRASS, hc, &at, &ok)) {
          continue;
        }
      }
      ok = ultraGrassClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                           (float)my + fz, 3 + (int)((hc >> 20) % 3u), tall,
                           salt, tint);
    }
    /* Round the eye: more clumps between those, a taller stalk gone to seed
       here and there, and low broad-leaved weeds, each drawn only within
       its own distance of the eye, from four and a half to ten squares. */
    if (!worn) {
      int extra = U_ON(GRASS, GRASS) ? coverCount(SCENE3D_COVER_GRASS, 1, h >> 3)
                                     : 0;
      for (i = 0; i < extra && ok; i++) {
        uint32_t hc = hashSquare(mx, my, 1451u + (uint32_t)i * 13u);
        float fx = 0.08f + 0.84f * hashUnit(hc), fz = 0.08f + 0.84f * hashUnit(hc >> 8);
        float dry, tall, drop = 4.5f + 5.5f * hashUnit(hc >> 16);
        uint32_t first = out->vertCount;
        uint32_t salt = 1461u + (uint32_t)i * 29u;
        coverSpot(SCENE3D_COVER_GRASS, &fx, &fz);
        dry = ultraDryness((float)mx + fx, (float)my + fz);
        tall = (0.08f + 0.06f * (1.0f - dry)) * grassSc;
        if (coverGiven(SCENE3D_COVER_GRASS)) {
          ultraBladeColours((float)mx + fx, (float)my + fz, 1.0f, 0.4f, tint,
                            low, tip);
          coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                  hashUnit(hashSquare(mx, my, salt)) * 2.0f * PI_F,
                  tall / scene3dCoverNominal(SCENE3D_COVER_GRASS), low, tip);
          at.drop = drop;
          if (coverTake(out, scratch, SCENE3D_COVER_GRASS, hc, &at, &ok)) {
            continue;
          }
        }
        ok = ultraGrassClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                             (float)my + fz, 5, tall, salt, tint);
        if (ok) ultraNearOnly(out, first, drop);
      }
      if (ok && U_ON(SEED, GRASS) &&
          hashUnit(h >> 7) < coverOdds(SCENE3D_COVER_SEED, 0.4f)) {
        /* A stalk gone to seed: a thin stem and a pale head on it, swaying
           as one. */
        uint32_t hs = hashSquare(mx, my, 1471u);
        float fx = 0.1f + 0.8f * hashUnit(hs), fz = 0.1f + 0.8f * hashUnit(hs >> 8);
        float sc = coverScale(SCENE3D_COVER_SEED, 0.30f);
        float y, tall = (0.19f + 0.09f * hashUnit(hs >> 16)) * sc;
        float a = hashUnit(hs >> 4) * 2.0f * PI_F;
        float lx = (cosf(a) * 0.03f - 0.95f * 0.035f) * sc;
        float lz = (sinf(a) * 0.03f - 0.32f * 0.035f) * sc;
        float x, z, drop = 5.0f + 5.0f * hashUnit(hs >> 20);
        uint32_t first = out->vertCount;
        const Rgb kSeed = PALRGB(GRASS_DRY),
                         kSeedTip = PALRGB(FLOWER_PALE);
        uint8_t foot[4], head[4], headTip[4];
        coverSpot(SCENE3D_COVER_SEED, &fx, &fz);
        y = U_DETAIL_Y(fx, fz);
        x = (float)mx + fx;
        z = (float)my + fz;
        ultraBladeColours(x, z, 0.95f, 0.8f, tint, foot, tip);
        follow(rgb, kSeed, kBuiltIn.grass, gColours->grass);
        shaded(head, rgb, 0.9f + 0.2f * hashUnit(hs >> 12), tint);
        follow(rgb, kSeedTip, kBuiltIn.grass, gColours->grass);
        shaded(headTip, rgb, 1.0f, tint);
        coverAt(&at, x, y, z, a,
                tall / scene3dCoverNominal(SCENE3D_COVER_SEED), foot, head);
        memcpy(at.inner, headTip, 4);
        at.drop = drop;
        if (!coverTake(out, scratch, SCENE3D_COVER_SEED, hs, &at, &ok)) {
          ok = ultraBlade(out, x, y, z, 0.0035f * sc, tall, lx, lz,
                          a + PI_F * 0.5f, x, z, foot, head) &&
               ultraBlade(out, x + lx * 0.72f, y + tall * 0.72f + 0.01f * sc,
                          z + lz * 0.72f, 0.008f * sc, tall * 0.32f, lx * 0.4f,
                          lz * 0.4f, a + PI_F * 0.5f, x, z, head, headTip);
          if (ok) {
            ultraSwayStem(out, first, x, y, z);
            ultraNearOnly(out, first, drop);
          }
        }
      }
      if (ok && U_ON(DOCK, GRASS) &&
          hashUnit(h >> 11) < coverOdds(SCENE3D_COVER_DOCK, 0.25f)) {
        /* A low weed with broad dark leaves, plantain or dock. */
        const Rgb kLeaf = PALRGB(GRASS_SHADE),
                         kLeafMiddle = PALRGB(GRASS);
        uint32_t hw = hashSquare(mx, my, 1481u);
        float fx = 0.12f + 0.76f * hashUnit(hw), fz = 0.12f + 0.76f * hashUnit(hw >> 8);
        float sc = coverScale(SCENE3D_COVER_DOCK, 0.08f);
        float radius = (0.05f + 0.03f * hashUnit(hw >> 16)) * sc;
        float drop = 4.5f + 4.0f * hashUnit(hw >> 24);
        uint32_t first = out->vertCount;
        uint8_t middle[4], edge[4];
        coverSpot(SCENE3D_COVER_DOCK, &fx, &fz);
        follow(rgb, kLeafMiddle, kBuiltIn.grass, gColours->grass);
        shaded(middle, rgb, 0.9f + 0.2f * hashUnit(hw >> 4), tint);
        follow(rgb, kLeaf, kBuiltIn.grass, gColours->grass);
        shaded(edge, rgb, 0.8f + 0.25f * hashUnit(hw >> 12), tint);
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hw >> 20) * 2.0f * PI_F,
                radius / scene3dCoverNominal(SCENE3D_COVER_DOCK), middle, edge);
        at.drop = drop;
        if (!coverTake(out, scratch, SCENE3D_COVER_DOCK, hw, &at, &ok)) {
          ok = ultraRosette(out, (float)mx + fx, U_DETAIL_Y(fx, fz),
                            (float)my + fz, radius,
                            hashUnit(hw >> 20) * 2.0f * PI_F, middle, edge);
          if (ok) ultraNearOnly(out, first, drop);
        }
      }
    }
    /* Wild flowers in small drifts of one colour: little heads clustered on
       thin stems, pale at the rim and the colour of the middle at the top. */
    if (!worn && U_ON(FLOWER, GRASS) &&
        hashUnit(h >> 4) < coverOdds(SCENE3D_COVER_FLOWER, 0.24f)) {
      const Rgb kMiddle[5] = { PALRGB(FLOWER_YELLOW),
                                      PALRGB(LEAF_AUTUMN),
                                      PALRGB(FLOWER_PALE),
                                      PALRGB(BRICK_DARK),
                                      PALRGB(FLOWER_YELLOW) };
      int kind = (int)((h >> 12) % 5u);
      const uint8_t *petal = kPetal[kind];
      int heads = 2 + (int)((h >> 15) % 3u);
      float cx = 0.2f + 0.6f * hashUnit(h >> 9), cz = 0.2f + 0.6f * hashUnit(h >> 18);
      float gy, sc = coverScale(SCENE3D_COVER_FLOWER, 0.12f);
      coverSpot(SCENE3D_COVER_FLOWER, &cx, &cz);
      gy = U_DETAIL_Y(cx, cz);
      if (coverGiven(SCENE3D_COVER_FLOWER)) {
        ultraBladeColours((float)mx + cx, (float)my + cz, 0.95f, 0.3f, tint,
                          low, tip);
        shaded(tip, petal, 1.0f, tint);
        coverAt(&at, (float)mx + cx, gy, (float)my + cz,
                hashUnit(h >> 21) * 2.0f * PI_F, sc, low, tip);
        shaded(at.inner, kMiddle[kind], 1.0f, tint);
        if (coverTake(out, scratch, SCENE3D_COVER_FLOWER, h >> 5, &at, &ok)) {
          heads = 0;
        }
      }
      for (i = 0; i < heads && ok; i++) {
        uint32_t hf = hashSquare(mx, my, 1341u + (uint32_t)i);
        float a = hashUnit(hf) * 2.0f * PI_F, r = 0.07f * hashUnit(hf >> 8) * sc;
        float x = (float)mx + cx + cosf(a) * r, z = (float)my + cz + sinf(a) * r;
        float tall = (0.05f + 0.05f * hashUnit(hf >> 16)) * sc;
        float lx = ((hashUnit(hf >> 20) - 0.5f) * 0.03f - 0.95f * 0.012f) * sc;
        float lz = ((hashUnit(hf >> 24) - 0.5f) * 0.03f - 0.32f * 0.012f) * sc;
        float size = (0.010f + 0.006f * hashUnit(hf >> 4)) * sc;
        uint32_t stem = out->vertCount;
        uint8_t midCol[4];
        ultraBladeColours(x, z, 0.95f, 0.3f, tint, low, tip);
        ok = ultraBlade(out, x, gy, z, 0.003f * sc, tall, lx, lz, a, x, z, low,
                        low);
        shaded(tip, petal, 0.9f + 0.15f * hashUnit(hf >> 6), tint);
        shaded(midCol, kMiddle[kind], 1.0f, tint);
        ok = ok && ultraFlowerHead(out, x + lx, gy + tall, z + lz, size,
                                   hashUnit(hf >> 12) * PI_F, tip, midCol);
        if (ok) ultraSwayStem(out, stem, x, gy, z);
      }
    }
    /* Chunky tufts of coarser, yellower grass, in drifts some squares
       across, as flock tufts lie on a modeller's board; none on bare
       earth or worn grass. */
    if (!worn && U_ON(TUFT, GRASS)) {
      float drift = ultraNoise((float)mx * 0.37f + 5.3f, (float)my * 0.37f + 5.3f);
      float bare = ultraGrassWorn((float)mx + 0.5f, (float)my + 0.5f);
      int tufts = drift > 0.62f ? 2 : drift > 0.45f ? 1 : 0;
      float sc = coverScale(SCENE3D_COVER_TUFT, 0.095f);
      if (bare > 0.5f) tufts = 0;
      tufts = coverCount(SCENE3D_COVER_TUFT, tufts, h >> 6);
      for (i = 0; i < tufts && ok; i++) {
        const Rgb kTuftLow = PALRGB(GRASS),
                         kTuftTip = PALRGB(GRASS_DRY);
        uint32_t ht = hashSquare(mx, my, 1491u + (uint32_t)i * 7u);
        float fx = 0.12f + 0.76f * hashUnit(ht), fz = 0.12f + 0.76f * hashUnit(ht >> 8);
        float tall;
        uint8_t foot[4];
        if (hashUnit(ht >> 16) > 0.7f) continue;
        coverSpot(SCENE3D_COVER_TUFT, &fx, &fz);
        tall = (0.06f + 0.035f * hashUnit(ht >> 20)) * sc;
        follow(rgb, kTuftLow, kBuiltIn.grass, gColours->grass);
        shaded(foot, rgb, 0.85f + 0.2f * hashUnit(ht >> 4), tint);
        follow(rgb, kTuftTip, kBuiltIn.grass, gColours->grass);
        shaded(tip, rgb, 0.9f + 0.25f * hashUnit(ht >> 12), tint);
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hashSquare(mx, my, 1501u + (uint32_t)i * 11u)) * 2.0f *
                    PI_F,
                tall / scene3dCoverNominal(SCENE3D_COVER_TUFT), foot, tip);
        if (coverTake(out, scratch, SCENE3D_COVER_TUFT, ht, &at, &ok)) continue;
        ok = ultraClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                        (float)my + fz, 6, tall, 0.022f * sc,
                        1501u + (uint32_t)i * 11u, foot, tip);
      }
    }
    /* Stones lying in the grass, many more on bare earth, and more where a
       neighbour stands a cliff above. */
    for (i = 0; i < 4 && ok && U_ON(STONE, GRASS); i++) {
      uint32_t hs = hashSquare(mx, my, 1361u + (uint32_t)i);
      bool cliff = next[i].kind != SCENE3D_GROUND_UNSEEN &&
                   next[i].height - mine->height > SCENE3D_CLIFF_STEP;
      float fx, fz, size, shade;
      float bare = ultraGrassWorn((float)mx + 0.5f, (float)my + 0.5f);
      float sc = coverScale(SCENE3D_COVER_STONE, 0.063f * 0.8f);
      if (hashUnit(hs) > coverOdds(SCENE3D_COVER_STONE,
                                   cliff ? 0.6f : 0.07f + 0.25f * bare)) {
        continue;
      }
      if (cliff) {
        fx = 0.5f + (float)kEdges[i].dx * 0.24f +
             (hashUnit(hs >> 4) - 0.5f) * 0.4f * (kEdges[i].dx == 0 ? 1.0f : 0.2f);
        fz = 0.5f + (float)kEdges[i].dy * 0.24f +
             (hashUnit(hs >> 8) - 0.5f) * 0.4f * (kEdges[i].dy == 0 ? 1.0f : 0.2f);
      } else {
        fx = 0.1f + 0.8f * hashUnit(hs >> 4);
        fz = 0.1f + 0.8f * hashUnit(hs >> 8);
      }
      coverSpot(SCENE3D_COVER_STONE, &fx, &fz);
      /* A chunky stone, a little sunk, paler on top. */
      size = (0.028f + 0.035f * hashUnit(hs >> 12)) * sc;
      shade = 0.85f + 0.25f * hashUnit(hs >> 6);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hs) * PI_F,
              size / scene3dCoverNominal(SCENE3D_COVER_STONE), tint, tint);
      ultraLumpColours(at.low, at.tip, kStone, kStoneTop, shade, tint);
      if (coverTake(out, scratch, SCENE3D_COVER_STONE, hs, &at, &ok)) continue;
      ok = ultraLump(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                     size, size * (0.5f + 0.3f * hashUnit(hs >> 2)),
                     hashUnit(hs) * PI_F, kStone, kStoneTop, shade, tint);
    }
    /* Low bushes: along a forest's edge, on the side it lies, and now and
       then in open grass. */
    if (byForest) {
      count = 1 + (int)((h >> 20) % 2u);
      count = U_ON(BUSH, GRASS) ? coverCount(SCENE3D_COVER_BUSH, count, h >> 8)
                                : 0;
    } else {
      count = U_ON(BUSH, GRASS) &&
                      hashUnit(h >> 22) < coverOdds(SCENE3D_COVER_BUSH, 0.02f)
                  ? 1
                  : 0;
    }
    for (i = 0; i < count && ok; i++) {
      uint32_t hb = hashSquare(mx, my, 1381u + (uint32_t)i);
      float fx = 0.18f + 0.64f * hashUnit(hb), fz = 0.18f + 0.64f * hashUnit(hb >> 8);
      float sc = coverScale(SCENE3D_COVER_BUSH, 0.117f);
      float radius = (0.05f + 0.04f * hashUnit(hb >> 16)) * sc;
      float tall;
      int k;
      if (byForest) {
        /* Towards the forest beside it. */
        for (k = 0; k < 4; k++) {
          if (next[k].kind != SCENE3D_GROUND_FOREST) continue;
          fx = kEdges[k].dx < 0 ? 0.15f : kEdges[k].dx > 0 ? 0.85f : fx;
          fz = kEdges[k].dy < 0 ? 0.15f : kEdges[k].dy > 0 ? 0.85f : fz;
          break;
        }
      }
      coverSpot(SCENE3D_COVER_BUSH, &fx, &fz);
      tall = radius * (0.9f + 0.4f * hashUnit(hb >> 20));
      shaded(low, kBushLow, 0.85f + 0.3f * hashUnit(hb >> 4), tint);
      shaded(tip, kBushTop, 0.85f + 0.3f * hashUnit(hb >> 12), tint);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hb >> 24) * PI_F,
              radius / scene3dCoverNominal(SCENE3D_COVER_BUSH), low, tip);
      if (coverTake(out, scratch, SCENE3D_COVER_BUSH, hb, &at, &ok)) continue;
      ok = ultraBush(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                     radius, tall, hashUnit(hb >> 24) * PI_F, low, tip);
    }
  } else if (mine->kind == SCENE3D_GROUND_FOREST) {
    /* The floor's cover everywhere in a forest, and ferns and undergrowth
       at its edge, between its trees. */
    float trunk[SCENE3D_TREES_PER_SQUARE][2];
    UtDeadwood wood[UT_DEADWOOD_MAX];
    int trunks = utTrunksAt(om, mx, my, trunk);
    int pieces = firs ? utDeadwoodAt(om, mx, my, wood) : 0;
    /* A bush or a fern each, by hash: as many as the commoner of the two
       wants, each kept by its own share of that. */
    float dBush = U_ON(BUSH, FOREST) ? gCover->kind[SCENE3D_COVER_BUSH].density
                                     : 0.0f;
    float dFern = U_ON(FERN, FOREST) ? gCover->kind[SCENE3D_COVER_FERN].density
                                     : 0.0f;
    float most = dBush > dFern ? dBush : dFern;
    bool asBuilt = dBush == 1.0f && dFern == 1.0f;
    ok = ultraForestFloor(out, scratch, om, mx, my, firs, soft, tint);
    count = scene3dGroundForestIsDeep(om, mx, my) ? 0 : 1 + (int)(h % 3u);
    if (!asBuilt) count = (int)floorf((float)count * most + coverUnit(h));
    for (i = 0; i < count && ok; i++) {
      uint32_t hf = hashSquare(mx, my, 1401u + (uint32_t)i);
      float fx = 0.1f + 0.8f * hashUnit(hf), fz = 0.1f + 0.8f * hashUnit(hf >> 8);
      bool bush = ((hf >> 20) & 1u) != 0u;
      int kind = bush ? SCENE3D_COVER_BUSH : SCENE3D_COVER_FERN;
      if (!asBuilt && coverUnit(hf) * most >= (bush ? dBush : dFern)) continue;
      coverSpot(kind, &fx, &fz);
      /* Not in a trunk, nor on the wood lying there. */
      if (!utFloorClear(fx, fz, 0.06f, trunk, trunks, wood, pieces)) continue;
      shaded(low, kFernLow, 0.85f + 0.3f * hashUnit(hf >> 4), tint);
      shaded(tip, kFernTip, 0.85f + 0.3f * hashUnit(hf >> 12), tint);
      if (bush) {
        float sc = coverScale(SCENE3D_COVER_BUSH, 0.07f);
        float radius = (0.06f + 0.04f * hashUnit(hf >> 16)) * sc;
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hf >> 24) * PI_F,
                radius / scene3dCoverNominal(SCENE3D_COVER_BUSH), low, tip);
        if (coverTake(out, scratch, SCENE3D_COVER_BUSH, hf, &at, &ok)) continue;
        ok = ultraBush(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                       radius, 0.07f * sc, hashUnit(hf >> 24) * PI_F, low, tip);
      } else {
        float sc = coverScale(SCENE3D_COVER_FERN, 0.09f);
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hashSquare(mx, my, 1411u + (uint32_t)i * 13u)) * 2.0f *
                    PI_F,
                0.09f * sc / scene3dCoverNominal(SCENE3D_COVER_FERN), low, tip);
        if (coverTake(out, scratch, SCENE3D_COVER_FERN, hf, &at, &ok)) continue;
        ok = ultraClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                        (float)my + fz, 5, 0.09f * sc, 0.03f * sc,
                        1411u + (uint32_t)i * 13u, low, tip);
      }
    }
  } else if (mine->kind == SCENE3D_GROUND_SWAMP) {
    /* Reeds: two or three clumps, tall and pale at the tips. */
    float sc = coverScale(SCENE3D_COVER_REED, 0.24f);
    unsigned water = 0u;
    int edges = 0, edge = 0, own;
    count = U_ON(REED, SWAMP) ? coverCount(SCENE3D_COVER_REED, 2 + (int)(h % 2u), h)
                              : 0;
    if (scratch->marsh && count > 0) {
      /* As marsh: one clump inside it, and more along water. */
      if (marshReeds(next, &water) < 1.0f) count = 1;
      for (i = 0; i < 4; i++) {
        if (water & (1u << i)) edges += MARSH_EDGE_REEDS;
      }
    }
    own = count;
    count += edges;
    for (i = 0; i < count && ok; i++) {
      uint32_t hr = hashSquare(mx, my, 1421u + (uint32_t)i);
      float fx = 0.15f + 0.7f * hashUnit(hr), fz = 0.15f + 0.7f * hashUnit(hr >> 8);
      if (i >= own) {
        while (!(water & (1u << edge))) edge++;
        marshEdgeSpot(edge, hr, &fx, &fz);
        if ((i - own) % MARSH_EDGE_REEDS == MARSH_EDGE_REEDS - 1) edge++;
      }
      coverSpot(SCENE3D_COVER_REED, &fx, &fz);
      follow(rgb, kReedLow, kBuiltIn.swamp, gColours->swamp);
      shaded(low, rgb, 0.85f + 0.3f * hashUnit(hr >> 4), tint);
      follow(rgb, kReedTip, kBuiltIn.swamp, gColours->swamp);
      shaded(tip, rgb, 0.85f + 0.3f * hashUnit(hr >> 12), tint);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hashSquare(mx, my, 1431u + (uint32_t)i * 11u)) * 2.0f *
                  PI_F,
              0.20f * sc / scene3dCoverNominal(SCENE3D_COVER_REED), low, tip);
      if (coverTake(out, scratch, SCENE3D_COVER_REED, hr, &at, &ok)) continue;
      ok = ultraClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                      (float)my + fz, 4 + (int)((hr >> 20) % 3u), 0.20f * sc,
                      0.016f * sc, 1431u + (uint32_t)i * 11u, low, tip);
    }
    /* Tussocks of pale dead grass and moss, low and round, and on one
       square in ten a log half sunk in the mud. */
    count = U_ON(TUSSOCK, SWAMP)
                ? coverCount(SCENE3D_COVER_TUSSOCK, (int)((h >> 5) % 3u), h >> 2)
                : 0;
    for (i = 0; i < count && ok; i++) {
      const Rgb kTussock = PALRGB(GRASS_DRY),
                       kTussockLow = PALRGB(REED),
                       kMossTop = PALRGB(MOSS);
      uint32_t ht = hashSquare(mx, my, 1961u + (uint32_t)i);
      float fx = 0.15f + 0.7f * hashUnit(ht), fz = 0.15f + 0.7f * hashUnit(ht >> 8);
      float sc = coverScale(SCENE3D_COVER_TUSSOCK, 0.06f);
      float radius = (0.06f + 0.04f * hashUnit(ht >> 12)) * sc;
      float shade = 0.85f + 0.25f * hashUnit(ht >> 22);
      const uint8_t *topRgb = (ht >> 20) & 1u ? kTussock : kMossTop;
      coverSpot(SCENE3D_COVER_TUSSOCK, &fx, &fz);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(ht >> 16) * PI_F,
              radius / scene3dCoverNominal(SCENE3D_COVER_TUSSOCK), tint, tint);
      ultraLumpColours(at.low, at.tip, kTussockLow, topRgb, shade, tint);
      if (coverTake(out, scratch, SCENE3D_COVER_TUSSOCK, ht, &at, &ok)) continue;
      ok = ultraLump(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                     radius, radius * 0.6f, hashUnit(ht >> 16) * PI_F, kTussockLow,
                     topRgb, shade, tint);
    }
    if (ok && U_ON(LOG, SWAMP) &&
        hashUnit(h >> 9) < coverOdds(SCENE3D_COVER_LOG, 0.10f)) {
      const Rgb kBark = PALRGB(WOOD),
                       kCut = PALRGB(WOOD_PALE);
      uint32_t hl = hashSquare(mx, my, 1971u);
      float fx = 0.35f + 0.3f * hashUnit(hl), fz = 0.35f + 0.3f * hashUnit(hl >> 8);
      float sc = coverScale(SCENE3D_COVER_LOG, 0.08f);
      float r = (0.026f + 0.01f * hashUnit(hl >> 12)) * sc;
      float half = (0.16f + 0.06f * hashUnit(hl >> 20)) * sc;
      uint8_t bark[4], cut[4];
      coverSpot(SCENE3D_COVER_LOG, &fx, &fz);
      shaded(bark, kBark, 0.7f + 0.2f * hashUnit(hl >> 16), tint);
      shaded(cut, kCut, 0.85f, tint);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz) - r * 0.6f, (float)my + fz,
              hashUnit(hl >> 24) * PI_F,
              half / scene3dCoverNominal(SCENE3D_COVER_LOG), bark, bark);
      memcpy(at.inner, cut, 4);
      if (!coverTake(out, scratch, SCENE3D_COVER_LOG, hl, &at, &ok)) {
        ok = ultraLog(out, (float)mx + fx, U_DETAIL_Y(fx, fz) - r * 0.6f,
                      (float)my + fz, half, r, hashUnit(hl >> 24) * PI_F, 5,
                      bark, cut);
      }
    }
  } else if (mine->kind == SCENE3D_GROUND_RUBBLE) {
    /* Weeds come up through the rubble. */
    count = U_ON(WEED, RUBBLE) ? coverCount(SCENE3D_COVER_WEED, (int)(h % 3u), h)
                               : 0;
    for (i = 0; i < count && ok; i++) {
      const Rgb kWeedLow = PALRGB(GRASS_SHADE),
                       kWeedTip = PALRGB(GRASS);
      uint32_t hw = hashSquare(mx, my, 1981u + (uint32_t)i);
      float fx = 0.1f + 0.8f * hashUnit(hw), fz = 0.1f + 0.8f * hashUnit(hw >> 8);
      float sc = coverScale(SCENE3D_COVER_WEED, 0.09f);
      float tall = (0.06f + 0.03f * hashUnit(hw >> 20)) * sc;
      coverSpot(SCENE3D_COVER_WEED, &fx, &fz);
      shaded(low, kWeedLow, 0.85f + 0.3f * hashUnit(hw >> 12), tint);
      shaded(tip, kWeedTip, 0.9f + 0.3f * hashUnit(hw >> 16), tint);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hashSquare(mx, my, 1991u + (uint32_t)i * 13u)) * 2.0f *
                  PI_F,
              tall / scene3dCoverNominal(SCENE3D_COVER_WEED), low, tip);
      if (coverTake(out, scratch, SCENE3D_COVER_WEED, hw, &at, &ok)) continue;
      ok = ultraClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                      (float)my + fz, 5, tall, 0.022f * sc,
                      1991u + (uint32_t)i * 13u, low, tip);
    }
  } else if (mine->kind == SCENE3D_GROUND_ROAD) {
    /* On the verge beside the asphalt: now and then a clump of weeds and a
       stone, in a corner or along a side the road does not run on to. */
    static const float kVerge[8][2] = {
      { 0.09f, 0.09f }, { 0.91f, 0.09f }, { 0.91f, 0.91f }, { 0.09f, 0.91f },
      { 0.50f, 0.09f }, { 0.50f, 0.91f }, { 0.91f, 0.50f }, { 0.09f, 0.50f }
    };
    bool road[4];
    bool asBuilt = gCover->kind[SCENE3D_COVER_WEED].density == 1.0f &&
                   gCover->kind[SCENE3D_COVER_STONE].density == 1.0f &&
                   U_ON(WEED, ROAD) && U_ON(STONE, ROAD);
    int spots[8], spare = 0;
    for (i = 0; i < 4; i++) road[i] = isRoadLike(next[i].kind);
    for (i = 0; i < 8; i++) {
      bool verge;
      if (i < 4) {
        /* A corner: asphalt only inside a field of road. */
        int we = kVerge[i][0] < 0.5f ? 3 : 2, ns = kVerge[i][1] < 0.5f ? 0 : 1;
        verge = !(road[we] && road[ns]);
      } else {
        verge = !road[i == 4 ? 0 : i == 5 ? 1 : i == 6 ? 2 : 3];
      }
      if (verge) spots[spare++] = i;
    }
    for (i = 0; i < 2 && ok && spare > 0; i++) {
      const Rgb kWeedLow = PALRGB(GRASS_SHADE),
                       kWeedTip = PALRGB(GRASS_DRY);
      uint32_t hv = hashSquare(mx, my, 2001u + (uint32_t)i);
      int at0 = spots[(hv >> 4) % (uint32_t)spare];
      float fx = kVerge[at0][0] + (hashUnit(hv >> 8) - 0.5f) * (at0 < 4 ? 0.06f : 0.3f);
      float fz = kVerge[at0][1] + (hashUnit(hv >> 12) - 0.5f) * (at0 < 4 ? 0.06f : 0.3f);
      /* A weed below the first odds, a stone below the second. */
      float pWeed = i == 0 ? 0.40f : 0.18f, pStone = i == 0 ? 0.55f : 0.26f;
      if (!asBuilt) {
        float w = U_ON(WEED, ROAD) ? coverOdds(SCENE3D_COVER_WEED, pWeed) : 0.0f;
        float st = U_ON(STONE, ROAD)
                       ? coverOdds(SCENE3D_COVER_STONE, pStone - pWeed)
                       : 0.0f;
        pWeed = w;
        pStone = w + st;
      }
      if (at0 >= 4) {
        /* Keep it in the verge's band across the side. */
        if (kVerge[at0][0] == 0.5f) fz = kVerge[at0][1];
        else fx = kVerge[at0][0];
      }
      if (hashUnit(hv) < pWeed) {
        float sc = coverScale(SCENE3D_COVER_WEED, 0.09f);
        float tall = (0.06f + 0.03f * hashUnit(hv >> 24)) * sc;
        coverSpot(SCENE3D_COVER_WEED, &fx, &fz);
        shaded(low, kWeedLow, 0.85f + 0.3f * hashUnit(hv >> 16), tint);
        shaded(tip, kWeedTip, 0.85f + 0.3f * hashUnit(hv >> 20), tint);
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hashSquare(mx, my, 2011u + (uint32_t)i * 17u)) * 2.0f *
                    PI_F,
                tall / scene3dCoverNominal(SCENE3D_COVER_WEED), low, tip);
        if (coverTake(out, scratch, SCENE3D_COVER_WEED, hv, &at, &ok)) continue;
        ok = ultraClump(out, mx, my, (float)mx + fx, U_DETAIL_Y(fx, fz),
                        (float)my + fz, 5, tall, 0.022f * sc,
                        2011u + (uint32_t)i * 17u, low, tip);
      } else if (hashUnit(hv) < pStone) {
        float sc = coverScale(SCENE3D_COVER_STONE, 0.027f);
        float size = (0.025f + 0.02f * hashUnit(hv >> 16)) * sc;
        float shade = 0.85f + 0.2f * hashUnit(hv >> 24);
        coverSpot(SCENE3D_COVER_STONE, &fx, &fz);
        coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                hashUnit(hv >> 20) * PI_F,
                size / scene3dCoverNominal(SCENE3D_COVER_STONE), tint, tint);
        ultraLumpColours(at.low, at.tip, kStone, kStoneTop, shade, tint);
        if (coverTake(out, scratch, SCENE3D_COVER_STONE, hv, &at, &ok)) continue;
        ok = ultraLump(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                       size, size * 0.6f, hashUnit(hv >> 20) * PI_F, kStone,
                       kStoneTop, shade, tint);
      }
    }
  } else if (mine->kind == SCENE3D_GROUND_CRATER) {
    /* Stones thrown out with the earth, lying round the rim. */
    count = U_ON(STONE, CRATER)
                ? coverCount(SCENE3D_COVER_STONE, 1 + (int)((h >> 6) % 2u), h)
                : 0;
    for (i = 0; i < count && ok; i++) {
      uint32_t hc = hashSquare(mx, my, 2021u + (uint32_t)i);
      float a = hashUnit(hc) * 2.0f * PI_F;
      float r = 0.42f + 0.06f * hashUnit(hc >> 8);
      float fx = 0.5f + cosf(a) * r, fz = 0.5f + sinf(a) * r;
      float sc = coverScale(SCENE3D_COVER_STONE, 0.03f);
      float size = (0.025f + 0.025f * hashUnit(hc >> 12)) * sc;
      float shade = 0.65f + 0.2f * hashUnit(hc >> 20);
      coverSpot(SCENE3D_COVER_STONE, &fx, &fz);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hc >> 16) * PI_F,
              size / scene3dCoverNominal(SCENE3D_COVER_STONE), tint, tint);
      ultraLumpColours(at.low, at.tip, kClod, kStone, shade, tint);
      if (coverTake(out, scratch, SCENE3D_COVER_STONE, hc, &at, &ok)) continue;
      ok = ultraLump(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                     size, size * 0.6f, hashUnit(hc >> 16) * PI_F, kClod,
                     kStone, shade, tint);
    }
  }
  if (mine->kind == SCENE3D_GROUND_CRATER) {
    /* Clods thrown up round the rim. */
    float sc = coverScale(SCENE3D_COVER_CLOD, 0.03f);
    count = U_ON(CLOD, CRATER)
                ? coverCount(SCENE3D_COVER_CLOD, 3 + (int)(h % 3u), h >> 4)
                : 0;
    for (i = 0; i < count && ok; i++) {
      uint32_t hc = hashSquare(mx, my, 1441u + (uint32_t)i);
      float a = hashUnit(hc) * 2.0f * PI_F;
      float r = 0.40f + 0.08f * hashUnit(hc >> 8);
      float fx = 0.5f + cosf(a) * r, fz = 0.5f + sinf(a) * r;
      float size = (0.022f + 0.025f * hashUnit(hc >> 12)) * sc;
      coverSpot(SCENE3D_COVER_CLOD, &fx, &fz);
      shaded(low, kClod, 0.6f + 0.2f * hashUnit(hc >> 4), tint);
      shaded(tip, kClod, 0.9f + 0.2f * hashUnit(hc >> 16), tint);
      coverAt(&at, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
              hashUnit(hc >> 20) * PI_F,
              size / scene3dCoverNominal(SCENE3D_COVER_CLOD), low, tip);
      if (coverTake(out, scratch, SCENE3D_COVER_CLOD, hc, &at, &ok)) continue;
      ok = addSpike(out, (float)mx + fx, U_DETAIL_Y(fx, fz), (float)my + fz,
                    size, size * 0.6f, 0.0f, 0.0f, hashUnit(hc >> 20) * PI_F,
                    low, tip);
    }
  }
  {
    int ground = coverGroundOf(mine->kind);
    if (ok && ground >= 0) {
      ok = coverExtra(out, scratch, ground, mx, my, soft, NULL, tint);
    }
  }
#undef U_ON
#undef U_DETAIL_Y
  return ok;
}

/* ---- rocks along a shore in the miniature look ----
 *
 * Boulders and outcrops of grey-brown rock along shores, many where a sea's
 * shore runs steep and few on its sandy beaches, a few on a river's banks,
 * some standing in the shallows. Each is a lumpy dome sunk a little into the
 * ground or the bed, a ring of white water round it where it stands in the
 * water. Its vertices carry how far they stand over the water as the ground
 * does (shoreAbove), so the drawer darkens them where they are wet and puts
 * white water lapping at the waterline. None stands beside a road, a
 * building, a pillbox, a base, a bridge or a boat. */

#define ROCK_SIDES 7
#define ROCK_FOAM_SIDES 12

/* A ring of white water round a rock where it stands in the water, at
 * (x, z) on the water's surface at y, from `inner` out to `outer`. */
static bool ultraRockFoam(Scene3dMesh *foam, float x, float y, float z,
                          float inner, float outer, float amount,
                          const uint8_t tint[4]) {
  const Rgb kWhiteRgb = PALRGB(ROCK_FOAM);
  uint8_t col[4];
  uint32_t base = foam->vertCount;
  int i, k;
  if (!scene3dMeshReserve(foam, 2 * ROCK_FOAM_SIDES, 6 * ROCK_FOAM_SIDES)) {
    return false;
  }
  shaded(col, kWhiteRgb, 1.0f, tint);
  for (i = 0; i < ROCK_FOAM_SIDES; i++) {
    float a = (float)i * (2.0f * PI_F / (float)ROCK_FOAM_SIDES);
    for (k = 0; k < 2; k++) {
      Scene3dVertex *v = &foam->verts[foam->vertCount++];
      float r = k == 0 ? inner : outer;
      v->pos[0] = x + cosf(a) * r;
      v->pos[1] = y;
      v->pos[2] = z + sinf(a) * r;
      v->normal[0] = 0.0f;
      v->normal[1] = 1.0f;
      v->normal[2] = 0.0f;
      v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
      v->tag[0] = SCENE3D_MATERIAL_FOAM;
      v->tag[1] = 0.85f;
      memcpy(v->rgba, col, 3);
      v->rgba[3] = (uint8_t)(k == 0 ? amount * 254.0f + 0.5f : 0.0f);
    }
  }
  /* Counter-clockwise seen from above: the angle grows clockwise. */
  for (i = 0; i < ROCK_FOAM_SIDES; i++) {
    uint32_t in0 = base + (uint32_t)(2 * i), out0 = in0 + 1u;
    uint32_t in1 = base + (uint32_t)(2 * ((i + 1) % ROCK_FOAM_SIDES));
    uint32_t out1 = in1 + 1u;
    foam->indices[foam->indexCount++] = in0;
    foam->indices[foam->indexCount++] = in1;
    foam->indices[foam->indexCount++] = out1;
    foam->indices[foam->indexCount++] = in0;
    foam->indices[foam->indexCount++] = out1;
    foam->indices[foam->indexCount++] = out0;
  }
  return true;
}

/* One rock: a lumpy dome of three rings and a top, `radius` across at its
 * foot, its foot sunk into the ground under (x, z), whose surface s is.
 * h picks its shape and shade. */
static bool ultraRock(Scene3dMesh *out, GroundScratch *scratch, float x,
                      float z, float radius, const SoftSample *s, bool sea,
                      uint32_t h, const uint8_t tint[4]) {
  static const float kRingUp[3] = { 0.0f, 0.48f, 0.82f };
  static const float kRingOut[3] = { 1.0f, 0.93f, 0.58f };
  static const float kRingLean[3] = { 0.15f, 0.45f, 1.1f };
  static const float kRingShade[3] = { 0.78f, 0.95f, 1.06f };
  const Rgb kRock = PALRGB(SHORE_ROCK),
                   kRockCool = PALRGB(SHORE_ROCK_COOL);
  float tall = radius * (0.55f + 0.55f * hashUnit(h >> 3));
  float foot = s->y - radius * 0.35f;
  float height = tall + radius * 0.35f;
  float turn = hashUnit(h >> 7) * 2.0f * PI_F;
  float topX = (hashUnit(h >> 11) - 0.5f) * radius * 0.5f;
  float topZ = (hashUnit(h >> 15) - 0.5f) * radius * 0.5f;
  float shade = 0.80f + 0.32f * hashUnit(h >> 19);
  uint32_t base = out->vertCount;
  Rgb own;
  int r, i, k;

  if (!scene3dMeshReserve(out, 3 * ROCK_SIDES + 1, 3 * ROCK_SIDES * 5)) {
    return false;
  }
  ultraMix(own, kRock, kRockCool, hashUnit(h >> 23));
  for (r = 0; r < 3; r++) {
    for (i = 0; i < ROCK_SIDES; i++) {
      Scene3dVertex *v = &out->verts[out->vertCount++];
      uint32_t hv = hashSquare((int)(h & 0xFFFFu), r * ROCK_SIDES + i, 1541u);
      float a = turn + ((float)i + (hashUnit(hv) - 0.5f) * 0.5f) *
                           (2.0f * PI_F / (float)ROCK_SIDES);
      float reach = radius * kRingOut[r] * (0.78f + 0.40f * hashUnit(hv >> 8));
      float lift = (float)r / 2.0f;
      float n[3], len;
      uint8_t col[4];
      v->pos[0] = x + cosf(a) * reach + topX * lift;
      v->pos[1] = foot + height * kRingUp[r] *
                             (0.85f + 0.30f * hashUnit(hv >> 16));
      v->pos[2] = z + sinf(a) * reach + topZ * lift;
      n[0] = cosf(a);
      n[1] = kRingLean[r];
      n[2] = sinf(a);
      len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      for (k = 0; k < 3; k++) v->normal[k] = n[k] / len;
      v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
      v->tag[0] = SCENE3D_MATERIAL_ROCK;
      v->tag[1] = shoreAbove(s, v->pos[1]);
      shaded(col, own, shade * kRingShade[r] * (0.92f + 0.16f * hashUnit(hv >> 24)),
             tint);
      memcpy(v->rgba, col, 4);
    }
  }
  {
    Scene3dVertex *v = &out->verts[out->vertCount++];
    uint8_t col[4];
    v->pos[0] = x + topX;
    v->pos[1] = foot + height;
    v->pos[2] = z + topZ;
    v->normal[0] = 0.0f;
    v->normal[1] = 1.0f;
    v->normal[2] = 0.0f;
    v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
    v->tag[0] = SCENE3D_MATERIAL_ROCK;
    v->tag[1] = shoreAbove(s, v->pos[1]);
    shaded(col, own, shade * 1.10f, tint);
    memcpy(v->rgba, col, 4);
  }
  /* Counter-clockwise seen from outside: z runs south, so a ring runs
     clockwise seen from above as its angle grows. */
  for (r = 0; r < 2; r++) {
    for (i = 0; i < ROCK_SIDES; i++) {
      uint32_t l0 = base + (uint32_t)(r * ROCK_SIDES + i);
      uint32_t l1 = base + (uint32_t)(r * ROCK_SIDES + (i + 1) % ROCK_SIDES);
      uint32_t u0 = l0 + ROCK_SIDES, u1 = l1 + ROCK_SIDES;
      out->indices[out->indexCount++] = l1;
      out->indices[out->indexCount++] = l0;
      out->indices[out->indexCount++] = u0;
      out->indices[out->indexCount++] = l1;
      out->indices[out->indexCount++] = u0;
      out->indices[out->indexCount++] = u1;
    }
  }
  for (i = 0; i < ROCK_SIDES; i++) {
    out->indices[out->indexCount++] =
        base + (uint32_t)(2 * ROCK_SIDES + (i + 1) % ROCK_SIDES);
    out->indices[out->indexCount++] = base + (uint32_t)(2 * ROCK_SIDES + i);
    out->indices[out->indexCount++] = base + (uint32_t)(3 * ROCK_SIDES);
  }
  if (s->wet > 0.0f && foot < s->water - 0.01f &&
      foot + height > s->water + 0.01f) {
    float inner = radius * 0.80f;
    return ultraRockFoam(&scratch->shoreFoam, x + topX * 0.3f, s->water + 0.004f,
                         z + topZ * 0.3f, inner,
                         radius * 1.05f + (sea ? 0.08f : 0.04f),
                         sea ? 0.80f : 0.55f, tint);
  }
  return true;
}

/* Whether a square of this kind keeps a built edge, or something else
 * stands too near the water for a rock beside it. */
static bool ultraRockless(Scene3dGroundKind kind) {
  return kind == SCENE3D_GROUND_ROAD || kind == SCENE3D_GROUND_BRIDGE ||
         kind == SCENE3D_GROUND_BUILDING ||
         kind == SCENE3D_GROUND_HALF_BUILDING ||
         kind == SCENE3D_GROUND_PILL || kind == SCENE3D_GROUND_BASE ||
         kind == SCENE3D_GROUND_BOAT;
}

/* The rocks on one square along a shore in the miniature look: along each side
 * that meets the other of land and water, now and then a boulder, alone or
 * with a smaller one by it, near the waterline. */
static bool ultraShoreRocks(Scene3dMesh *out, GroundScratch *scratch,
                            const SoftCtx *ctx, const GroundSquare *mine,
                            const GroundSquare next[8], const uint8_t tint[4]) {
  int mx = mine->mx, my = mine->my, e, i;
  bool water = isWater(mine->kind), ok = true;

  if (mine->kind != SCENE3D_GROUND_RIVER &&
      mine->kind != SCENE3D_GROUND_DEEP_SEA &&
      mine->kind != SCENE3D_GROUND_GRASS &&
      mine->kind != SCENE3D_GROUND_FOREST) {
    return true;
  }
  for (i = 0; i < 8; i++) {
    if (ultraRockless(next[i].kind)) return true;
  }
  for (e = 0; e < 4 && ok; e++) {
    const GroundEdge *edge = &kEdges[e];
    const GroundSquare *n = &next[e];
    uint32_t h = hashSquare(mx, my, 1501u + (uint32_t)e);
    bool sea;
    float steep, chance;
    int count;
    if (n->kind == SCENE3D_GROUND_UNSEEN || isWater(n->kind) == water) continue;
    sea = (water ? mine->kind : n->kind) == SCENE3D_GROUND_DEEP_SEA;
    steep = beachSteep((float)mx + 0.5f + 0.5f * (float)edge->dx,
                       (float)my + 0.5f + 0.5f * (float)edge->dy);
    chance = sea ? 0.06f + 0.60f * steep : 0.05f + 0.18f * steep;
    if (hashUnit(h) > chance) continue;
    count = 1 + (int)((h >> 16) % 2u);
    for (i = 0; i < count && ok; i++) {
      /* The first is the boulder; the rest lie close round it. */
      uint32_t hr = hashSquare(mx, my, 1511u + (uint32_t)(e * 13 + i * 5));
      uint32_t h0 = hashSquare(mx, my, 1511u + (uint32_t)(e * 13));
      float along = 0.2f + 0.6f * hashUnit(h0) +
                    (i == 0 ? 0.0f : (hashUnit(hr) - 0.5f) * 0.32f);
      float inward = (water ? 0.05f + 0.26f * hashUnit(h0 >> 8)
                            : 0.03f + 0.18f * hashUnit(h0 >> 8)) +
                     (i == 0 ? 0.0f : (hashUnit(hr >> 8) - 0.5f) * 0.12f);
      float size = hashUnit(hr >> 16);
      float fx, fz, radius;
      SoftSample s;
      if (inward < 0.02f) inward = 0.02f;
      if (edge->dx != 0) {
        fx = edge->dx > 0 ? 1.0f - inward : inward;
        fz = along;
      } else {
        fz = edge->dy > 0 ? 1.0f - inward : inward;
        fx = along;
      }
      radius = (sea ? 0.06f + 0.11f * size : 0.035f + 0.05f * size) *
               (i == 0 ? 1.0f : 0.55f);
      if (overMineSign(scratch->signs, (float)mx + fx, (float)my + fz,
                       radius)) {
        continue;
      }
      softEval(ctx, (float)mx + fx, (float)my + fz, &s);
      ok = ultraRock(out, scratch, (float)mx + fx, (float)my + fz, radius, &s,
                     sea, hr, tint);
    }
  }
  return ok;
}

static int floodOwnerOf(const GroundBuild *build, const OverviewMap *om,
                        int x, int y, bool *surfaceOnly);
static void floodWasMap(const GroundBuild *build, const OverviewMap *om,
                        int f, OverviewMap *was, int *made);

/* One square of painted ground. */
static bool buildSquareSoftOwn(Scene3dMesh *out, GroundScratch *scratch,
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
  bool plain, paved = false, ok = true, firs;
  bool north, south, east, west;
  Scene3dGroundKind wetKind;
  float rides[2];
  GroundSpan surface, heap;
  int i, j, k;

  readSquare(&mine, om, heights, true, mx, my);
  if (mine.kind == SCENE3D_GROUND_UNSEEN) return true;
  /* A forest of the miniature look's own trees, whose floor is theirs. */
  firs = mine.kind == SCENE3D_GROUND_FOREST && ultraOwnTrees(scratch);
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
  ctx.beach = gShore;
  ctx.craterTile = gColours->craterTile != 0;
  ctx.waterTile = gColours->waterTile != 0;
  ctx.shoreTile = ctx.waterTile || gColours->shoreTile != 0;
  ctx.bankSlope = gColours->riverBankSlope;
  softNode(&ctx, mx, my, &own);
  corner[NW] = softHeightIn(&ctx, mx, my, 0.0f, 0.0f);
  corner[SW] = softHeightIn(&ctx, mx, my, 0.0f, 1.0f);
  corner[SE] = softHeightIn(&ctx, mx, my, 1.0f, 1.0f);
  corner[NE] = softHeightIn(&ctx, mx, my, 1.0f, 0.0f);
  centreY = own.bed;
  for (i = 0; i < 4; i++) level[i] = own.level;
  rides[0] = rides[1] = 0.0f;
  if (mine.kind == SCENE3D_GROUND_BOAT || (flags & OVERVIEW_F_MINE) != 0) {
    /* The water a boat or a mine moored here rides, by how deep it is drawn
       at the middle. */
    SoftSample middle;
    softEval(&ctx, (float)mx + 0.5f, (float)my + 0.5f, &middle);
    swellWater(&mine, next,
               middle.wet > 0.0f ? middle.water - middle.y : 0.0f, rides);
  }

  if (mine.kind == SCENE3D_GROUND_BUILDING ||
      mine.kind == SCENE3D_GROUND_HALF_BUILDING) {
    /* A wall goes down to the lowest ground along its foot: beside a square
       filling with water, the lowest of the ground as it is now and as it
       was, which the drawer moves between, so that neither ever leaves a
       gap under it. */
    float low = corner[0];
    const OverviewMap *was = NULL;
    SoftCtx wasCtx;
    if (gFloodNow != NULL && gBuild != NULL && gBuild->floodCount > 0 &&
        gFloodWas != NULL) {
      int f = floodOwnerOf(gBuild, gFloodNow, mx, my, NULL);
      if (f >= 0) {
        floodWasMap(gBuild, gFloodNow, f, gFloodWas, gFloodWasMade);
        was = gFloodWas;
        wasCtx = ctx;
        wasCtx.om = was;
        wasCtx.kept = NULL;
        wasCtx.keptPlain = NULL;
      }
    }
    for (i = 0; i <= SOFT_CELLS; i++) {
      for (j = 0; j <= SOFT_CELLS; j++) {
        float y;
        if (i > 0 && i < SOFT_CELLS && j > 0 && j < SOFT_CELLS) continue;
        y = softHeightIn(&ctx, mx, my, kSoftAt[i], kSoftAt[j]);
        if (y < low) low = y;
        if (was != NULL) {
          y = softHeightIn(&wasCtx, mx, my, kSoftAt[i], kSoftAt[j]);
          if (y < low) low = y;
        }
      }
    }
    for (i = 0; i < 4; i++) mine.corner[i] = low;
    if (mine.kind != SCENE3D_GROUND_BUILDING &&
        shotWall(out, scratch, mx, my, &mine, tint, &ok)) {
      return ok;
    }
    if (gMiniature) {
      if (mine.kind == SCENE3D_GROUND_BUILDING) {
        return ultraBuilding(out, scratch, mx, my, &mine, next, om, heights,
                             tint);
      }
      /* A half building in a wall's line is a breach in the wall. */
      return ultraIsWall(om, mx, my)
                 ? ultraBreach(out, scratch, &ctx, mx, my, &mine, next, om,
                               tint)
                 : ultraWreck(out, scratch, &ctx, mx, my, &mine, next,
                              heights, tint);
    }
    return mine.kind == SCENE3D_GROUND_BUILDING
               ? addBuilding(out, scratch, mx, my, &mine, next, om, heights,
                             NULL, tint)
               : plainHalfBuilding(out, scratch, &ctx, mx, my, &mine, next,
                                   om, heights, tint);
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
  if (gMiniature && !paint.blended && !(mine.kind == SCENE3D_GROUND_ROAD &&
                                    roadIsPaved(om, mx, my))) {
    /* The miniature look's own ground, where no skin's image is drawn: the
       square's own colour all over, and the kinds round it for the drawer. */
    const uint8_t *base = ultraKindBase(mine.kind);
    for (i = 0; i < 4; i++) {
      for (k = 0; k < 3; k++) paint.corner[i][k] = (float)base[k];
      paint.wet[i] = paint.wetMid;
    }
    for (k = 0; k < 3; k++) paint.mid[k] = (float)base[k];
    ultraGroundCode(&mine, next,
                    mine.kind == SCENE3D_GROUND_BASE ? U_OWN_BASE
                                                     : ultraKindOf(mine.kind),
                    paint.blend);
    paint.blended = true;
    paint.miniature = true;
    /* Under any trees in the miniature look, its own or a skin's. */
    if (firs || (gMiniature && mine.kind == SCENE3D_GROUND_FOREST)) {
      ultraFloorShade(&paint, om, mx, my);
    }
  }
  paint.crater = mine.kind == SCENE3D_GROUND_CRATER;
  paint.waterBed = gColours->waterTile != 0 && isWater(mine.kind);
  if (own.water) {
    for (i = 0; i < 8; i++) {
      paint.craterBeside = paint.craterBeside ||
                           next[i].kind == SCENE3D_GROUND_CRATER;
    }
    paint.craterGround = own.h;
  }
  if (paint.crater) {
    paint.craterGround = own.h;
    for (i = 0; i < 9; i++) {
      int dx = i % 3 - 1, dy = i / 3 - 1;
      paint.craterAt[dx + 1][dy + 1] =
          (dx == 0 && dy == 0) ||
          (inMap(mx + dx, my + dy) &&
           (groundKindAt(om, mx + dx, my + dy) == SCENE3D_GROUND_CRATER ||
            isWater(groundKindAt(om, mx + dx, my + dy))));
    }
  }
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
    /* Where the 2D view draws the road as one block of asphalt with no
       centre line (screencalc.c: ROAD_SOLID, ROAD_CORNER5-8, ROAD_SIDE1-4),
       a square in a two by two block of road or a square by itself, it wears
       the skin's line-less image, if it gives one: the road's image carries
       the line of a straight road. */
    if (surfaceHasImage(SCENE3D_SURFACE_ROAD_SOLID) &&
        roadIsSolid(om, mx, my, north, south, east, west)) {
      paint.flatSurface = SCENE3D_SURFACE_ROAD_SOLID;
      paint.flatTurned = false;
    }
    /* Laid as the 2D tiles (RoadTile): a corner or a junction wears the
       line-less image too, as the road's image carries a straight line
       only. */
    if (gColours->roadTile && surfaceHasImage(SCENE3D_SURFACE_ROAD_SOLID) &&
        !roadRunsStraight(north, south, east, west)) {
      paint.flatSurface = SCENE3D_SURFACE_ROAD_SOLID;
      paint.flatTurned = false;
    }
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
           one piece, and a square on its own is a patch. Laid as the 2D
           tiles (RoadTile), all of the square is road, kerbs and all. */
        if ((a == 1 && b == 1) || (gColours->roadTile && !paved)) {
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
          mine.kind != SCENE3D_GROUND_CRATER && gFloodNow == NULL &&
          softIsPlain(&ctx, mx, my);
  surface.mesh = out;
  surface.from = surface.to = out->indexCount;
  if (plain && even != NULL && softIsEven(&ctx, &paint, mx, my, even)) {
    /* Its surface is drawn with its like, once the chunk's squares have all
       been read. */
  } else {
    ok = plain ? addSoftPlain(out, &ctx, &paint, mx, my)
               : addSoftFull(out, &ctx, &paint, mx, my);
    surface.to = out->indexCount;
  }
  gSurfaceFrom = surface.from;
  gSurfaceTo = surface.to;

  /* Nothing small is scattered on a square where a pillbox stands over the
     ground under it (pillOver), and no shore rocks either. The miniature
     look's small things grow on ground a skin paints with its images too. */
  if (paint.miniature || (gMiniature && paint.blended)) {
    ok = ok && ultraGroundDetail(out, scratch, scratch->detail && !pillOver,
                                 &mine, next,
                                 flags, &ctx, om, firs, tint);
  } else if (gMiniature && paved && !paint.blended) {
    ok = ok && ultraPavingDetail(out, scratch, scratch->detail && !pillOver,
                                 &mine,
                                 flags, &ctx, tint);
  } else {
    ok = ok && addGroundDetail(out, scratch, scratch->detail && !pillOver,
                             &mine, next,
                               flags, corner, &ctx, tint);
  }
  if (ok && gShore && paint.miniature && !pillOver) {
    ok = ultraShoreRocks(out, scratch, &ctx, &mine, next, tint);
  }
  /* What lies heaped on the ground, which a mine's sign is laid over too. */
  heap.mesh = out;
  heap.from = heap.to = out->indexCount;
  switch (mine.kind) {
    case SCENE3D_GROUND_RUBBLE:
      if (pillOver) {
        /* No rubble blocks or bank of brick through the pillbox. */
      } else if (gMiniature && ultraIsWall(om, mx, my)) {
        /* Rubble in a wall's line is a bank of the wall's brick. */
        ok = ok && ultraWallRubble(out, scratch, &ctx, om, mx, my, tint);
      } else {
        ok = ok && (gMiniature ? ultraRubble(out, scratch, &ctx, mx, my, tint)
                           : plainRubble(out, scratch, &ctx, om, mx, my,
                                         corner, tint));
      }
      heap.to = out->indexCount;
      break;
    case SCENE3D_GROUND_CRATER:
      if (gMiniature && !pillOver) {
        ok = ok && ultraCraterDebris(out, scratch, &ctx, mx, my, next, tint);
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
      if (gColours->roadTile) {
        /* Laid as the 2D tiles: the image carries the line, and a raised
           kerb runs along every side the road does not go on from, with a
           post at a corner the road goes round but whose square across is
           not road (the tiles' lone kerb pixel there). */
        static const int kDiagOf[4] = { 5, 6, 7, 4 }; /* NE, SE, SW, NW */
        uint8_t kerbCol[4];
        bool open[4];
        shaded(kerbCol, gColours->kerb, 1.0f, tint);
        for (i = 0; i < 4; i++) open[i] = roadTileKerbBeside(next[i].kind);
        if (open[0]) {
          ok = ok && addKerbBox(out, &ctx, mx, my, 0.0f, 0.0f, 1.0f,
                                ROAD_TILE_KERB, kerbCol);
        }
        if (open[1]) {
          ok = ok && addKerbBox(out, &ctx, mx, my, 0.0f, 1.0f - ROAD_TILE_KERB,
                                1.0f, 1.0f, kerbCol);
        }
        for (i = 2; i < 4; i++) {
          float x0 = i == 2 ? 1.0f - ROAD_TILE_KERB : 0.0f;
          if (!open[i]) continue;
          /* An east or west kerb stops against a north or south one. */
          ok = ok && addKerbBox(out, &ctx, mx, my, x0,
                                open[0] ? ROAD_TILE_KERB : 0.0f,
                                x0 + ROAD_TILE_KERB,
                                open[1] ? 1.0f - ROAD_TILE_KERB : 1.0f,
                                kerbCol);
        }
        for (i = 0; i < 4; i++) {
          /* Corner i between side ns (north or south) and ew (east or
             west). */
          int ns = i == 0 || i == 3 ? 0 : 1;
          int ew = i < 2 ? 2 : 3;
          float x0 = ew == 2 ? 1.0f - ROAD_TILE_KERB : 0.0f;
          float z0 = ns == 1 ? 1.0f - ROAD_TILE_KERB : 0.0f;
          if (open[ns] || open[ew] ||
              !roadTileKerbBeside(next[kDiagOf[i]].kind)) {
            continue;
          }
          ok = ok && addKerbBox(out, &ctx, mx, my, x0, z0,
                                x0 + ROAD_TILE_KERB, z0 + ROAD_TILE_KERB,
                                kerbCol);
        }
        break;
      }
      /* A centre line where the road runs straight on or ends, and none
         on a corner, a junction or a square by itself. */
      /* In the miniature look the drawer paints it, worn, on the asphalt. */
      if (!paint.miniature && (((north || south) && !east && !west) ||
                           ((east || west) && !north && !south))) {
        uint8_t lineCol[4];
        shaded(lineCol, gColours->roadLines, 1.0f, tint);
        ok = ok && addRoadLine(out, &ctx, mx, my, east || west, lineCol);
      }
      break;
    case SCENE3D_GROUND_BRIDGE:
      ok = ok && addBridge(out, &ctx, mx, my, &mine, next, tint);
      break;
    case SCENE3D_GROUND_BOAT:
      ok = ok && addBoat(out, scratch, mx, my, level, own.level,
                         boatHeading(tile), rides, tint);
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
  if (ok && mine.kind == SCENE3D_GROUND_DEEP_SEA && own.water) {
    float sea[2] = { 0.0f, 0.0f };
    if (gMiniature) {
      SoftSample middle;
      softEval(&ctx, (float)mx + 0.5f, (float)my + 0.5f, &middle);
      swellWater(&mine, next,
                 middle.wet > 0.0f ? middle.water - middle.y : 0.0f, sea);
    }
    /* Dots under the water go in before any water, so that the water is
       drawn over them; as addSeaDots tells them, not those painted flat
       into its surface. */
    bool under = gColours->seaDotsDeep > 0 && !gColours->seaDotsFlat;
    ok = addSeaDots(under ? out : &scratch->shoreFoam, mx, my, next,
                    own.level, sea, tint);
  }
  if (ok && own.water) {
    ok = riverEdge(out, scratch, mx, my, tile, &mine, own.bed, tint);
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

  if (ok && (flags & OVERVIEW_F_MINE) != 0 &&
      mine.kind == SCENE3D_GROUND_BRIDGE) {
    /* On the deck addBridge lays, level at the ground's height in the
       square's middle, and not in the water under it. */
    float deck[4];
    for (i = 0; i < 4; i++) deck[i] = withinSquare(mine.ground, 0.5f, 0.5f);
    ok = addMine(out, scratch, mx, my, deck, deck[0], false, rides, tint,
                 NULL, NULL);
  } else if (ok && (flags & OVERVIEW_F_MINE) != 0) {
    /* On land its sign lies on the ground as it is drawn, which is not the
       plane through the square's corners where the ground rounds over into
       a bank or a crater's dish. */
    ok = addMine(out, scratch, mx, my, own.water ? level : corner,
                 own.water ? own.level : centreY, own.water, rides, tint,
                 own.water || surface.to == surface.from ? NULL : &surface,
                 heap.to == heap.from ? NULL : &heap);
  }
  return ok;
}

/* A painted square: what it builds itself, then the skin's pieces it
 * took. */
static bool buildSquareSoft(Scene3dMesh *out, GroundScratch *scratch,
                            const OverviewMap *om, const uint8_t *heights,
                            const SoftNode *kept, signed char *keptPlain,
                            int keptX, int keptY, int mx, int my,
                            SoftEven *even) {
  bool ok = buildSquareSoftOwn(out, scratch, om, heights, kept, keptPlain,
                               keptX, keptY, mx, my, even);
  if (gPieceJobCount > 0) ok = piecesFlush(out, scratch) && ok;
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
  /* The water a boat or a mine moored here rides: a tile sheet's water is
     drawn as deep all over, and painted water as deep as its kind. */
  float rides[2];
  GroundSpan surface;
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
  rides[0] = rides[1] = 0.0f;
  if (mine.kind == SCENE3D_GROUND_BOAT || (flags & OVERVIEW_F_MINE) != 0) {
    swellWater(&mine, next, painted ? depthOfKind(mine.kind) : 1.0f, rides);
  }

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

  /* The ground a mine's sign is laid over where it is not the plane
     through the square's corners. */
  surface.mesh = out;
  surface.from = surface.to = out->indexCount;
  switch (mine.kind) {
    case SCENE3D_GROUND_BUILDING:
      ok = addBuilding(out, scratch, mx, my, &mine, next, om, heights, uv,
                       tint);
      break;
    case SCENE3D_GROUND_HALF_BUILDING:
      ok = addHalfBuilding(out, mx, my, &mine, tint);
      break;
    case SCENE3D_GROUND_RUBBLE:
      ok = uv != NULL ? addPatch(out, mx, my, mine.corner, uv, tint, 0.02f,
                                 0.07f, 101u)
                      : addFan(out, mx, my, mine.corner,
                               (const uint8_t (*)[4])cornerCol, midCol,
                               SCENE3D_MATERIAL_GROUND);
      surface.to = out->indexCount;
      ok = ok && (pillOver || addRubbleBlocks(out, scratch, mx, my,
                                              mine.corner, NULL, tint));
      break;
    case SCENE3D_GROUND_CRATER:
      ok = uv != NULL ? addPatch(out, mx, my, mine.corner, uv, tint, -0.15f,
                                 -0.08f, 103u)
                      : addCrater(out, mx, my, mine.corner,
                                  (const uint8_t (*)[4])cornerCol, tint);
      surface.to = out->indexCount;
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
             addBridge(out, NULL, mx, my, &mine, next, tint);
      } else {
        ok = SOFT_SURFACE();
      }
      break;
    case SCENE3D_GROUND_BOAT:
      ok = (uv != NULL ? addSurface(out, mx, my, mine.corner, uv, tint,
                                    SCENE3D_MATERIAL_WATER)
                       : addWater(out, mx, my, &mine, next, tint,
                                  (const uint8_t (*)[4])cornerCol)) &&
           addBoat(out, scratch, mx, my, mine.water,
                   withinSquare(mine.water, 0.5f, 0.5f), boatHeading(tile),
                   rides, tint);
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

  ok = ok && addGroundDetail(out, scratch, scratch->detail && !pillOver,
                             &mine, next,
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
                 isWater(mine.kind) && mine.kind != SCENE3D_GROUND_BRIDGE,
                 rides, tint, surface.to == surface.from ? NULL : &surface,
                 NULL);
  }
  return ok;
}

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

/* Whether every known square within the dark face's reach of an unseen one
 * is water: in the miniature look such a square has no dark face, so the map's
 * sea runs on into the sea beyond it with no dark band between them. */
static bool ultraSeaOnly(const OverviewMap *om, int mx, int my) {
  int dx, dy;
  bool any = false;
  for (dy = -SOFT_TINT_SQUARES; dy <= SOFT_TINT_SQUARES; dy++) {
    for (dx = -SOFT_TINT_SQUARES; dx <= SOFT_TINT_SQUARES; dx++) {
      int x = mx + dx, y = my + dy;
      if (!inMap(x, y) || om->tile[x][y] == OVERVIEW_UNSEEN) continue;
      if (!isWater(scene3dGroundKindOfTile(om->tile[x][y]))) return false;
      any = true;
    }
  }
  return any;
}

/* The squares of a chunk nothing has been seen of that lie within
 * SOFT_TINT_SQUARES of ground that has: a plain dark surface, so that a
 * remembered wall at the edge of what is known stands beside something and
 * not over the sea behind the map. That is as far as scene3dGroundMarkSquare
 * reaches, so a chunk is built again when a square near it is first seen. On
 * level ground each run of them along a row is one face.
 *
 * The dark face is whole out to two squares short of where it ends and fades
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
      if (gMiniature && ultraSeaOnly(om, x, y)) continue;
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
        while (end < x0 + SCENE3D_CHUNK_SQUARES && UNSEEN_WHOLE(end, y) &&
               !(gMiniature && ultraSeaOnly(om, end, y))) {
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

/* What a chunk is built in besides the map: its colours, the surfaces it
 * marks, whether it is built for the miniature look, with the small things on
 * the ground, and dimming its remembered squares itself. */
typedef struct GroundLook {
  const Scene3dGroundColours *colours;
  uint32_t                    surfaces;
  const Scene3dPalette       *palette;
  const Scene3dBuildings     *layout;
  const Scene3dCover         *cover;
  int                         trees;  /* SCENE3D_TREES_* */
  int                         treeSlots;
  const Scene3dPieceSet      *pieces; /* NULL for none */
  bool                        miniature;
  bool                        detail;
  bool                        marsh;
  bool                        shoreBand;
  bool                        dims;
} GroundLook;

static bool buildChunk(Scene3dMesh *out, Scene3dGroundImages *images,
                       const OverviewMap *om, const Scene3dAtlas *atlas,
                       const uint8_t *heights, int chunkX, int chunkY,
                       Scene3dGroundStyle style, const GroundLook *look,
                       const GroundBuild *build);

static void floodGroupsFill(GroundBuild *build);

/* The one square a build of a rubble square's tops asks for
   (scene3dGroundRubbleTopsIn), and the indices of what was built there;
   NULL otherwise, for a whole chunk. */
typedef struct GroundOnly {
  int      mx, my;
  uint32_t from, to;
} GroundOnly;
static GROUND_THREAD GroundOnly *gOnly = NULL;

/* What a chunk built with this record, or with none, is built in and by. The
 * build's lists point into the record. */
static void lookOf(const Scene3dGroundSeen *seen, GroundLook *look) {
  look->colours = coloursOf(seen);
  look->palette = paletteOf(seen);
  look->layout = layoutOf(seen);
  look->cover = coverOf(seen);
  look->trees = seen != NULL ? seen->trees : gProcessTrees;
  look->treeSlots = seen != NULL ? treeSlotsOf(seen->treeSlots)
                                 : gProcessTreeSlots;
  look->pieces = piecesOf(seen);
  look->surfaces = surfacesOf(seen);
  look->miniature = seen != NULL ? seen->miniature == 1 : gProcessMiniature;
  look->detail = seen != NULL && seen->detail != 0 ? seen->detail == 2
                                                   : gDetail;
  look->dims = seen == NULL || !seen->litByDrawer;
  look->marsh = seen != NULL ? seen->marsh == 1 : gProcessMarsh;
  look->shoreBand = seen != NULL ? seen->shoreBand == 1 : gProcessShoreBand;
}

static void buildOf(const Scene3dGroundSeen *seen, GroundBuild *build) {
  memset(build, 0, sizeof(*build));
  if (seen != NULL) {
    build->itemColour = seen->itemColour;
    build->itemColourCount = seen->itemColourCount;
    build->fn = seen->modelFn;
    build->ctx = seen->modelCtx;
    build->flood = (const uint8_t (*)[2])seen->flood;
    build->floodCount = seen->floodCount <= SCENE3D_GROUND_FLOODS
                            ? seen->floodCount
                            : 0;
    build->fresh = (const uint8_t (*)[2])seen->fresh;
    build->freshCount = seen->freshCount <= SCENE3D_GROUND_FRESH
                            ? seen->freshCount
                            : 0;
    build->floodWas = seen->floodWas;
  } else {
    build->flood = (const uint8_t (*)[2])gProcessFlood;
    build->floodCount = gProcessFloodCount;
    build->fresh = (const uint8_t (*)[2])gProcessFresh;
    build->freshCount = gProcessFreshCount;
    build->floodWas = gProcessFloodWasSet ? gProcessFloodWas : NULL;
    build->itemColour = gProcessItems;
    build->itemColourCount = gProcessItemCount;
    build->fn = gModelFn;
    build->ctx = gModelCtx;
  }
  floodGroupsFill(build);
}

/* The style a chunk is really built in: tiles need a sheet. */
static Scene3dGroundStyle styleBuilt(const Scene3dAtlas *atlas,
                                     Scene3dGroundStyle style) {
  return style == SCENE3D_GROUND_STYLE_TILES && atlas != NULL
             ? SCENE3D_GROUND_STYLE_TILES
             : SCENE3D_GROUND_STYLE_PAINTED;
}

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
  GroundLook look;
  GroundBuild build;
  scene3dGroundSeenSetStyle(seen, styleBuilt(atlas, style));
  gLastTiles = styleBuilt(atlas, style) == SCENE3D_GROUND_STYLE_TILES;
  lookOf(seen, &look);
  buildOf(seen, &build);
  return buildChunk(out, images, om, atlas, heights, chunkX, chunkY, style,
                    &look, &build);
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
  GroundLook look;
  GroundBuild build;
  gLastTiles = styleBuilt(atlas, style) == SCENE3D_GROUND_STYLE_TILES;
  lookOf(NULL, &look);
  look.detail = gDetail;
  look.dims = true;
  buildOf(NULL, &build);
  return buildChunk(out, NULL, om, atlas, heights, chunkX, chunkY, style,
                    &look, &build);
}

/* Folds n bytes into a running key. */
static uint32_t rubbleKeyMix(uint32_t h, const void *bytes, size_t n) {
  const uint8_t *b = (const uint8_t *)bytes;
  size_t i;
  for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
  return h;
}

uint32_t scene3dGroundRubbleKeyIn(const Scene3dGroundSeen *seen,
                                  const OverviewMap *om,
                                  const uint8_t *heights, int mx, int my) {
  const Scene3dBuildings *layout = layoutOf(seen);
  const Scene3dPieceSet *pieces = piecesOf(seen);
  Scene3dGroundModelFn fn = seen != NULL ? seen->modelFn : gModelFn;
  const void *ctx = seen != NULL ? seen->modelCtx : gModelCtx;
  uint8_t look[2];
  uint32_t h = 2166136261u, surfaces = surfacesOf(seen);
  int dx, dy;
  look[0] = (uint8_t)(seen != NULL ? seen->miniature == 1 : gProcessMiniature);
  look[1] = seen != NULL ? seen->style : (uint8_t)gLastTiles;
  h = rubbleKeyMix(h, look, sizeof(look));
  h = rubbleKeyMix(h, &surfaces, sizeof(surfaces));
  h = rubbleKeyMix(h, &layout->rubbleSpill, sizeof(layout->rubbleSpill));
  h = rubbleKeyMix(h, &layout->rubbleAmount, sizeof(layout->rubbleAmount));
  h = rubbleKeyMix(h, &layout->wallRun, sizeof(layout->wallRun));
  if (pieces != NULL) {
    h = rubbleKeyMix(h, pieces->variants, sizeof(pieces->variants));
  }
  h = rubbleKeyMix(h, &fn, sizeof(fn));
  h = rubbleKeyMix(h, &ctx, sizeof(ctx));
  /* The square and the eight round it, and the squares along its row and
     its column as far as a wall's line is looked along. */
  for (dx = -SCENE3D_BUILD_WALL_RUN_MAX; dx <= SCENE3D_BUILD_WALL_RUN_MAX &&
                                         om != NULL;
       dx++) {
    for (dy = -SCENE3D_BUILD_WALL_RUN_MAX; dy <= SCENE3D_BUILD_WALL_RUN_MAX;
         dy++) {
      uint8_t at[3] = { 0, 0, 0 };
      if ((abs(dx) > 1 && dy != 0) || (abs(dy) > 1 && dx != 0)) continue;
      if (inMap(mx + dx, my + dy)) {
        at[0] = om->tile[mx + dx][my + dy];
        at[1] = (uint8_t)(om->flags[mx + dx][my + dy] & OVERVIEW_F_MINE);
        at[2] = heights != NULL ? SCENE3D_HEIGHT_AT(heights, mx + dx, my + dy)
                                : 0;
      }
      h = rubbleKeyMix(h, at, sizeof(at));
    }
  }
  return h;
}

bool scene3dGroundRubbleTopsIn(const Scene3dGroundSeen *seen,
                               const OverviewMap *om, const uint8_t *heights,
                               int mx, int my,
                               uint8_t tops[SCENE3D_SETTLE_GRID]
                                           [SCENE3D_SETTLE_GRID]) {
  float ground[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
  GroundLook look;
  GroundBuild build;
  GroundOnly only;
  Scene3dMesh mesh;
  bool tiles = seen != NULL && seen->style != 0
                   ? seen->style == SEEN_STYLE_OF(SCENE3D_GROUND_STYLE_TILES)
                   : gLastTiles;
  bool ok;
  int i, j;

  memset(tops, 0, sizeof(uint8_t) * SCENE3D_SETTLE_GRID * SCENE3D_SETTLE_GRID);
  if (om == NULL || !inMap(mx, my) || tiles ||
      (scene3dGroundKindOfTile(om->tile[mx][my]) != SCENE3D_GROUND_RUBBLE &&
       scene3dGroundKindOfTile(om->tile[mx][my]) != SCENE3D_GROUND_BASE)) {
    return false;
  }
  lookOf(seen, &look);
  look.detail = false;
  buildOf(seen, &build);
  scene3dMeshInit(&mesh);
  only.mx = mx;
  only.my = my;
  only.from = only.to = 0;
  gOnly = &only;
  ok = buildChunk(&mesh, NULL, om, NULL, heights, mx / SCENE3D_CHUNK_SQUARES,
                  my / SCENE3D_CHUNK_SQUARES, SCENE3D_GROUND_STYLE_PAINTED,
                  &look, &build);
  gOnly = NULL;
  if (ok) {
    for (i = 0; i < SCENE3D_SETTLE_GRID; i++) {
      for (j = 0; j < SCENE3D_SETTLE_GRID; j++) {
        ground[i][j] = scene3dGroundHeightAtIn(
            seen, heights,
            (float)mx + ((float)i + 0.5f) / (float)SCENE3D_SETTLE_GRID,
            (float)my + ((float)j + 0.5f) / (float)SCENE3D_SETTLE_GRID);
      }
    }
    scene3dSettleTops(&mesh, only.from, only.to, mx, my,
                      (const float (*)[SCENE3D_SETTLE_GRID])ground, tops);
  }
  scene3dMeshFree(&mesh);
  return ok;
}

/* Whether square (x, y), one of the nine round a crater filling with water,
 * is built again as it was: a crater filling itself, open ground (grass,
 * swamp, a crater, rubble or road) or plain water, whose banks the river's
 * ground changes. */
static bool floodBuiltAgain(const GroundBuild *build, int x, int y,
                            Scene3dGroundKind kind) {
  int f;
  for (f = 0; f < build->floodCount; f++) {
    if (build->flood[f][0] == x && build->flood[f][1] == y) return true;
  }
  return kind == SCENE3D_GROUND_GRASS || kind == SCENE3D_GROUND_SWAMP ||
         kind == SCENE3D_GROUND_CRATER || kind == SCENE3D_GROUND_RUBBLE ||
         kind == SCENE3D_GROUND_ROAD || kind == SCENE3D_GROUND_RIVER ||
         kind == SCENE3D_GROUND_DEEP_SEA;
}

/* Works out the group of each square of flood (floodGroupOf) into
 * build->floodGroup: the lowest index of the squares it is joined to, two
 * being joined when they are no more than two squares apart, so that some
 * square is one of the nine round each. A group's ground as it was is
 * built with every square of it put back, so that every square of it as it
 * was fits every other, and the shaders draw one or the other at each
 * point for them all together. */
static void floodGroupsFill(GroundBuild *build) {
  int n = build->floodCount < SCENE3D_GROUND_FLOODS ? build->floodCount
                                                     : SCENE3D_GROUND_FLOODS;
  int a, b;
  bool changed = true;
  for (a = 0; a < n; a++) build->floodGroup[a] = (uint8_t)a;
  while (changed) {
    changed = false;
    for (a = 0; a < n; a++) {
      for (b = 0; b < n; b++) {
        if (build->floodGroup[b] < build->floodGroup[a] &&
            abs((int)build->flood[a][0] - (int)build->flood[b][0]) <= 2 &&
            abs((int)build->flood[a][1] - (int)build->flood[b][1]) <= 2) {
          build->floodGroup[a] = build->floodGroup[b];
          changed = true;
        }
      }
    }
  }
}

static int floodGroupOf(const GroundBuild *build, int f) {
  if (f < 0 || f >= build->floodCount || f >= SCENE3D_GROUND_FLOODS) return f;
  return build->floodGroup[f];
}

/* The square of flood (x, y) is built again round, as an index into
 * build->flood, or -1 for none: the square's own, else the last in the
 * list (the one that started filling last) among those whose nine squares
 * hold it. Each square is built again once, so that nothing of the ground
 * as it was is built twice; any of the squares it could go with is of the
 * same group (floodGroupOf). *surfaceOnly, when not NULL, says whether only
 * its surface is (a square that is not open ground or water: a building, a
 * forest, a boat, a pillbox's or a base's square), whose ground's edge the
 * river's ground changes and whose walls, trees and the rest stand as they
 * are and are drawn always. */
static int floodOwnerOf(const GroundBuild *build, const OverviewMap *om,
                        int x, int y, bool *surfaceOnly) {
  int f, owner = -1;
  if (surfaceOnly != NULL) *surfaceOnly = false;
  if (x < 0 || y < 0 || x >= MAP_ARRAY_SIZE || y >= MAP_ARRAY_SIZE) return -1;
  for (f = 0; f < build->floodCount; f++) {
    int mx = build->flood[f][0], my = build->flood[f][1];
    if (abs(x - mx) > 1 || abs(y - my) > 1) continue;
    if (x == mx && y == my) return f;
    owner = f;
  }
  if (owner >= 0 && surfaceOnly != NULL) {
    *surfaceOnly = !floodBuiltAgain(build, x, y,
                                    scene3dGroundKindOfTile(om->tile[x][y]));
  }
  return owner;
}

/* The map as it was round square of flood build->flood[f]: om with every
 * square of its group (floodGroupOf) put back as it was, a crater or what
 * build->floodWas says. *made says the group the map in was was last made
 * for, -1 for none, and saves making it again. */
static void floodWasMap(const GroundBuild *build, const OverviewMap *om,
                        int f, OverviewMap *was, int *made) {
  int g, group = floodGroupOf(build, f);
  if (*made == group) return;
  memcpy(was, om, sizeof(*was));
  for (g = 0; g < build->floodCount; g++) {
    if (floodGroupOf(build, g) == group) {
      was->tile[build->flood[g][0]][build->flood[g][1]] =
          build->floodWas != NULL ? build->floodWas[g] : CRATER;
    }
  }
  *made = group;
}

/* A painted ground's surface over map om, as softEval reads it, built
 * nowhere: for the height the ground has at a point in one map or another. */
static void floodCtx(SoftCtx *ctx, const OverviewMap *om,
                     const uint8_t *heights) {
  memset(ctx, 0, sizeof(*ctx));
  ctx->om = om;
  ctx->heights = heights;
  ctx->tintX = ctx->tintY = -1;
  ctx->beach = gShore;
  ctx->craterTile = gColours->craterTile != 0;
  ctx->waterTile = gColours->waterTile != 0;
  ctx->shoreTile = ctx->waterTile || gColours->shoreTile != 0;
  ctx->bankSlope = gColours->riverBankSlope;
}

/* Puts into the vertices from `from` on of mesh how far each point of the
 * painted ground must move to lie on the ground of map `to` from where it
 * lies on the ground of map `at` (SCENE3D_GROUND_FLOOD_LIFT_STEP, _ZERO and
 * _UNIT): every vertex of the surface itself, and nothing on it. */
static void floodLifts(Scene3dMesh *mesh, uint32_t from, const OverviewMap *at,
                       const OverviewMap *to, const uint8_t *heights,
                       const uint8_t *only) {
  SoftCtx was, now;
  uint32_t v;
  floodCtx(&was, at, heights);
  floodCtx(&now, to, heights);
  for (v = from; v < mesh->vertCount; v++) {
    Scene3dVertex *p = &mesh->verts[v];
    float m = p->tag[0], lift;
    int q;
    if (only != NULL && !only[v - from]) continue;
    if (!(m == SCENE3D_MATERIAL_GROUND || m == SCENE3D_MATERIAL_SWAMP ||
          m == SCENE3D_MATERIAL_ROCK || m == SCENE3D_MATERIAL_PLAIN ||
          m == SCENE3D_MATERIAL_MASONRY || m == SCENE3D_MATERIAL_PAVING) ||
        p->tag[1] >= SCENE3D_GROUND_FLOOD_LIFT_STEP * 0.5f) {
      continue;
    }
    lift = softHeightAt(&now, p->pos[0], p->pos[2]) -
           softHeightAt(&was, p->pos[0], p->pos[2]);
    q = (int)lroundf(lift * SCENE3D_GROUND_FLOOD_LIFT_UNIT);
    if (q == 0) continue;
    if (q > SCENE3D_GROUND_FLOOD_LIFT_ZERO - 1) {
      q = SCENE3D_GROUND_FLOOD_LIFT_ZERO - 1;
    }
    if (q < 1 - SCENE3D_GROUND_FLOOD_LIFT_ZERO) {
      q = 1 - SCENE3D_GROUND_FLOOD_LIFT_ZERO;
    }
    p->tag[1] += SCENE3D_GROUND_FLOOD_LIFT_STEP *
                 (float)(SCENE3D_GROUND_FLOOD_LIFT_ZERO + q);
  }
}

/* Adds mark (Craters filling with water in scene3d_ground.h) and
 * SCENE3D_GROUND_FLOOD_PAD to the length of the normal of vertex `at` of
 * mesh, unless it is past the mesh's end or already marked. */
static void floodMark(Scene3dMesh *mesh, uint32_t at, float mark) {
  float *n;
  float len, to;
  if (at >= mesh->vertCount) return;
  n = mesh->verts[at].normal;
  len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (len >= SCENE3D_GROUND_FLOOD_MARK) return;
  if (len < 1e-6f) {
    n[0] = n[2] = 0.0f;
    n[1] = mark + SCENE3D_GROUND_FLOOD_PAD;
    return;
  }
  to = (len < SCENE3D_GROUND_FLOOD_LONGEST ? len
                                           : SCENE3D_GROUND_FLOOD_LONGEST) +
       mark + SCENE3D_GROUND_FLOOD_PAD;
  n[0] *= to / len;
  n[1] *= to / len;
  n[2] *= to / len;
}

/* How much a chunk's build had made before a square's build: what the
 * square's build adds after it is that square's own. */
typedef struct FloodBefore {
  uint32_t vert, index, foam, foamIndex;
  int      images, smoke;
  uint32_t imageVert[SCENE3D_GROUND_IMAGES_MAX];
  uint32_t imageIndex[SCENE3D_GROUND_IMAGES_MAX];
} FloodBefore;

static void floodBefore(const Scene3dMesh *out, const GroundScratch *scratch,
                        FloodBefore *b) {
  int i;
  b->vert = out->vertCount;
  b->index = out->indexCount;
  b->foam = scratch->shoreFoam.vertCount;
  b->foamIndex = scratch->shoreFoam.indexCount;
  b->images = scratch->images != NULL ? scratch->images->count : 0;
  b->smoke = scratch->images != NULL ? scratch->images->smokeCount : 0;
  for (i = 0; i < b->images; i++) {
    b->imageVert[i] = scratch->images->mesh[i].vertCount;
    b->imageIndex[i] = scratch->images->mesh[i].indexCount;
  }
}

/* Takes back what a square's build added beside the chunk's own mesh since
 * b: for a square of which only the surface is built again as it was, whose
 * models, rocks' white water and smoke stand as they are. */
static void floodUndoBeside(GroundScratch *scratch, const FloodBefore *b) {
  int i;
  scratch->shoreFoam.vertCount = b->foam;
  scratch->shoreFoam.indexCount = b->foamIndex;
  if (scratch->images == NULL) return;
  for (i = 0; i < scratch->images->count; i++) {
    Scene3dMesh *m = &scratch->images->mesh[i];
    m->vertCount = i < b->images ? b->imageVert[i] : 0;
    m->indexCount = i < b->images ? b->imageIndex[i] : 0;
  }
  scratch->images->count = b->images;
  scratch->images->smokeCount = b->smoke;
}

/* Marks (floodMark) what a square's build added beside the chunk's own
 * mesh since b: the white water round its rocks and its models with images,
 * a mesh of whose image the build may have begun. */
static void floodMarkBeside(GroundScratch *scratch, const FloodBefore *b,
                            float mark) {
  uint32_t v;
  int i;
  for (v = b->foam; v < scratch->shoreFoam.vertCount; v++) {
    floodMark(&scratch->shoreFoam, v, mark);
  }
  for (i = 0; scratch->images != NULL && i < scratch->images->count; i++) {
    Scene3dMesh *m = &scratch->images->mesh[i];
    for (v = i < b->images ? b->imageVert[i] : 0; v < m->vertCount; v++) {
      floodMark(m, v, mark);
    }
  }
}

/* Whether triangle t (the index of its first index) of mesh, not yet
 * marked, is water. */
static bool floodOwnWater(const Scene3dMesh *mesh, uint32_t t) {
  const Scene3dVertex *v = &mesh->verts[mesh->indices[t]];
  float len = sqrtf(v->normal[0] * v->normal[0] + v->normal[1] * v->normal[1] +
                    v->normal[2] * v->normal[2]);
  return v->tag[0] < 0.0f && len > 1.5f && len < 2.5f;
}

/* Marks what the chunk's own build of square (x, y) made since b as the
 * ground as it is now round the square of flood that floodOwnerOf gives it
 * (Craters filling with water in scene3d_ground.h): that square's build and
 * nothing else, the same build the ground as it was is made by
 * (addFloodGround). Where only the surface of the square is built again
 * (floodOwnerOf), only that surface is marked, and everything standing on
 * it is left as it is, drawn always. The surface carries how far it lies
 * from the ground as it was (floodLifts). Water on the square of flood's own
 * square, and on any square of land round it, is marked as its own
 * instead; water on a square that was water before is drawn always. A
 * vertex any triangle marked otherwise shares is copied for that triangle.
 * Nothing is marked for a square no square of flood is beside. was is room
 * for a map, and *made what it holds (floodWasMap). */
static bool floodMarkNow(Scene3dMesh *out, GroundScratch *scratch,
                         const OverviewMap *om, const uint8_t *heights,
                         const GroundBuild *build, int x, int y,
                         const FloodBefore *b, OverviewMap *was, int *made,
                         uint32_t surfaceFrom, uint32_t surfaceTo) {
  bool surfaceOnly;
  int f = floodOwnerOf(build, om, x, y, &surfaceOnly), mx, my;
  uint32_t end = out->vertCount, span = end - b->vert, t, v;
  float mark, own;
  /* For each vertex of the square's build: 0 left alone, 1 marked as the
     ground, 2 marked as water. */
  uint8_t *kind;
  uint32_t *copy = NULL;
  bool ok = true;
  if (f < 0) return true;
  mx = build->flood[f][0];
  my = build->flood[f][1];
  mark = SCENE3D_GROUND_FLOOD_MARK *
         (float)(1 + SCENE3D_GROUND_FLOOD_NOW +
                 SCENE3D_GROUND_FLOOD_CODE(mx, my, x - mx, y - my));
  own = SCENE3D_GROUND_FLOOD_MARK *
        (float)(1 +
                ((x != mx || y != my) &&
                         isWater(scene3dGroundKindOfTile(om->tile[x][y]))
                     ? SCENE3D_GROUND_FLOOD_ALWAYS
                     : SCENE3D_GROUND_FLOOD_OWN) +
                SCENE3D_GROUND_FLOOD_CODE(mx, my, x - mx, y - my));
  kind = (uint8_t *)calloc(span > 0 ? span : 1, 1);
  if (kind == NULL) return false;
  /* Which triangles are marked, and as what: every one, water as water;
     or, of a square whose surface alone is built again, its surface's. */
  for (t = b->index; t + 2 < out->indexCount; t += 3) {
    int k;
    uint8_t as;
    if (surfaceOnly) {
      if (t < surfaceFrom || t >= surfaceTo || floodOwnWater(out, t)) continue;
      as = 1;
    } else {
      as = floodOwnWater(out, t) ? 2 : 1;
    }
    for (k = 0; k < 3; k++) {
      uint32_t at = out->indices[t + (uint32_t)k];
      if (at >= b->vert && at < end && kind[at - b->vert] < as) {
        kind[at - b->vert] = as;
      }
    }
  }
  /* A vertex of water that ground shares, or of the surface that anything
     standing on it shares, is copied for the triangle that is not marked
     as it is. */
  for (t = b->index; ok && t + 2 < out->indexCount; t += 3) {
    int k;
    uint8_t as;
    if (surfaceOnly) {
      if (t >= surfaceFrom && t < surfaceTo && !floodOwnWater(out, t)) continue;
      as = 0;
    } else {
      if (floodOwnWater(out, t)) continue;
      as = 1;
    }
    for (k = 0; ok && k < 3; k++) {
      uint32_t at = out->indices[t + (uint32_t)k];
      if (at < b->vert || at >= end || kind[at - b->vert] == as) continue;
      if (copy == NULL) {
        copy = (uint32_t *)malloc(sizeof(uint32_t) * span);
        if (copy == NULL) {
          ok = false;
          break;
        }
        memset(copy, 0xff, sizeof(uint32_t) * span);
      }
      if (copy[at - b->vert] == UINT32_MAX) {
        Scene3dVertex twin = out->verts[at];
        ok = scene3dMeshReserve(out, 1, 0);
        if (!ok) break;
        copy[at - b->vert] = out->vertCount;
        out->verts[out->vertCount++] = twin;
        if (as == 1) floodMark(out, out->vertCount - 1, mark);
      }
      out->indices[t + (uint32_t)k] = copy[at - b->vert];
    }
  }
  if (ok && was != NULL) {
    /* Which of the build's vertices, and of the copies made after them,
       are marked as the ground: a copy is when it was made for a triangle
       marked as the ground, which every copy is unless only the surface is
       built again. */
    uint32_t all = out->vertCount - b->vert;
    uint8_t *ground = (uint8_t *)malloc(all > 0 ? all : 1);
    if (ground == NULL) {
      ok = false;
    } else {
      for (v = 0; v < span; v++) ground[v] = kind[v] == 1;
      for (v = span; v < all; v++) ground[v] = !surfaceOnly;
      floodWasMap(build, om, f, was, made);
      floodLifts(out, b->vert, om, was, heights, ground);
      free(ground);
    }
  }
  if (!surfaceOnly) floodMarkBeside(scratch, b, mark);
  for (v = b->vert; ok && v < end; v++) {
    if (kind[v - b->vert] == 1) floodMark(out, v, mark);
    if (kind[v - b->vert] == 2) floodMark(out, v, own);
  }
  free(copy);
  free(kind);
  return ok;
}

bool scene3dGroundFloodMarkForTest(Scene3dMesh *out, const OverviewMap *om,
                                   int floodX, int floodY, int x, int y,
                                   uint32_t vertFrom, uint32_t indexFrom,
                                   uint32_t surfaceFrom, uint32_t surfaceTo) {
  uint8_t flood[1][2];
  GroundBuild build;
  GroundScratch scratch;
  FloodBefore b;
  OverviewMap *was;
  int made = -1;
  bool ok;
  if (out == NULL || om == NULL || !inMap(floodX, floodY) ||
      vertFrom > out->vertCount || indexFrom > out->indexCount) {
    return false;
  }
  was = (OverviewMap *)malloc(sizeof(*was));
  if (was == NULL) return false;
  flood[0][0] = (uint8_t)floodX;
  flood[0][1] = (uint8_t)floodY;
  memset(&build, 0, sizeof(build));
  build.flood = (const uint8_t (*)[2])flood;
  build.floodCount = 1;
  floodGroupsFill(&build);
  memset(&scratch, 0, sizeof(scratch));
  floodBefore(out, &scratch, &b);
  b.vert = vertFrom;
  b.index = indexFrom;
  ok = floodMarkNow(out, &scratch, om, NULL, &build, x, y, &b, was, &made,
                    surfaceFrom, surfaceTo);
  free(was);
  return ok;
}

/* Drops the vertices of mesh no triangle uses. False without the memory. */
static bool floodKeepUsed(Scene3dMesh *mesh) {
  uint32_t *to, v, t, kept = 0;
  if (mesh->vertCount == 0) return true;
  to = (uint32_t *)malloc(sizeof(uint32_t) * mesh->vertCount);
  if (to == NULL) return false;
  memset(to, 0xff, sizeof(uint32_t) * mesh->vertCount);
  for (t = 0; t < mesh->indexCount; t++) to[mesh->indices[t]] = 0;
  for (v = 0; v < mesh->vertCount; v++) {
    if (to[v] == UINT32_MAX) continue;
    to[v] = kept;
    mesh->verts[kept++] = mesh->verts[v];
  }
  for (t = 0; t < mesh->indexCount; t++) mesh->indices[t] = to[mesh->indices[t]];
  mesh->vertCount = kept;
  free(to);
  return true;
}

/* As many squares as a chunk can build round craters filling with water:
 * the nine round each. */
#define FLOOD_SQUARES (SCENE3D_GROUND_FLOODS * 9)

/* The ground round each crater filling with water (GroundBuild.flood) that
 * lies in the chunk, built as it was before: each of the chunk's squares
 * round one (squares, count of them) that floodOwnerOf gives a crater, from
 * the map with every crater of that crater's group (floodGroupOf) put back,
 * after the chunk's own triangles, with
 * the white water round its rocks and its models with images beside them,
 * all marked (Craters filling with water in scene3d_ground.h). */
static bool addFloodGround(Scene3dMesh *out, GroundScratch *scratch,
                           const OverviewMap *om, const uint8_t *heights,
                           const uint8_t (*squares)[2], int count,
                           const GroundBuild *build) {
  OverviewMap *was;
  Scene3dMesh square;
  bool ok = true;
  int s, made = -1;

  was = (OverviewMap *)malloc(sizeof(*was));
  if (was == NULL) return true;
  scene3dMeshInit(&square);
  for (s = 0; ok && s < count; s++) {
    int x = squares[s][0], y = squares[s][1];
    bool surfaceOnly;
    int f = floodOwnerOf(build, om, x, y, &surfaceOnly), mx, my;
    FloodBefore b;
    float mark;
    uint32_t v;
    if (f < 0) continue;
    mx = build->flood[f][0];
    my = build->flood[f][1];
    mark = SCENE3D_GROUND_FLOOD_MARK *
           (float)(1 + SCENE3D_GROUND_FLOOD_CODE(mx, my, x - mx, y - my));
    floodWasMap(build, om, f, was, &made);
    gSurfaceFrom = gSurfaceTo = 0;
    /* The water's shallows go by the shore as it is now, so that the water
       round the crater is the same in both and only the crater's own
       changes. */
    gShoreMap = om;
    gFloodNow = om;
    gFloodNowHeights = heights;
    gFloodWas = was;
    gFloodWasMade = &made;
    scene3dMeshClear(&square);
    floodBefore(&square, scratch, &b);
    ok = buildSquareSoft(&square, scratch, was, heights, NULL, NULL, 0, 0, x,
                         y, NULL);
    gFloodNow = NULL;
    gFloodWas = NULL;
    gFloodWasMade = NULL;
    gShoreMap = om;
    if (ok) {
      /* No water: the ground as it is now has all there is, drawn always
         (floodMarkNow). */
      uint32_t t, kept = 0;
      for (t = 0; t + 2 < square.indexCount; t += 3) {
        if (floodOwnWater(&square, t)) continue;
        /* Of a square whose surface alone is built again, that alone. */
        if (surfaceOnly && (t < gSurfaceFrom || t >= gSurfaceTo)) continue;
        square.indices[kept] = square.indices[t];
        square.indices[kept + 1] = square.indices[t + 1];
        square.indices[kept + 2] = square.indices[t + 2];
        kept += 3;
      }
      square.indexCount = kept;
      if (surfaceOnly) ok = floodKeepUsed(&square);
      floodLifts(&square, 0, was, om, heights, NULL);
    }
    for (v = 0; ok && v < square.vertCount; v++) floodMark(&square, v, mark);
    if (ok && surfaceOnly) floodUndoBeside(scratch, &b);
    if (ok && !surfaceOnly) floodMarkBeside(scratch, &b, mark);
    ok = ok && scene3dMeshAppend(out, &square, NULL, NULL);
  }
  scene3dMeshFree(&square);
  free(was);
  return ok;
}

/* Whether square (x, y) is one of the nine round a crater filling with
 * water the chunk is built round: built by itself, never in a run of even
 * squares, so that what is drawn of it as it is now is its own alone. */
static bool floodNear(const GroundBuild *build, int x, int y) {
  int f;
  for (f = 0; f < build->floodCount; f++) {
    if (abs(x - build->flood[f][0]) <= 1 && abs(y - build->flood[f][1]) <= 1) {
      return true;
    }
  }
  return false;
}

static bool buildChunk(Scene3dMesh *out, Scene3dGroundImages *images,
                       const OverviewMap *om, const Scene3dAtlas *atlas,
                       const uint8_t *heights, int chunkX, int chunkY,
                       Scene3dGroundStyle style, const GroundLook *look,
                       const GroundBuild *build) {
  GroundScratch scratch;
  SoftNode *kept = NULL;
  SoftEven *even = NULL;
  signed char *keptPlain = NULL;
  /* The squares round craters filling with water the chunk built. */
  uint8_t floodSquares[FLOOD_SQUARES][2];
  int floodSquareCount = 0;
  OverviewMap *floodWas = NULL; /* room for the map as it was round one */
  int floodMade = -1;           /* the group it was last made for */
  int keptX = chunkX * SCENE3D_CHUNK_SQUARES - SOFT_KEPT_MARGIN;
  int keptY = chunkY * SCENE3D_CHUNK_SQUARES - SOFT_KEPT_MARGIN;
  bool ok = true;
  int x, y, i;

  scene3dMeshClear(out);
  if (images != NULL) {
    images->count = 0;
    images->smokeCount = 0;
  }
  if (chunkX < 0 || chunkX >= SCENE3D_CHUNKS_ACROSS || chunkY < 0 ||
      chunkY >= SCENE3D_CHUNKS_ACROSS) {
    return true;
  }
  memset(&scratch, 0, sizeof(scratch));
  scratch.signs = om;
  scratch.detail = look->detail;
  scratch.marsh = look->marsh;
  scratch.images = images;
  gBuildDims = look->dims;
  gBuild = build;
  useColours(look->colours, look->surfaces);
  gPalette = look->palette;
  gLayout = look->layout;
  gCover = look->cover;
  if (style != SCENE3D_GROUND_STYLE_TILES) atlas = NULL;
  /* A skin's pieces are painted ground's alone. */
  gPieces = atlas == NULL && build->fn != NULL ? look->pieces : NULL;
  gPieceJobCount = 0;
  gMiniature = atlas == NULL && look->miniature;
  /* The miniature look's firs, in its own look or where the skin asks for
     them; painted ground's alone. */
  gFirs = atlas == NULL && (look->trees == SCENE3D_TREES_FIRS ||
                            (look->trees == SCENE3D_TREES_OWN && gMiniature));
  gTreeSlots = treeSlotsOf(look->treeSlots);
  gShore = gMiniature && gSurfaces == 0;
  /* Painted ground's alone, and not where a skin's images draw it: what a
     vertex of theirs carries says something else. */
  gShoreBand = atlas == NULL && look->shoreBand && gSurfaces == 0;
  gShoreMap = om;
  /* A skin's images are painted ground's alone. */
  if (atlas != NULL) gSurfaces = 0;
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
      ctx.beach = gShore;
      ctx.craterTile = gColours->craterTile != 0;
      ctx.waterTile = gColours->waterTile != 0;
      ctx.shoreTile = ctx.waterTile || gColours->shoreTile != 0;
      ctx.bankSlope = gColours->riverBankSlope;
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
      if (gCapture != NULL) {
        /* The one square asked for, and where it ends. */
        if (x != gCapture->mx || y != gCapture->my) continue;
        ok = buildSquareSoft(out, &scratch, om, heights, kept, keptPlain,
                             keptX, keptY, x, y, NULL);
        gCaptureEnd = out->vertCount;
        continue;
      }
      if (gOnly != NULL) {
        /* The one square asked for, and the triangles it built. */
        if (x != gOnly->mx || y != gOnly->my) continue;
        gOnly->from = out->indexCount;
        ok = buildSquareSoft(out, &scratch, om, heights, kept, keptPlain,
                             keptX, keptY, x, y, NULL);
        gOnly->to = out->indexCount;
        continue;
      }
      {
        bool byFlood = false;
        FloodBefore before;
        if (atlas == NULL) byFlood = floodNear(build, x, y);
        if (byFlood) {
          floodBefore(out, &scratch, &before);
          gSurfaceFrom = gSurfaceTo = 0;
          gFloodNow = om;
          gFloodNowHeights = heights;
          if (floodWas == NULL) {
            floodWas = (OverviewMap *)malloc(sizeof(*floodWas));
          }
          gFloodWas = floodWas;
          gFloodWasMade = &floodMade;
        }
        ok = atlas != NULL
                 ? buildSquare(out, &scratch, om, atlas, heights, x, y)
                 : buildSquareSoft(
                       out, &scratch, om, heights, kept, keptPlain, keptX,
                       keptY, x, y,
                       even != NULL && !byFlood
                           ? &even[(x - chunkX * SCENE3D_CHUNK_SQUARES) *
                                       SCENE3D_CHUNK_SQUARES +
                                   (y - chunkY * SCENE3D_CHUNK_SQUARES)]
                           : NULL);
        gFloodNow = NULL;
        gFloodWas = NULL;
        gFloodWasMade = NULL;
        if (ok && byFlood) {
          ok = floodMarkNow(out, &scratch, om, heights, build, x, y, &before,
                            floodWas, &floodMade, gSurfaceFrom, gSurfaceTo);
          if (floodSquareCount < FLOOD_SQUARES) {
            floodSquares[floodSquareCount][0] = (uint8_t)x;
            floodSquares[floodSquareCount][1] = (uint8_t)y;
            floodSquareCount++;
          }
        }
      }
    }
  }
  if (ok && even != NULL) {
    ok = addSoftEven(out,
                     (SoftEven (*)[SCENE3D_CHUNK_SQUARES])(void *)even,
                     chunkX * SCENE3D_CHUNK_SQUARES,
                     chunkY * SCENE3D_CHUNK_SQUARES);
  }
  free(even);
  free(floodWas);
  if (ok && floodSquareCount > 0) {
    ok = addFloodGround(out, &scratch, om, heights,
                        (const uint8_t (*)[2])floodSquares, floodSquareCount,
                        build);
  }
  if (ok) ok = scene3dMeshAppend(out, &scratch.shoreFoam, NULL, NULL);
  if (ok) ok = addUnseen(out, om, heights, chunkX, chunkY);

  for (i = 0; i < SCENE3D_TREE_SLOTS; i++) {
    scene3dMeshFree(&scratch.tree[i]);
    scene3dMeshFree(&scratch.treeFar[i]);
    scene3dMeshFree(&scratch.treeEdge[i]);
    scene3dMeshFree(&scratch.treeTop[i]);
  }
  scene3dMeshFree(&scratch.mine);
  scene3dMeshFree(&scratch.mineSign);
  scene3dMeshFree(&scratch.mineRest);
  scene3dMeshFree(&scratch.one);
  scene3dMeshFree(&scratch.piece);
  scene3dMeshFree(&scratch.pieceRef);
  free(scratch.pieceMap);
  {
    int k, v;
    for (k = 0; k < SCENE3D_COVERS; k++) {
      for (v = 0; v < SCENE3D_PIECE_VARIANTS; v++) {
        scene3dMeshFree(&scratch.cover[k][v]);
        scene3dMeshFree(&scratch.coverRef[k][v]);
      }
    }
  }
  scene3dMeshFree(&scratch.shoreFoam);
  free(kept);
  free(keptPlain);
  gBuildDims = true;
  gBuild = NULL;
  gMiniature = false;
  gFirs = false;
  gTreeSlots = SCENE3D_TREE_VARIANTS;
  gShore = false;
  gShoreBand = false;
  gShoreMap = NULL;
  /* The calling thread is left with the process's colours, as it was
     before there were builder threads; a builder's thread with the
     built-in ones, so that it never reads what the caller's thread sets. */
  useColours(build->job != NULL && !build->fill ? &kBuiltIn : NULL, 0);
  gPalette = build->job != NULL && !build->fill ? &kScene3dPaletteBuiltIn
                                                : paletteOf(NULL);
  gLayout = build->job != NULL && !build->fill ? &kScene3dBuildingsBuiltIn
                                              : layoutOf(NULL);
  gCover = build->job != NULL && !build->fill ? &kScene3dCoverBuiltIn
                                             : coverOf(NULL);
  gPieces = NULL;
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
  const GroundLast *last = lastOfThread(false);
  return last != NULL && last->have ? last->copy.tops : NULL;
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
     them in whatever style the thread built last, another view's perhaps.
     A record that was never zeroed may hold anything here; what is no style
     is cleared. */
  if (seen->style != SEEN_STYLE_OF(SCENE3D_GROUND_STYLE_TILES) &&
      seen->style != SEEN_STYLE_OF(SCENE3D_GROUND_STYLE_PAINTED)) {
    seen->style = 0;
  }
  seen->detail = 0;
  /* The craters filling go with the map; whether to note them stays. */
  seen->floodCount = 0;
  seen->freshCount = 0;
  if (seen->floodsOn != 1) seen->floodsOn = 0;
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
  /* So is whether they are built for the miniature look. */
  if (seen->miniature != 1) seen->miniature = 0;
  if (seen->marsh != 1) seen->marsh = 0;
  if (seen->shoreBand != 1) seen->shoreBand = 0;
  /* And the buildings' rules and pieces, and the ground cover's ways. */
  if (seen->haveBuildings != 1) seen->haveBuildings = 0;
  if (seen->haveCover != 1) seen->haveCover = 0;
  if (seen->trees > SCENE3D_TREES_FIRS) seen->trees = SCENE3D_TREES_OWN;
  if ((seen->treeSlots & ~(SCENE3D_TREE_SINGLE | SCENE3D_TREE_BY_TILE)) >
      SCENE3D_TREE_SLOTS) {
    seen->treeSlots = 0;
  }
  {
    int p;
    for (p = 0; p < SCENE3D_PIECES; p++) {
      if (seen->pieces.variants[p] > SCENE3D_PIECE_VARIANTS) {
        seen->pieces.variants[p] = 0;
      }
    }
  }
  /* The thread's copy goes with the record it is a copy of. A reset of any
     other record leaves it alone. */
  {
    GroundLast *last = lastOfThread(false);
    if (last != NULL && (last->of == seen || last->of == NULL)) {
      last->have = false;
      last->of = NULL;
    }
  }
}

/* Whether a square is in sight with water the 3D view draws on it. */
static bool floodWaterInSight(const OverviewMap *om, int x, int y) {
  Scene3dGroundKind kind;
  uint8_t flags;
  if (x < 0 || x >= MAP_ARRAY_SIZE || y < 0 || y >= MAP_ARRAY_SIZE) {
    return false;
  }
  flags = om->flags[x][y];
  if (!(flags & OVERVIEW_F_LIVE) || !(flags & OVERVIEW_F_SIGHT) ||
      (flags & OVERVIEW_F_HIDDEN)) {
    return false;
  }
  kind = scene3dGroundKindOfTile(
      scene3dGroundTileBeneath(om->tile[x][y], om->under[x][y]));
  return kind == SCENE3D_GROUND_RIVER || kind == SCENE3D_GROUND_DEEP_SEA ||
         kind == SCENE3D_GROUND_BOAT || kind == SCENE3D_GROUND_BRIDGE;
}

/* Notes square (x, y) as one the view saw fill (Scene3dGroundSeen.fresh).
 * With the list full the one noted first gives way. */
static void floodFreshAdd(Scene3dGroundSeen *seen, int x, int y) {
  int i;
  if (seen->freshCount > SCENE3D_GROUND_FRESH) seen->freshCount = 0;
  for (i = 0; i < seen->freshCount; i++) {
    if (seen->fresh[i][0] == x && seen->fresh[i][1] == y) return;
  }
  if (seen->freshCount == SCENE3D_GROUND_FRESH) {
    memmove(seen->fresh[0], seen->fresh[1],
            sizeof(seen->fresh[0]) * (SCENE3D_GROUND_FRESH - 1));
    seen->freshCount--;
  }
  seen->fresh[seen->freshCount][0] = (uint8_t)x;
  seen->fresh[seen->freshCount][1] = (uint8_t)y;
  seen->freshCount++;
}

/* Forgets the squares seen filling that no longer change how anything is
 * built: no longer river, or with neither a crater nor a crater still
 * filling among their eight neighbours. */
static void floodFreshPrune(Scene3dGroundSeen *seen) {
  int i, kept = 0;
  if (seen->freshCount > SCENE3D_GROUND_FRESH) seen->freshCount = 0;
  for (i = 0; i < seen->freshCount; i++) {
    int x = seen->fresh[i][0], y = seen->fresh[i][1], dx, dy, f;
    bool keep = false;
    if (scene3dGroundKindOfTile(seen->tile[x][y]) == SCENE3D_GROUND_RIVER) {
      for (dx = -1; dx <= 1 && !keep; dx++) {
        for (dy = -1; dy <= 1 && !keep; dy++) {
          int nx = x + dx, ny = y + dy;
          if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
              nx >= MAP_ARRAY_SIZE || ny >= MAP_ARRAY_SIZE) {
            continue;
          }
          keep = scene3dGroundKindOfTile(seen->tile[nx][ny]) ==
                 SCENE3D_GROUND_CRATER;
          for (f = 0; f < seen->floodCount && !keep; f++) {
            keep = seen->flood[f][0] == nx && seen->flood[f][1] == ny;
          }
        }
      }
    }
    if (keep) {
      seen->fresh[kept][0] = (uint8_t)x;
      seen->fresh[kept][1] = (uint8_t)y;
      kept++;
    }
  }
  seen->freshCount = (uint8_t)kept;
}

/* Notes square (x, y), whose tile the record last saw is changing to om's,
 * where a crater in sight has become river beside water in sight, the
 * entity builder's own test (scene3d_entities.c) less how long the square
 * has been in sight. */
static void floodNote(Scene3dGroundSeen *seen, const OverviewMap *om, int x,
                      int y) {
  int dx, dy, i;
  bool beside = false;
  if (scene3dGroundKindOfTile(seen->tile[x][y]) != SCENE3D_GROUND_CRATER ||
      scene3dGroundKindOfTile(om->tile[x][y]) != SCENE3D_GROUND_RIVER ||
      !floodWaterInSight(om, x, y)) {
    return;
  }
  for (dx = -1; dx <= 1 && !beside; dx++) {
    for (dy = -1; dy <= 1 && !beside; dy++) {
      if ((dx != 0 || dy != 0) && floodWaterInSight(om, x + dx, y + dy) &&
          scene3dGroundKindOfTile(seen->tile[x + dx][y + dy]) !=
              SCENE3D_GROUND_CRATER) {
        beside = true;
      }
    }
  }
  if (!beside) return;
  floodFreshAdd(seen, x, y);
  for (i = 0; i < seen->floodCount; i++) {
    if (seen->flood[i][0] == x && seen->flood[i][1] == y) return;
  }
  if (seen->floodCount >= SCENE3D_GROUND_FLOODS) return;
  seen->flood[seen->floodCount][0] = (uint8_t)x;
  seen->flood[seen->floodCount][1] = (uint8_t)y;
  seen->floodWas[seen->floodCount] = seen->tile[x][y];
  seen->floodCount++;
}

void scene3dGroundSeenSetFloods(Scene3dGroundSeen *seen, bool on) {
  seen->floodsOn = on ? 1 : 0;
  if (!on) {
    seen->floodCount = 0;
    seen->freshCount = 0;
  }
}

int scene3dGroundSeenKeepFloods(Scene3dGroundSeen *seen,
                                const float (*rows)[4], int count,
                                uint8_t dirty[SCENE3D_CHUNK_COUNT]) {
  int i, k, kept = 0, gone = 0;
  if (seen->floodCount > SCENE3D_GROUND_FLOODS) seen->floodCount = 0;
  for (i = 0; i < seen->floodCount; i++) {
    bool playing = false;
    for (k = 0; k < count && !playing; k++) {
      playing = (int)rows[k * SCENE3D_FLOOD_ROWS][0] == seen->flood[i][0] &&
                (int)rows[k * SCENE3D_FLOOD_ROWS][1] == seen->flood[i][1];
    }
    if (playing) {
      seen->flood[kept][0] = seen->flood[i][0];
      seen->flood[kept][1] = seen->flood[i][1];
      seen->floodWas[kept] = seen->floodWas[i];
      kept++;
    } else {
      scene3dGroundMarkRect(dirty, seen->flood[i][0] - 1,
                            seen->flood[i][1] - 1, seen->flood[i][0] + 1,
                            seen->flood[i][1] + 1);
      gone++;
    }
  }
  seen->floodCount = (uint8_t)kept;
  return gone;
}

void scene3dGroundSetFloodsWere(const uint8_t *tiles) {
  if (tiles == NULL) {
    gProcessFloodWasSet = false;
    return;
  }
  memcpy(gProcessFloodWas, tiles, sizeof(gProcessFloodWas));
  gProcessFloodWasSet = true;
}

bool scene3dGroundSetFresh(const uint8_t (*squares)[2], int count) {
  if (count < 0 || squares == NULL) count = 0;
  if (count > SCENE3D_GROUND_FRESH) count = SCENE3D_GROUND_FRESH;
  if (count == gProcessFreshCount &&
      (count == 0 ||
       memcmp(squares, gProcessFresh, sizeof(gProcessFresh[0]) *
                                          (size_t)count) == 0)) {
    return false;
  }
  if (count > 0) {
    memcpy(gProcessFresh, squares, sizeof(gProcessFresh[0]) * (size_t)count);
  }
  gProcessFreshCount = count;
  return true;
}

bool scene3dGroundSetFloods(const uint8_t (*squares)[2], int count) {
  if (count < 0) count = 0;
  if (count > SCENE3D_GROUND_FLOODS) count = SCENE3D_GROUND_FLOODS;
  if (count == gProcessFloodCount &&
      (count == 0 ||
       memcmp(squares, gProcessFlood, sizeof(gProcessFlood[0]) *
                                          (size_t)count) == 0)) {
    return false;
  }
  if (count > 0) {
    memcpy(gProcessFlood, squares, sizeof(gProcessFlood[0]) * (size_t)count);
  }
  gProcessFloodCount = count;
  return true;
}

/* The most roads changing look one sync notes as following a flood. */
#define FLOOD_FOLLOWERS 1024

/* Notes each road square in sight whose look changed at this sync (a road
 * become a bridge over a river that has come beside it, or a bridge whose
 * form changes) and that has a square of flood among its eight neighbours,
 * as a square of flood itself, with the tile it had before: its ground is
 * built as it was and as it is now and its water comes with the front, as a
 * crater's does. */
static void floodNoteFollowers(Scene3dGroundSeen *seen, const OverviewMap *om,
                               const uint8_t (*changed)[3], int count) {
  int c, i;
  for (c = 0; c < count; c++) {
    int x = changed[c][0], y = changed[c][1];
    Scene3dGroundKind before = scene3dGroundKindOfTile(changed[c][2]);
    Scene3dGroundKind now = scene3dGroundKindOfTile(om->tile[x][y]);
    bool beside = false, listed = false;
    if ((before != SCENE3D_GROUND_ROAD && before != SCENE3D_GROUND_BRIDGE) ||
        (now != SCENE3D_GROUND_ROAD && now != SCENE3D_GROUND_BRIDGE) ||
        !(om->flags[x][y] & OVERVIEW_F_LIVE) ||
        !(om->flags[x][y] & OVERVIEW_F_SIGHT)) {
      continue;
    }
    for (i = 0; i < seen->floodCount; i++) {
      int ox = abs(seen->flood[i][0] - x), oy = abs(seen->flood[i][1] - y);
      if (ox == 0 && oy == 0) listed = true;
      else if (ox <= 1 && oy <= 1) beside = true;
    }
    if (listed || !beside || seen->floodCount >= SCENE3D_GROUND_FLOODS) {
      continue;
    }
    seen->flood[seen->floodCount][0] = (uint8_t)x;
    seen->flood[seen->floodCount][1] = (uint8_t)y;
    seen->floodWas[seen->floodCount] = changed[c][2];
    seen->floodCount++;
  }
}

/* Whether a tile is building or what shooting a building leaves, as
 * ultraBuiltAt reads it. */
static bool builtTile(uint8_t tile) {
  Scene3dGroundKind kind = scene3dGroundKindOfTile(tile);
  return kind == SCENE3D_GROUND_BUILDING ||
         kind == SCENE3D_GROUND_HALF_BUILDING ||
         kind == SCENE3D_GROUND_RUBBLE;
}

/* Marks the chunks holding any square from (x0, y0) to (x1, y1), the part
 * off the map left out. */
static void markChunksOver(uint8_t dirty[SCENE3D_CHUNK_COUNT], int x0, int y0,
                           int x1, int y1) {
  int cx, cy;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > MAP_ARRAY_SIZE - 1) x1 = MAP_ARRAY_SIZE - 1;
  if (y1 > MAP_ARRAY_SIZE - 1) y1 = MAP_ARRAY_SIZE - 1;
  for (cy = y0 / SCENE3D_CHUNK_SQUARES; cy <= y1 / SCENE3D_CHUNK_SQUARES;
       cy++) {
    for (cx = x0 / SCENE3D_CHUNK_SQUARES; cx <= x1 / SCENE3D_CHUNK_SQUARES;
         cx++) {
      dirty[SCENE3D_CHUNK_INDEX(cx, cy)] = 1;
    }
  }
}

/* A square became or stopped being building: whether each square along its
 * row and column is part of a wall is read up to wallRun - 1 squares away
 * (ultraIsWall, ultraWallWay), and a square's look reads that of the
 * squares beside it, so the chunks of those lines one square wide either
 * side and one square further are built again. scene3dGroundMarkSquare
 * reaches only SOFT_TINT_SQUARES, which a skin's wall run may pass. */
static void markWallLines(uint8_t dirty[SCENE3D_CHUNK_COUNT],
                          const Scene3dBuildings *layout, int mx, int my) {
  int reach = layout->wallRun;
  if (reach <= SOFT_TINT_SQUARES) return;
  markChunksOver(dirty, mx - reach, my - 1, mx + reach, my + 1);
  markChunksOver(dirty, mx - 1, my - reach, mx + 1, my + reach);
}

int scene3dGroundSync(Scene3dGroundSeen *seen, const OverviewMap *om,
                      uint8_t dirty[SCENE3D_CHUNK_COUNT]) {
  const Scene3dBuildings *layout = layoutOf(seen);
  int changed = 0;
  int x, y;
  /* Squares whose tile changed at this sync while floods are noted, and
     what they had before. */
  uint8_t followers[FLOOD_FOLLOWERS][3];
  int followerCount = 0;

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
      if (seen->floodsOn == 1 && seen->synced &&
          seen->tile[x][y] != tile) {
        floodNote(seen, om, x, y);
        if (followerCount < FLOOD_FOLLOWERS) {
          followers[followerCount][0] = (uint8_t)x;
          followers[followerCount][1] = (uint8_t)y;
          followers[followerCount][2] = seen->tile[x][y];
          followerCount++;
        }
      }
      if (seen->tile[x][y] != tile &&
          (builtTile(seen->tile[x][y]) || builtTile(tile))) {
        markWallLines(dirty, layout, x, y);
      }
      seen->tile[x][y] = tile;
      seen->look[x][y] = look;
      seen->under[x][y] = under;
      scene3dGroundMarkSquare(dirty, x, y);
      changed++;
    }
  }
  if (followerCount > 0) {
    floodNoteFollowers(seen, om, (const uint8_t (*)[3])followers,
                       followerCount);
  }
  if (changed > 0 && seen->freshCount > 0) floodFreshPrune(seen);
  seen->synced = 1;
  /* What a call with no record reads on this thread is this record from now
     on: all of it, so that two views of different maps never leave a
     mixture of the two. */
  {
    GroundLast *last = lastOfThread(true);
    if (last != NULL && (changed > 0 || last->of != seen || !last->have)) {
      memcpy(&last->copy, seen, sizeof(last->copy));
      last->of = seen;
      last->have = true;
    }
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

/* ---- building chunks on threads of their own ----
 *
 * A builder keeps GROUND_JOBS jobs, and more while it builds on more threads
 * than it was made with. Each holds a copy of everything its chunk is built
 * from (the map, the heights, the tile sheet's places and what the record
 * says), so a thread builds it while the map goes on changing; and what it
 * gives, which the caller uploads on its own thread.
 * A job is free, waiting, being built, done or taken by the caller, and
 * moves between those under the builder's lock, which is all the job's
 * builder and its caller share besides the models.
 *
 * The models a model builder makes are kept, as it made them, the first time
 * the chunks are built on the caller's thread (scene3dGroundBuilderBuildNow)
 * or when a job asked for one the builder did not have: the job is then
 * built again with it once the caller has taken it, since a model builder
 * (a skin's, which reads files) is called on the caller's thread only. They
 * are kept under a lock of their own and never change once kept. A job
 * copies a model into its chunk under that lock, so none holds one past it.
 * All of them are let go only with no job being built; and where they come
 * to more than the builder's cap (GROUND_MODELS_BYTES_MAX), those used
 * longest ago are let go as another is kept, on the caller's thread, under
 * the same lock. A job that then wants one let go comes back wanting it, as
 * for one never made. */

/* The most bytes of vertices and indices the kept models come to before
 * those used longest ago are let go. A map has at most 16 pillboxes and 16
 * bases, so every chunk of a map at once wants at most 16 pillboxes, 16
 * bases, a boat, a mine and the trees' forms: in the miniature look, or with a
 * skin, each pillbox about 240 to 340 KB and each base about 215 KB, about
 * 9 MB in all, far more than the few chunks a frame builds want. The cap
 * leaves room over that; it is reached in a long game where every damage
 * stage of every owner's pillbox has been drawn. */
#define GROUND_MODELS_BYTES_MAX ((size_t)16 * 1024 * 1024)

/* One model as the model builder made it, and what it was asked. */
typedef struct GroundModel {
  int         kind, param;
  bool        coloured;  /* a colour was given */
  uint8_t     colour[4];
  bool        withImage; /* it was asked for its image */
  bool        ok;        /* what the model builder returned */
  unsigned    image;
  Scene3dMesh mesh;
  size_t      bytes;     /* of the mesh's vertices and indices */
  uint64_t    used;      /* the models' clock when it was last asked for */
} GroundModel;

struct GroundModels {
  SDL_Mutex            *lock;
  GroundModel         **list;
  int                   count, cap;
  Scene3dGroundModelFn  fn; /* who made them */
  void                 *ctx;
  size_t                bytes; /* of every kept model's mesh */
  size_t                most;  /* the cap on bytes */
  uint64_t              clock; /* counts the times a model is asked for */
};

/* A model a job wanted and its builder did not have. */
typedef struct GroundWant {
  int     kind, param;
  bool    coloured;
  uint8_t colour[4];
  bool    withImage;
} GroundWant;

#define GROUND_WANTS_MAX 32
/* The builds a builder has in hand at the threads it was made with, and the
 * more it has for each thread it builds on over those
 * (scene3dGroundBuilderSetThreads). A caller starts builds and takes them
 * once a frame, so a thread that has built every build in hand waits for the
 * next frame: each thread needs several in hand to be kept busy. */
#define GROUND_JOBS            8
#define GROUND_JOBS_PER_THREAD 8
#define GROUND_JOBS_MAX \
  (GROUND_JOBS + GROUND_JOBS_PER_THREAD * SCENE3D_GROUND_THREADS_MAX)

enum { JOB_FREE = 0, JOB_WAITING, JOB_BUILDING, JOB_DONE, JOB_TAKEN };

struct GroundJob {
  int      state;
  unsigned order; /* when it was started: the first waiting is built first */
  int      chunkX, chunkY;
  /* What it is built from. */
  OverviewMap         om;
  uint8_t             heights[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
  bool                haveHeights;
  Scene3dAtlas        atlas;
  bool                haveAtlas;
  Scene3dGroundStyle  style;
  bool                withImages;
  Scene3dGroundColours colours;
  GroundLook          look;
  Scene3dPalette      palette;
  Scene3dBuildings    layout;
  Scene3dCover        cover;
  Scene3dPieceSet     pieces;
  Scene3dGroundItemColour items[SCENE3D_GROUND_ITEM_COLOURS];
  uint8_t             flood[SCENE3D_GROUND_FLOODS][2];
  uint8_t             floodWas[SCENE3D_GROUND_FLOODS];
  uint8_t             fresh[SCENE3D_GROUND_FRESH][2];
  GroundBuild         build;
  /* The models it wanted, and whether there were more than it could note. */
  GroundWant          want[GROUND_WANTS_MAX];
  int                 wantCount;
  bool                wantMore;
  Scene3dGroundBuilt  out;
};

/* A builder's thread and its place among them: only the first of them, as
 * many as the builder builds on, take jobs. */
typedef struct GroundRunner {
  struct Scene3dGroundBuilder *builder;
  int                          index;
} GroundRunner;

struct Scene3dGroundBuilder {
  SDL_Mutex     *lock;
  SDL_Condition *work; /* a job is waiting, more threads may take one, or the
                          threads are to stop */
  SDL_Condition *done; /* a job is no longer being built */
  SDL_Thread    *thread[SCENE3D_GROUND_THREADS_MAX];
  GroundRunner   runner[SCENE3D_GROUND_THREADS_MAX];
  int            threads;  /* made */
  int            madeWith; /* the threads made when it was created */
  int            active;   /* how many of them take jobs */
  bool           quit;
  unsigned       order;
  /* The jobs: the first jobs are those a build may be started in, and any
     after them are in hand from when there were more, let go once free. */
  GroundJob     *job[GROUND_JOBS_MAX];
  int            jobs;
  GroundModels   models;
  Scene3dGroundPrepareFn   prepare;
  Scene3dGroundUnprepareFn unprepare;
  void                    *prepareCtx;
};

static bool wantSame(int kind, int param, const uint8_t *colour,
                     bool withImage, int kind2, int param2, bool coloured2,
                     const uint8_t colour2[4], bool withImage2) {
  return kind == kind2 && param == param2 && withImage == withImage2 &&
         (colour != NULL) == coloured2 &&
         (colour == NULL || memcmp(colour, colour2, 4) == 0);
}

/* The kept model for this key, or NULL, noted as used now. The caller holds
 * the lock. */
static GroundModel *modelsFind(GroundModels *m, int kind, int param,
                               const uint8_t *colour, bool withImage) {
  int i;
  for (i = 0; i < m->count; i++) {
    GroundModel *e = m->list[i];
    if (wantSame(kind, param, colour, withImage, e->kind, e->param,
                 e->coloured, e->colour, e->withImage)) {
      e->used = ++m->clock;
      return e;
    }
  }
  return NULL;
}

static size_t meshBytes(const Scene3dMesh *mesh) {
  return sizeof(Scene3dVertex) * (size_t)mesh->vertCount +
         sizeof(uint32_t) * (size_t)mesh->indexCount;
}

/* Lets go of the models used longest ago, other than keep, while the kept
 * models come to more than the cap. The caller holds the lock and is on the
 * caller's thread. */
static void modelsTrim(GroundModels *m, const GroundModel *keep) {
  while (m->bytes > m->most && m->count > 1) {
    int i, oldest = -1;
    GroundModel *e;
    for (i = 0; i < m->count; i++) {
      if (m->list[i] == keep) continue;
      if (oldest < 0 || m->list[i]->used < m->list[oldest]->used) oldest = i;
    }
    if (oldest < 0) return;
    e = m->list[oldest];
    m->list[oldest] = m->list[--m->count];
    m->bytes -= e->bytes;
    scene3dMeshFree(&e->mesh);
    free(e);
  }
}

/* Builds a model with the kept models' builder on the calling thread, which
 * is the caller's, and keeps it. NULL where memory ran out. */
static GroundModel *modelsAdd(GroundModels *m, int kind, int param,
                              const uint8_t *colour, bool withImage) {
  GroundModel *e, *had;
  if (m->fn == NULL) return NULL;
  e = (GroundModel *)calloc(1, sizeof(*e));
  if (e == NULL) return NULL;
  e->kind = kind;
  e->param = param;
  e->coloured = colour != NULL;
  if (colour != NULL) memcpy(e->colour, colour, 4);
  e->withImage = withImage;
  scene3dMeshInit(&e->mesh);
  e->ok = m->fn(m->ctx, &e->mesh, kind, param, colour,
                withImage ? &e->image : NULL);
  e->bytes = meshBytes(&e->mesh);
  SDL_LockMutex(m->lock);
  had = modelsFind(m, kind, param, colour, withImage);
  if (had == NULL && m->count == m->cap) {
    int cap = m->cap > 0 ? m->cap * 2 : 64;
    GroundModel **grown =
        (GroundModel **)realloc(m->list, sizeof(*grown) * (size_t)cap);
    if (grown != NULL) {
      m->list = grown;
      m->cap = cap;
    }
  }
  if (had == NULL && m->count < m->cap) {
    e->used = ++m->clock;
    m->list[m->count++] = e;
    m->bytes += e->bytes;
    had = e;
    e = NULL;
    modelsTrim(m, had);
  }
  SDL_UnlockMutex(m->lock);
  if (e != NULL) {
    scene3dMeshFree(&e->mesh);
    free(e);
  }
  return had;
}

/* Lets every kept model go. No job may be being built. */
static void modelsClear(GroundModels *m) {
  int i;
  SDL_LockMutex(m->lock);
  for (i = 0; i < m->count; i++) {
    scene3dMeshFree(&m->list[i]->mesh);
    free(m->list[i]);
  }
  m->count = 0;
  m->bytes = 0;
  SDL_UnlockMutex(m->lock);
}

/* Appends a copy of src to out, as the model builder appended it. */
static bool meshAppendCopy(Scene3dMesh *out, const Scene3dMesh *src) {
  uint32_t first = out->vertCount, i;
  if (src->vertCount == 0 && src->indexCount == 0) return true;
  if (!scene3dMeshReserve(out, src->vertCount, src->indexCount)) return false;
  if (src->vertCount > 0) {
    memcpy(out->verts + first, src->verts,
           sizeof(Scene3dVertex) * (size_t)src->vertCount);
  }
  for (i = 0; i < src->indexCount; i++) {
    out->indices[out->indexCount + i] = src->indices[i] + first;
  }
  out->vertCount += src->vertCount;
  out->indexCount += src->indexCount;
  return true;
}

/* Notes that the job wanted a model; for a form of a tree, all four of its
 * variant's, which are asked for together. */
static void jobWant(GroundJob *j, int kind, int param, const uint8_t *colour,
                    bool withImage) {
  static const int kTreeForm[4] = { SCENE3D_MODEL_TREE, SCENE3D_GLTF_TREE_FAR,
                                    SCENE3D_GLTF_TREE_FAR_TRUNK,
                                    SCENE3D_GLTF_TREE_TOP };
  int forms = 1, f, i;
  for (f = 0; f < 4; f++) {
    if (kind == kTreeForm[f]) forms = 4;
  }
  for (f = 0; f < forms; f++) {
    int k = forms == 4 ? kTreeForm[f] : kind;
    bool noted = false;
    for (i = 0; i < j->wantCount && !noted; i++) {
      const GroundWant *w = &j->want[i];
      noted = wantSame(k, param, colour, withImage, w->kind, w->param,
                       w->coloured, w->colour, w->withImage);
    }
    if (noted) continue;
    if (j->wantCount >= GROUND_WANTS_MAX) {
      j->wantMore = true;
      continue;
    }
    j->want[j->wantCount].kind = k;
    j->want[j->wantCount].param = param;
    j->want[j->wantCount].coloured = colour != NULL;
    if (colour != NULL) memcpy(j->want[j->wantCount].colour, colour, 4);
    j->want[j->wantCount].withImage = withImage;
    j->wantCount++;
  }
}

/* Appends a kept model to out, and gives its image. The caller holds the
 * models' lock. */
static int modelCopy(Scene3dMesh *out, const GroundModel *e, unsigned *image) {
  if (!meshAppendCopy(out, &e->mesh)) return MODEL_FAILED;
  if (image != NULL) *image = e->image;
  return e->ok ? MODEL_BUILT : MODEL_FAILED;
}

/* A model for the chunk being built from its build's model builder, which is
 * not NULL: called directly for a build with no kept models, and otherwise
 * the kept copy, made here when the build may call the model builder. */
static int callModel(Scene3dMesh *out, int kind, int param,
                     const uint8_t *colour, unsigned *image) {
  const GroundBuild *b = gBuild;
  GroundModels *m = b->models;
  bool withImage = image != NULL;
  GroundModel *e;
  int got = MODEL_WANTED;
  if (m == NULL) {
    return b->fn(b->ctx, out, kind, param, colour, image) ? MODEL_BUILT
                                                          : MODEL_FAILED;
  }
  /* Copied while the lock is held, since the caller's thread may let a kept
     model go once it is free. */
  SDL_LockMutex(m->lock);
  e = modelsFind(m, kind, param, colour, withImage);
  if (e != NULL) got = modelCopy(out, e, image);
  SDL_UnlockMutex(m->lock);
  if (e == NULL && b->fill) {
    e = modelsAdd(m, kind, param, colour, withImage);
    if (e != NULL) {
      SDL_LockMutex(m->lock);
      got = modelCopy(out, e, image);
      SDL_UnlockMutex(m->lock);
    }
  }
  if (e == NULL) {
    if (b->fill) {
      /* Kept nowhere, for want of memory: made for this build alone. */
      return b->fn(b->ctx, out, kind, param, colour, image) ? MODEL_BUILT
                                                            : MODEL_FAILED;
    }
    jobWant(b->job, kind, param, colour, withImage);
    return MODEL_WANTED;
  }
  return got;
}

/* Folds bytes into a running hash, eight at a time. */
static uint64_t hashBytes(uint64_t h, const void *bytes, size_t size) {
  const uint8_t *b = (const uint8_t *)bytes;
  while (size >= 8) {
    uint64_t w;
    memcpy(&w, b, 8);
    h ^= w * 0x87C37B91114253D5ull;
    h = ((h << 31) | (h >> 33)) * 0x4CF5AD432745937Full;
    b += 8;
    size -= 8;
  }
  if (size > 0) {
    uint64_t w = 0;
    memcpy(&w, b, size);
    h ^= w * 0x87C37B91114253D5ull;
    h = ((h << 31) | (h >> 33)) * 0x4CF5AD432745937Full;
  }
  return h;
}

uint64_t scene3dGroundMeshHash(const Scene3dMesh *mesh) {
  uint64_t h = 0x9E3779B97F4A7C15ull ^
               (((uint64_t)mesh->vertCount << 32) | mesh->indexCount);
  if (mesh->vertCount > 0) {
    h = hashBytes(h, mesh->verts,
                  sizeof(Scene3dVertex) * (size_t)mesh->vertCount);
  }
  if (mesh->indexCount > 0) {
    h = hashBytes(h, mesh->indices,
                  sizeof(uint32_t) * (size_t)mesh->indexCount);
  }
  h ^= h >> 33;
  h *= 0xFF51AFD7ED558CCDull;
  h ^= h >> 33;
  return h;
}

/* Lets go of what the builder's prepare function made for a build. */
static void builtUnprepare(Scene3dGroundBuilder *b, Scene3dGroundBuilt *out) {
  int i;
  if (out->meshPrepared != NULL && b->unprepare != NULL) {
    b->unprepare(b->prepareCtx, out->meshPrepared);
  }
  out->meshPrepared = NULL;
  for (i = 0; i < SCENE3D_GROUND_IMAGES_MAX; i++) {
    if (out->imagePrepared[i] != NULL && b->unprepare != NULL) {
      b->unprepare(b->prepareCtx, out->imagePrepared[i]);
    }
    out->imagePrepared[i] = NULL;
  }
}

/* Builds a job's chunk from its copies, on whichever thread. */
static void jobRun(Scene3dGroundBuilder *b, GroundJob *j) {
  Scene3dGroundBuilt *out = &j->out;
  int i;
  bool ok;
  j->wantCount = 0;
  j->wantMore = false;
  ok = buildChunk(&out->mesh, j->withImages ? &out->images : NULL, &j->om,
                  j->haveAtlas ? &j->atlas : NULL,
                  j->haveHeights ? j->heights : NULL, j->chunkX, j->chunkY,
                  j->style, &j->look, &j->build);
  if (!j->withImages) {
    out->images.count = 0;
    out->images.smokeCount = 0;
  }
  out->wanted = j->wantCount > 0 || j->wantMore;
  out->ok = ok && !out->wanted;
  if (!out->ok) return;
  out->meshHash = scene3dGroundMeshHash(&out->mesh);
  for (i = 0; i < out->images.count; i++) {
    out->imageHash[i] = scene3dGroundMeshHash(&out->images.mesh[i]);
  }
  if (b->prepare != NULL) {
    out->meshPrepared = b->prepare(b->prepareCtx, &out->mesh);
    for (i = 0; i < out->images.count; i++) {
      out->imagePrepared[i] = b->prepare(b->prepareCtx, &out->images.mesh[i]);
    }
  }
}

/* The waiting job started first, or NULL. The caller holds the lock. */
static GroundJob *nextWaiting(Scene3dGroundBuilder *b) {
  GroundJob *first = NULL;
  int i;
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    GroundJob *j = b->job[i];
    if (j != NULL && j->state == JOB_WAITING &&
        (first == NULL || (int)(j->order - first->order) < 0)) {
      first = j;
    }
  }
  return first;
}

static int SDLCALL builderThread(void *data) {
  const GroundRunner *r = (const GroundRunner *)data;
  Scene3dGroundBuilder *b = r->builder;
  /* The thread that draws comes first. */
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  SDL_LockMutex(b->lock);
  for (;;) {
    GroundJob *j = NULL;
    /* A thread past those the builder builds on now waits. */
    while (!b->quit &&
           (r->index >= b->active || (j = nextWaiting(b)) == NULL)) {
      SDL_WaitCondition(b->work, b->lock);
    }
    if (b->quit || j == NULL) break;
    j->state = JOB_BUILDING;
    SDL_UnlockMutex(b->lock);
    jobRun(b, j);
    SDL_LockMutex(b->lock);
    j->state = JOB_DONE;
    SDL_BroadcastCondition(b->done);
  }
  SDL_UnlockMutex(b->lock);
  return 0;
}

/* A free job for slot, or NULL where memory ran out. */
static GroundJob *jobNew(int slot) {
  GroundJob *j = (GroundJob *)calloc(1, sizeof(GroundJob));
  if (j == NULL) return NULL;
  j->out.slot = slot;
  scene3dMeshInit(&j->out.mesh);
  scene3dGroundImagesInit(&j->out.images);
  return j;
}

/* Lets go of a job no thread has, and of what it built. */
static void jobDestroy(Scene3dGroundBuilder *b, GroundJob *j) {
  if (j == NULL) return;
  builtUnprepare(b, &j->out);
  scene3dMeshFree(&j->out.mesh);
  scene3dGroundImagesFree(&j->out.images);
  free(j);
}

/* Starts the builder's threads up to threads, as far as they can be made. */
static void threadsMake(Scene3dGroundBuilder *b, int threads) {
  while (b->threads < threads) {
    GroundRunner *r = &b->runner[b->threads];
    r->builder = b;
    r->index = b->threads;
    b->thread[b->threads] =
        SDL_CreateThread(builderThread, "scene3d ground", r);
    if (b->thread[b->threads] == NULL) break;
    b->threads++;
  }
}

Scene3dGroundBuilder *scene3dGroundBuilderCreate(int threads) {
  Scene3dGroundBuilder *b =
      (Scene3dGroundBuilder *)calloc(1, sizeof(Scene3dGroundBuilder));
  int i;
  if (b == NULL) return NULL;
  for (i = 0; i < GROUND_JOBS; i++) {
    b->job[i] = jobNew(i);
    if (b->job[i] == NULL) {
      scene3dGroundBuilderDestroy(b);
      return NULL;
    }
  }
  b->jobs = GROUND_JOBS;
  b->lock = SDL_CreateMutex();
  b->models.lock = SDL_CreateMutex();
  b->models.most = GROUND_MODELS_BYTES_MAX;
  b->work = SDL_CreateCondition();
  b->done = SDL_CreateCondition();
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
  /* A web build with no threads builds on the caller's. */
  threads = 0;
#endif
  if (threads > SCENE3D_GROUND_THREADS_MAX) threads = SCENE3D_GROUND_THREADS_MAX;
  if (b->lock == NULL || b->models.lock == NULL || b->work == NULL ||
      b->done == NULL) {
    threads = 0;
  }
  /* Every thread made takes jobs from the start. */
  b->active = threads;
  threadsMake(b, threads);
  SDL_LockMutex(b->lock);
  b->madeWith = b->active = b->threads;
  SDL_UnlockMutex(b->lock);
  return b;
}

void scene3dGroundBuilderDestroy(Scene3dGroundBuilder *b) {
  int i;
  if (b == NULL) return;
  SDL_LockMutex(b->lock);
  b->quit = true;
  SDL_BroadcastCondition(b->work);
  SDL_UnlockMutex(b->lock);
  for (i = 0; i < b->threads; i++) SDL_WaitThread(b->thread[i], NULL);
  b->threads = 0;
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    jobDestroy(b, b->job[i]);
  }
  modelsClear(&b->models);
  free(b->models.list);
  SDL_DestroyCondition(b->work);
  SDL_DestroyCondition(b->done);
  SDL_DestroyMutex(b->models.lock);
  SDL_DestroyMutex(b->lock);
  free(b);
}

int scene3dGroundBuilderThreads(const Scene3dGroundBuilder *b) {
  return b != NULL ? b->active : 0;
}

/* The jobs a build may be started in with threads threads taking them. */
static int jobsFor(const Scene3dGroundBuilder *b, int threads) {
  if (threads <= b->madeWith) return GROUND_JOBS;
  return GROUND_JOBS + GROUND_JOBS_PER_THREAD * (threads - b->madeWith);
}

void scene3dGroundBuilderSetThreads(Scene3dGroundBuilder *b, int threads) {
  GroundJob *gone[GROUND_JOBS_MAX];
  GroundJob *made[GROUND_JOBS_MAX];
  int i, jobs, goneCount = 0;
  if (b == NULL || b->madeWith == 0) return;
  if (threads < b->madeWith) threads = b->madeWith;
  if (threads > SCENE3D_GROUND_THREADS_MAX) {
    threads = SCENE3D_GROUND_THREADS_MAX;
  }
  if (threads == b->active) return;
  threadsMake(b, threads);
  if (threads > b->threads) threads = b->threads;
  /* The jobs this many threads keep busy, made before the lock is taken; the
     list changes only on this thread, which may read it without the lock. A
     job still in hand from when there were more is kept as it is. */
  jobs = jobsFor(b, threads);
  for (i = b->jobs; i < jobs; i++) {
    made[i] = NULL;
    if (b->job[i] != NULL) continue;
    made[i] = jobNew(i);
    if (made[i] == NULL) {
      jobs = i;
      break;
    }
  }
  SDL_LockMutex(b->lock);
  for (i = b->jobs; i < jobs; i++) {
    if (made[i] != NULL) b->job[i] = made[i];
  }
  /* Those past the new number are let go now where they are free, and
     otherwise when they come back. */
  for (i = jobs; i < GROUND_JOBS_MAX; i++) {
    if (b->job[i] != NULL && b->job[i]->state == JOB_FREE) {
      gone[goneCount++] = b->job[i];
      b->job[i] = NULL;
    }
  }
  b->jobs = jobs;
  b->active = threads;
  SDL_BroadcastCondition(b->work);
  SDL_UnlockMutex(b->lock);
  for (i = 0; i < goneCount; i++) jobDestroy(b, gone[i]);
}

void scene3dGroundBuilderSetPrepare(Scene3dGroundBuilder *b,
                                    Scene3dGroundPrepareFn prepare,
                                    Scene3dGroundUnprepareFn unprepare,
                                    void *ctx) {
  if (b == NULL) return;
  b->prepare = prepare;
  b->unprepare = unprepare;
  b->prepareCtx = ctx;
}

/* Whether any job is in use, waiting, being built, done or taken. The caller
 * holds the lock. */
static bool anyJob(const Scene3dGroundBuilder *b) {
  int i;
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    if (b->job[i] != NULL && b->job[i]->state != JOB_FREE) return true;
  }
  return false;
}

/* Makes the kept models those of fn and ctx, letting the others go, where
 * no job is in use. False where they are another's and a job is. The caller
 * holds the lock. */
static bool modelsFor(Scene3dGroundBuilder *b, Scene3dGroundModelFn fn,
                      void *ctx) {
  if (b->models.fn == fn && b->models.ctx == ctx) return true;
  if (anyJob(b)) return false;
  modelsClear(&b->models);
  b->models.fn = fn;
  b->models.ctx = ctx;
  return true;
}

int scene3dGroundBuilderBusy(const Scene3dGroundBuilder *b) {
  int i, n = 0;
  if (b == NULL) return 0;
  SDL_LockMutex(b->lock);
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    if (b->job[i] != NULL && (b->job[i]->state == JOB_WAITING ||
                              b->job[i]->state == JOB_BUILDING)) {
      n++;
    }
  }
  SDL_UnlockMutex(b->lock);
  return n;
}

bool scene3dGroundBuilderStart(Scene3dGroundBuilder *b,
                               Scene3dGroundSeen *seen, const OverviewMap *om,
                               const Scene3dAtlas *atlas,
                               const uint8_t *heights, int chunkX, int chunkY,
                               Scene3dGroundStyle style, bool images) {
  GroundJob *j = NULL;
  GroundBuild build;
  int i;
  if (b == NULL || om == NULL || chunkX < 0 ||
      chunkX >= SCENE3D_CHUNKS_ACROSS || chunkY < 0 ||
      chunkY >= SCENE3D_CHUNKS_ACROSS) {
    return false;
  }
  buildOf(seen, &build);
  SDL_LockMutex(b->lock);
  if (build.fn == NULL || modelsFor(b, build.fn, build.ctx)) {
    for (i = 0; i < b->jobs && j == NULL; i++) {
      if (b->job[i]->state == JOB_FREE) j = b->job[i];
    }
  }
  /* Taken while it is filled in: no thread builds it yet. */
  if (j != NULL) j->state = JOB_TAKEN;
  SDL_UnlockMutex(b->lock);
  if (j == NULL) return false;

  /* What the record is told, and this thread, as a build on this thread
     tells them. */
  scene3dGroundSeenSetStyle(seen, styleBuilt(atlas, style));
  gLastTiles = styleBuilt(atlas, style) == SCENE3D_GROUND_STYLE_TILES;

  j->chunkX = chunkX;
  j->chunkY = chunkY;
  memcpy(&j->om, om, sizeof(j->om));
  j->haveHeights = heights != NULL;
  if (heights != NULL) memcpy(j->heights, heights, sizeof(j->heights));
  j->haveAtlas = atlas != NULL;
  if (atlas != NULL) j->atlas = *atlas;
  j->style = style;
  j->withImages = images;
  lookOf(seen, &j->look);
  j->colours = *j->look.colours;
  j->look.colours = &j->colours;
  j->palette = *j->look.palette;
  j->look.palette = &j->palette;
  j->layout = *j->look.layout;
  j->look.layout = &j->layout;
  j->cover = *j->look.cover;
  j->look.cover = &j->cover;
  if (j->look.pieces != NULL) {
    j->pieces = *j->look.pieces;
    j->look.pieces = &j->pieces;
  }
  j->build = build;
  if (build.itemColourCount > 0) {
    memcpy(j->items, build.itemColour,
           sizeof(j->items[0]) * (size_t)build.itemColourCount);
  }
  j->build.itemColour = j->items;
  if (build.floodCount > 0) {
    memcpy(j->flood, build.flood,
           sizeof(j->flood[0]) * (size_t)build.floodCount);
  }
  j->build.flood = (const uint8_t (*)[2])j->flood;
  if (build.freshCount > 0) {
    memcpy(j->fresh, build.fresh,
           sizeof(j->fresh[0]) * (size_t)build.freshCount);
  }
  j->build.fresh = (const uint8_t (*)[2])j->fresh;
  if (build.floodWas != NULL && build.floodCount > 0) {
    memcpy(j->floodWas, build.floodWas, (size_t)build.floodCount);
    j->build.floodWas = j->floodWas;
  } else {
    j->build.floodWas = NULL;
  }
  j->build.models = build.fn != NULL ? &b->models : NULL;
  j->build.fill = b->threads == 0;
  j->build.job = j;
  j->out.chunkX = chunkX;
  j->out.chunkY = chunkY;
  j->out.ok = false;
  j->out.wanted = false;

  if (b->threads == 0) {
    /* No thread to build it: built here and now. */
    jobRun(b, j);
    SDL_LockMutex(b->lock);
    j->order = ++b->order;
    j->state = JOB_DONE;
    SDL_UnlockMutex(b->lock);
    return true;
  }
  SDL_LockMutex(b->lock);
  j->order = ++b->order;
  j->state = JOB_WAITING;
  /* With threads that take no jobs now, one of those could be the one woken
     and go back to waiting: then all are woken. */
  if (b->threads > b->active) {
    SDL_BroadcastCondition(b->work);
  } else {
    SDL_SignalCondition(b->work);
  }
  SDL_UnlockMutex(b->lock);
  return true;
}

Scene3dGroundBuilt *scene3dGroundBuilderTake(Scene3dGroundBuilder *b) {
  GroundJob *j = NULL;
  int i;
  if (b == NULL) return NULL;
  SDL_LockMutex(b->lock);
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    GroundJob *k = b->job[i];
    if (k != NULL && k->state == JOB_DONE &&
        (j == NULL || (int)(k->order - j->order) < 0)) {
      j = k;
    }
  }
  if (j != NULL) j->state = JOB_TAKEN;
  SDL_UnlockMutex(b->lock);
  if (j == NULL) return NULL;
  /* The models it wanted are made now, on the caller's thread, for when it
     is built again. */
  for (i = 0; i < j->wantCount; i++) {
    const GroundWant *w = &j->want[i];
    GroundModel *had;
    SDL_LockMutex(b->models.lock);
    had = modelsFind(&b->models, w->kind, w->param,
                     w->coloured ? w->colour : NULL, w->withImage);
    SDL_UnlockMutex(b->models.lock);
    if (had == NULL) {
      modelsAdd(&b->models, w->kind, w->param,
                w->coloured ? w->colour : NULL, w->withImage);
    }
  }
  j->wantCount = 0;
  return &j->out;
}

void scene3dGroundBuilderGive(Scene3dGroundBuilder *b,
                              Scene3dGroundBuilt *built) {
  GroundJob *j;
  if (b == NULL || built == NULL || built->slot < 0 ||
      built->slot >= GROUND_JOBS_MAX || b->job[built->slot] == NULL) {
    return;
  }
  j = b->job[built->slot];
  builtUnprepare(b, &j->out);
  SDL_LockMutex(b->lock);
  j->state = JOB_FREE;
  /* One past the jobs in use now, kept from when there were more, goes. */
  if (built->slot >= b->jobs) {
    b->job[built->slot] = NULL;
  } else {
    j = NULL;
  }
  SDL_UnlockMutex(b->lock);
  jobDestroy(b, j);
}

int scene3dGroundBuilderModels(Scene3dGroundBuilder *b, size_t *bytes) {
  int i, count;
  size_t sum = 0;
  if (b == NULL) {
    if (bytes != NULL) *bytes = 0;
    return 0;
  }
  SDL_LockMutex(b->models.lock);
  count = b->models.count;
  for (i = 0; i < count; i++) {
    sum += b->models.list[i]->bytes;
  }
  SDL_UnlockMutex(b->models.lock);
  if (bytes != NULL) *bytes = sum;
  return count;
}

void scene3dGroundBuilderForget(Scene3dGroundBuilder *b) {
  int i;
  bool building;
  if (b == NULL) return;
  SDL_LockMutex(b->lock);
  do {
    building = false;
    for (i = 0; i < GROUND_JOBS_MAX; i++) {
      if (b->job[i] == NULL) continue;
      if (b->job[i]->state == JOB_WAITING) b->job[i]->state = JOB_FREE;
      if (b->job[i]->state == JOB_BUILDING) building = true;
    }
    if (building) SDL_WaitCondition(b->done, b->lock);
  } while (building);
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    if (b->job[i] != NULL && b->job[i]->state == JOB_DONE) {
      builtUnprepare(b, &b->job[i]->out);
      b->job[i]->state = JOB_FREE;
    }
  }
  /* What each free job's meshes grew to for the chunks it built is let go,
     to grow again only as far as the chunks built from now on need, and a
     free job past those in use now goes. A job taken and not given back is
     the caller's. */
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    if (b->job[i] != NULL && b->job[i]->state == JOB_FREE) {
      scene3dMeshFree(&b->job[i]->out.mesh);
      scene3dGroundImagesFree(&b->job[i]->out.images);
      if (i >= b->jobs) {
        free(b->job[i]);
        b->job[i] = NULL;
      }
    }
  }
  /* A job taken and not given back holds models of its own. */
  if (!anyJob(b)) {
    modelsClear(&b->models);
    b->models.fn = NULL;
    b->models.ctx = NULL;
  }
  SDL_UnlockMutex(b->lock);
}

size_t scene3dGroundBuilderBuildBytes(Scene3dGroundBuilder *b) {
  size_t sum = 0;
  int i, k;
  if (b == NULL) return 0;
  SDL_LockMutex(b->lock);
  for (i = 0; i < GROUND_JOBS_MAX; i++) {
    const Scene3dGroundBuilt *out;
    if (b->job[i] == NULL || b->job[i]->state == JOB_WAITING ||
        b->job[i]->state == JOB_BUILDING) {
      continue;
    }
    out = &b->job[i]->out;
    sum += sizeof(Scene3dVertex) * (size_t)out->mesh.vertCap +
           sizeof(uint32_t) * (size_t)out->mesh.indexCap;
    for (k = 0; k < SCENE3D_GROUND_IMAGES_MAX; k++) {
      sum += sizeof(Scene3dVertex) * (size_t)out->images.mesh[k].vertCap +
             sizeof(uint32_t) * (size_t)out->images.mesh[k].indexCap;
    }
  }
  SDL_UnlockMutex(b->lock);
  return sum;
}

void scene3dGroundBuilderSetModelBytes(Scene3dGroundBuilder *b, size_t most) {
  if (b == NULL) return;
  SDL_LockMutex(b->models.lock);
  b->models.most = most > 0 ? most : GROUND_MODELS_BYTES_MAX;
  modelsTrim(&b->models, NULL);
  SDL_UnlockMutex(b->models.lock);
}

bool scene3dGroundBuilderBuildNow(Scene3dGroundBuilder *b,
                                  Scene3dGroundSeen *seen, Scene3dMesh *out,
                                  Scene3dGroundImages *images,
                                  const OverviewMap *om,
                                  const Scene3dAtlas *atlas,
                                  const uint8_t *heights, int chunkX,
                                  int chunkY, Scene3dGroundStyle style) {
  GroundLook look;
  GroundBuild build;
  bool kept = false;
  if (b == NULL) {
    return scene3dGroundBuildChunkImages(seen, out, images, om, atlas, heights,
                                         chunkX, chunkY, style);
  }
  scene3dGroundSeenSetStyle(seen, styleBuilt(atlas, style));
  gLastTiles = styleBuilt(atlas, style) == SCENE3D_GROUND_STYLE_TILES;
  lookOf(seen, &look);
  buildOf(seen, &build);
  if (build.fn != NULL) {
    SDL_LockMutex(b->lock);
    kept = modelsFor(b, build.fn, build.ctx);
    SDL_UnlockMutex(b->lock);
  }
  /* With the kept models, making any they lack; or with the model builder
     itself where they are another's. */
  build.models = kept ? &b->models : NULL;
  build.fill = true;
  return buildChunk(out, images, om, atlas, heights, chunkX, chunkY, style,
                    &look, &build);
}

/* ---- the built-in buildings as pieces ---- */

bool scene3dGroundCapturePiece(Scene3dMesh *out, const OverviewMap *om,
                               const uint8_t *heights,
                               const Scene3dGroundCapture *want) {
  Scene3dMesh built;
  GroundLook look;
  GroundBuild build;
  bool ok, lies;
  float across;
  uint32_t i;

  if (out == NULL) return false;
  scene3dMeshClear(out);
  if (om == NULL || want == NULL || !inMap(want->mx, want->my) ||
      want->piece < 0 || want->piece >= SCENE3D_PIECES) {
    return false;
  }
  scene3dMeshInit(&built);
  memset(&look, 0, sizeof(look));
  look.colours = &kBuiltIn;
  look.palette = &kScene3dPaletteBuiltIn;
  look.layout = &kScene3dBuildingsBuiltIn;
  look.cover = &kScene3dCoverBuiltIn;
  look.trees = SCENE3D_TREES_OWN;
  look.treeSlots = SCENE3D_TREE_VARIANTS;
  look.pieces = NULL;
  look.surfaces = 0;
  look.miniature = true;
  look.detail = true;
  look.dims = true;
  memset(&build, 0, sizeof(build));
  gCapture = want;
  gCaptureHit = false;
  gCaptureStart = gCaptureEnd = 0;
  ok = buildChunk(&built, NULL, om, NULL, heights,
                  want->mx / SCENE3D_CHUNK_SQUARES,
                  want->my / SCENE3D_CHUNK_SQUARES,
                  SCENE3D_GROUND_STYLE_PAINTED, &look, &build);
  gCapture = NULL;
  ok = ok && gCaptureHit;
  if (gCaptureEnd < gCaptureStart) gCaptureEnd = gCaptureStart;
  lies = scene3dPieceLies(want->piece);
  across = gCaptureZ1 - gCaptureZ0;
  if (ok) {
    float baseY = heights != NULL
                      ? (float)SCENE3D_HEIGHT_AT(heights, want->mx, want->my) *
                            SCENE3D_HEIGHT_STEP
                      : 0.0f;
    uint32_t count = gCaptureEnd - gCaptureStart;
    ok = scene3dMeshReserve(out, count, built.indexCount);
    for (i = 0; ok && i < count; i++) {
      Scene3dVertex v = built.verts[gCaptureStart + i];
      float tx = v.pos[0] - (float)want->mx, tz = v.pos[2] - (float)want->my;
      float tnx = v.normal[0], tnz = v.normal[2];
      float x, z, nx, nz, y = v.pos[1];
      /* Back from the turn addPieceNow gives it. */
      switch (gCaptureTurn) {
        case 0:
          x = tx; z = tz; nx = tnx; nz = tnz;
          break;
        case 1:
          x = tz; z = 1.0f - tx; nx = tnz; nz = -tnx;
          break;
        case 2:
          x = 1.0f - tx; z = 1.0f - tz; nx = -tnx; nz = -tnz;
          break;
        default:
          x = 1.0f - tz; z = tx; nx = -tnz; nz = tnx;
          break;
      }
      if (gCaptureZ0 != 0.0f || gCaptureZ1 != 1.0f) {
        /* Out of the strip it was squeezed into. */
        float ny = v.normal[1];
        float len = sqrtf(nx * nx + ny * ny + nz * nz), now;
        z = across != 0.0f ? (z - gCaptureZ0) / across : z;
        nz *= across;
        now = sqrtf(nx * nx + ny * ny + nz * nz);
        if (now > 0.0f) {
          nx *= len / now;
          v.normal[1] = ny * len / now;
          nz *= len / now;
        }
      }
      if (!lies) {
        y -= baseY;
        /* Its foot, at the lowest ground, is its footing. */
        if (fabsf(y) < 1e-5f) y = -1.0f;
      }
      /* One that lies is over level ground at 0: scene3dGroundCapturePiece
         is for flat maps. */
      v.pos[0] = x;
      v.pos[1] = y;
      v.pos[2] = z;
      v.normal[0] = nx;
      v.normal[2] = nz;
      out->verts[out->vertCount++] = v;
    }
    for (i = 0; ok && i + 2 < built.indexCount; i += 3) {
      uint32_t a = built.indices[i], b = built.indices[i + 1],
               c = built.indices[i + 2];
      if (a < gCaptureStart || a >= gCaptureEnd || b < gCaptureStart ||
          b >= gCaptureEnd || c < gCaptureStart || c >= gCaptureEnd) {
        continue;
      }
      out->indices[out->indexCount++] = a - gCaptureStart;
      out->indices[out->indexCount++] = b - gCaptureStart;
      out->indices[out->indexCount++] = c - gCaptureStart;
    }
  }
  scene3dMeshFree(&built);
  if (!ok) scene3dMeshClear(out);
  return ok;
}

/* ---- the built-in ground cover as pieces ---- */

void scene3dGroundCoverColours(int kind, uint8_t out[3][3]) {
  static const uint8_t kNoTint[4] = { 255, 255, 255, 255 };
  const Scene3dGroundColours *wasColours = gColours;
  const Scene3dPalette *wasPalette = gPalette;
  uint8_t low[4], tip[4], inner[4];
  gColours = &kBuiltIn;
  gPalette = &kScene3dPaletteBuiltIn;
  coverColours(kind, 0.5f, 0.5f, 1.0f, kNoTint, low, tip, inner);
  gColours = wasColours;
  gPalette = wasPalette;
  memcpy(out[0], low, 3);
  memcpy(out[1], tip, 3);
  memcpy(out[2], inner, 3);
}

bool scene3dGroundCaptureCover(Scene3dMesh *out, int kind, int variant,
                               const uint8_t colours[3][3]) {
  static const uint8_t kNoTint[4] = { 255, 255, 255, 255 };
  const Scene3dGroundColours *wasColours = gColours;
  const Scene3dPalette *wasPalette = gPalette;
  const Scene3dCover *wasCover = gCover;
  bool wasMiniature = gMiniature;
  uint8_t low[4], tip[4], inner[4];
  int mx = 40 + variant * 13, my = 60 + variant * 7;
  float turn;
  bool ok;
  uint32_t i;

  if (out == NULL) return false;
  scene3dMeshClear(out);
  if (kind < 0 || kind >= SCENE3D_COVERS || colours == NULL) return false;
  memcpy(low, colours[0], 3);
  memcpy(tip, colours[1], 3);
  memcpy(inner, colours[2], 3);
  low[3] = tip[3] = inner[3] = 255;
  gColours = &kBuiltIn;
  gPalette = &kScene3dPaletteBuiltIn;
  gCover = &kScene3dCoverBuiltIn;
  gMiniature = true;
  gCoverCapture = colours;
  /* Facing the way a piece is put at no turn: a clump's own turn is its
     hash's, as it is where it is put. */
  turn = 0.0f;
  ok = coverBuild(out, kind, mx, my, 0.0f, 0.0f, 0.0f, turn, 1.0f,
                  2141u + (uint32_t)variant * 7u, low, tip, inner, kNoTint);
  gCoverCapture = NULL;
  gColours = wasColours;
  gPalette = wasPalette;
  gCover = wasCover;
  gMiniature = wasMiniature;
  for (i = 0; ok && i < out->vertCount; i++) {
    Scene3dVertex *v = &out->verts[i];
    bool sways = SCENE3D_VERTEX_NAMED(v) && v->tag[1] >= U_TUFT_SWAY;
    float len = sqrtf(v->normal[0] * v->normal[0] +
                      v->normal[1] * v->normal[1] +
                      v->normal[2] * v->normal[2]);
    int k;
    v->uv[0] = v->uv[1] = SCENE3D_UV_NONE;
    if (len < 1e-12f) {
      v->normal[0] = v->normal[2] = 0.0f;
      v->normal[1] = len = 1.0f;
    }
    for (k = 0; k < 3; k++) v->normal[k] /= len;
    if (sways) {
      /* The tuft material, which sways where it is put. */
      v->tag[0] = SCENE3D_MATERIAL_TUFT;
      v->tag[1] = 0.0f;
    } else {
      /* Plain, which stands still. */
      v->tag[0] = SCENE3D_TAG_NONE;
      v->tag[1] = 0.0f;
    }
  }
  if (!ok) scene3dMeshClear(out);
  return ok;
}
