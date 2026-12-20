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
 * ground: a builder landing from his parachute, a
 * pillbox losing armour, a builder laying a mine and a
 * tank picking up a dead pillbox, and trees growing.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette.h"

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

/* Builds with no lists for long enough that every square in sight has been
 * looked at often enough for a change to it to count. */
static void eventsSettle(Scene3dPlacement *out, const OverviewMap *om) {
    int i;
    for (i = 0; i < 8; i++) eventsBuild(out, NULL, om, 0.2f);
}

static int eventsChunks(const Scene3dPlacement *out, int count) {
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_DEBRIS &&
            out[i].param == SCENE3D_PILL_CHUNK) {
            n++;
        }
    }
    return n;
}

/* The pieces of a pillbox's wall that come down between armour `from` and
 * `to`, as the entity builder counts them. */
static int eventsPiecesLost(int from, int to) {
    int i, n = 0;
    for (i = 0; i < 8; i++) {
        float was = scene3dModelPillWallTop(i, (15.0f - (float)from) / 15.0f);
        float now = scene3dModelPillWallTop(i, (15.0f - (float)to) / 15.0f);
        if (was - now >= 0.04f) n++;
    }
    return n;
}

static uint8_t eventsPillTile(int armour) {
    return armour >= 15 ? PILL_EVIL_15 : (uint8_t)(PILL_EVIL_0 - armour);
}

/* A pillbox in sight that loses armour has the top of each piece of its
 * wall that comes down knocked off, tumbling off it outwards and down to
 * the ground; one out of sight, one just come into sight, one first seen
 * after a reset and one mended play nothing. */
int run_scene3d_entities_pill_knock(void) {
    OverviewMap *om = eventsMap();
    static Scene3dPlacement out[EVENTS_OUT];
    int count, i, most = 0, want;
    float firstY = -1.0f, lastY = 100.0f;
    bool outward = true;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    want = eventsPiecesLost(15, 12);
    UT_ASSERT(want >= 1 && want <= 3);

    scene3dEntitiesReset();
    om->tile[60][60] = eventsPillTile(15);
    om->generation++;
    eventsSettle(out, om);
    om->tile[60][60] = eventsPillTile(12);
    om->generation++;
    for (i = 0; i < 40; i++) {
        int k, n;
        count = eventsBuild(out, NULL, om, 0.05f);
        n = eventsChunks(out, count);
        if (n > most) most = n;
        if (i == 0) {
            UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_PUFF) > 0);
        }
        for (k = 0; k < count; k++) {
            float dx, dz;
            if (out[k].kind != SCENE3D_MODEL_DEBRIS ||
                out[k].param != SCENE3D_PILL_CHUNK) {
                continue;
            }
            dx = out[k].pos[0] - 60.5f;
            dz = out[k].pos[2] - 60.5f;
            /* Off the wall, never inside it, and facing away from the
               middle. */
            outward = outward && dx * dx + dz * dz > 0.2f * 0.2f &&
                      dx * sinf(out[k].heading) - dz * cosf(out[k].heading) >
                          0.0f;
            if (firstY < 0.0f) firstY = out[k].pos[1];
            lastY = out[k].pos[1];
        }
        if (i > 5 && n == 0) break;
    }
    UT_ASSERT_MSG(most == want, "%d pieces fell, %d wanted", most, want);
    UT_ASSERT(outward);
    /* From the top of the stump down to the ground and into it. */
    UT_ASSERT(firstY > 0.05f && lastY <= 0.0f);
    UT_ASSERT(i < 40);

    /* Out of sight: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = eventsPillTile(15);
    om->generation++;
    eventsSettle(out, om);
    om->flags[60][60] = OVERVIEW_F_LIVE;
    om->tile[60][60] = eventsPillTile(12);
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(eventsChunks(out, count) == 0);
    }
    /* Just come back into sight, damaged while out of it: nothing. */
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    om->tile[60][60] = eventsPillTile(9);
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(eventsChunks(out, count) == 0);
    }

    /* Changed straight after a reset, before it has been looked at long
     * enough: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = eventsPillTile(15);
    om->generation++;
    eventsBuild(out, NULL, om, 0.05f);
    om->tile[60][60] = eventsPillTile(12);
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(eventsChunks(out, count) == 0);
    }

    /* Mended: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = eventsPillTile(6);
    om->generation++;
    eventsSettle(out, om);
    om->tile[60][60] = eventsPillTile(12);
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(eventsChunks(out, count) == 0);
    }

    scene3dEntitiesReset();
    free(om);
    return 0;
}

static int eventsDebrisIn(const Scene3dPlacement *out, int count,
                          const uint8_t rgb[3]) {
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_DEBRIS &&
            out[i].param < SCENE3D_DEBRIS_STAGES &&
            memcmp(out[i].rgba, rgb, 3) == 0) {
            n++;
        }
    }
    return n;
}

static const Scene3dPlacement *eventsBuilder(const Scene3dPlacement *out,
                                             int count) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_BUILDER) return &out[i];
    }
    return NULL;
}

/* A builder standing on a square where a mine the map memory shows appears
 * digs it in, throwing up soil; a mine shown with no builder on it, one
 * under a builder out of sight and a builder first seen on a mine play
 * nothing. */
int run_scene3d_entities_mine_laid(void) {
    static const uint8_t kSoil[3] = { SCENE3D_PAL_FX_BITS_EARTH };
    OverviewMap *om = eventsMap();
    static Scene3dPlacement out[EVENTS_OUT];
    struct screenLgmObj man;
    screenLgm lgms = &man;
    const Scene3dPlacement *b;
    int count, i;
    bool dug = false, soil = false;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);

    /* Standing on the middle of (60, 60), then the mine. */
    scene3dEntitiesReset();
    eventsMan(&man, false, 60, 60, 7, 7);
    for (i = 0; i < 4; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsDebrisIn(out, count, kSoil) == 0);
    }
    om->flags[60][60] |= OVERVIEW_F_MINE;
    om->generation++;
    count = eventsBuild(out, &lgms, om, 0.05f);
    UT_ASSERT(eventsDebrisIn(out, count, kSoil) == 1);
    UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_PUFF) > 0);
    for (i = 0; i < 10; i++) {
        b = eventsBuilder(out, count);
        UT_ASSERT(b != NULL);
        dug = dug || b->param == SCENE3D_BUILDER_WORK_A ||
              b->param == SCENE3D_BUILDER_WORK_B;
        soil = soil || (i > 0 && eventsDebrisIn(out, count, kSoil) > 0);
        count = eventsBuild(out, &lgms, om, 0.05f);
    }
    UT_ASSERT(dug && soil);
    /* And it ends. */
    for (i = 0; i < 30; i++) count = eventsBuild(out, &lgms, om, 0.05f);
    b = eventsBuilder(out, count);
    UT_ASSERT(b != NULL && b->param == SCENE3D_BUILDER_STAND);
    UT_ASSERT(count == 1);

    /* First seen standing on a mine: nothing. */
    scene3dEntitiesReset();
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsDebrisIn(out, count, kSoil) == 0);
    }
    om->flags[60][60] &= (uint8_t)~OVERVIEW_F_MINE;

    /* A mine shown beside him, where he does not stand: nothing. */
    scene3dEntitiesReset();
    for (i = 0; i < 4; i++) eventsBuild(out, &lgms, om, 0.05f);
    om->flags[61][60] |= OVERVIEW_F_MINE;
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsDebrisIn(out, count, kSoil) == 0);
    }
    om->flags[61][60] &= (uint8_t)~OVERVIEW_F_MINE;

    /* Under him out of sight: nothing. */
    scene3dEntitiesReset();
    om->flags[60][60] = OVERVIEW_F_LIVE;
    for (i = 0; i < 4; i++) eventsBuild(out, &lgms, om, 0.05f);
    om->flags[60][60] |= OVERVIEW_F_MINE;
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsDebrisIn(out, count, kSoil) == 0);
    }
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* One build with one tank listed, its middle at (x, z). */
static int eventsBuildTank(Scene3dPlacement *out, screenTanks *tanks,
                           const OverviewMap *om, float x, float z,
                           float dt) {
    int wx = (int)(x * 256.0f) - 128, wz = (int)(z * 256.0f) - 128;
    memset(tanks, 0, sizeof(*tanks));
    tanks->numTanksScreen = 1;
    tanks->pos[0].mx = (BYTE)(wx / 256);
    tanks->pos[0].my = (BYTE)(wz / 256);
    tanks->pos[0].wx = (BYTE)(wx % 256);
    tanks->pos[0].wy = (BYTE)(wz % 256);
    tanks->pos[0].frame = TANK_SELF_0;
    tanks->pos[0].playerNum = 0;
    scene3dEntitiesAdvance(dt);
    return scene3dEntitiesBuild(out, EVENTS_OUT, tanks, NULL, NULL, om, NULL);
}

static int eventsPills(const Scene3dPlacement *out, int count) {
    int i, n = 0;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_PILL &&
            (out[i].flags & SCENE3D_ENT_EFFECT)) {
            n++;
        }
    }
    return n;
}

/* A dead pillbox in sight that goes from its square with a tank on it goes
 * into the tank: drawn dead, shrinking towards the tank's middle and sinking;
 * one with no tank by it, a live one, one out of sight and one gone just
 * after a reset play nothing. */
int run_scene3d_entities_pill_pickup(void) {
    OverviewMap *om = eventsMap();
    static Scene3dPlacement out[EVENTS_OUT];
    static screenTanks tanks;
    int count, i, k, seen = 0;
    float lastScale = 2.0f, lastAway = 100.0f;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);

    scene3dEntitiesReset();
    om->tile[60][60] = PILL_EVIL_0;
    om->generation++;
    for (i = 0; i < 8; i++) eventsBuildTank(out, &tanks, om, 60.5f, 62.5f, 0.2f);
    om->tile[60][60] = GRASS;
    om->generation++;
    for (i = 0; i < 20; i++) {
        count = eventsBuildTank(out, &tanks, om, 60.5f, 60.4f, 0.05f);
        if (i == 0) {
            UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_PUFF) > 0);
        }
        for (k = 0; k < count; k++) {
            float dx, dz, away;
            if (out[k].kind != SCENE3D_MODEL_PILL ||
                !(out[k].flags & SCENE3D_ENT_EFFECT)) {
                continue;
            }
            UT_ASSERT(out[k].param == 15);
            dx = out[k].pos[0] - 60.5f;
            dz = out[k].pos[2] - 60.4f;
            away = sqrtf(dx * dx + dz * dz);
            UT_ASSERT(away <= lastAway + 0.005f);
            UT_ASSERT(out[k].scale <= lastScale + 1e-4f);
            UT_ASSERT(out[k].pos[1] <= 0.0f);
            lastAway = away;
            lastScale = out[k].scale;
            seen++;
        }
    }
    UT_ASSERT(seen >= 8 && seen <= 11);
    UT_ASSERT(lastScale < 0.3f && lastAway < 0.02f);

    /* No tank near it: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = PILL_EVIL_0;
    om->generation++;
    for (i = 0; i < 8; i++) eventsBuildTank(out, &tanks, om, 60.5f, 64.5f, 0.2f);
    om->tile[60][60] = GRASS;
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuildTank(out, &tanks, om, 60.5f, 64.5f, 0.05f);
        UT_ASSERT(eventsPills(out, count) == 0);
    }

    /* A live pillbox gone from under a tank: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = PILL_EVIL_0 - 4;
    om->generation++;
    for (i = 0; i < 8; i++) eventsBuildTank(out, &tanks, om, 60.5f, 61.4f, 0.2f);
    om->tile[60][60] = GRASS;
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuildTank(out, &tanks, om, 60.5f, 60.5f, 0.05f);
        UT_ASSERT(eventsPills(out, count) == 0);
    }

    /* Out of sight: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = PILL_EVIL_0;
    om->flags[60][60] = OVERVIEW_F_LIVE;
    om->generation++;
    for (i = 0; i < 8; i++) eventsBuildTank(out, &tanks, om, 60.5f, 61.4f, 0.2f);
    om->tile[60][60] = GRASS;
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuildTank(out, &tanks, om, 60.5f, 60.5f, 0.05f);
        UT_ASSERT(eventsPills(out, count) == 0);
    }
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* Gone straight after a reset: nothing. */
    scene3dEntitiesReset();
    om->tile[60][60] = PILL_EVIL_0;
    om->generation++;
    eventsBuildTank(out, &tanks, om, 60.5f, 61.4f, 0.05f);
    om->tile[60][60] = GRASS;
    om->generation++;
    for (i = 0; i < 10; i++) {
        count = eventsBuildTank(out, &tanks, om, 60.5f, 60.5f, 0.05f);
        UT_ASSERT(eventsPills(out, count) == 0);
    }

    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* The colour of the first pillbox being picked up among `count`, into
 * rgba; false when there is none. */
static bool eventsPickupColour(const Scene3dPlacement *out, int count,
                               uint8_t rgba[4]) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_PILL &&
            (out[i].flags & SCENE3D_ENT_EFFECT)) {
            memcpy(rgba, out[i].rgba, 4);
            return true;
        }
    }
    return false;
}

/* Hands the ground's record the host's colour for square (60, 60), or no
 * colour for it when rgba is NULL; (90, 90) always has one, so the host is
 * one that gives colours. */
static void eventsHostColours(Scene3dGroundSeen *seen, const uint8_t *rgba) {
    static const uint8_t kOther[4] = { SCENE3D_PAL_BRICK, 255 };
    static uint8_t dirty[SCENE3D_CHUNK_COUNT];
    Scene3dGroundItemColour items[2];
    int n = 0;
    items[n].mx = 90;
    items[n].my = 90;
    memcpy(items[n].rgba, kOther, 4);
    n++;
    if (rgba != NULL) {
        items[n].mx = 60;
        items[n].my = 60;
        memcpy(items[n].rgba, rgba, 4);
        n++;
    }
    scene3dGroundSeenSetItemColours(seen, items, n, dirty);
}

/* Drives a tank over the dead pillbox `tile` on (60, 60), coloured by the
 * host with `host` (NULL for none), the host dropping its square as the
 * pillbox goes when `drop` is set, and gives the colour the pillbox being
 * picked up is drawn in. */
static bool eventsPickupIn(Scene3dGroundSeen *seen, OverviewMap *om,
                           Scene3dPlacement *out, screenTanks *tanks,
                           uint8_t tile, const uint8_t *host, bool drop,
                           uint8_t rgba[4]) {
    int i, count;
    bool found = false;
    scene3dEntitiesReset();
    eventsHostColours(seen, host);
    om->tile[60][60] = tile;
    om->generation++;
    for (i = 0; i < 8; i++) eventsBuildTank(out, tanks, om, 60.5f, 62.5f, 0.2f);
    if (drop) eventsHostColours(seen, NULL);
    om->tile[60][60] = GRASS;
    om->generation++;
    for (i = 0; i < 4 && !found; i++) {
        count = eventsBuildTank(out, tanks, om, 60.5f, 60.4f, 0.05f);
        found = eventsPickupColour(out, count, rgba);
    }
    return found;
}

/* A pillbox picked up is drawn in the colour it stood in: the host's for its
 * square, even when the host drops the square as the pillbox goes, and its
 * tile's own, friend or enemy, where the host gives its square none or the
 * host gives no colours at all. */
int run_scene3d_entities_pill_pickup_colour(void) {
    static const uint8_t kTeam[4] = { SCENE3D_PAL_DOOR_BLUE, 255 };
    static const uint8_t kNobody[4] = { SCENE3D_PAL_PLAIN_PETAL_YELLOW, 255 };
    OverviewMap *om = eventsMap();
    Scene3dGroundSeen *seen = calloc(1, sizeof(*seen));
    static Scene3dPlacement out[EVENTS_OUT];
    static screenTanks tanks;
    uint8_t rgba[4], own[4];

    UT_ASSERT(om != NULL && seen != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntityStateSetGround(NULL, seen);

    /* A team's pillbox, its square dropped by the host as it goes, as the
       Log Viewer does: the team's colour, not the tile's red. */
    UT_ASSERT(eventsPickupIn(seen, om, out, &tanks, PILL_EVIL_0, kTeam, true,
                             rgba));
    UT_ASSERT(memcmp(rgba, kTeam, 4) == 0);

    /* The same with the host still listing the square. */
    UT_ASSERT(eventsPickupIn(seen, om, out, &tanks, PILL_EVIL_0, kTeam, false,
                             rgba));
    UT_ASSERT(memcmp(rgba, kTeam, 4) == 0);

    /* A pillbox nobody holds, in the host's colour for nobody. */
    UT_ASSERT(eventsPickupIn(seen, om, out, &tanks, PILL_EVIL_0, kNobody, true,
                             rgba));
    UT_ASSERT(memcmp(rgba, kNobody, 4) == 0);

    /* No host colour for its square: the tile's own, green for one of ours
       and red for anyone else's. */
    UT_ASSERT(eventsPickupIn(seen, om, out, &tanks, PILL_GOOD_0, NULL, false,
                             rgba));
    UT_ASSERT(scene3dGroundPillColour(PILL_GOOD_0, own));
    UT_ASSERT(memcmp(rgba, own, 4) == 0);
    UT_ASSERT(eventsPickupIn(seen, om, out, &tanks, PILL_EVIL_0, NULL, false,
                             rgba));
    UT_ASSERT(scene3dGroundPillColour(PILL_EVIL_0, own));
    UT_ASSERT(memcmp(rgba, own, 4) == 0);

    /* A host that gives no colours at all, as the game: the tile's own. */
    scene3dEntitiesReset();
    {
        static uint8_t dirty[SCENE3D_CHUNK_COUNT];
        int i, count;
        bool found = false;
        scene3dGroundSeenSetItemColours(seen, NULL, 0, dirty);
        om->tile[60][60] = PILL_GOOD_0;
        om->generation++;
        for (i = 0; i < 8; i++) {
            eventsBuildTank(out, &tanks, om, 60.5f, 62.5f, 0.2f);
        }
        om->tile[60][60] = GRASS;
        om->generation++;
        for (i = 0; i < 4 && !found; i++) {
            count = eventsBuildTank(out, &tanks, om, 60.5f, 60.4f, 0.05f);
            found = eventsPickupColour(out, count, rgba);
        }
        UT_ASSERT(found);
        UT_ASSERT(scene3dGroundPillColour(PILL_GOOD_0, own));
        UT_ASSERT(memcmp(rgba, own, 4) == 0);
    }

    scene3dEntityStateSetGround(NULL, NULL);
    scene3dEntitiesReset();
    free(seen);
    free(om);
    return 0;
}

/* A square in sight that becomes forest has its trees grown up out of the
 * ground over a second, from small to whole; one that was forest when first
 * seen, one out of sight and one that becomes forest just after a reset grow
 * nothing. */
int run_scene3d_entities_trees_grow(void) {
    OverviewMap *om = eventsMap();
    static Scene3dPlacement out[EVENTS_OUT];
    float grow[SCENE3D_GROWING_MAX][4], last = 0.0f;
    int i, n, seen = 0;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);

    scene3dEntitiesReset();
    eventsSettle(out, om);
    UT_ASSERT(scene3dEntitiesGrowingIn(NULL, grow, SCENE3D_GROWING_MAX) == 0);
    om->tile[60][61] = FOREST;
    om->generation++;
    for (i = 0; i < 30; i++) {
        eventsBuild(out, NULL, om, 0.05f);
        n = scene3dEntitiesGrowingIn(NULL, grow, SCENE3D_GROWING_MAX);
        if (n == 0) break;
        UT_ASSERT(n == 1);
        UT_ASSERT(grow[0][0] == 60.0f && grow[0][1] == 61.0f);
        UT_ASSERT(grow[0][2] > last && grow[0][2] <= 1.0f);
        if (seen == 0) UT_ASSERT(grow[0][2] < 0.3f);
        last = grow[0][2];
        seen++;
    }
    UT_ASSERT(seen >= 17 && seen <= 21);
    UT_ASSERT(last > 0.95f);
    /* Asking for fewer gives fewer. */
    UT_ASSERT(scene3dEntitiesGrowingIn(NULL, grow, 0) == 0);

    /* Forest already when first seen: nothing. */
    scene3dEntitiesReset();
    for (i = 0; i < 20; i++) {
        eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(scene3dEntitiesGrowingIn(NULL, grow,
                                           SCENE3D_GROWING_MAX) == 0);
    }
    om->tile[60][61] = GRASS;

    /* Out of sight: nothing. */
    scene3dEntitiesReset();
    om->flags[60][61] = OVERVIEW_F_LIVE;
    eventsSettle(out, om);
    om->tile[60][61] = FOREST;
    om->generation++;
    for (i = 0; i < 10; i++) {
        eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(scene3dEntitiesGrowingIn(NULL, grow,
                                           SCENE3D_GROWING_MAX) == 0);
    }
    om->flags[60][61] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    om->tile[60][61] = GRASS;

    /* Just after a reset: nothing. */
    scene3dEntitiesReset();
    eventsBuild(out, NULL, om, 0.05f);
    om->tile[60][61] = FOREST;
    om->generation++;
    for (i = 0; i < 10; i++) {
        eventsBuild(out, NULL, om, 0.05f);
        UT_ASSERT(scene3dEntitiesGrowingIn(NULL, grow,
                                           SCENE3D_GROWING_MAX) == 0);
    }

    scene3dEntitiesReset();
    free(om);
    return 0;
}

/* The empty craft rising away among `count`, or NULL. */
static const Scene3dPlacement *eventsLander(const Scene3dPlacement *out,
                                            int count) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_BUILDER_CHUTE &&
            out[i].param >= SCENE3D_LANDER &&
            out[i].param < SCENE3D_LANDER + SCENE3D_LANDER_FADES) {
            return &out[i];
        }
    }
    return NULL;
}

/* The builder in the air among `count` (the chute model's param 0), or
 * NULL. */
static const Scene3dPlacement *eventsRider(const Scene3dPlacement *out,
                                           int count) {
    int i;
    for (i = 0; i < count; i++) {
        if (out[i].kind == SCENE3D_MODEL_BUILDER_CHUTE && out[i].param == 0) {
            return &out[i];
        }
    }
    return NULL;
}

/* BuilderLanding in a skin's [Scene3d] picks the landing; with Hover a
 * builder flies in level on his craft, rides it down to the ground in about
 * half a second, and the craft, empty, waits over him a moment and rises
 * away, fading, within about a second, with dust and a ring round his feet
 * and no parachute anywhere. */
int run_scene3d_entities_hover_landing(void) {
    static const char kHover[] = "[Scene3d]\nBuilderLanding=hover\n";
    static const char kCanopy[] = "[Scene3d]\nBuilderLanding=Canopy\n";
    static const char kOther[] = "[Scene3d]\nBuilderLanding=Rocket\n";
    OverviewMap *om = eventsMap();
    static Scene3dPlacement out[EVENTS_OUT];
    static Scene3dModelKey keys[SCENE3D_EFFECT_MODELS_MAX];
    struct screenLgmObj man;
    screenLgm lgms = &man;
    SkinScene3d skin;
    Scene3dLook look;
    Scene3dMesh solid, faded;
    const Scene3dPlacement *c;
    int count, i, k, frames, fade = -1, keyCount;
    bool sawPuff = false, sawRing = false, sawWait = false, lander = false;
    bool canopy = false;
    float lastY = 100.0f, landed = 0.0f;

    UT_ASSERT(om != NULL);

    /* The key, without regard to case; anything else is the parachute. */
    skinScene3dParseIni(kHover, sizeof kHover - 1, &skin);
    UT_ASSERT(skin.builderLanding == SKIN_LANDING_HOVER);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.landing == SCENE3D_LANDING_HOVER);
    skinScene3dParseIni(kCanopy, sizeof kCanopy - 1, &skin);
    UT_ASSERT(skin.builderLanding == SKIN_LANDING_CANOPY);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.landing == SCENE3D_LANDING_CANOPY);
    skinScene3dParseIni(kOther, sizeof kOther - 1, &skin);
    UT_ASSERT(skin.builderLanding == SKIN_CHOICE_NONE);
    scene3dLookFromSkin(&look, &skin);
    UT_ASSERT(look.landing == SCENE3D_LANDING_CANOPY);
    scene3dLookBuiltIn(&look);
    UT_ASSERT(look.landing == SCENE3D_LANDING_CANOPY);
    UT_ASSERT(scene3dLookIsBuiltIn(&look));

    /* The craft's fades: solid, then thinner each step, never gone. */
    UT_ASSERT(scene3dModelLanderAlpha(0) == 255);
    for (k = 1; k < SCENE3D_LANDER_FADES; k++) {
        UT_ASSERT(scene3dModelLanderAlpha(k) < scene3dModelLanderAlpha(k - 1));
        UT_ASSERT(scene3dModelLanderAlpha(k) > 0);
    }
    scene3dMeshInit(&solid);
    scene3dMeshInit(&faded);
    UT_ASSERT(scene3dModelBuild(&solid, SCENE3D_MODEL_BUILDER_CHUTE, 0,
                                kScene3dColourPlain));
    UT_ASSERT(scene3dModelBuild(&faded, SCENE3D_MODEL_BUILDER_CHUTE,
                                SCENE3D_LANDER + 3, kScene3dColourPlain));
    UT_ASSERT(solid.vertCount == faded.vertCount && solid.vertCount > 0);
    for (i = 0; i < (int)solid.vertCount; i++) {
        unsigned want = ((unsigned)solid.verts[i].rgba[3] *
                             (unsigned)scene3dModelLanderAlpha(3) + 127u) /
                        255u;
        UT_ASSERT(faded.verts[i].rgba[3] == want);
    }
    scene3dMeshFree(&solid);
    scene3dMeshFree(&faded);

    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesSetLanding(SCENE3D_LANDING_HOVER);
    scene3dEntitiesReset();

    /* Built ahead: the craft's fades, not the parachute's canopy. */
    keyCount = scene3dEntitiesEffectModelsIn(NULL, SCENE3D_QUALITY_DEFAULT,
                                             keys, SCENE3D_EFFECT_MODELS_MAX);
    for (i = 0; i < keyCount && i < SCENE3D_EFFECT_MODELS_MAX; i++) {
        if (keys[i].kind == SCENE3D_MODEL_BUILDER_CHUTE &&
            keys[i].param >= SCENE3D_LANDER) {
            lander = true;
        }
        if (keys[i].kind == SCENE3D_MODEL_DEBRIS &&
            keys[i].param >= SCENE3D_CANOPY &&
            keys[i].param < SCENE3D_CANOPY + SCENE3D_CANOPY_STAGES) {
            canopy = true;
        }
    }
    UT_ASSERT(lander && !canopy);

    /* Flying in: level but for a gentle bob and tip. */
    for (i = 0; i < 12; i++) {
        eventsMan(&man, true, 60, 60, 2 + i / 3, 8);
        count = eventsBuild(out, &lgms, om, 0.05f);
        c = eventsRider(out, count);
        UT_ASSERT(c != NULL);
        UT_ASSERT(fabsf(c->pos[1] - SCENE3D_CHUTE_HEIGHT) < 0.031f);
        UT_ASSERT(fabsf(c->roll) <= 0.051f && fabsf(c->pitch) <= 0.036f);
        UT_ASSERT(eventsLander(out, count) == NULL);
    }

    /* Landed: he rides it down, lower each build, level. */
    eventsMan(&man, false, 60, 60, 6, 8);
    for (frames = 0; frames < 40; frames++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCanopy(out, count) == NULL);
        c = eventsRider(out, count);
        if (c == NULL) break;
        UT_ASSERT(c->pos[1] > 0.0f && c->pos[1] < lastY);
        UT_ASSERT(c->roll == 0.0f && c->pitch == 0.0f);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER) == 0);
        lastY = c->pos[1];
    }
    /* The ride down takes FX_HOVER_DROP, 0.45 seconds. */
    UT_ASSERT(frames * 0.05f >= 0.40f - 1e-4f && frames * 0.05f <= 0.55f);

    /* Then he stands on the ground and the empty craft waits over him, then
       rises away, fading, and is gone. */
    for (i = 0; i < 40; i++) {
        if (i > 0) count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsCount(out, count, SCENE3D_MODEL_BUILDER) == 1);
        UT_ASSERT(eventsRider(out, count) == NULL);
        UT_ASSERT(eventsCanopy(out, count) == NULL);
        sawPuff = sawPuff || eventsCount(out, count, SCENE3D_MODEL_PUFF) > 0;
        sawRing = sawRing || eventsCount(out, count, SCENE3D_MODEL_RIPPLE) > 0;
        c = eventsLander(out, count);
        if (c == NULL) break;
        UT_ASSERT(c->flags & SCENE3D_ENT_EFFECT);
        UT_ASSERT((int)c->param - SCENE3D_LANDER >= fade);
        if (i == 0) {
            landed = c->pos[1];
            UT_ASSERT(fabsf(landed) < 0.01f);
        }
        if ((int)c->param == SCENE3D_LANDER && c->pos[1] == landed) {
            sawWait = true;
        }
        UT_ASSERT(c->pos[1] >= landed);
        UT_ASSERT(fabsf(c->pos[0] - (60.0f + 6.5f / 16.0f)) < 0.05f);
        fade = (int)c->param - SCENE3D_LANDER;
        lastY = c->pos[1];
    }
    UT_ASSERT(sawWait && sawPuff && sawRing);
    UT_ASSERT(fade == SCENE3D_LANDER_FADES - 1);
    UT_ASSERT(lastY > landed + 0.5f);
    /* Gone within FX_LANDER_LIFE, 1.15 seconds. */
    UT_ASSERT(i * 0.05f >= 1.0f && i * 0.05f <= 1.25f);

    /* Out of sight: nothing but the man. */
    scene3dEntitiesReset();
    om->flags[60][60] = OVERVIEW_F_LIVE;
    eventsMan(&man, true, 60, 60, 4, 8);
    eventsBuild(out, &lgms, om, 0.05f);
    eventsMan(&man, false, 60, 60, 6, 8);
    for (i = 0; i < 30; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsLander(out, count) == NULL);
        UT_ASSERT(eventsRider(out, count) == NULL);
    }
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* Kept across a reset, and back to the parachute when told; anything
       else is the parachute. */
    scene3dEntitiesReset();
    eventsMan(&man, true, 60, 60, 4, 8);
    eventsBuild(out, &lgms, om, 0.05f);
    eventsMan(&man, false, 60, 60, 6, 8);
    for (i = 0; i < 12; i++) eventsBuild(out, &lgms, om, 0.05f);
    count = eventsBuild(out, &lgms, om, 0.05f);
    UT_ASSERT(eventsLander(out, count) != NULL);
    scene3dEntitiesSetLanding(99);
    scene3dEntitiesReset();
    eventsMan(&man, true, 60, 60, 4, 8);
    eventsBuild(out, &lgms, om, 0.05f);
    eventsMan(&man, false, 60, 60, 6, 8);
    canopy = false;
    for (i = 0; i < 30; i++) {
        count = eventsBuild(out, &lgms, om, 0.05f);
        UT_ASSERT(eventsLander(out, count) == NULL);
        canopy = canopy || eventsCanopy(out, count) != NULL;
    }
    UT_ASSERT(canopy);

    scene3dEntitiesSetLanding(SCENE3D_LANDING_CANOPY);
    scene3dEntitiesReset();
    free(om);
    return 0;
}
