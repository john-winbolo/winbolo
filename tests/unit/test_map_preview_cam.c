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
 * A map preview's 3D camera (src/gui/sdl3/map_preview_cam.c)
 * and the one 2D/3D choice every preview shares
 * (src/gui/sdl3/map_preview_mode.c).
 *
 *   - map_preview_cam_fit:   a bigger box takes a camera further
 *                            off, a wider picture fits it nearer,
 *                            and the zoom found is the least that
 *                            fits; the framing looks at the box's
 *                            middle from the south
 *   - map_preview_cam_reset: a drag across only turns; a drag up and
 *                            down and the tilt keys tilt, no lower than
 *                            the least slide, with the eye as far from
 *                            what it looks at as before (measured on a
 *                            real camera) and the zoom shown unchanged;
 *                            the wheel steps the eye nearer and back out
 *                            no further than the framing at any tilt; a
 *                            reset puts back the framing, and a new
 *                            framing keeps a moved camera where it is
 *   - map_preview_cam_drag_no_zoom: a drag at any tilt leaves a square of
 *                            the map as big on the screen as it was, and
 *                            the wheel makes it a step bigger
 *   - map_preview_mode_prefs: [WINDOW] "3D Map Preview" is the
 *                            choice, flat when absent
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "test_harness.h"
#include "common/prefs.h"
#include "gui/sdl3/map_preview_cam.h"
#include "gui/sdl3/map_preview_mode.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_view.h"

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

int run_map_preview_cam_fit(void) {
    float fitIsland = mapPreviewCamFitZoom(64.0f, 64.0f, MAP_PREVIEW_CAM_SLIDE,
                                       MAP_PREVIEW_CAM_HEADING,
                                       54, 54, 73, 73, 400.0f, 300.0f);
    float fitHundred = mapPreviewCamFitZoom(128.0f, 128.0f, MAP_PREVIEW_CAM_SLIDE,
                                     MAP_PREVIEW_CAM_HEADING,
                                     78, 78, 177, 177, 400.0f, 300.0f);
    float fitWider = mapPreviewCamFitZoom(128.0f, 128.0f, MAP_PREVIEW_CAM_SLIDE,
                                      MAP_PREVIEW_CAM_HEADING,
                                      78, 78, 177, 177, 800.0f, 300.0f);
    UT_ASSERT_MSG(fitIsland > 0.0f && fitIsland < fitHundred, "fitIsland %f fitHundred %f", fitIsland, fitHundred);
    /* A wider picture has room for the box's width; its height still
     * binds, so the camera comes no further off. */
    UT_ASSERT_MSG(fitWider <= fitHundred + 1e-3f, "fitWider %f fitHundred %f", fitWider, fitHundred);
    UT_ASSERT(fitHundred <= SCENE3D_VIEW_ZOOM_MAX);
    /* The whole of a large map is still framed. */
    float fitWhole = mapPreviewCamFitZoom(128.0f, 128.0f, MAP_PREVIEW_CAM_SLIDE,
                                       MAP_PREVIEW_CAM_HEADING,
                                       21, 21, 235, 235, 300.0f, 300.0f);
    UT_ASSERT_MSG(fitWhole > fitHundred && fitWhole < SCENE3D_VIEW_ZOOM_MAX,
                  "fitWhole %f fitHundred %f", fitWhole, fitHundred);
    /* An empty box or picture asks for no change. */
    UT_ASSERT(mapPreviewCamFitZoom(0.0f, 0.0f, 0.5f, 0.0f, 10, 10, 5, 5,
                                   100.0f, 100.0f) == 1.0f);
    UT_ASSERT(mapPreviewCamFitZoom(0.0f, 0.0f, 0.5f, 0.0f, 0, 0, 5, 5,
                                   0.0f, 100.0f) == 1.0f);

    MapPreviewCam c;
    mapPreviewCamInit(&c);
    UT_ASSERT(!c.framed && !c.moved);
    mapPreviewCamFrame(&c, 78, 78, 177, 177, 400.0f, 300.0f);
    UT_ASSERT(c.framed);
    UT_ASSERT(closeTo(c.cam.x, 128.0f, 1e-4f) && closeTo(c.cam.y, 128.0f, 1e-4f));
    UT_ASSERT(closeTo(c.cam.heading, MAP_PREVIEW_CAM_HEADING, 1e-6f));
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE, 1e-6f));
    UT_ASSERT(closeTo(c.cam.zoom, fitHundred, 1e-4f));
    UT_ASSERT(closeTo(mapPreviewCamZoomShown(&c), 1.0f, 1e-5f));
    /* An empty box frames the fitWhole map. */
    mapPreviewCamFrame(&c, 10, 10, 5, 5, 400.0f, 300.0f);
    UT_ASSERT(closeTo(c.homeX, 128.0f, 1e-4f) && closeTo(c.homeY, 128.0f, 1e-4f));
    return 0;
}

/* A view's camera, placed from c for a w x h picture as a preview places it
 * (map_preview_3d.c). */
static void drawnCamera(Scene3dCamera *cam, const MapPreviewCam *c, float w,
                        float h) {
    scene3dCameraInit(cam);
    cam->shakeOff = true;
    scene3dCameraSetViewport(cam, w, h);
    scene3dCameraSetSlide(cam, c->cam.slide);
    scene3dCameraSetOffTank(cam, true);
    scene3dCameraHoldFov(cam, mapPreviewCamFov());
    scene3dCameraUpdate(cam, c->cam.x, 0.0f, c->cam.y, c->cam.heading, 0.0f);
    scene3dCameraZoom(cam, c->cam.zoom);
}

/* How wide a square at the middle of the picture is drawn, in pixels. */
static float drawnSquare(const MapPreviewCam *c, float w, float h) {
    Scene3dCamera cam;
    drawnCamera(&cam, c, w, h);
    float px[2];
    for (int i = 0; i < 2; i++) {
        /* Half a square each way across the picture, so both are as far off
         * as what the camera looks at. */
        const float half = i == 0 ? -0.5f : 0.5f;
        float clip[4];
        scene3dMatTransform(clip, cam.viewProj,
                            cam.target[0] + cosf(cam.yaw) * half,
                            cam.target[1],
                            cam.target[2] + sinf(cam.yaw) * half, 1.0f);
        px[i] = clip[0] / clip[3] * 0.5f * w;
    }
    return px[1] - px[0];
}

/* How far the camera as drawn stands from the point it looks at. */
static float drawnEyeDistance(const MapPreviewCam *c, float w, float h) {
    Scene3dCamera cam;
    drawnCamera(&cam, c, w, h);
    float d[3];
    for (int i = 0; i < 3; i++) d[i] = cam.eye[i] - cam.target[i];
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

int run_map_preview_cam_reset(void) {
    MapPreviewCam c;
    mapPreviewCamInit(&c);
    mapPreviewCamFrame(&c, 40, 60, 99, 109, 320.0f, 240.0f);
    const float fit = c.fitZoom;
    const float homeX = c.cam.x, homeY = c.cam.y;
    UT_ASSERT(closeTo(homeX, 70.0f, 1e-4f) && closeTo(homeY, 85.0f, 1e-4f));

    const float framedEye = drawnEyeDistance(&c, 320.0f, 240.0f);
    UT_ASSERT(closeTo(mapPreviewCamEyeDistance(&c), framedEye, framedEye * 1e-4f));

    /* A drag across turns it and does nothing else: no tilt, and the eye
     * neither comes nearer nor goes further as it turns. */
    const float zoomBefore = c.cam.zoom;
    unsigned changed = mapPreviewCamInput(&c, 50.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(changed == SCENE3D_FREECAM_TURNED);
    UT_ASSERT(!closeTo(c.cam.heading, MAP_PREVIEW_CAM_HEADING, 1e-3f));
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE, 1e-6f));
    UT_ASSERT(c.cam.zoom == zoomBefore);
    UT_ASSERT(c.moved);
    const float heading = c.cam.heading;

    /* A drag up tilts it towards straight down and a drag down back
     * towards the ground, turning nothing. The eye stays as far from what it
     * looks at, as the view draws it, so the tilt does not zoom: the view's
     * zoom changes only to take out the rig's own change of distance. */
    changed = mapPreviewCamInput(&c, 0.0f, -40.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(changed == SCENE3D_FREECAM_TILTED);
    UT_ASSERT_MSG(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE + 40.0f * MAP_PREVIEW_CAM_TILT_PER_PX, 1e-5f),
                  "slide %f", c.cam.slide);
    UT_ASSERT(c.cam.heading == heading);
    UT_ASSERT(c.cam.zoom < zoomBefore);
    UT_ASSERT_MSG(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f),
                  "eye %f framed %f", drawnEyeDistance(&c, 320.0f, 240.0f), framedEye);
    UT_ASSERT(closeTo(mapPreviewCamZoomShown(&c), 1.0f, 1e-4f));
    changed = mapPreviewCamInput(&c, 0.0f, 80.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(changed == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(c.cam.slide < MAP_PREVIEW_CAM_SLIDE);
    UT_ASSERT(c.cam.zoom > zoomBefore);
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    UT_ASSERT(closeTo(mapPreviewCamZoomShown(&c), 1.0f, 1e-4f));
    /* A drag both ways turns and tilts at once. */
    changed = mapPreviewCamInput(&c, 10.0f, -10.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(changed == (SCENE3D_FREECAM_TURNED | SCENE3D_FREECAM_TILTED));
    /* All the way up to straight down and no further... */
    mapPreviewCamInput(&c, 0.0f, -5000.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(closeTo(c.cam.slide, 1.0f, 1e-6f));
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, -10.0f, 0.0f, 0.0f, 0, 0.0f) == 0);
    /* ...and down no lower than the least slide, the eye still where it
     * was. */
    mapPreviewCamInput(&c, 0.0f, 5000.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE_MIN, 1e-6f));
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 10.0f, 0.0f, 0.0f, 0, 0.0f) == 0);

    /* The tilt keys raise it, the eye kept where it was... */
    changed = mapPreviewCamInput(&c, 0.0f, 0.0f, 1.0f, 0.1f, 0, 0.0f);
    UT_ASSERT(changed == SCENE3D_FREECAM_TILTED);
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE_MIN + 0.1f * SCENE3D_FREECAM_KEY_TILT, 1e-5f));
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    /* ...and never lower than the least slide, however long they are held
     * down. */
    mapPreviewCamInput(&c, 0.0f, 0.0f, -1.0f, 5.0f, 0, 0.0f);
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE_MIN, 1e-6f));
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    /* Keys held with no time gone are no change. */
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 0.0f, 1.0f, 0.0f, 0, 0.0f) == 0);

    /* At any tilt the wheel steps the eye nearer, to the nearest and no
     * further... */
    const float nearestEye = MAP_PREVIEW_CAM_ZOOM_NEAREST * framedEye / fit;
    changed = mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f);
    UT_ASSERT(changed & SCENE3D_FREECAM_ZOOMED);
    UT_ASSERT(closeTo(mapPreviewCamEyeDistance(&c), framedEye / MAP_PREVIEW_CAM_ZOOM_STEP,
                      framedEye * 1e-4f));
    UT_ASSERT(closeTo(mapPreviewCamZoomShown(&c), MAP_PREVIEW_CAM_ZOOM_STEP, 1e-4f));
    for (int i = 0; i < 100; i++) mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f);
    UT_ASSERT(closeTo(mapPreviewCamEyeDistance(&c), nearestEye, nearestEye * 1e-4f));
    /* ...where a tilt to straight down keeps it, as the view draws it... */
    mapPreviewCamInput(&c, 0.0f, -5000.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(closeTo(c.cam.slide, 1.0f, 1e-6f));
    UT_ASSERT(c.cam.zoom >= SCENE3D_VIEW_ZOOM_MIN);
    UT_ASSERT_MSG(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), nearestEye, nearestEye * 1e-3f),
                  "eye %f nearest %f", drawnEyeDistance(&c, 320.0f, 240.0f), nearestEye);
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f) == 0);
    /* ...and back out no further than the framing. */
    for (int i = 0; i < 100; i++) mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, -1, 0.0f);
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    UT_ASSERT(closeTo(mapPreviewCamZoomShown(&c), 1.0f, 1e-4f));
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, -1, 0.0f) == 0);
    /* The framing's distance from the lowest tilt too. */
    mapPreviewCamInput(&c, 0.0f, 5000.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(c.cam.zoom <= SCENE3D_VIEW_ZOOM_MAX);
    UT_ASSERT(closeTo(drawnEyeDistance(&c, 320.0f, 240.0f), framedEye, framedEye * 1e-3f));
    /* A held trigger's share of a notch. */
    mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0.5f);
    UT_ASSERT(mapPreviewCamEyeDistance(&c) < framedEye &&
              mapPreviewCamEyeDistance(&c) > framedEye / MAP_PREVIEW_CAM_ZOOM_STEP);
    /* Nothing asked for is no change. */
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0.0f) == 0);

    /* A new framing (the picture was resized) keeps a moved camera where it
     * is, its eye as far off, held no further than the new framing's. */
    c.cam.x = 50.0f;
    const float eyeMoved = mapPreviewCamEyeDistance(&c);
    mapPreviewCamFrame(&c, 40, 60, 99, 109, 640.0f, 480.0f);
    UT_ASSERT(closeTo(c.cam.x, 50.0f, 1e-5f));
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE_MIN, 1e-6f));
    UT_ASSERT(mapPreviewCamZoomShown(&c) >= 1.0f - 1e-4f);
    UT_ASSERT(mapPreviewCamEyeDistance(&c) <= eyeMoved * (1.0f + 1e-4f));
    UT_ASSERT(c.moved);

    /* A reset is the framing again. */
    mapPreviewCamReset(&c);
    UT_ASSERT(!c.moved);
    UT_ASSERT(closeTo(c.cam.x, homeX, 1e-4f) && closeTo(c.cam.y, homeY, 1e-4f));
    UT_ASSERT(closeTo(c.cam.heading, MAP_PREVIEW_CAM_HEADING, 1e-6f));
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE, 1e-6f));
    UT_ASSERT(closeTo(c.cam.zoom, c.fitZoom, 1e-6f));
    /* And a camera not moved follows a new framing. */
    mapPreviewCamFrame(&c, 0, 0, 255, 255, 640.0f, 480.0f);
    UT_ASSERT(closeTo(c.cam.x, 128.0f, 1e-4f) && closeTo(c.cam.zoom, c.fitZoom, 1e-6f));
    return 0;
}

/* A right drag, whichever way it goes and at whatever tilt, leaves the map
 * as big as it was: only the wheel zooms. The eye's distance alone does not
 * show it, for a lens that narrows with the tilt zooms as well. */
int run_map_preview_cam_drag_no_zoom(void) {
    MapPreviewCam c;
    mapPreviewCamInit(&c);
    mapPreviewCamFrame(&c, 40, 60, 99, 109, 320.0f, 240.0f);
    for (int pass = 0; pass < 2; pass++) {
        const float size = drawnSquare(&c, 320.0f, 240.0f);
        UT_ASSERT(size > 0.0f);
        /* Up to straight down, and then down to the lowest. */
        for (int i = 0; i < 60; i++) {
            const float dy = i < 30 ? -10.0f : 10.0f;
            mapPreviewCamInput(&c, 7.0f, dy, 0.0f, 0.0f, 0, 0.0f);
            const float now = drawnSquare(&c, 320.0f, 240.0f);
            UT_ASSERT_MSG(closeTo(now, size, size * 2e-3f),
                          "slide %f: a square is %f pixels, was %f",
                          c.cam.slide, now, size);
            if (i == 29) UT_ASSERT(closeTo(c.cam.slide, 1.0f, 1e-6f));
        }
        UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE_MIN, 1e-6f));
        /* The wheel does zoom, by its step. */
        mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0.0f, 1, 0.0f);
        UT_ASSERT(closeTo(drawnSquare(&c, 320.0f, 240.0f),
                          size * MAP_PREVIEW_CAM_ZOOM_STEP, size * 5e-3f));
    }
    return 0;
}

int run_map_preview_mode_prefs(void) {
    char path[1024];
    char got[32];

    UT_ASSERT(utScratchPath(path, sizeof(path), "WinBolo.json"));
    remove(path);
    prefsInit(path);

    UT_ASSERT(!mapPreviewModeIs3d());
    mapPreviewModeSet3d(true);
    UT_ASSERT(mapPreviewModeIs3d());
    prefsGetString("WINDOW", "3D Map Preview", "", got, sizeof(got));
    UT_ASSERT(strcmp(got, "Yes") == 0);
    mapPreviewModeSet3d(false);
    UT_ASSERT(!mapPreviewModeIs3d());
    prefsGetString("WINDOW", "3D Map Preview", "", got, sizeof(got));
    UT_ASSERT(strcmp(got, "No") == 0);
    /* The game's own 3D View setting is another choice. */
    prefsSetString("WINDOW", "3D View", "Yes");
    UT_ASSERT(!mapPreviewModeIs3d());

    prefsShutdown();
    remove(path);
    return 0;
}
