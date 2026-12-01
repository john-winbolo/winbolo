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

#include "scene3d_camera.h" /* scene3dCameraGroundMove, the zoom rungs */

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
  r->keyTilt = SCENE3D_FREECAM_KEY_TILT;
  r->keyPanPx = SCENE3D_FREECAM_KEY_PAN_PX;
  r->keyPanSpan = 0.0f;
  r->keyPanSquares = 0.0f;
  r->windowSquares = 0.0f;
  r->panMost = SCENE3D_FREECAM_PAN_MOST;
  r->mapSize = FREECAM_MAP_SQUARES;
}

unsigned scene3dFreeCamApply(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                             const Scene3dFreeCamInput *in) {
  unsigned changed = 0;
  const float slideBefore = cam->slide;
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
  if (r->keyTilt != 0.0f && in->tiltKeys != 0.0f && in->dt > 0.0f) {
    slide = clampSlide(slide + in->tiltKeys * in->dt * r->keyTilt);
  }
  /* Zooming out past the furthest rung carries on by raising the camera
     towards straight down, and zooming in from up there brings it back
     down before it comes any nearer. */
  int steps = in->zoomSteps;
  while (steps < 0 && scene3dCameraZoomStep(cam->zoom, -1, slide) == cam->zoom &&
         slide < 1.0f) {
    slide += SCENE3D_FREECAM_ZOOM_TILT;
    steps++;
  }
  while (steps > 0 && slide > 0.0f) {
    slide -= SCENE3D_FREECAM_ZOOM_TILT;
    steps--;
  }
  slide = clampSlide(slide);
  /* One step out past that, straight down at the furthest rung, is the
     change to the 2D view; so is a fresh press of a tilt key away from the
     ground with the camera already straight down. */
  bool past = steps < 0 && slide >= 1.0f &&
              scene3dCameraZoomStep(cam->zoom, -1, slide) == cam->zoom;
  if (in->tiltUpPress && slideBefore >= 1.0f) past = true;
  if (past) {
    changed |= SCENE3D_FREECAM_ZOOM_PAST;
    steps = 0;
  }
  if (steps != 0) {
    float zoom = scene3dCameraZoomStep(cam->zoom, steps, slide);
    if (zoom != cam->zoom) {
      cam->zoom = zoom;
      changed |= SCENE3D_FREECAM_ZOOMED;
    }
  }
  if (slide != cam->slide) {
    cam->slide = slide;
    changed |= SCENE3D_FREECAM_TILTED;
  }
  return changed;
}

float scene3dFreeCamDrawnZoom(const Scene3dFreeCam *cam) {
  return scene3dCameraZoomAllowed(cam->zoom, cam->slide);
}

float scene3dFreeCamFurthestZoom(void) {
  return 1.0f / scene3dCameraZoomRung(0);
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
  float rate = r->keyPanSquares > 0.0f ? r->keyPanSquares
                                        : r->keyPanSpan * span;
  if (!(rate > 0.0f) || (in->panAcross == 0.0f && in->panAhead == 0.0f)) {
    return false;
  }
  float step = rate * in->dt;
  float dx = 0.0f, dy = 0.0f;
  scene3dCameraGroundMove(yaw, in->panAcross * step, in->panAhead * step, &dx,
                          &dy);
  cam->x += dx;
  cam->y += dy;
  keepOnMap(cam, r);
  return true;
}

/* The squares one side of the window's middle may be at with the window
   holding the tank, (lo..hi), and on the map. False for none. */
static bool windowMiddles(float tank, float half, float mapSize, int *lo,
                          int *hi) {
  /* The window is the squares middle - half to middle + half, so it reaches
     from middle - half to middle + half + 1; the tank is a square wide about
     where it is. */
  int tankLo = (int)ceilf(tank - half - 0.5f);
  int tankHi = (int)floorf(tank + half - 0.5f);
  int mapLo = (int)half + 1;
  int mapHi = (int)mapSize - 1 - (int)half;
  *lo = tankLo > mapLo ? tankLo : mapLo;
  *hi = tankHi < mapHi ? tankHi : mapHi;
  if (*lo > *hi) {
    /* A tank against the map's edge: the tank first. */
    *lo = tankLo;
    *hi = tankHi;
  }
  return *lo <= *hi;
}

static float holdTo(float at, int lo, int hi) {
  float least = (float)lo + 0.5f, most = (float)hi + 0.5f;
  if (at < least) return least;
  if (at > most) return most;
  return at;
}

bool scene3dFreeCamHoldToWindow(Scene3dFreeCam *cam,
                                const Scene3dFreeCamRules *r, float tankX,
                                float tankY) {
  if (!(r->windowSquares > 0.0f) || !isfinite(tankX) || !isfinite(tankY)) {
    return false;
  }
  const float half = floorf(r->windowSquares * 0.5f);
  const float x = cam->x, y = cam->y;
  int lo, hi;
  if (windowMiddles(tankX, half, r->mapSize, &lo, &hi)) {
    cam->x = holdTo(cam->x, lo, hi);
  }
  if (windowMiddles(tankY, half, r->mapSize, &lo, &hi)) {
    cam->y = holdTo(cam->y, lo, hi);
  }
  return cam->x != x || cam->y != y;
}

void scene3dFreeCamWindowSquare(const Scene3dFreeCam *cam, int *mapX,
                                int *mapY) {
  *mapX = (int)floorf(cam->x);
  *mapY = (int)floorf(cam->y);
}

void scene3dFreeCamLookTo(Scene3dFreeCam *cam, const Scene3dFreeCamRules *r,
                          float atX, float atY, float aheadX, float aheadY) {
  if (!isfinite(atX) || !isfinite(atY)) return;
  if (!isfinite(aheadX)) aheadX = 0.0f;
  if (!isfinite(aheadY)) aheadY = 0.0f;
  cam->x = atX - aheadX;
  cam->y = atY - aheadY;
  keepOnMap(cam, r);
}

bool scene3dFreeCamGroundSeen(const float origin[3], const float dir[3],
                              float reach, float out[2]) {
  if (!(reach > 0.0f)) return false;
  const float across = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
  if (dir[1] < 0.0f && origin[1] > 0.0f) {
    const float t = -origin[1] / dir[1];
    const float gx = dir[0] * t, gz = dir[2] * t;
    if (gx * gx + gz * gz <= reach * reach) {
      out[0] = origin[0] + gx;
      out[1] = origin[2] + gz;
      return true;
    }
  }
  if (!(across > 1.0e-6f)) return false;
  out[0] = origin[0] + dir[0] / across * reach;
  out[1] = origin[2] + dir[2] / across * reach;
  return true;
}

void scene3dFreeCamLook(const Scene3dFreeCamRules *r, float dx, float dy,
                        float *yaw, float *pitch) {
  *yaw = dx * r->lookPerPx;
  *pitch = dy * r->lookPerPx;
}
