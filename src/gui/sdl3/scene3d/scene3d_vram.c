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
 *Name:          Scene3D Video Memory
 *Filename:      scene3d_vram.c
 *Purpose:
 *  See scene3d_vram.h.
 *********************************************************/

#include "scene3d_vram.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

/* What is counted for each live resource, in an open-addressed table keyed
 * by the resource's handle. A removed entry leaves a marker behind so the
 * entries past it are still found. */
typedef struct VramEntry {
  const void *handle; /* NULL: empty; VRAM_GONE: removed */
  uint64_t    bytes;
  uint8_t     kind;
} VramEntry;

#define VRAM_GONE ((const void *)&s_gone)
#define VRAM_FIRST_SLOTS 256u

static const char   s_gone = 0;
static SDL_SpinLock s_lock = 0;
static VramEntry   *s_table = NULL;
static uint32_t     s_slots = 0;  /* a power of two, or 0 */
static uint32_t     s_used = 0;   /* live entries */
static uint32_t     s_marked = 0; /* VRAM_GONE entries */
static Scene3dVramFigures s_figures;

int scene3dVramSampleNumber(SDL_GPUSampleCount samples) {
  switch (samples) {
    case SDL_GPU_SAMPLECOUNT_2: return 2;
    case SDL_GPU_SAMPLECOUNT_4: return 4;
    case SDL_GPU_SAMPLECOUNT_8: return 8;
    default:                    return 1;
  }
}

uint32_t scene3dVramFormatBlock(SDL_GPUTextureFormat format, uint32_t *blockW,
                                uint32_t *blockH) {
  uint32_t w, h;
  if (blockW == NULL) blockW = &w;
  if (blockH == NULL) blockH = &h;
  *blockW = 1;
  *blockH = 1;
  switch (format) {
    case SDL_GPU_TEXTUREFORMAT_A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R8_UINT:
    case SDL_GPU_TEXTUREFORMAT_R8_INT:
      return 1;
    case SDL_GPU_TEXTUREFORMAT_R8G8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R16_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B5G6R5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B5G5R5A1_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B4G4R4A4_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R8G8_UINT:
    case SDL_GPU_TEXTUREFORMAT_R16_UINT:
    case SDL_GPU_TEXTUREFORMAT_R8G8_INT:
    case SDL_GPU_TEXTUREFORMAT_R16_INT:
    case SDL_GPU_TEXTUREFORMAT_D16_UNORM:
      return 2;
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R32_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UINT:
    case SDL_GPU_TEXTUREFORMAT_R16G16_UINT:
    case SDL_GPU_TEXTUREFORMAT_R32_UINT:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_INT:
    case SDL_GPU_TEXTUREFORMAT_R16G16_INT:
    case SDL_GPU_TEXTUREFORMAT_R32_INT:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
    /* 24 bits of depth are kept in 32 on Direct3D 12, Vulkan and Metal
     * alike; with stencil, its 8 bits fill the rest. How a driver lays
     * depth out is its own choice: these are the usual sizes. */
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM:
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT:
      return 4;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_SNORM:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT:
    case SDL_GPU_TEXTUREFORMAT_R32G32_UINT:
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_INT:
    case SDL_GPU_TEXTUREFORMAT_R32G32_INT:
    /* 32-bit depth with stencil is 64 bits a pixel on Direct3D 12
     * (D32_FLOAT_S8X24_UINT) and usually on Vulkan and Metal; SDL's own
     * table says 5. */
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT:
      return 8;
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_UINT:
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_INT:
      return 16;
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM:
      *blockW = 4; *blockH = 4; return 8;
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM:
    case SDL_GPU_TEXTUREFORMAT_BC6H_RGB_FLOAT:
    case SDL_GPU_TEXTUREFORMAT_BC6H_RGB_UFLOAT:
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM_SRGB:
      *blockW = 4; *blockH = 4; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_4x4_FLOAT:
      *blockW = 4; *blockH = 4; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x4_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x4_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x4_FLOAT:
      *blockW = 5; *blockH = 4; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_5x5_FLOAT:
      *blockW = 5; *blockH = 5; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x5_FLOAT:
      *blockW = 6; *blockH = 5; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x6_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x6_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_6x6_FLOAT:
      *blockW = 6; *blockH = 6; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x5_FLOAT:
      *blockW = 8; *blockH = 5; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x6_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x6_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x6_FLOAT:
      *blockW = 8; *blockH = 6; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x8_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_8x8_FLOAT:
      *blockW = 8; *blockH = 8; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x5_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x5_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x5_FLOAT:
      *blockW = 10; *blockH = 5; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x6_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x6_FLOAT:
      *blockW = 10; *blockH = 6; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x8_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x8_FLOAT:
      *blockW = 10; *blockH = 8; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x10_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x10_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_10x10_FLOAT:
      *blockW = 10; *blockH = 10; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x10_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x10_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x10_FLOAT:
      *blockW = 12; *blockH = 10; return 16;
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x12_UNORM:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x12_UNORM_SRGB:
    case SDL_GPU_TEXTUREFORMAT_ASTC_12x12_FLOAT:
      *blockW = 12; *blockH = 12; return 16;
    default:
      return 0;
  }
}

uint64_t scene3dVramTextureBytes(SDL_GPUTextureType type,
                                 SDL_GPUTextureFormat format, Uint32 width,
                                 Uint32 height, Uint32 layersOrDepth,
                                 Uint32 levels, SDL_GPUSampleCount samples) {
  uint64_t total = 0;
  uint32_t blockW, blockH;
  const bool volume = type == SDL_GPU_TEXTURETYPE_3D;
  const uint32_t blockBytes = scene3dVramFormatBlock(format, &blockW, &blockH);
  if (width == 0 || height == 0 || blockBytes == 0) return 0;
  if (layersOrDepth == 0) layersOrDepth = 1;
  if (levels == 0) levels = 1;
  for (Uint32 level = 0; level < levels && level < 32; level++) {
    Uint32 w = width >> level, h = height >> level;
    Uint32 d = volume ? layersOrDepth >> level : 1;
    if (w == 0) w = 1;
    if (h == 0) h = 1;
    if (d == 0) d = 1;
    total += (uint64_t)((w + blockW - 1) / blockW) *
             (uint64_t)((h + blockH - 1) / blockH) * blockBytes * d;
  }
  if (!volume) total *= layersOrDepth;
  return total * (uint64_t)scene3dVramSampleNumber(samples);
}

uint64_t scene3dVramTextureInfoBytes(const SDL_GPUTextureCreateInfo *info) {
  if (info == NULL) return 0;
  return scene3dVramTextureBytes(info->type, info->format, info->width,
                                 info->height, info->layer_count_or_depth,
                                 info->num_levels, info->sample_count);
}

static uint32_t vramHash(const void *handle) {
  uint64_t k = (uint64_t)(uintptr_t)handle;
  k ^= k >> 33;
  k *= 0xff51afd7ed558ccdull;
  k ^= k >> 33;
  return (uint32_t)k;
}

/* The slot that holds handle, or where it would go: the first removed
 * slot on its run, else the empty one that ends the run. The caller holds
 * the lock and has made sure the table has an empty slot. */
static VramEntry *vramFind(const void *handle, bool *found) {
  uint32_t mask = s_slots - 1u;
  uint32_t i = vramHash(handle) & mask;
  VramEntry *reuse = NULL;
  *found = false;
  for (;;) {
    VramEntry *e = &s_table[i];
    if (e->handle == NULL) return reuse != NULL ? reuse : e;
    if (e->handle == VRAM_GONE) {
      if (reuse == NULL) reuse = e;
    } else if (e->handle == handle) {
      *found = true;
      return e;
    }
    i = (i + 1u) & mask;
  }
}

/* Whether the table has room for one more entry and stays under half full
 * of live and removed entries together. The caller holds the lock. */
static bool vramHasRoom(void) {
  return s_slots != 0 && (s_used + s_marked + 1u) * 2u <= s_slots;
}

/* The size the table is made again at when it has no room: one the live
 * entries fill no more than a quarter of. The caller holds the lock. */
static uint32_t vramWantSlots(void) {
  uint32_t slots = VRAM_FIRST_SLOTS;
  while ((s_used + 1u) * 4u > slots) slots *= 2u;
  return slots;
}

/* Moves the live entries into table, a zeroed one of slots entries, leaving
 * the removed ones out, and hands back the old table for the caller to free
 * once it has let go of the lock. The caller holds the lock. */
static VramEntry *vramRehash(VramEntry *table, uint32_t slots) {
  VramEntry *old = s_table;
  uint32_t oldSlots = s_slots;
  s_table = table;
  s_slots = slots;
  s_marked = 0;
  for (uint32_t i = 0; i < oldSlots; i++) {
    if (old[i].handle != NULL && old[i].handle != VRAM_GONE) {
      bool found;
      *vramFind(old[i].handle, &found) = old[i];
    }
  }
  return old;
}

static void vramTake(const VramEntry *e) {
  s_figures.bytes[e->kind] -= e->bytes;
  s_figures.count[e->kind]--;
  s_figures.total -= e->bytes;
}

void scene3dVramAdd(const void *handle, Scene3dVramKind kind, uint64_t bytes) {
  if (handle == NULL || handle == VRAM_GONE) return;
  if ((int)kind < 0 || kind >= SCENE3D_VRAM_KINDS) kind = SCENE3D_VRAM_OTHER;
  /* A bigger table is allocated with the lock let go, and the lock taken
   * again to see whether it is still needed: another thread may have grown
   * the table, or added entries enough that this one is now too small. A
   * table that is not used is freed after the lock is let go. */
  VramEntry *spare = NULL;
  uint32_t spareSlots = 0;
  VramEntry *old = NULL;
  bool room;
  SDL_LockSpinlock(&s_lock);
  for (;;) {
    room = vramHasRoom();
    if (room) break;
    uint32_t want = vramWantSlots();
    if (spare != NULL && spareSlots >= want) {
      old = vramRehash(spare, spareSlots);
      spare = NULL;
      room = true;
      break;
    }
    SDL_UnlockSpinlock(&s_lock);
    free(spare);
    spare = calloc(want, sizeof *spare);
    spareSlots = want;
    SDL_LockSpinlock(&s_lock);
    if (spare == NULL) {
      /* The entry goes uncounted, unless another thread made room. */
      room = vramHasRoom();
      break;
    }
  }
  if (room) {
    bool found;
    VramEntry *e = vramFind(handle, &found);
    if (found) {
      vramTake(e);
    } else {
      if (e->handle == VRAM_GONE) s_marked--;
      s_used++;
    }
    e->handle = handle;
    e->bytes = bytes;
    e->kind = (uint8_t)kind;
    s_figures.bytes[kind] += bytes;
    s_figures.count[kind]++;
    s_figures.total += bytes;
    if (s_figures.total > s_figures.peak) s_figures.peak = s_figures.total;
    if (s_figures.total > s_figures.markPeak) {
      s_figures.markPeak = s_figures.total;
    }
  }
  SDL_UnlockSpinlock(&s_lock);
  free(spare);
  free(old);
}

void scene3dVramRemove(const void *handle) {
  if (handle == NULL || handle == VRAM_GONE) return;
  SDL_LockSpinlock(&s_lock);
  if (s_slots != 0) {
    bool found;
    VramEntry *e = vramFind(handle, &found);
    if (found) {
      vramTake(e);
      e->handle = VRAM_GONE;
      e->bytes = 0;
      s_used--;
      s_marked++;
    }
  }
  SDL_UnlockSpinlock(&s_lock);
}

void scene3dVramGet(Scene3dVramFigures *out) {
  if (out == NULL) return;
  SDL_LockSpinlock(&s_lock);
  *out = s_figures;
  SDL_UnlockSpinlock(&s_lock);
}

bool scene3dVramShown(const Scene3dVramFigures *f) {
  return f != NULL && (f->total > 0 || f->peak > 0);
}

void scene3dVramMark(void) {
  SDL_LockSpinlock(&s_lock);
  s_figures.markPeak = s_figures.total;
  SDL_UnlockSpinlock(&s_lock);
}

void scene3dVramClear(void) {
  VramEntry *old;
  SDL_LockSpinlock(&s_lock);
  old = s_table;
  s_table = NULL;
  s_slots = s_used = s_marked = 0;
  memset(&s_figures, 0, sizeof s_figures);
  SDL_UnlockSpinlock(&s_lock);
  free(old);
}

const char *scene3dVramKindName(Scene3dVramKind kind) {
  switch (kind) {
    case SCENE3D_VRAM_GROUND:  return "ground";
    case SCENE3D_VRAM_MODELS:  return "models";
    case SCENE3D_VRAM_SKIN:    return "skin images";
    case SCENE3D_VRAM_SHADOW:  return "shadow maps";
    case SCENE3D_VRAM_TARGETS: return "render targets";
    case SCENE3D_VRAM_EFFECTS: return "effects";
    case SCENE3D_VRAM_UPLOADS: return "uploads";
    default:                   return "other";
  }
}

SDL_GPUTexture *scene3dVramCreateTexture(SDL_GPUDevice *device,
                                         const SDL_GPUTextureCreateInfo *info,
                                         Scene3dVramKind kind) {
  SDL_GPUTexture *texture = SDL_CreateGPUTexture(device, info);
  scene3dVramAdd(texture, kind, scene3dVramTextureInfoBytes(info));
  return texture;
}

void scene3dVramReleaseTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture) {
  scene3dVramRemove(texture);
  SDL_ReleaseGPUTexture(device, texture);
}

SDL_GPUBuffer *scene3dVramCreateBuffer(SDL_GPUDevice *device,
                                       const SDL_GPUBufferCreateInfo *info,
                                       Scene3dVramKind kind) {
  SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(device, info);
  scene3dVramAdd(buffer, kind, info != NULL ? info->size : 0);
  return buffer;
}

void scene3dVramReleaseBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer) {
  scene3dVramRemove(buffer);
  SDL_ReleaseGPUBuffer(device, buffer);
}

SDL_GPUTransferBuffer *scene3dVramCreateTransfer(
    SDL_GPUDevice *device, const SDL_GPUTransferBufferCreateInfo *info) {
  SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(device, info);
  scene3dVramAdd(transfer, SCENE3D_VRAM_UPLOADS,
                 info != NULL ? info->size : 0);
  return transfer;
}

void scene3dVramReleaseTransfer(SDL_GPUDevice *device,
                                SDL_GPUTransferBuffer *transfer) {
  scene3dVramRemove(transfer);
  SDL_ReleaseGPUTransferBuffer(device, transfer);
}
