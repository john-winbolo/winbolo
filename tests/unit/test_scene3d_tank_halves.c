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
 * A tank that blows up with a fireball breaks in two: the
 * wreck's two halves as models (scene3d_models.c), the top
 * half going with its fireball (scene3d_entities.c), and
 * the camera going with the player's own fireball and not
 * held on the wreck (scene3d_camera.c).
 *
 * wreck_halves: the built-in wrecks' halves, plain and
 * fuller, are their own parts: the hull and the top half
 * together are the whole, and the top half is centred.
 *
 * wreck_split: a wreck file cut across at half its height,
 * each triangle to the half its middle is in, the model
 * before it in the mesh left alone.
 *
 * tank_halves_follow: the player's own tank and another's
 * blow up with fireballs; the hull stays, the top half is
 * thrown up and ahead of each fireball, turning, stands
 * still while the world does, and comes down where its
 * fireball went off. One that blows up with no fireball
 * stays whole.
 *
 * tank_halves_step: the top half's arc, as it goes, how it
 * comes down to wherever its fireball ends, the one off a
 * fireball that soon goes off, and into the water.
 *
 * tank_halves_clock_wrap: a top half lying by its hull as
 * the effects clock is taken back stays there as long as the
 * hull does.
 *
 * camera_fire_follow: told it is on the fireball, the camera
 * moves smoothly to it and is not held on the wreck, and looks
 * half way to the fireball's top half, so both are in view, or
 * at the fireball itself with none; told nothing, the wreck
 * holds it.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"

static bool halvesBounds(const Scene3dMesh *m, uint32_t first, float lo[3],
                         float hi[3]) {
    uint32_t i;
    int c;
    if (first >= m->vertCount) return false;
    for (c = 0; c < 3; c++) lo[c] = hi[c] = m->verts[first].pos[c];
    for (i = first; i < m->vertCount; i++) {
        for (c = 0; c < 3; c++) {
            if (m->verts[i].pos[c] < lo[c]) lo[c] = m->verts[i].pos[c];
            if (m->verts[i].pos[c] > hi[c]) hi[c] = m->verts[i].pos[c];
        }
    }
    return true;
}

/* The area of the triangles that face down and lie within nearBand of the
 * lowest point of the mesh. */
static float halvesUnderArea(const Scene3dMesh *m, float nearBand) {
    float lo[3], hi[3], area = 0.0f;
    uint32_t i;
    if (!halvesBounds(m, 0, lo, hi)) return 0.0f;
    for (i = 0; i + 2 < m->indexCount; i += 3) {
        const float *a = m->verts[m->indices[i]].pos;
        const float *b = m->verts[m->indices[i + 1]].pos;
        const float *c = m->verts[m->indices[i + 2]].pos;
        float e1[3], e2[3], n[3], len;
        int k;
        for (k = 0; k < 3; k++) {
            e1[k] = b[k] - a[k];
            e2[k] = c[k] - a[k];
        }
        n[0] = e1[1] * e2[2] - e1[2] * e2[1];
        n[1] = e1[2] * e2[0] - e1[0] * e2[2];
        n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len <= 0.0f || n[1] / len > -0.9f) continue;
        if (a[1] > lo[1] + nearBand || b[1] > lo[1] + nearBand ||
            c[1] > lo[1] + nearBand) {
            continue;
        }
        area += 0.5f * len;
    }
    return area;
}

static int halvesOf(bool full) {
    Scene3dMesh whole, hull, top;
    float lo[3], hi[3];
    int add = full ? SCENE3D_MODEL_FULL : 0;
    int c;
    scene3dMeshInit(&whole);
    scene3dMeshInit(&hull);
    scene3dMeshInit(&top);
    UT_ASSERT(scene3dModelBuild(&whole, SCENE3D_MODEL_WRECK, add, NULL));
    UT_ASSERT(scene3dModelBuild(&hull, SCENE3D_MODEL_WRECK,
                                add + SCENE3D_WRECK_HULL, NULL));
    UT_ASSERT(scene3dModelBuild(&top, SCENE3D_MODEL_WRECK,
                                add + SCENE3D_WRECK_TOP, NULL));
    UT_ASSERT(hull.vertCount > 0 && top.vertCount > 0);
    /* The whole is the hull with the turret lying on it: the two halves
       are its parts. The plain turret is two closed boxes; the fuller one
       sat on the hull with nothing under it, and gets an underside of its
       own torn off. */
    if (!full) {
        UT_ASSERT_MSG(hull.vertCount + top.vertCount == whole.vertCount,
                      "%u + %u vertices, the whole has %u",
                      (unsigned)hull.vertCount, (unsigned)top.vertCount,
                      (unsigned)whole.vertCount);
        UT_ASSERT(hull.indexCount + top.indexCount == whole.indexCount);
        UT_ASSERT(scene3dMeshOpenEdges(&top, 0) == 0);
    } else {
        UT_ASSERT(hull.vertCount + top.vertCount > whole.vertCount);
        UT_ASSERT(hull.indexCount + top.indexCount > whole.indexCount);
    }
    /* Closed underneath: faces looking down at its foot covering the
       turret's outline seen from above, near enough. */
    {
        float under = halvesUnderArea(&top, full ? 0.03f : 0.001f);
        UT_ASSERT_MSG(under > (full ? 0.11f : 0.09f), "%f under the turret",
                      (double)under);
    }
    /* The top half turns about its own middle. */
    UT_ASSERT(halvesBounds(&top, 0, lo, hi));
    for (c = 0; c < 3; c++) {
        UT_ASSERT_MSG(fabsf(lo[c] + hi[c]) < 1e-4f, "axis %d: %f .. %f", c,
                      (double)lo[c], (double)hi[c]);
    }
    /* A turret and its gun: longer than it is tall. */
    UT_ASSERT(hi[2] - lo[2] > hi[1] - lo[1]);
    /* The hull is on the ground where the wreck stands. */
    UT_ASSERT(halvesBounds(&hull, 0, lo, hi));
    UT_ASSERT(lo[1] < 0.01f && hi[1] < SCENE3D_TANK_HEIGHT);
    scene3dMeshFree(&whole);
    scene3dMeshFree(&hull);
    scene3dMeshFree(&top);
    return 0;
}

int run_scene3d_wreck_halves(void) {
    UT_ASSERT(halvesOf(false) == 0);
    UT_ASSERT(halvesOf(true) == 0);
    /* The fuller param of each half is the half. */
    UT_ASSERT(scene3dModelPlainParam(SCENE3D_MODEL_WRECK,
                                     scene3dModelFullParam(SCENE3D_MODEL_WRECK,
                                                           SCENE3D_WRECK_TOP,
                                                           true)) ==
              SCENE3D_WRECK_TOP);
    return 0;
}

int run_scene3d_wreck_split(void) {
    static const uint8_t kGrey[4] = { 90, 90, 90, 255 };
    const float lowLo[3] = { -0.3f, 0.0f, -0.4f }, lowHi[3] = { 0.3f, 0.2f, 0.4f };
    const float upLo[3] = { 0.1f, 0.3f, -0.2f }, upHi[3] = { 0.3f, 0.5f, 0.0f };
    const float before[3] = { 5.0f, 5.0f, 5.0f }, beforeHi[3] = { 6.0f, 9.0f, 6.0f };
    Scene3dMesh m;
    uint32_t firstVert, firstIndex, wholeVerts;
    float lo[3], hi[3];
    uint32_t i;
    int part;

    for (part = SCENE3D_WRECK_HULL; part <= SCENE3D_WRECK_TOP; part++) {
        scene3dMeshInit(&m);
        /* Something already in the mesh, far taller, which is not cut. */
        UT_ASSERT(scene3dMeshAddBox(&m, before, beforeHi, kGrey,
                                    SCENE3D_FACE_ALL));
        firstVert = m.vertCount;
        firstIndex = m.indexCount;
        /* A wreck file: a low hull and a block on it. */
        UT_ASSERT(scene3dMeshAddBox(&m, lowLo, lowHi, kGrey, SCENE3D_FACE_ALL));
        UT_ASSERT(scene3dMeshAddBox(&m, upLo, upHi, kGrey, SCENE3D_FACE_ALL));
        wholeVerts = m.vertCount - firstVert;
        UT_ASSERT(scene3dModelWreckSplit(&m, firstVert, firstIndex, part));
        /* Half of it each: the two boxes are alike in their faces. */
        UT_ASSERT(m.vertCount - firstVert == wholeVerts / 2);
        UT_ASSERT((m.indexCount - firstIndex) % 3 == 0);
        for (i = firstIndex; i < m.indexCount; i++) {
            UT_ASSERT(m.indices[i] >= firstVert && m.indices[i] < m.vertCount);
        }
        UT_ASSERT(halvesBounds(&m, firstVert, lo, hi));
        if (part == SCENE3D_WRECK_HULL) {
            UT_ASSERT(fabsf(lo[1]) < 1e-5f && fabsf(hi[1] - 0.2f) < 1e-5f);
            UT_ASSERT(fabsf(lo[0] + 0.3f) < 1e-5f);
        } else {
            /* The block, round its own middle. */
            UT_ASSERT(fabsf(lo[1] + 0.1f) < 1e-5f && fabsf(hi[1] - 0.1f) < 1e-5f);
            UT_ASSERT(fabsf(lo[0] + 0.1f) < 1e-5f && fabsf(hi[0] - 0.1f) < 1e-5f);
        }
        /* What was there before is as it was. */
        UT_ASSERT(halvesBounds(&m, 0, lo, hi));
        UT_ASSERT(m.verts[0].pos[1] >= 5.0f);
        for (i = 0; i < firstIndex; i++) UT_ASSERT(m.indices[i] < firstVert);
        scene3dMeshFree(&m);
    }
    /* A tall box cut across its middle: each half is closed over the cut
       in the inside's colour, facing out, and a hole the file had already,
       here its open bottom, is left as it was. */
    {
        static const uint8_t kInside[4] = SCENE3D_WRECK_CUT_RGBA;
        const float tallLo[3] = { -0.2f, 0.0f, -0.3f }, tallHi[3] = { 0.2f, 1.0f, 0.3f };
        uint32_t open, inside;
        for (part = SCENE3D_WRECK_HULL; part <= SCENE3D_WRECK_TOP; part++) {
            scene3dMeshInit(&m);
            UT_ASSERT(scene3dMeshAddBox(&m, tallLo, tallHi, kGrey,
                                        SCENE3D_FACE_ALL & ~SCENE3D_FACE_DOWN));
            UT_ASSERT(scene3dMeshOpenEdges(&m, 0) == 4);
            UT_ASSERT(scene3dModelWreckSplit(&m, 0, 0, part));
            open = scene3dMeshOpenEdges(&m, 0);
            UT_ASSERT_MSG(open == (part == SCENE3D_WRECK_HULL ? 4u : 0u),
                          "part %d: %u open edges", part, (unsigned)open);
            inside = 0;
            for (i = 0; i < m.vertCount; i++) {
                if (memcmp(m.verts[i].rgba, kInside, 4) == 0) inside++;
            }
            UT_ASSERT(inside >= 3);
            if (part == SCENE3D_WRECK_TOP) {
                UT_ASSERT_MSG(scene3dMeshSignedVolume(&m) > 0.0f,
                              "volume %f", (double)scene3dMeshSignedVolume(&m));
            }
            scene3dMeshFree(&m);
        }
    }
    /* Whole is left whole; a wreck with nothing above the cut has no top
       half to give. */
    scene3dMeshInit(&m);
    UT_ASSERT(scene3dMeshAddBox(&m, lowLo, lowHi, kGrey, SCENE3D_FACE_UP));
    wholeVerts = m.vertCount;
    UT_ASSERT(scene3dModelWreckSplit(&m, 0, 0, 0));
    UT_ASSERT(m.vertCount == wholeVerts);
    UT_ASSERT(!scene3dModelWreckSplit(&m, 0, 0, SCENE3D_WRECK_TOP));
    scene3dMeshFree(&m);
    return 0;
}

/* The placements of the wreck of kind `param`. */
static int halvesCount(const Scene3dPlacement *out, int count, int param,
                       const Scene3dPlacement **found) {
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (out[i].kind != SCENE3D_MODEL_WRECK || out[i].param != param) {
            continue;
        }
        if (found != NULL) *found = &out[i];
        n++;
    }
    return n;
}

/* A fireball listed at (x, z) in squares, as tkExplosionCalcScreenBullets
 * lists it. */
static void halvesFire(struct screenBulletsObj *b, float x, float z) {
    memset(b, 0, sizeof(*b));
    b->mx = (BYTE)floorf(x);
    b->my = (BYTE)floorf(z);
    b->wx = (BYTE)((x - floorf(x)) * 256.0f);
    b->wy = (BYTE)((z - floorf(z)) * 256.0f);
    b->frame = SHELL_EXPLOSION1;
}

int run_scene3d_tank_halves_follow(void) {
    screenTanks tanks;
    struct screenBulletsObj fire, bang;
    screenBullets bullets;
    static Scene3dPlacement out[256];
    Scene3dEntityTopHalf half[4], held;
    const Scene3dPlacement *p;
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    float fx = 100.52f, fz = 100.5f;
    int count, i;

    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    /* All of it in plain sight. */
    memset(om->flags, OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT, sizeof(om->flags));
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_SELF_0;
    tanks.pos[0].playerNum = 0;

    /* The player's own tank blows up and throws a fireball north. */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].frame = TANK_TRANSPARENT;
    halvesFire(&fire, fx, fz);
    bullets = &fire;
    scene3dEntitiesAdvance(0.02f);
    count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT_MSG(halvesCount(out, count, SCENE3D_WRECK_HULL, &p) == 1,
                  "%d hulls", halvesCount(out, count, SCENE3D_WRECK_HULL, NULL));
    UT_ASSERT(fabsf(p->pos[0] - 100.5f) < 1e-4f && fabsf(p->pos[2] - 100.5f) < 1e-4f);
    UT_ASSERT(halvesCount(out, count, 0, NULL) == 0);
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, &p) == 1);
    /* Where it stood on the hull. */
    UT_ASSERT(fabsf(p->pos[0] - 100.5f) < 0.05f && fabsf(p->pos[2] - 100.5f) < 0.05f);
    UT_ASSERT(p->pos[1] >= SCENE3D_WRECK_TOP_LIFT - 1e-4f);
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 1);

    /* The fireball steps north, 48 of 256 a square every two game ticks:
       the top half goes with it, ahead of it and well up, turning. */
    for (i = 0; i < 12; i++) {
        fz -= 48.0f / 256.0f;
        halvesFire(&fire, fx, fz);
        scene3dEntitiesAdvance(0.02f);
        scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
        scene3dEntitiesAdvance(0.02f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 1);
    UT_ASSERT_MSG(half[0].pos[2] < fz - 0.4f && half[0].pos[2] > fz - 1.1f &&
                  fabsf(half[0].pos[0] - fx) < 0.05f,
                  "top half at %f %f, fireball at %f %f", (double)half[0].pos[0],
                  (double)half[0].pos[2], (double)fx, (double)fz);
    UT_ASSERT_MSG(half[0].pos[1] > 1.4f, "only %f up", (double)half[0].pos[1]);
    UT_ASSERT(half[0].scale == SCENE3D_TOP_SCALE);
    UT_ASSERT(half[0].pitch != 0.0f && half[0].roll != 0.0f);
    /* The hull has not moved. */
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_HULL, &p) == 1);
    UT_ASSERT(fabsf(p->pos[2] - 100.5f) < 1e-4f);
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, &p) == 1);
    UT_ASSERT(p->pos[1] == half[0].pos[1] && p->pitch == half[0].pitch);

    /* The world stands still: so does the top half. */
    held = half[0];
    for (i = 0; i < 3; i++) {
        scene3dEntitiesAdvance(0.0f);
        scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 1);
    UT_ASSERT(memcmp(&held, &half[0], sizeof(held)) == 0);

    /* The fireball goes off and is gone: the top half comes down where it
       went off and lies there on the ground, and the hull stays. */
    bullets = NULL;
    for (i = 0; i < 2; i++) {
        scene3dEntitiesAdvance(0.02f);
        scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 1);
    UT_ASSERT(half[0].landing && half[0].landTo[1] == fz);
    for (i = 0; i < 75; i++) {
        scene3dEntitiesAdvance(0.02f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 1);
    UT_ASSERT_MSG(half[0].down && half[0].pos[2] == fz &&
                  fabsf(half[0].pos[1] - SCENE3D_WRECK_TOP_REST) < 1e-4f &&
                  half[0].scale == 1.0f && half[0].pitch == 0.0f &&
                  (half[0].roll == 0.0f ||
                   fabsf(fabsf(half[0].roll) - 3.14159265f) < 1e-4f),
                  "down %d at %f, %f up, scale %f, pitch %f roll %f",
                  (int)half[0].down, (double)half[0].pos[2],
                  (double)half[0].pos[1], (double)half[0].scale,
                  (double)half[0].pitch, (double)half[0].roll);
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, &p) == 1);
    UT_ASSERT(p->pos[1] == half[0].pos[1] && p->scale == 1.0f);
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_HULL, NULL) == 1);
    UT_ASSERT(halvesCount(out, count, 0, NULL) == 0);
    /* It lies there while its hull does, sinks into the ground with it
       over the hull's last second, and goes when the hull goes. */
    held = half[0];
    while (halvesCount(out, count, SCENE3D_WRECK_HULL, NULL) == 1) {
        const Scene3dPlacement *hull = NULL;
        float hullSunk, topSunk;
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
        if (halvesCount(out, count, SCENE3D_WRECK_HULL, &hull) == 0) break;
        UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, &p) == 1);
        UT_ASSERT(p->pos[2] == held.pos[2]);
        /* The hull sinks 0.3 over its last second; the top half as far as
           takes it under in that time. */
        hullSunk = (0.0f - hull->pos[1]) / 0.30f * 2.2f * held.rest;
        topSunk = held.pos[1] - p->pos[1];
        UT_ASSERT_MSG(fabsf(hullSunk - topSunk) < 1e-4f,
                      "hull down %f, top half down %f", (double)hullSunk,
                      (double)topSunk);
    }
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, NULL) == 0);
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 0);

    /* One whose fireball goes off over the deep sea goes under it, and is
       gone, while its hull is still there. */
    scene3dEntitiesReset();
    tanks.pos[0].frame = TANK_SELF_0;
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].frame = TANK_TRANSPARENT;
    fx = 100.52f;
    fz = 100.5f;
    om->tile[100][98] = DEEP_SEA_SOLID;
    halvesFire(&fire, fx, fz);
    bullets = &fire;
    scene3dEntitiesAdvance(0.02f);
    scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    for (i = 0; i < 12; i++) {
        fz -= 48.0f / 256.0f;
        halvesFire(&fire, fx, fz);
        scene3dEntitiesAdvance(0.04f);
        scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT((int)fz == 98);
    bullets = NULL;
    for (i = 0; i < 80; i++) {
        scene3dEntitiesAdvance(0.02f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, half, 4) == 0);
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_HULL, NULL) == 1);
    om->tile[100][98] = GRASS;

    /* Another player's tank in plain sight blows up with a fireball going
       east: it breaks in two as well. */
    scene3dEntitiesReset();
    tanks.pos[0].frame = TANK_EVIL_0;
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    fx = 100.52f;
    fz = 100.5f;
    halvesFire(&fire, fx, fz);
    bullets = &fire;
    scene3dEntitiesAdvance(0.02f);
    count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    for (i = 0; i < 6; i++) {
        fx += 48.0f / 256.0f;
        halvesFire(&fire, fx, fz);
        scene3dEntitiesAdvance(0.04f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT_MSG(halvesCount(out, count, SCENE3D_WRECK_HULL, NULL) == 1,
                  "%d hulls, %d whole, %d tops",
                  halvesCount(out, count, SCENE3D_WRECK_HULL, NULL),
                  halvesCount(out, count, 0, NULL),
                  halvesCount(out, count, SCENE3D_WRECK_TOP, NULL));
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, &p) == 1);
    UT_ASSERT(p->pos[0] > 100.5f + 0.6f);
    /* Not the player's: the camera is not held for it. */
    UT_ASSERT(!scene3dEntitiesSelfWreck(NULL, NULL));

    /* One that blows up with no fireball, a shell's explosion on it, stays
       whole. */
    scene3dEntitiesReset();
    tanks.numTanksScreen = 1;
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);
    tanks.numTanksScreen = 0;
    memset(&bang, 0, sizeof(bang));
    bang.mx = 100;
    bang.my = 100;
    bang.frame = SHELL_EXPLOSION1;
    bullets = &bang;
    for (i = 0; i < 4; i++) {
        scene3dEntitiesAdvance(0.04f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    UT_ASSERT(halvesCount(out, count, 0, NULL) == 1);
    UT_ASSERT(halvesCount(out, count, SCENE3D_WRECK_TOP, NULL) == 0);
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, NULL, 0) == 0);

    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* The player's own tank blows up with the effects clock at start, its
 * fireball goes north and off, and its top half comes down: gives the top
 * half once it is down, and in *beside how many of the builds after, while
 * the hull is listed, listed the top half with it, and in *hulled how many
 * listed the hull. *wrapped says whether the clock was taken back on the
 * way. */
static int halvesFromClock(OverviewMap *om, float start,
                           Scene3dEntityTopHalf *down, int *beside,
                           int *hulled, bool *wrapped) {
    screenTanks tanks;
    struct screenBulletsObj fire;
    screenBullets bullets;
    static Scene3dPlacement out[256];
    float fx = 100.52f, fz = 100.5f, last;
    int count, i;

    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_SELF_0;
    tanks.pos[0].playerNum = 0;
    *beside = *hulled = 0;
    *wrapped = false;

    scene3dEntitiesReset();
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetClockIn(NULL, start);
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);
    last = scene3dEntitiesClockIn(NULL);
    tanks.pos[0].frame = TANK_TRANSPARENT;
    halvesFire(&fire, fx, fz);
    bullets = &fire;
    scene3dEntitiesAdvance(0.02f);
    scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    for (i = 0; i < 12; i++) {
        fz -= 48.0f / 256.0f;
        halvesFire(&fire, fx, fz);
        scene3dEntitiesAdvance(0.04f);
        scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    }
    bullets = NULL;
    for (i = 0; i < 80; i++) {
        scene3dEntitiesAdvance(0.02f);
        scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
        if (scene3dEntitiesClockIn(NULL) < last) *wrapped = true;
        last = scene3dEntitiesClockIn(NULL);
    }
    UT_ASSERT_MSG(scene3dEntitiesTopHalvesIn(NULL, down, 1) == 1,
                  "no top half %f s from a clock of %f",
                  (double)(scene3dEntitiesClockIn(NULL) - start), (double)start);
    UT_ASSERT(down->down);
    /* On while the hull lies there. */
    for (i = 0; i < 200; i++) {
        scene3dEntitiesAdvance(0.05f);
        count = scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
        if (scene3dEntitiesClockIn(NULL) < last) *wrapped = true;
        last = scene3dEntitiesClockIn(NULL);
        if (halvesCount(out, count, SCENE3D_WRECK_HULL, NULL) == 0) break;
        (*hulled)++;
        if (halvesCount(out, count, SCENE3D_WRECK_TOP, NULL) == 1) (*beside)++;
    }
    scene3dEntitiesSetWallClock(true);
    return 0;
}

/* The effects clock is taken back now and then, and every time kept from it
 * with it: a top half lying on the ground as that happens stays there as
 * long as its hull, as one does with the clock far from it. */
int run_scene3d_tank_halves_clock_wrap(void) {
    Scene3dEntityTopHalf early, late;
    int beside, hulled, besideLate, hulledLate;
    bool wrapped;
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));

    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(om->flags, OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT, sizeof(om->flags));

    if (halvesFromClock(om, 100.0f, &early, &beside, &hulled, &wrapped) != 0) {
        free(om);
        return 1;
    }
    UT_ASSERT(!wrapped);
    UT_ASSERT(hulled > 50 && beside == hulled);

    /* The clock is taken back at 8000 seconds: start just before. */
    if (halvesFromClock(om, 7999.0f, &late, &besideLate, &hulledLate,
                        &wrapped) != 0) {
        free(om);
        return 1;
    }
    UT_ASSERT_MSG(wrapped, "the clock was not taken back");
    UT_ASSERT_MSG(abs(hulledLate - hulled) <= 1 && besideLate == hulledLate,
                  "top half beside its hull in %d builds of %d (%d of %d with "
                  "the clock at 100)", besideLate, hulledLate, beside, hulled);
    UT_ASSERT(late.pos[0] == early.pos[0] && late.pos[2] == early.pos[2]);
    UT_ASSERT(fabsf(late.pos[1] - early.pos[1]) < 1e-3f);

    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* Steps h with no fireball moving until it is down or dt*limit seconds
 * have gone; gives the seconds taken, and in *top the highest it went. */
static float halvesComeDown(Scene3dEntityTopHalf *h, float age, float dt,
                            float ground, float leanPitch, float leanRoll,
                            float *top, float *out, bool *falls) {
    float start = age, last = h->pos[1];
    int i;
    if (top != NULL) *top = h->pos[1];
    if (out != NULL) *out = 0.0f;
    if (falls != NULL) *falls = true;
    for (i = 0; i < 600 && !h->down; i++) {
        age += dt;
        if (!scene3dEntityTopHalfStep(h, 0.0f, 0.0f, 0.0f, 0.0f, ground,
                                      leanPitch, leanRoll, age, dt)) {
            break;
        }
        if (top != NULL && h->pos[1] > *top) *top = h->pos[1];
        if (out != NULL) {
            float dx = h->pos[0] - h->landTo[0], dz = h->pos[2] - h->landTo[1];
            float reach = sqrtf(dx * dx + dz * dz);
            if (reach > *out) *out = reach;
        }
        if (falls != NULL && h->pos[1] > last + 1e-4f &&
            age - start > 0.5f * h->landTime) {
            *falls = false; /* back up on the way down */
        }
        last = h->pos[1];
    }
    return age - start;
}

int run_scene3d_tank_halves_step(void) {
    Scene3dEntityTopHalf h, before;
    const float wreck[3] = { 10.5f, 0.0f, 20.5f };
    float age = 0.0f, top = 0.0f, fx = 10.5f, down, took, out;
    const float dt = 1.0f / 60.0f;
    bool falls;
    int i;

    scene3dEntityTopHalfStart(&h, wreck, 1.0f, 0.0f, 12345u);
    UT_ASSERT(h.pos[0] == 10.5f && h.pos[2] == 20.5f);
    UT_ASSERT(fabsf(h.pos[1] - SCENE3D_WRECK_TOP_LIFT) < 1e-6f);
    UT_ASSERT(h.heading == 1.0f && h.scale == SCENE3D_TOP_SCALE);
    UT_ASSERT(h.rest == SCENE3D_WRECK_TOP_REST);
    UT_ASSERT(fabsf(h.spin[0]) >= 5.0f && fabsf(h.spin[1]) >= 6.0f &&
              fabsf(h.spin[2]) >= 3.0f);
    UT_ASSERT(fabsf(h.lead[0] * h.lead[0] + h.lead[1] * h.lead[1] - 1.0f) < 1e-4f);
    /* No time, no move. */
    before = h;
    UT_ASSERT(scene3dEntityTopHalfStep(&h, 14.0f, 20.5f, 4.7f, 0.0f, 0.0f,
                                       0.0f, 0.0f, 0.5f, 0.0f));
    UT_ASSERT(memcmp(&before, &h, sizeof(h)) == 0);

    /* A whole fireball's run east at 4.7 squares a second: up to the peak
       and a square ahead of the fireball quickly, and still well up and
       ahead, over the fireball's smoke, at the end of the run. */
    for (i = 0; i < 96; i++) {
        age += dt;
        fx += 4.7f * dt;
        UT_ASSERT(scene3dEntityTopHalfStep(&h, fx, 20.5f, 4.7f, 0.0f, 0.0f,
                                           0.0f, 0.0f, age, dt));
        if (h.pos[1] > top) top = h.pos[1];
        if (i == 50) {
            UT_ASSERT_MSG(h.pos[0] - fx > 0.8f && h.pos[0] - fx < 1.05f,
                          "%f ahead", (double)(h.pos[0] - fx));
            UT_ASSERT(fabsf(h.pos[2] - 20.5f) < 1e-3f);
        }
    }
    UT_ASSERT_MSG(fabsf(top - SCENE3D_TOP_PEAK) < 0.02f, "peak %f", (double)top);
    UT_ASSERT_MSG(h.pos[1] > 1.6f && h.pos[0] - fx > 0.8f,
                  "%f up, %f ahead at the end", (double)h.pos[1],
                  (double)(h.pos[0] - fx));
    UT_ASSERT(h.lead[0] == 1.0f && h.lead[1] == 0.0f);
    UT_ASSERT(h.heading >= -3.15f && h.heading <= 3.15f);

    /* The fireball goes off: it comes down there, only ever lower, back to
       its own size, onto ground 0.2 high leaning a little, bounces as it
       lands, and lies there leaning as the ground does, on its foot or
       its roof, for as long as it is stepped. */
    down = scene3dEntityTopHalfLand(&h, fx, 20.5f, 0.2f, age, false);
    UT_ASSERT_MSG(down >= 0.6f && down < 0.8f, "%f to come down", (double)down);
    took = halvesComeDown(&h, age, dt, 0.2f, 0.1f, -0.05f, NULL, NULL, &falls);
    UT_ASSERT(falls);
    UT_ASSERT(fabsf(took - down) < 2.0f * dt);
    age += took;
    UT_ASSERT(h.down && h.pos[0] == fx && h.pos[2] == 20.5f);
    UT_ASSERT(h.scale == 1.0f);
    UT_ASSERT(h.pos[1] >= 0.2f + h.rest - 1e-5f &&
              h.pos[1] < 0.2f + h.rest + 0.045f);
    UT_ASSERT(h.pitch == 0.1f);
    UT_ASSERT(fabsf(remainderf(h.roll - (h.restRoll - 0.05f), 6.2831853f)) < 1e-4f);
    UT_ASSERT(h.restRoll == 0.0f || fabsf(h.restRoll - 3.14159265f) < 1e-4f);
    for (i = 0; i < 600; i++) {
        age += dt;
        UT_ASSERT(scene3dEntityTopHalfStep(&h, 0.0f, 0.0f, 0.0f, 0.0f, 0.2f,
                                           0.1f, -0.05f, age, dt));
    }
    UT_ASSERT(fabsf(h.pos[1] - (0.2f + h.rest)) < 1e-5f && h.scale == 1.0f);
    /* Ground that changes under it, a crater made there, is lain in. */
    UT_ASSERT(scene3dEntityTopHalfStep(&h, 0.0f, 0.0f, 0.0f, 0.0f, 0.05f,
                                       0.0f, 0.0f, age + dt, dt));
    UT_ASSERT(fabsf(h.pos[1] - (0.05f + h.rest)) < 1e-5f);

    /* A fireball that goes off at once, not having moved: the top half
       still goes well up and out to the side, and comes down on it. */
    scene3dEntityTopHalfStart(&h, wreck, 0.0f, 0.06f, 7u);
    UT_ASSERT(h.rest == 0.06f);
    UT_ASSERT(scene3dEntityTopHalfStep(&h, 10.5f, 20.5f, 0.0f, 0.0f, 0.0f,
                                       0.0f, 0.0f, dt, dt));
    down = scene3dEntityTopHalfLand(&h, 10.5f, 20.5f, 0.0f, dt, false);
    UT_ASSERT(down >= 1.0f);
    halvesComeDown(&h, dt, dt, 0.0f, 0.0f, 0.0f, &top, &out, NULL);
    UT_ASSERT_MSG(top > 1.2f && out > 0.5f, "%f up, %f out", (double)top,
                  (double)out);
    UT_ASSERT(h.down && h.pos[0] == 10.5f && h.pos[2] == 20.5f);

    /* Into the deep sea: under it whole, and gone. */
    scene3dEntityTopHalfStart(&h, wreck, 0.0f, 0.0f, 9u);
    for (i = 1; i <= 30; i++) {
        scene3dEntityTopHalfStep(&h, 10.5f, 20.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 0.0f, dt * (float)i, dt);
    }
    down = scene3dEntityTopHalfLand(&h, 10.5f, 20.5f, -0.1f, 30.0f * dt, true);
    for (i = 1; scene3dEntityTopHalfStep(&h, 0.0f, 0.0f, 0.0f, 0.0f, -0.1f,
                                         0.0f, 0.0f,
                                         30.0f * dt + (float)i * dt, dt);
         i++) {
        before = h;
    }
    UT_ASSERT(before.pos[1] < -0.1f && before.scale == SCENE3D_TOP_SCALE);
    UT_ASSERT(!h.down && h.scale == 0.0f);
    UT_ASSERT(fabsf((float)i * dt - down) < 2.0f * dt);
    return 0;
}

int run_scene3d_camera_fire_follow(void) {
    screenTanks tanks;
    struct screenBulletsObj fire;
    screenBullets bullets;
    static Scene3dPlacement out[256];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dCamera cam;
    float wreck[3], age, step, dx, dz, want;
    Scene3dEntityTopHalf half;
    int i;

    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_SELF_0;

    /* The player's own tank blows up at (100.5, 100.5). */
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);
    tanks.pos[0].frame = TANK_TRANSPARENT;
    halvesFire(&fire, 100.52f, 100.5f);
    bullets = &fire;
    scene3dEntitiesAdvance(0.02f);
    scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(scene3dEntitiesSelfWreck(wreck, &age));

    /* Told nothing, the camera on the wreck stays there whatever it is
       given. */
    scene3dCameraInit(&cam);
    scene3dCameraUpdate(&cam, 100.5f, 0.0f, 100.5f, 0.0f, 0.0f);
    scene3dCameraUpdate(&cam, 100.5f, 0.0f, 99.0f, 0.0f, 1.0f / 60.0f);
    UT_ASSERT(fabsf(cam.focus[2] - 100.5f) < 1e-4f);

    /* On the fireball: there smoothly, a part of the way each update, and
       the wreck does not hold it. */
    cam.fireFollowed = true;
    scene3dCameraUpdate(&cam, 100.5f, 0.0f, 99.0f, 0.0f, 1.0f / 60.0f);
    step = 100.5f - cam.focus[2];
    UT_ASSERT_MSG(step > 0.05f && step < 1.0f, "moved %f", (double)step);
    for (i = 0; i < 120; i++) {
        scene3dCameraUpdate(&cam, 100.5f, 0.0f, 99.0f, 0.0f, 1.0f / 60.0f);
    }
    /* Framed half way to the fireball's top half, which in this test
       has not left the wreck. */
    UT_ASSERT(scene3dEntitiesTopHalvesIn(NULL, &half, 1) == 1);
    want = 99.0f + (half.pos[2] - 99.0f) * SCENE3D_TOP_FRAME;
    UT_ASSERT_MSG(fabsf(cam.focus[2] - want) < 0.01f &&
                  fabsf(cam.focus[1] - half.pos[1] * SCENE3D_TOP_FRAME) < 0.01f,
                  "focus %f %f, want %f", (double)cam.focus[1],
                  (double)cam.focus[2], (double)want);
    /* It looks at that itself, not ahead of it as of a tank. */
    UT_ASSERT(cam.fireBlend > 0.99f);
    dx = cam.target[0] - cam.focus[0];
    dz = cam.target[2] - cam.focus[2];
    UT_ASSERT_MSG(dx * dx + dz * dz < 0.01f * 0.01f, "looks %f %f off",
                  (double)dx, (double)dz);
    /* With no top half near, it is the fireball, and it stays where it is
       put once the fireball has gone, the wreck still not holding it. */
    {
        const float farAway[3] = { 50.0f, 0.0f, 50.0f };
        float got[3];
        UT_ASSERT(!scene3dEntitiesTopHalfFrameIn(NULL, farAway, got));
        UT_ASSERT(got[0] == 50.0f && got[1] == 0.0f && got[2] == 50.0f);
    }
    scene3dEntitiesReset();
    for (i = 0; i < 120; i++) {
        scene3dCameraUpdate(&cam, 100.5f, 0.0f, 99.0f, 0.0f, 1.0f / 60.0f);
    }
    UT_ASSERT(fabsf(cam.focus[2] - 99.0f) < 0.01f);

    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* An angle the short way round, in -pi to pi. */
static float manualWrapF(float a) {
    return atan2f(sinf(a), cosf(a));
}

/* One frame of the camera under Manual, on the fireball or not. */
static void manualWreckFrame(Scene3dCamera *cam, float x, float z, float aim,
                             float dt, bool fire) {
    scene3dCameraSetSlide(cam, 0.38f);
    scene3dCameraSetTopDown(cam, false);
    scene3dCameraSetTurnTime(cam, 0.0f);
    scene3dCameraSetHeadingMode(cam, SCENE3D_CAM_HEADING_MANUAL);
    scene3dCameraSetOffTank(cam, false);
    scene3dCameraLookStay(cam, true);
    cam->rigSet = false;
    cam->fireFollowed = fire;
    scene3dCameraUpdate(cam, x, 0.0f, z, aim, dt);
}

/* Manual, a fireball death and a respawn close by (inside
 * SCENE3D_CAM_CUT_DISTANCE, so no cut): while the wreck holds the camera
 * its facing is held, and is not yet the player's, so the ease back to the
 * player's facing waits. Once the camera is back on the tank it eases from
 * the real gap at the rate a look let go eases back, not in one frame. */
int run_scene3d_camera_manual_wreck(void) {
    const float dt = 1.0f / 60.0f;
    const float share = expf(-SCENE3D_CAM_LOOK_RETURN_RATE * dt);
    screenTanks tanks;
    struct screenBulletsObj fire;
    screenBullets bullets;
    static Scene3dPlacement out[256];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dCamera cam;
    float wreck[3], age, mine, held, gap0, gap1;
    const float aim = 0.7f, fireAim = 0.7f + 2.2f;
    int i;

    UT_ASSERT(om != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].frame = TANK_SELF_0;
    scene3dEntitiesReset();
    scene3dEntitiesBuild(out, 256, &tanks, NULL, NULL, om, NULL);

    /* Manual, on the tank at (100.5, 100.5). */
    scene3dCameraInit(&cam);
    scene3dCameraSetViewport(&cam, 1920.0f, 1080.0f);
    manualWreckFrame(&cam, 100.5f, 100.5f, aim, 0.0f, false);
    for (i = 0; i < 30; i++) {
        manualWreckFrame(&cam, 100.5f, 100.5f, aim, dt, false);
    }
    mine = cam.manualYaw;
    UT_ASSERT(cam.manualValid && fabsf(manualWrapF(cam.followYaw - mine)) < 1e-4f);

    /* The tank blows up there: the camera goes on the fireball, which
       sets Manual aside and turns the camera its own way. */
    tanks.pos[0].frame = TANK_TRANSPARENT;
    halvesFire(&fire, 100.52f, 100.5f);
    bullets = &fire;
    scene3dEntitiesAdvance(0.02f);
    scene3dEntitiesBuild(out, 256, &tanks, NULL, &bullets, om, NULL);
    UT_ASSERT(scene3dEntitiesSelfWreck(wreck, &age));
    for (i = 0; i < 60; i++) {
        manualWreckFrame(&cam, 100.5f, 100.5f, fireAim, dt, true);
    }
    UT_ASSERT(cam.manualAside);
    gap0 = manualWrapF(cam.followYaw - mine);
    UT_ASSERT_MSG(fabsf(gap0) > 0.5f, "gap %f", (double)gap0);

    /* Off the fireball, the wreck still there: the camera stays on it,
       its facing held, and Manual stays set aside. */
    held = cam.followYaw;
    for (i = 0; i < 20; i++) {
        manualWreckFrame(&cam, 100.5f, 100.5f, aim, dt, false);
        UT_ASSERT_MSG(cam.manualAside, "wreck frame %d", i);
        UT_ASSERT_MSG(fabsf(manualWrapF(cam.followYaw - held)) < 1e-5f,
                      "wreck frame %d", i);
    }

    /* The wreck gone and the tank back three squares off: no cut, and the
       facing eases back from the real gap. */
    scene3dEntitiesReset();
    UT_ASSERT(3.0f < SCENE3D_CAM_CUT_DISTANCE);
    manualWreckFrame(&cam, 103.5f, 100.5f, aim, dt, false);
    gap1 = manualWrapF(cam.followYaw - mine);
    UT_ASSERT_MSG(fabsf(gap1 - gap0 * share) < 1e-3f, "gap0 %f gap1 %f",
                  (double)gap0, (double)gap1);
    for (i = 0; i < 240; i++) {
        manualWreckFrame(&cam, 103.5f, 100.5f, aim, dt, false);
    }
    UT_ASSERT(!cam.manualAside);
    UT_ASSERT(fabsf(manualWrapF(cam.followYaw - mine)) < 1e-6f);

    scene3dEntitiesReset();
    free(om);
    return 0;
}
