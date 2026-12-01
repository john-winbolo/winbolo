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
 * ultra quality; a mine lying in a river or the sea is
 * marked to ride as a moored boat is, and one on land or
 * on a bridge is not; a boat or a mine out at sea is
 * marked to ride the open sea's swell, and one on a river
 * the river's.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "overview_types.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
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
                float tag = scene3dSwellMark(kMoved[i], x, z, 40, 60, 0.0f,
                                             0.0f);
                int mx = -1, my = -1;
                float open = -1.0f, sea = -1.0f;
                UT_ASSERT(tag != kMoved[i]);
                /* Rounded, it names what it did. */
                UT_ASSERT(floorf(tag + 0.5f) == kMoved[i]);
                UT_ASSERT((tag >= 0.0f) == (kMoved[i] >= 0.0f));
                UT_ASSERT(SCENE3D_TAG_NONE != kMoved[i] || tag < -0.5f);
                UT_ASSERT(scene3dSwellMarked(tag, x, z, &mx, &my, &open,
                                             &sea));
                UT_ASSERT(mx == 40 && my == 60);
                UT_ASSERT(open == 0.0f && sea == 0.0f);
            }
        }
        {
            float open, sea;
            UT_ASSERT(!scene3dSwellMarked(kMoved[i], 40.5f, 60.5f, &dx, &dz,
                                          &open, &sea));
        }
    }
    for (i = 0; i < sizeof(kKept) / sizeof(kKept[0]); i++) {
        UT_ASSERT(scene3dSwellMark(kKept[i], 40.5f, 60.5f, 40, 60, 1.0f,
                                   1.0f) == kKept[i]);
    }
    /* A material with its tree's trunk beside it is not marked either, nor
     * a vertex further than a square from the boat's. */
    UT_ASSERT(scene3dSwellMark(SCENE3D_LEAF_ANCHOR(0.2f, 0.1f) +
                                   SCENE3D_MATERIAL_LEAVES,
                               40.5f, 60.5f, 40, 60, 0.0f, 0.0f) ==
              SCENE3D_LEAF_ANCHOR(0.2f, 0.1f) + SCENE3D_MATERIAL_LEAVES);
    UT_ASSERT(scene3dSwellMark(SCENE3D_MATERIAL_PLAIN, 42.5f, 60.5f, 40, 60,
                               0.0f, 0.0f) == SCENE3D_MATERIAL_PLAIN);
    return 0;
}

int run_scene3d_swell_mark_sea(void) {
    static const float kNamed[] = { SCENE3D_TAG_NONE, SCENE3D_MATERIAL_PLAIN,
                                    SCENE3D_MATERIAL_GUN,
                                    SCENE3D_MATERIAL_PAVING };
    const int steps = SCENE3D_SWELL_SHARE_STEPS;
    size_t i;
    int a, b, dx, dz;
    for (i = 0; i < sizeof(kNamed) / sizeof(kNamed[0]); i++) {
        for (a = 0; a <= steps; a++) {
            for (b = 0; b <= steps; b++) {
                float wantOpen = (float)a / (float)steps;
                float wantSea = (float)b / (float)steps;
                for (dz = -1; dz <= 1; dz++) {
                    for (dx = -1; dx <= 1; dx++) {
                        float x = 40.5f + (float)dx * 0.7f;
                        float z = 60.5f + (float)dz * 0.7f;
                        float tag = scene3dSwellMark(kNamed[i], x, z, 40, 60,
                                                     wantOpen, wantSea);
                        float open = -1.0f, sea = -1.0f;
                        int mx = -1, my = -1;
                        /* Every kind of water is marked, and rounded the tag
                         * still names what it did: the largest mark is
                         * under a half. */
                        UT_ASSERT(tag != kNamed[i]);
                        UT_ASSERT(floorf(tag + 0.5f) == kNamed[i]);
                        UT_ASSERT(tag - kNamed[i] < 0.45f);
                        UT_ASSERT(scene3dSwellMarked(tag, x, z, &mx, &my,
                                                     &open, &sea));
                        UT_ASSERT(mx == 40 && my == 60);
                        UT_ASSERT(open == wantOpen && sea == wantSea);
                    }
                }
            }
        }
    }
    /* Shares between the steps go to the nearest, and out of range are held
     * to it. */
    {
        float open, sea;
        int mx, my;
        float tag = scene3dSwellMark(SCENE3D_MATERIAL_PLAIN, 40.5f, 60.5f, 40,
                                     60, 0.6f, 0.9f);
        UT_ASSERT(scene3dSwellMarked(tag, 40.5f, 60.5f, &mx, &my, &open,
                                     &sea));
        UT_ASSERT(open == 0.5f && sea == 1.0f);
        tag = scene3dSwellMark(SCENE3D_MATERIAL_PLAIN, 40.5f, 60.5f, 40, 60,
                               -0.3f, 1.7f);
        UT_ASSERT(scene3dSwellMarked(tag, 40.5f, 60.5f, &mx, &my, &open,
                                     &sea));
        UT_ASSERT(open == 0.0f && sea == 1.0f);
    }
    return 0;
}

int run_scene3d_swell_sea_of(void) {
    /* Deep sea is all sea, a river none; a boat takes its water
     * neighbours'. */
    UT_ASSERT(scene3dSwellSeaOf(1, 0, 0, 0) == 1.0f);
    UT_ASSERT(scene3dSwellSeaOf(0, 0, 8, 8) == 0.0f);
    UT_ASSERT(scene3dSwellSeaOf(0, 1, 8, 8) == 1.0f);
    UT_ASSERT(scene3dSwellSeaOf(0, 1, 3, 6) == 0.5f);
    UT_ASSERT(scene3dSwellSeaOf(0, 1, 0, 5) == 0.0f);
    UT_ASSERT(scene3dSwellSeaOf(0, 1, 0, 0) == 0.0f);
    /* Not told how far land is: deep water is open, the shallows less, and
     * a river never. */
    UT_ASSERT(fabsf(scene3dSwellOpenOf(1.0f, -1.0f, SCENE3D_SEA_DEPTH) -
                    1.0f) < 1e-6f);
    UT_ASSERT(scene3dSwellOpenOf(1.0f, -1.0f, 0.05f) == 0.0f);
    UT_ASSERT(scene3dSwellOpenOf(1.0f, -1.0f, 0.17f) > 0.2f &&
              scene3dSwellOpenOf(1.0f, -1.0f, 0.17f) < 0.8f);
    UT_ASSERT(scene3dSwellOpenOf(0.0f, -1.0f, SCENE3D_SEA_DEPTH) == 0.0f);
    /* Told: open only well out from land, the sea's shallows reaching
     * further than a river's. */
    UT_ASSERT(scene3dSwellOpenOf(1.0f, 0.5f, 1.0f) == 0.0f);
    UT_ASSERT(scene3dSwellOpenOf(1.0f, 4.0f, 1.0f) == 1.0f);
    UT_ASSERT(scene3dSwellOpenOf(1.0f, 1.5f, 1.0f) <
              scene3dSwellOpenOf(1.0f, 2.5f, 1.0f));
    UT_ASSERT(scene3dSwellOpenOf(0.5f, 4.0f, 1.0f) == 0.5f);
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

/* The chunk the mines are laid in, and its first square. */
#define MINE_CX 2
#define MINE_CY 3
#define MINE_X0 (MINE_CX * SCENE3D_CHUNK_SQUARES)
#define MINE_Y0 (MINE_CY * SCENE3D_CHUNK_SQUARES)

/* Sea in the chunk's west, a river two squares wide down its middle with a
 * bridge over it, grass in its east; all of it seen. */
static OverviewMap *mineMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    scene3dGroundSetDetail(false);
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = MINE_X0; x < MINE_X0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = MINE_Y0; y < MINE_Y0 + SCENE3D_CHUNK_SQUARES; y++) {
            int across = x - MINE_X0;
            om->tile[x][y] = across < 6                    ? DEEP_SEA_SOLID
                             : across == 8 || across == 9 ? RIVER_SOLID
                                                          : GRASS;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    om->tile[MINE_X0 + 8][MINE_Y0 + 12] = ROAD_WATER1;
    om->tile[MINE_X0 + 9][MINE_Y0 + 12] = ROAD_WATER1;
    return om;
}

/* How many of the mesh's vertices are marked to turn about the square
 * (mx, my), and how many are marked at all; water[0] and water[1] the open
 * and sea they are marked with, -1 where those about (mx, my) do not all
 * agree, or where there are none. */
static uint32_t markedRiding(const Scene3dMesh *m, int mx, int my,
                             uint32_t *all, float water[2]) {
    uint32_t i, count = 0;
    *all = 0;
    water[0] = water[1] = -1.0f;
    for (i = 0; i < m->vertCount; i++) {
        const Scene3dVertex *v = &m->verts[i];
        int sx, sy;
        float open, sea;
        if (!scene3dSwellMarked(v->tag[0], v->pos[0], v->pos[2], &sx, &sy,
                                &open, &sea)) {
            continue;
        }
        (*all)++;
        if (sx != mx || sy != my) continue;
        if (count == 0) {
            water[0] = open;
            water[1] = sea;
        } else if (water[0] != open || water[1] != sea) {
            water[0] = water[1] = -2.0f;
        }
        count++;
    }
    if (water[0] < -1.5f) water[0] = water[1] = -1.0f;
    return count;
}

static uint32_t markedAbout(const Scene3dMesh *m, int mx, int my,
                            uint32_t *all) {
    float water[2];
    return markedRiding(m, mx, my, all, water);
}

int run_scene3d_swell_mine(void) {
    static const int kSea[2] = { MINE_X0 + 2, MINE_Y0 + 4 };
    static const int kRiver[2] = { MINE_X0 + 8, MINE_Y0 + 4 };
    static const int kLand[2] = { MINE_X0 + 13, MINE_Y0 + 4 };
    static const int kBridge[2] = { MINE_X0 + 9, MINE_Y0 + 12 };
    OverviewMap *om = mineMap();
    Scene3dMesh m;
    Scene3dAtlas atlas;
    int style;

    UT_ASSERT(om != NULL);
    scene3dMeshInit(&m);
    memset(&atlas, 0, sizeof(atlas));
    atlas.tile[GRASS].u0 = 0.125f;
    atlas.tile[GRASS].v0 = 0.25f;
    atlas.tile[GRASS].u1 = 0.1875f;
    atlas.tile[GRASS].v1 = 0.3125f;
    atlas.tile[RIVER_SOLID] = atlas.tile[GRASS];
    atlas.tile[DEEP_SEA_SOLID] = atlas.tile[GRASS];
    atlas.tile[ROAD_WATER1] = atlas.tile[GRASS];

    /* Painted ground, then ground from a tile sheet. */
    for (style = 0; style < 2; style++) {
        Scene3dGroundStyle gs = style == 0 ? SCENE3D_GROUND_STYLE_PAINTED
                                           : SCENE3D_GROUND_STYLE_TILES;
        const Scene3dAtlas *sheet = style == 0 ? NULL : &atlas;
        uint32_t bare, all, sea, river, alone;

        om->flags[kSea[0]][kSea[1]] &= (uint8_t)~OVERVIEW_F_MINE;
        om->flags[kRiver[0]][kRiver[1]] &= (uint8_t)~OVERVIEW_F_MINE;
        om->flags[kLand[0]][kLand[1]] &= (uint8_t)~OVERVIEW_F_MINE;
        om->flags[kBridge[0]][kBridge[1]] &= (uint8_t)~OVERVIEW_F_MINE;

        /* No mine and no boat: nothing is marked. */
        UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, sheet, NULL, MINE_CX,
                                                MINE_CY, gs));
        bare = m.vertCount;
        UT_ASSERT(markedAbout(&m, kSea[0], kSea[1], &all) == 0 && all == 0);

        /* A mine at sea: every vertex it adds is marked to turn about its
         * square, and nothing else is. */
        om->flags[kSea[0]][kSea[1]] |= OVERVIEW_F_MINE;
        UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, sheet, NULL, MINE_CX,
                                                MINE_CY, gs));
        UT_ASSERT(m.vertCount > bare);
        alone = markedAbout(&m, kSea[0], kSea[1], &all);
        UT_ASSERT(alone == m.vertCount - bare && all == alone);

        /* Mines on grass and on the bridge add vertices but none marked. */
        om->flags[kLand[0]][kLand[1]] |= OVERVIEW_F_MINE;
        om->flags[kBridge[0]][kBridge[1]] |= OVERVIEW_F_MINE;
        UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, sheet, NULL, MINE_CX,
                                                MINE_CY, gs));
        UT_ASSERT(m.vertCount > bare + 2 * alone);
        UT_ASSERT(markedAbout(&m, kLand[0], kLand[1], &all) == 0);
        UT_ASSERT(markedAbout(&m, kBridge[0], kBridge[1], &all) == 0);
        UT_ASSERT(all == alone);

        /* A mine in the river rides as well, as much of it as at sea. */
        om->flags[kRiver[0]][kRiver[1]] |= OVERVIEW_F_MINE;
        UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, sheet, NULL, MINE_CX,
                                                MINE_CY, gs));
        sea = markedAbout(&m, kSea[0], kSea[1], &all);
        river = markedAbout(&m, kRiver[0], kRiver[1], &all);
        UT_ASSERT(sea == alone && river == alone);
        UT_ASSERT(all == sea + river);
    }
    scene3dMeshFree(&m);
    free(om);
    return 0;
}

/* A chunk of the mine map's water with mines and boats on it, painted and
 * from a tile sheet: what is out at sea rides the open sea's swell and what
 * is on the river the river's. */
int run_scene3d_swell_sea_marks(void) {
    /* Two squares from the sea's east edge and five from it, a boat beside
     * the shore, a boat out at sea, and a boat and a mine on the river. */
    static const int kSeaMine[2] = { MINE_X0 + 2, MINE_Y0 + 4 };
    static const int kShoreMine[2] = { MINE_X0 + 5, MINE_Y0 + 6 };
    static const int kSeaBoat[2] = { MINE_X0 + 1, MINE_Y0 + 9 };
    static const int kShoreBoat[2] = { MINE_X0 + 5, MINE_Y0 + 11 };
    static const int kRiverBoat[2] = { MINE_X0 + 8, MINE_Y0 + 9 };
    static const int kRiverMine[2] = { MINE_X0 + 9, MINE_Y0 + 4 };
    OverviewMap *om = mineMap();
    Scene3dMesh m;
    Scene3dAtlas atlas;
    int style;

    UT_ASSERT(om != NULL);
    om->tile[kSeaBoat[0]][kSeaBoat[1]] = BOAT_0;
    om->tile[kShoreBoat[0]][kShoreBoat[1]] = BOAT_0;
    om->tile[kRiverBoat[0]][kRiverBoat[1]] = BOAT_0;
    om->flags[kSeaMine[0]][kSeaMine[1]] |= OVERVIEW_F_MINE;
    om->flags[kShoreMine[0]][kShoreMine[1]] |= OVERVIEW_F_MINE;
    om->flags[kRiverMine[0]][kRiverMine[1]] |= OVERVIEW_F_MINE;
    scene3dMeshInit(&m);
    memset(&atlas, 0, sizeof(atlas));
    atlas.tile[GRASS].u0 = 0.125f;
    atlas.tile[GRASS].v0 = 0.25f;
    atlas.tile[GRASS].u1 = 0.1875f;
    atlas.tile[GRASS].v1 = 0.3125f;
    atlas.tile[RIVER_SOLID] = atlas.tile[GRASS];
    atlas.tile[DEEP_SEA_SOLID] = atlas.tile[GRASS];
    atlas.tile[ROAD_WATER1] = atlas.tile[GRASS];

    for (style = 0; style < 2; style++) {
        Scene3dGroundStyle gs = style == 0 ? SCENE3D_GROUND_STYLE_PAINTED
                                           : SCENE3D_GROUND_STYLE_TILES;
        const Scene3dAtlas *sheet = style == 0 ? NULL : &atlas;
        float water[2];
        uint32_t all;

        UT_ASSERT(scene3dGroundBuildChunkStyled(&m, om, sheet, NULL, MINE_CX,
                                                MINE_CY, gs));
        /* Out at sea: all sea, and open, deep water. */
        UT_ASSERT(markedRiding(&m, kSeaMine[0], kSeaMine[1], &all, water) > 0);
        UT_ASSERT(water[1] == 1.0f && water[0] == 1.0f);
        UT_ASSERT(markedRiding(&m, kSeaBoat[0], kSeaBoat[1], &all, water) > 0);
        UT_ASSERT(water[1] == 1.0f && water[0] == 1.0f);
        /* Beside the shore: still sea, its own water as deep as the drawer
         * shows it there. */
        UT_ASSERT(markedRiding(&m, kShoreMine[0], kShoreMine[1], &all,
                               water) > 0);
        UT_ASSERT(water[1] == 1.0f && water[0] >= 0.0f);
        UT_ASSERT(markedRiding(&m, kShoreBoat[0], kShoreBoat[1], &all,
                               water) > 0);
        UT_ASSERT(water[1] == 1.0f && water[0] >= 0.0f);
        /* On the river: the river's swell, as before. */
        UT_ASSERT(markedRiding(&m, kRiverBoat[0], kRiverBoat[1], &all,
                               water) > 0);
        UT_ASSERT(water[0] == 0.0f && water[1] == 0.0f);
        UT_ASSERT(markedRiding(&m, kRiverMine[0], kRiverMine[1], &all,
                               water) > 0);
        UT_ASSERT(water[0] == 0.0f && water[1] == 0.0f);
    }
    scene3dMeshFree(&m);
    free(om);
    return 0;
}
