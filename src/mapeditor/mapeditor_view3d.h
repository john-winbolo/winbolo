/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor 3D View
 *Filename:      mapeditor_view3d.h
 *Purpose:
 *  Shows the map being edited through the 3D view, with a
 *  free camera: every square live, heights from the map,
 *  pillboxes and bases as the ground pieces they stand on,
 *  and nothing moving. Drawn with the GPU device behind
 *  SDL's GPU 2D renderer, so it is offered only when the
 *  editor's renderer is that one.
 *
 *  Every call belongs on the thread that owns the renderer.
 *  Pixel arguments are in the render output's pixels, the
 *  same space as the rectangle given to meView3dDraw.
 *********************************************************/

#ifndef MAPEDITOR_VIEW3D_H
#define MAPEDITOR_VIEW3D_H

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* True when renderer is SDL's GPU 2D renderer and the 3D view has not
 * already failed to start on its device. */
bool meView3dAvailable(SDL_Renderer *renderer);

/* Why meView3dAvailable last said no, as a short sentence for a disabled
 * menu item. */
const char *meView3dUnavailableReason(void);

/* The terrain, heights, pillboxes or bases have changed: the next draw
 * reads the whole map again. */
void meView3dMapChanged(void);

/* Puts the free camera over this map square, looking north, at the
 * starting slide and distance. */
void meView3dResetCamera(int tileX, int tileY);

/* Draws the whole map at (x, y, w, h) of the render output. mp, pb and bs
 * are the editor's own (the caller passes &ed->mp and so on). Draws
 * nothing when the view is not available or could not be made. */
void meView3dDraw(SDL_Renderer *renderer, map *mp, pillboxes *pb, bases *bs,
                  int x, int y, int w, int h);

/* Pointer motion over the pane with a button held: with the left button the
 * ground follows the pointer, with the right the camera turns. */
void meView3dPointer(float dx, float dy, bool leftHeld, bool rightHeld);

/* The wheel over the pane: amount is the wheel's y. It slides the camera
 * between the chase position and straight down, or with ctrl moves the eye
 * nearer or further. */
void meView3dWheel(float amount, bool ctrl);

/* The map square under (px, py), measured from the pane's top left corner,
 * in the last picture drawn. False for sky, ground off the map, or before
 * the first picture. */
bool meView3dPickSquare(float px, float py, int *tileX, int *tileY);

/* Frees the view. Call before the renderer is destroyed. */
void meView3dShutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* MAPEDITOR_VIEW3D_H */
