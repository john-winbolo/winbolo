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
 *Name:          Scene3D Overlay
 *Filename:      scene3d_overlay.h
 *Purpose:
 *  The record behind two things a host can lay over the
 *  map the 3D view draws, neither of which touches the map
 *  memory it hands over:
 *
 *  Substitute squares. A host shows ground that is not in
 *  its map yet (a map editor's paste waiting to be placed)
 *  by naming squares whose tile, flags and height the view
 *  draws in place of the map's. The record keeps the list,
 *  says which chunks read a substituted square, and so are
 *  drawn from a second build of the map with the
 *  substitutes in, and which of those must be built again
 *  because the list changed.
 *
 *  Square marks. A few bits for each square
 *  (SCENE3D_VIEW_SQUARE_* in scene3d_view.h), which the
 *  drawer shows on the ground through the lit map's blue.
 *
 *  Plain C with no renderer, so the unit tests run it
 *  directly.
 *********************************************************/

#ifndef SCENE3D_OVERLAY_H
#define SCENE3D_OVERLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "overview_types.h"
#include "scene3d_ground.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One square drawn in place of the map's: its tile and OVERVIEW_F_* flags,
 * the ground under it where the tile is a pillbox's (OverviewMap::under; 0, as
 * a zeroed entry has, is taken for nothing known), and its height in height
 * units when SCENE3D_SUBSTITUTE_HEIGHT is in bits; without it the map's own
 * height is kept. */
#define SCENE3D_SUBSTITUTE_HEIGHT 0x1u
typedef struct Scene3dSubstitute {
  uint8_t x, y;
  uint8_t tile;
  uint8_t flags;
  uint8_t height;
  uint8_t bits;
  uint8_t under;
} Scene3dSubstitute;

/* The most substitutes kept: every square of the map. */
#define SCENE3D_SUBSTITUTE_MAX (MAP_ARRAY_SIZE * MAP_ARRAY_SIZE)

typedef struct Scene3dOverlay {
  Scene3dSubstitute *list; /* count of them, owned */
  int                count;
  /* The chunks that read a substitute, and of those the ones whose build
   * from the substituted map is out of date. */
  uint8_t used[SCENE3D_CHUNK_COUNT];
  uint8_t stale[SCENE3D_CHUNK_COUNT];
} Scene3dOverlay;

/* An empty record; one that is all zeroes is empty too. */
void scene3dOverlayInit(Scene3dOverlay *o);
void scene3dOverlayFree(Scene3dOverlay *o);

/* Takes a new list, copied; a later entry for a square wins. Returns false, changing nothing, when it is the
 * list already held. Otherwise every chunk that read a square of the old
 * list or reads one of the new is stale, and used is the new list's chunks. */
bool scene3dOverlaySet(Scene3dOverlay *o, const Scene3dSubstitute *list,
                       int count);

/* Whether the record holds any substitutes. */
bool scene3dOverlayActive(const Scene3dOverlay *o);

/* The ground under a used chunk changed in the map itself: its build from
 * the substituted map is out of date too. Nothing for a chunk not used. */
void scene3dOverlayGroundChanged(Scene3dOverlay *o, int chunkIndex);

/* Every used chunk is stale: the view dropped what it had built. */
void scene3dOverlayAllStale(Scene3dOverlay *o);

/* The map with the substitutes in: om copied to out and heights (or zero
 * heights for NULL) to outHeights, 256x256 bytes, then each substitute
 * written over its square. out's generation is om's. */
void scene3dOverlayApply(const Scene3dOverlay *o, const OverviewMap *om,
                         const uint8_t *heights, OverviewMap *out,
                         uint8_t *outHeights);

/* Writes the marks, marks[mx * 256 + my] (NULL for none), into the lit
 * map's picture as scene3dRevealTexels lays it out (row y holding squares
 * (0, y) onwards, four bytes each): blue is 255 less the square's marks.
 * The other channels are left as they are. */
void scene3dOverlayMarkTexels(const uint8_t *marks, uint8_t *rgba);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_OVERLAY_H */
