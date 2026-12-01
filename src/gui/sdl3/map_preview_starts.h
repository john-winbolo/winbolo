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
 *  picture is being made, the ring of sea the game mines
 *  round the map's edge for the 3D picture to mark, and
 *  where a start's label goes over the 3D picture.
 *********************************************************/

#ifndef MAP_PREVIEW_STARTS_H
#define MAP_PREVIEW_STARTS_H

#include <stdbool.h>
#include <stdint.h>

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

/* Writes the ring of sea the game mines round the map's edge into marks, a
 * byte for each square, marks[x * MAP_ARRAY_SIZE + y]: bit on every square
 * whose x or y is at or past MAP_MINE_EDGE_*, as mapIsMine has the ring,
 * and 0 on the rest. Returns how many squares it marked. */
int mapPreviewEdgeMineMarks(uint8_t *marks, uint8_t bit);

/* How many pixels a start's label keeps clear of its ring and of the
 * picture's buttons, and how far, in pixels, the point towards the map's
 * edge must be from the start for there to be a way to go. */
#define MAP_PREVIEW_LABEL_GAP           3.0f
#define MAP_PREVIEW_LABEL_TOWARD_LEAST  0.5f

/* Where a start's label goes over a 3D picture pictureW by pictureH pixels,
 * as the lobby's flat panel puts it beside the start towards the map's
 * edge: (cx, cy) is the start's middle on the picture and (towardX,
 * towardY) where a point one square further that way shows, the same point
 * for a start with no way to go (the label then goes above it). The label,
 * textW by textH, clears the start's ring, radius ringR, and stays in the
 * picture; where it would cover avoid (left, top, right, bottom: the
 * picture's buttons; NULL for none) it goes to the ring's other side, and
 * failing that under the buttons. Writes its top left to outX, outY. */
void mapPreviewStartLabelPlace(float cx, float cy, float towardX,
                               float towardY, float ringR, float textW,
                               float textH, float pictureW, float pictureH,
                               const float avoid[4], float *outX,
                               float *outY);

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_STARTS_H */
