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
 * A fresh crater's smoke in the 3D view
 * (scene3d_entities.c): a square in sight seen to become
 * a crater starts one source at medium quality and up and
 * none at low; craters joined side to side share one
 * source, however many and whenever they come; there are
 * never more than six; the smoke is gone in a few
 * seconds, stands still while no time passes, thins
 * beside a tank, and a skin may turn it off.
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
#include "scene3d/scene3d_palette.h"
#include "scene3d/scene3d_look.h"
#include "skin_scene3d.h"

#define CRATERS_OUT 512

static Scene3dPlacement gCratersOut[CRATERS_OUT];
static int gCratersMade;

/* Grass, all in sight. */
static OverviewMap *cratersMap(void) {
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

static void cratersBuild(const OverviewMap *om, const screenTanks *tanks,
                         float dt) {
    scene3dEntitiesAdvance(dt);
    gCratersMade = scene3dEntitiesBuild(gCratersOut, CRATERS_OUT, tanks, NULL,
                                        NULL, om, NULL);
}

static void cratersRun(const OverviewMap *om, float seconds) {
    for (; seconds > 0.001f; seconds -= 0.05f) cratersBuild(om, NULL, 0.05f);
}

/* Starts again at `quality` on a map of grass looked at long enough for a
 * change to it to count. */
static void cratersAgain(OverviewMap *om, uint32_t quality) {
    memset(om->tile, GRASS, sizeof(om->tile));
    om->generation++;
    scene3dEntitiesSetQuality(quality);
    scene3dEntitiesReset();
    cratersRun(om, 2.0f);
}

static void cratersDig(OverviewMap *om, int x, int y) {
    om->tile[x][y] = CRATER;
    om->generation++;
}

static bool craterSmoke(const Scene3dPlacement *p) {
    static const uint8_t kSmoke[3] = { SCENE3D_PAL_FX_CRATER_SMOKE };
    return p->kind == SCENE3D_MODEL_PUFF && memcmp(p->rgba, kSmoke, 3) == 0;
}

/* How many wisps of a fresh crater's smoke the last build placed, and the
 * biggest of them. */
static int cratersWisps(float *biggest) {
    int i, n = 0;
    if (biggest != NULL) *biggest = 0.0f;
    for (i = 0; i < gCratersMade && i < CRATERS_OUT; i++) {
        if (!craterSmoke(&gCratersOut[i])) continue;
        n++;
        if (biggest != NULL && gCratersOut[i].scale > *biggest) {
            *biggest = gCratersOut[i].scale;
        }
    }
    return n;
}

static int cratersSources(void) {
    return scene3dEntitiesCraterSmokesIn(NULL, NULL, 0);
}

int run_scene3d_alive_crater_smoke(void) {
    static const uint32_t kShown[3] = { SCENE3D_QUALITY_MEDIUM,
                                        SCENE3D_QUALITY_HIGH,
                                        SCENE3D_QUALITY_ULTRA };
    OverviewMap *om = cratersMap();
    float at[8][2], open = 0.0f, crowded = 0.0f;
    int i, q;

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetAliveOff(0);

    /* One square become a crater: one source at medium and up, with wisps
     * in the air a second later, at its square's middle; gone, source and
     * smoke, within seven seconds. */
    for (q = 0; q < 3; q++) {
        cratersAgain(om, kShown[q]);
        UT_ASSERT(cratersSources() == 0 && cratersWisps(NULL) == 0);
        cratersDig(om, 60, 60);
        cratersRun(om, 1.0f);
        UT_ASSERT_MSG(cratersSources() == 1, "quality %u: %d sources",
                      (unsigned)kShown[q], cratersSources());
        UT_ASSERT(cratersWisps(NULL) >= 1 && cratersWisps(NULL) <= 3);
        UT_ASSERT(scene3dEntitiesCraterSmokesIn(NULL, at, 8) == 1);
        UT_ASSERT(fabsf(at[0][0] - 60.5f) < 0.01f &&
                  fabsf(at[0][1] - 60.5f) < 0.01f);
        cratersRun(om, 6.0f);
        UT_ASSERT(cratersSources() == 0 && cratersWisps(NULL) == 0);
    }

    /* None at low quality. */
    cratersAgain(om, SCENE3D_QUALITY_LOW);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 0 && cratersWisps(NULL) == 0);

    /* None with the skin's switch off, and back with it on again. */
    scene3dEntitiesSetAliveOff(SCENE3D_ALIVE_CRATER_SMOKE);
    cratersAgain(om, SCENE3D_QUALITY_ULTRA);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 0 && cratersWisps(NULL) == 0);
    scene3dEntitiesSetAliveOff(0);
    cratersAgain(om, SCENE3D_QUALITY_ULTRA);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 1);

    /* A crater that was there from the first look, and one out of sight,
     * start nothing. */
    memset(om->tile, GRASS, sizeof(om->tile));
    om->tile[70][70] = CRATER;
    om->generation++;
    scene3dEntitiesReset();
    cratersRun(om, 2.0f);
    UT_ASSERT(cratersSources() == 0);
    cratersAgain(om, SCENE3D_QUALITY_HIGH);
    om->flags[60][60] = 0;
    cratersRun(om, 1.0f);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 0 && cratersWisps(NULL) == 0);
    om->flags[60][60] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;

    /* Five in a row at once are one patch: one source, which settles on
     * the middle of them. */
    cratersAgain(om, SCENE3D_QUALITY_HIGH);
    for (i = 0; i < 5; i++) om->tile[60 + i][60] = CRATER;
    om->generation++;
    cratersRun(om, 2.0f);
    UT_ASSERT_MSG(cratersSources() == 1, "a row at once: %d sources",
                  cratersSources());
    scene3dEntitiesCraterSmokesIn(NULL, at, 8);
    UT_ASSERT_MSG(fabsf(at[0][0] - 62.5f) < 0.1f &&
                      fabsf(at[0][1] - 60.5f) < 0.01f,
                  "the row's source is at %.2f, %.2f", (double)at[0][0],
                  (double)at[0][1]);
    UT_ASSERT(cratersWisps(NULL) <= 3);

    /* Five in a row one after another, and a sixth joining round a corner,
     * are still one source; its time starts again with each, so it is
     * still smoking four seconds after the last though seven after the
     * first. */
    cratersAgain(om, SCENE3D_QUALITY_ULTRA);
    for (i = 0; i < 5; i++) {
        cratersDig(om, 60 + i, 60);
        cratersRun(om, 0.6f);
        UT_ASSERT_MSG(cratersSources() == 1, "square %d of the row: %d", i,
                      cratersSources());
    }
    cratersDig(om, 64, 61);
    cratersRun(om, 4.0f);
    UT_ASSERT(cratersSources() == 1 && cratersWisps(NULL) >= 1);
    cratersRun(om, 2.0f);
    UT_ASSERT(cratersSources() == 0);

    /* Craters that touch only corner to corner are not joined, as they are
     * not drawn joined: two sources. */
    cratersAgain(om, SCENE3D_QUALITY_HIGH);
    cratersDig(om, 60, 60);
    cratersDig(om, 61, 61);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 2);

    /* A new crater that joins a patch whose smoke is long gone starts a
     * source of its own, the one source of that patch. */
    cratersRun(om, 7.0f);
    UT_ASSERT(cratersSources() == 0);
    cratersDig(om, 60, 61);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 1);

    /* Ten apart at once: never more than six sources, nor more smoke than
     * six make. */
    cratersAgain(om, SCENE3D_QUALITY_ULTRA);
    for (i = 0; i < 10; i++) om->tile[40 + 3 * i][80] = CRATER;
    om->generation++;
    cratersRun(om, 1.0f);
    UT_ASSERT_MSG(cratersSources() == 6, "ten apart: %d sources",
                  cratersSources());
    UT_ASSERT(cratersWisps(NULL) <= 6 * 3);
    /* And with all six in use a new one still gets its source. */
    cratersDig(om, 100, 100);
    cratersRun(om, 0.5f);
    UT_ASSERT(cratersSources() == 6);
    {
        bool found = false;
        int n = scene3dEntitiesCraterSmokesIn(NULL, at, 8);
        for (i = 0; i < n && i < 8; i++) {
            found = found || (fabsf(at[i][0] - 100.5f) < 0.01f &&
                              fabsf(at[i][1] - 100.5f) < 0.01f);
        }
        UT_ASSERT(found);
    }

    /* A square that stops being a crater ends its smoke at once. */
    cratersAgain(om, SCENE3D_QUALITY_HIGH);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.0f);
    UT_ASSERT(cratersSources() == 1);
    om->tile[60][60] = RIVER;
    om->generation++;
    cratersRun(om, 0.1f);
    UT_ASSERT(cratersSources() == 0 && cratersWisps(NULL) == 0);

    /* While no time passes every build places the same things in the same
     * places, and the smoke carries on from there after. */
    cratersAgain(om, SCENE3D_QUALITY_ULTRA);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.2f);
    {
        static Scene3dPlacement held[CRATERS_OUT];
        int made = gCratersMade;
        UT_ASSERT(cratersWisps(NULL) >= 1);
        memcpy(held, gCratersOut, sizeof(held[0]) * (size_t)made);
        for (i = 0; i < 20; i++) {
            cratersBuild(om, NULL, 0.0f);
            UT_ASSERT(gCratersMade == made);
            UT_ASSERT(memcmp(held, gCratersOut,
                             sizeof(held[0]) * (size_t)made) == 0);
        }
        cratersBuild(om, NULL, 0.05f);
        UT_ASSERT(cratersSources() == 1);
        UT_ASSERT(memcmp(held, gCratersOut, sizeof(held[0]) * (size_t)made) !=
                  0);
    }

    /* Beside a tank the wisps are smaller than in the open at the same
     * moment. */
    cratersAgain(om, SCENE3D_QUALITY_HIGH);
    cratersDig(om, 60, 60);
    cratersRun(om, 1.0f);
    cratersWisps(&open);
    cratersAgain(om, SCENE3D_QUALITY_HIGH);
    cratersDig(om, 60, 60);
    {
        screenTanks tanks;
        memset(&tanks, 0, sizeof(tanks));
        tanks.pos[0].mx = 60;
        tanks.pos[0].my = 60;
        tanks.pos[0].frame = TANK_EVIL_0;
        tanks.pos[0].playerNum = 1;
        tanks.numTanksScreen = 1;
        for (i = 0; i < 20; i++) cratersBuild(om, &tanks, 0.05f);
    }
    cratersWisps(&crowded);
    UT_ASSERT_MSG(open > 0.0f && crowded > 0.0f && crowded < open * 0.9f,
                  "in the open %.3f, beside a tank %.3f", (double)open,
                  (double)crowded);

    /* CraterSmoke in a skin's [Scene3d]: Off turns it off in the look the
     * view hands the entity builder, On and no word leave it on. */
    {
        static const char kOff[] = "[Scene3d]\nCraterSmoke=Off\n";
        static const char kOn[] = "[Scene3d]\nCraterSmoke=on\n";
        SkinScene3d skin;
        Scene3dLook look;
        scene3dLookBuiltIn(&look);
        UT_ASSERT(look.aliveOff == 0);
        skinScene3dParseIni(kOff, sizeof(kOff) - 1, &skin);
        UT_ASSERT(skin.craterSmoke == SKIN_SWITCH_OFF);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT((look.aliveOff & SCENE3D_ALIVE_CRATER_SMOKE) != 0);
        skinScene3dParseIni(kOn, sizeof(kOn) - 1, &skin);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT((look.aliveOff & SCENE3D_ALIVE_CRATER_SMOKE) == 0);
        skinScene3dClear(&skin);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT((look.aliveOff & SCENE3D_ALIVE_CRATER_SMOKE) == 0);
    }

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}
