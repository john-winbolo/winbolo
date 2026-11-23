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
 *Filename:      scene3d_skin.c
 *Purpose:
 *  See scene3d_skin.h.
 *********************************************************/

#include "scene3d_skin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scene3d_gltf.h"
#include "scene3d_mesh.h"

/* Room for every file of the skin set: the set has 28 that are read. */
#define SKIN_FILES_MAX 40
#define SKIN_NAME_SIZE 64

/* What is known of a file. */
#define FILE_UNASKED 0 /* not asked for since the last drop */
#define FILE_MISSING 1 /* the provider has none */
#define FILE_BAD     2 /* the reader or the size check refused it */
#define FILE_GOOD    3 /* it reads and is the right size */

typedef struct SkinFile {
  char     name[SKIN_NAME_SIZE]; /* "3d/tank.glb" */
  int      what, param;          /* the built-in it replaces */
  int      state;                /* FILE_* */
  bool     noted;                /* the provider has been told of it */
  uint8_t *data;                 /* its bytes while they are kept */
  size_t   size;
  unsigned used;                 /* when it was last read, to let go of the
                                    longest unread first */
  bool     unusedNoted;          /* the provider has been told its texture
                                    is not drawn somewhere it is used */
  unsigned imageId;              /* its image's, once it is known to have
                                    one; 0 for none */
  uint8_t *image;                /* the decoded image while it is kept */
  int      imageW, imageH;
} SkinFile;

/* A model as one file gives it in one colour, kept so that the same model in
 * the same colour is not read from the file again. */
typedef struct SkinMesh {
  SkinFile   *file;     /* NULL for a slot that holds nothing */
  bool        coloured; /* colour is the one asked for; without it the model
                           was asked for in mid grey (a NULL colour) */
  uint8_t     colour[4];
  unsigned    used;     /* when it was last used, to let go of the longest
                           unused first */
  size_t      bytes;    /* what its mesh takes */
  Scene3dMesh mesh;
} SkinMesh;

struct Scene3dSkin {
  Scene3dSkinProvider provider;
  bool                haveProvider;
  SkinFile            file[SKIN_FILES_MAX];
  int                 fileCount;
  size_t              held, cap;
  unsigned            clock;
  /* The tank on a boat put together from tank.glb and boat.glb: FILE_* as a
   * file's state, and whether the provider has been told of it. */
  int                 composed;
  bool                composedNoted;
  /* Where the built-in tank on its boat has its white water: after the
   * boat's vertices and indices and the tank's. */
  uint32_t            waveVert, waveIndex;
  bool                haveWave;
  Scene3dMesh         read, part;
  /* Counts the images found, never going back, so no two are given the
   * same id. */
  unsigned            imageSerial;
  /* The models read so far, the bytes they take, which count against the
   * cap with the files' and images', and how many times a file has been
   * read into a model. */
  SkinMesh            mesh[SCENE3D_SKIN_MESHES_MAX];
  size_t              meshHeld;
  unsigned            meshReads;
};

/* ---- the models read ---- */

static void meshRelease(Scene3dSkin *s, SkinMesh *m) {
  if (m->file != NULL) s->meshHeld -= m->bytes;
  scene3dMeshFree(&m->mesh);
  m->file = NULL;
  m->bytes = 0;
}

/* Lets go of every model read from f, or from every file for NULL. */
static void meshForget(Scene3dSkin *s, const SkinFile *f) {
  int i;
  for (i = 0; i < SCENE3D_SKIN_MESHES_MAX; i++) {
    if (s->mesh[i].file != NULL && (f == NULL || s->mesh[i].file == f)) {
      meshRelease(s, &s->mesh[i]);
    }
  }
}

static bool meshMatches(const SkinMesh *m, const SkinFile *f,
                        const uint8_t colour[4]) {
  if (m->file != f) return false;
  if (colour == NULL) return !m->coloured;
  return m->coloured && memcmp(m->colour, colour, 4) == 0;
}

static SkinMesh *meshFind(Scene3dSkin *s, const SkinFile *f,
                          const uint8_t colour[4]) {
  int i;
  for (i = 0; i < SCENE3D_SKIN_MESHES_MAX; i++) {
    if (meshMatches(&s->mesh[i], f, colour)) return &s->mesh[i];
  }
  return NULL;
}

/* Keeps a copy of model, read from f in colour, in an empty slot or the one
 * longest unused. NULL where there is no memory for it. */
static SkinMesh *meshKeep(Scene3dSkin *s, SkinFile *f, const uint8_t colour[4],
                          const Scene3dMesh *model) {
  SkinMesh *slot = NULL;
  int i;
  for (i = 0; i < SCENE3D_SKIN_MESHES_MAX; i++) {
    SkinMesh *m = &s->mesh[i];
    if (m->file == NULL) {
      slot = m;
      break;
    }
    if (slot == NULL || m->used < slot->used) slot = m;
  }
  meshRelease(s, slot);
  scene3dMeshInit(&slot->mesh);
  if (!scene3dMeshAppend(&slot->mesh, model, NULL, NULL)) {
    scene3dMeshFree(&slot->mesh);
    return NULL;
  }
  slot->file = f;
  slot->coloured = colour != NULL;
  if (colour != NULL) {
    memcpy(slot->colour, colour, 4);
  } else {
    memset(slot->colour, 0, 4);
  }
  slot->used = ++s->clock;
  slot->bytes = (size_t)slot->mesh.vertCap * sizeof(Scene3dVertex) +
                (size_t)slot->mesh.indexCap * sizeof(uint32_t);
  s->meshHeld += slot->bytes;
  return slot;
}

/* The longest unused of the models read, or NULL for none. */
static SkinMesh *meshOldest(Scene3dSkin *s) {
  SkinMesh *oldest = NULL;
  int i;
  for (i = 0; i < SCENE3D_SKIN_MESHES_MAX; i++) {
    SkinMesh *m = &s->mesh[i];
    if (m->file == NULL) continue;
    if (oldest == NULL || m->used < oldest->used) oldest = m;
  }
  return oldest;
}

/* ---- the files ---- */

static size_t imageBytes(const SkinFile *f) {
  return (size_t)f->imageW * (size_t)f->imageH * 4u;
}

static void fileRelease(Scene3dSkin *s, SkinFile *f) {
  if (f->data != NULL) {
    s->held -= f->size;
    free(f->data);
  }
  f->data = NULL;
  f->size = 0;
}

static void imageRelease(Scene3dSkin *s, SkinFile *f) {
  if (f->image != NULL) {
    s->held -= imageBytes(f);
    free(f->image);
  }
  f->image = NULL;
}

/* Lets go of the longest unused models read, which are the quickest to have
 * again, until what is kept is under the cap; then of the longest unread
 * files other than keep, bytes and image, and if that is not enough, of
 * keep's bytes and then its image. */
static void settle(Scene3dSkin *s, SkinFile *keep) {
  while (s->held + s->meshHeld > s->cap && s->meshHeld > 0) {
    SkinMesh *oldest = meshOldest(s);
    if (oldest == NULL) break;
    meshRelease(s, oldest);
  }
  while (s->held > s->cap) {
    SkinFile *oldest = NULL;
    int i;
    for (i = 0; i < s->fileCount; i++) {
      SkinFile *f = &s->file[i];
      if (f == keep || (f->data == NULL && f->image == NULL)) continue;
      if (oldest == NULL || f->used < oldest->used) oldest = f;
    }
    if (oldest == NULL) {
      if (keep != NULL) {
        fileRelease(s, keep);
        if (s->held > s->cap) imageRelease(s, keep);
      }
      break;
    }
    fileRelease(s, oldest);
    imageRelease(s, oldest);
  }
}

static void tell(Scene3dSkin *s, const char *name, const char *reason) {
  if (s->provider.note != NULL) s->provider.note(s->provider.ctx, name, reason);
}

static void noteUsed(Scene3dSkin *s, SkinFile *f) {
  if (!f->noted) {
    f->noted = true;
    tell(s, f->name, NULL);
  }
}

/* Tells the provider once that a file is used without its texture. */
static void noteUnused(Scene3dSkin *s, SkinFile *f, const char *why) {
  if (!f->unusedNoted) {
    f->unusedNoted = true;
    if (s->provider.unused != NULL) {
      s->provider.unused(s->provider.ctx, f->name, why);
    }
  }
}

static void refuse(Scene3dSkin *s, SkinFile *f, const char *why) {
  f->state = FILE_BAD;
  fileRelease(s, f);
  imageRelease(s, f);
  meshForget(s, f);
  if (!f->noted) {
    f->noted = true;
    tell(s, f->name, why != NULL ? why : "the file could not be read");
  }
}

static SkinFile *findFile(Scene3dSkin *s, int what, int param) {
  int i;
  for (i = 0; i < s->fileCount; i++) {
    if (s->file[i].what == what && s->file[i].param == param) {
      return &s->file[i];
    }
  }
  return NULL;
}

/* Has the file's bytes, from what is kept or from the provider. False, with
 * the file known to be missing, where the provider has none. */
static bool fetch(Scene3dSkin *s, SkinFile *f) {
  uint8_t *data = NULL;
  size_t size = 0;
  if (f->data != NULL) return true;
  if (!s->haveProvider ||
      !s->provider.fetch(s->provider.ctx, f->name, &data, &size)) {
    f->state = FILE_MISSING;
    return false;
  }
  if (data == NULL) {
    refuse(s, f, "the file is empty");
    return false;
  }
  f->data = data;
  f->size = size;
  f->used = ++s->clock;
  s->held += size;
  return true;
}

/* Whether the file is there, reads and is the right size: found out the
 * first time it is wanted and remembered. */
static bool fileReady(Scene3dSkin *s, SkinFile *f) {
  const char *why = NULL;
  Scene3dGltfImage image;
  if (f == NULL || f->state == FILE_MISSING || f->state == FILE_BAD) {
    return false;
  }
  if (f->state == FILE_GOOD) return true;
  if (!fetch(s, f)) return false;
  /* Read with its image, which is decoded and kept for every colour. */
  if (!scene3dGltfReadImage(&s->read, &image, true, f->data, f->size, NULL,
                            &why) ||
      !scene3dGltfSizeCheck(&s->read, f->what, f->param, &why)) {
    scene3dGltfImageFree(&image);
    refuse(s, f, why);
    return false;
  }
  if (image.rgba != NULL) {
    f->image = image.rgba;
    f->imageW = image.width;
    f->imageH = image.height;
    f->imageId = ++s->imageSerial;
    s->held += imageBytes(f);
  }
  f->state = FILE_GOOD;
  settle(s, f);
  return true;
}

/* Every vertex from `first` on with no texture coordinates. */
static void stripUv(Scene3dMesh *m, uint32_t first) {
  uint32_t i;
  for (i = first; i < m->vertCount; i++) {
    m->verts[i].uv[0] = m->verts[i].uv[1] = SCENE3D_UV_NONE;
  }
}

/* The model of a file fileReady has passed, in colour, with the texture
 * coordinates its image is drawn by: one of the models kept where it has
 * been read in that colour before, and otherwise read from the file's bytes
 * and kept. Good until the next call that takes s. NULL where the file does
 * not read. */
static const Scene3dMesh *fileMesh(Scene3dSkin *s, SkinFile *f,
                                   const uint8_t colour[4]) {
  const char *why = NULL;
  SkinMesh *kept = meshFind(s, f, colour);
  if (kept != NULL) {
    kept->used = ++s->clock;
    return &kept->mesh;
  }
  if (!fetch(s, f)) return NULL;
  f->used = ++s->clock;
  s->meshReads++;
  if (!scene3dGltfReadImage(&s->read, NULL, false, f->data, f->size, colour,
                            &why)) {
    refuse(s, f, why);
    return NULL;
  }
  kept = meshKeep(s, f, colour, &s->read);
  settle(s, f);
  /* Under a cap with no room for it the model is not kept, and the one just
     read serves. */
  return kept != NULL && meshMatches(kept, f, colour) ? &kept->mesh : &s->read;
}

/* The file's image decoded again where the cap let go of it. False where it
 * has none or it does not fit under the cap. */
static bool imageReady(Scene3dSkin *s, SkinFile *f) {
  if (f->imageId == 0) return false;
  if (f->image == NULL) {
    Scene3dGltfImage image;
    Scene3dMesh m;
    const char *why = NULL;
    bool ok;
    if (!fetch(s, f)) return false;
    scene3dMeshInit(&m);
    ok = scene3dGltfReadImage(&m, &image, true, f->data, f->size, NULL, &why);
    scene3dMeshFree(&m);
    if (!ok || image.rgba == NULL || image.width != f->imageW ||
        image.height != f->imageH) {
      scene3dGltfImageFree(&image);
      return false;
    }
    f->image = image.rgba;
    s->held += imageBytes(f);
  }
  f->used = ++s->clock;
  settle(s, f);
  return f->image != NULL;
}

/* ---- putting models together ---- */

/* src appended to dst with every vertex raised by dy, normals and all else
 * as they are. */
static bool appendRaised(Scene3dMesh *dst, const Scene3dMesh *src, float dy) {
  uint32_t base = dst->vertCount, i;
  if (!scene3dMeshReserve(dst, src->vertCount, src->indexCount)) return false;
  for (i = 0; i < src->vertCount; i++) {
    Scene3dVertex v = src->verts[i];
    v.pos[1] += dy;
    dst->verts[dst->vertCount++] = v;
  }
  for (i = 0; i < src->indexCount; i++) {
    dst->indices[dst->indexCount++] = base + src->indices[i];
  }
  return true;
}

/* src's vertices from firstVert on and its indices from firstIndex on,
 * which name only those vertices, appended to dst. */
static bool appendTail(Scene3dMesh *dst, const Scene3dMesh *src,
                       uint32_t firstVert, uint32_t firstIndex) {
  uint32_t base = dst->vertCount, i;
  if (firstVert > src->vertCount || firstIndex > src->indexCount) return false;
  if (!scene3dMeshReserve(dst, src->vertCount - firstVert,
                          src->indexCount - firstIndex)) {
    return false;
  }
  for (i = firstVert; i < src->vertCount; i++) {
    dst->verts[dst->vertCount++] = src->verts[i];
  }
  for (i = firstIndex; i < src->indexCount; i++) {
    if (src->indices[i] < firstVert) return false;
    dst->indices[dst->indexCount++] = base + (src->indices[i] - firstVert);
  }
  return true;
}

/* Where the built-in tank on its boat has its white water, worked out once:
 * scene3dModelTankOnBoat is the boat, the tank and then the water. */
static bool findWave(Scene3dSkin *s) {
  Scene3dMesh m;
  bool ok;
  if (s->haveWave) return true;
  scene3dMeshInit(&m);
  ok = scene3dModelBoat(&m);
  s->waveVert = m.vertCount;
  s->waveIndex = m.indexCount;
  scene3dMeshClear(&m);
  ok = ok && scene3dModelTank(&m, NULL);
  s->waveVert += m.vertCount;
  s->waveIndex += m.indexCount;
  scene3dMeshFree(&m);
  s->haveWave = ok;
  return ok;
}

static Scene3dSkinFrom builtIn(Scene3dMesh *out, Scene3dModelKind kind,
                               int param, const uint8_t colour[4]) {
  return scene3dModelBuild(out, kind, param, colour) ? SCENE3D_SKIN_BUILT_IN
                                                     : SCENE3D_SKIN_FAILED;
}

/* A model that is one file as it is. *from is the file. */
static bool fromFile(Scene3dSkin *s, SkinFile *f, Scene3dMesh *out,
                     const uint8_t colour[4], SkinFile **from) {
  const Scene3dMesh *model;
  if (!fileReady(s, f)) return false;
  model = fileMesh(s, f, colour);
  if (model == NULL || !scene3dMeshAppend(out, model, NULL, NULL)) {
    return false;
  }
  noteUsed(s, f);
  *from = f;
  return true;
}

/* The tank, leant by its param as scene3dModelTankLeaning leans the
 * built-in: through scene3dModelLeanMatrix by scene3dMeshAppend, which turns
 * the normals and makes them unit length again and leaves the tags. */
static bool tankFromFile(Scene3dSkin *s, Scene3dMesh *out, int param,
                         const uint8_t colour[4], SkinFile **from) {
  SkinFile *f = findFile(s, SCENE3D_MODEL_TANK, 0);
  const Scene3dMesh *model;
  float pitch, roll, m[16];
  if (!fileReady(s, f)) return false;
  model = fileMesh(s, f, colour);
  if (model == NULL) return false;
  scene3dModelTankLeanOfParam(param, &pitch, &roll);
  if (pitch == 0.0f && roll == 0.0f) {
    if (!scene3dMeshAppend(out, model, NULL, NULL)) return false;
  } else {
    scene3dModelLeanMatrix(m, pitch, roll);
    if (!scene3dMeshAppend(out, model, m, NULL)) return false;
  }
  noteUsed(s, f);
  *from = f;
  return true;
}

/* A pillbox: the skin's only where it has pill_00, each stage from the
 * nearest stage at or below it that has a file. */
static bool pillFromFile(Scene3dSkin *s, Scene3dMesh *out, int damage,
                         const uint8_t colour[4], SkinFile **from) {
  int k;
  if (!fileReady(s, findFile(s, SCENE3D_MODEL_PILL, 0))) return false;
  for (k = damage; k >= 0; k--) {
    SkinFile *f = findFile(s, SCENE3D_MODEL_PILL, k);
    if (fileReady(s, f)) return fromFile(s, f, out, colour, from);
  }
  return false;
}

/* A tank on a boat: tank_boat.glb, or with none boat.glb with tank.glb
 * standing on its deck and the built-in's white water, as
 * scene3dModelTankOnBoat puts the built-ins together. */
static bool tankBoatFromFile(Scene3dSkin *s, Scene3dMesh *out,
                             const uint8_t colour[4], SkinFile **from) {
  static const char kComposed[] = SCENE3D_SKIN_FOLDER "tank.glb on "
                                  SCENE3D_SKIN_FOLDER "boat.glb";
  SkinFile *whole = findFile(s, SCENE3D_MODEL_TANK_BOAT, 0);
  SkinFile *tank = findFile(s, SCENE3D_MODEL_TANK, 0);
  SkinFile *boat = findFile(s, SCENE3D_MODEL_BOAT, 0);
  const Scene3dMesh *model;
  const char *why = NULL;
  bool ok;

  if (fileReady(s, whole)) return fromFile(s, whole, out, colour, from);
  if (s->composed == FILE_BAD || !fileReady(s, tank) || !fileReady(s, boat) ||
      !findWave(s)) {
    return false;
  }
  scene3dMeshClear(&s->part);
  model = fileMesh(s, boat, colour);
  ok = model != NULL && scene3dMeshAppend(&s->part, model, NULL, NULL);
  /* The model is drawn with the tank's image, so the boat's part has no
     texture coordinates. */
  if (ok) stripUv(&s->part, 0);
  model = ok ? fileMesh(s, tank, colour) : NULL;
  ok = model != NULL &&
       appendRaised(&s->part, model, SCENE3D_BOAT_DECK_HEIGHT);
  if (ok) {
    scene3dMeshClear(&s->read);
    ok = scene3dModelTankOnBoat(&s->read, colour) &&
         appendTail(&s->part, &s->read, s->waveVert, s->waveIndex);
  }
  if (!ok) return false;
  if (s->composed == FILE_UNASKED) {
    if (!scene3dGltfSizeCheck(&s->part, SCENE3D_MODEL_TANK_BOAT, 0, &why)) {
      s->composed = FILE_BAD;
      if (!s->composedNoted) {
        s->composedNoted = true;
        tell(s, kComposed, why);
      }
      return false;
    }
    s->composed = FILE_GOOD;
  }
  if (!scene3dMeshAppend(out, &s->part, NULL, NULL)) return false;
  if (!s->composedNoted) {
    s->composedNoted = true;
    tell(s, kComposed, NULL);
  }
  /* The tank's image is the model's. */
  if (boat->imageId != 0) {
    noteUnused(s, boat, "on a tank on a boat put together from tank.glb and "
                        "boat.glb, the boat is drawn in its vertex colours");
  }
  *from = tank;
  return true;
}

/* ---- the calls ---- */

Scene3dSkin *scene3dSkinCreate(void) {
  Scene3dGltfModel *list;
  Scene3dSkin *s;
  int count, i;

  s = (Scene3dSkin *)calloc(1, sizeof(*s));
  list = (Scene3dGltfModel *)malloc(SCENE3D_GLTF_MODELS_MAX *
                                    sizeof(Scene3dGltfModel));
  if (s == NULL || list == NULL) {
    free(s);
    free(list);
    return NULL;
  }
  s->cap = SCENE3D_SKIN_BYTES_MAX;
  scene3dMeshInit(&s->read);
  scene3dMeshInit(&s->part);
  count = scene3dGltfModels(list, SCENE3D_GLTF_MODELS_MAX);
  if (count > SCENE3D_GLTF_MODELS_MAX) count = SCENE3D_GLTF_MODELS_MAX;
  for (i = 0; i < count && s->fileCount < SKIN_FILES_MAX; i++) {
    const Scene3dGltfModel *m = &list[i];
    SkinFile *f;
    /* The skin set, but for the trees, which the ground builds into its
     * forests and which stay built-in. */
    if (m->all || m->what < 0 || m->what >= (int)SCENE3D_MODEL_COUNT ||
        m->what == SCENE3D_MODEL_TREE) {
      continue;
    }
    f = &s->file[s->fileCount++];
    snprintf(f->name, sizeof(f->name), "%s%s.glb", SCENE3D_SKIN_FOLDER,
             m->name);
    f->what = m->what;
    f->param = m->param;
  }
  free(list);
  return s;
}

void scene3dSkinDestroy(Scene3dSkin *s) {
  if (s == NULL) return;
  scene3dSkinDrop(s);
  scene3dMeshFree(&s->read);
  scene3dMeshFree(&s->part);
  free(s);
}

void scene3dSkinSetProvider(Scene3dSkin *s, const Scene3dSkinProvider *p) {
  if (s == NULL) return;
  scene3dSkinDrop(s);
  if (p != NULL && p->fetch != NULL) {
    s->provider = *p;
    s->haveProvider = true;
  } else {
    memset(&s->provider, 0, sizeof(s->provider));
    s->haveProvider = false;
  }
}

bool scene3dSkinHasProvider(const Scene3dSkin *s) {
  return s != NULL && s->haveProvider;
}

void scene3dSkinDrop(Scene3dSkin *s) {
  int i;
  if (s == NULL) return;
  for (i = 0; i < s->fileCount; i++) {
    SkinFile *f = &s->file[i];
    fileRelease(s, f);
    imageRelease(s, f);
    f->state = FILE_UNASKED;
    f->noted = false;
    f->unusedNoted = false;
    f->imageId = 0;
    f->imageW = f->imageH = 0;
    f->used = 0;
  }
  meshForget(s, NULL);
  s->held = 0;
  s->meshHeld = 0;
  s->clock = 0;
  s->composed = FILE_UNASKED;
  s->composedNoted = false;
}

size_t scene3dSkinBytesHeld(const Scene3dSkin *s) {
  return s != NULL ? s->held : 0;
}

int scene3dSkinMeshesHeld(const Scene3dSkin *s, size_t *bytes,
                          unsigned *reads) {
  int i, count = 0;
  if (bytes != NULL) *bytes = s != NULL ? s->meshHeld : 0;
  if (reads != NULL) *reads = s != NULL ? s->meshReads : 0;
  if (s == NULL) return 0;
  for (i = 0; i < SCENE3D_SKIN_MESHES_MAX; i++) {
    if (s->mesh[i].file != NULL) count++;
  }
  return count;
}

void scene3dSkinSetByteCap(Scene3dSkin *s, size_t cap) {
  if (s == NULL) return;
  s->cap = cap;
  settle(s, NULL);
}

Scene3dSkinFrom scene3dSkinBuildImage(Scene3dSkin *s, Scene3dMesh *out,
                                      Scene3dModelKind kind, int param,
                                      const uint8_t colour[4],
                                      Scene3dSkinImage *image) {
  uint32_t verts, indices;
  SkinFile *from = NULL;
  bool ok = false;

  if (image != NULL) memset(image, 0, sizeof(*image));
  if (out == NULL) return SCENE3D_SKIN_FAILED;
  if (s == NULL || !s->haveProvider) return builtIn(out, kind, param, colour);
  verts = out->vertCount;
  indices = out->indexCount;
  switch (kind) {
    case SCENE3D_MODEL_TANK:
      ok = tankFromFile(s, out, param, colour, &from);
      break;
    case SCENE3D_MODEL_TANK_BOAT:
      ok = tankBoatFromFile(s, out, colour, &from);
      break;
    case SCENE3D_MODEL_PILL:
      ok = param >= 0 && param <= SCENE3D_PILL_DAMAGE_MAX &&
           pillFromFile(s, out, param, colour, &from);
      break;
    case SCENE3D_MODEL_BUILDER:
      /* A pose out of range is standing, as the built-in has it. */
      if (param < 0 || param >= SCENE3D_BUILDER_POSES) {
        param = SCENE3D_BUILDER_STAND;
      }
      ok = fromFile(s, findFile(s, kind, param), out, colour, &from);
      break;
    case SCENE3D_MODEL_BOAT:
    case SCENE3D_MODEL_BUILDER_CHUTE:
    case SCENE3D_MODEL_BASE:
    case SCENE3D_MODEL_MINE:
    case SCENE3D_MODEL_WRECK:
      /* Models that take no param. */
      ok = fromFile(s, findFile(s, kind, 0), out, colour, &from);
      break;
    default:
      break;
  }
  if (ok) {
    if (image != NULL && from != NULL && imageReady(s, from)) {
      image->rgba = from->image;
      image->width = from->imageW;
      image->height = from->imageH;
      image->id = from->imageId;
    } else {
      stripUv(out, verts);
    }
    return SCENE3D_SKIN_SKIN;
  }
  /* Whatever a failed append left is taken off before the built-in goes
   * on. */
  out->vertCount = verts;
  out->indexCount = indices;
  return builtIn(out, kind, param, colour);
}

Scene3dSkinFrom scene3dSkinBuild(Scene3dSkin *s, Scene3dMesh *out,
                                 Scene3dModelKind kind, int param,
                                 const uint8_t colour[4]) {
  return scene3dSkinBuildImage(s, out, kind, param, colour, NULL);
}

bool scene3dSkinImageOf(Scene3dSkin *s, unsigned id,
                        Scene3dSkinImage *image) {
  int i;
  if (image == NULL) return false;
  memset(image, 0, sizeof(*image));
  if (s == NULL || id == 0) return false;
  for (i = 0; i < s->fileCount; i++) {
    SkinFile *f = &s->file[i];
    if (f->imageId != id || f->state != FILE_GOOD) continue;
    if (!imageReady(s, f)) return false;
    image->rgba = f->image;
    image->width = f->imageW;
    image->height = f->imageH;
    image->id = f->imageId;
    return true;
  }
  return false;
}

bool scene3dSkinBuildModel(void *ctx, Scene3dMesh *out, int kind, int param,
                           const uint8_t colour[4], unsigned *image) {
  Scene3dSkinImage got;
  bool ok;
  if (image != NULL) *image = 0;
  if (kind < 0 || kind >= (int)SCENE3D_MODEL_COUNT) return false;
  ok = scene3dSkinBuildImage((Scene3dSkin *)ctx, out, (Scene3dModelKind)kind,
                             param, colour, image != NULL ? &got : NULL) !=
       SCENE3D_SKIN_FAILED;
  if (ok && image != NULL) *image = got.id;
  return ok;
}
