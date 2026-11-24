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
 *Name:          Scene3D Look
 *Filename:      scene3d_look.h
 *Purpose:
 *  The colours of the 3D view's world as a skin gives them
 *  in its skin.ini's [Scene3d] section (skin_scene3d.h):
 *  the sky, the light, the haze, the water and the ground.
 *  A look is made from a skin's section, is handed to a
 *  view whole (scene3dViewSetLook), and is put into each
 *  frame and into the ground builder's colours. A look made
 *  from nothing changes nothing.
 *
 *  Each colour a skin names replaces one the 3D view
 *  decides for itself:
 *    SkyTop      the sky overhead; built in, the haze's
 *                colour made deeper and bluer
 *    SkyHorizon  the sky at the horizon; built in, the haze
 *    Clouds      the clouds; built in, white
 *    FarSea      the sea beyond the map, before the light;
 *                built in, SCENE3D_FAR_SEA_*
 *    Sun, SkyLight, Haze, Shadow and HazeDistance are the
 *                frame's light, ambient light, haze colour,
 *                shadow strength and how far the haze lies,
 *                which the view and each tool set themselves
 *    Foam        multiplies white water; built in, white
 *    Remembered  multiplies remembered ground; built in,
 *                SCENE3D_REMEMBERED_*
 *  and the rest are the ground builder's
 *  (Scene3dGroundColours in scene3d_ground.h). A look also
 *  says how many squares each of the skin's ground images
 *  covers (GrassRepeat and the rest), which the view hands
 *  its drawer with the images, and where on the skin's
 *  models things are put (TankMuzzleHeight and the rest:
 *  Scene3dFixedPoints in scene3d_models.h):
 *    TankMuzzleHeight, TankMuzzleAhead
 *                the muzzle flash; the height is also the
 *                height a shell in flight is drawn at
 *    TankAerial, TankAerialRight, TankAerialAhead,
 *    TankAerialFoot
 *                whether the tank has an aerial and where
 *                its foot is; the aerial keeps its length
 *    TankExhaust, TankExhaustRight, TankExhaustAhead,
 *    TankExhaustHeight
 *                whether the tank puffs exhaust and where
 *                its two pipes are
 *    TankSmokeAhead, TankSmokeHeight
 *                where a damaged tank's smoke rises
 *    BoatDeckHeight
 *                where a tank stands on a boat: tank.glb
 *                put on boat.glb, and the aerial, flash and
 *                smoke of a tank on a boat
 *    BaseBeamFoot
 *                where the beam of light over a base starts
 *  Ahead is minus the model's z.
 *
 *  No GPU in it, so the unit tests and the tools build it.
 *********************************************************/

#ifndef SCENE3D_LOOK_H
#define SCENE3D_LOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_ground.h"
#include "scene3d_gpu.h"
#include "scene3d_models.h"

#ifdef __cplusplus
extern "C" {
#endif

struct SkinScene3d;

typedef struct Scene3dLook {
  /* The SCENE3D_FRAME_* colour flags it sets in a frame, and the colours that
   * go with them, 0..1. */
  uint32_t frameFlags;
  float    skyTop[3];
  float    skyHorizon[3];
  float    cloudColour[3];
  float    farSea[3];
  float    foamColour[3];
  float    rememberedTint[3];
  /* The frame's own light, haze and shadow, each put in only when it is
   * given. */
  bool  haveSun, haveSkyLight, haveHaze, haveShadow, haveHazeDistance;
  float sun[3];        /* the frame's lightColour */
  float skyLight[3];   /* its ambient */
  float haze[3];       /* its fogColour and clearColour */
  float shadow;        /* its shadowStrength, 0..1 */
  float hazeDistance;  /* how far its haze lies, times the frame's own */
  /* The ground's colours, the built-in set where the skin names none, and
   * whether it names any. */
  bool                 haveGround;
  Scene3dGroundColours ground;
  /* How many squares one copy of each surface's image covers
   * (Scene3dGroundSurface), where the skin says; 0 for the built-in
   * scene3dGroundSurfaceRepeat. */
  float                repeat[SCENE3D_SURFACE_COUNT];
  /* Where things are put on the tank, the boat and the base: the built-in
   * models' points, but for those the skin names (TankMuzzleHeight and the
   * rest), which the view hands its entity builder, its skin's models and
   * its base beams. */
  Scene3dFixedPoints   points;
} Scene3dLook;

/* The look that changes nothing. */
void scene3dLookBuiltIn(Scene3dLook *look);

/* The look a skin's [Scene3d] section gives. NULL is scene3dLookBuiltIn. */
void scene3dLookFromSkin(Scene3dLook *look, const struct SkinScene3d *skin);

/* Whether a look changes nothing. */
bool scene3dLookIsBuiltIn(const Scene3dLook *look);

/* Whether two looks are the same. */
bool scene3dLookSame(const Scene3dLook *a, const Scene3dLook *b);

/* The ground's colours to build with, NULL for the built-in set. */
const Scene3dGroundColours *scene3dLookGround(const Scene3dLook *look);

/* How many squares one copy of a surface's image covers: the skin's
 * <Surface>Repeat, or the built-in. A NULL look is the built-in; 0 for no
 * surface. */
float scene3dLookRepeat(const Scene3dLook *look, int surface);

/* Puts a look into a frame that has been filled in as it would be without
 * one: the colours it gives, and in place of the frame's own, the light, the
 * ambient light, the haze's colour (as the clear colour too) and the shadow's
 * strength. A frame's haze is pushed out or drawn in about hazeFrom, the
 * distance from the eye at which the frame measures its haze from: the
 * eye's own distance from what it looks at for the view, which keeps a frame
 * from above as clear of haze as it was. A shadow of 0 is no shadows. A NULL
 * look changes nothing. */
void scene3dLookFrame(const Scene3dLook *look, Scene3dGpuFrame *frame,
                      float hazeFrom);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_LOOK_H */
