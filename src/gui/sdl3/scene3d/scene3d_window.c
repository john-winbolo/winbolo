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
 *Filename:      scene3d_window.c
 *Purpose:
 *  The squares a 3D picture is kept to. See
 *  scene3d_window.h.
 *********************************************************/

#include "scene3d_window.h"

#include <math.h>
#include <string.h>

#include "overview_types.h"

static int clampSquare(int v) {
  if (v < 0) return 0;
  if (v > MAP_ARRAY_SIZE - 1) return MAP_ARRAY_SIZE - 1;
  return v;
}

Scene3dWindow scene3dWindowFromOffset(int offX, int offY, float shiftX,
                                      float shiftY, int squares) {
  Scene3dWindow w;
  if (squares < 1) squares = 1;
  if (!isfinite(shiftX)) shiftX = 0.0f;
  if (!isfinite(shiftY)) shiftY = 0.0f;
  w.on = true;
  w.size = (float)squares;
  w.left = (float)(offX + 1) + shiftX;
  w.top = (float)(offY + 1) + shiftY;
  /* The squares its edges fall in; an east or south edge on a square's own
     edge takes nothing of that square. */
  w.x0 = clampSquare((int)floorf(w.left));
  w.y0 = clampSquare((int)floorf(w.top));
  w.x1 = clampSquare((int)ceilf(w.left + w.size) - 1);
  w.y1 = clampSquare((int)ceilf(w.top + w.size) - 1);
  return w;
}

bool scene3dWindowHas(const Scene3dWindow *w, int mx, int my) {
  if (w == NULL || !w->on) return true;
  return mx >= w->x0 && mx <= w->x1 && my >= w->y0 && my <= w->y1;
}

bool scene3dWindowHasPoint(const Scene3dWindow *w, float x, float y) {
  if (w == NULL || !w->on) return true;
  /* A point that is not a number is in no window. */
  return x >= w->left && x < w->left + w->size && y >= w->top &&
         y < w->top + w->size;
}

void scene3dWindowEdges(const Scene3dWindow *w, float out[4]) {
  if (w == NULL || !w->on) {
    out[0] = out[1] = 0.0f;
    out[2] = out[3] = -1.0f;
    return;
  }
  out[0] = w->left;
  out[1] = w->top;
  out[2] = w->left + w->size;
  out[3] = w->top + w->size;
}

void scene3dWindowMiddle(const Scene3dWindow *w, float *x, float *y) {
  if (x != NULL) *x = w->left + w->size * 0.5f;
  if (y != NULL) *y = w->top + w->size * 0.5f;
}

void scene3dWindowMaskMap(const Scene3dWindow *w, int margin,
                          const OverviewMap *in, OverviewMap *out) {
  if (in == NULL || out == NULL) return;
  if (out != in) memcpy(out, in, sizeof *out);
  if (w == NULL || !w->on) return;
  if (margin < 0) margin = 0;
  unsigned seen = 0;
  for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
      if (x >= w->x0 - margin && x <= w->x1 + margin && y >= w->y0 - margin &&
          y <= w->y1 + margin) {
        if (out->tile[x][y] != OVERVIEW_UNSEEN) seen++;
        continue;
      }
      out->tile[x][y] = OVERVIEW_UNSEEN;
      out->flags[x][y] = 0;
      out->under[x][y] = OVERVIEW_UNSEEN;
    }
  }
  out->seenCount = seen;
}

void scene3dWindowLightMap(const Scene3dWindow *w, int margin,
                           OverviewMap *map) {
  if (w == NULL || !w->on || map == NULL) return;
  if (margin < 0) margin = 0;
  for (int x = clampSquare(w->x0 - margin); x <= clampSquare(w->x1 + margin);
       x++) {
    for (int y = clampSquare(w->y0 - margin);
         y <= clampSquare(w->y1 + margin); y++) {
      if (map->tile[x][y] == OVERVIEW_UNSEEN) continue;
      if (map->flags[x][y] & OVERVIEW_F_HIDDEN) continue;
      map->flags[x][y] |= OVERVIEW_F_LIVE;
    }
  }
}
