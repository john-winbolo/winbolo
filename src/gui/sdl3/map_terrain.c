/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Name:          map_terrain.c
 * Purpose:       See map_terrain.h.
 */

#include "map_terrain.h"

#include "mapview.h"             /* mapViewAtlasSrc; global.h's MAX_PILLS and MAX_BASES */
#include "sprite_positions.h"    /* mapViewPosX / mapViewPosY */
#include "../tiles.h"            /* MINE_X / MINE_Y, TILE_SIZE_X / TILE_SIZE_Y */
#include "map_colours.h"         /* mapColourTerrain, mapColourItemKind, the marker colours */
#include "map_markers.h"         /* the pill disc and the base square */

/* A pill or base square seen during the ground pass, held back so its marker
 * goes on after the ground: a marker's minimum size can run a fraction past
 * its square, and the next square's block would clip it. The colour is the
 * item callback's when it answered for the square. */
typedef struct {
    int           mx, my;
    MapColourItem kind;
    bool          haveColour;
    SDL_FColor    colour;
} MapTerrainItemHit;

/* A pill or a base, for the zooms where its sprite is too small to read: the
 * shapes are map_markers.h's, and what is on the square decides which shape
 * and, unless the caller gave one, which allegiance colour. A pill draws the
 * same whatever its health: at these sizes there is no room to show it. */
static void mapTerrainDrawItem(SDL_Renderer *r, const SDL_FRect *dest,
                               const MapTerrainItemHit *hit) {
    bool       base  = hit->kind >= MAP_COLOUR_ITEM_BASE_GOOD;
    SDL_FColor color = mapColourMarkerEvil();
    float      radius, cx, cy;

    if (hit->haveColour) {
        color = hit->colour;
    } else if (hit->kind == MAP_COLOUR_ITEM_PILL_GOOD ||
               hit->kind == MAP_COLOUR_ITEM_BASE_GOOD) {
        color = mapColourMarkerGood();
    } else if (hit->kind == MAP_COLOUR_ITEM_BASE_NEUTRAL) {
        color = mapColourMarkerNeutral();
    }
    radius = base ? SDL_max(2.5f, dest->w * 0.42f) : SDL_max(2.0f, dest->w * 0.36f);
    cx = dest->x + dest->w / 2;
    cy = dest->y + dest->h / 2;
    if (base) {
        mapMarkerBase(r, cx, cy, radius, color);
    } else {
        mapMarkerPill(r, cx, cy, radius, color);
    }
}

static void mapTerrainDrawItems(SDL_Renderer *r, const MapTerrainItemHit *hits,
                                int count, float originX, float originY,
                                float tilePx) {
    int i;
    for (i = 0; i < count; i++) {
        SDL_FRect dest = { originX + (float)hits[i].mx * tilePx,
                           originY + (float)hits[i].my * tilePx, tilePx, tilePx };
        mapTerrainDrawItem(r, &dest, &hits[i]);
    }
}

void mapTerrainDraw(const MapTerrain *t, int left, int top, int right,
                    int bottom, float originX, float originY, float tilePx) {
    SDL_Renderer *r;
    SDL_FRect     mineSrc;
    /* The pill and base squares met on the way, drawn after the ground. A map
     * holds MAX_PILLS + MAX_BASES items, but a view's memory can keep a moved
     * item's old square as well as its new one, so a full list is drawn out
     * and started again rather than trusted never to fill. */
    MapTerrainItemHit hits[MAX_PILLS + MAX_BASES];
    int               hitCount = 0;
    SDL_BlendMode     oldBlend = SDL_BLENDMODE_NONE;
    int               mx, my;

    if (t == NULL || t->renderer == NULL || t->square == NULL) return;
    r = t->renderer;

    mineSrc = mapViewAtlasSrc(MINE_X, MINE_Y, TILE_SIZE_X, TILE_SIZE_Y,
                              t->sheetScale);

    if (t->simple) {
        SDL_GetRenderDrawBlendMode(r, &oldBlend);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    }

    /* x outer, y inner: the overview's memory is [x][y], so its inner walk
     * is contiguous. Every square is a whole number of squares from the
     * origin, exactly, so the grid has no seams. */
    for (mx = left; mx <= right; mx++) {
        float sx = originX + (float)mx * tilePx;
        for (my = top; my <= bottom; my++) {
            unsigned char tile = 0;
            bool          mine = false;
            SDL_FRect     dest;
            SDL_Color     color;

            if (!t->square(t->user, mx, my, &tile, &mine)) continue;

            dest.x = sx;
            dest.y = originY + (float)my * tilePx;
            dest.w = tilePx;
            dest.h = tilePx;

            if (t->simple && mapColourTerrain(tile, &color)) {
                MapColourItem kind;
                SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
                SDL_RenderFillRect(r, &dest);
                kind = mapColourItemKind(tile);
                if (kind != MAP_COLOUR_ITEM_NONE) {
                    MapTerrainItemLook look;
                    if (hitCount == (int)(MAX_PILLS + MAX_BASES)) {
                        mapTerrainDrawItems(r, hits, hitCount, originX, originY, tilePx);
                        hitCount = 0;
                    }
                    SDL_zero(look);
                    hits[hitCount].mx         = mx;
                    hits[hitCount].my         = my;
                    hits[hitCount].kind       = kind;
                    hits[hitCount].haveColour =
                        t->item != NULL && t->item(t->user, mx, my, tile, &look);
                    hits[hitCount].colour     = look.marker;
                    hitCount++;
                }
            } else {
                MapTerrainItemLook look;
                bool               own = false;
                if (t->item != NULL &&
                    mapColourItemKind(tile) != MAP_COLOUR_ITEM_NONE) {
                    SDL_zero(look);
                    own = t->item(t->user, mx, my, tile, &look) && look.tex != NULL;
                }
                if (own) {
                    SDL_RenderTexture(r, look.tex, &look.src, &dest);
                } else {
                    SDL_FRect src = mapViewAtlasSrc(mapViewPosX[tile],
                                                    mapViewPosY[tile],
                                                    TILE_SIZE_X, TILE_SIZE_Y,
                                                    t->sheetScale);
                    SDL_RenderTexture(r, t->tiles, &src, &dest);
                }
            }

            if (mine) {
                SDL_RenderTexture(r, t->tiles, &mineSrc, &dest);
            }
        }
    }

    if (t->simple) {
        mapTerrainDrawItems(r, hits, hitCount, originX, originY, tilePx);
        SDL_SetRenderDrawBlendMode(r, oldBlend);
    }
}
