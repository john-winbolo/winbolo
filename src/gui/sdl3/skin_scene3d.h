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

/* The look a skin gives the 3D view's world (Look in [Scene3d]): one of the
   built-in looks, by name. The quality the player chooses only decides how
   much of it is drawn. Absent is the plain look. */
#define SKIN_LOOK_NONE      (-1)
#define SKIN_LOOK_PLAIN     0   /* "Plain": block buildings, the built-in
                                   models and colours */
#define SKIN_LOOK_MINIATURE 1   /* "Miniature": a painted tabletop model */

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
/* The marks in the sky due north and due south (NorthMarkSize and the rest).
   A size is how wide the mark looks, in degrees; a glow is how strong the
   glow round it is, 1 being the built-in sun's; the height is how far above
   the horizon both stand, in degrees, low enough at the bottom to be clear of
   the ground's haze and at the top still in reach of a camera tipped up.
   SkyBrightening is how much brighter the sky is due north than overhead
   and how much darker due south, 0 for none; CloudsEast how far the clouds
   gather into the eastern sky, 0 for spread evenly and 1 for none outside
   it. */
#define SKIN_SCENE3D_MARK_SIZE_MIN      0.5f
#define SKIN_SCENE3D_MARK_SIZE_MAX      12.0f
#define SKIN_SCENE3D_MARK_GLOW_MIN      0.0f
#define SKIN_SCENE3D_MARK_GLOW_MAX      3.0f
#define SKIN_SCENE3D_MARK_HEIGHT_MIN    1.0f
#define SKIN_SCENE3D_MARK_HEIGHT_MAX    25.0f
#define SKIN_SCENE3D_BRIGHTENING_MIN    0.0f
#define SKIN_SCENE3D_BRIGHTENING_MAX    0.5f
#define SKIN_SCENE3D_CLOUDS_EAST_MIN    0.0f
#define SKIN_SCENE3D_CLOUDS_EAST_MAX    1.0f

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
    float   skyBrightening;
    float   cloudsEast;
    /* The look of the world: SKIN_LOOK_*, or SKIN_LOOK_NONE. */
    int32_t look;
} SkinScene3d;

/* How many of those repeats there are, one for each ground image. */
#define SKIN_SCENE3D_REPEATS 19

/*********************************************************
 * NAME:          skinScene3dClear
 * PURPOSE:
 *   Every entry absent: SKIN_COLOUR_NONE, SKIN_NUMBER_NONE
 *   and SKIN_LOOK_NONE.
 *********************************************************/
void skinScene3dClear(SkinScene3d *out);

/*********************************************************
 * NAME:          skinScene3dApplyKey
 * PURPOSE:
 *   Sets the entry key names from value. The key is
 *   matched without regard to case. A colour that does not
 *   read, or a number that does not, or a word that is not
 *   one of its entry's names (Look's are Plain and
 *   Miniature, matched without regard to case), leaves its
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
 * NAME:          skinParseColour
 * PURPOSE:
 *   A colour from skin.ini: "#rrggbb", "rrggbb" or
 *   "0xrrggbb", six hex digits either way. SKIN_COLOUR_NONE
 *   for anything else.
 *********************************************************/
int32_t skinParseColour(const char *v);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_SCENE3D_H */
