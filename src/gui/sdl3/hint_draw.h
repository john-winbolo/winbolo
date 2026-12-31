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
 *Name:          Hint draw
 *Filename:      hint_draw.h
 *Purpose:
 *  Draws the on-screen hints (src/bolo/public/hints.h) over
 *  a view of the game.
 *
 *  What is shown is decided once a frame, for every view, by
 *  hintDrawRefresh. A view hands hintDrawRender the way it
 *  turns a point of the map into a point of its picture, and
 *  the same marks come out in the classic view, on the full
 *  screen map and on the ground of the 3D view.
 *********************************************************/

#ifndef HINT_DRAW_H
#define HINT_DRAW_H

#include <stdbool.h>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "hints.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

/* A point of the map, in squares, on the view's picture. False when the
 * point has no place there, as behind the 3D camera. */
typedef bool (*HintProjectFn)(const void *ctx, float mapX, float mapY,
                              float *sx, float *sy);

typedef struct HintDrawView {
    SDL_Renderer *r;
    HintProjectFn project;
    const void   *ctx;
    float         offX, offY; /* added to every point the projection gives */
    float         unitPx;     /* the size the lines are drawn for: a square
                                 of the classic view at this window's zoom */
    TTF_Font     *font;       /* the words' face; NULL draws none */
    const SDL_FRect *strip;   /* the picture's place, to have the words in one
                                 row along its bottom edge, off the ground
                                 being played on; NULL puts them on the
                                 squares they name */
} HintDrawView;

/* The marks on the ground, and the words that go over everything else. A
 * view that draws its tanks after the ground asks for them apart. */
#define HINT_DRAW_GROUND 0x01u
#define HINT_DRAW_WORDS  0x02u
#define HINT_DRAW_ALL    0x03u

/* How often the blocker squares are worked out again, in milliseconds. The
 * rings and the shot line follow the tank every frame. */
#define HINT_DRAW_BLOCKER_MS 250

/* The least time a pillbox's ring takes to come up, in milliseconds. A
 * pillbox can come into sight with the tank already near it, and its ring
 * still fades in then. */
#define HINT_DRAW_RING_FADE_MS 500

/* How long after the last refresh the hints are still handed to a view. A
 * view drawn with no game being refreshed behind it gets none. */
#define HINT_DRAW_STALE_MS 500

/*********************************************************
 *NAME:          hintDrawRefresh
 *PURPOSE:
 *  Works the hints out for the client's own tank. Called
 *  once a frame by the main window's draw, with the client
 *  locked as it is for the rest of the draw. With the
 *  setting off (gfxGetHints) it empties them.
 *********************************************************/
void hintDrawRefresh(struct ClientSim *cs, Uint32 nowMs);

/*********************************************************
 *NAME:          hintDrawCurrent
 *PURPOSE:
 *  The hints to draw this frame: NULL with the setting off,
 *  with no tank, or with nothing refreshed lately.
 *********************************************************/
const HintSet *hintDrawCurrent(Uint32 nowMs);

/*********************************************************
 *NAME:          hintDrawRender
 *PURPOSE:
 *  Draws the layers asked for. A NULL set draws nothing.
 *********************************************************/
void hintDrawRender(const HintDrawView *view, const HintSet *set,
                    unsigned layers, Uint32 nowMs);

/*********************************************************
 *NAME:          hintDrawFlush
 *PURPOSE:
 *  Drops the textures held for the words. Called before the
 *  renderer they were made on goes away.
 *********************************************************/
void hintDrawFlush(void);

#ifdef __cplusplus
}
#endif

#endif /* HINT_DRAW_H */
