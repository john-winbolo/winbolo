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
 *Name:          Scene3D Handover
 *Filename:      scene3d_handover.h
 *Purpose:
 *  Zoomed out one step past its furthest, the 3D view gives
 *  the picture to the 2D map, and zoomed back in from there
 *  it takes it back. This is the arithmetic of that change
 *  with nothing drawn: how far along it is, how far the
 *  camera has turned to look straight down, how much of the
 *  picture is the map, which of the map's zooms it lands on
 *  and how high the camera stands for its squares to come
 *  out the size of the map's.
 *
 *  The change is one number, `along`, from 0 to 2:
 *    0       the 3D view as the player has it;
 *    0 to 1  the camera turning to look straight down with
 *            north up, over the middle of the map's picture,
 *            from the height at which its squares are the
 *            map's size (SCENE3D_HANDOVER_TURN_S);
 *    1 to 2  the map fading in over that picture
 *            (SCENE3D_HANDOVER_FADE_S), the camera still;
 *    2       the map alone.
 *  Going back runs the same way backwards, and either way
 *  can be turned round part way. From 1 up the map has the
 *  pointer and the keys; below 1 the 3D view has them.
 *********************************************************/

#ifndef SCENE3D_HANDOVER_H
#define SCENE3D_HANDOVER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Where the change lands: the nearest zoom of the map it goes to, as the
 * map's own zoom scale. A view too small for the map's squares at that zoom
 * to be smaller than the 3D view's at its furthest goes to the map's next
 * zoom out instead, so zooming out never brings the ground nearer
 * (scene3dHandoverMapRung). */
#define SCENE3D_HANDOVER_MAP_ZOOM 1.0f

/* Seconds the camera takes to turn straight down, and the picture to fade
 * from the one view to the other. */
#define SCENE3D_HANDOVER_TURN_S   0.30f
#define SCENE3D_HANDOVER_FADE_S   0.25f

typedef struct Scene3dHandover {
  float along; /* 0 the 3D view .. 2 the map */
  int   way;   /* +1 on the way to the map, -1 on the way back, 0 still */
} Scene3dHandover;

/* At the 3D view, still. */
void scene3dHandoverInit(Scene3dHandover *h);

/* Sets off for the map, or back to the 3D view, from wherever it is. */
void scene3dHandoverToMap(Scene3dHandover *h);
void scene3dHandoverTo3d(Scene3dHandover *h);

/* dt seconds further along the way it is going; it stops at either end. */
void scene3dHandoverStep(Scene3dHandover *h, float dt);

/* Put still at `seconds` from the 3D view, as Step would have it after that
 * long on the way to the map: 0 the 3D view, SCENE3D_HANDOVER_TURN_S
 * straight down, the two added together the map. For a host that keeps the
 * time of the change itself. */
void scene3dHandoverSetSeconds(Scene3dHandover *h, float seconds);

/* Anything but the 3D view as the player has it. */
bool scene3dHandoverActive(const Scene3dHandover *h);

/* The map has the pointer and the keys: from the start of the fade on. */
bool scene3dHandoverMapHasInput(const Scene3dHandover *h);

/* Going to the map, or there. */
bool scene3dHandoverTowardsMap(const Scene3dHandover *h);

/* How far the camera has turned to look straight down, 0..1, eased at both
 * ends. 1 for the whole fade and at the map. */
float scene3dHandoverTurn(const Scene3dHandover *h);

/* How much of the picture is the map, 0..1, eased at both ends. */
float scene3dHandoverFade(const Scene3dHandover *h);

/* How many pixels one square comes out across, for a camera looking straight
 * down from `distance` squares above it with a vertical field of view of
 * fovY radians, in a view viewH pixels tall; and the distance that gives
 * squarePx. */
float scene3dHandoverSquarePx(float distance, float fovY, float viewH);
float scene3dHandoverDistance(float squarePx, float fovY, float viewH);

/* The map zoom the change lands on, as an index into `ladder`, the map's
 * zoom scales from furthest to nearest, count of them, where a square is
 * tilePx pixels across at a scale of 1: the nearest at or further than
 * `wanted` whose squares are no bigger than squarePx3d, the 3D view's
 * squares at its furthest. 0, the furthest, when none is that small. */
int scene3dHandoverMapRung(const float *ladder, int count, float tilePx,
                           float wanted, float squarePx3d);

/* A host's 2D view as the change lines the 3D view up with it: the point of
 * the map at the middle of the 3D picture, in map squares, and how many of
 * the 3D picture's pixels a square of the 2D view is across. */
typedef struct Scene3dHandoverMap {
  float centreX, centreY;
  float squarePx;
} Scene3dHandoverMap;

/* What a frame of the change shows (scene3dHandoverShowOf). */
typedef struct Scene3dHandoverShow {
  float turn;        /* the camera's share of the way to straight down */
  float fade;        /* how much of the picture is the 2D view */
  float distance;    /* the camera's height over the 2D view's middle at
                        which its squares are the 2D view's size */
  bool  active;      /* anything of the change is on the picture */
  bool  scene;       /* the 3D scene is drawn: all but the 2D view alone */
  bool  mapHasInput; /* the 2D view has the pointer and the keys */
} Scene3dHandoverShow;

/* The frame of the change h is at, for a 3D picture viewH pixels tall over
 * the 2D view map. Still at the 3D view it is not active, draws the scene
 * and wants nothing of the camera. */
void scene3dHandoverShowOf(const Scene3dHandover *h,
                           const Scene3dHandoverMap *map, float viewH,
                           Scene3dHandoverShow *out);

/* The 2D zoom the change lands on, as an index into a host's ladder of zoom
 * scales (furthest to nearest, count of them, a square tilePx pixels across
 * at a scale of 1), for a 3D picture viewW x viewH pixels whose zoom goes
 * out no further than furthestZoom (a view's zoom, scene3dViewSetZoom): the
 * nearest at or further than SCENE3D_HANDOVER_MAP_ZOOM whose squares are no
 * bigger than the 3D view's from straight above at that zoom
 * (scene3dHandoverMapRung). */
int scene3dHandoverLanding(const float *ladder, int count, float tilePx,
                           float viewW, float viewH, float furthestZoom);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_HANDOVER_H */
