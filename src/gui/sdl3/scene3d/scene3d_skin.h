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
 *    The files of the models the view draws one by one, a
 *    tank (level and leaning), the tank on a boat, the
 *    builder's poses, the builder under its parachute and
 *    the wreck, may carry an image (scene3dGltfReadImage),
 *    which scene3dSkinBuildImage hands over with the mesh.
 *    The image belongs to the file: decoded once, it serves
 *    the model in every colour. A tank on a boat put
 *    together from tank.glb and boat.glb takes tank.glb's.
 *    The other files, a pillbox's, a base's, a boat's and a
 *    mine's, whose models the ground builds into its chunks,
 *    are drawn in their vertex colours: a texture they carry
 *    is not read, and the provider is told so once
 *    (Scene3dSkinProvider.unused). scene3dSkinBuild gives no
 *    image and every model with no texture coordinates.
 *
 *  Memory
 *    A file's bytes are kept once read, so the same model in
 *    another colour reads them again without the provider,
 *    and its decoded image likewise, up to a cap on the two
 *    together; a file that is missing or refused is
 *    remembered so it is not asked for or read again.
 *    scene3dSkinDrop forgets all of it, for a skin change.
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

/* The most bytes of files and decoded images kept at once, unless
 * scene3dSkinSetByteCap says otherwise. The built-in models' files come to
 * under a megabyte; an image of SCENE3D_GLTF_IMAGE_SIDE_MAX square is 4 MB. */
#define SCENE3D_SKIN_BYTES_MAX (16u * 1024u * 1024u)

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
                                used but whose texture is not drawn, with
                                why */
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

/* How many bytes of files are kept now, and the most that may be. A cap
 * lower than what is kept lets go of files until it holds. */
size_t scene3dSkinBytesHeld(const Scene3dSkin *s);
void scene3dSkinSetByteCap(Scene3dSkin *s, size_t cap);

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
 * built-in, a file with no image or one whose texture is not drawn, or an
 * image that does not fit under the cap) has image->id 0 and no texture
 * coordinates. image may be NULL, which is scene3dSkinBuild. */
Scene3dSkinFrom scene3dSkinBuildImage(Scene3dSkin *s, Scene3dMesh *out,
                                      Scene3dModelKind kind, int param,
                                      const uint8_t colour[4],
                                      Scene3dSkinImage *image);

/* scene3dSkinBuild in the shape of the ground's Scene3dGroundModelFn, ctx
 * the Scene3dSkin: true where a model was built. */
bool scene3dSkinBuildModel(void *ctx, Scene3dMesh *out, int kind, int param,
                           const uint8_t colour[4]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_SKIN_H */
