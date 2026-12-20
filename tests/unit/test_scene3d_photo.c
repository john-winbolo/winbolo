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
 * The 3D view's photo mode (scene3d_photo.c): where it may
 * be had, the pause it turns on and off, the flown camera
 * and its limits, the camera put back as it was, the
 * pictures' names, the events it keeps from the game, and
 * the still world it is flown round.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL_events.h>

#include "test_harness.h"
#include "input_gate.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_photo.h"
#include "scene3d/scene3d_world_clock.h"

static int closeTo(float a, float b, float within) {
  return fabsf(a - b) <= within;
}

static Scene3dPhotoPlace placeSolo(void) {
  Scene3dPhotoPlace p;
  memset(&p, 0, sizeof p);
  p.gameRunning = true;
  p.view3dShown = true;
  p.haveTank = true;
  p.network = false;
  p.soloPauseAllowed = true;
  return p;
}

/* Full in a game the player alone is in, the still kind in a shared game
 * and in a solo game whose pause cannot be used yet, and none with no game,
 * no 3D view or no tank, each with its reason. */
int run_scene3d_photo_kind(void) {
  Scene3dPhotoWhy why = SCENE3D_PHOTO_WHY_NETWORK;
  Scene3dPhotoPlace p = placeSolo();
  UT_ASSERT(scene3dPhotoKindFor(&p, &why) == SCENE3D_PHOTO_FULL);
  UT_ASSERT(why == SCENE3D_PHOTO_WHY_NONE);

  p.soloPauseAllowed = false;
  UT_ASSERT_MSG(scene3dPhotoKindFor(&p, &why) == SCENE3D_PHOTO_STILL,
                "a solo game that cannot be paused yet keeps the camera");

  p = placeSolo();
  p.network = true;
  UT_ASSERT_MSG(scene3dPhotoKindFor(&p, &why) == SCENE3D_PHOTO_IN_NETWORK_GAME,
                "a network game has the network kind");
  UT_ASSERT_MSG(scene3dPhotoKindFor(&p, NULL) != SCENE3D_PHOTO_FULL,
                "a network game is never paused nor its camera freed");
  /* Even with the player's pause allowed, which a shared game never is. */
  p.soloPauseAllowed = true;
  UT_ASSERT(scene3dPhotoKindFor(&p, NULL) != SCENE3D_PHOTO_FULL);

  p = placeSolo();
  p.gameRunning = false;
  UT_ASSERT(scene3dPhotoKindFor(&p, &why) == SCENE3D_PHOTO_NONE);
  UT_ASSERT(why == SCENE3D_PHOTO_WHY_NO_GAME);
  p = placeSolo();
  p.view3dShown = false;
  UT_ASSERT(scene3dPhotoKindFor(&p, &why) == SCENE3D_PHOTO_NONE);
  UT_ASSERT(why == SCENE3D_PHOTO_WHY_NO_3D);
  p = placeSolo();
  p.haveTank = false;
  UT_ASSERT(scene3dPhotoKindFor(&p, &why) == SCENE3D_PHOTO_NONE);
  UT_ASSERT(why == SCENE3D_PHOTO_WHY_NO_TANK);
  p.network = true;
  UT_ASSERT_MSG(scene3dPhotoKindFor(&p, NULL) == SCENE3D_PHOTO_NONE,
                "no tank, no photo mode, in a network game too");
  UT_ASSERT(scene3dPhotoKindFor(NULL, &why) == SCENE3D_PHOTO_NONE);
  return 0;
}

/* The pause: on with the full kind only when it was off, and off again on
 * leaving only when photo mode turned it on, so a pause the player had on
 * stays on and none is left behind. */
int run_scene3d_photo_pause(void) {
  UT_ASSERT(scene3dPhotoPausesOnEnter(SCENE3D_PHOTO_FULL, false));
  UT_ASSERT_MSG(!scene3dPhotoPausesOnEnter(SCENE3D_PHOTO_FULL, true),
                "a pause already on is left to the player");
  UT_ASSERT_MSG(!scene3dPhotoPausesOnEnter(SCENE3D_PHOTO_STILL, false),
                "the still kind never pauses");
  UT_ASSERT(!scene3dPhotoPausesOnEnter(SCENE3D_PHOTO_NONE, false));

  UT_ASSERT(scene3dPhotoUnpausesOnLeave(true, true));
  UT_ASSERT_MSG(!scene3dPhotoUnpausesOnLeave(false, true),
                "the player's own pause stays on after photo mode");
  UT_ASSERT(!scene3dPhotoUnpausesOnLeave(true, false));
  UT_ASSERT(!scene3dPhotoUnpausesOnLeave(false, false));

  /* Round trips: whatever the pause was, it is that again after. */
  for (int before = 0; before < 2; before++) {
    bool paused = before != 0;
    bool pausedIt = scene3dPhotoPausesOnEnter(SCENE3D_PHOTO_FULL, paused);
    if (pausedIt) paused = true;
    UT_ASSERT(paused);
    if (scene3dPhotoUnpausesOnLeave(pausedIt, paused)) paused = false;
    UT_ASSERT_MSG(paused == (before != 0), "the pause is as it was");
  }
  return 0;
}

static Scene3dPhotoLimits limitsAt(float x, float y) {
  Scene3dPhotoLimits lim;
  memset(&lim, 0, sizeof lim);
  lim.homeX = x;
  lim.homeY = y;
  lim.travel = SCENE3D_PHOTO_TRAVEL;
  lim.mapSize = 256.0f;
  return lim;
}

static Scene3dPhotoCam camAt(float x, float y) {
  Scene3dPhotoCam c;
  memset(&c, 0, sizeof c);
  c.x = x;
  c.y = y;
  c.heading = 0.0f;
  c.tilt = 0.0f;
  c.zoom = 1.0f;
  c.lens = 1.0f;
  return c;
}

/* Steps the camera with the same hands for a number of frames. */
static void stepFor(Scene3dPhotoState *s, const Scene3dPhotoLimits *lim,
                    Scene3dPhotoInput in, int frames) {
  in.dt = 1.0f / 60.0f;
  for (int i = 0; i < frames; i++) scene3dPhotoStep(s, lim, &in);
}

/* The camera is held above the ground and within the normal camera's reach
 * (tilt, zoom by the slide, lens), on the map, within the travel of where it
 * began, and in the classic window where the overview window follows it. */
int run_scene3d_photo_limits(void) {
  Scene3dPhotoLimits lim = limitsAt(100.0f, 100.0f);
  Scene3dPhotoCam c = camAt(100.0f, 100.0f);

  /* The tilt and the pose it gives. */
  c.tilt = 5.0f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.tilt, 1.0f, 1e-6f));
  c.tilt = -5.0f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.tilt, -1.0f, 1e-6f));
  {
    float slide = -1.0f, pitch = 1.0f;
    scene3dPhotoTiltPose(-1.0f, &slide, &pitch);
    UT_ASSERT(closeTo(slide, 0.0f, 1e-6f));
    /* As low as a look round goes, and no lower: the eye stays above the
     * ground it looks at. */
    float lowest = SCENE3D_CAM_CHASE_PITCH + pitch / 0.017453293f;
    UT_ASSERT_MSG(closeTo(lowest, SCENE3D_CAM_LOOK_MIN_PITCH, 0.01f),
                  "the lowest tilt is the look round's lowest pitch, got %f",
                  lowest);
    scene3dPhotoTiltPose(1.0f, &slide, &pitch);
    UT_ASSERT(closeTo(slide, 1.0f, 1e-6f) && pitch == 0.0f);
    scene3dPhotoTiltPose(0.25f, &slide, &pitch);
    UT_ASSERT(closeTo(slide, 0.25f, 1e-6f) && pitch == 0.0f);
  }

  /* The zoom: no further than the furthest rung, no nearer than the slide
   * allows. */
  c = camAt(100.0f, 100.0f);
  c.zoom = 50.0f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.zoom, scene3dPhotoZoomFurthest(), 1e-5f));
  UT_ASSERT(closeTo(scene3dPhotoZoomFurthest(), 1.0f / scene3dCameraZoomRung(0),
                 1e-6f));
  c.zoom = 0.01f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.zoom, scene3dPhotoZoomNearest(0.0f), 1e-5f));
  UT_ASSERT(c.zoom >= 1.0f / scene3dCameraZoomNearest(0.0f) - 1e-5f);
  c.tilt = 1.0f;
  c.zoom = 0.01f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.zoom, 1.0f / scene3dCameraZoomNearest(1.0f), 1e-5f));

  /* The lens narrows and never widens. */
  c.lens = 3.0f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.lens, 1.0f, 1e-6f));
  c.lens = 0.0f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.lens, SCENE3D_PHOTO_LENS_MIN, 1e-6f));

  /* The heading goes round. */
  c.heading = -1.0f;
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(c.heading >= 0.0f && c.heading < 6.2831853f);

  /* The travel from where it began. */
  c = camAt(100.0f + 40.0f, 100.0f);
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT_MSG(closeTo(c.x, 100.0f + SCENE3D_PHOTO_TRAVEL, 1e-3f) &&
                    closeTo(c.y, 100.0f, 1e-3f),
                "held to the travel: %f,%f", c.x, c.y);
  c = camAt(100.0f + 30.0f, 100.0f + 40.0f);
  scene3dPhotoHold(&c, &lim);
  {
    float dx = c.x - 100.0f, dy = c.y - 100.0f;
    UT_ASSERT(closeTo(sqrtf(dx * dx + dy * dy), SCENE3D_PHOTO_TRAVEL, 1e-3f));
  }
  /* A number that is not one goes home. */
  c = camAt(NAN, INFINITY);
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(closeTo(c.x, 100.0f, 1e-6f) && closeTo(c.y, 100.0f, 1e-6f));

  /* The map's edge, near a corner. */
  lim = limitsAt(3.0f, 2.0f);
  c = camAt(-10.0f, -10.0f);
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT_MSG(c.x >= 0.0f && c.y >= 0.0f, "on the map: %f,%f", c.x, c.y);
  lim = limitsAt(250.0f, 254.0f);
  c = camAt(270.0f, 270.0f);
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT(c.x <= 256.0f && c.y <= 256.0f);

  /* The classic window, where the server's overview window follows the
   * view: the tank stays inside the window round the point looked at. */
  lim = limitsAt(100.0f, 100.0f);
  lim.windowSquares = 15.0f;
  lim.tankX = 100.5f;
  lim.tankY = 100.5f;
  c = camAt(100.0f + 14.0f, 100.0f);
  scene3dPhotoHold(&c, &lim);
  UT_ASSERT_MSG(fabsf(c.x - lim.tankX) <= 7.5f,
                "held to the classic window: %f", c.x);

  /* Flying hard one way for a long time ends at the limits. */
  {
    Scene3dPhotoState s;
    Scene3dPhotoCam start = camAt(100.0f, 100.0f);
    lim = limitsAt(100.0f, 100.0f);
    scene3dPhotoBegin(&s, &start);
    Scene3dPhotoInput in;
    memset(&in, 0, sizeof in);
    in.ahead = 1.0f;
    in.fast = true;
    in.zoom = -1.0f;
    in.tilt = -1.0f;
    stepFor(&s, &lim, in, 60 * 30);
    float dx = s.shown.x - 100.0f, dy = s.shown.y - 100.0f;
    UT_ASSERT(sqrtf(dx * dx + dy * dy) <= SCENE3D_PHOTO_TRAVEL + 1e-3f);
    UT_ASSERT(s.shown.tilt >= -1.0f && s.shown.zoom >= scene3dPhotoZoomNearest(0.0f) - 1e-5f);
  }
  return 0;
}

/* The hands move the camera smoothly, nothing moves without them, and Home
 * goes back to where it began. */
int run_scene3d_photo_step(void) {
  Scene3dPhotoLimits lim = limitsAt(100.0f, 100.0f);
  Scene3dPhotoCam start = camAt(100.0f, 100.0f);
  start.tilt = 0.3f;
  start.heading = 1.0f;
  Scene3dPhotoState s;
  scene3dPhotoBegin(&s, &start);
  Scene3dPhotoInput none;
  memset(&none, 0, sizeof none);

  /* Left alone it stays exactly where it began. */
  stepFor(&s, &lim, none, 120);
  UT_ASSERT(memcmp(&s.shown, &s.start, sizeof s.shown) == 0);
  UT_ASSERT(memcmp(&s.want, &s.start, sizeof s.want) == 0);

  /* Ahead goes the way the camera faces, and smoothly: not all at once. */
  {
    Scene3dPhotoInput in = none;
    in.ahead = 1.0f;
    in.dt = 1.0f / 60.0f;
    scene3dPhotoStep(&s, &lim, &in);
    float wantMoved = hypotf(s.want.x - 100.0f, s.want.y - 100.0f);
    float shownMoved = hypotf(s.shown.x - 100.0f, s.shown.y - 100.0f);
    UT_ASSERT(wantMoved > 0.0f);
    UT_ASSERT_MSG(shownMoved < wantMoved, "eased: %f of %f", shownMoved,
                  wantMoved);
    float dx = 0.0f, dy = 0.0f;
    scene3dCameraGroundMove(start.heading, 0.0f, 1.0f, &dx, &dy);
    float along = (s.want.x - 100.0f) * dx + (s.want.y - 100.0f) * dy;
    UT_ASSERT_MSG(closeTo(along, wantMoved, 1e-4f), "along the heading");
  }
  /* Let go, it comes to rest where it was asked to be. */
  stepFor(&s, &lim, none, 600);
  UT_ASSERT(memcmp(&s.shown, &s.want, sizeof s.shown) == 0);

  /* Turning, tilting, zooming and the lens each move their own part. */
  {
    Scene3dPhotoCam was = s.want;
    Scene3dPhotoInput in = none;
    in.turn = 1.0f;
    stepFor(&s, &lim, in, 10);
    UT_ASSERT(!closeTo(s.want.heading, was.heading, 1e-4f));
    UT_ASSERT(s.want.x == was.x && s.want.y == was.y);
    in = none;
    in.tilt = 1.0f;
    stepFor(&s, &lim, in, 10);
    UT_ASSERT(s.want.tilt > was.tilt);
    in = none;
    in.wheel = 2;
    in.dt = 1.0f / 60.0f;
    float zoomWas = s.want.zoom;
    scene3dPhotoStep(&s, &lim, &in);
    UT_ASSERT_MSG(s.want.zoom < zoomWas, "the wheel brings it nearer");
    in = none;
    in.lens = -1.0f;
    stepFor(&s, &lim, in, 30);
    UT_ASSERT(s.want.lens < 1.0f);
    /* A turning drag: to the right turns the camera to the left. */
    in = none;
    float headingWas = s.want.heading;
    in.dragX = 10.0f;
    in.dt = 1.0f / 60.0f;
    scene3dPhotoStep(&s, &lim, &in);
    float turned = s.want.heading - headingWas;
    if (turned > 3.14159f) turned -= 6.2831853f;
    if (turned < -3.14159f) turned += 6.2831853f;
    UT_ASSERT(closeTo(turned, -10.0f * SCENE3D_PHOTO_TURN_PER_PX, 1e-4f));
  }

  /* Home: back to the start, eased there. */
  {
    Scene3dPhotoInput in = none;
    in.home = true;
    in.dt = 1.0f / 60.0f;
    scene3dPhotoStep(&s, &lim, &in);
    UT_ASSERT(memcmp(&s.want, &s.start, sizeof s.want) == 0);
    stepFor(&s, &lim, none, 600);
    UT_ASSERT(closeTo(s.shown.x, start.x, 1e-3f) &&
              closeTo(s.shown.y, start.y, 1e-3f) &&
              closeTo(s.shown.tilt, start.tilt, 1e-4f) &&
              closeTo(s.shown.zoom, start.zoom, 1e-4f) &&
              closeTo(s.shown.lens, 1.0f, 1e-4f));
  }

  /* A frame of no time, or of a time that is not a number, moves nothing. */
  {
    Scene3dPhotoCam was = s.shown;
    Scene3dPhotoInput in = none;
    in.ahead = 1.0f;
    in.dt = NAN;
    scene3dPhotoStep(&s, &lim, &in);
    UT_ASSERT(memcmp(&s.shown, &was, sizeof was) == 0);
  }
  return 0;
}

/* Leaving puts the camera back exactly as it was, all but what ties it to its
 * view. */
int run_scene3d_photo_put_back(void) {
  Scene3dCamera before, now;
  scene3dCameraInit(&before);
  scene3dCameraSetViewport(&before, 800.0f, 600.0f);
  scene3dCameraUpdate(&before, 40.0f, 0.0f, 50.0f, 0.7f, 0.016f);
  scene3dCameraUpdate(&before, 41.0f, 0.0f, 50.5f, 0.8f, 0.016f);
  Scene3dCamera saved = before;

  /* Flown: off the tank, turned, narrowed, looked down. */
  now = before;
  scene3dCameraSetOffTank(&now, true);
  scene3dCameraSetSlide(&now, 1.0f);
  scene3dCameraLookKeep(&now, true);
  now.lookPitch = -0.2f;
  now.lens = 0.5f;
  scene3dCameraUpdate(&now, 60.0f, 0.0f, 70.0f, 2.5f, 0.016f);
  scene3dCameraSetViewport(&now, 1280.0f, 720.0f);
  struct Scene3dEntityState *entities = now.entities;
  const struct Scene3dGroundSeen *ground = now.ground;

  scene3dPhotoCameraPutBack(&now, &saved);
  UT_ASSERT(now.viewW == 1280.0f && now.viewH == 720.0f);
  UT_ASSERT(now.entities == entities && now.ground == ground);
  UT_ASSERT(now.offTank == saved.offTank && now.slide == saved.slide &&
            now.lookKeep == saved.lookKeep && now.lookPitch == saved.lookPitch &&
            now.lens == saved.lens && now.yaw == saved.yaw &&
            now.followYaw == saved.followYaw);
  UT_ASSERT(memcmp(now.focus, saved.focus, sizeof now.focus) == 0);
  UT_ASSERT(memcmp(now.eye, saved.eye, sizeof now.eye) == 0);

  /* Nothing is put back from nothing. */
  scene3dPhotoCameraPutBack(&now, NULL);
  scene3dPhotoCameraPutBack(NULL, &saved);

  /* The lens narrows the field of view and leaves the rig's distance. */
  {
    Scene3dCamera a, b;
    scene3dCameraInit(&a);
    scene3dCameraInit(&b);
    b.lens = 0.5f;
    scene3dCameraRefresh(&a);
    scene3dCameraRefresh(&b);
    UT_ASSERT(closeTo(b.fovY, a.fovY * 0.5f, 1e-5f));
    UT_ASSERT(closeTo(b.distance, a.distance, 1e-5f));
  }
  return 0;
}

typedef struct {
  const char *taken[8];
  int count;
  int asked;
} TakenList;

static bool isTaken(const char *path, void *ctx) {
  TakenList *t = ctx;
  t->asked++;
  for (int i = 0; i < t->count; i++) {
    if (strcmp(t->taken[i], path) == 0) return true;
  }
  return false;
}

/* The pictures' names: date and time, then -2, -3 for more in the same
 * second, never one that is there. */
int run_scene3d_photo_file_name(void) {
  char out[256];
  size_t at = 0;
  TakenList t;
  memset(&t, 0, sizeof t);
  UT_ASSERT(scene3dPhotoFileName(out, sizeof out, "/p/clips", 2026, 12, 4, 3,
                                 5, 9, isTaken, &t, &at));
  UT_ASSERT_MSG(strcmp(out, "/p/clips/winbolo-20261204-030509.png") == 0,
                "got %s", out);
  UT_ASSERT(strcmp(out + at, "winbolo-20261204-030509.png") == 0);

  t.taken[t.count++] = "/p/clips/winbolo-20261204-030509.png";
  t.taken[t.count++] = "/p/clips/winbolo-20261204-030509-2.png";
  UT_ASSERT(scene3dPhotoFileName(out, sizeof out, "/p/clips/", 2026, 12, 4, 3,
                                 5, 9, isTaken, &t, &at));
  UT_ASSERT_MSG(strcmp(out, "/p/clips/winbolo-20261204-030509-3.png") == 0,
                "got %s", out);
  UT_ASSERT(strcmp(out + at, "winbolo-20261204-030509-3.png") == 0);
  for (int i = 0; i < t.count; i++) UT_ASSERT(strcmp(out, t.taken[i]) != 0);

  /* Too small for the name: none, and an empty string. */
  UT_ASSERT(!scene3dPhotoFileName(out, 10, "/p/clips", 2026, 12, 4, 3, 5, 9,
                                  NULL, NULL, NULL));
  UT_ASSERT(out[0] == '\0');
  /* No folder: the name alone. */
  UT_ASSERT(scene3dPhotoFileName(out, sizeof out, "", 2026, 1, 2, 3, 4, 5,
                                 NULL, NULL, &at));
  UT_ASSERT(strcmp(out, "winbolo-20260102-030405.png") == 0 && at == 0);
  return 0;
}

/* Photo mode keeps every press, the pointer, the wheel and the controller
 * from the game, and so no order reaches it: the game's polled input is
 * suspended while it is up, whatever else is open. */
int run_scene3d_photo_no_orders(void) {
  static const uint32_t taken[] = {
      SDL_EVENT_KEY_DOWN,           SDL_EVENT_TEXT_INPUT,
      SDL_EVENT_MOUSE_MOTION,       SDL_EVENT_MOUSE_BUTTON_DOWN,
      SDL_EVENT_MOUSE_WHEEL,        SDL_EVENT_FINGER_DOWN,
      SDL_EVENT_FINGER_UP,          SDL_EVENT_FINGER_MOTION,
      SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP,
      SDL_EVENT_GAMEPAD_AXIS_MOTION, SDL_EVENT_JOYSTICK_BUTTON_DOWN,
      SDL_EVENT_PEN_DOWN,
  };
  for (size_t i = 0; i < sizeof taken / sizeof taken[0]; i++) {
    UT_ASSERT_MSG(scene3dPhotoEventRoute(taken[i]) == SCENE3D_PHOTO_EVENT_TAKE,
                  "event 0x%x is photo mode's", (unsigned)taken[i]);
  }
  UT_ASSERT(scene3dPhotoEventRoute(SDL_EVENT_KEY_UP) ==
            SCENE3D_PHOTO_EVENT_RELEASE);
  UT_ASSERT(scene3dPhotoEventRoute(SDL_EVENT_MOUSE_BUTTON_UP) ==
            SCENE3D_PHOTO_EVENT_RELEASE);
  /* Quitting, the window's own events and a controller coming and going
   * still go through. */
  UT_ASSERT(scene3dPhotoEventRoute(SDL_EVENT_QUIT) == SCENE3D_PHOTO_EVENT_PASS);
  UT_ASSERT(scene3dPhotoEventRoute(SDL_EVENT_WINDOW_RESIZED) ==
            SCENE3D_PHOTO_EVENT_PASS);
  UT_ASSERT(scene3dPhotoEventRoute(SDL_EVENT_WINDOW_FOCUS_LOST) ==
            SCENE3D_PHOTO_EVENT_PASS);
  UT_ASSERT(scene3dPhotoEventRoute(SDL_EVENT_GAMEPAD_ADDED) ==
            SCENE3D_PHOTO_EVENT_PASS);

  /* Every combination of the other flags: photo mode suspends the game's
   * input in each. */
  for (int bits = 0; bits < 64; bits++) {
    InputGateState st;
    st.textInputActive = (bits & 1) != 0;
    st.blockingModalOpen = (bits & 2) != 0;
    st.menuOpen = (bits & 4) != 0;
    st.allianceNotificationVisible = (bits & 8) != 0;
    st.voteVisible = (bits & 16) != 0;
    st.appHasFocus = (bits & 32) != 0;
    st.photoMode = true;
    UT_ASSERT(gameInputSuspended(&st));
  }
  return 0;
}

/* The world it is flown round stands still: frame after frame the world's
 * time stays where it stopped while the camera's own frames go on, and
 * nothing eases on while it stands. */
int run_scene3d_photo_still(void) {
  Scene3dWorldClock clock;
  scene3dWorldClockReset(&clock);
  float drawn = 10.0f;
  float t = scene3dWorldClockFrame(&clock, drawn, 0.016f, 0.016f, false);
  float heldAt = 0.0f;
  for (int i = 0; i < 300; i++) {
    drawn += 0.016f;
    float now = scene3dWorldClockFrame(&clock, drawn, 0.016f, 0.0f, true);
    if (i == 0) heldAt = now;
    UT_ASSERT_MSG(now == heldAt, "frame %d: the world moved, %f to %f", i,
                  heldAt, now);
  }
  UT_ASSERT(heldAt >= t);
  UT_ASSERT(scene3dWorldClockGlide(20.0f, 0.016f, true) == 0.0f);
  UT_ASSERT(scene3dWorldClockGlides(true, 0.016f, true));

  /* And the camera is still flown meanwhile, by the frame's own time. */
  Scene3dPhotoLimits lim = limitsAt(50.0f, 50.0f);
  Scene3dPhotoCam start = camAt(50.0f, 50.0f);
  Scene3dPhotoState s;
  scene3dPhotoBegin(&s, &start);
  Scene3dPhotoInput in;
  memset(&in, 0, sizeof in);
  in.turn = 1.0f;
  stepFor(&s, &lim, in, 30);
  UT_ASSERT(s.shown.heading != start.heading);
  return 0;
}
