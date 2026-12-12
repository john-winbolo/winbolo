/*
 * $Id$
 *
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
*Name:          Allience
*Filename:      Allience.c
*Author:        John Morrison
*Creation Date: 18/02/99
*Last Modified: 18/2/99
*Purpose:
*  Handles allience. Who is allied to who etc. Backed by a
*  bitmask: bit N set => allied to player N.
*********************************************************/

#include "lv_global.h"
#include "lv_allience.h"

allience lv_allienceCreate(void) {
  return 0;
}

void lv_allienceDestroy(allience *value) {
  *value = 0;
}

/* A player number past the set's bits, which only a damaged recording
   gives, is ignored: there is no such player. */
#define LV_ALLIENCE_BITS ((BYTE)(sizeof(allience) * 8u))

void lv_allienceAdd(allience *value, BYTE playerNum) {
  if (playerNum >= LV_ALLIENCE_BITS) return;
  *value |= (allience)1u << playerNum;
}

void lv_allienceRemove(allience *value, BYTE playerNum) {
  if (playerNum >= LV_ALLIENCE_BITS) return;
  *value &= ~((allience)1u << playerNum);
}

bool lv_allienceExist(allience *value, BYTE playerNum) {
  if (playerNum >= LV_ALLIENCE_BITS) return FALSE;
  return ((*value >> playerNum) & 1u) ? TRUE : FALSE;
}

BYTE lv_allienceNumAllies(allience *value) {
  allience bits = *value;
  BYTE n = 0;
  /* Kernighan: each iteration clears the lowest set bit. */
  while (bits) {
    bits &= bits - 1;
    n++;
  }
  return n;
}

BYTE lv_allienceReturnNum(allience *value, BYTE num) {
  allience bits = *value;
  BYTE i;
  BYTE count = 0;

  for (i = 0; i < MAX_TANKS; i++) {
    if (bits & ((allience)1u << i)) {
      if (count == num) {
        return i;
      }
      count++;
    }
  }
  return NEUTRAL;
}
