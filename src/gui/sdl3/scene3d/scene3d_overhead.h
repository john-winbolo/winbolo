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
 *Name:          Scene3D Overhead
 *Filename:      scene3d_overhead.h
 *Purpose:
 *  The 3D view's straight down key (F4 unless Key Setup
 *  changes it): one press takes the camera high up over
 *  the player's tank, looking straight down with north at
 *  the top, and the next press brings it back to the tank
 *  as the player had it. This is what that keeps and works
 *  out, with nothing drawn.
 *
 *  It belongs to the game it is pressed in and is never a
 *  setting. While it is on, the player's own slide and zoom
 *  (the 3D View Slide and Zoom settings) are left as they
 *  were: the camera has a slide and a zoom of its own,
 *  which the player's hands move while it is on
 *  (scene3dOverheadHands, scene3dOverheadTakeHands). Both
 *  are kept from one time on to the next in the same game,
 *  as the wheel zooming in lowers the slide before it moves
 *  the zoom: the first time they are the top of the slide
 *  and the furthest the 3D camera goes
 *  (scene3dOverheadFurthestZoom), and after that the slide
 *  and zoom the player last had while it was on. The pan,
 *  the raise and the look round the player had when it
 *  went on are kept here and given back when it goes off,
 *  whatever was done to the camera in between.
 *
 *  Either way the slide and the zoom drawn ease from where
 *  they were to where they are going, at the pace the
 *  camera turns to straight down (SCENE3D_CAM_YAW_RATE),
 *  and are the asked ones exactly once they are there.
 *********************************************************/

#ifndef SCENE3D_OVERHEAD_H
#define SCENE3D_OVERHEAD_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The slide the camera goes to: the top of the slide, as high as the rig
 * goes. Looking straight down whatever the "Angle from high up" setting says
 * (scene3dOverheadStraightDown). */
#define SCENE3D_OVERHEAD_SLIDE 1.0f

/* How close the slide drawn, and the zoom drawn as a share of the zoom
 * asked, must come for the ease to be over. */
#define SCENE3D_OVERHEAD_CLOSE 0.002f

/* The player's rig on the tank (scene3d_camera.h's Scene3dCamRig): the pan
 * across and ahead and the raise, in squares, and the look round, in
 * radians. */
typedef struct Scene3dOverheadRig {
  float panAcross, panAhead, panUp;
  float lookYaw, lookPitch;
} Scene3dOverheadRig;

typedef struct Scene3dOverhead {
  bool  on;         /* the camera is straight down over the tank */
  float slide;      /* the camera's own slide and zoom while on, both kept */
  float zoom;       /* while off for the next time it goes on; the zoom is
                       the player's chosen one, not the zoom drawn */
  Scene3dOverheadRig kept; /* the player's rig from when it went on */
  bool  easing;     /* the slide and zoom drawn are on their way */
  float shownSlide; /* and where they are on it; the zoom is the one */
  float shownZoom;  /* drawn (scene3dCameraZoomAllowed) */
} Scene3dOverhead;

/* The zoom the camera first goes on at in a game: a view's zoom for the
 * furthest of the 3D camera's zoom rungs (scene3dCameraZoomRung), one step
 * short of the full screen map. */
float scene3dOverheadFurthestZoom(void);

/* Off, with nothing kept and nothing easing, and the slide and zoom for the
 * next time on the top of the slide and the furthest zoom: a new game. */
void scene3dOverheadInit(Scene3dOverhead *o);

/* Goes on, with the player's own slide and zoom and rig as they stand: the
 * camera's own slide and zoom are the ones it had the last time it was on
 * in this game, or SCENE3D_OVERHEAD_SLIDE and the furthest zoom if it has
 * not been on since scene3dOverheadInit (or ever, for one all zeroes). The
 * player's slide and zoom are not taken. rig (all zeroes for NULL) is kept
 * to give back. With eased the slide and zoom drawn ease there from what was
 * drawn; without, the camera is there at once (for a view only now coming
 * up). Nothing when on already. */
void scene3dOverheadOn(Scene3dOverhead *o, float playerSlide, float playerZoom,
                       const Scene3dOverheadRig *rig, bool eased);

/* Goes off: the camera's slide and zoom are the player's own again, eased
 * back from what was drawn with eased and at once without. The camera's own
 * zoom is kept for the next time on. rig (which may be NULL) gets the rig
 * kept when it went on. With the player's "Always look straight down"
 * setting on (settingDown) a look round does not stay, so the look given
 * back is none. False, with rig left alone, when it was off. */
bool scene3dOverheadOff(Scene3dOverhead *o, float playerSlide, float playerZoom,
                        bool settingDown, Scene3dOverheadRig *rig, bool eased);

/* The slide and zoom the player's hands work on this frame: the camera's
 * own while on, the player's otherwise. */
void scene3dOverheadHands(const Scene3dOverhead *o, float playerSlide,
                          float playerZoom, float *slide, float *zoom);

/* Takes them back from the hands. While on they are the camera's own and
 * the player's are not touched: false. Off it is true, and the caller keeps
 * them as the player's. */
bool scene3dOverheadTakeHands(Scene3dOverhead *o, float slide, float zoom);

/* dt seconds further along the ease, towards what is asked now: the gap
 * shrinks by 1 - exp(-SCENE3D_CAM_YAW_RATE * dt), the slide's by its
 * difference and the zoom's by its ratio, so a zoom out and the same zoom
 * in take as long. */
void scene3dOverheadStep(Scene3dOverhead *o, float playerSlide,
                         float playerZoom, float dt);

/* The slide and the zoom (a view's zoom, the rung held to what the slide
 * allows) the camera is drawn at this frame. Off and not easing, that is
 * the player's own slide and scene3dCameraZoomAllowed of their zoom. */
void scene3dOverheadShown(const Scene3dOverhead *o, float playerSlide,
                          float playerZoom, float *slide, float *zoom);

/* Whether the camera looks straight down at every slide
 * (scene3dCameraSetTopDown): while it is on, or with the player's setting
 * on. */
bool scene3dOverheadStraightDown(const Scene3dOverhead *o, bool setting);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_OVERHEAD_H */
