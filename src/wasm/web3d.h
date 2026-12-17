/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web3d
 * Filename:      web3d.h
 * Purpose:
 *   The 3D view in the web client (web3d.c): switched on and
 *   off in a game with the 3D view key (F3 unless Key Setup
 *   changes it). A build with WINBOLO_WEB_GPU_TESTS also
 *   takes ?gpu3d=game, on from the start, and ?gpu3d=shot:,
 *   pictures for comparing. Until the player first switches
 *   it on no WebGPU device or canvas is made.
 *********************************************************/

#ifndef WEB3D_H
#define WEB3D_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

/* Whether the 3D view is on or being prepared: the place for it is to be
   handed to web3dGameFrame. */
bool web3dShowing(void);

/* Whether the last game frame showed the 3D picture: the place handed to
   web3dGameFrame is the picture's, and what would be drawn there (the full
   screen map) need not be. */
bool web3dPictureUp(void);

/* Whether the point, in window coordinates, is on the 3D picture while it
   is up: a press there is the view's, not the classic view's. */
bool web3dPictureCovers(float wx, float wy);

/* Once a frame, from the page's loop: reads the page's parameter the first
   time, then does what it asks. */
void web3dFrame(void);

/* At the start of each of the page loop's frames, before anything draws:
   web3dGameFrame draws once a frame however many places ask it to. */
void web3dFrameBegin(void);

/* A new game or map: the view lets go of the last one's ground and copy of
   the game, as the desktop's does, and a server's refusal of the view ends
   with it. */
void web3dNewGame(void);

/* Takes what the game's view draws from the game: call once a frame with
   the client mutex held, after the game's frame is drawn. Does nothing
   unless the view is on or being prepared. */
void web3dGameTake(struct ClientSim *cs);

/* The game's frame: clears rect of the 2D target to transparent and draws
   the 3D view into the same place on the page canvas, from the game as it
   is now. Call after the 2D picture under the hole is drawn and before
   what goes over it (ImGui's windows). While the view is prepared it
   takes a slice of the work and leaves the classic view as drawn. */
void web3dGameFrame(SDL_Renderer *renderer, const SDL_FRect *rect);

/* The wheel over the page by deltaY (the browser's, negative up): true
   where it zooms the 3D view's camera, as the desktop's does with the map's
   zoom key held, and so is not the gunsight's. */
bool web3dWheel(double deltaY);

/* Whether the pointer is on the 3D picture and on none of the interface's
   windows. In the full screen map's frame the frame is a window under the
   pointer, so the interface claims the wheel there; over the picture the
   wheel is still the camera's or the gunsight's, as on the desktop. */
bool web3dWheelOnPicture(void);

/* For web3d_imgui.cpp: the preparation's bar this frame, false for none;
   and the view whose outlines and labels go over its picture, with the
   picture's place and the interface's units a picture pixel, NULL while
   no picture shows. */
bool web3dBar(float *alpha, int *step, float *progress, SDL_FRect *place);
struct Scene3dView *web3dOverlayView(SDL_FRect *place, float *perPixelX,
                                     float *perPixelY, bool *hover);
/* For Settings, 3D Renderer: true once this browser has been found unable to
   draw the 3D view (no WebGPU, or a device or view that could not be made). */
bool web3dCannotDraw(void);

/* The game the marks over the picture are read from. */
struct ClientSim *web3dOverlaySim(void);

/* web3d_imgui.cpp: puts the drawing over the picture into each interface
   frame once ImGui is up (call once a frame); and whether ImGui has the
   pointer. */
void web3dImguiFrame(void);
bool web3dImguiWantsMouse(void);

#ifdef __cplusplus
}
#endif

#endif /* WEB3D_H */
