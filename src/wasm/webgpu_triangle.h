/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          webgpu_triangle
 * Filename:      webgpu_triangle.h
 * Purpose:
 *   A test of drawing through WebGPU under the web client's
 *   2D picture: one slowly turning triangle on a second
 *   canvas behind SDL's canvas, which is cleared to
 *   transparent where the triangle should show. Only a page
 *   opened with ?gpu0=1 has it, and F3 shows and hides it
 *   there; ?gpu0=shown starts with it shown. Without the
 *   parameter none of it runs and the page is as before.
 *
 *   The game's frame loops call these once a frame: the
 *   main menu's and the game's (main_wasm.c).
 *********************************************************/

#ifndef WEBGPU_TRIANGLE_H
#define WEBGPU_TRIANGLE_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* True while the triangle is on screen: switched on and its device
   ready. */
bool webGpuTriangleShowing(void);

/* While the triangle is on screen, clears rect of the renderer's current
   target to transparent (NULL: all of it), so the picture under the
   canvas shows there, and centres the triangle on it. Call after the 2D
   picture under the hole is drawn and before what goes over it (ImGui's
   windows), every frame. Does nothing otherwise. */
void webGpuTriangleClearBehind(SDL_Renderer *renderer, const SDL_FRect *rect);

/* Once a frame, before the frame is presented: reads the page's
   parameter the first time, follows the F3 switch, and draws the
   triangle while it is shown. */
void webGpuTriangleFrame(void);

#ifdef __cplusplus
}
#endif

#endif /* WEBGPU_TRIANGLE_H */
