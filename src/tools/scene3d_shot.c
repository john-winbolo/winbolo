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
 *Name:          Scene3D Shot
 *Filename:      scene3d_shot.c
 *Purpose:
 *  Draws a small built-in scene through scene3d_gpu with no
 *  window and writes the picture as a PNG, so the 3D view's
 *  drawer can be looked at, and tested, on a machine with no
 *  display.
 *
 *  The scene is an 8x8 square board laid out to show which
 *  way round the picture is:
 *    a red block on the east edge   (high x)
 *    a blue block on the south edge (high z)
 *    a yellow pole at the north-west corner, 2 units up
 *    grey wall blocks, SCENE3D_WALL_HEIGHT tall
 *    the tile sheet lying flat on the ground, its left edge
 *      to the west and its top edge to the north
 *    a round cut-out sprite standing upright
 *    a dark blended shadow under the single wall block
 *
 *  Usage:
 *    Scene3dShot [--out file.png] [--size WxH]
 *                [--eye x,y,z] [--target x,y,z] [--up x,y,z]
 *                [--fov degrees] [--msaa 1|2|4|8]
 *                [--fog start,end] [--tile path/to/tile.bmp]
 *                [--compose] [--tiles-out file.txt]
 *    Scene3dShot --scene sample|models|effects|hero|pills|mines|birds
 *                [--slide 0..1] [--zoom z] ...
 *    Scene3dShot --map file.map [--focus mx,my] [--slide 0..1] ...
 *    Scene3dShot --selftest [--out file.png]
 *
 *  --scene sample draws a hand-made piece of map with one of
 *  everything on it, and --map a map file, both drawn by the
 *  game's own 3D view (scene3d_view.h) on a 2D renderer with
 *  no window, as the game draws its frames, seen through its
 *  camera rig: --slide 0 is the chase camera and 1 is
 *  straight down. The ring round the player's tank and the
 *  labels over the tanks, pillboxes and bases are drawn as
 *  the game draws them (the labels in SDL's own small font)
 *  unless --no-ring or --no-labels leaves them out. --top-down
 *  looks straight down with north up at every slide and
 *  --top-angle is how far below the horizon the camera looks
 *  at slide 1, as the 3D view's own two settings do.
 *  --sight-shadows marks strips of ground near the tank as
 *  out of its sight, as line of sight leaves behind a
 *  pillbox. --zoom moves
 *  the eye along its line of sight as the 3D view's zoom
 *  does: 1 is the rig's own distance, 2 the game's furthest
 *  zoom step, and the view takes up to 64; from far enough
 *  out the clouds lie under the eye. --no-clouds
 *  leaves the clouds on their sheet out, under the eye and
 *  overhead, and --no-overhead only those overhead, as the
 *  view's two cloud settings do. --no-wind stands the trees
 *  and ground cover still, as the view's wind setting off
 *  does; flags fly either way. --hull-follows draws each
 *  tank's hull facing its sixteenth of a turn and its turret
 *  and gun the exact facing, as the view's Hull Follows
 *  Travel setting does, for a tank model with a turret. --heading
 *  turns the tank the camera follows (0..255, 0 is north).
 *  --scene pills stands pillboxes on each ground a pillbox
 *  can be put down on, drawn as that ground, round a tank
 *  looking north at them; --pill-ground draws the ground
 *  under the pillboxes of the sample map or a map file the
 *  same way, where without it they stand on grass.
 *  --scene mines lays mines on grass beside each kind of
 *  ground and on each kind, round a tank looking north.
 *  --scene models stands every model in rows on a floor, and
 *  --scene effects the shell and each stage of the explosion
 *  in a row, west to east, with a puff of smoke in front of
 *  stage 2 and behind stage 5; these, --scene birds and the
 *  board are drawn by scene3d_gpu itself.
 *  --eye and --target replace the rig's camera when given.
 *  --time sets the frame's clock, in seconds. --all-live
 *  draws no ground as remembered. The ground is painted
 *  unless --tiles asks for it to be drawn from the tile
 *  sheet. A beam of light stands over each base near the
 *  focus, as the game's view draws it, unless --no-beams
 *  leaves them out.
 *
 *  --skin <skin> draws the scenes with a skin, a folder, a
 *  .wsf or a .zip, read as the game reads one through the
 *  skin host (scene3d_skin_host.h): its 3d/ models where it
 *  has them, the painted ground with its images and the
 *  colours of its skin.ini's [Scene3d] sections. With no
 *  --skin, WINBOLO_DEBUG_SKIN3D names one as it does in the
 *  game.
 *
 *  --compose shows the scene the way the game does: an SDL
 *  GPU 2D renderer on the same device draws the off-screen
 *  target as an ordinary texture, with 2D drawing over it,
 *  and the PNG is that renderer's picture.
 *
 *  --vram prints after the picture the video memory the
 *  drawer has asked for, by kind (scene3d_vram.h).
 *
 *  --selftest draws the board from straight above with north
 *  up and exits non-zero when the picture is blank, or when
 *  the red block is not right of centre or the blue block is
 *  not below it.
 *********************************************************/

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "screenbullet.h"
#include "screencalc.h"
#include "screenlgm.h"
#include "screentank.h"

#include "sprite_positions.h"
#include "../gui/tiles.h"
#include "../gui/sdl3/scene3d/scene3d_camera.h"
#include "../gui/sdl3/scene3d/scene3d_chimney.h"
#include "../gui/sdl3/scene3d/scene3d_entities.h"
#include "../gui/sdl3/scene3d/scene3d_flags.h"
#include "../gui/sdl3/scene3d/scene3d_flood.h"
#include "../gui/sdl3/scene3d/scene3d_gpu.h"
#include "../gui/sdl3/scene3d/scene3d_gpu_plain.h"
#include "../gui/sdl3/scene3d/scene3d_ground.h"
#include "../gui/sdl3/scene3d/scene3d_reveal.h"
#include "../gui/sdl3/scene3d/scene3d_mesh.h"
#include "../gui/sdl3/scene3d/scene3d_models.h"
#include "../gui/sdl3/scene3d/scene3d_palette.h"
#include "../gui/sdl3/scene3d/scene3d_gltf.h"
#include "../gui/sdl3/scene3d/scene3d_look.h"
#include "../gui/sdl3/scene3d/scene3d_skin.h"
#include "../gui/sdl3/scene3d/scene3d_view.h"
#include "../gui/sdl3/scene3d/scene3d_view_input.h"
#include "../gui/sdl3/scene3d/scene3d_view_parts.h"
#include "../gui/sdl3/skin_scene3d.h"
#include "../gui/sdl3/skin_source.h"
#include "../gui/sdl3/scene3d_skin_host.h"
#include "../third_party/stb/stb_image_write.h"
#include "nanosvg.h"
#include "nanosvgrast.h"

#define BOARD_SIZE 8

/* ---- vectors and matrices (column-major, column vectors) ---- */

typedef struct Vec3 {
  float x, y, z;
} Vec3;

static Vec3 v3(float x, float y, float z) {
  Vec3 v = {x, y, z};
  return v;
}

static Vec3 v3Sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }

static float v3Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

static Vec3 v3Cross(Vec3 a, Vec3 b) {
  return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x);
}

static Vec3 v3Normalise(Vec3 a) {
  float len = sqrtf(v3Dot(a, a));
  return len > 0.0f ? v3(a.x / len, a.y / len, a.z / len) : a;
}

static void matIdentity(float m[16]) {
  memset(m, 0, 16 * sizeof(float));
  m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* out = a * b */
static void matMul(float out[16], const float a[16], const float b[16]) {
  float r[16];
  for (int col = 0; col < 4; col++) {
    for (int row = 0; row < 4; row++) {
      float sum = 0.0f;
      for (int k = 0; k < 4; k++) {
        sum += a[k * 4 + row] * b[col * 4 + k];
      }
      r[col * 4 + row] = sum;
    }
  }
  memcpy(out, r, sizeof r);
}

/* A right-handed view matrix: the camera looks along -Z of its own space. */
static void matLookAt(float m[16], Vec3 eye, Vec3 target, Vec3 up) {
  Vec3 f = v3Normalise(v3Sub(target, eye));
  Vec3 s = v3Normalise(v3Cross(f, up));
  Vec3 u = v3Cross(s, f);
  matIdentity(m);
  m[0] = s.x;  m[4] = s.y;  m[8] = s.z;   m[12] = -v3Dot(s, eye);
  m[1] = u.x;  m[5] = u.y;  m[9] = u.z;   m[13] = -v3Dot(u, eye);
  m[2] = -f.x; m[6] = -f.y; m[10] = -f.z; m[14] = v3Dot(f, eye);
}

/* A right-handed perspective matrix into SDL GPU clip space: y up, depth 0
 * at the near plane and 1 at the far plane. */
static void matPerspective(float m[16], float fovYDegrees, float aspect,
                           float nearZ, float farZ) {
  float f = 1.0f / tanf(fovYDegrees * 3.14159265f / 360.0f);
  memset(m, 0, 16 * sizeof(float));
  m[0] = f / aspect;
  m[5] = f;
  m[10] = farZ / (nearZ - farZ);
  m[11] = -1.0f;
  m[14] = nearZ * farZ / (nearZ - farZ);
}

/* ---- mesh building ---- */

static void meshFree(Scene3dMesh *mesh) {
  free(mesh->verts);
  free(mesh->indices);
  memset(mesh, 0, sizeof *mesh);
}

static void meshReserve(Scene3dMesh *mesh, uint32_t verts, uint32_t indices) {
  if (mesh->vertCount + verts > mesh->vertCap) {
    mesh->vertCap = (mesh->vertCount + verts) * 2;
    mesh->verts = realloc(mesh->verts, mesh->vertCap * sizeof(Scene3dVertex));
  }
  if (mesh->indexCount + indices > mesh->indexCap) {
    mesh->indexCap = (mesh->indexCount + indices) * 2;
    mesh->indices = realloc(mesh->indices, mesh->indexCap * sizeof(uint32_t));
  }
  if (mesh->verts == NULL || mesh->indices == NULL) {
    fprintf(stderr, "Scene3dShot: out of memory\n");
    exit(1);
  }
}

/* Appends a four-sided face. The corners go round the face
 * counter-clockwise as seen from the side it faces; the normal is worked out
 * from that order. uv is four pairs in the same order, or NULL for a face
 * with no texture. lit false leaves the normal at zero, which the shader
 * draws at full brightness. */
static void meshAddQuad(Scene3dMesh *mesh, const Vec3 corners[4],
                        const float *uv, const uint8_t rgba[4], bool lit) {
  meshReserve(mesh, 4, 6);
  Vec3 normal = v3(0.0f, 0.0f, 0.0f);
  if (lit) {
    normal = v3Normalise(v3Cross(v3Sub(corners[1], corners[0]),
                                 v3Sub(corners[2], corners[0])));
  }
  uint32_t base = mesh->vertCount;
  for (int i = 0; i < 4; i++) {
    Scene3dVertex *v = &mesh->verts[mesh->vertCount++];
    v->pos[0] = corners[i].x;
    v->pos[1] = corners[i].y;
    v->pos[2] = corners[i].z;
    v->normal[0] = normal.x;
    v->normal[1] = normal.y;
    v->normal[2] = normal.z;
    v->uv[0] = uv != NULL ? uv[i * 2] : SCENE3D_UV_NONE;
    v->uv[1] = uv != NULL ? uv[i * 2 + 1] : SCENE3D_UV_NONE;
    v->tag[0] = SCENE3D_TAG_NONE;
    v->tag[1] = 0.0f;
    memcpy(v->rgba, rgba, 4);
  }
  static const uint32_t order[6] = {0, 1, 2, 0, 2, 3};
  for (int i = 0; i < 6; i++) {
    mesh->indices[mesh->indexCount++] = base + order[i];
  }
}

/* A flat face on the ground plane at height y, facing up. In a picture taken
 * from above with north at the top, uv (0,0) is its top-left corner. */
static void meshAddGroundQuad(Scene3dMesh *mesh, float x0, float z0, float x1,
                              float z1, float y, bool textured,
                              const uint8_t rgba[4]) {
  Vec3 corners[4] = {v3(x0, y, z0), v3(x0, y, z1), v3(x1, y, z1),
                     v3(x1, y, z0)};
  static const float uv[8] = {0, 0, 0, 1, 1, 1, 1, 0};
  meshAddQuad(mesh, corners, textured ? uv : NULL, rgba, true);
}

/* An axis-aligned box, every face wound counter-clockwise seen from
 * outside. */
static void meshAddBox(Scene3dMesh *mesh, Vec3 lo, Vec3 hi,
                       const uint8_t rgba[4]) {
  Vec3 top[4] = {v3(lo.x, hi.y, lo.z), v3(lo.x, hi.y, hi.z),
                 v3(hi.x, hi.y, hi.z), v3(hi.x, hi.y, lo.z)};
  Vec3 bottom[4] = {v3(lo.x, lo.y, lo.z), v3(hi.x, lo.y, lo.z),
                    v3(hi.x, lo.y, hi.z), v3(lo.x, lo.y, hi.z)};
  Vec3 south[4] = {v3(lo.x, lo.y, hi.z), v3(hi.x, lo.y, hi.z),
                   v3(hi.x, hi.y, hi.z), v3(lo.x, hi.y, hi.z)};
  Vec3 north[4] = {v3(hi.x, lo.y, lo.z), v3(lo.x, lo.y, lo.z),
                   v3(lo.x, hi.y, lo.z), v3(hi.x, hi.y, lo.z)};
  Vec3 east[4] = {v3(hi.x, lo.y, hi.z), v3(hi.x, lo.y, lo.z),
                  v3(hi.x, hi.y, lo.z), v3(hi.x, hi.y, hi.z)};
  Vec3 west[4] = {v3(lo.x, lo.y, lo.z), v3(lo.x, lo.y, hi.z),
                  v3(lo.x, hi.y, hi.z), v3(lo.x, hi.y, lo.z)};
  meshAddQuad(mesh, top, NULL, rgba, true);
  meshAddQuad(mesh, bottom, NULL, rgba, true);
  meshAddQuad(mesh, south, NULL, rgba, true);
  meshAddQuad(mesh, north, NULL, rgba, true);
  meshAddQuad(mesh, east, NULL, rgba, true);
  meshAddQuad(mesh, west, NULL, rgba, true);
}

/* ---- the built-in scene ---- */

static const uint8_t kGrassLight[4] = {96, 160, 80, 255};
static const uint8_t kGrassDark[4] = {76, 136, 66, 255};
static const uint8_t kRed[4] = {220, 40, 40, 255};
static const uint8_t kBlue[4] = {40, 70, 230, 255};
static const uint8_t kYellow[4] = {240, 210, 40, 255};
static const uint8_t kWall[4] = {170, 170, 176, 255};
static const uint8_t kWhite[4] = {255, 255, 255, 255};
static const uint8_t kShadow[4] = {0, 0, 0, 110};

/* Where the red and blue blocks sit, for the self test. */
static const Vec3 kEastBlockTop = {7.5f, 0.5f, 4.0f};
static const Vec3 kSouthBlockTop = {4.0f, 0.5f, 7.5f};

/* The ground board and the solid blocks: one opaque untextured mesh. */
static void buildSolidMesh(Scene3dMesh *mesh) {
  for (int z = 0; z < BOARD_SIZE; z++) {
    for (int x = 0; x < BOARD_SIZE; x++) {
      meshAddGroundQuad(mesh, (float)x, (float)z, (float)x + 1.0f,
                        (float)z + 1.0f, 0.0f, false,
                        ((x + z) & 1) ? kGrassDark : kGrassLight);
    }
  }
  /* East: red. South: blue. Up: the yellow pole. */
  meshAddBox(mesh, v3(7.25f, 0.0f, 3.75f), v3(7.75f, 0.5f, 4.25f), kRed);
  meshAddBox(mesh, v3(3.75f, 0.0f, 7.25f), v3(4.25f, 0.5f, 7.75f), kBlue);
  meshAddBox(mesh, v3(0.0f, 0.0f, 0.0f), v3(0.25f, 2.0f, 0.25f), kYellow);
  /* A single wall square at (2,2) and a run of two at (5,1) and (6,1). */
  meshAddBox(mesh, v3(2.0f, 0.0f, 2.0f), v3(3.0f, SCENE3D_WALL_HEIGHT, 3.0f),
             kWall);
  meshAddBox(mesh, v3(5.0f, 0.0f, 1.0f), v3(7.0f, SCENE3D_WALL_HEIGHT, 2.0f),
             kWall);
}

/* The tile sheet flat on the ground, kept at its own shape. */
static void buildSheetMesh(Scene3dMesh *mesh, int sheetW, int sheetH) {
  float width = 5.0f;
  float depth = width * (float)sheetH / (float)sheetW;
  meshAddGroundQuad(mesh, 1.5f, 5.0f, 1.5f + width, 5.0f + depth, 0.01f, true,
                    kWhite);
}

/* An upright square facing south, for the cut-out sprite. */
static void buildSpriteMesh(Scene3dMesh *mesh) {
  Vec3 corners[4] = {v3(0.5f, 0.0f, 4.0f), v3(1.5f, 0.0f, 4.0f),
                     v3(1.5f, 1.0f, 4.0f), v3(0.5f, 1.0f, 4.0f)};
  static const float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
  meshAddQuad(mesh, corners, uv, kWhite, false);
}

/* A soft dark patch on the ground beside the single wall square. */
static void buildShadowMesh(Scene3dMesh *mesh) {
  meshAddGroundQuad(mesh, 1.8f, 2.2f, 3.3f, 3.5f, 0.02f, false, kShadow);
}

/* A 32x32 picture with a clear surround: an orange disc with a dark ring. */
static void makeDiscPixels(uint8_t *rgba, int size) {
  float mid = (float)(size - 1) * 0.5f;
  for (int y = 0; y < size; y++) {
    for (int x = 0; x < size; x++) {
      float d = sqrtf(((float)x - mid) * ((float)x - mid) +
                      ((float)y - mid) * ((float)y - mid)) / mid;
      uint8_t *p = &rgba[(y * size + x) * 4];
      if (d > 0.95f) {
        p[0] = p[1] = p[2] = p[3] = 0;
      } else if (d > 0.75f) {
        p[0] = 60; p[1] = 30; p[2] = 10; p[3] = 255;
      } else {
        p[0] = 240; p[1] = 140; p[2] = 30; p[3] = 255;
      }
    }
  }
}

/* Loads a BMP as packed RGBA. The caller frees the result. */
static uint8_t *loadBmpRgba(const char *path, int *w, int *h) {
  SDL_Surface *loaded = SDL_LoadBMP(path);
  if (loaded == NULL) {
    return NULL;
  }
  SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
  SDL_DestroySurface(loaded);
  if (rgba == NULL) {
    return NULL;
  }
  uint8_t *out = malloc((size_t)rgba->w * (size_t)rgba->h * 4);
  if (out != NULL) {
    for (int y = 0; y < rgba->h; y++) {
      memcpy(out + (size_t)y * (size_t)rgba->w * 4,
             (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
             (size_t)rgba->w * 4);
    }
    *w = rgba->w;
    *h = rgba->h;
  }
  SDL_DestroySurface(rgba);
  return out;
}

/* ---- a piece of map, as terrain ---- */

/* How far from the focus square the ground is built, in squares. */
#define MAP_BUILD_HALF 56
#define MAP_MODELS_MAX 640
/* The most placements a play's frame takes from the entity builder. */
#define PLAY_PLACED_MAX 640

/* Terrain the way a map file holds it, before any square is given a tile. */
typedef struct ShotMap {
  uint8_t terrain[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE]; /* [x][y], mines taken off */
  uint8_t mine[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
  uint8_t item[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];    /* a pill or base tile, or
                                                      0 for neither */
  int     focusX, focusY; /* the square the camera's tank stands on */
} ShotMap;

static bool shotIsBaseTile(uint8_t tile) {
  return tile == BASE_GOOD || tile == BASE_NEUTRAL || tile == BASE_EVIL;
}

/* A square's terrain as its neighbours read it: off the map is deep sea and a
 * base counts as road, as in the game. */
static uint8_t shotTerrainAt(const ShotMap *m, int x, int y) {
  if (x < 0 || x >= MAP_ARRAY_SIZE || y < 0 || y >= MAP_ARRAY_SIZE) {
    return DEEP_SEA;
  }
  if (shotIsBaseTile(m->item[x][y])) {
    return ROAD;
  }
  return m->terrain[x][y];
}

/* The tile the game would draw on a square with no pillbox or base on it:
 * the terrain and its eight neighbours through the same calculators the game
 * uses. */
static uint8_t shotGroundTileAt(const ShotMap *m, int x, int y) {
  uint8_t al = shotTerrainAt(m, x - 1, y - 1), a = shotTerrainAt(m, x, y - 1);
  uint8_t ar = shotTerrainAt(m, x + 1, y - 1), l = shotTerrainAt(m, x - 1, y);
  uint8_t r = shotTerrainAt(m, x + 1, y), bl = shotTerrainAt(m, x - 1, y + 1);
  uint8_t b = shotTerrainAt(m, x, y + 1), br = shotTerrainAt(m, x + 1, y + 1);
  switch (m->terrain[x][y]) {
    case ROAD:     return screenCalcRoad(al, a, ar, l, r, bl, b, br);
    case BUILDING: return screenCalcBuilding(al, a, ar, l, r, bl, b, br);
    case FOREST:   return screenCalcForest(al, a, ar, l, r, bl, b, br);
    case RIVER:    return screenCalcRiver(al, a, ar, l, r, bl, b, br);
    case DEEP_SEA: return screenCalcDeepSea(al, a, ar, l, r, bl, b, br);
    case BOAT:     return screenCalcBoat(al, a, ar, l, r, bl, b, br);
    case CRATER:   return screenCalcCrater(al, a, ar, l, r, bl, b, br);
    default:       return m->terrain[x][y];
  }
}

/* The tile the game would draw on a square: its pillbox or base, or else its
 * ground. */
static uint8_t shotTileAt(const ShotMap *m, int x, int y) {
  if (m->item[x][y] != 0) {
    return m->item[x][y];
  }
  return shotGroundTileAt(m, x, y);
}

static void shotFill(ShotMap *m, int x0, int y0, int x1, int y1,
                     uint8_t terrain) {
  for (int x = x0; x <= x1; x++) {
    for (int y = y0; y <= y1; y++) {
      m->terrain[x][y] = terrain;
    }
  }
}

/* Makes the squares a list of x,y pairs names the terrain given: what
 * --wreck and --rubble do. */
static void shotSetSquares(ShotMap *m, const char *list, uint8_t terrain) {
  const char *at = list;
  while (at != NULL && *at != '\0') {
    int x, y, used = 0;
    if (sscanf(at, "%d,%d%n", &x, &y, &used) != 2) return;
    if (x >= 0 && x < MAP_ARRAY_SIZE && y >= 0 && y < MAP_ARRAY_SIZE) {
      m->terrain[x][y] = terrain;
    }
    at += used;
    if (*at == ',') at++;
  }
}

/* Lays a mine on each square a list of x,y pairs names, whatever the
 * ground there: what --mines does. */
static void shotSetMines(ShotMap *m, const char *list) {
  const char *at = list;
  while (at != NULL && *at != '\0') {
    int x, y, used = 0;
    if (sscanf(at, "%d,%d%n", &x, &y, &used) != 2) return;
    if (x >= 0 && x < MAP_ARRAY_SIZE && y >= 0 && y < MAP_ARRAY_SIZE) {
      m->mine[x][y] = 1;
    }
    at += used;
    if (*at == ',') at++;
  }
}

/* Where the sample map's tank stands. */
#define SAMPLE_TANK_MX 40
#define SAMPLE_TANK_MY 40

/* An island about 60 squares across with one of everything on it, arranged
 * round the tank at (40, 40) so that the chase camera, looking north, and the
 * top-down camera both have most of it in view. */
static void shotSampleMap(ShotMap *m) {
  memset(m, 0, sizeof *m);
  memset(m->terrain, DEEP_SEA, sizeof m->terrain);
  m->focusX = SAMPLE_TANK_MX;
  m->focusY = SAMPLE_TANK_MY;

  shotFill(m, 6, 6, 62, 62, GRASS);
  /* A river down the east side with a bend, a pond, and a lake of deep sea
   * with river round it. */
  shotFill(m, 47, 6, 48, 34, RIVER);
  shotFill(m, 49, 33, 51, 34, RIVER);
  shotFill(m, 50, 35, 51, 62, RIVER);
  shotFill(m, 30, 27, 32, 28, RIVER);
  shotFill(m, 53, 20, 60, 28, RIVER);
  shotFill(m, 55, 22, 58, 26, DEEP_SEA);
  /* Roads: one east to west across the river, one north from it, one round
   * the buildings. */
  shotFill(m, 14, 42, 62, 42, ROAD);
  shotFill(m, 40, 24, 40, 42, ROAD);
  shotFill(m, 40, 30, 47, 30, ROAD);
  shotFill(m, 46, 30, 49, 30, ROAD);
  shotFill(m, 24, 42, 24, 56, ROAD);
  /* A bridge on its own, from grass to grass. */
  shotFill(m, 47, 14, 48, 14, ROAD);
  /* Two side by side along a river one square wide. */
  shotFill(m, 44, 8, 44, 20, RIVER);
  shotFill(m, 44, 13, 44, 14, ROAD);
  /* Three side by side on another; and on a wide river a row across, a run
   * with two corners in it, and a block of four with water all round. */
  shotFill(m, 20, 8, 20, 24, RIVER);
  shotFill(m, 20, 13, 20, 15, ROAD);
  shotFill(m, 10, 8, 13, 24, RIVER);
  shotFill(m, 10, 10, 13, 10, ROAD);
  shotFill(m, 10, 14, 12, 14, ROAD);
  shotFill(m, 12, 15, 12, 16, ROAD);
  m->terrain[13][16] = ROAD;
  shotFill(m, 11, 20, 12, 21, ROAD);
  /* A fort north west of the tank: a walled yard with a gap, damaged on its
   * east side. */
  shotFill(m, 31, 31, 37, 31, BUILDING);
  shotFill(m, 31, 32, 31, 37, BUILDING);
  shotFill(m, 31, 37, 35, 37, BUILDING);
  shotFill(m, 37, 32, 37, 33, BUILDING);
  m->terrain[37][34] = HALFBUILDING;
  m->terrain[37][35] = HALFBUILDING;
  m->terrain[37][36] = RUBBLE;
  m->terrain[36][37] = RUBBLE;
  m->terrain[37][37] = HALFBUILDING;
  shotFill(m, 33, 33, 34, 34, BUILDING);
  /* Walls on their own: a single block, a row, an L. */
  m->terrain[43][35] = BUILDING;
  shotFill(m, 42, 26, 45, 26, BUILDING);
  shotFill(m, 43, 37, 43, 38, BUILDING);
  m->terrain[44][38] = BUILDING;
  m->terrain[36][41] = HALFBUILDING;
  m->terrain[34][40] = RUBBLE;
  /* Forest: a big block south west, a strip north, scattered single trees. */
  shotFill(m, 26, 44, 34, 51, FOREST);
  shotFill(m, 28, 52, 32, 54, FOREST);
  shotFill(m, 33, 22, 38, 25, FOREST);
  m->terrain[38][39] = FOREST;
  m->terrain[42][44] = FOREST;
  m->terrain[44][33] = FOREST;
  m->terrain[45][34] = FOREST;
  /* The road runs through the big forest's edge. */
  shotFill(m, 36, 46, 38, 48, SWAMP);
  shotFill(m, 41, 36, 42, 36, CRATER);
  m->terrain[42][39] = CRATER;
  m->terrain[39][34] = CRATER;
  /* Boats moored on the river and one in the lake. */
  m->terrain[47][36] = RIVER;
  m->terrain[48][36] = RIVER;
  m->terrain[47][28] = BOAT;
  m->terrain[50][46] = BOAT;
  m->terrain[54][24] = BOAT;

  m->item[37][45] = PILL_EVIL_15;
  m->item[39][45] = PILL_EVIL_14 + 6; /* armour 8 */
  m->item[41][45] = PILL_EVIL_14 + 11; /* armour 3 */
  m->item[43][45] = PILL_EVIL_0;
  m->item[45][45] = PILL_GOOD_15;
  m->item[45][40] = PILL_GOOD_15 + 8; /* armour 7 */
  m->item[39][28] = PILL_EVIL_15;
  m->item[36][39] = BASE_GOOD;
  m->item[44][41] = BASE_NEUTRAL;
  m->item[53][38] = BASE_EVIL;
  m->item[34][35] = BASE_EVIL;

  /* Roads as a builder leaves them: a corner, a dead end and one square by
     itself. */
  shotFill(m, 18, 36, 18, 38, ROAD);
  shotFill(m, 19, 38, 21, 38, ROAD);
  m->terrain[21][35] = ROAD;

  m->mine[41][41] = 1;
  m->mine[38][43] = 1;
  m->mine[40][37] = 1;
}

/* Where the pillbox map's tank stands. */
#define PILLS_TANK_MX 40
#define PILLS_TANK_MY 50

/* A small island with pillboxes on every ground the game lets one be put
 * down on, north of a tank at (40, 50) looking north: in the middle of a
 * paved block of road and on a single road, on swamp, rubble, a crater,
 * forest and plain grass, and in a river, out in it and by its bank. */
static void shotPillsMap(ShotMap *m) {
  memset(m, 0, sizeof *m);
  memset(m->terrain, DEEP_SEA, sizeof m->terrain);
  m->focusX = PILLS_TANK_MX;
  m->focusY = PILLS_TANK_MY;

  shotFill(m, 22, 26, 60, 58, GRASS);
  /* The front row, nearest the tank. */
  shotFill(m, 33, 42, 37, 46, ROAD);    /* a paved block */
  m->item[35][44] = PILL_EVIL_15;
  shotFill(m, 40, 38, 40, 47, ROAD);    /* a single road, north to south */
  m->item[40][44] = PILL_GOOD_15;
  shotFill(m, 43, 43, 45, 45, SWAMP);
  m->item[44][44] = PILL_EVIL_14 + 6;   /* armour 8 */
  /* The second row. */
  shotFill(m, 34, 37, 36, 39, RUBBLE);
  m->item[35][38] = PILL_EVIL_15;
  shotFill(m, 37, 37, 38, 39, CRATER);
  m->item[38][38] = PILL_EVIL_15;
  shotFill(m, 42, 37, 44, 39, FOREST);
  m->item[43][38] = PILL_GOOD_15;
  m->item[30][44] = PILL_EVIL_15;      /* on plain grass */
  /* A river to the east: one pillbox out in it, one by its bank. */
  shotFill(m, 47, 32, 52, 48, RIVER);
  m->item[49][40] = PILL_EVIL_15;
  m->item[47][45] = PILL_GOOD_15;
  /* And one on the deep sea off the island's north shore. */
  m->item[40][25] = PILL_EVIL_15;
}

/* Where the mine map's tank stands. */
#define MINES_TANK_MX 40
#define MINES_TANK_MY 50

/* An island with mines laid on grass beside each kind of ground, north of a
 * tank at (40, 50) looking north, so that each mine's cross shows whole or
 * not: in three rows the other ground lies east of the mine, north east of
 * it and north of it. Each column is one kind: river, deep sea, a moored
 * boat, road, a crater, a wall, forest, swamp, rubble, a half building and
 * another mine. Behind them a row of mines lies on each of those grounds
 * (but the wall), a row of mines along a river's bank with a boat moored
 * by them, and the island's north shore has mines along it. */
static void shotMinesMap(ShotMap *m) {
  static const uint8_t kBeside[11] = { RIVER,  DEEP_SEA, BOAT,   ROAD,
                                       CRATER, BUILDING, FOREST, SWAMP,
                                       RUBBLE, HALFBUILDING, GRASS };
  int k;

  memset(m, 0, sizeof *m);
  memset(m->terrain, DEEP_SEA, sizeof m->terrain);
  m->focusX = MINES_TANK_MX;
  m->focusY = MINES_TANK_MY;

  shotFill(m, 18, 22, 62, 58, GRASS);
  for (k = 0; k < 11; k++) {
    int x = 24 + 3 * k;
    uint8_t t = kBeside[k];
    m->mine[x][45] = 1;
    m->terrain[x + 1][45] = t;
    m->mine[x][41] = 1;
    m->terrain[x + 1][40] = t;
    m->mine[x][37] = 1;
    m->terrain[x][36] = t;
    if (t == GRASS) {
      /* Another mine in place of other ground. */
      m->mine[x + 1][45] = 1;
      m->mine[x + 1][40] = 1;
      m->mine[x][36] = 1;
    }
    if (t != BUILDING && t != BOAT && t != DEEP_SEA) {
      /* A mine on the ground itself. */
      m->terrain[x][32] = t;
      m->mine[x][32] = 1;
    }
  }
  /* A river down the east side, mines along its west bank and a boat
     moored among them. */
  shotFill(m, 59, 26, 62, 52, RIVER);
  for (k = 28; k <= 50; k += 2) m->mine[58][k] = 1;
  m->terrain[59][41] = BOAT;
  /* The north shore. */
  for (k = 24; k <= 56; k += 2) m->mine[k][22] = 1;
}

/* Reads a map file's terrain, pillboxes and bases. The squares are left
 * where the file puts them (the game moves a map to the middle on loading).
 * Pillboxes are drawn hostile and bases neutral. */
static bool shotLoadMap(ShotMap *m, const char *path) {
  size_t size = 0;
  uint8_t *bytes = SDL_LoadFile(path, &size);
  if (bytes == NULL) {
    return false;
  }
  bool ok = false;
  memset(m, 0, sizeof *m);
  memset(m->terrain, DEEP_SEA, sizeof m->terrain);
  if (size < 12 || memcmp(bytes, "BMAPBOLO", 8) != 0 || bytes[8] != 1) {
    goto out;
  }
  size_t pills = bytes[9], bases = bytes[10], starts = bytes[11];
  size_t at = 12;
  if (at + pills * 5 + bases * 6 + starts * 3 > size) {
    goto out;
  }
  const uint8_t *pill = bytes + at;
  const uint8_t *base = pill + pills * 5;
  at += pills * 5 + bases * 6 + starts * 3;

  /* Runs: length, row, first column, column after the last, then nibbles. A
   * nibble under 8 starts that many + 1 squares each with its own terrain
   * nibble; 8 and over repeats the next nibble that many - 6 times. */
  for (;;) {
    if (at + 4 > size) goto out;
    uint8_t len = bytes[at], y = bytes[at + 1], x = bytes[at + 2];
    uint8_t endX = bytes[at + 3];
    if (len == 4 && y == 0xFF && x == 0xFF && endX == 0xFF) break;
    if (len < 4 || at + len > size) goto out;
    size_t nibbles = (size_t)(len - 4) * 2, n = 0;
    const uint8_t *data = bytes + at + 4;
#define NIBBLE(i) (((i) & 1) ? (data[(i) / 2] & 0x0F) : (data[(i) / 2] >> 4))
    int col = x;
    while (n < nibbles && col < endX) {
      int count = NIBBLE(n);
      n++;
      if (count < 8) {
        for (count++; count > 0 && n < nibbles && col < MAP_ARRAY_SIZE;
             count--, n++, col++) {
          m->terrain[col][y] = (uint8_t)NIBBLE(n);
        }
      } else if (n < nibbles) {
        uint8_t value = (uint8_t)NIBBLE(n);
        n++;
        for (count -= 6; count > 0 && col < MAP_ARRAY_SIZE; count--, col++) {
          m->terrain[col][y] = value;
        }
      }
    }
#undef NIBBLE
    at += len;
  }

  int minX = MAP_ARRAY_SIZE, minY = MAP_ARRAY_SIZE, maxX = -1, maxY = -1;
  for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
      uint8_t t = m->terrain[x][y];
      if (t >= MINE_START && t <= MINE_END) {
        m->terrain[x][y] = (uint8_t)(t - MINE_SUBTRACT);
        m->mine[x][y] = 1;
      }
      if (t != DEEP_SEA) {
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
      }
    }
  }
  for (size_t i = 0; i < bases; i++) {
    m->item[base[i * 6]][base[i * 6 + 1]] = BASE_NEUTRAL;
  }
  for (size_t i = 0; i < pills; i++) {
    int armour = pill[i * 5 + 3] > 15 ? 15 : pill[i * 5 + 3];
    m->item[pill[i * 5]][pill[i * 5 + 1]] =
        armour == 15 ? PILL_EVIL_15 : (uint8_t)(PILL_EVIL_0 - armour);
  }
  m->focusX = maxX >= 0 ? (minX + maxX) / 2 : MAP_ARRAY_SIZE / 2;
  m->focusY = maxY >= 0 ? (minY + maxY) / 2 : MAP_ARRAY_SIZE / 2;
  ok = true;

out:
  SDL_free(bytes);
  return ok;
}

/* Set by --sight-shadows. */
static bool gSightShadows = false;

/* Fills the map memory the view reads: tiles for every square within
 * MAP_BUILD_HALF of the focus, live inside the block the server would feed
 * and remembered outside it. */
static void shotFillOverview(OverviewMap *om, const ShotMap *m, bool allLive,
                             int liveHalf, bool pillGround) {
  memset(om, 0, sizeof *om);
  memset(om->tile, OVERVIEW_UNSEEN, sizeof om->tile);
  memset(om->under, OVERVIEW_UNSEEN, sizeof om->under);
  for (int x = 1; x < MAP_ARRAY_SIZE - 1; x++) {
    for (int y = 1; y < MAP_ARRAY_SIZE - 1; y++) {
      int dx = abs(x - m->focusX), dy = abs(y - m->focusY);
      if (dx > MAP_BUILD_HALF || dy > MAP_BUILD_HALF) {
        continue;
      }
      om->tile[x][y] = shotTileAt(m, x, y);
      /* With pillGround, the ground under each pillbox as the game's map
         memory keeps it; without, nothing is known of it and the pillbox
         stands on grass. */
      if (pillGround && scene3dGroundPillOfTile(m->item[x][y], NULL, NULL)) {
        om->under[x][y] = shotGroundTileAt(m, x, y);
      }
      bool live = allLive ||
                  (dx <= liveHalf && dy <= liveHalf);
      /* With sightShadows, strips of ground inside the block that the tank
         cannot see into, as line of sight leaves behind a pillbox or a
         wall: one square wide to the north-west, two wide to the north-east
         and a wedge to the east. */
      if (gSightShadows && live) {
        int sx = x - m->focusX, sy = y - m->focusY;
        if ((sx == -3 && sy <= -2) || ((sx == 3 || sx == 4) && sy <= -2) ||
            (sx >= 3 && sy >= 1 && sy <= 1 + (sx - 3) / 2)) {
          live = false;
        }
      }
      om->flags[x][y] = (uint8_t)((live ? (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT)
                                        : 0) |
                                  (m->mine[x][y] ? OVERVIEW_F_MINE : 0));
    }
  }
}

/* ---- the map scene on the GPU ---- */

/* The height layer the map scenes are built on: heights[mx * 256 + my], or
 * NULL for flat ground. */
static uint8_t *gHeights = NULL;

/* The models of --skin's folder, or NULL for the built-in ones. */
static Scene3dSkin *gSkin = NULL;

/* The skin's images on the GPU, by the skin's id for each, made the first
 * time a model from its file is built and kept for every other, as the
 * game's view keeps them. */
#define SHOT_TEXTURES_MAX 48
/* With the file's normal map and finish map, NULL for none. */
typedef struct ShotTexture {
  unsigned           id;
  Scene3dGpuTexture *texture;
  Scene3dGpuTexture *normal;
  Scene3dGpuTexture *finish;
  float              normalScale;
} ShotTexture;
static ShotTexture gShotTextures[SHOT_TEXTURES_MAX];
static int gShotTextureCount = 0;

/* A mesh made on the drawer, counted as kind of video memory
 * (scene3d_vram.h), as the game's view counts it. */
static Scene3dGpuMesh *shotMeshAs(Scene3dGpu *gpu, const Scene3dMesh *mesh,
                                  Scene3dVramKind kind) {
  Scene3dVramKind was = scene3dGpuVramUse(gpu, kind);
  Scene3dGpuMesh *made = scene3dGpuMeshCreate(gpu, mesh);
  scene3dGpuVramUse(gpu, was);
  return made;
}

static const ShotTexture *shotTexture(Scene3dGpu *gpu,
                                      const Scene3dSkinImage *image) {
  for (int i = 0; i < gShotTextureCount; i++) {
    if (gShotTextures[i].id == image->id) {
      return &gShotTextures[i];
    }
  }
  if (gShotTextureCount >= SHOT_TEXTURES_MAX) {
    return NULL;
  }
  ShotTexture *t = &gShotTextures[gShotTextureCount++];
  memset(t, 0, sizeof *t);
  t->id = image->id;
  Scene3dVramKind vramWas = scene3dGpuVramUse(gpu, SCENE3D_VRAM_SKIN);
  t->texture = scene3dGpuTextureCreateModel(gpu, image->rgba, image->width,
                                            image->height);
  if (image->normal != NULL) {
    t->normal = scene3dGpuTextureCreateModel(gpu, image->normal, image->width,
                                             image->height);
  }
  if (image->finish != NULL) {
    t->finish = scene3dGpuTextureCreateModel(gpu, image->finish, image->width,
                                             image->height);
  }
  scene3dGpuVramUse(gpu, vramWas);
  t->normalScale = image->normalScale;
  printf("skin: image %u, %dx%d, on the GPU%s%s\n", image->id, image->width,
         image->height, t->normal != NULL ? ", with a normal map" : "",
         t->finish != NULL ? ", with a finish map" : "");
  return t;
}

/* Puts a texture's maps on a draw, or takes them off for NULL. */
static void shotDrawMaps(Scene3dGpuDraw *draw, const ShotTexture *maps) {
  draw->normalMap = maps != NULL ? maps->normal : NULL;
  draw->finishMap = maps != NULL ? maps->finish : NULL;
  draw->normalScale = maps != NULL ? maps->normalScale : 0.0f;
}

/* The colours of --skin's world, from its skin.ini, or the built-in ones. */
static Scene3dLook gLook;
/* SCENE3D_ALIVE_* bits turned off whatever the skin says (--alive-off), to
 * draw a play without one of the world's small happenings. */
static uint32_t gAliveOff;

/* The skin's look is the miniature one, where the tanks and the wreck are
 * the fuller models (scene3dModelFullParam), as the game's view builds
 * them. */
static bool gFullModels = false;



typedef struct MapScene {
  Scene3dGpuMesh    *floor;
  Scene3dGpuMesh    *model[MAP_MODELS_MAX];
  float              modelMat[MAP_MODELS_MAX][16];
  uint32_t           modelFlags[MAP_MODELS_MAX]; /* SCENE3D_DRAW_* */
  Scene3dGpuTexture *modelTex[MAP_MODELS_MAX];   /* the skin's image or NULL;
                                                    not the scene's own */
  const ShotTexture *modelMaps[MAP_MODELS_MAX];  /* and its maps, or NULL */
  float              modelTrack[MAP_MODELS_MAX][2][4]; /* Scene3dGpuDraw's */
  float              modelSwell[MAP_MODELS_MAX][4];    /* Scene3dGpuDraw's */
  float              modelGun[MAP_MODELS_MAX][4];      /* Scene3dGpuDraw's */
  int                modelCount;
  uint32_t           triangles;
} MapScene;

static void mapSceneFree(Scene3dGpu *gpu, MapScene *scene) {
  scene3dGpuMeshDestroy(gpu, scene->floor);
  for (int i = 0; i < scene->modelCount; i++) {
    scene3dGpuMeshDestroy(gpu, scene->model[i]);
  }
  memset(scene, 0, sizeof *scene);
}

/* The player's own tank, on land or on its boat, and the pennant on its
 * aerial in the colour the game's view draws them in (scene3dViewOwnColour),
 * in place of the colour the entity builder gives them; or with
 * --own-colour, in that colour. */
static bool gOwnColourGiven = false;
static uint8_t gOwnColour[4] = {0, 0, 0, 255};

/* With --gunsight, where the gunsight is: the square and the pixel in it
 * (0..15) of its corner, as a snapshot gives them. */
static bool gGunsightGiven = false;
static BYTE gGunsight[4];

static const uint8_t *shotOwnColour(Scene3dModelKind kind,
                                    const uint8_t rgba[4]) {
  if (memcmp(rgba, kScene3dColourSelf, 4) == 0 &&
      (kind == SCENE3D_MODEL_TANK || kind == SCENE3D_MODEL_TANK_BOAT ||
       kind == SCENE3D_MODEL_AERIAL)) {
    return gOwnColourGiven ? gOwnColour : scene3dViewOwnColour();
  }
  return rgba;
}

/* --tank-pictures: what each player's tank flies on its aerial, by player
 * number, as the game gives its view (scene3dViewSetTankPicture): a
 * country's two letters for its flag, bot+ or bot- for the bot chip as an
 * ally's or an enemy's, and - for none, the pennant. Each picture is made the
 * game's way: the flag rasterized from data/flags, the chip from data/ui at
 * the size the game's tank label has it, laid on the flag's backing
 * (scene3dTankPictureCompose). */
static char gTankPictureCode[MAX_TANKS][8];

static bool shotTankPicturesParse(const char *list) {
  int n = 0;
  memset(gTankPictureCode, 0, sizeof gTankPictureCode);
  while (*list != '\0' && n < MAX_TANKS) {
    size_t len = strcspn(list, ",");
    if (len >= sizeof gTankPictureCode[0]) return false;
    if (!(len == 1 && list[0] == '-')) {
      memcpy(gTankPictureCode[n], list, len);
    }
    n++;
    list += len;
    if (*list == ',') list++;
  }
  return true;
}

/* An SVG under data/, beside the program or under the current directory,
 * rasterized as big as fits in the middle of w by h pixels. */
static bool shotRasterizeSvg(const char *name, int w, int h, uint8_t *rgba) {
  char path[1024];
  const char *base = SDL_GetBasePath();
  snprintf(path, sizeof path, "%sdata/%s", base != NULL ? base : "", name);
  NSVGimage *image = nsvgParseFromFile(path, "px", 96.0f);
  if (image == NULL) {
    snprintf(path, sizeof path, "data/%s", name);
    image = nsvgParseFromFile(path, "px", 96.0f);
  }
  if (image == NULL || image->width < 1.0f || image->height < 1.0f) {
    if (image != NULL) nsvgDelete(image);
    return false;
  }
  float scale = (float)w / image->width;
  if ((float)h / image->height < scale) scale = (float)h / image->height;
  NSVGrasterizer *rast = nsvgCreateRasterizer();
  memset(rgba, 0, (size_t)w * (size_t)h * 4);
  if (rast != NULL) {
    nsvgRasterize(rast, image, ((float)w - image->width * scale) * 0.5f,
                  ((float)h - image->height * scale) * 0.5f, scale, rgba, w, h,
                  w * 4);
    nsvgDeleteRasterizer(rast);
  }
  nsvgDelete(image);
  return rast != NULL;
}

/* The picture player playerNum's tank flies, SCENE3D_TANK_PICTURE_W by _H
 * pixels of R, G, B, A, or NULL for the pennant. The same buffer each
 * call. */
static const uint8_t *shotTankPictureRgba(int playerNum) {
  static uint8_t drawn[SCENE3D_TANK_PICTURE_W * SCENE3D_TANK_PICTURE_H * 4];
  static uint8_t picture[SCENE3D_TANK_PICTURE_W * SCENE3D_TANK_PICTURE_H * 4];
  static const uint8_t backing[3] = {SCENE3D_PAL_TANK_FLAG_BACKING};
  /* The chip as tall as the flag, as the game rasterizes it for one
     (sdl3ImguiCreateBotIconSurface). */
  enum { CHIP = SCENE3D_TANK_PICTURE_H };
  if (playerNum < 0 || playerNum >= MAX_TANKS ||
      gTankPictureCode[playerNum][0] == '\0') {
    return NULL;
  }
  const char *code = gTankPictureCode[playerNum];
  bool made = false;
  if (strcmp(code, "bot+") == 0 || strcmp(code, "bot-") == 0) {
    static uint8_t chip[CHIP * CHIP * 4];
    made = shotRasterizeSvg(code[3] == '+' ? "ui/bot-cpu-green.svg"
                                           : "ui/bot-cpu-red.svg",
                            CHIP, CHIP, chip) &&
           scene3dTankPictureCompose(chip, CHIP, CHIP, CHIP * 4, backing,
                                     picture);
  } else if (strlen(code) == 2) {
    char name[32];
    snprintf(name, sizeof name, "flags/%c%c.svg", code[0] | 0x20,
             code[1] | 0x20);
    made = shotRasterizeSvg(name, SCENE3D_TANK_PICTURE_W,
                            SCENE3D_TANK_PICTURE_H, drawn) &&
           scene3dTankPictureCompose(drawn, SCENE3D_TANK_PICTURE_W,
                                     SCENE3D_TANK_PICTURE_H,
                                     SCENE3D_TANK_PICTURE_W * 4, backing,
                                     picture);
  }
  if (!made) {
    printf("tank pictures: player %d's \"%s\" could not be made; it keeps "
           "the pennant\n", playerNum, code);
    return NULL;
  }
  return picture;
}

/* Builds and uploads one model, placed by a model matrix. trackLinks is a
 * tank's Scene3dPlacement.trackLinks, or NULL. */
static bool mapSceneAddModelAt(Scene3dGpu *gpu, MapScene *scene,
                               Scene3dModelKind kind, int param,
                               const uint8_t rgba[4], const float mat[16],
                               const double *trackLinks) {
  if (scene->modelCount >= MAP_MODELS_MAX) {
    return false;
  }
  rgba = shotOwnColour(kind, rgba);
  Scene3dMesh mesh;
  Scene3dSkinImage image;
  scene3dMeshInit(&mesh);
  param = scene3dModelFullParam(kind, param, gFullModels);
  bool ok = scene3dSkinBuildImage(gSkin, &mesh, kind, param, rgba, &image) !=
            SCENE3D_SKIN_FAILED;
  if (ok) {
    int i = scene->modelCount;
    scene->model[i] = shotMeshAs(gpu, &mesh, SCENE3D_VRAM_MODELS);
    memcpy(scene->modelMat[i], mat, sizeof scene->modelMat[i]);
    scene->modelFlags[i] = 0;
    scene->modelMaps[i] = image.id != 0 ? shotTexture(gpu, &image) : NULL;
    scene->modelTex[i] =
        scene->modelMaps[i] != NULL ? scene->modelMaps[i]->texture : NULL;
    memset(scene->modelTrack[i], 0, sizeof scene->modelTrack[i]);
    memset(scene->modelSwell[i], 0, sizeof scene->modelSwell[i]);
    memset(scene->modelGun[i], 0, sizeof scene->modelGun[i]);
    /* Where its gun parts turn about, for a tank whose barrel is raised. */
    if (scene3dMeshGunPivot(&mesh, &scene->modelGun[i][1],
                            &scene->modelGun[i][2])) {
      scene->modelGun[i][2] = -scene->modelGun[i][2];
    }
    if (scene->modelTex[i] != NULL) {
      float advance[2][2];
      scene3dGltfTrackAdvance(&mesh, advance);
      for (int side = 0; side < 2; side++) {
        scene3dTrackShift(advance[side],
                          trackLinks != NULL ? trackLinks[side] : 0.0,
                          scene->modelTrack[i][side]);
        scene->modelTrack[i][side][2] = advance[side][0];
        scene->modelTrack[i][side][3] = advance[side][1];
      }
    }
    ok = scene->model[i] != NULL;
    if (ok) {
      scene->modelCount++;
      scene->triangles += mesh.indexCount / 3;
    }
  }
  scene3dMeshFree(&mesh);
  return ok;
}

/* Builds and uploads one model at a place. */
static bool mapSceneAddModel(Scene3dGpu *gpu, MapScene *scene,
                             Scene3dModelKind kind, int param,
                             const uint8_t rgba[4], float x, float y, float z,
                             float heading) {
  float mat[16];
  scene3dMatModel(mat, x, y, z, heading, 1.0f);
  return mapSceneAddModelAt(gpu, scene, kind, param, rgba, mat, NULL);
}



static void playPlace(BYTE *mx, BYTE *my, BYTE *wx, BYTE *wy, float x,
                      float z);

/* The tanks, builders, shells and explosions that stand on the sample map.
 * They drive up to where they stand over SAMPLE_STEPS steps of
 * SAMPLE_STEP_TIME seconds, which leaves their dust and wake in the air; the
 * smoke of the dying explosion and of the damaged pillboxes has the same
 * time to rise. */
#define SAMPLE_STEPS     24
#define SAMPLE_STEP_TIME 0.05f
typedef struct SampleLists {
  struct screenLgmObj     walker, chute;
  struct screenBulletsObj shell, fired, bangs[4];
  screenTanks             tanks; /* where they stand at the end */
  screenTanks             moved; /* where they are at the step asked for */
  screenLgm               lgms;
  screenBullets           bullets;
} SampleLists;

static void sampleListsMake(SampleLists *s, uint8_t heading, int focusX,
                            int focusY, const float *enemy, int enemyAngle,
                            bool enemyBoat) {
  screenTanks *tanks = &s->tanks;
  memset(s, 0, sizeof *s);
  tanks->numTanksScreen = 5;
  tanks->pos[0].mx = (BYTE)focusX;
  tanks->pos[0].my = (BYTE)focusY;
  tanks->pos[0].angle = heading;
  tanks->pos[0].frame = TANK_SELF_2;
  tanks->pos[1].mx = 42;
  tanks->pos[1].my = 34;
  tanks->pos[1].wx = 100;
  tanks->pos[1].angle = 150;
  tanks->pos[1].frame = TANK_EVIL_9;
  tanks->pos[2].mx = 47;
  tanks->pos[2].my = 37;
  tanks->pos[2].wx = 128;
  tanks->pos[2].angle = 128;
  tanks->pos[2].frame = TANK_GOODBOAT_8;
  tanks->pos[3].mx = 38;
  tanks->pos[3].my = 41;
  tanks->pos[3].wy = 128;
  tanks->pos[3].angle = 64;
  tanks->pos[3].frame = 32 + 4; /* an ally heading east */
  for (int i = 0; i < 5; i++) {
    tanks->pos[i].playerNum = (BYTE)i;
  }
  tanks->pos[4].mx = 29;
  tanks->pos[4].my = 46;
  tanks->pos[4].angle = 200;
  tanks->pos[4].frame = TANK_EVIL_9; /* an enemy in the forest */
  if (enemy != NULL) {
    /* One more, where the caller puts it: by its middle. */
    playPlace(&tanks->pos[5].mx, &tanks->pos[5].my, &tanks->pos[5].wx,
              &tanks->pos[5].wy, enemy[0] - 0.5f, enemy[1] - 0.5f);
    tanks->pos[5].angle = (BYTE)enemyAngle;
    tanks->pos[5].frame =
        (BYTE)(enemyBoat ? TANK_EVIL_9 + TANK_BOAT_ADD : TANK_EVIL_9);
    tanks->pos[5].playerNum = 5;
    tanks->numTanksScreen = 6;
  }

  s->walker.mx = 41;
  s->walker.my = 38;
  s->walker.wx = 120;
  s->walker.frame = LGM0;
  s->walker.next = &s->chute;
  s->chute.mx = 38;
  s->chute.my = 38;
  s->chute.frame = LGM3;

  s->shell.mx = 41;
  s->shell.my = 39;
  s->shell.wx = 200;
  s->shell.frame = SHELL_DIR2;
  s->shell.next = &s->fired;
  /* One the ally has just fired, for the flash at its muzzle. */
  s->fired.mx = 39;
  s->fired.my = 42;
  s->fired.wx = 60;
  s->fired.frame = SHELL_DIR4;
  s->fired.next = &s->bangs[0];
  for (int i = 0; i < 4; i++) {
    static const BYTE kFrame[4] = {SHELL_EXPLOSION1, SHELL_EXPLOSION4,
                                   SHELL_EXPLOSION8, SHELL_EXPLOSION4};
    s->bangs[i].mx = (BYTE)(38 + i * 2);
    s->bangs[i].my = 35;
    s->bangs[i].frame = kFrame[i];
    s->bangs[i].next = i < 3 ? &s->bangs[i + 1] : NULL;
  }
  /* The last is over the river: a splash. */
  s->bangs[3].mx = 47;
  s->bangs[3].my = 32;
  s->lgms = &s->walker;
  s->bullets = &s->shell;
}

/* The lists `step` steps before the end, SAMPLE_STEPS down to 0. */
static void sampleListsAt(SampleLists *s, int step) {
  s->moved = s->tanks;
  for (int i = 0; i < s->moved.numTanksScreen; i++) {
    float back = (float)step * 0.07f;
    float heading = scene3dEntityHeadingFromAngle(s->moved.pos[i].angle);
    float x = (float)s->moved.pos[i].mx + (float)s->moved.pos[i].wx / 256.0f -
              sinf(heading) * back;
    float z = (float)s->moved.pos[i].my + (float)s->moved.pos[i].wy / 256.0f +
              cosf(heading) * back;
    s->moved.pos[i].mx = (BYTE)floorf(x);
    s->moved.pos[i].my = (BYTE)floorf(z);
    s->moved.pos[i].wx = (BYTE)((x - floorf(x)) * 256.0f);
    s->moved.pos[i].wy = (BYTE)((z - floorf(z)) * 256.0f);
  }
  /* The ally's shell is new in the last steps: a flash is drawn only for a
   * shell that was not there the build before. */
  s->shell.next = step <= 1 ? &s->fired : &s->bangs[0];
}

/* Every model in rows on a floor, each turned a little so that fronts and
 * sides both show. The floor is one chunk-sized mesh in slot 0. */
static bool mapSceneBuildModelSheet(Scene3dGpu *gpu, MapScene *scene) {
  static const struct {
    Scene3dModelKind kind;
    int              param;
  } kModels[] = {
    {SCENE3D_MODEL_TANK, 0},       {SCENE3D_MODEL_TANK_BOAT, 0},
    {SCENE3D_MODEL_BOAT, 0},       {SCENE3D_MODEL_BUILDER, 0},
    {SCENE3D_MODEL_BUILDER_CHUTE, 0},
    {SCENE3D_MODEL_BASE, 0},       {SCENE3D_MODEL_MINE, 0},
    {SCENE3D_MODEL_PILL, 0},       {SCENE3D_MODEL_PILL, 3},
    {SCENE3D_MODEL_PILL, 6},       {SCENE3D_MODEL_PILL, 9},
    {SCENE3D_MODEL_PILL, 12},      {SCENE3D_MODEL_PILL, 15},
    {SCENE3D_MODEL_SHELL, 0},
    {SCENE3D_MODEL_EXPLOSION, 0},
    {SCENE3D_MODEL_TREE, 0},       {SCENE3D_MODEL_TREE, 1},
    {SCENE3D_MODEL_TREE, 2},       {SCENE3D_MODEL_TREE, 3},
    {SCENE3D_MODEL_EXPLOSION, 2},  {SCENE3D_MODEL_EXPLOSION, 4},
    {SCENE3D_MODEL_EXPLOSION, 7},
    {SCENE3D_MODEL_MUZZLE_FLASH, 0}, {SCENE3D_MODEL_SPLASH, 2},
    {SCENE3D_MODEL_SPLASH, 5},     {SCENE3D_MODEL_PUFF, 0},
    {SCENE3D_MODEL_PUFF, 3},       {SCENE3D_MODEL_PUFF, 5},
    {SCENE3D_MODEL_TANK, 8},       {SCENE3D_MODEL_BIRD, 0},
    {SCENE3D_MODEL_BIRD, 2},
  };
  static const uint8_t kFloor[4] = {150, 158, 140, 255};
  const int perRow = 7;
  Scene3dMesh floor;
  float lo[3] = {-1.0f, -0.02f, -1.0f}, hi[3] = {9.4f, 0.0f, 5.4f};

  scene3dMeshInit(&floor);
  bool ok = scene3dMeshAddBox(&floor, lo, hi, kFloor, SCENE3D_FACE_UP);
  if (ok) {
    scene->floor = shotMeshAs(gpu, &floor, SCENE3D_VRAM_GROUND);
    ok = scene->floor != NULL;
  }
  scene3dMeshFree(&floor);
  for (int i = 0; ok && i < (int)SDL_arraysize(kModels); i++) {
    bool inAir = kModels[i].kind == SCENE3D_MODEL_SHELL ||
                 kModels[i].kind == SCENE3D_MODEL_EXPLOSION ||
                 kModels[i].kind == SCENE3D_MODEL_MUZZLE_FLASH ||
                 kModels[i].kind == SCENE3D_MODEL_PUFF ||
                 kModels[i].kind == SCENE3D_MODEL_BIRD;
    const uint8_t *colour = (i % 3) == 0   ? kScene3dColourSelf
                            : (i % 3) == 1 ? kScene3dColourEnemy
                                           : kScene3dColourAlly;
    ok = mapSceneAddModel(gpu, scene, kModels[i].kind, kModels[i].param,
                          colour, (float)(i % perRow) * 1.4f,
                          inAir ? 0.5f : 0.0f, (float)(i / perRow) * 1.35f,
                          -0.6f);
  }
  return ok;
}

/* The birds side by side over a floor, four times their size, each turned
 * a little so its side shows: from west to east the forest's bird, the gull,
 * the flying duck and the duck sitting on the floor as on water; the front
 * row (south) with the wings at the second beat, nearly level, the back row
 * at the first beat, raised. A skin's own are drawn where --skin gives them,
 * as the game draws them. The floor is in slot 0. */
static bool mapSceneBuildBirdSheet(Scene3dGpu *gpu, MapScene *scene) {
  static const uint8_t kFloor[4] = {150, 158, 140, 255};
  static const int kFirst[3] = {0, SCENE3D_BIRD_GULL, SCENE3D_BIRD_DUCK};
  Scene3dMesh floor;
  float lo[3] = {-1.2f, -0.02f, -1.6f}, hi[3] = {7.2f, 0.0f, 1.6f};
  float mat[16];
  bool ok;
  int row, k;

  scene3dMeshInit(&floor);
  ok = scene3dMeshAddBox(&floor, lo, hi, kFloor, SCENE3D_FACE_UP);
  if (ok) {
    scene->floor = shotMeshAs(gpu, &floor, SCENE3D_VRAM_GROUND);
    ok = scene->floor != NULL;
  }
  scene3dMeshFree(&floor);
  for (row = 0; ok && row < 2; row++) {
    float z = row == 0 ? 0.7f : -0.7f;
    for (k = 0; ok && k < 3; k++) {
      scene3dMatModel(mat, (float)k * 2.0f, 0.8f, z, -0.6f, 4.0f);
      ok = mapSceneAddModelAt(gpu, scene, SCENE3D_MODEL_BIRD,
                              kFirst[k] + (row == 0 ? 1 : 0),
                              kScene3dColourPlain, mat, NULL);
    }
    scene3dMatModel(mat, 6.0f, 0.0f, z, -0.6f + (float)row * 1.2f, 4.0f);
    ok = ok && mapSceneAddModelAt(gpu, scene, SCENE3D_MODEL_BIRD,
                                  SCENE3D_BIRD_SITTING, kScene3dColourPlain,
                                  mat, NULL);
  }
  return ok;
}

/* The shell and the explosion's eight stages in a row from west to east on
 * a floor, each as high as the game places it, the shell flying east so its
 * side shows, with a puff of smoke in front of stage 2 and one behind stage
 * 5 to show what is drawn over what. The floor is in slot 0. */
static bool mapSceneBuildEffectSheet(Scene3dGpu *gpu, MapScene *scene,
                                     bool ultra) {
  static const uint8_t kFloor[4] = {150, 158, 140, 255};
  static const uint8_t kSmoke[4] = {70, 66, 64, 255};
  Scene3dMesh floor;
  float lo[3] = {-2.5f, -0.02f, -2.0f}, hi[3] = {13.5f, 0.0f, 2.0f};

  scene3dMeshInit(&floor);
  bool ok = scene3dMeshAddBox(&floor, lo, hi, kFloor, SCENE3D_FACE_UP);
  if (ok) {
    scene->floor = shotMeshAs(gpu, &floor, SCENE3D_VRAM_GROUND);
    ok = scene->floor != NULL;
  }
  scene3dMeshFree(&floor);
  /* At ultra, the fuller shell and explosion the game draws there, with
     what the explosion throws beside it, unless a skin gives its own. */
  bool full = ultra && !(gSkin != NULL && scene3dSkinBursts(gSkin));
  ok = ok && mapSceneAddModel(gpu, scene, SCENE3D_MODEL_SHELL,
                              ultra ? SCENE3D_SHELL_HOT : 0,
                              kScene3dColourPlain, -1.6f,
                              SCENE3D_SHELL_HEIGHT, 0.0f, 1.5707963f);
  for (int i = 0; ok && i < SCENE3D_EXPLOSION_STAGES; i++) {
    static const uint8_t kEarth[4] = {104, 82, 56, 255};
    ok = mapSceneAddModel(gpu, scene, SCENE3D_MODEL_EXPLOSION,
                          full ? SCENE3D_BLAST_PARAM(SCENE3D_BLAST_SHELL, 0, i)
                               : i,
                          kScene3dColourPlain, (float)i * 1.6f,
                          SCENE3D_EXPLOSION_HEIGHT, 0.0f, 0.0f);
    if (ok && full) {
      ok = mapSceneAddModel(gpu, scene, SCENE3D_MODEL_DEBRIS,
                            SCENE3D_THROWN_PARAM(SCENE3D_THROWN_SOFT, i),
                            kEarth, (float)i * 1.6f, SCENE3D_EXPLOSION_HEIGHT,
                            0.0f, 0.7f);
    }
  }
  ok = ok && mapSceneAddModel(gpu, scene, SCENE3D_MODEL_PUFF, 0, kSmoke,
                              2.0f * 1.6f, 0.35f, 0.7f, 0.0f) &&
       mapSceneAddModel(gpu, scene, SCENE3D_MODEL_PUFF, 0, kSmoke,
                        5.0f * 1.6f, 0.35f, -0.7f, 0.0f);
  return ok;
}


static bool mapSceneDraw(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                         const MapScene *scene, const Scene3dGpuFrame *frame) {
  if (!scene3dGpuFrameBegin(gpu, target, frame)) {
    return false;
  }
  Scene3dGpuDraw draw;
  memset(&draw, 0, sizeof draw);
  matIdentity(draw.model);
  if (scene->floor != NULL) {
    draw.mesh = scene->floor;
    draw.flags = SCENE3D_DRAW_GROUND;
    scene3dGpuFrameDraw(gpu, &draw);
  }
  for (int i = 0; i < scene->modelCount; i++) {
    draw.mesh = scene->model[i];
    memcpy(draw.model, scene->modelMat[i], sizeof draw.model);
    draw.flags = scene->modelFlags[i];
    draw.texture = scene->modelTex[i];
    shotDrawMaps(&draw, scene->modelMaps[i]);
    memcpy(draw.track, scene->modelTrack[i], sizeof draw.track);
    memcpy(draw.swell, scene->modelSwell[i], sizeof draw.swell);
    memcpy(draw.gun, scene->modelGun[i], sizeof draw.gun);
    scene3dGpuFrameDraw(gpu, &draw);
  }
  return scene3dGpuFrameEnd(gpu);
}

/* ---- options ---- */

#define SCENE_BOARD  0 /* the built-in orientation board */
#define SCENE_SAMPLE 1 /* the hand-made piece of map */
#define SCENE_MODELS 2 /* every model on a floor */
#define SCENE_EFFECTS 3 /* the shell and each stage of the explosion */
#define SCENE_HERO   4 /* a headland, the sea and an island, for pictures */
#define HERO_SHOTS   6 /* the hero scene's cameras (--hero-shot) */
#define SCENE_PILLS  5 /* pillboxes on every ground they stand on */
#define SCENE_MINES  6 /* mines beside every kind of ground */
#define SCENE_BIRDS  7 /* the bird, the gull and the ducks, side by side */

/* The most squares --flood takes, and where its tank stands unless
 * --flood-tank says. */
#define FLOOD_SQUARES_MAX 96
#define FLOOD_TANK_X      22.5f
#define FLOOD_TANK_Y      35.5f

/* What the --life play turns the tank to. */
enum { LIFE_NONE, LIFE_BUBBLES, LIFE_GULLS, LIFE_DUCKS };

/* --fireball-close: the camera close under the player's own top half as
 * it turns over in the air, level with it, or over the hull it left. */
#define FIRE_CLOSE_NONE  0
#define FIRE_CLOSE_BELOW 1
#define FIRE_CLOSE_SIDE  2
#define FIRE_CLOSE_HULL  3

typedef struct Options {
  const char *out;
  const char *tile;
  int         width, height;
  Vec3        eye, target, up;
  bool        upGiven;
  float       fov;
  int         msaa;
  float       fogStart, fogEnd;
  bool        selftest;
  bool        vram;       /* print the 3D view's video memory count */
  bool        compose;
  int         scene;      /* SCENE_* */
  const char *map;        /* a map file, or NULL */
  float       slide;      /* the camera rig's slide for the map scenes */
  bool        topDown;    /* straight down with north up at every slide */
  float       topAngle;   /* degrees below the horizon at slide 1; 0 is
                             straight down */
  float       zoom;       /* and how far out the eye is, as the 3D view's
                             zoom: 1 is the rig's own distance */
  int         heading;    /* the followed tank's facing, 0..255 */
  int         focusX, focusY;
  bool        focusGiven;
  int         unseen[4]; /* a block of squares nobody has seen: x0, y0, x1, y1 */
  bool        unseenGiven;
  const char *terrainOut; /* where to write the map's terrain as text */
  const char *tilesOut;   /* where to write each square's 2D tile as text */
  const char *wreck;      /* squares turned to half buildings: x,y,x,y... */
  const char *rubble;     /* squares turned to rubble, the same way */
  const char *boats;      /* squares turned to moored boats, the same way */
  const char *craters;    /* squares turned to craters, the same way */
  const char *lean;       /* in place of the play: the player's tank in and
                             round the craters at LEAN_CRATER_X/Z and the
                             trench at LEAN_TRENCH_Z, by the case named */
  const char *settle;     /* in place of the play: the player's tank driving
                             east across the swamp at SETTLE_SWAMP_X/Z or
                             along the rubble at SETTLE_RUBBLE_Z, or standing
                             at x,z facing east, by the case named */
  const char *mines;      /* squares a mine is laid on, the same way */
  bool        eyeGiven;   /* --eye replaces the rig's camera */
  bool        allLive;    /* no remembered ground */
  float       time;       /* the frame's clock, seconds */
  uint32_t    quality;    /* SCENE3D_QUALITY_*; 0 leaves it to the drawer */
  /* --quality-before: the qualities a still is drawn at first, in turn, by
   * the same view, before the one asked for. */
  uint32_t    qualityBefore[4];
  int         qualityBeforeCount;
  /* The values the picture is drawn with: the quality's, with --detail's
     changes when it was given, when the frame carries them itself. */
  Scene3dDetail detail;
  bool        detailGiven;
  const char *detailText; /* --detail's text, read once the quality is */
  int         play;       /* draw this many frames of the sample map's short
                             play, each to its own file */
  float       playStep;   /* seconds between them */
  bool        playDie;    /* the player's own tank is the one blown up */
  bool        playFireball; /* in place of the play: tanks killed by shells,
                               their fireballs flying (fireballLists) */
  bool        fireballTip;  /* and the camera kept on the player's wreck, not
                               following the fireball */
  int         fireballClose; /* and the camera close: FIRE_CLOSE_* */
  bool        fireballSea;   /* and the player's fireball into the sea */
  bool        playSink;   /* the ally on the boat is blown up, and the camera
                             is on it */
  bool        playDrive;  /* in place of the play: an enemy tank that sets
                             off, turns and stops, with a shell bursting on
                             it once it has stopped */
  bool        playWade;   /* in place of the play: a tank wading into a river
                             and firing, and a boat firing */
  const char *splash;     /* in place of the play: --splash's case, or NULL */
  bool        waterFire;  /* an explosion on the water drawn as on land too */
  bool        smooth;     /* moving things eased between the lists, as the
                             game's view draws them */
  bool        playBirds;  /* in place of the play: a tank firing twice into a
                             forest */
  const char *alive;      /* in place of the play: --alive's case, or NULL */
  int         playFrom;   /* a play's frames before this one are played and
                             not drawn, so that a long play's pictures can be
                             made in several short runs */
  bool        playSail;   /* in place of the play: a boat sailing a straight
                             leg and a turn, and a shell bursting in open
                             water */
  bool        playForest; /* in place of the play: a tank driving west into
                             and through the big forest, past an enemy
                             standing in it */
  bool        dusk;       /* the frame's light mostly taken away */
  bool        playFight;  /* in place of the play: a busy fight round the
                             player's tank, FIGHT_GUNS shells always in the
                             air or bursting */
  bool        playThicket; /* in place of the play: the player's tank in the
                              big forest, its trees thinned round it, firing
                              into the trees, and a shell bursting by it */
  bool        playCurves; /* in place of the play: the player's tank driving
                             a figure of eight on open grass */
  bool        playSwamp;  /* in place of the play: the player's tank driving
                             west across the swamp into the big forest */
  bool        playTracks; /* in place of the play: the player's tank driving
                             east off rubble over grass, a road and a
                             crater */
  float       playLead;   /* seconds of the --tracks play that pass before
                             its first frame is drawn */
  bool        playFell;   /* in place of the play: the player's tank firing
                             twice into the big forest's edge, each shell
                             felling the trees of the square it bursts on */
  bool        playBaseDies; /* in place of the play: the player's own base
                               ahead of the player's tank dying and coming
                               back, its flag lowered while it is dead */
  bool        playCapture; /* in place of the play: the base ahead of the
                              player's tank taken from the enemy */
  bool        playGrow;   /* in place of the play: a square of grass by the
                             player's tank becoming forest */
  bool        playPickup; /* in place of the play: the player's tank driving
                             over a dead pillbox and picking it up */
  bool        pickupOwn;  /* --pickup's pillbox is the player's own */
  bool        pickupHostGiven; /* --pickup's pillbox has a host colour for
                                  its square, pickupHost, as the Log Viewer
                                  gives one, dropped as the pillbox goes */
  uint8_t     pickupHost[4];
  bool        playPillKnock; /* in place of the play: the player's tank
                                firing three times at a pillbox, its wall
                                knocked down at each hit */
  bool        playPillFire; /* in place of the play: a pillbox firing three
                               times at the player's tank, each shell
                               hitting it */
  float       lifeAt;     /* the clock the life about the water is drawn at,
                             or 0 for the entity builder's own */
  int         life;       /* in place of the play: LIFE_* */
  int         markBubbles; /* how many clocks a still's swamp bubbles are
                              gathered over and ringed in the picture, 0
                              for none (--mark-bubbles) */
  bool        markDry;    /* and the swamp squares round the tank that show
                             no water a bubble can come up from crossed
                             (--mark-dry) */
  bool        playHits;  /* in place of the play: shells landing all round
                             the player's tank many times a second, each
                             changing the square it lands on, on the sample
                             map or a map file */
  int         groundThreads; /* the builder's threads, or -1 for as many as
                                the game's view has */
  bool        playAim;    /* in place of the play: the player's tank on the
                             road facing --heading, firing along it */
  bool        aimBoat;    /* and with it on a boat at aimAt, not firing */
  bool        aimTurn;    /* or turning on the spot on the road, firing
                             four times */
  bool        aimLand;    /* --aim's and --aim-turn's tank stands at aimAt,
                             on whatever ground is there, not on the road */
  float       aimTurnRate; /* --aim-turn's rate of turn, 256ths of a turn a
                              second */
  float       aimAt[2];
  bool        playSmokeRun; /* in place of the play: the player's tank
                               standing, driving, turning west and stopping,
                               firing all the while at enemies ahead */
  bool        holdFire;   /* and with it not firing */
  bool        enemyGiven; /* an enemy tank stands at enemyX, enemyZ */
  bool        allyGiven;  /* an ally's tank stands at allyX, allyZ */
  float       allyX, allyZ;
  int         allyAngle;
  bool        forestAlone; /* --forest with no enemy in the trees */
  bool        enemyBoat;  /* on a boat */
  float       enemyX, enemyZ;
  int         enemyAngle;
  int         playEvery;  /* write every this many frames; the rest are
                             played and not written */
  int         pauseAt;    /* the play's world stands still from this frame, as
                             the game's view stands it still while the game is
                             paused; -1 for never */
  int         pauseFrames; /* for this many frames, after which it goes on */
  bool        noClouds;   /* no clouds on their sheet, as the view's clouds
                             setting off */
  bool        noWind;     /* trees and ground cover stand still, as the
                             view's wind setting off */
  bool        hullFollows; /* each tank's hull faces its sixteenth of a
                              turn and its turret the exact aim, as the
                              view's Hull Follows Travel setting */
  float       lightBearing; /* where the map scenes' light comes from, in
                               degrees clockwise from north */
  bool        noOverhead; /* none overhead, as the view's overhead clouds
                             setting off */
  int         frames;     /* draw the scene this many times and print how
                             long one took */
  int         windFrames; /* draw the still this many times more, --step
                             apart, to out-000.png and on */
  bool        tiles;      /* ground drawn from the tile sheet, not painted */
  const char *heights;    /* a file of 256x256 height bytes, or NULL */
  bool        hills;      /* made-up hills and a cliff under the sample map */
  bool        pillGround; /* the ground under each pillbox is known */
  bool        noBeams;    /* no beams over the bases */
  /* --flood: crater squares that flood during the play, each the square and
     the second it becomes river; a second below 0 is river from the start. */
  int         floodCount;
  int         floodX[FLOOD_SQUARES_MAX], floodY[FLOOD_SQUARES_MAX];
  float       floodAt[FLOOD_SQUARES_MAX];
  int         floodTo[FLOOD_SQUARES_MAX]; /* the terrain it becomes then */
  float       floodTankX, floodTankY; /* where --flood's tank stands */
  bool        floodChurn; /* --flood-churn: the ground round the craters
                             keeps changing while they fill */
  /* --flood-set: squares given another terrain as the play begins. */
  int         floodSetCount;
  int         floodSetX[FLOOD_SQUARES_MAX], floodSetY[FLOOD_SQUARES_MAX];
  int         floodSetTerrain[FLOOD_SQUARES_MAX];
  const char *build;      /* the play is instead a builder making this on a
                             square ahead of the player's tank: wall, half
                             (a half building made whole), pill, repair,
                             road or trees; NULL for the usual play */
  float       damage[MAX_TANKS]; /* how damaged each player's tank is in a
                                    play, 0..1, or SCENE3D_DAMAGE_UNKNOWN */
  bool        damageGiven;
  const char *skin;       /* a skin, its folder, .wsf or .zip */
  bool        lightGiven; /* --light-bearing was given */
  int         heroShot;   /* the hero scene's camera, 0..HERO_SHOTS-1 */
  float       heroFire;   /* seconds before the hero scene's end that the
                             player's gun goes off */
  float       heroBig;    /* and that the tank on the island blows up */
  float       heroSun;    /* the hero scene's sun, degrees over the horizon */
  bool        noGrid;     /* no grid, as the view's grid setting off */
  bool        grid;       /* --grid: the grid even where the skin says
                             Grid=Off */
  Scene3dViewBlurs blurs; /* ground out of sight and the focus blur, as the
                             view's settings for them */
  int         liveHalf;   /* how far each way from the tank the ground is
                             live, in squares; -1 for the default */
  bool        noRing;     /* no ring on the ground round the player's own
                             tank */
  bool        noLabels;   /* no names over the tanks and no numbers over the
                             pillboxes and bases */
} Options;

/* --flood's list, "x,y,seconds" for each square, with ",terrain" after it
 * for a square that becomes that and not river, split by '/'. */
static bool floodParse(const char *value, Options *o) {
  const char *at = value;
  o->floodCount = 0;
  while (*at != '\0') {
    int x = 0, y = 0, used = 0;
    float when = 0.0f;
    if (o->floodCount >= FLOOD_SQUARES_MAX ||
        sscanf(at, "%d,%d,%f%n", &x, &y, &when, &used) != 3 || x < 0 ||
        x > MAP_ARRAY_SIZE - 1 || y < 0 || y > MAP_ARRAY_SIZE - 1) {
      return false;
    }
    o->floodX[o->floodCount] = x;
    o->floodY[o->floodCount] = y;
    o->floodAt[o->floodCount] = when;
    o->floodTo[o->floodCount] = RIVER;
    at += used;
    if (*at == ',') {
      int to = 0, more = 0;
      if (sscanf(at, ",%d%n", &to, &more) != 1 || to < 0 || to > DEEP_SEA) {
        return false;
      }
      o->floodTo[o->floodCount] = to;
      at += more;
    }
    o->floodCount++;
    if (*at == '/') at++;
  }
  return o->floodCount > 0;
}

/* --flood-set's list, "x,y,terrain" for each square, split by '/'. */
static bool floodSetParse(const char *value, Options *o) {
  const char *at = value;
  o->floodSetCount = 0;
  while (*at != '\0') {
    int x = 0, y = 0, terrain = 0, used = 0;
    if (o->floodSetCount >= FLOOD_SQUARES_MAX ||
        sscanf(at, "%d,%d,%d%n", &x, &y, &terrain, &used) != 3 || x < 0 ||
        x > MAP_ARRAY_SIZE - 1 || y < 0 || y > MAP_ARRAY_SIZE - 1 ||
        terrain < 0 || terrain > DEEP_SEA) {
      return false;
    }
    o->floodSetX[o->floodSetCount] = x;
    o->floodSetY[o->floodSetCount] = y;
    o->floodSetTerrain[o->floodSetCount] = terrain;
    o->floodSetCount++;
    at += used;
    if (*at == '/') at++;
  }
  return o->floodSetCount > 0;
}

/* --detail's list, "name=level" split by commas, over the quality's values;
 * the anti-aliasing's level sets --msaa. */
static bool detailParse(const char *value, Options *o) {
  const char *at = value;
  while (*at != '\0') {
    char name[32];
    int level = 0, used = 0;
    if (sscanf(at, "%31[a-z]=%d%n", name, &level, &used) != 2) {
      return false;
    }
    int which = scene3dDetailByName(name);
    if (which < 0 || level < 0 || level >= scene3dDetailLevels(which)) {
      return false;
    }
    scene3dDetailSetLevel(&o->detail, which, level);
    if (which == SCENE3D_DETAIL_SAMPLES) {
      o->msaa = o->detail.samples;
    }
    at += used;
    if (*at == ',') at++;
  }
  o->detailGiven = true;
  return true;
}

/* Tells the entity builder what the picture is drawn with: --detail's
 * values when it was given, and otherwise the quality's. */
static void shotEntitiesDetail(const Options *o) {
  if (o->detailGiven) {
    scene3dEntitiesSetDetail(&o->detail);
  } else {
    scene3dEntitiesSetQuality(o->quality);
  }
}

static bool parseVec3(const char *text, Vec3 *out) {
  return sscanf(text, "%f,%f,%f", &out->x, &out->y, &out->z) == 3;
}

static int aliveCase(const char *name);
static int splashCase(const char *name);

static int usage(void) {
  fprintf(stderr,
          "usage: Scene3dShot [--out file.png] [--size WxH]\n"
          "                   [--eye x,y,z] [--target x,y,z] [--up x,y,z]\n"
          "                   [--fov degrees] [--msaa 1|2|4|8]\n"
          "                   [--fog start,end] [--tile path/to/tile.bmp]\n"
          "                   [--compose] [--skin folder|file.wsf|file.zip]\n"
          "       Scene3dShot --scene sample|models|effects|hero|pills|mines|birds\n"
          "                   [--slide 0..1]\n"
          "                   [--zoom 0.4..6]\n"
          "                   [--top-down] [--top-angle 45..90]\n"
          "                   [--sight-shadows]\n"
          "                   [--heading 0..255] [--time seconds]\n"
          "                   [--all-live] [--tiles] [--no-ring] [--no-labels]\n"
          "                   [--no-beams] [--no-clouds] [--no-overhead]\n"
          "                   [--no-wind] [--hull-follows]\n"
          "                   [--light-bearing degrees]\n"
          "                   [--out file.png]\n"
          "                   [--size WxH]\n"
          "       Scene3dShot --map file.map [--focus mx,my]\n"
          "                   [--heights file.raw] ...\n"
          "       --unseen x0,y0,x1,y1 makes a block of squares ones\n"
          "       nobody has seen; --terrain file.txt writes the map's\n"
          "       terrain, a hex digit to a square; --wreck x,y[,x,y...]\n"
          "       and --rubble x,y[,x,y...] make those squares half\n"
          "       buildings or rubble; --boats x,y[,x,y...] moors a boat\n"
          "       on each; --craters x,y[,x,y...] makes each a crater;\n"
          "       --mines x,y[,x,y...] lays a\n"
          "       mine on each, on land or in water\n"
          "       --hills puts made-up hills under the sample map\n"
          "       --pill-ground draws the ground under each pillbox as\n"
          "       what the map has there, as --scene pills does, and not\n"
          "       as grass\n"
          "       --quality low|medium|high|ultra; --frames N times N frames;\n"
          "       --quality-before q[,q...] draws a still first at each of\n"
          "       those qualities (up to four) with the same view;\n"
          "       --wind-frames N draws the still N times more, the clock\n"
          "       moving on by --step each time and nothing else, to\n"
          "       out-000.png and on, to watch the wind and the water\n"
          "       --detail name=level[,name=level...] changes the\n"
          "       quality's values one by one (scene3d_detail.h), each\n"
          "       by its level from 0: antialiasing (0-3 for 1, 2, 4\n"
          "       or 8 samples, which sets --msaa), postprocessing,\n"
          "       shadows, bloom, corners, trees, water, lighting,\n"
          "       effects, pillsmoke, ambient, focuskinds, motion and\n"
          "       shake; the frame then carries the values itself\n"
          "       every picture but the board and the sheets is drawn by\n"
          "       the game's 3D view: its light, haze, shadows and faint\n"
          "       grid (--no-grid for none; --grid for it even where the\n"
          "       skin says Grid=Off), the ground live only in the\n"
          "       classic window round the tank and remembered past it,\n"
          "       the player's own tank in the game's colour (--own-colour\n"
          "       r,g,b another in its place), the ring round it and the\n"
          "       labels over the tanks, pillboxes and bases (--no-ring,\n"
          "       --no-labels to leave them out);\n"
          "       --tank-pictures a,b,.. gives the tanks, by player\n"
          "       number, the picture each flies on its aerial: a\n"
          "       country's two letters, bot+ or bot- for the bot chip\n"
          "       as an ally's or an enemy's, - for none (the pennant);\n"
          "       --sight-dim 0..100 dims ground out of sight that many\n"
          "       percent of the game's look (100), --sight-blur 0..200\n"
          "       blurs it that many percent of a little out of focus\n"
          "       (0), --sight-line draws a line round what is in sight,\n"
          "       --focus-blur builtin|off|depth|band|close picks the\n"
          "       focus blur and --focus-strength 0..200 how strong it is\n"
          "       (100), as the 3D view's settings do;\n"
          "       --live N makes the ground live N squares each\n"
          "       way from the tank (7, the classic window, by default)\n"
          "       --play N draws N frames of a short play on the sample\n"
          "       map, --step seconds apart, to out-000.png and on;\n"
          "       --every K writes one frame in K; --pause-at K\n"
          "       --pause-frames N draws N more frames from frame K on\n"
          "       with the play's world standing still, as the game's view\n"
          "       holds it while the game is paused (camera held too), and\n"
          "       then goes on: frame K+N is the play's frame K;\n"
          "       --die blows up the\n"
          "       player's own tank; --fireball plays an enemy and then\n"
          "       the player's own tank killed by shells, each fireball\n"
          "       flying off as the game's do, the camera following the\n"
          "       player's (--fireball-wreck keeps it on the wreck,\n"
          "       --fireball-close below|side|hull puts the camera close\n"
          "       under or beside the player's top half, or over the hull,\n"
          "       --fireball-sea sends the player's fireball into the sea);\n"
          "       --sink blows up the ally on its\n"
          "       boat and puts the camera there; --build wall|half|\n"
          "       pill|repair|road|trees plays a builder making that\n"
          "       on a square ahead of the tank instead (mine: laying a\n"
          "       mine the map memory shows; past: walking to a wall\n"
          "       that is there all along), and --build land\n"
          "       the builder landing from his parachute (or the skin's\n"
          "       craft) by the tank and walking back to it (fly: a\n"
          "       longer flight on a slant, listed by the game pixel and\n"
          "       the game tick as the game lists him); --smooth eases\n"
          "       moving things between the lists as the game's view\n"
          "       does; --drive plays\n"
          "       an enemy tank setting off, turning, stopping and being\n"
          "       shot at instead; with --eye the camera stays put;\n"
          "       --wade plays a tank wading into a river and firing, and\n"
          "       a boat firing; --birds a tank firing twice into a forest;\n"
          "       --alive crater|craters plays a mine going off ahead\n"
          "       of the player's tank and leaving a crater, or four one\n"
          "       after another whose craters join, launch a boat taken and\n"
          "       left, sink a tank going down in deep sea, and --alive-off N\n"
          "       turns off the SCENE3D_ALIVE_ bits N; --play-from K plays\n"
          "       a play's first K frames without drawing them;\n"
          "       --sail a boat sailing east and turning north in the\n"
          "       lake, and a shell bursting in the water beside it;\n"
          "       --forest a tank driving west into and through the big\n"
          "       forest, past an enemy standing in it (--forest-alone:\n"
          "       with no enemy, as the game leaves out one the trees\n"
          "       hide); --fight a busy\n"
          "       fight round the player's tank, with dozens of shells\n"
          "       in the air and bursting at every stage at once;\n"
          "       --tracks a tank driving east off rubble over grass,\n"
          "       a road and a crater; --lead S lets S seconds of that\n"
          "       play pass, --step at a time, before its first frame is\n"
          "       drawn, so a frame shows marks S seconds old or a run\n"
          "       goes on from where the one before ended;\n"
          "       --dusk takes most of the frame's light away, in a\n"
          "       still or a play, to show what gives light of its own;\n"
          "       --thicket the player's tank in the big forest firing\n"
          "       west into it, and a shell bursting by it; --curves\n"
          "       the player's tank driving a figure of eight on open\n"
          "       grass; --swamp it driving west across the swamp into\n"
          "       the big forest; --fell it firing twice into the big\n"
          "       forest's edge, each shell felling a square's trees;\n"
          "       --hits shells landing round the player's tank many\n"
          "       times a second, each knocking down a wall, felling\n"
          "       trees or cratering the ground it lands on, on the\n"
          "       sample map or, with --map, round --focus; --capture\n"
          "       the enemy base ahead of the player's tank taken by the\n"
          "       player, its flag coming down and going back up green\n"
          "       at ultra quality; --base-dies the player's own base\n"
          "       there dying and coming back, its flag coming down and\n"
          "       going back up at ultra quality and simply down at high;\n"
          "       --life bubbles|gulls|ducks the player's tank standing at the\n"
          "       focus, turned to face the nearest swamp bubble, gulls or\n"
          "       ducks about the water a clock is found to have (at high\n"
          "       or ultra quality), and for ducks a shell bursting by them\n"
          "       1.5 s in; --life-at seconds draws the life about the\n"
          "       water at that clock, in a still or a play;\n"
          "       --mark-bubbles n rings in a still of a map every place a\n"
          "       swamp bubble comes up over n clocks a third of a second\n"
          "       apart from --life-at (or 1), the player's tank at the\n"
          "       focus (high or ultra); with --mark-dry it also crosses\n"
          "       each swamp square within 14 of the tank, not mined, that\n"
          "       shows no water a bubble can come up from\n"
          "       --pill-fire the pillbox south of the\n"
          "       player's tank firing at it three times, each shell\n"
          "       hitting its right side and its armour going down\n"
          "       unless --damage holds it\n"
          "       --grow a square of grass by the player's tank becoming\n"
          "       forest, its trees growing\n"
          "       --flood x,y,s[,t][/x,y,s...] the player's tank south of a\n"
          "       river across the sample map, each square listed a crater\n"
          "       that becomes river (or the map's terrain t) s seconds in\n"
          "       (below 0: from the start); --flood-tank x,y stands the\n"
          "       tank there;\n"
          "       --flood-set x,y,terrain[/...] gives those squares that\n"
          "       terrain (the map's numbers: 0 building, 4 road, 7 grass)\n"
          "       --flood-churn keeps changing the ground round them\n"
          "       --pickup the player's tank driving north over the dead\n"
          "       pillbox ahead of it and picking it up; --pickup-own makes\n"
          "       it the player's own pillbox, and --pickup-host R,G,B gives\n"
          "       its square that colour as the Log Viewer gives its\n"
          "       pillboxes their teams', the square dropped as it goes\n"
          "       --pill-knock the player's tank firing three times at\n"
          "       the pillbox south of it, its armour going down 3 at\n"
          "       each hit\n"
          "       --gunsight x,y draws the gunsight with its middle at\n"
          "       x,y (squares and fractions of one), as the game does\n"
          "       --ground-threads N gives the view's ground builder N\n"
          "       threads\n"
          "       --plain, --flags, --as-game, --worst and --blackout\n"
          "       are still accepted and do nothing: the drawing they\n"
          "       changed is the game's view's\n"
          "       --fireball-no-top plays --fireball as it is: the thrown\n"
          "       top halves it left out are drawn now\n"
          "       --aim the player's tank on the road facing --heading,\n"
          "       which need not be one of the sixteen frames, firing\n"
          "       twice along it; --aim-boat x,z puts it on a boat\n"
          "       at x,z instead, turning on the spot, not firing;\n"
          "       --aim-turn turns it on the spot on the road from\n"
          "       --heading, clockwise, firing four times as it turns;\n"
          "       --aim-turn-rate N turns it N 256ths of a turn a second\n"
          "       (48; the game turns a tank 100 on grass and road, 50 in\n"
          "       forest and 25 on rubble, swamp, craters and river);\n"
          "       --aim-at x,z stands --aim's or --aim-turn's tank at\n"
          "       x,z in place of the road\n"
          "       --smoke-run the player's tank on open grass standing,\n"
          "       driving north, turning west on the move, driving on and\n"
          "       stopping, firing all the while at an enemy standing\n"
          "       ahead; each frame written prints where the band of\n"
          "       ground the gun points along falls in the picture (with\n"
          "       --damage 0=D, the play for the player's own smoke);\n"
          "       --hold-fire plays it with no shots\n"
          "       --lean out|in|bowl|side|trench|fire|drive|cross|flat the\n"
          "       player's tank by a crater put at (25, 32) and a trench\n"
          "       of five along y 37 from x 23, facing east: climbing out\n"
          "       of the crater, going in, in its bowl, across its north\n"
          "       rim, going down into the trench facing south, firing\n"
          "       east from going in, driving east through the crater,\n"
          "       driving south across the trench, or\n"
          "       on level grass north of it with nothing put down\n"
          "       --settle swamp|rubble|x,z the player's tank driving\n"
          "       east across a swamp put at x 20..29, y 29..33, along\n"
          "       its middle row, or along a row of rubble put at x\n"
          "       22..26, y 37, or standing at x,z facing east; swamp,z\n"
          "       and rubble,z drive along z instead; each frame prints\n"
          "       how the tank sits\n"
          "       --enemy x,z,angle stands one more enemy tank there,\n"
          "       in a still or a play, and in a still with --enemy-boat\n"
          "       on its boat\n"
          "       --ally x,z,angle stands an ally's tank there in a play\n"
          "       --damage N=D[,N=D...] says player N's tank is damaged\n"
          "       D (0 whole .. 1 no armour left) in a play: the player's\n"
          "       own is 0, the enemy 1 and the ally on its boat 2\n"
          "       --scene hero: a tank on a headland firing over the sea at\n"
          "       an island; --hero-shot 0..5 picks its camera (0 the chase\n"
          "       camera, 1 a wide banner, 2 a screen, 3 close on the tank,\n"
          "       4 from the island, 5 from high up), --hero-fire S and\n"
          "       --hero-big S how many seconds before the moment drawn the\n"
          "       tank's gun goes off and the island's tank blows up\n"
          "       --splash sea|river|bridge|boat|shore|salvo|along|across|\n"
          "       turn plays the water's answer to a shell into the open\n"
          "       sea, into a river one square wide, beside a bridge or a\n"
          "       moored boat, an explosion on the bank, five shells\n"
          "       into the sea one after another, and a tank wading along\n"
          "       a river, across one and turning on the spot in one;\n"
          "       --water-fire draws an explosion on the water as on\n"
          "       land as well as its splash\n"
          "       Scene3dShot --selftest [--out file.png]\n");
  return 2;
}

/* An option with no effect, because the game's 3D view does that drawing:
 * accepted, and said to do nothing. */
static void shotNoLonger(const char *arg) {
  printf("Scene3dShot: %s no longer does anything: pictures are drawn by "
         "the game's 3D view\n", arg);
}

/* --aim-turn's rate of turn unless --aim-turn-rate says, in 256ths of a turn
   a second. */
#define AIM_TURN_RATE 48.0f

static bool parseOptions(int argc, char **argv, Options *o) {
  o->out = "scene3d_shot.png";
  o->tile = NULL;
  o->skin = NULL;
  o->width = 960;
  o->height = 720;
  o->eye = v3(4.0f, 7.0f, 13.0f);
  o->target = v3(4.0f, 0.0f, 4.0f);
  o->up = v3(0.0f, 1.0f, 0.0f);
  o->upGiven = false;
  o->fov = 50.0f;
  o->msaa = 0; /* the quality's own count unless given */
  o->fogStart = 0.0f;
  o->fogEnd = 0.0f;
  o->selftest = false;
  o->compose = false;
  o->scene = SCENE_BOARD;
  o->map = NULL;
  o->slide = 0.0f;
  o->zoom = 1.0f;
  o->heading = 0;
  o->focusX = o->focusY = 0;
  o->focusGiven = false;
  memset(o->unseen, 0, sizeof o->unseen);
  o->unseenGiven = false;
  o->terrainOut = NULL;
  o->tilesOut = NULL;
  o->wreck = NULL;
  o->rubble = NULL;
  o->boats = NULL;
  o->mines = NULL;
  o->eyeGiven = false;
  o->allLive = false;
  o->time = 0.0f;
  o->heights = NULL;
  o->hills = false;
  o->noBeams = false;
  o->tiles = false;
  o->quality = SCENE3D_QUALITY_DEFAULT;
  o->detailGiven = false;
  o->detailText = NULL;
  o->noClouds = false;
  o->noWind = false;
  o->noOverhead = false;
  o->lightBearing = SCENE3D_LIGHT_BEARING;
  o->frames = 0;
  o->windFrames = 0;
  o->play = 0;
  o->playStep = 0.05f;
  o->playDie = false;
  o->playFireball = false;
  o->fireballTip = false;
  o->fireballClose = FIRE_CLOSE_NONE;
  o->fireballSea = false;
  o->playSink = false;
  o->playDrive = false;
  o->playCapture = false;
  o->playBaseDies = false;
  o->playPillFire = false;
  o->playPillKnock = false;
  o->playPickup = false;
  o->pickupOwn = false;
  o->pickupHostGiven = false;
  o->playGrow = false;
  o->floodCount = 0;
  o->floodChurn = false;
  o->floodSetCount = 0;
  o->floodTankX = FLOOD_TANK_X;
  o->floodTankY = FLOOD_TANK_Y;
  o->playWade = false;
  o->splash = NULL;
  o->waterFire = false;
  o->smooth = false;
  o->playBirds = false;
  o->playSail = false;
  o->alive = NULL;
  o->playFrom = 0;
  o->playForest = false;
  o->playFight = false;
  o->dusk = false;
  o->playThicket = false;
  o->playCurves = false;
  o->playTracks = false;
  o->playLead = 0.0f;
  o->playSwamp = false;
  o->playFell = false;
  o->playHits = false;
  o->lifeAt = 0.0f;
  o->life = LIFE_NONE;
  o->groundThreads = -1;
  o->playAim = false;
  o->aimBoat = false;
  o->aimTurn = false;
  o->aimLand = false;
  o->aimTurnRate = AIM_TURN_RATE;
  o->playSmokeRun = false;
  o->holdFire = false;
  o->craters = NULL;
  o->lean = NULL;
  o->settle = NULL;
  o->enemyGiven = false;
  o->allyGiven = false;
  o->forestAlone = false;
  o->enemyBoat = false;
  o->enemyX = o->enemyZ = 0.0f;
  o->enemyAngle = 0;
  o->playEvery = 1;
  o->pauseAt = -1;
  o->pauseFrames = 0;
  o->build = NULL;
  for (int i = 0; i < MAX_TANKS; i++) o->damage[i] = SCENE3D_DAMAGE_UNKNOWN;
  o->damageGiven = false;
  o->lightGiven = false;
  o->heroShot = 1;
  o->heroFire = 0.05f;
  o->heroBig = 0.16f;
  o->heroSun = 35.0f;
  o->noGrid = false;
  o->grid = false;
  o->blurs.sightDim = 1.0f;
  o->blurs.sightBlur = 0.0f;
  o->blurs.sightLine = false;
  o->blurs.focusBlur = SCENE3D_FOCUS_BUILT_IN;
  o->blurs.focusStrength = 1.0f;
  o->liveHalf = -1;
  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    const char *value = (i + 1 < argc) ? argv[i + 1] : NULL;
    if (strcmp(arg, "--selftest") == 0) {
      o->selftest = true;
      continue;
    }
    if (strcmp(arg, "--compose") == 0) {
      o->compose = true;
      continue;
    }
    if (strcmp(arg, "--vram") == 0) {
      o->vram = true;
      continue;
    }
    if (strcmp(arg, "--tiles") == 0) {
      o->tiles = true;
      continue;
    }
    if (strcmp(arg, "--plain") == 0) {
      shotNoLonger(arg);
      continue;
    }
    if (strcmp(arg, "--all-live") == 0) {
      o->allLive = true;
      continue;
    }
    if (strcmp(arg, "--sight-shadows") == 0) {
      gSightShadows = true;
      continue;
    }
    if (strcmp(arg, "--top-down") == 0) {
      o->topDown = true;
      continue;
    }
    if (strcmp(arg, "--no-clouds") == 0) {
      o->noClouds = true;
      continue;
    }
    if (strcmp(arg, "--no-wind") == 0) {
      o->noWind = true;
      continue;
    }
    if (strcmp(arg, "--hull-follows") == 0) {
      o->hullFollows = true;
      continue;
    }
    if (strcmp(arg, "--no-overhead") == 0) {
      o->noOverhead = true;
      continue;
    }
    if (strcmp(arg, "--enemy-boat") == 0) {
      o->enemyBoat = true;
      continue;
    }
    if (strcmp(arg, "--no-beams") == 0) {
      o->noBeams = true;
      continue;
    }
    if (strcmp(arg, "--as-game") == 0) {
      /* Accepted, and does nothing: the map scenes are always drawn by the
         game's 3D view. */
      continue;
    }
    if (strcmp(arg, "--no-ring") == 0) {
      o->noRing = true;
      continue;
    }
    if (strcmp(arg, "--no-labels") == 0) {
      o->noLabels = true;
      continue;
    }
    if (strcmp(arg, "--no-grid") == 0) {
      o->noGrid = true;
      continue;
    }
    if (strcmp(arg, "--grid") == 0) {
      o->grid = true;
      continue;
    }
    if (strcmp(arg, "--sight-line") == 0) {
      o->blurs.sightLine = true;
      continue;
    }
    if (strcmp(arg, "--hills") == 0) {
      o->hills = true;
      continue;
    }
    if (strcmp(arg, "--pill-ground") == 0) {
      o->pillGround = true;
      continue;
    }
    if (strcmp(arg, "--sink") == 0) {
      o->playSink = true;
      continue;
    }
    if (strcmp(arg, "--die") == 0) {
      o->playDie = true;
      continue;
    }
    if (strcmp(arg, "--fireball") == 0) {
      o->playFireball = true;
      continue;
    }
    if (strcmp(arg, "--fireball-wreck") == 0) {
      o->playFireball = true;
      o->fireballTip = true;
      continue;
    }
    if (strcmp(arg, "--fireball-close") == 0) {
      o->playFireball = true;
      if (value == NULL) return false;
      i++;
      if (strcmp(value, "below") == 0) {
        o->fireballClose = FIRE_CLOSE_BELOW;
      } else if (strcmp(value, "side") == 0) {
        o->fireballClose = FIRE_CLOSE_SIDE;
      } else if (strcmp(value, "hull") == 0) {
        o->fireballClose = FIRE_CLOSE_HULL;
      } else {
        return false;
      }
      continue;
    }
    if (strcmp(arg, "--fireball-sea") == 0) {
      o->playFireball = true;
      o->fireballSea = true;
      continue;
    }
    if (strcmp(arg, "--fireball-no-top") == 0) {
      o->playFireball = true;
      printf("Scene3dShot: %s plays --fireball: the thrown top halves are "
             "no longer left out\n", arg);
      continue;
    }
    if (strcmp(arg, "--capture") == 0) {
      o->playCapture = true;
      continue;
    }
    if (strcmp(arg, "--base-dies") == 0) {
      o->playBaseDies = true;
      continue;
    }
    if (strcmp(arg, "--flood-churn") == 0) {
      o->floodChurn = true;
      continue;
    }
    if (strcmp(arg, "--grow") == 0) {
      o->playGrow = true;
      continue;
    }
    if (strcmp(arg, "--pickup") == 0) {
      o->playPickup = true;
      continue;
    }
    if (strcmp(arg, "--pickup-own") == 0) {
      o->pickupOwn = true;
      continue;
    }
    if (strcmp(arg, "--pill-knock") == 0) {
      o->playPillKnock = true;
      continue;
    }
    if (strcmp(arg, "--blackout") == 0) {
      shotNoLonger(arg);
      continue;
    }
    if (strcmp(arg, "--pill-fire") == 0) {
      o->playPillFire = true;
      continue;
    }
    if (strcmp(arg, "--drive") == 0) {
      o->playDrive = true;
      continue;
    }
    if (strcmp(arg, "--wade") == 0) {
      o->playWade = true;
      continue;
    }
    if (strcmp(arg, "--water-fire") == 0) {
      o->waterFire = true;
      continue;
    }
    if (strcmp(arg, "--birds") == 0) {
      o->playBirds = true;
      continue;
    }
    if (strcmp(arg, "--sail") == 0) {
      o->playSail = true;
      continue;
    }
    if (strcmp(arg, "--forest") == 0) {
      o->playForest = true;
      continue;
    }
    if (strcmp(arg, "--forest-alone") == 0) {
      o->playForest = true;
      o->forestAlone = true;
      continue;
    }
    if (strcmp(arg, "--fight") == 0) {
      o->playFight = true;
      continue;
    }
    if (strcmp(arg, "--dusk") == 0) {
      o->dusk = true;
      continue;
    }
    if (strcmp(arg, "--smooth") == 0) {
      o->smooth = true;
      continue;
    }
    if (strcmp(arg, "--thicket") == 0) {
      o->playThicket = true;
      continue;
    }
    if (strcmp(arg, "--curves") == 0) {
      o->playCurves = true;
      continue;
    }
    if (strcmp(arg, "--swamp") == 0) {
      o->playSwamp = true;
      continue;
    }
    if (strcmp(arg, "--tracks") == 0) {
      o->playTracks = true;
      continue;
    }
    if (strcmp(arg, "--fell") == 0) {
      o->playFell = true;
      continue;
    }
    if (strcmp(arg, "--hits") == 0) {
      o->playHits = true;
      continue;
    }
    if (strcmp(arg, "--life") == 0 && i + 1 < argc) {
      const char *what = argv[++i];
      o->life = strcmp(what, "bubbles") == 0 ? LIFE_BUBBLES
                : strcmp(what, "gulls") == 0 ? LIFE_GULLS
                : strcmp(what, "ducks") == 0 ? LIFE_DUCKS
                                             : LIFE_NONE;
      if (o->life == LIFE_NONE) return false;
      continue;
    }
    if (strcmp(arg, "--life-at") == 0 && i + 1 < argc) {
      o->lifeAt = (float)atof(argv[++i]);
      continue;
    }
    if (strcmp(arg, "--mark-bubbles") == 0 && i + 1 < argc) {
      o->markBubbles = atoi(argv[++i]);
      if (o->markBubbles < 0) return false;
      continue;
    }
    if (strcmp(arg, "--mark-dry") == 0) {
      o->markDry = true;
      continue;
    }
    if (strcmp(arg, "--aim") == 0) {
      o->playAim = true;
      continue;
    }
    if (strcmp(arg, "--aim-turn") == 0) {
      o->playAim = true;
      o->aimTurn = true;
      continue;
    }
    if (strcmp(arg, "--smoke-run") == 0) {
      o->playSmokeRun = true;
      continue;
    }
    if (strcmp(arg, "--hold-fire") == 0) {
      o->holdFire = true;
      continue;
    }
    if (value == NULL) {
      return false;
    }
    i++;
    if (strcmp(arg, "--out") == 0) {
      o->out = value;
    } else if (strcmp(arg, "--tile") == 0) {
      o->tile = value;
    } else if (strcmp(arg, "--skin") == 0) {
      o->skin = value;
    } else if (strcmp(arg, "--size") == 0) {
      if (sscanf(value, "%dx%d", &o->width, &o->height) != 2 ||
          o->width < 16 || o->height < 16 || o->width > 8192 ||
          o->height > 8192) {
        return false;
      }
    } else if (strcmp(arg, "--scene") == 0) {
      if (strcmp(value, "sample") == 0) {
        o->scene = SCENE_SAMPLE;
      } else if (strcmp(value, "models") == 0) {
        o->scene = SCENE_MODELS;
      } else if (strcmp(value, "effects") == 0) {
        o->scene = SCENE_EFFECTS;
      } else if (strcmp(value, "board") == 0) {
        o->scene = SCENE_BOARD;
      } else if (strcmp(value, "hero") == 0) {
        o->scene = SCENE_HERO;
      } else if (strcmp(value, "pills") == 0) {
        o->scene = SCENE_PILLS;
        o->pillGround = true;
      } else if (strcmp(value, "mines") == 0) {
        o->scene = SCENE_MINES;
      } else if (strcmp(value, "birds") == 0) {
        o->scene = SCENE_BIRDS;
      } else {
        return false;
      }
    } else if (strcmp(arg, "--map") == 0) {
      o->map = value;
      o->scene = SCENE_SAMPLE;
    } else if (strcmp(arg, "--slide") == 0) {
      o->slide = (float)atof(value);
    } else if (strcmp(arg, "--top-angle") == 0) {
      o->topAngle = (float)atof(value);
      if (!(o->topAngle > 0.0f)) return false;
    } else if (strcmp(arg, "--sight-dim") == 0) {
      int percent = atoi(value);
      if (percent < 0 || percent > 100) return false;
      o->blurs.sightDim = (float)percent / 100.0f;
    } else if (strcmp(arg, "--sight-blur") == 0) {
      int percent = atoi(value);
      if (percent < 0 || percent > 200) return false;
      o->blurs.sightBlur = (float)percent / 100.0f;
    } else if (strcmp(arg, "--focus-blur") == 0) {
      static const char *const kFocusNames[SCENE3D_FOCUS_KINDS] = {
          "builtin", "off", "depth", "band", "close"};
      int found = -1;
      for (int k = 0; k < (int)SCENE3D_FOCUS_KINDS; k++) {
        if (strcmp(value, kFocusNames[k]) == 0) found = k;
      }
      if (found < 0) return false;
      o->blurs.focusBlur = (uint32_t)found;
    } else if (strcmp(arg, "--focus-strength") == 0) {
      int percent = atoi(value);
      if (percent < 0 || percent > 200) return false;
      o->blurs.focusStrength = (float)percent / 100.0f;
    } else if (strcmp(arg, "--zoom") == 0) {
      o->zoom = (float)atof(value);
      if (!(o->zoom > 0.0f)) return false;
    } else if (strcmp(arg, "--light-bearing") == 0) {
      o->lightBearing = (float)atof(value);
      o->lightGiven = true;
    } else if (strcmp(arg, "--hero-shot") == 0) {
      o->heroShot = atoi(value);
      if (o->heroShot < 0 || o->heroShot >= HERO_SHOTS) return false;
    } else if (strcmp(arg, "--hero-fire") == 0) {
      o->heroFire = (float)atof(value);
    } else if (strcmp(arg, "--hero-big") == 0) {
      o->heroBig = (float)atof(value);
    } else if (strcmp(arg, "--hero-sun") == 0) {
      o->heroSun = (float)atof(value);
    } else if (strcmp(arg, "--flood") == 0) {
      if (!floodParse(value, o)) return false;
    } else if (strcmp(arg, "--flood-set") == 0) {
      if (!floodSetParse(value, o)) return false;
    } else if (strcmp(arg, "--flood-tank") == 0) {
      if (sscanf(value, "%f,%f", &o->floodTankX, &o->floodTankY) != 2) {
        return false;
      }
    } else if (strcmp(arg, "--pickup-host") == 0) {
      int r = 0, g = 0, b = 0;
      if (sscanf(value, "%d,%d,%d", &r, &g, &b) != 3) return false;
      o->pickupHost[0] = (uint8_t)(r & 255);
      o->pickupHost[1] = (uint8_t)(g & 255);
      o->pickupHost[2] = (uint8_t)(b & 255);
      o->pickupHost[3] = 255;
      o->pickupHostGiven = true;
    } else if (strcmp(arg, "--tank-pictures") == 0) {
      if (!shotTankPicturesParse(value)) return false;
    } else if (strcmp(arg, "--own-colour") == 0) {
      int r = 0, g = 0, b = 0;
      if (sscanf(value, "%d,%d,%d", &r, &g, &b) != 3) return false;
      gOwnColour[0] = (uint8_t)(r & 255);
      gOwnColour[1] = (uint8_t)(g & 255);
      gOwnColour[2] = (uint8_t)(b & 255);
      gOwnColourGiven = true;
    } else if (strcmp(arg, "--gunsight") == 0) {
      /* The middle of the gunsight, in squares and fractions of one. The
         view puts the middle 8.5 pixels in from the corner it is given. */
      float x = 0.0f, y = 0.0f;
      if (sscanf(value, "%f,%f", &x, &y) != 2) return false;
      int px = (int)floorf((x - 8.5f / 16.0f) * 16.0f + 0.5f);
      int py = (int)floorf((y - 8.5f / 16.0f) * 16.0f + 0.5f);
      if (px < 0 || py < 0 || px >= 256 * 16 || py >= 256 * 16) return false;
      gGunsight[0] = (BYTE)(px / 16);
      gGunsight[1] = (BYTE)(py / 16);
      gGunsight[2] = (BYTE)(px % 16);
      gGunsight[3] = (BYTE)(py % 16);
      gGunsightGiven = true;
    } else if (strcmp(arg, "--live") == 0) {
      o->liveHalf = atoi(value);
      if (o->liveHalf < 0) return false;
    } else if (strcmp(arg, "--heading") == 0) {
      o->heading = atoi(value) & 255;
    } else if (strcmp(arg, "--heights") == 0) {
      o->heights = value;
    } else if (strcmp(arg, "--time") == 0) {
      o->time = (float)atof(value);
    } else if (strcmp(arg, "--quality") == 0) {
      o->quality = strcmp(value, "low") == 0      ? SCENE3D_QUALITY_LOW
                   : strcmp(value, "medium") == 0 ? SCENE3D_QUALITY_MEDIUM
                   : strcmp(value, "high") == 0   ? SCENE3D_QUALITY_HIGH
                   : strcmp(value, "ultra") == 0  ? SCENE3D_QUALITY_ULTRA
                                                  : SCENE3D_QUALITY_DEFAULT;
    } else if (strcmp(arg, "--quality-before") == 0) {
      /* low, medium, high or ultra, up to four, comma separated. */
      o->qualityBeforeCount = 0;
      for (const char *q = value; *q != '\0' && o->qualityBeforeCount < 4;) {
        char name[8] = {0};
        size_t n = strcspn(q, ",");
        memcpy(name, q, n < sizeof name - 1 ? n : sizeof name - 1);
        o->qualityBefore[o->qualityBeforeCount++] =
            strcmp(name, "low") == 0      ? SCENE3D_QUALITY_LOW
            : strcmp(name, "medium") == 0 ? SCENE3D_QUALITY_MEDIUM
            : strcmp(name, "high") == 0   ? SCENE3D_QUALITY_HIGH
            : strcmp(name, "ultra") == 0  ? SCENE3D_QUALITY_ULTRA
                                          : SCENE3D_QUALITY_DEFAULT;
        q += n;
        if (*q == ',') q++;
      }
    } else if (strcmp(arg, "--flags") == 0) {
      shotNoLonger(arg);
    } else if (strcmp(arg, "--play") == 0) {
      o->play = atoi(value);
    } else if (strcmp(arg, "--step") == 0) {
      o->playStep = (float)atof(value);
    } else if (strcmp(arg, "--splash") == 0) {
      if (splashCase(value) < 0) return false;
      o->splash = value;
    } else if (strcmp(arg, "--alive") == 0) {
      if (aliveCase(value) < 0) return false;
      o->alive = value;
    } else if (strcmp(arg, "--alive-off") == 0) {
      gAliveOff = (uint32_t)strtoul(value, NULL, 0);
    } else if (strcmp(arg, "--play-from") == 0) {
      o->playFrom = atoi(value) > 0 ? atoi(value) : 0;
    } else if (strcmp(arg, "--build") == 0) {
      if (strcmp(value, "wall") != 0 && strcmp(value, "half") != 0 &&
          strcmp(value, "pill") != 0 && strcmp(value, "repair") != 0 &&
          strcmp(value, "road") != 0 && strcmp(value, "trees") != 0 &&
          strcmp(value, "land") != 0 && strcmp(value, "fly") != 0 &&
          strcmp(value, "mine") != 0 &&
          strcmp(value, "past") != 0) {
        return false;
      }
      o->build = value;
    } else if (strcmp(arg, "--aim-boat") == 0) {
      if (sscanf(value, "%f,%f", &o->aimAt[0], &o->aimAt[1]) != 2) {
        return false;
      }
      o->playAim = true;
      o->aimBoat = true;
      o->aimLand = false;
    } else if (strcmp(arg, "--aim-turn-rate") == 0) {
      o->aimTurnRate = (float)atof(value);
      if (!(o->aimTurnRate > 0.0f && o->aimTurnRate <= 1000.0f)) return false;
    } else if (strcmp(arg, "--aim-at") == 0) {
      if (sscanf(value, "%f,%f", &o->aimAt[0], &o->aimAt[1]) != 2) {
        return false;
      }
      o->aimLand = true;
      o->aimBoat = false;
    } else if (strcmp(arg, "--enemy") == 0) {
      if (sscanf(value, "%f,%f,%d", &o->enemyX, &o->enemyZ, &o->enemyAngle) !=
          3) {
        return false;
      }
      o->enemyGiven = true;
    } else if (strcmp(arg, "--ally") == 0) {
      if (sscanf(value, "%f,%f,%d", &o->allyX, &o->allyZ, &o->allyAngle) !=
          3) {
        return false;
      }
      o->allyGiven = true;
    } else if (strcmp(arg, "--damage") == 0) {
      const char *at = value;
      while (*at != '\0') {
        int player, used = 0;
        float d;
        if (sscanf(at, "%d=%f%n", &player, &d, &used) != 2 || player < 0 ||
            player >= MAX_TANKS) {
          return false;
        }
        o->damage[player] = d;
        at += used;
        if (*at == ',') at++;
        else if (*at != '\0') return false;
      }
      o->damageGiven = true;
    } else if (strcmp(arg, "--lead") == 0) {
      o->playLead = (float)atof(value) > 0.0f ? (float)atof(value) : 0.0f;
    } else if (strcmp(arg, "--every") == 0) {
      o->playEvery = atoi(value) > 0 ? atoi(value) : 1;
    } else if (strcmp(arg, "--pause-at") == 0) {
      o->pauseAt = atoi(value) > 0 ? atoi(value) : 1;
    } else if (strcmp(arg, "--pause-frames") == 0) {
      o->pauseFrames = atoi(value) > 0 ? atoi(value) : 0;
    } else if (strcmp(arg, "--frames") == 0) {
      o->frames = atoi(value);
    } else if (strcmp(arg, "--wind-frames") == 0) {
      o->windFrames = atoi(value) > 0 ? atoi(value) : 0;
    } else if (strcmp(arg, "--ground-threads") == 0) {
      o->groundThreads = atoi(value);
    } else if (strcmp(arg, "--worst") == 0) {
      shotNoLonger(arg);
    } else if (strcmp(arg, "--focus") == 0) {
      if (sscanf(value, "%d,%d", &o->focusX, &o->focusY) != 2 ||
          o->focusX < 1 || o->focusX > MAP_ARRAY_SIZE - 2 || o->focusY < 1 ||
          o->focusY > MAP_ARRAY_SIZE - 2) {
        return false;
      }
      o->focusGiven = true;
    } else if (strcmp(arg, "--unseen") == 0) {
      if (sscanf(value, "%d,%d,%d,%d", &o->unseen[0], &o->unseen[1],
                 &o->unseen[2], &o->unseen[3]) != 4) {
        return false;
      }
      o->unseenGiven = true;
    } else if (strcmp(arg, "--terrain") == 0) {
      o->terrainOut = value;
    } else if (strcmp(arg, "--tiles-out") == 0) {
      o->tilesOut = value;
    } else if (strcmp(arg, "--wreck") == 0) {
      o->wreck = value;
    } else if (strcmp(arg, "--rubble") == 0) {
      o->rubble = value;
    } else if (strcmp(arg, "--boats") == 0) {
      o->boats = value;
    } else if (strcmp(arg, "--craters") == 0) {
      o->craters = value;
    } else if (strcmp(arg, "--lean") == 0) {
      o->lean = value;
    } else if (strcmp(arg, "--settle") == 0) {
      o->settle = value;
    } else if (strcmp(arg, "--mines") == 0) {
      o->mines = value;
    } else if (strcmp(arg, "--eye") == 0) {
      if (!parseVec3(value, &o->eye)) return false;
      o->eyeGiven = true;
    } else if (strcmp(arg, "--target") == 0) {
      if (!parseVec3(value, &o->target)) return false;
    } else if (strcmp(arg, "--up") == 0) {
      if (!parseVec3(value, &o->up)) return false;
      o->upGiven = true;
    } else if (strcmp(arg, "--fov") == 0) {
      o->fov = (float)atof(value);
      if (o->fov < 1.0f || o->fov > 170.0f) return false;
    } else if (strcmp(arg, "--msaa") == 0) {
      o->msaa = atoi(value);
    } else if (strcmp(arg, "--detail") == 0) {
      o->detailText = value;
    } else if (strcmp(arg, "--fog") == 0) {
      if (sscanf(value, "%f,%f", &o->fogStart, &o->fogEnd) != 2) return false;
    } else {
      return false;
    }
  }
  scene3dDetailOfQuality(o->quality, &o->detail);
  if (o->detailText != NULL && !detailParse(o->detailText, o)) {
    return false;
  }
  if (o->msaa == 0) {
    o->msaa = o->detail.samples;
  }
  if (o->liveHalf < 0) {
    /* The game's ground is live in the classic view's window round the
       tank, which is what a server gives a player unless it widens it. */
    o->liveHalf = OVERVIEW_CLASSIC_HALF;
  }
  if (o->selftest) {
    /* Straight down on the middle of the board, north at the top. */
    o->width = 512;
    o->height = 512;
    o->eye = v3(4.0f, 11.0f, 4.0f);
    o->target = v3(4.0f, 0.0f, 4.0f);
    o->up = v3(0.0f, 0.0f, -1.0f);
    o->upGiven = true;
    o->fov = 50.0f;
    o->fogStart = 0.0f;
    o->fogEnd = 0.0f;
    o->compose = false;
    o->scene = SCENE_BOARD;
    o->map = NULL;
  }
  if (!o->upGiven) {
    /* Looking straight up or down leaves "up" with no meaning; use north,
     * which is what the classic view does. */
    Vec3 f = v3Normalise(v3Sub(o->target, o->eye));
    if (fabsf(f.y) > 0.999f) {
      o->up = v3(0.0f, 0.0f, -1.0f);
    }
  }
  return true;
}

/* ---- drawing the scene ---- */

/* The scene once uploaded. */
typedef struct ShotScene {
  Scene3dGpuMesh    *solid, *sheet, *sprite, *shadow;
  Scene3dGpuTexture *sheetTex, *discTex;
} ShotScene;

/* Draws one frame of the scene into the target. */
static bool drawScene(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                      const ShotScene *scene, const Scene3dGpuFrame *frame) {
  if (!scene3dGpuFrameBegin(gpu, target, frame)) {
    return false;
  }
  Scene3dGpuDraw draw;
  memset(&draw, 0, sizeof draw);
  matIdentity(draw.model);

  draw.mesh = scene->solid;
  scene3dGpuFrameDraw(gpu, &draw);

  draw.mesh = scene->sheet;
  draw.texture = scene->sheetTex;
  scene3dGpuFrameDraw(gpu, &draw);

  draw.mesh = scene->sprite;
  draw.texture = scene->discTex;
  draw.alphaCutoff = 0.5f;
  draw.flags = SCENE3D_DRAW_TWO_SIDED;
  scene3dGpuFrameDraw(gpu, &draw);

  /* The same sprite again through the model matrix: moved two squares east
   * and one south, and hazed halfway to the fog colour. */
  draw.model[12] = 2.0f;
  draw.model[14] = 1.0f;
  draw.haze = 0.5f;
  scene3dGpuFrameDraw(gpu, &draw);

  matIdentity(draw.model);
  draw.mesh = scene->shadow;
  draw.texture = NULL;
  draw.alphaCutoff = 0.0f;
  draw.haze = 0.0f;
  draw.flags = SCENE3D_DRAW_BLEND;
  scene3dGpuFrameDraw(gpu, &draw);

  return scene3dGpuFrameEnd(gpu);
}

/* Fills in a frame's matrix and camera position for one camera. */
static void frameSetCamera(Scene3dGpuFrame *frame, Vec3 eye, Vec3 target,
                           Vec3 up, float fov, int width, int height) {
  float view[16], proj[16];
  matLookAt(view, eye, target, up);
  matPerspective(proj, fov, (float)width / (float)height, 0.1f, 200.0f);
  matMul(frame->viewProj, proj, view);
  frame->cameraPos[0] = eye.x;
  frame->cameraPos[1] = eye.y;
  frame->cameraPos[2] = eye.z;
}

/* The clouds' sheet lies over the ground the rig looks at, and how
 * strongly they are drawn goes by the frame's eye, which --eye may have
 * moved away from the rig's. */
static void frameSetClouds(Scene3dGpuFrame *frame, const Options *o,
                           const Scene3dCamera *cam) {
  Scene3dCamera at = *cam;
  memcpy(at.eye, frame->cameraPos, sizeof at.eye);
  frame->clouds = scene3dCameraClouds(&at);
  frame->cloudLevel = scene3dCameraCloudLevel(&at);
  frame->cloudSize = scene3dCameraCloudSize();
  frame->cloudsOverhead =
      o->noOverhead ? 0.0f : scene3dCameraCloudsOverhead(&at);
  if (o->noClouds) {
    frame->clouds = frame->cloudsOverhead = 0.0f;
  }
}

/* Fills in the light, sky and haze the map scenes are drawn with. */
static void mapSceneLookDay(Scene3dGpuFrame *frame, const Options *o,
                            const Scene3dCamera *cam);

/* The frame's look, and with --dusk the same with most of its light taken
 * away, the sky's with it: a picture for seeing what gives light of its own,
 * which no game's view draws. */
static void mapSceneLook(Scene3dGpuFrame *frame, const Options *o,
                         const Scene3dCamera *cam) {
  mapSceneLookDay(frame, o, cam);
  if (o->dusk) {
    for (int i = 0; i < 3; i++) {
      frame->lightColour[i] *= 0.22f;
      frame->ambient[i] *= 0.38f;
      frame->clearColour[i] *= 0.30f;
      frame->fogColour[i] *= 0.30f;
      frame->skyTop[i] *= 0.30f;
      frame->skyHorizon[i] *= 0.30f;
      frame->cloudColour[i] *= 0.40f;
    }
  }
}

static void mapSceneLookDay(Scene3dGpuFrame *frame, const Options *o,
                            const Scene3dCamera *cam) {
  static const float kSky[3] = {0.62f, 0.74f, 0.86f};
  /* The sun is fairly high, on the side of the sky the view's is
   * (SCENE3D_LIGHT_BEARING) unless --light-bearing says another. */
  scene3dLookLightDir(o->lightBearing, 0.6020797f, 0.80f, frame->lightDir);
  frame->lightColour[0] = 0.62f;
  frame->lightColour[1] = 0.60f;
  frame->lightColour[2] = 0.54f;
  frame->ambient[0] = 0.46f;
  frame->ambient[1] = 0.48f;
  frame->ambient[2] = 0.54f;
  for (int i = 0; i < 3; i++) {
    frame->clearColour[i] = kSky[i];
    frame->fogColour[i] = kSky[i];
  }
  frame->clearColour[3] = 1.0f;
  if (o->fogEnd > o->fogStart) {
    frame->fogStart = o->fogStart;
    frame->fogEnd = o->fogEnd;
  } else {
    /* Haze begins past the live block and is complete where the built
     * ground runs out, measured from wherever the camera is. */
    frame->fogStart = cam->distance + 22.0f;
    frame->fogEnd = cam->distance + 60.0f;
  }
  /* --skin's colours, its haze laid about the eye's distance as the view's
   * is. */
  scene3dLookFrame(&gLook, frame, cam->distance);
  frame->shoreBand = scene3dLookShoreBandOfDetail(&gLook, &o->detail);
}

/* ---- a short play on the sample map ---- */

/* Puts a list entry at a point given in squares. */
static void playPlace(BYTE *mx, BYTE *my, BYTE *wx, BYTE *wy, float x,
                      float z) {
  *mx = (BYTE)floorf(x);
  *my = (BYTE)floorf(z);
  *wx = (BYTE)((x - floorf(x)) * 256.0f);
  *wy = (BYTE)((z - floorf(z)) * 256.0f);
}

static uint8_t shotHit(int x, int y, uint8_t terrain);

/* An explosion steps on a frame every EXPLOAD_UPDATE_TIME game ticks
 * (explosions.c): three of 20 ms. */
#define PLAY_BANG_STEP 0.06f
/* An explosion's frame `since` seconds after it began, or 0 once it is over
 * or before it has begun. */
static BYTE playBangFrame(float since) {
  int stage = (int)floorf(since / PLAY_BANG_STEP);
  if (since < 0.0f || stage >= 8) return 0;
  return (BYTE)(SHELL_EXPLOSION1 - stage);
}

/* The lists as they stand `t` seconds into the play, and the map changed to
 * match. Things happen that the 3D view has to work out for itself: the
 * player's tank drives north over grass, fires and turns; an enemy drives
 * east and is blown up; an ally sails down the river; a builder walks west
 * and stops; a tree is felled and two walls are knocked down; a shell lands
 * in the river. Returns true when the map changed at this step. */
static bool playLists(float t, float step, bool die, bool sink, ShotMap *map,
                      screenTanks *tanks, struct screenLgmObj lgm[2],
                      struct screenBulletsObj shot[6], screenBullets *bullets,
                      float self[3]) {
  const float dieAt = 2.2f, killAt = 1.6f, sinkAt = 0.8f;
  bool changed = false;
  int n = 0, b = 0;
  float x, z, heading;

  memset(tanks, 0, sizeof *tanks);
  memset(lgm, 0, 2 * sizeof lgm[0]);
  memset(shot, 0, 6 * sizeof shot[0]);

  /* The player: north at 1.4 squares a second, then a turn on the spot,
     then on the way it faces. */
  x = 41.5f;
  z = 41.4f - 1.4f * (t < 2.0f ? t : 2.0f);
  heading = t < 2.0f ? 0.0f : t < 3.0f ? (t - 2.0f) * 0.9f : 0.9f;
  if (t > 3.0f) {
    x += sinf(heading) * 1.4f * (t - 3.0f);
    z -= cosf(heading) * 1.4f * (t - 3.0f);
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  playPlace(&tanks->pos[n].mx, &tanks->pos[n].my, &tanks->pos[n].wx,
            &tanks->pos[n].wy, x - 0.5f, z - 0.5f);
  tanks->pos[n].angle = (BYTE)(heading * 256.0f / 6.2831853f);
  tanks->pos[n].frame =
      (BYTE)((die && t >= dieAt + 0.05f) ? 255 : TANK_SELF_2);
  tanks->pos[n].playerNum = 0;
  n++;
  /* An enemy heading east along the grass, gone once it has blown up. */
  if (t < killAt + 0.05f) {
    playPlace(&tanks->pos[n].mx, &tanks->pos[n].my, &tanks->pos[n].wx,
              &tanks->pos[n].wy, 42.2f + 1.3f * t - 0.5f, 39.5f - 0.5f);
    tanks->pos[n].angle = 64;
    tanks->pos[n].frame = TANK_EVIL_9;
    tanks->pos[n].playerNum = 1;
    n++;
  }
  /* An ally on a boat, south down the river, slowing to a stop; with
     --sink it is blown up on the way and the camera is on it. */
  if (!sink || t < sinkAt + 0.05f) {
    playPlace(&tanks->pos[n].mx, &tanks->pos[n].my, &tanks->pos[n].wx,
              &tanks->pos[n].wy, 47.5f - 0.5f,
              30.0f + 1.2f * (t < 2.5f ? t : 2.5f) - 0.5f);
    tanks->pos[n].angle = 128;
    tanks->pos[n].frame = TANK_GOODBOAT_8;
    tanks->pos[n].playerNum = 2;
    n++;
  }
  if (sink) {
    self[0] = 47.5f;
    self[1] = 30.0f + 1.2f * sinkAt + 0.6f;
    self[2] = 0.0f;
  }
  tanks->numTanksScreen = (BYTE)n;

  /* A builder walking west and stopping to work, and one coming down. */
  playPlace(&lgm[0].mx, &lgm[0].my, &lgm[0].wx, &lgm[0].wy,
            40.6f - 0.8f * (t < 1.5f ? t : 1.5f), 39.3f);
  lgm[0].frame = LGM0;
  lgm[0].next = &lgm[1];
  playPlace(&lgm[1].mx, &lgm[1].my, &lgm[1].wx, &lgm[1].wy, 39.0f, 37.0f);
  lgm[1].frame = LGM3;

  /* The player fires at 0.6 s: a shell north at 7 squares a second for half
     a second, and an explosion where it stops. */
  *bullets = NULL;
  if (t >= 0.6f && t < 1.1f) {
    playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy, 41.5f,
              41.4f - 1.4f * 0.6f - 0.55f - 7.0f * (t - 0.6f));
    shot[b].frame = SHELL_DIR0;
    b++;
  }
  {
    /* Where each explosion is and when it begins: the shell's, one in the
       river, the enemy's and, with --die, the player's own. */
    const float at[5][3] = {
      {41.0f, 41.4f - 1.4f * 0.6f - 0.55f - 3.5f - 0.5f, 1.1f},
      {47.0f, 32.0f, 0.8f},
      {42.2f + 1.3f * killAt - 0.5f, 39.0f, killAt},
      {41.0f, 41.4f - 2.8f - 0.5f, die ? dieAt : -100.0f},
      {47.0f, 30.0f + 1.2f * sinkAt - 0.5f, sink ? sinkAt : -100.0f},
    };
    for (int i = 0; i < 5; i++) {
      BYTE frame = playBangFrame(t - at[i][2]);
      if (frame == 0) continue;
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy, at[i][0],
                at[i][1]);
      shot[b].frame = frame;
      b++;
    }
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];

  /* The ground: a tree goes at 1 s, and a wall is hit at 1.4 s and another
     at 2.4 s, each left a half building by its one hit. Each is done in the
     one step that crosses its time. */
  if (t >= 1.0f && t - step < 1.0f) {
    map->terrain[38][39] = GRASS;
    changed = true;
  }
  if (t >= 1.4f && t - step < 1.4f) {
    map->terrain[43][37] = shotHit(43, 37, map->terrain[43][37]);
    changed = true;
  }
  if (t >= 2.4f && t - step < 2.4f) {
    map->terrain[43][38] = shotHit(43, 38, map->terrain[43][38]);
    changed = true;
  }
  return changed;
}

/* The --fireball play, on the sample map. A fireball steps every two game
 * ticks, FIRE_STEP of a square along its way, and leaves an explosion where
 * it was at each step, kept to the sixteenth of a square as the game keeps
 * explosions; it is listed itself at its exact middle. Once its steps are
 * done it goes off where it is: the big blast on its square and the four
 * round it, or the small one on its square alone. */
#define FIRE_TICK 0.04f
#define FIRE_STEP (48.0f / 256.0f)
#define FIRE_SHOTS 64

typedef struct FireRun {
  float x, z;   /* where it is thrown from */
  float dx, dz; /* a step */
  float at;     /* when */
  int   steps;
  bool  big;
  bool  sea;    /* its next step is into the deep sea: gone with no
                   explosion */
} FireRun;

/* How many steps fireball f has made `t` seconds into the play: -1 before
 * it is thrown, past f->steps once it has gone off. */
static int fireSteps(const FireRun *f, float t) {
  if (t < f->at) return -1;
  return (int)floorf((t - f->at) / FIRE_TICK + 1e-4f);
}

static void fireAt(const FireRun *f, int step, float *x, float *z) {
  *x = f->x + f->dx * (float)step;
  *z = f->z + f->dz * (float)step;
}

/* Fireball f's entries in the lists at `t`, from shot[*b] on. */
static void fireList(const FireRun *f, float t,
                     struct screenBulletsObj shot[FIRE_SHOTS], int *b) {
  int made = fireSteps(f, t);
  float x, z;
  if (made < 0) return;
  if (made <= f->steps && *b < FIRE_SHOTS) {
    fireAt(f, made, &x, &z);
    playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy, x, z);
    shot[*b].frame = SHELL_EXPLOSION1;
    (*b)++;
  }
  /* Its trail: one where it was at each step made, kept to the
     sixteenth. */
  for (int j = 1; j <= made && j <= f->steps; j++) {
    BYTE frame = playBangFrame(t - f->at - (float)j * FIRE_TICK);
    if (frame == 0 || *b >= FIRE_SHOTS) continue;
    fireAt(f, j - 1, &x, &z);
    playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
              floorf(x * 16.0f) / 16.0f, floorf(z * 16.0f) / 16.0f);
    shot[*b].frame = frame;
    (*b)++;
  }
  /* Its last explosion, at the corners of the squares it covers. */
  if (made > f->steps && !f->sea) {
    static const int kRound[5][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    BYTE frame =
        playBangFrame(t - f->at - (float)(f->steps + 1) * FIRE_TICK);
    fireAt(f, f->steps, &x, &z);
    for (int k = 0; frame != 0 && k < (f->big ? 5 : 1) && *b < FIRE_SHOTS;
         k++) {
      playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
                floorf(x) + (float)kRound[k][0],
                floorf(z) + (float)kRound[k][1]);
      shot[*b].frame = frame;
      (*b)++;
    }
  }
}

/* The lists `t` seconds into the --fireball play. An enemy creeping west
 * ahead and to the right of the player is killed by a shell and throws a
 * small fireball west, in front of the camera; then the player's own tank, driving north, is
 * killed and throws a big one forty steps north over the grass. self is
 * what the game's view follows: the player's tank, then their fireball
 * where it is (fireFollowed set), and then where it went off; with wreck
 * set it stays at the place their tank died. */
static void fireballLists(float t, bool wreck, bool sea, screenTanks *tanks,
                          struct screenBulletsObj shot[FIRE_SHOTS],
                          screenBullets *bullets, float self[3],
                          bool *fireFollowed) {
  const float dieAt = 1.0f, killAt = 0.5f;
  /* With `sea`, the player is east of the road and the fireball goes north
     over the river into the lake of deep sea. */
  const float startX = sea ? 56.55f : 41.55f, startZ = sea ? 35.9f : 41.4f;
  const FireRun own = {startX, startZ - 1.4f * dieAt, 0.0f, -FIRE_STEP, dieAt,
                       40, true, sea};
  const FireRun enemy = {44.4f - 0.5f * killAt, 39.6f, -FIRE_STEP, 0.0f,
                         killAt, 12, false, false};
  int n = 0, b = 0, made;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, FIRE_SHOTS * sizeof shot[0]);
  *fireFollowed = false;

  /* The player, north at 1.4 squares a second until killed. */
  self[0] = own.x;
  self[1] = startZ - 1.4f * (t < dieAt ? t : dieAt);
  self[2] = 0.0f;
  playPlace(&tanks->pos[n].mx, &tanks->pos[n].my, &tanks->pos[n].wx,
            &tanks->pos[n].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[n].angle = 0;
  tanks->pos[n].frame = (BYTE)(t >= dieAt ? TANK_TRANSPARENT : TANK_SELF_0);
  tanks->pos[n].playerNum = 0;
  n++;
  if (t < killAt) {
    playPlace(&tanks->pos[n].mx, &tanks->pos[n].my, &tanks->pos[n].wx,
              &tanks->pos[n].wy, 44.4f - 0.5f * t - 0.5f, enemy.z - 0.5f);
    tanks->pos[n].angle = 192;
    tanks->pos[n].frame = TANK_EVIL_9;
    tanks->pos[n].playerNum = 1;
    n++;
  }
  tanks->numTanksScreen = (BYTE)n;

  fireList(&enemy, t, shot, &b);
  fireList(&own, t, shot, &b);
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  *bullets = b > 0 ? &shot[0] : NULL;

  made = fireSteps(&own, t);
  if (made >= 0 && !wreck) {
    fireAt(&own, made <= own.steps ? made : own.steps, &self[0], &self[1]);
    *fireFollowed = true;
  }
}

/* The --drive play: an enemy tank on the grass south of the road, at rest,
 * then setting off east, swinging right and back left again, stopping
 * sharply and standing; a shell bursts beside it as it stands. Its place
 * moves once a game tick (DRIVE_TICK), as the lists do, however often the
 * play is drawn. self is where it is and which way it faces. */
#define DRIVE_TICK 0.02f
static void driveLists(float t, screenTanks *tanks,
                       struct screenBulletsObj shot[6], screenBullets *bullets,
                       float self[3]) {
  const float rest = 0.6f, accel = 2.2f, top = 2.2f, cruise = 0.15f;
  const float turnRate = 1.5f, turnTime = 0.6f, brake = 0.35f;
  const float hitAt = 4.6f, slice = 0.002f;
  const float gather = top / accel;
  float x = 41.0f, z = 43.5f, heading = 1.5707963f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  /* Its speed and turn at each moment, added up in small slices. */
  for (float u = 0.0f; u < k; u += slice) {
    float s = u - rest, speed = 0.0f, turn = 0.0f;
    float bendAt = gather + cruise, stopAt = bendAt + 2.0f * turnTime;
    if (s > 0.0f) {
      speed = s < gather ? accel * s : top;
      if (s >= bendAt && s < bendAt + turnTime) turn = turnRate;
      if (s >= bendAt + turnTime && s < stopAt) turn = -turnRate;
      if (s >= stopAt) speed = s < stopAt + brake ? top * (1.0f - (s - stopAt) / brake) : 0.0f;
    }
    heading += turn * slice;
    x += sinf(heading) * speed * slice;
    z -= cosf(heading) * speed * slice;
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = (BYTE)((int)(heading * 256.0f / 6.2831853f + 0.5f) & 255);
  tanks->pos[0].frame = TANK_EVIL_9;
  tanks->pos[0].playerNum = 1;
  tanks->numTanksScreen = 1;
  /* A shell bursts on its left side. */
  {
    BYTE frame = playBangFrame(t - hitAt);
    if (frame != 0) {
      /* Listed by the game pixel, as a shell's explosion is. */
      playPlace(&shot[0].mx, &shot[0].my, &shot[0].wx, &shot[0].wy,
                floorf((x + 0.35f - 0.5f) * 16.0f) / 16.0f,
                floorf((z - 0.5f) * 16.0f) / 16.0f);
      shot[0].frame = frame;
      *bullets = &shot[0];
    }
  }
}

/* A shell fired at `firedAt` from a tank at (x, z) facing `dir` (0..15, a
 * sixteenth of a turn clockwise from north): in flight from just ahead of
 * the muzzle at 7 squares a second for half a second, then an explosion
 * where it stops. Adds whichever is listed at `t` to shot[*b]. */
static void playShot(float t, float firedAt, float x, float z, int dir,
                     struct screenBulletsObj *shot, int *b) {
  float fx = sinf((float)dir * 6.2831853f / 16.0f);
  float fz = -cosf((float)dir * 6.2831853f / 16.0f);
  float run = 0.55f + 7.0f * (t - firedAt);
  if (t >= firedAt && t < firedAt + 0.5f) {
    playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
              x + fx * run, z + fz * run);
    shot[*b].frame = (BYTE)(SHELL_DIR0 + dir);
    (*b)++;
  } else {
    /* Listed by the game pixel at a square's corner, half a square before
       its middle. */
    BYTE frame = playBangFrame(t - firedAt - 0.5f);
    float end = 0.55f + 3.5f;
    if (frame == 0) return;
    playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
              floorf((x + fx * end - 0.5f) * 16.0f) / 16.0f,
              floorf((z + fz * end - 0.5f) * 16.0f) / 16.0f);
    shot[*b].frame = frame;
    (*b)++;
  }
}

/* The --splash plays, on the sample map. Each has one tank, the player's,
 * which the camera follows; shells are listed in flight for 0.4 s and then
 * as an explosion at the game pixel where they stop, at a square's corner
 * half a square before its middle, as the game lists them. */
enum {
  SPLASH_SEA, SPLASH_RIVER, SPLASH_BRIDGE, SPLASH_BOAT, SPLASH_SHORE,
  SPLASH_SALVO, SPLASH_ALONG, SPLASH_ACROSS, SPLASH_TURN, SPLASH_CASES
};
#define SPLASH_MINE_X 46 /* where --splash shore's explosion is listed, as a */
#define SPLASH_MINE_Y 20 /* mine's on the river's bank would be */
static int splashCase(const char *name) {
  static const char *const kNames[SPLASH_CASES] = {
    "sea", "river", "bridge", "boat", "shore", "salvo", "along", "across",
    "turn"
  };
  for (int i = 0; name != NULL && i < SPLASH_CASES; i++) {
    if (strcmp(name, kNames[i]) == 0) return i;
  }
  return -1;
}

/* A shell from (x0, z0) landing at (x1, z1) at `lands` seconds: in flight
 * for the 0.4 s before, then an explosion. */
static void splashShell(float t, float lands, float x0, float z0, float x1,
                        float z1, int dir, struct screenBulletsObj *shot,
                        int *b) {
  if (t >= lands - 0.4f && t < lands) {
    float part = 1.0f - (lands - t) / 0.4f;
    playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
              x0 + (x1 - x0) * part, z0 + (z1 - z0) * part);
    shot[*b].frame = (BYTE)(SHELL_DIR0 + dir);
    (*b)++;
  } else {
    BYTE frame = playBangFrame(t - lands);
    if (frame == 0) return;
    playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
              floorf((x1 - 0.5f) * 16.0f) / 16.0f,
              floorf((z1 - 0.5f) * 16.0f) / 16.0f);
    shot[*b].frame = frame;
    (*b)++;
  }
}

static void splashLists(float t, int which, screenTanks *tanks,
                        struct screenBulletsObj shot[6],
                        screenBullets *bullets, float self[3]) {
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  float x = 40.5f, z = 61.0f, heading = 3.1415927f;
  int b = 0, angle;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  switch (which) {
    case SPLASH_SEA:
      splashShell(t, 0.8f, x, z + 0.6f, 40.5f, 65.0f, 8, shot, &b);
      break;
    case SPLASH_SALVO: {
      static const float kAt[5][3] = {
        {39.8f, 64.6f, 0.5f}, {41.2f, 65.1f, 0.7f}, {40.3f, 65.7f, 0.9f},
        {41.0f, 64.2f, 1.1f}, {39.6f, 65.4f, 1.3f}
      };
      for (int i = 0; i < 5; i++) {
        splashShell(t, kAt[i][2], x, z + 0.6f, kAt[i][0], kAt[i][1], 8, shot,
                    &b);
      }
      break;
    }
    case SPLASH_RIVER:
      x = 41.5f; z = 17.5f; heading = 1.5707963f;
      splashShell(t, 0.8f, x + 0.6f, z, 44.5f, 17.5f, 4, shot, &b);
      break;
    case SPLASH_BRIDGE:
      x = 41.5f; z = 15.6f; heading = 1.5707963f;
      splashShell(t, 0.8f, x + 0.6f, z, 44.5f, 15.6f, 4, shot, &b);
      break;
    case SPLASH_BOAT:
      x = 47.5f; z = 47.3f; heading = 1.5707963f;
      splashShell(t, 0.8f, x + 0.6f, z, 50.6f, 47.3f, 4, shot, &b);
      break;
    case SPLASH_SHORE: {
      BYTE frame = playBangFrame(t - 0.5f);
      x = 43.5f; z = 20.5f; heading = 1.5707963f;
      if (frame != 0) {
        playPlace(&shot[0].mx, &shot[0].my, &shot[0].wx, &shot[0].wy,
                  (float)SPLASH_MINE_X, (float)SPLASH_MINE_Y);
        shot[0].frame = frame;
        b = 1;
      }
      break;
    }
    case SPLASH_ALONG: {
      /* South along the river two squares wide, and stopping. */
      float go = k - 0.3f;
      if (go < 0.0f) go = 0.0f;
      if (go > 3.0f) go = 3.0f;
      x = 51.0f; z = 50.5f + 1.6f * go; heading = 3.1415927f;
      break;
    }
    case SPLASH_ACROSS: {
      /* East off the grass, across the river and up the far bank. */
      float go = k - 0.3f;
      if (go < 0.0f) go = 0.0f;
      if (go > 3.2f) go = 3.2f;
      x = 45.2f + 1.6f * go; z = 20.5f; heading = 1.5707963f;
      break;
    }
    case SPLASH_TURN: {
      /* Standing in the river, then a turn on the spot, then standing. */
      float go = k - 0.5f;
      if (go < 0.0f) go = 0.0f;
      if (go > 2.0f) go = 2.0f;
      x = 51.0f; z = 55.0f; heading = 1.6f * go;
      break;
    }
    default:
      break;
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  angle = (int)(heading * 256.0f / 6.2831853f + 0.5f) & 255;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --alive plays, on the sample map: small things happening in the world
 * for the 3D view to work out from the lists and the map. Each has the
 * player's tank, which the camera follows. Returns true when the map
 * changed at this step.
 *   crater   a mine goes off three squares ahead of the tank, which stands
 *            facing north, and leaves a crater with no other beside it
 *   craters  four go off one after another, each beside the last, and
 *            their craters join each other and the two the map has there
 *            into one patch
 *   launch   the tank drives east to a boat moored on the river, takes it,
 *            crosses and runs ashore on the far bank, leaving the boat
 *   sink     another player's tank wades east from the lake's edge into
 *            deep sea and is listed no more, while the player's tank
 *            watches from the bank */
enum { ALIVE_CRATER, ALIVE_CRATERS, ALIVE_LAUNCH, ALIVE_SINK, ALIVE_CASES };
static int aliveCase(const char *name) {
  static const char *const kNames[ALIVE_CASES] = { "crater", "craters",
                                                   "launch", "sink" };
  for (int i = 0; name != NULL && i < ALIVE_CASES; i++) {
    if (strcmp(name, kNames[i]) == 0) return i;
  }
  return -1;
}

static bool aliveLists(float t, float step, int which, ShotMap *map,
                       screenTanks *tanks, struct screenBulletsObj shot[6],
                       screenBullets *bullets, float self[3]) {
  /* Where each mine goes off and when: none in the first second, while the
     view has not yet looked at the ground twice and so takes no change to
     it for something that happened. */
  static const float kMine[4][3] = {
    {41.0f, 38.0f, 1.2f}, {41.0f, 39.0f, 1.7f}, {42.0f, 38.0f, 2.2f},
    {42.0f, 37.0f, 2.7f}
  };
  float x = 41.5f, z = 41.2f, heading = 0.0f;
  bool changed = false, boat = false;
  /* Another player's tank, where there is one. */
  float ex = -1.0f, ez = 0.0f;
  int b = 0, angle;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  if (which == ALIVE_CRATER || which == ALIVE_CRATERS) {
    int mines = which == ALIVE_CRATER ? 1 : 4;
    for (int i = 0; i < mines; i++) {
      /* Listed at its square's corner, as a mine's explosion is, and the
         square a crater a moment after it goes off. */
      BYTE frame = playBangFrame(t - kMine[i][2]);
      float turns = kMine[i][2] + 0.05f;
      if (frame != 0) {
        playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                  kMine[i][0], kMine[i][1]);
        shot[b].frame = frame;
        b++;
      }
      if (t >= turns && t - step < turns) {
        map->terrain[(int)kMine[i][0]][(int)kMine[i][1]] = CRATER;
        changed = true;
      }
    }
  }
  if (which == ALIVE_LAUNCH) {
    /* The boat lies on the river's west column at first; the tank is aboard
       from the moment it is over that square until it is over the far bank,
       and leaves the boat on the east column. */
    const float kBoards = 47.05f, kLands = 49.05f;
    float before;
    heading = 1.5707963f;
    z = 20.5f;
    x = 45.0f + (t > 0.8f ? t - 0.8f : 0.0f);
    before = 45.0f + (t - step > 0.8f ? t - step - 0.8f : 0.0f);
    if (x > 50.6f) x = 50.6f;
    if (t <= 0.0f) {
      map->terrain[47][20] = BOAT;
      changed = true;
    }
    if (x >= kBoards && before < kBoards) {
      map->terrain[47][20] = RIVER;
      changed = true;
    }
    if (x >= kLands && before < kLands) {
      map->terrain[48][20] = BOAT;
      changed = true;
    }
    boat = x >= kBoards && x < kLands;
  } else if (which == ALIVE_SINK) {
    /* The other tank is gone once it is a little way into the deep. */
    heading = 1.5707963f;
    x = 52.4f;
    z = 23.5f;
    ez = 23.5f;
    ex = 53.5f + (t > 0.6f ? (t - 0.6f) * 0.9f : 0.0f);
    if (ex > 55.45f) ex = -1.0f;
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  angle = (int)(heading * 256.0f / 6.2831853f + 0.5f) & 255;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15) +
                               (boat ? TANK_BOAT_ADD : 0));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (ex >= 0.0f) {
    playPlace(&tanks->pos[1].mx, &tanks->pos[1].my, &tanks->pos[1].wx,
              &tanks->pos[1].wy, ex - 0.5f, ez - 0.5f);
    tanks->pos[1].angle = 64;
    tanks->pos[1].frame = (BYTE)(TANK_EVIL_0 + 4);
    tanks->pos[1].playerNum = 1;
    tanks->numTanksScreen = 2;
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
  return changed;
}

/* The --wade play: the player's tank, with no boat, drives east off the
 * grass into the river, stands in it and fires east; an ally on a boat
 * lying still further down the river fires north. self is the wading
 * tank. */
static void wadeLists(float t, screenTanks *tanks,
                      struct screenBulletsObj shot[6], screenBullets *bullets,
                      float self[3]) {
  const float from = 44.5f, to = 48.0f, z = 32.5f, speed = 1.6f, setOff = 0.2f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  float x = from + speed * (k - setOff);
  int b = 0;

  if (x < from) x = from;
  if (x > to) x = to;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = x;
  self[1] = z;
  self[2] = 1.5707963f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = 64;
  tanks->pos[0].frame = TANK_SELF_4;
  tanks->pos[0].playerNum = 0;
  playPlace(&tanks->pos[1].mx, &tanks->pos[1].my, &tanks->pos[1].wx,
            &tanks->pos[1].wy, 51.0f - 0.5f, 38.0f - 0.5f);
  tanks->pos[1].angle = 0;
  tanks->pos[1].frame = TANK_GOODBOAT_0;
  tanks->pos[1].playerNum = 2;
  tanks->numTanksScreen = 2;
  playShot(t, 3.4f, x, z, 4, shot, &b);
  playShot(t, 2.0f, 51.0f, 38.0f, 0, shot, &b);
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --sail play: an ally on a boat in the lake north east of the river,
 * lying still, then sailing east along its south side, turning north at
 * speed and sailing on, and slowing to a stop; a shell bursts in the open
 * water of the lake as it sets off. Its place moves once a game tick, as the
 * lists do. self is the boat. */
static void sailLists(float t, screenTanks *tanks,
                      struct screenBulletsObj shot[6], screenBullets *bullets,
                      float self[3]) {
  const float rest = 0.4f, accel = 2.0f, top = 1.8f, leg = 1.6f;
  const float turnRate = 1.4f, turnTime = 1.12f, after = 0.9f, brake = 0.8f;
  const float bangAt = 0.7f, slice = 0.002f;
  const float gather = top / accel;
  float x = 53.6f, z = 27.2f, heading = 1.5707963f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  int angle;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  for (float u = 0.0f; u < k; u += slice) {
    float s = u - rest, speed = 0.0f, turn = 0.0f;
    float bendAt = gather + leg, stopAt = bendAt + turnTime + after;
    if (s > 0.0f) {
      speed = s < gather ? accel * s : top;
      if (s >= bendAt && s < bendAt + turnTime) turn = -turnRate;
      if (s >= stopAt) {
        speed = s < stopAt + brake ? top * (1.0f - (s - stopAt) / brake) : 0.0f;
      }
    }
    heading += turn * slice;
    x += sinf(heading) * speed * slice;
    z -= cosf(heading) * speed * slice;
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  angle = (int)(heading * 256.0f / 6.2831853f + 0.5f) & 255;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_GOODBOAT_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 2;
  tanks->numTanksScreen = 1;
  {
    /* Listed by the game pixel at a square's corner, half a square before
       its middle, as a shell's explosion is. */
    BYTE frame = playBangFrame(t - bangAt);
    if (frame != 0) {
      playPlace(&shot[0].mx, &shot[0].my, &shot[0].wx, &shot[0].wy, 55.0f,
                24.0f);
      shot[0].frame = frame;
      *bullets = &shot[0];
    }
  }
}

/* The --birds play: the player's tank stands on the grass east of the big
 * forest, facing west into it, and fires twice, at 0.4 s and 2.4 s; both
 * shells burst in the trees four squares ahead. self is the tank. */
#define BIRDS_TANK_X 36.5f
#define BIRDS_TANK_Z 50.5f
static void birdsLists(float t, screenTanks *tanks,
                       struct screenBulletsObj shot[6], screenBullets *bullets,
                       float self[3]) {
  int b = 0;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = BIRDS_TANK_X;
  self[1] = BIRDS_TANK_Z;
  self[2] = 4.712389f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, BIRDS_TANK_X - 0.5f, BIRDS_TANK_Z - 0.5f);
  tanks->pos[0].angle = 192;
  tanks->pos[0].frame = TANK_SELF_12;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  playShot(t, 0.4f, BIRDS_TANK_X, BIRDS_TANK_Z, 12, shot, &b);
  playShot(t, 2.4f, BIRDS_TANK_X, BIRDS_TANK_Z, 12, shot, &b);
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --forest play: the player's tank sets off from the grass east of the
 * big forest, drives west into it at a tank's speed on grass and on through
 * it, and passes an enemy standing in the trees a little south of its way.
 * Its place moves once a game tick, as the lists do. self is the tank. */
static void forestLists(float t, bool alone, screenTanks *tanks,
                        float self[3]) {
  const float from = 36.2f, z = 47.6f, speed = 1.4f, setOff = 0.2f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  float x = from - speed * (k - setOff);

  if (x > from) x = from;
  memset(tanks, 0, sizeof *tanks);
  self[0] = x;
  self[1] = z;
  self[2] = 4.712389f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = 192;
  tanks->pos[0].frame = TANK_SELF_12;
  tanks->pos[0].playerNum = 0;
  playPlace(&tanks->pos[1].mx, &tanks->pos[1].my, &tanks->pos[1].wx,
            &tanks->pos[1].wy, 31.2f - 0.5f, 48.5f - 0.5f);
  tanks->pos[1].angle = 0;
  tanks->pos[1].frame = TANK_EVIL_0;
  tanks->pos[1].playerNum = 1;
  tanks->numTanksScreen = alone ? 1 : 2;
}

/* The --fight play: the player's tank stands still facing north while
 * FIGHT_GUNS shells are fired over the ground ahead of it, from a grid of
 * places FIGHT_GAP apart and each a different way round the compass. Each
 * gun fires again every FIGHT_EVERY seconds, its shell flying half a second
 * and bursting where it stops, and the guns are spread evenly over that
 * time, so at any moment about five in nine of the shells are in the air
 * and four in nine are bursting, at every stage of an explosion at once.
 * self is the tank. */
#define FIGHT_GUNS   72
#define FIGHT_ACROSS 9
#define FIGHT_GAP    1.4f
#define FIGHT_EVERY  0.9f
static void fightLists(float t, screenTanks *tanks,
                       struct screenBulletsObj shot[FIGHT_GUNS],
                       screenBullets *bullets, float self[3]) {
  int b = 0;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, FIGHT_GUNS * sizeof shot[0]);
  *bullets = NULL;
  self[0] = 41.5f;
  self[1] = 45.5f;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_0;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  for (int i = 0; i < FIGHT_GUNS; i++) {
    float x = 36.0f + (float)(i % FIGHT_ACROSS) * FIGHT_GAP;
    float z = 32.5f + (float)(i / FIGHT_ACROSS) * FIGHT_GAP;
    float since = fmodf(t + (float)i * (FIGHT_EVERY / (float)FIGHT_GUNS),
                        FIGHT_EVERY);
    playShot(since, 0.0f, x, z, (i * 7) % 16, shot, &b);
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --aim play: the player's tank stands on the road facing `angle`
 * (0..255, clockwise from north), which need not be one of the sixteen
 * frames, and fires at 0.2 s and again at 0.9 s along that angle at 7
 * squares a second. A shell is listed as the game lists one: its frame the
 * nearest of the sixteen, its angle the full one. The tank too is listed
 * with the frame nearest its angle. With `turn` it turns on the spot from
 * `angle` at `turnRate`, 256ths of a turn a second, and fires twice more, at 1.6 s and 2.3 s, each
 * shell along the angle it was fired at. With landAt it stands there in
 * place of the road. self is the tank. */
static void aimLists(float t, int angle, const float *boatAt,
                     const float *landAt, bool turn, float turnRate,
                     screenTanks *tanks,
                     struct screenBulletsObj shot[6],
                     screenBullets *bullets, float self[3]) {
  const float fireAt[4] = {0.2f, 0.9f, 1.6f, 2.3f};
  const int fires = turn ? 4 : 2;
  const int start = angle;
  float heading;
  /* On a boat it turns on the spot, a sixteenth of the way round each half
     second, a frame at a time, as a tank turning in the game is listed. */
  if (boatAt != NULL) angle = (angle + 16 * (int)(t / 0.5f)) & 255;
  /* Turning on the spot on the road: steadily clockwise, its angle listed
     as a whole number and its frame the sixteenth nearest. */
  if (turn && boatAt == NULL && t > 0.0f) {
    angle = (start + (int)(turnRate * t)) & 255;
  }
  heading = (float)angle * 6.2831853f / 256.0f;
  int b = 0;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = boatAt != NULL ? boatAt[0] : landAt != NULL ? landAt[0] : 41.5f;
  self[1] = boatAt != NULL ? boatAt[1] : landAt != NULL ? landAt[1] : 41.2f;
  self[2] = heading;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame =
      (BYTE)((boatAt != NULL ? TANK_SELFBOAT_0 : TANK_SELF_0) +
             (((angle + 8) / 16) & 15));
  if (boatAt != NULL) t = -1.0f; /* standing, never firing */
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  for (int i = 0; i < fires; i++) {
    float run = 0.55f + 7.0f * (t - fireAt[i]);
    /* Each shell goes the way the tank aimed as it fired. */
    int at = turn ? (start + (int)(turnRate * fireAt[i])) & 255 : angle;
    float h = (float)at * 6.2831853f / 256.0f;
    if (t < fireAt[i] || t >= fireAt[i] + 0.5f) continue;
    playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
              self[0] + sinf(h) * run, self[1] - cosf(h) * run);
    shot[b].frame = (BYTE)(SHELL_DIR0 + (((at + 7) / 16) & 15));
    shot[b].angle = (BYTE)at;
    b++;
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --thicket play: the player's tank stands in the big forest facing
 * west, so the trees round it are thinned, and fires at 0.2 s into the trees
 * four squares ahead; at 0.4 s a shell from the east bursts by it, among the
 * thinned trees. self is the tank. */
static void thicketLists(float t, screenTanks *tanks,
                         struct screenBulletsObj shot[6],
                         screenBullets *bullets, float self[3]) {
  int b = 0;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = 32.5f;
  self[1] = 48.5f;
  self[2] = 4.712389f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 192;
  tanks->pos[0].frame = TANK_SELF_12;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  playShot(t, 0.2f, self[0], self[1], 12, shot, &b);
  playShot(t, 0.4f, self[0] + 3.6f, self[1] + 0.6f, 12, shot, &b);
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --curves play: the player's tank sets off on the open grass east of
 * the river and drives a figure of eight at a tank's speed on grass, a loop
 * turning right and then one turning left, and stops where it began. Its
 * place moves once a game tick, as the lists do. self is the tank. */
static void curvesLists(float t, screenTanks *tanks, float self[3]) {
  const float rest = 0.3f, accel = 2.0f, top = 1.4f, radius = 1.2f;
  const float slice = 0.002f;
  const float loop = 6.2831853f * radius / top;
  float x = 56.0f, z = 33.5f, heading = 0.0f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  int angle;

  memset(tanks, 0, sizeof *tanks);
  for (float u = 0.0f; u < k; u += slice) {
    float s = u - rest, speed = 0.0f, turn = 0.0f;
    if (s > 0.0f && s < 2.0f * loop + 0.3f) {
      speed = s < top / accel ? accel * s : top;
      if (s > 2.0f * loop) speed = top * (1.0f - (s - 2.0f * loop) / 0.3f);
      turn = (s < loop ? 1.0f : -1.0f) * speed / radius;
    }
    heading += turn * slice;
    x += sinf(heading) * speed * slice;
    z -= cosf(heading) * speed * slice;
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  angle = (int)(heading * 256.0f / 6.2831853f + 0.5f) & 255;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
}

/* The --tracks play: the player's tank sets off on the rubble west of the
 * road, drives east over grass and across the road, turns north east into
 * the crater beyond it and east again over the grass, and stops: every
 * kind of open ground a track mark is told apart on but swamp, which
 * --swamp crosses. Its place moves once a game tick, as the lists do. self
 * is the tank. */
static void tracksLists(float t, screenTanks *tanks, float self[3]) {
  const float rest = 0.3f, top = 1.4f, slice = 0.002f;
  float x = 34.3f, z = 40.5f, heading = 1.5707963f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  int angle;

  memset(tanks, 0, sizeof *tanks);
  for (float u = rest; u < k; u += slice) {
    if (x >= 45.5f) break;
    heading = x < 41.0f || z <= 39.5f ? 1.5707963f : 0.7853982f;
    x += sinf(heading) * top * slice;
    z -= cosf(heading) * top * slice;
  }
  self[0] = x;
  self[1] = z;
  self[2] = heading;
  angle = (int)(heading * 256.0f / 6.2831853f + 0.5f) & 255;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
}

/* Where the --smoke-run play's tank is `t` seconds in and which way it
 * faces: standing facing north for a second, then north at a tank's speed on
 * grass, turning left on the move until it faces west, the way the wind
 * blows the smoke at ultra quality, on west for a second and stopped there.
 * Its place moves once a game tick, as the lists do. */
#define SMOKE_RUN_REST  1.0f
#define SMOKE_RUN_EVERY 0.9f /* seconds between its shots, the first at 0.5 */
static void smokeRunPose(float t, float pose[3]) {
  const float speed = 1.4f, straight = 2.0f, turnRate = 1.05f;
  const float turnTime = 1.5f, after = 1.0f, slice = 0.002f;
  float x = 47.5f, z = 58.0f, heading = 0.0f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  for (float u = 0.0f; u < k; u += slice) {
    float s = u - SMOKE_RUN_REST, v = 0.0f, turn = 0.0f;
    if (s > 0.0f && s < straight + turnTime + after) v = speed;
    if (s >= straight && s < straight + turnTime) turn = -turnRate;
    heading += turn * slice;
    x += sinf(heading) * v * slice;
    z -= cosf(heading) * v * slice;
  }
  pose[0] = x;
  pose[1] = z;
  pose[2] = heading;
}

/* A heading in radians as a list's angle, 0..255 clockwise from north. */
static int smokeRunAngle(float heading) {
  return (int)floorf(heading * 256.0f / 6.2831853f + 0.5f) & 255;
}

/* The --smoke-run play: the player's tank on the open grass south of the
 * road moves as smokeRunPose says and fires along the way it faces every
 * SMOKE_RUN_EVERY seconds, each shell flying half a second and bursting
 * where it stops. Two enemy tanks stand still: one north of where it sets
 * off and one west of where it stops, each a little over four squares ahead
 * of it; with holdFire it does not fire. self is the player's tank. */
static void smokeRunLists(float t, bool holdFire, screenTanks *tanks,
                          struct screenBulletsObj shot[6],
                          screenBullets *bullets, float self[3]) {
  static const float kEnemy[2][3] = {{47.5f, 52.5f, 128.0f},
                                     {40.5f, 53.9f, 64.0f}};
  int angle, b = 0;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  smokeRunPose(t, self);
  angle = smokeRunAngle(self[2]);
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  for (int i = 0; i < 2; i++) {
    int a = (int)kEnemy[i][2];
    playPlace(&tanks->pos[i + 1].mx, &tanks->pos[i + 1].my,
              &tanks->pos[i + 1].wx, &tanks->pos[i + 1].wy,
              kEnemy[i][0] - 0.5f, kEnemy[i][1] - 0.5f);
    tanks->pos[i + 1].angle = (BYTE)a;
    tanks->pos[i + 1].frame = (BYTE)(TANK_EVIL_0 + (((a + 8) / 16) & 15));
    tanks->pos[i + 1].playerNum = (BYTE)(1 + 2 * i);
  }
  tanks->numTanksScreen = 3;
  for (float fired = 0.5f; fired <= t && b < 6 && !holdFire;
       fired += SMOKE_RUN_EVERY) {
    float from[3], fx, fz, since = t - fired;
    int a;
    BYTE frame;
    if (since >= 0.5f + 0.4f) continue;
    smokeRunPose(fired, from);
    a = smokeRunAngle(from[2]);
    fx = sinf(from[2]);
    fz = -cosf(from[2]);
    if (since < 0.5f) {
      float run = 0.55f + 7.0f * since;
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                from[0] + fx * run, from[1] + fz * run);
      shot[b].frame = (BYTE)(SHELL_DIR0 + (((a + 7) / 16) & 15));
      shot[b].angle = (BYTE)a;
      b++;
      continue;
    }
    frame = playBangFrame(since - 0.5f);
    if (frame == 0) continue;
    /* Listed by the game pixel at a square's corner, half a square before
       its middle. */
    playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
              floorf((from[0] + fx * 4.05f - 0.5f) * 16.0f) / 16.0f,
              floorf((from[1] + fz * 4.05f - 0.5f) * 16.0f) / 16.0f);
    shot[b].frame = frame;
    b++;
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
}

static void projectToPixel(const float viewProj[16], Vec3 p, int width,
                           int height, int *px, int *py);

/* The --lean play's ground: one crater by itself and a trench of five
 * joined ones, on open grass west of the fort. */
#define LEAN_CRATER_X 25
#define LEAN_CRATER_Z 32
#define LEAN_TRENCH_X 23
#define LEAN_TRENCH_Z 37
static void leanMap(ShotMap *m) {
  m->terrain[LEAN_CRATER_X][LEAN_CRATER_Z] = CRATER;
  shotFill(m, LEAN_TRENCH_X, LEAN_TRENCH_Z, LEAN_TRENCH_X + 4, LEAN_TRENCH_Z,
           CRATER);
}

/* The --lean play's record of the ground, as the game's view keeps one and
 * hands it to its tanks: they stand on the ground as it is drawn, craters
 * and all, rather than on level ground. */
static bool leanGround(const OverviewMap *om, bool tiles) {
  static Scene3dGroundSeen *seen;
  static uint8_t dirty[SCENE3D_CHUNK_COUNT];
  if (seen == NULL) seen = malloc(sizeof *seen);
  if (seen == NULL) return false;
  memset(seen, 0, sizeof *seen);
  scene3dGroundSeenReset(seen);
  scene3dGroundSeenSetStyle(seen, tiles ? SCENE3D_GROUND_STYLE_TILES
                                        : SCENE3D_GROUND_STYLE_PAINTED);
  scene3dGroundSeenSetMiniature(seen,
                                gLook.style == SCENE3D_STYLE_MINIATURE);
  scene3dGroundSync(seen, om, dirty);
  scene3dEntityStateSetGround(NULL, seen);
  return true;
}

/* Where the --lean play's tank is `t` seconds in for the case named, and
 * which way it faces; whether it fires, at `fireAt` seconds. */
#define LEAN_SPEED 1.4f
static void leanPose(float t, const char *which, float pose[3],
                     bool *fires) {
  const float cx = (float)LEAN_CRATER_X + 0.5f;
  const float cz = (float)LEAN_CRATER_Z + 0.5f;
  const float east = 1.5707963f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  *fires = false;
  pose[0] = cx;
  pose[1] = cz;
  pose[2] = east;
  if (strcmp(which, "out") == 0) {
    pose[0] = cx + 0.4f;
  } else if (strcmp(which, "in") == 0 || strcmp(which, "fire") == 0) {
    pose[0] = cx - 0.4f;
    *fires = which[0] == 'f';
  } else if (strcmp(which, "side") == 0) {
    pose[1] = cz - 0.42f;
  } else if (strcmp(which, "trench") == 0) {
    pose[0] = (float)LEAN_TRENCH_X + 2.5f;
    pose[1] = (float)LEAN_TRENCH_Z + 0.5f - 0.4f;
    pose[2] = 3.1415927f;
  } else if (strcmp(which, "drive") == 0) {
    pose[0] = cx - 1.4f + LEAN_SPEED * k;
  } else if (strcmp(which, "cross") == 0) {
    pose[0] = (float)LEAN_TRENCH_X + 2.5f;
    pose[1] = (float)LEAN_TRENCH_Z + 0.5f - 1.4f + LEAN_SPEED * k;
    pose[2] = 3.1415927f;
  } else if (strcmp(which, "flat") == 0) {
    pose[1] = cz - 3.0f;
  }
}

/* The --lean play: the player's tank as leanPose says, and for "fire" a
 * shell fired east at 0.1 seconds that flies half a second at the game's
 * shell speed and then bursts. */
static void leanLists(float t, const char *which, screenTanks *tanks,
                      struct screenBulletsObj shot[6], screenBullets *bullets,
                      float self[3]) {
  const float fireAt = 0.1f;
  bool fires;
  int angle, b = 0;

  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  leanPose(t, which, self, &fires);
  angle = smokeRunAngle(self[2]);
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (fires && t >= fireAt) {
    float since = t - fireAt;
    float fx = sinf(self[2]), fz = -cosf(self[2]);
    if (since < 0.5f) {
      float run = 0.55f + 7.0f * since;
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                self[0] + fx * run, self[1] + fz * run);
      shot[b].frame = (BYTE)(SHELL_DIR0 + (((angle + 7) / 16) & 15));
      shot[b].angle = (BYTE)angle;
      b++;
    } else {
      BYTE frame = playBangFrame(since - 0.5f);
      if (frame != 0) {
        playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                  floorf((self[0] + fx * 4.05f - 0.5f) * 16.0f) / 16.0f,
                  floorf((self[1] + fz * 4.05f - 0.5f) * 16.0f) / 16.0f);
        shot[b].frame = frame;
        b++;
      }
    }
  }
  if (b > 0) *bullets = &shot[0];
}

/* The --settle play's ground: a swamp five squares deep and a row of
 * rubble, on open grass west of the fort. */
#define SETTLE_SWAMP_X  20
#define SETTLE_SWAMP_Z  29
#define SETTLE_RUBBLE_X 22
#define SETTLE_RUBBLE_Z 37
static void settleMap(ShotMap *m) {
  shotFill(m, SETTLE_SWAMP_X, SETTLE_SWAMP_Z, SETTLE_SWAMP_X + 9,
           SETTLE_SWAMP_Z + 4, SWAMP);
  shotFill(m, SETTLE_RUBBLE_X, SETTLE_RUBBLE_Z, SETTLE_RUBBLE_X + 4,
           SETTLE_RUBBLE_Z, RUBBLE);
}

/* The --settle play's ground as the tanks read it: a record synced with the
 * map, which the process's own reads go by, so that a tank stands on the
 * swamp and rubble as they are drawn; the rubble's pieces are those of the
 * process's look and skin, as its chunks are built. */
static bool settleGround(const OverviewMap *om, bool tiles) {
  static Scene3dGroundSeen *seen;
  static uint8_t dirty[SCENE3D_CHUNK_COUNT];
  if (seen == NULL) seen = malloc(sizeof *seen);
  if (seen == NULL) return false;
  memset(seen, 0, sizeof *seen);
  scene3dGroundSeenReset(seen);
  scene3dGroundSeenSetStyle(seen, tiles ? SCENE3D_GROUND_STYLE_TILES
                                        : SCENE3D_GROUND_STYLE_PAINTED);
  scene3dGroundSeenSetMiniature(seen,
                                gLook.style == SCENE3D_STYLE_MINIATURE);
  scene3dGroundSync(seen, om, dirty);
  return true;
}

/* The --settle play: the player's tank driving east at LEAN_SPEED across
 * the swamp's middle row or along the rubble (or, for swamp,z or rubble,z,
 * along that z), from a square and a half before it, or standing still at
 * the x,z given. */
static void settleLists(float t, const char *which, screenTanks *tanks,
                        float self[3]) {
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  int angle;
  self[2] = 1.5707963f;
  if (strncmp(which, "swamp", 5) == 0) {
    self[0] = (float)SETTLE_SWAMP_X - 1.5f + LEAN_SPEED * k;
    self[1] = (float)SETTLE_SWAMP_Z + 2.5f;
    (void)sscanf(which, "swamp,%f", &self[1]);
  } else if (strncmp(which, "rubble", 6) == 0) {
    self[0] = (float)SETTLE_RUBBLE_X - 1.5f + LEAN_SPEED * k;
    self[1] = (float)SETTLE_RUBBLE_Z + 0.5f;
    (void)sscanf(which, "rubble,%f", &self[1]);
  } else if (sscanf(which, "%f,%f", &self[0], &self[1]) != 2) {
    self[0] = (float)SETTLE_SWAMP_X + 4.5f;
    self[1] = (float)SETTLE_SWAMP_Z + 2.5f;
  }
  memset(tanks, 0, sizeof *tanks);
  angle = smokeRunAngle(self[2]);
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = (BYTE)angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
}

/* Prints where, in frame k of the --smoke-run play, the band of ground the
 * gun of the tank at self points along falls in the picture: the corners of
 * SMOKE_BAND_FROM to SMOKE_BAND_TO squares ahead and SMOKE_BAND_HALF to
 * each side, a tank's height over the ground, and the line along its middle
 * a square at a time. A picture with and one without the tank's smoke can
 * then be compared over the part of the picture a player aims through. */
#define SMOKE_BAND_FROM 1.0f
#define SMOKE_BAND_TO   8.0f
#define SMOKE_BAND_HALF 0.75f
#define SMOKE_BAND_UP   0.25f
static void smokeRunBand(int k, const float self[3], const float viewProj[16],
                         int width, int height) {
  static const float kCorner[4][2] = {{SMOKE_BAND_FROM, -SMOKE_BAND_HALF},
                                      {SMOKE_BAND_TO, -SMOKE_BAND_HALF},
                                      {SMOKE_BAND_TO, SMOKE_BAND_HALF},
                                      {SMOKE_BAND_FROM, SMOKE_BAND_HALF}};
  float fx = sinf(self[2]), fz = -cosf(self[2]);
  printf("band %03d heading %.3f:", k, self[2]);
  for (int i = 0; i < 4 + 8; i++) {
    float ahead = i < 4 ? kCorner[i][0] : (float)(i - 3);
    float side = i < 4 ? kCorner[i][1] : 0.0f;
    float x = self[0] + fx * ahead - fz * side;
    float z = self[1] + fz * ahead + fx * side;
    int px = 0, py = 0;
    projectToPixel(viewProj,
                   v3(x, scene3dGroundHeightAt(gHeights, x, z) + SMOKE_BAND_UP,
                      z),
                   width, height, &px, &py);
    printf("%s%d,%d", i == 4 ? " | " : " ", px, py);
  }
  printf("\n");
}

/* The --life play: the player's tank standing at the focus, turned to the
 * life about the water lifeFind found, and for ducks a shell bursting
 * LIFE_BANG_AT seconds in between them and the tank. self is the tank. */
#define LIFE_BANG_AT 1.5f
static struct {
  float clock;      /* the entity builder's clock at the play's start */
  float x, z;       /* the tank */
  uint8_t angle;
  bool  bang;
  float bangX, bangZ;
} gLife;

static void lifeTank(screenTanks *tanks, float self[3]) {
  memset(tanks, 0, sizeof *tanks);
  self[0] = gLife.x;
  self[1] = gLife.z;
  self[2] = scene3dEntityHeadingFromAngle(gLife.angle);
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, gLife.x - 0.5f, gLife.z - 0.5f);
  tanks->pos[0].angle = gLife.angle;
  tanks->pos[0].frame = (BYTE)(TANK_SELF_0 + (((gLife.angle + 8) / 16) & 15));
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
}

static void lifeLists(float t, screenTanks *tanks,
                      struct screenBulletsObj shot[6], screenBullets *bullets,
                      float self[3]) {
  BYTE frame;
  lifeTank(tanks, self);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  frame = gLife.bang ? playBangFrame(t - LIFE_BANG_AT) : 0;
  if (frame != 0) {
    playPlace(&shot[0].mx, &shot[0].my, &shot[0].wx, &shot[0].wy,
              floorf((gLife.bangX - 0.5f) * 16.0f) / 16.0f,
              floorf((gLife.bangZ - 0.5f) * 16.0f) / 16.0f);
    shot[0].frame = frame;
    *bullets = &shot[0];
  }
}

/* Finds a clock at which the life o->life asks for is about the tank at the
 * focus: steps the entity builder's clock on from 1, or from what --life-at
 * gives, and builds the tank alone at each until a bubble lies 1 to 6 squares
 * from it, gulls 4 to 10, or ducks sitting 2.6 to 7. Leaves the play's start
 * in gLife. */
static bool lifeFind(const Options *o, const ShotMap *map,
                     const OverviewMap *om, Scene3dPlacement *placed,
                     int maxPlaced) {
  static screenTanks tanks;
  float self[3];
  gLife.x = (float)map->focusX + 0.5f;
  gLife.z = (float)map->focusY + 0.5f;
  gLife.angle = 0;
  gLife.bang = false;
  for (int j = 0; j < 2000; j++) {
    float clock = o->lifeAt > 0.0f ? o->lifeAt + (float)j * 3.7f
                                   : 1.0f + (float)j * 3.7f;
    float sx = 0.0f, sz = 0.0f;
    int found = 0;
    scene3dEntitiesReset();
    scene3dEntitiesSetWallClock(false);
    shotEntitiesDetail(o);
    scene3dEntitiesSetClockIn(NULL, clock);
    scene3dEntitiesAdvance(0.0f);
    lifeTank(&tanks, self);
    int count = scene3dEntitiesBuild(placed, maxPlaced, &tanks, NULL, NULL,
                                     om, gHeights);
    for (int i = 0; i < count && i < maxPlaced; i++) {
      const Scene3dPlacement *p = &placed[i];
      float dx = p->pos[0] - gLife.x, dz = p->pos[2] - gLife.z;
      float d = sqrtf(dx * dx + dz * dz);
      bool want =
          o->life == LIFE_BUBBLES
              ? p->kind == SCENE3D_MODEL_RIPPLE &&
                    p->param >= SCENE3D_RIPPLE_BUBBLE && d > 1.0f && d < 6.0f
          : o->life == LIFE_GULLS
              ? p->kind == SCENE3D_MODEL_BIRD &&
                    p->param >= SCENE3D_BIRD_GULL &&
                    p->param < SCENE3D_BIRD_DUCK && d > 4.0f && d < 10.0f
              : p->kind == SCENE3D_MODEL_BIRD &&
                    p->param == SCENE3D_BIRD_SITTING && d > 2.6f && d < 7.0f;
      if (want) {
        sx += p->pos[0];
        sz += p->pos[2];
        found++;
      }
    }
    if (found > 0) {
      float dx, dz, d;
      sx /= (float)found;
      sz /= (float)found;
      dx = sx - gLife.x;
      dz = sz - gLife.z;
      d = sqrtf(dx * dx + dz * dz);
      gLife.clock = clock;
      gLife.angle = (uint8_t)((int)(atan2f(dx, -dz) * 256.0f / 6.2831853f +
                                    256.5f) & 255);
      if (o->life == LIFE_DUCKS) {
        gLife.bang = true;
        gLife.bangX = sx - dx / d * 1.6f;
        gLife.bangZ = sz - dz / d * 1.6f;
      }
      printf("life: clock %.1f, %d found about %.2f,%.2f, %.1f squares "
             "away; the tank turned to %d\n",
             clock, found, sx, sz, d, gLife.angle);
      scene3dEntitiesReset();
      return true;
    }
  }
  printf("life: none found\n");
  scene3dEntitiesReset();
  return false;
}

/* --mark-bubbles: builds the player's tank alone at the focus at o->markBubbles
 * clocks a third of a second apart and rings in the picture every place a
 * swamp bubble or its ring stands at any of them, so a still shows where
 * bubbles come up over a long play. Only the picture is marked: nothing is
 * added to the scene. */
static void markBubbles(const Options *o, const ShotMap *map,
                        const OverviewMap *om, const float viewProj[16],
                        uint8_t *rgba) {
  static const uint8_t kRing[3] = {SCENE3D_PAL_FX_FLASH_BURST};
  static const uint8_t kEdge[3] = {SCENE3D_PAL_CHAR};
  static screenTanks tanks;
  enum { MARK_MOST = 4096 };
  static float spot[MARK_MOST][2];
  static int dry[MARK_MOST][2];
  Scene3dPlacement *placed;
  int spots = 0, seen = 0, drys = 0, swamps = 0;
  Uint64 spent = 0, worst = 0;
  float self[3];
  placed = (Scene3dPlacement *)malloc(PLAY_PLACED_MAX * sizeof *placed);
  if (placed == NULL) return;
  gLife.x = (float)map->focusX + 0.5f;
  gLife.z = (float)map->focusY + 0.5f;
  gLife.angle = (uint8_t)o->heading;
  gLife.bang = false;
  if (o->tiles) {
    /* Ground from the tile sheet shows none of the view's pools, as the
       game's view tells its entity builder. */
    scene3dEntitiesSetSwamp(1u << SCENE3D_SURFACE_SWAMP, NULL, 0, 1.0f);
  }
  /* One state for the whole run, as the game's view keeps one, so what it
     keeps from one build to the next is timed as it is in play. */
  scene3dEntitiesReset();
  scene3dEntitiesSetWallClock(false);
  shotEntitiesDetail(o);
  scene3dEntitiesSetStyle(gLook.style);
  for (int j = 0; j < o->markBubbles; j++) {
    scene3dEntitiesSetClockIn(NULL, (o->lifeAt > 0.0f ? o->lifeAt : 1.0f) +
                                        (float)j / 3.0f);
    scene3dEntitiesAdvance(0.0f);
    lifeTank(&tanks, self);
    Uint64 began = SDL_GetTicksNS();
    int count = scene3dEntitiesBuild(placed, PLAY_PLACED_MAX, &tanks, NULL,
                                     NULL, om, gHeights);
    Uint64 took = SDL_GetTicksNS() - began;
    spent += took;
    if (took > worst) worst = took;
    for (int i = 0; i < count && i < PLAY_PLACED_MAX; i++) {
      const Scene3dPlacement *p = &placed[i];
      bool known = false;
      if (p->kind != SCENE3D_MODEL_RIPPLE) continue;
      if (p->param < SCENE3D_RIPPLE_BUBBLE &&
          (p->param < SCENE3D_RIPPLE_GENTLE ||
           p->param >= SCENE3D_RIPPLE_GENTLE + SCENE3D_RIPPLE_STAGES)) {
        continue;
      }
      {
        int mx = (int)floorf(p->pos[0]), my = (int)floorf(p->pos[2]);
        if (mx < 0 || my < 0 || mx >= MAP_ARRAY_SIZE || my >= MAP_ARRAY_SIZE ||
            scene3dGroundKindOfTile(om->tile[mx][my]) !=
                SCENE3D_GROUND_SWAMP) {
          continue;
        }
      }
      seen++;
      for (int k = 0; k < spots && !known; k++) {
        known = fabsf(spot[k][0] - p->pos[0]) < 1e-4f &&
                fabsf(spot[k][1] - p->pos[2]) < 1e-4f;
      }
      if (!known && spots < MARK_MOST) {
        spot[spots][0] = p->pos[0];
        spot[spots][1] = p->pos[2];
        spots++;
      }
    }
  }
  if (o->markDry) {
    for (int my = map->focusY - 14; my <= map->focusY + 14; my++) {
      for (int mx = map->focusX - 14; mx <= map->focusX + 14; mx++) {
        if (mx < 0 || my < 0 || mx >= MAP_ARRAY_SIZE || my >= MAP_ARRAY_SIZE ||
            scene3dGroundKindOfTile(om->tile[mx][my]) !=
                SCENE3D_GROUND_SWAMP ||
            (om->flags[mx][my] & OVERVIEW_F_MINE) != 0) {
          continue;
        }
        swamps++;
        if (!scene3dEntitiesSwampBubblesIn(NULL, om, mx, my) &&
            drys < MARK_MOST) {
          dry[drys][0] = mx;
          dry[drys][1] = my;
          drys++;
        }
      }
    }
  }
  scene3dEntitiesReset();
  free(placed);
  for (int k = 0; k < drys; k++) {
    /* A cross in the middle of the square. */
    static const uint8_t kCross[3] = {SCENE3D_PAL_FX_WAKE};
    float cx = (float)dry[k][0] + 0.5f, cz = (float)dry[k][1] + 0.5f;
    int px = 0, py = 0;
    float y = scene3dGroundHeightAt(gHeights, cx, cz);
    projectToPixel(viewProj, v3(cx, y, cz), o->width, o->height, &px, &py);
    for (int d = -5; d <= 5; d++) {
      for (int w = -1; w <= 1; w++) {
        const int at[2][2] = {{px + d + w, py + d}, {px + d + w, py - d}};
        for (int a = 0; a < 2; a++) {
          int x = at[a][0], yy = at[a][1];
          if (x < 0 || yy < 0 || x >= o->width || yy >= o->height) continue;
          memcpy(rgba + ((size_t)yy * (size_t)o->width + (size_t)x) * 4,
                 w == 0 ? kCross : kEdge, 3);
        }
      }
    }
  }
  if (o->markDry) {
    printf("dry: %d of %d swamp squares within 14 of the tank, not mined, "
           "show no water a bubble can come up from\n", drys, swamps);
  }
  for (int k = 0; k < spots; k++) {
    int px = 0, py = 0;
    float y = scene3dGroundHeightAt(gHeights, spot[k][0], spot[k][1]);
    projectToPixel(viewProj, v3(spot[k][0], y, spot[k][1]), o->width,
                   o->height, &px, &py);
    for (int dy = -6; dy <= 6; dy++) {
      for (int dx = -6; dx <= 6; dx++) {
        float r = sqrtf((float)(dx * dx + dy * dy));
        int x = px + dx, yy = py + dy;
        const uint8_t *c;
        if (x < 0 || yy < 0 || x >= o->width || yy >= o->height) continue;
        if (r >= 3.5f && r < 4.6f) c = kRing;
        else if ((r >= 2.6f && r < 3.5f) || (r >= 4.6f && r < 5.5f)) c = kEdge;
        else continue;
        memcpy(rgba + ((size_t)yy * (size_t)o->width + (size_t)x) * 4, c, 3);
      }
    }
  }
  printf("marks: %d bubble places over %d clocks (%d bubbles and rings "
         "drawn in all); the tank's build took %.3f ms on average, %.3f ms "
         "at most\n",
         spots, o->markBubbles, seen,
         (double)spent / 1.0e6 / (double)(o->markBubbles > 0 ? o->markBubbles : 1),
         (double)worst / 1.0e6);
}

/* The --swamp play: the player's tank sets off on the grass east of the
 * swamp by the big forest, drives west across it and on into the trees.
 * self is the tank. */
static void swampLists(float t, screenTanks *tanks, float self[3]) {
  const float from = 40.5f, z = 47.5f, speed = 1.2f, setOff = 0.2f;
  float k = floorf(t / DRIVE_TICK) * DRIVE_TICK;
  float x = from - speed * (k - setOff);

  if (x > from) x = from;
  memset(tanks, 0, sizeof *tanks);
  self[0] = x;
  self[1] = z;
  self[2] = 4.712389f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, x - 0.5f, z - 0.5f);
  tanks->pos[0].angle = 192;
  tanks->pos[0].frame = TANK_SELF_12;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
}

/* The --fell play: the player's tank stands on the grass by the big
 * forest's north east corner facing west, and fires west at 0.9 s and west
 * south west at 2.1 s; each shell bursts in the trees and the square it
 * bursts on loses them, as a shell clears forest in the game. self is the
 * tank. Returns true when the map changed at this step. */
#define FELL_TANK_X 38.5f
#define FELL_TANK_Z 44.6f
static bool fellLists(float t, float step, ShotMap *map, screenTanks *tanks,
                      struct screenBulletsObj shot[6], screenBullets *bullets,
                      float self[3]) {
  const float shotAt[2] = { 0.9f, 2.1f };
  const int dir[2] = { 12, 11 };
  bool changed = false;
  int b = 0;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = FELL_TANK_X;
  self[1] = FELL_TANK_Z;
  self[2] = 4.712389f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, FELL_TANK_X - 0.5f, FELL_TANK_Z - 0.5f);
  tanks->pos[0].angle = 192;
  tanks->pos[0].frame = TANK_SELF_12;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (t < step * 0.5f) {
    /* The forest whole again at the start. */
    map->terrain[34][44] = FOREST;
    map->terrain[34][46] = FOREST;
    changed = true;
  }
  for (int i = 0; i < 2; i++) {
    float burst = shotAt[i] + 0.5f;
    playShot(t, shotAt[i], FELL_TANK_X, FELL_TANK_Z, dir[i], shot, &b);
    if (t >= burst && t - step < burst) {
      float fx = sinf((float)dir[i] * 6.2831853f / 16.0f);
      float fz = -cosf((float)dir[i] * 6.2831853f / 16.0f);
      int mx = (int)floorf(FELL_TANK_X + fx * 4.05f);
      int my = (int)floorf(FELL_TANK_Z + fz * 4.05f);
      map->terrain[mx][my] = GRASS;
      changed = true;
    }
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
  return changed;
}

/* The --hits play: the player's tank stands still facing north while a
 * shell lands every HITS_EVERY seconds on a square within HITS_REACH of a
 * point HITS_AHEAD squares in front of it, picked the same way every run,
 * and changes it in the step it lands: a building becomes a half building, a
 * half building rubble and rubble river once the hits each can take are used
 * up (shotHit), a forest is felled to grass, and grass, swamp or a road is
 * cratered. A square of ground a shell leaves as it is is passed over for the
 * next one picked. Every other shell is aimed, in turn, at land beside water,
 * at a wall (a line of buildings one square thick, which it breaches), at a
 * forest's edge and at any building, where the region has one. Each shell
 * bursts where it lands. The region covers parts of several chunks, so the
 * ground changes in a different chunk from one moment to the next. self is
 * the tank; (x, z) is where it stands. Returns true when the map changed at
 * this step. */
#define HITS_EVERY 0.06f
#define HITS_REACH 11
#define HITS_AHEAD 6
#define HITS_TRIES 12
#define HITS_SHOWN 8
#define HITS_AIMS  4

/* 255 for terrain a shell leaves as it is. For a forest, grass, swamp or a
 * road, what the shell leaves; for a building, a half building or rubble only
 * that a shell can change it, as shotHit counts their hits. */
static uint8_t hitsChange(uint8_t terrain) {
  switch (terrain) {
    case BUILDING: return HALFBUILDING;
    case HALFBUILDING: return RUBBLE;
    case FOREST: return GRASS;
    case GRASS:
    case SWAMP:
    case ROAD:
    case RUBBLE: return CRATER;
    default: return 255;
  }
}

/* The hits a wall, a half building or rubble has left in it, by square, as
 * building.c and rubble.c count them: a wall hit becomes a half building
 * with SHOT_BUILDING_LIFE hits left, a half building hit with none counted
 * has one fewer, and rubble hit with none counted starts at
 * SHOT_RUBBLE_LIFE; the hit that takes the last makes a half building
 * rubble and rubble river. The game's rules' building_life and rubble_life,
 * classic (BUILDING_LIFE, RUBBLE_LIFE). 0 for none counted. */
#define SHOT_BUILDING_LIFE 4
#define SHOT_RUBBLE_LIFE   4
static uint8_t gHitLife[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];

/* What a shell landing on square (x, y) of terrain leaves there, counted as
 * the game counts it, or 255 for ground a shell leaves as it is. */
static uint8_t shotHit(int x, int y, uint8_t terrain) {
  uint8_t *life = &gHitLife[x][y];
  switch (terrain) {
    case BUILDING:
      *life = SHOT_BUILDING_LIFE;
      return HALFBUILDING;
    case HALFBUILDING:
      *life = *life == 0 ? (uint8_t)(SHOT_BUILDING_LIFE - 1)
                         : (uint8_t)(*life - 1);
      return *life == 0 ? RUBBLE : HALFBUILDING;
    case RUBBLE:
      if (*life == 0) {
        *life = SHOT_RUBBLE_LIFE;
        return RUBBLE;
      }
      *life = (uint8_t)(*life - 1);
      return *life == 0 ? RIVER : RUBBLE;
    default:
      return hitsChange(terrain);
  }
}

static bool hitsIn(int x, int y) {
  return x >= 0 && y >= 0 && x < MAP_ARRAY_SIZE && y < MAP_ARRAY_SIZE;
}

static bool hitsWaterAt(const ShotMap *map, int x, int y) {
  if (!hitsIn(x, y)) return false;
  uint8_t t = map->terrain[x][y];
  return t == RIVER || t == DEEP_SEA || t == BOAT;
}

/* A building or what shooting one leaves, as the miniature look's walls
 * count. */
static bool hitsBuiltAt(const ShotMap *map, int x, int y) {
  if (!hitsIn(x, y)) return false;
  uint8_t t = map->terrain[x][y];
  return t == BUILDING || t == HALFBUILDING || t == RUBBLE;
}

/* Whether square (x, y) is ground of aim `aim`: 0 land beside water, 1 a
 * building or half building in a line of five or more that is one square
 * thick, 2 forest beside ground that is not forest, 3 any building. */
static bool hitsAimed(const ShotMap *map, int aim, int x, int y) {
  static const int kNext[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
  uint8_t t = map->terrain[x][y];
  bool water = false, open = false;
  for (int i = 0; i < 4; i++) {
    int nx = x + kNext[i][0], ny = y + kNext[i][1];
    water = water || hitsWaterAt(map, nx, ny);
    open = open || (hitsIn(nx, ny) && map->terrain[nx][ny] != FOREST);
  }
  switch (aim) {
    case 0:
      return !hitsWaterAt(map, x, y) && water;
    case 1:
      if (t != BUILDING && t != HALFBUILDING) return false;
      for (int way = 0; way < 2; way++) {
        int dx = way == 0 ? 1 : 0, dy = 1 - dx, run = 1;
        for (int k = 1; k < 5 && hitsBuiltAt(map, x - k * dx, y - k * dy); k++) {
          run++;
        }
        for (int k = 1; k < 5 && hitsBuiltAt(map, x + k * dx, y + k * dy); k++) {
          run++;
        }
        if (run >= 5 && !hitsBuiltAt(map, x + dy, y + dx) &&
            !hitsBuiltAt(map, x - dy, y - dx)) {
          return true;
        }
      }
      return false;
    case 2:
      return t == FOREST && open;
    default:
      return t == BUILDING;
  }
}

/* The square hit n lands on, and whether it changes anything. */
static bool hitsSquare(const ShotMap *map, int n, float x, float z, int *mx,
                       int *my) {
  int cx = (int)floorf(x), cy = (int)floorf(z) - HITS_AHEAD;
  if (n % 2 == 1) {
    /* Aimed: one of the squares of its aim in the region, picked by n. */
    int aim = (n / 2) % HITS_AIMS, count = 0;
    for (int pass = 0; pass < 2; pass++) {
      uint32_t pick = count > 0 ? ((uint32_t)n * 2246822519u >> 7) %
                                      (uint32_t)count
                                : 0u;
      int seen = 0;
      for (int sx = cx - HITS_REACH; sx <= cx + HITS_REACH; sx++) {
        for (int sy = cy - HITS_REACH; sy <= cy + HITS_REACH; sy++) {
          if (!hitsIn(sx, sy) || map->item[sx][sy] != 0 ||
              hitsChange(map->terrain[sx][sy]) == 255 ||
              !hitsAimed(map, aim, sx, sy)) {
            continue;
          }
          if (pass == 1 && (uint32_t)seen == pick) {
            *mx = sx;
            *my = sy;
            return true;
          }
          seen++;
        }
      }
      count = seen;
      if (count == 0) break;
    }
  }
  for (int tryNo = 0; tryNo < HITS_TRIES; tryNo++) {
    uint32_t h = (uint32_t)n * 2654435761u ^ (uint32_t)tryNo * 40503u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    int sx = cx - HITS_REACH + (int)(h % (2 * HITS_REACH + 1));
    int sy = cy - HITS_REACH + (int)((h >> 8) % (2 * HITS_REACH + 1));
    if (sx < 0 || sy < 0 || sx >= MAP_ARRAY_SIZE || sy >= MAP_ARRAY_SIZE ||
        map->item[sx][sy] != 0 || hitsChange(map->terrain[sx][sy]) == 255) {
      continue;
    }
    *mx = sx;
    *my = sy;
    return true;
  }
  return false;
}

static bool hitsLists(float t, float step, float x, float z, ShotMap *map,
                      screenTanks *tanks,
                      struct screenBulletsObj shot[HITS_SHOWN],
                      screenBullets *bullets, float self[3]) {
  static int landed[1024][2];
  bool changed = false;
  int b = 0;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, HITS_SHOWN * sizeof shot[0]);
  *bullets = NULL;
  self[0] = x;
  self[1] = z;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_0;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  for (int n = 1; n < 1024 && (float)n * HITS_EVERY <= t; n++) {
    float at = (float)n * HITS_EVERY;
    if (at > t - step) {
      /* Lands in this step: the square changes now. */
      int mx = -1, my = -1;
      if (hitsSquare(map, n, x, z, &mx, &my)) {
        uint8_t was = map->terrain[mx][my];
        uint8_t now = shotHit(mx, my, was);
        printf("hits: %d lands on %d,%d, terrain %d to %d\n", n, mx, my, was,
               now);
        if (now != was) {
          map->terrain[mx][my] = now;
          changed = true;
        }
      }
      landed[n][0] = mx;
      landed[n][1] = my;
    }
    BYTE frame = playBangFrame(t - at);
    if (frame != 0 && landed[n][0] >= 0 && b < HITS_SHOWN) {
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                (float)landed[n][0], (float)landed[n][1]);
      shot[b].frame = frame;
      b++;
    }
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
  return changed;
}

/* The square the builder of --build works on, and where he sets out from:
 * north of the player's tank, which stands still facing it. */
#define BUILD_SQUARE_X   41
#define BUILD_SQUARE_Y   38
#define BUILD_FROM_Z     39.9f
#define BUILD_WALK       1.2f  /* squares a second, as a builder on grass */
#define BUILD_STAND      0.4f  /* seconds he stands on the square: 20 game
                                  ticks (lgm_build_ticks) */

/* --build land: the player's builder comes in under his parachute from the
 * north west at the game's speed (lgm_helicopter_speed, 3 world units a
 * tick), lands LAND_AT seconds in on the grass north west of the tank, and
 * walks back to it. The list gives a builder on the helicopter frame half a
 * square up and left of where he is, as the game does. */
#define LAND_X     40.3f
#define LAND_Z     39.6f
#define LAND_AT    1.2f
#define LAND_SPEED (3.0f * 50.0f / 256.0f) /* squares a second */
/* --build fly: the same, but a flight of FLY_AT seconds on a slant, FLY_GO
 * (x, z) the way he flies, with him listed as the game lists him: where he
 * was at the last game tick, rounded down to a game pixel. */
#define FLY_AT     4.0f
static const float FLY_GO[2] = {0.906f, 0.423f}; /* 25 degrees south of
                                                     east */
static void landLists(float t, bool fly, screenTanks *tanks,
                      struct screenLgmObj lgm[2], float self[3]) {
  const float walkTo[2] = {41.5f, 41.2f};
  const float go = 0.7071f;
  const float landAt = fly ? FLY_AT : LAND_AT;
  memset(tanks, 0, sizeof *tanks);
  memset(lgm, 0, 2 * sizeof lgm[0]);
  self[0] = walkTo[0];
  self[1] = walkTo[1];
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_2;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (fly && t < landAt) {
    float tick = floorf(t * 50.0f) / 50.0f;
    float back = (landAt - tick) * LAND_SPEED;
    float x = (LAND_X - back * FLY_GO[0] - 0.5f) * 16.0f;
    float z = (LAND_Z - back * FLY_GO[1] - 0.5f) * 16.0f;
    playPlace(&lgm[0].mx, &lgm[0].my, &lgm[0].wx, &lgm[0].wy,
              floorf(x) / 16.0f, floorf(z) / 16.0f);
    lgm[0].frame = LGM3;
    return;
  }
  if (t < landAt) {
    float back = (landAt - t) * LAND_SPEED * go;
    playPlace(&lgm[0].mx, &lgm[0].my, &lgm[0].wx, &lgm[0].wy,
              LAND_X - back - 0.5f, LAND_Z - back - 0.5f);
    lgm[0].frame = LGM3;
    return;
  }
  {
    /* Then on foot, after a moment's stand, back to the tank. */
    float dx = walkTo[0] - LAND_X, dz = walkTo[1] - LAND_Z;
    float d = sqrtf(dx * dx + dz * dz);
    float walked = t < landAt + 0.3f ? 0.0f
                                     : (t - landAt - 0.3f) * BUILD_WALK;
    if (walked >= d - 0.2f) return; /* in the tank: off the list */
    playPlace(&lgm[0].mx, &lgm[0].my, &lgm[0].wx, &lgm[0].wy,
              LAND_X + dx / d * walked - 1.0f / 32.0f,
              LAND_Z + dz / d * walked - 1.0f / 32.0f);
    lgm[0].frame = (BYTE)(walked > 0.0f ? (int)(t * 50.0f) % 3 : 0);
  }
}

/* The lists as they stand `t` seconds into a builder's errand, and the map
 * changed to match: he walks north from in front of the tank to the square,
 * the square becomes what --build names the moment he reaches its middle, as
 * it does in the game, he stands there BUILD_STAND seconds and then walks
 * back. With "past" the square is a wall all along and he walks onto it and
 * back. Returns true when the map changed at this step. */
static bool buildLists(float t, float step, const char *what, ShotMap *map,
                       screenTanks *tanks, struct screenLgmObj lgm[2],
                       float self[3]) {
  if (strcmp(what, "land") == 0 || strcmp(what, "fly") == 0) {
    landLists(t, strcmp(what, "fly") == 0, tanks, lgm, self);
    return false;
  }
  const float there = (float)BUILD_SQUARE_Y + 0.5f;
  const float arrive = (BUILD_FROM_Z - there) / BUILD_WALK;
  const float leave = arrive + BUILD_STAND;
  uint8_t *terrain = &map->terrain[BUILD_SQUARE_X][BUILD_SQUARE_Y];
  uint8_t *item = &map->item[BUILD_SQUARE_X][BUILD_SQUARE_Y];
  bool changed = false;
  float z;

  memset(tanks, 0, sizeof *tanks);
  memset(lgm, 0, 2 * sizeof lgm[0]);
  self[0] = 41.5f;
  self[1] = 41.2f;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_2;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;

  z = t < arrive ? BUILD_FROM_Z - BUILD_WALK * t
      : t < leave ? there
                  : there + BUILD_WALK * (t - leave);
  if (z < BUILD_FROM_Z + 0.3f) {
    /* The list gives a builder by the game pixel he stands on. */
    playPlace(&lgm[0].mx, &lgm[0].my, &lgm[0].wx, &lgm[0].wy, 41.5f - 1.0f / 32.0f,
              z - 1.0f / 32.0f);
    lgm[0].frame = (BYTE)((int)(t * 50.0f) % 3);
    lgm[0].own = TRUE; /* the player's own: outlined yellow */
  } else {
    /* Back in the tank: off the list. */
    lgm[0].mx = 0;
    lgm[0].my = 0;
  }

  if (t < step * 0.5f) {
    /* What stands there before he comes. */
    *terrain = GRASS;
    *item = 0;
    if (strcmp(what, "half") == 0) *terrain = HALFBUILDING;
    if (strcmp(what, "trees") == 0) *terrain = FOREST;
    if (strcmp(what, "past") == 0) *terrain = BUILDING;
    if (strcmp(what, "repair") == 0) *item = PILL_GOOD_15 + 9; /* armour 6 */
    map->mine[BUILD_SQUARE_X][BUILD_SQUARE_Y] = 0;
    changed = true;
  }
  if (t >= arrive && t - step < arrive && strcmp(what, "past") != 0) {
    if (strcmp(what, "wall") == 0 || strcmp(what, "half") == 0) {
      *terrain = BUILDING;
    } else if (strcmp(what, "pill") == 0) {
      *item = PILL_GOOD_15;
    } else if (strcmp(what, "repair") == 0) {
      *item = PILL_GOOD_15 + 4; /* armour 11 */
    } else if (strcmp(what, "road") == 0) {
      *terrain = ROAD;
    } else if (strcmp(what, "mine") == 0) {
      /* The ground stays as it was; the map memory shows the mine. */
      map->mine[BUILD_SQUARE_X][BUILD_SQUARE_Y] = 1;
    } else {
      *terrain = GRASS;
    }
    changed = true;
  }
  return changed;
}

/* The --capture play: the player's tank stands south of the neutral base on
 * the sample map, made the enemy's, and takes it CAPTURE_AT seconds in.
 * The --base-dies play (`dies`): the base is the player's own all through,
 * and is dead from BASE_DIES_AT to BASE_LIVES_AT seconds in (captureDead).
 * Returns true when the map changed at this step. */
#define CAPTURE_SQUARE_X 44
#define CAPTURE_SQUARE_Y 41
#define CAPTURE_AT       0.5f
#define BASE_DIES_AT     0.5f
#define BASE_LIVES_AT    2.5f
static bool captureDead(float t) {
  return t >= BASE_DIES_AT && t < BASE_LIVES_AT;
}

static bool captureLists(float t, float step, ShotMap *map,
                         screenTanks *tanks, float self[3], bool dies) {
  uint8_t *item = &map->item[CAPTURE_SQUARE_X][CAPTURE_SQUARE_Y];
  uint8_t want = dies || t >= CAPTURE_AT ? BASE_GOOD : BASE_EVIL;
  memset(tanks, 0, sizeof *tanks);
  self[0] = (float)CAPTURE_SQUARE_X + 0.5f;
  self[1] = (float)CAPTURE_SQUARE_Y + 3.0f;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_0;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  (void)step;
  if (*item == want) return false;
  *item = want;
  return true;
}

/* The --pill-fire play: the player's tank stands north of the enemy
 * pillbox at (PILL_FIRE_X, PILL_FIRE_Y) facing east, and the pillbox fires
 * north at it at each of kPillFireAt. A shell is listed as the game lists a
 * pillbox's, a game tick at a time: first 0.75 of a square out from the
 * pillbox's middle and a step of 0.125 on each tick, and gone with an
 * explosion where it is once it reaches the tank's side, the tank's armour
 * going down a shell's worth in the same step. `damage` is what the host
 * says of each tank's: the player's own from a little hurt at the start,
 * the rest unknown. self is the tank. */
#define PILL_FIRE_X     37
#define PILL_FIRE_Y     45
#define PILL_FIRE_TANK  41.9f /* the tank's middle, south to north */
#define PILL_FIRE_SHOTS 3
static const float kPillFireAt[PILL_FIRE_SHOTS] = { 0.30f, 1.10f, 1.90f };
static void pillFireLists(float t, screenTanks *tanks,
                          struct screenBulletsObj shot[6],
                          screenBullets *bullets, float self[3],
                          float damage[MAX_TANKS]) {
  const float tick = DRIVE_TICK, step = 0.125f;
  const float from = (float)PILL_FIRE_Y + 0.5f - 0.75f;
  /* Where a shell going north meets the tank's right side. */
  const float side = PILL_FIRE_TANK + SCENE3D_TANK_WIDTH * 0.5f;
  int b = 0, hits = 0;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = (float)PILL_FIRE_X + 0.5f;
  self[1] = PILL_FIRE_TANK;
  self[2] = 1.5707963f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 64;
  tanks->pos[0].frame = TANK_SELF_4;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  for (int i = 0; i < PILL_FIRE_SHOTS; i++) {
    int ticks = (int)floorf((t - kPillFireAt[i]) / tick);
    int flying = (int)ceilf((from - side) / step);
    float z = from - step * (float)ticks;
    if (t < kPillFireAt[i]) continue;
    if (ticks < flying) {
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                self[0], z);
      shot[b].frame = SHELL_DIR0;
      shot[b].angle = 0;
      b++;
      continue;
    }
    hits++;
    {
      /* Listed by the game pixel half a square before where it ended. */
      float ended = from - step * (float)flying;
      BYTE frame = playBangFrame(t - kPillFireAt[i] - (float)flying * tick);
      if (frame == 0) continue;
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                floorf((self[0] - 0.5f) * 16.0f) / 16.0f,
                floorf((ended - 0.5f) * 16.0f) / 16.0f);
      shot[b].frame = frame;
      b++;
    }
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
  for (int i = 0; i < MAX_TANKS; i++) damage[i] = SCENE3D_DAMAGE_UNKNOWN;
  damage[0] = 0.10f + 0.075f * (float)hits;
}

/* The --pill-knock play: the player's tank stands north of the enemy
 * pillbox at (PILL_FIRE_X, PILL_FIRE_Y) facing south and fires at it at each
 * of kPillKnockAt, a shell going south at the game's 0.125 of a square a
 * tick and bursting on the pillbox's north side, which takes
 * PILL_KNOCK_ARMOUR off the pillbox's armour in the map at each hit (a
 * number for the play, not the game's). Returns true when the map changed
 * at this step. */
#define PILL_KNOCK_TANK   42.6f
#define PILL_KNOCK_ARMOUR 3
/* Late enough that the 3D view has had the pillbox in sight for a while. */
static const float kPillKnockAt[PILL_FIRE_SHOTS] = { 1.00f, 1.80f, 2.60f };
static bool pillKnockLists(float t, float step, ShotMap *map,
                           screenTanks *tanks,
                           struct screenBulletsObj shot[6],
                           screenBullets *bullets, float self[3]) {
  const float tick = DRIVE_TICK, speed = 0.125f;
  const float from = PILL_KNOCK_TANK + 0.55f;
  const float face = (float)PILL_FIRE_Y + 0.12f;
  int b = 0, hits = 0, armour;
  bool changed = false;
  memset(tanks, 0, sizeof *tanks);
  memset(shot, 0, 6 * sizeof shot[0]);
  *bullets = NULL;
  self[0] = (float)PILL_FIRE_X + 0.5f;
  self[1] = PILL_KNOCK_TANK;
  self[2] = 3.14159265f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 128;
  tanks->pos[0].frame = TANK_SELF_8;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  for (int i = 0; i < PILL_FIRE_SHOTS; i++) {
    int ticks = (int)floorf((t - kPillKnockAt[i]) / tick);
    int flying = (int)ceilf((face - from) / speed);
    if (t < kPillKnockAt[i]) continue;
    if (ticks < flying) {
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy, self[0],
                from + speed * (float)ticks);
      shot[b].frame = SHELL_DIR8;
      shot[b].angle = 128;
      b++;
      continue;
    }
    hits++;
    {
      BYTE frame = playBangFrame(t - kPillKnockAt[i] - (float)flying * tick);
      if (frame == 0) continue;
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                floorf((self[0] - 0.5f) * 16.0f) / 16.0f,
                floorf((face - 0.5f) * 16.0f) / 16.0f);
      shot[b].frame = frame;
      b++;
    }
  }
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  if (b > 0) *bullets = &shot[0];
  armour = 15 - PILL_KNOCK_ARMOUR * hits;
  {
    uint8_t want = armour >= 15 ? PILL_EVIL_15 : (uint8_t)(PILL_EVIL_0 - armour);
    if (map->item[PILL_FIRE_X][PILL_FIRE_Y] != want) {
      map->item[PILL_FIRE_X][PILL_FIRE_Y] = want;
      changed = true;
    }
  }
  (void)step;
  return changed;
}

/* The --pickup play: the player's tank drives north at 1.4 squares a second
 * over the dead pillbox at (PICKUP_X, PICKUP_Y), an enemy's or with own the
 * player's, and picks it up as its middle comes within the game's built-in
 * reach (tank_pill_pickup_inset, 16 world units) of the square: the pillbox
 * goes from the map. With host, the square has that colour while the
 * pillbox stands on it, as a host that colours its pillboxes gives it, and
 * none once it has gone. Returns true when the map changed at this step. */
#define PICKUP_X    43
#define PICKUP_Y    45
#define PICKUP_FROM 48.3f
static bool pickupLists(float t, ShotMap *map, screenTanks *tanks,
                        float self[3], bool own, const uint8_t *host) {
  float z = PICKUP_FROM - 1.4f * t;
  bool taken = z <= (float)PICKUP_Y + 1.0f + 16.0f / 256.0f;
  uint8_t want = taken ? 0 : own ? PILL_GOOD_0 : PILL_EVIL_0;
  if (host != NULL) {
    Scene3dGroundItemColour item;
    item.mx = PICKUP_X;
    item.my = PICKUP_Y;
    memcpy(item.rgba, host, 4);
    scene3dGroundSetItemColours(&item, taken ? 0 : 1);
  }
  memset(tanks, 0, sizeof *tanks);
  self[0] = (float)PICKUP_X + 0.5f;
  self[1] = z;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_0;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (map->item[PICKUP_X][PICKUP_Y] == want) return false;
  map->item[PICKUP_X][PICKUP_Y] = want;
  return true;
}

/* The --grow play: the player's tank stands on the road facing north, and
 * the grass at (GROW_X, GROW_Y) ahead of it becomes forest GROW_AT seconds
 * in, as a tree grows in the game. Returns true when the map changed at
 * this step. */
#define GROW_X  40
#define GROW_Y  39
#define GROW_AT 1.2f
static bool growLists(float t, float step, ShotMap *map, screenTanks *tanks,
                      float self[3]) {
  memset(tanks, 0, sizeof *tanks);
  self[0] = 41.5f;
  self[1] = 41.2f;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_0;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (t < step * 0.5f) {
    map->terrain[GROW_X][GROW_Y] = GRASS;
    map->item[GROW_X][GROW_Y] = 0;
    map->mine[GROW_X][GROW_Y] = 0;
    return true;
  }
  if (t >= GROW_AT && map->terrain[GROW_X][GROW_Y] != FOREST) {
    map->terrain[GROW_X][GROW_Y] = FOREST;
    return true;
  }
  return false;
}

/* --flood: the player's tank stands on the grass south of a river laid
 * across the sample map, looking north at it, and each square --flood
 * lists is a crater until its second comes and then river, or the terrain
 * listed with it. The river runs west to east two squares wide along rows
 * FLOOD_RIVER_Y - 1 and FLOOD_RIVER_Y, with an arm running south from its
 * east end down column FLOOD_ARM_X, so that a crater in the corner between
 * the two has water on two sides. */
#define FLOOD_RIVER_Y  27
#define FLOOD_RIVER_X0 14
#define FLOOD_RIVER_X1 29
#define FLOOD_ARM_X    28
#define FLOOD_ARM_Y1   31

static bool floodLists(float t, float step, const Options *o, ShotMap *map,
                       screenTanks *tanks, float self[3]) {
  bool changed = false;
  memset(tanks, 0, sizeof *tanks);
  self[0] = o->floodTankX;
  self[1] = o->floodTankY;
  self[2] = 0.0f;
  playPlace(&tanks->pos[0].mx, &tanks->pos[0].my, &tanks->pos[0].wx,
            &tanks->pos[0].wy, self[0] - 0.5f, self[1] - 0.5f);
  tanks->pos[0].angle = 0;
  tanks->pos[0].frame = TANK_SELF_0;
  tanks->pos[0].playerNum = 0;
  tanks->numTanksScreen = 1;
  if (t < step * 0.5f) {
    shotFill(map, FLOOD_RIVER_X0, FLOOD_RIVER_Y - 1, FLOOD_RIVER_X1,
             FLOOD_RIVER_Y, RIVER);
    shotFill(map, FLOOD_ARM_X, FLOOD_RIVER_Y + 1, FLOOD_ARM_X, FLOOD_ARM_Y1,
             RIVER);
    for (int i = 0; i < o->floodSetCount; i++) {
      map->terrain[o->floodSetX[i]][o->floodSetY[i]] =
          (uint8_t)o->floodSetTerrain[i];
    }
    for (int i = 0; i < o->floodCount; i++) {
      map->terrain[o->floodX[i]][o->floodY[i]] =
          o->floodAt[i] < 0.0f ? (uint8_t)o->floodTo[i] : CRATER;
      map->item[o->floodX[i]][o->floodY[i]] = 0;
      map->mine[o->floodX[i]][o->floodY[i]] = 0;
    }
    return true;
  }
  if (o->floodChurn && t >= 0.4f) {
    /* Four squares round the craters change each frame between grass, a
       crater, rubble and forest, a mine laid or gone with them, as shells
       and mines going off round them would change them, so that the chunks
       the craters fill in are built again and again while they fill. */
    unsigned frame = (unsigned)(t / step + 0.5f);
    for (int n = 0; n < 4 && o->floodCount > 0; n++) {
      unsigned h = (frame * 4u + (unsigned)n) * 2654435761u;
      int i = (int)((h >> 8) % (unsigned)o->floodCount);
      int x = o->floodX[i] + (int)((h >> 16) % 5u) - 2;
      int y = o->floodY[i] + (int)((h >> 20) % 5u) - 2;
      static const uint8_t kinds[4] = { GRASS, CRATER, RUBBLE, FOREST };
      bool listed = false;
      if (x < 0 || y < 0 || x >= MAP_ARRAY_SIZE || y >= MAP_ARRAY_SIZE) {
        continue;
      }
      for (int k = 0; k < o->floodCount; k++) {
        listed = listed || (o->floodX[k] == x && o->floodY[k] == y);
      }
      if (listed || map->terrain[x][y] == RIVER ||
          map->terrain[x][y] == DEEP_SEA || map->terrain[x][y] == BOAT) {
        continue;
      }
      map->terrain[x][y] = kinds[(h >> 24) & 3u];
      map->mine[x][y] = (uint8_t)((h >> 27) & 1u);
      changed = true;
    }
  }
  for (int i = 0; i < o->floodCount; i++) {
    if (o->floodAt[i] >= 0.0f && t >= o->floodAt[i] &&
        map->terrain[o->floodX[i]][o->floodY[i]] == CRATER) {
      map->terrain[o->floodX[i]][o->floodY[i]] = (uint8_t)o->floodTo[i];
      changed = true;
    }
  }
  return changed;
}

/* What a play draws: its lists, the point the camera follows and which way,
 * whether the camera is on the player's fireball, and --pill-fire's armour. */
typedef struct PlayLists {
  struct screenLgmObj     lgm[2];
  struct screenBulletsObj shot[6];
  struct screenBulletsObj fireShot[FIRE_SHOTS];
  struct screenBulletsObj fight[FIGHT_GUNS];
  struct screenBulletsObj hits[HITS_SHOWN];
  screenTanks             tanks;
  screenLgm               lgms;
  screenBullets           bullets;
  float                   self[3];
  bool                    fireFollowed;
  float                   pillDamage[MAX_TANKS];
} PlayLists;

/* The play the options name, t seconds in, into p, with the map changed to
 * match. True where the map changed at this step. */
static bool playListsAt(PlayLists *p, const Options *o, float t,
                        ShotMap *map) {
  bool changed = false;
  p->lgms = &p->lgm[0];
  p->bullets = NULL;
  if (o->playFireball) {
    fireballLists(t, o->fireballTip, o->fireballSea, &p->tanks, p->fireShot,
                  &p->bullets, p->self, &p->fireFollowed);
    p->lgms = NULL;
  } else if (o->playDrive) {
    driveLists(t, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playWade) {
    wadeLists(t, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->splash != NULL) {
    splashLists(t, splashCase(o->splash), &p->tanks, p->shot, &p->bullets,
                p->self);
    p->lgms = NULL;
  } else if (o->alive != NULL) {
    changed = aliveLists(t, o->playStep, aliveCase(o->alive), map, &p->tanks,
                         p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playBirds) {
    birdsLists(t, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playSail) {
    sailLists(t, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playForest) {
    forestLists(t, o->forestAlone, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playFight) {
    fightLists(t, &p->tanks, p->fight, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playThicket) {
    thicketLists(t, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playCurves) {
    curvesLists(t, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playTracks) {
    tracksLists(t, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playSwamp) {
    swampLists(t, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playFell) {
    changed = fellLists(t, o->playStep, map, &p->tanks, p->shot, &p->bullets,
                        p->self);
    p->lgms = NULL;
  } else if (o->life != LIFE_NONE) {
    lifeLists(t, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playHits) {
    changed = hitsLists(t, o->playStep, (float)map->focusX + 0.5f,
                        (float)map->focusY + 0.5f, map, &p->tanks, p->hits,
                        &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playAim) {
    aimLists(t, o->heading, o->aimBoat ? o->aimAt : NULL,
             o->aimLand ? o->aimAt : NULL, o->aimTurn, o->aimTurnRate,
             &p->tanks, p->shot,
             &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playSmokeRun) {
    smokeRunLists(t, o->holdFire, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->lean != NULL) {
    leanLists(t, o->lean, &p->tanks, p->shot, &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->settle != NULL) {
    settleLists(t, o->settle, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playPillFire) {
    pillFireLists(t, &p->tanks, p->shot, &p->bullets, p->self, p->pillDamage);
    p->lgms = NULL;
  } else if (o->floodCount > 0) {
    changed = floodLists(t, o->playStep, o, map, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playGrow) {
    changed = growLists(t, o->playStep, map, &p->tanks, p->self);
    p->lgms = NULL;
  } else if (o->playPickup) {
    changed = pickupLists(t, map, &p->tanks, p->self, o->pickupOwn,
                          o->pickupHostGiven ? o->pickupHost : NULL);
    p->lgms = NULL;
  } else if (o->playPillKnock) {
    changed = pillKnockLists(t, o->playStep, map, &p->tanks, p->shot,
                             &p->bullets, p->self);
    p->lgms = NULL;
  } else if (o->playCapture || o->playBaseDies) {
    captureLists(t, o->playStep, map, &p->tanks, p->self, o->playBaseDies);
    /* The map memory filled again every frame: the flags may hold the
       base in the colour it had. */
    changed = true;
    p->lgms = NULL;
  } else if (o->build != NULL) {
    changed = buildLists(t, o->playStep, o->build, map, &p->tanks, p->lgm,
                         p->self);
  } else {
    changed = playLists(t, o->playStep, o->playDie, o->playSink, map,
                        &p->tanks, p->lgm, p->shot, &p->bullets, p->self);
  }
  if (o->build != NULL && p->lgm[0].mx == 0) p->lgms = NULL;
  /* --enemy and --ally: one more tank each, standing still. */
  for (int k = 0; k < 2; k++) {
    bool given = k == 0 ? o->enemyGiven : o->allyGiven;
    int n = p->tanks.numTanksScreen;
    if (!given || n >= (int)SDL_arraysize(p->tanks.pos)) continue;
    int angle = (k == 0 ? o->enemyAngle : o->allyAngle) & 255;
    playPlace(&p->tanks.pos[n].mx, &p->tanks.pos[n].my, &p->tanks.pos[n].wx,
              &p->tanks.pos[n].wy, (k == 0 ? o->enemyX : o->allyX) - 0.5f,
              (k == 0 ? o->enemyZ : o->allyZ) - 0.5f);
    p->tanks.pos[n].angle = (BYTE)angle;
    p->tanks.pos[n].frame =
        (BYTE)((k == 0 ? TANK_EVIL_0 : TANK_GOOD_0) + ((angle + 8) / 16) % 16);
    p->tanks.pos[n].playerNum = (BYTE)(8 + k);
    p->tanks.numTanksScreen = n + 1;
  }
  return changed;
}

/* ---- the hero scene ---- */

/* A headland in the south west with the player's tank on its cliff top,
 * firing north east over open sea at an island with a small town on it, a
 * forest, a pillbox and a base, where a tank is blowing up. Built for
 * pictures of the whole look at once. Everything happens in HERO_STEPS
 * steps of HERO_STEP seconds, so the dust, wake, track prints, smoke and
 * wrecks the entity builder works out are all in the air at the end. */
#define HERO_STEP   0.05f
#define HERO_STEPS  160
#define HERO_END    ((float)HERO_STEPS * HERO_STEP)
/* Where the player's tank ends up and which way it faces: north east, a
 * sixteenth-turn direction so its shell's frame points the same way. */
#define HERO_TANK_X 30.5f
#define HERO_TANK_Z 57.5f
#define HERO_DIR    2
/* How fast it drives up to its place and when it stops there. */
#define HERO_SPEED  1.3f
#define HERO_ARRIVE (HERO_END - 0.05f)
/* How far the island is moved from the squares its parts are given in
 * below. */
#define HERO_ISLE_X (-8)
#define HERO_ISLE_Z 2

/* shotFill on the island, moved to where it is, leaving the sea round it
 * as it is. */
static void heroIsleFill(ShotMap *m, int x0, int y0, int x1, int y1,
                         uint8_t terrain) {
  for (int x = x0 + HERO_ISLE_X; x <= x1 + HERO_ISLE_X; x++) {
    for (int y = y0 + HERO_ISLE_Z; y <= y1 + HERO_ISLE_Z; y++) {
      if (m->terrain[x][y] != DEEP_SEA) {
        m->terrain[x][y] = terrain;
      }
    }
  }
}

/* A number 0..1 from a square's place, the same every run. */
static float heroHash(int x, int y) {
  uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u;
  h ^= h >> 13;
  h *= 0x5bd1e995u;
  h ^= h >> 15;
  return (float)(h & 0xFFFFu) / 65535.0f;
}

/* How far a square's middle is inside an ellipse: under 1 inside. */
static float heroInside(int x, int y, float cx, float cz, float rx, float rz) {
  float dx = ((float)x + 0.5f - cx) / rx;
  float dz = ((float)y + 0.5f - cz) / rz;
  return sqrtf(dx * dx + dz * dz);
}

/* The same for an ellipse turned so its long axis runs `bearing` radians
 * clockwise from north. */
static float heroInsideTurned(int x, int y, float cx, float cz, float along,
                              float across, float bearing) {
  float dx = (float)x + 0.5f - cx, dz = (float)y + 0.5f - cz;
  float a = (dx * sinf(bearing) - dz * cosf(bearing)) / along;
  float c = (dx * cosf(bearing) + dz * sinf(bearing)) / across;
  return sqrtf(a * a + c * c);
}

/* The hero scene's map and its heights. */
static void heroMap(ShotMap *m, uint8_t *heights) {
  memset(m, 0, sizeof *m);
  memset(m->terrain, DEEP_SEA, sizeof m->terrain);
  m->focusX = (int)HERO_TANK_X;
  m->focusY = (int)HERO_TANK_Z;

  for (int x = 1; x < MAP_ARRAY_SIZE - 1; x++) {
    for (int y = 1; y < MAP_ARRAY_SIZE - 1; y++) {
      float n = heroHash(x, y);
      /* The headland: a broad body to the south west and a point running out
         north east, where the tank stands. */
      float body = heroInside(x, y, 19.0f, 69.0f, 13.0f, 14.0f);
      float point = heroInsideTurned(x, y, 28.4f, 59.6f, 4.6f, 2.2f,
                                     0.7853982f);
      /* The island, longer east to west. */
      float island = heroInside(x - HERO_ISLE_X, y - HERO_ISLE_Z, 55.0f,
                                44.0f, 8.8f, 6.6f);
      int h = 0;
      /* And a knoll on the point's west side. */
      float knoll = heroInside(x, y, 27.0f, 54.3f, 2.6f, 2.2f);
      if (body < 1.0f + 0.10f * (n - 0.5f) ||
          point < 1.0f + 0.16f * (n - 0.5f) || knoll < 1.0f) {
        m->terrain[x][y] = GRASS;
        /* Highest at the point, a cliff top, and falling gently inland. */
        float dx = (float)x + 0.5f - HERO_TANK_X;
        float dz = (float)y + 0.5f - HERO_TANK_Z;
        float fall = 0.9f * sqrtf(dx * dx + dz * dz);
        h = 23 - (int)(fall < 13.0f ? fall : 13.0f) +
            (int)(3.0f * heroHash(x / 3, y / 3));
      } else if (island < 1.0f + 0.08f * (n - 0.5f)) {
        m->terrain[x][y] = GRASS;
        /* About 9 units up all over, uneven by a unit. */
        h = 9 + (int)(2.0f * heroHash(x / 2, y / 2));
      }
      if (heights != NULL) {
        SCENE3D_HEIGHT_AT(heights, x, y) = (uint8_t)h;
      }
    }
  }

  /* The headland: a worn road coming up from the south west, a few trees,
     and a stand of forest behind. */
  for (int i = 0; i <= 10; i++) {
    m->terrain[16 + i][72 - i] = ROAD;
    m->terrain[17 + i][72 - i] = ROAD;
  }
  m->terrain[22][61] = FOREST;
  m->terrain[21][62] = FOREST;
  m->terrain[15][63] = FOREST;
  m->terrain[14][64] = FOREST;
  m->terrain[15][64] = FOREST;
  m->terrain[25][56] = FOREST;
  shotFill(m, 9, 66, 13, 70, FOREST);
  m->terrain[20][66] = CRATER;
  /* A pillbox on the knoll, all but dead and burning. */
  m->item[26][54] = PILL_EVIL_14 + 13;

  /* The island: a road along it and one up to the town, the town in its
     north east with a few buildings knocked down, a forest in its west and
     another in its south, a pillbox and a base. */
  heroIsleFill(m, 49, 46, 61, 46, ROAD);
  heroIsleFill(m, 56, 39, 56, 45, ROAD);
  heroIsleFill(m, 58, 40, 61, 40, BUILDING);
  heroIsleFill(m, 58, 42, 59, 43, BUILDING);
  heroIsleFill(m, 61, 42, 62, 43, BUILDING);
  heroIsleFill(m, 53, 39, 54, 40, BUILDING);
  m->terrain[60 + HERO_ISLE_X][42 + HERO_ISLE_Z] = HALFBUILDING;
  m->terrain[59 + HERO_ISLE_X][42 + HERO_ISLE_Z] = RUBBLE;
  m->terrain[61 + HERO_ISLE_X][40 + HERO_ISLE_Z] = HALFBUILDING;
  m->terrain[54 + HERO_ISLE_X][40 + HERO_ISLE_Z] = RUBBLE;
  heroIsleFill(m, 48, 40, 52, 43, FOREST);
  heroIsleFill(m, 49, 44, 51, 44, FOREST);
  heroIsleFill(m, 51, 48, 55, 50, FOREST);
  heroIsleFill(m, 58, 48, 59, 49, FOREST);
  m->terrain[53 + HERO_ISLE_X][45 + HERO_ISLE_Z] = CRATER;
  m->terrain[57 + HERO_ISLE_X][47 + HERO_ISLE_Z] = CRATER;
  /* A pillbox with armour 5, smoking. */
  m->item[54 + HERO_ISLE_X][43 + HERO_ISLE_Z] = PILL_EVIL_14 + 9;
  m->item[60 + HERO_ISLE_X][44 + HERO_ISLE_Z] = BASE_EVIL;
  /* A mine under the big explosion, which makes it a big one. */
  m->mine[52 + HERO_ISLE_X][44 + HERO_ISLE_Z] = 1;
}

/* One tank in the hero lists, by its middle. */
static void heroTank(screenTanks *tanks, float x, float z, int dir,
                     int frameBase, int player) {
  int n = tanks->numTanksScreen;
  playPlace(&tanks->pos[n].mx, &tanks->pos[n].my, &tanks->pos[n].wx,
            &tanks->pos[n].wy, x - 0.5f, z - 0.5f);
  tanks->pos[n].angle = (BYTE)((dir * 16) & 255);
  tanks->pos[n].frame = (BYTE)(frameBase + (dir & 15));
  tanks->pos[n].playerNum = (BYTE)player;
  tanks->numTanksScreen = (BYTE)(n + 1);
}

/* An explosion begun at `at`, listed by the game pixel at a square's
 * corner as a shell's is, when it shows at t. */
static void heroBang(float t, float at, float x, float z,
                     struct screenBulletsObj *shot, int *b) {
  BYTE frame = playBangFrame(t - at);
  if (frame == 0) return;
  playPlace(&shot[*b].mx, &shot[*b].my, &shot[*b].wx, &shot[*b].wy,
            floorf((x - 0.5f) * 16.0f) / 16.0f,
            floorf((z - 0.5f) * 16.0f) / 16.0f);
  shot[*b].frame = frame;
  (*b)++;
}

/* The hero scene's lists at t seconds, t from 0 to HERO_END. `fire` is how
 * many seconds before the end the player's gun goes off, and `bigAt` how
 * many before the end the tank on the island blows up. self is where the
 * player's tank is and which way it faces. */
static void heroLists(float t, float fire, float bigAt, screenTanks *tanks,
                      struct screenLgmObj lgm[2],
                      struct screenBulletsObj shot[16], screenLgm *lgms,
                      screenBullets *bullets, float self[3]) {
  const float fx = sinf((float)HERO_DIR * 6.2831853f / 16.0f);
  const float fz = -cosf((float)HERO_DIR * 6.2831853f / 16.0f);
  const float burnAt = HERO_END - 3.5f, leftAt = HERO_END - 5.0f;
  float back = HERO_SPEED * (HERO_ARRIVE - t);
  float fireAt = HERO_END - fire;
  float bang = HERO_END - bigAt;
  int b = 0;

  memset(tanks, 0, sizeof *tanks);
  memset(lgm, 0, 2 * sizeof lgm[0]);
  memset(shot, 0, 16 * sizeof shot[0]);
  if (back < 0.0f) back = 0.0f;

  /* The player's tank drives up the headland to the cliff's edge. */
  self[0] = HERO_TANK_X - fx * back;
  self[1] = HERO_TANK_Z - fz * back;
  self[2] = (float)HERO_DIR * 6.2831853f / 16.0f;
  heroTank(tanks, self[0], self[1], HERO_DIR, TANK_SELF_0, 0);
  /* An enemy by the road on the island, turned towards the headland, and one
     by the town. */
  heroTank(tanks, 51.5f + HERO_ISLE_X, 46.6f + HERO_ISLE_Z, 11, TANK_EVIL_0, 1);
  heroTank(tanks, 61.4f + HERO_ISLE_X, 47.5f + HERO_ISLE_Z, 13, TANK_EVIL_0, 2);
  /* The tank that blows up, by the forest's edge in the middle of the
     island, until it does. */
  if (t < bang) {
    heroTank(tanks, 52.5f + HERO_ISLE_X, 44.5f + HERO_ISLE_Z, 12,
             TANK_EVIL_0, 3);
  }
  /* One that blew up earlier and burns by the town, and one on the far left
     of the headland. */
  if (t < burnAt) {
    heroTank(tanks, 57.5f + HERO_ISLE_X, 45.4f + HERO_ISLE_Z, 4,
             TANK_EVIL_0, 4);
  }
  if (t < leftAt) {
    heroTank(tanks, 28.0f, 54.6f, 6, TANK_EVIL_0, 5);
  }
  /* An ally on a boat crossing the strait towards the island, under way. */
  {
    float run = t - (HERO_END - 4.0f);
    if (run >= 0.0f) {
      heroTank(tanks, 34.6f + 1.4f * run, 56.4f - 0.58f * run, 4,
               TANK_GOODBOAT_0, 6);
    }
  }

  /* A builder coming down on the island by the base. */
  playPlace(&lgm[0].mx, &lgm[0].my, &lgm[0].wx, &lgm[0].wy,
            59.0f + HERO_ISLE_X, 45.6f + HERO_ISLE_Z);
  lgm[0].frame = LGM3;
  *lgms = &lgm[0];

  /* The player's shell, new at fireAt just ahead of the muzzle, and the one
     before it out over the water. */
  if (t >= fireAt) {
    float run = 0.55f + 7.0f * (t - fireAt);
    playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
              HERO_TANK_X + fx * run, HERO_TANK_Z + fz * run);
    shot[b].frame = (BYTE)(SHELL_DIR0 + HERO_DIR);
    b++;
  }
  {
    float run = 6.5f + 7.0f * (t - (HERO_END - 0.2f));
    if (t >= HERO_END - 1.0f) {
      playPlace(&shot[b].mx, &shot[b].my, &shot[b].wx, &shot[b].wy,
                HERO_TANK_X + fx * run, HERO_TANK_Z + fz * run);
      shot[b].frame = (BYTE)(SHELL_DIR0 + HERO_DIR);
      b++;
    }
  }
  /* The shells that killed the burning tanks, the big one's, and one further
     off on the island. */
  heroBang(t, burnAt - 0.1f, 57.5f + HERO_ISLE_X,
           45.4f + HERO_ISLE_Z, shot, &b);
  heroBang(t, leftAt - 0.1f, 28.0f, 54.6f, shot, &b);
  heroBang(t, bang - 0.05f, 52.5f + HERO_ISLE_X,
           44.5f + HERO_ISLE_Z, shot, &b);
  /* Two more shells bursting round the big one, a little before it. */
  heroBang(t, bang - 0.2f, 51.6f + HERO_ISLE_X, 45.2f + HERO_ISLE_Z, shot,
           &b);
  heroBang(t, bang - 0.1f, 53.4f + HERO_ISLE_X, 43.9f + HERO_ISLE_Z, shot,
           &b);
  heroBang(t, HERO_END - 0.12f, 61.0f + HERO_ISLE_X,
           49.6f + HERO_ISLE_Z, shot, &b);
  for (int i = 0; i < b; i++) {
    shot[i].next = i + 1 < b ? &shot[i + 1] : NULL;
  }
  *bullets = b > 0 ? &shot[0] : NULL;
}

/* The hero scene's cameras, by --hero-shot: an eye, what it looks at and
 * the field of view. Shot 0 is the game's own chase camera. */
typedef struct HeroShot {
  float eye[3], target[3], fov;
  float light; /* the light's bearing, unless --light-bearing gives one */
} HeroShot;
static const HeroShot kHeroShots[HERO_SHOTS] = {
  /* 0: the chase camera */
  {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.0f, 200.0f},
  /* 1: a wide banner, the tank on the left and the island on the right */
  {{30.35f, 3.90f, 59.19f}, {41.77f, -2.85f, 32.29f}, 40.0f, 200.0f},
  /* 2: the same moment framed for a screen */
  {{29.85f, 4.15f, 59.29f}, {47.77f, -3.11f, 36.35f}, 50.0f, 200.0f},
  /* 3: close on the tank as it fires */
  {{30.66f, 3.80f, 59.29f}, {36.82f, -0.89f, 30.31f}, 40.0f, 200.0f},
  /* 4: from the island behind its explosion, back at the headland */
  {{47.62f, 3.10f, 44.70f}, {23.12f, -2.11f, 61.22f}, 46.0f, 50.0f},
  /* 5: high over the strait */
  {{22.0f, 16.0f, 72.0f}, {42.0f, 0.0f, 48.0f}, 50.0f, 200.0f},
};

/* The heights the map scenes are built on, into gHeights: --hills' made-up
 * ones or --heights' file, and none (flat ground) without either. False
 * where the file is not a map's heights. */
static bool shotHeights(const Options *o) {
#ifndef WINBOLO_HEIGHTS
  /* The game this build makes never gives the view a map's heights, so the
   * map scenes here are not given any either. */
  if (o->hills || o->heights != NULL) {
    fprintf(stderr, "Scene3dShot: --hills and --heights are not in this "
                    "build, which has no ground heights\n");
    return false;
  }
#endif
  if (o->hills && o->heights == NULL) {
    /* Rolling ground, with two blocks of high ground to make cliffs, one
     * north of the sample map's tank and one west of it. */
    gHeights = SDL_calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
    if (gHeights == NULL) return false;
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
      for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
        float h = 7.0f + 7.0f * sinf((float)x * 0.33f) * cosf((float)y * 0.29f);
        if (x >= 41 && x <= 42 && y >= 32 && y <= 33) h += 14.0f;
        if (x >= 26 && x <= 28 && y >= 40 && y <= 41) h += 11.0f;
        SCENE3D_HEIGHT_AT(gHeights, x, y) = (uint8_t)(h < 0.0f ? 0.0f : h);
      }
    }
  }
  if (o->heights != NULL) {
    size_t size = 0;
    gHeights = SDL_LoadFile(o->heights, &size);
    if (gHeights == NULL || size != MAP_ARRAY_SIZE * MAP_ARRAY_SIZE) {
      fprintf(stderr, "Scene3dShot: %s is not 256x256 height bytes\n",
              o->heights);
      return false;
    }
  }
  return true;
}

/* --terrain: one line for each row of the map, one hex digit for each
 * square's terrain, to find a place worth a picture. */
static void shotWriteTerrain(const ShotMap *map, const char *path) {
  FILE *text = fopen(path, "w");
  if (text != NULL) {
    for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
      for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
        fputc("0123456789abcdef"[map->terrain[x][y] & 15], text);
      }
      fputc('\n', text);
    }
    fclose(text);
  }
}

/* --tiles-out: each square's 2D tile, as the 2D view draws it, one line a
 * square: x y, the tile's number and where it is on the tile sheet. A
 * tool can put the 2D view together from these and the sheet. */
static void shotWriteTiles(const ShotMap *map, const char *path) {
  FILE *text = fopen(path, "w");
  if (text == NULL) return;
  mapViewInit();
  for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
    for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
      uint8_t tile = shotTileAt(map, x, y);
      fprintf(text, "%d %d %d %d %d\n", x, y, tile, (int)mapViewPosX[tile],
              (int)mapViewPosY[tile]);
    }
  }
  fclose(text);
}

/* --unseen: a block of squares nobody has seen. */
static void shotUnseen(OverviewMap *om, const Options *o) {
  if (!o->unseenGiven) return;
  for (int x = o->unseen[0]; x <= o->unseen[2]; x++) {
    for (int y = o->unseen[1]; y <= o->unseen[3]; y++) {
      if (x < 0 || x >= MAP_ARRAY_SIZE || y < 0 || y >= MAP_ARRAY_SIZE) {
        continue;
      }
      om->tile[x][y] = OVERVIEW_UNSEEN;
      om->flags[x][y] = 0;
    }
  }
}

/* ---- through the game's 3D view ---- */

/* A picture drawn by the game's own 3D view (scene3d_view.h), the way the
 * game draws its frames, on a 2D renderer of its own with no window. */
typedef struct ShotView {
  SDL_Renderer *renderer;
  Scene3dView  *view;
  SDL_Texture  *page;     /* the picture with the labels over it */
  int           width, height;
} ShotView;

/* The view's quality for a SCENE3D_QUALITY_*. */
static int shotViewQuality(uint32_t quality) {
  switch (quality) {
    case SCENE3D_QUALITY_LOW:   return SCENE3D_VIEW_QUALITY_LOW;
    case SCENE3D_QUALITY_HIGH:  return SCENE3D_VIEW_QUALITY_HIGH;
    case SCENE3D_QUALITY_ULTRA: return SCENE3D_VIEW_QUALITY_ULTRA;
    default:                    return SCENE3D_VIEW_QUALITY_MEDIUM;
  }
}

/* The light the picture is drawn in: the view's own unless --light-bearing,
 * --fog or --dusk says otherwise, or the hero scene's lower sun. */
static void shotViewLight(Scene3dView *v, const Options *o, bool hero) {
  Scene3dViewLight light;
  memset(&light, 0, sizeof light);
  light.bearing = o->lightBearing;
  light.fogStart = o->fogStart;
  light.fogEnd = o->fogEnd;
  light.dusk = o->dusk;
  if (hero) {
    /* A lower sun than the game's, so things are modelled by it and cast
       longer shadows, brighter against the sky's light, and haze from well
       past the island, so it and the high views stay clear. */
    static const float kSun[3] = {0.86f, 0.80f, 0.68f};
    static const float kSky[3] = {0.40f, 0.44f, 0.52f};
    light.height = o->heroSun;
    light.colours = true;
    memcpy(light.sun, kSun, sizeof light.sun);
    memcpy(light.sky, kSky, sizeof light.sky);
    if (!(o->fogEnd > o->fogStart)) {
      light.fogStart = 40.0f;
      light.fogEnd = 150.0f;
    }
  } else if (!o->lightGiven && !o->dusk && !(o->fogEnd > o->fogStart)) {
    scene3dViewSetLight(v, NULL);
    return;
  }
  scene3dViewSetLight(v, &light);
}

/* The skin the view draws: --skin's folder, .wsf or .zip, or the one
 * WINBOLO_DEBUG_SKIN3D names, as the game's views take it; NULL for the
 * built-in models and look. */
static const char *shotSkinPath(const Options *o) {
  if (o->skin != NULL) return o->skin;
  return scene3dSkinHostStandIn() ? SDL_getenv("WINBOLO_DEBUG_SKIN3D") : NULL;
}

/* Gives the view the skin at path, read as the skin host reads a skin that
 * is not the active one (the skin preview's way): its models and images
 * through the host's provider, keyed by the skin's own serial, and its look,
 * which gLook is made too. False where path does not open as a skin. */
static bool shotViewSkin(Scene3dView *v, const char *path) {
  SkinSource *src = skinSourceOpen(path);
  if (src == NULL) {
    fprintf(stderr, "Scene3dShot: %s does not open as a skin\n", path);
    return false;
  }
  scene3dSkinHostLookOf(src, &gLook);
  Scene3dSkinProvider provider;
  if (scene3dSkinHostProvider(path, &provider)) {
    printf("skin: %s%s\n", path, provider.holds3d ? "" : " (no 3d folder)");
    scene3dViewSetSkinModels(v, &provider, skinSourceSerial(src));
  }
  skinSourceClose(src);
  return true;
}

/* Makes the renderer and the view and gives the view what the options say.
 * The settings a host gives its view from the player's choices are given
 * here from the options. */
static bool shotViewOpen(ShotView *sv, SDL_GPUDevice *device, const Options *o,
                         const uint8_t *sheet, int sheetW, int sheetH,
                         bool hero) {
  memset(sv, 0, sizeof *sv);
  sv->width = o->width;
  sv->height = o->height;
  /* No window: the renderer draws into a texture of its own. */
  sv->renderer = SDL_CreateGPURenderer(device, NULL);
  if (sv->renderer == NULL) {
    fprintf(stderr, "Scene3dShot: no 2D renderer: %s\n", SDL_GetError());
    return false;
  }
  sv->view = scene3dViewCreateSamples(device, sv->renderer,
                                      o->msaa > 0 ? o->msaa : 4);
  if (sv->view == NULL) {
    fprintf(stderr, "Scene3dShot: could not make the 3D view\n");
    return false;
  }
  Scene3dView *v = sv->view;
  printf("MSAA samples: %d\n", scene3dViewSamples(v));
  /* Each frame goes by the steps and the clock given and not by how long it
     took, every chunk is built before it is drawn, and the lists are drawn
     where they say. */
  scene3dViewSetSteady(v, true);
  if (o->groundThreads > 0) scene3dViewSetBuildThreads(v, o->groundThreads);
  scene3dViewSetSmoothMotion(v, o->smooth);
  scene3dViewSetShake(v, false);
  mapViewInit();
  scene3dViewSetTileSheet(v, sheet, sheetW, sheetH, mapViewPosX, mapViewPosY,
                          1);
  scene3dViewSetGroundTiles(v, o->tiles);
  if (shotSkinPath(o) != NULL && !shotViewSkin(v, shotSkinPath(o))) {
    return false;
  }
  scene3dViewSetLook(v, &gLook);
  scene3dViewSetQuality(v, shotViewQuality(o->quality));
  if (o->detailGiven) scene3dViewSetDetail(v, &o->detail);
  scene3dViewSetSlide(v, o->slide);
  scene3dViewSetZoom(v, o->zoom);
  scene3dViewSetCameraTopDown(v, o->topDown);
  if (o->topAngle > 0.0f) scene3dViewSetCameraTopPitch(v, o->topAngle);
  if (o->eyeGiven) {
    float eye[3] = {o->eye.x, o->eye.y, o->eye.z};
    float target[3] = {o->target.x, o->target.y, o->target.z};
    float up[3] = {o->up.x, o->up.y, o->up.z};
    scene3dViewSetEye(v, eye, target, up, o->fov);
  }
  /* A time of exactly 0 would be the drawer's own clock, and a picture must
     come out the same every run. */
  scene3dViewSetClock(v, o->time != 0.0f ? o->time : 0.001f);
  scene3dViewSetClouds(v, !o->noClouds);
  scene3dViewSetCloudsOverhead(v, !o->noOverhead);
  scene3dViewSetWind(v, !o->noWind);
  scene3dViewSetHullFollows(v, o->hullFollows);
  scene3dViewSetBaseBeams(v, !o->noBeams);
  /* As the game has it with its grid setting on: the skin's Grid=Off keeps
     it out unless --grid asks for it, and --no-grid keeps it out always. */
  scene3dViewSetGrid(v, !o->noGrid &&
                            (o->grid || scene3dLookGrid(&gLook, true)));
  scene3dViewSetBlurs(v, &o->blurs);
  scene3dViewSetMarkedPlayer(v, o->noRing ? SCENE3D_VIEW_MARK_NONE
                                          : SCENE3D_VIEW_MARK_SELF);
  scene3dViewSetNumberLabels(v, !o->noLabels, !o->noLabels);
  scene3dViewSetLabelMetrics(v, (float)SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE,
                             (float)SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE + 4.0f);
  if (gOwnColourGiven) scene3dViewSetOwnColour(v, gOwnColour);
  if (o->damageGiven) scene3dViewSetPlayerDamage(v, o->damage, MAX_TANKS);
  for (int i = 0; i < MAX_TANKS; i++) {
    const uint8_t *picture = shotTankPictureRgba(i);
    if (picture != NULL) scene3dViewSetTankPicture(v, i, picture);
  }
  shotViewLight(v, o, hero);
  struct Scene3dEntityState *entities = scene3dViewCamera(v)->entities;
  scene3dEntitiesSetWaterFireIn(entities, o->waterFire);
  scene3dEntitiesSetAliveOffIn(entities, gLook.aliveOff | gAliveOff);
  return true;
}

static void shotViewClose(ShotView *sv) {
  if (sv->page != NULL) SDL_DestroyTexture(sv->page);
  if (sv->view != NULL) scene3dViewDestroy(sv->view);
  if (sv->renderer != NULL) SDL_DestroyRenderer(sv->renderer);
  memset(sv, 0, sizeof *sv);
}

/* One picture of the parts, with the gunsight when --gunsight gave one: the
 * parts alone carry none, so it is drawn as scene3dViewRenderParts draws
 * them with the gunsight added. */
static SDL_Texture *shotViewRender(ShotView *sv, const Scene3dViewParts *parts,
                                   float dt) {
  if (!gGunsightGiven) {
    return scene3dViewRenderParts(sv->view, parts, sv->width, sv->height, dt);
  }
  Scene3dViewInput in;
  memset(&in, 0, sizeof in);
  in.om = parts->map;
  in.tanks = parts->tanks;
  in.lgms = parts->lgms;
  in.bullets = parts->bullets;
  in.heights = parts->heights;
  in.haveGunsight = true;
  in.gunsightX = gGunsight[0];
  in.gunsightY = gGunsight[1];
  in.gunsightPx = gGunsight[2];
  in.gunsightPy = gGunsight[3];
  return scene3dViewRenderInput(sv->view, &in, sv->width, sv->height, dt);
}

/* One frame of the view: the world moved on by step seconds (0 stands it
 * still) and the camera by dt. */
static SDL_Texture *shotViewFrame(ShotView *sv, const Scene3dViewParts *parts,
                                  float step, float dt) {
  scene3dViewSetWorldStep(sv->view, step);
  SDL_Texture *tex = shotViewRender(sv, parts, dt);
  /* A frame the GPU would not take is drawn again, the world standing still,
   * as a host draws its next frame: for as long as it takes the drawer to
   * say whether its device is lost (SCENE3D_LOST_MS, and a second more),
   * which is said and ends the run. */
  Uint64 began = SDL_GetTicks();
  while (tex == NULL && !scene3dViewLost(sv->view) &&
         SDL_GetTicks() - began < SCENE3D_LOST_MS + 1000u) {
    scene3dViewSetWorldStep(sv->view, 0.0f);
    tex = shotViewRender(sv, parts, 0.0f);
  }
  if (tex == NULL && scene3dViewLost(sv->view)) {
    fprintf(stderr, "Scene3dShot: the 3D view's GPU device was lost\n");
  }
  return tex;
}

/* The most frames a picture waits for the ground in it to be built, and
 * then for the ground and the models drawn to stop changing; and how many
 * frames running they must have stayed the same. */
#define SHOT_BUILD_MAX  600
#define SHOT_SETTLE_MAX 60
#define SHOT_SETTLED    3

/* Draws the same moment again, the world standing still, until every chunk
 * in the picture is built and then the chunks and models drawn have stayed
 * the same for SHOT_SETTLED frames running, or SHOT_SETTLE_MAX frames have
 * gone by since they were all built: the rule the map preview's first
 * picture is handed out by. */
static SDL_Texture *shotViewSettle(ShotView *sv,
                                   const Scene3dViewParts *parts) {
  SDL_Texture *tex = NULL;
  int lastChunks = -1, lastModels = -1, same = 0, settled = 0;
  for (int f = 0; f < SHOT_BUILD_MAX; f++) {
    tex = shotViewFrame(sv, parts, 0.0f, 0.0f);
    if (tex == NULL) return NULL;
    int chunks = 0, models = 0;
    scene3dViewStats(sv->view, NULL, &chunks, &models);
    if (scene3dViewChunksWaiting(sv->view) > 0) {
      same = 0;
    } else {
      settled++;
      same = settled > 1 && chunks == lastChunks && models == lastModels
                 ? same + 1
                 : 0;
    }
    lastChunks = chunks;
    lastModels = models;
    if (same >= SHOT_SETTLED || settled >= SHOT_SETTLE_MAX) break;
  }
  return tex;
}

/* The labels the view laid out, in SDL's own small font with a dark edge,
 * and a line from each one moved aside to what it names: in place of the
 * game's text, which needs its font. */
static void shotViewDrawLabels(ShotView *sv) {
  const int n = scene3dViewLabelCount(sv->view);
  const Scene3dViewLabel *labels = scene3dViewLabels(sv->view);
  const float c = (float)SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
  SDL_SetRenderDrawBlendMode(sv->renderer, SDL_BLENDMODE_BLEND);
  for (int i = 0; i < n; i++) {
    const Scene3dViewLabel *l = &labels[i];
    if (l->text[0] == '\0') continue;
    if (l->moved) {
      SDL_SetRenderDrawColor(sv->renderer, l->rgba[0], l->rgba[1], l->rgba[2],
                             160);
      SDL_RenderLine(sv->renderer, l->lineX0, l->lineY0, l->lineX1, l->lineY1);
    }
    float x = l->x - (float)strlen(l->text) * c * 0.5f;
    float y = l->y - c * 0.5f;
    SDL_SetRenderDrawColor(sv->renderer, 0, 0, 0, 200);
    SDL_RenderDebugText(sv->renderer, x + 1.0f, y + 1.0f, l->text);
    SDL_SetRenderDrawColor(sv->renderer, l->rgba[0], l->rgba[1], l->rgba[2],
                           255);
    SDL_RenderDebugText(sv->renderer, x, y, l->text);
  }
}

/* The picture the view last drew, with its labels over it unless
 * --no-labels, into rgbaOut. */
static bool shotViewRead(ShotView *sv, SDL_Texture *tex, const Options *o,
                         uint8_t *rgbaOut) {
  if (tex == NULL) return false;
  if (sv->page == NULL) {
    sv->page = SDL_CreateTexture(sv->renderer, SDL_PIXELFORMAT_RGBA32,
                                 SDL_TEXTUREACCESS_TARGET, sv->width,
                                 sv->height);
    if (sv->page == NULL) return false;
  }
  if (!SDL_SetRenderTarget(sv->renderer, sv->page)) return false;
  SDL_BlendMode was = SDL_BLENDMODE_NONE;
  SDL_GetTextureBlendMode(tex, &was);
  SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
  SDL_RenderTexture(sv->renderer, tex, NULL, NULL);
  SDL_SetTextureBlendMode(tex, was);
  if (!o->noLabels) shotViewDrawLabels(sv);
  SDL_Surface *shot = SDL_RenderReadPixels(sv->renderer, NULL);
  SDL_Surface *rgba =
      shot != NULL ? SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32) : NULL;
  SDL_DestroySurface(shot);
  SDL_SetRenderTarget(sv->renderer, NULL);
  if (rgba == NULL) return false;
  for (int y = 0; y < sv->height && y < rgba->h; y++) {
    memcpy(rgbaOut + (size_t)y * (size_t)sv->width * 4,
           (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
           (size_t)sv->width * 4);
  }
  SDL_DestroySurface(rgba);
  SDL_RenderPresent(sv->renderer);
  return true;
}

/* What the view drew last, as the raw drawer's pictures print it. */
static void shotViewPrintStats(ShotView *sv, const Options *o) {
  Scene3dGpuStats stats;
  int chunks = 0, models = 0;
  scene3dViewStats(sv->view, NULL, &chunks, &models);
  scene3dViewGpuStats(sv->view, &stats);
  printf("scene: %d chunks, %d models; drawn %u triangles in %d draws (%d "
         "blended, %d with thinned trees), %u triangles in %d shadow draws, "
         "%d draws left out\n",
         chunks, models, (unsigned)stats.triangles, stats.draws,
         stats.blendedDraws, stats.thinnedDraws,
         (unsigned)stats.shadowTriangles, stats.shadowDraws, stats.leftOut);
  if (o->vram) {
    Scene3dVramFigures vram;
    scene3dVramGet(&vram);
    printf("vram: %.1f MB now, %.1f MB at most;",
           (double)vram.total / 1048576.0, (double)vram.peak / 1048576.0);
    for (int k = 0; k < SCENE3D_VRAM_KINDS; k++) {
      printf(" %s %.2f MB (%u)%s", scene3dVramKindName((Scene3dVramKind)k),
             (double)vram.bytes[k] / 1048576.0, (unsigned)vram.count[k],
             k + 1 < SCENE3D_VRAM_KINDS ? "," : "\n");
    }
  }
}

/* The still's last steps: the picture settled, --frames timed, the picture
 * read back with its labels, --mark-bubbles' rings, and --wind-frames'
 * later clocks written beside it. */
static bool shotViewStill(ShotView *sv, const Options *o,
                          const Scene3dViewParts *parts, const ShotMap *map,
                          uint8_t *rgbaOut) {
  /* --quality-before: the picture drawn first at those qualities, then at
   * the one asked for, as a player changing it would. */
  for (int i = 0; i < o->qualityBeforeCount; i++) {
    scene3dViewSetQuality(sv->view, shotViewQuality(o->qualityBefore[i]));
    if (shotViewSettle(sv, parts) == NULL) return false;
  }
  if (o->qualityBeforeCount > 0) {
    scene3dViewSetQuality(sv->view, shotViewQuality(o->quality));
    if (o->detailGiven) scene3dViewSetDetail(sv->view, &o->detail);
  }
  SDL_Texture *tex = shotViewSettle(sv, parts);
  bool ok = tex != NULL;
  if (ok && o->frames > 0) {
    Uint64 began = SDL_GetTicksNS();
    for (int i = 0; ok && i < o->frames; i++) {
      tex = shotViewFrame(sv, parts, 0.0f, 0.0f);
      ok = shotViewRead(sv, tex, o, rgbaOut);
    }
    printf("frame: %.1f ms each over %d frames\n",
           (double)(SDL_GetTicksNS() - began) / 1.0e6 / (double)o->frames,
           o->frames);
  }
  ok = ok && shotViewRead(sv, tex, o, rgbaOut);
  float arms[16];
  if (ok && gGunsightGiven && scene3dViewGunsightOutline(sv->view, arms)) {
    /* The arms of the outline a host draws over the picture, so it can be
       checked against the marker. */
    printf("gunsight outline:");
    for (int i = 0; i < 16; i++) printf(" %.1f", (double)arms[i]);
    printf("\n");
  }
  if (ok && o->markBubbles > 0 && o->play == 0) {
    markBubbles(o, map, parts->map, scene3dViewCamera(sv->view)->viewProj,
                rgbaOut);
  }
  if (ok && o->windFrames > 0 && o->play == 0) {
    /* The same picture at later times: the clock alone moves on, so what
     * changes is what moves by it (the wind in the trees and grass, flags,
     * the water). */
    uint8_t *more = malloc((size_t)o->width * (size_t)o->height * 4);
    char path[1024];
    size_t stem = strlen(o->out);
    float from = o->time != 0.0f ? o->time : 0.001f;
    if (stem > 4 && strcmp(o->out + stem - 4, ".png") == 0) stem -= 4;
    ok = more != NULL && stem <= sizeof path - 16;
    for (int i = 0; ok && i < o->windFrames; i++) {
      scene3dViewSetClock(sv->view, from + (float)i * o->playStep);
      memcpy(path, o->out, stem);
      snprintf(path + stem, sizeof path - stem, "-%03d.png", i);
      ok = shotViewRead(sv, shotViewFrame(sv, parts, 0.0f, 0.0f), o, more) &&
           stbi_write_png(path, o->width, o->height, 4, more,
                          o->width * 4) != 0;
    }
    free(more);
  }
  if (ok) shotViewPrintStats(sv, o);
  return ok;
}

/* The close camera of --fireball-close, from where the view's entity
 * builder has the player's thrown top half or hull now: the eye and what it
 * looks at, false where there is neither. */
static bool fireCloseEye(const struct Scene3dEntityState *entities,
                         const Options *o, const float self[3], float eye[3],
                         float target[3]) {
  Scene3dEntityTopHalf tops[4];
  float at[3], best = 1e9f;
  bool found = false;
  if (o->fireballClose == FIRE_CLOSE_HULL) {
    if (!scene3dEntitiesSelfWreckIn(entities, at, NULL)) return false;
    target[0] = at[0];
    target[1] = at[1] + 0.12f;
    target[2] = at[2];
    eye[0] = at[0] + 0.40f;
    eye[1] = at[1] + 0.80f;
    eye[2] = at[2] + 0.50f;
    return true;
  }
  int n = scene3dEntitiesTopHalvesIn(entities, tops, 4);
  for (int i = 0; i < n && i < 4; i++) {
    float dx = tops[i].pos[0] - self[0], dz = tops[i].pos[2] - self[1];
    if (dx * dx + dz * dz < best) {
      best = dx * dx + dz * dz;
      memcpy(at, tops[i].pos, sizeof at);
      found = true;
    }
  }
  if (!found) return false;
  memcpy(target, at, sizeof at);
  if (o->fireballClose == FIRE_CLOSE_BELOW) {
    eye[0] = at[0] + 0.30f;
    eye[1] = at[1] - 0.55f;
    eye[2] = at[2] + 0.30f;
  } else {
    eye[0] = at[0] + 0.70f;
    eye[1] = at[1] + 0.05f;
    eye[2] = at[2] + 0.30f;
  }
  float ground = scene3dGroundHeightAt(gHeights, eye[0], eye[2]) + 0.05f;
  if (eye[1] < ground) eye[1] = ground;
  return true;
}

/* Puts the view's eye where --fireball-close or --eye says, or leaves it to
 * the camera rig. */
static void playViewEye(ShotView *sv, const Options *o, const float self[3]) {
  float eye[3], target[3], up[3] = {0.0f, 1.0f, 0.0f};
  if (o->fireballClose != FIRE_CLOSE_NONE &&
      fireCloseEye(scene3dViewCamera(sv->view)->entities, o, self, eye,
                   target)) {
    scene3dViewSetEye(sv->view, eye, target, up, o->fov);
  } else if (o->eyeGiven) {
    float e[3] = {o->eye.x, o->eye.y, o->eye.z};
    float t[3] = {o->target.x, o->target.y, o->target.z};
    float u[3] = {o->up.x, o->up.y, o->up.z};
    scene3dViewSetEye(sv->view, e, t, u, o->fov);
  } else {
    scene3dViewSetEye(sv->view, NULL, NULL, NULL, 0.0f);
  }
}

/* A play through the view: each of its frames given to the view with the
 * world moved on by --step, the frames --every picks written to
 * out-NNN.png once their ground is all built, and the picture after the
 * play left in rgbaOut. --lean, --settle and --fight print what the
 * player's tank and the shells are doing from a second entity builder fed
 * the same lists, as the view does not hand out its placements. */
static bool playRunView(ShotView *sv, const Options *o, ShotMap *map,
                        OverviewMap *om, uint8_t *rgbaOut) {
  static PlayLists pl;
  static Scene3dPlacement placed[PLAY_PLACED_MAX];
  Scene3dView *v = sv->view;
  struct Scene3dEntityState *entities = scene3dViewCamera(v)->entities;
  const bool printing = o->lean != NULL || o->settle != NULL || o->playFight;
  char path[1024];
  size_t stem = strlen(o->out);
  bool ok = true;

  if (stem > 4 && strcmp(o->out + stem - 4, ".png") == 0) stem -= 4;
  if (stem > sizeof path - 16) return false;
  memset(gHitLife, 0, sizeof gHitLife);
  memset(&pl, 0, sizeof pl);
  if (o->life != LIFE_NONE && !lifeFind(o, map, om, placed, PLAY_PLACED_MAX)) {
    return false;
  }
  if (o->life != LIFE_NONE) {
    scene3dEntitiesSetClockIn(entities, gLife.clock);
  } else if (o->lifeAt > 0.0f) {
    scene3dEntitiesSetClockIn(entities, o->lifeAt);
  }
  if (printing) {
    scene3dEntitiesReset();
    scene3dEntitiesSetWallClock(false);
    shotEntitiesDetail(o);
    if (o->lean != NULL) ok = leanGround(om, o->tiles);
    if (o->settle != NULL) ok = settleGround(om, o->tiles);
  }
  /* The camera follows the point each play gives, and not the player's tank
     where the play has it elsewhere. */
  scene3dViewSetFocusFirst(v, true);
  Scene3dViewParts parts = {om, &pl.tanks, &pl.lgms, &pl.bullets, gHeights};
  /* --lead: the --tracks play's first seconds, played and not written. */
  int lead = 0;
  for (int k = 0; ok && o->playTracks && (float)k * o->playStep < o->playLead;
       k++) {
    float t = (float)k * o->playStep;
    pl.lgms = NULL;
    pl.bullets = NULL;
    tracksLists(t, &pl.tanks, pl.self);
    scene3dViewSetFocus(v, pl.self[0], pl.self[1], pl.self[2]);
    scene3dViewSetClock(v, 10.0f + t);
    ok = shotViewFrame(sv, &parts, k == 0 ? 0.0f : o->playStep,
                       k == 0 ? 0.0f : o->playStep) != NULL;
    lead = k + 1;
  }
  int frames = o->play + (o->pauseAt >= 0 ? o->pauseFrames : 0);
  float heldT = 0.0f;
  for (int k = 0; ok && k < frames; k++) {
    /* A frame in which the world stands still draws the play's frame before
       it again with no time passing; the play's frames after go on from
       there. */
    bool still = o->pauseAt >= 0 && k >= o->pauseAt &&
                 k < o->pauseAt + o->pauseFrames;
    int playK = still ? o->pauseAt - 1
                : (o->pauseAt >= 0 && k >= o->pauseAt + o->pauseFrames)
                    ? k - o->pauseFrames
                    : k;
    float t = still ? heldT : (float)(playK + lead) * o->playStep;
    float step = (k == 0 && lead == 0) || still ? 0.0f : o->playStep;
    if (!still) {
      heldT = t;
      bool changed = playListsAt(&pl, o, t, map);
      if (changed) {
        unsigned generation = om->generation + 1u;
        shotFillOverview(om, map, o->allLive, o->liveHalf, o->pillGround);
        om->generation = generation;
      }
    }
    if (o->playPickup && o->pickupHostGiven) {
      /* The square's host colour while the pillbox is on it. */
      static const uint8_t square[1][2] = {{PICKUP_X, PICKUP_Y}};
      scene3dViewSetItemColours(v, square,
                                (const uint8_t (*)[4]) & o->pickupHost,
                                map->item[PICKUP_X][PICKUP_Y] != 0 ? 1 : 0);
    }
    if (o->playBaseDies) {
      static const uint8_t base[1][2] = {{CAPTURE_SQUARE_X, CAPTURE_SQUARE_Y}};
      scene3dViewSetDeadBases(v, base, captureDead(t) ? 1 : 0);
    }
    /* --pill-fire's armour goes down unless --damage holds it. */
    scene3dViewSetPlayerDamage(v,
                               o->damageGiven    ? o->damage
                               : o->playPillFire ? pl.pillDamage
                                                 : NULL,
                               MAX_TANKS);
    scene3dViewSetFocus(v, pl.self[0], pl.self[1], pl.self[2]);
    scene3dViewSetClock(v, 10.0f + t);
    playViewEye(sv, o, pl.self);
    SDL_Texture *tex =
        shotViewFrame(sv, &parts, step, k == 0 || still ? 0.0f : o->playStep);
    ok = tex != NULL;
    if (ok && printing) {
      scene3dEntitiesAdvance(step);
      int count = scene3dEntitiesBuild(placed, PLAY_PLACED_MAX, &pl.tanks,
                                       &pl.lgms, &pl.bullets, om, gHeights);
      if (o->lean != NULL && count > 0 &&
          placed[0].kind == SCENE3D_MODEL_TANK) {
        printf("lean: frame %d tank at %.3f %.3f %.3f pitch %.3f roll %.3f "
               "gun %.3f; ground at the crater's middle %.3f\n",
               k, (double)placed[0].pos[0], (double)placed[0].pos[1],
               (double)placed[0].pos[2], (double)placed[0].pitch,
               (double)placed[0].roll, (double)placed[0].gun,
               (double)scene3dGroundHeightAt(gHeights,
                                             (float)LEAN_CRATER_X + 0.5f,
                                             (float)LEAN_CRATER_Z + 0.5f));
      }
      if (o->settle != NULL && count > 0 &&
          placed[0].kind == SCENE3D_MODEL_TANK) {
        printf("settle: frame %d tank at %.3f %.3f %.4f pitch %.4f roll "
               "%.4f\n",
               k, (double)placed[0].pos[0], (double)placed[0].pos[2],
               (double)placed[0].pos[1], (double)placed[0].pitch,
               (double)placed[0].roll);
      }
      if (o->playFight && k + 1 == frames) {
        int shells = 0, bursts = 0;
        for (int i = 0; i < count && i < PLAY_PLACED_MAX; i++) {
          shells += placed[i].kind == SCENE3D_MODEL_SHELL ? 1 : 0;
          bursts += placed[i].kind == SCENE3D_MODEL_EXPLOSION ? 1 : 0;
        }
        printf("fight: %d shells in the air and %d explosions in the last "
               "frame, %d placements in all\n",
               shells, bursts, count);
      }
    }
    /* A frame before --play-from's is played and not written. */
    if (ok && k >= o->playFrom && k % o->playEvery == 0) {
      playViewEye(sv, o, pl.self);
      tex = shotViewSettle(sv, &parts);
      memcpy(path, o->out, stem);
      snprintf(path + stem, sizeof path - stem, "-%03d.png", k);
      ok = shotViewRead(sv, tex, o, rgbaOut) &&
           stbi_write_png(path, o->width, o->height, 4, rgbaOut,
                          o->width * 4) != 0;
      if (ok && o->playSmokeRun) {
        smokeRunBand(k, pl.self, scene3dViewCamera(v)->viewProj, o->width,
                     o->height);
      }
    }
  }
  /* The picture after the play: the world as the play left it, at --time. */
  scene3dViewSetClock(v, o->time != 0.0f ? o->time : 0.001f);
  return ok && shotViewStill(sv, o, &parts, map, rgbaOut);
}

/* Whether the picture asked for is drawn through the game's view. */
static bool shotThroughView(const Options *o) {
  return o->scene == SCENE_SAMPLE || o->scene == SCENE_PILLS ||
         o->scene == SCENE_MINES || o->scene == SCENE_HERO;
}

/* The hero scene's moment played out in the view, its map whole and live
 * so the sea runs on past where the map scenes stop building and no
 * remembered ground shows at the edge of a wide view. */
static bool heroRunView(ShotView *sv, const Options *o, ShotMap *map,
                        OverviewMap *om, uint8_t *rgbaOut) {
  static struct screenLgmObj lgm[2];
  static struct screenBulletsObj shot[16];
  static screenTanks tanks;
  float self[3];
  gHeights = SDL_calloc(MAP_ARRAY_SIZE, MAP_ARRAY_SIZE);
  if (gHeights == NULL) return false;
  heroMap(map, gHeights);
  shotFillOverview(om, map, true, o->liveHalf, o->pillGround);
  for (int x = 1; x < MAP_ARRAY_SIZE - 1; x++) {
    for (int y = 1; y < MAP_ARRAY_SIZE - 1; y++) {
      om->tile[x][y] = shotTileAt(map, x, y);
      om->flags[x][y] = (uint8_t)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                                  (map->mine[x][y] ? OVERVIEW_F_MINE : 0));
    }
  }
  screenLgm lgms = NULL;
  screenBullets bullets = NULL;
  Scene3dViewParts parts = {om, &tanks, &lgms, &bullets, gHeights};
  for (int k = 0; k <= HERO_STEPS; k++) {
    heroLists((float)k * HERO_STEP, o->heroFire, o->heroBig, &tanks, lgm, shot,
              &lgms, &bullets, self);
    if (shotViewFrame(sv, &parts, k == 0 ? 0.0f : HERO_STEP,
                      k == 0 ? 0.0f : HERO_STEP) == NULL) {
      return false;
    }
  }
  printf("hero: the player's tank at %.2f,%.2f\n", (double)self[0],
         (double)self[1]);
  return shotViewStill(sv, o, &parts, map, rgbaOut);
}

/* A still through the view: the sample map, the pillbox or mine map, a map
 * file or the hero scene, with what stands on them played up to the moment
 * drawn. */
static bool runViewScene(SDL_GPUDevice *device, const Options *o,
                         const uint8_t *sheetPixels, int sheetW, int sheetH,
                         uint8_t *rgbaOut) {
  static ShotMap map;
  static SampleLists lists;
  static screenTanks one;
  /* Zeroed, so the close at the end has nothing to free when the overview
   * could not be allocated and the view was never opened. */
  ShotView sv = {0};
  OverviewMap *om = calloc(1, sizeof *om);
  Options given = *o;
  const bool hero = o->scene == SCENE_HERO;
  bool ok = om != NULL;
  if (hero) {
    /* The hero scene's own camera and light in place of the options'. */
    given.noBeams = true;
    if (!o->lightGiven) {
      given.lightBearing = kHeroShots[o->heroShot].light;
    }
    if (!o->eyeGiven && o->heroShot > 0) {
      const HeroShot *shot = &kHeroShots[o->heroShot];
      given.eye = v3(shot->eye[0], shot->eye[1], shot->eye[2]);
      given.target = v3(shot->target[0], shot->target[1], shot->target[2]);
      given.fov = shot->fov;
      given.eyeGiven = true;
    }
  }
  o = &given;
  ok = ok && shotViewOpen(&sv, device, o, sheetPixels, sheetW, sheetH, hero);
  if (ok && hero) {
    ok = heroRunView(&sv, o, &map, om, rgbaOut);
    goto out;
  }
  if (ok) {
    if (o->map != NULL) {
      ok = shotLoadMap(&map, o->map);
      if (!ok) {
        fprintf(stderr, "Scene3dShot: could not read map %s\n", o->map);
      }
    } else if (o->scene == SCENE_PILLS) {
      shotPillsMap(&map);
    } else if (o->scene == SCENE_MINES) {
      shotMinesMap(&map);
    } else {
      shotSampleMap(&map);
    }
  }
  if (ok) {
    if (o->focusGiven) {
      map.focusX = o->focusX;
      map.focusY = o->focusY;
    }
    shotSetSquares(&map, o->wreck, HALFBUILDING);
    shotSetSquares(&map, o->rubble, RUBBLE);
    shotSetSquares(&map, o->boats, BOAT);
    shotSetSquares(&map, o->craters, CRATER);
    if (o->lean != NULL && strcmp(o->lean, "flat") != 0) leanMap(&map);
    if (o->settle != NULL) settleMap(&map);
    shotSetMines(&map, o->mines);
    if (o->playPickup) {
      /* --pickup's pillbox as it is when the play starts. */
      static screenTanks unused;
      float at[3];
      pickupLists(0.0f, &map, &unused, at, o->pickupOwn,
                  o->pickupHostGiven ? o->pickupHost : NULL);
    }
    ok = shotHeights(o);
  }
  if (ok && o->terrainOut != NULL) shotWriteTerrain(&map, o->terrainOut);
  if (ok && o->tilesOut != NULL) shotWriteTiles(&map, o->tilesOut);
  if (ok) {
    shotFillOverview(om, &map, o->allLive, o->liveHalf, o->pillGround);
    shotUnseen(om, o);
  }
  if (ok && o->play > 0 && o->scene == SCENE_SAMPLE &&
      (o->map == NULL || o->playHits || o->life != LIFE_NONE)) {
    ok = playRunView(&sv, o, &map, om, rgbaOut);
  } else if (ok && o->map == NULL && o->scene == SCENE_SAMPLE) {
    float enemy[2] = {o->enemyX, o->enemyZ};
    sampleListsMake(&lists, (uint8_t)o->heading, map.focusX, map.focusY,
                    o->enemyGiven ? enemy : NULL, o->enemyAngle, o->enemyBoat);
    Scene3dViewParts parts = {om, &lists.moved, &lists.lgms, &lists.bullets,
                              gHeights};
    for (int step = SAMPLE_STEPS; ok && step >= 0; step--) {
      sampleListsAt(&lists, step);
      ok = shotViewFrame(&sv, &parts, SAMPLE_STEP_TIME,
                         step == SAMPLE_STEPS ? 0.0f : SAMPLE_STEP_TIME) !=
           NULL;
    }
    ok = ok && shotViewStill(&sv, o, &parts, &map, rgbaOut);
  } else if (ok) {
    /* The followed tank alone, standing at the focus. */
    memset(&one, 0, sizeof one);
    one.numTanksScreen = 1;
    one.pos[0].mx = (BYTE)map.focusX;
    one.pos[0].my = (BYTE)map.focusY;
    one.pos[0].angle = (BYTE)o->heading;
    one.pos[0].frame = TANK_SELF_2;
    if (o->lifeAt > 0.0f) {
      scene3dEntitiesSetClockIn(scene3dViewCamera(sv.view)->entities,
                                o->lifeAt);
    }
    Scene3dViewParts parts = {om, &one, NULL, NULL, gHeights};
    ok = shotViewStill(&sv, o, &parts, &map, rgbaOut);
  }
out:
  shotViewClose(&sv);
  free(om);
  return ok;
}

/* Draws the model, bird or effect sheet through the drawer itself and
 * leaves the picture in rgbaOut. */
static bool runSheetScene(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                          const Options *o, uint8_t *rgbaOut) {
  MapScene scene;
  Scene3dCamera cam;
  Scene3dGpuFrame frame;
  bool ok = true;

  memset(&scene, 0, sizeof scene);
  memset(&frame, 0, sizeof frame);
  scene3dCameraInit(&cam);
  scene3dCameraSetViewport(&cam, (float)o->width, (float)o->height);
  scene3dCameraSetSlide(&cam, o->slide);
  scene3dCameraSetTopDown(&cam, o->topDown);
  if (o->topAngle > 0.0f) scene3dCameraSetTopPitch(&cam, o->topAngle);
  /* Tanks lean smoothly here, through scene3dEntityModelMatrix. */
  scene3dEntitiesLeanInMatrix(true);
  /* Where things go on the models: the look's points, with where the
     barrel of the tank drawn turns about from that model's gun parts, as
     the game's view gives them. */
  {
    Scene3dFixedPoints points = gLook.points;
    Scene3dMesh tankMesh;
    Scene3dSkinImage tankImage;
    scene3dMeshInit(&tankMesh);
    if (scene3dSkinBuildImage(
            gSkin, &tankMesh, SCENE3D_MODEL_TANK,
            scene3dModelFullParam(SCENE3D_MODEL_TANK, 0, gFullModels),
            shotOwnColour(SCENE3D_MODEL_TANK, kScene3dColourSelf),
            &tankImage) != SCENE3D_SKIN_FAILED) {
      points.gunTurns = scene3dMeshGunPivot(&tankMesh, &points.gunPivotHeight,
                                            &points.gunPivotAhead);
    }
    scene3dMeshFree(&tankMesh);
    {
      float rest = scene3dSkinTopRest(gSkin, gFullModels);
      if (rest > 0.0f) points.topRest = rest;
    }
    scene3dEntitiesSetPoints(&points);
  }
  {
    uint32_t given = 0u;
    int slots;
    /* The skin's trees' colour classes take the look's palette. */
    scene3dSkinSetPalette(gSkin, scene3dLookPalette(&gLook));
    slots = scene3dSkinTreeSlots(gSkin, &given);
    scene3dGroundSetTrees(gLook.trees, slots);
    scene3dEntitiesSetTreesIn(
        NULL, slots, given,
        gLook.trees == SCENE3D_TREES_FIRS ||
            (gLook.trees == SCENE3D_TREES_OWN &&
             gLook.style == SCENE3D_STYLE_MINIATURE));
  }
  if (o->detailGiven) {
    scene3dEntitiesSetDetail(&o->detail);
  } else if (o->quality == SCENE3D_QUALITY_ULTRA) {
    scene3dEntitiesSetQuality(SCENE3D_QUALITY_ULTRA);
  }
  scene3dEntitiesSetStyle(gLook.style);

  if (o->scene == SCENE_MODELS) {
    ok = mapSceneBuildModelSheet(gpu, &scene);
    scene3dCameraUpdate(&cam, 4.2f, 0.0f, 1.6f, 0.0f, 0.0f);
  } else if (o->scene == SCENE_BIRDS) {
    ok = mapSceneBuildBirdSheet(gpu, &scene);
    scene3dCameraUpdate(&cam, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f);
  } else {
    ok = mapSceneBuildEffectSheet(gpu, &scene,
                                  o->detail.effects >= SCENE3D_EFFECTS_FULL);
    scene3dCameraUpdate(&cam, 4.8f, 0.0f, 0.0f, 0.0f, 0.0f);
  }
  if (ok) {
    memcpy(frame.viewProj, cam.viewProj, sizeof frame.viewProj);
    memcpy(frame.cameraPos, cam.eye, sizeof frame.cameraPos);
    if (o->eyeGiven) {
      frameSetCamera(&frame, o->eye, o->target, o->up, o->fov, o->width,
                     o->height);
    }
    mapSceneLook(&frame, o, &cam);
    /* A time of exactly 0 would be the drawer's own clock, and a picture
     * must come out the same every run. */
    frame.time = o->time != 0.0f ? o->time : 0.001f;
    frameSetClouds(&frame, o, &cam);
    frame.quality = o->quality;
    frame.detail = o->detailGiven ? &o->detail : NULL;
    ok = mapSceneDraw(gpu, target, &scene, &frame) &&
         scene3dGpuTargetReadPixels(gpu, target, rgbaOut);
    if (ok && o->frames > 0) {
      /* Reading the picture back waits for the GPU, so each turn is a whole
       * frame. */
      Uint64 began = SDL_GetTicksNS();
      for (int i = 0; ok && i < o->frames; i++) {
        ok = mapSceneDraw(gpu, target, &scene, &frame) &&
             scene3dGpuTargetReadPixels(gpu, target, rgbaOut);
      }
      printf("frame: %.1f ms each over %d frames\n",
             (double)(SDL_GetTicksNS() - began) / 1.0e6 / (double)o->frames,
             o->frames);
    }
    Scene3dGpuStats stats;
    scene3dGpuFrameStats(gpu, &stats);
    printf("scene: %u triangles built, %d models; drawn %u triangles in %d "
           "draws (%d blended, %d with thinned trees), %u triangles in %d "
           "shadow draws, %d draws left out\n",
           (unsigned)scene.triangles, scene.modelCount,
           (unsigned)stats.triangles, stats.draws, stats.blendedDraws,
           stats.thinnedDraws,
           (unsigned)stats.shadowTriangles, stats.shadowDraws, stats.leftOut);
  }
  mapSceneFree(gpu, &scene);
  return ok;
}

/* Draws the scene the way the game will show it: into the off-screen target,
 * which an SDL GPU 2D renderer on the same device then draws as an ordinary
 * texture with 2D drawing over it, all in one frame. Two frames are drawn so
 * the second has to replace the first. Leaves the finished 2D picture in
 * rgbaOut. */
static bool composeThroughRenderer(SDL_GPUDevice *device, Scene3dGpu *gpu,
                                   Scene3dGpuTarget *target,
                                   const ShotScene *scene,
                                   Scene3dGpuFrame *frame, const Options *o,
                                   uint8_t *rgbaOut);

/* ---- through the 2D renderer ---- */

static bool composeThroughRenderer(SDL_GPUDevice *device, Scene3dGpu *gpu,
                                   Scene3dGpuTarget *target,
                                   const ShotScene *scene,
                                   Scene3dGpuFrame *frame, const Options *o,
                                   uint8_t *rgbaOut) {
  bool ok = false;
  SDL_Texture *page = NULL, *wrapped = NULL;
  /* No window: the renderer draws into a texture of its own. */
  SDL_Renderer *renderer = SDL_CreateGPURenderer(device, NULL);
  if (renderer == NULL) {
    return false;
  }
  page = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                           SDL_TEXTUREACCESS_TARGET, o->width, o->height);
  if (page == NULL || !SDL_SetRenderTarget(renderer, page)) {
    goto out;
  }

  /* The same wrapping sdl3DrawWrapGpuTexture does in the game. */
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER,
                         scene3dGpuTargetColourTexture(target));
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER,
                        SDL_PIXELFORMAT_RGBA32);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER,
                        SDL_TEXTUREACCESS_STATIC);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, o->width);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER,
                        o->height);
  wrapped = SDL_CreateTextureWithProperties(renderer, props);
  SDL_DestroyProperties(props);
  if (wrapped == NULL) {
    goto out;
  }
  SDL_SetTextureBlendMode(wrapped, SDL_BLENDMODE_NONE);

  for (int pass = 0; pass < 2; pass++) {
    /* The first frame looks from the north-east; the second is the camera
     * asked for and is the one that must be in the picture. */
    if (pass == 0) {
      frameSetCamera(frame, v3(12.0f, 6.0f, -4.0f), v3(4.0f, 0.0f, 4.0f),
                     v3(0.0f, 1.0f, 0.0f), o->fov, o->width, o->height);
    } else {
      frameSetCamera(frame, o->eye, o->target, o->up, o->fov, o->width,
                     o->height);
    }
    if (!drawScene(gpu, target, scene, frame)) {
      goto out;
    }

    /* A stand-in for the game's frame: a border, the scene inset in it, a
     * panel and some text over the scene. */
    SDL_SetRenderDrawColor(renderer, 90, 60, 20, 255);
    SDL_RenderClear(renderer);
    SDL_FRect inset = {16.0f, 16.0f, (float)o->width - 32.0f,
                       (float)o->height - 32.0f};
    SDL_RenderTexture(renderer, wrapped, NULL, &inset);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 160);
    SDL_FRect panel = {32.0f, 32.0f, 330.0f, 28.0f};
    SDL_RenderFillRect(renderer, &panel);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_RenderDebugText(renderer, 42.0f, 42.0f,
                        "2D renderer drawing over the 3D scene");

    if (pass == 1) {
      SDL_Surface *shot = SDL_RenderReadPixels(renderer, NULL);
      SDL_Surface *rgba =
          shot != NULL ? SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGBA32)
                       : NULL;
      SDL_DestroySurface(shot);
      if (rgba == NULL) {
        goto out;
      }
      for (int y = 0; y < o->height && y < rgba->h; y++) {
        memcpy(rgbaOut + (size_t)y * (size_t)o->width * 4,
               (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
               (size_t)o->width * 4);
      }
      SDL_DestroySurface(rgba);
    }
    SDL_RenderPresent(renderer);
  }
  ok = true;

out:
  SDL_DestroyTexture(wrapped);
  SDL_DestroyTexture(page);
  SDL_DestroyRenderer(renderer);
  return ok;
}

/* ---- self test ---- */

/* Where a world point falls in the picture, in pixels from the top-left. */
static void projectToPixel(const float viewProj[16], Vec3 p, int width,
                           int height, int *px, int *py) {
  float x = viewProj[0] * p.x + viewProj[4] * p.y + viewProj[8] * p.z + viewProj[12];
  float y = viewProj[1] * p.x + viewProj[5] * p.y + viewProj[9] * p.z + viewProj[13];
  float w = viewProj[3] * p.x + viewProj[7] * p.y + viewProj[11] * p.z + viewProj[15];
  *px = (int)((x / w * 0.5f + 0.5f) * (float)width);
  *py = (int)((0.5f - y / w * 0.5f) * (float)height);
}

static bool checkPicture(const uint8_t *rgba, int width, int height,
                         const float viewProj[16], const uint8_t clear[4]) {
  size_t drawn = 0;
  for (size_t i = 0; i < (size_t)width * (size_t)height; i++) {
    if (memcmp(&rgba[i * 4], clear, 3) != 0) {
      drawn++;
    }
  }
  size_t total = (size_t)width * (size_t)height;
  printf("selftest: %zu of %zu pixels drawn\n", drawn, total);
  if (drawn < total / 4) {
    fprintf(stderr, "selftest: the picture is blank or nearly so\n");
    return false;
  }

  int ex, ey, sx, sy;
  projectToPixel(viewProj, kEastBlockTop, width, height, &ex, &ey);
  projectToPixel(viewProj, kSouthBlockTop, width, height, &sx, &sy);
  if (ex <= width / 2 || sy <= height / 2 || ex >= width || sy >= height) {
    fprintf(stderr,
            "selftest: east block at x %d and south block at y %d; east "
            "must be right of centre and south below it\n", ex, sy);
    return false;
  }
  const uint8_t *east = &rgba[((size_t)ey * (size_t)width + (size_t)ex) * 4];
  const uint8_t *south = &rgba[((size_t)sy * (size_t)width + (size_t)sx) * 4];
  printf("selftest: east block pixel (%d,%d) = %u,%u,%u; south block pixel "
         "(%d,%d) = %u,%u,%u\n", ex, ey, east[0], east[1], east[2], sx, sy,
         south[0], south[1], south[2]);
  if (!(east[0] > 120 && east[1] < 90 && east[2] < 90)) {
    fprintf(stderr, "selftest: the east block is not red\n");
    return false;
  }
  if (!(south[2] > 120 && south[0] < 90 && south[1] < 110)) {
    fprintf(stderr, "selftest: the south block is not blue\n");
    return false;
  }
  return true;
}

/* ---- main ---- */

int main(int argc, char **argv) {
  Options o;
  memset(&o, 0, sizeof o);
  if (!parseOptions(argc, argv, &o)) {
    return usage();
  }
  const bool viaView = o.scene != SCENE_BOARD && shotThroughView(&o);
  const char *skinPath = shotSkinPath(&o);
  scene3dLookBuiltIn(&gLook);
  if (skinPath != NULL && !viaView) {
    /* The sheets drawn by the drawer itself read the skin as the game's
       views do, through the skin host: its look, and its models through the
       host's provider. */
    SkinSource *src = skinSourceOpen(skinPath);
    Scene3dSkinProvider provider;
    if (src == NULL || !scene3dSkinHostProvider(skinPath, &provider)) {
      fprintf(stderr, "Scene3dShot: %s does not open as a skin\n", skinPath);
      skinSourceClose(src);
      return 1;
    }
    scene3dSkinHostLookOf(src, &gLook);
    skinSourceClose(src);
    gSkin = scene3dSkinCreate();
    if (gSkin == NULL) {
      fprintf(stderr, "Scene3dShot: no memory for the skin\n");
      return 1;
    }
    scene3dSkinSetProvider(gSkin, &provider);
    scene3dModelSetPalette(scene3dLookPalette(&gLook));
    scene3dEntitiesSetPalette(scene3dLookPalette(&gLook));
    scene3dEntitiesSetLanding(gLook.landing);
    scene3dEntitiesSetWater(gLook.ground.seaDrop, gLook.ground.riverBedDepth);
    /* Its gulls and ducks: only those of its files where it has a 3d folder
     * or a look of its own, as the game's view has them. */
    {
      bool gulls, ducks;
      scene3dSkinWaterBirds(gSkin, !scene3dLookIsBuiltIn(&gLook), &gulls,
                            &ducks);
      scene3dEntitiesSetWaterBirds(gulls, ducks);
      printf("skin: %s, %s%s\n", gulls ? "gulls" : "no gulls",
             ducks ? "ducks" : "no ducks",
             provider.holds3d ? "" : " (no 3d folder)");
    }
    /* Its tank stands on its boat where its skin.ini says the deck is. */
    scene3dSkinSetBoatDeck(gSkin, gLook.points.boatDeck);
  }
  scene3dEntitiesSetAliveOff(gLook.aliveOff | gAliveOff);
  gFullModels = gLook.style == SCENE3D_STYLE_MINIATURE;
  /* The flash, the aerial and the smoke where the skin's models have them,
   * as the game's view puts them. */
  scene3dEntitiesSetPoints(&gLook.points);

  /* This program opens no window, so ask for SDL's off-screen video driver
   * unless the caller chose one. The Vulkan GPU driver still needs a video driver
   * to load the Vulkan library through. Not on Apple systems: SDL's Metal
   * GPU driver takes only a device whose video driver can make Metal views,
   * which the off-screen one cannot, and Cocoa or UIKit opens no window
   * until asked. */
#if !defined(__APPLE__)
  if (SDL_getenv("SDL_VIDEODRIVER") == NULL &&
      SDL_getenv("SDL_VIDEO_DRIVER") == NULL) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
  }
#endif
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      fprintf(stderr, "Scene3dShot: SDL_Init: %s\n", SDL_GetError());
      return 1;
    }
  }

  int exitCode = 1;
  SDL_GPUDevice *device = SDL_CreateGPUDevice(
      SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
          SDL_GPU_SHADERFORMAT_MSL
#if defined(SDL_GPU_SHADERFORMAT_WGSL)
          | SDL_GPU_SHADERFORMAT_WGSL
#endif
      ,
      false, NULL);
  if (device == NULL) {
    fprintf(stderr, "Scene3dShot: no GPU device: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  printf("GPU driver: %s (%s)\n", SDL_GetGPUDeviceDriver(device),
         SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device),
                               SDL_PROP_GPU_DEVICE_NAME_STRING, "?"));

  /* The board and the sheets are drawn by the drawer itself; the rest by
     the view, which makes its own. */
  Scene3dGpu *gpu = viaView ? NULL : scene3dGpuCreate(device, o.msaa);
  Scene3dGpuTarget *target =
      gpu != NULL ? scene3dGpuTargetCreate(gpu, o.width, o.height) : NULL;
  scene3dGpuSetWind(gpu, !o.noWind);

  Scene3dMesh solid = {0}, sheet = {0}, sprite = {0}, shadow = {0};
  Scene3dGpuMesh *solidGpu = NULL, *sheetGpu = NULL, *spriteGpu = NULL,
                 *shadowGpu = NULL;
  Scene3dGpuTexture *sheetTex = NULL, *discTex = NULL;
  uint8_t *pixels = NULL;

  if (target == NULL && !viaView) {
    fprintf(stderr, "Scene3dShot: could not set up the drawer\n");
    goto done;
  }
  if (!viaView) {
    printf("MSAA samples: %d\n", scene3dGpuSamples(gpu));
  }

  /* The tile sheet: the path given, else data/tile.bmp beside the program
   * or under the current directory. */
  int sheetW = 0, sheetH = 0;
  uint8_t *sheetPixels = NULL;
  if (o.tile != NULL) {
    sheetPixels = loadBmpRgba(o.tile, &sheetW, &sheetH);
  } else {
    char path[1024];
    const char *base = SDL_GetBasePath();
    snprintf(path, sizeof path, "%sdata/tile.bmp", base != NULL ? base : "");
    sheetPixels = loadBmpRgba(path, &sheetW, &sheetH);
    if (sheetPixels == NULL) {
      sheetPixels = loadBmpRgba("data/tile.bmp", &sheetW, &sheetH);
    }
  }
  if (sheetPixels == NULL) {
    fprintf(stderr, "Scene3dShot: could not load the tile sheet (%s); pass "
                    "--tile path/to/tile.bmp\n", SDL_GetError());
    goto done;
  }
  if (viaView) {
    pixels = malloc((size_t)o.width * (size_t)o.height * 4);
    if (pixels != NULL &&
        runViewScene(device, &o, sheetPixels, sheetW, sheetH, pixels) &&
        stbi_write_png(o.out, o.width, o.height, 4, pixels, o.width * 4)) {
      printf("wrote %s (%dx%d)\n", o.out, o.width, o.height);
      exitCode = 0;
    } else {
      fprintf(stderr, "Scene3dShot: could not draw or write the picture\n");
    }
    free(sheetPixels);
    goto done;
  }
  if (o.scene != SCENE_BOARD) {
    pixels = malloc((size_t)o.width * (size_t)o.height * 4);
    if (pixels != NULL &&
        runSheetScene(gpu, target, &o, pixels) &&
        stbi_write_png(o.out, o.width, o.height, 4, pixels, o.width * 4)) {
      printf("wrote %s (%dx%d)\n", o.out, o.width, o.height);
      exitCode = 0;
    } else {
      fprintf(stderr, "Scene3dShot: could not draw or write the picture\n");
    }
    free(sheetPixels);
    goto done;
  }
  sheetTex = scene3dGpuTextureCreate(gpu, sheetPixels, sheetW, sheetH, false);
  free(sheetPixels);

  uint8_t disc[32 * 32 * 4];
  makeDiscPixels(disc, 32);
  discTex = scene3dGpuTextureCreate(gpu, disc, 32, 32, false);

  buildSolidMesh(&solid);
  buildSheetMesh(&sheet, sheetW, sheetH);
  buildSpriteMesh(&sprite);
  buildShadowMesh(&shadow);
  solidGpu = scene3dGpuMeshCreate(gpu, &solid);
  sheetGpu = scene3dGpuMeshCreate(gpu, &sheet);
  spriteGpu = scene3dGpuMeshCreate(gpu, &sprite);
  shadowGpu = scene3dGpuMeshCreate(gpu, &shadow);
  if (sheetTex == NULL || discTex == NULL || solidGpu == NULL ||
      sheetGpu == NULL || spriteGpu == NULL || shadowGpu == NULL) {
    fprintf(stderr, "Scene3dShot: could not upload the scene\n");
    goto done;
  }

  ShotScene scene = {solidGpu, sheetGpu, spriteGpu, shadowGpu, sheetTex,
                     discTex};
  Scene3dGpuFrame frame;
  memset(&frame, 0, sizeof frame);
  frameSetCamera(&frame, o.eye, o.target, o.up, o.fov, o.width, o.height);
  /* The sun is in the south-west: light travels east, down and north, so
   * south and west faces are lit and north and east faces are in shade. */
  frame.lightDir[0] = 0.35f;
  frame.lightDir[1] = -0.8f;
  frame.lightDir[2] = -0.5f;
  frame.lightColour[0] = frame.lightColour[1] = frame.lightColour[2] = 0.65f;
  frame.ambient[0] = frame.ambient[1] = frame.ambient[2] = 0.45f;
  static const uint8_t clear[4] = {24, 28, 44, 255};
  for (int i = 0; i < 4; i++) {
    frame.clearColour[i] = (float)clear[i] / 255.0f;
  }
  for (int i = 0; i < 3; i++) {
    frame.fogColour[i] = frame.clearColour[i];
  }
  frame.fogStart = o.fogStart;
  frame.fogEnd = o.fogEnd;
  /* The board draws its own blended shadow and is checked pixel by pixel. */
  /* The board is checked pixel by pixel: it is drawn straight into the
   * picture with nothing behind it. */
  frame.flags |= SCENE3D_FRAME_NO_SHADOWS | SCENE3D_FRAME_NO_SKY |
                 SCENE3D_FRAME_NO_FINISH;
  frame.time = 0.001f;

  pixels = malloc((size_t)o.width * (size_t)o.height * 4);
  if (pixels == NULL) {
    goto done;
  }
  if (o.compose) {
    if (!composeThroughRenderer(device, gpu, target, &scene, &frame, &o,
                                pixels)) {
      fprintf(stderr, "Scene3dShot: could not draw through the 2D renderer: "
                      "%s\n", SDL_GetError());
      goto done;
    }
  } else if (!drawScene(gpu, target, &scene, &frame) ||
             !scene3dGpuTargetReadPixels(gpu, target, pixels)) {
    fprintf(stderr, "Scene3dShot: could not draw the picture or read it "
                    "back\n");
    goto done;
  }
  if (!stbi_write_png(o.out, o.width, o.height, 4, pixels, o.width * 4)) {
    fprintf(stderr, "Scene3dShot: could not write %s\n", o.out);
    goto done;
  }
  printf("wrote %s (%dx%d)\n", o.out, o.width, o.height);

  exitCode = 0;
  if (o.selftest &&
      !checkPicture(pixels, o.width, o.height, frame.viewProj, clear)) {
    exitCode = 1;
  }

done:
  free(pixels);
  meshFree(&solid);
  meshFree(&sheet);
  meshFree(&sprite);
  meshFree(&shadow);
  if (gpu != NULL) {
    scene3dGpuMeshDestroy(gpu, solidGpu);
    scene3dGpuMeshDestroy(gpu, sheetGpu);
    scene3dGpuMeshDestroy(gpu, spriteGpu);
    scene3dGpuMeshDestroy(gpu, shadowGpu);
    scene3dGpuTextureDestroy(gpu, sheetTex);
    scene3dGpuTextureDestroy(gpu, discTex);
    scene3dGpuTargetDestroy(gpu, target);
    for (int i = 0; i < gShotTextureCount; i++) {
      scene3dGpuTextureDestroy(gpu, gShotTextures[i].texture);
      scene3dGpuTextureDestroy(gpu, gShotTextures[i].normal);
      scene3dGpuTextureDestroy(gpu, gShotTextures[i].finish);
    }
    gShotTextureCount = 0;
    scene3dGpuDestroy(gpu);
  }
  SDL_DestroyGPUDevice(device);
  SDL_Quit();
  scene3dSkinDestroy(gSkin);
  return exitCode;
}
