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
 *Name:          Scene3D detail
 *Filename:      scene3d_detail.c
 *Purpose:
 *  The quality levels' values and the helpers that read and
 *  set a Scene3dDetail by number (scene3d_detail.h).
 *********************************************************/

#include "scene3d_detail.h"

#include <string.h>

#include "scene3d_gpu.h" /* SCENE3D_QUALITY_*, SCENE3D_FOCUS_* */

/* What each quality level spends, a column for each of low, medium, high
 * and ultra. Each level draws as it did before the values were split out,
 * but for the anti-aliasing: 2 samples a pixel at low and 8 at ultra, where
 * every level had 4. A count the graphics card cannot draw falls to the most
 * it can below it (scene3dDetailSamplesUsable). */
const Scene3dDetail kScene3dDetailPresets[SCENE3D_PRESETS] = {
    /* low */
    {.samples = 2,
     .finish = 0,
     .shadows = SCENE3D_SHADOWS_LOW,
     .bloom = SCENE3D_BLOOM_OFF,
     .contact = SCENE3D_CONTACT_OFF,
     .trees = SCENE3D_TREES_LOW,
     .water = SCENE3D_WATER_FLAT,
     .lighting = 0,
     .effects = SCENE3D_EFFECTS_LOW,
     .pillSmoke = SCENE3D_PILL_SMOKE_NONE,
     .ambient = 0,
     .focusKinds = 0,
     .motion = 0,
     .shake = 0},
    /* medium */
    {.samples = 4,
     .finish = 1,
     .shadows = SCENE3D_SHADOWS_MEDIUM,
     .bloom = SCENE3D_BLOOM_LOW,
     .contact = SCENE3D_CONTACT_BASIC,
     .trees = SCENE3D_TREES_MEDIUM,
     .water = SCENE3D_WATER_FLAT,
     .lighting = 0,
     .effects = SCENE3D_EFFECTS_MEDIUM,
     .pillSmoke = SCENE3D_PILL_SMOKE_PUFFS,
     .ambient = 0,
     .focusKinds = 0,
     .motion = 1,
     .shake = 1},
    /* high */
    {.samples = 4,
     .finish = 1,
     .shadows = SCENE3D_SHADOWS_HIGH,
     .bloom = SCENE3D_BLOOM_MEDIUM,
     .contact = SCENE3D_CONTACT_BASIC,
     .trees = SCENE3D_TREES_HIGH,
     .water = SCENE3D_WATER_FLAT,
     .lighting = 0,
     .effects = SCENE3D_EFFECTS_HIGH,
     .pillSmoke = SCENE3D_PILL_SMOKE_PUFFS,
     .ambient = 1,
     .focusKinds = 0,
     .motion = 1,
     .shake = 1},
    /* ultra */
    {.samples = 8,
     .finish = 1,
     .shadows = SCENE3D_SHADOWS_HIGH,
     .bloom = SCENE3D_BLOOM_HIGH,
     .contact = SCENE3D_CONTACT_DETAILED,
     .trees = SCENE3D_TREES_HIGH,
     .water = SCENE3D_WATER_SWELL,
     .lighting = 1,
     .effects = SCENE3D_EFFECTS_FULL,
     .pillSmoke = SCENE3D_PILL_SMOKE_COLUMN,
     .ambient = 1,
     .focusKinds = 1,
     .motion = 1,
     .shake = 1},
};

void scene3dDetailPreset(int preset, Scene3dDetail *out) {
  if (out == NULL) {
    return;
  }
  if (preset < SCENE3D_PRESET_LOW) preset = SCENE3D_PRESET_LOW;
  if (preset > SCENE3D_PRESET_ULTRA) preset = SCENE3D_PRESET_ULTRA;
  *out = kScene3dDetailPresets[preset];
}

void scene3dDetailOfQuality(uint32_t quality, Scene3dDetail *out) {
  scene3dDetailPreset(quality == SCENE3D_QUALITY_LOW     ? SCENE3D_PRESET_LOW
                      : quality == SCENE3D_QUALITY_HIGH  ? SCENE3D_PRESET_HIGH
                      : quality == SCENE3D_QUALITY_ULTRA ? SCENE3D_PRESET_ULTRA
                                                         : SCENE3D_PRESET_MEDIUM,
                      out);
}

uint32_t scene3dDetailShadowSide(int shadows, uint32_t most) {
  if (shadows == SCENE3D_SHADOWS_OFF) {
    return 0;
  }
  uint32_t side = shadows == SCENE3D_SHADOWS_LOW    ? 1024u
                : shadows == SCENE3D_SHADOWS_HIGH   ? 4096u
                                                     : 2048u;
  if (most == 0) {
    return side;
  }
  uint32_t held = SCENE3D_SHADOW_SIDE_LEAST;
  while (held * 2u <= most && held * 2u <= side) {
    held *= 2u;
  }
  return held < side ? held : side;
}

int scene3dDetailLevels(int which) {
  switch (which) {
    case SCENE3D_DETAIL_SAMPLES:    return 4;
    case SCENE3D_DETAIL_SHADOWS:    return 4;
    case SCENE3D_DETAIL_BLOOM:      return 4;
    case SCENE3D_DETAIL_CONTACT:    return 3;
    case SCENE3D_DETAIL_TREES:      return 3;
    case SCENE3D_DETAIL_EFFECTS:    return 4;
    case SCENE3D_DETAIL_PILL_SMOKE: return 3;
    case SCENE3D_DETAIL_FINISH:
    case SCENE3D_DETAIL_WATER:
    case SCENE3D_DETAIL_LIGHTING:
    case SCENE3D_DETAIL_AMBIENT:
    case SCENE3D_DETAIL_FOCUS_KINDS:
    case SCENE3D_DETAIL_MOTION:
    case SCENE3D_DETAIL_SHAKE:      return 2;
    default:                        return 0;
  }
}

/* The field for a value other than the anti-aliasing, or NULL. */
static uint8_t *detailField(Scene3dDetail *d, int which) {
  switch (which) {
    case SCENE3D_DETAIL_FINISH:      return &d->finish;
    case SCENE3D_DETAIL_SHADOWS:     return &d->shadows;
    case SCENE3D_DETAIL_BLOOM:       return &d->bloom;
    case SCENE3D_DETAIL_CONTACT:     return &d->contact;
    case SCENE3D_DETAIL_TREES:       return &d->trees;
    case SCENE3D_DETAIL_WATER:       return &d->water;
    case SCENE3D_DETAIL_LIGHTING:    return &d->lighting;
    case SCENE3D_DETAIL_EFFECTS:     return &d->effects;
    case SCENE3D_DETAIL_PILL_SMOKE:  return &d->pillSmoke;
    case SCENE3D_DETAIL_AMBIENT:     return &d->ambient;
    case SCENE3D_DETAIL_FOCUS_KINDS: return &d->focusKinds;
    case SCENE3D_DETAIL_MOTION:      return &d->motion;
    case SCENE3D_DETAIL_SHAKE:       return &d->shake;
    default:                         return NULL;
  }
}

int scene3dDetailLevel(const Scene3dDetail *d, int which) {
  if (d == NULL || scene3dDetailLevels(which) == 0) {
    return -1;
  }
  if (which == SCENE3D_DETAIL_SAMPLES) {
    return d->samples >= 8 ? 3 : d->samples >= 4 ? 2 : d->samples >= 2 ? 1 : 0;
  }
  return *detailField((Scene3dDetail *)d, which);
}

void scene3dDetailSetLevel(Scene3dDetail *d, int which, int level) {
  int levels = scene3dDetailLevels(which);
  if (d == NULL || levels == 0) {
    return;
  }
  if (level < 0) level = 0;
  if (level > levels - 1) level = levels - 1;
  if (which == SCENE3D_DETAIL_SAMPLES) {
    d->samples = (uint8_t)(1 << level);
  } else {
    *detailField(d, which) = (uint8_t)level;
  }
}

static const char *const kNames[SCENE3D_DETAIL_COUNT] = {
    "antialiasing", "postprocessing", "shadows",   "bloom",
    "corners",      "trees",          "water",     "lighting",
    "effects",      "pillsmoke",      "ambient",   "focuskinds",
    "motion",       "shake"};

const char *scene3dDetailName(int which) {
  return which >= 0 && which < SCENE3D_DETAIL_COUNT ? kNames[which] : NULL;
}

int scene3dDetailByName(const char *name) {
  for (int i = 0; name != NULL && i < SCENE3D_DETAIL_COUNT; i++) {
    if (strcmp(name, kNames[i]) == 0) {
      return i;
    }
  }
  return -1;
}

uint32_t scene3dDetailFocusDrawn(const Scene3dDetail *d, uint32_t asked,
                                 float strength) {
  if (asked == SCENE3D_FOCUS_OFF || !(strength > 0.0f)) {
    return SCENE3D_FOCUS_OFF;
  }
  if (asked >= SCENE3D_FOCUS_KINDS || !d->focusKinds) {
    return SCENE3D_FOCUS_BUILT_IN;
  }
  return asked;
}

bool scene3dDetailSame(const Scene3dDetail *a, const Scene3dDetail *b) {
  for (int i = 0; i < SCENE3D_DETAIL_COUNT; i++) {
    if (scene3dDetailLevel(a, i) != scene3dDetailLevel(b, i)) {
      return false;
    }
  }
  return true;
}

void scene3dDetailCap(Scene3dDetail *d, const Scene3dDetail *cap) {
  for (int i = 0; d != NULL && cap != NULL && i < SCENE3D_DETAIL_COUNT; i++) {
    int most = scene3dDetailLevel(cap, i);
    if (scene3dDetailLevel(d, i) > most) {
      scene3dDetailSetLevel(d, i, most);
    }
  }
}

int scene3dDetailSamplesUsable(int wanted, unsigned supported) {
  int level = wanted >= 8 ? 3 : wanted >= 4 ? 2 : wanted >= 2 ? 1 : 0;
  while (level > 0 && !(supported & (1u << level))) {
    level--;
  }
  return 1 << level;
}

bool scene3dGroundPaceDue(Scene3dGroundPace *p, unsigned generation) {
  p->frames++;
  return !p->synced || p->owed || generation != p->generation ||
         p->frames >= 30;
}

void scene3dGroundPaceDone(Scene3dGroundPace *p, unsigned generation) {
  p->synced = true;
  p->owed = false;
  p->generation = generation;
  p->frames = 0;
}

bool scene3dGroundPaceDetail(Scene3dGroundPace *p, Scene3dDetail *have,
                             const Scene3dDetail *want) {
  bool changed = !scene3dDetailSame(have, want);
  *have = *want;
  if (changed) p->owed = true;
  return changed;
}
