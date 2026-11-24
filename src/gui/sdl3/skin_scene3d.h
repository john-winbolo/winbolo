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
 *   of the 3D view's world. skin_source.c reads it into
 *   SkinInfo with the rest of the ini; a program with no
 *   skin source, such as Scene3dShot, reads it from the
 *   ini's text with skinScene3dParseIni. Plain C over SDL's
 *   string calls, with nothing of the skin source in it.
 *
 *   What each entry colours, and the built-in colour it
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

/* An absent number in [Scene3d]. Every number there is 0 or more. */
#define SKIN_NUMBER_NONE (-1.0f)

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

/* [Scene3d] section of skin.ini. Each colour is 0xRRGGBB or SKIN_COLOUR_NONE,
   each number a value inside its range or SKIN_NUMBER_NONE. Every field is
   four bytes, colours int32_t and numbers float. */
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
} SkinScene3d;

/* How many of those repeats there are, one for each ground image. */
#define SKIN_SCENE3D_REPEATS 19

/*********************************************************
 * NAME:          skinScene3dClear
 * PURPOSE:
 *   Every entry absent: SKIN_COLOUR_NONE and
 *   SKIN_NUMBER_NONE.
 *********************************************************/
void skinScene3dClear(SkinScene3d *out);

/*********************************************************
 * NAME:          skinScene3dApplyKey
 * PURPOSE:
 *   Sets the entry key names from value. The key is
 *   matched without regard to case. A colour that does not
 *   read, or a number that does not, leaves its entry as it
 *   was; a number outside its range is held to it. True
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
