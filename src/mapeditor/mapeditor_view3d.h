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
 *  the squares' edges drawn on the ground, and nothing
 *  moving. Drawn with the GPU device behind SDL's GPU 2D
 *  renderer, so it is offered only when the editor's
 *  renderer is that one: the standalone editor's own, or
 *  the game's when the editor runs in the game's window.
 *
 *  Every call belongs on the thread that owns the renderer.
 *  Pixel arguments are in the render output's pixels, the
 *  same space as the rectangle given to meView3dDraw.
 *********************************************************/

#ifndef MAPEDITOR_VIEW3D_H
#define MAPEDITOR_VIEW3D_H

#include <stdbool.h>
#include <stdint.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "types.h"
#include "mapeditor_view3d_marks.h"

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
 * reads the whole map again. Only the ground whose squares differ from what
 * the view last read is built again, unless the map is a new one. */
void meView3dMapChanged(void);

/* The squares from (x0, y0) to (x1, y1), corners included, have changed and
 * nothing else has: the next draw reads only them and the squares round
 * them. Calls before a draw add up. */
void meView3dSquaresChanged(int x0, int y0, int x1, int y1);

/* The squares the next draw outlines on the ground, as count pairs of bytes,
 * map x and then y: the squares a click would change. Copied; 0 for none. */
void meView3dSetOutline(const uint8_t *squares, int count);

/* The selection the next draw shows on the ground, hatched and edged: a
 * byte for each square, selected[mx * 256 + my], nonzero for a selected one
 * (meView3dSelectionMarks). Copied; NULL for none. */
void meView3dSetSelection(const uint8_t *selected);

/* The squares the next draw shows as they would be once placed, built as
 * real ground with what they would put there and tinted and edged as not
 * yet placed: a paste under the pointer, the maze or the generator's box.
 * Copied, and compared with what the last call gave, so the same list may
 * be given every frame; the ground is built again only when it changes.
 * count 0 for none. */
void meView3dSetPending(const MeView3dPending *squares, int count);

/* The player starts the next draw shows, each as a tank on a boat facing
 * the way the 2D view's boat does (meView3dStartTanks). Copied; count 0 for
 * none. */
void meView3dSetStarts(const MeView3dStart *starts, int count);

/* The map square the camera is over. */
void meView3dFocusSquare(int *tileX, int *tileY);

/* Puts the free camera over this map square, looking north, at the
 * starting slide and distance. */
void meView3dResetCamera(int tileX, int tileY);

/* Draws the whole map at (x, y, w, h) of the render output. mp, pb and bs
 * are the editor's own (the caller passes &ed->mp and so on). Draws
 * nothing when the view is not available or could not be made. */
void meView3dDraw(SDL_Renderer *renderer, map *mp, pillboxes *pb, bases *bs,
                  int x, int y, int w, int h);

/* The quality the view draws at, SCENE3D_VIEW_QUALITY_LOW to
 * SCENE3D_VIEW_QUALITY_ULTRA (0 to 3, as the game's 3D quality setting);
 * medium until set. A level outside that range is brought into it. */
int  meView3dQuality(void);
void meView3dSetQuality(int level);

/* Pointer motion over the pane during a camera drag: with slide set the
 * ground follows the pointer, with turn the camera turns round with the
 * pointer going across and looks more or less steeply down with it going up
 * or down. */
void meView3dPointer(float dx, float dy, bool slide, bool turn);

/* The wheel over the pane: amount is the wheel's turn, positive away from
 * the user. It moves the eye nearer or further, or with tilt set slides the
 * camera between the chase position and straight down. */
void meView3dWheel(float amount, bool tilt);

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
