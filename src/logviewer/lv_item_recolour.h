/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_item_recolour.h - the log viewer's pillboxes and bases in a skin's own
 * art.
 *
 * With team colours on, the viewer draws a pillbox or a base a team holds
 * from items.bmp: a row for each palette entry, a column for each armour
 * level of a pillbox (0 to 15) and one more for the base
 * (lv_team_sprite.h). A skin draws a pillbox and a base twice: its own
 * side's (pillbox_good_00 to 15, base_good) and a hostile one
 * (pillbox_evil_00 to 15, base_evil), and the base nobody holds
 * (base_neutral). When the skin draws its own, the viewer makes those
 * columns of every row from the skin's art instead, the way it makes the
 * tanks (lv_tank_recolour.h): the pixels where the good and the evil picture
 * differ are the side colour, painted in the row's colour with the art's
 * shading kept, and the rest is the good picture as it is. The sixteen
 * armour levels are one group, so the marking is shaded alike at every
 * level and a damaged pillbox stays darker than a whole one; the base is a
 * group of its own.
 *
 * The pillboxes and the base are decided apart: a skin that draws its
 * pillboxes but not its bases keeps items.bmp's bases, and the other way
 * round. A thing nobody holds is not in these columns: a neutral base is the
 * game's tile, the skin's base_neutral, and a neutral pillbox is the row of
 * the Team Colours dialog's Neutral colour (lv_team_sprite.h).
 *
 * Header only, with no includes but the C library's and the tank sums, so
 * the viewer and the unit tests (tests/unit/test_lv_item_recolour.c) use the
 * same sums.
 */

#ifndef LV_ITEM_RECOLOUR_H
#define LV_ITEM_RECOLOUR_H

#include <stdbool.h>
#include <stdio.h>
#include "lv_tank_recolour.h"

/* The columns of items.bmp and of a sheet made from a skin: the pillbox at
 * each armour level, then the base. The same as lv_team_sprite.h's
 * LV_ITEMS_COL_BASE; draw.c checks the two agree. */
#define LV_ITEM_PILL_LEVELS    16
#define LV_ITEM_SKIN_COL_BASE  16
#define LV_ITEM_SKIN_COLS      17

/* The two sides a skin draws. */
#define LV_ITEM_SIDE_GOOD 0
#define LV_ITEM_SIDE_EVIL 1

/* Whether a column of the sheet is made from the skin's art: the pillbox
 * columns when the skin draws its pillboxes, the base column when it draws
 * its bases. A column that is not is items.bmp's. */
static inline bool lvItemColumnFromSkin(int col, bool skinPills, bool skinBases) {
    if (col >= 0 && col < LV_ITEM_PILL_LEVELS) return skinPills;
    if (col == LV_ITEM_SKIN_COL_BASE) return skinBases;
    return false;
}

/* The skin's name for the picture in a column, on a side (the names of
 * gTileMap and of the skin's files). False for a column that is not one.
 * The hostile pillbox at full armour has a second, older name,
 * "pillbox_evil15"; lvItemSkinAltName gives it. */
static inline bool lvItemSkinName(int col, int side, char *buf, size_t size) {
    const char *which = (side == LV_ITEM_SIDE_EVIL) ? "evil" : "good";
    if (buf == NULL || size == 0) return false;
    if (col >= 0 && col < LV_ITEM_PILL_LEVELS) {
        snprintf(buf, size, "pillbox_%s_%02d", which, col);
        return true;
    }
    if (col == LV_ITEM_SKIN_COL_BASE) {
        snprintf(buf, size, "base_%s", which);
        return true;
    }
    return false;
}

static inline const char *lvItemSkinAltName(int col, int side) {
    if (col == LV_ITEM_PILL_LEVELS - 1 && side == LV_ITEM_SIDE_EVIL) return "pillbox_evil15";
    return NULL;
}

/* One row of a skin's item sheet in one team colour: count cells of
 * cellPixels RGBA pixels each, the good and the evil picture of each cell in
 * and the team's picture out, with the shading worked out over all count
 * cells at once (see the top of the file). out may not be good or evil. */
static inline void lvItemRecolourGroup(const unsigned char *good, const unsigned char *evil,
                                       int count, int cellPixels,
                                       unsigned char r, unsigned char g, unsigned char b,
                                       unsigned char *out) {
    float brightness = lvTankSideBrightness(good, evil, count * cellPixels);
    int i;
    for (i = 0; i < count; i++) {
        size_t at = (size_t)i * (size_t)cellPixels * 4;
        lvTankRecolourCell(good + at, evil + at, cellPixels, brightness, r, g, b, out + at);
    }
}

#endif /* LV_ITEM_RECOLOUR_H */
