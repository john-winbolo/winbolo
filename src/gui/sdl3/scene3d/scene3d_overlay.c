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
 *Filename:      scene3d_overlay.c
 *Purpose:
 *  See scene3d_overlay.h.
 *********************************************************/

#include "scene3d_overlay.h"

#include <stdlib.h>
#include <string.h>

void scene3dOverlayInit(Scene3dOverlay *o) {
  if (o != NULL) {
    memset(o, 0, sizeof *o);
  }
}

void scene3dOverlayFree(Scene3dOverlay *o) {
  if (o == NULL) {
    return;
  }
  free(o->list);
  memset(o, 0, sizeof *o);
}

/* Marks the chunks that read any square of the list. */
static void overlayMarkList(const Scene3dSubstitute *list, int count,
                            uint8_t chunks[SCENE3D_CHUNK_COUNT]) {
  for (int i = 0; i < count; i++) {
    scene3dGroundMarkSquare(chunks, list[i].x, list[i].y);
  }
}

bool scene3dOverlaySet(Scene3dOverlay *o, const Scene3dSubstitute *list,
                       int count) {
  if (o == NULL) {
    return false;
  }
  if (list == NULL || count < 0) {
    count = 0;
  }
  if (count > SCENE3D_SUBSTITUTE_MAX) {
    count = SCENE3D_SUBSTITUTE_MAX;
  }
  if (count == o->count &&
      (count == 0 ||
       memcmp(o->list, list, (size_t)count * sizeof *list) == 0)) {
    return false;
  }
  /* What the old list was drawn over goes back to the map's own build, and
   * what the new one covers is built afresh. */
  overlayMarkList(o->list, o->count, o->stale);
  Scene3dSubstitute *copy = NULL;
  if (count > 0) {
    copy = malloc((size_t)count * sizeof *copy);
    if (copy == NULL) {
      count = 0;
    } else {
      memcpy(copy, list, (size_t)count * sizeof *copy);
    }
  }
  free(o->list);
  o->list = copy;
  o->count = count;
  memset(o->used, 0, sizeof o->used);
  overlayMarkList(o->list, o->count, o->used);
  overlayMarkList(o->list, o->count, o->stale);
  return true;
}

bool scene3dOverlayActive(const Scene3dOverlay *o) {
  return o != NULL && o->count > 0;
}

void scene3dOverlayGroundChanged(Scene3dOverlay *o, int chunkIndex) {
  if (o != NULL && chunkIndex >= 0 && chunkIndex < SCENE3D_CHUNK_COUNT &&
      o->used[chunkIndex]) {
    o->stale[chunkIndex] = 1;
  }
}

void scene3dOverlayAllStale(Scene3dOverlay *o) {
  if (o != NULL) {
    memcpy(o->stale, o->used, sizeof o->stale);
  }
}

void scene3dOverlayApply(const Scene3dOverlay *o, const OverviewMap *om,
                         const uint8_t *heights, OverviewMap *out,
                         uint8_t *outHeights) {
  if (om == NULL || out == NULL || outHeights == NULL) {
    return;
  }
  memcpy(out, om, sizeof *out);
  if (heights != NULL) {
    memcpy(outHeights, heights, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  } else {
    memset(outHeights, 0, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  }
  if (o == NULL) {
    return;
  }
  for (int i = 0; i < o->count; i++) {
    const Scene3dSubstitute *s = &o->list[i];
    if (out->tile[s->x][s->y] == OVERVIEW_UNSEEN &&
        s->tile != OVERVIEW_UNSEEN) {
      out->seenCount++;
    }
    out->tile[s->x][s->y] = s->tile;
    out->flags[s->x][s->y] = s->flags;
    out->under[s->x][s->y] = s->under;
    if (s->bits & SCENE3D_SUBSTITUTE_HEIGHT) {
      SCENE3D_HEIGHT_AT(outHeights, s->x, s->y) = s->height;
    }
  }
}

void scene3dOverlayMarkTexels(const uint8_t *marks, uint8_t *rgba) {
  if (rgba == NULL) {
    return;
  }
  for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
    uint8_t *row = rgba + (size_t)y * MAP_ARRAY_SIZE * 4;
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
      uint8_t bits = marks != NULL ? marks[x * MAP_ARRAY_SIZE + y] : 0;
      row[x * 4 + 2] = (uint8_t)(255 - bits);
    }
  }
}
