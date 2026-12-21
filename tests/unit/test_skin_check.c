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

/*
 * The skin checker (tools/skin_check_core.c): its names held to the game's
 * own, and its verdicts on skins made here with the faults a skin's author
 * makes, each one checked against what the game does with that fault.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "skin_check.h"
#include "skin_scene3d.h"
#include "skin_source.h"
#include "tileloader.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_skin.h"

/* A line in area about name with this status, or NULL. */
static const SkinCheckLine *lineWith(const SkinCheckReport *r, int area,
                                     const char *name,
                                     SkinCheckStatus status) {
  int i;
  for (i = 0; i < r->count; i++) {
    const SkinCheckLine *l = &r->lines[i];
    if (l->area == area && l->status == status &&
        strcmp(l->name, name) == 0) {
      return l;
    }
  }
  return NULL;
}

static bool writeBytes(const char *dir, const char *name, const void *data,
                       size_t size) {
  char path[2400];
  SDL_IOStream *io;
  bool ok;
  snprintf(path, sizeof path, "%s/%s", dir, name);
  io = SDL_IOFromFile(path, "wb");
  if (io == NULL) return false;
  ok = SDL_WriteIO(io, data, size) == size;
  SDL_CloseIO(io);
  return ok;
}

static bool writeText(const char *dir, const char *name, const char *text) {
  return writeBytes(dir, name, text, strlen(text));
}

/* A built-in model written as a skin's file, with every vertex of material
 * `drop` (named in its tag) made plain: a model with that part left out. */
static bool writeModel(const char *dir, const char *name, int what, int param,
                       int drop) {
  Scene3dMesh m;
  char path[2400];
  bool ok;
  uint32_t i;
  scene3dMeshInit(&m);
  ok = scene3dGltfModelBuild(&m, what, param, kScene3dGltfTeamColour);
  for (i = 0; ok && i < m.vertCount; i++) {
    Scene3dVertex *v = &m.verts[i];
    if (drop >= 0 && SCENE3D_VERTEX_NAMED(v) &&
        (int)SCENE3D_VERTEX_MATERIAL(v->tag[0]) == drop) {
      v->tag[0] = SCENE3D_MATERIAL_PLAIN;
      v->tag[1] = 0.0f;
    }
  }
  snprintf(path, sizeof path, "%s/%s", dir, name);
  ok = ok && scene3dGltfWriteFile(path, &m, NULL, name);
  scene3dMeshFree(&m);
  return ok;
}

/* The writer names each material's parts with the word the checker reports
 * them by. */
int run_skin_check_material_words(void) {
  int mat;
  for (mat = 0; skinCheckMaterialWord(mat) != NULL; mat++) {
    Scene3dMesh m;
    Scene3dGltfBuffer out;
    const float p0[3] = {0, 0, 0}, p1[3] = {1, 0, 0}, p2[3] = {0, 0, 1};
    const uint8_t white[4] = {255, 255, 255, 255};
    char want[64];
    const char *word = skinCheckMaterialWord(mat);
    bool found = false;
    size_t i, n;
    uint32_t v;
    scene3dMeshInit(&m);
    scene3dGltfBufferInit(&out);
    UT_ASSERT(scene3dMeshAddTri(&m, p0, p1, p2, NULL, white));
    for (v = 0; v < m.vertCount; v++) {
      m.verts[v].tag[0] = (float)mat;
      m.verts[v].tag[1] = 0.0f;
    }
    UT_ASSERT(scene3dGltfWrite(&out, &m, NULL, "words"));
    /* The material's name in the file's JSON: "<word> or "<word>_. */
    snprintf(want, sizeof want, "\"%s", word);
    n = strlen(want);
    for (i = 0; i + n < out.size && !found; i++) {
      if (memcmp(out.data + i, want, n) == 0 &&
          (out.data[i + n] == '"' || out.data[i + n] == '_')) {
        found = true;
      }
    }
    scene3dGltfBufferFree(&out);
    scene3dMeshFree(&m);
    UT_ASSERT_MSG(found, "material %d is not written as %s", mat, word);
  }
  UT_ASSERT(mat == 20);
  return 0;
}

/* Every key name the checker may suggest is one the game's parser reads in
 * that section. */
int run_skin_check_key_names(void) {
  static const char *const skinKeys[] = {
      "Name", "Author", "Notes", "WorkshopId", "WorkshopAuthor",
      "MaxPixelDensity", "InGameRotate", "RecommendedFilter"};
  static const char *const values[] = {"x", "1", "nearest", "12345"};
  int i, k;
  SkinInfo clear;
  skinSourceParseIniText(NULL, &clear);
  for (i = 0; i < (int)(sizeof skinKeys / sizeof skinKeys[0]); i++) {
    bool read = false;
    for (k = 0; k < 4 && !read; k++) {
      char text[128];
      SkinInfo info;
      snprintf(text, sizeof text, "[Skin]\n%s=%s\n", skinKeys[i], values[k]);
      skinSourceParseIniText(text, &info);
      read = memcmp(&clear, &info, sizeof info) != 0;
    }
    UT_ASSERT_MSG(read, "[Skin] %s is not read", skinKeys[i]);
  }
  for (i = 0; skinMapPaletteKeyName(i) != NULL; i++) {
    char text[128];
    SkinInfo info;
    snprintf(text, sizeof text, "[MapPalette]\n%s=#102030\n",
             skinMapPaletteKeyName(i));
    skinSourceParseIniText(text, &info);
    UT_ASSERT_MSG(memcmp(&clear.mapPalette, &info.mapPalette,
                         sizeof info.mapPalette) != 0,
                  "[MapPalette] %s", skinMapPaletteKeyName(i));
  }
  for (i = 0; skinScene3dKeyName(i) != NULL; i++) {
    SkinScene3d s;
    skinScene3dClear(&s);
    UT_ASSERT(skinScene3dApplyKey(&s, skinScene3dKeyName(i), "0"));
  }
  UT_ASSERT(i == (int)(sizeof(SkinScene3d) / sizeof(int32_t)));
  for (i = 0; skinScene3dPaletteKeyName(i) != NULL; i++) {
    SkinScene3dPalette s;
    skinScene3dPaletteClear(&s);
    UT_ASSERT(skinScene3dPaletteApplyKey(&s, skinScene3dPaletteKeyName(i),
                                         "0"));
  }
  for (i = 0; skinScene3dBuildingsKeyName(i) != NULL; i++) {
    SkinScene3dBuildings s;
    skinScene3dBuildingsClear(&s);
    UT_ASSERT(skinScene3dBuildingsApplyKey(&s, skinScene3dBuildingsKeyName(i),
                                           "1"));
  }
  UT_ASSERT(i == SKIN_SCENE3D_BUILDINGS);
  for (k = 0; skinScene3dCoverWord(k) != NULL; k++) {
    static const char *const parts[] = {"Density", "Size", "Spread",
                                        "Grounds"};
    int p;
    for (p = 0; p < 4; p++) {
      SkinScene3dCover s;
      char key[64];
      snprintf(key, sizeof key, "%s%s", skinScene3dCoverWord(k), parts[p]);
      skinScene3dCoverClear(&s);
      UT_ASSERT_MSG(skinScene3dCoverApplyKey(&s, key, "1"), "%s", key);
    }
  }
  for (k = 0; skinScene3dCoverGroundWord(k) != NULL; k++) {
    SkinScene3dCover s;
    skinScene3dCoverClear(&s);
    UT_ASSERT(skinScene3dCoverApplyKey(&s, "GrassGrounds",
                                       skinScene3dCoverGroundWord(k)));
    UT_ASSERT(skinScene3dCoverCount(&s) == 1);
  }
  return 0;
}

/* A gunsight alone is a 2D skin, in a folder or a wrapped archive. Check
 * the actual decoded alpha as well as the picker's and checker's verdicts. */
int run_skin_crosshair(void) {
  const char *name = "crosshairs_17x17.png";
  char dir[1024], zip[1024], path[1100];
  SkinCheckReport report = {0};
  SDL_Surface *image = NULL, *builtin = NULL;
  SkinSource *src = NULL;
  bool supplied;
  Uint8 r, g, b, a;
  int rc = 0;

  UT_CHECK(utScratchPath(dir, sizeof dir, "sight"));
  UT_CHECK(utScratchPath(zip, sizeof zip, "sight.wsf"));
  UT_CHECK(SDL_CreateDirectory(dir));
  snprintf(path, sizeof path, "%s/%s", dir, name);
  image = SDL_CreateSurface(17, 17, SDL_PIXELFORMAT_RGBA32);
  UT_CHECK(image && SDL_WriteSurfacePixel(image, 8, 8, 27, 64, 191, 255));
  UT_CHECK(SDL_WriteSurfacePixel(image, 2, 5, 0, 0, 0, 128));
  UT_CHECK(SDL_SavePNG(image, path));
  SDL_DestroySurface(image);
  image = NULL;
  UT_CHECK(skinSourceZipDirectory(dir, zip, "wrapped"));
  for (int i = 0; i < 2; i++) {
    const char *skin = i ? zip : dir;
    src = skinSourceOpen(skin);
    UT_CHECK(src && skinSourceContent(src) == SKIN_CONTENT_2D);
    image = tileLoaderLoadCrosshair(src, &supplied);
    UT_CHECK(supplied && image && image->w == 17 && image->h == 17);
    UT_CHECK(SDL_ReadSurfacePixel(image, 8, 8, &r, &g, &b, &a));
    UT_CHECK(r == 27 && g == 64 && b == 191 && a == 255);
    UT_CHECK(SDL_ReadSurfacePixel(image, 2, 5, &r, &g, &b, &a) && a == 128);
    SDL_DestroySurface(image);
    image = NULL;
    skinSourceClose(src);
    src = NULL;
    UT_CHECK(skinCheckRun(skin, &report));
    UT_CHECK(strcmp(report.kind, "2D only") == 0 && report.problems == 0);
    UT_CHECK(lineWith(&report, SKIN_CHECK_AREA_2D, name, SKIN_CHECK_SUPPLIED));
    skinCheckFree(&report);
  }

  /* Unit-only builds may have no game data beside the executable. */
  builtin = tileLoaderLoadCrosshair(NULL, &supplied);
  UT_CHECK(!supplied);
  for (int i = 0; i < 3; i++) {
    if (i == 0) {
      image = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBA32);
      UT_CHECK(image && SDL_SavePNG(image, path));
      SDL_DestroySurface(image);
      image = NULL;
    } else if (i == 1) {
      UT_CHECK(writeText(dir, name, "broken PNG"));
    } else {
      UT_CHECK(SDL_RemovePath(path));
      for (int n = 1; n <= 2; n++) {
        snprintf(path, sizeof path, "%s/gunsight%s.png", dir,
                 n == 1 ? "" : "@2x");
        image = SDL_CreateSurface(16 * n, 16 * n, SDL_PIXELFORMAT_RGBA32);
        UT_CHECK(image && SDL_SavePNG(image, path));
        SDL_DestroySurface(image);
        image = NULL;
      }
    }
    src = skinSourceOpen(dir);
    UT_CHECK(src);
    image = tileLoaderLoadCrosshair(src, &supplied);
    UT_CHECK(!supplied && (image != NULL) == (builtin != NULL));
    if (builtin) {
      UT_CHECK(image->w == 17 && image->h == 17);
      UT_CHECK(memcmp(image->pixels, builtin->pixels, 17 * 17 * 4) == 0);
    }
    SDL_DestroySurface(image);
    image = NULL;
    skinSourceClose(src);
    src = NULL;
    UT_CHECK(skinCheckRun(dir, &report));
    if (i < 2) {
      UT_CHECK(lineWith(&report, SKIN_CHECK_AREA_2D, name, SKIN_CHECK_PROBLEM));
    } else {
      /* The old name still goes into the sheet, where nothing draws it. */
      UT_CHECK(lineWith(&report, SKIN_CHECK_AREA_2D, "gunsight.png",
                        SKIN_CHECK_WARNING));
      UT_CHECK(lineWith(&report, SKIN_CHECK_AREA_2D, "gunsight@2x.png",
                        SKIN_CHECK_WARNING));
      UT_CHECK(report.problems == 0);
    }
    skinCheckFree(&report);
  }
done:
  skinCheckFree(&report);
  skinSourceClose(src);
  SDL_DestroySurface(image);
  SDL_DestroySurface(builtin);
  return rc;
}

/* A skin with one of each fault: each is reported as the game treats it. */
int run_skin_check_broken(void) {
  char dir[1024], sub[1100];
  SkinCheckReport r;
  const SkinCheckLine *l;
  SDL_Surface *sheet;
  char path[1100];
  int rc = 0;

  memset(&r, 0, sizeof r);
  UT_ASSERT(utScratchPath(dir, sizeof dir, "broken"));
  UT_ASSERT(SDL_CreateDirectory(dir));
  snprintf(sub, sizeof sub, "%s/3d", dir);
  UT_ASSERT(SDL_CreateDirectory(sub));
  UT_ASSERT(writeText(dir, "skin.ini",
                      "[Skin]\nName=Broken\n[Scene3d]\nLok=Miniature\n"
                      "Shadow=9\nSky=#zzzzzz\n"));
  /* A lone duck: the game draws no ducks and says why. */
  UT_ASSERT(writeModel(sub, "duck.glb", SCENE3D_MODEL_BIRD,
                       SCENE3D_BIRD_DUCK_REST, -1));
  /* A tank with its gun made plain. */
  UT_ASSERT(writeModel(sub, "tank.glb", SCENE3D_MODEL_TANK, 0,
                       (int)SCENE3D_MATERIAL_GUN));
  UT_ASSERT(writeText(sub, "boat.glb", "this is not a glTF file"));
  UT_ASSERT(writeText(dir, "tank_goood.png", "not a picture"));
  sheet = SDL_CreateSurface(500, 180, SDL_PIXELFORMAT_RGBA32);
  UT_ASSERT(sheet != NULL);
  snprintf(path, sizeof path, "%s/tiles.bmp", dir);
  UT_ASSERT(SDL_SaveBMP(sheet, path));
  SDL_DestroySurface(sheet);

  UT_CHECK(skinCheckRun(dir, &r));
  UT_CHECK(strcmp(r.skinName, "Broken") == 0);

  /* skinScene3dApplyKey does not know Lok: ignored, Look suggested. */
  l = lineWith(&r, SKIN_CHECK_AREA_INI, "[Scene3d] Lok", SKIN_CHECK_PROBLEM);
  UT_CHECK(l != NULL && strstr(l->text, "Look") != NULL);
  /* Shadow is held to its range; Sky is a [Scene3dPalette] key. */
  l = lineWith(&r, SKIN_CHECK_AREA_INI, "[Scene3d] Shadow",
               SKIN_CHECK_WARNING);
  UT_CHECK(l != NULL && strstr(l->text, "holds it to") != NULL);
  UT_CHECK(lineWith(&r, SKIN_CHECK_AREA_INI, "[Scene3d] Sky",
                    SKIN_CHECK_PROBLEM) != NULL);

  /* scene3dSkinWaterBirds: one duck file alone gives no ducks. */
  l = lineWith(&r, SKIN_CHECK_AREA_BIRDS, "3d/duck.glb", SKIN_CHECK_PROBLEM);
  UT_CHECK(l != NULL && strstr(l->text, "duck_sitting") != NULL);
  l = lineWith(&r, SKIN_CHECK_AREA_BIRDS, "rule", SKIN_CHECK_WARNING);
  UT_CHECK(l != NULL);

  /* The tank is used, and has no gun part. */
  UT_CHECK(lineWith(&r, SKIN_CHECK_AREA_MODELS, "3d/tank.glb",
                    SKIN_CHECK_SUPPLIED) != NULL);
  l = lineWith(&r, SKIN_CHECK_AREA_MODELS, "3d/tank.glb", SKIN_CHECK_WARNING);
  UT_CHECK(l != NULL && strstr(l->text, "no gun part") != NULL);

  /* The reader refuses the boat. */
  l = lineWith(&r, SKIN_CHECK_AREA_MODELS, "3d/boat.glb", SKIN_CHECK_PROBLEM);
  UT_CHECK(l != NULL && strstr(l->text, "refused") != NULL);

  /* tileloader.c uses a sheet of the wrong size as 1x. */
  UT_CHECK(lineWith(&r, SKIN_CHECK_AREA_2D, "tiles.bmp",
                    SKIN_CHECK_PROBLEM) != NULL);

  /* A file under no name the game looks for. */
  l = lineWith(&r, SKIN_CHECK_AREA_UNREAD, "tank_goood.png",
               SKIN_CHECK_PROBLEM);
  UT_CHECK(l != NULL);

  UT_CHECK(skinCheckExitCode(&r, false) == 1);
  UT_CHECK(r.problems >= 6);

done:
  skinCheckFree(&r);
  return rc;
}

/* A skin of 2D art alone keeps the game's own gulls and ducks; one that
 * holds a 3d folder with a gull draws its gull and no ducks. A clean skin
 * exits 0 and a missing one 2. */
int run_skin_check_birds_rule(void) {
  char dir[1024], sub[1100];
  SkinCheckReport r;
  const SkinCheckLine *l;
  int rc = 0;

  memset(&r, 0, sizeof r);
  UT_ASSERT(utScratchPath(dir, sizeof dir, "flat"));
  UT_ASSERT(SDL_CreateDirectory(dir));
  UT_ASSERT(writeText(dir, "skin.ini", "[Skin]\nName=Flat\n"));
  UT_CHECK(skinCheckRun(dir, &r));
  l = lineWith(&r, SKIN_CHECK_AREA_BIRDS, "rule", SKIN_CHECK_NOTE);
  UT_CHECK(l != NULL && strstr(l->text, "game's own gulls and ducks are "
                                        "drawn") != NULL);
  UT_CHECK(skinCheckExitCode(&r, true) == 0);
  skinCheckFree(&r);

  UT_ASSERT(utScratchPath(dir, sizeof dir, "gull"));
  UT_ASSERT(SDL_CreateDirectory(dir));
  snprintf(sub, sizeof sub, "%s/3d", dir);
  UT_ASSERT(SDL_CreateDirectory(sub));
  UT_ASSERT(writeModel(sub, "gull.glb", SCENE3D_MODEL_BIRD,
                       SCENE3D_BIRD_GULL_REST, -1));
  UT_CHECK(skinCheckRun(dir, &r));
  UT_CHECK(lineWith(&r, SKIN_CHECK_AREA_BIRDS, "3d/gull.glb",
                    SKIN_CHECK_SUPPLIED) != NULL);
  l = lineWith(&r, SKIN_CHECK_AREA_BIRDS, "rule", SKIN_CHECK_NOTE);
  UT_CHECK(l != NULL && strstr(l->text, "gulls yes, ducks no") != NULL);
  UT_CHECK(lineWith(&r, SKIN_CHECK_AREA_BIRDS, "3d/duck.glb",
                    SKIN_CHECK_MISSING) != NULL);
  skinCheckFree(&r);

  UT_ASSERT(utScratchPath(dir, sizeof dir, "not-there"));
  UT_CHECK(!skinCheckRun(dir, &r));
  UT_CHECK(r.unreadable && skinCheckExitCode(&r, false) == 2);

done:
  skinCheckFree(&r);
  return rc;
}
