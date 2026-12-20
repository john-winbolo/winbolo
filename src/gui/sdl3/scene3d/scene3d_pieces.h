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
 *Name:          Scene3D Pieces
 *Filename:      scene3d_pieces.h
 *Purpose:
 *  The pieces a skin may build the 3D view's buildings,
 *  walls and damage from, and the rules a skin may give
 *  the way the buildings are laid out.
 *
 *  Pieces
 *    A piece is one model file in the skin's 3d folder,
 *    3d/build_<name>.glb, with up to nine more of the same
 *    piece, build_<name>_2.glb to build_<name>_10.glb, of
 *    which each square takes one by a hash of where it is.
 *    The variants are counted from the first up to the
 *    first that is missing. Each piece stands in for one
 *    part of what the 3D view builds itself (the table in
 *    scene3d_pieces.c), and every piece a skin does not
 *    give is built as the 3D view builds it, so a skin may
 *    give its roofs alone. Pieces are drawn in either look.
 *
 *    A piece is made for one map square: x east and z
 *    south from 0 to 1 over the square, its north west
 *    corner at the origin, and y up from the square's own
 *    height, where a building stands. Every piece faces
 *    north: a side of a building is the square's north
 *    side seen from the north, a corner is its north west
 *    corner, a wall runs east to west, and the ground
 *    builder turns it by quarter turns to where it goes.
 *    It lies within the square, or reaches a little past
 *    it as a step or a brick thrown down may, from -0.08 to
 *    1.08 each way (a spill strip from -1 to 2 along z),
 *    and from -1 to 2 up. Its parts are named as the
 *    model files' are (scene3d_gltf.h), and these names
 *    mean more on a piece:
 *      team       a part coloured by the team colour takes
 *                 the colour of the building it is part of,
 *                 in the shade the name gives: the wall's
 *                 brick, the stone of its parapet, or its
 *                 roof (each piece's own, in the table)
 *      wall, stone, roof, glass, door, foot, ruin
 *                 in place of team (masonry_stone,
 *                 plain_glass_light_20): the colour of
 *                 that class of the building's (Colour
 *                 classes, below) in the shade the name
 *                 gives, times the part's own vertex colour,
 *                 so white is the class's colour itself
 *      _rim       added to a part's name (masonry_rim,
 *                 masonry_team_rim): the highest of its points
 *                 on the piece's west side (x 0) take the
 *                 height of the broken top the square shares
 *                 there with its neighbour, and the rest above
 *                 y 0 there keep their own but stand no higher;
 *                 those on the east side (x 1) likewise. Its
 *                 points between, above SCENE3D_PIECE_RIM_FOOT,
 *                 rise or fall as its ends did, the west end's
 *                 change at x 0 running to the east end's at
 *                 x 1, and no lower than that foot; those
 *                 lower keep their own. A wreck's walls and a breach in a wall
 *                 meet their neighbours' this way.
 *      _parapet   added to a part's name: its points over
 *                 y 1.01, above a building's eaves, rise or
 *                 fall with the parapet of the building's lot
 *                 from SCENE3D_PIECE_PARAPET, the parapet the
 *                 piece is made for
 *      _if_<choice>, _not_<choice>
 *                 added to a part's name, as many as it
 *                 needs: the part is there only where the
 *                 choice holds, or does not (Choices, below)
 *      _weather_<word>
 *                 added to a part's name: how the miniature
 *                 look weathers it, where the skin weathers
 *                 its pieces (Weathering, below)
 *      _smoke     added to a part's name on a roof_chimney:
 *                 where the chimney's smoke comes from at
 *                 ultra quality, the middle of the part's
 *                 highest points; a chimney with no such
 *                 part smokes from the middle of its own
 *                 highest points (scene3d_chimney.h)
 *    These words come after the colour, in any order, and
 *    before any "_no_normal".
 *    A point below y 0 is a footing, stretched down to the
 *    lowest ground round the square, the lowest point of
 *    the piece going there. The pieces that lie on the
 *    ground (scene3dPieceLies) are laid over it instead,
 *    each point its own height over the ground under it.
 *
 *  Colour classes
 *    Each building's lot has a colour of each class, as
 *    the 3D view chooses it from the palette and the
 *    skin's colours: in the miniature look its wall's brick
 *    or render (wall, and foot and ruin with it), the stone
 *    of its sills, copings and parapets (stone), its roof,
 *    the glass of its windows and its doors' paint; in the
 *    plain look the wall, its foot, its top, the roof and a
 *    wreck's walls, and the palette's glass and red door.
 *    A part named for the wall class in masonry takes the
 *    lot's wall material too, which is plain for a lot in
 *    render.
 *
 *  Choices
 *    What a lot chose, and where the piece goes, which a
 *    part may stand on (SCENE3D_PIECE_CHOICE_LIST): two
 *    windows to a side (win2) or one, a stone course
 *    between the storeys, lintels over the windows, quoins
 *    up its corners, stains under the sills, walls in
 *    render, a pitched roof, water tanks or huts on a flat
 *    one; a wreck's wall or a breach whose west or east end
 *    stands free, a breach whose neighbour at that end
 *    stands whole, and spill at the foot of a breached wall
 *    rather than past a wreck.
 *
 *  Weathering
 *    Where a skin's [Scene3dBuildings] PieceWeathering is
 *    on, the miniature look weathers its pieces as it does
 *    its own buildings: each part as its _weather_ word
 *    says (wall, top, stone, glass, frame, door, tiles,
 *    kit, fort, breach, core, rubble or roof, as
 *    SCENE3D_PIECE_WEATHER_LIST has them), not at all for
 *    none, and with no word as its colour class says: wall
 *    and foot as a building's face (a wall's on the wall
 *    pieces, a breach's on wall_breach), stone as dressed
 *    stone (a parapet's top on the parapet pieces), roof as
 *    a flat roof or the tiles of a pitched one, glass and
 *    door as theirs. A part of no class, and every part of
 *    a wreck, of spill and of rubble with no word, is left
 *    as it is. A roof's weathering knows which of its sides
 *    have a parapet from the square it is on.
 *    PieceWeatheringAmount says how much of it shows. With
 *    PieceWeathering off, the pieces of buildings and walls
 *    are drawn as they are, and those of wrecks are scorched
 *    as the 3D view's own wrecks are.

 *
 *  Ground cover
 *    The small things on the ground, which the 3D view
 *    draws only from close by and not at all at low
 *    quality (SCENE3D_MATERIAL_TUFT), may be pieces too:
 *    3d/cover_<name>.glb and its variants, cover_<name>_2.glb
 *    to cover_<name>_10.glb, one for each kind of thing
 *    (SCENE3D_COVER_LIST): grass, a coarse tuft, a flower,
 *    a stalk gone to seed, a dock leaf, a weed, a stone, a
 *    bush, a fern, a reed, a tussock, moss, a log, a stick
 *    and a clod. Each kind a skin does not give is built as
 *    the 3D view builds it. A cover piece is made for the
 *    point it stands on: its foot at the origin, x east, z
 *    south and y up from the ground there, facing any way,
 *    for it is turned to any angle where it goes, and made
 *    at the size the 3D view's own is on the whole
 *    (scene3dCoverNominal), which it is scaled from. It
 *    reaches no more than SCENE3D_COVER_REACH from its foot
 *    and stands no taller than SCENE3D_COVER_TALLEST. A
 *    part in the tuft material sways in the wind in the
 *    miniature look; a part in any other stands still. All
 *    of it is drawn as the small things on the ground are,
 *    shrinking into the ground with distance, and its
 *    image, if it has one, is not used. Its colours come
 *    from the place it stands, by these classes in place of
 *    team (tuft_rise, plain_low_light_20):
 *      low        the kind's darker colour there: the foot
 *                 of a blade, a stone's underside, bark
 *      tip        its lighter one: a blade's tip, a stone's
 *                 top, a flower's petals
 *      rise       low at the piece's foot, tip at its top,
 *                 and between the two by its height
 *      inner      a third: a flower's middle, a log's cut
 *                 ends, a seed head's tip
 *    each times the part's own vertex colour; team is rise.
 *    [Scene3dCover] in skin.ini says how much of each kind
 *    grows, how big, how spread out and on which ground
 *    (Scene3dCover, below).
 *
 *  The layout
 *    [Scene3dBuildings] in a skin's skin.ini gives the
 *    rules the miniature look lays its buildings out by,
 *    and the plain look the ones it has (Scene3dBuildings,
 *    below). The squares that are buildings are the map's;
 *    the rules only decide what each is built as.
 *
 *  No GPU in it, so the unit tests and the tools build it.
 *********************************************************/

#ifndef SCENE3D_PIECES_H
#define SCENE3D_PIECES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The pieces, in the order of their numbers. X(key, name, colour, lies). */
#define SCENE3D_PIECE_LIST(X)                                      \
  X(FACADE_BAY,     "facade_bay",     BRICK, false)                \
  X(FACADE_DOOR,    "facade_door",    BRICK, false)                \
  X(CORNER_OUTER,   "corner_outer",   BRICK, false)                \
  X(CORNER_INNER,   "corner_inner",   BRICK, false)                \
  X(ROOF_FLAT_MID,  "roof_flat_mid",  ROOF,  false)                \
  X(PARAPET_SIDE,   "parapet_side",   STONE, false)                \
  X(PARAPET_CORNER, "parapet_corner", STONE, false)                \
  X(ROOF_PROP,      "roof_prop",      ROOF,  false)                \
  X(ROOF_PITCH_MID, "roof_pitch_mid", ROOF,  false)                \
  X(ROOF_GABLE,     "roof_gable",     BRICK, false)                \
  X(ROOF_CHIMNEY,   "roof_chimney",   BRICK, false)                \
  X(WALL_POST,      "wall_post",      BRICK, false)                \
  X(WALL_END,       "wall_end",       BRICK, false)                \
  X(WALL_STRAIGHT,  "wall_straight",  BRICK, false)                \
  X(WALL_CORNER,    "wall_corner",    BRICK, false)                \
  X(WALL_T,         "wall_t",         BRICK, false)                \
  X(WALL_CROSS,     "wall_cross",     BRICK, false)                \
  X(WALL_BREACH,    "wall_breach",    BRICK, false)                \
  X(WRECK_FLOOR,    "wreck_floor",    BRICK, false)                \
  X(WRECK_WALL,     "wreck_wall",     BRICK, false)                \
  X(WRECK_INSIDE,   "wreck_inside",   BRICK, false)                \
  X(SPILL_STRIP,    "spill_strip",    BRICK, true)                 \
  X(RUBBLE_HEAP,    "rubble_heap",    BRICK, true)                 \
  X(RUBBLE_WALL,    "rubble_wall",    BRICK, true)                 \
  X(PARAPET_HIP_W,  "parapet_hip_w",  STONE, false)                \
  X(PARAPET_HIP_E,  "parapet_hip_e",  STONE, false)                \
  X(SHOT_WALL,      "shot_wall",      BRICK, false)                \
  X(RIVER_END1,     "river_end1",     BRICK, false)                \
  X(RIVER_END2,     "river_end2",     BRICK, false)                \
  X(RIVER_END3,     "river_end3",     BRICK, false)                \
  X(RIVER_END4,     "river_end4",     BRICK, false)                \
  X(RIVER_SURROUND, "river_surround", BRICK, false)                \
  X(RIVER_SIDE1,    "river_side1",    BRICK, false)                \
  X(RIVER_SIDE2,    "river_side2",    BRICK, false)                \
  X(RIVER_ONESIDE1, "river_oneside1", BRICK, false)                \
  X(RIVER_ONESIDE2, "river_oneside2", BRICK, false)                \
  X(RIVER_ONESIDE3, "river_oneside3", BRICK, false)                \
  X(RIVER_ONESIDE4, "river_oneside4", BRICK, false)                \
  X(RIVER_CORN1,    "river_corn1",    BRICK, false)                \
  X(RIVER_CORN2,    "river_corn2",    BRICK, false)                \
  X(RIVER_CORN3,    "river_corn3",    BRICK, false)                \
  X(RIVER_CORN4,    "river_corn4",    BRICK, false)

/* The ground cover pieces (Ground cover, below), numbered on from the
 * building pieces. X(key, name, word, grounds): the piece's file name, its
 * word in a skin's [Scene3dCover] section, and the ground it grows on built
 * in, as SCENE3D_COVER_ON bits. */
#define SCENE3D_COVER_LIST(X)                                          \
  X(GRASS,   "grass",   "Grass",   SCENE3D_COVER_ON(GRASS))            \
  X(TUFT,    "tuft",    "Tuft",    SCENE3D_COVER_ON(GRASS))            \
  X(FLOWER,  "flower",  "Flower",  SCENE3D_COVER_ON(GRASS))            \
  X(SEED,    "seed",    "Seed",    SCENE3D_COVER_ON(GRASS))            \
  X(DOCK,    "dock",    "Dock",    SCENE3D_COVER_ON(GRASS))            \
  X(WEED,    "weed",    "Weed",                                        \
    SCENE3D_COVER_ON(RUBBLE) | SCENE3D_COVER_ON(ROAD) |                \
        SCENE3D_COVER_ON(PAVING))                                      \
  X(STONE,   "stone",   "Stone",                                       \
    SCENE3D_COVER_ON(GRASS) | SCENE3D_COVER_ON(FOREST) |               \
        SCENE3D_COVER_ON(ROAD) | SCENE3D_COVER_ON(CRATER))             \
  X(BUSH,    "bush",    "Bush",                                        \
    SCENE3D_COVER_ON(GRASS) | SCENE3D_COVER_ON(FOREST))                \
  X(FERN,    "fern",    "Fern",    SCENE3D_COVER_ON(FOREST))           \
  X(REED,    "reed",    "Reed",    SCENE3D_COVER_ON(SWAMP))            \
  X(TUSSOCK, "tussock", "Tussock", SCENE3D_COVER_ON(SWAMP))            \
  X(MOSS,    "moss",    "Moss",                                        \
    SCENE3D_COVER_ON(FOREST) | SCENE3D_COVER_ON(PAVING))               \
  X(LOG,     "log",     "Log",                                         \
    SCENE3D_COVER_ON(FOREST) | SCENE3D_COVER_ON(SWAMP))                \
  X(STICK,   "stick",   "Stick",   SCENE3D_COVER_ON(FOREST))           \
  X(CLOD,    "clod",    "Clod",    SCENE3D_COVER_ON(CRATER))

/* The ground ground cover grows on, a bit each. X(key, word). */
#define SCENE3D_COVER_GROUND_LIST(X) \
  X(GRASS,  "Grass")                 \
  X(SWAMP,  "Swamp")                 \
  X(FOREST, "Forest")                \
  X(RUBBLE, "Rubble")                \
  X(ROAD,   "Road")                  \
  X(CRATER, "Crater")                \
  X(PAVING, "Paving")

enum {
#define SCENE3D_COVER_GROUND_ENUM(key, word) SCENE3D_COVER_GROUND_##key,
  SCENE3D_COVER_GROUND_LIST(SCENE3D_COVER_GROUND_ENUM)
#undef SCENE3D_COVER_GROUND_ENUM
  SCENE3D_COVER_GROUNDS
};
#define SCENE3D_COVER_ON(key) (1u << SCENE3D_COVER_GROUND_##key)

typedef enum Scene3dPiece {
#define SCENE3D_PIECE_ENUM(key, name, colour, lies) SCENE3D_PIECE_##key,
  SCENE3D_PIECE_LIST(SCENE3D_PIECE_ENUM)
#undef SCENE3D_PIECE_ENUM
#define SCENE3D_COVER_PIECE_ENUM(key, name, word, grounds) \
  SCENE3D_PIECE_COVER_##key,
  SCENE3D_COVER_LIST(SCENE3D_COVER_PIECE_ENUM)
#undef SCENE3D_COVER_PIECE_ENUM
  SCENE3D_PIECES
} Scene3dPiece;

/* The kinds of ground cover, from 0, and the piece of each. */
enum {
#define SCENE3D_COVER_ENUM(key, name, word, grounds) SCENE3D_COVER_##key,
  SCENE3D_COVER_LIST(SCENE3D_COVER_ENUM)
#undef SCENE3D_COVER_ENUM
  SCENE3D_COVERS
};
#define SCENE3D_PIECE_BUILDINGS SCENE3D_PIECE_COVER_GRASS
#define SCENE3D_COVER_PIECE(kind) (SCENE3D_PIECE_BUILDINGS + (kind))

/* Whether a piece is one of ground cover, and its kind (SCENE3D_COVER_*),
 * -1 for a building's. */
bool scene3dPieceIsCover(int piece);
int scene3dPieceCoverKind(int piece);

/* The most variants of one piece. */
#define SCENE3D_PIECE_VARIANTS 10

/* The colour classes (Colour classes, above), numbered from 1; 0 is a part
 * named "team", which takes its piece's own class. X(key, word). */
#define SCENE3D_PIECE_CLASS_LIST(X) \
  X(WALL,  "wall")                  \
  X(STONE, "stone")                 \
  X(ROOF,  "roof")                  \
  X(GLASS, "glass")                 \
  X(DOOR,  "door")                  \
  X(FOOT,  "foot")                  \
  X(RUIN,  "ruin")                  \
  X(LOW,   "low")                   \
  X(TIP,   "tip")                   \
  X(RISE,  "rise")                  \
  X(INNER, "inner")                 \
  X(LEAFDARK,  "leafdark")          \
  X(LEAF,      "leaf")              \
  X(LEAFLIGHT, "leaflight")         \
  X(WOOD,      "wood")              \
  X(WOODPALE,  "woodpale")

/* The first of the classes of ground cover (Ground cover, above); a
 * building's piece takes these as its own class. */
#define SCENE3D_PIECE_CLASS_COVER SCENE3D_PIECE_CLASS_LOW
/* The classes of a skin's tree file (scene3d_skin.h, Trees): each the
 * palette's colour of that name (LeafDark, Leaf, LeafLight, Wood, WoodPale). */
#define SCENE3D_PIECE_CLASS_TREE SCENE3D_PIECE_CLASS_LEAFDARK

enum {
  SCENE3D_PIECE_CLASS_TEAM = 0,
#define SCENE3D_PIECE_CLASS_ENUM(key, word) SCENE3D_PIECE_CLASS_##key,
  SCENE3D_PIECE_CLASS_LIST(SCENE3D_PIECE_CLASS_ENUM)
#undef SCENE3D_PIECE_CLASS_ENUM
  SCENE3D_PIECE_CLASSES
};

/* What a piece's team parts take: the colour of the wall, of the stone along
 * its top, or of the roof of the building it is part of. */
#define SCENE3D_PIECE_BRICK SCENE3D_PIECE_CLASS_WALL
#define SCENE3D_PIECE_STONE SCENE3D_PIECE_CLASS_STONE
#define SCENE3D_PIECE_ROOF  SCENE3D_PIECE_CLASS_ROOF

/* The choices a part may stand on (Choices, above), each a bit of a mask
 * from 1 << 0. X(key, word). */
#define SCENE3D_PIECE_CHOICE_LIST(X) \
  X(WIN2,       "win2")              \
  X(COURSE,     "course")            \
  X(LINTELS,    "lintels")           \
  X(QUOINS,     "quoins")            \
  X(STAINS,     "stains")            \
  X(RENDER,     "render")            \
  X(PITCHED,    "pitched")           \
  X(TANKS,      "tanks")             \
  X(HUTS,       "huts")              \
  X(WEST_END,   "west_end")          \
  X(EAST_END,   "east_end")          \
  X(WEST_WHOLE, "west_whole")        \
  X(EAST_WHOLE, "east_whole")        \
  X(BREACH,     "breach")

enum {
#define SCENE3D_PIECE_CHOICE_ENUM(key, word) SCENE3D_PIECE_CHOICE_AT_##key,
  SCENE3D_PIECE_CHOICE_LIST(SCENE3D_PIECE_CHOICE_ENUM)
#undef SCENE3D_PIECE_CHOICE_ENUM
  SCENE3D_PIECE_CHOICES
};
#define SCENE3D_PIECE_CHOICE(key) (1u << SCENE3D_PIECE_CHOICE_AT_##key)

/* The weathering words (Weathering, above), numbered from 1, and the part of
 * a building each weathers as (U_PART_* in scene3d_ground.c and
 * scene3d.frag.hlsl), 0 for none. X(key, word, part). */
#define SCENE3D_PIECE_WEATHER_LIST(X) \
  X(NONE,   "none",   0)              \
  X(WALL,   "wall",   1)              \
  X(TOP,    "top",    2)              \
  X(STONE,  "stone",  3)              \
  X(GLASS,  "glass",  4)              \
  X(FRAME,  "frame",  5)              \
  X(DOOR,   "door",   6)              \
  X(TILES,  "tiles",  8)              \
  X(KIT,    "kit",    9)              \
  X(FORT,   "fort",   10)             \
  X(BREACH, "breach", 12)             \
  X(CORE,   "core",   13)             \
  X(RUBBLE, "rubble", 14)             \
  X(ROOF,   "roof",   16)

enum {
  SCENE3D_PIECE_WEATHER_UNNAMED = 0,
#define SCENE3D_PIECE_WEATHER_ENUM(key, word, part) SCENE3D_PIECE_WEATHER_##key,
  SCENE3D_PIECE_WEATHER_LIST(SCENE3D_PIECE_WEATHER_ENUM)
#undef SCENE3D_PIECE_WEATHER_ENUM
  SCENE3D_PIECE_WEATHERS
};

/* The foot of a _rim part, its plinth, which stays where it is as the
 * rest of it meets its neighbours. */
#define SCENE3D_PIECE_RIM_FOOT 0.12f

/* The parapet a piece is made for, which a _parapet part's points over the
 * eaves rise from with the lot's own. */
#define SCENE3D_PIECE_PARAPET 0.10f

/* What a piece's part names say beyond its material and colour (Pieces,
 * above). */
typedef struct Scene3dPiecePart {
  int      colourClass; /* SCENE3D_PIECE_CLASS_*, for a coloured part */
  bool     rim;
  bool     parapet;
  bool     smoke;
  uint32_t ifMask;      /* SCENE3D_PIECE_CHOICE bits that must hold */
  uint32_t notMask;     /* and that must not */
  int      weather;     /* SCENE3D_PIECE_WEATHER_*, UNNAMED for none */
} Scene3dPiecePart;

/* Takes the piece's words (_rim, _parapet, _smoke, _if_, _not_ and _weather_) off the
 * end of a part's name, which is lower case and ends there, into part, whose
 * colourClass is left alone. */
void scene3dPiecePartWords(char *name, Scene3dPiecePart *part);

/* The class a colour word names: SCENE3D_PIECE_CLASS_TEAM for "team", a
 * class for its word, and -1 for any other. The word runs for len chars. */
int scene3dPieceClassOfWord(const char *word, size_t len);

/* A class's word, "team" for SCENE3D_PIECE_CLASS_TEAM; NULL for none. */
const char *scene3dPieceClassName(int colourClass);

/* A choice's word, by its bit's place, and a weathering's; NULL for none. */
const char *scene3dPieceChoiceName(int at);
const char *scene3dPieceWeatherName(int weather);

/* The building part a weathering word weathers as (U_PART_*), 0 for none. */
int scene3dPieceWeatherPart(int weather);

/* How a piece's part with no _weather_ word is weathered, by its colour
 * class (SCENE3D_PIECE_CLASS_*, or SCENE3D_PIECE_CLASSES for a part of no
 * class): SCENE3D_PIECE_WEATHER_NONE where it is left as it is (Weathering,
 * above). */
int scene3dPieceWeatherOf(int piece, int colourClass);

/* Whether a part with these choices shows where `choices` hold. */
bool scene3dPieceShows(uint32_t ifMask, uint32_t notMask, uint32_t choices);

/* A piece's name, as its file has it ("facade_bay"); NULL for none. */
const char *scene3dPieceName(int piece);

/* What a piece's team parts take: SCENE3D_PIECE_BRICK and the rest. */
int scene3dPieceColour(int piece);

/* Whether a piece lies on the ground, each point over the ground under it,
 * rather than standing at its square's height. */
bool scene3dPieceLies(int piece);

/* The file of a variant (0 the first, build_<name>.glb) of a piece, under
 * the skin's 3d folder: "3d/build_facade_bay_2.glb", and for ground cover
 * "3d/cover_reed_2.glb". False where there is no such piece or variant or out
 * is too small. */
bool scene3dPieceFile(int piece, int variant, char *out, int size);

/* The most triangles one building piece (build_*.glb) may have, and one
 * ground cover piece (cover_*.glb). A piece is added to a chunk's mesh for
 * every square of the chunk's 16 by 16 it stands on: a wall square takes one
 * piece, a building square no more than 18 (four facades, four corners, the
 * roof, eight parapet cells and a roof prop; fewer with a pitched roof), and a
 * square of cover a few dozen at the greatest density. The skins shipped with
 * the game and their generators have at most 2,846 triangles in a building
 * piece (the alien skin's wall_cross) and 160 in a cover piece (its
 * tussock). */
#define SCENE3D_PIECE_TRIS_MAX       4096u
#define SCENE3D_COVER_PIECE_TRIS_MAX 256u

/* SCENE3D_COVER_PIECE_TRIS_MAX for a cover piece, SCENE3D_PIECE_TRIS_MAX for
 * any other. */
uint32_t scene3dPieceTrisMax(int piece);

/* Whether a piece's mesh lies inside its square as a piece must (Pieces,
 * above) and has no more triangles than a building piece may. False, with
 * *reason (when not NULL) saying why, where it does not or is empty or not
 * finite. */
bool scene3dPieceSizeCheck(const Scene3dMesh *m, const char **reason);

/* The same for a given piece: a spill strip, which is squeezed into a strip
 * of ground as narrow as a sixth of a square, may reach from -1 to 2 along
 * z, as what is strewn there may lie past it; a cover piece reaches no
 * further than SCENE3D_COVER_REACH from its foot each way, stands from
 * -0.1 to SCENE3D_COVER_TALLEST (Ground cover, above) and has no more than
 * SCENE3D_COVER_PIECE_TRIS_MAX triangles. */
bool scene3dPieceSizeCheckOf(int piece, const Scene3dMesh *m,
                             const char **reason);

/* How many variants of each piece a skin gives, 0 for a piece it does not
 * give: the ground builds those itself. Zeroed whole for none. */
typedef struct Scene3dPieceSet {
  uint8_t variants[SCENE3D_PIECES];
} Scene3dPieceSet;

/* Whether a set gives any piece. NULL gives none. */
bool scene3dPieceSetAny(const Scene3dPieceSet *set);

/* The rules buildings are laid out by ([Scene3dBuildings] in a skin's
 * skin.ini). Every entry holds a value inside its range (SCENE3D_BUILD_*);
 * the built-in values are the ones the 3D view lays its buildings out by with
 * no skin. Zeroed whole first, so that two compare by their bytes.
 *   lotSizeMin, lotSizeMax  how many squares a lot of the miniature look
 *                 may run each way: every lotSizeMax-th column and row of
 *                 the map starts a new lot, and no lot is narrower than
 *                 lotSizeMin. The squares of one lot share their brick,
 *                 roof and windows.
 *   lotSplit      one column (and row) in lotSplit starts a new lot
 *                 between those; 1 makes each square a lot of its own
 *                 where lotSizeMin lets it.
 *   flatRoofs, tankRoofs, pitchedRoofs, hutRoofs
 *                 the shares of the lots of the miniature look that have a
 *                 flat roof, a flat roof with water tanks, a pitched roof
 *                 and a flat roof with huts over the stairs, out of their
 *                 sum. All 0 is all flat.
 *   wallRun       how long a line of building one square thick must run to
 *                 be a wall in the miniature look, not a row of houses.
 *   storeys       how many storeys a building of the miniature look is,
 *                 each a row of windows: the building's height is the
 *                 game's, shared out among them.
 *   doors         one side in `doors` of a building of the miniature look
 *                 that looks out over open ground has a door, and one more
 *                 in `doors` over a road; 0 for none.
 *   chimneys      one pitched roof square in `chimneys` has a chimney; 0
 *                 for none.
 *   roofProps     how many flat roof squares in eight have something on
 *                 them, a vent, plant or a skylight, in the miniature look
 *                 (water tanks and huts go with their roofs); and in the
 *                 plain look one roof square in five for 1 to 4, two in
 *                 five for 5 to 8 and none for 0.
 *   rubbleSpill   how far, in squares, broken brick lies out past the side
 *                 of a wreck, and the bank at the foot of a breached wall
 *                 to that share of its built-in reach.
 *   rubbleAmount  how many loose pieces lie on rubble and round wrecks and
 *                 breaches, times the built-in number.
 *   pieceWeathering
 *                 1 where the miniature look weathers a skin's pieces as
 *                 their parts say (Weathering, above), 0 where it draws
 *                 them as they are.
 *   pieceWeatheringAmount
 *                 how much of that weathering shows, 0 none to 1 as much
 *                 as on the 3D view's own buildings.
 *   chimneySmoke  the share of the chimneys that smoke at ultra quality
 *                 (scene3d_chimney.h), 0 none to 1 every one.
 *   roofRim       how wide, in squares, the strip along a flat roof's open
 *                 side is: the parapet of the 3D view's own buildings, and
 *                 the ground a skin's parapet pieces stand on, the roof
 *                 itself lying inside it.
 *   roofTones     how much a flat roof's colour changes from one block of
 *                 squares to the next, 0 none (one even colour, so only
 *                 the light makes it lighter or darker) to 1 the built-in.
 *                 */
typedef struct Scene3dBuildings {
  int32_t lotSizeMin;
  int32_t lotSizeMax;
  int32_t lotSplit;
  int32_t flatRoofs;
  int32_t tankRoofs;
  int32_t pitchedRoofs;
  int32_t hutRoofs;
  int32_t wallRun;
  int32_t storeys;
  int32_t doors;
  int32_t chimneys;
  int32_t roofProps;
  float   rubbleSpill;
  float   rubbleAmount;
  int32_t pieceWeathering;
  float   pieceWeatheringAmount;
  float   chimneySmoke;
  float   roofRim;
  float   roofTones;
} Scene3dBuildings;

/* The ranges, and the built-in values. */
#define SCENE3D_BUILD_LOT_MIN        1
#define SCENE3D_BUILD_LOT_MAX        8
#define SCENE3D_BUILD_LOT_SIZE_MIN   1   /* built-in lotSizeMin */
#define SCENE3D_BUILD_LOT_SIZE_MAX   4   /* built-in lotSizeMax */
#define SCENE3D_BUILD_SPLIT_MIN      1
#define SCENE3D_BUILD_SPLIT_MAX      16
#define SCENE3D_BUILD_SPLIT          3
#define SCENE3D_BUILD_SHARE_MIN      0
#define SCENE3D_BUILD_SHARE_MAX      16
#define SCENE3D_BUILD_FLAT_ROOFS     3
#define SCENE3D_BUILD_TANK_ROOFS     1
#define SCENE3D_BUILD_PITCHED_ROOFS  2
#define SCENE3D_BUILD_HUT_ROOFS      2
#define SCENE3D_BUILD_WALL_RUN_MIN   2
#define SCENE3D_BUILD_WALL_RUN_MAX   9
#define SCENE3D_BUILD_WALL_RUN       5
#define SCENE3D_BUILD_STOREYS_MIN    1
#define SCENE3D_BUILD_STOREYS_MAX    4
#define SCENE3D_BUILD_STOREYS        2
#define SCENE3D_BUILD_ODDS_MIN       0
#define SCENE3D_BUILD_ODDS_MAX       12
#define SCENE3D_BUILD_DOORS          3
#define SCENE3D_BUILD_CHIMNEYS       3
#define SCENE3D_BUILD_PROPS_MIN      0
#define SCENE3D_BUILD_PROPS_MAX      8
#define SCENE3D_BUILD_PROPS          4
#define SCENE3D_BUILD_SPILL_MIN      0.0f
#define SCENE3D_BUILD_SPILL_MAX      0.45f
#define SCENE3D_BUILD_SPILL          0.15f
#define SCENE3D_BUILD_AMOUNT_MIN     0.0f
#define SCENE3D_BUILD_AMOUNT_MAX     3.0f
#define SCENE3D_BUILD_AMOUNT         1.0f
#define SCENE3D_BUILD_WEATHER_MIN    0
#define SCENE3D_BUILD_WEATHER_MAX    1
#define SCENE3D_BUILD_WEATHER        0
#define SCENE3D_BUILD_WEATHERING_MIN 0.0f
#define SCENE3D_BUILD_WEATHERING_MAX 1.0f
#define SCENE3D_BUILD_WEATHERING     1.0f
#define SCENE3D_BUILD_SMOKE_MIN      0.0f
#define SCENE3D_BUILD_SMOKE_MAX      1.0f
#define SCENE3D_BUILD_SMOKE          0.25f
#define SCENE3D_BUILD_RIM_MIN        0.05f
#define SCENE3D_BUILD_RIM_MAX        0.5f

/* A building piece's vertex whose u is this or more (far past any image's
 * own) is marked as brick: with the skin's WallBricks On, the 3D view lays
 * the piece's image on its face by where the face lies in the world, so
 * that the image's pattern runs on from one piece to the next (see
 * docs/SKINS_3D.md, WallBricks). With it Off, or with a 3D view that knows
 * nothing of it, the image repeats every 1.0, so u less this is the place
 * the face takes. 512 is a whole number of repeats, and positive, as a
 * coordinate below 0 is none; under SCENE3D_GLTF_READ_UV_MAX. */
#define SCENE3D_PIECE_BRICK_U        512.0f
#define SCENE3D_BUILD_RIM            0.12f
#define SCENE3D_BUILD_TONES_MIN      0.0f
#define SCENE3D_BUILD_TONES_MAX      1.0f
#define SCENE3D_BUILD_TONES          1.0f

/* The built-in rules, zeroed whole first; and the same as a constant. */
void scene3dBuildingsBuiltIn(Scene3dBuildings *out);
extern const Scene3dBuildings kScene3dBuildingsBuiltIn;

/* Whether rules are the built-in ones. NULL is. */
bool scene3dBuildingsIsBuiltIn(const Scene3dBuildings *b);

/* Holds every entry to its range, and lotSizeMin to no more than
 * lotSizeMax. */
void scene3dBuildingsHold(Scene3dBuildings *b);

/* How a skin's ground cover grows ([Scene3dCover] in its skin.ini), each
 * kind on its own (Ground cover, above). Every entry holds a value inside
 * its range (SCENE3D_COVER_*); the built-in values are the ones the 3D view
 * scatters its small things by with no skin. Zeroed whole first, so that two
 * compare by their bytes.
 *   density  how many there are, times the built-in number: where several
 *            stand on a square that many times as many, and where one
 *            stands now and then that many times as often, at most always
 *   size     how big each is, times the built-in size; none is ever drawn
 *            taller than SCENE3D_COVER_TALLEST
 *   spread   how far from the middle of its square each stands, times the
 *            built-in: 0 gathers them all in the middle
 *   grounds  the ground it grows on, SCENE3D_COVER_ON bits; on ground the
 *            built-in has none of it on, it stands at places of its own,
 *            density times scene3dCoverRate to a square */
typedef struct Scene3dCoverRule {
  float    density;
  float    size;
  float    spread;
  uint32_t grounds;
} Scene3dCoverRule;

typedef struct Scene3dCover {
  Scene3dCoverRule kind[SCENE3D_COVERS];
} Scene3dCover;

/* The ranges. A density over the top would hide nothing a tank could not
 * already be seen behind, but it is held there so that a square of cover
 * stays a few things on the ground. */
#define SCENE3D_COVER_DENSITY_MIN 0.0f
#define SCENE3D_COVER_DENSITY_MAX 3.0f
#define SCENE3D_COVER_SIZE_MIN    0.25f
#define SCENE3D_COVER_SIZE_MAX    2.0f
#define SCENE3D_COVER_SPREAD_MIN  0.0f
#define SCENE3D_COVER_SPREAD_MAX  1.5f
/* The tallest any ground cover stands, a skin's piece or the built-in at
 * any size, in squares: well under a tank's hull, so that no cover can hide
 * a tank (SCENE3D_TANK_HEIGHT is 0.40 to the turret's roof). A cover piece
 * reaches at most SCENE3D_COVER_REACH from its foot either way. */
#define SCENE3D_COVER_TALLEST     0.30f
#define SCENE3D_COVER_REACH       0.45f

/* The built-in ways, zeroed whole first; and the same as a constant. */
void scene3dCoverBuiltIn(Scene3dCover *out);
extern const Scene3dCover kScene3dCoverBuiltIn;

/* Whether ways are the built-in ones. NULL is. */
bool scene3dCoverIsBuiltIn(const Scene3dCover *c);

/* Holds every entry to its range, and grounds to the ones there are. */
void scene3dCoverHold(Scene3dCover *c);

/* A kind's word in [Scene3dCover] ("Grass"), a ground's ("Swamp"), and the
 * ground a kind grows on built in; NULL and 0 for none. */
const char *scene3dCoverWord(int kind);
const char *scene3dCoverGroundWord(int ground);
uint32_t scene3dCoverGroundsBuiltIn(int kind);

/* How many of a kind stand on a square of ground it grows on only by a
 * skin's word, at a density of 1: about as many as the built-in has on the
 * ground it grows on. */
float scene3dCoverRate(int kind);

/* The size a kind's piece is made at, in squares: the height of its
 * tallest blade, or the radius of a stone, a bush, moss or a tussock, or
 * half a log's or a stick's length, as the 3D view builds it on the whole.
 * A piece is drawn at the size of the thing it stands in for over this. */
float scene3dCoverNominal(int kind);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_PIECES_H */
