/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * A scenario's map marker over the 3D view (test_scenario_marker_ground.c).
 *
 * scenario_marker_ground.h places the marker from whatever projection a view
 * hands it: the square's four corners on the screen, one square's size there,
 * and the point the pointer stands over. These check it against two stand-in
 * cameras with no GPU behind them: one looking straight down, where the
 * placement has to come out as the flat views' square, and one looking along
 * the ground at a slant, where the far edge is narrower than the near one.
 * Then the cases that decide whether anything is drawn: a square behind the
 * camera, a square off each side of the picture, and a square partly off it
 * or just past the bottom edge with its pointer still on the picture.
 */

#include <math.h>

#include "../../src/gui/scenario_marker_ring.h"
#include "../../src/gui/sdl3/scenario_marker_ground.h"
#include "test_harness.h"

/* A camera straight above the map: scale pixels to a square, with square
 * (cx, cy)'s north-west corner at the picture's (ox, oy). */
typedef struct {
    float scale, cx, cy, ox, oy;
} SmgFlat;

static bool smgFlatProject(const void *ctx, float mapX, float mapY, float *sx,
                           float *sy) {
    const SmgFlat *f = (const SmgFlat *)ctx;
    *sx = f->ox + (mapX - f->cx) * f->scale;
    *sy = f->oy + (mapY - f->cy) * f->scale;
    return true;
}

/* A camera standing south of the map looking north along it, height h above
 * the ground at map row eyeY, column eyeX, with a focal length of focal
 * pixels and the horizon across the picture at y = horizon. A point at or
 * south of the eye's row is behind it. */
typedef struct {
    float eyeX, eyeY, h, focal, midX, horizon;
} SmgSlant;

static bool smgSlantProject(const void *ctx, float mapX, float mapY,
                            float *sx, float *sy) {
    const SmgSlant *s = (const SmgSlant *)ctx;
    float depth = s->eyeY - mapY;
    if (depth <= 1e-4f) return false;
    *sx = s->midX + (mapX - s->eyeX) * s->focal / depth;
    *sy = s->horizon + s->h * s->focal / depth;
    return true;
}

static bool smgNear(float a, float b) { return fabsf(a - b) < 0.01f; }

/* A circle's outline has to be the line a script's own test on squares stops
 * players at: every edge between a square inside dx*dx + dy*dy <= r*r and one
 * outside it, each once, and no other. */
int run_scenario_marker_ring(void) {
    static const uint8_t halves[] = { 1, 2, 3, 29, 30, 255 };
    static ScnMarkerRingEdge edges[SCN_MARKER_RING_EDGES_MAX];
    size_t h;

    for (h = 0; h < sizeof(halves); h++) {
        double r = (double)halves[h] / 2.0;
        int    n = scnMarkerRingEdges(halves[h], edges);
        int    want = 0, x, y, i, j;

        for (y = -129; y <= 129; y++) {
            for (x = -129; x <= 129; x++) {
                bool in = (double)(x * x + y * y) <= r * r;
                want += in != ((double)((x - 1) * (x - 1) + y * y) <= r * r);
                want += in != ((double)(x * x + (y - 1) * (y - 1)) <= r * r);
            }
        }
        UT_ASSERT_MSG(n == want, "radius %.1f has %d edges, wanted %d", r, n,
                      want);
        for (i = 0; i < n; i++) {
            int    bx = edges[i].x - (edges[i].down ? 1 : 0);
            int    by = edges[i].y - (edges[i].down ? 0 : 1);
            double a  = (double)(edges[i].x * edges[i].x +
                                 edges[i].y * edges[i].y);
            double b  = (double)(bx * bx + by * by);

            UT_ASSERT_MSG((a <= r * r) != (b <= r * r),
                          "radius %.1f: edge %d at %d,%d is not on the line",
                          r, i, edges[i].x, edges[i].y);
            for (j = 0; j < i; j++) {
                UT_ASSERT_MSG(edges[i].x != edges[j].x ||
                              edges[i].y != edges[j].y ||
                              edges[i].down != edges[j].down,
                              "radius %.1f: edges %d and %d are the same", r,
                              j, i);
            }
        }
    }
    return 0;
}

/* A line marker runs down the east side of its own square and of those
 * below it. */
int run_scenario_marker_line(void) {
    static ScnMarkerRingEdge edges[SCN_MARKER_RING_EDGES_MAX];
    int i, n = scnMarkerEdges(SCN_MARKER_KIND_LINE, 255, edges);

    UT_ASSERT(n == 255);
    for (i = 0; i < n; i++) {
        UT_ASSERT(edges[i].down && edges[i].x == 1 && edges[i].y == i);
    }
    return 0;
}

int run_scenario_marker_ground_place(void) {
    const float classicPx = 32.0f;
    ScnMarkerGround g;

    /* Straight down at the classic view's own size: the four corners are the
     * square's, in order round it, the size is one classic square, and the
     * pointer stands over the middle of the top edge. */
    {
        SmgFlat f = { 32.0f, 100.0f, 100.0f, 200.0f, 150.0f };
        UT_ASSERT(scnMarkerGroundPlace(smgFlatProject, &f, 100, 100, 640.0f,
                                       480.0f, classicPx, &g));
        UT_ASSERT(smgNear(g.corner[0][0], 200.0f) && smgNear(g.corner[0][1], 150.0f));
        UT_ASSERT(smgNear(g.corner[1][0], 232.0f) && smgNear(g.corner[1][1], 150.0f));
        UT_ASSERT(smgNear(g.corner[2][0], 232.0f) && smgNear(g.corner[2][1], 182.0f));
        UT_ASSERT(smgNear(g.corner[3][0], 200.0f) && smgNear(g.corner[3][1], 182.0f));
        UT_ASSERT_MSG(smgNear(g.side, 32.0f), "side %f", (double)g.side);
        UT_ASSERT(smgNear(g.pointerX, 216.0f));
        UT_ASSERT(smgNear(g.topY, 150.0f));
    }

    /* The size is held to the ping's range: a square drawn tiny comes out at
     * one classic square, one drawn huge at the upper bound. */
    {
        SmgFlat tiny = { 4.0f, 100.0f, 100.0f, 200.0f, 150.0f };
        SmgFlat huge = { 400.0f, 100.0f, 100.0f, 100.0f, 50.0f };
        UT_ASSERT(scnMarkerGroundPlace(smgFlatProject, &tiny, 100, 100,
                                       640.0f, 480.0f, classicPx, &g));
        UT_ASSERT(smgNear(g.side, classicPx * PING_SCENE3D_MARKER_MIN_SQUARES));
        UT_ASSERT(scnMarkerGroundPlace(smgFlatProject, &huge, 100, 100,
                                       640.0f, 480.0f, classicPx, &g));
        UT_ASSERT(smgNear(g.side, classicPx * PING_SCENE3D_MARKER_MAX_SQUARES));
    }

    /* Along the ground at a slant: the far (north) edge is higher on the
     * picture and narrower than the near one, the pointer stands over the far
     * edge, and the square stays centred across. */
    {
        SmgSlant s = { 100.5f, 120.0f, 2.0f, 400.0f, 320.0f, 100.0f };
        UT_ASSERT(scnMarkerGroundPlace(smgSlantProject, &s, 100, 110, 640.0f,
                                       480.0f, classicPx, &g));
        float farW  = g.corner[1][0] - g.corner[0][0];
        float nearW = g.corner[2][0] - g.corner[3][0];
        UT_ASSERT_MSG(farW > 0.0f && nearW > farW, "far %f near %f",
                      (double)farW, (double)nearW);
        UT_ASSERT(g.corner[0][1] < g.corner[3][1]);
        UT_ASSERT(smgNear(g.topY, g.corner[0][1]));
        UT_ASSERT(smgNear(g.pointerX, 320.0f));
    }

    /* A square with a corner at or behind the camera has no shape to draw. */
    {
        SmgSlant s = { 100.5f, 120.0f, 2.0f, 400.0f, 320.0f, 100.0f };
        UT_ASSERT(!scnMarkerGroundPlace(smgSlantProject, &s, 100, 119, 640.0f,
                                        480.0f, classicPx, &g));
        UT_ASSERT(!scnMarkerGroundPlace(smgSlantProject, &s, 100, 125, 640.0f,
                                        480.0f, classicPx, &g));
    }

    /* Off the picture on each side: nothing. Partly off: placed, for the
     * caller to clip. */
    {
        SmgFlat f = { 32.0f, 100.0f, 100.0f, 0.0f, 0.0f };
        /* Square 100 is at x 0..32; square 79 ends at x -640. */
        UT_ASSERT(!scnMarkerGroundPlace(smgFlatProject, &f, 79, 105, 640.0f,
                                        480.0f, classicPx, &g));
        /* Off the right: square 121 starts at x 672. */
        UT_ASSERT(!scnMarkerGroundPlace(smgFlatProject, &f, 121, 105, 640.0f,
                                        480.0f, classicPx, &g));
        /* Off the top, pointer and all. */
        UT_ASSERT(!scnMarkerGroundPlace(smgFlatProject, &f, 105, 98, 640.0f,
                                        480.0f, classicPx, &g));
        /* Off the bottom by more than the pointer's room. */
        UT_ASSERT(!scnMarkerGroundPlace(smgFlatProject, &f, 105, 117, 640.0f,
                                        480.0f, classicPx, &g));
        /* Straddling the left edge. */
        {
            SmgFlat edge = { 32.0f, 100.0f, 100.0f, -16.0f, 100.0f };
            UT_ASSERT(scnMarkerGroundPlace(smgFlatProject, &edge, 100, 100,
                                           640.0f, 480.0f, classicPx, &g));
            UT_ASSERT(g.corner[0][0] < 0.0f && g.corner[1][0] > 0.0f);
        }
        /* Just past the bottom edge: the square is off, its pointer is on. */
        {
            SmgFlat below = { 32.0f, 100.0f, 100.0f, 100.0f, 490.0f };
            UT_ASSERT(scnMarkerGroundPlace(smgFlatProject, &below, 100, 100,
                                           640.0f, 480.0f, classicPx, &g));
        }
    }

    /* No projection, no placement. */
    UT_ASSERT(!scnMarkerGroundPlace(NULL, NULL, 100, 100, 640.0f, 480.0f,
                                    classicPx, &g));
    return 0;
}
