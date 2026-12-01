/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_tank_recolour.h - the log viewer's tanks in a skin's own art.
 *
 * With team colours on, the viewer draws each team's tanks in the team's
 * colour, one row of a tank sheet per palette entry (lv_team_sprite.h).
 * data/tanks.bmp and data/boats.bmp are those sheets for the built-in art.
 * A skin draws only three tanks: the player's own (tank_self), an ally's
 * (tank_good) and an enemy's (tank_evil), and the same three on a boat. When
 * the skin draws its own tanks, the viewer makes the team rows from them
 * instead.
 *
 * Which pixels are the team's colour is read off the skin's art: the ally
 * and the enemy tank are the same tank in two side colours, so the pixels in
 * which they differ are the side colour, and the rest is paintwork the two
 * share. Each team row is the ally tank with those pixels painted in the
 * team's colour. The paint keeps the art's light and shade: a pixel is the
 * team colour times how bright the two tanks are there against the marking
 * as a whole, so a flat marking (the built-in art) comes out the flat team
 * colour and a shaded hull comes out shaded. A pixel that differs only a
 * little (an edge blended into the marking) is painted only that much.
 *
 * The rows a skin's sheet has: one per palette entry, the same as
 * tanks.bmp, then the skin's own self, ally and enemy tanks as they are,
 * for the reading by alliance to a player.
 *
 * Header only, with no includes but the C library's, so the viewer and the
 * unit tests (tests/unit/test_lv_tank_recolour.c) use the same sums.
 */

#ifndef LV_TANK_RECOLOUR_H
#define LV_TANK_RECOLOUR_H

#include <stdbool.h>

/* The rows of tanks.bmp / boats.bmp the reading by alliance draws from. The
 * sheets carry seventeen rows of team colours; row 2 is the same green and
 * row 11 the same red the game's own ally and enemy tank sprites use, and
 * row 0 is the uncoloured tank. */
#define LV_TANK_BMP_ROW_SELF 0
#define LV_TANK_BMP_ROW_GOOD 2
#define LV_TANK_BMP_ROW_EVIL 11

/* A sheet made from a skin: the seventeen team rows, then these three. */
#define LV_TANK_SKIN_ROW_SELF 17
#define LV_TANK_SKIN_ROW_GOOD 18
#define LV_TANK_SKIN_ROW_EVIL 19
#define LV_TANK_SKIN_SHEET_ROWS 20

/* The sides of the reading by alliance. */
#define LV_TANK_SIDE_SELF 0
#define LV_TANK_SIDE_GOOD 1
#define LV_TANK_SIDE_EVIL 2

/* The row a side is drawn from, on the built-in sheets or on a skin's. */
static inline int lvTankAllyRow(int side, bool skinSheet) {
    if (side == LV_TANK_SIDE_EVIL) return skinSheet ? LV_TANK_SKIN_ROW_EVIL : LV_TANK_BMP_ROW_EVIL;
    if (side == LV_TANK_SIDE_GOOD) return skinSheet ? LV_TANK_SKIN_ROW_GOOD : LV_TANK_BMP_ROW_GOOD;
    return skinSheet ? LV_TANK_SKIN_ROW_SELF : LV_TANK_BMP_ROW_SELF;
}

/* How far apart the ally and the enemy pixel are, summed over red, green
 * and blue with each weighted by its alpha (0 to 765), below which a pixel
 * is not side colour at all and from which it is wholly side colour. Wide
 * enough apart that the soft edge of a painted marking is painted in part;
 * the low end is above the noise two renders of one model leave. */
#define LV_TANK_SIDE_DIFF_LO 24
#define LV_TANK_SIDE_DIFF_HI 96

/* How much of a pixel is side colour, 0 to 1, from the same pixel of the
 * ally and of the enemy tank (RGBA, 0 to 255 each). */
static inline float lvTankSideWeight(const unsigned char *good, const unsigned char *evil) {
    int d = 0;
    int c;
    for (c = 0; c < 3; c++) {
        int a = good[c] * good[3] / 255;
        int b = evil[c] * evil[3] / 255;
        d += (a > b) ? a - b : b - a;
    }
    if (d <= LV_TANK_SIDE_DIFF_LO) return 0.0f;
    if (d >= LV_TANK_SIDE_DIFF_HI) return 1.0f;
    return (float)(d - LV_TANK_SIDE_DIFF_LO) / (float)(LV_TANK_SIDE_DIFF_HI - LV_TANK_SIDE_DIFF_LO);
}

static inline int lvTankBrightest(const unsigned char *p) {
    int v = p[0];
    if (p[1] > v) v = p[1];
    if (p[2] > v) v = p[2];
    return v;
}

/* How bright the marking is as a whole: the mean over the pixels wholly
 * side colour of the ally's and the enemy's brightest channel added
 * together, or over the partly side-colour pixels by their share when no
 * pixel is wholly. 0 when no pixel is side colour. good and evil are count
 * RGBA pixels each. */
static inline float lvTankSideBrightness(const unsigned char *good, const unsigned char *evil,
                                         int count) {
    float sumWhole = 0.0f, sumPart = 0.0f, weightPart = 0.0f;
    int whole = 0;
    int i;
    for (i = 0; i < count; i++) {
        const unsigned char *g = good + 4 * i;
        const unsigned char *e = evil + 4 * i;
        float w = lvTankSideWeight(g, e);
        float v = (float)(lvTankBrightest(g) + lvTankBrightest(e));
        if (w >= 1.0f) {
            sumWhole += v;
            whole++;
        } else if (w > 0.0f) {
            sumPart += v * w;
            weightPart += w;
        }
    }
    if (whole > 0) return sumWhole / (float)whole;
    if (weightPart > 0.0f) return sumPart / weightPart;
    return 0.0f;
}

/* One team's tank from the skin's ally and enemy tank: count RGBA pixels of
 * each in, count RGBA pixels out (out may not be good or evil). The pixels
 * that are not side colour are the ally's as they are; the side colour is
 * painted r, g, b, shaded as the art is (see the top of the file). With no
 * side colour at all the ally tank comes out unchanged. brightness is
 * lvTankSideBrightness of the same cell; pass the one worked out over a
 * whole group of cells to keep a group's facings shaded alike. */
static inline void lvTankRecolourCell(const unsigned char *good, const unsigned char *evil,
                                      int count, float brightness,
                                      unsigned char r, unsigned char g, unsigned char b,
                                      unsigned char *out) {
    const unsigned char team[3] = { r, g, b };
    int i, c;
    for (i = 0; i < count; i++) {
        const unsigned char *gp = good + 4 * i;
        const unsigned char *ep = evil + 4 * i;
        unsigned char *op = out + 4 * i;
        float w = (brightness > 0.0f) ? lvTankSideWeight(gp, ep) : 0.0f;
        if (w <= 0.0f) {
            for (c = 0; c < 4; c++) op[c] = gp[c];
            continue;
        }
        {
            float shade = (float)(lvTankBrightest(gp) + lvTankBrightest(ep)) / brightness;
            int alphaMax = gp[3] > ep[3] ? gp[3] : ep[3];
            float alpha;
            for (c = 0; c < 3; c++) {
                float paint = (float)team[c] * shade;
                float v;
                if (paint > 255.0f) paint = 255.0f;
                v = (float)gp[c] * (1.0f - w) + paint * w;
                if (v < 0.0f) v = 0.0f;
                if (v > 255.0f) v = 255.0f;
                op[c] = (unsigned char)(v + 0.5f);
            }
            alpha = (float)gp[3] * (1.0f - w) + (float)alphaMax * w;
            op[3] = (unsigned char)(alpha + 0.5f);
        }
    }
}

#endif /* LV_TANK_RECOLOUR_H */
