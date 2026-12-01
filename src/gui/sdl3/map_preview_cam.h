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
 *Name:          Map Preview Camera
 *Filename:      map_preview_cam.h
 *Purpose:
 *  The camera of a map preview shown in 3D, as numbers
 *  with nothing drawn. It starts framed on the land of the
 *  map: looking at the middle of it from the south, raised
 *  part of the way to straight down, and far enough off
 *  that all of it fits the picture. A turning drag only
 *  turns it and the tilt keys tilt it, by the map editor's
 *  3D view's rules (scene3d_freecam.h): a drag that tilted
 *  as it turned also moved the eye nearer or further,
 *  since the eye's distance goes with the tilt. The wheel
 *  steps it nearer or back
 *  out to that framing, along a ladder of its own, since
 *  the free camera's rungs stop well short of a whole map.
 *  A reset puts it back where it started.
 *********************************************************/

#ifndef MAP_PREVIEW_CAM_H
#define MAP_PREVIEW_CAM_H

#include <stdbool.h>

#include "scene3d/scene3d_freecam.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where a preview starts: the slide (0 low behind .. 1 straight down) and the
 * way it faces (radians clockwise from north; 0 looks north). */
#define MAP_PREVIEW_CAM_SLIDE    0.6f
#define MAP_PREVIEW_CAM_HEADING  0.0f
/* The lowest a drag may tilt it: lower than this a map's far side is lost
 * in the haze. */
#define MAP_PREVIEW_CAM_SLIDE_MIN 0.15f
/* How much nearer one wheel notch brings it. */
#define MAP_PREVIEW_CAM_ZOOM_STEP 1.25f
/* The nearest it comes, as a view's zoom: the nearest rung of the free
 * camera. */
#define MAP_PREVIEW_CAM_ZOOM_NEAREST 0.5f
/* The share of the picture's half-width and half-height the land may fill
 * when framed. */
#define MAP_PREVIEW_CAM_FILL     0.92f

typedef struct MapPreviewCam {
  Scene3dFreeCam cam;   /* x, y, heading, slide; cam.zoom is the view's zoom */
  float fitZoom;        /* the zoom the framing takes */
  float homeX, homeY;   /* the middle of the land */
  bool  framed;         /* a framing has been worked out */
  bool  moved;          /* the player has moved it since the framing */
} MapPreviewCam;

/* The rules a preview's drags and keys go by: the map editor's 3D view's,
 * the free camera's with a turning drag that only turns and no arrow keys
 * (the host moves the camera on those itself). */
void mapPreviewCamRules(Scene3dFreeCamRules *r);

/* A camera on the middle of the map, not yet framed. */
void mapPreviewCamInit(MapPreviewCam *c);

/* The zoom at which squares minX..maxX, minY..maxY all fit a w x h picture
 * seen from (cx, cy) at this slide and heading: the least zoom that keeps
 * every corner of the box within MAP_PREVIEW_CAM_FILL of the picture's
 * middle, held to the view's zoom range. */
float mapPreviewCamFitZoom(float cx, float cy, float slide, float heading,
                           int minX, int minY, int maxX, int maxY,
                           float w, float h);

/* Frames the camera on the box for a w x h picture and makes that the place
 * a reset goes back to. Leaves a camera the player has moved where it is,
 * other than taking the new framing's zoom as the furthest it may go. */
void mapPreviewCamFrame(MapPreviewCam *c, int minX, int minY, int maxX,
                        int maxY, float w, float h);

/* Back to the framing. */
void mapPreviewCamReset(MapPreviewCam *c);

/* A turning drag of turnDx pixels across, the tilt keys held for dt seconds
 * (tiltKeys + away from the ground, as Scene3dFreeCamInput's), zoomSteps
 * wheel notches (+ nearer) and zoomBy, a share of a notch from a held
 * trigger or a pinch (+ nearer). The slide stays at MAP_PREVIEW_CAM_SLIDE_MIN
 * or above. Returns the SCENE3D_FREECAM_* bits of what changed. */
unsigned mapPreviewCamInput(MapPreviewCam *c, float turnDx, float tiltKeys,
                            float dt, int zoomSteps, float zoomBy);

/* How much nearer than the framing the camera is: 1 framed, more when
 * nearer. For the "1.50x" a preview shows in its corner. */
float mapPreviewCamZoomShown(const MapPreviewCam *c);

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_CAM_H */
