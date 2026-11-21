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
 * How lit the 3D view draws each square over time
 * (scene3d_reveal.c): the rates squares brighten and dim
 * at, light running out from lit squares, squares cut off
 * from it, every square settling exactly at its end, and
 * the lit map handed to the drawer.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "overview_types.h"
#include "scene3d/scene3d_reveal.h"

#define LIVE (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)
/* A sixtieth of a second, a frame at 60 a second. */
#define FRAME (1.0f / 60.0f)

static int about(float a, float b) { return fabsf(a - b) < 1e-4f; }

/* A map memory of grass, all of it seen and none of it in sight. */
static OverviewMap *makeMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    if (om == NULL) return NULL;
    memset(om->tile, GRASS, sizeof(om->tile));
    return om;
}

/* Puts squares x0..x1, y0..y1 in sight, as a block looked out of (ox, oy). */
static void liveBlock(OverviewMap *om, int x0, int y0, int x1, int y1, int ox,
                      int oy) {
    int x, y;
    OverviewRect *r = &om->live[om->liveCount++];
    memset(r, 0, sizeof(*r));
    r->left = x0;
    r->top = y0;
    r->right = x1;
    r->bottom = y1;
    r->alpha = 255;
    r->originX = (BYTE)ox;
    r->originY = (BYTE)oy;
    for (x = x0; x <= x1; x++) {
        for (y = y0; y <= y1; y++) om->flags[x][y] = LIVE;
    }
}

/* Steps until nothing moves, at most `seconds`; the time it took. */
static float runOut(Scene3dReveal *r, float seconds) {
    float t = 0.0f;
    while (scene3dRevealMoving(r) && t < seconds) {
        scene3dRevealStep(r, FRAME);
        t += FRAME;
    }
    return t;
}

/* The first aim puts every square where it is at once; after that a change
 * moves, ends exactly at 0 or 1, and then steps do nothing. */
int run_scene3d_reveal_settles(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    int x, y;

    UT_ASSERT(om != NULL && r != NULL);
    liveBlock(om, 10, 10, 20, 20, 15, 15);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);
    UT_ASSERT(!scene3dRevealMoving(r));
    UT_ASSERT(!scene3dRevealStep(r, FRAME));
    UT_ASSERT(scene3dRevealLitAt(r, 15, 15) == 1.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 9, 15) == 0.0f);
    UT_ASSERT(scene3dRevealLitAt(r, -1, 0) == 1.0f);

    /* The block moves five squares east. */
    for (x = 10; x <= 20; x++) {
        for (y = 10; y <= 20; y++) om->flags[x][y] = 0;
    }
    om->liveCount = 0;
    liveBlock(om, 15, 10, 25, 20, 20, 15);
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealMoving(r));
    UT_ASSERT(scene3dRevealStep(r, FRAME));
    UT_ASSERT(runOut(r, 5.0f) < 5.0f);
    for (x = 0; x < 40; x++) {
        for (y = 0; y < 40; y++) {
            float want = (x >= 15 && x <= 25 && y >= 10 && y <= 20) ? 1.0f
                                                                    : 0.0f;
            UT_ASSERT(scene3dRevealLitAt(r, x, y) == want);
        }
    }
    UT_ASSERT(!scene3dRevealStep(r, FRAME));
    /* Aiming again at the same thing starts nothing. */
    scene3dRevealAim(r, om);
    UT_ASSERT(!scene3dRevealMoving(r));

    /* Settling puts a change at its end at once. */
    om->flags[22][15] = LIVE | OVERVIEW_F_HIDDEN;
    om->flags[30][15] = LIVE;
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealMoving(r));
    scene3dRevealSettle(r);
    UT_ASSERT(!scene3dRevealMoving(r));
    UT_ASSERT(scene3dRevealLitAt(r, 22, 15) == 0.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 30, 15) == 1.0f);

    free(r);
    free(om);
    return 0;
}

/* A square brightens over SCENE3D_REVEAL_IN_SECS and dims over
 * SCENE3D_REVEAL_OUT_SECS, at an even rate; one step takes at most
 * SCENE3D_REVEAL_STEP_MAX. */
int run_scene3d_reveal_rates(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    float t;

    UT_ASSERT(om != NULL && r != NULL);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);

    /* A single square comes into sight, the one its block is looked out
     * of, so it needs no light from beside it. */
    liveBlock(om, 50, 50, 50, 50, 50, 50);
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealStep(r, 0.05f));
    UT_ASSERT(about(scene3dRevealLitAt(r, 50, 50), 0.05f / SCENE3D_REVEAL_IN_SECS));
    UT_ASSERT(scene3dRevealStep(r, 0.05f));
    UT_ASSERT(about(scene3dRevealLitAt(r, 50, 50), 0.10f / SCENE3D_REVEAL_IN_SECS));
    /* A long frame counts as SCENE3D_REVEAL_STEP_MAX. */
    UT_ASSERT(scene3dRevealStep(r, 1.0f));
    UT_ASSERT(about(scene3dRevealLitAt(r, 50, 50),
                   (0.10f + SCENE3D_REVEAL_STEP_MAX) / SCENE3D_REVEAL_IN_SECS));
    t = 0.10f + SCENE3D_REVEAL_STEP_MAX + runOut(r, 2.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 50, 50) == 1.0f);
    UT_ASSERT(t >= SCENE3D_REVEAL_IN_SECS - 1e-3f &&
              t <= SCENE3D_REVEAL_IN_SECS + FRAME + 1e-3f);
    /* Nothing else moved. */
    UT_ASSERT(scene3dRevealLitAt(r, 51, 50) == 0.0f);

    /* And out of sight again. */
    om->flags[50][50] = 0;
    om->liveCount = 0;
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealStep(r, 0.1f));
    UT_ASSERT(about(scene3dRevealLitAt(r, 50, 50),
                   1.0f - 0.1f / SCENE3D_REVEAL_OUT_SECS));
    t = 0.1f + runOut(r, 2.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 50, 50) == 0.0f);
    UT_ASSERT(t >= SCENE3D_REVEAL_OUT_SECS - 1e-3f &&
              t <= SCENE3D_REVEAL_OUT_SECS + FRAME + 1e-3f);
    /* Going out is slower than coming in. */
    UT_ASSERT(SCENE3D_REVEAL_OUT_SECS > SCENE3D_REVEAL_IN_SECS);

    /* A hidden square inside a live block is out of sight. */
    liveBlock(om, 60, 60, 62, 62, 61, 61);
    om->flags[62][62] |= OVERVIEW_F_HIDDEN;
    scene3dRevealAim(r, om);
    runOut(r, 3.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 61, 61) == 1.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 62, 62) == 0.0f);

    free(r);
    free(om);
    return 0;
}

/* Ground that opens up beside lit ground lights from that side outwards: the
 * square beside the lit ground starts at once, each square further out later,
 * at SCENE3D_REVEAL_SPREAD squares a second, and all of it ends lit. */
int run_scene3d_reveal_spread(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    float started[12];
    float t = 0.0f;
    int x;

    UT_ASSERT(om != NULL && r != NULL);
    /* Lit already: x 100..104 of row 80, looked out of from x 100. */
    liveBlock(om, 100, 80, 104, 80, 100, 80);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);

    /* Round the corner: x 105..116 of the same row come into sight. */
    for (x = 105; x <= 116; x++) om->flags[x][80] = LIVE;
    om->live[0].right = 116;
    scene3dRevealAim(r, om);
    for (x = 0; x < 12; x++) started[x] = -1.0f;
    while (scene3dRevealMoving(r) && t < 5.0f) {
        scene3dRevealStep(r, FRAME);
        t += FRAME;
        for (x = 0; x < 12; x++) {
            if (started[x] < 0.0f && scene3dRevealLitAt(r, 105 + x, 80) > 0.0f) {
                started[x] = t;
            }
        }
    }
    UT_ASSERT(t < 5.0f);
    /* The square beside the lit ground starts on the first step. */
    UT_ASSERT(about(started[0], FRAME));
    for (x = 1; x < 12; x++) {
        float gap = started[x] - started[x - 1];
        UT_ASSERT_MSG(started[x] > started[x - 1], "square %d started at %f",
                      x, (double)started[x]);
        /* Steps are whole frames, so a square starts on the frame after the
         * light would reach it, now and then one more. */
        UT_ASSERT_MSG(gap < 1.0f / SCENE3D_REVEAL_SPREAD + 2.0f * FRAME + 1e-4f,
                      "square %d gap %f", x, (double)gap);
    }
    /* Across the eleven squares light runs at SCENE3D_REVEAL_SPREAD squares a
     * second, give or take that frame. */
    {
        float each = (started[11] - started[0]) / 11.0f;
        UT_ASSERT_MSG(each > 1.0f / SCENE3D_REVEAL_SPREAD - 1e-4f &&
                          each < 1.0f / SCENE3D_REVEAL_SPREAD + FRAME + 1e-4f,
                      "a square every %f s", (double)each);
    }
    for (x = 100; x <= 116; x++) {
        UT_ASSERT(scene3dRevealLitAt(r, x, 80) == 1.0f);
    }
    /* Along the row the light has reached, nearer squares are always at
     * least as lit as further ones. */
    for (x = 105; x <= 116; x++) {
        om->flags[x][80] = 0;
    }
    om->live[0].right = 104;
    scene3dRevealAim(r, om);
    runOut(r, 3.0f);
    for (x = 105; x <= 116; x++) om->flags[x][80] = LIVE;
    om->live[0].right = 116;
    scene3dRevealAim(r, om);
    for (t = 0.0f; t < 0.4f; t += FRAME) {
        scene3dRevealStep(r, FRAME);
        for (x = 106; x <= 116; x++) {
            UT_ASSERT(scene3dRevealLitAt(r, x, 80) <=
                      scene3dRevealLitAt(r, x - 1, 80));
        }
    }

    free(r);
    free(om);
    return 0;
}

/* Ground in sight that no light can reach - nothing lit beside it and not
 * the square its block is looked out of - waits SCENE3D_REVEAL_WAIT_SECS and
 * then brightens by itself, so nothing waits for ever. */
int run_scene3d_reveal_waits(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    float t = 0.0f, first = -1.0f;
    int x, y;

    UT_ASSERT(om != NULL && r != NULL);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);
    /* A block looked out of a square that is not in sight itself. */
    liveBlock(om, 140, 140, 143, 143, 141, 141);
    om->flags[141][141] |= OVERVIEW_F_HIDDEN;
    /* Away from it, a patch that nothing lights. */
    for (x = 150; x <= 152; x++) {
        for (y = 150; y <= 152; y++) om->flags[x][y] = LIVE;
    }
    scene3dRevealAim(r, om);
    while (scene3dRevealMoving(r) && t < 5.0f) {
        scene3dRevealStep(r, FRAME);
        t += FRAME;
        if (first < 0.0f && scene3dRevealLitAt(r, 151, 151) > 0.0f) first = t;
    }
    UT_ASSERT(t < 5.0f);
    UT_ASSERT(first >= SCENE3D_REVEAL_WAIT_SECS - 1e-3f &&
              first <= SCENE3D_REVEAL_WAIT_SECS + 2.0f * FRAME + 1e-3f);
    for (x = 150; x <= 152; x++) {
        for (y = 150; y <= 152; y++) {
            UT_ASSERT(scene3dRevealLitAt(r, x, y) == 1.0f);
        }
    }
    UT_ASSERT(scene3dRevealLitAt(r, 140, 140) == 1.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 141, 141) == 0.0f);

    free(r);
    free(om);
    return 0;
}

/* The lit map: every texel after a reset, then only what changed and the
 * ring round it; red the share lit round a square, squares never seen left
 * out of it, and green the square's own. */
int run_scene3d_reveal_texels(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    uint8_t *rgba = (uint8_t *)malloc(256 * 256 * 4);
    const uint8_t *t;
    int x, y;

#define TEXEL(px, py) (rgba + ((size_t)(py) * 256 + (size_t)(px)) * 4)

    UT_ASSERT(om != NULL && r != NULL && rgba != NULL);
    liveBlock(om, 30, 30, 60, 60, 45, 45);
    /* A strip never seen, west of the block. */
    for (y = 0; y < 256; y++) om->tile[20][y] = OVERVIEW_UNSEEN;
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);
    memset(rgba, 7, 256 * 256 * 4);
    UT_ASSERT(scene3dRevealTexels(r, rgba));
    /* Every texel written. */
    for (x = 0; x < 256; x++) {
        for (y = 0; y < 256; y++) {
            t = TEXEL(x, y);
            UT_ASSERT(t[2] == 255 && t[3] == 255);
        }
    }
    UT_ASSERT(!scene3dRevealTexels(r, rgba));

    /* Deep in the block, and far outside it. */
    t = TEXEL(45, 45);
    UT_ASSERT(t[0] == 255 && t[1] == 255);
    t = TEXEL(100, 100);
    UT_ASSERT(t[0] == 0 && t[1] == 0);
    /* On the block's west edge about half the ground round it is lit, and
     * the square is lit itself; the square beside it outside is not, though
     * some of the ground round it is. */
    t = TEXEL(30, 45);
    UT_ASSERT(t[1] == 255 && t[0] > 140 && t[0] < 230);
    t = TEXEL(29, 45);
    UT_ASSERT(t[1] == 0 && t[0] > 25 && t[0] < 128);
    /* Three squares out it no longer reaches. */
    t = TEXEL(26, 45);
    UT_ASSERT(t[0] == 0);
    /* The strip never seen reads lit, and counts for nothing round it: the
     * square beside it reads as the squares round it that were seen. */
    t = TEXEL(20, 45);
    UT_ASSERT(t[1] == 255 && t[0] == 0);

    /* One square changes: its texel and those within reach are written, and
     * nothing further off. */
    memset(rgba, 7, 256 * 256 * 4);
    om->flags[45][45] |= OVERVIEW_F_HIDDEN;
    scene3dRevealAim(r, om);
    scene3dRevealStep(r, 0.1f);
    UT_ASSERT(scene3dRevealTexels(r, rgba));
    t = TEXEL(45, 45);
    UT_ASSERT(t[1] < 255 && t[1] > 0 && t[0] < 255);
    t = TEXEL(45 + SCENE3D_REVEAL_SOFT_SQUARES, 45);
    UT_ASSERT(t[3] == 255);
    t = TEXEL(45 + SCENE3D_REVEAL_SOFT_SQUARES + 1, 45);
    UT_ASSERT(t[3] == 7);
    t = TEXEL(45, 45 - SCENE3D_REVEAL_SOFT_SQUARES - 1);
    UT_ASSERT(t[3] == 7);

#undef TEXEL
    free(rgba);
    free(r);
    free(om);
    return 0;
}
