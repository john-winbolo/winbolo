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
 *  pause has up to three causes: the manual pause of each target,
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
 *  flags, the reason or who paused, whether a player's
 *  pause countdown or the cooldown is running, the Pauses
 *  per player setting or any player's pauses left, and
 *  never on a timer.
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
 *  player setting and the game's third cause, a player's
 *  own pause (serverSimPlayerPause): each player's count
 *  kept by slot and cleared when its player leaves, the
 *  time limit, the countdown that ends it and the cooldown
 *  after it.
 *********************************************************/

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>               /* SDL_GetTicks — the wall time of a pause */

#include "global.h"
#include "control_event.h"
#include "log.h"                    /* logAddEventHoldingThreadsMutex, log_Pause, log_Resume */
#include "pause_record.h"           /* the two records' payloads */
#include "players.h"                /* playersGetPlayerName — the console lines */
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"   /* the tick steps defined here */

/* Frames (20 ms) a second. serverSimPauseFrame runs once a frame. */
#define PAUSE_FRAMES_PER_SECOND 50u

/* The limits of a player's pause (pause_state.h) in frames. */
#define TIMEOUT_MAX_FRAMES \
    ((uint32_t)SIM_TIMEOUT_MAX_SECONDS * PAUSE_FRAMES_PER_SECOND)
#define TIMEOUT_OTHERS_RESUME_FRAMES \
    ((uint32_t)SIM_TIMEOUT_OTHERS_RESUME_SECONDS * PAUSE_FRAMES_PER_SECOND)
#define TIMEOUT_COUNTDOWN_FRAMES \
    ((uint32_t)SIM_TIMEOUT_COUNTDOWN_SECONDS * PAUSE_FRAMES_PER_SECOND)
#define TIMEOUT_COOLDOWN_FRAMES \
    ((uint32_t)SIM_TIMEOUT_COOLDOWN_SECONDS * PAUSE_FRAMES_PER_SECOND)

/* Whole seconds in a count of frames, rounded up. */
static uint32_t framesToSecondsUp(uint32_t frames) {
    return (frames + PAUSE_FRAMES_PER_SECOND - 1u) / PAUSE_FRAMES_PER_SECOND;
}

/* The name of the player in a slot, for the console, or "slot N" when the
 * seat has none. */
static void slotName(const ServerSim *sim, uint8_t slot, char *buf,
                     size_t bufSize) {
    buf[0] = '\0';
    if (slot < MAX_TANKS) {
        playersGetPlayerName((players *)&sim->sim.plyrs, slot, buf, bufSize,
                             TRUE);
    }
    if (buf[0] == '\0') {
        snprintf(buf, bufSize, "slot %u", (unsigned)slot);
    }
}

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
 * else (only the game has more causes) a player's pause, else no human
 * players. */
static uint8_t heldReasonNow(const ServerSim *sim, SimPauseTarget target) {
    if (sim->pause.manual[target]) {
        return (uint8_t)SIM_PAUSE_REASON_MANUAL;
    }
    if (target == SIM_PAUSE_GAME && sim->pause.timeout.on) {
        return (uint8_t)SIM_PAUSE_REASON_PLAYER;
    }
    return (uint8_t)SIM_PAUSE_REASON_NO_HUMANS;
}

/* Who holds a target's pause now, in the same order: the manual pause's
 * who, the player whose pause is on, or nobody for a wait for a human
 * player. */
static uint8_t heldWhoNow(const ServerSim *sim, SimPauseTarget target) {
    if (sim->pause.manual[target]) {
        return sim->pause.who[target];
    }
    if (target == SIM_PAUSE_GAME && sim->pause.timeout.on) {
        return sim->pause.timeout.slot;
    }
    return (uint8_t)SIM_PAUSE_WHO_NONE;
}

static uint8_t computeFlags(const ServerSim *sim) {
    uint8_t flags = 0;
    if (sim->pause.manual[SIM_PAUSE_BOTS]) {
        flags |= SIM_PAUSE_FLAG_BOTS;
    }
    if (sim->pause.manual[SIM_PAUSE_GAME] || sim->pause.waiting ||
        sim->pause.timeout.on) {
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
     * one named when both are on. A game pause has three causes; the manual
     * one is named first, because neither a player's resume nor a human
     * joining ends it, then a player's pause, then no human players. The
     * bot pause is only ever manual. */
    if ((sim->pause.flags & SIM_PAUSE_FLAG_GAME) != 0) {
        if (sim->pause.manual[SIM_PAUSE_GAME]) {
            evt->u.pauseState.reason = SIM_PAUSE_REASON_MANUAL;
            evt->u.pauseState.who    = sim->pause.who[SIM_PAUSE_GAME];
        } else if (sim->pause.timeout.on) {
            evt->u.pauseState.reason = SIM_PAUSE_REASON_PLAYER;
            evt->u.pauseState.who    = sim->pause.timeout.slot;
        } else {
            evt->u.pauseState.reason = SIM_PAUSE_REASON_NO_HUMANS;
            evt->u.pauseState.who    = SIM_PAUSE_WHO_NONE;
        }
    } else if ((sim->pause.flags & SIM_PAUSE_FLAG_BOTS) != 0) {
        evt->u.pauseState.reason = SIM_PAUSE_REASON_MANUAL;
        evt->u.pauseState.who    = sim->pause.who[SIM_PAUSE_BOTS];
    }
    /* A player's pause, also when a manual pause is the one named above.
     * The countdown reads at least 1 while it runs: its last frame rounds
     * to 0, and a 0 would say it had ended before the game starts again. */
    if (sim->pause.timeout.on) {
        if (sim->pause.timeout.counting) {
            uint32_t countdown = serverSimGetPlayerTimeoutCountdown(sim);
            evt->u.pauseState.countdownSec =
                (uint8_t)(countdown > 0 ? countdown : 1);
        } else {
            evt->u.pauseState.timeLeftSec =
                (uint16_t)serverSimGetPlayerTimeoutSecondsLeft(sim);
        }
    }
    evt->u.pauseState.cooldownSec =
        (uint8_t)serverSimGetPlayerPauseCooldown(sim);
    evt->u.pauseState.pausesPerPlayer = sim->pause.perPlayer;
    if (sim->pause.perPlayer > 0) {
        for (uint8_t slot = 0; slot < MAX_TANKS; slot++) {
            evt->u.pauseState.pausesLeft[slot] =
                serverSimGetPlayerPausesLeft(sim, slot);
        }
    }
}

/* Publish one CTRL_PAUSE_STATE to every subscriber when the state differs
 * from the last one published: the flags; with a pause on, the reason or
 * who; whether the countdown is running; whether the cooldown is running;
 * the setting; any slot's pauses left. The seconds themselves are not
 * compared, because the client counts them down. The bus is not sent it
 * again until one of these changes: the control channel is reliable, and a
 * joiner is given it in its sync. (Spectators, off the bus, are also sent
 * it every 2 seconds while the game is paused; see
 * serverSpectatorSendPauseState.) With the setting at 0 and no player's
 * pause none of the terms after the reason and who can change. */
static void publishPauseState(ServerSim *sim) {
    ControlEvent evt;
    serverSimFillPauseStateEvent(sim, &evt);
    uint8_t flags     = evt.u.pauseState.flags;
    uint8_t reason    = (uint8_t)evt.u.pauseState.reason;
    uint8_t who       = evt.u.pauseState.who;
    bool    countdown = evt.u.pauseState.countdownSec != 0;
    bool    cooldown  = evt.u.pauseState.cooldownSec != 0;
    bool changed = flags != sim->pause.sentFlags ||
                   (flags != 0 && (reason != sim->pause.sentReason ||
                                   who != sim->pause.sentWho)) ||
                   countdown != sim->pause.sentCountdown ||
                   cooldown != sim->pause.sentCooldown ||
                   evt.u.pauseState.pausesPerPlayer != sim->pause.sentPerPlayer ||
                   memcmp(evt.u.pauseState.pausesLeft, sim->pause.sentPausesLeft,
                          sizeof(sim->pause.sentPausesLeft)) != 0;
    if (!changed) {
        return;
    }
    sim->pause.sentFlags     = flags;
    sim->pause.sentReason    = reason;
    sim->pause.sentWho       = who;
    sim->pause.sentCountdown = countdown;
    sim->pause.sentCooldown  = cooldown;
    sim->pause.sentPerPlayer = evt.u.pauseState.pausesPerPlayer;
    memcpy(sim->pause.sentPausesLeft, evt.u.pauseState.pausesLeft,
           sizeof(sim->pause.sentPausesLeft));
    serverSimPublishControl(sim, &evt);
}

/* Bring the derived state up to date after any change: the flags, the
 * start frame of each pause that has just come on, the bot manager's flag,
 * a console line and a log_Pause or log_Resume record for each edge of the
 * flags, and one CTRL_PAUSE_STATE to every subscriber when the state differs
 * from the last one published (publishPauseState). changeWho is who made
 * this change: the slot or SIM_PAUSE_WHO_CONSOLE of a manual pause or
 * resume, SIM_PAUSE_WHO_NONE when the server changed the wait for a human
 * player itself, and for the end of a player's pause the one who resumed
 * it. A log_Resume names it, with the cause that held the pause until this
 * change, or for a player's pause the reason it ended; a change of cause
 * with no edge writes no record. */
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
                                          pause and no player's pause (that
                                          line names the player); NULL for
                                          the bots */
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
            char msg[128];
            SimPauseTarget target = kEdges[i].target;
            if (is) {
                sim->pause.sinceFrame[target] = sim->pause.frames;
                const char *text = kEdges[i].on;
                if (kEdges[i].onNoHumans != NULL &&
                    !sim->pause.manual[target]) {
                    text = kEdges[i].onNoHumans;
                }
                snprintf(msg, sizeof(msg), "%s", text);
                if (heldReasonNow(sim, target) == SIM_PAUSE_REASON_PLAYER) {
                    char name[PLAYER_NAME_LEN];
                    slotName(sim, sim->pause.timeout.slot, name, sizeof(name));
                    snprintf(msg, sizeof(msg), "Game paused (player %s).", name);
                }
                /* Who set it: the manual pause's who, the player whose
                 * pause it is, or nobody for a wait for a human player. */
                sim->pause.startMs[target] = SDL_GetTicks();
                writePauseRecord(false, target, heldWhoNow(sim, target),
                                 heldReasonNow(sim, target), 0);
            } else {
                snprintf(msg, sizeof(msg), "%s", kEdges[i].off);
                /* heldReason is still the cause before this change; it is
                 * brought up to date below. A player's pause names the
                 * reason it ended instead. */
                uint8_t reason = sim->pause.heldReason[target];
                if (reason == SIM_PAUSE_REASON_PLAYER) {
                    reason = sim->pause.timeout.endReason;
                }
                writePauseRecord(true, target, changeWho, reason,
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
     * the right cause. */
    publishPauseState(sim);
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
    /* Only the game has the other causes. Each cause that is on is named,
     * in the order the pause event names them. */
    bool manual  = sim->pause.manual[target];
    bool player  = (target == SIM_PAUSE_GAME) && sim->pause.timeout.on;
    bool noHuman = (target == SIM_PAUSE_GAME) && sim->pause.waiting;
    char cause[128];
    size_t len = 0;
    cause[0] = '\0';
    if (manual || (!player && !noHuman)) {
        len += (size_t)snprintf(cause + len, sizeof(cause) - len, "manual");
    }
    if (player && len < sizeof(cause)) {
        char name[PLAYER_NAME_LEN];
        slotName(sim, sim->pause.timeout.slot, name, sizeof(name));
        len += (size_t)snprintf(cause + len, sizeof(cause) - len, "%splayer %s",
                                len > 0 ? " + " : "", name);
    }
    if (noHuman && len < sizeof(cause)) {
        (void)snprintf(cause + len, sizeof(cause) - len, "%sno human players",
                       len > 0 ? " + " : "");
    }
    unsigned seconds = (unsigned)serverSimGetPauseSeconds(sim, target);
    if (!player) {
        snprintf(buf, bufSize, "paused (%s, %u s)", cause, seconds);
    } else if (sim->pause.timeout.counting) {
        snprintf(buf, bufSize, "paused (%s, %u s, countdown %u s)", cause,
                 seconds, (unsigned)serverSimGetPlayerTimeoutCountdown(sim));
    } else {
        snprintf(buf, bufSize, "paused (%s, %u s, %u s left)", cause, seconds,
                 (unsigned)serverSimGetPlayerTimeoutSecondsLeft(sim));
    }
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
    char game[192];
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

bool serverSimPauseWhenEmptyIsOn(const ServerSim *sim) {
    return sim != NULL && sim->pause.whenEmpty && !sim->lobbyEnabled;
}

bool serverSimPauseWhenEmptyQuits(const ServerSim *sim) {
    /* -maprotate never quits for being empty (the empty-server rotation in
     * serverInstanceTick reads it first too), so -autoclose quits only
     * without it. */
    return sim != NULL && sim->autoCloseOnEmpty &&
           !serverSimIsMapRotateEnabled(sim);
}

bool serverSimPauseWhenEmptyCheck(ServerSim *sim) {
    bool quits;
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
    quits = serverSimPauseWhenEmptyQuits(sim);
    if (sim->pause.emptyFrames <= 0) {
        int minutes = sim->emptyResetMinutes;
        char msg[96];
        sim->pause.emptyFrames =
            (int32_t)minutes * 60 * (int32_t)PAUSE_FRAMES_PER_SECOND;
        snprintf(msg, sizeof(msg), "No human players. %s %d minute%s.",
                 quits ? "The server closes in"
                 : sim->pause.newGameWhenEmpty ? "A new game starts in"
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
    /* -autoclose quits the server, with -noemptyreset too: the server is
     * asked to quit once it has no human players, and a game paused with
     * nobody to resume it would keep it open. The caller decides which of
     * the two to do (serverSimPauseWhenEmptyQuits). */
    if (sim->pause.newGameWhenEmpty || quits) {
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

/* ── A player's own pause ───────────────────────────────────────────── */

/* A connected human player with a tank: the only seat that may pause the
 * game or resume a player's pause. A spectator holds no slot. */
static bool slotMayPause(const ServerSim *sim, uint8_t slot) {
    return slot < MAX_TANKS && sim->playerConnected[slot] &&
           !serverSimIsBot((ServerSim *)sim, slot) &&
           sim->sim.tanks[slot] != NULL;
}

/* The pauses the player in this slot has left in this game. */
static uint8_t pausesLeft(const ServerSim *sim, uint8_t slot) {
    uint8_t perPlayer = sim->pause.perPlayer;
    uint8_t used      = sim->pause.timeout.used[slot];
    return used < perPlayer ? (uint8_t)(perPlayer - used) : 0;
}

/* Count one pause against the player in this slot. The caller has checked
 * that they have one left. */
static void countPause(ServerSim *sim, uint8_t slot) {
    sim->pause.timeout.used[slot]++;
}

/* Start the countdown that ends a player's pause. reason is why it ends
 * (SIM_PAUSE_REASON_PLAYER, _TIME_LIMIT or _PAUSER_LEFT) and resumer who
 * ended it, for the log_Resume. The game stays paused through the
 * countdown, so the flags, the reason and who do not change here. */
static void startCountdown(ServerSim *sim, uint8_t reason, uint8_t resumer) {
    struct SimPlayerTimeout *t = &sim->pause.timeout;
    char name[PLAYER_NAME_LEN];
    char msg[160];
    t->counting        = true;
    t->countdownFrames = TIMEOUT_COUNTDOWN_FRAMES;
    t->endReason       = reason;
    t->resumer         = resumer;
    if (reason == SIM_PAUSE_REASON_TIME_LIMIT) {
        snprintf(msg, sizeof(msg),
                 "Game resumes in %d seconds (the pause reached %d minutes).",
                 SIM_TIMEOUT_COUNTDOWN_SECONDS, SIM_TIMEOUT_MAX_SECONDS / 60);
    } else if (reason == SIM_PAUSE_REASON_PAUSER_LEFT) {
        slotName(sim, t->slot, name, sizeof(name));
        snprintf(msg, sizeof(msg),
                 "Game resumes in %d seconds (%s, who paused it, left).",
                 SIM_TIMEOUT_COUNTDOWN_SECONDS, name);
    } else if (resumer == SIM_PAUSE_WHO_CONSOLE) {
        snprintf(msg, sizeof(msg),
                 "Game resumes in %d seconds (resumed from the console).",
                 SIM_TIMEOUT_COUNTDOWN_SECONDS);
    } else {
        slotName(sim, resumer, name, sizeof(name));
        snprintf(msg, sizeof(msg), "Game resumes in %d seconds (resumed by %s).",
                 SIM_TIMEOUT_COUNTDOWN_SECONDS, name);
    }
    serverSimConsoleMessage(msg);
}

/* A player's pause turns off: the game resumes unless another cause holds
 * it. cooldown starts the time in which nobody may pause; a pause cleared
 * because its game ended has none. */
static void endTimeout(ServerSim *sim, bool cooldown) {
    struct SimPlayerTimeout *t = &sim->pause.timeout;
    t->on              = false;
    t->counting        = false;
    t->countdownFrames = 0;
    t->cooldownFrames  = cooldown ? TIMEOUT_COOLDOWN_FRAMES : 0;
    refreshPause(sim, t->resumer);
}

/* The game a player's pause was in has ended or left the running state:
 * the pause turns off at once, with no countdown. The log_Resume names
 * nobody, with the player reason. */
static void clearTimeout(ServerSim *sim) {
    sim->pause.timeout.endReason = SIM_PAUSE_REASON_PLAYER;
    sim->pause.timeout.resumer   = SIM_PAUSE_WHO_NONE;
    endTimeout(sim, false);
}

/* One frame of a player's pause: the cooldown after one, the time limit,
 * the countdown and its end. A countdown started this frame or between
 * frames runs for the next TIMEOUT_COUNTDOWN_FRAMES frames, all paused, and
 * the pause turns off at the start of the frame after them, which then runs
 * a tick. */
static void playerTimeoutFrame(ServerSim *sim) {
    struct SimPlayerTimeout *t = &sim->pause.timeout;
    if (!t->on) {
        if (t->cooldownFrames > 0) {
            t->cooldownFrames--;
        }
        return;
    }
    if (sim->state != serverStateRunning) {
        clearTimeout(sim);
        return;
    }
    if (t->counting) {
        if (t->countdownFrames > 0) {
            t->countdownFrames--;
            return;
        }
        endTimeout(sim, true);
        return;
    }
    /* serverSimPauseNotePlayerLeft starts the countdown when the pauser
     * leaves; a seat emptied some other way is caught here. */
    if (!sim->playerConnected[t->slot]) {
        startCountdown(sim, SIM_PAUSE_REASON_PAUSER_LEFT, SIM_PAUSE_WHO_NONE);
        return;
    }
    if (sim->pause.frames - t->startFrame >= TIMEOUT_MAX_FRAMES) {
        startCountdown(sim, SIM_PAUSE_REASON_TIME_LIMIT, SIM_PAUSE_WHO_NONE);
    }
}

SimPlayerPauseResult serverSimPlayerPause(ServerSim *sim, uint8_t slot,
                                          bool paused) {
    if (sim == NULL) {
        return SIM_PLAYER_PAUSE_NOT_PLAYER;
    }
    if (sim->pause.perPlayer == 0) {
        return SIM_PLAYER_PAUSE_OFF;
    }
    /* The state before the seat, so a request from the lobby or the start
     * countdown is answered as one outside a game whatever the seat holds. */
    if (sim->state != serverStateRunning || sim->startDelay > 0) {
        return SIM_PLAYER_PAUSE_NOT_IN_GAME;
    }
    if (!slotMayPause(sim, slot)) {
        return SIM_PLAYER_PAUSE_NOT_PLAYER;
    }
    struct SimPlayerTimeout *t = &sim->pause.timeout;
    if (!paused) {
        /* Only a player's pause can be resumed by a player, and only once:
         * a console pause or the wait for a human player is never ended
         * here. */
        if (!t->on || t->counting) {
            return SIM_PLAYER_PAUSE_ALREADY;
        }
        if (slot != t->slot &&
            sim->pause.frames - t->startFrame < TIMEOUT_OTHERS_RESUME_FRAMES) {
            return SIM_PLAYER_PAUSE_TOO_SOON;
        }
        startCountdown(sim, SIM_PAUSE_REASON_PLAYER, slot);
        return SIM_PLAYER_PAUSE_OK;
    }
    if ((sim->pause.flags & SIM_PAUSE_FLAG_GAME) != 0 || t->on) {
        return SIM_PLAYER_PAUSE_ALREADY;
    }
    if (t->cooldownFrames > 0) {
        return SIM_PLAYER_PAUSE_COOLDOWN;
    }
    if (pausesLeft(sim, slot) == 0) {
        return SIM_PLAYER_PAUSE_NONE_LEFT;
    }
    countPause(sim, slot);
    t->on              = true;
    t->slot            = slot;
    t->startFrame      = sim->pause.frames;
    t->counting        = false;
    t->countdownFrames = 0;
    t->endReason       = SIM_PAUSE_REASON_NONE;
    t->resumer         = SIM_PAUSE_WHO_NONE;
    refreshPause(sim, slot);
    return SIM_PLAYER_PAUSE_OK;
}

uint8_t serverSimGetPlayerPausesLeft(const ServerSim *sim, uint8_t slot) {
    if (sim == NULL || !slotMayPause(sim, slot)) {
        return 0;
    }
    return pausesLeft(sim, slot);
}

bool serverSimIsPlayerTimeout(const ServerSim *sim) {
    return sim != NULL && sim->pause.timeout.on;
}

uint8_t serverSimGetPlayerTimeoutSlot(const ServerSim *sim) {
    return serverSimIsPlayerTimeout(sim) ? sim->pause.timeout.slot
                                         : (uint8_t)SIM_PAUSE_WHO_NONE;
}

uint32_t serverSimGetPlayerTimeoutSecondsLeft(const ServerSim *sim) {
    if (!serverSimIsPlayerTimeout(sim) || sim->pause.timeout.counting) {
        return 0;
    }
    uint32_t held = sim->pause.frames - sim->pause.timeout.startFrame;
    return held < TIMEOUT_MAX_FRAMES
               ? framesToSecondsUp(TIMEOUT_MAX_FRAMES - held)
               : 0;
}

uint32_t serverSimGetPlayerTimeoutCountdown(const ServerSim *sim) {
    if (!serverSimIsPlayerTimeout(sim) || !sim->pause.timeout.counting) {
        return 0;
    }
    return framesToSecondsUp(sim->pause.timeout.countdownFrames);
}

uint32_t serverSimGetPlayerPauseCooldown(const ServerSim *sim) {
    return sim != NULL ? framesToSecondsUp(sim->pause.timeout.cooldownFrames)
                       : 0;
}

bool serverSimConsoleEndPlayerPause(ServerSim *sim) {
    if (!serverSimIsPlayerTimeout(sim) || sim->pause.timeout.counting) {
        return false;
    }
    startCountdown(sim, SIM_PAUSE_REASON_PLAYER, SIM_PAUSE_WHO_CONSOLE);
    return true;
}

void serverSimPauseResetGame(ServerSim *sim) {
    if (sim == NULL) {
        return;
    }
    if (sim->pause.timeout.on) {
        clearTimeout(sim);
    }
    sim->pause.timeout.cooldownFrames = 0;
    memset(sim->pause.timeout.used, 0, sizeof(sim->pause.timeout.used));
}

void serverSimPauseEndForGameOver(ServerSim *sim) {
    if (sim == NULL || !sim->pause.timeout.on) {
        return;
    }
    clearTimeout(sim);
}

void serverSimPauseNotePlayerLeft(ServerSim *sim, BYTE slot) {
    if (sim == NULL || slot >= MAX_TANKS) {
        return;
    }
    /* The count belongs to the player, not the slot: whoever takes the slot
     * next, or this player joining again, has every pause. */
    sim->pause.timeout.used[slot] = 0;
    if (sim->pause.timeout.on && !sim->pause.timeout.counting &&
        sim->pause.timeout.slot == slot) {
        startCountdown(sim, SIM_PAUSE_REASON_PAUSER_LEFT, SIM_PAUSE_WHO_NONE);
    }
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
    playerTimeoutFrame(sim);
    /* The changes refreshPause does not see: a countdown that has started,
     * a cooldown that has ended, the setting, a player who joins or leaves
     * or gets a tank, and a new game that gives every player their pauses
     * again. */
    publishPauseState(sim);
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
