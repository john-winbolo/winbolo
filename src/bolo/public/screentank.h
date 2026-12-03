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
*Name:          Screen Tanks
*Filename:      screenTanks.h
*Author:        John Morrison
*Creation Date: 15/2/99
*Last Modified: 26/1/02
*Purpose:
*  Responsable for tanks on the screen
*********************************************************/

#ifndef SCREENTANKS_H
#define SCREENTANKS_H

/* BYTE and bool, MAX_TANKS and PLAYER_NAME_LEN only, so the log viewer,
   which has its own global.h, can include this too. */
#include "platform_types.h"
#include "game_limits.h"

/* Empty / Non Empty / Head / Tail Macros */
#define IsEmpty(list) ((list) ==NULL)
#define NonEmpty(list) (!IsEmpty(list))
#define ScreenTanksHeadMX(list) ((list)->mx);
#define ScreenTanksHeadMY(list) ((list)->my);
#define ScreenTanksHeadPX(list) ((list)->px);
#define ScreenTanksHeadPY(list) ((list)->py);
#define ScreenTanksHeadFrame(list) ((list)->frame);
#define ScreenTanksTail(list) ((list)->next);

/* Type structure */

typedef struct {
  BYTE mx;  /* The map x co-ordinate it is on */
  BYTE my;  /* The map y co-ordinate it is on */
  BYTE px;  /* The pixel offset from the left it is on */
  BYTE py;  /* The pixel offset from the top it is on */
  BYTE wx;  /* X world offset inside the map square, 0-255. wx >> 4 == px */
  BYTE wy;  /* Y world offset inside the map square, 0-255. wy >> 4 == py */
  BYTE angle; /* The full 0-255 facing angle. frame is the 16 step version */
  BYTE frame; /* The direction it is facing */
  BYTE playerNum; /* The player Number */
  BYTE team;  /* Set after the add by screenTanksSetLastLook; 0 otherwise */
  BYTE dir;   /* Set after the add by screenTanksSetLastLook; 0 otherwise */
  bool onBoat; /* Set after the add by screenTanksSetLastLook; false otherwise */
  char playerName[PLAYER_NAME_LEN];
} screenPosTank;

/*typedef struct screenTanksObj *screenTanks;
struct {
  BYTE numTanksScreen; * The number of tanks on screen *
  screenPosTank pos[MAX_TANKS]; * Data for each tank *
} screenTanksObj; */


typedef struct {
  BYTE numTanksScreen; /* The number of tanks on screen */
  screenPosTank pos[MAX_TANKS];
} screenTanks;

/* Determines the tank type relative to ourselves, good, neutral or evil */
typedef enum {
  tankNone,
  tankSelf,
  tankAllie,
  tankEvil
} tankAlliance;

/* Prototypes */

/*********************************************************
*NAME:          screenTanksCreate
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/99
*LAST MODIFIED: 15/2/99
*PURPOSE:
*  Sets up the screen tanks data structure
*
*ARGUMENTS:
*  value - New item to create
*********************************************************/
void screenTanksCreate(screenTanks *value);

/*********************************************************
*NAME:          screenTanksGetNumEntries
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/99
*LAST MODIFIED: 15/2/99
*PURPOSE:
*  Returns the number of elements in the data structure
*
*ARGUMENTS:
*  value - Pointer to the screenTanks data structure
*********************************************************/
BYTE screenTanksGetNumEntries(const screenTanks *value);

/*********************************************************
*NAME:          screenTanksDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/99
*LAST MODIFIED: 15/2/99
*PURPOSE:
*  Destroys and frees memory for the data structure
*
*ARGUMENTS:
*  value - Pointer to the screenTanks data structure
*********************************************************/
void screenTanksDestroy(screenTanks *value);

/*********************************************************
*NAME:          screenTanksAddItem
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/98
*LAST MODIFIED: 26/1/02
*PURPOSE:
*  Adds a data set for a specific tank. The name is cut
*  to PLAYER_NAME_LEN - 1 characters. team, dir and
*  onBoat are set to zero; screenTanksSetLastLook sets
*  them.
*
*ARGUMENTS:
*  value      - Pointer to the screenBullets data structure
*  mx         - X co-ord of the map position
*  my         - Y co-ord of the map position
*  px         - X pixel offset
*  py         - Y pixel offset
*  frame      - Frame identifer of the tank
*  playerNum  - Player Number of this tank
*  playerName - String to hold the player name
*  wx         - X world offset inside the map square (wx >> 4 == px)
*  wy         - Y world offset inside the map square (wy >> 4 == py)
*  angle      - The full 0-255 facing angle
*********************************************************/
void screenTanksAddItem(screenTanks *value, BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame, BYTE playerNum, char *playerName, BYTE wx, BYTE wy, BYTE angle);

/*********************************************************
*NAME:          screenTanksGetItem
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/98
*LAST MODIFIED: 26/1/02
*PURPOSE:
*  Gets data for a specific item
*
*ARGUMENTS:
*  value      - Pointer to the screenBullets data structure
*  itemNum    - The item number to get
*  mx         - X co-ord of the map position
*  my         - Y co-ord of the map position
*  px         - X pixel offset
*  py         - Y pixel offset
*  frame      - Frame identifer of the tank
*  playerNum  - Player Number of this tank
*  playerName - String to hold the player name
*********************************************************/
void screenTanksGetItem(const screenTanks *value, BYTE itemNum, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame, BYTE *playerNum, char *playerName);

/*********************************************************
*NAME:          screenTanksGetSubPixel
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/98
*LAST MODIFIED: 15/2/98
*PURPOSE:
*  Gets the world offsets inside the map square and the
*  full facing angle for a specific item
*
*ARGUMENTS:
*  value      - Pointer to the screenTanks data structure
*  itemNum    - The item number to get
*  wx         - X world offset inside the map square
*  wy         - Y world offset inside the map square
*  angle      - The full 0-255 facing angle
*********************************************************/
void screenTanksGetSubPixel(const screenTanks *value, BYTE itemNum, BYTE *wx, BYTE *wy, BYTE *angle);

/*********************************************************
*NAME:          screenTanksGetCentreSquare
*AUTHOR:        John Morrison
*CREATION DATE: 1/10/26
*LAST MODIFIED: 1/10/26
*PURPOSE:
*  Gets the map square the tank's centre is standing on,
*  in the same frame as the item's mx/my. The listed square
*  is the sprite's top left corner, which is the centre
*  moved back half a square, so a tank in the top or left
*  half of its square is listed on the square before it.
*  Whatever asks whether a tank can be seen wants the
*  square it is on, not the one its picture starts in.
*  Nothing is written for an item number off the list.
*
*ARGUMENTS:
*  value      - Pointer to the screenTanks data structure
*  itemNum    - The item number to get
*  mx         - Map X of the square the centre is on
*  my         - Map Y of the square the centre is on
*********************************************************/
void screenTanksGetCentreSquare(const screenTanks *value, BYTE itemNum, BYTE *mx, BYTE *my);

/*********************************************************
*NAME:          screenTanksSetLastLook
*PURPOSE:
*  Sets the team, the 16 step facing and the on-a-boat
*  flag of the item added last. The log viewer draws its
*  tanks from these; the game does not set them, and they
*  read as zero. Does nothing on an empty list.
*
*ARGUMENTS:
*  value  - Pointer to the screenTanks data structure
*  team   - The team the tank is on
*  dir    - The direction it is facing, 0-15
*  onBoat - Whether it is on a boat
*********************************************************/
void screenTanksSetLastLook(screenTanks *value, BYTE team, BYTE dir, bool onBoat);

/*********************************************************
*NAME:          screenTanksGetLook
*PURPOSE:
*  Gets what screenTanksSetLastLook set for an item,
*  numbered from 1 as screenTanksGetItem numbers them.
*  Nothing is written for an item number off the list.
*
*ARGUMENTS:
*  value   - Pointer to the screenTanks data structure
*  itemNum - The item number to get
*  team    - The team the tank is on
*  dir     - The direction it is facing, 0-15
*  onBoat  - Whether it is on a boat
*********************************************************/
void screenTanksGetLook(const screenTanks *value, BYTE itemNum, BYTE *team, BYTE *dir, bool *onBoat);

#endif /* SCREENTANKS_H */

