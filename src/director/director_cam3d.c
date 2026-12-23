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
 *Filename:      director_cam3d.c
 *Purpose:
 *  See director_cam3d.h.
 *********************************************************/

#include "director_cam3d.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool dirCam3dSet(DirCam3d *cam, const LvDirShot *shot, int followSlot,
                 const int *nameSlot, char *err, size_t errLen) {
  size_t textLen = (size_t)LV_DIR_CAMERAS_MAX * (LV_DIR_LINE_MAX + 16);
  char *text;
  size_t n = 0;
  int i, bad, badLine = 0;

  memset(cam, 0, sizeof(*cam));
  for (i = 0; i < BENCH3D_PLAY_KEYS_MAX; i++) {
    cam->trackSlot[i] = -1;
    cam->low[i] = 0.0f;
  }
  bench3dPlayDefaults(&cam->play);
  if (shot->cameraCount == 0) {
    cam->play.keys[0].slot = followSlot;
    cam->play.keys[0].slide = DIR_CAM3D_DEFAULT_TILT;
    cam->play.keys[0].zoom = DIR_CAM3D_DEFAULT_ZOOM;
    return true;
  }
  text = (char *)malloc(textLen);
  if (text == NULL) {
    snprintf(err, errLen, "out of memory for the 3D camera");
    return false;
  }
  text[0] = '\0';
  for (i = 0; i < shot->cameraCount; i++) {
    char line[LV_DIR_LINE_MAX + 64];
    int w;
    if (!shot->cameraTrack[i] && shot->cameraName[i][0] != '\0') {
      /* "camera TIME follow 0 REST": the 0 stands for the player named. */
      char rest[LV_DIR_LINE_MAX];
      char time[32];
      if (nameSlot == NULL ||
          sscanf(shot->camera[i], "camera %31s follow 0 %159[^\n]", time, rest) != 2) {
        snprintf(err, errLen, "camera line %d could not be read again", i + 1);
        free(text);
        return false;
      }
      snprintf(line, sizeof(line), "camera %s follow %d %s", time, nameSlot[i], rest);
    } else {
      /* A track line is read as the look line it is kept as; its tank goes to
         its key below. */
      snprintf(line, sizeof(line), "%s", shot->camera[i]);
    }
    w = snprintf(text + n, textLen - n, "%s\n", line);
    if (w < 0 || (size_t)w >= textLen - n) {
      snprintf(err, errLen, "the 3D camera's lines are too long");
      free(text);
      return false;
    }
    n += (size_t)w;
  }
  bad = bench3dPlayParse(text, n, &cam->play, &badLine);
  free(text);
  if (bad > 0) {
    snprintf(err, errLen, "the 3D view's camera could not read its line %d: %s", badLine,
             shot->camera[badLine > 0 ? badLine - 1 : 0]);
    return false;
  }
  /* The keys are the lines in order of time, lines of one time in the order
     written, as bench3dPlayParse puts them: each track line's tank, and each
     line's depth below chase, goes to its key. */
  {
    int order[LV_DIR_CAMERAS_MAX];
    const float *at = shot->cameraAt;
    int count = shot->cameraCount, j;
    for (i = 0; i < count; i++) order[i] = i;
    for (i = 1; i < count; i++) {
      int o = order[i];
      for (j = i - 1; j >= 0 && at[order[j]] > at[o]; j--) order[j + 1] = order[j];
      order[j + 1] = o;
    }
    for (i = 0; i < count && i < cam->play.keyCount && i < BENCH3D_PLAY_KEYS_MAX; i++) {
      int line = order[i];
      cam->low[i] = shot->cameraLow[line];
      if (!shot->cameraTrack[line]) continue;
      if (shot->cameraName[line][0] != '\0') {
        if (nameSlot == NULL) {
          snprintf(err, errLen, "camera line %d names a player nobody found", line + 1);
          return false;
        }
        cam->trackSlot[i] = nameSlot[line];
      } else {
        cam->trackSlot[i] = shot->cameraTrackSlot[line];
      }
    }
  }
  return true;
}

void dirCam3dAt(const DirCam3d *cam, double t, DirCam3dAt *out) {
  Bench3dPlayCam at;
  float ft = (float)t;
  int to = 0, from, i;

  bench3dPlayCamAt(&cam->play, ft, &at);
  /* The lines in force, as bench3dPlayCamAt finds them. */
  for (i = 1; i < cam->play.keyCount && i < BENCH3D_PLAY_KEYS_MAX; i++) {
    if (cam->play.keys[i].t <= ft) to = i;
  }
  from = to > 0 ? to - 1 : to;
  out->fromSlot = at.fromSlot;
  out->fromX = at.fromX;
  out->fromY = at.fromY;
  out->fromHeading = at.fromHeading;
  out->toSlot = at.toSlot;
  out->toX = at.toX;
  out->toY = at.toY;
  out->toHeading = at.toHeading;
  out->share = at.share;
  out->slide = at.slide;
  out->zoom = at.zoom;
  /* A track line: the tank's place, the line's own facing. */
  out->fromTrack = cam->trackSlot[from] >= 0;
  out->toTrack = cam->trackSlot[to] >= 0;
  if (out->fromTrack) out->fromSlot = cam->trackSlot[from];
  if (out->toTrack) out->toSlot = cam->trackSlot[to];
  out->low = cam->low[from] + (cam->low[to] - cam->low[from]) * at.share;
}
