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
 *Name:          Scene3D photo mode
 *Filename:      scene3d_photo.c
 *Purpose:
 *  The numbers behind the game's photo mode. See
 *  scene3d_photo.h.
 *********************************************************/

#include "scene3d_photo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL_events.h>

#include "scene3d_freecam.h" /* scene3dFreeCamHoldToWindow */

#define PHOTO_TWO_PI 6.2831853f
#define PHOTO_DEG    0.017453293f

Scene3dPhotoKind scene3dPhotoKindFor(const Scene3dPhotoPlace *place,
                                     Scene3dPhotoWhy *why) {
  Scene3dPhotoWhy because = SCENE3D_PHOTO_WHY_NONE;
  Scene3dPhotoKind kind = SCENE3D_PHOTO_NONE;
  if (place == NULL || !place->gameRunning) {
    because = SCENE3D_PHOTO_WHY_NO_GAME;
  } else if (!place->view3dShown) {
    because = SCENE3D_PHOTO_WHY_NO_3D;
  } else if (!place->haveTank) {
    /* Nothing of the world is drawn while the player waits to come back. */
    because = SCENE3D_PHOTO_WHY_NO_TANK;
  } else if (place->network) {
    kind = SCENE3D_PHOTO_IN_NETWORK_GAME;
    /* Never a paused world with a free camera in a shared game. */
    if (kind == SCENE3D_PHOTO_FULL) kind = SCENE3D_PHOTO_STILL;
    if (kind == SCENE3D_PHOTO_NONE) because = SCENE3D_PHOTO_WHY_NETWORK;
  } else {
    kind = place->soloPauseAllowed ? SCENE3D_PHOTO_FULL : SCENE3D_PHOTO_STILL;
  }
  if (why != NULL) *why = because;
  return kind;
}

/* ---- the flown camera ---- */

static float clampf(float v, float lo, float hi) {
  if (!(v > lo)) return lo; /* also catches a value that is not a number */
  return v > hi ? hi : v;
}

static float wrapHeading(float h) {
  if (!isfinite(h)) return 0.0f;
  h = fmodf(h, PHOTO_TWO_PI);
  if (h < 0.0f) h += PHOTO_TWO_PI;
  return h;
}

/* The shorter way from a to b, -pi..pi. */
static float headingGap(float a, float b) {
  float d = fmodf(b - a, PHOTO_TWO_PI);
  if (d > PHOTO_TWO_PI * 0.5f) d -= PHOTO_TWO_PI;
  if (d < -PHOTO_TWO_PI * 0.5f) d += PHOTO_TWO_PI;
  return d;
}

void scene3dPhotoBegin(Scene3dPhotoState *s, const Scene3dPhotoCam *cam) {
  if (s == NULL || cam == NULL) return;
  s->start = *cam;
  s->start.heading = wrapHeading(cam->heading);
  if (!(s->start.lens > 0.0f)) s->start.lens = 1.0f;
  s->want = s->start;
  s->shown = s->start;
}

float scene3dPhotoZoomFurthest(void) {
  return 1.0f / scene3dCameraZoomRung(0);
}

float scene3dPhotoZoomNearest(float slide) {
  return 1.0f / scene3dCameraZoomNearest(slide);
}

void scene3dPhotoTiltPose(float tilt, float *slide, float *lookPitch) {
  tilt = clampf(tilt, -1.0f, 1.0f);
  if (slide != NULL) *slide = tilt > 0.0f ? tilt : 0.0f;
  if (lookPitch != NULL) {
    /* Below the chase angle as far as a look round goes. */
    *lookPitch = tilt < 0.0f ? tilt * (SCENE3D_CAM_CHASE_PITCH -
                                       SCENE3D_CAM_LOOK_MIN_PITCH) *
                                   PHOTO_DEG
                             : 0.0f;
  }
}

void scene3dPhotoHold(Scene3dPhotoCam *cam, const Scene3dPhotoLimits *lim) {
  if (cam == NULL) return;
  cam->tilt = clampf(cam->tilt, -1.0f, 1.0f);
  cam->heading = wrapHeading(cam->heading);
  cam->lens = clampf(cam->lens, SCENE3D_PHOTO_LENS_MIN, 1.0f);
  {
    float slide = 0.0f;
    scene3dPhotoTiltPose(cam->tilt, &slide, NULL);
    cam->zoom = clampf(cam->zoom, scene3dPhotoZoomNearest(slide),
                       scene3dPhotoZoomFurthest());
  }
  if (lim == NULL) return;
  if (!isfinite(cam->x)) cam->x = lim->homeX;
  if (!isfinite(cam->y)) cam->y = lim->homeY;
  if (lim->travel > 0.0f) {
    float dx = cam->x - lim->homeX, dy = cam->y - lim->homeY;
    float len = sqrtf(dx * dx + dy * dy);
    if (len > lim->travel) {
      cam->x = lim->homeX + dx * (lim->travel / len);
      cam->y = lim->homeY + dy * (lim->travel / len);
    }
  }
  if (lim->mapSize > 0.0f) {
    cam->x = clampf(cam->x, 0.0f, lim->mapSize);
    cam->y = clampf(cam->y, 0.0f, lim->mapSize);
  }
  if (lim->windowSquares > 0.0f) {
    Scene3dFreeCamRules rules;
    Scene3dFreeCam at;
    scene3dFreeCamRulesInit(&rules);
    rules.windowSquares = lim->windowSquares;
    if (lim->mapSize > 0.0f) rules.mapSize = lim->mapSize;
    memset(&at, 0, sizeof at);
    at.x = cam->x;
    at.y = cam->y;
    scene3dFreeCamHoldToWindow(&at, &rules, lim->tankX, lim->tankY);
    cam->x = at.x;
    cam->y = at.y;
  }
}

void scene3dPhotoStep(Scene3dPhotoState *s, const Scene3dPhotoLimits *lim,
                      const Scene3dPhotoInput *in) {
  if (s == NULL || in == NULL) return;
  float dt = isfinite(in->dt) && in->dt > 0.0f ? in->dt : 0.0f;
  if (dt > 0.25f) dt = 0.25f;
  Scene3dPhotoCam *w = &s->want;
  if (in->home) {
    *w = s->start;
  } else {
    float slide = 0.0f;
    scene3dPhotoTiltPose(w->tilt, &slide, NULL);
    /* The heading and the tilt first, so a move goes the way the camera
       faces now. A drag to the right turns the camera to the left, the
       ground going the way the pointer does. */
    w->heading += in->turn * SCENE3D_PHOTO_TURN_RATE * dt -
                  in->dragX * SCENE3D_PHOTO_TURN_PER_PX;
    w->tilt += in->tilt * SCENE3D_PHOTO_TILT_RATE * dt -
               in->dragY * SCENE3D_PHOTO_TILT_PER_PX;
    /* The distance and the lens go by their logs, so a step is the same
       share near and far. */
    float zoomLog = in->zoom * SCENE3D_PHOTO_ZOOM_RATE * dt -
                    (float)in->wheel * SCENE3D_PHOTO_WHEEL_STEP;
    if (zoomLog != 0.0f) w->zoom *= expf(zoomLog);
    if (in->lens != 0.0f) {
      w->lens *= expf(in->lens * SCENE3D_PHOTO_LENS_RATE * dt);
    }
    /* Faster the further off the eye is and the higher it stands, so the
       picture crosses the screen at about the same pace. */
    float rate = SCENE3D_PHOTO_MOVE_RATE *
                 (w->zoom > 0.5f ? w->zoom : 0.5f) * (1.0f + 2.0f * slide) *
                 (in->fast ? SCENE3D_PHOTO_FAST : 1.0f);
    float across = in->across * rate * dt;
    float ahead = in->ahead * rate * dt;
    if (in->pxPerSquare > 0.0f) {
      /* The ground follows the pointer: the camera goes the other way. */
      across -= in->panX / in->pxPerSquare;
      ahead += in->panY / in->pxPerSquare;
    }
    if (across != 0.0f || ahead != 0.0f) {
      float dx = 0.0f, dy = 0.0f;
      scene3dCameraGroundMove(w->heading, across, ahead, &dx, &dy);
      w->x += dx;
      w->y += dy;
    }
  }
  scene3dPhotoHold(w, lim);

  /* What is shown follows, eased, and is held the same way. */
  Scene3dPhotoCam *sh = &s->shown;
  float k = 1.0f - expf(-SCENE3D_PHOTO_EASE * dt);
  if (dt <= 0.0f) k = 0.0f;
  sh->x += (w->x - sh->x) * k;
  sh->y += (w->y - sh->y) * k;
  sh->heading = wrapHeading(sh->heading + headingGap(sh->heading, w->heading) * k);
  sh->tilt += (w->tilt - sh->tilt) * k;
  if (sh->zoom > 0.0f && w->zoom > 0.0f) {
    sh->zoom *= expf(logf(w->zoom / sh->zoom) * k);
  } else {
    sh->zoom = w->zoom;
  }
  if (sh->lens > 0.0f && w->lens > 0.0f) {
    sh->lens *= expf(logf(w->lens / sh->lens) * k);
  } else {
    sh->lens = w->lens;
  }
  /* Within a hair of where it is going it is there, so a camera let go
     comes to rest. */
  if (fabsf(w->x - sh->x) < 1e-4f) sh->x = w->x;
  if (fabsf(w->y - sh->y) < 1e-4f) sh->y = w->y;
  if (fabsf(headingGap(sh->heading, w->heading)) < 1e-5f) sh->heading = w->heading;
  if (fabsf(w->tilt - sh->tilt) < 1e-5f) sh->tilt = w->tilt;
  if (fabsf(w->zoom - sh->zoom) < 1e-5f) sh->zoom = w->zoom;
  if (fabsf(w->lens - sh->lens) < 1e-5f) sh->lens = w->lens;
  scene3dPhotoHold(sh, lim);
}

/* ---- the pause ---- */

bool scene3dPhotoPausesOnEnter(Scene3dPhotoKind kind, bool pausedAlready) {
  return kind == SCENE3D_PHOTO_FULL && !pausedAlready;
}

bool scene3dPhotoUnpausesOnLeave(bool pausedIt, bool pausedNow) {
  return pausedIt && pausedNow;
}

/* ---- leaving ---- */

void scene3dPhotoCameraPutBack(Scene3dCamera *cam, const Scene3dCamera *saved) {
  if (cam == NULL || saved == NULL) return;
  const float viewW = cam->viewW, viewH = cam->viewH;
  struct Scene3dEntityState *entities = cam->entities;
  const struct Scene3dGroundSeen *ground = cam->ground;
  *cam = *saved;
  cam->viewW = viewW;
  cam->viewH = viewH;
  cam->entities = entities;
  cam->ground = ground;
}

/* ---- pictures ---- */

bool scene3dPhotoFileName(char *out, size_t cap, const char *dir, int year,
                          int month, int day, int hour, int minute,
                          int second,
                          bool (*taken)(const char *path, void *ctx),
                          void *ctx, size_t *nameAt) {
  if (out == NULL || cap == 0) return false;
  out[0] = '\0';
  if (dir == NULL) dir = "";
  size_t dirLen = strlen(dir);
  const char *sep =
      (dirLen == 0 || dir[dirLen - 1] == '/' || dir[dirLen - 1] == '\\') ? ""
                                                                         : "/";
  for (int n = 1; n <= 999; n++) {
    char tail[24] = "";
    if (n > 1) snprintf(tail, sizeof tail, "-%d", n);
    int len = snprintf(out, cap, "%s%swinbolo-%04d%02d%02d-%02d%02d%02d%s.png",
                       dir, sep, year, month, day, hour, minute, second, tail);
    if (len < 0 || (size_t)len >= cap) {
      out[0] = '\0';
      return false;
    }
    if (taken == NULL || !taken(out, ctx)) {
      if (nameAt != NULL) *nameAt = dirLen + strlen(sep);
      return true;
    }
  }
  out[0] = '\0';
  return false;
}

/* ---- the window's events ---- */

Scene3dPhotoEvent scene3dPhotoEventRoute(uint32_t type) {
  switch (type) {
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      return SCENE3D_PHOTO_EVENT_RELEASE;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_CANCELED:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
    case SDL_EVENT_JOYSTICK_AXIS_MOTION:
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_UP:
    case SDL_EVENT_JOYSTICK_HAT_MOTION:
    case SDL_EVENT_JOYSTICK_BALL_MOTION:
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
    case SDL_EVENT_PEN_MOTION:
    case SDL_EVENT_PEN_BUTTON_DOWN:
    case SDL_EVENT_PEN_BUTTON_UP:
    case SDL_EVENT_PEN_AXIS:
      return SCENE3D_PHOTO_EVENT_TAKE;
    default:
      return SCENE3D_PHOTO_EVENT_PASS;
  }
}
