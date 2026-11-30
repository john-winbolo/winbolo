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
 * What the 3D view's entity builder (scene3d_entities.c)
 * plays when it sees something arrive or change on the
 * ground: a builder landing from his parachute.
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

#define EVENTS_OUT 256

static int eventsCount(const Scene3dPlacement *out, int count, int kind) {
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (out[i].kind == kind) n++;
    }
    return n;
}

/* The canopy coming down among `count`, or NULL. */
static const Scene3dPlacement *eventsCanopy(const Scene3dPlacement *out,
                                            int count) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_DEBRIS &&
            out[i].param >= SCENE3D_CANOPY &&
            out[i].param < SCENE3D_CANOPY + SCENE3D_CANOPY_STAGES) {
            return &out[i];
        }
    }
    return NULL;
}

/* A map of grass, every square live and in sight. */
static OverviewMap *eventsMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    return om;
}

static int eventsBuild(Scene3dPlacement *out, screenLgm *lgms,
                       const OverviewMap *om, float dt) {
    scene3dEntitiesAdvance(dt);
    return scene3dEntitiesBuild(out, EVENTS_OUT, NULL, lgms, NULL, om, NULL);
}

/* The builder at square (mx, my) and its game pixel (px, py): under his
 * parachute, which the list gives half a square up and left, or on foot. */
static void eventsMan(struct screenLgmObj *man, bool chute, int mx, int my,
                      int px, int py) {
    memset(man, 0, sizeof(*man));
    man->mx = (BYTE)mx;
    man->my = (BYTE)my;
    man->wx = (BYTE)(px * 16);
    man->wy = (BYTE)(py * 16);
    if (chute) {
        /* Half a square up and left. */
        int wx = mx * 256 + px * 16 - 128, wy = my * 256 + py * 16 - 128;
        man->mx = (BYTE)(wx / 256);
        man->my = (BYTE)(wy / 256);
        man->wx = (BYTE)(wx % 256);
        man->wy = (BYTE)(wy % 256);
    }
    man->frame = chute ? LGM3 : LGM0;
}

/* A builder who lands from his parachute in sight comes down the last of
 * the way under it and then it falls in round him; one first seen on foot,
 * one landing out of sight and one landing after a pause in the builds
 * play nothing. */
int run_scene3d_entities_landing(void) {
    OverviewMap *om = eventsMap();
    static Scene3dPlacement out[EVENTS_OUT];
    struct screenLgmObj man;
    screenLgm lgms = &man;
    const Scene3dPlacement *c;
    int count, i, stage = -1;
    bool sawDrop = false, sawPuff = false;
    float lastY = 100.0f;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);

    /* Flying in, then on foot at the same place. */
    scene3dEntitiesReset();
    for (i = 0; i < 4; i++) {
        eventsMan(&man, true, 60, 60, 2 + i, 8);
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 1);
        UT_ASSERT(eventsCanopy(out, count) == NULL);
    }
    eventsMan(&man, false, 60, 60, 6, 8);
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        if (sawDrop &&
            eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 0) {
            break;
        }
        if (eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 1) {
            /* Coming down the last of the way, lower each build. */
            int k;
            for (k = 0; k < count; k++) {
                if (out[k].kind != SCENE3D_MODEL_BUILDER_CHUTE) continue;
                UT_ASSERT(out[k].pos[1] > 0.0f);
                UT_ASSERT(out[k].pos[1] < SCENE3D_CHUTE_HEIGHT + 1e-4f);
                UT_ASSERT(out[k].pos[1] < lastY);
                lastY = out[k].pos[1];
            }
            UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER) == 0);
            sawDrop = true;
        }
    }
    UT_ASSERT(sawDrop && i < 10);
    /* Then on foot, and the canopy falls in and lies flat. */
    for (i = 0; i < 30; i++) {
        if (i > 0) count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER) == 1);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 0);
        sawPuff = sawPuff || eventsCount(out, count, SCENE3D_MODEL_PUFF) > 0;
        c = eventsCanopy(out, count);
        if (c == NULL) break;
        UT_ASSERT((int)c->param - SCENE3D_CANOPY >= stage);
        stage = (int)c->param - SCENE3D_CANOPY;
        UT_ASSERT(fabsf(c->pos[0] - (60.0f + 6.5f / 16.0f)) < 0.05f);
    }
    UT_ASSERT(stage == SCENE3D_CANOPY_STAGES - 1);
    UT_ASSERT(sawPuff);
    /* Gone again by the end, the man still standing there. */
    UT_ASSERT(i < 30 && i * 0.05f <= 1.5f);

    /* First seen on foot: nothing. */
    scene3dEntitiesReset();
    eventsMan(&man, false, 60, 60, 6, 8);
    for (i = 0; i < 20; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCanopy(out, count) == NULL);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 0);
    }

    /* Landing on a square out of sight: nothing. */
    scene3dEntitiesReset();
    om->flags[60][60] = OVERVIEW_F_LIVE;
    eventsMan(&man, true, 60, 60, 4, 8);
    eventsBuild(out, &lgms, om, 0.05f);
    eventsMan(&man, false, 60, 60, 6, 8);
    for (i = 0; i < 20; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCanopy(out, count) == NULL);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 0);
    }
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* Landing across a pause in the builds: nothing. */
    scene3dEntitiesReset();
    eventsMan(&man, true, 60, 60, 4, 8);
    eventsBuild(out, &lgms, om, 0.05f);
    scene3dEntitiesNoteGap();
    eventsMan(&man, false, 60, 60, 6, 8);
    for (i = 0; i < 20; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCanopy(out, count) == NULL);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER_CHUTE) == 0);
    }

    /* With the effects off he is on foot at once. */
    scene3dEntitiesReset();
    scene3dEntitiesSetEffects(false);
    eventsMan(&man, true, 60, 60, 4, 8);
    eventsBuild(out, &lgms, om, 0.05f);
    eventsMan(&man, false, 60, 60, 6, 8);
    count = eventsBuild(out, &lgms, om, 0.05f);
    UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER) == 1);
    scene3dEntitiesSetEffects(true);

    scene3dEntitiesReset();
    free(om);
    return 0;
}
