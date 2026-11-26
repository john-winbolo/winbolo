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
 *Name:          Scene3D Export
 *Filename:      scene3d_export.c
 *Purpose:
 *  Writes the 3D view's built-in models as glTF binary
 *  files (scene3d_gltf.h) laid out as a sample skin folder,
 *  with no GPU and no window:
 *
 *    <out>/3d/<name>.glb      the models a skin may replace
 *    <out>/3d-all/<name>.glb  with --all, every other model
 *                             and param, for testing
 *    <out>/3d-full/<name>.glb with --full, the fuller models
 *                             drawn at ultra quality (the tank,
 *                             tank on a boat, wreck, boat,
 *                             builder, pillbox, base, mine and
 *                             shell), for an artist to start a
 *                             skin's models from
 *
 *  Models that take a team or owner colour are written in
 *  kScene3dGltfTeamColour, with the parts that take it named
 *  so that a reader can colour them for any team.
 *
 *  Usage: Scene3dExport [--all] [--full] <output directory>
 *********************************************************/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define MAKE_DIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <sys/types.h>
#define MAKE_DIR(path) mkdir(path, 0777)
#endif

#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"

static bool makeDir(const char *path) {
  if (MAKE_DIR(path) == 0 || errno == EEXIST) return true;
  fprintf(stderr, "Scene3dExport: cannot make %s\n", path);
  return false;
}

static int s_written, s_failed;

/* Builds one model and writes it as dir/name.glb. */
static void writeOne(const char *dir, const Scene3dGltfModel *model) {
  const char *name = model->name;
  Scene3dMesh mesh;
  Scene3dGltfTeam team;
  Scene3dGltfBuffer bytes;
  char path[1024];
  FILE *f;
  bool ok;

  scene3dMeshInit(&mesh);
  scene3dGltfBufferInit(&bytes);
  snprintf(path, sizeof(path), "%s/%s.glb", dir, name);
  ok = scene3dGltfFindTeam(&team, &mesh, scene3dGltfModelBuilder,
                           (void *)model, kScene3dGltfTeamColour);
  if (!ok) {
    fprintf(stderr, "Scene3dExport: %s: the model does not build, or its "
                    "colours do not follow the team colour\n", name);
  }
  if (ok && !scene3dGltfWrite(&bytes, &mesh, &team, name)) {
    fprintf(stderr, "Scene3dExport: %s: the writer refused the mesh\n", name);
    ok = false;
  }
  if (ok) {
    f = fopen(path, "wb");
    ok = f != NULL;
    if (ok) {
      ok = fwrite(bytes.data, 1, bytes.size, f) == bytes.size;
      ok = fclose(f) == 0 && ok;
    }
    if (!ok) fprintf(stderr, "Scene3dExport: cannot write %s\n", path);
  }
  if (ok) {
    int s;
    printf("%-28s %6u verts %6u tris %8u bytes", path + strlen(dir) + 1,
           mesh.vertCount, mesh.indexCount / 3, (unsigned)bytes.size);
    for (s = 0; s < team.shadeCount; s++) {
      const Scene3dGltfShade *sh = &team.shade[s];
      printf("%s", s == 0 ? "  team:" : ",");
      if (sh->kind == SCENE3D_GLTF_SHADE_SAME) {
        printf(" same");
      } else {
        printf(" %s %.3f",
               sh->kind == SCENE3D_GLTF_SHADE_LIGHT ? "light" : "dark",
               (double)sh->amount);
      }
    }
    printf("\n");
    s_written++;
  } else {
    s_failed++;
  }
  scene3dGltfTeamFree(&team);
  scene3dGltfBufferFree(&bytes);
  scene3dMeshFree(&mesh);
}

int main(int argc, char **argv) {
  static Scene3dGltfModel models[SCENE3D_GLTF_MODELS_MAX];
  const char *out = NULL;
  bool all = false, full = false;
  char dir[1024], dirAll[1024];
  int i, count;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--all") == 0) {
      all = true;
    } else if (strcmp(argv[i], "--full") == 0) {
      full = true;
    } else if (argv[i][0] == '-' || out != NULL) {
      out = NULL;
      break;
    } else {
      out = argv[i];
    }
  }
  if (out == NULL) {
    fprintf(stderr,
            "Usage: Scene3dExport [--all] [--full] <output directory>\n");
    return 2;
  }
  printf("Team colour %d %d %d\n", kScene3dGltfTeamColour[0],
         kScene3dGltfTeamColour[1], kScene3dGltfTeamColour[2]);
  if (!makeDir(out)) return 1;
  count = scene3dGltfModels(models, SCENE3D_GLTF_MODELS_MAX);
  if (count > SCENE3D_GLTF_MODELS_MAX) {
    fprintf(stderr, "Scene3dExport: more models than SCENE3D_GLTF_MODELS_MAX\n");
    return 1;
  }
  snprintf(dir, sizeof(dir), "%s/3d", out);
  if (!makeDir(dir)) return 1;
  snprintf(dirAll, sizeof(dirAll), "%s/3d-all", out);
  if (all && !makeDir(dirAll)) return 1;
  for (i = 0; i < count; i++) {
    if (!models[i].all) {
      writeOne(dir, &models[i]);
    } else if (all) {
      writeOne(dirAll, &models[i]);
    }
  }
  if (full) {
    /* Every model of the skin folder that has a fuller one, under the same
     * name. */
    char dirFull[1024];
    snprintf(dirFull, sizeof(dirFull), "%s/3d-full", out);
    if (!makeDir(dirFull)) return 1;
    for (i = 0; i < count; i++) {
      Scene3dGltfModel model;
      if (models[i].all || models[i].what < 0 ||
          models[i].what >= (int)SCENE3D_MODEL_COUNT ||
          !scene3dModelHasFull((Scene3dModelKind)models[i].what)) {
        continue;
      }
      model = models[i];
      /* With no camouflage and with the parts in the team colour in one
       * shade each, which is what a skin's file can hold. */
      model.param = scene3dModelFullParam((Scene3dModelKind)model.what,
                                          model.param, true) +
                    SCENE3D_MODEL_FULL_ONE_SHADE;
      writeOne(dirFull, &model);
    }
  }
  printf("%d written, %d failed\n", s_written, s_failed);
  return s_failed == 0 ? 0 : 1;
}
