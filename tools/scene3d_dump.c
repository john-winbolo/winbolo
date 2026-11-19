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
 *Name:          Scene3D Dump
 *Filename:      scene3d_dump.c
 *Purpose:
 *  Writes the 3D view's meshes out so they can be looked at
 *  with no GPU: each model and a hand-made piece of map as
 *  Wavefront OBJ files, and the same things drawn by a small
 *  software rasteriser as PPM pictures, through the 3D
 *  view's own camera at several slides.
 *
 *  Usage: Scene3dDump [output directory]
 *
 *  The ground is the painted one, built with no tile atlas,
 *  without the patterns and shadows the GPU drawer adds.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screenlgm.h"
#include "screentank.h"

#include "scene3d/scene3d_camera.h"
#include "scene3d/scene3d_entities.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"

/* Where the sample map's tank stands. */
#define TANK_MX 40
#define TANK_MY 40

/* ---- a small software rasteriser ---- */

typedef struct Image {
  int      w, h;
  uint8_t *rgb;
  float   *depth;
} Image;

static bool imageCreate(Image *img, int w, int h) {
  img->w = w;
  img->h = h;
  img->rgb = (uint8_t *)malloc((size_t)w * h * 3);
  img->depth = (float *)malloc((size_t)w * h * sizeof(float));
  return img->rgb != NULL && img->depth != NULL;
}

static void imageClear(Image *img, int r, int g, int b) {
  int i;
  for (i = 0; i < img->w * img->h; i++) {
    img->rgb[i * 3] = (uint8_t)r;
    img->rgb[i * 3 + 1] = (uint8_t)g;
    img->rgb[i * 3 + 2] = (uint8_t)b;
    img->depth[i] = 1.0f;
  }
}

static void imageFree(Image *img) {
  free(img->rgb);
  free(img->depth);
}

static bool imageWrite(const Image *img, const char *dir, const char *name) {
  char path[1024];
  FILE *f;
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  f = fopen(path, "wb");
  if (f == NULL) return false;
  fprintf(f, "P6\n%d %d\n255\n", img->w, img->h);
  fwrite(img->rgb, 3, (size_t)img->w * img->h, f);
  printf("wrote %s\n", path);
  return fclose(f) == 0;
}

/* Draws the mesh's front faces, each in its first corner's colour lit from
 * up and to the south west. A triangle that reaches behind the camera is
 * left out whole. */
static void imageDrawMesh(Image *img, const Scene3dMesh *m,
                          const float viewProj[16]) {
  static const float kLight[3] = { -0.41f, 0.82f, 0.41f };
  uint32_t t;

  for (t = 0; t + 2 < m->indexCount; t += 3) {
    const Scene3dVertex *v[3];
    float sx[3], sy[3], sz[3];
    float area, shade;
    int minX, maxX, minY, maxY, x, y, k;
    bool behind = false;

    for (k = 0; k < 3; k++) {
      float clip[4];
      v[k] = &m->verts[m->indices[t + k]];
      scene3dMatTransform(clip, viewProj, v[k]->pos[0], v[k]->pos[1],
                          v[k]->pos[2], 1.0f);
      if (clip[3] < 1e-4f) {
        behind = true;
        break;
      }
      sx[k] = (clip[0] / clip[3] * 0.5f + 0.5f) * (float)img->w;
      sy[k] = (0.5f - clip[1] / clip[3] * 0.5f) * (float)img->h;
      sz[k] = clip[2] / clip[3];
    }
    if (behind) continue;

    /* With y running down the screen a front face comes out clockwise. */
    area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (area >= 0.0f) continue;

    /* A normal's length is its material, so only its direction is used. */
    shade = v[0]->normal[0] * kLight[0] + v[0]->normal[1] * kLight[1] +
            v[0]->normal[2] * kLight[2];
    shade /= fmaxf(1e-6f, sqrtf(v[0]->normal[0] * v[0]->normal[0] +
                                v[0]->normal[1] * v[0]->normal[1] +
                                v[0]->normal[2] * v[0]->normal[2]));
    if (shade < 0.0f) shade = 0.0f;
    shade = 0.45f + 0.55f * shade;

    minX = (int)floorf(fminf(sx[0], fminf(sx[1], sx[2])));
    maxX = (int)ceilf(fmaxf(sx[0], fmaxf(sx[1], sx[2])));
    minY = (int)floorf(fminf(sy[0], fminf(sy[1], sy[2])));
    maxY = (int)ceilf(fmaxf(sy[0], fmaxf(sy[1], sy[2])));
    if (minX < 0) minX = 0;
    if (minY < 0) minY = 0;
    if (maxX > img->w - 1) maxX = img->w - 1;
    if (maxY > img->h - 1) maxY = img->h - 1;

    for (y = minY; y <= maxY; y++) {
      for (x = minX; x <= maxX; x++) {
        float px = (float)x + 0.5f, py = (float)y + 0.5f;
        float w0 = ((sx[1] - px) * (sy[2] - py) - (sx[2] - px) * (sy[1] - py)) / area;
        float w1 = ((sx[2] - px) * (sy[0] - py) - (sx[0] - px) * (sy[2] - py)) / area;
        float w2 = 1.0f - w0 - w1;
        float z;
        int at;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
        z = w0 * sz[0] + w1 * sz[1] + w2 * sz[2];
        at = y * img->w + x;
        if (z < 0.0f || z >= img->depth[at]) continue;
        img->depth[at] = z;
        for (k = 0; k < 3; k++) {
          img->rgb[at * 3 + k] = (uint8_t)((float)v[0]->rgba[k] * shade);
        }
      }
    }
  }
}

/* ---- the sample map ---- */

static void fill(OverviewMap *om, int x0, int y0, int x1, int y1, BYTE tile) {
  int x, y;
  for (x = x0; x <= x1; x++) {
    for (y = y0; y <= y1; y++) om->tile[x][y] = tile;
  }
}

/* 64x64 squares of map round the tank with one of everything on it, live
 * inside the 29x29 block round the tank and remembered outside it. */
static void sampleMap(OverviewMap *om) {
  int x, y;

  memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
  fill(om, 0, 0, 63, 63, GRASS);
  fill(om, 47, 0, 48, 63, RIVER_SOLID);
  fill(om, 58, 0, 63, 63, DEEP_SEA_SOLID);
  fill(om, 20, 42, 57, 42, ROAD_HORZ);
  fill(om, 47, 42, 48, 42, ROAD_WATER9);
  fill(om, 32, 33, 35, 36, BUILD_SOLID);
  fill(om, 36, 33, 36, 34, HALFBUILDING);
  fill(om, 36, 35, 37, 36, RUBBLE);
  om->tile[33][37] = HALFBUILDING;
  om->tile[43][35] = BUILD_SINGLE;
  fill(om, 27, 44, 33, 49, FOREST_SINGLE);
  fill(om, 35, 46, 36, 47, SWAMP);
  fill(om, 38, 37, 39, 37, CRATER_SINGLE);
  om->tile[42][39] = CRATER_SINGLE;
  om->tile[37][45] = PILL_EVIL_15;
  om->tile[39][45] = PILL_EVIL_8;
  om->tile[41][45] = PILL_EVIL_3;
  om->tile[43][45] = PILL_EVIL_0;
  om->tile[45][45] = PILL_GOOD_15;
  om->tile[36][39] = BASE_GOOD;
  om->tile[44][38] = BASE_NEUTRAL;
  om->tile[51][38] = BASE_EVIL;
  om->tile[47][33] = BOAT_2;
  om->tile[48][50] = BOAT_3;

  for (x = 0; x < 64; x++) {
    for (y = 0; y < 64; y++) {
      bool live = x >= TANK_MX - OVERVIEW_TANK_HALF &&
                  x <= TANK_MX + OVERVIEW_TANK_HALF &&
                  y >= TANK_MY - OVERVIEW_TANK_HALF &&
                  y <= TANK_MY + OVERVIEW_TANK_HALF;
      om->flags[x][y] = live ? (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT) : 0;
    }
  }
  om->flags[41][41] |= OVERVIEW_F_MINE;
  om->flags[38][43] |= OVERVIEW_F_MINE;
}

/* Rolling ground with a plateau, for the height pictures. */
static void sampleHeights(uint8_t *heights) {
  int x, y;
  for (x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (y = 0; y < MAP_ARRAY_SIZE; y++) {
      float wave = 6.0f + 5.0f * sinf((float)x * 0.35f) * cosf((float)y * 0.3f);
      int h = (int)(wave + 0.5f);
      if (x >= 30 && x <= 38 && y >= 30 && y <= 38) h = 24;
      SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)h;
    }
  }
}

/* The sample map's ground and everything standing on it, as one mesh. */
static bool sampleScene(Scene3dMesh *scene, const OverviewMap *om,
                        const uint8_t *heights) {
  static struct screenLgmObj walker, chute;
  static struct screenBulletsObj shell, bangs[3];
  screenTanks tanks;
  screenLgm lgms = &walker;
  screenBullets bullets = &shell;
  Scene3dPlacement placed[32];
  Scene3dMesh part;
  int cx, cy, count, i;
  bool ok = true;

  scene3dMeshInit(&part);
  scene3dMeshClear(scene);
  for (cy = 0; cy < 4 && ok; cy++) {
    for (cx = 0; cx < 4 && ok; cx++) {
      ok = scene3dGroundBuildChunk(&part, om, NULL, heights, cx, cy) &&
           scene3dMeshAppend(scene, &part, NULL, NULL);
    }
  }

  memset(&tanks, 0, sizeof(tanks));
  tanks.numTanksScreen = 3;
  tanks.pos[0].mx = TANK_MX;
  tanks.pos[0].my = TANK_MY;
  tanks.pos[0].angle = 24;
  tanks.pos[0].frame = TANK_SELF_2;
  tanks.pos[1].mx = 42;
  tanks.pos[1].my = 36;
  tanks.pos[1].wx = 100;
  tanks.pos[1].angle = 150;
  tanks.pos[1].frame = TANK_EVIL_9;
  tanks.pos[2].mx = 47;
  tanks.pos[2].my = 36;
  tanks.pos[2].angle = 128;
  tanks.pos[2].frame = TANK_GOODBOAT_8;

  memset(&walker, 0, sizeof(walker));
  memset(&chute, 0, sizeof(chute));
  walker.mx = 41;
  walker.my = 38;
  walker.wx = 120;
  walker.frame = LGM0;
  walker.next = &chute;
  chute.mx = 38;
  chute.my = 39;
  chute.frame = LGM3;

  memset(&shell, 0, sizeof(shell));
  memset(bangs, 0, sizeof(bangs));
  shell.mx = 41;
  shell.my = 39;
  shell.wx = 200;
  shell.frame = SHELL_DIR2;
  shell.next = &bangs[0];
  for (i = 0; i < 3; i++) {
    static const BYTE kFrame[3] = { SHELL_EXPLOSION1, SHELL_EXPLOSION4,
                                    SHELL_EXPLOSION8 };
    bangs[i].mx = (BYTE)(39 + i * 2);
    bangs[i].my = 36;
    bangs[i].frame = kFrame[i];
    bangs[i].next = i < 2 ? &bangs[i + 1] : NULL;
  }

  count = scene3dEntitiesBuild(placed, 32, &tanks, &lgms, &bullets, om, heights);
  for (i = 0; i < count && i < 32 && ok; i++) {
    const Scene3dPlacement *p = &placed[i];
    scene3dMeshClear(&part);
    ok = scene3dModelBuild(&part, (Scene3dModelKind)p->kind, p->param,
                           p->rgba) &&
         scene3dMeshAppendAt(scene, &part, p->pos[0], p->pos[1], p->pos[2],
                             p->heading, 1.0f, NULL);
  }
  scene3dMeshFree(&part);
  return ok;
}

/* ---- the outputs ---- */

static bool writeObj(const Scene3dMesh *m, const char *dir, const char *name) {
  char path[1024];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  if (!scene3dMeshWriteObj(m, path)) return false;
  printf("wrote %s (%u vertices, %u triangles)\n", path, (unsigned)m->vertCount,
         (unsigned)(m->indexCount / 3));
  return true;
}

/* Every model in two rows on a grey floor, each as an OBJ and all in one
 * picture. */
static bool dumpModels(const char *dir) {
  static const struct {
    const char      *name;
    Scene3dModelKind kind;
    int              param;
  } kModels[] = {
    { "tank", SCENE3D_MODEL_TANK, 0 },
    { "tank_boat", SCENE3D_MODEL_TANK_BOAT, 0 },
    { "boat", SCENE3D_MODEL_BOAT, 0 },
    { "builder", SCENE3D_MODEL_BUILDER, 0 },
    { "builder_chute", SCENE3D_MODEL_BUILDER_CHUTE, 0 },
    { "pill_0", SCENE3D_MODEL_PILL, 0 },
    { "pill_5", SCENE3D_MODEL_PILL, 5 },
    { "pill_10", SCENE3D_MODEL_PILL, 10 },
    { "pill_15", SCENE3D_MODEL_PILL, 15 },
    { "base", SCENE3D_MODEL_BASE, 0 },
    { "tree_0", SCENE3D_MODEL_TREE, 0 },
    { "tree_1", SCENE3D_MODEL_TREE, 1 },
    { "tree_2", SCENE3D_MODEL_TREE, 2 },
    { "tree_3", SCENE3D_MODEL_TREE, 3 },
    { "mine", SCENE3D_MODEL_MINE, 0 },
    { "shell", SCENE3D_MODEL_SHELL, 0 },
    { "explosion_0", SCENE3D_MODEL_EXPLOSION, 0 },
    { "explosion_3", SCENE3D_MODEL_EXPLOSION, 3 },
    { "explosion_7", SCENE3D_MODEL_EXPLOSION, 7 },
  };
  static const uint8_t kTeam[4] = { 62, 110, 196, 255 };
  static const uint8_t kFloor[4] = { 170, 170, 164, 255 };
  const int perRow = 7;
  const int total = (int)(sizeof(kModels) / sizeof(kModels[0]));
  Scene3dMesh one, sheet;
  Image img;
  float view[16], proj[16], viewProj[16];
  float eye[3] = { 4.2f, 3.6f, 6.4f }, target[3] = { 4.2f, 0.2f, 1.3f };
  float up[3] = { 0.0f, 1.0f, 0.0f };
  float lo[3] = { -1.0f, -0.02f, -1.0f }, hi[3] = { 9.4f, 0.0f, 4.0f };
  bool ok = true;
  int i;

  scene3dMeshInit(&one);
  scene3dMeshInit(&sheet);
  ok = scene3dMeshAddBox(&sheet, lo, hi, kFloor, SCENE3D_FACE_UP);
  for (i = 0; i < total && ok; i++) {
    char name[64];
    bool inAir = kModels[i].kind == SCENE3D_MODEL_SHELL ||
                 kModels[i].kind == SCENE3D_MODEL_EXPLOSION;
    scene3dMeshClear(&one);
    ok = scene3dModelBuild(&one, kModels[i].kind, kModels[i].param, kTeam);
    snprintf(name, sizeof(name), "model_%s.obj", kModels[i].name);
    ok = ok && writeObj(&one, dir, name);
    /* Turned a little so that fronts and sides both show. */
    ok = ok && scene3dMeshAppendAt(&sheet, &one, (float)(i % perRow) * 1.4f,
                                   inAir ? 0.5f : 0.0f,
                                   (float)(i / perRow) * 1.35f, -0.6f, 1.0f,
                                   NULL);
  }
  if (ok && imageCreate(&img, 1500, 800)) {
    imageClear(&img, 34, 38, 46);
    scene3dMatLookAt(view, eye, target, up);
    scene3dMatPerspective(proj, 0.75f, 1500.0f / 800.0f, 0.1f, 50.0f);
    scene3dMatMul(viewProj, proj, view);
    imageDrawMesh(&img, &sheet, viewProj);
    ok = imageWrite(&img, dir, "models.ppm");
    imageFree(&img);
  }
  scene3dMeshFree(&one);
  scene3dMeshFree(&sheet);
  return ok;
}

/* The sample map through the camera rig at one slide. */
static bool dumpView(const Scene3dMesh *scene, const uint8_t *heights,
                     float slide, const char *dir, const char *name) {
  Scene3dCamera cam;
  Image img;
  float x = (float)TANK_MX + 0.5f, z = (float)TANK_MY + 0.5f;
  bool ok;

  if (!imageCreate(&img, 1280, 720)) return false;
  imageClear(&img, 150, 186, 220);
  scene3dCameraInit(&cam);
  scene3dCameraSetViewport(&cam, 1280.0f, 720.0f);
  scene3dCameraSetSlide(&cam, slide);
  scene3dCameraUpdate(&cam, x, scene3dGroundHeightAt(heights, x, z), z,
                      scene3dEntityHeadingFromAngle(24), 0.0f);
  imageDrawMesh(&img, scene, cam.viewProj);
  ok = imageWrite(&img, dir, name);
  imageFree(&img);
  return ok;
}

int main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : ".";
  OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
  uint8_t *heights = (uint8_t *)calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
  Scene3dMesh scene;
  bool ok;

  if (om == NULL || heights == NULL) return 1;
  scene3dMeshInit(&scene);
  sampleMap(om);
  sampleHeights(heights);

  ok = dumpModels(dir);

  ok = ok && scene3dGroundBuildChunk(&scene, om, NULL, NULL, 2, 2) &&
       writeObj(&scene, dir, "chunk_2_2.obj");

  ok = ok && sampleScene(&scene, om, NULL) &&
       writeObj(&scene, dir, "scene_flat.obj") &&
       dumpView(&scene, NULL, 0.0f, dir, "scene_slide_000.ppm") &&
       dumpView(&scene, NULL, 0.25f, dir, "scene_slide_025.ppm") &&
       dumpView(&scene, NULL, 0.5f, dir, "scene_slide_050.ppm") &&
       dumpView(&scene, NULL, 0.75f, dir, "scene_slide_075.ppm") &&
       dumpView(&scene, NULL, 1.0f, dir, "scene_slide_100.ppm");

  ok = ok && sampleScene(&scene, om, heights) &&
       writeObj(&scene, dir, "scene_heights.obj") &&
       dumpView(&scene, heights, 0.0f, dir, "heights_slide_000.ppm") &&
       dumpView(&scene, heights, 0.4f, dir, "heights_slide_040.ppm");

  scene3dMeshFree(&scene);
  free(heights);
  free(om);
  if (!ok) fprintf(stderr, "scene3d dump failed\n");
  return ok ? 0 : 1;
}
