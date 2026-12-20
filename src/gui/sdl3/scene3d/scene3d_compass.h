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
 *Name:          Scene3D Compass
 *Filename:      scene3d_compass.h
 *Purpose:
 *  The arithmetic behind the builder indicator the status
 *  panel shows while the 3D view is up. In the classic view
 *  the indicator is a ring with a line from its middle the
 *  way the builder is from the tank, with north at the top.
 *  Over the 3D view the same indicator is a disc lying on
 *  the ground, seen from the camera: it is turned with the
 *  camera, so its pointer shows which way the builder is in
 *  the picture, and it is squashed to an ellipse more the
 *  lower the camera looks, so it reads as lying flat. A mark
 *  on its rim shows north, which makes it a compass as well.
 *
 *  Angles are radians clockwise from north, as the camera's
 *  yaw is (scene3d_camera.h). A bearing on the screen is
 *  radians clockwise from straight up the screen. Screen y
 *  runs down. Plain C with no renderer, so the unit tests
 *  run it directly.
 *********************************************************/

#ifndef SCENE3D_COMPASS_H
#define SCENE3D_COMPASS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The disc's height as a share of its width with the camera level with the
 * ground. It grows to 1, a circle, with the camera looking straight down. A
 * disc squashed as hard as the camera's own view of the ground would be too
 * thin to read at the status panel's size. */
#define SCENE3D_COMPASS_SQUASH_LEAST 0.30f
/* How thick the disc is, as a share of its radius, seen from the side. Seen
 * from above none of its edge shows. */
#define SCENE3D_COMPASS_EDGE         0.16f

/* An angle brought into -pi..pi. */
float scene3dCompassWrap(float angle);

/* The way from the tank to the builder, in radians clockwise from north,
 * from the angle the builder's status carries: 256ths of a turn clockwise
 * from north, from the builder to the tank. */
float scene3dCompassBuilderBearing(float statusAngle);

/* Where a way along the ground, `bearing` radians clockwise from north, lies
 * on the screen of a camera looking `yaw` along the ground: radians
 * clockwise from straight up the screen, in -pi..pi. Straight ahead of the
 * camera is up the screen. */
float scene3dCompassScreenBearing(float bearing, float yaw);

/* The disc's height over its width for a camera `pitch` radians below the
 * horizon: SCENE3D_COMPASS_SQUASH_LEAST at the horizon, 1 straight down. */
float scene3dCompassSquash(float pitch);

/* How much of the disc's edge shows below it, as a share of its radius, for
 * a camera `pitch` radians below the horizon: SCENE3D_COMPASS_EDGE at the
 * horizon, none straight down. */
float scene3dCompassEdge(float pitch);

/* A point on the disc centred at (cx, cy) with radius `radius` across and
 * radius * squash down: `reach` of the way out from the middle towards
 * `screenBearing`. A reach of 1 is on the rim. */
void scene3dCompassPoint(float cx, float cy, float radius, float squash,
                         float screenBearing, float reach, float *x, float *y);

/* A point on the disc given in the disc's own terms, before it is squashed:
 * `along` of the radius towards `screenBearing` and `across` of the radius to
 * the right of that way, seen from above. Used for shapes lying on the disc,
 * such as the pointer. */
void scene3dCompassPlace(float cx, float cy, float radius, float squash,
                         float screenBearing, float along, float across,
                         float *x, float *y);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_COMPASS_H */
