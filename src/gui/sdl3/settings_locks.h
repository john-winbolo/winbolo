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
 * Name:          settings_locks.h
 * Purpose:       Which settings a lobby's Settings panel
 *                greys out, and when the panel may open.
 *
 *   Only a lobby greys anything here. Before a game there is
 *   no server to disagree with, and the panel in a running
 *   game keeps every control live, so both answer "nothing".
 *
 *   A hosted game was started with the Hosting tab's values
 *   and the port mapping boxes, so all of them are held while
 *   its lobby is up. A single player lobby has a server too,
 *   in the same process, but that one opens no port and takes
 *   no uploads: it was started with the map script settings
 *   and the visibility rules alone, and the lobby writes the
 *   visibility rules back to the preferences every frame. The
 *   rest of the tab means nothing to it and stays live.
 *
 *   No drawing and no state, so the unit tests read the same
 *   answers the panel does.
 *********************************************************/

#ifndef SETTINGS_LOCKS_H
#define SETTINGS_LOCKS_H

#include <stdbool.h>

typedef enum {
    SETTINGS_SERVER_LOCK_NONE = 0,  /* everything can be changed */
    SETTINGS_SERVER_LOCK_RULES,     /* map scripts and visibility only */
    SETTINGS_SERVER_LOCK_ALL        /* the whole Hosting tab, UPnP and NAT */
} SettingsServerLock;

/* localServer: the game's server runs in this process. */
static inline SettingsServerLock settingsServerLock(bool inLobby,
                                                    bool localServer,
                                                    bool singlePlayer) {
    if (!inLobby || !localServer) return SETTINGS_SERVER_LOCK_NONE;
    return singlePlayer ? SETTINGS_SERVER_LOCK_RULES : SETTINGS_SERVER_LOCK_ALL;
}

/* Is the player name greyed? signedIn: WinBolo.net gives the name.
   webNetworkGame: the browser client in a game on somebody else's server,
   which refuses a name change from a web player. A spectator has no player
   to rename: the number its client holds is another player's. */
static inline bool settingsNameLocked(bool signedIn, bool webNetworkGame,
                                      bool lobbySpectator) {
    return signedIn || webNetworkGame || lobbySpectator;
}

/* May the lobby's Settings panel open now? Not over another popup, the map
   chooser or the scenario chooser: each of them is already in front of the
   lobby and waiting for an answer. Key Setup is a popup, so a key being
   bound is covered by the first. */
static inline bool settingsLobbyMayOpen(bool popupOpen, bool chooserOpen) {
    return !popupOpen && !chooserOpen;
}

#endif /* SETTINGS_LOCKS_H */
