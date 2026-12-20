/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * How a top-down view shades ground height (src/gui/sdl3/height_shade.h).
 *
 *   height_shade_light  - ground rising to the south-east faces the light
 *     and is lit, ground falling to the south-east is shaded, level ground
 *     is neither, and both strengths stop at their last level.
 *   height_shade_edges  - a contour where two squares are on different
 *     walls, a cliff where the step is over the rule, with its low side
 *     named, and the mod's default step when the rule is off.
 *   height_shade_pixel  - a one-pixel square: flat ground keeps its colour,
 *     a lit slope gets lighter, a shaded one darker, the foot of a cliff
 *     darkest.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "types.h"
#include "height_shade.h"
#include "test_harness.h"

static uint8_t *hsNew(void) {
    return (uint8_t *) calloc(HEIGHT_SHADE_SIDE * HEIGHT_SHADE_SIDE, 1);
}

static void hsSet(uint8_t *h, int x, int y, int v) {
    h[(x * HEIGHT_SHADE_SIDE) + y] = (uint8_t) v;
}

int run_height_shade_light(void) {
    uint8_t *h = hsNew();
    int      x, y;

    UT_ASSERT(h != NULL);
    UT_ASSERT(HEIGHT_SHADE_WALL == MAP_HEIGHT_PER_WALL);
    UT_ASSERT(HEIGHT_SHADE_SIDE == MAP_ARRAY_SIZE);
    UT_ASSERT(heightShadeLight(h, 100, 100) == 0);
    UT_ASSERT(heightShadeLevel(h, 100, 100) == 0);

    /* A ramp that climbs one unit a square to the east: its face looks west,
       towards the light. */
    for (x = 50; x < 80; x++) {
        for (y = 50; y < 80; y++) hsSet(h, x, y, x - 49);
    }
    UT_ASSERT_MSG(heightShadeLight(h, 60, 60) == 2, "light %d",
                  heightShadeLight(h, 60, 60));
    UT_ASSERT(heightShadeLevel(h, 60, 60) == 1);

    /* One that falls to the south: its face looks away. */
    memset(h, 0, HEIGHT_SHADE_SIDE * HEIGHT_SHADE_SIDE);
    for (x = 50; x < 80; x++) {
        for (y = 50; y < 80; y++) hsSet(h, x, y, (80 - y) * 3);
    }
    UT_ASSERT(heightShadeLight(h, 60, 60) == -6);
    UT_ASSERT(heightShadeLevel(h, 60, 60) == -3);

    /* A wall of a step either way stops at the last strength. */
    memset(h, 0, HEIGHT_SHADE_SIDE * HEIGHT_SHADE_SIDE);
    hsSet(h, 101, 100, 200);
    UT_ASSERT(heightShadeLevel(h, 100, 100) == HEIGHT_SHADE_LIGHT_LEVELS);
    UT_ASSERT(heightShadeLevel(h, 102, 100) == -HEIGHT_SHADE_DARK_LEVELS);

    /* The map's corners read their own square for the neighbour that is not
       there. */
    UT_ASSERT(heightShadeLight(h, 0, 0) == 0);
    UT_ASSERT(heightShadeLight(h, 255, 255) == 0);

    free(h);
    return 0;
}

int run_height_shade_edges(void) {
    UT_ASSERT(heightShadeEdge(0, 0, 0) == HEIGHT_SHADE_EDGE_NONE);
    UT_ASSERT(heightShadeEdge(3, 7, 6) == HEIGHT_SHADE_EDGE_NONE);
    UT_ASSERT(heightShadeEdge(7, 8, 6) == HEIGHT_SHADE_EDGE_CONTOUR);
    UT_ASSERT(heightShadeEdge(16, 15, 6) == HEIGHT_SHADE_EDGE_CONTOUR);
    UT_ASSERT(heightShadeEdge(2, 9, 6) == HEIGHT_SHADE_EDGE_CLIFF_LOW);
    UT_ASSERT(heightShadeEdge(9, 2, 6) == HEIGHT_SHADE_EDGE_CLIFF_HIGH);
    /* A step of exactly the rule can be crossed. */
    UT_ASSERT(heightShadeEdge(2, 8, 6) == HEIGHT_SHADE_EDGE_CONTOUR);
    /* The rule decides, not the default... */
    UT_ASSERT(heightShadeEdge(0, 12, 16) == HEIGHT_SHADE_EDGE_CONTOUR);
    UT_ASSERT(heightShadeEdge(0, 3, 2) == HEIGHT_SHADE_EDGE_CLIFF_LOW);
    /* ...and with the rule off the mod's default does. */
    UT_ASSERT(heightShadeStep(0) == HEIGHT_SHADE_DEFAULT_STEP);
    UT_ASSERT(heightShadeEdge(0, HEIGHT_SHADE_DEFAULT_STEP + 1, 0) ==
              HEIGHT_SHADE_EDGE_CLIFF_LOW);
    return 0;
}

int run_height_shade_pixel(void) {
    uint8_t *h = hsNew();
    uint8_t  r, g, b;
    int      x, y;

    UT_ASSERT(h != NULL);

    /* No heights at all, and level ground: the colour that came. */
    r = 100; g = 150; b = 50;
    heightShadePixel(NULL, 0, 10, 10, &r, &g, &b);
    UT_ASSERT(r == 100 && g == 150 && b == 50);
    heightShadePixel(h, 0, 10, 10, &r, &g, &b);
    UT_ASSERT(r == 100 && g == 150 && b == 50);
    /* A plateau away from its edges is level too. */
    for (x = 40; x < 60; x++) {
        for (y = 40; y < 60; y++) hsSet(h, x, y, 12);
    }
    heightShadePixel(h, 0, 50, 50, &r, &g, &b);
    UT_ASSERT(r == 100 && g == 150 && b == 50);

    /* A gentle slope within one wall: lit climbing east, shaded falling
       east, no contour. */
    memset(h, 0, HEIGHT_SHADE_SIDE * HEIGHT_SHADE_SIDE);
    for (x = 100; x < 104; x++) {
        for (y = 90; y < 110; y++) hsSet(h, x, y, x - 99);
    }
    for (x = 104; x < 108; x++) {
        for (y = 90; y < 110; y++) hsSet(h, x, y, 108 - x);
    }
    r = 100; g = 150; b = 50;
    heightShadePixel(h, 0, 101, 100, &r, &g, &b);
    UT_ASSERT_MSG(r > 100 && g > 150 && b > 50, "lit came out %d,%d,%d", r, g, b);
    r = 100; g = 150; b = 50;
    heightShadePixel(h, 0, 106, 100, &r, &g, &b);
    UT_ASSERT_MSG(r < 100 && g < 150 && b < 50, "shaded came out %d,%d,%d", r, g, b);

    /* The square at the foot of a cliff is the darkest thing there is, and
       the square on top of it is not marked as the foot. */
    memset(h, 0, HEIGHT_SHADE_SIDE * HEIGHT_SHADE_SIDE);
    for (x = 120; x < 130; x++) {
        for (y = 120; y < 130; y++) hsSet(h, x, y, 40);
    }
    r = 100; g = 150; b = 50;
    heightShadePixel(h, 0, 130, 125, &r, &g, &b);
    UT_ASSERT_MSG(r < 40 && g < 60 && b < 20, "the foot came out %d,%d,%d", r, g, b);
    r = 100; g = 150; b = 50;
    heightShadePixel(h, 0, 125, 125, &r, &g, &b);
    UT_ASSERT(r == 100 && g == 150 && b == 50);

    free(h);
    return 0;
}
