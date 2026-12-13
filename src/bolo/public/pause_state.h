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
 *Name:          Pause State
 *Filename:      pause_state.h
 *Author:        John Morrison
 *Purpose:
 *  The values that describe the server's bot pause and game
 *  pause, shared by the server that sets them and the
 *  client that is told them.
 *
 *  Every value here travels in CTRL_PAUSE_STATE and is
 *  written to recordings, so a value is never changed or
 *  given a second meaning. A reason is defined here as soon
 *  as its number is chosen, even before any code produces
 *  it, so the number stays the one it was given.
 *********************************************************/

#ifndef PAUSE_STATE_H
#define PAUSE_STATE_H

/* Bits of the pause state. */
#define SIM_PAUSE_FLAG_BOTS 0x01u   /* the bots are paused */
#define SIM_PAUSE_FLAG_GAME 0x02u   /* the whole game is paused */

/* Why a pause is on, or why it ended. */
typedef enum {
    SIM_PAUSE_REASON_NONE          = 0,
    SIM_PAUSE_REASON_MANUAL        = 1,  /* the server console or -cmd-stdin */
    SIM_PAUSE_REASON_NO_HUMANS     = 2,  /* the server waits for a human player */
    /* 3 to 5 are for a player's timeout (serverSimPlayerPause). A pause is
     * always PLAYER; a log_Resume gives the one of the three that ended it. */
    SIM_PAUSE_REASON_PLAYER        = 3,  /* a player's timeout */
    SIM_PAUSE_REASON_TIME_LIMIT    = 4,  /* a player's timeout reached its longest length */
    SIM_PAUSE_REASON_PAUSER_LEFT   = 5,  /* the player who paused left the game */
    SIM_PAUSE_REASON_SINGLE_PLAYER = 6   /* a single player game stopped by its own player */
} SimPauseReason;

/* Who set a pause, where it is not a player slot (0 to MAX_TANKS - 1). A
 * player slot is who for a player's timeout: the pauser, or the player who
 * resumed it. */
#define SIM_PAUSE_WHO_NONE    0xFFu  /* nobody: nothing is paused, or the server did it itself */
#define SIM_PAUSE_WHO_CONSOLE 0xFEu  /* the server console or -cmd-stdin */

/* The most pauses each human player may have in one game: the top of the
 * lobby's Pauses per player setting and of -playerpauses. 0 means players
 * cannot pause. */
#define SIM_PAUSES_PER_PLAYER_MAX 3

/* The Pauses per player a network game starts with: a dedicated server
 * without -playerpauses, and the desktop game's [HOSTING] Pauses Per Player
 * when the prefs have no value. A sim itself starts at 0, so a single
 * player game and the bot-only tools keep players unable to pause. */
#define SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT 2

/* The limits of a player's timeout, in seconds of wall time: they go on
 * while the game is paused. */
#define SIM_TIMEOUT_MAX_SECONDS            120  /* longest player pause; then the countdown starts by itself */
#define SIM_TIMEOUT_OTHERS_RESUME_SECONDS   30  /* before this, only the pauser may resume */
#define SIM_TIMEOUT_COUNTDOWN_SECONDS        3  /* countdown before play starts again */
#define SIM_TIMEOUT_COOLDOWN_SECONDS        60  /* after play starts again, nobody may pause for this long */

#endif /* PAUSE_STATE_H */
