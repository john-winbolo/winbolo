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

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scene3d_gltf.h"
#include "scene3d_ground.h"
#include "scene3d_mesh.h"
#include "scene3d_pieces.h"

/* Room for every file of the skin set: the 50 of the model list that are
 * read, the two files of each tree past the built-in four, and each variant
 * of each piece. */
#define SKIN_FILES_MAX (51 + 2 * (SCENE3D_TREE_SLOTS - SCENE3D_TREE_VARIANTS) + \
                        SCENE3D_PIECES * SCENE3D_PIECE_VARIANTS)
#define SKIN_NAME_SIZE 64
/* Room for a sentence the skin makes up to give the provider. */
#define SKIN_SAID_SIZE 256

/* What is known of a file. */
#define FILE_UNASKED 0 /* not asked for since the last drop */
#define FILE_MISSING 1 /* the provider has none */
#define FILE_BAD     2 /* the reader or the size check refused it */
#define FILE_GOOD    3 /* it reads and is the right size */

/* What is known of the trees, which a skin gives all of or none of. */
#define TREES_UNASKED  0 /* not found out since the last drop */
#define TREES_BUILT_IN 1 /* every tree is the built-in one */
#define TREES_SKIN     2 /* every tree is from the skin's files */

/* What is known of the explosion, whose stages a skin gives all of or none
 * of. */
#define BURSTS_UNASKED  0 /* not found out since the last drop */
#define BURSTS_BUILT_IN 1 /* every stage is the built-in one */
#define BURSTS_SKIN     2 /* every stage is from the skin's files */

/* What is known of the ducks, whose two files (the duck flying and the duck
 * sitting) a skin gives together or not at all. */
#define DUCKS_UNASKED 0 /* not found out since the last drop */
#define DUCKS_NONE    1 /* the skin draws no ducks of its own */
#define DUCKS_SKIN    2 /* both are from the skin's files */

/* The forms a tree is planted in, in the order SkinTree keeps them. */
#define FORM_WHOLE 0 /* SCENE3D_MODEL_TREE */
#define FORM_CROWN 1 /* SCENE3D_GLTF_TREE_FAR */
#define FORM_EDGE  2 /* SCENE3D_GLTF_TREE_FAR_TRUNK */
#define FORM_TOP   3 /* SCENE3D_GLTF_TREE_TOP */
#define FORMS      4

/* The ways a file can be changed as it is read, each remarked on once. */
#define REMARK_SWAPPED     0x1u /* its parts were taken as the other leaves */
#define REMARK_SEE_THROUGH 0x2u /* see-through vertices made solid */
#define REMARK_IMAGE       0x4u /* see-through pixels of its image made
                                   solid */
#define REMARK_NO_WINGS    0x8u /* a bird with no wings to beat */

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
  uint8_t *image;                /* the decoded image while it is kept, and
                                    after it its normal map and then its
                                    finish map where it has them, each the
                                    image's size (imagePlanes) */
  int      imageW, imageH;
  bool     hasNormal, hasFinish;  /* its image has those maps */
  float    normalScale;           /* the normal map's scale */
  bool     tree;                 /* one of the trees' files, which go
                                    together, and whose image is made
                                    solid */
  bool     burst;                /* one of the explosion's stages, which go
                                    together */
  bool     gull;                 /* gull.glb */
  bool     duck;                 /* duck.glb or duck_sitting.glb, which go
                                    together */
  bool     piece;                /* a building piece, which stands in for
                                    no built-in model */
  uint32_t imageHash;            /* a sum over its image's pixels, to find
                                    another file with the very same image */
  unsigned remarked;             /* REMARK_* the provider has been told */
} SkinFile;

/* One variant of the skin's trees, from two of its files, in every form a
 * forest plants it in. */
typedef struct SkinTree {
  SkinFile   *whole, *crown;    /* tree_<n>.glb and tree_<n>_far.glb */
  bool        crownTextured;    /* the crown's forms have the whole tree's
                                   image; without it they have no texture
                                   coordinates */
  Scene3dMesh form[FORMS];
} SkinTree;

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
  /* How high over the boat's waterline that tank stands
   * (scene3dSkinSetBoatDeck). */
  float               boatDeck;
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
  /* The explosion: BURSTS_*. */
  int                 burstState;
  /* The ducks: DUCKS_*. */
  int                 duckState;
  /* The trees: TREES_*, and the variants the skin supplies, in the order of
   * their numbers, which variants past them count round. */
  int                 treeState;
  /* How many kinds of tree the forests pick between, and a bit for each
     the skin gives (the rest are built in); its trees' class colours. */
  int                 treeCount;
  uint32_t            treeGiven;
  SkinTree            tree[SCENE3D_TREE_SLOTS];
  bool                havePalette;
  Scene3dPalette      palette;
  /* Every file has been read ahead of its first use (scene3dSkinWarmFile)
   * since the last drop. */
  bool                warmed;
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

/* How many images of the image's size a file's image holds: the image
 * and its maps. */
static size_t imagePlanes(const SkinFile *f) {
  return 1u + (f->hasNormal ? 1u : 0u) + (f->hasFinish ? 1u : 0u);
}

static size_t imageBytes(const SkinFile *f) {
  return (size_t)f->imageW * (size_t)f->imageH * 4u * imagePlanes(f);
}

/* A file's image, its maps and the size of them, read from its bytes into
 * one block as SkinFile.image holds them, and the model into m. False with
 * *why saying why where the file does not read or there is no memory;
 * *block NULL where it has no image. */
static bool readImages(const SkinFile *f, Scene3dMesh *m, uint8_t **block,
                       int *width, int *height, bool *hasNormal,
                       bool *hasFinish, float *normalScale, const char **why) {
  Scene3dGltfImage image;
  Scene3dGltfMaps maps;
  size_t plane, planes;
  bool ok;
  *block = NULL;
  *width = *height = 0;
  *hasNormal = *hasFinish = false;
  *normalScale = 1.0f;
  ok = scene3dGltfReadMaps(m, &image, &maps, true, f->data, f->size, NULL,
                           why);
  if (!ok || image.rgba == NULL) {
    scene3dGltfImageFree(&image);
    scene3dGltfMapsFree(&maps);
    return ok;
  }
  *width = image.width;
  *height = image.height;
  *hasNormal = maps.normal.rgba != NULL;
  *hasFinish = maps.finish.rgba != NULL;
  *normalScale = maps.normalScale;
  plane = (size_t)image.width * (size_t)image.height * 4u;
  planes = 1u + (*hasNormal ? 1u : 0u) + (*hasFinish ? 1u : 0u);
  if (planes == 1u) {
    *block = image.rgba;
    image.rgba = NULL;
  } else {
    *block = (uint8_t *)malloc(plane * planes);
    if (*block == NULL) {
      ok = false;
      *why = "out of memory";
    } else {
      size_t at = plane;
      memcpy(*block, image.rgba, plane);
      if (*hasNormal) {
        memcpy(*block + at, maps.normal.rgba, plane);
        at += plane;
      }
      if (*hasFinish) memcpy(*block + at, maps.finish.rgba, plane);
    }
  }
  scene3dGltfImageFree(&image);
  scene3dGltfMapsFree(&maps);
  return ok;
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

/* Tells the provider once of a way a file that is used was changed. */
static void remark(Scene3dSkin *s, SkinFile *f, unsigned what,
                   const char *how) {
  if ((f->remarked & what) == 0) {
    f->remarked |= what;
    if (s->provider.remark != NULL) {
      s->provider.remark(s->provider.ctx, f->name, how);
    }
  }
}

static void refuse(Scene3dSkin *s, SkinFile *f, const char *why) {
  char said[SKIN_SAID_SIZE];
  f->state = FILE_BAD;
  fileRelease(s, f);
  imageRelease(s, f);
  meshForget(s, f);
  /* One stage of the explosion refused leaves every stage built-in, and
     one of the ducks' files no ducks of the skin's. */
  if (f->burst) s->burstState = BURSTS_BUILT_IN;
  if (f->duck) s->duckState = DUCKS_NONE;
  if (!f->noted) {
    f->noted = true;
    if (why == NULL) why = "the file could not be read";
    /* A whole tree refused leaves its variant built in; a far crown
       refused, its crown made another way. */
    if (f->tree) {
      snprintf(said, sizeof(said),
               f->what == (int)SCENE3D_MODEL_TREE
                   ? "%s; its variant of tree is drawn built in"
                   : "%s; its tree's far crown is made from the whole tree "
                     "or built in",
               why);
      why = said;
    } else if (f->burst) {
      snprintf(said, sizeof(said),
               "%s; every stage of the explosion is drawn built-in", why);
      why = said;
    } else if (f->gull) {
      snprintf(said, sizeof(said), "%s; no gulls are drawn", why);
      why = said;
    } else if (f->duck) {
      snprintf(said, sizeof(said),
               "%s; no ducks are drawn, since they need both duck files",
               why);
      why = said;
    }
    tell(s, f->name, why);
  }
}

/* Makes every pixel of an image solid; true where any was not. */
static bool imageSolid(uint8_t *rgba, int width, int height) {
  size_t i, count = (size_t)width * (size_t)height;
  bool changed = false;
  for (i = 0; i < count; i++) {
    if (rgba[i * 4u + 3u] != 255) {
      rgba[i * 4u + 3u] = 255;
      changed = true;
    }
  }
  return changed;
}

/* A sum over an image's pixels (FNV-1a), which two files whose images are
 * the very same share. */
static uint32_t imageSum(const uint8_t *rgba, int width, int height) {
  size_t i, count = (size_t)width * (size_t)height * 4u;
  uint32_t sum = 2166136261u;
  for (i = 0; i < count; i++) {
    sum ^= rgba[i];
    sum *= 16777619u;
  }
  return sum;
}

static bool imageReady(Scene3dSkin *s, SkinFile *f);

/* The id of an image just decoded for f: that of another file of this skin
 * whose image is the very same, pixel for pixel, so that models from files
 * that carry one image are drawn with one texture; otherwise a new one. */
static unsigned imageIdOf(Scene3dSkin *s, SkinFile *f, const uint8_t *rgba) {
  int i;
  for (i = 0; i < s->fileCount; i++) {
    SkinFile *g = &s->file[i];
    if (g == f || g->imageId == 0 || g->state != FILE_GOOD ||
        g->imageW != f->imageW || g->imageH != f->imageH ||
        g->hasNormal != f->hasNormal || g->hasFinish != f->hasFinish ||
        g->normalScale != f->normalScale || g->imageHash != f->imageHash) {
      continue;
    }
    if (imageReady(s, g) &&
        memcmp(g->image, rgba, imageBytes(f)) == 0) {
      return g->imageId;
    }
  }
  return ++s->imageSerial;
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
  char said[SKIN_SAID_SIZE];
  uint8_t *block = NULL;
  int width, height;
  bool hasNormal, hasFinish;
  float normalScale;
  if (f == NULL || f->state == FILE_MISSING || f->state == FILE_BAD) {
    return false;
  }
  if (f->state == FILE_GOOD) return true;
  if (!fetch(s, f)) return false;
  /* Read with its image and maps, which are decoded and kept for every
     colour. */
  if (!readImages(f, &s->read, &block, &width, &height, &hasNormal,
                  &hasFinish, &normalScale, &why)) {
    free(block);
    refuse(s, f, why);
    return false;
  }
  if (f->piece) {
    /* A piece is added for every square of a chunk it stands on, so each
       kind is held to a number of triangles, as a tree is. */
    int piece = f->param / SCENE3D_PIECE_VARIANTS;
    uint32_t tris = s->read.indexCount / 3u, cap = scene3dPieceTrisMax(piece);
    if (tris > cap) {
      snprintf(said, sizeof(said),
               "it has %u triangles, over the %u a %s piece may have",
               (unsigned)tris, (unsigned)cap,
               scene3dPieceIsCover(piece) ? "ground cover" : "building");
      free(block);
      refuse(s, f, said);
      return false;
    }
  }
  if (f->piece ? !scene3dPieceSizeCheckOf(f->param / SCENE3D_PIECE_VARIANTS,
                                          &s->read, &why)
               : !scene3dGltfSizeCheck(&s->read, f->what, f->param, &why)) {
    free(block);
    refuse(s, f, why);
    return false;
  }
  if (block != NULL) {
    bool madeSolid;
    f->imageW = width;
    f->imageH = height;
    f->hasNormal = hasNormal;
    f->hasFinish = hasFinish;
    f->normalScale = normalScale;
    /* A forest is never see-through. */
    madeSolid = f->tree && imageSolid(block, f->imageW, f->imageH);
    /* The sum and the sameness are over the maps as well. */
    f->imageHash =
        imageSum(block, f->imageW, f->imageH * (int)imagePlanes(f));
    f->imageId = imageIdOf(s, f, block);
    f->image = block;
    s->held += imageBytes(f);
    if (madeSolid) {
      remark(s, f, REMARK_IMAGE,
             "the see-through pixels of its image are drawn solid, so that "
             "a forest never shows what is in it");
    }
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
  /* A turret turns on a tank alone: in any other model a node or a part
     named "turret" is a name like any the game does not know. */
  if (f->what != (int)SCENE3D_MODEL_TANK &&
      f->what != (int)SCENE3D_MODEL_TANK_BOAT) {
    scene3dMeshTurretOff(&s->read, 0);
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
    uint8_t *block = NULL;
    int width, height;
    bool hasNormal, hasFinish;
    float normalScale;
    Scene3dMesh m;
    const char *why = NULL;
    bool ok;
    if (!fetch(s, f)) return false;
    scene3dMeshInit(&m);
    ok = readImages(f, &m, &block, &width, &height, &hasNormal, &hasFinish,
                    &normalScale, &why);
    scene3dMeshFree(&m);
    if (!ok || block == NULL || width != f->imageW || height != f->imageH ||
        hasNormal != f->hasNormal || hasFinish != f->hasFinish) {
      free(block);
      return false;
    }
    f->image = block;
    s->held += imageBytes(f);
    if (f->tree) imageSolid(f->image, f->imageW, f->imageH);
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

/* The built-in model, a tree's forms among them. */
static Scene3dSkinFrom builtIn(Scene3dMesh *out, Scene3dModelKind kind,
                               int param, const uint8_t colour[4]) {
  return scene3dGltfModelBuild(out, (int)kind, param, colour)
             ? SCENE3D_SKIN_BUILT_IN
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

/* Whether the skin's explosion is drawn (Shell and explosion in
 * scene3d_skin.h): where explosion_0 is there and none of the stages there
 * is refused. Found out the first time a stage is wanted, reading each
 * stage's file in turn until one is refused, and remembered until a drop.
 * With no explosion_0 the other stages are not asked for. */
static bool burstsReady(Scene3dSkin *s) {
  int k;
  if (s->burstState != BURSTS_UNASKED) return s->burstState == BURSTS_SKIN;
  s->burstState = BURSTS_BUILT_IN;
  if (!fileReady(s, findFile(s, SCENE3D_MODEL_EXPLOSION, 0))) return false;
  for (k = 1; k < SCENE3D_EXPLOSION_STAGES; k++) {
    SkinFile *f = findFile(s, SCENE3D_MODEL_EXPLOSION, k);
    if (!fileReady(s, f) && f != NULL && f->state == FILE_BAD) return false;
  }
  s->burstState = BURSTS_SKIN;
  return true;
}

/* A stage of the explosion: the skin's only where every stage is
 * (burstsReady), each stage from the nearest stage at or below it that has a
 * file. A stage out of range is the nearest there is, as the built-in has
 * it. */
static bool burstFromFile(Scene3dSkin *s, Scene3dMesh *out, int stage,
                          const uint8_t colour[4], SkinFile **from) {
  int k;
  if (!burstsReady(s)) return false;
  if (stage < 0) stage = 0;
  if (stage >= SCENE3D_EXPLOSION_STAGES) stage = SCENE3D_EXPLOSION_STAGES - 1;
  for (k = stage; k >= 0; k--) {
    SkinFile *f = findFile(s, SCENE3D_MODEL_EXPLOSION, k);
    if (f != NULL && f->state == FILE_GOOD) {
      return fromFile(s, f, out, colour, from);
    }
  }
  return false;
}

bool scene3dSkinBursts(Scene3dSkin *s) {
  return s != NULL && s->haveProvider && burstsReady(s);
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
       appendRaised(&s->part, model, s->boatDeck);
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

/* ---- the bird ---- */

static bool isWing(const Scene3dVertex *v) {
  return SCENE3D_VERTEX_NAMED(v) &&
         SCENE3D_VERTEX_MATERIAL(v->tag[0]) == SCENE3D_MATERIAL_WING;
}

/* A wing's vertex given the material it carries, plain or glowing, in its
 * normal's length as the reader gives every part that does not move; with
 * no normal, named in its tag. */
static void wingDrawn(Scene3dVertex *v) {
  float drawn = v->tag[1] >= SCENE3D_MATERIAL_GLOW - 0.5f
                    ? SCENE3D_MATERIAL_GLOW
                    : SCENE3D_MATERIAL_PLAIN;
  float length = sqrtf(v->normal[0] * v->normal[0] +
                       v->normal[1] * v->normal[1] +
                       v->normal[2] * v->normal[2]);
  int k;
  if (length > 0.0f) {
    for (k = 0; k < 3; k++) v->normal[k] = v->normal[k] / length * drawn;
    v->tag[0] = SCENE3D_TAG_NONE;
  } else {
    v->tag[0] = drawn;
  }
  v->tag[1] = 0.0f;
}

/* Every wing of m from `first` on drawn where it is: a model other than the
 * bird. */
static void wingsDrawn(Scene3dMesh *m, uint32_t first) {
  uint32_t i;
  for (i = first; i < m->vertCount; i++) {
    if (isWing(&m->verts[i])) wingDrawn(&m->verts[i]);
  }
}

bool scene3dSkinPoseBird(Scene3dMesh *m, uint32_t first, int param) {
  float root[2] = { -1.0f, -1.0f }, raise, up, out;
  int flap, fade, alpha;
  bool any = false;
  uint32_t i;

  if (m == NULL) return false;
  if (param < 0 || param >= SCENE3D_BIRD_PARAMS) param = 0;
  flap = param % SCENE3D_BIRD_FLAPS;
  fade = param / SCENE3D_BIRD_FLAPS;
  raise = scene3dModelBirdRaise(flap);
  up = sinf(raise);
  out = cosf(raise);
  /* Each side's wings turn about a line from nose to tail through the
     innermost point of that side's wings. */
  for (i = first; i < m->vertCount; i++) {
    const Scene3dVertex *v = &m->verts[i];
    int side = v->pos[0] < 0.0f ? 0 : 1;
    float from = fabsf(v->pos[0]);
    if (!isWing(v)) continue;
    if (root[side] < 0.0f || from < root[side]) root[side] = from;
    any = true;
  }
  for (i = first; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    float s, d, n[3];
    int side;
    if (!isWing(v)) continue;
    side = v->pos[0] < 0.0f ? 0 : 1;
    s = side == 0 ? -1.0f : 1.0f;
    /* How far out from the root, which is raised by turning it up about
       the root; the wing's own depth stays upright. */
    d = fabsf(v->pos[0]) - root[side];
    if (d < 0.0f) d = 0.0f;
    v->pos[0] = s * (root[side] + d * out);
    v->pos[1] = v->pos[1] + d * up;
    /* The normal as that moves a surface: by the inverse of its
       transpose. */
    n[0] = v->normal[0] - s * up * v->normal[1];
    n[1] = out * v->normal[1];
    n[2] = out * v->normal[2];
    v->normal[0] = n[0];
    v->normal[1] = n[1];
    v->normal[2] = n[2];
    wingDrawn(v);
  }
  /* Fading out, it is drawn see-through. */
  alpha = scene3dModelBirdAlpha(fade);
  if (alpha < 255) {
    for (i = first; i < m->vertCount; i++) {
      uint8_t *a = &m->verts[i].rgba[3];
      *a = (uint8_t)(((unsigned)*a * (unsigned)alpha + 127u) / 255u);
    }
  }
  return any;
}

/* Whether the skin's gull is drawn: gull.glb is there and is not refused. */
static bool gullReady(Scene3dSkin *s) {
  return fileReady(s, findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST));
}

/* Whether the skin's ducks are drawn: duck.glb and duck_sitting.glb are both
 * there and neither is refused. Found out the first time either is wanted
 * and remembered until a drop. Where one is used and the other is missing or
 * refused, the provider is told of the one used why it is not drawn. */
static bool ducksReady(Scene3dSkin *s) {
  SkinFile *fly, *sit, *lone, *other;
  bool haveFly, haveSit;
  char said[SKIN_SAID_SIZE];
  if (s->duckState != DUCKS_UNASKED) return s->duckState == DUCKS_SKIN;
  fly = findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST);
  sit = findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING);
  haveFly = fileReady(s, fly);
  haveSit = fileReady(s, sit);
  s->duckState = haveFly && haveSit ? DUCKS_SKIN : DUCKS_NONE;
  if (haveFly == haveSit) return haveFly;
  lone = haveFly ? fly : sit;
  other = haveFly ? sit : fly;
  if (!lone->noted) {
    lone->noted = true;
    snprintf(said, sizeof(said),
             "no ducks are drawn: they need %s as well, which the skin %s",
             other != NULL ? other->name : "the other duck file",
             other != NULL && other->state == FILE_BAD ? "has refused"
                                                       : "does not have");
    tell(s, lone->name, said);
  }
  return false;
}

/* The forest's bird, the gull and the flying duck: bird.glb, gull.glb or
 * duck.glb posed for param's beat and fade, each the rest of its run of
 * params posed as the first beat. The sitting duck: duck_sitting.glb as it
 * is, any wing on it drawn where it is. The gull only where gullReady, and
 * the ducks only where ducksReady. */
static bool birdFromFile(Scene3dSkin *s, Scene3dMesh *out, int param,
                         const uint8_t colour[4], SkinFile **from) {
  SkinFile *f;
  uint32_t first = out->vertCount;
  int pose;
  if (param == SCENE3D_BIRD_SITTING) {
    if (!ducksReady(s) ||
        !fromFile(s, findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_SITTING), out,
                  colour, from)) {
      return false;
    }
    wingsDrawn(out, first);
    return true;
  }
  if (param == SCENE3D_BIRD_GULL_REST ||
      (param >= SCENE3D_BIRD_GULL && param < SCENE3D_BIRD_DUCK)) {
    if (!gullReady(s)) return false;
    f = findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_GULL_REST);
    pose = param == SCENE3D_BIRD_GULL_REST ? 0 : param - SCENE3D_BIRD_GULL;
  } else if (param == SCENE3D_BIRD_DUCK_REST ||
             (param >= SCENE3D_BIRD_DUCK && param < SCENE3D_BIRD_SITTING)) {
    if (!ducksReady(s)) return false;
    f = findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_DUCK_REST);
    pose = param == SCENE3D_BIRD_DUCK_REST ? 0 : param - SCENE3D_BIRD_DUCK;
  } else if (param <= SCENE3D_BIRD_REST) {
    f = findFile(s, SCENE3D_MODEL_BIRD, SCENE3D_BIRD_REST);
    pose = param;
  } else {
    return false;
  }
  if (!fromFile(s, f, out, colour, from)) return false;
  if (!scene3dSkinPoseBird(out, first, pose)) {
    remark(s, f, REMARK_NO_WINGS,
           "it has no part named wing or wing_glow, so nothing on it beats");
  }
  return true;
}

void scene3dSkinWaterBirds(Scene3dSkin *s, bool lookOwn, bool *gulls,
                           bool *ducks) {
  bool g = true, d = true;
  if (s != NULL && s->haveProvider && (s->provider.holds3d || lookOwn)) {
    g = gullReady(s);
    d = ducksReady(s);
  }
  if (gulls != NULL) *gulls = g;
  if (ducks != NULL) *ducks = d;
}

/* ---- the trees ---- */

/* The form of a tree that model `what` is, or -1 for none. */
static int treeForm(int what) {
  switch (what) {
    case SCENE3D_MODEL_TREE:
      return FORM_WHOLE;
    case SCENE3D_GLTF_TREE_FAR:
      return FORM_CROWN;
    case SCENE3D_GLTF_TREE_FAR_TRUNK:
      return FORM_EDGE;
    case SCENE3D_GLTF_TREE_TOP:
      return FORM_TOP;
    default:
      return -1;
  }
}

/* How far the wind moves a tree's vertex at height y, as the built-in trees
 * have it. */
static float leafSway(float y) {
  float up = (y - 0.08f) / 0.72f;
  if (up < 0.0f) up = 0.0f;
  if (up > 1.0f) up = 1.0f;
  return up * sqrtf(up);
}

/* Makes every vertex of m material, SCENE3D_MATERIAL_LEAVES or _LEAVES_FAR,
 * named in its tag: a vertex that already sways as leaves keeps its sway,
 * less anything added to mark a spare tree or the middle of a forest, and
 * any other sways by its height; the place of a trunk is taken off its tag,
 * its normal is made a direction, and it is made solid. A whole tree every
 * one of whose vertices sways as leaves and carries SCENE3D_CARRY_SETTLE
 * (as Scene3dExport writes a tree whose far crown has every part of it)
 * keeps that on every vertex. *swapped is set where a vertex swayed as the
 * other leaves, *seeThrough where one was not solid. */
static void treeVertices(Scene3dMesh *m, float material, bool *swapped,
                         bool *seeThrough) {
  bool settles = material == SCENE3D_MATERIAL_LEAVES && m->vertCount > 0;
  uint32_t i;
  for (i = 0; i < m->vertCount; i++) {
    Scene3dVertex *v = &m->verts[i];
    float sway = leafSway(v->pos[1]);
    float length = sqrtf(v->normal[0] * v->normal[0] +
                         v->normal[1] * v->normal[1] +
                         v->normal[2] * v->normal[2]);
    bool named = SCENE3D_VERTEX_NAMED(v);
    if (named) {
      float was = SCENE3D_VERTEX_MATERIAL(v->tag[0]);
      if (was == SCENE3D_MATERIAL_LEAVES ||
          was == SCENE3D_MATERIAL_LEAVES_FAR) {
        sway = v->tag[1];
        if (sway > SCENE3D_CARRY_NO_SHADOW - 0.5f) {
          sway -= SCENE3D_CARRY_NO_SHADOW;
        } else {
          settles = false;
        }
        if (sway > SCENE3D_CARRY_SPARE - 0.5f) sway -= SCENE3D_CARRY_SPARE;
        if (!(sway >= 0.0f)) sway = 0.0f;
        /* As high as a built-in tree's top carries (utCarry in
           scene3d_ground.c), under what marks a spare tree. */
        if (sway > 1.25f) sway = 1.25f;
        if (was != material) *swapped = true;
      } else {
        settles = false;
      }
    } else {
      settles = false;
    }
    /* Named in the tag, the normal's length says nothing: one that named
       the material is made a direction, and one of no length (an unlit
       part) is lit as if it faced up. A normal already in a tag is kept as
       it is. */
    if (length > 0.0f && !named) {
      v->normal[0] /= length;
      v->normal[1] /= length;
      v->normal[2] /= length;
    } else if (!(length > 0.0f)) {
      v->normal[0] = v->normal[2] = 0.0f;
      v->normal[1] = 1.0f;
    }
    v->tag[0] = material;
    v->tag[1] = sway;
    if (v->rgba[3] != 255) {
      v->rgba[3] = 255;
      *seeThrough = true;
    }
  }
  for (i = 0; settles && i < m->vertCount; i++) {
    m->verts[i].tag[1] += SCENE3D_CARRY_SETTLE;
  }
}

/* Takes SCENE3D_CARRY_SETTLE off every vertex of a whole tree that carries
 * it: one whose far crown is not its own shrinks into it to a point. */
static void treeUnsettle(Scene3dMesh *m) {
  uint32_t i;
  for (i = 0; i < m->vertCount; i++) {
    if (m->verts[i].tag[1] > SCENE3D_CARRY_SETTLE - 0.5f) {
      m->verts[i].tag[1] -= SCENE3D_CARRY_SETTLE;
    }
  }
}

float scene3dSkinTreeCover(const Scene3dMesh *m) {
  float lo[2], hi[2], area;
  int across, down, x, z;
  uint8_t *cell;
  uint32_t t, i, count = 0;

  if (m == NULL || m->vertCount == 0 || m->indexCount < 3) return 0.0f;
  lo[0] = hi[0] = m->verts[0].pos[0];
  lo[1] = hi[1] = m->verts[0].pos[2];
  for (i = 1; i < m->vertCount; i++) {
    const float *p = m->verts[i].pos;
    if (p[0] < lo[0]) lo[0] = p[0];
    if (p[0] > hi[0]) hi[0] = p[0];
    if (p[2] < lo[1]) lo[1] = p[2];
    if (p[2] > hi[1]) hi[1] = p[2];
  }
  for (i = 0; i < 2; i++) {
    if (!(lo[i] > -2.0f)) lo[i] = -2.0f;
    if (!(hi[i] < 2.0f)) hi[i] = 2.0f;
    if (hi[i] < lo[i]) return 0.0f;
  }
  across = (int)((hi[0] - lo[0]) / SCENE3D_SKIN_COVER_CELL) + 1;
  down = (int)((hi[1] - lo[1]) / SCENE3D_SKIN_COVER_CELL) + 1;
  cell = (uint8_t *)calloc((size_t)across * (size_t)down, 1);
  if (cell == NULL) return 0.0f;
  for (t = 0; t + 2 < m->indexCount; t += 3) {
    float ax, az, bx, bz, cx, cz, twice;
    int x0, x1, z0, z1;
    if (m->indices[t] >= m->vertCount || m->indices[t + 1] >= m->vertCount ||
        m->indices[t + 2] >= m->vertCount) {
      continue;
    }
    ax = m->verts[m->indices[t]].pos[0];
    az = m->verts[m->indices[t]].pos[2];
    bx = m->verts[m->indices[t + 1]].pos[0];
    bz = m->verts[m->indices[t + 1]].pos[2];
    cx = m->verts[m->indices[t + 2]].pos[0];
    cz = m->verts[m->indices[t + 2]].pos[2];
    twice = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
    /* A triangle seen edge on from above covers nothing. */
    if (twice == 0.0f) continue;
    x0 = (int)floorf((fminf(ax, fminf(bx, cx)) - lo[0]) /
                     SCENE3D_SKIN_COVER_CELL);
    x1 = (int)floorf((fmaxf(ax, fmaxf(bx, cx)) - lo[0]) /
                     SCENE3D_SKIN_COVER_CELL);
    z0 = (int)floorf((fminf(az, fminf(bz, cz)) - lo[1]) /
                     SCENE3D_SKIN_COVER_CELL);
    z1 = (int)floorf((fmaxf(az, fmaxf(bz, cz)) - lo[1]) /
                     SCENE3D_SKIN_COVER_CELL);
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 >= across) x1 = across - 1;
    if (z1 >= down) z1 = down - 1;
    for (z = z0; z <= z1; z++) {
      for (x = x0; x <= x1; x++) {
        /* The middle of the cell, inside the triangle whichever way it is
           wound. A cell already covered is not tested again. */
        float px, pz, e0, e1, e2;
        if (cell[(size_t)z * (size_t)across + (size_t)x] != 0) continue;
        px = lo[0] + ((float)x + 0.5f) * SCENE3D_SKIN_COVER_CELL;
        pz = lo[1] + ((float)z + 0.5f) * SCENE3D_SKIN_COVER_CELL;
        e0 = (bx - ax) * (pz - az) - (bz - az) * (px - ax);
        e1 = (cx - bx) * (pz - bz) - (cz - bz) * (px - bx);
        e2 = (ax - cx) * (pz - cz) - (az - cz) * (px - cx);
        if (twice < 0.0f) {
          e0 = -e0;
          e1 = -e1;
          e2 = -e2;
        }
        if (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) {
          cell[(size_t)z * (size_t)across + (size_t)x] = 1;
        }
      }
    }
  }
  for (i = 0; i < (uint32_t)across * (uint32_t)down; i++) count += cell[i];
  free(cell);
  area = (float)count * SCENE3D_SKIN_COVER_CELL * SCENE3D_SKIN_COVER_CELL;
  return area;
}

/* Appends the triangles of src whose three corners are all at or above y,
 * each vertex they use once, in the order they are first used. */
static bool appendAbove(Scene3dMesh *dst, const Scene3dMesh *src, float y) {
  uint32_t *at, t, k;
  bool ok = true;
  at = (uint32_t *)malloc(sizeof(uint32_t) * (src->vertCount + 1u));
  if (at == NULL) return false;
  for (k = 0; k < src->vertCount; k++) at[k] = UINT32_MAX;
  for (t = 0; ok && t + 2 < src->indexCount; t += 3) {
    const uint32_t *tri = &src->indices[t];
    if (tri[0] >= src->vertCount || tri[1] >= src->vertCount ||
        tri[2] >= src->vertCount || src->verts[tri[0]].pos[1] < y ||
        src->verts[tri[1]].pos[1] < y || src->verts[tri[2]].pos[1] < y) {
      continue;
    }
    ok = scene3dMeshReserve(dst, 3, 3);
    for (k = 0; ok && k < 3; k++) {
      if (at[tri[k]] == UINT32_MAX) {
        at[tri[k]] = dst->vertCount;
        dst->verts[dst->vertCount++] = src->verts[tri[k]];
      }
      dst->indices[dst->indexCount++] = at[tri[k]];
    }
  }
  free(at);
  return ok;
}

bool scene3dSkinTreeForms(Scene3dMesh *edge, Scene3dMesh *top,
                          const Scene3dMesh *crown, unsigned variant) {
  float foot, peak, widest = 0.0f, ring, trunk;
  uint32_t i;

  if (edge == NULL || top == NULL || crown == NULL) return false;
  scene3dMeshClear(edge);
  scene3dMeshClear(top);
  if (crown->vertCount == 0 || crown->indexCount < 3) return false;
  foot = peak = crown->verts[0].pos[1];
  for (i = 0; i < crown->vertCount; i++) {
    const float *p = crown->verts[i].pos;
    float out = p[0] * p[0] + p[2] * p[2];
    if (p[1] < foot) foot = p[1];
    if (p[1] > peak) peak = p[1];
    if (out > widest) widest = out;
  }

  /* The crown on a trunk that reaches as far into it as the built-in's
     reaches into the built-in crown. */
  trunk = SCENE3D_TREE_TRUNK_TOP * (foot / SCENE3D_TREE_CROWN_FOOT);
  if (trunk > foot + 0.75f * (peak - foot)) {
    trunk = foot + 0.75f * (peak - foot);
  }
  if (foot >= SCENE3D_SKIN_TREE_TRUNK_LEAST &&
      !scene3dModelTreeTrunk(edge, variant, trunk)) {
    return false;
  }
  if (!scene3dMeshAppend(edge, crown, NULL, NULL)) return false;

  /* The crown from the lowest point of its widest ring up. */
  ring = peak;
  for (i = 0; i < crown->vertCount; i++) {
    const float *p = crown->verts[i].pos;
    float out = p[0] * p[0] + p[2] * p[2];
    if (out >= widest * SCENE3D_SKIN_TREE_RING * SCENE3D_SKIN_TREE_RING &&
        p[1] < ring) {
      ring = p[1];
    }
  }
  if (!appendAbove(top, crown, ring)) return false;
  if (top->indexCount == 0 ||
      scene3dSkinTreeCover(top) <
          SCENE3D_SKIN_TREE_TOP_COVER * scene3dSkinTreeCover(crown)) {
    scene3dMeshClear(top);
    if (!scene3dMeshAppend(top, crown, NULL, NULL)) return false;
  }
  return true;
}

/* Whether the provider has the file, fetching its bytes. */
static bool treeFilePresent(Scene3dSkin *s, SkinFile *f) {
  if (f == NULL || f->state == FILE_MISSING) return false;
  if (f->state == FILE_BAD) return true;
  return fetch(s, f);
}

/* The two colours a tree's class parts are read in to find their shades. */
static const uint8_t kTreeWhite[4] = { 255, 255, 255, 255 };
static const uint8_t kTreeBlack[4] = { 0, 0, 0, 255 };

/* The palette a tree's class colours come from. */
static const Scene3dPalette *treePalette(const Scene3dSkin *s) {
  return s->havePalette ? &s->palette : &kScene3dPaletteBuiltIn;
}

/* The palette entry a tree's colour class takes, or -1 for none. */
static int treeClassEntry(int cls) {
  switch (cls) {
    case SCENE3D_PIECE_CLASS_LEAFDARK:
      return SCENE3D_PALI_LEAF_DARK;
    case SCENE3D_PIECE_CLASS_LEAF:
      return SCENE3D_PALI_LEAF;
    case SCENE3D_PIECE_CLASS_LEAFLIGHT:
      return SCENE3D_PALI_LEAF_LIGHT;
    case SCENE3D_PIECE_CLASS_WOOD:
      return SCENE3D_PALI_WOOD;
    case SCENE3D_PIECE_CLASS_WOODPALE:
      return SCENE3D_PALI_WOOD_PALE;
    default:
      return -1;
  }
}

/* Colours the parts of a tree read into m (scene3dGltfReadImage's vertices,
 * in its order) that are named for a tree's colour class: the class's
 * palette colour where white was read, moved towards white or black as the
 * part's shade was, times the part's own colour, as a building piece's
 * parts are coloured. False where memory ran out. */
static bool treeClassColours(Scene3dSkin *s, SkinFile *f, Scene3dMesh *m) {
  const Scene3dPalette *pal = treePalette(s);
  Scene3dMesh white, black;
  const char *why = NULL;
  bool ok;
  uint32_t i;
  scene3dMeshInit(&white);
  scene3dMeshInit(&black);
  ok = fetch(s, f) &&
       scene3dGltfReadRims(&white, f->data, f->size, kTreeWhite, &why) &&
       scene3dGltfReadRims(&black, f->data, f->size, kTreeBlack, &why);
  if (ok && white.vertCount == m->vertCount &&
      black.vertCount == m->vertCount) {
    for (i = 0; i < m->vertCount; i++) {
      int cls = (int)(white.verts[i].uv[1] + 0.5f) % 32, entry, c;
      if (white.verts[i].uv[1] < 0.5f) continue;
      entry = treeClassEntry(cls);
      if (entry < 0) continue;
      for (c = 0; c < 3; c++) {
        float w = (float)white.verts[i].rgba[c];
        float b = (float)black.verts[i].rgba[c];
        float v = (float)pal->colour[entry][c] * (w - b) / 255.0f + b;
        m->verts[i].rgba[c] =
            (uint8_t)(v >= 255.0f ? 255.0f : v < 0.0f ? 0.0f : v + 0.5f);
      }
    }
  }
  scene3dMeshFree(&white);
  scene3dMeshFree(&black);
  /* A file that does not read so is coloured as it is. */
  return true;
}

/* Whether a tree's file reads, is the right size, is within the triangles
 * its form may have and covers enough seen from above; with it, its model
 * in `into` as the forest plants it (treeVertices). Refused and told
 * otherwise. */
static bool treeFileReady(Scene3dSkin *s, SkinFile *f, bool crown,
                          Scene3dMesh *into) {
  char said[SKIN_SAID_SIZE];
  const Scene3dMesh *model;
  Scene3dMesh built;
  uint32_t tris, cap;
  float area, want;
  bool swapped = false, seeThrough = false, ok;

  if (!fileReady(s, f)) return false;
  model = fileMesh(s, f, NULL);
  if (model == NULL) return false;
  tris = model->indexCount / 3u;
  cap = crown ? SCENE3D_SKIN_TREE_CROWN_TRIS_MAX : SCENE3D_SKIN_TREE_TRIS_MAX;
  if (tris > cap) {
    snprintf(said, sizeof(said),
             "it has %u triangles, over the %u a tree's %s may have",
             (unsigned)tris, (unsigned)cap, crown ? "far crown" : "whole model");
    refuse(s, f, said);
    return false;
  }
  area = scene3dSkinTreeCover(model);
  scene3dMeshInit(&built);
  ok = scene3dGltfModelBuild(&built, f->what, f->param, NULL);
  want = ok ? scene3dSkinTreeCover(&built) : 0.0f;
  /* Or what the miniature look's fir of its variant covers, where that is
     less: a tree need cover no more than one of the built-in trees. */
  scene3dMeshClear(&built);
  if (ok && scene3dGroundFirTree(&built, f->param,
                                 crown ? 1 : 0, NULL)) {
    float fir = scene3dSkinTreeCover(&built);
    if (fir > 0.0f && fir < want) want = fir;
  }
  scene3dMeshFree(&built);
  if (!ok) {
    refuse(s, f, "there is no such built-in model");
    return false;
  }
  if (area < SCENE3D_SKIN_TREE_COVER_LEAST * want) {
    snprintf(said, sizeof(said),
             "seen from above it covers %.0f%% of what the built-in covers, "
             "under the %.0f%% a tree must so that a forest still hides what "
             "is in it",
             want > 0.0f ? (double)(100.0f * area / want) : 0.0,
             (double)(100.0f * SCENE3D_SKIN_TREE_COVER_LEAST));
    refuse(s, f, said);
    return false;
  }
  scene3dMeshClear(into);
  if (!scene3dMeshAppend(into, model, NULL, NULL) ||
      !treeClassColours(s, f, into)) {
    refuse(s, f, "out of memory");
    return false;
  }
  treeVertices(into,
               crown ? SCENE3D_MATERIAL_LEAVES_FAR : SCENE3D_MATERIAL_LEAVES,
               &swapped, &seeThrough);
  if (swapped) {
    remark(s, f, REMARK_SWAPPED,
           crown ? "its parts named leaves are taken as leaves_far: every "
                   "part of a far crown is"
                 : "its parts named leaves_far are taken as leaves: every "
                   "part of a whole tree is");
  }
  if (seeThrough) {
    remark(s, f, REMARK_SEE_THROUGH,
           "its see-through vertices are drawn solid, so that a forest never "
           "shows what is in it");
  }
  return true;
}

/* The top form of a tree whose whole tree settles into its far crown
 * (SCENE3D_CARRY_SETTLE): the crown without its wood, the parts named for
 * the wood and woodpale colour classes, since the ground stands it on a
 * roof's rim as well as in a roof's middle and nothing stands under a roof.
 * A crown with no such parts is its own top. Other trees keep the top
 * scene3dSkinTreeForms made. False where memory ran out. */
static bool treeSettledTop(Scene3dSkin *s, SkinTree *t) {
  const Scene3dMesh *crown = &t->form[FORM_CROWN];
  Scene3dMesh *top = &t->form[FORM_TOP], white;
  SkinFile *f = t->crown != NULL ? t->crown : t->whole;
  const char *why = NULL;
  uint8_t *wood = NULL;
  uint32_t i, k, kept = 0;
  bool ok;
  if (t->form[FORM_WHOLE].vertCount == 0 ||
      t->form[FORM_WHOLE].verts[0].tag[1] < SCENE3D_CARRY_SETTLE - 0.5f) {
    return true;
  }
  scene3dMeshClear(top);
  if (!scene3dMeshAppend(top, crown, NULL, NULL)) return false;
  scene3dMeshInit(&white);
  if (f != NULL && fetch(s, f) &&
      scene3dGltfReadRims(&white, f->data, f->size, kTreeWhite, &why) &&
      white.vertCount == top->vertCount) {
    wood = (uint8_t *)calloc(top->vertCount + 1u, 1);
  }
  for (i = 0; wood != NULL && i < top->vertCount; i++) {
    int cls = (int)(white.verts[i].uv[1] + 0.5f) % 32;
    wood[i] = white.verts[i].uv[1] >= 0.5f &&
              (cls == SCENE3D_PIECE_CLASS_WOOD ||
               cls == SCENE3D_PIECE_CLASS_WOODPALE);
  }
  /* The triangles with a corner that is not wood, in their order. */
  for (k = 0; wood != NULL && k + 2 < top->indexCount; k += 3) {
    const uint32_t *tri = &top->indices[k];
    if (tri[0] < top->vertCount && tri[1] < top->vertCount &&
        tri[2] < top->vertCount && wood[tri[0]] && wood[tri[1]] &&
        wood[tri[2]]) {
      continue;
    }
    memmove(&top->indices[kept], tri, 3 * sizeof(uint32_t));
    kept += 3;
  }
  if (wood != NULL) top->indexCount = kept;
  ok = top->indexCount >= 3;
  if (!ok) {
    /* All wood: the crown as it is. */
    scene3dMeshClear(top);
    ok = scene3dMeshAppend(top, crown, NULL, NULL);
  }
  free(wood);
  scene3dMeshFree(&white);
  return ok;
}

/* Whether two files carry the very same image. */
static bool sameImage(Scene3dSkin *s, SkinFile *a, SkinFile *b) {
  if (a->imageId == 0 || b->imageId == 0 || a->imageW != b->imageW ||
      a->imageH != b->imageH) {
    return false;
  }
  /* The same maps too: the two blocks are then the same length, and one
     with maps is never taken for one without. */
  if (a->hasNormal != b->hasNormal || a->hasFinish != b->hasFinish ||
      a->normalScale != b->normalScale) {
    return false;
  }
  if (!imageReady(s, a) || !imageReady(s, b) || a->image == NULL ||
      b->image == NULL) {
    return false;
  }
  return memcmp(a->image, b->image, imageBytes(a)) == 0;
}

static void treesForget(Scene3dSkin *s) {
  int i, k;
  for (i = 0; i < SCENE3D_TREE_SLOTS; i++) {
    for (k = 0; k < FORMS; k++) scene3dMeshClear(&s->tree[i].form[k]);
    s->tree[i].whole = s->tree[i].crown = NULL;
    s->tree[i].crownTextured = false;
  }
  s->treeCount = SCENE3D_TREE_VARIANTS;
  s->treeGiven = 0u;
}

/* A far crown for a tree whose tree_<n>_far.glb is missing or refused: its
 * whole tree, where it is within SCENE3D_SKIN_TREE_CROWN_FROM_WHOLE
 * triangles, and the built-in far crown of its variant otherwise, which the
 * whole tree then shrinks into to a point. */
static bool treeCrownFallback(Scene3dSkin *s, SkinTree *t, int slot) {
  Scene3dMesh *crown = &t->form[FORM_CROWN];
  Scene3dMesh *whole = &t->form[FORM_WHOLE];
  bool swapped = false, seeThrough = false;
  scene3dMeshClear(crown);
  if (whole->indexCount / 3u <= SCENE3D_SKIN_TREE_CROWN_FROM_WHOLE) {
    if (!scene3dMeshAppend(crown, whole, NULL, NULL)) return false;
  } else if (!scene3dGltfModelBuild(crown, SCENE3D_GLTF_TREE_FAR, slot,
                                    NULL)) {
    return false;
  } else {
    treeUnsettle(whole);
  }
  (void)s;
  treeVertices(crown, SCENE3D_MATERIAL_LEAVES_FAR, &swapped, &seeThrough);
  return true;
}

/* Which of the skin's trees there are: found out the first time it is wanted
 * and remembered until a drop. Each variant is the skin's where its whole
 * tree reads and passes the rules, and built in otherwise; true where any is
 * the skin's. */
static bool treesReady(Scene3dSkin *s) {
  char said[SKIN_SAID_SIZE];
  int v, k, highest = 0;

  if (s->treeState != TREES_UNASKED) return s->treeState == TREES_SKIN;
  s->treeState = TREES_BUILT_IN;
  treesForget(s);
  if (!s->haveProvider) return false;
  for (v = 0; v < SCENE3D_TREE_SLOTS; v++) {
    SkinFile *whole = findFile(s, SCENE3D_MODEL_TREE, v);
    SkinFile *crown = findFile(s, SCENE3D_GLTF_TREE_FAR, v);
    SkinTree *t = &s->tree[v];
    bool haveCrown = treeFilePresent(s, crown);
    if (!treeFilePresent(s, whole)) {
      if (haveCrown) {
        snprintf(said, sizeof(said), "there is no %s beside it; variant %d "
                 "is drawn built in", whole != NULL ? whole->name : "whole tree",
                 v);
        /* Told as it is, with nothing added for a far crown. */
        if (!crown->noted) {
          crown->noted = true;
          tell(s, crown->name, said);
        }
        refuse(s, crown, said);
      }
      continue;
    }
    /* A whole tree that is refused leaves its variant built in, and its
       file is told why. */
    if (!treeFileReady(s, whole, false, &t->form[FORM_WHOLE])) {
      scene3dMeshClear(&t->form[FORM_WHOLE]);
      continue;
    }
    t->whole = whole;
    t->crown = NULL;
    if (haveCrown &&
        treeFileReady(s, crown, true, &t->form[FORM_CROWN])) {
      t->crown = crown;
    } else if (!treeCrownFallback(s, t, v)) {
      refuse(s, whole, "out of memory");
      for (k = 0; k < FORMS; k++) scene3dMeshClear(&t->form[k]);
      t->whole = NULL;
      continue;
    }
    if (!scene3dSkinTreeForms(&t->form[FORM_EDGE], &t->form[FORM_TOP],
                              &t->form[FORM_CROWN], (unsigned)v) ||
        !treeSettledTop(s, t)) {
      refuse(s, whole, "out of memory");
      for (k = 0; k < FORMS; k++) scene3dMeshClear(&t->form[k]);
      t->whole = t->crown = NULL;
      continue;
    }
    /* The crown's forms are drawn in one draw with the whole tree, so with
       its image or none. */
    t->crownTextured = t->crown != NULL && sameImage(s, whole, t->crown);
    if (!t->crownTextured) {
      for (k = FORM_CROWN; k < FORMS; k++) stripUv(&t->form[k], 0);
      if (t->crown != NULL && t->crown->imageId != 0) {
        noteUnused(s, t->crown, "a far crown is drawn with its whole tree's "
                                "image, and in its vertex colours where the "
                                "whole tree has another image or none");
      }
    }
    s->treeGiven |= 1u << v;
    highest = v + 1;
  }
  if (s->treeGiven == 0u) return false;
  s->treeCount = highest > SCENE3D_TREE_VARIANTS ? highest
                                                 : SCENE3D_TREE_VARIANTS;
  s->treeState = TREES_SKIN;
  for (v = 0; v < SCENE3D_TREE_SLOTS; v++) {
    SkinTree *t = &s->tree[v];
    if (t->whole == NULL) continue;
    noteUsed(s, t->whole);
    if (t->crown != NULL) noteUsed(s, t->crown);
    /* What the forest plants is kept, and neither the models as read nor
       the bytes are needed again, unless the image has to be decoded
       again. */
    meshForget(s, t->whole);
    fileRelease(s, t->whole);
    if (t->crown != NULL) {
      meshForget(s, t->crown);
      fileRelease(s, t->crown);
    }
  }
  return true;
}

/* A tree in one of its forms: the skin's variant `param` where the skin
 * gives it; false for one it does not, which is built in. *from is the whole
 * tree's file where the form is drawn with its image, and NULL where it has
 * none. */
static bool treeFromFile(Scene3dSkin *s, Scene3dMesh *out, int form, int param,
                         SkinFile **from) {
  const SkinTree *t;
  if (!treesReady(s) || param < 0 || param >= SCENE3D_TREE_SLOTS ||
      (s->treeGiven & (1u << param)) == 0u) {
    return false;
  }
  t = &s->tree[param];
  if (!scene3dMeshAppend(out, &t->form[form], NULL, NULL)) return false;
  *from = form == FORM_WHOLE || t->crownTextured ? t->whole : NULL;
  return true;
}

bool scene3dSkinTrees(Scene3dSkin *s, int *variants) {
  bool ready = s != NULL && s->haveProvider && treesReady(s);
  if (variants != NULL) *variants = ready ? s->treeCount : 0;
  return ready;
}

int scene3dSkinTreeSlots(Scene3dSkin *s, uint32_t *given) {
  bool ready = s != NULL && s->haveProvider && treesReady(s);
  if (given != NULL) *given = ready ? s->treeGiven : 0u;
  return ready ? s->treeCount : SCENE3D_TREE_VARIANTS;
}

void scene3dSkinSetPalette(Scene3dSkin *s, const Scene3dPalette *palette) {
  bool now = palette != NULL;
  if (s == NULL) return;
  if (now == s->havePalette &&
      (!now || memcmp(&s->palette, palette, sizeof(*palette)) == 0)) {
    return;
  }
  s->havePalette = now;
  if (now) s->palette = *palette;
  /* The trees' class parts are coloured as they are read. */
  treesForget(s);
  s->treeState = TREES_UNASKED;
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
  s->boatDeck = SCENE3D_BOAT_DECK_HEIGHT;
  scene3dMeshInit(&s->read);
  scene3dMeshInit(&s->part);
  for (i = 0; i < SCENE3D_TREE_SLOTS; i++) {
    int k;
    for (k = 0; k < FORMS; k++) scene3dMeshInit(&s->tree[i].form[k]);
  }
  s->treeCount = SCENE3D_TREE_VARIANTS;
  count = scene3dGltfModels(list, SCENE3D_GLTF_MODELS_MAX);
  if (count > SCENE3D_GLTF_MODELS_MAX) count = SCENE3D_GLTF_MODELS_MAX;
  for (i = 0; i < count && s->fileCount < SKIN_FILES_MAX; i++) {
    const Scene3dGltfModel *m = &list[i];
    SkinFile *f;
    /* The skin set: the models, and of the forms of a tree the whole tree
     * and its far crown. */
    if (m->all || m->what < 0 ||
        (m->what >= (int)SCENE3D_MODEL_COUNT &&
         m->what != SCENE3D_GLTF_TREE_FAR)) {
      continue;
    }
    f = &s->file[s->fileCount++];
    snprintf(f->name, sizeof(f->name), "%s%s.glb", SCENE3D_SKIN_FOLDER,
             m->name);
    f->what = m->what;
    f->param = m->param;
    f->tree = treeForm(m->what) >= 0;
    f->burst = m->what == (int)SCENE3D_MODEL_EXPLOSION;
    f->gull = m->what == (int)SCENE3D_MODEL_BIRD &&
              m->param == SCENE3D_BIRD_GULL_REST;
    f->duck = m->what == (int)SCENE3D_MODEL_BIRD &&
              (m->param == SCENE3D_BIRD_DUCK_REST ||
               m->param == SCENE3D_BIRD_SITTING);
  }
  free(list);
  /* The trees past the built-in four, which the model list does not name. */
  for (i = SCENE3D_TREE_VARIANTS; i < SCENE3D_TREE_SLOTS; i++) {
    int k;
    for (k = 0; k < 2 && s->fileCount < SKIN_FILES_MAX; k++) {
      SkinFile *f = &s->file[s->fileCount++];
      snprintf(f->name, sizeof(f->name), "%stree_%d%s.glb", SCENE3D_SKIN_FOLDER,
               i, k == 0 ? "" : "_far");
      f->what = k == 0 ? (int)SCENE3D_MODEL_TREE : SCENE3D_GLTF_TREE_FAR;
      f->param = i;
      f->tree = true;
    }
  }
  /* The building pieces, each variant a file of its own. */
  for (i = 0; i < SCENE3D_PIECES * SCENE3D_PIECE_VARIANTS &&
              s->fileCount < SKIN_FILES_MAX;
       i++) {
    SkinFile *f = &s->file[s->fileCount];
    if (!scene3dPieceFile(i / SCENE3D_PIECE_VARIANTS,
                          i % SCENE3D_PIECE_VARIANTS, f->name,
                          (int)sizeof(f->name))) {
      continue;
    }
    s->fileCount++;
    f->what = SCENE3D_GLTF_PIECE;
    f->param = i;
    f->piece = true;
  }
  return s;
}

/* Lets go of the provider, handing its ctx back where the skin owns it. */
static void providerRelease(Scene3dSkin *s) {
  if (s->haveProvider && s->provider.drop != NULL) {
    s->provider.drop(s->provider.ctx);
  }
  memset(&s->provider, 0, sizeof(s->provider));
  s->haveProvider = false;
}

void scene3dSkinDestroy(Scene3dSkin *s) {
  int i;
  if (s == NULL) return;
  scene3dSkinDrop(s);
  providerRelease(s);
  scene3dMeshFree(&s->read);
  scene3dMeshFree(&s->part);
  for (i = 0; i < SCENE3D_TREE_SLOTS; i++) {
    int k;
    for (k = 0; k < FORMS; k++) scene3dMeshFree(&s->tree[i].form[k]);
  }
  free(s);
}

void scene3dSkinSetProvider(Scene3dSkin *s, const Scene3dSkinProvider *p) {
  if (s == NULL) return;
  scene3dSkinDrop(s);
  providerRelease(s);
  if (p != NULL && p->fetch != NULL) {
    s->provider = *p;
    s->haveProvider = true;
  } else if (p != NULL && p->drop != NULL) {
    /* Nothing to read from: its ctx is handed back at once. */
    p->drop(p->ctx);
  }
}

bool scene3dSkinHasProvider(const Scene3dSkin *s) {
  return s != NULL && s->haveProvider;
}

void scene3dSkinSetBoatDeck(Scene3dSkin *s, float deck) {
  if (s == NULL || deck == s->boatDeck) return;
  s->boatDeck = deck;
  /* The tank stands somewhere else on the boat, so the two are put together
   * and measured again, and the provider told again of what came of it. */
  s->composed = FILE_UNASKED;
  s->composedNoted = false;
}

float scene3dSkinBoatDeck(const Scene3dSkin *s) {
  return s != NULL ? s->boatDeck : SCENE3D_BOAT_DECK_HEIGHT;
}

float scene3dSkinTopRest(Scene3dSkin *s, bool full) {
  static const uint8_t kAny[4] = { 255, 255, 255, 255 };
  Scene3dMesh m;
  Scene3dSkinImage image;
  float lo[3], hi[3], rest = 0.0f;
  scene3dMeshInit(&m);
  if (scene3dSkinBuildImage(s, &m, SCENE3D_MODEL_WRECK,
                            scene3dModelFullParam(SCENE3D_MODEL_WRECK,
                                                  SCENE3D_WRECK_TOP, full),
                            kAny, &image) != SCENE3D_SKIN_FAILED &&
      scene3dMeshBounds(&m, lo, hi)) {
    rest = 0.5f * (hi[1] - lo[1]);
  }
  scene3dMeshFree(&m);
  return rest;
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
    f->imageHash = 0;
    f->imageW = f->imageH = 0;
    f->hasNormal = f->hasFinish = false;
    f->normalScale = 1.0f;
    f->used = 0;
    f->remarked = 0;
  }
  treesForget(s);
  s->treeState = TREES_UNASKED;
  s->burstState = BURSTS_UNASKED;
  s->duckState = DUCKS_UNASKED;
  meshForget(s, NULL);
  s->held = 0;
  s->meshHeld = 0;
  s->clock = 0;
  s->composed = FILE_UNASKED;
  s->composedNoted = false;
  s->warmed = false;
}

int scene3dSkinFileCount(const Scene3dSkin *s) {
  return s != NULL && s->haveProvider ? s->fileCount : 0;
}

void scene3dSkinWarmFile(Scene3dSkin *s, int index) {
  if (s == NULL || !s->haveProvider || index < 0 || index >= s->fileCount) {
    return;
  }
  /* Past three quarters of the cap, files read now would only push out
     others: the rest are read when they are first used. */
  if (s->held < s->cap / 4u * 3u) {
    (void)fileReady(s, &s->file[index]);
  }
  if (index == s->fileCount - 1) {
    s->warmed = true;
  }
}

bool scene3dSkinWarmed(const Scene3dSkin *s) {
  return s == NULL || !s->haveProvider || s->warmed;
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

/* ---- building pieces ---- */

static const uint8_t kWhite[4] = { 255, 255, 255, 255 };
static const uint8_t kBlack[4] = { 0, 0, 0, 255 };

/* A piece's file read with its team parts in black and its rims marked
 * (scene3dGltfReadRims), appended to out. */
static bool pieceRefFromFile(Scene3dSkin *s, SkinFile *f, Scene3dMesh *out) {
  const char *why = NULL;
  if (!fileReady(s, f) || !fetch(s, f)) return false;
  f->used = ++s->clock;
  if (!scene3dGltfReadRims(&s->read, f->data, f->size, kBlack, &why)) {
    refuse(s, f, why);
    return false;
  }
  settle(s, f);
  return scene3dMeshAppend(out, &s->read, NULL, NULL);
}

void scene3dSkinPieces(Scene3dSkin *s, Scene3dPieceSet *out) {
  int p, v;
  if (out == NULL) return;
  memset(out, 0, sizeof(*out));
  if (s == NULL || !s->haveProvider) return;
  for (p = 0; p < SCENE3D_PIECES; p++) {
    for (v = 0; v < SCENE3D_PIECE_VARIANTS; v++) {
      SkinFile *f = findFile(s, SCENE3D_GLTF_PIECE,
                             p * SCENE3D_PIECE_VARIANTS + v);
      if (!fileReady(s, f)) break;
      noteUsed(s, f);
    }
    out->variants[p] = (uint8_t)v;
  }
}

/* Hands over f's image and maps, which imageReady has. */
static void imageGive(Scene3dSkinImage *image, const SkinFile *f) {
  size_t plane = (size_t)f->imageW * (size_t)f->imageH * 4u;
  image->rgba = f->image;
  image->width = f->imageW;
  image->height = f->imageH;
  image->id = f->imageId;
  image->normal = f->hasNormal ? f->image + plane : NULL;
  image->finish =
      f->hasFinish ? f->image + plane * (f->hasNormal ? 2u : 1u) : NULL;
  image->normalScale = f->normalScale;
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
  switch ((int)kind) {
    case SCENE3D_MODEL_TANK:
      /* A skin's tank is the same at every quality: the built-in's fuller
       * param (SCENE3D_MODEL_FULL) is its lean. */
      ok = tankFromFile(s, out, scene3dModelPlainParam(kind, param), colour,
                        &from);
      break;
    case SCENE3D_MODEL_TANK_BOAT:
      ok = tankBoatFromFile(s, out, colour, &from);
      break;
    case SCENE3D_MODEL_PILL: {
      /* As the tank: a skin's pillbox is its file for the damage, at every
       * quality. */
      int damage = scene3dModelPlainParam(kind, param);
      ok = damage >= 0 && damage <= SCENE3D_PILL_DAMAGE_MAX &&
           pillFromFile(s, out, damage, colour, &from);
      break;
    }
    case SCENE3D_MODEL_BUILDER: {
      /* A pose out of range is standing, as the built-in has it. */
      int pose = scene3dModelPlainParam(kind, param);
      if (pose < 0 || pose >= SCENE3D_BUILDER_POSES) {
        pose = SCENE3D_BUILDER_STAND;
      }
      ok = fromFile(s, findFile(s, kind, pose), out, colour, &from);
      break;
    }
    case SCENE3D_MODEL_EXPLOSION:
      ok = burstFromFile(s, out, param, colour, &from);
      break;
    case SCENE3D_MODEL_BIRD:
      /* The forest's bird, the gull and the ducks, each from its own file;
       * one the skin does not give is the built-in's, which the view draws
       * only for a skin with nothing in 3d/ (scene3dSkinWaterBirds). */
      ok = birdFromFile(s, out, param, colour, &from);
      break;
    case SCENE3D_MODEL_BUILDER_CHUTE: {
      /* The empty craft rising away: builder_lander.glb, or the skin's
       * builder_chute.glb with none, faded as it goes. */
      int p = scene3dModelPlainParam(kind, param);
      if (p >= SCENE3D_LANDER && p < SCENE3D_LANDER + SCENE3D_LANDER_FADES) {
        SkinFile *f = findFile(s, kind, SCENE3D_LANDER);
        if (!fileReady(s, f)) f = findFile(s, kind, 0);
        ok = fromFile(s, f, out, colour, &from);
        if (ok) {
          scene3dModelFadeFrom(out, verts,
                               scene3dModelLanderAlpha(p - SCENE3D_LANDER));
        }
      } else {
        ok = fromFile(s, findFile(s, kind, 0), out, colour, &from);
      }
      break;
    }
    case SCENE3D_MODEL_WRECK: {
      /* One file, whole or broken in two: cut across here as it is built,
       * once for each half. A half with nothing in it is the built-in's. */
      int part = scene3dModelPlainParam(kind, param);
      ok = fromFile(s, findFile(s, kind, 0), out, colour, &from) &&
           scene3dModelWreckSplit(out, verts, indices, part);
      break;
    }
    case SCENE3D_MODEL_BOAT:
    case SCENE3D_MODEL_BASE:
    case SCENE3D_MODEL_MINE:
    case SCENE3D_MODEL_SHELL:
      /* Models that take no param. */
      ok = fromFile(s, findFile(s, kind, 0), out, colour, &from);
      break;
    case SCENE3D_MODEL_TREE:
    case SCENE3D_GLTF_TREE_FAR:
    case SCENE3D_GLTF_TREE_FAR_TRUNK:
    case SCENE3D_GLTF_TREE_TOP:
      ok = treeFromFile(s, out, treeForm((int)kind), param, &from);
      break;
    case SCENE3D_GLTF_PIECE:
      ok = fromFile(s, findFile(s, SCENE3D_GLTF_PIECE, param), out, kWhite,
                    &from);
      break;
    case SCENE3D_GLTF_PIECE_REF:
      /* Measured and never drawn: no image. */
      if (pieceRefFromFile(s, findFile(s, SCENE3D_GLTF_PIECE, param), out)) {
        return SCENE3D_SKIN_SKIN;
      }
      break;
    default:
      break;
  }
  if (ok) {
    /* Wings beat on a bird alone. */
    if ((int)kind != (int)SCENE3D_MODEL_BIRD) wingsDrawn(out, verts);
    if (image != NULL && from != NULL && imageReady(s, from)) {
      imageGive(image, from);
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
    imageGive(image, f);
    return true;
  }
  return false;
}

bool scene3dSkinBuildModel(void *ctx, Scene3dMesh *out, int kind, int param,
                           const uint8_t colour[4], unsigned *image) {
  Scene3dSkinImage got;
  bool ok;
  if (image != NULL) *image = 0;
  if (kind < 0 || (kind >= (int)SCENE3D_MODEL_COUNT && treeForm(kind) < 0 &&
                   kind != SCENE3D_GLTF_PIECE &&
                   kind != SCENE3D_GLTF_PIECE_REF)) {
    return false;
  }
  ok = scene3dSkinBuildImage((Scene3dSkin *)ctx, out, (Scene3dModelKind)kind,
                             param, colour, image != NULL ? &got : NULL) !=
       SCENE3D_SKIN_FAILED;
  if (ok && image != NULL) *image = got.id;
  return ok;
}

bool scene3dSkinBuildModelFull(void *ctx, Scene3dMesh *out, int kind,
                               int param, const uint8_t colour[4],
                               unsigned *image) {
  if (kind >= 0 && kind < (int)SCENE3D_MODEL_COUNT) {
    param = scene3dModelFullParam((Scene3dModelKind)kind, param, true);
  }
  return scene3dSkinBuildModel(ctx, out, kind, param, colour, image);
}

/* ---- ground images ---- */

static void groundEmpty(Scene3dSkinGround *ground) {
  int i;
  ground->count = 0;
  ground->side = 0;
  ground->rgba = NULL;
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) ground->layer[i] = -1;
}

void scene3dSkinGroundFree(Scene3dSkinGround *ground) {
  if (ground == NULL) return;
  free(ground->rgba);
  groundEmpty(ground);
}

const char *scene3dSkinGroundRefusal(int width, int height) {
  if (width != height) return "the image is not square";
  if (width < SCENE3D_SKIN_GROUND_SIDE_LEAST) {
    return "the image is under 16 pixels across";
  }
  if (width > SCENE3D_GLTF_IMAGE_SIDE_MAX) {
    return "the image is over the size limit in pixels";
  }
  if ((width & (width - 1)) != 0) {
    return "the image's width is not a power of two";
  }
  return NULL;
}

/* Halves a square image `side` pixels across: each pixel of dst the mean of
 * two by two of src. */
static void groundHalve(uint8_t *dst, const uint8_t *src, int side) {
  int half = side / 2, x, y, c;
  for (y = 0; y < half; y++) {
    for (x = 0; x < half; x++) {
      const uint8_t *a = &src[((size_t)(y * 2) * (size_t)side + (size_t)(x * 2)) * 4];
      const uint8_t *b = a + (size_t)side * 4;
      uint8_t *out = &dst[((size_t)y * (size_t)half + (size_t)x) * 4];
      for (c = 0; c < 4; c++) {
        out[c] = (uint8_t)(((unsigned)a[c] + a[c + 4] + b[c] + b[c + 4] + 2u) / 4u);
      }
    }
  }
}

/* Spreads a square image `from` pixels across over `to`, more, as the image
 * repeats: each new pixel the four of the image nearest it, mixed by how
 * near, so the copy repeats with no seam as the image does. Both sides are
 * powers of two. */
static void groundSpread(uint8_t *dst, int to, const uint8_t *src, int from) {
  float step = (float)from / (float)to;
  int x, y, c;
  for (y = 0; y < to; y++) {
    float fy = ((float)y + 0.5f) * step - 0.5f;
    int y0 = (int)floorf(fy);
    float ty = fy - (float)y0;
    int ya = y0 & (from - 1), yb = (y0 + 1) & (from - 1);
    for (x = 0; x < to; x++) {
      float fx = ((float)x + 0.5f) * step - 0.5f;
      int x0 = (int)floorf(fx);
      float tx = fx - (float)x0;
      int xa = x0 & (from - 1), xb = (x0 + 1) & (from - 1);
      const uint8_t *p00 = &src[((size_t)ya * (size_t)from + (size_t)xa) * 4];
      const uint8_t *p10 = &src[((size_t)ya * (size_t)from + (size_t)xb) * 4];
      const uint8_t *p01 = &src[((size_t)yb * (size_t)from + (size_t)xa) * 4];
      const uint8_t *p11 = &src[((size_t)yb * (size_t)from + (size_t)xb) * 4];
      uint8_t *out = &dst[((size_t)y * (size_t)to + (size_t)x) * 4];
      for (c = 0; c < 4; c++) {
        float top = (float)p00[c] + ((float)p10[c] - (float)p00[c]) * tx;
        float low = (float)p01[c] + ((float)p11[c] - (float)p01[c]) * tx;
        out[c] = (uint8_t)(top + (low - top) * ty + 0.5f);
      }
    }
  }
}

/* The bytes groundResize needs in spare for an image `from` pixels across:
 * a quarter of the image for the first halving, and a sixteenth for the
 * second. */
static size_t groundSpareBytes(int from) {
  size_t quarter = (size_t)from * (size_t)from;
  return quarter + quarter / 4u;
}

/* An image `from` pixels across brought to `to` into dst, through spare,
 * groundSpareBytes(from) bytes, where it is halved more than once. */
static void groundResize(uint8_t *dst, int to, const uint8_t *src, int from,
                         uint8_t *spare) {
  if (from == to) {
    memcpy(dst, src, (size_t)to * (size_t)to * 4u);
  } else if (from < to) {
    groundSpread(dst, to, src, from);
  } else {
    /* Every halving but the last into one of the two parts of spare in
     * turn, each part large enough for the first halving it takes; the
     * last into dst, which holds only the final size. */
    uint8_t *part[2];
    const uint8_t *at = src;
    int side = from, k = 0;
    part[0] = spare;
    part[1] = spare + (size_t)from * (size_t)from;
    while (side / 2 > to) {
      groundHalve(part[k], at, side);
      at = part[k];
      k ^= 1;
      side /= 2;
    }
    groundHalve(dst, at, side);
  }
}

bool scene3dSkinGroundFit(const uint8_t *const images[SCENE3D_SURFACE_COUNT],
                          const int side[SCENE3D_SURFACE_COUNT], size_t cap,
                          Scene3dSkinGround *out) {
  uint8_t *spare = NULL;
  size_t each;
  int count = 0, most = 0, target, i, n = 0;

  if (out == NULL) return false;
  groundEmpty(out);
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    if (images[i] == NULL ||
        scene3dSkinGroundRefusal(side[i], side[i]) != NULL) {
      continue;
    }
    count++;
    if (side[i] > most) most = side[i];
  }
  if (count == 0) return true;
  target = most > SCENE3D_SKIN_GROUND_SIDE_MAX ? SCENE3D_SKIN_GROUND_SIDE_MAX
                                               : most;
  while (target > SCENE3D_SKIN_GROUND_SIDE_LEAST &&
         (size_t)count * (size_t)target * (size_t)target * 4u > cap) {
    target /= 2;
  }
  each = (size_t)target * (size_t)target * 4u;
  /* Not even at the least size: nothing is taken. */
  if ((size_t)count * each > cap) return true;
  out->rgba = (uint8_t *)malloc((size_t)count * each);
  if (most > target) {
    spare = (uint8_t *)malloc(groundSpareBytes(most));
  }
  if (out->rgba == NULL || (most > target && spare == NULL)) {
    free(spare);
    scene3dSkinGroundFree(out);
    return false;
  }
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    uint8_t *dst;
    size_t p;
    if (images[i] == NULL ||
        scene3dSkinGroundRefusal(side[i], side[i]) != NULL) {
      continue;
    }
    dst = out->rgba + (size_t)n * each;
    groundResize(dst, target, images[i], side[i], spare);
    for (p = 3; p < each; p += 4) dst[p] = 255;
    out->layer[i] = n++;
  }
  free(spare);
  out->count = count;
  out->side = target;
  return true;
}

bool scene3dSkinGround(Scene3dSkin *s, Scene3dSkinGround *out) {
  static const char *const kKinds[2] = { ".png", ".jpg" };
  uint8_t *pixels[SCENE3D_SURFACE_COUNT];
  const uint8_t *images[SCENE3D_SURFACE_COUNT];
  int side[SCENE3D_SURFACE_COUNT], from[SCENE3D_SURFACE_COUNT];
  char names[SCENE3D_SURFACE_COUNT][SKIN_NAME_SIZE];
  bool ok = true;
  int i, k;

  if (out == NULL) return false;
  groundEmpty(out);
  if (s == NULL || !s->haveProvider) return true;
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    Scene3dGltfImage image;
    uint8_t *data = NULL;
    size_t size = 0;
    const char *why = NULL;
    bool found = false;

    pixels[i] = NULL;
    images[i] = NULL;
    side[i] = from[i] = 0;
    names[i][0] = '\0';
    for (k = 0; k < 2 && !found; k++) {
      snprintf(names[i], sizeof(names[i]), "%sground_%s%s",
               SCENE3D_SKIN_FOLDER, scene3dGroundSurfaceName(i), kKinds[k]);
      found = s->provider.fetch(s->provider.ctx, names[i], &data, &size);
    }
    if (!found) {
      names[i][0] = '\0';
      continue;
    }
    if (!scene3dGltfDecodeImage(data, size, &image, true, &why)) {
      free(data);
      if (s->provider.image != NULL) {
        s->provider.image(s->provider.ctx, names[i], why);
      }
      continue;
    }
    free(data);
    why = scene3dSkinGroundRefusal(image.width, image.height);
    if (why != NULL) {
      scene3dGltfImageFree(&image);
      if (s->provider.image != NULL) {
        s->provider.image(s->provider.ctx, names[i], why);
      }
      continue;
    }
    from[i] = image.width;
    /* Brought down to the most that is drawn at once, so that images of the
     * largest size for every surface are never held together. */
    while (image.width > SCENE3D_SKIN_GROUND_SIDE_MAX) {
      int half = image.width / 2;
      uint8_t *smaller = (uint8_t *)malloc((size_t)half * (size_t)half * 4u);
      if (smaller == NULL) {
        ok = false;
        break;
      }
      groundHalve(smaller, image.rgba, image.width);
      free(image.rgba);
      image.rgba = smaller;
      image.width = image.height = half;
    }
    if (!ok) {
      scene3dGltfImageFree(&image);
      break;
    }
    pixels[i] = image.rgba;
    images[i] = image.rgba;
    side[i] = image.width;
    if (s->provider.image != NULL) {
      s->provider.image(s->provider.ctx, names[i], NULL);
    }
  }
  ok = ok && scene3dSkinGroundFit(images, side, SCENE3D_SKIN_GROUND_BYTES_MAX,
                                  out);
  for (i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    if (ok && images[i] != NULL && s->provider.remark != NULL) {
      char said[SKIN_SAID_SIZE];
      if (out->layer[i] < 0) {
        s->provider.remark(s->provider.ctx, names[i],
                           "left out: the ground's images do not fit in "
                           "their memory at any size");
      } else if (from[i] != out->side) {
        snprintf(said, sizeof(said),
                 "drawn at %d pixels across, scaled from %d", out->side,
                 from[i]);
        s->provider.remark(s->provider.ctx, names[i], said);
      }
    }
    free(pixels[i]);
  }
  if (!ok) scene3dSkinGroundFree(out);
  return ok;
}

bool scene3dSkinSwampWater(Scene3dSkin *s, uint8_t **mask, int *side) {
  static const char kName[] = SCENE3D_SKIN_FOLDER "ground_swamp_water.png";
  Scene3dGltfImage image;
  uint8_t *data = NULL, *grey;
  size_t size = 0, i, count;
  const char *why = NULL;

  if (mask != NULL) *mask = NULL;
  if (side != NULL) *side = 0;
  if (s == NULL || mask == NULL || side == NULL || !s->haveProvider) {
    return false;
  }
  if (!s->provider.fetch(s->provider.ctx, kName, &data, &size)) return false;
  if (!scene3dGltfDecodeImage(data, size, &image, true, &why)) {
    free(data);
    if (s->provider.image != NULL) s->provider.image(s->provider.ctx, kName, why);
    return false;
  }
  free(data);
  why = scene3dSkinGroundRefusal(image.width, image.height);
  if (why != NULL) {
    scene3dGltfImageFree(&image);
    if (s->provider.image != NULL) s->provider.image(s->provider.ctx, kName, why);
    return false;
  }
  count = (size_t)image.width * (size_t)image.height;
  grey = (uint8_t *)malloc(count);
  if (grey == NULL) {
    scene3dGltfImageFree(&image);
    return false;
  }
  /* Water where the mask is light: the mean of its three colours. */
  for (i = 0; i < count; i++) {
    const uint8_t *p = image.rgba + i * 4u;
    grey[i] = (uint8_t)(((unsigned)p[0] + p[1] + p[2]) / 3u);
  }
  *mask = grey;
  *side = image.width;
  scene3dGltfImageFree(&image);
  if (s->provider.image != NULL) s->provider.image(s->provider.ctx, kName, NULL);
  return true;
}

/* ---- sky images ---- */

const char *scene3dSkinSkyName(int mark) {
  switch (mark) {
    case 0: return SCENE3D_SKIN_FOLDER "sky_north.png";
    case 1: return SCENE3D_SKIN_FOLDER "sky_south.png";
    default: return NULL;
  }
}

void scene3dSkinSkyFree(Scene3dSkinSky *sky) {
  if (sky == NULL) return;
  free(sky->rgba);
  sky->rgba = NULL;
  sky->side = 0;
}

bool scene3dSkinSkyImage(Scene3dSkin *s, int mark, Scene3dSkinSky *out) {
  const char *name = scene3dSkinSkyName(mark);
  Scene3dGltfImage image;
  uint8_t *data = NULL;
  size_t size = 0;
  const char *why = NULL;
  int from;

  if (out == NULL) return false;
  out->rgba = NULL;
  out->side = 0;
  if (s == NULL || !s->haveProvider || name == NULL) return false;
  if (!s->provider.fetch(s->provider.ctx, name, &data, &size)) return false;
  if (!scene3dGltfDecodeImage(data, size, &image, true, &why)) {
    free(data);
    if (s->provider.image != NULL) s->provider.image(s->provider.ctx, name, why);
    return false;
  }
  free(data);
  why = scene3dSkinGroundRefusal(image.width, image.height);
  if (why != NULL) {
    scene3dGltfImageFree(&image);
    if (s->provider.image != NULL) s->provider.image(s->provider.ctx, name, why);
    return false;
  }
  from = image.width;
  while (image.width > SCENE3D_SKIN_SKY_SIDE_MAX) {
    int half = image.width / 2;
    uint8_t *smaller = (uint8_t *)malloc((size_t)half * (size_t)half * 4u);
    if (smaller == NULL) {
      scene3dGltfImageFree(&image);
      return false;
    }
    groundHalve(smaller, image.rgba, image.width);
    free(image.rgba);
    image.rgba = smaller;
    image.width = image.height = half;
  }
  if (s->provider.image != NULL) s->provider.image(s->provider.ctx, name, NULL);
  if (from != image.width && s->provider.remark != NULL) {
    char said[SKIN_SAID_SIZE];
    snprintf(said, sizeof(said), "drawn at %d pixels across, scaled from %d",
             image.width, from);
    s->provider.remark(s->provider.ctx, name, said);
  }
  out->rgba = image.rgba;
  out->side = image.width;
  return true;
}
