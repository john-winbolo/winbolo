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
 *Name:          Server Simulation Round Result
 *Filename:      server_sim_result.c
 *Author:        John Morrison
 *Purpose:
 *  The result of a round, as WinBolo.net is told it in
 *  server/game_over: why the round ended, which teams won,
 *  what each team held, and every stay of every player who
 *  was in the round, the ones who left before the end
 *  included. Keeps the round's list of stays and builds
 *  the result from it and from the sim as it stands when
 *  the round ends.
 *********************************************************/

#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "server_sim_shared.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"   /* the declarations of the functions below */
#include "bases.h"                  /* basesGetNumBases, basesGetBaseOwner — what each team holds */
#include "pillbox.h"                /* pillsGetNumPills, pillsGetPillOwner */
#include "players.h"                /* playersGetPlayerName, playersIsAllie */
#include "playersrejoin.h"          /* playersRejoinHeldTeams — the teams waiting for a player to come back */
#include "bot_manager.h"            /* botManagerSeatBrainName */
#include "scenario_defs.h"          /* SCN_TEXT_MAX — the length of a scenario's line */
#include "../../winbolonet/winbolonet_core.h"     /* winbolonetIsRunning */
#include "../../winbolonet/winbolonet_server.h"   /* WbnGameResult, winbolonetServerSetGameOver, winboloNetGetPlayerKey */
#include "../../common/wb_log.h"

/* The stay list and the result hold the same things at the same sizes. */
SDL_COMPILE_TIME_ASSERT(roundStaysMax, ROUND_STAYS_MAX == WBN_GAME_RESULT_STAYS_MAX);
SDL_COMPILE_TIME_ASSERT(roundStayKeyLen, ROUND_STAY_KEY_LEN == WINBOLONET_KEY_LEN);
SDL_COMPILE_TIME_ASSERT(roundStayBrainLen, ROUND_STAY_BRAIN_LEN == WBN_GAME_RESULT_BRAIN_LEN);
SDL_COMPILE_TIME_ASSERT(roundResultTeamName, WBN_GAME_RESULT_TEAM_NAME_LEN == LOBBY_TEAM_NAME_LEN);
SDL_COMPILE_TIME_ASSERT(roundResultText, WBN_GAME_RESULT_TEXT_LEN == SCN_TEXT_MAX);

/* sim->tick counts half-steps, and a 20 ms frame of a running round runs
 * two. A paused frame runs none, so a time measured in ticks leaves the
 * pauses out. */
#define ROUND_RESULT_TICKS_PER_SEC (GAME_NUMGAMETICKS_SEC * 2)

static RoundStay *roundStayFindOpen(ServerSim *sim, BYTE playerNum) {
    int i;
    for (i = 0; i < (int)sim->roundStayCount; i++) {
        if (sim->roundStays[i].open && sim->roundStays[i].slot == playerNum) {
            return &sim->roundStays[i];
        }
    }
    return NULL;
}

/* Writes what the seat says about its player into a stay: name, team, bot
 * and brain, and the score a scenario has written. The key is not touched:
 * a leaver's has been emptied by the time the seat is cleared, and
 * serverSimRoundStayKeepKey took it before that. */
static void roundStayReadSeat(ServerSim *sim, RoundStay *stay, bool isBot) {
    BYTE slot = stay->slot;
    uint8_t team = sim->lobbyPlayers[slot].teamNumber;

    stay->bot = isBot;
    stay->team = (team < MAX_TANKS) ? team : 0;
    playersGetPlayerName(&sim->sim.plyrs, slot, stay->name,
                         sizeof(stay->name), TRUE);
    stay->brain[0] = '\0';
    if (isBot) {
        botManagerSeatBrainName(sim, slot, stay->brain, sizeof(stay->brain));
    }
    stay->hasScore = sim->scenarioPlayerScores[slot].valid;
    stay->score = stay->hasScore ? sim->scenarioPlayerScores[slot].score : 0;
}

void serverSimRoundStayOpen(ServerSim *sim, BYTE playerNum) {
    RoundStay *stay;

    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (sim->state != serverStateRunning) return;
    if (roundStayFindOpen(sim, playerNum) != NULL) return;

    if (sim->roundStayCount >= ROUND_STAYS_MAX) {
        /* Full. The oldest stay that has ended makes room: a stay still
         * going is somebody who is here, and there are never more of those
         * than seats. */
        int i;
        int drop = -1;
        for (i = 0; i < (int)sim->roundStayCount; i++) {
            if (!sim->roundStays[i].open) {
                drop = i;
                break;
            }
        }
        if (drop < 0) return;
        memmove(&sim->roundStays[drop], &sim->roundStays[drop + 1],
                (size_t)(sim->roundStayCount - 1 - drop) * sizeof(RoundStay));
        sim->roundStayCount--;
        sim->roundStaysTruncated = true;
    }

    stay = &sim->roundStays[sim->roundStayCount++];
    memset(stay, 0, sizeof(*stay));
    stay->open = true;
    stay->slot = playerNum;
    stay->joinedTick = sim->tick;
}

void serverSimRoundStaysBegin(ServerSim *sim) {
    BYTE i;

    if (sim == NULL) return;
    memset(sim->roundStays, 0, sizeof(sim->roundStays));
    sim->roundStayCount = 0;
    sim->roundStaysTruncated = false;
    sim->roundStartTick = sim->tick;
    sim->roundResultReported = false;
    for (i = 0; i < MAX_TANKS; i++) {
        if (sim->playerConnected[i]) {
            serverSimRoundStayOpen(sim, i);
        }
    }
}

void serverSimRoundStayClose(ServerSim *sim, BYTE playerNum, bool wasBot) {
    RoundStay *stay;

    if (sim == NULL || playerNum >= MAX_TANKS) return;
    stay = roundStayFindOpen(sim, playerNum);
    if (stay == NULL) return;

    roundStayReadSeat(sim, stay, wasBot);
    stay->open = false;
    /* A player who goes once the round has ended was there at the end: the
     * stay keeps what the seat said and is not marked as left. */
    if (sim->state == serverStateRunning) {
        stay->left = true;
        stay->leftTick = sim->tick;
    }
}

void serverSimRoundStayKeepKey(ServerSim *sim, BYTE playerNum) {
    RoundStay *stay;

    if (sim == NULL || playerNum >= MAX_TANKS) return;
    stay = roundStayFindOpen(sim, playerNum);
    if (stay == NULL) return;
    winboloNetGetPlayerKey(playerNum, stay->playerKey);
}

static uint32_t roundResultSeconds(const ServerSim *sim, uint32_t tick) {
    if (tick <= sim->roundStartTick) return 0;
    return (tick - sim->roundStartTick) / ROUND_RESULT_TICKS_PER_SEC;
}

static void roundResultAddWinner(WbnGameResult *out, uint8_t team) {
    BYTE i;
    if (team == 0 || team >= MAX_TANKS) return;
    for (i = 0; i < out->numWinnerTeams; i++) {
        if (out->winnerTeams[i] == team) return;
    }
    if (out->numWinnerTeams >= WBN_GAME_RESULT_TEAMS_MAX) return;
    out->winnerTeams[out->numWinnerTeams++] = team;
}

/* The teams of the alliance that holds every live base, when one does. The
 * seats are the ones serverSimSendWbnWinEvents credits. A winner on no team
 * cannot be named by a team number; it is logged and left out. */
static void roundResultSweepWinners(ServerSim *sim, WbnGameResult *out) {
    BYTE first = serverSimWinningOwner(sim);
    BYTE count;

    if (first == NEUTRAL) return;
    for (count = 0; count < MAX_TANKS; count++) {
        uint8_t team;
        if (!sim->playerConnected[count]) continue;
        if (!(playersIsAllie(&sim->sim.plyrs, count, first) || count == first)) {
            continue;
        }
        team = sim->lobbyPlayers[count].teamNumber;
        if (team == 0 || team >= MAX_TANKS) {
            WB_LOG_WARN(WB_LOG_CAT_SERVER,
                        "round result: winning seat %u is on no team and is "
                        "not named as a winner", (unsigned)count);
            continue;
        }
        roundResultAddWinner(out, team);
    }
}

static WbnGameOverReason roundResultReason(ServerSim *sim, uint8_t reason) {
    switch (reason) {
    case RETURN_REASON_BASE_WIN:     return wbnGameOverAllBases;
    case RETURN_REASON_SURRENDER:    return wbnGameOverSurrender;
    case RETURN_REASON_TIME_LIMIT:   return wbnGameOverTimeLimit;
    case RETURN_REASON_SCENARIO:     return wbnGameOverScenario;
    case RETURN_REASON_MANUAL_VOTE:  return wbnGameOverVoteLobby;
    case RETURN_REASON_ABANDONED:    return wbnGameOverAbandoned;
    case RETURN_REASON_TICK_LIMIT:   return wbnGameOverTickLimit;
    case RETURN_REASON_SERVER_EMPTY: return wbnGameOverServerEmpty;
    case RETURN_REASON_SHUTDOWN:     return wbnGameOverShutdown;
    default:
        break;
    }
    /* No reason was recorded. Every ending records one, so this is a new
     * ending that was not given one; it is reported as what the bases say. */
    WB_LOG_WARN(WB_LOG_CAT_SERVER,
                "round result: the round ended with no reason recorded (%u)",
                (unsigned)reason);
    return serverSimWinningOwner(sim) != NEUTRAL ? wbnGameOverAllBases
                                                 : wbnGameOverShutdown;
}

bool serverSimBuildGameResult(ServerSim *sim, uint8_t reason,
                              struct WbnGameResult *out) {
    bool onTeam[MAX_TANKS];
    bool exists[MAX_TANKS];
    int  recordAge[MAX_TANKS];
    BYTE i, n, t;

    if (sim == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));

    out->reason = roundResultReason(sim, reason);
    out->durationS = roundResultSeconds(sim, sim->tick);
    out->endTick = sim->tick;

    switch (out->reason) {
    case wbnGameOverAllBases:
        roundResultSweepWinners(sim, out);
        break;
    case wbnGameOverSurrender:
        /* Every other real team wins, as serverSimSendWbnSurrenderWinEvents
         * credits it. */
        if (sim->returnToLobbyTeamId != 0 &&
            sim->returnToLobbyTeamId < MAX_TANKS) {
            out->surrenderedTeam = sim->returnToLobbyTeamId;
            for (i = 0; i < MAX_TANKS; i++) {
                uint8_t team;
                if (!sim->playerConnected[i]) continue;
                team = sim->lobbyPlayers[i].teamNumber;
                if (team == 0 || team == out->surrenderedTeam) continue;
                roundResultAddWinner(out, team);
            }
        }
        break;
    case wbnGameOverScenario:
        /* The team the script named, and the line it gave the lobby. */
        roundResultAddWinner(out, sim->returnToLobbyTeamId);
        SDL_strlcpy(out->text, sim->pendingWinMessage, sizeof(out->text));
        break;
    default:
        /* The time limit, a vote, a limit of ticks, an emptied server and a
         * closing one have no winner, whatever the bases say. */
        break;
    }

    /* The stays. One that is still going is read from its seat now. */
    memset(onTeam, 0, sizeof(onTeam));
    for (i = 0; i < sim->roundStayCount && i < WBN_GAME_RESULT_STAYS_MAX; i++) {
        RoundStay stay = sim->roundStays[i];
        WbnGameResultStay *p = &out->stays[out->numStays++];

        if (stay.open) {
            if (sim->playerConnected[stay.slot]) {
                roundStayReadSeat(sim, &stay, serverSimIsBot(sim, stay.slot));
            }
            winboloNetGetPlayerKey(stay.slot, stay.playerKey);
        }
        p->slot = stay.slot;
        SDL_strlcpy(p->name, stay.name, sizeof(p->name));
        p->bot = stay.bot;
        if (!stay.bot) {
            SDL_strlcpy(p->playerKey, stay.playerKey, sizeof(p->playerKey));
        } else {
            SDL_strlcpy(p->brain, stay.brain, sizeof(p->brain));
        }
        p->team = stay.team;
        p->joinedS = roundResultSeconds(sim, stay.joinedTick);
        p->left = stay.left;
        p->leftS = stay.left ? roundResultSeconds(sim, stay.leftTick) : 0;
        p->hasScore = stay.hasScore;
        p->score = stay.score;
        if (stay.team > 0 && stay.team < MAX_TANKS) {
            onTeam[stay.team] = true;
        }
    }
    out->staysTruncated = sim->roundStaysTruncated;

    /* The teams: each one a stay is on that still exists, which is a team
     * with somebody in a seat or one a rejoin record is holding for a
     * player who left. A leaver's team that has gone has no row. */
    memset(exists, 0, sizeof(exists));
    for (i = 0; i < MAX_TANKS; i++) {
        uint8_t team;
        if (!sim->playerConnected[i]) continue;
        team = sim->lobbyPlayers[i].teamNumber;
        if (team > 0 && team < MAX_TANKS) exists[team] = true;
    }
    playersRejoinHeldTeams(recordAge);
    for (t = 1; t < MAX_TANKS; t++) {
        WbnGameResultTeam *row;
        bool won = false;

        if (!onTeam[t]) continue;
        if (!exists[t] && recordAge[t] < 0) continue;
        if (out->numTeams >= WBN_GAME_RESULT_TEAMS_MAX) break;
        row = &out->teams[out->numTeams++];
        row->team = t;
        SDL_strlcpy(row->name, sim->teams[t].name, sizeof(row->name));
        for (i = 0; i < out->numWinnerTeams; i++) {
            if (out->winnerTeams[i] == t) won = true;
        }
        if (out->numWinnerTeams == 0) {
            row->result = WBN_TEAM_RESULT_NONE;
        } else {
            row->result = won ? WBN_TEAM_RESULT_WIN : WBN_TEAM_RESULT_LOSS;
        }
        row->hasScore = sim->scenarioTeamScores[t].valid;
        row->score = row->hasScore ? sim->scenarioTeamScores[t].score : 0;
    }

    /* What each listed team's members hold. */
    n = basesGetNumBases(&sim->sim.bs);
    for (i = 1; i <= n; i++) {
        BYTE owner;
        if (basesIsActive(&sim->sim.bs, i) == FALSE) continue;
        owner = basesGetBaseOwner(&sim->sim.bs, i);
        if (owner >= MAX_TANKS || !sim->playerConnected[owner]) continue;
        for (t = 0; t < out->numTeams; t++) {
            if (out->teams[t].team == sim->lobbyPlayers[owner].teamNumber) {
                out->teams[t].bases++;
            }
        }
    }
    n = pillsGetNumPills(&sim->sim.pb);
    for (i = 1; i <= n; i++) {
        BYTE owner;
        if (pillsIsActive(&sim->sim.pb, i) == FALSE) continue;
        owner = pillsGetPillOwner(&sim->sim.pb, i);
        if (owner >= MAX_TANKS || !sim->playerConnected[owner]) continue;
        for (t = 0; t < out->numTeams; t++) {
            if (out->teams[t].team == sim->lobbyPlayers[owner].teamNumber) {
                out->teams[t].pills++;
            }
        }
    }
    return true;
}

void serverSimReportGameOver(ServerSim *sim, uint8_t reason) {
    WbnGameResult *result;

    if (sim == NULL) return;
    if (sim->state != serverStateRunning &&
        sim->state != serverStateGameOver) {
        return;
    }
    if (sim->roundResultReported) return;
    sim->roundResultReported = true;

    /* Nobody to tell: a single-player game, a LAN game, a server started
     * with WinBolo.net off. */
    if (!winbolonetIsRunning()) return;

    result = (WbnGameResult *)malloc(sizeof(*result));
    if (result == NULL) return;
    if (serverSimBuildGameResult(sim, reason, result)) {
        winbolonetServerSetGameOver(result);
    }
    free(result);
}
