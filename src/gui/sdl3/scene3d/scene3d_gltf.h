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
 *Name:          Scene3D glTF
 *Filename:      scene3d_gltf.h
 *Purpose:
 *  Writes a Scene3dMesh as a glTF 2.0 binary file (.glb),
 *  the file a skin replaces a built-in model with. Plain C
 *  with no GPU, so tools and the unit tests can use it.
 *
 *  Space
 *    The model's own: one unit is one map square, y is up,
 *    the model stands on y = 0 and faces north, which is -Z
 *    (east is +X). That is glTF's own right-handed y-up
 *    space with its "metre" read as a map square, and a
 *    triangle's front face is wound counter-clockwise in
 *    both. Nothing is turned or scaled on the way out.
 *
 *  Parts
 *    The mesh is cut into one glTF primitive per part, and
 *    each part has a glTF material whose name says what the
 *    part is: the vertex's material, and where its colour
 *    comes from the team colour, which shade of it.
 *
 *      name     = <material>[_<colour>]
 *      material = plain (left out when a colour follows),
 *                 unlit, water, ground, masonry, swamp,
 *                 rock, glow, track_left, track_right,
 *                 leaves, flag, gun, bow_wave, leaves_far,
 *                 facing, canopy, tuft, paving, foam, or
 *                 material_<n> for a number with no name
 *      colour   = team          the team colour itself
 *               | team_light_<p>  the team colour moved p
 *                               hundredths of the way to
 *                               white
 *               | team_dark_<p>   the same towards black
 *                 where p is two digits of hundredths
 *                 ("06" is 0.06), or <p>_<d> with a
 *                 thousandths digit d ("06_5" is 0.065).
 *    So "team" is the tank's hull, "team_light_34" its track
 *    guards, "flag_team" a base's flag and "track_left" the
 *    tank's left track (-X, the drawer's
 *    SCENE3D_ANIM_TRACK_LEFT). A part with a tagged material
 *    and no normal has "_no_normal" added. The material's
 *    extras hold the same as numbers: "material_id"
 *    (SCENE3D_MATERIAL_*), "colour" ("vertex" or the colour
 *    name above), and for a team colour "team" (the colour
 *    the file was written with, r g b), "mix_to" (r g b, the
 *    colour the shade moves towards) and "amount" (0..1);
 *    scene3dGltfShadeApply is the sum. Colours are applied
 *    to red, green and blue only: alpha is the vertex's own.
 *    Parts with any alpha under 255 have alphaMode BLEND, and
 *    unlit parts name KHR_materials_unlit.
 *
 *  Attributes, every one exact
 *    POSITION    float x y z, with min and max.
 *    NORMAL      float, unit length. For a vertex whose
 *                material is in its normal's length (no
 *                tag), the vertex's normal is NORMAL times
 *                the part's material_id, component by
 *                component in float: 0 for unlit, which
 *                makes it the zero normal (NORMAL is then the
 *                triangle's own direction, for a viewer). A
 *                tagged vertex's normal is NORMAL as it is,
 *                or zero in a "_no_normal" part.
 *    COLOR_0     unsigned bytes r g b a, normalised: the
 *                vertex colour as built.
 *    TEXCOORD_0  float u v, only in a part whose vertices
 *                have texture coordinates. With none, both
 *                are SCENE3D_UV_NONE.
 *    _TAG        float tag[0] tag[1], only in a part where a
 *                vertex's tag is anything but
 *                SCENE3D_TAG_NONE, 0. With none, it is that.
 *
 *  Order
 *    A part's vertices are the mesh's in their own order,
 *    and its triangles likewise; the parts come in the
 *    order of each one's first vertex. Read back, the mesh
 *    is scene3dGltfGroup's: the same vertices and triangles
 *    grouped by part, vertex for vertex, except that an
 *    unlit vertex's zero normal may come back with the other
 *    sign of zero, which compares equal as a float.
 *********************************************************/

#ifndef SCENE3D_GLTF_H
#define SCENE3D_GLTF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scene3d_models.h"
#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bytes the writer fills, owned by the caller. */
typedef struct Scene3dGltfBuffer {
  uint8_t *data;
  size_t   size;
  size_t   cap;
} Scene3dGltfBuffer;

void scene3dGltfBufferInit(Scene3dGltfBuffer *b);
void scene3dGltfBufferFree(Scene3dGltfBuffer *b);

/* A shade of the team colour: the colour itself, or the colour moved
 * `amount` of the way to white or to black, rounded as the model builders
 * round it. thousandths is amount in thousandths, which names it. */
#define SCENE3D_GLTF_SHADE_SAME  0
#define SCENE3D_GLTF_SHADE_LIGHT 1
#define SCENE3D_GLTF_SHADE_DARK  2
typedef struct Scene3dGltfShade {
  int   kind;
  int   thousandths;
  float amount;
} Scene3dGltfShade;

/* Gives out's red, green and blue the shade of team; out's alpha is left as
 * it is. */
void scene3dGltfShadeApply(const Scene3dGltfShade *shade,
                           const uint8_t team[4], uint8_t out[4]);

/* Which of a mesh's vertices take their colour from the team colour, and in
 * which shade: vertShade[i] is an index into shade, or -1 for a vertex whose
 * colour is its own. colour is the team colour the mesh was built with. */
#define SCENE3D_GLTF_SHADES_MAX 16
typedef struct Scene3dGltfTeam {
  uint8_t          colour[4];
  int              shadeCount;
  Scene3dGltfShade shade[SCENE3D_GLTF_SHADES_MAX];
  int8_t          *vertShade;
  uint32_t         vertCount;
} Scene3dGltfTeam;

void scene3dGltfTeamFree(Scene3dGltfTeam *team);

/* The team colour models are written in where no other is asked for: the 3D
 * view's colour for an enemy. */
extern const uint8_t kScene3dGltfTeamColour[4];

/* Builds a model into an empty mesh. colour is the team or owner colour. */
typedef bool (*Scene3dGltfBuilder)(Scene3dMesh *out, const uint8_t colour[4],
                                   void *ctx);

/* Builds a model in `colour` into out, which is emptied first, and finds
 * which vertices take their colour from it: the model is built again in
 * several other colours, and a vertex whose colour changes with them must be
 * one shade of the team colour (scene3dGltfShadeApply) for every one, or this
 * fails. It fails too if anything but those colours changes, or the model
 * does not build. A model that reads no colour has no shades. */
bool scene3dGltfFindTeam(Scene3dGltfTeam *team, Scene3dMesh *out,
                         Scene3dGltfBuilder build, void *ctx,
                         const uint8_t colour[4]);

/* The same for scene3dModelBuild's kind and param. */
bool scene3dGltfFindTeamOfModel(Scene3dGltfTeam *team, Scene3dMesh *out,
                                Scene3dModelKind kind, int param,
                                const uint8_t colour[4]);

/* Writes m as a .glb into out, replacing what out held. team may be NULL,
 * which writes no team parts; otherwise it is for this mesh (its vertCount
 * is m's). name names the glTF mesh and its node. False, with out empty, for
 * an empty mesh, a triangle whose corners are in different parts, a number
 * that is not finite, a normal whose length names a material other than
 * unlit or plain and that no float times that material gives exactly (the
 * models have none), or no memory. */
bool scene3dGltfWrite(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team, const char *name);

/* The same into a file. */
bool scene3dGltfWriteFile(const char *path, const Scene3dMesh *m,
                          const Scene3dGltfTeam *team, const char *name);

/* m in the order its file holds it, as a reader gets it back: appended to
 * out. False on the cases scene3dGltfWrite fails on. */
bool scene3dGltfGroup(Scene3dMesh *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_GLTF_H */
