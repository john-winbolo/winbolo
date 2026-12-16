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
 * Name:          skin_scene3d.h
 * Purpose:
 *   The [Scene3d] section of a skin's skin.ini: the colours
 *   of the 3D view's world, how often its ground images
 *   repeat, where things are put on the skin's tank, boat
 *   and base, and the marks in the sky. skin_source.c reads it into
 *   SkinInfo with the rest of the ini; a program with no
 *   skin source, such as Scene3dShot, reads it from the
 *   ini's text with skinScene3dParseIni. Plain C over SDL's
 *   string calls, with nothing of the skin source in it.
 *
 *   What each entry colours or places, and the built-in it
 *   replaces, belong to the 3D view (scene3d/scene3d_look.h).
 *********************************************************/

#ifndef SKIN_SCENE3D_H
#define SKIN_SCENE3D_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scene3d/scene3d_palette_names.h"
#include "scene3d/scene3d_pieces.h"

#ifdef __cplusplus
extern "C" {
#endif

/* An absent colour, in [MapPalette] and [Scene3d]. Each entry stands on its
   own: a skin that names three colours gets those three and the built-in
   rest. */
#define SKIN_COLOUR_NONE (-1)

/* An absent number in [Scene3d]. Every number there is held to a range whose
   low end is above this, so a number is set exactly when it is more than
   SKIN_NUMBER_NONE. */
#define SKIN_NUMBER_NONE (-1.0f)
#define SKIN_NUMBER_SET(n) ((n) > SKIN_NUMBER_NONE)

/* An absent word entry in [Scene3d] (Look, FocusBlur). */
#define SKIN_CHOICE_NONE    (-1)

/* The look a skin gives the 3D view's world (Look in [Scene3d]): one of the
   built-in looks, by name. The quality the player chooses only decides how
   much of it is drawn. Absent is the plain look. */
#define SKIN_LOOK_NONE      SKIN_CHOICE_NONE
#define SKIN_LOOK_PLAIN     0   /* "Plain": block buildings, the built-in
                                   models and colours */
#define SKIN_LOOK_MINIATURE 1   /* "Miniature": a painted tabletop model */

/* A switch in [Scene3d] (PaletteSky, BaseFlagDeadLowered), and the built-in
   trees a skin picks (Trees). */
#define SKIN_SWITCH_OFF     0
#define SKIN_SWITCH_ON      1
/* Grid's third word, after Off and On: "Light", the player's setting
   decides, and the line is drawn as On draws it. */
#define SKIN_GRID_LIGHT     2
#define SKIN_TREES_PLAIN    0   /* "Plain": the plain look's round trees */
#define SKIN_TREES_FIRS     1   /* "Firs": the miniature look's firs */
/* How many trees a forest square has (TreePlanting): two or three, each put,
   sized, turned and picked a little differently, or one, the skin's first,
   in the middle of every square. Absent is mixed. */
#define SKIN_PLANTING_MIXED  0  /* "Mixed" */
#define SKIN_PLANTING_SINGLE 1  /* "Single" */
#define SKIN_PLANTING_TILE   2  /* "Tile": Single, each square's tree the
                                   kind its 2D forest tile picks */
/* How the builder comes down to the ground (BuilderLanding): under his
   parachute, which falls in round him, or on a craft that hovers down, sets
   him down and rises away. Absent is the parachute. */
#define SKIN_LANDING_CANOPY 0   /* "Canopy" */
#define SKIN_LANDING_HOVER  1   /* "Hover" */

/* The ranges the numbers of [Scene3d] are held to. HazeDistance stops at
   1.5 because the 3D view draws the ground out to about 46 squares round what
   it looks at, and its haze, laid half as far again as it is built, is still
   complete inside that. */
#define SKIN_SCENE3D_SHADOW_MIN         0.0f
#define SKIN_SCENE3D_SHADOW_MAX         1.0f
#define SKIN_SCENE3D_HAZE_DISTANCE_MIN  0.25f
#define SKIN_SCENE3D_HAZE_DISTANCE_MAX  1.5f
/* How many squares one copy of a ground image may cover (GrassRepeat and the
   rest): from an eighth of a square, past which a copy is finer than the
   closest camera shows, to sixteen, a whole chunk of the map. */
#define SKIN_SCENE3D_REPEAT_MIN         0.125f
#define SKIN_SCENE3D_REPEAT_MAX         16.0f
/* Where the 3D view puts things on a skin's tank, boat and base (TankMuzzle-
   Height and the rest), in squares. Each range is the room the size check
   leaves a model of that kind (scene3dGltfSizeCheck): a tank reaches at most
   0.5 up, 0.8 ahead of its middle and 0.64 behind it, and 0.47 to either
   side; a boat's deck is at most about 0.22 over the waterline. Ahead and
   Right are signed: a point behind the middle is a negative Ahead, one on the
   left a negative Right. Aerial and Exhaust are 1 for there being one and 0
   for none; anything from 0.5 up is 1. */
#define SKIN_SCENE3D_TANK_HEIGHT_MIN    0.0f
#define SKIN_SCENE3D_TANK_HEIGHT_MAX    0.6f
#define SKIN_SCENE3D_TANK_AHEAD_MIN     (-0.8f)
#define SKIN_SCENE3D_TANK_AHEAD_MAX     0.8f
#define SKIN_SCENE3D_TANK_RIGHT_MIN     (-0.5f)
#define SKIN_SCENE3D_TANK_RIGHT_MAX     0.5f
#define SKIN_SCENE3D_SWITCH_MIN         0.0f
#define SKIN_SCENE3D_SWITCH_MAX         1.0f
#define SKIN_SCENE3D_BOAT_DECK_MIN      0.0f
#define SKIN_SCENE3D_BOAT_DECK_MAX      0.3f
#define SKIN_SCENE3D_BEAM_FOOT_MIN      0.0f
#define SKIN_SCENE3D_BEAM_FOOT_MAX      1.0f
/* How big a tank's flag is drawn (TankFlagScale), times the size the look
   gives it: from a quarter, still a flag on the whip, to three times, a
   flag about a square long. */
#define SKIN_SCENE3D_FLAG_SCALE_MIN     0.25f
#define SKIN_SCENE3D_FLAG_SCALE_MAX     3.0f
/* The marks in the sky due north and due south (NorthMarkSize and the rest).
   A size is how wide the mark looks, in degrees; a glow is how strong the
   glow round it is, 1 being the built-in sun's; the height is how far above
   the horizon both stand, in degrees (NorthMarkHeight and SouthMarkHeight
   each set one mark's own, in the same range), low enough at the bottom to be clear of
   the ground's haze and at the top still in reach of a camera tipped up.
   SkyBrightening is how much brighter the sky is due north than overhead
   and how much darker due south, 0 for none; CloudsEast how far the clouds
   gather into the eastern sky, 0 for spread evenly and 1 for none outside
   it. CloudsSouth is how far the sky takes the south-cloud layout in place
   of its own clouds, 0 for none and 1 for all of it: the south all cloud,
   the north clear, the east a smooth fade from white in the south to the
   sky's blue in the north, the west clear blue with more clouds the further
   south, each side even from north to south, and the south mark seen
   through thinned cloud. SunBearing is the way round the light comes from, in degrees
   clockwise from north (the built-in is 325, north-west). SkyMarkBearing
   turns the marks round the sky: the north mark (the sun) stands that many
   degrees clockwise from north, and the south mark opposite it (the
   built-in is 0, the sun due north); it takes the same range. SkyBearing
   turns the sky's own layout round (its clouds, the bank low in the east,
   the south-cloud layout and the brightening), in the same range: what is
   due north in the built-in sky then stands that many degrees clockwise
   from north. The marks are turned by SkyMarkBearing alone. A mark may
   stand as high as the light can come from (SunHeight), so the sun can
   stand where the light comes from. */
#define SKIN_SCENE3D_MARK_SIZE_MIN      0.5f
#define SKIN_SCENE3D_MARK_SIZE_MAX      12.0f
#define SKIN_SCENE3D_MARK_GLOW_MIN      0.0f
#define SKIN_SCENE3D_MARK_GLOW_MAX      3.0f
#define SKIN_SCENE3D_MARK_HEIGHT_MIN    1.0f
#define SKIN_SCENE3D_MARK_HEIGHT_MAX    85.0f
#define SKIN_SCENE3D_BRIGHTENING_MIN    0.0f
#define SKIN_SCENE3D_BRIGHTENING_MAX    0.5f
#define SKIN_SCENE3D_CLOUDS_EAST_MIN    0.0f
#define SKIN_SCENE3D_CLOUDS_EAST_MAX    1.0f
#define SKIN_SCENE3D_CLOUDS_SOUTH_MIN   0.0f
#define SKIN_SCENE3D_CLOUDS_SOUTH_MAX   1.0f
#define SKIN_SCENE3D_SUN_BEARING_MIN    0.0f
#define SKIN_SCENE3D_SUN_BEARING_MAX    360.0f
/* SunHeight: how high over the horizon the light comes from, in degrees
   (the built-in is about 53). */
#define SKIN_SCENE3D_SUN_HEIGHT_MIN     10.0f
#define SKIN_SCENE3D_SUN_HEIGHT_MAX     85.0f
/* SunCurve: the power the sun's share is raised to about level ground's
   own (1 plain light, the built-in). */
#define SKIN_SCENE3D_SUN_CURVE_MIN      1.0f
#define SKIN_SCENE3D_SUN_CURVE_MAX      4.0f
/* The view's dim and blurs a skin recommends, which the player may take as
   their own in Settings; the view always draws the player's: SightDim, how
   much ground out of sight is dimmed, 0 to 1 (1 the built-in), FocusBlur by
   name (TopAndBottom, Off, Depth, Band, Close, in the order of
   SCENE3D_FOCUS_*), FocusBlurStrength 0 to 2 (1 its own) and SightBlur, how
   much ground out of sight is blurred, 0 to 2. */
#define SKIN_SCENE3D_FOCUS_STRENGTH_MIN 0.0f
#define SKIN_SCENE3D_FOCUS_STRENGTH_MAX 2.0f
#define SKIN_SCENE3D_SIGHT_DIM_MIN      0.0f
#define SKIN_SCENE3D_SIGHT_DIM_MAX      1.0f
#define SKIN_SCENE3D_SIGHT_BLUR_MIN     0.0f
#define SKIN_SCENE3D_SIGHT_BLUR_MAX     2.0f
#define SKIN_SCENE3D_SHORE_BAND_MIN     0.0f
#define SKIN_SCENE3D_SHORE_BAND_MAX     2.0f
/* SeaDotsShallow and SeaDotsDeep: how far under the water's surface the
   deep sea's dots lie, in squares, each dot at its own depth between the
   two; absent, they stand at the surface as built in. */
#define SKIN_SCENE3D_SEA_DOTS_DEPTH_MIN 0.0f
#define SKIN_SCENE3D_SEA_DOTS_DEPTH_MAX 2.5f
/* WaterOpacity: how much of what lies under it the deepest water hides. */
#define SKIN_SCENE3D_WATER_OPACITY_MIN 0.05f
#define SKIN_SCENE3D_WATER_OPACITY_MAX 0.93f
/* SeaBedDepth, RiverBedDepth and SeaDrop, in squares. */
#define SKIN_SCENE3D_BED_DEPTH_MIN 0.05f
#define SKIN_SCENE3D_BED_DEPTH_MAX 8.0f
/* WaterAbsorption: how fast what lies under the sea darkens, per square
   of depth. */
#define SKIN_SCENE3D_WATER_ABSORPTION_MIN 0.01f
#define SKIN_SCENE3D_WATER_ABSORPTION_MAX 8.0f
/* BankSlope: with WaterTile On, how far from the land a bank runs down to
   its bed's full depth, in squares. */
#define SKIN_SCENE3D_BANK_SLOPE_MIN 0.18f
#define SKIN_SCENE3D_BANK_SLOPE_MAX 1.0f
/* WaterRipples: how much of the water's ripples, glints and blotches show,
   0 for a plain flat surface, 1 as built in. */
#define SKIN_SCENE3D_WATER_RIPPLES_MIN 0.0f
#define SKIN_SCENE3D_WATER_RIPPLES_MAX 1.0f
/* RiverOpacity: past WaterOpacity's most, up to 1, a river's water goes
   solid all the way to its banks. */
#define SKIN_SCENE3D_RIVER_OPACITY_MAX 1.0f
/* RiverEdge and RiverBankWet: from none to all. BankSteps: how many steps
   a river's bed goes down in, 0 for none. */
#define SKIN_SCENE3D_RIVER_SHARE_MIN 0.0f
#define SKIN_SCENE3D_RIVER_SHARE_MAX 1.0f
#define SKIN_SCENE3D_BANK_STEPS_MIN 0.0f
#define SKIN_SCENE3D_BANK_STEPS_MAX 16.0f
#define SKIN_SCENE3D_SEA_DROP_MIN 0.0f
#define SKIN_SCENE3D_SEA_DROP_MAX 1.0f
#define SKIN_SCENE3D_REVEAL_SPEED_MIN   0.25f
#define SKIN_SCENE3D_REVEAL_SPEED_MAX   10.0f

/* [Scene3d] section of skin.ini. Each colour is 0xRRGGBB or SKIN_COLOUR_NONE,
   each number a value inside its range or SKIN_NUMBER_NONE. Every field is
   four bytes, colours int32_t and numbers float. The world's colours come
   first, then how often each ground image repeats, then where things are put
   on the models. */
typedef struct SkinScene3d {
    /* The sky. */
    int32_t skyTop;        /* the sky overhead */
    int32_t skyHorizon;    /* the sky at the horizon */
    int32_t clouds;        /* the clouds */
    int32_t farSea;        /* the sea beyond the map */
    /* The light. */
    int32_t sun;           /* sunlight */
    int32_t skyLight;      /* the light of the open sky, on every face */
    float   shadow;        /* how much of the sun a shadow takes away */
    /* The haze. */
    int32_t haze;          /* what the distance fades into */
    float   hazeDistance;  /* how far off the haze is, times the built-in */
    /* Water. */
    int32_t river;
    int32_t deepSea;
    int32_t foam;          /* white water: shores, bow waves, wakes */
    int32_t shore;         /* the sand along a shore */
    int32_t riverBed;
    int32_t seaBed;
    int32_t seaDots;       /* the 2D deep sea's dots, as small bumps on the
                              water; none when not given */
    /* Ground, one per terrain family. */
    int32_t grass;
    int32_t swamp;
    int32_t rubble;
    int32_t crater;        /* the ground of a crater square */
    int32_t craterFloor;
    int32_t craterRim;
    int32_t road;
    int32_t roadLines;
    int32_t paving;
    int32_t kerb;
    int32_t basePad;
    int32_t forestFloor;
    int32_t forestShade;   /* the shade under a forest's crowns */
    int32_t rock;          /* a cliff's face */
    int32_t rockFoot;      /* the dark foot of a cliff */
    int32_t earth;         /* a low step between two levels */
    /* Buildings and bridges. */
    int32_t wall;
    int32_t wallFoot;
    int32_t wallTop;
    int32_t roof;
    int32_t halfWall;
    int32_t halfWallTop;
    int32_t bridgeEdge;
    int32_t bridgeRail;
    int32_t bridgePier;
    /* What is not in sight. */
    int32_t remembered;    /* multiplies remembered ground */
    int32_t unseen;        /* ground never seen */
    /* How many squares one copy of each ground image (3d/ground_<name>.png)
       covers each way, in the order of the 3D view's surfaces
       (Scene3dGroundSurface). */
    float   grassRepeat;
    float   swampRepeat;
    float   rubbleRepeat;
    float   craterRepeat;
    float   forestFloorRepeat;
    float   shoreRepeat;
    float   rockRepeat;
    float   roadRepeat;
    float   pavingRepeat;
    float   kerbRepeat;
    float   basePadRepeat;
    float   wallRepeat;
    float   wallTopRepeat;
    float   roofRepeat;
    float   halfWallRepeat;
    float   halfWallTopRepeat;
    float   bridgeDeckRepeat;
    float   bridgeRailRepeat;
    float   bridgePierRepeat;
    float   roadSolidRepeat;
    /* Where the 3D view puts things on the skin's models, in squares from
       the middle of the ground under the model (Scene3dFixedPoints in
       scene3d/scene3d_models.h). */
    float   tankMuzzleHeight;  /* the barrel's centre line */
    float   tankMuzzleAhead;   /* the end of the barrel */
    float   tankAerial;        /* 1 with an aerial, 0 without */
    float   tankAerialRight;   /* the aerial's foot */
    float   tankAerialAhead;
    float   tankAerialFoot;
    float   tankExhaust;       /* 1 with exhaust, 0 without */
    float   tankExhaustRight;  /* each pipe, this far either side */
    float   tankExhaustAhead;
    float   tankExhaustHeight;
    float   tankSmokeAhead;    /* where a damaged tank's smoke rises */
    float   tankSmokeHeight;
    float   boatDeckHeight;    /* where a tank stands on a boat */
    float   baseBeamFoot;      /* where a base's beam of light starts */
    float   tankFlagScale;     /* how big a tank's flag is, times the look's */
    /* The sky's marks and the way round: the mark due north (built in, the
       sun) and the mark due south (built in, a pale moon), how the sky
       brightens from south to north, and how the clouds gather in the
       east. */
    int32_t northMark;         /* the north mark's colour */
    float   northMarkSize;
    float   northMarkGlow;
    int32_t southMark;         /* the south mark's colour */
    float   southMarkSize;
    float   southMarkGlow;
    float   skyMarkHeight;     /* both marks' height over the horizon */
    /* One mark's own height (NorthMarkHeight, SouthMarkHeight), in place of
       SkyMarkHeight for that mark, or absent. */
    float   northMarkHeight;
    float   southMarkHeight;
    float   skyBrightening;
    float   cloudsEast;
    float   cloudsSouth;
    float   sunBearing;
    float   sunHeight;
    float   sunCurve;
    float   skyMarkBearing;
    float   skyBearing;
    /* The look of the world: SKIN_LOOK_*, or SKIN_LOOK_NONE. */
    int32_t look;
    /* The view's blurs and dim the skin recommends: the focus blur
       (SCENE3D_FOCUS_* or SKIN_CHOICE_NONE), its strength, and the blur and
       the dimming of ground out of sight. */
    int32_t focusBlur;
    float   focusBlurStrength;
    float   sightBlur;
    float   sightDim;
    /* The miniature look's named material for each slot, by name
       (WallMaterial=Render and the rest; SCENE3D_MATSLOT_* in
       scene3d/scene3d_types.h), or SKIN_CHOICE_NONE for the built-in. */
    int32_t material[7];
    /* Whether the sky and the haze are held to the palette's SkyColour
       (PaletteSky Off or On, SKIN_SWITCH_*), and which of the built-in
       trees stand in the forests (Trees Plain or Firs, SKIN_TREES_*), or
       SKIN_CHOICE_NONE for the look's own: held and firs in the miniature
       look, neither in the plain one. */
    int32_t paletteSky;
    int32_t trees;
    /* How the builder lands (BuilderLanding Canopy or Hover,
       SKIN_LANDING_*), or SKIN_CHOICE_NONE for the parachute. */
    int32_t builderLanding;
    /* Whether a dead base's flag is lowered (BaseFlagDeadLowered On or Off,
       SKIN_SWITCH_*), or SKIN_CHOICE_NONE for lowered. */
    int32_t baseFlagDeadLowered;
    /* Whether a fresh crater smokes (CraterSmoke On or Off, SKIN_SWITCH_*),
       or SKIN_CHOICE_NONE for smoking. */
    int32_t craterSmoke;
    /* Whether a boat taken or left and a tank going down in deep water
       splash (BoatSplash On or Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for
       splashing. */
    int32_t boatSplash;
    /* Whether a road just laid shows dark and settles (RoadSettle On or
       Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for settling. */
    int32_t roadSettle;
    /* Whether the ground just above a shore is drawn wet and the foam along
       it comes and goes (ShoreBand On or Off, SKIN_SWITCH_*), or
       SKIN_CHOICE_NONE for the look's own: on in the plain look, off in the
       miniature one, which draws beaches and banks of its own; and how
       strong both are (ShoreBandStrength, 1 the built-in), or absent. */
    int32_t shoreBand;
    float   shoreBandStrength;
    /* How far under the surface the deep sea's dots lie (SeaDotsShallow
       and SeaDotsDeep, SKIN_SCENE3D_SEA_DOTS_DEPTH_*), or absent. */
    float   seaDotsShallow;
    float   seaDotsDeep;
    /* How much the deepest see-through water hides (WaterOpacity,
       SKIN_SCENE3D_WATER_OPACITY_*); how deep the deep sea's bed and a
       river's lie (SeaBedDepth, RiverBedDepth, SKIN_SCENE3D_BED_DEPTH_*);
       how far the deep sea's surface lies below a river's (SeaDrop,
       SKIN_SCENE3D_SEA_DROP_*); each absent for the built-in, but
       WaterOpacity: 0.93 where the section changes the look, 0.75 where it
       changes nothing (scene3dLookFromSkin). */
    float   waterOpacity;
    float   seaBedDepth;
    float   riverBedDepth;
    float   seaDrop;
    /* How fast what lies under the deep sea's surface goes dark with depth
       (WaterAbsorption, SKIN_SCENE3D_WATER_ABSORPTION_*), and the colour it
       goes to (WaterAbyss); absent for none where the section changes the
       look, and for the built-in look's 4 where it changes nothing
       (scene3dLookFromSkin). */
    float   waterAbsorption;
    int32_t waterAbyss;
    /* With WaterTile On: a river's bed of dirt, each sixteenth of a square
       RiverBed, the darker RiverBedDark or a fleck of RiverBedSpeck
       (RiverBedSpeck absent: RiverBedDark), the dark more of it the deeper
       it lies; how fast it darkens, keeping its colour, under a river's surface
       (RiverAbsorption, SKIN_SCENE3D_WATER_ABSORPTION_*); and how far a
       bank runs down to the bed's full depth (BankSlope,
       SKIN_SCENE3D_BANK_SLOPE_*). Each absent for none, as built in. */
    int32_t riverBedDark;
    int32_t riverBedSpeck;
    float   riverAbsorption;
    float   bankSlope;
    /* How much a river's deepest water over a bed of dirt hides
       (RiverOpacity, SKIN_SCENE3D_WATER_OPACITY_MIN to
       SKIN_SCENE3D_RIVER_OPACITY_MAX); absent for as
       WaterOpacity. */
    float   riverOpacity;
    /* How much of the water's ripples, glints and blotches show
       (WaterRipples, SKIN_SCENE3D_WATER_RIPPLES_*); absent for all of
       them, as built in. */
    float   waterRipples;
    /* How much of the water's pale blotches show (WaterBlotches,
       SKIN_SCENE3D_WATER_RIPPLES_*); absent for all of them. */
    float   waterBlotches;
    /* With RiverBedDark: how much of the shore's light foam lies along a
       river's banks (RiverEdge), how dark its wet bank is (RiverBankWet,
       1 as built in), and how many blocky steps its bed goes down in
       (BankSteps). Each absent for as built in. */
    float   riverEdge;
    float   riverBankWet;
    float   bankSteps;
    /* Whether the faint grid on the ground, where the player has it on, is
       drawn on water too (WaterGrid On or Off, SKIN_SWITCH_*), or
       SKIN_CHOICE_NONE for on. Off, a river or the sea shows no line along
       its squares' edges. */
    int32_t waterGrid;
    /* Whether the sky's sea below the horizon runs under the far map too,
       hazed as the ground is (HorizonSea On or Off, SKIN_SWITCH_*), or
       SKIN_CHOICE_NONE for off: past where the map is drawn, the haze's
       colour alone, and outside the map a sea hazed less. */
    int32_t horizonSea;
    /* Whether the faint grid on the ground, where the player has it on, is
       drawn on the level tops of what is built too (RoofGrid On or Off,
       SKIN_SWITCH_*), or SKIN_CHOICE_NONE for on. Off, flat roofs, the tops
       of walls and parapets, and every other plain level top with no image
       on it show no line along their squares' edges; the ground keeps it. */
    int32_t roofGrid;
    /* Whether the faint grid on the ground is drawn with this skin whatever
       the player's own setting (Grid On or Off, SKIN_SWITCH_*), or
       SKIN_CHOICE_NONE for the player's setting. On, the line is also drawn
       lighter than the ground where the ground is dark, so it shows on black
       tarmac and black grass; Off keeps it out. Light (SKIN_GRID_LIGHT)
       leaves it to the player's setting and draws it as On does. Photo mode
       with its markers hidden leaves it out either way. */
    int32_t grid;
    /* Whether a road is laid as the 2D tiles lay it (RoadTile On or Off,
       SKIN_SWITCH_*), or SKIN_CHOICE_NONE for off: On, its asphalt runs
       to every edge of its square with no centre line of its own (the
       road's image carries it), a corner or junction wears the line-less
       image, and a raised kerb runs along every side that is not more
       road. A paved field is drawn as it is without this. */
    int32_t roadTile;
    /* Whether a bridge's rail is the 2D tile's row of posts (BridgePosts On
       or Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for off: On, grey posts
       with black middles stand along each side over water, where the tile
       has them, and the deck is asphalt from two pixels in, with no kerb
       and no long rail. */
    int32_t bridgePosts;
    /* Whether a crater among land is a square pit as the 2D tile draws it
       (CraterTile On or Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for off:
       On, the land keeps its height to its square's edge and the crater's
       side falls inside the crater's own square to a flat bed. */
    int32_t craterTile;
    /* Whether water is drawn as the 2D tiles draw it (WaterTile On or Off,
       SKIN_SWITCH_*), or SKIN_CHOICE_NONE for off: On, the land keeps its
       height and colour to its square's edge, the bed under the water and
       the bank inside the water's square are the bed colour alone, the
       deep sea's bed lies deeper (SCENE3D_SEA_TILE_DEPTH), and a river
       square wears the skin's river piece for its 2D tile. */
    int32_t waterTile;
    /* Whether land beside water keeps its height to its square's edge as
       the 2D tiles draw it (ShoreTile On or Off, SKIN_SWITCH_*), or
       SKIN_CHOICE_NONE for off: On, the bank falls inside the water's
       square and a water corner with land on both sides is rounded as the
       2D river tile rounds it. WaterTile On does the same with its own
       square bank foot. */
    int32_t shoreTile;
    /* Whether the deep sea's SeaDots are painted flat into its surface,
       crisp, with no sides and no shadow, and lit as the water is
       (SeaDotsFlat On or Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for
       off. */
    int32_t seaDotsFlat;
    /* Whether a building piece's faces marked as brick wear its image laid
       by where they lie in the world (WallBricks On or Off,
       SKIN_SWITCH_*), or SKIN_CHOICE_NONE for off. See
       SCENE3D_PIECE_BRICK_U. */
    int32_t wallBricks;
    /* Whether the builder's work shows as it is done (BuildWork On or Off,
       SKIN_SWITCH_*), or SKIN_CHOICE_NONE for shown: Off, a square he
       builds on or harvests is drawn as it now is at once, with no
       boarding, no falling trees and no dust. */
    int32_t buildWork;
    /* How a forest square's trees stand (TreePlanting Mixed, Single or Tile,
       SKIN_PLANTING_*), or SKIN_CHOICE_NONE for mixed. */
    int32_t treePlanting;
    /* Whether a dead pillbox a tank picks up shrinks away towards it
       (PillPickUp On or Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for
       shrinking: Off, it is gone at once. */
    int32_t pillPickUp;
    /* Whether a tank on a base rides up on the base model's top (BaseRise
       On or Off, SKIN_SWITCH_*), or SKIN_CHOICE_NONE for Off: flat on the
       ground, as the built-in base is. */
    int32_t baseRise;
    /* How many times as fast squares coming into and going out of sight
       brighten and dim (RevealSpeed, 1 the built-in), or absent. */
    float   revealSpeed;
} SkinScene3d;

/* How many of those repeats there are, one for each ground image. */
#define SKIN_SCENE3D_REPEATS 20

/* [Scene3dPalette] section of skin.ini: any entry of the 3D view's palette
   (scene3d/scene3d_palette.h) by its name in scene3d_palette_names.h, which
   the miniature look draws in: a colour as Grass=#5f6a3a, a number as
   Ceiling=0.45, LightKey and LightFill as three numbers, LightKey=1.1, 1,
   0.84. Each entry stands on its own: a skin that names three gets those
   three and the built-in rest. A colour or a number that does not read
   leaves its entry absent. */
typedef struct SkinScene3dPalette {
    int32_t colour[SCENE3D_PAL_COLOURS];  /* 0xRRGGBB or SKIN_COLOUR_NONE */
    double  number[SCENE3D_PAL_NUMBERS];  /* as written, where numberSet */
    uint8_t numberSet[SCENE3D_PAL_NUMBERS];
} SkinScene3dPalette;

/* [Scene3dBuildings] section of skin.ini: the rules the 3D view lays its
   buildings out by (Scene3dBuildings in scene3d/scene3d_pieces.h, where
   each is said), by name: LotSizeMin, LotSizeMax, LotSplit, FlatRoofs,
   TankRoofs, PitchedRoofs, HutRoofs, WallRun, Storeys, Doors, Chimneys and
   RoofProps, whole numbers, RubbleSpill and RubbleAmount, PieceWeathering,
   On or Off (or 1 or 0), PieceWeatheringAmount, ChimneySmoke, RoofRim and RoofTones. Each is a number inside
   its range (SCENE3D_BUILD_*) or SKIN_NUMBER_NONE; a number outside its
   range is held to it, and a whole number's is rounded to the nearest. Each
   entry stands on its own. */
#define SKIN_SCENE3D_BUILDINGS 19
typedef struct SkinScene3dBuildings {
    float value[SKIN_SCENE3D_BUILDINGS]; /* in the order above */
} SkinScene3dBuildings;

/* The entries' places in it. */
#define SKIN_BUILD_LOT_SIZE_MIN  0
#define SKIN_BUILD_LOT_SIZE_MAX  1
#define SKIN_BUILD_LOT_SPLIT     2
#define SKIN_BUILD_FLAT_ROOFS    3
#define SKIN_BUILD_TANK_ROOFS    4
#define SKIN_BUILD_PITCHED_ROOFS 5
#define SKIN_BUILD_HUT_ROOFS     6
#define SKIN_BUILD_WALL_RUN      7
#define SKIN_BUILD_STOREYS       8
#define SKIN_BUILD_DOORS         9
#define SKIN_BUILD_CHIMNEYS      10
#define SKIN_BUILD_ROOF_PROPS    11
#define SKIN_BUILD_RUBBLE_SPILL  12
#define SKIN_BUILD_RUBBLE_AMOUNT 13
#define SKIN_BUILD_PIECE_WEATHERING 14
#define SKIN_BUILD_PIECE_WEATHERING_AMOUNT 15
#define SKIN_BUILD_CHIMNEY_SMOKE 16
#define SKIN_BUILD_ROOF_RIM      17
#define SKIN_BUILD_ROOF_TONES    18

/* [Scene3dCover] section of skin.ini: how the 3D view's ground cover grows
   (Scene3dCover in scene3d/scene3d_pieces.h, where each is said), four
   entries for each kind by its word (Grass, Tuft, Flower, Seed, Dock, Weed,
   Stone, Bush, Fern, Reed, Tussock, Moss, Log, Stick and Clod):
   <Kind>Density, <Kind>Size and <Kind>Spread, numbers, and <Kind>Grounds,
   the ground it grows on by name (Grass, Swamp, Forest, Rubble, Road,
   Crater and Paving) apart by commas or spaces, or None. Each number is
   inside its range (SCENE3D_COVER_*) or SKIN_NUMBER_NONE, and a number
   outside its range is held to it; grounds are SCENE3D_COVER_ON bits or
   SKIN_CHOICE_NONE, and a list with a name that is not a ground leaves the
   entry as it was. Each entry stands on its own. */
typedef struct SkinScene3dCoverKind {
    float   density;
    float   size;
    float   spread;
    int32_t grounds;
} SkinScene3dCoverKind;

typedef struct SkinScene3dCover {
    SkinScene3dCoverKind kind[SCENE3D_COVERS];
} SkinScene3dCover;

/*********************************************************
 * NAME:          skinScene3dClear
 * PURPOSE:
 *   Every entry absent: SKIN_COLOUR_NONE, SKIN_NUMBER_NONE
 *   and SKIN_CHOICE_NONE.
 *********************************************************/
void skinScene3dClear(SkinScene3d *out);

/*********************************************************
 * NAME:          skinScene3dApplyKey
 * PURPOSE:
 *   Sets the entry key names from value. The key is
 *   matched without regard to case. A colour that does not
 *   read, or a number that does not, or a word that is not
 *   one of its entry's names (Look's are Plain and
 *   Miniature, FocusBlur's TopAndBottom, Off, Depth, Band
 *   and Close, each material's as scene3d_types.h lists
 *   them, PaletteSky's and BaseFlagDeadLowered's Off and
 *   On, Trees' Plain and Firs and BuilderLanding's Canopy
 *   and Hover, matched without
 *   regard to case), leaves its
 *   entry as it was; a number outside its range is held to
 *   it. True
 *   when the key is one of [Scene3d]'s, whatever the value.
 *********************************************************/
bool skinScene3dApplyKey(SkinScene3d *out, const char *key,
                         const char *value);

/*********************************************************
 * NAME:          skinScene3dParseIni
 * PURPOSE:
 *   Clears out and fills it from the [Scene3d] section of
 *   skin.ini's text, len bytes of it (it need not end in a
 *   NUL). Leaves the text as it is.
 *********************************************************/
void skinScene3dParseIni(const char *text, size_t len, SkinScene3d *out);

/*********************************************************
 * NAME:          skinScene3dCount
 * PURPOSE:
 *   How many entries are set.
 *********************************************************/
int skinScene3dCount(const SkinScene3d *in);

/*********************************************************
 * NAME:          skinScene3dPaletteClear
 * PURPOSE:
 *   Every entry of a [Scene3dPalette] section absent.
 *********************************************************/
void skinScene3dPaletteClear(SkinScene3dPalette *out);

/*********************************************************
 * NAME:          skinScene3dPaletteApplyKey
 * PURPOSE:
 *   Sets the entry key names from value, the key matched
 *   without regard to case. A colour or a number that does
 *   not read leaves the entry as it was. True when the key
 *   is one of the palette's, whatever the value.
 *********************************************************/
bool skinScene3dPaletteApplyKey(SkinScene3dPalette *out, const char *key,
                                const char *value);

/*********************************************************
 * NAME:          skinScene3dPaletteParseIni
 * PURPOSE:
 *   Clears out and fills it from the [Scene3dPalette]
 *   section of skin.ini's text, as skinScene3dParseIni.
 *********************************************************/
void skinScene3dPaletteParseIni(const char *text, size_t len,
                                SkinScene3dPalette *out);

/*********************************************************
 * NAME:          skinScene3dPaletteCount
 * PURPOSE:
 *   How many entries are set; a three-number entry counts
 *   once.
 *********************************************************/
int skinScene3dPaletteCount(const SkinScene3dPalette *in);

/*********************************************************
 * NAME:          skinScene3dBuildingsClear
 * PURPOSE:
 *   Every entry of a [Scene3dBuildings] section absent.
 *********************************************************/
void skinScene3dBuildingsClear(SkinScene3dBuildings *out);

/*********************************************************
 * NAME:          skinScene3dBuildingsApplyKey
 * PURPOSE:
 *   Sets the entry key names from value, the key matched
 *   without regard to case. A number that does not read
 *   leaves the entry as it was. True when the key is one of
 *   the section's, whatever the value.
 *********************************************************/
bool skinScene3dBuildingsApplyKey(SkinScene3dBuildings *out, const char *key,
                                  const char *value);

/*********************************************************
 * NAME:          skinScene3dBuildingsParseIni
 * PURPOSE:
 *   Clears out and fills it from the [Scene3dBuildings]
 *   section of skin.ini's text, as skinScene3dParseIni.
 *********************************************************/
void skinScene3dBuildingsParseIni(const char *text, size_t len,
                                  SkinScene3dBuildings *out);

/*********************************************************
 * NAME:          skinScene3dBuildingsCount
 * PURPOSE:
 *   How many entries are set.
 *********************************************************/
int skinScene3dBuildingsCount(const SkinScene3dBuildings *in);

/*********************************************************
 * NAME:          skinScene3dCoverClear
 * PURPOSE:
 *   Every entry of a [Scene3dCover] section absent.
 *********************************************************/
void skinScene3dCoverClear(SkinScene3dCover *out);

/*********************************************************
 * NAME:          skinScene3dCoverApplyKey
 * PURPOSE:
 *   Sets the entry key names from value, the key matched
 *   without regard to case, as are the ground names. A
 *   value that does not read leaves the entry as it was.
 *   True when the key is one of the section's, whatever
 *   the value.
 *********************************************************/
bool skinScene3dCoverApplyKey(SkinScene3dCover *out, const char *key,
                              const char *value);

/*********************************************************
 * NAME:          skinScene3dCoverParseIni
 * PURPOSE:
 *   Clears out and fills it from the [Scene3dCover]
 *   section of skin.ini's text, as skinScene3dParseIni.
 *********************************************************/
void skinScene3dCoverParseIni(const char *text, size_t len,
                              SkinScene3dCover *out);

/*********************************************************
 * NAME:          skinScene3dCoverCount
 * PURPOSE:
 *   How many entries are set.
 *********************************************************/
int skinScene3dCoverCount(const SkinScene3dCover *in);

/*********************************************************
 * NAME:          skinParseColour
 * PURPOSE:
 *   A colour from skin.ini: "#rrggbb", "rrggbb" or
 *   "0xrrggbb", six hex digits either way. SKIN_COLOUR_NONE
 *   for anything else.
 *********************************************************/
int32_t skinParseColour(const char *v);

/*********************************************************
 * NAME:          skinScene3dKeyName and the rest
 * PURPOSE:
 *   The key names each section's ApplyKey knows, as the
 *   tables spell them, index by index, NULL past the last:
 *   [Scene3d] (with a word key's values from
 *   skinScene3dKeyWords, NULL for a colour or a number),
 *   [Scene3dPalette] (the colours, then the numbers) and
 *   [Scene3dBuildings]. [Scene3dCover]'s keys are a kind's
 *   word (skinScene3dCoverWord) followed by Density, Size,
 *   Spread or Grounds, and Grounds takes the words of
 *   skinScene3dCoverGroundWord. For a tool that names the
 *   key a misspelt one was meant to be.
 *********************************************************/
const char *skinScene3dKeyName(int index);
const char *const *skinScene3dKeyWords(int index);
const char *skinScene3dPaletteKeyName(int index);
const char *skinScene3dBuildingsKeyName(int index);
const char *skinScene3dCoverWord(int index);
const char *skinScene3dCoverGroundWord(int index);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_SCENE3D_H */
