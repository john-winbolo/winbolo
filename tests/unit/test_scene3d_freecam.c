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
 * shows the view gives it, and the zoom rungs every host
 * now steps as the game's 3D view did.
 *********************************************************/

#include <math.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_freecam.h"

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

/* The game's 3D view's zoom and tilt as it stepped them before the free
 * camera took them over (sdl3imgui.cpp's view3dInput), kept here to hold
 * the shared code to it: the held tilt, then the rung loops, then the step
 * past. */
static int referenceStep(float *slide, float *zoom, float tiltKeys, float dt,
                         int zoomSteps, bool upPress) {
    float s = *slide;
    const float before = *slide;
    s += tiltKeys * dt * 0.8f;
    if (s < 0.0f) s = 0.0f;
    if (s > 1.0f) s = 1.0f;
    while (zoomSteps < 0 && scene3dCameraZoomStep(*zoom, -1, s) == *zoom &&
           s < 1.0f) {
        s += 0.125f;
        zoomSteps++;
    }
    while (zoomSteps > 0 && s > 0.0f) {
        s -= 0.125f;
        zoomSteps--;
    }
    if (s < 0.0f) s = 0.0f;
    if (s > 1.0f) s = 1.0f;
    int past = zoomSteps < 0 && s >= 1.0f &&
               scene3dCameraZoomStep(*zoom, -1, s) == *zoom;
    if (upPress && before >= 1.0f) past = 1;
    if (past) zoomSteps = 0;
    if (zoomSteps != 0) *zoom = scene3dCameraZoomStep(*zoom, zoomSteps, s);
    *slide = s;
    return past;
}

/* The shared numbers, and the turn against the drag. */
static int freecamShared(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    UT_ASSERT(r.turnPerPx == 0.008f && r.keyTilt == 0.8f);
    UT_ASSERT(r.keyPanPx == 420.0f && r.panMost == 8.0f);
    UT_ASSERT(r.tiltPerPx == 0.0f && r.lookPerPx == 0.0f);
    UT_ASSERT(SCENE3D_FREECAM_ZOOM_TILT == 0.125f);
    UT_ASSERT(scene3dFreeCamFurthestZoom() == 1.0f / scene3dCameraZoomRung(0));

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

/* The wheel from the editor's and the viewer's first view out to the 2D
 * view and back: two rungs out, six tilts up to straight down, the change,
 * then in again by the tilts down before any rung. */
static int freecamRungs(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    Scene3dFreeCamInput in = noInput();
    in.zoomSteps = -1;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOMED);
    UT_ASSERT(closeTo(c.zoom, 1.0f / 0.75f, 1e-5f) && c.slide == 0.3f);
    scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(c.zoom == 2.0f);
    UT_ASSERT(scene3dFreeCamDrawnZoom(&c) == 2.0f);
    for (int i = 0; i < 6; i++) {
        UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_TILTED);
        UT_ASSERT(c.zoom == 2.0f);
    }
    UT_ASSERT(c.slide == 1.0f);
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOM_PAST);
    UT_ASSERT(c.slide == 1.0f && c.zoom == 2.0f);
    /* A tilt press away from the ground straight down is the change too. */
    in = noInput();
    in.tiltUpPress = true;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOM_PAST);
    /* In: eight tilts down to the low camera, then the rungs. */
    in = noInput();
    in.zoomSteps = 1;
    for (int i = 0; i < 8; i++) {
        UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_TILTED);
    }
    UT_ASSERT(c.slide == 0.0f && c.zoom == 2.0f);
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_ZOOMED);
    /* Low behind, the nearest rung is held back. */
    for (int i = 0; i < 5; i++) scene3dFreeCamApply(&c, &r, &in);
    UT_ASSERT(c.zoom == 1.0f / SCENE3D_CAM_ZOOM_CHASE_NEAREST);

    /* Every mix of keys and steps from every slide and rung does what the
     * game's own steps did. */
    static const float slides[] = { 0.0f, 0.2f, 0.34f, 0.5f, 0.875f, 0.95f, 1.0f };
    static const float zooms[] = { 0.5f, 1.0f / 1.5f, 1.0f, 1.0f / 0.75f, 2.0f };
    for (int si = 0; si < 7; si++) {
        for (int zi = 0; zi < 5; zi++) {
            for (int steps = -3; steps <= 3; steps++) {
                for (int keys = -1; keys <= 1; keys++) {
                    for (int press = 0; press < 2; press++) {
                        float rs = slides[si], rz = zooms[zi];
                        int past = referenceStep(&rs, &rz, (float)keys, 0.1f,
                                                 steps, press != 0);
                        c = camAt(slides[si], zooms[zi]);
                        in = noInput();
                        in.dt = 0.1f;
                        in.tiltKeys = (float)keys;
                        in.zoomSteps = steps;
                        in.tiltUpPress = press != 0;
                        unsigned bits = scene3dFreeCamApply(&c, &r, &in);
                        UT_ASSERT(c.slide == rs && c.zoom == rz);
                        UT_ASSERT(((bits & SCENE3D_FREECAM_ZOOM_PAST) != 0) ==
                                  (past != 0));
                    }
                }
            }
        }
    }
    return 0;
}

/* What a host leaves out does nothing, and the editor's tilt from a turning
 * drag goes the way it always has: a drag up looks more nearly down. */
static int freecamHostRules(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    r.tiltPerPx = 0.004f;
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    Scene3dFreeCamInput in = noInput();
    in.turnDy = -25.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.slide, 0.4f, 1e-5f));
    r.keyTilt = 0.0f;
    in = noInput();
    in.dt = 1.0f;
    in.tiltKeys = 1.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);

    /* The game's: no turn of the free camera's own, a look round by its
     * rate. */
    scene3dFreeCamRulesInit(&r);
    r.turnPerPx = 0.0f;
    r.lookPerPx = 0.005f;
    c = camAt(0.3f, 1.0f);
    in = noInput();
    in.turnDx = 30.0f;
    UT_ASSERT(scene3dFreeCamApply(&c, &r, &in) == 0);
    UT_ASSERT(c.heading == 1.0f);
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

/* The classic view's own rule for how far the scroll keys may take it
 * (client_render.c's manualScrollKeepsTankOnScreen): an offset of whole
 * squares, the square before the fifteen it shows, at least 0 and no more
 * than 240, with the tank's one-square sprite wholly inside what it shows.
 * The middle of what it shows is the offset and 8.5. The least and most
 * middles for a tank at `tank`, one side at a time; false for none. */
static int classicMiddles(float tank, float *least, float *most) {
    int found = 0;
    const int t = (int)lroundf(tank * 256.0f);
    for (int off = 0; off + 15 <= 255; off++) {
        if (t - 128 < (off + 1) * 256 || t + 128 > (off + 16) * 256) continue;
        float middle = (float)off + 8.5f;
        if (!found || middle < *least) *least = middle;
        if (!found || middle > *most) *most = middle;
        found = 1;
    }
    return found;
}

/* The game's 3D camera under a window placed from the classic view: the
 * keys move it as many squares a second as the classic view's scroll, at any
 * height, and it goes exactly as far from the tank as the classic view can
 * be scrolled, the window round the square it looks at. */
static int freecamWindow(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    /* Left out, neither the pace nor the hold does anything, so the Log
     * Viewer and the map editor are as they were. */
    UT_ASSERT(r.keyPanSquares == 0.0f && r.windowSquares == 0.0f);
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    c.x = 300.0f;
    UT_ASSERT(!scene3dFreeCamHoldToWindow(&c, &r, 100.5f, 120.5f));
    UT_ASSERT(c.x == 300.0f);

    /* Squares a second, whatever the picture's height. */
    r.keyPanSpan = 0.9f;
    r.keyPanSquares = 37.5f;
    Scene3dFreeCamInput in = noInput();
    in.dt = 0.1f;
    in.panAcross = 1.0f;
    for (int i = 0; i < 2; i++) {
        c = camAt(0.3f, 1.0f);
        /* Facing east, right is south (map y grows). */
        UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, TWO_PI_F * 0.25f,
                                        i == 0 ? 8.0f : 26.0f));
        UT_ASSERT(closeTo(c.x, 100.0f, 1e-3f) && closeTo(c.y, 123.75f, 1e-3f));
    }

    /* The hold is the classic view's own rule, for a tank anywhere on the
     * map, at the middle of a square or anywhere in it. */
    r.windowSquares = 15.0f;
    for (int i = 0; i <= 2550; i++) {
        float tank = 0.5f + (float)i * 0.1f;
        float least = 0.0f, most = 0.0f;
        if (!classicMiddles(tank, &least, &most)) continue;
        c = camAt(0.3f, 1.0f);
        c.x = -50.0f;
        c.y = 500.0f;
        scene3dFreeCamHoldToWindow(&c, &r, tank, tank);
        UT_ASSERT(closeTo(c.x, least, 1e-4f) && closeTo(c.y, most, 1e-4f));
        c.x = 500.0f;
        c.y = -50.0f;
        scene3dFreeCamHoldToWindow(&c, &r, tank, tank);
        UT_ASSERT(closeTo(c.x, most, 1e-4f) && closeTo(c.y, least, 1e-4f));
    }
    /* Seven squares either way for a tank in the middle of a square, as the
     * classic view's middle goes; a camera inside is left where it is. */
    c = camAt(0.3f, 1.0f);
    c.x = 200.0f;
    c.y = 124.5f;
    UT_ASSERT(scene3dFreeCamHoldToWindow(&c, &r, 184.5f, 124.5f));
    UT_ASSERT(c.x == 191.5f && c.y == 124.5f);
    UT_ASSERT(!scene3dFreeCamHoldToWindow(&c, &r, 184.5f, 124.5f));
    c.x = 180.25f;
    UT_ASSERT(!scene3dFreeCamHoldToWindow(&c, &r, 184.5f, 124.5f));
    UT_ASSERT(c.x == 180.25f);
    /* A tank driving off pushes the camera along with it. */
    c.x = 177.5f;
    UT_ASSERT(scene3dFreeCamHoldToWindow(&c, &r, 186.5f, 124.5f));
    UT_ASSERT(c.x == 179.5f);
    /* The window's middle is the square looked at. */
    int mx = 0, my = 0;
    c.x = 191.99f;
    c.y = 7.0f;
    scene3dFreeCamWindowSquare(&c, &mx, &my);
    UT_ASSERT(mx == 191 && my == 7);
    /* Nowhere for a tank that is not a number. */
    c.x = 400.0f;
    UT_ASSERT(!scene3dFreeCamHoldToWindow(&c, &r, NAN, 10.0f));

    /* Held down from where the camera starts on the tank, it reaches the
     * classic view's furthest in the time the classic view's scroll takes,
     * and stops there. */
    c = camAt(0.3f, 1.0f);
    c.x = 184.5f;
    c.y = 124.5f;
    in = noInput();
    in.dt = 1.0f / 60.0f;
    in.panAcross = 1.0f;
    int frames = 0;
    while (c.x < 191.5f && frames < 600) {
        scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 8.0f);
        scene3dFreeCamHoldToWindow(&c, &r, 184.5f, 124.5f);
        frames++;
    }
    /* 7 squares at 37.5 a second is 0.187 seconds: twelve frames. */
    UT_ASSERT(frames == 12);
    for (int i = 0; i < 60; i++) {
        scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 8.0f);
        scene3dFreeCamHoldToWindow(&c, &r, 184.5f, 124.5f);
    }
    UT_ASSERT(c.x == 191.5f && closeTo(c.y, 124.5f, 1e-4f));

    /* And the picture follows it there: the 3D camera, off the tank, given
     * where it looks each frame, keeps up with it and settles on it. */
    Scene3dCamera cam;
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1280.0f, 800.0f);
    scene3dCameraSetSlide(&cam, 1.0f);
    scene3dCameraUpdate(&cam, 184.5f, 0.0f, 124.5f, 0.0f, 0.0f);
    scene3dCameraSetOffTank(&cam, true);
    c.x = 184.5f;
    float at[3];
    float lag = 0.0f;
    for (int i = 0; i < 30; i++) {
        scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 8.0f);
        scene3dFreeCamHoldToWindow(&c, &r, 184.5f, 124.5f);
        scene3dCameraUpdate(&cam, c.x, 0.0f, c.y, 0.0f, in.dt);
        scene3dCameraLookedAt(&cam, at);
        if (c.x - at[0] > lag) lag = c.x - at[0];
        /* Never past where it is going. */
        UT_ASSERT(at[0] <= c.x + 1e-4f);
    }
    /* The ease keeps it within three squares behind at full pace, and half
     * a second after the key it is all but there. */
    UT_ASSERT(lag > 0.0f && lag < 3.0f);
    UT_ASSERT(closeTo(at[0], 191.5f, 0.05f));
    return 0;
}

/* The map editor's arrow keys over its 3D preview (meView3dKeys): squares a
 * second whatever the picture, up the way the camera faces and right across
 * the picture, so a turned camera still moves up the screen. */
static int freecamSquaresKeys(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    r.keyPanPx = 0.0f;
    r.keyPanSquares = 80.0f;
    Scene3dFreeCamInput in = noInput();
    in.dt = 0.05f;

    /* Facing north, up goes up the map and right goes east, 4 squares in a
     * twentieth of a second, with no picture size given. */
    Scene3dFreeCam c = camAt(0.3f, 1.0f);
    in.panAhead = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 0.0f));
    UT_ASSERT(closeTo(c.x, 100.0f, 1e-4f) && closeTo(c.y, 116.0f, 1e-4f));
    c = camAt(0.3f, 1.0f);
    in.panAhead = 0.0f;
    in.panAcross = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 0.0f));
    UT_ASSERT(closeTo(c.x, 104.0f, 1e-4f) && closeTo(c.y, 120.0f, 1e-4f));

    /* Turned to face east, up goes east and right goes south; facing south,
     * down goes north. */
    const float east = TWO_PI_F * 0.25f;
    c = camAt(0.3f, 1.0f);
    in.panAcross = 0.0f;
    in.panAhead = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, east, 0.0f));
    UT_ASSERT(closeTo(c.x, 104.0f, 1e-4f) && closeTo(c.y, 120.0f, 1e-4f));
    c = camAt(0.3f, 1.0f);
    in.panAhead = 0.0f;
    in.panAcross = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, east, 0.0f));
    UT_ASSERT(closeTo(c.x, 100.0f, 1e-4f) && closeTo(c.y, 124.0f, 1e-4f));
    c = camAt(0.3f, 1.0f);
    in.panAcross = 0.0f;
    in.panAhead = -1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, TWO_PI_F * 0.5f, 0.0f));
    UT_ASSERT(closeTo(c.x, 100.0f, 1e-4f) && closeTo(c.y, 116.0f, 1e-4f));

    /* The same at any zoom or slide, and the map's edge holds it. */
    c = camAt(1.0f, 3.0f);
    in.panAhead = 1.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 0.0f));
    UT_ASSERT(closeTo(c.y, 116.0f, 1e-4f));
    c.y = 2.0f;
    UT_ASSERT(scene3dFreeCamKeyMove(&c, &r, &in, 0.0f, 0.0f));
    UT_ASSERT(c.y == 0.0f);
    return 0;
}

/* The overview's click: the point looked at goes there, the camera's place
 * the look ahead short of it, nothing else changed, kept on the map. */
static int freecamLookTo(void) {
    Scene3dFreeCamRules r;
    scene3dFreeCamRulesInit(&r);
    Scene3dFreeCam c = camAt(0.3f, 2.0f);
    scene3dFreeCamLookTo(&c, &r, 40.5f, 60.5f, 0.0f, -3.0f);
    UT_ASSERT(closeTo(c.x, 40.5f, 1e-5f) && closeTo(c.y, 63.5f, 1e-5f));
    UT_ASSERT(c.heading == 1.0f && c.slide == 0.3f && c.zoom == 2.0f);
    scene3dFreeCamLookTo(&c, &r, 40.5f, 60.5f, 0.0f, 0.0f);
    UT_ASSERT(closeTo(c.x, 40.5f, 1e-5f) && closeTo(c.y, 60.5f, 1e-5f));
    scene3dFreeCamLookTo(&c, &r, 255.5f, 0.5f, -2.0f, 2.0f);
    UT_ASSERT(c.x == 256.0f && c.y == 0.0f);
    /* Nothing for a point that is no number. */
    scene3dFreeCamLookTo(&c, &r, NAN, 10.0f, 0.0f, 0.0f);
    UT_ASSERT(c.x == 256.0f && c.y == 0.0f);
    return 0;
}

/* The ground under a picture's corner, for the overview's outline. */
static int freecamGroundSeen(void) {
    float out[2];
    /* Straight down from 10 up: the square under the eye. */
    const float eye[3] = {50.0f, 10.0f, 70.0f};
    const float down[3] = {0.0f, -1.0f, 0.0f};
    UT_ASSERT(scene3dFreeCamGroundSeen(eye, down, 64.0f, out));
    UT_ASSERT(closeTo(out[0], 50.0f, 1e-4f) && closeTo(out[1], 70.0f, 1e-4f));
    /* At 45 degrees north it meets the ground 10 squares off. */
    const float slant = 0.70710678f;
    const float north[3] = {0.0f, -slant, -slant};
    UT_ASSERT(scene3dFreeCamGroundSeen(eye, north, 64.0f, out));
    UT_ASSERT(closeTo(out[0], 50.0f, 1e-3f) && closeTo(out[1], 60.0f, 1e-3f));
    /* Held to the reach: 5 squares that way. */
    UT_ASSERT(scene3dFreeCamGroundSeen(eye, north, 5.0f, out));
    UT_ASSERT(closeTo(out[0], 50.0f, 1e-3f) && closeTo(out[1], 65.0f, 1e-3f));
    /* Over the horizon, east and a little up: the reach along it. */
    const float up[3] = {0.8f, 0.6f, 0.0f};
    UT_ASSERT(scene3dFreeCamGroundSeen(eye, up, 64.0f, out));
    UT_ASSERT(closeTo(out[0], 114.0f, 1e-3f) && closeTo(out[1], 70.0f, 1e-3f));
    /* Straight up, or no reach, gives nothing. */
    const float sky[3] = {0.0f, 1.0f, 0.0f};
    UT_ASSERT(!scene3dFreeCamGroundSeen(eye, sky, 64.0f, out));
    UT_ASSERT(!scene3dFreeCamGroundSeen(eye, north, 0.0f, out));
    return 0;
}

int run_scene3d_freecam(void) {
    int failed = 0;
    failed |= freecamSquaresKeys();
    failed |= freecamLookTo();
    failed |= freecamGroundSeen();
    failed |= freecamShared();
    failed |= freecamRungs();
    failed |= freecamHostRules();
    failed |= freecamMoves();
    failed |= freecamWindow();
    return failed;
}
