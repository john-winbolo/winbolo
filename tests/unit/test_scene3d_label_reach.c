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
 * How far off a low 3D camera still shows a tank's name, and
 * with it the Log Viewer's bars and builder marker over the
 * tank (scene3d_label_reach.h).
 *********************************************************/

#include "test_harness.h"
#include "scene3d/scene3d_label_reach.h"

int run_scene3d_label_reach(void) {
    /* A camera 8 squares back at slide 0.3 reaches 8 + 11 + 9 = 28 squares. */
    float reach = 8.0f + SCENE3D_LABEL_FAR_LOW + SCENE3D_LABEL_FAR_PER_SLIDE * 0.3f;

    UT_ASSERT(scene3dLabelInReach(0.3f, 8.0f, 0.0f));
    UT_ASSERT(scene3dLabelInReach(0.3f, 8.0f, reach * reach));
    UT_ASSERT(!scene3dLabelInReach(0.3f, 8.0f, (reach + 0.5f) * (reach + 0.5f)));

    /* Zoomed out, the camera's own distance is added: a tank 30 squares
       off, out of reach of the camera above, is in reach of one 16 back. */
    UT_ASSERT(!scene3dLabelInReach(0.3f, 8.0f, 30.0f * 30.0f));
    UT_ASSERT(scene3dLabelInReach(0.3f, 16.0f, 30.0f * 30.0f));

    /* At slide 0.6 and above nothing is too far. */
    UT_ASSERT(scene3dLabelInReach(SCENE3D_LABEL_FAR_SLIDE, 8.0f, 1.0e6f));
    UT_ASSERT(scene3dLabelInReach(1.0f, 8.0f, 1.0e6f));
    UT_ASSERT(!scene3dLabelInReach(0.59f, 8.0f, 1.0e6f));

    return 0;
}
