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
 * How fast a map preview's 3D picture builds a new map's
 * ground with only the menu round it
 * (src/gui/sdl3/map_preview_build.c).
 *
 *   - map_preview_build_budget:  most of a frame at 60 Hz,
 *                                held to the most at slow
 *                                rates and never under the
 *                                usual at fast ones; an
 *                                unknown rate counts as 60
 *   - map_preview_build_threads: one fewer than the cores,
 *                                none for one core, held to
 *                                the most on a big machine
 *********************************************************/

#include <math.h>

#include "test_harness.h"
#include "gui/sdl3/map_preview_build.h"

static int closeTo(float a, float b) {
    return fabsf(a - b) <= 0.01f;
}

int run_map_preview_build_budget(void) {
    /* 60 Hz: 0.7 of 16.7 ms. */
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(60.0, 6.0f), 11.67f));
    /* 75 Hz and 90 Hz: less as the frames get shorter. */
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(75.0, 6.0f), 9.33f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(90.0, 6.0f), 7.78f));
    UT_ASSERT(mapPreviewBuildBudgetMs(75.0, 6.0f) <
              mapPreviewBuildBudgetMs(60.0, 6.0f));
    /* 120 Hz, 144 Hz and 240 Hz: never less than the usual. */
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(120.0, 6.0f), 6.0f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(144.0, 6.0f), 6.0f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(240.0, 6.0f), 6.0f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(240.0, 2.0f), 2.92f));
    /* 30 Hz and 50 Hz: held to the most. */
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(30.0, 6.0f),
                      MAP_PREVIEW_BUILD_MOST_MS));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(50.0, 6.0f),
                      MAP_PREVIEW_BUILD_MOST_MS));
    /* Unknown, too slow to be real, or not a number: as 60 Hz. */
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(0.0, 6.0f), 11.67f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(-1.0, 6.0f), 11.67f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(19.0, 6.0f), 11.67f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs((double)NAN, 6.0f), 11.67f));
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(20.0, 6.0f),
                      MAP_PREVIEW_BUILD_MOST_MS));
    /* A usual budget over the most is kept. */
    UT_ASSERT(closeTo(mapPreviewBuildBudgetMs(60.0, 20.0f), 20.0f));
    return 0;
}

int run_map_preview_build_threads(void) {
    /* An unknown count, and one core: the view's own. */
    UT_ASSERT(mapPreviewBuildThreads(-1) == 0);
    UT_ASSERT(mapPreviewBuildThreads(0) == 0);
    UT_ASSERT(mapPreviewBuildThreads(1) == 0);
    /* One fewer than the cores. */
    UT_ASSERT(mapPreviewBuildThreads(2) == 1);
    UT_ASSERT(mapPreviewBuildThreads(4) == 3);
    UT_ASSERT(mapPreviewBuildThreads(8) == 7);
    UT_ASSERT(mapPreviewBuildThreads(9) == 8);
    /* Held to the most. */
    UT_ASSERT(mapPreviewBuildThreads(16) == MAP_PREVIEW_BUILD_THREADS_MOST);
    UT_ASSERT(mapPreviewBuildThreads(64) == MAP_PREVIEW_BUILD_THREADS_MOST);
    return 0;
}
