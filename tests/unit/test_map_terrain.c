/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The shared ground drawer (test_map_terrain.c).
 *
 * mapTerrainDraw draws the ground of a map view square by square from what
 * the caller's callback says is on each square. These cases draw a small map
 * of 4 by 2 squares, 16 pixels a square, into a software renderer on a
 * surface and read the pixels back. The tile sheet is made here: each cell
 * the map uses is one solid colour, at the place sprite_positions.c says the
 * cell is, so the test reads no file from data/. The mine cell is clear on
 * its left half and solid on its right, so a mine shows over the ground
 * under it.
 *
 *   map_terrain_sprite: a tile square is its sheet cell, a mined square is
 *       the tile with the mine cell over it, and a square the callback
 *       refuses keeps the colour the target was cleared to.
 *   map_terrain_simple: a ground square is mapColourTerrain's colour, a
 *       mine still goes over it, a base and a pillbox are their markers in
 *       the allegiance colour over the ground, and a refused square keeps
 *       the cleared colour.
 *   map_terrain_item: the item callback is asked only about pillbox and base
 *       squares; in the sprite view the square it answers for is its
 *       texture, in the simple view the marker is its colour, and the square
 *       it refuses is drawn as without a callback.
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "tiles.h"            /* MINE_X / MINE_Y, TILE_SIZE_X / TILE_SIZE_Y */
#include "sprite_positions.h" /* mapViewInit, mapViewPosX / mapViewPosY */
#include "map_colours.h"
#include "map_terrain.h"

#define MT_PX      16    /* pixels a square: one texel a pixel */
#define MT_W       4
#define MT_H       2
#define MT_UNSEEN  0xFF  /* this test's "nothing to draw" */

/* The map, [y][x]. */
static const unsigned char kMtTiles[MT_H][MT_W] = {
    { GRASS,        GRASS,     MT_UNSEEN, SWAMP },
    { PILL_GOOD_15, BASE_GOOD, GRASS,     SWAMP },
};
static const bool kMtMines[MT_H][MT_W] = {
    { false, true,  false, false },
    { false, false, false, false },
};

/* The colours the sheet's cells are filled with, the cleared target and the
 * item callback's picture. None of them is a map colour or a marker colour. */
typedef struct { Uint8 r, g, b; } MtRgb;
static const MtRgb kMtGrassCell = { 10, 200, 10 };
static const MtRgb kMtSwampCell = { 20, 20, 220 };
static const MtRgb kMtPillCell  = { 220, 220, 0 };
static const MtRgb kMtBaseCell  = { 0, 220, 220 };
static const MtRgb kMtMineCell  = { 250, 0, 250 };
static const MtRgb kMtClear     = { 30, 40, 50 };
static const MtRgb kMtOwn       = { 255, 128, 0 };
static const SDL_FColor kMtOwnMarker = { 0.0f, 0.0f, 1.0f, 1.0f };

typedef struct {
    SDL_Surface  *surface;
    SDL_Renderer *renderer;
    SDL_Texture  *sheet;
    SDL_Texture  *own;          /* the item callback's picture */
    int           asked;        /* item callback calls */
    int           askedGround;  /* of them, for a square with no item */
    bool          answerBase;   /* the callback answers for BASE_GOOD */
} MtFixture;

static bool mtSquare(void *user, int mx, int my, unsigned char *tile,
                     bool *mine) {
    (void)user;
    if (mx < 0 || my < 0 || mx >= MT_W || my >= MT_H) return false;
    if (kMtTiles[my][mx] == MT_UNSEEN) return false;
    *tile = kMtTiles[my][mx];
    *mine = kMtMines[my][mx];
    return true;
}

static bool mtItem(void *user, int mx, int my, unsigned char tile,
                   MapTerrainItemLook *out) {
    MtFixture *f = (MtFixture *)user;
    (void)mx;
    (void)my;
    f->asked++;
    if (mapColourItemKind(tile) == MAP_COLOUR_ITEM_NONE) f->askedGround++;
    if (!f->answerBase || tile != BASE_GOOD) return false;
    out->tex    = f->own;
    out->src.x  = 0.0f;
    out->src.y  = 0.0f;
    out->src.w  = (float)MT_PX;
    out->src.h  = (float)MT_PX;
    out->marker = kMtOwnMarker;
    return true;
}

static void mtFillCell(SDL_Surface *s, int x, int y, int w, MtRgb c) {
    SDL_Rect rc;
    rc.x = x;
    rc.y = y;
    rc.w = w;
    rc.h = TILE_SIZE_Y;
    SDL_FillSurfaceRect(s, &rc, SDL_MapSurfaceRGBA(s, c.r, c.g, c.b, 255));
}

static void mtClose(MtFixture *f) {
    if (f->own) SDL_DestroyTexture(f->own);
    if (f->sheet) SDL_DestroyTexture(f->sheet);
    if (f->renderer) SDL_DestroyRenderer(f->renderer);
    if (f->surface) SDL_DestroySurface(f->surface);
    SDL_zerop(f);
}

static bool mtOpen(MtFixture *f) {
    static const int cellTiles[] = { GRASS, SWAMP, PILL_GOOD_15, BASE_GOOD };
    SDL_Surface *sheet, *own;
    int          w = MINE_X + TILE_SIZE_X, h = MINE_Y + TILE_SIZE_Y;
    int          i;

    SDL_zerop(f);
    mapViewInit();
    f->surface = SDL_CreateSurface(MT_W * MT_PX, MT_H * MT_PX,
                                   SDL_PIXELFORMAT_ARGB8888);
    if (f->surface == NULL) return false;
    f->renderer = SDL_CreateSoftwareRenderer(f->surface);
    if (f->renderer == NULL) return false;

    for (i = 0; i < (int)(sizeof(cellTiles) / sizeof(cellTiles[0])); i++) {
        w = SDL_max(w, mapViewPosX[cellTiles[i]] + TILE_SIZE_X);
        h = SDL_max(h, mapViewPosY[cellTiles[i]] + TILE_SIZE_Y);
    }
    sheet = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    if (sheet == NULL) return false;
    SDL_FillSurfaceRect(sheet, NULL, SDL_MapSurfaceRGBA(sheet, 0, 0, 0, 0));
    mtFillCell(sheet, mapViewPosX[GRASS], mapViewPosY[GRASS], TILE_SIZE_X, kMtGrassCell);
    mtFillCell(sheet, mapViewPosX[SWAMP], mapViewPosY[SWAMP], TILE_SIZE_X, kMtSwampCell);
    mtFillCell(sheet, mapViewPosX[PILL_GOOD_15], mapViewPosY[PILL_GOOD_15], TILE_SIZE_X,
               kMtPillCell);
    mtFillCell(sheet, mapViewPosX[BASE_GOOD], mapViewPosY[BASE_GOOD], TILE_SIZE_X,
               kMtBaseCell);
    /* The mine: its left half clear, its right half solid. */
    mtFillCell(sheet, MINE_X + TILE_SIZE_X / 2, MINE_Y, TILE_SIZE_X / 2, kMtMineCell);
    f->sheet = SDL_CreateTextureFromSurface(f->renderer, sheet);
    SDL_DestroySurface(sheet);
    if (f->sheet == NULL) return false;
    SDL_SetTextureBlendMode(f->sheet, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(f->sheet, SDL_SCALEMODE_NEAREST);

    own = SDL_CreateSurface(MT_PX, MT_PX, SDL_PIXELFORMAT_ARGB8888);
    if (own == NULL) return false;
    SDL_FillSurfaceRect(own, NULL,
                        SDL_MapSurfaceRGBA(own, kMtOwn.r, kMtOwn.g, kMtOwn.b, 255));
    f->own = SDL_CreateTextureFromSurface(f->renderer, own);
    SDL_DestroySurface(own);
    if (f->own == NULL) return false;
    SDL_SetTextureScaleMode(f->own, SDL_SCALEMODE_NEAREST);
    return true;
}

static void mtDraw(MtFixture *f, bool simple, bool withItem) {
    MapTerrain t;
    SDL_zero(t);
    t.renderer   = f->renderer;
    t.tiles      = f->sheet;
    t.sheetScale = 1;
    t.square     = mtSquare;
    t.item       = withItem ? mtItem : NULL;
    t.user       = f;
    t.simple     = simple;

    SDL_SetRenderDrawColor(f->renderer, kMtClear.r, kMtClear.g, kMtClear.b, 255);
    SDL_RenderClear(f->renderer);
    mapTerrainDraw(&t, 0, 0, MT_W - 1, MT_H - 1, 0.0f, 0.0f, (float)MT_PX);
    SDL_FlushRenderer(f->renderer);
}

/* A pixel of square (mx, my), (px, py) pixels into it. */
static MtRgb mtPixel(const MtFixture *f, int mx, int my, int px, int py) {
    MtRgb c = { 0, 0, 0 };
    Uint8 a = 0;
    SDL_ReadSurfacePixel(f->surface, mx * MT_PX + px, my * MT_PX + py,
                         &c.r, &c.g, &c.b, &a);
    return c;
}

/* Within a step or two: a float colour drawn into 8-bit channels may round
 * either way. */
static bool mtNear(MtRgb c, MtRgb want) {
    return abs((int)c.r - (int)want.r) <= 2 && abs((int)c.g - (int)want.g) <= 2 &&
           abs((int)c.b - (int)want.b) <= 2;
}

static MtRgb mtFromFColor(SDL_FColor c) {
    MtRgb out;
    out.r = (Uint8)(c.r * 255.0f + 0.5f);
    out.g = (Uint8)(c.g * 255.0f + 0.5f);
    out.b = (Uint8)(c.b * 255.0f + 0.5f);
    return out;
}

static MtRgb mtGround(unsigned char tile) {
    SDL_Color c = { 0, 0, 0, 0 };
    MtRgb     out;
    mapColourTerrain(tile, &c);
    out.r = c.r;
    out.g = c.g;
    out.b = c.b;
    return out;
}

/* A pixel and the colour it should be, for the messages. */
#define MT_EXPECT(f, mx, my, px, py, want, what)                                     \
    do {                                                                             \
        MtRgb got_ = mtPixel((f), (mx), (my), (px), (py));                           \
        if (!mtNear(got_, (want))) {                                                 \
            fprintf(stderr, "FAIL %s:%d: %s: square %d,%d pixel %d,%d is "           \
                    "%d,%d,%d, want %d,%d,%d\n", __FILE__, __LINE__, (what),         \
                    (mx), (my), (px), (py), got_.r, got_.g, got_.b, (want).r,        \
                    (want).g, (want).b);                                             \
            mtClose(f);                                                              \
            return 1;                                                                \
        }                                                                            \
    } while (0)

int run_map_terrain_sprite(void) {
    static const int cellTiles[] = { GRASS, SWAMP, PILL_GOOD_15, BASE_GOOD };
    MtFixture f;
    bool      ok;
    int       i, j;

    /* The cells the map uses are apart from one another and from the mine,
     * or the colours below would prove nothing. */
    mapViewInit();
    for (i = 0; i < (int)(sizeof(cellTiles) / sizeof(cellTiles[0])); i++) {
        UT_ASSERT_MSG(mapViewPosX[cellTiles[i]] != MINE_X ||
                      mapViewPosY[cellTiles[i]] != MINE_Y,
                      "tile %d is drawn from the mine's cell", cellTiles[i]);
        for (j = i + 1; j < (int)(sizeof(cellTiles) / sizeof(cellTiles[0])); j++) {
            UT_ASSERT_MSG(mapViewPosX[cellTiles[i]] != mapViewPosX[cellTiles[j]] ||
                          mapViewPosY[cellTiles[i]] != mapViewPosY[cellTiles[j]],
                          "tiles %d and %d share a cell", cellTiles[i], cellTiles[j]);
        }
    }

    ok = mtOpen(&f);
    if (!ok) mtClose(&f);
    UT_ASSERT_MSG(ok, "software renderer and sheet: %s", SDL_GetError());

    mtDraw(&f, false, false);

    /* A tile square is its sheet cell, across the square. */
    MT_EXPECT(&f, 0, 0, 3, 8, kMtGrassCell, "grass tile");
    MT_EXPECT(&f, 0, 0, 12, 8, kMtGrassCell, "grass tile");
    MT_EXPECT(&f, 3, 0, 8, 8, kMtSwampCell, "swamp tile");
    MT_EXPECT(&f, 0, 1, 8, 8, kMtPillCell, "pillbox tile");
    MT_EXPECT(&f, 1, 1, 8, 8, kMtBaseCell, "base tile");

    /* A mined square: the tile shows through the mine cell's clear half and
     * the mine is over it on the other. */
    MT_EXPECT(&f, 1, 0, 3, 8, kMtGrassCell, "grass under the mine");
    MT_EXPECT(&f, 1, 0, 12, 8, kMtMineCell, "the mine over the grass");

    /* A square the callback refuses is not drawn at all. */
    MT_EXPECT(&f, 2, 0, 3, 3, kMtClear, "unseen square");
    MT_EXPECT(&f, 2, 0, 8, 8, kMtClear, "unseen square");
    MT_EXPECT(&f, 2, 0, 12, 12, kMtClear, "unseen square");

    mtClose(&f);
    return 0;
}

int run_map_terrain_simple(void) {
    MtFixture f;
    bool      ok = mtOpen(&f);
    MtRgb     grass, road, good;
    if (!ok) mtClose(&f);
    UT_ASSERT_MSG(ok, "software renderer and sheet: %s", SDL_GetError());

    grass = mtGround(GRASS);
    road  = mtGround(BASE_GOOD);
    good  = mtFromFColor(mapColourMarkerGood());

    mtDraw(&f, true, false);

    /* A ground square is one flat colour, the map colour of its tile, not
     * its sheet cell. */
    MT_EXPECT(&f, 0, 0, 1, 1, grass, "grass ground");
    MT_EXPECT(&f, 0, 0, 8, 8, grass, "grass ground");
    MT_EXPECT(&f, 0, 0, 14, 14, grass, "grass ground");
    MT_EXPECT(&f, 3, 1, 8, 8, mtGround(SWAMP), "swamp ground");

    /* The mine still goes over the flat ground. */
    MT_EXPECT(&f, 1, 0, 3, 8, grass, "grass under the mine");
    MT_EXPECT(&f, 1, 0, 12, 8, kMtMineCell, "the mine over the grass");

    /* The base and the pillbox are their markers, in the good colour, over
     * the ground under them: the middle of the square is the marker and not
     * the ground. */
    MT_EXPECT(&f, 1, 1, 8, 8, good, "base marker");
    UT_ASSERT_MSG(!mtNear(mtPixel(&f, 1, 1, 8, 8), road) || mtNear(good, road),
                  "the base square's middle is still the road under it");
    MT_EXPECT(&f, 0, 1, 8, 8, good, "pillbox marker");
    UT_ASSERT_MSG(!mtNear(mtPixel(&f, 0, 1, 8, 8), grass) || mtNear(good, grass),
                  "the pillbox square's middle is still the grass under it");

    /* A refused square stays as the target was cleared. */
    MT_EXPECT(&f, 2, 0, 8, 8, kMtClear, "unseen square");

    mtClose(&f);
    return 0;
}

int run_map_terrain_item(void) {
    MtFixture f;
    bool      ok = mtOpen(&f);
    MtRgb     good, blue;
    if (!ok) mtClose(&f);
    UT_ASSERT_MSG(ok, "software renderer and sheet: %s", SDL_GetError());

    good = mtFromFColor(mapColourMarkerGood());
    blue = mtFromFColor(kMtOwnMarker);

    /* The sprite view: the base square is the callback's picture, and the
     * pillbox it refused is the sheet's cell as before. */
    f.answerBase = true;
    mtDraw(&f, false, true);
    MT_EXPECT(&f, 1, 1, 3, 8, kMtOwn, "the callback's base picture");
    MT_EXPECT(&f, 1, 1, 12, 8, kMtOwn, "the callback's base picture");
    MT_EXPECT(&f, 0, 1, 8, 8, kMtPillCell, "refused pillbox tile");
    MT_EXPECT(&f, 0, 0, 8, 8, kMtGrassCell, "grass tile");
    UT_ASSERT_MSG(f.asked == 2, "asked %d times, want once each for the pillbox "
                  "and the base", f.asked);
    UT_ASSERT_MSG(f.askedGround == 0, "asked about %d squares with no item",
                  f.askedGround);

    /* The simple view: the base marker is the callback's colour, and the
     * pillbox it refused keeps the allegiance colour. */
    f.asked = 0;
    f.askedGround = 0;
    mtDraw(&f, true, true);
    MT_EXPECT(&f, 1, 1, 8, 8, blue, "base marker in the callback's colour");
    MT_EXPECT(&f, 0, 1, 8, 8, good, "refused pillbox marker");
    MT_EXPECT(&f, 0, 0, 8, 8, mtGround(GRASS), "grass ground");
    UT_ASSERT_MSG(f.asked == 2, "asked %d times, want once each for the pillbox "
                  "and the base", f.asked);
    UT_ASSERT_MSG(f.askedGround == 0, "asked about %d squares with no item",
                  f.askedGround);

    /* A callback that answers for nothing leaves the game's own look. */
    f.answerBase = false;
    mtDraw(&f, false, true);
    MT_EXPECT(&f, 1, 1, 8, 8, kMtBaseCell, "base tile with nothing answered");

    mtClose(&f);
    return 0;
}
