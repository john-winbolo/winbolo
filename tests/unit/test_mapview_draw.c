/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The tank drawers' callback (test_mapview_draw.c).
 *
 * mapViewDrawTanks and mapViewDrawTankMarkers ask MapViewCtx.tankLook about
 * each tank in the list when it is set. A tank it answers for is drawn from
 * the picture it gives (the sprite view) or in the colour it gives (the
 * triangles of the simple view); a tank it refuses, and every tank when it
 * is NULL, is drawn in the game's own look. These cases draw a list built
 * with screenTanksAddItem into a software renderer on a surface and read the
 * pixels back.
 *
 * The sheet is made here, not read from data/: every pixel is a colour worked
 * out from its place on the sheet, so a tank drawn from the wrong cell, or a
 * pixel out, shows as a difference between two draws. The cell of TANK_EVIL_0
 * is one solid colour that no other pixel has, so a square drawn from it can
 * be checked by colour: the software renderer cuts a source rect to whole
 * pixels, so the 15.9-pixel source mapViewAtlasSrc gives a cell is read as 15
 * and stretched, and a square's pixels are not the cell's one for one.
 *
 *   mapview_draw_tanks_look: the square of the tank the callback answers for
 *       holds the callback's picture, the square of the tank it refuses holds
 *       the sheet's cell for that tank's frame, and a tank whose frame is not
 *       a tank frame is still not drawn though the callback answers for it.
 *   mapview_draw_tanks_unchanged: with no callback the drawer writes the same
 *       bytes as with a callback that refuses every tank (and fills in its
 *       answer before refusing), in each animation mode, at two scales.
 *   mapview_draw_tank_markers_look: the triangle of the tank the callback
 *       answers for is the callback's colour; the others, and all of them
 *       with no callback, are white for the player's own tank and the good
 *       and evil marker colours for the rest; and no callback writes the same
 *       bytes as one that refuses every tank.
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "tiles.h"            /* TANK_*_X / Y, TILE_SIZE_X / TILE_SIZE_Y */
#include "screentank.h"
#include "mapview.h"
#include "map_colours.h"
#include "gfx_settings.h"     /* gfxGetAnimSmoothness / gfxSetAnimSmoothness */

/* The sheet, in art pixels. Wider and taller than any tank cell reaches. */
#define MD_SHEET_W 1024
#define MD_SHEET_H 512

/* A frame past the last tank frame: the drawers skip it. */
#define MD_NOT_A_TANK 200

typedef struct { Uint8 r, g, b; } MdRgb;

/* The colour each surface is cleared to, the callback's picture, the solid
 * TANK_EVIL_0 cell and the callback's marker colour. The rest of the sheet's
 * pixels all have an odd blue, so none of them is any of the first three. */
static const MdRgb      kMdClear    = { 30, 40, 50 };
static const MdRgb      kMdOwn      = { 255, 128, 0 };
static const MdRgb      kMdEvilCell = { 60, 200, 96 };
static const SDL_FColor kMdMarker = { 1.0f, 0.0f, 1.0f, 1.0f };

/* What the callback does. answer has bit n set for each tank number n it
 * answers for. asked collects a bit for every tank number it was asked
 * about, and dirty counts the calls whose answer did not arrive zeroed. */
typedef struct {
    SDL_Texture *own;
    unsigned     answer;
    bool         fillRefused;   /* fill in the answer before refusing */
    unsigned     asked;
    int          dirty;
} MdLook;

static bool mdLook(void *user, BYTE itemNum, MapViewTankLook *out) {
    MdLook *l = (MdLook *)user;
    bool    answers = itemNum < 32 && (l->answer & (1u << itemNum)) != 0;

    if (itemNum < 32) l->asked |= 1u << itemNum;
    if (out->tex != NULL || out->src.w != 0.0f || out->marker.a != 0.0f) {
        l->dirty++;
    }
    if (!answers && !l->fillRefused) return false;
    out->tex    = l->own;
    out->src.x  = 0.0f;
    out->src.y  = 0.0f;
    out->src.w  = (float)TILE_SIZE_X;
    out->src.h  = (float)TILE_SIZE_Y;
    out->marker = kMdMarker;
    return answers;
}

/* Two software renderers, each on its own surface with its own copy of the
 * sheet and of the callback's picture. tile is the screen pixels a square
 * covers: TILE_SIZE_X at scale 1. */
typedef struct {
    int           tile;
    int           w, h;
    SDL_Surface  *sheetSurface;
    SDL_Surface  *surface[2];
    SDL_Renderer *renderer[2];
    SDL_Texture  *sheet[2];
    SDL_Texture  *own[2];
} MdFixture;

static void mdClose(MdFixture *f) {
    int i;
    for (i = 0; i < 2; i++) {
        if (f->own[i]) SDL_DestroyTexture(f->own[i]);
        if (f->sheet[i]) SDL_DestroyTexture(f->sheet[i]);
        if (f->renderer[i]) SDL_DestroyRenderer(f->renderer[i]);
        if (f->surface[i]) SDL_DestroySurface(f->surface[i]);
    }
    if (f->sheetSurface) SDL_DestroySurface(f->sheetSurface);
    SDL_zerop(f);
}

/* Every pixel solid, its red and green the low bytes of its x and y and its
 * blue the high bits of both, so no two pixels of the sheet match; then the
 * cell of TANK_EVIL_0 filled with kMdEvilCell. */
static SDL_Surface *mdMakeSheet(void) {
    SDL_Surface *s = SDL_CreateSurface(MD_SHEET_W, MD_SHEET_H,
                                       SDL_PIXELFORMAT_ARGB8888);
    SDL_Rect     evil = { TANK_EVIL_0_X, TANK_EVIL_0_Y, TILE_SIZE_X, TILE_SIZE_Y };
    int          x, y;
    if (s == NULL) return NULL;
    for (y = 0; y < MD_SHEET_H; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + (size_t)y * (size_t)s->pitch);
        for (x = 0; x < MD_SHEET_W; x++) {
            Uint32 r = (Uint32)(x & 0xFF);
            Uint32 g = (Uint32)(y & 0xFF);
            Uint32 b = (Uint32)(((x >> 8) << 6) | ((y >> 8) << 4) | 7);
            row[x] = (255u << 24) | (r << 16) | (g << 8) | b;
        }
    }
    SDL_FillSurfaceRect(s, &evil, SDL_MapSurfaceRGBA(s, kMdEvilCell.r, kMdEvilCell.g,
                                                     kMdEvilCell.b, 255));
    return s;
}

static bool mdOpen(MdFixture *f, int squaresW, int squaresH, int tile) {
    SDL_Surface *own;
    int          i;

    SDL_zerop(f);
    f->tile = tile;
    f->w    = squaresW * tile;
    f->h    = squaresH * tile;
    f->sheetSurface = mdMakeSheet();
    if (f->sheetSurface == NULL) return false;
    own = SDL_CreateSurface(TILE_SIZE_X, TILE_SIZE_Y, SDL_PIXELFORMAT_ARGB8888);
    if (own == NULL) return false;
    SDL_FillSurfaceRect(own, NULL,
                        SDL_MapSurfaceRGBA(own, kMdOwn.r, kMdOwn.g, kMdOwn.b, 255));
    for (i = 0; i < 2; i++) {
        f->surface[i] = SDL_CreateSurface(f->w, f->h, SDL_PIXELFORMAT_ARGB8888);
        if (f->surface[i] == NULL) break;
        f->renderer[i] = SDL_CreateSoftwareRenderer(f->surface[i]);
        if (f->renderer[i] == NULL) break;
        f->sheet[i] = SDL_CreateTextureFromSurface(f->renderer[i], f->sheetSurface);
        if (f->sheet[i] == NULL) break;
        SDL_SetTextureBlendMode(f->sheet[i], SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(f->sheet[i], SDL_SCALEMODE_NEAREST);
        f->own[i] = SDL_CreateTextureFromSurface(f->renderer[i], own);
        if (f->own[i] == NULL) break;
        SDL_SetTextureScaleMode(f->own[i], SDL_SCALEMODE_NEAREST);
    }
    SDL_DestroySurface(own);
    return i == 2;
}

/* The context both drawers are handed: the sheet at sheet scale 1, no padded
 * atlas, and the callback given. */
static MapViewCtx mdCtx(MdFixture *f, int which, MapViewTankLookFn fn,
                        void *user) {
    MapViewCtx ctx;
    SDL_zero(ctx);
    ctx.renderer     = f->renderer[which];
    ctx.tilesTex     = f->sheet[which];
    ctx.zoomFactor   = 1;
    ctx.sheetScale   = 1;
    ctx.scale        = (float)f->tile / (float)TILE_SIZE_X;
    ctx.tankLook     = fn;
    ctx.tankLookUser = user;
    return ctx;
}

static void mdClear(MdFixture *f, int which) {
    SDL_SetRenderDrawBlendMode(f->renderer[which], SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(f->renderer[which], kMdClear.r, kMdClear.g, kMdClear.b, 255);
    SDL_RenderClear(f->renderer[which]);
}

/* The lists' square 0,0 at the surface's top-left: the drawers place it at
 * originX - tileW - edgeX. */
static void mdDrawTanks(MdFixture *f, int which, screenTanks *tks,
                        MapViewTankLookFn fn, void *user) {
    MapViewCtx ctx  = mdCtx(f, which, fn, user);
    float      tile = (float)f->tile;
    mdClear(f, which);
    mapViewDrawTanks(&ctx, tks, tile, tile, tile, tile, 0.0f, 0.0f);
    SDL_FlushRenderer(f->renderer[which]);
}

static void mdDrawMarkers(MdFixture *f, int which, screenTanks *tks,
                          MapViewTankLookFn fn, void *user) {
    MapViewCtx ctx  = mdCtx(f, which, fn, user);
    float      tile = (float)f->tile;
    mdClear(f, which);
    mapViewDrawTankMarkers(&ctx, tks, 0.0f, 0.0f, tile, tile);
    SDL_FlushRenderer(f->renderer[which]);
}

static MdRgb mdPixel(SDL_Surface *s, int x, int y) {
    MdRgb c = { 0, 0, 0 };
    Uint8 a = 0;
    SDL_ReadSurfacePixel(s, x, y, &c.r, &c.g, &c.b, &a);
    return c;
}

static bool mdSameRgb(MdRgb a, MdRgb b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

/* Within a step or two: a float colour drawn into 8-bit channels may round
 * either way. */
static bool mdNear(MdRgb c, MdRgb want) {
    return abs((int)c.r - (int)want.r) <= 2 && abs((int)c.g - (int)want.g) <= 2 &&
           abs((int)c.b - (int)want.b) <= 2;
}

static MdRgb mdFromFColor(SDL_FColor c) {
    MdRgb out;
    out.r = (Uint8)(c.r * 255.0f + 0.5f);
    out.g = (Uint8)(c.g * 255.0f + 0.5f);
    out.b = (Uint8)(c.b * 255.0f + 0.5f);
    return out;
}

/* True when the two surfaces hold the same bytes. Otherwise the first pixel
 * that differs. */
static bool mdSame(const MdFixture *f, int *atX, int *atY) {
    int y;
    for (y = 0; y < f->h; y++) {
        const Uint32 *a = (const Uint32 *)((const Uint8 *)f->surface[0]->pixels +
                                           (size_t)y * (size_t)f->surface[0]->pitch);
        const Uint32 *b = (const Uint32 *)((const Uint8 *)f->surface[1]->pixels +
                                           (size_t)y * (size_t)f->surface[1]->pitch);
        if (memcmp(a, b, (size_t)f->w * sizeof(Uint32)) != 0) {
            int x;
            for (x = 0; x < f->w && a[x] == b[x]; x++) {
            }
            *atX = x;
            *atY = y;
            return false;
        }
    }
    return true;
}

/* A tank on a whole square, facing north. */
static void mdAddTank(screenTanks *tks, BYTE mx, BYTE my, BYTE frame) {
    char name[] = "";
    screenTanksAddItem(tks, mx, my, 0, 0, frame, 0, name, 0, 0, 0);
}

int run_mapview_draw_tanks_look(void) {
    GfxAnimSmoothness found = gfxGetAnimSmoothness();
    MdFixture         f;
    screenTanks       tks;
    MdLook            look;
    int               rc = 0;
    int               i;
    /* Pixels across a square, the corners and the middle. */
    static const int  kAt[] = { 0, 2, 8, 13, 15 };

    SDL_zero(f);
    SDL_zero(look);
    gfxSetAnimSmoothness(GFX_ANIM_SMOOTH);
    UT_CHECK_MSG(mdOpen(&f, 7, 3, TILE_SIZE_X), "software renderers and sheet: %s",
                 SDL_GetError());

    screenTanksCreate(&tks);
    mdAddTank(&tks, 1, 1, TANK_GOOD_0);     /* tank 1: answered */
    mdAddTank(&tks, 3, 1, TANK_EVIL_0);     /* tank 2: refused */
    mdAddTank(&tks, 5, 1, MD_NOT_A_TANK);   /* tank 3: answered, not a tank */

    look.own    = f.own[0];
    look.answer = (1u << 1) | (1u << 3);
    mdDrawTanks(&f, 0, &tks, mdLook, &look);

    UT_CHECK_MSG(look.asked == ((1u << 1) | (1u << 2) | (1u << 3)),
                 "asked about tanks 0x%X, want 1, 2 and 3", look.asked);
    UT_CHECK_MSG(look.dirty == 0, "%d answers did not arrive zeroed", look.dirty);

    for (i = 0; i < (int)(sizeof(kAt) / sizeof(kAt[0])); i++) {
        int   px = kAt[i], py = kAt[(i + 2) % 5];
        MdRgb got;

        /* Tank 1's square is the callback's picture, all of it. */
        got = mdPixel(f.surface[0], 1 * TILE_SIZE_X + px, 1 * TILE_SIZE_Y + py);
        UT_CHECK_MSG(mdSameRgb(got, kMdOwn),
                     "answered tank, pixel %d,%d is %d,%d,%d, want the callback's "
                     "picture", px, py, got.r, got.g, got.b);

        /* Tank 2's square is the sheet's cell for TANK_EVIL_0. */
        got = mdPixel(f.surface[0], 3 * TILE_SIZE_X + px, 1 * TILE_SIZE_Y + py);
        UT_CHECK_MSG(mdSameRgb(got, kMdEvilCell),
                     "refused tank, pixel %d,%d is %d,%d,%d, want the sheet's "
                     "TANK_EVIL_0 cell", px, py, got.r, got.g, got.b);

        /* Tank 3's frame is no tank's, so nothing is drawn for it. */
        got = mdPixel(f.surface[0], 5 * TILE_SIZE_X + px, 1 * TILE_SIZE_Y + py);
        UT_CHECK_MSG(mdSameRgb(got, kMdClear),
                     "tank with no tank frame, pixel %d,%d is %d,%d,%d, want the "
                     "cleared colour", px, py, got.r, got.g, got.b);

        /* The picture is one square: the squares beside it are untouched. */
        got = mdPixel(f.surface[0], 0 * TILE_SIZE_X + px, 1 * TILE_SIZE_Y + py);
        UT_CHECK_MSG(mdSameRgb(got, kMdClear), "square left of the answered tank, "
                     "pixel %d,%d is %d,%d,%d", px, py, got.r, got.g, got.b);
        got = mdPixel(f.surface[0], 2 * TILE_SIZE_X + px, 1 * TILE_SIZE_Y + py);
        UT_CHECK_MSG(mdSameRgb(got, kMdClear), "square right of the answered tank, "
                     "pixel %d,%d is %d,%d,%d", px, py, got.r, got.g, got.b);
        got = mdPixel(f.surface[0], 1 * TILE_SIZE_X + px, 2 * TILE_SIZE_Y + py);
        UT_CHECK_MSG(mdSameRgb(got, kMdClear), "square below the answered tank, "
                     "pixel %d,%d is %d,%d,%d", px, py, got.r, got.g, got.b);
    }

done:
    mdClose(&f);
    gfxSetAnimSmoothness(found);
    return rc;
}

int run_mapview_draw_tanks_unchanged(void) {
    /* Every allegiance and boat, at fine positions inside their squares and
     * facings that include diagonals, so Classic's diagonal snap and the
     * smooth modes' sub-pixel placement both come into it; and one frame
     * that is no tank's. wx >> 4 == px and wy >> 4 == py, as the game's
     * lists have them. */
    static const struct {
        BYTE mx, my, px, py, frame, wx, wy, angle;
    } kTanks[] = {
        { 1, 1,  0,  0, TANK_SELF_0,          0x00, 0x00,   0 },
        { 2, 1,  5,  3, TANK_SELF_0 + 5,      0x5A, 0x3C,  80 },
        { 3, 2, 15,  9, TANK_SELFBOAT_0 + 2,  0xF7, 0x9B,  32 },
        { 4, 1,  8,  8, TANK_GOOD_0 + 7,      0x88, 0x81, 112 },
        { 5, 2,  2, 14, TANK_GOODBOAT_0 + 12, 0x2F, 0xE4, 192 },
        { 6, 1, 11,  1, TANK_EVIL_0 + 15,     0xB3, 0x1A, 240 },
        { 7, 2,  4,  7, TANK_EVILBOAT_15,     0x4C, 0x70, 250 },
        { 2, 2,  0,  0, MD_NOT_A_TANK,        0x00, 0x00,   0 },
    };
    static const GfxAnimSmoothness kModes[] = {
        GFX_ANIM_CLASSIC, GFX_ANIM_MATCH_PIXELATION, GFX_ANIM_SMOOTH
    };
    GfxAnimSmoothness found = gfxGetAnimSmoothness();
    MdFixture         f;
    screenTanks       tks;
    MdLook            look;
    int               rc = 0;
    int               i, m, zoom;

    SDL_zero(f);
    screenTanksCreate(&tks);
    for (i = 0; i < (int)(sizeof(kTanks) / sizeof(kTanks[0])); i++) {
        char name[] = "";
        screenTanksAddItem(&tks, kTanks[i].mx, kTanks[i].my, kTanks[i].px,
                           kTanks[i].py, kTanks[i].frame, 0, name, kTanks[i].wx,
                           kTanks[i].wy, kTanks[i].angle);
    }

    for (zoom = 1; zoom <= 2; zoom++) {
        UT_CHECK_MSG(mdOpen(&f, 10, 4, TILE_SIZE_X * zoom),
                     "software renderers and sheet: %s", SDL_GetError());
        for (m = 0; m < (int)(sizeof(kModes) / sizeof(kModes[0])); m++) {
            int atX = 0, atY = 0;
            gfxSetAnimSmoothness(kModes[m]);
            SDL_zero(look);
            look.own         = f.own[1];
            look.fillRefused = true;
            mdDrawTanks(&f, 0, &tks, NULL, NULL);
            mdDrawTanks(&f, 1, &tks, mdLook, &look);
            UT_CHECK_MSG(look.asked == 0x1FEu,
                         "zoom %d, mode %d: asked about tanks 0x%X, want 1 to 8",
                         zoom, (int)kModes[m], look.asked);
            UT_CHECK_MSG(mdSame(&f, &atX, &atY),
                         "zoom %d, mode %d: pixel %d,%d differs between no "
                         "callback and a callback that refuses every tank",
                         zoom, (int)kModes[m], atX, atY);
        }
        mdClose(&f);
    }

done:
    mdClose(&f);
    gfxSetAnimSmoothness(found);
    return rc;
}

int run_mapview_draw_tank_markers_look(void) {
    /* At 32 pixels a square the triangle's radius is 14.4 and its incentre,
     * the middle of the fill, is about 6 pixels below the tank's centre with
     * more than 7 pixels of fill all round it; the pixel 6 below the centre
     * is well inside the fill whichever way a float rounds. */
    const int         tile = 2 * TILE_SIZE_X;
    const int         fillDown = 6;
    GfxAnimSmoothness found = gfxGetAnimSmoothness();
    MdFixture         f;
    screenTanks       tks;
    MdLook            look;
    MdRgb             white = { 255, 255, 255 };
    MdRgb             good  = mdFromFColor(mapColourMarkerGood());
    MdRgb             evil  = mdFromFColor(mapColourMarkerEvil());
    MdRgb             own   = mdFromFColor(kMdMarker);
    int               rc = 0;
    int               atX = 0, atY = 0;
    int               i;
    /* Tank n on square (2n - 1, 1). */
    static const BYTE kFrames[] = { TANK_SELF_0, TANK_GOOD_0, TANK_EVIL_0 };
    MdRgb             byFrame[3];

    SDL_zero(f);
    byFrame[0] = white;
    byFrame[1] = good;
    byFrame[2] = evil;

    /* The four colours are apart, or the checks below would prove nothing. */
    UT_CHECK_MSG(!mdNear(own, white) && !mdNear(own, good) && !mdNear(own, evil) &&
                 !mdNear(good, evil) && !mdNear(good, white) && !mdNear(evil, white),
                 "marker colours too close: good %d,%d,%d evil %d,%d,%d",
                 good.r, good.g, good.b, evil.r, evil.g, evil.b);

    gfxSetAnimSmoothness(GFX_ANIM_SMOOTH);
    UT_CHECK_MSG(mdOpen(&f, 7, 3, tile), "software renderers and sheet: %s",
                 SDL_GetError());

    screenTanksCreate(&tks);
    for (i = 0; i < 3; i++) mdAddTank(&tks, (BYTE)(2 * i + 1), 1, kFrames[i]);

    /* The callback answers for tank 1, the player's own, and refuses the
     * other two. */
    SDL_zero(look);
    look.answer = 1u << 1;
    mdDrawMarkers(&f, 0, &tks, mdLook, &look);
    UT_CHECK_MSG((look.asked & 0xEu) == 0xEu,
                 "asked about tanks 0x%X, want 1, 2 and 3", look.asked);
    UT_CHECK_MSG(look.dirty == 0, "%d answers did not arrive zeroed", look.dirty);
    for (i = 0; i < 3; i++) {
        int   cx = (2 * i + 1) * tile + tile / 2;
        int   cy = tile + tile / 2 + fillDown;
        MdRgb got = mdPixel(f.surface[0], cx, cy);
        MdRgb want = i == 0 ? own : byFrame[i];
        UT_CHECK_MSG(mdNear(got, want),
                     "with the callback, tank %d's triangle is %d,%d,%d at %d,%d, "
                     "want %d,%d,%d", i + 1, got.r, got.g, got.b, cx, cy, want.r,
                     want.g, want.b);
    }

    /* No callback: every tank in its allegiance colour. */
    mdDrawMarkers(&f, 0, &tks, NULL, NULL);
    for (i = 0; i < 3; i++) {
        int   cx = (2 * i + 1) * tile + tile / 2;
        int   cy = tile + tile / 2 + fillDown;
        MdRgb got = mdPixel(f.surface[0], cx, cy);
        UT_CHECK_MSG(mdNear(got, byFrame[i]),
                     "without a callback, tank %d's triangle is %d,%d,%d at %d,%d, "
                     "want %d,%d,%d", i + 1, got.r, got.g, got.b, cx, cy,
                     byFrame[i].r, byFrame[i].g, byFrame[i].b);
    }

    /* A callback that fills in its answer and refuses every tank draws the
     * same bytes as none. */
    SDL_zero(look);
    look.fillRefused = true;
    mdDrawMarkers(&f, 1, &tks, mdLook, &look);
    UT_CHECK_MSG(mdSame(&f, &atX, &atY),
                 "pixel %d,%d differs between no callback and a callback that "
                 "refuses every tank", atX, atY);

done:
    mdClose(&f);
    gfxSetAnimSmoothness(found);
    return rc;
}
