/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          mapeditor_height.h
 * Purpose:
 *   The arithmetic of the map editor's ground height
 *   brushes, with no editor state, so that it can be
 *   tested without a window.
 *********************************************************/

#ifndef MAPEDITOR_HEIGHT_H
#define MAPEDITOR_HEIGHT_H

#include "global.h"
#include "types.h"

/* The height the Smooth brush gives square (x, y): the mean of the square
 * and the squares around it that are on the map, rounded to the nearest
 * unit. heights is a copy of a map's height array, [x][y], taken before the
 * brush touched anything, so that the squares of one stamp are all smoothed
 * from the same ground. */
static inline BYTE meHeightSmoothed(const BYTE heights[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE],
                                    int x, int y) {
    int sum = 0;
    int count = 0;
    for (int dx = -1; dx <= 1; dx++) {
        for (int dy = -1; dy <= 1; dy++) {
            int nx = x + dx, ny = y + dy;
            if (nx < 0 || nx >= MAP_ARRAY_SIZE || ny < 0 || ny >= MAP_ARRAY_SIZE) continue;
            sum += heights[nx][ny];
            count++;
        }
    }
    if (count == 0) return 0;
    return (BYTE)((sum + count / 2) / count);
}

/* A height moved by delta units and held to 0..MAP_HEIGHT_MAX. */
static inline BYTE meHeightStepped(BYTE height, int delta) {
    int h = (int)height + delta;
    if (h < 0) h = 0;
    if (h > MAP_HEIGHT_MAX) h = MAP_HEIGHT_MAX;
    return (BYTE)h;
}

/* The grey, 0..255, that the height-only view paints a square of this
 * height on a map whose highest square is highest: black at 0, white at
 * the top, and never less than a step of 8 units for the whole range so
 * that a nearly flat map is not stretched to full contrast. */
static inline BYTE meHeightGrey(BYTE height, BYTE highest) {
    int top = highest < 8 ? 8 : (int)highest;
    return (BYTE)(((int)height * 255) / top);
}

#endif /* MAPEDITOR_HEIGHT_H */
