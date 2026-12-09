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
 *Name:          Scene3D drawer rules
 *Filename:      scene3d_gpu_plain.c
 *Purpose:
 *  The drawer's choices that need no GPU
 *  (scene3d_gpu_plain.h).
 *********************************************************/

#include "scene3d_gpu_plain.h"

#include <stddef.h>

/* ---- the kept transfer buffer ---- */

Scene3dStageWay scene3dStagePlace(Scene3dStage *stage, uint32_t capacity,
                                  uint32_t size, bool intoOpen,
                                  uint32_t *offset) {
  if (stage == NULL || offset == NULL || size > capacity) {
    return SCENE3D_STAGE_OWN;
  }
  uint32_t at = (stage->used + (SCENE3D_STAGE_ALIGN - 1u)) &
                ~(SCENE3D_STAGE_ALIGN - 1u);
  if (at >= stage->used && at <= capacity && size <= capacity - at) {
    *offset = at;
    stage->used = at + size;
    return SCENE3D_STAGE_PACK;
  }
  if (intoOpen && stage->cycledForOpen) {
    return SCENE3D_STAGE_OWN;
  }
  *offset = 0;
  stage->used = size;
  stage->cycledForOpen = intoOpen;
  return SCENE3D_STAGE_CYCLE;
}

void scene3dStageOpenDone(Scene3dStage *stage) {
  if (stage != NULL) {
    stage->cycledForOpen = false;
  }
}

/* ---- what a set of detail values needs ---- */

uint32_t scene3dDetailTargetNeeds(const Scene3dDetail *detail) {
  if (detail == NULL || !detail->finish) {
    return 0;
  }
  uint32_t needs = SCENE3D_NEEDS_BLURS;
  if (detail->effects >= SCENE3D_EFFECTS_FULL) {
    needs |= SCENE3D_NEEDS_SOLID;
  }
  if (detail->contact >= SCENE3D_CONTACT_DETAILED) {
    needs |= SCENE3D_NEEDS_DISTANCE;
  }
  return needs;
}

int scene3dDetailShadowMap(int shadows) {
  return shadows == SCENE3D_SHADOWS_OFF    ? -1
         : shadows == SCENE3D_SHADOWS_LOW  ? 0
         : shadows == SCENE3D_SHADOWS_HIGH ? 2
                                           : 1;
}

/* ---- a lost device ---- */

void scene3dLossInit(Scene3dLossCount *count, int32_t loseAfter) {
  if (count != NULL) {
    count->run = 0;
    count->firstMs = 0;
    count->good = 0;
    count->loseAfter = loseAfter;
    count->lost = false;
  }
}

int32_t scene3dLossAfterFromText(const char *text) {
  if (text == NULL || *text == '\0') {
    return -1;
  }
  int32_t value = 0;
  for (const char *c = text; *c != '\0'; c++) {
    if (*c < '0' || *c > '9' || value > 100000000) {
      return -1;
    }
    value = value * 10 + (int32_t)(*c - '0');
  }
  return value;
}

bool scene3dLossFrame(Scene3dLossCount *count, bool ok, uint64_t nowMs) {
  if (count == NULL) {
    return ok;
  }
  if (count->loseAfter >= 0 && count->good >= (uint32_t)count->loseAfter) {
    ok = false;
  }
  if (ok) {
    count->good++;
    count->run = 0;
    return ok;
  }
  if (count->run++ == 0) {
    count->firstMs = nowMs;
  }
  if (count->run >= SCENE3D_LOST_RUN && nowMs >= count->firstMs &&
      nowMs - count->firstMs >= SCENE3D_LOST_MS) {
    count->lost = true;
  }
  return ok;
}
