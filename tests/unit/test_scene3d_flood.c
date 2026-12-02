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
 * A crater filling with water in the 3D view at ultra
 * quality (scene3d_flood.h): how far each part has got
 * at an age, the sides the water comes in from and how far
 * a point lies from them, and the entity builder keeping a
 * record only for a crater in sight that fills beside
 * water it can see.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_flood.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_look.h"

#define FLOOD_OUT 256

/* The parts at rest: drawn as plain river. */
static bool floodAtRest(const Scene3dFloodStage *s) {
    return s->front == 1.0f && s->fill == 1.0f && s->drop == 0.0f &&
           s->foam == 0.0f && s->bowl == 0.0f && s->chop == 0.0f &&
           s->ringStrength == 0.0f;
}

/* The front crosses in its time and never goes back; the surface rises
 * from the floor, goes past the river's level and bobs two or three times,
 * less each time; the white water, the bowl and the chop fade in their
 * order; and the end is plain river. */
int run_scene3d_flood_stage(void) {
    Scene3dFloodStage s;
    float lastFront = -1.0f, most = 0.0f, t;
    float peaks[16];
    int crossings = 0, peakCount = 0;
    float lastFill = 0.0f, lastSlope = 0.0f;

    UT_ASSERT(!scene3dFloodStageAt(-0.1f, &s) && floodAtRest(&s));
    UT_ASSERT(!scene3dFloodStageAt(SCENE3D_FLOOD_TIME, &s) && floodAtRest(&s));
    UT_ASSERT(!scene3dFloodStageAt(SCENE3D_FLOOD_TIME + 30.0f, &s) &&
              floodAtRest(&s));

    UT_ASSERT(scene3dFloodStageAt(0.0f, &s));
    UT_ASSERT(s.front == 0.0f);
    UT_ASSERT(fabsf(s.fill) < 1e-5f);
    UT_ASSERT(fabsf(s.drop - SCENE3D_FLOOD_FILL_DEPTH) < 1e-5f);
    UT_ASSERT(s.foam == 1.0f && s.bowl == 1.0f && s.chop == 1.0f);

    for (t = 0.0f; t < SCENE3D_FLOOD_TIME; t += 0.01f) {
        float slope;
        UT_ASSERT(scene3dFloodStageAt(t, &s));
        UT_ASSERT(s.front >= lastFront && s.front <= 1.0f);
        lastFront = s.front;
        UT_ASSERT(fabsf(s.drop - (1.0f - s.fill) * SCENE3D_FLOOD_FILL_DEPTH) <
                  1e-5f);
        if (s.fill > most) most = s.fill;
        if (t > 0.0f && (lastFill - 1.0f) * (s.fill - 1.0f) < 0.0f) {
            crossings++;
        }
        slope = s.fill - lastFill;
        if (t > 0.02f && lastSlope * slope < 0.0f && peakCount < 16) {
            peaks[peakCount++] = fabsf(lastFill - 1.0f);
        }
        lastSlope = slope;
        lastFill = s.fill;
        UT_ASSERT(s.foam >= 0.0f && s.foam <= 1.0f);
        UT_ASSERT(s.bowl >= 0.0f && s.bowl <= 1.0f);
        UT_ASSERT(s.chop >= 0.0f && s.chop <= 1.0f);
        if (t <= SCENE3D_FLOOD_FRONT_TIME) UT_ASSERT(s.foam == 1.0f);
        if (t <= SCENE3D_FLOOD_SINK_AT) UT_ASSERT(s.bowl == 1.0f);
        if (t >= SCENE3D_FLOOD_SINK_AT + SCENE3D_FLOOD_SINK_TIME) {
            UT_ASSERT(s.bowl == 0.0f);
        }
        if (t >= SCENE3D_FLOOD_FRONT_TIME + SCENE3D_FLOOD_FOAM_FADE) {
            UT_ASSERT(s.foam == 0.0f);
        }
    }
    /* Across in its time. */
    UT_ASSERT(scene3dFloodStageAt(SCENE3D_FLOOD_FRONT_TIME, &s) &&
              s.front == 1.0f);
    UT_ASSERT(scene3dFloodStageAt(SCENE3D_FLOOD_FRONT_TIME * 0.5f, &s) &&
              s.front > 0.5f && s.front < 1.0f);
    /* A little past the river's level, never over the land round it. */
    UT_ASSERT(most > 1.15f && most < 1.5f);
    UT_ASSERT((most - 1.0f) * SCENE3D_FLOOD_FILL_DEPTH < 0.1f);
    /* Two or three bobs, each smaller than the one before. */
    UT_ASSERT(crossings >= 3 && crossings <= 8);
    UT_ASSERT(peakCount >= 3);
    for (int i = 1; i < peakCount; i++) UT_ASSERT(peaks[i] < peaks[i - 1]);
    /* At rest at the end, so the square is drawn as river when it stops. */
    UT_ASSERT(scene3dFloodStageAt(SCENE3D_FLOOD_TIME - 0.001f, &s));
    UT_ASSERT(fabsf(s.drop) < 1e-4f && s.foam == 0.0f && s.bowl == 0.0f);
    UT_ASSERT(s.chop == 0.0f && s.ringStrength == 0.0f);
    /* The ring runs out from the square and fades. */
    UT_ASSERT(scene3dFloodStageAt(SCENE3D_FLOOD_RING_AT + 1.0f, &s));
    UT_ASSERT(s.ringStrength > 0.0f &&
              fabsf(s.ring - SCENE3D_FLOOD_RING_SPEED) < 1e-4f);
    UT_ASSERT(scene3dFloodStageAt(SCENE3D_FLOOD_RING_AT +
                                      SCENE3D_FLOOD_RING_TIME + 0.01f, &s));
    UT_ASSERT(s.ringStrength == 0.0f);
    return 0;
}

/* The sides: each side alone, a corner only where neither side beside it
 * is water, several at once, and none. */
int run_scene3d_flood_sides(void) {
    bool w[3][3];

    memset(w, 0, sizeof w);
    UT_ASSERT(scene3dFloodSides((const bool (*)[3])w) == 0);
    UT_ASSERT(scene3dFloodNeighbours((const bool (*)[3])w) == 0);
    /* The square itself is not read. */
    w[1][1] = true;
    UT_ASSERT(scene3dFloodSides((const bool (*)[3])w) == 0);

    /* A river along the north: the north side, not its corners. */
    memset(w, 0, sizeof w);
    w[0][0] = w[1][0] = w[2][0] = true;
    UT_ASSERT(scene3dFloodSides((const bool (*)[3])w) == SCENE3D_FLOOD_NORTH);
    UT_ASSERT(scene3dFloodNeighbours((const bool (*)[3])w) ==
              (SCENE3D_FLOOD_NORTH | SCENE3D_FLOOD_NORTH_EAST |
               SCENE3D_FLOOD_NORTH_WEST));

    /* Water at a corner alone. */
    memset(w, 0, sizeof w);
    w[2][2] = true;
    UT_ASSERT(scene3dFloodSides((const bool (*)[3])w) ==
              SCENE3D_FLOOD_SOUTH_EAST);

    /* North and east: both sides, and the corner between them is theirs. */
    memset(w, 0, sizeof w);
    w[1][0] = w[2][1] = w[2][0] = true;
    UT_ASSERT(scene3dFloodSides((const bool (*)[3])w) ==
              (SCENE3D_FLOOD_NORTH | SCENE3D_FLOOD_EAST));

    /* West, and the south east corner on its own. */
    memset(w, 0, sizeof w);
    w[0][1] = w[2][2] = true;
    UT_ASSERT(scene3dFloodSides((const bool (*)[3])w) ==
              (SCENE3D_FLOOD_WEST | SCENE3D_FLOOD_SOUTH_EAST));
    return 0;
}

/* How far a point is from the water: nothing at the side it comes from,
 * the far side last, the middle of the front ahead of its ends, the far
 * corner as far from a corner as the far side from a side, and everything
 * reached by the time the front is whole. */
int run_scene3d_flood_reach(void) {
    uint8_t north = SCENE3D_FLOOD_NORTH;
    float reachAll = 1.0f + SCENE3D_FLOOD_FRONT_BOW;
    int i, j;

    UT_ASSERT(scene3dFloodReach(0, 0.5f, 0.5f) > 4.0f);
    UT_ASSERT(scene3dFloodReach(north, 0.5f, 0.0f) <= 0.0f);
    UT_ASSERT(fabsf(scene3dFloodReach(north, 0.0f, 1.0f) - 1.0f) < 1e-5f);
    /* Bowed: the middle of a row is reached before its ends. */
    UT_ASSERT(scene3dFloodReach(north, 0.5f, 0.6f) <
              scene3dFloodReach(north, 0.1f, 0.6f));
    UT_ASSERT(scene3dFloodReach(north, 0.5f, 0.2f) <
              scene3dFloodReach(north, 0.5f, 0.8f));
    /* From a corner. */
    UT_ASSERT(fabsf(scene3dFloodReach(SCENE3D_FLOOD_NORTH_EAST, 0.0f, 1.0f) -
                    1.0f) < 1e-4f);
    UT_ASSERT(scene3dFloodReach(SCENE3D_FLOOD_NORTH_EAST, 1.0f, 0.0f) < 1e-5f);
    /* Two sides: the nearer. */
    UT_ASSERT(scene3dFloodReach(SCENE3D_FLOOD_NORTH | SCENE3D_FLOOD_SOUTH,
                                0.5f, 0.9f) < 0.2f);
    for (i = 0; i <= 10; i++) {
        for (j = 0; j <= 10; j++) {
            float fx = (float)i / 10.0f, fz = (float)j / 10.0f;
            for (int k = 0; k < 8; k++) {
                UT_ASSERT(scene3dFloodReach((uint8_t)(1u << k), fx, fz) <
                          reachAll);
            }
            /* The pour's edge needs no bow and is never further. */
            UT_ASSERT(scene3dFloodEdge(north, fx, fz) == fz);
        }
    }
    return 0;
}

/* A map of grass, every square live and in sight, with a river along row
 * 60 and a crater at (60, 61) beside it. */
static OverviewMap *floodMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
        om->tile[x][60] = RIVER;
    }
    om->tile[60][61] = CRATER;
    return om;
}

static Scene3dPlacement gFloodOut[FLOOD_OUT];

static void floodBuild(const OverviewMap *om, float dt) {
    scene3dEntitiesAdvance(dt);
    scene3dEntitiesBuild(gFloodOut, FLOOD_OUT, NULL, NULL, NULL, om, NULL);
}

static void floodSettle(const OverviewMap *om) {
    int i;
    for (i = 0; i < 8; i++) floodBuild(om, 0.2f);
}

static int floodCount(void) {
    float rows[SCENE3D_FLOODING_MAX * 3][4];
    return scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
}

/* A crater in sight beside a river that becomes river is played filling,
 * from the river's side, for SCENE3D_FLOOD_TIME and no longer; nothing at
 * high quality, nothing for a square already water when first seen, out of
 * sight, or with no water beside it. */
int run_scene3d_entities_crater_floods(void) {
    OverviewMap *om = floodMap();
    float rows[SCENE3D_FLOODING_MAX * 3][4];
    float lastFront = -1.0f;
    int i, n, frames = 0;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_ULTRA);

    scene3dEntitiesReset();
    floodSettle(om);
    UT_ASSERT(floodCount() == 0);
    om->tile[60][61] = RIVER;
    om->generation++;
    for (i = 0; i < 200; i++) {
        floodBuild(om, 0.05f);
        n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
        if (n == 0) break;
        UT_ASSERT(n == 1);
        UT_ASSERT(rows[0][0] == 60.0f && rows[0][1] == 61.0f);
        /* From the north, with the river along all three squares there. */
        UT_ASSERT((int)rows[0][2] ==
                  (int)(SCENE3D_FLOOD_NORTH +
                        256 * (SCENE3D_FLOOD_NORTH | SCENE3D_FLOOD_NORTH_EAST |
                               SCENE3D_FLOOD_NORTH_WEST)));
        UT_ASSERT(rows[1][0] >= lastFront);
        lastFront = rows[1][0];
        UT_ASSERT(fabsf(rows[2][3] - 0.05f * (float)frames) < 0.06f);
        frames++;
    }
    UT_ASSERT(frames >= 95 && frames <= 101);
    UT_ASSERT(lastFront == 1.0f);
    /* Fewer asked for gives fewer. */
    UT_ASSERT(scene3dEntitiesFloodingIn(NULL, rows, 0) == 0);

    /* Below ultra quality: nothing. */
    om->tile[60][61] = CRATER;
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    floodSettle(om);
    om->tile[60][61] = RIVER;
    om->generation++;
    for (i = 0; i < 20; i++) {
        floodBuild(om, 0.05f);
        UT_ASSERT(floodCount() == 0);
    }
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_ULTRA);

    /* Water already when first seen: nothing. */
    scene3dEntitiesReset();
    for (i = 0; i < 20; i++) {
        floodBuild(om, 0.05f);
        UT_ASSERT(floodCount() == 0);
    }

    /* Out of sight: nothing. */
    om->tile[60][61] = CRATER;
    scene3dEntitiesReset();
    om->flags[60][61] = OVERVIEW_F_LIVE;
    floodSettle(om);
    om->tile[60][61] = RIVER;
    om->generation++;
    for (i = 0; i < 20; i++) {
        floodBuild(om, 0.05f);
        UT_ASSERT(floodCount() == 0);
    }
    om->flags[60][61] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* No water beside it: simply water. */
    om->tile[60][70] = CRATER;
    scene3dEntitiesReset();
    floodSettle(om);
    om->tile[60][70] = RIVER;
    om->generation++;
    for (i = 0; i < 20; i++) {
        floodBuild(om, 0.05f);
        UT_ASSERT(floodCount() == 0);
    }

    /* A second crater south of the first, filling while the first still is:
     * it comes from the first, and the first is now open to it. */
    for (i = 0; i < MAP_ARRAY_SIZE; i++) om->tile[i][70] = GRASS;
    om->tile[60][61] = CRATER;
    om->tile[60][62] = CRATER;
    scene3dEntitiesReset();
    floodSettle(om);
    om->tile[60][61] = RIVER;
    om->generation++;
    for (i = 0; i < 10; i++) floodBuild(om, 0.05f);
    om->tile[60][62] = RIVER;
    om->generation++;
    for (i = 0; i < 10; i++) floodBuild(om, 0.05f);
    n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
    UT_ASSERT(n == 2);
    for (i = 0; i < n; i++) {
        int code = (int)rows[i * 3][2];
        if (rows[i * 3][1] == 61.0f) {
            UT_ASSERT((code & 255) ==
                      (int)(SCENE3D_FLOOD_NORTH | SCENE3D_FLOOD_SOUTH));
            UT_ASSERT(((code >> 8) & SCENE3D_FLOOD_SOUTH) != 0);
        } else {
            UT_ASSERT(rows[i * 3][1] == 62.0f);
            UT_ASSERT((code & 255) == (int)SCENE3D_FLOOD_NORTH);
        }
    }

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* A map for building the ground round craters filling: grass, a river along
 * row 20 and down column 40, deep sea along the map's edges, mines and
 * craters scattered round the craters, every square live and in sight. */
static OverviewMap *floodGroundMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
            if (x < 2 || y < 2 || x > 253 || y > 253) om->tile[x][y] = DEEP_SEA;
            if ((x * 7 + y * 3) % 11 == 0) om->flags[x][y] |= OVERVIEW_F_MINE;
            if ((x * 5 + y * 13) % 17 == 0) om->tile[x][y] = CRATER;
        }
        om->tile[x][20] = RIVER;
        om->tile[40][x] = RIVER;
    }
    return om;
}

/* How the marks on a mesh's normals (Craters filling with water in
 * scene3d_ground.h) come out: false where one is not a code the shaders
 * read. Counts the vertices of the ground as it was, and as it is now with
 * the crater's own water. */
static bool floodMarksRead(const Scene3dMesh *mesh, int *was, int *now) {
    uint32_t i;
    for (i = 0; i < mesh->vertCount; i++) {
        const float *n = mesh->verts[i].normal;
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        int code = (int)floorf(len / SCENE3D_GROUND_FLOOD_MARK) - 1;
        if (code < 0) continue;
        if (code >= SCENE3D_GROUND_FLOOD_ALWAYS + SCENE3D_GROUND_FLOOD_NOW) {
            return false;
        }
        if (code >= SCENE3D_GROUND_FLOOD_NOW) (*now)++;
        else (*was)++;
    }
    return true;
}

/* Chunks built round craters filling with water, in both looks: craters on
 * a chunk's edge and corner, at the map's edges and corners, beside deep
 * sea, in clusters, and more of them than the list holds. Every chunk
 * builds, every mark is one the shaders read, the ground as it was and as
 * it is now are both there round a crater, and a chunk with none round it
 * has no marks. */
int run_scene3d_ground_flood_chunks(void) {
    OverviewMap *om = floodGroundMap();
    static const uint8_t squares[][2] = {
        { 15, 21 }, { 16, 21 }, { 15, 22 }, { 16, 22 }, /* a chunk's edge */
        { 31, 21 }, { 32, 21 }, { 31, 19 }, { 32, 19 }, /* and corner */
        { 39, 31 }, { 41, 32 }, { 39, 32 }, { 41, 31 }, /* by the river */
        { 0, 0 }, { 255, 255 }, { 0, 255 }, { 2, 2 },   /* the map's edge */
        { 255, 0 }, { 128, 128 }, { 254, 1 }, { 1, 254 } };
    int count = (int)(sizeof(squares) / sizeof(squares[0]));
    Scene3dMesh mesh;
    int look, cx, cy, start;
    UT_ASSERT(om != NULL);
    scene3dMeshInit(&mesh);
    scene3dGroundSetDetail(true);
    for (look = 0; look < 2; look++) {
        scene3dGroundSetMiniature(look == 1);
        for (start = 0; start < count; start += 4) {
            int was = 0, now = 0;
            /* More than the list holds: the rest are left out. */
            scene3dGroundSetFloods(squares + start, count - start);
            for (cx = 0; cx < SCENE3D_CHUNKS_ACROSS; cx++) {
                for (cy = 0; cy < SCENE3D_CHUNKS_ACROSS; cy++) {
                    int f, round = 0;
                    for (f = start; f < count && f < start + SCENE3D_GROUND_FLOODS;
                         f++) {
                        int x = squares[f][0], y = squares[f][1];
                        if (x + 1 >= cx * 16 && x - 1 < cx * 16 + 16 &&
                            y + 1 >= cy * 16 && y - 1 < cy * 16 + 16) {
                            round++;
                        }
                    }
                    if (round == 0 && (cx + cy) % 5 != 0) continue;
                    UT_ASSERT(scene3dGroundBuildChunk(&mesh, om, NULL, NULL, cx,
                                                      cy));
                    {
                        int w = 0, n = 0;
                        UT_ASSERT(floodMarksRead(&mesh, &w, &n));
                        if (round == 0) UT_ASSERT(w == 0 && n == 0);
                        was += w;
                        now += n;
                    }
                }
            }
            UT_ASSERT(was > 0 && now > 0);
        }
    }
    scene3dGroundSetFloods(NULL, 0);
    scene3dGroundSetMiniature(false);
    /* With none: no marks anywhere. */
    UT_ASSERT(scene3dGroundBuildChunk(&mesh, om, NULL, NULL, 1, 1));
    {
        int w = 0, n = 0;
        UT_ASSERT(floodMarksRead(&mesh, &w, &n) && w == 0 && n == 0);
    }
    scene3dMeshFree(&mesh);
    free(om);
    return 0;
}

/* The ground builder's threads building the chunks round craters filling
 * while the list of them, the map under them and the look change between
 * one build and the next, as craters start and stop filling and shells and
 * mines change the ground round them: every build started finishes and
 * comes back whole, with only marks the shaders read. */
int run_scene3d_ground_flood_threads(void) {
    OverviewMap *om = floodGroundMap();
    Scene3dGroundBuilder *builder = scene3dGroundBuilderCreate(2);
    Scene3dMesh here;
    uint8_t list[SCENE3D_GROUND_FLOODS + 4][2];
    int round, started = 0, taken = 0, i;
    UT_ASSERT(om != NULL && builder != NULL);
    scene3dMeshInit(&here);
    scene3dGroundSetDetail(true);
    for (round = 0; round < 60; round++) {
        Scene3dGroundBuilt *built;
        int n = round % (SCENE3D_GROUND_FLOODS + 4);
        for (i = 0; i < n; i++) {
            list[i][0] = (uint8_t)(14 + (round + i * 3) % 6);
            list[i][1] = (uint8_t)(19 + (i * 5 + round) % 5);
        }
        scene3dGroundSetFloods((const uint8_t (*)[2])list, n);
        scene3dGroundSetMiniature((round / 7) % 2 == 1);
        /* The ground round them changes. */
        om->tile[14 + round % 6][22 + round % 3] =
            (uint8_t)(round % 3 == 0 ? CRATER : round % 3 == 1 ? GRASS : RUBBLE);
        om->flags[15 + round % 4][21] ^= OVERVIEW_F_MINE;
        for (i = 0; i < 4; i++) {
            if (scene3dGroundBuilderStart(builder, NULL, om, NULL, NULL,
                                          i % 2, 1, SCENE3D_GROUND_STYLE_PAINTED,
                                          true)) {
                started++;
            }
        }
        while ((built = scene3dGroundBuilderTake(builder)) != NULL) {
            int w = 0, nw = 0;
            UT_ASSERT(built->ok);
            UT_ASSERT(floodMarksRead(&built->mesh, &w, &nw));
            scene3dGroundBuilderGive(builder, built);
            taken++;
        }
    }
    while (scene3dGroundBuilderBusy(builder) > 0) {
        Scene3dGroundBuilt *built = scene3dGroundBuilderTake(builder);
        if (built != NULL) {
            UT_ASSERT(built->ok);
            scene3dGroundBuilderGive(builder, built);
            taken++;
        }
    }
    {
        Scene3dGroundBuilt *built;
        while ((built = scene3dGroundBuilderTake(builder)) != NULL) {
            UT_ASSERT(built->ok);
            scene3dGroundBuilderGive(builder, built);
            taken++;
        }
    }
    UT_ASSERT(started > 0 && taken == started);
    /* And on this thread. */
    UT_ASSERT(scene3dGroundBuildChunk(&here, om, NULL, NULL, 0, 1));
    scene3dGroundSetFloods(NULL, 0);
    scene3dGroundSetMiniature(false);
    scene3dGroundBuilderDestroy(builder);
    scene3dMeshFree(&here);
    free(om);
    return 0;
}


/* The mark a vertex's normal carries (Craters filling with water in
 * scene3d_ground.h): -1 for none, else the code with its band, as the
 * vertex shader reads it; *rest is what is left of the length. */
static int floodCodeOf(const Scene3dVertex *v, float *rest) {
    float len = sqrtf(v->normal[0] * v->normal[0] + v->normal[1] * v->normal[1] +
                      v->normal[2] * v->normal[2]);
    float marked = floorf(len / SCENE3D_GROUND_FLOOD_MARK);
    *rest = len - marked * SCENE3D_GROUND_FLOOD_MARK;
    if (len < SCENE3D_GROUND_FLOOD_MARK) {
        *rest = len;
        return -1;
    }
    return (int)marked - 1;
}

/* How many vertices of water (SCENE3D_MATERIAL_WATER in the normal's
 * length) the ground as it was marked `code` has. */
static int floodWaterIn(const Scene3dMesh *mesh, int code) {
    uint32_t i;
    int count = 0;
    for (i = 0; i < mesh->vertCount; i++) {
        const Scene3dVertex *v = &mesh->verts[i];
        float rest;
        if (floodCodeOf(v, &rest) == code && v->tag[0] < 0.0f &&
            rest > SCENE3D_GROUND_FLOOD_PAD + 1.5f &&
            rest < SCENE3D_GROUND_FLOOD_PAD + 2.5f) {
            count++;
        }
    }
    return count;
}

/* Chunks built round craters filling with water beside buildings, a road
 * and each other: what the shaders take for the ground as it was, as it is
 * now and a crater's own water is only ever what the ground builder built
 * for those squares, never a building beside them, and each triangle is
 * marked whole with one code. Two craters filling side by side are built as
 * they were in one world, so that their squares meet with no gap. Every mark reads back with room to spare on
 * either side, no other normal comes near one, a crater's own water lies on
 * its own square, and the same chunks built with no craters filling carry
 * no marks at all. */
int run_scene3d_ground_flood_owns(void) {
    OverviewMap *om = floodGroundMap();
    /* A chain of two beside the river, and one more by a block of houses. */
    static const uint8_t squares[][2] = { { 25, 21 }, { 25, 22 }, { 29, 24 } };
    Scene3dMesh mesh;
    int look, y, pass;
    UT_ASSERT(om != NULL);
    for (y = 18; y < 32; y++) {
        int x;
        for (x = 18; x < 32; x++) {
            if (om->tile[x][y] == CRATER) om->tile[x][y] = GRASS;
            om->flags[x][y] &= (uint8_t)~OVERVIEW_F_MINE;
        }
    }
    /* Houses west of the chain, whose east walls stand on the line between
       them and it, and round the third crater on its west and north. */
    for (y = 21; y < 25; y++) om->tile[24][y] = BUILDING;
    om->tile[28][23] = BUILDING;
    om->tile[28][24] = BUILDING;
    om->tile[29][23] = BUILDING;
    om->tile[28][25] = BUILDING;
    /* A road east of the chain, and water east of the third crater. */
    for (y = 21; y < 27; y++) om->tile[26][y] = ROAD;
    om->tile[30][24] = RIVER;
    om->tile[31][24] = RIVER;
    /* The craters have become river. */
    om->tile[25][21] = RIVER;
    om->tile[25][22] = RIVER;
    om->tile[29][24] = RIVER;
    scene3dMeshInit(&mesh);
    scene3dGroundSetDetail(true);
    for (look = 0; look < 2; look++) {
        scene3dGroundSetMiniature(look == 1);
        for (pass = 0; pass < 2; pass++) {
            uint32_t t, v;
            int band[4] = { 0, 0, 0, 0 }, tall = 0;
            scene3dGroundSetFloods(pass == 0 ? squares : NULL, pass == 0 ? 3 : 0);
            UT_ASSERT(scene3dGroundBuildChunk(&mesh, om, NULL, NULL, 1, 1));
            for (v = 0; v < mesh.vertCount; v++) {
                const Scene3dVertex *at = &mesh.verts[v];
                float rest;
                int code = floodCodeOf(at, &rest);
                if (code < 0) {
                    /* Nothing else comes near a mark. */
                    UT_ASSERT(rest < SCENE3D_GROUND_FLOOD_LONGEST);
                    if (at->pos[1] > 0.5f) tall++;
                    continue;
                }
                UT_ASSERT(pass == 0);
                UT_ASSERT(code < SCENE3D_GROUND_FLOOD_ALWAYS +
                                     SCENE3D_GROUND_FLOOD_NOW);
                /* Clear of both ends of the band it is read in. */
                UT_ASSERT(rest > SCENE3D_GROUND_FLOOD_PAD - 0.05f);
                UT_ASSERT(rest < SCENE3D_GROUND_FLOOD_PAD +
                                     SCENE3D_GROUND_FLOOD_LONGEST + 0.05f);
                band[code / SCENE3D_GROUND_FLOOD_NOW]++;
                /* Ground, never the houses' walls beside it. */
                UT_ASSERT(at->pos[1] < 0.5f);
                if (code >= SCENE3D_GROUND_FLOOD_OWN &&
                    code < SCENE3D_GROUND_FLOOD_ALWAYS) {
                    /* A crater's own water: on that crater's square, or on
                       land beside it that the new river's bank runs into,
                       never on water that was there before. */
                    int f, on = 0;
                    for (f = 0; f < 3; f++) {
                        if (at->pos[0] > squares[f][0] - 1.01f &&
                            at->pos[0] < squares[f][0] + 2.01f &&
                            at->pos[2] > squares[f][1] - 1.01f &&
                            at->pos[2] < squares[f][1] + 2.01f) {
                            on = 1;
                        }
                    }
                    UT_ASSERT(on);
                    UT_ASSERT(!(at->pos[0] > 30.01f && at->pos[0] < 31.99f &&
                                at->pos[2] > 24.01f && at->pos[2] < 24.99f));
                }
            }
            /* The houses are there, and none of them is marked. */
            UT_ASSERT(tall > 0);
            for (t = 0; t + 2 < mesh.indexCount; t += 3) {
                float rest;
                int a = floodCodeOf(&mesh.verts[mesh.indices[t]], &rest);
                int b = floodCodeOf(&mesh.verts[mesh.indices[t + 1]], &rest);
                int c = floodCodeOf(&mesh.verts[mesh.indices[t + 2]], &rest);
                UT_ASSERT(mesh.indices[t] < mesh.vertCount &&
                          mesh.indices[t + 1] < mesh.vertCount &&
                          mesh.indices[t + 2] < mesh.vertCount);
                /* One triangle, one code: drawn whole as one layer. */
                UT_ASSERT(a == b && b == c);
            }
            if (pass == 0) {
                /* The river beside the third crater is drawn always. */
                UT_ASSERT(band[0] > 0 && band[1] > 0 && band[2] > 0 &&
                          band[3] > 0);
                /* The two craters of the chain are built as they were in one
                   world, each with the other a crater too, so that their
                   squares meet with no gap: the second, with no water
                   beside it then, holds none as it was. */
                UT_ASSERT(floodWaterIn(&mesh,
                                       SCENE3D_GROUND_FLOOD_CODE(25, 22, 0, 0)) ==
                          0);
            }
        }
    }
    scene3dGroundSetFloods(NULL, 0);
    scene3dGroundSetMiniature(false);
    scene3dMeshFree(&mesh);
    free(om);
    return 0;
}

/* The height a chunk's mesh gives the painted ground's surface at the point
 * (x, z): the first vertex of ground found there, or NAN for none. */
static float floodMeshHeight(const Scene3dMesh *mesh, float x, float z) {
    uint32_t i;
    for (i = 0; i < mesh->vertCount; i++) {
        const Scene3dVertex *v = &mesh->verts[i];
        if (v->tag[0] != SCENE3D_MATERIAL_GROUND) continue;
        if (fabsf(v->pos[0] - x) < 1e-4f && fabsf(v->pos[2] - z) < 1e-4f) {
            return v->pos[1];
        }
    }
    return NAN;
}

/* Whether every vertex of ground both meshes have on the line x = lineX
 * (between z0 and z1) lies at exactly one height in both, and there is at
 * least one. */
static bool floodSameAlong(const Scene3dMesh *a, const Scene3dMesh *b,
                           float lineX, float z0, float z1) {
    uint32_t i;
    int found = 0;
    for (i = 0; i < a->vertCount; i++) {
        const Scene3dVertex *v = &a->verts[i];
        float y;
        if (v->tag[0] != SCENE3D_MATERIAL_GROUND ||
            fabsf(v->pos[0] - lineX) > 1e-5f || v->pos[2] < z0 ||
            v->pos[2] > z1) {
            continue;
        }
        y = floodMeshHeight(b, v->pos[0], v->pos[2]);
        if (isnan(y) || y != v->pos[1]) return false;
        found++;
    }
    return found > 0;
}

/* How craters join (softEval in scene3d_ground.c): a crater by itself is a
 * hollow with a bank to the ground all round; craters that share an edge
 * are one hollow, their bed running across the edge at one depth with no
 * rim; a crater beside water has no bank on that side but a low sill just
 * over the water's surface; craters that touch only at a corner stay apart.
 * Two joined craters either side of a chunk's edge have the same points
 * along it in both chunks, at the same heights, and the ground round them
 * reads the same through a view's record as the mesh is built. */
int run_scene3d_ground_crater_joins(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    Scene3dGroundSeen *seen = calloc(1, sizeof(*seen));
    Scene3dMesh west, east;
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    const float bed = SCENE3D_RIVER_LEVEL - SCENE3D_RIVER_DEPTH;
    int x, y, look;
    UT_ASSERT(om != NULL && seen != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    om->tile[20][20] = CRATER;                          /* by itself */
    om->tile[15][24] = CRATER;                          /* across a chunk */
    om->tile[16][24] = CRATER;
    om->tile[17][24] = CRATER;
    for (x = 18; x < 30; x++) om->tile[x][28] = RIVER;  /* beside water */
    om->tile[22][29] = CRATER;
    om->tile[25][20] = CRATER;                          /* corner to corner */
    om->tile[26][21] = CRATER;
    for (x = 20; x < 23; x++) {                         /* a block of four */
        for (y = 23; y < 25; y++) om->tile[x][y] = CRATER;
    }
    scene3dGroundSeenReset(seen);
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundSync(seen, om, dirty);
    scene3dMeshInit(&west);
    scene3dMeshInit(&east);
    for (look = 0; look < 2; look++) {
        float y0, y1;
        scene3dGroundSetMiniature(look == 1);
        UT_ASSERT(scene3dGroundBuildChunk(&west, om, NULL, NULL, 0, 1));
        UT_ASSERT(scene3dGroundBuildChunk(&east, om, NULL, NULL, 1, 1));
        if (look == 0) {
            /* By itself: the bed in the middle, a bank on every side up to
               the ground beyond it. */
            UT_ASSERT(fabsf(floodMeshHeight(&east, 20.5f, 20.5f) - bed) < 0.01f);
            UT_ASSERT(floodMeshHeight(&east, 20.5f, 20.0f) > bed + 0.05f);
            UT_ASSERT(floodMeshHeight(&east, 21.0f, 20.5f) > bed + 0.05f);
            UT_ASSERT(floodMeshHeight(&east, 20.5f, 19.5f) > -0.02f);
            UT_ASSERT(floodMeshHeight(&east, 21.5f, 20.5f) > -0.02f);
            /* A block of four: one bed across its inner edges and middle. */
            UT_ASSERT(fabsf(floodMeshHeight(&east, 21.0f, 24.0f) - bed) < 0.01f);
            UT_ASSERT(fabsf(floodMeshHeight(&east, 21.0f, 23.5f) - bed) < 0.01f);
            UT_ASSERT(fabsf(floodMeshHeight(&east, 22.0f, 24.0f) - bed) < 0.01f);
            UT_ASSERT(floodMeshHeight(&east, 20.0f, 24.0f) > bed + 0.05f);
            /* Beside water: the sill along the edge, just over the water,
               and the river's bed beyond it. */
            y0 = floodMeshHeight(&east, 22.5f, 29.0f);
            UT_ASSERT(y0 > SCENE3D_RIVER_LEVEL + 0.03f && y0 < SCENE3D_RIVER_LEVEL + 0.08f);
            UT_ASSERT(floodMeshHeight(&east, 22.5f, 28.5f) < SCENE3D_RIVER_LEVEL);
            UT_ASSERT(fabsf(floodMeshHeight(&east, 22.5f, 29.5f) - bed) < 0.01f);
            /* Corner to corner: apart, their shared corner at the ground. */
            UT_ASSERT(floodMeshHeight(&east, 26.0f, 21.0f) > -0.05f);
        }
        /* Across the chunk's edge: one bed, and the same points along it. */
        y0 = floodMeshHeight(&west, 16.0f, 24.5f);
        y1 = floodMeshHeight(&east, 16.0f, 24.5f);
        UT_ASSERT(!isnan(y0) && y0 == y1);
        if (look == 0) UT_ASSERT(fabsf(y0 - bed) < 0.01f);
        UT_ASSERT(floodSameAlong(&west, &east, 16.0f, 23.0f, 26.0f));
        UT_ASSERT(floodSameAlong(&east, &west, 16.0f, 23.0f, 26.0f));
        /* The surface as a view's record reads it is the mesh's. */
        if (look == 0) {
            UT_ASSERT(fabsf(scene3dGroundHeightAtIn(seen, NULL, 20.5f, 20.5f) -
                            floodMeshHeight(&east, 20.5f, 20.5f)) < 1e-4f);
            UT_ASSERT(fabsf(scene3dGroundHeightAtIn(seen, NULL, 16.0f, 24.5f) -
                            y0) < 1e-4f);
        }
    }
    scene3dGroundSetMiniature(false);
    scene3dMeshFree(&west);
    scene3dMeshFree(&east);
    free(seen);
    free(om);
    return 0;
}

/* Round a crater filling with water, the ground as it was and as it is now
 * are built with the same points, and each point's lift (Craters filling
 * with water in scene3d_ground.h) takes it onto the other's: the drawer can
 * move the one to the other with no gap between them. */
int run_scene3d_ground_flood_lifts(void) {
    OverviewMap *om = floodGroundMap();
    static const uint8_t squares[][2] = { { 25, 21 }, { 25, 22 } };
    Scene3dMesh mesh;
    int look, matched = 0, lifted = 0;
    uint32_t i, j;
    UT_ASSERT(om != NULL);
    for (i = 18; i < 32; i++) {
        for (j = 18; j < 32; j++) {
            if (om->tile[i][j] == CRATER) om->tile[i][j] = GRASS;
        }
    }
    om->tile[25][23] = CRATER; /* a crater still dry, beside the second */
    om->tile[25][21] = RIVER;
    om->tile[25][22] = RIVER;
    scene3dMeshInit(&mesh);
    for (look = 0; look < 2; look++) {
        scene3dGroundSetMiniature(look == 1);
        scene3dGroundSetFloods(squares, 2);
        UT_ASSERT(scene3dGroundBuildChunk(&mesh, om, NULL, NULL, 1, 1));
        for (i = 0; i < mesh.vertCount; i++) {
            const Scene3dVertex *a = &mesh.verts[i];
            float rest, liftA = 0.0f;
            int code = floodCodeOf(a, &rest);
            if (code < 0 || code >= SCENE3D_GROUND_FLOOD_NOW ||
                a->tag[0] != SCENE3D_MATERIAL_GROUND) {
                continue;
            }
            /* A vertex of the ground as it was: find the ground as it is now
               at the same point. */
            if (a->tag[1] >= SCENE3D_GROUND_FLOOD_LIFT_STEP * 0.5f) {
                float q = floorf(a->tag[1] / SCENE3D_GROUND_FLOOD_LIFT_STEP);
                liftA = (q - (float)SCENE3D_GROUND_FLOOD_LIFT_ZERO) /
                        SCENE3D_GROUND_FLOOD_LIFT_UNIT;
                lifted++;
            }
            for (j = 0; j < mesh.vertCount; j++) {
                const Scene3dVertex *b = &mesh.verts[j];
                float restB, liftB = 0.0f;
                int codeB = floodCodeOf(b, &restB);
                if (codeB < SCENE3D_GROUND_FLOOD_NOW ||
                    codeB >= SCENE3D_GROUND_FLOOD_OWN ||
                    codeB - SCENE3D_GROUND_FLOOD_NOW != code ||
                    b->tag[0] != SCENE3D_MATERIAL_GROUND ||
                    fabsf(b->pos[0] - a->pos[0]) > 1e-5f ||
                    fabsf(b->pos[2] - a->pos[2]) > 1e-5f) {
                    continue;
                }
                if (b->tag[1] >= SCENE3D_GROUND_FLOOD_LIFT_STEP * 0.5f) {
                    float q = floorf(b->tag[1] / SCENE3D_GROUND_FLOOD_LIFT_STEP);
                    liftB = (q - (float)SCENE3D_GROUND_FLOOD_LIFT_ZERO) /
                            SCENE3D_GROUND_FLOOD_LIFT_UNIT;
                }
                /* As it was, lifted, is as it is now; and back. */
                UT_ASSERT(fabsf(a->pos[1] + liftA - b->pos[1]) < 0.0015f);
                UT_ASSERT(fabsf(b->pos[1] + liftB - a->pos[1]) < 0.0015f);
                matched++;
                break;
            }
        }
    }
    UT_ASSERT(matched > 100 && lifted > 10);
    scene3dGroundSetFloods(NULL, 0);
    scene3dGroundSetMiniature(false);
    scene3dMeshFree(&mesh);
    free(om);
    return 0;
}
