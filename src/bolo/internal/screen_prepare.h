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
*Name:          Screen Prepare
*Filename:      screen_prepare.h
*Purpose:
*  Fills the tank list and the builder list for a frame
*  from the client sim. Kept apart from the lists
*  themselves (screentank.c, screenlgm.c), which read no
*  sim state and which the log viewer compiles too.
*********************************************************/

#ifndef SCREEN_PREPARE_H
#define SCREEN_PREPARE_H

#include "global.h"
#include "types.h"       /* tank */
#include "screentank.h"
#include "screenlgm.h"

struct ClientSim;

/*********************************************************
*NAME:          screenTanksPrepare
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/99
*LAST MODIFIED: 15/2/99
*PURPOSE:
*  Prepares the screenTanks data structure prior to
*  displaying
*
*ARGUMENTS:
*  value    - Pointer to the screenTanks data structure
*  tnk      - Pointer to your tank data structure
*  leftPos  - Left bounds of the screen
*  rightPos - Right bounds of the screen
*  top      - Top bounds of the screen
*  bottom   - Bottom bounds of the screen
*********************************************************/
void screenTanksPrepare(struct ClientSim *cs, screenTanks *value, tank *tnk, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom);

/*********************************************************
*NAME:          screenLgmPrepare
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/99
*LAST MODIFIED: 19/2/99
*PURPOSE:
*  Prepares the screenLgms data structure prior to
*  displaying
*
*ARGUMENTS:
*  value  - Pointer to the screenLgm data structure
*  leftPos   - Left bounds of the screen
*  rightPos  - Right bounds of the screen
*  top    - Top bounds of the screen
*  bottom - Bottom bounds of the screen
*********************************************************/
void screenLgmPrepare(struct ClientSim *cs, screenLgm *value, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom);

#endif /* SCREEN_PREPARE_H */
