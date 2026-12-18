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
 *Name:          Server Simulation Bots
 *Filename:      server_sim_bots.c
 *Author:        John Morrison
 *Purpose:
 *  The bot-slot constructor and the wrappers that forward
 *  to bot_manager.c and bot_worker_pool.c. Callers reach
 *  the bot pool through the serverSim* names declared in
 *  server_sim.h, so nothing outside the server needs to
 *  include bot_manager.h itself.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>          /* SDL_GetPathInfo — the warm's brain-path test */

#include "server_sim_internal.h"
#include "server_sim_shared.h"  /* serverSimSetActive — the fielding path's tank build */
#include "bot_manager.h"
#include "server_sim_lifecycle.h" /* serverSimReAddLostBots */
#include "bot_worker_pool.h"   /* botWorkerPoolDestroy */
#include "server_sim_join.h"   /* addPlayerInternal, fillAndPublishPlayerJoin, serverSimAssignLobbyStartOnJoin */
#include "server_sim_scenario.h"  /* serverSimAddUnfieldedSeat and
                                   * serverSimUnfieldBot, which are defined
                                   * here and declared for a scenario */
#include "../../common/wb_log.h"  /* WB_LOG_WARN — the skipped-seat line */

bool serverSimAddBot(ServerSim *sim, BYTE playerNum,
                     const ServerSimBotConfig *cfg) {
    if (cfg == NULL || cfg->brainPath == NULL) {
        return false;
    }
    if (playerNum >= MAX_TANKS) {
        return false;
    }
    if (sim->playerConnected[playerNum]) {
        /* The one occupied seat an add may land on is one held for a bot
           that is not on the field yet, and landing on it is what fields
           it. The roster already holds the seat, its name and its team, and
           every client was told about all three when it was seated, so
           there is no join to announce and nothing to pick again. What the
           seat lacks is the tank, which a fielding inside a round has to
           build here — a fielding in the lobby gets one from the start
           sequence with everybody else's. */
        if (sim->lobbyPlayers[playerNum].fielded) {
            return false;
        }
        playersSetClientFlags(&sim->sim.plyrs, playerNum, PLAYER_FLAG_BOT);
        sim->lobbyPlayers[playerNum].fielded = true;
        sim->lobbyPlayers[playerNum].isBot   = true;
        sim->lobbyPlayers[playerNum].ready   = true;
        if (sim->state == serverStateRunning &&
            sim->sim.tanks[playerNum] == NULL) {
            serverSimSetActive(sim);
            tankCreate(&sim->sim, &sim->sim.tanks[playerNum]);
            sim->sim.lgmen[playerNum] = lgmCreate(playerNum);
            basesUpdateTimer(&sim->sim, playerNum);
            /* The seat's lag-compensation records still hold where the tank
               and the builder it had before it left the field were: nothing
               writes to them while the seat has no tank. Erased here for the
               reason addPlayerInternal erases them on a join, which this
               seat does not go through again. */
            posHistoryInit(&sim->posHistory[playerNum]);
            posHistoryInit(&sim->lgmPosHistory[playerNum]);
        }
        /* And say so, which is the half serverSimUnfieldBot already does.
           There is no join to announce — the seat was announced when it was
           seated — but `fielded` has just changed, and it is the only thing
           a client is told about a held seat going on and off the field.
           Clients read it back through clientSimSlotIsUnfielded, which
           decides whether the seat is drawn as a tank at all: without this
           publish a seat comes back for its wave and stays a roster row with
           no tank on every screen but the server's. */
        serverSimPublishLobbySlot(sim, playerNum);
        return true;
    }

    /* Stamp PLAYER_FLAG_BOT before addPlayerInternal so the log_PlayerJoined
     * event it emits, and the CTRL_PLAYER_JOIN that fillAndPublishPlayerJoin
     * fans out, both carry the bot identity. A bot slot inherits no human
     * identity bits — set rather than OR. */
    playersSetClientFlags(&sim->sim.plyrs, playerNum, PLAYER_FLAG_BOT);
    addPlayerInternal(sim, playerNum, cfg->brainName, NULL, false);
    fillAndPublishPlayerJoin(sim, playerNum);

    sim->lobbyPlayers[playerNum].isBot      = true;
    sim->lobbyPlayers[playerNum].ready      = true;
    /* SERVER_SIM_BOT_TEAM_DEFAULT keeps the team addPlayerInternal just
     * gave the seat by the join rule. */
    if (cfg->teamNumber != SERVER_SIM_BOT_TEAM_DEFAULT) {
        sim->lobbyPlayers[playerNum].teamNumber = cfg->teamNumber;
    }
    /* Re-pick the reservation now the bot's final team is known — the
     * earlier pick in addPlayerInternal ran while it still held the
     * default team. In the lobby the slot republishes on its next lobby
     * change. */
    serverSimAssignLobbyStartOnJoin(sim, playerNum);
    /* During a round the seat's team is its side, so the alliance table is
     * written from the teams now (#424), and the slot goes out with the
     * team the bot is on, since nothing else in a round publishes it. The
     * round start does both for a bot added in the lobby. */
    if (sim->state == serverStateRunning) {
        BYTE team = sim->lobbyPlayers[playerNum].teamNumber;
        if (team > 0 && team < MAX_TANKS) {
            serverSimReapplyTeamAlliances(sim);
        }
        serverSimPublishLobbySlot(sim, playerNum);
    }
    return true;
}

bool serverSimAddUnfieldedSeat(ServerSim *sim, BYTE playerNum,
                               const char *name, BYTE teamNumber) {
    if (sim == NULL || playerNum >= MAX_TANKS || name == NULL) {
        return false;
    }
    if (sim->playerConnected[playerNum]) {
        return false;
    }

    /* The same stamp a fielded bot gets, for the same reason: the join event
       below carries the bot identity. */
    playersSetClientFlags(&sim->sim.plyrs, playerNum, PLAYER_FLAG_BOT);
    addPlayerInternal(sim, playerNum, name, NULL, false);
    fillAndPublishPlayerJoin(sim, playerNum);

    sim->lobbyPlayers[playerNum].isBot      = true;
    sim->lobbyPlayers[playerNum].ready      = true;
    sim->lobbyPlayers[playerNum].teamNumber = teamNumber;
    sim->lobbyPlayers[playerNum].fielded    = false;
    sim->lobbyPlayers[playerNum].keepSeat   = true;
    /* A seat outside a round still reserves a start, so the bot that fields
       it lands with the rest of its team rather than wherever is free at the
       moment the wave arrives. Re-picked with the final team in hand, as the
       fielded add does. */
    serverSimAssignLobbyStartOnJoin(sim, playerNum);
    /* addPlayerInternal builds a tank for a slot that joins mid-round, and
       arms that slot's base restock cycle with it. This seat is not on the
       field, so both go back: a seat with no tank must not go on speeding
       the bases up for everyone who has one. */
    if (sim->sim.tanks[playerNum] != NULL) {
        tankDestroy(&sim->sim, &sim->sim.tanks[playerNum]);
        sim->sim.tanks[playerNum] = NULL;
    }
    if (sim->sim.lgmen[playerNum] != NULL) {
        lgmDestroy(&sim->sim.lgmen[playerNum]);
        sim->sim.lgmen[playerNum] = NULL;
    }
    basesRemoveTimer(&sim->sim, (int)playerNum);
    /* During a round the seat's team is its side, so the alliance table is
       written from the teams now (#424). Outside a round the round start
       does it. */
    if (sim->state == serverStateRunning && teamNumber > 0 &&
        teamNumber < MAX_TANKS) {
        serverSimReapplyTeamAlliances(sim);
    }
    serverSimPublishLobbySlot(sim, playerNum);
    /* And the seat's mode and difficulty, which the slot event does not
       carry. Without this nothing ever publishes a held seat's config, and
       every client goes on showing the zero its own table was created with
       — Easy — whatever the server holds. Queued rather than published, so
       ten seats cost two events a tick instead of ten in one. */
    serverSimQueueBotConfigPublish(sim, playerNum);
    return true;
}

void serverSimUnfieldBot(ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (!sim->playerConnected[playerNum]) return;
    if (!sim->lobbyPlayers[playerNum].fielded) return;

    /* The mirror of serverSimAddBot's occupied-seat branch above: that one
       builds the tank, the man and the base timer for a seat the roster
       already holds, and this one takes the same three back. Everything the
       roster knows stays — the connection, the players-table identity, the
       team, the alliance — so there is no leave to announce, nothing the
       seat owns changes hands, and no client has to be resynced to find
       that out.

       The bot that was driving the tank does not go with it. The tank has
       to: it leaves the world. What was behind it does not — the ClientSim,
       the control subscription and the brain instance are parked in the bot
       pool and handed back to the next spawn that fields this seat, so a
       wave transition costs the tank and not a VM per seat. The parked
       runner is released when the round ends, if the seat leaves the roster,
       or if the refield names a different brain or a different init table
       (bot_manager.c). */
    if (botManagerIsBot(sim, playerNum)) {
        botManagerRemoveBotKeepSeat(sim, playerNum);
    }
    /* As the fielding path does before it builds one: the routing the tank
       teardown reaches out through reads the active sim. */
    serverSimSetActive(sim);
    if (sim->sim.tanks[playerNum] != NULL) {
        tankDestroy(&sim->sim, &sim->sim.tanks[playerNum]);
        sim->sim.tanks[playerNum] = NULL;
    }
    if (sim->sim.lgmen[playerNum] != NULL) {
        /* Put down the pillbox he was carrying before he goes, the same as
           the leave path does (issue #340). tankDestroy above drops the
           tank's own cargo, but a pillbox handed to the man has already left
           that list — it exists only in his hands, and deleting him without
           this loses it for the rest of the round: the record stays marked as
           carried, so it is neither on the map nor anyone's to pick up. It
           matters more here than on a leave, because a leave migrates what
           the slot owned and this deliberately does not — a pill stranded
           here would stay under the name of a seat that is off the field. It
           lands owned by the seat, which is what "nothing the seat owns
           changes hands" means for a pillbox. */
        lgmDropCarriedPill(&sim->sim, &sim->sim.lgmen[playerNum]);
        lgmDestroy(&sim->sim.lgmen[playerNum]);
        sim->sim.lgmen[playerNum] = NULL;
    }
    /* A seat with no tank must not go on speeding the bases up for everyone
       who has one — the same reason serverSimAddUnfieldedSeat takes the
       timer back. */
    basesRemoveTimer(&sim->sim, (int)playerNum);

    /* The queue the bot that just went left behind: kept, its last few
       inputs would be applied to the tank the next fielding builds. */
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

    sim->lobbyPlayers[playerNum].fielded = false;
    serverSimPublishLobbySlot(sim, playerNum);
}

/* The brain a held seat would run if something fielded it now: the one its
   team was written with, falling back to the server's. Answers NULL when
   neither resolves to a file on disk, which is the test the spawn arm makes
   before it builds anything — a path that will not resolve there must not
   resolve here either, or the warm would build a runner the spawn refuses. */
static const char *warmSeatBrainPath(const ServerSim *sim, BYTE slot) {
    const char *path;
    SDL_PathInfo info;

    path = (sim->seatBrain[slot][0] != '\0') ? sim->seatBrain[slot]
                                             : serverSimGetBotBrainPath(sim);
    if (path == NULL || path[0] == '\0') return NULL;
    /* A brain carried inside a scenario's package, which nothing loads. A
       scenario names a brain and the scenario runtime resolves that name to a
       path before the seat is written, so nothing writes this form today; the
       check is what says so if something ever does. */
    if (SDL_strncmp(path, "package:", 8) == 0) return NULL;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) {
        return NULL;
    }
    return path;
}

bool serverSimWarmOneHeldSeat(ServerSim *sim) {
    BYTE i;

    if (sim == NULL) return false;
    /* A server with no bot AI runs no brains, which is the same answer the
       spawn arm gives a script on such a server. */
    if (serverSimGetBotAiType(sim) == aiNone) return false;

    for (i = 0; i < MAX_TANKS; i++) {
        char        name[PLAYER_NAME_LEN];
        const char *brain;

        if (!sim->playerConnected[i]) continue;
        if (!sim->lobbyPlayers[i].keepSeat) continue;
        if (sim->lobbyPlayers[i].fielded) continue;
        /* One this pass has already refused: the answer cannot change while
           the countdown runs, and the line naming it has been written. */
        if (sim->warmSkippedSlots & (uint16_t)(1u << i)) continue;
        /* One that already has a runner — warmed on an earlier tick, or
           parked by a fielding this round. */
        if (botManagerHasRunner(sim, i)) continue;

        brain = warmSeatBrainPath(sim, i);
        if (brain == NULL) {
            /* Skipped, and the seats after it are still warmed: a seat whose
               brain has gone costs that seat's wave a build, not the round
               its warm. */
            sim->warmSkippedSlots |= (uint16_t)(1u << i);
            WB_LOG_WARN(WB_LOG_CAT_SIM,
                        "scenario: seat %d names no brain that loads; its "
                        "runner is not being built ahead of the round",
                        (int)i);
            continue;
        }
        playersGetPlayerName(&sim->sim.plyrs, i, name, sizeof(name), TRUE);
        /* The seat's own table, so the runner is built with what the wave
           spawning this seat will carry and the fielding is a resume. */
        if (botManagerWarmRunner(sim, i, brain, name,
                                 serverSimGetBotAiType(sim),
                                 &sim->seatInit[i])) {
            return true;
        }
        /* The build itself failed and said so. Nothing else this tick — a
           second seat would put two builds in one frame, which is the whole
           thing this pass exists to avoid. */
        sim->warmSkippedSlots |= (uint16_t)(1u << i);
        return false;
    }
    return false;
}

void serverSimSetBotAiType(ServerSim *sim, aiType ai) {
    sim->botAiType = ai;
}

/* Bot pool wrappers — forward to bot_manager.c. Declarations
 * live in server_sim.h so non-server callers don't include
 * bot_manager.h directly. */

bool serverSimBotPoolInit(int threads) {
    return botManagerInit(threads);
}

void serverSimBotPoolDestroy(void) {
    botWorkerPoolDestroy();
}

void serverSimRequestBotThreads(ServerSim *sim, int total_runners) {
    botManagerRequestThreads(sim, total_runners);
}

int serverSimGetBotThreads(ServerSim *sim) {
    return botManagerGetThreads(sim);
}

int serverSimGetPendingBotThreads(ServerSim *sim) {
    return botManagerGetPendingThreads(sim);
}

void serverSimSetBotDefaultDebugMode(ServerSim *sim, bool enabled) {
    botManagerSetDefaultDebugMode(sim, enabled);
}

void serverSimSetBotPreThinkHook(ServerSim *sim,
                                 void (*hook)(int playerNum)) {
    botManagerSetPreThinkHook(sim, hook);
}

bool serverSimCreateBot(ServerSim *sim, BYTE playerNum,
                        const char *brainPath, const char *brainName,
                        aiType ai, gameType game, bool hiddenMines,
                        BYTE team, const ScnTable *init) {
    return botManagerAddBot(sim, playerNum, brainPath, brainName,
                            ai, game, hiddenMines, team, init);
}

void serverSimRemoveBot(ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (botManagerIsBot(sim, playerNum)) {
        botManagerRemoveBot(sim, playerNum);
    } else if (sim->playerConnected[playerNum] &&
               sim->lobbyPlayers[playerNum].isBot) {
        /* A seat held for a bot, which the pool does not see: it has no
           active entry to remove. What it can still have is a runner parked
           across an unfielding, and the seat is leaving, so that goes with
           it — a no-op for a seat that was never fielded. The roster entry
           is the rest of it, and taking that out is the leave path on its
           own. */
        botManagerReleaseParkedRunner(sim, playerNum);
        serverSimRemovePlayer(sim, playerNum);
    }
    serverSimPublishLobbySlot(sim, playerNum);
}

void serverSimRemoveAllBots(ServerSim *sim) {
    BYTE i;
    if (sim == NULL) return;
    /* The roster is what has to be asked, not the pool: a seat held for a
       bot that was never fielded has no bot manager entry. */
    for (i = 0; i < MAX_TANKS; i++) {
        if (serverSimIsBot(sim, i)) {
            serverSimRemoveBot(sim, i);
        }
    }
    /* The scenario's seats went with the rest, so the lobby no longer holds
       what its template built. A decision that reaches the same template
       leaves a lobby alone, which here would leave it empty; this is what
       tells it to seat the template again. */
    sim->scenarioLobbySeated = false;
}

void serverSimDestroyBots(ServerSim *sim) {
    botManagerDestroy(sim);
}

void serverSimSetBotTeams(ServerSim *sim,
                          const BYTE *teamOf, BYTE numPlayers) {
    botManagerSetTeams(sim, teamOf, numPlayers);
}

void serverSimBotTick(ServerSim *sim, aiType ai) {
    botManagerTick(sim, ai);
}

BYTE serverSimGetNumBots(ServerSim *sim) {
    return botManagerGetNumBots(sim);
}

bool serverSimHasAnyBot(ServerSim *sim) {
    return botManagerHasAnyBot(sim);
}

bool serverSimIsBot(ServerSim *sim, BYTE playerNum) {
    if (botManagerIsBot(sim, playerNum)) return true;
    /* A seat held for a bot that has not been fielded yet has no bot manager
       entry to find, and is a bot seat all the same: it is what the roster
       draws, what the human count leaves out and what a host may remove. */
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    return sim->playerConnected[playerNum] && sim->lobbyPlayers[playerNum].isBot;
}

uint16_t serverSimHeldBotSeats(ServerSim *sim) {
    uint16_t held = 0;
    int s;
    if (sim == NULL) return 0;
    for (s = 0; s < MAX_TANKS; s++) {
        if (!sim->playerConnected[s] || !sim->lobbyPlayers[s].isBot) continue;
        if (botManagerIsBot(sim, (BYTE)s)) continue;
        held |= (uint16_t)(1u << s);
    }
    return held;
}

double serverSimGetBotLastThinkMs(ServerSim *sim, BYTE playerNum) {
    return botManagerGetLastThinkMs(sim, playerNum);
}

bool serverSimGetBotInfo(ServerSim *sim, BYTE playerNum, BotInfo *out) {
    return botManagerGetBotInfo(sim, playerNum, out);
}

void serverSimGetBotPoolStats(ServerSim *sim, BotPoolStats *out) {
    botManagerGetPoolStats(sim, out);
}

bool serverSimToggleAllBrainDebugMode(ServerSim *sim) {
    return botManagerToggleAllBrainDebugMode(sim);
}

int serverSimGetActiveBotCount(ServerSim *sim) {
    return botManagerGetActiveBotCount(sim);
}

BrainPathfinder *serverSimGetBotBrainPathfinder(ServerSim *sim, BYTE playerNum) {
    return botManagerGetBrainPathfinder(sim, playerNum);
}

OverlayCmdBuffer *serverSimGetBotOverlayCmds(ServerSim *sim, BYTE playerNum) {
    return botManagerGetOverlayCmds(sim, playerNum);
}

bool serverSimGetBotGoalInfo(ServerSim *sim, BYTE playerNum,
                             BrainGoalInfo *out) {
    return botManagerGetGoalInfo(sim, playerNum, out);
}

bool serverSimBotExecLua(ServerSim *sim, BYTE playerNum, const char *src) {
    return botManagerExecLua(sim, playerNum, src);
}

char *serverSimBotEvalLuaString(ServerSim *sim, BYTE playerNum,
                                const char *src) {
    return botManagerEvalLuaString(sim, playerNum, src);
}

bool serverSimBotSetLuaGlobalString(ServerSim *sim, BYTE playerNum,
                                    const char *name, const char *value) {
    return botManagerSetLuaGlobalString(sim, playerNum, name, value);
}

void serverSimSetBotBrainPath(ServerSim *sim, const char *path) {
    if (path == NULL || path[0] == '\0') {
        sim->botBrainPath[0] = '\0';
        return;
    }
    strncpy(sim->botBrainPath, path, sizeof(sim->botBrainPath) - 1);
    sim->botBrainPath[sizeof(sim->botBrainPath) - 1] = '\0';
}

/* Whether a bot may come back onto this team: the scenario's word on new
 * teams, as the lobby's Add Bot asks it. A team somebody is on is no new
 * team. */
static bool reAddTeamAllowed(ServerSim *sim, BYTE slot, BYTE team) {
    BYTE i;
    bool allow;
    if (team == 0 || team >= MAX_TANKS) return false;
    if (sim->scenarioPolicy == NULL ||
        sim->scenarioPolicy->allowExtraTeams == NULL) {
        return true;
    }
    for (i = 0; i < MAX_TANKS; i++) {
        if (i != slot && sim->playerConnected[i] &&
            sim->lobbyPlayers[i].teamNumber == team) {
            return true;
        }
    }
    serverSimScenarioPolicyEnter(sim);
    allow = sim->scenarioPolicy->allowExtraTeams(sim->scenarioPolicy->ctx);
    serverSimScenarioPolicyLeave(sim);
    return allow;
}

void serverSimReAddLostBots(ServerSim *sim) {
    int i, n;
    if (sim == NULL) return;
    n = botManagerLostCount(sim);
    for (i = 0; i < n; i++) {
        const BotLostSeat *e = botManagerLostGet(sim, i);
        LobbyBotConfig *cfg;
        char name[PLAYER_NAME_LEN];
        int slot;
        if (e == NULL) continue;
        /* Never a second tank of one name: a player who joined, or a bot
           added, while it was out may have taken it. The Add Bot and the
           join refuse a name in use too. */
        SDL_strlcpy(name, e->name, sizeof(name));
        if (name[0] == '\0' || playersNameTaken(&sim->sim.plyrs, name)) {
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "[bothost] bot \"%s\" stays out: another player "
                            "or bot has its name now", e->name);
            WB_LOG_WARN(WB_LOG_CAT_SERVER, "[bothost] bot \"%s\" stays out: "
                        "its name is taken", e->name);
            continue;
        }
        /* Never in front of anyone: the same seat only when nobody took it. */
        slot = e->slot;
        if (slot >= MAX_TANKS || sim->playerConnected[slot] ||
            botManagerIsBot(sim, (BYTE)slot)) {
            slot = serverSimFindFreeSlot(sim, true);
        }
        /* No test of the game bot limit: it limits the lobby's Add Bot and
           not the -bots or scenario bots these mostly are, and it says no
           only while the CPU test runs, which would keep a bot out for
           good over a few seconds. */
        if (slot < 0) {
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "[bothost] bot \"%s\" stays out: no slot is "
                            "free for it", e->name);
            WB_LOG_WARN(WB_LOG_CAT_SERVER, "[bothost] bot \"%s\" stays out: "
                        "no slot is free for it", e->name);
            continue;
        }
        /* Mode and difficulty go in before the brain is built: the build
           reads them for its init tokens. */
        serverSimSetBotConfigQuiet(sim, (BYTE)slot, e->cfg.mode,
                                   e->cfg.difficulty);
        cfg = serverSimGetBotConfigMut(sim, (BYTE)slot);
        if (cfg != NULL) cfg->personality = e->cfg.personality;
        if (!botManagerAddBot(sim, (BYTE)slot, e->brainPath, e->name, e->ai,
                              gameTypeGet(&sim->sim.game),
                              sim->sim.hiddenMines,
                              SERVER_SIM_BOT_TEAM_DEFAULT, &e->init)) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "[bothost] bot \"%s\" stays out: it could not "
                            "be added again", e->name);
            WB_LOG_WARN(WB_LOG_CAT_SERVER, "[bothost] bot \"%s\" stays out: "
                        "it could not be added again", e->name);
            continue;
        }
        transportUdpServerSetBotName((BYTE)slot, e->name);
        if (reAddTeamAllowed(sim, (BYTE)slot, e->team)) {
            serverSimSetTeam(sim, (BYTE)slot, e->team);
        }
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "[bothost] bot %d \"%s\" is back: it left the last "
                        "game when the server's Bot Host child was lost",
                        slot, e->name);
        WB_LOG_INFO(WB_LOG_CAT_SERVER, "[bothost] bot %d \"%s\" added again",
                    slot, e->name);
        /* The seat is connected now, so the bot-config event goes out. */
        serverSimSetBotConfigQuiet(sim, (BYTE)slot, e->cfg.mode,
                                   e->cfg.difficulty);
        serverSimPublishLobbySlot(sim, (BYTE)slot);
        serverSimPublishLobbyBotBrain(sim, (BYTE)slot);
    }
    botManagerLostClear(sim);
}
