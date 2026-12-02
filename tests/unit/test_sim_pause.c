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

/* The bot pause and the game pause (server_sim_pause.c):
 *
 *  - the manual pause, which a human join does not end;
 *  - CMD_PAUSE_SET: refused from every sender (the host slot, a guest, an
 *    open-host guest, a player with the admin flag, a bot), its wire packet,
 *    a UDP client's next command still taken after one is refused, and the
 *    status line;
 *  - a paused bot: no overrun counted, no budget kill, a brake-only input;
 *  - the game pause: the world is the same before and after, the queued
 *    inputs are taken off, and the clock stands still;
 *  - (a recording with a game pause in it is in test_log_roundtrip.c);
 *  - CTRL_PAUSE_STATE: one event per change of the flags and none on a
 *    timer, one in a join sync while a pause is on and none without, and
 *    the client keeping what the last one said;
 *  - a UDP client over the loopback harness: its own tank stays where the
 *    server has it while the game is paused, and a client joining a paused
 *    game is told so;
 *  - two UDP clients and a player's pause sent by one of them: both are
 *    told who paused and the time left, neither tank moves, the other
 *    player's early resume is refused, and the pauser's resume runs the
 *    countdown on both before the tanks move again;
 *  - the same two clients through a player's pause longer than the server's
 *    client timeout: one that runs to its 2 minute limit with both clients
 *    kept connected, and one whose pauser stops sending and is dropped,
 *    which starts the countdown for the other;
 *  - two UDP clients on a lobby server voting to go back to the lobby in a
 *    player's pause: the vote passes, both are shown the return-to-lobby
 *    countdown, and both reach the lobby with no resume and no pause shown;
 *  - -pausewhenempty: a no-lobby game that has not started waits for a
 *    human player, a bot or a spectator does not start it, a lobby server
 *    never waits, the cause named with a manual pause on as well, and the
 *    setting changes nothing in a game it never pauses;
 *  - a spectator over the loopback harness is told the pause state once for
 *    each change and again every 100 frames while the game is paused (not
 *    for a bot pause alone), on the delayed feed and in the live lobby, when
 *    it joins a paused game and while the server waits for a human player,
 *    at once when a player's pause countdown starts, and stays connected through a pause longer than the server's spectator
 *    timeout; the Log Viewer's seam reads the state and a count of events,
 *    and the note's lines are chosen from it;
 *  - the empty time after the last human player leaves
 *    (serverSimPauseWhenEmptyCheck): a human who comes back plays on in the
 *    same game and the time starts again, a game that never had a human
 *    never ends one, -noemptyreset pauses the game where it stands, and with
 *    the setting off or a lobby nothing is counted. The new game the
 *    lifecycle starts is in test_pause_when_empty_reset.c. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>               /* SDL_GetTicks: the clients' pause times */

#include "global.h"
#include "bolo_rand.h"
#include "control_event.h"
#include "client_command.h"
#include "everard_map.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "tank.h"
#include "lgm.h"
#include "players.h"
#include "player_flags.h"
#include "bot_manager.h"
#include "input_packet.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"
#include "transport_command_codec.h"
#include "threads.h"
#include "client_sim.h"
#include "client_sim_internal.h"
#include "client_sim_control.h"     /* clientSimApplyControl */
#include "client_net.h"             /* clientBuildInputPacket, clientSimNetSendInput */
#include "client_connect_state.h"
#include "client_enums.h"           /* tankButton */
#include "spectator_drain.h"        /* specDrainServerPause */
#include "log.h"                    /* logCreate, logStart, logStop, logDestroy */
#include "server_lifecycle.h"       /* serverInstanceCreateSpectatorRing */
#include "transport_udp.h"          /* transportUdpServerGetSpectatorCount */
#include "lang.h"                   /* langPauseNoteLines, STR_PAUSE_NOTE_* */
#include "netpacks.h"               /* CLIENT_TIMEOUT_TICKS */
#include "loopback_harness.h"
#include "test_harness.h"

/* Frames a second, as server_sim_pause.c counts them. */
#define FPS 50u

/* A running game with no player at all, so a human can join it later. */
static ServerSim *makeEmptyRunningSim(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island",
                                               gameOpen, false, 0, -1);
    if (sim == NULL) {
        return NULL;
    }
    serverSimSetLobbyEnabled(sim, false);
    serverSimStartGame(sim);
    return sim;
}

static void frames(ServerSim *sim, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        serverSimPauseFrame(sim);
    }
}

/* A manual pause stays when a human joins; only a manual resume ends it. */
int run_sim_pause_manual_not_resumed_by_join(void) {
    ServerSim *sim = makeEmptyRunningSim();
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_BOTS, true, SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT_MSG(!serverSimSetManualPause(sim, SIM_PAUSE_BOTS, true, SIM_PAUSE_WHO_CONSOLE),
                  "a second pause must report no change");
    char status[256];
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "bots: paused (manual") != NULL,
                  "status: '%s'", status);

    serverSimAddPlayer(sim, 1, "Joiner", false);
    frames(sim, 10 * FPS);
    UT_ASSERT_MSG(serverSimAreBotsPaused(sim) && sim->botMgr.paused,
                  "a human join must not end a manual pause");
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "bots: paused (manual, 10 s)") != NULL,
                  "status: '%s'", status);

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_BOTS, false, SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT(!serverSimAreBotsPaused(sim) && !sim->botMgr.paused);

    /* The same for the game. */
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE));
    serverSimAddPlayer(sim, 2, "Second", false);
    frames(sim, FPS);
    UT_ASSERT(serverSimIsGamePaused(sim) && !serverSimAreBotsPaused(sim));
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false, SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);

    /* A bad target changes nothing. */
    UT_ASSERT(!serverSimSetManualPause(sim, SIM_PAUSE_TARGET_COUNT, true, SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);
    serverSimDestroy(sim);
    return 0;
}

static CmdResult applyPauseSet(ServerSim *sim, int sender, uint8_t target,
                               bool paused) {
    ClientCommand cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_PAUSE_SET;
    cmd.cmdSeq = 1;
    cmd.u.pauseSet.target = target;
    cmd.u.pauseSet.paused = paused;
    threadsWaitForMutex();
    CmdResult r = serverSimApplyCommand(sim, sender, &cmd);
    threadsReleaseMutex();
    return r;
}

/* Every CMD_PAUSE_SET this sender could send, on and off, for both targets
 * and for a bad one: each must be refused with CMD_REJECT_NOT_HOST and
 * leave no pause on. what names the sender in a failure. The bad target is
 * refused with the same code: the arm refuses every sender before it would
 * look at the target. */
static int expectPauseSetRefused(ServerSim *sim, int sender, const char *what) {
    static const uint8_t kTargets[3] = { SIM_PAUSE_BOTS, SIM_PAUSE_GAME, 7 };
    for (int t = 0; t < 3; t++) {
        for (int on = 1; on >= 0; on--) {
            CmdResult r = applyPauseSet(sim, sender, kTargets[t], on != 0);
            UT_ASSERT_MSG(r == CMD_REJECT_NOT_HOST,
                          "%s: target %u %s must be refused with "
                          "CMD_REJECT_NOT_HOST (got %d)", what,
                          (unsigned)kTargets[t], on ? "on" : "off", (int)r);
            UT_ASSERT_MSG(serverSimGetPauseFlags(sim) == 0 &&
                          !serverSimIsManualPause(sim, SIM_PAUSE_BOTS) &&
                          !serverSimIsManualPause(sim, SIM_PAUSE_GAME),
                          "%s: target %u %s changed the pause", what,
                          (unsigned)kTargets[t], on ? "on" : "off");
        }
    }
    return 0;
}

/* CMD_PAUSE_SET is refused from every sender and changes nothing: the host
 * slot, a guest, a guest on an open-host server, a player with the admin
 * flag (the host slot and a guest) and a bot. A server pauses only from its
 * console or its own -cmd-stdin. The wire packet still carries the command
 * both ways, so a server still decodes it. */
int run_sim_pause_command(void) {
    ServerSim *sim = ut_make_running_sim("Host");
    UT_ASSERT(sim != NULL);
    serverSimAddPlayer(sim, 1, "Guest", false);
    serverSimAddPlayer(sim, 2, "Bot1", false);
    sim->botMgr.bots[2].active = true;
    UT_ASSERT(serverSimGetHostSlot(sim) == 0);

    UT_ASSERT(expectPauseSetRefused(sim, 0, "the host slot") == 0);
    UT_ASSERT(expectPauseSetRefused(sim, 1, "a guest") == 0);
    UT_ASSERT(expectPauseSetRefused(sim, 2, "a bot") == 0);

    /* Open host lets every connected player edit the lobby, but not pause. */
    serverSimSetOpenHost(sim, true);
    UT_ASSERT(expectPauseSetRefused(sim, 1, "an open-host guest") == 0);
    UT_ASSERT(expectPauseSetRefused(sim, 0, "the open-host host slot") == 0);
    serverSimSetOpenHost(sim, false);

    /* The admin flag does not let a player pause either. */
    playersSetClientFlags(&serverSimGetGameSim(sim)->plyrs, 0, PLAYER_FLAG_ADMIN);
    playersSetClientFlags(&serverSimGetGameSim(sim)->plyrs, 1, PLAYER_FLAG_ADMIN);
    UT_ASSERT(expectPauseSetRefused(sim, 0, "the host slot with the admin flag") == 0);
    UT_ASSERT(expectPauseSetRefused(sim, 1, "a guest with the admin flag") == 0);

    /* A pause the console set is not ended by a player either. */
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE));
    CmdResult r = applyPauseSet(sim, 0, SIM_PAUSE_GAME, false);
    UT_ASSERT_MSG(r == CMD_REJECT_NOT_HOST,
                  "a resume from the host slot must be refused (got %d)", (int)r);
    UT_ASSERT_MSG(serverSimIsManualPause(sim, SIM_PAUSE_GAME),
                  "a refused resume must leave the console's pause on");
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false, SIM_PAUSE_WHO_CONSOLE));

    sim->botMgr.bots[2].active = false;
    serverSimDestroy(sim);

    /* The wire packet. */
    ClientCommand in;
    memset(&in, 0, sizeof(in));
    in.type = CMD_PAUSE_SET;
    in.cmdSeq = 42;
    in.u.pauseSet.target = SIM_PAUSE_GAME;
    in.u.pauseSet.paused = true;
    uint8_t buf[64];
    size_t len = 0;
    UT_ASSERT_MSG(commandCodecEncode(&in, buf, sizeof(buf), &len),
                  "CMD_PAUSE_SET must encode");
    UT_ASSERT(buf[2] == PACKET_PAUSE_SET);
    ClientCommand out;
    memset(&out, 0, sizeof(out));
    UT_ASSERT(commandCodecDecode(buf, len, &out));
    UT_ASSERT(out.type == CMD_PAUSE_SET && out.cmdSeq == 42 &&
              out.u.pauseSet.target == SIM_PAUSE_GAME && out.u.pauseSet.paused);
    UT_ASSERT_MSG(!commandCodecDecode(buf, len - 1, &out),
                  "a short packet must not decode");
    return 0;
}

/* Two paused bots: an old think time far over the target is not counted
 * as an overrun, no bot is dropped, and each frame queues a brake-only
 * input for each bot. A paused bot whose tank is dead sends nothing. */
int run_sim_pause_bots_no_budget_kill(void) {
    static const BYTE kBots[2] = { 1, 2 };
    ServerSim *sim = ut_make_running_sim("Human");
    UT_ASSERT(sim != NULL);
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    ut_brain_stub_tick_ok(true);
    bool added = true;
    for (int i = 0; i < 2; i++) {
        added = added && serverSimCreateBot(sim, kBots[i], "brains/GoalHunter/init.lua",
                                            i == 0 ? "BotA" : "BotB", aiNone, gameOpen,
                                            false, 0, NULL);
    }
    UT_ASSERT_MSG(added, "serverSimCreateBot failed");
    for (int f = 0; f < 5; f++) {
        serverSimBotTick(sim, aiNone);
        serverSimTick(sim);
    }

    serverSimSetManualPause(sim, SIM_PAUSE_BOTS, true, SIM_PAUSE_WHO_CONSOLE);
    bool brakeOnly = true;
    for (int f = 0; f < 200; f++) {
        for (int i = 0; i < 2; i++) {
            sim->botMgr.bots[kBots[i]].lastThinkMs = 1000.0;
            sim->botMgr.bots[kBots[i]].overrunCount = 0;
        }
        serverSimBotTick(sim, aiNone);
        for (int i = 0; i < 2; i++) {
            BYTE p = kBots[i];
            uint8_t head = (uint8_t)(sim->inputQueueHead[p] - 1) &
                           (SERVER_INPUT_QUEUE_SIZE - 1);
            const InputPacket *in = &sim->inputQueue[p][head];
            if (in->buttons != INPUT_BTN_DECEL || in->actions != 0 ||
                in->buildAction != 0) {
                brakeOnly = false;
            }
        }
        serverSimTick(sim);
    }
    UT_ASSERT_MSG(brakeOnly, "a paused bot must send a brake and nothing else");

    /* A dead tank gets no input in a pause, as in the normal job. The
     * death wait is set on the server's tank, which the bot tick copies to
     * the bot's own view of its tank, and on that view too. */
    {
        BotContext *dead = &sim->botMgr.bots[kBots[0]];
        BotContext *live = &sim->botMgr.bots[kBots[1]];
        UT_ASSERT(dead->cs != NULL && MY_TANK(dead->cs) != NULL);
        tankSetDeathWait(&sim->sim.tanks[kBots[0]], 100);
        tankSetDeathWait(&MY_TANK(dead->cs), 100);
        uint8_t deadHead = sim->inputQueueHead[kBots[0]];
        uint8_t liveHead = sim->inputQueueHead[kBots[1]];
        serverSimBotTick(sim, aiNone);
        UT_ASSERT_MSG(sim->inputQueueHead[kBots[0]] == deadHead,
                      "a paused bot with a dead tank must send no input");
        UT_ASSERT_MSG(sim->inputQueueHead[kBots[1]] != liveHead ||
                      live->cs == NULL,
                      "a paused bot with a live tank must still brake");
        tankSetDeathWait(&sim->sim.tanks[kBots[0]], 0);
        tankSetDeathWait(&MY_TANK(dead->cs), 0);
        serverSimTick(sim);
    }
    for (int i = 0; i < 2; i++) {
        UT_ASSERT_MSG(sim->botMgr.bots[kBots[i]].overrunCount == 0,
                      "a paused bot must not count an overrun (bot %d: %u)",
                      (int)kBots[i], (unsigned)sim->botMgr.bots[kBots[i]].overrunCount);
        UT_ASSERT_MSG(botManagerIsBot(sim, kBots[i]),
                      "a paused bot must stay in the game (bot %d)", (int)kBots[i]);
    }
    serverSimSetManualPause(sim, SIM_PAUSE_BOTS, false, SIM_PAUSE_WHO_CONSOLE);
    UT_ASSERT(!sim->botMgr.paused);
    serverSimDestroyBots(sim);
    ut_brain_stub_tick_ok(false);
    ut_brain_stub_lua(false);
    ut_brain_stub_arm(false);
    serverSimDestroy(sim);
    return 0;
}

/* The parts of the world a pause must not change. */
typedef struct {
    uint32_t tick;
    struct {
        bool     inUse;
        WORLD    x, y;
        TURNTYPE angle;
        BYTE     speed, shells, mines, armour, trees;
        WORLD    lgmX, lgmY;
    } tanks[MAX_TANKS];
    int         numShells;
    ShellRender shells[64];
    pillbox     pills[MAX_PILLS];
    base        bases[MAX_BASES];
    uint32_t    terrainHash;
} PauseWorld;

static void captureWorld(ServerSim *sim, PauseWorld *w) {
    GameSim *gs = serverSimGetGameSim(sim);
    memset(w, 0, sizeof(*w));
    w->tick = serverSimGetTick(sim);
    for (BYTE i = 0; i < MAX_TANKS; i++) {
        if (!playersIsInUse(&gs->plyrs, i) || gs->tanks[i] == NULL) {
            continue;
        }
        w->tanks[i].inUse = true;
        tankGetWorld(&gs->tanks[i], &w->tanks[i].x, &w->tanks[i].y);
        w->tanks[i].angle = tankGetAngle(&gs->tanks[i]);
        w->tanks[i].speed = tankGetSpeed(&gs->tanks[i]);
        tankGetStats(&gs->tanks[i], &w->tanks[i].shells, &w->tanks[i].mines,
                     &w->tanks[i].armour, &w->tanks[i].trees);
        if (gs->lgmen[i] != NULL) {
            w->tanks[i].lgmX = lgmGetWX(&gs->lgmen[i]);
            w->tanks[i].lgmY = lgmGetWY(&gs->lgmen[i]);
        }
    }
    w->numShells = serverSimGetShellSnapshot(sim, w->shells, 64);
    BYTE n = pillsGetNumPills(&gs->pb);
    for (BYTE p = 1; p <= n && p <= MAX_PILLS; p++) {
        pillsGetPill(&gs->pb, &w->pills[p - 1], p);
    }
    n = basesGetNumBases(&gs->bs);
    for (BYTE b = 1; b <= n && b <= MAX_BASES; b++) {
        basesGetBase(&gs->bs, &w->bases[b - 1], b);
    }
    uint32_t h = 2166136261u;
    for (int x = 0; x < 256; x++) {
        for (int y = 0; y < 256; y++) {
            h = (h ^ mapGetPos(&gs->mp, (BYTE)x, (BYTE)y)) * 16777619u;
        }
    }
    w->terrainHash = h;
}

/* One input pair for slot 0 at the server's next two ticks: drive, turn
 * and fire. */
static void queueDriveInput(ServerSim *sim, uint32_t *nextTick) {
    for (int k = 0; k < 2; k++) {
        InputPacket in;
        memset(&in, 0, sizeof(in));
        in.playerNum = 0;
        in.tick = (*nextTick)++;
        in.buttons = INPUT_BTN_ACCEL | INPUT_BTN_LEFT;
        in.actions = (in.tick % 2 == 0) ? INPUT_ACTION_FIRE : 0;
        serverSimApplyInput(sim, &in);
    }
}

/* The game pause through serverSimLocalTick: a tank that is driving,
 * turning and firing, and its shells in the air, are where they were after
 * 10 s of pause, the clock has not moved, and the inputs sent in the pause
 * did not pile up. After the resume the game goes on. */
int run_sim_pause_game_state_frozen(void) {
    ServerSim *sim = ut_make_running_sim("Driver");
    UT_ASSERT(sim != NULL);
    uint32_t nextTick = serverSimGetTick(sim) + 1;
    uint32_t frame = 0;
    uint32_t tick50 = 0;
    for (int f = 0; f < 60; f++) {
        if (f == 50) {
            tick50 = serverSimGetTick(sim);
        }
        queueDriveInput(sim, &nextTick);
        serverSimLocalTick(sim, frame++, NULL, NULL);
    }
    PauseWorld before;
    captureWorld(sim, &before);
    UT_ASSERT_MSG(before.tanks[0].speed > 0, "the tank must be moving first");

    serverSimSetManualPause(sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE);
    for (uint32_t f = 0; f < 10 * FPS; f++) {
        queueDriveInput(sim, &nextTick);
        serverSimLocalTick(sim, frame++, NULL, NULL);
        UT_ASSERT_MSG(sim->inputQueueHead[0] == sim->inputQueueTail[0],
                      "a paused frame must take the queued inputs off");
    }
    PauseWorld after;
    captureWorld(sim, &after);
    UT_ASSERT_MSG(after.tick == before.tick, "the clock moved in a pause (%u to %u)",
                  (unsigned)before.tick, (unsigned)after.tick);
    UT_ASSERT_MSG(memcmp(&before, &after, sizeof(before)) == 0,
                  "the world changed in a game pause");
    UT_ASSERT_MSG(serverSimGetLastProcessedInput(sim, 0) == nextTick - 1,
                  "the dropped inputs must count as processed (%u, want %u)",
                  (unsigned)serverSimGetLastProcessedInput(sim, 0),
                  (unsigned)(nextTick - 1));
    UT_ASSERT(serverSimGetPauseSeconds(sim, SIM_PAUSE_GAME) == 10);

    serverSimSetManualPause(sim, SIM_PAUSE_GAME, false, SIM_PAUSE_WHO_CONSOLE);
    for (int f = 0; f < 10; f++) {
        queueDriveInput(sim, &nextTick);
        serverSimLocalTick(sim, frame++, NULL, NULL);
    }
    /* Ten frames move the clock as far as the ten before the pause did. */
    UT_ASSERT_MSG(serverSimGetTick(sim) - before.tick == before.tick - tick50,
                  "the clock must go on after the resume (%u, %u, %u)",
                  (unsigned)tick50, (unsigned)before.tick,
                  (unsigned)serverSimGetTick(sim));
    serverSimDestroy(sim);
    return 0;
}

/* The recording of a game pause, played back to the same world with no
 * entry added (sim_pause_recording_round_trip), is in test_log_roundtrip.c,
 * beside the walk of the log that counts the writer's ticks. */

/* ── How the players are told (CTRL_PAUSE_STATE) ────────────────────── */

/* What a bus subscriber has been sent: how many CTRL_PAUSE_STATE, the last
 * one, and where in the stream the first of them and the first
 * CTRL_PLAYER_JOIN came. */
typedef struct {
    int          count;
    ControlEvent last;
    int          seen;        /* events of every type so far */
    int          firstPause;  /* index of the first CTRL_PAUSE_STATE, or -1 */
    int          firstJoin;   /* index of the first CTRL_PLAYER_JOIN, or -1 */
} PauseSeen;

static void pauseSeenReset(PauseSeen *s) {
    memset(s, 0, sizeof(*s));
    s->firstPause = -1;
    s->firstJoin  = -1;
}

static void pauseCount(void *ctx, const ControlEvent *evt) {
    PauseSeen *s = (PauseSeen *)ctx;
    if (evt->type == CTRL_PAUSE_STATE) {
        if (s->firstPause < 0) {
            s->firstPause = s->seen;
        }
        s->count++;
        s->last = *evt;
    } else if (evt->type == CTRL_PLAYER_JOIN && s->firstJoin < 0) {
        s->firstJoin = s->seen;
    }
    s->seen++;
}

/* Expect exactly `n` events so far, the last of them with these fields. */
#define PAUSE_EXPECT(s, n, f, r, w, what)                                     \
    UT_ASSERT_MSG((s).count == (n) &&                                         \
                  (s).last.u.pauseState.flags == (f) &&                       \
                  (s).last.u.pauseState.reason == (r) &&                      \
                  (s).last.u.pauseState.who == (w),                           \
                  "%s: %d event(s), last flags %u reason %u who %u; "         \
                  "expected %d, flags %u reason %u who %u", (what),           \
                  (s).count, (unsigned)(s).last.u.pauseState.flags,           \
                  (unsigned)(s).last.u.pauseState.reason,                     \
                  (unsigned)(s).last.u.pauseState.who, (n),                   \
                  (unsigned)(f), (unsigned)(r), (unsigned)(w))

/* One event for each change of the flags, none for a call that changes
 * nothing, and none while the pause goes on. reason and who name the game
 * pause while it is on, else the bot pause. */
int run_sim_pause_notice(void) {
    ServerSim       *sim = ut_make_running_sim("Host");
    PauseSeen        seen;
    SubscriberHandle h;
    uint32_t         frame = 0;

    UT_ASSERT(sim != NULL);
    pauseSeenReset(&seen);
    h = serverSimRegisterSubscriber(sim, pauseCount, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT_MSG(seen.count == 0, "a sync with nothing paused sent %d event(s)",
                  seen.count);

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "game pause on");
    {
        static const uint8_t noPauses[MAX_TANKS];
        UT_ASSERT(seen.last.u.pauseState.timeLeftSec == 0 &&
                  seen.last.u.pauseState.countdownSec == 0 &&
                  seen.last.u.pauseState.cooldownSec == 0 &&
                  memcmp(seen.last.u.pauseState.pausesLeft, noPauses,
                         sizeof(noPauses)) == 0 &&
                  seen.last.u.pauseState.pausesPerPlayer == 0);
    }

    /* Three seconds of paused frames: nothing is sent again. */
    for (uint32_t f = 0; f < 3 * FPS; f++) {
        serverSimLocalTick(sim, frame++, NULL, NULL);
    }
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "three seconds of pause");

    UT_ASSERT(!serverSimSetManualPause(sim, SIM_PAUSE_GAME, true, 0));
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "a second game pause on");

    /* The bots from slot 0: the event still names the game pause's cause. */
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_BOTS, true, 0));
    PAUSE_EXPECT(seen, 2, SIM_PAUSE_FLAG_GAME | SIM_PAUSE_FLAG_BOTS,
                 SIM_PAUSE_REASON_MANUAL, SIM_PAUSE_WHO_CONSOLE,
                 "bot pause on under a game pause");

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 3, SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_REASON_MANUAL, 0,
                 "game pause off, bot pause on");

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_BOTS, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 4, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE,
                 "bot pause off");

    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* A subscriber that joins while the game is paused is given one
 * CTRL_PAUSE_STATE with the flags, ahead of the player-join roster. One that
 * joins with nothing paused is given none: nothing paused is where every
 * client starts. */
int run_sim_pause_join_sync(void) {
    ServerSim       *sim = ut_make_running_sim("Host");
    PauseSeen        seen;
    SubscriberHandle h;

    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));

    pauseSeenReset(&seen);
    h = serverSimRegisterSubscriber(sim, pauseCount, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "a sync of a paused game");
    UT_ASSERT_MSG(seen.firstJoin >= 0, "the sync carried no CTRL_PLAYER_JOIN");
    UT_ASSERT_MSG(seen.firstPause < seen.firstJoin,
                  "CTRL_PAUSE_STATE came at %d, after the first "
                  "CTRL_PLAYER_JOIN at %d", seen.firstPause, seen.firstJoin);
    serverSimUnregisterSubscriber(sim, h);

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    pauseSeenReset(&seen);
    h = serverSimRegisterSubscriber(sim, pauseCount, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT_MSG(seen.count == 0,
                  "a sync with nothing paused sent %d CTRL_PAUSE_STATE",
                  seen.count);
    UT_ASSERT(seen.firstJoin >= 0);
    serverSimUnregisterSubscriber(sim, h);

    serverSimDestroy(sim);
    return 0;
}

static void applyPauseState(ClientSim *cs, uint8_t flags, uint8_t reason,
                            uint8_t who) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PAUSE_STATE;
    evt.u.pauseState.flags  = flags;
    evt.u.pauseState.reason = reason;
    evt.u.pauseState.who    = who;
    clientSimApplyControl(cs, &evt);
}

/* The client keeps what the last event said, and an event with no flags
 * clears it. */
int run_client_pause_state_apply(void) {
    ClientSim *cs = clientSimAlloc();

    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    UT_ASSERT(clientSimGetServerPauseFlags(cs) == 0);
    UT_ASSERT(clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_NONE);

    applyPauseState(cs, SIM_PAUSE_FLAG_GAME | SIM_PAUSE_FLAG_BOTS,
                    SIM_PAUSE_REASON_MANUAL, SIM_PAUSE_WHO_CONSOLE);
    UT_ASSERT(clientSimGetServerPauseFlags(cs) ==
              (SIM_PAUSE_FLAG_GAME | SIM_PAUSE_FLAG_BOTS));
    UT_ASSERT(clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_MANUAL);
    UT_ASSERT(cs->serverPauseWho == SIM_PAUSE_WHO_CONSOLE);

    applyPauseState(cs, SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_REASON_MANUAL, 3);
    UT_ASSERT(clientSimGetServerPauseFlags(cs) == SIM_PAUSE_FLAG_BOTS);
    UT_ASSERT(cs->serverPauseWho == 3);

    applyPauseState(cs, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE);
    UT_ASSERT(clientSimGetServerPauseFlags(cs) == 0);
    UT_ASSERT(clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_NONE);

    UT_ASSERT(clientSimGetServerPauseFlags(NULL) == 0);
    UT_ASSERT(clientSimGetServerPauseReason(NULL) == 0);
    clientSimDestroy(cs);
    return 0;
}

/* ── A UDP client over the loopback harness ─────────────────────────── */

#define GP_CONNECT_MAX   600
#define GP_ESTABLISH_MAX 600
#define GP_SETTLE        60
#define GP_PAUSE_PUMPS   300
#define GP_STATE_MAX     60
#define GP_RESUME_PUMPS  60

static uint32_t gpClientTick;

static bool gpConnected(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

static bool gpHaveTank(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE;
}

static bool gpGamePaused(LoopbackHarness *h, void *user) {
    (void)user;
    return (clientSimGetServerPauseFlags(h->cs) & SIM_PAUSE_FLAG_GAME) != 0;
}

static bool gpNothingPaused(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetServerPauseFlags(h->cs) == 0;
}

/* One half of a frame the way a frontend runs it: built, predicted, sent. */
static void gpFeedOne(LoopbackHarness *h, tankButton tb, bool isGameTick) {
    InputPacket pkt;
    BYTE slot = clientSimGetMyPlayerNum(h->cs);
    clientBuildInputPacket(h->cs, &pkt, tb, false, false, false, isGameTick,
                           slot, gpClientTick);
    if (isGameTick) {
        clientSimGameTick(h->cs, &pkt, false);
    } else {
        clientSimKeysTick(h->cs, &pkt);
    }
    clientSimNetSendInput(h->cs, &pkt);
    gpClientTick++;
}

static void gpFeedFrame(LoopbackHarness *h, tankButton tb) {
    gpFeedOne(h, tb, false);
    gpFeedOne(h, tb, true);
}

/* A remote client holds accelerate and turn through a game pause on a real
 * UDP loopback server. The server tank must not move, the client must be
 * told the game is paused, and once it has been, the client's own tank must
 * stay where the server has it: no predicted move that the next snapshot
 * pulls back. After the resume the flags read 0 and the tank moves again on
 * both sides. */
int run_loopback_game_pause_prediction(void) {
    LoopbackHarness h;
    int at;
    BYTE slot;
    WORLD sx0, sy0, sx, sy, cx, cy;

    memset(&h, 0, sizeof(h));
    gpClientTick = 1;
    if (!loopbackHarnessStart(&h, "Pauser", false, NULL, 0x9A05Eu)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    loopbackHarnessUseVirtualClock(&h, true);
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX, gpConnected, NULL) < 0 ||
        loopbackHarnessPumpUntil(&h, GP_ESTABLISH_MAX, gpHaveTank, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never reached a running game with a tank");
    }
    slot = clientSimGetMyPlayerNum(h.cs);
    at = -1;
    for (int i = 0; i < GP_ESTABLISH_MAX; i++) {
        gpFeedFrame(&h, TLEFTACCEL);
        loopbackHarnessPump(&h);
        if (h.sim->lastProcessedInput[slot] > 0) {
            at = i;
            break;
        }
    }
    if (at < 0 || MY_TANK(h.cs) == NULL) {
        loopbackHarnessStop(&h);
        UT_FAIL("the input stream never started");
    }
    for (int i = 0; i < GP_SETTLE; i++) {
        gpFeedFrame(&h, TLEFTACCEL);
        loopbackHarnessPump(&h);
    }
    if (tankGetSpeed(&h.sim->sim.tanks[slot]) == 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the tank must be moving before the pause");
    }

    serverSimSetManualPause(h.sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE);
    tankGetWorld(&h.sim->sim.tanks[slot], &sx0, &sy0);
    int toldAt = -1;
    int offPumps = 0;
    int checked = 0;
    int maxOff = 0;
    for (int i = 0; i < GP_PAUSE_PUMPS; i++) {
        gpFeedFrame(&h, TLEFTACCEL);
        loopbackHarnessPump(&h);
        tankGetWorld(&h.sim->sim.tanks[slot], &sx, &sy);
        if (sx != sx0 || sy != sy0) {
            loopbackHarnessStop(&h);
            UT_FAIL("the server tank moved in a game pause (pump %d)", i);
        }
        if (toldAt < 0 && gpGamePaused(&h, NULL)) {
            toldAt = i;
        }
        /* A few pumps for the inputs sent before the event to come back. */
        if (toldAt >= 0 && i > toldAt + 10) {
            tankGetWorld(&MY_TANK(h.cs), &cx, &cy);
            int off = abs((int)cx - (int)sx) + abs((int)cy - (int)sy);
            checked++;
            if (off != 0) {
                offPumps++;
            }
            if (off > maxOff) {
                maxOff = off;
            }
        }
    }
    fprintf(stderr, "  game pause: told after %d pump(s); client tank off "
                    "the server tank in %d of %d pumps, by up to %d world "
                    "units\n", toldAt, offPumps, checked, maxOff);
    if (toldAt < 0 || toldAt > GP_STATE_MAX) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client must be told of the game pause within %d pumps "
                "(got %d)", GP_STATE_MAX, toldAt);
    }
    if (offPumps != 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client tank left the server tank in %d of %d pumps (up "
                "to %d world units): a predicted move that a snapshot pulls "
                "back", offPumps, checked, maxOff);
    }

    serverSimSetManualPause(h.sim, SIM_PAUSE_GAME, false, SIM_PAUSE_WHO_CONSOLE);
    for (int i = 0; i < GP_RESUME_PUMPS; i++) {
        gpFeedFrame(&h, TLEFTACCEL);
        loopbackHarnessPump(&h);
    }
    tankGetWorld(&h.sim->sim.tanks[slot], &sx, &sy);
    tankGetWorld(&MY_TANK(h.cs), &cx, &cy);
    bool serverMoved = (sx != sx0 || sy != sy0);
    bool clientMoved = (cx != sx0 || cy != sy0);
    bool flagsClear  = clientSimGetServerPauseFlags(h.cs) == 0;
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(flagsClear, "the resume must clear the client's flags");
    UT_ASSERT_MSG(serverMoved && clientMoved,
                  "the tank must move again after the resume (server %d, "
                  "client %d)", (int)serverMoved, (int)clientMoved);
    return 0;
}

/* Run on the fresh server before the client connects. */
static void gpPauseBeforeJoin(LoopbackHarness *h, void *user) {
    (void)user;
    serverSimSetManualPause(h->sim, SIM_PAUSE_GAME, true, SIM_PAUSE_WHO_CONSOLE);
}

/* The game is paused before the client connects. The client still completes
 * its join, map download included, has its tank, and is told the game is
 * paused by its join sync. After the resume its flags read 0. */
int run_loopback_join_paused_game(void) {
    LoopbackHarness h;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartPrepared(&h, "LateJoiner", false, NULL, 0x9A06Eu,
                                      gpPauseBeforeJoin, NULL)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    loopbackHarnessUseVirtualClock(&h, true);
    if (!serverSimIsGamePaused(h.sim)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the game must be paused before the client joins");
    }
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX, gpConnected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never connected to the paused game");
    }
    if (loopbackHarnessPumpUntil(&h, GP_ESTABLISH_MAX, gpHaveTank, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never had its tank in the paused game");
    }
    if (loopbackHarnessPumpUntil(&h, GP_STATE_MAX, gpGamePaused, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the joiner was never told the game is paused");
    }
    if (!serverSimIsGamePaused(h.sim)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the join ended the game pause");
    }

    serverSimSetManualPause(h.sim, SIM_PAUSE_GAME, false, SIM_PAUSE_WHO_CONSOLE);
    int cleared = loopbackHarnessPumpUntil(&h, GP_STATE_MAX, gpNothingPaused,
                                           NULL);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(cleared >= 0,
                  "the joiner's flags did not read 0 within %d pumps of the "
                  "resume", GP_STATE_MAX);
    return 0;
}

static bool gpSlotReady(LoopbackHarness *h, void *user) {
    BYTE slot = *(const BYTE *)user;
    return h->sim->lobbyPlayers[slot].ready;
}

/* A UDP client in the host slot of a lobby sends CMD_PAUSE_SET for the
 * whole game, then CMD_READY. The server refuses the pause, and because the
 * refused command still decodes, the client's command sequence advances and
 * the ready that follows it is taken. Nothing is paused. */
int run_loopback_pause_set_refused(void) {
    LoopbackHarness h;
    BYTE slot;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStart(&h, "Pauser", /*lobbyMode*/ true, NULL, 0x9A07Eu)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX, gpConnected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never connected to the lobby");
    }
    slot = clientSimGetServerPlayerNum(h.cs);
    if (slot >= MAX_TANKS || !serverSimIsPlayerConnected(h.sim, slot)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the server has no connected slot for the client (%u)",
                (unsigned)slot);
    }
    if (serverSimGetHostSlot(h.sim) != slot) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client must hold the host slot (host %u, client %u)",
                (unsigned)serverSimGetHostSlot(h.sim), (unsigned)slot);
    }
    if (h.sim->lobbyPlayers[slot].ready) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client is ready before it asked to be");
    }

    clientSimNetSendPauseSet(h.cs, SIM_PAUSE_GAME, true);
    clientSimNetSendReady(h.cs, true);
    int readyAt = loopbackHarnessPumpUntil(&h, GP_ESTABLISH_MAX, gpSlotReady,
                                           &slot);
    uint8_t flags = serverSimGetPauseFlags(h.sim);
    bool manual = serverSimIsManualPause(h.sim, SIM_PAUSE_GAME);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(readyAt >= 0,
                  "the ready sent after a refused CMD_PAUSE_SET was never "
                  "taken: the client's command sequence stopped");
    UT_ASSERT_MSG(flags == 0 && !manual,
                  "a CMD_PAUSE_SET from the host slot paused the game "
                  "(flags %u)", (unsigned)flags);
    return 0;
}

/* ── A player's pause seen by two UDP clients ───────────────────────── */

#define TP_STATE_MAX     120   /* pumps for a command and its answer */
#define TP_HELD_PUMPS    100   /* pumps with the drive held during the pause */
#define TP_CLIENT_SETTLE 10    /* pumps for inputs sent before the pause */
#define TP_RESUME_MAX    ((int)(SIM_TIMEOUT_COUNTDOWN_SECONDS * FPS) + 200)
#define TP_MOVE_PUMPS    60

typedef struct {
    uint32_t tickA, tickB;     /* each client's own input tick */
} TpRun;

static void tpFeedOne(ClientSim *cs, uint32_t *tick, tankButton tb,
                      bool isGameTick) {
    InputPacket pkt;
    BYTE slot = clientSimGetMyPlayerNum(cs);
    clientBuildInputPacket(cs, &pkt, tb, false, false, false, isGameTick,
                           slot, *tick);
    if (isGameTick) {
        clientSimGameTick(cs, &pkt, false);
    } else {
        clientSimKeysTick(cs, &pkt);
    }
    clientSimNetSendInput(cs, &pkt);
    (*tick)++;
}

/* One frame: both clients hold accelerate and turn, then one pump. */
static void tpStep(LoopbackHarness *h, TpRun *r) {
    tpFeedOne(h->cs, &r->tickA, TLEFTACCEL, false);
    tpFeedOne(h->cs, &r->tickA, TLEFTACCEL, true);
    tpFeedOne(h->cs2, &r->tickB, TLEFTACCEL, false);
    tpFeedOne(h->cs2, &r->tickB, TLEFTACCEL, true);
    loopbackHarnessPump(h);
}

static void tpSetting2(LoopbackHarness *h, void *user) {
    (void)user;
    serverSimSetPausesPerPlayer(h->sim, 2);
}

static bool tpFirstReady(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED &&
           clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE;
}

static bool tpSecondReady(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetConnectState(h->cs2) == CLIENT_CONNECT_CONNECTED &&
           clientSimGetMyTankMapPos(h->cs2, &mx, &my) == TRUE &&
           clientSimGetServerPausesPerPlayer(h->cs) == 2 &&
           clientSimGetServerPausesPerPlayer(h->cs2) == 2;
}

static bool tpGamePaused(const ClientSim *cs) {
    return (clientSimGetServerPauseFlags(cs) & SIM_PAUSE_FLAG_GAME) != 0;
}

/* Two UDP clients on a server with Pauses per player 2, both holding a drive
 * input. Client A sends its pause: both clients are told the game is paused
 * by a player, by A's slot, with the same time left, and neither tank moves
 * on the server or on its own client. Client B's resume before 30 seconds is
 * refused and changes nothing. A's resume is taken: both clients see the
 * countdown, then nothing paused, and both tanks move again. */
int run_loopback_player_pause_two_clients(void) {
    LoopbackHarness h;
    TpRun r;
    BYTE slotA, slotB;
    WORLD ax0, ay0, bx0, by0, x, y;
    WORLD caX, caY, cbX, cbY;

    memset(&h, 0, sizeof(h));
    memset(&r, 0, sizeof(r));
    r.tickA = 1;
    r.tickB = 1;
    if (!loopbackHarnessStartPrepared(&h, "PauserA", false, NULL, 0x9A11Eu,
                                      tpSetting2, NULL)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    loopbackHarnessUseVirtualClock(&h, true);
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX + GP_ESTABLISH_MAX,
                                 tpFirstReady, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("client A never reached a running game with a tank");
    }
    if (!loopbackHarnessAddClient(&h, "PauserB")) {
        loopbackHarnessStop(&h);
        UT_FAIL("client B could not start connecting");
    }
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX + GP_ESTABLISH_MAX,
                                 tpSecondReady, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("client B never reached the game with a tank, or a client "
                "was never told Pauses per player 2");
    }
    slotA = clientSimGetMyPlayerNum(h.cs);
    slotB = clientSimGetMyPlayerNum(h.cs2);
    if (slotA >= MAX_TANKS || slotB >= MAX_TANKS || slotA == slotB) {
        loopbackHarnessStop(&h);
        UT_FAIL("the two clients did not get two seats (%u, %u)",
                (unsigned)slotA, (unsigned)slotB);
    }

    /* Both tanks driving on the server before the pause. */
    for (int i = 0; i < GP_ESTABLISH_MAX; i++) {
        tpStep(&h, &r);
        if (h.sim->lastProcessedInput[slotA] > 0 &&
            h.sim->lastProcessedInput[slotB] > 0) {
            break;
        }
    }
    for (int i = 0; i < GP_SETTLE; i++) {
        tpStep(&h, &r);
    }
    if (tankGetSpeed(&h.sim->sim.tanks[slotA]) == 0 ||
        tankGetSpeed(&h.sim->sim.tanks[slotB]) == 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("both tanks must be moving before the pause");
    }

    /* A pauses. */
    clientSimNetSendPlayerPause(h.cs, true);
    int toldAt = -1;
    for (int i = 0; i < TP_STATE_MAX; i++) {
        tpStep(&h, &r);
        if (tpGamePaused(h.cs) && tpGamePaused(h.cs2)) {
            toldAt = i;
            break;
        }
    }
    if (toldAt < 0 || !serverSimIsGamePaused(h.sim)) {
        loopbackHarnessStop(&h);
        UT_FAIL("A's pause did not reach both clients within %d pumps "
                "(server paused %d)", TP_STATE_MAX,
                (int)serverSimIsGamePaused(h.sim));
    }
    {
        uint64_t now = SDL_GetTicks();
        uint32_t leftA = clientSimGetServerPauseSecondsLeft(h.cs, now);
        uint32_t leftB = clientSimGetServerPauseSecondsLeft(h.cs2, now);
        uint32_t gap   = leftA > leftB ? leftA - leftB : leftB - leftA;
        bool reasonOk  = clientSimGetServerPauseReason(h.cs) == SIM_PAUSE_REASON_PLAYER &&
                         clientSimGetServerPauseReason(h.cs2) == SIM_PAUSE_REASON_PLAYER;
        bool whoOk     = clientSimGetServerPauseWho(h.cs) == slotA &&
                         clientSimGetServerPauseWho(h.cs2) == slotA;
        if (!reasonOk || !whoOk || leftA == 0 || gap > 1) {
            loopbackHarnessStop(&h);
            UT_FAIL("the clients disagree on the pause: reason ok %d, who "
                    "%u and %u (want %u), seconds left %u and %u",
                    (int)reasonOk, (unsigned)clientSimGetServerPauseWho(h.cs),
                    (unsigned)clientSimGetServerPauseWho(h.cs2),
                    (unsigned)slotA, (unsigned)leftA, (unsigned)leftB);
        }
    }

    /* Nothing moves while both hold the drive. The clients' own tanks are
     * read once the inputs sent before the pause have come back. */
    tankGetWorld(&h.sim->sim.tanks[slotA], &ax0, &ay0);
    tankGetWorld(&h.sim->sim.tanks[slotB], &bx0, &by0);
    caX = caY = cbX = cbY = 0;
    for (int i = 0; i < TP_HELD_PUMPS; i++) {
        tpStep(&h, &r);
        WORLD sax, say, sbx, sby;
        tankGetWorld(&h.sim->sim.tanks[slotA], &sax, &say);
        tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
        if (sax != ax0 || say != ay0 || sbx != bx0 || sby != by0) {
            loopbackHarnessStop(&h);
            UT_FAIL("a server tank moved in a player's pause (pump %d)", i);
        }
        if (i == TP_CLIENT_SETTLE) {
            tankGetWorld(&MY_TANK(h.cs), &caX, &caY);
            tankGetWorld(&MY_TANK(h.cs2), &cbX, &cbY);
        }
    }
    tankGetWorld(&MY_TANK(h.cs), &x, &y);
    if (x != caX || y != caY) {
        loopbackHarnessStop(&h);
        UT_FAIL("client A's own tank moved in the pause");
    }
    tankGetWorld(&MY_TANK(h.cs2), &x, &y);
    if (x != cbX || y != cbY) {
        loopbackHarnessStop(&h);
        UT_FAIL("client B's own tank moved in the pause");
    }

    /* B's resume, before 30 seconds: refused, nothing changes. */
    clientSimClearLobbyLastReject(h.cs2);
    clientSimNetSendPlayerPause(h.cs2, false);
    int refusedAt = -1;
    for (int i = 0; i < TP_STATE_MAX; i++) {
        tpStep(&h, &r);
        if (clientSimGetLobbyLastRejectPacket(h.cs2) == (uint8_t)CMD_PLAYER_PAUSE) {
            refusedAt = i;
            break;
        }
    }
    {
        uint8_t reason = clientSimGetLobbyLastRejectReason(h.cs2);
        bool stillPaused = serverSimIsGamePaused(h.sim) &&
                           tpGamePaused(h.cs) && tpGamePaused(h.cs2) &&
                           clientSimGetServerPauseWho(h.cs2) == slotA &&
                           clientSimGetServerPauseCountdown(h.cs, SDL_GetTicks()) == 0 &&
                           clientSimGetServerPauseCountdown(h.cs2, SDL_GetTicks()) == 0;
        if (refusedAt < 0 || reason != (uint8_t)CMD_REJECT_COOLDOWN || !stillPaused) {
            loopbackHarnessStop(&h);
            UT_FAIL("B's early resume: refused after %d pumps with reason %u "
                    "(want %u); the pause unchanged %d", refusedAt,
                    (unsigned)reason, (unsigned)CMD_REJECT_COOLDOWN,
                    (int)stillPaused);
        }
    }

    /* A's resume: the countdown on both clients, then nothing paused. */
    clientSimNetSendPlayerPause(h.cs, false);
    bool sawCountdownA = false, sawCountdownB = false;
    int clearAt = -1;
    for (int i = 0; i < TP_RESUME_MAX; i++) {
        tpStep(&h, &r);
        uint64_t now = SDL_GetTicks();
        if (clientSimGetServerPauseCountdown(h.cs, now) > 0)  sawCountdownA = true;
        if (clientSimGetServerPauseCountdown(h.cs2, now) > 0) sawCountdownB = true;
        if (clientSimGetServerPauseFlags(h.cs) == 0 &&
            clientSimGetServerPauseFlags(h.cs2) == 0) {
            clearAt = i;
            break;
        }
    }
    if (clearAt < 0 || !sawCountdownA || !sawCountdownB) {
        loopbackHarnessStop(&h);
        UT_FAIL("A's resume: flags 0 on both after %d pumps (want within "
                "%d); countdown seen by A %d, by B %d", clearAt,
                TP_RESUME_MAX, (int)sawCountdownA, (int)sawCountdownB);
    }

    for (int i = 0; i < TP_MOVE_PUMPS; i++) {
        tpStep(&h, &r);
    }
    WORLD sax, say, sbx, sby;
    tankGetWorld(&h.sim->sim.tanks[slotA], &sax, &say);
    tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
    tankGetWorld(&MY_TANK(h.cs), &caX, &caY);
    tankGetWorld(&MY_TANK(h.cs2), &cbX, &cbY);
    bool serverMoved = (sax != ax0 || say != ay0) && (sbx != bx0 || sby != by0);
    bool clientMoved = (caX != ax0 || caY != ay0) && (cbX != bx0 || cbY != by0);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(serverMoved && clientMoved,
                  "both tanks must move again after the resume (server %d, "
                  "clients %d)", (int)serverMoved, (int)clientMoved);
    return 0;
}

/* ── A player's pause longer than the server's client timeout ───────── */

/* Server frames of a player's pause that runs to its limit, and one second
 * either side of it for where in a pump the server takes the pause. */
#define TL_LIMIT_FRAMES ((int)(SIM_TIMEOUT_MAX_SECONDS * FPS))
#define TL_SLACK        ((int)FPS)
/* Pumps for the server to drop a client that sends nothing: its client
 * timeout and one second more. */
#define TL_DROP_MAX     ((int)CLIENT_TIMEOUT_TICKS + (int)FPS)

static void tlSetting1(LoopbackHarness *h, void *user) {
    (void)user;
    serverSimSetPausesPerPlayer(h->sim, 1);
}

static bool tlSecondReady(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetConnectState(h->cs2) == CLIENT_CONNECT_CONNECTED &&
           clientSimGetMyTankMapPos(h->cs2, &mx, &my) == TRUE &&
           clientSimGetServerPausesPerPlayer(h->cs) == 1 &&
           clientSimGetServerPausesPerPlayer(h->cs2) == 1;
}

/* Both clients connected, on the server and in their own connect state. */
static bool tlBothConnected(LoopbackHarness *h, BYTE slotA, BYTE slotB) {
    return serverSimIsPlayerConnected(h->sim, slotA) &&
           serverSimIsPlayerConnected(h->sim, slotB) &&
           clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED &&
           clientSimGetConnectState(h->cs2) == CLIENT_CONNECT_CONNECTED;
}

/* One frame with client A silent: only client B holds accelerate and turn,
 * then one pump. The caller has stopped the harness ticking client A. */
static void tlStepB(LoopbackHarness *h, TpRun *r) {
    tpFeedOne(h->cs2, &r->tickB, TLEFTACCEL, false);
    tpFeedOne(h->cs2, &r->tickB, TLEFTACCEL, true);
    loopbackHarnessPump(h);
}

/* Two UDP clients on a server with Pauses per player 1, both tanks driving,
 * then client A's pause, taken by the server and told to both clients.
 * Fills the two slots and sincePause, the pumps run after the one in which
 * the server took the pause. Returns false with why filled on the first
 * thing wrong; the caller stops the harness either way. */
static bool tlStartPaused(LoopbackHarness *h, TpRun *r, uint64_t seed,
                          BYTE *slotA, BYTE *slotB, int *sincePause,
                          char *why, size_t whySize) {
    r->tickA = 1;
    r->tickB = 1;
    if (!loopbackHarnessStartPrepared(h, "PauserA", false, NULL, seed,
                                      tlSetting1, NULL)) {
        snprintf(why, whySize, "harness start failed");
        return false;
    }
    loopbackHarnessUseVirtualClock(h, true);
    if (loopbackHarnessPumpUntil(h, GP_CONNECT_MAX + GP_ESTABLISH_MAX,
                                 tpFirstReady, NULL) < 0) {
        snprintf(why, whySize, "client A never reached a running game with "
                               "a tank");
        return false;
    }
    if (!loopbackHarnessAddClient(h, "PauserB")) {
        snprintf(why, whySize, "client B could not start connecting");
        return false;
    }
    if (loopbackHarnessPumpUntil(h, GP_CONNECT_MAX + GP_ESTABLISH_MAX,
                                 tlSecondReady, NULL) < 0) {
        snprintf(why, whySize, "client B never reached the game with a tank, "
                               "or a client was never told Pauses per "
                               "player 1");
        return false;
    }
    *slotA = clientSimGetMyPlayerNum(h->cs);
    *slotB = clientSimGetMyPlayerNum(h->cs2);
    if (*slotA >= MAX_TANKS || *slotB >= MAX_TANKS || *slotA == *slotB) {
        snprintf(why, whySize, "the two clients did not get two seats (%u, "
                               "%u)", (unsigned)*slotA, (unsigned)*slotB);
        return false;
    }

    for (int i = 0; i < GP_ESTABLISH_MAX; i++) {
        tpStep(h, r);
        if (h->sim->lastProcessedInput[*slotA] > 0 &&
            h->sim->lastProcessedInput[*slotB] > 0) {
            break;
        }
    }
    for (int i = 0; i < GP_SETTLE; i++) {
        tpStep(h, r);
    }
    if (tankGetSpeed(&h->sim->sim.tanks[*slotA]) == 0 ||
        tankGetSpeed(&h->sim->sim.tanks[*slotB]) == 0) {
        snprintf(why, whySize, "both tanks must be moving before the pause");
        return false;
    }

    clientSimNetSendPlayerPause(h->cs, true);
    int takenAt = -1;
    int toldAt  = -1;
    for (int i = 0; i < TP_STATE_MAX; i++) {
        tpStep(h, r);
        if (takenAt < 0 && serverSimIsPlayerTimeout(h->sim)) {
            takenAt = i;
        }
        if (takenAt >= 0 && tpGamePaused(h->cs) && tpGamePaused(h->cs2)) {
            toldAt = i;
            break;
        }
    }
    if (toldAt < 0 || serverSimGetPlayerTimeoutSlot(h->sim) != *slotA ||
        clientSimGetServerPauseReason(h->cs2) != SIM_PAUSE_REASON_PLAYER ||
        clientSimGetServerPauseWho(h->cs2) != *slotA) {
        snprintf(why, whySize, "A's pause did not reach both clients within "
                               "%d pumps (server took it after %d)",
                 TP_STATE_MAX, takenAt);
        return false;
    }
    *sincePause = toldAt - takenAt;
    return true;
}

/* Two UDP clients on a server with Pauses per player 1, both holding a drive
 * input the whole time. Client A pauses and nobody resumes: the pause runs to
 * its 2 minute limit, 6000 server frames, six times the server's client
 * timeout. Neither client is dropped by the server or loses its connection,
 * and no server tank moves. At the limit, and not before, the countdown
 * starts; both clients see it, then nothing paused, and both tanks move
 * again. Afterwards A has no pauses left and B, on the same address, still
 * has its one, both clients are told of the cooldown, and once the cooldown
 * is over A's second pause is refused for having none left. */
int run_loopback_player_pause_survives_time_limit(void) {
    LoopbackHarness h;
    TpRun r;
    BYTE slotA = 0, slotB = 0;
    int since = 0;
    char why[192];
    WORLD ax0, ay0, bx0, by0, sax, say, sbx, sby;

    memset(&h, 0, sizeof(h));
    memset(&r, 0, sizeof(r));
    if (!tlStartPaused(&h, &r, 0x9A12Eu, &slotA, &slotB, &since, why,
                       sizeof(why))) {
        loopbackHarnessStop(&h);
        UT_FAIL("%s", why);
    }
    tankGetWorld(&h.sim->sim.tanks[slotA], &ax0, &ay0);
    tankGetWorld(&h.sim->sim.tanks[slotB], &bx0, &by0);

    /* Up to the limit: the pause holds, nothing moves, nobody is dropped.
     * at counts the pumps run after the one in which the server took the
     * pause. */
    int at = since;
    int countdownAt = -1;
    for (int i = 0; i < TL_LIMIT_FRAMES + TL_SLACK; i++) {
        tpStep(&h, &r);
        at++;
        if (!tlBothConnected(&h, slotA, slotB)) {
            loopbackHarnessStop(&h);
            UT_FAIL("a client was dropped or lost its connection %d pumps "
                    "into the pause", at);
        }
        tankGetWorld(&h.sim->sim.tanks[slotA], &sax, &say);
        tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
        if (sax != ax0 || say != ay0 || sbx != bx0 || sby != by0) {
            loopbackHarnessStop(&h);
            UT_FAIL("a server tank moved %d pumps into the pause", at);
        }
        if (!serverSimIsPlayerTimeout(h.sim) || !serverSimIsGamePaused(h.sim)) {
            loopbackHarnessStop(&h);
            UT_FAIL("the pause ended with no countdown %d pumps in", at);
        }
        if (serverSimGetPlayerTimeoutCountdown(h.sim) > 0) {
            countdownAt = at;
            break;
        }
    }
    if (countdownAt < 0 || countdownAt < TL_LIMIT_FRAMES - TL_SLACK) {
        loopbackHarnessStop(&h);
        UT_FAIL("the countdown started %d pumps into the pause (want %d, "
                "give or take %d)", countdownAt, TL_LIMIT_FRAMES, TL_SLACK);
    }

    /* The countdown on both clients, with the game still paused, then
     * nothing paused. */
    bool sawCountdownA = false, sawCountdownB = false;
    int clearAt = -1;
    for (int i = 0; i < TP_RESUME_MAX; i++) {
        bool pausedBefore = serverSimIsGamePaused(h.sim);
        tpStep(&h, &r);
        if (!tlBothConnected(&h, slotA, slotB)) {
            loopbackHarnessStop(&h);
            UT_FAIL("a client was dropped or lost its connection in the "
                    "countdown (pump %d)", i);
        }
        if (pausedBefore && serverSimIsGamePaused(h.sim)) {
            tankGetWorld(&h.sim->sim.tanks[slotA], &sax, &say);
            tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
            if (sax != ax0 || say != ay0 || sbx != bx0 || sby != by0) {
                loopbackHarnessStop(&h);
                UT_FAIL("a server tank moved in the countdown (pump %d)", i);
            }
        }
        uint64_t now = SDL_GetTicks();
        if (clientSimGetServerPauseCountdown(h.cs, now) > 0)  sawCountdownA = true;
        if (clientSimGetServerPauseCountdown(h.cs2, now) > 0) sawCountdownB = true;
        if (clientSimGetServerPauseFlags(h.cs) == 0 &&
            clientSimGetServerPauseFlags(h.cs2) == 0) {
            clearAt = i;
            break;
        }
    }
    if (clearAt < 0 || !sawCountdownA || !sawCountdownB) {
        loopbackHarnessStop(&h);
        UT_FAIL("after the limit: flags 0 on both after %d pumps (want "
                "within %d); countdown seen by A %d, by B %d", clearAt,
                TP_RESUME_MAX, (int)sawCountdownA, (int)sawCountdownB);
    }

    /* What the pause left: the counts, the reason it ended and the cooldown,
     * on the server and on both clients. The count is kept by slot, so A's
     * one pause leaves B's alone although both clients are on 127.0.0.1. */
    {
        uint64_t now      = SDL_GetTicks();
        uint8_t  leftA    = serverSimGetPlayerPausesLeft(h.sim, slotA);
        uint8_t  leftB    = serverSimGetPlayerPausesLeft(h.sim, slotB);
        uint32_t cooldown = serverSimGetPlayerPauseCooldown(h.sim);
        uint8_t  endedBy  = h.sim->pause.timeout.endReason;
        bool clientsCool  = clientSimGetServerPauseCooldown(h.cs, now) > 0 &&
                            clientSimGetServerPauseCooldown(h.cs2, now) > 0;
        bool clientCounts = clientSimGetMyPausesLeft(h.cs) == 0 &&
                            clientSimGetMyPausesLeft(h.cs2) == 1;
        if (leftA != 0 || leftB != 1 || endedBy != SIM_PAUSE_REASON_TIME_LIMIT ||
            cooldown == 0 || cooldown > SIM_TIMEOUT_COOLDOWN_SECONDS ||
            !clientsCool || !clientCounts) {
            loopbackHarnessStop(&h);
            UT_FAIL("after the limit: pauses left A %u B %u (want 0 and 1), "
                    "ended by reason %u (want %u), cooldown %u s, clients "
                    "told of the cooldown %d, clients' own counts right %d",
                    (unsigned)leftA, (unsigned)leftB, (unsigned)endedBy,
                    (unsigned)SIM_PAUSE_REASON_TIME_LIMIT, (unsigned)cooldown,
                    (int)clientsCool, (int)clientCounts);
        }
    }

    for (int i = 0; i < TP_MOVE_PUMPS; i++) {
        tpStep(&h, &r);
    }
    tankGetWorld(&h.sim->sim.tanks[slotA], &sax, &say);
    tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
    if ((sax == ax0 && say == ay0) || (sbx == bx0 && sby == by0) ||
        !tlBothConnected(&h, slotA, slotB)) {
        loopbackHarnessStop(&h);
        UT_FAIL("both tanks must move again after the limit (A moved %d, B "
                "moved %d, both connected %d)", (int)(sax != ax0 || say != ay0),
                (int)(sbx != bx0 || sby != by0),
                (int)tlBothConnected(&h, slotA, slotB));
    }

    /* The cooldown's 60 seconds are not pumped through: it is ended here,
     * under the tick mutex, so what answers A's second pause is A's count. */
    threadsWaitForMutex();
    h.sim->pause.timeout.cooldownFrames = 0;
    threadsReleaseMutex();
    clientSimClearLobbyLastReject(h.cs);
    clientSimNetSendPlayerPause(h.cs, true);
    int refusedAt = -1;
    for (int i = 0; i < TP_STATE_MAX; i++) {
        tpStep(&h, &r);
        if (clientSimGetLobbyLastRejectPacket(h.cs) == (uint8_t)CMD_PLAYER_PAUSE) {
            refusedAt = i;
            break;
        }
    }
    uint8_t reason   = clientSimGetLobbyLastRejectReason(h.cs);
    bool    unpaused = !serverSimIsGamePaused(h.sim) &&
                       !serverSimIsPlayerTimeout(h.sim);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(refusedAt >= 0 && reason == (uint8_t)CMD_REJECT_LOCKED,
                  "A's second pause: refused after %d pumps with reason %u "
                  "(want %u, none left)", refusedAt, (unsigned)reason,
                  (unsigned)CMD_REJECT_LOCKED);
    UT_ASSERT_MSG(unpaused, "A's second pause paused the game");
    return 0;
}

/* Two UDP clients on a server with Pauses per player 1. Client A pauses,
 * then stops sending anything: the harness no longer ticks it. The server
 * and client B go on, B holding a drive input. After the server's client
 * timeout (CLIENT_TIMEOUT_TICKS) and not before, the server drops A, which
 * starts the countdown; B sees the countdown, then nothing paused, stays
 * connected throughout, and its tank moves again. */
int run_loopback_player_pause_pauser_dropped(void) {
    LoopbackHarness h;
    TpRun r;
    BYTE slotA = 0, slotB = 0;
    int since = 0;
    char why[192];
    WORLD bx0, by0, sbx, sby;

    memset(&h, 0, sizeof(h));
    memset(&r, 0, sizeof(r));
    if (!tlStartPaused(&h, &r, 0x9A13Eu, &slotA, &slotB, &since, why,
                       sizeof(why))) {
        loopbackHarnessStop(&h);
        UT_FAIL("%s", why);
    }
    (void)since;
    tankGetWorld(&h.sim->sim.tanks[slotB], &bx0, &by0);

    /* A goes silent. clientUp is put back before the harness stops, so the
     * harness still frees client A. */
    h.clientUp = false;
    int removedAt   = -1;
    int countdownAt = -1;
    int clearAt     = -1;
    for (int i = 0; i < TL_DROP_MAX + TP_RESUME_MAX; i++) {
        bool pausedBefore = serverSimIsGamePaused(h.sim);
        tlStepB(&h, &r);
        if (!serverSimIsPlayerConnected(h.sim, slotB) ||
            clientSimGetConnectState(h.cs2) != CLIENT_CONNECT_CONNECTED) {
            h.clientUp = true;
            loopbackHarnessStop(&h);
            UT_FAIL("client B was dropped or lost its connection (pump %d)",
                    i);
        }
        if (pausedBefore && serverSimIsGamePaused(h.sim)) {
            tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
            if (sbx != bx0 || sby != by0) {
                h.clientUp = true;
                loopbackHarnessStop(&h);
                UT_FAIL("B's server tank moved in the pause (pump %d)", i);
            }
        }
        if (removedAt < 0 && !serverSimIsPlayerConnected(h.sim, slotA)) {
            removedAt = i;
        }
        if (countdownAt < 0 &&
            clientSimGetServerPauseCountdown(h.cs2, SDL_GetTicks()) > 0) {
            countdownAt = i;
        }
        if (clientSimGetServerPauseFlags(h.cs2) == 0) {
            clearAt = i;
            break;
        }
    }
    uint8_t endedBy = h.sim->pause.timeout.endReason;
    if (removedAt < 0 || removedAt < (int)CLIENT_TIMEOUT_TICKS - (int)FPS ||
        countdownAt <= removedAt || clearAt <= countdownAt ||
        endedBy != SIM_PAUSE_REASON_PAUSER_LEFT) {
        h.clientUp = true;
        loopbackHarnessStop(&h);
        UT_FAIL("A silent: dropped after %d pumps (want about %d), B saw the "
                "countdown after %d and flags 0 after %d, the pause ended by "
                "reason %u (want %u)", removedAt, (int)CLIENT_TIMEOUT_TICKS,
                countdownAt, clearAt, (unsigned)endedBy,
                (unsigned)SIM_PAUSE_REASON_PAUSER_LEFT);
    }

    for (int i = 0; i < TP_MOVE_PUMPS; i++) {
        tlStepB(&h, &r);
    }
    tankGetWorld(&h.sim->sim.tanks[slotB], &sbx, &sby);
    bool moved     = (sbx != bx0 || sby != by0);
    bool running   = !serverSimIsGamePaused(h.sim);
    bool connected = serverSimIsPlayerConnected(h.sim, slotB) &&
                     clientSimGetConnectState(h.cs2) == CLIENT_CONNECT_CONNECTED;
    h.clientUp = true;
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(running && moved && connected,
                  "after A was dropped the game must run for B (running %d, "
                  "B's tank moved %d, B connected %d)", (int)running,
                  (int)moved, (int)connected);
    return 0;
}

/* ── A vote to go back to the lobby passed in a player's pause ──────── */

/* Pumps for the lobby's start countdown and the game's first snapshots. */
#define VL_START_MAX  ((int)LOBBY_COUNTDOWN_TICKS + 600)
/* Pumps for the return-to-lobby countdown (700 half-steps, 350 frames), the
 * game-over hold and the lobby's events to reach both clients. */
#define VL_LOBBY_MAX  (350 + (int)GAMEOVER_HOLD_TICKS + 300)

static bool vlBothInLobby(LoopbackHarness *h, void *user) {
    (void)user;
    return h->cs2 != NULL &&
           clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED &&
           clientSimGetConnectState(h->cs2) == CLIENT_CONNECT_CONNECTED &&
           clientSimIsInLobby(h->cs) && clientSimIsInLobby(h->cs2) &&
           clientSimGetMyPlayerNum(h->cs) < MAX_TANKS &&
           clientSimGetMyPlayerNum(h->cs2) < MAX_TANKS &&
           serverSimIsPlayerConnected(h->sim, clientSimGetMyPlayerNum(h->cs)) &&
           serverSimIsPlayerConnected(h->sim, clientSimGetMyPlayerNum(h->cs2));
}

static bool vlFirstConnected(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED &&
           clientSimIsInLobby(h->cs) &&
           clientSimGetMyPlayerNum(h->cs) < MAX_TANKS;
}

static bool vlBothHaveTanks(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return serverSimGetState(h->sim) == serverStateRunning &&
           clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE &&
           clientSimGetMyTankMapPos(h->cs2, &mx, &my) == TRUE;
}

/* One frame: tpStep while the game runs, so both clients send their input,
 * and a plain pump once it is over. */
static void vlStep(LoopbackHarness *h, TpRun *r) {
    if (serverSimGetState(h->sim) == serverStateRunning) {
        tpStep(h, r);
    } else {
        loopbackHarnessPump(h);
    }
}

/* Two UDP clients on a lobby server with Pauses per player 1 start a game
 * from the lobby. Client A pauses. A opens a vote to go back to the lobby
 * and B votes yes, both in the pause. The vote passes, and with nobody
 * resuming the game both clients are shown the return-to-lobby countdown,
 * the server ends the game from the pause without running a tick, and both
 * clients reach the lobby with the pause shown as off. */
int run_loopback_player_pause_vote_to_lobby(void) {
    LoopbackHarness h;
    TpRun r;
    BYTE slotA, slotB;
    ClientGameVoteSnapshot vs;

    memset(&h, 0, sizeof(h));
    memset(&r, 0, sizeof(r));
    r.tickA = 1;
    r.tickB = 1;
    if (!loopbackHarnessStartPrepared(&h, "VoterA", /*lobbyMode*/ true, NULL,
                                      0x9A14Eu, tlSetting1, NULL)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    loopbackHarnessUseVirtualClock(&h, true);
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX + GP_ESTABLISH_MAX,
                                 vlFirstConnected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("client A never joined the lobby");
    }
    if (!loopbackHarnessAddClient(&h, "VoterB")) {
        loopbackHarnessStop(&h);
        UT_FAIL("client B could not start connecting");
    }
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX + GP_ESTABLISH_MAX,
                                 vlBothInLobby, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("client B never joined the lobby");
    }
    slotA = clientSimGetMyPlayerNum(h.cs);
    slotB = clientSimGetMyPlayerNum(h.cs2);
    if (slotA == slotB) {
        loopbackHarnessStop(&h);
        UT_FAIL("the two clients share slot %u", (unsigned)slotA);
    }

    /* Both ready: the lobby's countdown, then the game. */
    threadsWaitForMutex();
    serverSimSetReady(h.sim, slotA, true);
    serverSimSetReady(h.sim, slotB, true);
    serverSimLobbyCheckAllReady(h.sim);
    threadsReleaseMutex();
    int startedAt = -1;
    for (int i = 0; i < VL_START_MAX; i++) {
        vlStep(&h, &r);
        if (vlBothHaveTanks(&h, NULL)) {
            startedAt = i;
            break;
        }
    }
    if (startedAt < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the game never started with a tank for both clients (state "
                "%d)", (int)serverSimGetState(h.sim));
    }
    for (int i = 0; i < GP_SETTLE; i++) {
        tpStep(&h, &r);
    }

    /* A pauses. */
    clientSimNetSendPlayerPause(h.cs, true);
    int toldAt = -1;
    for (int i = 0; i < TP_STATE_MAX; i++) {
        tpStep(&h, &r);
        if (tpGamePaused(h.cs) && tpGamePaused(h.cs2)) {
            toldAt = i;
            break;
        }
    }
    if (toldAt < 0 || !serverSimIsPlayerTimeout(h.sim)) {
        loopbackHarnessStop(&h);
        UT_FAIL("A's pause did not reach both clients within %d pumps",
                TP_STATE_MAX);
    }
    uint32_t pausedTick = serverSimGetTick(h.sim);

    /* A opens the vote; B votes yes once B is shown it. */
    clientSimNetSendGameVoteToggle(h.cs, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                   GAME_VOTE_TOGGLE_OPEN_ONLY);
    int shownAt = -1;
    for (int i = 0; i < TP_STATE_MAX; i++) {
        tpStep(&h, &r);
        memset(&vs, 0, sizeof(vs));
        if (clientSimGetGameVote(h.cs2, GAME_VOTE_KIND_BACK_TO_LOBBY, &vs) &&
            vs.active == GAME_VOTE_ACTIVE_RUNNING) {
            shownAt = i;
            break;
        }
    }
    if (shownAt < 0 || !serverSimIsGamePaused(h.sim)) {
        loopbackHarnessStop(&h);
        UT_FAIL("B was not shown A's vote within %d pumps of the pause "
                "(server paused %d)", TP_STATE_MAX,
                (int)serverSimIsGamePaused(h.sim));
    }
    clientSimNetSendGameVoteToggle(h.cs2, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                   GAME_VOTE_TOGGLE_YES);

    /* The vote passes, the countdown is shown on both clients with the game
     * still paused, and both clients reach the lobby. */
    bool sawCountdownA = false, sawCountdownB = false;
    bool resumed = false, ticked = false;
    int lobbyAt = -1;
    for (int i = 0; i < TP_STATE_MAX + VL_LOBBY_MAX; i++) {
        vlStep(&h, &r);
        if (serverSimGetState(h.sim) == serverStateRunning) {
            if (!serverSimIsGamePaused(h.sim)) resumed = true;
            if (serverSimGetTick(h.sim) != pausedTick) ticked = true;
        }
        if (clientSimGetReturnToLobbySecs(h.cs) > 0)  sawCountdownA = true;
        if (clientSimGetReturnToLobbySecs(h.cs2) > 0) sawCountdownB = true;
        if (serverSimGetState(h.sim) == serverStateLobby &&
            clientSimIsInLobby(h.cs) && clientSimIsInLobby(h.cs2)) {
            lobbyAt = i;
            break;
        }
    }
    bool passed = h.sim->gameVotes[0].active == GAME_VOTE_ACTIVE_NONE ||
                  h.sim->gameVotes[0].active == GAME_VOTE_ACTIVE_PASSED;
    if (lobbyAt < 0 || resumed || ticked || !sawCountdownA || !sawCountdownB) {
        /* Read before the stop, which frees the server. */
        int endState = (int)serverSimGetState(h.sim);
        loopbackHarnessStop(&h);
        UT_FAIL("after B's vote: both in the lobby after %d pumps (want within "
                "%d, server state %d, vote state ok %d); the game resumed %d, "
                "ticked %d; countdown seen by A %d, by B %d", lobbyAt,
                TP_STATE_MAX + VL_LOBBY_MAX, endState,
                (int)passed, (int)resumed, (int)ticked, (int)sawCountdownA,
                (int)sawCountdownB);
    }

    /* Neither client still shows the pause, and the server has none. A few
     * more pumps first, so a late pause event would have arrived. */
    for (int i = 0; i < 20; i++) {
        loopbackHarnessPump(&h);
    }
    uint8_t flagsA = clientSimGetServerPauseFlags(h.cs);
    uint8_t flagsB = clientSimGetServerPauseFlags(h.cs2);
    bool serverOff = !serverSimIsGamePaused(h.sim) &&
                     !serverSimIsPlayerTimeout(h.sim);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG((flagsA & SIM_PAUSE_FLAG_GAME) == 0 &&
                      (flagsB & SIM_PAUSE_FLAG_GAME) == 0 && serverOff,
                  "in the lobby: pause flags A %u B %u, server's pause off %d",
                  (unsigned)flagsA, (unsigned)flagsB, (int)serverOff);
    return 0;
}

/* ── -pausewhenempty: waiting for a human player ────────────────────── */

static void localFrames(ServerSim *sim, uint32_t *frame, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        serverSimLocalTick(sim, (*frame)++, NULL, NULL);
    }
}

/* With the setting on and no player, the game is paused from its first
 * frame, for no human players, and its clock stands at 0. A bot does not
 * start it, and the bot has its tank while it waits. A human does, within
 * one frame. The human leaving afterwards does not pause the game again. */
int run_sim_pause_when_empty_starts_paused(void) {
    static const BYTE kBot = 2;
    ServerSim *sim = makeEmptyRunningSim();
    UT_ASSERT(sim != NULL);
    UT_ASSERT(!serverSimGetPauseWhenEmpty(sim));
    serverSimSetPauseWhenEmpty(sim, true);
    UT_ASSERT(serverSimGetPauseWhenEmpty(sim));
    UT_ASSERT_MSG(serverSimGetTick(sim) == 0, "a new game must be at tick 0 (%u)",
                  (unsigned)serverSimGetTick(sim));

    uint32_t frame = 0;
    localFrames(sim, &frame, 1);
    UT_ASSERT_MSG(serverSimIsGamePaused(sim) && serverSimIsPausedForEmpty(sim),
                  "the game must wait for a human player from its first frame");
    UT_ASSERT(!serverSimAreBotsPaused(sim));
    {
        ControlEvent evt;
        serverSimFillPauseStateEvent(sim, &evt);
        UT_ASSERT_MSG(evt.u.pauseState.flags == SIM_PAUSE_FLAG_GAME &&
                      evt.u.pauseState.reason == SIM_PAUSE_REASON_NO_HUMANS &&
                      evt.u.pauseState.who == SIM_PAUSE_WHO_NONE,
                      "event: flags %u reason %u who %u",
                      (unsigned)evt.u.pauseState.flags,
                      (unsigned)evt.u.pauseState.reason,
                      (unsigned)evt.u.pauseState.who);
    }
    localFrames(sim, &frame, 5 * FPS);
    UT_ASSERT_MSG(serverSimGetTick(sim) == 0,
                  "the clock moved while the game waited (%u)",
                  (unsigned)serverSimGetTick(sim));
    UT_ASSERT(serverSimGetPauseSeconds(sim, SIM_PAUSE_GAME) == 5);

    /* A bot joins: the game still waits. */
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    ut_brain_stub_tick_ok(true);
    bool added = serverSimCreateBot(sim, kBot, "brains/GoalHunter/init.lua",
                                    "BotA", aiNone, gameOpen, false, 0, NULL);
    UT_ASSERT_MSG(added, "serverSimCreateBot failed");
    UT_ASSERT_MSG(sim->sim.tanks[kBot] != NULL,
                  "a bot added to a waiting game must have its tank");
    localFrames(sim, &frame, FPS);
    UT_ASSERT_MSG(serverSimIsPausedForEmpty(sim) && serverSimGetTick(sim) == 0,
                  "a bot must not start a waiting game (tick %u)",
                  (unsigned)serverSimGetTick(sim));

    /* A human joins: the game starts within one frame. */
    serverSimAddPlayer(sim, 1, "Human", false);
    localFrames(sim, &frame, 1);
    UT_ASSERT_MSG(!serverSimIsGamePaused(sim) && !serverSimIsPausedForEmpty(sim),
                  "a human joining must start the game");
    localFrames(sim, &frame, 10);
    uint32_t tickPlaying = serverSimGetTick(sim);
    UT_ASSERT_MSG(tickPlaying > 0, "the clock must move once the game starts");

    /* The human leaves: the game runs on. */
    serverSimRemovePlayer(sim, 1);
    localFrames(sim, &frame, 2 * FPS);
    UT_ASSERT_MSG(!serverSimIsGamePaused(sim) && !serverSimIsPausedForEmpty(sim),
                  "the last human leaving must not pause a game that has run");
    UT_ASSERT_MSG(serverSimGetTick(sim) > tickPlaying,
                  "the clock must go on after the human leaves (%u, %u)",
                  (unsigned)tickPlaying, (unsigned)serverSimGetTick(sim));

    serverSimDestroyBots(sim);
    ut_brain_stub_tick_ok(false);
    ut_brain_stub_lua(false);
    ut_brain_stub_arm(false);
    serverSimDestroy(sim);
    return 0;
}

/* With the setting off, an empty no-lobby game runs from its first frame,
 * and a human coming and going pauses nothing. */
int run_sim_pause_when_empty_off(void) {
    ServerSim *sim = makeEmptyRunningSim();
    UT_ASSERT(sim != NULL);
    uint32_t frame = 0;
    localFrames(sim, &frame, 1);
    UT_ASSERT_MSG(serverSimGetPauseFlags(sim) == 0 && !serverSimIsPausedForEmpty(sim),
                  "the game must not wait with the setting off");
    UT_ASSERT_MSG(serverSimGetTick(sim) > 0,
                  "the clock must move from the first frame");
    uint32_t tick = serverSimGetTick(sim);

    serverSimAddPlayer(sim, 1, "Human", false);
    localFrames(sim, &frame, FPS);
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);
    UT_ASSERT(serverSimGetTick(sim) > tick);
    tick = serverSimGetTick(sim);

    serverSimRemovePlayer(sim, 1);
    localFrames(sim, &frame, FPS);
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);
    UT_ASSERT(serverSimGetTick(sim) > tick);

    char status[256];
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strcmp(status, "bots: running; game: running; "
                                 "pause when empty: off") == 0,
                  "status: '%s'", status);
    serverSimDestroy(sim);
    return 0;
}

/* A lobby server never waits: not in the lobby, and not in a game started
 * from that lobby with no human player in it. */
int run_sim_pause_when_empty_lobby(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                               gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimIsLobbyEnabled(sim));
    UT_ASSERT(serverSimGetState(sim) == serverStateLobby);
    serverSimSetPauseWhenEmpty(sim, true);
    frames(sim, 2 * FPS);
    UT_ASSERT_MSG(serverSimGetPauseFlags(sim) == 0 && !serverSimIsPausedForEmpty(sim),
                  "a lobby must not wait");

    serverSimStartGame(sim);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    uint32_t frame = 0;
    localFrames(sim, &frame, FPS);
    UT_ASSERT_MSG(serverSimGetPauseFlags(sim) == 0 && !serverSimIsPausedForEmpty(sim),
                  "a game started from a lobby must not wait");
    UT_ASSERT_MSG(serverSimGetTick(sim) > 0,
                  "a game started from a lobby must run with no human");
    serverSimDestroy(sim);
    return 0;
}

/* The cause named with both causes on. A manual pause is named first, and a
 * change of cause with the same flags is one event. */
int run_sim_pause_when_empty_manual(void) {
    PauseSeen        seen;
    SubscriberHandle h;
    char             status[256];

    /* Waiting, then a manual pause, then a human, then the manual pause
     * off. */
    ServerSim *sim = makeEmptyRunningSim();
    UT_ASSERT(sim != NULL);
    pauseSeenReset(&seen);
    h = serverSimRegisterSubscriber(sim, pauseCount, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT(seen.count == 0);
    serverSimSetPauseWhenEmpty(sim, true);
    frames(sim, 1);
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                 SIM_PAUSE_WHO_NONE, "waiting");
    frames(sim, FPS);
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                 SIM_PAUSE_WHO_NONE, "a second of waiting");

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 2, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "manual pause on while waiting");
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "game: paused (manual + no human players, 1 s)") != NULL &&
                  strstr(status, "pause when empty: on") != NULL,
                  "status: '%s'", status);

    serverSimAddPlayer(sim, 1, "Human", false);
    frames(sim, 1);
    UT_ASSERT_MSG(!serverSimIsPausedForEmpty(sim) && serverSimIsGamePaused(sim),
                  "a human ends the wait but not the manual pause");
    PAUSE_EXPECT(seen, 2, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "a human joins under a manual pause");

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 3, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE,
                 "manual pause off with a human");
    UT_ASSERT(!serverSimIsGamePaused(sim));
    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);

    /* The reverse: waiting, a manual pause on and off with no human. The
     * game stays paused and the cause goes back to no human players. */
    sim = makeEmptyRunningSim();
    UT_ASSERT(sim != NULL);
    pauseSeenReset(&seen);
    h = serverSimRegisterSubscriber(sim, pauseCount, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    serverSimSetPauseWhenEmpty(sim, true);
    frames(sim, 1);
    PAUSE_EXPECT(seen, 1, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                 SIM_PAUSE_WHO_NONE, "waiting again");
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 2, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL,
                 SIM_PAUSE_WHO_CONSOLE, "manual pause on");
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    PAUSE_EXPECT(seen, 3, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                 SIM_PAUSE_WHO_NONE, "manual pause off with no human");
    UT_ASSERT(serverSimIsGamePaused(sim) && serverSimIsPausedForEmpty(sim));
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "game: paused (no human players") != NULL,
                  "status: '%s'", status);

    /* Turning the setting off ends the wait at once: one event. */
    serverSimSetPauseWhenEmpty(sim, false);
    PAUSE_EXPECT(seen, 4, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE,
                 "setting turned off");
    UT_ASSERT(!serverSimIsGamePaused(sim) && !serverSimIsPausedForEmpty(sim));
    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* The setting, when it never pauses, changes nothing. The same seeded game,
 * with a human there from before the first frame and two bots, is played
 * with the setting off and with it on; the human is there the whole time,
 * so the game never waits, and both must end in the same world. The bots
 * run the stub brain (a unit test has no Lua brain), so their inputs come
 * from the normal bot job and its no-input path.
 *
 * Returns false, with the step that failed in why, when the sim or a bot
 * cannot be made or the game was paused at the end. */
static bool playSeeded(bool whenEmpty, PauseWorld *out, char *why,
                       size_t whyLen) {
    static const BoloRandState kSeed = { { 0x12345678u, 0x9abcdef0u,
                                           0x0fedcba9u, 0x87654321u } };
    static const BYTE kBots[2] = { 1, 2 };
    bool ok = true;
    bolo_rand_restore(&kSeed);
    ServerSim *sim = ut_make_running_sim("Driver");
    if (sim == NULL) {
        snprintf(why, whyLen, "the sim could not be created");
        return false;
    }
    serverSimSetPauseWhenEmpty(sim, whenEmpty);
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    ut_brain_stub_tick_ok(true);
    for (int i = 0; i < 2 && ok; i++) {
        if (!serverSimCreateBot(sim, kBots[i], "brains/GoalHunter/init.lua",
                                i == 0 ? "BotA" : "BotB", aiNone, gameOpen,
                                false, 0, NULL)) {
            snprintf(why, whyLen, "bot %d could not be created", (int)kBots[i]);
            ok = false;
        }
    }
    if (ok) {
        uint32_t nextTick = serverSimGetTick(sim) + 1;
        for (uint32_t f = 0; f < 500; f++) {
            queueDriveInput(sim, &nextTick);
            serverSimLocalTick(sim, f, NULL, NULL);
        }
        captureWorld(sim, out);
        if (serverSimGetPauseFlags(sim) != 0) {
            snprintf(why, whyLen, "the game was paused at the end (flags %u)",
                     (unsigned)serverSimGetPauseFlags(sim));
            ok = false;
        }
    }
    serverSimDestroyBots(sim);
    ut_brain_stub_tick_ok(false);
    ut_brain_stub_lua(false);
    ut_brain_stub_arm(false);
    serverSimDestroy(sim);
    return ok;
}

int run_sim_pause_determinism(void) {
    PauseWorld *off = (PauseWorld *)malloc(sizeof(PauseWorld));
    PauseWorld *on  = (PauseWorld *)malloc(sizeof(PauseWorld));
    char whyOff[128] = "";
    char whyOn[128]  = "";
    UT_ASSERT(off != NULL && on != NULL);
    memset(off, 0, sizeof(PauseWorld));
    memset(on, 0, sizeof(PauseWorld));
    bool okOff = playSeeded(false, off, whyOff, sizeof(whyOff));
    bool okOn  = playSeeded(true, on, whyOn, sizeof(whyOn));
    bool same     = okOff && okOn && memcmp(off, on, sizeof(PauseWorld)) == 0;
    uint32_t tick = off->tick;
    bool botTanks = off->tanks[1].inUse && off->tanks[2].inUse;
    free(off);
    free(on);
    UT_ASSERT_MSG(okOff, "the game with the setting off: %s", whyOff);
    UT_ASSERT_MSG(okOn, "the game with the setting on: %s", whyOn);
    UT_ASSERT_MSG(tick >= 500, "the game must have run (tick %u)", (unsigned)tick);
    UT_ASSERT_MSG(botTanks, "both bots must have a tank in the game");
    UT_ASSERT_MSG(same, "-pausewhenempty changed a game it never paused");
    return 0;
}

/* Over the loopback harness: what setup saw of the server before the
 * client connected. */
typedef struct {
    bool     waited;   /* paused for no human players after the frames */
    uint32_t tick;     /* the game clock after them */
} WaitSetup;

#define WAIT_SETUP_FRAMES 50

/* Run on the fresh no-lobby server before the client connects: the setting
 * on, then frames with nobody in the server. */
static void wsPauseWhenEmpty(LoopbackHarness *h, void *user) {
    WaitSetup *ws = (WaitSetup *)user;
    serverSimSetPauseWhenEmpty(h->sim, true);
    for (uint32_t f = 0; f < WAIT_SETUP_FRAMES; f++) {
        serverSimLocalTick(h->sim, f, NULL, NULL);
    }
    ws->waited = serverSimIsGamePaused(h->sim) && serverSimIsPausedForEmpty(h->sim);
    ws->tick   = serverSimGetTick(h->sim);
}

static bool wsServerRunning(LoopbackHarness *h, void *user) {
    (void)user;
    return !serverSimIsGamePaused(h->sim);
}

static bool wsInGameNothingPaused(LoopbackHarness *h, void *user) {
    return gpHaveTank(h, user) && gpNothingPaused(h, user);
}

/* A server with the setting on waits at tick 0 with nobody in it. A UDP
 * client joins: the server's game starts within a bounded number of
 * frames, its clock moves, and the client reads nothing paused once it is
 * in the game. */
int run_loopback_join_waiting_server(void) {
    LoopbackHarness h;
    WaitSetup       ws;

    memset(&h, 0, sizeof(h));
    memset(&ws, 0, sizeof(ws));
    if (!loopbackHarnessStartPrepared(&h, "FirstHuman", false, NULL, 0x9A07Eu,
                                      wsPauseWhenEmpty, &ws)) {
        loopbackHarnessStop(&h);
        UT_FAIL("harness start failed");
    }
    loopbackHarnessUseVirtualClock(&h, true);
    if (!ws.waited || ws.tick != 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the server must wait at tick 0 for %d frames with nobody in "
                "it (waited %d, tick %u)", WAIT_SETUP_FRAMES, (int)ws.waited,
                (unsigned)ws.tick);
    }
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX, gpConnected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never connected to the waiting server");
    }
    int startedAt = loopbackHarnessPumpUntil(&h, GP_STATE_MAX, wsServerRunning,
                                             NULL);
    if (startedAt < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the join did not start the game within %d pumps", GP_STATE_MAX);
    }
    uint32_t tickStarted = serverSimGetTick(h.sim);
    loopbackHarnessPumpUntil(&h, GP_SETTLE, NULL, NULL);
    uint32_t tickLater = serverSimGetTick(h.sim);
    if (tickLater <= tickStarted) {
        loopbackHarnessStop(&h);
        UT_FAIL("the server clock did not move after the join (%u, %u)",
                (unsigned)tickStarted, (unsigned)tickLater);
    }
    int clearAt = loopbackHarnessPumpUntil(&h, GP_ESTABLISH_MAX,
                                           wsInGameNothingPaused, NULL);
    bool paused = serverSimIsGamePaused(h.sim);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(clearAt >= 0,
                  "the client never had its tank with nothing paused within "
                  "%d pumps", GP_ESTABLISH_MAX);
    UT_ASSERT_MSG(!paused, "the server's game paused again");
    return 0;
}

#define WS_SPECTATOR_CONNECT_MAX 600
#define WS_SPECTATOR_FRAMES      100

static bool wsSpectating(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_SPECTATING;
}

/* A spectator holds no player slot, so one that connects to a waiting
 * server does not start the game. */
int run_loopback_spectator_does_not_start_waiting_game(void) {
    LoopbackHarness h;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartSpectator(&h, "Viewer", 0x9A08Eu)) {
        loopbackHarnessStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    threadsWaitForMutex();
    serverSimSetPauseWhenEmpty(h.sim, true);
    uint32_t tick0 = serverSimGetTick(h.sim);
    threadsReleaseMutex();
    if (tick0 != 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the server's game must be at tick 0 before the first frame "
                "(%u)", (unsigned)tick0);
    }
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    loopbackHarnessPumpUntil(&h, WS_SPECTATOR_FRAMES, NULL, NULL);
    bool     waiting = serverSimIsGamePaused(h.sim) &&
                       serverSimIsPausedForEmpty(h.sim);
    uint32_t tick    = serverSimGetTick(h.sim);
    BYTE     humans  = serverSimGetNumHumans(h.sim);
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(humans == 0, "a spectator must not count as a human (%u)",
                  (unsigned)humans);
    UT_ASSERT_MSG(waiting && tick == 0,
                  "a spectator started the waiting game (waiting %d, tick %u)",
                  (int)waiting, (unsigned)tick);
    return 0;
}

/* ── A spectator is told the server's pause state ────────────────────── */

/* Pumps for a change of the pause state to reach the spectator's client. */
#define SP_STATE_MAX 120
/* Server frames (one per pump: each pump runs serverInstanceTick once) over
 * which the repeats of a game pause are counted. The server repeats the state
 * every 100 frames while the game is paused, so 300 frames bring 3 copies,
 * give or take one for where the window falls. */
#define SP_REPEAT_FRAMES 300
#define SP_REPEAT_MIN    2
#define SP_REPEAT_MAX    4
/* Server frames of a long pause: more than the server's 1000-tick spectator
 * timeout (CLIENT_TIMEOUT_TICKS). */
#define SP_LONG_FRAMES   1500

/* What the spectator's client has applied: every CTRL_PAUSE_STATE, those
 * with flags 0, and, while checking is on, those whose flags or reason
 * differ from want. */
typedef struct {
    int     count;
    int     zeros;
    int     odd;
    bool    checking;
    uint8_t wantFlags;
    uint8_t wantReason;
} SpSeen;

static void spCountPause(void *ctx, const struct ControlEvent *evt) {
    SpSeen *s = (SpSeen *)ctx;
    if (evt->type != CTRL_PAUSE_STATE) {
        return;
    }
    s->count++;
    if (evt->u.pauseState.flags == 0) {
        s->zeros++;
    }
    if (s->checking && (evt->u.pauseState.flags != s->wantFlags ||
                        evt->u.pauseState.reason != s->wantReason)) {
        s->odd++;
    }
}

static bool spBotsOnly(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetServerPauseFlags(h->cs) == SIM_PAUSE_FLAG_BOTS;
}

/* Pumps for a seeded spectator's seed to arrive (as test_spectator_capture.c
 * allows). */
#define SP_SEED_MAX 800

static bool spSeedReady(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimSpectatorSeedReady(h->cs);
}

/* The server console's game pause, under the tick mutex as the console
 * takes it. */
static void spSetGamePause(LoopbackHarness *h, bool on) {
    threadsWaitForMutex();
    serverSimSetManualPause(h->sim, SIM_PAUSE_GAME, on, SIM_PAUSE_WHO_CONSOLE);
    threadsReleaseMutex();
}

/* The observer's counter is on the test's stack: take it off the client
 * before the harness goes. */
static void spStop(LoopbackHarness *h) {
    if (h->cs != NULL) {
        clientSimSetControlObserver(h->cs, NULL, NULL);
    }
    loopbackHarnessStop(h);
}

/* Pump n server frames. */
static void spFrames(LoopbackHarness *h, int n) {
    loopbackHarnessPumpUntil(h, n, NULL, NULL);
}

/* A game pause seen through: the first copy arrives promptly with the
 * manual cause; over SP_REPEAT_FRAMES more frames the server repeats it
 * between SP_REPEAT_MIN and SP_REPEAT_MAX times, each the same; after the
 * resume one copy with flags 0 arrives and nothing more. Fills why and
 * returns false on the first thing wrong. The harness is left running. */
static bool spGamePauseCycle(LoopbackHarness *h, SpSeen *seen, char *why,
                             size_t whySize) {
    spSetGamePause(h, true);
    if (loopbackHarnessPumpUntil(h, SP_STATE_MAX, gpGamePaused, NULL) < 0) {
        snprintf(why, whySize, "not told of the game pause within %d pumps",
                 SP_STATE_MAX);
        return false;
    }
    uint8_t reason = clientSimGetServerPauseReason(h->cs);
    if (reason != SIM_PAUSE_REASON_MANUAL || seen->count != 1) {
        snprintf(why, whySize, "first copy: reason %u, %d applied (want "
                 "manual, 1)", (unsigned)reason, seen->count);
        return false;
    }
    seen->wantFlags  = SIM_PAUSE_FLAG_GAME;
    seen->wantReason = SIM_PAUSE_REASON_MANUAL;
    seen->checking   = true;
    spFrames(h, SP_REPEAT_FRAMES);
    seen->checking   = false;
    int repeats = seen->count - 1;
    if (repeats < SP_REPEAT_MIN || repeats > SP_REPEAT_MAX ||
        seen->odd != 0 || !gpGamePaused(h, NULL)) {
        snprintf(why, whySize, "%d repeat(s) in %d frames (want %d to %d), "
                 "%d with other contents, paused %d", repeats,
                 SP_REPEAT_FRAMES, SP_REPEAT_MIN, SP_REPEAT_MAX, seen->odd,
                 (int)gpGamePaused(h, NULL));
        return false;
    }

    spSetGamePause(h, false);
    if (loopbackHarnessPumpUntil(h, SP_STATE_MAX, gpNothingPaused, NULL) < 0) {
        snprintf(why, whySize, "flags did not read 0 within %d pumps of the "
                 "resume", SP_STATE_MAX);
        return false;
    }
    int atClear = seen->count;
    spFrames(h, SP_REPEAT_FRAMES);
    if (seen->zeros != 1 || seen->count != atClear) {
        snprintf(why, whySize, "after the resume: %d with flags 0 (want 1), "
                 "%d more after it (want 0)", seen->zeros,
                 seen->count - atClear);
        return false;
    }
    return true;
}

/* A spectator watching a running game is told when the server console
 * pauses it, with the manual cause, is sent the same state again every 100
 * frames while the pause goes on, and is told once when it ends. The delayed
 * feed sends nothing during a pause, so this is the only news of it the
 * spectator gets. Counted in server frames: one per pump. */
int run_loopback_spectator_sees_game_pause(void) {
    LoopbackHarness h;
    SpSeen seen;
    char why[160];

    memset(&h, 0, sizeof(h));
    memset(&seen, 0, sizeof(seen));
    if (!loopbackHarnessStartSpectator(&h, "Viewer", 0x9A09Eu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    clientSimSetControlObserver(h.cs, spCountPause, &seen);
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    loopbackHarnessPumpUntil(&h, GP_SETTLE, NULL, NULL);
    threadsWaitForMutex();
    uint32_t tick = serverSimGetTick(h.sim);
    threadsReleaseMutex();
    if (tick == 0) {
        spStop(&h);
        UT_FAIL("the server's game must be running before the pause");
    }
    if (seen.count != 0) {
        spStop(&h);
        UT_FAIL("a spectator of a game with nothing paused was sent %d "
                "CTRL_PAUSE_STATE", seen.count);
    }

    bool ok = spGamePauseCycle(&h, &seen, why, sizeof(why));
    spStop(&h);
    UT_ASSERT_MSG(ok, "game pause: %s", why);
    return 0;
}

/* A bot pause alone does not stop the game, so the feed flows and the
 * state is not repeated: one copy when it comes on, none over 300 frames,
 * one with flags 0 when it ends. */
int run_loopback_spectator_bot_pause_not_repeated(void) {
    LoopbackHarness h;
    SpSeen seen;

    memset(&h, 0, sizeof(h));
    memset(&seen, 0, sizeof(seen));
    if (!loopbackHarnessStartSpectator(&h, "BotViewer", 0x9A0DEu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    clientSimSetControlObserver(h.cs, spCountPause, &seen);
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    spFrames(&h, GP_SETTLE);

    threadsWaitForMutex();
    serverSimSetManualPause(h.sim, SIM_PAUSE_BOTS, true, SIM_PAUSE_WHO_CONSOLE);
    threadsReleaseMutex();
    int toldAt = loopbackHarnessPumpUntil(&h, SP_STATE_MAX, spBotsOnly, NULL);
    int atTold = seen.count;
    spFrames(&h, SP_REPEAT_FRAMES);
    int afterQuiet = seen.count;

    threadsWaitForMutex();
    serverSimSetManualPause(h.sim, SIM_PAUSE_BOTS, false, SIM_PAUSE_WHO_CONSOLE);
    threadsReleaseMutex();
    int clearedAt = loopbackHarnessPumpUntil(&h, SP_STATE_MAX, gpNothingPaused,
                                             NULL);
    spStop(&h);

    UT_ASSERT_MSG(toldAt >= 0 && atTold == 1,
                  "the bot pause must arrive once (told at %d, %d applied)",
                  toldAt, atTold);
    UT_ASSERT_MSG(afterQuiet == 1,
                  "a bot pause must not be repeated (%d applied over %d "
                  "frames)", afterQuiet, SP_REPEAT_FRAMES);
    UT_ASSERT_MSG(clearedAt >= 0,
                  "the spectator's flags did not read 0 within %d pumps of "
                  "the bot resume", SP_STATE_MAX);
    return 0;
}

/* A spectator seeded on a running game's delayed feed (a recording feeds the
 * ring, delay 0) through a game pause longer than the server's 1000-tick
 * spectator timeout. A paused game records no ticks, so the feed sends
 * nothing; only the repeated pause state, and the spectator's acks of it,
 * pass. Without them the server drops the spectator. At the end it is still
 * connected on the server, and after the resume its flags read 0. */
int run_loopback_spectator_survives_long_pause(void) {
    LoopbackHarness h;
    const char *fname = "test_spectator_long_pause.wbv";
    bool logging = false;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartSpectator(&h, "LongViewer", 0x9A0EEu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    /* The ring is fed by the recording (logWriteTick), as on a real host. */
    remove(fname);
    serverSimSetSpecDelayTicks(h.sim, 0);
    logCreate();
    logging = (logStart((char *)fname, h.sim, 0, MAX_TANKS, FALSE) == TRUE);
    serverInstanceCreateSpectatorRing(h.sim);
    if (!logging) {
        logDestroy();
        spStop(&h);
        UT_FAIL("logStart failed");
    }
    int seededAt = loopbackHarnessPumpUntil(&h, SP_SEED_MAX, spSeedReady, NULL);
    if (seededAt < 0) {
        logStop();
        logDestroy();
        spStop(&h);
        remove(fname);
        UT_FAIL("the spectator's seed never arrived within %d pumps",
                SP_SEED_MAX);
    }
    spFrames(&h, GP_SETTLE);

    spSetGamePause(&h, true);
    spFrames(&h, SP_LONG_FRAMES);
    int  spectators  = transportUdpServerGetSpectatorCount();
    bool stillPaused = gpGamePaused(&h, NULL);

    spSetGamePause(&h, false);
    int clearedAt = loopbackHarnessPumpUntil(&h, SP_STATE_MAX, gpNothingPaused,
                                             NULL);
    logStop();
    logDestroy();
    spStop(&h);
    remove(fname);

    UT_ASSERT_MSG(spectators == 1,
                  "the spectator was dropped during a %d-frame pause (%d "
                  "connected)", SP_LONG_FRAMES, spectators);
    UT_ASSERT_MSG(stillPaused, "the spectator's flags lost the game pause");
    UT_ASSERT_MSG(clearedAt >= 0,
                  "the spectator's flags did not read 0 within %d pumps of "
                  "the resume", SP_STATE_MAX);
    return 0;
}

/* A spectator of a -pausewhenempty server waiting at tick 0 for longer than
 * the server's 1000-tick spectator timeout. The ring is empty, so no
 * countdown is sent; only the repeated pause state keeps the spectator.
 * Then a human player joins and the spectator's flags read 0. */
int run_loopback_spectator_survives_long_wait(void) {
    LoopbackHarness h;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartSpectator(&h, "LongWaitViewer", 0x9A0FEu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    threadsWaitForMutex();
    serverSimSetPauseWhenEmpty(h.sim, true);
    threadsReleaseMutex();
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    spFrames(&h, SP_LONG_FRAMES);
    int spectators = transportUdpServerGetSpectatorCount();
    threadsWaitForMutex();
    uint32_t tick = serverSimGetTick(h.sim);
    threadsReleaseMutex();
    if (spectators != 1 || tick != 0 || !gpGamePaused(&h, NULL)) {
        spStop(&h);
        UT_FAIL("after a %d-frame wait: %d spectator(s) connected, tick %u, "
                "paused %d (want 1, 0, 1)", SP_LONG_FRAMES, spectators,
                (unsigned)tick, (int)gpGamePaused(&h, NULL));
    }

    if (!loopbackHarnessAddClient(&h, "Human")) {
        spStop(&h);
        UT_FAIL("the human player's connect failed");
    }
    int clearedAt = loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX,
                                             gpNothingPaused, NULL);
    spStop(&h);
    UT_ASSERT_MSG(clearedAt >= 0,
                  "the spectator's flags did not read 0 within %d pumps of "
                  "the human player's connect", GP_CONNECT_MAX);
    return 0;
}

/* The game is paused before the server accepts the spectator: once it is
 * spectating, it is told the game is paused, and told when it resumes. */
int run_loopback_spectator_joins_paused_game(void) {
    LoopbackHarness h;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartSpectator(&h, "LateViewer", 0x9A0AEu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    /* No pump yet, so the server has not seen the join. */
    spSetGamePause(&h, true);
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    if (loopbackHarnessPumpUntil(&h, SP_STATE_MAX, gpGamePaused, NULL) < 0) {
        spStop(&h);
        UT_FAIL("a spectator that joined a paused game was never told so");
    }
    uint8_t reason = clientSimGetServerPauseReason(h.cs);
    spSetGamePause(&h, false);
    int clearedAt = loopbackHarnessPumpUntil(&h, SP_STATE_MAX, gpNothingPaused,
                                             NULL);
    spStop(&h);
    UT_ASSERT_MSG(reason == SIM_PAUSE_REASON_MANUAL,
                  "the spectator's reason is %u, expected manual",
                  (unsigned)reason);
    UT_ASSERT_MSG(clearedAt >= 0,
                  "the spectator's flags did not read 0 within %d pumps of "
                  "the resume", SP_STATE_MAX);
    return 0;
}

/* A -pausewhenempty server waiting at tick 0: a spectator is told the game
 * is paused because the server waits for a human player, and the game stays
 * at tick 0. A human player joins: the game starts and the spectator's
 * flags read 0. */
int run_loopback_spectator_waiting_server(void) {
    LoopbackHarness h;

    memset(&h, 0, sizeof(h));
    if (!loopbackHarnessStartSpectator(&h, "WaitViewer", 0x9A0BEu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    threadsWaitForMutex();
    serverSimSetPauseWhenEmpty(h.sim, true);
    threadsReleaseMutex();
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    if (loopbackHarnessPumpUntil(&h, SP_STATE_MAX, gpGamePaused, NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator was not told the server is waiting within %d "
                "pumps", SP_STATE_MAX);
    }
    uint8_t reason = clientSimGetServerPauseReason(h.cs);
    threadsWaitForMutex();
    uint32_t tick = serverSimGetTick(h.sim);
    bool waiting = serverSimIsPausedForEmpty(h.sim);
    threadsReleaseMutex();
    if (reason != SIM_PAUSE_REASON_NO_HUMANS || tick != 0 || !waiting) {
        spStop(&h);
        UT_FAIL("expected a wait for a human player at tick 0 (reason %u, "
                "tick %u, waiting %d)", (unsigned)reason, (unsigned)tick,
                (int)waiting);
    }

    if (!loopbackHarnessAddClient(&h, "Human")) {
        spStop(&h);
        UT_FAIL("the human player's connect failed");
    }
    int clearedAt = loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX,
                                             gpNothingPaused, NULL);
    threadsWaitForMutex();
    bool paused = serverSimIsGamePaused(h.sim);
    threadsReleaseMutex();
    spStop(&h);
    UT_ASSERT_MSG(clearedAt >= 0,
                  "the spectator's flags did not read 0 within %d pumps of "
                  "the human player's connect", GP_CONNECT_MAX);
    UT_ASSERT_MSG(!paused, "the human player did not start the game");
    return 0;
}

/* A spectator in a lobby server's lobby watches it live, as a bus
 * subscriber. A manual game pause reaches it as it does a spectator of a
 * running game: once when it comes on, repeated every 100 frames while it
 * is on, once when it ends; the bus sends it no copy of its own. */
int run_loopback_spectator_live_lobby_pause(void) {
    LoopbackHarness h;
    SpSeen seen;
    char why[160];

    memset(&h, 0, sizeof(h));
    memset(&seen, 0, sizeof(seen));
    if (!loopbackHarnessStartSpectatorLobby(&h, "LobbyViewer", 0x9A0CEu)) {
        spStop(&h);
        UT_FAIL("lobby spectator harness start failed");
    }
    clientSimSetControlObserver(h.cs, spCountPause, &seen);
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    loopbackHarnessPumpUntil(&h, GP_SETTLE, NULL, NULL);
    if (!clientSimSpectatorIsLiveLobby(h.cs)) {
        spStop(&h);
        UT_FAIL("the spectator must be watching the live lobby");
    }

    if (seen.count != 0) {
        spStop(&h);
        UT_FAIL("a live spectator with nothing paused was sent %d "
                "CTRL_PAUSE_STATE", seen.count);
    }

    bool ok = spGamePauseCycle(&h, &seen, why, sizeof(why));
    bool live = clientSimSpectatorIsLiveLobby(h.cs);
    spStop(&h);
    UT_ASSERT_MSG(ok, "live lobby game pause: %s", why);
    UT_ASSERT_MSG(live, "the spectator left the live lobby");
    return 0;
}

/* Pumps within which the start of a countdown must reach the spectator. The
 * repeat every 100 frames would bring it later than this. */
#define SP_COUNTDOWN_MAX 40

/* What the spectator's client has applied of CTRL_PAUSE_STATE: how many,
 * and the countdown the last one carried. wantAbove is the count the
 * spCountAbove predicate waits to pass. */
typedef struct {
    int     count;
    uint8_t lastCountdown;
    int     wantAbove;
} SpCountdownSeen;

static void spCountCountdown(void *ctx, const struct ControlEvent *evt) {
    SpCountdownSeen *s = (SpCountdownSeen *)ctx;
    if (evt->type != CTRL_PAUSE_STATE) {
        return;
    }
    s->count++;
    s->lastCountdown = evt->u.pauseState.countdownSec;
}

static bool spCountAbove(LoopbackHarness *h, void *user) {
    (void)h;
    const SpCountdownSeen *s = (const SpCountdownSeen *)user;
    return s->count > s->wantAbove;
}

/* A player's pause, taken for the first seat that may take one: the human
 * player the harness added. Under the tick mutex, as the command arrives. */
static bool spPlayerPaused(LoopbackHarness *h, void *user) {
    int *slot = (int *)user;
    bool ok = false;
    threadsWaitForMutex();
    for (int s = 0; s < MAX_TANKS && !ok; s++) {
        if (serverSimPlayerPause(h->sim, (uint8_t)s, true) == SIM_PLAYER_PAUSE_OK) {
            *slot = s;
            ok = true;
        }
    }
    threadsReleaseMutex();
    return ok;
}

/* A spectator connected during a player's pause is sent the pause state
 * again when the pauser resumes and the countdown starts, at once rather
 * than with the next repeat. The resume is made right after a repeat has
 * arrived, so the next repeat is about 100 frames away. */
int run_pause_event_spectator_countdown(void) {
    LoopbackHarness h;
    SpCountdownSeen seen;
    int slot = -1;

    memset(&h, 0, sizeof(h));
    memset(&seen, 0, sizeof(seen));
    if (!loopbackHarnessStartSpectator(&h, "CountdownViewer", 0x9A10Eu)) {
        spStop(&h);
        UT_FAIL("spectator harness start failed");
    }
    clientSimSetControlObserver(h.cs, spCountCountdown, &seen);
    if (loopbackHarnessPumpUntil(&h, WS_SPECTATOR_CONNECT_MAX, wsSpectating,
                                 NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator never reached SPECTATING within %d pumps",
                WS_SPECTATOR_CONNECT_MAX);
    }
    threadsWaitForMutex();
    serverSimSetPausesPerPlayer(h.sim, 2);
    threadsReleaseMutex();
    if (!loopbackHarnessAddClient(&h, "Pauser")) {
        spStop(&h);
        UT_FAIL("the human player's connect failed");
    }
    if (loopbackHarnessPumpUntil(&h, GP_CONNECT_MAX, spPlayerPaused, &slot) < 0) {
        spStop(&h);
        UT_FAIL("no player's pause was taken within %d pumps", GP_CONNECT_MAX);
    }
    if (loopbackHarnessPumpUntil(&h, SP_STATE_MAX, gpGamePaused, NULL) < 0) {
        spStop(&h);
        UT_FAIL("the spectator was not told of the player's pause within %d "
                "pumps", SP_STATE_MAX);
    }

    /* Wait for a repeat, then resume at once. */
    seen.wantAbove = seen.count;
    if (loopbackHarnessPumpUntil(&h, SP_REPEAT_FRAMES, spCountAbove, &seen) < 0) {
        spStop(&h);
        UT_FAIL("no repeat of the pause state within %d frames",
                SP_REPEAT_FRAMES);
    }
    threadsWaitForMutex();
    SimPlayerPauseResult r = serverSimPlayerPause(h.sim, (uint8_t)slot, false);
    threadsReleaseMutex();
    if (r != SIM_PLAYER_PAUSE_OK) {
        spStop(&h);
        UT_FAIL("the pauser's resume was refused (%d)", (int)r);
    }
    uint8_t before = seen.lastCountdown;
    seen.wantAbove = seen.count;
    int toldAt = loopbackHarnessPumpUntil(&h, SP_COUNTDOWN_MAX, spCountAbove,
                                          &seen);
    uint8_t countdown = seen.lastCountdown;
    spStop(&h);
    UT_ASSERT_MSG(before == 0, "the pause state carried a countdown (%u) "
                  "before the resume", (unsigned)before);
    UT_ASSERT_MSG(toldAt >= 0, "the countdown's start was not sent within %d "
                  "pumps", SP_COUNTDOWN_MAX);
    UT_ASSERT_MSG(countdown > 0 && countdown <= SIM_TIMEOUT_COUNTDOWN_SECONDS,
                  "the state sent at the countdown's start carried %u, want 1 "
                  "to %d", (unsigned)countdown, SIM_TIMEOUT_COUNTDOWN_SECONDS);
    return 0;
}

/* The Log Viewer's spectator host reads the pause state through the
 * spectator_drain.h seam: the flags and the reason the client was last
 * told, the count of pause states applied (which moves on a repeat with the
 * same contents), and zeros for nothing paused or no client. */
int run_spec_drain_server_pause(void) {
    ClientSim *cs = clientSimAlloc();
    uint8_t flags = 0xAA;
    uint8_t reason = 0xAA;
    uint32_t events = 0xAAAAu;

    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    specDrainServerPause(cs, &flags, &reason, &events);
    UT_ASSERT_MSG(flags == 0 && reason == 0 && events == 0,
                  "a new client read flags %u reason %u count %u",
                  (unsigned)flags, (unsigned)reason, (unsigned)events);

    applyPauseState(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                    SIM_PAUSE_WHO_NONE);
    specDrainServerPause(cs, &flags, &reason, &events);
    UT_ASSERT(flags == SIM_PAUSE_FLAG_GAME);
    UT_ASSERT(reason == SIM_PAUSE_REASON_NO_HUMANS);
    UT_ASSERT_MSG(events == 1, "count %u after one event", (unsigned)events);

    /* The same state again, as the server repeats it during a game pause:
     * the contents read the same, the count moves. */
    applyPauseState(cs, SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                    SIM_PAUSE_WHO_NONE);
    specDrainServerPause(cs, &flags, &reason, &events);
    UT_ASSERT(flags == SIM_PAUSE_FLAG_GAME);
    UT_ASSERT(reason == SIM_PAUSE_REASON_NO_HUMANS);
    UT_ASSERT_MSG(events == 2, "count %u after a repeat", (unsigned)events);

    applyPauseState(cs, SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_REASON_MANUAL, 2);
    specDrainServerPause(cs, &flags, &reason, NULL);
    UT_ASSERT(flags == SIM_PAUSE_FLAG_BOTS);
    UT_ASSERT(reason == SIM_PAUSE_REASON_MANUAL);

    applyPauseState(cs, 0, SIM_PAUSE_REASON_NONE, SIM_PAUSE_WHO_NONE);
    specDrainServerPause(cs, &flags, &reason, &events);
    UT_ASSERT(flags == 0 && reason == 0 && events == 4);

    flags = 0xAA;
    reason = 0xAA;
    events = 0xAAAAu;
    specDrainServerPause(NULL, &flags, &reason, &events);
    UT_ASSERT_MSG(flags == 0 && reason == 0 && events == 0,
                  "a NULL handle read flags %u reason %u count %u",
                  (unsigned)flags, (unsigned)reason, (unsigned)events);
    clientSimDestroy(cs);
    return 0;
}

/* The lines of the pause note, for the game client and the Log Viewer's
 * spectator host alike. */
int run_pause_note_lines(void) {
    langid lines[2];
    int n;

    n = langPauseNoteLines(0, SIM_PAUSE_REASON_NONE, lines);
    UT_ASSERT_MSG(n == 0, "nothing paused gave %d line(s)", n);

    n = langPauseNoteLines(SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_MANUAL, lines);
    UT_ASSERT(n == 1 && lines[0] == STR_PAUSE_NOTE_GAME);

    n = langPauseNoteLines(SIM_PAUSE_FLAG_GAME, SIM_PAUSE_REASON_NO_HUMANS,
                           lines);
    UT_ASSERT(n == 1 && lines[0] == STR_PAUSE_NOTE_WAITING);

    n = langPauseNoteLines(SIM_PAUSE_FLAG_BOTS, SIM_PAUSE_REASON_MANUAL, lines);
    UT_ASSERT(n == 1 && lines[0] == STR_PAUSE_NOTE_AI);

    n = langPauseNoteLines(SIM_PAUSE_FLAG_GAME | SIM_PAUSE_FLAG_BOTS,
                           SIM_PAUSE_REASON_MANUAL, lines);
    UT_ASSERT(n == 2 && lines[0] == STR_PAUSE_NOTE_GAME &&
              lines[1] == STR_PAUSE_NOTE_AI);

    n = langPauseNoteLines(SIM_PAUSE_FLAG_GAME | SIM_PAUSE_FLAG_BOTS,
                           SIM_PAUSE_REASON_NO_HUMANS, lines);
    UT_ASSERT(n == 2 && lines[0] == STR_PAUSE_NOTE_WAITING &&
              lines[1] == STR_PAUSE_NOTE_AI);
    return 0;
}

/* ── -pausewhenempty: the empty time after the last human leaves ────── */

/* Frames of the empty time with -emptyresetmins 1. */
#define EMPTY_FRAMES (60u * FPS)

/* A no-lobby game with the setting on and the empty time at one minute,
 * waiting for its first human player after one frame. */
static ServerSim *makeEmptyTimeSim(bool newGame, uint32_t *frame) {
    ServerSim *sim = makeEmptyRunningSim();
    if (sim == NULL) {
        return NULL;
    }
    serverSimSetPauseWhenEmpty(sim, true);
    serverSimSetPauseWhenEmptyNewGame(sim, newGame);
    serverSimSetEmptyResetMinutes(sim, 1);
    localFrames(sim, frame, 1);
    return sim;
}

/* One frame as serverInstanceTick runs it: the local tick, then the check.
 * Returns what the check returned. */
static bool emptyFrame(ServerSim *sim, uint32_t *frame) {
    serverSimLocalTick(sim, (*frame)++, NULL, NULL);
    return serverSimPauseWhenEmptyCheck(sim);
}

/* A human plays 100 frames: the check never asks for a new game. */
static bool humanPlays(ServerSim *sim, uint32_t *frame) {
    bool fired = false;
    serverSimAddPlayer(sim, 1, "Human", false);
    for (int f = 0; f < 100; f++) {
        if (emptyFrame(sim, frame)) {
            fired = true;
        }
    }
    return fired;
}

/* The last human leaves; for one frame short of the empty time the game
 * runs on. A human comes back: the count is cleared, and once they leave
 * again it takes the whole empty time once more before the check asks for
 * a new game. The game clock goes on the whole time: it is the same game. */
int run_sim_pause_when_empty_rejoin_keeps_game(void) {
    uint32_t frame = 0;
    ServerSim *sim = makeEmptyTimeSim(true, &frame);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimIsPausedForEmpty(sim));
    UT_ASSERT_MSG(!humanPlays(sim, &frame), "the check fired with a human in the game");
    uint32_t tickPlayed = serverSimGetTick(sim);
    UT_ASSERT_MSG(tickPlayed > 0, "the game must run with a human in it");

    serverSimRemovePlayer(sim, 1);
    bool fired = false;
    bool paused = false;
    for (uint32_t f = 0; f < EMPTY_FRAMES - 1; f++) {
        if (emptyFrame(sim, &frame)) {
            fired = true;
        }
        if (serverSimIsGamePaused(sim)) {
            paused = true;
        }
    }
    UT_ASSERT_MSG(!fired, "the check fired before the empty time was up");
    UT_ASSERT_MSG(!paused, "the game paused in the empty time");
    UT_ASSERT_MSG(sim->pause.emptyFrames == 1,
                  "one frame of the empty time must be left (%d)",
                  (int)sim->pause.emptyFrames);
    uint32_t tickEmpty = serverSimGetTick(sim);
    UT_ASSERT_MSG(tickEmpty > tickPlayed, "the game must run on with no human");

    /* A human comes back in the last frame of the time. */
    serverSimAddPlayer(sim, 1, "Human", false);
    UT_ASSERT_MSG(!emptyFrame(sim, &frame),
                  "the check fired with a human back in the game");
    UT_ASSERT_MSG(sim->pause.emptyFrames <= 0,
                  "a human joining must clear the count (%d)",
                  (int)sim->pause.emptyFrames);

    /* They leave again: the time starts again from the beginning. */
    serverSimRemovePlayer(sim, 1);
    uint32_t firedAt = 0;
    for (uint32_t f = 1; f <= EMPTY_FRAMES + 10 && firedAt == 0; f++) {
        if (emptyFrame(sim, &frame)) {
            firedAt = f;
        }
        if (serverSimIsGamePaused(sim)) {
            paused = true;
        }
    }
    UT_ASSERT_MSG(firedAt == EMPTY_FRAMES,
                  "after the second leave the check must fire on frame %u "
                  "(fired on %u)", (unsigned)EMPTY_FRAMES, (unsigned)firedAt);
    UT_ASSERT_MSG(!paused, "the game paused in the second empty time");
    UT_ASSERT_MSG(serverSimGetTick(sim) > tickEmpty,
                  "the clock must have gone on in the same game (%u, %u)",
                  (unsigned)tickEmpty, (unsigned)serverSimGetTick(sim));
    serverSimDestroy(sim);
    return 0;
}

/* A game that has never had a human player waits at tick 0 and is never
 * ended for being empty. */
int run_sim_pause_when_empty_no_human_ever(void) {
    uint32_t frame = 0;
    ServerSim *sim = makeEmptyTimeSim(true, &frame);
    UT_ASSERT(sim != NULL);
    bool fired = false;
    for (uint32_t f = 0; f < 10000; f++) {
        if (emptyFrame(sim, &frame)) {
            fired = true;
        }
    }
    UT_ASSERT_MSG(!fired, "the check fired for a game that never had a human");
    UT_ASSERT_MSG(serverSimIsPausedForEmpty(sim) && serverSimGetTick(sim) == 0,
                  "the game must still wait at tick 0 (waiting %d, tick %u)",
                  (int)serverSimIsPausedForEmpty(sim),
                  (unsigned)serverSimGetTick(sim));
    serverSimDestroy(sim);
    return 0;
}

/* -noemptyreset: when the empty time is up the game is paused where it
 * stands, not ended. Its clock stays where it stood until a human joins;
 * then the game runs again within one frame from that tick. */
int run_sim_pause_when_empty_noemptyreset_pauses(void) {
    uint32_t frame = 0;
    ServerSim *sim = makeEmptyTimeSim(false, &frame);
    UT_ASSERT(sim != NULL);
    UT_ASSERT_MSG(!humanPlays(sim, &frame), "the check fired with a human in the game");

    serverSimRemovePlayer(sim, 1);
    bool fired = false;
    for (uint32_t f = 0; f < EMPTY_FRAMES; f++) {
        if (emptyFrame(sim, &frame)) {
            fired = true;
        }
    }
    UT_ASSERT_MSG(!fired, "-noemptyreset must never ask for a new game");
    UT_ASSERT_MSG(serverSimIsGamePaused(sim) && serverSimIsPausedForEmpty(sim),
                  "the game must be paused for no human players when the "
                  "empty time is up");
    uint32_t stood = serverSimGetTick(sim);
    UT_ASSERT_MSG(stood > 0, "the game must have run (tick %u)", (unsigned)stood);
    for (uint32_t f = 0; f < 5 * FPS; f++) {
        if (emptyFrame(sim, &frame)) {
            fired = true;
        }
    }
    UT_ASSERT_MSG(!fired, "the check fired while the game was paused");
    UT_ASSERT_MSG(serverSimGetTick(sim) == stood,
                  "the clock moved in the pause (%u to %u)", (unsigned)stood,
                  (unsigned)serverSimGetTick(sim));

    serverSimAddPlayer(sim, 1, "Human", false);
    UT_ASSERT(!emptyFrame(sim, &frame));
    UT_ASSERT_MSG(!serverSimIsGamePaused(sim) && !serverSimIsPausedForEmpty(sim),
                  "a human joining must end the pause within one frame");
    uint32_t resumed = serverSimGetTick(sim);
    UT_ASSERT_MSG(resumed > stood && resumed - stood < 10,
                  "the game must go on from the tick it stood at (%u, %u)",
                  (unsigned)stood, (unsigned)resumed);
    serverSimDestroy(sim);
    return 0;
}

/* A human joins and leaves and the empty time passes many times over: the
 * check never fires and never pauses, nor changes the count. */
static bool checkNeverActs(ServerSim *sim, char *why, size_t whyLen) {
    uint32_t frame = 0;
    serverSimAddPlayer(sim, 1, "Human", false);
    for (int f = 0; f < 100; f++) {
        if (emptyFrame(sim, &frame)) {
            snprintf(why, whyLen, "the check fired with a human in the game");
            return false;
        }
    }
    serverSimRemovePlayer(sim, 1);
    for (uint32_t f = 0; f < 10000; f++) {
        int32_t before = sim->pause.emptyFrames;
        if (emptyFrame(sim, &frame)) {
            snprintf(why, whyLen, "the check fired on frame %u", (unsigned)f);
            return false;
        }
        if (serverSimIsGamePaused(sim) || serverSimIsPausedForEmpty(sim)) {
            snprintf(why, whyLen, "the game was paused on frame %u", (unsigned)f);
            return false;
        }
        if (sim->pause.emptyFrames != before) {
            snprintf(why, whyLen, "the check changed the count on frame %u",
                     (unsigned)f);
            return false;
        }
    }
    return true;
}

/* With the setting off, and with it on in a lobby server's game, the check
 * does nothing. */
int run_sim_pause_when_empty_check_off(void) {
    char why[128] = "";
    ServerSim *sim = makeEmptyRunningSim();
    UT_ASSERT(sim != NULL);
    serverSimSetEmptyResetMinutes(sim, 1);
    bool ok = checkNeverActs(sim, why, sizeof(why));
    serverSimDestroy(sim);
    UT_ASSERT_MSG(ok, "setting off: %s", why);

    BYTE emap[6000] = E_MAP;
    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimIsLobbyEnabled(sim));
    serverSimSetPauseWhenEmpty(sim, true);
    serverSimSetPauseWhenEmptyNewGame(sim, true);
    serverSimSetEmptyResetMinutes(sim, 1);
    serverSimStartGame(sim);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    ok = checkNeverActs(sim, why, sizeof(why));
    serverSimDestroy(sim);
    UT_ASSERT_MSG(ok, "lobby server: %s", why);
    return 0;
}
