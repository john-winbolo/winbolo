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
 * The 3D view's hull keeping to the way the tank travels
 * (scene3dEntitiesSetHullFollowsIn) through a long drive of
 * turns: both ways, many full circles, slow turns on rough
 * ground that leave the angle part way between whole
 * numbers, stops and runs; long turns held at the game's
 * rates, and turns of one sixteenth. Then each tank placed
 * by the model it is drawn with, on land and on a boat, the
 * mark a turret's vertex carries, and the built-in tanks'
 * turrets.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "util.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_types.h"

#define HULL_PLAYER 3
#define HULL_OUT    64
#define HULL_TWO_PI 6.2831853f
#define HULL_STEP   (HULL_TWO_PI / 16.0f)

static Scene3dPlacement gHullOut[HULL_OUT];

/* The listed tank's hull, on land or on a boat, or NULL when it is not
 * placed. */
static const Scene3dPlacement *hullBuild(Scene3dEntityState *es,
                                         const screenTanks *tanks,
                                         const OverviewMap *om, float dt) {
    int n, i;
    scene3dEntitiesAdvanceIn(es, dt);
    n = scene3dEntitiesBuildIn(es, gHullOut, HULL_OUT, tanks, NULL, NULL, om,
                               NULL);
    if (n > HULL_OUT) n = HULL_OUT;
    for (i = 0; i < n; i++) {
        if ((gHullOut[i].kind == SCENE3D_MODEL_TANK ||
             gHullOut[i].kind == SCENE3D_MODEL_TANK_BOAT) &&
            !(gHullOut[i].flags & SCENE3D_ENT_EFFECT)) {
            return &gHullOut[i];
        }
    }
    return NULL;
}

/* How far apart two headings are, the shortest way round. */
static float hullApart(float a, float b) {
    return fabsf(remainderf(a - b, HULL_TWO_PI));
}

/* A map of one ground everywhere, all of it seen. */
static OverviewMap *hullMap(BYTE ground) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int mx, my;
    if (om == NULL) return NULL;
    memset(om->tile, ground, sizeof(om->tile));
    for (mx = 0; mx < MAP_ARRAY_SIZE; mx++) {
        for (my = 0; my < MAP_ARRAY_SIZE; my++) {
            om->flags[mx][my] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    om->generation = 1;
    return om;
}

/* One tank listed at (x, z) in squares, at this angle and frame. */
static void hullList(screenTanks *tanks, float x, float z, float angle,
                     int frame) {
    memset(tanks, 0, sizeof(*tanks));
    tanks->numTanksScreen = 1;
    tanks->pos[0].mx = (BYTE)floorf(x - 0.5f);
    tanks->pos[0].my = (BYTE)floorf(z - 0.5f);
    tanks->pos[0].wx = (BYTE)((x - 0.5f - floorf(x - 0.5f)) * 256.0f);
    tanks->pos[0].wy = (BYTE)((z - 0.5f - floorf(z - 0.5f)) * 256.0f);
    tanks->pos[0].angle = (BYTE)((int)angle & 255);
    tanks->pos[0].frame = (BYTE)frame;
    tanks->pos[0].playerNum = HULL_PLAYER;
}

/* A game tick of turning as tankTurn does it: the first six ticks of a
 * turn at an eighth of the ground's rate, then the full rate, wrapped the
 * way the game wraps it. */
static float hullTurn(float angle, float rate, int dirTurn, int *held) {
    float amount = rate;
    if (*held < 6) {
        (*held)++;
        amount /= 8.0f;
    }
    angle += dirTurn < 0 ? -amount : amount;
    if (angle < 0.0f) angle = (float)BRADIANS_MAX + angle;
    if (angle > (float)BRADIANS_MAX) angle = angle - (float)BRADIANS_MAX;
    return angle;
}

/* A long drive of turns. The tank's own entry is listed as the client
 * lists it (client_render.c): the angle cut to a whole number and the
 * frame from the game's own rounding of the angle with its fraction, the
 * sixteenth it travels along. Each frame the hull is within one sixteenth
 * of where the tank aims and one and a half of the way it goes (it trails a
 * turning aim by a little over half a sixteenth, and the way it goes is up
 * to half a sixteenth ahead of the aim), and once neither the way nor the
 * angle has changed for half a second it is exactly that way: after any
 * number of turns, at any angle the turns leave, moving or stopped. The
 * turret's turn from the hull always comes to where the tank aims. */
int run_scene3d_hull_follows_travel(void) {
    static const float kRates[] = { 1.0f, 0.5f, 0.25f }; /* grass, forest,
                                                             rubble */
    OverviewMap *om = hullMap(GRASS);
    Scene3dEntityState *es = scene3dEntityStateCreate();
    screenTanks tanks;
    const float dt = 1.0f / 50.0f;
    float angle = 3.0f;
    float x = 120.0f, z = 120.0f;
    uint32_t seed = 12345u;
    int lastDir = -1, lastAngle = -1, sameFor = 0, held = 0, turn = 0;
    int left = 0, frame;
    int settledChecks = 0, wraps = 0, fractions = 0, rc = 0;
    float rate = 1.0f, worstWant = 0.0f, worstAim = 0.0f;
    bool moving = true;

    UT_CHECK(om != NULL && es != NULL);
    scene3dEntitiesSetTurretsIn(es, true, false);
    scene3dEntitiesSetHullFollowsIn(es, true);
    scene3dEntitiesSetWallClockIn(es, false);

    for (frame = 0; frame < 60000; frame++) {
        const Scene3dPlacement *p;
        int dir;
        float aim, hull, prev = angle;

        /* Every so often a new order: turn left or right for a while, or
           go straight; run or stop; on grass or on rough ground. */
        if (left-- <= 0) {
            seed = seed * 1664525u + 1013904223u;
            turn = (int)((seed >> 8) % 3u) - 1;
            left = 5 + (int)((seed >> 12) % 400u);
            rate = kRates[(seed >> 20) % 3u];
            moving = ((seed >> 24) & 3u) != 0u;
            held = 0;
        }
        if (turn != 0) angle = hullTurn(angle, rate, turn, &held);
        if (angle < prev - 128.0f || angle > prev + 128.0f) wraps++;
        if (angle != floorf(angle)) fractions++;

        /* The way it travels: the sixteenth the game rounds its angle to. */
        dir = utilGetDir(angle);
        if (moving) {
            /* Along that sixteenth, a little each tick. */
            x += 0.02f * sinf((float)dir * HULL_STEP);
            z -= 0.02f * cosf((float)dir * HULL_STEP);
            if (x < 20.0f || x > 230.0f) x = 120.0f;
            if (z < 20.0f || z > 230.0f) z = 120.0f;
        }
        sameFor =
            dir == lastDir && (int)angle == lastAngle ? sameFor + 1 : 0;
        lastDir = dir;
        lastAngle = (int)angle;

        hullList(&tanks, x, z, angle, TANK_SELF_0 + dir);
        p = hullBuild(es, &tanks, om, dt);
        UT_CHECK_MSG(p != NULL, "frame %d: no tank", frame);
        hull = p->heading;
        aim = scene3dEntityHeadingFromAngle(tanks.pos[0].angle);
        UT_CHECK_MSG(hullApart(p->heading + p->turret, aim) < 1e-4f,
                     "frame %d: aims %f, drawn aiming %f", frame,
                     (double)aim, (double)(p->heading + p->turret));
        if (hullApart(hull, (float)dir * HULL_STEP) > worstWant) {
            worstWant = hullApart(hull, (float)dir * HULL_STEP);
        }
        if (hullApart(hull, aim) > worstAim) worstAim = hullApart(hull, aim);
        UT_CHECK_MSG(hullApart(hull, aim) <= HULL_STEP,
                     "frame %d: aims %f, hull %f sixteenths", frame,
                     (double)(aim / HULL_STEP), (double)(hull / HULL_STEP));
        UT_CHECK_MSG(hullApart(hull, (float)dir * HULL_STEP) <=
                         1.5f * HULL_STEP,
                     "frame %d: angle %f goes %d, hull %f", frame,
                     (double)angle, dir, (double)(hull / HULL_STEP));
        if (sameFor >= 25) {
            settledChecks++;
            UT_CHECK_MSG(hullApart(hull, (float)dir * HULL_STEP) < 1e-3f,
                         "frame %d: angle %f goes sixteenth %d, hull at %f "
                         "sixteenths", frame, (double)angle, dir,
                         (double)(hull / HULL_STEP));
        }
    }
    /* The drive went all the way round many times, and often stopped at
       an angle between whole numbers. */
    UT_CHECK_MSG(wraps >= 20, "%d times past north", wraps);
    UT_CHECK(fractions > 1000);
    UT_CHECK(settledChecks > 10000);
    printf("    hull at most %.2f sixteenths from the way it goes, %.2f from "
           "the aim\n", (double)(worstWant / HULL_STEP),
           (double)(worstAim / HULL_STEP));

done:
    if (es != NULL) scene3dEntityStateDestroy(es);
    free(om);
    return rc;
}

/* Each tank is placed by the model it is drawn with. A tank aiming between
 * two sixteenths, with the setting on: on land, where its model has a
 * turret, its hull is on the sixteenth it travels and the turret makes up
 * the rest; on a boat, where its model has none, it faces the exact aim
 * with no turret turn. Told the boat's model has one too, the tank on the
 * boat is drawn as the one on land. With the setting off, neither turns. */
int run_scene3d_hull_per_model(void) {
    OverviewMap *land = hullMap(GRASS);
    OverviewMap *water = hullMap(RIVER);
    Scene3dEntityState *es = scene3dEntityStateCreate();
    screenTanks tanks;
    const Scene3dPlacement *p;
    const float angle = 21.0f; /* between sixteenths 1 and 2 */
    const float dt = 1.0f / 50.0f;
    int dir = utilGetDir(angle), rc = 0, i;
    float aim;

    UT_CHECK(land != NULL && water != NULL && es != NULL);
    aim = scene3dEntityHeadingFromAngle((BYTE)angle);
    UT_CHECK(hullApart(aim, (float)dir * HULL_STEP) > 0.05f);
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesSetHullFollowsIn(es, true);
    scene3dEntitiesSetTurretsIn(es, true, false);

    /* On land: snapped to the sixteenth, the turret turned the rest. */
    hullList(&tanks, 120.5f, 120.5f, angle, TANK_SELF_0 + dir);
    p = hullBuild(es, &tanks, land, dt);
    UT_CHECK(p != NULL && p->kind == SCENE3D_MODEL_TANK);
    UT_CHECK_MSG(hullApart(p->heading, (float)dir * HULL_STEP) < 1e-4f,
                 "land hull %f, sixteenth %d", (double)p->heading, dir);
    UT_CHECK(fabsf(p->turret) > 0.05f);
    UT_CHECK(hullApart(p->heading + p->turret, aim) < 1e-4f);

    /* On a boat, whose model has no turret: the exact aim, every frame. */
    for (i = 0; i < 20; i++) {
        hullList(&tanks, 120.5f, 120.5f, angle,
                 TANK_SELF_0 + TANK_BOAT_ADD + dir);
        p = hullBuild(es, &tanks, water, dt);
        UT_CHECK(p != NULL && p->kind == SCENE3D_MODEL_TANK_BOAT);
        UT_CHECK_MSG(hullApart(p->heading, aim) < 1e-5f && p->turret == 0.0f,
                     "boat frame %d: heading %f turret %f, aim %f", i,
                     (double)p->heading, (double)p->turret, (double)aim);
    }

    /* The boat's model with a turret too: snapped, as on land. */
    scene3dEntitiesSetTurretsIn(es, true, true);
    for (i = 0; i < 20; i++) {
        hullList(&tanks, 120.5f, 120.5f, angle,
                 TANK_SELF_0 + TANK_BOAT_ADD + dir);
        p = hullBuild(es, &tanks, water, dt);
    }
    UT_CHECK(p != NULL && p->kind == SCENE3D_MODEL_TANK_BOAT);
    UT_CHECK(hullApart(p->heading, (float)dir * HULL_STEP) < 1e-4f);
    UT_CHECK(hullApart(p->heading + p->turret, aim) < 1e-4f);

    /* The setting off: each faces its aim, with no turret turn. */
    scene3dEntitiesSetHullFollowsIn(es, false);
    hullList(&tanks, 120.5f, 120.5f, angle, TANK_SELF_0 + dir);
    p = hullBuild(es, &tanks, land, dt);
    UT_CHECK(p != NULL && p->kind == SCENE3D_MODEL_TANK);
    UT_CHECK(hullApart(p->heading, aim) < 1e-5f && p->turret == 0.0f);

done:
    if (es != NULL) scene3dEntityStateDestroy(es);
    free(land);
    free(water);
    return rc;
}

/* Of one built-in model: whether it has a turret and where it turns, how
 * many of its vertices turn, and whether every gun vertex and no track
 * vertex is among them. */
static int hullTurretOf(Scene3dModelKind kind, int param, bool want,
                        float wantZ) {
    static const uint8_t kTeam[4] = { 200, 40, 40, 255 };
    Scene3dMesh m;
    float pivot[2] = { 9.0f, 9.0f };
    uint32_t i, turning = 0, guns = 0;
    int rc = 0;

    scene3dMeshInit(&m);
    UT_CHECK(scene3dModelBuild(&m, kind, param, kTeam));
    UT_CHECK_MSG(scene3dMeshTurret(&m, pivot) == want,
                 "kind %d param %d: turret %d", (int)kind, param, (int)!want);
    if (!want) goto done;
    UT_CHECK_MSG(fabsf(pivot[0]) < 1e-6f && fabsf(pivot[1] - wantZ) < 0.005f,
                 "kind %d param %d: pivot %f %f", (int)kind, param,
                 (double)pivot[0], (double)pivot[1]);
    for (i = 0; i < m.vertCount; i++) {
        const Scene3dVertex *v = &m.verts[i];
        bool turns = scene3dVertexTurretOf(v, NULL, NULL);
        float material = v->tag[0] == SCENE3D_TAG_NONE
                             ? -1.0f
                             : SCENE3D_VERTEX_MATERIAL(floorf(v->tag[0] + 0.5f));
        if (turns) turning++;
        if (material == SCENE3D_MATERIAL_GUN) {
            guns++;
            UT_CHECK_MSG(turns, "kind %d param %d: gun vertex %u stays",
                         (int)kind, param, i);
        }
        UT_CHECK_MSG(!(turns && material == SCENE3D_MATERIAL_TRACK),
                     "kind %d param %d: track vertex %u turns", (int)kind,
                     param, i);
    }
    UT_CHECK(guns > 0);
    UT_CHECK(turning > guns && turning < m.vertCount / 2u);

done:
    scene3dMeshFree(&m);
    return rc;
}

/* The turret mark on one vertex: a vertex that names its material and one
 * whose material is its normal's length each keep their material under the
 * mark and come back bit for bit with it taken off; the pivot is kept to
 * the nearest 128th of a square and held to half a square of the origin,
 * whatever number it is given; a vertex marked again takes the new pivot;
 * and the tag stays a whole number a float holds exactly. */
int run_scene3d_hull_turret_mark(void) {
    static const float kGiven[][2] = {
        { 0.1f, -0.3f }, { 0.0f, 0.0f }, { 5.0f, -5.0f }, { 0.499f, -0.499f },
        { 1.0e30f, -1.0e30f }
    };
    static const float kKept[][2] = {
        { 13.0f / 128.0f, -38.0f / 128.0f }, { 0.0f, 0.0f },
        { 63.0f / 128.0f, -0.5f }, { 63.0f / 128.0f, -0.5f },
        { 63.0f / 128.0f, -0.5f }
    };
    Scene3dVertex was[3], v, back;
    float x, z;
    int rc = 0, k;
    size_t i;

    memset(was, 0, sizeof(was));
    /* Named in its tag, carrying a number. */
    was[0].normal[1] = 1.0f;
    was[0].tag[0] = SCENE3D_MATERIAL_GUN;
    was[0].tag[1] = 1.0f;
    /* Its material, glowing, in its normal's length; what its image's alpha
       does beside it. */
    was[1].normal[0] = 3.0f;
    was[1].normal[1] = 6.0f;
    was[1].normal[2] = 2.0f;
    was[1].tag[0] = SCENE3D_TAG_NONE;
    was[1].tag[1] = SCENE3D_IMAGE_ALPHA_BLEND;
    was[1].uv[0] = was[1].uv[1] = 0.25f;
    /* No normal: unlit. */
    was[2].tag[0] = SCENE3D_TAG_NONE;
    for (k = 0; k < 3; k++) {
        float material = k == 0 ? SCENE3D_MATERIAL_GUN
                         : k == 1 ? SCENE3D_MATERIAL_GLOW
                                  : SCENE3D_MATERIAL_UNLIT;
        was[k].pos[0] = 0.25f * (float)k;
        was[k].rgba[3] = 255;
        UT_CHECK(!scene3dVertexTurretOf(&was[k], NULL, NULL));
        scene3dVertexUnmarked(&was[k], &back);
        UT_CHECK(memcmp(&back, &was[k], sizeof(back)) == 0);
        for (i = 0; i < sizeof(kGiven) / sizeof(kGiven[0]); i++) {
            v = was[k];
            scene3dVertexMarkTurret(&v, kGiven[i][0], kGiven[i][1]);
            UT_CHECK(scene3dVertexTurretOf(&v, &x, &z));
            UT_CHECK_MSG(x == kKept[i][0] && z == kKept[i][1],
                         "vertex %d pivot %d: %f %f", k, (int)i, (double)x,
                         (double)z);
            UT_CHECK(SCENE3D_VERTEX_NAMED(&v));
            UT_CHECK_MSG(SCENE3D_VERTEX_MATERIAL(v.tag[0]) == material,
                         "vertex %d: material %f", k,
                         (double)SCENE3D_VERTEX_MATERIAL(v.tag[0]));
            UT_CHECK(v.tag[0] == floorf(v.tag[0]) && v.tag[0] < 2097152.0f);
            /* Nothing but tag[0] is touched. */
            back = v;
            back.tag[0] = was[k].tag[0];
            UT_CHECK(memcmp(&back, &was[k], sizeof(back)) == 0);
            /* Marked again: the new pivot, and off again as it was. */
            scene3dVertexMarkTurret(&v, -0.25f, 0.25f);
            UT_CHECK(scene3dVertexTurretOf(&v, &x, &z));
            UT_CHECK(x == -0.25f && z == 0.25f);
            scene3dVertexUnmarked(&v, &v);
            UT_CHECK_MSG(memcmp(&v, &was[k], sizeof(v)) == 0,
                         "vertex %d pivot %d: tag %f after, %f before", k,
                         (int)i, (double)v.tag[0], (double)was[k].tag[0]);
        }
    }
    /* A pivot that is not a number is held too. */
    v = was[0];
    scene3dVertexMarkTurret(&v, nanf(""), nanf(""));
    UT_CHECK(scene3dVertexTurretOf(&v, &x, &z));
    UT_CHECK(x == -0.5f && z == -0.5f);
    /* A leaf's anchor is not a mark. */
    v = was[0];
    v.tag[0] = SCENE3D_MATERIAL_LEAVES + SCENE3D_LEAF_ANCHOR(0.49f, 0.49f);
    UT_CHECK(!scene3dVertexTurretOf(&v, NULL, NULL));

done:
    return rc;
}

/* The built-in tanks, plain and miniature, on land and on a boat, each have
 * a turret turning about the middle of its turret block; nothing else
 * built in has one. */
int run_scene3d_hull_builtin_turrets(void) {
    int rc = 0;
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_TANK, 0, true, 0.02f) == 0);
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_TANK, SCENE3D_MODEL_FULL, true,
                          -0.02f) == 0);
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_TANK_BOAT, 0, true, 0.02f) == 0);
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_TANK_BOAT, SCENE3D_MODEL_FULL, true,
                          -0.02f) == 0);
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_BASE, 0, false, 0.0f) == 0);
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_TREE, 0, false, 0.0f) == 0);
    UT_CHECK(hullTurretOf(SCENE3D_MODEL_AERIAL, 0, false, 0.0f) == 0);
done:
    return rc;
}

/* A tank turning on the spot on grass, keys held as the game holds them: it
 * turns `rate` 256ths every 10 ms tick, an eighth of that for the first six
 * ticks, `way` 1 clockwise and -1 the other way, for `turnFor` seconds out
 * of `seconds`, built `fps` times a second and listed as the client lists
 * it, the angle cut to a whole number and the frame the sixteenth nearest
 * the angle with its fraction. Each build's hull, aim and wanted sixteenth
 * go in hull[], aim[] and want[], radians, up to `most` builds. The number
 * of builds. */
static int hullHeld(float rate, int way, float turnFor, float seconds,
                    int fps, float start, float *hull, float *aim,
                    float *want, int most) {
    OverviewMap *om = hullMap(GRASS);
    Scene3dEntityState *es = scene3dEntityStateCreate();
    screenTanks tanks;
    float angle = start;
    int ticks = 0, held = 0, n = 0, frame;
    int frames = (int)(seconds * (float)fps + 0.5f);
    int turnTicks = (int)(turnFor * 100.0f + 0.5f);

    if (om == NULL || es == NULL) goto done;
    scene3dEntitiesSetTurretsIn(es, true, false);
    scene3dEntitiesSetHullFollowsIn(es, true);
    scene3dEntitiesSetWallClockIn(es, false);
    for (frame = 0; frame < frames && n < most; frame++) {
        const Scene3dPlacement *p;
        int dir, upTo = frame * 100 / fps;
        for (; ticks < upTo; ticks++) {
            if (ticks < turnTicks) angle = hullTurn(angle, rate, way, &held);
        }
        dir = utilGetDir(angle);
        hullList(&tanks, 120.5f, 120.5f, angle, TANK_SELF_0 + dir);
        p = hullBuild(es, &tanks, om, 1.0f / (float)fps);
        if (p == NULL) break;
        hull[n] = p->heading;
        aim[n] = scene3dEntityHeadingFromAngle(tanks.pos[0].angle);
        want[n] = (float)dir * HULL_STEP;
        n++;
    }

done:
    if (es != NULL) scene3dEntityStateDestroy(es);
    free(om);
    return n;
}

#define HULL_FRAMES 1200

/* A long turn held at the game's slowest ground rate (rubble, swamp,
 * craters, river: a quarter of a 256th a tick), its forest rate and its
 * fastest (grass and road), both ways, built 60 and 30 times a second. Once
 * the hull has started to turn it turns every build, never back, and stays
 * within a sixteenth of the aim. Then the keys are let go: within a third of
 * a second the hull is exactly on the sixteenth the tank ends on, and stays
 * there. */
int run_scene3d_hull_steady_turn(void) {
    static const float kRates[] = { 0.25f, 0.5f, 1.0f };
    static const int kFps[] = { 60, 30 };
    static float hull[HULL_FRAMES], aim[HULL_FRAMES], want[HULL_FRAMES];
    const float turnFor = 6.0f, seconds = 7.0f;
    int rc = 0, r, f, w, i;

    for (r = 0; r < 3; r++) {
        for (f = 0; f < 2; f++) {
            for (w = -1; w <= 1; w += 2) {
                int fps = kFps[f];
                int n = hullHeld(kRates[r], w, turnFor, seconds, fps, 3.0f,
                                 hull, aim, want, HULL_FRAMES);
                int stopAt = (int)(turnFor * (float)fps);
                int started = -1, settled = -1;
                float worst = 0.0f, least = 1e9f, most = 0.0f;
                UT_CHECK(n == (int)(seconds * (float)fps + 0.5f));
                for (i = 1; i < stopAt; i++) {
                    float turn = remainderf(hull[i] - hull[i - 1],
                                            HULL_TWO_PI) * (float)w;
                    if (started < 0) {
                        if (turn != 0.0f) started = i;
                        continue;
                    }
                    UT_CHECK_MSG(turn > 1e-5f,
                                 "rate %.2f fps %d way %d frame %d: hull "
                                 "turned %f sixteenths", (double)kRates[r],
                                 fps, w, i, (double)(turn / HULL_STEP));
                    UT_CHECK_MSG(hullApart(hull[i], aim[i]) <= HULL_STEP,
                                 "rate %.2f fps %d way %d frame %d: hull %f "
                                 "sixteenths from the aim", (double)kRates[r],
                                 fps, w, i,
                                 (double)(hullApart(hull[i], aim[i]) /
                                          HULL_STEP));
                    if (hullApart(hull[i], aim[i]) > worst) {
                        worst = hullApart(hull[i], aim[i]);
                    }
                    if (turn < least) least = turn;
                    if (turn > most) most = turn;
                }
                UT_CHECK_MSG(started > 0 && started < fps,
                             "rate %.2f fps %d way %d: started at frame %d",
                             (double)kRates[r], fps, w, started);
                /* Let go: on its sixteenth soon after, and held there. */
                for (i = stopAt; i < n; i++) {
                    if (hullApart(hull[i], want[i]) < 1e-5f) {
                        if (settled < 0) settled = i;
                    } else {
                        UT_CHECK_MSG(settled < 0,
                                     "rate %.2f fps %d way %d: left its "
                                     "sixteenth at frame %d",
                                     (double)kRates[r], fps, w, i);
                    }
                }
                UT_CHECK_MSG(settled >= 0 &&
                                 (float)(settled - stopAt) / (float)fps <
                                     0.34f,
                             "rate %.2f fps %d way %d: settled %d frames "
                             "after the keys were let go",
                             (double)kRates[r], fps, w, settled - stopAt);
                UT_CHECK(hullApart(hull[n - 1], want[n - 1]) < 1e-5f);
                printf("    rate %.2f fps %d way %+d: turns each build "
                       "%.3f..%.3f sixteenths, at most %.2f from the aim, on "
                       "its sixteenth %.3f s after letting go\n",
                       (double)kRates[r], fps, w,
                       (double)(least / HULL_STEP), (double)(most / HULL_STEP),
                       (double)(worst / HULL_STEP),
                       (double)(settled - stopAt) / (double)fps);
            }
        }
    }

done:
    return rc;
}

/* A turn of one sixteenth. Listed in one build at the next sixteenth, as a
 * tank seen after a jump: the hull gets there in SCENE3D_HULL_EASE, give or
 * take a build. A key held on grass from the middle of one sixteenth to the
 * middle of the next and let go: the hull is on the new sixteenth within
 * SCENE3D_HULL_EASE and a few builds of its being asked for, and turned
 * only the one way. */
int run_scene3d_hull_tap(void) {
    static float hull[HULL_FRAMES], aim[HULL_FRAMES], want[HULL_FRAMES];
    OverviewMap *om = hullMap(GRASS);
    Scene3dEntityState *es = scene3dEntityStateCreate();
    screenTanks tanks;
    const int fps = 60;
    const float dt = 1.0f / (float)fps;
    int rc = 0, i, n, asked = -1, got = -1;
    float took;

    UT_CHECK(om != NULL && es != NULL);
    scene3dEntitiesSetTurretsIn(es, true, false);
    scene3dEntitiesSetHullFollowsIn(es, true);
    scene3dEntitiesSetWallClockIn(es, false);
    /* A jump: sixteenth 4 and then 5. */
    for (i = 0; i < 10; i++) {
        hullList(&tanks, 120.5f, 120.5f, 64.0f, TANK_SELF_0 + 4);
        UT_CHECK(hullBuild(es, &tanks, om, dt) != NULL);
    }
    for (i = 1; i < 60; i++) {
        const Scene3dPlacement *p;
        hullList(&tanks, 120.5f, 120.5f, 80.0f, TANK_SELF_0 + 5);
        p = hullBuild(es, &tanks, om, dt);
        UT_CHECK(p != NULL);
        if (hullApart(p->heading, 5.0f * HULL_STEP) < 1e-5f) break;
    }
    took = (float)i * dt;
    UT_CHECK_MSG(fabsf(took - SCENE3D_HULL_EASE) <= dt + 1e-4f,
                 "jump took %f s", (double)took);
    printf("    a jump of one sixteenth: %.3f s\n", (double)took);

    /* Held on grass for one sixteenth (16 256ths: 6 ticks at an eighth and
       about 15 at the full rate). */
    n = hullHeld(1.0f, 1, 0.22f, 1.0f, fps, 64.0f, hull, aim, want,
                 HULL_FRAMES);
    UT_CHECK(n == fps);
    for (i = 1; i < n; i++) {
        float turn = remainderf(hull[i] - hull[i - 1], HULL_TWO_PI);
        UT_CHECK_MSG(turn >= 0.0f, "frame %d: turned back %f", i,
                     (double)turn);
        if (asked < 0 && hullApart(want[i], want[0]) > 1e-5f) asked = i;
        if (asked >= 0 && got < 0 && hullApart(hull[i], want[i]) < 1e-5f) {
            got = i;
        }
    }
    UT_CHECK(hullApart(want[n - 1], 5.0f * HULL_STEP) < 1e-5f);
    UT_CHECK(asked > 0 && got > asked);
    took = (float)(got - asked) * dt;
    UT_CHECK_MSG(took <= SCENE3D_HULL_EASE + 4.0f * dt,
                 "held for a sixteenth: on it %f s after it was asked for",
                 (double)took);
    printf("    held for a sixteenth: on it %.3f s after it was asked for\n",
           (double)took);

done:
    if (es != NULL) scene3dEntityStateDestroy(es);
    free(om);
    return rc;
}
