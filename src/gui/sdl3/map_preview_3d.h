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
 *Name:          Map Preview 3D
 *Filename:      map_preview_3d.h
 *Purpose:
 *  A whole map drawn through the 3D view for a map preview
 *  (map_preview_view.h), with no game: every square live
 *  and in sight, no tanks but those a host stands on the
 *  starts, in the player's skin and at the
 *  player's 3D quality held to high. The view is made on
 *  the window's GPU device the first time a picture is
 *  asked for, on a thread of its own since its shaders and
 *  pipelines take long enough to stop the window, and
 *  given up by mapPreview3dRelease or mapPreview3dDestroy;
 *  a new map keeps the view and drops everything built for
 *  the last one.
 *
 *  A new map's ground is built a few milliseconds' worth a
 *  frame (scene3dViewSetBuildBudget), with no frame
 *  building the whole map. None of those frames is handed
 *  out: a host shows its flat picture until the 3D one is
 *  whole. A still picture is drawn again only twice a
 *  second.
 *
 *  Built into the desktop game only (WINBOLO_SCENE3D).
 *********************************************************/

#ifndef MAP_PREVIEW_3D_H
#define MAP_PREVIEW_3D_H

#include <stdbool.h>
#include <stdint.h>

#include <SDL3/SDL.h>

#include "map_preview_cam.h"
#include "map_preview_starts.h"
#include "scene3d/scene3d_detail.h"

#ifdef __cplusplus
extern "C" {
#endif

struct OverviewMap;

typedef struct MapPreview3d MapPreview3d;

/* Whether a 3D picture can be drawn in this window: a GPU renderer whose
 * device the game's own view has not failed on (sdl3DrawScene3dMayBeAvailable,
 * which does not make that view to find out), and no preview view having
 * failed to be made on it. */
bool mapPreview3dCanDraw(void);

/* Told by the lobby when it is shown and when it goes. While it is shown, a
 * new map's ground is built for no longer a frame than when a game is
 * running, as the lobby draws a good deal besides; with only the menu round
 * a preview it is built for most of a frame. */
void mapPreview3dSetLobbyShown(bool shown);

MapPreview3d *mapPreview3dCreate(void);
void mapPreview3dDestroy(MapPreview3d *p);

/* The map to draw: its squares as the overview memory the view reads (tile,
 * under and flags of each square) and its heights, 256 x 256 bytes indexed
 * x * 256 + y, NULL for flat. Both are copied. box is the land's bounding
 * box (minX, minY, maxX, maxY) the camera frames. A camera the player has
 * moved is put back. */
void mapPreview3dSetMap(MapPreview3d *p, const struct OverviewMap *map,
                        const uint8_t *heights, const int box[4]);
/* When the next map given was asked for (SDL_GetTicksNS), for the debug log
 * lines that time its picture from then; without it they go from when it is
 * given. */
void mapPreview3dNoteAsked(MapPreview3d *p, Uint64 askedNs);

/* The map's starts, for the tanks drawn on them (mapPreview3dShowStartTanks).
 * Copied; a new map keeps the last map's until it is given its own. */
void mapPreview3dSetStarts(MapPreview3d *p, const MapPreviewStart *starts,
                           int count);

/* Whether a tank on its boat is drawn at each start, in one plain colour
 * for all of them (SCENE3D_PAL_TANK_OLIVE): for a preview nobody picks a
 * start on. Off unless set. */
void mapPreview3dShowStartTanks(MapPreview3d *p, bool on);

/* Whether the game's beams of light stand over the map's bases, where its
 * "Light beams over bases" setting is on. Off unless set: a small preview
 * has no room for them. */
void mapPreview3dShowBaseBeams(MapPreview3d *p, bool on);

/* Whether a map has been given. */
bool mapPreview3dHasMap(const MapPreview3d *p);

/* Gives up the view and everything on the GPU, keeping the map and the
 * camera: for a preview switched back to flat. */
void mapPreview3dRelease(MapPreview3d *p);

/* Draws the map at w x h pixels and returns the picture, a texture of
 * renderer that stays valid until the next call; NULL while the view is
 * being made or the first frames are being built, or when nothing could be
 * drawn. Every call belongs on the
 * thread that owns the renderer, and one call a frame. */
SDL_Texture *mapPreview3dRender(MapPreview3d *p, SDL_Renderer *renderer,
                                int w, int h);

/* The camera, for input. */
MapPreviewCam *mapPreview3dCamera(MapPreview3d *p);

/* A drag of the ground from picture pixel (ax, ay) to (bx, by) of the last
 * picture: the camera moves so the ground under the first comes under the
 * second. False when either is sky. */
bool mapPreview3dDragGround(MapPreview3d *p, float ax, float ay, float bx,
                            float by);

/* Where the point `lift` squares above the ground at (mapX, mapY) was in the
 * last picture, in its pixels. False before a picture, or for a point behind
 * the camera. */
bool mapPreview3dProject(const MapPreview3d *p, float mapX, float mapY,
                         float lift, float *sx, float *sy);

/* The square under pixel (px, py) of the last picture. */
bool mapPreview3dPick(const MapPreview3d *p, float px, float py, int *mapX,
                      int *mapY);

/* A scene held the same on every run, for the 3D view's benchmark: the
 * camera given here in place of the preview's own (no framing, and a still
 * picture is drawn again every frame like any other), the quality given at
 * any of the four levels, painted ground, the clouds on whatever the player
 * has chosen, no tanks on the starts, and the view's clock and step (dt,
 * seconds) the host's own (scene3dViewSetClock). The host gives it again
 * before each picture; NULL goes back to the preview's own. The first
 * picture of a map still waits for its ground, as above. */
typedef struct MapPreview3dFixed {
  Scene3dFreeCam cam;
  int            quality;  /* SCENE3D_VIEW_QUALITY_* */
  /* Values to draw with in place of the quality's (scene3d_detail.h), when
     detailOn: the player's Custom ones. Their anti-aliasing is honoured by
     making the view again, which takes a moment. */
  bool           detailOn;
  Scene3dDetail  detail;
  float          clock;
  float          dt;
} MapPreview3dFixed;
void mapPreview3dSetFixed(MapPreview3d *p, const MapPreview3dFixed *fixed);
/* The samples a pixel the last picture was drawn with, after the graphics
 * card's limits; 0 with no view. A held scene's anti-aliasing is its level's
 * or its values'; every other preview's is 4. */
int mapPreview3dSamples(const MapPreview3d *p);

/* What the last picture cost: the view's own milliseconds on the CPU
 * (scene3dViewStats) and the frame's triangles and draw calls
 * (scene3dViewGpuStats). Zeros before a picture. Any pointer may be NULL. */
void mapPreview3dFrameStats(const MapPreview3d *p, float *cpuMs,
                            uint32_t *triangles, int *draws);

/* How long the last map took from being given to its first picture handed
 * out, in milliseconds of wall clock, and how long the longest frame of
 * that took; 0 until then. */
void mapPreview3dFirstPictureMs(const MapPreview3d *p, float *totalMs,
                                float *longestFrameMs);

#ifdef __cplusplus
}
#endif

#endif /* MAP_PREVIEW_3D_H */
