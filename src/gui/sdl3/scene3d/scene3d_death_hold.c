/*
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Scene3D Death Hold
 *Filename:      scene3d_death_hold.c
 *Purpose:
 *  The 3D view's timing of the black after the player's
 *  own tank dies. See scene3d_death_hold.h.
 *********************************************************/

#include "scene3d_death_hold.h"

#include <stddef.h>

#include "global.h"

int scene3dDeathHoldBlackTicks(int ticksPerSecond) {
  return SCENE3D_DEATH_HOLD_TICKS -
         SCENE3D_DEATH_FADE_MS * ticksPerSecond / 1000;
}

void scene3dDeathHoldStep(Scene3dDeathHold *h, bool black, int lastDeath,
                          bool sank, int wait, int ticksPerSecond) {
  if (h == NULL) return;
  if (!black) {
    h->wasBlack = false;
    h->held = false;
  } else if (!h->wasBlack) {
    h->wasBlack = true;
    h->held = lastDeath == LAST_DEATH_BY_DEEPSEA ||
              lastDeath == LAST_DEATH_BY_SHELL ||
              lastDeath == LAST_DEATH_BY_MINES || sank;
  }
  if (!h->held) wait = 0;
  h->shown = h->held && wait > SCENE3D_DEATH_HOLD_TICKS;
  if (!h->held) {
    h->seen = false;
  } else if (h->shown) {
    h->seen = true;
  }
  h->fading = h->seen && !h->shown &&
              wait > scene3dDeathHoldBlackTicks(ticksPerSecond);
}

bool scene3dDeathHoldBlack(const Scene3dDeathHold *h, bool black) {
  return black && !(h != NULL && h->shown);
}

bool scene3dDeathHoldSceneOff(const Scene3dDeathHold *h, bool black) {
  return scene3dDeathHoldBlack(h, black) && !(h != NULL && h->fading);
}
