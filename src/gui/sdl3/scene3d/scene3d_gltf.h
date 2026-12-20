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
 *  the file a skin replaces a built-in model with, and reads
 *  one back. Plain C with no GPU, so tools and the unit
 *  tests can use it.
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
 *                 facing, facing_glow (a facing part that
 *                 glows), canopy, tuft, paving, foam,
 *                 wing, wing_glow (a wing drawn glowing),
 *                 or material_<n> for a number with no name
 *      colour   = team          the team colour itself
 *               | team_light_<p>  the team colour moved p
 *                               hundredths of the way to
 *                               white
 *               | team_dark_<p>   the same towards black
 *                 where p is two digits of hundredths
 *                 ("06" is 0.06), or <p>_<d> with a
 *                 thousandths digit d ("06_5" is 0.065).
 *    A building piece (scene3d_pieces.h) may name a colour
 *    class (wall, stone, roof, glass, door, foot or ruin) in
 *    place of team, with the same shades; such a part is
 *    read in its shade of the team colour times its own
 *    vertex colour. A piece's part names may end in its own
 *    words too (_rim, _parapet, _smoke, _if_<choice>, _not_<choice>
 *    and _weather_<word>), which the reader takes off before
 *    it reads the rest.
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
 *    Parts with any alpha under 255 have alphaMode BLEND, as
 *    do textured parts whose image's alpha is blended, and
 *    textured parts whose image's alpha cuts them have MASK
 *    with that cut as alphaCutoff (Image alpha in
 *    scene3d_types.h); unlit parts name KHR_materials_unlit.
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
 *
 *  Reading
 *    The reader takes this writer's files and the same
 *    model opened in Blender, changed and exported again,
 *    which may have moved the parts under nodes with their
 *    own transforms, shared vertices between faces, written
 *    indices of 8, 16 or 32 bits, written COLOR_0 as floats
 *    or 8 or 16 bit numbers of three or four components or
 *    left it out, interleaved attributes in one buffer view,
 *    added ".001" to material names and dropped the extras
 *    and _TAG. A name is read lower-case after any trailing
 *    ".<digits>" is cut off; one it does not understand is
 *    plain in the vertex's own colour, as is a primitive
 *    with no material. Where _TAG is left out the reader
 *    works the tag out from the part and its shape (see
 *    scene3dGltfRead).
 *
 *  Texture
 *    A file may carry one image, which every textured part
 *    shares: a PNG or JPEG kept in the BIN chunk (an image
 *    with a bufferView), named by the baseColorTexture of
 *    each textured part's material. The image multiplies
 *    the vertex colour, so a part coloured by the team
 *    colour shows that colour where the image is white and
 *    darker shades of it where the image is grey. The image
 *    repeats: coordinates past 0..1 wrap round the whole of
 *    it. scene3dGltfWriteImage writes such a file and
 *    scene3dGltfReadImage reads one; scene3dGltfWrite and
 *    scene3dGltfRead leave the image out.
 *
 *  Maps
 *    Beside its image a file may carry a normal map and a
 *    finish map, each a PNG or JPEG kept in the BIN chunk as
 *    the image is and the same width and height, which every
 *    textured part shares as it shares the image and reads by
 *    the same texture coordinates. A material names them as
 *    glTF does: its normalTexture (red the normal's way along
 *    u, green its way up the image, which is towards smaller
 *    v, blue out of the face, each 0..255 for -1..1, times
 *    the normalTexture's scale along red and green) and its
 *    pbrMetallicRoughness's metallicRoughnessTexture (green
 *    how rough, blue how much is bare metal, each 0..255 for
 *    0..1, times the material's roughnessFactor and
 *    metallicFactor; red and alpha are not read). The drawer
 *    lights a model by them at its highest quality only.
 *    scene3dGltfWriteMaps writes such a file and
 *    scene3dGltfReadMaps reads one.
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
  /* A building piece's words for each vertex's part (scene3d_pieces.h): the
     part is named its material, "_" and words[vertWord[i]], in place of a
     shade, where vertWord[i] is 0 or more. NULL for none; the caller owns
     both, which scene3dGltfTeamFree leaves alone. */
  const int32_t     *vertWord;
  const char *const *words;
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

/* A model file's image: width * height * 4 bytes of R, G, B, A, top row
 * first, malloc'd and owned by whoever holds the struct; NULL with no
 * image. */
typedef struct Scene3dGltfImage {
  uint8_t *rgba;
  int      width, height;
} Scene3dGltfImage;

/* Frees the pixels and empties the struct. */
void scene3dGltfImageFree(Scene3dGltfImage *image);

/* scene3dGltfWrite with an image: image's pixels, written as a PNG in the
 * BIN chunk, are the base colour texture of every part whose vertices have
 * texture coordinates, which are written as they are. A part with none has
 * no texture. image NULL, or one with no pixels, writes what
 * scene3dGltfWrite writes. Fails where scene3dGltfWrite does and for an
 * image of no size or over SCENE3D_GLTF_IMAGE_SIDE_MAX. */
bool scene3dGltfWriteImage(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                           const Scene3dGltfTeam *team, const char *name,
                           const Scene3dGltfImage *image);

/* The same into a file. */
bool scene3dGltfWriteImageFile(const char *path, const Scene3dMesh *m,
                               const Scene3dGltfTeam *team, const char *name,
                               const Scene3dGltfImage *image);

/* A model file's normal map and finish map (Maps, above), each an image as
 * Scene3dGltfImage has it, with no pixels where the file has none. Read
 * back, the finish map holds the material's factors already: green is the
 * texture's green times roughnessFactor, blue its blue times metallicFactor,
 * each rounded, and both maps' alpha is 255. normalScale is the
 * normalTexture's scale, 1 where it names none. */
typedef struct Scene3dGltfMaps {
  Scene3dGltfImage normal;
  Scene3dGltfImage finish;
  float            normalScale;
} Scene3dGltfMaps;

/* Frees both maps' pixels and empties the struct, normalScale back to 1. */
void scene3dGltfMapsFree(Scene3dGltfMaps *maps);

/* scene3dGltfWriteImage with maps: each of maps' images that has pixels is
 * written as a PNG in the BIN chunk after the image, and every textured
 * part's material names it, the finish map with metallicFactor and
 * roughnessFactor 1 so that its pixels are the finish as they are, the
 * normal map with maps->normalScale as its scale where that is not 1. maps
 * NULL, or with no pixels in either, writes what scene3dGltfWriteImage
 * writes. Fails where that does, and for maps with no image to go with them
 * or not of the image's width and height. */
bool scene3dGltfWriteMaps(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                          const Scene3dGltfTeam *team, const char *name,
                          const Scene3dGltfImage *image,
                          const Scene3dGltfMaps *maps);

/* The same into a file. */
bool scene3dGltfWriteMapsFile(const char *path, const Scene3dMesh *m,
                              const Scene3dGltfTeam *team, const char *name,
                              const Scene3dGltfImage *image,
                              const Scene3dGltfMaps *maps);

/* m in the order its file holds it, as a reader gets it back: appended to
 * out. False on the cases scene3dGltfWrite fails on. */
bool scene3dGltfGroup(Scene3dMesh *out, const Scene3dMesh *m,
                      const Scene3dGltfTeam *team);

/* ---- the built-in models ---- */

/* Models scene3dModelBuild has no kind for, numbered on from its kinds: a
 * tree's far crown, that crown on a trunk, its top half (param the variant
 * for each), and a base's beam (param its step, 1 .. SCENE3D_BEAM_STEPS). */
#define SCENE3D_GLTF_TREE_FAR       ((int)SCENE3D_MODEL_COUNT + 0)
#define SCENE3D_GLTF_TREE_FAR_TRUNK ((int)SCENE3D_MODEL_COUNT + 1)
#define SCENE3D_GLTF_TREE_TOP       ((int)SCENE3D_MODEL_COUNT + 2)
#define SCENE3D_GLTF_BEAM           ((int)SCENE3D_MODEL_COUNT + 3)
/* A skin's building piece (scene3d_pieces.h), param the piece times
 * SCENE3D_PIECE_VARIANTS plus its variant: the piece in its team parts'
 * shades of white, and the same file read by scene3dGltfReadRims with its
 * team parts in black, which the ground builder reads the shades and the
 * rims from and never draws. Neither has a built-in model. */
#define SCENE3D_GLTF_PIECE          ((int)SCENE3D_MODEL_COUNT + 4)
#define SCENE3D_GLTF_PIECE_REF      ((int)SCENE3D_MODEL_COUNT + 5)

/* Appends model `what` (a Scene3dModelKind or SCENE3D_GLTF_*) to out, as
 * scene3dModelBuild does. False for a `what` that is neither. */
bool scene3dGltfModelBuild(Scene3dMesh *out, int what, int param,
                           const uint8_t colour[4]);

/* One model Scene3dExport writes: its file's name, what it is and whether
 * only --all writes it. */
typedef struct Scene3dGltfModel {
  char name[48];
  int  what;
  int  param;
  bool all;
} Scene3dGltfModel;

/* Room for every model there is. */
#define SCENE3D_GLTF_MODELS_MAX 256

/* Fills out with up to max of the models Scene3dExport writes, in the order
 * it writes them: the skin folder's first, then --all's. Returns how many
 * there are, which may be more than max. */
int scene3dGltfModels(Scene3dGltfModel *out, int max);

/* A Scene3dGltfBuilder whose ctx is a Scene3dGltfModel. */
bool scene3dGltfModelBuilder(Scene3dMesh *out, const uint8_t colour[4],
                             void *ctx);

/* ---- reading ---- */

/* What the reader takes at most. The built-in models need a 47 KB file, a
 * 9.5 KB JSON chunk, 1056 vertices, 506 triangles, 10 primitives, 10
 * materials, one node and no nesting (the tank on its boat), and the
 * Miniature skin's building pieces up to 80 materials, a part each for
 * every choice of its lot that changes it; each limit is many times the
 * built-in models' and far below a size that would slow the game. The file
 * has room for its three images at SCENE3D_GLTF_IMAGE_BYTES_MAX each (the
 * image, the normal map and the finish map) and a megabyte of everything
 * else. */
#define SCENE3D_GLTF_READ_FILE_MAX      (10u * 1024u * 1024u) /* bytes */
#define SCENE3D_GLTF_READ_JSON_MAX      (512u * 1024u)       /* bytes */
#define SCENE3D_GLTF_READ_VERTS_MAX     65536u /* in the mesh read */
#define SCENE3D_GLTF_READ_TRIS_MAX      65536u /* in the mesh read */
#define SCENE3D_GLTF_READ_PRIMS_MAX     256u   /* drawn, counting each node
                                                  that draws a mesh again */
#define SCENE3D_GLTF_READ_NODES_MAX     256u   /* in the file */
#define SCENE3D_GLTF_READ_DEPTH_MAX     16u    /* nodes under nodes */
#define SCENE3D_GLTF_READ_MATERIALS_MAX 256u   /* in the file */
/* Accessors, buffer views and meshes in the file, each. */
#define SCENE3D_GLTF_READ_ARRAYS_MAX    4096u
/* How far from the model's origin any vertex may be, in squares, once
 * placed by its nodes: the beam, the tallest built-in, reaches 5. */
#define SCENE3D_GLTF_READ_COORD_MAX     64.0f

/* Reads the .glb in data into out, which is emptied first, colouring the
 * team parts in team (NULL is mid grey, as scene3dModelBuild has it). True
 * with the mesh; false with out empty and *reason (when reason is not NULL)
 * a short sentence a caller can log, for a file it refuses or no memory.
 *
 * It takes a GLB of version 2 with one JSON chunk and one BIN chunk, the one
 * buffer being the BIN chunk, and draws every primitive under the default
 * scene's nodes (scene 0 where none is named, every root node where there
 * are no scenes), each placed by its node's matrix or translation, rotation
 * and scale and those of the nodes over it. Positions are moved by that;
 * normals are turned by it (by the inverse of its transpose, which for an
 * even scale is its own turn) and made unit length again; a transform that
 * mirrors the model winds its triangles the other way to keep them facing
 * out. Under no transform nothing is changed, so this writer's files read
 * back as scene3dGltfGroup has them. Triangles only, indexed by 8, 16 or 32
 * bit numbers or not indexed. POSITION and NORMAL are floats, and a NORMAL
 * whose length is not 0.5 to 2 is made unit length; COLOR_0 floats
 * or normalised 8 or 16 bit numbers, three or four of them, white with none;
 * TEXCOORD_0 floats or normalised 8 or 16 bit numbers, SCENE3D_UV_NONE with
 * none; _TAG floats. A primitive with no NORMAL takes the average of its
 * faces'. The material's baseColorFactor multiplies COLOR_0, and in a team
 * part the team colour's shade replaces its red, green and blue. A vertex
 * whose material carries nothing in tag[1] (Image alpha in scene3d_types.h)
 * has there 0, or SCENE3D_FACING_GLOW in a "facing_glow" part, whatever _TAG
 * says. Images,
 * textures, cameras, skins and morph targets are left alone. Refused: any
 * other container, a buffer with a uri, a sparse accessor or one with no
 * buffer view, any length, offset, stride, count or index that does not fit
 * the bytes there, a number that is not finite, a node reached twice (which
 * a cycle is), a transform that flattens the model, a vertex placed further
 * than SCENE3D_GLTF_READ_COORD_MAX from the origin, a scene that draws no
 * triangles, any other mode, an alphaMode glTF does not have or an
 * alphaCutoff that is not a number of 0 or more, a required extension other
 * than KHR_materials_unlit and KHR_texture_transform, and anything over the
 * limits above.
 *
 * With _TAG, each vertex's tag is the file's, and a vertex whose tag names a
 * material keeps NORMAL (or the zero normal in a "_no_normal" part). Without
 * it, a part whose material moves (SCENE3D_MATERIAL_TRACK and up, but
 * paving) or that is "_no_normal" names its material in the tag and carries
 * what the built-in models carry, worked out from the shape:
 *   track      how far round its loop the vertex is: the outline of that
 *              side's track (track_left, track_right, or by x for "track")
 *              seen from the side, from its lowest point at the front and
 *              back along the bottom, stretched to a whole number of links;
 *              a point inside the outline carries what its nearest
 *              neighbour on it does (as the inner edge of a track's band
 *              does), or with none the place on it straight out from the
 *              outline's middle
 *   flag       how far from the pole: along the flag's longer level axis,
 *              from the end that has the nearest other vertex at or above
 *              the flag's foot
 *   leaves,    the sway the trees have, from the height over the ground;
 *   leaves_far no trunk is added (a tree's model carries none; the forest
 *              adds one where it plants the tree)
 *   canopy     a forest crown's sway, from the height over the ground
 *   tuft       its height over a point 0.02 under the ground, shrinking to
 *              the model's origin
 *   gun        1
 *   bow_wave,  0.3, how broken the white water is
 *   foam
 *   wing       the material it is drawn as (below)
 *   others     0
 * A wing's vertex, with _TAG or without, carries SCENE3D_MATERIAL_GLOW in a
 * "wing_glow" part and SCENE3D_MATERIAL_PLAIN in any other.
 * Every other part names its material in its normal's length: the vertex's
 * normal is NORMAL times the material's number. */
bool scene3dGltfRead(Scene3dMesh *out, const uint8_t *data, size_t size,
                     const uint8_t team[4], const char **reason);

/* scene3dGltfReadImage with no image, in which every vertex's coordinates
 * and tag say what its part's name says of a building piece
 * (scene3d_pieces.h): u is 1 for a "_rim" part plus 2 for a "_parapet" one
 * plus 4 for a "_smoke" one;
 * v is its colour class (SCENE3D_PIECE_CLASS_*, SCENE3D_PIECE_CLASSES for a
 * part of no class) plus 32 times its weathering word
 * (SCENE3D_PIECE_WEATHER_*); and the tag is the choices it must and must not
 * stand on, or SCENE3D_TAG_NONE and 0 for none. A colour class's part is
 * read in its shade of team times its own colour, as scene3dGltfRead reads
 * it. The vertices are scene3dGltfReadImage's, in its order. For a building
 * piece, which is read this way to be measured and never drawn so. */
bool scene3dGltfReadRims(Scene3dMesh *out, const uint8_t *data, size_t size,
                         const uint8_t team[4], const char **reason);

/* The same from a file, refusing one over SCENE3D_GLTF_READ_FILE_MAX before
 * reading it. */
bool scene3dGltfReadFile(Scene3dMesh *out, const char *path,
                         const uint8_t team[4], const char **reason);

/* What the reader takes of an image at most: its PNG or JPEG bytes, and its
 * width and height in pixels. 1024 square is 4 MB once decoded and a little
 * over 5 MB on the GPU with its smaller copies. A tank, the largest model a
 * skin textures, is under a square long and covers a few hundred pixels at
 * the closest the camera comes, so a bigger image would add nothing that
 * shows; and the decoded image counts against the skin's cap
 * (SCENE3D_SKIN_BYTES_MAX), which at this size still holds several. The
 * width and height are read from the image's header and checked before
 * anything is decoded. */
#define SCENE3D_GLTF_IMAGE_BYTES_MAX (3u * 1024u * 1024u)
#define SCENE3D_GLTF_IMAGE_SIDE_MAX  1024
/* The most start-of-scan markers a JPEG may hold. The decoder goes over the
 * whole picture again for each scan, however little the scan holds, so a
 * small file of thousands of scans would take minutes to decode. An
 * ordinary JPEG has one scan and a progressive one about ten; this leaves
 * room for those, and for a thumbnail kept in the file's own headers. The
 * count is taken from the bytes before anything is decoded
 * (scene3dGltfJpegScans). */
#define SCENE3D_GLTF_JPEG_SCANS_MAX  32
/* The start-of-scan markers length bytes of a JPEG at p could hold: every
 * byte 0xDA that follows a byte 0xFF. The decoder takes a marker as a 0xFF,
 * any number of 0xFF fill bytes, then the marker's byte, wherever it finds
 * one, in the headers or among the coded data, and never goes back; so it
 * reads no more scans than this, whatever the file does to lead it astray.
 * Bytes inside a header's own data are counted too, which can only count
 * more. Reads nothing past p + length. */
uint32_t scene3dGltfJpegScans(const uint8_t *p, size_t length);
/* How far from 0 a texture coordinate may be once read, either way: far
 * enough for a track's to run many times round the image, and near enough
 * that a float still places it to a small part of a pixel. */
#define SCENE3D_GLTF_READ_UV_MAX     1024.0f

/* scene3dGltfRead with the file's texture, for a model drawn with it. The
 * mesh is what scene3dGltfRead gives, but for the texture coordinates:
 *   - a primitive whose material has a baseColorTexture keeps its
 *     TEXCOORD_0, placed by the texture's KHR_texture_transform (offset,
 *     rotation and scale, applied as glTF has them) where it has one, and
 *     moved by whole repeats of the image, which change nothing drawn, so
 *     that none is below 0 (the drawer takes a coordinate below 0 for none);
 *     coordinates of 0 or more are kept exactly;
 *   - every other primitive, and white water (bow_wave and foam, which are
 *     drawn as the built-in models draw them), has SCENE3D_UV_NONE;
 *   - a textured vertex whose material carries nothing in tag[1] has there
 *     what its material's alphaMode says its image's alpha does (Image alpha
 *     in scene3d_types.h): BLEND is SCENE3D_IMAGE_ALPHA_BLEND; MASK is
 *     SCENE3D_IMAGE_ALPHA_CUT plus the alphaCutoff over the vertex's alpha
 *     (no more than SCENE3D_IMAGE_ALPHA_CUT_MOST), and the vertex is made
 *     solid, so that a pixel is cut where the image's alpha times the
 *     vertex's is under the cutoff, as glTF has it; OPAQUE, or none, is 0.
 *     A vertex of a material that moves keeps what it carries and is drawn
 *     as OPAQUE.
 * Every textured primitive must name the same image, which must be kept in
 * the BIN chunk (an image with a bufferView), be a PNG or a JPEG (its
 * mimeType, where it has one, saying the same), be no more than
 * SCENE3D_GLTF_IMAGE_BYTES_MAX bytes and no more than
 * SCENE3D_GLTF_IMAGE_SIDE_MAX pixels each way by its header, and decode.
 * Refused besides what scene3dGltfRead refuses: an image with a uri, a
 * texture with no image or with one of another kind (as an extension names),
 * a texture that reads a set of coordinates other than TEXCOORD_0, two
 * different images, an image over those limits or that does not decode, and
 * a coordinate further than SCENE3D_GLTF_READ_UV_MAX from 0.
 *
 * image may be NULL, which reads and checks everything the same and decodes
 * nothing: the image's header is checked but not its pixels. Otherwise it is
 * emptied first, and on true holds the image's width and height (0 for a
 * file with no textured primitive) and, where pixels is true, the decoded
 * image, owned by the caller (scene3dGltfImageFree). */
bool scene3dGltfReadImage(Scene3dMesh *out, Scene3dGltfImage *image,
                          bool pixels, const uint8_t *data, size_t size,
                          const uint8_t team[4], const char **reason);

/* scene3dGltfReadImage with the file's maps (Maps, above). A material's
 * normalTexture and metallicRoughnessTexture are checked as its
 * baseColorTexture is, in every material, and the maps are those the
 * textured primitives' materials name: a map named only by a material with
 * no baseColorTexture is checked and not read, as such a part has no texture
 * coordinates to read it by. scene3dGltfReadImage reads and checks the same
 * and refuses the same files, and gives no maps. Refused besides what that
 * refuses, and checked as the image is: a map that is not there or not kept
 * in the file, one that reads a set of coordinates other than TEXCOORD_0 or
 * is laid by another KHR_texture_transform than its material's
 * baseColorTexture, a normalTexture whose scale is not a number, a
 * metallicFactor or roughnessFactor that is not a number in a material with
 * a metallicRoughnessTexture, two different normal maps or finish maps among
 * the textured primitives, or one map named with two different scales or
 * factors, a map over the image limits or that does not decode, and a map
 * not of the image's width and height.
 *
 * maps may be NULL, which is scene3dGltfReadImage. Otherwise it is emptied
 * first and on true holds each map's width and height (0 for none) and,
 * where pixels is true, its decoded pixels, owned by the caller
 * (scene3dGltfMapsFree). */
bool scene3dGltfReadMaps(Scene3dMesh *out, Scene3dGltfImage *image,
                         Scene3dGltfMaps *maps, bool pixels,
                         const uint8_t *data, size_t size,
                         const uint8_t team[4], const char **reason);

/* An image file's bytes on their own, a PNG or a JPEG, read as an image
 * kept in a model file is: no more than SCENE3D_GLTF_IMAGE_BYTES_MAX bytes
 * and SCENE3D_GLTF_IMAGE_SIDE_MAX pixels each way by its header, a PNG's
 * data inflating to no more than its header says, all checked before
 * anything is decoded. True with image (when not NULL) holding its width
 * and height and, where pixels is true, its decoded pixels, owned by the
 * caller; false with image emptied and *reason (when not NULL) saying why. */
bool scene3dGltfDecodeImage(const uint8_t *data, size_t size,
                            Scene3dGltfImage *image, bool pixels,
                            const char **reason);

/* How far a model's texture coordinates move for each square round each
 * track's loop, as the file lays them: advance[0] for the left track (x < 0,
 * the drawer's SCENE3D_ANIM_TRACK_LEFT), advance[1] the right, each u then v.
 * Worked out from the textured SCENE3D_MATERIAL_TRACK triangles that name
 * their material in their tag: in each, the change in the coordinates along
 * the way its tag[1] (how far round the loop) grows, per square of it; then
 * the area-weighted median of those, so a few triangles that join the
 * loop's end to its start do not count. A side with no such triangle is 0,
 * 0. Returns a bit for each side found: 1 left, 2 right. */
int scene3dGltfTrackAdvance(const Scene3dMesh *m, float advance[2][2]);

/* ---- whether a model stands in for a built-in ---- */

/* A mesh stands in for a built-in when it lies within the built-in's box
 * grown by SCENE3D_GLTF_SIZE_GROW of the box's size each way, and so goes
 * below the ground by no more than that where the built-in stands on it, and
 * is at least SCENE3D_GLTF_SIZE_LEAST of the built-in's size along each of
 * x, y and z. The box is grown by no less than SCENE3D_GLTF_SIZE_SLACK each
 * way, so that a built-in that is flat along an axis (a ripple) leaves a
 * stand-in some room. */
#define SCENE3D_GLTF_SIZE_GROW  0.25f
#define SCENE3D_GLTF_SIZE_LEAST 0.5f
#define SCENE3D_GLTF_SIZE_SLACK 0.02f /* squares */
/* A tree at least this wide both ways (in squares) spans its square, as
 * one tree to a square (TreePlanting Single) does, and may be as low as a
 * skin likes: it is held only to what is over it. */
#define SCENE3D_GLTF_TREE_FILLS 0.9f
/* The shell and each stage of the explosion are held to a looser rule, since
 * they are placed in the air and how big a burst looks is a matter of style:
 * the box of the built-in they stand in for (the explosion's own stage) grown
 * by SCENE3D_GLTF_SIZE_EFFECT_GROW of its size each way, which lets a burst
 * be up to twice the built-in's across, and at least
 * SCENE3D_GLTF_SIZE_EFFECT_LEAST of its size along each axis, so that a
 * shell or a burst is never lost to the eye. The bird (SCENE3D_MODEL_BIRD,
 * any param) is held to the same rule with two boxes: it lies within the box
 * the built-in fills over its whole wing beat (every beat, solid, and the
 * rest bird) grown so, and is at least that share of the rest bird's size,
 * whose level wings make it flat. The gull and the flying duck
 * (SCENE3D_BIRD_GULL_REST, SCENE3D_BIRD_DUCK_REST and their beats) are held
 * so against their own beats and rest, and the sitting duck
 * (SCENE3D_BIRD_SITTING), which does not beat, against its own box alone. */
#define SCENE3D_GLTF_SIZE_EFFECT_GROW  0.5f
#define SCENE3D_GLTF_SIZE_EFFECT_LEAST 0.25f

/* Whether m is the right size to stand in for model `what` (a
 * Scene3dModelKind or SCENE3D_GLTF_*) with param, built in code, by the rule
 * above for what it is. False, with
 * *reason (when not NULL) saying why, where it is not, where m is empty or
 * not finite, or where there is no such model. m is not changed. */
bool scene3dGltfSizeCheck(const Scene3dMesh *m, int what, int param,
                          const char **reason);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_GLTF_H */
