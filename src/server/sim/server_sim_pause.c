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
 *Name:          Server Simulation Pause
 *Filename:      server_sim_pause.c
 *Author:        John Morrison
 *Purpose:
 *  The bot pause and the game pause (server_sim.h). A
 *  pause has two causes: the manual pause of each target,
 *  set by the server console or -cmd-stdin, and,
 *  for the game only, no human player (-pausewhenempty):
 *  a no-lobby game that has not started waits for a human
 *  player, and the empty time after the last human player
 *  leaves ends in a new game or, with -noemptyreset, a
 *  pause where the game stands. Also the seconds each
 *  pause has been on and the status line for the console.
 *  The bot manager reads botMgr.paused; serverSimLocalTick
 *  reads
 *  serverSimIsGamePaused and runs serverSimPausedGameFrame
 *  in place of the sim tick. Clients are told the state by
 *  CTRL_PAUSE_STATE, published here on each change of the
 *  flags, the reason or who paused, and never on a timer.
 *  Spectators are sent it directly, outside the bus, by
 *  the spectator service (serverSpectatorSendPauseState in
 *  udp_server_spectator.c), on each change and again every
 *  2 seconds while the game is paused, as the sign of life
 *  that keeps their connection and their viewer's watchdog
 *  working. The recording is given a
 *  log_Pause record when a target's flag comes on and a
 *  log_Resume when it goes off, and the same two for the
 *  game client's single player freeze
 *  (serverSimNoteSoloFreeze). Also holds the Pauses per
 *  player setting.
 *********************************************************/

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>               /* SDL_GetTicks — the wall time of a pause */

#include "global.h"
#include "control_event.h"
#include "log.h"                    /* logAddEventHoldingThreadsMutex, log_Pause, log_Resume */
#include "pause_record.h"           /* the two records' payloads */
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"   /* the tick steps defined here */

/* Frames (20 ms) a second. serverSimPauseFrame runs once a frame. */
#define PAUSE_FRAMES_PER_SECOND 50u

/* The records carry the target as a SimPauseTarget. */
BOLO_STATIC_ASSERT(PAUSE_RECORD_TARGET_BOTS == (unsigned)SIM_PAUSE_BOTS &&
                   PAUSE_RECORD_TARGET_GAME == (unsigned)SIM_PAUSE_GAME,
                   pause_record_targets_match_sim_pause_targets);

static bool validTarget(SimPauseTarget target) {
    return target == SIM_PAUSE_BOTS || target == SIM_PAUSE_GAME;
}

/* Add a log_Pause (resume false) or log_Resume record to the recording and
 * the spectator stream. Every caller holds the threads mutex: the console
 * and -cmd-stdin and the game client's freeze run on
 * the main thread, where logAddEvent would drop the record, so this uses
 * logAddEventHoldingThreadsMutex (log.h). With no recording and no
 * spectator stream open it adds nothing, as logAddEvent does. */
static void writePauseRecord(bool resume, SimPauseTarget target, uint8_t who,
                             uint8_t reason, uint32_t lengthMs) {
    PauseRecord rec;
    uint8_t payload[RESUME_RECORD_BYTES];
    int len;

    rec.target   = (uint8_t)target;
    rec.who      = who;
    rec.reason   = reason;
    rec.lengthMs = lengthMs;
    len = resume ? pauseRecordEncodeResume(&rec, payload, (int)sizeof(payload))
                 : pauseRecordEncodePause(&rec, payload, (int)sizeof(payload));
    if (len > 0) {
        logAddEventHoldingThreadsMutex(resume ? log_Resume : log_Pause, 0, 0, 0,
                                       0, (unsigned short)len, (char *)payload);
    }
}

/* The cause holding a target's pause now: the manual pause when it is on,
 * else (only the game has a second cause) no human players. */
static uint8_t heldReasonNow(const ServerSim *sim, SimPauseTarget target) {
    return sim->pause.manual[target] ? (uint8_t)SIM_PAUSE_REASON_MANUAL
                                     : (uint8_t)SIM_PAUSE_REASON_NO_HUMANS;
}

static uint8_t computeFlags(const ServerSim *sim) {
    uint8_t flags = 0;
    if (sim->pause.manual[SIM_PAUSE_BOTS]) {
        flags |= SIM_PAUSE_FLAG_BOTS;
    }
    if (sim->pause.manual[SIM_PAUSE_GAME] || sim->pause.waiting) {
        flags |= SIM_PAUSE_FLAG_GAME;
    }
    return flags;
}

void serverSimFillPauseStateEvent(const ServerSim *sim, ControlEvent *evt) {
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_PAUSE_STATE;
    evt->u.pauseState.reason = SIM_PAUSE_REASON_NONE;
    evt->u.pauseState.who    = SIM_PAUSE_WHO_NONE;
    if (sim == NULL) {
        return;
    }
    evt->u.pauseState.flags = sim->pause.flags;
    /* The game pause is the one a player sees first, so its cause is the
     * one named when both are on. A game pause has two causes; when both
     * are on the manual one is named, because a human joining does not end
     * it. The bot pause is only ever manual. The timeout fields stay 0: no
     * pause has a time limit, a countdown or a player's count of pauses. */
    if ((sim->pause.flags & SIM_PAUSE_FLAG_GAME) != 0) {
        if (sim->pause.manual[SIM_PAUSE_GAME]) {
            evt->u.pauseState.reason = SIM_PAUSE_REASON_MANUAL;
            evt->u.pauseState.who    = sim->pause.who[SIM_PAUSE_GAME];
        } else {
            evt->u.pauseState.reason = SIM_PAUSE_REASON_NO_HUMANS;
            evt->u.pauseState.who    = SIM_PAUSE_WHO_NONE;
        }
    } else if ((sim->pause.flags & SIM_PAUSE_FLAG_BOTS) != 0) {
        evt->u.pauseState.reason = SIM_PAUSE_REASON_MANUAL;
        evt->u.pauseState.who    = sim->pause.who[SIM_PAUSE_BOTS];
    }
}

/* Bring the derived state up to date after any change: the flags, the
 * start frame of each pause that has just come on, the bot manager's flag,
 * a console line and a log_Pause or log_Resume record for each edge of the
 * flags, and one CTRL_PAUSE_STATE to every subscriber when the flags, the
 * reason or who differ from the last one published. changeWho is who made
 * this change: the slot or SIM_PAUSE_WHO_CONSOLE of a manual pause or
 * resume, SIM_PAUSE_WHO_NONE when the server changed the wait for a human
 * player itself. A log_Resume names it, with the cause that held the pause
 * until this change; a change of cause with no edge writes no record. */
static void refreshPause(ServerSim *sim, uint8_t changeWho) {
    uint8_t before = sim->pause.flags;
    uint8_t after  = computeFlags(sim);
    sim->pause.flags = after;
    /* A game pause stops the bot tick as well, so the bots only need their
     * own flag for a bot pause; a game pause that is lifted while a bot
     * pause stays on leaves the bots stopped. */
    sim->botMgr.paused = (after & SIM_PAUSE_FLAG_BOTS) != 0;
    if (before != after) {
        static const struct {
            uint8_t        flag;
            SimPauseTarget target;
            const char    *on;
            const char    *onNoHumans; /* the game coming on with no manual
                                          pause; NULL for the bots */
            const char    *off;
        } kEdges[] = {
            { SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_BOTS, "AI players paused (manual).",
              NULL, "AI players resumed." },
            { SIM_PAUSE_FLAG_GAME, SIM_PAUSE_GAME, "Game paused (manual).",
              "Game paused (no human players).", "Game resumed." },
        };
        for (size_t i = 0; i < sizeof(kEdges) / sizeof(kEdges[0]); i++) {
            bool was = (before & kEdges[i].flag) != 0;
            bool is  = (after & kEdges[i].flag) != 0;
            if (was == is) {
                continue;
            }
            char msg[96];
            SimPauseTarget target = kEdges[i].target;
            if (is) {
                sim->pause.sinceFrame[target] = sim->pause.frames;
                const char *text = kEdges[i].on;
                if (kEdges[i].onNoHumans != NULL &&
                    !sim->pause.manual[target]) {
                    text = kEdges[i].onNoHumans;
                }
                snprintf(msg, sizeof(msg), "%s", text);
                /* Who set it: the manual pause's who, or nobody for a wait
                 * for a human player. */
                sim->pause.startMs[target] = SDL_GetTicks();
                writePauseRecord(false, target,
                                 sim->pause.manual[target]
                                     ? sim->pause.who[target]
                                     : (uint8_t)SIM_PAUSE_WHO_NONE,
                                 heldReasonNow(sim, target), 0);
            } else {
                snprintf(msg, sizeof(msg), "%s", kEdges[i].off);
                /* heldReason is still the cause before this change; it is
                 * brought up to date below. */
                writePauseRecord(true, target, changeWho,
                                 sim->pause.heldReason[target],
                                 pauseRecordLengthMs(SDL_GetTicks() -
                                                     sim->pause.startMs[target]));
            }
            serverSimConsoleMessage(msg);
        }
    }
    /* The cause holding each pause that is on, for the log_Resume that ends
     * it. */
    if ((after & SIM_PAUSE_FLAG_BOTS) != 0) {
        sim->pause.heldReason[SIM_PAUSE_BOTS] = heldReasonNow(sim, SIM_PAUSE_BOTS);
    }
    if ((after & SIM_PAUSE_FLAG_GAME) != 0) {
        sim->pause.heldReason[SIM_PAUSE_GAME] = heldReasonNow(sim, SIM_PAUSE_GAME);
    }
    /* Once for each change, after the console lines. A change of cause
     * with the same flags (a manual game pause turned on or off while the
     * server also waits for a human player) is sent too, so clients name
     * the right cause. The bus is not sent it again until one of the three
     * changes: the control channel is reliable, and a joiner is given it in
     * its sync. (Spectators, off the bus, are also sent it every 2 seconds
     * while the game is paused; see serverSpectatorSendPauseState.) */
    {
        ControlEvent evt;
        serverSimFillPauseStateEvent(sim, &evt);
        uint8_t flags  = evt.u.pauseState.flags;
        uint8_t reason = (uint8_t)evt.u.pauseState.reason;
        uint8_t who    = evt.u.pauseState.who;
        bool changed = flags != sim->pause.sentFlags ||
                       (flags != 0 && (reason != sim->pause.sentReason ||
                                       who != sim->pause.sentWho));
        if (!changed) {
            return;
        }
        sim->pause.sentFlags  = flags;
        sim->pause.sentReason = reason;
        sim->pause.sentWho    = who;
        serverSimPublishControl(sim, &evt);
    }
}

bool serverSimSetManualPause(ServerSim *sim, SimPauseTarget target, bool on,
                             uint8_t who) {
    if (sim == NULL || !validTarget(target)) {
        return false;
    }
    if (sim->pause.manual[target] == on) {
        return false;
    }
    sim->pause.manual[target] = on;
    if (on) {
        sim->pause.who[target] = who;
    }
    refreshPause(sim, who);
    return true;
}

bool serverSimIsManualPause(const ServerSim *sim, SimPauseTarget target) {
    return sim != NULL && validTarget(target) && sim->pause.manual[target];
}

bool serverSimAreBotsPaused(const ServerSim *sim) {
    return sim != NULL && (sim->pause.flags & SIM_PAUSE_FLAG_BOTS) != 0;
}

bool serverSimIsGamePaused(const ServerSim *sim) {
    return sim != NULL && (sim->pause.flags & SIM_PAUSE_FLAG_GAME) != 0;
}

uint8_t serverSimGetPauseFlags(const ServerSim *sim) {
    return sim != NULL ? sim->pause.flags : 0;
}

uint32_t serverSimGetPauseSeconds(const ServerSim *sim, SimPauseTarget target) {
    if (sim == NULL || !validTarget(target)) {
        return 0;
    }
    uint8_t flag = (target == SIM_PAUSE_BOTS) ? SIM_PAUSE_FLAG_BOTS
                                              : SIM_PAUSE_FLAG_GAME;
    if ((sim->pause.flags & flag) == 0) {
        return 0;
    }
    return (sim->pause.frames - sim->pause.sinceFrame[target]) /
           PAUSE_FRAMES_PER_SECOND;
}

static void formatTarget(const ServerSim *sim, SimPauseTarget target,
                         char *buf, size_t bufSize) {
    uint8_t flag = (target == SIM_PAUSE_BOTS) ? SIM_PAUSE_FLAG_BOTS
                                              : SIM_PAUSE_FLAG_GAME;
    if ((sim->pause.flags & flag) == 0) {
        snprintf(buf, bufSize, "running");
        return;
    }
    /* Only the game has the second cause. */
    bool manual  = sim->pause.manual[target];
    bool noHuman = (target == SIM_PAUSE_GAME) && sim->pause.waiting;
    const char *cause = (manual && noHuman) ? "manual + no human players"
                        : noHuman           ? "no human players"
                                            : "manual";
    snprintf(buf, bufSize, "paused (%s, %u s)", cause,
             (unsigned)serverSimGetPauseSeconds(sim, target));
}

void serverSimFormatPauseStatus(const ServerSim *sim, char *buf, size_t bufSize) {
    if (buf == NULL || bufSize == 0) {
        return;
    }
    if (sim == NULL) {
        buf[0] = '\0';
        return;
    }
    char bots[64];
    char game[64];
    formatTarget(sim, SIM_PAUSE_BOTS, bots, sizeof(bots));
    formatTarget(sim, SIM_PAUSE_GAME, game, sizeof(game));
    snprintf(buf, bufSize, "bots: %s; game: %s; pause when empty: %s", bots,
             game, sim->pause.whenEmpty ? "on" : "off");
}

void serverSimSetPauseWhenEmpty(ServerSim *sim, bool on) {
    if (sim == NULL) {
        return;
    }
    sim->pause.whenEmpty = on;
    /* Turning it on waits for the next frame, which decides from the game
     * and the players. Turning it off ends a wait at once, and stops the
     * count of the empty time after the last human player left. */
    if (!on) {
        sim->pause.emptyFrames = -1;
    }
    if (!on && sim->pause.waiting) {
        sim->pause.waiting = false;
        refreshPause(sim, SIM_PAUSE_WHO_NONE);
    }
}

bool serverSimGetPauseWhenEmpty(const ServerSim *sim) {
    return sim != NULL && sim->pause.whenEmpty;
}

void serverSimSetPauseWhenEmptyNewGame(ServerSim *sim, bool newGame) {
    if (sim == NULL) {
        return;
    }
    sim->pause.newGameWhenEmpty = newGame;
}

void serverSimSetPausesPerPlayer(ServerSim *sim, uint8_t count) {
    if (sim == NULL) {
        return;
    }
    if (count > SIM_PAUSES_PER_PLAYER_MAX) {
        count = SIM_PAUSES_PER_PLAYER_MAX;
    }
    sim->pause.perPlayer = count;
}

uint8_t serverSimGetPausesPerPlayer(const ServerSim *sim) {
    return sim != NULL ? sim->pause.perPlayer : 0;
}

/* Not counting: emptyFrames at 0 or less. -1 marks a count stopped, as
 * emptyResetTicks does for the lobby empty reset. */
static void stopEmptyCount(ServerSim *sim) {
    sim->pause.emptyFrames = -1;
}

bool serverSimPauseWhenEmptyCheck(ServerSim *sim) {
    if (sim == NULL) {
        return false;
    }
    /* A lobby server has its own empty reset (serverSimCheckEmptyReset), and
     * only a running game is counted. Nothing is changed here: turning the
     * setting off stops a count (serverSimSetPauseWhenEmpty), and a game
     * that leaves the running state comes back at tick 0, which stops one
     * below. */
    if (!sim->pause.whenEmpty || sim->lobbyEnabled ||
        sim->state != serverStateRunning) {
        return false;
    }
    /* A human player is here: the game is one that has had a human, and a
     * count under way stops, so the time starts again when they leave. */
    if (serverSimGetNumHumans(sim) > 0) {
        sim->pause.gameHadHuman = true;
        stopEmptyCount(sim);
        return false;
    }
    /* No human player. Nothing to count in a game that is already waiting,
     * one that never had a human player, or one at tick 0, which the next
     * frame makes wait (serverSimPauseFrame): a new game started by a map
     * rotation in this frame is at tick 0 and still carries the last game's
     * gameHadHuman until then. */
    if (sim->pause.waiting || !sim->pause.gameHadHuman ||
        serverSimGetTick(sim) == 0) {
        stopEmptyCount(sim);
        return false;
    }
    if (sim->pause.emptyFrames <= 0) {
        int minutes = sim->emptyResetMinutes;
        char msg[96];
        sim->pause.emptyFrames =
            (int32_t)minutes * 60 * (int32_t)PAUSE_FRAMES_PER_SECOND;
        snprintf(msg, sizeof(msg), "No human players. %s %d minute%s.",
                 sim->pause.newGameWhenEmpty ? "A new game starts in"
                                             : "The game pauses in",
                 minutes, minutes == 1 ? "" : "s");
        serverSimConsoleMessage(msg);
    }
    /* Wall frames: the count goes on while a manual pause holds the game. */
    sim->pause.emptyFrames--;
    if (sim->pause.emptyFrames > 0) {
        return false;
    }
    stopEmptyCount(sim);
    sim->pause.gameHadHuman = false;
    if (sim->pause.newGameWhenEmpty) {
        return true;
    }
    /* -noemptyreset: pause the game where it stands. decideWaiting keeps
     * the wait on a game past tick 0 until a human player connects. */
    sim->pause.waiting = true;
    refreshPause(sim, SIM_PAUSE_WHO_NONE);
    return false;
}

bool serverSimIsPausedForEmpty(const ServerSim *sim) {
    return sim != NULL && sim->pause.waiting;
}

/* Whether the game should wait for a human player this frame. Only a
 * no-lobby running game waits: a lobby already waits for players. A human
 * player ends the wait, and the game goes on from the tick it stood at; a
 * game that has not started (tick 0) with none begins it; a game that has
 * run keeps what it had, so the last human leaving does not pause it
 * (serverSimPauseWhenEmptyCheck decides what happens after that).
 * serverSimGetNumHumans counts connected slots that are not bots, and a
 * spectator holds no slot. A wait at tick 0 is the start of a game, however
 * that game was started, so it is also where the game's record of having
 * had a human player is cleared. */
static bool decideWaiting(ServerSim *sim) {
    if (!sim->pause.whenEmpty || sim->lobbyEnabled ||
        sim->state != serverStateRunning) {
        return false;
    }
    if (serverSimGetNumHumans(sim) > 0) {
        return false;
    }
    if (serverSimGetTick(sim) == 0) {
        sim->pause.gameHadHuman = false;
        return true;
    }
    return sim->pause.waiting;
}

void serverSimPauseFrame(ServerSim *sim) {
    if (sim == NULL) {
        return;
    }
    sim->pause.frames++;
    bool waiting = decideWaiting(sim);
    if (waiting != sim->pause.waiting) {
        sim->pause.waiting = waiting;
        refreshPause(sim, SIM_PAUSE_WHO_NONE);
    }
}

void serverSimNoteSoloFreeze(ServerSim *sim, bool on) {
    if (sim == NULL || sim->pause.soloFrozen == on) {
        return;
    }
    sim->pause.soloFrozen = on;
    if (on) {
        sim->pause.soloStartMs = SDL_GetTicks();
        writePauseRecord(false, SIM_PAUSE_GAME, SIM_PAUSE_WHO_NONE,
                         SIM_PAUSE_REASON_SINGLE_PLAYER, 0);
    } else {
        writePauseRecord(true, SIM_PAUSE_GAME, SIM_PAUSE_WHO_NONE,
                         SIM_PAUSE_REASON_SINGLE_PLAYER,
                         pauseRecordLengthMs(SDL_GetTicks() -
                                             sim->pause.soloStartMs));
    }
}
