/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Ground heights in the map editor's undo and symmetry operations
 * (src/mapeditor/mapeditor_undo.c, src/mapeditor/mapeditor_symmetry.c).
 *
 *   mapedit_height_undo     - a height change on a square whose terrain
 *     stays, a terrain change that keeps the height, and both at once, each
 *     put back by undo and made again by redo; a square changed twice in one
 *     command goes back to where it started.
 *   mapedit_height_flat     - on a flat map a terrain change undoes and
 *     redoes as it always has and leaves every height at 0.
 *   mapedit_height_mirror   - mirroring either way moves the heights with
 *     the terrain, and undo and redo of the recorded region put them back
 *     and move them again.
 *   mapedit_height_rotate   - turning a quarter moves the heights with the
 *     terrain and leaves the uncovered part flat; turning a half swaps them;
 *     undo puts both back.
 *   mapedit_height_brushes  - the Raise and Lower step stops at 0 and at
 *     the most a square can hold; the Smooth brush gives the rounded mean
 *     of a square and the squares around it, counts only squares on the
 *     map at an edge, and leaves flat ground flat; the height-only view's
 *     grey runs from black at 0 to white at the map's highest square.
 *   mapedit_height_regenerate - generating over a rectangle with no hills
 *     leaves that rectangle flat and the ground outside it as it was, and
 *     undo of the recorded region puts the old heights back.
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "types.h"
#include "mapeditor_undo.h"
#include "mapeditor_symmetry.h"
#include "mapeditor_height.h"
#include "mapgen.h"
#include "test_harness.h"

static struct mapObj    gMap;
static struct basesObj  gBases;
static struct pillsObj  gPills;
static struct startsObj gStarts;
static UndoStack        gUndo;

static void mehReset(void) {
    undoStackClear(&gUndo);
    undoStackInit(&gUndo);
    memset(&gMap, 0, sizeof(gMap));
    memset(gMap.mapItem, DEEP_SEA, sizeof(gMap.mapItem));
    memset(&gBases, 0, sizeof(gBases));
    memset(&gPills, 0, sizeof(gPills));
    memset(&gStarts, 0, sizeof(gStarts));
}

static bool mehAllFlat(void) {
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
            if (gMap.height[x][y] != 0) return false;
        }
    }
    return true;
}

static bool mehUndo(void) {
    return undoApply(&gUndo, &gMap, &gPills, &gBases, &gStarts);
}

static bool mehRedo(void) {
    return redoApply(&gUndo, &gMap, &gPills, &gBases, &gStarts);
}

int run_mapedit_height_undo(void) {
    mehReset();
    gMap.mapItem[50][60] = GRASS;
    gMap.height[50][60] = 10;
    gMap.mapItem[51][60] = FOREST;
    gMap.height[51][60] = 4;

    /* Height only: the terrain is left alone. */
    undoBeginCommand(&gUndo);
    undoRecordHeight(&gUndo, &gMap, 50, 60, 11);
    gMap.height[50][60] = 11;
    undoEndCommand(&gUndo);
    UT_ASSERT(undoCanUndo(&gUndo));
    UT_ASSERT(mehUndo());
    UT_ASSERT(gMap.height[50][60] == 10);
    UT_ASSERT(gMap.mapItem[50][60] == GRASS);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.height[50][60] == 11);
    UT_ASSERT(gMap.mapItem[50][60] == GRASS);

    /* Terrain only: the height is left alone. */
    undoBeginCommand(&gUndo);
    undoRecordTile(&gUndo, &gMap, 51, 60, ROAD);
    gMap.mapItem[51][60] = ROAD;
    undoEndCommand(&gUndo);
    UT_ASSERT(mehUndo());
    UT_ASSERT(gMap.mapItem[51][60] == FOREST);
    UT_ASSERT(gMap.height[51][60] == 4);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.mapItem[51][60] == ROAD);
    UT_ASSERT(gMap.height[51][60] == 4);

    /* Both at once, as painting a square to water does. */
    undoBeginCommand(&gUndo);
    undoRecordTileHeight(&gUndo, &gMap, 50, 60, RIVER, 0);
    gMap.mapItem[50][60] = RIVER;
    gMap.height[50][60] = 0;
    undoEndCommand(&gUndo);
    UT_ASSERT(mehUndo());
    UT_ASSERT(gMap.mapItem[50][60] == GRASS);
    UT_ASSERT(gMap.height[50][60] == 11);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.mapItem[50][60] == RIVER);
    UT_ASSERT(gMap.height[50][60] == 0);

    /* One square raised three times and repainted in one command, the way a
       held Raise brush and then the pencil would, undoes in one step. */
    undoBeginCommand(&gUndo);
    for (int i = 0; i < 3; i++) {
        BYTE h = (BYTE)(gMap.height[51][60] + 1);
        undoRecordHeight(&gUndo, &gMap, 51, 60, h);
        gMap.height[51][60] = h;
    }
    undoRecordTile(&gUndo, &gMap, 51, 60, GRASS);
    gMap.mapItem[51][60] = GRASS;
    undoEndCommand(&gUndo);
    UT_ASSERT(gMap.height[51][60] == 7);
    UT_ASSERT(mehUndo());
    UT_ASSERT_MSG(gMap.height[51][60] == 4, "height %d", gMap.height[51][60]);
    UT_ASSERT(gMap.mapItem[51][60] == ROAD);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.height[51][60] == 7);
    UT_ASSERT(gMap.mapItem[51][60] == GRASS);

    undoStackClear(&gUndo);
    return 0;
}

int run_mapedit_height_flat(void) {
    mehReset();

    undoBeginCommand(&gUndo);
    for (int x = 40; x < 60; x++) {
        undoRecordTile(&gUndo, &gMap, (BYTE)x, 100, GRASS);
        gMap.mapItem[x][100] = GRASS;
    }
    undoEndCommand(&gUndo);
    UT_ASSERT(gUndo.count == 1);
    UT_ASSERT(gUndo.commands[0].numTileChanges == 20);
    for (int i = 0; i < 20; i++) {
        const TileChange *tc = &gUndo.commands[0].tileChanges[i];
        UT_ASSERT(tc->oldHeight == 0 && tc->newHeight == 0);
    }

    UT_ASSERT(mehUndo());
    for (int x = 40; x < 60; x++) UT_ASSERT(gMap.mapItem[x][100] == DEEP_SEA);
    UT_ASSERT(mehAllFlat());
    UT_ASSERT(mehRedo());
    for (int x = 40; x < 60; x++) UT_ASSERT(gMap.mapItem[x][100] == GRASS);
    UT_ASSERT(mehAllFlat());

    /* A region recorded over an operation that changed nothing records
       nothing, and the empty command is dropped. */
    UndoRegion region;
    undoBeginCommand(&gUndo);
    UT_ASSERT(undoRegionSave(&region, &gMap, 30, 30, 90, 90));
    undoRegionRecord(&gUndo, &gMap, &region);
    undoEndCommand(&gUndo);
    UT_ASSERT(gUndo.count == 1);

    undoStackClear(&gUndo);
    return 0;
}

/* A hill of distinct heights, grass on every square of it. */
static void mehHill(int x1, int y1, int x2, int y2) {
    for (int x = x1; x <= x2; x++) {
        for (int y = y1; y <= y2; y++) {
            gMap.mapItem[x][y] = GRASS;
            gMap.height[x][y] = (BYTE)(1 + (x - x1) * 16 + (y - y1));
        }
    }
}

int run_mapedit_height_mirror(void) {
    UndoRegion region;

    mehReset();
    /* Grass with heights at 100..103 by 100..101; the region runs to 107,
       so the mirror puts them at 104..107. */
    mehHill(100, 100, 103, 101);
    gMap.mapItem[100][100] = FOREST;

    undoBeginCommand(&gUndo);
    UT_ASSERT(undoRegionSave(&region, &gMap, 100, 100, 107, 101));
    symmetryMirrorH(&gMap, &gBases, &gPills, &gStarts, 100, 100, 107, 101);
    undoRegionRecord(&gUndo, &gMap, &region);
    undoEndCommand(&gUndo);

    UT_ASSERT(gMap.mapItem[107][100] == FOREST);
    UT_ASSERT(gMap.height[107][100] == 1);
    UT_ASSERT(gMap.height[104][101] == 1 + 3 * 16 + 1);
    UT_ASSERT(gMap.height[100][100] == 0);
    UT_ASSERT(gMap.mapItem[100][100] == DEEP_SEA);

    UT_ASSERT(mehUndo());
    UT_ASSERT(gMap.mapItem[100][100] == FOREST);
    UT_ASSERT(gMap.height[100][100] == 1);
    UT_ASSERT(gMap.height[103][101] == 1 + 3 * 16 + 1);
    UT_ASSERT(gMap.height[107][100] == 0);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.height[107][100] == 1);
    UT_ASSERT(gMap.height[100][100] == 0);

    /* Vertically: rows swap, heights with them. */
    mehReset();
    mehHill(60, 60, 61, 62);
    undoBeginCommand(&gUndo);
    UT_ASSERT(undoRegionSave(&region, &gMap, 60, 60, 61, 65));
    symmetryMirrorV(&gMap, &gBases, &gPills, &gStarts, 60, 60, 61, 65);
    undoRegionRecord(&gUndo, &gMap, &region);
    undoEndCommand(&gUndo);
    UT_ASSERT(gMap.height[60][65] == 1);
    UT_ASSERT(gMap.height[61][63] == 1 + 16 + 2);
    UT_ASSERT(gMap.height[60][60] == 0);
    UT_ASSERT(mehUndo());
    UT_ASSERT(gMap.height[60][60] == 1);
    UT_ASSERT(gMap.height[61][62] == 1 + 16 + 2);
    UT_ASSERT(gMap.height[60][65] == 0);

    undoStackClear(&gUndo);
    return 0;
}

int run_mapedit_height_rotate(void) {
    UndoRegion region;
    static BYTE before[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];

    /* A 4 wide by 2 tall rectangle at 80,80 turns into 2 wide by 4 tall:
       source (sx, sy) lands at (sy, 3 - sx). */
    mehReset();
    mehHill(80, 80, 83, 81);
    memcpy(before, gMap.height, sizeof(before));

    undoBeginCommand(&gUndo);
    UT_ASSERT(undoRegionSave(&region, &gMap, 80, 80, 83, 83));
    UT_ASSERT(symmetryRotate90(&gMap, &gBases, &gPills, &gStarts, 80, 80, 83, 81));
    undoRegionRecord(&gUndo, &gMap, &region);
    undoEndCommand(&gUndo);

    for (int sx = 0; sx < 4; sx++) {
        for (int sy = 0; sy < 2; sy++) {
            int dx = 80 + sy, dy = 80 + (3 - sx);
            UT_ASSERT_MSG(gMap.height[dx][dy] == before[80 + sx][80 + sy],
                          "(%d,%d) is %d, wanted %d", dx, dy, gMap.height[dx][dy],
                          before[80 + sx][80 + sy]);
            UT_ASSERT(gMap.mapItem[dx][dy] == GRASS);
        }
    }
    /* The part of the old rectangle the new one does not cover is flat sea. */
    UT_ASSERT(gMap.height[83][80] == 0 && gMap.mapItem[83][80] == DEEP_SEA);
    UT_ASSERT(gMap.height[82][81] == 0);

    UT_ASSERT(mehUndo());
    UT_ASSERT(memcmp(before, gMap.height, sizeof(before)) == 0);
    UT_ASSERT(gMap.mapItem[83][81] == GRASS);
    UT_ASSERT(gMap.mapItem[80][83] == DEEP_SEA);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.height[80][83] == before[80][80]);

    /* A half turn swaps opposite squares. */
    mehReset();
    mehHill(120, 120, 124, 122);
    memcpy(before, gMap.height, sizeof(before));
    undoBeginCommand(&gUndo);
    UT_ASSERT(undoRegionSave(&region, &gMap, 120, 120, 124, 122));
    symmetryRotate180(&gMap, &gBases, &gPills, &gStarts, 120, 120, 124, 122);
    undoRegionRecord(&gUndo, &gMap, &region);
    undoEndCommand(&gUndo);
    for (int x = 120; x <= 124; x++) {
        for (int y = 120; y <= 122; y++) {
            UT_ASSERT(gMap.height[x][y] == before[120 + 124 - x][120 + 122 - y]);
        }
    }
    UT_ASSERT(mehUndo());
    UT_ASSERT(memcmp(before, gMap.height, sizeof(before)) == 0);

    undoStackClear(&gUndo);
    return 0;
}

int run_mapedit_height_brushes(void) {
    mehReset();

    UT_ASSERT(meHeightStepped(0, -1) == 0);
    UT_ASSERT(meHeightStepped(0, 1) == 1);
    UT_ASSERT(meHeightStepped(MAP_HEIGHT_MAX, 1) == MAP_HEIGHT_MAX);
    UT_ASSERT(meHeightStepped(MAP_HEIGHT_MAX, -1) == MAP_HEIGHT_MAX - 1);

    /* The height-only view's grey: black at 0, white at the map's highest
     * square, and a map lower than 8 units is not stretched to white. */
    UT_ASSERT(meHeightGrey(0, 40) == 0);
    UT_ASSERT(meHeightGrey(40, 40) == 255);
    UT_ASSERT(meHeightGrey(20, 40) == 127);
    UT_ASSERT(meHeightGrey(255, 255) == 255);
    UT_ASSERT(meHeightGrey(0, 0) == 0);
    UT_ASSERT(meHeightGrey(2, 2) == 63);

    /* Flat ground, low or high, stays as it is. */
    UT_ASSERT(meHeightSmoothed(gMap.height, 100, 100) == 0);
    memset(gMap.height, 40, sizeof(gMap.height));
    UT_ASSERT(meHeightSmoothed(gMap.height, 100, 100) == 40);
    UT_ASSERT(meHeightSmoothed(gMap.height, 0, 0) == 40);
    UT_ASSERT(meHeightSmoothed(gMap.height, 255, 255) == 40);

    /* A lone square of 90 is shared among nine: 10 for it and for each
     * square beside it, nothing two squares away. */
    memset(gMap.height, 0, sizeof(gMap.height));
    gMap.height[100][100] = 90;
    UT_ASSERT(meHeightSmoothed(gMap.height, 100, 100) == 10);
    UT_ASSERT(meHeightSmoothed(gMap.height, 101, 99) == 10);
    UT_ASSERT(meHeightSmoothed(gMap.height, 102, 100) == 0);

    /* The mean is rounded to the nearest unit: 4/9 down, 5/9 up. */
    gMap.height[100][100] = 4;
    UT_ASSERT(meHeightSmoothed(gMap.height, 100, 100) == 0);
    gMap.height[100][100] = 5;
    UT_ASSERT(meHeightSmoothed(gMap.height, 100, 100) == 1);

    /* In a corner only the four squares on the map count. */
    memset(gMap.height, 0, sizeof(gMap.height));
    gMap.height[0][0] = 40;
    UT_ASSERT(meHeightSmoothed(gMap.height, 0, 0) == 10);
    gMap.height[255][0] = 60;
    UT_ASSERT(meHeightSmoothed(gMap.height, 255, 1) == 10);

    undoStackClear(&gUndo);
    return 0;
}

int run_mapedit_height_regenerate(void) {
    static BYTE before[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
    UndoRegion region;
    MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_NATURAL);

    mehReset();
    memset(gMap.mapItem, GRASS, sizeof(gMap.mapItem));
    mehHill(90, 90, 170, 170);
    memcpy(before, gMap.height, sizeof(before));

    cfg.x1 = 100; cfg.y1 = 100; cfg.x2 = 150; cfg.y2 = 150;
    cfg.seed = 1234;
    cfg.hills = 0;
    cfg.bases = 0; cfg.pills = 0; cfg.starts = 0;

    undoBeginCommand(&gUndo);
    UT_ASSERT(undoRegionSave(&region, &gMap, cfg.x1, cfg.y1, cfg.x2, cfg.y2));
    mapGenRun(&gMap, &gBases, &gPills, &gStarts, &cfg);
    undoRegionRecord(&gUndo, &gMap, &region);
    undoEndCommand(&gUndo);

    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
            bool inside = x >= cfg.x1 && x <= cfg.x2 && y >= cfg.y1 && y <= cfg.y2;
            UT_ASSERT(gMap.height[x][y] == (inside ? 0 : before[x][y]));
        }
    }
    UT_ASSERT(before[120][120] != 0);

    UT_ASSERT(mehUndo());
    UT_ASSERT(memcmp(before, gMap.height, sizeof(before)) == 0);
    UT_ASSERT(mehRedo());
    UT_ASSERT(gMap.height[120][120] == 0);
    UT_ASSERT(gMap.height[95][95] == before[95][95]);

    undoStackClear(&gUndo);
    return 0;
}
