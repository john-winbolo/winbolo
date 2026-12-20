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
 *Name:          Scene3D Skin
 *Filename:      scene3d_skin.h
 *Purpose:
 *  The models a skin's files replace. Given a kind, a param
 *  and a colour, it gives the skin's model where the skin
 *  has a file for it that reads and is the right size, and
 *  the built-in model where it has not. Plain C with no GPU
 *  and no knowledge of where a skin's files are kept: a
 *  provider the caller gives hands it a file's bytes by
 *  name.
 *
 *  Files
 *    3d/<name>.glb, where <name> is the model's in
 *    scene3dGltfModels' skin set (the files Scene3dExport
 *    writes to <dir>/3d/): tank, tank_boat, boat, the
 *    builder's poses, builder_chute, builder_lander,
 *    pill_00 .. pill_15, base, mine, wreck, shell,
 *    explosion_0 .. explosion_7 (see Shell and
 *    explosion), bird (see Bird), gull, duck
 *    and duck_sitting (see Gulls and ducks), and the
 *    trees: tree_0 .. tree_9 and tree_0_far .. tree_9_far
 *    (see Trees). The pieces of buildings and of ground
 *    cover are build_<name> and cover_<name>
 *    (scene3dSkinPieces). Every other model is always the
 *    built-in one.
 *
 *  Fallback, model by model
 *    A file the provider does not have, one the reader
 *    refuses (scene3dGltfRead) and one that is not the size
 *    of the built-in it replaces (scene3dGltfSizeCheck) each
 *    leave that model built-in (the trees and the stages of
 *    the explosion go together: see Trees and Shell and
 *    explosion). A pillbox is the skin's only
 *    where it has pill_00; a damage stage with no usable file
 *    of its own is the nearest lower stage that has one. A
 *    leaning tank is tank.glb leant as the built-in is
 *    (scene3dModelTankLeaning); the size is checked on the
 *    level model. A tank on a boat with no tank_boat.glb is
 *    boat.glb with tank.glb standing on its deck
 *    (scene3dSkinSetBoatDeck) and the built-in's white water,
 *    where the skin has both.
 *
 *  Textures
 *    Every file of the skin set may carry an image
 *    (scene3dGltfReadImage), which scene3dSkinBuildImage
 *    hands over with the mesh: the models the view draws one
 *    by one (a tank, level and leaning, the tank on a boat,
 *    the builder's poses, the builder under its parachute,
 *    the wreck, the shell and the explosion's stages) and
 *    those the ground builds into its chunks (a pillbox's
 *    stages, a base, an empty boat and a mine, through
 *    scene3dSkinBuildModel). The image belongs to the file:
 *    decoded once, it serves the model in every colour. Files
 *    whose images are the very same, pixel for pixel, share
 *    one id, so that their models are drawn with one texture:
 *    an explosion's eight stages painted from one sheet cost
 *    one texture, not eight. What the image's alpha does is
 *    each part's alphaMode (scene3dGltfReadImage). A file's
 *    normal map and finish map (Maps in scene3d_gltf.h) come
 *    with its image and belong to it, decoded and kept with it
 *    and counted in it: files share an id only where their
 *    images and maps are all the very same.
 *    A tank on a boat put together from tank.glb and boat.glb
 *    takes tank.glb's, and its boat is drawn in its vertex
 *    colours: where boat.glb has an image the provider is
 *    told so once (Scene3dSkinProvider.unused). A file whose
 *    image does not read is refused, as any other file that
 *    does not read. scene3dSkinBuild gives no image and every
 *    model with no texture coordinates.
 *
 *  Shell and explosion
 *    shell.glb stands alone: a shell in flight, its glow and
 *    its trail of smoke all in one model, which replaces the
 *    whole of the built-in's. The explosion is a family of
 *    eight stages, explosion_0 (the first flash) to
 *    explosion_7 (the last of the smoke), each shown for one
 *    of the game's frames. explosion_0 must be there for the
 *    skin to give any stage; a stage with no file is the
 *    nearest lower stage that has one; and any stage's file
 *    that is refused leaves every stage built-in, the file
 *    named to the provider with the reason, so an explosion
 *    never changes its style part way through. Every stage's
 *    file is read the first time any stage is wanted, up to
 *    the first that is refused, and with no explosion_0 no
 *    other stage is asked for. Each
 *    file is held to the looser size rule of
 *    scene3dGltfSizeCheck against the built-in stage it is
 *    for.
 *
 *  Bird
 *    bird.glb is one model, as Scene3dExport writes the
 *    built-in (scene3dModelBird's SCENE3D_BIRD_REST): flying
 *    north, centred on the origin, its wings level. Its
 *    parts named wing or wing_glow (SCENE3D_MATERIAL_WING)
 *    are its wings, which the skin raises for each of the
 *    bird's params as the built-in's beat
 *    (scene3dSkinPoseBird); every bird param is the one file
 *    posed, read once in each colour and kept. A file with
 *    no wings is drawn as it is, faded as the built-in
 *    fades, and remarked on once. It is held to the looser
 *    size rule of scene3dGltfSizeCheck. A wing on any other
 *    model is drawn where it is, as plain or glow. bird.glb
 *    is the forest's bird alone.
 *
 *  Gulls and ducks
 *    gull.glb and duck.glb are the gull and the flying duck,
 *    each one model as bird.glb is (SCENE3D_BIRD_GULL_REST,
 *    SCENE3D_BIRD_DUCK_REST), posed for the gull's and the
 *    duck's params as bird.glb is for the bird's, and held to
 *    the size rule against the built-in gull or duck.
 *    duck_sitting.glb is the duck on the water
 *    (SCENE3D_BIRD_SITTING), y = 0 its waterline, drawn as it
 *    is: it does not beat, and a wing on it is drawn where it
 *    is. The two duck files go together: with one missing or
 *    refused the skin has no ducks, and the provider is told
 *    of the other why it is not drawn. Which of them the view
 *    draws is scene3dSkinWaterBirds': a skin that holds
 *    anything in 3d/ (Scene3dSkinProvider.holds3d) or gives
 *    the view a look of its own has only the gulls and ducks
 *    of its files, and none it does not give; with no skin,
 *    or a skin of 2D art alone, the built-in ones are drawn.
 *
 *  Trees
 *    The ground plants a forest's trees in four forms for
 *    each variant (scene3dModelTree and the three crowns of
 *    scene3d_models.h), and the view draws a tree as it falls
 *    in the whole form. A skin gives each of up to
 *    SCENE3D_TREE_SLOTS variants on its own, as two files:
 *    tree_<n>.glb (n 0 to 9), the whole tree, and
 *    tree_<n>_far.glb, its far crown, which stands in for it
 *    from far off and casts its shadow. A skin with only
 *    four trees names them tree_0 to tree_3, and tree_2 is
 *    variant 2 however many a skin gives. A forest picks
 *    among the built-in four, or among as many as the
 *    highest variant the skin
 *    gives (scene3dSkinTreeSlots); each variant it does not
 *    give, or whose whole tree is refused, is built in: the
 *    plain look's round tree, or the miniature look's fir
 *    where the look has firs (scene3dGroundFirTree). A far
 *    crown that is missing or refused is the whole tree
 *    where that has no more triangles than a far crown may,
 *    and the built-in far crown of its variant otherwise; a
 *    far crown with no whole tree beside it is refused.
 *    The game makes the other two forms from the far crown
 *    (scene3dSkinTreeForms). Parts named for a tree's colour
 *    class (leafdark, leaf, leaflight, wood, woodpale, in
 *    place of team: leaves_leafdark_light_10) take the
 *    palette's colour of that name (scene3dSkinSetPalette)
 *    in the shade the name gives, times the part's own
 *    colour. As the forest plants a tree in
 *    every form, each file is changed as it is read: every
 *    vertex of the whole tree becomes a leaf
 *    (SCENE3D_MATERIAL_LEAVES) and every vertex of the far
 *    crown a far leaf (SCENE3D_MATERIAL_LEAVES_FAR), whatever
 *    its part was named; a vertex that already sways keeps
 *    its sway and any other sways as the built-in trees do,
 *    by its height; any place a trunk is said to be is taken
 *    off (the forest says it where it plants the tree); and
 *    every vertex, and every pixel of the file's image, is
 *    made solid, so that no forest is ever see-through. A
 *    whole tree with parts named leaves_far, a far crown with
 *    parts named leaves, and a file with see-through vertices
 *    or a see-through image are each remarked on once
 *    (Scene3dSkinProvider.remark). The forms are drawn with
 *    the whole tree's image; the far crown and the forms made
 *    from it take it too where tree_<n>_far.glb carries the
 *    very same image, and are otherwise drawn in their vertex
 *    colours, which the provider is told once. Each file must
 *    pass the size check against the bigger of the built-in
 *    round tree and fir of its own variant, have no more than
 *    SCENE3D_SKIN_TREE_TRIS_MAX or
 *    SCENE3D_SKIN_TREE_CROWN_TRIS_MAX triangles, and cover,
 *    seen from straight above, at least
 *    SCENE3D_SKIN_TREE_COVER_LEAST of what the built-in round
 *    tree or fir of its variant covers, whichever is less
 *    (scene3dSkinTreeCover). A refused file is
 *    named to the provider with the reason.
 *
 *  Memory
 *    A file's bytes are kept once read, so the same model in
 *    another colour reads them again without the provider,
 *    and its decoded image likewise. The model a file gives
 *    in each colour is kept too, up to SCENE3D_SKIN_MESHES_MAX
 *    of them, so a chunk that places the same pillbox again
 *    copies it and does not read the file again. All three
 *    count against one cap, and the models are the first to
 *    go when it is reached. A file that is missing or
 *    refused is remembered so it is not asked for or read
 *    again. scene3dSkinDrop forgets all of it, for a skin
 *    change. The trees, in the forms the forest plants, are
 *    made once and kept apart from the cap until a drop: at
 *    the triangle limits below, about 1.2 MB for all ten.
 *
 *  Ground images
 *    3d/ground_<name>.png, or .jpg where there is no .png,
 *    for each surface of painted ground
 *    (scene3dGroundSurfaceName in scene3d_ground.h): images
 *    the drawer lays over the ground by world position.
 *    scene3dSkinGround reads every one the provider has,
 *    each time it is called, and keeps none of them: the
 *    caller hands them to the GPU and lets them go. Each
 *    must read as an image in a model file does
 *    (scene3dGltfDecodeImage), be square, and be a power of
 *    two from SCENE3D_SKIN_GROUND_SIDE_LEAST to
 *    SCENE3D_GLTF_IMAGE_SIDE_MAX pixels across; one that is
 *    not is refused, with why, and its surface keeps the
 *    built-in look. They are drawn at one size, the
 *    largest of them but no more than
 *    SCENE3D_SKIN_GROUND_SIDE_MAX, halved again until all of
 *    them together fit SCENE3D_SKIN_GROUND_BYTES_MAX; an
 *    image of another size is scaled to it, which the
 *    provider is told as a remark. Their see-through
 *    pixels are drawn solid.
 *
 *  Sky images
 *    3d/sky_north.png and 3d/sky_south.png: images drawn in
 *    place of the built-in sun due north and moon due south,
 *    their alpha kept. scene3dSkinSkyImage reads one each
 *    time it is called and keeps nothing; each is checked as
 *    a ground image is, refused with why, and halved to
 *    SCENE3D_SKIN_SKY_SIDE_MAX, which the provider is told.
 *********************************************************/

#ifndef SCENE3D_SKIN_H
#define SCENE3D_SKIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scene3d_ground.h"
#include "scene3d_models.h"
#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The folder in a skin its model files are in, with its slash. */
#define SCENE3D_SKIN_FOLDER "3d/"

/* The most bytes of files, decoded images and models read kept at once, unless
 * scene3dSkinSetByteCap says otherwise. The built-in models' files come to
 * under a megabyte; an image of SCENE3D_GLTF_IMAGE_SIDE_MAX square is 4 MB,
 * and 12 MB with its normal map and finish map. A skin with both maps on
 * every model comes to about 45 MB with its images decoded, and its models
 * read from them a few MB more: this leaves room for one well over twice
 * that, so that nothing is let go of and read again in the middle of a game.
 * It is still room for four files at the reader's limit. */
#define SCENE3D_SKIN_BYTES_MAX (128u * 1024u * 1024u)

/* The most models kept as files gave them, one for each file and colour. A
 * chunk's pillboxes, bases, boats and mines are a few dozen at most: the
 * pillbox's stages in the colours of friend and enemy and a team or two. A
 * built-in sized model is 10 to 30 KB. */
#define SCENE3D_SKIN_MESHES_MAX 64

/* Hands over the bytes of the file `name` (such as "3d/tank.glb"): true with
 * *data a malloc'd block of *size bytes, which the skin frees with free(); false
 * where there is no such file. */
typedef bool (*Scene3dSkinFetchFn)(void *ctx, const char *name, uint8_t **data,
                                   size_t *size);

/* Told once for each file, the first time its model is used (reason NULL) or
 * the first time it is refused (reason the reader's or the size check's
 * sentence). name is the file's, or two names joined by " on " for a tank on
 * a boat put together from tank.glb and boat.glb. */
typedef void (*Scene3dSkinNoteFn)(void *ctx, const char *name,
                                  const char *reason);

typedef struct Scene3dSkinProvider {
  Scene3dSkinFetchFn fetch;  /* NULL is no skin */
  Scene3dSkinNoteFn  note;   /* may be NULL */
  Scene3dSkinNoteFn  unused; /* may be NULL: told once for a file that is
                                used somewhere its texture is not drawn,
                                with why */
  void              *ctx;
  Scene3dSkinNoteFn  remark; /* may be NULL: told once for each way a file
                                that is used was changed as it was read,
                                with what was changed (see Trees and Ground
                                images) */
  Scene3dSkinNoteFn  image;  /* may be NULL: told of each ground image file
                                each time the images are read
                                (scene3dSkinGround), used (reason NULL) or
                                refused with why */
  void (*drop)(void *ctx);   /* may be NULL: ctx is the skin's, and this is
                                called once with it when the skin is done
                                with it (another provider is set, or the skin
                                is destroyed) */
  bool               holds3d; /* the skin has files of its own in its 3d/
                                 folder: its gulls and ducks are then its
                                 files' or none (see Gulls and ducks) */
} Scene3dSkinProvider;

/* The most triangles a skin's whole tree (tree_<n>.glb) may have. A forest
 * plants thousands of trees: the plain look's round trees have 23 to 38
 * triangles and the miniature look's firs and broadleaves 158 to 241, which
 * the miniature look draws in every forest; this lets a skin's trees be as
 * fine as those, which are drawn only near the eye. */
#define SCENE3D_SKIN_TREE_TRIS_MAX 256u
/* The most a far crown (tree_<n>_far.glb) may have: far fewer, since the
 * crowns are drawn at every distance, cast every tree's shadow and make the
 * middle of every forest. The round trees' crowns have 10, and the
 * miniature look's 54 to 98, since each keeps every tier or ball of leaves,
 * the trunk and a broadleaf's limbs so that its whole tree settles into it
 * with its outline kept (SCENE3D_CARRY_SETTLE). */
#define SCENE3D_SKIN_TREE_CROWN_TRIS_MAX 128u
/* The most triangles a whole tree may have to stand as its own far crown,
 * where its tree_<n>_far.glb is missing or refused. */
#define SCENE3D_SKIN_TREE_CROWN_FROM_WHOLE 64u
/* How much of what the built-in tree of the same variant covers, seen from
 * straight above, a skin's whole tree and its far crown must each cover, so
 * that a forest still hides a tank in it from a camera overhead. A round
 * crown as wide as the built-in's covers about all of it; one cut into
 * fronds or crossed boards, much less. */
#define SCENE3D_SKIN_TREE_COVER_LEAST 0.80f
/* How much of the far crown's cover the top half the game makes from it
 * (scene3dSkinTreeForms) must keep; where it keeps less, the middle of a
 * forest is made of the whole crown instead. */
#define SCENE3D_SKIN_TREE_TOP_COVER 0.90f

/* Where a model came from. */
typedef enum Scene3dSkinFrom {
  SCENE3D_SKIN_FAILED = 0, /* nothing was built: no such model, or no memory */
  SCENE3D_SKIN_BUILT_IN,
  SCENE3D_SKIN_SKIN
} Scene3dSkinFrom;

typedef struct Scene3dSkin Scene3dSkin;

/* A skin with no provider, which gives the built-in models. NULL with no
 * memory. */
Scene3dSkin *scene3dSkinCreate(void);
void scene3dSkinDestroy(Scene3dSkin *s);

/* Takes the provider (copied), or none for NULL or a NULL fetch, and drops
 * everything held. The provider before it, and one given with a NULL fetch,
 * have their ctx dropped where they say how (Scene3dSkinProvider.drop). */
void scene3dSkinSetProvider(Scene3dSkin *s, const Scene3dSkinProvider *p);
bool scene3dSkinHasProvider(const Scene3dSkin *s);

/* How high over boat.glb's waterline tank.glb stands where a tank on a boat
 * is put together from the two (Fallback, model by model above): the skin's
 * BoatDeckHeight (Scene3dFixedPoints.boatDeck), SCENE3D_BOAT_DECK_HEIGHT
 * until told. A new height has the two put together and size checked again
 * the next time the model is built; a caller that keeps built models builds
 * its tanks on boats again. */
void scene3dSkinSetBoatDeck(Scene3dSkin *s, float deck);
float scene3dSkinBoatDeck(const Scene3dSkin *s);

/* Half the height of the top half of the skin's wreck, built-in or its
 * file's, as it is drawn, the fuller one with `full`: how high its middle
 * lies over the ground (Scene3dFixedPoints.topRest). 0 where it cannot be
 * built. */
float scene3dSkinTopRest(Scene3dSkin *s, bool full);

/* Forgets every file's bytes and what was found of it, so each is asked for
 * again: the provider's files have changed. */
void scene3dSkinDrop(Scene3dSkin *s);

/* How many bytes of files and decoded images are kept now, and the most that
 * may be kept of those and the models read together. A cap lower than what
 * is kept lets go of models and then files until it holds. */
size_t scene3dSkinBytesHeld(const Scene3dSkin *s);
void scene3dSkinSetByteCap(Scene3dSkin *s, size_t cap);

/* The files the skin may give, from 0, for reading them ahead: 0 with no
 * provider. WarmFile reads file `index` and its image now, as its first use
 * would, and keeps them for that use; a file the skin lacks is found
 * missing, and one past three quarters of the cap is left to its first use.
 * Warmed is true once the last file has been through WarmFile since the
 * last drop, and always with no provider. */
int scene3dSkinFileCount(const Scene3dSkin *s);
void scene3dSkinWarmFile(Scene3dSkin *s, int index);
bool scene3dSkinWarmed(const Scene3dSkin *s);

/* How many models read from files are kept now, *bytes (when not NULL) what
 * they take, and *reads (when not NULL) how many times a file has been read
 * into a model since the skin was made: a model built from one that was
 * kept does not count. */
int scene3dSkinMeshesHeld(const Scene3dSkin *s, size_t *bytes,
                          unsigned *reads);

/* Appends model kind with param in colour (NULL is mid grey, as
 * scene3dModelBuild has it) to out, from the skin where it can and built in
 * where it cannot, and says which. s may be NULL, which is built in. Besides
 * a Scene3dModelKind, kind may be one of scene3d_gltf.h's
 * SCENE3D_GLTF_TREE_FAR, _FAR_TRUNK and _TOP, the forms of a tree a forest
 * plants (param the variant, as for SCENE3D_MODEL_TREE). */
Scene3dSkinFrom scene3dSkinBuild(Scene3dSkin *s, Scene3dMesh *out,
                                 Scene3dModelKind kind, int param,
                                 const uint8_t colour[4]);

/* A model's image, as scene3dSkinBuildImage hands it over: width * height *
 * 4 bytes of R, G, B, A, top row first, owned by the skin and good until the
 * next call that takes s. id names the image: the same for every colour of
 * the model, for every model from that file and for any other file whose
 * image is the very same, pixel for pixel; never the same for another image
 * or after a drop; and 0 with no image (rgba NULL). */
typedef struct Scene3dSkinImage {
  const uint8_t *rgba;
  int            width, height;
  unsigned       id;
  /* The file's normal map and finish map, each width * height * 4 bytes as
   * scene3dGltfReadMaps gives them, or NULL for none; normalScale is the
   * normal map's scale. Owned and kept as rgba is. */
  const uint8_t *normal;
  const uint8_t *finish;
  float          normalScale;
} Scene3dSkinImage;

/* scene3dSkinBuild with the model's image where it has one, which its
 * vertices with texture coordinates are drawn with. A model with none (the
 * built-in, a file with no image, or an image that does not fit under the
 * cap) has image->id 0 and no texture coordinates. image may be NULL, which
 * is scene3dSkinBuild. */
Scene3dSkinFrom scene3dSkinBuildImage(Scene3dSkin *s, Scene3dMesh *out,
                                      Scene3dModelKind kind, int param,
                                      const uint8_t colour[4],
                                      Scene3dSkinImage *image);

/* The image whose id a build gave, as scene3dSkinBuildImage hands it over,
 * for a caller that was given only the id (scene3dSkinBuildModel). False,
 * with image emptied, for an id that names no image since the last drop and
 * for one that does not fit under the cap. */
bool scene3dSkinImageOf(Scene3dSkin *s, unsigned id, Scene3dSkinImage *image);

/* scene3dSkinBuildImage in the shape of the ground's Scene3dGroundModelFn,
 * ctx the Scene3dSkin: true where a model was built, with *image the id of
 * its image or 0 for none. image NULL gives the model no texture
 * coordinates, as scene3dSkinBuild. */
bool scene3dSkinBuildModel(void *ctx, Scene3dMesh *out, int kind, int param,
                           const uint8_t colour[4], unsigned *image);

/* The same for ground built in the miniature look: a model the skin does not
 * give, or every model when ctx is NULL or the skin has no provider, is the
 * built-in's fuller one (scene3dModelFullParam), and a model the skin gives
 * is its file as at any other quality. Trees and anything else with no
 * fuller model are scene3dSkinBuildModel's. */
bool scene3dSkinBuildModelFull(void *ctx, Scene3dMesh *out, int kind,
                               int param, const uint8_t colour[4],
                               unsigned *image);

/* Poses a bird read from a skin's file, the vertices of m from `first` on,
 * for bird param `param` (scene3dModelBird; one out of range is 0). Each
 * side's wing vertices (SCENE3D_MATERIAL_WING in the tag, the side by the
 * sign of x as a track's) turn up by scene3dModelBirdRaise(beat) about the
 * line from nose to tail through that side's innermost wing vertex: a vertex
 * d out from that line in x is put d cos(raise) out and d sin(raise) higher,
 * so a wing's own depth stays upright, and its normal is turned to match.
 * Every wing vertex is then drawn as the material it carries, plain or glow,
 * in its normal's length (named in its tag where it has no normal). Faded,
 * every vertex's alpha is multiplied by scene3dModelBirdAlpha(fade) / 255,
 * rounded. The rest bird SCENE3D_BIRD_REST posed so is the built-in at that
 * param in place, colour and alpha, and in its normals to a rounding. False
 * where there are no wing vertices. */
bool scene3dSkinPoseBird(Scene3dMesh *m, uint32_t first, int param);

/* Whether the view draws gulls and ducks (Gulls and ducks above): with no
 * skin, no provider, or a provider whose skin holds nothing in 3d/ and with
 * lookOwn false (the view's look is the built-in one, scene3dLookIsBuiltIn),
 * both, built in; otherwise *gulls where the skin's gull.glb is used and
 * *ducks where both its duck files are. Reads the files the first time they
 * are wanted, as building them would. Either out may be NULL. */
void scene3dSkinWaterBirds(Scene3dSkin *s, bool lookOwn, bool *gulls,
                           bool *ducks);

/* How many variants of each building piece the skin gives
 * (scene3d_pieces.h): build_<name>.glb and on from build_<name>_2.glb, up to
 * the first that is missing or refused, each read and checked now. All 0 for
 * a skin with no provider. A skin's piece is built through
 * scene3dSkinBuildModel as SCENE3D_GLTF_PIECE and SCENE3D_GLTF_PIECE_REF
 * (scene3d_gltf.h), and builds nothing where the skin has no such file: the
 * ground builds that piece itself. */
struct Scene3dPieceSet;
void scene3dSkinPieces(Scene3dSkin *s, struct Scene3dPieceSet *out);

/* Whether the skin's trees are drawn (see Trees), finding out the first time
 * it is asked, and how many variants it supplies, in *variants when not
 * NULL (0 for the built-in trees). */
bool scene3dSkinTrees(Scene3dSkin *s, int *variants);

/* How many kinds of tree the forests pick between with this skin's trees:
 * SCENE3D_TREE_VARIANTS, or more where it gives tree_4.glb and on, up to
 * SCENE3D_TREE_SLOTS; *given (may be NULL) a bit for each variant it gives,
 * the rest being built in. */
int scene3dSkinTreeSlots(Scene3dSkin *s, uint32_t *given);

/* The palette (scene3d_palette.h) the parts of the skin's trees named for a
 * tree's colour class (leafdark, leaf, leaflight, wood, woodpale) take their
 * colours from; NULL, as at the start, the built-in one. A change reads
 * the trees again. */
void scene3dSkinSetPalette(Scene3dSkin *s, const Scene3dPalette *palette);

/* Whether the skin's explosion is drawn (see Shell and explosion), finding
 * out the first time it is asked: false for a skin with no provider. */
bool scene3dSkinBursts(Scene3dSkin *s);

/* The area, in squares, that m's triangles cover seen from straight above,
 * whichever way each faces, worked out on a grid of SCENE3D_SKIN_COVER_CELL
 * across a cell within two squares of the origin. 0 for an empty mesh. */
#define SCENE3D_SKIN_COVER_CELL (1.0f / 256.0f)
float scene3dSkinTreeCover(const Scene3dMesh *m);

/* The two forms of a tree the game makes from its far crown, which a skin's
 * author does not draw, as variant `variant` of the built-in trees has them:
 *   edge  the crown on a plain trunk (scene3dModelTreeFarTrunk), for a
 *         forest's outermost row: scene3dModelTreeTrunk to a point
 *         SCENE3D_TREE_TRUNK_TOP up for a crown whose lowest point is
 *         SCENE3D_TREE_CROWN_FOOT up, as the built-in's, and as much higher
 *         or lower in step with that point, but never past three quarters of
 *         the way up the crown, and then the crown. A crown that comes within
 *         SCENE3D_SKIN_TREE_TRUNK_LEAST of the ground gets no trunk.
 *   top   the top half of the crown (scene3dModelTreeTop), for the middle of
 *         a forest: the crown's triangles that lie wholly at or above the
 *         lowest point of its widest ring (the vertices furthest out from
 *         the trunk, to within SCENE3D_SKIN_TREE_RING of that). Where that
 *         keeps under SCENE3D_SKIN_TREE_TOP_COVER of the crown's cover, the
 *         whole crown.
 * Made from scene3dModelTreeFar, each is that variant's built-in form, vertex
 * for vertex. Both are emptied first; crown is not changed. False with no
 * memory, or for an empty crown. */
#define SCENE3D_SKIN_TREE_TRUNK_LEAST 0.05f /* squares */
#define SCENE3D_SKIN_TREE_RING        0.98f /* of the widest */
bool scene3dSkinTreeForms(Scene3dMesh *edge, Scene3dMesh *top,
                          const Scene3dMesh *crown, unsigned variant);

/* ---- ground images ---- */

/* The most pixels across the ground's images are drawn at. A copy covers a
 * square or two, and at the closest the camera comes a square is a few
 * hundred pixels of the picture, so more would add nothing that shows. */
#define SCENE3D_SKIN_GROUND_SIDE_MAX   512
/* The fewest pixels across an image may have: fewer is a smear of colour
 * that a [Scene3d] colour says better. */
#define SCENE3D_SKIN_GROUND_SIDE_LEAST 16
/* The most bytes every image together may take at the size they are drawn
 * at, which is what the GPU holds, a third again with its smaller copies:
 * sixteen at 512 pixels, and every surface's at 256. */
#define SCENE3D_SKIN_GROUND_BYTES_MAX  (16u * 1024u * 1024u)

/* A skin's ground images at the one size they are drawn at. */
typedef struct Scene3dSkinGround {
  int      count;  /* how many images, 0 for none */
  int      side;   /* each one's width and height, a power of two */
  uint8_t *rgba;   /* count images of side * side * 4 bytes of R, G, B, A,
                      one after another, top row first, all solid;
                      malloc'd */
  int      layer[SCENE3D_SURFACE_COUNT]; /* the image each surface is drawn
                                            with, its place in rgba, or -1
                                            for none */
} Scene3dSkinGround;

/* Empties a Scene3dSkinGround and frees what it holds. */
void scene3dSkinGroundFree(Scene3dSkinGround *ground);

/* Reads the provider's ground images into out, emptied first, telling the
 * provider of each file it has (Scene3dSkinProvider.image) and of each one
 * scaled to the size they are drawn at (.remark). True with out holding
 * what was taken, which may be none; false with no memory, out empty. A
 * skin with no provider has no images. */
bool scene3dSkinGround(Scene3dSkin *s, Scene3dSkinGround *out);

/* Reads the provider's mask of where its swamp image shows standing water,
 * 3d/ground_swamp_water.png, laid as the swamp image is: light for water,
 * dark for ground. True with *mask malloc'd, *side by *side bytes from the
 * top row down, each the mean of the pixel's three colours (0 ground, 255
 * water), and the provider told (Scene3dSkinProvider.image); false with
 * none, as where the skin has no such file or it is refused by
 * scene3dSkinGroundRefusal. The caller frees *mask. */
bool scene3dSkinSwampWater(Scene3dSkin *s, uint8_t **mask, int *side);

/* Whether width by height may be a ground image: square, a power of two,
 * from SCENE3D_SKIN_GROUND_SIDE_LEAST to SCENE3D_GLTF_IMAGE_SIDE_MAX. NULL
 * when it may, else why not. */
const char *scene3dSkinGroundRefusal(int width, int height);

/* The work of scene3dSkinGround on images already decoded: images[surface]
 * is that surface's, NULL for none, each side[surface] pixels square and
 * passed by scene3dSkinGroundRefusal. out is emptied first and filled with
 * every one at the one size, the largest given but no more than
 * SCENE3D_SKIN_GROUND_SIDE_MAX, halved until count * side * side * 4 is no
 * more than cap; an image larger is halved, a 2 x 2 average at a time, and
 * one smaller is spread over it, each new pixel the four nearest mixed as
 * the image repeats, and each pixel is made solid. False with no memory,
 * out empty. */
bool scene3dSkinGroundFit(const uint8_t *const images[SCENE3D_SURFACE_COUNT],
                          const int side[SCENE3D_SURFACE_COUNT], size_t cap,
                          Scene3dSkinGround *out);

/* ---- sky images ---- */

/* The most pixels across a mark in the sky is drawn at: the mark is a few
 * degrees wide, a few dozen pixels of the picture. */
#define SCENE3D_SKIN_SKY_SIDE_MAX 256

/* A skin's image for one mark in the sky. */
typedef struct Scene3dSkinSky {
  int      side;  /* its width and height, a power of two; 0 for none */
  uint8_t *rgba;  /* side * side * 4 bytes of R, G, B, A, top row first,
                     alpha kept; malloc'd */
} Scene3dSkinSky;

/* The file a mark's image is read from: "3d/sky_north.png" for
 * SCENE3D_SKY_NORTH and "3d/sky_south.png" for SCENE3D_SKY_SOUTH
 * (scene3d_gpu.h); NULL for any other. */
const char *scene3dSkinSkyName(int mark);

/* Empties a Scene3dSkinSky and frees what it holds. */
void scene3dSkinSkyFree(Scene3dSkinSky *sky);

/* Reads the provider's image for a mark into out, emptied first, as a ground
 * image is read: it must read as an image, be square and a power of two
 * from SCENE3D_SKIN_GROUND_SIDE_LEAST to SCENE3D_GLTF_IMAGE_SIDE_MAX pixels
 * across (scene3dSkinGroundRefusal), and is halved down to
 * SCENE3D_SKIN_SKY_SIDE_MAX. The provider is told of the file, used (reason
 * NULL) or refused with why (Scene3dSkinProvider.image), and of a halving
 * (.remark). True with an image; false with none, which is the built-in
 * mark: no provider, no file, a refused file or no memory. */
bool scene3dSkinSkyImage(Scene3dSkin *s, int mark, Scene3dSkinSky *out);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SKIN_H */
