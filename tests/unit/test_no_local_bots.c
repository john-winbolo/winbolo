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

/*
 * WinBoloDS -bothostsonly: the server never runs bots itself. They run on
 * players' computers or in WinBoloBotHost programs, which can be on the
 * server's computer.
 *
 * run_no_local_bots_room             — the free Bot Host slots, less the
 *                                      bots that wait (botHostNoLocalRoom)
 * run_no_local_bots_capacity         — -botcapacity 0 or none goes with
 *                                      it, above 0 is refused
 * run_no_local_bots_wait_option      — -bothostsonly-wait: the values it
 *                                      takes, 0 included, and the frames a
 *                                      seat waits for each
 * run_no_local_bots_same_computer    — a WinBoloBotHost on the server's
 *                                      computer has its slots, however it
 *                                      joined; a player's host there has 0
 * run_no_local_bots_add_bot_refused  — a lobby Add Bot with no Bot Host
 *                                      room is CMD_REJECT_NO_BOT_HOST and
 *                                      takes no seat; with room it is not,
 *                                      and the bot waits with no brain
 * run_no_local_bots_runner_no_brain  — the bot manager builds no brain:
 *                                      an added bot waits for a Bot Host,
 *                                      a round start and a seat back from
 *                                      its host wait too, and a host may
 *                                      take it
 *
 * The unit binary's luaBrainInstanceCreate is the fixture brain in
 * test_stubs.c, armed to succeed, so a build that should not happen is
 * counted (ut_brain_stub_creates). Reads the ServerSim struct and the UDP
 * server's tables directly; the unittests profile permits it.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "client_command.h"        /* CMD_LOBBY_ADD_BOT, CmdResult */
#include "everard_map.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* sim->botMgr */
#include "server_sim_lifecycle.h"  /* serverSimSetBotBrainPath/AiType */
#include "threads.h"
#include "bot_manager.h"           /* botManagerSetNoLocalBrains */
#include "bot_host_link.h"         /* botHostNoLocalRoom */
#include "brain_pack.h"            /* BRAIN_PACK_CAP_FULL_MAP */
#include "bolo_addr.h"             /* boloAddrParse */
#include "transport_udp.h"         /* transportUdpServerSetNoLocalBots */
#include "transport_udp_server_internal.h" /* udpServer, serverBotHostsReset */
#include "server_args.h"           /* serverArgsNoLocalBots* */
#include "test_harness.h"

/* Turns -bothostsonly off: the transport's and the bot manager's switches,
 * the wait back to its default, and the brain stub back to failing. */
static void nlbOptionOff(void) {
    transportUdpServerSetNoLocalBots(false);
    botManagerSetNoLocalBrains(false);
    botManagerSetNoLocalWaitMs(BOT_NO_LOCAL_WAIT_DEFAULT_MS);
    ut_brain_stub_arm(false);
}

/* ── The room ─────────────────────────────────────────────────────── */

static int nlb_room_body(void) {
    int slots[3] = {4, 2, 3};
    int bots[3]  = {1, 2, 0};
    bool open[3] = {true, true, false};

    /* 3 free on the first host, none on the second, the third may take
       none. */
    UT_ASSERT(botHostNoLocalRoom(slots, bots, open, 3, 0) == 3);
    /* The bots that already wait take that room first. */
    UT_ASSERT(botHostNoLocalRoom(slots, bots, open, 3, 2) == 1);
    UT_ASSERT(botHostNoLocalRoom(slots, bots, open, 3, 3) == 0);
    UT_ASSERT_MSG(botHostNoLocalRoom(slots, bots, open, 3, 5) == 0,
                  "the room is never below 0");
    /* A host with more bots than slots gives no room back to the others. */
    bots[0] = 6;
    UT_ASSERT(botHostNoLocalRoom(slots, bots, open, 3, 0) == 0);
    /* The open one with room counts once it may take bots. */
    open[2] = true;
    UT_ASSERT(botHostNoLocalRoom(slots, bots, open, 3, 0) == 3);
    /* No hosts at all. */
    UT_ASSERT(botHostNoLocalRoom(slots, bots, open, 0, 0) == 0);
    UT_ASSERT(botHostNoLocalRoom(NULL, NULL, NULL, 3, 0) == 0);
    return 0;
}

/* ── -botcapacity beside it ───────────────────────────────────────── */

static int nlb_capacity_body(void) {
    int out = 99;

    /* Neither -botcapacity nor -maxbots: the server's slots are 0. */
    UT_ASSERT(serverArgsNoLocalBotsCapacity(-1, &out));
    UT_ASSERT_MSG(out == 0, "no capacity given gives %d, expected 0", out);
    out = 99;
    UT_ASSERT(serverArgsNoLocalBotsCapacity(0, &out));
    UT_ASSERT(out == 0);
    /* Above 0 asks the server to run bots: refused, out left alone. */
    out = 99;
    UT_ASSERT(!serverArgsNoLocalBotsCapacity(1, &out));
    UT_ASSERT(!serverArgsNoLocalBotsCapacity(16, &out));
    UT_ASSERT_MSG(out == 99, "a refused capacity must not set out");
    UT_ASSERT(serverArgsNoLocalBotsCapacity(0, NULL));
    return 0;
}

/* ── -bothostsonly-wait ────────────────────────────────────────────── */

static int nlb_wait_option_body(void) {
    static const char *const bad[] = {"", "-1", "abc", "3601", "10s", "1.5",
                                      "99999999999"};
    uint32_t ms = 7u;
    const uint32_t frameMs = (uint32_t)(GAME_TICK_LENGTH * 2);
    ServerSim *sim;
    BotContext *bot;
    size_t i;

    UT_ASSERT(serverArgsNoLocalBotsWait("30", &ms) && ms == 30000u);
    UT_ASSERT_MSG(serverArgsNoLocalBotsWait("0", &ms) && ms == 0u,
                  "-bothostsonly-wait 0 gave %u ms", (unsigned)ms);
    UT_ASSERT(serverArgsNoLocalBotsWait("3600", &ms) && ms == 3600000u);
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        ms = 7u;
        UT_ASSERT_MSG(!serverArgsNoLocalBotsWait(bad[i], &ms) && ms == 7u,
                      "-bothostsonly-wait \"%s\" was taken", bad[i]);
    }
    UT_ASSERT(!serverArgsNoLocalBotsWait(NULL, &ms));
    UT_ASSERT(botManagerNoLocalWaitMs() == BOT_NO_LOCAL_WAIT_DEFAULT_MS);
    UT_ASSERT(BOT_NO_LOCAL_WAIT_DEFAULT_MS == 30000u);

    /* The frames a waiting seat waits for each value. */
    sim = ut_make_running_sim("Human");
    UT_ASSERT(sim != NULL);
    bot = &sim->botMgr.bots[3];
    bot->active = true;
    bot->held = true;
    bot->waitHost = true;

    botManagerSetNoLocalWaitMs(10000u);
    bot->waitHostFrames = 10000u / frameMs - 1u;
    UT_ASSERT_MSG(!botManagerNoLocalWaitedTooLong(sim, 3),
                  "a seat counted as waiting 10 s one frame early");
    bot->waitHostFrames++;
    UT_ASSERT(botManagerNoLocalWaitedTooLong(sim, 3));

    botManagerSetNoLocalWaitMs(0u);
    bot->waitHostFrames = 0u;
    UT_ASSERT_MSG(botManagerNoLocalWaitedTooLong(sim, 3),
                  "with -bothostsonly-wait 0 a waiting seat must go at once");
    /* Only a seat that waits counts. */
    bot->waitHost = false;
    UT_ASSERT(!botManagerNoLocalWaitedTooLong(sim, 3));

    botManagerSetNoLocalWaitMs(BOT_NO_LOCAL_WAIT_DEFAULT_MS);
    bot->held = false;
    bot->active = false;
    serverSimDestroy(sim);
    return 0;
}

/* ── Add Bot ──────────────────────────────────────────────────────── */

static ServerSim *nlbLobbySim(const char *brainPath) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island",
                                               gameOpen, false, 0, -1);
    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, true);
    serverSimSetBotAiType(sim, aiYes);
    serverSimSetBotBrainPath(sim, brainPath);
    /* Host sits in slot 0 so lobbyClientMayEdit(sim, 0) is true. */
    serverSimAddPlayer(sim, 0, "Host", false);
    return sim;
}

static CmdResult nlbAddBot(ServerSim *sim) {
    ClientCommand cmd;
    CmdResult r;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_LOBBY_ADD_BOT;
    cmd.cmdSeq = 1;
    threadsWaitForMutex();
    r = serverSimApplyCommand(sim, 0, &cmd);
    threadsReleaseMutex();
    return r;
}

/* Bot Host 0: a dedicated host on another computer with this many slots,
 * holding the brain files, its install holding the lobby's brain (brain 0
 * of the brain files, named for brainPath). */
static void nlbConnectHost(uint8_t slots, const char *brainPath) {
    BotHostConn *hc = &udpServer.botHosts[0];
    BrainSyncManifest *man = &udpServer.brainManifest;
    memset(hc, 0, sizeof(*hc));
    hc->connected = true;
    hc->slots = slots;
    hc->slotOvr.override = -1;
    hc->syncReady = true;
    hc->syncGen = 1;
    hc->caps = BRAIN_PACK_CAP_FULL_MAP;
    hc->connId = 500;
    hc->brainInPlace[0] = true;
    SDL_strlcpy(hc->name, "nlbhost", sizeof(hc->name));
    man->brainCount = 1;
    serverBotHostBrainName(brainPath, man->brains[0].name,
                           sizeof(man->brains[0].name));
    udpServer.brainManifestGen = 1;
    serverBotHostMachineKnownForTest(0);
}

/* ── A host on the server's computer ──────────────────────────────── */

/* Each way a host can join a server on its own computer, with the option on.
 * A host on the -bothosts list and one that gave the -bothostkey leave the
 * same connection; a -botpool host's is marked poolHost. */
static int nlb_same_computer_body(void) {
    static const struct {
        const char *what;
        bool pool, player;
        int room;
    } join[] = {
        {"a listed or keyed WinBoloBotHost", false, false, 4},
        {"a pool WinBoloBotHost", true, false, 4},
        {"a player's Bot Host", false, true, 0},
    };
    static const char path[] = "test_no_local_bots_same.lua";
    ServerSim *sim;
    char fail[160] = "";
    size_t i;
    FILE *f = fopen(path, "wb");
    UT_ASSERT(f != NULL);
    fputs("-- fixture\n", f);
    fclose(f);

    sim = nlbLobbySim(path);
    UT_ASSERT(sim != NULL);
    transportUdpServerSetNoLocalBots(true);
    botManagerSetNoLocalBrains(true);
    for (i = 0; i < sizeof(join) / sizeof(join[0]) && fail[0] == '\0'; i++) {
        BotHostConn *hc = &udpServer.botHosts[0];
        int room;
        serverBotHostsFree();
        serverBotHostsReset();
        nlbConnectHost(4, path);
        hc->poolHost = join[i].pool;
        hc->playerHost = join[i].player;
        if (!boloAddrParse("127.0.0.1:27500", 1, &hc->addr)) {
            SDL_strlcpy(fail, "setup: no loopback address", sizeof(fail));
            break;
        }
        serverBotHostMachineTickForTest();
        room = transportUdpServerNoLocalBotsRoom(sim, 0);
        if (!serverBotHostMachineKnownGetForTest(0)) {
            SDL_snprintf(fail, sizeof(fail), "%s: its computer is not known",
                         join[i].what);
        } else if (room != join[i].room) {
            SDL_snprintf(fail, sizeof(fail),
                         "%s on the server's computer has room for %d bots "
                         "with -bothostsonly, expected %d", join[i].what, room,
                         join[i].room);
        }
    }

    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.brainManifestGen = 0;
    memset(&udpServer.brainManifest, 0, sizeof(udpServer.brainManifest));
    serverSimDestroy(sim);
    remove(path);
    if (fail[0] != '\0') UT_FAIL("%s", fail);
    return 0;
}

static int nlb_add_bot_refused_body(void) {
    static const char path[] = "test_no_local_bots_add.lua";
    ServerSim *sim;
    CmdResult r;
    int seat = -1, i;
    const char *fail = NULL;
    FILE *f = fopen(path, "wb");
    UT_ASSERT(f != NULL);
    fputs("-- fixture\n", f);
    fclose(f);

    UT_ASSERT((int)CMD_REJECT_NO_BOT_HOST == 19);
    sim = nlbLobbySim(path);
    UT_ASSERT(sim != NULL);
    serverBotHostsFree();
    serverBotHostsReset();
    ut_brain_stub_arm(true);

    /* No Bot Host is connected, so none has room: the add is refused and
       no seat is taken. */
    transportUdpServerSetNoLocalBots(true);
    botManagerSetNoLocalBrains(true);
    if (!transportUdpServerNoLocalBots()) {
        fail = "the option does not read back";
    } else if (transportUdpServerNoLocalBotsRoom(sim, 0) != 0) {
        fail = "no Bot Host, yet room counted";
    } else if ((r = nlbAddBot(sim)) != CMD_REJECT_NO_BOT_HOST) {
        fail = "Add Bot with -bothostsonly and no Bot Host was not refused "
               "with CMD_REJECT_NO_BOT_HOST";
    } else if (serverSimGetLobbyBotCount(sim) != 0) {
        fail = "a refused Add Bot took a seat";
    }

    /* A Bot Host on another computer with 1 slot: the add goes on, and the
       bot waits for that host with no brain here. Its room is then spoken
       for, so a second add is refused. */
    if (fail == NULL) {
        nlbConnectHost(1, path);
        if (transportUdpServerNoLocalBotsRoom(sim, 0) != 1) {
            fail = "a host with 1 free slot does not count as room for 1";
        } else if (nlbAddBot(sim) == CMD_REJECT_NO_BOT_HOST) {
            fail = "Add Bot with a Bot Host that has room was refused";
        } else if (serverSimGetLobbyBotCount(sim) != 1) {
            fail = "Add Bot with room took no seat";
        }
        for (i = 0; i < MAX_TANKS && fail == NULL; i++) {
            if (botManagerIsBot(sim, (BYTE)i)) seat = i;
        }
        if (fail == NULL && seat < 0) fail = "the added bot is not a bot";
        if (fail == NULL && (!botManagerIsWaitingHost(sim, (BYTE)seat) ||
                             ut_brain_stub_creates(seat) != 0)) {
            fail = "the added bot got a brain on the server instead of "
                   "waiting for a Bot Host";
        }
        if (fail == NULL && transportUdpServerNoLocalBotsRoom(sim, 0) != 0) {
            fail = "the waiting bot does not take the host's room";
        }
        if (fail == NULL && nlbAddBot(sim) != CMD_REJECT_NO_BOT_HOST) {
            fail = "a second Add Bot past the host's room was not refused";
        }
        /* The same host found on the server's computer (by its address)
           has the same room. */
        if (fail == NULL) {
            BotHostConn *hc = &udpServer.botHosts[0];
            serverSimRemoveBot(sim, (BYTE)seat);
            hc->slots = 3;
            if (!boloAddrParse("127.0.0.1:27500", 1, &hc->addr)) {
                fail = "setup: no loopback address";
            } else if (transportUdpServerNoLocalBotsRoom(sim, 0) != 3) {
                fail = "setup: the host has no room before the check";
            } else {
                serverBotHostMachineTickForTest();
                if (transportUdpServerNoLocalBotsRoom(sim, 0) != 3) {
                    fail = "a WinBoloBotHost on the server's computer lost "
                           "its room with -bothostsonly";
                }
            }
        }
    }

    transportUdpServerSetNoLocalBots(false);
    botManagerSetNoLocalBrains(false);
    /* Without the option the same lobby does not refuse it for that. */
    if (fail == NULL) {
        memset(&udpServer.botHosts[0], 0, sizeof(udpServer.botHosts[0]));
        r = nlbAddBot(sim);
        if (r == CMD_REJECT_NO_BOT_HOST) {
            fail = "Add Bot without -bothostsonly gave CMD_REJECT_NO_BOT_HOST";
        }
    }

    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.brainManifestGen = 0;
    memset(&udpServer.brainManifest, 0, sizeof(udpServer.brainManifest));
    ut_brain_stub_arm(false);
    serverSimDestroy(sim);
    remove(path);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* ── No brain in this process ─────────────────────────────────────── */

static int nlb_runner_no_brain_body(void) {
    static const char path[] = "test_no_local_bots_brain.lua";
    const BYTE seat = 2;
    ServerSim *sim;
    BotContext *bot;
    const char *fail = NULL;
    FILE *f = fopen(path, "wb");
    UT_ASSERT(f != NULL);
    fputs("-- fixture\n", f);
    fclose(f);

    sim = nlbLobbySim(path);
    UT_ASSERT(sim != NULL);
    ut_brain_stub_arm(true);
    botManagerSetNoLocalBrains(true);

    if (!botManagerNoLocalBrains()) {
        fail = "the switch does not read back";
    } else if (!botManagerAddBot(sim, seat, path, "Waiter", aiYes, gameOpen,
                                 false, 0, NULL)) {
        fail = "the add failed";
    }
    bot = &sim->botMgr.bots[seat];
    if (fail == NULL) {
        if (!botManagerIsBot(sim, seat)) {
            fail = "the bot must have its seat";
        } else if (!botManagerIsWaitingHost(sim, seat) ||
                   !botManagerIsHeld(sim, seat)) {
            fail = "an added bot must wait for a Bot Host";
        } else if (ut_brain_stub_creates(seat) != 0 || bot->brain.L != NULL) {
            fail = "a brain was built here";
        } else if (bot->cs == NULL) {
            fail = "the seat lost its ClientSim";
        } else if (botManagerWarmRunner(sim, 5, path, "Warm", aiYes, NULL)) {
            fail = "a runner was warmed with no brain to warm";
        }
    }

    /* A round start builds no brain either. */
    if (fail == NULL) {
        botManagerOnGameStart(sim);
        if (!botManagerIsBot(sim, seat)) {
            fail = "a round start removed a waiting bot";
        } else if (!botManagerIsWaitingHost(sim, seat) ||
                   ut_brain_stub_creates(seat) != 0) {
            fail = "a round start built a waiting bot's brain";
        }
    }

    /* A Bot Host takes it, then gives it back: it waits again, no brain. */
    if (fail == NULL) {
        if (!botManagerSetRemote(sim, seat) || !botManagerIsRemote(sim, seat) ||
            botManagerIsWaitingHost(sim, seat)) {
            fail = "a Bot Host could not take the waiting bot";
        } else if (botManagerClearRemote(sim, seat)) {
            fail = "a seat back from its host got a brain here";
        } else if (botManagerIsRemote(sim, seat) ||
                   !botManagerIsWaitingHost(sim, seat) ||
                   ut_brain_stub_creates(seat) != 0) {
            fail = "a seat back from its host does not wait for another";
        }
    }
    /* A round start with the seat on a host that cannot take the reload
       (no hooks): it waits, no brain. */
    if (fail == NULL) {
        (void)botManagerSetRemote(sim, seat);
        botManagerOnGameStart(sim);
        if (!botManagerIsWaitingHost(sim, seat) ||
            ut_brain_stub_creates(seat) != 0) {
            fail = "a round start built the brain of a seat off its host";
        }
    }

    if (botManagerIsBot(sim, seat)) botManagerRemoveBot(sim, seat);
    botManagerSetNoLocalBrains(false);
    ut_brain_stub_arm(false);
    serverSimDestroy(sim);
    remove(path);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Each -bothostsonly case turns the option off whatever its end, a failed
 * assertion included, so a failure leaves it on for no later test. */
int run_no_local_bots_room(void) {
    int rc = nlb_room_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_capacity(void) {
    int rc = nlb_capacity_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_wait_option(void) {
    int rc = nlb_wait_option_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_same_computer(void) {
    int rc = nlb_same_computer_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_add_bot_refused(void) {
    int rc = nlb_add_bot_refused_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_runner_no_brain(void) {
    int rc = nlb_runner_no_brain_body();
    nlbOptionOff();
    return rc;
}
