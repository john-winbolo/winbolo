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
 *                [--compose]
 *    Scene3dShot --selftest [--out file.png]
 *
 *  --compose shows the scene the way the game will: an SDL
 *  GPU 2D renderer on the same device draws the off-screen
 *  target as an ordinary texture, with 2D drawing over it,
 *  and the PNG is that renderer's picture.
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

#include "../gui/sdl3/scene3d/scene3d_gpu.h"
#include "../third_party/stb/stb_image_write.h"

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

/* ---- options ---- */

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
  bool        compose;
} Options;

static bool parseVec3(const char *text, Vec3 *out) {
  return sscanf(text, "%f,%f,%f", &out->x, &out->y, &out->z) == 3;
}

static int usage(void) {
  fprintf(stderr,
          "usage: Scene3dShot [--out file.png] [--size WxH]\n"
          "                   [--eye x,y,z] [--target x,y,z] [--up x,y,z]\n"
          "                   [--fov degrees] [--msaa 1|2|4|8]\n"
          "                   [--fog start,end] [--tile path/to/tile.bmp]\n"
          "                   [--compose]\n"
          "       Scene3dShot --selftest [--out file.png]\n");
  return 2;
}

static bool parseOptions(int argc, char **argv, Options *o) {
  o->out = "scene3d_shot.png";
  o->tile = NULL;
  o->width = 960;
  o->height = 720;
  o->eye = v3(4.0f, 7.0f, 13.0f);
  o->target = v3(4.0f, 0.0f, 4.0f);
  o->up = v3(0.0f, 1.0f, 0.0f);
  o->upGiven = false;
  o->fov = 50.0f;
  o->msaa = 4;
  o->fogStart = 0.0f;
  o->fogEnd = 0.0f;
  o->selftest = false;
  o->compose = false;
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
    if (value == NULL) {
      return false;
    }
    i++;
    if (strcmp(arg, "--out") == 0) {
      o->out = value;
    } else if (strcmp(arg, "--tile") == 0) {
      o->tile = value;
    } else if (strcmp(arg, "--size") == 0) {
      if (sscanf(value, "%dx%d", &o->width, &o->height) != 2 ||
          o->width < 16 || o->height < 16 || o->width > 8192 ||
          o->height > 8192) {
        return false;
      }
    } else if (strcmp(arg, "--eye") == 0) {
      if (!parseVec3(value, &o->eye)) return false;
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
    } else if (strcmp(arg, "--fog") == 0) {
      if (sscanf(value, "%f,%f", &o->fogStart, &o->fogEnd) != 2) return false;
    } else {
      return false;
    }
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
  if (!parseOptions(argc, argv, &o)) {
    return usage();
  }

  /* This program opens no window, so ask for SDL's off-screen video driver
   * unless the caller chose one. The Vulkan GPU driver still needs a video driver
   * to load the Vulkan library through. */
  if (SDL_getenv("SDL_VIDEODRIVER") == NULL &&
      SDL_getenv("SDL_VIDEO_DRIVER") == NULL) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
  }
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      fprintf(stderr, "Scene3dShot: SDL_Init: %s\n", SDL_GetError());
      return 1;
    }
  }

  int exitCode = 1;
  SDL_GPUDevice *device = SDL_CreateGPUDevice(
      SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, false, NULL);
  if (device == NULL) {
    fprintf(stderr, "Scene3dShot: no GPU device: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  printf("GPU driver: %s (%s)\n", SDL_GetGPUDeviceDriver(device),
         SDL_GetStringProperty(SDL_GetGPUDeviceProperties(device),
                               SDL_PROP_GPU_DEVICE_NAME_STRING, "?"));

  Scene3dGpu *gpu = scene3dGpuCreate(device, o.msaa);
  Scene3dGpuTarget *target =
      gpu != NULL ? scene3dGpuTargetCreate(gpu, o.width, o.height) : NULL;

  Scene3dMesh solid = {0}, sheet = {0}, sprite = {0}, shadow = {0};
  Scene3dGpuMesh *solidGpu = NULL, *sheetGpu = NULL, *spriteGpu = NULL,
                 *shadowGpu = NULL;
  Scene3dGpuTexture *sheetTex = NULL, *discTex = NULL;
  uint8_t *pixels = NULL;

  if (target == NULL) {
    fprintf(stderr, "Scene3dShot: could not set up the drawer\n");
    goto done;
  }
  printf("MSAA samples: %d\n", scene3dGpuSamples(gpu));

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
    scene3dGpuDestroy(gpu);
  }
  SDL_DestroyGPUDevice(device);
  SDL_Quit();
  return exitCode;
}
