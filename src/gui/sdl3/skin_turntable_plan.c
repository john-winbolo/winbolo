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
 *Name:          Skin Turntable Plan
 *Filename:      skin_turntable_plan.c
 *Purpose:
 *  See skin_turntable_plan.h.
 *********************************************************/

#include "skin_turntable_plan.h"

#include <string.h>

#include "tilenum.h"

/* Copies src into a buffer of size bytes, always ended. */
static void copyText(char *dst, size_t size, const char *src) {
  size_t n = 0;
  if (src != NULL) {
    n = strlen(src);
    if (n >= size) n = size - 1;
    memcpy(dst, src, n);
  }
  dst[n] = '\0';
}

void skinTurntableTargetFor(SkinTurntableTarget *out, const char *rowId,
                            const char *rowPath, const char *activeId,
                            uint64_t activeSerial, bool standIn) {
  bool rowDefault = rowId == NULL || rowId[0] == '\0';
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof *out);
  if (standIn) {
    /* The stand-in skin is drawn for every skin, by every host. */
    out->kind = SKIN_TURNTABLE_ACTIVE;
    out->serial = activeSerial;
    return;
  }
  if (rowDefault) {
    out->kind = SKIN_TURNTABLE_BUILT_IN;
    return;
  }
  if (activeId != NULL && activeSerial != 0 && strcmp(rowId, activeId) == 0) {
    out->kind = SKIN_TURNTABLE_ACTIVE;
    out->serial = activeSerial;
    return;
  }
  if (rowPath == NULL || rowPath[0] == '\0') {
    /* Nowhere to read it from (a Workshop skin still downloading): the
       built-in look, which is what the game would draw. */
    out->kind = SKIN_TURNTABLE_BUILT_IN;
    return;
  }
  out->kind = SKIN_TURNTABLE_OTHER;
  copyText(out->path, sizeof out->path, rowPath);
}

bool skinTurntableTargetSame(const SkinTurntableTarget *a,
                             const SkinTurntableTarget *b) {
  if (a == NULL || b == NULL || a->kind != b->kind) {
    return false;
  }
  switch (a->kind) {
    case SKIN_TURNTABLE_ACTIVE:
      return a->serial == b->serial;
    case SKIN_TURNTABLE_OTHER:
      return strcmp(a->path, b->path) == 0;
    default:
      return true;
  }
}

bool skinTurntableIs2dOnly(bool holds3d, int keys) {
  return !holds3d && keys <= 0;
}

bool skinTurntableNote(SkinTurntableKind kind, bool only2d) {
  return kind != SKIN_TURNTABLE_BUILT_IN && only2d;
}

void skinTurntableScene(OverviewMap *om, screenTanks *tanks, float *cx,
                        float *cy) {
  if (om != NULL) {
    memset(om, 0, sizeof *om);
    memset(om->tile, OVERVIEW_UNSEEN, sizeof om->tile);
    memset(om->under, OVERVIEW_UNSEEN, sizeof om->under);
    for (int x = SKIN_TURNTABLE_LEFT;
         x < SKIN_TURNTABLE_LEFT + SKIN_TURNTABLE_PATCH; x++) {
      for (int y = SKIN_TURNTABLE_TOP;
           y < SKIN_TURNTABLE_TOP + SKIN_TURNTABLE_PATCH; y++) {
        om->tile[x][y] = GRASS;
        om->flags[x][y] = (BYTE)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT);
      }
    }
    /* The player's own side's pillbox, whole, on grass; a forest square
       alone among grass; the player's own base. */
    om->tile[SKIN_TURNTABLE_PILL_X][SKIN_TURNTABLE_PILL_Y] = PILL_GOOD_15;
    om->under[SKIN_TURNTABLE_PILL_X][SKIN_TURNTABLE_PILL_Y] = GRASS;
    om->tile[SKIN_TURNTABLE_TREE_X][SKIN_TURNTABLE_TREE_Y] = FOREST_SINGLE;
    om->tile[SKIN_TURNTABLE_BASE_X][SKIN_TURNTABLE_BASE_Y] = BASE_GOOD;
    om->generation = 1;
    om->seenCount = SKIN_TURNTABLE_PATCH * SKIN_TURNTABLE_PATCH;
  }
  if (tanks != NULL) {
    memset(tanks, 0, sizeof *tanks);
    screenPosTank *t = &tanks->pos[tanks->numTanksScreen++];
    /* The list gives a tank by its picture's corner, half a square before
       its middle: the middle of the square. Facing south east, its side
       to the camera as the turn begins. */
    t->mx = SKIN_TURNTABLE_TANK_X;
    t->my = SKIN_TURNTABLE_TANK_Y;
    t->angle = 5u * 16u;
    t->frame = (BYTE)(TANK_SELF_0 + 5);
    t->playerNum = 0;
  }
  if (cx != NULL) *cx = (float)SKIN_TURNTABLE_TANK_X + 0.5f;
  if (cy != NULL) *cy = (float)SKIN_TURNTABLE_TANK_Y + 0.5f;
}

float skinTurntableHeading(float turnSeconds) {
  const float turn = 6.28318531f;
  float t = turnSeconds / SKIN_TURNTABLE_TURN_SECONDS;
  t -= (float)(int)t;
  if (t < 0.0f) t += 1.0f;
  return t * turn;
}

bool skinTurntableDue(uint32_t lastMs, uint32_t nowMs) {
  return lastMs == 0 || nowMs - lastMs >= 1000u / SKIN_TURNTABLE_FPS;
}

bool skinTurntableUnseen(uint32_t lastDrawnMs, uint32_t nowMs) {
  return lastDrawnMs != 0 && nowMs - lastDrawnMs > SKIN_TURNTABLE_UNSEEN_MS;
}

void skinTurntablePlanReset(SkinTurntablePlan *plan) {
  if (plan != NULL) {
    memset(plan, 0, sizeof *plan);
  }
}

void skinTurntablePlanWant(SkinTurntablePlan *plan,
                           const SkinTurntableTarget *target, uint32_t nowMs) {
  if (plan == NULL || target == NULL) {
    return;
  }
  if (plan->haveWanted && skinTurntableTargetSame(&plan->wanted, target)) {
    return;
  }
  plan->wanted = *target;
  plan->haveWanted = true;
  plan->wantedSince = nowMs;
}

SkinTurntableStep skinTurntablePlanStep(SkinTurntablePlan *plan,
                                        uint32_t nowMs) {
  if (plan == NULL || !plan->haveWanted) {
    return SKIN_TURNTABLE_WAIT;
  }
  if (plan->busy) {
    if (!plan->calledOff &&
        !skinTurntableTargetSame(&plan->making, &plan->wanted)) {
      plan->calledOff = true;
      return SKIN_TURNTABLE_CALL_OFF;
    }
    return SKIN_TURNTABLE_WAIT;
  }
  if (plan->haveShown && skinTurntableTargetSame(&plan->shown, &plan->wanted)) {
    return SKIN_TURNTABLE_WAIT;
  }
  /* The first picture is not held back: there is nothing to show yet. */
  if (plan->haveShown && nowMs - plan->wantedSince < SKIN_TURNTABLE_SETTLE_MS) {
    return SKIN_TURNTABLE_WAIT;
  }
  plan->making = plan->wanted;
  plan->busy = true;
  plan->calledOff = false;
  plan->started++;
  return SKIN_TURNTABLE_START;
}

bool skinTurntablePlanDone(SkinTurntablePlan *plan) {
  if (plan == NULL || !plan->busy) {
    return false;
  }
  plan->busy = false;
  if (plan->calledOff ||
      !skinTurntableTargetSame(&plan->making, &plan->wanted)) {
    plan->calledOff = false;
    return false;
  }
  plan->shown = plan->making;
  plan->haveShown = true;
  return true;
}

bool skinTurntablePlanLoading(const SkinTurntablePlan *plan) {
  return plan != NULL && plan->haveWanted &&
         (!plan->haveShown ||
          !skinTurntableTargetSame(&plan->shown, &plan->wanted));
}

int skinTurntableShadowSide(int side) {
  if (side < 1) {
    side = 1;
  }
  long want = (long)side * SKIN_TURNTABLE_SHADOW_TEXELS;
  int most = SKIN_TURNTABLE_SHADOW_LEAST;
  while (most < want && most < SKIN_TURNTABLE_SHADOW_LARGEST) {
    most *= 2;
  }
  return most < want ? 0 : most;
}
