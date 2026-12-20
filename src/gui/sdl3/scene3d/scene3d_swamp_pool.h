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
 *Name:          Scene3D Swamp Pools
 *Filename:      scene3d_swamp_pool.h
 *Purpose:
 *  The numbers that decide where a swamp shows standing
 *  water, read by both the ground's shader
 *  (shaders/scene3d.frag.hlsl, which draws the water) and
 *  scene3d_swamp.c (which works out on the CPU where it was
 *  drawn, so that a bubble comes up only from water). Plain
 *  numbers only: the file is read as HLSL as well as C.
 *
 *  Both looks lay their water where a sum of two smooth
 *  noises of the world position runs high, so the pools
 *  ignore the squares' edges:
 *
 *    lie = valueNoise(p * A_SCALE + A_SEED) * A_SHARE +
 *          valueNoise(p * B_SCALE + B_SEED) * B_SHARE
 *
 *  The built-in look's puddles are small and few; the
 *  miniature look's pools are wide, and fewer towards a
 *  swamp's edge. In the miniature look the kinds of ground
 *  also meet along borders that wander (ultraGroundLook),
 *  and those numbers are here as well, since where a swamp
 *  gives over to grass decides where its water can be.
 *********************************************************/

#ifndef SCENE3D_SWAMP_POOL_H
#define SCENE3D_SWAMP_POOL_H

/* The built-in look: a puddle where lie is above PUDDLE_FROM, all of it
 * above PUDDLE_TO; its darker rim from PUDDLE_RIM. */
#define SCENE3D_SWAMP_PUDDLE_A_SCALE 1.9
#define SCENE3D_SWAMP_PUDDLE_A_SEED  31.7
#define SCENE3D_SWAMP_PUDDLE_A_SHARE 0.7
#define SCENE3D_SWAMP_PUDDLE_B_SCALE 4.3
#define SCENE3D_SWAMP_PUDDLE_B_SHARE 0.3
#define SCENE3D_SWAMP_PUDDLE_FROM    0.735
#define SCENE3D_SWAMP_PUDDLE_TO      0.765
#define SCENE3D_SWAMP_PUDDLE_RIM     0.68

/* The miniature look (ultraSwamp): a pool where lie is above LEVEL, raised
 * by EDGE_RISE at the swamp's edge, all of it SOFT (plus PIXEL_SOFT times
 * the pixel's size) above that. */
#define SCENE3D_SWAMP_POOL_A_SCALE    1.7
#define SCENE3D_SWAMP_POOL_A_SEED     31.7
#define SCENE3D_SWAMP_POOL_A_SHARE    0.65
#define SCENE3D_SWAMP_POOL_B_SCALE    4.3
#define SCENE3D_SWAMP_POOL_B_SEED     2.0
#define SCENE3D_SWAMP_POOL_B_SHARE    0.35
#define SCENE3D_SWAMP_POOL_LEVEL      0.52
#define SCENE3D_SWAMP_POOL_EDGE_RISE  0.16
#define SCENE3D_SWAMP_POOL_SOFT       0.025
#define SCENE3D_SWAMP_POOL_PIXEL_SOFT 2.0

/* The miniature look's borders between kinds (ultraGroundLook). The point
 * the kinds are read at is moved by a broad noise (WARP_*) and a finer
 * layer (WARP_FINE_*), each centred on 0. */
#define SCENE3D_KINDS_WARP_SCALE       1.15
#define SCENE3D_KINDS_WARP_SEED_X      7.1
#define SCENE3D_KINDS_WARP_SEED_Z      23.9
#define SCENE3D_KINDS_WARP_AMOUNT      0.40
#define SCENE3D_KINDS_WARP_FINE_SCALE  3.3
#define SCENE3D_KINDS_WARP_FINE_SEED_X 3.3
#define SCENE3D_KINDS_WARP_FINE_SEED_Z 12.2
#define SCENE3D_KINDS_WARP_FINE_AMOUNT 0.16
/* Each kind stands higher or lower by one of two noises, na and nb, each a
 * smooth noise (SCALE, SEED, SHARE) and a finer layer (LAYER_SCALE,
 * LAYER_SEED, the rest of the share). */
#define SCENE3D_KINDS_NA_SCALE       2.7
#define SCENE3D_KINDS_NA_SEED        5.5
#define SCENE3D_KINDS_NA_SHARE       0.65
#define SCENE3D_KINDS_NA_LAYER_SCALE 7.3
#define SCENE3D_KINDS_NA_LAYER_SEED  1.1
#define SCENE3D_KINDS_NA_LAYER_SHARE 0.35
#define SCENE3D_KINDS_NB_SCALE       2.3
#define SCENE3D_KINDS_NB_SEED        17.9
#define SCENE3D_KINDS_NB_SHARE       0.65
#define SCENE3D_KINDS_NB_LAYER_SCALE 6.1
#define SCENE3D_KINDS_NB_LAYER_SEED  8.8
#define SCENE3D_KINDS_NB_LAYER_SHARE 0.35
/* How far each kind rises and falls by its noise: grass by na, swamp by nb,
 * rubble against na; burnt ground by both, forest against nb and lifted by
 * FOREST_LIFT, shore by nb. */
#define SCENE3D_KINDS_RISE_GRASS  0.35
#define SCENE3D_KINDS_RISE_SWAMP  0.45
#define SCENE3D_KINDS_RISE_RUBBLE 0.35
#define SCENE3D_KINDS_RISE_BURNT  0.30
#define SCENE3D_KINDS_RISE_FOREST 0.55
#define SCENE3D_KINDS_RISE_SHORE  0.30
#define SCENE3D_KINDS_FOREST_LIFT 0.05
/* The highest kind takes a point, blending with those within BAND (plus
 * BAND_PIXEL times the pixel's size) of it. A kind's own ground gives over
 * to its edge as its share falls from EDGE_TO to EDGE_FROM. */
#define SCENE3D_KINDS_BAND       0.10
#define SCENE3D_KINDS_BAND_PIXEL 1.5
#define SCENE3D_KINDS_EDGE_FROM  0.55
#define SCENE3D_KINDS_EDGE_TO    0.9

#endif /* SCENE3D_SWAMP_POOL_H */
