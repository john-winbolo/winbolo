/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          sdl_gpu_web_internal
 * Filename:      sdl_gpu_web_internal.h
 * Purpose:
 *   What the web-only page code (webgpu_page.c, web3d.c) needs from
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

/* The graphics pipelines made in the background
   (WEBSDL_PROP_GPU_DEVICE_CREATE_PIPELINES_IN_BACKGROUND_BOOLEAN) since the
   page loaded, on every device: asked for, still on their way, come, and
   refused; the page times of the first ask of the latest run and of the
   last answer, and the longest one took, in milliseconds. */
typedef struct WebSdlGpuBackground {
  int asked, waiting, made, failed;
  double firstAskedMs, lastMadeMs, longestMs;
} WebSdlGpuBackground;

void webSdlGpuBackgroundPipelines(WebSdlGpuBackground *out);

/* Why the last SDL_CreateGPUDeviceWithProperties made no device, for the
   reason a player is told in their own language (SDL_GetError has the
   words for the console); WEBSDL_REFUSED_NONE after one that did. */
typedef enum {
  WEBSDL_REFUSED_NONE = 0,
  WEBSDL_REFUSED_SHADER_FORMATS, /* no WGSL asked for */
  WEBSDL_REFUSED_NO_DEVICE,      /* the page's WebGPU device failed */
  WEBSDL_REFUSED_NOT_YET,        /* the browser has not handed it over yet */
  WEBSDL_REFUSED_NO_FLOAT_FILTER,/* it cannot filter 32-bit float textures */
  WEBSDL_REFUSED_OTHER           /* anything else, such as no memory */
} WebSdlGpuRefused;

WebSdlGpuRefused webSdlGpuDeviceRefused(void);

/* What the device holds, for the web test's memory check: uniform blocks
   made, bind groups cached, command buffers made. */
void webSdlGpuCounts(SDL_GPUDevice *device, int *uniformBlocks, int *bindGroups,
                     int *commandBuffers);

#if defined(WINBOLO_WEB_GPU_TESTS)
/* For measuring the GPU time of the 3D view's passes: timing writes a
   timestamp at the start and end of each render pass (on a device made
   with timestamp queries, webGpuDeviceWantTimestamps) and gives each
   frame's pass times to the page as globalThis.wbGpuTime; skipMirrors
   leaves the float copies of depth textures as they are after the pass
   that draws into them, so the picture that reads them is wrong. */
void webSdlGpuTestTiming(bool timing, bool skipMirrors);

/* The end of a frame of the 3D view, once its work is submitted: the
   frame's pass times are asked for. */
void webSdlGpuTimeFrame(SDL_GPUDevice *device);
#endif

#endif /* SDL_GPU_WEB_INTERNAL_H */
