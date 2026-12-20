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
 *Name:          Scene3D Swamp Water
 *Filename:      scene3d_swamp.h
 *Purpose:
 *  Where a swamp square shows standing water, worked out on
 *  the CPU the way the ground's shader draws it, so that
 *  what the view adds on the water (a bubble coming up)
 *  stands on water and not on the mud beside it.
 *
 *  Three ways a swamp can be drawn, and so three answers:
 *
 *  - The built-in look: small dark puddles where a noise of
 *    the world position runs high, fading out over the
 *    squares beside the swamp.
 *  - The miniature look (a skin's Look=Miniature, the
 *    Miniature skin among them): wide pools by another such
 *    noise, fewer towards the swamp's edge, with the kinds
 *    of ground meeting along borders that wander.
 *  - A skin's own swamp image (3d/ground_swamp.png): the
 *    view's own pools are not drawn at all, and the water
 *    is where the skin's mask (3d/ground_swamp_water.png)
 *    says it is. With no mask nothing is known of the
 *    image's water, and none is found.
 *
 *  The numbers both sides use are in scene3d_swamp_pool.h.
 *  Everything here is a function of the world position and
 *  the kinds of ground round it: the same place gives the
 *  same answer on every machine.
 *********************************************************/

#ifndef SCENE3D_SWAMP_H
#define SCENE3D_SWAMP_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_ground.h"

/* How the swamp is drawn: the look, which surfaces of painted ground a skin
 * gives an image for, and the skin's mask of its swamp image's water. */
typedef struct Scene3dSwampLook {
  bool           miniature; /* the miniature look (SCENE3D_STYLE_MINIATURE) */
  uint32_t       images;    /* bit SCENE3D_SURFACE_* set for each surface
                               drawn with a skin's image */
  const uint8_t *water;     /* the mask, side by side, from the north-west
                               corner a row at a time: 0 ground, 255 water;
                               NULL for none */
  int            side;
  float          repeat;    /* squares one copy of the swamp image covers */
} Scene3dSwampLook;

/* The shader's noise (hash21 and valueNoise in scene3d.frag.hlsl): 0..1,
 * one lump to a unit. */
float scene3dSwampNoise(float x, float z);

/* The built-in look's puddle at a point, 0..1, before the swamp's own
 * fading over the squares beside it. */
float scene3dSwampPuddle(float x, float z);

/* The miniature look's pool at a point, 0..1, for a point `edge` of the way
 * to its swamp's edge (0 inside, 1 where it gives over) and a pixel the
 * given size in squares (0 for the finest). */
float scene3dSwampPool(float x, float z, float edge, float pixel);

/* How much of the point (x, z) on swamp square (mx, my) is standing water as
 * drawn, 0..1. kinds[dz + 1][dx + 1] is the kind of square (mx + dx,
 * my + dz). pixel is as for scene3dSwampPool; the built-in look and a skin's
 * mask do not depend on it. */
float scene3dSwampWaterAt(const Scene3dSwampLook *look,
                          const Scene3dGroundKind kinds[3][3], int mx, int my,
                          float x, float z, float pixel);

/* Whether (x, z) on swamp square (mx, my) is open water a bubble can come up
 * from: water through and through, at the point and all round it
 * SCENE3D_SWAMP_OPEN_REACH away, as the picture is drawn from close to and
 * from SCENE3D_SWAMP_OPEN_PIXEL squares to a pixel. */
#define SCENE3D_SWAMP_OPEN_REACH 0.08f /* the bubble's ring while it shows */
#define SCENE3D_SWAMP_OPEN_PIXEL 0.03f
#define SCENE3D_SWAMP_OPEN_WATER 0.85f /* water this much and over */
bool scene3dSwampOpenWater(const Scene3dSwampLook *look,
                           const Scene3dGroundKind kinds[3][3], int mx, int my,
                           float x, float z);

/* The same with a ring `reach` across from the point and water `water` and
 * over: scene3dSwampOpenWater is this at SCENE3D_SWAMP_OPEN_REACH and
 * SCENE3D_SWAMP_OPEN_WATER. */
bool scene3dSwampWaterRound(const Scene3dSwampLook *look,
                            const Scene3dGroundKind kinds[3][3], int mx,
                            int my, float x, float z, float reach,
                            float water);

/* Where on swamp square (mx, my) bubbles come up when none of a turn's own
 * tries is open water: the square looked over on a grid of
 * SCENE3D_SWAMP_SCAN points a side (SCENE3D_SWAMP_SCAN_FINE where that
 * finds no room) for the widest ring on the fullest water, and up to `most`
 * places that take it put in spots[] (x, z), spread over the square. Full
 * water (SCENE3D_SWAMP_OPEN_WATER) comes first, the ring going down from
 * SCENE3D_SWAMP_OPEN_REACH to SCENE3D_SWAMP_RING_LEAST; then, in the view's
 * own looks, the same on water drawn at SCENE3D_SWAMP_FAINT_WATER and over:
 * a puddle that fades out where the swamp gives over to other ground, still
 * plainly darker than the mud. A skin's mask is held to full water, as
 * docs/SKINS_3D.md tells its painter. Returns how many places, 0 on a square
 * that shows no water a ring that small fits on, and *reach the ring. The
 * same square and ground round it always give the same places. */
#define SCENE3D_SWAMP_SCAN        40 /* the grids' points come to a number
                                        with no factors but 2 and 5 */
#define SCENE3D_SWAMP_SCAN_FINE   64 /* and where that grid found no
                                        room, again on this one over the
                                        whole square */
#define SCENE3D_SWAMP_RING_LEAST  0.03f
#define SCENE3D_SWAMP_FAINT_WATER 0.5f
int scene3dSwampFindWater(const Scene3dSwampLook *look,
                          const Scene3dGroundKind kinds[3][3], int mx, int my,
                          float (*spots)[2], int most, float *reach);

#endif /* SCENE3D_SWAMP_H */
