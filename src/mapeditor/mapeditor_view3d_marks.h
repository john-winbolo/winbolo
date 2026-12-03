/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor 3D View Marks
 *Filename:      mapeditor_view3d_marks.h
 *Purpose:
 *  What the editor hands the 3D preview to show on the
 *  ground besides the map: the squares of the selection,
 *  and the squares a paste, the text tool, the maze or the
 *  generator would place, with what each would get. Worked
 *  out here from the editor's own selection, clipboard and
 *  preview lists, with the rules the commits follow, so the
 *  preview shows what a click would do. The player starts
 *  too, as the tanks on boats the 2D view draws for them,
 *  and the edges of the scenario's regions.
 *  Plain C with no state.
 *********************************************************/

#ifndef MAPEDITOR_VIEW3D_MARKS_H
#define MAPEDITOR_VIEW3D_MARKS_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "global.h"
#include "screentank.h"
#include "tilenum.h"
#include "mapeditor_imgui.h"

/* A square the editor would place but has not: the terrain as the map holds
 * it (a mine included), the ground height it would get when hasHeight is
 * set (it keeps its own otherwise), and a pillbox (with its armour) or a
 * base that would stand on it. */
#define ME_VIEW3D_PENDING_PILL 1
#define ME_VIEW3D_PENDING_BASE 2
typedef struct MeView3dPending {
    uint8_t x, y;
    uint8_t terrain;
    uint8_t height;
    uint8_t hasHeight;
    uint8_t object;  /* 0, ME_VIEW3D_PENDING_PILL or ME_VIEW3D_PENDING_BASE */
    uint8_t armour;
} MeView3dPending;

/* Whether a square is one the editor changes: inside the mined border, as
 * meIsEditable in mapeditor.c. */
static inline bool meView3dEditable(int x, int y) {
    return x > MAP_MINE_EDGE_LEFT && x < MAP_MINE_EDGE_RIGHT &&
           y > MAP_MINE_EDGE_TOP && y < MAP_MINE_EDGE_BOTTOM;
}

/* Water that is always at sea level, which a square painted with it is put
 * at, as meSetTile in mapeditor.c does. */
static inline bool meView3dFlatWater(uint8_t terrain) {
    return terrain == DEEP_SEA || terrain == RIVER || terrain == BOAT;
}

/* The squares of a selection as a byte for each square of the map,
 * marks[mx * 256 + my]: 1 for a selected square and 0 for any other. The
 * rectangle runs from (x1, y1) to (x2, y2), corners included, in either
 * order; with a mask (a wand selection, mask[mx][my]) only the squares of it
 * inside the rectangle are selected. Squares off the map are left out.
 * Returns how many squares are selected. */
static inline int meView3dSelectionMarks(uint8_t *marks, int x1, int y1,
                                         int x2, int y2,
                                         const bool (*mask)[256]) {
    int count = 0;
    memset(marks, 0, 256 * 256);
    if (x1 > x2) { int t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; }
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > 255) x2 = 255;
    if (y2 > 255) y2 = 255;
    for (int x = x1; x <= x2; x++) {
        for (int y = y1; y <= y2; y++) {
            if (mask != NULL && !mask[x][y]) continue;
            marks[x * 256 + y] = 1;
            count++;
        }
    }
    return count;
}

/* The squares a clipboard pasted with its top left corner at (originX,
 * originY) would change, as meCommitPaste places them: every cell but the
 * transparent ones, on editable squares only, each with the clipboard's
 * height when it has heights (heights[cx][cy]) and otherwise at sea level
 * for flat water and its own height for the rest. Written to out, at most
 * max. Returns how many. */
static inline int meView3dPendingFromClip(MeView3dPending *out, int max,
                                          int originX, int originY,
                                          int clipW, int clipH,
                                          const uint8_t (*terrain)[256],
                                          const uint8_t (*heights)[256]) {
    int count = 0;
    for (int cx = 0; cx < clipW && cx < 256; cx++) {
        for (int cy = 0; cy < clipH && cy < 256; cy++) {
            uint8_t t = terrain[cx][cy];
            int mx = originX + cx, my = originY + cy;
            if (t == ME_TRANSPARENT || !meView3dEditable(mx, my)) continue;
            if (count >= max) return count;
            MeView3dPending *p = &out[count++];
            memset(p, 0, sizeof *p);
            p->x = (uint8_t)mx;
            p->y = (uint8_t)my;
            p->terrain = t;
            if (heights != NULL) {
                p->hasHeight = 1;
                p->height = heights[cx][cy];
            } else if (meView3dFlatWater(t)) {
                p->hasHeight = 1;
            }
        }
    }
    return count;
}

/* The squares of a preview list (the maze's or the generator's), as its
 * commit places them: editable squares only, each with its height from
 * heights when there is one and otherwise as a pasted square without
 * heights. Written to out, at most max. Returns how many. */
static inline int meView3dPendingFromList(MeView3dPending *out, int max,
                                          const int *xs, const int *ys,
                                          const uint8_t *terrain,
                                          const uint8_t *heights,
                                          int listCount) {
    int count = 0;
    for (int i = 0; i < listCount; i++) {
        if (!meView3dEditable(xs[i], ys[i])) continue;
        if (count >= max) return count;
        MeView3dPending *p = &out[count++];
        memset(p, 0, sizeof *p);
        p->x = (uint8_t)xs[i];
        p->y = (uint8_t)ys[i];
        p->terrain = terrain[i];
        if (heights != NULL) {
            p->hasHeight = 1;
            p->height = heights[i];
        } else if (meView3dFlatWater(terrain[i])) {
            p->hasHeight = 1;
        }
    }
    return count;
}

/* A player start: its square, and the way the 2D view's boat faces on it,
 * startsConvertDir of the start's dir (0 north, 4 east, 16 to the circle). */
typedef struct MeView3dStart {
    uint8_t x, y;
    uint8_t facing;
} MeView3dStart;

/* The starts as the 3D view's tank list: the player's own tank on a boat in
 * the middle of each start's square, facing as the 2D view's boat does,
 * which is how a tank stands there when it is put on the map. Starts past
 * the first MAX_TANKS are left out. Returns how many are listed. */
static inline int meView3dStartTanks(screenTanks *out, const MeView3dStart *starts,
                                     int count) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < count && i < MAX_TANKS; i++) {
        screenPosTank *t = &out->pos[out->numTanksScreen++];
        uint8_t facing = (uint8_t)(starts[i].facing & 15);
        t->mx = starts[i].x;
        t->my = starts[i].y;
        t->angle = (uint8_t)(facing * 16);
        t->frame = (uint8_t)(facing + TANK_BOAT_ADD);
        t->playerNum = (uint8_t)i;
    }
    return out->numTanksScreen;
}

/* The points round a scenario region's edge, a square apart, for the 3D view
 * to draw it on the ground: the region (x, y) with w by h squares covers the
 * squares from (x, y) to (x + w - 1, y + h - 1), so its edge runs along the
 * square corners from (x, y) to (x + w, y + h). Clockwise from the top left
 * corner, ending on it again so a line through every point closes the shape.
 * Each point is a map x and y in squares. A step of one square lets a line
 * between two points follow the ground over a hill and stop where it goes
 * behind the camera. Returns how many points are written, 0 for a region
 * with no size or no room for its points. */
static inline int meView3dRegionEdge(float (*out)[2], int max, int x, int y,
                                     int w, int h) {
    int need = 2 * (w + h) + 1;
    int n = 0;
    if (out == NULL || w <= 0 || h <= 0 || need > max) {
        return 0;
    }
    for (int i = 0; i < w; i++) {         /* top, west to east */
        out[n][0] = (float)(x + i); out[n][1] = (float)y; n++;
    }
    for (int i = 0; i < h; i++) {         /* east side, north to south */
        out[n][0] = (float)(x + w); out[n][1] = (float)(y + i); n++;
    }
    for (int i = 0; i < w; i++) {         /* bottom, east to west */
        out[n][0] = (float)(x + w - i); out[n][1] = (float)(y + h); n++;
    }
    for (int i = 0; i < h; i++) {         /* west side, south to north */
        out[n][0] = (float)x; out[n][1] = (float)(y + h - i); n++;
    }
    out[n][0] = (float)x;
    out[n][1] = (float)y;
    n++;
    return n;
}

#endif /* MAPEDITOR_VIEW3D_MARKS_H */
