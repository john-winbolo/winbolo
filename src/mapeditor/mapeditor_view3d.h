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

/* A pillbox or a base standing on the map: its square, and for a pillbox its
 * armour, 0 to 15. */
typedef struct MeView3dPiece {
    uint8_t x, y;
    uint8_t armour;
} MeView3dPiece;

/* Draws the whole map at (x, y, w, h) of the render output. mp is the
 * editor's own (the caller passes &ed->mp). pills and bases are the
 * pillboxes and bases on the map, pillCount and baseCount of them, at most
 * MAX_PILLS and MAX_BASES (more are left out); copied. share is the scene's
 * share of the picture: 1 over all of it, less through the fade to the 2D
 * canvas drawn under it. Draws nothing when the view is not available or
 * could not be made. */
void meView3dDraw(SDL_Renderer *renderer, map *mp,
                  const MeView3dPiece *pills, int pillCount,
                  const MeView3dPiece *bases, int baseCount,
                  int x, int y, int w, int h, float share);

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

/* This frame's wheel, zoom keys and tilt keys on the camera, as the game's
 * 3D view takes them (scene3dFreeCamApply): zoomSteps along the zoom rungs
 * (+ nearer), raising the camera past the furthest; tiltKeys held (+ away
 * from the ground) for dt seconds, which tilt it about the point it looks
 * at with the eye kept as far from it (mapeditor_cam3d.h); tiltUpPress a
 * fresh press away from the ground. What changed, as scene3d_freecam.h's SCENE3D_FREECAM_* bits,
 * SCENE3D_FREECAM_ZOOM_PAST being the change to the 2D canvas. */
unsigned meView3dHands(int zoomSteps, float tiltKeys, bool tiltUpPress,
                       float dt);

/* The arrow keys held, for dt seconds, as a move of the camera over the
 * ground: across + right, ahead + up, which is away from the camera along
 * the way it faces, so the keys go the same way on the picture however the
 * camera is turned. squaresPerSecond squares a second at any height, tilt
 * or zoom. Kept on the map. */
void meView3dKeys(float across, float ahead, float squaresPerSecond, float dt);

/* Moves the camera so it looks at the point (mapX, mapY) of the map, in
 * squares, keeping its heading, tilt and zoom: the overview's click. */
void meView3dLookAt(float mapX, float mapY);

/* The ground under the last picture's four corners, top left, top right,
 * bottom right and bottom left, as map x and y in squares, for the
 * overview's outline of what the camera sees. A corner over the horizon, or
 * far off, is cut to ME_VIEW3D_SEEN_REACH squares across the ground from
 * the camera. False before the first picture. */
#define ME_VIEW3D_SEEN_REACH 64.0f
bool meView3dGroundSeen(float corners[4][2]);

/* The map square under (px, py), measured from the pane's top left corner,
 * in the last picture drawn. False for sky, ground off the map, or before
 * the first picture. */
bool meView3dPickSquare(float px, float py, int *tileX, int *tileY);

/* The other way: where the ground at (mapX, mapY), in squares, is in the last
 * picture drawn, measured from the pane's top left corner. False for a point
 * at or behind the camera, or before the first picture. */
bool meView3dProject(float mapX, float mapY, float *px, float *py);

/* The change to the 2D canvas that a zoom out past the furthest makes
 * (scene3d_handover.h), on the camera's side. LookedAt is the point of the
 * map the camera looks at, in squares; SetLook puts the camera over a point
 * of the map, the canvas's middle when the 3D view has the pointer back over
 * a canvas the player moved. Handover hands the view this frame of the
 * change, which the next meView3dDraw turns the camera by: straight down
 * over the canvas's middle at its square size. NULL for none. */
struct Scene3dHandoverShow;
struct Scene3dHandoverMap;
void meView3dLookedAt(float *mapX, float *mapY);
void meView3dSetLook(float mapX, float mapY);
void meView3dHandover(const struct Scene3dHandoverShow *show,
                      const struct Scene3dHandoverMap *map);

/* Frees the view. Call before the renderer is destroyed. */
void meView3dShutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* MAPEDITOR_VIEW3D_H */
