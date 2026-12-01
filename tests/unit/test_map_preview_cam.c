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
 *   - map_preview_cam_reset: a drag only turns, the tilt keys tilt
 *                            no lower than the least slide, the wheel steps
 *                            nearer and back out no further than the
 *                            framing; a reset puts back the framing,
 *                            and a new framing keeps a moved camera
 *                            where it is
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

int run_map_preview_cam_reset(void) {
    MapPreviewCam c;
    mapPreviewCamInit(&c);
    mapPreviewCamFrame(&c, 40, 60, 99, 109, 320.0f, 240.0f);
    const float fit = c.fitZoom;
    const float homeX = c.cam.x, homeY = c.cam.y;
    UT_ASSERT(closeTo(homeX, 70.0f, 1e-4f) && closeTo(homeY, 85.0f, 1e-4f));

    /* A drag across turns it and does nothing else: no tilt, so the eye
     * neither comes nearer nor goes further as it turns, as in the map
     * editor's 3D view. */
    const float zoomBefore = c.cam.zoom;
    unsigned changed = mapPreviewCamInput(&c, 50.0f, 0.0f, 0.0f, 0, 0.0f);
    UT_ASSERT(changed == SCENE3D_FREECAM_TURNED);
    UT_ASSERT(!closeTo(c.cam.heading, MAP_PREVIEW_CAM_HEADING, 1e-3f));
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE, 1e-6f));
    UT_ASSERT(c.cam.zoom == zoomBefore);
    UT_ASSERT(c.moved);
    /* The tilt keys raise it... */
    changed = mapPreviewCamInput(&c, 0.0f, 1.0f, 0.1f, 0, 0.0f);
    UT_ASSERT(changed & SCENE3D_FREECAM_TILTED);
    UT_ASSERT(c.cam.slide > MAP_PREVIEW_CAM_SLIDE);
    UT_ASSERT(c.cam.zoom == zoomBefore);
    /* ...and never lower than the least slide, however long they are held
     * down. */
    mapPreviewCamInput(&c, 0.0f, -1.0f, 5.0f, 0, 0.0f);
    UT_ASSERT(closeTo(c.cam.slide, MAP_PREVIEW_CAM_SLIDE_MIN, 1e-6f));
    /* Keys held with no time gone are no change. */
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 1.0f, 0.0f, 0, 0.0f) == 0);

    /* The wheel steps nearer, to the nearest and no further... */
    changed = mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 1, 0.0f);
    UT_ASSERT(changed & SCENE3D_FREECAM_ZOOMED);
    UT_ASSERT(closeTo(c.cam.zoom, fit / MAP_PREVIEW_CAM_ZOOM_STEP, 1e-4f));
    UT_ASSERT(mapPreviewCamZoomShown(&c) > 1.0f);
    for (int i = 0; i < 100; i++) mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 1, 0.0f);
    UT_ASSERT(closeTo(c.cam.zoom, MAP_PREVIEW_CAM_ZOOM_NEAREST, 1e-5f));
    /* ...and back out no further than the framing. */
    for (int i = 0; i < 100; i++) mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, -1, 0.0f);
    UT_ASSERT(closeTo(c.cam.zoom, fit, 1e-4f));
    /* A held trigger's share of a notch. */
    mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0, 0.5f);
    UT_ASSERT(c.cam.zoom < fit && c.cam.zoom > fit / MAP_PREVIEW_CAM_ZOOM_STEP);
    /* Nothing asked for is no change. */
    UT_ASSERT(mapPreviewCamInput(&c, 0.0f, 0.0f, 0.0f, 0, 0.0f) == 0);

    /* A new framing (the picture was resized) keeps a moved camera where it
     * is, only holding its zoom to the new furthest. */
    c.cam.x = 50.0f;
    mapPreviewCamFrame(&c, 40, 60, 99, 109, 640.0f, 480.0f);
    UT_ASSERT(closeTo(c.cam.x, 50.0f, 1e-5f));
    UT_ASSERT(c.cam.zoom <= c.fitZoom + 1e-5f);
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
