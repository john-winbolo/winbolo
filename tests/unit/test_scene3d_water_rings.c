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
 * The rings an explosion sends out on the water in the 3D
 * view (scene3d_entities.c): a set of them at high and
 * ultra quality for one on the water or on land beside
 * it, a single ring at medium and low for one on the
 * water alone, none for one on land away from water, and
 * the most there are at once, where a busy fight loses its
 * fainter rings and never the first ring of a new
 * explosion.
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

#define RINGS_OUT 512
#define RINGS_ROW 60   /* the river runs west to east along this row */

static Scene3dPlacement gRingsOut[RINGS_OUT];

/* Grass, a river along RINGS_ROW and a block of deep sea, all in sight. */
static OverviewMap *ringsMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
        om->tile[x][RINGS_ROW] = RIVER_SOLID;
    }
    for (x = 150; x < 170; x++) {
        for (y = 150; y < 170; y++) om->tile[x][y] = DEEP_SEA_SOLID;
    }
    return om;
}

/* Builds once with `count` explosions listed, just gone off, at the
 * corners of the squares given (the game lists one at a square's corner),
 * then builds with nothing listed until `seconds` have gone by. Returns
 * how many placements the last build made. */
static int ringsAfter(const OverviewMap *om, const int (*at)[2], int count,
                      float seconds) {
    struct screenBulletsObj bang[64];
    screenBullets list = NULL;
    int i, made = 0;
    memset(bang, 0, sizeof(bang));
    for (i = 0; i < count && i < 64; i++) {
        bang[i].mx = (BYTE)at[i][0];
        bang[i].my = (BYTE)at[i][1];
        bang[i].frame = SHELL_EXPLOSION1;
        bang[i].next = i + 1 < count ? &bang[i + 1] : NULL;
    }
    if (count > 0) list = &bang[0];
    scene3dEntitiesAdvance(0.05f);
    made = scene3dEntitiesBuild(gRingsOut, RINGS_OUT, NULL, NULL, &list, om,
                                NULL);
    for (; seconds > 0.0f; seconds -= 0.05f) {
        scene3dEntitiesAdvance(0.05f);
        made = scene3dEntitiesBuild(gRingsOut, RINGS_OUT, NULL, NULL, NULL, om,
                                    NULL);
    }
    return made;
}

static int ringCount(int made) {
    int i, n = 0;
    for (i = 0; i < made; i++) {
        if (gRingsOut[i].kind == SCENE3D_MODEL_RIPPLE) n++;
    }
    return n;
}

/* The biggest ring drawn within a square of (x, z), or 0 for none. */
static float ringNear(int made, float x, float z) {
    float most = 0.0f;
    int i;
    for (i = 0; i < made; i++) {
        const Scene3dPlacement *p = &gRingsOut[i];
        if (p->kind == SCENE3D_MODEL_RIPPLE && fabsf(p->pos[0] - x) < 1.0f &&
            fabsf(p->pos[2] - z) < 1.0f && p->scale > most) {
            most = p->scale;
        }
    }
    return most;
}

/* Starts again at `quality` with the clock run on past anything left. */
static void ringsAgain(const OverviewMap *om, uint32_t quality) {
    scene3dEntitiesSetQuality(quality);
    scene3dEntitiesReset();
    ringsAfter(om, NULL, 0, 0.5f);
}

int run_scene3d_entities_water_rings(void) {
    static const int kRiver[1][2] = { { 40, RINGS_ROW } };
    static const int kSea[1][2] = { { 160, 160 } };
    static const int kBank[1][2] = { { 40, RINGS_ROW + 1 } };
    static const int kInland[1][2] = { { 40, RINGS_ROW + 20 } };
    int busy[40][2], made, i;
    float river, sea;
    OverviewMap *om = ringsMap();

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);

    /* On the river: a splash, and a second later three rings at high and
     * ultra, one at medium and at low. */
    ringsAgain(om, SCENE3D_QUALITY_HIGH);
    made = ringsAfter(om, kRiver, 1, 0.0f);
    UT_ASSERT(made == 1 && gRingsOut[0].kind == SCENE3D_MODEL_SPLASH);
    made = ringsAfter(om, NULL, 0, 1.0f);
    UT_ASSERT(ringCount(made) == 3);
    river = ringNear(made, 40.5f, RINGS_ROW + 0.5f);
    UT_ASSERT(river > 0.0f);

    ringsAgain(om, SCENE3D_QUALITY_ULTRA);
    made = ringsAfter(om, kRiver, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 3);

    ringsAgain(om, SCENE3D_QUALITY_MEDIUM);
    made = ringsAfter(om, kRiver, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 1);

    ringsAgain(om, SCENE3D_QUALITY_LOW);
    made = ringsAfter(om, kRiver, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 1);

    /* The open sea's rings are bigger than a river's at the same age. */
    ringsAgain(om, SCENE3D_QUALITY_HIGH);
    made = ringsAfter(om, kSea, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 3);
    sea = ringNear(made, 160.5f, 160.5f);
    UT_ASSERT(sea > river * 1.1f);

    /* On the bank beside the river: rings at high, none at medium. */
    ringsAgain(om, SCENE3D_QUALITY_HIGH);
    made = ringsAfter(om, kBank, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 3);
    ringsAgain(om, SCENE3D_QUALITY_MEDIUM);
    made = ringsAfter(om, kBank, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 0);

    /* On land away from water: none at any quality. */
    ringsAgain(om, SCENE3D_QUALITY_ULTRA);
    made = ringsAfter(om, kInland, 1, 1.0f);
    UT_ASSERT(ringCount(made) == 0);

    /* Forty at once along the river: every one gets its first ring, the
     * rest fill what is left, and there are never more than the most. */
    ringsAgain(om, SCENE3D_QUALITY_HIGH);
    for (i = 0; i < 40; i++) {
        busy[i][0] = 10 + 4 * i;
        busy[i][1] = RINGS_ROW;
    }
    made = ringsAfter(om, (const int (*)[2])busy, 40, 1.0f);
    UT_ASSERT(ringCount(made) == 48);
    for (i = 0; i < 40; i++) {
        UT_ASSERT(ringNear(made, (float)busy[i][0] + 0.5f,
                           RINGS_ROW + 0.5f) > 0.0f);
    }
    /* With every place in use by rings that still show, a new explosion's
     * first ring takes the oldest place; its fainter ones are not made. */
    made = ringsAfter(om, kSea, 1, 0.5f);
    UT_ASSERT(ringCount(made) == 48);
    UT_ASSERT(ringNear(made, 160.5f, 160.5f) > 0.0f);

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}
