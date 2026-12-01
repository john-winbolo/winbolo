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
 *********************************************************/

#include <math.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "gui/sdl3/map_preview_starts.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_ground.h"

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
