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
*Name:          Shells
*Filename:      shells.c
*Author:        John Morrison
*Creation Date: 25/12/98
*Last Modified: 25/12/98
*Purpose:
*  Responsable for Shells tracking/collision detect etc.
*********************************************************/

#include "global.h"
#include "util.h"
#include "screenbullet.h"

/*********************************************************
*NAME:          screenBulletsCreate
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Sets up the screen bullets data structure
*
*ARGUMENTS:
*
*********************************************************/
screenBullets screenBulletsCreate(void) {
	return NULL;
}

/*********************************************************
*NAME:          screenBulletsDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Destroys and frees memory for the data structure
*
*ARGUMENTS:
*  value - Pointer to the screenBullets data structure
*********************************************************/
void screenBulletsDestroy(screenBullets *value) {
  screenBullets q;

  while (!IsEmpty(*value)) {
    q = *value;
    *value = ScreenBulletTail(q);
    Dispose(q);
  }
}

/*********************************************************
*NAME:          screenBulletsAddItem
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Adds an item to the screenBullets data structure.
*
*ARGUMENTS:
*  value - Pointer to the screenBullets data structure
*  mx    - X co-ord of the map position
*  my    - Y co-ord of the map position
*  px    - X pixel offset
*  py    - Y pixel offset
*  frame - Frame identifer of the bullet
*  wx    - X world offset inside the map square (wx >> 4 == px)
*  wy    - Y world offset inside the map square (wy >> 4 == py)
*  angle - A shell's full 0-255 travel angle (utilGetFineDir),
*          0 for an explosion
*********************************************************/
void screenBulletsAddItem(screenBullets *value, BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame, BYTE wx, BYTE wy, BYTE angle) {
  screenBullets q;
  
  New (q);
  q->mx = mx;
  q->my = my;
  q->px = px;
  q->py = py;
  q->wx = wx;
  q->wy = wy;
  q->frame = frame;
  q->angle = angle;
  q->next = *value;
  *value = q;
}

/*********************************************************
*NAME:          screenBulletsGetNumEntries
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Returns the number of elements in the data structure
*
*ARGUMENTS:
*  value - Pointer to the screenBullets data structure
*********************************************************/
int screenBulletsGetNumEntries(const screenBullets *value) {
  int returnValue; /* Value to return */
  screenBullets q;

  q = *value;
  returnValue = 0;

  while (NonEmpty(q)) {
    returnValue++;
    q = ScreenBulletTail(q);
  }

  return returnValue;
}

/*********************************************************
*NAME:          screenBulletsGetItem
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Gets data for a specific item
*
*ARGUMENTS:
*  value   - Pointer to the screenBullets data structure
*  itemNum - The item number to get
*  mx    - X co-ord of the map position
*  my    - Y co-ord of the map position
*  px    - X pixel offset
*  py    - Y pixel offset
*  frame - Frame identifer of the bullet
*********************************************************/
void screenBulletsGetItem(const screenBullets *value, int itemNum, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame) {
  int count; /* Looping variable */
  screenBullets q;

  count = 1;
  q = *value;

  while (NonEmpty(q) && count < itemNum) {
    count++;
    q = ScreenBulletTail(q);
  }

  if (q != NULL) {
    *mx = q->mx;
    *my = q->my;
    *px = q->px;
    *py = q->py;
    *frame = q->frame;
  } else {
    //FIXME: This shouldn't happen though
  }
}

/*********************************************************
*NAME:          screenBulletsGetSubPixel
*AUTHOR:        John Morrison
*CREATION DATE: 26/12/98
*LAST MODIFIED: 26/12/98
*PURPOSE:
*  Gets the world offsets inside the map square for a
*  specific item
*
*ARGUMENTS:
*  value   - Pointer to the screenBullets data structure
*  itemNum - The item number to get
*  wx      - X world offset inside the map square
*  wy      - Y world offset inside the map square
*********************************************************/
void screenBulletsGetSubPixel(const screenBullets *value, int itemNum, BYTE *wx, BYTE *wy) {
  int count; /* Looping variable */
  screenBullets q;

  count = 1;
  q = *value;

  while (NonEmpty(q) && count < itemNum) {
    count++;
    q = ScreenBulletTail(q);
  }

  if (q != NULL) {
    *wx = q->wx;
    *wy = q->wy;
  }
}

/*********************************************************
*NAME:          screenBulletsGetAngle
*PURPOSE:
*  Returns a specific item's full 0-255 travel angle: a
*  shell's, or 0 for an explosion or an item not there
*
*ARGUMENTS:
*  value   - Pointer to the screenBullets data structure
*  itemNum - The item number to get
*********************************************************/
BYTE screenBulletsGetAngle(const screenBullets *value, int itemNum) {
  int count; /* Looping variable */
  screenBullets q;

  count = 1;
  q = *value;
  while (NonEmpty(q) && count < itemNum) {
    count++;
    q = ScreenBulletTail(q);
  }
  return q != NULL ? q->angle : 0;
}
