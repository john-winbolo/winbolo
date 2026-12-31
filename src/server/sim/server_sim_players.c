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
 *Name:          Server Simulation Player Roster
 *Filename:      server_sim_players.c
 *Author:        John Morrison
 *Purpose:
 *  The player roster — joining and leaving, team and
 *  ready state, the alliance mutators, and the clustered
 *  lobby start each slot reserves while it holds a place.
 *********************************************************/

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "server_sim_shared.h"      /* serverSimSetActive, serverSimResetLobbyToDefaults, publishMapSkipState */
#include "server_sim_internal.h"
#include "server_sim_join.h"        /* the join step-internals, serverSimFindFreeSlot and LocalJoinResult */
#include "server_sim_lifecycle.h"   /* serverSimSetHostSlot, serverSimLobbyCheckAllReady — the leave path's lobby fixups */
#include "playername_validate.h"    /* playerNameValidate — the local-join name check */
#include "playersrejoin.h"          /* playersRejoinAddPlayer, playersRejoinSetAddress, playersRejoinFind, playersRejoinRequest, playersRejoinHeldTeams — the team, pills and bases a rejoiner gets back */
#include "log.h"                    /* logAddEvent — the .wbv join, leave and alliance records */
#include "wire_limits.h"            /* PACKET_MAX_PLAYER_NAME — the rename event's name field */
#include "start_sides.h"            /* startSideBits, startSideEligible, startSideMaskFor — the lobby start pick's side rules */
#include "../../winbolonet/winbolonet_core.h"   /* winbolonetAddEvent — WBN join and alliance tracking */
#include "../../common/wb_log.h"    /* WB_LOG_INFO — the join and leave trace */

void addPlayerInternal(ServerSim *sim, BYTE playerNum, const char *playerName,
                       const char *country, bool wantRejoin) {
    WB_LOG_INFO(WB_LOG_CAT_SERVER,
        "addPlayer slot=%u name='%s' wantRejoin=%d state=%d",
        (unsigned)playerNum,
        playerName ? playerName : "(null)",
        (int)wantRejoin,
        (int)sim->state);
    if (playerNum >= MAX_TANKS) {
        WB_LOG_WARN(WB_LOG_CAT_SERVER,
            "addPlayer rejected: slot=%u >= MAX_TANKS=%d",
            (unsigned)playerNum, (int)MAX_TANKS);
        return;
    }

    /* Clean up any leftover state from a previous player in this slot */
    if (sim->sim.tanks[playerNum] != NULL) {
        tankDestroy(&sim->sim, &sim->sim.tanks[playerNum]);
        sim->sim.tanks[playerNum] = NULL;
    }
    if (sim->sim.lgmen[playerNum] != NULL) {
        lgmDestroy(&sim->sim.lgmen[playerNum]);
        sim->sim.lgmen[playerNum] = NULL;
    }
    sim->inputQueueHead[playerNum] = 0;
    sim->inputQueueTail[playerNum] = 0;
    sim->lastProcessedInput[playerNum] = 0;
    sim->newestInputTick[playerNum] = 0;
    sim->newestDequeuedTick[playerNum] = 0;
    sim->lastInputButtons[playerNum] = 0;
    sim->lastActionAppliedTick[playerNum] = 0;
    sim->pendingHarvestActions[playerNum] = 0;
    sim->pendingHarvestBuildAction[playerNum] = 0;
    sim->pendingHarvestBuildX[playerNum] = 0;
    sim->pendingHarvestBuildY[playerNum] = 0;
    sim->inputBufferFilled[playerNum] = 0;
    sim->inputDryTicks[playerNum] = 0;
    sim->jitterTarget[playerNum] = JITTER_BUFFER_DEFAULT;
    sim->jitterStallCount[playerNum] = 0;
    sim->jitterStarveCount[playerNum] = 0;
    sim->jitterStableTicks[playerNum] = 0;
    sim->statStallTicks[playerNum] = 0;
    sim->statGapFillTicks[playerNum] = 0;
    sim->statDroppedStaleInputs[playerNum] = 0;
    sim->statCatchupTicks[playerNum] = 0;
    sim->statLastRewindTicks[playerNum] = 0;
    sim->lagLogWritten[playerNum] = false;
    /* Nobody arrives mid-order: a seat starts with no shells counted toward
     * a three-shot order. */
    serverSimShotOrderClear(sim, playerNum);
    serverSimKillCreditForget(sim, playerNum);
    /* The seat's lag-compensation records still hold where the last
     * occupant's tank and builder were: nothing writes to them while the
     * seat is empty. A player's shell tests a tank where it was on the
     * shooter's screen, so left in place those frames would be tested as
     * this player's tank until the tick had written over them. Erased, the
     * records say "nothing that old" and the shell test uses where the tank
     * and the builder are now. */
    posHistoryInit(&sim->posHistory[playerNum]);
    posHistoryInit(&sim->lgmPosHistory[playerNum]);

    sim->playerConnected[playerNum] = TRUE;
    /* A seat taken while a round is running starts a stay in that round. */
    serverSimRoundStayOpen(sim, playerNum);
    /* hadPlayersEver is not set here. Bots take their seat through this call
     * too, and at this point a new bot seat is not yet marked as a bot, so
     * setting it here would read every bot as a human player who joined. The
     * empty-server check (serverSimCheckAutoClose) sets it on its next call,
     * when it sees a human player connected. */

    /* Initialize lobby player state. Default-team assignment (Layout A):
     *   slot 0 (host)             → team 1
     *   slot 1 (second joiner)    → team 2
     *   slot 2+ (subsequent)      → smallest existing team (load balance)
     * Bots take whichever team the bot-add path picks (existing logic).
     * Players can self-reassign via the team picker after joining. A person
     * who joins a running round is moved off this team onto a side of their
     * own by serverSimPlaceJoiner, which the human join paths call next. */
    sim->lobbyPlayers[playerNum].ready = FALSE;
    sim->lobbyPlayers[playerNum].isBot = FALSE;
    sim->lobbyPlayers[playerNum].startIdx = 0xFF;
    /* Taking a seat this way is taking it on the field: the unfielded seat
       has its own constructor and never comes through here. */
    sim->lobbyPlayers[playerNum].fielded = TRUE;
    sim->lobbyPlayers[playerNum].keepSeat = FALSE;
    sim->seatBrain[playerNum][0] = '\0';
    scnTableClear(&sim->seatInit[playerNum]);
    sim->soundSquares[playerNum] = false;
    /* A recycled slot must not inherit the previous occupant's ping mutes. */
    sim->pingMuteMask[playerNum] = 0;
    {
        uint8_t defaultTeam = 1;
        if (playerNum == 0) {
            defaultTeam = 1;
        } else if (playerNum == 1) {
            defaultTeam = 2;
        } else {
            /* Smallest in-use team wins. Counts include bots. */
            int counts[16] = {0};
            for (int i = 0; i < MAX_TANKS; i++) {
                if (i == playerNum) continue;
                if (!sim->playerConnected[i]) continue;
                uint8_t t = sim->lobbyPlayers[i].teamNumber;
                if (t > 0 && t < 16) counts[t]++;
            }
            int bestTeam = 1, bestCount = INT_MAX;
            for (int t = 1; t < 16; t++) {
                if (!sim->teams[t].in_use) continue;
                if (counts[t] < bestCount) {
                    bestCount = counts[t];
                    bestTeam  = t;
                }
            }
            defaultTeam = (uint8_t)bestTeam;
        }
        sim->lobbyPlayers[playerNum].teamNumber = defaultTeam;
    }

    /* Reserve a clustered start now the team is known (humans and bots). */
    serverSimAssignLobbyStartOnJoin(sim, playerNum);

    /* Set active sim so routing functions access sim state during tankCreate */
    serverSimSetActive(sim);

    /* Only create tank immediately in running state (no-lobby mode or mid-game join).
     * In lobby state, tanks are created at game start. */
    if (sim->state == serverStateRunning) {
        tankCreate(&sim->sim, &sim->sim.tanks[playerNum]);
        sim->sim.lgmen[playerNum] = lgmCreate(playerNum);
        basesUpdateTimer(&sim->sim, playerNum);
    }

    /* Register player in sim's players struct so message formatting
     * (e.g. "Player captured a base") uses the correct name. */
    if (playerName != NULL) {
        playersSetPlayer(NULL, &sim->sim.plyrs, NEUTRAL, playerNum, (char *)playerName, "XX",
                         0, 0, 0, 0, 0, FALSE, 0, NULL, TRUE);
        /* Apply the country before the log event below reads it back out —
         * the recorded join otherwise carries the "XX" placeholder for the
         * whole round. No-ops on NULL or a malformed code, leaving "XX". */
        setPlayerCountryInternal(sim, playerNum, country);
        {
            char pstr[256];
            int nameLen = (int)strlen(playerName);
            BYTE accountFlags = playersGetAccountFlags(&sim->sim.plyrs, playerNum);
            if (nameLen > 255) nameLen = 255;
            pstr[0] = (char)nameLen;
            memcpy(pstr + 1, playerName, nameLen);
            logAddEvent(log_PlayerJoined, playerNum,
                        sim->sim.plyrs->item[playerNum].location[0],
                        sim->sim.plyrs->item[playerNum].location[1],
                        accountFlags, 0, pstr);
        }
    }

    /* Attempt to restore ownership of pills/bases from a previous session.
     * The team is read first, because the request clears the record;
     * serverSimPlaceJoiner and serverSimRestoreRejoinTeam use it. A record
     * from a player who was signed in to WinBolo.net is not used here,
     * because the name alone does not show that this is the same person.
     * The record stays in the table, so its team number stays held, and
     * serverSimRejoinSignedIn uses it when WinBolo.net confirms the seat
     * under that name. */
    sim->rejoinTeam[playerNum] = 0;
    sim->rejoinAwaitSignIn[playerNum] = false;
    sim->rejoinJoinTeam[playerNum] = 0;
    if (wantRejoin && sim->state == serverStateRunning && playerName != NULL) {
        BYTE team;
        bool signedIn;
        bool found = playersRejoinFind(playerName, &team, &signedIn);
        /* A seat with no record under its name waits too. A signed-in
         * player whose name is held by another player is seated under a
         * temporary name, and takes the name back only when WinBolo.net
         * confirms the seat. serverSimRejoinSignedIn looks for the record
         * again then, under the confirmed name. */
        if (!found || signedIn) {
            sim->rejoinAwaitSignIn[playerNum] = true;
        } else {
            sim->rejoinTeam[playerNum] = team;
            playersRejoinRequest(&sim->sim, (char *)playerName, playerNum, &sim->sim.pb);
        }
    }

    /* Broadcast current skip vote state to the new player — existing votes
     * are preserved since the threshold naturally adjusts with more players. */
    if (sim->lobbyEnabled && sim->state == serverStateLobby && (sim->mapDirCount > 1 || sim->randomMapEnabled)) {
        ControlEvent skipEvt;
        BYTE k;
        memset(&skipEvt, 0, sizeof(skipEvt));
        skipEvt.type = CTRL_MAP_SKIP_STATE;
        for (k = 0; k < MAX_TANKS; k++) {
            skipEvt.u.mapSkipState.votes[k] = sim->mapSkipVotes[k] ? 1 : 0;
        }
        serverSimPublishControl(sim, &skipEvt);
    }

    /* Start this slot's copy of the terrain from the map as it stands now.
     * The join blob the caller sends next is compressed from this copy, so
     * the client and the copy begin the session holding the same tiles; the
     * rejoin ownership restore above has already run, matching the point the
     * blob is taken. */
    serverSimShadowSeed(sim, playerNum);
}

void fillAndPublishPlayerJoin(ServerSim *sim, BYTE playerNum) {
    ControlEvent joinEvt;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    memset(&joinEvt, 0, sizeof(joinEvt));
    serverSimFillPlayerJoinEvent(sim, playerNum, &joinEvt);
    serverSimPublishControl(sim, &joinEvt);
}

void setPlayerCountryInternal(ServerSim *sim, BYTE playerNum, const char *cc) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (cc == NULL) return;
    if (cc[0] == '\0' || cc[1] == '\0' || cc[2] != '\0') return;
    if (!isalpha((unsigned char)cc[0]) || !isalpha((unsigned char)cc[1])) return;
    if (sim->sim.plyrs == NULL) return;
    sim->sim.plyrs->item[playerNum].location[0] = (char)toupper((unsigned char)cc[0]);
    sim->sim.plyrs->item[playerNum].location[1] = (char)toupper((unsigned char)cc[1]);
    sim->sim.plyrs->item[playerNum].location[2] = '\0';
}

void setClientTypeFlagsInternal(ServerSim *sim, BYTE playerNum,
                                uint8_t clientType, uint8_t clientFlags) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    playersSetClientType(&sim->sim.plyrs, playerNum, clientType);
    playersSetClientFlags(&sim->sim.plyrs, playerNum, clientFlags);
}

/* A connected seat other than playerNum that is on the team the rejoiner
   was on when leaving, human or bot, or NEUTRAL when there is none: the
   team is gone, or no team was kept. */
static BYTE rejoinTeammate(const ServerSim *sim, BYTE playerNum) {
    BYTE team = sim->rejoinTeam[playerNum];
    BYTE i;
    if (team == 0 || team >= MAX_TANKS) return NEUTRAL;
    for (i = 0; i < MAX_TANKS; i++) {
        if (i == playerNum || !sim->playerConnected[i]) continue;
        if (sim->lobbyPlayers[i].teamNumber == team) return i;
    }
    return NEUTRAL;
}

static void freeTeamSetUp(ServerSim *sim, BYTE t);

/* True when a connected seat other than playerNum is on team. */
static bool rejoinTeamShared(const ServerSim *sim, BYTE playerNum, BYTE team) {
    BYTE i;
    for (i = 0; i < MAX_TANKS; i++) {
        if (i == playerNum || !sim->playerConnected[i]) continue;
        if (sim->lobbyPlayers[i].teamNumber == team) return true;
    }
    return false;
}

void serverSimPlaceJoiner(ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (!sim->playerConnected[playerNum]) return;
    if (sim->state != serverStateRunning) return;
    /* The seat is connected already, so serverSimFreeTeam counts the team
       addPlayerInternal gave it as held. Take that team off first. */
    sim->lobbyPlayers[playerNum].teamNumber = 0;
    /* A rejoiner whose old team still has a player goes back onto it, by
       serverSimRestoreRejoinTeam once their join is out. Until then they
       are on no team, so no new team is set up only to be left empty. A
       rejoiner whose old team has nobody on it goes straight back onto
       it: the rejoin record held the number, so nobody else was given
       it. */
    if (rejoinTeammate(sim, playerNum) == NEUTRAL) {
        BYTE oldTeam = sim->rejoinTeam[playerNum];
        sim->rejoinTeam[playerNum] = 0;
        if (oldTeam > 0 && oldTeam < MAX_TANKS) {
            freeTeamSetUp(sim, oldTeam);
            sim->lobbyPlayers[playerNum].teamNumber = oldTeam;
        } else {
            sim->lobbyPlayers[playerNum].teamNumber = serverSimFreeTeam(sim);
        }
    }
    sim->rejoinJoinTeam[playerNum] = sim->lobbyPlayers[playerNum].teamNumber;
    serverSimPublishLobbySlot(sim, playerNum);
}

void serverSimRestoreRejoinTeam(ServerSim *sim, BYTE playerNum) {
    BYTE mate;
    BYTE team;
    BYTE joinTeam;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    /* A seat that waits for WinBolo.net stays as it is.
       serverSimRejoinSignedIn calls this again when the check succeeds. */
    if (sim->rejoinAwaitSignIn[playerNum]) return;
    joinTeam = sim->rejoinJoinTeam[playerNum];
    sim->rejoinJoinTeam[playerNum] = 0;
    /* Only a seat that is still on the team the join gave it. That is 0
       for a seat serverSimPlaceJoiner left waiting for its old team, and
       a team of its own for a seat that waited for WinBolo.net. A script
       that moved the seat in on_player_join has the last word. A seat
       that another seat has joined on its own team is left as it is. */
    if (sim->rejoinTeam[playerNum] == 0 || !sim->playerConnected[playerNum] ||
        sim->state != serverStateRunning ||
        sim->lobbyPlayers[playerNum].teamNumber != joinTeam ||
        (joinTeam != 0 && rejoinTeamShared(sim, playerNum, joinTeam))) {
        sim->rejoinTeam[playerNum] = 0;
        return;
    }
    team = sim->rejoinTeam[playerNum];
    mate = rejoinTeammate(sim, playerNum);
    sim->rejoinTeam[playerNum] = 0;
    if (mate == NEUTRAL) {
        /* Nobody is on the old team, and nobody else was given its number
           while a rejoin record held it: the seat goes back onto it,
           alone. */
        freeTeamSetUp(sim, team);
        sim->lobbyPlayers[playerNum].teamNumber = team;
        if (joinTeam == 0) {
            serverSimPublishLobbySlot(sim, playerNum);
        } else {
            serverSimSeatTeamChanged(sim, playerNum, joinTeam);
        }
        return;
    }
    if (!serverSimScenarioAllowsAlliance(sim, playerNum, mate)) {
        /* The rules refuse the alliance. A seat on no team gets a side of
           its own, as any other joiner gets. A seat on a team of its own
           stays on it. */
        if (sim->lobbyPlayers[playerNum].teamNumber == 0) {
            sim->lobbyPlayers[playerNum].teamNumber = serverSimFreeTeam(sim);
            serverSimPublishLobbySlot(sim, playerNum);
        }
        return;
    }
    /* The way back onto the team is the alliance accept a player's own
       request takes: it moves the seat onto the team, rewrites the
       alliance table, tells every client and writes the round log. */
    serverSimAcceptAlliance(sim, mate, playerNum);
}

void serverSimRejoinSignedIn(ServerSim *sim, BYTE playerNum) {
    char name[PLAYER_NAME_LEN];
    BYTE team;
    bool signedIn;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (!sim->rejoinAwaitSignIn[playerNum]) return;
    sim->rejoinAwaitSignIn[playerNum] = false;
    if (!sim->playerConnected[playerNum] ||
        sim->state != serverStateRunning) {
        return;
    }
    /* The record must be under the name WinBolo.net has just confirmed,
       and it must be from a player who was signed in. A record that has
       timed out gives nothing back. */
    playersGetPlayerName(&sim->sim.plyrs, playerNum, name, sizeof(name),
                         TRUE);
    if (!playersRejoinFind(name, &team, &signedIn) || !signedIn) return;
    sim->rejoinTeam[playerNum] = team;
    playersRejoinRequest(&sim->sim, name, playerNum, &sim->sim.pb);
    serverSimRestoreRejoinTeam(sim, playerNum);
}

void serverSimSetRejoinAddress(ServerSim *sim, BYTE playerNum, const BoloAddr *addr) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (addr != NULL) {
        sim->rejoinAddr[playerNum] = *addr;
    } else {
        boloAddrClear(&sim->rejoinAddr[playerNum]);
    }
}

void serverSimSetRejoinWeb(ServerSim *sim, BYTE playerNum, bool web) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    sim->rejoinWeb[playerNum] = web;
}

void serverSimAddPlayer(ServerSim *sim, BYTE playerNum, const char *playerName, bool wantRejoin) {
    addPlayerInternal(sim, playerNum, playerName, NULL, wantRejoin);
    serverSimPlaceJoiner(sim, playerNum);
    fillAndPublishPlayerJoin(sim, playerNum);
    serverSimRestoreRejoinTeam(sim, playerNum);
}

void serverSimSetPlayerCountry(ServerSim *sim, BYTE playerNum, const char *cc) {
    setPlayerCountryInternal(sim, playerNum, cc);
    fillAndPublishPlayerJoin(sim, playerNum);
}

int serverSimFindFreeSlot(ServerSim *sim, bool forBot) {
    int  i;
    BYTE limit;
    if (sim == NULL) return -1;
    /* Every cap counts people. The operator's -maxplayers, a scenario's
       max_players and a scenario policy's answer are all how many humans a
       round is meant for; a scenario may hold the round to fewer than the
       operator configured and never widens it, so each binds and the tightest
       one wins. A bot seats anywhere below MAX_TANKS whichever way it arrives
       — a host's Add Bot, a scripted spawn, a lobby add — so a six-human map
       keeps its ten bot seats. */
    limit = (BYTE)MAX_TANKS;
    if (!forBot && sim->maxPlayers > 0) {
        limit = sim->maxPlayers;
    }
    if (!forBot && sim->scenarioLobbyValid &&
        sim->scenarioLobby.maxPlayers > 0 &&
        sim->scenarioLobby.maxPlayers < limit) {
        limit = sim->scenarioLobby.maxPlayers;
    }
    if (!forBot && sim->scenarioPolicy != NULL &&
        sim->scenarioPolicy->maxPlayers != NULL) {
        int cap;
        serverSimScenarioPolicyEnter(sim);
        cap = sim->scenarioPolicy->maxPlayers(sim->scenarioPolicy->ctx);
        serverSimScenarioPolicyLeave(sim);
        if (cap > 0 && cap < (int)limit) {
            limit = (BYTE)cap;
        }
    }
    /* Is there room for another person? A headcount, asked before any slot is
       looked at, because the cap is on how many people are in the round and
       not on where in the roster they sit. A bot in a low slot is not a
       person and takes nobody's place: an unfielded seat counts as a bot
       here, which is what the roster-level test answers. */
    if (!forBot && serverSimGetNumHumans(sim) >= limit) {
        return -1;
    }

    /* And which slot: the first one nobody is in. */
    for (i = 0; i < MAX_TANKS; i++) {
        if (!sim->playerConnected[i] && !botManagerIsBot(sim, (BYTE)i)) {
            return i;
        }
    }
    return -1;
}

/* A dedicated server seats its bots before anybody arrives, so the slot the
   host role starts in — slot 0, at creation and again at every round reset —
   is a bot, and nobody in the lobby can change a setting. -firstjoinhost hands
   the role to the first person through the door instead: the role is going
   spare when the slot holding it holds a bot or holds nobody, and a connected
   person there keeps it, so a later joiner never takes it off the first. Bots
   never host, which is why only the human join paths call this. The setter
   publishes the lobby settings, so clients already in the lobby are told the
   new slot and the joiner reads it out of its subscriber replay. */
void serverSimPromoteHostOnJoin(ServerSim *sim, BYTE playerNum) {
    BYTE host;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (!sim->firstJoinerBecomesHost) return;
    if (serverSimIsBot(sim, playerNum)) return;
    host = sim->hostSlot;
    if (host < MAX_TANKS && sim->playerConnected[host] &&
        !serverSimIsBot(sim, host)) {
        return;
    }
    serverSimSetHostSlot(sim, playerNum);
}

LocalJoinResult serverSimLocalJoin(ServerSim *sim,
                                   const char *playerName,
                                   const char *fallbackCountry,
                                   uint8_t clientType,
                                   uint8_t clientFlags,
                                   BYTE *outSlot) {
    char validatedName[PLAYER_NAME_LEN];
    int  slot;
    const char *country;

    if (sim == NULL || playerName == NULL || outSlot == NULL) {
        return LOCAL_JOIN_INVALID_INPUT;
    }

    if (!playerNameValidate(playerName, validatedName, sizeof(validatedName), NULL)) {
        return LOCAL_JOIN_INVALID_NAME;
    }

    /* Mirror the UDP-side game-lock predicate (transport_udp_server.c). The
     * lobby gate is the only one we can replicate locally; the UDP-only
     * gameLocked flag has no local-join analogue. */
    if (!serverSimIsAcceptingJoins(sim)) {
        return LOCAL_JOIN_GAME_LOCKED;
    }

    slot = serverSimFindFreeSlot(sim, false);
    if (slot < 0) {
        return LOCAL_JOIN_SLOT_FULL;
    }

    country = (fallbackCountry != NULL) ? fallbackCountry : "";

    addPlayerInternal(sim, (BYTE)slot, validatedName, country, false);
    setClientTypeFlagsInternal(sim, (BYTE)slot, clientType, clientFlags);
    serverSimPlaceJoiner(sim, (BYTE)slot);
    fillAndPublishPlayerJoin(sim, (BYTE)slot);
    serverSimPromoteHostOnJoin(sim, (BYTE)slot);

    {
        char serverKey[WINBOLONET_KEY_LEN];
        serverKey[0] = '\0';
        if (winbolonetIsRunning()) {
            winboloNetGetServerKey(serverKey);
            if (serverKey[0] != '\0') {
                winbolonetAddEvent(WINBOLO_NET_EVENT_PLAYER_JOIN, TRUE,
                                   (BYTE)slot, WINBOLO_NET_NO_PLAYER,
                                   botManagerIsBot(sim, (BYTE)slot), FALSE);
            }
        }
    }

    *outSlot = (BYTE)slot;
    return LOCAL_JOIN_OK;
}

void serverSimRemovePlayer(ServerSim *sim, BYTE playerNum) {
    bool wasBot;
    if (playerNum >= MAX_TANKS) return;
    /* The next occupant of this seat has not had its mode picked by anyone. */
    sim->botModeSetByHand &= (uint16_t)~(1u << playerNum);
    /* Nor told the server what language they read. */
    sim->playerLang[playerNum][0] = '\0';
    sim->playerInput[playerNum] = SERVER_PLAYER_INPUT_KEYBOARD;
    /* Nor finished a tutorial. */
    sim->tutorialDoneSeats &= (uint16_t)~(1u << playerNum);
    /* Captured before any teardown so the last-human-left reset below can
     * tell a human departure from a bot one. Bot removals run through this
     * same path (botManagerRemoveBot), and the reset itself removes bots —
     * gating on a human leaver keeps that from re-entering. */
    /* serverSimIsBot rather than botManagerIsBot: a seat held for a bot
     * that was never fielded has no pool entry and is a bot seat all the
     * same. The removingBotSlot fallback covers the other direction —
     * botManagerRemoveBot deactivates the context BEFORE calling in here
     * (so re-entrant walkers can't see a half-torn-down bot), and without
     * the flag a departing fielded bot would read as a human and trip the
     * last-human-left lobby reset on every bot removal. */
    wasBot = serverSimIsBot(sim, playerNum) ||
             sim->botMgr.removingBotSlot == (BYTE)(playerNum + 1);
    {
        char nm[PLAYER_NAME_LEN];
        playersGetPlayerName(&sim->sim.plyrs, playerNum, nm, sizeof(nm), TRUE);
        WB_LOG_INFO(WB_LOG_CAT_SERVER,
            "removePlayer slot=%u name='%s' state=%d",
            (unsigned)playerNum, nm, (int)sim->state);
    }
    logAddEvent(log_PlayerLeaving, playerNum, 0, 0, 0, 0, NULL);
    logAddEvent(log_PlayerQuit, playerNum, 0, 0, 0, 0, NULL);

    /* Publish before clearing the slot — the filler reads the player's
     * name and country out of sim->sim.plyrs->item[playerNum], which is
     * still valid here and gets zeroed later in this function. */
    {
        ControlEvent leaveEvt;
        memset(&leaveEvt, 0, sizeof(leaveEvt));
        serverSimFillPlayerLeaveEvent(sim, playerNum, &leaveEvt);
        serverSimPublishControl(sim, &leaveEvt);
    }

    /* The pauses this player used go with them, and a pause of the game
     * they have on ends with them: its countdown starts now. Before the
     * slot is cleared, so the console line can still name them. */
    serverSimPauseNotePlayerLeft(sim, playerNum);

    /* The requests this player made and the ones made to them go with
     * them, so whoever takes the seat next cannot be allied by an accept
     * of a request they never made. */
    {
        BYTE k;
        sim->allianceAskedBy[playerNum] = 0;
        for (k = 0; k < MAX_TANKS; k++) {
            sim->allianceAskedBy[k] &= (uint16_t)~(1u << playerNum);
        }
    }

    /* Freeze this slot's identity before the roster entry is torn down: the
     * attribution track's identity table is otherwise only filled at game over,
     * which would leave a mid-round leaver nameless in the finished log. */
    {
        AttrSlotIdentity *id = &sim->trackIdentity[playerNum];
        /* Read the full-length name first; id->name is the shorter
         * wire-sized field, so the copy into it truncates. */
        char nameBuf[PLAYER_NAME_LEN];
        memset(id, 0, sizeof(*id));
        id->isBot = wasBot ? 1 : 0;
        id->team  = sim->lobbyPlayers[playerNum].teamNumber;
        playersGetPlayerName(&sim->sim.plyrs, playerNum, nameBuf,
                             sizeof(nameBuf), TRUE);
        snprintf(id->name, sizeof(id->name), "%s", nameBuf);
    }
    /* And end the player's stay in the round, for the same reason: the
     * round's result names everyone who was in it, and the name and the
     * team are cleared below. */
    serverSimRoundStayClose(sim, playerNum, wasBot);

    sim->playerConnected[playerNum] = FALSE;
    /* Drop any bot-config event still queued for this slot: the bot is gone,
     * and whoever takes the slot next resolves and queues its own. */
    sim->botConfigPublishPending &= (uint16_t)~(1u << playerNum);
    /* Stop this slot's base restock cycle. serverSimAddPlayer arms it with
     * basesUpdateTimer on a mid-game join and basesUpdate treats every timer
     * that is not the off sentinel as a live cycle, each one restocking every
     * base on the map. Left armed, a player who leaves goes on speeding the
     * bases up for everyone still playing. */
    basesRemoveTimer(&sim->sim, (int)playerNum);
    /* The drops below can change terrain: on a map with no free square the
     * search clears one for a pill (pillsDropSpiralFind). A quit, kick or
     * timeout reaches here during packet receive, between ticks, where no
     * map-change callback is installed, so the change would reach the
     * server's map and the recording but no client, and no client's shadow
     * map either, so no resync would put it right. Between ticks of a running
     * round the change is kept for the next frame (simMapChangePendingCallback);
     * an event put in mapEvents now would be cleared before it is sent. A bot
     * removed from inside a tick already has the tick's callback, which is
     * kept. Both the callback and the active sim go back to what they were. */
    MapChangeCallback prevMapCb = mapGetChangeCallback();
    ServerSim *prevActive = serverSimGetActive();
    serverSimSetActive(sim);
    if (prevMapCb == NULL && sim->state == serverStateRunning) {
        mapSetChangeCallback(simMapChangePendingCallback);
    }
    if (sim->sim.tanks[playerNum] != NULL) {
        tankDestroy(&sim->sim, &sim->sim.tanks[playerNum]);
        sim->sim.tanks[playerNum] = NULL;
    }
    if (sim->sim.lgmen[playerNum] != NULL) {
        /* Put down the pillbox he was carrying before he goes. tankDestroy
         * above drops the tank's own cargo, but a pillbox handed to the man
         * has already left that list — it exists only in his hands, and
         * deleting him without this loses it for the rest of the round: the
         * record stays marked as carried, so it is neither on the map nor
         * anyone's to pick up. Ahead of the pill ownership migration below,
         * so the one he leaves behind passes to an ally with the rest. */
        lgmDropCarriedPill(&sim->sim, &sim->sim.lgmen[playerNum]);
        lgmDestroy(&sim->sim.lgmen[playerNum]);
        sim->sim.lgmen[playerNum] = NULL;
    }
    mapSetChangeCallback(prevMapCb);
    serverSimSetActive(prevActive);
    sim->inputQueueHead[playerNum] = 0;
    sim->inputQueueTail[playerNum] = 0;
    sim->lastProcessedInput[playerNum] = 0;
    sim->newestInputTick[playerNum] = 0;
    sim->newestDequeuedTick[playerNum] = 0;
    sim->lastInputButtons[playerNum] = 0;
    sim->lastActionAppliedTick[playerNum] = 0;
    sim->pendingHarvestActions[playerNum] = 0;
    sim->pendingHarvestBuildAction[playerNum] = 0;
    sim->pendingHarvestBuildX[playerNum] = 0;
    sim->pendingHarvestBuildY[playerNum] = 0;
    sim->playerPing[playerNum] = 0;
    sim->lagCompPingMs[playerNum] = 0;
    sim->inputBufferFilled[playerNum] = 0;
    sim->inputDryTicks[playerNum] = 0;
    sim->jitterTarget[playerNum] = JITTER_BUFFER_DEFAULT;
    sim->jitterStallCount[playerNum] = 0;
    sim->jitterStarveCount[playerNum] = 0;
    sim->jitterStableTicks[playerNum] = 0;
    sim->statStallTicks[playerNum] = 0;
    sim->statGapFillTicks[playerNum] = 0;
    sim->statDroppedStaleInputs[playerNum] = 0;
    sim->statCatchupTicks[playerNum] = 0;
    sim->statLastRewindTicks[playerNum] = 0;
    sim->lagLogWritten[playerNum] = false;
    /* The shells this slot had in flight toward a three-shot order go with
     * it, so whoever sits here next starts its count from nothing. */
    serverSimShotOrderClear(sim, playerNum);
    /* And the hits it dealt and took, so whoever sits here next is not
     * credited with a drowning they had no part in. */
    serverSimKillCreditForget(sim, playerNum);

    /* Post-game stats: a mid-round leaver is dropped from the round summary as
     * if never present. Zero this slot's accumulator row, clear every other
     * slot's matrix cells that reference this slot (the column), and prune the
     * notable-event timeline of entries involving this slot. Other players'
     * aggregate counters are intentionally left as-is — only the leaver's own
     * stats and direct references to them are removed. Mine cells laid by this
     * slot are released so a later detonation isn't credited to a gone player. */
    {
        BYTE s;
        memset(&sim->roundStats[playerNum], 0, sizeof(sim->roundStats[playerNum]));
        for (s = 0; s < MAX_TANKS; s++) {
            sim->roundStats[s].killsOf[playerNum]  = 0;
            sim->roundStats[s].killedBy[playerNum] = 0;
        }
        minesClearOwner(&sim->sim.mns, playerNum);
        {
            uint16_t r, w = 0;
            for (r = 0; r < sim->notableEventCount; r++) {
                const NotableEvent *ne = &sim->notableEvents[r];
                if (ne->actorA == playerNum || ne->actorB == playerNum) continue;
                if (w != r) sim->notableEvents[w] = *ne;
                w++;
            }
            sim->notableEventCount = w;
        }
    }

    /* Record ownership and team for rejoin before migration changes it. A
     * person who leaves a running round is always recorded, so one who owns
     * no pill or base still gets their team back. Bots never rejoin. */
    {
        char pName[PLAYER_NAME_LEN];
        PlayerBitMap pillBits = 0, baseBits = 0;
        BYTE numPills = pillsGetNumPills(&sim->sim.pb);
        BYTE numBases = basesGetNumBases(&sim->sim.bs);
        BYTE i;
        playersGetPlayerName(&sim->sim.plyrs, playerNum, pName, sizeof(pName),
                             TRUE);
        for (i = 1; i <= numPills; i++) {
            if (pillsGetPillOwner(&sim->sim.pb, i) == playerNum) {
                pillBits |= (1u << (i - 1));
            }
        }
        for (i = 1; i <= numBases; i++) {
            if (basesGetBaseOwner(&sim->sim.bs, i) == playerNum) {
                baseBits |= (1u << (i - 1));
            }
        }
        {
            BYTE team = 0;
            /* Whether WinBolo.net has confirmed the leaver's name. A
               rejoiner under the name of a signed-in leaver gets the
               record back only when WinBolo.net confirms them too. */
            bool signedIn =
                (playersGetClientFlags(&sim->sim.plyrs, playerNum) &
                 PLAYER_FLAG_WBN_VERIFIED) != 0;
            /* A web player's address is its relay's, so the record must
               never be matched by address. */
            bool wasWeb =
                playersGetClientType(&sim->sim.plyrs, playerNum) ==
                    CLIENT_TYPE_WEB ||
                sim->rejoinWeb[playerNum];
            if (!wasBot && sim->state == serverStateRunning) {
                team = sim->lobbyPlayers[playerNum].teamNumber;
            }
            if (pName[0] != '\0' &&
                (pillBits != 0 || baseBits != 0 || team != 0)) {
                playersRejoinAddPlayer(pName, pillBits, baseBits, team,
                                       signedIn);
                playersRejoinSetAddress(pName, signedIn,
                                        &sim->rejoinAddr[playerNum], wasWeb);
            }
        }
    }
    /* A rejoin that still waits for WinBolo.net ends with the seat. */
    sim->rejoinTeam[playerNum] = 0;
    sim->rejoinAwaitSignIn[playerNum] = false;
    sim->rejoinJoinTeam[playerNum] = 0;
    boloAddrClear(&sim->rejoinAddr[playerNum]);
    sim->rejoinWeb[playerNum] = false;

    /* Migrate or neutralize pillboxes owned by the leaving player */
    {
        BYTE numPills = pillsGetNumPills(&sim->sim.pb);
        BYTE i;
        for (i = 1; i <= numPills; i++) {
            if (pillsGetPillOwner(&sim->sim.pb, i) == playerNum) {
                /* Look for a connected allied player to inherit */
                BYTE newOwner = NEUTRAL;
                BYTE k;
                for (k = 0; k < MAX_TANKS; k++) {
                    if (k != playerNum && sim->playerConnected[k] && playersIsAllie(&sim->sim.plyrs, playerNum, k)) {
                        newOwner = k;
                        break;
                    }
                }
                pillsSetPillOwner(&sim->sim, &sim->sim.pb, i, newOwner, TRUE);
            }
        }
    }

    /* Migrate or neutralize bases owned by the leaving player */
    {
        BYTE numBases = basesGetNumBases(&sim->sim.bs);
        BYTE i;
        for (i = 1; i <= numBases; i++) {
            if (basesGetBaseOwner(&sim->sim.bs, i) == playerNum) {
                BYTE newOwner = NEUTRAL;
                BYTE k;
                for (k = 0; k < MAX_TANKS; k++) {
                    if (k != playerNum && sim->playerConnected[k] && playersIsAllie(&sim->sim.plyrs, playerNum, k)) {
                        newOwner = k;
                        break;
                    }
                }
                basesSetBaseOwner(&sim->sim, i, newOwner, TRUE, TRUE);
            }
        }
    }

    /* Drop the leaving slot from every alliance bitmap — its own, and
     * every other slot's reference to it. Without this, a new player
     * taking the vacated slot is silently inherited as an ally by the
     * old team (because other slots still have the bit set), and the
     * round-end team-carry-forward at serverSimResetGameAndReturnToLobby
     * walks playersIsAllie and propagates the stale grouping into next-
     * round teamNumber. Done after pill/base migration above, which
     * needs the still-intact alliance info to pick an heir. */
    playersLeaveAlliance(&sim->sim, &sim->sim.plyrs, NEUTRAL, playerNum, TRUE);
    {
        ControlEvent allyLeaveEvt;
        memset(&allyLeaveEvt, 0, sizeof(allyLeaveEvt));
        allyLeaveEvt.type = CTRL_ALLIANCE_LEAVE;
        allyLeaveEvt.u.allianceLeave.playerNum = playerNum;
        /* Nobody asked for this one — it falls out of the departure — so it
           is put to the policy with no actor. */
        allyLeaveEvt.u.allianceLeave.quiet =
            serverSimAnnounce(sim, ANNOUNCE_KIND_ALLIANCE, playerNum, NEUTRAL)
                ? 0 : 1;
        serverSimPublishControl(sim, &allyLeaveEvt);
    }

    /* Force immediate full sync so clients see ownership changes right away */
    memset(sim->lastFullSyncTick, 0, sizeof(sim->lastFullSyncTick));

    /* Drop the departing slot's view state: the decay clocks it owns as a
     * viewer, every other slot's clock for it as a target, the view it
     * reported, and the last position its own view was anchored to. Anyone
     * who was viewing through the leaver's tank goes back to their own. */
    {
        BYTE k;
        memset(sim->pillNearTick[playerNum], 0, sizeof(sim->pillNearTick[playerNum]));
        memset(sim->baseNearTick[playerNum], 0, sizeof(sim->baseNearTick[playerNum]));
        memset(sim->allyNearTick[playerNum], 0, sizeof(sim->allyNearTick[playerNum]));
        sim->viewKind[playerNum]   = VIEW_KIND_TANK;
        sim->viewTarget[playerNum] = 0;
        for (k = 0; k < MAX_TANKS; k++) {
            sim->allyNearTick[k][playerNum] = 0;
            if (sim->viewKind[k] == VIEW_KIND_ALLY &&
                sim->viewTarget[k] == playerNum) {
                sim->viewKind[k]   = VIEW_KIND_TANK;
                sim->viewTarget[k] = 0;
            }
        }
    }
    sim->lastTankMX[playerNum] = 0;
    sim->lastTankMY[playerNum] = 0;
    sim->lastTankValid[playerNum] = false;

    /* Clear lobby state */
    sim->lobbyPlayers[playerNum].teamNumber = 0;
    sim->lobbyPlayers[playerNum].ready = FALSE;
    sim->lobbyPlayers[playerNum].isBot = FALSE;
    sim->lobbyPlayers[playerNum].startIdx = 0xFF;
    /* Taking a seat this way is taking it on the field: the unfielded seat
       has its own constructor and never comes through here. */
    sim->lobbyPlayers[playerNum].fielded = TRUE;
    sim->lobbyPlayers[playerNum].keepSeat = FALSE;
    sim->seatBrain[playerNum][0] = '\0';
    scnTableClear(&sim->seatInit[playerNum]);
    sim->mapSkipVotes[playerNum] = false;
    sim->soundSquares[playerNum] = false;
    /* Smart-ping mutes, both directions, exactly as a voice mute is swept on
     * leave (udp_server_admin.c): clear the leaver's own row, and clear the
     * leaver's bit out of every other slot's row so a recycled slot's next
     * occupant is not silenced by a ping mute it never earned. */
    sim->pingMuteMask[playerNum] = 0;
    {
        const PlayerBitMap leaving = ~((PlayerBitMap)1u << playerNum);
        int muter;
        for (muter = 0; muter < MAX_TANKS; muter++) {
            sim->pingMuteMask[muter] &= leaving;
        }
    }
    serverSimForgetBotOrders(sim, playerNum);

    /* The leaver's start is free again: re-pick every slot still without
     * one, humans before bots, and publish the slots that move. No-op
     * outside lobby state. */
    serverSimBackfillLobbyStarts(sim);

    /* Check if disconnect pushes skip votes over threshold */
    if (sim->lobbyEnabled && sim->state == serverStateLobby && (sim->mapDirCount > 1 || sim->randomMapEnabled)) {
        int voteCount = 0;
        int connectedHumans = 0;
        BYTE k;
        for (k = 0; k < MAX_TANKS; k++) {
            if (!sim->playerConnected[k] || sim->lobbyPlayers[k].isBot) continue;
            connectedHumans++;
            if (sim->mapSkipVotes[k]) voteCount++;
        }
        if (connectedHumans > 0 && voteCount * 2 > connectedHumans) {
            WB_LOG_INFO(WB_LOG_CAT_SERVER, "Map skip: disconnect pushed votes over threshold (%d/%d), skipping map", voteCount, connectedHumans);
            if (sim->randomMapEnabled) {
                serverSimRandomMapRegenerate(sim);
            } else {
                serverSimMapDirPickRandom(sim);
            }
            serverSimMapSkipVotesReset(sim);
            publishMapSkipState(sim);
            serverSimWbnLobbyUpdate(sim, FALSE);
        }
    }

    /* If in countdown and someone disconnects, revert to lobby. Route
     * through serverSimAbortCountdown rather than mutating state inline
     * so the CTRL_GAME_PHASE_LOBBY publish fires — without it, remote
     * clients' netStat stays at netLobbyCountdown and their overlay
     * doesn't clear. The disconnect path through serverDisconnectClient
     * already aborts via lobbyAutoUnreadyOnChange, so this site is a
     * no-op there (state is already Lobby); it carries the abort for
     * the non-UDP callers — bot removal and local-transport
     * disconnect via client_net.c — that don't share that path. */
    if (sim->lobbyEnabled && sim->state == serverStateCountdown) {
        serverSimAbortCountdown(sim);
        logAddEvent(log_CountdownCancel, 0, 0, 0, 0, 0, NULL);
        serverSimConsoleMessage("Countdown cancelled — player disconnected.");
    }

    /* Re-check all-ready after disconnect (may need to re-trigger or cancel) */
    if (sim->lobbyEnabled && sim->state == serverStateLobby) {
        serverSimLobbyCheckAllReady(sim);
    }

    /* Notify clients that this player left */
    {
        GameEvent ev;
        ev.type = EVENT_PLAYER_LEAVE;
        memset(ev.data, 0, sizeof(ev.data));
        ev.data[0] = playerNum;
        serverSimAddEvent(sim, &ev);
    }

    /* Player composition changed — any pending balance proposal is now
     * sized against a stale roster. Dismiss and broadcast the cleared
     * state so balanceProposalActive flips back to false on every
     * subscriber. */
    if (serverSimGetBalanceProposal(sim)->pending) {
        ControlEvent evt;
        serverSimClearBalanceProposal(sim);
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_BALANCE_PROPOSAL;
        serverSimPublishControl(sim, &evt);
    }

    /* Clear the players-struct identity for the vacated slot. Done last,
     * after every read above that needs the departing player's name /
     * alliances (CTRL_PLAYER_LEAVE fill, rejoin-ownership record, ally
     * migration). Without this the slot stays inUse with the old name and
     * the join sync-replay's inUse-gated CTRL_PLAYER_JOIN loop re-announces
     * the departed player or bot to every new client as a frozen phantom —
     * it never receives snapshot updates, which gate on playerConnected.
     * This is the identity teardown serverSimResetGameWorld's comment
     * already delegates to the leave path. */
    playersClearSlot(&sim->sim.plyrs, playerNum);

    /* If the departing slot was the host, hand the role to the lowest-
     * numbered connected human. Bots can never host; if no humans remain,
     * fall back to slot 0. The setter publishes the lobby settings. */
    if (playerNum == sim->hostSlot) {
        BYTE next = 0;
        for (BYTE i = 0; i < MAX_TANKS; i++) {
            if (sim->playerConnected[i] && !serverSimIsBot(sim, i)) {
                next = i;
                break;
            }
        }
        serverSimSetHostSlot(sim, next);
    }

    /* Last human out of the lobby — wipe the slate so the next joiner gets
     * a fresh lobby: drop any bots, restore the operator's startup settings,
     * and unlock. Gated on a human leaver (bots removed here don't recurse)
     * and on the lobby state (running-game departures are handled by the
     * return-to-lobby / empty-reset paths). */
    if (!wasBot && sim->lobbyEnabled && sim->state == serverStateLobby &&
        serverSimGetNumHumans(sim) == 0) {
        serverSimResetLobbyToDefaults(sim);
    }
}

void serverSimSetTeamBatch(ServerSim *sim, BYTE playerNum, BYTE teamNumber) {
    if (playerNum >= MAX_TANKS) {
        return;
    }
    if (teamNumber >= MAX_TANKS) {
        teamNumber = 1;
    }
    sim->lobbyPlayers[playerNum].teamNumber = teamNumber;
}

void serverSimSetTeam(ServerSim *sim, BYTE playerNum, BYTE teamNumber) {
    serverSimSetTeamBatch(sim, playerNum, teamNumber);
    serverSimReapplyTeamAlliances(sim);
    /* The slot that moved is not the only one the move can affect. A side
     * is closed to the other teams from the moment the team holding it has
     * a player, so a team gaining its first member puts every other slot's
     * reservation on a side that is now somebody's, and a team losing its
     * last one opens a side back up.
     *
     * So: every connected slot's reservation is re-examined and an off-side
     * one dropped, then the slot that moved is re-picked, then every slot
     * left holding nothing takes a start if the move has left it one it may
     * have. Releasing first matters for the moved slot — a start another
     * slot is about to lose is free by the time the moved slot chooses, so
     * it is not passed over as held.
     *
     * The moved slot is always re-picked, whether its own reservation was
     * still eligible or not: serverSimAssignLobbyStartOnJoin frees the
     * slot's current reservation back into the candidate pool and clusters
     * toward same-team holders, or falls to farthest-first when the new
     * team has no other members, so the start it ends up on belongs to the
     * team it has just joined. No-ops outside lobby state or for an
     * unconnected slot, so the headless/batch drivers are unaffected.
     * Callers republish the moved slot themselves. */
    serverSimReleaseIneligibleStartsAndBackfill(sim, playerNum);
}

void serverSimSetLobbyStartIdx(ServerSim *sim, BYTE slot, BYTE idx) {
    if (slot >= MAX_TANKS) {
        return;
    }
    sim->lobbyPlayers[slot].startIdx = idx;
}

void serverSimSetReady(ServerSim *sim, BYTE playerNum, bool ready) {
    if (playerNum >= MAX_TANKS) {
        return;
    }
    if (!sim->lobbyEnabled) {
        return;
    }
    sim->lobbyPlayers[playerNum].ready = ready ? TRUE : FALSE;
}

/* ── Sides during a round (#424) ──────────────────────────────────────
 *
 * A seat's lobby team is the server's only record of its side. The alliance
 * bitmap is written from it: an accept moves seats onto one team and then
 * applies the same accept to the bitmap, a leave applies the leave and then
 * gives the leaver a team of its own, and set_team rebuilds the bitmap from
 * the teams. Clients still get the alliance events they always did, plus a
 * lobby slot for every seat whose team changed. */

static BYTE sidesTeamOf(const ServerSim *sim, BYTE slot) {
    return sim->lobbyPlayers[slot].teamNumber;
}

/* The first pair of connected seats that breaks the rule, if there is one. */
static bool sidesFirstMismatch(const ServerSim *sim, BYTE *outA, BYTE *outB) {
    BYTE i, j;
    for (i = 0; i < MAX_TANKS; i++) {
        if (!sim->playerConnected[i]) continue;
        for (j = 0; j < MAX_TANKS; j++) {
            bool allied, sameTeam;
            if (i == j || !sim->playerConnected[j]) continue;
            allied   = playersIsAllie((players *)&sim->sim.plyrs, i, j) == TRUE;
            sameTeam = sidesTeamOf(sim, i) != 0 &&
                       sidesTeamOf(sim, i) == sidesTeamOf(sim, j);
            if (allied != sameTeam) {
                *outA = i;
                *outB = j;
                return true;
            }
        }
    }
    return false;
}

bool serverSimSidesAgree(const ServerSim *sim) {
    BYTE a, b;
    if (sim == NULL) return true;
    return !sidesFirstMismatch(sim, &a, &b);
}

void serverSimSidesCheck(ServerSim *sim) {
    BYTE a, b;
    if (sim == NULL) return;
    if (!sidesFirstMismatch(sim, &a, &b)) {
        sim->sidesMismatchLogged = false;
        return;
    }
    if (sim->sidesMismatchLogged) return;
    sim->sidesMismatchLogged = true;
    WB_LOG_WARN(WB_LOG_CAT_SERVER,
                "sides: player %u (team %u) and player %u (team %u) are "
                "%sallied; the alliance table was written past the teams",
                (unsigned)a, (unsigned)sidesTeamOf(sim, a),
                (unsigned)b, (unsigned)sidesTeamOf(sim, b),
                playersIsAllie(&sim->sim.plyrs, a, b) == TRUE ? "" : "not ");
}

/* The colour the fewest teams in use have, the lowest on a tie. The palette
   is eight colours and clients wrap the index, so past eight teams two
   share one. */
static uint8_t sidesLeastUsedColour(const ServerSim *sim) {
    int     uses[8] = {0};
    uint8_t best = 0;
    BYTE    t;
    uint8_t c;
    for (t = 1; t < MAX_TANKS; t++) {
        if (sim->teams[t].in_use) {
            uses[sim->teams[t].color & 7]++;
        }
    }
    for (c = 1; c < 8; c++) {
        if (uses[c] < uses[best]) best = c;
    }
    return best;
}

/* Sets up team id t when it is not in use. */
static void freeTeamSetUp(ServerSim *sim, BYTE t) {
    /* A team still in use keeps the name, colour and start side the
       lobby (or the scenario) gave it: those belong to the team id,
       not to the players who were on it. The seat takes over the team
       as it was set up. Only an id not in use is set up here. */
    if (!sim->teams[t].in_use) {
        char name[LOBBY_TEAM_NAME_LEN];
        int  len = snprintf(name, sizeof(name), "Team %u", (unsigned)t);
        if (len < 0) len = 0;
        if (len >= (int)sizeof(name)) len = (int)sizeof(name) - 1;
        /* Pool 0 is a request: serverSimSetTeamMeta moves the team to
           the lowest pool no other team holds. It publishes the team. */
        serverSimSetTeamMeta(sim, t, sidesLeastUsedColour(sim), 0,
                             START_SIDE_ANY, (const uint8_t *)name,
                             (uint8_t)len);
    }
}

/* Hands team id t to a seat as a new side, and returns it. */
static BYTE freeTeamTake(ServerSim *sim, BYTE t) {
    BYTE i;
    freeTeamSetUp(sim, t);
    /* From here on the id is a new side. A rejoin record, or a seat that
       waits to go back to its old team, that still names this id means
       the side that had it before. So the id is cleared from them: a
       rejoiner is never put on a team with players they were never
       allied with. The pillboxes and bases in those records stay. */
    playersRejoinClearTeam(t);
    for (i = 0; i < MAX_TANKS; i++) {
        if (sim->rejoinTeam[i] == t) sim->rejoinTeam[i] = 0;
    }
    return t;
}

BYTE serverSimFreeTeam(ServerSim *sim) {
    bool held[MAX_TANKS];
    int  recordAge[MAX_TANKS];
    BYTE i, t, oldest;
    if (sim == NULL) return 0;
    memset(held, 0, sizeof(held));
    for (i = 0; i < MAX_TANKS; i++) {
        BYTE team;
        if (!sim->playerConnected[i]) continue;
        team = sidesTeamOf(sim, i);
        if (team > 0 && team < MAX_TANKS) held[team] = true;
    }
    /* A rejoin record holds the team its player left, so the team waits
       for that player until the record is used or times out. */
    playersRejoinHeldTeams(recordAge);
    for (t = 1; t < MAX_TANKS; t++) {
        if (held[t] || recordAge[t] >= 0) continue;
        return freeTeamTake(sim, t);
    }
    /* Every id has a seat or a rejoin record on it. The id of the oldest
       record that no seat is on is handed out, and freeTeamTake clears it
       from every record that holds it. */
    oldest = 0;
    for (t = 1; t < MAX_TANKS; t++) {
        if (held[t] || recordAge[t] < 0) continue;
        if (oldest == 0 || recordAge[t] > recordAge[oldest]) oldest = t;
    }
    if (oldest != 0) {
        return freeTeamTake(sim, oldest);
    }
    /* Fifteen team ids and sixteen seats: when every id has somebody, the
       seat is put on no team, which is allied with nobody. */
    return 0;
}

void serverSimSeatTeamChanged(ServerSim *sim, BYTE slot, BYTE oldTeam) {
    if (sim == NULL || slot >= MAX_TANKS) return;
    serverSimPublishLobbySlot(sim, slot);
    if (sim->state == serverStateRunning) {
        serverSimScenarioResendPanelsForSeat(sim, slot, oldTeam);
    }
}

static void acceptAllianceAndPublish(ServerSim *sim, BYTE accepter,
                                     BYTE newMember, bool quiet) {
    ControlEvent evt;
    BYTE oldTeam[MAX_TANKS];
    bool moved[MAX_TANKS];
    BYTE teamA, teamN, i;

    if (accepter >= MAX_TANKS || newMember >= MAX_TANKS ||
        accepter == newMember) {
        return;
    }
    memset(moved, 0, sizeof(moved));
    memset(oldTeam, 0, sizeof(oldTeam));
    teamA = sidesTeamOf(sim, accepter);
    teamN = sidesTeamOf(sim, newMember);

    /* Already one side: nothing changes and nothing is said. The table is
       written from the teams, so two seats on one team are allied. */
    if (teamA != 0 && teamA == teamN) {
        return;
    }
    /* The accepter's team survives, and the new member's whole team moves
       onto it. An accepter on no team is given a free one first. With no id
       free, the accepter joins the new member's team, which is the same
       side. */
    if (teamA == 0) {
        BYTE t = serverSimFreeTeam(sim);
        if (t == 0) t = teamN;
        oldTeam[accepter] = 0;
        moved[accepter]   = true;
        sim->lobbyPlayers[accepter].teamNumber = t;
        teamA = t;
    }
    for (i = 0; i < MAX_TANKS; i++) {
        bool inGroup = (i == newMember) ||
                       (teamN != 0 && sim->playerConnected[i] &&
                        sidesTeamOf(sim, i) == teamN);
        if (!inGroup || sidesTeamOf(sim, i) == teamA) continue;
        oldTeam[i] = sidesTeamOf(sim, i);
        moved[i]   = true;
        sim->lobbyPlayers[i].teamNumber = teamA;
    }

    /* The table is written from the teams the moves above made: the one
       rebuild, which publishes the whole table as a reset. The two teams
       were each one alliance group, so the result is the merge an accept
       always made. Clients apply the reset and then the accept below, which
       merges two groups that are already one. */
    serverSimReapplyTeamAlliances(sim);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_ALLIANCE_ACCEPT;
    evt.u.allianceAccept.acceptedBy = accepter;
    evt.u.allianceAccept.newMember  = newMember;
    evt.u.allianceAccept.quiet = quiet ? 1 : 0;
    serverSimPublishControl(sim, &evt);
    /* WBN tracker + replay-log side effects live here so every input
     * source (UDP wire, local transport, headless cmd-stdin) fires
     * them uniformly. winbolonetAddEvent is gated internally by
     * winbolonetIsRunning(), so SP / non-WBN-aware builds pay nothing.
     * logAddEvent is gated by whether a replay log is open. */
    winbolonetAddEvent(WINBOLO_NET_EVENT_ALLY_JOIN, TRUE, accepter, newMember,
                       botManagerIsBot(sim, accepter), botManagerIsBot(sim, newMember));
    logAddEvent(log_AllyAccept, accepter, newMember, 0, 0, 0, NULL);

    /* Each seat that moved, after the alliance it moved into. */
    for (i = 0; i < MAX_TANKS; i++) {
        if (moved[i]) {
            serverSimSeatTeamChanged(sim, i, oldTeam[i]);
        }
    }
}

void serverSimAcceptAlliance(ServerSim *sim, BYTE accepter, BYTE newMember) {
    if (sim == NULL) {
        return;
    }
    /* Somebody asked for this one, so whether it draws a line is the
       announce policy's to answer. */
    acceptAllianceAndPublish(sim, accepter, newMember,
                             !serverSimAnnounce(sim, ANNOUNCE_KIND_ALLIANCE,
                                                newMember, accepter));
}

void serverSimAcceptAllianceQuiet(ServerSim *sim, BYTE accepter,
                                  BYTE newMember) {
    if (sim == NULL) {
        return;
    }
    acceptAllianceAndPublish(sim, accepter, newMember, true);
}

void serverSimLeaveAlliance(ServerSim *sim, BYTE playerNum) {
    GameSim *gs;
    ControlEvent evt;
    BYTE oldTeam;
    if (sim == NULL || playerNum >= MAX_TANKS) {
        return;
    }
    gs = serverSimGetGameSim(sim);
    oldTeam = sidesTeamOf(sim, playerNum);
    /* The leave's own effect on the world: what the leaver owns goes to the
       first ally, as it always has, and clients do the same from the event.
       The bits it clears are written again from the teams below. */
    playersLeaveAlliance(gs, &gs->plyrs, NEUTRAL, playerNum, TRUE);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_ALLIANCE_LEAVE;
    evt.u.allianceLeave.playerNum = playerNum;
    evt.u.allianceLeave.quiet =
        serverSimAnnounce(sim, ANNOUNCE_KIND_ALLIANCE, playerNum, playerNum)
            ? 0 : 1;
    serverSimPublishControl(sim, &evt);
    /* WBN + replay-log side effects — see serverSimAcceptAlliance. */
    winbolonetAddEvent(WINBOLO_NET_EVENT_ALLY_LEAVE, TRUE,
                       playerNum, WINBOLO_NET_NO_PLAYER,
                       botManagerIsBot(sim, playerNum), FALSE);
    logAddEvent(log_AllyLeave, playerNum, 0, 0, 0, 0, NULL);

    /* The leaver takes a side of its own: the lowest free team, or no team
       when no id is free. A leaver already alone on its team keeps it, and
       so does one on no team: neither had an ally to lose, so the table
       stays as it was and nothing more is published. */
    if (oldTeam != 0) {
        bool shared = false;
        BYTE i;
        for (i = 0; i < MAX_TANKS; i++) {
            if (i != playerNum && sim->playerConnected[i] &&
                sidesTeamOf(sim, i) == oldTeam) {
                shared = true;
                break;
            }
        }
        if (shared) {
            sim->lobbyPlayers[playerNum].teamNumber = serverSimFreeTeam(sim);
            /* The table is written from the teams: the one rebuild, which
               publishes the whole table as a reset. */
            serverSimReapplyTeamAlliances(sim);
            serverSimSeatTeamChanged(sim, playerNum, oldTeam);
        }
    }
}

void serverSimSetPlayerName(ServerSim *sim, BYTE playerNum, const char *name) {
    GameSim *gs;
    ControlEvent evt;
    char nameBuf[PACKET_MAX_PLAYER_NAME];
    if (sim == NULL || name == NULL) {
        return;
    }
    gs = serverSimGetGameSim(sim);
    strncpy(nameBuf, name, sizeof(nameBuf) - 1);
    nameBuf[sizeof(nameBuf) - 1] = '\0';
    /* announce is moot with no ClientSim — the server has no newswire — so
       this passes TRUE and the quiet byte below carries the real answer. */
    playersSetPlayerName(NULL, gs, &gs->plyrs, NEUTRAL, playerNum, nameBuf, TRUE,
                         TRUE);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PLAYER_NAME;
    evt.u.playerName.playerNum = playerNum;
    snprintf(evt.u.playerName.name, PACKET_MAX_PLAYER_NAME, "%s", nameBuf);
    evt.u.playerName.quiet =
        serverSimAnnounce(sim, ANNOUNCE_KIND_NAME_CHANGED, playerNum, playerNum)
            ? 0 : 1;
    serverSimPublishControl(sim, &evt);
}

/* The START_SIDE_* choice of a slot's team. A slot on team 0 has no side. */
static BYTE lobbySlotSide(const ServerSim *sim, BYTE slot) {
    BYTE t = sim->lobbyPlayers[slot].teamNumber;
    if (t == 0 || t >= MAX_TANKS) return START_SIDE_ANY;
    return sim->teams[t].startSide;
}

BYTE serverSimLobbyClosedMaskFor(const ServerSim *sim, BYTE slot) {
    BYTE myTeam;
    BYTE closedMask = 0;
    BYTE k;
    if (sim == NULL || slot >= MAX_TANKS) return 0;
    myTeam = sim->lobbyPlayers[slot].teamNumber;
    for (k = 0; k < MAX_TANKS; k++) {
        BYTE t;
        if (k == slot) continue;
        if (!sim->playerConnected[k]) continue;
        t = sim->lobbyPlayers[k].teamNumber;
        if (t == 0 || t >= MAX_TANKS || t == myTeam) continue;
        closedMask |= startSideBits(sim->teams[t].startSide);
    }
    return closedMask;
}

BYTE serverSimLobbyStartSideMask(ServerSim *sim, BYTE idx1) {
    int leftPos;
    int rightPos;
    int topPos;
    int bottomPos;
    BYTE numStarts;
    if (sim == NULL) return 0;
    numStarts = startsGetNumStarts(&sim->sim.ss);
    if (idx1 < 1 || idx1 > numStarts) return 0;
    startsGetMaxs(&sim->sim.ss, &leftPos, &rightPos, &topPos, &bottomPos);
    return startSideMaskFor(sim->sim.ss->item[idx1 - 1].x,
                            sim->sim.ss->item[idx1 - 1].y,
                            leftPos, topPos, rightPos, bottomPos);
}

/* Reserve a free lobby start for one slot, storing it in lobbyStartIdx.
 * No-op (leaves startIdx at 0xFF) outside lobby state, for an unconnected
 * slot, or when the lobby map has no starts. Builds the taken set from
 * every other connected slot's reservation and the teammate set from
 * same-team holders, then picks a clustered (or farthest-first when
 * teamless) start among those the slot's team side allows, given the
 * sides the other teams present have chosen. The slot's own current
 * reservation is ignored, so this is safe to call to re-pick a slot that
 * already holds one. Does not publish — callers republish the slot (the
 * join/team-set/add paths already do, and the map-change reconcile
 * publishes reassigned slots), which keeps the reservation out of the
 * add-time event stream. Runs for humans and bots alike. */
void serverSimAssignLobbyStartOnJoin(ServerSim *sim, BYTE slot) {
    BYTE numStarts;
    bool taken[MAX_STARTS];
    BYTE teammateStarts0[MAX_TANKS];
    int  teammateCount = 0;
    BYTE myTeam;
    BYTE picked;
    StartsTeamAnchors anchors;
    BYTE i;
    BYTE k;

    if (sim == NULL) return;
    if (sim->state != serverStateLobby) return;
    if (slot >= MAX_TANKS) return;
    if (!sim->playerConnected[slot]) return;
    numStarts = startsGetNumStarts(&sim->sim.ss);
    if (numStarts == 0) return;

    for (i = 0; i < MAX_STARTS; i++) {
        taken[i] = false;
    }
    myTeam = sim->lobbyPlayers[slot].teamNumber;

    /* taken[] = every connected slot's reservation (1-based -> 0-based);
     * teammateStarts0[] = same-team holders' reservations. Team 0
     * (unassigned) has no teammates, so it falls to farthest-first. */
    for (k = 0; k < MAX_TANKS; k++) {
        BYTE r;
        if (k == slot) continue; /* never count our own current reservation */
        if (!sim->playerConnected[k]) continue;
        r = sim->lobbyPlayers[k].startIdx;
        if (r == 0xFF) continue;
        if (r < 1 || r > numStarts) continue;
        taken[r - 1] = true;
        if (myTeam != 0 && sim->lobbyPlayers[k].teamNumber == myTeam) {
            teammateStarts0[teammateCount++] = (BYTE)(r - 1);
        }
    }

    /* Every team present gets a region of its own, so a team that shares
       a side with another, or was left the same part of the map as
       another, is not placed on top of it. */
    {
        BYTE teamSide[MAX_TANKS + 1];
        bool teamPresent[MAX_TANKS + 1];
        memset(teamSide, START_SIDE_ANY, sizeof(teamSide));
        memset(teamPresent, 0, sizeof(teamPresent));
        for (k = 0; k < MAX_TANKS; k++) {
            BYTE t;
            if (!sim->playerConnected[k]) continue;
            t = sim->lobbyPlayers[k].teamNumber;
            if (t == 0 || t > MAX_TANKS) continue;
            teamPresent[t] = true;
            teamSide[t] = sim->teams[t].startSide;
        }
        startsComputeTeamAnchors(&sim->sim, &sim->sim.ss, teamSide, teamPresent, &anchors);
    }

    picked = startsPickIncremental(&sim->sim, &sim->sim.ss, taken,
                                   teammateStarts0, teammateCount,
                                   lobbySlotSide(sim, slot),
                                   serverSimLobbyClosedMaskFor(sim, slot),
                                   &anchors, myTeam);
    if (picked >= numStarts) {
        sim->lobbyPlayers[slot].startIdx = 0xFF;
    } else {
        sim->lobbyPlayers[slot].startIdx = (BYTE)(picked + 1);
    }
}

bool serverSimReleaseIneligibleStart(ServerSim *sim, BYTE slot) {
    BYTE r;
    BYTE numStarts;
    if (sim == NULL || slot >= MAX_TANKS) return false;
    if (!sim->playerConnected[slot]) return false;
    r = sim->lobbyPlayers[slot].startIdx;
    if (r == 0xFF) return false;
    numStarts = startsGetNumStarts(&sim->sim.ss);
    /* An index off the start list, or one whose start has been removed, can
       never be eligible, so it goes too. */
    if (r >= 1 && r <= numStarts &&
        startsIsActive(&sim->sim.ss, r) &&
        startSideEligible(serverSimLobbyStartSideMask(sim, r),
                          lobbySlotSide(sim, slot),
                          serverSimLobbyClosedMaskFor(sim, slot))) {
        return false;
    }
    sim->lobbyPlayers[slot].startIdx = 0xFF;
    return true;
}

static void snapshotLobbyStarts(const ServerSim *sim, BYTE *before) {
    BYTE k;
    for (k = 0; k < MAX_TANKS; k++) {
        before[k] = sim->lobbyPlayers[k].startIdx;
    }
}

/* Publish every connected slot whose reservation differs from the
 * snapshot in before[], and nothing else. */
static void publishLobbyStartDiff(ServerSim *sim, const BYTE *before) {
    BYTE k;
    for (k = 0; k < MAX_TANKS; k++) {
        if (!sim->playerConnected[k]) continue;
        if (sim->lobbyPlayers[k].startIdx != before[k]) {
            serverSimPublishLobbySlot(sim, k);
        }
    }
}

/* Re-pick every connected slot with no reservation: humans first, then
 * bots, in slot order within each group, so the humans take the real
 * starts when a side has fewer starts than players. */
static void backfillLobbyStarts(ServerSim *sim) {
    int pass;
    BYTE k;
    for (pass = 0; pass < 2; pass++) {
        bool bots = (pass == 1);
        for (k = 0; k < MAX_TANKS; k++) {
            if (!sim->playerConnected[k]) continue;
            if (sim->lobbyPlayers[k].isBot != bots) continue;
            if (sim->lobbyPlayers[k].startIdx != 0xFF) continue;
            serverSimAssignLobbyStartOnJoin(sim, k);
        }
    }
}

void serverSimBackfillLobbyStarts(ServerSim *sim) {
    BYTE before[MAX_TANKS];
    if (sim == NULL) return;
    snapshotLobbyStarts(sim, before);
    backfillLobbyStarts(sim);
    publishLobbyStartDiff(sim, before);
}

/* Drop every connected slot's reservation that its side rules no longer
 * allow, re-pick repickSlot whether its reservation was dropped or not,
 * then re-pick every slot still without one, publishing what moves. A
 * slot whose reservation is still eligible keeps it, so a start a player
 * chose by hand survives anything that does not actually invalidate it.
 * repickSlot is 0xFF when no one slot needs re-picking.
 *
 * The releases run before repickSlot is re-picked so that it chooses from
 * the full set of starts: a reservation another slot is about to lose is
 * back in the pool by then, rather than still held and passed over.
 * No-op outside lobby state, where there are no reservations to keep. */
void serverSimReleaseIneligibleStartsAndBackfill(ServerSim *sim, BYTE repickSlot) {
    BYTE before[MAX_TANKS];
    BYTE k;
    if (sim == NULL || sim->state != serverStateLobby) return;
    snapshotLobbyStarts(sim, before);
    for (k = 0; k < MAX_TANKS; k++) {
        if (!sim->playerConnected[k]) continue;
        serverSimReleaseIneligibleStart(sim, k);
    }
    if (repickSlot < MAX_TANKS && sim->playerConnected[repickSlot]) {
        serverSimAssignLobbyStartOnJoin(sim, repickSlot);
    }
    backfillLobbyStarts(sim);
    publishLobbyStartDiff(sim, before);
}

void serverSimRepickAllLobbyStarts(ServerSim *sim) {
    BYTE before[MAX_TANKS];
    BYTE k;
    if (sim == NULL) return;
    /* The picker only runs in lobby state; clearing reservations it could
     * not replace would leave every slot empty. */
    if (sim->state != serverStateLobby) return;
    snapshotLobbyStarts(sim, before);
    for (k = 0; k < MAX_TANKS; k++) {
        if (sim->playerConnected[k]) {
            sim->lobbyPlayers[k].startIdx = 0xFF;
        }
    }
    backfillLobbyStarts(sim);
    publishLobbyStartDiff(sim, before);
}
