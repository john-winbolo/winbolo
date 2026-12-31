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
*Name:          lgm
*Filename:      lgm.c
*Author:        John Morrison
*Creation Date: 17/01/99
*Last Modified: 01/02/03
*Purpose:
*  Operations on tanks LGM are handled by this module
*********************************************************/

#include <math.h>
#include <string.h>
#include "game_sim.h"
#include "client_sim.h"
#include "client_sim_internal.h"
#include "bases.h"
#include "bolo_map.h"
#include "building.h"
#include "explosions.h"
#include "floodfill.h"
#include "frontend.h"
#include "gametype.h"
#include "../gui/lang.h"
#include "global.h"
#include "grass.h"
#include "labels.h"
#include "lgm.h"
#include "log.h"
#include "messages.h"
#include "mines.h"
#include "minesexp.h"
#include "players.h"
#include "pillbox.h"
#include "rubble.h"
#include "sounddist.h"
#include "starts.h"
#include "swamp.h"
#include "tank.h"
#include "types.h"
#include "util.h"
#include "../winbolonet/winbolonet_core.h"



/* Prototypes */

/*********************************************************
*NAME:          lgmCreate 
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 3/12/00
*PURPOSE:
*  Sets up the LGM structure
*
*ARGUMENTS:
*
*********************************************************/
lgm lgmCreate(BYTE playerNum) {
  lgm lgman;

  New(lgman);
  lgman->playerNum = playerNum;
  lgman->x = 0;
  lgman->y = 0;
  lgman->flyX = 0;
  lgman->flyY = 0;
  lgman->inTank = TRUE;
  lgman->isDead = FALSE;
  lgman->nextAction = LGM_IDLE;
  lgman->action = LGM_IDLE;
  lgman->state = LGM_STATE_IDLE;
  lgman->frame = 0;
  lgman->numTrees = 0;
  lgman->numMines = 0;
  lgman->numPills = LGM_NO_PILL;
  lgman->waitTime = 0;
  lgman->blessX = 0;
  lgman->blessY = 0;
  lgman->onTop = 0;
  lgman->obstructed = 0;

  return lgman;
}

/*********************************************************
*NAME:          lgmDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
* Destroys the LGM structure
*
*ARGUMENTS:
*  value - Pointer to the lgm sturcture
*********************************************************/
void lgmDestroy(lgm *value) {
  if (*value != NULL) {
    Dispose(*value);
  }
}

/*********************************************************
*NAME:          lgmUpdate
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Game tick has passed. Update the lgm position
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the base structure
*  tnk    - Pointer to the tank structure
*********************************************************/
void lgmUpdate(GameSim *sim, lgm *lgman, tank *tnk) {
	map *mp = &sim->mp;
	pillboxes *pb = &sim->pb;
	bases *bs = &sim->bs;
	bool isServer = sim->isServer;
	BYTE pos = 0;
	BYTE mx = 0;
	BYTE my= 0;
	WORLD wx;
	WORLD wy;

	/* Server-authoritative: server sim runs full LGM logic.
	 * isServer is TRUE for both single-player (transport_local
	 * sets it before calling serverSimTick) and networked server. */
	if (isServer == TRUE) {

		/* Man is parachuting in */
		if ((*lgman)->isDead == TRUE) {
			lgmParchutingIn(sim, lgman);
			/* check to see if lgm will land ontop of a building/pillbox/or base */
			mx = lgmGetMX(lgman);
			my = lgmGetMY(lgman);
			pos = mapGetPos(mp, mx, my);
			if (pos == BUILDING || pos == HALFBUILDING || pillsExistPos(pb, mx, my) == TRUE || basesExistPos(bs, mx, my) == TRUE) {
				(*lgman)->onTop = TRUE;
				// if base is owned by player, then, we're not ontop.
				if(basesAmOwner(sim,(*lgman)->playerNum, mx, my)==TRUE){
					(*lgman)->onTop = FALSE;
				}
			} else {
				(*lgman)->onTop = FALSE;
			}
		} else if ((*lgman)->state != LGM_STATE_IDLE) {
			/* LGM is either going to a destination or returning to the tank */
			/* Update frame */
			(*lgman)->frame++;
			if ((*lgman)->frame > LGM_MAX_FRAMES) {
				(*lgman)->frame = 0;
			}

			/* Check his not waiting */
			(*lgman)->obstructed = LGM_BRAIN_FREE;

			if ((*lgman)->waitTime > 0) {
				/* LGM is currently building something (at a destination) */
				(*lgman)->waitTime--;
			} else if ((*lgman)->state == LGM_STATE_GOING) {
				/* LGM is going to a destination */
				lgmMoveAway(sim, lgman, tnk);
			} else if (((*lgman)->state == LGM_STATE_RETURN) && ((*tnk)->deathWait == 0)) {
				/* LGM is returning to a non-dead tank */
				lgmReturn(sim, lgman, tnk);
			} else if (((*lgman)->state == LGM_STATE_RETURN) && ((*tnk)->deathWait > 0)) {
				/* LGM should sit and wait until tank is alive again */
				(*lgman)->waitTime = 1;
			}
		}
	} else {
		/* We do the following if we are a client only */
		if ((*lgman)->state != LGM_STATE_IDLE) {
			/* Man is out and about doing stuff */
			/* Update frame */
			(*lgman)->frame++;
			if ((*lgman)->frame > LGM_MAX_FRAMES) {
				(*lgman)->frame = 0;
			}
		}
		/* LGM isn't dead and he's not in the tank */
		if ((*lgman)->isDead == FALSE && (*lgman)->inTank == FALSE) {
			tankGetWorld(tnk, &wx, &wy);
			/* Multiplayer game but just a client */
			if (isServer == FALSE) {
				frontEndManStatus(clientSimFromSim(sim), FALSE, utilCalcAngle((*lgman)->x, (*lgman)->y, wx, wy));
			}
		}
	}
}

bool lgmCheckNewRequest(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE *action, BYTE *pillNum, bool *isMine, BYTE *trees, BYTE *mines, bool perform, bool announce, BYTE *refusal);

/*********************************************************
*NAME:          lgmAddRequest
*AUTHOR:        John Morrison
*CREATION DATE: 17/01/99
*LAST MODIFIED: 01/02/03
*PURPOSE:
*  Adds a new request to the lgm structure
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  tnk    - Pointer to the tank structure
*  bs     - Pointer to the base structure
*  mapX   - X Co-ordinate of the new action
*  mapY   - Y Co-ordinate of the new action
*  action - What the new action is
*********************************************************/
void lgmAddRequest(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE action) {
  bool isServer = sim->isServer;

  if ((*lgman)->isDead == TRUE && !tankIsDestroyed(tnk)) {
	/* LGM is parachuting in and tank is alive */
    sim->callbacks.messageAdd(sim->callbacks.ctx, assistantMessage, MESSAGE_ASSISTANT, LGM_MAN_DEAD, NULL);
  } else if ((*lgman)->action != LGM_IDLE) {
    /* Busy doing something else  Place in second request */
    (*lgman)->nextX = mapX;
    (*lgman)->nextY = mapY;
    (*lgman)->nextAction = action;
  } else if (isServer == TRUE) {
    /* Server-authoritative: process the request directly */
    lgmNewPrimaryRequest(sim, lgman, tnk, mapX, mapY, action);
  } else {
    /* Network game */
    BYTE pillNum;
    bool isMine;
    BYTE trees;
    BYTE minesAmount;
    bool ok;
    ok = lgmCheckNewRequest(sim, lgman, tnk, mapX, mapY, &action, &pillNum, &isMine, &trees, &minesAmount, FALSE, TRUE, NULL);
    (*lgman)->numTrees = trees;
    (*lgman)->numMines = minesAmount;
    (*lgman)->numPills = pillNum;

    if (ok) {
      (*lgman)->action = action;
    } else {
      lgmBackInTank(sim, lgman, tnk, TRUE);
    }
  }
}


/*********************************************************
*NAME:          lgmTankDied
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  The tank has died. Cancel all pending orders if any
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the base structure
*  tnk    - Pointer to the tank structure
*********************************************************/
void lgmTankDied(lgm *lgman) {
  (*lgman)->nextAction = LGM_IDLE;
}


/*********************************************************
*NAME:          lgmCheckNewRequest
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  ???
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the base structure
*  tnk    - Pointer to the tank structure
*  mapX   -
*  mapY   -
*  action - Pointer to
*  pillNum - Pointer to
*  isMine  - Pointer to
*  trees   - Pointer to
*  minesAmount - Pointer to
*  perform     -
*********************************************************/
/* Send an assistant message to the requesting player, unless this call is
   only asking whether the request would be valid. A caller that wants the
   answer without talking to the player passes announce == FALSE. */
static void lgmAssist(GameSim *sim, bool announce, langid bodyId) {
  if (announce == TRUE) {
    sim->callbacks.messageAdd(sim->callbacks.ctx, assistantMessage, MESSAGE_ASSISTANT, bodyId, NULL);
  }
}

bool lgmCheckNewRequest(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE *action, BYTE *pillNum, bool *isMine, BYTE *trees, BYTE *minesAmount, bool perform, bool announce, BYTE *refusal) {
  map *mp = &sim->mp;
  pillboxes *pb = &sim->pb;
  bases *bs = &sim->bs;
  bool proceed;  /* Is it OK to proceed with the action */
  bool isBase;   /* Is the present co-ordinate a base */
  bool isPill;   /* Is the present co-ordinate a pill */
  BYTE tankX;    /* Tank co-ordinates */
  BYTE tankY;
  BYTE tankTrees;
  BYTE pos;      /* Map terrain at build request place */
  BYTE why;      /* Why it was refused, for a caller that asked for it */
  BYTE wantPill; /* The pill a place-pill order would put down */

  tankX = tankGetMX(tnk);
  tankY = tankGetMY(tnk);
  tankTrees = (*tnk)->trees;

  proceed = TRUE;
  /* Everything the square can be wrong about is the default; the branches
     that weigh the tank's stores say so where they turn the order down. */
  why = LGM_REFUSE_SQUARE;
  *isMine = FALSE;
  *trees = 0;
  *minesAmount = 0;
  *pillNum = LGM_NO_PILL;

  /* The host's say on the order, asked before the switch below rather than
     after it: the branches there spend the tank's trees and mines and take
     the carried pill off it, so a refusal arriving later would charge the
     player for an order that never happened. Every caller reaches this one
     function, so the dry run and the acting path get the same answer without
     either asking twice. A refused order is turned down the way one aimed at
     a square that cannot take it is. */
  wantPill = LGM_NO_PILL;
  if (*action == LGM_PILL_REQUEST &&
      tankPeekCarriedPill(tnk, &wantPill) != FALSE) {
    /* tankPeekCarriedPill counts from one, as the carry list and every other
       pill call in this file do; the policy surface counts from zero, so the
       question takes one off. Only where a pill was named: a tank carrying
       none leaves LGM_NO_PILL standing, which is not an index and must not be
       turned into one. Leave the subtraction alone. */
    wantPill = (BYTE)(wantPill - 1);
  }
  if (gameSimCanBuild(sim, gameSimGetTankPlayer(sim, tnk), *action, mapX, mapY,
                      wantPill) == FALSE) {
    lgmAssist(sim, announce, LGM_NO_BUILD);
    if (refusal != NULL) {
      *refusal = why;
    }
    return FALSE;
  }

  /* Get the terrain of the map square that the user clicked on */
  pos = mapGetPos(mp,mapX,mapY);
  if (pos == MINE_FOREST) {
    pos = FOREST;
  }
  isPill = pillsExistPos(pb, mapX, mapY);
  isBase = basesExistPos(bs, mapX, mapY);

  switch (*action) {
  case LGM_TREE_REQUEST:
    if (pos != FOREST || isBase == TRUE || isPill == TRUE) {
      lgmAssist(sim, announce, LGM_NO_TREE);
      proceed = FALSE;
    }
    break;
  case LGM_ROAD_REQUEST:
    if (pos == FOREST && isPill == FALSE && isBase == FALSE) {
	  /* Clicked on a tree that doesn't contain a base or pill on it */
      *action = LGM_TREE_REQUEST;
    } else if (pos == BOAT || pos == DEEP_SEA || pos == BUILDING || pos == HALFBUILDING || isPill == TRUE || isBase == TRUE) {
	  /* Clicked one of the following a boat, deep sea, building, half building, pill, base  */
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_NO_BUILD);
    } else if (pos == ROAD) {
	  /* Clicked on a road */
      proceed = FALSE;
    } else if (pos == RIVER && mapX == tankX && mapY == tankY && tankIsOnBoat(tnk)) {
	  /* Clicked on a square that has a tank on a boat on it */
	  proceed = FALSE;
	  lgmAssist(sim, announce, LGM_NO_BUILD_UNDER_BOAT);
    } else if (tankGetLgmTrees(sim, tnk, sim->rules.lgm_cost_road, perform) == FALSE) {
      proceed = FALSE;
      why = LGM_REFUSE_STOCK;
      lgmAssist(sim, announce, LGM_INSUFFICIENT_TREES);
	} else {
      *trees = sim->rules.lgm_cost_road;
    }
    break;
  case LGM_BUILDING_REQUEST:
    if (pos == FOREST && isPill == FALSE && isBase == FALSE) {
      *action = LGM_TREE_REQUEST;
    } else if (pos == BOAT || pos == DEEP_SEA || isPill == TRUE || isBase == TRUE) {
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_NO_BUILD);
    } else if (pos == RIVER && mapX == tankX && mapY == tankY && tankIsOnBoat(tnk)) {
	  /* Clicked on a square that has a tank on a boat on it */
	  proceed = FALSE;
	  lgmAssist(sim, announce, LGM_NO_BUILD_UNDER_BOAT);
    } else if (pos == RIVER) {
	  /* Build a wall on a river, that means build a boat */
      *action = LGM_BOAT_REQUEST;
      if (tankGetLgmTrees(sim, tnk, sim->rules.lgm_cost_boat, perform) == FALSE) {
        proceed = FALSE;
        why = LGM_REFUSE_STOCK;
        lgmAssist(sim, announce, LGM_INSUFFICIENT_TREES);
      } else {
        *trees = sim->rules.lgm_cost_boat;
      }

    } else if (tankX == mapX && tankY == mapY) {
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_BUILDTANK);
    } else if (pos == HALFBUILDING) {
      if (tankGetLgmTrees(sim, tnk, sim->rules.lgm_cost_repair_building, perform) == FALSE) {
        proceed = FALSE;
        why = LGM_REFUSE_STOCK;
        lgmAssist(sim, announce, LGM_INSUFFICIENT_TREES);
      } else {
        *trees = sim->rules.lgm_cost_repair_building;
      }
    } else if (pos == BUILDING) {
      proceed = FALSE;
    } else if (tankGetLgmTrees(sim, tnk, sim->rules.lgm_cost_building, perform) == FALSE) {
        proceed = FALSE;
        why = LGM_REFUSE_STOCK;
        lgmAssist(sim, announce, LGM_INSUFFICIENT_TREES);
    } else {
      *trees = sim->rules.lgm_cost_building;
    }

    break;
  case LGM_PILL_REQUEST:
    if (pos == BOAT || pos == DEEP_SEA || pos == BUILDING || pos == HALFBUILDING || pos == RIVER || isBase == TRUE) {
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_NO_BUILD);
    } else if (pos == FOREST && isPill == FALSE) {
      *action = LGM_TREE_REQUEST;
    } else if (tankX == mapX && tankY == mapY) {
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_BUILDTANK);
    } else if (isPill == TRUE) {
      if (pillsGetArmourPos(pb, mapX, mapY) == sim->rules.pill_max_armour) {
        proceed= FALSE;
        lgmAssist(sim, announce, LGM_PILL_NO_NEED_REPAIR);
      } else if (tankTrees<sim->rules.lgm_cost_pill_repair) {
        proceed = FALSE;
        why = LGM_REFUSE_STOCK;
        lgmAssist(sim, announce, LGM_INSUFFICIENT_TREES);
      } else {
        /* Take a full load rather than sizing it to the damage we can see
           now. The pill can be shot a lot more while the man walks over, and
           a load picked from today's armour would arrive short. */
        *trees = sim->rules.lgm_cost_pill_repair *
                 sim->rules.lgm_pill_repair_load;
        if (tankTrees < *trees) {
          *trees = tankTrees;
        }
        tankGetLgmTrees(sim, tnk, *trees, perform);
      }
      *pillNum = LGM_NO_PILL;
    } else if ((tankGetCarriedPill(tnk, pillNum, perform)) == FALSE) {
      /* A pill the tank is not carrying is one more thing it cannot pay
         the order with, so it reads as a store the tank is short of. */
      proceed = FALSE;
      why = LGM_REFUSE_STOCK;
      lgmAssist(sim, announce, LGM_NO_PILLS);
    } else if (tankGetLgmTrees(sim, tnk, sim->rules.lgm_cost_pill_new, perform) == FALSE) {
      proceed = FALSE;
      why = LGM_REFUSE_STOCK;
      lgmAssist(sim, announce, LGM_INSUFFICIENT_TREES);
    } else {
      *trees = sim->rules.lgm_cost_pill_new;
    }
    break;
  case LGM_BOAT_REQUEST:
    if (pos != RIVER || isPill == TRUE || isBase == TRUE) {
      proceed = FALSE;
    } else if (tankGetLgmTrees(sim, tnk, sim->rules.lgm_cost_boat, perform) == FALSE) {
      proceed = FALSE;
      why = LGM_REFUSE_STOCK;
    } else {
      *trees = sim->rules.lgm_cost_boat;
    }
    break;
  default:
    /* Case LGM_REQUEST_MINE */
    if (pos == DEEP_SEA || pos == RIVER || pos == BUILDING || pos == BOAT || pos == HALFBUILDING || isPill == TRUE || isBase == TRUE) {
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_NO_BUILD);
    } else if (tankGetLgmMines(sim, tnk, sim->rules.lgm_cost_mine, perform) == FALSE) {
      proceed = FALSE;
      why = LGM_REFUSE_STOCK;
      lgmAssist(sim, announce, LGM_INSUFFICIENT_MINES);
    } else {
      *minesAmount = sim->rules.lgm_cost_mine;
    }
    break;
  }
  if (proceed == TRUE) {
    /* Check for a visible mine */
    if ((minesExistPos(&sim->mns, &sim->mp, mapX, mapY)) == TRUE) {
      *isMine = TRUE;
      proceed = FALSE;
      lgmAssist(sim, announce, LGM_PILL_NO_BUILD_ON_MINE);
      if (perform == TRUE && (*lgman)->nextAction == LGM_MINE_REQUEST && (*lgman)->nextX == mapX && (*lgman)->nextY == mapY) {
        (*lgman)->nextAction = LGM_IDLE;
      }
    }
  }

  if (refusal != NULL) {
    *refusal = (proceed == TRUE) ? LGM_REFUSE_NONE : why;
  }
  return proceed;
}

/*********************************************************
*NAME:          lgmRequestIsValid
*PURPOSE:
*  Answers whether a build request at mapX,mapY would be
*  accepted right now, without acting on it and without
*  sending the player an assistant message.
*
*  For a caller replaying an order the player commanded
*  earlier: the target was frozen when they clicked, so it
*  has to be re-tested against the map as it stands before
*  it is dispatched. Asking here rather than repeating the
*  terrain and cost conditions keeps the one copy in
*  lgmCheckNewRequest.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm structure
*  tnk    - Pointer to the tank structure
*  mapX   - X Co-ordinate of the request
*  mapY   - Y Co-ordinate of the request
*  action - What the request is (LGM_*_REQUEST)
*********************************************************/
bool lgmRequestIsValid(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE action) {
  return lgmRequestRefusal(sim, lgman, tnk, mapX, mapY, action) ==
         LGM_REFUSE_NONE;
}

/*********************************************************
*NAME:          lgmRequestRefusal
*PURPOSE:
*  Why a build request at mapX,mapY would be turned down
*  right now, or LGM_REFUSE_NONE when it would be accepted.
*  Asked without acting on the request and without sending
*  the player an assistant message.
*
*  A caller acting for the player only needs the yes or no,
*  which is lgmRequestIsValid. A caller answering something
*  that is not a player has to say which of the two things
*  was wrong, so it asks here instead.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm structure
*  tnk    - Pointer to the tank structure
*  mapX   - X Co-ordinate of the request
*  mapY   - Y Co-ordinate of the request
*  action - What the request is (LGM_*_REQUEST)
*********************************************************/
BYTE lgmRequestRefusal(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE action) {
  BYTE pillNum;
  bool isMine;
  BYTE trees;
  BYTE minesAmount;
  BYTE why;

  why = LGM_REFUSE_NONE;
  /* action is taken by value: lgmCheckNewRequest rewrites it for the
     substitutions the game makes (a road order on forest becomes a tree
     harvest), and a caller only asking the question keeps its own copy.
     perform FALSE spends nothing and announce FALSE keeps lgmAssist quiet,
     so asking leaves the tank and the player exactly as they were. */
  lgmCheckNewRequest(sim, lgman, tnk, mapX, mapY, &action, &pillNum,
                     &isMine, &trees, &minesAmount, FALSE, FALSE, &why);
  return why;
}

/* How far from the tank's centre a builder starts, towards the square he
 * was sent to: one walking step on grass. He is given it only where he
 * could have walked it; see lgmApplyStartOffset.
 *
 * 16 was chosen to come close to the builder death rate of WinBolo 1.17.
 * In 1.17 that rate depended on the shell's angle. 1.17 tested a hit with
 * a 128 box (abs(dx) < 128 and abs(dy) < 128), not a circle. A shell from
 * straight up, down or the side burst 96 to 127 from the tank's centre. A
 * shell at 45 degrees met the box corner, about 150 to 181 out. So the
 * danger to the builder was greatest from straight on and least at 45
 * degrees. Worked out for the default rules (rules.shell_speed,
 * rules.tank_hit_radius and rules.pill_attack_min_ticks), per order under
 * an angry pillbox (a shell every 6 ticks) with the tank still. A game
 * with changed rules gives other figures. The 1.17 figures have the
 * builder's first shell test at the tank's centre and his first step one
 * tick after the order. The offset figures have him step in the same tick
 * as the order. The terrain is the square the builder stands on, which
 * sets his speed for each step. For a tank near the middle of its square,
 * that is the tank's own square for his first steps.
 *   Grass (16 per tick): 1.17 killed him 26% of the time along an axis,
 *   15% at 22.5 degrees and 0% at 45 degrees, 14% on average. An offset
 *   of 16 gives 9%, an offset of 0 gives 26% and 64 gives 0%.
 *   Forest (8 per tick): 1.17 killed him 44% of the time along an axis,
 *   22% at 22.5 degrees and 0% at 45 degrees, 22% on average. An offset of
 *   16 gives 27%, an offset of 0 gives 60% and 64 gives 0%.
 * Under the same start rule (a step in the order's tick), the 1.17 box
 * gives 9% on grass and 27% on forest along an axis. That is equal to an
 * offset of 16, because 1.17's bursts at 96 to 127 are the bursts at 80 to
 * 111 moved out by 16. The square behind the tank is not meant to be a
 * fully safe place: a small chance of death under heated fire is by design.
 *
 * Where the danger is now: a hit bursts 80 to 111 from the centre of a still
 * tank on the shooter's side, and the builder dies within MAP_SQUARE_MIDDLE
 * of the burst (lgm_blast_shape 0, the old WinBolo circle; the figures
 * above are for it). So a hit can kill him only while he is 48 or less out:
 * his first 2 ticks out on grass and his first 4 on forest, when the tank
 * is still or drives at the shooter. With the classic lgm_blast_shape, the
 * circle of 144, he dies within 144 of the burst, so the danger lasts while
 * he is 64 or less out: his first 3 ticks on grass and his first 6 on
 * forest. A tank that drives away from the shooter on a road, a boat or a
 * base keeps pace with him, and the danger lasts as long as it does. */
#define LGM_START_OFFSET 16

/* height_slope_speed for the builder: his walking speed cut going uphill and
 * raised a little going down, by the rise from the square he is on to the
 * square one square's length away along the way he is walking. A speed that
 * was above nothing stays above nothing. With the rule at 0 the speed comes
 * back as it went in. */
static BYTE lgmSlopeSpeedAt(GameSim *sim, WORLD x, WORLD y, TURNTYPE angle,
                            BYTE speed) {
  int aheadX;
  int aheadY;
  int scaled;

  if (SIM_RULES_HEIGHT_SLOPE_SPEED(&sim->rules) == 0 || speed == 0) {
    return speed;
  }
  utilCalcDistance(&aheadX, &aheadY, angle, 1 << TANK_SHIFT_MAPSIZE);
  aheadX += (int) x;
  aheadY += (int) y;
  if (aheadX < 0) aheadX = 0; else if (aheadX > WORLD_MAX) aheadX = WORLD_MAX;
  if (aheadY < 0) aheadY = 0; else if (aheadY > WORLD_MAX) aheadY = WORLD_MAX;
  scaled = (int) speed *
           mapHeightSlopePct(sim, &sim->mp,
                             (BYTE) (x >> TANK_SHIFT_MAPSIZE),
                             (BYTE) (y >> TANK_SHIFT_MAPSIZE),
                             (BYTE) (aheadX >> TANK_SHIFT_MAPSIZE),
                             (BYTE) (aheadY >> TANK_SHIFT_MAPSIZE)) / 100;
  if (scaled < 1) scaled = 1;
  if (scaled > 255) scaled = 255;
  return (BYTE) scaled;
}

static BYTE lgmSlopeSpeed(GameSim *sim, lgm *lgman, TURNTYPE angle, BYTE speed) {
  return lgmSlopeSpeedAt(sim, (*lgman)->x, (*lgman)->y, angle, speed);
}

/*********************************************************
*NAME:          lgmApplyStartOffset
*AUTHOR:        Andrew Roth
*CREATION DATE: 12/10/26
*LAST MODIFIED: 16/10/26
*PURPOSE:
*  Moves a builder who has just been put on his tank's
*  centre LGM_START_OFFSET towards his destination. A
*  destination no further off than that leaves him on the
*  tank's centre: he reaches it in his first step anyway,
*  and standing exactly on it would give lgmMoveAway no
*  direction to work an angle from. Whole numbers only so
*  every build walks him the same way.
*
*  The move is not made when it would cross into a map
*  square he could not have stepped onto. A tank can sit
*  within LGM_START_OFFSET of the edge of a square it can
*  drive on and a builder cannot walk on, which by default
*  is deep sea or river. Put down in there, lgmMoveAway
*  finds no speed under him, moves him nowhere and turns
*  him back the same tick. Left on the tank he does what he
*  always did: his step into that square is refused and he
*  slides along its edge. The squares asked about are the
*  two lgmMoveAway asks about for one step, in its order:
*  the one the y part enters, then the one the x part
*  enters from there.
*
*  The blessed square is not counted as walkable here. This
*  runs before lgmNewPrimaryRequest sets blessX/blessY, so
*  for a boat order, or a road order on a river square, with
*  the tank within LGM_START_OFFSET of that square's edge,
*  the river square has no speed and the offset is refused,
*  although lgmMoveAway would let him step onto it
*  (lgmCheckBlessedSquare). He then starts on the tank's
*  centre as he did before there was an offset. That is the
*  safe direction: he loses at most the head start, and is
*  never put somewhere he could not have walked to.
*
*  Nor is it made when he cannot walk on the tank's own
*  square, which is a tank in a river with no boat. He has
*  no speed there and turns back the same tick, and the
*  move could lift him over the bank onto land he could not
*  have reached. He starts on the tank's centre, as he did
*  before there was an offset.
*
*  A tank on a boat is the exception to all of these.
*  lgmMoveAway lets a builder near his boat walk at base
*  speed over any square (lgmCheckTankBoat), so no square
*  is asked about and he always gets the offset.
*
*ARGUMENTS:
*  sim   - Pointer to the game sim structure
*  lgman - Pointer to the lgm structure, already on the
*          tank's centre with destX/destY set
*  tnk   - Pointer to the tank structure
*********************************************************/
static void lgmApplyStartOffset(GameSim *sim, lgm *lgman, tank *tnk) {
  int dx = (int) (*lgman)->destX - (int) (*lgman)->x;
  int dy = (int) (*lgman)->destY - (int) (*lgman)->y;
  /* The square of a WORLD distance can pass 2^32, so it alone is held in
   * 64 bits. */
  uint64_t distSquared = (uint64_t) ((int64_t) dx * dx) + (uint64_t) ((int64_t) dy * dy);
  int dist = 0; /* whole part of the square root of distSquared */
  int bit;

  /* Built one bit at a time from the top, keeping each bit that does not
   * take the square past distSquared. Both ends are WORLD values, so the
   * distance is under 2^17 and seventeen bits cover it. */
  for (bit = 1 << 16; bit != 0; bit >>= 1) {
    uint64_t trial = (uint64_t) (dist | bit);
    if (trial * trial <= distSquared) {
      dist |= bit;
    }
  }
  if (dist > LGM_START_OFFSET) {
    WORLD newX = (WORLD) ((int) (*lgman)->x + dx * LGM_START_OFFSET / dist);
    WORLD newY = (WORLD) ((int) (*lgman)->y + dy * LGM_START_OFFSET / dist);
    BYTE bmx = (BYTE) ((*lgman)->x >> TANK_SHIFT_MAPSIZE);
    BYTE bmy = (BYTE) ((*lgman)->y >> TANK_SHIFT_MAPSIZE);
    BYTE newbmx = (BYTE) (newX >> TANK_SHIFT_MAPSIZE);
    BYTE newbmy = (BYTE) (newY >> TANK_SHIFT_MAPSIZE);
    bool canWalk = TRUE;

    if (lgmCheckTankBoat(lgman, tnk, (WORLD) sim->rules.lgm_boat_leave_offset) == FALSE) {
      if (mapGetManSpeed(sim, &sim->mp, &sim->pb, &sim->bs, bmx, bmy, (*lgman)->playerNum) == 0) {
        canWalk = FALSE;
      }
      if (newbmy != bmy && mapGetManSpeed(sim, &sim->mp, &sim->pb, &sim->bs, bmx, newbmy, (*lgman)->playerNum) == 0) {
        canWalk = FALSE;
      }
      if (newbmx != bmx && mapGetManSpeed(sim, &sim->mp, &sim->pb, &sim->bs, newbmx, newbmy, (*lgman)->playerNum) == 0) {
        canWalk = FALSE;
      }
    }
    if (canWalk == TRUE) {
      (*lgman)->x = newX;
      (*lgman)->y = newY;
    }
  }
}

/*********************************************************
*NAME:          lgmNewPrimaryRequest
*AUTHOR:        John Morrison
*CREATION DATE: 17/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  A new primary request is wanted. Check if it is
*  possible. If so then make it so.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  tnk    - Pointer to the tank structure
*  bs     - Pointer to the base structure
*  mapX   - X Co-ordinate of the new action
*  mapY   - Y Co-ordinate of the new action
*  action - What the new action is
*********************************************************/
void lgmNewPrimaryRequest(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE action) {
  map *mp = &sim->mp;
  BYTE pillNum;
  bool isMine;
  BYTE trees;
  BYTE minesAmount;

  pillNum = LGM_NO_PILL;

  /* If its OK to proceed then set it up */
  if (lgmCheckNewRequest(sim, lgman, tnk, mapX, mapY, &action, &pillNum, &isMine, &trees, &minesAmount, TRUE, TRUE, NULL) == TRUE) {
    (*lgman)->numTrees = trees;
    (*lgman)->numMines = minesAmount;
    if (isMine == TRUE) {
      (*lgman)->state = LGM_STATE_IDLE;
      (*lgman)->inTank = TRUE;
      lgmBackInTank(sim, lgman, tnk, FALSE);
    } else {
      (*lgman)->destX = mapX;
      (*lgman)->destX <<= TANK_SHIFT_MAPSIZE;
      (*lgman)->destY = mapY;
      (*lgman)->destY <<= TANK_SHIFT_MAPSIZE;
      (*lgman)->destX += MAP_SQUARE_MIDDLE;
      (*lgman)->destY += MAP_SQUARE_MIDDLE;
      tankGetWorld(tnk, &((*lgman)->x), &((*lgman)->y));
      /* Before blessX/blessY are set below on purpose: the blessed river
       * square of a boat or road order does not count as walkable, so the
       * offset is refused next to it and he keeps the old start. */
      lgmApplyStartOffset(sim, lgman, tnk);
      (*lgman)->state = LGM_STATE_GOING;
      (*lgman)->action = action;
      (*lgman)->inTank = FALSE;
      switch (action) {
      case LGM_ROAD_REQUEST:
        if (mapGetPos(mp, mapX, mapY) == RIVER) {
          (*lgman)->blessX = mapX;
          (*lgman)->blessY = mapY;
        }
        break;
       case LGM_BOAT_REQUEST:
        (*lgman)->blessX = mapX;
        (*lgman)->blessY = mapY;
        break;
      case LGM_BUILDING_REQUEST:
        (*lgman)->blessX = mapX;
        (*lgman)->blessY = mapY;
        break;
      case LGM_PILL_REQUEST:
        (*lgman)->numPills = pillNum;
        (*lgman)->blessX = mapX;
        (*lgman)->blessY = mapY;
        break;
      case LGM_MINE_REQUEST:
        break;
      default:
        /* Do nothing */
        break;
      }
    }
  } else {
    (*lgman)->state = LGM_STATE_IDLE;
    tankGiveTrees(sim, tnk, trees);
    tankGiveMines(sim, tnk, minesAmount);
    if (pillNum != LGM_NO_PILL) {
      tankPutCarriedPill(tnk, pillNum);
    }
  }
}


bool lgmCheckBlessedSquare(BYTE xValue, BYTE yValue, BYTE action, map *mp, pillboxes *pb, bases *bs, tank *tnk) {
  bool returnValue; /* Value to return */
  BYTE pos;
  bool isBase;
  bool isPill;

  returnValue = TRUE;
  pos = mapGetPos(mp, xValue, yValue);
  isBase = basesExistPos(bs, xValue, yValue);
  isPill = pillsExistPos(pb, xValue, yValue);

  switch (action) {
  case LGM_TREE_REQUEST:
    if (pos == BUILDING || pos == HALFBUILDING || pos == RIVER || pos == BOAT || pos == DEEP_SEA || isPill == TRUE ) {
      returnValue = FALSE;
    }
    break;
  case LGM_ROAD_REQUEST:
    if (pos == BUILDING || pos == HALFBUILDING || pos == BOAT || pos == DEEP_SEA || isPill == TRUE ) {
      returnValue = FALSE;
    }
    break;
  case LGM_BUILDING_REQUEST:
    if (pos == BUILDING || pos == RIVER || pos == BOAT || pos == DEEP_SEA || isPill == TRUE) {
      returnValue = FALSE;
    } 

    break;
  case LGM_PILL_REQUEST:
    if (pos == BUILDING || pos == HALFBUILDING || pos == RIVER || pos == BOAT || pos == DEEP_SEA) {
      returnValue = FALSE;
    }
    break;
  case LGM_BOAT_REQUEST:
    if (pos != RIVER || isPill == TRUE) {
      returnValue = FALSE;
    }
    break;
  default:
    /* Case LGM_REQUEST_MINE */
    if (pos == DEEP_SEA || pos == RIVER || pos == BUILDING || pos == BOAT || pos == HALFBUILDING || isPill == TRUE || isBase == TRUE) {
      returnValue = FALSE;
    }
    break;
  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmMoveAway
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Man is moving towrads his destination.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the base structure
*  tnk    - Pointer to the tank structure
*********************************************************/
void lgmMoveAway(GameSim *sim, lgm *lgman, tank *tnk) {
  map *mp = &sim->mp;
  pillboxes *pb = &sim->pb;
  bases *bs = &sim->bs;
  bool isServer = sim->isServer;
  WORLD conv;
  BYTE speed;     /* speed of terrain currently on */
  TURNTYPE angle; /* Angle of travel */
  TURNTYPE frontAngle; /* Front end angle of travel */
  BYTE bmx;       /* Man Map co-ords */
  BYTE bmy;
  WORLD newmx;
  WORLD newmy;
  BYTE newbmx;
  BYTE newbmy;
  int xAdd;       /* Add amounts */
  int yAdd;
  bool noGo;      /* Set to true if one drection couldn't move */
  bool onBoat;    /* Is the tank on a boat */
  bool stepY;     /* A step in the ground too tall to cross, on each axis */
  bool stepX;

  /* Deal with the tank being on a boat */
  onBoat = lgmCheckTankBoat(lgman, tnk,
                            (WORLD) sim->rules.lgm_boat_leave_offset);

  noGo = FALSE;
  tankGetWorld(tnk, &newmx, &newmy);
  angle = utilCalcAngle((*lgman)->x, (*lgman)->y, (*lgman)->destX, (*lgman)->destY);
  frontAngle = utilCalcAngle((*lgman)->x, (*lgman)->y, newmx, newmy);
  if (isServer == FALSE) {
    frontEndManStatus(clientSimFromSim(sim), FALSE, frontAngle);
  }
  conv = (*lgman)->x;
  conv >>= TANK_SHIFT_MAPSIZE;
  bmx = (BYTE) conv;
  conv = (*lgman)->y;
  conv >>= TANK_SHIFT_MAPSIZE;
  bmy = (BYTE) conv;

  if (onBoat == TRUE) {
    speed = (BYTE) sim->rules.man_speed_refuel_base;
  } else {
    /* He crosses every square at its own terrain speed, the square he is
       going to build on included. That square can read 0: a river under
       a boat or a road, a half-built wall to repair, a live pillbox. There
       he walks at the refuelling base speed instead, so he is never left
       standing still on it. */
    speed = mapGetManSpeed(sim, mp, pb, bs, bmx, bmy, (*lgman)->playerNum);
    if (speed == 0 && bmx == (*lgman)->blessX && bmy == (*lgman)->blessY) {
      speed = (BYTE) sim->rules.man_speed_refuel_base;
    }
  }

  if (onBoat == FALSE) {
    speed = lgmSlopeSpeed(sim, lgman, angle, speed);
  }
  utilCalcDistance(&xAdd, &yAdd, angle, speed);
  newmx = (WORLD) ((*lgman)->x + xAdd);
  newmy = (WORLD) ((*lgman)->y + yAdd);

  newmx >>= TANK_SHIFT_MAPSIZE;
  newmy >>= TANK_SHIFT_MAPSIZE;
  newbmx = (BYTE) newmx;
  newbmy = (BYTE) newmy;
  /* height_step_block: a step too tall to walk over stops him on that axis
     as ground he cannot walk on does, the square he was sent to included. */
  stepY = mapHeightStepBlocks(sim, mp, bmx, bmy, bmx, newbmy);

  /* Huh? */
  if ((mapGetManSpeed(sim, mp, pb, bs, bmx, newbmy, (*lgman)->playerNum)) > 0 || onBoat == TRUE) {

  }

  
/*  utilCalcDistance(&xAdd, &yAdd, angle, speed);
  newmx = (WORLD) ((*lgman)->x + xAdd);
  newmy = (WORLD) ((*lgman)->y + yAdd);

  newmx >>= TANK_SHIFT_MAPSIZE;
  newmy >>= TANK_SHIFT_MAPSIZE;
  newbmx = (BYTE) newmx;
  newbmy = (BYTE) newmy; */

  if (stepY == FALSE && ((mapGetManSpeed(sim, mp, pb, bs, bmx, newbmy, (*lgman)->playerNum)) > 0 || onBoat == TRUE)) {
    (*lgman)->y = (WORLD) ((*lgman)->y  + yAdd);
  } else if (stepY == FALSE && bmx == (*lgman)->blessX && newbmy == (*lgman)->blessY && lgmCheckBlessedSquare(bmx, newbmy, (*lgman)->action, mp, pb, bs, tnk) == TRUE) {
    (*lgman)->y = (WORLD) ((*lgman)->y + yAdd);
    
//  } else if (bmx == (*lgman)->blessX && newbmy == (*lgman)->blessY) {
//    (*lgman)->y = (WORLD) ((*lgman)->y + yAdd);
  } else {
    (*lgman)->obstructed = LGM_BRAIN_PARTIAL;
    noGo = TRUE;
    newbmy = bmy;
  }
  stepX = mapHeightStepBlocks(sim, mp, bmx, newbmy, newbmx, newbmy);
  if (stepX == FALSE && ((((mapGetManSpeed(sim, mp, pb, bs, newbmx, newbmy,(*lgman)->playerNum) )) > 0 && xAdd != 0) || onBoat == TRUE)) {
    (*lgman)->x = (WORLD) ((*lgman)->x + xAdd);
  } else if (stepX == FALSE && newbmx == (*lgman)->blessX && bmy == (*lgman)->blessY && lgmCheckBlessedSquare(newbmx, newbmy, (*lgman)->action, mp, pb, bs, tnk) == TRUE) {
    (*lgman)->x = (WORLD) ((*lgman)->x + xAdd);
//  } else if (newbmx == (*lgman)->blessX && bmy == (*lgman)->blessY) {
//    (*lgman)->x = (WORLD) ((*lgman)->x + xAdd);
  } else if (noGo == TRUE || yAdd == 0) {
    (*lgman)->state = LGM_STATE_RETURN;
  } 

  /* Check for achieved goal */
  if (((*lgman)->x - (*lgman)->destX) >= -sim->rules.lgm_arrive_tolerance &&
      ((*lgman)->x - (*lgman)->destX) <= sim->rules.lgm_arrive_tolerance &&
      ((*lgman)->y - (*lgman)->destY) >= -sim->rules.lgm_arrive_tolerance &&
      ((*lgman)->y - (*lgman)->destY) <= sim->rules.lgm_arrive_tolerance) {
    /* Arrived */
    (*lgman)->waitTime = (BYTE) sim->rules.lgm_build_ticks;
    (*lgman)->state = LGM_STATE_RETURN;
    lgmDoWork(sim, lgman, tnk);
  }

}

/*********************************************************
*NAME:          lgmRecall
*AUTHOR:        John Morrison
*CREATION DATE: 11/09/26
*LAST MODIFIED: 11/09/26
*PURPOSE:
*  Turns the man round wherever he is, so lgmReturn walks
*  him back to the tank from the next tick. The turn is the
*  one lgmMoveAway makes above when it finds the way
*  blocked. The order waiting behind the one in hand goes
*  with him, because a man called back is not to set out
*  again the moment he arrives.
*
*ARGUMENTS:
*  sim    - Pointer to the game sim structure
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
void lgmRecall(GameSim *sim, lgm *lgman) {
  (void)sim;
  (*lgman)->state = LGM_STATE_RETURN;
  (*lgman)->nextAction = LGM_IDLE;
}

/*********************************************************
*NAME:          lgmIsGoingToBuildAt
*PURPOSE:
*  Is the man out on his way to put a road, building or
*  pillbox on this square? Tree growth asks, so that a tree
*  doesn't come up under an order the player has already
*  sent him on. Only the trip in hand counts: a queued order
*  is checked against the square again when he sets out,
*  and a tree he can see by then turns it into farming.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mapX   - X Map Co-ordinate
*  mapY   - Y Map Co-ordinate
*********************************************************/
bool lgmIsGoingToBuildAt(lgm *lgman, BYTE mapX, BYTE mapY) {
  if (*lgman == NULL || (*lgman)->isDead == TRUE || (*lgman)->state != LGM_STATE_GOING) {
    return FALSE;
  }
  if ((*lgman)->action != LGM_ROAD_REQUEST && (*lgman)->action != LGM_BUILDING_REQUEST && (*lgman)->action != LGM_PILL_REQUEST) {
    return FALSE;
  }
  return (BYTE) ((*lgman)->destX >> TANK_SHIFT_MAPSIZE) == mapX && (BYTE) ((*lgman)->destY >> TANK_SHIFT_MAPSIZE) == mapY;
}


/* mapGetManSpeed for lgmReturnStepCore: ctx is an LgmSpeedCtx. */
typedef struct {
  GameSim *sim;
  map *mp;
  pillboxes *pb;
  bases *bs;
  BYTE playerNum;
} LgmSpeedCtx;

static int lgmManSpeedEngine(void *ctx, BYTE mx, BYTE my) {
  LgmSpeedCtx *c = (LgmSpeedCtx *)ctx;
  return (int) mapGetManSpeed(c->sim, c->mp, c->pb, c->bs, mx, my, c->playerNum);
}

/* height_slope_speed for lgmReturnStepCoreEx: ctx is an LgmSpeedCtx. */
static BYTE lgmSlopeEngine(void *ctx, WORLD x, WORLD y, TURNTYPE angle,
                           BYTE speed) {
  LgmSpeedCtx *c = (LgmSpeedCtx *)ctx;
  return lgmSlopeSpeedAt(c->sim, x, y, angle, speed);
}

/* height_step_block for lgmReturnStepCoreEx: ctx is an LgmSpeedCtx. */
static bool lgmStepBlockEngine(void *ctx, BYTE fromX, BYTE fromY, BYTE toX,
                               BYTE toY) {
  LgmSpeedCtx *c = (LgmSpeedCtx *)ctx;
  (void) c;   /* unused when the build has no height rules */
  return mapHeightStepBlocks(c->sim, c->mp, fromX, fromY, toX, toY) ? TRUE
                                                                     : FALSE;
}

/*********************************************************
*NAME:          lgmReturnStepCore
*PURPOSE:
*  One tick of the builder's walk back to his tank (lgmReturn,
*  without its on-top branch), shared by the engine and the
*  brain's c-sim. He walks `angle` at the speed of his square:
*  refuelSpeed on the blessed square or when the tank is on a
*  boat, else speedFn. The y step first, then the x step, each
*  only onto a square with a man speed (or the blessed one).
*  Leaving the blessed square clears it. Returns the speed.
*
*  lgmReturnStepCoreEx adds the height rules: slopeFn (when
*  not NULL and the tank is not on a boat) changes the speed
*  for the slope ahead, and stepFn (when not NULL) refuses a
*  step across a ground step too tall to cross, as for a
*  square with no man speed. lgmReturnStepCore passes NULL
*  for both.
*********************************************************/
int lgmReturnStepCore(WORLD *x, WORLD *y, BYTE *blessX, BYTE *blessY,
                      TURNTYPE angle, bool onBoat, int refuelSpeed,
                      LgmManSpeedFn speedFn, void *ctx, BYTE *obstructed) {
  return lgmReturnStepCoreEx(x, y, blessX, blessY, angle, onBoat, refuelSpeed,
                             speedFn, NULL, NULL, ctx, obstructed);
}

int lgmReturnStepCoreEx(WORLD *x, WORLD *y, BYTE *blessX, BYTE *blessY,
                        TURNTYPE angle, bool onBoat, int refuelSpeed,
                        LgmManSpeedFn speedFn, LgmSlopeFn slopeFn,
                        LgmStepBlockFn stepFn, void *ctx, BYTE *obstructed) {
  BYTE speed;
  BYTE bmx = (BYTE) (*x >> TANK_SHIFT_MAPSIZE);
  BYTE bmy = (BYTE) (*y >> TANK_SHIFT_MAPSIZE);
  WORLD newmx;
  WORLD newmy;
  BYTE newbmx;
  BYTE newbmy;
  int xAdd;
  int yAdd;
  bool stepY;     /* A step in the ground too tall to cross, on each axis */
  bool stepX;

  if ((bmx == *blessX && bmy == *blessY) || onBoat == TRUE) {
    speed = (BYTE) refuelSpeed;
  } else {
    speed = (BYTE) speedFn(ctx, bmx, bmy);
  }
  if (onBoat == FALSE && slopeFn != NULL) {
    speed = slopeFn(ctx, *x, *y, angle, speed);
  }
  utilCalcDistance(&xAdd, &yAdd, angle, speed);
  newmx = (WORLD) (*x + xAdd);
  newmy = (WORLD) (*y + yAdd);

  newmx >>= TANK_SHIFT_MAPSIZE;
  newmy >>= TANK_SHIFT_MAPSIZE;
  newbmx = (BYTE) newmx;
  newbmy = (BYTE) newmy;

  /* height_step_block stops him here as it does on the way out. */
  stepY = (stepFn != NULL) ? stepFn(ctx, bmx, bmy, bmx, newbmy) : FALSE;
  if (stepY == FALSE && (speedFn(ctx, bmx, newbmy) > 0 || onBoat == TRUE)) {
    *y = (WORLD) (*y + yAdd);
  } else if (stepY == FALSE && bmx == *blessX && newbmy == *blessY) {
    *y = (WORLD) (*y + yAdd);
  } else {
    *obstructed = LGM_BRAIN_PARTIAL;
    newbmy = bmy;
  }
  stepX = (stepFn != NULL) ? stepFn(ctx, bmx, newbmy, newbmx, newbmy) : FALSE;
  if (stepX == FALSE && (speedFn(ctx, newbmx, newbmy) > 0 || onBoat == TRUE)) {
    *x = (WORLD) (*x + xAdd);
  } else if (stepX == FALSE && newbmx == *blessX && newbmy == *blessY) {
    *x = (WORLD) (*x + xAdd);
  } else {
    /* Totally obstructed */
    *obstructed = LGM_BRAIN_TOTAL;
  }

  /* If we have moved off the blesssed build square its no longer blessed */
  if ((*x >> TANK_SHIFT_MAPSIZE) != *blessX || (*y >> TANK_SHIFT_MAPSIZE) != *blessY) {
    *blessX = 0;
    *blessY = 0;
  }
  return (int) speed;
}

/*********************************************************
*NAME:          lgmReturn
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 2/12/00
*PURPOSE:
*  Man is moving towards the tank
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp     - Pointer to the map structure
*  pb     - Pointer to the pillbox structure
*  bs     - Pointer to the base structure
*  tnk    - Pointer to the tank structure
*********************************************************/
void lgmReturn(GameSim *sim, lgm *lgman, tank *tnk) {
  map *mp = &sim->mp;
  pillboxes *pb = &sim->pb;
  bases *bs = &sim->bs;
  bool isServer = sim->isServer;
  WORLD conv;
  BYTE speed;     /* speed of terrain currently on */
  TURNTYPE angle; /* Angle of travel */
  BYTE bmx;       /* Man Map co-ords */
  BYTE bmy;
  WORLD newmx;
  WORLD newmy;
  BYTE newbmx;
  BYTE newbmy;
  BYTE newTerrainX=0,newTerrainY=0,currentTerrain=0;
  BYTE onTopEdgeX=0,onTopEdgeY=0;
  bool sameTerrainTypeX = FALSE,sameTerrainTypeY = FALSE;
  int xAdd;       /* Add amounts */
  int yAdd;
  bool onBoat;    /* Is the tank on a boat */

  tankGetWorld(tnk, &newmx, &newmy);

  /* Deal with the tank being on a boat */
  onBoat = lgmCheckTankBoat(lgman, tnk,
                            (WORLD) sim->rules.lgm_boat_return_offset);
  
  angle = utilCalcAngle((*lgman)->x, (*lgman)->y, newmx, newmy);

  if (isServer == FALSE) {
    frontEndManStatus(clientSimFromSim(sim), FALSE, angle);
  }

  conv = (*lgman)->x;
  conv >>= TANK_SHIFT_MAPSIZE;
  bmx = (BYTE) conv;
  conv = (*lgman)->y;
  conv >>= TANK_SHIFT_MAPSIZE;
  bmy = (BYTE) conv;
  
  if (tankIsDestroyed(tnk) || newmx == 0 || newmy == 0) {
    speed = 0;
    return;
  }
  {
    LgmSpeedCtx sc;
    WORLD lx = (*lgman)->x, ly = (*lgman)->y;
    BYTE blx = (*lgman)->blessX, bly = (*lgman)->blessY;
    BYTE obs = (*lgman)->obstructed;
    sc.sim = sim; sc.mp = mp; sc.pb = pb; sc.bs = bs;
    sc.playerNum = (*lgman)->playerNum;
    /* The engine adds the height rules (height_slope_speed,
     * height_step_block); the brain's c-sim walks without them. */
    speed = (BYTE) lgmReturnStepCoreEx(&lx, &ly, &blx, &bly, angle, onBoat,
                                       (int) sim->rules.man_speed_refuel_base,
                                       lgmManSpeedEngine, lgmSlopeEngine,
                                       lgmStepBlockEngine, &sc, &obs);
    (*lgman)->x = lx;
    (*lgman)->y = ly;
    (*lgman)->blessX = blx;
    (*lgman)->blessY = bly;
    (*lgman)->obstructed = obs;
  }

  if((*lgman)->onTop == TRUE){
	/*
	  ok we landed ontop of a obstruction, so, we're going to keep moving get speed, calculate movement.
	*/
    speed = 6; 
	/* speed is a magic number currently, once we detemine what the ontop speed for the various types of 
	   terrain are, this will be adjusted
	*/ 
	utilCalcDistance(&xAdd, &yAdd, angle, speed);
	/* once this algorithm is completed, the below edge numbers need to be defined instead of magic */
	onTopEdgeX = 0;
	onTopEdgeY = 0;
    newmx = (WORLD) ((*lgman)->x + xAdd + onTopEdgeX); /* ontopedge x and y are to give an 'edge' to the obstruction */
    newmy = (WORLD) ((*lgman)->y + yAdd + onTopEdgeY); 

    newmx >>= TANK_SHIFT_MAPSIZE;
    newmy >>= TANK_SHIFT_MAPSIZE;
    newbmx = (BYTE) newmx;
    newbmy = (BYTE) newmy;
    /*
	  ok here we're going to have to check for edges, if we see the edge of the obstruction, we have to stop
	  this is so we don't go outside of the obstruction

      we have to check for edges on the x sides, and the y sides. edges will be determined by weither the terrain next to us
	  is a obstructed object also, if it is, we will run over onto it also, this will allow us to run around ontop
	  of blocks of pills, or bases, so we have to check for any pillbox, enemy bases, and buildings or half buildings.
	
	  so, we will need to know first how close we are to the edge, if we're within a certain number of world coordinates to the 
	  edge of the tile we're on, do a check for a tile we can run onto in the neighbouring area.
	*/
	/* detect the terrain types, don't check diagonal squares. becuase the lgm can't run ontop of diagonal squares */
	currentTerrain = mapGetPos(mp,bmx,bmy);
	newTerrainX = mapGetPos(mp,newbmx,bmy);
   	newTerrainY = mapGetPos(mp,bmx,newbmy);

    if (currentTerrain == BUILDING||currentTerrain == HALFBUILDING){
		if (newTerrainX == BUILDING||newTerrainX == HALFBUILDING){
			sameTerrainTypeX = TRUE;
		}
		if (newTerrainY == BUILDING||newTerrainY == HALFBUILDING){
			sameTerrainTypeY = TRUE;
		}
	} else {
		/* do the check to see if pills/bases are beside each other, to allow the lgm to run around ontop of pills or bases.
		   if pills exist in the current location, then check to see if the new location is also a pill, if it is, you can go onto it.
		*/
		if (pillsExistPos(pb, bmx, bmy) == TRUE){
			if (pillsExistPos(pb, newbmx, bmy) == TRUE){
				sameTerrainTypeX = TRUE;
			}
			if (pillsExistPos(pb, bmx, newbmy) == TRUE){
				sameTerrainTypeY = TRUE;
			}
		} else {
			/* bases will be a bit more complicated, I will have to check for base ownership.
			   can't have tbe lgm running over onto a based owned by the player.
			*/
			if (basesExistPos(bs, bmx, bmy) == TRUE)
			{
				if (basesExistPos(bs, newbmx, bmy) == TRUE){
					if(basesAmOwner(sim,(*lgman)->playerNum, newbmx, bmy)==TRUE){
					  sameTerrainTypeX = FALSE;
					} else {
  					  sameTerrainTypeX = TRUE;
					}
				}
				if (basesExistPos(bs, bmx, newbmy) == TRUE){
					if(basesAmOwner(sim,(*lgman)->playerNum, bmx, newbmy)==TRUE){
					  sameTerrainTypeY = FALSE;
					} else {
					  sameTerrainTypeY = TRUE;
					}
				}
			} else {
			  /* must not be ontop of a building anymore, since its failed all the checks, onTop = false*/
			  (*lgman)->onTop = FALSE;
			}
		} 
	}
	// if the lgm's old mapx coordinate is still the same, then we can add xAdd and yAdd to the lgm's coordinates)
	// ok so the below works, now we need to modify it, to allow us to run onto tiles that are next to us.
	if (bmx == newbmx||sameTerrainTypeX == TRUE){
	  (*lgman)->x = (WORLD) ((*lgman)->x + xAdd);
	}
	if (bmy == newbmy||sameTerrainTypeY == TRUE){
	  (*lgman)->y = (WORLD) ((*lgman)->y + yAdd);
	}
	speed = 0;
  }

  /* Check for achieved goal */
  tankGetWorld(tnk, &newmx, &newmy);
  if (((*lgman)->x - newmx) >= -sim->rules.lgm_return_tolerance &&
      ((*lgman)->x - newmx) <= sim->rules.lgm_return_tolerance &&
      ((*lgman)->y - newmy) >= -sim->rules.lgm_return_tolerance &&
      ((*lgman)->y - newmy) <= sim->rules.lgm_return_tolerance) {
    /* Arrived back at tank */
    (*lgman)->state = LGM_STATE_IDLE;
    (*lgman)->inTank = TRUE;
    (*lgman)->action = LGM_IDLE;
    (*lgman)->blessX = 0;
    (*lgman)->blessY = 0;
    lgmBackInTank(sim, lgman, tnk, TRUE);
    if (isServer == FALSE) {
      frontEndManClear(clientSimFromSim(sim));
    }
  }
}



/*********************************************************
*NAME:          lgmDoWork
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Man has arrived at objective. Do whatever it is he
*  came to do.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  mp - Pointer to the map structure
*  pb - Pointer to the pillbox structure 
*  bs - Pointer to the bases structure 
*********************************************************/
void lgmDoWork(GameSim *sim, lgm *lgman, tank *tnk) {
  map *mp = &sim->mp;
  pillboxes *pb = &sim->pb;
  bases *bs = &sim->bs;
  bool isServer = sim->isServer;
  WORLD conv;      /* Used for conversion */
  BYTE bmx;        /* Dest Map co-ords */
  BYTE bmy;
  pillbox addPill; /* Pill to add if required */
  bool isMine;     /* Is the item a mine */
  bool isPill;
  bool isBase;
  BYTE terrain;

  conv = (*lgman)->destX;
  conv >>= TANK_SHIFT_MAPSIZE;
  bmx = (BYTE) conv;
  conv = (*lgman)->destY;
  conv >>= TANK_SHIFT_MAPSIZE;
  bmy = (BYTE) conv;
  isPill = pillsExistPos(pb, bmx, bmy);
  isBase = basesExistPos(bs, bmx, bmy);

  isMine = FALSE;
  terrain = mapGetPos(mp, bmx, bmy);
  if (terrain >= MINE_START && terrain <= MINE_END) {
    terrain -= MINE_SUBTRACT;
    isMine = TRUE;
  }


  switch ((*lgman)->action) {
  case LGM_TREE_REQUEST:
    minesExpAddItem(sim, &sim->minesExplosions, mp, bmx, bmy);
    if (terrain == FOREST && isBase == FALSE && isPill == FALSE) {
      if (isMine == TRUE) {
        mapSetPos(sim, mp, bmx, bmy, (BYTE) (GRASS+MINE_SUBTRACT), TRUE, FALSE);
      } else {
        mapSetPos(sim, mp, bmx, bmy, GRASS, TRUE, FALSE);
      }
      (*lgman)->numTrees = (BYTE) sim->rules.lgm_gather_trees;
      sim->callbacks.soundDist(sim->callbacks.ctx, farmingTreeNear, bmx, bmy);
      if (sim->callbacks.recordPlayerAction) sim->callbacks.recordPlayerAction(sim->callbacks.ctx, (*lgman)->playerNum, PLAYER_ACTION_FARM, bmx, bmy);
      if (isServer && sim->callbacks.built) {
        sim->callbacks.built(sim->callbacks.ctx, (*lgman)->playerNum,
                             (*lgman)->action, bmx, bmy);
      }
    }
    if (!sim->isServer) { clientSimRecalc((struct ClientSim *)sim); }
    break;
  case LGM_ROAD_REQUEST:
/* HUH?    minesExpAddItem(mp, bmx, bmy); */
    if (terrain != BUILDING && terrain != HALFBUILDING && terrain != BOAT && terrain != DEEP_SEA && isPill == FALSE && isBase == FALSE) {
      if (isMine == TRUE) {
        mapSetPos(sim, mp, bmx, bmy, (BYTE) (ROAD+MINE_SUBTRACT), TRUE, FALSE);
      } else {
        mapSetPos(sim, mp, bmx, bmy, ROAD, TRUE, FALSE);
      }
      (*lgman)->numTrees = 0;
      sim->callbacks.soundDist(sim->callbacks.ctx, manBuildingNear, bmx, bmy);

      lgmCheckRemove(sim, terrain, bmx, bmy);
      if (isServer && sim->callbacks.built) {
        sim->callbacks.built(sim->callbacks.ctx, (*lgman)->playerNum,
                             (*lgman)->action, bmx, bmy);
      }
      if (!sim->isServer) { clientSimRecalc((struct ClientSim *)sim); }
    }
    break;
  case LGM_BUILDING_REQUEST:
    if (terrain != BUILDING && terrain != RIVER && terrain != BOAT && terrain != DEEP_SEA && isPill == FALSE && isBase == FALSE) {
      if (isMine != TRUE) {
        mapSetPos(sim, mp, bmx, bmy, BUILDING, TRUE, FALSE);
        /* Only this branch builds anything — the other one sets off the mine
           that was under the square and leaves it a crater. */
        if (isServer && sim->callbacks.built) {
          sim->callbacks.built(sim->callbacks.ctx, (*lgman)->playerNum,
                               (*lgman)->action, bmx, bmy);
        }
      } else {
        minesExpAddItem(sim, &sim->minesExplosions, mp, bmx, bmy);
      }
      (*lgman)->numTrees = 0;
      sim->callbacks.soundDist(sim->callbacks.ctx, manBuildingNear, bmx, bmy);
      lgmCheckRemove(sim, terrain, bmx, bmy);
      if (!sim->isServer) { clientSimRecalc((struct ClientSim *)sim); }
    }
    break;
  case LGM_BOAT_REQUEST:
    if (terrain == RIVER) {
      mapSetPos(sim, mp, bmx, bmy, BOAT, TRUE, FALSE);
      (*lgman)->numTrees = 0;
      if (isServer && sim->callbacks.built) {
        sim->callbacks.built(sim->callbacks.ctx, (*lgman)->playerNum,
                             (*lgman)->action, bmx, bmy);
      }
      if (!sim->isServer) { clientSimRecalc((struct ClientSim *)sim); }
    }
    break;
  case LGM_MINE_REQUEST:
    if ((isPill == FALSE && isBase == FALSE) && (terrain == SWAMP || terrain == CRATER || terrain == ROAD || terrain == FOREST || terrain == RUBBLE || terrain == GRASS)) {
      if (isMine == TRUE) {
        minesExpAddItem(sim, &sim->minesExplosions, mp, bmx, bmy);
      } else {
        mapSetPos(sim, mp, bmx, bmy, (BYTE) (terrain + MINE_SUBTRACT), FALSE, FALSE);
        minesAddItem(&sim->mns, bmx, bmy);
        minesSetOwner(&sim->mns, bmx, bmy, (*lgman)->playerNum);
        if (sim->callbacks.recordPlayerAction) sim->callbacks.recordPlayerAction(sim->callbacks.ctx, (*lgman)->playerNum, PLAYER_ACTION_MINE, bmx, bmy);
        if (isServer && sim->callbacks.mineLaid) {
          sim->callbacks.mineLaid(sim->callbacks.ctx, (*lgman)->playerNum, bmx, bmy);
        }
        (*lgman)->numMines = 0;
        if (sim->isServer && sim->hiddenMines) {
          sim->callbacks.mineVisible(sim->callbacks.ctx, bmx, bmy, (*lgman)->playerNum);
        }
        sim->callbacks.soundDist(sim->callbacks.ctx, manLayingMineNear, bmx, bmy);
      }
      if (!sim->isServer) { clientSimRecalc((struct ClientSim *)sim); }
    }
    break;
  case LGM_PILL_REQUEST:
    addPill.x = bmx;
    addPill.y = bmy;
    if ((*lgman)->numPills == LGM_NO_PILL) {
      /* Repair pill */
      if (isPill == TRUE) {
        /* Keep whatever the repair didn't need — it rides back to the tank */
        (*lgman)->numTrees = pillsRepairPos(sim, pb, bmx, bmy, (*lgman)->numTrees);
        sim->callbacks.soundDist(sim->callbacks.ctx, manBuildingNear, bmx, bmy);
        if (isServer && sim->callbacks.built) {
          sim->callbacks.built(sim->callbacks.ctx, (*lgman)->playerNum,
                               (*lgman)->action, bmx, bmy);
        }
      }
    } else {
      if (isPill == FALSE && isBase == FALSE && minesExistPos(&sim->mns, &sim->mp, bmx, bmy) == FALSE && terrain != BUILDING && terrain != HALFBUILDING && terrain != RIVER && terrain != BOAT && terrain != DEEP_SEA) {
        if (isMine == TRUE) {
          /* Whose mine he set off, read before anything below can take it off
             the field. The can_die question names the layer; nobody is
             credited, as with every other mine. */
          BYTE mineLayer = minesGetOwner(&sim->mns, bmx, bmy);
          minesExpAddItem(sim, &sim->minesExplosions, mp, bmx, bmy);
          floodAddItem(&sim->ff, bmx, bmy,
                       (BYTE) sim->rules.flood_fill_ticks);
          lgmDeathCheck(sim, lgman, (WORLD) ((bmx << M_W_SHIFT_SIZE) +MAP_SQUARE_MIDDLE), (WORLD) ((bmy<< M_W_SHIFT_SIZE)+MAP_SQUARE_MIDDLE), NEUTRAL, mineLayer, DMG_SRC_MINE, DMG_NO_PILL, tnk);
          sim->callbacks.soundDist(sim->callbacks.ctx, mineExplosionNear, bmx, bmy);
          mapSetPos(sim, mp, bmx, bmy, CRATER, TRUE, FALSE);
        } else {
          (*lgman)->numTrees = 0;
          addPill.owner = (*lgman)->playerNum;
          addPill.armour = (BYTE) sim->rules.pill_max_armour;
          addPill.speed = pillsGetAttackSpeed(pb, (*lgman)->numPills);
          addPill.coolDown = 0;
          addPill.inTank = FALSE;
          addPill.justSeen = FALSE;
          pillsSetPill(sim, pb, &addPill, (*lgman)->numPills);
          sim->callbacks.soundDist(sim->callbacks.ctx, manBuildingNear, bmx, bmy);
          if (isServer == FALSE) {
            frontEndStatusPillbox(clientSimFromSim(sim), (*lgman)->numPills, (pillsGetAllianceNum(sim, pb, (*lgman)->numPills)));
          }
          /* numPills is the pillbox number, counted from one, and is about to
             be cleared; the event carries the 0-based item[] slot. The armour
             is read back off the square rather than from addPill: pillsSetPill
             clamps what it is handed to the sim's cap, and the event has to
             say what the pillbox actually has on it. */
          if (isServer && sim->callbacks.pillPlaced &&
              (*lgman)->numPills > 0) {
            sim->callbacks.pillPlaced(sim->callbacks.ctx, (*lgman)->playerNum,
                                      (BYTE)((*lgman)->numPills - 1), bmx, bmy,
                                      pillsGetArmourPos(pb, bmx, bmy));
          }
          (*lgman)->numPills = LGM_NO_PILL;
          if (sim->callbacks.recordPlayerAction) sim->callbacks.recordPlayerAction(sim->callbacks.ctx, (*lgman)->playerNum, PLAYER_ACTION_BUILD, bmx, bmy);
        }
      }
    }
    lgmCheckRemove(sim, terrain, bmx, bmy);
    if (!sim->isServer) { clientSimRecalc((struct ClientSim *)sim); }
    break;
  default:
    /* do nothing */
    break;
  }
}


/*********************************************************
*NAME:          lgmBackInTank
*AUTHOR:        John Morrison
*CREATION DATE: 18/01/99
*LAST MODIFIED: 01/02/03
*PURPOSE:
*  Man has arrived back in tank. Dump stuff off
*
*ARGUMENTS:
*  lgman     - Pointer to the lgm sturcture
*  mp        - Pointer to the map structure
*  pb        - Pointer to the pillbox structure
*  bs        - Pointer to the base structure
*  tnk       - Pointer to the tank structure
*  sendItems - If TRUE, send the carriend items back
*              to the client
*********************************************************/
void lgmBackInTank(GameSim *sim, lgm *lgman, tank *tnk, bool sendItems) {
  bool isServer = sim->isServer;
  (void)sendItems;

  if ((*lgman)->numTrees > 0) {
    tankGiveTrees(sim, tnk, (*lgman)->numTrees);
    (*lgman)->numTrees = 0;
  }
  if ((*lgman)->numPills != LGM_NO_PILL) {
    tankPutCarriedPill(tnk, (*lgman)->numPills);
    (*lgman)->numPills = LGM_NO_PILL;
  }
  if ((*lgman)->numMines > 0) {
    tankAddMines(sim, tnk, (*lgman)->numMines);
    (*lgman)->numMines = 0;
  }

  if (isServer == TRUE) {
    if ((*lgman)->nextAction != LGM_IDLE) {
      /* Server-authoritative: immediately start the queued action */
      BYTE nextX = (*lgman)->nextX;
      BYTE nextY = (*lgman)->nextY;
      BYTE nextAct = (*lgman)->nextAction;
      (*lgman)->nextAction = LGM_IDLE;
      lgmNewPrimaryRequest(sim, lgman, tnk, nextX, nextY, nextAct);
    }
  } else {
    if ((*lgman)->nextAction != LGM_IDLE) {
      /* Network game — client side */
      BYTE pillNum;
      bool isMine;
      BYTE trees;
      BYTE minesAmount;
      bool ok;
      BYTE action;
      action = (*lgman)->nextAction;
      ok = lgmCheckNewRequest(sim, lgman, tnk, (*lgman)->nextX, (*lgman)->nextY, &action, &pillNum, &isMine, &trees, &minesAmount, FALSE, TRUE, NULL);
      (*lgman)->numTrees = trees;
      (*lgman)->numMines = minesAmount;

      if (ok) {
        (*lgman)->action = action;
      }
      (*lgman)->nextAction = LGM_IDLE;
    }
  }
}

/*********************************************************
*NAME:          lgmSetCarried
*AUTHOR:        John Morrison
*CREATION DATE: 11/09/26
*LAST MODIFIED: 11/09/26
*PURPOSE:
*  Writes what the man is carrying out to his job. Both
*  amounts are capped at what a tank can hold, because
*  everything he carries came out of one and lgmBackInTank
*  above unloads it into one.
*
*ARGUMENTS:
*  sim    - The game whose rules the caps come from
*  lgman  - Pointer to the lgm sturcture
*  trees  - Trees he is to carry
*  mines  - Mines he is to carry
*********************************************************/
void lgmSetCarried(GameSim *sim, lgm *lgman, BYTE trees, BYTE mines) {
  BYTE maxTrees = (BYTE) sim->rules.tank_full_trees;
  BYTE maxMines = (BYTE) sim->rules.tank_full_mines;
  (*lgman)->numTrees = (trees > maxTrees) ? maxTrees : trees;
  (*lgman)->numMines = (mines > maxMines) ? maxMines : mines;
}

/*********************************************************
*NAME:          lgmOnScreen
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns wehther the man is on screen
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  leftPos   - Left bounds of screen
*  rightPos  - Right bounds of screen
*  top    - Top bounds of screen
*  bottom - Bottom bounds of screen
*********************************************************/
bool lgmOnScreen(lgm *lgman, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom) {
  bool returnValue; /* Value to return */
  BYTE x;     /* Map X and Y Positions (relative to screen) */
  BYTE y;
 
  returnValue = FALSE;
  /* The square lgmGetScreenCoords draws him on; see the note there. */
  x = (BYTE) ((*lgman)->x >> TANK_SHIFT_MAPSIZE);
  y = (BYTE) ((*lgman)->y >> TANK_SHIFT_MAPSIZE);
  if (x >= leftPos && x < rightPos && y >= top && y < bottom && (*lgman)->state != LGM_STATE_IDLE && (*lgman)->inTank == FALSE) {
    returnValue = TRUE; 
  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmGetScreenCoords
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns wehther the man is on screen
*
*ARGUMENTS:
*  lgman   - Pointer to the lgm sturcture
*  leftPos - Left bounds of screen
*  topPos  - Top bounds of screen
*  mx      - X Map co ord
*  my      - Y Map co ord
*  px      - X pixel co ord
*  py      - Y pixel co ord
*********************************************************/
void lgmGetScreenCoords(lgm *lgman, BYTE leftPos, BYTE topPos, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame) {
  WORLD conv; /* Used for Bit shifting */

  /* This is only ever asked of the player's own man on the client, and the
     position the client holds for him is not his true position: it is the
     square and game pixel the server sent, put back together by
     clientApplySnapshot (square << 8 + pixel << 4). The server's
     lgmGetMX/MY/PX/PY have already taken the drawing offset off (1 and 2
     world units on foot, half a square on the helicopter frame) and rounded
     down to a game pixel. Taking the offset off and rounding down again here
     drew the player's own man one game pixel further up and left than every
     other player's man, and his own helicopter half a square up and left.
     So hand back the square and pixel exactly as they arrived, which is what
     playersMakeScreenLgm does for the other players. */
  if ((*lgman)->isDead == TRUE) {
    *frame = LGM_HELICOPTER_FRAME;
  } else {
    *frame = (*lgman)->frame;
  }
  conv = (*lgman)->x;
  conv >>= TANK_SHIFT_MAPSIZE;
  *mx = (BYTE) conv - leftPos;
  conv = (*lgman)->y;
  conv >>= TANK_SHIFT_MAPSIZE;
  *my = (BYTE) conv - topPos;
  conv = (*lgman)->x;
  conv <<= TANK_SHIFT_MAPSIZE;
  conv >>= TANK_SHIFT_PIXELSIZE;
  *px = (BYTE) conv;
  conv = (*lgman)->y;
  conv <<= TANK_SHIFT_MAPSIZE;
  conv >>= TANK_SHIFT_PIXELSIZE;
  *py = (BYTE) conv;
}


/*********************************************************
*NAME:          lgmDeathCheckAtPosition
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 17/04/26
*PURPOSE:
*  Called when an item explodes to check to see if the
*  lgm should be killed. Tests against supplied world
*  position (for lag compensation). Death effects use the
*  LGM's real current position.
*
*ARGUMENTS:
*  sim       - Pointer to the game sim structure
*  lgman     - Pointer to the lgm pointer
*  lgmWorldX - LGM X world position to test against
*  lgmWorldY - LGM Y world position to test against
*  wx        - X World co ord of explosion
*  wy        - Y World co ord of explosion
*  owner     - Who is credited with the kill (NEUTRAL for
*              mines and blasts)
*  attacker  - Who the can_die question names: the shell's
*              owner, the mine's layer or the tank whose
*              blast it was
*  cause     - The DMG_SRC_* the can_die question is handed
*  pill      - The pill index whose shell it was, or
*              DMG_NO_PILL
*  tnk       - Pointer to the tank
*  squareHit - TRUE when the explosion is a shell's hit on
*              the thing on its square (a pillbox, a wall,
*              a forest, a boat, the shore a boat's shell
*              stops on or a bridge), the hit that kills the pill or
*              turns the wall to rubble included: the square
*              rule applies
*********************************************************/
/* Whether an explosion at (wx, wy) catches a man at (lgmWorldX, lgmWorldY):
   in the lgm_blast_shape rule's area round it on open ground (within 144
   in the classic table, lgmBlastOpenGroundCatches), or on the very
   square when the explosion is on a wall, a live pillbox or a base, or is a
   shell's hit on the pillbox, the wall or the terrain on its square
   (squareHit). The one test every builder death is decided by.

   A tank's explosion that damages a live pillbox passes squareHit too
   (tkExplosionBigExplosion), for the same reason: the pill was live when
   the explosion went off, so the square is solid even when that damage
   took its armour to 0.

   squareHit: the shell hit the pill, the wall or the terrain on this
   square (shellsCalcCollision outSquareHit). That is a hit on the square
   whatever the hit left there, so the shot that kills a pill (its armour
   is already 0 here) and the fifth shot on a wall (the square is already
   rubble here) kill a builder anywhere on the square and nobody off it, as
   the hits before them do. Mac Bolo does the same: a shell's hit on a
   square explodes at that square, and the explosion kills the builder
   only on that square.

   The square of a pill that was dead before the blast is open ground:
   shells fly over a dead pill, so a blast near the edge of its square (a
   shell that ran out there or hit a tank there, a tank's or a mine's
   explosion) must reach a builder just across that edge, as it would on
   any open square. */
static bool lgmBlastCatches(GameSim *sim, WORLD lgmWorldX, WORLD lgmWorldY, WORLD wx, WORLD wy, bool squareHit, LgmBlastOutcome *out) {
  map *mp = &sim->mp;
  pillboxes *pb = &sim->pb;
  bases *bs = &sim->bs;
  BYTE checkMapX;                   /* LGM X Map co-ordinate (from check position) */
  BYTE checkMapY;                   /* LGM Y Map co-ordinate (from check position) */
  bool solid;                       /* Is the map square the lgm on solid or not */
  BYTE pos;
  BYTE mx, my;
  WORLD conv;

  /* Map coords from check position — used for hit detection */
  conv = lgmWorldX;
  conv >>= 8;
  checkMapX = (BYTE) conv;
  checkMapY = (BYTE) ((unsigned int) (lgmWorldY) >> 8);
  mx = (BYTE) (wx >> 8);
  my = (BYTE) (wy >> 8);

  pos = mapGetPos(mp, mx, my);
  solid = FALSE;
  if (squareHit == TRUE || pos == BUILDING || pos == HALFBUILDING || pillsIsPillHit(pb, mx, my) == TRUE || basesExistPos(bs, mx, my) == TRUE) {
    solid = TRUE;
  }
  /* For the round log's log_BuilderCheck only (shellsBlastTestBuilder):
     which rule the test used. Nothing here reads it. */
  if (out != NULL) {
    out->solid = solid;
    out->onSquare = (checkMapX == mx && checkMapY == my);
  }
  /* On a solid square only his own square; on open ground the
     lgm_blast_shape rule's area round the explosion (a circle of radius
     144, within pill_range, in the classic table). The rule is in
     hit_rules.h, which the Log Viewer draws the builder's hit box from. */
  return hitRulesBuilderCaught(solid, checkMapX == mx && checkMapY == my,
                               (double) ((long) wx - (long) lgmWorldX),
                               (double) ((long) wy - (long) lgmWorldY),
                               sim->rules.lgm_blast_shape, sim->rules.pill_range);
}

/* hit_rules.h measures the half-square circle in HIT_RULES_HALF_SQUARE. */
BOLO_STATIC_ASSERT(HIT_RULES_HALF_SQUARE == MAP_SQUARE_MIDDLE,
                   hit_rules_half_square_is_map_square_middle);

void lgmDeathCheckAtPosition(GameSim *sim, lgm *lgman, WORLD lgmWorldX, WORLD lgmWorldY, WORLD wx, WORLD wy, BYTE owner, BYTE attacker, BYTE cause, BYTE pill, tank *tnk, bool squareHit) {
  lgmDeathCheckAtPositionReport(sim, lgman, lgmWorldX, lgmWorldY, wx, wy, owner,
                                attacker, cause, pill, tnk, squareHit, NULL);
}

void lgmDeathCheckAtPositionReport(GameSim *sim, lgm *lgman, WORLD lgmWorldX, WORLD lgmWorldY, WORLD wx, WORLD wy, BYTE owner, BYTE attacker, BYTE cause, BYTE pill, tank *tnk, bool squareHit, LgmBlastOutcome *out) {
  bool isServer = sim->isServer;
  bool dead;                        /* Are we dead */


  if (isServer == TRUE && (*lgman)->isDead == FALSE && (*lgman)->inTank == FALSE) {
    dead = lgmBlastCatches(sim, lgmWorldX, lgmWorldY, wx, wy, squareHit, out);
    if (out != NULL) {
      out->tested = TRUE;
      out->caught = dead;
    }

    if (dead == TRUE) {
      /* The engine's own test says the blast caught him; the host has the
         last word, and a refusal leaves him untouched. Asked here rather
         than inside lgmKill, because a death a script orders outright goes
         straight to lgmKill and is not the host's to reconsider. Every
         builder death in the engine comes through this test, so this covers
         shells, mine and tank explosions and his own mine alike. The
         question may name somebody the kill below does not credit: a mine's
         layer and a blast's tank are asked about and credited with nothing. */
      if (gameSimCanDie(sim, DIE_KIND_BUILDER, (*lgman)->playerNum, attacker,
                        cause, pill) != FALSE) {
        lgmKill(sim, lgman, tnk, owner);
        if (out != NULL) {
          out->died = TRUE;
        }
      } else if (out != NULL) {
        out->refused = TRUE;
      }
    }
  }
}

/*********************************************************
*NAME:          lgmDropCarriedPill
*AUTHOR:        John Morrison
*CREATION DATE: 16/09/26
*LAST MODIFIED: 16/09/26
*PURPOSE:
*  Puts the pillbox the man is carrying down on the map and
*  leaves him carrying nothing. It lands dead, owned by him,
*  on the first square that will hold one in the spiral
*  round his feet that a dead tank's pills are put down
*  with (pillsDropSpiralFind). Does nothing if he is
*  carrying no pillbox.
*
*  Dying does this — lgmKill calls it — and so must his
*  player leaving while he is out on the errand. A pillbox in
*  his hands is in no tank's carry list, so the tank teardown
*  that drops the rest of a leaver's cargo never sees it.
*  Left undone, its record survives still marked as carried
*  by a man who no longer exists: off the map, nobody's to
*  pick up, gone for the rest of the round.
*
*ARGUMENTS:
*  sim    - The game the man belongs to
*  lgman  - Pointer to the lgm pointer
*********************************************************/
void lgmDropCarriedPill(GameSim *sim, lgm *lgman) {
  pillboxes *pb = &sim->pb;
  pillbox item;           /* Item to write back into the pillbox list */
  BYTE lgmMapX;           /* The square he is standing on */
  BYTE lgmMapY;
  pillsDropSpiral spiral; /* The search for somewhere to put it */
  WORLD conv;

  if (*lgman == NULL || (*lgman)->numPills == LGM_NO_PILL) {
    return;
  }

  conv = (*lgman)->x;
  conv >>= 8;
  lgmMapX = (BYTE) conv;
  lgmMapY = (BYTE) ((unsigned int) ((*lgman)->y) >> 8);

  /* The same search a dead tank's pills are put down with, round the
     square he is on, as Mac Bolo does. On a map where no square will hold
     a pill, the search clears one (see pillsDropSpiralFind). */
  /* NEUTRAL: his own tank, if he still has one, is alive and may be on a
     boat, so the search leaves its square alone like any other tank's. */
  pillsDropSpiralStart(&spiral, lgmMapX, lgmMapY, NEUTRAL);
  if (sim->isServer == TRUE &&
      pillsDropSpiralFind(sim, &spiral, &item.x, &item.y)) {
    item.armour = 0;
    item.owner = (*lgman)->playerNum;
    item.speed = (BYTE) sim->rules.pill_attack_ticks;
    item.reload = (BYTE) sim->rules.pill_attack_ticks;
    item.coolDown = 0;
    item.inTank = FALSE;
    item.justSeen = FALSE;
    pillsSetPill(sim, pb, &item, (*lgman)->numPills);
    /* Same event a builder finishing the job raises, because it is the same
       fact: a pillbox that was in somebody's hands is on the map again. The
       armour byte is what says this one is dead rather than built. numPills
       is counted from one and the event carries the 0-based item[] slot. */
    if (sim->callbacks.pillPlaced && (*lgman)->numPills > 0) {
      sim->callbacks.pillPlaced(sim->callbacks.ctx, (*lgman)->playerNum,
                                (BYTE)((*lgman)->numPills - 1), item.x, item.y,
                                pillsGetArmourPos(pb, item.x, item.y));
    }
  }
  (*lgman)->numPills = LGM_NO_PILL;
  if (sim->isServer == FALSE) { clientSimRecalc((struct ClientSim *)sim); }
}

/*********************************************************
*NAME:          lgmKill
*AUTHOR:        John Morrison
*CREATION DATE: 11/09/26
*LAST MODIFIED: 11/09/26
*PURPOSE:
*  Kills the man where he stands. The caller decides whether
*  he dies — lgmDeathCheckAtPosition above tests an
*  explosion against him — and this is what dying does: the
*  dying sound, the pillbox he was carrying put down on the
*  nearest square that will hold one, the dead flag and the
*  helicopter frame, the tank marked as where he is headed
*  and a random start to fly in from, then the record, the
*  WinBolo.net reports and the newswire event.
*
*ARGUMENTS:
*  sim    - Pointer to the game sim structure
*  lgman  - Pointer to the lgm pointer
*  tnk    - Pointer to the tank, or NULL when the man has
*           none left to fly back to
*  owner  - Who is credited with the kill (NEUTRAL for a
*           death nobody caused, as a mine is)
*********************************************************/
void lgmKill(GameSim *sim, lgm *lgman, tank *tnk, BYTE owner) {
  bool isServer = sim->isServer;
  starts *sts = &sim->ss;
  BYTE lgmMapX;                     /* LGM X Map co-ordinate (from real position) */
  BYTE deathMX;                     /* The square he died on, for the record */
  BYTE deathMY;
  BYTE lgmMapY;                     /* LGM Y Map co-ordinate (from real position) */
  TURNTYPE dummy;                   /* Dummy variable used for paremeter passing */
  WORLD conv;

  /* Map coords from real position — used for pill drop, sound, etc.
   * Raw >>8, the same mapping the movement code uses (lgmMoveAway /
   * lgmReturn): the man's x/y is his authoritative hit point. The old
   * -1/-2 world-unit nudge (1/16th of a game pixel) could map a man
   * pinned flush against a wall's south/east edge INTO the wall square,
   * so a shell demolishing that wall killed a man standing on open
   * ground beside it — movement never lets him enter a solid square. */
  conv = (*lgman)->x;
  conv >>= 8;
  lgmMapX = (BYTE) conv;
  lgmMapY = (BYTE) ((unsigned int) ((*lgman)->y) >> 8);

  sim->callbacks.soundDist(sim->callbacks.ctx, manDyingNear, lgmMapX, lgmMapY);
  (*lgman)->isDead = TRUE;
  (*lgman)->frame = LGM_HELICOPTER_FRAME;
  (*lgman)->numTrees = 0;
  (*lgman)->numMines = 0;
  (*lgman)->nextAction = LGM_IDLE;
  lgmDropCarriedPill(sim, lgman);
  if (tnk != NULL && *tnk != NULL) {
    tankGetWorld(tnk, &((*lgman)->destX), &((*lgman)->destY));
  } else {
    /* Owner has no live tank (e.g. the player left while their man was
       out of the tank). Fall back to the man's current position rather
       than dereferencing a destroyed tank. */
    (*lgman)->destX = (*lgman)->x;
    (*lgman)->destY = (*lgman)->y;
  }

  /* Check for tank in mines (i.e. dead) send builder back to spoke it died*/
  if ((*lgman)->destX <= ((MAP_MINE_EDGE_LEFT+1) << 8) || (*lgman)->destX >= ((MAP_MINE_EDGE_RIGHT-1) << 8) || (*lgman)->destY <= ((MAP_MINE_EDGE_TOP+1) << 8) || (*lgman)->destY >= ((MAP_MINE_EDGE_BOTTOM-1) << 8)) {
    (*lgman)->destX = (*lgman)->x;
    (*lgman)->destY = (*lgman)->y;
  }

  /* Where he died, before the fly-in start below overwrites his position:
     the record and the loss event name this square, not the one he flies
     back in from. */
  deathMX = (BYTE)((*lgman)->x >> M_W_SHIFT_SIZE);
  deathMY = (BYTE)((*lgman)->y >> M_W_SHIFT_SIZE);

  startsGetRandStart(sim, sts, &lgmMapX, &lgmMapY, &dummy);
  (*lgman)->x = lgmMapX;
  (*lgman)->x <<= TANK_SHIFT_MAPSIZE;
  (*lgman)->x += MAP_SQUARE_MIDDLE;
  (*lgman)->y = lgmMapY;
  (*lgman)->y <<= TANK_SHIFT_MAPSIZE;
  (*lgman)->y += MAP_SQUARE_MIDDLE;
  lgmFlyFrom(lgman, (*lgman)->x, (*lgman)->y);
  if (isServer == FALSE) {
    frontEndManStatus(clientSimFromSim(sim), TRUE, 0.0f);
  }

  /* Log it */
  logAddEvent(log_LostMan, (*lgman)->playerNum, 0, 0, 0, 0, NULL);
  /* WinBolo.net it */
  winbolonetAddEvent(WINBOLO_NET_EVENT_LGM_LOST, TRUE, (*lgman)->playerNum, WINBOLO_NET_NO_PLAYER,
                     playersIsBot(&sim->plyrs, (*lgman)->playerNum), FALSE);
  if (owner != NEUTRAL) {
    winbolonetAddEvent(WINBOLO_NET_EVENT_LGM_KILL, TRUE, owner, (*lgman)->playerNum,
                       playersIsBot(&sim->plyrs, owner), playersIsBot(&sim->plyrs, (*lgman)->playerNum));
  }
  /* Report the loss. Every client's newswire line comes from the event this
   * raises, read against its quiet byte; the server's own message callback
   * drops newswire text, so there is no line written here. */
  if (sim->isServer) {
    if (sim->callbacks.lgmDied) {
      sim->callbacks.lgmDied(sim->callbacks.ctx, (*lgman)->playerNum, owner,
                             deathMX, deathMY);
    }
  }
}

void lgmDeathCheck(GameSim *sim, lgm *lgman, WORLD wx, WORLD wy, BYTE owner, BYTE attacker, BYTE cause, BYTE pill, tank *tnk) {
  lgmDeathCheckSquareHit(sim, lgman, wx, wy, owner, attacker, cause, pill, tnk,
                         FALSE);
}

/* lgmDeathCheck for a blast that damaged the pillbox on its square. squareHit
   is TRUE when that pillbox was live before the damage: the square is solid
   although the damage may have taken its armour to 0 (a tank's explosion,
   tkExplosionBigExplosion). */
void lgmDeathCheckSquareHit(GameSim *sim, lgm *lgman, WORLD wx, WORLD wy, BYTE owner, BYTE attacker, BYTE cause, BYTE pill, tank *tnk, bool squareHit) {
  if (*lgman == NULL) return;
  lgmDeathCheckAtPosition(sim, lgman, (*lgman)->x, (*lgman)->y, wx, wy, owner,
                          attacker, cause, pill, tnk, squareHit);
}

static bool lgmInTankCanBeKilled(GameSim *sim, lgm *lgman, tank *tnk);

/*********************************************************
*NAME:          lgmDeathCheckSeenOut
*AUTHOR:        John Morrison
*CREATION DATE: 13/10/26
*LAST MODIFIED: 13/10/26
*PURPOSE:
*  Like lgmDeathCheckAtPosition, for a man the attacker's
*  screen showed out of his tank at the supplied position.
*  The attacker's screen decides, so a man the explosion
*  caught there dies even if he has got back into his tank
*  since.
*
*  A man who is out now, or dead, goes through
*  lgmDeathCheckAtPosition unchanged. A man who is in his
*  tank now dies through lgmKillInTank, on the tank's
*  centre as it is now.
*
*  A man inside a tank that is itself dead is left alone. He
*  went down with the tank and it has no present place to
*  put the death at. The shell that has just killed the tank
*  is no exception: its blast does not kill him a second
*  time.
*
*  The man's place and the explosion's place must be from
*  the same moment: both as the attacker's screen had them.
*  A shell that hit a tank explodes at its own place on its
*  path, and that is the point handed in here (shells.c,
*  shellsBlastTestBuilder).
*
*ARGUMENTS:
*  sim       - Pointer to the game sim structure
*  lgman     - Pointer to the lgm pointer
*  lgmWorldX - Where the attacker's screen showed him, X
*  lgmWorldY - Where the attacker's screen showed him, Y
*  wx        - X World co ord of the explosion, as the
*              attacker's screen had it
*  wy        - Y World co ord of the explosion, likewise
*  owner     - Who is credited with the kill
*  attacker  - Who the can_die question names
*  cause     - The DMG_SRC_* the can_die question is handed
*  pill      - The pill index whose shell it was, or
*              DMG_NO_PILL
*  tnk       - Pointer to the tank
*  squareHit - As lgmDeathCheckAtPosition
*********************************************************/
void lgmDeathCheckSeenOut(GameSim *sim, lgm *lgman, WORLD lgmWorldX, WORLD lgmWorldY, WORLD wx, WORLD wy, BYTE owner, BYTE attacker, BYTE cause, BYTE pill, tank *tnk, bool squareHit) {
  lgmDeathCheckSeenOutReport(sim, lgman, lgmWorldX, lgmWorldY, wx, wy, owner,
                             attacker, cause, pill, tnk, squareHit, NULL);
}

void lgmDeathCheckSeenOutReport(GameSim *sim, lgm *lgman, WORLD lgmWorldX, WORLD lgmWorldY, WORLD wx, WORLD wy, BYTE owner, BYTE attacker, BYTE cause, BYTE pill, tank *tnk, bool squareHit, LgmBlastOutcome *out) {
  bool caught;
  if (*lgman == NULL) return;
  if ((*lgman)->isDead == TRUE || (*lgman)->inTank == FALSE) {
    lgmDeathCheckAtPositionReport(sim, lgman, lgmWorldX, lgmWorldY, wx, wy, owner,
                                  attacker, cause, pill, tnk, squareHit, out);
    return;
  }

  /* In his tank now. */
  if (lgmInTankCanBeKilled(sim, lgman, tnk) == FALSE) {
    return;
  }
  caught = lgmBlastCatches(sim, lgmWorldX, lgmWorldY, wx, wy, squareHit, out);
  if (out != NULL) {
    out->tested = TRUE;
    out->caught = caught;
  }
  if (caught == FALSE) {
    return;
  }
  /* The host has the last word, as it has in lgmDeathCheckAtPosition. Asked
     before he is touched, so a refusal leaves him in the tank. */
  if (gameSimCanDie(sim, DIE_KIND_BUILDER, (*lgman)->playerNum, attacker,
                    cause, pill) == FALSE) {
    if (out != NULL) {
      out->refused = TRUE;
    }
    return;
  }

  lgmKillInTank(sim, lgman, tnk, owner);
  if (out != NULL) {
    out->died = TRUE;
  }
}

/* Can a man who is inside his tank be killed there? Only on the server, and
   only while the tank is alive: a man inside a dead tank went down with it,
   and the tank has no present place to put the death at. A tank counts as
   dead from the hit that killed it (deathWait), before its armour reads so. */
static bool lgmInTankCanBeKilled(GameSim *sim, lgm *lgman, tank *tnk) {
  if (lgman == NULL || *lgman == NULL) {
    return FALSE;
  }
  if ((*lgman)->isDead == TRUE || (*lgman)->inTank == FALSE) {
    return FALSE;
  }
  if (sim->isServer == FALSE || tnk == NULL || *tnk == NULL ||
      tankIsDestroyed(tnk) || (*tnk)->deathWait > 0) {
    return FALSE;
  }
  return TRUE;
}

/*********************************************************
*NAME:          lgmKillInTank
*AUTHOR:        John Morrison
*CREATION DATE: 13/10/26
*LAST MODIFIED: 13/10/26
*PURPOSE:
*  Kills a man who is inside his tank. He is first put out
*  of it, standing on the tank's centre as it is now and on
*  his way back in, and then dies through lgmKill like any
*  other. So the dying sound and the square the loss is
*  recorded on are the tank's present square, he flies in
*  from a random start to where the tank is, and the tank
*  has no man until he has walked back. He carries nothing:
*  what he brought back went into the tank when he got in,
*  and stays there.
*
*  This is the one in-tank death path. A shell blast the
*  attacker's screen caught him in (lgmDeathCheckSeenOut)
*  and a scenario script that forces the kill both come
*  through here. The can_die question is the caller's to
*  ask, before the call.
*
*  Returns TRUE if he died. Returns FALSE, with nothing
*  changed, for a man who is not in his tank or is dead, on
*  a client, and for a tank that is itself dead or waiting
*  to come back.
*
*ARGUMENTS:
*  sim    - Pointer to the game sim structure
*  lgman  - Pointer to the lgm pointer
*  tnk    - Pointer to the tank
*  owner  - Who is credited with the kill, or NEUTRAL
*********************************************************/
bool lgmKillInTank(GameSim *sim, lgm *lgman, tank *tnk, BYTE owner) {
  if (lgmInTankCanBeKilled(sim, lgman, tnk) == FALSE) {
    return FALSE;
  }

  /* Out of the tank, on its centre, walking back in: the state of a man one
     step from home. State and action are what the rest of the engine reads a
     man who is out by. With the state left idle his position reads as square
     (0,0) (lgmGetMX), and with the action left idle an order given after he
     lands would start at once from the tank instead of waiting for him to
     walk back (lgmAddRequest). He was in the tank, so the job he was seen on
     is over and is no longer held anywhere; a tree harvest stands in for it,
     the one job that takes nothing from the tank. */
  tankGetWorld(tnk, &((*lgman)->x), &((*lgman)->y));
  (*lgman)->inTank = FALSE;
  (*lgman)->state = LGM_STATE_RETURN;
  (*lgman)->action = LGM_TREE_REQUEST;
  lgmKill(sim, lgman, tnk, owner);
  return TRUE;
}

/*********************************************************
*NAME:          lgmFlyFrom
*PURPOSE:
*  Puts a man who is parachuting in at a place, to fly on
*  from there: the whole world units the rest of the engine
*  reads, and the exact place lgmParchutingIn steps from,
*  with no part of a unit left over from wherever he was.
*  Where he is flying to is not changed.
*
*  For whatever starts a flight or moves one. Writing x and
*  y alone leaves the old part of a unit behind when the new
*  place has the same whole units as the old one, and the
*  next step then carries it along.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  x      - World X Co-ordinate
*  y      - World Y Co-ordinate
*********************************************************/
void lgmFlyFrom(lgm *lgman, WORLD x, WORLD y) {
  (*lgman)->x = x;
  (*lgman)->y = y;
  (*lgman)->flyX = x;
  (*lgman)->flyY = y;
}

/*********************************************************
*NAME:          lgmParchutingIn
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Man is parachuting back in. One tick of the flight: he
*  moves lgm_helicopter_speed world units straight at the
*  place he is flying to, whatever his heading, and lands
*  once he is within lgm_arrive_tolerance of it on both
*  axes. A step that would carry him past the place puts
*  him on it instead.
*
*ARGUMENTS:
*  sim    - Pointer to the game sim structure
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
void lgmParchutingIn(GameSim *sim, lgm *lgman) {
  bool isServer = sim->isServer;
  double speed = (double) sim->rules.lgm_helicopter_speed;
  double gapX;    /* From him to where he is heading */
  double gapY;
  double gap;

  /* His exact place. x and y hold it in whole world units, which is what the
     rest of the engine reads and what goes to the clients. flyX and flyY keep
     the part of a unit as well, so a step is not rounded on each axis: that
     rounding left him a handful of headings to fly on, and at the classic 3
     a speed anywhere from 2.83 to 3.61 depending on which one he had.

     A flight starts, and is moved, through lgmFlyFrom, which sets both.
     Anything else that puts him somewhere writes x and y only, and an exact
     place that no longer matches them is from before that, so the flight
     starts again from the whole units. */
  if ((WORLD) (*lgman)->flyX != (*lgman)->x || (WORLD) (*lgman)->flyY != (*lgman)->y) {
    (*lgman)->flyX = (*lgman)->x;
    (*lgman)->flyY = (*lgman)->y;
  }

  gapX = (double) (*lgman)->destX - (*lgman)->flyX;
  gapY = (double) (*lgman)->destY - (*lgman)->flyY;
  gap = sqrt(gapX * gapX + gapY * gapY);
  if (gap > speed) {
    (*lgman)->flyX += gapX * speed / gap;
    (*lgman)->flyY += gapY * speed / gap;
  } else {
    /* The last step reaches the place, so it stops there. A step that went
       on past it could clear the arrival window below altogether, and he
       would turn round and step over it again for as long as the rule was
       wider than the window. */
    (*lgman)->flyX = (*lgman)->destX;
    (*lgman)->flyY = (*lgman)->destY;
  }
  (*lgman)->x = (WORLD) (*lgman)->flyX;
  (*lgman)->y = (WORLD) (*lgman)->flyY;

  /* Check for achieved goal */
  /* The same tolerance the goal test above uses; this site spelled it out
     rather than reading the constant. */
  if (((*lgman)->x - (*lgman)->destX) >= -sim->rules.lgm_arrive_tolerance &&
      ((*lgman)->x - (*lgman)->destX) <= sim->rules.lgm_arrive_tolerance &&
      ((*lgman)->y - (*lgman)->destY) >= -sim->rules.lgm_arrive_tolerance &&
      ((*lgman)->y - (*lgman)->destY) <= sim->rules.lgm_arrive_tolerance) {
    /* Arrived at drop off spot. Begin trek back to tank */
    if (isServer == TRUE) {
      /* The square he actually reached, read here before anything moves him
         again. */
      if (sim->callbacks.lgmLanded) {
        sim->callbacks.lgmLanded(sim->callbacks.ctx, (*lgman)->playerNum,
                                 (BYTE)((*lgman)->x >> M_W_SHIFT_SIZE),
                                 (BYTE)((*lgman)->y >> M_W_SHIFT_SIZE));
      }
    }

    (*lgman)->isDead = FALSE;
    (*lgman)->state = LGM_STATE_RETURN;
    (*lgman)->frame = 0;
  }
}


/*********************************************************
*NAME:          lgmCheckRemove
*AUTHOR:        John Morrison
*CREATION DATE: 18/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  An building operation has happened. Check to see if 
*  it should remove from grass/building data structures.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  terrain - Terrain type of the sqaure
*  mx      - Map X position 
*  my      - Map Y position
*********************************************************/
void lgmCheckRemove(GameSim *sim, BYTE terrain, BYTE mx, BYTE my) {
  switch (terrain) {
  case HALFBUILDING:
    buildingRemovePos(&sim->blds, mx,my);
    break;
  case GRASS:
    grassRemovePos(&sim->grs, mx, my);
    break;
  case RUBBLE:
    rubbleRemovePos(&sim->rbl, mx, my);
    break;
  case SWAMP:
    swampRemovePos(&sim->swp, mx, my);
    break;
  default:
    /* Do nothing */
    break;
  }
}

/*********************************************************
*NAME:          lgmCheckTankBoat
*AUTHOR:        John Morrison
*CREATION DATE: 19/1/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  This is to check the builder is close to the tank. If 
*  he is then it is considered "blessed" and can freely
*  travel to it.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  tnk  - Pointer to the tank structure
*  dist - Distance to check
*********************************************************/
bool lgmCheckTankBoat(lgm *lgman, tank *tnk, WORLD dist) {
  WORLD newmx;      /* Used for gap calculations */
  WORLD newmy;
  bool returnValue; /* Value to Return */

  returnValue = FALSE;
  tankGetWorld(tnk, &newmx, &newmy);
  if (tankIsOnBoat(tnk) == TRUE) {
    if ((newmx - (*lgman)->x) < 0) {
      newmx = (*lgman)->x - newmx;
    } else {
      newmx = newmx - (*lgman)->x;
    }
    if ((newmy - (*lgman)->y) < 0) {
      newmy = (*lgman)->y - newmy;
    } else {
      newmy = newmy - (*lgman)->y;
    }
    if (newmx < dist && newmy < dist) {
      returnValue = TRUE;
    }
  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmPutWorld
*AUTHOR:        John Morrison
*CREATION DATE: 23/9/00
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns the lgm map X position
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  x      - World X Co-ordinate
*  y      - World Y Co-ordinate
*********************************************************/
void lgmPutWorld(lgm *lgmman, WORLD x, WORLD y, BYTE frame) {
  if ((*lgmman)->inTank == FALSE) {
    (*lgmman)->x = x;
    (*lgmman)->y = y;
    /* We don't set the frame from the server because its all handled locally */
  /*  (*lgmman)->frame = frame; */
/*    (*lgmman)->inTank = FALSE; */
    (*lgmman)->state = LGM_STATE_GOING;
  }
}

/*********************************************************
*NAME:          lgmGetMX
*AUTHOR:        John Morrison
*CREATION DATE: 27/2/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns the lgm map X position
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
BYTE lgmGetMX(lgm *lgman) {
  BYTE returnValue; /* Value to return */
  WORLD conv;       /* Used in the conversion */

  if ((*lgman)->state == LGM_STATE_IDLE) {
    returnValue = 0;
  } else {
    if ((*lgman)->frame == LGM_HELICOPTER_FRAME) {
      conv = (*lgman)->x - MAP_SQUARE_MIDDLE;
    } else {
      conv = (*lgman)->x - 1;
    }
    conv >>= TANK_SHIFT_MAPSIZE;
    returnValue = (BYTE) conv;
  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmGetMY
*AUTHOR:        John Morrison
*CREATION DATE: 27/2/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns the lgm map Y position
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
BYTE lgmGetMY(lgm *lgman) {
  BYTE returnValue; /* Value to return */
  WORLD conv;       /* Used in the conversion */

  if ((*lgman)->state == LGM_STATE_IDLE) {
    returnValue = 0;
  } else {
    if ((*lgman)->frame == LGM_HELICOPTER_FRAME) {
      conv = (*lgman)->y - MAP_SQUARE_MIDDLE;
    } else {
      conv = (*lgman)->y - 2;
    }
    conv >>= TANK_SHIFT_MAPSIZE;
    returnValue = (BYTE) conv;
  }

  return returnValue;
}

/*********************************************************
*NAME:          lgmGetPX
*AUTHOR:        John Morrison
*CREATION DATE: 27/2/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns the lgm pixel X position
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
BYTE lgmGetPX(lgm *lgman) {
  BYTE returnValue; /* Value to return */
  WORLD conv;       /* Used in the conversion */

  if ((*lgman)->state == LGM_STATE_IDLE) {
    returnValue = 0;
  } else {
    if ((*lgman)->frame == LGM_HELICOPTER_FRAME) {
      conv = (*lgman)->x - MAP_SQUARE_MIDDLE;
    } else {
      conv = (*lgman)->x - 1;
    }
    conv <<= TANK_SHIFT_MAPSIZE;
    conv >>= TANK_SHIFT_PIXELSIZE;
    returnValue = (BYTE) conv;

  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmGetPY
*AUTHOR:        John Morrison
*CREATION DATE: 27/2/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns the lgm pixel Y position
*
*ARGUMENTS:
*
*********************************************************/
BYTE lgmGetPY(lgm *lgman) {
  BYTE returnValue; /* Value to return */
  WORLD conv;       /* Used in the conversion */

  if ((*lgman)->state == LGM_STATE_IDLE) {
    returnValue = 0;
  } else {
    if ((*lgman)->frame == LGM_HELICOPTER_FRAME) {
      conv = (*lgman)->y - MAP_SQUARE_MIDDLE;
    } else {
      conv = (*lgman)->y - 2;
    }
    conv <<= TANK_SHIFT_MAPSIZE;
    conv >>= TANK_SHIFT_PIXELSIZE;
    returnValue = (BYTE) conv;
  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmGetFrame
*AUTHOR:        John Morrison
*CREATION DATE: 27/2/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns the lgm animation frame
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
BYTE lgmGetFrame(lgm *lgman) {
  return (*lgman)->frame;
}

bool lgmIsOut(lgm *lgman) {
  return !((*lgman)->inTank); 
}

bool lgmIsIdle(lgm *lgman) {
  return (*lgman)->action == LGM_IDLE;
}

/*********************************************************
*NAME:          lgmGetStatus
*AUTHOR:        John Morrison
*CREATION DATE: 14/11/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Gets the man status for drawing on the status bars
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  tnk    - Pointer to this LGM's tank.
*  isOut  - TRUE if man is out of tank
*  isDead - TRUE if man is dead
*  angle  - Angle man is travelling on
*********************************************************/
void lgmGetStatus(lgm *lgman, tank *tnk, bool *isOut, bool *isDead, TURNTYPE *angle) {
  WORLD wx; /* Tanks world co-ordinates */
  WORLD wy;

  *isOut = TRUE;
  *isDead = FALSE;
  if ((*lgman)->inTank == TRUE) {
    *isOut = FALSE;
  } else if ((*lgman)->isDead == TRUE) {
    *isDead = TRUE;
  } else if ((*lgman)->state == LGM_STATE_GOING) {
    tankGetWorld(tnk, &wx, &wy);
    *angle = utilCalcAngle((*lgman)->x, (*lgman)->y, wx, wy);
  } else {
    /* Returning to tank */
     tankGetWorld(tnk, &wx, &wy);
     *angle = utilCalcAngle((*lgman)->x, (*lgman)->y, wx, wy);
  }
}

/*********************************************************
*NAME:          lgmGetWX
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns lgm World X co-ord
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
WORLD lgmGetWX(lgm *lgman) {
  return (*lgman)->x;
}

/*********************************************************
*NAME:          lgmGetWY
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns lgm World Y co-ord
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
WORLD lgmGetWY(lgm *lgman) {
  return (*lgman)->y;
}

/*********************************************************
*NAME:          lgmGetDir
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns lgm direction
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  tnk - Pointer to the tank object
*********************************************************/
BYTE lgmGetDir(lgm *lgman, tank *tnk) {
  TURNTYPE angle;
  if ((*lgman)->state == LGM_STATE_GOING) {
    angle = utilCalcAngle((*lgman)->x, (*lgman)->y, (*lgman)->destX, (*lgman)->destY);
  } else {
    angle = utilCalcAngle((*lgman)->x, (*lgman)->y, tankGetMX(tnk), tankGetMY(tnk));
  }
  return utilGetDir(angle);
}

/*********************************************************
*NAME:          lgmGetBrainState
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns lgm's state required for brain.
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
BYTE lgmGetBrainState(lgm *lgman) {
  BYTE returnValue; /* Value to return */

  returnValue = LGM_BRAIN_MOVING;
  if ((*lgman)->isDead == TRUE) {
    returnValue = LGM_BRAIN_DEAD;
  } else if ((*lgman)->inTank == TRUE) {
    returnValue = LGM_BRAIN_INTANK;
  }
  return returnValue;
}

/*********************************************************
*NAME:          lgmGetBrainObstructed
*AUTHOR:        John Morrison
*CREATION DATE: 25/11/99
*LAST MODIFIED: 23/9/00
*PURPOSE:
*  Returns lgm's obstructed state required for brain
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*********************************************************/
BYTE lgmGetBrainObstructed(lgm *lgman) {
  return (*lgman)->obstructed;
}

/*********************************************************
*NAME:          lgmSetBrainObstructed
*AUTHOR:        John Morrison
*CREATION DATE: 16/4/01
*LAST MODIFIED: 16/4/01
*PURPOSE:
*  Stores lgm's obstructed state required for brain
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  obstructed - The obstructed state to set
*********************************************************/
void lgmSetBrainObstructed(lgm *lgman, BYTE obstructed) {
  (*lgman)->obstructed = obstructed;
}

/*********************************************************
*NAME:          lgmNetBackInTank
*AUTHOR:        John Morrison
*CREATION DATE: 2/12/00
*LAST MODIFIED: 2/12/00
*PURPOSE:
*  Network message. LGM Back in tank
*
*ARGUMENTS:
*  lgman    - Pointer to the lgm sturcture
*  mp       - Pointer to the map structure
*  pb       - Pointer to the pillbox structure
*  bs       - Pointer to the base structure
*  tnk      - Pointer to the tank structure
*  numTrees - Amount of trees lgm is carrying
*  numMines - Amount of mines the lgm is carrying
*  pillNum  - Pillbox being carries
*********************************************************/
void lgmNetBackInTank(GameSim *sim, lgm *lgman, tank *tnk, BYTE numTrees, BYTE numMines, BYTE pillNum) {
  bool isServer = sim->isServer;
  (*lgman)->isDead = FALSE;
  (*lgman)->state = LGM_STATE_IDLE;
  (*lgman)->inTank = TRUE;
  (*lgman)->action = LGM_IDLE;
  (*lgman)->blessX = 0;
  (*lgman)->blessY = 0;
  (*lgman)->onTop = 0;
  (*lgman)->numPills = pillNum;
  (*lgman)->numTrees = numTrees;
  (*lgman)->numMines = numMines;
  lgmBackInTank(sim, lgman, tnk, TRUE);

  if (isServer == FALSE) {
    frontEndManClear(clientSimFromSim(sim));
  }
}

/*********************************************************
*NAME:          lgmNetManWorking
*AUTHOR:        John Morrison
*CREATION DATE: 01/02/03
*LAST MODIFIED: 01/02/03
*PURPOSE:
*  Network message. LGM out doing work 
*
*ARGUMENTS:
*  lgman    - Pointer to the lgm sturcture
*  tnk      - Pointer to the tank structure
*  mapX     - Bless X map position 
*  mapY     - Bless Y map position 
*  numTrees - Amount of trees lgm is carrying
*  numMines - Amount of mines the lgm is carrying
*  pillNum  - Pillbox being carries
*********************************************************/
void lgmNetManWorking(GameSim *sim, lgm *lgman, tank *tnk, BYTE mapX, BYTE mapY, BYTE numTrees, BYTE numMines, BYTE pillNum) {
  (*lgman)->isDead = FALSE;
  (*lgman)->state = LGM_STATE_GOING;
  (*lgman)->inTank = FALSE;
  (*lgman)->blessX = mapX;
  (*lgman)->blessY = mapY;
  (*lgman)->numPills = pillNum;
  (*lgman)->numTrees = numTrees;
  (*lgman)->numMines = numMines;
  /* Update the statuses */
  if (numTrees > 0) {
    tankGetLgmTrees(sim, tnk, numTrees, TRUE);
  }
  if (numMines > 0) {
    tankGetLgmMines(sim, tnk, numMines, TRUE);
  }
  if (pillNum != LGM_NO_PILL) {
    tankGetCarriedPillNum(tnk, pillNum);
  }
  tankGetWorld(tnk, &(*lgman)->x, &(*lgman)->y);   
}

/*********************************************************
*NAME:          lgmSetPlayerNum
*AUTHOR:        John Morrison
*CREATION DATE: 3/12/00
*LAST MODIFIED: 3/12/00
*PURPOSE:
*  Sets the player number
*
*ARGUMENTS:
*  lgman     - Pointer to the lgm sturcture
*  playerNum - Player number to set to
*********************************************************/
void lgmSetPlayerNum(lgm *lgman, BYTE playerNum) {
  if ((*lgman) != NULL) {
    (*lgman)->playerNum = playerNum;
  }
}

/*********************************************************
*NAME:          lgmSetIsDead
*AUTHOR:        John Morrison
*CREATION DATE: 28/12/00
*LAST MODIFIED: 28/12/00
*PURPOSE:
*  Sets if the lgm is dead of not
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  isDead - Flag whether the LGM is dead or not
*********************************************************/
void lgmSetIsDead(GameSim *sim, lgm *lgman, bool isDead) {
  bool isServer = sim->isServer;
  (*lgman)->isDead = isDead;
  (*lgman)->nextAction = LGM_IDLE;
  if (isDead == TRUE) {
    (*lgman)->x = 0;
    (*lgman)->y = 0;
    if (isServer == FALSE) {
      frontEndManStatus(clientSimFromSim(sim), TRUE, 0.0f);
    }
  } else {
    if (isServer == FALSE) {
      frontEndManClear(clientSimFromSim(sim));
    }
  }
}

/*********************************************************
*NAME:          lgmConnectionLost
*AUTHOR:        John Morrison
*CREATION DATE: 24/02/03
*LAST MODIFIED: 24/02/03
*PURPOSE:
* Called if our connection is lost from the server 
*
*ARGUMENTS:
*  lgman  - Pointer to the lgm sturcture
*  tnk    - Pointer to our tank structure
*********************************************************/
void lgmConnectionLost(GameSim *sim, lgm *lgman, tank *tnk, starts *sts) {
  BYTE lgmX;  /* Used to get start position */
  BYTE lgmY;
  TURNTYPE dummy;
  if ((*lgman)->isDead == TRUE) {
    tankGetWorld(tnk, &((*lgman)->destX), &((*lgman)->destY));
    if ((*lgman)->x == 0 || (*lgman)->y == 0) {
      startsGetRandStart(sim, sts, &lgmX, &lgmY, &dummy);
      lgmFlyFrom(lgman, (WORLD) ((lgmX << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE),
                 (WORLD) ((lgmY << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE));
    }
  } else if ((*lgman)->state != LGM_STATE_IDLE) {
    (*lgman)->state = LGM_STATE_RETURN;
  }

}

