/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          gputest
 * Filename:      gputest.h
 * Purpose:
 *   Test scenes written only against SDL's GPU API, built
 *   natively against SDL (gputest_native.c writes each
 *   scene to a PNG) and for the web against the WebGPU
 *   layer (src/wasm/webgpu_test.c, reached with
 *   ?gpu1=<scene>), so the two pictures can be compared.
 *********************************************************/

#ifndef GPUTEST_H
#define GPUTEST_H

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GPUTEST_WIDTH 320
#define GPUTEST_HEIGHT 240

typedef struct GpuTest GpuTest;

/* Makes the scenes' shaders, pipelines, meshes and textures; the uploads
   are recorded into cmd. NULL, with SDL_GetError, on failure. */
GpuTest *gpuTestCreate(SDL_GPUDevice *device, SDL_GPUCommandBuffer *cmd);

void gpuTestDestroy(GpuTest *test);

int gpuTestSceneCount(void);
const char *gpuTestSceneName(int scene);
/* The scene's number, or -1. */
int gpuTestSceneFind(const char *name);

/* Records the scene's frame into cmd. Returns the GPUTEST_WIDTH x
   GPUTEST_HEIGHT RGBA8 texture it drew (a sampled texture), or NULL with
   SDL_GetError. */
SDL_GPUTexture *gpuTestDraw(GpuTest *test, int scene, int frame,
                            SDL_GPUCommandBuffer *cmd);

/* Records a copy of the scene's picture into the test's download buffer;
   once the command buffer's fence has passed, gpuTestPixels gives it as
   GPUTEST_WIDTH x GPUTEST_HEIGHT RGBA8, top row first (NULL on failure;
   the test keeps it until the next call). */
void gpuTestDownload(GpuTest *test, SDL_GPUCommandBuffer *cmd);
const Uint8 *gpuTestPixels(GpuTest *test);

/* A new pipeline like the mesh scene's (variant picks the depth bias, so
   no two are the same), for timing; and one mesh draw into the scene's
   picture with it. */
SDL_GPUGraphicsPipeline *gpuTestMakePipeline(GpuTest *test, int variant);
void gpuTestDrawWith(GpuTest *test, SDL_GPUCommandBuffer *cmd,
                     SDL_GPUGraphicsPipeline *pipeline);

/* Number of draws the scene makes each frame (to report costs). */
int gpuTestDrawCount(GpuTest *test);

#ifdef __cplusplus
}
#endif

#endif /* GPUTEST_H */
