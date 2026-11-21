/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor Brush
 *Filename:      mapeditor_brush.h
 *Purpose:
 *  The squares a brush stamp covers, which the pencil and
 *  the height brushes paint and the canvas and the 3D
 *  preview outline, and which tools the 3D preview takes
 *  clicks for. Plain C with no state.
 *********************************************************/

#ifndef MAPEDITOR_BRUSH_H
#define MAPEDITOR_BRUSH_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "mapeditor_imgui.h"

/* Whether a stamp of this size (ME_BRUSH_SIZES: 1, 3, 5, 7 or 9 squares
 * across) and shape (ME_BRUSH_SQUARE or ME_BRUSH_CIRCLE) covers the square
 * (dx, dy) from its middle. A square brush covers its whole square; a round
 * one a diamond up to 3 across and a disc beyond. */
static inline bool meBrushCovers(int size, int shape, int dx, int dy) {
    int r = size / 2;
    if (abs(dx) > r || abs(dy) > r) return false;
    if (shape != ME_BRUSH_CIRCLE) return true;
    if (size <= 3) return abs(dx) + abs(dy) <= r;
    return dx * dx + dy * dy <= r * r;
}

/* The squares of the map a stamp centred on (cx, cy) covers, written to out
 * as x and y pairs row by row from the top, at most max of them. Squares off
 * the map are left out. Returns how many were written. */
static inline int meBrushFootprint(int cx, int cy, int size, int shape,
                                   uint8_t (*out)[2], int max) {
    int r = size / 2;
    int count = 0;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int x = cx + dx, y = cy + dy;
            if (x < 0 || x > 255 || y < 0 || y > 255) continue;
            if (!meBrushCovers(size, shape, dx, dy)) continue;
            if (count >= max) return count;
            out[count][0] = (uint8_t)x;
            out[count][1] = (uint8_t)y;
            count++;
        }
    }
    return count;
}

/* Whether a left click in the 3D preview is handed to this tool: every tool
 * the editor has. The brushes, the flood fill and the placement tools work
 * on the square picked in the picture; the line, the rectangles, the ovals,
 * the selection box, the maze and the generator are dragged out over the
 * ground; the wand picks the square it starts from; and a paste waiting to
 * be placed follows the picked square and is placed by the click. A tool
 * left out here would show the note that it works in the flat view only. */
static inline bool meToolWorksIn3d(int tool) {
    switch (tool) {
    case ME_TOOL_PENCIL:
    case ME_TOOL_LINE:
    case ME_TOOL_RECT:
    case ME_TOOL_RECT_FILL:
    case ME_TOOL_OVAL:
    case ME_TOOL_OVAL_FILL:
    case ME_TOOL_SELECT:
    case ME_TOOL_FILL:
    case ME_TOOL_PLACE_BASE:
    case ME_TOOL_PLACE_PILL:
    case ME_TOOL_PLACE_START:
    case ME_TOOL_MAZE:
    case ME_TOOL_GENERATE:
    case ME_TOOL_WAND:
    case ME_TOOL_RAISE:
    case ME_TOOL_LOWER:
    case ME_TOOL_SMOOTH:
    case ME_TOOL_FLATTEN:
        return true;
    default:
        return false;
    }
}

#endif /* MAPEDITOR_BRUSH_H */
