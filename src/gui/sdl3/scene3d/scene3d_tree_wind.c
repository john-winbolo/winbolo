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
 *Name:          Scene3D tree wind
 *Filename:      scene3d_tree_wind.c
 *Purpose:
 *  How far the wind moves a tree's crown at a time
 *  (scene3d_tree_wind.h).
 *********************************************************/

#include "scene3d_tree_wind.h"

#include <math.h>

/* windGust in scene3d.vert.hlsl, line for line. */
float scene3dWindGust(float t, float footX, float footZ) {
  float along = footX * 0.95f + footZ * 0.32f;
  float across = footX * 0.32f - footZ * 0.95f;
  float swell = 0.65f * sinf(t * 0.47f + along * 0.3f) +
                0.35f * sinf(t * 0.29f + along * 0.17f + across * 0.13f + 2.1f);
  float x = (swell - SCENE3D_WIND_GUST_LOW) /
            (SCENE3D_WIND_GUST_HIGH - SCENE3D_WIND_GUST_LOW);
  if (x < 0.0f) x = 0.0f;
  if (x > 1.0f) x = 1.0f;
  return x * x * (3.0f - 2.0f * x);
}

/* treeWind in scene3d.vert.hlsl, line for line. */
void scene3dTreeWind(float t, float footX, float footZ, bool anchored,
                     float out[2]) {
  const float windX = -0.95f, windZ = -0.32f;
  const float acrossX = 0.32f, acrossZ = -0.95f;
  float gust = scene3dWindGust(t, footX, footZ);
  float own = 0.0f;
  float to, side, down, sideways;
  if (anchored) {
    own = footX * 5.3f + footZ * 7.9f +
          2.0f * sinf(footX * 2.3f - footZ * 3.1f) +
          1.7f * sinf(footZ * 4.1f + footX * 1.3f);
  }
  to = 0.75f * sinf(t * 1.9f + own) + 0.25f * sinf(t * 3.1f + own * 1.7f);
  side = sinf(t * 1.47f + own * 1.3f + 1.3f);
  down = (0.10f + gust * (0.38f + 0.22f * to)) * SCENE3D_TREE_SWAY;
  sideways = 0.18f * side * gust * SCENE3D_TREE_SWAY;
  out[0] = windX * down + acrossX * sideways;
  out[1] = windZ * down + acrossZ * sideways;
}
