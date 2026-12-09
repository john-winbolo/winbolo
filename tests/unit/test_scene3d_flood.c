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

/* The amounts at a point by how long ago the water reached it: dry before,
 * low over the bed as it comes, rising past the river's level a little and
 * back, the ground moving and giving way on time, and at rest from
 * SCENE3D_FLOOD_SETTLE on. */
int run_scene3d_flood_local(void) {
    Scene3dFloodLocal l;
    float t, most = 0.0f, lastShape = -1.0f;
    bool wasNow = false;

    UT_ASSERT(scene3dFloodLocalAt(-1.0f, &l));
    UT_ASSERT(!l.wet && l.foam == 0.0f && l.shape == 0.0f && !l.now);
    UT_ASSERT(scene3dFloodLocalAt(0.0f, &l));
    UT_ASSERT(l.wet && fabsf(l.fill - SCENE3D_FLOOD_POOL) < 1e-5f);
    UT_ASSERT(l.foam == 1.0f && l.chop == 1.0f && !l.now);
    UT_ASSERT(!scene3dFloodLocalAt(SCENE3D_FLOOD_SETTLE, &l));
    UT_ASSERT(l.wet && l.fill == 1.0f && l.drop == 0.0f && l.foam == 0.0f &&
              l.shape == 1.0f && l.now && l.chop == 0.0f);
    UT_ASSERT(!scene3dFloodLocalAt(SCENE3D_FLOOD_SETTLE + 40.0f, &l));
    for (t = -1.0f; t < SCENE3D_FLOOD_SETTLE; t += 0.01f) {
        UT_ASSERT(scene3dFloodLocalAt(t, &l));
        UT_ASSERT(l.shape >= lastShape && l.shape >= 0.0f && l.shape <= 1.0f);
        lastShape = l.shape;
        if (t <= -SCENE3D_FLOOD_SHAPE_LEAD) UT_ASSERT(l.shape == 0.0f);
        if (t >= SCENE3D_FLOOD_SHAPE_LAG) UT_ASSERT(l.shape == 1.0f);
        /* The ground as it is now, once shown, stays. */
        /* How far the shaders move each layer, off a road and on one: on
           a road whose look changes neither moves. */
        UT_ASSERT(scene3dFloodShapeAt(t, 0.0f, false) == l.shape);
        UT_ASSERT(scene3dFloodShapeAt(t, 0.0f, true) == 1.0f - l.shape);
        UT_ASSERT(scene3dFloodShapeAt(t, 1.0f, false) == 0.0f);
        UT_ASSERT(scene3dFloodShapeAt(t, 1.0f, true) == 0.0f);
        if (wasNow) UT_ASSERT(l.now);
        wasNow = l.now;
        UT_ASSERT(l.now == (t >= SCENE3D_FLOOD_NEW_AT));
        if (t < 0.0f) continue;
        UT_ASSERT(l.wet);
        UT_ASSERT(fabsf(l.drop - (1.0f - l.fill) * SCENE3D_FLOOD_FILL_DEPTH) <
                  1e-5f);
        UT_ASSERT(l.fill >= SCENE3D_FLOOD_POOL - 1e-5f);
        if (l.fill > most) most = l.fill;
        UT_ASSERT(l.foam >= 0.0f && l.foam <= 1.0f);
        UT_ASSERT(l.chop >= 0.0f && l.chop <= 1.0f);
        if (t >= SCENE3D_FLOOD_FOAM_TIME) UT_ASSERT(l.foam == 0.0f);
    }
    /* Filled in about a second, a little past the river's level, never over
       the land round it. */
    UT_ASSERT(scene3dFloodLocalAt(1.2f, &l) && l.fill > 0.9f);
    UT_ASSERT(most > 1.0f && (most - 1.0f) * SCENE3D_FLOOD_FILL_DEPTH < 0.05f);
    /* At rest just before the end, so the square is drawn as river when it
       stops. */
    UT_ASSERT(scene3dFloodLocalAt(SCENE3D_FLOOD_SETTLE - 0.001f, &l));
    UT_ASSERT(fabsf(l.drop) < 1e-4f && l.foam == 0.0f && l.chop == 0.0f &&
              l.shape == 1.0f && l.now);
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

/* A square filling for the times' tests: a crater in a trench running
 * north to south, water or craters north and south of it and land either
 * side. */
static Scene3dFloodSquare floodSq(int x, int y, float born, float speed,
                                  uint8_t sides) {
    Scene3dFloodSquare q;
    memset(&q, 0, sizeof q);
    q.x = x;
    q.y = y;
    q.born = born;
    q.speed = speed;
    q.sides = sides;
    q.basin = SCENE3D_FLOOD_NORTH | SCENE3D_FLOOD_SOUTH;
    return q;
}

/* Whether every point two squares share has one time in both. */
static bool floodShared(const Scene3dFloodSquare *sq, int n,
                        const float time[][9]) {
    int a, b, p, q;
    for (a = 0; a < n; a++) {
        for (b = 0; b < n; b++) {
            if (abs(sq[a].x - sq[b].x) + abs(sq[a].y - sq[b].y) != 1) continue;
            for (p = 0; p < 9; p++) {
                for (q = 0; q < 9; q++) {
                    if (2 * sq[a].x + p / 3 == 2 * sq[b].x + q / 3 &&
                        2 * sq[a].y + p % 3 == 2 * sq[b].y + q % 3 &&
                        time[a][p] != time[b][q]) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

/* When the water reaches each point: at the turn along the side that was
 * water, then on along the bed at the square's speed, the bank a little
 * after the bed's middle; one time at every point squares of a body share,
 * so that the front is one line across them; never a point before every
 * square it lies on has turned, nor before the front could have run there
 * from a side that was water; squares meeting only at a corner are two
 * bodies; and blended between the nine. */
int run_scene3d_flood_times(void) {
    Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX];
    float time[SCENE3D_FLOODING_MAX][9];
    float lag = SCENE3D_FLOOD_BANK_LAG / SCENE3D_FLOOD_SPEED;
    int i, p;

    /* One square, water to the north. */
    sq[0] = floodSq(10, 10, 2.0f, 1.0f, SCENE3D_FLOOD_NORTH);
    scene3dFloodTimes(sq, 1, time);
    UT_ASSERT(fabsf(time[0][1 * 3 + 0] - 2.0f) < 1e-5f);
    UT_ASSERT(fabsf(time[0][0 * 3 + 0] - (2.0f + lag)) < 1e-5f);
    UT_ASSERT(fabsf(time[0][1 * 3 + 1] - 2.5f) < 1e-5f);
    UT_ASSERT(fabsf(time[0][1 * 3 + 2] - 3.0f) < 1e-5f);
    UT_ASSERT(fabsf(time[0][2 * 3 + 2] - (3.0f + lag)) < 1e-5f);
    {
        float end[1];
        scene3dFloodEnds(sq, 1, (const float (*)[9])time, end);
        UT_ASSERT(fabsf(end[0] - (3.0f + lag + SCENE3D_FLOOD_SETTLE)) < 1e-5f);
    }
    /* Blended: the nine themselves at their points, and between. */
    UT_ASSERT(fabsf(scene3dFloodTimeAt(time[0], 0.5f, 0.5f) - 2.5f) < 1e-5f);
    UT_ASSERT(fabsf(scene3dFloodTimeAt(time[0], 0.5f, 0.25f) - 2.25f) < 1e-5f);
    UT_ASSERT(fabsf(scene3dFloodTimeAt(time[0], 1.0f, 1.0f) - time[0][8]) <
              1e-5f);

    /* A row of four going south from the water, each turning 0.3 seconds
       after the one before, at speeds of their own: one front. */
    for (i = 0; i < 4; i++) {
        sq[i] = floodSq(10, 10 + i, 1.0f + 0.3f * (float)i,
                        i == 0 ? SCENE3D_FLOOD_SPEED
                               : scene3dFloodSpeedAfter(1.5f, 0.3f),
                        i == 0 ? SCENE3D_FLOOD_NORTH : 0);
    }
    scene3dFloodTimes(sq, 4, time);
    UT_ASSERT(floodShared(sq, 4, (const float (*)[9])time));
    for (i = 0; i < 4; i++) {
        int body[4];
        scene3dFloodBodies(sq, 4, body);
        UT_ASSERT(body[i] == 0);
        for (p = 0; p < 9; p++) {
            float from = (float)(i * 2 + p % 3) * 0.5f; /* south of the water */
            UT_ASSERT(time[i][p] < SCENE3D_FLOOD_NEVER);
            /* Never before its own square turned. */
            UT_ASSERT(time[i][p] >= sq[i].born - 1e-5f);
            /* Nor before the front could run there at the most speed. */
            UT_ASSERT(time[i][p] >= sq[0].born +
                                        from / SCENE3D_FLOOD_SPEED_MOST - 1e-4f);
        }
        if (i > 0) UT_ASSERT(time[i][4] > time[i - 1][4]);
    }
    /* With the squares turning faster than the front runs, it never waits:
       the second square's middle is reached half a square past the first's
       south side at its own speed. */
    UT_ASSERT(fabsf(time[1][4] - (time[0][1 * 3 + 2] + 0.5f / sq[1].speed)) <
              1e-4f);

    /* Corner to corner: two bodies. */
    sq[0] = floodSq(10, 10, 0.0f, 1.0f, SCENE3D_FLOOD_NORTH);
    sq[1] = floodSq(11, 11, 0.0f, 1.0f, 0);
    {
        int body[2];
        scene3dFloodBodies(sq, 2, body);
        UT_ASSERT(body[0] == 0 && body[1] == 1);
    }
    scene3dFloodTimes(sq, 2, time);
    /* The second, with no water it can see, fills from its middle when it
       turns. */
    UT_ASSERT(time[1][4] == 0.0f);

    /* A plus and a two by two basin, water on two sides: every point
       reached, one time on every shared point. */
    sq[0] = floodSq(20, 20, 0.0f, 1.3f, SCENE3D_FLOOD_NORTH);
    sq[1] = floodSq(20, 21, 0.3f, 1.6f, 0);
    sq[2] = floodSq(19, 21, 0.6f, 1.6f, 0);
    sq[3] = floodSq(21, 21, 0.6f, 1.6f, 0);
    sq[4] = floodSq(20, 22, 0.6f, 1.6f, 0);
    sq[5] = floodSq(40, 40, 0.0f, 1.3f, SCENE3D_FLOOD_NORTH);
    sq[6] = floodSq(41, 40, 0.0f, 1.3f, SCENE3D_FLOOD_EAST | SCENE3D_FLOOD_NORTH);
    sq[7] = floodSq(41, 41, 0.3f, 1.3f, SCENE3D_FLOOD_EAST);
    scene3dFloodTimes(sq, 8, time);
    UT_ASSERT(floodShared(sq, 8, (const float (*)[9])time));
    {
        int body[8];
        scene3dFloodBodies(sq, 8, body);
        for (i = 0; i < 8; i++) UT_ASSERT(body[i] == (i < 5 ? 0 : 5));
    }
    for (i = 0; i < 8; i++) {
        for (p = 0; p < 9; p++) {
            UT_ASSERT(time[i][p] < 10.0f && time[i][p] >= sq[i].born - 1e-5f);
        }
    }
    return 0;
}

/* A front that has had to stop at the edge of a crater that has not turned
 * sets off again from that edge when it turns: the points of that edge are
 * reached at the turn, the new square's points after it at its speed, and
 * the square behind keeps the times it had. A square that turns before the
 * front gets there changes nothing the front has already reached: it runs straight
 * on. */
int run_scene3d_flood_resume(void) {
    Scene3dFloodSquare sq[2];
    float alone[2][9], both[2][9], early[2][9];
    int p;

    sq[0] = floodSq(10, 10, 0.0f, 1.0f, SCENE3D_FLOOD_NORTH);
    scene3dFloodTimes(sq, 1, alone);
    /* The square south turns five seconds later, long after the front got
       to the edge between them. */
    sq[1] = floodSq(10, 11, 5.0f, 0.8f, 0);
    scene3dFloodTimes(sq, 2, both);
    UT_ASSERT(alone[0][1 * 3 + 2] < 2.0f);
    UT_ASSERT(fabsf(both[0][1 * 3 + 2] - 5.0f) < 1e-5f);
    UT_ASSERT(fabsf(both[0][0 * 3 + 2] -
                    (5.0f + SCENE3D_FLOOD_BANK_LAG / SCENE3D_FLOOD_SPEED)) <
              1e-5f);
    UT_ASSERT(both[1][1 * 3 + 0] == both[0][1 * 3 + 2]);
    UT_ASSERT(fabsf(both[1][4] - (5.0f + 0.5f / 0.8f)) < 1e-5f);
    for (p = 0; p < 9; p++) {
        UT_ASSERT(both[1][p] >= 5.0f - 1e-5f);
        /* Behind the edge, nothing it had already reached changes. */
        if (p % 3 < 2) UT_ASSERT(both[0][p] == alone[0][p]);
    }
    /* Turning before the front gets there: the front is not held. */
    sq[1].born = 0.2f;
    scene3dFloodTimes(sq, 2, early);
    for (p = 0; p < 9; p++) UT_ASSERT(early[0][p] == alone[0][p]);
    UT_ASSERT(fabsf(early[1][4] - (alone[0][1 * 3 + 2] + 0.5f / 0.8f)) < 1e-5f);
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
    float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
    return scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
}

/* The nine times a row gives (scene3dEntitiesFloodingIn), from now. */
static float floodWhen(float (*rows)[4], int k, int p) {
    return rows[k * SCENE3D_FLOOD_ROWS + 1 + p / 4][p % 4];
}

/* A crater in sight beside a river that becomes river is played filling,
 * from the river's side, until its water has settled and no longer; nothing
 * at high quality, nothing for a square already water when first seen, out
 * of sight, or with no water beside it; a second crater filling beside one
 * still filling is one body with it, its water coming from that one and
 * never before it turned. */
int run_scene3d_entities_crater_floods(void) {
    OverviewMap *om = floodMap();
    float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
    float lastAge = -1.0f, end = 0.0f;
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
        /* From the north. */
        UT_ASSERT(((int)rows[0][2] & 255) == (int)SCENE3D_FLOOD_NORTH);
        /* The north side's middle reached as it turned. */
        UT_ASSERT(fabsf(floodWhen(rows, 0, 1 * 3 + 0) + rows[3][3]) < 1e-4f);
        UT_ASSERT(rows[3][3] > lastAge);
        lastAge = rows[3][3];
        if (frames == 0) end = rows[3][2];
        UT_ASSERT(fabsf(rows[3][2] - (end - 0.05f * (float)frames)) < 1e-3f);
        frames++;
    }
    /* It plays until SCENE3D_FLOOD_SETTLE after the far side is reached. */
    UT_ASSERT(end > SCENE3D_FLOOD_SETTLE + 0.5f && end < SCENE3D_FLOOD_SETTLE + 1.5f);
    UT_ASSERT(abs(frames - (int)(end / 0.05f + 0.5f)) <= 2);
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
     * one body, its water coming from the first along the edge they share,
     * at one time either side of it, never before it turned; the first's
     * own sides are what they were. */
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
    {
        int first = rows[0][1] == 61.0f ? 0 : 1, second = 1 - first, p;
        UT_ASSERT(rows[first * SCENE3D_FLOOD_ROWS][1] == 61.0f);
        UT_ASSERT(rows[second * SCENE3D_FLOOD_ROWS][1] == 62.0f);
        UT_ASSERT(((int)rows[first * SCENE3D_FLOOD_ROWS][2] & 255) ==
                  (int)SCENE3D_FLOOD_NORTH);
        UT_ASSERT(((int)rows[second * SCENE3D_FLOOD_ROWS][2] & 255) == 0);
        for (p = 0; p < 3; p++) {
            UT_ASSERT(floodWhen(rows, first, p * 3 + 2) ==
                      floodWhen(rows, second, p * 3 + 0));
        }
        for (p = 0; p < 9; p++) {
            UT_ASSERT(floodWhen(rows, second, p) >=
                      -rows[second * SCENE3D_FLOOD_ROWS + 3][3] - 1e-4f);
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
        /* And the squares seen filling, now these, now none. */
        scene3dGroundSetFresh((const uint8_t (*)[2])list, round % 3 == 0 ? 0 : n);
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
    scene3dGroundSetFresh(NULL, 0);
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

/* Adds a vertex at (x, z) to mesh: of water, its material in its normal's
 * length, or of the painted ground, its material in its tag. */
static void floodCopyVertex(Scene3dMesh *mesh, float x, float z, bool water) {
    Scene3dVertex *v = &mesh->verts[mesh->vertCount++];
    memset(v, 0, sizeof(*v));
    v->pos[0] = x;
    v->pos[2] = z;
    v->normal[1] = water ? SCENE3D_MATERIAL_WATER : 1.0f;
    v->tag[0] = water ? SCENE3D_TAG_NONE : SCENE3D_MATERIAL_GROUND;
    v->rgba[3] = 255;
}

static void floodCopyTri(Scene3dMesh *mesh, uint32_t a, uint32_t b,
                         uint32_t c) {
    mesh->indices[mesh->indexCount++] = a;
    mesh->indices[mesh->indexCount++] = b;
    mesh->indices[mesh->indexCount++] = c;
}

/* Whether vertex v carries a lift (Craters filling with water in
 * scene3d_ground.h). */
static bool floodCopyLifted(const Scene3dVertex *v) {
    return v->tag[1] >= SCENE3D_GROUND_FLOOD_LIFT_STEP * 0.5f;
}

/* A vertex of a square's build round a crater filling with water that two
 * triangles marked differently share is copied for one of them, and the
 * copy is lifted from the ground as it was to the ground as it is now when
 * it is marked as the ground, and not otherwise, exactly as a vertex of its
 * own at the same point would be: a vertex of the crater's own water that
 * a triangle of ground shares is copied for the ground, lifted; a vertex of
 * the surface of a forest beside it that something standing on the surface
 * shares is copied for that, not lifted. */
int run_scene3d_ground_flood_copies(void) {
    OverviewMap *om = floodGroundMap();
    Scene3dMesh mesh;
    const float px = 24.1f, pz = 24.5f;   /* a point on the crater's bank */
    const float fx = 25.05f, fz = 24.5f;  /* the forest's, by the crater */
    int x, y;
    UT_ASSERT(om != NULL);
    for (x = 18; x < 32; x++) {
        for (y = 18; y < 32; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] &= (uint8_t)~OVERVIEW_F_MINE;
        }
    }
    om->tile[24][24] = RIVER; /* the crater, filled */
    om->tile[23][24] = RIVER; /* the water it filled from */
    om->tile[25][24] = FOREST;
    scene3dGroundSetMiniature(false);
    scene3dMeshInit(&mesh);

    /* The crater's own square: water sharing its vertex 1 with ground, and
       a triangle of ground with a vertex of its own at the same point. */
    UT_ASSERT(scene3dMeshReserve(&mesh, 8, 9));
    floodCopyVertex(&mesh, 24.5f, 24.2f, true);  /* 0 */
    floodCopyVertex(&mesh, px, pz, false);       /* 1 */
    floodCopyVertex(&mesh, 24.5f, 24.8f, true);  /* 2 */
    floodCopyVertex(&mesh, 24.0f, 24.2f, false); /* 3 */
    floodCopyVertex(&mesh, 24.0f, 24.8f, false); /* 4 */
    floodCopyVertex(&mesh, px, pz, false);       /* 5 */
    floodCopyVertex(&mesh, 24.0f, 24.1f, false); /* 6 */
    floodCopyVertex(&mesh, 24.0f, 24.9f, false); /* 7 */
    floodCopyTri(&mesh, 0, 1, 2);
    floodCopyTri(&mesh, 1, 3, 4);
    floodCopyTri(&mesh, 5, 6, 7);
    UT_ASSERT(scene3dGroundFloodMarkForTest(&mesh, om, 24, 24, 24, 24, 0, 0,
                                            0, 0));
    /* The ground's triangle has a copy of its own, past the build. */
    UT_ASSERT(mesh.vertCount == 9);
    UT_ASSERT(mesh.indices[0] == 0 && mesh.indices[1] == 1);
    UT_ASSERT(mesh.indices[3] == 8);
    UT_ASSERT(mesh.verts[8].pos[0] == px && mesh.verts[8].pos[2] == pz);
    /* The point moves, and the copy moves with the ground beside it. */
    UT_ASSERT(floodCopyLifted(&mesh.verts[5]));
    UT_ASSERT(mesh.verts[8].tag[1] == mesh.verts[5].tag[1]);
    UT_ASSERT(!floodCopyLifted(&mesh.verts[1]));

    /* A forest beside it, whose surface alone is built again: something
       standing on the surface shares its vertex 1. */
    scene3dMeshClear(&mesh);
    UT_ASSERT(scene3dMeshReserve(&mesh, 8, 9));
    floodCopyVertex(&mesh, fx, 24.2f, false);    /* 0 */
    floodCopyVertex(&mesh, fx, fz, false);       /* 1 */
    floodCopyVertex(&mesh, 25.5f, 24.5f, false); /* 2 */
    floodCopyVertex(&mesh, fx, fz, false);       /* 3 */
    floodCopyVertex(&mesh, 25.5f, 24.2f, false); /* 4 */
    floodCopyVertex(&mesh, 25.5f, 24.8f, false); /* 5 */
    floodCopyVertex(&mesh, 25.3f, 24.4f, false); /* 6 */
    floodCopyVertex(&mesh, 25.3f, 24.6f, false); /* 7 */
    floodCopyTri(&mesh, 0, 1, 2);
    floodCopyTri(&mesh, 3, 4, 5);
    floodCopyTri(&mesh, 1, 6, 7);
    UT_ASSERT(scene3dGroundFloodMarkForTest(&mesh, om, 24, 24, 25, 24, 0, 0,
                                            0, 6));
    UT_ASSERT(mesh.vertCount == 9);
    UT_ASSERT(mesh.indices[6] == 8);
    UT_ASSERT(mesh.verts[8].pos[0] == fx && mesh.verts[8].pos[2] == fz);
    /* The surface moves; what stands on it, and so the copy, does not. */
    UT_ASSERT(floodCopyLifted(&mesh.verts[1]) && floodCopyLifted(&mesh.verts[3]));
    UT_ASSERT(mesh.verts[1].tag[1] == mesh.verts[3].tag[1]);
    UT_ASSERT(mesh.verts[8].tag[1] == 0.0f);

    scene3dMeshFree(&mesh);
    free(om);
    return 0;
}

/* Syncs a view's record to a map of grass with water at (wx, wy) and
 * craters at (ax, ay) and (bx, by), then to the same map with both craters
 * become river at once, and says which of the two the record notes as
 * filling with water: 1 for the first, 2 for the second, 3 for both. */
static int floodNoteBoth(int wx, int wy, int ax, int ay, int bx, int by) {
    OverviewMap *om = floodGroundMap();
    Scene3dGroundSeen *seen = calloc(1, sizeof(*seen));
    uint8_t dirty[SCENE3D_CHUNK_COUNT];
    int x, y, i, got = 0;
    if (om == NULL || seen == NULL) {
        free(om);
        free(seen);
        return -1;
    }
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    om->tile[wx][wy] = RIVER;
    om->tile[ax][ay] = CRATER;
    om->tile[bx][by] = CRATER;
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetFloods(seen, true);
    memset(dirty, 0, sizeof(dirty));
    scene3dGroundSync(seen, om, dirty);
    om->tile[ax][ay] = RIVER;
    om->tile[bx][by] = RIVER;
    scene3dGroundSync(seen, om, dirty);
    for (i = 0; i < seen->floodCount; i++) {
        if (seen->flood[i][0] == ax && seen->flood[i][1] == ay) got |= 1;
        if (seen->flood[i][0] == bx && seen->flood[i][1] == by) got |= 2;
    }
    free(seen);
    free(om);
    return got;
}

/* Two craters side by side become river in one sync, one of them beside
 * water that was there before: the record notes that one as filling and
 * not the other, which had only a crater beside it before, whichever order
 * the sync reads the two in, so a layout and its mirror image give the
 * mirrored answer, across the map and down it and at a corner. */
int run_scene3d_ground_flood_note_order(void) {
    /* Water to the west, read before the craters, and to the east, after. */
    UT_ASSERT(floodNoteBoth(29, 40, 30, 40, 31, 40) == 1);
    UT_ASSERT(floodNoteBoth(32, 40, 31, 40, 30, 40) == 1);
    /* The same to the north and south. */
    UT_ASSERT(floodNoteBoth(40, 29, 40, 30, 40, 31) == 1);
    UT_ASSERT(floodNoteBoth(40, 32, 40, 31, 40, 30) == 1);
    /* And at a corner. */
    UT_ASSERT(floodNoteBoth(29, 29, 30, 30, 31, 31) == 1);
    UT_ASSERT(floodNoteBoth(32, 32, 31, 31, 30, 30) == 1);
    return 0;
}

/* The water surfaces of a mesh lying over the point (x, z), the lowest. */
static float floodMeshWater(const Scene3dMesh *mesh, float x, float z) {
    uint32_t i;
    float low = NAN;
    for (i = 0; i < mesh->vertCount; i++) {
        const Scene3dVertex *v = &mesh->verts[i];
        const float *n = v->normal;
        float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (v->tag[0] >= 0.0f || len < 1.5f || len > 2.5f) continue;
        if (fabsf(v->pos[0] - x) > 1e-4f || fabsf(v->pos[2] - z) > 1e-4f) {
            continue;
        }
        if (isnan(low) || v->pos[1] < low) low = v->pos[1];
    }
    return low;
}

/* When a crater has a sill (SCENE3D_GROUND_FRESH): a dry crater beside water
 * has one; beside a square the view saw fill from a crater it has none, the
 * bed running on at one depth, and that square's water comes down under the
 * bed before the edge between them, so the crater holds none. The list
 * changes nothing where no crater is beside a square on it, and an empty
 * list builds every chunk as it was built before there was one. */
int run_scene3d_ground_flood_fresh(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    static const uint8_t fresh[][2] = { { 22, 21 } };
    static const uint8_t elsewhere[][2] = { { 120, 120 } };
    const float bed = SCENE3D_RIVER_LEVEL - SCENE3D_RIVER_DEPTH;
    Scene3dMesh plain, listed;
    int x, y, look;
    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    for (x = 18; x < 30; x++) om->tile[x][20] = RIVER;
    om->tile[22][21] = RIVER;  /* a crater that filled */
    om->tile[22][22] = CRATER; /* the next, still dry */
    om->tile[22][23] = CRATER;
    om->tile[26][21] = CRATER; /* a crater beside the river alone */
    scene3dMeshInit(&plain);
    scene3dMeshInit(&listed);
    for (look = 0; look < 2; look++) {
        float edge, water;
        scene3dGroundSetMiniature(look == 1);
        scene3dGroundSetFresh(NULL, 0);
        UT_ASSERT(scene3dGroundBuildChunk(&plain, om, NULL, NULL, 1, 1));
        /* With no list: a sill along the edge, over the water. */
        edge = floodMeshHeight(&plain, 22.5f, 22.0f);
        UT_ASSERT(edge > SCENE3D_RIVER_LEVEL + 0.03f);
        UT_ASSERT(floodMeshHeight(&plain, 26.5f, 21.0f) > SCENE3D_RIVER_LEVEL + 0.03f);
        /* A list holding only squares far off: the same chunk, to the byte. */
        scene3dGroundSetFresh(elsewhere, 1);
        UT_ASSERT(scene3dGroundBuildChunk(&listed, om, NULL, NULL, 1, 1));
        UT_ASSERT(listed.vertCount == plain.vertCount &&
                  listed.indexCount == plain.indexCount);
        UT_ASSERT(memcmp(listed.verts, plain.verts,
                         sizeof(plain.verts[0]) * plain.vertCount) == 0);
        UT_ASSERT(memcmp(listed.indices, plain.indices,
                         sizeof(plain.indices[0]) * plain.indexCount) == 0);
        /* The square that filled listed: no sill, one bed across the edge,
           and its water under the bed there; the crater beside the river
           alone keeps its sill. */
        scene3dGroundSetFresh(fresh, 1);
        UT_ASSERT(scene3dGroundBuildChunk(&listed, om, NULL, NULL, 1, 1));
        edge = floodMeshHeight(&listed, 22.5f, 22.0f);
        if (look == 0) UT_ASSERT(fabsf(edge - bed) < 0.02f);
        UT_ASSERT(edge < SCENE3D_RIVER_LEVEL - 0.1f);
        water = floodMeshWater(&listed, 22.5f, 22.0f);
        UT_ASSERT(isnan(water) || water < edge);
        /* Its middle still holds water at the river's level. */
        water = floodMeshWater(&listed, 22.5f, 21.5f);
        UT_ASSERT(!isnan(water) && fabsf(water - SCENE3D_RIVER_LEVEL) < 0.03f);
        UT_ASSERT(floodMeshHeight(&listed, 26.5f, 21.0f) > SCENE3D_RIVER_LEVEL + 0.03f);
    }
    scene3dGroundSetFresh(NULL, 0);
    scene3dGroundSetMiniature(false);
    scene3dMeshFree(&plain);
    scene3dMeshFree(&listed);
    free(om);
    return 0;
}

/* The lattice place of point p of square k, half squares from the map's
 * north west corner. */
static void floodPlace(const Scene3dFloodSquare *sq, int k, int p, int *lx,
                       int *ly) {
    *lx = 2 * sq[k].x + p / 3;
    *ly = 2 * sq[k].y + p % 3;
}

/* Whether a body's times rise away from the water: every point not on a side
 * the water comes in from has a point beside it (on a square of the body,
 * one step along the lattice) reached sooner, so that no water appears in
 * the middle of the body before the water round it nearer the source. */
static bool floodNoHollows(const Scene3dFloodSquare *sq, int n,
                           const float time[][9]) {
    int a, p, b, q;
    for (a = 0; a < n; a++) {
        for (p = 0; p < 9; p++) {
            int lx, ly, side;
            bool source = false, sooner = false;
            for (side = 0; side < 8; side++) {
                uint8_t bit = (uint8_t)(1u << side);
                int i = p / 3, j = p % 3;
                if (!(sq[a].sides & bit)) continue;
                source = source ||
                         (bit == SCENE3D_FLOOD_NORTH && j == 0) ||
                         (bit == SCENE3D_FLOOD_SOUTH && j == 2) ||
                         (bit == SCENE3D_FLOOD_WEST && i == 0) ||
                         (bit == SCENE3D_FLOOD_EAST && i == 2);
            }
            if (source) continue;
            floodPlace(sq, a, p, &lx, &ly);
            for (b = 0; b < n && !sooner; b++) {
                for (q = 0; q < 9 && !sooner; q++) {
                    int mx, my;
                    floodPlace(sq, b, q, &mx, &my);
                    if (abs(mx - lx) <= 1 && abs(my - ly) <= 1 &&
                        (mx != lx || my != ly) && time[b][q] < time[a][p]) {
                        sooner = true;
                    }
                }
            }
            if (!sooner) return false;
        }
    }
    return true;
}

/* The earliest time of the middles of the squares on row y. */
static float floodRowFirst(const Scene3dFloodSquare *sq, int n,
                           const float time[][9], int y) {
    float first = SCENE3D_FLOOD_NEVER;
    int k;
    for (k = 0; k < n; k++) {
        if (sq[k].y == y && time[k][4] < first) first = time[k][4];
    }
    return first;
}

/* A wide body: a block of five by five beside a river to the north, an
 * irregular field of thirty craters and a block of as many squares as the
 * entity builder keeps, each turning all in one tick or row by row from
 * the river at 0.1, 0.32 and 1 second a row, and in any order the records
 * were made. Squares beside each other agree on the time at every point they
 * share, every point is reached, none before its square turned, no point is
 * reached before the points round it nearer the river, and a row nearer the
 * river is reached first. */
int run_scene3d_flood_wide(void) {
    static Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX];
    static float time[SCENE3D_FLOODING_MAX][9];
    static const float kStep[4] = { 0.0f, 0.1f, 0.32f, 1.0f };
    /* The field: rows from the river, '#' a crater. */
    static const char *const kField[] = {
        "..####.##...",
        ".########...",
        "..###..###..",
        "...##...##..",
        "...###..#...",
        "....##......",
    };
    int shape, s, n, i, k, p, order;
    for (shape = 0; shape < 3; shape++) {
        for (s = 0; s < 4; s++) {
            for (order = 0; order < 2; order++) {
                int rows = 0;
                n = 0;
                if (shape == 0) {
                    for (i = 0; i < 25; i++) {
                        sq[n] = floodSq(30 + i % 5, 31 + i / 5, 0.0f, 1.3f, 0);
                        n++;
                    }
                    rows = 5;
                } else if (shape == 1) {
                    for (i = 0; i < 6; i++) {
                        for (k = 0; kField[i][k] != '\0'; k++) {
                            if (kField[i][k] != '#') continue;
                            sq[n] = floodSq(50 + k, 31 + i, 0.0f, 1.3f, 0);
                            n++;
                        }
                    }
                    rows = 6;
                } else {
                    for (i = 0; i < SCENE3D_FLOODING_MAX; i++) {
                        sq[n] = floodSq(80 + i % 16, 31 + i / 16, 0.0f, 1.3f, 0);
                        n++;
                    }
                    rows = SCENE3D_FLOODING_MAX / 16;
                }
                for (k = 0; k < n; k++) {
                    int row = sq[k].y - 31;
                    sq[k].born = 1.0f + kStep[s] * (float)row;
                    sq[k].speed = row == 0 ? SCENE3D_FLOOD_SPEED
                                           : scene3dFloodSpeedAfter(1.3f,
                                                                    kStep[s]);
                    sq[k].sides = row == 0 ? SCENE3D_FLOOD_NORTH : 0;
                    sq[k].basin = 0xff;
                }
                if (shape == 1) UT_ASSERT(n == 30);
                if (order == 1) {
                    /* The records in another order than the rows turned. */
                    for (k = 0; k < n / 2; k++) {
                        Scene3dFloodSquare t = sq[k];
                        sq[k] = sq[n - 1 - k];
                        sq[n - 1 - k] = t;
                    }
                }
                scene3dFloodTimes(sq, n, time);
                UT_ASSERT(floodShared(sq, n, (const float (*)[9])time));
                UT_ASSERT(floodNoHollows(sq, n, (const float (*)[9])time));
                for (k = 0; k < n; k++) {
                    for (p = 0; p < 9; p++) {
                        UT_ASSERT(time[k][p] < SCENE3D_FLOOD_NEVER);
                        UT_ASSERT(time[k][p] >= sq[k].born - 1e-5f);
                    }
                }
                for (i = 1; i < rows; i++) {
                    UT_ASSERT(floodRowFirst(sq, n, (const float (*)[9])time,
                                            31 + i) >
                              floodRowFirst(sq, n, (const float (*)[9])time,
                                            30 + i));
                }
            }
        }
    }
    return 0;
}

/* A field of mines going off: forty craters beside the river turning at one
 * look are all played, one body with one front; more than the entity
 * builder keeps turning at once play as many as it keeps, the rest simply
 * water. */
int run_scene3d_entities_flood_many(void) {
    OverviewMap *om = floodMap();
    float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
    int x, y, i, n;
    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_ULTRA);
    om->tile[60][61] = GRASS;
    for (x = 40; x < 60; x++) {
        for (y = 61; y < 63; y++) om->tile[x][y] = CRATER;
    }
    scene3dEntitiesReset();
    floodSettle(om);
    for (x = 40; x < 60; x++) {
        for (y = 61; y < 63; y++) om->tile[x][y] = RIVER;
    }
    om->generation++;
    floodBuild(om, 0.05f);
    n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
    UT_ASSERT(n == 40);
    {
        static Scene3dFloodSquare sq[SCENE3D_FLOODING_MAX];
        static float time[SCENE3D_FLOODING_MAX][9];
        int p;
        for (i = 0; i < n; i++) {
            memset(&sq[i], 0, sizeof sq[i]);
            sq[i].x = (int)rows[i * SCENE3D_FLOOD_ROWS][0];
            sq[i].y = (int)rows[i * SCENE3D_FLOOD_ROWS][1];
            for (p = 0; p < 9; p++) time[i][p] = floodWhen(rows, i, p);
        }
        UT_ASSERT(floodShared(sq, n, (const float (*)[9])time));
        /* The row on the river from the river's side; the row behind from
           nothing but the row in front. */
        for (i = 0; i < n; i++) {
            int sides = (int)rows[i * SCENE3D_FLOOD_ROWS][2] & 255;
            if (sq[i].y == 61) UT_ASSERT(sides & SCENE3D_FLOOD_NORTH);
            if (sq[i].y == 62) UT_ASSERT(sides == 0);
        }
    }

    /* More than it keeps. */
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 61; y < 63; y++) om->tile[x][y] = CRATER;
    }
    scene3dEntitiesReset();
    floodSettle(om);
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 61; y < 63; y++) om->tile[x][y] = RIVER;
    }
    om->generation++;
    floodBuild(om, 0.05f);
    n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
    UT_ASSERT(n == SCENE3D_FLOODING_MAX);

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* The bit of the neighbour dx, dy for the tests. */
static uint8_t floodTestBit(int dx, int dy) {
    if (dx == 0) return dy < 0 ? SCENE3D_FLOOD_NORTH : SCENE3D_FLOOD_SOUTH;
    return dx < 0 ? SCENE3D_FLOOD_WEST : SCENE3D_FLOOD_EAST;
}

/* The record of square (x, y) among n rows, or -1. */
static int floodRowOf(float (*rows)[4], int n, int x, int y) {
    int k;
    for (k = 0; k < n; k++) {
        if ((int)rows[k * SCENE3D_FLOOD_ROWS][0] == x &&
            (int)rows[k * SCENE3D_FLOOD_ROWS][1] == y) {
            return k;
        }
    }
    return -1;
}

/* The owner's case, W C C C R: a trench of craters running south from the
 * river to a road, turning one after another, the road becoming a bridge as
 * the last crater beside it turns. The water comes from the river alone: no
 * crater takes the road's side for water, the road square joins the body
 * as the last of it, and the times rise from the river to the road. And
 * the mirror: a bridge that was over water before any crater turned is
 * water the trench fills from; a boat's square always is. */
int run_scene3d_entities_road_source(void) {
    OverviewMap *om = floodMap();
    float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
    int i, n, k, last = -1, y;
    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_ULTRA);
    for (y = 61; y <= 63; y++) om->tile[60][y] = CRATER;
    om->tile[60][64] = ROAD;
    scene3dEntitiesReset();
    floodSettle(om);
    for (y = 61; y <= 63; y++) {
        om->tile[60][y] = RIVER;
        if (y == 63) om->tile[60][64] = ROAD_WATER1;
        om->generation++;
        for (i = 0; i < 2; i++) floodBuild(om, 0.05f);
    }
    n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
    UT_ASSERT(n == 4);
    for (y = 61; y <= 64; y++) {
        int sides;
        k = floodRowOf(rows, n, 60, y);
        UT_ASSERT(k >= 0);
        sides = (int)rows[k * SCENE3D_FLOOD_ROWS][2] & 255;
        UT_ASSERT((sides & SCENE3D_FLOOD_SOUTH) == 0);
        UT_ASSERT(sides == (y == 61 ? (int)SCENE3D_FLOOD_NORTH : 0));
        if (last >= 0) {
            int p;
            UT_ASSERT(floodWhen(rows, k, 4) > floodWhen(rows, last, 4));
            for (p = 0; p < 3; p++) {
                UT_ASSERT(floodWhen(rows, k, p * 3 + 0) ==
                          floodWhen(rows, last, p * 3 + 2));
                UT_ASSERT(floodWhen(rows, k, p * 3 + 2) >
                          floodWhen(rows, k, p * 3 + 0));
            }
        }
        last = k;
    }
    /* The road is marked as a road whose look changes. */
    {
        float (*texel)[4] = malloc(sizeof(float) * 4 * SCENE3D_FLOOD_MAP_SIDE *
                                   SCENE3D_FLOOD_MAP_SIDE);
        int wx = -1, wy = -1;
        float clock;
        uint32_t revision = 0;
        UT_ASSERT(texel != NULL);
        UT_ASSERT(scene3dEntitiesFloodMapIn(NULL, texel, &wx, &wy, &clock,
                                            &revision) == 4);
        k = (2 * (64 - wy) + 1) * SCENE3D_FLOOD_MAP_SIDE + 2 * (60 - wx) + 1;
        UT_ASSERT(texel[k][3] == 2.0f);
        /* Its edge with the crater beside it is the crater's as well. */
        k = (2 * (64 - wy)) * SCENE3D_FLOOD_MAP_SIDE + 2 * (60 - wx) + 1;
        UT_ASSERT(texel[k][3] == 1.0f);
        k = (2 * (62 - wy) + 1) * SCENE3D_FLOOD_MAP_SIDE + 2 * (60 - wx) + 1;
        UT_ASSERT(texel[k][3] == 1.0f && texel[k][2] == 0.0f);
        free(texel);
    }

    /* A bridge over the river before anything turned: water the crater
       south of it fills from. */
    for (y = 61; y <= 64; y++) om->tile[60][y] = GRASS;
    om->tile[60][60] = ROAD_WATER1;
    om->tile[60][61] = CRATER;
    scene3dEntitiesReset();
    floodSettle(om);
    om->tile[60][61] = RIVER;
    om->generation++;
    floodBuild(om, 0.05f);
    n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
    k = floodRowOf(rows, n, 60, 61);
    UT_ASSERT(k >= 0);
    UT_ASSERT((int)rows[k * SCENE3D_FLOOD_ROWS][2] & SCENE3D_FLOOD_NORTH);

    /* A boat's square is water whenever it came: the second crater of a
       trench fills from a boat that came beside it after the first turned
       as well as from the first. */
    om->tile[60][60] = RIVER;
    om->tile[60][61] = CRATER;
    om->tile[60][62] = CRATER;
    scene3dEntitiesReset();
    floodSettle(om);
    om->tile[60][61] = RIVER;
    om->generation++;
    for (i = 0; i < 10; i++) floodBuild(om, 0.05f);
    om->tile[61][62] = BOAT;
    om->tile[60][62] = RIVER;
    om->generation++;
    floodBuild(om, 0.05f);
    n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
    k = floodRowOf(rows, n, 60, 62);
    UT_ASSERT(k >= 0);
    UT_ASSERT((int)rows[k * SCENE3D_FLOOD_ROWS][2] & SCENE3D_FLOOD_EAST);

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* Every pattern of what lies on the four sides of a road square, each land,
 * road, water that was there from the start, or a crater that fills from a
 * river behind it, the craters turning one after another and the road
 * taking a bridge's look as the first does and another bridge's look as each
 * after it does, as the game's tiles do. For each: no crater fills from the
 * road's side unless the road was a bridge over water before anything
 * turned; the road square fills from the water that was there from the start
 * and from nothing else, joining the craters' body, its points shared with
 * each crater at one time with it and none before it turned; and it keeps
 * the road where it was until the bridge's deck takes its place. */
int run_scene3d_entities_road_patterns(void) {
    static const int kDir[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
    OverviewMap *om = floodMap();
    float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
    float (*texel)[4] = malloc(sizeof(float) * 4 * SCENE3D_FLOOD_MAP_SIDE *
                               SCENE3D_FLOOD_MAP_SIDE);
    const int rx = 100, ry = 100;
    int pattern, played = 0;
    UT_ASSERT(om != NULL && texel != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_ULTRA);
    for (pattern = 0; pattern < 256; pattern++) {
        int what[4], d, i, n, k, craters = 0, form = 0;
        bool genuine = false;
        uint8_t water = 0;
        float shape;
        for (i = 90; i <= 110; i++) {
            int j;
            for (j = 90; j <= 110; j++) om->tile[i][j] = GRASS;
        }
        for (d = 0; d < 4; d++) {
            int x = rx + kDir[d][0], y = ry + kDir[d][1];
            what[d] = (pattern >> (2 * d)) & 3;
            om->tile[x][y] = what[d] == 1   ? ROAD
                             : what[d] == 2 ? RIVER
                             : what[d] == 3 ? CRATER
                                            : GRASS;
            if (what[d] == 3) {
                om->tile[x + kDir[d][0]][y + kDir[d][1]] = RIVER;
                craters++;
            }
            if (what[d] == 2) {
                genuine = true;
                water |= floodTestBit(kDir[d][0], kDir[d][1]);
            }
        }
        om->tile[rx][ry] = genuine ? ROAD_WATER1 : ROAD;
        if (craters == 0) continue;
        scene3dEntitiesReset();
        floodSettle(om);
        for (d = 0; d < 4; d++) {
            if (what[d] != 3) continue;
            om->tile[rx + kDir[d][0]][ry + kDir[d][1]] = RIVER;
            om->tile[rx][ry] = (uint8_t)(ROAD_WATER2 + form % 8);
            form++;
            om->generation++;
            for (i = 0; i < 3; i++) floodBuild(om, 0.05f);
        }
        n = scene3dEntitiesFloodingIn(NULL, rows, SCENE3D_FLOODING_MAX);
        k = floodRowOf(rows, n, rx, ry);
        UT_ASSERT(k >= 0);
        /* The road fills from the water that was there, never a crater. */
        UT_ASSERT(((int)rows[k * SCENE3D_FLOOD_ROWS][2] & 0x0f) == water);
        for (d = 0; d < 4; d++) {
            int c, sides, p;
            if (what[d] != 3) continue;
            c = floodRowOf(rows, n, rx + kDir[d][0], ry + kDir[d][1]);
            UT_ASSERT(c >= 0);
            sides = (int)rows[c * SCENE3D_FLOOD_ROWS][2] & 255;
            /* From the river behind it; from the road only when the road
               was a bridge over water from the start. */
            UT_ASSERT(sides & floodTestBit(kDir[d][0], kDir[d][1]));
            if (!genuine) {
                UT_ASSERT(!(sides & floodTestBit(-kDir[d][0], -kDir[d][1])));
            }
            /* The edge they share has one time either side. */
            for (p = 0; p < 9; p++) {
                int q, lx = 2 * (rx + kDir[d][0]) + p / 3;
                int ly = 2 * (ry + kDir[d][1]) + p % 3;
                for (q = 0; q < 9; q++) {
                    if (2 * rx + q / 3 == lx && 2 * ry + q % 3 == ly) {
                        UT_ASSERT(floodWhen(rows, k, q) ==
                                  floodWhen(rows, c, p));
                    }
                }
            }
        }
        for (i = 0; i < 9; i++) {
            UT_ASSERT(floodWhen(rows, k, i) >=
                      -rows[k * SCENE3D_FLOOD_ROWS + 3][3] - 1e-4f);
        }
        /* Neither the road as it was nor the bridge as it is now is moved:
           the one gives way to the other where each will be. */
        {
            int wx = -1, wy = -1, t;
            float clock;
            uint32_t revision = 0;
            UT_ASSERT(scene3dEntitiesFloodMapIn(NULL, texel, &wx, &wy, &clock,
                                                &revision) > 0);
            t = (2 * (ry - wy) + 1) * SCENE3D_FLOOD_MAP_SIDE + 2 * (rx - wx) + 1;
            UT_ASSERT(texel[t][3] == 2.0f);
            shape = scene3dFloodShapeAt(0.5f, texel[t][3] - 1.0f, false) +
                    scene3dFloodShapeAt(0.5f, texel[t][3] - 1.0f, true);
            UT_ASSERT(shape == 0.0f);
        }
        played++;
    }
    UT_ASSERT(played == 256 - 81);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(texel);
    free(om);
    return 0;
}

/* No gap under a wall beside a crater filling: along the edge between a
 * building and a row of craters beside it, some filled and playing, one
 * still dry, the lowest of the building square's own geometry at the edge
 * is no higher than the lowest ground either side of the edge in either the
 * ground as it was or as it is now, in both looks, so that the wall always
 * reaches down past the ground the drawer moves between. */
int run_scene3d_ground_wall_foot(void) {
    OverviewMap *om = floodGroundMap();
    static const uint8_t squares[][2] = { { 25, 21 }, { 25, 22 } };
    Scene3dMesh mesh;
    int look, building, walls = 0;
    uint32_t i;
    UT_ASSERT(om != NULL);
    for (i = 18; i < 32; i++) {
        uint32_t j;
        for (j = 18; j < 32; j++) {
            if (om->tile[i][j] == CRATER) om->tile[i][j] = GRASS;
        }
    }
    scene3dMeshInit(&mesh);
    for (building = 0; building < 2; building++) {
        for (i = 22; i <= 25; i++) {
            om->tile[24][i] = building == 0 ? BUILDING : HALFBUILDING;
        }
        om->tile[25][21] = RIVER;
        om->tile[25][22] = RIVER;
        om->tile[25][23] = CRATER;
        om->tile[25][24] = CRATER;
        for (look = 0; look < 2; look++) {
            float groundLow = 100.0f, footLow = 100.0f;
            scene3dGroundSetMiniature(look == 1);
            scene3dGroundSetFloods(squares, 2);
            scene3dGroundSetFresh(squares, 2);
            UT_ASSERT(scene3dGroundBuildChunk(&mesh, om, NULL, NULL, 1, 1));
            for (i = 0; i < mesh.vertCount; i++) {
                const Scene3dVertex *v = &mesh.verts[i];
                float rest;
                if (fabsf(v->pos[0] - 25.0f) > 0.02f || v->pos[2] < 22.0f ||
                    v->pos[2] > 26.0f) {
                    continue;
                }
                /* The ground either side, as it was and as it is now. */
                if (v->tag[0] == SCENE3D_MATERIAL_GROUND &&
                    v->pos[1] < groundLow) {
                    groundLow = v->pos[1];
                }
                /* The wall's face along the edge: drawn always, never
                   marked, and no water of the craters'. */
                if (v->tag[0] < 0.0f && floodCodeOf(v, &rest) < 0 &&
                    v->pos[1] < footLow) {
                    footLow = v->pos[1];
                    walls++;
                }
            }
            UT_ASSERT(groundLow < 50.0f && footLow < 50.0f);
            UT_ASSERT(footLow <= groundLow + 0.002f);
        }
    }
    UT_ASSERT(walls > 0);
    scene3dGroundSetFloods(NULL, 0);
    scene3dGroundSetFresh(NULL, 0);
    scene3dGroundSetMiniature(false);
    scene3dMeshFree(&mesh);
    free(om);
    return 0;
}
