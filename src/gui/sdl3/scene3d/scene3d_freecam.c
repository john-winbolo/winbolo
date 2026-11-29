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
 *Filename:      scene3d_freecam.c
 *Purpose:
 *  What the mouse and the keys do to a 3D camera the player
 *  moves. See scene3d_freecam.h.
 *********************************************************/

#include "scene3d_freecam.h"

#include <math.h>

#include "scene3d_camera.h" /* scene3dCameraGroundMove */
#include "scene3d_view.h"   /* SCENE3D_VIEW_ZOOM_MIN, SCENE3D_VIEW_ZOOM_MAX */

#define FREECAM_TWO_PI 6.2831853f
/* Squares across a map (MAP_ARRAY_SIZE). */
#define FREECAM_MAP_SQUARES 256.0f

static float clampSlide(float slide) {
  if (!(slide > 0.0f)) return 0.0f;
  return slide > 1.0f ? 1.0f : slide;
}

static void keepOnMap(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r) {
  if (cam->x < 0.0f) cam->x = 0.0f;
  if (cam->y < 0.0f) cam->y = 0.0f;
  if (cam->x > r->mapSize) cam->x = r->mapSize;
  if (cam->y > r->mapSize) cam->y = r->mapSize;
}

void scene3dFreeCamRulesInit(Scene3dFreeCamRules *r) {
  r->turnPerPx = SCENE3D_FREECAM_TURN_PER_PX;
  r->tiltPerPx = 0.0f;
  r->lookPerPx = 0.0f;
  r->wheelTilt = SCENE3D_FREECAM_WHEEL_TILT;
  r->wheelZoom = SCENE3D_FREECAM_WHEEL_ZOOM;
  r->keyTilt = SCENE3D_FREECAM_KEY_TILT;
  r->keyPanPx = SCENE3D_FREECAM_KEY_PAN_PX;
  r->keyPanSpan = 0.0f;
  r->panMost = SCENE3D_FREECAM_PAN_MOST;
  r->zoomMin = SCENE3D_VIEW_ZOOM_MIN;
  r->zoomMax = SCENE3D_VIEW_ZOOM_MAX;
  r->mapSize = FREECAM_MAP_SQUARES;
}

unsigned scene3dFreeCamApply(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                             const Scene3dFreeCamInput *in) {
  unsigned changed = 0;
  if (r->turnPerPx != 0.0f && in->turnDx != 0.0f) {
    /* The ground goes the way the pointer does. */
    float h = fmodf(cam->heading - in->turnDx * r->turnPerPx, FREECAM_TWO_PI);
    if (h < 0.0f) h += FREECAM_TWO_PI;
    cam->heading = h;
    changed |= SCENE3D_FREECAM_TURNED;
  }
  float slide = cam->slide;
  if (r->tiltPerPx != 0.0f && in->turnDy != 0.0f) {
    /* A drag up looks more nearly straight down. */
    slide = clampSlide(slide - in->turnDy * r->tiltPerPx);
  }
  if (in->wheel != 0.0f) {
    if (in->wheelTilts) {
      if (r->wheelTilt != 0.0f) {
        slide = clampSlide(slide - in->wheel * r->wheelTilt);
      }
    } else if (r->wheelZoom > 0.0f) {
      if (in->wheel < 0.0f && cam->zoom >= r->zoomMax) {
        changed |= SCENE3D_FREECAM_ZOOM_PAST;
      }
      float zoom = cam->zoom * (in->wheel > 0.0f ? 1.0f / r->wheelZoom
                                                 : r->wheelZoom);
      if (!(zoom > r->zoomMin)) zoom = r->zoomMin;
      if (zoom > r->zoomMax) zoom = r->zoomMax;
      if (zoom != cam->zoom) {
        cam->zoom = zoom;
        changed |= SCENE3D_FREECAM_ZOOMED;
      }
    }
  }
  if (r->keyTilt != 0.0f && in->tiltKeys != 0.0f && in->dt > 0.0f) {
    slide = clampSlide(slide + in->tiltKeys * in->dt * r->keyTilt);
  }
  if (slide != cam->slide) {
    cam->slide = slide;
    changed |= SCENE3D_FREECAM_TILTED;
  }
  return changed;
}

void scene3dFreeCamMoveBy(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                          float ax, float ay, float bx, float by) {
  /* A pixel near the horizon is a long way off; one step is held to a few
     squares so the camera cannot be thrown across the map. */
  float dx = ax - bx, dy = ay - by;
  float len = sqrtf(dx * dx + dy * dy);
  float most = r->panMost * (cam->zoom > 1.0f ? cam->zoom : 1.0f);
  if (len > most && len > 0.0f) {
    dx *= most / len;
    dy *= most / len;
  }
  cam->x += dx;
  cam->y += dy;
  keepOnMap(cam, r);
}

bool scene3dFreeCamKeyDrag(const Scene3dFreeCamRules *r,
                           const Scene3dFreeCamInput *in, float w, float h,
                           float pxScale, float from[2], float to[2]) {
  if (r->keyPanPx <= 0.0f || (in->panAcross == 0.0f && in->panAhead == 0.0f) ||
      !(in->dt > 0.0f)) {
    return false;
  }
  const float step = r->keyPanPx * in->dt * pxScale;
  from[0] = w * 0.5f;
  from[1] = h * 0.7f;
  /* The picture is dragged the other way across: the camera goes right as
     the ground goes left. Up drags it down, which brings the ground ahead
     nearer. */
  to[0] = from[0] - in->panAcross * step;
  to[1] = from[1] + in->panAhead * step;
  return true;
}

bool scene3dFreeCamKeyMove(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                           const Scene3dFreeCamInput *in, float yaw,
                           float span) {
  if (r->keyPanSpan <= 0.0f || (in->panAcross == 0.0f && in->panAhead == 0.0f)) {
    return false;
  }
  float step = r->keyPanSpan * span * in->dt;
  float dx = 0.0f, dy = 0.0f;
  scene3dCameraGroundMove(yaw, in->panAcross * step, in->panAhead * step, &dx,
                          &dy);
  cam->x += dx;
  cam->y += dy;
  keepOnMap(cam, r);
  return true;
}

void scene3dFreeCamLook(const Scene3dFreeCamRules *r, float dx, float dy,
                        float *yaw, float *pitch) {
  *yaw = dx * r->lookPerPx;
  *pitch = dy * r->lookPerPx;
}
