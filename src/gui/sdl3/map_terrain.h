/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Name:          map_terrain.h
 * Purpose:       The ground of a map view, square by square: the
 *                tile from the sheet with a mine over it, or in
 *                the simple view one flat colour a square with
 *                the pillbox and base markers drawn after the
 *                ground. What is on each square comes from the
 *                caller's callback, so a view keeps its own map
 *                memory and this file reads none of it.
 *
 *                SDL and the C library only, so a file on either
 *                side of the game's headers can include it.
 */

#ifndef WINBOLO_MAP_TERRAIN_H
#define WINBOLO_MAP_TERRAIN_H

#include <stdbool.h>

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What is on a square. Return false for a square with nothing to draw
   (the overview's unseen squares). */
typedef bool (*MapTerrainSquareFn)(void *user, int mx, int my,
                                   unsigned char *tile, bool *mine);

/* Optional. A pillbox or base square drawn some other way than the game's
   own tile. Return false to draw the game's tile (or the game's marker in
   the simple view). */
typedef struct MapTerrainItemLook {
    SDL_Texture *tex;        /* sprite view: draw this instead of the tile */
    SDL_FRect    src;
    SDL_FColor   marker;     /* simple view: the marker's colour */
} MapTerrainItemLook;
typedef bool (*MapTerrainItemFn)(void *user, int mx, int my,
                                 unsigned char tile, MapTerrainItemLook *out);

typedef struct MapTerrain {
    SDL_Renderer      *renderer;
    SDL_Texture       *tiles;
    int                sheetScale;
    MapTerrainSquareFn square;
    MapTerrainItemFn   item;      /* NULL: the game's own look */
    void              *user;
    bool               simple;    /* one colour a square, marker shapes */
} MapTerrain;

/* Draws squares left..right, top..bottom. Square (mx, my) lands at
   originX + mx * tilePx, originY + my * tilePx. */
void mapTerrainDraw(const MapTerrain *t, int left, int top, int right,
                    int bottom, float originX, float originY, float tilePx);

#ifdef __cplusplus
}
#endif

#endif /* WINBOLO_MAP_TERRAIN_H */
