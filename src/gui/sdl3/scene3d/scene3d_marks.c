/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scene3d marks
 *Filename:      scene3d_marks.c
 *Purpose:
 *  See scene3d_marks.h.
 *********************************************************/

#include <math.h>
#include <stddef.h>

#include "scene3d_marks.h"

bool scene3dMarksBuildSquare(bool pointer, int pointerX, int pointerY,
                             bool cursorMode, int cursorX, int cursorY,
                             bool target, int targetX, int targetY,
                             Scene3dBuildSquare *out) {
  if (out == NULL) {
    return false;
  }
  if (cursorMode) {
    /* The player is steering it with the stick right now. */
    out->x = cursorX;
    out->y = cursorY;
    out->faint = false;
    return true;
  }
  if (pointer) {
    out->x = pointerX;
    out->y = pointerY;
    out->faint = false;
    return true;
  }
  if (target) {
    /* Where Build Now goes, with nothing on the picture moving it. */
    out->x = targetX;
    out->y = targetY;
    out->faint = true;
    return true;
  }
  return false;
}

Scene3dNotice scene3dMarksNotice(int32_t startDelay) {
  return startDelay > 0 ? SCENE3D_NOTICE_START_DELAY : SCENE3D_NOTICE_NONE;
}

long scene3dMarksStartSeconds(int32_t startDelay, int ticksPerSecond) {
  if (ticksPerSecond <= 0) {
    return 0;
  }
  return (long)(startDelay / ticksPerSecond);
}

/* How many halvings the search for the edge of what is in front takes: a
 * thousandth of the radius is past anything a picture can show. */
#define RING_SEARCH_STEPS 10

bool scene3dMarksGroundRing(Scene3dMarksProject project, const void *ctx,
                            float mapX, float mapY, float radiusSq, int count,
                            float (*out)[2]) {
  float sx = 0.0f, sy = 0.0f;
  if (project == NULL || out == NULL ||
      !project(ctx, mapX, mapY, &sx, &sy)) {
    return false;
  }
  if (count < 3) count = 3;
  if (count > SCENE3D_MARKS_RING_MAX) count = SCENE3D_MARKS_RING_MAX;
  for (int i = 0; i < count; i++) {
    float a = (float)i * 6.2831853f / (float)count;
    float dx = cosf(a), dy = sinf(a);
    float px = 0.0f, py = 0.0f;
    if (project(ctx, mapX + dx * radiusSq, mapY + dy * radiusSq, &px, &py)) {
      out[i][0] = px;
      out[i][1] = py;
      continue;
    }
    /* Behind the camera: the furthest point along this radius in front of
       it. The middle is in front, so there is one. */
    float in = 0.0f, past = radiusSq;
    out[i][0] = sx;
    out[i][1] = sy;
    for (int k = 0; k < RING_SEARCH_STEPS; k++) {
      float mid = (in + past) * 0.5f;
      if (project(ctx, mapX + dx * mid, mapY + dy * mid, &px, &py)) {
        in = mid;
        out[i][0] = px;
        out[i][1] = py;
      } else {
        past = mid;
      }
    }
  }
  return true;
}
