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
 *Name:          Map Preview Starts
 *Filename:      map_preview_starts.c
 *Purpose:
 *  See map_preview_starts.h.
 *********************************************************/

#include "map_preview_starts.h"

#include <string.h>

#include "tilenum.h"

void mapPreviewStartTanks(const MapPreviewStart *starts, int count,
                          screenTanks *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  if (starts == NULL) {
    return;
  }
  for (int i = 0; i < count && i < MAX_TANKS; i++) {
    screenPosTank *t = &out->pos[out->numTanksScreen++];
    BYTE dir = (BYTE)(starts[i].dir & 15);
    /* A tank arriving at a start stands on the middle of its square, and
       the list gives a tank by its picture's corner, half a square before
       its middle: the square's own corner. */
    t->mx = starts[i].x;
    t->my = starts[i].y;
    t->angle = (BYTE)(dir * 16);
    t->frame = (BYTE)(TANK_GOOD_ADD + TANK_BOAT_ADD + dir);
    t->playerNum = (BYTE)i;
  }
}

bool mapPreviewShows3dLoading(bool chosen3d, bool can3d, bool haveMap,
                              bool showing3d) {
  return chosen3d && can3d && haveMap && !showing3d;
}
