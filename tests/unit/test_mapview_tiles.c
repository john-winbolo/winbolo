/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The classic map view's ground (test_mapview_tiles.c).
 *
 * mapViewDrawTiles draws the 17 by 17 back buffer of the classic view: each
 * square's tile from the sheet, the mine over it, then the fog over the
 * squares the player cannot see into. Its tiles and mines are drawn by
 * mapTerrainDraw, the Map Overview's ground function. oldMapViewDrawTiles
 * below is the loop that drew them before, kept here as the record of what
 * the classic view drew.
 *
 * Each case draws the same buffer through both into two software renderers,
 * each on its own surface, and compares every byte of the two surfaces. The
 * surfaces are larger than the buffer's squares reach, with the view's origin
 * away from 0,0, so a square drawn out of place, or anything drawn outside the
 * view, shows as a difference too.
 *
 * The buffer holds every tile number mapViewInit gives a sheet cell at least
 * once, mines on squares in plain sight and on hidden squares, and a hidden
 * pattern with the fog line running through it. The sheet is made here, not
 * read from data/: every pixel of every cell is a colour worked out from the
 * cell and the pixel's place in it, so a wrong cell or a cell drawn a pixel
 * out differs. The mine cell is clear on its left half and part clear on its
 * right, so the tile under a mine shows through it.
 *
 * Each case is one zoom and one sheet scale, drawn with no hidden view and
 * with a hidden view under the None, grey wash and Darker with fog edge looks,
 * at every edge offset from 0 to 15 art pixels across and, separately, down.
 * mapview_tiles_zoom1 draws every pair of the two offsets.
 *
 *   mapview_tiles_zoom1:          16-pixel squares from a sheet at scale 1.
 *   mapview_tiles_zoomN_sheet1:   16*N-pixel squares from a sheet at scale 1.
 *   mapview_tiles_zoomN_sheetN:   16*N-pixel squares from a sheet at scale N.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "tiles.h"            /* MINE_X / MINE_Y, TILE_SIZE_X / TILE_SIZE_Y */
#include "viewport_types.h"   /* screen, screenMines, screenHidden */
#include "client_render.h"    /* screenGetPos, screenIsMine */
#include "sprite_positions.h" /* mapViewInit, mapViewPosX / mapViewPosY */
#include "mapview.h"
#include "fog_look.h"
#include "fog_roads_draw.h"
#include "gfx_settings.h"     /* gfxGetFogStyle / gfxSetFogStyle */

/* The highest tile number mapViewInit gives a sheet cell, plus one. Every
 * number from 0 up to it goes in the buffer; the case checks that no number
 * above it has a cell. */
#define MVT_TILE_COUNT (CRATER_MIDDLE + 1)

/* Pixels left around everything the buffer's squares can reach. */
#define MVT_MARGIN 5

/* The colour each surface is cleared to before a draw. */
#define MVT_CLEAR_R 30
#define MVT_CLEAR_G 40
#define MVT_CLEAR_B 50

/* The tile, mine and fog drawing mapViewDrawTiles did before it drew its
 * tiles and mines through mapTerrainDraw. The cases below fail if the two
 * ever draw differently. */
static void oldMapViewDrawTiles(MapViewCtx *ctx, screen *value, screenMines *mineView,
                      screenHidden *hiddenView,
                      int originX, int originY, int tileW, int tileH,
                      int edgeX, int edgeY) {
  int ss = ctx->sheetScale;
  bool haveHidden = (hiddenView != NULL && *hiddenView != NULL);
  /* What the player has asked fog to look like. Read once: it cannot change
     part way through a frame, and the edge pass below has to agree with the
     wash about which look is being drawn. */
  FogStyle fogStyle = gfxGetFogStyle();
  BYTE fogR = 0, fogG = 0, fogB = 0;
  bool fogWashes = fogLookColour(fogStyle, &fogR, &fogG, &fogB) != 0;
  bool fogEdge = fogLookDrawsFogEdge(fogStyle) != 0;
  /* The hidden squares, kept as the tiles go down and washed over in one call
     once they are all down. Collected rather than drawn a square at a time so
     the tile blits stay one run the renderer can batch, and because the wash
     has to sit over the mine as well as the ground under it — both are what
     was last seen here. The whole back buffer at worst, which is what the
     walk below can mark. */
  SDL_FRect fog[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
  int fogCount = 0;
  /* The tiles themselves, and which of them are hidden, for the fog edge pass.
     Only the Darker with fog edge look needs them, so they are only filled for it:
     that look has to know what is beside a square as well as what is on it,
     which the blit loop does not otherwise ask. The hidden flags are the same
     ones the wash above is drawn from, so the band lands exactly on the line
     the wash draws. Row-major, the way fogEdgeMasks wants it. */
  BYTE edgeTiles[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
  BYTE edgeHidden[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
  BYTE x = 0, y = 0;
  bool done = FALSE;
  while (!done) {
    BYTE pos = screenGetPos(value, x, y);
    /* The whole back buffer, both spare columns and rows included: the border
       squares are on screen while the view is part way between two squares. */
    bool hidden = haveHidden && (*hiddenView)->hiddenItem[x][y];
    SDL_FRect src = mapViewAtlasSrc(mapViewPosX[pos], mapViewPosY[pos],
                                    TILE_SIZE_X, TILE_SIZE_Y, ss);
    SDL_FRect dest = {
      (float)(originX + ((int)x - 1) * tileW - edgeX),
      (float)(originY + ((int)y - 1) * tileH - edgeY),
      (float)tileW,
      (float)tileH
    };
    SDL_RenderTexture(ctx->renderer, ctx->tilesTex, &src, &dest);

    if (screenIsMine(mineView, x, y)) {
      SDL_FRect mineSrc = mapViewAtlasSrc(MINE_X, MINE_Y,
                                          TILE_SIZE_X, TILE_SIZE_Y, ss);
      SDL_RenderTexture(ctx->renderer, ctx->tilesTex, &mineSrc, &dest);
    }
    if (hidden) fog[fogCount++] = dest;
    if (fogEdge) {
      int slot = (int)y * MAIN_BACK_BUFFER_SIZE_X + (int)x;
      edgeTiles[slot] = pos;
      edgeHidden[slot] = (BYTE)(hidden ? 1 : 0);
    }

    x++;
    if (x == MAIN_BACK_BUFFER_SIZE_X) {
      x = 0; y++;
      if (y == MAIN_BACK_BUFFER_SIZE_Y) done = TRUE;
    }
  }

  /* The blend mode is put back rather than left on: the callers that draw
     rectangles after this one set the colour they want but not always the
     mode, and one of them runs with blending off. Nothing is drawn at all
     under the None look, which leaves remembered ground reading exactly like
     ground in plain sight. */
  if (fogCount > 0 && fogWashes) {
    SDL_BlendMode was = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(ctx->renderer, &was);
    SDL_SetRenderDrawBlendMode(ctx->renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ctx->renderer, fogR, fogG, fogB, FOG_LOOK_ALPHA);
    SDL_RenderFillRects(ctx->renderer, fog, fogCount);
    SDL_SetRenderDrawBlendMode(ctx->renderer, was);
  }

  /* The fog line itself, after the wash so the wash cannot take it back down.
     Only the hidden square right against a square in plain sight is banded,
     and the band is inside the hidden one: that is the line the darkening
     swallows over road, and firms up over everything else. fogEdgeMasks reads
     the hidden flags collected above, so the pass below only has to place the
     squares. */
  if (fogCount > 0 && fogEdge) {
    BYTE edges[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
    FogRoadPainter painter;
    int gx, gy; /* Looping variables */

    fogEdgeMasks(edgeTiles, edgeHidden, MAIN_BACK_BUFFER_SIZE_X,
                 MAIN_BACK_BUFFER_SIZE_Y, edges);
    fogRoadPainterBegin(&painter, ctx->renderer);
    for (gy = 0; gy < MAIN_BACK_BUFFER_SIZE_Y; gy++) {
      for (gx = 0; gx < MAIN_BACK_BUFFER_SIZE_X; gx++) {
        int slot = gy * MAIN_BACK_BUFFER_SIZE_X + gx;
        if (edges[slot] == 0) continue;
        fogRoadPainterSquare(&painter, edges[slot],
                             (float)(originX + (gx - 1) * tileW - edgeX),
                             (float)(originY + (gy - 1) * tileH - edgeY),
                             (float)tileW, (float)tileH);
      }
    }
    fogRoadPainterEnd(&painter);
  }
}

/* The back buffer every case draws. */
static struct screenObj       sMvtTiles;
static struct screenMineObj   sMvtMines;
static struct screenHiddenObj sMvtHidden;

/* Every tile number from 0 to MVT_TILE_COUNT - 1 in turn, row by row, then
 * round again; a mine on every third square along a diagonal stripe; and the
 * squares hidden in diagonal bands three squares wide in seven, so hidden and
 * open squares meet all over the buffer and mines fall on both. */
static void mvtFillBuffer(void) {
    int x, y;
    for (x = 0; x < MAIN_BACK_BUFFER_SIZE_X; x++) {
        for (y = 0; y < MAIN_BACK_BUFFER_SIZE_Y; y++) {
            int slot = y * MAIN_BACK_BUFFER_SIZE_X + x;
            sMvtTiles.screenItem[x][y]  = (BYTE)(slot % MVT_TILE_COUNT);
            sMvtMines.mineItem[x][y]    = ((x + 2 * y) % 3) == 0;
            sMvtHidden.hiddenItem[x][y] = ((x * 3 + y * 5) % 7) < 3;
        }
    }
}

/* The sheet at sheet scale ss: big enough for every cell mapViewInit names
 * and the mine. Each cell's colour comes from its place on the sheet (green
 * and the top of blue) and each pixel's from its place in the cell (red and
 * the rest of blue), so no two cells match and no two neighbouring pixels in
 * a cell match. Every pixel is solid except in the mine cell, whose left half
 * is clear and whose right half is part clear on every other row. */
static SDL_Surface *mvtMakeSheet(int ss) {
    int          artW = MINE_X + TILE_SIZE_X, artH = MINE_Y + TILE_SIZE_Y;
    int          cell = TILE_SIZE_X * ss;
    int          w, h, cols, sx, sy, i;
    SDL_Surface *s;

    for (i = 0; i < 256; i++) {
        artW = SDL_max(artW, mapViewPosX[i] + TILE_SIZE_X);
        artH = SDL_max(artH, mapViewPosY[i] + TILE_SIZE_Y);
    }
    w = artW * ss;
    h = artH * ss;
    cols = (w + cell - 1) / cell;

    s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    if (s == NULL) return NULL;
    for (sy = 0; sy < h; sy++) {
        Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + (size_t)sy * (size_t)s->pitch);
        for (sx = 0; sx < w; sx++) {
            int    lx = sx % cell, ly = sy % cell;
            int    idx = (sy / cell) * cols + (sx / cell);
            int    artX = sx / ss, artY = sy / ss;
            Uint32 r = (Uint32)((lx * 5 + ly * 11) & 0xFF);
            Uint32 g = (Uint32)(idx & 0xFF);
            Uint32 b = (Uint32)((((idx >> 8) & 3) << 6) | ((lx + 2 * ly) & 0x3F));
            Uint32 a = 255;
            if (artX >= MINE_X && artX < MINE_X + TILE_SIZE_X &&
                artY >= MINE_Y && artY < MINE_Y + TILE_SIZE_Y) {
                if (artX - MINE_X < TILE_SIZE_X / 2) {
                    a = 0;
                } else if (((artY - MINE_Y) & 1) != 0) {
                    a = 160;
                }
            }
            row[sx] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    return s;
}

/* Two software renderers, each on its own surface with its own copy of the
 * sheet: [0] draws through oldMapViewDrawTiles, [1] through mapViewDrawTiles. */
typedef struct {
    int           zoom, ss, tile;   /* tile = TILE_SIZE_X * zoom */
    int           originX, originY;
    int           w, h;
    SDL_Surface  *surface[2];
    SDL_Renderer *renderer[2];
    SDL_Texture  *sheet[2];
} MvtFixture;

static void mvtClose(MvtFixture *f) {
    int i;
    for (i = 0; i < 2; i++) {
        if (f->sheet[i]) SDL_DestroyTexture(f->sheet[i]);
        if (f->renderer[i]) SDL_DestroyRenderer(f->renderer[i]);
        if (f->surface[i]) SDL_DestroySurface(f->surface[i]);
    }
    SDL_zerop(f);
}

/* The origin is two squares and the margin in from the surface's top-left,
 * so square 0,0 of the buffer, one square up and left of the origin less up
 * to 15 art pixels, is still on the surface; the surface runs on past the
 * last square by the margin. The two sides differ by a pixel so a swapped x
 * and y would show. */
static bool mvtOpen(MvtFixture *f, int zoom, int ss) {
    SDL_Surface *sheet;
    int          i;

    SDL_zerop(f);
    f->zoom    = zoom;
    f->ss      = ss;
    f->tile    = TILE_SIZE_X * zoom;
    f->originX = 2 * f->tile + MVT_MARGIN;
    f->originY = 2 * f->tile + MVT_MARGIN + 1;
    f->w = f->originX + (MAIN_BACK_BUFFER_SIZE_X - 1) * f->tile + MVT_MARGIN;
    f->h = f->originY + (MAIN_BACK_BUFFER_SIZE_Y - 1) * f->tile + MVT_MARGIN;

    sheet = mvtMakeSheet(ss);
    if (sheet == NULL) return false;
    for (i = 0; i < 2; i++) {
        f->surface[i] = SDL_CreateSurface(f->w, f->h, SDL_PIXELFORMAT_ARGB8888);
        if (f->surface[i] == NULL) break;
        f->renderer[i] = SDL_CreateSoftwareRenderer(f->surface[i]);
        if (f->renderer[i] == NULL) break;
        f->sheet[i] = SDL_CreateTextureFromSurface(f->renderer[i], sheet);
        if (f->sheet[i] == NULL) break;
        SDL_SetTextureBlendMode(f->sheet[i], SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(f->sheet[i], SDL_SCALEMODE_NEAREST);
    }
    SDL_DestroySurface(sheet);
    return i == 2;
}

static void mvtDraw(MvtFixture *f, int which, screenHidden *hidden,
                    int edgeX, int edgeY) {
    SDL_Renderer *r = f->renderer[which];
    screen        value = &sMvtTiles;
    screenMines   mines = &sMvtMines;
    MapViewCtx    ctx;

    SDL_zero(ctx);
    ctx.renderer   = r;
    ctx.tilesTex   = f->sheet[which];
    ctx.zoomFactor = f->zoom;
    ctx.sheetScale = f->ss;
    ctx.scale      = (float)f->zoom;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, MVT_CLEAR_R, MVT_CLEAR_G, MVT_CLEAR_B, 255);
    SDL_RenderClear(r);
    if (which == 0) {
        oldMapViewDrawTiles(&ctx, &value, &mines, hidden, f->originX, f->originY,
                            f->tile, f->tile, edgeX, edgeY);
    } else {
        mapViewDrawTiles(&ctx, &value, &mines, hidden, f->originX, f->originY,
                         f->tile, f->tile, edgeX, edgeY);
    }
    SDL_FlushRenderer(r);
}

/* True when the two surfaces hold the same bytes, row by row. Otherwise the
 * first pixel that differs, and its two values. */
static bool mvtSame(const MvtFixture *f, int *atX, int *atY, Uint32 *was,
                    Uint32 *now) {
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
            *was = a[x];
            *now = b[x];
            return false;
        }
    }
    return true;
}

/* The views each offset pair is drawn under: no hidden view, then a hidden
 * view under each fog look. */
typedef struct {
    bool        haveHidden;
    FogStyle    style;
    const char *name;
} MvtLook;

static const MvtLook kMvtLooks[] = {
    { false, FOG_STYLE_DEFAULT,   "no hidden view" },
    { true,  FOG_STYLE_NONE,      "hidden view, fog look None" },
    { true,  FOG_STYLE_GREY,      "hidden view, grey wash" },
    { true,  FOG_STYLE_DARK_EDGE, "hidden view, Darker with fog edge" },
};

/* Draws the buffer at the given zoom and sheet scale through both, at every
 * edge offset 0..15 art pixels across with none down and down with none
 * across, or every pair of the two when fullCross is set, under each look,
 * and fails on the first byte that differs. */
static int mvtRun(int zoom, int ss, bool fullCross) {
    FogStyle     found = gfxGetFogStyle();
    screenHidden hiddenPtr = &sMvtHidden;
    MvtFixture   f;
    int          rc = 0;
    int          i, look, ex, ey;
    int          minedOpen = 0, minedHidden = 0, edgeSquares = 0;
    BYTE         edgeTiles[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
    BYTE         edgeHidden[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
    BYTE         edges[MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y];
    bool         seen[MVT_TILE_COUNT];

    SDL_zero(f);
    mapViewInit();
    mvtFillBuffer();

    /* The buffer is worth comparing: every tile number with a cell is in it,
     * mines lie on open and on hidden squares where screenIsMine shows them,
     * and the fog edge look has a line to band. */
    for (i = MVT_TILE_COUNT; i < 256; i++) {
        UT_CHECK_MSG(mapViewPosX[i] == 0 && mapViewPosY[i] == 0,
                     "tile %d has a sheet cell but is not in the buffer", i);
    }
    memset(seen, 0, sizeof(seen));
    {
        screen      value = &sMvtTiles;
        screenMines mines = &sMvtMines;
        BYTE        x, y;
        for (x = 0; x < MAIN_BACK_BUFFER_SIZE_X; x++) {
            for (y = 0; y < MAIN_BACK_BUFFER_SIZE_Y; y++) {
                int slot = (int)y * MAIN_BACK_BUFFER_SIZE_X + (int)x;
                BYTE pos = screenGetPos(&value, x, y);
                if (pos < MVT_TILE_COUNT) seen[pos] = true;
                if (screenIsMine(&mines, x, y)) {
                    if (sMvtHidden.hiddenItem[x][y]) {
                        minedHidden++;
                    } else {
                        minedOpen++;
                    }
                }
                edgeTiles[slot]  = pos;
                edgeHidden[slot] = (BYTE)(sMvtHidden.hiddenItem[x][y] ? 1 : 0);
            }
        }
    }
    for (i = 0; i < MVT_TILE_COUNT; i++) {
        UT_CHECK_MSG(seen[i], "tile %d is not in the buffer", i);
    }
    UT_CHECK_MSG(minedOpen > 0 && minedHidden > 0,
                 "mines on %d open and %d hidden squares", minedOpen, minedHidden);
    fogEdgeMasks(edgeTiles, edgeHidden, MAIN_BACK_BUFFER_SIZE_X,
                 MAIN_BACK_BUFFER_SIZE_Y, edges);
    for (i = 0; i < MAIN_BACK_BUFFER_SIZE_X * MAIN_BACK_BUFFER_SIZE_Y; i++) {
        if (edges[i] != 0) edgeSquares++;
    }
    UT_CHECK_MSG(edgeSquares > 0, "no square of the buffer gets a fog edge band");

    UT_CHECK_MSG(mvtOpen(&f, zoom, ss), "software renderers and sheet: %s",
                 SDL_GetError());

    for (look = 0; look < (int)(sizeof(kMvtLooks) / sizeof(kMvtLooks[0])); look++) {
        screenHidden *hidden = kMvtLooks[look].haveHidden ? &hiddenPtr : NULL;
        gfxSetFogStyle(kMvtLooks[look].style);
        for (ey = 0; ey < TILE_SIZE_Y; ey++) {
            for (ex = 0; ex < TILE_SIZE_X; ex++) {
                int    atX = 0, atY = 0;
                Uint32 was = 0, now = 0;
                if (!fullCross && ex != 0 && ey != 0) continue;
                mvtDraw(&f, 0, hidden, ex * zoom, ey * zoom);
                mvtDraw(&f, 1, hidden, ex * zoom, ey * zoom);
                UT_CHECK_MSG(mvtSame(&f, &atX, &atY, &was, &now),
                             "zoom %d, sheet scale %d, %s, edge %d,%d art pixels: "
                             "pixel %d,%d is 0x%08X, was 0x%08X",
                             zoom, ss, kMvtLooks[look].name, ex, ey, atX, atY,
                             (unsigned)now, (unsigned)was);
            }
        }
    }

done:
    mvtClose(&f);
    gfxSetFogStyle(found);
    return rc;
}

int run_mapview_tiles_zoom1(void)        { return mvtRun(1, 1, true); }
int run_mapview_tiles_zoom2_sheet1(void) { return mvtRun(2, 1, false); }
int run_mapview_tiles_zoom2_sheet2(void) { return mvtRun(2, 2, false); }
int run_mapview_tiles_zoom3_sheet1(void) { return mvtRun(3, 1, false); }
int run_mapview_tiles_zoom3_sheet3(void) { return mvtRun(3, 3, false); }
int run_mapview_tiles_zoom4_sheet1(void) { return mvtRun(4, 1, false); }
int run_mapview_tiles_zoom4_sheet4(void) { return mvtRun(4, 4, false); }
