/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * The map editor's 3D view's camera
 * (src/mapeditor/mapeditor_cam3d.c).
 *
 *   - mapedit_cam3d_tilt:   Page Up and Page Down tilt the
 *                           camera about the point it looks at
 *                           with the map drawn as big as it was
 *                           (measured on a real camera), and
 *                           the slide goes to its ends; a press
 *                           away from the ground straight down is
 *                           the change to the 2D canvas; the
 *                           editor's turning drag across turns
 *                           and up and down tilts, not zooming,
 *                           stopping at the ends and never handing
 *                           over to the canvas
 *   - mapedit_cam3d_zoom:   on the rungs the wheel goes exactly as
 *                           the free camera's; after a tilt a step
 *                           goes from the eye to the next rung that
 *                           way, never back, past the furthest
 *                           raises the camera to straight down and
 *                           then hands over to the 2D canvas, and a
 *                           step in lowers it before it comes nearer
 *   - mapedit_cam3d_keys:   the map's keys reach the 2D canvas or
 *                           the 3D view whichever panel has the
 *                           keyboard, but not while a text field or
 *                           a popup has them or the pointer is over
 *                           a panel (mapeditor_keys.h)
 *********************************************************/

#include <math.h>
#include <string.h>

#include "test_harness.h"
#include "mapeditor/mapeditor_cam3d.h"
#include "mapeditor/mapeditor_keys.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_freecam.h"
#include "scene3d/scene3d_view.h"

#define CAM_W 800.0f
#define CAM_H 600.0f

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

/* How many squares a view's camera, placed from c as the editor's 3D view
 * places it (mapeditor_view3d.c), shows from top to bottom at the distance
 * of the point it looks at: how big it draws the map. */
static float drawnSpan(const MeCam3d *c) {
    Scene3dCamera cam;
    scene3dCameraInit(&cam);
    cam.shakeOff = true;
    scene3dCameraSetViewport(&cam, c->pictureW, c->pictureH);
    scene3dCameraSetSlide(&cam, c->cam.slide);
    scene3dCameraUpdate(&cam, c->cam.x, 0.0f, c->cam.y, c->cam.heading, 0.0f);
    float zoom = meCam3dDrawnZoom(c);
    if (zoom < SCENE3D_VIEW_ZOOM_MIN) zoom = SCENE3D_VIEW_ZOOM_MIN;
    if (zoom > SCENE3D_VIEW_ZOOM_MAX) zoom = SCENE3D_VIEW_ZOOM_MAX;
    scene3dCameraZoom(&cam, zoom);
    float d[3];
    for (int i = 0; i < 3; i++) d[i] = cam.eye[i] - cam.target[i];
    /* proj[5] is the lens: 1 over the tangent of half of what it sees. */
    return 2.0f * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / cam.proj[5];
}

static void editorRules(Scene3dFreeCamRules *r) {
    /* mapeditor_view3d.c's. */
    meCam3dRules(r);
}

static void freshCam(MeCam3d *c) {
    meCam3dInit(c, 100.5f, 120.5f);
    meCam3dSetPicture(c, CAM_W, CAM_H);
}

/* Holds a tilt key for `seconds` in frames of 1/60 s, checking the span after
 * each frame. */
static int holdTilt(MeCam3d *c, const Scene3dFreeCamRules *r, float keys,
                    float seconds, float span) {
    for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) {
        unsigned got = meCam3dHands(c, r, 0, keys, false, 1.0f / 60.0f);
        UT_ASSERT((got & (SCENE3D_FREECAM_ZOOMED | SCENE3D_FREECAM_ZOOM_PAST)) == 0);
        UT_ASSERT(closeTo(meCam3dSpan(c), span, span * 1e-4f));
        UT_ASSERT(closeTo(drawnSpan(c), span, span * 1e-3f));
    }
    return 0;
}

int run_mapedit_cam3d_tilt(void) {
    Scene3dFreeCamRules r;
    editorRules(&r);
    MeCam3d c;
    freshCam(&c);
    UT_ASSERT(closeTo(c.cam.slide, ME_CAM3D_DEFAULT_SLIDE, 1e-6f));
    UT_ASSERT(closeTo(c.cam.zoom, 1.0f, 1e-6f) && !c.offRungs);

    const float span = drawnSpan(&c);
    UT_ASSERT(closeTo(meCam3dSpan(&c), span, span * 1e-4f));

    /* Page Up all the way to straight down: the span stays, the zoom goes
       down as the rig's distance goes up. */
    UT_ASSERT(holdTilt(&c, &r, 1.0f, 1.5f, span) == 0);
    UT_ASSERT(closeTo(c.cam.slide, 1.0f, 1e-6f));
    UT_ASSERT(c.offRungs && meCam3dDrawnZoom(&c) < 0.5f);
    UT_ASSERT(c.cam.x == 100.5f && c.cam.y == 120.5f && c.cam.heading == 0.0f);

    /* Page Down all the way back to low behind. */
    UT_ASSERT(holdTilt(&c, &r, -1.0f, 1.5f, span) == 0);
    UT_ASSERT(closeTo(c.cam.slide, 0.0f, 1e-6f));
    UT_ASSERT(meCam3dDrawnZoom(&c) > 1.0f);

    /* And back up to where it started: the zoom it started at. */
    UT_ASSERT(holdTilt(&c, &r, 1.0f, ME_CAM3D_DEFAULT_SLIDE / SCENE3D_FREECAM_KEY_TILT,
                       span) == 0);

    /* From the furthest rung straight down, Page Down to low behind keeps
       that span too, further than any rung reaches there. */
    freshCam(&c);
    c.cam.slide = 1.0f;
    c.cam.zoom = scene3dFreeCamFurthestZoom();
    const float topSpan = drawnSpan(&c);
    UT_ASSERT(holdTilt(&c, &r, -1.0f, 1.5f, topSpan) == 0);
    UT_ASSERT(closeTo(c.cam.slide, 0.0f, 1e-6f));
    UT_ASSERT(meCam3dDrawnZoom(&c) > scene3dFreeCamFurthestZoom());

    /* A fresh press away from the ground with it straight down is the
       change to the 2D canvas and changes nothing. */
    freshCam(&c);
    c.cam.slide = 1.0f;
    MeCam3d before = c;
    unsigned got = meCam3dHands(&c, &r, 0, 1.0f, true, 1.0f / 60.0f);
    UT_ASSERT(got & SCENE3D_FREECAM_ZOOM_PAST);
    UT_ASSERT(memcmp(&before, &c, sizeof c) == 0);

    /* The editor's turning drag: across only turns. */
    freshCam(&c);
    UT_ASSERT(r.tiltPerPx == 0.004f);
    got = meCam3dTurn(&c, &r, 40.0f, 0.0f);
    UT_ASSERT(got == SCENE3D_FREECAM_TURNED);
    UT_ASSERT(c.cam.slide == ME_CAM3D_DEFAULT_SLIDE && !c.offRungs);
    UT_ASSERT(closeTo(meCam3dSpan(&c), span, span * 1e-4f));

    /* Up tilts towards straight down, 0.004 a pixel as a map preview's,
       keeping the span; down tilts back. */
    got = meCam3dTurn(&c, &r, 0.0f, -50.0f);
    UT_ASSERT(got == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.cam.slide, ME_CAM3D_DEFAULT_SLIDE + 0.2f, 1e-5f));
    UT_ASSERT(closeTo(drawnSpan(&c), span, span * 1e-3f));
    got = meCam3dTurn(&c, &r, 0.0f, 25.0f);
    UT_ASSERT(got == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.cam.slide, ME_CAM3D_DEFAULT_SLIDE + 0.1f, 1e-5f));
    UT_ASSERT(closeTo(drawnSpan(&c), span, span * 1e-3f));

    /* A drag on past straight down stops there, the span kept, and is never
       the change to the 2D canvas, however far it goes. */
    for (int i = 0; i < 20; i++) {
        got = meCam3dTurn(&c, &r, 0.0f, -100.0f);
        UT_ASSERT((got & (SCENE3D_FREECAM_ZOOM_PAST | SCENE3D_FREECAM_ZOOMED)) == 0);
        UT_ASSERT(closeTo(drawnSpan(&c), span, span * 1e-3f));
    }
    UT_ASSERT(c.cam.slide == 1.0f);
    /* And one down to low behind, then on, stops there. */
    for (int i = 0; i < 20; i++) {
        got = meCam3dTurn(&c, &r, 0.0f, 100.0f);
        UT_ASSERT((got & (SCENE3D_FREECAM_ZOOM_PAST | SCENE3D_FREECAM_ZOOMED)) == 0);
        UT_ASSERT(closeTo(drawnSpan(&c), span, span * 1e-3f));
    }
    UT_ASSERT(c.cam.slide == 0.0f);
    /* A drag across and down at once turns and tilts. */
    got = meCam3dTurn(&c, &r, 30.0f, -30.0f);
    UT_ASSERT(got == (SCENE3D_FREECAM_TURNED | SCENE3D_FREECAM_TILTED));
    return 0;
}

/* The eye's distance for the camera's slide if zoom were drawn. */
static float eyeAt(const MeCam3d *c, float zoom) {
    return zoom * scene3dCameraRigDistance(c->cam.slide, 0.0f, c->pictureW,
                                           c->pictureH);
}

/* Whether the drawn zoom is one of the rungs the slide allows. */
static bool onAllowedRung(const MeCam3d *c) {
    const float zoom = meCam3dDrawnZoom(c);
    for (int i = 0; i < SCENE3D_CAM_ZOOM_RUNGS; i++) {
        const float k = scene3dCameraZoomRung(i);
        if (k <= scene3dCameraZoomNearest(c->cam.slide) + 1e-4f &&
            closeTo(zoom, 1.0f / k, 1e-5f)) {
            return true;
        }
    }
    return false;
}

int run_mapedit_cam3d_zoom(void) {
    Scene3dFreeCamRules r;
    editorRules(&r);

    /* Never tilted: the wheel is the free camera's, step for step, the
       raise past the furthest and the change to the canvas included. */
    MeCam3d c;
    freshCam(&c);
    Scene3dFreeCam plain = c.cam;
    const int walk[] = {1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1, -1,
                        -1, -1, -1, -1, -1, 1, 1, 2, -3};
    for (size_t i = 0; i < sizeof walk / sizeof walk[0]; i++) {
        Scene3dFreeCamInput in;
        memset(&in, 0, sizeof in);
        in.zoomSteps = walk[i];
        unsigned want = scene3dFreeCamApply(&plain, &r, &in);
        unsigned got = meCam3dHands(&c, &r, walk[i], 0.0f, false, 0.0f);
        UT_ASSERT(got == want);
        UT_ASSERT(memcmp(&plain, &c.cam, sizeof plain) == 0 && !c.offRungs);
        UT_ASSERT(meCam3dDrawnZoom(&c) == scene3dFreeCamDrawnZoom(&plain));
    }

    /* Tilted half way up from the start: the eye is between rungs. A step
       out comes to the next rung further than the eye, and on the rungs
       again. */
    freshCam(&c);
    for (int i = 0; i < 20; i++) meCam3dHands(&c, &r, 0, 1.0f, false, 1.0f / 60.0f);
    UT_ASSERT(c.offRungs && !onAllowedRung(&c));
    float eye = meCam3dEyeDistance(&c);
    float slide = c.cam.slide;
    unsigned got = meCam3dHands(&c, &r, -1, 0.0f, false, 0.0f);
    UT_ASSERT(got == SCENE3D_FREECAM_ZOOMED);
    UT_ASSERT(!c.offRungs && onAllowedRung(&c) && c.cam.slide == slide);
    UT_ASSERT(meCam3dEyeDistance(&c) > eye);
    /* No rung lies between. */
    for (int i = 0; i < SCENE3D_CAM_ZOOM_RUNGS; i++) {
        float e = eyeAt(&c, 1.0f / scene3dCameraZoomRung(i));
        UT_ASSERT(!(e > eye * 1.0001f && e < meCam3dEyeDistance(&c) * 0.9999f));
    }

    /* Tilted the same way, a step in lowers the camera first, as it does
       on a rung; the eye only comes nearer. */
    freshCam(&c);
    for (int i = 0; i < 20; i++) meCam3dHands(&c, &r, 0, 1.0f, false, 1.0f / 60.0f);
    eye = meCam3dEyeDistance(&c);
    slide = c.cam.slide;
    got = meCam3dHands(&c, &r, 1, 0.0f, false, 0.0f);
    UT_ASSERT(got == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.cam.slide, slide - SCENE3D_FREECAM_ZOOM_TILT, 1e-5f));
    UT_ASSERT(meCam3dEyeDistance(&c) < eye);
    /* Down to low behind, the eye coming no nearer than the nearest rung
       low behind, then on to the next rung nearer if there is one. */
    for (int i = 0; i < 10 && c.cam.slide > 0.0f; i++) {
        eye = meCam3dEyeDistance(&c);
        meCam3dHands(&c, &r, 1, 0.0f, false, 0.0f);
        UT_ASSERT(meCam3dEyeDistance(&c) <= eye * 1.0001f);
        UT_ASSERT(meCam3dEyeDistance(&c) >=
                  0.9999f * scene3dCameraRigDistance(0.0f, 0.0f, CAM_W, CAM_H) /
                      scene3dCameraZoomNearest(0.0f));
    }
    eye = meCam3dEyeDistance(&c);
    got = meCam3dHands(&c, &r, 1, 0.0f, false, 0.0f);
    UT_ASSERT(meCam3dEyeDistance(&c) <= eye);
    if (got & SCENE3D_FREECAM_ZOOMED) UT_ASSERT(!c.offRungs && onAllowedRung(&c));

    /* Furthest rung straight down tilted to low behind: further than any
       rung there. A step out raises the camera, the zoom kept, until it is
       straight down; one more is the change to the 2D canvas. */
    freshCam(&c);
    c.cam.slide = 1.0f;
    c.cam.zoom = scene3dFreeCamFurthestZoom();
    for (int i = 0; i < 120; i++) meCam3dHands(&c, &r, 0, -1.0f, false, 1.0f / 60.0f);
    UT_ASSERT(c.cam.slide == 0.0f && c.offRungs);
    int raises = 0;
    for (;;) {
        eye = meCam3dEyeDistance(&c);
        got = meCam3dHands(&c, &r, -1, 0.0f, false, 0.0f);
        if (got & SCENE3D_FREECAM_ZOOM_PAST) break;
        UT_ASSERT(got == SCENE3D_FREECAM_TILTED);
        UT_ASSERT(meCam3dEyeDistance(&c) >= eye * 0.9999f);
        UT_ASSERT(++raises <= 9);
    }
    UT_ASSERT(raises == 8 && c.cam.slide == 1.0f);

    /* Wherever a tilt leaves it, a step never takes the eye the wrong way. */
    for (int start = 0; start < SCENE3D_CAM_ZOOM_RUNGS; start++) {
        for (int frames = 1; frames < 80; frames += 7) {
            for (int way = -1; way <= 1; way += 2) {
                for (int dir = -1; dir <= 1; dir += 2) {
                    freshCam(&c);
                    c.cam.zoom = 1.0f / scene3dCameraZoomRung(start);
                    c.cam.slide = way > 0 ? 0.0f : 1.0f;
                    for (int i = 0; i < frames; i++) {
                        meCam3dHands(&c, &r, 0, (float)way, false, 1.0f / 60.0f);
                    }
                    eye = meCam3dEyeDistance(&c);
                    got = meCam3dHands(&c, &r, dir, 0.0f, false, 0.0f);
                    if (got & SCENE3D_FREECAM_ZOOM_PAST) continue;
                    if (dir > 0) {
                        UT_ASSERT(meCam3dEyeDistance(&c) <= eye * 1.0001f);
                    } else {
                        UT_ASSERT(meCam3dEyeDistance(&c) >= eye * 0.9999f);
                    }
                }
            }
        }
    }
    return 0;
}

int run_mapedit_cam3d_keys(void) {
    /* A panel focused by keyboard navigation, pointer over the 2D canvas or
       the 3D view: the arrows, + and - and Home reach the map, and over the
       3D view the tilt keys too. Nothing in the rule depends on which view
       is showing. */
    UT_ASSERT(meMapKeysFree(false, false));
    /* A text field being typed in, or a popup or modal open: they do not,
       with the pointer over the map or not. */
    UT_ASSERT(!meMapKeysFree(true, false));
    UT_ASSERT(!meMapKeysFree(true, true));
    /* The pointer over a panel: they are the panel's. */
    UT_ASSERT(!meMapKeysFree(false, true));
    return 0;
}
