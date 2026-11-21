/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The map editor's brush stamp and which tools its 3D preview takes clicks
 * for (src/mapeditor/mapeditor_brush.h).
 *
 *   mapedit_brush_footprint - a square brush covers its whole square at
 *     every size; a round one a diamond up to 3 across and a disc beyond;
 *     the squares listed are the ones meBrushCovers says, in rows from the
 *     top; squares off the map are left out and the list stops at its size.
 *   mapedit_brush_3d_tools  - the brushes and the placement tools take
 *     clicks in the 3D preview; the box, line and shape tools, the fills,
 *     the selections and a waiting paste do not.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "mapeditor_brush.h"
#include "test_harness.h"

int run_mapedit_brush_footprint(void) {
    uint8_t out[81][2];
    int size, shape, dx, dy, n, i;

    /* How many squares each stamp covers in the middle of the map. */
    static const int squareCounts[ME_BRUSH_SIZE_COUNT] = {1, 9, 25, 49, 81};
    static const int roundCounts[ME_BRUSH_SIZE_COUNT] = {1, 5, 13, 29, 49};
    for (i = 0; i < ME_BRUSH_SIZE_COUNT; i++) {
        size = ME_BRUSH_SIZES[i];
        UT_ASSERT(meBrushFootprint(128, 128, size, ME_BRUSH_SQUARE, out, 81) == squareCounts[i]);
        UT_ASSERT(meBrushFootprint(128, 128, size, ME_BRUSH_CIRCLE, out, 81) == roundCounts[i]);
    }

    /* The round 3 is a diamond: no corners. The round 5 has its corners
     * off and the squares beside them on. */
    UT_ASSERT(meBrushCovers(3, ME_BRUSH_CIRCLE, 1, 0));
    UT_ASSERT(!meBrushCovers(3, ME_BRUSH_CIRCLE, 1, 1));
    UT_ASSERT(meBrushCovers(3, ME_BRUSH_SQUARE, 1, 1));
    UT_ASSERT(!meBrushCovers(5, ME_BRUSH_CIRCLE, 2, 2));
    UT_ASSERT(meBrushCovers(5, ME_BRUSH_CIRCLE, 2, 1) == false);
    UT_ASSERT(meBrushCovers(5, ME_BRUSH_CIRCLE, 2, 0));
    UT_ASSERT(meBrushCovers(5, ME_BRUSH_CIRCLE, 1, 1));
    /* Nothing past the stamp's own square. */
    UT_ASSERT(!meBrushCovers(5, ME_BRUSH_SQUARE, 3, 0));
    UT_ASSERT(!meBrushCovers(1, ME_BRUSH_SQUARE, 0, 1));

    /* The list is meBrushCovers's squares, row by row from the top. */
    for (shape = 0; shape <= 1; shape++) {
        for (i = 0; i < ME_BRUSH_SIZE_COUNT; i++) {
            int r;
            size = ME_BRUSH_SIZES[i];
            r = size / 2;
            n = meBrushFootprint(40, 60, size, shape, out, 81);
            int k = 0;
            for (dy = -r; dy <= r; dy++) {
                for (dx = -r; dx <= r; dx++) {
                    if (!meBrushCovers(size, shape, dx, dy)) continue;
                    UT_ASSERT(k < n);
                    UT_ASSERT(out[k][0] == 40 + dx && out[k][1] == 60 + dy);
                    k++;
                }
            }
            UT_ASSERT(k == n);
        }
    }

    /* At the map's corner only the squares on the map. */
    n = meBrushFootprint(0, 0, 5, ME_BRUSH_SQUARE, out, 81);
    UT_ASSERT(n == 9);
    for (i = 0; i < n; i++) UT_ASSERT(out[i][0] <= 2 && out[i][1] <= 2);
    n = meBrushFootprint(255, 254, 3, ME_BRUSH_SQUARE, out, 81);
    UT_ASSERT(n == 6);

    /* The list stops at its size. */
    memset(out, 0xAB, sizeof(out));
    UT_ASSERT(meBrushFootprint(128, 128, 9, ME_BRUSH_SQUARE, out, 10) == 10);
    UT_ASSERT(out[10][0] == 0xAB);
    return 0;
}

int run_mapedit_brush_3d_tools(void) {
    static const int yes[] = {ME_TOOL_PENCIL, ME_TOOL_FILL, ME_TOOL_LINE,
                              ME_TOOL_RECT, ME_TOOL_RECT_FILL, ME_TOOL_OVAL,
                              ME_TOOL_OVAL_FILL, ME_TOOL_RAISE, ME_TOOL_LOWER,
                              ME_TOOL_SMOOTH, ME_TOOL_FLATTEN,
                              ME_TOOL_PLACE_BASE, ME_TOOL_PLACE_PILL,
                              ME_TOOL_PLACE_START};
    static const int no[] = {ME_TOOL_SELECT,
                             ME_TOOL_MAZE, ME_TOOL_GENERATE,
                             ME_TOOL_WAND};
    size_t i;
    UT_ASSERT(sizeof(yes) / sizeof(yes[0]) + sizeof(no) / sizeof(no[0]) == ME_TOOL_COUNT);
    for (i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) {
        UT_ASSERT(meToolWorksIn3d(yes[i], false));
        /* A paste waiting to be placed takes the click, whatever the tool. */
        UT_ASSERT(!meToolWorksIn3d(yes[i], true));
    }
    for (i = 0; i < sizeof(no) / sizeof(no[0]); i++) {
        UT_ASSERT(!meToolWorksIn3d(no[i], false));
    }
    return 0;
}
