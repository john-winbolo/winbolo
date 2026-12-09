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
*Name:          Screen LGM
*Filename:      screenLgm.c
*Author:        John Morrison
*Creation Date: 19/2/99
*Last Modified: 26/11/99
*Purpose:
*  Responsable for Lgms on the screen
*********************************************************/

#include "global.h"
#include "screenlgm.h"

/* Prototypes */

/*********************************************************
*NAME:          screenLgmCreate
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/99
*LAST MODIFIED: 19/2/99
*PURPOSE:
*  Sets up the screen lgms data structure
*
*ARGUMENTS:
*  value - New item to create
*********************************************************/
void screenLgmCreate(screenLgm *value) {
  (*value) = NULL;
}

/*********************************************************
*NAME:          screenLgmGetNumEntries
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/99
*LAST MODIFIED: 19/2/99
*PURPOSE:
*  Returns the number of elements in the data structure
*
*ARGUMENTS:
*  value - Pointer to the screenLgm data structure
*********************************************************/
BYTE screenLgmGetNumEntries(const screenLgm *value) {
  BYTE returnValue; /* Value to return */
  screenLgm q;

  returnValue = 0;
  q = *value;
  while (NonEmpty(q)) {
    returnValue++;
    q = ScreenLgmsTail(q);
  }
  return returnValue;
}

/*********************************************************
*NAME:          screenLgmDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/99
*LAST MODIFIED: 19/2/99
*PURPOSE:
*  Destroys and frees memory for the data structure
*
*ARGUMENTS:
*  value - Pointer to the screenLgm data structure
*********************************************************/
void screenLgmDestroy(screenLgm *value) {
  screenLgm q;

  while(NonEmpty(*value)) {
    q = *value;
    (*value) = ScreenLgmsTail(q);
    Dispose(q);
  }
}

/*********************************************************
*NAME:          screenLgmAddItem
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/98
*LAST MODIFIED: 19/2/98
*PURPOSE:
*  Adds a data set for a specific lgm
*
*ARGUMENTS:
*  value      - Pointer to the screenBullets data structure
*  mx         - X co-ord of the map position
*  my         - Y co-ord of the map position
*  px         - X pixel offset
*  py         - Y pixel offset
*  frame      - Frame identifer of the tank
*  wx         - X world offset inside the map square (wx >> 4 == px)
*  wy         - Y world offset inside the map square (wy >> 4 == py)
*********************************************************/
void screenLgmAddItem(screenLgm *value, BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame, BYTE wx, BYTE wy) {
  screenLgm q;

  New(q);
  q->mx = mx;
  q->my = my;
  q->px = px;
  q->py = py;
  q->wx = wx;
  q->wy = wy;
  q->frame = frame;
  q->slot = 0;
  q->own = FALSE;
  q->next = (*value);
  (*value) = q;
}

/*********************************************************
*NAME:          screenLgmGetItem
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/98
*LAST MODIFIED: 19/2/98
*PURPOSE:
*  Gets data for a specific item
*
*ARGUMENTS:
*  value      - Pointer to the screenLgm data structure
*  itemNum    - The item number to get
*  mx         - X co-ord of the map position
*  my         - Y co-ord of the map position
*  px         - X pixel offset
*  py         - Y pixel offset
*  frame      - Frame identifer of the LGM
*********************************************************/
void screenLgmGetItem(const screenLgm *value, BYTE itemNum, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame) {
  BYTE count;  /* Looping variable */
  screenLgm q; 

  count = 1;
  q = *value;

  while (count < itemNum && NonEmpty(q)) {
    count++;
    q = ScreenLgmsTail(q);
  }
  if (q != NULL) {
    *mx = q->mx;
    *my = q->my;
    *px = q->px;
    *py = q->py;
    *frame = q->frame;
  } else {
    // FIXME
  }
}

/*********************************************************
*NAME:          screenLgmGetSubPixel
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/98
*LAST MODIFIED: 19/2/98
*PURPOSE:
*  Gets the world offsets inside the map square for a
*  specific item
*
*ARGUMENTS:
*  value      - Pointer to the screenLgm data structure
*  itemNum    - The item number to get
*  wx         - X world offset inside the map square
*  wy         - Y world offset inside the map square
*********************************************************/
void screenLgmGetSubPixel(const screenLgm *value, BYTE itemNum, BYTE *wx, BYTE *wy) {
  BYTE count;  /* Looping variable */
  screenLgm q;

  count = 1;
  q = *value;

  while (count < itemNum && NonEmpty(q)) {
    count++;
    q = ScreenLgmsTail(q);
  }
  if (q != NULL) {
    *wx = q->wx;
    *wy = q->wy;
  }
}

/*********************************************************
*NAME:          screenLgmSetLastSlot
*PURPOSE:
*  Sets whose builder the item added last (the head of
*  the list) is. See screenlgm.h.
*
*ARGUMENTS:
*  value - Pointer to the screenLgm data structure
*  slot  - The player whose builder it is
*********************************************************/
void screenLgmSetLastSlot(screenLgm *value, BYTE slot) {
  if (NonEmpty(*value)) {
    (*value)->slot = slot;
  }
}

/*********************************************************
*NAME:          screenLgmSetLastOwn
*PURPOSE:
*  Marks the builder added last (the head of the list) as
*  this player's own. See screenlgm.h.
*
*ARGUMENTS:
*  value - Pointer to the screenLgm data structure
*********************************************************/
void screenLgmSetLastOwn(screenLgm *value) {
  if (NonEmpty(*value)) {
    (*value)->own = TRUE;
  }
}

/*********************************************************
*NAME:          screenLgmIsOwn
*PURPOSE:
*  Returns whether a builder is this player's own, FALSE
*  for an item number off the list.
*
*ARGUMENTS:
*  value   - Pointer to the screenLgm data structure
*  itemNum - The item number to get
*********************************************************/
BYTE screenLgmIsOwn(const screenLgm *value, BYTE itemNum) {
  BYTE count = 1;  /* Looping variable */
  screenLgm q = *value;

  while (count < itemNum && NonEmpty(q)) {
    count++;
    q = ScreenLgmsTail(q);
  }
  return (q != NULL && count == itemNum) ? q->own : FALSE;
}

/*********************************************************
*NAME:          screenLgmGetSlot
*PURPOSE:
*  Returns whose builder an item is, or NEUTRAL for an
*  item number off the list.
*
*ARGUMENTS:
*  value   - Pointer to the screenLgm data structure
*  itemNum - The item number to get
*********************************************************/
BYTE screenLgmGetSlot(const screenLgm *value, BYTE itemNum) {
  BYTE count = 1;  /* Looping variable */
  screenLgm q = *value;

  while (count < itemNum && NonEmpty(q)) {
    count++;
    q = ScreenLgmsTail(q);
  }
  return (q != NULL && count == itemNum) ? q->slot : NEUTRAL;
}
