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
 *  The bot pause and the game pause (server_sim.h): the
 *  manual pause of each target, set by the host, an admin
 *  or the server console, the seconds each pause has been
 *  on and the status line for the console. The bot manager
 *  reads botMgr.paused; serverSimLocalTick reads
 *  serverSimIsGamePaused and runs serverSimPausedGameFrame
 *  in place of the sim tick. Clients are told the state by
 *  CTRL_PAUSE_STATE, published here on each change of the
 *  flags.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#include "global.h"
#include "control_event.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"   /* the tick steps defined here */

/* Frames (20 ms) a second. serverSimPauseFrame runs once a frame. */
#define PAUSE_FRAMES_PER_SECOND 50u

static bool validTarget(SimPauseTarget target) {
    return target == SIM_PAUSE_BOTS || target == SIM_PAUSE_GAME;
}

static uint8_t computeFlags(const ServerSim *sim) {
    uint8_t flags = 0;
    if (sim->pause.manual[SIM_PAUSE_BOTS]) {
        flags |= SIM_PAUSE_FLAG_BOTS;
    }
    if (sim->pause.manual[SIM_PAUSE_GAME]) {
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
     * one named when both are on. A manual order is the only cause. The
     * timeout fields stay 0: no pause has a time limit, a countdown or a
     * player's count of pauses. */
    if ((sim->pause.flags & SIM_PAUSE_FLAG_GAME) != 0) {
        evt->u.pauseState.reason = SIM_PAUSE_REASON_MANUAL;
        evt->u.pauseState.who    = sim->pause.who[SIM_PAUSE_GAME];
    } else if ((sim->pause.flags & SIM_PAUSE_FLAG_BOTS) != 0) {
        evt->u.pauseState.reason = SIM_PAUSE_REASON_MANUAL;
        evt->u.pauseState.who    = sim->pause.who[SIM_PAUSE_BOTS];
    }
}

/* Bring the derived state up to date after any change: the flags, the
 * start frame of each pause that has just come on, the bot manager's flag,
 * a console line for each edge, and one CTRL_PAUSE_STATE to every
 * subscriber when the flags have changed. */
static void refreshPause(ServerSim *sim) {
    uint8_t before = sim->pause.flags;
    uint8_t after  = computeFlags(sim);
    sim->pause.flags = after;
    /* A game pause stops the bot tick as well, so the bots only need their
     * own flag for a bot pause; a game pause that is lifted while a bot
     * pause stays on leaves the bots stopped. */
    sim->botMgr.paused = (after & SIM_PAUSE_FLAG_BOTS) != 0;
    if (before == after) {
        return;
    }
    static const struct {
        uint8_t        flag;
        SimPauseTarget target;
        const char    *on;
        const char    *off;
    } kEdges[] = {
        { SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_BOTS, "AI players paused (manual).", "AI players resumed." },
        { SIM_PAUSE_FLAG_GAME, SIM_PAUSE_GAME, "Game paused (manual).",       "Game resumed." },
    };
    for (size_t i = 0; i < sizeof(kEdges) / sizeof(kEdges[0]); i++) {
        bool was = (before & kEdges[i].flag) != 0;
        bool is  = (after & kEdges[i].flag) != 0;
        if (was == is) {
            continue;
        }
        char msg[96];
        if (is) {
            sim->pause.sinceFrame[kEdges[i].target] = sim->pause.frames;
            snprintf(msg, sizeof(msg), "%s", kEdges[i].on);
        } else {
            snprintf(msg, sizeof(msg), "%s", kEdges[i].off);
        }
        serverSimConsoleMessage(msg);
    }
    /* Once for this change, after the console lines. Nothing sends it
     * again until the flags change: the control channel is reliable, and a
     * joiner is given it in its sync. */
    {
        ControlEvent evt;
        serverSimFillPauseStateEvent(sim, &evt);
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
    refreshPause(sim);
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
    snprintf(buf, bufSize, "paused (manual, %u s)",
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
    char bots[48];
    char game[48];
    formatTarget(sim, SIM_PAUSE_BOTS, bots, sizeof(bots));
    formatTarget(sim, SIM_PAUSE_GAME, game, sizeof(game));
    snprintf(buf, bufSize, "bots: %s; game: %s", bots, game);
}

void serverSimPauseFrame(ServerSim *sim) {
    if (sim == NULL) {
        return;
    }
    sim->pause.frames++;
}
