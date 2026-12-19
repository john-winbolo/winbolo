/*
 * Bot Host coverage: the wire messages between a WinBoloDS server and a
 * WinBoloBotHost, and the bot manager's side of a seat whose brain runs
 * on a Bot Host.
 *
 *   1-4. Each control event (CTRL_BOT_HOST_ASSIGN, CTRL_BOT_HOST_UNASSIGN,
 *        CTRL_BOT_INIT_TABLE / CTRL_BOT_HINT, CTRL_BOT_TEAM_MSG) keeps every
 *        field through its body codec, and a short body is refused.
 *   5.   CMD_BOT_TEAM_MSG and CMD_BOT_STATS keep every field through the
 *        command codec.
 *   6.   A bot team message reaches an allied in-process bot's inbox and
 *        an allied Bot Host bot's teamMsg hook, and no enemy.
 *   7.   A Bot Host seat is held to the same smart-ping gap as an
 *        in-process bot.
 *   8.   A seat handed to a Bot Host stays a bot seat; taking it back with
 *        no brain to build holds it.
 *   9.   The per-bot think budget is the 20 ms formula.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "allience.h"
#include "bot_manager.h"
#include "client_command.h"
#include "client_sim.h"
#include "client_sim_internal.h"
#include "control_event.h"
#include "game_sim.h"
#include "internal/messages.h"
#include "players.h"
#include "scenario_table.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "transport_command_codec.h"
#include "transport_control_codec.h"
#include "transport_udp.h"   /* transportUdpServerSetBotHostCode */
#include "transport_udp_server_internal.h" /* serverBotHostsShutdown */
#include "brain_pack.h"      /* BRAIN_PACK_CAP_FULL_MAP */
#include "bot_host_lockstep.h" /* BOT_HOST_PENDING_TICKS, BOT_HOST_PENDING_MS */
#include "server_bothost_hosting.h" /* serverBotHostSettingsApply */
#include "server_sim_lifecycle.h" /* serverSimSetBotBrainPath */
#include "loopback_harness.h"
#include "test_harness.h"

/* ----------------------------------------------------------------
 * Codec helpers
 * ---------------------------------------------------------------- */

static int bh_body_roundtrip(const ControlEvent *in, ControlEvent *out,
                             size_t *bodyLen) {
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t len = 0;
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(in->type);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(in->type);
    if (enc == NULL) return -1;
    if (dec == NULL) return -2;
    if (enc(in, NULL, buf, sizeof(buf), &len) != ENCODE_OK) return -3;
    memset(out, 0, sizeof(*out));
    if (!dec(buf, len, out)) return -4;
    if (out->type != in->type) return -5;
    /* One byte short must be refused. */
    if (len > 0) {
        ControlEvent shortOut;
        if (dec(buf, len - 1, &shortOut)) return -6;
    }
    if (bodyLen != NULL) *bodyLen = len;
    return 0;
}

/* ================================================================
 * 1. CTRL_BOT_HOST_ASSIGN
 * ================================================================ */
int run_bot_host_assign_codec(void) {
    ControlEvent in, out;
    int r;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_ASSIGN;
    in.u.botHostAssign.seat = 7;
    in.u.botHostAssign.reload = 1;
    in.u.botHostAssign.ai = 3;
    in.u.botHostAssign.team = 2;
    in.u.botHostAssign.gen = 0xBEEF;
    in.u.botHostAssign.startTick = 0x01020304u;
    in.u.botHostAssign.brainVersion = 0xA1B2C3D4u;
    for (int i = 0; i < BOT_HOST_TOKEN_LEN; i++) {
        in.u.botHostAssign.token[i] = (uint8_t)(0x10 + i);
    }
    SDL_strlcpy(in.u.botHostAssign.name, "Robo Seven",
                sizeof(in.u.botHostAssign.name));
    SDL_strlcpy(in.u.botHostAssign.brain, "GoalHunter",
                sizeof(in.u.botHostAssign.brain));
    SDL_strlcpy(in.u.botHostAssign.initArg, "difficulty=hard;role=attack",
                sizeof(in.u.botHostAssign.initArg));

    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "assign round trip failed (%d)", r);
    UT_ASSERT(out.u.botHostAssign.seat == 7);
    UT_ASSERT(out.u.botHostAssign.reload == 1);
    UT_ASSERT(out.u.botHostAssign.ai == 3);
    UT_ASSERT(out.u.botHostAssign.team == 2);
    UT_ASSERT(out.u.botHostAssign.gen == 0xBEEF);
    UT_ASSERT(out.u.botHostAssign.startTick == 0x01020304u);
    UT_ASSERT(out.u.botHostAssign.brainVersion == 0xA1B2C3D4u);
    UT_ASSERT(memcmp(out.u.botHostAssign.token, in.u.botHostAssign.token,
                     BOT_HOST_TOKEN_LEN) == 0);
    UT_ASSERT(strcmp(out.u.botHostAssign.name, "Robo Seven") == 0);
    UT_ASSERT(strcmp(out.u.botHostAssign.brain, "GoalHunter") == 0);
    UT_ASSERT(strcmp(out.u.botHostAssign.initArg,
                     "difficulty=hard;role=attack") == 0);

    /* A config update carries a zero token; it must stay zero. */
    memset(in.u.botHostAssign.token, 0, BOT_HOST_TOKEN_LEN);
    in.u.botHostAssign.reload = 0;
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "update round trip failed (%d)", r);
    for (int i = 0; i < BOT_HOST_TOKEN_LEN; i++) {
        UT_ASSERT(out.u.botHostAssign.token[i] == 0);
    }
    UT_ASSERT(out.u.botHostAssign.reload == 0);
    return 0;
}

/* ================================================================
 * 2. CTRL_BOT_HOST_UNASSIGN
 * ================================================================ */
int run_bot_host_unassign_codec(void) {
    ControlEvent in, out;
    int r;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_UNASSIGN;
    in.u.botHostUnassign.seat = 13;
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "unassign round trip failed (%d)", r);
    UT_ASSERT(out.u.botHostUnassign.seat == 13);
    return 0;
}

/* ================================================================
 * 3. CTRL_BOT_INIT_TABLE and CTRL_BOT_HINT: one entry each, and the
 *    empty table (count 0).
 * ================================================================ */
static int bh_table_case(ControlEventType type) {
    ControlEvent in, out;
    int r;
    memset(&in, 0, sizeof(in));
    in.type = type;
    in.u.botTableEntry.seat = 4;
    in.u.botTableEntry.idx = 2;
    in.u.botTableEntry.count = 5;
    SDL_strlcpy(in.u.botTableEntry.key, "role",
                sizeof(in.u.botTableEntry.key));
    SDL_strlcpy(in.u.botTableEntry.value, "defend the north base",
                sizeof(in.u.botTableEntry.value));
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "%s round trip failed (%d)",
                  controlEventDiagName(type), r);
    UT_ASSERT(out.u.botTableEntry.seat == 4);
    UT_ASSERT(out.u.botTableEntry.idx == 2);
    UT_ASSERT(out.u.botTableEntry.count == 5);
    UT_ASSERT(strcmp(out.u.botTableEntry.key, "role") == 0);
    UT_ASSERT(strcmp(out.u.botTableEntry.value, "defend the north base") == 0);

    memset(&in.u.botTableEntry, 0, sizeof(in.u.botTableEntry));
    in.u.botTableEntry.seat = 9;
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "%s empty table round trip failed (%d)",
                  controlEventDiagName(type), r);
    UT_ASSERT(out.u.botTableEntry.seat == 9);
    UT_ASSERT(out.u.botTableEntry.count == 0);
    UT_ASSERT(out.u.botTableEntry.key[0] == '\0');
    return 0;
}

int run_bot_host_table_codec(void) {
    if (bh_table_case(CTRL_BOT_INIT_TABLE) != 0) return 1;
    if (bh_table_case(CTRL_BOT_HINT) != 0) return 1;
    return 0;
}

/* ================================================================
 * 4. CTRL_BOT_TEAM_MSG
 * ================================================================ */
int run_bot_host_team_msg_codec(void) {
    ControlEvent in, out;
    int r;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_TEAM_MSG;
    in.u.botTeamMsg.seat = 5;
    in.u.botTeamMsg.fromPlayer = 2;
    SDL_strlcpy(in.u.botTeamMsg.text, "/info state goal=defend",
                sizeof(in.u.botTeamMsg.text));
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "team message round trip failed (%d)", r);
    UT_ASSERT(out.u.botTeamMsg.seat == 5);
    UT_ASSERT(out.u.botTeamMsg.fromPlayer == 2);
    UT_ASSERT(strcmp(out.u.botTeamMsg.text, "/info state goal=defend") == 0);
    return 0;
}

/* ================================================================
 * 5. CMD_BOT_TEAM_MSG and CMD_BOT_STATS through the command codec.
 * ================================================================ */
static int bh_cmd_roundtrip(const ClientCommand *in, ClientCommand *out) {
    uint8_t buf[COMMAND_MAX_WIRE_BYTES];
    size_t len = 0;
    if (!commandCodecEncode(in, buf, sizeof(buf), &len)) return -1;
    memset(out, 0, sizeof(*out));
    if (!commandCodecDecode(buf, len, out)) return -2;
    return 0;
}

int run_bot_host_commands_codec(void) {
    ClientCommand in, out;

    memset(&in, 0, sizeof(in));
    in.type = CMD_BOT_TEAM_MSG;
    in.cmdSeq = 41;
    SDL_strlcpy(in.u.botTeamMsg.text, "/info carry pill 3",
                sizeof(in.u.botTeamMsg.text));
    UT_ASSERT_MSG(bh_cmd_roundtrip(&in, &out) == 0, "CMD_BOT_TEAM_MSG");
    UT_ASSERT(out.type == CMD_BOT_TEAM_MSG);
    UT_ASSERT(out.cmdSeq == 41);
    UT_ASSERT(strcmp(out.u.botTeamMsg.text, "/info carry pill 3") == 0);

    memset(&in, 0, sizeof(in));
    in.type = CMD_BOT_STATS;
    in.cmdSeq = 42;
    in.u.botStats.lastThinkTenths = 31;
    in.u.botStats.avgThinkTenths  = 27;
    in.u.botStats.maxThinkTenths  = 140;
    in.u.botStats.targetTenths    = 120;
    in.u.botStats.thinkCount      = 123456u;
    in.u.botStats.overrunCount    = 17u;
    in.u.botStats.killCount       = 2u;
    in.u.botStats.tier            = 0;
    SDL_strlcpy(in.u.botStats.hostName, "LAPTOP",
                sizeof(in.u.botStats.hostName));
    UT_ASSERT_MSG(bh_cmd_roundtrip(&in, &out) == 0, "CMD_BOT_STATS");
    UT_ASSERT(out.type == CMD_BOT_STATS);
    UT_ASSERT(out.cmdSeq == 42);
    UT_ASSERT(out.u.botStats.lastThinkTenths == 31);
    UT_ASSERT(out.u.botStats.avgThinkTenths == 27);
    UT_ASSERT(out.u.botStats.maxThinkTenths == 140);
    UT_ASSERT(out.u.botStats.targetTenths == 120);
    UT_ASSERT(out.u.botStats.thinkCount == 123456u);
    UT_ASSERT(out.u.botStats.overrunCount == 17u);
    UT_ASSERT(out.u.botStats.killCount == 2u);
    UT_ASSERT(out.u.botStats.tier == 0);
    UT_ASSERT(strcmp(out.u.botStats.hostName, "LAPTOP") == 0);
    return 0;
}

/* ----------------------------------------------------------------
 * Bot manager fixture: slot 0 human; bots 1, 2 and 3 allied with 0;
 * bot 4 on the other side. Bot 2 runs on a Bot Host.
 * ---------------------------------------------------------------- */

typedef struct {
    ServerSim *sim;
    ClientSim *cs[5];
} BhFixture;

typedef struct {
    int  calls;
    BYTE seat[MAX_TANKS];
    BYTE from[MAX_TANKS];
    char msg[MAX_TANKS][BRAIN_INBOX_MSG_LEN];
} BhHookLog;

static void bh_hook_team_msg(void *ctx, BYTE seat, BYTE fromPlayer,
                             const char *msg) {
    BhHookLog *log = (BhHookLog *)ctx;
    if (log->calls >= MAX_TANKS) return;
    log->seat[log->calls] = seat;
    log->from[log->calls] = fromPlayer;
    SDL_strlcpy(log->msg[log->calls], msg, BRAIN_INBOX_MSG_LEN);
    log->calls++;
}

static int bh_fixture_setup(BhFixture *f) {
    GameSim *gs;
    players *plrs;
    memset(f, 0, sizeof(*f));
    f->sim = ut_make_running_sim("Human");
    if (f->sim == NULL) return 1;
    serverSimAddPlayer(f->sim, 1, "Bot1", false);
    serverSimAddPlayer(f->sim, 2, "Bot2", false);
    serverSimAddPlayer(f->sim, 3, "Bot3", false);
    serverSimAddPlayer(f->sim, 4, "Enemy", false);
    gs = serverSimGetGameSim(f->sim);
    plrs = &gs->plyrs;
    for (BYTE b = 1; b <= 4; b++) {
        (*plrs)->item[b].clientFlags |= PLAYER_FLAG_BOT;
    }
    for (BYTE a = 0; a <= 3; a++) {
        for (BYTE b = 0; b <= 3; b++) {
            if (a != b) allienceAdd(&(*plrs)->item[a].allie, b);
        }
    }
    for (BYTE b = 1; b <= 4; b++) {
        f->cs[b] = clientSimAlloc();
        if (f->cs[b] == NULL) return 1;
        clientSimCreate(f->cs[b]);
        clientSimSetPlayerNum(f->cs[b], b);
        f->sim->botMgr.bots[b].active = true;
        f->sim->botMgr.bots[b].cs = f->cs[b];
    }
    return 0;
}

static void bh_fixture_teardown(BhFixture *f) {
    if (f->sim != NULL) {
        botManagerSetRemoteHooks(f->sim, NULL);
        for (BYTE b = 1; b <= 4; b++) {
            f->sim->botMgr.bots[b].active = false;
            f->sim->botMgr.bots[b].remote = false;
            f->sim->botMgr.bots[b].cs = NULL;
        }
    }
    for (BYTE b = 1; b <= 4; b++) {
        if (f->cs[b] != NULL) clientSimDestroy(f->cs[b]);
    }
    if (f->sim != NULL) serverSimDestroy(f->sim);
}

/* ================================================================
 * 6. A team message from bot 1 reaches bot 3's inbox (in-process) and
 *    bot 2's teamMsg hook (Bot Host), and not bot 4 (the other side).
 *    Bot 2's own ClientSim inbox stays empty: its brain is elsewhere.
 * ================================================================ */
int run_bot_host_team_msg_fanout(void) {
    BhFixture f;
    BhHookLog log;
    BotRemoteHooks hooks;

    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    memset(&log, 0, sizeof(log));
    memset(&hooks, 0, sizeof(hooks));
    hooks.ctx = &log;
    hooks.teamMsg = bh_hook_team_msg;
    botManagerSetRemoteHooks(f.sim, &hooks);
    f.sim->botMgr.bots[2].remote = true;

    botManagerDeliverInternalMessage(f.sim, 1, "/info state goal=attack");

    UT_ASSERT_MSG(log.calls == 1, "hook calls: got %d want 1", log.calls);
    UT_ASSERT(log.seat[0] == 2);
    UT_ASSERT(log.from[0] == 1);
    UT_ASSERT(strcmp(log.msg[0], "/info state goal=attack") == 0);
    UT_ASSERT_MSG(messageInboxCount(clientSimGetMessages(f.cs[2])) == 0,
                  "the Bot Host seat's own inbox must stay empty");
    UT_ASSERT_MSG(messageInboxCount(clientSimGetMessages(f.cs[3])) == 1,
                  "allied in-process bot 3 must get the message");
    UT_ASSERT_MSG(messageInboxCount(clientSimGetMessages(f.cs[4])) == 0,
                  "bot 4 is on the other side");
    UT_ASSERT_MSG(messageInboxCount(clientSimGetMessages(f.cs[1])) == 0,
                  "the sender gets no copy");

    bh_fixture_teardown(&f);
    return 0;
}

/* ================================================================
 * 7. Smart ping gap: a Bot Host seat gets one ping per gap, and only a
 *    Bot Host seat is asked this way.
 * ================================================================ */
int run_bot_host_ping_gap(void) {
    BhFixture f;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    UT_ASSERT_MSG(!botManagerRemotePingAllowed(f.sim, 2),
                  "an in-process seat must not take the remote path");
    f.sim->botMgr.bots[2].remote = true;
    UT_ASSERT(botManagerRemotePingAllowed(f.sim, 2));
    UT_ASSERT_MSG(!botManagerRemotePingAllowed(f.sim, 2),
                  "a second ping in the same tick must wait for the gap");
    UT_ASSERT(!botManagerRemotePingAllowed(f.sim, 0));
    bh_fixture_teardown(&f);
    return 0;
}

/* ================================================================
 * 8. A seat handed to a Bot Host stays a bot seat. Taking it back with
 *    no brain path holds it (no crash, still a bot, no longer remote).
 * ================================================================ */
int run_bot_host_remote_seat_stays_bot(void) {
    BhFixture f;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    UT_ASSERT(botManagerSetRemote(f.sim, 3));
    UT_ASSERT(botManagerIsRemote(f.sim, 3));
    UT_ASSERT_MSG(serverSimIsBot(f.sim, 3),
                  "a Bot Host seat is still a bot to the server");
    UT_ASSERT_MSG(!botManagerSetRemote(f.sim, 3),
                  "a seat already on a Bot Host is not handed over twice");
    UT_ASSERT(!botManagerSetRemote(f.sim, 0));

    /* Detach the ClientSim so the take-back does not try to load a map
     * into it; with no brain path the seat is held. */
    f.sim->botMgr.bots[3].cs = NULL;
    f.sim->botMgr.bots[3].brainPath[0] = '\0';
    UT_ASSERT(!botManagerClearRemote(f.sim, 3));
    UT_ASSERT(!botManagerIsRemote(f.sim, 3));
    UT_ASSERT(f.sim->botMgr.bots[3].held);
    UT_ASSERT(serverSimIsBot(f.sim, 3));
    f.sim->botMgr.bots[3].held = false;

    bh_fixture_teardown(&f);
    return 0;
}

/* When the server's transport stops, the sim holds no hook into the
 * transport, the seats and hosts are cleared, and the hosts' buffers and
 * the brain file list are freed. Without this each server start lost the
 * buffers, and the sim kept hooks into a stopped server. */
static void bh_stop_hook_team_msg(void *ctx, BYTE seat, BYTE from,
                                  const char *msg) {
    (void)seat; (void)from; (void)msg;
    (*(int *)ctx)++;
}

int run_bot_host_server_stop_takes_bots_back(void) {
    BhFixture f;
    BotRemoteHooks hooks;
    int calls = 0;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    serverBotHostsFree();
    serverBotHostsReset();
    memset(&hooks, 0, sizeof(hooks));
    hooks.ctx = &calls;
    hooks.teamMsg = bh_stop_hook_team_msg;
    botManagerSetRemoteHooks(f.sim, &hooks);

    UT_ASSERT(botManagerSetRemote(f.sim, 3));
    udpServer.botHostEnabled = true;
    udpServer.botHosts[0].connected = true;
    SDL_strlcpy(udpServer.botHosts[0].name, "stophost",
                sizeof(udpServer.botHosts[0].name));
    udpServer.botHosts[0].fileData = (uint8_t *)SDL_malloc(64);
    udpServer.botHosts[0].packData = (uint8_t *)SDL_malloc(64);
    udpServer.botSeats[3].state = BOT_SEAT_REMOTE;
    udpServer.botSeats[3].host = 0;
    /* A seat still waiting for a host that never connected. */
    udpServer.botSeats[2].state = BOT_SEAT_PENDING;
    udpServer.botSeats[2].host = 1;
    udpServer.brainManifestBlob = (uint8_t *)malloc(32);
    udpServer.brainManifestBlobLen = 32;
    udpServer.brainManifestBlob2 = (uint8_t *)malloc(32);
    udpServer.brainManifestBlob2Len = 32;
    udpServer.brainManifestGen = 7;
    /* An upload under way: its piece buffer goes too. */
    udpServer.botHosts[0].recRecv.dst = (uint8_t *)malloc(64);
    udpServer.botHosts[0].recRecv.state = BULK_RECV_BODY;

    serverBotHostsShutdown(f.sim);

    UT_ASSERT(serverSimIsBot(f.sim, 3));
    UT_ASSERT(udpServer.botSeats[3].state == BOT_SEAT_LOCAL);
    UT_ASSERT(udpServer.botSeats[3].host == -1);
    UT_ASSERT(udpServer.botSeats[2].state == BOT_SEAT_LOCAL);
    UT_ASSERT(!udpServer.botHosts[0].connected);
    UT_ASSERT(udpServer.botHosts[0].fileData == NULL);
    UT_ASSERT(udpServer.botHosts[0].packData == NULL);
    UT_ASSERT(udpServer.botHosts[0].recRecv.dst == NULL);
    UT_ASSERT(udpServer.brainManifestBlob == NULL);
    UT_ASSERT(udpServer.brainManifestBlob2 == NULL);
    UT_ASSERT(udpServer.brainManifestGen == 0);
    UT_ASSERT(!udpServer.botHostEnabled);
    UT_ASSERT_MSG(f.sim->botMgr.remoteHooks.teamMsg == NULL,
                  "the sim still holds a hook into the stopped server");
    /* A team message now goes to no hook. */
    botManagerDeliverInternalMessage(f.sim, 1, "/info state goal=attack");
    UT_ASSERT(calls == 0);
    /* A second stop, and a stop with no sim, are harmless. */
    serverBotHostsShutdown(f.sim);
    serverBotHostsShutdown(NULL);

    bh_fixture_teardown(&f);
    return 0;
}

/* A game hosted from the client takes the players' own Bot Hosts, with no
 * Bot Host list and no key: the settings turn the players' hosts on and
 * with them the server's Bot Host connections. */
int run_bot_host_hosted_game_takes_player_hosts(void) {
    BhFixture f;
    ServerBotHostSettings s;
    bool noPlayerBefore = udpServer.noPlayerBotHosts;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.noPlayerBotHosts = true;
    udpServer.botHostEnabled = false;
    memset(&s, 0, sizeof(s));

    UT_ASSERT(serverBotHostSettingsApply(f.sim, &s, true));

    UT_ASSERT_MSG(!udpServer.noPlayerBotHosts,
                  "a hosted game left the players' Bot Hosts off");
    UT_ASSERT_MSG(udpServer.botHostEnabled,
                  "a hosted game with no list and no key takes no Bot Host "
                  "connection");

    serverBotHostsShutdown(f.sim);
    udpServer.noPlayerBotHosts = noPlayerBefore;
    bh_fixture_teardown(&f);
    return 0;
}

/* A player who joins a game hosted from the client is sent a ticket, the
 * server's offer to run its bots on that player's computer. */
static bool bh_hosted_ticket_came(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetBotHostTicket(h->cs, NULL, NULL, NULL, NULL);
}

int run_bot_host_hosted_game_sends_player_ticket(void) {
    LoopbackHarness h;
    ServerBotHostSettings s;
    bool noPlayerBefore;
    uint8_t player = 0xFF;
    int i;

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "Joiner", /*lobbyMode*/ true,
                                       /*impairSpec*/ NULL, /*seed*/ 1u),
                  "harness start failed");
    noPlayerBefore = udpServer.noPlayerBotHosts;

    transportUdpServerSetPlayerBotHosts(h.sim, false);
    for (i = 0; i < 200; i++) loopbackHarnessPump(&h);
    if (clientSimGetBotHostTicket(h.cs, NULL, NULL, NULL, NULL)) {
        udpServer.noPlayerBotHosts = noPlayerBefore;
        loopbackHarnessStop(&h);
        UT_FAIL("a ticket came with the players' Bot Hosts off");
    }

    memset(&s, 0, sizeof(s));
    if (!serverBotHostSettingsApply(h.sim, &s, true) ||
        !loopbackHarnessPumpUntil(&h, 600, bh_hosted_ticket_came, NULL) ||
        !clientSimGetBotHostTicket(h.cs, &player, NULL, NULL, NULL)) {
        udpServer.noPlayerBotHosts = noPlayerBefore;
        loopbackHarnessStop(&h);
        UT_FAIL("the player who joined a hosted game was sent no ticket");
    }
    udpServer.noPlayerBotHosts = noPlayerBefore;
    loopbackHarnessStop(&h);
    UT_ASSERT_MSG(player < MAX_TANKS, "ticket for player %d", (int)player);
    return 0;
}

/* A Bot Host seat's info names its host as the lobby's rows do, from the
 * server's hook, before and after the host's first CMD_BOT_STATS report;
 * with no name from the hook it keeps the report's name. */
typedef struct {
    int  calls;
    BYTE seat;
    bool answer;
} BhHostNameLog;

static bool bh_hook_host_name(void *ctx, BYTE seat, char *out, size_t cap) {
    BhHostNameLog *log = (BhHostNameLog *)ctx;
    log->calls++;
    log->seat = seat;
    if (!log->answer) return false;
    SDL_strlcpy(out, "Lobby Row", cap);
    return true;
}

int run_bot_host_info_host_name(void) {
    BhFixture f;
    BhHostNameLog log;
    BotRemoteHooks hooks;
    BotInfo info;
    CmdBotStats st;

    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    UT_ASSERT(botManagerSetRemote(f.sim, 3));

    /* No hook, no report: no name. */
    UT_ASSERT(botManagerGetBotInfo(f.sim, 3, &info));
    UT_ASSERT(info.remote && info.hostName[0] == '\0');

    memset(&log, 0, sizeof(log));
    memset(&hooks, 0, sizeof(hooks));
    hooks.ctx = &log;
    hooks.hostName = bh_hook_host_name;
    botManagerSetRemoteHooks(f.sim, &hooks);

    log.answer = true;
    UT_ASSERT(botManagerGetBotInfo(f.sim, 3, &info));
    UT_ASSERT(log.calls == 1 && log.seat == 3);
    UT_ASSERT_MSG(strcmp(info.hostName, "Lobby Row") == 0,
                  "before a report the name is \"%s\"", info.hostName);

    memset(&st, 0, sizeof(st));
    st.thinkCount = 40;
    st.overrunCount = 2;
    SDL_strlcpy(st.hostName, "Own Report", sizeof(st.hostName));
    botManagerSetRemoteStats(f.sim, 3, &st);
    UT_ASSERT(botManagerGetBotInfo(f.sim, 3, &info));
    UT_ASSERT(info.thinkCount == 40 && info.overrunCount == 2);
    UT_ASSERT_MSG(strcmp(info.hostName, "Lobby Row") == 0,
                  "after a report the name is \"%s\"", info.hostName);

    log.answer = false;
    UT_ASSERT(botManagerGetBotInfo(f.sim, 3, &info));
    UT_ASSERT(strcmp(info.hostName, "Own Report") == 0);

    /* A seat the server runs asks nothing. */
    log.calls = 0;
    (void)botManagerGetBotInfo(f.sim, 1, &info);
    UT_ASSERT(log.calls == 0);

    f.sim->botMgr.bots[3].cs = NULL;
    f.sim->botMgr.bots[3].brainPath[0] = '\0';
    (void)botManagerClearRemote(f.sim, 3);
    f.sim->botMgr.bots[3].held = false;
    bh_fixture_teardown(&f);
    return 0;
}

/* ================================================================
 * 9. The think budget: 20 ms less the serial part, 6 ms for the sim and
 *    2 ms of margin, shared across the runners, never more than the
 *    whole budget and never under 1 ms.
 * ================================================================ */
static int bh_near(double a, double b) {
    double d = a - b;
    return d < 1e-9 && d > -1e-9;
}

int run_bot_host_target_ms(void) {
    UT_ASSERT(bh_near(botRunnerTargetMs(0.0, 1, 0), 20.0));
    UT_ASSERT(bh_near(botRunnerTargetMs(2.0, 1, 1), 10.0));
    UT_ASSERT(bh_near(botRunnerTargetMs(2.0, 4, 8), 5.0));
    UT_ASSERT(bh_near(botRunnerTargetMs(2.0, 8, 4), 10.0));
    UT_ASSERT(bh_near(botRunnerTargetMs(30.0, 1, 2), 0.5));
    /* The Bot Host's form: no 6 ms sim reserve. */
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.0, 0.0, 1, 0), 20.0));
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.5, 0.0, 1, 1), 17.5));
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.5, 0.0, 4, 8), 8.75));
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.5, 0.0, 8, 4), 17.5));
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(30.0, 0.0, 1, 2), 0.5));
    /* With the server's reserve it is botRunnerTargetMs. */
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(2.0,
                          BOT_RUNNER_SERVER_SIM_RESERVE_MS, 4, 8),
                      botRunnerTargetMs(2.0, 4, 8)));
    return 0;
}

/* The Bot Host inside a client: one runner less (at least 1), the client's
 * frame time as the reserve, and the moving average of both. */
int run_bot_host_embed_budget(void) {
    UT_ASSERT(botRunnerRunnersKeepOne(0) == 1);
    UT_ASSERT(botRunnerRunnersKeepOne(1) == 1);
    UT_ASSERT(botRunnerRunnersKeepOne(2) == 1);
    UT_ASSERT(botRunnerRunnersKeepOne(3) == 2);
    UT_ASSERT(botRunnerRunnersKeepOne(8) == 7);
    /* The first sample seeds the average; then 0.1 new, 0.9 old. */
    UT_ASSERT(bh_near(botRunnerEwma(0.0, 5.0), 5.0));
    UT_ASSERT(bh_near(botRunnerEwma(10.0, 0.0), 9.0));
    UT_ASSERT(bh_near(botRunnerEwma(10.0, 20.0), 11.0));
    /* 4 runners keep 3; a 3 ms client frame: (20 - 0.5 - 3 - 2) * 3 / 6. */
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.5, 3.0,
                          botRunnerRunnersKeepOne(4), 6), 7.25));
    /* One core: one runner still, the budget only smaller by the frame. */
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.5, 3.0,
                          botRunnerRunnersKeepOne(1), 1), 14.5));
    /* A client frame longer than the tick: the 1 ms floor. */
    UT_ASSERT(bh_near(botRunnerTargetMsReserve(0.5, 25.0,
                          botRunnerRunnersKeepOne(4), 3), 1.0));
    return 0;
}

/* ================================================================
 * 10. The brain sync events: CTRL_BOT_HOST_STATUS (the lobby's Bot Host
 *     row), CTRL_BOT_HOST_FILE_REQ and CTRL_BOT_HOST_SYNC keep every
 *     field, and out-of-range values are refused.
 * ================================================================ */
int run_bot_host_sync_codec(void) {
    ControlEvent in, out;
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t len = 0;
    int r;

    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_STATUS;
    in.u.botHostStatus.idx = 5;
    in.u.botHostStatus.connected = 1;
    in.u.botHostStatus.state = BOT_HOST_SYNC_SYNCING;
    in.u.botHostStatus.percent = 42;
    in.u.botHostStatus.used = 3;
    in.u.botHostStatus.slots = 6;
    in.u.botHostStatus.seats = (uint16_t)((1u << 0) | (1u << 4) | (1u << 15));
    SDL_strlcpy(in.u.botHostStatus.name, "Laptop",
                sizeof(in.u.botHostStatus.name));
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "status round trip failed (%d)", r);
    UT_ASSERT(out.u.botHostStatus.idx == 5);
    UT_ASSERT(out.u.botHostStatus.connected == 1);
    UT_ASSERT(out.u.botHostStatus.state == BOT_HOST_SYNC_SYNCING);
    UT_ASSERT(out.u.botHostStatus.percent == 42);
    UT_ASSERT(out.u.botHostStatus.used == 3);
    UT_ASSERT(out.u.botHostStatus.slots == 6);
    UT_ASSERT(out.u.botHostStatus.seats == ((1u << 0) | (1u << 4) | (1u << 15)));
    UT_ASSERT(strcmp(out.u.botHostStatus.name, "Laptop") == 0);

    /* A bad row index, state or percent is refused. */
    {
        ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_BOT_HOST_STATUS);
        ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_BOT_HOST_STATUS);
        UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
        buf[0] = BOT_HOST_STATUS_ROWS;
        UT_ASSERT(!dec(buf, len, &out));
        buf[0] = 5;
        buf[2] = BOT_HOST_SYNC_LATE + 1;
        UT_ASSERT(!dec(buf, len, &out));
        buf[2] = BOT_HOST_SYNC_SYNCING;
        buf[3] = 101;
        UT_ASSERT(!dec(buf, len, &out));
        buf[3] = 42;
        UT_ASSERT(dec(buf, len, &out));
        /* The seat bits must match the bots used: one bit too many or
         * one too few is refused. */
        buf[6] |= 0x02;
        UT_ASSERT(!dec(buf, len, &out));
        buf[6] = 0x80;
        buf[7] = 0x01;
        UT_ASSERT(!dec(buf, len, &out));
    }

    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_FILE_REQ;
    in.u.botHostFileReq.gen = 0x01020304u;
    in.u.botHostFileReq.brain = 9;
    in.u.botHostFileReq.file = 0x0405;
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "file request round trip failed (%d)", r);
    UT_ASSERT(out.u.botHostFileReq.gen == 0x01020304u);
    UT_ASSERT(out.u.botHostFileReq.brain == 9);
    UT_ASSERT(out.u.botHostFileReq.file == 0x0405);

    memset(&in, 0, sizeof(in));
    in.type = CTRL_BOT_HOST_SYNC;
    in.u.botHostSync.gen = 7;
    in.u.botHostSync.done = 2700000u;
    in.u.botHostSync.total = 18800000u;
    in.u.botHostSync.ready = 0;
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT_MSG(r == 0, "sync round trip failed (%d)", r);
    UT_ASSERT(out.u.botHostSync.gen == 7);
    UT_ASSERT(out.u.botHostSync.done == 2700000u);
    UT_ASSERT(out.u.botHostSync.total == 18800000u);
    UT_ASSERT(out.u.botHostSync.ready == 0);
    in.u.botHostSync.ready = 1;
    in.u.botHostSync.done = in.u.botHostSync.total;
    r = bh_body_roundtrip(&in, &out, NULL);
    UT_ASSERT(r == 0 && out.u.botHostSync.ready == 1);

    /* More done than total is refused. */
    in.u.botHostSync.done = in.u.botHostSync.total + 1;
    {
        ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_BOT_HOST_SYNC);
        ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_BOT_HOST_SYNC);
        if (enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK) {
            UT_ASSERT(!dec(buf, len, &out));
        }
    }
    return 0;
}

/* ================================================================
 * The placement step with one player's Bot Host connected: the bots of
 * the fixture (seats 1-4), the server and host 0.
 * ================================================================ */

static UdpServerClient bhPlaceSavedClients[5];
static uint32_t bhPlaceSavedTick;

static void bh_place_setup(BhFixture *f, uint8_t slots) {
    BotHostConn *hc = &udpServer.botHosts[0];
    BYTE b;
    serverBotHostsFree();
    serverBotHostsReset();
    bhPlaceSavedTick = udpServer.tickCount;
    for (b = 1; b <= 4; b++) bhPlaceSavedClients[b] = udpServer.clients[b];
    /* Custom code, and a host that takes full-map bots: every bot fits. */
    transportUdpServerSetBotHostCode(true);
    udpServer.botHostEnabled = true;
    udpServer.brainManifestGen = 1;
    hc->connected = true;
    hc->playerHost = true;
    hc->slots = slots;
    hc->slotOvr.override = -1;
    hc->syncReady = true;
    hc->syncGen = 1;
    hc->caps = BRAIN_PACK_CAP_FULL_MAP;
    SDL_strlcpy(hc->name, "placehost", sizeof(hc->name));
    channelMuxInit(&hc->channelMux);
    serverBotHostMachineKnownForTest(0);
    (void)f;
}

static void bh_place_teardown(void) {
    BYTE b;
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.botHostEnabled = false;
    udpServer.brainManifestGen = 0;
    transportUdpServerSetBotHostCode(false);
    for (b = 1; b <= 4; b++) udpServer.clients[b] = bhPlaceSavedClients[b];
    udpServer.tickCount = bhPlaceSavedTick;
}

/* In the lobby every seat on a host is bound (a seat is thinking there
 * only after its first input, and no input is taken outside a running
 * game). A player who lowers their host's Max bots from 4 to 1 in the
 * lobby gets 3 of its 4 bots back on the server before the game starts. */
int run_bot_host_lobby_lowered_slots_move_bound_bots(void) {
    BhFixture f;
    BotHostConn *hc = &udpServer.botHosts[0];
    int i, bound = 0, onServer = 0;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    for (b = 1; b <= 4; b++) {
        UdpServerClient *c = &udpServer.clients[b];
        memset(c, 0, sizeof(*c));
        c->connected = true;
        c->botSlot = true;
        c->controlSub = SUBSCRIBER_HANDLE_INVALID;
        udpServer.botSeats[b].state = BOT_SEAT_BOUND;
        udpServer.botSeats[b].host = 0;
    }
    /* Four slots for four bots: nothing moves. */
    for (i = 0; i < 20; i++) {
        udpServer.tickCount++;
        serverBotHostPlaceStepForTest(f.sim, (int)serverStateLobby);
    }
    for (b = 1; b <= 4; b++) {
        if (udpServer.botSeats[b].state == BOT_SEAT_BOUND) bound++;
    }
    if (bound != 4) {
        bh_place_teardown();
        bh_fixture_teardown(&f);
        UT_FAIL("a host with room for its 4 bound bots kept %d", bound);
    }
    /* Max bots lowered to 1. */
    hc->slots = 1;
    for (i = 0; i < 20; i++) {
        udpServer.tickCount++;
        serverBotHostPlaceStepForTest(f.sim, (int)serverStateLobby);
    }
    bound = 0;
    for (b = 1; b <= 4; b++) {
        if (udpServer.botSeats[b].state == BOT_SEAT_BOUND &&
            udpServer.botSeats[b].host == 0) {
            bound++;
        } else if (udpServer.botSeats[b].state == BOT_SEAT_LOCAL) {
            onServer++;
        }
    }
    bh_place_teardown();
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(bound == 1 && onServer == 3,
                  "after Max slots went to 1 in the lobby: %d bots on the "
                  "host, %d back on the server (want 1 and 3)", bound, onServer);
    return 0;
}

/* Steps the placement n ticks in the lobby; the fit builds they made. */
static unsigned bh_fit_steps(ServerSim *sim, int n) {
    unsigned before = serverBotHostFitBuilds();
    int i;
    for (i = 0; i < n; i++) {
        udpServer.tickCount++;
        serverBotHostPlaceStepForTest(sim, (int)serverStateLobby);
    }
    return serverBotHostFitBuilds() - before;
}

/* While a Bot Host is open the placement asks each tick where every bot
 * may run, and building that answer reads the brain's modes.txt. With
 * nothing changing it is built once for each bot, not once each tick. */
int run_bot_host_fit_info_kept_while_nothing_changes(void) {
    BhFixture f;
    unsigned builds;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    builds = bh_fit_steps(f.sim, 500);
    bh_place_teardown();
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(builds == 4, "4 bots over 500 ticks: %u fit builds, want 4",
                  builds);
    return 0;
}

/* With no Bot Host connected nothing is built, as before. */
int run_bot_host_fit_info_none_without_host(void) {
    BhFixture f;
    unsigned builds;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    udpServer.botHosts[0].connected = false;
    builds = bh_fit_steps(f.sim, 500);
    bh_place_teardown();
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(builds == 0, "no host: %u fit builds, want 0", builds);
    return 0;
}

/* One brain note of Bot Host 0, as it comes from the host. */
static void bh_brain_note(ServerSim *sim, uint32_t gen, int serverBrain,
                          uint8_t status, const char *name) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_BRAIN_NOTE;
    evt.u.botHostBrainNote.idx = (uint8_t)BOT_HOST_BRAIN_NOTE_IDX_SELF;
    evt.u.botHostBrainNote.status = status;
    evt.u.botHostBrainNote.serverBrain = (uint8_t)serverBrain;
    evt.u.botHostBrainNote.gen = gen;
    SDL_strlcpy(evt.u.botHostBrainNote.brain, name,
                sizeof(evt.u.botHostBrainNote.brain));
    serverBotHostControlForTest(sim, 0, &evt);
}

/* Release mode, a list of two brains with the server's default one second.
 * A host whose install differs takes the bots of the default brain with its
 * own brain, and no bot of the other brain. A note about another brain, of
 * an older list or with a name that is no brain folder's changes nothing. */
int run_bot_host_release_default_brain_only(void) {
    BhFixture f;
    BotHostConn *hc = &udpServer.botHosts[0];
    BrainSyncManifest *man = &udpServer.brainManifest;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    transportUdpServerSetBotHostCode(false);
    hc->caps = BRAIN_PACK_CAP_FULL_MAP | BRAIN_PACK_CAP_OFFICIAL_ONLY;
    man->brainCount = 2;
    SDL_strlcpy(man->brains[0].name, "Another", sizeof(man->brains[0].name));
    SDL_strlcpy(man->brains[1].name, "GoalHunter",
                sizeof(man->brains[1].name));
    serverSimSetBotBrainPath(f.sim, "brains/GoalHunter/init.lua");
    SDL_strlcpy(f.sim->botMgr.bots[1].brainPath, "brains/GoalHunter/init.lua",
                sizeof(f.sim->botMgr.bots[1].brainPath));
    SDL_strlcpy(f.sim->botMgr.bots[2].brainPath, "brains/Another/init.lua",
                sizeof(f.sim->botMgr.bots[2].brainPath));

    (void)bh_fit_steps(f.sim, 1);
    if (serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        fail = "a host that sent no note took a bot its install differs for";
        goto done;
    }
    bh_brain_note(f.sim, 1, 0, BOT_HOST_BRAIN_NOTE_MISSING, "GoalHunter");
    if (serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        fail = "a note about the other brain counted for the default brain";
        goto done;
    }
    bh_brain_note(f.sim, 2, 1, BOT_HOST_BRAIN_NOTE_DIFFERS, "GoalHunter");
    bh_brain_note(f.sim, 1, 1, BOT_HOST_BRAIN_NOTE_DIFFERS, "../GoalHunter");
    bh_brain_note(f.sim, 1, 1, BOT_HOST_BRAIN_NOTE_DIFFERS, "");
    if (hc->brainNoteHave[1]) {
        fail = "a note of another list, or with a bad name, was kept";
        goto done;
    }
    bh_brain_note(f.sim, 1, 1, BOT_HOST_BRAIN_NOTE_DIFFERS, "GoalHunter");
    if (!serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        fail = "the host's own brain did not stand in for the default brain";
        goto done;
    }
    if (serverBotHostSeatMayRunForTest(f.sim, 2, 0)) {
        fail = "the host's own brain stood in for a brain that is not the "
               "server's default";
        goto done;
    }
    hc->brainInPlace[0] = true;
    if (!serverBotHostSeatMayRunForTest(f.sim, 2, 0)) {
        fail = "a host that holds the other brain did not take its bot";
        goto done;
    }
    bh_brain_note(f.sim, 1, 1, BOT_HOST_BRAIN_NOTE_NONE, "");
    if (serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        fail = "a host with no brain installed took a bot";
    }
done:
    man->brainCount = 0;
    bh_place_teardown();
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(fail == NULL, "%s", fail != NULL ? fail : "");
    return 0;
}

/* Each input of a seat's fit info builds that seat once again at the next
 * step, and the new answer is the one used: the brain, the AI level (a
 * player's host with no full-map bots takes only a culled bot), the team,
 * the lobby mode and difficulty, a new brain file list (every seat), a seat
 * whose bot went and another took, and an init table with a token off the
 * list (a player's official-only host then is not offered the bot). */
int run_bot_host_fit_info_built_again_on_each_change(void) {
    BhFixture f;
    BotHostConn *hc = &udpServer.botHosts[0];
    ScnTable t;
    unsigned n;
    int i;
    const char *fail = NULL;
    char why[160];
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    why[0] = '\0';
    /* A player's host that takes no full-map bot: only a culled bot fits. */
    hc->caps = 0;
    f.sim->botMgr.bots[2].ai = aiNone;
    (void)bh_fit_steps(f.sim, 5);
    if (serverBotHostSeatMayRunForTest(f.sim, 2, 0)) {
        fail = "a full-map bot fits a player's host with no full-map cap";
        goto done;
    }

    /* AI level: the bot's view is culled now, and the host takes it. */
    f.sim->botMgr.bots[2].ai = aiYes;
    n = bh_fit_steps(f.sim, 1);
    if (n != 1 || !serverBotHostSeatMayRunForTest(f.sim, 2, 0)) {
        SDL_snprintf(why, sizeof(why), "AI level change: %u builds, fits %d",
                     n, (int)serverBotHostSeatMayRunForTest(f.sim, 2, 0));
        fail = why;
        goto done;
    }
    hc->caps = BRAIN_PACK_CAP_FULL_MAP;

    /* The brain. */
    SDL_strlcpy(f.sim->botMgr.bots[3].brainPath, "brains/Other/init.lua",
                sizeof(f.sim->botMgr.bots[3].brainPath));
    n = bh_fit_steps(f.sim, 1);
    if (n != 1) {
        SDL_snprintf(why, sizeof(why), "brain change: %u builds", n);
        fail = why;
        goto done;
    }

    /* The team. */
    f.sim->lobbyPlayers[3].teamNumber =
        (uint8_t)(f.sim->lobbyPlayers[3].teamNumber + 1);
    n = bh_fit_steps(f.sim, 1);
    if (n != 1) {
        SDL_snprintf(why, sizeof(why), "team change: %u builds", n);
        fail = why;
        goto done;
    }

    /* The lobby mode, then the difficulty. */
    f.sim->botConfigs[4].mode = (uint8_t)(f.sim->botConfigs[4].mode + 1);
    n = bh_fit_steps(f.sim, 1);
    if (n != 1) {
        SDL_snprintf(why, sizeof(why), "mode change: %u builds", n);
        fail = why;
        goto done;
    }
    f.sim->botConfigs[4].difficulty =
        (uint8_t)(f.sim->botConfigs[4].difficulty + 1);
    n = bh_fit_steps(f.sim, 1);
    if (n != 1) {
        SDL_snprintf(why, sizeof(why), "difficulty change: %u builds", n);
        fail = why;
        goto done;
    }

    /* A new brain file list: every seat. */
    udpServer.brainManifestGen = 2;
    hc->syncGen = 2;
    n = bh_fit_steps(f.sim, 1);
    if (n != 4) {
        SDL_snprintf(why, sizeof(why), "new manifest: %u builds, want 4", n);
        fail = why;
        goto done;
    }

    /* Seat 4's bot goes, and a different bot (another brain) takes the
     * seat. */
    f.sim->botMgr.bots[4].active = false;
    (void)bh_fit_steps(f.sim, 1);
    f.sim->botMgr.bots[4].active = true;
    SDL_strlcpy(f.sim->botMgr.bots[4].brainPath, "brains/Third/init.lua",
                sizeof(f.sim->botMgr.bots[4].brainPath));
    n = bh_fit_steps(f.sim, 1);
    if (n != 1) {
        SDL_snprintf(why, sizeof(why), "seat taken by a new bot: %u builds",
                     n);
        fail = why;
        goto done;
    }

    /* Nothing changed: no build at all. */
    n = bh_fit_steps(f.sim, 200);
    if (n != 0) {
        SDL_snprintf(why, sizeof(why), "no change over 200 ticks: %u builds",
                     n);
        fail = why;
        goto done;
    }

    /* The init table. A player's host that runs only official brains, which
     * holds seat 1's brain; only seat 1 may go to it. The server's bot
     * slots are set to 1, so the server is over its slots and the spread
     * offers a bot that fits to the host, which has room. */
    hc->caps = BRAIN_PACK_CAP_FULL_MAP | BRAIN_PACK_CAP_OFFICIAL_ONLY;
    udpServer.brainManifest.brainCount = 1;
    SDL_strlcpy(udpServer.brainManifest.brains[0].name, "GoalHunter",
                sizeof(udpServer.brainManifest.brains[0].name));
    hc->brainInPlace[0] = true;
    udpServer.brainManifestGen = 3;
    hc->syncGen = 3;
    SDL_strlcpy(f.sim->botMgr.bots[1].brainPath,
                "brains/GoalHunter/init.lua",
                sizeof(f.sim->botMgr.bots[1].brainPath));
    memset(&t, 0, sizeof(t));
    t.count = 1;
    SDL_strlcpy(t.kv[0].key, "goal", sizeof(t.kv[0].key));
    SDL_strlcpy(t.kv[0].value, "attack", sizeof(t.kv[0].value));
    f.sim->botMgr.bots[1].initTable = t;
    transportUdpServerSetBotHostSpreadEven(true);
    f.sim->serverBotSlots = 1;
    (void)bh_fit_steps(f.sim, 1);
    if (serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        fail = "a bot with a token off the list fits a player's official-only "
               "host";
        goto done;
    }
    for (i = 0; i < 20; i++) {
        (void)bh_fit_steps(f.sim, 1);
        if (udpServer.botSeats[1].state != BOT_SEAT_LOCAL) break;
    }
    if (udpServer.botSeats[1].state != BOT_SEAT_LOCAL) {
        fail = "a bot with a token off the list was offered to a player's "
               "official-only host";
        goto done;
    }
    /* The token goes: one build, the bot fits, and it is offered. */
    scnTableClear(&f.sim->botMgr.bots[1].initTable);
    n = bh_fit_steps(f.sim, 1);
    if (n != 1 || !serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        SDL_snprintf(why, sizeof(why), "init table change: %u builds, fits %d",
                     n, (int)serverBotHostSeatMayRunForTest(f.sim, 1, 0));
        fail = why;
        goto done;
    }
    for (i = 0; i < 20 && udpServer.botSeats[1].state == BOT_SEAT_LOCAL; i++) {
        (void)bh_fit_steps(f.sim, 1);
    }
    if (udpServer.botSeats[1].state != BOT_SEAT_PENDING) {
        fail = "with its init table on the list the bot was not offered to "
               "the host";
        goto done;
    }
    /* An off-list token again: one build, and the bot no longer fits. */
    f.sim->botMgr.bots[1].initTable = t;
    n = bh_fit_steps(f.sim, 1);
    if (n != 1 || serverBotHostSeatMayRunForTest(f.sim, 1, 0)) {
        SDL_snprintf(why, sizeof(why), "off-list token: %u builds, fits %d",
                     n, (int)serverBotHostSeatMayRunForTest(f.sim, 1, 0));
        fail = why;
        goto done;
    }

done:
    transportUdpServerSetBotHostSpreadEven(false);
    f.sim->serverBotSlots = -1;
    udpServer.brainManifest.brainCount = 0;
    bh_place_teardown();
    bh_fixture_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* ================================================================
 * The server's own Bot Host child is lost while the server wants it
 * (a crash, a stall, a link timeout): its bots keep their seats with no
 * brain and are never built in the server's process. They go at once to
 * another Bot Host with a free slot, or to the child when it is back,
 * however often they came back before. When the child is lost for the
 * game, the bots still held leave it; one on another host stays.
 * ================================================================ */

/* Bots 1 and 2 think on the server's child (Bot Host 0); bots 3 and 4 run
 * in-process. Every bot names GoalHunter, which the brain list holds. */
static void bh_child_setup(BhFixture *f) {
    BotHostConn *hc = &udpServer.botHosts[0];
    BrainSyncManifest *man = &udpServer.brainManifest;
    BYTE b;
    bh_place_setup(f, 4);
    hc->playerHost = false;
    hc->localChild = true;
    hc->connId = 77;
    udpServer.dsChildWanted = true;
    man->brainCount = 1;
    SDL_strlcpy(man->brains[0].name, "GoalHunter", sizeof(man->brains[0].name));
    serverSimSetBotBrainPath(f->sim, "brains/GoalHunter/init.lua");
    for (b = 1; b <= 4; b++) {
        SDL_strlcpy(f->sim->botMgr.bots[b].brainPath,
                    "brains/GoalHunter/init.lua",
                    sizeof(f->sim->botMgr.bots[b].brainPath));
        memset(&udpServer.clients[b], 0, sizeof(udpServer.clients[b]));
        udpServer.clients[b].controlSub = SUBSCRIBER_HANDLE_INVALID;
    }
    for (b = 1; b <= 2; b++) {
        (void)botManagerSetRemote(f->sim, b);
        udpServer.botSeats[b].state = BOT_SEAT_REMOTE;
        udpServer.botSeats[b].host = 0;
    }
}

static void bh_child_teardown(BhFixture *f) {
    udpServer.dsChildWanted = false;
    udpServer.brainManifest.brainCount = 0;
    bh_place_teardown();
    bh_fixture_teardown(f);
}

/* Connects Bot Host h with this many slots: the server's child or not. */
static void bh_child_host(int h, uint8_t slots, bool child) {
    BotHostConn *hc = &udpServer.botHosts[h];
    memset(hc, 0, sizeof(*hc));
    hc->connected = true;
    hc->localChild = child;
    hc->slots = slots;
    hc->slotOvr.override = -1;
    hc->syncReady = true;
    hc->syncGen = 1;
    hc->caps = BRAIN_PACK_CAP_FULL_MAP;
    hc->connId = 100u + (uint64_t)h;
    hc->lastReceivedTick = udpServer.tickCount;
    SDL_snprintf(hc->name, sizeof(hc->name), "host%d", h);
    channelMuxInit(&hc->channelMux);
    serverBotHostMachineKnownForTest(h);
}

static void bh_child_steps(ServerSim *sim, int n) {
    int i;
    for (i = 0; i < n; i++) {
        udpServer.tickCount++;
        serverBotHostPlaceStepForTest(sim, (int)serverStateRunning);
    }
}

int run_bot_host_child_lost_holds_seats(void) {
    BhFixture f;
    const char *fail = NULL;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);

    /* The child ends by itself: it is dropped, and the server still wants
     * it (a restart follows). */
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    for (b = 1; b <= 2 && fail == NULL; b++) {
        const BotContext *bot = &f.sim->botMgr.bots[b];
        if (bot->remote) {
            fail = "a bot of the lost child still counts as remote";
        } else if (!botManagerIsWaitingHost(f.sim, b) || !bot->held) {
            fail = "a bot of the lost child was not held for a Bot Host";
        } else if (bot->brain.L != NULL) {
            fail = "a bot of the lost child got a brain in the server";
        } else if (udpServer.botSeats[b].state != BOT_SEAT_LOCAL) {
            fail = "a bot of the lost child still has a seat on it";
        }
    }
    if (fail == NULL && serverBotHostServerBots(f.sim) != 2) {
        fail = "the held bots count as bots the server's process runs";
    }
    /* A round start builds no brain for them either. */
    if (fail == NULL) {
        f.sim->botMgr.bots[3].brainPath[0] = '\0';
        f.sim->botMgr.bots[4].brainPath[0] = '\0';
        botManagerOnGameStart(f.sim);
        if (!botManagerIsWaitingHost(f.sim, 1) ||
            f.sim->botMgr.bots[1].brain.L != NULL) {
            fail = "a round start built a held bot's brain in the server";
        }
    }

    /* Another Bot Host with one free slot takes one of them at once, in a
     * running game, although each came back from a host. */
    if (fail == NULL) {
        udpServer.botSeats[1].noReturn = true;
        udpServer.botSeats[2].noReturn = true;
        bh_child_host(1, 1, false);
        bh_child_steps(f.sim, 3);
        if (udpServer.botSeats[1].state != BOT_SEAT_PENDING ||
            udpServer.botSeats[1].host != 1) {
            fail = "a held bot was not offered to a Bot Host with a slot";
        } else if (udpServer.botSeats[2].state != BOT_SEAT_LOCAL) {
            fail = "a held bot was offered to a full Bot Host";
        }
    }
    /* The restarted child takes the other. */
    if (fail == NULL) {
        bh_child_host(0, 4, true);
        bh_child_steps(f.sim, 3);
        if (udpServer.botSeats[2].state != BOT_SEAT_PENDING ||
            udpServer.botSeats[2].host != 0) {
            fail = "a held bot was not offered to the restarted child";
        }
    }
    /* The child is lost for the game (past its restarts): the bot that
     * waited for it leaves the game; the one on the other host stays. */
    if (fail == NULL) {
        transportUdpServerDsChildLost(f.sim, "test: too many restarts");
        if (botManagerIsBot(f.sim, 2)) {
            fail = "a held bot stayed in the game after the child was lost "
                   "for it";
        } else if (!botManagerIsBot(f.sim, 1) ||
                   udpServer.botSeats[1].state != BOT_SEAT_PENDING) {
            fail = "a bot on another Bot Host left with the lost child";
        }
        if (!botManagerIsBot(f.sim, 2)) f.cs[2] = NULL; /* torn down */
        if (fail == NULL && (botManagerLostCount(f.sim) != 1 ||
                             botManagerLostGet(f.sim, 0)->slot != 2)) {
            fail = "the bot that left was not kept to come back";
        }
    }
    /* A waiting seat whose offer to the other host ends (refused, or never
     * connected) while the child is lost leaves the game too. */
    if (fail == NULL) {
        f.sim->botMgr.bots[1].held = true;
        f.sim->botMgr.bots[1].waitHost = true;
        udpServer.botSeats[1].state = BOT_SEAT_LOCAL;
        udpServer.botSeats[1].host = -1;
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, 1)) {
            fail = "a held bot stayed while the child is lost for the game";
        } else {
            f.cs[1] = NULL;
        }
        /* Again: the list holds each seat once. */
        serverServiceBotHosts(f.sim);
        if (fail == NULL && botManagerLostCount(f.sim) != 2) {
            fail = "the list of bots that left does not hold each once";
        }
    }
    /* The child's next start clears the lost state. */
    if (fail == NULL) {
        uint8_t secret[BOT_HOST_TICKET_LEN];
        (void)transportUdpServerDsChildBegin(f.sim, secret);
    }

    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* The bots that left come back as ordinary new seats. While the child is
 * still lost for the game they are not removed again: only a seat that
 * waits for the child leaves. */
int run_bot_host_child_lost_readd_stays(void) {
    BhFixture f;
    const char *fail = NULL;
    BYTE b;
    int i;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    transportUdpServerDsChildLost(f.sim, "test: too many restarts");
    for (b = 1; b <= 2; b++) {
        if (!f.sim->botMgr.bots[b].active) f.cs[b] = NULL; /* torn down */
    }
    if (botManagerIsBot(f.sim, 1) || botManagerIsBot(f.sim, 2) ||
        botManagerLostCount(f.sim) != 2) {
        fail = "setup: the two held bots did not leave the game";
    }
    if (fail == NULL) {
        ut_brain_stub_arm(true);
        serverSimReAddLostBots(f.sim);
        for (i = 0; i < 3; i++) serverServiceBotHosts(f.sim);
        for (b = 1; b <= 2 && fail == NULL; b++) {
            if (!botManagerIsBot(f.sim, b)) {
                fail = "a bot that came back was removed again before the "
                       "child was back";
            } else if (botManagerIsWaitingHost(f.sim, b)) {
                fail = "a bot that came back waits for the lost child";
            }
        }
        for (b = 1; b <= 2; b++) {
            if (botManagerIsBot(f.sim, b)) botManagerRemoveBot(f.sim, b);
        }
        ut_brain_stub_arm(false);
    }
    botManagerLostClear(f.sim);
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A seat the scenario owns is not one of the bots that leave and come back:
 * when the child is lost for the game it goes back to being held, as the
 * scenario takes its bots out, so the scenario's own seating at the next
 * game does not find a second copy of it. */
int run_bot_host_child_lost_scenario_seat(void) {
    BhFixture f;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    f.sim->lobbyPlayers[2].keepSeat = true;
    f.sim->lobbyPlayers[2].fielded = true;
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    transportUdpServerDsChildLost(f.sim, "test: too many restarts");
    if (botManagerLostCount(f.sim) != 1 ||
        botManagerLostGet(f.sim, 0)->slot != 1) {
        fail = "the lost list does not hold just the bot that is not the "
               "scenario's";
    } else if (!f.sim->playerConnected[2] || f.sim->lobbyPlayers[2].fielded) {
        fail = "the scenario's seat was not kept as a held seat";
    } else if (botManagerIsWaitingHost(f.sim, 2)) {
        fail = "the scenario's seat still waits for a Bot Host";
    }
    /* Torn down: bot 1 left, and the seat's runner went with the bot. */
    if (!botManagerIsBot(f.sim, 1)) f.cs[1] = NULL;
    if (!f.sim->botMgr.bots[2].active) f.cs[2] = NULL;
    botManagerLostClear(f.sim);
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A child the server no longer wants (it cannot start at all) gives its
 * bots back to the server's process, as before: they are not held. A
 * seat still held when the server gives the child up gets its brain in
 * the server's process. */
int run_bot_host_child_given_up_runs_in_process(void) {
    BhFixture f;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    /* Bot 2 is held from an earlier loss. */
    udpServer.botSeats[2].state = BOT_SEAT_LOCAL;
    udpServer.botSeats[2].host = -1;
    (void)botManagerHoldRemote(f.sim, 2);

    udpServer.dsChildWanted = false;
    transportUdpServerDsChildEnd(f.sim, "test: not wanted");
    if (botManagerIsWaitingHost(f.sim, 1) || botManagerIsRemote(f.sim, 1)) {
        fail = "a bot of a child that is not wanted was held";
    }
    udpServer.dsChildWanted = true;
    transportUdpServerDsChildGiveUp(f.sim);
    if (fail == NULL && botManagerIsWaitingHost(f.sim, 2)) {
        fail = "a held bot still waited after the child was given up";
    }
    if (fail == NULL && !botManagerIsBot(f.sim, 2)) {
        fail = "a held bot left the game when the child was given up";
    }
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A held bot seat has no brain anywhere: when its input runs dry the server
 * brakes its tank in place of repeating its last keys. */
int run_bot_host_held_seat_brakes(void) {
    BhFixture f;
    int i;
    uint8_t held;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    f.sim->botMgr.bots[3].held = true;
    f.sim->botMgr.bots[3].waitHost = true;
    /* An input stream that has run (a host sent its inputs). */
    f.sim->lastProcessedInput[3] = serverSimGetTick(f.sim) + 1u;
    f.sim->lastInputButtons[3] = INPUT_BTN_ACCEL | INPUT_BTN_LEFT;
    for (i = 0; i < 2 * STALL_ADVANCE_DRY_TICKS + 4; i++) {
        serverSimTick(f.sim);
    }
    held = f.sim->lastInputButtons[3];
    f.sim->botMgr.bots[3].held = false;
    f.sim->botMgr.bots[3].waitHost = false;
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(held == INPUT_BTN_DECEL,
                  "a held bot's tank kept keys 0x%02x (want the brake 0x%02x)",
                  (unsigned)held, (unsigned)INPUT_BTN_DECEL);
    return 0;
}

/* A lobby brain change on a seat that waits for a Bot Host builds no brain
 * in the server's process: the seat keeps the new path, and the host that
 * takes it builds that brain. */
int run_bot_host_held_seat_brain_change(void) {
    BhFixture f;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    SDL_strlcpy(f.sim->botMgr.bots[1].brainPath, "brains/Other/init.lua",
                sizeof(f.sim->botMgr.bots[1].brainPath));
    if (!botManagerIsWaitingHost(f.sim, 1)) {
        fail = "setup: the bot does not wait for a Bot Host";
    } else if (!botManagerSetBrainIdx(f.sim, 1, 0xFF)) {
        fail = "the brain change of a waiting seat was refused";
    } else if (f.sim->botMgr.bots[1].brain.L != NULL) {
        fail = "a brain change built a waiting seat's brain in the server";
    } else if (strcmp(f.sim->botMgr.bots[1].brainPath,
                      "brains/GoalHunter/init.lua") != 0) {
        fail = "the waiting seat did not keep the new brain's path";
    } else if (!botManagerIsWaitingHost(f.sim, 1)) {
        fail = "the brain change ended the seat's wait for a Bot Host";
    }
    ut_brain_stub_arm(false);
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* ================================================================
 * While the server's own child is away (dropped and not back, or lost for
 * the game) no bot gets its brain in the server's process, by any way off
 * a host: the spread does not move a bot to the server, and a bot that
 * leaves another Bot Host waits for a host with no brain. The local
 * builds are counted from the start of each case (ut_brain_stub_creates),
 * so a build that is undone at once still counts.
 * ================================================================ */

/* The server's child (Bot Host 0) is wanted and dropped, holding no bot:
 * lost for the game when lost is true. Bots 3 and 4 think on Bot Host 1,
 * which has one slot. Bots 1 and 2 run in-process and stay there. */
static void bh_away_setup(BhFixture *f, bool lost) {
    BrainSyncManifest *man = &udpServer.brainManifest;
    BotHostConn *hc = &udpServer.botHosts[0];
    BYTE b;
    bh_place_setup(f, 4);
    hc->playerHost = false;
    hc->localChild = true;
    hc->connId = 77;
    udpServer.dsChildWanted = true;
    man->brainCount = 1;
    SDL_strlcpy(man->brains[0].name, "GoalHunter", sizeof(man->brains[0].name));
    serverSimSetBotBrainPath(f->sim, "brains/GoalHunter/init.lua");
    for (b = 1; b <= 4; b++) {
        SDL_strlcpy(f->sim->botMgr.bots[b].brainPath,
                    "brains/GoalHunter/init.lua",
                    sizeof(f->sim->botMgr.bots[b].brainPath));
        memset(&udpServer.clients[b], 0, sizeof(udpServer.clients[b]));
        udpServer.clients[b].controlSub = SUBSCRIBER_HANDLE_INVALID;
        /* A build counts to the bot's own slot (ut_brain_stub_creates). */
        f->sim->botMgr.bots[b].playerNum = b;
        /* Bots 1 and 2 are no part of these cases. */
        if (b <= 2) udpServer.botSeats[b].noReturn = true;
    }
    if (lost) {
        transportUdpServerDsChildLost(f->sim, "test: too many restarts");
    } else {
        transportUdpServerDsChildEnd(f->sim, "test: the child crashed");
    }
    bh_child_host(1, 1, false);
    for (b = 3; b <= 4; b++) {
        (void)botManagerSetRemote(f->sim, b);
        udpServer.botSeats[b].state = BOT_SEAT_REMOTE;
        udpServer.botSeats[b].host = 1;
    }
    ut_brain_stub_arm(true);
}

static void bh_away_teardown(BhFixture *f) {
    BYTE b;
    for (b = 1; b <= 4; b++) {
        if (f->sim->botMgr.bots[b].cs == NULL) f->cs[b] = NULL;
    }
    ut_brain_stub_arm(false);
    bh_child_teardown(f);
}

/* Bot b got no brain in the server's process since the case began. */
static bool bh_no_local_build(BYTE b) {
    return ut_brain_stub_creates(b) == 0;
}

/* The spread: Bot Host 1 is over its one slot and no other host has room.
 * With the child away the server is no target, in a running game past the
 * move wait and in the lobby, while the child is dropped and while it is
 * lost for the game: Bot Host 1 keeps both bots. */
int run_bot_host_child_away_spread_no_server(void) {
    const char *fail = NULL;
    int lost, lobby, i;
    BYTE b;
    for (lost = 0; lost < 2 && fail == NULL; lost++) {
        for (lobby = 0; lobby < 2 && fail == NULL; lobby++) {
            BhFixture f;
            if (bh_fixture_setup(&f) != 0) {
                bh_fixture_teardown(&f);
                return 1;
            }
            bh_away_setup(&f, lost != 0);
            for (i = 0; i < 400; i++) {
                udpServer.tickCount++;
                serverBotHostPlaceStepForTest(
                    f.sim, lobby ? (int)serverStateLobby
                                 : (int)serverStateRunning);
            }
            for (b = 3; b <= 4 && fail == NULL; b++) {
                if (!bh_no_local_build(b)) {
                    fail = lobby ? "the lobby's spread built a bot's brain in "
                                   "the server while its child was away"
                                 : "the spread built a bot's brain in the "
                                   "server while its child was away";
                } else if (udpServer.botSeats[b].state == BOT_SEAT_LOCAL ||
                           udpServer.botSeats[b].host != 1) {
                    /* Not even to wait there: the full host keeps it. */
                    fail = "the spread moved a bot to the server while its "
                           "child was away";
                }
            }
            bh_away_teardown(&f);
        }
    }
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A move from Bot Host 1 (over its slot) to Bot Host 2 while the child is
 * away: the bot waits with no brain until Bot Host 2 sends its first input,
 * and still waits with no brain when that offer times out. */
int run_bot_host_child_away_move_holds(void) {
    BhFixture f;
    const char *fail = NULL;
    int i, m = -1;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_away_setup(&f, false);
    bh_child_host(2, 4, false);
    for (b = 3; b <= 4; b++) {
        udpServer.clients[b].connected = true;
        udpServer.clients[b].botSlot = true;
    }
    for (i = 0; i < 400 && m < 0; i++) {
        udpServer.tickCount++;
        serverBotHostPlaceStepForTest(f.sim, (int)serverStateRunning);
        for (b = 3; b <= 4; b++) {
            if (udpServer.botSeats[b].state == BOT_SEAT_PENDING &&
                udpServer.botSeats[b].host == 2) {
                m = b;
            }
        }
    }
    if (m < 0) {
        fail = "setup: no bot moved from the full Bot Host to the other";
    } else if (!bh_no_local_build((BYTE)m)) {
        fail = "a move between two Bot Hosts built the brain in the server "
               "while its child was away";
    } else if (!botManagerIsWaitingHost(f.sim, (BYTE)m) ||
               !botManagerIsHeld(f.sim, (BYTE)m)) {
        fail = "a bot on its way between two Bot Hosts does not wait with "
               "its tank braking";
    }
    /* The offer times out. */
    if (fail == NULL) {
        BotHostSeat *seat = &udpServer.botSeats[m];
        seat->sinceTick = udpServer.tickCount - 10u * BOT_HOST_PENDING_TICKS;
        seat->sinceMs = SDL_GetTicks() - 10u * BOT_HOST_PENDING_MS;
        for (i = 0; i < MAX_BOT_HOSTS; i++) {
            udpServer.botHosts[i].lastReceivedTick = udpServer.tickCount;
        }
        udpServer.botHostEnabled = false;   /* no new offer in this pass */
        serverServiceBotHosts(f.sim);
        udpServer.botHostEnabled = true;
        if (seat->state != BOT_SEAT_LOCAL) {
            fail = "setup: the offer did not time out";
        } else if (!bh_no_local_build((BYTE)m)) {
            fail = "a timed-out offer built the brain in the server while "
                   "its child was away";
        } else if (!botManagerIsWaitingHost(f.sim, (BYTE)m)) {
            fail = "a bot whose offer timed out does not wait for a Bot Host";
        }
    }
    /* Offered again, and Bot Host 2 takes it this time. */
    if (fail == NULL) {
        for (i = 0; i < 5; i++) {
            udpServer.tickCount++;
            serverBotHostPlaceStepForTest(f.sim, (int)serverStateRunning);
        }
        if (udpServer.botSeats[m].state != BOT_SEAT_PENDING) {
            fail = "a waiting bot was not offered again";
        } else {
            udpServer.botSeats[m].state = BOT_SEAT_BOUND;
            if (!serverBotSlotOnInput(f.sim, m) ||
                !botManagerIsRemote(f.sim, (BYTE)m)) {
                fail = "the bot did not think on the new Bot Host";
            } else if (!bh_no_local_build((BYTE)m)) {
                fail = "a bot built a brain in the server on its way to a "
                       "Bot Host";
            }
        }
    }
    bh_away_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Bot Host 1 leaves (it times out) while bot 3 thinks there, and bot 4's
 * own connection to Bot Host 2 ends. While the child is away each waits
 * with no brain; while it is lost for the game each leaves the game. */
int run_bot_host_child_away_drop_holds(void) {
    const char *fail = NULL;
    int lost, i;
    BYTE b;
    for (lost = 0; lost < 2 && fail == NULL; lost++) {
        BhFixture f;
        if (bh_fixture_setup(&f) != 0) {
            bh_fixture_teardown(&f);
            return 1;
        }
        bh_away_setup(&f, lost != 0);
        bh_child_host(2, 4, false);
        udpServer.botSeats[4].host = 2;
        for (b = 3; b <= 4; b++) {
            udpServer.clients[b].connected = true;
            udpServer.clients[b].botSlot = true;
        }
        udpServer.botHosts[1].lastReceivedTick = 0;
        udpServer.tickCount += 1000;
        udpServer.botHosts[2].lastReceivedTick = udpServer.tickCount;
        udpServer.clients[4].connected = false;
        udpServer.botHostEnabled = false;   /* no new offer */
        for (i = 0; i < 2; i++) serverServiceBotHosts(f.sim);
        udpServer.botHostEnabled = true;
        for (b = 3; b <= 4 && fail == NULL; b++) {
            if (!bh_no_local_build(b)) {
                fail = b == 3 ? "a bot whose Bot Host left got its brain in "
                                "the server while its child was away"
                              : "a bot whose connection ended got its brain "
                                "in the server while its child was away";
            } else if (lost && botManagerIsBot(f.sim, b)) {
                fail = "a bot that left its Bot Host stayed in the game while "
                       "the child is lost for it";
            } else if (!lost && !botManagerIsWaitingHost(f.sim, b)) {
                fail = "a bot that left its Bot Host does not wait for one "
                       "while the child is away";
            }
        }
        if (lost) botManagerLostClear(f.sim);
        bh_away_teardown(&f);
    }
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A scenario takes a bot on Bot Host 1 off the field while the child is
 * away: no brain is built in the server for its park. */
int run_bot_host_child_away_scenario_park(void) {
    BhFixture f;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_away_setup(&f, false);
    serverBotHostHooksForTest(f.sim);
    botManagerRemoveBotKeepSeat(f.sim, 3);
    if (!bh_no_local_build(3)) {
        fail = "a scenario's park built the brain of a bot on a Bot Host in "
               "the server while its child was away";
    } else if (botManagerIsRemote(f.sim, 3)) {
        fail = "the parked seat still counts as on a Bot Host";
    }
    bh_away_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Not wider than that: with the child linked and holding the brain files,
 * and with no child at all (-bots-in-process), a bot whose connection
 * ends gets its brain in the server's process as before. */
int run_bot_host_child_back_fallback_builds(void) {
    const char *fail = NULL;
    int pass;
    for (pass = 0; pass < 2 && fail == NULL; pass++) {
        BhFixture f;
        if (bh_fixture_setup(&f) != 0) {
            bh_fixture_teardown(&f);
            return 1;
        }
        bh_away_setup(&f, false);
        if (pass == 0) {
            bh_child_host(0, 4, true);   /* the child is back */
        } else {
            udpServer.dsChildWanted = false;   /* no child is wanted */
        }
        udpServer.clients[3].connected = false;
        udpServer.clients[4].connected = true;
        udpServer.clients[4].botSlot = true;
        udpServer.botHostEnabled = false;
        serverServiceBotHosts(f.sim);
        udpServer.botHostEnabled = true;
        if (ut_brain_stub_creates(3) != 1 ||
            botManagerIsWaitingHost(f.sim, 3)) {
            fail = pass == 0 ? "with the child back, a bot whose connection "
                               "ended did not get its brain in the server"
                             : "with no child, a bot whose connection ended "
                               "did not get its brain in the server";
        }
        bh_away_teardown(&f);
    }
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Recovery offers a waiting bot to a Bot Host only as the spread would: not
 * past the host's live limit (here 2 of the 8 slots it offers), and not
 * while its free CPU check keeps it closed. Once it is open with room, the
 * waiting bot goes. */
int run_bot_host_held_seat_live_limit(void) {
    BhFixture f;
    const char *fail = NULL;
    BotHostConn *hc;
    int i;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    bh_child_host(1, 8, false);
    hc = &udpServer.botHosts[1];
    hc->limHave = true;
    hc->limStart = 2;
    hc->limReserve = BOT_HOST_LIMIT_NONE;
    for (i = 3; i <= 4; i++) {
        (void)botManagerSetRemote(f.sim, (BYTE)i);
        udpServer.botSeats[i].state = BOT_SEAT_REMOTE;
        udpServer.botSeats[i].host = 1;
    }
    bh_child_steps(f.sim, 3);
    if (udpServer.botSeats[1].state != BOT_SEAT_LOCAL ||
        udpServer.botSeats[2].state != BOT_SEAT_LOCAL) {
        fail = "a waiting bot was offered to a Bot Host at its live limit";
    }
    /* Spare slots, but its free CPU check keeps it closed: a fresh free
     * CPU reading and no reading with its bot yet. */
    if (fail == NULL) {
        hc->limHave = false;
        hc->slots = 4;
        f.sim->botMgr.bots[4].remote = false;
        udpServer.botSeats[4].state = BOT_SEAT_LOCAL;
        udpServer.botSeats[4].host = -1;
        udpServer.botSeats[4].noReturn = true;
        for (i = 0; i < 3; i++) {
            hc->cpuFree = 50;
            hc->cpuFreeTick = udpServer.tickCount + 1;
            bh_child_steps(f.sim, 1);
        }
        if (udpServer.botSeats[1].state != BOT_SEAT_LOCAL ||
            udpServer.botSeats[2].state != BOT_SEAT_LOCAL) {
            fail = "a waiting bot was offered to a Bot Host its free CPU "
                   "check keeps closed";
        }
    }
    /* Open with room: a waiting bot goes. */
    if (fail == NULL) {
        hc->cpuFree = 0xFF;
        bh_child_steps(f.sim, 3);
        if (udpServer.botSeats[1].state != BOT_SEAT_PENDING ||
            udpServer.botSeats[1].host != 1) {
            fail = "a waiting bot was not offered to an open Bot Host with "
                   "room";
        }
    }
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A bot that waits BOT_WAIT_HOST_MAX_MS for a Bot Host in a running game
 * leaves it, to come back at the next game. A game pause and a pause of
 * the AI players do not count. */
int run_bot_host_wait_host_time_limit(void) {
    BhFixture f;
    const char *fail = NULL;
    uint32_t i;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    /* Bots 3 and 4 think elsewhere: this test ticks no brain. The fixture
     * made its bots active by hand, so the count the tick looks at is set
     * here. */
    f.sim->botMgr.bots[3].remote = true;
    f.sim->botMgr.bots[4].remote = true;
    f.sim->botMgr.numBots = 4;
    for (i = 0; i + 1 < BOT_WAIT_HOST_MAX_FRAMES; i++) {
        (void)serverSimLocalTick(f.sim, i, NULL, NULL);
    }
    (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, true,
                                  SIM_PAUSE_WHO_NONE);
    for (i = 0; i < 10; i++) (void)serverSimLocalTick(f.sim, i, NULL, NULL);
    (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, false,
                                  SIM_PAUSE_WHO_NONE);
    (void)serverSimSetManualPause(f.sim, SIM_PAUSE_BOTS, true,
                                  SIM_PAUSE_WHO_NONE);
    for (i = 0; i < 10; i++) (void)serverSimLocalTick(f.sim, i, NULL, NULL);
    (void)serverSimSetManualPause(f.sim, SIM_PAUSE_BOTS, false,
                                  SIM_PAUSE_WHO_NONE);
    serverServiceBotHosts(f.sim);
    if (!botManagerIsWaitingHost(f.sim, 1) ||
        !botManagerIsWaitingHost(f.sim, 2)) {
        fail = "a bot left before it had waited the whole time in a running "
               "game";
    }
    if (fail == NULL) {
        (void)serverSimLocalTick(f.sim, i, NULL, NULL);
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, 1) || botManagerIsBot(f.sim, 2)) {
            fail = "a bot that waited the whole time for a Bot Host stayed "
                   "in the game";
        } else if (botManagerLostCount(f.sim) != 2) {
            fail = "the bots that waited too long were not kept to come "
                   "back at the next game";
        }
    }
    for (b = 1; b <= 2; b++) {
        if (!f.sim->botMgr.bots[b].active) f.cs[b] = NULL; /* torn down */
    }
    f.sim->botMgr.bots[3].remote = false;
    f.sim->botMgr.bots[4].remote = false;
    f.sim->botMgr.numBots = 0;
    botManagerLostClear(f.sim);
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

static void bh_noop_deliver(void *ctx, const struct ControlEvent *evt) {
    (void)ctx;
    (void)evt;
}

/* A bot's connection that cannot be registered on the control bus is
 * refused before the accept goes out, and the bot stays on the server:
 * the client slot is free again and the seat is back in-process. */
int run_bot_host_bind_refused_when_subscribers_full(void) {
    BhFixture f;
    BotHostConn *hc = &udpServer.botHosts[0];
    SubscriberHandle held[SUBSCRIBER_SLOT_COUNT + 1];
    uint8_t token[JOIN_BOT_SLOT_TOKEN_LEN];
    BoloAddr from;
    int n = 0, i;
    bool connected, botSlot;
    uint8_t state;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    UT_ASSERT(boloAddrParse("127.0.0.1:27500", 1, &from));
    hc->addr = from;
    memset(&udpServer.clients[2], 0, sizeof(udpServer.clients[2]));
    udpServer.clients[2].controlSub = SUBSCRIBER_HANDLE_INVALID;
    for (i = 0; i < JOIN_BOT_SLOT_TOKEN_LEN; i++) token[i] = (uint8_t)(i + 1);
    udpServer.botSeats[2].state = BOT_SEAT_PENDING;
    udpServer.botSeats[2].host = 0;
    memcpy(udpServer.botSeats[2].token, token, sizeof(token));
    while (n < (int)(sizeof(held) / sizeof(held[0]))) {
        SubscriberHandle hh =
            serverSimRegisterSubscriber(f.sim, bh_noop_deliver, NULL);
        if (hh == SUBSCRIBER_HANDLE_INVALID) break;
        held[n++] = hh;
    }

    serverBindBotSlot(f.sim, &from, token, (int)sizeof(token), 0);
    connected = udpServer.clients[2].connected;
    botSlot = udpServer.clients[2].botSlot;
    state = udpServer.botSeats[2].state;

    for (i = 0; i < n; i++) serverSimUnregisterSubscriber(f.sim, held[i]);
    udpServer.clients[2].connected = false;
    udpServer.clients[2].botSlot = false;
    bh_place_teardown();
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(!connected && !botSlot,
                  "a bot connection with no control subscription was "
                  "accepted (connected=%d botSlot=%d)", (int)connected,
                  (int)botSlot);
    UT_ASSERT_MSG(state == BOT_SEAT_LOCAL,
                  "the refused bot's seat is in state %d, not back on the "
                  "server", (int)state);
    return 0;
}

/* The server and its own child Bot Host are one place for the server's
 * slot floor: with every bot on the child and no other host, Server max
 * bots may not go below the bots. */
int run_bot_host_floor_counts_child_with_server(void) {
    BhFixture f;
    BotHostConn *hc = &udpServer.botHosts[0];
    int floor, bots;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 8);
    hc->playerHost = false;
    hc->localChild = true;
    for (b = 1; b <= 4; b++) {
        udpServer.botSeats[b].state = BOT_SEAT_BOUND;
        udpServer.botSeats[b].host = 0;
    }
    serverBotHostUpdateFloorsForTest(f.sim);
    floor = serverSimGetServerBotSlotsFloor(f.sim);
    bots = f.sim->serverBotSlotsBots;
    bh_place_teardown();
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(floor == 4 && bots == 4,
                  "4 bots on the server's child and no other host: the "
                  "server's floor is %d with %d bots (want 4 and 4)", floor,
                  bots);
    return 0;
}

/* ================================================================
 * -bothostsonly: the server never runs bots itself. A bot with no Bot Host
 * waits with no brain (the waiting state of a lost child's bots), and in a
 * running game one that no host takes within -bothostsonly-wait is dropped.
 * ================================================================ */

/* Turns -bothostsonly off: the transport's and the bot manager's switches,
 * the wait back to its default, and the brain stub back to failing. */
static void nlbOptionOff(void) {
    transportUdpServerSetNoLocalBots(false);
    botManagerSetNoLocalBrains(false);
    botManagerSetNoLocalWaitMs(BOT_NO_LOCAL_WAIT_DEFAULT_MS);
    ut_brain_stub_arm(false);
}

/* Bots 1 and 2 wait for a Bot Host; bots 3 and 4 think elsewhere (remote).
 * No Bot Host is connected. waitMs: -bothostsonly-wait. The brain stub is
 * on, so a build on the server would be counted. */
static void bh_nl_setup(BhFixture *f, uint32_t waitMs) {
    BrainSyncManifest *man = &udpServer.brainManifest;
    BYTE b;
    bh_place_setup(f, 4);
    memset(&udpServer.botHosts[0], 0, sizeof(udpServer.botHosts[0]));
    man->brainCount = 1;
    SDL_strlcpy(man->brains[0].name, "GoalHunter", sizeof(man->brains[0].name));
    serverSimSetBotBrainPath(f->sim, "brains/GoalHunter/init.lua");
    for (b = 1; b <= 4; b++) {
        BotContext *bot = &f->sim->botMgr.bots[b];
        SDL_strlcpy(bot->brainPath, "brains/GoalHunter/init.lua",
                    sizeof(bot->brainPath));
        bot->playerNum = b;
        memset(&udpServer.clients[b], 0, sizeof(udpServer.clients[b]));
        udpServer.clients[b].controlSub = SUBSCRIBER_HANDLE_INVALID;
        if (b <= 2) {
            bot->held = true;
            bot->waitHost = true;
            bot->waitHostFrames = 0;
        } else {
            bot->remote = true;
        }
    }
    f->sim->botMgr.numBots = 4;
    transportUdpServerSetNoLocalBots(true);
    botManagerSetNoLocalBrains(true);
    botManagerSetNoLocalWaitMs(waitMs);
    ut_brain_stub_arm(true);
}

static void bh_nl_teardown(BhFixture *f) {
    BYTE b;
    transportUdpServerSetNoLocalBots(false);
    botManagerSetNoLocalBrains(false);
    botManagerSetNoLocalWaitMs(BOT_NO_LOCAL_WAIT_DEFAULT_MS);
    for (b = 1; b <= 4; b++) {
        BotContext *bot = &f->sim->botMgr.bots[b];
        if (!bot->active) {
            f->cs[b] = NULL;   /* torn down with the bot */
            continue;
        }
        bot->held = false;
        bot->waitHost = false;
    }
    f->sim->botMgr.numBots = 0;
    botManagerLostClear(f->sim);
    ut_brain_stub_arm(false);
    udpServer.brainManifest.brainCount = 0;
    serverSimSetBotBrainPath(f->sim, "");
    bh_child_teardown(f);
}

/* One frame of a running game, as the server's tick runs it. */
static void bh_nl_frames(ServerSim *sim, uint32_t n) {
    uint32_t i;
    for (i = 0; i < n; i++) (void)serverSimLocalTick(sim, i, NULL, NULL);
}

/* A waiting bot is dropped once it has waited -bothostsonly-wait (10 s here)
 * of running, unpaused game: not one frame before. A game pause and a pause
 * of the AI players do not count, the lobby has no limit, and a host that
 * takes the bot ends its wait: when it comes back its time starts again.
 * The bot leaves as a lobby Remove does: it is not kept to come back. */
static int nlb_wait_drop_body(void) {
    BhFixture f;
    const char *fail = NULL;
    const uint32_t frames = 10000u / (uint32_t)(GAME_TICK_LENGTH * 2);
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 10000u);

    /* The lobby: no limit, however long. */
    f.sim->state = serverStateLobby;
    f.sim->botMgr.bots[1].waitHostFrames = frames * 10u;
    serverServiceBotHosts(f.sim);
    if (!botManagerIsWaitingHost(f.sim, 1)) {
        fail = "a waiting bot was dropped in the lobby";
    }
    f.sim->state = serverStateRunning;
    f.sim->botMgr.bots[1].waitHostFrames = 0;

    if (fail == NULL) {
        bh_nl_frames(f.sim, frames / 2u);
        /* Bot 2 is taken by a Bot Host, and comes back: it waits again from
         * now. */
        if (!botManagerSetRemote(f.sim, 2) ||
            botManagerIsWaitingHost(f.sim, 2)) {
            fail = "setup: a host could not take bot 2";
        } else if (!botManagerHoldRemote(f.sim, 2)) {
            fail = "setup: bot 2 could not come back to wait";
        }
    }
    if (fail == NULL) {
        bh_nl_frames(f.sim, frames - 1u - frames / 2u);
        (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_NONE);
        bh_nl_frames(f.sim, 10);
        serverServiceBotHosts(f.sim);
        if (!botManagerIsWaitingHost(f.sim, 1)) {
            fail = "a waiting bot was dropped while the game was paused";
        }
        (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_NONE);
        (void)serverSimSetManualPause(f.sim, SIM_PAUSE_BOTS, true,
                                      SIM_PAUSE_WHO_NONE);
        bh_nl_frames(f.sim, 10);
        serverServiceBotHosts(f.sim);
        if (fail == NULL && !botManagerIsWaitingHost(f.sim, 1)) {
            fail = "a waiting bot was dropped while the AI players were "
                   "paused";
        }
        (void)serverSimSetManualPause(f.sim, SIM_PAUSE_BOTS, false,
                                      SIM_PAUSE_WHO_NONE);
        serverServiceBotHosts(f.sim);
        if (fail == NULL && !botManagerIsWaitingHost(f.sim, 1)) {
            fail = "a waiting bot was dropped a frame before its time";
        }
    }
    /* Its last frame: dropped. Bot 2 waits on. */
    if (fail == NULL) {
        bh_nl_frames(f.sim, 1);
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, 1) || f.sim->playerConnected[1]) {
            fail = "a bot that waited its whole time for a Bot Host stayed "
                   "in the game";
        } else if (botManagerLostCount(f.sim) != 0) {
            fail = "a dropped bot was kept to come back at the next game";
        } else if (!botManagerIsWaitingHost(f.sim, 2)) {
            fail = "the bot a host took and gave back was dropped on the "
                   "time it had waited before";
        } else if (ut_brain_stub_creates(1) != 0 ||
                   ut_brain_stub_creates(2) != 0) {
            fail = "a waiting bot got a brain on the server";
        }
    }
    /* Bot 2's own time runs out later. */
    if (fail == NULL) {
        bh_nl_frames(f.sim, frames);
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, 2)) {
            fail = "the bot a host gave back was not dropped after its own "
                   "wait";
        }
    }
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* -bothostsonly-wait 0: a waiting bot goes at the first service of a running
 * game that is not paused; never in the lobby or a pause. */
static int nlb_wait_zero_body(void) {
    BhFixture f;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 0u);
    f.sim->state = serverStateLobby;
    serverServiceBotHosts(f.sim);
    if (!botManagerIsWaitingHost(f.sim, 1)) {
        fail = "with -bothostsonly-wait 0 a bot was dropped in the lobby";
    }
    f.sim->state = serverStateRunning;
    if (fail == NULL) {
        (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_NONE);
        serverServiceBotHosts(f.sim);
        if (!botManagerIsWaitingHost(f.sim, 1)) {
            fail = "with -bothostsonly-wait 0 a bot was dropped in a paused "
                   "game";
        }
        (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_NONE);
    }
    if (fail == NULL) {
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, 1) || botManagerIsBot(f.sim, 2)) {
            fail = "with -bothostsonly-wait 0 a waiting bot was not dropped "
                   "at once in a running game";
        }
    }
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A bot that has never had a Bot Host (from -bots, a scenario, or a lobby
 * Add Bot whose room went) is added waiting, with no brain. Time it spent
 * before the game does not count: its wait starts at the game start. */
static int nlb_game_start_never_placed_body(void) {
    BhFixture f;
    const char *fail = NULL;
    const uint32_t frames = 10000u / (uint32_t)(GAME_TICK_LENGTH * 2);
    const BYTE seat = 6;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 10000u);
    /* The fixture's bots are no part of this case. */
    for (b = 1; b <= 4; b++) {
        f.sim->botMgr.bots[b].brainPath[0] = '\0';
        f.sim->botMgr.bots[b].held = false;
        f.sim->botMgr.bots[b].waitHost = false;
        f.sim->botMgr.bots[b].remote = true;
    }
    if (!botManagerAddBot(f.sim, seat, "brains/GoalHunter/init.lua", "Never",
                          aiYes, gameOpen, false, 0, NULL)) {
        fail = "setup: the bot could not be added";
    } else if (!botManagerIsWaitingHost(f.sim, seat) ||
               ut_brain_stub_creates(seat) != 0) {
        fail = "a bot added with -bothostsonly got a brain on the server";
    }
    if (fail == NULL) {
        /* It waited before the game (a running game's frames, say the last
         * game's): the game start begins its wait again. */
        f.sim->botMgr.bots[seat].waitHostFrames = frames + 50u;
        botManagerOnGameStart(f.sim);
        serverServiceBotHosts(f.sim);
        if (!botManagerIsWaitingHost(f.sim, seat)) {
            fail = "a bot waiting at the game start was dropped on time "
                   "from before the game";
        } else if (ut_brain_stub_creates(seat) != 0) {
            fail = "the game start built a waiting bot's brain";
        }
    }
    if (fail == NULL) {
        bh_nl_frames(f.sim, frames - 1u);
        serverServiceBotHosts(f.sim);
        if (!botManagerIsWaitingHost(f.sim, seat)) {
            fail = "a never-placed bot was dropped before its time";
        }
    }
    if (fail == NULL) {
        bh_nl_frames(f.sim, 1);
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, seat)) {
            fail = "a never-placed bot was not dropped after its wait";
        }
    }
    if (botManagerIsBot(f.sim, seat)) botManagerRemoveBot(f.sim, seat);
    for (b = 1; b <= 4; b++) f.sim->botMgr.bots[b].remote = false;
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* The server's slot floor with -bothostsonly: the server runs no bot and its
 * Server max bots is 0, so the bots waiting for a Bot Host are no bots of
 * the server's and its floor stays 0 with a full Bot Host. The same waiting
 * bots count as the server's when its child is away without the option. */
static int nlb_floor_body(void) {
    const char *fail = NULL;
    int pass;
    for (pass = 0; pass < 2 && fail == NULL; pass++) {
        BhFixture f;
        int floor, bots;
        BYTE b;
        if (bh_fixture_setup(&f) != 0) {
            bh_fixture_teardown(&f);
            return 1;
        }
        bh_nl_setup(&f, 30000u);
        if (pass == 1) {
            /* Without the option: the server's child is away, and its
             * bots wait the same way. */
            transportUdpServerSetNoLocalBots(false);
            botManagerSetNoLocalBrains(false);
            udpServer.dsChildWanted = true;
            transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
            serverSimSetServerBotSlots(f.sim, 0);
        }
        /* Bot Host 1 runs bots 3 and 4 and has no slot to spare. */
        bh_child_host(1, 2, false);
        for (b = 3; b <= 4; b++) {
            udpServer.botSeats[b].state = BOT_SEAT_BOUND;
            udpServer.botSeats[b].host = 1;
        }
        serverBotHostUpdateFloorsForTest(f.sim);
        floor = serverSimGetServerBotSlotsFloor(f.sim);
        bots = f.sim->serverBotSlotsBots;
        if (pass == 0 && (floor != 0 || bots != 0)) {
            fail = "with -bothostsonly the waiting bots raised the server's "
                   "slot floor";
        } else if (pass == 1 && (floor != 2 || bots != 2)) {
            fail = "without the option the bots waiting for the lost child "
                   "do not count as the server's";
        }
        if (fail == NULL && pass == 0 &&
            transportUdpServerNoLocalBotsRoom(f.sim, 0) != 0) {
            fail = "a full Bot Host counted as room";
        }
        udpServer.dsChildWanted = false;
        bh_nl_teardown(&f);
    }
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A bot connection that cannot be registered for the control events is
 * refused. With -bothostsonly the bot waits for a Bot Host (it does not
 * leave the game, and gets no brain on the server), and it is not offered
 * again for a few seconds. */
static int nlb_bind_refused_waits_body(void) {
    BhFixture f;
    BotHostConn *hc;
    SubscriberHandle held[SUBSCRIBER_SLOT_COUNT + 1];
    uint8_t token[JOIN_BOT_SLOT_TOKEN_LEN];
    BoloAddr from;
    const char *fail = NULL;
    int n = 0, i;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 30000u);
    bh_child_host(0, 4, false);
    hc = &udpServer.botHosts[0];
    UT_ASSERT(boloAddrParse("127.0.0.1:27500", 1, &from));
    hc->addr = from;
    for (i = 0; i < JOIN_BOT_SLOT_TOKEN_LEN; i++) token[i] = (uint8_t)(i + 1);
    udpServer.botSeats[2].state = BOT_SEAT_PENDING;
    udpServer.botSeats[2].host = 0;
    memcpy(udpServer.botSeats[2].token, token, sizeof(token));
    while (n < (int)(sizeof(held) / sizeof(held[0]))) {
        SubscriberHandle hh =
            serverSimRegisterSubscriber(f.sim, bh_noop_deliver, NULL);
        if (hh == SUBSCRIBER_HANDLE_INVALID) break;
        held[n++] = hh;
    }
    serverBindBotSlot(f.sim, &from, token, (int)sizeof(token), 0);
    for (i = 0; i < n; i++) serverSimUnregisterSubscriber(f.sim, held[i]);

    if (udpServer.clients[2].connected ||
        udpServer.botSeats[2].state != BOT_SEAT_LOCAL) {
        fail = "setup: the bot connection was not refused";
    } else if (!botManagerIsBot(f.sim, 2) || botManagerLostCount(f.sim) != 0) {
        fail = "with -bothostsonly a refused bot connection took the bot out "
               "of the game";
    } else if (!botManagerIsWaitingHost(f.sim, 2) ||
               ut_brain_stub_creates(2) != 0) {
        fail = "with -bothostsonly a refused bot connection does not wait "
               "for a Bot Host";
    }
    /* Not offered again at once; offered once its few seconds are up. In
     * the lobby, which fills a host up to its slots with no CPU reading. */
    if (fail == NULL) {
        for (i = 0; i < 5; i++) {
            udpServer.tickCount++;
            serverBotHostPlaceStepForTest(f.sim, (int)serverStateLobby);
        }
        if (udpServer.botSeats[2].state != BOT_SEAT_LOCAL) {
            fail = "a refused bot was offered again at once";
        }
    }
    if (fail == NULL) {
        udpServer.tickCount += 300;
        udpServer.botHosts[0].lastReceivedTick = udpServer.tickCount;
        for (i = 0; i < 5; i++) {
            udpServer.tickCount++;
            serverBotHostPlaceStepForTest(f.sim, (int)serverStateLobby);
        }
        if (udpServer.botSeats[2].state != BOT_SEAT_PENDING ||
            udpServer.botSeats[2].host != 0) {
            fail = "the refused bot was not offered again after the wait";
        }
    }
    udpServer.clients[2].connected = false;
    udpServer.clients[2].botSlot = false;
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* With -bothostsonly a bot that leaves its Bot Host by any way waits with no
 * brain: the host times out, the bot's own connection ends, the host offers
 * 0 slots. The spread moves no bot from a full host to the server. A host
 * that joins with room takes a waiting bot. */
static int nlb_host_leaves_waits_body(void) {
    BhFixture f;
    const char *fail = NULL;
    int i;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 30000u);
    /* Bots 1 and 2 are on Bot Host 1 (one slot: over it), 3 and 4 on Bot
     * Host 2. */
    bh_child_host(1, 1, false);
    bh_child_host(2, 4, false);
    for (b = 1; b <= 4; b++) {
        BotContext *bot = &f.sim->botMgr.bots[b];
        bot->held = false;
        bot->waitHost = false;
        bot->remote = false;
        (void)botManagerSetRemote(f.sim, b);
        udpServer.botSeats[b].state = BOT_SEAT_REMOTE;
        udpServer.botSeats[b].host = b <= 2 ? 1 : 2;
        udpServer.clients[b].connected = true;
        udpServer.clients[b].botSlot = true;
    }
    /* The spread, lobby and running: Bot Host 1 keeps both. */
    for (i = 0; i < 400; i++) {
        udpServer.tickCount++;
        udpServer.botHosts[1].lastReceivedTick = udpServer.tickCount;
        udpServer.botHosts[2].lastReceivedTick = udpServer.tickCount;
        serverBotHostPlaceStepForTest(f.sim, i < 200 ? (int)serverStateLobby
                                                     : (int)serverStateRunning);
    }
    for (b = 1; b <= 2 && fail == NULL; b++) {
        if (udpServer.botSeats[b].state == BOT_SEAT_LOCAL ||
            ut_brain_stub_creates(b) != 0) {
            fail = "the spread moved a bot to the server with -bothostsonly";
        }
    }
    /* Host 1 times out, and bot 3's connection ends. */
    if (fail == NULL) {
        udpServer.botHosts[1].lastReceivedTick = 0;
        udpServer.tickCount += 1000;
        udpServer.botHosts[2].lastReceivedTick = udpServer.tickCount;
        udpServer.clients[3].connected = false;
        udpServer.botHostEnabled = false;   /* no new offer in this pass */
        serverServiceBotHosts(f.sim);
        udpServer.botHostEnabled = true;
        for (b = 1; b <= 3 && fail == NULL; b++) {
            if (!botManagerIsWaitingHost(f.sim, b) ||
                ut_brain_stub_creates(b) != 0) {
                fail = b < 3 ? "a bot whose Bot Host left does not wait with "
                               "no brain"
                             : "a bot whose connection ended does not wait "
                               "with no brain";
            }
        }
    }
    /* Host 2 offers 0 slots: bot 4 comes back and waits. */
    if (fail == NULL) {
        ControlEvent evt;
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_BOT_HOST_SLOTS;
        evt.u.botHostSlots.slots = 0;
        evt.u.botHostSlots.refuseSeat = BOT_HOST_SLOTS_NO_REFUSE;
        serverBotHostControlForTest(f.sim, 2, &evt);
        if (!botManagerIsWaitingHost(f.sim, 4) ||
            ut_brain_stub_creates(4) != 0) {
            fail = "a bot whose host offers 0 slots does not wait with no "
                   "brain";
        }
    }
    /* Host 2 offers 2 slots again: two waiting bots go to it. */
    if (fail == NULL) {
        int offered = 0;
        udpServer.botHosts[2].slots = 2;
        bh_child_steps(f.sim, 6);
        for (b = 1; b <= 4; b++) {
            if (udpServer.botSeats[b].state == BOT_SEAT_PENDING &&
                udpServer.botSeats[b].host == 2) {
                offered++;
            }
        }
        if (offered != 2) {
            fail = "a Bot Host with room did not take the waiting bots";
        }
    }
    for (b = 1; b <= 4; b++) {
        udpServer.clients[b].connected = false;
        udpServer.clients[b].botSlot = false;
    }
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Without -bothostsonly nothing changes: the server's lost child still holds
 * its bots with no brain, a child the server does not want gives them back
 * in-process, a bot that leaves another host while there is no child gets
 * its brain on the server, and a held bot leaves only after
 * BOT_WAIT_HOST_MAX_MS, to come back at the next game. */
static int nlb_off_unchanged_body(void) {
    BhFixture f;
    const char *fail = NULL;
    const uint32_t frames30 = 30000u / (uint32_t)(GAME_TICK_LENGTH * 2);
    BYTE b;
    if (transportUdpServerNoLocalBots() || botManagerNoLocalBrains()) {
        UT_FAIL("setup: -bothostsonly is on");
    }
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    for (b = 1; b <= 4; b++) {
        /* A build counts to the bot's own slot (ut_brain_stub_creates). */
        f.sim->botMgr.bots[b].playerNum = b;
    }
    ut_brain_stub_arm(true);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    if (!botManagerIsWaitingHost(f.sim, 1) || !botManagerIsWaitingHost(f.sim, 2)
        || ut_brain_stub_creates(1) != 0) {
        fail = "the lost child's bots are not held with no brain";
    }
    /* 30 s of play: no -bothostsonly limit applies. */
    if (fail == NULL) {
        f.sim->botMgr.bots[1].waitHostFrames = frames30 + 1u;
        serverServiceBotHosts(f.sim);
        if (!botManagerIsWaitingHost(f.sim, 1)) {
            fail = "without -bothostsonly a held bot left after 30 s";
        }
    }
    /* 60 s: it leaves, kept to come back. */
    if (fail == NULL) {
        f.sim->botMgr.bots[1].waitHostFrames = BOT_WAIT_HOST_MAX_FRAMES;
        serverServiceBotHosts(f.sim);
        if (botManagerIsBot(f.sim, 1) || botManagerLostCount(f.sim) != 1) {
            fail = "without -bothostsonly a held bot did not leave after 60 s "
                   "to come back";
        }
        if (!botManagerIsBot(f.sim, 1)) f.cs[1] = NULL;
    }
    /* The server gives its child up: bot 2 runs in its process. */
    if (fail == NULL) {
        transportUdpServerDsChildGiveUp(f.sim);
        if (botManagerIsWaitingHost(f.sim, 2) || ut_brain_stub_creates(2) != 1) {
            fail = "without -bothostsonly a held bot did not get its brain on "
                   "the server when the child was given up";
        }
    }
    /* No child: a bot whose connection to another host ends runs on the
     * server. */
    if (fail == NULL) {
        bh_child_host(1, 4, false);
        (void)botManagerSetRemote(f.sim, 3);
        udpServer.botSeats[3].state = BOT_SEAT_REMOTE;
        udpServer.botSeats[3].host = 1;
        udpServer.clients[3].connected = false;
        udpServer.botHostEnabled = false;
        serverServiceBotHosts(f.sim);
        udpServer.botHostEnabled = true;
        if (botManagerIsWaitingHost(f.sim, 3) ||
            ut_brain_stub_creates(3) != 1) {
            fail = "without -bothostsonly and with no child a bot back from "
                   "its host did not run on the server";
        }
    }
    botManagerLostClear(f.sim);
    ut_brain_stub_arm(false);
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Two Bot Hosts that join within a second: the second join's salt round
 * waits until 1.5 s after the first, so each host can answer it (a host
 * answers at most one salt a second, and only the newest round counts).
 * While that round is owed the new host's group is not known, so it gets
 * no bot. A server reset forgets an owed round. */
int run_bot_host_salt_rounds_spaced(void) {
    BhFixture f;
    uint32_t savedTick = udpServer.tickCount;
    uint32_t r0;
    const char *fail = NULL;
    char why[160];
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.botHostEnabled = true;
    udpServer.tickCount = 1000;
    udpServer.botHosts[0].connected = true;
    udpServer.botHosts[0].playerHost = true;
    channelMuxInit(&udpServer.botHosts[0].channelMux);
    (void)boloAddrParse("10.1.2.3:27500", 1, &udpServer.botHosts[0].addr);
    serverBotHostMachineRoundForTest("a Bot Host joined");
    r0 = serverBotHostSaltRoundsForTest();

    udpServer.tickCount += 10;
    udpServer.botHosts[1].connected = true;
    udpServer.botHosts[1].playerHost = true;
    channelMuxInit(&udpServer.botHosts[1].channelMux);
    (void)boloAddrParse("10.1.2.4:27500", 1, &udpServer.botHosts[1].addr);
    serverBotHostMachineRoundForTest("a Bot Host joined");
    serverBotHostMachineTickForTest();
    if (serverBotHostSaltRoundsForTest() != r0) {
        fail = "a second round went out 10 ticks after the first";
        goto done;
    }
    if (serverBotHostMachineKnownGetForTest(1)) {
        fail = "the new host's group was known while its round was owed";
        goto done;
    }
    udpServer.tickCount += 64;
    serverBotHostMachineTickForTest();
    if (serverBotHostSaltRoundsForTest() != r0) {
        fail = "the owed round went out before 75 ticks";
        goto done;
    }
    udpServer.tickCount += 1;
    serverBotHostMachineTickForTest();
    if (serverBotHostSaltRoundsForTest() != r0 + 1) {
        SDL_snprintf(why, sizeof(why), "75 ticks after the first round: %u "
                     "rounds since it, want 1",
                     (unsigned)(serverBotHostSaltRoundsForTest() - r0));
        fail = why;
        goto done;
    }
    /* Sent once only. */
    udpServer.tickCount += 200;
    serverBotHostMachineTickForTest();
    if (serverBotHostSaltRoundsForTest() != r0 + 1) {
        fail = "the owed round went out twice";
        goto done;
    }
    /* Past the gap a round goes at once. */
    serverBotHostMachineRoundForTest("lobby");
    if (serverBotHostSaltRoundsForTest() != r0 + 2) {
        fail = "a round past the gap did not go out at once";
        goto done;
    }
    /* An owed round is forgotten by a reset. */
    udpServer.tickCount += 1;
    serverBotHostMachineRoundForTest("game");
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.tickCount += 200;
    serverBotHostMachineTickForTest();
    if (serverBotHostSaltRoundsForTest() != r0 + 2) {
        fail = "a round owed before a reset went out after it";
    }
done:
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.botHostEnabled = false;
    udpServer.tickCount = savedTick;
    bh_fixture_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A host that stops sends its bots' quits and then its own. Either order
 * leaves the bot free to go to a host again; and the give-back limit still
 * holds: past BOT_HOST_GIVE_BACK_MAX in one game the bot stays in-process. */
static void bh_quit_place(int conn, BoloAddr *addr) {
    BotHostConn *hc = &udpServer.botHosts[0];
    UdpServerClient *c = &udpServer.clients[2];
    hc->connected = true;
    hc->playerHost = true;
    hc->connId = (uint64_t)conn;
    hc->addr = *addr;
    channelMuxInit(&hc->channelMux);
    memset(c, 0, sizeof(*c));
    c->connected = true;
    c->botSlot = true;
    c->controlSub = SUBSCRIBER_HANDLE_INVALID;
    udpServer.botSeats[2].state = BOT_SEAT_REMOTE;
    udpServer.botSeats[2].host = 0;
}

int run_bot_host_seat_quit_then_host_quit(void) {
    BhFixture f;
    BoloAddr addr;
    const char *fail = NULL;
    char why[160];
    int i;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    /* No ClientSim and no brain: a bot taken back is held, not built. */
    f.sim->botMgr.bots[2].cs = NULL;
    f.sim->botMgr.bots[2].brainPath[0] = '\0';
    (void)boloAddrParse("10.9.8.7:27500", 1, &addr);

    /* The bot's quit first, then the host's. */
    bh_quit_place(101, &addr);
    serverBotSlotLost(f.sim, 2, "quit");
    if (!udpServer.botSeats[2].noReturn) {
        fail = "a bot's own quit did not keep it in-process for now";
        goto done;
    }
    (void)serverBotHostHandleQuit(f.sim, &addr);
    if (udpServer.botSeats[2].state != BOT_SEAT_LOCAL ||
        udpServer.botSeats[2].noReturn) {
        fail = "bot quit, then host quit: the bot may not go to a host again";
        goto done;
    }

    /* The host's quit first, then the bot's. */
    bh_quit_place(102, &addr);
    (void)serverBotHostHandleQuit(f.sim, &addr);
    serverBotSlotLost(f.sim, 2, "quit");
    if (udpServer.botSeats[2].state != BOT_SEAT_LOCAL ||
        udpServer.botSeats[2].noReturn) {
        fail = "host quit, then bot quit: the bot may not go to a host again";
        goto done;
    }

    /* Two give-backs so far this game. The limit is reached on the next
     * ones; one past it keeps the bot in-process. */
    for (i = 2; i < BOT_HOST_GIVE_BACK_MAX; i++) {
        bh_quit_place(103 + i, &addr);
        serverBotSlotLost(f.sim, 2, "quit");
        (void)serverBotHostHandleQuit(f.sim, &addr);
        if (udpServer.botSeats[2].noReturn) {
            SDL_snprintf(why, sizeof(why), "give-back %d of %d kept the bot "
                         "in-process", i + 1, BOT_HOST_GIVE_BACK_MAX);
            fail = why;
            goto done;
        }
    }
    bh_quit_place(200, &addr);
    serverBotSlotLost(f.sim, 2, "quit");
    (void)serverBotHostHandleQuit(f.sim, &addr);
    if (!udpServer.botSeats[2].noReturn) {
        fail = "a give-back past the limit let the bot go to a host again";
    }
done:
    udpServer.clients[2].connected = false;
    udpServer.clients[2].botSlot = false;
    f.sim->botMgr.bots[2].held = false;
    bh_place_teardown();
    bh_fixture_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A player who joined a lobby with no bot got a ticket naming no brain.
 * When the first bot is added the same ticket goes again with its brain,
 * once, a second after the last ticket; with nothing changed it does not
 * go again. */
int run_bot_host_ticket_again_on_brain_change(void) {
    BhFixture f;
    UdpServerClient saved = udpServer.clients[0];
    uint32_t savedTick = udpServer.tickCount;
    bool noPlayerBefore = udpServer.noPlayerBotHosts;
    uint32_t sent;
    int i;
    const char *fail = NULL;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.botHostEnabled = true;
    udpServer.noPlayerBotHosts = false;
    for (b = 1; b <= 4; b++) f.sim->botMgr.bots[b].brainPath[0] = '\0';
    memset(&udpServer.clients[0], 0, sizeof(udpServer.clients[0]));
    udpServer.clients[0].connected = true;
    udpServer.clients[0].connId = 0x1234;
    udpServer.clients[0].controlSub = SUBSCRIBER_HANDLE_INVALID;
    channelMuxInit(&udpServer.channelMux[0]);
    udpServer.tickCount = 1000;
    udpServer.playerTicketConnId[0] = 0;
    for (i = 0; i < 60; i++) {
        udpServer.tickCount++;
        serverBotHostServiceTicketsForTest(f.sim);
    }
    if (udpServer.playerTicketStarts[0] == 0xFFFFFFFFu ||
        udpServer.playerTicketBrain[0][0] != '\0') {
        fail = "no first ticket, or it named a brain with no bot";
        goto done;
    }
    sent = udpServer.playerTicketTick[0];
    SDL_strlcpy(f.sim->botMgr.bots[1].brainPath, "brains/GoalHunter/init.lua",
                sizeof(f.sim->botMgr.bots[1].brainPath));
    for (i = 0; i < 100; i++) {
        udpServer.tickCount++;
        serverBotHostServiceTicketsForTest(f.sim);
        if (udpServer.playerTicketTick[0] != sent) break;
    }
    if (strcmp(udpServer.playerTicketBrain[0], "GoalHunter") != 0) {
        fail = "the ticket did not go again with the first bot's brain";
        goto done;
    }
    if (udpServer.playerTicketTick[0] - sent < 50) {
        fail = "the ticket went again less than a second after the last";
        goto done;
    }
    sent = udpServer.playerTicketTick[0];
    for (i = 0; i < 300; i++) {
        udpServer.tickCount++;
        serverBotHostServiceTicketsForTest(f.sim);
    }
    if (udpServer.playerTicketTick[0] != sent) {
        fail = "the ticket went again with nothing changed";
    }
done:
    udpServer.clients[0] = saved;
    udpServer.tickCount = savedTick;
    udpServer.noPlayerBotHosts = noPlayerBefore;
    udpServer.playerTicketConnId[0] = 0;
    serverBotHostsFree();
    serverBotHostsReset();
    udpServer.botHostEnabled = false;
    bh_fixture_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* While the bots are paused no brain thinks: a hosted bot's team message
 * (sent before its host saw the pause) is dropped but acked, so the next
 * command is taken; after the resume one is delivered again. */
static void bh_send_team_msg(ServerSim *sim, BoloAddr *from, uint32_t seq,
                             const char *text) {
    ClientCommand cmd;
    uint8_t enc[COMMAND_MAX_WIRE_BYTES];
    uint8_t pkt[PACKET_HEADER_SIZE + 3 + COMMAND_MAX_WIRE_BYTES];
    size_t len = 0;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_BOT_TEAM_MSG;
    cmd.cmdSeq = seq;
    SDL_strlcpy(cmd.u.botTeamMsg.text, text, sizeof(cmd.u.botTeamMsg.text));
    if (!commandCodecEncode(&cmd, enc, sizeof(enc), &len)) return;
    packHeader(pkt, PACKET_COMMAND_TICK, seq);
    pkt[PACKET_HEADER_SIZE] = 1;
    packU16(pkt + PACKET_HEADER_SIZE + 1, (uint16_t)len);
    memcpy(pkt + PACKET_HEADER_SIZE + 3, enc, len);
    serverProcessPacket(sim, pkt, (int)(PACKET_HEADER_SIZE + 3 + len), from);
}

int run_bot_host_paused_bot_commands_dropped(void) {
    BhFixture f;
    UdpServerClient saved = udpServer.clients[2];
    BoloAddr from;
    int inPaused, afterResume;
    uint32_t seqPaused;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    (void)boloAddrParse("10.7.7.7:27501", 1, &from);
    f.sim->botMgr.bots[2].remote = true;
    memset(&udpServer.clients[2], 0, sizeof(udpServer.clients[2]));
    udpServer.clients[2].connected = true;
    udpServer.clients[2].botSlot = true;
    udpServer.clients[2].addr = from;
    udpServer.clients[2].controlSub = SUBSCRIBER_HANDLE_INVALID;

    UT_ASSERT(serverSimSetManualPause(f.sim, SIM_PAUSE_BOTS, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    bh_send_team_msg(f.sim, &from, 1, "/info state goal=attack");
    inPaused = messageInboxCount(clientSimGetMessages(f.cs[3]));
    seqPaused = udpServer.clients[2].inboundCmdSeq;
    UT_ASSERT(serverSimSetManualPause(f.sim, SIM_PAUSE_BOTS, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    bh_send_team_msg(f.sim, &from, 2, "/info state goal=defend");
    afterResume = messageInboxCount(clientSimGetMessages(f.cs[3]));

    udpServer.clients[2] = saved;
    bh_fixture_teardown(&f);
    UT_ASSERT_MSG(inPaused == 0, "a hosted bot's team message reached an "
                  "ally while the bots were paused");
    UT_ASSERT_MSG(seqPaused == 1, "the dropped command was not taken "
                  "(inboundCmdSeq %u)", (unsigned)seqPaused);
    UT_ASSERT_MSG(afterResume == 1, "after the resume the team message "
                  "reached %d allies' inboxes, want 1", afterResume);
    return 0;
}

/* A whole-game pause: the server's child sends no move, so the server does
 * not wait for one each tick. While only the bots are paused it still waits
 * (the child sends a brake move for each snapshot). */
int run_bot_host_lockstep_not_armed_in_game_pause(void) {
    BhFixture f;
    BotHostConn *hc = &udpServer.botHosts[0];
    UdpServerClient saved = udpServer.clients[2];
    int savedWait = transportUdpServerGetLockstepWaitMs();
    uint32_t a0, a1, a2;
    const char *fail = NULL;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_place_setup(&f, 4);
    hc->playerHost = false;
    hc->localChild = true;
    memset(&udpServer.clients[2], 0, sizeof(udpServer.clients[2]));
    udpServer.clients[2].connected = true;
    udpServer.clients[2].botSlot = true;
    udpServer.clients[2].controlSub = SUBSCRIBER_HANDLE_INVALID;
    udpServer.botSeats[2].state = BOT_SEAT_REMOTE;
    udpServer.botSeats[2].host = 0;
    transportUdpServerSetLockstepWaitMs(2);
    /* The seat is waited for once its first new input came. */
    transportUdpServerLockstepArm(f.sim);
    (void)transportUdpServerLockstepWait(f.sim);
    udpServer.clients[2].inputNewCount++;
    transportUdpServerLockstepArm(f.sim);
    (void)transportUdpServerLockstepWait(f.sim);
    udpServer.clients[2].inputNewCount++;

    transportUdpServerLockstepStats(&a0, NULL, NULL, NULL);
    transportUdpServerLockstepArm(f.sim);
    (void)transportUdpServerLockstepWait(f.sim);
    transportUdpServerLockstepStats(&a1, NULL, NULL, NULL);
    if (a1 != a0 + 1) {
        fail = "a running game did not wait for the child's move";
        goto done;
    }
    (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, true,
                                  SIM_PAUSE_WHO_CONSOLE);
    udpServer.clients[2].inputNewCount++;
    transportUdpServerLockstepArm(f.sim);
    (void)transportUdpServerLockstepWait(f.sim);
    transportUdpServerLockstepStats(&a2, NULL, NULL, NULL);
    if (a2 != a1) {
        fail = "the server waited for the child's move in a game pause";
    }
    (void)serverSimSetManualPause(f.sim, SIM_PAUSE_GAME, false,
                                  SIM_PAUSE_WHO_CONSOLE);
done:
    transportUdpServerSetLockstepWaitMs(savedWait);
    udpServer.clients[2] = saved;
    bh_place_teardown();
    bh_fixture_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* With the server's child away, its bots wait for a Bot Host with no brain
 * anywhere: they still count as the server's for Server max bots, so the
 * lobby cannot take a value below them. */
int run_bot_host_floor_counts_waiting_bots(void) {
    BhFixture f;
    int floor, bots;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    serverBotHostUpdateFloorsForTest(f.sim);
    floor = serverSimGetServerBotSlotsFloor(f.sim);
    bots = f.sim->serverBotSlotsBots;
    bh_child_teardown(&f);
    UT_ASSERT_MSG(floor == 4 && bots == 4,
                  "2 bots in the server and 2 waiting for the lost child, "
                  "no other host: the server's floor is %d with %d bots "
                  "(want 4 and 4)", floor, bots);
    return 0;
}

/* A bot that waits for a Bot Host while the server's child is away, whose
 * connection to another host is refused for a full subscriber table, leaves
 * the game and is kept for the next one: it gets no brain in the server,
 * and it is not offered again and refused again each tick. */
int run_bot_host_held_bind_refused_leaves(void) {
    BhFixture f;
    SubscriberHandle held[SUBSCRIBER_SLOT_COUNT + 1];
    uint8_t token[JOIN_BOT_SLOT_TOKEN_LEN];
    BoloAddr from;
    const char *fail = NULL;
    int n = 0, i, lost0;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_child_setup(&f);
    transportUdpServerDsChildEnd(f.sim, "test: the child crashed");
    bh_child_host(1, 1, false);
    (void)boloAddrParse("10.4.4.4:27500", 1, &from);
    udpServer.botHosts[1].addr = from;
    bh_child_steps(f.sim, 3);
    if (udpServer.botSeats[1].state != BOT_SEAT_PENDING ||
        udpServer.botSeats[1].host != 1) {
        fail = "the waiting bot was not offered to the Bot Host";
        goto done;
    }
    lost0 = f.sim->botMgr.lostCount;
    memcpy(token, udpServer.botSeats[1].token, sizeof(token));
    while (n < (int)(sizeof(held) / sizeof(held[0]))) {
        SubscriberHandle hh =
            serverSimRegisterSubscriber(f.sim, bh_noop_deliver, NULL);
        if (hh == SUBSCRIBER_HANDLE_INVALID) break;
        held[n++] = hh;
    }
    serverBindBotSlot(f.sim, &from, token, (int)sizeof(token), 0);
    if (udpServer.clients[1].connected) {
        fail = "the bot connection was accepted with a full table";
    } else if (f.sim->botMgr.bots[1].active) {
        fail = "the refused bot did not leave the game";
    } else if (f.sim->botMgr.lostCount != lost0 + 1) {
        fail = "the refused bot was not kept for the next game";
    } else if (udpServer.botSeats[1].state != BOT_SEAT_LOCAL) {
        fail = "the refused bot's seat is still a Bot Host's";
    }
    for (i = 0; i < n; i++) serverSimUnregisterSubscriber(f.sim, held[i]);
done:
    udpServer.clients[1].connected = false;
    udpServer.clients[1].botSlot = false;
    for (i = 1; i <= 2; i++) {
        if (!f.sim->botMgr.bots[i].active) f.cs[i] = NULL; /* torn down */
    }
    botManagerLostClear(f.sim);
    bh_child_teardown(&f);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* The lobby Add Bot room with -bothostsonly asks what the placement asks of
 * a host for the bot the add would make: the lobby's brain in the brain
 * files and on the host (an official-only host takes a bot only when its
 * install holds the brain), a full-map bot only on a player's computer that
 * takes one, and no host that sits out the game. A host still getting the
 * brain files counts: they go to it with no bot in the game, and asking for
 * them first would refuse every lobby's first Add Bot. Bots 1 and 2 wait,
 * so a host with 4 free slots has room for 2. */
static int nlb_room_brain_body(void) {
    BhFixture f;
    BotHostConn *hc;
    const char *fail = NULL;
    int room;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 30000u);
    bh_child_host(1, 4, false);
    hc = &udpServer.botHosts[1];
    if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 2) {
        fail = "setup: a host with 4 free slots and 2 waiting bots is not "
               "room for 2";
    }
    /* Official brains only, and the host's install lacks the brain. */
    if (fail == NULL) {
        transportUdpServerSetBotHostCode(false);
        if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 0) {
            fail = "a host whose install lacks the lobby's brain counted as "
                   "room";
        }
        hc->brainInPlace[0] = true;
        if (fail == NULL &&
            (room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 2) {
            fail = "a host whose install holds the lobby's brain is no room";
        }
        hc->brainInPlace[0] = false;
    }
    /* Still getting the brain files: it counts. */
    if (fail == NULL) {
        hc->syncReady = false;
        if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 2) {
            fail = "a host still getting the brain files is no room";
        }
        hc->syncReady = true;
        transportUdpServerSetBotHostCode(true);
    }
    /* It sits out the game for late brain files. */
    if (fail == NULL) {
        hc->skipGame = true;
        hc->skipUntilStarts = botManagerGameStarts(f.sim) + 1u;
        if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 0) {
            fail = "a host that sits out the game counted as room";
        }
        hc->skipGame = false;
    }
    /* The lobby's brain is not in the brain files. */
    if (fail == NULL) {
        serverSimSetBotBrainPath(f.sim, "brains/NotSent/init.lua");
        if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 0) {
            fail = "a lobby brain no host was sent counted as room";
        }
        serverSimSetBotBrainPath(f.sim, "brains/GoalHunter/init.lua");
    }
    /* A player's computer that takes no full-map bot, and the lobby's AI
     * sees the whole map. */
    if (fail == NULL) {
        hc->playerHost = true;
        hc->caps = 0;
        serverSimSetBotAiType(f.sim, aiFull);
        if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 0) {
            fail = "a player's computer that takes no full-map bot counted "
                   "as room for one";
        }
        hc->caps = BRAIN_PACK_CAP_FULL_MAP;
        if (fail == NULL &&
            (room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 2) {
            fail = "a player's computer that takes full-map bots is no room";
        }
        serverSimSetBotAiType(f.sim, aiYes);
        hc->playerHost = false;
    }
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s (room %d)", fail, room);
    return 0;
}

/* With dynamic slots a host with --slots 2 and --slots-max 6 is filled in
 * the lobby past its chosen limit when the game's bots have no room under
 * it (botHostDynCapExtra). The Add Bot room counts the same: it says yes
 * exactly while the placement places the new bot, up to the host's
 * ceiling. */
static int nlb_room_dynamic_body(void) {
    BhFixture f;
    BotHostConn *hc;
    const char *fail = NULL;
    int room = -1, i, added;
    BYTE b;
    if (bh_fixture_setup(&f) != 0) {
        bh_fixture_teardown(&f);
        return 1;
    }
    bh_nl_setup(&f, 30000u);
    bh_child_host(1, 6, false);
    hc = &udpServer.botHosts[1];
    hc->limHave = true;
    hc->limStart = 2;
    hc->limReserve = BOT_HOST_LIMIT_NONE;
    for (b = 3; b <= 4; b++) {
        udpServer.botSeats[b].state = BOT_SEAT_BOUND;
        udpServer.botSeats[b].host = 1;
    }
    /* The lobby places bots 1 and 2 on the host, past its limit of 2. */
    for (i = 0; i < 20; i++) {
        udpServer.tickCount++;
        hc->lastReceivedTick = udpServer.tickCount;
        serverBotHostPlaceStepForTest(f.sim, (int)serverStateLobby);
    }
    if (udpServer.botSeats[1].state != BOT_SEAT_PENDING ||
        udpServer.botSeats[2].state != BOT_SEAT_PENDING) {
        fail = "setup: the lobby did not place the waiting bots past the "
               "host's limit";
    }
    /* Each Add Bot up to the ceiling of 6: counted as room, and placed. */
    for (added = 0; added < 2 && fail == NULL; added++) {
        BYTE seat = (BYTE)(5 + added);
        if ((room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 1) {
            fail = "a host the placement fills past its limit is no room "
                   "for an Add Bot";
            break;
        }
        if (!botManagerAddBot(f.sim, seat, "brains/GoalHunter/init.lua",
                              added == 0 ? "Fifth" : "Sixth", aiYes, gameOpen,
                              false, 0, NULL)) {
            fail = "setup: the bot could not be added";
            break;
        }
        for (i = 0; i < 20; i++) {
            udpServer.tickCount++;
            hc->lastReceivedTick = udpServer.tickCount;
            serverBotHostPlaceStepForTest(f.sim, (int)serverStateLobby);
        }
        if (udpServer.botSeats[seat].state != BOT_SEAT_PENDING ||
            udpServer.botSeats[seat].host != 1) {
            fail = "the placement did not place a bot the room count "
                   "said had room";
        }
    }
    /* At the ceiling: no room, and none is made. */
    if (fail == NULL &&
        (room = transportUdpServerNoLocalBotsRoom(f.sim, 0)) != 0) {
        fail = "a host at its ceiling counted as room";
    }
    for (b = 5; b <= 6; b++) {
        if (botManagerIsBot(f.sim, b)) botManagerRemoveBot(f.sim, b);
    }
    bh_nl_teardown(&f);
    if (fail != NULL) UT_FAIL("%s (room %d)", fail, room);
    return 0;
}

/* Each -bothostsonly case turns the option off whatever its end, a failed
 * assertion included, so a failure leaves it on for no later test. */
int run_no_local_bots_wait_drop(void) {
    int rc = nlb_wait_drop_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_wait_zero(void) {
    int rc = nlb_wait_zero_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_game_start_never_placed(void) {
    int rc = nlb_game_start_never_placed_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_floor(void) {
    int rc = nlb_floor_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_bind_refused_waits(void) {
    int rc = nlb_bind_refused_waits_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_host_leaves_waits(void) {
    int rc = nlb_host_leaves_waits_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_off_unchanged(void) {
    int rc = nlb_off_unchanged_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_room_brain(void) {
    int rc = nlb_room_brain_body();
    nlbOptionOff();
    return rc;
}

int run_no_local_bots_room_dynamic(void) {
    int rc = nlb_room_dynamic_body();
    nlbOptionOff();
    return rc;
}
