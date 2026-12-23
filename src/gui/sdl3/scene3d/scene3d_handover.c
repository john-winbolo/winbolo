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
 *Filename:      scene3d_handover.c
 *Purpose:
 *  The 3D view's change to the 2D map and back, as numbers.
 *  See scene3d_handover.h.
 *********************************************************/

#include "scene3d_handover.h"

#include <math.h>
#include <stddef.h>

#include "scene3d_camera.h" /* scene3dCameraTopDistance, SCENE3D_CAM_TOP_FOV */

#define HANDOVER_DEG_TO_RAD (3.14159265f / 180.0f)

static float handoverEase(float t) {
  if (!(t > 0.0f)) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

void scene3dHandoverInit(Scene3dHandover *h) {
  h->along = 0.0f;
  h->way = 0;
}

void scene3dHandoverToMap(Scene3dHandover *h) {
  h->way = h->along < 2.0f ? 1 : 0;
}

void scene3dHandoverTo3d(Scene3dHandover *h) {
  h->way = h->along > 0.0f ? -1 : 0;
}

void scene3dHandoverStep(Scene3dHandover *h, float dt) {
  if (h->way == 0 || !(dt > 0.0f) || !isfinite(dt)) return;
  /* In seconds from the 3D view, each half at its own pace: the turn below
     1, the fade above it. */
  const float total = SCENE3D_HANDOVER_TURN_S + SCENE3D_HANDOVER_FADE_S;
  float at = h->along <= 1.0f
                 ? h->along * SCENE3D_HANDOVER_TURN_S
                 : SCENE3D_HANDOVER_TURN_S +
                       (h->along - 1.0f) * SCENE3D_HANDOVER_FADE_S;
  at += (float)h->way * dt;
  if (at <= 0.0f) {
    at = 0.0f;
    h->way = 0;
  } else if (at >= total) {
    at = total;
    h->way = 0;
  }
  h->along = at <= SCENE3D_HANDOVER_TURN_S
                 ? at / SCENE3D_HANDOVER_TURN_S
                 : 1.0f + (at - SCENE3D_HANDOVER_TURN_S) /
                              SCENE3D_HANDOVER_FADE_S;
  if (h->way == 0) h->along = at > 0.0f ? 2.0f : 0.0f;
}

void scene3dHandoverSetSeconds(Scene3dHandover *h, float seconds) {
  const float total = SCENE3D_HANDOVER_TURN_S + SCENE3D_HANDOVER_FADE_S;
  h->way = 0;
  if (!(seconds > 0.0f)) {
    h->along = 0.0f;
  } else if (seconds >= total) {
    h->along = 2.0f;
  } else if (seconds <= SCENE3D_HANDOVER_TURN_S) {
    h->along = seconds / SCENE3D_HANDOVER_TURN_S;
  } else {
    h->along = 1.0f + (seconds - SCENE3D_HANDOVER_TURN_S) / SCENE3D_HANDOVER_FADE_S;
  }
}

bool scene3dHandoverActive(const Scene3dHandover *h) {
  return h->along > 0.0f || h->way > 0;
}

bool scene3dHandoverMapHasInput(const Scene3dHandover *h) {
  return h->along >= 1.0f;
}

bool scene3dHandoverTowardsMap(const Scene3dHandover *h) {
  return h->way > 0 || (h->way == 0 && h->along >= 2.0f);
}

float scene3dHandoverTurn(const Scene3dHandover *h) {
  return handoverEase(h->along);
}

float scene3dHandoverFade(const Scene3dHandover *h) {
  return handoverEase(h->along - 1.0f);
}

float scene3dHandoverSquarePx(float distance, float fovY, float viewH) {
  float across = 2.0f * distance * tanf(fovY * 0.5f);
  return across > 0.0f ? viewH / across : 0.0f;
}

float scene3dHandoverDistance(float squarePx, float fovY, float viewH) {
  float t = tanf(fovY * 0.5f);
  if (!(squarePx > 0.0f) || !(t > 0.0f)) return 0.0f;
  return viewH / (squarePx * 2.0f * t);
}

int scene3dHandoverMapRung(const float *ladder, int count, float tilePx,
                           float wanted, float squarePx3d) {
  int best = 0;
  for (int i = 0; i < count; i++) {
    if (ladder[i] <= wanted + 1e-4f &&
        ladder[i] * tilePx <= squarePx3d + 1e-4f) {
      best = i;
    }
  }
  return best;
}

void scene3dHandoverShowOf(const Scene3dHandover *h,
                           const Scene3dHandoverMap *map, float viewH,
                           Scene3dHandoverShow *out) {
  out->turn = scene3dHandoverTurn(h);
  out->fade = scene3dHandoverFade(h);
  out->mapHasInput = scene3dHandoverMapHasInput(h);
  out->active = out->turn > 0.0f || out->fade > 0.0f;
  out->distance = 0.0f;
  if (out->active && map != NULL) {
    out->distance = scene3dHandoverDistance(
        map->squarePx, SCENE3D_CAM_TOP_FOV * HANDOVER_DEG_TO_RAD, viewH);
  }
  /* Once the 2D view is the whole picture the scene is not drawn at all. */
  out->scene = !(out->active && out->fade >= 1.0f);
}

int scene3dHandoverLanding(const float *ladder, int count, float tilePx,
                           float viewW, float viewH, float furthestZoom) {
  /* The 3D squares at the furthest zoom, from straight above. */
  float furthest = scene3dCameraTopDistance(viewW, viewH) * furthestZoom;
  float squarePx = scene3dHandoverSquarePx(
      furthest, SCENE3D_CAM_TOP_FOV * HANDOVER_DEG_TO_RAD, viewH);
  return scene3dHandoverMapRung(ladder, count, tilePx,
                                SCENE3D_HANDOVER_MAP_ZOOM, squarePx);
}
