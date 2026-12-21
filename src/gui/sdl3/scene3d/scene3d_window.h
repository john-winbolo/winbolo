/*
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Scene3D Window
 *Filename:      scene3d_window.h
 *Purpose:
 *  The squares a 3D picture is kept to: under Classic Mode
 *  and under an overview window of None the 3D view shows
 *  what the classic view shows at its scroll, fifteen squares
 *  by fifteen from straight above with north up, and nothing
 *  of any other square. This is the arithmetic of that window
 *  with nothing drawn: where it is, which squares and points
 *  are in it, and the map the view draws from with every
 *  other square taken out. The camera that looks down on it
 *  is scene3dCameraOverSquares (scene3d_camera.h).
 *  scene3dViewSetWindow (scene3d_view.h) puts it on a view;
 *  a view is not kept to one unless it is told.
 *********************************************************/

#ifndef SCENE3D_WINDOW_H
#define SCENE3D_WINDOW_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct OverviewMap;

/* While on is set: the classic view's picture, `size` squares across and
 * down from its north west corner at (left, top) in map squares, which is
 * between squares while that view is part way through a scroll; and the
 * squares x0..x1 and y0..y1, both ends in, that any part of it covers, kept
 * on the map. Off, the picture is not kept to any squares. */
typedef struct Scene3dWindow {
  bool on;
  int x0, y0, x1, y1;
  float left, top, size;
} Scene3dWindow;

/* The window of a classic view whose offset is (offX, offY), the square
 * before its first column and row, `squares` across, moved on by (shiftX,
 * shiftY) squares, the part of a square that view is drawn moved by. */
Scene3dWindow scene3dWindowFromOffset(int offX, int offY, float shiftX,
                                      float shiftY, int squares);

/* Whether any part of the square (mx, my) is in the window. Every square is
 * in a window that is off. */
bool scene3dWindowHas(const Scene3dWindow *w, int mx, int my);

/* Whether the point (x, y), in map squares, is in the window's picture: from
 * its west and north edges up to and not including its east and south ones.
 * Every point is in a window that is off, and a point that is not a number
 * is in none that is on. */
bool scene3dWindowHasPoint(const Scene3dWindow *w, float x, float y);

/* The window's picture as its west, north, east and south edges in map
 * squares, as the drawer's shaders take them. For a window that is off the
 * east edge is below the west, which the shaders read as no window. */
void scene3dWindowEdges(const Scene3dWindow *w, float out[4]);

/* The middle of the window's picture, in map squares. */
void scene3dWindowMiddle(const Scene3dWindow *w, float *x, float *y);

/* `in` with every square further than `margin` squares from those the
 * window covers made a square never seen, with no flags and no ground under
 * a pillbox, into `out`, and the count of the squares seen made the count of
 * those left. The rest of the map's record is copied as it is. With the
 * window off, `out` is `in`. */
void scene3dWindowMaskMap(const Scene3dWindow *w, int margin,
                          const struct OverviewMap *in,
                          struct OverviewMap *out);

/* Makes every square of `map` within `margin` squares of those the window
 * covers that has been seen, and is marked neither in sight nor hidden, a
 * square in sight (OVERVIEW_F_LIVE), so its ground is drawn lit. A square
 * never seen is left out. Nothing is done with the window off.
 *
 * The squares the game marks in sight for a classic view are fifteen whole
 * squares from that view's offset. Part way through a scroll the window
 * covers a sixteenth row or column, which the game marks only once the
 * offset has moved on to it, and the classic view draws that row like any
 * other. Drawn as remembered ground it would be a dim band along the edge
 * the picture is moving towards, lighting up a moment after.
 *
 * OVERVIEW_F_SIGHT is not set, so nothing that moves is drawn on such a
 * square that the game has not put in sight. A square the game has marked
 * hidden (OVERVIEW_F_HIDDEN) is left as it is: its ground stays dim, and a
 * pillbox on it is not taken to be in sight. */
void scene3dWindowLightMap(const Scene3dWindow *w, int margin,
                           struct OverviewMap *map);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_WINDOW_H */
