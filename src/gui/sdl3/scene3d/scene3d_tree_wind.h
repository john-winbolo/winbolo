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
 *Filename:      scene3d_tree_wind.h
 *Purpose:
 *  How far the wind moves a tree's crown at a time, and how
 *  hard a gust blows. The vertex shader moves every tree
 *  vertex by this (treeWind in scene3d.vert.hlsl) times
 *  what the vertex carries: 1 at the top of the tallest
 *  built-in tree, less lower down, and 0 at the foot; and
 *  it sways grass, reeds and flowers in the same gusts
 *  (windGust). The two must stay the same; this copy is
 *  for the unit tests, which run it directly.
 *
 *  Plain C over the C library, with no GPU.
 *********************************************************/

#ifndef SCENE3D_TREE_WIND_H
#define SCENE3D_TREE_WIND_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* How far the wind moves the top of a tree's crown, in squares: the most
 * it leans downwind in a gust is about this, with its own sway to and fro
 * on top. TREE_SWAY in scene3d.vert.hlsl has the same. */
#define SCENE3D_TREE_SWAY 0.20f

/* The gusts come from a swell between -1 and 1 that runs across the map:
 * below SCENE3D_WIND_GUST_LOW it is calm and nothing moves, and at
 * SCENE3D_WIND_GUST_HIGH and above the gust blows its hardest. Set so that
 * a tree is moving about three tenths of the time. WIND_GUST_LOW and
 * WIND_GUST_HIGH in scene3d.vert.hlsl have the same. */
#define SCENE3D_WIND_GUST_LOW 0.28f
#define SCENE3D_WIND_GUST_HIGH 0.80f

/* How hard a gust blows at (footX, footZ) at time `t` (seconds, as the
 * vertex shader's uClock.x): 0 in the calm, rising to 1 as a gust passes. */
float scene3dWindGust(float t, float footX, float footZ);

/* How far the wind at time `t` moves the crown's top of a tree whose trunk
 * meets the ground at (footX, footZ), out[0] east and out[1] south, in
 * squares. `anchored` says the vertex knows where its tree's foot is
 * (SCENE3D_LEAF_ANCHOR); one that does not keeps the one time of its own
 * that every such vertex has. */
void scene3dTreeWind(float t, float footX, float footZ, bool anchored,
                     float out[2]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_TREE_WIND_H */
