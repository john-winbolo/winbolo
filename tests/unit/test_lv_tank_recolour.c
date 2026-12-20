/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The log viewer's tanks in a skin's own art (lv_tank_recolour.h).
 *
 *   lv_tank_recolour_sums — which pixels of a skin's tank take a team's
 *       colour: those in which the ally and the enemy tank differ, wholly
 *       above the upper limit, in part between the limits, not at all below
 *       them or where both are transparent; that the rest of the tank is the
 *       ally's as it is; that a flat marking comes out the flat team colour
 *       and a shaded one keeps its shading; that a tank with no side colour
 *       comes out unchanged; and the rows the reading by alliance draws
 *       from, on the built-in sheets and on a skin's.
 */

#include <stdbool.h>
#include <string.h>

#include "lv_tank_recolour.h"
#include "test_harness.h"

static void px(unsigned char *p, int r, int g, int b, int a) {
    p[0] = (unsigned char)r;
    p[1] = (unsigned char)g;
    p[2] = (unsigned char)b;
    p[3] = (unsigned char)a;
}

static bool pxIs(const unsigned char *p, int r, int g, int b, int a) {
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

int run_lv_tank_recolour_sums(void) {
    unsigned char good[4 * 4], evil[4 * 4], out[4 * 4];
    unsigned char a[4], b[4];
    float bright;

    /* The rows the ally reading draws from. */
    UT_ASSERT_MSG(lvTankAllyRow(LV_TANK_SIDE_SELF, false) == 0, "bmp self row");
    UT_ASSERT_MSG(lvTankAllyRow(LV_TANK_SIDE_GOOD, false) == 2, "bmp good row");
    UT_ASSERT_MSG(lvTankAllyRow(LV_TANK_SIDE_EVIL, false) == 11, "bmp evil row");
    UT_ASSERT_MSG(lvTankAllyRow(LV_TANK_SIDE_SELF, true) == 17, "skin self row");
    UT_ASSERT_MSG(lvTankAllyRow(LV_TANK_SIDE_GOOD, true) == 18, "skin good row");
    UT_ASSERT_MSG(lvTankAllyRow(LV_TANK_SIDE_EVIL, true) == 19, "skin evil row");
    UT_ASSERT_MSG(LV_TANK_SKIN_SHEET_ROWS == 20, "17 team rows and 3 of the skin's");

    /* The weight of one pixel. */
    px(a, 100, 100, 100, 255); px(b, 100, 100, 100, 255);
    UT_ASSERT_MSG(lvTankSideWeight(a, b) == 0.0f, "same pixel is not side colour");
    px(a, 0, 200, 0, 255); px(b, 200, 0, 0, 255);
    UT_ASSERT_MSG(lvTankSideWeight(a, b) == 1.0f, "green against red is side colour");
    px(a, 0, 200, 0, 0); px(b, 200, 0, 0, 0);
    UT_ASSERT_MSG(lvTankSideWeight(a, b) == 0.0f, "colour under no alpha does not count");
    px(a, 110, 100, 100, 255); px(b, 100, 100, 100, 255);
    UT_ASSERT_MSG(lvTankSideWeight(a, b) == 0.0f, "noise below the lower limit");
    /* 60 apart: half way between 24 and 96. */
    px(a, 160, 100, 100, 255); px(b, 100, 100, 100, 255);
    UT_ASSERT_MSG(lvTankSideWeight(a, b) == 0.5f, "between the limits is in part, got %f",
                  (double)lvTankSideWeight(a, b));

    /* A tank of four pixels: paint, a flat marking twice, and a
       transparent pixel. The built-in art's marking: flat green and flat
       red. */
    px(good + 0, 120, 120, 120, 255); px(evil + 0, 120, 120, 120, 255);
    px(good + 4, 0, 200, 0, 255);     px(evil + 4, 200, 0, 0, 255);
    px(good + 8, 0, 200, 0, 255);     px(evil + 8, 200, 0, 0, 255);
    px(good + 12, 0, 0, 0, 0);        px(evil + 12, 0, 0, 0, 0);
    bright = lvTankSideBrightness(good, evil, 4);
    UT_ASSERT_MSG(bright == 400.0f, "brightness of the marking, got %f", (double)bright);
    lvTankRecolourCell(good, evil, 4, bright, 0, 0, 255, out);
    UT_ASSERT_MSG(pxIs(out + 0, 120, 120, 120, 255), "paint stays");
    UT_ASSERT_MSG(pxIs(out + 4, 0, 0, 255, 255), "flat marking is the flat team colour");
    UT_ASSERT_MSG(pxIs(out + 8, 0, 0, 255, 255), "flat marking is the flat team colour");
    UT_ASSERT_MSG(pxIs(out + 12, 0, 0, 0, 0), "transparent stays transparent");

    /* A shaded hull: a lit and a dark pixel of the marking keep their light
       and shade in the team colour. */
    px(good + 4, 0, 240, 0, 255);     px(evil + 4, 240, 0, 0, 255);
    px(good + 8, 0, 80, 0, 255);      px(evil + 8, 80, 0, 0, 255);
    bright = lvTankSideBrightness(good, evil, 4);
    UT_ASSERT_MSG(bright == 320.0f, "mean of 480 and 160, got %f", (double)bright);
    lvTankRecolourCell(good, evil, 4, bright, 100, 100, 100, out);
    UT_ASSERT_MSG(pxIs(out + 4, 150, 150, 150, 255), "lit pixel is lighter");
    UT_ASSERT_MSG(pxIs(out + 8, 50, 50, 50, 255), "dark pixel is darker");
    lvTankRecolourCell(good, evil, 4, bright, 255, 255, 255, out);
    UT_ASSERT_MSG(pxIs(out + 4, 255, 255, 255, 255), "lit paint is held at 255");

    /* An edge pixel half side colour: half the ally, half the paint. */
    px(good + 0, 160, 100, 100, 255); px(evil + 0, 100, 100, 100, 255);
    bright = 260.0f;
    lvTankRecolourCell(good, evil, 1, bright, 0, 0, 0, out);
    UT_ASSERT_MSG(pxIs(out + 0, 80, 50, 50, 255), "half painted edge");

    /* A marking only the enemy has drawn takes the enemy's alpha. */
    px(good + 0, 0, 0, 0, 0); px(evil + 0, 200, 0, 0, 255);
    lvTankRecolourCell(good, evil, 1, 200.0f, 0, 255, 0, out);
    UT_ASSERT_MSG(pxIs(out + 0, 0, 255, 0, 255), "marking only on the enemy");

    /* No side colour: the ally tank as it is. */
    memcpy(evil, good, sizeof(good));
    px(good + 4, 10, 20, 30, 255); px(evil + 4, 10, 20, 30, 255);
    bright = lvTankSideBrightness(good, evil, 4);
    UT_ASSERT_MSG(bright == 0.0f, "nothing differs");
    lvTankRecolourCell(good, evil, 4, bright, 255, 0, 0, out);
    UT_ASSERT_MSG(memcmp(out, good, sizeof(good)) == 0, "unchanged with no side colour");

    return 0;
}
