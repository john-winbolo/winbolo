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
 *
 *  Models that take a team or owner colour are written in
 *  kScene3dGltfTeamColour, with the parts that take it named
 *  so that a reader can colour them for any team.
 *
 *  Usage: Scene3dExport [--all] <output directory>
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

/* Builders that scene3dModelBuild has no kind for. */
#define EXTRA_TREE_FAR       (SCENE3D_MODEL_COUNT + 0)
#define EXTRA_TREE_FAR_TRUNK (SCENE3D_MODEL_COUNT + 1)
#define EXTRA_TREE_TOP       (SCENE3D_MODEL_COUNT + 2)
#define EXTRA_BEAM           (SCENE3D_MODEL_COUNT + 3)

typedef struct Entry {
  int what;  /* a Scene3dModelKind or EXTRA_* */
  int param;
} Entry;

static bool buildEntry(Scene3dMesh *out, const uint8_t colour[4], void *ctx) {
  const Entry *e = (const Entry *)ctx;
  switch (e->what) {
    case EXTRA_TREE_FAR:
      return scene3dModelTreeFar(out, (unsigned)e->param);
    case EXTRA_TREE_FAR_TRUNK:
      return scene3dModelTreeFarTrunk(out, (unsigned)e->param);
    case EXTRA_TREE_TOP:
      return scene3dModelTreeTop(out, (unsigned)e->param);
    case EXTRA_BEAM:
      return scene3dModelBeam(out, colour,
                              (float)e->param / (float)SCENE3D_BEAM_STEPS);
    default:
      return scene3dModelBuild(out, (Scene3dModelKind)e->what, e->param,
                               colour);
  }
}

static bool makeDir(const char *path) {
  if (MAKE_DIR(path) == 0 || errno == EEXIST) return true;
  fprintf(stderr, "Scene3dExport: cannot make %s\n", path);
  return false;
}

static int s_written, s_failed;

/* Builds one model and writes it as dir/name.glb. */
static void writeOne(const char *dir, const char *name, int what, int param) {
  Scene3dMesh mesh;
  Scene3dGltfTeam team;
  Scene3dGltfBuffer bytes;
  Entry e;
  char path[1024];
  FILE *f;
  bool ok;

  e.what = what;
  e.param = param;
  scene3dMeshInit(&mesh);
  scene3dGltfBufferInit(&bytes);
  snprintf(path, sizeof(path), "%s/%s.glb", dir, name);
  ok = scene3dGltfFindTeam(&team, &mesh, buildEntry, &e,
                           kScene3dGltfTeamColour);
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

static void writeSkin(const char *dir) {
  static const char *const kPose[SCENE3D_BUILDER_POSES] = {
    "builder_stand", "builder_walk_a", "builder_walk_b", "builder_work_a",
    "builder_work_b"
  };
  char name[64];
  int i;

  writeOne(dir, "tank", SCENE3D_MODEL_TANK, 0);
  writeOne(dir, "tank_boat", SCENE3D_MODEL_TANK_BOAT, 0);
  writeOne(dir, "boat", SCENE3D_MODEL_BOAT, 0);
  for (i = 0; i < SCENE3D_BUILDER_POSES; i++) {
    writeOne(dir, kPose[i], SCENE3D_MODEL_BUILDER, i);
  }
  writeOne(dir, "builder_chute", SCENE3D_MODEL_BUILDER_CHUTE, 0);
  for (i = 0; i <= SCENE3D_PILL_DAMAGE_MAX; i++) {
    snprintf(name, sizeof(name), "pill_%02d", i);
    writeOne(dir, name, SCENE3D_MODEL_PILL, i);
  }
  writeOne(dir, "base", SCENE3D_MODEL_BASE, 0);
  writeOne(dir, "mine", SCENE3D_MODEL_MINE, 0);
  writeOne(dir, "wreck", SCENE3D_MODEL_WRECK, 0);
  for (i = 0; i < SCENE3D_TREE_VARIANTS; i++) {
    snprintf(name, sizeof(name), "tree_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_TREE, i);
    snprintf(name, sizeof(name), "tree_%d_far", i);
    writeOne(dir, name, EXTRA_TREE_FAR, i);
  }
}

static void writeAll(const char *dir) {
  char name[64];
  int i;

  /* Every lean of the tank but level, which the skin folder has. */
  for (i = 1; i <= SCENE3D_TANK_LEAN_LEVELS * SCENE3D_TANK_LEAN_LEVELS; i++) {
    snprintf(name, sizeof(name), "tank_lean_%02d", i);
    writeOne(dir, name, SCENE3D_MODEL_TANK, i);
  }
  for (i = 0; i < SCENE3D_TREE_VARIANTS; i++) {
    snprintf(name, sizeof(name), "tree_%d_far_trunk", i);
    writeOne(dir, name, EXTRA_TREE_FAR_TRUNK, i);
    snprintf(name, sizeof(name), "tree_%d_top", i);
    writeOne(dir, name, EXTRA_TREE_TOP, i);
  }
  writeOne(dir, "shell", SCENE3D_MODEL_SHELL, 0);
  for (i = 0; i < SCENE3D_EXPLOSION_STAGES; i++) {
    snprintf(name, sizeof(name), "explosion_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_EXPLOSION, i);
  }
  for (i = 0; i < SCENE3D_PUFF_STAGES; i++) {
    snprintf(name, sizeof(name), "puff_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_PUFF, i);
  }
  for (i = 0; i < SCENE3D_MUZZLE_FLASH_STAGES; i++) {
    snprintf(name, sizeof(name), "muzzle_flash_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_MUZZLE_FLASH, i);
  }
  for (i = 0; i < SCENE3D_EXPLOSION_STAGES; i++) {
    snprintf(name, sizeof(name), "splash_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_SPLASH, i);
  }
  for (i = 0; i < SCENE3D_FLAME_STAGES; i++) {
    snprintf(name, sizeof(name), "flame_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_FLAME, i);
  }
  for (i = 0; i < SCENE3D_DEBRIS_STAGES; i++) {
    snprintf(name, sizeof(name), "debris_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_DEBRIS, i);
  }
  for (i = 0; i < SCENE3D_RIPPLE_PARAMS; i++) {
    snprintf(name, sizeof(name), "ripple_%s%02d",
             i >= SCENE3D_RIPPLE_GENTLE ? "gentle_" : "",
             i % SCENE3D_RIPPLE_STAGES);
    writeOne(dir, name, SCENE3D_MODEL_RIPPLE, i);
  }
  for (i = 0; i < SCENE3D_SCAFFOLD_PARAMS; i++) {
    snprintf(name, sizeof(name), "scaffold%s%s%s",
             (i & SCENE3D_SCAFFOLD_SMALL) ? "_small" : "",
             (i & SCENE3D_SCAFFOLD_TOP) ? "_top" : "_course",
             (i & SCENE3D_SCAFFOLD_SHADE) ? "_shade" : "");
    writeOne(dir, name, SCENE3D_MODEL_SCAFFOLD, i);
  }
  for (i = 0; i < SCENE3D_SPARK_STAGES; i++) {
    snprintf(name, sizeof(name), "sparks_%d", i);
    writeOne(dir, name, SCENE3D_MODEL_SPARKS, i);
  }
  for (i = 0; i < SCENE3D_AERIAL_PARAMS; i++) {
    snprintf(name, sizeof(name), "aerial_%s%d",
             i >= SCENE3D_AERIAL_PIECES ? "own_" : "",
             i % SCENE3D_AERIAL_PIECES);
    writeOne(dir, name, SCENE3D_MODEL_AERIAL, i);
  }
  for (i = 0; i < SCENE3D_BIRD_PARAMS; i++) {
    snprintf(name, sizeof(name), "bird_flap_%d_fade_%d",
             i % SCENE3D_BIRD_FLAPS, i / SCENE3D_BIRD_FLAPS);
    writeOne(dir, name, SCENE3D_MODEL_BIRD, i);
  }
  for (i = 1; i <= SCENE3D_BEAM_STEPS; i++) {
    snprintf(name, sizeof(name), "beam_%d", i);
    writeOne(dir, name, EXTRA_BEAM, i);
  }
}

int main(int argc, char **argv) {
  const char *out = NULL;
  bool all = false;
  char dir[1024];
  int i;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--all") == 0) {
      all = true;
    } else if (argv[i][0] == '-' || out != NULL) {
      out = NULL;
      break;
    } else {
      out = argv[i];
    }
  }
  if (out == NULL) {
    fprintf(stderr, "Usage: Scene3dExport [--all] <output directory>\n");
    return 2;
  }
  printf("Team colour %d %d %d\n", kScene3dGltfTeamColour[0],
         kScene3dGltfTeamColour[1], kScene3dGltfTeamColour[2]);
  if (!makeDir(out)) return 1;
  snprintf(dir, sizeof(dir), "%s/3d", out);
  if (!makeDir(dir)) return 1;
  writeSkin(dir);
  if (all) {
    snprintf(dir, sizeof(dir), "%s/3d-all", out);
    if (!makeDir(dir)) return 1;
    writeAll(dir);
  }
  printf("%d written, %d failed\n", s_written, s_failed);
  return s_failed == 0 ? 0 : 1;
}
