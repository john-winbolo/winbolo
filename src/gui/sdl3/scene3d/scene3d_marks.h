/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scene3d marks
 *Filename:      scene3d_marks.h
 *Purpose:
 *  The decisions behind marks the classic view and the full
 *  screen map draw over the game, made the same way for the
 *  3D view: which build square is marked and whether it is
 *  faint, when the start delay's notice covers the picture,
 *  and where a ring lying on the ground round a point falls
 *  in the picture. No GPU and no SDL renderer, so the unit
 *  tests run them as they are.
 *********************************************************/

#ifndef SCENE3D_MARKS_H
#define SCENE3D_MARKS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The square a build goes to, as the 3D view marks it this frame. */
typedef struct Scene3dBuildSquare {
  int  x, y;   /* map square */
  bool faint;  /* a target locked in with nothing steering it */
} Scene3dBuildSquare;

/* Which square the 3D view marks, by the full screen map's rule
 * (overview_view.cpp): the build cursor's square, solid, while cursor mode is
 * on; otherwise the square the pointer has chosen on the picture, solid; and
 * with the pointer off the picture, the target last locked in, faint. Each
 * square is read, never chosen, here.
 *
 *   pointer    - the pointer has chosen (pointerX, pointerY) on the picture
 *   cursorMode - cursor mode is on, at (cursorX, cursorY)
 *                (buildCursorGetTile)
 *   target     - a target is locked in at (targetX, targetY)
 *                (buildCursorGetTargetTile)
 *
 * False, with nothing written, when there is nothing to mark. */
bool scene3dMarksBuildSquare(bool pointer, int pointerX, int pointerY,
                             bool cursorMode, int cursorX, int cursorY,
                             bool target, int targetX, int targetY,
                             Scene3dBuildSquare *out);

/* What the classic view puts over its picture instead of the game: the start
 * delay's countdown on black. */
typedef enum Scene3dNotice {
  SCENE3D_NOTICE_NONE,
  SCENE3D_NOTICE_START_DELAY   /* "Game Starts in X" over black */
} Scene3dNotice;

/* The notice the classic view would show this frame: the start delay's
 * countdown, with the picture blacked out, while the delay lasts. */
Scene3dNotice scene3dMarksNotice(int32_t startDelay);

/* The whole seconds the countdown shows for a start delay of this many game
 * ticks, as the classic view counts them. */
long scene3dMarksStartSeconds(int32_t startDelay, int ticksPerSecond);

/* Where a point of the ground is in the picture: the 3D view's projection
 * (scene3dViewProject at no lift) or a stand-in for it. False for a point
 * behind the camera. */
typedef bool (*Scene3dMarksProject)(const void *ctx, float mapX, float mapY,
                                    float *sx, float *sy);

/* The most points scene3dMarksGroundRing lays a ring with. */
#define SCENE3D_MARKS_RING_MAX 128

/* A circle lying on the ground round (mapX, mapY), radiusSq map squares
 * across from its middle, as `count` points in the picture going round it
 * (count is held to 3..SCENE3D_MARKS_RING_MAX). Where the circle passes
 * behind the camera, the point is pulled in along its radius to the furthest
 * point there that is in front: such a point is off the picture, close to the
 * camera, so a band out to it still covers what the circle would. False when
 * even the middle is behind the camera. */
bool scene3dMarksGroundRing(Scene3dMarksProject project, const void *ctx,
                            float mapX, float mapY, float radiusSq, int count,
                            float (*out)[2]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_MARKS_H */
