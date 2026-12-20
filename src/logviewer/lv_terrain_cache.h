/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_terrain_cache.h - what decides the pixels of the Log Viewer's terrain
 * texture, square by square and for the whole picture.
 *
 * The map's ground (tiles, mines, pillboxes and bases) is kept in a texture
 * of its own and copied under the moving things each redraw. A spectator's
 * view asks for a redraw every frame, and drawing every square of a
 * zoomed-out map each time (65,000 squares at 255 by 255) is what stalled
 * it. A square is drawn into the texture again only when its key differs
 * from the one it was last drawn with, and every square is drawn again when
 * the picture's key differs or the texture's contents were lost.
 *
 * Header only and free of SDL, so the rules can be tested on their own
 * (tests/unit/test_lv_dock_fit.c).
 */

#ifndef LV_TERRAIN_CACHE_H
#define LV_TERRAIN_CACHE_H

#include <stdbool.h>
#include <stdint.h>

/* The most squares a view has on each side: 255 shown and the one-square
   margin the blit shows as the view pans part way between two squares. */
#define LV_TERRAIN_SQUARES_MAX 256

/* How a pillbox or base square is drawn: the item callback's answer.
   GAME is the game's own tile or marker (the callback said no), SHEET a cell
   of the tile sheet, TEAM_SHEET a cell of the team sheet (items.bmp) and
   MARKER a marker shape in a colour of the callback's. */
#define LV_TERRAIN_ITEM_GAME       0u
#define LV_TERRAIN_ITEM_SHEET      1u
#define LV_TERRAIN_ITEM_TEAM_SHEET 2u
#define LV_TERRAIN_ITEM_MARKER     3u

/* A sheet cell as an item value: its top-left in pixels of the sheet. The
   cell's size follows from the sheet and the sheet's scale, which the
   picture's key holds. */
static inline uint32_t lvTerrainCellValue(unsigned x, unsigned y) {
    return (uint32_t)(x & 0xffffu) | ((uint32_t)(y & 0xffffu) << 16);
}

/* A marker colour as an item value, a byte a channel. */
static inline uint32_t lvTerrainColourValue(uint8_t r, uint8_t g, uint8_t b,
                                            uint8_t a) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) |
           ((uint32_t)a << 24);
}

/* A colour channel from 0 to 1 as the byte the marker drawers round it to. */
static inline uint8_t lvTerrainColourByte(float c) {
    if (!(c > 0.0f)) return 0;
    if (c >= 1.0f) return 255;
    return (uint8_t)(c * 255.0f + 0.5f);
}

/* A square's key: its tile, whether a mine shows on it, and for a pillbox or
   base square how it is drawn (itemKind, LV_TERRAIN_ITEM_*) and the cell or
   colour that goes with it (itemValue; 0 for GAME). */
static inline uint64_t lvTerrainSquareKey(unsigned tile, bool mine,
                                          unsigned itemKind,
                                          uint32_t itemValue) {
    return (uint64_t)(tile & 0xffu) |
           ((uint64_t)(mine ? 1u : 0u) << 8) |
           ((uint64_t)(itemKind & 3u) << 9) |
           ((uint64_t)itemValue << 32);
}

/* What changes every square at once. */
typedef struct {
    int      targetScale;   /* target pixels per art pixel */
    int      sheetScale;    /* tile sheet pixels per art pixel */
    uint32_t sheetSerial;   /* which tile sheet: a new one each build */
    bool     simple;        /* the simplified view */
    int      squaresX;      /* the squares drawn across, margin included */
    int      squaresY;      /* and down */
    uint64_t palette;       /* the map colours in the simplified view; 0 in
                               the sprite view, which draws none of them */
    uintptr_t heights;      /* the recording's ground heights, 0 for a flat
                               map: their shading follows the map square */
    int      heightsAtX;    /* with heights, the map square the view starts */
    int      heightsAtY;    /* at; 0 without */
} LvTerrainPicture;

static inline bool lvTerrainPictureSame(const LvTerrainPicture *a,
                                        const LvTerrainPicture *b) {
    return a->targetScale == b->targetScale &&
           a->sheetScale == b->sheetScale &&
           a->sheetSerial == b->sheetSerial &&
           a->simple == b->simple &&
           a->squaresX == b->squaresX &&
           a->squaresY == b->squaresY &&
           a->palette == b->palette &&
           a->heights == b->heights &&
           a->heightsAtX == b->heightsAtX &&
           a->heightsAtY == b->heightsAtY;
}

/* Whether every square is drawn again: the texture's contents were lost
   (made new, or the renderer reset its targets), or the picture it holds
   was drawn with another key. */
static inline bool lvTerrainNeedsFull(bool lost, const LvTerrainPicture *drawn,
                                      const LvTerrainPicture *now) {
    return lost || !lvTerrainPictureSame(drawn, now);
}

#endif /* LV_TERRAIN_CACHE_H */
