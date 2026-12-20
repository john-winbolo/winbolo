/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 * Name:          lv_mapdraw
 * Filename:      lv_mapdraw.h
 * Purpose:
 *   The viewer's way to the game's sprite drawers
 *   (mapViewDrawShells, mapViewDrawTanks,
 *   mapViewDrawTankMarkers, mapViewDrawLGMs). draw.c
 *   cannot include mapview.h: it pulls in the game's
 *   viewport_types.h, whose screen and screenMines have the
 *   names of the viewer's own in backend.h and a different
 *   layout. So this header
 *   includes only SDL and the C library, takes the shell,
 *   tank and builder lists as void *, and lv_mapdraw.c,
 *   which is on the game's side of that line, casts them to
 *   the game's screenBullets, screenTanks and screenLgm.
 *********************************************************/

#ifndef LV_MAPDRAW_H
#define LV_MAPDRAW_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LvMapDraw {
    SDL_Renderer *renderer;
    SDL_Texture  *tiles;
    int           sheetScale;
    float         scale;       /* target pixels per art pixel */
    bool          simpleTanks;
    bool        (*tankLook)(void *user, int itemNum, SDL_Texture **tex,
                            SDL_FRect *src, SDL_FColor *marker);
    void         *user;
} LvMapDraw;

/* Shells, then tanks (sprites or markers), then builders, with the
   lists' square 0,0 at originX, originY. */
void lvMapDrawSprites(const LvMapDraw *d, void *tanks, void *bullets,
                      void *lgms, float originX, float originY);

/* Where lvMapDrawSprites puts the top left of tank itemNum's picture (from
   1), with the lists' square 0,0 at originX, originY: the arithmetic of
   mapViewDrawTanks in the game's animation mode, the Classic mode's diagonal
   snap included, or with d->simpleTanks that of mapViewDrawTankMarkers (the
   triangle's centre less half a square). Reads d->scale, d->sheetScale and
   d->simpleTanks. */
void lvMapDrawTankPlace(const LvMapDraw *d, void *tanks, int itemNum,
                        float originX, float originY, float *outX, float *outY);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_MAPDRAW_H */
