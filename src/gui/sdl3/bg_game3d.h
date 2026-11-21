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
 *Name:          Background Game 3D
 *Filename:      bg_game3d.h
 *Purpose:
 *  The menu's background game drawn through the 3D view
 *  (scene3d_view.h) in place of the flat map: a low camera
 *  that turns slowly round one of the game's tanks, and
 *  after a while glides to another.
 *
 *  One frame is two calls, so the sim's mutex is held only
 *  for the first:
 *    bgGame3dFeed  copies what the scene needs out of the sim
 *    bgGame3dDraw  draws it
 *********************************************************/

#ifndef BG_GAME3D_H
#define BG_GAME3D_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include "server_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the background game is to be drawn in 3D: the 3D setting is on and
 * the client is drawing with SDL's GPU renderer. */
bool bgGame3dWanted(void);

/* Copies the sim's ground, tanks, builders and shells. box is the map content
 * (minX, minY, maxX, maxY in squares); squares outside it are read once and
 * those inside it a share at a time, every few frames. preferSlot is the tank
 * the flat view follows: the camera goes to it whenever it changes. The tank
 * the camera is with is drawn as the player's own, its allies as allies and
 * the others as enemies, as the flat view does for the tank it follows. Call
 * with the sim's mutex held. */
void bgGame3dFeed(ServerSim *sim, const int box[4], BYTE preferSlot);

/* Draws the last feed over the whole of a width x height screen. false when
 * nothing was drawn, and the caller draws the flat map instead. */
bool bgGame3dDraw(SDL_Renderer *renderer, int width, int height);

/* Frees the view and everything it holds on the GPU. The next draw makes it
 * again. */
void bgGame3dRelease(void);

#ifdef __cplusplus
}
#endif

#endif /* BG_GAME3D_H */
