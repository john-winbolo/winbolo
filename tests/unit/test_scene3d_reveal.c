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
 * at, light running out from the square a block is looked
 * out of, the longest a square waits, every square settling
 * exactly at its end, the lit map handed to the drawer and
 * the front of the light in it.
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
    /* Coming in is slow enough to be seen. */
    UT_ASSERT(SCENE3D_REVEAL_IN_SECS >= 0.5f);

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

/* Steps until nothing moves, at most `seconds`, noting when each square of
 * the w by h block at (x0, y0) first brightens; -1 for never. */
static float runNoting(Scene3dReveal *r, float seconds, int x0, int y0, int w,
                      int h, float *started) {
    float t = 0.0f;
    int i;
    for (i = 0; i < w * h; i++) started[i] = -1.0f;
    while (scene3dRevealMoving(r) && t < seconds) {
        scene3dRevealStep(r, FRAME);
        t += FRAME;
        for (i = 0; i < w * h; i++) {
            if (started[i] < 0.0f &&
                scene3dRevealLitAt(r, x0 + i % w, y0 + i / w) > 0.0f) {
                started[i] = t;
            }
        }
    }
    return t;
}

/* Ground that comes into sight lights from the square its block is looked
 * out of outwards: the light crosses ground already lit at once and the rest
 * at SCENE3D_REVEAL_SPREAD squares a second, so a square starts once the
 * light has crossed the dark between it and that square, and all of it ends
 * lit. */
int run_scene3d_reveal_spread(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    float started[12 * 11];
    float t;
    int x, y;

    UT_ASSERT(om != NULL && r != NULL);
    /* Lit already: x 100..104 of row 80, looked out of from x 100. */
    liveBlock(om, 100, 80, 104, 80, 100, 80);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);

    /* Further along the row: x 105..116 come into sight. The light crosses
     * the lit squares at once, so the first new square starts when it has
     * crossed half of that square, and each further one a square later. */
    for (x = 105; x <= 116; x++) om->flags[x][80] = LIVE;
    om->live[0].right = 116;
    scene3dRevealAim(r, om);
    t = runNoting(r, 5.0f, 105, 80, 12, 1, started);
    UT_ASSERT(t < 5.0f);
    for (x = 0; x < 12; x++) {
        float due = ((float)x + 0.5f) / SCENE3D_REVEAL_SPREAD;
        UT_ASSERT_MSG(started[x] > due - 1e-4f &&
                          started[x] < due + 2.0f * FRAME + 1e-4f,
                      "square %d started at %f, due at %f", x,
                      (double)started[x], (double)due);
        if (x > 0) UT_ASSERT(started[x] >= started[x - 1]);
    }
    for (x = 100; x <= 116; x++) {
        UT_ASSERT(scene3dRevealLitAt(r, x, 80) == 1.0f);
    }
    /* Along the row the light has reached, nearer squares are always at
     * least as lit as further ones. */
    for (x = 105; x <= 116; x++) om->flags[x][80] = 0;
    om->live[0].right = 104;
    scene3dRevealAim(r, om);
    runOut(r, 3.0f);
    for (x = 105; x <= 116; x++) om->flags[x][80] = LIVE;
    om->live[0].right = 116;
    scene3dRevealAim(r, om);
    for (t = 0.0f; t < 1.5f; t += FRAME) {
        scene3dRevealStep(r, FRAME);
        for (x = 106; x <= 116; x++) {
            UT_ASSERT(scene3dRevealLitAt(r, x, 80) <=
                      scene3dRevealLitAt(r, x - 1, 80));
        }
    }

    /* Round a corner: a field north of the lit row comes into sight, x
     * 100..111 and rows 70..79. It lights from the block's square at x 100
     * outwards, not from the lit row it lies along: the far end of the
     * field's first row, beside the lit row, starts well after the near end,
     * and each square starts no sooner than the squares between it and the
     * block's square. */
    scene3dRevealReset(r);
    om->liveCount = 0;
    memset(om->flags, 0, sizeof(om->flags));
    liveBlock(om, 100, 80, 111, 80, 100, 80);
    scene3dRevealAim(r, om);
    liveBlock(om, 100, 70, 111, 79, 100, 80);
    om->liveCount = 1;
    om->live[0].top = 70;
    scene3dRevealAim(r, om);
    t = runNoting(r, 5.0f, 100, 70, 12, 10, started);
    UT_ASSERT(t < 5.0f);
#define STARTED(px, py) started[((py) - 70) * 12 + ((px) - 100)]
    UT_ASSERT(STARTED(100, 79) > 0.0f &&
              STARTED(100, 79) < 1.0f / SCENE3D_REVEAL_SPREAD + 2.0f * FRAME);
    UT_ASSERT_MSG(STARTED(111, 79) > STARTED(100, 79) + 0.15f,
                  "far end of the first row at %f, near end at %f",
                  (double)STARTED(111, 79), (double)STARTED(100, 79));
    UT_ASSERT(STARTED(100, 70) > STARTED(100, 75));
    UT_ASSERT(STARTED(100, 75) > STARTED(100, 79));
    UT_ASSERT(STARTED(106, 74) > STARTED(103, 77));
    /* About ten squares out, straight up: a second at
     * SCENE3D_REVEAL_SPREAD. */
    UT_ASSERT_MSG(fabsf(STARTED(100, 70) - 9.5f / SCENE3D_REVEAL_SPREAD) <
                      3.0f * FRAME,
                  "ten squares out at %f", (double)STARTED(100, 70));
#undef STARTED
    for (x = 100; x <= 111; x++) {
        for (y = 70; y <= 80; y++) {
            UT_ASSERT(scene3dRevealLitAt(r, x, y) == 1.0f);
        }
    }

    free(r);
    free(om);
    return 0;
}

/* No square waits longer than SCENE3D_REVEAL_WAIT_SECS, however much dark
 * lies between it and the square its block is looked out of; with no block
 * to look out of, ground in sight starts at once. */
int run_scene3d_reveal_waits(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    float started[9];
    float t;
    int x, y;

    UT_ASSERT(om != NULL && r != NULL);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);
    /* A block looked out of a square that is not in sight itself. */
    liveBlock(om, 140, 140, 143, 143, 141, 141);
    om->flags[141][141] |= OVERVIEW_F_HIDDEN;
    /* Thirty squares away, a patch that comes into sight with it: dark all
     * the way. */
    for (x = 170; x <= 172; x++) {
        for (y = 170; y <= 172; y++) om->flags[x][y] = LIVE;
    }
    scene3dRevealAim(r, om);
    t = runNoting(r, 5.0f, 170, 170, 3, 3, started);
    UT_ASSERT(t < 5.0f);
    for (x = 0; x < 9; x++) {
        UT_ASSERT_MSG(started[x] >= SCENE3D_REVEAL_WAIT_SECS - 1e-3f &&
                          started[x] <= SCENE3D_REVEAL_WAIT_SECS + 2.0f * FRAME,
                      "square %d started at %f", x, (double)started[x]);
    }
    for (x = 170; x <= 172; x++) {
        for (y = 170; y <= 172; y++) {
            UT_ASSERT(scene3dRevealLitAt(r, x, y) == 1.0f);
        }
    }
    UT_ASSERT(scene3dRevealLitAt(r, 140, 140) == 1.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 141, 141) == 0.0f);

    /* No block at all: a patch that comes into sight starts on the first
     * step. */
    scene3dRevealReset(r);
    memset(om->flags, 0, sizeof(om->flags));
    om->liveCount = 0;
    scene3dRevealAim(r, om);
    for (x = 200; x <= 202; x++) {
        for (y = 200; y <= 202; y++) om->flags[x][y] = LIVE;
    }
    scene3dRevealAim(r, om);
    runNoting(r, 5.0f, 200, 200, 3, 3, started);
    for (x = 0; x < 9; x++) UT_ASSERT(about(started[x], FRAME));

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
            /* No front anywhere: nothing is on its way into sight. */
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

/* The front of the light, in the lit map's blue (255 less its brightness):
 * on the squares the light has just reached as it runs out into ground
 * coming into sight, brightest near the leading edge and fading behind it,
 * gone once a square is lit; never on ground going out of sight, never on
 * ground put straight in sight by the first aim, and faint where the light
 * crossed little dark to reach a square. */
int run_scene3d_reveal_front(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    uint8_t *rgba = (uint8_t *)malloc(256 * 256 * 4);
    float t;
    int x, best = -1, bestFront = 0, seen = 0;

#define FRONT(px, py) (255 - (int)rgba[((size_t)(py) * 256 + (size_t)(px)) * 4 + 2])

    UT_ASSERT(om != NULL && r != NULL && rgba != NULL);
    /* The whole row in sight from the start: no front. */
    liveBlock(om, 100, 80, 130, 80, 100, 80);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealTexels(r, rgba));
    for (x = 95; x <= 135; x++) UT_ASSERT(FRONT(x, 80) == 0);

    /* Out of sight past x 104: going out has no front. */
    for (x = 105; x <= 130; x++) om->flags[x][80] = 0;
    om->live[0].right = 104;
    scene3dRevealAim(r, om);
    for (t = 0.0f; t < 1.0f; t += FRAME) {
        scene3dRevealStep(r, FRAME);
        scene3dRevealTexels(r, rgba);
        for (x = 105; x <= 130; x++) UT_ASSERT(FRONT(x, 80) == 0);
    }

    /* And back into sight: a front runs out along the row. Part way, the
     * brightest square is ahead of the squares already lit and behind the
     * squares not reached, and squares well behind it have none left. */
    for (x = 105; x <= 130; x++) om->flags[x][80] = LIVE;
    om->live[0].right = 130;
    scene3dRevealAim(r, om);
    for (t = 0.0f; t < 1.4f; t += FRAME) {
        scene3dRevealStep(r, FRAME);
        scene3dRevealTexels(r, rgba);
    }
    for (x = 105; x <= 130; x++) {
        if (FRONT(x, 80) > bestFront) {
            bestFront = FRONT(x, 80);
            best = x;
        }
    }
    UT_ASSERT_MSG(best > 108 && best < 125, "brightest at %d", best);
    UT_ASSERT(bestFront > 128);
    UT_ASSERT(scene3dRevealLitAt(r, best + 3, 80) == 0.0f);
    UT_ASSERT(FRONT(best + 3, 80) == 0);
    UT_ASSERT(FRONT(best - 6, 80) < bestFront / 3);
    for (x = best + 1; x <= best + 3; x++) {
        UT_ASSERT(FRONT(x, 80) <= FRONT(x - 1, 80) || FRONT(x, 80) == 0);
    }
    /* It moves out as time goes on, and is gone once all of it is lit. */
    for (t = 0.0f; t < 0.3f; t += FRAME) {
        scene3dRevealStep(r, FRAME);
        scene3dRevealTexels(r, rgba);
    }
    for (x = best + 1; x <= 130; x++) {
        if (FRONT(x, 80) > FRONT(best, 80)) seen = 1;
    }
    UT_ASSERT(seen);
    runOut(r, 5.0f);
    scene3dRevealTexels(r, rgba);
    for (x = 95; x <= 135; x++) UT_ASSERT(FRONT(x, 80) == 0);

    /* Beside lit ground, with no dark to cross: the square next to the lit
     * row on the far side of the block's square is reached at once and has
     * only a faint front. */
    om->flags[99][80] = LIVE;
    om->live[0].left = 99;
    scene3dRevealAim(r, om);
    bestFront = 0;
    for (t = 0.0f; t < 1.0f; t += FRAME) {
        scene3dRevealStep(r, FRAME);
        scene3dRevealTexels(r, rgba);
        if (FRONT(99, 80) > bestFront) bestFront = FRONT(99, 80);
    }
    UT_ASSERT_MSG(bestFront > 0 && bestFront < 128, "front beside lit ground %d",
                  bestFront);

#undef FRONT
    free(rgba);
    free(r);
    free(om);
    return 0;
}

/* Settling outside some squares puts every square outside them at its end at
 * once and leaves those inside on their way: what a view kept to a window
 * does with the squares a scroll brings into its map
 * (scene3dRevealSettleOutside). */
int run_scene3d_reveal_settle_outside(void) {
    OverviewMap *om = makeMap();
    Scene3dReveal *r = (Scene3dReveal *)malloc(sizeof(*r));
    int x, y;

    UT_ASSERT(om != NULL && r != NULL);
    liveBlock(om, 10, 10, 20, 20, 15, 15);
    scene3dRevealReset(r);
    scene3dRevealAim(r, om);
    UT_ASSERT(!scene3dRevealMoving(r));

    /* The block moves five squares east, as a window scrolled five squares
       takes five new columns in and leaves five out. One square in both,
       (18, 15), goes out of sight at the same aim. */
    for (x = 10; x <= 20; x++) {
        for (y = 10; y <= 20; y++) om->flags[x][y] = 0;
    }
    om->liveCount = 0;
    liveBlock(om, 15, 10, 25, 20, 20, 15);
    om->flags[18][15] = LIVE | OVERVIEW_F_HIDDEN;
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealMoving(r));
    /* Outside the squares both blocks cover, 15..20 across: the columns
       brought in are lit and the columns left out are dark, at once. */
    scene3dRevealSettleOutside(r, 15, 10, 20, 20);
    for (y = 10; y <= 20; y++) {
        for (x = 21; x <= 25; x++) UT_ASSERT(scene3dRevealLitAt(r, x, y) == 1.0f);
        for (x = 10; x <= 14; x++) UT_ASSERT(scene3dRevealLitAt(r, x, y) == 0.0f);
    }
    /* The square in both is still on its way out of sight, and gets there. */
    UT_ASSERT(scene3dRevealMoving(r));
    UT_ASSERT(scene3dRevealLitAt(r, 18, 15) == 1.0f);
    UT_ASSERT(scene3dRevealStep(r, FRAME));
    UT_ASSERT(scene3dRevealLitAt(r, 18, 15) < 1.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 18, 15) > 0.0f);
    UT_ASSERT(runOut(r, 5.0f) < 5.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 18, 15) == 0.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 22, 15) == 1.0f);

    /* With no squares inside, every square is settled. */
    om->flags[18][15] = LIVE;
    om->flags[30][15] = LIVE;
    scene3dRevealAim(r, om);
    UT_ASSERT(scene3dRevealMoving(r));
    scene3dRevealSettleOutside(r, 0, 0, -1, -1);
    UT_ASSERT(!scene3dRevealMoving(r));
    UT_ASSERT(scene3dRevealLitAt(r, 18, 15) == 1.0f);
    UT_ASSERT(scene3dRevealLitAt(r, 30, 15) == 1.0f);
    /* And with nothing on its way it does nothing. */
    scene3dRevealSettleOutside(r, 0, 0, -1, -1);
    UT_ASSERT(!scene3dRevealMoving(r));

    free(r);
    free(om);
    return 0;
}
