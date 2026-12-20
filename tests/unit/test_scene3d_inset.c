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
 * The 3D view's corner map: its sizes, the drag on its grip
 * and the camera wedge (scene3d_inset.c); and the builder
 * indicator's disc over the 3D view (scene3d_compass.c).
 *********************************************************/

#include <math.h>

#include "test_harness.h"
#include "scene3d/scene3d_inset.h"
#include "scene3d/scene3d_compass.h"

#define PI_F 3.14159265359f

static int near(float a, float b) {
    return fabsf(a - b) < 1e-4f;
}

int run_scene3d_inset_size(void) {
    float small  = scene3dInsetChoiceSize(SCENE3D_INSET_SMALL);
    float medium = scene3dInsetChoiceSize(SCENE3D_INSET_MEDIUM);
    float large  = scene3dInsetChoiceSize(SCENE3D_INSET_LARGE);

    /* Small is the least size, and the three go up. Out of range
     * reads as medium. */
    UT_ASSERT(small == SCENE3D_INSET_MIN_PX);
    UT_ASSERT(small < medium && medium < large);
    UT_ASSERT(scene3dInsetChoiceSize(-1) == medium);
    UT_ASSERT(scene3dInsetChoiceSize(SCENE3D_INSET_SIZES) == medium);

    /* Each size reads back as itself, and a size between two reads as the
     * nearer. */
    UT_ASSERT(scene3dInsetNearestChoice(small) == SCENE3D_INSET_SMALL);
    UT_ASSERT(scene3dInsetNearestChoice(medium) == SCENE3D_INSET_MEDIUM);
    UT_ASSERT(scene3dInsetNearestChoice(large) == SCENE3D_INSET_LARGE);
    UT_ASSERT(scene3dInsetNearestChoice(medium + 1.0f) == SCENE3D_INSET_MEDIUM);
    UT_ASSERT(scene3dInsetNearestChoice(large - 1.0f) == SCENE3D_INSET_LARGE);
    UT_ASSERT(scene3dInsetNearestChoice(10.0f) == SCENE3D_INSET_SMALL);
    UT_ASSERT(scene3dInsetNearestChoice(5000.0f) == SCENE3D_INSET_LARGE);
    UT_ASSERT(scene3dInsetNearestChoice(NAN) == SCENE3D_INSET_MEDIUM);

    /* The most is a third of the smaller side, whichever side that is. */
    UT_ASSERT(scene3dInsetMaxSize(1200.0f, 900.0f) == 300.0f);
    UT_ASSERT(scene3dInsetMaxSize(600.0f, 1500.0f) == 200.0f);
    /* A scene too small for a third to reach the least gets the least. */
    UT_ASSERT(scene3dInsetMaxSize(200.0f, 200.0f) == SCENE3D_INSET_MIN_PX);
    UT_ASSERT(scene3dInsetMaxSize(0.0f, 0.0f) == SCENE3D_INSET_MIN_PX);

    /* Held between the two, and rounded to a whole pixel. */
    UT_ASSERT(scene3dInsetClampSize(10.0f, 1200.0f, 900.0f) == SCENE3D_INSET_MIN_PX);
    UT_ASSERT(scene3dInsetClampSize(1000.0f, 1200.0f, 900.0f) == 300.0f);
    UT_ASSERT(scene3dInsetClampSize(150.4f, 1200.0f, 900.0f) == 150.0f);
    UT_ASSERT(scene3dInsetClampSize(150.6f, 1200.0f, 900.0f) == 151.0f);
    UT_ASSERT(scene3dInsetClampSize(NAN, 1200.0f, 900.0f) == medium);
    /* A large size in a small window comes down to what the window allows. */
    UT_ASSERT(scene3dInsetClampSize(large, 600.0f, 450.0f) == 150.0f);

    /* The grip is on the top right corner: right or up grows the square,
     * left or down shrinks it, and the axis the pointer went further along
     * decides. */
    UT_ASSERT(scene3dInsetDragSize(100.0f, 0.0f, 0.0f) == 100.0f);
    UT_ASSERT(scene3dInsetDragSize(100.0f, 30.0f, 0.0f) == 130.0f);
    UT_ASSERT(scene3dInsetDragSize(100.0f, 0.0f, -40.0f) == 140.0f);
    UT_ASSERT(scene3dInsetDragSize(100.0f, 30.0f, -40.0f) == 140.0f);
    UT_ASSERT(scene3dInsetDragSize(100.0f, -20.0f, 10.0f) == 80.0f);
    UT_ASSERT(scene3dInsetDragSize(100.0f, -20.0f, -5.0f) == 80.0f);
    UT_ASSERT(scene3dInsetDragSize(100.0f, 5.0f, 25.0f) == 75.0f);
    return 0;
}

int run_scene3d_inset_wedge(void) {
    float xy[6];

    /* Looking north: the point on the tank, the wide end straight up the
     * screen, the left corner to the left. */
    scene3dInsetWedge(50.0f, 60.0f, 0.0f, 10.0f, PI_F / 4.0f, xy);
    UT_ASSERT(xy[0] == 50.0f && xy[1] == 60.0f);
    UT_ASSERT(near(xy[2], 50.0f - 10.0f * sinf(PI_F / 4.0f)));
    UT_ASSERT(near(xy[3], 60.0f - 10.0f * cosf(PI_F / 4.0f)));
    UT_ASSERT(near(xy[4], 50.0f + 10.0f * sinf(PI_F / 4.0f)));
    UT_ASSERT(near(xy[5], xy[3]));

    /* A narrow wedge looking east points right along the screen; south,
     * down it; west, left. */
    scene3dInsetWedge(0.0f, 0.0f, PI_F * 0.5f, 10.0f, 0.0f, xy);
    UT_ASSERT(near(xy[2], 10.0f) && near(xy[3], 0.0f));
    UT_ASSERT(near(xy[4], 10.0f) && near(xy[5], 0.0f));
    scene3dInsetWedge(0.0f, 0.0f, PI_F, 10.0f, 0.0f, xy);
    UT_ASSERT(near(xy[2], 0.0f) && near(xy[3], 10.0f));
    scene3dInsetWedge(0.0f, 0.0f, -PI_F * 0.5f, 10.0f, 0.0f, xy);
    UT_ASSERT(near(xy[2], -10.0f) && near(xy[3], 0.0f));

    /* Looking east, the left corner is the one towards north (up). */
    scene3dInsetWedge(0.0f, 0.0f, PI_F * 0.5f, 10.0f, 0.3f, xy);
    UT_ASSERT(xy[3] < 0.0f && xy[5] > 0.0f);
    UT_ASSERT(near(hypotf(xy[2], xy[3]), 10.0f));
    UT_ASSERT(near(hypotf(xy[4], xy[5]), 10.0f));

    /* As wide as the camera sees across: a square view sees as far either
     * side as up and down, a view twice as wide further, and it is held to
     * its limits, with the least for a view that has no size. */
    UT_ASSERT(near(scene3dInsetWedgeHalfAngle(PI_F / 2.0f, 100.0f, 100.0f), PI_F / 4.0f));
    UT_ASSERT(near(scene3dInsetWedgeHalfAngle(PI_F / 2.0f, 200.0f, 100.0f), atanf(2.0f)));
    UT_ASSERT(scene3dInsetWedgeHalfAngle(PI_F / 2.0f, 200.0f, 100.0f) >
              scene3dInsetWedgeHalfAngle(PI_F / 2.0f, 100.0f, 100.0f));
    UT_ASSERT(scene3dInsetWedgeHalfAngle(3.0f, 1000.0f, 10.0f) == SCENE3D_INSET_WEDGE_HALF_MOST);
    UT_ASSERT(scene3dInsetWedgeHalfAngle(0.01f, 10.0f, 1000.0f) == SCENE3D_INSET_WEDGE_HALF_LEAST);
    UT_ASSERT(scene3dInsetWedgeHalfAngle(1.0f, 0.0f, 100.0f) == SCENE3D_INSET_WEDGE_HALF_LEAST);
    UT_ASSERT(scene3dInsetWedgeHalfAngle(NAN, 100.0f, 100.0f) == SCENE3D_INSET_WEDGE_HALF_LEAST);

    /* The far edge as an arc: its ends are the wedge's corners, its middle
     * is straight out the way the camera looks, and every point is the
     * length away. */
    {
        float arc[5 * 2];
        scene3dInsetWedge(20.0f, 30.0f, 0.7f, 12.0f, 0.4f, xy);
        scene3dInsetWedgeArc(20.0f, 30.0f, 0.7f, 12.0f, 0.4f, 5, arc);
        UT_ASSERT(near(arc[0], xy[2]) && near(arc[1], xy[3]));
        UT_ASSERT(near(arc[8], xy[4]) && near(arc[9], xy[5]));
        UT_ASSERT(near(arc[4], 20.0f + 12.0f * sinf(0.7f)));
        UT_ASSERT(near(arc[5], 30.0f - 12.0f * cosf(0.7f)));
        for (int i = 0; i < 5; i++) {
            UT_ASSERT(near(hypotf(arc[i * 2] - 20.0f, arc[i * 2 + 1] - 30.0f), 12.0f));
        }
    }
    return 0;
}

/* The builder indicator over the 3D view: which way its pointer goes on the
 * screen for the camera's yaw and the builder's status angle, how flat the
 * disc is for the camera's pitch, and where north sits on it. */
int run_scene3d_compass(void) {
    float x = 0.0f, y = 0.0f;

    /* The status angle is 256ths of a turn clockwise from north, from the
     * builder to the tank: a builder north of the tank has an angle of 128
     * (the tank is south of him), and the way out to him is north. */
    UT_ASSERT(near(scene3dCompassBuilderBearing(128.0f), 0.0f));
    UT_ASSERT(near(scene3dCompassBuilderBearing(192.0f), PI_F * 0.5f));  /* east */
    UT_ASSERT(near(fabsf(scene3dCompassBuilderBearing(0.0f)), PI_F));    /* south */
    UT_ASSERT(near(scene3dCompassBuilderBearing(64.0f), -PI_F * 0.5f));  /* west */

    /* On the screen: the camera looking north (top-down, or chasing a tank
     * facing north) shows the map as it is. */
    UT_ASSERT(near(scene3dCompassScreenBearing(0.0f, 0.0f), 0.0f));
    UT_ASSERT(near(scene3dCompassScreenBearing(PI_F * 0.5f, 0.0f), PI_F * 0.5f));
    /* Chasing a tank facing east: a builder east of it is straight ahead, up
     * the screen; one north of it is to the left; one south to the right. */
    UT_ASSERT(near(scene3dCompassScreenBearing(PI_F * 0.5f, PI_F * 0.5f), 0.0f));
    UT_ASSERT(near(scene3dCompassScreenBearing(0.0f, PI_F * 0.5f), -PI_F * 0.5f));
    UT_ASSERT(near(scene3dCompassScreenBearing(PI_F, PI_F * 0.5f), PI_F * 0.5f));
    /* Behind the camera is straight down the screen, either way round, and
     * the answer is always in -pi..pi, whatever the inputs wrap to. */
    UT_ASSERT(near(fabsf(scene3dCompassScreenBearing(PI_F * 0.5f, -PI_F * 0.5f)), PI_F));
    UT_ASSERT(near(scene3dCompassScreenBearing(0.1f + 4.0f * PI_F, 0.1f), 0.0f));
    UT_ASSERT(near(scene3dCompassScreenBearing(-3.0f, 3.0f), -6.0f + 2.0f * PI_F));
    for (int i = -20; i <= 20; i++) {
        float b = scene3dCompassScreenBearing((float)i * 0.7f, (float)-i * 1.3f);
        UT_ASSERT(b >= -PI_F - 1e-4f && b <= PI_F + 1e-4f);
    }
    UT_ASSERT(scene3dCompassWrap(NAN) == 0.0f);

    /* The disc's tilt: a circle straight down, flattest at the horizon,
     * flatter the lower the camera looks; and its side shows only from the
     * side. */
    UT_ASSERT(near(scene3dCompassSquash(PI_F * 0.5f), 1.0f));
    UT_ASSERT(near(scene3dCompassSquash(0.0f), SCENE3D_COMPASS_SQUASH_LEAST));
    UT_ASSERT(scene3dCompassSquash(-0.5f) == scene3dCompassSquash(0.0f));
    UT_ASSERT(scene3dCompassSquash(0.42f) < scene3dCompassSquash(0.9f));
    UT_ASSERT(scene3dCompassSquash(0.42f) > SCENE3D_COMPASS_SQUASH_LEAST);
    UT_ASSERT(near(scene3dCompassSquash(NAN), 1.0f));
    UT_ASSERT(near(scene3dCompassEdge(PI_F * 0.5f), 0.0f));
    UT_ASSERT(near(scene3dCompassEdge(0.0f), SCENE3D_COMPASS_EDGE));
    UT_ASSERT(scene3dCompassEdge(0.42f) > scene3dCompassEdge(0.9f));

    /* Points on the disc: up the screen is squashed, across is not. */
    scene3dCompassPoint(50.0f, 40.0f, 10.0f, 0.5f, 0.0f, 1.0f, &x, &y);
    UT_ASSERT(near(x, 50.0f) && near(y, 35.0f));
    scene3dCompassPoint(50.0f, 40.0f, 10.0f, 0.5f, PI_F * 0.5f, 1.0f, &x, &y);
    UT_ASSERT(near(x, 60.0f) && near(y, 40.0f));
    scene3dCompassPoint(50.0f, 40.0f, 10.0f, 0.5f, PI_F, 0.5f, &x, &y);
    UT_ASSERT(near(x, 50.0f) && near(y, 42.5f));
    /* Across is to the right of the way given, seen from above: pointing up,
     * that is the right of the screen; pointing right, it is down. */
    scene3dCompassPlace(0.0f, 0.0f, 10.0f, 1.0f, 0.0f, 0.0f, 0.5f, &x, &y);
    UT_ASSERT(near(x, 5.0f) && near(y, 0.0f));
    scene3dCompassPlace(0.0f, 0.0f, 10.0f, 0.5f, PI_F * 0.5f, 0.0f, 0.5f, &x, &y);
    UT_ASSERT(near(x, 0.0f) && near(y, 2.5f));

    /* North on the rim: at the top looking north; looking east, north is on
     * the left; looking south, at the bottom; looking west, on the right. */
    scene3dCompassPoint(0.0f, 0.0f, 10.0f, 0.6f,
                        scene3dCompassScreenBearing(0.0f, 0.0f), 1.0f, &x, &y);
    UT_ASSERT(near(x, 0.0f) && near(y, -6.0f));
    scene3dCompassPoint(0.0f, 0.0f, 10.0f, 0.6f,
                        scene3dCompassScreenBearing(0.0f, PI_F * 0.5f), 1.0f, &x, &y);
    UT_ASSERT(near(x, -10.0f) && near(y, 0.0f));
    scene3dCompassPoint(0.0f, 0.0f, 10.0f, 0.6f,
                        scene3dCompassScreenBearing(0.0f, PI_F), 1.0f, &x, &y);
    UT_ASSERT(near(x, 0.0f) && near(y, 6.0f));
    scene3dCompassPoint(0.0f, 0.0f, 10.0f, 0.6f,
                        scene3dCompassScreenBearing(0.0f, -PI_F * 0.5f), 1.0f, &x, &y);
    UT_ASSERT(near(x, 10.0f) && near(y, 0.0f));

    /* The pointer and the builder on the screen agree: a builder due east of
     * a tank the camera chases facing east is ahead, and the pointer's tip
     * is straight up the disc. */
    scene3dCompassPoint(0.0f, 0.0f, 10.0f, 0.6f,
                        scene3dCompassScreenBearing(scene3dCompassBuilderBearing(192.0f),
                                                    PI_F * 0.5f),
                        1.0f, &x, &y);
    UT_ASSERT(near(x, 0.0f) && near(y, -6.0f));
    return 0;
}
