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
*Name:          Input
*Filename:      input.h
*Author:        John Morrison
*Creation Date: 16/12/98
*Last Modified:   1/5/00
*Purpose:
*  Keyboard and mouse routines
*********************************************************/

#ifndef _INPUT_H
#define _INPUT_H

#include "global.h"
#include "client_enums.h"  /* tankButton */
#include "sdl3/ping_binding.h"  /* PING_BIND_SLOTS / PING_BIND_DIRECT_SLOTS —
                                   the smart-ping chord slots */

/* The declarations below are defined in input.c, so a C++ includer that
   forgot to wrap this header would give them C++ linkage and fail to
   link. The two includes above stay outside the guard: other includers
   already pull them in inside an extern "C" of their own. */
#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

/* Typestructure that holds the keys */
typedef struct {
  /* These are SDL_Scancode values */
  int kiForward;    /* Tank accelerate */
  int kiBackward;   /* Tank decelerate */
  int kiLeft;       /* Tank left */
  int kiRight;      /* Tank right */
  int kiShoot;      /* Tank shooting */
  int kiLayMine;     /* Tank lay mine */
  int kiGunIncrease; /* Increase gunsight length */
  int kiGunDecrease; /* Decrease gunsight length */
  int kiTankView;    /* Center on tank */
  int kiPillView;    /* Pill view */
  int kiOverviewZoom; /* Held, the wheel zooms the map overview instead of
                         moving the gunsight */
  int kiOverviewFollow;  /* Toggles the map overview between following the
                            tank and a free camera */
  int kiOverviewZoomIn;  /* Map overview zoom in */
  int kiOverviewZoomOut; /* Map overview zoom out */
  int kiScrollUp;    /* Scroll up */
  int kiScrollDown;  /* Scroll down */
  int kiScrollLeft;  /* Scroll left */
  int kiScrollRight; /* Scroll right */
  int kiAllyView;
  int kiBaseView;
  int kiQuickTree;
  int kiQuickRoad;
  int kiQuickWall;
  int kiQuickPillbox;
  int kiQuickMine;
  int kiPushToTalk;  /* Hold to transmit voice */
  int kiMuteMic;     /* Toggle your own microphone off and on */
  int kiPause;       /* Pause or resume a single player game */
  /* Smart ping. Not scancodes: each slot is a packed chord (modifiers plus a
     key OR a mouse button) — see ping_binding.h. Unbound slots are 0, which
     matches nothing, so the array is always safe to walk in full.

     kiPing opens the pie menu. kiPingDirect is one slot per ping kind, all
     unbound by default: a chord there sends that kind straight away with no
     menu, and beats a kiPing slot carrying the same chord. Indexed by
     PING_KIND_*, so the slot's index is the kind it sends. */
  int kiPing[PING_BIND_SLOTS];
  int kiPingDirect[PING_BIND_DIRECT_SLOTS];
  /* Open the chat line. Packed chords like the pings, keys only. */
  int kiMessage[MESSAGE_BIND_SLOTS];
  /* The 3D view: the key that changes between it and the classic view in a
     game, the two that slide its camera towards straight down and towards
     the chase position, and the one that takes the camera straight down
     over the tank and back again. Scancodes. */
  int kiView3d;
  int kiView3dSlideUp;
  int kiView3dSlideDown;
  int kiView3dStraightDown;
  /* Shows and hides the frame-time graph over the game (frame_graph.h).
     A scancode; 0 for no key. */
  int kiFrameGraph;
  /* The 3D view's photo mode: the key that goes into it and out of it. A
     scancode. */
  int kiPhotoMode;
} keyItems;


#define INPUT_SCROLL_WAIT_TIME 3
#define INPUT_GUNSIGHT_WAIT_TIME 6

/*********************************************************
*NAME:          inputSetup
*AUTHOR:        John Morrison
*CREATION DATE: 16/12/98
*LAST MODIFIED: 16/12/98
*PURPOSE:
*  Sets up input systems.
*  Returns whether the operation was successful or not
*
*ARGUMENTS:
*
*********************************************************/
bool inputSetup(void);

/*********************************************************
*NAME:          inputCleanup
*AUTHOR:        John Morrison
*CREATION DATE: 16/12/98
*LAST MODIFIED: 16/12/98
*PURPOSE:
*  Destroys and cleans up input systems.
*
*ARGUMENTS:
*
*********************************************************/
void inputCleanup(void);

/*********************************************************
*NAME:          inputGetKeys
*AUTHOR:        John Morrison
*CREATION DATE: 17/12/98
*LAST MODIFIED:   1/5/00
*PURPOSE:
*  Gets the current Buttons that are being pressed.
*  Returns tank buttons being pressed.
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  isMenu  - True if we are in a menu
*********************************************************/
tankButton inputGetKeys(struct ClientSim *cs, keyItems *setKeys, bool isMenu);

/*********************************************************
*NAME:          inputActivate
*AUTHOR:        John Morrison
*CREATION DATE: 17/12/98
*LAST MODIFIED: 17/12/98
*PURPOSE:
*  Application has just got the focus Aquire the input
*
*ARGUMENTS:
*
*********************************************************/
void inputActivate(void);

/*********************************************************
*NAME:          inputIsFireKeyPressed
*AUTHOR:        John Morrison
*CREATION DATE: 25/12/98
*LAST MODIFIED: 14/11/99
*PURPOSE:
*  Returns whether the fire key is pressed
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*   isMenu - TRUE if we are in a menu
*********************************************************/
bool inputIsFireKeyPressed(keyItems *setKeys, bool isMenu);

/*********************************************************
*NAME:          inputIsMineKeyPressed
*AUTHOR:        John Morrison
*PURPOSE:
*  Returns whether the mine key is pressed
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*   isMenu - TRUE if we are in a menu
*********************************************************/
bool inputIsMineKeyPressed(keyItems *setKeys, bool isMenu);

/*********************************************************
*NAME:          inputScroll
*AUTHOR:        John Morrison
*CREATION DATE: 1/5/00
*LAST MODIFIED: 1/5/00
*PURPOSE:
*  Checks and does scrolling of the window
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  isMenu  - True if we are in a menu
*********************************************************/
void inputScroll(struct ClientSim *cs, keyItems *setKeys, bool isMenu);

/*********************************************************
*NAME:          inputScrollKeySquaresPerSecond
*PURPOSE:
*  How many map squares a second the scroll keys move the
*  classic view while held: the smooth scroll's step at
*  every key poll, or a whole square every
*  INPUT_SCROLL_WAIT_TIME polls with Smooth Scrolling off.
*  The 3D view moves its camera at this pace, so the keys
*  go as fast there as in the classic view.
*********************************************************/
float inputScrollKeySquaresPerSecond(void);

#ifdef __cplusplus
}
#endif

#endif
