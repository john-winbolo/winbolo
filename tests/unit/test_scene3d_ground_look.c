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
 *Name:          Scene3D ground look tests
 *Filename:      test_scene3d_ground_look.c
 *Purpose:
 *  The light a blast throws on the ground round it: which
 *  qualities have it, what gives light, how the lights of a
 *  frame are picked and capped, and that it fades with the
 *  blast and stands still with the world. And track marks
 *  that last: how long on each kind of ground, how many are
 *  kept, the oldest fading first, and that they stand still
 *  with the world. And the wet band along a shore: which
 *  looks and qualities draw one, what a skin's keys do to
 *  it, and which of the ground is built for it.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_types.h"

/* A map of grass, every square live and in sight. */
static OverviewMap *lookGrass(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    return om;
}

static float lookBright(const Scene3dBlastLight *l) {
    float b = l->rgb[0] > l->rgb[1] ? l->rgb[0] : l->rgb[1];
    return l->rgb[2] > b ? l->rgb[2] : b;
}

/* An explosion on square (mx, my) at stage `stage` of the game's eight. */
static void lookBang(struct screenBulletsObj *bang, int mx, int my,
                     int stage) {
    memset(bang, 0, sizeof(*bang));
    bang->mx = (BYTE)mx;
    bang->my = (BYTE)my;
    bang->wx = 128;
    bang->wy = 128;
    bang->px = 8;
    bang->py = 8;
    bang->frame = (BYTE)(SHELL_EXPLOSION8 + stage);
}

/* Which qualities a blast lights the ground at, and how many lights each
 * draws. */
int run_scene3d_blast_light_levels(void) {
    UT_ASSERT(scene3dBlastLightLevel(SCENE3D_QUALITY_LOW) ==
              SCENE3D_BLAST_LIGHT_NONE);
    UT_ASSERT(scene3dBlastLightLevel(SCENE3D_QUALITY_MEDIUM) ==
              SCENE3D_BLAST_LIGHT_NONE);
    UT_ASSERT(scene3dBlastLightLevel(SCENE3D_QUALITY_DEFAULT) ==
              SCENE3D_BLAST_LIGHT_NONE);
    UT_ASSERT(scene3dBlastLightLevel(SCENE3D_QUALITY_HIGH) ==
              SCENE3D_BLAST_LIGHT_PLAIN);
    UT_ASSERT(scene3dBlastLightLevel(SCENE3D_QUALITY_ULTRA) ==
              SCENE3D_BLAST_LIGHT_FULL);
    UT_ASSERT(scene3dBlastLightsMost(SCENE3D_BLAST_LIGHT_NONE) == 0);
    UT_ASSERT(scene3dBlastLightsMost(SCENE3D_BLAST_LIGHT_PLAIN) ==
              SCENE3D_BLAST_LIGHTS_PLAIN);
    UT_ASSERT(scene3dBlastLightsMost(SCENE3D_BLAST_LIGHT_FULL) ==
              SCENE3D_BLAST_LIGHTS_FULL);
    /* A small fixed number, the plain form's the smaller. */
    UT_ASSERT(SCENE3D_BLAST_LIGHTS_PLAIN > 0 &&
              SCENE3D_BLAST_LIGHTS_PLAIN < SCENE3D_BLAST_LIGHTS_FULL &&
              SCENE3D_BLAST_LIGHTS_FULL <= 8);
    return 0;
}

/* The lights of a frame: the brightest and nearest, no more than the cap,
 * none whose reach is outside the picture. */
int run_scene3d_blast_light_pick(void) {
    Scene3dBlastLight all[SCENE3D_BLAST_LIGHTS_MAX];
    int picked[SCENE3D_BLAST_LIGHTS_MAX];
    const float eye[3] = { 100.0f, 6.0f, 100.0f };
    /* A picture whose west side is the line x = 90: inside is east of it. */
    float planes[6][4];
    int i, n;

    memset(all, 0, sizeof(all));
    memset(planes, 0, sizeof(planes));
    for (i = 0; i < 6; i++) planes[i][3] = 1000.0f;
    planes[0][0] = 1.0f;
    planes[0][3] = -90.0f;

    /* Twelve alike in a row east from the eye: the nearest kept, in order
       of distance, and no more than the cap. */
    for (i = 0; i < 12; i++) {
        all[i].pos[0] = 100.0f + (float)(11 - i) * 3.0f;
        all[i].pos[2] = 100.0f;
        all[i].reach = 2.5f;
        all[i].rgb[0] = 2.0f;
        all[i].rgb[1] = 1.2f;
        all[i].rgb[2] = 0.5f;
    }
    n = scene3dBlastLightsPick(all, 12, eye, planes, SCENE3D_BLAST_LIGHTS_PLAIN,
                               picked);
    UT_ASSERT(n == SCENE3D_BLAST_LIGHTS_PLAIN);
    for (i = 0; i < n; i++) {
        UT_ASSERT_MSG(picked[i] == 11 - i, "pick %d is %d", i, picked[i]);
    }
    n = scene3dBlastLightsPick(all, 12, eye, planes, SCENE3D_BLAST_LIGHTS_FULL,
                               picked);
    UT_ASSERT(n == SCENE3D_BLAST_LIGHTS_FULL);
    /* Fewer than the cap: all of them, and no more. */
    n = scene3dBlastLightsPick(all, 3, eye, planes, SCENE3D_BLAST_LIGHTS_FULL,
                               picked);
    UT_ASSERT(n == 3);
    /* None wanted, none given. */
    UT_ASSERT(scene3dBlastLightsPick(all, 12, eye, planes, 0, picked) == 0);
    UT_ASSERT(scene3dBlastLightsPick(all, 0, eye, planes, 4, picked) == 0);

    /* Of two at one distance the brighter comes first. */
    all[0].pos[0] = 104.0f;
    all[1].pos[0] = 96.0f;
    all[1].rgb[0] = 2.6f;
    n = scene3dBlastLightsPick(all, 2, eye, planes, 1, picked);
    UT_ASSERT(n == 1 && picked[0] == 1);
    /* A dim one close by comes before a bright one far off. */
    all[0].pos[0] = 101.0f;
    all[0].rgb[0] = 0.6f;
    all[0].rgb[1] = all[0].rgb[2] = 0.3f;
    all[1].pos[0] = 160.0f;
    n = scene3dBlastLightsPick(all, 2, eye, planes, 1, picked);
    UT_ASSERT(n == 1 && picked[0] == 0);

    /* One whose reach is wholly outside the picture is left out, however
       bright; one whose reach comes into it is kept. */
    all[0].pos[0] = 80.0f;
    all[0].rgb[0] = 9.0f;
    all[1].pos[0] = 88.0f;
    all[1].reach = 2.5f;
    n = scene3dBlastLightsPick(all, 2, eye, planes, 4, picked);
    UT_ASSERT_MSG(n == 1 && picked[0] == 1, "%d picked, first %d", n,
                  n > 0 ? picked[0] : -1);
    /* With no picture to be outside of, both. */
    n = scene3dBlastLightsPick(all, 2, eye, NULL, 4, picked);
    UT_ASSERT(n == 2);
    /* A light that gives none is never picked. */
    all[1].rgb[0] = all[1].rgb[1] = all[1].rgb[2] = 0.0f;
    n = scene3dBlastLightsPick(all, 2, eye, NULL, 4, picked);
    UT_ASSERT(n == 1 && picked[0] == 0);
    return 0;
}

/* An explosion lights the ground at high and ultra quality and at no other,
 * its light is where the blast is and reaches a couple of squares, it
 * fades as the blast does and is gone with it, and with the world standing
 * still it is the same light frame after frame. */
int run_scene3d_blast_light_fades(void) {
    static const uint32_t kQuality[] = { SCENE3D_QUALITY_LOW,
                                         SCENE3D_QUALITY_MEDIUM,
                                         SCENE3D_QUALITY_HIGH,
                                         SCENE3D_QUALITY_ULTRA };
    OverviewMap *om = lookGrass();
    static Scene3dPlacement out[512];
    Scene3dBlastLight lights[SCENE3D_BLAST_LIGHTS_MAX];
    Scene3dBlastLight held[SCENE3D_BLAST_LIGHTS_MAX];
    struct screenBulletsObj bang;
    screenBullets bullets;
    screenTanks tanks;
    size_t q;
    int stage, n, i;

    UT_ASSERT(om != NULL);
    memset(&tanks, 0, sizeof(tanks));
    for (q = 0; q < sizeof kQuality / sizeof kQuality[0]; q++) {
        bool lit = kQuality[q] == SCENE3D_QUALITY_HIGH ||
                   kQuality[q] == SCENE3D_QUALITY_ULTRA;
        float last = 1000.0f;
        scene3dEntitiesReset();
        scene3dEntitiesSetEffects(true);
        scene3dEntitiesSetWallClock(false);
        scene3dEntitiesSetQuality(kQuality[q]);
        scene3dEntitiesBuild(out, 512, &tanks, NULL, NULL, om, NULL);
        UT_ASSERT(scene3dEntitiesLightsIn(NULL, lights,
                                          SCENE3D_BLAST_LIGHTS_MAX) == 0);
        /* The game lists the explosion stage by stage, its first the
           highest frame. */
        for (stage = 0; stage < 8; stage++) {
            float bright = 0.0f;
            lookBang(&bang, 100, 100, 7 - stage);
            bullets = &bang;
            scene3dEntitiesAdvance(0.05f);
            scene3dEntitiesBuild(out, 512, &tanks, NULL, &bullets, om, NULL);
            n = scene3dEntitiesLightsIn(NULL, lights, SCENE3D_BLAST_LIGHTS_MAX);
            if (!lit) {
                UT_ASSERT_MSG(n == 0, "quality %u stage %d: %d lights",
                              (unsigned)kQuality[q], stage, n);
                continue;
            }
            UT_ASSERT_MSG(n >= 1, "quality %u stage %d: no light",
                          (unsigned)kQuality[q], stage);
            for (i = 0; i < n; i++) {
                /* Where the blast is, reaching a couple of squares. */
                UT_ASSERT(fabsf(lights[i].pos[0] - 100.5f) < 0.75f);
                UT_ASSERT(fabsf(lights[i].pos[2] - 100.5f) < 0.75f);
                UT_ASSERT(lights[i].reach > 0.5f && lights[i].reach <= 6.0f);
                if (lookBright(&lights[i]) > bright) {
                    bright = lookBright(&lights[i]);
                }
            }
            if (kQuality[q] == SCENE3D_QUALITY_HIGH) {
                /* The plain form: one light to a blast, no walls looked
                   for, and dimmer stage by stage. */
                UT_ASSERT_MSG(n == 1, "stage %d: %d lights", stage, n);
                UT_ASSERT(lights[0].wallCount == 0);
                UT_ASSERT(lights[0].reach <= 3.0f);
                UT_ASSERT_MSG(bright < last, "stage %d: %f after %f", stage,
                              (double)bright, (double)last);
                last = bright;
            }
            if (stage == 3) {
                /* The world standing still: builds with no time passed
                   give the same lights, byte for byte. */
                int again, k;
                memcpy(held, lights, sizeof(held));
                for (k = 0; k < 20; k++) {
                    scene3dEntitiesAdvance(0.0f);
                    scene3dEntitiesBuild(out, 512, &tanks, NULL, &bullets, om,
                                         NULL);
                    again = scene3dEntitiesLightsIn(NULL, lights,
                                                    SCENE3D_BLAST_LIGHTS_MAX);
                    UT_ASSERT(again == n);
                    UT_ASSERT_MSG(memcmp(held, lights,
                                         (size_t)n * sizeof(lights[0])) == 0,
                                  "quality %u: the light changed while the "
                                  "world stood still",
                                  (unsigned)kQuality[q]);
                }
            }
        }
        if (kQuality[q] == SCENE3D_QUALITY_HIGH) {
            /* The blast gone from the lists: its light with it. */
            scene3dEntitiesAdvance(0.05f);
            scene3dEntitiesBuild(out, 512, &tanks, NULL, NULL, om, NULL);
            n = scene3dEntitiesLightsIn(NULL, lights, SCENE3D_BLAST_LIGHTS_MAX);
            UT_ASSERT_MSG(n == 0, "%d lights after the blast", n);
        }
    }

    /* More blasts at once than a frame draws: every one gives a light and
       the drawer takes its cap of them. */
    {
        static struct screenBulletsObj many[12];
        const float eye[3] = { 100.5f, 5.0f, 104.0f };
        int picked[SCENE3D_BLAST_LIGHTS_MAX];
        scene3dEntitiesReset();
        scene3dEntitiesSetQuality(SCENE3D_QUALITY_HIGH);
        scene3dEntitiesBuild(out, 512, &tanks, NULL, NULL, om, NULL);
        for (i = 0; i < 12; i++) {
            lookBang(&many[i], 94 + i * 2, 100, 7);
            many[i].next = i + 1 < 12 ? &many[i + 1] : NULL;
        }
        bullets = &many[0];
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 512, &tanks, NULL, &bullets, om, NULL);
        n = scene3dEntitiesLightsIn(NULL, lights, SCENE3D_BLAST_LIGHTS_MAX);
        UT_ASSERT_MSG(n == 12, "%d lights for 12 blasts", n);
        n = scene3dBlastLightsPick(
            lights, n, eye, NULL,
            scene3dBlastLightsMost(SCENE3D_BLAST_LIGHT_PLAIN), picked);
        UT_ASSERT(n == SCENE3D_BLAST_LIGHTS_PLAIN);
        /* The nearest the eye, which is over the middle of the row. */
        for (i = 0; i < n; i++) {
            UT_ASSERT_MSG(fabsf(lights[picked[i]].pos[0] - 100.5f) < 4.6f,
                          "pick %d at %f", i, (double)lights[picked[i]].pos[0]);
        }
        /* With the effects off, none. */
        scene3dEntitiesSetEffects(false);
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 512, &tanks, NULL, &bullets, om, NULL);
        UT_ASSERT(scene3dEntitiesLightsIn(NULL, lights,
                                          SCENE3D_BLAST_LIGHTS_MAX) == 0);
        scene3dEntitiesSetEffects(true);
    }

    scene3dEntitiesReset();
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesSetWallClock(true);
    free(om);
    return 0;
}

/* ---- track marks that last ---- */

/* How long a track mark lasts on each kind of ground at each quality, and
 * how many marks are kept. */
int run_scene3d_track_marks_life(void) {
    static const uint32_t kBrief[] = { SCENE3D_QUALITY_LOW,
                                       SCENE3D_QUALITY_MEDIUM,
                                       SCENE3D_QUALITY_DEFAULT };
    static const uint32_t kLast[] = { SCENE3D_QUALITY_HIGH,
                                      SCENE3D_QUALITY_ULTRA };
    static const int kNone[] = { SCENE3D_GROUND_UNSEEN, SCENE3D_GROUND_BRIDGE,
                                 SCENE3D_GROUND_RIVER, SCENE3D_GROUND_DEEP_SEA,
                                 SCENE3D_GROUND_BOAT, SCENE3D_GROUND_BUILDING,
                                 SCENE3D_GROUND_HALF_BUILDING,
                                 SCENE3D_GROUND_PILL, SCENE3D_GROUND_BASE };
    size_t q, k;

    for (q = 0; q < sizeof kBrief / sizeof kBrief[0]; q++) {
        uint32_t quality = kBrief[q];
        UT_ASSERT(!scene3dTrackMarksLast(quality));
        /* A minute on grass, swamp and rubble, none elsewhere. */
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_GRASS, quality) == 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_SWAMP, quality) == 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_RUBBLE, quality) == 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_ROAD, quality) == 0.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_CRATER, quality) == 0.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_FOREST, quality) == 0.0f);
        UT_ASSERT(scene3dTrackMarksKept(quality) == 360);
    }
    for (q = 0; q < sizeof kLast / sizeof kLast[0]; q++) {
        uint32_t quality = kLast[q];
        float road = scene3dTrackMarkLife(SCENE3D_GROUND_ROAD, quality);
        UT_ASSERT(scene3dTrackMarksLast(quality));
        /* Soft ground holds a mark longer than at the lower qualities, a
           road a few seconds. */
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_GRASS, quality) > 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_SWAMP, quality) > 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_RUBBLE, quality) > 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_CRATER, quality) > 60.0f);
        UT_ASSERT(road > 0.0f && road <= 6.0f);
        UT_ASSERT(scene3dTrackMarksKept(quality) > 360);
        UT_ASSERT(scene3dTrackMarksKept(quality) >
                  2 * SCENE3D_TRACK_MARKS_GOING);
    }
    /* A forest's floor at ultra quality alone. */
    UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_FOREST,
                                   SCENE3D_QUALITY_HIGH) == 0.0f);
    UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_FOREST,
                                   SCENE3D_QUALITY_ULTRA) > 32.0f);
    /* Never on water, a boat, a bridge or anything built, at any quality. */
    for (k = 0; k < sizeof kNone / sizeof kNone[0]; k++) {
        for (q = 0; q < sizeof kBrief / sizeof kBrief[0]; q++) {
            UT_ASSERT(scene3dTrackMarkLife(kNone[k], kBrief[q]) == 0.0f);
        }
        for (q = 0; q < sizeof kLast / sizeof kLast[0]; q++) {
            UT_ASSERT_MSG(scene3dTrackMarkLife(kNone[k], kLast[q]) == 0.0f,
                          "kind %d takes marks", kNone[k]);
        }
    }
    return 0;
}

/* Drives the one tank of `tanks` north up its column from *z by `squares`,
 * `step` of a square a build, a twentieth of a second apart. */
static void lookDriveBy(screenTanks *tanks, Scene3dPlacement *out,
                        const OverviewMap *om, float *z, float squares,
                        float step) {
    int steps = (int)(squares / step + 0.5f), i;
    for (i = 0; i < steps; i++) {
        *z -= step;
        tanks->pos[0].my = (BYTE)floorf(*z);
        tanks->pos[0].wy = (BYTE)((*z - floorf(*z)) * 256.0f);
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(out, 128, tanks, NULL, NULL, om, NULL);
    }
}

/* The same an eighth of a square a build. */
static void lookDrive(screenTanks *tanks, Scene3dPlacement *out,
                      const OverviewMap *om, float *z, float squares) {
    lookDriveBy(tanks, out, om, z, squares, 0.125f);
}

/* Lets `seconds` pass with the tank standing where it is. */
static void lookWait(screenTanks *tanks, Scene3dPlacement *out,
                     const OverviewMap *om, float seconds) {
    int steps = (int)(seconds / 0.2f + 0.5f), i;
    for (i = 0; i < steps; i++) {
        scene3dEntitiesAdvance(0.2f);
        scene3dEntitiesBuild(out, 128, tanks, NULL, NULL, om, NULL);
    }
}

static void lookTank(screenTanks *tanks, float z) {
    memset(tanks, 0, sizeof(*tanks));
    tanks->numTanksScreen = 1;
    tanks->pos[0].mx = 100;
    tanks->pos[0].my = (BYTE)floorf(z);
    tanks->pos[0].wy = (BYTE)((z - floorf(z)) * 256.0f);
    tanks->pos[0].frame = TANK_SELF_0;
    tanks->pos[0].playerNum = 3;
}

static void lookColumn(OverviewMap *om, BYTE tile) {
    int y;
    for (y = 0; y < MAP_ARRAY_SIZE; y++) om->tile[100][y] = tile;
}

/* A mark on grass lasts more than a minute at high quality and a minute at
 * medium, is gone when its ground's time is up, and a road's is gone in
 * seconds; none on a bridge or water; they lie on the ground; and with the
 * world standing still nothing about them changes. */
int run_scene3d_track_marks_last(void) {
    OverviewMap *om = lookGrass();
    static Scene3dPlacement out[128];
    screenTanks tanks;
    const Scene3dMesh *marks;
    uint32_t revision = 0, held = 0;
    float z, shows;
    int n, i;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetWallClock(false);

    /* Medium: a minute. */
    scene3dEntitiesReset();
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_MEDIUM);
    z = 150.5f;
    lookTank(&tanks, z);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    lookDrive(&tanks, out, om, &z, 3.0f);
    n = scene3dEntitiesTrackMarksIn(NULL);
    UT_ASSERT_MSG(n >= 8 && n <= 10, "%d marks over 3 squares", n);
    lookWait(&tanks, out, om, 50.0f);
    UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == n);
    lookWait(&tanks, out, om, 11.0f);
    UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == 0);
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);

    /* High, on grass: whole long after that minute, then fading, then
       gone. */
    scene3dEntitiesReset();
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_HIGH);
    z = 150.5f;
    lookTank(&tanks, z);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    lookDrive(&tanks, out, om, &z, 3.0f);
    n = scene3dEntitiesTrackMarksIn(NULL);
    UT_ASSERT_MSG(n >= 8 && n <= 10, "%d marks over 3 squares", n);
    marks = scene3dEntitiesMarks(NULL);
    UT_ASSERT(marks != NULL);
    /* On the ground, under the tank's two tracks. */
    for (i = 0; i < (int)marks->vertCount; i++) {
        UT_ASSERT(marks->verts[i].pos[1] > 0.0f &&
                  marks->verts[i].pos[1] < 0.05f);
        UT_ASSERT(fabsf(marks->verts[i].pos[0] - 100.5f) < 0.35f);
        UT_ASSERT(marks->verts[i].rgba[3] < 255);
    }
    lookWait(&tanks, out, om, 65.0f);
    UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == n);
    UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(NULL, 0) == 1.0f);
    UT_ASSERT(scene3dEntitiesMarks(NULL) != NULL);
    lookWait(&tanks, out, om, 50.0f);
    shows = scene3dEntitiesTrackMarkShowsIn(NULL, 0);
    UT_ASSERT_MSG(shows > 0.0f && shows < 1.0f, "at 115 s it shows %f",
                  (double)shows);

    /* The world standing still: the marks neither age nor are made again. */
    marks = scene3dEntitiesMarks(&held);
    UT_ASSERT(marks != NULL);
    {
        uint32_t count = marks->vertCount;
        Scene3dVertex *copy = malloc(sizeof(*copy) * count);
        UT_ASSERT(copy != NULL);
        memcpy(copy, marks->verts, sizeof(*copy) * count);
        for (i = 0; i < 100; i++) {
            scene3dEntitiesAdvance(0.0f);
            scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        }
        marks = scene3dEntitiesMarks(&revision);
        UT_ASSERT(marks != NULL && revision == held);
        UT_ASSERT(marks->vertCount == count);
        UT_ASSERT(memcmp(copy, marks->verts, sizeof(*copy) * count) == 0);
        UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(NULL, 0) == shows);
        free(copy);
    }
    lookWait(&tanks, out, om, 40.0f);
    UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == 0);
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);

    /* On a road: a streak that fades from the first and is gone in
       seconds. */
    scene3dEntitiesReset();
    lookColumn(om, ROAD_VERT);
    z = 150.5f;
    lookTank(&tanks, z);
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    lookDrive(&tanks, out, om, &z, 3.0f);
    n = scene3dEntitiesTrackMarksIn(NULL);
    UT_ASSERT_MSG(n >= 1 && n <= 10, "%d marks on the road", n);
    shows = scene3dEntitiesTrackMarkShowsIn(NULL, 0);
    UT_ASSERT(shows > 0.5f);
    UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(NULL, n - 1) < shows);
    lookWait(&tanks, out, om, 1.0f);
    UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(NULL, 0) < shows);
    lookWait(&tanks, out, om, 3.0f);
    UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == 0);

    /* A crater's earth takes them at high quality; a bridge and a river
       never. */
    {
        static const struct { BYTE tile; bool takes; } kGround[] = {
            { CRATER, true }, { SWAMP, true }, { RUBBLE, true },
            { ROAD_WATER1, false }, { RIVER, false }, { DEEP_SEA_SOLID, false },
        };
        size_t g;
        for (g = 0; g < sizeof kGround / sizeof kGround[0]; g++) {
            scene3dEntitiesReset();
            lookColumn(om, kGround[g].tile);
            z = 150.5f;
            lookTank(&tanks, z);
            scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
            lookDrive(&tanks, out, om, &z, 2.0f);
            n = scene3dEntitiesTrackMarksIn(NULL);
            UT_ASSERT_MSG((n > 0) == kGround[g].takes, "tile %d: %d marks",
                          (int)kGround[g].tile, n);
            if (kGround[g].takes) {
                /* Longer than the minute marks last at medium quality. */
                lookWait(&tanks, out, om, 70.0f);
                UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == n);
            }
        }
    }
    /* A tank on its boat leaves none, whatever is under it. */
    scene3dEntitiesReset();
    lookColumn(om, GRASS);
    z = 150.5f;
    lookTank(&tanks, z);
    tanks.pos[0].frame = TANK_SELFBOAT_0;
    scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
    lookDrive(&tanks, out, om, &z, 2.0f);
    UT_ASSERT(scene3dEntitiesTrackMarksIn(NULL) == 0);

    scene3dEntitiesReset();
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesSetWallClock(true);
    free(om);
    return 0;
}

/* No more marks than are kept, however far a tank drives, and when there is
 * no room for more the oldest fade first: each of the last few shows less
 * than the one laid after it, and those before them are whole. */
int run_scene3d_track_marks_cap(void) {
    static const uint32_t kQuality[] = { SCENE3D_QUALITY_MEDIUM,
                                         SCENE3D_QUALITY_HIGH,
                                         SCENE3D_QUALITY_ULTRA };
    OverviewMap *om = lookGrass();
    static Scene3dPlacement out[128];
    screenTanks tanks;
    size_t q;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetWallClock(false);
    for (q = 0; q < sizeof kQuality / sizeof kQuality[0]; q++) {
        uint32_t quality = kQuality[q];
        int kept = scene3dTrackMarksKept(quality);
        bool last = scene3dTrackMarksLast(quality);
        /* A quarter of a square a build, which lays a piece every build at
           ultra quality and every other build below it: far enough for half
           as many again as are kept, and fast enough that none is old. */
        float squares = (float)kept * 1.5f *
                        (quality == SCENE3D_QUALITY_ULTRA ? 0.25f : 0.5f);
        float z = 250.5f, driven = 0.0f, was;
        const Scene3dMesh *marks;
        int n, back;

        scene3dEntitiesReset();
        scene3dEntitiesSetQuality(quality);
        lookTank(&tanks, z);
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        /* Up the column and, the map being only so tall, put back at its
           foot to go on: no mark is laid across the jump. */
        while (driven < squares) {
            float leg = squares - driven < 200.0f ? squares - driven : 200.0f;
            lookDriveBy(&tanks, out, om, &z, leg, 0.25f);
            driven += leg;
            if (driven < squares) {
                z = 250.5f;
                lookTank(&tanks, z);
                tanks.pos[0].mx = (BYTE)(100 + (int)(driven / 200.0f));
                scene3dEntitiesAdvance(0.05f);
                scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
            }
        }
        n = scene3dEntitiesTrackMarksIn(NULL);
        UT_ASSERT_MSG(n <= kept && n > kept - 8, "quality %u: %d marks, %d kept",
                      (unsigned)quality, n, kept);
        marks = scene3dEntitiesMarks(NULL);
        UT_ASSERT(marks != NULL);
        /* The drawer's kept buffer is never outgrown. */
        UT_ASSERT_MSG(marks->vertCount <= 11904u, "%u vertices",
                      (unsigned)marks->vertCount);
        if (!last) {
            /* No mark fades for its place being wanted, only with
               its age, and the oldest here is little over half a minute
               old. */
            UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(NULL, n - 1) > 0.7f);
            continue;
        }
        /* The oldest shows least, and each newer one more, up to whole. */
        was = scene3dEntitiesTrackMarkShowsIn(NULL, n - 1);
        UT_ASSERT_MSG(was > 0.0f && was < 0.1f, "the oldest shows %f",
                      (double)was);
        for (back = n - 2; back > n - 1 - SCENE3D_TRACK_MARKS_GOING; back--) {
            float shows = scene3dEntitiesTrackMarkShowsIn(NULL, back);
            UT_ASSERT_MSG(shows > was && shows <= 1.0f,
                          "quality %u: mark %d back shows %f, the older %f",
                          (unsigned)quality, back, (double)shows, (double)was);
            was = shows;
        }
        UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(
                      NULL, n - 2 - SCENE3D_TRACK_MARKS_GOING) == 1.0f);
        UT_ASSERT(scene3dEntitiesTrackMarkShowsIn(NULL, n / 2) == 1.0f);
    }
    scene3dEntitiesReset();
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesSetWallClock(true);
    free(om);
    return 0;
}

/* The most a mark puts in the marks' mesh, for the test below: vertices
 * and indices of a road just laid or an ultra scorch, a scorch below ultra,
 * a track mark below ultra, a print's strip and one of its bars. */
static const uint32_t kMarkPiece[5][2] = {
    { 17u, 72u }, { 9u, 24u }, { 8u, 12u }, { 12u, 24u }, { 6u, 12u },
};

/* The most the marks' mesh can have at each level of effects: low and
 * medium alike, more at high, most at ultra and within the drawer's kept
 * transfer buffer there; no mix of marks within the vertices has more
 * indices; and a mesh made by tanks driving never has more than the most
 * its state gives, which is ultra's while ultra's marks are still there
 * after the quality is lowered, and low's once they are gone. */
int run_scene3d_marks_mesh_most(void) {
    static const uint32_t kQuality[] = { SCENE3D_QUALITY_LOW,
                                         SCENE3D_QUALITY_MEDIUM,
                                         SCENE3D_QUALITY_HIGH,
                                         SCENE3D_QUALITY_ULTRA };
    uint32_t v[4], n[4], verts, indices;
    uint32_t *most;
    OverviewMap *om;
    static Scene3dPlacement out[128];
    screenTanks tanks;
    float z = 250.5f;
    int e;
    size_t q;

    for (e = SCENE3D_EFFECTS_LOW; e <= SCENE3D_EFFECTS_FULL; e++) {
        scene3dMarksMeshMost(e, &v[e], &n[e]);
        /* Under a megabyte, vertices of 44 bytes and indices of 4. */
        UT_ASSERT_MSG(v[e] * 44u + n[e] * 4u < 1024u * 1024u,
                      "effects %d: %u vertices, %u indices", e,
                      (unsigned)v[e], (unsigned)n[e]);
    }
    UT_ASSERT(v[SCENE3D_EFFECTS_LOW] == v[SCENE3D_EFFECTS_MEDIUM]);
    UT_ASSERT(n[SCENE3D_EFFECTS_LOW] == n[SCENE3D_EFFECTS_MEDIUM]);
    UT_ASSERT(v[SCENE3D_EFFECTS_MEDIUM] < v[SCENE3D_EFFECTS_HIGH]);
    UT_ASSERT(n[SCENE3D_EFFECTS_MEDIUM] < n[SCENE3D_EFFECTS_HIGH]);
    UT_ASSERT(v[SCENE3D_EFFECTS_HIGH] < v[SCENE3D_EFFECTS_FULL]);
    UT_ASSERT(n[SCENE3D_EFFECTS_HIGH] < n[SCENE3D_EFFECTS_FULL]);
    UT_ASSERT(v[SCENE3D_EFFECTS_FULL] == 11904u);
    UT_ASSERT(v[SCENE3D_EFFECTS_FULL] * 44u <= 512u * 1024u);
    /* Below ultra every place kept could hold the largest mark there. */
    UT_ASSERT(v[SCENE3D_EFFECTS_HIGH] >=
              (uint32_t)scene3dTrackMarksKept(SCENE3D_QUALITY_HIGH) * 9u);
    UT_ASSERT(n[SCENE3D_EFFECTS_HIGH] >=
              (uint32_t)scene3dTrackMarksKept(SCENE3D_QUALITY_HIGH) * 24u);
    UT_ASSERT(v[SCENE3D_EFFECTS_LOW] >=
              (uint32_t)scene3dTrackMarksKept(SCENE3D_QUALITY_LOW) * 9u);
    UT_ASSERT(n[SCENE3D_EFFECTS_LOW] >=
              (uint32_t)scene3dTrackMarksKept(SCENE3D_QUALITY_LOW) * 24u);
    /* At ultra: the most indices any mix of pieces has within the most
       vertices, worked out a vertex at a time. */
    most = calloc(v[SCENE3D_EFFECTS_FULL] + 1u, sizeof(*most));
    UT_ASSERT(most != NULL);
    for (verts = 1; verts <= v[SCENE3D_EFFECTS_FULL]; verts++) {
        size_t p;
        most[verts] = most[verts - 1];
        for (p = 0; p < sizeof kMarkPiece / sizeof kMarkPiece[0]; p++) {
            if (kMarkPiece[p][0] <= verts &&
                most[verts - kMarkPiece[p][0]] + kMarkPiece[p][1] >
                    most[verts]) {
                most[verts] = most[verts - kMarkPiece[p][0]] + kMarkPiece[p][1];
            }
        }
    }
    UT_ASSERT_MSG(most[v[SCENE3D_EFFECTS_FULL]] <= n[SCENE3D_EFFECTS_FULL],
                  "%u indices fit, %u allowed",
                  (unsigned)most[v[SCENE3D_EFFECTS_FULL]],
                  (unsigned)n[SCENE3D_EFFECTS_FULL]);
    free(most);

    /* Tanks driving far enough to fill every place at each quality. */
    om = lookGrass();
    UT_ASSERT(om != NULL);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetWallClock(false);
    for (q = 0; q < sizeof kQuality / sizeof kQuality[0]; q++) {
        uint32_t quality = kQuality[q];
        Scene3dDetail detail;
        const Scene3dMesh *marks;
        int k;

        scene3dDetailOfQuality(quality, &detail);
        z = 250.5f;
        scene3dEntitiesReset();
        scene3dEntitiesSetQuality(quality);
        scene3dEntitiesMarksMostIn(NULL, &verts, &indices);
        UT_ASSERT(verts == 0 && indices == 0);
        lookTank(&tanks, z);
        scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
        for (k = 0; k < 4; k++) {
            lookDriveBy(&tanks, out, om, &z, 200.0f, 0.25f);
            z = 250.5f;
            lookTank(&tanks, z);
            tanks.pos[0].mx = (BYTE)(101 + k);
            scene3dEntitiesAdvance(0.05f);
            scene3dEntitiesBuild(out, 128, &tanks, NULL, NULL, om, NULL);
            marks = scene3dEntitiesMarks(NULL);
            scene3dEntitiesMarksMostIn(NULL, &verts, &indices);
            UT_ASSERT(marks != NULL);
            UT_ASSERT_MSG(verts == v[detail.effects] &&
                          indices == n[detail.effects],
                          "quality %u: %u, %u", (unsigned)quality,
                          (unsigned)verts, (unsigned)indices);
            UT_ASSERT_MSG(marks->vertCount <= verts &&
                          marks->indexCount <= indices,
                          "quality %u: %u vertices, %u indices",
                          (unsigned)quality, (unsigned)marks->vertCount,
                          (unsigned)marks->indexCount);
        }
    }
    /* Down from ultra to low: ultra's most while its prints are there. */
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_LOW);
    lookWait(&tanks, out, om, 2.0f);
    scene3dEntitiesMarksMostIn(NULL, &verts, &indices);
    UT_ASSERT(verts == v[SCENE3D_EFFECTS_FULL] &&
              indices == n[SCENE3D_EFFECTS_FULL]);
    /* Longer than any mark lasts. */
    lookWait(&tanks, out, om, 210.0f);
    UT_ASSERT(scene3dEntitiesMarks(NULL) == NULL);
    lookDrive(&tanks, out, om, &z, 3.0f);
    UT_ASSERT(scene3dEntitiesMarks(NULL) != NULL);
    scene3dEntitiesMarksMostIn(NULL, &verts, &indices);
    UT_ASSERT(verts == v[SCENE3D_EFFECTS_LOW] &&
              indices == n[SCENE3D_EFFECTS_LOW]);

    scene3dEntitiesReset();
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesSetWallClock(true);
    free(om);
    return 0;
}

/* ---- the wet band along a shore ---- */

/* Which looks and qualities draw the band, and the skin's two keys. */
int run_scene3d_shore_band_looks(void) {
    static const char kOff[] = "[Scene3d]\nShoreBand=Off\n";
    static const char kOn[] = "[Scene3d]\nLook=Miniature\nShoreBand=on\n";
    static const char kMiniature[] = "[Scene3d]\nLook=Miniature\n";
    static const char kStrong[] = "[Scene3d]\nShoreBandStrength=1.5\n";
    static const char kOver[] = "[Scene3d]\nShoreBandStrength=9\n";
    static const char kNone[] = "[Scene3d]\nShoreBandStrength=0\n";
    static const char kOnNone[] =
        "[Scene3d]\nShoreBand=On\nShoreBandStrength=0\n";
    static const uint32_t kWithout[] = { SCENE3D_QUALITY_DEFAULT,
                                         SCENE3D_QUALITY_LOW,
                                         SCENE3D_QUALITY_MEDIUM };
    SkinScene3d skin;
    Scene3dLook look;
    size_t q;

    /* The built-in look, and no look at all: on at high and ultra quality
       and nowhere else. */
    scene3dLookBuiltIn(&look);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) == 1.0f);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_ULTRA) == 1.0f);
    UT_ASSERT(scene3dLookShoreBand(NULL, SCENE3D_QUALITY_HIGH) == 1.0f);
    for (q = 0; q < sizeof kWithout / sizeof kWithout[0]; q++) {
        UT_ASSERT(scene3dLookShoreBand(&look, kWithout[q]) == 0.0f);
        UT_ASSERT(scene3dLookShoreBand(NULL, kWithout[q]) == 0.0f);
    }

    /* A skin switches it off. */
    skinScene3dParseIni(kOff, sizeof(kOff) - 1, &skin);
    UT_ASSERT(skin.shoreBand == SKIN_SWITCH_OFF);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) == 0.0f);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_ULTRA) == 0.0f);

    /* The miniature look draws banks of its own: none unless its skin asks,
       and then never below high quality. */
    skinScene3dParseIni(kMiniature, sizeof(kMiniature) - 1, &skin);
    UT_ASSERT(skin.shoreBand == SKIN_CHOICE_NONE);
    UT_ASSERT(!SKIN_NUMBER_SET(skin.shoreBandStrength));
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) == 0.0f);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_ULTRA) == 0.0f);
    skinScene3dParseIni(kOn, sizeof(kOn) - 1, &skin);
    UT_ASSERT(skin.shoreBand == SKIN_SWITCH_ON);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) == 1.0f);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_ULTRA) == 1.0f);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_MEDIUM) == 0.0f);

    /* Its strength: as said, held to its range, and none at all is off,
       whatever the switch says. */
    skinScene3dParseIni(kStrong, sizeof(kStrong) - 1, &skin);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) == 1.5f);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_LOW) == 0.0f);
    skinScene3dParseIni(kOver, sizeof(kOver) - 1, &skin);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) ==
              SKIN_SCENE3D_SHORE_BAND_MAX);
    skinScene3dParseIni(kNone, sizeof(kNone) - 1, &skin);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_HIGH) == 0.0f);
    skinScene3dParseIni(kOnNone, sizeof(kOnNone) - 1, &skin);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(scene3dLookShoreBand(&look, SCENE3D_QUALITY_ULTRA) == 0.0f);

    /* A word that is neither leaves the switch as it was. */
    skinScene3dClear(&skin);
    UT_ASSERT(skinScene3dApplyKey(&skin, "ShoreBand", "Half") &&
              skin.shoreBand == SKIN_CHOICE_NONE);
    return 0;
}

#define SHORE_CX 2
#define SHORE_CY 3
#define SHORE_X0 (SHORE_CX * SCENE3D_CHUNK_SQUARES)
#define SHORE_Y0 (SHORE_CY * SCENE3D_CHUNK_SQUARES)

/* What the vertices of `m` whose place lies in the squares x0..x1 of the
 * chunk's rows carry in tag[1]: how many are ground or swamp that say how
 * far they stand over water (1..7), how many are ground or swamp that say
 * nothing, and how many that are a road's or a wall's masonry or rock say
 * anything in that range at all. */
static void shoreCount(const Scene3dMesh *m, float x0, float x1, int *said,
                       int *silent, int *others) {
    uint32_t i;
    *said = *silent = *others = 0;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        bool ground;
        if (v->pos[0] < x0 || v->pos[0] > x1 || !SCENE3D_VERTEX_NAMED(v)) {
            continue;
        }
        ground = v->tag[0] == SCENE3D_MATERIAL_GROUND ||
                 v->tag[0] == SCENE3D_MATERIAL_SWAMP;
        if (ground && v->tag[1] >= 0.99f && v->tag[1] <= 7.01f) {
            (*said)++;
        } else if (ground && v->tag[1] == 0.0f) {
            (*silent)++;
        } else if ((v->tag[0] == SCENE3D_MATERIAL_MASONRY ||
                    v->tag[0] == SCENE3D_MATERIAL_ROCK) &&
                   v->tag[1] >= 0.99f && v->tag[1] <= 7.01f) {
            (*others)++;
        }
    }
}

static bool shoreSame(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(*a->verts) * a->vertCount) == 0 &&
           memcmp(a->indices, b->indices,
                  sizeof(*a->indices) * a->indexCount) == 0;
}

/* The ground built for the band: with it off nothing says how far it stands
 * over water, and on ground with no water the band changes nothing; with it
 * on, the ground beside a river says how far it stands over the water, the
 * bank's foot lowest, and the ground two squares and more from the water
 * says nothing; a road along the water, and a wall, say nothing either; and
 * ground a tile sheet draws is the same either way. */
int run_scene3d_shore_band_ground(void) {
    OverviewMap *grass = lookGrass(), *river = lookGrass();
    OverviewMap *road = lookGrass();
    Scene3dGroundSeen *seen = calloc(1, sizeof(*seen));
    Scene3dMesh off, on, again;
    int said, silent, others, x, y;
    uint32_t i;
    float least = 9.0f, most = 0.0f;

    UT_ASSERT(grass != NULL && river != NULL && road != NULL && seen != NULL);
    scene3dMeshInit(&off);
    scene3dMeshInit(&on);
    scene3dMeshInit(&again);
    /* A river down the chunk's columns 7 and 8; and the same with a road
       along its west bank and a wall along its east. */
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
        for (x = SHORE_X0 + 7; x <= SHORE_X0 + 8; x++) {
            river->tile[x][y] = RIVER;
            road->tile[x][y] = RIVER;
        }
        road->tile[SHORE_X0 + 6][y] = ROAD;
        road->tile[SHORE_X0 + 9][y] = BUILDING;
    }
    scene3dGroundSeenReset(seen);

    /* Off, as a new record is. */
    UT_ASSERT(!scene3dGroundSeenSetShoreBand(seen, false));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &off, river, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    shoreCount(&off, 0.0f, 256.0f, &said, &silent, &others);
    UT_ASSERT_MSG(said == 0 && others == 0 && silent > 0,
                  "off: %d say, %d others", said, others);

    /* On: the river's banks say, the ground away from it does not. */
    UT_ASSERT(scene3dGroundSeenSetShoreBand(seen, true));
    UT_ASSERT(!scene3dGroundSeenSetShoreBand(seen, true));
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &on, river, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(on.vertCount == off.vertCount);
    UT_ASSERT(!shoreSame(&on, &off));
    /* Nothing but tag[1] differs, and only on ground. */
    for (i = 0; i < on.vertCount; i++) {
        Scene3dVertex a = on.verts[i], b = off.verts[i];
        if (a.tag[1] != b.tag[1]) {
            UT_ASSERT(a.tag[0] == SCENE3D_MATERIAL_GROUND ||
                      a.tag[0] == SCENE3D_MATERIAL_SWAMP);
            UT_ASSERT(b.tag[1] == 0.0f);
            if (a.tag[1] < least) least = a.tag[1];
            if (a.tag[1] > most) most = a.tag[1];
        }
        a.tag[1] = b.tag[1];
        UT_ASSERT(memcmp(&a, &b, sizeof a) == 0);
    }
    /* From under the water's surface (1.5 is level with it) up to the level
       ground a tenth over it and what stands clear. */
    UT_ASSERT_MSG(least < 1.5f && least >= 1.0f && most >= 1.59f &&
                      most <= 3.01f,
                  "from %f to %f", (double)least, (double)most);
    shoreCount(&on, (float)SHORE_X0 + 6.0f, (float)SHORE_X0 + 10.0f, &said,
               &silent, &others);
    UT_ASSERT_MSG(said > 0 && others == 0, "by the river: %d say, %d others",
                  said, others);
    shoreCount(&on, (float)SHORE_X0 + 0.0f, (float)SHORE_X0 + 4.0f, &said,
               &silent, &others);
    UT_ASSERT_MSG(said == 0 && silent > 0, "away from it: %d say, %d silent",
                  said, silent);
    shoreCount(&on, (float)SHORE_X0 + 11.5f, (float)SHORE_X0 + 16.0f, &said,
               &silent, &others);
    UT_ASSERT_MSG(said == 0 && silent > 0, "away east: %d say", said);

    /* The same twice. */
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &again, river, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(shoreSame(&on, &again));

    /* Ground with no water: exactly as with it off. */
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &on, grass, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    scene3dGroundSeenSetShoreBand(seen, false);
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &off, grass, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    UT_ASSERT(shoreSame(&on, &off));

    /* A road and a wall along the water say nothing: nothing but ground and
       swamp carries it. */
    scene3dGroundSeenSetShoreBand(seen, true);
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &on, road, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    shoreCount(&on, 0.0f, 256.0f, &said, &silent, &others);
    UT_ASSERT_MSG(others == 0, "%d that are not ground say", others);
    for (i = 0; i < on.vertCount; i++) {
        const Scene3dVertex *v = &on.verts[i];
        if (SCENE3D_VERTEX_NAMED(v) &&
            (v->tag[0] == SCENE3D_MATERIAL_MASONRY ||
             v->tag[0] == SCENE3D_MATERIAL_ROCK)) {
            UT_ASSERT_MSG(v->tag[1] == 0.0f, "material %f carries %f",
                          (double)v->tag[0], (double)v->tag[1]);
        }
    }

    /* By the sea every corner of a triangle is told as the sea's (5 to 7)
       or none is (1 to 3): one of each in a triangle would draw a line
       across level ground. */
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
        for (x = SHORE_X0 + 7; x <= SHORE_X0 + 8; x++) {
            river->tile[x][y] = DEEP_SEA_SOLID;
        }
    }
    UT_ASSERT(scene3dGroundBuildChunkIn(seen, &on, river, NULL, NULL,
                                        SHORE_CX, SHORE_CY,
                                        SCENE3D_GROUND_STYLE_PAINTED));
    said = 0;
    for (i = 0; i + 2 < on.indexCount; i += 3) {
        const Scene3dVertex *a = &on.verts[on.indices[i]];
        const Scene3dVertex *b = &on.verts[on.indices[i + 1]];
        const Scene3dVertex *c = &on.verts[on.indices[i + 2]];
        int sea, land;
        if (!SCENE3D_VERTEX_NAMED(a) ||
            (a->tag[0] != SCENE3D_MATERIAL_GROUND &&
             a->tag[0] != SCENE3D_MATERIAL_SWAMP) ||
            a->tag[1] < 0.99f || a->tag[1] > 7.01f) {
            continue;
        }
        sea = (a->tag[1] >= 4.99f) + (b->tag[1] >= 4.99f) +
              (c->tag[1] >= 4.99f);
        land = (a->tag[1] <= 3.01f) + (b->tag[1] <= 3.01f) +
               (c->tag[1] <= 3.01f);
        UT_ASSERT_MSG((sea == 3 && land == 0) || (sea == 0 && land == 3),
                      "a triangle told %f, %f, %f", (double)a->tag[1],
                      (double)b->tag[1], (double)c->tag[1]);
        said += sea == 3;
    }
    UT_ASSERT_MSG(said > 0, "no ground by the sea is told");

    scene3dMeshFree(&off);
    scene3dMeshFree(&on);
    scene3dMeshFree(&again);
    free(seen);
    free(grass);
    free(river);
    free(road);
    return 0;
}
