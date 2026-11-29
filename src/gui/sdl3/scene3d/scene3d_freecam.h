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
 *  turns it and tilts it, the wheel zooms or tilts it, the
 *  tilt keys tilt it, a drag or the arrow keys move it over
 *  the ground, and a look round turns the eye for a moment.
 *
 *  Every place that shows the 3D view (the game, the Log
 *  Viewer, the lobby's replay and the map editor) takes its
 *  input through here. A host says what it allows, and how
 *  far each move goes, in a Scene3dFreeCamRules; a rate of 0
 *  leaves that move out. What a host's own camera does by
 *  itself (the game's chase rig and zoom steps, the replay's
 *  automatic camera) stays the host's.
 *
 *  The camera is where it looks, in map squares, the way it
 *  faces, the slide from a low camera behind (0) to straight
 *  down (1), and the zoom: the eye's distance as a multiple
 *  of the rig's own (scene3dViewSetZoom).
 *********************************************************/

#ifndef SCENE3D_FREECAM_H
#define SCENE3D_FREECAM_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The numbers the Log Viewer, the lobby's replay and the map editor share
 * (scene3dFreeCamRulesInit). */
#define SCENE3D_FREECAM_TURN_PER_PX  0.008f /* radians per pixel of a turning
                                               drag across */
#define SCENE3D_FREECAM_WHEEL_TILT   0.08f  /* slide per notch of a tilting
                                               wheel */
#define SCENE3D_FREECAM_WHEEL_ZOOM   1.15f  /* distance per notch of a zooming
                                               wheel */
#define SCENE3D_FREECAM_KEY_TILT     0.8f   /* slide per second a tilt key is
                                               held; the game's too */
#define SCENE3D_FREECAM_KEY_PAN_PX   420.0f /* pixels per second an arrow key
                                               drags the picture */
#define SCENE3D_FREECAM_PAN_MOST     8.0f   /* the most squares one drag step
                                               moves the camera, at zoom 1 */

typedef struct Scene3dFreeCam {
  float x, y;     /* where it looks, map squares */
  float heading;  /* the way it faces, radians, 0 to two pi */
  float slide;    /* 0 low behind .. 1 straight down */
  float zoom;     /* the eye's distance as a multiple of the rig's */
} Scene3dFreeCam;

typedef struct Scene3dFreeCamRules {
  float turnPerPx;  /* heading per pixel of a turning drag across; 0 none */
  float tiltPerPx;  /* slide per pixel of a turning drag up the picture
                       (towards straight down); 0 none */
  float lookPerPx;  /* radians a look round turns per pixel of its drag
                       (scene3dFreeCamLook); 0 none */
  float wheelTilt;  /* slide per wheel notch, when the wheel tilts; 0 none */
  float wheelZoom;  /* distance per wheel notch, when the wheel zooms; 0 for
                       a host that steps its own zoom */
  float keyTilt;    /* slide per second a tilt key is held; 0 none */
  float keyPanPx;   /* pixels per second an arrow key drags the picture
                       (scene3dFreeCamKeyDrag); 0 none */
  float keyPanSpan; /* or picture heights per second an arrow key moves
                       the camera along the ground (scene3dFreeCamKeyMove);
                       0 none */
  float panMost;    /* the most squares one drag step moves, times the zoom
                       when that is over 1 */
  float zoomMin, zoomMax;
  float mapSize;    /* squares across the map; where it looks stays on it */
} Scene3dFreeCamRules;

/* This frame's hands on the camera. A zero leaves that part alone. */
typedef struct Scene3dFreeCamInput {
  float dt;                /* seconds since the last frame */
  float turnDx, turnDy;    /* a turning drag's motion, pixels */
  float wheel;             /* the wheel over the picture, notches, + away
                              from the player */
  bool  wheelTilts;        /* the host's modifier has the wheel tilt rather
                              than zoom */
  float tiltKeys;          /* tilt keys held: + away from the ground */
  float panAcross;         /* arrow keys held: + right */
  float panAhead;          /* + up */
} Scene3dFreeCamInput;

/* What scene3dFreeCamApply changed, as bits. */
#define SCENE3D_FREECAM_TURNED      0x01u
#define SCENE3D_FREECAM_TILTED      0x02u
#define SCENE3D_FREECAM_ZOOMED      0x04u
/* A zoom out was asked for with the camera at its furthest. */
#define SCENE3D_FREECAM_ZOOM_PAST   0x08u

/* The numbers above, a zoom between SCENE3D_VIEW_ZOOM_MIN and
 * SCENE3D_VIEW_ZOOM_MAX and a map of MAP_ARRAY_SIZE squares, with no look
 * round and no move by the ground's span. */
void scene3dFreeCamRulesInit(Scene3dFreeCamRules *r);

/* A turning drag, the wheel and the tilt keys, in that order: the heading
 * turned against the drag (the ground goes the way the pointer does), a
 * wheel turned away from the
 * player bringing the eye nearer or the camera lower. The zoom is one step
 * a call whatever the wheel's amount; the tilt goes by the amount. The slide
 * stays 0..1 and the zoom within the rules'. A drag up the picture raises
 * the slide, as do the keys away from the ground. */
unsigned scene3dFreeCamApply(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                             const Scene3dFreeCamInput *in);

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
 * second at any height. Kept on the map. false when nothing moved. */
bool scene3dFreeCamKeyMove(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                           const Scene3dFreeCamInput *in, float yaw,
                           float span);

/* A look round's drag as how far the eye turns, radians across and down. */
void scene3dFreeCamLook(const Scene3dFreeCamRules *r, float dx, float dy,
                        float *yaw, float *pitch);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_FREECAM_H */
