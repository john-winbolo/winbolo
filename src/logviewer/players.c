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
*Name:          Players
*Filename:      players.c
*Author:        John Morrison
*Creation Date: 18/02/99
*Last Modified: 05/05/01
*Purpose:
*  Looks after players. Alliences between etc.
*********************************************************/

#include <string.h>
#include "lv_global.h"
#include "lv_allience.h"
#include "lv_labels.h"
#include "screentank.h"
#include "screenlgm.h"
#include "backend.h"
#include "lv_tilenum.h"
#include "lv_util.h"
#include "lv_players.h"
#include "lv_bolo_map.h"
#include "lv_messages.h"
#include "lv_lag.h"
#include "lv_hitbox.h"      /* lvHitboxLgmFitRange */
#include "../gui/lang.h"


static players plrs;
static BYTE myPlayerNum = 0; /* Your own player number */

static char testP[256];

/* The perspective: whether the viewer is showing the game as the "self"
 * player saw it (the HUD panel's game icons, the map's friendly and hostile
 * sprites) and not every team at once. The player is myPlayerNum, the same
 * "self" Select Team mode sets; this only says whether it is shown. The name
 * is the one the player had when chosen, so a slot that a different player
 * later sits in is not taken for the one that was picked. */
static bool perspectiveOn = FALSE;
static char perspectiveName[PLAYER_NAME_LEN];

/* The selected tank: the one the Tank panel shows and the map marks. It is
 * a slot of its own, apart from "self": a click on a tank on the map selects
 * it and changes nothing about whose view the map shows. -1 is no tank. A
 * selected slot with no player in it (the playhead is where the player had
 * not joined yet) stays selected and shows as no tank until the player is
 * there again. */
static int selectedTank = -1;

/* The lag view's frame: when set, the map draws every tank but lagLiveSlot's
 * at the place this frame holds, which is where the chosen player's screen
 * showed them. NULL draws the present. */
static const LvLagFrame *lagFrame = NULL;
static int lagLiveSlot = -1;
/* The lag view's builders have two frames.
 *
 * lagLgmShowFrame is the frame the map draws every builder from, the chosen
 * player's own one too. A client does not draw a builder between two
 * snapshots: it puts its own builder where each snapshot says when the
 * snapshot gets there (src/bolo/client_snapshot.c), and the others' builders
 * where the newest snapshot it has says (interpGetLgm,
 * src/bolo/interpolation.c). The pillboxes change in the same snapshot. So a
 * builder is on that player's screen at the same time as the pillboxes: the
 * frame one round trip back (lv_lagRttBackMs), the pillboxes' and the map's
 * frame. NULL draws the builders at the present, as the pillboxes are when
 * that frame is not held.
 *
 * lagLgmTestFrame is the frame of the builders the server tests: it rewinds
 * builders by shellLgmRewind of the shooter's rewind, one entry less far
 * than tanks. The hit box (lv_playersMakeScreenLgmTested,
 * lv_playersLgmPlace) is what the server tested, so it is drawn from this
 * frame and not from the drawn builders. NULL is the present.
 *
 * lv_playersSetLagFrame sets both to its frame; lv_playersSetLagLgmFrames
 * sets them apart. */
static const LvLagFrame *lagLgmShowFrame = NULL;
static const LvLagFrame *lagLgmTestFrame = NULL;

void lv_playersSetLagFrame(const LvLagFrame *frame, int liveSlot) {
  lagFrame = frame;
  lagLgmShowFrame = frame;
  lagLgmTestFrame = frame;
  lagLiveSlot = liveSlot;
}

void lv_playersSetLagLgmFrames(const LvLagFrame *shown, const LvLagFrame *tested) {
  lagLgmShowFrame = shown;
  lagLgmTestFrame = tested;
}

/* Note where each tank and each builder is drawn now, into one frame of the
 * lag view's history. The tests are the ones lv_playersMakeScreenTanks and
 * lv_playersMakeScreenLgm make, so a frame holds what the map drew. */
void lv_playersLagCapture(LvLagFrame *frame) {
  BYTE count;
  for (count = 0; count < MAX_TANKS && count < LV_LAG_SLOTS; count++) {
    LvLagTank *t = &frame->tank[count];
    LvLagLgm *l = &frame->lgm[count];
    t->on = (plrs.item[count].inUse == TRUE &&
             (plrs.item[count].mapX != 0 || plrs.item[count].mapY != 0 ||
              plrs.item[count].pixelX != 0 || plrs.item[count].pixelY != 0));
    t->mx = plrs.item[count].mapX;
    t->my = plrs.item[count].mapY;
    t->px = plrs.item[count].pixelX;
    t->py = plrs.item[count].pixelY;
    t->frame = plrs.item[count].frame;
    t->onBoat = (plrs.item[count].onBoat == TRUE);
    l->out = (plrs.item[count].inUse == TRUE && plrs.item[count].lgmIsOut == TRUE &&
              (plrs.item[count].lgmMapX != 0 || plrs.item[count].lgmMapY != 0));
    l->mx = plrs.item[count].lgmMapX;
    l->my = plrs.item[count].lgmMapY;
    l->px = plrs.item[count].lgmPixelX;
    l->py = plrs.item[count].lgmPixelY;
    l->frame = plrs.item[count].lgmFrame;
  }
}

/* Where the map draws slot's tank: the lag view's frame for every slot but
 * the live one while the view is on, else the present. Returns FALSE when no
 * tank is drawn for the slot. */
static bool playersDrawnTank(BYTE slot, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame, bool *onBoat) {
  if (plrs.item[slot].inUse == FALSE) {
    return FALSE;
  }
  if (lagFrame != NULL && (int) slot != lagLiveSlot && slot < LV_LAG_SLOTS) {
    const LvLagTank *t = &lagFrame->tank[slot];
    if (!t->on) {
      return FALSE;
    }
    *mx = t->mx;
    *my = t->my;
    *px = t->px;
    *py = t->py;
    *frame = t->frame;
    *onBoat = t->onBoat ? TRUE : FALSE;
    return TRUE;
  }
  /* Never a tank at the (0,0) map/pixel origin; see lv_playersMakeScreenTanks. */
  if (plrs.item[slot].mapX == 0 && plrs.item[slot].mapY == 0 &&
      plrs.item[slot].pixelX == 0 && plrs.item[slot].pixelY == 0) {
    return FALSE;
  }
  *mx = plrs.item[slot].mapX;
  *my = plrs.item[slot].mapY;
  *px = plrs.item[slot].pixelX;
  *py = plrs.item[slot].pixelY;
  *frame = plrs.item[slot].frame;
  *onBoat = plrs.item[slot].onBoat;
  return TRUE;
}

bool lv_playersGetDrawnTankDetails(BYTE slot, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame, bool *onBoat) {
  if (slot >= MAX_TANKS) {
    return FALSE;
  }
  if (lagFrame == NULL) {
    /* No lag view: the label takes the place it always took. */
    lv_playersGetTankDetails(slot, mx, my, px, py, frame, onBoat);
    return TRUE;
  }
  return playersDrawnTank(slot, mx, my, px, py, frame, onBoat);
}

void lv_playersSetSelected(int slot) {
  selectedTank = (slot >= 0 && slot < MAX_TANKS) ? slot : -1;
}

int lv_playersGetSelected(void) {
  return selectedTank;
}

void lv_playersSetSelf(BYTE pn) {
  myPlayerNum = pn;
}

/* Show the game as playerNum saw it. A slot with no player in it changes
 * nothing. */
void lv_playersSetPerspective(BYTE playerNum) {
  if (playerNum >= MAX_TANKS || plrs.item[playerNum].inUse == FALSE) {
    return;
  }
  myPlayerNum = playerNum;
  selectedTank = playerNum; /* the player whose view it is, is the one selected */
  perspectiveOn = TRUE;
  snprintf(perspectiveName, sizeof(perspectiveName), "%s", plrs.item[playerNum].playerName);
}

/* Back to every team at once. "Self" stays where it is. */
void lv_playersClearPerspective(void) {
  perspectiveOn = FALSE;
  perspectiveName[0] = '\0';
}

bool lv_playersHasPerspective(void) {
  return perspectiveOn;
}

/* "Self" was moved by something other than lv_playersSetPerspective (a Select
 * Team click on the map). A perspective that is on goes with it. */
void lv_playersPerspectiveFollowSelf(void) {
  if (perspectiveOn == TRUE) {
    if (myPlayerNum < MAX_TANKS && plrs.item[myPlayerNum].inUse == TRUE) {
      snprintf(perspectiveName, sizeof(perspectiveName), "%s", plrs.item[myPlayerNum].playerName);
    } else {
      lv_playersClearPerspective();
    }
  }
}

/* Drop the perspective when its player is no longer the one in the slot: the
 * player left, the playhead is where the player had not joined yet, or the
 * slot now holds somebody of another name. Returns TRUE when it was dropped.
 * Called between decoder steps, not from inside them: a seek empties and
 * refills slots on its way and that must not count. */
bool lv_playersCheckPerspective(void) {
  if (perspectiveOn == FALSE) {
    return FALSE;
  }
  if (myPlayerNum < MAX_TANKS && plrs.item[myPlayerNum].inUse == TRUE &&
      strcmp(plrs.item[myPlayerNum].playerName, perspectiveName) == 0) {
    return FALSE;
  }
  lv_playersClearPerspective();
  return TRUE;
}

/*********************************************************
I*NAME:          lv_playersCreate
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 26/11/99
*PURPOSE:
* Sets up the players structure.
*
*ARGUMENTS:
*
*********************************************************/
static void lgmFitClear(void);

void lv_playersCreate() {
  BYTE count; /* Looping variable */

  myPlayerNum = NEUTRAL; /* Not set yet */
  lgmFitClear();         /* a new log has new builders */
  selectedTank = -1;
  lv_playersClearPerspective(); /* a new log has new players */
  for (count = 0;count<MAX_TANKS;count++) {
    plrs.item[count].inUse = FALSE;
    plrs.item[count].needUpdate = FALSE;
    plrs.item[count].allie = lv_allienceCreate();
    plrs.item[count].isChecked = FALSE;
    plrs.item[count].team = NO_TEAM_SET;
    plrs.item[count].accountFlags = 0;
    plrs.item[count].lgmIsOut = FALSE;
    plrs.item[count].lgmIsDead = FALSE;
    plrs.item[count].lgmLastMapX = 0;
    plrs.item[count].lgmLastMapY = 0;
  }
  testP[0] = '\0';
}

/*********************************************************
*NAME:          lv_playersDestroy
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Destroys the playesr structure
*
*ARGUMENTS:
*
*********************************************************/
void lv_playersDestroy() {
  BYTE count; /* Looping variable */

  for (count = 0;count<MAX_TANKS;count++) {
    plrs.item[count].inUse = FALSE;
    lv_allienceDestroy(&(plrs.item[count].allie));
  }
}

/*********************************************************
*NAME:          lv_playersGetSelf
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Returns your own player number
*
*ARGUMENTS:
*
*********************************************************/
BYTE lv_playersGetSelf() {
  return myPlayerNum;
}
  

/*********************************************************
*NAME:          lv_playersSetPlayerName
*AUTHOR:        John Morrison
*CREATION DATE: 18/02/99
*LAST MODIFIED: 05/05/01
*PURPOSE:
* Sets/changes a player name. Returns whether the operation
* succeed or not. (Fails if name is already in use) If it
* sccueeds then it makes the appropriate anouncement
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  playerName - The player name to set
*********************************************************/
bool lv_playersSetPlayerName(BYTE playerNum, char *playerName) {
  bool returnValue;           /* Value to return */
  char label[FILENAME_MAX];   /* Used to hold the string made by label */

  label[0] = '\0';
  returnValue = FALSE;
  /* The slot comes off the recording; one past the array names nobody. */
  if (playerNum >= MAX_TANKS) {
    return returnValue;
  }
  plrs.item[playerNum].inUse = TRUE;
  /* Reuse MESSAGE_CHANGENAME (bolo wording: "{other}" has handed
   * control over to "{player}"). The legacy logviewer wording
   * (" has changed name to ") is normalized to the bolo phrasing. */
  {
    MessageArgs args = {0};
    lv_labelMakeMessage(label, plrs.item[playerNum].playerName, plrs.item[playerNum].location);
    snprintf(args.otherName, sizeof(args.otherName), "%.*s", (int)sizeof(args.otherName) - 1, label);
    snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, playerName);
    lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_CHANGENAME, &args);
  }

  /* Update the name */
  strncpy(plrs.item[playerNum].playerName, playerName, PLAYER_NAME_LEN - 1);
  plrs.item[playerNum].playerName[PLAYER_NAME_LEN - 1] = '\0';
  return returnValue;
}

/*********************************************************
*NAME:          lv_playersSetPlayerNameQuiet
*AUTHOR:        John Morrison
*CREATION DATE: 27/06/26
*LAST MODIFIED: 27/06/26
*PURPOSE:
* Marks a slot in use and sets its name WITHOUT emitting a
* MESSAGE_CHANGENAME newswire line. Used by the spectator
* roster injection, which re-applies the lobby roster on
* every keyframe and so must not spam the event feed.
* Touches only inUse + playerName; never any tank position
* or score, so a slot holding a real positioned tank keeps
* its forward state (only the name is re-set to itself).
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  name       - The player name to set
*********************************************************/
void lv_playersSetPlayerNameQuiet(BYTE playerNum, const char *name) {
  if (playerNum >= MAX_TANKS) {
    return;
  }
  plrs.item[playerNum].inUse = TRUE;
  strncpy(plrs.item[playerNum].playerName, name, PLAYER_NAME_LEN - 1);
  plrs.item[playerNum].playerName[PLAYER_NAME_LEN - 1] = '\0';
}

/*********************************************************
*NAME:          lv_playersSetPlayer
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 26/11/99
*PURPOSE:
* Sets a player up.
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  playerName - The player name to set
*  location   - Location string of the player.
*  mx         - Map X location
*  my         - Map Y location
*  px         - Pixel X location
*  py         - Pixel Y location
*  frame      - Tank animation frame.
*  onBoat     - is the player on a boat?
*  numAllies  - Number of Allies the player has
*  allies     - BYTE buffer containing each allie
*  announce   - Do we want to announce this fact?
*  override   - Override if the game is fastfowarding
*********************************************************/
void lv_playersSetPlayer(BYTE playerNum, char *playerName, char *location, BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame, bool onBoat, BYTE numAllies, BYTE *allies, bool announce, bool override, BYTE accountFlags) {
  BYTE count; /* Looping variable */

  /* The slot comes off the recording; one past the array names nobody. */
  if (playerNum >= MAX_TANKS) {
    return;
  }
  if (plrs.item[playerNum].inUse == FALSE || override == TRUE) {

    if (override == FALSE || plrs.item[playerNum].inUse == FALSE) {
      /* onlysetup team if not overridding for rewind */
      plrs.item[playerNum].team = lv_playersGetUnusedTeam(playerNum);
      lv_allienceDestroy(&(plrs.item[playerNum].allie));
    }
    plrs.item[playerNum].inUse = TRUE;
    strncpy(plrs.item[playerNum].playerName, playerName, PLAYER_NAME_LEN - 1);
    plrs.item[playerNum].playerName[PLAYER_NAME_LEN - 1] = '\0';
    strncpy(plrs.item[playerNum].location, location, sizeof(plrs.item[playerNum].location) - 1);
    plrs.item[playerNum].location[sizeof(plrs.item[playerNum].location) - 1] = '\0';
    plrs.item[playerNum].mapX = mx;
    plrs.item[playerNum].mapY = my;
    plrs.item[playerNum].pixelX = px;
    plrs.item[playerNum].pixelY = py;
    if (frame > 15) {
      frame -= 16;
    }
    plrs.item[playerNum].frame = frame;
    plrs.item[playerNum].onBoat = onBoat;
    plrs.item[playerNum].accountFlags = accountFlags;
    plrs.item[playerNum].lgmIsOut = FALSE;
    plrs.item[playerNum].lgmIsDead = FALSE;
    plrs.item[playerNum].lgmLastMapX = 0;
    plrs.item[playerNum].lgmLastMapY = 0;

    plrs.item[playerNum].allie = lv_allienceCreate();
    count = 0;
    while (count < numAllies) {
      lv_allienceAdd(&(plrs.item[playerNum].allie), allies[count]);
      count++;
    }
  }

  if (announce == TRUE) {
    /* Compose "name <loc>" or "name@loc" (depending on whether the
     * location is a bracketed country code) and pass it as a single
     * pre-formatted string1 — translators decide where the rest of
     * the sentence goes around it. */
    MessageArgs args = {0};
    if (plrs.item[playerNum].location[0] == '[') {
      snprintf(args.string1, sizeof(args.string1), "%.31s %.31s",
               plrs.item[playerNum].playerName, plrs.item[playerNum].location);
    } else {
      snprintf(args.string1, sizeof(args.string1), "%.31s@%.31s",
               plrs.item[playerNum].playerName, plrs.item[playerNum].location);
    }
    lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, STR_LV_HAS_JOINED, &args);
  }

//  frontEndSetPlayer((playerNumbers) playerNum, str);
//  frontEndStatusTank((BYTE) (playerNum+1), lv_playersScreenAllience(playerNum));
}

/*********************************************************
*NAME:          playersUpdate
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 28/2/99
*PURPOSE:
* Updates a player with specific location data.
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  mx         - Map X location
*  my         - Map Y location
*  px         - Pixel X location
*  py         - Pixel Y location
*  frame      - Tank animation frame.
*  onBoat     - is the player on a boat?
*  lgmMX      - Lgm Map X Position
*  lgmMY      - Lgm Map Y Position
*  lgmPX      - Lgm Map X Position
*  lgmPY      - Lgm Map Y Position
*  lgmFrame   - Lgm Frame number
*********************************************************/
void lv_playersUpdateTank(BYTE playerNum, BYTE mx, BYTE my, BYTE px, BYTE py, BYTE frame, bool onBoat) {
 if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    plrs.item[playerNum].mapX = mx;
    plrs.item[playerNum].mapY = my;
    plrs.item[playerNum].pixelX = px;
    plrs.item[playerNum].pixelY = py;
    plrs.item[playerNum].frame = frame;
    plrs.item[playerNum].onBoat = onBoat;
  }
}


void lv_playersUpdateLgm(BYTE playerNum, BYTE lgmMX, BYTE lgmMY, BYTE lgmPX, BYTE lgmPY, BYTE lgmFrame) {
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    plrs.item[playerNum].lgmMapX = lgmMX;
    plrs.item[playerNum].lgmMapY = lgmMY;
    plrs.item[playerNum].lgmPixelX = lgmPX;
    plrs.item[playerNum].lgmPixelY = lgmPY;
    plrs.item[playerNum].lgmFrame = lgmFrame;
    plrs.item[playerNum].lgmIsOut = TRUE;
    /* Server keeps emitting log_LgmLocation through the helicopter
     * respawn animation; the helicopter frame is the durable "dead"
     * signal. log_LostMan only fires once at the moment of death. */
    plrs.item[playerNum].lgmIsDead = (lgmFrame == LGM_HELICOPTER_FRAME) ? TRUE : FALSE;
    /* The helicopter is not where he can die: it keeps the square he was
       last on, on foot. */
    if (lgmFrame != LGM_HELICOPTER_FRAME && (lgmMX != 0 || lgmMY != 0)) {
      plrs.item[playerNum].lgmLastMapX = lgmMX;
      plrs.item[playerNum].lgmLastMapY = lgmMY;
    }
  }
}

/* Each builder's last recorded places, for the hit box's closer guess at his
 * place (lv_playersLgmPlace). Newest first. A run is started again when the
 * playhead goes back (a seek), when an entry is more than
 * LGM_FIT_GAP_MS after the last one he was named in (he was in his tank, or
 * a seek on), and when he is on his parachute. */
#define LGM_FIT_GAP_MS 100u
typedef struct {
  int      count;
  uint32_t ms[LV_HITBOX_LGM_FIT_MAX];
  int      ax[LV_HITBOX_LGM_FIT_MAX];   /* mx * 16 + px */
  int      ay[LV_HITBOX_LGM_FIT_MAX];
  /* The last guess made: cx, cy for the entry cacheAt, whose time was
     cacheMs. The map is drawn again and again between entries, and the lag
     view draws an older entry each time, so the guess is kept until a note
     changes the entries. */
  bool     cached;
  int      cacheAt;
  uint32_t cacheMs;
  double   cx, cy;
} LgmFitTrack;
static LgmFitTrack lgmFit[MAX_TANKS];

static void lgmFitClear(void) {
  memset(lgmFit, 0, sizeof(lgmFit));
}

void lv_playersLgmNoteTime(BYTE playerNum, uint32_t ms) {
  LgmFitTrack *t;
  int ax, ay;

  if (playerNum >= MAX_TANKS || plrs.item[playerNum].inUse == FALSE) {
    return;
  }
  t = &lgmFit[playerNum];
  t->cached = FALSE;
  if (plrs.item[playerNum].lgmIsOut == FALSE || plrs.item[playerNum].lgmIsDead == TRUE ||
      (plrs.item[playerNum].lgmMapX == 0 && plrs.item[playerNum].lgmMapY == 0)) {
    t->count = 0;
    return;
  }
  ax = plrs.item[playerNum].lgmMapX * 16 + plrs.item[playerNum].lgmPixelX;
  ay = plrs.item[playerNum].lgmMapY * 16 + plrs.item[playerNum].lgmPixelY;
  if (t->count > 0) {
    if (ms == t->ms[0]) {
      /* The same entry again: it takes the new place. */
      t->ax[0] = ax;
      t->ay[0] = ay;
      return;
    }
    if (ms < t->ms[0] || ms - t->ms[0] > LGM_FIT_GAP_MS) {
      t->count = 0;
    }
  }
  if (t->count > 0) {
    int keep = t->count < LV_HITBOX_LGM_FIT_MAX ? t->count : LV_HITBOX_LGM_FIT_MAX - 1;
    memmove(&t->ms[1], &t->ms[0], (size_t)keep * sizeof(t->ms[0]));
    memmove(&t->ax[1], &t->ax[0], (size_t)keep * sizeof(t->ax[0]));
    memmove(&t->ay[1], &t->ay[0], (size_t)keep * sizeof(t->ay[0]));
    t->count = keep + 1;
  } else {
    t->count = 1;
  }
  t->ms[0] = ms;
  t->ax[0] = ax;
  t->ay[0] = ay;
}

bool lv_playersLgmPlace(BYTE playerNum, BYTE mx, BYTE my, BYTE px, BYTE py,
                        double *wx, double *wy) {
  LgmFitTrack *t;
  int ax = mx * 16 + px;
  int ay = my * 16 + py;
  int at, n, i;
  int back[LV_HITBOX_LGM_FIT_MAX], pix[LV_HITBOX_LGM_FIT_MAX];
  double lo, hi;

  if (playerNum >= MAX_TANKS) {
    return FALSE;
  }
  t = &lgmFit[playerNum];
  /* The entry the hit box is of: the present (the newest note), or for the
     lag view the newest note at or before the time of the frame of the
     builders the server tested (lagLgmTestFrame, one entry newer than the
     tanks'). Not the drawn builders' frame (lagLgmShowFrame): the hit box
     shows what the server tested. The time picks
     it, not the pixel, so a builder in one pixel for two entries, or back
     in a pixel he walked through before, is fitted at the right entry. */
  at = lvHitboxLgmPickEntry(t->ms, t->ax, t->ay, t->count,
                            lagLgmTestFrame != NULL ? lagLgmTestFrame->ms : UINT32_MAX, ax, ay);
  if (at < 0) {
    return FALSE;
  }
  if (t->cached && t->cacheAt == at && t->cacheMs == t->ms[at]) {
    *wx = t->cx;
    *wy = t->cy;
    return TRUE;
  }
  n = t->count - at;
  for (i = 0; i < n; i++) {
    back[i] = (int)((t->ms[at] - t->ms[at + i]) / 20u);
    pix[i] = t->ax[at + i];
  }
  lvHitboxLgmFitRange(back, pix, n, &lo, &hi);
  *wx = (lo + hi) * 0.5 + LV_HITBOX_LGM_OFFSET_X;
  for (i = 0; i < n; i++) {
    pix[i] = t->ay[at + i];
  }
  lvHitboxLgmFitRange(back, pix, n, &lo, &hi);
  *wy = (lo + hi) * 0.5 + LV_HITBOX_LGM_OFFSET_Y;
  t->cached = TRUE;
  t->cacheAt = at;
  t->cacheMs = t->ms[at];
  t->cx = *wx;
  t->cy = *wy;
  return TRUE;
}

void lv_playersLgmZero() {
  BYTE count;
  for (count=0;count<MAX_TANKS;count++) {
    if (plrs.item[count].inUse == TRUE) {
 //     plrs.item[count].mapX = 0;
 //     plrs.item[count].mapY = 0;
      plrs.item[count].lgmMapX = 0;
      plrs.item[count].lgmMapY = 0;
      /* A builder the tick before did not name was in his tank: his last
         place is from an older trip and is no place for a death now. */
      if (plrs.item[count].lgmIsOut == FALSE) {
        plrs.item[count].lgmLastMapX = 0;
        plrs.item[count].lgmLastMapY = 0;
      }
      plrs.item[count].lgmIsOut = FALSE;
    }
  }
}

void lv_playersSetLgmDead(BYTE playerNum) {
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    plrs.item[playerNum].lgmIsDead = TRUE;
  }
}

void lv_playersGetLgmLastPlace(BYTE playerNum, BYTE *mx, BYTE *my) {
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    *mx = plrs.item[playerNum].lgmLastMapX;
    *my = plrs.item[playerNum].lgmLastMapY;
  } else {
    *mx = 0;
    *my = 0;
  }
}

void lv_playersGetLgmStatus(BYTE playerNum, bool *isOut, bool *isDead) {
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    if (isOut)  *isOut  = plrs.item[playerNum].lgmIsOut;
    if (isDead) *isDead = plrs.item[playerNum].lgmIsDead;
  } else {
    if (isOut)  *isOut  = FALSE;
    if (isDead) *isDead = FALSE;
  }
}

/*********************************************************
*NAME:          lv_playersGetPlayerName
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Gets a player name.
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  dest       - Destination string
*  destSize   - Size of dest in bytes, including the NUL. Longer names
*               are truncated rather than overrunning the caller.
*********************************************************/
void lv_playersGetPlayerName(BYTE playerNum, char *dest, size_t destSize) {
  if (destSize == 0) {
    return;
  }
  /* The slot comes off the recording in most callers, so a number past the
     array reads as an empty seat rather than as whatever lies beyond it. */
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    snprintf(dest, destSize, "%s", plrs.item[playerNum].playerName);
  } else {
    snprintf(dest, destSize, "%s", NO_TANK);
  }
}

/*********************************************************
*NAME:          lv_playersMakeMessageName
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Makes the message name for a specific player
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  dest       - Destination string
*********************************************************/
void lv_playersMakeMessageName(BYTE playerNum, char *dest) {
  char label[FILENAME_MAX];   /* Used to hold the string made by label */

  label[0] = '\0';
  /* A slot past the array reads as an empty seat, as lv_playersGetPlayerName
     answers it. */
  if (playerNum >= MAX_TANKS) {
    snprintf(dest, FILENAME_MAX, "%s", NO_TANK);
    return;
  }
  lv_labelMakeMessage(label, plrs.item[playerNum].playerName, plrs.item[playerNum].location);
  snprintf(dest, FILENAME_MAX, "%s", label);
}

/*********************************************************
*NAME:          lv_playersMakeScreenName
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Makes the message name for a specific player
*
*ARGUMENTS:
*  playerNum  - The player number to set
*  dest       - Destination string
*********************************************************/
void lv_playersMakeScreenName(BYTE playerNum, char *dest) {
  char label[FILENAME_MAX];   /* Used to hold the string made by label */

  label[0] = '\0';
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    lv_labelMakeTankLabel(label, plrs.item[playerNum].playerName, plrs.item[playerNum].location, FALSE);
    /* Tag bot tanks so a replay viewer can tell a brain-driven slot
     * apart from a human at a glance. The label font is fixed-width
     * ASCII so a plain prefix is portable across every platform's
     * SDL3_ttf build. */
    if (plrs.item[playerNum].accountFlags & LV_PLAYER_FLAG_BOT) {
      snprintf(dest, FILENAME_MAX, "[AI] %s", label);
    } else {
      snprintf(dest, FILENAME_MAX, "%s", label);
    }
  }
}


/*********************************************************
*NAME:          lv_playersIsAllie
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Returns whether playerA is allied to playerB
*
*ARGUMENTS:
*  playerA - The player number to check
*  playerB  - The player number to check
*********************************************************/
bool lv_playersIsAllie(BYTE playerA, BYTE playerB) {
  bool returnValue; /* Value to return */
  BYTE check;       /* Which item to check - In case one player has left */
  BYTE check2;      /* Whick item to check for - In case one player has left */

  check = check2 = NEUTRAL;
  returnValue = FALSE;

  if (playerA == playerB) {
    returnValue = TRUE;
  } else if (playerA >= MAX_TANKS || playerB >= MAX_TANKS) {
    /* NEUTRAL, or an owner byte past the array: allied to nobody. */
    returnValue = FALSE;
  } else {
    /* Check for exist */
    if (plrs.item[playerA].inUse == TRUE) {
      check = playerA;
      check2 = playerB;
    } else if (plrs.item[playerB].inUse == TRUE) {
      check = playerB;
      check2 = playerA;
    }
    
    if (check != NEUTRAL) {
      returnValue = lv_allienceExist(&(plrs.item[check].allie), check2);
    }
  }
  return returnValue;
}

/*********************************************************
*NAME:          lv_playersGetNumAllie
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Returns the number allies a player has. (Atleast 1 as it
* includes themselves)
*
*ARGUMENTS:
*  playerNum - The player number to check
*********************************************************/
BYTE lv_playersGetNumAllie(BYTE playerNum) {
  BYTE returnValue; /* Value to return */

  returnValue = 0;
  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    returnValue = lv_allienceNumAllies(&(plrs.item[playerNum].allie)) + 1;
  }
  return returnValue;
}

/*********************************************************
*NAME:          lv_playersScreenAllience
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Returns a player is screen allience type.
*
*ARGUMENTS:
*  playerNum - Player number to check
*********************************************************/
tankAlliance lv_playersScreenAllience(BYTE playerNum) {
  tankAlliance returnValue; /* Value to return */

  returnValue = tankNone;
  if (playerNum < MAX_TANKS) {
    if (plrs.item[playerNum].inUse == FALSE) {
      returnValue = tankNone;
    } else if (playerNum == myPlayerNum) {
      returnValue = tankSelf;
    } else if (myPlayerNum < MAX_TANKS && lv_allienceExist(&(plrs.item[myPlayerNum].allie), playerNum) == TRUE) {
      returnValue = tankAllie;
    } else {
      returnValue = tankEvil;
    }
  }
  return returnValue;
}


/*********************************************************
*NAME:          lv_playersMakeScreenTanks
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED:  8/1/00
*PURPOSE:
* Adds each player to the screen tanks structure
*
*ARGUMENTS:
*  value    - screen tanks data structure
*  leftPos  - Left bound
*  rightPos - Left bound
*  top      - top bound
*  bottom   - Bottom bound
*********************************************************/
void lv_playersMakeScreenTanks(screenTanks *value, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom) {
  char playerName[FILENAME_MAX]; /* Holds playername/location info */
  WORLD conv;                    /* Used in conversion */
  WORLD conv2;
  BYTE frame;                    /* Holds frame info */
  BYTE count;                    /* Looping variable */
  BYTE mx;                       /* Tank map and pixel X and Y co-ordinates */
  BYTE my;
  BYTE px;
  BYTE py;
  BYTE drawMx;                   /* Where the tank is drawn: the present, or */
  BYTE drawMy;                   /* the lag view's frame */
  BYTE drawPx;
  BYTE drawPy;
  BYTE drawFrame;
  bool drawOnBoat;
  //char str[256];

  
  for (count=0;count<MAX_TANKS;count++) {
    if (plrs.item[count].inUse == TRUE) {
      /* Never draw a tank that sits at the (0,0) map/pixel origin: that is the
         deep-sea corner where no real on-map tank can be (a positioned tank
         always carries non-zero coords from log_PlayerLocation / the snapshot).
         An in-use slot left at all-zero coords is a tankless/unpositioned entry
         — e.g. a lobby-only player injected for chat-name resolution, or a
         momentary post-join/pre-location slot — and must not render (the
         coordinate conversion below would otherwise place it at the (255,255)
         corner). Mirrors the (0,0) sentinel the LGM path already uses.
         playersDrawnTank makes that test, and with the lag view on it gives
         the place the chosen player's screen showed. */
      if (!playersDrawnTank(count, &drawMx, &drawMy, &drawPx, &drawPy, &drawFrame, &drawOnBoat)) {
        continue;
      }
      playerName[0] = '\0';
      /* Extract fixed map co-ordinates */

      conv = (drawMx << 8) + (drawPx << 4);
      conv -= 128;
      mx = (conv >> 8);
      px = (conv & 0xF0) >> 4;

      conv2 = (drawMy << 8) + (drawPy << 4);
      conv2 -= 128;
      my = (conv2 >> 8);
      py = (conv2 & 0xF0) >> 4;

      //      sprintf(str, "Player at (%d, %d)", mx, my);

      if (mx >= leftPos && mx <= rightPos && my >= top && my <= bottom) {
        /* Extract player screen name */
        lv_playersMakeScreenName(count, playerName);
        frame = drawFrame;
        if (drawOnBoat == TRUE) {
          frame += TANK_BOAT_ADD;
        }
        if (myPlayerNum != count) {
          if (lv_allienceExist(&(plrs.item[count].allie), myPlayerNum) == TRUE) {
            frame += TANK_GOOD_ADD;
          } else {
            frame += TANK_EVIL_ADD;
          }
        }

/*        if (count == 0) {
          sprintf(playerName, "mx=%d, my=%d, px=%d, py=%d", (BYTE) (mx-leftPos), (BYTE) (my-top), px, py);
            if (strcmp(playerName, testP) != 0) {
              lv_windowAddEvent(0, playerName);
              strcpy(testP, playerName);
            }
        } */
        
        /* The log only carries a 4 bit pixel offset and a 16 step
           facing, so the sub-square offsets and the angle are those
           values scaled back up to world units and to 0-255. */
        screenTanksAddItem(value,(BYTE) (mx - leftPos), (BYTE) (my - top), px, py, frame, count, playerName,
                           (BYTE) (px << TANK_SHIFT_RIGHT2), (BYTE) (py << TANK_SHIFT_RIGHT2),
                           (BYTE) (drawFrame << 4));
        screenTanksSetLastLook(value, plrs.item[count].team, drawFrame, drawOnBoat);
      } else if (count == 0) {
/*        sprintf(playerName, "NIF: mx=%d, my=%d, l=%d, r=%d, t=%d, b=%d", mx, my, leftPos, rightPos, top, bottom);
            if (strcmp(playerName, testP) != 0) {
              lv_windowAddEvent(0, playerName);
              strcpy(testP, playerName);
              lv_finished();
            }
*/
      }
    }
  }
}

/*********************************************************
*NAME:          lv_playersMakeScreenLgm
*AUTHOR:        John Morrison
*CREATION DATE: 19/2/99
*LAST MODIFIED:  7/3/99
*PURPOSE:
* Adds each players lgm to the screen LGM structure
*
*ARGUMENTS:
*  value    - screen LGM data structure
*  leftPos  - Left bound
*  rightPos - Left bound
*  top      - top bound
*  bottom   - Bottom bound
*********************************************************/
/* Add every builder out at the place frame holds to value. The frame made
   the tests lv_playersMakeScreenLgm makes for the present when it was
   noted. */
static void playersScreenLgmFromFrame(screenLgm *value, const LvLagFrame *frame, BYTE leftPos,
                                      BYTE rightPos, BYTE top, BYTE bottom) {
  WORLD wx;
  WORLD wy;
  BYTE count;
  for (count = 0; count < MAX_TANKS && count < LV_LAG_SLOTS; count++) {
    const LvLagLgm *l = &frame->lgm[count];
    if (plrs.item[count].inUse == TRUE && l->out &&
        l->mx >= leftPos && l->mx <= rightPos && l->my >= top && l->my <= bottom) {
      wx = l->mx << TANK_SHIFT_MAPSIZE;
      wx += l->px << TANK_SHIFT_RIGHT2;
      wy = l->my << TANK_SHIFT_MAPSIZE;
      wy += l->py << TANK_SHIFT_RIGHT2;
      screenLgmAddItem(value, (BYTE) (l->mx - leftPos), (BYTE) (l->my - top), l->px, l->py, l->frame, (BYTE) wx, (BYTE) wy);
      screenLgmSetLastSlot(value, count);
    }
  }
}

void lv_playersMakeScreenLgmTested(screenLgm *value, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom) {
  if (lagLgmTestFrame != NULL) {
    /* The lag view: the builders where the server tested them. */
    playersScreenLgmFromFrame(value, lagLgmTestFrame, leftPos, rightPos, top, bottom);
    return;
  }
  /* No lag view, or no frame that old: the present. */
  {
    const LvLagFrame *keep = lagLgmShowFrame;
    lagLgmShowFrame = NULL;
    lv_playersMakeScreenLgm(value, leftPos, rightPos, top, bottom);
    lagLgmShowFrame = keep;
  }
}

void lv_playersMakeScreenLgm(screenLgm *value, BYTE leftPos, BYTE rightPos, BYTE top, BYTE bottom) {
  WORLD wx;
  WORLD wy;
  BYTE count;                    /* Looping variable */

  if (lagLgmShowFrame != NULL) {
    /* The lag view: every builder at the place the pillboxes' frame holds
       (lagLgmShowFrame), the chosen player's own one too, since his place
       comes from the server in the same snapshots as the others'. */
    playersScreenLgmFromFrame(value, lagLgmShowFrame, leftPos, rightPos, top, bottom);
    return;
  }

  for (count=0;count<MAX_TANKS;count++) {
    /* Only draw a man who is out of his tank, and never from the (0,0)
       idle/aboard sentinel: a boarded man emits no log_LgmLocation (forward
       stream) and carries (0,0) lgm coords in a snapshot, so he is left
       not-out and must not be added to the screen list. */
    if (plrs.item[count].inUse == TRUE && plrs.item[count].lgmIsOut == TRUE &&
        (plrs.item[count].lgmMapX != 0 || plrs.item[count].lgmMapY != 0)) {
      if (plrs.item[count].lgmMapX >= leftPos && plrs.item[count].lgmMapX <= rightPos && plrs.item[count].lgmMapY >= top && plrs.item[count].lgmMapY <= bottom) {
        wx = plrs.item[count].lgmMapX << TANK_SHIFT_MAPSIZE;
        wx += plrs.item[count].lgmPixelX << TANK_SHIFT_RIGHT2;
        wy = plrs.item[count].lgmMapY << TANK_SHIFT_MAPSIZE;
        wy += plrs.item[count].lgmPixelY << TANK_SHIFT_RIGHT2;
        
        screenLgmAddItem(value,(BYTE) (plrs.item[count].lgmMapX - leftPos), (BYTE) (plrs.item[count].lgmMapY - top), plrs.item[count].lgmPixelX, plrs.item[count].lgmPixelY, plrs.item[count].lgmFrame, (BYTE) wx, (BYTE) wy);
        screenLgmSetLastSlot(value, count);
      }
    }
  }
}

/*********************************************************
*NAME:          lv_playersGetNumPlayers
*AUTHOR:        John Morrison
*CREATION DATE: 18/2/99
*LAST MODIFIED: 18/2/99
*PURPOSE:
* Returns the number of players in the game
*
*ARGUMENTS:
*
*********************************************************/
BYTE lv_playersGetNumPlayers() {
  BYTE returnValue; /* Value to return */
  BYTE count;       /* Looping variable */

  returnValue = 0;
  for (count=0;count<MAX_TANKS;count++) {
    if (plrs.item[count].inUse == TRUE) {
      returnValue++;
    }
  }
  return returnValue;
}

/*********************************************************
*NAME:          lv_playersLeaveGame
*AUTHOR:        John Morrison
*CREATION DATE: 20/3/99
*LAST MODIFIED: 2/11/99
*PURPOSE:
* A player has left the game.
*
*ARGUMENTS:
*  playerNum - The number of the player that has left
*  announce  - Whether to announce this or not
*********************************************************/
void lv_playersLeaveGame(BYTE playerNum, bool announce) {
  char name[FILENAME_MAX];   /* The Player Name */
  BYTE count;                /* Looping variable */


  if (playerNum < MAX_TANKS && plrs.item[playerNum].inUse == TRUE) {
    lv_allienceDestroy(&(plrs.item[playerNum].allie));
    count = 0;
    while (count < MAX_TANKS) {
      if (plrs.item[playerNum].inUse == TRUE && count != playerNum) {
        lv_allienceRemove(&(plrs.item[count].allie), playerNum);
      }
      count++;
    }
    plrs.item[playerNum].inUse = FALSE;
    plrs.item[playerNum].needUpdate = FALSE;
    plrs.item[playerNum].isChecked = FALSE;
    plrs.item[playerNum].team = NO_TEAM_SET;
    plrs.item[playerNum].accountFlags = 0;

    if (announce == TRUE) {
      name[0] = '\0';
      lv_playersMakeMessageName(playerNum, name);
      MessageArgs args = {0};
      snprintf(args.playerName, sizeof(args.playerName), "%.*s", (int)sizeof(args.playerName) - 1, name);
      lv_messageAdd(LV_EVK_PLAYER, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_QUIT_GAME, &args);
    }
  }
}

/*********************************************************
*NAME:          lv_playersIsInUse
*AUTHOR:        John Morrison
*CREATION DATE: 31/8/99
*LAST MODIFIED: 31/8/99
*PURPOSE:
* Returns whether a player Number is in use
*
*ARGUMENTS:
*  playerNum - The player num to check
*********************************************************/
bool lv_playersIsInUse(BYTE playerNumber) {
  if (playerNumber >= MAX_TANKS) return FALSE;
  return plrs.item[playerNumber].inUse;
}

bool lv_playersIsBot(BYTE playerNumber) {
  if (playerNumber >= MAX_TANKS || !plrs.item[playerNumber].inUse) return FALSE;
  return (plrs.item[playerNumber].accountFlags & LV_PLAYER_FLAG_BOT) ? TRUE : FALSE;
}

BYTE lv_playersGetAccountFlags(BYTE playerNumber) {
  if (playerNumber >= MAX_TANKS || !plrs.item[playerNumber].inUse) return 0;
  return plrs.item[playerNumber].accountFlags;
}

/*********************************************************
*NAME:          lv_playersGetLgmDetails
*AUTHOR:        John Morrison
*CREATION DATE: 31/8/99
*LAST MODIFIED: 31/8/99
*PURPOSE:
* Gets the LGM details for a player
*
*ARGUMENTS:
*  playerNum - The player num to check
*  mx        - LGM Map X Position
*  my        - LGM Map Y Position
*  px        - LGM Pixel X Position
*  py        - LGM Pixel Y Position
*  frame     - LGM Frame
*********************************************************/
void lv_playersGetLgmDetails(BYTE playerNumber, BYTE *mx, BYTE *my , BYTE *px, BYTE *py, BYTE *frame){
  if (playerNumber < MAX_TANKS && plrs.item[playerNumber].inUse == TRUE) {
    *mx = plrs.item[playerNumber].lgmMapX;
    *my = plrs.item[playerNumber].lgmMapY;
    *px = plrs.item[playerNumber].lgmPixelX;
    *py = plrs.item[playerNumber].lgmPixelY;
    *frame = plrs.item[playerNumber].lgmFrame;
  } else {
    *mx = 0;
    *my = 0;
    *px = 0;
    *py = 0;
    *frame = 0;
  }
}

/*********************************************************
*NAME:          lv_playersGetTankDetails
*AUTHOR:        John Morrison
*CREATION DATE: 31/8/99
*LAST MODIFIED: 31/8/99
*PURPOSE:
* Gets the tank details for a player
*
*ARGUMENTS:
*  playerNum - The player num to check
*  mx        - Tank Map X Position
*  my        - Tank Map Y Position
*  px        - Tank Pixel X Position
*  py        - Tank Pixel Y Position
*  frame     - Tank Frame
*  onBoat    - Whether the tank is on a boat
*********************************************************/
void lv_playersGetTankDetails(BYTE playerNumber, BYTE *mx, BYTE *my, BYTE *px, BYTE *py, BYTE *frame, bool *onBoat) {
  if (playerNumber < MAX_TANKS && plrs.item[playerNumber].inUse == TRUE) {
    *mx     = plrs.item[playerNumber].mapX;
    *my     = plrs.item[playerNumber].mapY;
    *px     = plrs.item[playerNumber].pixelX;
    *py     = plrs.item[playerNumber].pixelY;
    *frame  = plrs.item[playerNumber].frame;
    *onBoat = plrs.item[playerNumber].onBoat;
  } else {
    *mx = 0;
    *my = 0;
    *px = 0;
    *py = 0;
    *frame = 0;
    *onBoat = false;
  }
}


/*********************************************************
*NAME:          lv_playersLeaveAlliance
*AUTHOR:        John Morrison
*CREATION DATE: 1/11/99
*LAST MODIFIED: 1/11/99
*PURPOSE:
* Process a leave alliance request.
*
*ARGUMENTS:
*  playerNum - Player number that is leaving the alliance
*********************************************************/
void lv_playersLeaveAlliance(BYTE playerNum) {
  BYTE count; /* Looping variable */
  BYTE total; /* Amount of items to redraw */

  /* The slot comes off the recording; one past the array names nobody. */
  if (playerNum >= MAX_TANKS) {
    return;
  }
  lv_allienceDestroy(&(plrs.item[playerNum].allie));
  plrs.item[playerNum].allie = lv_allienceCreate();
  count = 0;
  while (count < MAX_TANKS) {
    if (plrs.item[count].inUse == TRUE && count != playerNum) {
       lv_allienceRemove(&(plrs.item[count].allie), playerNum);
    }
    count++;
  }
  /* The leaver gives up the group's colour and takes the lowest free one; the
   * group it left keeps its colour. */
  plrs.item[playerNum].team = NO_TEAM_SET;
  lv_playersRebuildTeams(TRUE);


  /* Update the screen */
  total = lv_screenNumBases();
  for (count=1;count<=total;count++) {
//    frontEndStatusBase(count, screenBaseAlliance(count));
  }
  total = lv_screenNumPills();
  for (count=1;count<=total;count++) {
  //  frontEndStatusPillbox(count, screenPillAlliance(count));
  }
  total = lv_playersGetNumPlayers();
  for (count=1;count<=total;count++) {
//    frontEndStatusTank(count, lv_playersScreenAllience((BYTE) (count-1)));
  }
}

/*********************************************************
*NAME:          lv_playersGetAlliesBitMap
*AUTHOR:        John Morrison
*CREATION DATE: 26/11/99
*LAST MODIFIED:   4/7/00
*PURPOSE:
*  Returns the playerBitMap of all players that are allied
*  to us.
*
*ARGUMENTS:
*  playerNum - Player number to get for
*********************************************************/
uint32_t lv_playersGetAlliesBitMap(BYTE playerNum) {
  uint32_t returnValue; /* Value to return */
  BYTE count;                /* Looping variable */

  returnValue = 0;
  count = 0;

  while (count<MAX_TANKS) {
    if (plrs.item[count].inUse == TRUE) {
      if (count == playerNum || lv_allienceExist(&(plrs.item[count].allie), playerNum) == TRUE) {
        returnValue |= 1 << count;
      }
    }
    count++;
  }

  return returnValue;
}

/*********************************************************
*NAME:          lv_playersAcceptAlliance
*AUTHOR:        John Morrison
*CREATION DATE: 1/11/99
*LAST MODIFIED:  4/7/00
*PURPOSE:
* A player has been accepted into an alliance
*
*ARGUMENTS:
*  acceptedBy - Who accepted them in
*  newMember  - Who the new member is
*********************************************************/
void lv_playersAcceptAlliance(BYTE acceptedBy, BYTE newMember) {
  BYTE count;   /* Looping variable */
  BYTE count2;   /* Looping variable */
  BYTE total;   /* Number of alliances acceptedBy has */
  uint32_t allyA; /* Alliances for a and b */
  uint32_t allyB;
  uint32_t test;
  unsigned long test2;


  allyA = lv_playersGetAlliesBitMap(acceptedBy);
  allyB = lv_playersGetAlliesBitMap(newMember);

  count = 0;
  // For all possible tanks..
  while (count < MAX_TANKS) {
		// If this player is in use..
    if (plrs.item[count].inUse == TRUE) {
			// A's allys shifted right 'count' bits..
      test = (allyA >>count);
			// AND this with right-most bit.
      test &= 1;
			// If 'count' is allied with A (I think)
      if (test) {
        count2 = 0;
				// For all tanks..
        while (count2 < MAX_TANKS) {
          test2 = (allyB >>count2);
          test2 &= 1;
					// If B is allied with 'count2' [AND A is allied with 'count']
          if (test2) {
						// Add an alliance between count and count2.
            lv_allienceAdd(&(plrs.item[count].allie), count2);
          }
          count2++;
        }
      }
      test = (allyB >>count);
      test &= 1;
			// If B is allied with 'count'..
      if (test) {
        count2 = 0;
        while (count2 < MAX_TANKS) {
          test2 = (allyA >>count2);
          test2 &= 1;
					// If A is allied with 'count2' [AND B is allied with 'count']
          if (test2) {
						// Add an alliance between count and count2.
            lv_allienceAdd(&(plrs.item[count].allie), count2);
          }
          count2++;
        }
      }
    }
    count++;
  }

  /* The merged group takes the colour of its lowest-numbered member; nobody
   * outside it is touched. */
  lv_playersRebuildTeams(TRUE);

  /* Update the screen */
  total = lv_screenNumBases();
  for (count=1;count<=total;count++) {
//    frontEndStatusBase(count, screenBaseAlliance(count));
  }
  total = lv_screenNumPills();
  for (count=1;count<=total;count++) {
//    frontEndStatusPillbox(count, screenPillAlliance(count));
  }
  total = lv_playersGetNumPlayers();
  for (count=1;count<=total;count++) {
//    frontEndStatusTank(count, lv_playersScreenAllience((BYTE) (count-1)));
  }
}

bool lv_playersChooseView(int x, int y) {
  BYTE count = 0;
  bool done = FALSE;
  while (count < MAX_TANKS && done == FALSE) {
    if (plrs.item[count].inUse == TRUE) {
      if (plrs.item[count].mapX == x && plrs.item[count].mapY == y) {
        done = TRUE;
        myPlayerNum = count;
        return TRUE;
      }
    }
    count++;
  }
  return FALSE;
}

BYTE lv_playersGetCentredX() {
  if (myPlayerNum < MAX_TANKS && plrs.item[myPlayerNum].inUse == TRUE && plrs.item[myPlayerNum].mapX >= MAP_MINE_EDGE_LEFT) {
      return ((plrs.item[myPlayerNum].mapX << 8) + (plrs.item[myPlayerNum].pixelX << 4)) >> 8;
  }
  return 0;
}


BYTE lv_playersGetCentredY() {
  if (myPlayerNum < MAX_TANKS && plrs.item[myPlayerNum].inUse == TRUE && plrs.item[myPlayerNum].mapY >= MAP_MINE_EDGE_TOP) {
      return ((plrs.item[myPlayerNum].mapY << 8) + (plrs.item[myPlayerNum].pixelY << 4)) >> 8;
  }
  return 0;
}

/* The centred tank in native pixels (map square * TILE_SIZE + the sub-tile
 * pixel), or -1 when it has no usable position.
 *
 * The BYTE accessors above compute the same thing and then throw the sub-tile
 * part away with their >> 8, which is why a follow camera driven off them can
 * only move in whole 16-pixel steps. Callers that want smooth scrolling use
 * these instead. */
int lv_playersGetCentredPixelX(void) {
    if (myPlayerNum < MAX_TANKS && plrs.item[myPlayerNum].inUse == TRUE &&
        plrs.item[myPlayerNum].mapX >= MAP_MINE_EDGE_LEFT) {
        /* 16 px per map square, matching the << 4 the BYTE accessors use. */
        return (int)plrs.item[myPlayerNum].mapX * 16 +
               (int)plrs.item[myPlayerNum].pixelX;
    }
    return -1;
}

int lv_playersGetCentredPixelY(void) {
    if (myPlayerNum < MAX_TANKS && plrs.item[myPlayerNum].inUse == TRUE &&
        plrs.item[myPlayerNum].mapY >= MAP_MINE_EDGE_TOP) {
        return (int)plrs.item[myPlayerNum].mapY * 16 +
               (int)plrs.item[myPlayerNum].pixelY;
    }
    return -1;
}

/* Point the follow camera at a named player. Name match is the only bridge
 * available: the lobby's slot numbering and the log's player numbering are
 * separate spaces, and the log carries names. Returns false when nobody
 * matches or the match has no tank on the map right now (dead, or not yet
 * joined at this point in the replay) — the caller then leaves the view
 * alone rather than throwing it at (0,0). */
bool lv_playersSetViewByName(const char *name) {
    BYTE count;
    if (name == NULL || name[0] == '\0') {
        return FALSE;
    }
    for (count = 0; count < MAX_TANKS; count++) {
        if (plrs.item[count].inUse != TRUE) {
            continue;
        }
        if (strcmp(plrs.item[count].playerName, name) != 0) {
            continue;
        }
        if (plrs.item[count].mapX < MAP_MINE_EDGE_LEFT ||
            plrs.item[count].mapY < MAP_MINE_EDGE_TOP) {
            return FALSE;
        }
        myPlayerNum = count;
        return TRUE;
    }
    return FALSE;
}

/* Report the slot a named player holds without touching the view or self. The
 * position test lv_playersSetViewByName makes is deliberately absent: a caller
 * asking who someone is still wants an answer while they are dead. */
BYTE lv_playersFindByName(const char *name) {
    BYTE count;
    if (name == NULL || name[0] == '\0') {
        return NEUTRAL;
    }
    for (count = 0; count < MAX_TANKS; count++) {
        if (plrs.item[count].inUse == TRUE &&
            strcmp(plrs.item[count].playerName, name) == 0) {
            return count;
        }
    }
    return NEUTRAL;
}

BYTE lv_playersGetTeamId(BYTE playerNum) {
  if (playerNum >= MAX_TANKS) return NO_TEAM_SET;
  return plrs.item[playerNum].team;
}


BYTE lv_playersGetUnusedTeam(BYTE playerNum) {
  BYTE vals[MAX_TANKS];
  BYTE count = 0;
  BYTE returnValue = NO_TEAM_SET;
 
  memset(vals, FALSE, MAX_TANKS);
  while (count < MAX_TANKS) {
    if (plrs.item[count].team != NO_TEAM_SET && plrs.item[count].inUse == TRUE) {
      vals[plrs.item[count].team] = TRUE;
    }
    count++;
  }

  count = 0;
  while (returnValue == NO_TEAM_SET && count < MAX_TANKS) {
    if (vals[count] == FALSE) {
      returnValue = count;
    }
    count++;
  }
  return returnValue;
}

BYTE lv_playersGetTeamForOwner(BYTE owner) {
  /* owner is a byte off the recording and the caller uses the answer as a tc[]
     row, so neither array may be reached past on a damaged or hostile file. */
  if (owner < MAX_TANKS && plrs.item[owner].inUse == TRUE &&
      plrs.item[owner].team < MAX_TANKS) {
    return plrs.item[owner].team;
  }
  return NEUTRAL_TEAM;
}

/* Give every alliance group one palette slot. Groups are found from the
 * mutual ally lists, so this runs after a whole snapshot has loaded (allies
 * later in the snapshot count too) and after each alliance event.
 *
 * keep TRUE:  a group keeps the colour its lowest-numbered member already
 *             holds, so a mid-game merge, split, or seek never recolours
 *             anyone who didn't move. Only groups with no usable colour get
 *             the lowest free one.
 * keep FALSE: colours are dealt afresh, lowest free first in slot order, so
 *             two teams are always Team 1 and Team 2 however the players sat
 *             in the lobby. Used at the round's first world snapshot, where
 *             the join-order colours handed out in the lobby mean nothing. */
void lv_playersRebuildTeams(bool keep) {
  BYTE groups[MAX_TANKS];
  BYTE colours[MAX_TANKS];
  bool used[MAX_TANKS] = {FALSE};
  BYTE i, j, k;

  for (i = 0; i < MAX_TANKS; i++) {
    groups[i] = i;
    colours[i] = NO_TEAM_SET;
  }
  for (i = 0; i < MAX_TANKS; i++) {
    if (!plrs.item[i].inUse) continue;
    for (j = 0; j < i; j++) {
      if (plrs.item[j].inUse &&
          lv_allienceExist(&plrs.item[i].allie, j) &&
          lv_allienceExist(&plrs.item[j].allie, i)) {
        BYTE from = groups[i];
        BYTE to = groups[j];
        for (k = 0; k < MAX_TANKS; k++) {
          if (groups[k] == from) groups[k] = to;
        }
      }
    }
  }
  /* Reserve surviving colours before allocating any new ones. */
  for (i = 0; keep && i < MAX_TANKS; i++) {
    BYTE team = plrs.item[i].team;
    if (plrs.item[i].inUse && colours[groups[i]] == NO_TEAM_SET &&
        team < MAX_TANKS && !used[team]) {
      colours[groups[i]] = team;
      used[team] = TRUE;
    }
  }
  for (i = 0; i < MAX_TANKS; i++) {
    if (!plrs.item[i].inUse) continue;
    if (colours[groups[i]] == NO_TEAM_SET) {
      for (j = 0; j < MAX_TANKS; j++) {
        if (!used[j]) {
          colours[groups[i]] = j;
          used[j] = TRUE;
          break;
        }
      }
    }
    plrs.item[i].team = colours[groups[i]];
  }
}

void lv_playersSetTeams(BYTE *pTeams) {
  BYTE count = 0;

  /* Reset the team ID's */
  while (count < MAX_TANKS) {
    plrs.item[count].team = pTeams[count];
    count++;
  }
}

void lv_playersCopyPTeams(BYTE *dest) {
  BYTE count = 0;
  while (count < MAX_TANKS) {
    dest[count] = plrs.item[count].team;
    count++;
  }
}
