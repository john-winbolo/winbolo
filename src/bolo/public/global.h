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


#ifndef GLOBAL_H  /* Double inclusion protection */
#define GLOBAL_H

/* Standard Includes */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Fixed-width portable types (BYTE, WORD, WORLD, PlayerBitMap, DWORD, bool, etc.) */
#include "platform_types.h"

#ifdef _WIN32
/* Winsock must be included before windows.h; platform_net.h handles this cleanly
 * but we keep a direct include here for headers that reference HWND/SOCKET without
 * including platform_net.h explicitly. */
#include <WinSock2.h>
typedef unsigned char u_char;
#endif

/* Cross-platform thread-local storage (C11 _Thread_local vs MSVC __declspec(thread)) */
#if defined(_MSC_VER)
    #define THREAD_LOCAL __declspec(thread)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    #define THREAD_LOCAL _Thread_local
#else
    #define THREAD_LOCAL __thread  /* GCC/Clang extension for older standards */
#endif

/* Boolean constants (TRUE/FALSE already defined in platform_types.h via stdbool.h) */
#undef TRUE
#define TRUE 1
#undef FALSE
#define FALSE 0

/* Strings of 36 charectors */
#define MAP_STR_SIZE 36


/* The type compatible with all other pointers types;
 * used where the corresponding type is indeterminate
 */
typedef void *Generic;

/* Fixed Strings, STRINGSIZE and SHORTSTRINGSIZE set buffer length.*/
#ifndef FILENAME_MAX  /* Usually somwhere in stdio.h */
#define FILENAME_MAX 256
#endif

#define STRINGSIZE FILENAME_MAX
#define SHORTSTRINGSIZE 32
typedef char *StringRef;
typedef char StringBuf[STRINGSIZE];
typedef char ShortStringBuf[SHORTSTRINGSIZE];


Generic emalloc(size_t size);
void efree(Generic object);

#define	New(p)		((p) = emalloc(sizeof(*(p))))
#define	Dispose(p)	(efree(p))

/* An Null Charector */
#define EMPTY_CHAR '\0'

/* The terrain types */

#define DEEP_SEA 0xFF 
#define BUILDING 0
#define RIVER 1
#define SWAMP 2
#define CRATER 3
#define ROAD 4
#define FOREST 5
#define RUBBLE 6
#define GRASS 7
#define HALFBUILDING 8
#define BOAT 9
#define MINE_SWAMP 10
#define MINE_CRATER 11
#define MINE_ROAD 12
#define MINE_FOREST 13
#define MINE_RUBBLE 14
#define MINE_GRASS 15

/* Mines start at the 10th element */
#define MINE_START 10
#define MINE_END 15
#define MINE_SUBTRACT 8

/* Border zone bounds — outside these tiles, mines are always laid.
 * Map-render UIs use them to draw the dark border overlay. */
#define MAP_MINE_EDGE_LEFT   20
#define MAP_MINE_EDGE_RIGHT  236
#define MAP_MINE_EDGE_TOP    20
#define MAP_MINE_EDGE_BOTTOM 236

/* Base Numbers 1-16 instead of "Magic Numbers" */
#define BASE_0 0
#define BASE_1 1
#define BASE_2 2
#define BASE_3 3
#define BASE_4 4
#define BASE_5 5
#define BASE_6 6
#define BASE_7 7
#define BASE_8 8
#define BASE_9 9
#define BASE_10 10
#define BASE_11 11
#define BASE_12 12
#define BASE_13 13
#define BASE_14 14
#define BASE_15 15
#define BASE_16 16

/* PILLBOX Numbers 1-16 instead of "Magic Numbers" */
#define PILLBOX_0 0
#define PILLBOX_1 1
#define PILLBOX_2 2
#define PILLBOX_3 3
#define PILLBOX_4 4
#define PILLBOX_5 5
#define PILLBOX_6 6
#define PILLBOX_7 7
#define PILLBOX_8 8
#define PILLBOX_9 9
#define PILLBOX_10 10
#define PILLBOX_11 11
#define PILLBOX_12 12
#define PILLBOX_13 13
#define PILLBOX_14 14
#define PILLBOX_15 15
#define PILLBOX_16 16

/* Tank Numbers 1-16 instead of "Magic Numbers" */
#define TANK_0 0
#define TANK_1 1
#define TANK_2 2
#define TANK_3 3
#define TANK_4 4
#define TANK_5 5
#define TANK_6 6
#define TANK_7 7
#define TANK_8 8
#define TANK_9 9
#define TANK_10 10
#define TANK_11 11
#define TANK_12 12
#define TANK_13 13
#define TANK_14 14
#define TANK_15 15
#define TANK_16 16

/* Angular Meausrement stuff */
#define BRADIANS_MAX 256.0
#define DEGREES_MAX 360.0
#define RADIANS_MAX (2.0 * 3.14159)
#define BRADIANS_NORTH 0
#define BRADIANS_EAST 64
#define BRADIANS_SOUTH 128
#define BRADIANS_WEST 192
#define BRADIANS_NNEAST 16
#define BRADIANS_NEAST 32
#define BRADIANS_NEASTE 48
#define BRADIANS_SEASTE 80
#define BRADIANS_SEAST 96
#define BRADIANS_SSEAST 112
#define BRADIANS_SSWEST 144
#define BRADIANS_SWEST 160
#define BRADIANS_SWESTW 176
#define BRADIANS_NWESTW 208
#define BRADIANS_NWEST 224
#define BRADIANS_NNWEST 240
/* The gap between north to north north east to north east etc is 16 Bradians */
#define BRADIANS_GAP 16

/* Maths */
#define RADIAN_TO_DEGREE_FACTOR 57.2957795
#define DEGREE_TO_RADIAN_FACTOR 0.0174532925
#define BRADIAN_TO_RADIAN_FACTOR 0.024544
#define RADIAN_TO_BRADIAN_FACTOR 40.743665

/* Max Tanks in the game (MAX_TANKS) and the player name length
   (PLAYER_NAME_LEN), shared with the log viewer's lv_global.h */
#include "game_limits.h"

/* Largest Value that will fill the WORLD data type */
#define WORLD_MAX 65535

/* Middle of a map square in world units */
#define MAP_SQUARE_MIDDLE 128
/* Was 128 */
/* In pixels */
#define MIDDLE_PIXEL 8

/* Game time is set to -1 if it an untimed game */
#define UNLIMITED_GAME_TIME -1

/* Player Name string lengths (PLAYER_NAME_LEN is in game_limits.h) */
#define PLAYER_NAME_LAST 64

/* These are for the static view when a tank dies.  The static
 * appears at different times depending on how the tank died. */
#define STATIC_ON_TICKS 145
#define STATIC_ON_TICKS_DEEPSEA 195
#define STATIC_ON_TICKS_MINES 145
#define STATIC_ON_TICKS_SHELL 145

/* How did the player's tank die? */
#define LAST_DEATH_BY_DEEPSEA 1
#define LAST_DEATH_BY_SHELL 2
#define LAST_DEATH_BY_MINES 0		/* changed this from 3 to 0 on feb 10, 2009 -- jhood */
/* A script killed the tank outright. Its own value rather than reusing
   MINES, which is 0 and so also reads as "never set". */
#define LAST_DEATH_BY_SCRIPT 3

/* Per-player death-cause tally slots (server-side observation only; nothing
 * here feeds a decision). Kept separate from LAST_DEATH_BY_*, which is a
 * render hint, is not set on every death path (a mine death leaves the
 * previous value in place) and cannot tell a tank's shell from a pill's.
 * DEATH_CAUSE_OTHER is index 0 so a slot nothing tagged reads as "other". */
#define DEATH_CAUSE_OTHER      0
#define DEATH_CAUSE_DROWNED    1
#define DEATH_CAUSE_SHELL_TANK 2
#define DEATH_CAUSE_SHELL_PILL 3
#define DEATH_CAUSE_MINE       4
/* Sub-classification of DEATH_CAUSE_DROWNED, NOT a sixth independent cause:
 * the tank drowned with no shell having come near it, and without having had
 * its boat shot out from under it, in the last TANK_SHELL_NEAR_MEMORY_FRAMES
 * game ticks (one second). A drowning lands in exactly one of DROWNED /
 * DROWNED_UNFORCED, so "all drownings" is the sum of the two and the five
 * *independent* causes (OTHER, DROWNED + DROWNED_UNFORCED, SHELL_TANK,
 * SHELL_PILL, MINE) still add up to the death count. */
#define DEATH_CAUSE_DROWNED_UNFORCED 5
#define DEATH_CAUSE_NUM        6

/* Change the static bitmap displayed every 10 ticks */
#define STATIC_CHANGE_TICKS 10

/* 0xFF is neutral */
#define NEUTRAL 0xFF

/* Everytime something gets hit armour is decreased by this amount */
#define DAMAGE 5

#define M_W_SHIFT_SIZE 8

/* World ↔ map / pixel coordinate shift constants. Lifted from
 * internal/tank.h and internal/shells.h so external renderers
 * (logviewer, mapview, server snapshot, braintest) can interpret
 * world coordinates without pulling internal sim headers. Values
 * mirror the original internal definitions byte-for-byte. */
#define TANK_SHIFT_MAPSIZE   8   /* world>>8 = map square */
#define TANK_SHIFT_RIGHT2    4   /* pixel<<4 = sub-square world units */
#define TANK_SUBTRACT 128        /* half a square in world units: from a tank's centre to its picture's top left; internal/tank.h defines the same */
#define TANK_SHIFT_PIXELSIZE 12  /* world>>12 = pixel position */

/* The builder's frame number for the helicopter. Map renderers outside
 * the sim (the log viewer) test a builder's frame against it. */
#define LGM_HELICOPTER_FRAME 3   /* internal/lgm.h defines the same */

/* Sprite-frame offset for shell explosions. Used by external
 * map renderers to compute the exploding-shell frame from a
 * shell's direction. */
#define SHELL_START_EXPLODE  8

/* Game timing constants. Lifted from internal/game_sim.h so external
 * callers (GUI main loop, logviewer playback, servermain timer) can
 * sync to the tick cadence without pulling the GameSim layout. */
#define GAME_TICK_LENGTH        10
#define GAME_NUMTOTALTICKS_SEC  (1000 / GAME_TICK_LENGTH)
#define GAME_NUMGAMETICKS_SEC   (1000 / 20)

/* Used to bitmask with a key code to see if it's pressed or not */
#define PRESSED 0x80

#endif /* GLOBAL_H */

