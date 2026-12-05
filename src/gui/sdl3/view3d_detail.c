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
 *Name:          3D view quality choice
 *Filename:      view3d_detail.c
 *Purpose:
 *  The player's 3D quality and its Custom values
 *  (view3d_detail.h).
 *********************************************************/

#include "view3d_detail.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../common/prefs.h"

#define VIEW3D_SECTION "WINDOW"

void view3dQualityDefaults(View3dQuality *q) {
  if (q == NULL) {
    return;
  }
  q->choice = SCENE3D_PRESET_MEDIUM;
  q->chosen = false;
  q->customSet = false;
  scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, &q->custom);
}

void view3dQualityPick(View3dQuality *q, int choice) {
  if (q == NULL || choice < 0 || choice >= VIEW3D_QUALITY_CHOICES) {
    return;
  }
  if (choice == VIEW3D_QUALITY_CUSTOM && !q->customSet) {
    /* Where the player was: the level showing until now. */
    scene3dDetailPreset(q->choice < VIEW3D_QUALITY_CUSTOM
                            ? q->choice
                            : SCENE3D_PRESET_MEDIUM,
                        &q->custom);
    q->customSet = true;
  }
  q->choice = choice;
  q->chosen = true;
}

void view3dQualityShown(const View3dQuality *q, Scene3dDetail *out) {
  if (out == NULL) {
    return;
  }
  if (q == NULL) {
    scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, out);
  } else if (q->choice == VIEW3D_QUALITY_CUSTOM) {
    *out = q->custom;
  } else {
    scene3dDetailPreset(q->choice, out);
  }
}

void view3dQualitySetCustom(View3dQuality *q, int which, int level) {
  if (q == NULL || q->choice != VIEW3D_QUALITY_CUSTOM || which < 0 ||
      which >= SCENE3D_DETAIL_CUSTOM) {
    return;
  }
  scene3dDetailSetLevel(&q->custom, which, level);
  q->customSet = true;
}

void view3dQualityInEffect(const View3dQuality *q, bool tankMotion,
                           bool cameraShake, Scene3dDetail *out) {
  if (out == NULL) {
    return;
  }
  view3dQualityShown(q, out);
  if (q != NULL && q->choice == VIEW3D_QUALITY_CUSTOM) {
    out->focusKinds = 1;
  }
  out->motion = tankMotion ? 1 : 0;
  out->shake = cameraShake ? 1 : 0;
}

static const char *const kKeys[SCENE3D_DETAIL_CUSTOM] = {
    "3D View Custom Anti-aliasing",
    "3D View Custom Post-processing",
    "3D View Custom Shadows",
    "3D View Custom Bloom",
    "3D View Custom Corner Shading",
    "3D View Custom Trees",
    "3D View Custom Water",
    "3D View Custom Lighting",
    "3D View Custom Effects",
    "3D View Custom Pillbox Smoke",
    "3D View Custom Ambient Life",
};

const char *view3dDetailKey(int which) {
  return which >= 0 && which < SCENE3D_DETAIL_CUSTOM ? kKeys[which] : NULL;
}

void view3dQualityRead(View3dQuality *q) {
  char buff[64];
  if (q == NULL) {
    return;
  }
  view3dQualityDefaults(q);
  /* No key at all is a player who has never chosen: Medium, and nothing
     written until they do. */
  prefsGetString(VIEW3D_SECTION, "3D View Quality", "", buff, sizeof buff);
  q->chosen = buff[0] != '\0';
  q->choice = q->chosen ? atoi(buff) : SCENE3D_PRESET_MEDIUM;
  if (q->choice < 0 || q->choice >= VIEW3D_QUALITY_CHOICES) {
    q->choice = SCENE3D_PRESET_MEDIUM;
  }
  prefsGetString(VIEW3D_SECTION, "3D View Custom Set", "No", buff,
                 sizeof buff);
  q->customSet = buff[0] == 'Y' || buff[0] == 'y';
  for (int i = 0; i < SCENE3D_DETAIL_CUSTOM; i++) {
    prefsGetString(VIEW3D_SECTION, kKeys[i], "", buff, sizeof buff);
    if (buff[0] == '\0') {
      continue;
    }
    char *end = NULL;
    long value = strtol(buff, &end, 10);
    if (end == buff || *end != '\0') {
      continue;
    }
    if (i == SCENE3D_DETAIL_SAMPLES) {
      /* Kept as the count of samples. */
      if (value != 1 && value != 2 && value != 4 && value != 8) continue;
      q->custom.samples = (uint8_t)value;
    } else if (value >= 0 && value < scene3dDetailLevels(i)) {
      scene3dDetailSetLevel(&q->custom, i, (int)value);
    }
  }
  /* Custom chosen in a file that has no values for it: the medium level's,
     as if picked from there. */
  if (q->choice == VIEW3D_QUALITY_CUSTOM) {
    q->customSet = true;
  }
}

void view3dQualityWrite(const View3dQuality *q) {
  char buff[16];
  if (q == NULL) {
    return;
  }
  if (q->chosen) {
    snprintf(buff, sizeof buff, "%d", q->choice);
    prefsSetString(VIEW3D_SECTION, "3D View Quality", buff);
  }
  prefsSetString(VIEW3D_SECTION, "3D View Custom Set",
                 q->customSet ? "Yes" : "No");
  if (!q->customSet) {
    return;
  }
  for (int i = 0; i < SCENE3D_DETAIL_CUSTOM; i++) {
    int value = i == SCENE3D_DETAIL_SAMPLES ? q->custom.samples
                                            : scene3dDetailLevel(&q->custom, i);
    snprintf(buff, sizeof buff, "%d", value);
    prefsSetString(VIEW3D_SECTION, kKeys[i], buff);
  }
}

bool view3dWindRead(void) {
  char buff[16];
  prefsGetString(VIEW3D_SECTION, VIEW3D_WIND_KEY, "Yes", buff, sizeof buff);
  return buff[0] != 'N' && buff[0] != 'n';
}

void view3dWindWrite(bool on) {
  prefsSetString(VIEW3D_SECTION, VIEW3D_WIND_KEY, on ? "Yes" : "No");
}
