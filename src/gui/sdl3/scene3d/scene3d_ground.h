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
 *Filename:      scene3d_ground.h
 *Purpose:
 *  Turns the map memory into triangle meshes, one for each
 *  16x16-square chunk of the 256x256 map. Vertices are in
 *  world space, so a chunk is drawn with no model matrix.
 *
 *  Heights. Every builder takes `heights`, the sim's height
 *  layer: one byte for each square at heights[mx * 256 + my],
 *  the same order as OverviewMap.tile[mx][my], or NULL for a
 *  flat map. SCENE3D_HEIGHT_AT reads one. One height unit is
 *  SCENE3D_HEIGHT_STEP of a square, eight to a wall.
 *
 *  Painted ground is one continuous surface. A square's own
 *  height is the surface at its middle, and between four
 *  middles the surface is their blend, so a gentle change is
 *  a slope. Two squares side by side that differ by more
 *  than SCENE3D_CLIFF_STEP units, or of which one is water,
 *  each keep their level, and the change between them is a
 *  short steep band: rock for a cliff, a bank for a shore.
 *  The band follows the line where the two sides weigh the
 *  same, which cuts across corners, so a diagonal run of
 *  steps is one slanted cliff and a river bend is round. A
 *  square with a road, a wall, a pillbox or a base outweighs
 *  its neighbours and stays square. The ground is darkened
 *  below a cliff and beside a wall. scene3dGroundHeightAt
 *  is this surface. Ground drawn from a tile sheet keeps
 *  square corners (scene3dGroundCornerHeights) with a face
 *  between two levels.
 *
 *  Remembered ground. A square that is not live, or is
 *  hidden, has its vertex colours multiplied by
 *  SCENE3D_REMEMBERED_RGB, so the drawer dims it by doing
 *  nothing at all. On painted ground the one fades into the
 *  other over four squares either side of the line between
 *  them, and what stands on a square fades with the ground
 *  under it, so the live block has no outline even from
 *  straight above. A view whose drawer colours remembered
 *  ground itself, so that it can brighten and dim over time
 *  (scene3dGroundSeenSetLitByDrawer), has its chunks built
 *  all live and does the same in its shader.
 *
 *  Models with images. The pillboxes, bases, empty boats,
 *  mines and trees a chunk stands on its squares are built
 *  into its mesh, which is drawn with the tile sheet or with
 *  no texture. A model builder (scene3dGroundSeenSetModels)
 *  may give such a model an image of its own; a chunk built
 *  with scene3dGroundBuildChunkImages puts those models in a
 *  mesh for each image beside its own, placed, coloured and
 *  dimmed as they would have been in it, so that the drawer
 *  draws each with its image in one draw however many
 *  models it holds.
 *********************************************************/

#ifndef SCENE3D_GROUND_H
#define SCENE3D_GROUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "overview_types.h"
#include "scene3d_pieces.h"
#include "scene3d_settle.h"
#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCENE3D_CHUNK_SQUARES  16  /* squares along a chunk's side */
#define SCENE3D_CHUNKS_ACROSS  16  /* chunks along the map's side */
#define SCENE3D_CHUNK_COUNT    (SCENE3D_CHUNKS_ACROSS * SCENE3D_CHUNKS_ACROSS)
/* A chunk's place in a dirty list or a table of built meshes. */
#define SCENE3D_CHUNK_INDEX(chunkX, chunkY) \
  ((chunkY) * SCENE3D_CHUNKS_ACROSS + (chunkX))

#define SCENE3D_HEIGHT_STEP      0.125f   /* world units to one height unit */
#define SCENE3D_CLIFF_STEP       6        /* a bigger difference is a cliff */
/* The height units of square (mx, my) in a height layer. */
#define SCENE3D_HEIGHT_AT(heights, mx, my) \
  ((heights)[(mx) * MAP_ARRAY_SIZE + (my)])
#define SCENE3D_RIVER_LEVEL      (-0.10f) /* river and boat squares */
#define SCENE3D_SEA_LEVEL        (-0.10f) /* deep sea squares: one sheet of
                                             water with the river */
#define SCENE3D_RIVER_DEPTH      0.20f    /* painted water's bed, below its
                                             surface, away from any land */
#define SCENE3D_SEA_DEPTH        0.27f
#define SCENE3D_SEA_TILE_DEPTH   0.55f    /* the deep sea's, with WaterTile
                                             On: well under a river's */
#define SCENE3D_HALF_WALL_HEIGHT 0.45f    /* a half building's stumps, give
                                             or take 0.2 */

/* What multiplies the colour of a remembered square, out of 255. Slightly
 * blue so that remembered ground looks hazy and not just dark. */
#define SCENE3D_REMEMBERED_R 150
#define SCENE3D_REMEMBERED_G 158
#define SCENE3D_REMEMBERED_B 176
/* How much of its colour remembered ground loses as well, 0 (none) to 1
 * (grey), so that it reads as known and not as seen. Painted ground only:
 * ground that wears a tile sheet is dimmed and keeps the sheet's colours. */
#define SCENE3D_REMEMBERED_GREY 0.72f

/* The colours painted ground and what stands on it are built in, as R, G, B.
 * scene3dGroundColoursBuiltIn gives the built-in set; a view gives its record
 * another (scene3dGroundSeenSetColours) to draw a skin's world. Some colours
 * follow others: the tufts on grass go with grass, the reeds in a swamp with
 * swamp, the stones at a cliff's foot with rock, the ground under a forest's
 * roof with the forest floor, what stands on a roof with the roof and the
 * blocks of rubble with the wall, each changed as its leader is changed from
 * the built-in. */
typedef struct Scene3dGroundColours {
  uint8_t grass[3];
  uint8_t swamp[3];
  uint8_t rubble[3];
  uint8_t crater[3];      /* the ground of a crater square */
  uint8_t craterFloor[3];
  uint8_t craterRim[3];
  uint8_t road[3];        /* asphalt, on roads and bridges */
  uint8_t roadLines[3];
  uint8_t paving[3];
  uint8_t kerb[3];
  uint8_t basePad[3];
  uint8_t forestFloor[3];
  uint8_t forestShade[3]; /* the shade under a forest's roof of crowns */
  uint8_t rock[3];        /* a cliff's face */
  uint8_t rockFoot[3];
  uint8_t earth[3];       /* a step between two levels too low for rock */
  uint8_t river[3];
  uint8_t deepSea[3];
  uint8_t shore[3];       /* the sand along a shore */
  uint8_t riverBed[3];
  uint8_t seaBed[3];
  /* The 2D deep sea tile's dots, laid on deep sea as small bumps where the
   * tile has them. None where it is the same as deepSea, which is how it is
   * built in and wherever a skin does not give it. */
  uint8_t seaDots[3];
  uint8_t wall[3];
  uint8_t wallFoot[3];
  uint8_t wallTop[3];
  uint8_t roof[3];
  uint8_t halfWall[3];
  uint8_t halfWallTop[3];
  uint8_t bridgeEdge[3];
  uint8_t bridgeRail[3];
  uint8_t bridgePier[3];
  uint8_t unseen[3];      /* the dark face over ground never seen */
  /* What multiplies the colour of remembered ground, in place of
   * SCENE3D_REMEMBERED_R, _G and _B. It also loses SCENE3D_REMEMBERED_GREY of
   * its colour, except where every channel of this is 255. */
  uint8_t remembered[3];
  /* Not a colour: 1 to lay a road as the 2D tiles do (RoadTile On), with
   * asphalt to every edge of its square, no centre line of its own (the
   * image carries it) and a raised kerb along every side that is not more
   * road. 0, as built in: asphalt only towards the road's neighbours. */
  uint8_t roadTile;
  /* Not a colour: 1 for a bridge's rail as the 2D tile draws it
   * (BridgePosts On): a row of grey posts with black middles standing
   * from the square's edge, and the deck asphalt from two pixels in. 0, as
   * built in: a kerb and a long rail. */
  uint8_t bridgePosts;
  /* Not a colour: 1 for a crater among land as the 2D tile draws it
   * (CraterTile On): a square pit, the land level to its square's edge and
   * the crater's side falling inside the crater's own square to a flat bed.
   * 0, as built in: a round dish whose side spreads onto the land. */
  uint8_t craterTile;
  /* Not a colour: 1 for water as the 2D tiles draw it (WaterTile On): the
   * land keeps its height, colour and image to its square's edge; in a
   * water square the bed and the bank are the bed colour alone and the
   * bank's foot is square (as CraterTile's); the deep sea's bed lies
   * SCENE3D_SEA_TILE_DEPTH down; and a river square wears the skin's river
   * piece for its 2D tile where it gives one. 0, as built in. */
  uint8_t waterTile;
  /* Not a colour: 1 to lay a building piece's image on the faces it marks
   * as brick by where they lie in the world (WallBricks On, see
   * SCENE3D_PIECE_BRICK_U), so the bricks run on across pieces and round
   * corners. 0, as built in: each face as the piece gives it. */
  uint8_t wallBricks;
  /* Not colours: how far under the water's surface the deep sea's dots
   * lie, in hundredths of a square, each at its own depth from the shallow
   * to the deep (SeaDotsShallow, SeaDotsDeep). Both 0, as built in: at the
   * surface. */
  uint8_t seaDotsShallow;
  uint8_t seaDotsDeep;
  /* 1: the dots are painted flat into the deep sea's surface, lit as its
   * water is (SeaDotsFlat). 0, as built in. */
  uint8_t seaDotsFlat;
  /* Not a colour: 1 where a skin gives a river's bed a pattern of dirt
   * (RiverBedDark): with WaterTile On the bed and its bank carry
   * SCENE3D_BED_DIRT in tag[1], less how much of the place is the deep
   * sea's, which the drawer reads. 0, as built in. */
  uint8_t riverDirt;
  /* Not a colour: 1 where what lies under the deep sea darkens with depth
   * (WaterAbsorption): ground under the deep sea that carries nothing else
   * carries SCENE3D_BED_SEA in tag[1], less how much of it is the deep
   * sea's, and so do the dots under it. 0 in the built-in colours; the
   * built-in look sets it (scene3dLookBuiltIn). */
  uint8_t seaBedMark;
  /* Not a colour: 1 for a shore as the 2D tiles draw it (ShoreTile On):
   * land beside water keeps its height to its square's edge and the bank
   * falls inside the water's square, a water corner with land on both
   * sides rounded as the 2D river tile rounds it. WaterTile On does this
   * too, with its own square bank foot. 0, as built in: land and water
   * blend across the shore. */
  uint8_t shoreTile;
  /* Unused, 0: the bytes before the numbers below are named, so that two
   * sets of colours compare by their bytes (scene3dLookSame). */
  uint8_t spare[2];
  /* Not colours: how far under its surface painted water's bed lies, in
   * squares, the deep sea's (SeaBedDepth) and a river's (RiverBedDepth);
   * and how far the deep sea's surface lies below a river's (SeaDrop). Each
   * 0, as built in: SCENE3D_SEA_TILE_DEPTH or SCENE3D_SEA_DEPTH,
   * SCENE3D_RIVER_DEPTH, and no drop. */
  float seaBedDepth;
  float riverBedDepth;
  float seaDrop;
  /* Not a colour: with WaterTile On, how far from the land a river's bank
   * runs down before its bed is at its full depth, in squares
   * (BankSlope): shallow by the bank, deepest in the channel's middle.
   * 0, as built in: the bank's foot is square, CRATER_TILE_WALL out. */
  float riverBankSlope;
} Scene3dGroundColours;

void scene3dGroundColoursBuiltIn(Scene3dGroundColours *out);

/* The surfaces of painted ground a skin may give an image for, each from its
 * file 3d/ground_<name>.png or .jpg (scene3dGroundSurfaceName). The first
 * SCENE3D_SURFACE_BLENDS are the ground of a square that runs into its
 * neighbours' (grass into swamp, rubble, forest floor, a crater's ground or a
 * shore's sand), and their images blend as the colours do, between the
 * squares' middles. The rest meet what is beside them at a hard edge, as
 * their colours do. A chunk built for images (scene3dGroundSeenSetSurfaces)
 * marks each vertex of these surfaces in its texture coordinates (Ground
 * images in scene3d_types.h): those whose surface has an image, and for the
 * blending surfaces those of a square any of whose nine squares has one. */
typedef enum Scene3dGroundSurface {
  SCENE3D_SURFACE_GRASS = 0,  /* grass, and the verge of a road */
  SCENE3D_SURFACE_SWAMP,
  SCENE3D_SURFACE_RUBBLE,     /* the ground of a rubble square */
  SCENE3D_SURFACE_CRATER,     /* a crater and the ground round it */
  SCENE3D_SURFACE_FOREST_FLOOR,
  SCENE3D_SURFACE_SHORE,      /* sand along a shore and the bed under water */
  SCENE3D_SURFACE_ROCK,       /* ground too steep to be anything but rock */
  SCENE3D_SURFACE_ROAD,       /* a road's asphalt */
  SCENE3D_SURFACE_PAVING,     /* a paved field */
  SCENE3D_SURFACE_KERB,       /* a paved field's kerb */
  SCENE3D_SURFACE_BASE_PAD,
  SCENE3D_SURFACE_WALL,       /* a building's walls, foot course and all */
  SCENE3D_SURFACE_WALL_TOP,   /* the cap of a wall and a roof's parapet */
  SCENE3D_SURFACE_ROOF,
  SCENE3D_SURFACE_HALF_WALL,  /* the sides of a half building's stumps */
  SCENE3D_SURFACE_HALF_WALL_TOP,
  SCENE3D_SURFACE_BRIDGE_DECK, /* a bridge's top, asphalt and kerbs */
  SCENE3D_SURFACE_BRIDGE_RAIL,
  SCENE3D_SURFACE_BRIDGE_PIER, /* its piers and its slab's sides and under */
  SCENE3D_SURFACE_ROAD_SOLID,  /* a road's asphalt where the 2D view draws
                                  it as one block with no centre line: a
                                  square in a two by two block of road, or
                                  a square of road by itself. A skin with
                                  no image for it draws the road's there */
  SCENE3D_SURFACE_COUNT
} Scene3dGroundSurface;
#define SCENE3D_SURFACE_BLENDS 6

/* A surface's name: "grass", "forest_floor", "bridge_rail" and so on, its
 * file's name without "ground_" and the extension. NULL for no surface. */
const char *scene3dGroundSurfaceName(int surface);

/* How many squares one copy of a surface's image covers, each way, unless a
 * skin says otherwise: 2 for the blending surfaces and rock, so that the
 * image does not repeat with the map's squares, whose edges it would draw;
 * 1 for roads, paving, kerbs, a base's pad, walls, roofs and a bridge, which
 * are built square by square and a storey tall; and 0.5 for a half
 * building, whose stumps are half a square across. 0 for no surface. */
float scene3dGroundSurfaceRepeat(int surface);

/* What a tilenum index is built as. */
typedef enum Scene3dGroundKind {
  SCENE3D_GROUND_UNSEEN = 0, /* no geometry */
  SCENE3D_GROUND_GRASS,      /* flat quad; also any index not listed below */
  SCENE3D_GROUND_SWAMP,      /* flat quad */
  SCENE3D_GROUND_ROAD,       /* flat quad */
  SCENE3D_GROUND_BRIDGE,     /* road over water: a deck over river (painted)
                                or a flat quad at ground level (tiles) */
  SCENE3D_GROUND_CRATER,     /* dished patch */
  SCENE3D_GROUND_RUBBLE,     /* flat ground strewn with small blocks */
  SCENE3D_GROUND_FOREST,     /* flat quad and two or three trees, or crowns
                                alone (scene3dGroundForestIsRoofed) */
  SCENE3D_GROUND_RIVER,      /* water at SCENE3D_RIVER_LEVEL, banked */
  SCENE3D_GROUND_DEEP_SEA,   /* darker water at SCENE3D_SEA_LEVEL */
  SCENE3D_GROUND_BOAT,       /* river quad and a moored boat */
  SCENE3D_GROUND_BUILDING,   /* brick box SCENE3D_WALL_HEIGHT tall */
  SCENE3D_GROUND_HALF_BUILDING, /* four broken stumps of wall */
  SCENE3D_GROUND_PILL,       /* grass quad and a pillbox, where nothing is
                                known of the ground under it
                                (scene3dGroundTileBeneath) */
  SCENE3D_GROUND_BASE        /* the base tile as a quad and a base */
} Scene3dGroundKind;

Scene3dGroundKind scene3dGroundKindOfTile(uint8_t tile);
/* With a skin's SeaDrop: whether a boat on square (mx, my) lies on the
 * deep sea, its water then at the deep sea's level: more of the squares
 * beside it are deep sea than river. */
bool scene3dGroundBoatOnDeepSea(const OverviewMap *om, int mx, int my);

/* The kinds of ground the miniature look's drawer tells apart (U_KIND_* in
 * shaders/scene3d.frag.hlsl), and which a square of each kind of ground is. */
#define SCENE3D_LOOK_KIND_NONE   0u /* a wall, or nothing seen */
#define SCENE3D_LOOK_KIND_GRASS  1u
#define SCENE3D_LOOK_KIND_SWAMP  2u
#define SCENE3D_LOOK_KIND_RUBBLE 3u
#define SCENE3D_LOOK_KIND_CRATER 4u
#define SCENE3D_LOOK_KIND_FOREST 5u
#define SCENE3D_LOOK_KIND_WATER  6u /* a bank and the bed under water */
#define SCENE3D_LOOK_KIND_ROAD   7u /* a road, a bridge or a base: a worn verge */
unsigned scene3dGroundLookKind(Scene3dGroundKind kind);

/* The surface (SCENE3D_SURFACE_*) whose image a square of a kind of ground
 * blends into its neighbours, as painted ground is built: -1 for a square
 * that lends its neighbours none (a wall, or nothing seen). */
int scene3dGroundBlendSurface(Scene3dGroundKind kind);

/* For a pillbox tile, its armour 0..15 and whether it is friendly. False for
 * any other tile. */
bool scene3dGroundPillOfTile(uint8_t tile, int *armour, bool *friendly);

/* The tile a square's ground is built from, given its tile and the ground
 * the map memory holds under a pillbox there (OverviewMap::under): under,
 * where tile is a pillbox's and under is ground a pillbox can be put down on;
 * tile itself everywhere else. A pillbox with nothing known under it keeps
 * its own tile, and so its kind, SCENE3D_GROUND_PILL, and is drawn on grass.
 * The pillbox is then built standing on that ground: on the ground itself on
 * land, and in water on the bed, or on a footing where the builder is built
 * with one. */
uint8_t scene3dGroundTileBeneath(uint8_t tile, uint8_t under);

/* For a base tile, the owner's colour its model is drawn in: yellow for a
 * base nobody holds, green for the player's own or an ally's, red for an
 * enemy's, as the tile says. False for any other tile. */
bool scene3dGroundBaseColour(uint8_t tile, uint8_t rgba[4]);

/* For a pillbox tile, the colour its model is drawn in where the host gives
 * the square no colour of its own: green for the player's own or an ally's,
 * red for an enemy's. False for any other tile. */
bool scene3dGroundPillColour(uint8_t tile, uint8_t rgba[4]);

/* Whether a square with these OVERVIEW_F_* flags is drawn dimmed: not live,
 * or hidden. */
bool scene3dGroundIsRemembered(uint8_t flags);

/* How the ground's surface is drawn. Walls, half buildings, rubble blocks,
 * trees and the models standing on squares are the same in both. */
typedef enum Scene3dGroundStyle {
  /* Untextured and coloured by vertex: ground colours that run into each
   * other at square corners, roads as asphalt with a centre line, water as a
   * see-through surface over a bed that runs up into the land beside it, a
   * bridge as a deck with rails and piers over the water, buildings with a
   * rimmed roof. Needs no atlas. */
  SCENE3D_GROUND_STYLE_PAINTED = 0,
  /* Each square's top is its classic tile from the atlas, which is what the
   * classic view shows. A tile the atlas lacks is painted. */
  SCENE3D_GROUND_STYLE_TILES
} Scene3dGroundStyle;

/* Clears `out` and builds chunk (chunkX, chunkY), each 0..15, which covers
 * squares chunkX * 16 .. chunkX * 16 + 15 and likewise down, in the painted
 * style. atlas is not used and may be NULL. False only when memory ran out;
 * `out` is then incomplete. */
bool scene3dGroundBuildChunk(Scene3dMesh *out, const OverviewMap *om,
                             const Scene3dAtlas *atlas, const uint8_t *heights,
                             int chunkX, int chunkY);

/* The same in a chosen style. SCENE3D_GROUND_STYLE_TILES with a NULL atlas
 * is the painted style. A painted mesh takes no texture, and drawing it with
 * the atlas texture bound does no harm. */
bool scene3dGroundBuildChunkStyled(Scene3dMesh *out, const OverviewMap *om,
                                   const Scene3dAtlas *atlas,
                                   const uint8_t *heights, int chunkX,
                                   int chunkY, Scene3dGroundStyle style);

/* Marks, in a SCENE3D_CHUNK_COUNT array, every chunk whose mesh depends on
 * square (mx, my): its own, and the neighbours when it is within four squares
 * of a chunk edge, since side faces and corner heights read the squares next
 * door and the fade into remembered ground reaches four squares. */
void scene3dGroundMarkSquare(uint8_t dirty[SCENE3D_CHUNK_COUNT], int mx,
                             int my);

/* scene3dGroundMarkSquare for every square from (x0, y0) to (x1, y1),
 * corners included: the same chunks, found without visiting each square.
 * The part off the map is left out, and nothing is marked when x1 < x0 or
 * y1 < y0. */
void scene3dGroundMarkRect(uint8_t dirty[SCENE3D_CHUNK_COUNT], int x0,
                           int y0, int x1, int y1);

/* A colour for the pillbox or base on square (mx, my), which its model is
 * drawn in in place of the one its tile says: for a host that colours them
 * by their owner's team. One for each pillbox and base there can be. */
typedef struct Scene3dGroundItemColour {
  uint8_t mx, my;
  uint8_t rgba[4];
} Scene3dGroundItemColour;
#define SCENE3D_GROUND_ITEM_COLOURS (MAX_PILLS + MAX_BASES)

/* Builds a model a chunk stands on a square (a pillbox, a base, an empty
 * boat or a mine; kind is a Scene3dModelKind) in place of scene3dModelBuild,
 * appending to out as it does. False where nothing was built. A forest's
 * trees are asked for too, in four forms for each variant (param, with a
 * NULL colour): SCENE3D_MODEL_TREE and scene3d_gltf.h's SCENE3D_GLTF_TREE_FAR,
 * _FAR_TRUNK and _TOP, with the shapes and materials the built-in forms have;
 * where any of the four is not built, the variant is planted from the
 * built-in forms. A tree's crowns are drawn in one draw with the whole tree,
 * so a crown whose image is not the whole tree's loses its texture
 * coordinates. With image
 * not NULL, *image is the id of an image the model's texture coordinates
 * are drawn with, or 0 for a model drawn in its colours alone; an id names
 * the same image for every model built until the builder's images change.
 * With image NULL the model has no texture coordinates. */
typedef bool (*Scene3dGroundModelFn)(void *ctx, Scene3dMesh *out, int kind,
                                     int param, const uint8_t colour[4],
                                     unsigned *image);

/* The models of one chunk that are drawn with an image of their own
 * (Scene3dGroundModelFn): a mesh for each image, in world space as the
 * chunk's own mesh is, with what they stand on and how they are coloured,
 * tinted and placed the same as in it. image[i] is the id the model builder
 * gave for mesh[i]'s image. A tree's whole model and its crown always go in
 * the same mesh, so a mesh of trees has the detail a chunk's own mesh has
 * (scene3d_gpu.h). SCENE3D_GROUND_IMAGES_MAX is one for each model a skin can
 * give the ground an image for, the sixteen stages of a pillbox, a base, a
 * boat, a mine and four trees; past it a model goes into the chunk's own
 * mesh with no texture coordinates. Made by the caller, readied by
 * scene3dGroundImagesInit and kept from one build to the next so that its
 * meshes keep their memory.
 *
 * Beside them, the chimneys of the chunk that smoke (scene3d_chimney.h):
 * where each one's smoke comes from, in world space, the top of its flue,
 * up to SCENE3D_GROUND_SMOKE_MAX of them in the order they were built. Only
 * the chimneys built are listed, so a building that is gone has none. */
#define SCENE3D_GROUND_IMAGES_MAX 23
#define SCENE3D_GROUND_SMOKE_MAX  32
typedef struct Scene3dGroundImages {
  int         count;
  unsigned    image[SCENE3D_GROUND_IMAGES_MAX];
  Scene3dMesh mesh[SCENE3D_GROUND_IMAGES_MAX];
  int         smokeCount;
  float       smoke[SCENE3D_GROUND_SMOKE_MAX][3];
} Scene3dGroundImages;

void scene3dGroundImagesInit(Scene3dGroundImages *images);
void scene3dGroundImagesFree(Scene3dGroundImages *images);

/* Craters filling with water (scene3d_flood.h). While a crater in sight
 * that has just become river fills, the chunks round it are built with the
 * ground of that square and of the open ground beside it as it was before
 * as well: each square's ground built again from the map with the square's
 * crater a crater again, and with it every other crater filling no more
 * than two squares from it or from one of them, so that the squares as they
 * were all fit together; its triangles in the chunk's mesh after the rest,
 * the white water round its rocks and its models with images beside them.
 * They are marked by the length of their normals, which is
 * SCENE3D_GROUND_FLOOD_MARK times one more than a code
 * (SCENE3D_GROUND_FLOOD_CODE), plus SCENE3D_GROUND_FLOOD_PAD, more than it
 * would be, and so is everything the chunk's own build of each of those
 * squares made, the ground as it is now, with SCENE3D_GROUND_FLOOD_NOW more:
 * what that square's build made and nothing else, so that a building beside
 * it is never taken for its ground. The water of the crater's own square as
 * it is now, and of the land round it at the new river's bank, has
 * SCENE3D_GROUND_FLOOD_OWN more instead: the drawer moves no other water.
 * Water on a square that was water before is drawn always
 * (SCENE3D_GROUND_FLOOD_ALWAYS), and the ground as it was has none. Only a
 * draw of the ground reads the mark (SCENE3D_DRAW_GROUND), and no other vertex the ground builder makes has a
 * normal that long: every other normal is under
 * SCENE3D_GROUND_FLOOD_LONGEST.
 * The shaders take the mark off and draw, at each point, one of the two and
 * never both, chosen by the point alone whichever crater's square it is
 * on: the ground as it was until a ragged edge following the water a
 * little behind its front reaches it (scene3d_flood.h), and the ground as
 * it is now everywhere else; the ground as it was nowhere where the drawer
 * has no crater filling.
 * Painted ground alone; the most at once is SCENE3D_GROUND_FLOODS, as many
 * as the drawer plays. */
#define SCENE3D_GROUND_FLOODS     128
/* A crater beside water stands a low sill along the edge between them, so
 * that a dry crater holds no water. One beside a square the view saw turn
 * from crater to river has none: the bed runs on at one depth, and that
 * square's water comes down to the bed a little short of the edge instead,
 * a shallow edge that wanders along it. So a trench filling square by
 * square keeps one bed throughout, and water that stops at a crater that
 * has not turned yet stops on the bed, whether the drawer is still playing
 * it or not. The record keeps up to SCENE3D_GROUND_FRESH such squares
 * (Scene3dGroundSeen.fresh), the first seen giving way when it is full, and
 * forgets each once it changes how nothing is built. With none, every
 * crater beside water has its sill. */
#define SCENE3D_GROUND_FRESH      64
#define SCENE3D_GROUND_FLOOD_MARK 32.0f
/* Added to a marked normal's length beside the mark, so that what is left
 * when the shader takes the mark off is never at the edge of a multiple of
 * the mark, where rounding on the GPU could read it as the code below. */
#define SCENE3D_GROUND_FLOOD_PAD  4.0f
/* Every normal the ground builder makes is shorter than this; a marked one
 * that is not is first shortened to it. */
#define SCENE3D_GROUND_FLOOD_LONGEST 24.0f
/* Added to the code of the chunk's own triangles on those squares, the
 * ground as it is now, which are marked as well (one above every code
 * SCENE3D_GROUND_FLOOD_CODE gives). */
#define SCENE3D_GROUND_FLOOD_NOW  144
/* Added to the code of the water on the crater's own square as it is now,
 * which the drawer lets down into the crater as it fills. */
#define SCENE3D_GROUND_FLOOD_OWN  (2 * SCENE3D_GROUND_FLOOD_NOW)
/* Added to the code of the ground as it is now of a square among the nine
 * round a crater that is not built again as it was (a forest, a building, a
 * boat): drawn always, whatever the ground as it was does. */
#define SCENE3D_GROUND_FLOOD_ALWAYS (3 * SCENE3D_GROUND_FLOOD_NOW)
/* The ground as it was and the ground as it is now round a crater are built
 * with the same points, and each vertex of their surface whose height
 * differs between the two carries the difference in its tag[1]: added to
 * what tag[1] says otherwise (within half SCENE3D_GROUND_FLOOD_LIFT_STEP of 0),
 * SCENE3D_GROUND_FLOOD_LIFT_STEP times SCENE3D_GROUND_FLOOD_LIFT_ZERO plus
 * the difference in thousandths of a square: how far the vertex must rise
 * to lie on the other. The drawer moves both, from the ground as it was to
 * the ground as it is now, so that at every moment the two lie together
 * and the crater changes shape without a jump. */
#define SCENE3D_GROUND_FLOOD_LIFT_STEP 16.0f
#define SCENE3D_GROUND_FLOOD_LIFT_ZERO 1024
#define SCENE3D_GROUND_FLOOD_LIFT_UNIT 1000.0f
/* The code for the square (mx + dx, my + dy), dx and dy -1..1, built as it
 * was for the crater at (mx, my): which of the nine squares it is, and the
 * crater's x and y each modulo 4, so that the shader tells apart the
 * craters it plays near one another. */
#define SCENE3D_GROUND_FLOOD_CODE(mx, my, dx, dy)                         \
  (((dx) + 1) * 3 + ((dy) + 1) + 9 * (((mx) & 3) * 4 + ((my) & 3)))

/* A view's record of its ground: what its meshes were last built from, so
 * that changes can be found, and with that everything else that is read
 * about the ground it draws, so that two views in one process (a game and
 * the welcome background, a replay, the lobby's reel) never read each
 * other's. Made by the caller (one is about 200 KB) and readied by
 * scene3dGroundSeenReset; one that is all zeroes is ready too. */
typedef struct Scene3dGroundSeen {
  uint8_t tile[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
  uint8_t look[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
  /* The ground under a pillbox, OverviewMap::under, on a square whose tile
     is a pillbox's; OVERVIEW_UNSEEN on every other. */
  uint8_t under[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
  /* How far a wall stands above each square, in height units, at
     tops[mx * 256 + my]: scene3dGroundTopsIn. Filled by scene3dGroundSync. */
  uint8_t tops[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
  uint8_t synced; /* a sync has run since the last reset */
  uint8_t style;  /* 0 until the view says how its ground is drawn, then the
                     Scene3dGroundStyle plus one: scene3dGroundBuildChunkIn
                     and scene3dGroundSeenSetStyle */
  uint8_t detail; /* 0 until the view says whether its ground has the small
                     things on it, then 1 for no and 2 for yes:
                     scene3dGroundSeenSetDetail */
  uint8_t litByDrawer; /* 1 when the view's drawer colours remembered
                          ground itself: scene3dGroundSeenSetLitByDrawer */
  /* The pillboxes and bases drawn in a colour the host gave in place of the
     one their tiles say: scene3dGroundSeenSetItemColours. */
  uint8_t itemColourCount;
  Scene3dGroundItemColour itemColour[SCENE3D_GROUND_ITEM_COLOURS];
  /* Who builds the models on its squares, NULL for scene3dModelBuild:
     scene3dGroundSeenSetModels. */
  Scene3dGroundModelFn modelFn;
  void                *modelCtx;
  /* The colours its chunks are built in, when haveColours is 1; the
     built-in ones when it is 0, as a zeroed record has:
     scene3dGroundSeenSetColours. */
  uint8_t              haveColours;
  Scene3dGroundColours colours;
  /* The surfaces its chunks mark for a skin's images, a bit for each
     Scene3dGroundSurface; 0, as a zeroed record has, for none:
     scene3dGroundSeenSetSurfaces. */
  uint32_t             surfaces;
  /* 1 when its chunks are built with the miniature look's buildings,
     wrecks and rubble; 0, as a zeroed record has, for the plain look:
     scene3dGroundSeenSetMiniature. */
  uint8_t              miniature;
  /* 1 when its chunks' swamps are built as marsh: reeds thick along the
     water and thin inside, swaying in the plain look too (ambient life
     on); 0, as a zeroed record has, for every swamp square alike:
     scene3dGroundSeenSetMarsh. */
  uint8_t              marsh;
  /* 1 when its chunks' ground beside water says how far it stands over that
     water, in the plain look too, for the drawer's wet band along a shore
     (high and ultra quality, where the look draws one); 0, as a zeroed
     record has, for ground that says nothing:
     scene3dGroundSeenSetShoreBand. */
  uint8_t              shoreBand;
  /* The miniature look's palette its chunks are built with, when
     havePalette is 1; the built-in one otherwise:
     scene3dGroundSeenSetPalette. */
  uint8_t              havePalette;
  Scene3dPalette       palette;
  /* The rules its chunks' buildings are laid out by, when haveBuildings is
     1; the built-in ones otherwise: scene3dGroundSeenSetBuildings. */
  uint8_t              haveBuildings;
  Scene3dBuildings     buildings;
  /* How its chunks' ground cover grows, when haveCover is 1; the built-in
     ways otherwise: scene3dGroundSeenSetCover. */
  uint8_t              haveCover;
  Scene3dCover         cover;
  /* Which built-in trees its chunks' forests have, SCENE3D_TREES_*; 0, as
     a zeroed record has, for the look's own: scene3dGroundSeenSetTrees. */
  uint8_t              trees;
  /* How many kinds of tree its forests pick between, the skin's count or 0,
     as a zeroed record has, for the built-in SCENE3D_TREE_VARIANTS:
     scene3dGroundSeenSetTrees. */
  uint8_t              treeSlots;
  /* The building pieces its chunks take from the skin's model builder
     (modelFn), all 0, as a zeroed record has, for none:
     scene3dGroundSeenSetPieces. */
  Scene3dPieceSet      pieces;
  /* Craters filling with water at ultra quality (scene3d_flood.h), which
     its chunks build with the ground as it was before as well:
     scene3dGroundSeenSetFloods and scene3dGroundSeenKeepFloods. */
  uint8_t              floodsOn;
  uint8_t              floodCount;
  uint8_t              flood[SCENE3D_GROUND_FLOODS][2];
  /* What each of flood had on it before it changed: its tile as the record
     last saw it, a crater's or a road's before it became a bridge. */
  uint8_t              floodWas[SCENE3D_GROUND_FLOODS];
  /* The squares the record saw turn from crater to river while noting them
     that still have a crater, or a crater filling, among their eight
     neighbours (SCENE3D_GROUND_FRESH, Craters filling with water). */
  uint8_t              freshCount;
  uint8_t              fresh[SCENE3D_GROUND_FRESH][2];
} Scene3dGroundSeen;

/* Who builds the pillboxes, bases, empty boats and mines of the chunks built
 * with this record (scene3dGroundBuildChunkIn): fn with ctx, or
 * scene3dModelBuild for a NULL fn, which a zeroed record has. A reset keeps
 * it; a record that was not zeroed must be told. scene3dGroundSetModels is
 * the same for chunks built with no record. */
void scene3dGroundSeenSetModels(Scene3dGroundSeen *seen,
                                Scene3dGroundModelFn fn, void *ctx);
void scene3dGroundSetModels(Scene3dGroundModelFn fn, void *ctx);

/* The colours the chunks built with this record are built in: a copy of
 * colours, or the built-in set for NULL. A reset keeps them. True when they
 * are not what they were, and every chunk built with the record is then out
 * of date; the caller builds them again. scene3dGroundSetColours is the same
 * for chunks built with no record. */
bool scene3dGroundSeenSetColours(Scene3dGroundSeen *seen,
                                 const Scene3dGroundColours *colours);
void scene3dGroundSetColours(const Scene3dGroundColours *colours);

/* The surfaces that have an image, a bit (1 << surface) for each
 * Scene3dGroundSurface, which the painted chunks built with this record mark
 * for the drawer; 0 for none, which builds every chunk as it was built before
 * there were images. A reset keeps them. True when they are not what they
 * were, and every chunk built with the record is then out of date.
 * scene3dGroundSetSurfaces is the same for chunks built with no record.
 * Ground drawn from a tile sheet is never marked. Where swamp has an image,
 * the built-in look of the ground round it is given no swamp: the drawer's
 * mud and reeds stand for swamp only where it has none. */
bool scene3dGroundSeenSetSurfaces(Scene3dGroundSeen *seen, uint32_t surfaces);
void scene3dGroundSetSurfaces(uint32_t surfaces);

/* Whether the painted chunks built with this record are built in the
 * miniature look (SCENE3D_STYLE_MINIATURE), which the skin decides at any
 * quality: buildings that differ from one to the next, with windows, doors
 * and roofs of several kinds, half buildings as wrecks, and more broken
 * masonry on rubble and round craters beside buildings. Off, as a zeroed
 * record has, builds every chunk exactly as before. A reset keeps it. True
 * when it is not what it was, and every chunk built with the record is then
 * out of date. scene3dGroundSetMiniature is the same for chunks built with no
 * record. Ground from a tile sheet is the same either way. */
bool scene3dGroundSeenSetMiniature(Scene3dGroundSeen *seen, bool on);
/* Whether its chunks' swamps are built as marsh (see marsh above). True
 * when that changed, and its chunks are to be built again. */
bool scene3dGroundSeenSetMarsh(Scene3dGroundSeen *seen, bool on);
/* The same for chunks built with no record. */
void scene3dGroundSetMarsh(bool on);
/* Whether its chunks' painted ground and swamp beside water carry how far
 * they stand over it (see shoreBand above), as the miniature look's does
 * already: from 1 to 3 in tag[1], plus 4 by the sea, on every corner of a
 * triangle with water close by one of them (in the plain look, by the sea
 * on every corner of a triangle with the sea by one). Nothing else carries
 * it: no road, pad, rock or building, no ground a skin's image or a tile
 * sheet draws, and none with no water beside it, all of which are built
 * exactly as with it off. True when that changed, and its chunks are to be
 * built again. */
bool scene3dGroundSeenSetShoreBand(Scene3dGroundSeen *seen, bool on);
/* The same for chunks built with no record. */
void scene3dGroundSetShoreBand(bool on);
void scene3dGroundSetMiniature(bool on);

/* The miniature look's palette the chunks built with this record are built
 * with: a copy of palette, or the built-in for NULL (Scene3dPalette in
 * scene3d_types.h). A reset keeps it. True when it is not what it was, and
 * every chunk built with the record is then out of date.
 * scene3dGroundSetPalette is the same for chunks built with no record, and
 * for the models built outside a chunk: felled trees. */
bool scene3dGroundSeenSetPalette(Scene3dGroundSeen *seen,
                                 const Scene3dPalette *palette);
void scene3dGroundSetPalette(const Scene3dPalette *palette);

/* The rules the buildings of the chunks built with this record are laid out
 * by (Scene3dBuildings in scene3d_pieces.h): a copy of buildings, or the
 * built-in ones for NULL, with which every chunk is built exactly as before.
 * A reset keeps them. True when they are not what they were, and every chunk
 * built with the record is then out of date. scene3dGroundSetBuildings is the
 * same for chunks built with no record. */
bool scene3dGroundSeenSetBuildings(Scene3dGroundSeen *seen,
                                   const Scene3dBuildings *buildings);
void scene3dGroundSetBuildings(const Scene3dBuildings *buildings);

/* How the ground cover of the chunks built with this record grows
 * (Scene3dCover in scene3d_pieces.h): a copy of cover, or the built-in ways
 * for NULL, with which every chunk is built exactly as before. A reset keeps
 * them. True when they are not what they were, and every chunk built with
 * the record is then out of date. scene3dGroundSetCover is the same for
 * chunks built with no record. */
bool scene3dGroundSeenSetCover(Scene3dGroundSeen *seen,
                               const Scene3dCover *cover);
void scene3dGroundSetCover(const Scene3dCover *cover);

/* Which of the built-in trees stand in the forests of the chunks built with
 * this record for each variant the model builder gives the built-in tree
 * for: the look's own (SCENE3D_TREES_OWN: firs in the miniature look, the
 * round trees in the plain one, which builds every chunk exactly as before),
 * the plain look's round trees (SCENE3D_TREES_PLAIN) or the miniature look's
 * firs (SCENE3D_TREES_FIRS), with the wood lying under them where every
 * variant is built in; and how many variants its forests pick between,
 * `slots`, SCENE3D_TREE_VARIANTS to SCENE3D_TREE_SLOTS (a skin's count,
 * scene3dSkinTreeSlots). A reset keeps both. True when either is not what it
 * was, and every chunk built with the record is then out of date.
 * scene3dGroundSetTrees is the same for chunks built with no record. */
#define SCENE3D_TREES_OWN   0
#define SCENE3D_TREES_PLAIN 1
#define SCENE3D_TREES_FIRS  2
/* Or'd into `slots` (a skin's TreePlanting=Single): every forest square has
 * one tree, variant 0, in its middle, facing north at a scale of 1, and no
 * square is roofed (scene3dGroundForestIsRoofed). scene3dGroundTreesAtIn and
 * scene3dGroundRoofTreesAtIn then give that one tree. */
#define SCENE3D_TREE_SINGLE 0x40
/* Or'd in with SCENE3D_TREE_SINGLE (a skin's TreePlanting=Tile): the one
 * tree on a forest square is the kind its 2D forest tile picks
 * (scene3dGroundTreeOfTile), where the caller knows the tile. */
#define SCENE3D_TREE_BY_TILE 0x80
/* The kind of tree TreePlanting=Tile stands on a square whose 2D tile is
 * `tile`: 0 for FOREST, 1 to 9 for FOREST_SINGLE to FOREST_RIGHT in
 * tilenum.h's order, held under `count` kinds (0 where it is not). */
unsigned scene3dGroundTreeOfTile(uint8_t tile, int count);
bool scene3dGroundSeenSetTrees(Scene3dGroundSeen *seen, int trees, int slots);
void scene3dGroundSetTrees(int trees, int slots);

/* The miniature look's own tree of variant `slot` (0 to SCENE3D_TREE_SLOTS
 * - 1) in one of the forms of a model tree: 0 whole, 1 its far crown, 2 that
 * crown on a trunk, 3 its crown with no wood, which it stands as in a roof,
 * rim and middle alike, standing at the origin facing north at a
 * scale of 1, coloured by palette (NULL the built-in one). A fir, or for one
 * variant in five a broadleaf. It is what the forest builds where a skin
 * gives some of its trees and the rest are built in, in the miniature look
 * (or with SCENE3D_TREES_FIRS), and what Scene3dExport --pieces writes as a
 * skin's tree files. */
bool scene3dGroundFirTree(Scene3dMesh *out, int slot, int form,
                          const Scene3dPalette *palette);

/* The building pieces a skin gives (scene3d_pieces.h) that the painted
 * chunks built with this record build through its model builder
 * (scene3dGroundSeenSetModels), as SCENE3D_GLTF_PIECE and
 * SCENE3D_GLTF_PIECE_REF of scene3d_gltf.h, in place of what the chunk would
 * build itself there: a copy of pieces, or none for NULL. A piece the model
 * builder builds nothing for is built as with none. Ground from a tile sheet
 * takes none. A reset keeps them. True when they are not what they were, and
 * every chunk built with the record is then out of date.
 * scene3dGroundSetPieces is the same for chunks built with no record. */
bool scene3dGroundSeenSetPieces(Scene3dGroundSeen *seen,
                                const Scene3dPieceSet *pieces);
void scene3dGroundSetPieces(const Scene3dPieceSet *pieces);

/* Whether the record's chunks are built with the ground as it was round a
 * crater filling with water: on for a view at ultra quality, whose drawer
 * plays the water coming in. While on, scene3dGroundSync notes each crater
 * in sight that becomes river beside water in sight, and marks its chunks.
 * Off forgets every crater noted. Off to begin with; a reset forgets the
 * craters and keeps the choice. */
void scene3dGroundSeenSetFloods(Scene3dGroundSeen *seen, bool on);

/* Forgets the noted craters that the drawer is no longer playing: those not
 * among `count` of the entity builder's rows (scene3dEntitiesFloodingIn,
 * SCENE3D_FLOOD_ROWS rows for each), and marks their chunks, which are then built as
 * they are now. Returns how many it forgot. */
int scene3dGroundSeenKeepFloods(Scene3dGroundSeen *seen,
                                const float (*rows)[4], int count,
                                uint8_t dirty[SCENE3D_CHUNK_COUNT]);

/* The same for chunks built with no record: the craters they are built
 * round, count of them (past SCENE3D_GROUND_FLOODS left out). True when the
 * list is not what it was; the caller builds again the chunks round every
 * crater added or taken away. */
bool scene3dGroundSetFloods(const uint8_t (*squares)[2], int count);

/* What each of those squares had on it before it changed, its tile,
 * SCENE3D_GROUND_FLOODS of them in the same order; NULL for craters, every
 * one. The caller builds again the chunks round any square whose tile
 * here changes. */
void scene3dGroundSetFloodsWere(const uint8_t *tiles);

/* For the unit tests: marks a hand-made build of square (x, y) in out, its
 * vertices from vertFrom and triangles from indexFrom on, as a chunk's
 * build marks it round the one crater filling with water at (floodX,
 * floodY), with no heights, the surface of a square whose surface alone is
 * built again being the triangles from surfaceFrom up to surfaceTo (index
 * counts). False on a bad argument or without the memory. */
bool scene3dGroundFloodMarkForTest(Scene3dMesh *out, const OverviewMap *om,
                                   int floodX, int floodY, int x, int y,
                                   uint32_t vertFrom, uint32_t indexFrom,
                                   uint32_t surfaceFrom, uint32_t surfaceTo);

/* The same for the squares seen filling (SCENE3D_GROUND_FRESH): count of
 * them, past SCENE3D_GROUND_FRESH left out. True when the list is not what
 * it was; the caller builds again the chunks round every square added or
 * taken away. */
bool scene3dGroundSetFresh(const uint8_t (*squares)[2], int count);

/* Says that the view keeping this record colours remembered ground as it
 * draws (SCENE3D_DRAW_LIT in scene3d_gpu.h, from scene3d_reveal.h's
 * amounts), so that it can change over time. Chunks built with the record are
 * then built as if every square were live, and scene3dGroundSync no longer
 * counts a square going in or out of sight as a change, so none is built
 * again for it. Off to begin with; a reset keeps it. */
void scene3dGroundSeenSetLitByDrawer(Scene3dGroundSeen *seen, bool on);

/* Forgets everything but the style, whether the drawer colours remembered
 * ground, the colours of pillboxes and bases and the colours of the ground,
 * the choice of small things as well, so
 * the next sync marks every chunk that has ground. The style stays, so that
 * heights read between a reset and the view's next chunk are still read in
 * that view's own style. */
void scene3dGroundSeenReset(Scene3dGroundSeen *seen);

/* scene3dGroundBuildChunkStyled for a view that keeps a record: the same
 * chunk, and the record is told the style the chunk was built in, so that
 * scene3dGroundHeightAtIn with that record reads the ground as that view
 * draws it whatever another view built since. A NULL record is
 * scene3dGroundBuildChunkStyled. */
bool scene3dGroundBuildChunkIn(Scene3dGroundSeen *seen, Scene3dMesh *out,
                               const OverviewMap *om,
                               const Scene3dAtlas *atlas,
                               const uint8_t *heights, int chunkX, int chunkY,
                               Scene3dGroundStyle style);

/* scene3dGroundBuildChunkIn that also empties `images` and puts in it the
 * chunk's models that come with an image, which out then leaves out: for a
 * caller that draws each of its meshes with its image after the chunk.
 * A chunk with no such model is built into out exactly as
 * scene3dGroundBuildChunkIn builds it, and images->count is 0. NULL images
 * is scene3dGroundBuildChunkIn, with every model in out and none of them
 * with texture coordinates. */
bool scene3dGroundBuildChunkImages(Scene3dGroundSeen *seen, Scene3dMesh *out,
                                   Scene3dGroundImages *images,
                                   const OverviewMap *om,
                                   const Scene3dAtlas *atlas,
                                   const uint8_t *heights, int chunkX,
                                   int chunkY, Scene3dGroundStyle style);

/* Tells a record its view's style without building anything. A reset forgets
 * it. */
void scene3dGroundSeenSetStyle(Scene3dGroundSeen *seen,
                               Scene3dGroundStyle style);

/* Compares the map memory with what was seen last, marks the chunks that
 * need rebuilding (entries already set stay set) and remembers the new
 * state. A square counts as changed when its tile, its mine or whether it is
 * dimmed changed; the last not for a record whose drawer colours remembered
 * ground. Returns how many squares changed. Worth calling only when
 * om->generation has moved. */
int scene3dGroundSync(Scene3dGroundSeen *seen, const OverviewMap *om,
                      uint8_t dirty[SCENE3D_CHUNK_COUNT]);

/* Gives the record the colours its pillboxes and bases are to be built in,
 * count of them (none, or a NULL list, for every one in its tile's colour),
 * and marks the chunks of each square whose colour is not what it was, a
 * colour given or taken away included. Past SCENE3D_GROUND_ITEM_COLOURS
 * the rest are left out. Returns 0 when nothing changed. The colours are
 * the host's to give again whenever they change: a reset keeps them. A
 * colour on a square that holds no pillbox or base is never drawn. */
int scene3dGroundSeenSetItemColours(Scene3dGroundSeen *seen,
                                    const Scene3dGroundItemColour *items,
                                    int count,
                                    uint8_t dirty[SCENE3D_CHUNK_COUNT]);

/* The same for chunks built with no record: the list is copied. True when
 * it is not what it was, and the chunks built with no record holding a
 * square whose colour changed are then out of date; the caller builds them
 * again. */
bool scene3dGroundSetItemColours(const Scene3dGroundItemColour *items,
                                 int count);

/* The colour the record was given for the pillbox or base on (mx, my), or,
 * for a NULL record, the one given for chunks built with no record. False,
 * with rgba untouched, for none. */
bool scene3dGroundItemColourIn(const Scene3dGroundSeen *seen, int mx, int my,
                               uint8_t rgba[4]);

/* Every colour the record was given, or for a NULL record those given for
 * chunks built with no record, into *items; returns how many. */
int scene3dGroundItemColoursIn(const Scene3dGroundSeen *seen,
                               const Scene3dGroundItemColour **items);

/* How far a tile's wall stands above its square, in height units: a
 * building, a half building, and 0 for everything else. */
uint8_t scene3dGroundTopOfTile(uint8_t tile);

/* The same for every square of a record's map, tops[mx * 256 + my], for
 * scene3dCameraPickSurface: what a click can land on besides the ground.
 * NULL until the record has been synced and again after its reset. */
const uint8_t *scene3dGroundTopsIn(const Scene3dGroundSeen *seen);

/* The same with no record: the map of whichever record was synced last on
 * the calling thread, whole. Right while one view draws on it. NULL until a
 * sync has run on the thread and again after scene3dGroundSeenReset of that
 * same record. */
const uint8_t *scene3dGroundTops(void);

/* The trees a forest square is drawn with: where each stands in the square
 * (0..1 across and down), its SCENE3D_MODEL_TREE variant, its size and the
 * way it is turned. The same every time for the same square. Returns how
 * many, 2 or 3. */
typedef struct Scene3dGroundTree {
  float    fx, fz;
  float    scale;
  float    heading;
  unsigned variant;
} Scene3dGroundTree;
#define SCENE3D_TREES_PER_SQUARE 4
int scene3dGroundTreesAt(int mx, int my,
                         Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]);
/* The same with the variants among `slots` kinds of tree
 * (SCENE3D_TREE_VARIANTS to SCENE3D_TREE_SLOTS), as a skin's trees have
 * them (scene3dSkinTreeSlots); scene3dGroundTreesAt picks among the chunk's
 * being built, or the built-in four outside a build. */
int scene3dGroundTreesAtIn(int slots, int mx, int my,
                           Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]);

/* Whether chunks are built with the small things that stand on open ground:
 * tufts and a few flowers on grass, reeds in swamp, stones at a cliff's
 * foot (SCENE3D_MATERIAL_TUFT, which the drawer shows only within a few
 * squares of the eye and not at low quality). On to begin with.
 * scene3dGroundSeenSetDetail is one view's choice, kept in its record and
 * read by scene3dGroundBuildChunkIn with that record; a reset forgets it.
 * scene3dGroundSetDetail is for the process: what a chunk built with no
 * record, or with a record that has not been told, goes by. A caller that
 * counts a chunk's triangles turns it off. */
void scene3dGroundSeenSetDetail(Scene3dGroundSeen *seen, bool on);
void scene3dGroundSetDetail(bool on);

/* Whether a square is forest with forest on all eight sides. */
bool scene3dGroundForestIsDeep(const OverviewMap *om, int mx, int my);

/* Whether a square is forest with forest two squares out all round. Such a
 * square is built with no whole trees: the tops of its trees' crowns stand
 * over one dark face, the shade under them (SCENE3D_MATERIAL_CANOPY); in
 * the miniature look, with its own trees, over the forest floor with no face.
 * Any other forest square has its trees, so a forest's two outermost rows are
 * whole trees. */
bool scene3dGroundForestIsRoofed(const OverviewMap *om, int mx, int my);

/* Whether a square would be one of those were it forest itself: the question
 * for a square whose trees have just gone. */
bool scene3dGroundForestWasRoofed(const OverviewMap *om, int mx, int my);

/* The crowns such a square is built with: scene3dGroundTreesAt's and, where
 * that gives two, one more in the slot they leave free, each a little taller
 * and wider than it stands at a forest's edge. Always three. */
int scene3dGroundRoofTreesAt(int mx, int my,
                             Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]);
int scene3dGroundRoofTreesAtIn(int slots, int mx, int my,
                               Scene3dGroundTree out[SCENE3D_TREES_PER_SQUARE]);

/* Felled trees in the miniature look. The trees a forest square stood with in
 * the miniature look, for a square whose trees have just gone (so om is the map
 * after): for each, where it stood and its heading as scene3dGroundTreesAt
 * or scene3dGroundRoofTreesAt gives them, how tall it stood, `which`, the
 * kind of the miniature look's own tree it was and the shade of its leaves, and
 * `stump`, the stump it leaves standing where it stood. Both are a `which`
 * that scene3dGroundFelledModel builds: a tree snapped off just over its
 * foot, whole from there up, standing at the origin facing north and about
 * as tall as the trees of a forest's edge at a scale of 1, for the entity
 * builder to throw down in its place, and the stump under it, for the entity
 * builder to leave standing until the fallen tree has sunk away
 * (SCENE3D_MODEL_TREE with the param SCENE3D_TREE_FELLED + which, see
 * scene3d_models.h). Its leaves sway as a standing tree's do and are never
 * shrunk into a far crown. Returns how many trees, as the two above do. */
#define SCENE3D_FELLED_KINDS 3 /* a broadleaf, a fir, a stump */
#define SCENE3D_FELLED_STUMP 2 /* the kind that is a stump */
#define SCENE3D_FELLED_LOOKS 4 /* cool, even, warm, autumn */
#define SCENE3D_FELLED_COUNT (SCENE3D_FELLED_KINDS * SCENE3D_FELLED_LOOKS)
typedef struct Scene3dGroundFelled {
  float fx, fz;
  float heading;
  float scale;
  int   which; /* 0 .. SCENE3D_FELLED_COUNT - 1 */
  int   stump; /* the same */
  bool  autumn;
} Scene3dGroundFelled;
int scene3dGroundFelledAt(const OverviewMap *om, int mx, int my,
                          Scene3dGroundFelled out[SCENE3D_TREES_PER_SQUARE]);
bool scene3dGroundFelledModel(Scene3dMesh *out, int which);

/* The ground's four corner heights for one square, in world units, in the
 * order north west, south west, south east, north east. All zero for NULL
 * heights. The water levels are not included. */
void scene3dGroundCornerHeights(const uint8_t *heights, int mx, int my,
                                float corners[4]);

/* The height of the ground under world point (x, z), as the view that keeps
 * `seen` draws it. Shores and the squares that stay square depend on what
 * each square is, which is taken from the record. For a record whose view
 * draws from a tile sheet it is that ground instead, flat between each
 * square's four corners (scene3dGroundCornerHeights). In a water square it is
 * the height the water's level is measured from, not the bed. Zero for a
 * point off the map.
 *
 * A record that has not been told its style goes by the chunk built last on
 * the calling thread. A NULL record is the thread's own: the map of whichever
 * record was synced last on it (all grass before any sync, and zero for NULL
 * heights then), in the style of the chunk built last on it. That is right
 * while one view draws on the thread and is what scene3dGroundHeightAt
 * reads. */
float scene3dGroundHeightAtIn(const Scene3dGroundSeen *seen,
                              const uint8_t *heights, float x, float z);
float scene3dGroundHeightAt(const uint8_t *heights, float x, float z);

/* A hash of everything in a mesh, its vertices, its indices and how many of
 * each, for telling whether a chunk built again came out the same. */
uint64_t scene3dGroundMeshHash(const Scene3dMesh *mesh);

/* Builds chunks on threads of its own, so that a chunk whose ground changed
 * is built again while the frames go on being drawn with the mesh it had.
 * Each build is made from a copy of the map, the heights, the tile sheet's
 * places and what the record says at the moment it is started, and comes
 * out the same as scene3dGroundBuildChunkImages with those would; the caller
 * takes it and uploads it on its own thread. A builder with no threads, as
 * on a web build that has none, builds each chunk on the caller's thread as
 * it is started.
 *
 * The models a record's model builder (scene3dGroundSeenSetModels) makes are
 * kept by the builder and placed from its copies: the model builder is only
 * ever called on the caller's thread, from scene3dGroundBuilderBuildNow and
 * scene3dGroundBuilderTake. A build that needs a model the builder does not
 * have yet comes back wanting it (Scene3dGroundBuilt.wanted), and Take has
 * then made it, for the chunk to be started again. The kept models are held
 * to a cap on their bytes (scene3dGroundBuilderSetModelBytes) by letting go
 * of those used longest ago, which are made again when a build wants one. */
typedef struct Scene3dGroundBuilder Scene3dGroundBuilder;
#define SCENE3D_GROUND_THREADS_MAX 8

/* Works out, on a builder's thread, what the caller will want of a mesh it
 * built before it is uploaded (scene3d_gpu.h's scene3dGpuMeshOrderMake):
 * NULL for nothing. The other lets it go when the caller has not taken it.
 * Both are called on any thread and must touch nothing else. */
typedef void *(*Scene3dGroundPrepareFn)(void *ctx, const Scene3dMesh *mesh);
typedef void (*Scene3dGroundUnprepareFn)(void *ctx, void *prepared);

/* A finished build. ok is false where memory ran out or where it wanted a
 * model; the chunk is then still to be built. With ok, the hashes are those
 * of mesh and of each of images' meshes, and the prepared ones what the
 * prepare function made of each, which the caller may take (setting it to
 * NULL) or leave to be let go when it gives the build back. */
typedef struct Scene3dGroundBuilt {
  int                 chunkX, chunkY;
  bool                ok;
  bool                wanted;
  Scene3dMesh         mesh;
  Scene3dGroundImages images;
  uint64_t            meshHash;
  uint64_t            imageHash[SCENE3D_GROUND_IMAGES_MAX];
  void               *meshPrepared;
  void               *imagePrepared[SCENE3D_GROUND_IMAGES_MAX];
  int                 slot; /* the builder's own */
} Scene3dGroundBuilt;

/* A builder with up to SCENE3D_GROUND_THREADS_MAX threads; 0, or where no
 * thread can be made, builds on the caller's. NULL only where memory ran
 * out. Destroying it waits for the builds in hand. */
Scene3dGroundBuilder *scene3dGroundBuilderCreate(int threads);
void scene3dGroundBuilderDestroy(Scene3dGroundBuilder *builder);
/* How many threads build now: those it was made with, or what
 * scene3dGroundBuilderSetThreads last asked for. */
int scene3dGroundBuilderThreads(const Scene3dGroundBuilder *builder);

/* Builds on this many threads from now on, up to SCENE3D_GROUND_THREADS_MAX
 * and never fewer than it was made with (0 or less is that many), with eight
 * builds in hand for each thread over that number where it was made with
 * eight in all: for a host that wants a lot of ground at once and has cores
 * to spare. Threads made for a higher number are kept, waiting, until the
 * builder is destroyed; builds in hand over the number for a lower one are
 * let go as they are given back or forgotten. A builder made with no threads
 * keeps none. Called on the caller's thread. */
void scene3dGroundBuilderSetThreads(Scene3dGroundBuilder *builder, int threads);
void scene3dGroundBuilderSetPrepare(Scene3dGroundBuilder *builder,
                                    Scene3dGroundPrepareFn prepare,
                                    Scene3dGroundUnprepareFn unprepare,
                                    void *ctx);

/* Starts a build of chunk (chunkX, chunkY) as scene3dGroundBuildChunkImages
 * would build it now, with images or with every model in the mesh, and
 * tells the record its style as that does. False where all the builder's
 * builds are in hand, or the record's model builder is not the one the
 * builder keeps models for while builds of that one are. */
bool scene3dGroundBuilderStart(Scene3dGroundBuilder *builder,
                               Scene3dGroundSeen *seen, const OverviewMap *om,
                               const Scene3dAtlas *atlas,
                               const uint8_t *heights, int chunkX, int chunkY,
                               Scene3dGroundStyle style, bool images);

/* How many builds are started and not yet finished. */
int scene3dGroundBuilderBusy(const Scene3dGroundBuilder *builder);

/* The finished build started first, or NULL for none, the caller's until it
 * gives it back. */
Scene3dGroundBuilt *scene3dGroundBuilderTake(Scene3dGroundBuilder *builder);
void scene3dGroundBuilderGive(Scene3dGroundBuilder *builder,
                              Scene3dGroundBuilt *built);

/* How many models the builder keeps, and in how many bytes of vertices and
 * indices. */
int scene3dGroundBuilderModels(Scene3dGroundBuilder *builder, size_t *bytes);

/* The most bytes the kept models come to before those used longest ago are
 * let go, as another is kept; 0 for the builder's own cap (16 MB). Lowering
 * it lets go of models straight away. Called on the caller's thread. */
void scene3dGroundBuilderSetModelBytes(Scene3dGroundBuilder *builder,
                                       size_t most);

/* The bytes of memory the meshes of the builds not waiting or being built
 * hold, as far as they have grown, whether they are in use or not. */
size_t scene3dGroundBuilderBuildBytes(Scene3dGroundBuilder *builder);

/* Drops every build not taken, waiting for those being built, lets go of
 * the memory the meshes of every build not taken grew to, and with none left
 * in hand lets the kept models go: for when every chunk is to be built
 * again, or its models have changed. */
void scene3dGroundBuilderForget(Scene3dGroundBuilder *builder);

/* scene3dGroundBuildChunkImages on the caller's thread with the builder's
 * kept models, making any it lacks. A NULL builder is that function. */
bool scene3dGroundBuilderBuildNow(Scene3dGroundBuilder *builder,
                                  Scene3dGroundSeen *seen, Scene3dMesh *out,
                                  Scene3dGroundImages *images,
                                  const OverviewMap *om,
                                  const Scene3dAtlas *atlas,
                                  const uint8_t *heights, int chunkX,
                                  int chunkY, Scene3dGroundStyle style);

/* ---- the built-in buildings as pieces (Scene3dExport --pieces) ----
 *
 * scene3dGroundCapturePiece builds one square of a map in the miniature look
 * with every building piece given but one, and gives back what the 3D view
 * builds itself where it would take that piece: the part of the square the
 * piece stands in for, turned back to face north and laid out as a piece is
 * (scene3d_pieces.h), with the colours and weathering parts it was built
 * with. Its look and some of what it builds can be chosen. */

/* A lot's look, as the miniature look chooses one: its colours, which
 * windows and stone it has, its roof and parapet, its windows' width and how
 * grimy it is. */
typedef struct Scene3dGroundPieceLook {
  uint8_t brick[3], stone[3], roof[3], glass[3], door[3];
  int     windows;   /* 1 or 2 to a side */
  bool    course, lintels, quoins;
  int     roofKind;  /* 0 flat, 1 with tanks, 2 pitched, 3 with huts */
  float   parapet, winWide, grime;
} Scene3dGroundPieceLook;

typedef struct Scene3dGroundCapture {
  int  piece;        /* SCENE3D_PIECE_* */
  int  mx, my;       /* its square */
  int  turn;         /* the one turned so, where the square takes several;
                        -1 for the first */
  bool haveLook;     /* every lot of the map is `look` */
  Scene3dGroundPieceLook look;
  bool noCorners;    /* a building's sides built as if no corner of it stood
                        out, which corner_outer then dresses */
  int  door;         /* a building's sides: -1 as the map has them, 0 none
                        with a door, 1 every one with a door */
  bool bareRoof;     /* a flat roof built with no parapet over its surface */
  bool wholeParapet; /* a parapet's cells built as whole blocks, their outer
                        faces a little in from the wall's */
  float wreckRim;    /* over 0: a wreck's broken rim this high at every
                        corner, which a piece's _rim parts then move from */
  bool noFallenRoof; /* a wreck built with no roof come down in it */
} Scene3dGroundCapture;

/* Builds want's square of om (flat where heights is NULL) and puts in out,
 * emptied first, the piece it would take there, as a piece: x east and z
 * south 0..1 over the square, y up from its height, its footing at y -1 for
 * one that stands, y over the ground for one that lies, and a spill strip's
 * z stretched back over 0..1. The vertices keep their colours, and their tag
 * the building part they are weathered as (tag[1] 1024 plus the part, as
 * the miniature look's buildings carry it). For a corner_outer, which the 3D
 * view has no part of its own for, it is the stone of the two sides that
 * meet there: their quoins, and their course and coping round the corner.
 * False where the square takes no such piece, or memory ran out. */
bool scene3dGroundCapturePiece(Scene3dMesh *out, const OverviewMap *om,
                               const uint8_t *heights,
                               const Scene3dGroundCapture *want);

/* Builds one thing of a kind of ground cover (SCENE3D_COVER_*) as the
 * miniature look does, the variant-th of its kind, and puts it in out,
 * emptied first, as a cover piece is made (scene3d_pieces.h): its foot at
 * the origin, at the size the piece is made at. Every colour it would take
 * from the ground is built from colours[] in place: its low, tip and inner
 * colour, times its own shade. A vertex that sways is in the tuft material,
 * the rest plain. False where memory ran out. */
bool scene3dGroundCaptureCover(Scene3dMesh *out, int kind, int variant,
                               const uint8_t colours[3][3]);

/* The low, tip and inner colours a kind of ground cover is built in with
 * the built-in palette and colours, at full shade and untinted. */
void scene3dGroundCoverColours(int kind, uint8_t out[3][3]);

/* What lies on a rubble square or a base, for a tank riding over it
 * (scene3d_settle.h): square (mx, my) built by itself as a chunk built with
 * this record (NULL: with none) builds it now, with no small things on the
 * ground, and what it built there laid into a table of tops over the ground
 * as this record reads it (scene3dSettleTops). Built on the calling thread
 * with the record's model builder, so on the caller's thread. False, with
 * every top 0, for a square that is not rubble or a base (BaseRise On),
 * ground drawn from a tile sheet, or where memory ran out. */
bool scene3dGroundRubbleTopsIn(const Scene3dGroundSeen *seen,
                               const OverviewMap *om, const uint8_t *heights,
                               int mx, int my,
                               uint8_t tops[SCENE3D_SETTLE_GRID]
                                           [SCENE3D_SETTLE_GRID]);

/* A number that changes whenever that table may: the record's look,
 * buildings' rules, pieces and model builder, and the tiles, mines and
 * heights of the square, the eight round it and those along its row and
 * column as far as a wall's line is looked along. */
uint32_t scene3dGroundRubbleKeyIn(const Scene3dGroundSeen *seen,
                                  const OverviewMap *om,
                                  const uint8_t *heights, int mx, int my);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_GROUND_H */
