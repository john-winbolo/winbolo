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
 * The wake at a bank in the 3D view
 * (scene3d_entities.c): a boat under way or a tank wading
 * close to land sends rings in to the water's edge and
 * leaves the land damp, more the faster it goes and none
 * when it is still or far from land; a tank out of the
 * water leaves damp under its tracks for a little way.
 * None at low quality or with a skin's BankWake off, the
 * rings only where the water's rings are shown, never more
 * damp than the most, and it stands still while time does.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_gpu.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette.h"
#include "skin_scene3d.h"

#define BANK_OUT 512
#define BANK_RIVER 40 /* a river six squares wide begins at this column */

static Scene3dPlacement gBankOut[BANK_OUT];
static int gBankMade;

/* Grass with a river six squares wide running north to south, all in
 * sight. */
static OverviewMap *bankMap(void) {
    OverviewMap *om = calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
            if (x >= BANK_RIVER && x < BANK_RIVER + 6) {
                om->tile[x][y] = RIVER_SOLID;
            }
        }
    }
    return om;
}

/* One build `dt` on with another player's tank at (x, z), facing north or
 * with `east` east. */
static void bankBuild(const OverviewMap *om, float x, float z, bool boat,
                      bool east, float dt) {
    screenTanks tanks;
    float sx = x - 0.5f, sz = z - 0.5f;
    memset(&tanks, 0, sizeof(tanks));
    tanks.pos[0].mx = (BYTE)floorf(sx);
    tanks.pos[0].my = (BYTE)floorf(sz);
    tanks.pos[0].wx = (BYTE)((sx - floorf(sx)) * 256.0f);
    tanks.pos[0].wy = (BYTE)((sz - floorf(sz)) * 256.0f);
    tanks.pos[0].angle = east ? 64 : 0;
    tanks.pos[0].frame = (BYTE)(TANK_EVIL_0 + (east ? 4 : 0) +
                                (boat ? TANK_BOAT_ADD : 0));
    tanks.pos[0].playerNum = 1;
    tanks.numTanksScreen = 1;
    scene3dEntitiesAdvance(dt);
    gBankMade = scene3dEntitiesBuild(gBankOut, BANK_OUT, &tanks, NULL, NULL,
                                     om, NULL);
}

static void bankAgain(const OverviewMap *om, uint32_t quality) {
    int i;
    scene3dEntitiesSetQuality(quality);
    scene3dEntitiesReset();
    for (i = 0; i < 20; i++) {
        scene3dEntitiesAdvance(0.05f);
        scene3dEntitiesBuild(gBankOut, BANK_OUT, NULL, NULL, NULL, om, NULL);
    }
}

/* The tank goes north from row 100 at column x for `seconds` at `pace`
 * squares a second. Returns how many times it lapped at a bank. */
static uint32_t bankGo(const OverviewMap *om, float x, bool boat, float pace,
                       float seconds) {
    uint32_t before = scene3dEntitiesBankWakeIn(NULL, NULL);
    float t;
    for (t = 0.0f; t < seconds; t += 0.05f) {
        bankBuild(om, x, 100.5f - t * pace, boat, false, 0.05f);
    }
    return scene3dEntitiesBankWakeIn(NULL, NULL) - before;
}

static int bankDamp(void) {
    int damp = 0;
    scene3dEntitiesBankWakeIn(NULL, &damp);
    return damp;
}

/* The darkest damp in the marks' mesh: the most alpha any of its vertices
 * has, 0 with none. */
static int bankDark(void) {
    static const uint8_t kDamp[3] = { SCENE3D_PAL_FX_DAMP };
    const Scene3dMesh *mesh = scene3dEntitiesMarks(NULL);
    uint32_t i;
    int most = 0;
    if (mesh == NULL) return 0;
    for (i = 0; i < mesh->vertCount; i++) {
        if (memcmp(mesh->verts[i].rgba, kDamp, 3) == 0 &&
            mesh->verts[i].rgba[3] > most) {
            most = mesh->verts[i].rgba[3];
        }
    }
    return most;
}

/* The biggest small ring the last build placed on the water within a
 * square of column x, 0 with none. */
static float bankRing(float x) {
    float most = 0.0f;
    int i;
    for (i = 0; i < gBankMade && i < BANK_OUT; i++) {
        const Scene3dPlacement *p = &gBankOut[i];
        if (p->kind == SCENE3D_MODEL_RIPPLE && fabsf(p->pos[0] - x) < 0.5f &&
            p->scale > most) {
            most = p->scale;
        }
    }
    return most;
}

int run_scene3d_alive_bank_wake(void) {
    const float beside = (float)BANK_RIVER + 0.45f; /* by the west bank */
    const float middle = (float)BANK_RIVER + 3.0f;
    const float edge = (float)BANK_RIVER + 0.1f;    /* where the rings lap */
    uint32_t laps;
    float slow, fast;
    int slowDark, fastDark, i;
    OverviewMap *om = bankMap();

    UT_ASSERT(om != NULL);
    scene3dEntitiesSetWallClock(false);
    scene3dEntitiesSetEffects(true);
    scene3dEntitiesSetAliveOff(0);

    /* A boat going north beside the bank at high quality: it laps at the
     * bank as it goes, each time a ring at the water's edge and the land
     * left damp. */
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    laps = bankGo(om, beside, true, 1.2f, 3.0f);
    UT_ASSERT_MSG(laps >= 2 && laps <= 6, "%u laps in 3.6 squares", laps);
    UT_ASSERT(bankDamp() >= 1 && bankDark() > 0);
    fast = bankRing(edge);
    fastDark = bankDark();
    UT_ASSERT(fast > 0.0f);

    /* Slower, the rings are smaller and the damp fainter. */
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    laps = bankGo(om, beside, true, 0.4f, 5.0f);
    slow = bankRing(edge);
    slowDark = bankDark();
    UT_ASSERT_MSG(laps >= 1 && slow > 0.0f && slow < fast,
                  "%u laps, rings %.3f slow and %.3f fast", laps,
                  (double)slow, (double)fast);
    UT_ASSERT_MSG(slowDark > 0 && slowDark < fastDark, "damp %d and %d",
                  slowDark, fastDark);

    /* Still, nothing; and in the middle of the river, away from land,
     * nothing. */
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(bankGo(om, beside, true, 0.0f, 3.0f) == 0);
    UT_ASSERT(bankDamp() == 0);
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(bankGo(om, middle, true, 1.2f, 3.0f) == 0);
    UT_ASSERT(bankDamp() == 0);

    /* A tank wading does the same as a boat. */
    bankAgain(om, SCENE3D_QUALITY_ULTRA);
    UT_ASSERT(bankGo(om, beside, false, 1.0f, 3.0f) >= 2);
    UT_ASSERT(bankDamp() >= 1);

    /* At medium the land is left damp and no rings are added; at low and
     * with the skin's switch off, nothing. */
    bankAgain(om, SCENE3D_QUALITY_MEDIUM);
    UT_ASSERT(bankGo(om, beside, true, 1.2f, 3.0f) >= 2);
    UT_ASSERT(bankDamp() >= 1 && bankRing(edge) == 0.0f);
    bankAgain(om, SCENE3D_QUALITY_LOW);
    UT_ASSERT(bankGo(om, beside, true, 1.2f, 3.0f) == 0);
    UT_ASSERT(bankDamp() == 0 && bankDark() == 0);
    scene3dEntitiesSetAliveOff(SCENE3D_ALIVE_BANK_WAKE);
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(bankGo(om, beside, true, 1.2f, 3.0f) == 0);
    UT_ASSERT(bankDamp() == 0 && bankRing(edge) == 0.0f);
    scene3dEntitiesSetAliveOff(0);

    /* However far it goes there is never more damp than the most. */
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    UT_ASSERT(bankGo(om, beside, true, 1.6f, 30.0f) > 24);
    UT_ASSERT_MSG(bankDamp() <= 24, "%d damp stains", bankDamp());

    /* A tank that wades east out of the river leaves damp under its tracks
     * on the grass, which stops within a few squares and then dries; one
     * that drives the same grass without having waded leaves none. */
    bankAgain(om, SCENE3D_QUALITY_MEDIUM);
    {
        float x;
        int onLand, later;
        for (x = (float)BANK_RIVER + 4.0f; x < (float)BANK_RIVER + 6.6f;
             x += 0.05f) {
            bankBuild(om, x, 100.5f, false, true, 0.05f);
        }
        UT_ASSERT(bankDamp() > 0);
        for (; x < (float)BANK_RIVER + 9.0f; x += 0.05f) {
            bankBuild(om, x, 100.5f, false, true, 0.05f);
        }
        onLand = bankDamp();
        for (i = 0; i < 20; i++) {
            x += 0.05f;
            bankBuild(om, x, 100.5f, false, true, 0.05f);
        }
        later = bankDamp();
        UT_ASSERT_MSG(later <= onLand, "damp %d then %d: it has stopped",
                      onLand, later);
        for (i = 0; i < 140; i++) bankBuild(om, x, 100.5f, false, true, 0.05f);
        UT_ASSERT(bankDamp() == 0);
    }
    bankAgain(om, SCENE3D_QUALITY_MEDIUM);
    {
        float x;
        for (x = 60.0f; x < 63.0f; x += 0.05f) {
            bankBuild(om, x, 100.5f, false, true, 0.05f);
        }
        UT_ASSERT(bankDamp() == 0);
    }

    /* While time stands still the damp does not dry and nothing placed
     * moves; then it goes on. */
    bankAgain(om, SCENE3D_QUALITY_HIGH);
    bankGo(om, beside, true, 1.2f, 2.0f);
    {
        static Scene3dPlacement held[BANK_OUT];
        const float z = 100.5f - 2.0f * 1.2f;
        uint32_t revision = 0, now = 0;
        int made, dark;
        bankBuild(om, beside, z, true, false, 0.05f);
        made = gBankMade;
        dark = bankDark();
        scene3dEntitiesMarks(&revision);
        memcpy(held, gBankOut, sizeof(held));
        laps = scene3dEntitiesBankWakeIn(NULL, NULL);
        for (i = 0; i < 5; i++) {
            bankBuild(om, beside, z, true, false, 0.0f);
            scene3dEntitiesMarks(&now);
            UT_ASSERT(now == revision && bankDark() == dark);
            UT_ASSERT(gBankMade == made &&
                      memcmp(held, gBankOut,
                             (size_t)made * sizeof(held[0])) == 0);
            UT_ASSERT(scene3dEntitiesBankWakeIn(NULL, NULL) == laps);
        }
        for (i = 0; i < 20; i++) bankBuild(om, beside, z, true, false, 0.05f);
        UT_ASSERT(bankDark() < dark);
    }

    /* BankWake in a skin's [Scene3d]. */
    {
        static const char kOff[] = "[Scene3d]\nBankWake=Off\n";
        SkinScene3d skin;
        Scene3dLook look;
        skinScene3dParseIni(kOff, sizeof(kOff) - 1, &skin);
        UT_ASSERT(skin.bankWake == SKIN_SWITCH_OFF);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT(look.aliveOff == SCENE3D_ALIVE_BANK_WAKE);
        skinScene3dClear(&skin);
        scene3dLookFromSkin(&look, &skin);
        UT_ASSERT(look.aliveOff == 0);
    }

    scene3dEntitiesSetQuality(SCENE3D_QUALITY_DEFAULT);
    scene3dEntitiesReset();
    free(om);
    return 0;
}
