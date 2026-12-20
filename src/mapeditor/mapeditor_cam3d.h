/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor 3D Camera
 *Filename:      mapeditor_cam3d.h
 *Purpose:
 *  The map editor's 3D view's camera as numbers, with
 *  nothing drawn. The wheel and the zoom keys step it along
 *  the free camera's zoom rungs as the game's 3D view does,
 *  raising it past the furthest towards straight down and
 *  on to the 2D canvas (scene3d_freecam.h). A tilt, by Page
 *  Up and Page Down or a turning drag that tilts, turns the
 *  camera about the point it looks at and leaves the map
 *  drawn as big as it was: the rig's own distance and its
 *  lens both go with the tilt, so the view's zoom is changed
 *  to take that back out. (A map preview holds the lens
 *  instead, map_preview_cam.h; here it has to be the rig's,
 *  for the change to the 2D canvas.) A right drag across
 *  turns it and up and down tilts it, as a preview's does.
 *  That zoom is then off
 *  the rungs; the next zoom step goes from the eye where it
 *  is to the next rung that way.
 *********************************************************/

#ifndef MAPEDITOR_CAM3D_H
#define MAPEDITOR_CAM3D_H

#include <stdbool.h>

#include "../gui/sdl3/scene3d/scene3d_freecam.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The slide the camera starts at and a reset puts back. */
#define ME_CAM3D_DEFAULT_SLIDE 0.30f
/* Slide per pixel of a turning drag up the picture (towards straight down),
 * as a map preview's (MAP_PREVIEW_CAM_TILT_PER_PX). */
#define ME_CAM3D_TILT_PER_PX 0.004f

typedef struct MeCam3d {
  Scene3dFreeCam cam;  /* x, y, heading, slide; cam.zoom is the view's zoom */
  bool  offRungs;      /* cam.zoom was set by a tilt, to keep the size */
  float pictureW, pictureH; /* the picture the rig's distance is for */
} MeCam3d;

/* The rules the editor's drags and keys go by: the free camera's, with a
 * turning drag up and down that tilts, as a map preview's does, and no
 * arrow keys dragging the picture (meView3dKeys moves the camera on those
 * by squares a second instead). */
void meCam3dRules(Scene3dFreeCamRules *r);

/* Looking at (x, y) from the south at ME_CAM3D_DEFAULT_SLIDE and the rig's
 * own distance, for a picture not yet drawn. */
void meCam3dInit(MeCam3d *c, float x, float y);

/* The picture the camera is drawn into, in pixels: the rig's distance at the
 * top of the slide goes with its shape. */
void meCam3dSetPicture(MeCam3d *c, float w, float h);

/* The zoom the view is drawn at: on the rungs, the rung the slide allows
 * nearest the player's (scene3dFreeCamDrawnZoom); off them, the zoom a tilt
 * left, with the squares shown held between the least and the most the rungs
 * show at the ends of the slide and the zoom to what a view can be drawn at. */
float meCam3dDrawnZoom(const MeCam3d *c);

/* How far the eye stands from the point it looks at, in squares, as a view
 * draws it from this camera on flat ground. */
float meCam3dEyeDistance(const MeCam3d *c);

/* How many squares the picture shows from top to bottom at the distance of
 * the point it looks at: what a tilt keeps. */
float meCam3dSpan(const MeCam3d *c);

/* A turning drag of dx, dy pixels by the rules r: across turns the camera,
 * and up and down tilts it about the point it looks at, without zooming,
 * where the rules let it (up, dy negative, towards straight down). A drag
 * stops at straight down and never makes the change to the 2D canvas.
 * Returns the SCENE3D_FREECAM_* bits of what changed. */
unsigned meCam3dTurn(MeCam3d *c, const Scene3dFreeCamRules *r, float dx,
                     float dy);

/* This frame's wheel and zoom keys (zoomSteps, + nearer), tilt keys held
 * (tiltKeys, + away from the ground) for dt seconds and a fresh tilt key
 * press away from the ground, by the rules r. A tilt does not zoom; the zoom
 * steps go as scene3dFreeCamApply takes them, from the rung the eye is on or
 * from the eye where a tilt left it to the next rung that way. Returns the
 * SCENE3D_FREECAM_* bits of what changed, SCENE3D_FREECAM_ZOOM_PAST being
 * the change to the 2D canvas. */
unsigned meCam3dHands(MeCam3d *c, const Scene3dFreeCamRules *r, int zoomSteps,
                      float tiltKeys, bool tiltUpPress, float dt);

#ifdef __cplusplus
}
#endif

#endif /* MAPEDITOR_CAM3D_H */
