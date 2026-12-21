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
 * The squares a 3D picture is kept to under Classic Mode
 * and an overview window of None (scene3d_window.c): where
 * the window is from the classic view's offset and the part
 * of a square it is scrolled by, which squares and points
 * are in it, the edges the shaders take and the map with
 * every other square taken out. And the camera that looks
 * straight down on it (scene3dCameraOverSquares): the
 * window's squares fill the picture's shorter side square
 * for square, north up, whatever the rig was doing, and a
 * pixel picks the square the classic view has there.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "overview_types.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_window.h"

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

/* The fifteen squares after the offset, kept on the map; scrolled part of a
 * square, the picture moves by that part and covers a square more. */
static int windowPlace(void) {
    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.0f, 0.0f, 15);
    UT_ASSERT(w.on);
    UT_ASSERT(w.x0 == 11 && w.x1 == 25 && w.y0 == 21 && w.y1 == 35);
    UT_ASSERT(w.left == 11.0f && w.top == 21.0f && w.size == 15.0f);
    w = scene3dWindowFromOffset(-5, 248, 0.0f, 0.0f, 15);
    UT_ASSERT(w.x0 == 0 && w.x1 == 10);
    UT_ASSERT(w.y0 == 249 && w.y1 == 255);
    w = scene3dWindowFromOffset(10, 20, 0.25f, -0.5f, 15);
    UT_ASSERT(w.left == 11.25f && w.top == 20.5f);
    UT_ASSERT(w.x0 == 11 && w.x1 == 26 && w.y0 == 20 && w.y1 == 35);
    w = scene3dWindowFromOffset(10, 20, NAN, 0.0f, 15);
    UT_ASSERT(w.left == 11.0f);
    return 0;
}

/* A square any part of the picture covers is in the window; a point is in
 * it up to the picture's far edges and no further; everything is in a window
 * that is off, and a point that is not a number is in none. */
static int windowHas(void) {
    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.0f, 0.0f, 15);
    UT_ASSERT(scene3dWindowHas(&w, 11, 21) && scene3dWindowHas(&w, 25, 35));
    UT_ASSERT(!scene3dWindowHas(&w, 10, 21) && !scene3dWindowHas(&w, 26, 30));
    UT_ASSERT(!scene3dWindowHas(&w, 15, 20) && !scene3dWindowHas(&w, 15, 36));
    UT_ASSERT(scene3dWindowHasPoint(&w, 11.0f, 21.0f));
    UT_ASSERT(scene3dWindowHasPoint(&w, 25.999f, 35.999f));
    UT_ASSERT(!scene3dWindowHasPoint(&w, 26.0f, 30.0f));
    UT_ASSERT(!scene3dWindowHasPoint(&w, 10.999f, 30.0f));
    UT_ASSERT(!scene3dWindowHasPoint(&w, 15.0f, 36.0f));
    UT_ASSERT(!scene3dWindowHasPoint(&w, NAN, 30.0f));

    w = scene3dWindowFromOffset(10, 20, 0.5f, 0.0f, 15);
    UT_ASSERT(scene3dWindowHas(&w, 11, 21) && scene3dWindowHas(&w, 26, 21));
    UT_ASSERT(!scene3dWindowHasPoint(&w, 11.4f, 30.0f));
    UT_ASSERT(scene3dWindowHasPoint(&w, 26.4f, 30.0f));
    UT_ASSERT(!scene3dWindowHasPoint(&w, 26.5f, 30.0f));

    Scene3dWindow off;
    memset(&off, 0, sizeof off);
    UT_ASSERT(scene3dWindowHas(&off, 200, 3));
    UT_ASSERT(scene3dWindowHasPoint(&off, 200.5f, 3.5f));
    UT_ASSERT(scene3dWindowHas(NULL, 0, 0));
    return 0;
}

/* West and north on the picture's own edges, east and south fifteen squares
 * on, and the middle between; off, the east below the west, which the
 * shaders read as no window. */
static int windowEdges(void) {
    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.0f, 0.0f, 15);
    float e[4];
    scene3dWindowEdges(&w, e);
    UT_ASSERT(e[0] == 11.0f && e[1] == 21.0f && e[2] == 26.0f && e[3] == 36.0f);
    float mx = 0.0f, my = 0.0f;
    scene3dWindowMiddle(&w, &mx, &my);
    UT_ASSERT(mx == 18.5f && my == 28.5f);
    w = scene3dWindowFromOffset(10, 20, 0.75f, 0.125f, 15);
    scene3dWindowEdges(&w, e);
    UT_ASSERT(e[0] == 11.75f && e[1] == 21.125f);
    UT_ASSERT(e[2] - e[0] == 15.0f && e[3] - e[1] == 15.0f);
    Scene3dWindow off;
    memset(&off, 0, sizeof off);
    scene3dWindowEdges(&off, e);
    UT_ASSERT(!(e[2] > e[0]));
    return 0;
}

/* Every square outside the window is a square never seen, with no flags and
 * nothing under it; those inside are as they were, and are the squares
 * counted seen. The window off copies the map as it is. */
static int windowMaskMap(void) {
    OverviewMap *in = calloc(1, sizeof *in);
    OverviewMap *out = calloc(1, sizeof *out);
    UT_ASSERT(in != NULL && out != NULL);
    memset(in->tile, 7, sizeof in->tile);
    memset(in->flags, OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT, sizeof in->flags);
    memset(in->under, 3, sizeof in->under);
    in->tile[12][22] = OVERVIEW_UNSEEN;
    in->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE - 1;
    in->generation = 41;

    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.0f, 0.0f, 15);
    scene3dWindowMaskMap(&w, 0, in, out);
    int bad = 0;
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
            bool inside = x >= 11 && x <= 25 && y >= 21 && y <= 35;
            if (inside) {
                if (out->tile[x][y] != in->tile[x][y] ||
                    out->flags[x][y] != in->flags[x][y] ||
                    out->under[x][y] != in->under[x][y]) {
                    bad++;
                }
            } else if (out->tile[x][y] != OVERVIEW_UNSEEN ||
                       out->flags[x][y] != 0 ||
                       out->under[x][y] != OVERVIEW_UNSEEN) {
                bad++;
            }
        }
    }
    UT_ASSERT(bad == 0);
    UT_ASSERT(out->seenCount == 15 * 15 - 1);
    UT_ASSERT(out->generation == 41);

    /* Part way through a scroll the squares at both ends are kept. */
    w = scene3dWindowFromOffset(10, 20, 0.5f, 0.5f, 15);
    scene3dWindowMaskMap(&w, 0, in, out);
    UT_ASSERT(out->seenCount == 16 * 16 - 1);
    /* And with a margin, that many squares more each way. */
    w = scene3dWindowFromOffset(10, 20, 0.0f, 0.0f, 15);
    scene3dWindowMaskMap(&w, 2, in, out);
    UT_ASSERT(out->seenCount == 19 * 19 - 1);
    UT_ASSERT(out->tile[9][19] == 7 && out->tile[8][19] == OVERVIEW_UNSEEN);
    UT_ASSERT(out->tile[27][37] == 7 && out->tile[28][37] == OVERVIEW_UNSEEN);

    Scene3dWindow off;
    memset(&off, 0, sizeof off);
    scene3dWindowMaskMap(&off, 2, in, out);
    UT_ASSERT(memcmp(in, out, sizeof *in) == 0);
    free(in);
    free(out);
    return 0;
}

/* Every seen square the window covers, and the margin round it, is marked
 * in sight, without the mark that lets what moves on it be drawn; a square
 * never seen, a square hidden and a square outside are left as they were. */
static int windowLightMap(void) {
    OverviewMap *map = calloc(1, sizeof *map);
    UT_ASSERT(map != NULL);
    memset(map->tile, 7, sizeof map->tile);
    /* Fifteen whole squares in sight, as the game marks them, and the window
       half a square on: it covers a sixteenth column and row. */
    for (int x = 11; x <= 25; x++) {
        for (int y = 21; y <= 35; y++) {
            map->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    map->flags[26][30] = OVERVIEW_F_MINE;
    map->tile[26][31] = OVERVIEW_UNSEEN;
    /* A hidden square as the game marks it: without the mark for in sight. */
    map->flags[20][30] = OVERVIEW_F_HIDDEN;
    map->flags[26][32] = OVERVIEW_F_HIDDEN | OVERVIEW_F_MINE;
    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.5f, 0.5f, 15);
    UT_ASSERT(w.x0 == 11 && w.x1 == 26 && w.y0 == 21 && w.y1 == 36);
    scene3dWindowLightMap(&w, 2, map);
    /* The sixteenth column and row, and the margin. */
    UT_ASSERT(map->flags[26][25] == OVERVIEW_F_LIVE);
    UT_ASSERT(map->flags[15][36] == OVERVIEW_F_LIVE);
    UT_ASSERT(map->flags[28][38] == OVERVIEW_F_LIVE);
    UT_ASSERT(map->flags[9][19] == OVERVIEW_F_LIVE);
    UT_ASSERT(map->flags[26][30] == (OVERVIEW_F_LIVE | OVERVIEW_F_MINE));
    /* Left as they were. */
    UT_ASSERT(map->flags[26][31] == 0);
    UT_ASSERT(map->flags[20][30] == OVERVIEW_F_HIDDEN);
    UT_ASSERT(map->flags[26][32] == (OVERVIEW_F_HIDDEN | OVERVIEW_F_MINE));
    UT_ASSERT(map->flags[15][25] == (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT));
    UT_ASSERT(map->flags[29][30] == 0 && map->flags[8][30] == 0);
    UT_ASSERT(map->flags[15][39] == 0 && map->flags[15][18] == 0);

    /* The window off: nothing. */
    Scene3dWindow off;
    memset(&off, 0, sizeof off);
    scene3dWindowLightMap(&off, 2, map);
    UT_ASSERT(map->flags[40][40] == 0);
    free(map);
    return 0;
}

/* A camera that was behind a turning tank, zoomed and looked round with. */
static void busyCamera(Scene3dCamera *cam, float w, float h) {
    scene3dCameraInit(cam);
    scene3dCameraSetViewport(cam, w, h);
    scene3dCameraSetSlide(cam, 0.0f);
    cam->lookYaw = 0.7f;
    cam->lookPitch = 0.2f;
    scene3dCameraUpdate(cam, 40.5f, 0.0f, 70.5f, 1.1f, 0.0f);
    scene3dCameraZoom(cam, 2.0f);
}

/* Where (x, z) on level ground is drawn. */
static int drawnAt(const Scene3dCamera *cam, float x, float z, float *sx,
                   float *sy) {
    const float p[3] = {x, 0.0f, z};
    return scene3dCameraWorldToScreen(cam, p, sx, sy);
}

/* Straight above the window's middle, north up and east to the right, its
 * corners on the corners of a square picture to a hundredth of a pixel, the
 * lines between its squares every fifteenth of the side, whatever the rig
 * was doing before. */
static int windowCameraSquare(void) {
    const float side = 240.0f;
    Scene3dCamera cam;
    busyCamera(&cam, side, side);
    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.25f, 0.5f, 15);
    float mx = 0.0f, my = 0.0f;
    scene3dWindowMiddle(&w, &mx, &my);
    scene3dCameraOverSquares(&cam, mx, my, 0.0f, w.size);
    UT_ASSERT(cam.yaw == 0.0f);
    UT_ASSERT(closeTo(cam.pitch, SCENE3D_CAM_TOP_PITCH * 3.14159265f / 180.0f,
                   1e-6f));
    UT_ASSERT(closeTo(cam.eye[0], mx, 1e-5f) && closeTo(cam.eye[2], my, 1e-5f));
    float sx = 0.0f, sy = 0.0f;
    UT_ASSERT(drawnAt(&cam, w.left, w.top, &sx, &sy));
    UT_ASSERT(closeTo(sx, 0.0f, 0.01f) && closeTo(sy, 0.0f, 0.01f));
    UT_ASSERT(drawnAt(&cam, w.left + w.size, w.top + w.size, &sx, &sy));
    UT_ASSERT(closeTo(sx, side, 0.01f) && closeTo(sy, side, 0.01f));
    for (int i = 0; i <= 15; i++) {
        UT_ASSERT(drawnAt(&cam, w.left + (float)i, w.top + 3.0f, &sx, &sy));
        UT_ASSERT(closeTo(sx, 16.0f * (float)i, 0.01f));
        UT_ASSERT(drawnAt(&cam, w.left + 3.0f, w.top + (float)i, &sx, &sy));
        UT_ASSERT(closeTo(sy, 16.0f * (float)i, 0.01f));
    }
    /* North (smaller y) up, east (larger x) right. */
    float nx = 0.0f, ny = 0.0f;
    UT_ASSERT(drawnAt(&cam, mx, my - 1.0f, &nx, &ny));
    UT_ASSERT(closeTo(nx, side * 0.5f, 0.01f) && ny < side * 0.5f);
    UT_ASSERT(drawnAt(&cam, mx + 1.0f, my, &nx, &ny));
    UT_ASSERT(nx > side * 0.5f && closeTo(ny, side * 0.5f, 0.01f));
    return 0;
}

/* A picture wider than it is tall has the window down its height and in the
 * middle across, and one taller than wide across its width. */
static int windowCameraShapes(void) {
    Scene3dCamera cam;
    Scene3dWindow w = scene3dWindowFromOffset(100, 50, 0.0f, 0.0f, 15);
    float mx = 0.0f, my = 0.0f, sx = 0.0f, sy = 0.0f;
    scene3dWindowMiddle(&w, &mx, &my);

    busyCamera(&cam, 900.0f, 600.0f);
    scene3dCameraOverSquares(&cam, mx, my, 0.0f, w.size);
    UT_ASSERT(drawnAt(&cam, w.left, w.top, &sx, &sy));
    UT_ASSERT(closeTo(sx, 150.0f, 0.02f) && closeTo(sy, 0.0f, 0.02f));
    UT_ASSERT(drawnAt(&cam, w.left + w.size, w.top + w.size, &sx, &sy));
    UT_ASSERT(closeTo(sx, 750.0f, 0.02f) && closeTo(sy, 600.0f, 0.02f));

    busyCamera(&cam, 600.0f, 900.0f);
    scene3dCameraOverSquares(&cam, mx, my, 0.0f, w.size);
    UT_ASSERT(drawnAt(&cam, w.left, w.top, &sx, &sy));
    UT_ASSERT(closeTo(sx, 0.0f, 0.02f) && closeTo(sy, 150.0f, 0.02f));
    UT_ASSERT(drawnAt(&cam, w.left + w.size, w.top + w.size, &sx, &sy));
    UT_ASSERT(closeTo(sx, 600.0f, 0.02f) && closeTo(sy, 750.0f, 0.02f));
    return 0;
}

/* A pixel picks, on level ground, the square the classic view draws at that
 * pixel: in a field of 15 squares of 16 pixels, the square the pixel is in,
 * from the first pixel to the last. */
static int windowCameraPick(void) {
    const float side = 240.0f;
    Scene3dCamera cam;
    busyCamera(&cam, side, side);
    Scene3dWindow w = scene3dWindowFromOffset(10, 20, 0.0f, 0.0f, 15);
    float mx = 0.0f, my = 0.0f;
    scene3dWindowMiddle(&w, &mx, &my);
    scene3dCameraOverSquares(&cam, mx, my, 0.0f, w.size);
    int bad = 0;
    for (int p = 0; p < 240; p += 3) {
        int x = -1, y = -1;
        float px = (float)p + 0.5f, py = (float)(239 - p) + 0.5f;
        if (!scene3dCameraPickSurface(&cam, px, py, NULL, NULL, NULL, &x,
                                      &y) ||
            x != 11 + p / 16 || y != 21 + (239 - p) / 16) {
            bad++;
        }
    }
    UT_ASSERT(bad == 0);
    return 0;
}

int run_scene3d_window(void) {
    int failed = 0;
    failed |= windowPlace();
    failed |= windowHas();
    failed |= windowEdges();
    failed |= windowMaskMap();
    failed |= windowLightMap();
    failed |= windowCameraSquare();
    failed |= windowCameraShapes();
    failed |= windowCameraPick();
    return failed;
}
