/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * imgui_report_player.h - Report, beside Block on another player's row in
 * the in-game players panel and in the lobby's player actions.
 *
 * reportPlayerStart takes what WinBolo.net's report form is filled in with
 * - the player's name and verified badge as shown, the game's server key or
 * address, the map and the time - and opens a small window asking what the
 * problem is: Chat, Voice, Name, Cheating or Other, or Cancel (B and Escape
 * cancel too). A reason opens the form in the browser (a new tab on the web)
 * with the reason chosen, and the window then says so, offering Block when
 * the player is not blocked already. Nothing is blocked unless that button
 * is pressed.
 *
 * The window is an ImGui modal drawn by reportPlayerRender, which each place
 * with a Report button calls once a frame at its window's outer scope.
 */

#ifndef IMGUI_REPORT_PLAYER_H
#define IMGUI_REPORT_PLAYER_H

#include <stdbool.h>
#include <stdint.h>

struct ClientSim;

/* Starts a report of the player in `slot`, named `name` as the row shows
 * it. verifiedShown is whether the row showed the WinBolo.net verified
 * badge. Not for your own tank or a bot: callers offer Report only to other
 * players. */
void reportPlayerStart(struct ClientSim *cs, int slot, const char *name,
                       bool verifiedShown);

/* Draws the report window while one is open, in the ImGui context it was
 * started from. */
void reportPlayerRender(struct ClientSim *cs);

/* True while the report window is open. */
bool reportPlayerIsOpen(void);

/* For a B or Escape handled outside the window's own ImGui context (the
 * game window's close-the-panel keys): true when the window is open, or
 * when that press has just closed it, so the caller leaves it alone. The
 * just-closed answer is given once. */
bool reportPlayerTakeCancel(void);

#endif /* IMGUI_REPORT_PLAYER_H */
