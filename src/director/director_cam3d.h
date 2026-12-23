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
 *Name:          Director 3D Camera
 *Filename:      director_cam3d.h
 *Purpose:
 *  Where a director script's 3D camera is at a moment of a
 *  shot (director_file.h, camera lines): the lines read by
 *  the 3D benchmark's own reader (bench3d_play.h), each
 *  player named by name put in by the slot the host found,
 *  each track line's tank and each line's depth below the
 *  chase angle kept beside the line's key. Plain C with no
 *  window; the host hands what dirCam3dAt gives to the 3D
 *  view (WbvRender, through lvEmbed3dSetCamera).
 *********************************************************/

#ifndef DIRECTOR_CAM3D_H
#define DIRECTOR_CAM3D_H

#include <stdbool.h>
#include <stddef.h>

#include "director_file.h"
#include "../gui/sdl3/bench3d_play.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A 3d shot with no camera line: behind the followed player, as the 3D
 * view's own chase camera sits. */
#define DIR_CAM3D_DEFAULT_TILT 0.30f
#define DIR_CAM3D_DEFAULT_ZOOM 1.0f

typedef struct DirCam3d {
  Bench3dPlay play;
  /* Each of play's keys that is a track line: its player, else -1. */
  int   trackSlot[BENCH3D_PLAY_KEYS_MAX];
  /* Each key's depth below the chase angle, 0 to 1. */
  float low[BENCH3D_PLAY_KEYS_MAX];
} DirCam3d;

/* The camera at a moment. A subject is a tank (slot 0 or more) or the
 * place and facing given; a track subject sits at its tank but faces the
 * heading given, not the tank's. */
typedef struct DirCam3dAt {
  int   fromSlot, toSlot;
  float fromX, fromY, fromHeading;
  float toX, toY, toHeading;
  bool  fromTrack, toTrack;
  float share;   /* of the way from one to the other, 0 to 1 */
  float slide;   /* 0 low behind .. 1 straight down */
  float zoom;
  float low;     /* below the chase angle, 0 to 1 */
} DirCam3dAt;

/* The shot's camera lines read, with followSlot the shot's followed player
 * for a shot with none. nameSlot[i] is the slot of the player camera line i
 * names (shot->cameraName[i]), found by the host; it is not read for a line
 * that names nobody, and may be NULL for a shot whose lines name nobody.
 * False with err written when a line cannot be read. */
bool dirCam3dSet(DirCam3d *cam, const LvDirShot *shot, int followSlot,
                 const int *nameSlot, char *err, size_t errLen);

/* The camera t seconds into the recording. */
void dirCam3dAt(const DirCam3d *cam, double t, DirCam3dAt *out);

#ifdef __cplusplus
}
#endif

#endif /* DIRECTOR_CAM3D_H */
