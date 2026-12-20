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
 *Name:          Scene3D Mesh
 *Filename:      scene3d_mesh.h
 *Purpose:
 *  Growing a Scene3dMesh and appending simple solids to it.
 *  Every helper reserves room for the whole of what it adds
 *  before writing any of it, so a false return (out of
 *  memory) leaves the mesh as it was.
 *
 *  Faces are flat shaded: each quad and triangle carries its
 *  own vertices and its own geometric normal. Colours are
 *  the surface colour; lighting from the normal is left to
 *  the drawer, or to scene3dMeshBakeLight for a drawer that
 *  has none.
 *
 *  Headings are radians clockwise from north seen from
 *  above: 0 faces -Z, a quarter turn faces +X.
 *********************************************************/

#ifndef SCENE3D_MESH_H
#define SCENE3D_MESH_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Box faces, named by the way each one looks. */
#define SCENE3D_FACE_WEST   0x01u /* -X */
#define SCENE3D_FACE_EAST   0x02u /* +X */
#define SCENE3D_FACE_DOWN   0x04u /* -Y */
#define SCENE3D_FACE_UP     0x08u /* +Y */
#define SCENE3D_FACE_NORTH  0x10u /* -Z */
#define SCENE3D_FACE_SOUTH  0x20u /* +Z */
#define SCENE3D_FACE_SIDES  0x33u
#define SCENE3D_FACE_ALL    0x3Fu

/* Which ends of a prism or frustum are closed. */
#define SCENE3D_CAP_START   0x01u /* the low end of the axis */
#define SCENE3D_CAP_END     0x02u /* the high end of the axis */
#define SCENE3D_CAP_BOTH    0x03u

#define SCENE3D_AXIS_X 0
#define SCENE3D_AXIS_Y 1
#define SCENE3D_AXIS_Z 2

/* The most corners a prism outline or a frustum ring may have. */
#define SCENE3D_MAX_RING 32

/* An empty mesh that owns no memory. */
void scene3dMeshInit(Scene3dMesh *m);

/* Releases the memory and leaves an empty mesh that can be used again. */
void scene3dMeshFree(Scene3dMesh *m);

/* Empties the mesh and keeps its memory for the next build. */
void scene3dMeshClear(Scene3dMesh *m);

/* Makes room for this many more vertices and indices than the mesh holds
 * now. */
bool scene3dMeshReserve(Scene3dMesh *m, uint32_t extraVerts,
                        uint32_t extraIndices);

/* One triangle, corners counter-clockwise seen from its front. uv is three
 * (u, v) pairs or NULL for an untextured face. */
bool scene3dMeshAddTri(Scene3dMesh *m, const float p0[3], const float p1[3],
                       const float p2[3], const float (*uv)[2],
                       const uint8_t rgba[4]);

/* One quad, corners counter-clockwise seen from its front. With a uv rect,
 * p0 takes (u0, v0), p1 (u0, v1), p2 (u1, v1) and p3 (u1, v0): for a ground
 * square that is north west, south west, south east, north east, and for a
 * wall top left, bottom left, bottom right, top right. NULL uv makes an
 * untextured face. */
bool scene3dMeshAddQuad(Scene3dMesh *m, const float p0[3], const float p1[3],
                        const float p2[3], const float p3[3],
                        const Scene3dUvRect *uv, const uint8_t rgba[4]);

/* Gives every vertex from firstVert to the end the material `material`, one
 * of SCENE3D_MATERIAL_*, by making its normal that long. Call it straight
 * after adding the faces it is for. A vertex with no normal is left unlit.
 * scene3dMeshAppend through a matrix makes normals unit length again, so what
 * it appends that way is plain; with no matrix it keeps them. */
void scene3dMeshSetMaterial(Scene3dMesh *m, uint32_t firstVert,
                            float material);

/* The chosen faces of an axis-aligned box, untextured. */
bool scene3dMeshAddBox(Scene3dMesh *m, const float lo[3], const float hi[3],
                       const uint8_t rgba[4], unsigned faces);

/* A convex outline pushed along one axis from a0 to a1 (a0 < a1). The
 * outline is n (u, v) pairs, counter-clockwise seen from the high end of
 * the axis, where (u, v) is (y, z) for the X axis, (z, x) for the Y axis
 * and (x, y) for the Z axis. */
bool scene3dMeshAddPrism(Scene3dMesh *m, const float (*outline)[2], int n,
                         int axis, float a0, float a1, const uint8_t rgba[4],
                         unsigned caps);

/* An upright ring of `sides` flat faces round (cx, cz), radius r0 at y0 and
 * r1 at y1 (y0 < y1). Either radius may be 0, which makes a cone. turn
 * turns the ring: at 0 the first corner is due east. */
bool scene3dMeshAddFrustum(Scene3dMesh *m, float cx, float cz, float y0,
                           float y1, float r0, float r1, int sides,
                           float turn, const uint8_t rgba[4], unsigned caps);

/* Appends src to dst through a column-major 4x4 matrix (NULL for none).
 * Normals go through its upper 3x3 and are made unit length again, which is
 * right for any turn, move and even scale. tint, when not NULL, multiplies
 * every colour. */
bool scene3dMeshAppend(Scene3dMesh *dst, const Scene3dMesh *src,
                       const float *mat, const uint8_t *tint);

/* Appends src turned to a heading, scaled evenly and moved to (x, y, z). */
bool scene3dMeshAppendAt(Scene3dMesh *dst, const Scene3dMesh *src, float x,
                         float y, float z, float heading, float scale,
                         const uint8_t *tint);

/* Multiplies every colour by ambient + (1 - ambient) * max(0, normal . to
 * the light). toLight need not be unit length. */
void scene3dMeshBakeLight(Scene3dMesh *m, const float toLight[3],
                          float ambient);

/* The box round every vertex. False, with nothing written, for an empty
 * mesh. */
bool scene3dMeshBounds(const Scene3dMesh *m, float lo[3], float hi[3]);

/* Keeps, of the triangles from firstIndex on, those whose middle (the mean
 * of its three corners) is higher than `cut` when `above` is set, and the
 * rest when it is not, with only the vertices from firstVert on that a kept
 * triangle uses, in their order. What comes before either first is left as
 * it is. Gives how many triangles were kept, 0 also where memory ran out,
 * which leaves the mesh as it was. */
uint32_t scene3dMeshKeepPart(Scene3dMesh *m, uint32_t firstVert,
                             uint32_t firstIndex, float cut, bool above);

/* Moves every vertex from firstVert on so that the box round them has its
 * middle at the origin, and gives the move in `moved` (NULL for none).
 * False, with nothing moved, where there are no such vertices. */
bool scene3dMeshCentreFrom(Scene3dMesh *m, uint32_t firstVert,
                           float moved[3]);

/* How many edges of the triangles from firstIndex on only one triangle has:
 * the edges round a hole, 0 for closed solids. Edges are told apart by
 * where their ends are, to SCENE3D_MESH_WELD, so faces with corners of
 * their own that meet still close. 0 also where memory ran out. */
#define SCENE3D_MESH_WELD (1.0f / 4096.0f)
uint32_t scene3dMeshOpenEdges(const Scene3dMesh *m, uint32_t firstIndex);

/* Fills each hole in the triangles from firstIndex on: every run of open
 * edges joined end to end (scene3dMeshOpenEdges) gets a fan of triangles
 * from the middle of its ends, in rgba, wound to face out as the faces
 * round it do. With `keep` set, the edges open in `keep` from keepFirst on
 * (as the mesh was before a cut, say) are left open, and only the holes
 * made since are filled. Gives how many triangles were added; false where
 * memory ran out, with the mesh as it was. */
bool scene3dMeshCloseHoles(Scene3dMesh *m, uint32_t firstIndex,
                           const Scene3dMesh *keep, uint32_t keepFirst,
                           const uint8_t rgba[4], uint32_t *added);

/* The volume the triangles enclose, positive when they are wound outward.
 * Only meaningful for a mesh made of closed solids. */
float scene3dMeshSignedVolume(const Scene3dMesh *m);

/* Writes the mesh as a Wavefront OBJ with positions, normals and vertex
 * colours (the "v x y z r g b" extension most viewers read). */
bool scene3dMeshWriteObj(const Scene3dMesh *m, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_MESH_H */
