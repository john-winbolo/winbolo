/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scenario Panel Arrows
 *Filename:      scenario_panel_arrow.h
 *Purpose:
 *  The arithmetic behind the panel's rose, needle and
 *  needle_to primitives, which the client turns to match its
 *  view rather than drawing north at the top.
 *
 *  Angles are radians clockwise from map north, the top of
 *  the map. A view's yaw is the way it looks along the
 *  ground in the same terms: 0 for the classic view, which
 *  is always north-up. A screen angle is radians clockwise
 *  from straight up the screen, with screen y running down.
 *
 *  Header only and plain C with no renderer, so every
 *  frontend that draws the panel picks it up with the
 *  drawer, and the unit tests run it directly.
 *********************************************************/
#ifndef SCENARIO_PANEL_ARROW_H
#define SCENARIO_PANEL_ARROW_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "scenario_panel.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCN_ARROW_PI 3.14159265358979323846f

/* Closer than this to a needle_to's target, in world units, the needle has
 * no way worth showing and is not drawn: half a map square. */
#define SCN_ARROW_HERE ((float)SCN_PANEL_WORLD_PER_SQUARE * 0.5f)

/* An angle brought into -pi..pi. */
static inline float scnArrowWrap(float a) {
    const float turn = 2.0f * SCN_ARROW_PI;
    a = fmodf(a, turn);
    if (a > SCN_ARROW_PI)   a -= turn;
    if (a <= -SCN_ARROW_PI) a += turn;
    return a;
}

/* A needle's bearing byte as radians clockwise from north. */
static inline float scnArrowBearingRadians(uint8_t bearing) {
    return (float)bearing * (2.0f * SCN_ARROW_PI) /
           (float)SCN_PANEL_BEARING_STEPS;
}

/* The way from one place to another, both in world units with y running
 * south, as radians clockwise from north. False, with *bearing left alone,
 * when the two are closer than SCN_ARROW_HERE. */
static inline bool scnArrowBearingTo(float fromX, float fromY, float toX,
                                     float toY, float *bearing) {
    float dx = toX - fromX;
    float dy = toY - fromY;
    if (dx * dx + dy * dy < SCN_ARROW_HERE * SCN_ARROW_HERE) return false;
    if (bearing != NULL) *bearing = atan2f(dx, -dy);
    return true;
}

/* Where a way along the ground, `bearing` radians clockwise from north,
 * lies on the screen of a view looking along `yaw`: radians clockwise from
 * straight up the screen, in -pi..pi. */
static inline float scnArrowScreenAngle(float bearing, float yaw) {
    return scnArrowWrap(bearing - yaw);
}

/* The point `reach` out from (cx, cy) towards a screen angle, screen y
 * running down. */
static inline void scnArrowPoint(float cx, float cy, float reach,
                                 float screenAngle, float *x, float *y) {
    if (x != NULL) *x = cx + reach * sinf(screenAngle);
    if (y != NULL) *y = cy - reach * cosf(screenAngle);
}

/* One needle_to's target, for a frontend that wants to show the same place
 * some other way as well: the world point and the colour it was drawn in. */
typedef struct ScnPanelNeedleTarget {
    uint16_t wx, wy;
    uint8_t  colour;
} ScnPanelNeedleTarget;

/* The needle_to targets in a list, in list order, up to max of them.
 * Answers how many were written. A NULL list, or a NULL out with max above
 * 0, answers 0. */
static inline int scnPanelNeedleTargets(const ScnPanelList *list,
                                        ScnPanelNeedleTarget *out, int max) {
    int n = 0;
    int i;
    if (list == NULL || out == NULL) return 0;
    for (i = 0; i < (int)list->count && n < max; i++) {
        const ScnPanelItem *it = &list->items[i];
        if (it->op != SCN_PANEL_OP_NEEDLE_TO) continue;
        out[n].wx     = it->u.needleTo.wx;
        out[n].wy     = it->u.needleTo.wy;
        out[n].colour = it->u.needleTo.colour;
        n++;
    }
    return n;
}

#ifdef __cplusplus
}
#endif

#endif /* SCENARIO_PANEL_ARROW_H */
