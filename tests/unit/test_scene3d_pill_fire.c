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
 * A pillbox firing and a tank hit in the 3D view
 * (scene3d_entities.c): which new shell is a pillbox's and
 * which a tank's, the flash and smoke at the pillbox, the
 * hit a rise in the host's damage makes, and how many and
 * how long.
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

#define PF_OUT 256

/* Grass everywhere, every square live and in sight. */
static OverviewMap *pfMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(om->flags, OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT, sizeof(om->flags));
    return om;
}

/* A list entry for a shell at (x, z) going a sixteenth `dir` of a turn
 * clockwise from north. */
static void pfShell(struct screenBulletsObj *q, float x, float z, int dir) {
    memset(q, 0, sizeof(*q));
    q->mx = (BYTE)floorf(x);
    q->my = (BYTE)floorf(z);
    q->wx = (BYTE)((x - floorf(x)) * 256.0f);
    q->wy = (BYTE)((z - floorf(z)) * 256.0f);
    q->frame = (BYTE)(SHELL_DIR0 + dir);
    q->angle = (BYTE)(dir * 16);
}

/* The player's own tank, its middle at (x, z), facing `dir`. */
static void pfTank(screenTanks *tanks, float x, float z, int dir) {
    memset(tanks, 0, sizeof(*tanks));
    tanks->numTanksScreen = 1;
    tanks->pos[0].mx = (BYTE)floorf(x - 0.5f);
    tanks->pos[0].my = (BYTE)floorf(z - 0.5f);
    tanks->pos[0].wx = (BYTE)((x - 0.5f - floorf(x - 0.5f)) * 256.0f);
    tanks->pos[0].wy = (BYTE)((z - 0.5f - floorf(z - 0.5f)) * 256.0f);
    tanks->pos[0].angle = (BYTE)(dir * 16);
    tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + dir);
    tanks->pos[0].playerNum = 0;
}

/* One build a sixtieth of a second after the last. */
static int pfBuild(Scene3dEntityState *es, Scene3dPlacement *out,
                   const screenTanks *tanks, struct screenBulletsObj *shell,
                   const OverviewMap *om) {
    screenBullets bullets = shell;
    scene3dEntitiesAdvanceIn(es, 1.0f / 60.0f);
    return scene3dEntitiesBuildIn(es, out, PF_OUT, tanks, NULL,
                                  shell != NULL ? &bullets : NULL, om, NULL);
}

/* How many effect flashes drawn `scale` times a gun's there are, and the
 * last of them. */
static int pfFlashes(const Scene3dPlacement *out, int count, float scale,
                     const Scene3dPlacement **last) {
    int i, n = 0;
    for (i = 0; i < count && i < PF_OUT; i++) {
        if (out[i].kind == SCENE3D_MODEL_MUZZLE_FLASH &&
            (out[i].flags & SCENE3D_ENT_EFFECT) &&
            fabsf(out[i].scale - scale) < 1e-4f) {
            n++;
            if (last != NULL) *last = &out[i];
        }
    }
    return n;
}

static const Scene3dPlacement *pfFind(const Scene3dPlacement *out, int count,
                                      uint8_t kind, bool effect) {
    int i;
    for (i = 0; i < count && i < PF_OUT; i++) {
        if (out[i].kind == kind &&
            ((out[i].flags & SCENE3D_ENT_EFFECT) != 0) == effect) {
            return &out[i];
        }
    }
    return NULL;
}

/* A fresh state and two empty builds, so the next compares with them. */
static Scene3dEntityState *pfState(uint32_t quality, const OverviewMap *om,
                                   Scene3dPlacement *out) {
    Scene3dEntityState *es = scene3dEntityStateCreate();
    if (es == NULL) return NULL;
    scene3dEntitiesSetWallClockIn(es, false);
    scene3dEntitiesLeanInMatrixIn(es, true);
    scene3dEntitiesSetQualityIn(es, quality);
    pfBuild(es, out, NULL, NULL, om);
    pfBuild(es, out, NULL, NULL, om);
    return es;
}

int run_scene3d_pill_fire_pairing(void) {
    static Scene3dPlacement out[PF_OUT];
    OverviewMap *om = pfMap();
    struct screenBulletsObj shell, before;
    screenTanks tanks;
    Scene3dEntityState *es;
    const Scene3dPlacement *flash = NULL;
    int count, i;

    UT_ASSERT(om != NULL);
    om->tile[40][40] = PILL_EVIL_15;

    /* A new shell 0.75 north of the pillbox's middle, going north: the
     * pillbox fired. Its flash is at the wall on the north side, at the
     * slits' height, facing north, three quarters of a gun's. */
    es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
    UT_ASSERT(es != NULL);
    pfShell(&shell, 40.5f, 39.75f, 0);
    count = pfBuild(es, out, NULL, &shell, om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, &flash) == 1);
    UT_ASSERT(fabsf(flash->pos[0] - 40.5f) < 1e-4f);
    UT_ASSERT(fabsf(flash->pos[2] - 40.1f) < 1e-4f);
    UT_ASSERT(fabsf(flash->pos[1] - 0.29f) < 1e-4f);
    UT_ASSERT(fabsf(flash->heading) < 1e-4f);
    UT_ASSERT(flash->param == 0);
    /* No smoke below ultra. */
    for (i = 0; i < count && i < PF_OUT; i++) {
        UT_ASSERT(!(out[i].kind == SCENE3D_MODEL_PUFF &&
                    out[i].param >= SCENE3D_PUFF_BILLOW &&
                    out[i].param < SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES));
    }
    scene3dEntityStateDestroy(es);

    /* The same a step or two further out, and slanted off the line by a
     * little; not 0.4 nor 1.2 out, nor 0.3 off the line. */
    {
        static const float kOut[6] = { 0.5f, 0.875f, 1.0f, 0.4f, 1.2f, 0.75f };
        static const float kAside[6] = { 0.0f, 0.1f, -0.15f, 0.0f, 0.0f, 0.3f };
        for (i = 0; i < 6; i++) {
            es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
            pfShell(&shell, 40.5f + kAside[i], 40.5f - kOut[i], 0);
            count = pfBuild(es, out, NULL, &shell, om);
            UT_ASSERT_MSG(pfFlashes(out, count, 0.75f, NULL) == (i < 3 ? 1 : 0),
                          "case %d", i);
            scene3dEntityStateDestroy(es);
        }
    }

    /* Going away from the pillbox, or across it, is not its shell. */
    {
        static const int kDir[3] = { 8, 4, 12 };
        for (i = 0; i < 3; i++) {
            es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
            pfShell(&shell, 40.5f, 39.75f, kDir[i]);
            count = pfBuild(es, out, NULL, &shell, om);
            UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 0);
            scene3dEntityStateDestroy(es);
        }
    }

    /* A shell that was listed a step behind in the build before is not
     * new: the one shot makes one flash, not a second. */
    es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
    pfShell(&before, 40.5f, 39.875f, 0);
    count = pfBuild(es, out, NULL, &before, om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 1);
    pfShell(&shell, 40.5f, 39.75f, 0);
    count = pfBuild(es, out, NULL, &shell, om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 1);
    scene3dEntityStateDestroy(es);

    /* Nothing from a pillbox not in sight, one remembered, one with no
     * armour, or with the effects off. */
    for (i = 0; i < 4; i++) {
        es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
        if (i == 0) om->flags[40][40] = OVERVIEW_F_LIVE;
        if (i == 1) om->flags[40][40] = OVERVIEW_F_SIGHT;
        if (i == 2) om->tile[40][40] = PILL_EVIL_0;
        if (i == 3) scene3dEntitiesSetEffectsIn(es, false);
        pfShell(&shell, 40.5f, 39.75f, 0);
        count = pfBuild(es, out, NULL, &shell, om);
        UT_ASSERT_MSG(pfFlashes(out, count, 0.75f, NULL) == 0, "case %d", i);
        om->flags[40][40] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        om->tile[40][40] = PILL_EVIL_15;
        scene3dEntityStateDestroy(es);
    }

    /* A tank on the square north of the pillbox, facing north, fires: its
     * shell is first listed 0.75 ahead of the tank, 1.75 from the pillbox's
     * middle, and it is the tank's (a flash at its muzzle) and not the
     * pillbox's. */
    es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
    pfTank(&tanks, 40.5f, 39.5f, 0);
    pfBuild(es, out, &tanks, NULL, om);
    pfShell(&shell, 40.5f, 38.75f, 0);
    count = pfBuild(es, out, &tanks, &shell, om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 0);
    UT_ASSERT(pfFlashes(out, count, 0.0f, &flash) == 1);
    UT_ASSERT(flash->pos[2] < 39.1f);
    scene3dEntityStateDestroy(es);

    /* A tank on the square west of the pillbox, facing north, fires
     * beside it: its shell 0.75 ahead of it runs a whole square off the
     * pillbox's line, and is the tank's. */
    es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
    pfTank(&tanks, 39.4f, 40.5f, 0);
    pfBuild(es, out, &tanks, NULL, om);
    pfShell(&shell, 39.4f, 39.75f, 0);
    count = pfBuild(es, out, &tanks, &shell, om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 0);
    UT_ASSERT(pfFlashes(out, count, 0.0f, NULL) == 1);
    scene3dEntityStateDestroy(es);

    /* At ultra quality the flash is the fuller one, and a little smoke in
     * the pillbox's gun smoke colour rolls out north. */
    es = pfState(SCENE3D_QUALITY_ULTRA, om, out);
    pfShell(&shell, 40.5f, 39.75f, 0);
    count = pfBuild(es, out, NULL, &shell, om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, &flash) == 1);
    UT_ASSERT(flash->param == SCENE3D_FLASH_FULL);
    {
        static const uint8_t kSmoke[3] = { SCENE3D_PAL_FX_PILL_GUN_SMOKE };
        int smoke = 0;
        for (i = 0; i < 12; i++) count = pfBuild(es, out, NULL, NULL, om);
        for (i = 0; i < count && i < PF_OUT; i++) {
            if (out[i].kind == SCENE3D_MODEL_PUFF &&
                out[i].param >= SCENE3D_PUFF_BILLOW &&
                out[i].param < SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES &&
                memcmp(out[i].rgba, kSmoke, 3) == 0) {
                smoke++;
                UT_ASSERT(out[i].pos[2] < 40.1f);
                UT_ASSERT(fabsf(out[i].pos[0] - 40.5f) < 0.4f);
            }
        }
        UT_ASSERT_MSG(smoke == 3, "%d puffs", smoke);
    }
    scene3dEntityStateDestroy(es);
    free(om);
    return 0;
}

/* Builds the own tank at (40.5, 40.5) facing north with `damage` said
 * before, the sparks and the hull it gives. */
static int pfHitBuild(Scene3dEntityState *es, Scene3dPlacement *out,
                      const OverviewMap *om, float damage,
                      struct screenBulletsObj *shell,
                      const Scene3dPlacement **sparks,
                      const Scene3dPlacement **hull) {
    screenTanks tanks;
    float d[MAX_TANKS];
    int i, count;
    for (i = 0; i < MAX_TANKS; i++) d[i] = SCENE3D_DAMAGE_UNKNOWN;
    d[0] = damage;
    pfTank(&tanks, 40.5f, 40.5f, 0);
    scene3dEntitiesSetDamageIn(es, d, MAX_TANKS);
    count = pfBuild(es, out, &tanks, shell, om);
    *sparks = pfFind(out, count, SCENE3D_MODEL_SPARKS, true);
    *hull = pfFind(out, count, SCENE3D_MODEL_TANK, false);
    return count;
}

int run_scene3d_pill_fire_hit(void) {
    static Scene3dPlacement out[PF_OUT];
    OverviewMap *om = pfMap();
    Scene3dEntityState *es;
    const Scene3dPlacement *sparks, *hull;
    float most;
    int k, count;

    UT_ASSERT(om != NULL);

    /* Armour going down: sparks and a small flash on top of the hull (no
     * shell or explosion says where), and the hull shudders and settles. */
    es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
    pfHitBuild(es, out, om, 0.1f, NULL, &sparks, &hull);
    UT_ASSERT(sparks == NULL);
    count = pfHitBuild(es, out, om, 0.2f, NULL, &sparks, &hull);
    UT_ASSERT(sparks != NULL);
    UT_ASSERT(fabsf(sparks->pos[0] - 40.5f) < 1e-3f &&
              fabsf(sparks->pos[2] - 40.5f) < 1e-3f);
    UT_ASSERT(fabsf(sparks->pos[1] - 0.38f) < 1e-3f);
    UT_ASSERT(pfFlashes(out, count, 0.45f, NULL) == 1);
    most = 0.0f;
    for (k = 0; k < 30; k++) {
        pfHitBuild(es, out, om, 0.2f, NULL, &sparks, &hull);
        UT_ASSERT(hull != NULL);
        if (fabsf(hull->pitch) > most) most = fabsf(hull->pitch);
        if (k >= 13) UT_ASSERT(sparks == NULL);
    }
    UT_ASSERT_MSG(most > 0.005f && most < 0.05f, "shudder %f", (double)most);
    UT_ASSERT(hull->pitch == 0.0f && hull->roll == 0.0f);

    /* Mended, refuelled, or the same again: nothing. */
    pfHitBuild(es, out, om, 0.1f, NULL, &sparks, &hull);
    UT_ASSERT(sparks == NULL);
    pfHitBuild(es, out, om, 0.1f, NULL, &sparks, &hull);
    UT_ASSERT(sparks == NULL);
    /* No armour left is a death, which the wreck shows. */
    pfHitBuild(es, out, om, 1.0f, NULL, &sparks, &hull);
    UT_ASSERT(sparks == NULL);
    /* Not known, then known: nothing is known to have changed. */
    pfHitBuild(es, out, om, SCENE3D_DAMAGE_UNKNOWN, NULL, &sparks, &hull);
    pfHitBuild(es, out, om, 0.5f, NULL, &sparks, &hull);
    UT_ASSERT(sparks == NULL);
    scene3dEntityStateDestroy(es);

    /* A shell coming at it from the east in the build before: the hit is on
     * its right side, and the hull rolls to the left (right side up). */
    {
        struct screenBulletsObj shell;
        float roll = 0.0f;
        es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
        pfHitBuild(es, out, om, 0.1f, NULL, &sparks, &hull);
        pfShell(&shell, 41.1f, 40.5f, 12);
        pfHitBuild(es, out, om, 0.1f, &shell, &sparks, &hull);
        UT_ASSERT(sparks == NULL);
        pfHitBuild(es, out, om, 0.2f, NULL, &sparks, &hull);
        UT_ASSERT(sparks != NULL);
        UT_ASSERT_MSG(sparks->pos[0] > 40.75f && fabsf(sparks->pos[2] - 40.5f) < 0.01f,
                      "sparks at %f, %f", (double)sparks->pos[0],
                      (double)sparks->pos[2]);
        UT_ASSERT(fabsf(sparks->pos[1] - 0.22f) < 1e-3f);
        for (k = 0; k < 6; k++) {
            pfHitBuild(es, out, om, 0.2f, NULL, &sparks, &hull);
            if (hull->roll < roll) roll = hull->roll;
        }
        UT_ASSERT_MSG(roll < -0.005f, "roll %f", (double)roll);
        scene3dEntityStateDestroy(es);
    }

    /* Nothing at low quality. */
    es = pfState(SCENE3D_QUALITY_LOW, om, out);
    pfHitBuild(es, out, om, 0.1f, NULL, &sparks, &hull);
    for (k = 0; k < 10; k++) {
        pfHitBuild(es, out, om, 0.2f + 0.05f * (float)k, NULL, &sparks, &hull);
        UT_ASSERT(sparks == NULL);
        UT_ASSERT(hull->pitch == 0.0f && hull->roll == 0.0f);
    }
    scene3dEntityStateDestroy(es);

    /* A rise said while the tank is not listed, which it then is more than
     * a quarter of a second later: nothing. */
    {
        float d[MAX_TANKS];
        for (k = 0; k < MAX_TANKS; k++) d[k] = SCENE3D_DAMAGE_UNKNOWN;
        es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
        pfHitBuild(es, out, om, 0.1f, NULL, &sparks, &hull);
        d[0] = 0.3f;
        scene3dEntitiesSetDamageIn(es, d, MAX_TANKS);
        for (k = 0; k < 20; k++) pfBuild(es, out, NULL, NULL, om);
        pfHitBuild(es, out, om, 0.3f, NULL, &sparks, &hull);
        UT_ASSERT(sparks == NULL);
        scene3dEntityStateDestroy(es);
    }
    free(om);
    return 0;
}

int run_scene3d_pill_fire_limits(void) {
    static Scene3dPlacement out[PF_OUT];
    static struct screenBulletsObj shells[10];
    static Scene3dModelKey keys[SCENE3D_EFFECT_MODELS_MAX];
    OverviewMap *om = pfMap();
    Scene3dEntityState *es;
    int i, count, n;

    UT_ASSERT(om != NULL);
    /* Ten pillboxes fire at once: eight flashes, the most remembered. */
    es = pfState(SCENE3D_QUALITY_DEFAULT, om, out);
    for (i = 0; i < 10; i++) {
        om->tile[20 + 3 * i][50] = PILL_EVIL_15;
        pfShell(&shells[i], 20.5f + 3.0f * (float)i, 49.75f, 0);
        shells[i].next = i + 1 < 10 ? &shells[i + 1] : NULL;
    }
    count = pfBuild(es, out, NULL, &shells[0], om);
    UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 8);
    /* Each lasts about as long as a tank's: gone 0.12 s on. */
    n = 0;
    for (i = 0; i < 8; i++) {
        count = pfBuild(es, out, NULL, NULL, om);
        n += pfFlashes(out, count, 0.75f, NULL) > 0 ? 1 : 0;
    }
    UT_ASSERT_MSG(n >= 5 && n <= 7, "%d builds with a flash", n);
    UT_ASSERT(pfFlashes(out, count, 0.75f, NULL) == 0);
    scene3dEntityStateDestroy(es);

    /* At ultra a pillbox firing again within 0.3 s puffs once, not three
     * times. */
    {
        static const uint8_t kSmoke[3] = { SCENE3D_PAL_FX_PILL_GUN_SMOKE };
        struct screenBulletsObj one;
        int smoke = 0;
        es = pfState(SCENE3D_QUALITY_ULTRA, om, out);
        pfShell(&one, 20.5f, 49.75f, 0);
        pfBuild(es, out, NULL, &one, om);
        for (i = 0; i < 6; i++) pfBuild(es, out, NULL, NULL, om);
        pfShell(&one, 20.5f, 49.75f, 0);
        count = pfBuild(es, out, NULL, &one, om);
        for (i = 0; i < count && i < PF_OUT; i++) {
            if (out[i].kind == SCENE3D_MODEL_PUFF &&
                memcmp(out[i].rgba, kSmoke, 3) == 0) {
                smoke++;
            }
        }
        UT_ASSERT_MSG(smoke == 4, "%d puffs", smoke);
        scene3dEntityStateDestroy(es);
    }

    /* The models built ahead at ultra hold the smoke's billows, and stay
     * under the most there may be. */
    es = scene3dEntityStateCreate();
    UT_ASSERT(es != NULL);
    n = scene3dEntitiesEffectModelsIn(es, SCENE3D_QUALITY_ULTRA, keys,
                                      SCENE3D_EFFECT_MODELS_MAX);
    UT_ASSERT(n < SCENE3D_EFFECT_MODELS_MAX);
    {
        static const uint8_t kSmoke[3] = { SCENE3D_PAL_FX_PILL_GUN_SMOKE };
        int found = 0;
        for (i = 0; i < n; i++) {
            if (keys[i].kind == SCENE3D_MODEL_PUFF &&
                keys[i].param >= SCENE3D_PUFF_BILLOW &&
                keys[i].param < SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES &&
                memcmp(keys[i].rgba, kSmoke, 3) == 0) {
                found++;
            }
        }
        UT_ASSERT(found == SCENE3D_BILLOW_STAGES);
    }
    scene3dEntityStateDestroy(es);
    free(om);
    return 0;
}
