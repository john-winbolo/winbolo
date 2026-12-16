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
 *Filename:      map_preview_cam.c
 *Purpose:
 *  See map_preview_cam.h.
 *********************************************************/

#include "map_preview_cam.h"

#include <math.h>
#include <string.h>

#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_view.h"

/* The furthest a framing goes, as a view's zoom at the framing's slide. */
#define PREVIEW_ZOOM_FURTHEST 24.0f

void mapPreviewCamRules(Scene3dFreeCamRules *r) {
  /* The map editor's 3D view's rules (mapeditor_view3d.c), with a turning
     drag up and down that tilts as well, and the arrow keys left to the
     host. */
  scene3dFreeCamRulesInit(r);
  r->tiltPerPx = MAP_PREVIEW_CAM_TILT_PER_PX;
  r->keyPanPx = 0.0f;
}

float mapPreviewCamFov(void) {
  return scene3dCameraRigFov(MAP_PREVIEW_CAM_SLIDE);
}

/* How far the rig puts the eye from what it looks at, at this slide, for
 * the picture last framed. */
static float rigDistance(const MapPreviewCam *c, float slide) {
  return scene3dCameraRigDistance(slide, 0.0f, c->pictureW, c->pictureH);
}

/* The view's zoom that puts the eye `eye` squares from what it looks at at
 * this slide, held to what a view can be drawn at. */
static float zoomForEye(const MapPreviewCam *c, float eye, float slide) {
  float rig = rigDistance(c, slide);
  float zoom = rig > 0.0f ? eye / rig : 1.0f;
  if (!(zoom > SCENE3D_VIEW_ZOOM_MIN)) zoom = SCENE3D_VIEW_ZOOM_MIN;
  if (zoom > SCENE3D_VIEW_ZOOM_MAX) zoom = SCENE3D_VIEW_ZOOM_MAX;
  return zoom;
}

/* How far from what it looks at the framing puts the eye. */
static float framedEye(const MapPreviewCam *c) {
  return c->fitZoom * rigDistance(c, MAP_PREVIEW_CAM_SLIDE);
}

/* And the nearest the wheel brings it. */
static float nearestEye(const MapPreviewCam *c) {
  float eye = MAP_PREVIEW_CAM_ZOOM_NEAREST * rigDistance(c, MAP_PREVIEW_CAM_SLIDE);
  float furthest = framedEye(c);
  return eye < furthest ? eye : furthest;
}

float mapPreviewCamEyeDistance(const MapPreviewCam *c) {
  return c->cam.zoom * rigDistance(c, c->cam.slide);
}

void mapPreviewCamInit(MapPreviewCam *c) {
  memset(c, 0, sizeof *c);
  c->homeX = c->homeY = 128.0f;
  c->pictureW = 1.0f;
  c->pictureH = 1.0f;
  c->cam.x = c->cam.y = 128.0f;
  c->cam.heading = MAP_PREVIEW_CAM_HEADING;
  c->cam.slide = MAP_PREVIEW_CAM_SLIDE;
  c->fitZoom = PREVIEW_ZOOM_FURTHEST;
  c->cam.zoom = c->fitZoom;
}

/* The camera of a view at this slide, heading and zoom looking at (cx, cy)
 * on flat ground, for a w x h picture: placed by one update with no time
 * gone, as a view's first frame places it, and moved out by the zoom as a
 * view does after each update. Its own entity state, so the shake and the
 * player's wreck of a game being drawn elsewhere are neither read nor
 * taken. */
static void framingCamera(Scene3dCamera *cam, float cx, float cy, float slide,
                          float heading, float zoom, float w, float h) {
  static Scene3dEntityState *own = NULL;
  if (own == NULL) {
    own = scene3dEntityStateCreate();
  }
  scene3dCameraInit(cam);
  cam->entities = own;
  cam->shakeOff = true;
  scene3dCameraSetViewport(cam, w, h);
  scene3dCameraSetSlide(cam, slide);
  scene3dCameraSetOffTank(cam, true);
  scene3dCameraHoldFov(cam, mapPreviewCamFov());
  scene3dCameraUpdate(cam, cx, 0.0f, cy, heading, 0.0f);
  scene3dCameraZoom(cam, zoom);
}

/* Whether every corner of the box lies within the fill of the picture's
 * middle, and in front of the camera. */
static bool boxFits(const Scene3dCamera *cam, int minX, int minY, int maxX,
                    int maxY) {
  const float xs[2] = {(float)minX, (float)maxX + 1.0f};
  const float ys[2] = {(float)minY, (float)maxY + 1.0f};
  for (int i = 0; i < 2; i++) {
    for (int j = 0; j < 2; j++) {
      float clip[4];
      scene3dMatTransform(clip, cam->viewProj, xs[i], 0.0f, ys[j], 1.0f);
      if (!(clip[3] > 0.0f)) {
        return false;
      }
      float nx = clip[0] / clip[3], ny = clip[1] / clip[3];
      if (fabsf(nx) > MAP_PREVIEW_CAM_FILL || fabsf(ny) > MAP_PREVIEW_CAM_FILL) {
        return false;
      }
    }
  }
  return true;
}

float mapPreviewCamFitZoom(float cx, float cy, float slide, float heading,
                           int minX, int minY, int maxX, int maxY, float w,
                           float h) {
  if (!(w >= 1.0f) || !(h >= 1.0f) || maxX < minX || maxY < minY) {
    return 1.0f;
  }
  Scene3dCamera cam;
  framingCamera(&cam, cx, cy, slide, heading, PREVIEW_ZOOM_FURTHEST, w, h);
  if (!boxFits(&cam, minX, minY, maxX, maxY)) {
    return PREVIEW_ZOOM_FURTHEST;
  }
  /* The picture of the box only grows as the camera comes nearer, so the
     least zoom that still fits is found by halving. */
  float lo = SCENE3D_VIEW_ZOOM_MIN, hi = PREVIEW_ZOOM_FURTHEST;
  framingCamera(&cam, cx, cy, slide, heading, lo, w, h);
  if (boxFits(&cam, minX, minY, maxX, maxY)) {
    return lo;
  }
  for (int i = 0; i < 24; i++) {
    float mid = 0.5f * (lo + hi);
    framingCamera(&cam, cx, cy, slide, heading, mid, w, h);
    if (boxFits(&cam, minX, minY, maxX, maxY)) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return hi;
}

void mapPreviewCamFrame(MapPreviewCam *c, int minX, int minY, int maxX,
                        int maxY, float w, float h) {
  if (maxX < minX || maxY < minY) {
    minX = minY = 0;
    maxX = maxY = 255;
  }
  /* The eye's distance before the picture's size changes the rig's. */
  const float eye = mapPreviewCamEyeDistance(c);
  if (w >= 1.0f && h >= 1.0f) {
    c->pictureW = w;
    c->pictureH = h;
  }
  c->homeX = 0.5f * ((float)minX + (float)maxX + 1.0f);
  c->homeY = 0.5f * ((float)minY + (float)maxY + 1.0f);
  c->fitZoom = mapPreviewCamFitZoom(c->homeX, c->homeY, MAP_PREVIEW_CAM_SLIDE,
                                    MAP_PREVIEW_CAM_HEADING, minX, minY, maxX,
                                    maxY, w, h);
  c->framed = true;
  if (!c->moved) {
    mapPreviewCamReset(c);
    return;
  }
  /* A moved camera keeps its eye where it was, no further than the new
     framing's. */
  const float furthest = framedEye(c);
  c->cam.zoom = zoomForEye(c, eye < furthest ? eye : furthest, c->cam.slide);
}

void mapPreviewCamReset(MapPreviewCam *c) {
  c->cam.x = c->homeX;
  c->cam.y = c->homeY;
  c->cam.heading = MAP_PREVIEW_CAM_HEADING;
  c->cam.slide = MAP_PREVIEW_CAM_SLIDE;
  c->cam.zoom = c->fitZoom;
  c->moved = false;
}

unsigned mapPreviewCamInput(MapPreviewCam *c, float turnDx, float tiltDy,
                            float tiltKeys, float dt, int zoomSteps,
                            float zoomBy) {
  unsigned changed = 0;
  if (turnDx != 0.0f || tiltDy != 0.0f || (tiltKeys != 0.0f && dt > 0.0f)) {
    Scene3dFreeCamRules rules;
    Scene3dFreeCamInput in;
    mapPreviewCamRules(&rules);
    memset(&in, 0, sizeof in);
    in.dt = dt;
    in.turnDx = turnDx;
    in.turnDy = tiltDy;
    in.tiltKeys = tiltKeys;
    const float eye = mapPreviewCamEyeDistance(c);
    const float slideBefore = c->cam.slide;
    changed |= scene3dFreeCamApply(&c->cam, &rules, &in);
    if (c->cam.slide < MAP_PREVIEW_CAM_SLIDE_MIN) {
      c->cam.slide = MAP_PREVIEW_CAM_SLIDE_MIN;
    }
    if (c->cam.slide == slideBefore) {
      changed &= ~SCENE3D_FREECAM_TILTED;
    } else {
      /* The rig's distance goes with the slide, and the zoom is a multiple
         of it: the zoom takes the change back out, so the camera tilts
         about what it looks at and the eye stays as far from it. */
      c->cam.zoom = zoomForEye(c, eye, c->cam.slide);
      changed |= SCENE3D_FREECAM_TILTED;
    }
  }
  float notches = (float)zoomSteps + zoomBy;
  if (notches != 0.0f && isfinite(notches)) {
    /* The wheel's ends are distances of the eye, so a tilt neither lets it
       go further nor stops it short. */
    const float eyeBefore = mapPreviewCamEyeDistance(c);
    float eye = eyeBefore * powf(MAP_PREVIEW_CAM_ZOOM_STEP, -notches);
    const float nearest = nearestEye(c), furthest = framedEye(c);
    if (eye < nearest) eye = nearest;
    if (eye > furthest) eye = furthest;
    float zoom = zoomForEye(c, eye, c->cam.slide);
    if (fabsf(zoom - c->cam.zoom) > 1e-5f * c->cam.zoom) {
      c->cam.zoom = zoom;
      changed |= SCENE3D_FREECAM_ZOOMED;
    }
  }
  if (changed != 0) {
    c->moved = true;
  }
  return changed;
}

float mapPreviewCamZoomShown(const MapPreviewCam *c) {
  float eye = mapPreviewCamEyeDistance(c);
  if (!(eye > 0.0f)) {
    return 1.0f;
  }
  return framedEye(c) / eye;
}
