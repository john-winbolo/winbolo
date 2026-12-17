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
 *    u right, v down, 0..1 across the whole atlas texture,
 *    or for a model drawn with a skin file's image
 *    (scene3d_gltf.h), across that image, which repeats, so
 *    they may be any number of 0 or more. A vertex that
 *    takes no texture uses SCENE3D_UV_NONE for both and is
 *    drawn in its colour alone. Painted ground may use them
 *    for one thing more, below -1 where an image is meant:
 *    which of a skin's ground images it is drawn with (see
 *    Ground images). They carry nothing else.
 *
 *  Ground images
 *    A skin may give painted ground an image for each of its
 *    surfaces (Scene3dGroundSurface in scene3d_ground.h),
 *    which the drawer lays by world position. A vertex of
 *    ground that wears one says which in its texture
 *    coordinates, which no triangle of such ground needs for
 *    anything else, and every vertex of a triangle says the
 *    same. Two kinds:
 *      one surface  uv[0] is SCENE3D_GROUND_ONE_U(surface,
 *                   turned) and uv[1] SCENE3D_GROUND_ONE_V(top):
 *                   the surface, whether its image is turned a
 *                   quarter on level faces (a road running north
 *                   to south), and the height its top edge lies
 *                   at on upright faces
 *      blended      uv[0] SCENE3D_GROUND_BLEND_U(slots) and
 *                   uv[1] SCENE3D_GROUND_BLEND_V(slots): the
 *                   ground of the nine squares round the one the
 *                   triangle lies in, which the drawer blends
 *                   between the middles of the squares as the
 *                   colours blend. Square (x, z) is in slot
 *                   SCENE3D_GROUND_SLOT(x, z); each slot holds its
 *                   square's blending surface plus one, or 0 for
 *                   a square whose ground blends into nothing (a
 *                   wall, or one never seen).
 *    A vertex of anything else, and every vertex of a view
 *    whose skin gives no image, takes SCENE3D_UV_NONE.
 *
 *  Materials
 *    The length of a vertex's normal names the surface it
 *    belongs to, one of SCENE3D_MATERIAL_*. The builders
 *    make unit normals, which is the plain material, and
 *    scene3dMeshSetMaterial lengthens them. A vertex may
 *    instead name its material in its tag (see
 *    SCENE3D_TAG_NONE), which every material that moves
 *    does. The drawer
 *    lights every material from the normal's direction and
 *    adds the material's pattern: ripples that move with the
 *    frame's time on water, a mottle on ground, brick
 *    courses on the upright faces of masonry, pools of
 *    water in swamp, beds and cracks on rock. A glowing
 *    surface (fire, a muzzle flash, a shell's tracer) is
 *    not lit at all: it is drawn several times brighter
 *    than its colour, which a frame that is finished
 *    afterwards shows as a glow round it and any other
 *    frame cuts off at white. Ground is
 *    also tinted by how high it is and how steep, and
 *    carries faint contour lines. A zero normal is drawn
 *    unlit.
 *
 *  See-through
 *    A vertex's alpha under 255 makes its triangles
 *    see-through, as does an image whose alpha is blended
 *    (Image alpha, below): the drawer blends them over
 *    everything solid (scene3d_gpu.h). On water the alpha
 *    has a second meaning, how deep the water is at that
 *    vertex:
 *    SCENE3D_WATER_ALPHA(depth) for a depth in squares. The
 *    drawer makes shallow water pale and clear, deep water
 *    dark, and puts foam where the depth is near zero. Water
 *    with an alpha of 255 is drawn solid, as a tile sheet's
 *    water is.
 *
 *  Image alpha
 *    A vertex drawn with a skin file's image may say what the
 *    image's alpha does, in tag[1], where its material carries
 *    nothing else there: a vertex with no tag, or one whose
 *    tag names a material that does not move, or
 *    SCENE3D_MATERIAL_FACING (scene3dVertexImageAlpha, below,
 *    reads it). Every vertex of a triangle says the same.
 *      0         nothing more: the image multiplies the
 *                vertex's colour, alpha and all, as any
 *                texture does, so its alpha shows only where
 *                the vertex's alpha makes the triangle
 *                see-through and is lost on a solid one
 *      SCENE3D_IMAGE_ALPHA_BLEND
 *                the triangle is see-through as one whose
 *                vertex alpha is under 255 is, so the pixel's
 *                alpha is the image's times the vertex's
 *      SCENE3D_IMAGE_ALPHA_CUT + c
 *                a pixel whose image alpha is under c is not
 *                drawn, and the rest are drawn as with 0; c is
 *                0 to SCENE3D_IMAGE_ALPHA_CUT_MOST, past 1 for
 *                none drawn
 *    A SCENE3D_MATERIAL_FACING vertex adds SCENE3D_FACING_GLOW
 *    to that where it glows, as SCENE3D_MATERIAL_GLOW does.
 *    A vertex with no texture coordinates, and one of a
 *    material that moves, is drawn as with 0.
 *********************************************************/

#ifndef SCENE3D_TYPES_H
#define SCENE3D_TYPES_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_palette_names.h"
#include "scene3d_detail.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The miniature look's palette: every entry of scene3d_palette.h, by its
 * number in scene3d_palette_names.h, the built-in value or a skin's in its
 * place ([Scene3dPalette] in its skin.ini). A colour is three whole numbers
 * 0..255, a number as the skin wrote it; LightKey and LightFill take three
 * places among the numbers. The ground builder builds with it, and the
 * drawer hands its colours and numbers to the shaders. */
typedef struct Scene3dPalette {
  uint8_t colour[SCENE3D_PAL_COLOURS][3];
  double  number[SCENE3D_PAL_NUMBERS];
} Scene3dPalette;

/* The miniature look's named materials: built-in surface patterns in the
 * shader that a skin chooses between for each slot (WallMaterial and the
 * rest in its [Scene3d] section), colouring them through its palette. 0 is
 * each slot's built-in material, the first one named for it here:
 *   WALL       a building's faces: Brick (rendered where the builder says),
 *              Render, Plain; coloured by Brick, BrickDark, BrickBuff,
 *              BrickBurnt, Stone and Render
 *   ROOF       a pitched roof: Tiles, Plain; RoofTerracotta, RoofSlate,
 *              BrickDark
 *   FLAT_ROOF  a flat roof: Felt, Plain; Dust, RoofFelt, Concrete, Rubble
 *   STONE      dressed stone and the tops of walls: Stone, Plain;
 *              StoneLight, Concrete, Render
 *   ROAD       a road: Asphalt, Plain; Asphalt, Oil, LinePaint, Dust
 *   PAVING     a paved square: Slabs, Plain; Paving, PavingWarm,
 *              PavingCool
 *   DECK       a bridge's deck: Planks, Plain; Wood, WoodPale, Steel,
 *              Rust */
#define SCENE3D_MATSLOT_WALL      0
#define SCENE3D_MATSLOT_ROOF      1
#define SCENE3D_MATSLOT_FLAT_ROOF 2
#define SCENE3D_MATSLOT_STONE     3
#define SCENE3D_MATSLOT_ROAD      4
#define SCENE3D_MATSLOT_PAVING    5
#define SCENE3D_MATSLOT_DECK      6
#define SCENE3D_MATSLOTS          7

/* The built-in palette, scene3d_palette.h's, zeroed whole first so that two
 * palettes compare by their bytes; and the same as a constant. */
void scene3dPaletteBuiltIn(Scene3dPalette *out);
extern const Scene3dPalette kScene3dPaletteBuiltIn;

/* Whether a palette is the built-in one. NULL is. */
bool scene3dPaletteIsBuiltIn(const Scene3dPalette *p);

#define SCENE3D_WALL_HEIGHT 1.0f
#define SCENE3D_UV_NONE     (-1.0f)
/* A vertex's tag is two numbers: its material, and one more number carried
 * beside the material whose meaning depends on the material. A tag[0] of
 * SCENE3D_TAG_NONE names nothing, and the vertex's material is its normal's
 * length; tag[1] is then 0, or for a vertex with texture coordinates what
 * Image alpha says. Otherwise tag[0] is the material in place of the
 * normal's length, which is then free to be any direction at each corner of
 * a triangle: that is how rounded ground is lit smoothly, since normals of
 * one length that point different ways shorten between the corners and a
 * length could not name the material. tag[1] is the carried number, 0 or
 * more. A tag leaves the texture coordinates alone. */
#define SCENE3D_TAG_NONE    (-1.0f)
/* Whether vertex `v` names its material in its tag. */
#define SCENE3D_VERTEX_NAMED(v) ((v)->tag[0] >= 0.0f)

#define SCENE3D_MATERIAL_UNLIT   0.0f
#define SCENE3D_MATERIAL_PLAIN   1.0f
#define SCENE3D_MATERIAL_WATER   2.0f
#define SCENE3D_MATERIAL_GROUND  3.0f
#define SCENE3D_MATERIAL_MASONRY 4.0f
#define SCENE3D_MATERIAL_SWAMP   5.0f
#define SCENE3D_MATERIAL_ROCK    6.0f
#define SCENE3D_MATERIAL_GLOW    7.0f /* brighter than its own colour */
/* The materials below move, and are only ever named in a vertex's tag, with
 * one more number carried beside the material in tag[1]. A drawer that knows
 * none of them draws them as plain. */
#define SCENE3D_MATERIAL_TRACK   8.0f  /* a tank's track: links that run
                                          round it. Carries how far round the
                                          loop the vertex is, in squares */
#define SCENE3D_MATERIAL_LEAVES  9.0f  /* sways in the wind. Carries how far
                                          the vertex sways, 0 for none. Its
                                          tag[0] may also say where its tree's
                                          trunk is: see
                                          SCENE3D_LEAF_ANCHOR */
#define SCENE3D_MATERIAL_CLOTH   10.0f /* a flag. Carries how far the vertex
                                          is from the pole, in squares */
#define SCENE3D_MATERIAL_GUN     11.0f /* slides back when the gun fires.
                                          Carries 1 */
#define SCENE3D_MATERIAL_BOW_WAVE 12.0f /* white water that shows only while
                                           a boat is under way */
#define SCENE3D_MATERIAL_LEAVES_FAR 13.0f /* leaves that stand in for a
                                             mesh's SCENE3D_MATERIAL_LEAVES
                                             from far off and cast their
                                             shadow at any distance; a mesh
                                             with none has its leaves drawn
                                             at every distance. Carries what
                                             leaves carry */
#define SCENE3D_MATERIAL_FACING 14.0f /* a flat shape, drawn in its x and
                                         y, that the drawer turns to face
                                         the eye: a puff of smoke. Drawn as
                                         plain, or glowing where it carries
                                         SCENE3D_FACING_GLOW (Image alpha,
                                         above) */
#define SCENE3D_MATERIAL_CANOPY 15.0f /* the middle of a forest: the shade
                                         under its crowns and the crowns
                                         themselves. Sways as leaves do and
                                         is drawn at every distance.
                                         Carries what leaves carry */
#define SCENE3D_MATERIAL_TUFT 16.0f /* small things on the ground: tufts of
                                       grass, reeds, stones, flowers. Drawn
                                       only within a few squares of the eye,
                                       shrinking into the ground with
                                       distance, and not at all at low
                                       quality. Casts no shadow. Carries how
                                       far the vertex is above the point it
                                       shrinks to, with where that point is
                                       east and south of it beside the
                                       material as SCENE3D_LEAF_ANCHOR has
                                       it; a vertex with neither is not
                                       shrunk */
#define SCENE3D_MATERIAL_PAVING 17.0f /* a paved field of road: slabs with
                                         darker joints, patterned on faces
                                         that look up. Does not move, carries
                                         nothing, and may be named either
                                         way */
#define SCENE3D_MATERIAL_FOAM 18.0f /* white water lying on the surface: a
                                       boat's wake, rings spreading round a
                                       splash. Its alpha is how much of the
                                       place foam covers, which the drawer
                                       breaks into uneven patches that drift.
                                       Lit as a level surface and not moved.
                                       Carries how broken the foam is, 0 for
                                       an even wash to 1 for patches with
                                       clear water between */
#define SCENE3D_MATERIAL_WING 19.0f /* a bird's wing, as a skin's model file
                                       and the bird Scene3dExport writes have
                                       it. Never drawn: the skin raises a
                                       bird's wings for each beat and gives
                                       every wing the material it carries,
                                       SCENE3D_MATERIAL_PLAIN or _GLOW
                                       (scene3dSkinPoseBird) */
/* 20 and 21 are the drawer's own (SCENE3D_MATERIAL_SOFT in
 * scene3d_models.h); 22 is not used. */
#define SCENE3D_MATERIAL_SEAM 23.0f /* a seam drawn as a thin pipe along
                                       an edge, its vertices round the
                                       pipe's middle with their normals
                                       pointing out from it. Carries the
                                       pipe's radius. So that it never
                                       thins away far off, the drawer
                                       pushes each vertex out along its
                                       normal until the pipe is about a
                                       pixel across (SEAM_MIN_PIXELS in
                                       scene3d.vert.hlsl) */
/* Trees, SCENE3D_MATERIAL_LEAVES, _LEAVES_FAR and _CANOPY, are drawn
 * see-through where they stand in front of a tank or a builder
 * (scene3dEntitiesClearings), over its silhouette alone and solid round it,
 * and thinned round where it stands in the shadow map. Which of their
 * pixels may be is worked out from nothing but where each pixel is: a tree
 * needs nothing in its vertices for it. */
/* Added to what a SCENE3D_MATERIAL_LEAVES or _LEAVES_FAR vertex carries, this
 * marks a spare tree: one a frame at low quality leaves out. */
#define SCENE3D_CARRY_SPARE 2.0f
/* Added to what a SCENE3D_MATERIAL_CANOPY vertex carries, this keeps its
 * triangle out of the shadow map: the middle of a forest casts on nothing
 * but itself. */
#define SCENE3D_CARRY_NO_SHADOW 4.0f
/* Added to what a whole tree's SCENE3D_MATERIAL_LEAVES vertex carries, this
 * says its far crown has every part of it, only plainer: the drawer shrinks
 * it a little into that crown (to SCENE3D_LEAF_SETTLED of its size) as it
 * nears the distance where only the crown is drawn, and not to a point, so
 * the tree keeps its outline when the crown takes over. */
#define SCENE3D_CARRY_SETTLE 4.0f
#define SCENE3D_LEAF_SETTLED 0.9f /* as scene3d.vert.hlsl has it */
/* What a SCENE3D_MATERIAL_GROUND vertex of a river's bed or bank carries
 * where a skin gives the bed a pattern of dirt (RiverBedDark), less how
 * much of the place is the deep sea's, 0 to 1: the drawer lays the dirt
 * there (scene3d.frag.hlsl reads any tag[1] from -3.5 to -1.5), and darkens
 * the deep sea's share with depth (WaterAbsorption). Level ground like that
 * casts on nothing but itself. The water over it carries the same. */
#define SCENE3D_BED_DIRT -2.0f
/* What ground under the deep sea that carries nothing else carries where a
 * skin darkens it with depth (WaterAbsorption), less how much of it is the
 * deep sea's, more than 0 and up to 1; and the dots under the deep sea
 * (SeaDotsDeep) carry this less 1. Read by scene3d.frag.hlsl from any
 * tag[1] below -3.5. Level ground like that casts on nothing but itself. */
#define SCENE3D_BED_SEA -4.0f
/* What to add to the tag[0] of a SCENE3D_MATERIAL_LEAVES vertex (or, with the
 * same meaning, a SCENE3D_MATERIAL_TUFT one) that stands dx
 * squares east and dz south of its tree's trunk, each within 0.49: the
 * drawer shrinks a whole tree towards its trunk, into the crown that stands
 * in for it from far off, as it nears the distance where only that crown is
 * drawn, so no tree changes at once. Nothing added says nothing and the tree
 * is never shrunk. Each offset is kept in 128ths of a square, and the two
 * are whole numbers in a float that the drawer reads back as they are, with
 * no arithmetic that could round: tag[0] is the material plus
 * SCENE3D_LEAF_ANCHOR_STEP times a whole number under 16384, exact in a
 * float. SCENE3D_VERTEX_MATERIAL gives back the material of any tag[0] that
 * names one. */
#define SCENE3D_LEAF_ANCHOR_STEP 32.0f
#define SCENE3D_LEAF_ANCHOR_PART(d)                                  \
  ((d) <= -0.49f ? 1.0f : (d) >= 0.49f ? 127.0f                      \
                                       : (float)(int)((d) * 128.0f + 64.5f))
#define SCENE3D_LEAF_ANCHOR(dx, dz)                                  \
  (SCENE3D_LEAF_ANCHOR_STEP * (SCENE3D_LEAF_ANCHOR_PART(dx) * 128.0f + \
                               SCENE3D_LEAF_ANCHOR_PART(dz)))
#define SCENE3D_VERTEX_MATERIAL(v)                                   \
  ((v) - SCENE3D_LEAF_ANCHOR_STEP *                                  \
             (float)(int)((v) / SCENE3D_LEAF_ANCHOR_STEP))
/* A tank's turret: a vertex of any material that turns with it carries, in
 * place of a leaf anchor, SCENE3D_TURRET_MARK or more of
 * SCENE3D_LEAF_ANCHOR_STEP beside its material. The rest says the point the
 * turret turns about, x and z in the model's own space, each in
 * SCENE3D_TURRET_STEPS-ths of a square from half a square one way to just
 * under half the other; and, SCENE3D_TURRET_STEPS squared more, that the
 * vertex had its material in its normal's length, which it keeps. tag[0]
 * stays under 2^21. The drawer turns these vertices, and a model's
 * SCENE3D_MATERIAL_GUN ones with them, about the model's up axis through
 * that point (Scene3dGpuDraw.turret); they keep their own material's look.
 * scene3dVertexMarkTurret puts the mark on, scene3dVertexUnmarked gives the
 * vertex as it was without it, and SCENE3D_VERTEX_MATERIAL still gives the
 * material. */
#define SCENE3D_TURRET_MARK  16384.0f
#define SCENE3D_TURRET_STEPS 128.0f /* of the pivot, to a square */

/* What a vertex's tag[1] says of its image's alpha (Image alpha, above). */
#define SCENE3D_IMAGE_ALPHA_BLEND    1.0f
#define SCENE3D_IMAGE_ALPHA_CUT      2.0f
#define SCENE3D_IMAGE_ALPHA_CUT_MOST 1.25f
#define SCENE3D_FACING_GLOW          4.0f

/* The alpha, 0..254, that tells the drawer water is `depth` squares deep:
 * depths from -SCENE3D_WATER_DEPTH_BIAS (a bed that far above the surface)
 * to SCENE3D_WATER_DEPTH_SPAN - SCENE3D_WATER_DEPTH_BIAS. */
#define SCENE3D_WATER_DEPTH_BIAS 0.10f
#define SCENE3D_WATER_DEPTH_SPAN 0.70f
#define SCENE3D_WATER_ALPHA(depth)                                         \
  ((uint8_t)(((depth) + SCENE3D_WATER_DEPTH_BIAS) <= 0.0f                  \
                 ? 0                                                       \
                 : ((depth) + SCENE3D_WATER_DEPTH_BIAS) >=                 \
                           SCENE3D_WATER_DEPTH_SPAN                        \
                       ? 254                                               \
                       : (int)(((depth) + SCENE3D_WATER_DEPTH_BIAS) /      \
                               SCENE3D_WATER_DEPTH_SPAN * 254.0f + 0.5f)))

/* Painted ground's texture coordinates for a skin's images (Ground images,
 * above). Every value but a top is a whole number in a float, exact, and
 * the drawer takes all of them from one corner of each triangle as they are,
 * not blended between its corners. A level face turned a
 * quarter adds SCENE3D_GROUND_TURNED to its surface; an upright face's top
 * edge may lie as low as -SCENE3D_GROUND_TOP_BIAS. A slot holds
 * SCENE3D_GROUND_SLOT_BITS bits: slots 0 to 4 go in uv[0], 5 to 8 in uv[1]. */
#define SCENE3D_GROUND_TURNED    32.0f
#define SCENE3D_GROUND_TOP_BIAS  64.0f
#define SCENE3D_GROUND_SLOT_BITS 3
#define SCENE3D_GROUND_ONE_U(surface, turned) \
  (-2.0f - ((float)(surface) + ((turned) ? SCENE3D_GROUND_TURNED : 0.0f)))
#define SCENE3D_GROUND_ONE_V(top) (-2.0f - SCENE3D_GROUND_TOP_BIAS - (top))
#define SCENE3D_GROUND_BLEND_U(slots) (-2.0f - (float)((slots) & 0x7FFFu))
#define SCENE3D_GROUND_BLEND_V(slots) ((float)(((slots) >> 15) & 0xFFFu))
/* Which slot square (x, z) is in, for any square within one of the
 * triangle's: the nine squares round one fall in nine different slots. */
#define SCENE3D_GROUND_SLOT(x, z) \
  ((((x) % 3 + 3) % 3) * 3 + (((z) % 3 + 3) % 3))
/* Whether a vertex says it wears a ground image, and of which kind. */
#define SCENE3D_GROUND_MARKED(v) ((v)->uv[0] <= -1.5f)
#define SCENE3D_GROUND_IS_ONE(v) \
  (SCENE3D_GROUND_MARKED(v) && (v)->uv[1] <= -1.5f)

/* 44 bytes, no padding. rgba multiplies the texture sample, or is the whole
 * colour where the vertex takes no texture. tag is the material and what it
 * carries (SCENE3D_TAG_NONE). */
typedef struct Scene3dVertex {
  float   pos[3];
  float   normal[3];
  float   uv[2];
  float   tag[2];
  uint8_t rgba[4];
} Scene3dVertex;

/* Fails to compile where the vertex is not the 44 bytes above, as it would be
 * with padding in it. */
typedef char scene3dVertexIs44Bytes[sizeof(Scene3dVertex) == 44 ? 1 : -1];

/* Whether v's tag[1] says what its image's alpha does (Image alpha,
 * above): v has texture coordinates and its material carries
 * nothing else there. */
bool scene3dVertexHasImageAlpha(const Scene3dVertex *v);

/* What v's tag[1] says of its image's alpha: 0, SCENE3D_IMAGE_ALPHA_BLEND, or
 * SCENE3D_IMAGE_ALPHA_CUT plus the cut, without any SCENE3D_FACING_GLOW; 0 for
 * a vertex for which it says nothing. */
float scene3dVertexImageAlpha(const Scene3dVertex *v);

/* Whether a triangle with v at a corner is see-through: v's alpha is under
 * 255, or its image's alpha is blended. */
bool scene3dVertexSeeThrough(const Scene3dVertex *v);

/* Marks v as a turret's that turns about (pivotX, pivotZ) (SCENE3D_TURRET_MARK),
 * the pivot held to the nearest 128th of a square and to within half a
 * square of the origin. Its normal is left as it is; any leaf anchor it
 * carried is taken off. A vertex already marked is marked afresh. */
void scene3dVertexMarkTurret(Scene3dVertex *v, float pivotX, float pivotZ);

/* Whether v turns with a turret, and if so the point it turns about, in
 * *pivotX and *pivotZ where they are not NULL. */
bool scene3dVertexTurretOf(const Scene3dVertex *v, float *pivotX,
                           float *pivotZ);

/* v as it was before scene3dVertexMarkTurret, into *out (which may be v): v
 * itself where it has no mark. */
void scene3dVertexUnmarked(const Scene3dVertex *v, Scene3dVertex *out);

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

/* What the drawer asks the entity builder (scene3d_entities.c) by itself,
 * so that marks on the ground and the quality level need nothing from
 * whoever joins the two.
 *
 * scene3dEntitiesClearings is described below. scene3dEntitiesMarks is the
 * track and scorch marks as one mesh in world
 * space, every triangle see-through, to be blended over the ground before
 * anything else see-through; NULL when there are none. *revision changes
 * whenever the mesh does. scene3dEntitiesTakeBuilt is true once after each
 * scene3dEntitiesBuild: a frame drawn with no build before it (a blacked-out
 * picture) shows no marks. scene3dEntitiesSetDetail takes the values the
 * frame is drawn with (scene3d_detail.h): its effects, pillbox smoke,
 * ambient life, swell, lighting, tank motion and camera shake decide what
 * the builder makes. scene3dEntitiesSetQuality takes a SCENE3D_QUALITY_* of
 * scene3d_gpu.h and sets that level's values: at low there is no exhaust,
 * no smoke from a damaged tank or pillbox and no camera shake; at ultra
 * explosions, gunfire, fire and smoke are fuller (see "full effects" in
 * scene3d_entities.c). scene3dEntitiesSetStyle takes a SCENE3D_STYLE_* of scene3d_gpu.h:
 * in the miniature look a forest's trees fall as the miniature look's own
 * trees. */
#define SCENE3D_CLEARINGS_MAX 16
/* Where the last build had a tank or a builder standing, so the drawer can
 * thin the trees round it and whatever the lists name is never hidden by a
 * forest. Only what the lists name and the build placed is here, so the
 * trees never give away anything the player could not otherwise see. For
 * each: x, the height of its middle, z, and how far out from it the trees
 * are thinned all the way: round it in the shadow map, past that thickening
 * again over a short way (the drawer's own), and in the picture along the
 * line from it to the eye, where only the trees in front of its silhouette
 * are see-through. Returns how many were written, at most `max`.
 *
 * There are never more than SCENE3D_CLEARINGS_MAX, the size of the fragment
 * shader's uFadeAt. The player's own tank and builder come first and always
 * have theirs; then the other tanks and then the other builders, in the
 * order the lists give them, until there is no more room. One left out has
 * no trees cut away and no wall seen through for it. */
#define SCENE3D_CLEARING_TANK    0.75f /* how far out round a tank */
#define SCENE3D_CLEARING_BUILDER 0.30f /* and round a builder */
#define SCENE3D_CLEARING_TANK_MIDDLE    0.25f /* how high a tank's middle is */
#define SCENE3D_CLEARING_BUILDER_MIDDLE 0.10f /* and a builder's */
int scene3dEntitiesClearings(float (*clear)[4], int max);
const struct Scene3dMesh *scene3dEntitiesMarks(uint32_t *revision);
/* The white water boats and wading tanks leave behind them, as one mesh in
 * world space made again at every build, every triangle see-through and
 * facing up, lying on the water's surface: to be blended over the water and
 * under anything else see-through. NULL when there is none. The drawer draws
 * it whenever it draws the marks. */
const struct Scene3dMesh *scene3dEntitiesWakes(void);
bool scene3dEntitiesTakeBuilt(void);
void scene3dEntitiesSetQuality(uint32_t quality);
void scene3dEntitiesSetDetail(const Scene3dDetail *detail);
void scene3dEntitiesSetStyle(uint32_t style);

/* The same for a state a view owns (scene3d_entities.h); NULL is the
 * process's own, which the functions above work on. */
typedef struct Scene3dEntityState Scene3dEntityState;
int scene3dEntitiesClearingsIn(const Scene3dEntityState *state,
                               float (*clear)[4], int max);
/* Which of those clearings is the player's own tank's, -1 for none: the
 * drawer tinges the trees between it and the eye over it. */
int scene3dEntitiesSelfClearingIn(const Scene3dEntityState *state);
/* The squares in sight that have just become forest, whose trees the drawer
 * grows up out of the ground: for each, the square's x and y, how far its
 * trees have grown, 0..1, and the height of the ground at its middle.
 * Returns how many were written, at most `max`. */
#define SCENE3D_GROWING_MAX 8
int scene3dEntitiesGrowingIn(const Scene3dEntityState *state,
                             float (*grow)[4], int max);
/* The craters in sight that are filling with water at ultra quality, whose
 * water the drawer plays coming in (scene3d_flood.h): SCENE3D_FLOOD_ROWS (4)
 * rows for each, flood[4 * i] to flood[4 * i + 3]. The first: the square's
 * x and y, the sides that were water when it turned (SCENE3D_FLOOD_* bits)
 * plus 256 times which of its neighbours were crater or water, and the
 * height of the ground at its middle; then twelve numbers, the rows read
 * one after another: the times from now at which the water reaches its
 * nine points (scene3dFloodTimes, below 0 for reached that long ago), how
 * fast its front runs, how long from now until its body stops playing, and
 * how long ago it turned. Returns how many squares were written, at most
 * `max`; none below ultra quality. */
int scene3dEntitiesFloodingIn(const Scene3dEntityState *state,
                              float (*flood)[4], int max);
/* The same squares laid out for the shaders (scene3dFloodMapFill in
 * scene3d_flood.h) over a window whose north west corner it puts in *x and
 * *y, and the entity builder's clock the times are on in *clock. The texels
 * (SCENE3D_FLOOD_MAP_SIDE squared of them, texel may be NULL) are written
 * only when *revision, *x or *y is not what it was, and *revision is then
 * brought up to date: the caller keeps them between calls. Returns how many
 * squares are playing; nothing is written for none, nor below ultra
 * quality. */
int scene3dEntitiesFloodMapIn(const Scene3dEntityState *state,
                              float (*texel)[4], int *x, int *y,
                              float *clock, uint32_t *revision);
const struct Scene3dMesh *scene3dEntitiesMarksIn(
    const Scene3dEntityState *state, uint32_t *revision);
/* The most vertices and indices the marks' mesh can have, worked out each
 * time it is made (scene3dMarksMeshMost in scene3d_entities.h): by the
 * effects the state builds with, or a higher level's while marks made at it
 * are still there. The drawer makes the mesh's buffers that size, again only
 * when it changes. 0 for both before the mesh is first made. */
void scene3dEntitiesMarksMostIn(const Scene3dEntityState *state,
                                uint32_t *verts, uint32_t *indices);
const struct Scene3dMesh *scene3dEntitiesWakesIn(
    const Scene3dEntityState *state);
bool scene3dEntitiesTakeBuiltIn(Scene3dEntityState *state);
void scene3dEntitiesSetQualityIn(Scene3dEntityState *state, uint32_t quality);
void scene3dEntitiesSetDetailIn(Scene3dEntityState *state,
                                const Scene3dDetail *detail);
void scene3dEntitiesSetStyleIn(Scene3dEntityState *state, uint32_t style);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_TYPES_H */
