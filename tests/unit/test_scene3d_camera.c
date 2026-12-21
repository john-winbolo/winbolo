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
 * The 3D view's matrices and camera rig (scene3d_camera.c).
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_ground.h"
#include "view3d_rules.h"
#include "tilenum.h"

#define PI_F 3.14159265359f

static float maxDiff(const float a[16], const float b[16]) {
    float worst = 0.0f;
    int i;
    for (i = 0; i < 16; i++) {
        float d = fabsf(a[i] - b[i]);
        if (d > worst) worst = d;
    }
    return worst;
}

/* An angle into -pi..pi. */
static float wrapPiF(float a) {
    while (a > PI_F) a -= 2.0f * PI_F;
    while (a < -PI_F) a += 2.0f * PI_F;
    return a;
}

int run_scene3d_camera_matrices(void) {
    float id[16], a[16], b[16], c[16], v[4];
    float eye[3] = { 3.0f, 4.0f, 5.0f }, target[3] = { 3.0f, 4.0f, -2.0f };
    float up[3] = { 0.0f, 1.0f, 0.0f };

    scene3dMatIdentity(id);
    UT_ASSERT(id[0] == 1.0f && id[5] == 1.0f && id[10] == 1.0f &&
              id[15] == 1.0f && id[1] == 0.0f && id[12] == 0.0f);

    /* Identity on either side changes nothing, and the product may be
     * written over an operand. */
    scene3dMatModel(a, 7.0f, 2.0f, -3.0f, 0.7f, 1.5f);
    scene3dMatMul(b, a, id);
    UT_ASSERT(maxDiff(a, b) == 0.0f);
    scene3dMatMul(b, id, a);
    UT_ASSERT(maxDiff(a, b) == 0.0f);
    memcpy(b, a, sizeof(b));
    scene3dMatMul(b, b, id);
    UT_ASSERT(maxDiff(a, b) == 0.0f);

    /* Column-major, column vectors: the translation is in 12..14 and a
     * product applies its right-hand matrix first. */
    scene3dMatModel(a, 10.0f, 20.0f, 30.0f, 0.0f, 1.0f);
    UT_ASSERT(a[12] == 10.0f && a[13] == 20.0f && a[14] == 30.0f);
    scene3dMatModel(b, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f);
    scene3dMatMul(c, a, b); /* scale, then move */
    scene3dMatTransform(v, c, 1.0f, 1.0f, 1.0f, 1.0f);
    UT_ASSERT(v[0] == 12.0f && v[1] == 22.0f && v[2] == 32.0f && v[3] == 1.0f);

    /* A model facing north (-Z) turned to a heading of a quarter turn
     * faces east (+X); half a turn, south. */
    scene3dMatModel(a, 0.0f, 0.0f, 0.0f, PI_F * 0.5f, 1.0f);
    scene3dMatTransform(v, a, 0.0f, 0.0f, -1.0f, 0.0f);
    UT_ASSERT(fabsf(v[0] - 1.0f) < 1e-6f && fabsf(v[2]) < 1e-6f);
    scene3dMatModel(a, 0.0f, 0.0f, 0.0f, PI_F, 1.0f);
    scene3dMatTransform(v, a, 0.0f, 0.0f, -1.0f, 0.0f);
    UT_ASSERT(fabsf(v[0]) < 1e-6f && fabsf(v[2] - 1.0f) < 1e-6f);

    /* A matrix times its inverse is the identity, both ways round. */
    scene3dMatModel(a, 7.0f, 2.0f, -3.0f, 0.7f, 1.5f);
    UT_ASSERT(scene3dMatInvert(b, a));
    scene3dMatMul(c, a, b);
    UT_ASSERT(maxDiff(c, id) < 1e-5f);
    scene3dMatMul(c, b, a);
    UT_ASSERT(maxDiff(c, id) < 1e-5f);
    /* In place. */
    memcpy(c, a, sizeof(c));
    UT_ASSERT(scene3dMatInvert(c, c));
    UT_ASSERT(maxDiff(c, b) == 0.0f);
    /* No inverse. */
    memset(c, 0, sizeof(c));
    memcpy(b, id, sizeof(b));
    UT_ASSERT(!scene3dMatInvert(b, c));
    UT_ASSERT(maxDiff(b, id) == 0.0f);

    /* Look-at: the eye goes to the origin, the target straight ahead down
     * -Z, and east is to the right when looking north. */
    scene3dMatLookAt(a, eye, target, up);
    scene3dMatTransform(v, a, eye[0], eye[1], eye[2], 1.0f);
    UT_ASSERT(fabsf(v[0]) < 1e-5f && fabsf(v[1]) < 1e-5f && fabsf(v[2]) < 1e-5f);
    scene3dMatTransform(v, a, target[0], target[1], target[2], 1.0f);
    UT_ASSERT(fabsf(v[0]) < 1e-5f && fabsf(v[1]) < 1e-5f &&
              fabsf(v[2] + 7.0f) < 1e-5f);
    scene3dMatTransform(v, a, 1.0f, 0.0f, 0.0f, 0.0f);
    UT_ASSERT(fabsf(v[0] - 1.0f) < 1e-6f);
    scene3dMatTransform(v, a, 0.0f, 1.0f, 0.0f, 0.0f);
    UT_ASSERT(fabsf(v[1] - 1.0f) < 1e-6f);

    /* Perspective: depth 0 on the near plane and 1 on the far plane, y up,
     * and a point on the edge of the field of view on the edge of clip
     * space. */
    scene3dMatPerspective(a, PI_F * 0.5f, 2.0f, 0.5f, 100.0f);
    scene3dMatTransform(v, a, 0.0f, 0.0f, -0.5f, 1.0f);
    UT_ASSERT(fabsf(v[2] / v[3]) < 1e-6f);
    scene3dMatTransform(v, a, 0.0f, 0.0f, -100.0f, 1.0f);
    UT_ASSERT(fabsf(v[2] / v[3] - 1.0f) < 1e-5f);
    scene3dMatTransform(v, a, 0.0f, 10.0f, -10.0f, 1.0f);
    UT_ASSERT(fabsf(v[1] / v[3] - 1.0f) < 1e-5f);
    scene3dMatTransform(v, a, 20.0f, 0.0f, -10.0f, 1.0f);
    UT_ASSERT(fabsf(v[0] / v[3] - 1.0f) < 1e-5f);
    scene3dMatTransform(v, a, 0.0f, 0.0f, -10.0f, 1.0f);
    UT_ASSERT(v[2] / v[3] > 0.0f && v[2] / v[3] < 1.0f);

    /* A whole camera: view-projection times its stored inverse. */
    {
        Scene3dCamera cam;
        scene3dCameraInit(&cam);
        scene3dCameraSetSlide(&cam, 0.3f);
        scene3dCameraUpdate(&cam, 120.5f, 0.0f, 88.25f, 1.1f, 0.0f);
        scene3dMatMul(c, cam.viewProj, cam.invViewProj);
        UT_ASSERT_MSG(maxDiff(c, id) < 1e-3f, "off by %f",
                      (double)maxDiff(c, id));
    }
    return 0;
}

int run_scene3d_camera_project(void) {
    static const float kSlides[] = { 0.0f, 0.2f, 0.5f, 0.8f, 1.0f };
    static const float kHeadings[] = { 0.0f, 0.9f, PI_F * 0.5f, 2.6f, -1.3f };
    /* Ground points round the tank: under it, ahead-ish and to each side. */
    static const float kOffsets[][2] = { { 0.0f, 0.0f },  { 1.25f, -2.3f },
                                         { -3.3f, 0.75f }, { 2.0f, 3.2f },
                                         { -0.4f, -4.6f } };
    Scene3dCamera cam;
    size_t s, h, o;

    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1280.0f, 800.0f);

    for (s = 0; s < sizeof(kSlides) / sizeof(kSlides[0]); s++) {
        for (h = 0; h < sizeof(kHeadings) / sizeof(kHeadings[0]); h++) {
            scene3dCameraSetSlide(&cam, kSlides[s]);
            scene3dCameraUpdate(&cam, 100.5f, 0.0f, 60.5f, kHeadings[h], 0.0f);
            for (o = 0; o < sizeof(kOffsets) / sizeof(kOffsets[0]); o++) {
                float world[3], hit[3], sx = 0.0f, sy = 0.0f;
                int mx = -1, my = -1;
                world[0] = 100.5f + kOffsets[o][0];
                world[1] = 0.0f;
                world[2] = 60.5f + kOffsets[o][1];
                /* Out to the screen and back down the ray through that
                 * pixel: the same point, and so the same square. */
                if (!scene3dCameraWorldToScreen(&cam, world, &sx, &sy)) {
                    /* Only a point behind a low camera may have no place on
                     * the screen; the tank itself always has one. */
                    UT_ASSERT_MSG(o != 0 && kSlides[s] < 0.5f,
                                  "slide %f heading %f point %d is behind",
                                  (double)kSlides[s], (double)kHeadings[h],
                                  (int)o);
                    continue;
                }
                UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, NULL, hit, &mx,
                                                  &my));
                UT_ASSERT_MSG(fabsf(hit[0] - world[0]) < 0.02f &&
                              fabsf(hit[2] - world[2]) < 0.02f &&
                              fabsf(hit[1]) < 1e-4f,
                              "slide %f heading %f point %d: (%f, %f) not (%f, %f)",
                              (double)kSlides[s], (double)kHeadings[h], (int)o,
                              (double)hit[0], (double)hit[2], (double)world[0],
                              (double)world[2]);
                UT_ASSERT(mx == (int)floorf(world[0]) &&
                          my == (int)floorf(world[2]));
            }
        }
    }

    /* A point behind a chase camera has no place on the screen. */
    {
        float behind[3] = { 100.5f, 0.0f, 90.5f }; /* south, camera faces north */
        float sx, sy;
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, 100.5f, 0.0f, 60.5f, 0.0f, 0.0f);
        UT_ASSERT(!scene3dCameraWorldToScreen(&cam, behind, &sx, &sy));
        /* A pixel in the sky meets no ground. */
        UT_ASSERT(!scene3dCameraPickGround(&cam, 640.0f, 1.0f, NULL, NULL, NULL,
                                           NULL));
    }
    return 0;
}

int run_scene3d_camera_pick(void) {
    static const float kSlides[] = { 0.0f, 0.35f, 0.7f, 1.0f };
    Scene3dCamera cam;
    uint8_t *heights = (uint8_t *)calloc(256, 256);
    size_t s;
    int x, y;

    UT_ASSERT(heights != NULL);
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1024.0f, 768.0f);
    /* No walls left over from a map another test compared. */
    {
        Scene3dGroundSeen *seen = (Scene3dGroundSeen *)malloc(sizeof(*seen));
        UT_ASSERT(seen != NULL);
        scene3dGroundSeenReset(seen);
        free(seen);
        UT_ASSERT(scene3dGroundTops() == NULL);
    }

    /* A wall stops the ray. Looking north from the chase camera at a wall
     * two squares ahead of the tank: the pixel over the middle of its south
     * face, half way up, picks the wall and not the ground beyond it, and
     * so does the pixel over its roof; the ground in front is still the
     * ground. With hills under it the wall stands on its square's height. */
    {
        uint8_t *tops = (uint8_t *)calloc(256, 256);
        float sx, sy, world[3], hit[3];
        int mx = -1, my = -1, pass;
        UT_ASSERT(tops != NULL);
        tops[40 * 256 + 68] = 8;
        for (pass = 0; pass < 2; pass++) {
            const uint8_t *h = pass == 0 ? NULL : heights;
            float base = pass == 0 ? 0.0f : 5.0f * SCENE3D_HEIGHT_STEP;
            memset(heights, pass == 0 ? 0 : 5, 256 * 256);
            scene3dCameraSetSlide(&cam, 0.0f);
            scene3dCameraUpdate(&cam, 40.5f, base, 70.5f, 0.0f, 0.0f);
            world[0] = 40.5f;
            world[1] = base + 0.5f;
            world[2] = 69.0f;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, NULL, NULL, &mx,
                                               &my));
            UT_ASSERT_MSG(mx == 40 && my < 68, "no wall: picked (%d, %d)", mx,
                          my);
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, tops, hit, &mx,
                                               &my));
            UT_ASSERT_MSG(mx == 40 && my == 68, "wall: picked (%d, %d)", mx, my);
            UT_ASSERT(fabsf(hit[1] - (base + 0.5f)) < 0.05f);
            UT_ASSERT(fabsf(hit[2] - 69.0f) < 0.01f);
            world[1] = base + 1.0f;
            world[2] = 68.5f;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, tops, hit, &mx,
                                               &my));
            UT_ASSERT(mx == 40 && my == 68);
            UT_ASSERT(fabsf(hit[1] - (base + 1.0f)) < 0.01f);
            world[1] = base;
            world[2] = 69.5f;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, tops, NULL, &mx,
                                               &my));
            UT_ASSERT(mx == 40 && my == 69);

            /* The view's square pick (scene3dViewPickSquare) leaves the walls
             * out and goes by the ground alone. The square just behind the
             * wall, which the wall hides, is picked through it; the pixel
             * over the foot of the wall's south face picks the wall's own
             * square, where the ray comes down inside it. */
            world[1] = base;
            world[2] = 67.5f;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, tops, NULL, &mx,
                                               &my));
            UT_ASSERT_MSG(mx == 40 && my == 68,
                          "behind the wall is hidden: picked (%d, %d)", mx, my);
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, NULL, hit, &mx,
                                               &my));
            UT_ASSERT_MSG(mx == 40 && my == 67,
                          "through the wall: picked (%d, %d)", mx, my);
            UT_ASSERT(fabsf(hit[1] - base) < 0.01f);
            UT_ASSERT(fabsf(hit[2] - 67.5f) < 0.02f);
            world[1] = base + 0.1f;
            world[2] = 69.0f;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
            UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, h, NULL, hit, &mx,
                                               &my));
            UT_ASSERT_MSG(mx == 40 && my == 68,
                          "foot of the wall: picked (%d, %d)", mx, my);
            UT_ASSERT(fabsf(hit[1] - base) < 0.01f);
        }
        memset(heights, 0, 256 * 256);
        /* Once the ground builder has compared a map, the plain pick stops
         * at that map's walls, and stops again when the map is forgotten. */
        {
            OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
            Scene3dGroundSeen *seen = (Scene3dGroundSeen *)malloc(sizeof(*seen));
            uint8_t *dirty = (uint8_t *)calloc(SCENE3D_CHUNK_COUNT, 1);
            UT_ASSERT(om != NULL && seen != NULL && dirty != NULL);
            memset(om->tile, GRASS, sizeof(om->tile));
            om->tile[40][68] = BUILD_SINGLE;
            scene3dGroundSeenReset(seen);
            scene3dGroundSync(seen, om, dirty);
            UT_ASSERT(scene3dGroundTops() != NULL);
            UT_ASSERT(scene3dGroundTops()[40 * 256 + 68] == 8);
            UT_ASSERT(scene3dGroundTops()[40 * 256 + 69] == 0);
            scene3dCameraSetSlide(&cam, 0.0f);
            scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, 0.0f, 0.0f);
            world[0] = 40.5f;
            world[1] = 0.5f;
            world[2] = 69.0f;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
            UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, NULL, NULL, &mx,
                                              &my));
            UT_ASSERT(mx == 40 && my == 68);
            scene3dGroundSeenReset(seen);
            UT_ASSERT(scene3dGroundTops() == NULL);
            UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, NULL, NULL, &mx,
                                              &my));
            UT_ASSERT(mx == 40 && my < 68);
            free(dirty);
            free(seen);
            free(om);
        }
        UT_ASSERT(scene3dGroundTopOfTile(BUILD_SINGLE) == 8);
        UT_ASSERT(scene3dGroundTopOfTile(HALFBUILDING) > 0 &&
                  scene3dGroundTopOfTile(HALFBUILDING) < 8);
        UT_ASSERT(scene3dGroundTopOfTile(GRASS) == 0);
        free(tops);
    }

    for (s = 0; s < sizeof(kSlides) / sizeof(kSlides[0]); s++) {
        float sx, sy, world[3];
        int mx = -1, my = -1;
        scene3dCameraSetSlide(&cam, kSlides[s]);
        /* A tank in the middle of square (40, 70), facing north east. */
        scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, PI_F * 0.25f, 0.0f);

        /* The pixel the tank is drawn at picks the tank's square. */
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, cam.focus, &sx, &sy));
        UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, NULL, NULL, &mx, &my));
        UT_ASSERT_MSG(mx == 40 && my == 70, "slide %f picked (%d, %d)",
                      (double)kSlides[s], mx, my);

        /* So do pixels over the middles of squares near it: every square of
         * a 5x5 block is picked by its own middle. */
        for (y = 68; y <= 72; y++) {
            for (x = 38; x <= 42; x++) {
                world[0] = (float)x + 0.5f;
                world[1] = 0.0f;
                world[2] = (float)y + 0.5f;
                if (!scene3dCameraWorldToScreen(&cam, world, &sx, &sy)) continue;
                UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, NULL, NULL, &mx,
                                                  &my));
                UT_ASSERT_MSG(mx == x && my == y,
                              "slide %f: (%d, %d) picked (%d, %d)",
                              (double)kSlides[s], x, y, mx, my);
            }
        }
    }

    /* The eye moved and the matrices worked out again, as the view does to
     * keep the chase camera out of a hill: a point still picks itself. */
    {
        static const float up[3] = { 0.0f, 1.0f, 0.0f };
        float sx, sy, world[3], hit[3], origin[3], dir[3];
        int mx = -1, my = -1;
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, PI_F * 0.25f, 0.0f);
        cam.eye[1] += 3.0f;
        scene3dMatLookAt(cam.view, cam.eye, cam.target, up);
        scene3dMatMul(cam.viewProj, cam.proj, cam.view);
        UT_ASSERT(scene3dMatInvert(cam.invViewProj, cam.viewProj));
        for (y = 66; y <= 72; y += 2) {
            for (x = 38; x <= 44; x += 2) {
                world[0] = (float)x + 0.3f;
                world[1] = 0.0f;
                world[2] = (float)y + 0.7f;
                if (!scene3dCameraWorldToScreen(&cam, world, &sx, &sy)) continue;
                UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, NULL, NULL, hit,
                                                   &mx, &my));
                UT_ASSERT_MSG(fabsf(hit[0] - world[0]) < 0.02f &&
                              fabsf(hit[2] - world[2]) < 0.02f &&
                              mx == x && my == y,
                              "lifted eye: (%f, %f) picked (%f, %f)",
                              (double)world[0], (double)world[2],
                              (double)hit[0], (double)hit[2]);
            }
        }
        /* The ray leaves from in front of the moved eye and passes through
         * the point looked at. */
        scene3dCameraRay(&cam, cam.viewW * 0.5f, cam.viewH * 0.5f, origin, dir);
        {
            float to[3], len = 0.0f, dot = 0.0f;
            int k;
            for (k = 0; k < 3; k++) {
                to[k] = cam.target[k] - cam.eye[k];
                len += to[k] * to[k];
                UT_ASSERT(fabsf(origin[k] - cam.eye[k]) < 0.2f);
            }
            len = sqrtf(len);
            for (k = 0; k < 3; k++) dot += dir[k] * to[k] / len;
            UT_ASSERT(dot > 0.9999f);
        }
        memset(heights, 0, 256 * 256);
    }

    /* Straight down, the middle of the view is the tank, whatever its
     * heading. */
    {
        int mx = -1, my = -1;
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, 2.2f, 0.0f);
        UT_ASSERT(scene3dCameraPickGround(&cam, 512.0f, 384.0f, NULL, NULL, &mx,
                                          &my));
        UT_ASSERT(mx == 40 && my == 70);
    }

    /* Off the map is no square. */
    {
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraUpdate(&cam, 0.5f, 0.0f, 0.5f, 0.0f, 0.0f);
        UT_ASSERT(scene3dCameraPickGround(&cam, 512.0f, 384.0f, NULL, NULL, NULL,
                                          NULL));
        UT_ASSERT(!scene3dCameraPickGround(&cam, 100.0f, 384.0f, NULL, NULL,
                                           NULL, NULL));
    }

    /* Over a height field the ray stops at the ground, not at y = 0: on a
     * plateau two world units up, seen from a slant, the flat-plane answer
     * would be squares further on. */
    {
        float hit[3], sx, sy, world[3];
        int mx = -1, my = -1;
        memset(heights, 16, 256 * 256);
        scene3dCameraSetSlide(&cam, 0.3f);
        scene3dCameraUpdate(&cam, 40.5f, 16.0f * SCENE3D_HEIGHT_STEP, 70.5f,
                            0.0f, 0.0f);
        world[0] = 42.5f;
        world[1] = 16.0f * SCENE3D_HEIGHT_STEP;
        world[2] = 66.5f;
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
        UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, heights, hit, &mx, &my));
        UT_ASSERT_MSG(mx == 42 && my == 66, "picked (%d, %d)", mx, my);
        UT_ASSERT(fabsf(hit[1] - 2.0f) < 0.01f);
        UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, NULL, hit, &mx, &my));
        UT_ASSERT(my < 66);

        /* A hill in the way is picked before the low ground behind it. */
        memset(heights, 0, 256 * 256);
        for (x = 30; x < 50; x++) SCENE3D_HEIGHT_AT(heights, x, 64) = 80;
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, 0.0f, 0.0f);
        world[0] = 40.5f;
        world[1] = 0.0f;
        world[2] = 55.5f; /* beyond the ridge on row 64 */
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, world, &sx, &sy));
        UT_ASSERT(scene3dCameraPickGround(&cam, sx, sy, heights, hit, &mx, &my));
        UT_ASSERT_MSG(mx == 40 && my >= 64 && my <= 65 && hit[1] > 0.0f,
                      "picked (%d, %d) at height %f", mx, my, (double)hit[1]);
    }

    /* The smart ping's round trip over the 3D view: a press picks a square
     * (scene3dViewPickSquare), the ping is sent for the middle of it, and
     * the marker is drawn where the middle of that square on the ground
     * projects (scene3dViewProject). Both go through this camera and this
     * ground, so the marker must land back on the square that was pressed:
     * on the slope of a hill facing the camera, from the chase camera to
     * straight down, and with the camera turned by a look round. */
    {
        static const float kPingSlides[] = { 0.0f, 0.5f, 1.0f };
        int pass, checked = 0;
        memset(heights, 0, 256 * 256);
        for (x = 20; x < 61; x++) {
            for (y = 36; y < 65; y++) {
                float d = sqrtf((float)((x - 40) * (x - 40) + (y - 52) * (y - 52)));
                if (d < 12.0f) {
                    SCENE3D_HEIGHT_AT(heights, x, y) =
                        (uint8_t)(24.0f * (1.0f + cosf(3.14159265f * d / 12.0f)));
                }
            }
        }
        for (pass = 0; pass < 4; pass++) {
            float slide = kPingSlides[pass < 3 ? pass : 0];
            scene3dCameraInit(&cam);
            scene3dCameraSetViewport(&cam, 1024.0f, 768.0f);
            scene3dCameraSetSlide(&cam, slide);
            scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, 0.0f, 0.0f);
            if (pass == 3) {
                scene3dCameraLookHold(&cam, true);
                scene3dCameraLookBy(&cam, 0.3f, 0.15f);
                scene3dCameraUpdate(&cam, 40.5f, 0.0f, 70.5f, 0.0f,
                                    1.0f / 60.0f);
            }
            for (x = 34; x <= 46; x++) {
                for (y = 54; y <= 68; y++) {
                    float world[3], sx, sy;
                    int mx = -1, my = -1;
                    uint16_t wx, wy;
                    world[0] = (float)x + 0.5f;
                    world[2] = (float)y + 0.5f;
                    world[1] = scene3dGroundHeightAt(heights, world[0], world[2]);
                    if (!scene3dCameraWorldToScreen(&cam, world, &sx, &sy) ||
                        sx < 0.0f || sy < 0.0f || sx >= 1024.0f || sy >= 768.0f) {
                        continue;
                    }
                    UT_ASSERT(scene3dCameraPickSurface(&cam, sx, sy, heights,
                                                       NULL, NULL, &mx, &my));
                    UT_ASSERT_MSG(mx == x && my == y,
                                  "slide pass %d: (%d, %d) picked (%d, %d)",
                                  pass, x, y, mx, my);
                    /* What the pie sends and the marker reads back. */
                    wx = (uint16_t)(mx * 256 + 128);
                    wy = (uint16_t)(my * 256 + 128);
                    UT_ASSERT(fabsf((float)wx / 256.0f - world[0]) < 1e-4f);
                    UT_ASSERT(fabsf((float)wy / 256.0f - world[2]) < 1e-4f);
                    checked++;
                }
            }
        }
        UT_ASSERT_MSG(checked > 200, "only %d squares were in the pictures",
                      checked);
    }

    free(heights);
    return 0;
}

int run_scene3d_camera_rig(void) {
    Scene3dCamera cam;
    float tank[3] = { 128.5f, 0.0f, 128.5f };
    float p[3], sx, sy, tx, ty;
    float last, lastOver;
    int i;

    /* How much of the heading is followed: all of it in chase, none at the
     * top, and never more as the slide goes up. */
    UT_ASSERT(scene3dCameraFollowWeight(0.0f) == 1.0f);
    UT_ASSERT(scene3dCameraFollowWeight(SCENE3D_CAM_FOLLOW_UNTIL - 0.01f) ==
              1.0f);
    UT_ASSERT(scene3dCameraFollowWeight(SCENE3D_CAM_FOLLOW_UNTIL) == 0.0f);
    UT_ASSERT(scene3dCameraFollowWeight(1.0f) == 0.0f);
    last = 1.0f;
    for (i = 0; i <= 100; i++) {
        float w = scene3dCameraFollowWeight((float)i / 100.0f);
        UT_ASSERT(w <= last && w >= 0.0f);
        last = w;
    }

    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
    scene3dCameraSetSlide(&cam, 7.0f);
    UT_ASSERT(cam.slide == 1.0f);
    scene3dCameraSetSlide(&cam, -2.0f);
    UT_ASSERT(cam.slide == 0.0f);

    /* ---- slide 1: straight down, north up ---- */
    scene3dCameraSetSlide(&cam, 1.0f);
    scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.0f, 0.0f);
    UT_ASSERT(cam.yaw == 0.0f);
    UT_ASSERT(fabsf(cam.eye[0] - tank[0]) < 1e-3f &&
              fabsf(cam.eye[2] - tank[2]) < 1e-3f && cam.eye[1] > 20.0f);
    UT_ASSERT(scene3dCameraWorldToScreen(&cam, tank, &tx, &ty));
    UT_ASSERT(fabsf(tx - 640.0f) < 0.5f && fabsf(ty - 360.0f) < 0.5f);
    /* North is up the screen and east is to the right. */
    p[0] = tank[0];
    p[1] = 0.0f;
    p[2] = tank[2] - 5.0f;
    UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
    UT_ASSERT(fabsf(sx - tx) < 0.5f && sy < ty - 50.0f);
    p[0] = tank[0] + 5.0f;
    p[2] = tank[2];
    UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
    UT_ASSERT(fabsf(sy - ty) < 0.5f && sx > tx + 50.0f);
    /* Most of the 29x29 block the server feeds is in view: 12 squares out
     * on every side at least, and all 14 across the wider way. */
    {
        static const float kOut[6][2] = { { 0.0f, -12.5f }, { 0.0f, 12.5f },
                                          { -14.5f, 0.0f }, { 14.5f, 0.0f },
                                          { -14.5f, -12.5f }, { 14.5f, 12.5f } };
        for (i = 0; i < 6; i++) {
            p[0] = tank[0] + kOut[i][0];
            p[1] = 0.0f;
            p[2] = tank[2] + kOut[i][1];
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
            UT_ASSERT_MSG(sx >= 0.0f && sx <= 1280.0f && sy >= 0.0f &&
                          sy <= 720.0f,
                          "corner %d is off the view at (%f, %f)", i,
                          (double)sx, (double)sy);
        }
        /* And not much more than the block: 20 squares out is off it. */
        p[0] = tank[0];
        p[2] = tank[2] - 20.0f;
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
        UT_ASSERT(sy < 0.0f);
    }
    /* A tall narrow view backs off far enough to keep the same span across
     * its width. */
    scene3dCameraSetViewport(&cam, 600.0f, 1200.0f);
    scene3dCameraRefresh(&cam);
    p[0] = tank[0] + 12.5f;
    p[2] = tank[2];
    UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
    UT_ASSERT(sx <= 600.0f && sx > 500.0f);
    scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);

    /* ---- slide 0: chase ---- */
    scene3dCameraSetSlide(&cam, 0.0f);
    /* Heading east: the camera is behind the tank, to its west, and low. */
    scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], PI_F * 0.5f, 0.0f);
    UT_ASSERT(fabsf(cam.yaw - PI_F * 0.5f) < 1e-6f);
    UT_ASSERT(cam.eye[0] < tank[0] - 2.0f);
    UT_ASSERT(fabsf(cam.eye[2] - tank[2]) < 1e-3f);
    UT_ASSERT(cam.eye[1] > 1.0f && cam.eye[1] < 5.0f);
    /* The tank is in the lower half of the view, in the middle. */
    UT_ASSERT(scene3dCameraWorldToScreen(&cam, tank, &tx, &ty));
    UT_ASSERT(fabsf(tx - 640.0f) < 0.5f && ty > 360.0f && ty < 720.0f);
    /* The ground ahead is in view above it, well out to the edge of the
     * block the server feeds. */
    for (i = 2; i <= 14; i += 4) {
        p[0] = tank[0] + (float)i;
        p[1] = 0.0f;
        p[2] = tank[2];
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
        UT_ASSERT_MSG(fabsf(sx - 640.0f) < 0.5f && sy < ty && sy > 0.0f,
                      "%d squares ahead is at (%f, %f)", i, (double)sx,
                      (double)sy);
    }
    /* South is on the right when facing east. */
    p[0] = tank[0] + 4.0f;
    p[2] = tank[2] + 2.0f;
    UT_ASSERT(scene3dCameraWorldToScreen(&cam, p, &sx, &sy));
    UT_ASSERT(sx > 640.0f + 20.0f);

    /* ---- smoothing ---- */
    /* A turn is followed part of the way in one frame and nearly all of the
     * way in a second, by the short way round. */
    scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 3.0f, 0.0f);
    scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], -3.0f, 1.0f / 60.0f);
    /* From 3.0 to -3.0 the short way is on through pi, so yaw goes up. */
    UT_ASSERT(cam.yaw > 3.0f && cam.yaw < 3.0f + 0.1f);
    for (i = 0; i < 120; i++) {
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], -3.0f,
                            1.0f / 60.0f);
    }
    UT_ASSERT(fabsf(cam.yaw + 3.0f) < 0.01f);
    /* The tank's own turning, a little each frame, is followed at once and
     * leaves nothing to catch up on when it stops. */
    for (i = 1; i <= 30; i++) {
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2],
                            -3.0f + 0.03f * (float)i, 1.0f / 60.0f);
        UT_ASSERT_MSG(fabsf(cam.yaw - (-3.0f + 0.03f * (float)i)) < 0.01f,
                      "turning frame %d: yaw %f", i, (double)cam.yaw);
    }
    /* Held there, it stays there. */
    for (i = 0; i < 30; i++) {
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], -2.1f,
                            1.0f / 60.0f);
        UT_ASSERT(fabsf(cam.yaw + 2.1f) < 0.01f);
    }
    /* A small move is followed smoothly; a big one is a cut. */
    scene3dCameraUpdate(&cam, tank[0] + 1.0f, tank[1], tank[2], -3.0f,
                        1.0f / 60.0f);
    UT_ASSERT(cam.focus[0] > tank[0] && cam.focus[0] < tank[0] + 1.0f);
    scene3dCameraUpdate(&cam, tank[0] + 60.0f, tank[1], tank[2], -3.0f,
                        1.0f / 60.0f);
    UT_ASSERT(cam.focus[0] == tank[0] + 60.0f);

    /* ---- in between ---- */
    /* Going up the slide, the camera only ever climbs and tips further
     * down, and the eye never goes under the ground. */
    {
        float lastPitch = 0.0f, lastHeight = 0.0f;
        for (i = 0; i <= 20; i++) {
            scene3dCameraSetSlide(&cam, (float)i / 20.0f);
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 0.0f);
            UT_ASSERT(cam.pitch > lastPitch && cam.eye[1] > lastHeight);
            UT_ASSERT(cam.nearZ > 0.0f && cam.farZ > cam.distance * 2.0f);
            lastPitch = cam.pitch;
            lastHeight = cam.eye[1];
            /* The tank is always in view. */
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, tank, &tx, &ty));
            UT_ASSERT(tx > 0.0f && tx < 1280.0f && ty > 0.0f && ty < 720.0f);
        }
        UT_ASSERT(fabsf(lastPitch - PI_F * 0.5f) < 1e-5f);
    }
    /* The first half of the slide stays close to the tank, and most of the
     * pull-out to the whole block is in the last third. */
    {
        float top, half, twoThirds;
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraRefresh(&cam);
        top = cam.distance;
        scene3dCameraSetSlide(&cam, 0.5f);
        scene3dCameraRefresh(&cam);
        half = cam.distance;
        scene3dCameraSetSlide(&cam, 2.0f / 3.0f);
        scene3dCameraRefresh(&cam);
        twoThirds = cam.distance;
        UT_ASSERT_MSG(half >= 12.0f && half <= 16.0f, "%f", (double)half);
        UT_ASSERT(top > 40.0f && twoThirds < top * 0.5f);
    }

    /* ---- the tank turning right round ---- */
    /* At every slide, as the heading goes through a whole turn a degree at
     * a time, the camera's yaw moves by no more than the heading did: the
     * picture never jumps, whichever way the tank faces. Past
     * SCENE3D_CAM_FOLLOW_UNTIL it does not move at all. Both placed straight
     * there and eased from frame to frame. */
    {
        static const float kSlide[9] = { 0.0f, 0.3f, 0.55f, 0.59f, 0.6f,
                                         0.7f, 0.8f,  0.9f,  1.0f };
        const float degree = PI_F / 180.0f;
        int s, eased;
        for (s = 0; s < 9; s++) {
            for (eased = 0; eased < 2; eased++) {
                float before, step, most = 0.0f;
                scene3dCameraInit(&cam);
                scene3dCameraSetSlide(&cam, kSlide[s]);
                scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
                before = cam.yaw;
                /* Twice round, and on through south both ways. */
                for (i = 1; i <= 1080; i++) {
                    float heading = (float)(i <= 720 ? i : 1440 - i) * degree;
                    scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2],
                                        heading, eased ? 1.0f / 60.0f : 0.0f);
                    step = fabsf(remainderf(cam.yaw - before, 2.0f * PI_F));
                    if (step > most) most = step;
                    before = cam.yaw;
                }
                UT_ASSERT_MSG(most <= degree * 1.01f,
                              "slide %f eased %d: yaw moved %f degrees for one "
                              "of heading", (double)kSlide[s], eased,
                              (double)(most / degree));
                if (kSlide[s] >= SCENE3D_CAM_FOLLOW_UNTIL) {
                    UT_ASSERT(most == 0.0f && cam.yaw == 0.0f);
                }
            }
        }
        /* Crossing the slide where the following stops, the camera turns to
         * north over a moment and not at once. */
        scene3dCameraInit(&cam);
        scene3dCameraSetSlide(&cam, 0.5f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.5f, 0.0f);
        UT_ASSERT(fabsf(cam.yaw - 2.5f) < 1e-6f);
        scene3dCameraSetSlide(&cam, 0.7f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.5f, 1.0f / 60.0f);
        UT_ASSERT(cam.yaw < 2.5f && cam.yaw > 2.2f);
        for (i = 0; i < 180; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.5f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(fabsf(cam.yaw) < 0.01f);
    }

    /* ---- a look round ---- */
    {
        float restYaw, restPitch, restEye[3];
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 0.0f);
        restYaw = cam.yaw;
        restPitch = cam.pitch;
        memcpy(restEye, cam.eye, sizeof(restEye));

        /* Nothing turns the camera until the look is held. */
        scene3dCameraLookBy(&cam, 0.5f, 0.2f);
        scene3dCameraRefresh(&cam);
        UT_ASSERT(cam.yaw == restYaw && cam.pitch == restPitch);

        /* Held, it turns right and rises by what it is given, at once, and
         * the tank stays in the picture. */
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.5f, 0.2f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f,
                            1.0f / 60.0f);
        UT_ASSERT(fabsf(cam.yaw - (restYaw + 0.5f)) < 1e-5f);
        UT_ASSERT(fabsf(cam.pitch - (restPitch + 0.2f)) < 1e-5f);
        UT_ASSERT(cam.eye[1] > restEye[1]);
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, tank, &tx, &ty));
        UT_ASSERT(tx > 0.0f && tx < 1280.0f && ty > 0.0f && ty < 720.0f);
        /* The tank turning underneath does not turn it. */
        for (i = 0; i < 180; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.4f,
                                1.0f / 60.0f);
            UT_ASSERT(fabsf(cam.yaw - (restYaw + 0.5f)) < 1e-4f);
        }

        /* No lower than the least pitch and no higher than straight down,
         * and a drag back from either end moves it at once. */
        scene3dCameraLookBy(&cam, 0.0f, -10.0f);
        scene3dCameraRefresh(&cam);
        UT_ASSERT(fabsf(cam.pitch - SCENE3D_CAM_LOOK_MIN_PITCH * PI_F / 180.0f) <
                  1e-5f);
        scene3dCameraLookBy(&cam, 0.0f, 0.1f);
        scene3dCameraRefresh(&cam);
        UT_ASSERT(fabsf(cam.pitch -
                        (SCENE3D_CAM_LOOK_MIN_PITCH * PI_F / 180.0f + 0.1f)) <
                  1e-5f);
        scene3dCameraLookBy(&cam, 0.0f, 10.0f);
        scene3dCameraRefresh(&cam);
        UT_ASSERT(fabsf(cam.pitch - PI_F * 0.5f) < 1e-5f);

        /* Let go after more than a whole turn, it goes back the short way
         * and ends exactly where the rig puts it. */
        scene3dCameraLookBy(&cam, 2.0f * PI_F, 0.0f);
        scene3dCameraLookHold(&cam, false);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.4f,
                            1.0f / 60.0f);
        UT_ASSERT(fabsf(remainderf(cam.yaw - 1.4f, 2.0f * PI_F)) < 0.5f);
        UT_ASSERT(cam.pitch < PI_F * 0.5f);
        for (i = 0; i < 240; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.4f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.lookYaw == 0.0f && cam.lookPitch == 0.0f);
        UT_ASSERT(cam.yaw == cam.followYaw && cam.pitch == restPitch);
        UT_ASSERT(fabsf(cam.yaw - 1.4f) < 0.01f);
    }

    /* ---- a thing that stands still ---- */
    /* A pillbox or a base has no heading: the camera looks north whatever
     * it is told, with the thing in the middle of the picture, from higher
     * than it sits behind a tank. */
    {
        float tankPitch;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.0f, 0.0f);
        tankPitch = cam.pitch;
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, tank, &tx, &ty));
        UT_ASSERT(ty > 420.0f);
        cam.item = true;
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.0f, 0.0f);
        UT_ASSERT(cam.yaw == 0.0f && cam.pitch > tankPitch + 0.2f);
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, tank, &tx, &ty));
        UT_ASSERT(fabsf(tx - 640.0f) < 0.5f && fabsf(ty - 360.0f) < 0.5f);
        /* At the top of the slide it is the same picture as a tank's. */
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.0f, 0.0f);
        UT_ASSERT(fabsf(cam.pitch - PI_F * 0.5f) < 1e-5f);
        /* Back on a tank, the framing eases back and does not jump. */
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        cam.item = false;
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 1.0f / 60.0f);
        UT_ASSERT(cam.itemBlend < 1.0f && cam.itemBlend > 0.8f);
    }

    /* Zoom moves the eye along its line of sight and leaves what it looks
     * at where it was. */
    {
        float target[3], along[3], rig, len;
        int c;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        rig = cam.distance;
        memcpy(target, cam.target, sizeof target);
        for (c = 0; c < 3; c++) along[c] = cam.eye[c] - cam.target[c];
        scene3dCameraZoom(&cam, 1.0f);
        UT_ASSERT(cam.distance == rig);
        scene3dCameraZoom(&cam, 6.0f);
        UT_ASSERT(fabsf(cam.distance - rig * 6.0f) < 1e-3f);
        len = 0.0f;
        for (c = 0; c < 3; c++) {
            UT_ASSERT(cam.target[c] == target[c]);
            UT_ASSERT(fabsf(cam.eye[c] - cam.target[c] - along[c] * 6.0f) < 1e-3f);
            len += along[c] * along[c];
        }
        UT_ASSERT(fabsf(sqrtf(len) - rig) < 1e-3f);
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, target, &tx, &ty));
        UT_ASSERT(fabsf(tx - 640.0f) < 0.5f && fabsf(ty - 360.0f) < 0.5f);

        /* Clouds: their sheet is level, a fixed height over the ground
         * looked at. From behind the tank the eye is under it and there are
         * none; straight down it is well above and they are all there; and
         * sliding from one to the other they only ever grow, with no jump,
         * so the eye comes down through them. Overhead it is the other way
         * round: all there behind the tank, none straight down, only ever
         * shrinking, and never both at once. */
        last = 0.0f;
        lastOver = 1.0f;
        for (i = 0; i <= 200; i++) {
            float w, level, over;
            scene3dCameraInit(&cam);
            scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
            scene3dCameraSetSlide(&cam, (float)i / 200.0f);
            scene3dCameraUpdate(&cam, tank[0], 3.0f, tank[2], 0.0f, 0.0f);
            level = scene3dCameraCloudLevel(&cam);
            w = scene3dCameraClouds(&cam);
            over = scene3dCameraCloudsOverhead(&cam);
            UT_ASSERT(over >= 0.0f && over <= 1.0f);
            UT_ASSERT((over > 0.0f) == (cam.eye[1] < level));
            UT_ASSERT(w == 0.0f || over == 0.0f);
            UT_ASSERT(over <= lastOver + 1e-5f);
            UT_ASSERT(lastOver - over < 0.2f);
            if (i == 0) {
                UT_ASSERT(over == 1.0f);
                UT_ASSERT(cam.eye[1] < level - SCENE3D_CAM_CLOUDS_FADE);
            }
            if (i == 200) UT_ASSERT(over == 0.0f);
            lastOver = over;
            UT_ASSERT(fabsf(level - cam.target[1] -
                            SCENE3D_CAM_CLOUDS_HEIGHT) < 1e-4f);
            UT_ASSERT(w >= 0.0f && w <= 1.0f);
            UT_ASSERT((w > 0.0f) == (cam.eye[1] > level));
            UT_ASSERT(w >= last - 1e-5f);
            UT_ASSERT(w - last < 0.2f);
            if (i == 0) UT_ASSERT(w == 0.0f);
            if (i == 200) {
                UT_ASSERT(w == 1.0f);
                UT_ASSERT(cam.eye[1] > level + SCENE3D_CAM_CLOUDS_FADE);
            }
            last = w;
        }
        UT_ASSERT(scene3dCameraCloudSize() == SCENE3D_CAM_CLOUDS_SIZE);
    }

    /* ---- a look kept ---- */
    /* With keep set a look let go stays; a press let go with no drag leaves
     * the camera as it was; and keep cleared sends a kept look back the short
     * way, exactly to the rig. */
    {
        float restYaw;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 0.0f);
        restYaw = cam.yaw;
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookHold(&cam, false);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 1.0f / 60.0f);
        UT_ASSERT(cam.yaw == restYaw && cam.lookYaw == 0.0f);

        scene3dCameraLookKeep(&cam, true);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.7f + 4.0f * PI_F, 0.1f);
        scene3dCameraLookHold(&cam, false);
        for (i = 0; i < 120; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(fabsf(cam.lookYaw - 0.7f) < 1e-4f);
        UT_ASSERT(fabsf(cam.lookPitch - 0.1f) < 1e-4f);
        UT_ASSERT(fabsf(cam.yaw - (restYaw + 0.7f)) < 1e-3f);
        /* A press with no drag while kept changes nothing either. */
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.0f, 0.0f);
        scene3dCameraLookHold(&cam, false);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 1.0f / 60.0f);
        UT_ASSERT(fabsf(cam.lookYaw - 0.7f) < 1e-4f);

        scene3dCameraLookKeep(&cam, false);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 1.0f / 60.0f);
        UT_ASSERT(cam.lookYaw > 0.0f && cam.lookYaw < 0.7f);
        for (i = 0; i < 240; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.lookYaw == 0.0f && cam.lookPitch == 0.0f);
        UT_ASSERT(cam.yaw == cam.followYaw);
    }

    /* ---- a look that stays ---- */
    /* With stay set and keep cleared, as the game's camera on the tank has
     * it, a look let go stays as a turn from the rig's way while the tank
     * turns; stay cleared, it goes back exactly to the rig. */
    {
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 0.0f);
        scene3dCameraLookStay(&cam, true);
        scene3dCameraLookKeep(&cam, false);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.5f, 0.05f);
        scene3dCameraLookHold(&cam, false);
        for (i = 0; i < 120; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2],
                                1.0f + (float)i * 0.01f, 1.0f / 60.0f);
        }
        UT_ASSERT(fabsf(cam.lookYaw - 0.5f) < 1e-5f);
        UT_ASSERT(fabsf(cam.lookPitch - 0.05f) < 1e-5f);
        UT_ASSERT(fabsf(wrapPiF(cam.yaw - cam.followYaw) - 0.5f) < 1e-3f);
        scene3dCameraLookStay(&cam, false);
        for (i = 0; i < 240; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.lookYaw == 0.0f && cam.lookPitch == 0.0f);
        UT_ASSERT(cam.yaw == cam.followYaw);
    }

    /* ---- the tank turning under a look held ---- */
    /* With each way the camera can follow a turn (at once, smoothed and
     * Bubble), the camera faces one way while the look is held and the tank
     * turns right round, the mouse still turns it, and let go in the middle
     * of a turn it is left at that angle and goes round with the tank from
     * there. A press with no drag does not hold it. */
    {
        int mode;
        for (mode = 0; mode < 3; mode++) {
            float aim = 1.0f, faced;
            scene3dCameraInit(&cam);
            scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
            if (mode == 1) scene3dCameraSetTurnTime(&cam, 0.4f);
            if (mode == 2) cam.headingMode = SCENE3D_CAM_HEADING_BUBBLE;
            scene3dCameraLookStay(&cam, true);
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], aim, 0.0f);
            for (i = 0; i < 20; i++) {
                aim += 0.03f;
                scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], aim,
                                    1.0f / 60.0f);
            }

            scene3dCameraLookHold(&cam, true);
            faced = cam.yaw;
            for (i = 0; i < 30; i++) {
                aim += 0.03f;
                scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], aim,
                                    1.0f / 60.0f);
            }
            UT_ASSERT(cam.lookYaw == 0.0f);
            if (mode != 2) UT_ASSERT(fabsf(wrapPiF(cam.yaw - faced)) > 0.5f);

            faced = cam.yaw + 0.5f;
            scene3dCameraLookBy(&cam, 0.5f, 0.05f);
            for (i = 0; i < 240; i++) {
                aim += 0.03f;
                scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], aim,
                                    1.0f / 60.0f);
                UT_ASSERT(fabsf(wrapPiF(cam.yaw - faced)) < 1e-3f);
            }
            scene3dCameraLookBy(&cam, -0.2f, 0.0f);
            faced -= 0.2f;
            aim += 0.03f;
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], aim,
                                1.0f / 60.0f);
            UT_ASSERT(fabsf(wrapPiF(cam.yaw - faced)) < 1e-3f);

            scene3dCameraLookHold(&cam, false);
            for (i = 0; i < 120; i++) {
                scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], aim,
                                    1.0f / 60.0f);
                UT_ASSERT(fabsf(wrapPiF(cam.yaw - faced)) < 1e-3f);
            }
            for (i = 0; i < 240; i++) {
                scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2],
                                    aim + 0.4f, 1.0f / 60.0f);
            }
            UT_ASSERT(fabsf(wrapPiF(cam.yaw - (faced + 0.4f))) < 0.01f);
        }
    }

    /* ---- a look left standing ---- */
    /* With stay set and no new look held, the look the player left is kept
     * exactly while the tank turns, a zoom to the top and back does not
     * wear its tilt away, and straight down hides it but keeps it for when
     * straight down is turned off. */
    {
        const float chase = SCENE3D_CAM_CHASE_PITCH * PI_F / 180.0f;
        const float top = SCENE3D_CAM_TOP_PITCH * PI_F / 180.0f;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 1.0f, 0.0f);
        scene3dCameraLookStay(&cam, true);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.5f, 0.3f);
        scene3dCameraLookHold(&cam, false);
        /* A drag that is not held turns nothing. */
        scene3dCameraLookBy(&cam, 1.0f, 0.2f);
        for (i = 0; i < 120; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2],
                                1.0f + (float)i * 0.01f, 1.0f / 60.0f);
        }
        UT_ASSERT(fabsf(cam.lookYaw - 0.5f) < 1e-5f);
        UT_ASSERT(fabsf(cam.lookPitch - 0.3f) < 1e-5f);
        UT_ASSERT(fabsf(wrapPiF(cam.yaw - cam.followYaw) - 0.5f) < 1e-3f);
        UT_ASSERT(fabsf(cam.pitch - (chase + 0.3f)) < 1e-4f);

        /* Zoomed out to the top the tilt is held at straight down, and
         * zoomed back in it is the player's again. */
        scene3dCameraSetSlide(&cam, 1.0f);
        for (i = 0; i < 60; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.2f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.pitch <= top + 1e-5f);
        UT_ASSERT(fabsf(cam.lookPitch - 0.3f) < 1e-5f);
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.2f,
                            1.0f / 60.0f);
        UT_ASSERT(fabsf(cam.pitch - (chase + 0.3f)) < 1e-4f);

        /* Straight down: north up and straight down exactly, the look kept. */
        scene3dCameraSetTopDown(&cam, true);
        for (i = 0; i < 600; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.2f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.topDownBlend == 1.0f);
        UT_ASSERT(cam.yaw == cam.followYaw);
        UT_ASSERT(fabsf(cam.pitch - top) < 1e-5f);
        UT_ASSERT(fabsf(cam.lookYaw - 0.5f) < 1e-5f);
        UT_ASSERT(fabsf(cam.lookPitch - 0.3f) < 1e-5f);

        /* Straight down off: back to the player's own angle behind the
         * tank. */
        scene3dCameraSetTopDown(&cam, false);
        for (i = 0; i < 600; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 2.2f,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.topDownBlend == 0.0f);
        UT_ASSERT(fabsf(wrapPiF(cam.yaw - cam.followYaw) - 0.5f) < 1e-4f);
        UT_ASSERT(fabsf(cam.pitch - (chase + 0.3f)) < 1e-4f);
    }

    /* ---- a move over the ground ---- */
    /* In the picture's terms whichever way the camera faces: ahead is away
     * from the eye along the ground and across is to the picture's right. */
    {
        float dx, dy, back[3], fwdX, fwdY, len;
        const float yaws[5] = { 0.0f, 0.5f * PI_F, PI_F, -0.5f * PI_F, 2.3f };
        scene3dCameraGroundMove(0.0f, 0.0f, 1.0f, &dx, &dy);
        UT_ASSERT(fabsf(dx) < 1e-6f && fabsf(dy + 1.0f) < 1e-6f);
        scene3dCameraGroundMove(0.0f, 1.0f, 0.0f, &dx, &dy);
        UT_ASSERT(fabsf(dx - 1.0f) < 1e-6f && fabsf(dy) < 1e-6f);
        scene3dCameraGroundMove(0.5f * PI_F, 0.0f, 1.0f, &dx, &dy);
        UT_ASSERT(fabsf(dx - 1.0f) < 1e-6f && fabsf(dy) < 1e-6f);
        for (i = 0; i < 5; i++) {
            scene3dCameraInit(&cam);
            scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
            scene3dCameraSetSlide(&cam, 0.2f);
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], yaws[i], 0.0f);
            /* Ahead is the way from the eye to what it looks at. */
            fwdX = cam.target[0] - cam.eye[0];
            fwdY = cam.target[2] - cam.eye[2];
            len = sqrtf(fwdX * fwdX + fwdY * fwdY);
            scene3dCameraGroundMove(cam.yaw, 0.0f, 3.0f, &dx, &dy);
            UT_ASSERT(fabsf(dx - 3.0f * fwdX / len) < 1e-3f &&
                      fabsf(dy - 3.0f * fwdY / len) < 1e-3f);
            /* Across moves the point looked at to the right in the picture
             * and keeps it level with the middle. */
            scene3dCameraGroundMove(cam.yaw, 2.0f, 0.0f, &dx, &dy);
            back[0] = cam.target[0] + dx;
            back[1] = cam.target[1];
            back[2] = cam.target[2] + dy;
            UT_ASSERT(scene3dCameraWorldToScreen(&cam, back, &tx, &ty));
            UT_ASSERT(tx > 700.0f && fabsf(ty - 360.0f) < 1.0f);
        }
        /* The span grows with the height and with the zoom, so a move keeps
         * its pace across the picture. */
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        last = scene3dCameraGroundSpan(&cam);
        UT_ASSERT(last > 3.0f && last < 15.0f);
        scene3dCameraZoom(&cam, 2.0f);
        UT_ASSERT(fabsf(scene3dCameraGroundSpan(&cam) - 2.0f * last) < 1e-3f);
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        UT_ASSERT(fabsf(scene3dCameraGroundSpan(&cam) -
                        SCENE3D_CAM_TOP_SPAN) < 0.01f);
    }

    /* ---- the zoom's rungs ---- */
    /* Steps go along the rungs and stop at the ends; behind the tank the
     * nearest is held back, and a choice nearer than that is drawn at it
     * and comes back with the slide. */
    {
        float z;
        UT_ASSERT(scene3dCameraZoomRung(0) == 0.5f);
        UT_ASSERT(scene3dCameraZoomRung(SCENE3D_CAM_ZOOM_RUNGS - 1) == 2.0f);
        UT_ASSERT(scene3dCameraZoomAllowed(1.0f, 0.0f) == 1.0f);
        UT_ASSERT(scene3dCameraZoomAllowed(1.0f, 1.0f) == 1.0f);
        /* Off the rungs, the nearest one. */
        UT_ASSERT(scene3dCameraZoomAllowed(0.9f, 1.0f) == 1.0f);
        UT_ASSERT(scene3dCameraZoomAllowed(-3.0f, 1.0f) == 1.0f);
        z = scene3dCameraZoomStep(1.0f, 1, 1.0f);
        UT_ASSERT(fabsf(z - 1.0f / 1.5f) < 1e-5f);
        z = scene3dCameraZoomStep(z, 1, 1.0f);
        UT_ASSERT(fabsf(z - 0.5f) < 1e-5f);
        UT_ASSERT(scene3dCameraZoomStep(z, 1, 1.0f) == z);
        UT_ASSERT(scene3dCameraZoomStep(1.0f, -10, 1.0f) == 2.0f);
        UT_ASSERT(scene3dCameraZoomStep(2.0f, -1, 0.0f) == 2.0f);
        /* Behind the tank. */
        UT_ASSERT(scene3dCameraZoomNearest(0.0f) == SCENE3D_CAM_ZOOM_CHASE_NEAREST);
        UT_ASSERT(scene3dCameraZoomNearest(SCENE3D_CAM_ZOOM_CHASE_UNTIL) == 2.0f);
        UT_ASSERT(fabsf(scene3dCameraZoomAllowed(0.5f, 0.0f) - 1.0f / 1.5f) < 1e-5f);
        UT_ASSERT(scene3dCameraZoomAllowed(0.5f, 0.8f) == 0.5f);
        UT_ASSERT(fabsf(scene3dCameraZoomStep(1.0f / 1.5f, 1, 0.0f) -
                        1.0f / 1.5f) < 1e-5f);
        UT_ASSERT(scene3dCameraZoomStep(0.5f, -1, 0.0f) == 1.0f);
        /* The nearest allowed keeps the chase eye behind the tank and above
         * the ground; the furthest keeps the top-down eye inside the far
         * plane the zoom pushes out. */
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        scene3dCameraZoom(&cam, scene3dCameraZoomAllowed(0.01f, 0.0f));
        UT_ASSERT(cam.eye[2] > tank[2] + 1.0f && cam.eye[1] > 1.0f);
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        scene3dCameraZoom(&cam, scene3dCameraZoomAllowed(100.0f, 1.0f));
        UT_ASSERT(cam.distance < cam.farZ * 0.5f);
    }
    return 0;
}

/* ---- a camera moved off the tank ---- */

#define OFF_DT (1.0f / 60.0f)

/* A camera following a tank at (tx, 0, tz) facing heading, at this slide,
 * settled there, with no shake. */
static void offFollowing(Scene3dCamera *cam, float slide, float heading,
                         float tx, float tz) {
    int i;
    scene3dCameraInit(cam);
    scene3dCameraSetViewport(cam, 1280.0f, 720.0f);
    cam->shakeOff = true;
    scene3dCameraSetSlide(cam, slide);
    scene3dCameraUpdate(cam, tx, 0.0f, tz, heading, 0.0f);
    for (i = 0; i < 30; i++) {
        scene3dCameraUpdate(cam, tx, 0.0f, tz, heading, OFF_DT);
    }
}

/* Takes the camera off the tank as the 3D view does: where it looks now,
 * facing the way the rig faces, with a look round kept. at gives the point
 * and heading the facing the caller hands every update from then on. */
static void offLeave(Scene3dCamera *cam, float at[3], float *heading) {
    scene3dCameraLookedAt(cam, at);
    *heading = cam->followYaw;
    scene3dCameraSetOffTank(cam, true);
    scene3dCameraLookKeep(cam, true);
}

static float offDist(const float a[3], const float b[3]) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static float offAngle(float a, float b) {
    float d = fmodf(a - b + 3.0f * PI_F, 2.0f * PI_F);
    if (d < 0.0f) d += 2.0f * PI_F;
    return fabsf(d - PI_F);
}

/* The point looked at is drawn in the middle of the picture. */
static bool offCentred(const Scene3dCamera *cam, const float at[3]) {
    float sx = 0.0f, sy = 0.0f;
    if (!scene3dCameraWorldToScreen(cam, at, &sx, &sy)) return false;
    return fabsf(sx - 640.0f) < 0.05f && fabsf(sy - 360.0f) < 0.05f;
}

int run_scene3d_camera_off_tank(void) {
    Scene3dCamera cam, ref;
    float at[3], now[3], heading = 0.0f;
    int i;
    const float tx = 120.5f, tz = 90.5f, tankHeading = 2.2f;

    /* ---- following, the camera not off the tank ---- */
    /* Off unless set, and the point looked at is the tank with the rig's
     * look-ahead along the way it faces. */
    {
        const float slides[4] = { 0.0f, 0.3f, 0.7f, 1.0f };
        for (i = 0; i < 4; i++) {
            float ahead = 3.0f * (1.0f - slides[i]);
            offFollowing(&cam, slides[i], tankHeading, tx, tz);
            UT_ASSERT(!cam.offTank && cam.offBlend == 0.0f);
            scene3dCameraLookedAt(&cam, at);
            UT_ASSERT(fabsf(at[0] - (tx + sinf(cam.yaw) * ahead)) < 1e-4f);
            UT_ASSERT(fabsf(at[2] - (tz - cosf(cam.yaw) * ahead)) < 1e-4f);
            UT_ASSERT(at[0] == cam.target[0] && at[2] == cam.target[2]);
            /* North from SCENE3D_CAM_FOLLOW_UNTIL up, the tank's way below. */
            UT_ASSERT(offAngle(cam.yaw, slides[i] < SCENE3D_CAM_FOLLOW_UNTIL
                                            ? tankHeading
                                            : 0.0f) < 1e-3f);
        }
    }

    /* ---- leaving the tank ---- */
    /* Below and above SCENE3D_CAM_FOLLOW_UNTIL, with and without a look
     * round: the point looked at, the facing and the eye are where they were,
     * at the switch and after. */
    {
        const float slides[2] = { 0.3f, 0.8f };
        int s, look;
        for (s = 0; s < 2; s++) {
            for (look = 0; look < 2; look++) {
                float before[3], eye[3], yaw;
                offFollowing(&cam, slides[s], tankHeading, tx, tz);
                if (look) {
                    scene3dCameraLookHold(&cam, true);
                    scene3dCameraLookBy(&cam, 0.5f, 0.1f);
                    scene3dCameraUpdate(&cam, tx, 0.0f, tz, tankHeading, OFF_DT);
                }
                scene3dCameraLookedAt(&cam, before);
                memcpy(eye, cam.eye, sizeof(eye));
                yaw = cam.yaw;
                offLeave(&cam, at, &heading);
                if (look) scene3dCameraLookHold(&cam, false);
                UT_ASSERT(offDist(at, before) == 0.0f);
                for (i = 0; i < 90; i++) {
                    scene3dCameraUpdate(&cam, at[0], 0.0f, at[2], heading,
                                        OFF_DT);
                    scene3dCameraLookedAt(&cam, now);
                    UT_ASSERT(offDist(now, before) < 1e-4f);
                    UT_ASSERT(offAngle(cam.yaw, yaw) < 1e-5f);
                    UT_ASSERT(offDist(cam.eye, eye) < 1e-3f);
                }
                UT_ASSERT(offCentred(&cam, at));
            }
        }
    }

    /* ---- tilt off the tank ---- */
    /* Through the whole slide and back, across SCENE3D_CAM_FOLLOW_UNTIL both
     * ways, with a turn made by a right-drag: the point looked at stays in the
     * middle of the picture and the facing does not change. A following
     * camera given the same turns north and moves its point. */
    {
        float yaw;
        int step;
        offFollowing(&cam, 0.3f, tankHeading, tx, tz);
        offLeave(&cam, at, &heading);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.6f, 0.0f);
        scene3dCameraLookHold(&cam, false);
        scene3dCameraUpdate(&cam, at[0], 0.0f, at[2], heading, OFF_DT);
        yaw = cam.yaw;
        UT_ASSERT(offAngle(yaw, tankHeading + 0.6f) < 1e-4f);
        for (step = 0; step <= 200; step++) {
            /* 0.3 up to 1, down to 0, and up to 0.3 again. */
            float slide = step <= 70    ? 0.3f + 0.01f * (float)step
                          : step <= 170 ? 1.0f - 0.01f * (float)(step - 70)
                                        : 0.01f * (float)(step - 170);
            scene3dCameraSetSlide(&cam, slide);
            scene3dCameraUpdate(&cam, at[0], 0.0f, at[2], heading, OFF_DT);
            scene3dCameraLookedAt(&cam, now);
            UT_ASSERT(offDist(now, at) < 1e-4f);
            UT_ASSERT(offAngle(cam.yaw, yaw) < 1e-5f);
            UT_ASSERT(offCentred(&cam, at));
        }

        offFollowing(&ref, 0.3f, tankHeading, tx, tz);
        scene3dCameraLookedAt(&ref, at);
        for (i = 0; i < 120; i++) {
            scene3dCameraSetSlide(&ref, 0.9f);
            scene3dCameraUpdate(&ref, tx, 0.0f, tz, tankHeading, OFF_DT);
        }
        scene3dCameraLookedAt(&ref, now);
        UT_ASSERT(offDist(now, at) > 1.0f);
        UT_ASSERT(offAngle(ref.yaw, 0.0f) < 1e-2f);
    }

    /* ---- zoom off the tank, into tilt and back ---- */
    /* As the wheel does: rungs out to the furthest, then on up towards
     * straight down a step of slide at a time, then all the way back in.
     * The point looked at stays in the middle and the facing stays. */
    {
        const float tilt = 0.125f;
        float zoom = 1.0f, slide = 0.2f, yaw;
        int n;
        offFollowing(&cam, slide, tankHeading, tx, tz);
        offLeave(&cam, at, &heading);
        scene3dCameraUpdate(&cam, at[0], 0.0f, at[2], heading, OFF_DT);
        yaw = cam.yaw;
        for (n = 0; n < 24; n++) {
            if (n < 12) {
                /* Out. */
                if (scene3dCameraZoomStep(zoom, -1, slide) == zoom) {
                    if (slide < 1.0f) slide += tilt;
                } else {
                    zoom = scene3dCameraZoomStep(zoom, -1, slide);
                }
            } else {
                /* In: down first, then nearer. */
                if (slide > 0.0f) {
                    slide -= tilt;
                } else {
                    zoom = scene3dCameraZoomStep(zoom, 1, slide);
                }
            }
            if (slide < 0.0f) slide = 0.0f;
            if (slide > 1.0f) slide = 1.0f;
            scene3dCameraSetSlide(&cam, slide);
            for (i = 0; i < 4; i++) {
                scene3dCameraUpdate(&cam, at[0], 0.0f, at[2], heading, OFF_DT);
                scene3dCameraZoom(&cam, scene3dCameraZoomAllowed(zoom, slide));
                scene3dCameraLookedAt(&cam, now);
                UT_ASSERT(offDist(now, at) < 1e-4f);
                UT_ASSERT(offAngle(cam.yaw, yaw) < 1e-5f);
                UT_ASSERT(offCentred(&cam, at));
            }
            if (n == 11) UT_ASSERT(slide == 1.0f && zoom == 2.0f);
        }
        UT_ASSERT(slide == 0.0f);
    }

    /* ---- back to the tank ---- */
    /* The way back moves the camera a little each frame, never a jump, and
     * ends exactly as a camera that never left. */
    {
        float last[3], heading0;
        offFollowing(&cam, 0.3f, tankHeading, tx, tz);
        offLeave(&cam, at, &heading);
        heading0 = heading;
        for (i = 0; i < 60; i++) {
            at[0] += 0.2f;
            scene3dCameraUpdate(&cam, at[0], 0.0f, at[2], heading, OFF_DT);
        }
        scene3dCameraSetOffTank(&cam, false);
        scene3dCameraLookKeep(&cam, false);
        UT_ASSERT(cam.offBlend == 1.0f);
        scene3dCameraLookedAt(&cam, last);
        for (i = 0; i < 240; i++) {
            /* The 3D view eases the focus to the tank over 0.45 s, then
               hands the tank itself. */
            float t = (float)(i + 1) * OFF_DT / 0.45f;
            float x = tx, z = tz, h = tankHeading;
            if (t < 1.0f) {
                float e = t * t * (3.0f - 2.0f * t);
                x = at[0] + (tx - at[0]) * e;
                z = at[2] + (tz - at[2]) * e;
                h = heading0;
            }
            scene3dCameraUpdate(&cam, x, 0.0f, z, h, OFF_DT);
            scene3dCameraLookedAt(&cam, now);
            UT_ASSERT(offDist(now, last) < 1.0f);
            memcpy(last, now, sizeof(last));
        }
        UT_ASSERT(!cam.offTank && cam.offBlend == 0.0f);
        offFollowing(&ref, 0.3f, tankHeading, tx, tz);
        UT_ASSERT(offDist(cam.target, ref.target) < 1e-3f);
        UT_ASSERT(offDist(cam.eye, ref.eye) < 1e-3f);
        UT_ASSERT(offAngle(cam.yaw, ref.yaw) < 1e-4f);
    }
    return 0;
}

/* The player's three choices for the camera: straight down kept, the angle
 * at the top of the slide, and a smoothed turn behind the tank. */
int run_scene3d_camera_choices(void) {
    const float tx = 90.5f, tz = 110.5f;
    const float tank[3] = { tx, 0.0f, tz };
    int i;

    /* ---- straight down kept ---- */
    {
        Scene3dCamera cam, ref;
        float lastDist = 0.0f;

        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        cam.shakeOff = true;
        scene3dCameraSetTopDown(&cam, true);
        /* The top angle is not used. */
        scene3dCameraSetTopPitch(&cam, 60.0f);
        /* Straight down and north up at every slide, the tank in the middle,
         * the slide moving the eye further off as it goes up. */
        for (i = 0; i <= 10; i++) {
            scene3dCameraSetSlide(&cam, (float)i / 10.0f);
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, 2.0f, 0.0f);
            UT_ASSERT(cam.yaw == 0.0f);
            UT_ASSERT(fabsf(cam.pitch - PI_F * 0.5f) < 1e-5f);
            UT_ASSERT(offCentred(&cam, tank));
            UT_ASSERT(fabsf(cam.eye[0] - tx) < 1e-3f &&
                      fabsf(cam.eye[2] - tz) < 1e-3f);
            UT_ASSERT(cam.distance >= lastDist);
            lastDist = cam.distance;
        }
        /* The tank turning turns nothing. */
        scene3dCameraSetSlide(&cam, 0.0f);
        for (i = 0; i < 60; i++) {
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, (float)i * 0.1f, OFF_DT);
            UT_ASSERT(cam.yaw == 0.0f);
            UT_ASSERT(fabsf(cam.pitch - PI_F * 0.5f) < 1e-5f);
        }
        /* A zoom keeps it straight down over the tank. */
        scene3dCameraZoom(&cam, 1.5f);
        UT_ASSERT(offCentred(&cam, tank));
        UT_ASSERT(fabsf(cam.eye[0] - tx) < 1e-3f &&
                  fabsf(cam.eye[2] - tz) < 1e-3f);
        /* A look round can still tilt it, and let go it comes back. */
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.3f, -0.5f);
        scene3dCameraUpdate(&cam, tx, 0.0f, tz, 2.0f, OFF_DT);
        UT_ASSERT(cam.pitch < PI_F * 0.5f - 0.4f);
        scene3dCameraLookHold(&cam, false);
        for (i = 0; i < 240; i++) {
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, 2.0f, OFF_DT);
        }
        UT_ASSERT(cam.yaw == 0.0f);
        UT_ASSERT(fabsf(cam.pitch - PI_F * 0.5f) < 1e-5f);

        /* Turned off again, the camera eases back behind the tank and ends
         * where one that never had it stands. */
        scene3dCameraSetTopDown(&cam, false);
        scene3dCameraSetTopPitch(&cam, SCENE3D_CAM_TOP_PITCH);
        scene3dCameraUpdate(&cam, tx, 0.0f, tz, 2.0f, OFF_DT);
        UT_ASSERT(cam.pitch > SCENE3D_CAM_CHASE_PITCH * PI_F / 180.0f + 0.1f);
        for (i = 0; i < 600; i++) {
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, 2.0f, OFF_DT);
        }
        offFollowing(&ref, 0.0f, 2.0f, tx, tz);
        UT_ASSERT(offAngle(cam.yaw, ref.yaw) < 1e-3f);
        UT_ASSERT(fabsf(cam.pitch - ref.pitch) < 1e-4f);
        UT_ASSERT(offDist(cam.eye, ref.eye) < 0.02f);
    }

    /* ---- the angle at the top of the slide ---- */
    {
        Scene3dCamera cam, down;
        float sx, sy, north[3] = { tx, 0.0f, tz - 5.0f };

        offFollowing(&down, 1.0f, 2.0f, tx, tz);
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        cam.shakeOff = true;
        /* Held to what is allowed. */
        scene3dCameraSetTopPitch(&cam, 10.0f);
        UT_ASSERT(cam.topPitch == SCENE3D_CAM_TOP_PITCH_MIN);
        scene3dCameraSetTopPitch(&cam, 200.0f);
        UT_ASSERT(cam.topPitch == SCENE3D_CAM_TOP_PITCH);
        scene3dCameraSetTopPitch(&cam, NAN);
        UT_ASSERT(cam.topPitch == SCENE3D_CAM_TOP_PITCH_MIN);

        scene3dCameraSetTopPitch(&cam, 60.0f);
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraUpdate(&cam, tx, 0.0f, tz, 2.0f, 0.0f);
        /* Tilted, from as far off as straight down is, north still up and
         * the tank still in the middle. */
        UT_ASSERT(fabsf(cam.pitch - 60.0f * PI_F / 180.0f) < 1e-5f);
        UT_ASSERT(cam.yaw == 0.0f);
        UT_ASSERT(fabsf(cam.distance - down.distance) < 1e-4f);
        UT_ASSERT(offCentred(&cam, tank));
        UT_ASSERT(cam.eye[2] > tz + 10.0f && fabsf(cam.eye[0] - tx) < 1e-3f);
        UT_ASSERT(scene3dCameraWorldToScreen(&cam, north, &sx, &sy));
        UT_ASSERT(fabsf(sx - 640.0f) < 0.5f && sy < 360.0f - 20.0f);
        /* The low end of the slide is as it was. */
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraRefresh(&cam);
        UT_ASSERT(fabsf(cam.pitch - SCENE3D_CAM_CHASE_PITCH * PI_F / 180.0f) <
                  1e-5f);
        /* A look round can still bring it to straight down. */
        scene3dCameraSetSlide(&cam, 1.0f);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.0f, 2.0f);
        scene3dCameraRefresh(&cam);
        UT_ASSERT(fabsf(cam.pitch - PI_F * 0.5f) < 1e-5f);
    }

    /* ---- a smoothed turn ---- */
    {
        Scene3dCamera cam, plain, coarse;
        float last, t;

        offFollowing(&cam, 0.0f, 0.0f, tx, tz);
        offFollowing(&plain, 0.0f, 0.0f, tx, tz);
        scene3dCameraSetTurnTime(&cam, 0.5f);
        UT_ASSERT(cam.turnTime == 0.5f);
        /* The first step of a turn is gentler than the unsmoothed one. */
        scene3dCameraUpdate(&cam, tx, 0.0f, tz, 1.0f, OFF_DT);
        scene3dCameraUpdate(&plain, tx, 0.0f, tz, 1.0f, OFF_DT);
        UT_ASSERT(cam.followYaw > 0.0f && cam.followYaw < plain.followYaw * 0.5f);
        /* It never goes back or past, and it gets there. */
        last = cam.followYaw;
        for (i = 0; i < 180; i++) {
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, 1.0f, OFF_DT);
            UT_ASSERT(cam.followYaw >= last - 1e-6f);
            UT_ASSERT(cam.followYaw <= 1.0f + 1e-5f);
            last = cam.followYaw;
        }
        UT_ASSERT(fabsf(cam.followYaw - 1.0f) < 0.005f);
        UT_ASSERT(fabsf(cam.followYawRate) < 0.02f);

        /* Much the same turn at 30 frames a second as at 120. */
        offFollowing(&cam, 0.0f, 0.0f, tx, tz);
        offFollowing(&coarse, 0.0f, 0.0f, tx, tz);
        scene3dCameraSetTurnTime(&cam, 0.5f);
        scene3dCameraSetTurnTime(&coarse, 0.5f);
        for (i = 0; i < 48; i++) {
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, 1.0f, 1.0f / 120.0f);
        }
        for (i = 0; i < 12; i++) {
            scene3dCameraUpdate(&coarse, tx, 0.0f, tz, 1.0f, 1.0f / 30.0f);
        }
        UT_ASSERT(cam.followYaw > 0.3f && cam.followYaw < 0.95f);
        UT_ASSERT(fabsf(cam.followYaw - coarse.followYaw) < 0.02f);

        /* The short way round, through south. */
        offFollowing(&cam, 0.0f, 3.0f, tx, tz);
        scene3dCameraSetTurnTime(&cam, 0.5f);
        for (i = 0; i < 240; i++) {
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, -3.0f, OFF_DT);
            UT_ASSERT(fabsf(cam.followYaw) >= 3.0f - 1e-4f);
        }
        UT_ASSERT(offAngle(cam.followYaw, -3.0f) < 0.005f);

        /* A tank that keeps turning is followed from behind its turn, by
         * more the longer the time. */
        offFollowing(&cam, 0.0f, 0.0f, tx, tz);
        offFollowing(&plain, 0.0f, 0.0f, tx, tz);
        scene3dCameraSetTurnTime(&cam, 0.5f);
        t = 0.0f;
        for (i = 0; i < 90; i++) {
            t += OFF_DT;
            scene3dCameraUpdate(&cam, tx, 0.0f, tz, t, OFF_DT);
            scene3dCameraUpdate(&plain, tx, 0.0f, tz, t, OFF_DT);
        }
        UT_ASSERT(t - cam.followYaw > t - plain.followYaw);
        UT_ASSERT(t - cam.followYaw < 0.6f);

        /* A cut, and smoothing taken off, leave no speed behind. */
        UT_ASSERT(cam.followYawRate > 0.1f);
        scene3dCameraUpdate(&cam, tx + 50.0f, 0.0f, tz, 0.4f, OFF_DT);
        UT_ASSERT(fabsf(cam.followYaw - 0.4f) < 1e-5f &&
                  cam.followYawRate == 0.0f);
        scene3dCameraUpdate(&cam, tx + 50.0f, 0.0f, tz, 1.4f, OFF_DT);
        UT_ASSERT(cam.followYawRate != 0.0f);
        scene3dCameraSetTurnTime(&cam, 0.0f);
        UT_ASSERT(cam.turnTime == 0.0f && cam.followYawRate == 0.0f);
        scene3dCameraSetTurnTime(&cam, 99.0f);
        UT_ASSERT(cam.turnTime == SCENE3D_CAM_TURN_TIME_MAX);
    }
    return 0;
}

/* ---- Camera Heading ---- */

static float degF(float d) { return d * (PI_F / 180.0f); }

/* Drives the tank at (*x, *z) for secs seconds at speed squares a second
 * along heading dir (radians clockwise from north), aiming aim, 60 updates a
 * second. Gives back how many updates popped the bubble. */
static int bubbleDrive(Scene3dCamBubble *b, float *x, float *z, float dir,
                       float speed, float aim, float secs) {
    const float dt = 1.0f / 60.0f;
    int n = (int)(secs * 60.0f + 0.5f), pops = 0, i;
    for (i = 0; i < n; i++) {
        *x += sinf(dir) * speed * dt;
        *z -= cosf(dir) * speed * dt;
        scene3dCameraBubbleStep(b, *x, *z, aim, dt);
        if (b->popped) pops++;
    }
    return pops;
}

int run_scene3d_camera_bubble(void) {
    const float eps = 1e-4f;
    const float r = SCENE3D_CAM_BUBBLE_RADIUS;
    Scene3dCamBubble b;
    Scene3dCamera cam;
    float x, z, yaw, cx, cz;
    int i, pops;

    /* ---- the setter ---- */
    scene3dCameraInit(&cam);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_FOLLOW);
    scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_BUBBLE);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_BUBBLE);
    scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_COUNT);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_FOLLOW);
    scene3dCameraSetHeadingMode(&cam, -1);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_FOLLOW);
    /* Follow Aim: straight behind the aim. */
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
    scene3dCameraUpdate(&cam, 50.0f, 0.0f, 50.0f, degF(17.0f), 0.0f);
    UT_ASSERT(offAngle(cam.yaw, degF(17.0f)) < eps);

    /* ---- inside: nothing moves ---- */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = 50.0f;
    z = 50.0f;
    for (i = 0; i < 360; i++) {
        /* Round a circle well inside, at full road speed, aim all over. */
        float a = degF((float)i * 2.0f);
        x = 50.0f + sinf(a) * (r - 0.6f);
        z = 50.0f - cosf(a) * (r - 0.6f);
        scene3dCameraBubbleStep(&b, x, z, a + 1.0f, 1.0f / 60.0f);
        UT_ASSERT(!b.popped && !b.pushing);
    }
    scene3dCameraBubbleView(&b, &yaw, &cx, &cz);
    UT_ASSERT(offAngle(yaw, 0.0f) < eps);
    UT_ASSERT(fabsf(cx - 50.0f) < eps && fabsf(cz - 50.0f) < eps);
    UT_ASSERT(b.zoom == 1.0f);

    /* ---- a soft push slides it, no pop ---- */
    /* East at 1 square a second, aiming east (90 degrees off the camera). */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    pops = bubbleDrive(&b, &x, &z, degF(90.0f), 1.0f, degF(90.0f), 6.0f);
    UT_ASSERT(pops == 0);
    scene3dCameraBubbleView(&b, &yaw, &cx, &cz);
    UT_ASSERT(offAngle(yaw, 0.0f) < eps);           /* facing held */
    UT_ASSERT(fabsf(cx - (x - r)) < 1e-3f);         /* tank on the edge */
    UT_ASSERT(fabsf(cz - 50.0f) < 1e-3f);
    UT_ASSERT(b.pushing);
    /* Just under the pop speed, and full speed in forest: still no pop. */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    UT_ASSERT(bubbleDrive(&b, &x, &z, degF(90.0f),
                          SCENE3D_CAM_BUBBLE_POP_SPEED - 0.1f, degF(90.0f),
                          6.0f) == 0);
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    UT_ASSERT(bubbleDrive(&b, &x, &z, degF(90.0f), 6.0f * 50.0f / 256.0f,
                          degF(90.0f), 6.0f) == 0);
    /* Straight ahead at full road speed: the camera is behind already, it
       slides. */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    UT_ASSERT(bubbleDrive(&b, &x, &z, 0.0f, 16.0f * 50.0f / 256.0f, 0.0f,
                          6.0f) == 0);
    UT_ASSERT(b.pushing && b.zoom == 1.0f);

    /* ---- a punch pops it and the camera swings behind the tank ---- */
    /* Full speed on grass and on road both pop, once. */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    UT_ASSERT(bubbleDrive(&b, &x, &z, degF(90.0f), 12.0f * 50.0f / 256.0f,
                          degF(90.0f), 4.0f) == 1);
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    {
        const float dt = 1.0f / 60.0f, speed = 16.0f * 50.0f / 256.0f;
        int popAt = -1, ms;
        for (i = 0; i < 240 && popAt < 0; i++) {
            x += speed * dt;
            scene3dCameraBubbleStep(&b, x, z, degF(90.0f), dt);
            if (b.popped) popAt = i;
        }
        UT_ASSERT(popAt > 0);
        /* At the pop: the bubble is on the tank, the camera has not moved
           yet. */
        UT_ASSERT(fabsf(b.cx - x) < eps && fabsf(b.cz - z) < eps);
        scene3dCameraBubbleView(&b, &yaw, NULL, NULL);
        UT_ASSERT(offAngle(yaw, 0.0f) < eps);
        /* Eased out: past three quarters by half time, never back, there
           by the end. Millisecond steps, the tank driving on. */
        {
            float last = 0.0f;
            for (ms = 1; ms <= (int)SCENE3D_CAM_BUBBLE_POP_EASE_MS + 5; ms++) {
                x += speed * 0.001f;
                scene3dCameraBubbleStep(&b, x, z, degF(90.0f), 0.001f);
                UT_ASSERT(!b.popped);
                scene3dCameraBubbleView(&b, &yaw, NULL, NULL);
                UT_ASSERT(yaw >= last - eps);
                last = yaw;
                if (ms == (int)(SCENE3D_CAM_BUBBLE_POP_EASE_MS * 0.5f)) {
                    UT_ASSERT(yaw > degF(90.0f) * 0.75f);
                }
                if (ms == (int)SCENE3D_CAM_BUBBLE_POP_EASE_MS - 20) {
                    UT_ASSERT(yaw < degF(90.0f) - 1e-5f);
                }
            }
            UT_ASSERT(offAngle(yaw, degF(90.0f)) < eps);
        }
        /* Driving on the same way at full speed: no more pops. */
        UT_ASSERT(bubbleDrive(&b, &x, &z, degF(90.0f), speed, degF(90.0f),
                              5.0f) == 0);
        scene3dCameraBubbleView(&b, &yaw, NULL, NULL);
        UT_ASSERT(offAngle(yaw, degF(90.0f)) < eps);
    }

    /* ---- backwards: a soft push zooms out, forward zooms back ---- */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    /* South, toward the camera (which faces north), at 1 square a second. */
    UT_ASSERT(bubbleDrive(&b, &x, &z, PI_F, 1.0f, PI_F, 2.3f) == 0);
    UT_ASSERT(b.zoom == 1.0f); /* not on the edge yet */
    UT_ASSERT(bubbleDrive(&b, &x, &z, PI_F, 1.0f, PI_F, 3.0f) == 0);
    UT_ASSERT(b.zoom > 1.0f + SCENE3D_CAM_BUBBLE_ZOOM_OUT * 0.95f);
    UT_ASSERT(b.zoom <= 1.0f + SCENE3D_CAM_BUBBLE_ZOOM_OUT + eps);
    scene3dCameraBubbleView(&b, &yaw, &cx, &cz);
    UT_ASSERT(offAngle(yaw, 0.0f) < eps);
    UT_ASSERT(fabsf(cz - (z - r)) < 1e-3f);
    /* Stopped: it stays out. */
    bubbleDrive(&b, &x, &z, PI_F, 0.0f, PI_F, 2.0f);
    UT_ASSERT(b.zoom > 1.0f + SCENE3D_CAM_BUBBLE_ZOOM_OUT * 0.95f);
    /* Moving slowly forward again: back in, most of the way in 1 s. */
    bubbleDrive(&b, &x, &z, 0.0f, 0.6f, 0.0f, 1.0f);
    UT_ASSERT(b.zoom < 1.0f + SCENE3D_CAM_BUBBLE_ZOOM_OUT * 0.1f);
    bubbleDrive(&b, &x, &z, 0.0f, 0.6f, 0.0f, 1.0f);
    UT_ASSERT(b.zoom == 1.0f);

    /* ---- backwards punch: pops, a half turn round the tank's side ---- */
    {
        const float speed = 16.0f * 50.0f / 256.0f;
        int side;
        for (side = -1; side <= 1; side += 2) {
            bool sawSide = false;
            scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
            x = 50.0f + 0.5f * (float)side;
            z = 50.0f;
            pops = 0;
            for (i = 0; i < 180; i++) {
                z += speed / 60.0f;
                scene3dCameraBubbleStep(&b, x, z, PI_F, 1.0f / 60.0f);
                if (b.popped) {
                    pops++;
                    UT_ASSERT(fabsf(fabsf(b.turn) - PI_F) < degF(1.0f));
                    UT_ASSERT(b.turn * (float)side > 0.0f);
                }
                scene3dCameraBubbleView(&b, &yaw, NULL, NULL);
                /* Part way round, it is on the tank's side. */
                if (fabsf(yaw) > degF(60.0f) && fabsf(yaw) < degF(120.0f)) {
                    UT_ASSERT(yaw * (float)side > 0.0f);
                    sawSide = true;
                }
            }
            UT_ASSERT(pops == 1);
            UT_ASSERT(sawSide);
            UT_ASSERT(offAngle(yaw, PI_F) < eps);
            UT_ASSERT(b.zoom == 1.0f); /* a pop is no soft push */
        }
    }

    /* ---- a respawn starts it again on the tank ---- */
    scene3dCameraBubbleReset(&b, 50.0f, 50.0f, 0.0f);
    x = z = 50.0f;
    bubbleDrive(&b, &x, &z, PI_F, 1.0f, PI_F, 5.0f); /* zoomed out */
    UT_ASSERT(b.zoom > 1.1f);
    scene3dCameraBubbleStep(&b, 120.0f, 80.0f, degF(45.0f), 1.0f / 60.0f);
    scene3dCameraBubbleView(&b, &yaw, &cx, &cz);
    UT_ASSERT(cx == 120.0f && cz == 80.0f);
    UT_ASSERT(offAngle(yaw, degF(45.0f)) < eps);
    UT_ASSERT(!b.popped && b.zoom == 1.0f && b.easeT == 1.0f);
    /* Not a number: kept as it was. */
    scene3dCameraBubbleStep(&b, NAN, 80.0f, 0.0f, 1.0f / 60.0f);
    UT_ASSERT(b.cx == 120.0f);

    /* ---- in the rig ---- */
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
    scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_BUBBLE);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_BUBBLE);
    scene3dCameraUpdate(&cam, 50.0f, 0.0f, 50.0f, degF(17.0f), 0.0f);
    UT_ASSERT(offAngle(cam.yaw, degF(17.0f)) < eps); /* placed behind aim */
    {
        float d0 = cam.distance, f0x = cam.focus[0], f0z = cam.focus[2];
        /* Inside, turning about: still. */
        for (i = 1; i <= 60; i++) {
            scene3dCameraUpdate(&cam, 50.0f + 0.02f * (float)i, 0.0f, 50.0f,
                                degF(17.0f + 3.0f * (float)i), 1.0f / 60.0f);
        }
        UT_ASSERT(offAngle(cam.yaw, degF(17.0f)) < eps);
        UT_ASSERT(fabsf(cam.focus[0] - f0x) < 1e-3f);
        UT_ASSERT(fabsf(cam.focus[2] - f0z) < 1e-3f);
        /* A soft push toward the camera: the camera is further out. */
        x = 51.2f;
        z = 50.0f;
        for (i = 0; i < 300; i++) {
            x -= sinf(degF(17.0f)) * 1.0f / 60.0f;
            z += cosf(degF(17.0f)) * 1.0f / 60.0f;
            scene3dCameraUpdate(&cam, x, 0.0f, z, degF(197.0f), 1.0f / 60.0f);
        }
        UT_ASSERT(offAngle(cam.yaw, degF(17.0f)) < eps);
        UT_ASSERT(cam.distance > d0 * 1.3f);
        /* Straight down leaves the bubble, and the zoom with it. */
        scene3dCameraSetTopDown(&cam, true);
        scene3dCameraUpdate(&cam, x, 0.0f, z, degF(197.0f), 1.0f / 60.0f);
        UT_ASSERT(!cam.bubble.valid);
        UT_ASSERT(fabsf(cam.distance -
                        scene3dCameraRigDistance(cam.slide, cam.itemBlend,
                                                 cam.viewW, cam.viewH)) <
                  1e-3f);
        scene3dCameraSetTopDown(&cam, false);
        /* A respawn far away: behind the new aim at once. */
        scene3dCameraUpdate(&cam, 150.0f, 0.0f, 150.0f, degF(-60.0f),
                            1.0f / 60.0f);
        UT_ASSERT(offAngle(cam.yaw, degF(-60.0f)) < eps);
        UT_ASSERT(fabsf(cam.focus[0] - 150.0f) < eps);
    }
    return 0;
}

/* The eye's place from the tank in the tank's own frame: squares to the
 * tank's right, ahead of it, and up. The tank faces `heading` radians
 * clockwise from north, with z running south. */
static void rigLocalEye(const Scene3dCamera *cam, const float tank[3],
                        float heading, float local[3]) {
    const float dx = cam->eye[0] - tank[0], dz = cam->eye[2] - tank[2];
    const float c = cosf(heading), s = sinf(heading);
    local[0] = dx * c + dz * s;
    local[1] = cam->eye[1] - tank[1];
    local[2] = dx * s - dz * c;
}

/* The player's rig (Scene3dCamRig): a look round and an offset kept in the
 * tank's own frame, so the camera stays put on the tank whichever way it
 * faces and as it turns; and the eye kept above the ground. */
int run_scene3d_camera_rig_hold(void) {
    const float tank[3] = {60.0f, 0.0f, 70.0f};
    const float headings[] = {0.0f, PI_F * 0.5f, PI_F, -PI_F * 0.75f, 0.6f};
    const int nh = (int)(sizeof headings / sizeof headings[0]);
    float first[3] = {0.0f, 0.0f, 0.0f};
    Scene3dCamera cam;
    int h, i;

    /* ---- the same rig on every heading ---- */
    for (h = 0; h < nh; h++) {
        float local[3];
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraLookStay(&cam, true);
        cam.lookYaw = 0.4f;
        cam.lookPitch = 0.1f;
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], headings[h],
                            0.0f);
        scene3dCameraShift(&cam, 1.0f, -2.0f, 3.0f);
        /* The camera's facing is the tank's plus the look. */
        UT_ASSERT(fabsf(wrapPiF(cam.yaw - headings[h]) - 0.4f) < 1e-4f);
        rigLocalEye(&cam, tank, headings[h], local);
        if (h == 0) {
            memcpy(first, local, sizeof first);
            /* Raised by the 3 up, over a rig that is above the tank. */
            UT_ASSERT(local[1] > 3.0f);
        } else {
            UT_ASSERT(fabsf(local[0] - first[0]) < 1e-3f);
            UT_ASSERT(fabsf(local[1] - first[1]) < 1e-3f);
            UT_ASSERT(fabsf(local[2] - first[2]) < 1e-3f);
        }
    }

    /* ---- the tank turns a quarter turn: the camera swings round ---- */
    {
        float local[3];
        float heading = 0.0f;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetSlide(&cam, 0.0f);
        scene3dCameraLookStay(&cam, true);
        cam.lookYaw = 0.4f;
        cam.lookPitch = 0.1f;
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], heading, 0.0f);
        for (i = 0; i < 30; i++) {
            heading += (PI_F * 0.5f) / 30.0f;
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], heading,
                                1.0f / 60.0f);
        }
        scene3dCameraShift(&cam, 1.0f, -2.0f, 3.0f);
        rigLocalEye(&cam, tank, heading, local);
        UT_ASSERT(fabsf(local[0] - first[0]) < 1e-3f);
        UT_ASSERT(fabsf(local[1] - first[1]) < 1e-3f);
        UT_ASSERT(fabsf(local[2] - first[2]) < 1e-3f);
    }

    /* ---- never under the ground ---- */
    {
        float eyeY, targetY;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], 0.0f, 0.0f);
        scene3dCameraShift(&cam, 0.0f, 0.0f, -50.0f);
        eyeY = cam.eye[1];
        targetY = cam.target[1];
        UT_ASSERT(scene3dCameraKeepAbove(&cam, 0.0f));
        UT_ASSERT(fabsf(cam.eye[1] - SCENE3D_CAM_GROUND_CLEAR) < 1e-4f);
        /* What it looks at rises with it: the angle is the rig's. */
        UT_ASSERT(fabsf((cam.target[1] - targetY) - (cam.eye[1] - eyeY)) <
                  1e-4f);
        /* Above the ground it is left alone. */
        UT_ASSERT(!scene3dCameraKeepAbove(&cam, -5.0f));
    }
    return 0;
}

/* One frame as the view has it (viewMoveCamera): the update, then the
 * player's pan and raise on top. */
static void rigDriveFrame(Scene3dCamera *cam, const float tank[3],
                          float heading, float dt, const float pan[3]) {
    cam->rigSet = pan[0] != 0.0f || pan[1] != 0.0f || pan[2] != 0.0f;
    scene3dCameraUpdate(cam, tank[0], tank[1], tank[2], heading, dt);
    scene3dCameraShift(cam, pan[0], pan[1], pan[2]);
}

/* A camera set up as a player leaves it: a look round left standing and a
 * pan with a raise, settled on a tank at rest. */
static void rigDriveStart(Scene3dCamera *cam, int mode, bool look,
                          const float tank[3], float heading,
                          const float pan[3]) {
    int i;
    scene3dCameraInit(cam);
    scene3dCameraSetViewport(cam, 1280.0f, 720.0f);
    scene3dCameraSetSlide(cam, 0.12f);
    scene3dCameraSetHeadingMode(cam, mode);
    scene3dCameraLookStay(cam, true);
    cam->lookYaw = look ? -0.75f : 0.0f;
    cam->lookPitch = look ? 0.16f : 0.0f;
    for (i = 0; i < 120; i++) {
        rigDriveFrame(cam, tank, heading, i == 0 ? 0.0f : 1.0f / 60.0f, pan);
    }
}

/* The player's rig stays on the tank as it drives off and turns, in both
 * ways of facing (Follow Aim, Bubble): the eye's place
 * and the way it looks, in the tank's own frame, are what they were. With
 * no rig, Bubble is still Bubble. */
int run_scene3d_camera_rig_drive(void) {
    const float pan[3] = {1.5f, -2.0f, 2.5f};
    const int modes[] = {SCENE3D_CAM_HEADING_FOLLOW,
                         SCENE3D_CAM_HEADING_BUBBLE};
    const int nm = (int)(sizeof modes / sizeof modes[0]);
    Scene3dCamera cam;
    int m, i;

    /* Each way of facing, with a look round and the pan, and with the pan
     * alone. */
    for (m = 0; m < nm * 2; m++) {
        const bool look = m < nm;
        float tank[3] = {60.0f, 0.0f, 70.0f};
        float heading = 0.3f;
        float before[3], after[3], lookBefore, lookAfter;
        rigDriveStart(&cam, modes[m % nm], look, tank, heading, pan);
        rigLocalEye(&cam, tank, heading, before);
        lookBefore = wrapPiF(cam.yaw - heading);
        /* The rig is in the tank's frame: the look and the offset are the
         * player's, on the tank's aim. */
        UT_ASSERT_MSG(fabsf(lookBefore - (look ? -0.75f : 0.0f)) < 1e-3f,
                      "case %d look %f", m, (double)lookBefore);
        /* Off it goes: four seconds at three squares a second, turning
         * most of a half turn, then a stop. */
        for (i = 0; i < 240; i++) {
            const float dt = 1.0f / 60.0f;
            heading = wrapPiF(heading + 0.6f * dt);
            tank[0] += sinf(heading) * 3.0f * dt;
            tank[2] -= cosf(heading) * 3.0f * dt;
            rigDriveFrame(&cam, tank, heading, dt, pan);
            if (i >= 30) {
                /* On the way, no more than the follow's small lag. */
                float local[3];
                rigLocalEye(&cam, tank, heading, local);
                UT_ASSERT_MSG(fabsf(local[0] - before[0]) < 0.5f &&
                                  fabsf(local[1] - before[1]) < 0.5f &&
                                  fabsf(local[2] - before[2]) < 0.5f,
                              "case %d frame %d off by %f %f %f", m, i,
                              (double)(local[0] - before[0]),
                              (double)(local[1] - before[1]),
                              (double)(local[2] - before[2]));
            }
        }
        for (i = 0; i < 120; i++) {
            rigDriveFrame(&cam, tank, heading, 1.0f / 60.0f, pan);
        }
        rigLocalEye(&cam, tank, heading, after);
        lookAfter = wrapPiF(cam.yaw - heading);
        UT_ASSERT_MSG(fabsf(after[0] - before[0]) < 1e-3f &&
                          fabsf(after[1] - before[1]) < 1e-3f &&
                          fabsf(after[2] - before[2]) < 1e-3f,
                      "case %d off by %f %f %f", m,
                      (double)(after[0] - before[0]),
                      (double)(after[1] - before[1]),
                      (double)(after[2] - before[2]));
        UT_ASSERT_MSG(fabsf(lookAfter - lookBefore) < 1e-3f,
                      "case %d look %f to %f", m,
                      (double)lookBefore, (double)lookAfter);
    }

    /* ---- no rig: Bubble keeps its own facing through a slow turn ---- */
    {
        const float none[3] = {0.0f, 0.0f, 0.0f};
        const float tank[3] = {60.0f, 0.0f, 70.0f};
        float yaw0;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetSlide(&cam, 0.12f);
        scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_BUBBLE);
        rigDriveFrame(&cam, tank, 0.0f, 0.0f, none);
        yaw0 = cam.yaw;
        for (i = 1; i <= 60; i++) {
            rigDriveFrame(&cam, tank, 0.5f * (float)i / 60.0f, 1.0f / 60.0f,
                          none);
        }
        UT_ASSERT(!cam.rigSet);
        UT_ASSERT(fabsf(wrapPiF(cam.yaw - yaw0)) < 1e-4f);
    }
    return 0;
}

/* What Home and the follow key do to a look round left standing: the game
 * clears stay (scene3dCameraLookStay) and the look eases back to exactly
 * none, after which Bubble places the camera again. And
 * under straight down a look let go that does not stay is shown as it goes
 * back, with no jump. */
int run_scene3d_camera_rig_reset(void) {
    const float tank[3] = {60.0f, 0.0f, 70.0f};
    const float heading = 0.3f;
    const float none[3] = {0.0f, 0.0f, 0.0f};
    Scene3dCamera cam;
    int i;

    /* ---- Bubble: held off by the look, back once it is gone, and then it
     * holds through a slow turn ---- */
    rigDriveStart(&cam, SCENE3D_CAM_HEADING_BUBBLE, true, tank,
                  heading, none);
    UT_ASSERT(!cam.bubble.valid);
    scene3dCameraLookStay(&cam, false);
    for (i = 0; i < 240; i++) {
        rigDriveFrame(&cam, tank, heading, 1.0f / 60.0f, none);
    }
    UT_ASSERT(cam.lookYaw == 0.0f && cam.lookPitch == 0.0f);
    UT_ASSERT(cam.bubble.valid);
    {
        const float yaw0 = cam.yaw;
        for (i = 1; i <= 60; i++) {
            rigDriveFrame(&cam, tank, heading + 0.5f * (float)i / 60.0f,
                          1.0f / 60.0f, none);
        }
        UT_ASSERT(fabsf(wrapPiF(cam.yaw - yaw0)) < 1e-4f);
    }

    /* ---- a pan alone is a rig too, and none is no rig ---- */
    {
        const float pan[3] = {1.0f, 0.0f, 0.5f};
        rigDriveStart(&cam, SCENE3D_CAM_HEADING_BUBBLE, false, tank,
                      heading, pan);
        UT_ASSERT(cam.rigSet && !cam.bubble.valid);
        for (i = 0; i < 60; i++) {
            rigDriveFrame(&cam, tank, heading, 1.0f / 60.0f, none);
        }
        UT_ASSERT(!cam.rigSet && cam.bubble.valid);
    }

    /* ---- straight down: a look let go goes back without a jump ---- */
    {
        float before;
        scene3dCameraInit(&cam);
        scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
        scene3dCameraSetTopDown(&cam, true);
        for (i = 0; i < 600; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], heading,
                                i == 0 ? 0.0f : 1.0f / 60.0f);
        }
        UT_ASSERT(cam.topDownBlend == 1.0f);
        scene3dCameraLookHold(&cam, true);
        scene3dCameraLookBy(&cam, 0.6f, 0.0f);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], heading,
                            1.0f / 60.0f);
        before = wrapPiF(cam.yaw - cam.followYaw);
        UT_ASSERT(fabsf(before - 0.6f) < 1e-3f);
        scene3dCameraLookHold(&cam, false);
        scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], heading,
                            1.0f / 60.0f);
        /* One frame on it is still most of the way round. */
        UT_ASSERT(wrapPiF(cam.yaw - cam.followYaw) > 0.4f);
        for (i = 0; i < 600; i++) {
            scene3dCameraUpdate(&cam, tank[0], tank[1], tank[2], heading,
                                1.0f / 60.0f);
        }
        UT_ASSERT(cam.lookYaw == 0.0f);
        UT_ASSERT(cam.yaw == cam.followYaw);
    }
    return 0;
}

/* One frame of the camera under Manual as the game gives it, with the look
 * kept as the game keeps it (scene3dCameraLookStay) unless stay is false. */
static void manualFrame(Scene3dCamera *cam, float x, float z, float aim,
                        float dt, bool stay) {
    scene3dCameraSetSlide(cam, 0.38f);
    scene3dCameraSetTopDown(cam, false);
    scene3dCameraSetTurnTime(cam, 0.0f);
    scene3dCameraSetHeadingMode(cam, SCENE3D_CAM_HEADING_MANUAL);
    scene3dCameraLookStay(cam, stay);
    cam->rigSet = false;
    scene3dCameraUpdate(cam, x, 0.0f, z, aim, dt);
    scene3dCameraZoom(cam, 2.0f);
}

/* Manual: the camera stays on the tank and faces where the player turns
 * it. The tank turning and driving leaves the facing as it was; a look
 * round turns and tilts it and it stays turned, through a respawn too; and
 * Home (the look let go back and scene3dCameraManualToAim) brings it to
 * behind the aim, after which it again stays put. */
int run_scene3d_camera_manual(void) {
    const float dt = 1.0f / 60.0f;
    Scene3dCamera cam;
    float x = 60.5f, z = 70.5f, aim = degF(40.0f), yaw0, pitch0, turned;
    int i;

    scene3dCameraInit(&cam);
    scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_MANUAL);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_MANUAL);
    scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_COUNT);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_FOLLOW);

    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1920.0f, 1080.0f);
    manualFrame(&cam, x, z, aim, 0.0f, true);
    for (i = 0; i < 30; i++) manualFrame(&cam, x, z, aim, dt, true);
    yaw0 = cam.yaw;
    pitch0 = cam.pitch;
    UT_ASSERT(offAngle(yaw0, aim) < 1e-4f); /* placed behind the aim */
    UT_ASSERT(!scene3dCameraManualOffAim(&cam));

    /* The tank turns and drives off: the facing stays, the camera goes
       with the tank. */
    for (i = 0; i < 240; i++) {
        aim = wrapPiF(aim + 1.2f * dt);
        x += sinf(aim) * 2.5f * dt;
        z -= cosf(aim) * 2.5f * dt;
        manualFrame(&cam, x, z, aim, dt, true);
        UT_ASSERT_MSG(offAngle(cam.yaw, yaw0) < 1e-4f, "drive frame %d", i);
    }
    UT_ASSERT(fabsf(cam.focus[0] - x) < 0.5f && fabsf(cam.focus[2] - z) < 0.5f);
    UT_ASSERT(fabsf(cam.pitch - pitch0) < 1e-4f);
    UT_ASSERT(scene3dCameraManualOffAim(&cam));

    /* A look round turns and tilts it, and it stays so as the tank turns. */
    scene3dCameraLookHold(&cam, true);
    scene3dCameraLookBy(&cam, 0.8f, 0.2f);
    manualFrame(&cam, x, z, aim, dt, true);
    scene3dCameraLookHold(&cam, false);
    turned = cam.yaw;
    UT_ASSERT(offAngle(turned, yaw0 + 0.8f) < 1e-4f);
    UT_ASSERT(cam.pitch > pitch0 + 0.1f);
    for (i = 0; i < 240; i++) {
        aim = wrapPiF(aim - 1.0f * dt);
        manualFrame(&cam, x, z, aim, dt, true);
    }
    UT_ASSERT(offAngle(cam.yaw, turned) < 1e-4f);
    UT_ASSERT(cam.pitch > pitch0 + 0.1f);

    /* A respawn far off: the player's facing is kept. */
    x = 150.5f;
    z = 40.5f;
    manualFrame(&cam, x, z, degF(-100.0f), dt, true);
    aim = degF(-100.0f);
    UT_ASSERT(fabsf(cam.focus[0] - x) < 1e-3f);
    UT_ASSERT(offAngle(cam.yaw, turned) < 1e-4f);

    /* Home: the look goes back and the facing comes round to behind the
       aim, then stays put again. */
    scene3dCameraManualToAim(&cam);
    for (i = 0; i < 240; i++) manualFrame(&cam, x, z, aim, dt, false);
    UT_ASSERT(cam.lookYaw == 0.0f && cam.lookPitch == 0.0f);
    UT_ASSERT(offAngle(cam.yaw, aim) < 1e-4f);
    UT_ASSERT(fabsf(cam.pitch - pitch0) < 1e-4f);
    UT_ASSERT(!scene3dCameraManualOffAim(&cam));
    yaw0 = cam.yaw;
    for (i = 0; i < 120; i++) {
        aim = wrapPiF(aim + 1.5f * dt);
        manualFrame(&cam, x, z, aim, dt, true);
    }
    UT_ASSERT(offAngle(cam.yaw, yaw0) < 1e-4f);
    /* Sent back once, the tank's turns since do not make the facing off the
       aim again: the follow key's next press lets the camera go, as in the
       other modes, and does not turn it back each time the tank turns. */
    UT_ASSERT(!scene3dCameraManualOffAim(&cam));
    /* The player turns the camera again: the facing is theirs and off the
       aim, so the follow key brings it back once more, and with the look
       gone back the tank's turns still do not count. */
    scene3dCameraLookHold(&cam, true);
    scene3dCameraLookBy(&cam, 0.4f, 0.0f);
    manualFrame(&cam, x, z, aim, dt, true);
    scene3dCameraLookHold(&cam, false);
    UT_ASSERT(scene3dCameraManualOffAim(&cam));
    scene3dCameraManualToAim(&cam);
    for (i = 0; i < 240; i++) manualFrame(&cam, x, z, aim, dt, false);
    UT_ASSERT(!scene3dCameraManualOffAim(&cam));
    UT_ASSERT(offAngle(cam.yaw, aim) < 1e-4f);
    for (i = 0; i < 60; i++) {
        aim = wrapPiF(aim + 1.5f * dt);
        manualFrame(&cam, x, z, aim, dt, true);
    }
    UT_ASSERT(!scene3dCameraManualOffAim(&cam));
    /* A new game (scene3dViewReset: the camera not placed, the facing
       forgotten): the facing starts behind the new tank's aim, not where
       the last game left it, and the mode is still Manual. */
    aim = wrapPiF(cam.yaw + 2.0f);
    cam.placed = false;
    scene3dCameraManualForget(&cam);
    UT_ASSERT(cam.headingMode == SCENE3D_CAM_HEADING_MANUAL);
    manualFrame(&cam, 20.5f, 30.5f, aim, dt, true);
    UT_ASSERT(offAngle(cam.yaw, aim) < 1e-4f);
    UT_ASSERT(!scene3dCameraManualOffAim(&cam));
    /* Home does nothing in the other modes. */
    scene3dCameraSetHeadingMode(&cam, SCENE3D_CAM_HEADING_BUBBLE);
    scene3dCameraManualToAim(&cam);
    UT_ASSERT(!cam.manualToAim && !scene3dCameraManualOffAim(&cam));
    return 0;
}

/* One frame under Manual with straight down, the camera off the tank, or
 * neither, as the game gives them. */
static void manualAsideFrame(Scene3dCamera *cam, float x, float z, float aim,
                             float dt, bool topDown, bool offTank,
                             float offFacing) {
    scene3dCameraSetSlide(cam, 0.38f);
    scene3dCameraSetTopDown(cam, topDown);
    scene3dCameraSetTurnTime(cam, 0.0f);
    scene3dCameraSetHeadingMode(cam, SCENE3D_CAM_HEADING_MANUAL);
    scene3dCameraSetOffTank(cam, offTank);
    scene3dCameraLookStay(cam, true);
    cam->rigSet = false;
    scene3dCameraUpdate(cam, x, 0.0f, z, offTank ? offFacing : aim, dt);
    scene3dCameraZoom(cam, 2.0f);
}

/* Manual, coming back from what sets it aside: straight down, and a camera
 * off the tank. The facing eases back to the player's at the rate a look
 * let go eases back (SCENE3D_CAM_LOOK_RETURN_RATE), not in one frame, and
 * is exactly the player's at the end. */
int run_scene3d_camera_manual_ease(void) {
    const float dt = 1.0f / 60.0f;
    const float share = expf(-SCENE3D_CAM_LOOK_RETURN_RATE * dt);
    const float x = 60.5f, z = 70.5f;
    Scene3dCamera cam;
    float aim = degF(40.0f), mine, gap0, gap1;
    int i, round;

    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1920.0f, 1080.0f);
    manualAsideFrame(&cam, x, z, aim, 0.0f, false, false, 0.0f);
    /* The tank turns well away under the player's facing. */
    for (i = 0; i < 90; i++) {
        aim = wrapPiF(aim + 1.5f * dt);
        manualAsideFrame(&cam, x, z, aim, dt, false, false, 0.0f);
    }
    mine = cam.manualYaw;
    UT_ASSERT(offAngle(cam.followYaw, mine) < 1e-4f);

    for (round = 0; round < 2; round++) {
        const bool topDown = round == 0;
        const bool offTank = round == 1;
        const float offFacing = wrapPiF(mine + degF(150.0f));
        /* Set aside long enough for its own facing to take over. */
        for (i = 0; i < 120; i++) {
            manualAsideFrame(&cam, x, z, aim, dt, topDown, offTank, offFacing);
        }
        UT_ASSERT_MSG(cam.manualAside, "round %d", round);
        UT_ASSERT_MSG(offAngle(cam.manualYaw, mine) < 1e-6f, "round %d",
                      round);
        gap0 = wrapPiF(cam.followYaw - mine);
        UT_ASSERT_MSG(fabsf(gap0) > 0.5f, "round %d gap %f", round,
                      (double)gap0);
        /* Back: one frame closes the look's share of the gap, not all
           of it. */
        manualAsideFrame(&cam, x, z, aim, dt, false, false, 0.0f);
        gap1 = wrapPiF(cam.followYaw - mine);
        UT_ASSERT_MSG(fabsf(gap1 - gap0 * share) < 1e-3f,
                      "round %d gap0 %f gap1 %f", round, (double)gap0,
                      (double)gap1);
        /* And exactly the player's facing at the end, which then stays as
           the tank turns. */
        for (i = 0; i < 240; i++) {
            manualAsideFrame(&cam, x, z, aim, dt, false, false, 0.0f);
        }
        UT_ASSERT_MSG(!cam.manualAside, "round %d", round);
        UT_ASSERT_MSG(offAngle(cam.followYaw, mine) < 1e-6f, "round %d",
                      round);
        for (i = 0; i < 60; i++) {
            aim = wrapPiF(aim - 1.0f * dt);
            manualAsideFrame(&cam, x, z, aim, dt, false, false, 0.0f);
        }
        UT_ASSERT_MSG(offAngle(cam.followYaw, mine) < 1e-6f, "round %d",
                      round);
    }
    return 0;
}

/* One frame of the camera as the game gives it (sdl3draw.c scene3dFrame,
 * then scene3d_view.c viewMoveCamera): every setting put again, the aim the
 * hull's heading plus the turret's, the pan's rig flag, the update, the
 * zoom, and the pan's shift. */
static void bubbleGameFrame(Scene3dCamera *cam, float x, float z, float hull,
                            float turret, float dt, float pan) {
    scene3dCameraSetSlide(cam, 0.38f);
    scene3dCameraSetTopDown(cam, false);
    scene3dCameraSetTopPitch(cam, 90.0f);
    scene3dCameraSetTurnTime(cam, 0.0f);
    scene3dCameraSetHeadingMode(cam, SCENE3D_CAM_HEADING_BUBBLE);
    scene3dCameraSetOffTank(cam, false);
    cam->item = false;
    cam->fireFollowed = false;
    cam->rigSet = pan != 0.0f;
    scene3dCameraUpdate(cam, x, 0.0f, z, hull + turret, dt);
    scene3dCameraZoom(cam, 2.0f);
    if (pan != 0.0f) scene3dCameraShift(cam, pan, 0.0f, 0.0f);
}

/* Bubble through the game's whole camera path, at slide 0.38, turn time 0,
 * a look let go stays: a tank turning on the spot, by
 * its hull or by its turret alone (Hull Follows Travel), at uneven frame
 * times, leaves the camera's facing and place as they were. A pan left
 * standing, however small, holds Bubble off and the camera turns with the
 * aim, as the setting's tip says; with the pan gone Bubble is back. */
int run_scene3d_camera_bubble_game(void) {
    static const float dts[] = { 1.0f / 60.0f, 1.0f / 144.0f, 1.0f / 30.0f,
                                 0.0f, 1.0f / 75.0f };
    const int nd = (int)(sizeof dts / sizeof dts[0]);
    const float x = 80.5f, z = 90.5f;
    Scene3dCamera cam;
    float hull = degF(30.0f), turret = 0.0f, yaw0, f0x, f0z;
    int i;

    UT_ASSERT(scene3dCameraFollowWeight(0.38f) > 0.0f);
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1920.0f, 1080.0f);
    scene3dCameraLookStay(&cam, true);
    bubbleGameFrame(&cam, x, z, hull, turret, 0.0f, 0.0f);
    for (i = 0; i < 30; i++) {
        bubbleGameFrame(&cam, x, z, hull, turret, 1.0f / 60.0f, 0.0f);
    }
    UT_ASSERT(cam.bubble.valid);
    yaw0 = cam.yaw;
    f0x = cam.focus[0];
    f0z = cam.focus[2];
    UT_ASSERT(offAngle(yaw0, hull) < 1e-4f);

    /* The hull turns on the spot, more than a whole turn. */
    for (i = 0; i < 600; i++) {
        const float dt = dts[i % nd];
        hull = wrapPiF(hull + 2.0f * dt);
        bubbleGameFrame(&cam, x, z, hull, turret, dt, 0.0f);
        UT_ASSERT_MSG(cam.bubble.valid, "hull frame %d", i);
        UT_ASSERT_MSG(offAngle(cam.yaw, yaw0) < 1e-4f,
                      "hull frame %d yaw moved %f", i,
                      (double)offAngle(cam.yaw, yaw0));
    }
    /* The turret alone, the hull still. */
    for (i = 0; i < 300; i++) {
        const float dt = dts[i % nd];
        turret = wrapPiF(turret - 1.5f * dt);
        bubbleGameFrame(&cam, x, z, hull, turret, dt, 0.0f);
        UT_ASSERT_MSG(offAngle(cam.yaw, yaw0) < 1e-4f,
                      "turret frame %d yaw moved %f", i,
                      (double)offAngle(cam.yaw, yaw0));
    }
    UT_ASSERT(fabsf(cam.focus[0] - f0x) < 1e-3f);
    UT_ASSERT(fabsf(cam.focus[2] - f0z) < 1e-3f);
    UT_ASSERT(!cam.bubble.pushing && !cam.bubble.popped);

    /* A pan of a few hundredths of a square, as one pixel of a middle
       button press makes: the camera turns with the aim. */
    for (i = 0; i < 120; i++) {
        hull = wrapPiF(hull + 2.0f / 60.0f);
        bubbleGameFrame(&cam, x, z, hull, turret, 1.0f / 60.0f, 0.03f);
    }
    UT_ASSERT(!cam.bubble.valid);
    UT_ASSERT(offAngle(cam.yaw, hull + turret) < 1e-3f);
    /* The pan gone: Bubble again, and still through a turn. */
    bubbleGameFrame(&cam, x, z, hull, turret, 1.0f / 60.0f, 0.0f);
    UT_ASSERT(cam.bubble.valid);
    yaw0 = cam.yaw;
    for (i = 0; i < 120; i++) {
        hull = wrapPiF(hull + 2.0f / 60.0f);
        bubbleGameFrame(&cam, x, z, hull, turret, 1.0f / 60.0f, 0.0f);
    }
    UT_ASSERT(offAngle(cam.yaw, yaw0) < 1e-4f);
    return 0;
}

/* A press of the mouse wheel (a middle button press) pans only once it has
 * become a drag (view3dPanDragMoves). A press with a few pixels' tremble in
 * it moves nothing, so it leaves no rig standing and does not hold Bubble
 * off: the camera keeps its facing as the tank turns under it. */
int run_view3d_wheel_press_pan(void) {
    const float thr = 6.0f; /* ImGui's io.MouseDragThreshold default */
    const float x = 80.5f, z = 90.5f;
    Scene3dCamera cam;
    float hull = degF(30.0f), yaw0, pan = 0.0f;
    int i;

    /* No move, or an item view: nothing, dragged or not. */
    UT_ASSERT(!view3dPanDragMoves(false, 0.0f, 0.0f, 100.0f, thr));
    UT_ASSERT(!view3dPanDragMoves(true, 3.0f, 0.0f, 100.0f, thr));
    /* A press with the hand's tremble in it: under the threshold. */
    UT_ASSERT(!view3dPanDragMoves(false, 1.0f, 0.0f, 1.0f, thr));
    UT_ASSERT(!view3dPanDragMoves(false, 0.0f, -2.0f, 5.0f * 5.0f, thr));
    /* A real drag: at or past the threshold, and still a drag when the
       pointer comes back towards where the press began. */
    UT_ASSERT(view3dPanDragMoves(false, 1.0f, 0.0f, thr * thr, thr));
    UT_ASSERT(view3dPanDragMoves(false, -1.0f, 1.0f, 40.0f * 40.0f, thr));

    /* Through the camera: a wheel press whose pointer slips a pixel a
       frame for a few frames, as the game would feed it. */
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1920.0f, 1080.0f);
    scene3dCameraLookStay(&cam, true);
    bubbleGameFrame(&cam, x, z, hull, 0.0f, 0.0f, 0.0f);
    for (i = 0; i < 30; i++) {
        bubbleGameFrame(&cam, x, z, hull, 0.0f, 1.0f / 60.0f, 0.0f);
    }
    UT_ASSERT(cam.bubble.valid);
    yaw0 = cam.yaw;
    for (i = 0; i < 120; i++) {
        const float slip = (float)(i % 5) * 0.5f; /* pixels from the press */
        hull = wrapPiF(hull + 2.0f / 60.0f);
        if (view3dPanDragMoves(false, 0.5f, 0.0f, slip * slip, thr)) {
            pan += 0.01f;
        }
        bubbleGameFrame(&cam, x, z, hull, 0.0f, 1.0f / 60.0f, pan);
        UT_ASSERT_MSG(cam.bubble.valid, "frame %d", i);
        UT_ASSERT_MSG(offAngle(cam.yaw, yaw0) < 1e-4f, "frame %d", i);
    }
    UT_ASSERT(pan == 0.0f);
    return 0;
}

/* In a game whose server withholds the overview the 3D view is always in
 * the classic window, with its HUD, whatever layout was asked for
 * (view3dLayoutIsClassic); elsewhere the layout asked for, and never the
 * classic window on a tablet or with the view down. */
int run_view3d_layout_classic(void) {
    /* Overview offered: the layout asked for. */
    UT_ASSERT(view3dLayoutIsClassic(true, true, false, false));
    UT_ASSERT(!view3dLayoutIsClassic(true, false, false, false));
    /* Overview withheld: the classic window, even when the full screen
       layout was asked for (the full screen key, the View menu, a layout
       carried in). */
    UT_ASSERT(view3dLayoutIsClassic(true, false, true, false));
    UT_ASSERT(view3dLayoutIsClassic(true, true, true, false));
    /* The view down, or a tablet layout: never. */
    UT_ASSERT(!view3dLayoutIsClassic(false, true, true, false));
    UT_ASSERT(!view3dLayoutIsClassic(true, true, true, true));
    UT_ASSERT(!view3dLayoutIsClassic(true, false, true, true));
    return 0;
}

/* A picture kept to the classic view's fifteen squares has no clouds. The
 * camera alone would draw them at full strength there, with the eye less
 * than half as far above their sheet as the sheet is above the ground, so
 * each cloud would lie over several of the fifteen squares. Elsewhere the
 * clouds are kept, and go as the picture becomes a 2D view's from straight
 * down (scene3dCameraCloudsShare). */
int run_scene3d_camera_clouds_window(void) {
    Scene3dCamera cam;
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 720.0f, 720.0f);
    scene3dCameraOverSquares(&cam, 100.5f, 100.5f, 0.0f, 15.0f);
    float level = scene3dCameraCloudLevel(&cam);
    UT_ASSERT(scene3dCameraClouds(&cam) == 1.0f);
    UT_ASSERT(cam.eye[1] > level);
    UT_ASSERT(cam.eye[1] - level < 0.5f * SCENE3D_CAM_CLOUDS_HEIGHT);

    UT_ASSERT(scene3dCameraCloudsShare(0.0f, true) == 0.0f);
    UT_ASSERT(scene3dCameraCloudsShare(0.5f, true) == 0.0f);
    UT_ASSERT(scene3dCameraCloudsShare(1.0f, true) == 0.0f);
    /* Not kept to a window: all of them, less as the picture goes to
       straight down, and none there. */
    UT_ASSERT(scene3dCameraCloudsShare(0.0f, false) == 1.0f);
    UT_ASSERT(fabsf(scene3dCameraCloudsShare(0.25f, false) - 0.75f) < 1e-6f);
    UT_ASSERT(scene3dCameraCloudsShare(1.0f, false) == 0.0f);
    UT_ASSERT(scene3dCameraCloudsShare(2.0f, false) == 0.0f);
    UT_ASSERT(scene3dCameraCloudsShare(-1.0f, false) == 1.0f);
    return 0;
}
