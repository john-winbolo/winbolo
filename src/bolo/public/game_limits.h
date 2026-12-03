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
*Name:          Game Limits
*Filename:      game_limits.h
*Purpose:
*  The number of tanks a game holds and the length of a
*  player name. The game's global.h and the log viewer's
*  lv_global.h both include this in place of their own
*  copies, so a header that sizes an array by them (the
*  tank and builder lists) means the same on both sides.
*  Defines and nothing else.
*********************************************************/

#ifndef GAME_LIMITS_H
#define GAME_LIMITS_H

/* Max Tanks in the game */
#define MAX_TANKS 16

/* Player name buffer length, the terminator included */
#define PLAYER_NAME_LEN 65

#endif /* GAME_LIMITS_H */
