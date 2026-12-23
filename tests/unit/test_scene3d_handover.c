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
 * The 3D view's change to the full screen map and back
 * (scene3d_handover.c), and the camera's turn to straight
 * down that lines the two pictures up
 * (scene3dCameraTowardsTopDown in scene3d_camera.c).
 *********************************************************/

#include <math.h>

#include "test_harness.h"
#include "overview_camera.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_handover.h"

#define PI_F 3.14159265359f

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

/* The timing: the turn, then the fade, each at its own pace, either way,
 * and turned round part way. */
static int handoverTiming(void) {
    Scene3dHandover h;
    scene3dHandoverInit(&h);
    UT_ASSERT(!scene3dHandoverActive(&h));
    UT_ASSERT(!scene3dHandoverMapHasInput(&h));
    UT_ASSERT(scene3dHandoverTurn(&h) == 0.0f && scene3dHandoverFade(&h) == 0.0f);
    /* Going back from the 3D view goes nowhere. */
    scene3dHandoverTo3d(&h);
    scene3dHandoverStep(&h, 1.0f);
    UT_ASSERT(h.along == 0.0f && !scene3dHandoverActive(&h));

    scene3dHandoverToMap(&h);
    UT_ASSERT(scene3dHandoverActive(&h));
    UT_ASSERT(scene3dHandoverTowardsMap(&h));
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_TURN_S * 0.5f);
    UT_ASSERT(closeTo(h.along, 0.5f, 1e-5f));
    UT_ASSERT(closeTo(scene3dHandoverTurn(&h), 0.5f, 1e-5f));
    UT_ASSERT(scene3dHandoverFade(&h) == 0.0f);
    UT_ASSERT(!scene3dHandoverMapHasInput(&h));
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_TURN_S * 0.5f);
    /* Turned all the way and still: the fade has not begun, and the map
     * has the pointer from here. */
    UT_ASSERT(closeTo(h.along, 1.0f, 1e-5f));
    UT_ASSERT(closeTo(scene3dHandoverTurn(&h), 1.0f, 1e-5f));
    UT_ASSERT(scene3dHandoverFade(&h) < 1e-4f);
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_FADE_S * 0.5f);
    UT_ASSERT(closeTo(h.along, 1.5f, 1e-4f));
    UT_ASSERT(scene3dHandoverTurn(&h) == 1.0f);
    UT_ASSERT(closeTo(scene3dHandoverFade(&h), 0.5f, 1e-3f));
    UT_ASSERT(scene3dHandoverMapHasInput(&h));
    /* One long step takes it to the end and it stops there. */
    scene3dHandoverStep(&h, 5.0f);
    UT_ASSERT(h.along == 2.0f && h.way == 0);
    UT_ASSERT(scene3dHandoverFade(&h) == 1.0f);
    UT_ASSERT(scene3dHandoverTowardsMap(&h));
    UT_ASSERT(scene3dHandoverActive(&h));
    /* Going to the map from the map goes nowhere. */
    scene3dHandoverToMap(&h);
    UT_ASSERT(h.way == 0);

    /* Back: the fade first, then the turn, and turned round part way. */
    scene3dHandoverTo3d(&h);
    UT_ASSERT(!scene3dHandoverTowardsMap(&h));
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_FADE_S * 0.75f);
    UT_ASSERT(closeTo(h.along, 1.25f, 1e-4f));
    scene3dHandoverToMap(&h);
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_FADE_S * 0.25f);
    UT_ASSERT(closeTo(h.along, 1.5f, 1e-4f));
    scene3dHandoverTo3d(&h);
    /* Past the middle, at the turn's pace below it. */
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_FADE_S * 0.5f +
                                SCENE3D_HANDOVER_TURN_S * 0.25f);
    UT_ASSERT(closeTo(h.along, 0.75f, 1e-4f));
    UT_ASSERT(!scene3dHandoverMapHasInput(&h));
    scene3dHandoverStep(&h, 1.0f);
    UT_ASSERT(h.along == 0.0f && h.way == 0);
    UT_ASSERT(!scene3dHandoverActive(&h));

    /* Nothing moves on a step of no time or of time that is not a number. */
    scene3dHandoverToMap(&h);
    scene3dHandoverStep(&h, 0.0f);
    scene3dHandoverStep(&h, NAN);
    scene3dHandoverStep(&h, -1.0f);
    UT_ASSERT(h.along == 0.0f && scene3dHandoverActive(&h));
    return 0;
}

/* The map zoom it lands on, and the height that gives a square size. */
static int handoverZoomAndHeight(void) {
    static const float ladder[] = { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f };
    const int count = (int)(sizeof ladder / sizeof ladder[0]);
    const float fov = SCENE3D_CAM_TOP_FOV * PI_F / 180.0f;

    /* The nearest at or out from the wanted zoom with squares no bigger
     * than the 3D view's at its furthest. */
    UT_ASSERT(scene3dHandoverMapRung(ladder, count, 16.0f, 1.0f, 19.2f) == 2);
    UT_ASSERT(scene3dHandoverMapRung(ladder, count, 16.0f, 1.0f, 16.0f) == 2);
    UT_ASSERT(scene3dHandoverMapRung(ladder, count, 16.0f, 1.0f, 13.8f) == 1);
    UT_ASSERT(scene3dHandoverMapRung(ladder, count, 16.0f, 1.0f, 40.0f) == 2);
    UT_ASSERT(scene3dHandoverMapRung(ladder, count, 16.0f, 2.0f, 40.0f) == 4);
    /* A view too small for any: the furthest. */
    UT_ASSERT(scene3dHandoverMapRung(ladder, count, 16.0f, 1.0f, 3.0f) == 0);

    /* The two are each other's inverse, and a height twice as great gives
     * squares half the size. */
    {
        float d = scene3dHandoverDistance(16.0f, fov, 900.0f);
        UT_ASSERT(d > 0.0f);
        UT_ASSERT(closeTo(scene3dHandoverSquarePx(d, fov, 900.0f), 16.0f, 1e-3f));
        UT_ASSERT(closeTo(scene3dHandoverSquarePx(2.0f * d, fov, 900.0f), 8.0f,
                        1e-3f));
        UT_ASSERT(scene3dHandoverDistance(0.0f, fov, 900.0f) == 0.0f);
    }

    /* For the game's own numbers: the 3D view at its furthest from straight
     * above, in a 1600 x 900 view, lands on the map at 1x, and the camera
     * goes up to get there, not down. */
    {
        float furthest = scene3dCameraTopDistance(1600.0f, 900.0f) /
                         scene3dCameraZoomRung(0);
        float px3d = scene3dHandoverSquarePx(furthest, fov, 900.0f);
        int rung = scene3dHandoverMapRung(ladder, count, 16.0f,
                                          SCENE3D_HANDOVER_MAP_ZOOM, px3d);
        UT_ASSERT(ladder[rung] == 1.0f);
        UT_ASSERT(scene3dHandoverDistance(16.0f * ladder[rung], fov, 900.0f) >=
                  furthest);
        /* A short window goes to the next zoom out, for the same reason. */
        furthest = scene3dCameraTopDistance(1280.0f, 720.0f) /
                   scene3dCameraZoomRung(0);
        px3d = scene3dHandoverSquarePx(furthest, fov, 720.0f);
        rung = scene3dHandoverMapRung(ladder, count, 16.0f,
                                      SCENE3D_HANDOVER_MAP_ZOOM, px3d);
        UT_ASSERT(ladder[rung] == 0.75f);
        UT_ASSERT(scene3dHandoverDistance(16.0f * ladder[rung], fov, 720.0f) >=
                  furthest);
    }
    return 0;
}

/* Turned all the way down, the 3D camera's picture of the ground is the
 * map's: each point of the ground lands on the pixel the map's camera puts
 * it at, to within the map's rounding to whole pixels, wherever the camera
 * was before and whatever it was doing. */
static int handoverLinesUp(void) {
    const float viewW = 1600.0f, viewH = 900.0f;
    const float fov = SCENE3D_CAM_TOP_FOV * PI_F / 180.0f;
    static const float zooms[] = { 0.75f, 1.0f, 1.5f };
    for (int z = 0; z < 3; z++) {
        OverviewCamera map;
        overviewCameraInit(&map);
        overviewCameraSetZoomScale(&map, zooms[z]);
        map.cx = 101.37f;
        map.cy = 77.81f;
        float squarePx = 16.0f * overviewCameraZoomScale(&map);
        float distance = scene3dHandoverDistance(squarePx, fov, viewH);

        Scene3dCamera cam;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, viewW, viewH);
        cam.shakeOff = true;
        /* Low behind a tank facing east, looked round and zoomed in. */
        scene3dCameraSetSlide(&cam, 0.2f);
        scene3dCameraUpdate(&cam, 96.0f, 0.0f, 80.0f, PI_F * 0.5f, 0.0f);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.4f, 0.1f);
        scene3dCameraRefresh(&cam);
        scene3dCameraZoom(&cam, 0.7f);

        /* None of the way changes nothing. */
        {
            float eye[3] = { cam.eye[0], cam.eye[1], cam.eye[2] };
            scene3dCameraTowardsTopDown(&cam, 0.0f, map.cx, map.cy, distance);
            UT_ASSERT(eye[0] == cam.eye[0] && eye[1] == cam.eye[1] &&
                      eye[2] == cam.eye[2]);
        }
        /* Part of the way is between: higher than it was, short of the end. */
        {
            Scene3dCamera half = cam;
            scene3dCameraTowardsTopDown(&half, 0.5f, map.cx, map.cy, distance);
            UT_ASSERT(half.distance > cam.distance && half.distance < distance);
            UT_ASSERT(half.pitch > cam.pitch &&
                      half.pitch < SCENE3D_CAM_TOP_PITCH * PI_F / 180.0f);
        }
        scene3dCameraTowardsTopDown(&cam, 1.0f, map.cx, map.cy, distance);
        UT_ASSERT(closeTo(cam.eye[0], map.cx, 1e-3f));
        UT_ASSERT(closeTo(cam.eye[2], map.cy, 1e-3f));
        UT_ASSERT(closeTo(cam.eye[1], distance, 1e-2f));
        UT_ASSERT(cam.yaw == 0.0f || fabsf(cam.yaw) < 1e-6f);

        /* The straight down key's look round: a look held turns the camera
         * from there about the same point at the same distance, a look let
         * go to stay is left out, and so is all of it at a share of 0. */
        {
            Scene3dCamera look = cam;
            scene3dCameraLookFromTopDown(&look, 0.0f);
            UT_ASSERT(look.eye[0] == cam.eye[0] && look.eye[1] == cam.eye[1] &&
                      look.eye[2] == cam.eye[2]);
            look.lookYaw = 0.6f;
            look.lookPitch = -0.5f;
            scene3dCameraLookFromTopDown(&look, 1.0f);
            UT_ASSERT(closeTo(look.yaw, 0.6f, 1e-5f));
            UT_ASSERT(closeTo(look.pitch,
                              SCENE3D_CAM_TOP_PITCH * PI_F / 180.0f - 0.5f,
                              1e-5f));
            UT_ASSERT(look.target[0] == cam.target[0] &&
                      look.target[2] == cam.target[2]);
            float dx = look.eye[0] - look.target[0];
            float dy = look.eye[1] - look.target[1];
            float dz = look.eye[2] - look.target[2];
            UT_ASSERT(closeTo(sqrtf(dx * dx + dy * dy + dz * dz), distance,
                              1e-2f));
            /* Never below the lowest a look round goes. */
            Scene3dCamera low = cam;
            low.lookPitch = -3.0f;
            scene3dCameraLookFromTopDown(&low, 1.0f);
            UT_ASSERT(closeTo(low.pitch,
                              SCENE3D_CAM_LOOK_MIN_PITCH * PI_F / 180.0f,
                              1e-5f));
            /* Let go to stay, it is not shown. */
            Scene3dCamera stay = cam;
            stay.lookYaw = 0.6f;
            stay.lookHeld = false;
            stay.lookStay = true;
            scene3dCameraLookFromTopDown(&stay, 1.0f);
            UT_ASSERT(stay.eye[0] == cam.eye[0] && stay.eye[1] == cam.eye[1] &&
                      stay.eye[2] == cam.eye[2]);
        }

        float worst = 0.0f;
        for (int gy = -20; gy <= 20; gy += 5) {
            for (int gx = -40; gx <= 40; gx += 5) {
                float wx = map.cx + (float)gx + 0.25f;
                float wz = map.cy + (float)gy + 0.6f;
                float world[3] = { wx, 0.0f, wz };
                float sx = 0.0f, sy = 0.0f, mx = 0.0f, my = 0.0f;
                UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
                overviewCameraWorldToScreen(&map, (int)viewW, (int)viewH, wx, wz,
                                            &mx, &my);
                float d = fmaxf(fabsf(sx - mx), fabsf(sy - my));
                if (d > worst) worst = d;
            }
        }
        /* The map puts its first square on a whole pixel, so up to half a
         * pixel, with a little over for the float work. */
        UT_ASSERT(worst <= 0.75f);

        /* And a pick through the 3D picture finds the square the map draws
         * under the same pixel, away from the squares' edges. */
        for (int i = 0; i < 6; i++) {
            float px = 200.0f + 230.0f * (float)i, py = 120.0f + 120.0f * (float)i;
            int ax = 0, ay = 0, bx = 0, by = 0;
            float hit[3];
            if (!overviewCameraScreenToWorld(&map, (int)viewW, (int)viewH, px, py,
                                             &bx, &by)) {
                continue;
            }
            float cxs = 0.0f, cys = 0.0f;
            overviewCameraWorldToScreen(&map, (int)viewW, (int)viewH,
                                        (float)bx + 0.5f, (float)by + 0.5f,
                                        &cxs, &cys);
            UT_ASSERT(scene3dCameraPickSurface(&cam, cxs, cys, NULL, NULL, hit,
                                               &ax, &ay));
            UT_ASSERT(ax == bx && ay == by);
        }
    }
    return 0;
}

/* What a frame of the change shows, for a host's 2D view, and the zoom it
 * lands on for a host whose 3D zoom is continuous as for one with rungs. */
static int handoverShowAndLanding(void) {
    const float fov = SCENE3D_CAM_TOP_FOV * PI_F / 180.0f;
    Scene3dHandover h;
    Scene3dHandoverMap map = { 40.5f, 60.25f, 12.0f };
    Scene3dHandoverShow show;
    scene3dHandoverInit(&h);
    scene3dHandoverShowOf(&h, &map, 720.0f, &show);
    UT_ASSERT(!show.active && show.scene && !show.mapHasInput);
    UT_ASSERT(show.turn == 0.0f && show.fade == 0.0f && show.distance == 0.0f);
    /* Set off but not yet moved is still the 3D view alone. */
    scene3dHandoverToMap(&h);
    scene3dHandoverShowOf(&h, &map, 720.0f, &show);
    UT_ASSERT(!show.active && show.scene);
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_TURN_S * 0.5f);
    scene3dHandoverShowOf(&h, &map, 720.0f, &show);
    UT_ASSERT(show.active && show.scene && !show.mapHasInput);
    UT_ASSERT(closeTo(show.turn, scene3dHandoverTurn(&h), 1e-6f));
    UT_ASSERT(closeTo(show.distance, scene3dHandoverDistance(12.0f, fov, 720.0f),
                      1e-4f));
    scene3dHandoverStep(&h, SCENE3D_HANDOVER_TURN_S * 0.5f +
                                SCENE3D_HANDOVER_FADE_S * 0.5f);
    scene3dHandoverShowOf(&h, &map, 720.0f, &show);
    UT_ASSERT(show.active && show.scene && show.mapHasInput);
    UT_ASSERT(show.fade > 0.0f && show.fade < 1.0f && show.turn == 1.0f);
    scene3dHandoverStep(&h, 1.0f);
    scene3dHandoverShowOf(&h, &map, 720.0f, &show);
    UT_ASSERT(show.active && !show.scene && show.fade == 1.0f);

    /* The game's: its furthest rung, as the view's zoom of one over it, in
     * the map's ladder, gives what the camera's numbers give. */
    static const float ladder[] = { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
    const int count = 5;
    {
        float furthest = scene3dCameraTopDistance(1280.0f, 720.0f) /
                         scene3dCameraZoomRung(0);
        int rung = scene3dHandoverMapRung(
            ladder, count, 16.0f, SCENE3D_HANDOVER_MAP_ZOOM,
            scene3dHandoverSquarePx(furthest, fov, 720.0f));
        UT_ASSERT(scene3dHandoverLanding(ladder, count, 16.0f, 1280.0f, 720.0f,
                                         1.0f / scene3dCameraZoomRung(0)) == rung);
    }
    /* The Log Viewer's and the editor's ladders, which stop at 0.5x: their
     * 3D views step the game's rungs, so the furthest is the game's, and
     * the change lands on the 2D view's 1x in a large window and on its
     * furthest zoom in a short one, never on a zoom with bigger squares. */
    {
        static const float lvLadder[] = { 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f,
                                          1.5f, 2.0f };
        float furthestZoom = 1.0f / scene3dCameraZoomRung(0);
        int rung = scene3dHandoverLanding(lvLadder, 8, 16.0f, 1600.0f, 900.0f,
                                          furthestZoom);
        UT_ASSERT(lvLadder[rung] == 1.0f);
        rung = scene3dHandoverLanding(lvLadder, 8, 16.0f, 800.0f, 600.0f,
                                      furthestZoom);
        float px3d = scene3dHandoverSquarePx(
            scene3dCameraTopDistance(800.0f, 600.0f) * furthestZoom, fov, 600.0f);
        UT_ASSERT(16.0f * lvLadder[rung] <= px3d + 1e-3f || rung == 0);
    }
    return 0;
}

/* A host that keeps the change's time itself (scene3dHandoverSetSeconds):
 * the change put where scene3dHandoverStep would have it after that long
 * on the way to the map, still, and held at either end and below 0. */
int run_scene3d_handover_set_seconds(void) {
    const float turn = SCENE3D_HANDOVER_TURN_S;
    const float fade = SCENE3D_HANDOVER_FADE_S;
    const float at[] = {0.01f, turn * 0.25f, turn * 0.5f, turn, turn + fade * 0.3f,
                        turn + fade * 0.5f, turn + fade * 0.9f};
    Scene3dHandover h, stepped;
    size_t i;

    /* At 0, below it and for a number that is none, the 3D view. */
    scene3dHandoverInit(&h);
    scene3dHandoverSetSeconds(&h, 0.0f);
    UT_ASSERT(h.along == 0.0f && h.way == 0 && !scene3dHandoverActive(&h));
    scene3dHandoverSetSeconds(&h, turn);
    scene3dHandoverSetSeconds(&h, -1.0f);
    UT_ASSERT(h.along == 0.0f && h.way == 0);
    scene3dHandoverSetSeconds(&h, turn);
    scene3dHandoverSetSeconds(&h, NAN);
    UT_ASSERT(h.along == 0.0f && h.way == 0);

    /* Each moment as scene3dHandoverStep reaches it on the way to the map. */
    for (i = 0; i < sizeof(at) / sizeof(at[0]); i++) {
        scene3dHandoverInit(&stepped);
        scene3dHandoverToMap(&stepped);
        scene3dHandoverStep(&stepped, at[i]);
        scene3dHandoverSetSeconds(&h, at[i]);
        UT_ASSERT_MSG(closeTo(h.along, stepped.along, 1e-5f),
                      "at %.3f s: %.5f, scene3dHandoverStep's %.5f", at[i], h.along, stepped.along);
        UT_ASSERT(h.way == 0);
        UT_ASSERT(closeTo(scene3dHandoverTurn(&h), scene3dHandoverTurn(&stepped), 1e-5f));
        UT_ASSERT(closeTo(scene3dHandoverFade(&h), scene3dHandoverFade(&stepped), 1e-3f));
    }

    /* The turn straight down, then the fade half way. */
    scene3dHandoverSetSeconds(&h, turn);
    UT_ASSERT(closeTo(h.along, 1.0f, 1e-6f) && scene3dHandoverMapHasInput(&h));
    scene3dHandoverSetSeconds(&h, turn + fade * 0.5f);
    UT_ASSERT(closeTo(h.along, 1.5f, 1e-5f));

    /* The whole way and past it, the map. */
    scene3dHandoverSetSeconds(&h, turn + fade);
    UT_ASSERT(h.along == 2.0f && h.way == 0);
    scene3dHandoverSetSeconds(&h, 100.0f);
    UT_ASSERT(h.along == 2.0f && scene3dHandoverFade(&h) == 1.0f);

    /* Still: scene3dHandoverStep after it moves nothing. */
    scene3dHandoverSetSeconds(&h, turn * 0.5f);
    scene3dHandoverStep(&h, 1.0f);
    UT_ASSERT(closeTo(h.along, 0.5f, 1e-6f));
    return 0;
}

int run_scene3d_handover(void) {
    if (handoverTiming() != 0) return 1;
    if (handoverZoomAndHeight() != 0) return 1;
    if (handoverLinesUp() != 0) return 1;
    if (handoverShowAndLanding() != 0) return 1;
    return 0;
}
