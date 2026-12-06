/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          sdl_gpu_web_internal
 * Filename:      sdl_gpu_web_internal.h
 * Purpose:
 *   What the web-only page code (webgpu_page.c) needs from
 *   the WebGPU objects behind SDL's GPU handles in
 *   sdl_gpu_web.c. Nothing that stands in for SDL uses it.
 *********************************************************/

#ifndef SDL_GPU_WEB_INTERNAL_H
#define SDL_GPU_WEB_INTERNAL_H

#include <webgpu/webgpu.h>

#include "sdl_gpu_web.h"

/* The WebGPU device under device, or NULL once it is lost. */
WGPUDevice webSdlGpuDeviceHandle(SDL_GPUDevice *device);

/* A view of the texture's first mip level and layer for sampling as a
   plain 2D float texture, held by the texture (not to be released), or
   NULL. */
WGPUTextureView webSdlGpuTextureSampleView(SDL_GPUTexture *texture);

/* The texture's width and height. */
void webSdlGpuTextureSize(SDL_GPUTexture *texture, Uint32 *width,
                          Uint32 *height);

/* What the device holds, for the web test's memory check: uniform blocks
   made, bind groups cached, command buffers made. */
void webSdlGpuCounts(SDL_GPUDevice *device, int *uniformBlocks, int *bindGroups,
                     int *commandBuffers);

#endif /* SDL_GPU_WEB_INTERNAL_H */
