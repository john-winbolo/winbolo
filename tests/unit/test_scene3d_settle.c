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
 * A tank sitting down in swamp water and up on the pieces
 * lying on rubble (scene3d_settle.c): the plane its points
 * make, the easing, a rubble square's table of tops from
 * known pieces and from the ground builder, and the entity
 * builder's tanks on swamp, rubble, grass and a boat.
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
#include "scene3d/scene3d_settle.h"
#include "scene3d/scene3d_swamp.h"

#define SETTLE_EPS 1e-5f

/* The same move at every point lets the hull down or up that far, level. */
int run_scene3d_settle_fit(void) {
    float moved[SCENE3D_SETTLE_POINTS], out[3];
    int i;
    for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) moved[i] = -SCENE3D_SETTLE_DIP;
    scene3dSettleFit(moved, out);
    UT_ASSERT(fabsf(out[0] + SCENE3D_SETTLE_DIP) < SETTLE_EPS);
    UT_ASSERT(fabsf(out[1]) < SETTLE_EPS && fabsf(out[2]) < SETTLE_EPS);

    /* Its left track in the water: down a little, the left side lower,
       which is a roll below 0, and no pitch. */
    for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
        float along, across;
        scene3dSettlePoint(i, &along, &across);
        moved[i] = across < 0.0f ? -SCENE3D_SETTLE_DIP : 0.0f;
    }
    scene3dSettleFit(moved, out);
    UT_ASSERT_MSG(out[0] < 0.0f && out[0] > -SCENE3D_SETTLE_DIP, "down %f",
                  (double)out[0]);
    UT_ASSERT_MSG(out[2] < -0.02f && out[2] > -0.1f, "roll %f",
                  (double)out[2]);
    UT_ASSERT(fabsf(out[1]) < SETTLE_EPS);

    /* Its front up 0.03: up by a third of that, the nose higher. */
    for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
        float along, across;
        scene3dSettlePoint(i, &along, &across);
        moved[i] = along > 0.0f ? 0.03f : 0.0f;
    }
    scene3dSettleFit(moved, out);
    UT_ASSERT(fabsf(out[0] - 0.01f) < SETTLE_EPS);
    UT_ASSERT_MSG(out[1] > 0.02f && out[1] < 0.1f, "pitch %f",
                  (double)out[1]);
    UT_ASSERT(fabsf(out[2]) < SETTLE_EPS);

    /* A piece lifts a point its own height, up to the most. */
    UT_ASSERT(scene3dSettleLift(0.0f) == 0.0f);
    UT_ASSERT(scene3dSettleLift(-0.1f) == 0.0f);
    UT_ASSERT(scene3dSettleLift(0.004f) == 0.004f);
    UT_ASSERT(scene3dSettleLift(0.15f) == 0.15f);
    UT_ASSERT(scene3dSettleLift(1.0f) == SCENE3D_SETTLE_LIFT);
    return 0;
}

/* The clearing points cover both tracks and the belly from front to back,
 * and a hull is raised just far enough to clear what is under them: a
 * piece under its belly lower than the belly's height not at all, a taller
 * one by the difference, level; one under the front of its left track by
 * the height there of the hull's pitched and rolled bottom. */
int run_scene3d_settle_clear(void) {
    float need[SCENE3D_SETTLE_CLEAR_POINTS], now[3];
    float most = 0.0f, least = 0.0f;
    int i, belly = 0;
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        if (a > most) most = a;
        if (a < least) least = a;
        if (bottom > 0.0f) {
            belly++;
            UT_ASSERT(fabsf(c) < 0.172f);
            UT_ASSERT(bottom == SCENE3D_SETTLE_BELLY);
        } else {
            UT_ASSERT(fabsf(fabsf(c) - SCENE3D_SETTLE_ACROSS) < SETTLE_EPS);
        }
    }
    UT_ASSERT(belly == SCENE3D_SETTLE_CLEAR_POINTS / 2);
    UT_ASSERT(most > 0.3f && least < -0.3f);

    /* Under the belly's middle, lower than it, then taller. */
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        need[i] = (bottom > 0.0f && fabsf(a) < 0.1f ? 0.04f : 0.0f) - bottom;
    }
    now[0] = now[1] = now[2] = 0.0f;
    scene3dSettleClear(need, now);
    UT_ASSERT(now[0] == 0.0f);
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        need[i] = (bottom > 0.0f && fabsf(a) < 0.1f ? 0.12f : 0.0f) - bottom;
    }
    scene3dSettleClear(need, now);
    UT_ASSERT(fabsf(now[0] - (0.12f - SCENE3D_SETTLE_BELLY)) < SETTLE_EPS);
    UT_ASSERT(now[1] == 0.0f && now[2] == 0.0f);

    /* Under the front of the left track, the hull already nose down and
       its left side down. */
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        need[i] = (bottom == 0.0f && c < 0.0f && a > 0.3f ? 0.1f : 0.0f) -
                  bottom;
    }
    now[0] = 0.0f;
    now[1] = -0.05f;
    now[2] = -0.05f;
    scene3dSettleClear(need, now);
    {
        float a, c, bottom;
        scene3dSettleClearPoint(0, &a, &c, &bottom);
        UT_ASSERT(a > 0.3f && c < 0.0f && bottom == 0.0f);
        UT_ASSERT(fabsf(now[0] + a * tanf(now[1]) - c * tanf(now[2]) - 0.1f) <
                  SETTLE_EPS);
    }
    UT_ASSERT(now[1] == -0.05f && now[2] == -0.05f);

    /* Resting: on bare ground level at it; on a piece under the belly's
       middle level over it; on one under the front of the left track nose
       up and left side up, on that piece and the ground behind. */
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        need[i] = -bottom;
    }
    scene3dSettleRest(need, now);
    UT_ASSERT(fabsf(now[0]) < SETTLE_EPS && fabsf(now[1]) < SETTLE_EPS &&
              fabsf(now[2]) < SETTLE_EPS);
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        need[i] = (bottom > 0.0f && fabsf(a) < 0.1f ? 0.12f : 0.0f) - bottom;
    }
    scene3dSettleRest(need, now);
    UT_ASSERT(fabsf(now[0] - (0.12f - SCENE3D_SETTLE_BELLY)) < SETTLE_EPS);
    UT_ASSERT(fabsf(now[1]) < SETTLE_EPS && fabsf(now[2]) < SETTLE_EPS);
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        need[i] = (bottom == 0.0f && c < 0.0f && a > 0.3f ? 0.1f : 0.0f) -
                  bottom;
    }
    scene3dSettleRest(need, now);
    UT_ASSERT_MSG(now[1] > 0.05f && now[2] > 0.05f, "pitch %f roll %f",
                  (double)now[1], (double)now[2]);
    {
        float lowest = 1.0f;
        for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
            float a, c, bottom, over;
            scene3dSettleClearPoint(i, &a, &c, &bottom);
            over = now[0] + a * tanf(now[1]) - c * tanf(now[2]) - need[i];
            UT_ASSERT(over > -SETTLE_EPS);
            if (i == 0) UT_ASSERT(fabsf(over) < SETTLE_EPS);
            if (over < lowest && i != 0) lowest = over;
        }
        UT_ASSERT(lowest < SETTLE_EPS);
        UT_ASSERT(now[0] < 0.1f);
    }
    return 0;
}

/* Easing moves part of the way at each step, none for no time, and comes
 * to rest where it is going; the hull goes up faster than it comes down. */
int run_scene3d_settle_ease(void) {
    const float want[3] = { -0.02f, 0.03f, -0.04f };
    float now[3] = { 0.0f, 0.0f, 0.0f };
    int i, k;
    scene3dSettleEase(now, want, 0.0f);
    UT_ASSERT(now[0] == 0.0f && now[1] == 0.0f && now[2] == 0.0f);
    scene3dSettleEase(now, want, 1.0f / 60.0f);
    for (i = 0; i < 3; i++) {
        UT_ASSERT(fabsf(now[i]) > 0.0f && fabsf(now[i]) < fabsf(want[i]) * 0.3f);
    }
    for (k = 0; k < 120; k++) scene3dSettleEase(now, want, 1.0f / 60.0f);
    for (i = 0; i < 3; i++) UT_ASSERT(fabsf(now[i] - want[i]) < 1e-5f);
    {
        const float up[3] = { 0.1f, 0.0f, 0.0f };
        const float down[3] = { 0.0f, 0.0f, 0.0f };
        float rise[3] = { 0.0f, 0.0f, 0.0f }, fall[3] = { 0.1f, 0.0f, 0.0f };
        scene3dSettleEase(rise, up, 1.0f / 60.0f);
        scene3dSettleEase(fall, down, 1.0f / 60.0f);
        UT_ASSERT(rise[0] > 0.1f - fall[0]);
    }
    return 0;
}

/* The points a ring goes out from: none on the first reading, with no time
 * passing or for a tank standing; where a track's point goes into the
 * water or comes out, its track's front one first; each track no more
 * often than SCENE3D_SETTLE_RING_GAP however speckled the water. */
int run_scene3d_settle_rings(void) {
    const float dt = 1.0f / 60.0f, go = 1.4f / 60.0f;
    float dry[SCENE3D_SETTLE_POINTS], wet[SCENE3D_SETTLE_POINTS];
    float leftIn[SCENE3D_SETTLE_POINTS];
    Scene3dSettleRings r;
    int i, k, made[2] = { 0, 0 };
    unsigned rings;
    for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
        float along, across;
        scene3dSettlePoint(i, &along, &across);
        dry[i] = 0.0f;
        wet[i] = -SCENE3D_SETTLE_DIP;
        /* The left track's front point in. */
        leftIn[i] = along > 0.0f && across < 0.0f ? -SCENE3D_SETTLE_DIP : 0.0f;
    }
    memset(&r, 0, sizeof(r));
    UT_ASSERT(scene3dSettleRings(&r, wet, go, dt) == 0u);
    UT_ASSERT(r.known && r.wet == 0x3Fu);
    /* No time passing: nothing, and nothing noted. */
    UT_ASSERT(scene3dSettleRings(&r, dry, go, 0.0f) == 0u);
    UT_ASSERT(r.wet == 0x3Fu);
    /* Standing: the tracks out of the water make no ring. */
    UT_ASSERT(scene3dSettleRings(&r, dry, 0.0f, dt) == 0u);
    UT_ASSERT(r.wet == 0u);
    /* Driving: the left track's front point goes in. */
    rings = scene3dSettleRings(&r, leftIn, go, dt);
    UT_ASSERT_MSG(rings == 1u, "rings %x", rings);
    /* All the rest go in at once: the right track's front one rings, the
       left waits. */
    rings = scene3dSettleRings(&r, wet, go, dt);
    UT_ASSERT_MSG(rings == 2u, "rings %x", rings);
    /* Speckled water: every point in and out each build, for 3 seconds. */
    for (k = 0; k < 180; k++) {
        rings = scene3dSettleRings(&r, (k & 1) ? wet : dry, go, dt);
        for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
            if (rings & (1u << i)) made[i & 1]++;
        }
        UT_ASSERT((rings & 0x15u) == 0u || (rings & 0x15u) == 1u ||
                  (rings & 0x15u) == 4u || (rings & 0x15u) == 16u);
    }
    for (i = 0; i < 2; i++) {
        UT_ASSERT_MSG(made[i] >= 3 &&
                          made[i] <= (int)(3.0f / SCENE3D_SETTLE_RING_GAP) + 1,
                      "track %d: %d rings in 3 seconds", i, made[i]);
    }
    return 0;
}

/* A known set of pieces on square (40, 50): a block 0.1 high round
 * (40.25, 50.25), a slab 0.02 high from 40.59 to 40.91 each way, and a
 * tuft 0.3 high in the middle, over level ground at 0.5. The table has the block and
 * the slab where they lie and a cell round them, nothing for the tuft, and
 * nothing anywhere else. */
int run_scene3d_settle_tops(void) {
    static const uint8_t kGrey[4] = { 128, 128, 128, 255 };
    float ground[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
    uint8_t tops[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
    Scene3dMesh m;
    float lo[3], hi[3];
    uint32_t first;
    int i, j;

    scene3dMeshInit(&m);
    for (i = 0; i < SCENE3D_SETTLE_GRID; i++) {
        for (j = 0; j < SCENE3D_SETTLE_GRID; j++) ground[i][j] = 0.5f;
    }
    /* The ground itself. */
    lo[0] = 40.0f; lo[1] = 0.4f; lo[2] = 50.0f;
    hi[0] = 41.0f; hi[1] = 0.5f; hi[2] = 51.0f;
    UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, kGrey, SCENE3D_FACE_UP));
    lo[0] = 40.2f; lo[1] = 0.5f; lo[2] = 50.2f;
    hi[0] = 40.3f; hi[1] = 0.6f; hi[2] = 50.3f;
    UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, kGrey, SCENE3D_FACE_ALL));
    lo[0] = 40.59f; lo[1] = 0.5f; lo[2] = 50.59f;
    hi[0] = 40.91f; hi[1] = 0.52f; hi[2] = 50.91f;
    UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, kGrey, SCENE3D_FACE_ALL));
    first = m.vertCount;
    lo[0] = 40.45f; lo[1] = 0.5f; lo[2] = 50.45f;
    hi[0] = 40.55f; hi[1] = 0.8f; hi[2] = 50.55f;
    UT_ASSERT(scene3dMeshAddBox(&m, lo, hi, kGrey, SCENE3D_FACE_ALL));
    scene3dMeshSetMaterial(&m, first, SCENE3D_MATERIAL_TUFT);

    scene3dSettleTops(&m, 0, m.indexCount, 40, 50,
                      (const float (*)[SCENE3D_SETTLE_GRID])ground, tops);
    for (i = 0; i < SCENE3D_SETTLE_GRID; i++) {
        for (j = 0; j < SCENE3D_SETTLE_GRID; j++) {
            /* Cells 3 and 4 hold the block, cells 9 to 14 the slab; one
               cell more round each. */
            bool block = i >= 2 && i <= 5 && j >= 2 && j <= 5;
            bool slab = i >= 8 && i <= 15 && j >= 8 && j <= 15;
            int want = block ? (int)(0.1f / SCENE3D_SETTLE_TOP_UNIT + 0.5f)
                       : slab ? (int)(0.02f / SCENE3D_SETTLE_TOP_UNIT + 0.5f)
                              : 0;
            UT_ASSERT_MSG(abs((int)tops[i][j] - want) <= 1,
                          "cell %d,%d: %d, not %d", i, j, (int)tops[i][j],
                          want);
        }
    }
    UT_ASSERT(fabsf(scene3dSettleTopAt((const uint8_t (*)[SCENE3D_SETTLE_GRID])
                                           tops,
                                       0.25f, 0.25f) -
                    0.1f) < 0.002f);
    UT_ASSERT(scene3dSettleTopAt((const uint8_t (*)[SCENE3D_SETTLE_GRID])tops,
                                 0.5f, 0.1f) == 0.0f);
    scene3dMeshFree(&m);
    return 0;
}

/* ---- the ground builder's rubble and the entity builder's tanks ---- */

#define SETTLE_OUT 64
#define SETTLE_PLAYER 2
#define SETTLE_RUBBLE_X 60 /* a row of rubble along y 60 from x 60 */
#define SETTLE_RUBBLE_Y 60
#define SETTLE_SWAMP_X 80  /* a block of swamp, 10 a side, from (80, 80) */
#define SETTLE_SWAMP_Y 80

typedef struct SettleWorld {
    OverviewMap *om;
    Scene3dGroundSeen *seen;
    Scene3dEntityState *es;
    screenTanks tanks;
} SettleWorld;

static void settleSet(SettleWorld *w, int x, int y, uint8_t tile) {
    w->om->tile[x][y] = tile;
    w->seen->tile[x][y] = tile;
}

static bool settleWorld(SettleWorld *w) {
    int x, y;
    memset(w, 0, sizeof(*w));
    w->om = calloc(1, sizeof(*w->om));
    w->seen = malloc(sizeof(*w->seen));
    w->es = scene3dEntityStateCreate();
    if (w->om == NULL || w->seen == NULL || w->es == NULL) return false;
    memset(w->seen, 0, sizeof(*w->seen));
    scene3dGroundSeenReset(w->seen);
    scene3dGroundSeenSetStyle(w->seen, SCENE3D_GROUND_STYLE_PAINTED);
    memset(w->om->tile, GRASS, sizeof(w->om->tile));
    memset(w->seen->tile, GRASS, sizeof(w->seen->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            w->om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    for (x = 0; x < 4; x++) {
        settleSet(w, SETTLE_RUBBLE_X + x, SETTLE_RUBBLE_Y, RUBBLE);
    }
    for (x = 0; x < 10; x++) {
        for (y = 0; y < 10; y++) {
            settleSet(w, SETTLE_SWAMP_X + x, SETTLE_SWAMP_Y + y, SWAMP);
        }
    }
    settleSet(w, 100, 100, BOAT_0);
    for (x = 99; x <= 101; x++) {
        settleSet(w, x, 99, RIVER_SOLID);
        settleSet(w, x, 101, RIVER_SOLID);
    }
    settleSet(w, 99, 100, RIVER_SOLID);
    settleSet(w, 101, 100, RIVER_SOLID);
    w->om->generation = 1;
    scene3dEntityStateSetGround(w->es, w->seen);
    scene3dEntitiesLeanInMatrixIn(w->es, true);
    scene3dEntitiesSetEffectsIn(w->es, true);
    scene3dEntitiesSetWallClockIn(w->es, false);
    return true;
}

static void settleFree(SettleWorld *w) {
    scene3dEntityStateDestroy(w->es);
    free(w->seen);
    free(w->om);
}

/* The one tank at (x, z), facing east, on a boat or not. */
static void settleTank(SettleWorld *w, float x, float z, bool boat) {
    float cx = x - 0.5f, cz = z - 0.5f;
    memset(&w->tanks, 0, sizeof(w->tanks));
    w->tanks.numTanksScreen = 1;
    w->tanks.pos[0].mx = (BYTE)floorf(cx);
    w->tanks.pos[0].my = (BYTE)floorf(cz);
    w->tanks.pos[0].wx = (BYTE)((cx - floorf(cx)) * 256.0f);
    w->tanks.pos[0].wy = (BYTE)((cz - floorf(cz)) * 256.0f);
    w->tanks.pos[0].angle = 64;
    w->tanks.pos[0].frame =
        (BYTE)(TANK_SELF_0 + (boat ? TANK_BOAT_ADD : 0) + 4);
    w->tanks.pos[0].playerNum = SETTLE_PLAYER;
}

static Scene3dPlacement gSettleOut[SETTLE_OUT];

static const Scene3dPlacement *settleBuild(SettleWorld *w, float dt) {
    int n, i;
    scene3dEntitiesAdvanceIn(w->es, dt);
    n = scene3dEntitiesBuildIn(w->es, gSettleOut, SETTLE_OUT, &w->tanks, NULL,
                               NULL, w->om, NULL);
    if (n > SETTLE_OUT) n = SETTLE_OUT;
    for (i = 0; i < n; i++) {
        if ((gSettleOut[i].kind == SCENE3D_MODEL_TANK ||
             gSettleOut[i].kind == SCENE3D_MODEL_TANK_BOAT) &&
            !(gSettleOut[i].flags & SCENE3D_ENT_EFFECT)) {
            return &gSettleOut[i];
        }
    }
    return NULL;
}

/* The tank alone at (x, z), its first build. */
static const Scene3dPlacement *settleAt(SettleWorld *w, float x, float z,
                                        bool boat) {
    scene3dEntitiesResetIn(w->es);
    settleTank(w, x, z, boat);
    return settleBuild(w, 0.0f);
}

/* The rubble the ground builder lays on a square in the plain look is in
 * its table: the table's highest top is the highest point of what the
 * square's chunk has over that square (at least that of what lies more
 * than a cell in from its edge), and the ground round the pieces is 0. A
 * square that is not rubble has no table. */
int run_scene3d_settle_rubble_tops(void) {
    SettleWorld w;
    uint8_t tops[SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
    Scene3dMesh chunk;
    float highest = 0.0f, all = 0.0f, most = 0.0f;
    int zeros = 0, i, j;
    uint32_t v;
    UT_ASSERT(settleWorld(&w));
    UT_ASSERT(scene3dGroundRubbleTopsIn(w.seen, w.om, NULL, SETTLE_RUBBLE_X,
                                        SETTLE_RUBBLE_Y, tops));
    for (i = 0; i < SCENE3D_SETTLE_GRID; i++) {
        for (j = 0; j < SCENE3D_SETTLE_GRID; j++) {
            float t = (float)tops[i][j] * SCENE3D_SETTLE_TOP_UNIT;
            if (t > most) most = t;
            zeros += tops[i][j] == 0;
        }
    }
    scene3dMeshInit(&chunk);
    UT_ASSERT(scene3dGroundBuildChunkIn(
        w.seen, &chunk, w.om, NULL, NULL,
        SETTLE_RUBBLE_X / SCENE3D_CHUNK_SQUARES,
        SETTLE_RUBBLE_Y / SCENE3D_CHUNK_SQUARES, SCENE3D_GROUND_STYLE_PAINTED));
    for (v = 0; v < chunk.vertCount; v++) {
        const Scene3dVertex *p = &chunk.verts[v];
        float fx = p->pos[0] - (float)SETTLE_RUBBLE_X;
        float fz = p->pos[2] - (float)SETTLE_RUBBLE_Y;
        if (!scene3dSettleSolid(p) || fx < 0.0f || fx >= 1.0f || fz < 0.0f ||
            fz >= 1.0f) {
            continue;
        }
        if (p->pos[1] > all) all = p->pos[1];
        if (fx > 0.0625f && fx < 0.9375f && fz > 0.0625f && fz < 0.9375f &&
            p->pos[1] > highest) {
            highest = p->pos[1];
        }
    }
    scene3dMeshFree(&chunk);
    UT_ASSERT_MSG(highest > 0.04f, "highest %f", (double)highest);
    UT_ASSERT_MSG(most > highest - 0.003f && most < all + 0.003f,
                  "table %f, chunk %f inside, %f in all", (double)most,
                  (double)highest, (double)all);
    UT_ASSERT_MSG(zeros > 16, "%d cells of bare ground", zeros);
    UT_ASSERT(!scene3dGroundRubbleTopsIn(w.seen, w.om, NULL, 10, 10, tops));
    UT_ASSERT(tops[3][3] == 0);
    /* The key follows the square and what is round it. */
    {
        uint32_t k = scene3dGroundRubbleKeyIn(w.seen, w.om, NULL,
                                              SETTLE_RUBBLE_X,
                                              SETTLE_RUBBLE_Y);
        UT_ASSERT(k == scene3dGroundRubbleKeyIn(w.seen, w.om, NULL,
                                                SETTLE_RUBBLE_X,
                                                SETTLE_RUBBLE_Y));
        w.om->flags[SETTLE_RUBBLE_X][SETTLE_RUBBLE_Y] |= OVERVIEW_F_MINE;
        UT_ASSERT(k != scene3dGroundRubbleKeyIn(w.seen, w.om, NULL,
                                                SETTLE_RUBBLE_X,
                                                SETTLE_RUBBLE_Y));
        w.om->flags[SETTLE_RUBBLE_X][SETTLE_RUBBLE_Y] &= ~OVERVIEW_F_MINE;
        scene3dGroundSeenSetMiniature(w.seen, true);
        UT_ASSERT(k != scene3dGroundRubbleKeyIn(w.seen, w.om, NULL,
                                                SETTLE_RUBBLE_X,
                                                SETTLE_RUBBLE_Y));
    }
    settleFree(&w);
    return 0;
}

/* The water the tank's points stand in at (x, z), facing east, as the
 * built-in look draws the swamp. */
static void settleWater(const SettleWorld *w, float x, float z,
                        float moved[SCENE3D_SETTLE_POINTS]) {
    Scene3dSwampLook look;
    int i;
    memset(&look, 0, sizeof(look));
    for (i = 0; i < SCENE3D_SETTLE_POINTS; i++) {
        Scene3dGroundKind kinds[3][3];
        float along, across, px, pz;
        int mx, my, dx, dz;
        scene3dSettlePoint(i, &along, &across);
        /* Facing east, ahead is east and its right south. */
        px = x + along;
        pz = z + across;
        mx = (int)floorf(px);
        my = (int)floorf(pz);
        for (dz = -1; dz <= 1; dz++) {
            for (dx = -1; dx <= 1; dx++) {
                kinds[dz + 1][dx + 1] = scene3dGroundKindOfTile(
                    w->om->tile[mx + dx][my + dz]);
            }
        }
        moved[i] = -SCENE3D_SETTLE_DIP *
                   scene3dSwampWaterAt(&look,
                                       (const Scene3dGroundKind (*)[3])kinds,
                                       mx, my, px, pz, 0.0f);
    }
}

/* A tank on the swamp sits down as far, and pitched and rolled as much, as
 * the water under its points says; on grass it stands as it always has; on
 * a boat nothing changes; and standing still it stays put. */
int run_scene3d_settle_swamp(void) {
    SettleWorld w;
    const Scene3dPlacement *p;
    float best = 0.0f, bx = 0.0f, bz = 0.0f, moved[SCENE3D_SETTLE_POINTS];
    float want[3], pos;
    int i, j, k;
    UT_ASSERT(settleWorld(&w));
    /* The wettest place a tank finds in the swamp's middle. */
    for (i = 0; i < 40; i++) {
        for (j = 0; j < 40; j++) {
            float x = (float)SETTLE_SWAMP_X + 3.0f + 0.1f * (float)i;
            float z = (float)SETTLE_SWAMP_Y + 3.0f + 0.1f * (float)j;
            float sum = 0.0f;
            settleWater(&w, x, z, moved);
            for (k = 0; k < SCENE3D_SETTLE_POINTS; k++) sum -= moved[k];
            if (sum > best) {
                best = sum;
                bx = x;
                bz = z;
            }
        }
    }
    UT_ASSERT_MSG(best > 0.3f * SCENE3D_SETTLE_DIP, "wettest %f",
                  (double)best);
    p = settleAt(&w, bx, bz, false);
    UT_ASSERT(p != NULL && p->kind == SCENE3D_MODEL_TANK);
    settleWater(&w, p->pos[0], p->pos[2], moved);
    scene3dSettleFit(moved, want);
    UT_ASSERT_MSG(p->pos[1] < -0.002f && p->pos[1] >= -SCENE3D_SETTLE_DIP,
                  "down %f", (double)p->pos[1]);
    UT_ASSERT(fabsf(p->pos[1] - want[0]) < 1e-4f);
    UT_ASSERT(fabsf(p->pitch - want[1]) < 1e-4f);
    UT_ASSERT(fabsf(p->roll - want[2]) < 1e-4f);
    /* Standing still it does not move. */
    pos = p->pos[1];
    for (k = 0; k < 30; k++) {
        p = settleBuild(&w, 1.0f / 60.0f);
        UT_ASSERT(p != NULL && p->pos[1] == pos);
    }
    /* On grass, level at the ground. */
    p = settleAt(&w, 40.5f, 40.5f, false);
    UT_ASSERT(p != NULL && p->pos[1] == 0.0f && p->pitch == 0.0f &&
              p->roll == 0.0f);
    /* On its boat, as it always was. */
    p = settleAt(&w, 100.5f, 100.5f, true);
    UT_ASSERT(p != NULL && p->kind == SCENE3D_MODEL_TANK_BOAT);
    UT_ASSERT(p->pitch == 0.0f && p->roll == 0.0f);
    settleFree(&w);
    return 0;
}

/* How far the worst of what lies on the rubble row stands through the
 * bottom of the tank placed at p: above 0 is a piece showing through a
 * track or the belly. */
static float settleThrough(
    const Scene3dPlacement *p,
    uint8_t tops[4][SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID]) {
    float fx = sinf(p->heading), fz = -cosf(p->heading);
    float rx = cosf(p->heading), rz = sinf(p->heading), worst = -1.0f;
    int i;
    for (i = 0; i < SCENE3D_SETTLE_CLEAR_POINTS; i++) {
        float a, c, bottom, x, z, top, at;
        int sq;
        scene3dSettleClearPoint(i, &a, &c, &bottom);
        x = p->pos[0] + fx * a + rx * c;
        z = p->pos[2] + fz * a + rz * c;
        sq = (int)floorf(x) - SETTLE_RUBBLE_X;
        if (sq < 0 || sq > 3 || (int)floorf(z) != SETTLE_RUBBLE_Y) continue;
        top = scene3dSettleLift(scene3dSettleTopAt(
            (const uint8_t (*)[SCENE3D_SETTLE_GRID])tops[sq],
            x - floorf(x), z - floorf(z)));
        at = p->pos[1] + a * tanf(p->pitch) - c * tanf(p->roll) + bottom;
        if (top - at > worst) worst = top - at;
    }
    return worst;
}

/* A tank driving onto the rubble rises over the pieces under its tracks,
 * eased, its tracks and belly never through any of them and at times
 * resting on one; with no time passing (a pause) it does not move; and one
 * already on the rubble when first seen sits there at once. */
int run_scene3d_settle_rubble(void) {
    static uint8_t tops[4][SCENE3D_SETTLE_GRID][SCENE3D_SETTLE_GRID];
    SettleWorld w;
    const Scene3dPlacement *p;
    float high = 0.0f, was, worst = -1.0f;
    int k, on = 0;
    UT_ASSERT(settleWorld(&w));
    for (k = 0; k < 4; k++) {
        UT_ASSERT(scene3dGroundRubbleTopsIn(w.seen, w.om, NULL,
                                            SETTLE_RUBBLE_X + k,
                                            SETTLE_RUBBLE_Y, tops[k]));
    }
    /* From the grass west of the row, east along it. */
    p = settleAt(&w, (float)SETTLE_RUBBLE_X - 1.0f,
                 (float)SETTLE_RUBBLE_Y + 0.5f, false);
    UT_ASSERT(p != NULL && p->pos[1] == 0.0f);
    for (k = 1; k <= 120; k++) {
        settleTank(&w, (float)SETTLE_RUBBLE_X - 1.0f + 0.03f * (float)k,
                   (float)SETTLE_RUBBLE_Y + 0.5f, false);
        p = settleBuild(&w, 1.0f / 60.0f);
        UT_ASSERT(p != NULL);
        UT_ASSERT_MSG(p->pos[1] >= -1e-6f &&
                          p->pos[1] <= 2.0f * SCENE3D_SETTLE_LIFT,
                      "build %d: %f", k, (double)p->pos[1]);
        {
            float through = settleThrough(p, tops);
            UT_ASSERT_MSG(through < 1e-4f, "build %d: %f through", k,
                          (double)through);
            if (through > worst) worst = through;
        }
        if (p->pos[1] > high) high = p->pos[1];
        on += p->pos[1] > 0.002f;
    }
    UT_ASSERT_MSG(high > 0.04f, "highest %f", (double)high);
    UT_ASSERT_MSG(worst > -0.01f, "nearest piece %f under", (double)worst);
    UT_ASSERT_MSG(on > 20, "%d builds lifted", on);
    /* A pause: the tank moves on in the lists, no time passes, and the
       hull's settling stays where it was. */
    was = p->pos[1];
    settleTank(&w, (float)SETTLE_RUBBLE_X + 2.7f, (float)SETTLE_RUBBLE_Y + 0.5f,
               false);
    p = settleBuild(&w, 0.0f);
    UT_ASSERT(p != NULL && fabsf(p->pos[1] - was) < 1e-6f);
    settleFree(&w);
    return 0;
}

/* How many rings are on the water in the builder's lists, and the largest
 * of them. */
static int settleRipples(SettleWorld *w, float dt, float *largest) {
    const Scene3dPlacement *out = gSettleOut;
    int i, n, rings = 0;
    scene3dEntitiesAdvanceIn(w->es, dt);
    n = scene3dEntitiesBuildIn(w->es, gSettleOut, SETTLE_OUT, &w->tanks, NULL,
                               NULL, w->om, NULL);
    if (n > SETTLE_OUT) n = SETTLE_OUT;
    for (i = 0; i < n; i++) {
        if (out[i].kind == SCENE3D_MODEL_RIPPLE &&
            out[i].param < SCENE3D_RIPPLE_PARAMS) {
            rings++;
            if (out[i].scale > *largest) *largest = out[i].scale;
        }
    }
    return rings;
}

/* The builds of the tank driving east along z from x0 for n builds of
 * 1/60 second at the game's speed: the most rings seen at once. */
static int settleDriveRings(SettleWorld *w, float x0, float z, int n,
                            float *largest) {
    int k, most = 0;
    for (k = 0; k < n; k++) {
        int c;
        settleTank(w, x0 + (1.4f / 60.0f) * (float)k, z, false);
        c = settleRipples(w, 1.0f / 60.0f, largest);
        if (c > most) most = c;
    }
    return most;
}

/* The view at a quality, with no bubbles coming up on the swamp, so that
 * the rings counted are the tank's. */
static void settleQuality(SettleWorld *w, uint32_t quality) {
    Scene3dDetail detail;
    scene3dDetailOfQuality(quality, &detail);
    detail.ambient = 0;
    scene3dEntitiesSetDetailIn(w->es, &detail);
}

/* A tank driving into the swamp and through it sends small rings out on
 * its water, none bigger than SCENE3D_SETTLE_RING_SIZE of a shell's and
 * all gone within SCENE3D_SETTLE_RING_LIFE of stopping; standing in it,
 * paused, or with the fewest effects it sends none. */
int run_scene3d_settle_swamp_rings(void) {
    SettleWorld w;
    float largest = 0.0f, z = (float)SETTLE_SWAMP_Y + 4.5f;
    int most, k;
    UT_ASSERT(settleWorld(&w));
    /* The line across the swamp whose tracks find the most water. */
    {
        int best = -1, j, q;
        for (j = 0; j < 90; j++) {
            float zz = (float)SETTLE_SWAMP_Y + 0.5f + 0.1f * (float)j;
            float mv[SCENE3D_SETTLE_POINTS];
            int wetc = 0;
            for (k = 0; k < 300; k += 3) {
                settleWater(&w,
                            (float)SETTLE_SWAMP_X - 1.5f +
                                (1.4f / 60.0f) * (float)k,
                            zz, mv);
                for (q = 0; q < SCENE3D_SETTLE_POINTS; q++) {
                    wetc += mv[q] < -SCENE3D_SETTLE_WET * SCENE3D_SETTLE_DIP;
                }
            }
            if (wetc > best) {
                best = wetc;
                z = zz;
            }
        }
        UT_ASSERT_MSG(best > 0, "no water along the swamp");
    }
    settleQuality(&w, SCENE3D_QUALITY_HIGH);
    settleAt(&w, (float)SETTLE_SWAMP_X - 1.5f, z, false);
    most = settleDriveRings(&w, (float)SETTLE_SWAMP_X - 1.5f, z, 300,
                            &largest);
    UT_ASSERT_MSG(most > 0, "no rings");
    UT_ASSERT_MSG(most <= 2 * (int)(SCENE3D_SETTLE_RING_LIFE /
                                    SCENE3D_SETTLE_RING_GAP + 1.0f) + 2,
                  "%d rings at once", most);
    UT_ASSERT_MSG(largest <= SCENE3D_SETTLE_RING_SIZE + 1e-5f, "ring %f",
                  (double)largest);
    /* Standing where it stopped: the rings fade and no more come. */
    for (k = 0; k < 60; k++) settleBuild(&w, 1.0f / 60.0f);
    UT_ASSERT(settleRipples(&w, 1.0f / 60.0f, &largest) == 0);
    /* Paused, moved on through the water in the lists: none. */
    for (k = 0; k < 120; k++) {
        settleTank(&w, (float)SETTLE_SWAMP_X + 0.03f * (float)k, z, false);
        UT_ASSERT(settleRipples(&w, 0.0f, &largest) == 0);
    }
    /* The fewest effects: none. */
    settleQuality(&w, SCENE3D_QUALITY_LOW);
    settleAt(&w, (float)SETTLE_SWAMP_X - 1.5f, z, false);
    UT_ASSERT(settleDriveRings(&w, (float)SETTLE_SWAMP_X - 1.5f, z, 300,
                               &largest) == 0);
    settleFree(&w);
    return 0;
}
