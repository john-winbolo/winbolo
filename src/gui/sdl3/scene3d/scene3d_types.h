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
 *Name:          Scene3D Types
 *Filename:      scene3d_types.h
 *Purpose:
 *  The plain data the 3D view's two halves share: the mesh
 *  builders, which know the map and no GPU, and the drawer,
 *  which knows the GPU and no map. Nothing here includes SDL
 *  or a sim header, so both halves and the unit tests can
 *  include it.
 *
 *  World space
 *    X is east, Y is up, Z is south. One unit is one map
 *    square: square (mx, my) covers x in [mx, mx+1] and z in
 *    [my, my+1], and flat ground is y = 0. A wall is
 *    SCENE3D_WALL_HEIGHT tall. The system is right-handed and
 *    a triangle's front face is wound counter-clockwise seen
 *    from outside.
 *
 *  Matrices
 *    float[16], column-major, multiplying column vectors:
 *    clip = proj * view * model * position. Clip space is the
 *    SDL GPU one: x right, y up, depth 0 at the near plane and
 *    1 at the far plane.
 *
 *  Texture coordinates
 *    u right, v down, 0..1 across the whole atlas texture. A
 *    vertex that takes no texture uses SCENE3D_UV_NONE for
 *    both and is drawn in its colour alone.
 *
 *  Materials
 *    The length of a vertex's normal names the surface it
 *    belongs to, one of SCENE3D_MATERIAL_*. The builders
 *    make unit normals, which is the plain material, and
 *    scene3dMeshSetMaterial lengthens them. The drawer
 *    lights every material from the normal's direction and
 *    adds the material's pattern: ripples that move with the
 *    frame's time on water, a mottle on ground, brick
 *    courses on the upright faces of masonry, pools of
 *    water in swamp. A zero normal is drawn unlit.
 *********************************************************/

#ifndef SCENE3D_TYPES_H
#define SCENE3D_TYPES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCENE3D_WALL_HEIGHT 1.0f
#define SCENE3D_UV_NONE     (-1.0f)

#define SCENE3D_MATERIAL_UNLIT   0.0f
#define SCENE3D_MATERIAL_PLAIN   1.0f
#define SCENE3D_MATERIAL_WATER   2.0f
#define SCENE3D_MATERIAL_GROUND  3.0f
#define SCENE3D_MATERIAL_MASONRY 4.0f
#define SCENE3D_MATERIAL_SWAMP   5.0f

/* 36 bytes, no padding. rgba multiplies the texture sample, or is the whole
 * colour where the vertex takes no texture. */
typedef struct Scene3dVertex {
  float   pos[3];
  float   normal[3];
  float   uv[2];
  uint8_t rgba[4];
} Scene3dVertex;

/* A growable triangle list. The builders append; the drawer uploads. Owned by
 * whoever made it. */
typedef struct Scene3dMesh {
  Scene3dVertex *verts;
  uint32_t       vertCount;
  uint32_t       vertCap;
  uint32_t      *indices;
  uint32_t       indexCount;
  uint32_t       indexCap;
} Scene3dMesh;

/* Where one sprite sits in the atlas texture. */
typedef struct Scene3dUvRect {
  float u0, v0, u1, v1;
} Scene3dUvRect;

/* The atlas as the builders see it: one rect per tilenum index, filled by
 * whoever built the texture. A rect of all zeroes means the atlas has no such
 * tile and the builder falls back to a flat colour. */
typedef struct Scene3dAtlas {
  Scene3dUvRect tile[256];
} Scene3dAtlas;

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_TYPES_H */
