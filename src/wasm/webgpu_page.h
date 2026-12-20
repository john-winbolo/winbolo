/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_page
 * Filename:      webgpu_page.h
 * Purpose:
 *   What the web needs from the GPU that SDL's GPU API has
 *   no call for, under names of our own: asking the browser
 *   for a WebGPU device ahead of SDL_CreateGPUDevice (the
 *   browser answers later, between frames), and showing a
 *   finished picture on the page.
 *
 *   The picture goes on a canvas of its own under SDL's 2D
 *   canvas (#wbgpu3d, on <html> before <body>; SDL's window
 *   fills the page and hides every other child of <body>).
 *   The 2D client stays on WebGL and must leave alpha 0
 *   where the picture should show through.
 *
 *   On the desktop the 3D picture reaches the screen by the
 *   2D renderer drawing it (sdl3DrawWrapGpuTexture). Once
 *   SDL's own WebGPU driver can carry the 2D renderer too,
 *   the web does the same, and this goes.
 *********************************************************/

#ifndef WEBGPU_PAGE_H
#define WEBGPU_PAGE_H

#include <SDL3/SDL_gpu.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Makes the page's WebGPU canvas (hidden) and asks the browser for an
   adapter and a device, the first time only. Returns at once. */
void webGpuPageRequestDevice(void);

/* True once the device has come and SDL_CreateGPUDevice can make an SDL
   device on it; false while it is on its way or if there is none. */
bool webGpuPageDeviceReady(void);

/* True once it is plain there will be none (no WebGPU, refused, or lost),
   with the reason. */
bool webGpuPageDeviceFailed(const char **why);

/* After the device failed (lost above all): lets go of it and of what was
   made on it here, so that the next webGpuPageRequestDevice asks the
   browser again. Every SDL device made on it must be gone first. */
void webGpuPageForgetDevice(void);

/* Makes the canvas, hidden, if it is not there yet. */
void webGpuPageMakeCanvas(void);

/* Shows or hides the canvas, and takes the game canvas's own CSS
   background off while it shows. */
void webGpuPageShowCanvas(bool shown);

/* Puts the canvas on SDL's canvas's box and gives the drawing buffer size
   that box needs at the display's pixel ratio. False when there is no box
   or the page is hidden (nothing drawn would be seen). */
bool webGpuPageFitCanvas(int *width, int *height);

/* Draws texture over the whole page canvas, scaled to fit it, after the
   work already submitted on device: call after submitting the command
   buffer that made the picture, once a frame. The texture must be a
   sampled colour texture. False when there is nothing to draw on (no
   device, the page hidden, the canvas not shown). */
bool webGpuPageShowTexture(SDL_GPUDevice *device, SDL_GPUTexture *texture);

/* The same, drawn into rect alone (in a space outW x outH across that
   covers the canvas, as SDL's render output size and coordinates), the rest
   of the canvas left clear. */
bool webGpuPageShowTextureIn(SDL_GPUDevice *device, SDL_GPUTexture *texture,
                             const SDL_FRect *rect, int outW, int outH);

#ifdef __cplusplus
}
#endif

#endif /* WEBGPU_PAGE_H */
