/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          web3d
 * Filename:      web3d.h
 * Purpose:
 *   The 3D view in the web client, only in a page opened
 *   with ?gpu3d=<what> (web3d.c). Without the parameter
 *   none of it runs and no WebGPU device or canvas is made.
 *********************************************************/

#ifndef WEB3D_H
#define WEB3D_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ClientSim ClientSim;

/* Whether the page asked for the 3D view in the game and it has not
   failed: the place for it is to be handed to web3dGameFrame. */
bool web3dShowing(void);

/* Once a frame, from the page's loop: reads the page's parameter the first
   time, then does what it asks. */
void web3dFrame(void);

/* Takes what the game's view draws from the game: call once a frame with
   the client mutex held, after the game's frame is drawn. Does nothing
   unless the page asked for the view in the game. */
void web3dGameTake(ClientSim *cs);

/* The game's frame: clears rect of the 2D target to transparent and draws
   the 3D view into the same place on the page canvas, from the game as it
   is now. Call after the 2D picture under the hole is drawn and before
   what goes over it (ImGui's windows). Does nothing unless the page asked
   for the view in the game. */
void web3dGameFrame(SDL_Renderer *renderer, const SDL_FRect *rect);

#ifdef __cplusplus
}
#endif

#endif /* WEB3D_H */
