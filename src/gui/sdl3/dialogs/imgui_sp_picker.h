/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Single Player picker
*Filename:      imgui_sp_picker.h
*Purpose:
*  The screen between the menu's Single Player and the lobby:
*  the game types and scenarios from data/single_player.json,
*  each with its rules, a recording of play and its bot counts.
*  Desktop only (WB_SP_PICKER in sp_modes.h).
*********************************************************/

#ifndef IMGUI_SP_PICKER_H
#define IMGUI_SP_PICKER_H

#include "../sp_modes.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

enum {
    SP_PICKER_BACK  = 0,  /* Back, Escape, B or a quit: to the menu */
    SP_PICKER_START = 1,  /* Play or Lobby settings: *out holds the pick */
    SP_PICKER_SKIP  = 2   /* no modes to offer: go to the lobby as before */
};

typedef struct {
    SpMode mode;
    int    values[SP_BOT_SETTINGS_MAX];  /* the count for each bot setting */
    SpScriptSettings settings;           /* chosen on the script's page */
    bool   play;                         /* Play: start at once */
} SpPickerChoice;

/* Runs the picker until the player leaves it. */
int imguiSpPickerShow(SpPickerChoice *out);

/* Called by the lobby once a frame: carries out spLobbyPlan() in a
   single-player lobby, then clears it. */
void spPickerLobbyFrame(struct ClientSim *cs);

/* Called by the lobby when it closes, however it closes: what is left of
   spLobbyPlan() is dropped, so no later lobby carries it out. */
void spPickerLobbyClosed(void);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_SP_PICKER_H */
