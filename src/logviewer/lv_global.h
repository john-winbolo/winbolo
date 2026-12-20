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
*Name:          Log Viewer globals
*Filename:      lv_global.h
*Purpose:
*  The game's constants and types, through the game's own
*  global.h, and the few names that are the viewer's own.
*********************************************************/

#ifndef LV_GLOBAL_H  /* Double inclusion protection */
#define LV_GLOBAL_H
#define _UNICODE
#define UNICODE

/* The game's constants and types: the terrain, base, pillbox and tank
   numbers, the angles, the map and world sizes, BYTE, bool and the rest. */
#include "global.h"

/* Portable RECT – on non-Windows platforms Windows headers are absent.
   _RECT_DEFINED is the test the game's GUI headers make for their copy. */
#ifndef _WIN32
#ifndef _RECT_DEFINED
#define _RECT_DEFINED
typedef struct { long left, top, right, bottom; } RECT;
#endif
#endif

typedef BYTE Bool;

/* The viewer's allocator (global.c). New and Dispose in a viewer file
   use it rather than the game's emalloc and efree, which global.h
   declares and defines New and Dispose with. */
Generic lv_emalloc(size_t size);
void lv_efree(Generic object);

#undef New
#undef Dispose
#define	New(p)		((p) = lv_emalloc(sizeof(*(p))))
#define	Dispose(p)	(lv_efree(p))

/* Version number */
#define STRVER "1.09"

#define DIALOG_BOX_TITLE "WinBolo Log Viewer"

#define MESSAGE_QUOTES "\""

#define PREFERENCE_FILE "WinBolo.ini"
/* Defines the number of milliseconds in a second */
/* Used for frame rate counting */
#define MILLISECONDS 1000

#define NUM_SECONDS_MINUTE 60

/** Player teams are 0-15 : 16 is neutral */
#define NEUTRAL_TEAM 16

#endif /* LV_GLOBAL_H */
