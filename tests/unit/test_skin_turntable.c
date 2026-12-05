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
 * The Settings window's 3D turntable of a skin
 * (skin_turntable_plan.c): which skin a row shows and how
 * its view gets the skin, so that only the skin the game
 * already draws shares the game's skin; the same scene for
 * every skin, with the note under it for a skin of 2D art
 * alone; no view made for skins passed over quickly and one
 * being made called off; and pictures only while it is
 * drawn, let go of once it is not.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "skin_turntable_plan.h"
#include "gui/sdl3/scene3d/scene3d_detail.h"
#include "tilenum.h"

/* A row's target, by its id and path, with "user:mine" the skin the game
 * draws as serial 7. */
static SkinTurntableTarget rowTarget(const char *id, const char *path) {
    SkinTurntableTarget t;
    skinTurntableTargetFor(&t, id, path, "user:mine", 7, false);
    return t;
}

/* The skin the game draws is shared with it; any other skin is read for the
 * preview alone; the Default row, and a row with nowhere to read it from,
 * are the built-in look; a stand-in skin is every skin. */
int run_skin_turntable_targets(void) {
    int rc = 0;
    SkinTurntableTarget t, u;

    t = rowTarget("user:mine", "/skins/mine");
    UT_CHECK(t.kind == SKIN_TURNTABLE_ACTIVE && t.serial == 7);
    t = rowTarget("user:other", "/skins/other");
    UT_CHECK(t.kind == SKIN_TURNTABLE_OTHER);
    UT_CHECK(strcmp(t.path, "/skins/other") == 0);
    t = rowTarget("", "");
    UT_CHECK(t.kind == SKIN_TURNTABLE_BUILT_IN);
    t = rowTarget(NULL, NULL);
    UT_CHECK(t.kind == SKIN_TURNTABLE_BUILT_IN);
    t = rowTarget("workshop:12", "");
    UT_CHECK(t.kind == SKIN_TURNTABLE_BUILT_IN);

    /* The game on the built-in skin: a row of a skin is another skin. */
    skinTurntableTargetFor(&t, "user:mine", "/skins/mine", "", 0, false);
    UT_CHECK(t.kind == SKIN_TURNTABLE_OTHER);
    skinTurntableTargetFor(&t, "", "", "", 0, false);
    UT_CHECK(t.kind == SKIN_TURNTABLE_BUILT_IN);

    /* WINBOLO_DEBUG_SKIN3D's skin stands in for every row. */
    skinTurntableTargetFor(&t, "user:other", "/skins/other", "user:mine", 7,
                           true);
    UT_CHECK(t.kind == SKIN_TURNTABLE_ACTIVE);

    /* The same skin picked again is a new source, so a new target. */
    t = rowTarget("user:mine", "/skins/mine");
    skinTurntableTargetFor(&u, "user:mine", "/skins/mine", "user:mine", 8,
                           false);
    UT_CHECK(!skinTurntableTargetSame(&t, &u));
    u = rowTarget("user:mine", "/elsewhere");
    UT_CHECK(skinTurntableTargetSame(&t, &u));
    t = rowTarget("user:a", "/skins/a");
    u = rowTarget("user:b", "/skins/b");
    UT_CHECK(!skinTurntableTargetSame(&t, &u));
    u = rowTarget("user:a", "/skins/a");
    UT_CHECK(skinTurntableTargetSame(&t, &u));

done:
    return rc;
}

/* Every skin stands the same things on the turntable: the player's own tank
 * in the middle and a pillbox, a forest square and a base round it, on
 * grass live and in sight. A skin with nothing 3D of its own shows the
 * built-in look with the note; one with a 3d folder or a single key of a
 * 3D section is a 3D skin; the Default skin has no note. */
int run_skin_turntable_pieces(void) {
    int rc = 0;
    OverviewMap *om = (OverviewMap *)malloc(sizeof(OverviewMap));
    screenTanks tanks;
    float cx = 0.0f, cy = 0.0f;
    int live = 0, pills = 0, trees = 0, bases = 0;

    UT_CHECK(om != NULL);
    skinTurntableScene(om, &tanks, &cx, &cy);
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
            bool in = x >= SKIN_TURNTABLE_LEFT &&
                      x < SKIN_TURNTABLE_LEFT + SKIN_TURNTABLE_PATCH &&
                      y >= SKIN_TURNTABLE_TOP &&
                      y < SKIN_TURNTABLE_TOP + SKIN_TURNTABLE_PATCH;
            if (!in) {
                UT_CHECK(om->tile[x][y] == OVERVIEW_UNSEEN);
                UT_CHECK(om->flags[x][y] == 0);
                continue;
            }
            UT_CHECK((om->flags[x][y] & (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)) ==
                     (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT));
            live++;
            if (om->tile[x][y] == PILL_GOOD_15) {
                pills++;
                UT_CHECK(om->under[x][y] == GRASS);
            } else if (om->tile[x][y] == FOREST_SINGLE) {
                trees++;
            } else if (om->tile[x][y] == BASE_GOOD) {
                bases++;
            } else {
                UT_CHECK(om->tile[x][y] == GRASS);
            }
        }
    }
    UT_CHECK(live == SKIN_TURNTABLE_PATCH * SKIN_TURNTABLE_PATCH);
    UT_CHECK(pills == 1 && trees == 1 && bases == 1);
    UT_CHECK(om->seenCount == (unsigned)live && om->generation != 0);
    /* One tank, the player's own (a frame under the boat's), on the middle
       square the camera turns about. */
    UT_CHECK(tanks.numTanksScreen == 1);
    UT_CHECK(tanks.pos[0].frame < TANK_BOAT_ADD);
    UT_CHECK(tanks.pos[0].mx == SKIN_TURNTABLE_TANK_X &&
             tanks.pos[0].my == SKIN_TURNTABLE_TANK_Y);
    UT_CHECK(cx == (float)SKIN_TURNTABLE_TANK_X + 0.5f &&
             cy == (float)SKIN_TURNTABLE_TANK_Y + 0.5f);
    /* The pieces stand on the patch, each on a square of its own. */
    UT_CHECK(om->tile[SKIN_TURNTABLE_TANK_X][SKIN_TURNTABLE_TANK_Y] == GRASS);

    /* 2D art alone, or not. */
    UT_CHECK(skinTurntableIs2dOnly(false, 0));
    UT_CHECK(!skinTurntableIs2dOnly(true, 0));
    UT_CHECK(!skinTurntableIs2dOnly(false, 1));
    /* The note goes with 2D art alone, never with the built-in skin. */
    UT_CHECK(skinTurntableNote(SKIN_TURNTABLE_OTHER, true));
    UT_CHECK(skinTurntableNote(SKIN_TURNTABLE_ACTIVE, true));
    UT_CHECK(!skinTurntableNote(SKIN_TURNTABLE_OTHER, false));
    UT_CHECK(!skinTurntableNote(SKIN_TURNTABLE_BUILT_IN, true));
    UT_CHECK(!skinTurntableNote(SKIN_TURNTABLE_BUILT_IN, false));

done:
    free(om);
    return rc;
}

/* The list run through a row every 40 ms: no view is made for the rows
 * passed over, only for the one the pointer stops on, once it has stayed
 * there SKIN_TURNTABLE_SETTLE_MS. A view being made for a row left before it
 * is ready is called off once, thrown away when done, and the row now
 * highlighted made next. The skin shown already makes nothing. */
int run_skin_turntable_fast_scroll(void) {
    int rc = 0;
    SkinTurntablePlan plan;
    SkinTurntableTarget rows[10];
    char id[32], path[32];
    uint32_t now = 1000;
    SkinTurntableStep step;

    for (int i = 0; i < 10; i++) {
        snprintf(id, sizeof(id), "user:skin%d", i);
        snprintf(path, sizeof(path), "/skins/skin%d", i);
        rows[i] = rowTarget(id, path);
    }
    skinTurntablePlanReset(&plan);

    /* The first picture is made at once: there is nothing to show yet. */
    SkinTurntableTarget active = rowTarget("user:mine", "/skins/mine");
    skinTurntablePlanWant(&plan, &active, now);
    UT_CHECK(skinTurntablePlanLoading(&plan));
    UT_CHECK(skinTurntablePlanStep(&plan, now) == SKIN_TURNTABLE_START);
    UT_CHECK(plan.making.kind == SKIN_TURNTABLE_ACTIVE);
    UT_CHECK(skinTurntablePlanStep(&plan, now + 5) == SKIN_TURNTABLE_WAIT);
    UT_CHECK(skinTurntablePlanDone(&plan));
    UT_CHECK(!skinTurntablePlanLoading(&plan));
    UT_CHECK(plan.started == 1);

    /* Through the list, a row every 40 ms, stepping every 10 ms. */
    for (int i = 0; i < 10; i++) {
        skinTurntablePlanWant(&plan, &rows[i], now);
        for (int f = 0; f < 4; f++) {
            step = skinTurntablePlanStep(&plan, now);
            UT_CHECK(step == SKIN_TURNTABLE_WAIT);
            now += 10;
        }
    }
    UT_CHECK(plan.started == 1);
    UT_CHECK(skinTurntablePlanLoading(&plan));
    /* It stops on the last row. */
    now += SKIN_TURNTABLE_SETTLE_MS;
    UT_CHECK(skinTurntablePlanStep(&plan, now) == SKIN_TURNTABLE_START);
    UT_CHECK(skinTurntableTargetSame(&plan.making, &rows[9]));
    UT_CHECK(plan.started == 2);

    /* Moved on while that view is still being made: called off once. */
    now += 20;
    skinTurntablePlanWant(&plan, &rows[3], now);
    UT_CHECK(skinTurntablePlanStep(&plan, now) == SKIN_TURNTABLE_CALL_OFF);
    UT_CHECK(skinTurntablePlanStep(&plan, now + 10) == SKIN_TURNTABLE_WAIT);
    /* Done, and thrown away: the skin shown is still the first. */
    UT_CHECK(!skinTurntablePlanDone(&plan));
    UT_CHECK(skinTurntableTargetSame(&plan.shown, &active));
    /* The row now highlighted, once it has stayed. */
    now += SKIN_TURNTABLE_SETTLE_MS;
    UT_CHECK(skinTurntablePlanStep(&plan, now) == SKIN_TURNTABLE_START);
    UT_CHECK(skinTurntableTargetSame(&plan.making, &rows[3]));
    UT_CHECK(skinTurntablePlanDone(&plan));
    UT_CHECK(skinTurntableTargetSame(&plan.shown, &rows[3]));
    UT_CHECK(plan.started == 3);

    /* Back to a row and off it again before it settles: nothing. */
    skinTurntablePlanWant(&plan, &rows[5], now);
    now += 50;
    skinTurntablePlanWant(&plan, &rows[3], now);
    now += SKIN_TURNTABLE_SETTLE_MS * 4;
    UT_CHECK(skinTurntablePlanStep(&plan, now) == SKIN_TURNTABLE_WAIT);
    UT_CHECK(plan.started == 3);
    UT_CHECK(!skinTurntablePlanLoading(&plan));

done:
    return rc;
}

/* Pictures at no more than SKIN_TURNTABLE_FPS a second; the views let go of
 * once it has gone undrawn for SKIN_TURNTABLE_UNSEEN_MS, and never before it
 * has been drawn; the turn goes once round in SKIN_TURNTABLE_TURN_SECONDS. */
int run_skin_turntable_unseen(void) {
    int rc = 0;
    const uint32_t frame = 1000u / SKIN_TURNTABLE_FPS;

    UT_CHECK(skinTurntableDue(0, 5));
    UT_CHECK(!skinTurntableDue(1000, 1000 + frame - 1));
    UT_CHECK(skinTurntableDue(1000, 1000 + frame));
    /* At 60 frames a second, every other frame draws a picture. */
    {
        uint32_t last = 0;
        int drawn = 0;
        for (int f = 0; f < 60; f++) {
            uint32_t at = 2000u + (uint32_t)f * 1000u / 60u + 1u;
            if (skinTurntableDue(last, at)) {
                last = at;
                drawn++;
            }
        }
        UT_CHECK(drawn >= 28 && drawn <= (int)SKIN_TURNTABLE_FPS);
    }

    UT_CHECK(!skinTurntableUnseen(0, 100000));
    UT_CHECK(!skinTurntableUnseen(5000, 5000 + SKIN_TURNTABLE_UNSEEN_MS));
    UT_CHECK(skinTurntableUnseen(5000, 5001 + SKIN_TURNTABLE_UNSEEN_MS));

    UT_CHECK(skinTurntableHeading(0.0f) == 0.0f);
    {
        float half = skinTurntableHeading(SKIN_TURNTABLE_TURN_SECONDS * 0.5f);
        float round = skinTurntableHeading(SKIN_TURNTABLE_TURN_SECONDS * 1.25f);
        UT_CHECK(half > 3.14f && half < 3.15f);
        UT_CHECK(round > 1.57f && round < 1.58f);
    }

done:
    return rc;
}

/* The turntable's shadow map: the side it asks for at a picture's size, and
 * what the view's drawer makes of it at each shadow level. */
int run_skin_turntable_shadow_side(void) {
    int rc = 0;

    /* With no limit the map is the full size of each level. */
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_OFF, 0) == 0);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_LOW, 0) == 1024);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_MEDIUM, 0) == 2048);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_HIGH, 0) == 4096);
    UT_CHECK(scene3dDetailShadowSide(99, 0) == 2048);
    /* A limit lowers a bigger map to the power of two under it, never under
       the least, and never raises a smaller one. */
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_OFF, 1024) == 0);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_HIGH, 1024) == 1024);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_HIGH, 1500) == 1024);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_HIGH, 4096) == 4096);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_HIGH, 9000) == 4096);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_MEDIUM, 1024) == 1024);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_LOW, 2048) == 1024);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_LOW, 512) == 512);
    UT_CHECK(scene3dDetailShadowSide(SCENE3D_SHADOWS_HIGH, 1) ==
             SCENE3D_SHADOW_SIDE_LEAST);

    /* The turntable's: a power of two at least SKIN_TURNTABLE_SHADOW_TEXELS
       times the picture's side and at least SKIN_TURNTABLE_SHADOW_LEAST, the
       least there is. */
    for (int side = 1; side <= 5000; side++) {
        int most = skinTurntableShadowSide(side);
        if (most == 0) {
            UT_CHECK((long)side * SKIN_TURNTABLE_SHADOW_TEXELS >
                     SKIN_TURNTABLE_SHADOW_LARGEST);
            continue;
        }
        UT_CHECK((most & (most - 1)) == 0);
        UT_CHECK(most >= side * SKIN_TURNTABLE_SHADOW_TEXELS);
        UT_CHECK(most >= SKIN_TURNTABLE_SHADOW_LEAST);
        UT_CHECK(most == SKIN_TURNTABLE_SHADOW_LEAST ||
                 most / 2 < side * SKIN_TURNTABLE_SHADOW_TEXELS);
        UT_CHECK(most <= SKIN_TURNTABLE_SHADOW_LARGEST);
    }
    /* The picture at 13 font sizes of 18 pixels, at one and a half times
       (the Steam Deck) and at twice, and twice that again on a display of
       twice the density. */
    UT_CHECK(skinTurntableShadowSide(234) == 1024);
    UT_CHECK(skinTurntableShadowSide(351) == 1024);
    UT_CHECK(skinTurntableShadowSide(468) == 1024);
    UT_CHECK(skinTurntableShadowSide(936) == 1024);
    UT_CHECK(skinTurntableShadowSide(1025) == 2048);
    UT_CHECK(skinTurntableShadowSide(4096) == 4096);
    UT_CHECK(skinTurntableShadowSide(4097) == 0);
    UT_CHECK(skinTurntableShadowSide(0) == skinTurntableShadowSide(1));
    UT_CHECK(skinTurntableShadowSide(-5) == skinTurntableShadowSide(1));
    /* A bigger picture never asks for a smaller map. */
    for (int side = 2; side <= 5000; side++) {
        int was = skinTurntableShadowSide(side - 1);
        int now = skinTurntableShadowSide(side);
        UT_CHECK(now == 0 || (was != 0 && now >= was));
    }

done:
    return rc;
}
