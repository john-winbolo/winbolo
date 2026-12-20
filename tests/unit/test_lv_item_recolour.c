/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The log viewer's pillboxes and bases in a skin's own art
 * (lv_item_recolour.h).
 *
 *   lv_item_recolour_sums — which columns of the item sheet are made from
 *       the skin's art when it draws its pillboxes, its bases or both; the
 *       skin's names for the picture of each column; that every armour level
 *       of a pillbox and the base land in the column the map draws them
 *       from; and that a row of sixteen pillboxes painted in a team's colour
 *       keeps what the good and evil pictures share (a damage gauge, a dead
 *       pillbox with no marking) as drawn and shades the marking over the
 *       whole run, so a damaged pillbox stays darker than a whole one.
 */

#include <stdbool.h>
#include <string.h>

#include "lv_item_recolour.h"
#include "lv_team_sprite.h"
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

/* Two pixels a pillbox: a marking and a gauge. */
#define CELL_PX 2

int run_lv_item_recolour_sums(void) {
    unsigned char good[LV_ITEM_PILL_LEVELS * CELL_PX * 4];
    unsigned char evil[LV_ITEM_PILL_LEVELS * CELL_PX * 4];
    unsigned char out[LV_ITEM_PILL_LEVELS * CELL_PX * 4];
    char name[32];
    int col, level;

    /* The columns the skin's art makes. */
    UT_ASSERT_MSG(LV_ITEM_SKIN_COL_BASE == LV_ITEMS_COL_BASE, "base column as items.bmp has it");
    for (col = 0; col < LV_ITEM_PILL_LEVELS; col++) {
        UT_ASSERT_MSG(lvItemColumnFromSkin(col, true, false), "pillbox column %d from the skin", col);
        UT_ASSERT_MSG(!lvItemColumnFromSkin(col, false, true), "pillbox column %d from items.bmp", col);
    }
    UT_ASSERT_MSG(!lvItemColumnFromSkin(LV_ITEM_SKIN_COL_BASE, true, false), "base from items.bmp");
    UT_ASSERT_MSG(lvItemColumnFromSkin(LV_ITEM_SKIN_COL_BASE, false, true), "base from the skin");
    UT_ASSERT_MSG(!lvItemColumnFromSkin(-1, true, true), "no column -1");
    UT_ASSERT_MSG(!lvItemColumnFromSkin(LV_ITEM_SKIN_COLS, true, true), "no column past the base");

    /* The skin's names. */
    UT_ASSERT_MSG(lvItemSkinName(0, LV_ITEM_SIDE_GOOD, name, sizeof(name)) &&
                  strcmp(name, "pillbox_good_00") == 0, "dead own pillbox, got %s", name);
    UT_ASSERT_MSG(lvItemSkinName(15, LV_ITEM_SIDE_EVIL, name, sizeof(name)) &&
                  strcmp(name, "pillbox_evil_15") == 0, "whole hostile pillbox, got %s", name);
    UT_ASSERT_MSG(lvItemSkinName(LV_ITEM_SKIN_COL_BASE, LV_ITEM_SIDE_GOOD, name, sizeof(name)) &&
                  strcmp(name, "base_good") == 0, "own base, got %s", name);
    UT_ASSERT_MSG(lvItemSkinName(LV_ITEM_SKIN_COL_BASE, LV_ITEM_SIDE_EVIL, name, sizeof(name)) &&
                  strcmp(name, "base_evil") == 0, "hostile base, got %s", name);
    UT_ASSERT_MSG(!lvItemSkinName(LV_ITEM_SKIN_COLS, LV_ITEM_SIDE_GOOD, name, sizeof(name)),
                  "no name past the base");
    UT_ASSERT_MSG(lvItemSkinAltName(15, LV_ITEM_SIDE_EVIL) != NULL &&
                  strcmp(lvItemSkinAltName(15, LV_ITEM_SIDE_EVIL), "pillbox_evil15") == 0,
                  "older name of the whole hostile pillbox");
    UT_ASSERT_MSG(lvItemSkinAltName(15, LV_ITEM_SIDE_GOOD) == NULL, "no older own name");
    UT_ASSERT_MSG(lvItemSkinAltName(14, LV_ITEM_SIDE_EVIL) == NULL, "only the whole one");

    /* Every armour level is the column of its own number, dead (0) included,
       for every team row, and an owned base is the base column. */
    for (level = 0; level < LV_ITEM_PILL_LEVELS; level++) {
        LvMapItemSprite s = lvMapPillSprite(false, level, 5);
        UT_ASSERT_MSG(!s.fromAtlas && s.col == level && s.row == 5,
                      "armour %d in column %d", level, (int)s.col);
        UT_ASSERT_MSG(lvItemColumnFromSkin(s.col, true, false), "armour %d painted", level);
    }
    {
        LvMapItemSprite s = lvMapBaseSprite(false, 9);
        UT_ASSERT_MSG(!s.fromAtlas && s.col == LV_ITEM_SKIN_COL_BASE && s.row == 9, "base column");
        s = lvMapBaseSprite(true, 9);
        UT_ASSERT_MSG(s.fromAtlas, "a neutral base is the skin's base_neutral tile");
    }

    /* Sixteen pillboxes: a marking, green against red, lit from 80 at
       armour 0 to 230 at armour 15, and a grey gauge both sides share. */
    for (level = 0; level < LV_ITEM_PILL_LEVELS; level++) {
        int v = 80 + level * 10;
        unsigned char *g = good + (size_t)level * CELL_PX * 4;
        unsigned char *e = evil + (size_t)level * CELL_PX * 4;
        px(g, 0, v, 0, 255);              px(e, v, 0, 0, 255);
        px(g + 4, level * 16, level * 16, level * 16, 255);
        px(e + 4, level * 16, level * 16, level * 16, 255);
    }
    /* The marking's brightness is 2v, its mean over the run 2 * 155. */
    lvItemRecolourGroup(good, evil, LV_ITEM_PILL_LEVELS, CELL_PX, 100, 100, 100, out);
    for (level = 0; level < LV_ITEM_PILL_LEVELS; level++) {
        const unsigned char *o = out + (size_t)level * CELL_PX * 4;
        int want = (int)(100.0f * (float)(2 * (80 + level * 10)) / 310.0f + 0.5f);
        UT_ASSERT_MSG(pxIs(o, want, want, want, 255), "armour %d marking %d, got %d,%d,%d",
                      level, want, o[0], o[1], o[2]);
        UT_ASSERT_MSG(pxIs(o + 4, level * 16, level * 16, level * 16, 255),
                      "armour %d gauge kept", level);
    }
    UT_ASSERT_MSG(out[0] == 52 && out[(LV_ITEM_PILL_LEVELS - 1) * CELL_PX * 4] == 148,
                  "dead pillbox darker than a whole one");

    /* A dead pillbox the skin draws with no marking: as drawn, while the
       rest of the run is still painted. */
    px(evil, 0, 80, 0, 255);
    lvItemRecolourGroup(good, evil, LV_ITEM_PILL_LEVELS, CELL_PX, 0, 0, 255, out);
    UT_ASSERT_MSG(pxIs(out, 0, 80, 0, 255), "unmarked dead pillbox as drawn");
    UT_ASSERT_MSG(out[(LV_ITEM_PILL_LEVELS - 1) * CELL_PX * 4 + 2] > 0 &&
                  out[(LV_ITEM_PILL_LEVELS - 1) * CELL_PX * 4 + 1] == 0,
                  "whole pillbox painted blue");

    /* A base on its own, a flat marking: the flat team colour. */
    px(good, 0, 200, 0, 255); px(evil, 200, 0, 0, 255);
    px(good + 4, 90, 90, 90, 255); px(evil + 4, 90, 90, 90, 255);
    lvItemRecolourGroup(good, evil, 1, CELL_PX, 250, 200, 10, out);
    UT_ASSERT_MSG(pxIs(out, 250, 200, 10, 255), "base marking in the team colour");
    UT_ASSERT_MSG(pxIs(out + 4, 90, 90, 90, 255), "base paint kept");

    return 0;
}
