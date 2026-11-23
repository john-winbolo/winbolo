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
 *Filename:      scene3d_compass.c
 *Purpose:
 *  The builder indicator's disc over the 3D view. See
 *  scene3d_compass.h.
 *********************************************************/

#include "scene3d_compass.h"

#include <math.h>

#define COMPASS_PI     3.14159265358979f
#define COMPASS_TWO_PI 6.28318530717959f

float scene3dCompassWrap(float angle) {
  if (!isfinite(angle)) {
    return 0.0f;
  }
  angle = fmodf(angle, COMPASS_TWO_PI);
  if (angle > COMPASS_PI) {
    angle -= COMPASS_TWO_PI;
  } else if (angle < -COMPASS_PI) {
    angle += COMPASS_TWO_PI;
  }
  return angle;
}

float scene3dCompassBuilderBearing(float statusAngle) {
  /* The status angle points from the builder back to the tank: half a turn
     round is the way out to him. */
  return scene3dCompassWrap((statusAngle / 256.0f) * COMPASS_TWO_PI +
                            COMPASS_PI);
}

float scene3dCompassScreenBearing(float bearing, float yaw) {
  return scene3dCompassWrap(bearing - yaw);
}

/* The sine of a pitch held to the horizon .. straight down. */
static float compassPitchSine(float pitch) {
  float s;
  if (!isfinite(pitch)) {
    return 1.0f;
  }
  s = sinf(pitch);
  if (s < 0.0f) s = 0.0f;
  if (s > 1.0f) s = 1.0f;
  return s;
}

float scene3dCompassSquash(float pitch) {
  float s = compassPitchSine(pitch);
  return SCENE3D_COMPASS_SQUASH_LEAST + (1.0f - SCENE3D_COMPASS_SQUASH_LEAST) * s;
}

float scene3dCompassEdge(float pitch) {
  float s = compassPitchSine(pitch);
  return SCENE3D_COMPASS_EDGE * sqrtf(1.0f - s * s);
}

void scene3dCompassPlace(float cx, float cy, float radius, float squash,
                         float screenBearing, float along, float across,
                         float *x, float *y) {
  /* The way the bearing points, seen from above, and the way to its right. */
  float ux = sinf(screenBearing), uy = -cosf(screenBearing);
  float vx = -uy, vy = ux;
  float px = (ux * along + vx * across) * radius;
  float py = (uy * along + vy * across) * radius;
  *x = cx + px;
  *y = cy + py * squash;
}

void scene3dCompassPoint(float cx, float cy, float radius, float squash,
                         float screenBearing, float reach, float *x, float *y) {
  scene3dCompassPlace(cx, cy, radius, squash, screenBearing, reach, 0.0f, x, y);
}
