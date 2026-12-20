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
 * The record behind the squares a host lays over the 3D
 * view's map (scene3d_overlay.c): which chunks substitute
 * squares are drawn over and which must be built again,
 * the map with them in, and the marks written into the lit
 * map's blue.
 *********************************************************/

#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "overview_types.h"
#include "scene3d/scene3d_overlay.h"
#include "scene3d/scene3d_view.h"

static Scene3dSubstitute sub(int x, int y, uint8_t tile) {
    Scene3dSubstitute s;
    memset(&s, 0, sizeof(s));
    s.x = (uint8_t)x;
    s.y = (uint8_t)y;
    s.tile = tile;
    s.flags = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    return s;
}

static int countSet(const uint8_t *chunks) {
    int n = 0;
    for (int i = 0; i < SCENE3D_CHUNK_COUNT; i++) n += chunks[i] != 0;
    return n;
}

/* A square in the middle of a chunk is that chunk's alone; a new list makes
 * stale both the chunks it covers and the ones the old list covered, and the
 * same list again changes nothing. */
int run_scene3d_overlay_chunks(void) {
    Scene3dOverlay o;
    scene3dOverlayInit(&o);
    UT_ASSERT(!scene3dOverlayActive(&o));
    UT_ASSERT(!scene3dOverlaySet(&o, NULL, 0));

    Scene3dSubstitute a[2] = { sub(40, 40, ROAD), sub(41, 40, ROAD) };
    UT_ASSERT(scene3dOverlaySet(&o, a, 2));
    UT_ASSERT(scene3dOverlayActive(&o));
    UT_ASSERT(countSet(o.used) == 1);
    UT_ASSERT(o.used[SCENE3D_CHUNK_INDEX(2, 2)]);
    UT_ASSERT(o.stale[SCENE3D_CHUNK_INDEX(2, 2)]);
    UT_ASSERT(!scene3dOverlaySet(&o, a, 2));

    /* Built: nothing stale. Moved two chunks east: the old chunk is stale but
     * no longer used, the new one both. */
    memset(o.stale, 0, sizeof(o.stale));
    Scene3dSubstitute b[1] = { sub(72, 40, FOREST) };
    UT_ASSERT(scene3dOverlaySet(&o, b, 1));
    UT_ASSERT(!o.used[SCENE3D_CHUNK_INDEX(2, 2)]);
    UT_ASSERT(o.stale[SCENE3D_CHUNK_INDEX(2, 2)]);
    UT_ASSERT(o.used[SCENE3D_CHUNK_INDEX(4, 2)]);
    UT_ASSERT(o.stale[SCENE3D_CHUNK_INDEX(4, 2)]);
    UT_ASSERT(countSet(o.used) == 1);

    /* A square at a chunk's corner is read by the three chunks round it as
     * well. */
    Scene3dSubstitute c[1] = { sub(48, 48, BUILDING) };
    UT_ASSERT(scene3dOverlaySet(&o, c, 1));
    UT_ASSERT(countSet(o.used) == 4);

    /* The ground under a used chunk changed: stale again; under one not
     * used, nothing. */
    memset(o.stale, 0, sizeof(o.stale));
    scene3dOverlayGroundChanged(&o, SCENE3D_CHUNK_INDEX(3, 3));
    scene3dOverlayGroundChanged(&o, SCENE3D_CHUNK_INDEX(9, 9));
    UT_ASSERT(o.stale[SCENE3D_CHUNK_INDEX(3, 3)]);
    UT_ASSERT(!o.stale[SCENE3D_CHUNK_INDEX(9, 9)]);
    scene3dOverlayAllStale(&o);
    UT_ASSERT(countSet(o.stale) == 4);

    /* Emptied: nothing used, and what was used is stale so the map's own
     * ground comes back. */
    memset(o.stale, 0, sizeof(o.stale));
    UT_ASSERT(scene3dOverlaySet(&o, NULL, 0));
    UT_ASSERT(!scene3dOverlayActive(&o));
    UT_ASSERT(countSet(o.used) == 0);
    UT_ASSERT(countSet(o.stale) == 4);
    scene3dOverlayFree(&o);
    return 0;
}

/* The copy of the map has the substitutes' tiles and flags, and their
 * heights only where an entry brings one; the map itself is untouched. */
int run_scene3d_overlay_apply(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    OverviewMap *out = (OverviewMap *)calloc(1, sizeof(*out));
    uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    uint8_t *outHeights = (uint8_t *)calloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE, 1);
    UT_ASSERT(om != NULL && out != NULL && heights != NULL && outHeights != NULL);
    memset(om->tile, GRASS, sizeof(om->tile));
    memset(heights, 5, MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
    om->generation = 7;

    Scene3dOverlay o;
    scene3dOverlayInit(&o);
    Scene3dSubstitute list[3] = { sub(10, 20, RIVER), sub(11, 20, ROAD),
                                  sub(10, 20, BUILDING) };
    list[1].bits = SCENE3D_SUBSTITUTE_HEIGHT;
    list[1].height = 30;
    UT_ASSERT(scene3dOverlaySet(&o, list, 3));
    scene3dOverlayApply(&o, om, heights, out, outHeights);

    /* The later entry for (10, 20) wins. */
    UT_ASSERT(out->tile[10][20] == BUILDING);
    UT_ASSERT(out->tile[11][20] == ROAD);
    UT_ASSERT(out->tile[12][20] == GRASS);
    UT_ASSERT(out->flags[11][20] == (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT));
    UT_ASSERT(SCENE3D_HEIGHT_AT(outHeights, 10, 20) == 5);
    UT_ASSERT(SCENE3D_HEIGHT_AT(outHeights, 11, 20) == 30);
    UT_ASSERT(SCENE3D_HEIGHT_AT(outHeights, 12, 20) == 5);
    UT_ASSERT(out->generation == 7);
    UT_ASSERT(om->tile[10][20] == GRASS);
    UT_ASSERT(SCENE3D_HEIGHT_AT(heights, 11, 20) == 5);

    /* No heights: the copy's are zero but for the entries that bring one. */
    scene3dOverlayApply(&o, om, NULL, out, outHeights);
    UT_ASSERT(SCENE3D_HEIGHT_AT(outHeights, 10, 20) == 0);
    UT_ASSERT(SCENE3D_HEIGHT_AT(outHeights, 11, 20) == 30);

    scene3dOverlayFree(&o);
    free(om);
    free(out);
    free(heights);
    free(outHeights);
    return 0;
}

/* Blue is 255 less a square's marks, row y holding squares (0, y) onwards,
 * and nothing else in a texel moves; no marks is 255 everywhere. */
int run_scene3d_overlay_marks(void) {
    const size_t texels = (size_t)MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
    uint8_t *rgba = (uint8_t *)malloc(texels * 4);
    uint8_t *marks = (uint8_t *)calloc(texels, 1);
    UT_ASSERT(rgba != NULL && marks != NULL);
    memset(rgba, 77, texels * 4);
    marks[3 * MAP_ARRAY_SIZE + 9] = SCENE3D_VIEW_SQUARE_SELECTED;
    marks[200 * MAP_ARRAY_SIZE + 1] =
        SCENE3D_VIEW_SQUARE_SELECTED | SCENE3D_VIEW_SQUARE_PENDING;
    scene3dOverlayMarkTexels(marks, rgba);

    const uint8_t *t = rgba + ((size_t)9 * MAP_ARRAY_SIZE + 3) * 4;
    UT_ASSERT(t[0] == 77 && t[1] == 77 && t[3] == 77);
    UT_ASSERT(t[2] == 255 - SCENE3D_VIEW_SQUARE_SELECTED);
    t = rgba + ((size_t)1 * MAP_ARRAY_SIZE + 200) * 4;
    UT_ASSERT(t[2] == 255 - 3);
    t = rgba + ((size_t)3 * MAP_ARRAY_SIZE + 9) * 4;  /* (9, 3), unmarked */
    UT_ASSERT(t[2] == 255);

    scene3dOverlayMarkTexels(NULL, rgba);
    for (size_t i = 0; i < texels; i++) {
        UT_ASSERT(rgba[i * 4 + 2] == 255);
        UT_ASSERT(rgba[i * 4] == 77);
    }
    free(rgba);
    free(marks);
    return 0;
}
