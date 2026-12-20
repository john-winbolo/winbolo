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
*Filename:      screen_prepare.c
*Purpose:
*  Fills the tank list and the builder list for a frame
*  from the client sim. The lists themselves are in
*  screentank.c and screenlgm.c, which read no sim state.
*********************************************************/

#include <string.h>
#include "global.h"
#include "tank.h"
#include "lgm.h"
#include "labels.h"
#include "messages.h"
#include "players.h"
#include "frontend.h"
#include "../gui/lang.h"
#include "client_sim.h"
#include "client_sim_internal.h"
#include "game_sim.h"
#include "screen_prepare.h"

/*********************************************************
*NAME:          screenTanksPrepare
*AUTHOR:        John Morrison
*CREATION DATE: 15/2/99
*LAST MODIFIED: 26/1/02
*PURPOSE:
*  Prepares the screenTanks data structure prior to
*  displaying
*
*ARGUMENTS:
*  value  - Pointer to the screenTanks data structure
*  tnk    - Pointer to your tank data structure
*  left   - Left bounds of the screen
*  right  - Right bounds of the screen
*  top    - Top bounds of the screen
*  bottom - Bottom bounds of the screen
*********************************************************/
void screenTanksPrepare(ClientSim *cs, screenTanks *value, tank *tnk, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom) {
  char playerName[PLAYER_NAME_LEN] = "\0"; /* Player Name */
  BYTE x; /* X and Y map pos of it */
  BYTE y;
  BYTE px;
  BYTE py;
  WORLD wx; /* World co-ords, for the offsets inside the map square */
  WORLD wy;
  BYTE count; /* Looping variable */

  for (count=0;count<MAX_TANKS;count++) {
    (*value).pos[count].playerName[0] = '\0';
  }
  (*value).numTanksScreen = 0;

  x = tankGetScreenMX(tnk);
  y = tankGetScreenMY(tnk);
  px = tankGetScreenPX(tnk);
  py = tankGetScreenPY(tnk);
  tankGetWorld(tnk, &wx, &wy);

  if (x >= leftPos && x <= rightPos && y >= top && y <= bottom) {
    (*value).numTanksScreen = 1;
    (*value).pos[0].mx = x - leftPos;
    (*value).pos[0].my = y - top;
    (*value).pos[0].px = px;
    (*value).pos[0].py = py;
    /* Same TANK_SUBTRACT shift as tankGetScreenPX/PY, stopping one step
       earlier so the low 8 bits are kept: wx >> 4 is px. */
    (*value).pos[0].wx = (BYTE) (WORLD) (wx - TANK_SUBTRACT);
    (*value).pos[0].wy = (BYTE) (WORLD) (wy - TANK_SUBTRACT);
    (*value).pos[0].angle = tankGet256Dir(tnk);
    (*value).pos[0].frame = tankGetFrame(tnk);
    (*value).pos[0].playerNum = clientSimGetMyPlayerNum(cs);
    (*value).pos[0].team = 0;
    (*value).pos[0].dir = 0;
    (*value).pos[0].onBoat = FALSE;
    /* Get the tanks names */
    (*value).pos[0].playerName[0] = '\0';
    if (!tankIsDestroyed(tnk)) {
      GameSim *gs = clientSimGetGameSim(cs);
      BYTE selfPN = clientSimGetMyPlayerNum(cs);
      playersGetPlayerName(&gs->plyrs, selfPN, playerName, sizeof(playerName),
                           FALSE);
      /* Prefer the resolved 2-char country code over the
       * "This Computer" placeholder. The country code arrives via the
       * WBN news fetch / server-side geo path and is written into
       * plrs->item[selfPN].location — exactly the same field
       * playersMakeScreenTanks reads for every other tank, so the self
       * label parses through sdl3DrawTankLabel's @<loc> splitter the
       * same as everyone else and gets the country flag drawn beside
       * it. The placeholder only kicks in pre-handshake when no
       * country has come back yet. */
      const char *selfLoc = gs->plyrs->item[selfPN].location;
      const char *labelLoc = (selfLoc[0] != '\0')
                             ? selfLoc
                             : langGetText(MESSAGE_THIS_COMPUTER);
      labelMakeTankLabel(cs, (*value).pos[0].playerName, playerName,
                         (char *)labelLoc, TRUE);
    }
  }
  /* Add the rest of the tanks as required */
  {
    GameSim *gs = clientSimGetGameSim(cs);
    playersMakeScreenTanks(cs, gs, &gs->plyrs, value, leftPos, rightPos, top, bottom);
  }
}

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
*  value    - Pointer to the screenLgm data structure
*  leftPos  - Left bounds of the screen
*  rightPos - Right bounds of the screen
*  top      - Top bounds of the screen
*  bottom   - Bottom bounds of the screen
*********************************************************/
void screenLgmPrepare(ClientSim *cs, screenLgm *value, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom) {
  BYTE mx;   /* THIS lgm if on screen */
  BYTE my;
  BYTE px;
  BYTE py;
  BYTE frame;

  if (lgmOnScreen(&MY_LGM(cs), leftPos, rightPos, top, bottom) == TRUE) {
    lgmGetScreenCoords(&MY_LGM(cs), leftPos, top, &mx, &my, &px, &py, &frame);
    screenLgmAddItem(value, mx, my, px ,py, frame, (BYTE) (px << TANK_SHIFT_RIGHT2), (BYTE) (py << TANK_SHIFT_RIGHT2));
    screenLgmSetLastOwn(value);
  }
  playersMakeScreenLgm(cs, &clientSimGetGameSim(cs)->plyrs, value, leftPos, rightPos, top, bottom);
}
