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
 *    builder's poses, builder_chute, pill_00 .. pill_15,
 *    base, mine and wreck. Trees and every other model are
 *    always the built-in ones; a tree's file is not asked
 *    for.
 *
 *  Fallback, model by model
 *    A file the provider does not have, one the reader
 *    refuses (scene3dGltfRead) and one that is not the size
 *    of the built-in it replaces (scene3dGltfSizeCheck) each
 *    leave that model built-in. A pillbox is the skin's only
 *    where it has pill_00; a damage stage with no usable file
 *    of its own is the nearest lower stage that has one. A
 *    leaning tank is tank.glb leant as the built-in is
 *    (scene3dModelTankLeaning); the size is checked on the
 *    level model. A tank on a boat with no tank_boat.glb is
 *    boat.glb with tank.glb standing on its deck and the
 *    built-in's white water, where the skin has both.
 *
 *  Textures
 *    Every file of the skin set may carry an image
 *    (scene3dGltfReadImage), which scene3dSkinBuildImage
 *    hands over with the mesh: the models the view draws one
 *    by one (a tank, level and leaning, the tank on a boat,
 *    the builder's poses, the builder under its parachute and
 *    the wreck) and those the ground builds into its chunks
 *    (a pillbox's stages, a base, an empty boat and a mine,
 *    through scene3dSkinBuildModel). The image belongs to the
 *    file: decoded once, it serves the model in every colour.
 *    A tank on a boat put together from tank.glb and boat.glb
 *    takes tank.glb's, and its boat is drawn in its vertex
 *    colours: where boat.glb has an image the provider is
 *    told so once (Scene3dSkinProvider.unused). A file whose
 *    image does not read is refused, as any other file that
 *    does not read. scene3dSkinBuild gives no image and every
 *    model with no texture coordinates.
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
 *    change.
 *********************************************************/

#ifndef SCENE3D_SKIN_H
#define SCENE3D_SKIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "scene3d_models.h"
#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The folder in a skin its model files are in, with its slash. */
#define SCENE3D_SKIN_FOLDER "3d/"

/* The most bytes of files, decoded images and models read kept at once, unless
 * scene3dSkinSetByteCap says otherwise. The built-in models' files come to
 * under a megabyte; an image of SCENE3D_GLTF_IMAGE_SIDE_MAX square is 4 MB. */
#define SCENE3D_SKIN_BYTES_MAX (16u * 1024u * 1024u)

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
} Scene3dSkinProvider;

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
 * everything held. */
void scene3dSkinSetProvider(Scene3dSkin *s, const Scene3dSkinProvider *p);
bool scene3dSkinHasProvider(const Scene3dSkin *s);

/* Forgets every file's bytes and what was found of it, so each is asked for
 * again: the provider's files have changed. */
void scene3dSkinDrop(Scene3dSkin *s);

/* How many bytes of files and decoded images are kept now, and the most that
 * may be kept of those and the models read together. A cap lower than what
 * is kept lets go of models and then files until it holds. */
size_t scene3dSkinBytesHeld(const Scene3dSkin *s);
void scene3dSkinSetByteCap(Scene3dSkin *s, size_t cap);

/* How many models read from files are kept now, *bytes (when not NULL) what
 * they take, and *reads (when not NULL) how many times a file has been read
 * into a model since the skin was made: a model built from one that was
 * kept does not count. */
int scene3dSkinMeshesHeld(const Scene3dSkin *s, size_t *bytes,
                          unsigned *reads);

/* Appends model kind with param in colour (NULL is mid grey, as
 * scene3dModelBuild has it) to out, from the skin where it can and built in
 * where it cannot, and says which. s may be NULL, which is built in. */
Scene3dSkinFrom scene3dSkinBuild(Scene3dSkin *s, Scene3dMesh *out,
                                 Scene3dModelKind kind, int param,
                                 const uint8_t colour[4]);

/* A model's image, as scene3dSkinBuildImage hands it over: width * height *
 * 4 bytes of R, G, B, A, top row first, owned by the skin and good until the
 * next call that takes s. id names the file it is from: the same for every
 * colour of the model and for every model from that file, never the same
 * for another file or after a drop, and 0 with no image (rgba NULL). */
typedef struct Scene3dSkinImage {
  const uint8_t *rgba;
  int            width, height;
  unsigned       id;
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

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SKIN_H */
