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
 *Name:          Scene3D Inset
 *Filename:      scene3d_inset.h
 *Purpose:
 *  The arithmetic behind the small classic map in the corner
 *  of the 3D view: how big the square may be, how a drag on
 *  its corner grip resizes it, the three sizes the settings
 *  offer, and the wedge drawn on the player's tank that shows
 *  which way the 3D camera looks. Plain C with no renderer,
 *  so the unit tests run it directly.
 *********************************************************/

#ifndef SCENE3D_INSET_H
#define SCENE3D_INSET_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The smallest side the corner map takes, in pixels, which is also the
 * small size Settings offers. */
#define SCENE3D_INSET_MIN_PX 92.0f

/* The three sizes Settings offers, smallest first. Medium is the size a
 * player starts with. */
#define SCENE3D_INSET_SMALL  0
#define SCENE3D_INSET_MEDIUM 1
#define SCENE3D_INSET_LARGE  2
#define SCENE3D_INSET_SIZES  3

/* The side, in pixels, each of the three sizes stands for. Out of range
 * reads as medium. */
float scene3dInsetChoiceSize(int choice);

/* The one of the three sizes nearest to a side in pixels, for showing a size
 * the corner grip has set as one of them. */
int scene3dInsetNearestChoice(float size);

/* The largest side the corner map may take in a scene of sceneW x sceneH
 * pixels: a third of the smaller side, and never under SCENE3D_INSET_MIN_PX. */
float scene3dInsetMaxSize(float sceneW, float sceneH);

/* A side held between SCENE3D_INSET_MIN_PX and scene3dInsetMaxSize, and
 * rounded to a whole pixel. A side that is not a number reads as medium. */
float scene3dInsetClampSize(float size, float sceneW, float sceneH);

/* The side a drag of the top right grip asks for, before clamping: the side
 * when the drag began, changed by the pointer's travel from where it was
 * pressed along whichever axis it has gone further, right and up growing it
 * and left and down shrinking it. (dx, dy) is that travel in screen pixels,
 * x to the right and y down. */
float scene3dInsetDragSize(float startSize, float dx, float dy);

/* The wedge on the player's tank: a triangle with its point at (cx, cy) and
 * its wide end `length` pixels away, opening `halfAngle` radians either side
 * of the way the camera looks. yaw is radians clockwise from north, the map
 * is drawn with north up, and screen y runs down. xy is written as the point,
 * then the left corner, then the right one, each as x then y. */
void scene3dInsetWedge(float cx, float cy, float yaw, float length,
                       float halfAngle, float xy[6]);

/* How far the 3D camera sees either side of the way it looks, in radians,
 * for a vertical field of view of fovY radians in a view viewW x viewH
 * pixels: the half of its field of view across. Held to
 * SCENE3D_INSET_WEDGE_HALF_LEAST .. SCENE3D_INSET_WEDGE_HALF_MOST, and the
 * least for a view with no size. */
#define SCENE3D_INSET_WEDGE_HALF_LEAST 0.15f
#define SCENE3D_INSET_WEDGE_HALF_MOST  1.30f
float scene3dInsetWedgeHalfAngle(float fovY, float viewW, float viewH);

/* The wedge's wide end as an arc, for a wedge drawn as a fan: `count` points
 * (at least 2) from the left corner to the right one, each `length` pixels
 * from (cx, cy), written into xy as x then y. The first and last are the
 * corners scene3dInsetWedge gives. */
void scene3dInsetWedgeArc(float cx, float cy, float yaw, float length,
                          float halfAngle, int count, float *xy);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_INSET_H */
