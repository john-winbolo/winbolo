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
 *Name:          Director Camera
 *Filename:      director_camera.h
 *Purpose:
 *  Where a director script's map camera looks at a moment
 *  of a shot (director_file.h, mapcam lines): the place
 *  and zoom each line names, a followed tank where it was
 *  last seen, the land's middle for a tank never seen,
 *  and the glide between two lines. Plain C with no window:
 *  the host tells it where the tanks are, entry by entry,
 *  and turns what it gives into a view (WbvRender through
 *  the embedded reel, or a clip player in the game).
 *
 *  Places are in pixels of the map at a zoom of 1, 16 a
 *  square; a zoom of 1 draws a square 16 pixels across.
 *********************************************************/

#ifndef DIRECTOR_CAMERA_H
#define DIRECTOR_CAMERA_H

#include <stdbool.h>

#include "director_file.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The players a recording can hold. */
#define DIR_CAM_TANKS 16
/* A square's side in pixels at a zoom of 1, and the squares across the map. */
#define DIR_CAM_SQUARE_PX   16
#define DIR_CAM_MAP_SQUARES 256

typedef struct DirCam {
  /* Each mapcam line's player, found by the host at the shot's start: the
     line's slot, or the slot of the player the line names. */
  int   slot[LV_DIR_MAPCAMS_MAX];
  /* Where each tank was last seen. */
  bool  seen[DIR_CAM_TANKS];
  float last[DIR_CAM_TANKS][2];
  /* The land's middle and the zoom that shows it all in the picture. */
  float landX, landY, landZoom;
} DirCam;

/* Every tank unseen, each line's player its slot, and the land the whole
 * map. */
void dirCamReset(DirCam *cam, const LvDirShot *shot, int w, int h);

/* The land: the box round all that is not deep sea, in squares (x0, y0 to x1,
 * y1, both ends in), for a w x h picture. */
void dirCamSetLand(DirCam *cam, int x0, int y0, int x1, int y1, int w, int h);

/* A tank seen at (x, y). */
void dirCamNoteTank(DirCam *cam, int slot, float x, float y);

/* What mapcam line `line` of shot looks at, and its zoom: the followed
 * player's tank (followSlot) for -1, a shot with no mapcam line. */
void dirCamSubject(const DirCam *cam, const LvDirShot *shot, int line, int followSlot,
                   float *x, float *y, float *zoom);

/* The map's camera at t seconds of the recording, for a w x h picture: its
 * zoom, held between the one that shows the map's 255 squares and
 * LV_DIR_MAP_ZOOM_MAX, and the middle of the picture. */
void dirCamMap(const DirCam *cam, const LvDirShot *shot, double t, int followSlot, int w,
               int h, float *zoom, float *x, float *y);

/* The middle of a classic shot's view at t: where its mapcam lines put it,
 * gliding between them as the map's camera does, with no zoom. */
void dirCamClassic(const DirCam *cam, const LvDirShot *shot, double t, int followSlot,
                   float *x, float *y);

#ifdef __cplusplus
}
#endif

#endif /* DIRECTOR_CAMERA_H */
