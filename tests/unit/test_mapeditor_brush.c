/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The map editor's brush stamp and which tools its 3D preview takes clicks
 * for (src/mapeditor/mapeditor_brush.h), and what it shows on the ground
 * besides the map (src/mapeditor/mapeditor_view3d_marks.h).
 *
 *   mapedit_brush_footprint - a square brush covers its whole square at
 *     every size; a round one a diamond up to 3 across and a disc beyond;
 *     the squares listed are the ones meBrushCovers says, in rows from the
 *     top; squares off the map are left out and the list stops at its size.
 *   mapedit_brush_3d_tools  - every tool takes clicks in the 3D preview,
 *     and nothing that is not a tool does.
 *   mapedit_view3d_selection - a selection's squares as the 3D preview
 *     marks them (mapeditor_view3d_marks.h): a rectangle either way round,
 *     held to the map, and a wand's mask inside it.
 *   mapedit_view3d_pending - the squares a paste or a preview list would
 *     place, as their commits place them: transparent cells and the mined
 *     border left out, water at sea level without heights; and the starts
 *     as the view's tanks, the player's own on boats facing as the 2D view
 *     draws them.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "mapeditor_brush.h"
#include "mapeditor_view3d_marks.h"
#include "scene3d/scene3d_entities.h"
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
    int tool;
    /* Every tool takes clicks in the 3D preview, a paste waiting to be
     * placed included (the paste is placed whatever the tool). */
    for (tool = 0; tool < ME_TOOL_COUNT; tool++) {
        UT_ASSERT(meToolWorksIn3d(tool));
    }
    UT_ASSERT(!meToolWorksIn3d(-1));
    UT_ASSERT(!meToolWorksIn3d(ME_TOOL_COUNT));
    return 0;
}

int run_mapedit_view3d_selection(void) {
    static uint8_t marks[256 * 256];
    static bool mask[256][256];
    int x, y, n;

    /* A rectangle given corner to corner either way round is the same
     * squares, corners included. */
    n = meView3dSelectionMarks(marks, 40, 50, 37, 48, NULL);
    UT_ASSERT(n == 4 * 3);
    for (x = 30; x < 50; x++) {
        for (y = 40; y < 60; y++) {
            bool in = x >= 37 && x <= 40 && y >= 48 && y <= 50;
            UT_ASSERT((marks[x * 256 + y] != 0) == in);
        }
    }
    /* One square, and a rectangle held to the map. */
    UT_ASSERT(meView3dSelectionMarks(marks, 9, 9, 9, 9, NULL) == 1);
    UT_ASSERT(marks[9 * 256 + 9] == 1 && marks[9 * 256 + 10] == 0);
    UT_ASSERT(meView3dSelectionMarks(marks, -5, 250, 2, 300, NULL) == 3 * 6);

    /* A wand's mask: only its squares inside the rectangle. */
    memset(mask, 0, sizeof(mask));
    mask[60][60] = mask[61][60] = mask[62][61] = true;
    mask[90][90] = true;  /* outside the rectangle */
    n = meView3dSelectionMarks(marks, 60, 60, 62, 61, (const bool (*)[256])mask);
    UT_ASSERT(n == 3);
    UT_ASSERT(marks[60 * 256 + 60] && marks[61 * 256 + 60] && marks[62 * 256 + 61]);
    UT_ASSERT(!marks[60 * 256 + 61] && !marks[90 * 256 + 90]);
    return 0;
}

int run_mapedit_view3d_pending(void) {
    static uint8_t terrain[256][256];
    static uint8_t heights[256][256];
    static MeView3dPending out[64];
    int n;

    /* A clipboard three wide and two high with a transparent cell, pasted
     * at (30, 40) with no heights: five squares, the water at sea level and
     * the land at its own height. */
    memset(terrain, ME_TRANSPARENT, sizeof(terrain));
    terrain[0][0] = ROAD;
    terrain[1][0] = RIVER;
    terrain[2][0] = GRASS;
    terrain[0][1] = BUILDING;
    terrain[2][1] = MINE_GRASS;
    n = meView3dPendingFromClip(out, 64, 30, 40, 3, 2,
                                (const uint8_t (*)[256])terrain, NULL);
    UT_ASSERT(n == 5);
    UT_ASSERT(out[0].x == 30 && out[0].y == 40 && out[0].terrain == ROAD);
    UT_ASSERT(!out[0].hasHeight);
    UT_ASSERT(out[1].x == 30 && out[1].y == 41 && out[1].terrain == BUILDING);
    UT_ASSERT(out[2].x == 31 && out[2].y == 40 && out[2].terrain == RIVER);
    UT_ASSERT(out[2].hasHeight && out[2].height == 0);
    UT_ASSERT(out[4].x == 32 && out[4].y == 41 && out[4].terrain == MINE_GRASS);
    UT_ASSERT(out[0].object == 0);

    /* With heights every square brings its own. */
    memset(heights, 0, sizeof(heights));
    heights[0][0] = 12;
    heights[1][0] = 0;
    n = meView3dPendingFromClip(out, 64, 30, 40, 3, 2,
                                (const uint8_t (*)[256])terrain,
                                (const uint8_t (*)[256])heights);
    UT_ASSERT(n == 5 && out[0].hasHeight && out[0].height == 12);

    /* Over the mined border only the editable squares, and the list stops at
     * its size. */
    n = meView3dPendingFromClip(out, 64, MAP_MINE_EDGE_LEFT - 1, 40, 3, 2,
                                (const uint8_t (*)[256])terrain, NULL);
    UT_ASSERT(n == 2);
    UT_ASSERT(out[0].x == MAP_MINE_EDGE_LEFT + 1);
    UT_ASSERT(meView3dPendingFromClip(out, 2, 30, 40, 3, 2,
                                      (const uint8_t (*)[256])terrain, NULL) == 2);

    /* A preview list, as the maze's (no heights) and the generator's. */
    {
        int xs[3] = {50, 51, 5};
        int ys[3] = {60, 60, 5};
        uint8_t t[3] = {DEEP_SEA, FOREST, GRASS};
        uint8_t h[3] = {0, 20, 9};
        n = meView3dPendingFromList(out, 64, xs, ys, t, NULL, 3);
        UT_ASSERT(n == 2);  /* (5, 5) is in the border */
        UT_ASSERT(out[0].hasHeight && out[0].height == 0);
        UT_ASSERT(!out[1].hasHeight && out[1].terrain == FOREST);
        n = meView3dPendingFromList(out, 64, xs, ys, t, h, 3);
        UT_ASSERT(n == 2 && out[1].hasHeight && out[1].height == 20);
    }

    /* The starts as the view's tanks: the player's own on a boat in the
     * middle of the square, facing as the 2D view's boat does. */
    {
        static screenTanks tanks;
        static MeView3dStart starts[MAX_TANKS + 2];
        int dir = -1;
        uint8_t flags = 0;
        starts[0].x = 70;
        starts[0].y = 80;
        starts[0].facing = 4;
        starts[1].x = 71;
        starts[1].y = 90;
        starts[1].facing = 12;
        n = meView3dStartTanks(&tanks, starts, 2);
        UT_ASSERT(n == 2 && tanks.numTanksScreen == 2);
        UT_ASSERT(tanks.pos[0].mx == 70 && tanks.pos[0].my == 80);
        UT_ASSERT(tanks.pos[0].wx == 0 && tanks.pos[0].wy == 0);
        UT_ASSERT(tanks.pos[0].angle == BRADIANS_EAST);
        UT_ASSERT(scene3dEntityTankFrame(tanks.pos[0].frame, &dir, &flags));
        UT_ASSERT(dir == 4);
        UT_ASSERT((flags & SCENE3D_ENT_SELF) && (flags & SCENE3D_ENT_ON_BOAT));
        UT_ASSERT(tanks.pos[1].angle == BRADIANS_WEST && tanks.pos[1].playerNum == 1);
        /* Never more than the list holds, and none for none. */
        UT_ASSERT(meView3dStartTanks(&tanks, starts, MAX_TANKS + 2) == MAX_TANKS);
        UT_ASSERT(meView3dStartTanks(&tanks, starts, 0) == 0);
    }
    return 0;
}

/* A scenario region's edge for the 3D preview: the corners of every square
 * round it, a square apart, clockwise from the top left corner and back to
 * it, so the line through them is the outline the 2D canvas draws round the
 * same squares. */
int run_mapedit_view3d_region_edge(void) {
    float edge[64][2];
    int n;

    /* A region of 3 by 2 squares from (40, 50) covers squares 40..42 and
     * 50..51; its outline runs on the corners from (40, 50) to (43, 52). */
    n = meView3dRegionEdge(edge, 64, 40, 50, 3, 2);
    UT_ASSERT_MSG(n == 2 * (3 + 2) + 1, "points %d", n);
    UT_ASSERT(edge[0][0] == 40.0f && edge[0][1] == 50.0f);
    UT_ASSERT(edge[n - 1][0] == 40.0f && edge[n - 1][1] == 50.0f);
    UT_ASSERT(edge[3][0] == 43.0f && edge[3][1] == 50.0f);   /* top right */
    UT_ASSERT(edge[5][0] == 43.0f && edge[5][1] == 52.0f);   /* bottom right */
    UT_ASSERT(edge[8][0] == 40.0f && edge[8][1] == 52.0f);   /* bottom left */
    /* Each step is one square along one side, never across. */
    for (int i = 0; i + 1 < n; i++) {
        float dx = edge[i + 1][0] - edge[i][0];
        float dy = edge[i + 1][1] - edge[i][1];
        UT_ASSERT((dx == 0.0f) != (dy == 0.0f));
        UT_ASSERT(dx * dx + dy * dy == 1.0f);
    }
    /* Every point is on the outline, none inside it. */
    for (int i = 0; i < n; i++) {
        bool onX = edge[i][0] == 40.0f || edge[i][0] == 43.0f;
        bool onY = edge[i][1] == 50.0f || edge[i][1] == 52.0f;
        UT_ASSERT(onX || onY);
    }

    /* One square: its four corners and back. */
    n = meView3dRegionEdge(edge, 64, 10, 10, 1, 1);
    UT_ASSERT(n == 5);

    /* No size, no room or no list: nothing. */
    UT_ASSERT(meView3dRegionEdge(edge, 64, 10, 10, 0, 4) == 0);
    UT_ASSERT(meView3dRegionEdge(edge, 64, 10, 10, 4, 0) == 0);
    UT_ASSERT(meView3dRegionEdge(edge, 10, 10, 10, 4, 4) == 0);
    UT_ASSERT(meView3dRegionEdge(NULL, 64, 10, 10, 2, 2) == 0);
    return 0;
}
