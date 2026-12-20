/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor 3D Camera
 *Filename:      mapeditor_cam3d.c
 *Purpose:
 *  See mapeditor_cam3d.h.
 *********************************************************/

#include "mapeditor_cam3d.h"

#include <math.h>
#include <string.h>

#include "../gui/sdl3/scene3d/scene3d_camera.h"
#include "../gui/sdl3/scene3d/scene3d_view.h" /* SCENE3D_VIEW_ZOOM_MIN, _MAX */

/* Squares across a map (MAP_ARRAY_SIZE). */
#define ME_CAM3D_MAP_MIDDLE 128.0f
/* How close two zooms may be and still be the same rung. */
#define ME_CAM3D_SAME_ZOOM 1e-4f

void meCam3dRules(Scene3dFreeCamRules *r) {
  scene3dFreeCamRulesInit(r);
  r->tiltPerPx = ME_CAM3D_TILT_PER_PX;
  r->keyPanPx = 0.0f;
}

void meCam3dInit(MeCam3d *c, float x, float y) {
  memset(c, 0, sizeof *c);
  c->cam.x = isfinite(x) ? x : ME_CAM3D_MAP_MIDDLE;
  c->cam.y = isfinite(y) ? y : ME_CAM3D_MAP_MIDDLE;
  c->cam.heading = 0.0f;
  c->cam.slide = ME_CAM3D_DEFAULT_SLIDE;
  c->cam.zoom = 1.0f;
  c->offRungs = false;
  c->pictureW = 1.0f;
  c->pictureH = 1.0f;
}

void meCam3dSetPicture(MeCam3d *c, float w, float h) {
  if (w >= 1.0f && h >= 1.0f) {
    c->pictureW = w;
    c->pictureH = h;
  }
}

/* How far the rig puts the eye from what it looks at at this slide, before
 * any zoom: the editor's camera has no tank, so it is a tank's framing
 * (item 0), as the view places it with its focus set. */
static float rigDistance(const MeCam3d *c, float slide) {
  return scene3dCameraRigDistance(slide, 0.0f, c->pictureW, c->pictureH);
}

/* How much of the ground the rig shows from top to bottom of the picture at
 * the distance it looks at, in squares, at this slide and before any zoom.
 * The lens narrows as the slide goes towards straight down, so this and not
 * the eye's distance is what says how big the map is drawn. */
static float rigSpan(const MeCam3d *c, float slide) {
  return 2.0f * rigDistance(c, slide) * tanf(scene3dCameraRigFov(slide) * 0.5f);
}

/* The least and the most the rungs show at the ends of the slide: the
 * nearest rung low behind and the furthest straight down. */
static float leastSpan(const MeCam3d *c) {
  return rigSpan(c, 0.0f) / scene3dCameraZoomNearest(0.0f);
}

static float mostSpan(const MeCam3d *c) {
  return scene3dFreeCamFurthestZoom() * rigSpan(c, 1.0f);
}

/* The view's zoom that shows `span` squares at this slide, the span held
 * between the rungs' least and most and the zoom to what a view can be
 * drawn at. */
static float zoomForSpan(const MeCam3d *c, float span, float slide) {
  const float lo = leastSpan(c), hi = mostSpan(c);
  if (!(span > lo)) span = lo;
  if (span > hi) span = hi;
  const float rig = rigSpan(c, slide);
  float zoom = rig > 0.0f ? span / rig : 1.0f;
  if (!(zoom > SCENE3D_VIEW_ZOOM_MIN)) zoom = SCENE3D_VIEW_ZOOM_MIN;
  if (zoom > SCENE3D_VIEW_ZOOM_MAX) zoom = SCENE3D_VIEW_ZOOM_MAX;
  return zoom;
}

float meCam3dDrawnZoom(const MeCam3d *c) {
  if (!c->offRungs) {
    return scene3dFreeCamDrawnZoom(&c->cam);
  }
  return zoomForSpan(c, c->cam.zoom * rigSpan(c, c->cam.slide), c->cam.slide);
}

float meCam3dEyeDistance(const MeCam3d *c) {
  return meCam3dDrawnZoom(c) * rigDistance(c, c->cam.slide);
}

float meCam3dSpan(const MeCam3d *c) {
  return meCam3dDrawnZoom(c) * rigSpan(c, c->cam.slide);
}

/* The rung zoom next to `zoom` the way asked at this slide, among the rungs
 * the slide allows: the nearest rung further than it for out, the furthest
 * rung nearer than it for in. false when there is none that way. */
static bool nextRung(float zoom, float slide, bool out, float *rung) {
  const float nearest = scene3dCameraZoomNearest(slide);
  bool found = false;
  for (int i = 0; i < SCENE3D_CAM_ZOOM_RUNGS; i++) {
    const float k = scene3dCameraZoomRung(i);
    if (k > nearest + 1e-4f) continue;
    const float z = 1.0f / k;
    if (out ? z > zoom * (1.0f + ME_CAM3D_SAME_ZOOM)
            : z < zoom * (1.0f - ME_CAM3D_SAME_ZOOM)) {
      if (!found || (out ? z < *rung : z > *rung)) *rung = z;
      found = true;
    }
  }
  return found;
}

/* The free camera's turn and tilt for this input, its zoom steps left out,
 * with the map drawn as big as it was if the slide changed. */
static unsigned tiltKeepingSize(MeCam3d *c, const Scene3dFreeCamRules *r,
                               const Scene3dFreeCamInput *in) {
  Scene3dFreeCamInput tilt = *in;
  tilt.zoomSteps = 0;
  const float span = meCam3dSpan(c);
  const float slideBefore = c->cam.slide;
  unsigned changed = scene3dFreeCamApply(&c->cam, r, &tilt);
  if (c->cam.slide != slideBefore) {
    /* The rig's distance and its lens go with the slide, and the zoom is a
       multiple of the distance: the zoom takes both changes back out, so
       the camera tilts about what it looks at and does not zoom. */
    c->cam.zoom = zoomForSpan(c, span, c->cam.slide);
    c->offRungs = true;
  }
  return changed;
}

unsigned meCam3dTurn(MeCam3d *c, const Scene3dFreeCamRules *r, float dx,
                     float dy) {
  Scene3dFreeCamInput in;
  memset(&in, 0, sizeof in);
  in.turnDx = dx;
  in.turnDy = dy;
  return tiltKeepingSize(c, r, &in);
}

/* Zoom steps from a zoom a tilt left off the rungs, as scene3dFreeCamApply
 * takes them from a rung: a step in first lowers the camera towards the low
 * camera behind, and then comes to the next rung nearer than the eye; a step
 * out comes to the next rung further than the eye, or past the furthest
 * raises the camera towards straight down, and one more step from straight
 * down is the change to the 2D canvas. Once on a rung the rest of the steps
 * are the free camera's. */
static unsigned stepsOffRungs(MeCam3d *c, const Scene3dFreeCamRules *r,
                              int steps) {
  unsigned changed = 0;
  /* What the eye is drawn at is where the steps go from. */
  c->cam.zoom = meCam3dDrawnZoom(c);
  float slide = c->cam.slide;
  const float slideBefore = slide;
  float rung = 0.0f;
  if (steps > 0) {
    while (steps > 0 && slide > 0.0f) {
      slide -= SCENE3D_FREECAM_ZOOM_TILT;
      steps--;
    }
    if (!(slide > 0.0f)) slide = 0.0f;
    c->cam.slide = slide;
    if (steps > 0 && nextRung(c->cam.zoom, slide, false, &rung)) {
      c->cam.zoom = rung;
      c->offRungs = false;
      steps--;
      changed |= SCENE3D_FREECAM_ZOOMED;
    }
  } else if (steps < 0) {
    if (nextRung(c->cam.zoom, slide, true, &rung)) {
      c->cam.zoom = rung;
      c->offRungs = false;
      steps++;
      changed |= SCENE3D_FREECAM_ZOOMED;
    } else {
      while (steps < 0 && slide < 1.0f) {
        slide += SCENE3D_FREECAM_ZOOM_TILT;
        steps++;
      }
      if (slide > 1.0f) slide = 1.0f;
      c->cam.slide = slide;
      if (steps < 0) {
        changed |= SCENE3D_FREECAM_ZOOM_PAST;
        steps = 0;
      }
    }
  }
  if (c->cam.slide != slideBefore) {
    changed |= SCENE3D_FREECAM_TILTED;
  }
  if (steps != 0 && !c->offRungs) {
    Scene3dFreeCamInput in;
    memset(&in, 0, sizeof in);
    in.zoomSteps = steps;
    changed |= scene3dFreeCamApply(&c->cam, r, &in);
  }
  return changed;
}

unsigned meCam3dHands(MeCam3d *c, const Scene3dFreeCamRules *r, int zoomSteps,
                      float tiltKeys, bool tiltUpPress, float dt) {
  Scene3dFreeCamInput in;
  memset(&in, 0, sizeof in);
  in.dt = dt;
  in.tiltKeys = tiltKeys;
  in.tiltUpPress = tiltUpPress;
  unsigned changed = tiltKeepingSize(c, r, &in);
  if ((changed & SCENE3D_FREECAM_ZOOM_PAST) || zoomSteps == 0) {
    return changed;
  }
  if (c->offRungs) {
    return changed | stepsOffRungs(c, r, zoomSteps);
  }
  memset(&in, 0, sizeof in);
  in.zoomSteps = zoomSteps;
  return changed | scene3dFreeCamApply(&c->cam, r, &in);
}
