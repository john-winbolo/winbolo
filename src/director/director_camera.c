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
 *Filename:      director_camera.c
 *Purpose:
 *  See director_camera.h.
 *********************************************************/

#include "director_camera.h"

#include <string.h>

void dirCamReset(DirCam *cam, const LvDirShot *shot, int w, int h) {
  int i;

  memset(cam, 0, sizeof(*cam));
  for (i = 0; i < LV_DIR_MAPCAMS_MAX; i++) {
    cam->slot[i] = (shot != NULL && i < shot->mapCamCount) ? shot->mapCam[i].slot : -1;
  }
  cam->landX = cam->landY = DIR_CAM_MAP_SQUARES * 0.5f * DIR_CAM_SQUARE_PX;
  cam->landZoom = lvDirMapFitZoom(w, h, DIR_CAM_MAP_SQUARES, DIR_CAM_MAP_SQUARES);
}

void dirCamSetLand(DirCam *cam, int x0, int y0, int x1, int y1, int w, int h) {
  cam->landX = (float)(x0 + x1 + 1) * 0.5f * DIR_CAM_SQUARE_PX;
  cam->landY = (float)(y0 + y1 + 1) * 0.5f * DIR_CAM_SQUARE_PX;
  cam->landZoom = lvDirMapFitZoom(w, h, x1 - x0 + 1, y1 - y0 + 1);
}

void dirCamNoteTank(DirCam *cam, int slot, float x, float y) {
  if (slot < 0 || slot >= DIR_CAM_TANKS) return;
  cam->last[slot][0] = x;
  cam->last[slot][1] = y;
  cam->seen[slot] = true;
}

void dirCamSubject(const DirCam *cam, const LvDirShot *shot, int line, int followSlot,
                   float *x, float *y, float *zoom) {
  int slot = followSlot;

  *zoom = LV_DIR_DEFAULT_MAP_ZOOM;
  if (line >= 0) {
    const LvDirMapCam *mc = &shot->mapCam[line];
    if (mc->kind == LV_DIR_MAPCAM_LOOK) {
      *x = mc->x * DIR_CAM_SQUARE_PX;
      *y = mc->y * DIR_CAM_SQUARE_PX;
      *zoom = mc->zoom;
      return;
    }
    if (mc->kind == LV_DIR_MAPCAM_LAND) {
      *x = cam->landX;
      *y = cam->landY;
      *zoom = cam->landZoom;
      return;
    }
    slot = cam->slot[line];
    *zoom = mc->zoom;
  }
  /* A tank never seen is looked for in the middle of the land. */
  if (slot >= 0 && slot < DIR_CAM_TANKS && cam->seen[slot]) {
    *x = cam->last[slot][0];
    *y = cam->last[slot][1];
  } else {
    *x = cam->landX;
    *y = cam->landY;
  }
}

void dirCamMap(const DirCam *cam, const LvDirShot *shot, double t, int followSlot, int w,
               int h, float *zoom, float *x, float *y) {
  int from, to;
  float share, move, fx, fy, fz, tx, ty, tz, z, least;

  lvDirMapCamAt(shot, t, &from, &to, &share);
  dirCamSubject(cam, shot, from, followSlot, &fx, &fy, &fz);
  dirCamSubject(cam, shot, to, followSlot, &tx, &ty, &tz);
  /* A glide that zooms is a zoom about the one point that stays still. */
  move = lvDirMapCentreShare(fz, tz, share);
  *x = fx + (tx - fx) * move;
  *y = fy + (ty - fy) * move;
  z = lvDirMapZoomBlend(fz, tz, share);
  /* No further out than the map's 255 squares across and down. */
  least = (float)((w > h) ? w : h) / (255.0f * DIR_CAM_SQUARE_PX) * 1.0001f;
  if (z < least) z = least;
  if (z > LV_DIR_MAP_ZOOM_MAX) z = LV_DIR_MAP_ZOOM_MAX;
  *zoom = z;
}

void dirCamClassic(const DirCam *cam, const LvDirShot *shot, double t, int followSlot,
                   float *x, float *y) {
  int from, to;
  float share, fx, fy, tx, ty, zoom;

  lvDirMapCamAt(shot, t, &from, &to, &share);
  dirCamSubject(cam, shot, from, followSlot, &fx, &fy, &zoom);
  dirCamSubject(cam, shot, to, followSlot, &tx, &ty, &zoom);
  *x = fx + (tx - fx) * share;
  *y = fy + (ty - fy) * share;
}
