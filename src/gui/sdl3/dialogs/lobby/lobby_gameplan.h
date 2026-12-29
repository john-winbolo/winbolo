/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lobby_gameplan.h — the Game plan popup opened from the lobby recap
 * (lobby_gameplan.cpp).
 *
 * The switch is plain C so gamefront.c can load and save it with the rest of
 * the settings; the rest is the lobby's own.
 */

#ifndef LOBBY_GAMEPLAN_H
#define LOBBY_GAMEPLAN_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The Settings switch: whether the recap offers a Game plan. On by default. */
bool lobbyGamePlanEnabled(void);
void lobbyGamePlanSetEnabled(bool on);

#ifdef __cplusplus
}

/* Starts working out the plan for the round whose recording this is, seen
 * from the named player's side. Copies the bytes, so the caller keeps them.
 * Called by the reel as it opens, before the viewer takes the buffer. */
void lobbyGamePlanFeed(const void *wbv, size_t len, const char *viewerName);

/* Drops the plan and its worker. The reel calls it as it closes. */
void lobbyGamePlanReset(void);

/* The recap's "Game plan" button, drawn only when this round has a plan. A
 * press asks for the popup. */
void lobbyGamePlanRenderButton(float s);

/* The Game plan's popup. Called once a frame at the lobby window's own id
 * scope, where the other lobby dialogs are: the button is drawn inside the
 * recap's container, and BeginPopupModal only finds a popup opened at its own
 * scope. */
void lobbyGamePlanRenderModal(float s);

/* True while the popup is up. The recap's reel plays inside the popup for as
 * long, so lobbyRenderReel leaves its own picture out. */
bool lobbyGamePlanPopupOpen(void);
#endif

#endif /* LOBBY_GAMEPLAN_H */
