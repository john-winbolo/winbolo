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
 *Name:          Scene3D Free Camera
 *Filename:      scene3d_freecam.h
 *Purpose:
 *  What the mouse and the keys do to a 3D camera the player
 *  moves, as numbers with nothing drawn: a turning drag
 *  turns it and tilts it, the wheel and the zoom keys step
 *  it along the camera's zoom rungs and past the furthest
 *  raise it towards straight down, the tilt keys tilt it, a
 *  drag or the arrow keys move it over the ground, and a
 *  look round turns the eye for a moment.
 *
 *  Every place that shows the 3D view (the game, the Log
 *  Viewer, the lobby's replay and the map editor) takes its
 *  input through here, so the wheel does the same in all of
 *  them. A host says what else it allows, and how far each
 *  move goes, in a Scene3dFreeCamRules; a rate of 0 leaves
 *  that move out. What a host's own camera does by itself
 *  (the game's chase rig, the replay's automatic camera)
 *  stays the host's.
 *
 *  The camera is where it looks, in map squares, the way it
 *  faces, the slide from a low camera behind (0) to straight
 *  down (1), and the player's zoom (scene3dViewSetZoom).
 *********************************************************/

#ifndef SCENE3D_FREECAM_H
#define SCENE3D_FREECAM_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The numbers every host shares (scene3dFreeCamRulesInit). */
#define SCENE3D_FREECAM_TURN_PER_PX  0.008f /* radians per pixel of a turning
                                               drag across */
#define SCENE3D_FREECAM_ZOOM_TILT    0.125f /* how far a zoom step past the
                                               furthest rung raises the
                                               camera, of the whole way to
                                               straight down */
#define SCENE3D_FREECAM_KEY_TILT     0.8f   /* slide per second a tilt key is
                                               held */
#define SCENE3D_FREECAM_KEY_PAN_PX   420.0f /* pixels per second an arrow key
                                               drags the picture */
#define SCENE3D_FREECAM_PAN_MOST     8.0f   /* the most squares one drag step
                                               moves the camera, at zoom 1 */

typedef struct Scene3dFreeCam {
  float x, y;     /* where it looks, map squares */
  float heading;  /* the way it faces, radians, 0 to two pi */
  float slide;    /* 0 low behind .. 1 straight down */
  float zoom;     /* the player's zoom, as a view's zoom (the eye's distance
                     as a multiple of the rig's), drawn at the rung nearest
                     it that the slide allows (scene3dFreeCamDrawnZoom) */
} Scene3dFreeCam;

typedef struct Scene3dFreeCamRules {
  float turnPerPx;  /* heading per pixel of a turning drag across; 0 none */
  float tiltPerPx;  /* slide per pixel of a turning drag up the picture
                       (towards straight down); 0 none */
  float lookPerPx;  /* radians a look round turns per pixel of its drag
                       (scene3dFreeCamLook); 0 none */
  float keyTilt;    /* slide per second a tilt key is held; 0 none */
  float keyPanPx;   /* pixels per second an arrow key drags the picture
                       (scene3dFreeCamKeyDrag); 0 none */
  float keyPanSpan; /* or picture heights per second an arrow key moves
                       the camera along the ground (scene3dFreeCamKeyMove);
                       0 none */
  float keyPanSquares; /* or squares per second, at any height or zoom; used
                          in place of keyPanSpan when above 0 */
  float windowSquares; /* the squares across a window that must keep the
                          tank wholly inside it (scene3dFreeCamHoldToWindow);
                          0 none */
  float panMost;    /* the most squares one drag step moves, times the zoom
                       when that is over 1 */
  float mapSize;    /* squares across the map; where it looks stays on it */
} Scene3dFreeCamRules;

/* This frame's hands on the camera. A zero leaves that part alone. */
typedef struct Scene3dFreeCamInput {
  float dt;                /* seconds since the last frame */
  float turnDx, turnDy;    /* a turning drag's motion, pixels */
  int   zoomSteps;         /* zoom rungs asked for: the wheel's notches (one
                              a frame, by its sign) and the zoom keys'
                              presses; + nearer */
  float tiltKeys;          /* tilt keys held: + away from the ground */
  bool  tiltUpPress;       /* a fresh press of a tilt key away from the
                              ground */
  bool  tiltDownPress;     /* and towards it: what a host's change back from
                              the 2D view reads (Apply does not) */
  float panAcross;         /* arrow keys held: + right */
  float panAhead;          /* + up */
} Scene3dFreeCamInput;

/* What scene3dFreeCamApply changed, as bits. */
#define SCENE3D_FREECAM_TURNED      0x01u
#define SCENE3D_FREECAM_TILTED      0x02u
#define SCENE3D_FREECAM_ZOOMED      0x04u
/* A zoom out was asked for with the camera at its furthest rung and
 * straight down, or a fresh tilt key press away from the ground with it
 * straight down: the change to the 2D view (scene3d_handover.h). */
#define SCENE3D_FREECAM_ZOOM_PAST   0x08u

/* The numbers above and a map of MAP_ARRAY_SIZE squares, with no look
 * round and no move by the ground's span. */
void scene3dFreeCamRulesInit(Scene3dFreeCamRules *r);

/* A turning drag, the tilt keys held and the zoom steps, in that order: the
 * heading turned against the drag (the ground goes the way the pointer
 * does), a drag up the picture raising the slide, the keys away from the
 * ground raising it. Then the zoom steps along the camera's zoom rungs
 * (scene3dCameraZoomStep), as the game's 3D view has always stepped them:
 * a step out with the camera already at its furthest rung raises it
 * SCENE3D_FREECAM_ZOOM_TILT towards straight down instead, and a step in
 * lowers it that far back towards the low camera before it comes any
 * nearer, so one pull back and one push in go all the way from close
 * behind to the whole view from above. One more step out from straight
 * down at the furthest rung, or a fresh tilt press away from the ground
 * with the camera straight down at the start of the frame, comes back as
 * SCENE3D_FREECAM_ZOOM_PAST and changes nothing more. The slide stays
 * 0..1. */
unsigned scene3dFreeCamApply(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                             const Scene3dFreeCamInput *in);

/* The zoom a camera is drawn at: the rung nearest the player's zoom, held to
 * what the slide allows (scene3dCameraZoomAllowed). */
float scene3dFreeCamDrawnZoom(const Scene3dFreeCam *cam);

/* The furthest the zoom rungs go, as a view's zoom: where the change to the
 * 2D view sets off from. */
float scene3dFreeCamFurthestZoom(void);

/* The camera moved so the ground point (ax, ay) the pointer was over comes
 * to where (bx, by) is now: by a - b, held to the rules' most for one step,
 * and kept on the map. */
void scene3dFreeCamMoveBy(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                          float ax, float ay, float bx, float by);

/* The drag of the picture, in its pixels, that the arrow keys held make
 * this frame, from the middle of the lower part of a w x h picture, where
 * the ground is near at every slide; pxScale is the picture's pixels per
 * unit the rate is in. false when no arrow is held or the rules have none. */
bool scene3dFreeCamKeyDrag(const Scene3dFreeCamRules *r,
                           const Scene3dFreeCamInput *in, float w, float h,
                           float pxScale, float from[2], float to[2]);

/* The arrow keys held as a move along the ground, for a camera facing yaw
 * whose picture is `span` squares tall: the same share of the picture a
 * second at any height, or with keyPanSquares the same number of squares a
 * second whatever the picture. Kept on the map. false when nothing moved. */
bool scene3dFreeCamKeyMove(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                           const Scene3dFreeCamInput *in, float yaw,
                           float span);

/* Holds where the camera looks to the places the classic view's window may
 * be scrolled to with the tank, of one square, at (tankX, tankY): the window
 * of the rules' windowSquares (odd) squares round the square the camera
 * looks at must hold the whole tank, and lie on the map with a square to
 * spare before it, as the classic view's offset is the square before its
 * first column and row. At the ends of that, the camera goes no further out
 * than the middle of the last square allowed, which is as far as the classic
 * view's middle goes. Nothing without windowSquares; false when the camera
 * did not move. */
bool scene3dFreeCamHoldToWindow(Scene3dFreeCam *cam,
                                const Scene3dFreeCamRules *r, float tankX,
                                float tankY);

/* The square the camera looks at: the middle of the window that
 * scene3dFreeCamHoldToWindow keeps it to. */
void scene3dFreeCamWindowSquare(const Scene3dFreeCam *cam, int *mapX,
                                int *mapY);

/* The camera moved so it looks at (atX, atY), for a camera whose point
 * looked at is (aheadX, aheadY) from its place (scene3dCameraLookedAt less
 * the camera's focus, which the slide sets). Its heading, slide and zoom
 * stay. Kept on the map. */
void scene3dFreeCamLookTo(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                          float atX, float atY, float aheadX, float aheadY);

/* Where a ray from origin along dir (scene3dCameraRay) meets the ground, the
 * plane y = 0, as map x and y in out, at most reach squares across the
 * ground from origin: a ray that meets it further off, or runs level or up
 * and never meets it, gives the point reach squares off along its way
 * across the ground. false for a ray with no way across that never meets
 * the ground, or a reach that is not above 0. */
bool scene3dFreeCamGroundSeen(const float origin[3], const float dir[3],
                              float reach, float out[2]);

/* A look round's drag as how far the eye turns, radians across and down. */
void scene3dFreeCamLook(const Scene3dFreeCamRules *r, float dx, float dy,
                        float *yaw, float *pitch);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_FREECAM_H */
