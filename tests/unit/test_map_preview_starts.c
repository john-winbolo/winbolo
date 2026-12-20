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
 * The tanks a map preview stands on a map's starts, and
 * when its 2D/3D switch shows the 3D picture being made
 * (src/gui/sdl3/map_preview_starts.c).
 *
 *   - map_preview_start_tanks:     each start lists a tank on
 *                                  its boat that the 3D view
 *                                  places on the middle of the
 *                                  start's square, facing the
 *                                  way a tank arriving there
 *                                  faces, as nobody's own; no
 *                                  more than MAX_TANKS
 *   - map_preview_loading_spinner: the spinner shows only with
 *                                  3D chosen and drawable, a map
 *                                  to draw and no 3D picture yet
 *   - map_preview_edge_mines:      the ring the game mines round
 *                                  the edge is marked on exactly
 *                                  the squares mapIsMine counts
 *                                  as it, and reaches the
 *                                  drawer's lit map as the mined
 *                                  mark
 *   - map_preview_label_place:     a start's label over the 3D
 *                                  picture goes past its ring
 *                                  towards the map's edge, above
 *                                  it with no way to go, inside
 *                                  the picture, and round the
 *                                  buttons
 *********************************************************/

#include <math.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "gui/sdl3/map_preview_starts.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_overlay.h"
#include "scene3d/scene3d_view.h"

int run_map_preview_start_tanks(void) {
    static const MapPreviewStart starts[3] = {
        { 30, 40, 0 },   /* facing north */
        { 100, 12, 4 },  /* east */
        { 7, 200, 9 },   /* just west of south */
    };
    screenTanks tanks;
    mapPreviewStartTanks(starts, 3, &tanks);
    UT_ASSERT(tanks.numTanksScreen == 3);

    Scene3dPlacement out[8];
    scene3dEntitiesReset();
    scene3dEntitiesSetEffects(false);
    int count = scene3dEntitiesBuild(out, 8, &tanks, NULL, NULL, NULL, NULL);
    UT_ASSERT_MSG(count == 3, "count %d", count);
    for (int i = 0; i < 3; i++) {
        UT_ASSERT(out[i].kind == SCENE3D_MODEL_TANK_BOAT);
        /* On its boat, and nobody's own: none is taken for the player's. */
        UT_ASSERT((out[i].flags & SCENE3D_ENT_ON_BOAT) != 0);
        UT_ASSERT((out[i].flags & SCENE3D_ENT_SELF) == 0);
        UT_ASSERT(out[i].playerNum == i);
        UT_ASSERT_MSG(fabsf(out[i].pos[0] - ((float)starts[i].x + 0.5f)) < 1e-5f &&
                      fabsf(out[i].pos[2] - ((float)starts[i].y + 0.5f)) < 1e-5f,
                      "start %d at %f, %f", i, out[i].pos[0], out[i].pos[2]);
        UT_ASSERT(fabsf(out[i].pos[1] - SCENE3D_RIVER_LEVEL) < 1e-6f);
        /* The angle the game gives a tank arriving at the start:
         * sixteenths of a turn, sixteen bradians each. */
        UT_ASSERT(fabsf(out[i].heading -
                        scene3dEntityHeadingFromAngle((uint8_t)(starts[i].dir * 16))) < 1e-6f);
    }
    /* The frame is the boat the flat preview draws there, in the ally
     * set. */
    UT_ASSERT(tanks.pos[1].frame == TANK_GOODBOAT_4);
    UT_ASSERT(tanks.pos[1].angle == BRADIANS_EAST);
    UT_ASSERT(tanks.pos[0].angle == BRADIANS_NORTH);

    /* No more than the view lists. */
    MapPreviewStart many[MAX_TANKS + 4];
    memset(many, 0, sizeof(many));
    mapPreviewStartTanks(many, MAX_TANKS + 4, &tanks);
    UT_ASSERT(tanks.numTanksScreen == MAX_TANKS);

    /* None, or no list. */
    mapPreviewStartTanks(NULL, 5, &tanks);
    UT_ASSERT(tanks.numTanksScreen == 0);
    mapPreviewStartTanks(starts, 0, &tanks);
    UT_ASSERT(tanks.numTanksScreen == 0);
    mapPreviewStartTanks(starts, 3, NULL);
    return 0;
}

int run_map_preview_loading_spinner(void) {
    /* 3D chosen, a map, no picture yet: getting ready. */
    UT_ASSERT(mapPreviewShows3dLoading(true, true, true, false));
    /* It stops the moment the 3D picture is up. */
    UT_ASSERT(!mapPreviewShows3dLoading(true, true, true, true));
    /* Never in 2D. */
    UT_ASSERT(!mapPreviewShows3dLoading(false, true, true, false));
    UT_ASSERT(!mapPreviewShows3dLoading(false, true, true, true));
    /* Not where 3D cannot be drawn: the switch is disabled and says why. */
    UT_ASSERT(!mapPreviewShows3dLoading(true, false, true, false));
    /* Not with no map to make it of. */
    UT_ASSERT(!mapPreviewShows3dLoading(true, true, false, false));
    return 0;
}

int run_map_preview_edge_mines(void) {
    static uint8_t marks[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE];
    const uint8_t bit = (uint8_t)SCENE3D_VIEW_SQUARE_MINED;
    memset(marks, 0xAA, sizeof(marks));
    int count = mapPreviewEdgeMineMarks(marks, bit);
    /* Every square but the 215 by 215 inside the ring. */
    int inside = MAP_MINE_EDGE_RIGHT - MAP_MINE_EDGE_LEFT - 1;
    UT_ASSERT_MSG(count == MAP_ARRAY_SIZE * MAP_ARRAY_SIZE - inside * inside,
                  "count %d", count);
    int marked = 0;
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
            bool ring = x <= MAP_MINE_EDGE_LEFT || x >= MAP_MINE_EDGE_RIGHT ||
                        y <= MAP_MINE_EDGE_TOP || y >= MAP_MINE_EDGE_BOTTOM;
            uint8_t m = marks[x * MAP_ARRAY_SIZE + y];
            UT_ASSERT_MSG(m == (ring ? bit : 0), "square %d, %d is %u", x, y, m);
            marked += m != 0;
        }
    }
    UT_ASSERT(marked == count);
    /* The ring's inner edge, on each side, and the corners. */
    UT_ASSERT(marks[MAP_MINE_EDGE_LEFT * MAP_ARRAY_SIZE + 128] == bit);
    UT_ASSERT(marks[(MAP_MINE_EDGE_LEFT + 1) * MAP_ARRAY_SIZE + 128] == 0);
    UT_ASSERT(marks[(MAP_MINE_EDGE_RIGHT - 1) * MAP_ARRAY_SIZE + 128] == 0);
    UT_ASSERT(marks[MAP_MINE_EDGE_RIGHT * MAP_ARRAY_SIZE + 128] == bit);
    UT_ASSERT(marks[128 * MAP_ARRAY_SIZE + MAP_MINE_EDGE_TOP] == bit);
    UT_ASSERT(marks[128 * MAP_ARRAY_SIZE + MAP_MINE_EDGE_TOP + 1] == 0);
    UT_ASSERT(marks[128 * MAP_ARRAY_SIZE + MAP_MINE_EDGE_BOTTOM - 1] == 0);
    UT_ASSERT(marks[128 * MAP_ARRAY_SIZE + MAP_MINE_EDGE_BOTTOM] == bit);
    UT_ASSERT(marks[0] == bit && marks[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE - 1] == bit);

    /* The drawer reads them from the lit map's blue, 255 less the marks:
     * row y holds squares (0, y) onwards. */
    static uint8_t rgba[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE * 4];
    memset(rgba, 0, sizeof(rgba));
    scene3dOverlayMarkTexels(marks, rgba);
    UT_ASSERT(rgba[(128 * MAP_ARRAY_SIZE + 5) * 4 + 2] == 255 - bit);
    UT_ASSERT(rgba[(128 * MAP_ARRAY_SIZE + 128) * 4 + 2] == 255);
    UT_ASSERT(rgba[(5 * MAP_ARRAY_SIZE + 128) * 4 + 2] == 255 - bit);

    /* No marks to write to. */
    UT_ASSERT(mapPreviewEdgeMineMarks(NULL, bit) == 0);
    return 0;
}

/* Whether a label at (x, y), w by h, overlaps the circle at (cx, cy). */
static bool labelMeetsRing(float x, float y, float w, float h, float cx,
                           float cy, float r) {
    float px = cx < x ? x : (cx > x + w ? x + w : cx);
    float py = cy < y ? y : (cy > y + h ? y + h : cy);
    return (px - cx) * (px - cx) + (py - cy) * (py - cy) < r * r;
}

int run_map_preview_label_place(void) {
    const float gap = MAP_PREVIEW_LABEL_GAP;
    float x = 0.0f, y = 0.0f;

    /* Towards an edge to the east: the label's near side just past the
     * ring, level with it, as the flat picture anchors an east label. */
    mapPreviewStartLabelPlace(100.0f, 100.0f, 110.0f, 100.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, NULL, &x, &y);
    UT_ASSERT_MSG(fabsf(x - (100.0f + 8.0f + gap)) < 1e-3f, "x %f", x);
    UT_ASSERT_MSG(fabsf(y - 94.0f) < 1e-3f, "y %f", y);

    /* West: the far side ends just short of the ring. */
    mapPreviewStartLabelPlace(100.0f, 100.0f, 90.0f, 100.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, NULL, &x, &y);
    UT_ASSERT_MSG(fabsf(x + 40.0f - (100.0f - 8.0f - gap)) < 1e-3f, "x %f", x);

    /* South, the camera turned so that south shows up the picture: the
     * label follows the picture, not the map. */
    mapPreviewStartLabelPlace(100.0f, 100.0f, 100.0f, 90.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, NULL, &x, &y);
    UT_ASSERT_MSG(fabsf(y + 12.0f - (100.0f - 8.0f - gap)) < 1e-3f, "y %f", y);
    UT_ASSERT(fabsf(x - 80.0f) < 1e-3f);

    /* A diagonal: clear of the ring all the same. */
    mapPreviewStartLabelPlace(100.0f, 100.0f, 107.0f, 107.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, NULL, &x, &y);
    UT_ASSERT(!labelMeetsRing(x, y, 40.0f, 12.0f, 100.0f, 100.0f, 8.0f + gap));
    UT_ASSERT(x > 100.0f && y > 100.0f);

    /* No way to go: above the ring, centred. */
    mapPreviewStartLabelPlace(100.0f, 100.0f, 100.0f, 100.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, NULL, &x, &y);
    UT_ASSERT(fabsf(x - 80.0f) < 1e-3f);
    UT_ASSERT_MSG(fabsf(y + 12.0f - (100.0f - 8.0f - gap)) < 1e-3f, "y %f", y);

    /* Kept inside the picture at its edge. */
    mapPreviewStartLabelPlace(295.0f, 5.0f, 305.0f, 5.0f, 8.0f, 40.0f, 12.0f,
                              300.0f, 300.0f, NULL, &x, &y);
    UT_ASSERT(x + 40.0f <= 300.0f + 1e-3f && x >= 0.0f && y >= 0.0f);

    /* A button where the label would go: the ring's other side. */
    const float button[4] = { 110.0f, 80.0f, 200.0f, 120.0f };
    mapPreviewStartLabelPlace(100.0f, 100.0f, 110.0f, 100.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, button, &x, &y);
    UT_ASSERT_MSG(fabsf(x + 40.0f - (100.0f - 8.0f - gap)) < 1e-3f, "x %f", x);
    UT_ASSERT(!(x < button[2] && x + 40.0f > button[0] &&
                y < button[3] && y + 12.0f > button[1]));

    /* Buttons on both sides: under them. */
    const float wide[4] = { 20.0f, 80.0f, 200.0f, 120.0f };
    mapPreviewStartLabelPlace(100.0f, 100.0f, 110.0f, 100.0f, 8.0f, 40.0f,
                              12.0f, 300.0f, 300.0f, wide, &x, &y);
    UT_ASSERT_MSG(fabsf(y - (120.0f + gap)) < 1e-3f, "y %f", y);
    return 0;
}
