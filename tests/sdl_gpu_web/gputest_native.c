/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          gputest_native
 * Filename:      gputest_native.c
 * Purpose:
 *   Draws the SDL GPU test scenes (gputest.h) through SDL's
 *   own GPU drivers, with no window, and writes each to
 *   <out-dir>/<scene>.png; the pictures the web build must
 *   match.
 *   usage: gputest_native <out-dir> [scene [frames]]
 *   With frames, writes <scene>-<n>.png for frames 0..n-1.
 *********************************************************/

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>

#include "gputest.h"

static bool finish(SDL_GPUDevice *d, SDL_GPUCommandBuffer *cmd) {
  SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  if (fence == NULL) return false;
  bool ok = SDL_WaitForGPUFences(d, true, &fence, 1);
  SDL_ReleaseGPUFence(d, fence);
  return ok;
}

static bool save(GpuTest *t, const char *path) {
  const Uint8 *px = gpuTestPixels(t);
  if (px == NULL) return false;
  SDL_Surface *s = SDL_CreateSurfaceFrom(GPUTEST_WIDTH, GPUTEST_HEIGHT, SDL_PIXELFORMAT_RGBA32,
                                         (void *)px, GPUTEST_WIDTH * 4);
  if (s == NULL) return false;
  bool ok = SDL_SavePNG(s, path);
  SDL_DestroySurface(s);
  return ok;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s <out-dir> [scene [frames]]\n", argv[0]);
    return 2;
  }
  const char *dir = argv[1];
  int only = argc > 2 ? gpuTestSceneFind(argv[2]) : -1;
  int frames = argc > 3 ? SDL_atoi(argv[3]) : 0;
  if (argc > 2 && only < 0) {
    fprintf(stderr, "no scene %s\n", argv[2]);
    return 2;
  }
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GPUDevice *d = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, true, NULL);
  if (d == NULL) {
    fprintf(stderr, "SDL_CreateGPUDevice: %s\n", SDL_GetError());
    return 1;
  }
  printf("driver %s\n", SDL_GetGPUDeviceDriver(d));
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(d);
  GpuTest *t = gpuTestCreate(d, cmd);
  if (t == NULL) {
    fprintf(stderr, "gpuTestCreate: %s\n", SDL_GetError());
    return 1;
  }
  if (!finish(d, cmd)) {
    fprintf(stderr, "upload: %s\n", SDL_GetError());
    return 1;
  }
  int failures = 0;
  for (int scene = 0; scene < gpuTestSceneCount(); scene++) {
    if (only >= 0 && scene != only) continue;
    int count = frames > 0 ? frames : 1;
    for (int frame = 0; frame < count; frame++) {
      cmd = SDL_AcquireGPUCommandBuffer(d);
      SDL_GPUTexture *pic = gpuTestDraw(t, scene, frame, cmd);
      if (pic == NULL) {
        fprintf(stderr, "%s: %s\n", gpuTestSceneName(scene), SDL_GetError());
        SDL_CancelGPUCommandBuffer(cmd);
        failures++;
        break;
      }
      gpuTestDownload(t, cmd);
      char path[1024];
      if (frames > 0) {
        SDL_snprintf(path, sizeof path, "%s/%s-%03d.png", dir, gpuTestSceneName(scene), frame);
      } else {
        SDL_snprintf(path, sizeof path, "%s/%s.png", dir, gpuTestSceneName(scene));
      }
      if (!finish(d, cmd) || !save(t, path)) {
        fprintf(stderr, "%s: %s\n", path, SDL_GetError());
        failures++;
        break;
      }
      if (frames == 0) printf("%s: %d draws\n", path, gpuTestDrawCount(t));
    }
  }
  gpuTestDestroy(t);
  SDL_DestroyGPUDevice(d);
  SDL_Quit();
  return failures ? 1 : 0;
}
