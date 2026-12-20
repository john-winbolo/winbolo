/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          scenario_marker_ground.h
 * Purpose:       Where a scenario's map marker goes over a
 *                picture that sees the map in perspective:
 *                the four corners of the square it names, as
 *                that view's camera puts them on the screen,
 *                the size of one square there, and the point
 *                the pointer stands over.
 *
 *                The flat views place a marker with a centre
 *                and a square size (scnMarkerDraw). The 3D
 *                view cannot: the square is a four-sided
 *                shape lying on the ground, narrower the
 *                further off it is. This works the shape out
 *                from any view's own projection, handed in,
 *                and says whether there is anything of it to
 *                draw; scnMarkerDrawGround draws it.
 *
 *                Plain C with no state and no SDL, so the
 *                placement can be tested without a camera.
 *********************************************************/

#ifndef WINBOLO_SCENARIO_MARKER_GROUND_H
#define WINBOLO_SCENARIO_MARKER_GROUND_H

#include <math.h>
#include <stdbool.h>

#include "../ping_kinds.h" /* pingScene3dMarkerPx — the size a ping gets there */

#ifdef __cplusplus
extern "C" {
#endif

/* A view's projection: the screen point, in that view's own pixels, of the
 * ground at (mapX, mapY) in map squares. False for a point the camera cannot
 * put on the screen (at or behind it). */
typedef bool (*ScnMarkerProjectFn)(const void *ctx, float mapX, float mapY,
                                   float *sx, float *sy);

typedef struct ScnMarkerGround {
    /* The square's corners on the screen, in order round it: north-west,
     * north-east, south-east, south-west. */
    float corner[4][2];
    /* One map square at that place on the screen, held to the range a smart
     * ping's marker is (pingScene3dMarkerPx), which the outline's thickness
     * and the pointer are sized from. */
    float side;
    /* Where the pointer stands: across, the middle of the corners; down, the
     * highest corner on the screen, so the pointer is above the whole
     * square whichever way the camera faces. */
    float pointerX;
    float topY;
} ScnMarkerGround;

/*********************************************************
 *NAME:          scnMarkerGroundPlace
 *PURPOSE:
 *  The marker on square (sqX, sqY) over a view viewW by
 *  viewH pixels, through that view's projection.
 *
 *  False, and nothing to draw, when a corner of the square is
 *  at or behind the camera, or when the whole square and the
 *  pointer above it are off the view. A square partly off the
 *  view is placed; the caller clips it to the view.
 *
 *ARGUMENTS:
 *  project, ctx - the view's projection and its argument
 *  sqX, sqY     - the map square
 *  viewW, viewH - the view's size, in its pixels
 *  classicPx    - one square of the classic view at the
 *                 window's zoom
 *  out          - receives the placement
 *********************************************************/
static inline bool scnMarkerGroundPlace(ScnMarkerProjectFn project,
                                        const void *ctx, int sqX, int sqY,
                                        float viewW, float viewH,
                                        float classicPx,
                                        ScnMarkerGround *out) {
    static const float offs[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f },
                                      { 1.0f, 1.0f }, { 0.0f, 1.0f } };
    float minX, maxX, minY, maxY, across, along, dx, dy, margin;
    int   i;

    if (project == 0 || out == 0) return false;
    for (i = 0; i < 4; i++) {
        float sx = 0.0f, sy = 0.0f;
        if (!project(ctx, (float)sqX + offs[i][0], (float)sqY + offs[i][1],
                     &sx, &sy)) {
            return false;
        }
        /* A camera that could not be worked out gives NaN; there is no
           shape to draw from that. */
        if (!(sx == sx) || !(sy == sy)) return false;
        out->corner[i][0] = sx;
        out->corner[i][1] = sy;
    }

    /* The two lines through the middle of the square, west edge to east and
       north edge to south, measured as the 3D view measures a ping's. */
    dx = (out->corner[1][0] + out->corner[2][0] - out->corner[0][0] -
          out->corner[3][0]) * 0.5f;
    dy = (out->corner[1][1] + out->corner[2][1] - out->corner[0][1] -
          out->corner[3][1]) * 0.5f;
    across = dx * dx + dy * dy;
    dx = (out->corner[3][0] + out->corner[2][0] - out->corner[0][0] -
          out->corner[1][0]) * 0.5f;
    dy = (out->corner[3][1] + out->corner[2][1] - out->corner[0][1] -
          out->corner[1][1]) * 0.5f;
    along = dx * dx + dy * dy;
    across = sqrtf(across);
    along  = sqrtf(along);
    out->side = pingScene3dMarkerPx(across, along, classicPx);

    minX = maxX = out->corner[0][0];
    minY = maxY = out->corner[0][1];
    for (i = 1; i < 4; i++) {
        if (out->corner[i][0] < minX) minX = out->corner[i][0];
        if (out->corner[i][0] > maxX) maxX = out->corner[i][0];
        if (out->corner[i][1] < minY) minY = out->corner[i][1];
        if (out->corner[i][1] > maxY) maxY = out->corner[i][1];
    }
    out->pointerX = (out->corner[0][0] + out->corner[1][0] +
                     out->corner[2][0] + out->corner[3][0]) * 0.25f;
    out->topY = minY;

    /* The pointer stands above the square, so a square just past the bottom
       edge can still have its pointer on the view: one marker size of room
       below. A square past the top edge has its pointer further up still. */
    margin = out->side;
    if (maxX < 0.0f || minX > viewW) return false;
    if (maxY < 0.0f || minY - margin > viewH) return false;
    return true;
}

#ifdef __cplusplus
}
#endif

#endif /* WINBOLO_SCENARIO_MARKER_GROUND_H */
