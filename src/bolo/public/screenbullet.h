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
*Name:          Screen Bullets
*Filename:      screenbullet.h
*Author:        John Morrison
*Creation Date: 25/12/98
*Last Modified: 25/12/98
*Purpose:
*  Responsable for Shells tracking/collision detect etc.
*********************************************************/

#ifndef SCREENBULLETS_H
#define SCREENBULLETS_H

/* BYTE only, so the Log Viewer's files, which have their own global.h, can
   include this header too. */
#include "platform_types.h"

/* Empty / Non Empty / Head / Tail Macros */
#define IsEmpty(list) ((list) ==NULL)
#define NonEmpty(list) (!IsEmpty(list))
#define ScreenBulletHeadMX(list) ((list)->mx);
#define ScreenBulletHeadMY(list) ((list)->my);
#define ScreenBulletHeadPX(list) ((list)->px);
#define ScreenBulletHeadPY(list) ((list)->py);
#define ScreenBulletHeadDir(list) ((list)->dir);
#define ScreenBulletTail(list) ((list)->next);

/* Type structure */

typedef struct screenBulletsObj *screenBullets;
struct screenBulletsObj {
  screenBullets next;
  BYTE mx;    /* X Map co-ord of the bullet (Mapped to screen) */
  BYTE my;    /* Y Map co-ord of the bullet (Mapped to screen) */
  BYTE px;    /* X Pixel offset of the bullet */
  BYTE py;    /* Y Pixel offset of the bullet */
  BYTE wx;    /* X world offset inside the map square, 0-255. wx >> 4 == px */
  BYTE wy;    /* Y world offset inside the map square, 0-255. wy >> 4 == py */
  BYTE frame; /* Frame identifier type */
  BYTE angle; /* A shell's full 0-255 travel angle, frame being the 16
                 step version; 0 for an explosion */
};

/* Prototypes */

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
screenBullets screenBulletsCreate(void);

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
void screenBulletsAddItem(screenBullets *value, BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame, BYTE wx, BYTE wy, BYTE angle);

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
int screenBulletsGetNumEntries(const screenBullets *value);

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
void screenBulletsDestroy(screenBullets *value);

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
void screenBulletsGetItem(const screenBullets *value, int itemNum, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame);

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
void screenBulletsGetSubPixel(const screenBullets *value, int itemNum, BYTE *wx, BYTE *wy);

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
BYTE screenBulletsGetAngle(const screenBullets *value, int itemNum);

#endif /* SCREENBULLETS_H */

