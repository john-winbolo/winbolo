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
 *Name:          GPU Renderer
 *Filename:      gpu_renderer.h
 *Purpose:
 *  Creates a window's one 2D renderer for the game client,
 *  the Log Viewer and the map editor alike: SDL's GPU 2D
 *  renderer when it is asked for and a GPU device can be
 *  made, and the renderer SDL picks by default otherwise.
 *  The 3D view draws with the GPU renderer's device, so it
 *  is offered only where this returned one.
 *
 *  Header only, over SDL alone, so the programs share the
 *  one function without sharing a source list.
 *********************************************************/

#ifndef GPU_RENDERER_H
#define GPU_RENDERER_H

#include <SDL3/SDL.h>

/* Whether the environment asks for the GPU 2D renderer:
 * WINBOLO_GPU_RENDERER=1. */
static inline bool gpuRendererEnvWanted(void) {
  const char *choice = SDL_getenv("WINBOLO_GPU_RENDERER");
  return choice != NULL && SDL_strcmp(choice, "1") == 0;
}

/* Whether the environment refuses the GPU 2D renderer:
 * WINBOLO_GPU_RENDERER=0. A program that has a 3D view asks for the GPU
 * renderer unless this is set. */
static inline bool gpuRendererEnvRefused(void) {
  const char *choice = SDL_getenv("WINBOLO_GPU_RENDERER");
  return choice != NULL && SDL_strcmp(choice, "0") == 0;
}

/* Creates the renderer for window. With wanted set, the GPU 2D renderer is
 * tried first; *device then holds its GPU device. When it is not wanted, or
 * none could be made, the default renderer is created and *device is NULL.
 * *fellBack says the GPU renderer was asked for and could not be made, with
 * SDL_GetError holding the reason until the next SDL call. device and
 * fellBack may be NULL. Returns NULL only when no renderer at all could be
 * made. */
static inline SDL_Renderer *gpuRendererCreate(SDL_Window *window, bool wanted,
                                              SDL_GPUDevice **device,
                                              bool *fellBack) {
  if (device != NULL) *device = NULL;
  if (fellBack != NULL) *fellBack = false;
  if (wanted) {
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER);
    /* Name the shader formats the 3D view carries, so the device SDL makes
       for the renderer takes them. */
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_DXIL_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true);
    SDL_Renderer *renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    if (renderer != NULL) {
      if (device != NULL) *device = SDL_GetGPURendererDevice(renderer);
      return renderer;
    }
    if (fellBack != NULL) *fellBack = true;
  }
  return SDL_CreateRenderer(window, NULL);
}

#endif /* GPU_RENDERER_H */
