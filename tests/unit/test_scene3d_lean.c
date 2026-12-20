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
 * A tank leaning in a crater on ground with no heights,
 * its barrel raised to the ground ahead, and its muzzle
 * flash and shells starting from the raised barrel's tip
 * (Leaning in scene3d_entities.c, Raising the barrel in
 * scene3d_entities.h).
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_types.h"

#define LEAN_PI 3.14159265359f
#define LEAN_OUT 128
#define LEAN_PLAYER 3
#define LEAN_MUZZLE_X 100.1f /* a tank going into the lone crater */

/* A map of grass with the craters, road, river and boat the tests stand
 * tanks on, as both the overview and the view's record of the ground. */
typedef struct LeanWorld {
    OverviewMap *om;
    Scene3dGroundSeen *seen;
    Scene3dEntityState *es;
    screenTanks tanks;
} LeanWorld;

static void leanSet(LeanWorld *w, int x, int y, uint8_t tile) {
    w->om->tile[x][y] = tile;
    w->seen->tile[x][y] = tile;
}

/* A lone crater at (100, 100); a trench of five joined craters along
 * y = 120 from x = 100; a road at (110, 100) with a crater beside it at
 * (111, 100); a river at x = 130..131 from y = 95 to 105, with a crater at
 * (129, 100) beside it and a boat at (130, 103). */
static bool leanWorld(LeanWorld *w) {
    int x;
    memset(w, 0, sizeof(*w));
    w->om = calloc(1, sizeof(*w->om));
    w->seen = malloc(sizeof(*w->seen));
    w->es = scene3dEntityStateCreate();
    if (w->om == NULL || w->seen == NULL || w->es == NULL) return false;
    scene3dGroundSeenReset(w->seen);
    scene3dGroundSeenSetStyle(w->seen, SCENE3D_GROUND_STYLE_PAINTED);
    memset(w->om->tile, GRASS, sizeof(w->om->tile));
    memset(w->seen->tile, GRASS, sizeof(w->seen->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        int y;
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            w->om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    leanSet(w, 100, 100, CRATER);
    for (x = 100; x < 105; x++) leanSet(w, x, 120, CRATER);
    leanSet(w, 110, 100, ROAD_SOLID);
    leanSet(w, 111, 100, CRATER);
    for (x = 95; x <= 105; x++) {
        leanSet(w, 130, x, RIVER_SOLID);
        leanSet(w, 131, x, RIVER_SOLID);
    }
    leanSet(w, 129, 100, CRATER);
    leanSet(w, 130, 103, BOAT_0);
    w->om->generation = 1;
    scene3dEntityStateSetGround(w->es, w->seen);
    scene3dEntitiesLeanInMatrixIn(w->es, true);
    scene3dEntitiesSetEffectsIn(w->es, true);
    scene3dEntitiesSetWallClockIn(w->es, false);
    return true;
}

static void leanFree(LeanWorld *w) {
    scene3dEntityStateDestroy(w->es);
    free(w->seen);
    free(w->om);
}

/* Puts the one tank in the lists at (x, z) facing heading. */
static void leanTank(LeanWorld *w, float x, float z, float heading,
                     uint8_t frame) {
    float cx = x - 0.5f, cz = z - 0.5f;
    int angle = (int)floorf(heading * 256.0f / (2.0f * LEAN_PI) + 0.5f);
    memset(&w->tanks, 0, sizeof(w->tanks));
    w->tanks.numTanksScreen = 1;
    w->tanks.pos[0].mx = (BYTE)floorf(cx);
    w->tanks.pos[0].my = (BYTE)floorf(cz);
    w->tanks.pos[0].wx = (BYTE)((cx - floorf(cx)) * 256.0f);
    w->tanks.pos[0].wy = (BYTE)((cz - floorf(cz)) * 256.0f);
    w->tanks.pos[0].angle = (BYTE)(angle & 255);
    w->tanks.pos[0].frame = frame;
    w->tanks.pos[0].playerNum = LEAN_PLAYER;
}

/* The heading the lists give a tank for `heading`, a 256th of a turn. */
static float leanHeading(float heading) {
    int angle = (int)floorf(heading * 256.0f / (2.0f * LEAN_PI) + 0.5f);
    return scene3dEntityHeadingFromAngle((uint8_t)(angle & 255));
}

static Scene3dPlacement gLeanOut[LEAN_OUT];

/* Builds once, dt after the last, and gives back the tank's placement. */
static const Scene3dPlacement *leanBuild(LeanWorld *w,
                                         const screenBullets *bullets,
                                         float dt, int *count) {
    int n, i;
    scene3dEntitiesAdvanceIn(w->es, dt);
    n = scene3dEntitiesBuildIn(w->es, gLeanOut, LEAN_OUT, &w->tanks, NULL,
                               bullets, w->om, NULL);
    if (n > LEAN_OUT) n = LEAN_OUT;
    if (count != NULL) *count = n;
    for (i = 0; i < n; i++) {
        if ((gLeanOut[i].kind == SCENE3D_MODEL_TANK ||
             gLeanOut[i].kind == SCENE3D_MODEL_TANK_BOAT) &&
            !(gLeanOut[i].flags & SCENE3D_ENT_EFFECT)) {
            return &gLeanOut[i];
        }
    }
    return NULL;
}

/* The tank alone at (x, z) facing heading, its first build. */
static const Scene3dPlacement *leanAt(LeanWorld *w, float x, float z,
                                      float heading) {
    scene3dEntitiesResetIn(w->es);
    leanTank(w, x, z, heading, TANK_SELF_0);
    return leanBuild(w, NULL, 0.0f, NULL);
}

/* The ground under a point of a placed tank's hull, in the model's own
 * space, less where the drawn hull's underside is there: below 0 where the
 * hull sinks into the ground. */
static float leanClear(const LeanWorld *w, const Scene3dPlacement *p,
                       float right, float ahead) {
    float m[16], at[4];
    scene3dEntityModelMatrixIn(w->es, p, m);
    scene3dMatTransform(at, m, right, 0.0f, -ahead, 1.0f);
    return at[1] - scene3dGroundHeightAtIn(w->seen, NULL, at[0], at[2]);
}

/* With no heights and no crater about, a tank stands level at the ground's
 * height whichever way it faces, its barrel unraised. */
int run_scene3d_lean_flat(void) {
    LeanWorld w;
    int k;
    UT_ASSERT(leanWorld(&w));
    for (k = 0; k < 16; k++) {
        const Scene3dPlacement *p =
            leanAt(&w, 60.3f + 0.07f * (float)k, 60.6f,
                   (float)k * LEAN_PI / 8.0f);
        UT_ASSERT(p != NULL && p->kind == SCENE3D_MODEL_TANK);
        UT_ASSERT(p->pitch == 0.0f && p->roll == 0.0f && p->gun == 0.0f);
        UT_ASSERT(p->pos[1] == 0.0f && p->param == 0);
    }
    leanFree(&w);
    return 0;
}

/* Halfway onto the lone crater's rim, from each of eight ways: going in
 * the nose is down, climbing out it is up, and it is near level across. */
int run_scene3d_lean_crater_rim(void) {
    LeanWorld w;
    int k;
    UT_ASSERT(leanWorld(&w));
    for (k = 0; k < 8; k++) {
        float h = leanHeading((float)k * LEAN_PI / 4.0f);
        float fx = sinf(h), fz = -cosf(h);
        const Scene3dPlacement *p;
        /* Going in: behind the middle, facing it. */
        p = leanAt(&w, 100.5f - fx * 0.5f, 100.5f - fz * 0.5f, h);
        UT_ASSERT(p != NULL);
        UT_ASSERT_MSG(p->pitch < -0.12f, "heading %d in: pitch %f", k,
                      (double)p->pitch);
        UT_ASSERT_MSG(fabsf(p->roll) < 0.05f, "heading %d in: roll %f", k,
                      (double)p->roll);
        /* Climbing out: past the middle, facing away. */
        p = leanAt(&w, 100.5f + fx * 0.5f, 100.5f + fz * 0.5f, h);
        UT_ASSERT(p != NULL);
        UT_ASSERT_MSG(p->pitch > 0.12f, "heading %d out: pitch %f", k,
                      (double)p->pitch);
        UT_ASSERT_MSG(fabsf(p->roll) < 0.05f, "heading %d out: roll %f", k,
                      (double)p->roll);
        /* In the middle of the bowl it sits level, lower than the grass. */
        p = leanAt(&w, 100.5f, 100.5f, h);
        UT_ASSERT(p != NULL);
        UT_ASSERT(fabsf(p->pitch) < 0.02f && fabsf(p->roll) < 0.02f);
        /* Its hull reaches across the bowl and rests on its corners. */
        UT_ASSERT_MSG(p->pos[1] < -0.05f, "middle %f, ground %f",
                      (double)p->pos[1],
                      (double)scene3dGroundHeightAtIn(w.seen, NULL, 100.5f,
                                                      100.5f));
    }
    leanFree(&w);
    return 0;
}

/* Across the rim sideways, one track in the bowl: that side is down. */
int run_scene3d_lean_crater_roll(void) {
    LeanWorld w;
    const Scene3dPlacement *p;
    UT_ASSERT(leanWorld(&w));
    /* Facing east on the bowl's north rim: its right is to the south, in
       the bowl. */
    p = leanAt(&w, 100.5f, 100.5f - 0.42f, LEAN_PI * 0.5f);
    UT_ASSERT(p != NULL);
    UT_ASSERT_MSG(p->roll > 0.12f, "roll %f", (double)p->roll);
    UT_ASSERT(fabsf(p->pitch) < 0.05f);
    /* Facing west there, its left is in the bowl. */
    p = leanAt(&w, 100.5f, 100.5f - 0.42f, LEAN_PI * 1.5f);
    UT_ASSERT(p != NULL);
    UT_ASSERT_MSG(p->roll < -0.12f, "roll %f", (double)p->roll);
    leanFree(&w);
    return 0;
}

/* Driving across the trench of joined craters and along it: in and out as
 * at a lone crater, level along its floor, and smooth all the way, every
 * step of a fiftieth of a square moving the lean and the barrel a little;
 * never sunk into the ground under its hull's corners and edges. */
int run_scene3d_lean_trench(void) {
    LeanWorld w;
    const Scene3dPlacement *p;
    float last[3] = { 0.0f, 0.0f, 0.0f }, most = 0.0f, deepest = 0.0f;
    float lowest = 1.0f, high = -1.0f, low = 1.0f;
    int k;
    UT_ASSERT(leanWorld(&w));
    /* South across it, from the grass north of it to the grass south. */
    scene3dEntitiesResetIn(w.es);
    for (k = 0; k <= 150; k++) {
        float z = 118.5f + 0.02f * (float)k;
        int c;
        leanTank(&w, 102.5f, z, LEAN_PI, TANK_SELF_8);
        p = leanBuild(&w, NULL, k == 0 ? 0.0f : 1.0f / 60.0f, NULL);
        UT_ASSERT(p != NULL);
        if (p->pitch > high) high = p->pitch;
        if (p->pitch < low) low = p->pitch;
        if (p->pos[1] < deepest) deepest = p->pos[1];
        if (k > 0) {
            float d0 = fabsf(p->pitch - last[0]);
            float d1 = fabsf(p->roll - last[1]);
            float d2 = fabsf(p->gun - last[2]);
            float d = d0 > d1 ? d0 : d1;
            if (d2 > d) d = d2;
            if (d > most) most = d;
        }
        last[0] = p->pitch;
        last[1] = p->roll;
        last[2] = p->gun;
        /* The corners and the middles of the hull's sides. */
        for (c = 0; c < 8; c++) {
            static const float kAt[8][2] = {
                { -0.31f, 0.4f }, { 0.31f, 0.4f }, { -0.31f, -0.4f },
                { 0.31f, -0.4f }, { -0.31f, 0.0f }, { 0.31f, 0.0f },
                { 0.0f, 0.4f },   { 0.0f, -0.4f }
            };
            float clear = leanClear(&w, p, kAt[c][0], kAt[c][1]);
            if (clear < lowest) lowest = clear;
        }
    }
    UT_ASSERT_MSG(low < -0.15f && high > 0.15f, "pitch %f to %f", (double)low,
                  (double)high);
    UT_ASSERT_MSG(deepest < -0.15f, "deepest %f", (double)deepest);
    UT_ASSERT_MSG(most < 0.06f, "a step moved it %f", (double)most);
    UT_ASSERT_MSG(lowest > -0.035f, "sunk %f into the ground", (double)lowest);
    /* Along the middle of its floor, facing east, it is near level. */
    p = leanAt(&w, 102.0f, 120.5f, LEAN_PI * 0.5f);
    UT_ASSERT(p != NULL);
    UT_ASSERT_MSG(fabsf(p->pitch) < 0.05f && fabsf(p->roll) < 0.05f,
                  "floor: pitch %f roll %f", (double)p->pitch,
                  (double)p->roll);
    UT_ASSERT(p->pos[1] < -0.15f);
    leanFree(&w);
    return 0;
}

/* Boats, wading tanks and tanks on a road, by the water or on a bridge lean
 * on nothing on ground with no heights. */
int run_scene3d_lean_not_here(void) {
    LeanWorld w;
    const Scene3dPlacement *p;
    int count;
    UT_ASSERT(leanWorld(&w));
    /* On the road, its nose over the crater beside it. */
    p = leanAt(&w, 110.6f, 100.5f, LEAN_PI * 0.5f);
    UT_ASSERT(p != NULL && p->pitch == 0.0f && p->roll == 0.0f);
    /* In the crater by the river: its corners are over the bank. */
    p = leanAt(&w, 129.4f, 100.5f, LEAN_PI * 0.5f);
    UT_ASSERT(p != NULL && p->pitch == 0.0f && p->roll == 0.0f);
    /* Wading in the river. */
    p = leanAt(&w, 130.6f, 98.5f, 0.0f);
    UT_ASSERT(p != NULL && p->kind == SCENE3D_MODEL_TANK);
    UT_ASSERT(p->pitch == 0.0f && p->roll == 0.0f && p->gun == 0.0f);
    /* On a boat. */
    scene3dEntitiesResetIn(w.es);
    leanTank(&w, 130.5f, 103.5f, 0.0f, TANK_SELFBOAT_0);
    p = leanBuild(&w, NULL, 0.0f, &count);
    UT_ASSERT(p != NULL && p->kind == SCENE3D_MODEL_TANK_BOAT);
    UT_ASSERT(p->pitch == 0.0f && p->roll == 0.0f && p->gun == 0.0f);
    leanFree(&w);
    return 0;
}

/* The barrel: unraised on level ground, raised in the bowl to point over
 * the rim, never past SCENE3D_GUN_LIFT_MAX however deep the hole, and none
 * for a model with no gun part. */
int run_scene3d_lean_gun(void) {
    LeanWorld w;
    const Scene3dPlacement *p;
    Scene3dFixedPoints pts;
    uint8_t *heights;
    int x, y;
    UT_ASSERT(leanWorld(&w));
    p = leanAt(&w, 70.5f, 70.5f, 0.3f);
    UT_ASSERT(p != NULL && p->gun == 0.0f);
    /* In the bowl's middle facing out of it, each of four ways. */
    for (x = 0; x < 4; x++) {
        p = leanAt(&w, 100.5f, 100.5f, (float)x * LEAN_PI * 0.5f);
        UT_ASSERT(p != NULL);
        UT_ASSERT_MSG(p->gun > 0.1f && p->gun <= SCENE3D_GUN_LIFT_MAX,
                      "way %d: %f", x, (double)p->gun);
    }
    /* Facing down into the bowl from its rim, the ground ahead falls: the
       barrel is raised only as far as the shells' path climbs past it. */
    p = leanAt(&w, 100.5f, 99.9f, LEAN_PI);
    UT_ASSERT(p != NULL && p->gun >= 0.0f && p->gun <= SCENE3D_GUN_LIFT_MAX);
    /* At the foot of a deep pit in ground with heights: held at the most. */
    heights = calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    UT_ASSERT(heights != NULL);
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            SCENE3D_HEIGHT_AT(heights, x, y) = 8;
        }
    }
    SCENE3D_HEIGHT_AT(heights, 70, 70) = 0;
    scene3dEntitiesResetIn(w.es);
    leanTank(&w, 70.5f, 70.5f, 0.0f, TANK_SELF_0);
    scene3dEntitiesAdvanceIn(w.es, 0.0f);
    scene3dEntitiesBuildIn(w.es, gLeanOut, LEAN_OUT, &w.tanks, NULL, NULL,
                           w.om, heights);
    UT_ASSERT_MSG(gLeanOut[0].gun == SCENE3D_GUN_LIFT_MAX, "pit: %f",
                  (double)gLeanOut[0].gun);
    free(heights);
    /* A model with no gun part. */
    scene3dFixedPointsBuiltIn(&pts);
    pts.gunTurns = false;
    scene3dEntitiesSetPointsIn(w.es, &pts);
    p = leanAt(&w, 100.5f, 100.5f, 0.0f);
    UT_ASSERT(p != NULL && p->gun == 0.0f);
    scene3dEntitiesSetPointsIn(w.es, NULL);
    leanFree(&w);
    return 0;
}

/* Where the tip of the barrel is drawn: the muzzle turned up about the gun
 * parts' back end, leaned with the hull and placed with it, as the drawer
 * draws the model. */
static void leanTip(const Scene3dPlacement *p, const Scene3dFixedPoints *pts,
                    float tip[3]) {
    float m[16], lean[16], at[4];
    float dy = pts->muzzleHeight - pts->gunPivotHeight;
    float dz = pts->gunPivotAhead - pts->muzzleAhead;
    float c = cosf(p->gun), s = sinf(p->gun);
    scene3dMatModel(m, p->pos[0], p->pos[1], p->pos[2], p->heading, 1.0f);
    scene3dModelLeanMatrix(lean, p->pitch, p->roll);
    scene3dMatMul(m, m, lean);
    scene3dMatTransform(at, m, 0.0f, pts->gunPivotHeight + dy * c - dz * s,
                        -pts->gunPivotAhead + dy * s + dz * c, 1.0f);
    tip[0] = at[0];
    tip[1] = at[1];
    tip[2] = at[2];
}

/* A tank in a crater, leaning on its rim with its barrel raised, fires: the
 * flash is at the tip of the barrel as drawn, the new shell comes out of the
 * barrel on its line and eases onto its usual path, which it is on from
 * SCENE3D_GUN_SHELL_JOIN past the tip, with no jump between builds. A model
 * with no gun part flashes at its leaned muzzle. */
int run_scene3d_lean_muzzle(void) {
    LeanWorld w;
    Scene3dFixedPoints pts;
    struct screenBulletsObj shot;
    screenBullets list = &shot;
    const Scene3dPlacement *p;
    int run;
    UT_ASSERT(leanWorld(&w));
    scene3dEntitiesSetQualityIn(w.es, SCENE3D_QUALITY_HIGH);
    for (run = 0; run < 2; run++) {
        float tip[3] = { 0.0f, 0.0f, 0.0f }, lastY = 0.0f, lastPath = 0.0f;
        float path, x0;
        int count, i, k, flashes = 0;
        scene3dFixedPointsBuiltIn(&pts);
        pts.gunTurns = run == 0;
        scene3dEntitiesSetPointsIn(w.es, &pts);
        /* Going down into the bowl to the east, nose down, the far rim
           ahead. */
        scene3dEntitiesResetIn(w.es);
        leanTank(&w, LEAN_MUZZLE_X, 100.5f, LEAN_PI * 0.5f, TANK_SELF_4);
        p = leanBuild(&w, NULL, 0.0f, NULL);
        UT_ASSERT_MSG(p != NULL && p->pitch < -0.1f, "pitch %f",
                      p != NULL ? (double)p->pitch : 0.0);
        UT_ASSERT(run == 0 ? p->gun > 0.0f : p->gun == 0.0f);
        x0 = p->pos[0];
        /* The shell, new just ahead of the muzzle, then flying east. */
        for (k = 0; k < 90; k++) {
            float sx = x0 + 0.55f + 0.02f * (float)k;
            Scene3dPlacement *s = NULL, *flash = NULL;
            memset(&shot, 0, sizeof(shot));
            shot.mx = (BYTE)floorf(sx);
            shot.wx = (BYTE)((sx - floorf(sx)) * 256.0f);
            shot.my = 100;
            shot.wy = 128;
            shot.frame = SHELL_DIR4;
            p = leanBuild(&w, &list, 1.0f / 60.0f, &count);
            UT_ASSERT(p != NULL);
            for (i = 0; i < count; i++) {
                if (gLeanOut[i].kind == SCENE3D_MODEL_SHELL) s = &gLeanOut[i];
                if (gLeanOut[i].kind == SCENE3D_MODEL_MUZZLE_FLASH &&
                    gLeanOut[i].param < SCENE3D_FLASH_GROUND) {
                    flash = &gLeanOut[i];
                }
            }
            UT_ASSERT(s != NULL);
            path = scene3dGroundHeightAtIn(
                       w.seen, NULL, (float)shot.mx + (float)shot.wx / 256.0f,
                       100.5f) +
                   pts.muzzleHeight;
            if (k == 0) {
                UT_ASSERT(flash != NULL);
                flashes++;
                leanTip(p, &pts, tip);
                UT_ASSERT_MSG(fabsf(flash->pos[0] - tip[0]) < 1e-4f &&
                                  fabsf(flash->pos[1] - tip[1]) < 1e-4f &&
                                  fabsf(flash->pos[2] - tip[2]) < 1e-4f,
                              "flash %f %f %f, tip %f %f %f",
                              (double)flash->pos[0], (double)flash->pos[1],
                              (double)flash->pos[2], (double)tip[0],
                              (double)tip[1], (double)tip[2]);
                /* Near the tip it is on the barrel's line, well away from
                   where it would be drawn without it. */
                UT_ASSERT_MSG(fabsf(s->pos[1] - tip[1]) < 0.06f,
                              "shell %f tip %f", (double)s->pos[1],
                              (double)tip[1]);
                UT_ASSERT_MSG(run == 1 || fabsf(path - s->pos[1]) > 0.05f,
                              "run %d: path %f shell %f", run, (double)path,
                              (double)s->pos[1]);
            } else {
                float gone = (float)shot.mx + (float)shot.wx / 256.0f - tip[0];
                if (gone >= SCENE3D_GUN_SHELL_JOIN) {
                    UT_ASSERT(s->pos[1] == path);
                }
                /* No jump from one build to the next: a fiftieth of a
                   square on, it is never more than that higher or lower,
                   as its path under it is not. */
                UT_ASSERT_MSG(fabsf(s->pos[1] - lastY) < 0.02f &&
                                  fabsf(path - lastPath) < 0.02f,
                              "step %d: %f after %f, path %f after %f", k,
                              (double)s->pos[1], (double)lastY, (double)path,
                              (double)lastPath);
            }
            lastY = s->pos[1];
            lastPath = path;
        }
        UT_ASSERT(flashes == 1);
    }
    scene3dEntitiesSetPointsIn(w.es, NULL);
    leanFree(&w);
    return 0;
}

/* Played through a stretch given no time, a tank whose barrel is on its way
 * up holds its lean and its barrel as they are, and then goes on as if
 * there had been no stretch. */
int run_scene3d_lean_pause(void) {
    LeanWorld w;
    float straight[40][3];
    const Scene3dPlacement *p;
    int k, run;
    UT_ASSERT(leanWorld(&w));
    for (run = 0; run < 2; run++) {
        int frame = 0;
        scene3dEntitiesResetIn(w.es);
        for (k = 0; k < (run == 0 ? 40 : 60); k++) {
            bool still = run == 1 && k >= 20 && k < 40;
            float x;
            if (!still) {
                x = 99.2f + 0.03f * (float)frame;
                leanTank(&w, x, 100.5f, LEAN_PI * 0.5f, TANK_SELF_4);
            }
            p = leanBuild(&w, NULL, k == 0 || still ? 0.0f : 1.0f / 60.0f,
                          NULL);
            UT_ASSERT(p != NULL);
            if (run == 0) {
                straight[frame][0] = p->pitch;
                straight[frame][1] = p->roll;
                straight[frame][2] = p->gun;
            } else {
                int at = still ? 19 : frame;
                UT_ASSERT_MSG(p->pitch == straight[at][0] &&
                                  p->roll == straight[at][1] &&
                                  p->gun == straight[at][2],
                              "build %d (frame %d): %f %f %f, straight %f %f "
                              "%f",
                              k, at, (double)p->pitch, (double)p->roll,
                              (double)p->gun, (double)straight[at][0],
                              (double)straight[at][1],
                              (double)straight[at][2]);
            }
            if (!still) frame++;
        }
    }
    /* The barrel was on its way when the stretch began. */
    UT_ASSERT(straight[19][2] != straight[20][2]);
    leanFree(&w);
    return 0;
}

/* Where a model's gun parts turn about: the built-in tank's at the
 * mantlet's face on the muzzle's line, as its points say; the miniature
 * look's fuller tank's inside its turret; none on a model with no gun
 * part. */
int run_scene3d_lean_pivot(void) {
    Scene3dMesh m;
    Scene3dFixedPoints pts;
    float height = -1.0f, ahead = -1.0f;
    scene3dMeshInit(&m);
    scene3dFixedPointsBuiltIn(&pts);
    UT_ASSERT(scene3dModelTank(&m, kScene3dColourSelf));
    UT_ASSERT(scene3dMeshGunPivot(&m, &height, &ahead));
    UT_ASSERT(pts.gunTurns);
    UT_ASSERT_MSG(fabsf(height - pts.gunPivotHeight) < 1e-4f &&
                      fabsf(ahead - pts.gunPivotAhead) < 1e-4f,
                  "built-in: %f %f", (double)height, (double)ahead);
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dModelTankFull(&m, kScene3dColourSelf));
    UT_ASSERT(scene3dMeshGunPivot(&m, &height, &ahead));
    UT_ASSERT_MSG(fabsf(height - SCENE3D_TANK_MUZZLE_HEIGHT) < 0.02f &&
                      ahead > -0.1f && ahead < 0.2f,
                  "fuller: %f %f", (double)height, (double)ahead);
    scene3dMeshClear(&m);
    UT_ASSERT(scene3dModelBoat(&m));
    height = ahead = 7.0f;
    UT_ASSERT(!scene3dMeshGunPivot(&m, &height, &ahead));
    UT_ASSERT(height == 7.0f && ahead == 7.0f);
    scene3dMeshFree(&m);
    return 0;
}
