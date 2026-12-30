/*
 * A bot's report on the order a person gave it (test_bot_order_status.c).
 *
 * A brain's order_status table becomes a CMD_BOT_ORDER_STATUS from the bot's
 * own slot, the server turns that into an EVENT_BOT_ORDER_STATUS, and only
 * the player who gave the order is sent it. These cases follow it from the
 * brain's Lua table to that player's ClientSim, and check that nobody else
 * gets it on either delivery path.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "allience.h"
#include "bot_manager.h"
#include "brain.h"
#include "braincore.h"
#include "brain_data.h"
#include "channel_mux.h"
#include "client_command.h"
#include "client_connect_state.h"
#include "client_net.h"
#include "client_sim.h"
#include "client_sim_control.h"
#include "client_sim_internal.h"
#include "control_event.h"
#include "game_sim.h"
#include "input_packet.h"
#include "netpacks.h"
#include "players.h"
#include "server_lifecycle.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"
#include "threads.h"
#include "transport_command_codec.h"
#include "transport_udp.h"
#include "transport_udp_internal.h"
#include "transport_udp_server_internal.h"
#include "test_harness.h"
#include "loopback_harness.h"

/* The seats of bo_make_sim. All but the enemy are on one side. */
#define BO_OWNER  0   /* the person who gave the order */
#define BO_BOT    1
#define BO_MATE   2   /* another person on the same side */
#define BO_ENEMY  3
#define BO_BOT2   4
#define BO_EMPTY  9

static ServerSim *bo_make_sim(void) {
    ServerSim *sim = ut_make_running_sim("Owner");
    players *plrs;
    BYTE a, b;
    if (sim == NULL) return NULL;
    serverSimAddPlayer(sim, BO_BOT, "Bot1", false);
    serverSimAddPlayer(sim, BO_MATE, "Mate", false);
    serverSimAddPlayer(sim, BO_ENEMY, "Enemy", false);
    serverSimAddPlayer(sim, BO_BOT2, "Bot2", false);
    sim->botMgr.bots[BO_BOT].active = true;
    sim->botMgr.bots[BO_BOT2].active = true;
    plrs = &serverSimGetGameSim(sim)->plyrs;
    for (a = 0; a <= BO_BOT2; a++) {
        for (b = 0; b <= BO_BOT2; b++) {
            if (a == b) continue;
            if (a == BO_ENEMY || b == BO_ENEMY) {
                allienceRemove(&(*plrs)->item[a].allie, b);
            } else {
                allienceAdd(&(*plrs)->item[a].allie, b);
            }
        }
    }
    sim->eventCount = 0;
    return sim;
}

static void bo_free_sim(ServerSim *sim) {
    sim->botMgr.bots[BO_BOT].active = false;
    sim->botMgr.bots[BO_BOT2].active = false;
    serverSimDestroy(sim);
}

static ClientCommand bo_cmd(uint8_t to, uint8_t state, uint8_t reason,
                            uint8_t kind) {
    ClientCommand cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_BOT_ORDER_STATUS;
    cmd.u.botOrderStatus.to     = to;
    cmd.u.botOrderStatus.state  = state;
    cmd.u.botOrderStatus.reason = reason;
    cmd.u.botOrderStatus.kind   = kind;
    cmd.u.botOrderStatus.id     = 7;
    cmd.u.botOrderStatus.mx     = 80;
    cmd.u.botOrderStatus.my     = 90;
    cmd.u.botOrderStatus.eta    = 14;
    return cmd;
}

static CmdResult bo_apply(ServerSim *sim, int from, const ClientCommand *cmd) {
    CmdResult r;
    threadsWaitForMutex();
    r = serverSimApplyCommand(sim, from, cmd);
    threadsReleaseMutex();
    return r;
}

static CmdResult bo_send(ServerSim *sim, int from, uint8_t to, uint8_t state,
                         uint8_t reason, uint8_t kind) {
    ClientCommand cmd = bo_cmd(to, state, reason, kind);
    return bo_apply(sim, from, &cmd);
}

/* An ordinary "on the way" from the bot to the person. */
static CmdResult bo_send_plain(ServerSim *sim) {
    return bo_send(sim, BO_BOT, BO_OWNER, BOT_ORDER_STATE_ON_WAY,
                   BOT_ORDER_REASON_NONE, BOT_ORDER_KIND_ATTACK_PILL);
}

static int bo_count(const GameEvent *ev, int n) {
    int i, count = 0;
    for (i = 0; i < n; i++) {
        if (ev[i].type == EVENT_BOT_ORDER_STATUS) count++;
    }
    return count;
}

static int bo_buffered(ServerSim *sim) {
    return bo_count(serverSimGetEvents(sim), (int)serverSimGetEventCount(sim));
}

/* The order statuses in one snapshot build for `slot`. */
static int bo_build(ServerSim *sim, BYTE slot, bool noCull, GameEvent *evOut) {
    SnapshotHeader hdr;
    TankSnapshot tk[MAX_TANKS];
    ShellSnapshot sh[MAX_SNAPSHOT_SHELLS];
    TkExplosionSnapshot te[MAX_SNAPSHOT_TK_EXPLOSIONS];
    BaseSnapshot bo[MAX_SNAPSHOT_BASES];
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    memset(&hdr, 0, sizeof(hdr));
    serverSimBuildSnapshot(sim, slot, &hdr, tk, MAX_TANKS, sh,
                           MAX_SNAPSHOT_SHELLS, te, MAX_SNAPSHOT_TK_EXPLOSIONS,
                           bo, MAX_SNAPSHOT_BASES, po, MAX_SNAPSHOT_PILLS,
                           evOut, MAX_SNAPSHOT_EVENTS, noCull);
    return bo_count(evOut, (int)hdr.reliableEventCount);
}

/* ── The command on the wire ──────────────────────────────────────────── */

int run_bot_order_codec(void) {
    ClientCommand in = bo_cmd(3, BOT_ORDER_STATE_PAUSED, BOT_ORDER_REASON_REFUEL,
                              BOT_ORDER_KIND_KILL_BUILDER);
    ClientCommand out;
    uint8_t buf[COMMAND_MAX_WIRE_BYTES + 1];
    uint8_t evBuf[GAME_EVENT_MAX_WIRE_SIZE];
    GameEvent ev, evOut;
    size_t len = 0, cut;
    int i, n;

    in.cmdSeq = 77;
    in.u.botOrderStatus.id  = BOT_ORDER_NO_ID;
    in.u.botOrderStatus.eta = 254;
    memset(buf, 0, sizeof(buf));
    UT_ASSERT(commandCodecEncode(&in, buf, COMMAND_MAX_WIRE_BYTES, &len));
    UT_ASSERT_MSG(buf[2] == PACKET_BOT_ORDER_STATUS, "packet type %u", buf[2]);
    memset(&out, 0, sizeof(out));
    UT_ASSERT(commandCodecDecode(buf, len, &out));
    UT_ASSERT(out.type == CMD_BOT_ORDER_STATUS);
    UT_ASSERT(out.cmdSeq == 77);
    UT_ASSERT_MSG(memcmp(&out.u.botOrderStatus, &in.u.botOrderStatus,
                         sizeof(in.u.botOrderStatus)) == 0,
                  "a field changed on the round trip");

    for (cut = 0; cut < len; cut++) {
        UT_ASSERT_MSG(!commandCodecDecode(buf, cut, &out),
                      "a body cut to %u bytes was decoded", (unsigned)cut);
    }
    UT_ASSERT_MSG(!commandCodecDecode(buf, len + 1, &out),
                  "a body one byte long was decoded");
    UT_ASSERT_MSG(!commandCodecEncode(&in, evBuf, sizeof(evBuf), &cut),
                  "a buffer too small was written");

    /* And the event, whose eight bytes are the most an event holds. */
    UT_ASSERT(gameEventDataSize(EVENT_BOT_ORDER_STATUS) == GAME_EVENT_MAX_DATA);
    UT_ASSERT(gameEventIsReliable(EVENT_BOT_ORDER_STATUS));
    UT_ASSERT(!gameEventIsLocal(EVENT_BOT_ORDER_STATUS));
    memset(&ev, 0, sizeof(ev));
    ev.type = EVENT_BOT_ORDER_STATUS;
    for (i = 0; i < GAME_EVENT_MAX_DATA; i++) ev.data[i] = (uint8_t)(200 + i);
    n = packGameEvent(evBuf, &ev);
    UT_ASSERT_MSG(n == GAME_EVENT_MAX_WIRE_SIZE, "packed to %d bytes", n);
    memset(&evOut, 0, sizeof(evOut));
    UT_ASSERT(unpackGameEvent(evBuf, (size_t)n, &evOut) == n);
    UT_ASSERT(memcmp(&ev, &evOut, sizeof(ev)) == 0);
    return 0;
}

/* ── What the server accepts ──────────────────────────────────────────── */

int run_bot_order_dispatch_refusals(void) {
    ServerSim *sim = bo_make_sim();
    const uint8_t W = BOT_ORDER_STATE_ON_WAY;
    const GameEvent *ev;
    ServerState running;
    UT_ASSERT(sim != NULL);

#define BO_REFUSED(from, to, state, reason, kind, why)                       \
    UT_ASSERT_MSG(bo_send(sim, (from), (to), (state), (reason), (kind))       \
                      == CMD_REJECT_INVALID, "accepted: %s", (why))
    BO_REFUSED(BO_MATE, BO_OWNER, W, 0, 1, "a person as the sender");
    BO_REFUSED(BO_EMPTY, BO_OWNER, W, 0, 1, "an empty seat as the sender");
    BO_REFUSED(BO_BOT, BO_BOT2, W, 0, 1, "a bot as the recipient");
    BO_REFUSED(BO_BOT, BO_BOT, W, 0, 1, "the sender as the recipient");
    BO_REFUSED(BO_BOT, BO_ENEMY, W, 0, 1, "an enemy as the recipient");
    BO_REFUSED(BO_BOT, BO_EMPTY, W, 0, 1, "an empty seat as the recipient");
    BO_REFUSED(BO_BOT, MAX_TANKS, W, 0, 1, "a seat past the last");
    BO_REFUSED(BO_BOT, 0xFF, W, 0, 1, "seat 255");
    BO_REFUSED(BO_BOT, BO_OWNER, 0, 0, 1, "state 0");
    BO_REFUSED(BO_BOT, BO_OWNER, BOT_ORDER_STATE_COUNT, 0, 1, "a bad state");
    BO_REFUSED(BO_BOT, BO_OWNER, W, BOT_ORDER_REASON_COUNT, 1, "a bad reason");
    BO_REFUSED(BO_BOT, BO_OWNER, W, 0, BOT_ORDER_KIND_COUNT, "a bad kind");
#undef BO_REFUSED

    running = sim->state;
    sim->state = serverStateLobby;
    UT_ASSERT_MSG(bo_send_plain(sim) == CMD_REJECT_BAD_STATE,
                  "accepted with no game running");
    sim->state = running;

    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT_MSG(bo_buffered(sim) == 0, "a refused status was buffered");
    UT_ASSERT_MSG(sim->botOrderSpent[BO_BOT] == 0,
                  "a refused status used the bot's allowance");

    /* The good one, from a seat in this process and from one on a Bot Host. */
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    sim->botMgr.bots[BO_BOT2].remote = true;
    UT_ASSERT(bo_send(sim, BO_BOT2, BO_OWNER, W, 0, 1) == CMD_OK);
    sim->botMgr.bots[BO_BOT2].remote = false;
    UT_ASSERT_MSG(bo_buffered(sim) == 0,
                  "a status was buffered before the tick's flush");
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(bo_buffered(sim) == 2);
    ev = &serverSimGetEvents(sim)[0];
    UT_ASSERT(ev->data[0] == BO_BOT && ev->data[1] == BO_OWNER);
    UT_ASSERT(ev->data[2] == (BOT_ORDER_STATE_ON_WAY << 4 | 0));
    UT_ASSERT(ev->data[3] == BOT_ORDER_KIND_ATTACK_PILL && ev->data[4] == 7);
    UT_ASSERT(ev->data[5] == 80 && ev->data[6] == 90 && ev->data[7] == 14);

    bo_free_sim(sim);
    return 0;
}

/* The end of one order and the start of the next come one think apart, and
 * both arrive, the end first. The tick itself does the flush here. */
int run_bot_order_ended_then_new(void) {
    ServerSim *sim = bo_make_sim();
    GameEvent ev[MAX_SNAPSHOT_EVENTS];
    int i, seen = 0;
    uint8_t states[2] = { 0, 0 };
    UT_ASSERT(sim != NULL);
    memset(ev, 0, sizeof(ev));

    /* Accepted between the same two ticks. */
    UT_ASSERT(bo_send(sim, BO_BOT, BO_OWNER, BOT_ORDER_STATE_ENDED,
                      BOT_ORDER_REASON_SWITCHED, BOT_ORDER_KIND_GOTO) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    /* No in-process bot has a ClientSim here, so only the sim ticks. */
    serverSimTick(sim);
    UT_ASSERT(bo_build(sim, BO_OWNER, false, ev) == 2);
    for (i = 0; i < MAX_SNAPSHOT_EVENTS && seen < 2; i++) {
        if (ev[i].type == EVENT_BOT_ORDER_STATUS) states[seen++] = ev[i].data[2];
    }
    UT_ASSERT_MSG(states[0] == (BOT_ORDER_STATE_ENDED << 4 |
                                BOT_ORDER_REASON_SWITCHED),
                  "the first to arrive is 0x%02x, not the end", states[0]);
    UT_ASSERT(states[1] == BOT_ORDER_STATE_ON_WAY << 4);

    /* And with a tick between them, each on its own tick, once. */
    UT_ASSERT(bo_send(sim, BO_BOT, BO_OWNER, BOT_ORDER_STATE_ENDED,
                      BOT_ORDER_REASON_DONE, BOT_ORDER_KIND_GOTO) == CMD_OK);
    serverSimTick(sim);
    UT_ASSERT(bo_buffered(sim) == 1);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    serverSimTick(sim);
    UT_ASSERT(bo_buffered(sim) == 1);
    serverSimTick(sim);
    UT_ASSERT_MSG(bo_buffered(sim) == 0, "a status was sent twice");

    bo_free_sim(sim);
    return 0;
}

int run_bot_order_rate_limit(void) {
    ServerSim *sim = bo_make_sim();
    int i;
    UT_ASSERT(sim != NULL);
    sim->tick = 1000;

    for (i = 0; i < BOT_ORDER_BURST; i++) {
        UT_ASSERT_MSG(bo_send_plain(sim) == CMD_OK, "%d of the burst", i + 1);
        serverSimFlushPendingBotOrders(sim);
    }
    UT_ASSERT(bo_send_plain(sim) == CMD_REJECT_COOLDOWN);
    /* Each bot has its own allowance. */
    UT_ASSERT(bo_send(sim, BO_BOT2, BO_OWNER, 1, 0, 1) == CMD_OK);

    sim->tick += BOT_ORDER_REFILL_TICKS - 1;
    UT_ASSERT_MSG(bo_send_plain(sim) == CMD_REJECT_COOLDOWN,
                  "one came back a tick early");
    sim->tick += 1;
    UT_ASSERT_MSG(bo_send_plain(sim) == CMD_OK, "none came back");
    UT_ASSERT(bo_send_plain(sim) == CMD_REJECT_COOLDOWN);
    serverSimFlushPendingBotOrders(sim);

    /* Two and a half refills give two, and the half is kept. */
    sim->tick += BOT_ORDER_REFILL_TICKS * 5 / 2;
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_REJECT_COOLDOWN);
    serverSimFlushPendingBotOrders(sim);
    sim->tick += BOT_ORDER_REFILL_TICKS / 2;
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    serverSimFlushPendingBotOrders(sim);

    /* A long quiet time gives no more than the burst. */
    sim->tick += BOT_ORDER_REFILL_TICKS * 100;
    for (i = 0; i < BOT_ORDER_BURST; i++) {
        UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    }
    UT_ASSERT(bo_send_plain(sim) == CMD_REJECT_COOLDOWN);

    bo_free_sim(sim);
    return 0;
}

int run_bot_order_full_buffer_waits(void) {
    ServerSim *sim = bo_make_sim();
    UT_ASSERT(sim != NULL);

    UT_ASSERT(bo_send(sim, BO_BOT, BO_OWNER, BOT_ORDER_STATE_ENDED,
                      BOT_ORDER_REASON_DONE, 1) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    memset(sim->events, 0, sizeof(sim->events));

    sim->eventCount = MAX_SNAPSHOT_EVENTS;
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->botOrderQueued[BO_BOT] == 2);

    /* Room for one: the oldest goes. */
    sim->eventCount = MAX_SNAPSHOT_EVENTS - 1;
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->botOrderQueued[BO_BOT] == 1);
    UT_ASSERT(sim->events[MAX_SNAPSHOT_EVENTS - 1].data[2] >> 4 ==
              BOT_ORDER_STATE_ENDED);

    sim->eventCount = 0;
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->botOrderQueued[BO_BOT] == 0 && sim->eventCount == 1);
    UT_ASSERT(sim->events[0].data[2] >> 4 == BOT_ORDER_STATE_ON_WAY);

    /* A leaver's statuses go, those it sent and those waiting for it. */
    UT_ASSERT(bo_send(sim, BO_BOT, BO_MATE, 1, 0, 1) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    serverSimForgetBotOrders(sim, BO_MATE);
    UT_ASSERT(sim->botOrderQueued[BO_BOT] == 1);
    UT_ASSERT(sim->botOrderQueue[BO_BOT][0].data[1] == BO_OWNER);
    serverSimForgetBotOrders(sim, BO_BOT);
    UT_ASSERT(sim->botOrderQueued[BO_BOT] == 0);

    bo_free_sim(sim);
    return 0;
}

/* ── Who gets it ──────────────────────────────────────────────────────── */

int run_bot_order_snapshot_recipient_only(void) {
    ServerSim *sim = bo_make_sim();
    GameEvent ev[MAX_SNAPSHOT_EVENTS];
    int slot;
    UT_ASSERT(sim != NULL);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(bo_buffered(sim) == 1);

    for (slot = 0; slot <= BO_BOT2; slot++) {
        int n = bo_build(sim, (BYTE)slot, false, ev);
        UT_ASSERT_MSG(n == (slot == BO_OWNER ? 1 : 0),
                      "slot %d was given %d", slot, n);
    }
    /* The recording is made for a slot, the recipient's included. */
    for (slot = 0; slot <= BO_BOT2; slot++) {
        UT_ASSERT_MSG(bo_build(sim, (BYTE)slot, true, ev) == 0,
                      "the recording build for slot %d kept it", slot);
    }
    bo_free_sim(sim);
    return 0;
}

int run_bot_order_ping_mute_does_not_block(void) {
    ServerSim *sim = bo_make_sim();
    GameEvent ev[MAX_SNAPSHOT_EVENTS];
    UT_ASSERT(sim != NULL);
    serverSimSetPingMute(sim, BO_OWNER, BO_BOT, true);
    UT_ASSERT(!serverSimPingReachesClient(sim, BO_OWNER, BO_BOT));
    serverSimSetSmartPingsOff(sim, true);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(bo_build(sim, BO_OWNER, false, ev) == 1);
    bo_free_sim(sim);
    return 0;
}

/* ── The bot's queue ──────────────────────────────────────────────────── */

int run_bot_order_queue(void) {
    ServerSim *sim = bo_make_sim();
    ClientCommand cmd = bo_cmd(BO_OWNER, 1, 0, 1);
    const CmdBotOrderStatus *st = &cmd.u.botOrderStatus;
    BotJobCtx *j;
    int i;
    UT_ASSERT(sim != NULL);
    j = &sim->botMgr.jobs[BO_BOT];

    botManagerQueueOrderStatus(NULL, BO_BOT, st);
    botManagerQueueOrderStatus(sim, BO_BOT, NULL);
    botManagerQueueOrderStatus(sim, MAX_TANKS, st);
    botManagerQueueOrderStatus(sim, BO_MATE, st);
    UT_ASSERT(j->pendingCmdCount == 0);
    UT_ASSERT_MSG(sim->botMgr.jobs[BO_MATE].pendingCmdCount == 0,
                  "a person's seat was given a bot command");

    /* One a think, and it neither uses the ping's gap nor is held by it. */
    botManagerQueueOrderStatus(sim, BO_BOT, st);
    botManagerQueueOrderStatus(sim, BO_BOT, st);
    UT_ASSERT(j->pendingCmdCount == 1 && j->pendingOrderStatusCount == 1);
    UT_ASSERT(j->pendingCmds[0].type == CMD_BOT_ORDER_STATUS);
    UT_ASSERT(memcmp(&j->pendingCmds[0].u.botOrderStatus, st, sizeof(*st)) == 0);
    UT_ASSERT(sim->botMgr.bots[BO_BOT].lastPingTick == 0);

    /* Chat and pings still have every one of their own places. */
    for (i = 0; i < BOT_PENDING_CMD_MAX + 2; i++) {
        sim->botMgr.bots[BO_BOT].lastPingTick = 0;
        botManagerQueuePing(sim, BO_BOT, PING_KIND_ATTACK, 20000, 20000);
    }
    UT_ASSERT_MSG(j->pendingCmdCount == BOT_PENDING_CMD_MAX + 1,
                  "%d queued", j->pendingCmdCount);

    /* And the other way round: a full queue still takes a status. */
    j->pendingCmdCount = BOT_PENDING_CMD_MAX;
    j->pendingOrderStatusCount = 0;
    botManagerQueueOrderStatus(sim, BO_BOT, st);
    UT_ASSERT(j->pendingCmdCount == BOT_PENDING_CMD_MAX + 1);
    UT_ASSERT(j->pendingCmds[BOT_PENDING_CMD_MAX].type == CMD_BOT_ORDER_STATUS);

    j->pendingCmdCount = 0;
    j->pendingOrderStatusCount = 0;
    bo_free_sim(sim);
    return 0;
}

/* ── A new round ──────────────────────────────────────────────────────── */

int run_bot_order_new_round_clears(void) {
    ServerSim *sim = bo_make_sim();
    int i;
    UT_ASSERT(sim != NULL);
    sim->tick = 5000;
    for (i = 0; i < BOT_ORDER_BURST; i++) UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_REJECT_COOLDOWN);
    sim->botMgr.bots[BO_BOT].active = false;
    sim->botMgr.bots[BO_BOT2].active = false;

    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->botOrderQueued[BO_BOT] == 0,
                  "the last round's statuses wait for the new one");
    UT_ASSERT_MSG(sim->botOrderSpent[BO_BOT] == 0 &&
                      sim->botOrderRefillTick[BO_BOT] == 0,
                  "the last round's rate limit came into the new one");
    serverSimDestroy(sim);
    return 0;
}

/* ── What the player's client keeps ───────────────────────────────────── */

static void bo_deliver(ClientSim *cs, uint8_t bot, uint8_t to, uint8_t state,
                       uint8_t reason, uint8_t kind, uint8_t eta) {
    GameEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = EVENT_BOT_ORDER_STATUS;
    ev.data[0] = bot;
    ev.data[1] = to;
    ev.data[2] = (uint8_t)(state << 4 | reason);
    ev.data[3] = kind;
    ev.data[4] = 7;
    ev.data[5] = 80;
    ev.data[6] = 90;
    ev.data[7] = eta;
    clientSimApplyGameEvents(cs, &ev, 1, BO_OWNER);
}

#define BO_SEC GAME_NUMTOTALTICKS_SEC

int run_bot_order_client_view(void) {
    ClientSim *cs = clientSimAlloc();
    BotOrderStatusView v;
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    clientSimSetPlayerNum(cs, BO_OWNER);
    cs->lastServerTick = 1000;

    UT_ASSERT(!clientSimGetBotOrderStatus(cs, 1, &v));
    /* Not for this player, and values that name nothing. */
    bo_deliver(cs, 1, 2, 1, 0, 1, 14);
    bo_deliver(cs, MAX_TANKS, 0, 1, 0, 1, 14);
    bo_deliver(cs, 1, 0, 0, 0, 1, 14);
    bo_deliver(cs, 1, 0, BOT_ORDER_STATE_COUNT, 0, 1, 14);
    bo_deliver(cs, 1, 0, 1, BOT_ORDER_REASON_COUNT, 1, 14);
    bo_deliver(cs, 1, 0, 1, 0, BOT_ORDER_KIND_COUNT, 14);
    UT_ASSERT_MSG(!clientSimGetBotOrderStatus(cs, 1, &v), "a bad one was kept");

    bo_deliver(cs, 1, 0, BOT_ORDER_STATE_PAUSED, BOT_ORDER_REASON_REFUEL,
               BOT_ORDER_KIND_ATTACK_PILL, 14);
    UT_ASSERT_MSG(clientSimGetBrainEventCount(cs) == 0,
                  "it went into the brain's events");
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v));
    UT_ASSERT(v.state == BOT_ORDER_STATE_PAUSED &&
              v.reason == BOT_ORDER_REASON_REFUEL &&
              v.kind == BOT_ORDER_KIND_ATTACK_PILL);
    UT_ASSERT(v.id == 7 && v.mx == 80 && v.my == 90 && v.secondsLeft == 14);
    UT_ASSERT(!clientSimGetBotOrderStatus(cs, 2, &v));
    UT_ASSERT(!clientSimGetBotOrderStatus(cs, MAX_TANKS, &v));
    UT_ASSERT(!clientSimGetBotOrderStatus(cs, 1, NULL));

    /* The countdown, on game time alone, down to 0 and no lower. */
    cs->lastServerTick = 1000 + BO_SEC - 1;
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v) && v.secondsLeft == 14);
    cs->lastServerTick = 1000 + 5 * BO_SEC;
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v) && v.secondsLeft == 9);
    cs->lastServerTick = 1000 + 20 * BO_SEC;
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v) && v.secondsLeft == 0);
    cs->lastServerTick = 1000 + 25 * BO_SEC - 1;
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v));
    cs->lastServerTick = 1000 + 25 * BO_SEC;
    UT_ASSERT_MSG(!clientSimGetBotOrderStatus(cs, 1, &v),
                  "still there 25 seconds after the last word");

    /* A repeat brings it back, here with no time given. */
    bo_deliver(cs, 1, 0, BOT_ORDER_STATE_WORKING, 0, 1, BOT_ORDER_NO_ETA);
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v) && v.secondsLeft == -1);

    /* An ended one stays 5 seconds. */
    bo_deliver(cs, 1, 0, BOT_ORDER_STATE_ENDED, BOT_ORDER_REASON_DONE, 1,
               BOT_ORDER_NO_ETA);
    cs->lastServerTick += 5 * BO_SEC - 1;
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 1, &v) &&
              v.state == BOT_ORDER_STATE_ENDED);
    cs->lastServerTick += 1;
    UT_ASSERT(!clientSimGetBotOrderStatus(cs, 1, &v));

    clientSimDestroy(cs);
    return 0;
}

int run_bot_order_client_forgets(void) {
    ClientSim *cs = clientSimAlloc();
    BotOrderStatusView v;
    GameEvent ev;
    ControlEvent evt;
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    clientSimSetPlayerNum(cs, BO_OWNER);

    /* A bot leaving, by the game event and by the control event. */
    bo_deliver(cs, 1, 0, 1, 0, 1, 14);
    bo_deliver(cs, 2, 0, 1, 0, 1, 14);
    bo_deliver(cs, 3, 0, 1, 0, 1, 14);
    memset(&ev, 0, sizeof(ev));
    ev.type = EVENT_PLAYER_LEAVE;
    ev.data[0] = 1;
    clientSimApplyGameEvents(cs, &ev, 1, BO_OWNER);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PLAYER_LEAVE;
    evt.u.playerLeave.playerNum = 2;
    evt.u.playerLeave.quiet = 1;
    clientSimApplyControl(cs, &evt);
    UT_ASSERT(!clientSimGetBotOrderStatus(cs, 1, &v));
    UT_ASSERT(!clientSimGetBotOrderStatus(cs, 2, &v));
    UT_ASSERT_MSG(clientSimGetBotOrderStatus(cs, 3, &v),
                  "another bot leaving cleared this one");

    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_GAME_PHASE_RUNNING;
    clientSimApplyControl(cs, &evt);
    UT_ASSERT_MSG(!clientSimGetBotOrderStatus(cs, 3, &v),
                  "it came into the new round");

    bo_deliver(cs, 3, 0, 1, 0, 1, 14);
    UT_ASSERT(clientSimGetBotOrderStatus(cs, 3, &v));
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_GAME_PHASE_LOBBY;
    clientSimApplyControl(cs, &evt);
    UT_ASSERT_MSG(!clientSimGetBotOrderStatus(cs, 3, &v),
                  "it came into the lobby");

    clientSimDestroy(cs);
    return 0;
}

/* ── The route ────────────────────────────────────────────────────────── */

static ClientCommand bo_route_cmd(uint8_t to, int corners) {
    ClientCommand cmd = bo_cmd(to, BOT_ORDER_STATE_ON_WAY, 0,
                               BOT_ORDER_KIND_GOTO);
    int i;
    cmd.u.botOrderStatus.routeCount = (uint8_t)corners;
    for (i = 0; i < 2 * corners; i++) {
        cmd.u.botOrderStatus.route[i] = (uint8_t)(100 + i);
    }
    return cmd;
}

/* From the command to the player's client, for routes that fill their last
 * part and routes that do not, and to nobody else. */
int run_bot_order_route(void) {
    static const int kCorners[] = { 2, 3, 4, BOT_ORDER_ROUTE_MAX - 1,
                                    BOT_ORDER_ROUTE_MAX };
    ServerSim *sim = bo_make_sim();
    ClientSim *cs = clientSimAlloc();
    BotOrderStatusView v;
    GameEvent ev[MAX_SNAPSHOT_EVENTS];
    ClientCommand cmd, out;
    uint8_t buf[COMMAND_MAX_WIRE_BYTES + 1];
    size_t len = 0, cut;
    int i, slot, n;
    UT_ASSERT(sim != NULL && cs != NULL);
    clientSimCreate(cs);
    clientSimSetPlayerNum(cs, BO_OWNER);

    /* On the wire. */
    cmd = bo_route_cmd(BO_OWNER, BOT_ORDER_ROUTE_MAX);
    memset(buf, 0, sizeof(buf));
    UT_ASSERT(commandCodecEncode(&cmd, buf, COMMAND_MAX_WIRE_BYTES, &len));
    memset(&out, 0xAA, sizeof(out));
    UT_ASSERT(commandCodecDecode(buf, len, &out));
    UT_ASSERT(memcmp(&out.u.botOrderStatus, &cmd.u.botOrderStatus,
                     sizeof(cmd.u.botOrderStatus)) == 0);
    for (cut = 0; cut < len; cut++) {
        UT_ASSERT_MSG(!commandCodecDecode(buf, cut, &out),
                      "a body cut to %u bytes was decoded", (unsigned)cut);
    }
    UT_ASSERT(!commandCodecDecode(buf, len + 1, &out));
    cmd.u.botOrderStatus.routeCount = BOT_ORDER_ROUTE_MAX + 1;
    UT_ASSERT(!commandCodecEncode(&cmd, buf, COMMAND_MAX_WIRE_BYTES, &cut));
    UT_ASSERT(bo_apply(sim, BO_BOT, &cmd) == CMD_REJECT_INVALID);

    for (i = 0; i < (int)(sizeof(kCorners) / sizeof(kCorners[0])); i++) {
        sim->eventCount = 0;
        sim->tick += 1000;
        cmd = bo_route_cmd(BO_OWNER, kCorners[i]);
        UT_ASSERT(bo_apply(sim, BO_BOT, &cmd) == CMD_OK);
        serverSimFlushPendingBotOrders(sim);
        for (slot = 0; slot <= BO_BOT2; slot++) {
            int k, got = 0;
            memset(ev, 0, sizeof(ev));
            (void)bo_build(sim, (BYTE)slot, false, ev);
            for (k = 0; k < MAX_SNAPSHOT_EVENTS; k++) {
                got += ev[k].type == EVENT_BOT_ORDER_ROUTE;
            }
            UT_ASSERT_MSG((got > 0) == (slot == BO_OWNER),
                          "slot %d was given %d parts", slot, got);
            memset(ev, 0, sizeof(ev));
            (void)bo_build(sim, (BYTE)slot, true, ev);
            for (k = 0; k < MAX_SNAPSHOT_EVENTS; k++) {
                UT_ASSERT_MSG(ev[k].type != EVENT_BOT_ORDER_ROUTE,
                              "the recording for slot %d kept a part", slot);
            }
        }
        clientSimApplyGameEvents(cs, serverSimGetEvents(sim),
                                 (int)serverSimGetEventCount(sim), BO_OWNER);
        UT_ASSERT(clientSimGetBotOrderStatus(cs, BO_BOT, &v));
        UT_ASSERT_MSG(v.routeCount == kCorners[i], "%d corners, not %d",
                      v.routeCount, kCorners[i]);
        UT_ASSERT(memcmp(v.route, cmd.u.botOrderStatus.route,
                         2 * (size_t)kCorners[i]) == 0);
        UT_ASSERT_MSG(v.kind == BOT_ORDER_KIND_GOTO, "kind %d", v.kind);
    }

    /* The old one stays until every part of the new one is here, and a part
     * that was missed leaves it alone. */
    sim->eventCount = 0;
    sim->tick += 1000;
    cmd = bo_route_cmd(BO_OWNER, 9);
    UT_ASSERT(bo_apply(sim, BO_BOT, &cmd) == CMD_OK);
    serverSimFlushPendingBotOrders(sim);
    n = (int)serverSimGetEventCount(sim);
    UT_ASSERT_MSG(n == 4, "%d events for a status and nine corners", n);
    memcpy(ev, serverSimGetEvents(sim), (size_t)n * sizeof(ev[0]));
    clientSimApplyGameEvents(cs, ev, 2, BO_OWNER);
    clientSimApplyGameEvents(cs, &ev[3], 1, BO_OWNER);
    UT_ASSERT(clientSimGetBotOrderStatus(cs, BO_BOT, &v));
    UT_ASSERT_MSG(v.routeCount == BOT_ORDER_ROUTE_MAX, "%d corners", v.routeCount);
    clientSimApplyGameEvents(cs, &ev[2], 2, BO_OWNER);
    UT_ASSERT(clientSimGetBotOrderStatus(cs, BO_BOT, &v) && v.routeCount == 9);

    /* No room for all of it: it waits whole, after its status. */
    sim->tick += 1000;
    UT_ASSERT(bo_apply(sim, BO_BOT, &cmd) == CMD_OK);
    sim->eventCount = MAX_SNAPSHOT_EVENTS - 3;
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->eventCount == MAX_SNAPSHOT_EVENTS - 2);
    sim->eventCount = 0;
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->eventCount == 3);
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT_MSG(sim->eventCount == 3, "a route was sent twice");

    /* A status without one takes the line away, a waiting route as well. */
    sim->eventCount = 0;
    UT_ASSERT(bo_apply(sim, BO_BOT, &cmd) == CMD_OK);
    UT_ASSERT(bo_send_plain(sim) == CMD_OK);
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->eventCount == 2);
    clientSimApplyGameEvents(cs, serverSimGetEvents(sim), 2, BO_OWNER);
    UT_ASSERT(clientSimGetBotOrderStatus(cs, BO_BOT, &v) && v.routeCount == 0);

    /* The person leaves with one waiting. */
    sim->eventCount = 0;
    sim->tick += 1000;
    UT_ASSERT(bo_apply(sim, BO_BOT, &cmd) == CMD_OK);
    serverSimForgetBotOrders(sim, BO_OWNER);
    serverSimFlushPendingBotOrders(sim);
    UT_ASSERT(sim->eventCount == 0);

    clientSimDestroy(cs);
    bo_free_sim(sim);
    return 0;
}

/* ── The brain's table ────────────────────────────────────────────────── */

/* Reads the output of a think that returned `fields` as its order_status. */
static bool bo_extract(lua_State *L, const char *fields, BrainInfo *info) {
    char src[512];
    snprintf(src, sizeof(src), "return { order_status = %s }", fields);
    memset(info, 0, sizeof(*info));
    if (luaL_loadstring(L, src) != 0 || lua_pcall(L, 0, 1, 0) != 0) {
        fprintf(stderr, "bad test chunk: %s\n", lua_tostring(L, -1));
        lua_settop(L, 0);
        return false;
    }
    brainCoreExtractOutput(L, info);
    if (lua_gettop(L) != 1) {
        fprintf(stderr, "stack left at %d\n", lua_gettop(L));
        lua_settop(L, 0);
        return false;
    }
    lua_settop(L, 0);
    return true;
}

int run_bot_order_lua_table(void) {
    static const char *const kBad[] = {
        "{ state=1, reason=0, kind=2 }",
        "{ to=3, reason=0, kind=2 }",
        "{ to=3, state=1, kind=2 }",
        "{ to=3, state=1, reason=0 }",
        "{ to=16, state=1, reason=0, kind=2 }",
        "{ to=-1, state=1, reason=0, kind=2 }",
        "{ to=3, state=0, reason=0, kind=2 }",
        "{ to=3, state=6, reason=0, kind=2 }",
        "{ to=3, state=1, reason=12, kind=2 }",
        "{ to=3, state=1, reason=0, kind=10 }",
        "{ to=3, state=1, reason=0, kind=2, id=256 }",
        "{ to=3, state=1, reason=0, kind=2, mx=-1 }",
        "{ to=3, state=1, reason=0, kind=2, my=256 }",
        "{ to=3, state=1, reason=0, kind=2, eta=300 }",
        "{ to=3, state=1, reason=0, kind=2, eta=1.5 }",
        "{ to=3, state=257, reason=0, kind=2 }",
        "{ to='x', state=1, reason=0, kind=2 }",
        "{ to=3, state=1, reason=0, kind=2, id='x' }",
        "{ to=3, state=1, reason=0, kind=2, route=5 }",
        "{ to=3, state=1, reason=0, kind=2, route={1,2,3} }",
        "{ to=3, state=1, reason=0, kind=2, route={1,256} }",
        "{ to=3, state=1, reason=0, kind=2, route={1,'x'} }",
        "{ to=3, state=1, reason=0, kind=2, route={('1'):rep(50):byte(1,-1)} }",
        "7", "nil"
    };
    static BrainInfo info;
    lua_State *L = luaL_newstate();
    size_t i;
    UT_ASSERT(L != NULL);
    luaL_openlibs(L);

    UT_ASSERT(bo_extract(L, "{ to=3, state=1, reason=0, kind=1, "
                            "route={5,6,250,0} }", &info));
    UT_ASSERT(info.order_status_pending == 1 &&
              info.order_status_route_count == 2 &&
              memcmp(info.order_status_route, "\x05\x06\xFA\x00", 4) == 0);

    UT_ASSERT(bo_extract(L, "{ to=3, state=4, reason=1, kind=2, id=11, "
                            "mx=80, my=90, eta=14 }", &info));
    UT_ASSERT(info.order_status_pending == 1);
    UT_ASSERT(info.order_status_to == 3 && info.order_status_state == 4 &&
              info.order_status_reason == 1 && info.order_status_kind == 2);
    UT_ASSERT(info.order_status_id == 11 && info.order_status_mx == 80 &&
              info.order_status_my == 90 && info.order_status_eta == 14);

    UT_ASSERT(bo_extract(L, "{ to=0, state=1, reason=0, kind=0 }", &info));
    UT_ASSERT(info.order_status_pending == 1);
    UT_ASSERT_MSG(info.order_status_id == 255 && info.order_status_eta == 255 &&
                      info.order_status_mx == 0 && info.order_status_my == 0,
                  "the fields left out have the wrong values");

    for (i = 0; i < sizeof(kBad) / sizeof(kBad[0]); i++) {
        UT_ASSERT(bo_extract(L, kBad[i], &info));
        UT_ASSERT_MSG(info.order_status_pending == 0, "accepted: %s", kBad[i]);
    }
    lua_close(L);
    return 0;
}

typedef struct {
    int               calls;
    BYTE              from;
    CmdBotOrderStatus st;
} BoRelayLog;

static void bo_relay(void *ctx, BYTE fromPlayer,
                     const CmdBotOrderStatus *status) {
    BoRelayLog *log = (BoRelayLog *)ctx;
    log->calls++;
    log->from = fromPlayer;
    log->st = *status;
}

/* One think of a client's brain asking for a status. */
static void bo_think(ClientSim *cs, bool ask, bool *wasCleared) {
    static BrainInfo bi;
    memset(&bi, 0, sizeof(bi));
    bi.order_status_pending = 1;   /* left over from the think before */
    brainDataMakeInfo(cs, &bi, true, aiNone);
    *wasCleared = bi.order_status_pending == 0;
    if (ask) {
        bi.order_status_pending = 1;
        bi.order_status_to      = 5;
        bi.order_status_state   = BOT_ORDER_STATE_CHASING;
        bi.order_status_reason  = 0;
        bi.order_status_kind    = BOT_ORDER_KIND_ATTACK_TANK;
        bi.order_status_id      = 9;
        bi.order_status_mx      = 21;
        bi.order_status_my      = 22;
        bi.order_status_eta     = 23;
    }
    brainDataExtractInfo(cs, &bi);
}

/* Both ways a request leaves the brain: the Bot Host's relay, and the queue
 * of the server a bot is bound to. */
int run_bot_order_brain_request(void) {
    static const CmdBotOrderStatus want = {
        5, BOT_ORDER_STATE_CHASING, 0, BOT_ORDER_KIND_ATTACK_TANK, 9, 21, 22, 23
    };
    LoopbackHarness h;
    ClientSimBrainRelay relay;
    BoRelayLog log;
    bool cleared = false, clearedAll;
    int relayCalls, queued;
    bool relayOk, queueOk;
    BYTE slot;
    BotJobCtx *j;

    memset(&h, 0, sizeof(h));
    UT_ASSERT(loopbackHarnessStart(&h, "Brain", false, NULL, 0x0D3Eu));
    loopbackHarnessPumpUntil(&h, 40, NULL, NULL);
    slot = clientSimGetMyPlayerNum(h.cs);
    memset(&log, 0, sizeof(log));
    memset(&relay, 0, sizeof(relay));
    relay.ctx = &log;
    relay.orderStatus = bo_relay;
    clientSimSetBrainRelay(h.cs, &relay);
    bo_think(h.cs, false, &cleared);
    clearedAll = cleared;
    relayCalls = log.calls;
    bo_think(h.cs, true, &cleared);
    relayOk = relayCalls == 0 && log.calls == 1 && log.from == slot &&
              memcmp(&log.st, &want, sizeof(want)) == 0;

    j = &h.sim->botMgr.jobs[slot];
    h.sim->botMgr.bots[slot].active = true;
    clientSimSetBoundServerSim(h.cs, h.sim);
    bo_think(h.cs, true, &cleared);
    clientSimSetBoundServerSim(h.cs, NULL);
    h.sim->botMgr.bots[slot].active = false;
    queued = j->pendingCmdCount;
    queueOk = queued == 1 && log.calls == 1 &&
              j->pendingCmds[0].type == CMD_BOT_ORDER_STATUS &&
              memcmp(&j->pendingCmds[0].u.botOrderStatus, &want,
                     sizeof(want)) == 0;
    j->pendingCmdCount = 0;
    j->pendingOrderStatusCount = 0;
    clientSimSetBrainRelay(h.cs, NULL);
    loopbackHarnessStop(&h);

    UT_ASSERT_MSG(clearedAll, "the last think's request was not cleared");
    UT_ASSERT_MSG(relayOk, "the relay had %d call(s)", log.calls);
    UT_ASSERT_MSG(queueOk, "the server's queue had %d command(s)", queued);
    return 0;
}

/* ── The command from a connection ────────────────────────────────────── */

static void bo_packet(ServerSim *sim, BoloAddr *from, uint32_t seq) {
    ClientCommand cmd = bo_cmd(BO_OWNER, 1, 0, 1);
    uint8_t enc[COMMAND_MAX_WIRE_BYTES];
    uint8_t pkt[PACKET_HEADER_SIZE + 3 + COMMAND_MAX_WIRE_BYTES];
    size_t len = 0;
    cmd.cmdSeq = seq;
    if (!commandCodecEncode(&cmd, enc, sizeof(enc), &len)) return;
    packHeader(pkt, PACKET_COMMAND_TICK, seq);
    pkt[PACKET_HEADER_SIZE] = 1;
    packU16(pkt + PACKET_HEADER_SIZE + 1, (uint16_t)len);
    memcpy(pkt + PACKET_HEADER_SIZE + 3, enc, len);
    threadsWaitForMutex();
    serverProcessPacket(sim, pkt, (int)(PACKET_HEADER_SIZE + 3 + len), from);
    threadsReleaseMutex();
}

int run_bot_order_connection(void) {
    ServerSim *sim = bo_make_sim();
    UdpServerClient saved = udpServer.clients[BO_BOT];
    UdpServerClient *c = &udpServer.clients[BO_BOT];
    BoloAddr from;
    int person, inProcess, paused, remote;
    uint32_t seq;
    UT_ASSERT(sim != NULL);
    (void)boloAddrParse("10.7.7.7:27501", 1, &from);
    memset(c, 0, sizeof(*c));
    c->connected = true;
    c->addr = from;
    c->controlSub = SUBSCRIBER_HANDLE_INVALID;

    /* A person's connection, even on a seat the bot manager holds. */
    bo_packet(sim, &from, 1);
    person = sim->botOrderQueued[BO_BOT];
    /* A bot connection for a seat that thinks in this process. */
    c->botSlot = true;
    bo_packet(sim, &from, 2);
    inProcess = sim->botOrderQueued[BO_BOT];
    sim->botMgr.bots[BO_BOT].remote = true;
    (void)serverSimSetManualPause(sim, SIM_PAUSE_BOTS, true,
                                  SIM_PAUSE_WHO_CONSOLE);
    bo_packet(sim, &from, 3);
    paused = sim->botOrderQueued[BO_BOT];
    (void)serverSimSetManualPause(sim, SIM_PAUSE_BOTS, false,
                                  SIM_PAUSE_WHO_CONSOLE);
    bo_packet(sim, &from, 4);
    remote = sim->botOrderQueued[BO_BOT];
    seq = c->inboundCmdSeq;

    udpServer.clients[BO_BOT] = saved;
    sim->botMgr.bots[BO_BOT].remote = false;
    bo_free_sim(sim);
    UT_ASSERT_MSG(person == 0, "taken from a person's connection");
    UT_ASSERT_MSG(inProcess == 0, "taken for a seat that is not on a Bot Host");
    UT_ASSERT_MSG(paused == 0, "taken while the bots were paused");
    UT_ASSERT_MSG(remote == 1, "a Bot Host bot's status was not taken");
    UT_ASSERT_MSG(seq == 4, "a dropped command was not acked (%u)",
                  (unsigned)seq);
    return 0;
}

/* ── Over the network ─────────────────────────────────────────────────── */

#define BO_CONNECT_MAX 2000
#define BO_EVENT_MAX    600
#define BO_CLIENTS        3   /* the person, a team-mate and an enemy */
#define BO_NET_BOT        9

static void bo_pump(LoopbackHarness *h, ClientSim **cs) {
    int i;
    for (i = 0; i < BO_CLIENTS; i++) {
        if (cs[i] != NULL) clientSimNetTick(cs[i]);
    }
    SDL_Delay(1);
    serverInstanceTick(h->sim);
}

int run_bot_order_network(void) {
    static const char *const names[BO_CLIENTS] = { "Owner", "Mate", "Enemy" };
    LoopbackHarness h;
    ClientSim *cs[BO_CLIENTS] = { NULL, NULL, NULL };
    uint8_t slot[BO_CLIENTS];
    BotOrderStatusView v;
    const char *fail = NULL;
    CmdResult r;
    bool got = false;
    int i, k;

    memset(&v, 0, sizeof(v));
    UT_ASSERT(loopbackHarnessStart(&h, names[0], false, NULL, 0x0B07u));
    cs[0] = h.cs;
    for (i = 1; i < BO_CLIENTS; i++) {
        cs[i] = clientSimAlloc();
        if (cs[i] == NULL) { fail = "no ClientSim"; goto done; }
        clientSimCreate(cs[i]);
        if (!clientSimConnectUdp(cs[i], "127.0.0.1", h.port, names[i], "", "",
                                 NULL, NULL, false, "", 0, false)) {
            fail = "a client could not connect";
            goto done;
        }
    }
    for (k = 0; k < BO_CONNECT_MAX; k++) {
        int ready = 0;
        bo_pump(&h, cs);
        for (i = 0; i < BO_CLIENTS; i++) {
            if (clientSimGetConnectState(cs[i]) == CLIENT_CONNECT_CONNECTED &&
                transportUdpServerTestDownloadComplete(
                    (int)clientSimGetMyPlayerNum(cs[i]))) {
                ready++;
            }
        }
        if (ready == BO_CLIENTS) break;
    }
    if (k == BO_CONNECT_MAX) { fail = "the clients never joined"; goto done; }
    for (i = 0; i < BO_CLIENTS; i++) slot[i] = clientSimGetMyPlayerNum(cs[i]);

    threadsWaitForMutex();
    serverSimAddPlayer(h.sim, BO_NET_BOT, "Bot", false);
    serverSimSetTeamBatch(h.sim, slot[0], 1);
    serverSimSetTeamBatch(h.sim, slot[1], 1);
    serverSimSetTeamBatch(h.sim, slot[2], 2);
    serverSimSetTeamBatch(h.sim, BO_NET_BOT, 1);
    serverSimReapplyTeamAlliances(h.sim);
    {
        /* A bot seat for as long as the command takes: it has no brain, so
         * the bot manager must not find it on a tick. */
        ClientCommand cmd = bo_cmd(slot[0], BOT_ORDER_STATE_ON_WAY, 0,
                                   BOT_ORDER_KIND_GOTO);
        h.sim->botMgr.bots[BO_NET_BOT].active = true;
        r = serverSimApplyCommand(h.sim, BO_NET_BOT, &cmd);
        h.sim->botMgr.bots[BO_NET_BOT].active = false;
    }
    threadsReleaseMutex();
    if (r != CMD_OK) { fail = "the server refused the status"; goto done; }

    for (k = 0; k < BO_EVENT_MAX && !got; k++) {
        bo_pump(&h, cs);
        got = clientSimGetBotOrderStatus(cs[0], BO_NET_BOT, &v);
    }
    if (!got) { fail = "the status never arrived"; goto done; }
    if (v.state != BOT_ORDER_STATE_ON_WAY || v.kind != BOT_ORDER_KIND_GOTO ||
        v.id != 7 || v.mx != 80 || v.my != 90 || v.secondsLeft != 14) {
        fail = "the status arrived changed";
        goto done;
    }
    /* Who the server sends one to, read off its own send channels: a client
     * drops a status that is not its own, which would hide a leak. */
    threadsWaitForMutex();
    {
        uint32_t before[BO_CLIENTS], after[BO_CLIENTS];
        GameEvent ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = EVENT_BOT_ORDER_STATUS;
        ev.data[0] = BO_NET_BOT;
        ev.data[1] = slot[0];
        ev.data[2] = BOT_ORDER_STATE_WORKING << 4;
        h.sim->eventCount = 0;
        h.sim->mapEventCount = 0;
        serverSimAddEvent(h.sim, &ev);
        for (i = 0; i < BO_CLIENTS; i++) {
            before[i] = udpServer.channelMux[slot[i]].ch[CHANNEL_GAME].nextSeq;
        }
        transportUdpServerDrainEvents(h.sim);
        for (i = 0; i < BO_CLIENTS; i++) {
            after[i] = udpServer.channelMux[slot[i]].ch[CHANNEL_GAME].nextSeq;
        }
        h.sim->eventCount = 0;
        if (after[0] != before[0] + 1) fail = "the person was not sent it";
        if (after[1] != before[1]) fail = "a team-mate was sent it";
        if (after[2] != before[2]) fail = "an enemy was sent it";
    }
    threadsReleaseMutex();

done:
    for (i = 1; i < BO_CLIENTS; i++) {
        if (cs[i] != NULL) {
            clientSimDisconnect(cs[i]);
            clientSimDestroy(cs[i]);
        }
    }
    loopbackHarnessStop(&h);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}
