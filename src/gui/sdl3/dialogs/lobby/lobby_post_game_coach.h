/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lobby_post_game_coach.h — the Post-Game Coach popup opened from the lobby recap
 * (lobby_post_game_coach.cpp).
 *
 * The switch is plain C so gamefront.c can load and save it with the rest of
 * the settings; the rest is the lobby's own.
 */

#ifndef LOBBY_POST_GAME_COACH_H
#define LOBBY_POST_GAME_COACH_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The Settings switch: whether the recap offers a Post-Game Coach. On by default. */
bool lobbyCoachEnabled(void);
void lobbyCoachSetEnabled(bool on);

#ifdef __cplusplus
}

/* Starts working out the coaching for the round whose recording this is, seen
 * from the named player's side. Copies the bytes, so the caller keeps them.
 * Called by the reel as it opens, before the viewer takes the buffer. */
void lobbyCoachFeed(const void *wbv, size_t len, const char *viewerName);

/* Drops the coaching and its worker. The reel calls it as it closes. */
void lobbyCoachReset(void);

/* The recap's "Post-Game Coach" button, drawn only when this round has coaching. A
 * press asks for the popup. */
void lobbyCoachRenderButton(float s);

/* The Post-Game Coach's popup. Called once a frame at the lobby window's own id
 * scope, where the other lobby dialogs are: the button is drawn inside the
 * recap's container, and BeginPopupModal only finds a popup opened at its own
 * scope. */
void lobbyCoachRenderModal(float s);

/* True while the popup is up. The recap's reel plays inside the popup for as
 * long, so lobbyRenderReel leaves its own picture out. */
bool lobbyCoachPopupOpen(void);
#endif

#endif /* LOBBY_POST_GAME_COACH_H */
