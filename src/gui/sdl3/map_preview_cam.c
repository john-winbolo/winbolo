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

/* The furthest a view can be drawn from, as its zoom (scene3d_view.h). */
#define PREVIEW_ZOOM_FURTHEST SCENE3D_VIEW_ZOOM_MAX

void mapPreviewCamRules(Scene3dFreeCamRules *r) {
  /* The map editor's 3D view's rules (mapeditor_view3d.c): a turning drag
     only turns, and the arrow keys are the host's. */
  scene3dFreeCamRulesInit(r);
  r->keyPanPx = 0.0f;
}

void mapPreviewCamInit(MapPreviewCam *c) {
  memset(c, 0, sizeof *c);
  c->homeX = c->homeY = 128.0f;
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
  if (c->cam.zoom > c->fitZoom) {
    c->cam.zoom = c->fitZoom;
  }
}

void mapPreviewCamReset(MapPreviewCam *c) {
  c->cam.x = c->homeX;
  c->cam.y = c->homeY;
  c->cam.heading = MAP_PREVIEW_CAM_HEADING;
  c->cam.slide = MAP_PREVIEW_CAM_SLIDE;
  c->cam.zoom = c->fitZoom;
  c->moved = false;
}

unsigned mapPreviewCamInput(MapPreviewCam *c, float turnDx, float tiltKeys,
                            float dt, int zoomSteps, float zoomBy) {
  unsigned changed = 0;
  if (turnDx != 0.0f || (tiltKeys != 0.0f && dt > 0.0f)) {
    Scene3dFreeCamRules rules;
    Scene3dFreeCamInput in;
    mapPreviewCamRules(&rules);
    memset(&in, 0, sizeof in);
    in.dt = dt;
    in.turnDx = turnDx;
    in.tiltKeys = tiltKeys;
    changed |= scene3dFreeCamApply(&c->cam, &rules, &in);
    if (c->cam.slide < MAP_PREVIEW_CAM_SLIDE_MIN) {
      c->cam.slide = MAP_PREVIEW_CAM_SLIDE_MIN;
    }
  }
  float notches = (float)zoomSteps + zoomBy;
  if (notches != 0.0f && isfinite(notches)) {
    float furthest = c->fitZoom > MAP_PREVIEW_CAM_ZOOM_NEAREST
                         ? c->fitZoom
                         : MAP_PREVIEW_CAM_ZOOM_NEAREST;
    float zoom = c->cam.zoom * powf(MAP_PREVIEW_CAM_ZOOM_STEP, -notches);
    if (zoom < MAP_PREVIEW_CAM_ZOOM_NEAREST) zoom = MAP_PREVIEW_CAM_ZOOM_NEAREST;
    if (zoom > furthest) zoom = furthest;
    if (zoom != c->cam.zoom) {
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
  if (!(c->cam.zoom > 0.0f)) {
    return 1.0f;
  }
  return c->fitZoom / c->cam.zoom;
}
