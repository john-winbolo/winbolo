/*
 * What a lobby's Settings panel greys out, and when it may open
 * (settings_locks.h), and the lobby's player list following a rename.
 *
 * settings_locks — a hosted game's lobby holds the whole Hosting tab and the
 *     port mapping boxes, a single player lobby the map scripts and visibility
 *     rules only, and a joiner's or spectator's lobby nothing; before a game
 *     and in one nothing is held. The name is held by a WinBolo.net sign-in,
 *     in a browser on somebody else's server and for a lobby's spectator. The
 *     panel opens only with no popup and no chooser in front of the lobby.
 * lobby_slot_follows_rename — CTRL_PLAYER_NAME puts the new name in the
 *     renamed player's lobby slot, the copy the player list is drawn from,
 *     and leaves other slots and an empty slot alone.
 * rename_own_capitals — a player can change only the capitals of their own
 *     name, while the same name again, and another player's name in any
 *     capitals, are refused.
 */

#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "client_sim.h"
#include "client_sim_control.h"
#include "control_event.h"
#include "test_harness.h"

#include "settings_locks.h"

int run_settings_locks(void) {
    /* inLobby, localServer, singlePlayer */
    UT_ASSERT(settingsServerLock(true, true,  false) == SETTINGS_SERVER_LOCK_ALL);
    UT_ASSERT(settingsServerLock(true, true,  true)  == SETTINGS_SERVER_LOCK_RULES);
    UT_ASSERT(settingsServerLock(true, false, false) == SETTINGS_SERVER_LOCK_NONE);

    /* The menu, and a running game of either kind. */
    UT_ASSERT(settingsServerLock(false, false, false) == SETTINGS_SERVER_LOCK_NONE);
    UT_ASSERT(settingsServerLock(false, true,  false) == SETTINGS_SERVER_LOCK_NONE);
    UT_ASSERT(settingsServerLock(false, true,  true)  == SETTINGS_SERVER_LOCK_NONE);

    UT_ASSERT(!settingsNameLocked(false, false, false));
    UT_ASSERT(settingsNameLocked(true,  false, false));
    UT_ASSERT(settingsNameLocked(false, true,  false));
    UT_ASSERT(settingsNameLocked(false, false, true));

    UT_ASSERT(settingsLobbyMayOpen(false, false));
    UT_ASSERT(!settingsLobbyMayOpen(true,  false));
    UT_ASSERT(!settingsLobbyMayOpen(false, true));
    return 0;
}

int run_rename_own_capitals(void) {
    ClientSim *cs = clientSimAlloc();
    ControlEvent evt;
    char name[PLAYER_NAME_LEN];
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    clientSimOnAssignedSlot(cs, 0, "bob", 0, 0);

    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PLAYER_JOIN;
    evt.u.playerJoin.playerNum = 1;
    SDL_strlcpy(evt.u.playerJoin.name, "Alice", sizeof(evt.u.playerJoin.name));
    clientSimApplyControl(cs, &evt);

    SDL_strlcpy(name, "Bob", sizeof(name));
    UT_ASSERT(clientSimSetPlayerName(cs, name));
    clientSimGetPlayerName(cs, name, sizeof(name));
    UT_ASSERT(strcmp(name, "Bob") == 0);

    UT_ASSERT(!clientSimSetPlayerName(cs, name));

    SDL_strlcpy(name, "ALICE", sizeof(name));
    UT_ASSERT(!clientSimSetPlayerName(cs, name));
    clientSimGetPlayerName(cs, name, sizeof(name));
    UT_ASSERT(strcmp(name, "Bob") == 0);

    clientSimDestroy(cs);
    return 0;
}

static void applySlot(ClientSim *cs, BYTE playerNum, const char *name) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_LOBBY_SLOT;
    evt.u.lobbySlot.playerNum      = playerNum;
    evt.u.lobbySlot.slot.connected = true;
    SDL_strlcpy(evt.u.lobbySlot.slot.playerName, name,
                sizeof(evt.u.lobbySlot.slot.playerName));
    clientSimApplyControl(cs, &evt);
}

static void applyRename(ClientSim *cs, BYTE playerNum, const char *name) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PLAYER_NAME;
    evt.u.playerName.playerNum = playerNum;
    SDL_strlcpy(evt.u.playerName.name, name, sizeof(evt.u.playerName.name));
    clientSimApplyControl(cs, &evt);
}

int run_lobby_slot_follows_rename(void) {
    ClientSim *cs = clientSimAlloc();
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    clientSimSetPlayerNum(cs, 0);

    applySlot(cs, 0, "Host");
    applySlot(cs, 1, "Joiner");

    applyRename(cs, 0, "NewHost");
    UT_ASSERT(strcmp(clientSimGetLobbySlot(cs, 0)->playerName, "NewHost") == 0);
    UT_ASSERT(strcmp(clientSimGetLobbySlot(cs, 1)->playerName, "Joiner") == 0);

    applyRename(cs, 1, "NewJoiner");
    UT_ASSERT(strcmp(clientSimGetLobbySlot(cs, 0)->playerName, "NewHost") == 0);
    UT_ASSERT(strcmp(clientSimGetLobbySlot(cs, 1)->playerName, "NewJoiner") == 0);

    applyRename(cs, 2, "Nobody");
    UT_ASSERT(clientSimGetLobbySlot(cs, 2)->playerName[0] == '\0');

    clientSimDestroy(cs);
    return 0;
}
