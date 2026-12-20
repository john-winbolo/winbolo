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
 *Name:          Scene3D Inset
 *Filename:      scene3d_inset.c
 *Purpose:
 *  The corner map's sizes and the camera wedge on it. See
 *  scene3d_inset.h.
 *********************************************************/

#include "scene3d_inset.h"

#include <math.h>

static const float kInsetSizes[SCENE3D_INSET_SIZES] = {
  SCENE3D_INSET_MIN_PX, 160.0f, 240.0f
};

float scene3dInsetChoiceSize(int choice) {
  if (choice < 0 || choice >= SCENE3D_INSET_SIZES) {
    choice = SCENE3D_INSET_MEDIUM;
  }
  return kInsetSizes[choice];
}

int scene3dInsetNearestChoice(float size) {
  int best = SCENE3D_INSET_MEDIUM;
  float bestDelta = 0.0f;
  int i;
  if (isnan(size)) {
    return SCENE3D_INSET_MEDIUM;
  }
  for (i = 0; i < SCENE3D_INSET_SIZES; i++) {
    float delta = fabsf(kInsetSizes[i] - size);
    if (i == 0 || delta < bestDelta) {
      best = i;
      bestDelta = delta;
    }
  }
  return best;
}

float scene3dInsetMaxSize(float sceneW, float sceneH) {
  float smaller = sceneW < sceneH ? sceneW : sceneH;
  float most = floorf(smaller / 3.0f);
  if (!(most >= SCENE3D_INSET_MIN_PX)) {
    most = SCENE3D_INSET_MIN_PX;
  }
  return most;
}

float scene3dInsetClampSize(float size, float sceneW, float sceneH) {
  float most = scene3dInsetMaxSize(sceneW, sceneH);
  if (isnan(size)) {
    size = scene3dInsetChoiceSize(SCENE3D_INSET_MEDIUM);
  }
  size = floorf(size + 0.5f);
  if (size < SCENE3D_INSET_MIN_PX) {
    size = SCENE3D_INSET_MIN_PX;
  }
  if (size > most) {
    size = most;
  }
  return size;
}

float scene3dInsetDragSize(float startSize, float dx, float dy) {
  /* The axis the pointer has gone further along decides, so the grip
     keeps up with the pointer along it. */
  float grow = fabsf(dx) >= fabsf(dy) ? dx : -dy;
  return startSize + grow;
}

void scene3dInsetWedge(float cx, float cy, float yaw, float length,
                       float halfAngle, float xy[6]) {
  float left = yaw - halfAngle;
  float right = yaw + halfAngle;
  xy[0] = cx;
  xy[1] = cy;
  xy[2] = cx + sinf(left) * length;
  xy[3] = cy - cosf(left) * length;
  xy[4] = cx + sinf(right) * length;
  xy[5] = cy - cosf(right) * length;
}

float scene3dInsetWedgeHalfAngle(float fovY, float viewW, float viewH) {
  float half;
  if (!(viewW > 0.0f) || !(viewH > 0.0f) || !(fovY > 0.0f)) {
    return SCENE3D_INSET_WEDGE_HALF_LEAST;
  }
  half = atanf(tanf(fovY * 0.5f) * viewW / viewH);
  if (!(half >= SCENE3D_INSET_WEDGE_HALF_LEAST)) {
    half = SCENE3D_INSET_WEDGE_HALF_LEAST;
  }
  if (half > SCENE3D_INSET_WEDGE_HALF_MOST) {
    half = SCENE3D_INSET_WEDGE_HALF_MOST;
  }
  return half;
}

void scene3dInsetWedgeArc(float cx, float cy, float yaw, float length,
                          float halfAngle, int count, float *xy) {
  int i;
  if (count < 2) {
    count = 2;
  }
  for (i = 0; i < count; i++) {
    float a = yaw - halfAngle + 2.0f * halfAngle * (float)i / (float)(count - 1);
    xy[i * 2]     = cx + sinf(a) * length;
    xy[i * 2 + 1] = cy - cosf(a) * length;
  }
}
