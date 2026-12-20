/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Overview marks
 *Filename:      overview_marks.h
 *Purpose:
 *  The numbers and the arithmetic behind two marks the full
 *  screen map draws over its picture, kept here so the 3D
 *  view draws the same ones by the same rules: the respawn
 *  spotlight with the ring that closes onto the tank, and
 *  the yellow border round the picture while an item view
 *  is on. Plain arithmetic on SDL types and nothing else,
 *  so the unit tests can run it.
 *********************************************************/

#ifndef WINBOLO_OVERVIEW_MARKS_H
#define WINBOLO_OVERVIEW_MARKS_H

#include <stdbool.h>
#include <SDL3/SDL.h>

#include "ring_band.h" /* RingAnim */

/* The respawn ring. The blackout stops drawing on the frame the tank is
 * back -- the map cuts in, somewhere the player may not have been looking
 * when they died -- so a circle closes on the new square in the half second
 * after it and says where the tank is.
 *
 * The radii are in map squares rather than view pixels, so the ring opens
 * seven squares across at every rung of the zoom ladder. It closes to a little
 * wider than the tank's own square, then opens slightly and shuts again as it
 * fades out, which is what keeps it from ending on a cut. */
#define OVERVIEW_RESPAWN_RING_START_SQ 3.5f   /* radius: seven squares across */
#define OVERVIEW_RESPAWN_RING_END_SQ   0.6f   /* just outside the tank sprite */
#define OVERVIEW_RESPAWN_RING_PULSE_SQ 0.85f  /* how far the pulse reopens */
#define OVERVIEW_RESPAWN_RING_MS       550    /* the close */
#define OVERVIEW_RESPAWN_RING_PULSE_MS 200    /* the pulse, and the fade with it */
#define OVERVIEW_RESPAWN_RING_WEIGHT   6.0f   /* px of stroke, across the band */

/* The spotlight the ring arrives in: the map dark everywhere but a disc round
 * the tank, lifting over the moment after. The lit disc is wider than the ring
 * opens, so the ring is inside the light rather than crossing its edge, and it
 * opens a little further as the dark goes. Radii in map squares, like the
 * ring's. */
#define OVERVIEW_RESPAWN_DIM_MS        600  /* dark at the cut, gone by here */
#define OVERVIEW_RESPAWN_DIM_ALPHA     170  /* how dark, at the cut */
#define OVERVIEW_RESPAWN_DIM_HOLE_SQ   4.5f /* lit radius at the cut */
#define OVERVIEW_RESPAWN_DIM_OPEN_SQ   7.0f /* and where it has opened to */
#define OVERVIEW_RESPAWN_DIM_FEATHER_SQ 2.5f /* squares of soft edge */

/* The yellow both marks are drawn in: the view's one accent. */
#define OVERVIEW_MARK_RED   255
#define OVERVIEW_MARK_GREEN 205
#define OVERVIEW_MARK_BLUE  40

/* The frame drawn round the picture while an item view is on. The weight is
 * taken from the view's height so it holds up on a small screen as well as a
 * desktop one, and capped so inset + weight never passes HUD_MARGIN (8): that
 * is what keeps the runs clear of the status column on the right and the build
 * strip on the left rather than under them. */
#define OVERVIEW_ITEM_BORDER_INSET 2      /* px from the picture's edge */
#define OVERVIEW_ITEM_BORDER_DIV   240    /* view height per px of weight */
#define OVERVIEW_ITEM_BORDER_MIN   2
#define OVERVIEW_ITEM_BORDER_MAX   6      /* inset + weight stays inside HUD_MARGIN (8) */

/* The ring's two stages, from the numbers above. */
static inline RingAnim overviewRespawnRingAnim(void) {
    RingAnim ring = { OVERVIEW_RESPAWN_RING_START_SQ,
                      OVERVIEW_RESPAWN_RING_END_SQ,
                      OVERVIEW_RESPAWN_RING_PULSE_SQ,
                      OVERVIEW_RESPAWN_RING_MS,
                      OVERVIEW_RESPAWN_RING_PULSE_MS };
    return ring;
}

/* The whole effect's length: the ring's two stages outlast the dim. */
#define OVERVIEW_RESPAWN_TOTAL_MS \
    (OVERVIEW_RESPAWN_RING_MS + OVERVIEW_RESPAWN_RING_PULSE_MS)

/* The tank's state as the last frame left it, and when the respawn ring
 * started -- 0 when none is running. known is what keeps the first frame from
 * reading as a respawn: a view can come up in the middle of a game, and a
 * tank that has simply always been alive would otherwise come up as one that
 * had just come back. All zero is a view that has seen nothing yet. */
typedef struct OverviewRespawnClock {
    bool   known;
    bool   wasAlive;
    Uint64 tick;
} OverviewRespawnClock;

/* One frame's look at the tank. True on the frame it came back to life, which
 * starts the ring at now; dying again ends a ring still running. The first
 * frame records what it finds and starts nothing. */
static inline bool overviewRespawnClockStep(OverviewRespawnClock *c,
                                            bool alive, Uint64 now) {
    bool respawned;
    if (!c->known) {
        c->known    = true;
        c->wasAlive = alive;
        return false;
    }
    respawned   = alive && !c->wasAlive;
    c->wasAlive = alive;
    if (!alive) {
        c->tick = 0;
        return false;
    }
    if (!respawned) return false;
    /* 0 means none running, so a ring started at tick 0 starts at 1. */
    c->tick = now != 0 ? now : 1;
    return true;
}

/* How long the running ring has been going, false (and the clock put back to
 * none running) once the whole effect is over or when none was started. */
static inline bool overviewRespawnClockElapsed(OverviewRespawnClock *c,
                                               Uint64 now, Uint64 *elapsed) {
    Uint64 e;
    if (c->tick == 0) return false;
    e = now - c->tick;
    if (e >= OVERVIEW_RESPAWN_TOTAL_MS) {
        c->tick = 0;
        return false;
    }
    *elapsed = e;
    return true;
}

/* The spotlight after this long: the dark's alpha, the lit radius and the
 * soft edge beyond it, both in map squares. False when the dark has gone,
 * with nothing written.
 *
 * The alpha is squared down, so the dark is deepest at the cut and most of it
 * is gone by halfway -- the cue lands, then the map is handed back. The disc
 * opens as the dark fades, so the light spreads from the tank outwards rather
 * than the picture just getting brighter. */
static inline bool overviewRespawnDimAt(Uint64 elapsed, Uint8 *alpha,
                                        float *holeSq, float *featherSq) {
    float t, u;
    Uint8 a;
    if (elapsed >= OVERVIEW_RESPAWN_DIM_MS) return false;
    t = (float)elapsed / (float)OVERVIEW_RESPAWN_DIM_MS;
    u = 1.0f - t;
    a = (Uint8)((float)OVERVIEW_RESPAWN_DIM_ALPHA * u * u);
    if (a == 0) return false;
    *alpha     = a;
    *holeSq    = OVERVIEW_RESPAWN_DIM_HOLE_SQ +
                 (OVERVIEW_RESPAWN_DIM_OPEN_SQ - OVERVIEW_RESPAWN_DIM_HOLE_SQ) * t;
    *featherSq = OVERVIEW_RESPAWN_DIM_FEATHER_SQ;
    return true;
}

/* The item view's border as four filled runs inside a picture viewW by viewH
 * whose top left is (x0, y0). The top and bottom runs span the full width and
 * the sides fit between them, so the corners are covered and the rectangle
 * closes. A picture small enough for the opposite runs to meet is filled
 * solid instead. Returns the number of runs, 0 when there is no room for
 * any. */
static inline int overviewItemBorderRuns(float x0, float y0, int viewW,
                                         int viewH, SDL_FRect runs[4]) {
    int   weight = (int)SDL_roundf((float)viewH / (float)OVERVIEW_ITEM_BORDER_DIV);
    float inset  = (float)OVERVIEW_ITEM_BORDER_INSET;
    float bw     = (float)viewW - 2.0f * inset;
    float bh     = (float)viewH - 2.0f * inset;
    float x      = x0 + inset;
    float y      = y0 + inset;
    float wt, half;
    if (weight < OVERVIEW_ITEM_BORDER_MIN) weight = OVERVIEW_ITEM_BORDER_MIN;
    if (weight > OVERVIEW_ITEM_BORDER_MAX) weight = OVERVIEW_ITEM_BORDER_MAX;
    if (bw <= 0.0f || bh <= 0.0f) return 0;
    wt   = (float)weight;
    half = (bw < bh ? bw : bh) * 0.5f;
    if (wt > half) wt = half;
    runs[0].x = x;           runs[0].y = y;           runs[0].w = bw; runs[0].h = wt;
    runs[1].x = x;           runs[1].y = y + bh - wt; runs[1].w = bw; runs[1].h = wt;
    runs[2].x = x;           runs[2].y = y + wt;      runs[2].w = wt; runs[2].h = bh - 2.0f * wt;
    runs[3].x = x + bw - wt; runs[3].y = y + wt;      runs[3].w = wt; runs[3].h = bh - 2.0f * wt;
    return 4;
}

#endif /* WINBOLO_OVERVIEW_MARKS_H */
