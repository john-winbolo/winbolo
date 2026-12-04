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
 *  with the world.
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
        /* As ever: a minute on grass, swamp and rubble, none elsewhere. */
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
        /* Soft ground holds a mark longer than it did, a road a few
           seconds. */
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_GRASS, quality) > 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_SWAMP, quality) > 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_RUBBLE, quality) > 60.0f);
        UT_ASSERT(scene3dTrackMarkLife(SCENE3D_GROUND_CRATER, quality) > 60.0f);
        UT_ASSERT(road > 0.0f && road <= 6.0f);
        UT_ASSERT(scene3dTrackMarksKept(quality) > 360);
        UT_ASSERT(scene3dTrackMarksKept(quality) >
                  2 * SCENE3D_TRACK_MARKS_GOING);
    }
    /* A forest's floor at ultra quality alone, as before. */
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

/* A mark on grass outlasts the minute it had at high quality and not at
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

    /* Medium: a minute, as ever. */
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
                /* Longer than the old minute. */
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
            /* As ever: no mark fades for its place being wanted, only with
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
