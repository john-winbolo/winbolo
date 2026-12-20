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
 *Filename:      scene3d_vram.h
 *Purpose:
 *  The 3D views' own count of the video memory they asked
 *  for. Every texture, buffer and transfer buffer the 3D
 *  view makes on the SDL GPU device is made and released
 *  through the functions here, which add its size to a
 *  running total by kind (ground, models, skin images,
 *  shadow maps, render targets, effects, uploads, other)
 *  and take it off again when it is released.
 *
 *  A texture's size is its format's bytes for each mip
 *  level, times its layers and its sample count, from the
 *  table here (scene3dVramFormatBlock), which covers every
 *  SDL format without asking SDL: SDL's own size functions
 *  stop the program on a format they do not know. A
 *  buffer's or transfer buffer's is the size asked for.
 *
 *  What this does not see: the driver's own overhead and
 *  alignment, the 2D renderer's textures and the window's
 *  swapchain, and the extra copies SDL makes when a buffer,
 *  transfer buffer or texture still in use is written with
 *  cycling (on Direct3D 12 a cycled transfer buffer keeps
 *  every full-size copy until it is released). Nothing in
 *  SDL reports those, so the figure is what the 3D view
 *  asked for, a floor under what the card holds for it.
 *
 *  The count is process-wide, over every 3D view and
 *  device, and locked, so resources may be made and
 *  released on any thread.
 *********************************************************/

#ifndef SCENE3D_VRAM_H
#define SCENE3D_VRAM_H

#include <stdbool.h>
#include <stdint.h>

#include <SDL3/SDL_gpu.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum Scene3dVramKind {
  SCENE3D_VRAM_OTHER = 0, /* the white textures, markers, anything unnamed */
  SCENE3D_VRAM_GROUND,    /* ground meshes, tile sheets, ground images,
                             the lit and flood maps */
  SCENE3D_VRAM_MODELS,    /* model meshes and the frame's batch buffer */
  SCENE3D_VRAM_SKIN,      /* a skin's model images, sky images, tank
                             pictures */
  SCENE3D_VRAM_SHADOW,    /* shadow maps */
  SCENE3D_VRAM_TARGETS,   /* colour, depth and distance targets, the
                             multisampled ones and the cut mask included */
  SCENE3D_VRAM_EFFECTS,   /* glow and soft-focus images */
  SCENE3D_VRAM_UPLOADS,   /* transfer buffers: what a copy goes through */
  SCENE3D_VRAM_KINDS
} Scene3dVramKind;

typedef struct Scene3dVramFigures {
  uint64_t bytes[SCENE3D_VRAM_KINDS];
  uint32_t count[SCENE3D_VRAM_KINDS]; /* resources of each kind held */
  uint64_t total;                     /* the sum of bytes[] */
  uint64_t peak;      /* the most total has been since the program started */
  uint64_t markPeak;  /* the most since scene3dVramMark */
} Scene3dVramFigures;

/* The bytes of one block of a format, and the block's width and height in
 * pixels (1x1 for formats that are not compressed; 4x4 for BC; the block
 * size for ASTC). 0, with a 1x1 block, for a format not in the table
 * (SDL_GPU_TEXTUREFORMAT_INVALID among them). blockW and blockH may be
 * NULL. Depth formats are given the size drivers usually keep them at,
 * which is the driver's own choice. */
uint32_t scene3dVramFormatBlock(SDL_GPUTextureFormat format, uint32_t *blockW,
                                uint32_t *blockH);

/* The bytes of a texture: for each of `levels` mip levels, the format's
 * size at that level's width and height (each halved per level, never
 * below 1; a 3D texture's depth too), times the layers (2D arrays, cubes)
 * and the sample count. 0 for a format not in the table. */
uint64_t scene3dVramTextureBytes(SDL_GPUTextureType type,
                                 SDL_GPUTextureFormat format, Uint32 width,
                                 Uint32 height, Uint32 layersOrDepth,
                                 Uint32 levels, SDL_GPUSampleCount samples);

/* The same for a creation record. */
uint64_t scene3dVramTextureInfoBytes(const SDL_GPUTextureCreateInfo *info);

/* The number 1, 2, 4 or 8 for a sample count. */
int scene3dVramSampleNumber(SDL_GPUSampleCount samples);

/* The count itself, apart from SDL's resources so it can be tested.
 * scene3dVramAdd counts `bytes` of `kind` under handle; NULL is not
 * counted. Adding a handle already counted replaces it. scene3dVramRemove
 * takes the handle's bytes off; a handle not counted (NULL, or one made
 * elsewhere) changes nothing. */
void scene3dVramAdd(const void *handle, Scene3dVramKind kind, uint64_t bytes);
void scene3dVramRemove(const void *handle);

/* The figures now. */
void scene3dVramGet(Scene3dVramFigures *out);

/* Whether the System Info window shows the figures: once the 3D view has
 * asked for anything. */
bool scene3dVramShown(const Scene3dVramFigures *f);

/* Starts markPeak again from the total now: the benchmark does it at the
 * start of each run, for that run's peak. peak is not changed. */
void scene3dVramMark(void);

/* Forgets everything counted, for the tests. */
void scene3dVramClear(void);

/* The name of a kind, in English, for logs and tools. */
const char *scene3dVramKindName(Scene3dVramKind kind);

/* SDL's create and release calls with the count kept. Each returns what
 * SDL returned; a NULL resource is released as SDL would (not at all). */
SDL_GPUTexture *scene3dVramCreateTexture(SDL_GPUDevice *device,
                                         const SDL_GPUTextureCreateInfo *info,
                                         Scene3dVramKind kind);
void scene3dVramReleaseTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture);
SDL_GPUBuffer *scene3dVramCreateBuffer(SDL_GPUDevice *device,
                                       const SDL_GPUBufferCreateInfo *info,
                                       Scene3dVramKind kind);
void scene3dVramReleaseBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *buffer);
SDL_GPUTransferBuffer *scene3dVramCreateTransfer(
    SDL_GPUDevice *device, const SDL_GPUTransferBufferCreateInfo *info);
void scene3dVramReleaseTransfer(SDL_GPUDevice *device,
                                SDL_GPUTransferBuffer *transfer);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_VRAM_H */
