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
 * A boat riding the water's swell at ultra quality
 * (scene3d_swell.c): the swell is the water shader's own
 * long waves, a boat's lift and lean stay under their
 * limits and follow the slope the right way round, a
 * moored boat's vertices are marked without changing what
 * their tags name, and a tank on its boat rides only at
 * ultra quality.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_swell.h"
#include "scene3d/scene3d_types.h"

/* The first two layers of waterSlope in scene3d.frag.hlsl, worked out apart
 * from this code, in double precision, at these places, times and kinds of
 * water: x, z, time, open, sea, then the height and the slope east and
 * south. */
static const float kWater[][8] = {
    { 53.6f, 27.2f, 3.0f, 1.0f, 1.0f, -0.0978646f, 0.0019436f, -0.0079089f },
    { 10.25f, 200.75f, 1234.5f, 1.0f, 1.0f, -0.0373160f, -0.0579124f,
      0.0047314f },
    { 47.5f, 28.5f, 0.001f, 0.0f, 0.0f, 0.0019314f, -0.0087914f, -0.0024128f },
    { 120.3f, 64.9f, 3599.0f, 0.0f, 0.0f, -0.0028924f, 0.0118918f,
      -0.0052986f },
    { -3.4f, 7.7f, 17.0f, 0.5f, 1.0f, 0.0003043f, -0.0248308f, -0.0137644f },
    { 200.0f, 13.0f, 600.25f, 0.3f, 0.6f, 0.0010565f, 0.0068011f,
      0.0145072f },
};

int run_scene3d_swell_water(void) {
    size_t i;
    for (i = 0; i < sizeof(kWater) / sizeof(kWater[0]); i++) {
        const float *w = kWater[i];
        float out[3];
        int k;
        scene3dSwellAt(w[0], w[1], w[2], w[3], w[4], out);
        for (k = 0; k < 3; k++) {
            UT_ASSERT(fabsf(out[k] - w[5 + k]) < 2e-4f);
        }
    }
    /* The slope is how the height changes: a small step each way. */
    for (i = 0; i < sizeof(kWater) / sizeof(kWater[0]); i++) {
        const float *w = kWater[i];
        const float step = 0.01f;
        float at[3], east[3], south[3];
        scene3dSwellAt(w[0], w[1], w[2], w[3], w[4], at);
        scene3dSwellAt(w[0] + step, w[1], w[2], w[3], w[4], east);
        scene3dSwellAt(w[0], w[1] + step, w[2], w[3], w[4], south);
        UT_ASSERT(fabsf((east[0] - at[0]) / step - at[1]) < 0.01f);
        UT_ASSERT(fabsf((south[0] - at[0]) / step - at[2]) < 0.01f);
    }
    return 0;
}

int run_scene3d_swell_limits(void) {
    const float most = atanf(SCENE3D_SWELL_TILT_MOST) + 1e-5f;
    double seaLean = 0.0, riverLean = 0.0, seaLift = 0.0, riverLift = 0.0;
    int i, samples = 4000;
    srand(7);
    for (i = 0; i < samples; i++) {
        float x = (float)(rand() % 25600) / 100.0f;
        float z = (float)(rand() % 25600) / 100.0f;
        float t = (float)(rand() % 360000) / 100.0f;
        float heading = (float)(rand() % 628) / 100.0f;
        float sea[3], river[3];
        scene3dSwellPose(x, z, t, heading, 1.0f, 1.0f, sea);
        scene3dSwellPose(x, z, t, heading, 0.0f, 0.0f, river);
        UT_ASSERT(fabsf(sea[0]) < SCENE3D_SWELL_HEAVE_MOST);
        UT_ASSERT(fabsf(sea[1]) <= most && fabsf(sea[2]) <= most);
        UT_ASSERT(fabsf(river[0]) < SCENE3D_SWELL_HEAVE_MOST);
        UT_ASSERT(fabsf(river[1]) <= most && fabsf(river[2]) <= most);
        seaLean += fabsf(sea[1]) + fabsf(sea[2]);
        riverLean += fabsf(river[1]) + fabsf(river[2]);
        seaLift += fabsf(sea[0]);
        riverLift += fabsf(river[0]);
    }
    /* Open sea moves a boat; a river much less. */
    UT_ASSERT(seaLean / samples > 0.02);
    UT_ASSERT(riverLean < seaLean * 0.3);
    UT_ASSERT(seaLift / samples > 0.004);
    UT_ASSERT(riverLift < seaLift * 0.3);
    return 0;
}

int run_scene3d_swell_pose(void) {
    /* Find a place where the sea rises to the east and to the south. */
    float x = 0.0f, tilt[3];
    float pose[3];
    for (x = 0.0f; x < 200.0f; x += 0.37f) {
        scene3dSwellTilt(x, 31.0f, 5.0f, 1.0f, 1.0f, tilt);
        if (tilt[1] > 0.01f && tilt[2] > 0.01f) break;
    }
    UT_ASSERT(x < 200.0f);
    /* Facing east the water rises ahead and to the right (south). */
    scene3dSwellPose(x, 31.0f, 5.0f, 1.5707963f, 1.0f, 1.0f, pose);
    UT_ASSERT(fabsf(pose[1] - atanf(tilt[1])) < 1e-4f);
    UT_ASSERT(fabsf(pose[2] + atanf(tilt[2])) < 1e-4f);
    /* Facing north, it rises behind and to the right (east). */
    scene3dSwellPose(x, 31.0f, 5.0f, 0.0f, 1.0f, 1.0f, pose);
    UT_ASSERT(fabsf(pose[1] + atanf(tilt[2])) < 1e-4f);
    UT_ASSERT(fabsf(pose[2] + atanf(tilt[1])) < 1e-4f);
    /* The lift is the same whichever way it faces. */
    UT_ASSERT(fabsf(pose[0] - tilt[0]) < 1e-6f);
    return 0;
}

int run_scene3d_swell_mark(void) {
    static const float kMoved[] = { SCENE3D_TAG_NONE, SCENE3D_MATERIAL_UNLIT,
                                    SCENE3D_MATERIAL_PLAIN,
                                    SCENE3D_MATERIAL_MASONRY,
                                    SCENE3D_MATERIAL_GLOW,
                                    SCENE3D_MATERIAL_TRACK,
                                    SCENE3D_MATERIAL_CLOTH,
                                    SCENE3D_MATERIAL_GUN,
                                    SCENE3D_MATERIAL_PAVING };
    static const float kKept[] = { SCENE3D_MATERIAL_GROUND,
                                   SCENE3D_MATERIAL_SWAMP,
                                   SCENE3D_MATERIAL_LEAVES,
                                   SCENE3D_MATERIAL_BOW_WAVE,
                                   SCENE3D_MATERIAL_LEAVES_FAR,
                                   SCENE3D_MATERIAL_FACING,
                                   SCENE3D_MATERIAL_CANOPY,
                                   SCENE3D_MATERIAL_TUFT,
                                   SCENE3D_MATERIAL_FOAM,
                                   SCENE3D_MATERIAL_SOFT };
    size_t i;
    int dx, dz;
    for (i = 0; i < sizeof(kMoved) / sizeof(kMoved[0]); i++) {
        for (dz = -1; dz <= 1; dz++) {
            for (dx = -1; dx <= 1; dx++) {
                /* A vertex over the square (40 + dx, 60 + dz) of a boat on
                 * (40, 60). */
                float x = 40.5f + (float)dx * 0.7f, z = 60.5f + (float)dz * 0.7f;
                float tag = scene3dSwellMark(kMoved[i], x, z, 40, 60);
                int mx = -1, my = -1;
                UT_ASSERT(tag != kMoved[i]);
                /* Rounded, it names what it did. */
                UT_ASSERT(floorf(tag + 0.5f) == kMoved[i]);
                UT_ASSERT((tag >= 0.0f) == (kMoved[i] >= 0.0f));
                UT_ASSERT(SCENE3D_TAG_NONE != kMoved[i] || tag < -0.5f);
                UT_ASSERT(scene3dSwellMarked(tag, x, z, &mx, &my));
                UT_ASSERT(mx == 40 && my == 60);
            }
        }
        UT_ASSERT(!scene3dSwellMarked(kMoved[i], 40.5f, 60.5f, &dx, &dz));
    }
    for (i = 0; i < sizeof(kKept) / sizeof(kKept[0]); i++) {
        UT_ASSERT(scene3dSwellMark(kKept[i], 40.5f, 60.5f, 40, 60) ==
                  kKept[i]);
    }
    /* A material with its tree's trunk beside it is not marked either, nor
     * a vertex further than a square from the boat's. */
    UT_ASSERT(scene3dSwellMark(SCENE3D_LEAF_ANCHOR(0.2f, 0.1f) +
                                   SCENE3D_MATERIAL_LEAVES,
                               40.5f, 60.5f, 40, 60) ==
              SCENE3D_LEAF_ANCHOR(0.2f, 0.1f) + SCENE3D_MATERIAL_LEAVES);
    UT_ASSERT(scene3dSwellMark(SCENE3D_MATERIAL_PLAIN, 42.5f, 60.5f, 40, 60) ==
              SCENE3D_MATERIAL_PLAIN);
    return 0;
}

/* A tank on its boat facing east in the middle of a wide sea, at (100, 100):
 * the hull the build places. */
static Scene3dPlacement boatBuild(Scene3dEntityState *es,
                                  const OverviewMap *om, uint32_t quality,
                                  float time, bool timed) {
    screenTanks tanks;
    Scene3dPlacement out[32];
    int count, i;
    Scene3dPlacement none;
    memset(&none, 0, sizeof(none));
    memset(&tanks, 0, sizeof(tanks));
    tanks.numTanksScreen = 1;
    tanks.pos[0].mx = 100;
    tanks.pos[0].my = 100;
    tanks.pos[0].angle = BRADIANS_EAST;
    tanks.pos[0].frame = (BYTE)(TANK_SELF_4 + TANK_BOAT_ADD);
    tanks.pos[0].playerNum = 2;
    scene3dEntitiesResetIn(es);
    scene3dEntitiesSetQualityIn(es, quality);
    if (timed) scene3dEntitiesSetSwellTimeIn(es, time);
    count = scene3dEntitiesBuildIn(es, out, 32, &tanks, NULL, NULL, om, NULL);
    for (i = 0; i < count && i < 32; i++) {
        if (out[i].kind == SCENE3D_MODEL_TANK_BOAT) return out[i];
    }
    return none;
}

int run_scene3d_swell_ultra_only(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    Scene3dEntityState *es = scene3dEntityStateCreate();
    Scene3dPlacement p, again;
    uint32_t below[3] = { SCENE3D_QUALITY_LOW, SCENE3D_QUALITY_MEDIUM,
                          SCENE3D_QUALITY_HIGH };
    float pose[3];
    int i, k, moved = 0;

    UT_ASSERT(om != NULL && es != NULL);
    memset(om->tile, DEEP_SEA_SOLID, sizeof(om->tile));
    for (i = 0; i < 3; i++) {
        p = boatBuild(es, om, below[i], 4.0f, true);
        UT_ASSERT(p.kind == SCENE3D_MODEL_TANK_BOAT);
        UT_ASSERT(p.swell[0] == 0.0f && p.swell[1] == 0.0f &&
                  p.swell[2] == 0.0f);
    }
    /* At ultra quality with no time given, nothing rides. */
    scene3dEntityStateDestroy(es);
    es = scene3dEntityStateCreate();
    p = boatBuild(es, om, SCENE3D_QUALITY_ULTRA, 0.0f, false);
    UT_ASSERT(p.swell[0] == 0.0f && p.swell[1] == 0.0f && p.swell[2] == 0.0f);
    for (k = 0; k < 8; k++) {
        float t = 1.0f + 7.3f * (float)k;
        p = boatBuild(es, om, SCENE3D_QUALITY_ULTRA, t, true);
        UT_ASSERT(p.kind == SCENE3D_MODEL_TANK_BOAT);
        /* Out at sea, as the pose there says; the placement's own place,
         * which the camera follows, is not moved. */
        scene3dSwellPose(p.pos[0], p.pos[2], t, p.heading, 1.0f, 1.0f, pose);
        for (i = 0; i < 3; i++) UT_ASSERT(fabsf(p.swell[i] - pose[i]) < 1e-6f);
        again = boatBuild(es, om, SCENE3D_QUALITY_HIGH, t, true);
        UT_ASSERT(fabsf(again.pos[1] - p.pos[1]) < 1e-6f);
        UT_ASSERT(again.pitch == p.pitch && again.roll == p.roll);
        if (p.swell[1] != 0.0f) moved++;
    }
    UT_ASSERT(moved > 0);
    scene3dEntityStateDestroy(es);
    free(om);
    return 0;
}
