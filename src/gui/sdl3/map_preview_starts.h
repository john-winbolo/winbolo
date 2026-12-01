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
 *Filename:      map_preview_starts.h
 *Purpose:
 *  What a map preview's 3D picture shows at the map's
 *  starts where nobody picks one: a tank on its boat at
 *  each, facing the way the start faces, as a player
 *  arrives there in a game. Listed as the sim lists the
 *  tanks on screen, for the 3D view to draw.
 *
 *  And when a preview's 2D/3D switch shows that the 3D
 *  picture is being made.
 *********************************************************/

#ifndef MAP_PREVIEW_STARTS_H
#define MAP_PREVIEW_STARTS_H

#include <stdbool.h>

#include "global.h"
#include "screentank.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One start of a map: its square and its direction, 0 to 15 sixteenths of
 * a turn as the game turns a tank arriving there (startsConvertDir). */
typedef struct MapPreviewStart {
  BYTE x;
  BYTE y;
  BYTE dir;
} MapPreviewStart;

/* Lists a tank on its boat at each of count starts, the first MAX_TANKS of
 * them, in out: on the middle of the start's square, facing its direction,
 * player number the start's place in the list. Each is listed as an ally's,
 * so none is taken for the player's own. */
void mapPreviewStartTanks(const MapPreviewStart *starts, int count,
                          screenTanks *out);

/* Whether a preview's switch shows the 3D picture being made: 3D chosen
 * and able to be drawn, a map to draw, and no 3D picture shown yet. */
bool mapPreviewShows3dLoading(bool chosen3d, bool can3d, bool haveMap,
                              bool showing3d);

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_STARTS_H */
