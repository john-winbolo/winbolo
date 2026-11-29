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
 * What the mouse and the keys do to the 3D view's free
 * camera (scene3d_freecam.c), by the rules each host that
 * shows the view gives it.
 *********************************************************/

#include <math.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_freecam.h"
#include "scene3d/scene3d_view.h"

#define TWO_PI_F 6.2831853f

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

static Scene3dFreeCam camAt(float slide, float zoom) {
    Scene3dFreeCam c;
    c.x = 100.0f;
    c.y = 120.0f;
    c.heading = 1.0f;
    c.slide = slide;
    c.zoom = zoom;
    return c;
}

static Scene3dFreeCamInput noInput(void) {
    Scene3dFreeCamInput in;
    memset(&in, 0, sizeof in);
    return in;
}

/* The shared numbers: a turn against the drag, the wheel's tilt by its
 * amount and its zoom one step a notch, the keys' tilt by the second. */
static int freecamShared(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    UT_ASSERT(r.turnPerPx == 0.008f && r.wheelTilt == 0.08f);
    UT_ASSERT(r.wheelZoom == 1.15f && r.keyTilt == 0.8f);
    UT_ASSERT(r.keyPanPx == 420.0f && r.panMost == 8.0f);
    UT_ASSERT(r.zoomMin == SCENE3D_VIEW_ZOOM_MIN &&
              r.zoomMax == SCENE3D_VIEW_ZOOM_MAX);
    UT_ASSERT(r.tiltPerPx == 0.0f && r.lookPerPx == 0.0f);

    /* Ten pixels right turns the heading back by 0.08, and the turn wraps
     * into 0..two pi. */
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    Scene3dFreeCamInput in = noInput();
    in.turnDx = 10.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_TURNED);
    UT_ASSERT(closeTo(c.heading, 0.92f, 1e-5f));
    in.turnDx = 200.0f; /* 1.6 radians back from 0.92 */
    scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(closeTo(c.heading, 0.92f - 1.6f + TWO_PI_F, 1e-4f));
    /* A drag up and down does nothing without a tilt rate. */
    in = noInput();
    in.turnDy = -50.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);
    UT_ASSERT(c.slide == 0.3f);

    /* The wheel away from the player lowers the camera by its amount, and
     * the slide stays 0..1. */
    in = noInput();
    in.wheel = 0.5f;
    in.wheelTilts = true;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.slide, 0.26f, 1e-5f));
    in.wheel = -20.0f;
    scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(c.slide == 1.0f);

    /* Zooming: one step of 1.15 a call whatever the amount, nearer for the
     * wheel away from the player, held to the rules' range. */
    c = camAt(0.3f, 1.0f);
    in = noInput();
    in.wheel = 3.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOMED);
    UT_ASSERT(closeTo(c.zoom, 1.0f / 1.15f, 1e-5f));
    in.wheel = -0.2f;
    scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(closeTo(c.zoom, 1.0f, 1e-5f));
    c.zoom = SCENE3D_VIEW_ZOOM_MAX / 1.1f;
    in.wheel = -1.0f;
    /* Out to the furthest is a zoom; out from there is a zoom past it,
     * which changes nothing. */
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOMED);
    UT_ASSERT(c.zoom == SCENE3D_VIEW_ZOOM_MAX);
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOM_PAST);
    UT_ASSERT(c.zoom == SCENE3D_VIEW_ZOOM_MAX);
    c.zoom = SCENE3D_VIEW_ZOOM_MIN;
    in.wheel = 1.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);
    UT_ASSERT(c.zoom == SCENE3D_VIEW_ZOOM_MIN);

    /* The tilt keys by the second, and not without a frame's time. */
    c = camAt(0.5f, 1.0f);
    in = noInput();
    in.tiltKeys = 1.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);
    in.dt = 0.25f;
    scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(closeTo(c.slide, 0.7f, 1e-5f));
    in.tiltKeys = -2.0f; /* the key and the controller together */
    scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(closeTo(c.slide, 0.3f, 1e-5f));
    return 0;
}

/* What a host leaves out does nothing, and the editor's tilt from a turning
 * drag goes the way it always has: a drag up looks more nearly down. */
static int freecamHostRules(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    r.tiltPerPx = 0.004f;
    r.keyTilt = 0.0f;
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    Scene3dFreeCamInput in = noInput();
    in.turnDy = -25.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.slide, 0.4f, 1e-5f));
    in = noInput();
    in.dt = 1.0f;
    in.tiltKeys = 1.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);

    /* The game's: no turn and no wheel of the free camera's own, a look
     * round by its rate. */
    scene3dFreeCamRulesInit(&r);
    r.turnPerPx = 0.0f;
    r.wheelTilt = 0.0f;
    r.wheelZoom = 0.0f;
    r.lookPerPx = 0.005f;
    c = camAt(0.3f, 1.0f);
    in = noInput();
    in.turnDx = 30.0f;
    in.wheel = 1.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);
    in.wheelTilts = true;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);
    UT_ASSERT(c.heading == 1.0f && c.zoom == 1.0f && c.slide == 0.3f);
    float yaw = 0.0f, pitch = 0.0f;
    scene3dFreeCamLook(&r, 20.0f, -10.0f, &yaw, &pitch);
    UT_ASSERT(closeTo(yaw, 0.1f, 1e-6f) && closeTo(pitch, -0.05f, 1e-6f));
    return 0;
}

/* Moving over the ground: a drag step held to a few squares, more when the
 * eye is further off, and kept on the map; the arrows as a drag of the
 * picture or as a move along the ground. */
static int freecamMoves(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    scene3dFreeCamMoveBy(&c, &r, 10.0f, 10.0f, 7.0f, 6.0f);
    UT_ASSERT(closeTo(c.x, 103.0f, 1e-5f) && closeTo(c.y, 124.0f, 1e-5f));
    scene3dFreeCamMoveBy(&c, &r, 30.0f, 0.0f, 0.0f, 0.0f);
    UT_ASSERT(closeTo(c.x, 111.0f, 1e-4f) && closeTo(c.y, 124.0f, 1e-5f));
    c.zoom = 2.0f;
    scene3dFreeCamMoveBy(&c, &r, 0.0f, 30.0f, 0.0f, 0.0f);
    UT_ASSERT(closeTo(c.y, 140.0f, 1e-4f));
    c.x = 2.0f;
    scene3dFreeCamMoveBy(&c, &r, 0.0f, 0.0f, 5.0f, 0.0f);
    UT_ASSERT(c.x == 0.0f);
    c.y = 254.0f;
    scene3dFreeCamMoveBy(&c, &r, 0.0f, 9.0f, 0.0f, 0.0f);
    UT_ASSERT(c.y == 256.0f);

    float from[2], to[2];
    Scene3dFreeCamInput in = noInput();
    in.dt = 0.1f;
    UT_ASSERT(!scene3dFreeCamKeyDrag(&r, &in, 800.0f, 600.0f, 2.0f, from, to));
    /* Left drags the picture right, and up drags it down: 420 points a
     * second times two pixels a point for a tenth of a second. */
    in.panAcross = -1.0f;
    in.panAhead = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyDrag(&r, &in, 800.0f, 600.0f, 2.0f, from, to));
    UT_ASSERT(from[0] == 400.0f && closeTo(from[1], 420.0f, 1e-4f));
    UT_ASSERT(closeTo(to[0], 484.0f, 1e-3f) && closeTo(to[1], 504.0f, 1e-3f));

    /* Along the ground: up moves the way the camera faces, a share of the
     * picture's height a second. Facing north (yaw 0) that is up the map. */
    r.keyPanPx = 0.0f;
    UT_ASSERT(!scene3dFreeCamKeyDrag(&r, &in, 800.0f, 600.0f, 2.0f, from, to));
    r.keyPanSpan = 0.9f;
    c = camAt(0.3f, 1.0f);
    in = noInput();
    in.dt = 0.5f;
    in.panAhead = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 20.0f));
    float dx = 0.0f, dy = 0.0f;
    scene3dCameraGroundMove(0.0f, 0.0f, 9.0f, &dx, &dy);
    UT_ASSERT(closeTo(c.x, 100.0f + dx, 1e-4f) && closeTo(c.y, 120.0f + dy, 1e-4f));
    UT_ASSERT(dy < -8.9f);
    in.panAhead = 0.0f;
    UT_ASSERT(!scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 20.0f));
    return 0;
}

int run_scene3d_freecam(void) {
    int failed = 0;
    failed |= freecamShared();
    failed |= freecamHostRules();
    failed |= freecamMoves();
    return failed;
}
