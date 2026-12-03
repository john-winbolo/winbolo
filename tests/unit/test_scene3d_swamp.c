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
 * Where a swamp shows standing water (scene3d_swamp.c),
 * and the swamp bubbles the entity builder lays on it.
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
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_swamp.h"

/* ---- the CPU's sums against the shader's ----
 *
 * The shader cannot be run here, so the CPU's functions are held to values
 * taken from them at fixed points. Each mirrors lines of
 * src/gui/sdl3/scene3d/shaders/scene3d.frag.hlsl, which take their numbers
 * from the same header (scene3d_swamp_pool.h):
 *
 *   scene3dSwampNoise   hash21 and valueNoise, near the top of the file
 *   scene3dSwampPuddle  the built-in look's swamp in main() ("Swamp: wet
 *                       ground a tank drives over"), lie and pool
 *   scene3dSwampPool    ultraSwamp, lie, level and pool
 *   the miniature look's share of swamp: ultraGroundLook, warp to ta, and
 *                       ultraLayer
 *
 * A change to any of those lines that is not made here as well (or the other
 * way round) moves bubbles off the water; a change to the shared numbers
 * moves both together and shows here as new values to take. */

/* A swamp square with river to its north, grass to its west and a crater
 * to its south-east, the rest swamp, for the whole sum at fixed points. */
static const Scene3dGroundKind kPinKinds[3][3] = {
    {SCENE3D_GROUND_RIVER, SCENE3D_GROUND_RIVER, SCENE3D_GROUND_RIVER},
    {SCENE3D_GROUND_GRASS, SCENE3D_GROUND_SWAMP, SCENE3D_GROUND_SWAMP},
    {SCENE3D_GROUND_GRASS, SCENE3D_GROUND_SWAMP, SCENE3D_GROUND_CRATER},
};

typedef struct SwampPin {
    float x, z;
    float noise;     /* scene3dSwampNoise */
    float puddle;    /* scene3dSwampPuddle */
    float pool[3];   /* scene3dSwampPool at edge 0 and pixel 0, edge 1 and
                        pixel 0, edge 0.5 and pixel 0.01 */
    float water[2];  /* scene3dSwampWaterAt on kPinKinds, the point moved
                        onto square 40,60, built-in and miniature look */
} SwampPin;

static const SwampPin kPins[] = {
    {0.5000f, 0.5000f, 0.159214f, 0.000000f, {0.000000f, 0.000000f, 0.000000f}, {0.000000f, 0.000000f}},
    {56.3000f, 128.7000f, 0.566667f, 0.000000f, {1.000000f, 0.000000f, 0.999430f}, {0.000000f, 0.000000f}},
    {57.8100f, 126.1200f, 0.790417f, 0.000000f, {1.000000f, 1.000000f, 1.000000f}, {0.000000f, 1.000000f}},
    {100.2500f, 40.5000f, 0.498093f, 0.000000f, {0.000000f, 0.000000f, 0.000000f}, {0.000000f, 0.000000f}},
    {3.7500f, 250.1250f, 0.481347f, 0.000000f, {1.000000f, 0.829272f, 1.000000f}, {0.552647f, 1.000000f}},
    {130.9000f, 12.4000f, 0.378279f, 0.000000f, {0.391031f, 0.000000f, 0.000000f}, {0.000000f, 0.000000f}},
    {200.5000f, 200.5000f, 0.559308f, 0.000000f, {0.362433f, 0.000000f, 0.000000f}, {0.000000f, 0.000000f}},
    {11.6410f, 0.0700f, 0.818939f, 0.333065f, {0.000000f, 0.000000f, 0.000000f}, {0.000000f, 1.000000f}},
    {14.0630f, 0.0700f, 0.757475f, 0.553547f, {0.000000f, 0.000000f, 0.000000f}, {0.000000f, 0.000000f}},
    {18.9070f, 0.0700f, 0.813900f, 0.268322f, {0.000000f, 0.000000f, 0.000000f}, {0.000000f, 1.000000f}},
    {19.4260f, 0.0700f, 0.601842f, 0.560877f, {0.000000f, 0.000000f, 0.000000f}, {0.000000f, 0.000000f}},
    {0.7420f, 0.0700f, 0.339876f, 0.000000f, {1.000000f, 0.000000f, 0.692476f}, {0.000000f, 1.000000f}},
    {0.9150f, 0.0700f, 0.398349f, 0.000000f, {1.000000f, 0.000000f, 0.582521f}, {0.000000f, 1.000000f}},
    {4.5480f, 0.0700f, 0.315230f, 1.000000f, {1.000000f, 0.000000f, 0.239377f}, {0.026503f, 0.000000f}},
};

int run_scene3d_swamp_pool_values(void) {
    static const float kAt[][2] = {
        {0.5f, 0.5f},      {56.3f, 128.7f},
        {57.81f, 126.12f}, {100.25f, 40.5f},   {3.75f, 250.125f},
        {130.9f, 12.4f},   {200.5f, 200.5f},   {11.641f, 0.07f},
        {14.063f, 0.07f},  {18.907f, 0.07f},   {19.426f, 0.07f},
        {0.742f, 0.07f},   {0.915f, 0.07f},    {4.548f, 0.07f},
    };
    Scene3dSwampLook look;
    int i, k, n = (int)(sizeof kAt / sizeof kAt[0]);
    memset(&look, 0, sizeof(look));
    for (i = 0; i < n; i++) {
        SwampPin got;
        float fx = kAt[i][0] - floorf(kAt[i][0]);
        float fz = kAt[i][1] - floorf(kAt[i][1]);
        got.x = kAt[i][0];
        got.z = kAt[i][1];
        got.noise = scene3dSwampNoise(got.x, got.z);
        got.puddle = scene3dSwampPuddle(got.x, got.z);
        got.pool[0] = scene3dSwampPool(got.x, got.z, 0.0f, 0.0f);
        got.pool[1] = scene3dSwampPool(got.x, got.z, 1.0f, 0.0f);
        got.pool[2] = scene3dSwampPool(got.x, got.z, 0.5f, 0.01f);
        for (k = 0; k < 2; k++) {
            look.miniature = k == 1;
            got.water[k] = scene3dSwampWaterAt(&look, kPinKinds, 40, 60,
                                               40.0f + fx, 60.0f + fz, 0.0f);
        }
        if (i >= (int)(sizeof kPins / sizeof kPins[0])) {
            printf("    {%.4ff, %.4ff, %.6ff, %.6ff, {%.6ff, %.6ff, %.6ff}, "
                   "{%.6ff, %.6ff}},\n",
                   got.x, got.z, got.noise, got.puddle, got.pool[0],
                   got.pool[1], got.pool[2], got.water[0], got.water[1]);
            continue;
        }
        {
            /* Within a little: compilers may fuse a multiply and an add, and
             * the edges of the pools are steep. */
            const SwampPin *want = &kPins[i];
            const float *a = &got.noise, *b = &want->noise;
            UT_ASSERT(want->x == got.x && want->z == got.z);
            for (k = 0; k < 7; k++) {
                UT_ASSERT_MSG(fabsf(a[k] - b[k]) < 2e-3f, "at %.3f,%.3f value "
                              "%d is %.6f, was %.6f", got.x, got.z, k, a[k],
                              b[k]);
            }
        }
    }
    UT_ASSERT_MSG((int)(sizeof kPins / sizeof kPins[0]) == n,
                  "%d points have no values to hold to",
                  n - (int)(sizeof kPins / sizeof kPins[0]));
    return 0;
}

/* ---- the bubbles on the water ---- */

/* Whether a placement is a swamp bubble or its ring: a bubble's stage, or a
 * gentle ring smaller than a shell's. */
static bool swampBubble(const Scene3dPlacement *p) {
    return p->kind == SCENE3D_MODEL_RIPPLE &&
           (p->param >= SCENE3D_RIPPLE_BUBBLE ||
            (p->param >= SCENE3D_RIPPLE_GENTLE && p->scale < 0.2f));
}

/* One build at `clock` with the player's tank at (tx, tz). */
static int swampBuild(Scene3dEntityState *es, const OverviewMap *om,
                      float clock, float tx, float tz, Scene3dPlacement *out,
                      int max) {
    static screenTanks tanks;
    int count;
    memset(&tanks, 0, sizeof(tanks));
    tanks.pos[0].mx = (BYTE)tx;
    tanks.pos[0].my = (BYTE)tz;
    tanks.pos[0].frame = TANK_SELF_0;
    tanks.pos[0].playerNum = 0;
    tanks.numTanksScreen = 1;
    scene3dEntitiesSetClockIn(es, clock);
    scene3dEntitiesAdvanceIn(es, 0.0f);
    count = scene3dEntitiesBuildIn(es, out, max, &tanks, NULL, NULL, om, NULL);
    return count > max ? max : count;
}

/* The kinds of the nine squares round (mx, my), as the builder reads them. */
static void swampKinds(const OverviewMap *om, int mx, int my,
                       Scene3dGroundKind kinds[3][3]) {
    int dx, dz;
    for (dz = -1; dz <= 1; dz++) {
        for (dx = -1; dx <= 1; dx++) {
            int x = mx + dx, y = my + dz;
            kinds[dz + 1][dx + 1] =
                x < 0 || y < 0 || x >= MAP_ARRAY_SIZE || y >= MAP_ARRAY_SIZE
                    ? SCENE3D_GROUND_UNSEEN
                    : scene3dGroundKindOfTile(om->tile[x][y]);
        }
    }
}

/* The widest ring that a bubble at (x, z) on swamp square (mx, my) has room
 * for, of those scene3dSwampFindWater looks for, and the fullest water it
 * has room on: full water or, but for a skin's mask, the fainter puddle. */
static bool swampRoom(const Scene3dSwampLook *sl,
                      const Scene3dGroundKind kinds[3][3], int mx, int my,
                      float x, float z, float *reach, float *water) {
    static const float kRing[4] = {SCENE3D_SWAMP_OPEN_REACH, 0.06f, 0.045f,
                                   SCENE3D_SWAMP_RING_LEAST};
    int t, r;
    bool mask = (sl->images & (1u << SCENE3D_SURFACE_SWAMP)) != 0;
    for (r = 0; r < 4; r++) {
        *reach = kRing[r];
        for (t = 0; t < (mask ? 1 : 2); t++) {
            *water = t == 0 ? SCENE3D_SWAMP_OPEN_WATER
                            : SCENE3D_SWAMP_FAINT_WATER;
            if (scene3dSwampWaterRound(sl, kinds, mx, my, x, z, *reach,
                                       *water)) {
                return true;
            }
        }
    }
    return false;
}

/* A marsh round the tank: a field of swamp with grass, river, forest, road,
 * craters and a building along and in it, and single squares of swamp in the
 * grass, all in sight; some of its squares carry a mine. */
static void swampMap(OverviewMap *om) {
    int x, y;
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            uint8_t tile = GRASS;
            if (x >= 90 && x < 112 && y >= 114 && y < 136) tile = SWAMP;
            if (y == 120 && x >= 90 && x < 100) tile = RIVER;
            if (x == 104 && y >= 128) tile = ROAD;
            if (x >= 108 && y >= 116 && y < 119) tile = FOREST;
            if ((x == 96 || x == 103) && (y == 126 || y == 131)) tile = CRATER;
            if (x == 99 && y == 133) tile = BUILDING;
            if ((x == 86 || x == 116) && (y % 4) == 0) tile = SWAMP;
            om->tile[x][y] = tile;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
            if (tile == SWAMP && (x * 7 + y * 3) % 11 == 0) {
                om->flags[x][y] |= OVERVIEW_F_MINE;
            }
        }
    }
}

int run_scene3d_swamp_bubbles(void) {
    static Scene3dPlacement out[256], again[256];
    static uint8_t half[64 * 64];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dEntityState *es = scene3dEntityStateCreate();
    Scene3dEntityState *other = scene3dEntityStateCreate();
    const float tx = 100.5f, tz = 125.5f;
    int look, j, i, x, y;

    UT_ASSERT(om != NULL && es != NULL && other != NULL);
    swampMap(om);
    /* A mask whose west half is water. */
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) half[y * 64 + x] = x < 32 ? 255 : 0;
    }
    /* 0 the built-in look, 1 the miniature look, 2 a skin's swamp image with
     * the half-water mask, 3 a swamp image and no mask, 4 the miniature look
     * with an image on grass but none on swamp. */
    for (look = 0; look < 5; look++) {
        Scene3dSwampLook sl;
        int bubbles = 0, moments = 0, places = 0;
        float lastX = -1.0f, lastZ = -1.0f;
        memset(&sl, 0, sizeof(sl));
        sl.miniature = look == 1 || look == 4;
        sl.images = look == 2 || look == 3 ? (1u << SCENE3D_SURFACE_SWAMP)
                    : look == 4            ? (1u << SCENE3D_SURFACE_GRASS)
                                           : 0u;
        sl.water = look == 2 ? half : NULL;
        sl.side = look == 2 ? 64 : 0;
        sl.repeat = 2.0f;
        for (i = 0; i < 2; i++) {
            Scene3dEntityState *s = i == 0 ? es : other;
            scene3dEntitiesResetIn(s);
            scene3dEntitiesSetWallClockIn(s, false);
            scene3dEntitiesSetQualityIn(s, i == 0 ? SCENE3D_QUALITY_HIGH
                                                  : SCENE3D_QUALITY_ULTRA);
            scene3dEntitiesSetStyleIn(s, sl.miniature ? SCENE3D_STYLE_MINIATURE
                                                      : 0u);
            scene3dEntitiesSetSwampIn(s, sl.images, sl.water, sl.side,
                                      sl.repeat);
        }
        for (j = 0; j < 3000; j++) {
            float clock = 1.5f + (float)j * 0.37f;
            int count = swampBuild(es, om, clock, tx, tz, out, 256);
            int count2 = swampBuild(other, om, clock, tx, tz, again, 256);
            int here = 0;
            /* High and ultra place the same, and so does another state. */
            UT_ASSERT(count == count2);
            for (i = 0; i < count; i++) {
                Scene3dGroundKind kinds[3][3];
                float reach, water;
                int mx, my, k;
                if (!swampBubble(&out[i])) continue;
                UT_ASSERT(swampBubble(&again[i]) &&
                          out[i].pos[0] == again[i].pos[0] &&
                          out[i].pos[2] == again[i].pos[2]);
                here++;
                bubbles++;
                mx = (int)floorf(out[i].pos[0]);
                my = (int)floorf(out[i].pos[2]);
                UT_ASSERT_MSG(om->tile[mx][my] == SWAMP, "look %d: bubble on "
                              "tile %d at %d,%d", look, om->tile[mx][my], mx, my);
                UT_ASSERT_MSG((om->flags[mx][my] & OVERVIEW_F_MINE) == 0,
                              "look %d: bubble on a mined square", look);
                swampKinds(om, mx, my, kinds);
                UT_ASSERT_MSG(swampRoom(&sl, kinds, mx, my, out[i].pos[0],
                                        out[i].pos[2], &reach, &water),
                              "look %d: bubble at %.3f,%.3f not on open water",
                              look, out[i].pos[0], out[i].pos[2]);
                /* Its ring no wider than the water has room for. */
                UT_ASSERT_MSG(out[i].param >= SCENE3D_RIPPLE_BUBBLE ||
                              out[i].scale <= 0.12f * reach /
                                                  SCENE3D_SWAMP_OPEN_REACH +
                                              1e-4f,
                              "look %d: ring %.3f on room for %.3f", look,
                              out[i].scale, reach);
                /* Looked at again a finer way: water all round, out to the
                 * ring's reach, in sixteen ways and at three sizes of pixel. */
                for (k = 0; k < 16 * 3; k++) {
                    float a = (float)(k % 16) * 0.39269908f;
                    float px = out[i].pos[0] + reach * 0.9f * cosf(a);
                    float pz = out[i].pos[2] + reach * 0.9f * sinf(a);
                    float pixel = (float)(k / 16) * 0.015f;
                    float w = scene3dSwampWaterAt(&sl, kinds, mx, my, px, pz,
                                                  pixel);
                    UT_ASSERT_MSG(w >= water - 0.1f, "look %d: %.2f water %.3f "
                                  "from the bubble at %.3f,%.3f", look, w,
                                  reach * 0.9f, out[i].pos[0], out[i].pos[2]);
                }
                if (look == 2) {
                    /* Only on the mask's water: the west half of each copy
                     * of the swamp image, two squares across. */
                    float u = out[i].pos[0] / 2.0f;
                    u -= floorf(u);
                    UT_ASSERT_MSG(u < 0.5f, "look 2: bubble at %.3f off the "
                                  "mask's water", out[i].pos[0]);
                }
                if (out[i].pos[0] != lastX || out[i].pos[2] != lastZ) places++;
                lastX = out[i].pos[0];
                lastZ = out[i].pos[2];
            }
            UT_ASSERT_MSG(here <= 3, "look %d: %d bubbles at once", look, here);
            moments += here > 0;
        }
        printf("  look %d: bubbles in %d of 3000 moments, %d placements\n", look,
               moments, places);
        if (look == 3) {
            UT_ASSERT_MSG(bubbles == 0, "a swamp image with no mask: %d "
                          "bubbles", bubbles);
        } else {
            UT_ASSERT_MSG(moments > 30, "look %d: bubbles in only %d moments",
                          look, moments);
        }
    }

    /* The pools as drawn: in the miniature look a swamp's pools cover a good
     * part of the inside of a marsh and none of its squares is all water or
     * all mud; the built-in look's puddles are few. */
    {
        Scene3dSwampLook sl;
        Scene3dGroundKind kinds[3][3];
        int lookAt, n = 0, wet[2] = {0, 0};
        memset(&sl, 0, sizeof(sl));
        swampKinds(om, 101, 125, kinds);
        for (lookAt = 0; lookAt < 2; lookAt++) {
            sl.miniature = lookAt == 1;
            for (y = 0; y < 40; y++) {
                for (x = 0; x < 40; x++) {
                    float px = 101.0f + ((float)x + 0.5f) / 40.0f;
                    float pz = 125.0f + ((float)y + 0.5f) / 40.0f;
                    if (scene3dSwampWaterAt(&sl, kinds, 101, 125, px, pz,
                                            0.0f) > 0.5f) {
                        wet[lookAt]++;
                    }
                    n += lookAt == 0;
                }
            }
        }
        printf("  square 101,125: built-in %d%% water, miniature %d%%\n",
               wet[0] * 100 / n, wet[1] * 100 / n);
    }
    free(om);
    scene3dEntityStateDestroy(es);
    scene3dEntityStateDestroy(other);
    return 0;
}

/* ---- how often bubbles come up ---- */

/* Bubbles that come up round the tank on the marsh over the whole of the
 * effects clock's round (it goes back every 4000 s, and the bubbles with
 * it), a quarter of a second at a time, in the built-in look, the miniature
 * look and a skin's swamp image with the half-water mask: each counted once,
 * as it first shows. */
static void swampRates(long counted[3]) {
    static Scene3dPlacement out[256];
    static uint8_t half[64 * 64];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dEntityState *es = scene3dEntityStateCreate();
    int look, x, y;
    swampMap(om);
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) half[y * 64 + x] = x < 32 ? 255 : 0;
    }
    for (look = 0; look < 3; look++) {
        float lastX[8], lastZ[8];
        int lastN = 0, step;
        counted[look] = 0;
        scene3dEntitiesResetIn(es);
        scene3dEntitiesSetWallClockIn(es, false);
        scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_ULTRA);
        scene3dEntitiesSetStyleIn(es, look == 1 ? SCENE3D_STYLE_MINIATURE : 0u);
        scene3dEntitiesSetSwampIn(es,
                                  look == 2 ? (1u << SCENE3D_SURFACE_SWAMP) : 0u,
                                  look == 2 ? half : NULL, look == 2 ? 64 : 0,
                                  2.0f);
        for (step = 0; step < 15992; step++) {
            float nowX[8], nowZ[8];
            int count = swampBuild(es, om, 1.0f + (float)step * 0.25f, 100.5f,
                                   125.5f, out, 256);
            int nowN = 0, i, j;
            for (i = 0; i < count; i++) {
                bool seen = false;
                if (!swampBubble(&out[i])) continue;
                if (nowN < 8) {
                    nowX[nowN] = out[i].pos[0];
                    nowZ[nowN] = out[i].pos[2];
                    nowN++;
                }
                if (out[i].param < SCENE3D_RIPPLE_BUBBLE) continue;
                for (j = 0; j < lastN; j++) {
                    if (lastX[j] == out[i].pos[0] && lastZ[j] == out[i].pos[2]) {
                        seen = true;
                    }
                }
                counted[look] += !seen;
            }
            memcpy(lastX, nowX, sizeof(nowX));
            memcpy(lastZ, nowZ, sizeof(nowZ));
            lastN = nowN;
        }
    }
    free(om);
    scene3dEntityStateDestroy(es);
}

/* How many bubbles come up on the marsh in a round of the clock, held to
 * within a tenth: every square with water bubbles now, and the odds
 * (AMB_BUBBLE_ODDS_*) keep them as few as when only a square's wider pools
 * did, over the maps in data/maps. This marsh is wider and wetter than most
 * of theirs, and had 1772, 6042 and 5809 then. */
int run_scene3d_swamp_bubble_rate(void) {
    static const long kWant[3] = {1199, 6013, 6028};
    long counted[3];
    int look;
    swampRates(counted);
    for (look = 0; look < 3; look++) {
        printf("  look %d: %ld bubbles in %.1f minutes, %.2f a minute\n", look,
               counted[look], 3998.0 / 60.0, (double)counted[look] * 60.0 / 3998.0);
        UT_ASSERT_MSG(counted[look] * 10 >= kWant[look] * 9 &&
                          counted[look] * 10 <= kWant[look] * 11,
                      "look %d: %ld bubbles, not about %ld", look,
                      counted[look], kWant[look]);
    }
    return 0;
}

/* Every swamp square on the marsh that shows water a bubble has room on,
 * in each look, gives a bubble a place (scene3dSwampFindWater) on that
 * water; a square that shows none gives none. Then over the whole of the
 * clock's round the builder brings bubbles up on most of them, smaller
 * rings among them. */
int run_scene3d_swamp_bubbles_any_square(void) {
    static Scene3dPlacement out[256];
    static uint8_t half[64 * 64];
    static bool bubbled[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    Scene3dEntityState *es = scene3dEntityStateCreate();
    int look, x, y;

    UT_ASSERT(om != NULL && es != NULL);
    swampMap(om);
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) half[y * 64 + x] = x < 32 ? 255 : 0;
    }
    /* As in scene3d_swamp_bubbles: 0 built-in, 1 miniature, 2 a swamp image
     * with the half-water mask, 3 the miniature look with an image on grass
     * but none on swamp. */
    for (look = 0; look < 4; look++) {
        Scene3dSwampLook sl;
        int squares = 0, able = 0, shown = 0, tight = 0, step, mx, my;
        memset(&sl, 0, sizeof(sl));
        sl.miniature = look == 1 || look == 3;
        sl.images = look == 2   ? (1u << SCENE3D_SURFACE_SWAMP)
                    : look == 3 ? (1u << SCENE3D_SURFACE_GRASS)
                                : 0u;
        sl.water = look == 2 ? half : NULL;
        sl.side = look == 2 ? 64 : 0;
        sl.repeat = 2.0f;
        memset(bubbled, 0, sizeof(bubbled));

        scene3dEntitiesResetIn(es);
        scene3dEntitiesSetWallClockIn(es, false);
        scene3dEntitiesSetQualityIn(es, SCENE3D_QUALITY_HIGH);
        scene3dEntitiesSetStyleIn(es, sl.miniature ? SCENE3D_STYLE_MINIATURE
                                                   : 0u);
        scene3dEntitiesSetSwampIn(es, sl.images, sl.water, sl.side, sl.repeat);
        for (step = 0; step < 3998; step++) {
            int count = swampBuild(es, om, 1.0f + (float)step, 100.5f, 125.5f,
                                   out, 256);
            int i;
            for (i = 0; i < count; i++) {
                if (!swampBubble(&out[i])) continue;
                bubbled[(int)floorf(out[i].pos[0])][(int)floorf(out[i].pos[2])] =
                    true;
                if (out[i].param < SCENE3D_RIPPLE_BUBBLE &&
                    out[i].scale < 0.12f * 0.06f / SCENE3D_SWAMP_OPEN_REACH *
                                       0.3f) {
                    tight++;
                }
            }
        }

        for (my = 0; my < MAP_ARRAY_SIZE; my++) {
            for (mx = 0; mx < MAP_ARRAY_SIZE; mx++) {
                Scene3dGroundKind kinds[3][3];
                float bx, bz, ring = SCENE3D_SWAMP_RING_LEAST, reach, water;
                float spots[8][2];
                bool room = false;
                int k, found;
                if (om->tile[mx][my] != SWAMP ||
                    (om->flags[mx][my] & OVERVIEW_F_MINE) != 0) {
                    continue;
                }
                squares++;
                swampKinds(om, mx, my, kinds);
                /* Looked over more finely than the view does, and at the
                 * view's own points. */
                for (k = 0; k < 64 * 64 && !room; k++) {
                    room = swampRoom(&sl, kinds, mx, my,
                                     (float)mx + ((float)(k % 64) + 0.5f) / 64.0f,
                                     (float)my + ((float)(k / 64) + 0.5f) / 64.0f,
                                     &reach, &water);
                }
                for (k = 0; k < SCENE3D_SWAMP_SCAN * SCENE3D_SWAMP_SCAN && !room;
                     k++) {
                    const float n = (float)SCENE3D_SWAMP_SCAN;
                    room = swampRoom(
                        &sl, kinds, mx, my,
                        (float)mx + 0.03f +
                            0.94f * ((float)(k % SCENE3D_SWAMP_SCAN) + 0.5f) / n,
                        (float)my + 0.03f +
                            0.94f * ((float)(k / SCENE3D_SWAMP_SCAN) + 0.5f) / n,
                        &reach, &water);
                }
                found = scene3dSwampFindWater(&sl, kinds, mx, my, spots, 8,
                                              &ring);
                UT_ASSERT_MSG((found > 0) == room, "look %d: square %d,%d "
                              "shows %sroom but %d places found", look, mx, my,
                              room ? "" : "no ", found);
                UT_ASSERT(ring >= SCENE3D_SWAMP_RING_LEAST - 1e-6f &&
                          ring <= SCENE3D_SWAMP_OPEN_REACH + 1e-6f);
                for (k = 0; k < found; k++) {
                    bx = spots[k][0];
                    bz = spots[k][1];
                    UT_ASSERT((int)floorf(bx) == mx && (int)floorf(bz) == my);
                    UT_ASSERT_MSG(swampRoom(&sl, kinds, mx, my, bx, bz, &reach,
                                            &water) &&
                                      reach >= ring - 1e-6f,
                                  "look %d: %d,%d place %.3f,%.3f has no room "
                                  "for its ring %.3f", look, mx, my, bx, bz,
                                  ring);
                }
                able += room;
                shown += room && bubbled[mx][my];
                UT_ASSERT_MSG(room || !bubbled[mx][my], "look %d: a bubble on "
                              "%d,%d, which shows no water", look, mx, my);
            }
        }
        printf("  look %d: %d of %d swamp squares have water, bubbles came up "
               "on %d of them, %d small rings\n", look, able, squares, shown,
               tight);
        UT_ASSERT_MSG(able > squares / 4, "look %d: water on only %d squares",
                      look, able);
        /* The nearest three are drawn, so not every square shows one in a
         * round of the clock; most do. */
        UT_ASSERT_MSG(shown * 10 >= able * 6, "look %d: bubbles on %d of %d",
                      look, shown, able);
    }
    free(om);
    scene3dEntityStateDestroy(es);
    return 0;
}
