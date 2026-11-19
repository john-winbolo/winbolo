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
 *Name:          Scene3D View
 *Filename:      scene3d_view.c
 *Purpose:
 *  See scene3d_view.h.
 *********************************************************/

#include "scene3d_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "client_sim.h"
#include "overview_types.h"

#include "scene3d_camera.h"
#include "scene3d_entities.h"
#include "scene3d_gpu.h"
#include "scene3d_ground.h"
#include "scene3d_mesh.h"
#include "scene3d_models.h"
#include "scene3d_types.h"

#define VIEW_MSAA            4
#define VIEW_MAX_PLACEMENTS  512
#define VIEW_MAX_MODELS      160
#define VIEW_MAX_LABELS      96
#define VIEW_MAX_BLIPS       32
/* Chunks whose centre is further than this from the point the camera looks
 * at are not drawn. The haze is complete well inside it. */
#define VIEW_DRAW_RADIUS     46.0f
/* Half the diagonal of a chunk, in squares. */
#define VIEW_CHUNK_RADIUS    11.4f
/* How far above the ground a name is anchored, and a pill or base number. */
#define VIEW_NAME_HEIGHT     0.95f
#define VIEW_NUMBER_HEIGHT   0.80f
/* Numbers further than this from the focus are left out. */
#define VIEW_NUMBER_RANGE    24.0f
/* The gunsight's sprite is 17 game pixels wide and placed by its corner. */
#define VIEW_GUNSIGHT_HALF   (8.5f / 16.0f)
#define VIEW_MARKER_LIFT     0.03f
/* The least the eye is kept above the ground under it, and the pitch (radians
 * below the horizon) past which the camera is too near straight down for the
 * ground to reach it. */
#define VIEW_EYE_CLEARANCE      0.6f
#define VIEW_EYE_LIFT_MAX_PITCH 1.2f

typedef struct ViewModel {
  uint8_t         kind;
  uint8_t         param;
  uint8_t         rgba[4];
  Scene3dGpuMesh *mesh;
} ViewModel;

struct Scene3dView {
  SDL_GPUDevice *device;
  SDL_Renderer  *renderer;
  Scene3dGpu    *gpu;

  Scene3dGpuTarget *target;
  SDL_Texture      *targetTex;
  int               targetW, targetH;

  Scene3dGpuTexture *atlasTex;
  Scene3dAtlas       atlas;
  bool               haveAtlas;

  Scene3dGroundSeen *seen;
  uint8_t            dirty[SCENE3D_CHUNK_COUNT];
  Scene3dGpuMesh    *chunk[SCENE3D_CHUNK_COUNT];
  Scene3dMesh        scratch;
  unsigned           syncedGeneration;
  bool               synced;
  int                framesSinceSync;

  ViewModel models[VIEW_MAX_MODELS];
  int       modelCount;

  Scene3dGpuMesh *hoverMesh;
  Scene3dGpuMesh *gunsightMesh;

  Scene3dCamera camera;
  bool          haveFocus;
  float         focusX, focusZ, focusHeading;
  float         lastX, lastZ, lastHeading;
  bool          haveLast;

  int hoverX, hoverY;
  /* The heights the last render used, for picking between renders. They are
   * the snapshot's, so they last as long as the host keeps the snapshot. */
  const uint8_t *lastHeights;
  uint32_t       heightsSum;
  bool           hadHeights;

  Scene3dPlacement placements[VIEW_MAX_PLACEMENTS];
  Scene3dViewLabel labels[VIEW_MAX_LABELS];
  int              labelCount;
  Scene3dViewBlip  blips[VIEW_MAX_BLIPS];
  int              blipCount;

  float statMs;
  int   statChunks;
  int   statModels;
};

/* The ground heights the scene is built, placed and picked against: 256x256
 * bytes, or NULL for a flat map. */
static const uint8_t *viewHeights(const OverviewSnapshot *snap) {
  return overviewSnapshotHeights(snap);
}

/* ---- markers ---- */

static bool markerQuad(Scene3dMesh *m, float x0, float z0, float x1, float z1,
                       const uint8_t rgba[4]) {
  const float p0[3] = {x0, 0.0f, z0};
  const float p1[3] = {x0, 0.0f, z1};
  const float p2[3] = {x1, 0.0f, z1};
  const float p3[3] = {x1, 0.0f, z0};
  return scene3dMeshAddQuad(m, p0, p1, p2, p3, NULL, rgba);
}

/* The outline of one square, lying on y = 0 with its north west corner at the
 * origin. */
static Scene3dGpuMesh *buildHoverMesh(Scene3dGpu *gpu) {
  static const uint8_t colour[4] = {255, 255, 255, 190};
  const float t = 0.07f;
  Scene3dMesh m;
  Scene3dGpuMesh *out;
  scene3dMeshInit(&m);
  markerQuad(&m, 0.0f, 0.0f, 1.0f, t, colour);
  markerQuad(&m, 0.0f, 1.0f - t, 1.0f, 1.0f, colour);
  markerQuad(&m, 0.0f, t, t, 1.0f - t, colour);
  markerQuad(&m, 1.0f - t, t, 1.0f, 1.0f - t, colour);
  out = scene3dGpuMeshCreate(gpu, &m);
  scene3dMeshFree(&m);
  return out;
}

/* A cross with an open middle, centred on the origin on y = 0. */
static Scene3dGpuMesh *buildGunsightMesh(Scene3dGpu *gpu) {
  static const uint8_t colour[4] = {255, 255, 255, 220};
  const float t = 0.035f, inner = 0.12f, outer = 0.5f;
  Scene3dMesh m;
  Scene3dGpuMesh *out;
  scene3dMeshInit(&m);
  markerQuad(&m, -outer, -t, -inner, t, colour);
  markerQuad(&m, inner, -t, outer, t, colour);
  markerQuad(&m, -t, -outer, t, -inner, colour);
  markerQuad(&m, -t, inner, t, outer, colour);
  out = scene3dGpuMeshCreate(gpu, &m);
  scene3dMeshFree(&m);
  return out;
}

/* ---- create and destroy ---- */

static void viewDropTarget(Scene3dView *v) {
  if (v->targetTex != NULL) {
    SDL_DestroyTexture(v->targetTex);
    v->targetTex = NULL;
  }
  if (v->target != NULL) {
    scene3dGpuTargetDestroy(v->gpu, v->target);
    v->target = NULL;
  }
  v->targetW = v->targetH = 0;
}

static void viewDropChunks(Scene3dView *v) {
  for (int i = 0; i < SCENE3D_CHUNK_COUNT; i++) {
    if (v->chunk[i] != NULL) {
      scene3dGpuMeshDestroy(v->gpu, v->chunk[i]);
      v->chunk[i] = NULL;
    }
  }
  memset(v->dirty, 0, sizeof v->dirty);
  scene3dGroundSeenReset(v->seen);
  v->synced = false;
}

Scene3dView *scene3dViewCreate(SDL_GPUDevice *device, SDL_Renderer *renderer) {
  if (device == NULL || renderer == NULL) {
    return NULL;
  }
  Scene3dView *v = calloc(1, sizeof *v);
  if (v == NULL) {
    return NULL;
  }
  v->device = device;
  v->renderer = renderer;
  v->hoverX = v->hoverY = -1;
  v->seen = malloc(sizeof *v->seen);
  v->gpu = scene3dGpuCreate(device, VIEW_MSAA);
  if (v->seen == NULL || v->gpu == NULL) {
    scene3dViewDestroy(v);
    return NULL;
  }
  scene3dGroundSeenReset(v->seen);
  scene3dMeshInit(&v->scratch);
  scene3dCameraInit(&v->camera);
  v->hoverMesh = buildHoverMesh(v->gpu);
  v->gunsightMesh = buildGunsightMesh(v->gpu);
  return v;
}

void scene3dViewDestroy(Scene3dView *v) {
  if (v == NULL) {
    return;
  }
  if (v->gpu != NULL) {
    /* The 2D renderer may still hold drawing that reads the target. */
    SDL_FlushRenderer(v->renderer);
    viewDropTarget(v);
    if (v->seen != NULL) {
      viewDropChunks(v);
    }
    for (int i = 0; i < v->modelCount; i++) {
      scene3dGpuMeshDestroy(v->gpu, v->models[i].mesh);
    }
    if (v->hoverMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->hoverMesh);
    if (v->gunsightMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->gunsightMesh);
    if (v->atlasTex != NULL) scene3dGpuTextureDestroy(v->gpu, v->atlasTex);
    scene3dGpuDestroy(v->gpu);
  }
  scene3dMeshFree(&v->scratch);
  free(v->seen);
  free(v);
}

bool scene3dViewSetTileSheet(Scene3dView *v, const uint8_t *rgba, int width,
                             int height, const int posX[256],
                             const int posY[256], int scale) {
  if (v == NULL || rgba == NULL || width <= 0 || height <= 0 || scale < 1) {
    return false;
  }
  Scene3dGpuTexture *tex =
      scene3dGpuTextureCreate(v->gpu, rgba, width, height, false);
  if (tex == NULL) {
    return false;
  }
  if (v->atlasTex != NULL) {
    scene3dGpuTextureDestroy(v->gpu, v->atlasTex);
  }
  v->atlasTex = tex;

  const float tile = 16.0f * (float)scale;
  memset(&v->atlas, 0, sizeof v->atlas);
  for (int i = 0; i < 256; i++) {
    float x = (float)(posX[i] * scale);
    float y = (float)(posY[i] * scale);
    /* Index 0's place is the sheet's top left, which is also what an index
     * the table has no entry for reads as. Those keep their zero rect when
     * they would fall outside the sheet. */
    if (x + tile > (float)width || y + tile > (float)height) {
      continue;
    }
    v->atlas.tile[i].u0 = (x + 0.5f) / (float)width;
    v->atlas.tile[i].v0 = (y + 0.5f) / (float)height;
    v->atlas.tile[i].u1 = (x + tile - 0.5f) / (float)width;
    v->atlas.tile[i].v1 = (y + tile - 0.5f) / (float)height;
  }
  v->haveAtlas = true;
  viewDropChunks(v);
  return true;
}

void scene3dViewReset(Scene3dView *v) {
  if (v == NULL) {
    return;
  }
  viewDropChunks(v);
  v->lastHeights = NULL;
  v->camera.placed = false;
  v->haveLast = false;
}

void scene3dViewSetSlide(Scene3dView *v, float slide) {
  if (v != NULL) {
    scene3dCameraSetSlide(&v->camera, slide);
  }
}

float scene3dViewSlide(const Scene3dView *v) {
  return v != NULL ? v->camera.slide : 0.0f;
}

void scene3dViewSetFocus(Scene3dView *v, float mapX, float mapY,
                         float heading) {
  if (v == NULL) {
    return;
  }
  v->haveFocus = true;
  v->focusX = mapX;
  v->focusZ = mapY;
  v->focusHeading = heading;
}

void scene3dViewClearFocus(Scene3dView *v) {
  if (v != NULL) {
    v->haveFocus = false;
  }
}

void scene3dViewSetHoverSquare(Scene3dView *v, int mapX, int mapY) {
  if (v == NULL) {
    return;
  }
  if (mapX < 0 || mapY < 0 || mapX >= MAP_ARRAY_SIZE ||
      mapY >= MAP_ARRAY_SIZE) {
    v->hoverX = v->hoverY = -1;
  } else {
    v->hoverX = mapX;
    v->hoverY = mapY;
  }
}

/* ---- the target ---- */

static bool viewEnsureTarget(Scene3dView *v, int width, int height) {
  if (v->target != NULL && v->targetW == width && v->targetH == height) {
    return true;
  }
  /* Anything the 2D renderer has queued against the old picture is handed
   * to the GPU before the picture goes. */
  SDL_FlushRenderer(v->renderer);
  viewDropTarget(v);
  v->target = scene3dGpuTargetCreate(v->gpu, width, height);
  if (v->target == NULL) {
    return false;
  }
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER,
                         scene3dGpuTargetColourTexture(v->target));
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER,
                        SDL_PIXELFORMAT_RGBA32);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER,
                        SDL_TEXTUREACCESS_STATIC);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height);
  v->targetTex = SDL_CreateTextureWithProperties(v->renderer, props);
  SDL_DestroyProperties(props);
  if (v->targetTex == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d view: wrap target: %s",
                 SDL_GetError());
    viewDropTarget(v);
    return false;
  }
  SDL_SetTextureBlendMode(v->targetTex, SDL_BLENDMODE_NONE);
  v->targetW = width;
  v->targetH = height;
  return true;
}

/* ---- models ---- */

static Scene3dGpuMesh *viewModel(Scene3dView *v, uint8_t kind, uint8_t param,
                                 const uint8_t rgba[4]) {
  for (int i = 0; i < v->modelCount; i++) {
    const ViewModel *m = &v->models[i];
    if (m->kind == kind && m->param == param &&
        memcmp(m->rgba, rgba, 4) == 0) {
      return m->mesh;
    }
  }
  if (v->modelCount >= VIEW_MAX_MODELS) {
    return NULL;
  }
  scene3dMeshClear(&v->scratch);
  if (!scene3dModelBuild(&v->scratch, (Scene3dModelKind)kind, param, rgba)) {
    return NULL;
  }
  Scene3dGpuMesh *mesh = scene3dGpuMeshCreate(v->gpu, &v->scratch);
  if (mesh == NULL) {
    return NULL;
  }
  ViewModel *m = &v->models[v->modelCount++];
  m->kind = kind;
  m->param = param;
  memcpy(m->rgba, rgba, 4);
  m->mesh = mesh;
  return mesh;
}

/* ---- the ground ---- */

/* A sum over the heights that changes when they do. */
static uint32_t viewHeightsSum(const uint8_t *heights) {
  uint32_t sum = 2166136261u;
  if (heights != NULL) {
    for (int i = 0; i < MAP_ARRAY_SIZE * MAP_ARRAY_SIZE; i++) {
      sum = (sum ^ heights[i]) * 16777619u;
    }
  }
  return sum;
}

static void viewSyncGround(Scene3dView *v, const OverviewMap *om,
                           const uint8_t *heights) {
  /* The generation says when the memory changed. It restarts with a new
   * round and can then repeat a value already seen, so the comparison is
   * also made every so often regardless. */
  v->framesSinceSync++;
  if (v->synced && om->generation == v->syncedGeneration &&
      v->framesSinceSync < 30) {
    return;
  }
  /* The ground sync compares tiles, and the heights under them can differ
   * from one map to the next with the tiles alike: every chunk is built
   * again when they do. */
  uint32_t sum = viewHeightsSum(heights);
  if (v->synced && (sum != v->heightsSum || (heights != NULL) != v->hadHeights)) {
    viewDropChunks(v);
  }
  v->heightsSum = sum;
  v->hadHeights = heights != NULL;
  scene3dGroundSync(v->seen, om, v->dirty);
  v->syncedGeneration = om->generation;
  v->synced = true;
  v->framesSinceSync = 0;
}

/* Builds the chunk if it is waiting to be, and says whether there is
 * anything of it to draw. */
static bool viewChunkReady(Scene3dView *v, const OverviewMap *om,
                           const uint8_t *heights, int cx, int cy) {
  int index = SCENE3D_CHUNK_INDEX(cx, cy);
  if (v->dirty[index]) {
    scene3dMeshClear(&v->scratch);
    if (scene3dGroundBuildChunk(&v->scratch, om,
                                v->haveAtlas ? &v->atlas : NULL, heights, cx,
                                cy)) {
      if (v->chunk[index] == NULL) {
        v->chunk[index] = scene3dGpuMeshCreate(v->gpu, &v->scratch);
      } else {
        scene3dGpuMeshUpdate(v->gpu, v->chunk[index], &v->scratch);
      }
      v->dirty[index] = 0;
    }
  }
  return v->chunk[index] != NULL;
}

/* ---- the camera ---- */

/* Raises the chase camera's eye where a hill behind the tank would otherwise
 * put it under the ground, and works the matrices out again from there. */
static void viewLiftEye(Scene3dCamera *cam, const uint8_t *heights) {
  static const float up[3] = {0.0f, 1.0f, 0.0f};
  if (heights == NULL || cam->pitch > VIEW_EYE_LIFT_MAX_PITCH) {
    return;
  }
  float floor = scene3dGroundHeightAt(heights, cam->eye[0], cam->eye[2]) +
                VIEW_EYE_CLEARANCE;
  if (cam->eye[1] >= floor) {
    return;
  }
  cam->eye[1] = floor;
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

static void viewMoveCamera(Scene3dView *v, const OverviewSnapshot *snap,
                           const OverviewMap *om, const uint8_t *heights,
                           const Scene3dPlacement *self, float dt) {
  float x, z, heading;
  float cx = 0.0f, cy = 0.0f;

  heading = v->haveLast ? v->lastHeading : 0.0f;
  if (overviewSnapshotInItemView(snap)) {
    int ix = 0, iy = 0;
    overviewSnapshotItemViewSquare(snap, &ix, &iy);
    x = (float)ix + 0.5f;
    z = (float)iy + 0.5f;
  } else if (self != NULL) {
    x = self->pos[0];
    z = self->pos[2];
    heading = self->heading;
  } else if (v->haveFocus) {
    x = v->focusX;
    z = v->focusZ;
    heading = v->focusHeading;
  } else if (v->haveLast) {
    x = v->lastX;
    z = v->lastZ;
  } else if (overviewSnapshotWindowCentre(snap, &cx, &cy)) {
    x = cx;
    z = cy;
  } else if (om != NULL && om->haveLastTank) {
    x = (float)om->lastTankMX + 0.5f;
    z = (float)om->lastTankMY + 0.5f;
  } else {
    x = z = (float)MAP_ARRAY_SIZE * 0.5f;
  }
  v->lastX = x;
  v->lastZ = z;
  v->lastHeading = heading;
  v->haveLast = true;
  scene3dCameraUpdate(&v->camera, x, scene3dGroundHeightAt(heights, x, z), z,
                      heading, dt);
  viewLiftEye(&v->camera, heights);
}

/* ---- labels and the radar ---- */

static void viewAddLabel(Scene3dView *v, const float world[3], uint8_t kind,
                         const uint8_t rgba[4], const char *text) {
  float sx = 0.0f, sy = 0.0f;
  if (v->labelCount >= VIEW_MAX_LABELS || text == NULL || text[0] == '\0') {
    return;
  }
  if (!scene3dCameraWorldToScreen(&v->camera, world, &sx, &sy)) {
    return;
  }
  if (sx < 0.0f || sy < 0.0f || sx > v->camera.viewW || sy > v->camera.viewH) {
    return;
  }
  Scene3dViewLabel *l = &v->labels[v->labelCount++];
  l->x = sx;
  l->y = sy;
  l->kind = kind;
  memcpy(l->rgba, rgba, 4);
  snprintf(l->text, sizeof l->text, "%s", text);
}

static void viewAddBlip(Scene3dView *v, const Scene3dPlacement *p) {
  if (v->blipCount >= VIEW_MAX_BLIPS) {
    return;
  }
  float dx = p->pos[0] - v->camera.focus[0];
  float dz = p->pos[2] - v->camera.focus[2];
  if (fabsf(dx) > SCENE3D_VIEW_RADAR_RANGE ||
      fabsf(dz) > SCENE3D_VIEW_RADAR_RANGE) {
    return;
  }
  float cy = cosf(v->camera.yaw), sy = sinf(v->camera.yaw);
  Scene3dViewBlip *b = &v->blips[v->blipCount++];
  b->right = dx * cy + dz * sy;
  b->ahead = dx * sy - dz * cy;
  memcpy(b->rgba, p->rgba, 4);
  b->self = (p->flags & SCENE3D_ENT_SELF) != 0;
}

static void viewItemLabels(Scene3dView *v, const OverviewSnapshot *snap,
                           const OverviewMap *om, const uint8_t *heights) {
  static const uint8_t white[4] = {255, 255, 255, 255};
  int count = overviewSnapshotItemLabelCount(snap);
  const OverviewItemLabel *items = overviewSnapshotItemLabels(snap);
  for (int i = 0; i < count && items != NULL; i++) {
    const OverviewItemLabel *l = &items[i];
    if ((om->flags[l->mapX][l->mapY] & OVERVIEW_F_LIVE) == 0) {
      continue;
    }
    Scene3dGroundKind kind = scene3dGroundKindOfTile(om->tile[l->mapX][l->mapY]);
    if (kind != (l->isBase ? SCENE3D_GROUND_BASE : SCENE3D_GROUND_PILL)) {
      continue;
    }
    float world[3];
    world[0] = (float)l->mapX + 0.5f;
    world[2] = (float)l->mapY + 0.5f;
    float dx = world[0] - v->camera.focus[0];
    float dz = world[2] - v->camera.focus[2];
    if (dx * dx + dz * dz > VIEW_NUMBER_RANGE * VIEW_NUMBER_RANGE) {
      continue;
    }
    world[1] = scene3dGroundHeightAt(heights, world[0], world[2]) +
               VIEW_NUMBER_HEIGHT;
    char text[8];
    snprintf(text, sizeof text, "%d", (int)l->number);
    viewAddLabel(v, world, l->isBase ? SCENE3D_LABEL_BASE : SCENE3D_LABEL_PILL,
                 white, text);
  }
}

/* How high above the ground the top of a square's own building is, so a
 * marker on the square lies on the roof and not inside the walls. */
static float viewSquareTop(const OverviewMap *om, int mx, int my) {
  switch (scene3dGroundKindOfTile(om->tile[mx][my])) {
    case SCENE3D_GROUND_BUILDING:
      return SCENE3D_WALL_HEIGHT;
    case SCENE3D_GROUND_HALF_BUILDING:
      return SCENE3D_HALF_WALL_HEIGHT;
    default:
      return 0.0f;
  }
}

/* ---- one frame ---- */

static void viewFrameSetup(const Scene3dView *v, Scene3dGpuFrame *frame) {
  static const float sky[3] = {0.47f, 0.56f, 0.66f};
  const Scene3dCamera *cam = &v->camera;
  memset(frame, 0, sizeof *frame);
  memcpy(frame->viewProj, cam->viewProj, sizeof frame->viewProj);
  memcpy(frame->cameraPos, cam->eye, sizeof frame->cameraPos);
  /* The sun is in the south west: light travels east, down and north. */
  frame->lightDir[0] = 0.35f;
  frame->lightDir[1] = -0.8f;
  frame->lightDir[2] = -0.5f;
  for (int i = 0; i < 3; i++) {
    frame->lightColour[i] = 0.60f;
    frame->ambient[i] = 0.50f;
    frame->clearColour[i] = sky[i];
    frame->fogColour[i] = sky[i];
  }
  frame->clearColour[3] = 1.0f;
  /* Measured from the eye, so it is pushed out by the eye's own distance
   * from what it looks at: the chase view hazes over within a few tens of
   * squares, and from straight above nothing in the picture is hazed. */
  frame->fogStart = cam->distance + 13.0f + 12.0f * cam->slide;
  frame->fogEnd = cam->distance + 30.0f + 30.0f * cam->slide;
}

static void viewDrawMarker(Scene3dView *v, const Scene3dGpuMesh *mesh, float x,
                           float y, float z) {
  Scene3dGpuDraw draw;
  if (mesh == NULL) {
    return;
  }
  memset(&draw, 0, sizeof draw);
  draw.mesh = mesh;
  scene3dMatModel(draw.model, x, y, z, 0.0f, 1.0f);
  draw.flags = SCENE3D_DRAW_BLEND | SCENE3D_DRAW_TWO_SIDED;
  scene3dGpuFrameDraw(v->gpu, &draw);
}

SDL_Texture *scene3dViewRender(Scene3dView *v, const OverviewSnapshot *snap,
                               int width, int height, float dt) {
  if (v == NULL || width < 1 || height < 1) {
    return NULL;
  }
  Uint64 startNs = SDL_GetTicksNS();
  if (!viewEnsureTarget(v, width, height)) {
    return NULL;
  }

  const OverviewMap *om = overviewSnapshotMap(snap);
  const uint8_t *heights = viewHeights(snap);
  v->lastHeights = heights;
  bool blackout = overviewSnapshotBlackout(snap);

  v->labelCount = 0;
  v->blipCount = 0;
  v->statChunks = 0;
  v->statModels = 0;

  int total = 0;
  if (om != NULL && !blackout) {
    total = scene3dEntitiesBuild(v->placements, VIEW_MAX_PLACEMENTS,
                                 overviewSnapshotTanks(snap),
                                 overviewSnapshotLgms(snap),
                                 overviewSnapshotBullets(snap), om, heights);
    if (total > VIEW_MAX_PLACEMENTS) {
      total = VIEW_MAX_PLACEMENTS;
    }
  }
  const Scene3dPlacement *self = NULL;
  for (int i = 0; i < total; i++) {
    if (v->placements[i].flags & SCENE3D_ENT_SELF) {
      self = &v->placements[i];
      break;
    }
  }

  scene3dCameraSetViewport(&v->camera, (float)width, (float)height);
  viewMoveCamera(v, snap, om, heights, self, dt);

  Scene3dGpuFrame frame;
  viewFrameSetup(v, &frame);
  if (!scene3dGpuFrameBegin(v->gpu, v->target, &frame)) {
    return NULL;
  }

  if (om != NULL && !blackout) {
    const Scene3dCamera *cam = &v->camera;
    float forward[3];
    for (int c = 0; c < 3; c++) {
      forward[c] = (cam->target[c] - cam->eye[c]) / cam->distance;
    }

    viewSyncGround(v, om, heights);
    Scene3dGpuDraw draw;
    memset(&draw, 0, sizeof draw);
    scene3dMatIdentity(draw.model);
    draw.texture = v->atlasTex;
    for (int cy = 0; cy < SCENE3D_CHUNKS_ACROSS; cy++) {
      for (int cx = 0; cx < SCENE3D_CHUNKS_ACROSS; cx++) {
        float mx = ((float)cx + 0.5f) * SCENE3D_CHUNK_SQUARES;
        float mz = ((float)cy + 0.5f) * SCENE3D_CHUNK_SQUARES;
        float dx = mx - cam->target[0], dz = mz - cam->target[2];
        float reach = VIEW_DRAW_RADIUS + VIEW_CHUNK_RADIUS;
        if (dx * dx + dz * dz > reach * reach) {
          continue;
        }
        /* Behind the eye by more than its own size: none of it shows. */
        float along = (mx - cam->eye[0]) * forward[0] +
                      (0.0f - cam->eye[1]) * forward[1] +
                      (mz - cam->eye[2]) * forward[2];
        if (along < -VIEW_CHUNK_RADIUS) {
          continue;
        }
        if (!viewChunkReady(v, om, heights, cx, cy)) {
          continue;
        }
        draw.mesh = v->chunk[SCENE3D_CHUNK_INDEX(cx, cy)];
        scene3dGpuFrameDraw(v->gpu, &draw);
        v->statChunks++;
      }
    }

    for (int i = 0; i < total; i++) {
      const Scene3dPlacement *p = &v->placements[i];
      Scene3dGpuMesh *mesh = viewModel(v, p->kind, p->param, p->rgba);
      if (mesh == NULL) {
        continue;
      }
      memset(&draw, 0, sizeof draw);
      draw.mesh = mesh;
      scene3dMatModel(draw.model, p->pos[0], p->pos[1], p->pos[2], p->heading,
                      1.0f);
      scene3dGpuFrameDraw(v->gpu, &draw);
      v->statModels++;

      bool tank = p->kind == SCENE3D_MODEL_TANK ||
                  p->kind == SCENE3D_MODEL_TANK_BOAT;
      if (tank) {
        viewAddBlip(v, p);
        if (!(p->flags & SCENE3D_ENT_SELF)) {
          float world[3] = {p->pos[0], p->pos[1] + VIEW_NAME_HEIGHT, p->pos[2]};
          viewAddLabel(v, world, SCENE3D_LABEL_TANK, p->rgba, p->name);
        }
      }
    }
    viewItemLabels(v, snap, om, heights);

    BYTE gx = 0, gy = 0, gpx = 0, gpy = 0;
    if (self != NULL &&
        overviewSnapshotGunsight(snap, &gx, &gy, &gpx, &gpy)) {
      float x = (float)gx + (float)gpx / 16.0f + VIEW_GUNSIGHT_HALF;
      float z = (float)gy + (float)gpy / 16.0f + VIEW_GUNSIGHT_HALF;
      float top = 0.0f;
      int sx = (int)x, sz = (int)z;
      if (sx >= 0 && sz >= 0 && sx < MAP_ARRAY_SIZE && sz < MAP_ARRAY_SIZE) {
        top = viewSquareTop(om, sx, sz);
      }
      viewDrawMarker(v, v->gunsightMesh, x,
                     scene3dGroundHeightAt(heights, x, z) + top +
                         VIEW_MARKER_LIFT,
                     z);
    }
    if (v->hoverX >= 0) {
      float x = (float)v->hoverX, z = (float)v->hoverY;
      viewDrawMarker(v, v->hoverMesh, x,
                     scene3dGroundHeightAt(heights, x + 0.5f, z + 0.5f) +
                         viewSquareTop(om, v->hoverX, v->hoverY) +
                         VIEW_MARKER_LIFT,
                     z);
    }
  }

  if (!scene3dGpuFrameEnd(v->gpu)) {
    return NULL;
  }
  v->statMs = (float)(SDL_GetTicksNS() - startNs) / 1.0e6f;
  return v->targetTex;
}

const Scene3dCamera *scene3dViewCamera(const Scene3dView *v) {
  return v != NULL ? &v->camera : NULL;
}

bool scene3dViewPickSquare(const Scene3dView *v, float px, float py,
                           int *mapX, int *mapY) {
  if (v == NULL || !v->camera.placed) {
    return false;
  }
  return scene3dCameraPickGround(&v->camera, px, py, v->lastHeights, NULL,
                                 mapX, mapY);
}

int scene3dViewLabelCount(const Scene3dView *v) {
  return v != NULL ? v->labelCount : 0;
}

const Scene3dViewLabel *scene3dViewLabels(const Scene3dView *v) {
  return v != NULL ? v->labels : NULL;
}

int scene3dViewBlipCount(const Scene3dView *v) {
  return v != NULL ? v->blipCount : 0;
}

const Scene3dViewBlip *scene3dViewBlips(const Scene3dView *v) {
  return v != NULL ? v->blips : NULL;
}

void scene3dViewStats(const Scene3dView *v, float *renderMs, int *chunksDrawn,
                      int *modelsDrawn) {
  if (renderMs != NULL) *renderMs = v != NULL ? v->statMs : 0.0f;
  if (chunksDrawn != NULL) *chunksDrawn = v != NULL ? v->statChunks : 0;
  if (modelsDrawn != NULL) *modelsDrawn = v != NULL ? v->statModels : 0;
}
