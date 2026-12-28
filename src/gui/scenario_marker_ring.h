/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          scenario_marker_ring.h
 * Purpose:       The outline of a scenario's circle marker
 *                (SCN_MARKER_KIND_CIRCLE), and the edges of its
 *                line marker (SCN_MARKER_KIND_LINE).
 *
 *                The circle is every map square whose middle
 *                is within the radius of the centre square's
 *                middle, so a script that keeps players in
 *                with x*x + y*y <= r*r on whole squares draws
 *                exactly the line they stop at. The outline
 *                runs along the edges of those squares.
 *
 *                Plain C with no state and no SDL: the game's
 *                views and the Log Viewer's walk the same
 *                edges and each draws them its own way.
 *********************************************************/

#ifndef WINBOLO_SCENARIO_MARKER_RING_H
#define WINBOLO_SCENARIO_MARKER_RING_H

#include <stdbool.h>
#include <stdint.h>

#include "scenario_panel.h" /* ScnMarkerKind */

/* The most edges one outline has: under 2 a row and 2 a column, twice over,
 * for the 255 rows and columns the largest radius reaches. */
#define SCN_MARKER_RING_EDGES_MAX 1040

/* One edge of a square, one square long, in squares from the north-west
 * corner of the centre square. */
typedef struct {
    int16_t x, y;
    bool    down;      /* runs south from (x, y); otherwise east */
} ScnMarkerRingEdge;

/* How many squares either side of the centre column are in the circle dy rows
 * from the centre, -1 for a row with none. half is the radius in half
 * squares, as the marker carries it. */
static inline int scnMarkerRingReach(int half, int dy) {
    int dx = -1;

    while (4 * ((dx + 1) * (dx + 1) + dy * dy) <= half * half) dx++;
    return dx;
}

/* The outline's edges into out, which holds SCN_MARKER_RING_EDGES_MAX.
 * Returns how many there are. */
static inline int scnMarkerRingEdges(uint8_t half, ScnMarkerRingEdge *out) {
    int n = 0, above = -1, dy, x;

    for (dy = -(half / 2); dy <= half / 2 + 1; dy++) {
        int here = scnMarkerRingReach(half, dy);
        int wide = here > above ? here : above;
        int thin = here > above ? above : here;

        if (n + 2 * (wide - thin) + 3 > SCN_MARKER_RING_EDGES_MAX) break;
        /* The step between this row and the one above it: the squares only
           the wider of the two has. */
        for (x = -wide; x <= wide; x++) {
            if (thin >= 0 && x >= -thin && x <= thin) continue;
            out[n].x    = (int16_t)x;
            out[n].y    = (int16_t)dy;
            out[n].down = false;
            n++;
        }
        if (here >= 0) {
            out[n].x    = (int16_t)-here;
            out[n].y    = (int16_t)dy;
            out[n].down = true;
            n++;
            out[n].x    = (int16_t)(here + 1);
            out[n].y    = (int16_t)dy;
            out[n].down = true;
            n++;
        }
        above = here;
    }
    return n;
}

/* Whether a marker of this kind is drawn as edges, by scnMarkerEdges, and not
 * as a mark on one square. */
static inline bool scnMarkerIsEdges(uint8_t kind) {
    return kind == SCN_MARKER_KIND_CIRCLE || kind == SCN_MARKER_KIND_LINE;
}

/* The edges of a circle or a line marker, from its own square, into out as
 * scnMarkerRingEdges does. size is what the marker's slot byte carries: the
 * radius in half squares, or how many squares south the line runs, along
 * their east sides. */
static inline int scnMarkerEdges(uint8_t kind, uint8_t size,
                                 ScnMarkerRingEdge *out) {
    int n;

    if (kind != SCN_MARKER_KIND_LINE) return scnMarkerRingEdges(size, out);
    for (n = 0; n < (int)size; n++) {
        out[n].x    = 1;
        out[n].y    = (int16_t)n;
        out[n].down = true;
    }
    return n;
}

#endif /* WINBOLO_SCENARIO_MARKER_RING_H */
