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

#include <math.h>
#include <stddef.h>
#include <string.h>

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

/* ---- the half-size image of smoke and fire ---- */

bool scene3dWaysMeet(const float wayA[3], float sinA, float cosA,
                     const float wayB[3], float sinB, float cosB) {
  float between = wayA[0] * wayB[0] + wayA[1] * wayB[1] + wayA[2] * wayB[2];
  /* The cosine of the two angles added, both a quarter turn or less. */
  float reach = cosA * cosB - sinA * sinB;
  return between >= reach - 1e-4f;
}

/* How much of the smoke at a thing's own place counts as in front of it, and
 * how far its middle has to come forward, in its own reach, for all of it
 * to be. */
#define HALF_LEVEL 0.35f
#define HALF_PASS  1.0f

/* About how much of `t` the thing `o` would lie over, 0..1, were it nearer:
 * all of it where the two have one middle and `o` is the bigger, falling to
 * none where their balls no longer meet, as a soft lobe thins toward its
 * rim, and less the smaller `o` is beside it. */
static float halfCover(const Scene3dHalfThing *t, const Scene3dHalfThing *o) {
  if (o->anywhere) {
    return 1.0f;
  }
  float reachO = atan2f(o->sinReach, o->cosReach);
  float reachT = t->anywhere ? 1.0f : atan2f(t->sinReach, t->cosReach);
  float in = 1.0f;
  if (!t->anywhere) {
    float dot = t->way[0] * o->way[0] + t->way[1] * o->way[1] +
                t->way[2] * o->way[2];
    float between = acosf(dot > 1.0f ? 1.0f : dot < -1.0f ? -1.0f : dot);
    in = 1.0f - between / (reachO + reachT + 1e-6f);
  }
  if (in <= 0.0f) {
    return 0.0f;
  }
  float part = reachO < reachT ? reachO / reachT : 1.0f;
  return in * in * part * part;
}

/* How much of the smoke `o` is in front of `t`, 0..1. */
static float halfInFront(const Scene3dHalfThing *t, const Scene3dHalfThing *o) {
  float front = HALF_LEVEL + (t->away - o->away) /
                                 (HALF_PASS * o->sinReach * o->away + 1e-6f);
  return front < 0.0f ? 0.0f : front > 1.0f ? 1.0f : front;
}

void scene3dHalfStages(Scene3dHalfThing *things, int count) {
  for (int i = 0; i < count; i++) {
    Scene3dHalfThing *t = &things[i];
    if (t->smoke) {
      t->stage = SCENE3D_HALF_SMOKE;
      continue;
    }
    if (t->over || (t->fades && t->first == 0)) {
      t->stage = SCENE3D_HALF_AFTER;
      continue;
    }
    if (t->first != 0) {
      t->stage = t->first < 0 ? SCENE3D_HALF_BEFORE : SCENE3D_HALF_AFTER;
      continue;
    }
    /* How much of it shows through the smoke nearer than it, and how much
     * would through all the smoke. */
    float shown = 1.0f, least = 1.0f;
    for (int j = 0; j < count; j++) {
      const Scene3dHalfThing *o = &things[j];
      if (o->smoke) {
        float hides = o->thick * halfCover(t, o);
        if (hides > 0.0f) {
          shown *= 1.0f - hides * halfInFront(t, o);
          least *= 1.0f - hides;
        }
      }
    }
    t->stage = shown - least > 1.0f - shown ? SCENE3D_HALF_AFTER
                                            : SCENE3D_HALF_BEFORE;
  }
}

int scene3dHalfVeils(const Scene3dHalfThing *t, const Scene3dHalfThing *things,
                     int count, Scene3dHalfVeil *out) {
  int veils = 0;
  for (int i = 0; i < count; i++) {
    const Scene3dHalfThing *o = &things[i];
    if (!o->smoke ||
        (!t->anywhere && !o->anywhere &&
         !scene3dWaysMeet(t->way, t->sinReach, t->cosReach, o->way,
                          o->sinReach, o->cosReach))) {
      continue;
    }
    float hides = o->thick * halfInFront(t, o);
    if (hides <= 0.0f) {
      continue;
    }
    Scene3dHalfVeil *veil = &out[veils++];
    memcpy(veil->way, o->way, sizeof veil->way);
    veil->hides = hides;
    /* The two ways' difference, for the angle between them. */
    float less = 2.0f - 2.0f * o->cosReach;
    veil->reach = o->anywhere || less <= 0.0f ? 0.0f : sqrtf(less);
  }
  return veils;
}

float scene3dHalfShows(const Scene3dHalfVeil *veils, int count,
                       const float way[3]) {
  float shown = 1.0f;
  for (int i = 0; i < count; i++) {
    const Scene3dHalfVeil *veil = &veils[i];
    float in = 1.0f;
    if (veil->reach > 0.0f) {
      float x = way[0] - veil->way[0], y = way[1] - veil->way[1];
      float z = way[2] - veil->way[2];
      float off = x * x + y * y + z * z;
      if (off >= veil->reach * veil->reach) {
        continue;
      }
      in = 1.0f - sqrtf(off) / veil->reach;
    }
    shown *= 1.0f - veil->hides * in * in;
  }
  return shown;
}

int scene3dHalfSide(int side) {
  return side > 1 ? (side + 1) / 2 : 1;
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
