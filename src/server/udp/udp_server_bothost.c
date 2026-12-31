/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          UDP Server Bot Host
 *Filename:      udp_server_bothost.c
 *Purpose:
 *  The server side of the Bot Host: a separate program that
 *  runs bot brains for this server on another machine.
 *
 *  Finding each other (bot_host_link.h): a Bot Host sends an
 *  ANNOUNCE to each server on its --servers list or in its
 *  bot pool (bot_host_pool.h). The server takes ANNOUNCEs
 *  only from hosts on its -bothosts list; with no list, or in
 *  a pool, from any host, which must then give the
 *  -bothostkey key or the pool's proof when it joins. It sends a QUERY to each listed host at
 *  start, after each game, and when a player joins an empty
 *  lobby; a host answers with an ANNOUNCE. To an ANNOUNCE with
 *  free slots, while the server wants bots run, it answers
 *  with an INVITE. The host then connects, so the connection
 *  always starts from the host's side. A host that holds no
 *  seats for 60 s while nothing wants bots is released.
 *
 *  A Bot Host opens one control connection (JOIN_FLAG_BOT_HOST
 *  with the -bothostkey key, when set, or the pool's proof).
 *  It holds no tank seat and no player ever sees it. Through
 *  it the server hands the host
 *  bot seats: CTRL_BOT_HOST_ASSIGN carries what the host needs
 *  to build the seat's brain and a one-time token, and the
 *  host then opens a bot connection for the seat
 *  (JOIN_FLAG_BOT_SLOT with the token). The bot connection is
 *  a normal client connection on the seat's own slot, with no
 *  roster join: the seat, its tank, its name and its score
 *  stay the bot manager's.
 *
 *  A seat's brain moves to the host at the first input the
 *  bot connection sends, so the tank is driven without a gap.
 *  When the host or the bot connection goes, the seat's brain
 *  comes back in-process without a word to the players.
 *
 *  Placement rule: the server itself counts as one host, with
 *  its own capacity answer as its slots and no limit. Each bot
 *  goes where (bots on the host + 1) / effective slots is
 *  lowest (botHostPlacePick in bot_host_link.c): every host is
 *  about equally full, and a host of 1 or 2 slots (-bothost-
 *  small-slots) counts -bothost-small-bias fewer slots, so it
 *  fills a little later. No host goes over its slots. Lag
 *  counts too (botHostPlaceRebalanceLag): the score is
 *  multiplied by 1 + lag / R (-bothost-lag-ref-ms, 100 ms; the
 *  server's lag is 0), a host over L (-bothost-lag-max-ms,
 *  300 ms) gets no new bot while one at or under L has room,
 *  and a bot moves only for a score at least 33% lower. In the
 *  lobby one bot moves each tick; in the game one bot moves at
 *  most each 3 s (each tick in the first 10 s of a game), and
 *  never a bot that carries a pill or has its builder out.
 *  A host's slots are shared by every server it serves, so it
 *  reports its count (CTRL_BOT_HOST_SLOTS) and turns down an
 *  assign that finds its pool full; that seat stays in-process.
 *  A seat that came back from a host on a fault is offered
 *  again only at the next round start, in the lobby, or when
 *  that host leaves.
 *
 *  The players' own Bot Hosts: unless -noplayerbothosts, each
 *  player is sent a ticket (CTRL_BOT_HOST_TICKET) made for that
 *  player's connection. The client then runs a Bot Host of its
 *  own (src/bothost/bothost_embed.h), which joins with the
 *  ticket in place of the key. The server takes it only from
 *  the player's own address while that connection lasts, one
 *  per player, and drops it when the player leaves: its bots
 *  come back in-process, and may go at once to another host.
 *********************************************************/

#include <stdio.h>   /* fprintf, snprintf, stderr, stdout */
#include <stdlib.h>  /* free */
#include <string.h>  /* memcpy, memset, memmove, strcmp, strlen */

#include <SDL3/SDL.h> /* SDL_LoadFile, SDL_crc32, SDL_free, SDL_strlcpy */

#include "transport_udp_internal.h"        /* packHeader, packU32, unpackU32,
                                            * packU16, packConnId, packGameEvent */
#include "transport_udp_server_internal.h" /* udpServer, srvSendTo, BotHostConn,
                                            * BotHostSeat, serverFindClient */
#include "transport_udp.h"   /* UdpServerClient, JOIN_BOT_*, MAX_BOT_HOSTS */
#include "netpacks.h"        /* PACKET_*, PACKET_HEADER_SIZE */
#include "global.h"          /* BYTE, MAX_TANKS */
#include "input_packet.h"    /* GameEvent, EVENT_MINE_VISIBLE */
#include "game_sim.h"        /* GameSim, and via lang.h the STR_ message ids */
#include "mines.h"           /* struct minesObj */
#include "players.h"         /* players, allie */
#include "server_sim.h"      /* ServerSim, serverSimGetState, serverSimIsBot */
#include "server_sim_internal.h" /* serverSimShadowSeed, serverSimSetShadowCulled,
                                  * serverSimGetCompressedMapFor */
#include "control_event.h"   /* ControlEvent, CTRL_BOT_* */
#include "client_command.h"  /* CmdBotStats */
#include "transport_control_codec.h" /* transportControlCodecBodyEncoder */
#include "channel_mux.h"     /* channelMuxInit, channelSend, channelTick,
                              * channelBuildFrame, channelRecvFrame */
#include "bulk_transfer.h"   /* bulkSenderInit, bulkSenderReset, bulkReceiverInit */
#include "brain_sync.h"      /* brainSyncBuildManifest, the Bot Host brain sync */
#include "bot_manager.h"     /* botManager*, BotRemoteHooks */
#include "server_sim_scenario.h" /* serverSimUnfieldBot */
#include "brain_record.h"    /* brainRecordSetHostedInfoFn */
#include "../../common/wb_log.h" /* WB_LOG_* */
#include "tank.h"            /* tankGetNumCarriedPills */
#include "lgm.h"             /* lgmIsOut */
#include "brain_capacity.h"  /* brainCapacityDefault, brainCapacityGetMachine */
#include "bot_host_cpu.h"    /* BotHostCpuMeter, the lobby's CPU estimates */
#include "machine_cpu_free.h" /* MachineCpuFree, the server's free CPU */
#include "bothost_record.h" /* BotHostRecord, the log_BotHostData payload */
#include "log.h"            /* logAddEvent, logIsRecording, log_BotHostData */
#include "machine_id.h"     /* machineIdGet, the same-computer salt */
#include "bot_host_machine.h" /* the same-computer groups, the slot override */
#include "bot_host_guard.h" /* what a Bot Host may run: official brains, tokens */
#include "bot_host_lockstep.h" /* the wait for the server's own child */
#include "bot_host_pool.h"  /* the bot pool: the join proof, announces from
                             * any address */
#ifndef _WIN32
#include <ifaddrs.h>        /* getifaddrs: the server's own addresses */
#endif

/* Ticks without a datagram from a Bot Host before it is dropped. The host
 * pings every 500 ms. */
#define BOT_HOST_TIMEOUT_TICKS   250
/* A log line that may repeat (a row's CPU estimate, a host's slot count):
 * at most one each 500 ticks (10 s) for each host. */
#define BOT_HOST_CPU_LOG_TICKS 500
/* Ticks a seat waits for its bot connection after the assign. */
/* The pending timeout: botHostPendingExpired (bot_host_lockstep.h). */
/* Ticks between checks of a remote seat's brain, AI level, team and init
 * argument against what its host was last sent. */
#define BOT_SEAT_POLL_TICKS      50
/* Mine reveals a full-view seat is sent per tick while its mines are seeded. */
#define BOT_SEAT_MINES_PER_TICK  32

/* The sim the hooks were installed on. */
static ServerSim *botHostSim = NULL;

/* Counts one give-back of seat s this game (defined below). */
static void botSeatGivenBack(ServerSim *sim, int s);

/* -bothostsonly (transport_udp.h): the server never runs bots itself. */
static bool botHostNoLocal = false;
/* With -bothostsonly, why each seat waits for a Bot Host, for the line when
 * it is dropped; empty for a seat that has had no host. */
static char botSeatWaitWhy[MAX_TANKS][80];
/* With -bothostsonly, a seat whose bot connection could not be registered is
 * not offered again before this tick (0: no wait). */
static uint32_t botSeatHeldRetryTick[MAX_TANKS];
#define BOT_NO_LOCAL_RETRY_TICKS 250
/* The bots that waited for a Bot Host at the last line about them. */
static int botHostWaitingLogged = 0;
/* With -bothostsonly, why seat s waits for a Bot Host now (defined below). */
static void botSeatWaitNote(int s, const char *fmt, const char *a,
                            const char *b);
/* A newswire line for every player (defined below). */
static void botHostTellAll(ServerSim *sim, langid id, int argCount,
                           const char *const args[]);

/* The overrun check of the placement (botHostOvrProbeAll), one state per
 * place in the host table: 0 the server, h + 1 Bot Host h. */
static BotHostOverrunCfg   botHostOvrCfg;
static bool                botHostOvrCfgSet;
static bool                botHostOvrInit;
static BotHostOverrunState botHostOvr[1 + MAX_BOT_HOSTS];
/* Each seat's counters at the last probe and where its brain ran then
 * (the table place; -1: not counted). */
static struct {
    int      owner;
    uint32_t thinks;
    uint32_t overruns;
} botHostOvrSeat[MAX_TANKS];
/* The server's own free CPU (machine_cpu_free.h). */
static MachineCpuFree botHostServerFree;
static bool           botHostServerFreeHave;
static uint8_t        botHostServerFreeValue = (uint8_t)BOT_HOST_FREE_UNKNOWN;
static uint32_t       botHostServerFreeTick;
/* The last placement refusal logged per place, so a refusal logs once; and
 * when a place over the target rate with no better host was last logged
 * (at most once each step time). */
static const char *botHostOvrRefuseWhy[1 + MAX_BOT_HOSTS];
static bool        botHostOvrNoBetterHave[1 + MAX_BOT_HOSTS];
static uint32_t    botHostOvrNoBetterTick[1 + MAX_BOT_HOSTS];
/* Each seat's voluntary moves (m) in this game and its last one. */
static BotHostOvrMoves botHostOvrMv;
/* The round log records (-record-bothost-data): whether each place's HOST
 * record is in the log, and whether the log recorded at the last probe. */
static bool botHostRecordData;
static bool botHostRecHostSent[1 + MAX_BOT_HOSTS];
static bool botHostRecWasOn;
/* Tests only: WINBOLO_BOTHOST_TEST_OTHER_COMPUTER=1 makes every host count
 * as another computer than the server's, so one desktop can play a server
 * with a remote player host. Read once in serverBotHostsReset. */
static bool botHostTestOtherComputer;
/* The announces from addresses that are on no list (a server with a key
 * and no list, or in the bot pool): how often each address is answered
 * (bot_host_pool.h). Then the hosts already logged for announcing another
 * WinBolo version: each list entry, and the last few other addresses. Then
 * whether the placement rule was printed. File statics, so
 * serverBotHostsReset clears them. */
static BotPoolAnnounceLimit botHostAnnounceLimit;
/* The last announce written to the log from an address that is not on the
 * list, so that a host that says the same again is not logged again. The
 * oldest goes when the table is full. */
#define BOT_HOST_ANNOUNCE_LOGGED 16
static struct {
    bool            used;
    uint8_t         key[BOT_POOL_ADDR_KEY_LEN];
    BotHostAnnounce a;
} botHostAnnounceLogged[BOT_HOST_ANNOUNCE_LOGGED];
static int botHostAnnounceLoggedNext;
static bool     botHostVersionLogged[BOT_HOST_LINK_MAX_ADDRS];
static BoloAddr botHostVersionLoggedAddr[16];
static int      botHostVersionLoggedCount;
static int      botHostVersionLoggedNext;
static bool     botHostRuleShown;

/* The state of the server's own slots and of the placement steps. They
 * are file statics, not function statics, so serverBotHostsReset clears
 * them for the next server in the same process. */
static struct {
    int         known;       /* the slots last known, -1 for none */
    const char *knownFrom;   /* where they came from, for the log */
    uint32_t    lastTick;    /* the tick of the last capacity look */
    bool        polled;
    int         logged;      /* the slots last logged, -1 for none */
} botHostSrvSlots = { -1, "", 0, false, -1 };
static struct {
    uint32_t    lastMoveTick;
    uint32_t    runStartTick;
    ServerState lastSt;
    uint32_t    lastProbeTick;
    bool        probed;
    /* A place whose slots went down below its bots (a lower Max bots, or
     * a lower number for the server): its extra bots move at once, with
     * no wait between the moves, until it is at or under its slots.
     * lastSlots is
     * the slots of the step before, -1 before the first. */
    int         lastSlots[1 + MAX_BOT_HOSTS];
    bool        cut[1 + MAX_BOT_HOSTS];
} botHostPlace = { 0, 0, serverStateLobby, 0, false, { 0 }, { false } };

/* The slot floor of each place (index 0 the server, h + 1 Bot Host h):
 * the lowest slots it may be set to now, and the bots it runs
 * (botHostUpdateFloors, each tick). */
static int botHostFloor[1 + MAX_BOT_HOSTS];
static int botHostFloorBots[1 + MAX_BOT_HOSTS];

static void botHostPlaceStateReset(void) {
    botHostSrvSlots.known = -1;
    botHostSrvSlots.knownFrom = "";
    botHostSrvSlots.lastTick = 0;
    botHostSrvSlots.polled = false;
    botHostSrvSlots.logged = -1;
    memset(&botHostPlace, 0, sizeof(botHostPlace));
    botHostPlace.lastSt = serverStateLobby;
    {
        int i;
        for (i = 0; i <= MAX_BOT_HOSTS; i++) botHostPlace.lastSlots[i] = -1;
    }
    memset(botHostFloor, 0, sizeof(botHostFloor));
    memset(botHostFloorBots, 0, sizeof(botHostFloorBots));
}

/* -bothost-nomove: no bot moves while a game runs. */
static BotHostNoMove botHostNoMove;
/* The place each seat last left by a placement decision, so a bot does
 * not go back there within the stay time (BotHostTrail). */
static BotHostTrail botHostTrail;
static bool botHostTrailReady;
/* -bothost-spread-even: the old proportional spread, which also moves bots
 * between good hosts to even them out. Off: bots stay where they run
 * well (botHostPlaceRebalanceKeep). */
static bool botHostSpreadEven;
/* -bothost-enforce-server-limit (on by default): the placement puts no bot
 * on the server past its own slots, and a bot of a server over its slots
 * moves to a good Bot Host with a slot. With no such host every bot still
 * runs on the server, and the players are told once that the bots may play
 * worse (botHostOverStep). No bot is ever held for lack of a slot.
 * botHostOverWarn: that warning went out, and the server has not been back
 * to its slots or under since. */
static bool botHostEnforceServerLimit = true;
static BotHostOverWarn botHostOverWarn;
/* -bothost-code official|custom. Official (the default): the server sends
 * no brain file to any Bot Host, and places a bot only on a host whose own
 * install holds the bot's brain, file for file, or that said it runs its
 * own installed brain for the server's default one (botSeatFitsHost).
 * Custom: hosts download the server's brain files (a player's built-in
 * host built with WINBOLO_BOTHOST_OFFICIAL_ONLY still takes none). */
static bool botHostCodeCustom;
/* The most files a host may ask for again in one list, past one request
 * for each file (the host's own limit is 3: BOT_HOST_SYNC_MAX_RETRIES in
 * bothost_main.c). */
#define BOT_HOST_FILE_REQ_EXTRA 4
/* The tick each remote seat was last checked against its host's rules. */
static uint32_t botSeatFitTick[MAX_TANKS];
/* The tick each place last gave a bot for being bad (the spread). */
static uint32_t botHostBadGaveTick[1 + MAX_BOT_HOSTS];
static bool botHostBadGave[1 + MAX_BOT_HOSTS];

/* Bot Hosts on one computer (bot_host_machine.h). The salt round now
 * (botHostSaltSeq counts the rounds) and the server's own answer to it;
 * each host's group; the server's own addresses, read again every
 * BOT_HOST_OWN_IP_TICKS. */
#define BOT_HOST_MACHINE_WAIT_TICKS 250   /* 5 s for the answers */
#define BOT_HOST_OWN_IP_TICKS       500
#define BOT_HOST_OWN_IP_MAX         16
static uint8_t           botHostSalt[MACHINE_SALT_LEN];
static bool              botHostSaltHave;
static uint32_t          botHostSaltSeq;
static uint32_t          botHostSaltTick;
/* Rounds are at least BOT_HOST_SALT_ROUND_GAP_TICKS apart: a host answers
 * at most one salt a second (BOT_HOST_SALT_MIN_GAP_MS) and only an answer to
 * the newest round counts, so two rounds close together would leave the
 * first answer of a host uncounted and its second refused. A round asked
 * for sooner is owed, with the latest reason, and goes out when due. */
#define BOT_HOST_SALT_ROUND_GAP_TICKS 75  /* 1.5 s */
static bool              botHostRoundOwed;
static const char       *botHostRoundOwedWhy = "";
static uint8_t           botHostServerHash[MACHINE_HASH_LEN];
static bool              botHostServerHashHave;
static uint32_t          botHostJoinSeqNext = 1;
static BotHostMachineOut botHostMachine[MAX_BOT_HOSTS];
/* The host's group is decided. Until it is, the host gets no bot: a
 * player's host on the server's computer must never take one. */
static bool              botHostMachineKnown[MAX_BOT_HOSTS];
static char              botHostMachineLogged[1024];
static uint32_t          botHostOwnIp[BOT_HOST_OWN_IP_MAX];
static int               botHostOwnIpCount;
static bool              botHostOwnIpHave;
static uint32_t          botHostOwnIpTick;
/* -bothost-slots. */
static BotHostSlotFlags  botHostSlotFlags;
/* The CTRL_BOT_HOST_ROW_SLOTS values last sent, one per Bot Host row. */
static bool              botHostRowSlotsSentHave[MAX_BOT_HOSTS];
static ControlEvent      botHostRowSlotsSent[MAX_BOT_HOSTS];
/* The game bot limit last logged. */
static int               botHostLimitLogged = -100;
/* Dynamic bot slots (bot_host_link.h; the flags in
 * transportUdpServerSetBotHostDynamic). botHostDynServerMax: the server's
 * ceiling, -1 for this machine's default (botHostDynMachineMax, read
 * once). botHostDynClientStart: a player's computer's start, 0 for its
 * slots. The reserves are percent. botHostDynServerCeil: the server's
 * ceiling at the last placement step. */
static int               botHostDynServerMax = -1;
static int               botHostDynMachineMax = -1;
static int               botHostDynClientStart = BOT_HOST_CLIENT_START_DEFAULT;
static int               botHostDynRaiseReserve =
                             BOT_HOST_RAISE_RESERVE_PCT_DEFAULT;
static int               botHostDynClientReserve =
                             BOT_HOST_CLIENT_RESERVE_PCT_DEFAULT;
/* The free CPU the server keeps for its own bots when a client hosts the
 * game in its own process: the host's Keep CPU free box
 * (transportUdpServerSetOwnReserve). -1: none, so the server keeps
 * -bothost-raise-reserve-pct. */
static int               botHostDynOwnReserve = -1;
static int               botHostDynServerCeil;
/* -bothost-dynamic-above-limit: false (the default) stops each place's
 * live limit at its chosen limit (botHostDynChosen: the lobby's Server max
 * bots or Max bots, or the brain's answer); true gives the old ceilings
 * (botHostDynOldCeil: -botcapacity-max or logical CPUs - 1 for the server,
 * a Bot Host program's --slots-max). botHostDynExtra: the bots a place may
 * take past its live limit when the game's bots have no room under the
 * chosen limits (botHostDynCapExtra); botHostDynExtraLogged: the extras
 * last logged. */
static bool              botHostDynAboveLimit = false;
static int               botHostDynChosen[1 + MAX_BOT_HOSTS];
static int               botHostDynOldCeil[1 + MAX_BOT_HOSTS];
static int               botHostDynExtra[1 + MAX_BOT_HOSTS];
static int               botHostDynExtraLogged[1 + MAX_BOT_HOSTS];
/* The CTRL_BOT_HOST_ROW_LIMITS values last sent, one per Bot Host row. */
static bool              botHostRowLimitsSentHave[MAX_BOT_HOSTS];
static ControlEvent      botHostRowLimitsSent[MAX_BOT_HOSTS];
/* The CTRL_BOT_HOST_BRAIN_NOTE values last sent, one per Bot Host row. */
static bool              botHostRowBrainSentHave[MAX_BOT_HOSTS];
static ControlEvent      botHostRowBrainSent[MAX_BOT_HOSTS];
/* The why of a place under its CPU reserve (botHostPlaceMarkBad). */
static const char        BOT_HOST_WHY_UNDER_RESERVE[] =
                             "under its CPU reserve";

static void botHostOvrEnsure(void) {
    int i;
    if (botHostOvrInit) return;
    botHostOvrInit = true;
    for (i = 0; i <= MAX_BOT_HOSTS; i++) botHostOverrunReset(&botHostOvr[i]);
    for (i = 0; i < MAX_TANKS; i++) botHostOvrSeat[i].owner = -1;
}

/* Place i starts again: a host joined or left. */
static void botHostOvrResetHost(int i) {
    if (i < 0 || i > MAX_BOT_HOSTS) return;
    botHostOvrEnsure();
    botHostOverrunReset(&botHostOvr[i]);
    botHostOvrRefuseWhy[i] = NULL;
    botHostOvrNoBetterHave[i] = false;
    botHostRecHostSent[i] = false;
}

/* A new game, the lobby or the next round: the lowered limits go. The free
 * CPU history and the one-bot cost stay (botHostOverrunNewGame). */
static void botHostRecDecision(int i, uint8_t decision,
                               const BotHostOverrunReport *rep, int seat,
                               int toHost, const char *reason,
                               const BotHostOvrMove *mv);
static const BotHostOverrunCfg *botHostOvrConfig(void);
static void botHostOvrNewGame(void) {
    int i;
    botHostOvrEnsure();
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        int kind = botHostOverrunNewGame(&botHostOvr[i], botHostOvrConfig());
        if (kind != 0 && (i == 0 || udpServer.botHosts[i - 1].connected)) {
            /* Dynamic slots: the limit the game starts at. */
            BotHostOverrunReport rep;
            memset(&rep, 0, sizeof(rep));
            rep.limitBefore = rep.newLimit = botHostOvr[i].limit;
            rep.lowestClean = rep.highestBad = -1;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] dynamic slots: %s starts the game "
                            "at %d bots (%s)",
                            i == 0 ? "the server" : udpServer.botHosts[i - 1].name,
                            botHostOvr[i].limit,
                            kind == BOTHOST_DECISION_LIMIT_CARRY
                            ? "the limit of the last game" : "its start");
            botHostRecDecision(i, (uint8_t)kind, &rep, -1, -1,
                               kind == BOTHOST_DECISION_LIMIT_CARRY
                                   ? "the limit of the last game"
                                   : "its start", NULL);
        }
        botHostOvrRefuseWhy[i] = NULL;
        botHostOvrNoBetterHave[i] = false;
        botHostRecHostSent[i] = false;
    }
    for (i = 0; i < MAX_TANKS; i++) botHostOvrSeat[i].owner = -1;
    botHostNoMoveNewGame(&botHostNoMove);
}

static void botSeatReset(int s, bool noReturn);
static void botHostDrop(ServerSim *sim, int h, const char *why);
static void botSeatFallBack(ServerSim *sim, int s, const char *why,
                            bool tellHost);

static bool botHostAddrEqual(const BoloAddr *a, const BoloAddr *b) {
    return boloAddrEqual(a, b) != 0;
}

static const char *botHostAddrStr(const BoloAddr *a, char *buf, size_t sz) {
    if (!boloAddrFormat(a, buf, sz)) {
        snprintf(buf, sz, "?");
    }
    return buf;
}

/* The IPv4 address (network order) of a plain or mapped IPv4 address, or 0.
 * The -bothosts list and the own-machine test are IPv4. */
static uint32_t botHostV4(const BoloAddr *a) {
    struct in_addr v4;
    if (!boloAddrV4(a, &v4)) return 0;
    return v4.s_addr;
}

/* Compare two byte strings in a time that does not depend on where they
 * first differ. */
static bool botHostBytesEqual(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

/* True when one more refused join may be written to the log: at most 5 in
 * each 10 s. A refused join is one packet from any address, so a line for
 * each would let a sender fill the log. */
static bool botHostRefusalLogOk(void) {
    static uint32_t windowTick;
    static int lines;
    if (udpServer.tickCount - windowTick >= 500u) {
        windowTick = udpServer.tickCount;
        lines = 0;
    }
    return lines++ < 5;
}

int serverFindBotHost(const BoloAddr *addr) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            botHostAddrEqual(&udpServer.botHosts[h].addr, addr)) {
            return h;
        }
    }
    return -1;
}

/* ── The -bothosts list ────────────────────────────────────────────────── */

/* Ticks with no bots wanted (no player, no bot) before a connected host
 * with no seats is let go: 60 s. It announces again, and is invited again
 * once bots are wanted. */
#define BOT_HOST_IDLE_RELEASE_TICKS 3000

/* True when a host at ip, listening on port, may be heard. *entry is its
 * list entry, or -1 when the server has no list (a key only). */
static bool botHostListed(uint32_t ip, uint16_t port, int *entry) {
    *entry = -1;
    if (udpServer.botHostAllowCount == 0) return true;
    *entry = botHostAllowFind(udpServer.botHostAllow,
                              udpServer.botHostAllowCount, ip, port);
    return *entry >= 0;
}

/* Any entry with this address, whatever its port: a host's bot connections
 * come from ports of their own. */
static bool botHostIpListed(uint32_t ip) {
    int i;
    if (udpServer.botHostAllowCount == 0) return true;
    for (i = 0; i < udpServer.botHostAllowCount; i++) {
        if (udpServer.botHostAllow[i].ip == ip) return true;
    }
    return false;
}

/* A key, a list or a pool is set: hosts other than the players' own may
 * join and announce. */
static bool botHostOpenToAll(void) {
    return udpServer.botHostKey[0] != '\0' ||
           udpServer.botHostAllowCount > 0 || serverBotPoolKey() != NULL;
}

/* The address a and the port a host listens on, for the announce limit. */
static void botHostLimitKey(const BoloAddr *a, uint16_t port,
                            uint8_t key[BOT_POOL_ADDR_KEY_LEN]) {
    const uint8_t *v6;
    memset(key, 0, BOT_POOL_ADDR_KEY_LEN);
    if (boloAddrV4Bytes(a, key + 1)) {
        key[0] = 4;
    } else if ((v6 = boloAddrV6Bytes(a)) != NULL) {
        key[0] = 6;
        memcpy(key + 1, v6, 16);
    }
    key[17] = (uint8_t)(port >> 8);
    key[18] = (uint8_t)port;
}

/* The player that owns host h is still on the connection it had when the
 * host joined. */
static bool botHostOwnerHere(int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    const UdpServerClient *c;
    if (!hc->playerHost) return true;
    if (hc->ownerSlot >= MAX_TANKS) return false;
    c = &udpServer.clients[hc->ownerSlot];
    return c->connected && !c->botSlot && c->connId == hc->ownerConnId;
}

/* Log a host that is not on the list, once per address. When the table
 * of logged addresses is full, one more line says so and no other
 * address is logged, so unlisted datagrams cannot fill the log. */
static bool botHostIgnoredFullLogged;
static void botHostLogIgnored(const BoloAddr *from, const char *what) {
    char addr[48];
    int i;
    for (i = 0; i < udpServer.botHostIgnoredCount; i++) {
        if (botHostAddrEqual(&udpServer.botHostIgnored[i], from)) return;
    }
    if (udpServer.botHostIgnoredCount >=
        (int)(sizeof(udpServer.botHostIgnored) /
              sizeof(udpServer.botHostIgnored[0]))) {
        if (!botHostIgnoredFullLogged) {
            botHostIgnoredFullLogged = true;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] %d addresses not on the -bothosts "
                            "list were logged; no more are logged",
                            udpServer.botHostIgnoredCount);
        }
        return;
    }
    udpServer.botHostIgnored[udpServer.botHostIgnoredCount++] = *from;
    WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                    "[bothost] %s from %s ignored: not on the -bothosts list "
                    "(logged once)", what,
                    botHostAddrStr(from, addr, sizeof(addr)));
    WB_LOG_WARN(WB_LOG_CAT_NET, "[bothost] %s from %s ignored: not listed",
                what, addr);
}

/* The connected host that listens at addr, or -1. */
static int botHostFindByListen(const BoloAddr *addr) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            boloAddrPort(&udpServer.botHosts[h].listenAddr) != 0 &&
            botHostAddrEqual(&udpServer.botHosts[h].listenAddr, addr)) {
            return h;
        }
    }
    return -1;
}

/* Where list entry i listens. */
static void botHostEntryAddr(int i, BoloAddr *out) {
    struct in_addr v4;
    v4.s_addr = udpServer.botHostAllow[i].ip;
    boloAddrFromV4(v4, (uint16_t)(udpServer.botHostAllow[i].port != 0
                                      ? udpServer.botHostAllow[i].port
                                      : BOT_HOST_DEFAULT_LISTEN_PORT),
                   out);
}

/* The server wants bots run when it is in the lobby or a game and holds a
 * player or a bot. *humans is the players connected. */
static bool botHostWanted(ServerSim *sim, int *humans) {
    ServerState st = serverSimGetState(sim);
    int s, people = 0, bots = 0;
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.clients[s].connected && !udpServer.clients[s].botSlot) {
            people++;
        }
        if (botManagerIsBot(sim, (BYTE)s)) bots++;
    }
    if (humans != NULL) *humans = people;
    if (st != serverStateLobby && st != serverStateCountdown &&
        st != serverStateRunning) {
        return false;
    }
    return people > 0 || bots > 0;
}

/* Who asks for one of the MAX_BOT_HOSTS places. */
typedef enum {
    BOT_HOST_PLACE_CHILD,     /* the server's own child */
    BOT_HOST_PLACE_PLAYER,    /* a player's own host */
    BOT_HOST_PLACE_PROGRAM,   /* a host of the key or the list */
    BOT_HOST_PLACE_POOL       /* a host of the bot pool, not on the list */
} BotHostPlaceKind;

/* The places the hosts of the bot pool leave to the players' own hosts.
 * Every host of a pool joins every server of it, so without this a large
 * pool would take them all. */
#define BOT_HOST_PLAYER_PLACES 2

/* A free place for a host of this kind, or -1. The server's own child can
 * have any. The others leave one to the child while it is wanted and not
 * connected (it may be starting again after a crash), and a pool host also
 * leaves BOT_HOST_PLAYER_PLACES to the players' hosts, less those that are
 * connected. */
static int botHostFreePlace(BotHostPlaceKind kind) {
    int h, first = -1, freePlaces = 0, players = 0, keep = 0;
    bool child = false;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) {
            if (first < 0) first = h;
            freePlaces++;
        } else if (hc->localChild) {
            child = true;
        } else if (hc->playerHost) {
            players++;
        }
    }
    if (kind != BOT_HOST_PLACE_CHILD && udpServer.dsChildWanted && !child) {
        keep++;
    }
    if (kind == BOT_HOST_PLACE_POOL && !udpServer.noPlayerBotHosts &&
        players < BOT_HOST_PLAYER_PLACES) {
        keep += BOT_HOST_PLAYER_PLACES - players;
    }
    return freePlaces > keep ? first : -1;
}

/* Ask every listed host that is not connected whether it has free slots.
 * A host with free slots answers with an ANNOUNCE, which the server
 * answers with an INVITE. */
static void botHostSendQueries(const char *why) {
    int i, sent = 0;
    for (i = 0; i < udpServer.botHostAllowCount; i++) {
        BoloAddr to;
        uint8_t buf[PACKET_HEADER_SIZE + BOT_HOST_LINK_SHORT_LEN];
        botHostEntryAddr(i, &to);
        if (botHostFindByListen(&to) >= 0) continue;
        packHeader(buf, PACKET_BOT_HOST_QUERY, 0);
        buf[PACKET_HEADER_SIZE] = BOT_HOST_LINK_PROTO;
        srvSendTo(buf, sizeof(buf), &to);
        sent++;
    }
    if (sent > 0) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] asking %d listed Bot Host%s for free slots "
                        "(%s)", sent, sent == 1 ? "" : "s", why);
    }
}

static int botHostUsedSlots(int h) {
    int s, used = 0;
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL &&
            udpServer.botSeats[s].host == h) {
            used++;
        }
    }
    return used;
}

bool serverBotHostIdleReleasable(int h) {
    const BotHostConn *hc;
    if (h < 0 || h >= MAX_BOT_HOSTS) return false;
    hc = &udpServer.botHosts[h];
    /* The server's own child stays: it is connected with no bots when the
     * game has none, and a kick only makes it join again. A host sending
     * recordings stays until it is done. */
    if (!hc->connected || hc->playerHost || hc->localChild) return false;
    return botHostUsedSlots(h) == 0 && !serverBotRecBusy(h);
}

/* bot_host_pool.h has the sizes of a join's fields under names of its own. */
BOLO_STATIC_ASSERT(BOT_POOL_JOIN_PROOF_LEN == JOIN_BOT_HOST_KEY_LEN,
                   bot_pool_join_proof_len_drift);
BOLO_STATIC_ASSERT(BOT_POOL_JOIN_COOKIE_LEN == JOIN_COOKIE_LEN,
                   bot_pool_join_cookie_len_drift);
BOLO_STATIC_ASSERT(BOT_POOL_JOIN_TAIL_LEN == 1 + JOIN_BOT_HOST_NAME_LEN + 2,
                   bot_pool_join_tail_len_drift);

/* ── Brain sync ────────────────────────────────────────────────────────── */

/* The sync limits, BOT_HOST_SYNC_LIMIT_TICKS (60 s) and
 * BOT_HOST_SYNC_STALL_TICKS (10 s with no progress), are in
 * bot_host_link.h. Its row states are the lobby's BOT_HOST_SYNC_* states. */
BOLO_STATIC_ASSERT((int)BOT_HOST_SYNC_ROW_WAITING -
                       (int)BOT_HOST_SYNC_WAITING == 0,
                   bot_host_sync_row_waiting_drift);
BOLO_STATIC_ASSERT((int)BOT_HOST_SYNC_ROW_SYNCING -
                       (int)BOT_HOST_SYNC_SYNCING == 0,
                   bot_host_sync_row_syncing_drift);
BOLO_STATIC_ASSERT((int)BOT_HOST_SYNC_ROW_READY -
                       (int)BOT_HOST_SYNC_READY == 0,
                   bot_host_sync_row_ready_drift);
BOLO_STATIC_ASSERT((int)BOT_HOST_SYNC_ROW_LATE -
                       (int)BOT_HOST_SYNC_LATE == 0,
                   bot_host_sync_row_late_drift);
/* Ticks between looks at the brain files in the lobby, so a file changed
 * there reaches the hosts before the game starts. */
#define BOT_HOST_MANIFEST_POLL_TICKS 250

/* Drop the file being sent, the files asked for, and the packed stream
 * and its requests. */
static void botHostFileReset(BotHostConn *hc) {
    SDL_free(hc->fileData);
    hc->fileData = NULL;
    hc->fileSending = false;
    hc->fileOffset = 0;
    hc->fileSize = 0;
    hc->fileReqCount = 0;
    hc->fileReqTaken = 0;
    brainPackWriterFree(hc->packW);
    hc->packW = NULL;
    SDL_free(hc->packData);
    hc->packData = NULL;
    hc->packFileOpen = false;
    hc->packQueue = 0;
    hc->packReqs = 0;
    memset(hc->packReqSeen, 0, sizeof(hc->packReqSeen));
    hc->packFilesAll = hc->packFilesSent = 0;
    hc->packFromInstall = hc->packFromCache = 0;
    hc->packRaw = hc->packComp = 0;
    hc->packLogged = false;
    memset(hc->brainInPlace, 0, sizeof(hc->brainInPlace));
    memset(hc->brainNoteHave, 0, sizeof(hc->brainNoteHave));
}

/* The host holds every file of the current manifest. */
static bool botHostSynced(int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    return hc->connected && udpServer.brainManifestGen != 0 &&
           hc->syncReady && hc->syncGen == udpServer.brainManifestGen;
}

/* The host may be given bots now: it holds the brain files and is not
 * skipped for this game. */
static bool botHostTakesBots(ServerSim *sim, int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    if (!botHostSynced(h)) return false;
    if (hc->skipGame && botManagerGameStarts(sim) <= hc->skipUntilStarts) {
        return false;
    }
    return true;
}

static bool botHostSendEvent(int h, const ControlEvent *evt);

/* The slots host h may be given: what it offers, lowered by its row's
 * override, and 0 when another host on its computer (or the server, for a
 * player's host) has them. The server's own child is also capped at the
 * server's slots (botHostChildSlots): those count the server's process and
 * the child together. */
static int botHostEffSlots(int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    int slots;
    if (!hc->connected) return 0;
    slots = botHostMachineSlots(botHostMachineKnown[h], &botHostMachine[h],
                                botHostSlotsEffective((int)hc->slots,
                                                      hc->slotOvr.override));
    if (hc->localChild) {
        /* The last server slots worked out (botHostServerSlots); -1
         * before the first: no cap until then. */
        slots = botHostChildSlots(slots, botHostSrvSlots.logged);
    }
    return slots;
}

/* The bots of the game: the bot seats, fielded or held for the start. */
static int botHostGameBots(ServerSim *sim) {
    int s, n = 0;
    if (sim == NULL) return 0;
    for (s = 0; s < MAX_TANKS; s++) {
        if (serverSimIsBot(sim, (BYTE)s)) n++;
    }
    return n;
}

/* Host h needs the brain files before the game can start: the game has a
 * bot and h offers a slot. With no sim known it does, as before. */
static bool botHostNeedsFiles(ServerSim *sim, int h) {
    if (sim == NULL) return true;
    return botHostSyncNeeded(botHostGameBots(sim), botHostEffSlots(h));
}

/* Host h was late for the files and sits out this game (or the next one,
 * when it was late in the lobby). */
static bool botHostSkipsGame(ServerSim *sim, int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    return hc->skipGame && sim != NULL &&
           botManagerGameStarts(sim) <= hc->skipUntilStarts;
}

/* The server's own IPv4 addresses (network order), for the address check
 * of the same-computer groups. */
static void botHostOwnIpsRefresh(void) {
    if (botHostOwnIpHave &&
        udpServer.tickCount - botHostOwnIpTick < BOT_HOST_OWN_IP_TICKS) {
        return;
    }
    botHostOwnIpHave = true;
    botHostOwnIpTick = udpServer.tickCount;
    botHostOwnIpCount = 0;
#ifdef _WIN32
    {
        SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock != INVALID_SOCKET) {
            INTERFACE_INFO list[BOT_HOST_OWN_IP_MAX];
            DWORD got = 0;
            if (WSAIoctl(sock, SIO_GET_INTERFACE_LIST, NULL, 0, list,
                         sizeof(list), &got, NULL, NULL) != SOCKET_ERROR) {
                int n = (int)(got / sizeof(INTERFACE_INFO)), i;
                for (i = 0; i < n && botHostOwnIpCount < BOT_HOST_OWN_IP_MAX;
                     i++) {
                    const struct sockaddr_in *a =
                        (const struct sockaddr_in *)&list[i].iiAddress;
                    if (a->sin_family != AF_INET) continue;
                    botHostOwnIp[botHostOwnIpCount++] = a->sin_addr.s_addr;
                }
            }
            closesocket(sock);
        }
    }
#else
    {
        struct ifaddrs *ifap = NULL, *ifa;
        if (getifaddrs(&ifap) == 0) {
            for (ifa = ifap; ifa != NULL &&
                             botHostOwnIpCount < BOT_HOST_OWN_IP_MAX;
                 ifa = ifa->ifa_next) {
                if (ifa->ifa_addr == NULL ||
                    ifa->ifa_addr->sa_family != AF_INET) {
                    continue;
                }
                botHostOwnIp[botHostOwnIpCount++] =
                    ((const struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr;
            }
            freeifaddrs(ifap);
        }
    }
#endif
}

/* A new salt round: every host is sent a new salt, and the server works
 * out its own answer. A host keeps its group until the answers are in. */
static void botHostMachineRoundNow(const char *why) {
    ControlEvent evt;
    uint8_t id[MACHINE_ID_LEN];
    int h, sent = 0;
    if (!machineRandomBytes(botHostSalt, sizeof(botHostSalt))) {
        botHostSaltHave = false;
        return;
    }
    botHostSaltHave = true;
    botHostSaltSeq++;
    botHostSaltTick = udpServer.tickCount;
    {
        static bool dirLogged = false;
        botHostServerHashHave = machineIdGet(id);
        if (!dirLogged) {
            dirLogged = true;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] same-computer check: machine id %s "
                            "(folder \"%s\")",
                            botHostServerHashHave ? "read" : "missing", machineIdDir());
        }
    }
    if (botHostServerHashHave) {
        machineIdHashSalt(id, botHostSalt, botHostServerHash);
    }
    memset(id, 0, sizeof(id));
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_MACHINE_SALT;
    memcpy(evt.u.botHostMachineSalt.salt, botHostSalt, sizeof(botHostSalt));
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (!udpServer.botHosts[h].connected) continue;
        (void)botHostSendEvent(h, &evt);
        sent++;
    }
    if (sent > 0) {
        WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] same-computer check: new salt "
                    "for %d hosts (%s)", sent, why);
    }
}

/* A salt round now, or owed until BOT_HOST_SALT_ROUND_GAP_TICKS have
 * passed since the last one (botHostMachineRoundDue sends it). */
static void botHostMachineRound(const char *why) {
    if (botHostSaltHave &&
        udpServer.tickCount - botHostSaltTick < BOT_HOST_SALT_ROUND_GAP_TICKS) {
        botHostRoundOwed = true;
        botHostRoundOwedWhy = why;
        return;
    }
    botHostRoundOwed = false;
    botHostMachineRoundNow(why);
}

/* Each tick: the owed round, once it is due. */
static void botHostMachineRoundDue(void) {
    if (!botHostRoundOwed) return;
    if (botHostSaltHave &&
        udpServer.tickCount - botHostSaltTick < BOT_HOST_SALT_ROUND_GAP_TICKS) {
        return;
    }
    botHostRoundOwed = false;
    botHostMachineRoundNow(botHostRoundOwedWhy);
}

static void botHostMachineName(int h, char *out, size_t sz) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    if (hc->playerHost) {
        SDL_snprintf(out, sz, "player %u's Bot Host \"%s\"",
                     (unsigned)hc->ownerSlot, hc->name);
    } else {
        SDL_snprintf(out, sz, "Bot Host \"%s\"", hc->name);
    }
}

static const char *botHostMachineHow(int h) {
    return botHostMachine[h].how == BOT_HOST_MACHINE_HOW_ADDRESS
               ? "by its address" : "by its machine token";
}

/* One console line per group, when the groups change. */
static void botHostMachineLog(void) {
    char text[sizeof(botHostMachineLogged)];
    char nm[96], part[256];
    int h, k;
    text[0] = '\0';
    {
        bool any = false;
        char line[700] = "[bothost] same computer as the server:";
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            if (!udpServer.botHosts[h].connected ||
                botHostMachine[h].kind != BOT_HOST_MACHINE_SERVER) {
                continue;
            }
            botHostMachineName(h, nm, sizeof(nm));
            SDL_snprintf(part, sizeof(part), "%s %s (%s, %s)", any ? "," : "",
                         nm, botHostMachineHow(h),
                         botHostMachine[h].zero ? "0 bots"
                                                : "a listed host keeps its slots");
            SDL_strlcat(line, part, sizeof(line));
            any = true;
        }
        if (any) {
            SDL_strlcat(text, line, sizeof(text));
            SDL_strlcat(text, "\n", sizeof(text));
        }
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        bool any = false;
        char line[700];
        if (!udpServer.botHosts[h].connected ||
            botHostMachine[h].kind != BOT_HOST_MACHINE_ALONE ||
            botHostMachine[h].how != BOT_HOST_MACHINE_HOW_TOKEN) {
            continue;
        }
        botHostMachineName(h, nm, sizeof(nm));
        SDL_snprintf(line, sizeof(line), "[bothost] same computer: %s (by its "
                     "machine token, keeps its slots)", nm);
        for (k = 0; k < MAX_BOT_HOSTS; k++) {
            if (!udpServer.botHosts[k].connected ||
                botHostMachine[k].kind != BOT_HOST_MACHINE_HOST ||
                botHostMachine[k].other != h) {
                continue;
            }
            botHostMachineName(k, nm, sizeof(nm));
            SDL_snprintf(part, sizeof(part), ", %s (%s, 0 bots)", nm,
                         botHostMachineHow(k));
            SDL_strlcat(line, part, sizeof(line));
            any = true;
        }
        if (any) {
            SDL_strlcat(text, line, sizeof(text));
            SDL_strlcat(text, "\n", sizeof(text));
        }
    }
    if (strcmp(text, botHostMachineLogged) == 0) return;
    SDL_strlcpy(botHostMachineLogged, text, sizeof(botHostMachineLogged));
    if (text[0] == '\0') {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] same computer: no Bot Hosts share a "
                        "computer now");
    } else {
        /* One console line for each line of text. */
        char *p = text;
        while (*p != '\0') {
            char *nl = strchr(p, '\n');
            if (nl != NULL) *nl = '\0';
            WB_CONSOLE_INFO(WB_LOG_CAT_NET, "%s", p);
            if (nl == NULL) break;
            p = nl + 1;
        }
    }
}

/* For each host grouped with another by its answer: the connection id that
 * other host had then (botHostMachine[h].other is only a slot index). */
static uint64_t botHostMachineOtherConn[MAX_BOT_HOSTS];

/* The groups of hosts on one computer, from the address check and the
 * answers to the salt round. While answers are still to come (at most
 * BOT_HOST_MACHINE_WAIT_TICKS) each known host keeps its group, and a new
 * host is decided at once only when it is on the server's computer; a new
 * host not decided gets no bot. After the wait a host with no answer
 * counts as another computer. */
static void botHostMachineUpdate(void) {
    BotHostMachineIn in[MAX_BOT_HOSTS];
    BotHostMachineOut prev[MAX_BOT_HOSTS];
    bool prevKnown[MAX_BOT_HOSTS];
    bool kept[MAX_BOT_HOSTS] = {false};
    bool all = true, otherComputer, waiting;
    int h;
    botHostOwnIpsRefresh();
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected || hc->localChild) continue;
        if (!hc->machineHave || hc->machineSeq != botHostSaltSeq) all = false;
    }
    /* An owed round counts as waiting: a host that joined after the last
     * round has had no salt yet, and the wait for answers starts again when
     * the owed round goes out. */
    waiting = !all && botHostSaltHave &&
              (botHostRoundOwed ||
               udpServer.tickCount - botHostSaltTick <
                   BOT_HOST_MACHINE_WAIT_TICKS);
    memset(in, 0, sizeof(in));
    otherComputer = botHostTestOtherComputer;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        if (hc->localChild) continue;   /* set after the step */
        in[h].present = true;
        in[h].playerHost = hc->playerHost;
        in[h].addrServer = !otherComputer && botHostAddrIsServerMachine(
            botHostV4(&hc->addr), botHostOwnIp, botHostOwnIpCount);
        in[h].hashHave = hc->machineHave && hc->machineSeq == botHostSaltSeq;
        memcpy(in[h].hash, hc->machineHash, sizeof(in[h].hash));
        in[h].joinSeq = hc->joinSeq;
        in[h].offered = botHostSlotsEffective((int)hc->slots,
                                              hc->slotOvr.override);
    }
    memcpy(prev, botHostMachine, sizeof(prev));
    memcpy(prevKnown, botHostMachineKnown, sizeof(prevKnown));
    botHostMachineStep(in, MAX_BOT_HOSTS,
                       botHostServerHashHave && !otherComputer
                           ? botHostServerHash : NULL,
                       waiting, botHostMachine, botHostMachineKnown);
    /* A host answers a limited number of salts on one connection
     * (BOT_HOST_SALT_MAX_PER_CONN). One that answered an earlier round and
     * not this one keeps the 0 slots its answer gave it, so two hosts on
     * one computer do not both get slots when the answers stop. It gets
     * slots again when the host it was grouped with has left. */
    for (h = 0; !waiting && h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected || hc->localChild || !prevKnown[h]) continue;
        if (!hc->machineHave || hc->machineSeq == botHostSaltSeq) continue;
        {
            /* The host it was grouped with: the same connection as then
             * (a slot can be taken by another host), and one that still
             * offers slots, as a lead that offers none gives the lead to
             * the other host of its computer. */
            int o = prev[h].other;
            bool otherHere = o >= 0 && o < MAX_BOT_HOSTS &&
                udpServer.botHosts[o].connected &&
                udpServer.botHosts[o].connId == botHostMachineOtherConn[h] &&
                botHostSlotsEffective((int)udpServer.botHosts[o].slots,
                    udpServer.botHosts[o].slotOvr.override) > 0;
            if (!botHostMachineKeepsZero(&prev[h], &botHostMachine[h],
                                         otherHere)) {
                continue;
            }
            botHostMachine[h] = prev[h];
            kept[h] = true;
        }
    }
    /* The connection each grouped host's lead had when the group was made. */
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        int o = botHostMachine[h].other;
        if (kept[h]) continue;
        botHostMachineOtherConn[h] =
            (o >= 0 && o < MAX_BOT_HOSTS && udpServer.botHosts[o].connected)
                ? udpServer.botHosts[o].connId : 0;
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        /* The server's own child is the server's own process: never in a
         * group, never 0 slots. */
        if (!udpServer.botHosts[h].connected ||
            !udpServer.botHosts[h].localChild) {
            continue;
        }
        botHostMachine[h].kind = BOT_HOST_MACHINE_SERVER;
        botHostMachine[h].other = -1;
        botHostMachine[h].how = BOT_HOST_MACHINE_HOW_ADDRESS;
        botHostMachine[h].zero = false;
        botHostMachineKnown[h] = true;
    }
    if (!waiting) botHostMachineLog();
}

/* A player's host found on the server's computer is told so, once a
 * connection (CTRL_BOT_HOST_SAME_SERVER): it stops for this join, and the
 * server sends it no more brain files. */
static void botHostTellSameServer(void) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        ControlEvent evt;
        if (!hc->connected || !hc->playerHost) continue;
        if (!botHostMachineTellSameServer(botHostMachineKnown[h],
                                          &botHostMachine[h],
                                          hc->sameServerSent)) {
            continue;
        }
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_BOT_HOST_SAME_SERVER;
        evt.u.botHostSameServer.kind = BOT_HOST_MACHINE_SERVER;
        if (!botHostSendEvent(h, &evt)) continue;   /* again next tick */
        hc->sameServerSent = true;
        botHostFileReset(hc);
        hc->manifestOwed = false;
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] player %u's Bot Host \"%s\" is on the "
                        "server's computer (%s): it was told to stop for "
                        "this join",
                        (unsigned)hc->ownerSlot, hc->name,
                        botHostMachine[h].how == BOT_HOST_MACHINE_HOW_ADDRESS
                        ? "by its address" : "by its machine token");
    }
}

/* The game bot limit: the server's bot slots plus each host that takes
 * bots; a host on a computer another counts, an opted-out host and one
 * still getting ready count 0. */
static void botHostUpdateGameBotLimit(ServerSim *sim) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    int counted[MAX_BOT_HOSTS], h, limit, serverCap;
    bool any = false;
    botHostOvrEnsure();
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        counted[h] = 0;
        if (!udpServer.botHosts[h].connected) continue;
        any = true;
        /* The server's own child runs on the server's own slots. */
        if (udpServer.botHosts[h].localChild) continue;
        if (botHostTakesBots(sim, h)) {
            /* Dynamic slots: the live limit, not the ceiling. */
            counted[h] = botHostEffSlots(h);
            if (botHostOverrunDynamic(&botHostOvr[h + 1], cfg)) {
                counted[h] = botHostOverrunLimit(&botHostOvr[h + 1],
                                                 counted[h]);
            }
        }
    }
    serverCap = serverSimGetHostBotCapacity(sim);
    if (botHostNoLocal) {
        /* -bothostsonly: the server runs no bot, dynamic slots or not. */
        serverCap = 0;
    } else if (serverCap >= 0 && botHostOverrunDynamic(&botHostOvr[0], cfg) &&
        botHostOvr[0].limit > serverCap) {
        /* The server's live limit went above its slots. */
        serverCap = botHostOvr[0].limit;
    }
    limit = botHostGameBotLimit(serverCap, counted, MAX_BOT_HOSTS);
    serverSimSetGameBotLimit(sim, limit, any);
    if (!any) limit = serverCap;
    if (limit != botHostLimitLogged) {
        char hosts[256] = "";
        botHostLimitLogged = limit;
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            char part[64];
            if (!udpServer.botHosts[h].connected) continue;
            SDL_snprintf(part, sizeof(part), "%s\"%s\" %d", hosts[0] ? ", " : "",
                         udpServer.botHosts[h].name, counted[h]);
            SDL_strlcat(hosts, part, sizeof(hosts));
        }
        if (limit == SERVER_HOST_BOT_CAPACITY_NONE) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] game bot limit: none (the server has no "
                            "bot limit)");
        } else if (limit == SERVER_HOST_BOT_CAPACITY_MEASURING) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] game bot limit: held while the CPU test "
                            "runs");
        } else {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] game bot limit: %d (the server %d%s%s)",
                            limit, serverCap < 0 ? 0 : serverCap,
                            hosts[0] ? ", hosts: " : "", hosts);
        }
    }
}

static void botHostFillRowSlots(int h, ControlEvent *evt) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_ROW_SLOTS;
    evt->u.botHostRowSlots.idx = (uint8_t)h;
    evt->u.botHostRowSlots.machineKind = botHostMachine[h].kind;
    evt->u.botHostRowSlots.machineOther =
        botHostMachine[h].other >= 0 ? (uint8_t)botHostMachine[h].other
                                     : (uint8_t)BOT_HOST_MACHINE_OTHER_NONE;
    evt->u.botHostRowSlots.zero = botHostMachine[h].zero ? 1u : 0u;
    evt->u.botHostRowSlots.slotOverride =
        hc->slotOvr.override < 0 ? (uint8_t)BOT_HOST_SLOT_OVERRIDE_NONE
                                 : (uint8_t)hc->slotOvr.override;
    evt->u.botHostRowSlots.slotLocked = hc->slotOvr.locked ? 1u : 0u;
    evt->u.botHostRowSlots.floor = (uint8_t)botHostFloor[h + 1];
    evt->u.botHostRowSlots.bots = (uint8_t)botHostFloorBots[h + 1];
}

bool transportUdpServerAddBotHostSlots(const char *arg, char *err,
                                       size_t errSz) {
    return botHostSlotFlagsAdd(&botHostSlotFlags, arg, err, errSz);
}

int serverBotHostSetSlotOverride(ServerSim *sim, int row, int value,
                                 int player) {
    BotHostConn *hc;
    (void)sim;
    if (row < 0 || row >= MAX_BOT_HOSTS) return BOT_HOST_SLOT_SET_INVALID;
    hc = &udpServer.botHosts[row];
    if (!hc->connected) return BOT_HOST_SLOT_SET_INVALID;
    if (!botHostSlotSetAllowed(hc->playerHost, (int)hc->ownerSlot, player)) {
        /* A dedicated host's Max bots is its own; a player's computer is
         * changed only by that player. */
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\": slot change by player "
                        "%d refused (%s)",
                        hc->name, player,
                        hc->playerHost ? "not the owner" : "a dedicated Bot Host");
        return BOT_HOST_SLOT_SET_NOT_OWNER;
    }
    if (hc->slotOvr.locked) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\": slot change by player %d "
                        "refused (set by -bothost-slots)",
                        hc->name, player);
        return BOT_HOST_SLOT_SET_LOCKED;
    }
    /* Only a player's own computer gets here, and its Max bots is the
     * off switch: botHostMaxSlotsFloor gives it no floor, so no value is
     * refused for one. The bots over the new value go back to the
     * server. */
    if (value >= 0 && value <= MAX_TANKS &&
        botHostSlotFloorRefuses(value,
                                botHostMaxSlotsFloor(hc->playerHost,
                                                     botHostFloor[row + 1]),
                                botHostEffSlots(row))) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\": slot change to %d by "
                        "player %d refused (it runs %d bots and the other "
                        "places have room for %d of them, so the lowest is "
                        "%d)",
                        hc->name, value, player, botHostFloorBots[row + 1],
                        botHostFloorBots[row + 1] - botHostFloor[row + 1],
                        botHostFloor[row + 1]);
        return BOT_HOST_SLOT_SET_FLOOR;
    }
    if (!botHostSlotOverrideSet(&hc->slotOvr, (int)hc->slots, value)) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\": slot change to %d by "
                        "player %d refused (it offers %u)",
                        hc->name, value, player, (unsigned)hc->slots);
        return BOT_HOST_SLOT_SET_INVALID;
    }
    if (hc->slotOvr.override < 0) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\": player %d takes off its "
                        "slot limit (it offers %u)",
                        hc->name, player, (unsigned)hc->slots);
    } else {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\": player %d limits it to %d "
                        "slots (it offers %u)",
                        hc->name, player, hc->slotOvr.override,
                        (unsigned)hc->slots);
    }
    return BOT_HOST_SLOT_SET_OK;
}

/* The most files botHostRefreshManifest names for one new generation. */
#define BOT_HOST_DIFF_LINES 5

/* Make the brain manifest again from the brain folders. When it differs
 * from the one the hosts have, it gets the next generation and every
 * connected host is sent it. */
static void botHostRefreshManifest(ServerSim *sim, const char *why) {
    BrainSyncManifest next;
    BrainSyncDiff diff[BOT_HOST_DIFF_LINES];
    uint8_t *blob, *blob2;
    size_t blobLen = 0, blob2Len = 0;
    uint32_t files = 0, bytes = 0;
    char hex[17];
    int b, h, diffCount = 0;
    bool hadGen = udpServer.brainManifestGen != 0;
    bool modeChanged = false;

    brainSyncBuildManifest(&next, botManagerDefaultDebugMode(sim),
                           &udpServer.brainManifest);
    next.noCode = !botHostCodeCustom;
    if (udpServer.brainManifestGen != 0 &&
        next.version == udpServer.brainManifest.version &&
        next.noCode == udpServer.brainManifest.noCode) {
        /* Same files and the same -bothost-code. Keep the new list for its
         * change times. The first manifest is made at server start, before
         * -bothost-code is read, so a custom server gets a new generation
         * here. */
        brainSyncFree(&udpServer.brainManifest);
        udpServer.brainManifest = next;
        return;
    }
    blob = brainSyncManifestEncode(&next, &blobLen);
    blob2 = brainSyncManifestEncodeV2(&next, &blob2Len);
    if (blob == NULL || blob2 == NULL) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] the brain file list is too large to send; "
                        "Bot Hosts keep the last one");
        free(blob);
        free(blob2);
        brainSyncFree(&next);
        return;
    }
    /* What made the new generation, against the list the hosts have. The
     * first generation has no list before it. */
    if (hadGen) {
        diffCount = brainSyncManifestDiff(&udpServer.brainManifest, &next,
                                          diff, BOT_HOST_DIFF_LINES);
        modeChanged = next.noCode != udpServer.brainManifest.noCode ||
                      next.debugMode != udpServer.brainManifest.debugMode;
    }
    brainSyncFree(&udpServer.brainManifest);
    udpServer.brainManifest = next;
    free(udpServer.brainManifestBlob);
    udpServer.brainManifestBlob = blob;
    udpServer.brainManifestBlobLen = blobLen;
    free(udpServer.brainManifestBlob2);
    udpServer.brainManifestBlob2 = blob2;
    udpServer.brainManifestBlob2Len = blob2Len;
    udpServer.brainManifestGen++;
    if (udpServer.brainManifestGen == 0) udpServer.brainManifestGen = 1;
    for (b = 0; b < next.brainCount; b++) {
        files += (uint32_t)next.brains[b].fileCount;
        bytes += next.brains[b].totalBytes;
    }
    brainSyncVersionHex(next.version, hex);
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] brain files (%s): %d brains, %u files, %u "
                    "bytes, version %s, generation %u",
                    why, next.brainCount, (unsigned)files, (unsigned)bytes, hex,
                    (unsigned)udpServer.brainManifestGen);
    for (b = 0; b < diffCount && b < BOT_HOST_DIFF_LINES; b++) {
        const BrainSyncDiff *d = &diff[b];
        char oldHex[17], newHex[17];
        brainSyncVersionHex(d->oldHash, oldHex);
        brainSyncVersionHex(d->newHash, newHex);
        if (d->kind == BRAIN_SYNC_DIFF_ADDED) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost]   generation %u: \"%s/%s\" added "
                            "(%u bytes, hash %s)",
                            (unsigned)udpServer.brainManifestGen, d->brain, d->path,
                            (unsigned)d->newSize, newHex);
        } else if (d->kind == BRAIN_SYNC_DIFF_REMOVED) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost]   generation %u: \"%s/%s\" removed "
                            "(was %u bytes, hash %s)",
                            (unsigned)udpServer.brainManifestGen, d->brain, d->path,
                            (unsigned)d->oldSize, oldHex);
        } else {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost]   generation %u: \"%s/%s\" changed "
                            "(%u bytes, hash %s -> %u bytes, hash %s)",
                            (unsigned)udpServer.brainManifestGen, d->brain, d->path,
                            (unsigned)d->oldSize, oldHex, (unsigned)d->newSize,
                            newHex);
        }
    }
    if (diffCount > BOT_HOST_DIFF_LINES) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost]   generation %u: and %d more files",
                        (unsigned)udpServer.brainManifestGen,
                        diffCount - BOT_HOST_DIFF_LINES);
    }
    if (hadGen && modeChanged) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost]   generation %u: the brain debug mode or "
                        "-bothost-code changed",
                        (unsigned)udpServer.brainManifestGen);
    }
    for (b = 0; b < next.brainCount; b++) {
        brainSyncVersionHex(next.brains[b].version, hex);
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost]   brain \"%s\": %d files, %u bytes, "
                        "version %s",
                        next.brains[b].name, next.brains[b].fileCount,
                        (unsigned)next.brains[b].totalBytes, hex);
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        botHostFileReset(hc);
        hc->manifestOwed = true;
        botHostSyncWatchStart(&hc->syncWatch, udpServer.brainManifestGen,
                              udpServer.tickCount);
        /* A host that sits out this game for a limit stays out of it
         * (botHostSkipsGame): the row shows it late, and the lobby does
         * not wait for it again. */
        hc->syncLate = false;
        hc->syncDone = 0;
        hc->syncTotal = 0;
    }
}

/* "1.42 MB" or "812.0 KB" (1 MB = 1,000,000 bytes). */
static void botHostBytesText(uint64_t n, char *out, size_t sz) {
    if (n >= 1000000u) {
        SDL_snprintf(out, sz, "%.2f MB", (double)n / 1e6);
    } else {
        SDL_snprintf(out, sz, "%.1f KB", (double)n / 1e3);
    }
}

/* The one DS line per host and generation, once every brain's request is
 * in and every stream has gone to the sender. */
static void botHostPackLog(int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    if (hc->packLogged || hc->packW != NULL || hc->packQueue > 0) return;
    if (hc->packReqs < udpServer.brainManifest.brainCount) return;
    hc->packLogged = true;
    if (hc->packFilesSent == 0) {
        if (hc->packFromInstall == hc->packFilesAll) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] brain files for \"%s\": 0 of %u files "
                            "sent (all match its install)",
                            hc->name, (unsigned)hc->packFilesAll);
        } else if (hc->packFromCache == hc->packFilesAll) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] brain files for \"%s\": 0 of %u files "
                            "sent (all in its cache)",
                            hc->name, (unsigned)hc->packFilesAll);
        } else {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] brain files for \"%s\": 0 of %u files "
                            "sent (%u match its install, %u in its cache)",
                            hc->name, (unsigned)hc->packFilesAll,
                            (unsigned)hc->packFromInstall,
                            (unsigned)hc->packFromCache);
        }
        return;
    }
    {
        char comp[32], raw[32];
        botHostBytesText(hc->packComp, comp, sizeof(comp));
        botHostBytesText(hc->packRaw, raw, sizeof(raw));
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] brain files for \"%s\": %u of %u files, "
                        "%s compressed (%s raw; %llu and %llu bytes), %u "
                        "match its install, %u in its cache, %.1f s",
                        hc->name, (unsigned)hc->packFilesSent,
                        (unsigned)hc->packFilesAll, comp, raw,
                        (unsigned long long)hc->packComp,
                        (unsigned long long)hc->packRaw,
                        (unsigned)hc->packFromInstall, (unsigned)hc->packFromCache,
                        (double)(udpServer.tickCount - hc->packStartTick) / 50.0);
    }
}

/* The packed stream: start the next one asked for, feed it files for up to
 * about 2 ms, and send a piece when one is full or the stream has ended.
 * True when it used the bulk sender or still has work (so the per-file
 * requests wait). */
#define BOT_HOST_PACK_FEED_NS   (2u * 1000u * 1000u)
#define BOT_HOST_PACK_STEP      (64u * 1024u)
static bool botHostServicePack(ServerSim *sim, int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    const BrainSyncManifest *man = &udpServer.brainManifest;
    const BrainSyncBrain *br;
    BulkStreamHeader hdr;
    uint64_t t0 = SDL_GetTicksNS();

    while (hc->packW == NULL) {
        int count;
        if (hc->packQueue == 0) {
            botHostPackLog(h);
            return false;
        }
        hc->packBrain = hc->packQBrain[0];
        memcpy(hc->packBits, hc->packQBits[0], sizeof(hc->packBits));
        hc->packQueue--;
        memmove(hc->packQBrain, hc->packQBrain + 1, (size_t)hc->packQueue);
        memmove(hc->packQBits, hc->packQBits + 1,
                sizeof(hc->packQBits[0]) * (size_t)hc->packQueue);
        if (hc->packBrain >= man->brainCount) continue;
        count = brainPackBitCount(hc->packBits,
                                  man->brains[hc->packBrain].fileCount);
        if (count == 0) continue;
        hc->packW = brainPackWriterNew(BRAIN_PACK_LEVEL, (uint8_t)hc->packBrain,
                                       (uint16_t)count);
        if (hc->packW == NULL) return false;
        hc->packNext = 0;
        hc->packSeq = 0;
        hc->packFileOpen = false;
    }
    br = &man->brains[hc->packBrain];
    while (!brainPackWriterFinished(hc->packW) &&
           brainPackWriterPending(hc->packW) < BRAIN_PACK_PIECE_MAX) {
        bool finished = false;
        if (!hc->packFileOpen) {
            int i;
            for (i = hc->packNext; i < br->fileCount; i++) {
                if (brainPackBitGet(hc->packBits, i)) break;
            }
            if (i >= br->fileCount) {
                if (!brainPackWriterFinish(hc->packW)) goto failed;
                finished = true;
            } else {
                const BrainSyncFile *f = &br->files[i];
                char path[1024];
                size_t sz = 0;
                void *data;
                SDL_snprintf(path, sizeof(path), "%s/%s", br->dir, f->path);
                data = brainSyncLoadFile(path, &sz);
                if ((data == NULL && f->size != 0) || sz != f->size ||
                    brainSyncHash(BRAIN_SYNC_HASH_SEED, data, sz) != f->hash) {
                    SDL_free(data);
                    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                    "[bothost] brain file \"%s\" changed since "
                                    "the list was made", path);
                    botHostRefreshManifest(sim, "a brain file changed");
                    return true;
                }
                if (!brainPackWriterBeginFile(hc->packW, (uint16_t)i,
                                              (uint32_t)sz)) {
                    SDL_free(data);
                    goto failed;
                }
                hc->packData = (uint8_t *)data;
                hc->packSize = (uint32_t)sz;
                hc->packOff = 0;
                hc->packNext = i + 1;
                hc->packFileOpen = true;
                hc->packFilesSent++;
                hc->packRaw += sz;
            }
        }
        if (!finished && hc->packFileOpen) {
            uint32_t n = hc->packSize - hc->packOff;
            if (n > BOT_HOST_PACK_STEP) n = BOT_HOST_PACK_STEP;
            if (n > 0 &&
                !brainPackWriterPut(hc->packW, hc->packData + hc->packOff, n)) {
                goto failed;
            }
            hc->packOff += n;
            if (hc->packOff >= hc->packSize) {
                SDL_free(hc->packData);
                hc->packData = NULL;
                hc->packFileOpen = false;
            }
        }
        if (finished) break;
        if (SDL_GetTicksNS() - t0 > BOT_HOST_PACK_FEED_NS) break;
    }
    if (bulkSenderBusy(&hc->bulk)) return true;
    /* A full piece, or the last bytes once the stream has ended. */
    if (brainPackWriterPending(hc->packW) > 0 &&
        (brainPackWriterPending(hc->packW) >= BRAIN_PACK_PIECE_MAX ||
         brainPackWriterFinished(hc->packW))) {
        static uint8_t piece[BRAIN_PACK_PIECE_MAX];
        size_t n = brainPackWriterTake(hc->packW, piece, sizeof(piece));
        memset(&hdr, 0, sizeof(hdr));
        hdr.kind = BULK_KIND_BRAIN_PACK;
        hdr.gen = udpServer.brainManifestGen;
        hdr.totalSize = (uint32_t)n;
        hdr.pathLen = (uint8_t)SDL_snprintf(hdr.path, sizeof(hdr.path), "%d/%u",
                                            hc->packBrain,
                                            (unsigned)hc->packSeq);
        if (!bulkSenderBegin(&hc->bulk, &hdr, piece, (uint32_t)n)) goto failed;
        hc->packSeq++;
    }
    if (brainPackWriterDone(hc->packW)) {
        hc->packComp += brainPackWriterOutBytes(hc->packW);
        brainPackWriterFree(hc->packW);
        hc->packW = NULL;
        botHostPackLog(h);
    }
    return true;

failed:
    WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                    "[bothost] the packed brain files for \"%s\" could not "
                    "be made; it asks for them one at a time", hc->name);
    brainPackWriterFree(hc->packW);
    hc->packW = NULL;
    SDL_free(hc->packData);
    hc->packData = NULL;
    hc->packFileOpen = false;
    return false;
}

/* Start the next bulk transfer for a host: the manifest when it is owed,
 * else the next piece of the packed stream, else the next piece of the
 * file being sent, else the next file asked for. One transfer at a time,
 * so a piece is compressed only when the last one has gone. */
static void botHostServiceFiles(ServerSim *sim, int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    BulkStreamHeader hdr;
    uint8_t *blob;
    uint32_t blobLen = 0, n;

    /* A player's host on the server's computer is stopped: no files. */
    if (hc->sameServerSent) return;
    if (hc->manifestOwed) {
        BrainPackManifestChoice ch;
        if (bulkSenderBusy(&hc->bulk)) return;
        ch = brainPackManifestChoice(hc->capsSeen, hc->caps,
                                     udpServer.tickCount - hc->joinTick);
        if (ch == BRAIN_PACK_MANIFEST_WAIT) return;
        memset(&hdr, 0, sizeof(hdr));
        hdr.kind = BULK_KIND_BRAIN_MANIFEST;
        hdr.gen = udpServer.brainManifestGen;
        if (ch == BRAIN_PACK_MANIFEST_V2) {
            hdr.totalSize = (uint32_t)udpServer.brainManifestBlob2Len;
            if (bulkSenderBegin(&hc->bulk, &hdr, udpServer.brainManifestBlob2,
                                (uint32_t)udpServer.brainManifestBlob2Len)) {
                hc->manifestOwed = false;
                hc->manifestV2 = true;
                botHostResetLimitInit(&hc->resetLimit);
            }
        } else {
            hdr.totalSize = (uint32_t)udpServer.brainManifestBlobLen;
            if (bulkSenderBegin(&hc->bulk, &hdr, udpServer.brainManifestBlob,
                                (uint32_t)udpServer.brainManifestBlobLen)) {
                hc->manifestOwed = false;
                hc->manifestV2 = false;
                botHostResetLimitInit(&hc->resetLimit);
            }
        }
        return;
    }
    if (botHostServicePack(sim, h)) return;
    if (bulkSenderBusy(&hc->bulk)) return;
    memset(&hdr, 0, sizeof(hdr));
    if (!hc->fileSending) {
        const BrainSyncBrain *br;
        const BrainSyncFile *f;
        char path[1024];
        size_t sz = 0;
        uint32_t id, bi, fi;
        void *data;

        if (hc->fileReqCount == 0) return;
        id = hc->fileReq[0];
        memmove(hc->fileReq, hc->fileReq + 1,
                sizeof(hc->fileReq[0]) * (size_t)(hc->fileReqCount - 1));
        hc->fileReqCount--;
        bi = id >> 16;
        fi = id & 0xffffu;
        if (bi >= (uint32_t)udpServer.brainManifest.brainCount) return;
        br = &udpServer.brainManifest.brains[bi];
        if (fi >= (uint32_t)br->fileCount) return;
        f = &br->files[fi];
        SDL_snprintf(path, sizeof(path), "%s/%s", br->dir, f->path);
        data = brainSyncLoadFile(path, &sz);
        if ((data == NULL && f->size != 0) || sz != f->size ||
            brainSyncHash(BRAIN_SYNC_HASH_SEED, data, sz) != f->hash) {
            SDL_free(data);
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] brain file \"%s\" changed since the "
                            "list was made", path);
            botHostRefreshManifest(sim, "a brain file changed");
            return;
        }
        hc->fileData = (uint8_t *)data;
        hc->fileSize = (uint32_t)sz;
        hc->fileOffset = 0;
        hc->fileId = id;
        hc->fileSending = true;
    }
    n = hc->fileSize - hc->fileOffset;
    if (n > BRAIN_SYNC_CHUNK_BYTES) n = BRAIN_SYNC_CHUNK_BYTES;
    blob = brainSyncChunkPack(hc->fileData != NULL ? hc->fileData + hc->fileOffset
                                                   : (const uint8_t *)"",
                              n, &blobLen);
    if (blob == NULL) {
        botHostFileReset(hc);
        return;
    }
    hdr.kind = BULK_KIND_BRAIN_CHUNK;
    hdr.gen = udpServer.brainManifestGen;
    hdr.totalSize = blobLen;
    hdr.pathLen = (uint8_t)SDL_snprintf(hdr.path, sizeof(hdr.path), "%u/%u/%u",
                                        (unsigned)(hc->fileId >> 16),
                                        (unsigned)(hc->fileId & 0xffffu),
                                        (unsigned)hc->fileOffset);
    if (!bulkSenderBegin(&hc->bulk, &hdr, blob, blobLen)) {
        free(blob);
        return;
    }
    free(blob);
    hc->fileOffset += n;
    if (hc->fileOffset >= hc->fileSize) {
        SDL_free(hc->fileData);
        hc->fileData = NULL;
        hc->fileSending = false;
    }
}

/* A control event from a Bot Host: a file request or a sync report. */
/* The last measured per-bot value of each host by name, for this server
 * session: a host that leaves and comes back shows it until it measures
 * again. */
#define BOT_HOST_CPU_LAST_MAX (MAX_BOT_HOSTS * 2)
static struct {
    char     name[JOIN_BOT_HOST_NAME_LEN];
    uint32_t milli;
} botHostCpuLast[BOT_HOST_CPU_LAST_MAX];
static int botHostCpuLastNext;

static void botHostCpuLastPut(const char *name, uint32_t milli) {
    int i;
    if (name == NULL || name[0] == '\0') return;
    for (i = 0; i < BOT_HOST_CPU_LAST_MAX; i++) {
        if (strcmp(botHostCpuLast[i].name, name) == 0) {
            botHostCpuLast[i].milli = milli;
            return;
        }
    }
    i = botHostCpuLastNext;
    botHostCpuLastNext = (botHostCpuLastNext + 1) % BOT_HOST_CPU_LAST_MAX;
    SDL_strlcpy(botHostCpuLast[i].name, name, sizeof(botHostCpuLast[i].name));
    botHostCpuLast[i].milli = milli;
}

static uint32_t botHostCpuLastGet(const char *name) {
    int i;
    if (name == NULL || name[0] == '\0') return BOT_HOST_CPU_MILLI_UNKNOWN;
    for (i = 0; i < BOT_HOST_CPU_LAST_MAX; i++) {
        if (strcmp(botHostCpuLast[i].name, name) == 0) {
            return botHostCpuLast[i].milli;
        }
    }
    return BOT_HOST_CPU_MILLI_UNKNOWN;
}

static int botHostDynReserve(int i);
static int botHostDefaultBrain(const ServerSim *sim);

static void botHostOnControl(int h, const uint8_t *msg, uint16_t len) {
    BotHostConn *hc = &udpServer.botHosts[h];
    ControlDecodeBodyFn dec;
    ControlEvent evt;
    uint16_t bodyLen;

    if (len < 3) return;
    bodyLen = unpackU16(msg + 1);
    if ((size_t)bodyLen + 3 > len) return;
    if (msg[0] != CTRL_BOT_HOST_FILE_REQ && msg[0] != CTRL_BOT_HOST_SYNC &&
        msg[0] != CTRL_BOT_HOST_SLOTS && msg[0] != CTRL_BOT_HOST_REC &&
        msg[0] != CTRL_BOT_HOST_CPU && msg[0] != CTRL_BOT_HOST_CPU_FREE &&
        msg[0] != CTRL_BOT_HOST_CPU_BOT &&
        msg[0] != CTRL_BOT_HOST_CPU_BUDGET &&
        msg[0] != CTRL_BOT_HOST_MACHINE_ANSWER &&
        msg[0] != CTRL_BOT_HOST_SYNC_CAPS && msg[0] != CTRL_BOT_HOST_PACK_REQ &&
        msg[0] != CTRL_BOT_HOST_LIMITS && msg[0] != CTRL_BOT_HOST_BRAIN_NOTE) {
        return;
    }
    dec = transportControlCodecBodyDecoder((ControlEventType)msg[0]);
    if (dec == NULL || !dec(msg + 3, bodyLen, &evt)) return;
    if (evt.type == CTRL_BOT_HOST_CPU) {
        /* Only the percent: the host never says what its machine is. */
        hc->cpu = evt.u.botHostCpu.cpu;
        return;
    }
    if (evt.type == CTRL_BOT_HOST_CPU_BOT) {
        /* One bot's part, only the number. An unknown keeps the last. */
        if (!hc->cpuBotHave ||
            evt.u.botHostCpuBot.milli != BOT_HOST_CPU_MILLI_UNKNOWN) {
            hc->cpuBot = evt.u.botHostCpuBot.milli;
        }
        hc->cpuBotHave = true;
        if (hc->cpuBot != BOT_HOST_CPU_MILLI_UNKNOWN) {
            botHostCpuLastPut(hc->name, hc->cpuBot);
        }
        return;
    }
    if (evt.type == CTRL_BOT_HOST_CPU_BUDGET) {
        /* The full-budget estimate, only the number. */
        if (evt.u.botHostCpuBudget.milli != BOT_HOST_CPU_MILLI_UNKNOWN) {
            hc->cpuBudget = evt.u.botHostCpuBudget.milli;
            hc->cpuBudgetHave = true;
        }
        return;
    }
    if (evt.type == CTRL_BOT_HOST_MACHINE_ANSWER) {
        /* Only an answer to the salt round now counts. */
        if (botHostSaltHave &&
            memcmp(evt.u.botHostMachineAnswer.salt, botHostSalt,
                   sizeof(botHostSalt)) == 0) {
            hc->machineHave = true;
            hc->machineSeq = botHostSaltSeq;
            memcpy(hc->machineHash, evt.u.botHostMachineAnswer.hash,
                   sizeof(hc->machineHash));
        }
        return;
    }
    if (evt.type == CTRL_BOT_HOST_SYNC_CAPS) {
        bool late = !hc->capsSeen && !hc->manifestOwed && !hc->manifestV2;
        uint8_t caps = evt.u.botHostSyncCaps.caps;
        if (caps & BRAIN_PACK_CAP_RESET) {
            /* The host dropped its download (its player turned off "run
             * bots on this computer"): stop sending, keep the caps it
             * had. It asks again when it wants the files. Past a few
             * resets of one list, the requests it already made stay
             * counted, so a reset loop cannot make the tick thread load
             * the brain files again and again. A new list clears all. */
            bool clearReqs = botHostResetLimitTake(&hc->resetLimit);
            int keepTaken = hc->fileReqTaken;
            bool keepSeen[BRAIN_SYNC_MAX_BRAINS];
            memcpy(keepSeen, hc->packReqSeen, sizeof(keepSeen));
            botHostFileReset(hc);
            if (!clearReqs) {
                hc->fileReqTaken = keepTaken;
                memcpy(hc->packReqSeen, keepSeen, sizeof(keepSeen));
            }
            if (hc->syncGen == udpServer.brainManifestGen) {
                hc->syncReady = false;
            }
            caps = (uint8_t)(caps & ~BRAIN_PACK_CAP_RESET);
            hc->caps = caps;
            hc->capsSeen = true;
            return;
        }
        hc->capsSeen = true;
        hc->caps = caps;
        if (late && (hc->caps & BRAIN_PACK_CAP_PACKED) &&
            udpServer.brainManifestGen != 0) {
            /* The v1 list went out before the caps came: send the v2 list
             * of the same generation, and the host starts again with it. */
            botHostFileReset(hc);
            hc->manifestOwed = true;
        }
        return;
    }
    if (evt.type == CTRL_BOT_HOST_PACK_REQ) {
        const BrainSyncManifest *man = &udpServer.brainManifest;
        int b = evt.u.botHostPackReq.brain;
        if (!hc->manifestV2 || evt.u.botHostPackReq.gen != udpServer.brainManifestGen ||
            b >= man->brainCount ||
            evt.u.botHostPackReq.fileCount != (uint16_t)man->brains[b].fileCount ||
            hc->packQueue >= BRAIN_SYNC_MAX_BRAINS) {
            return;
        }
        /* One request a brain for each list the host is sent: a repeat
         * would load and hash the brain's files again on the tick thread.
         * botHostFileReset clears it with each new list. */
        if (hc->packReqSeen[b]) return;
        hc->packReqSeen[b] = true;
        hc->brainInPlace[b] = botHostPackReqAllInstall(
            evt.u.botHostPackReq.bits, sizeof(evt.u.botHostPackReq.bits),
            evt.u.botHostPackReq.fileCount, evt.u.botHostPackReq.fromInstall);
        if (hc->packReqs == 0) hc->packStartTick = udpServer.tickCount;
        hc->packReqs++;
        hc->packFilesAll += evt.u.botHostPackReq.fileCount;
        hc->packFromInstall += evt.u.botHostPackReq.fromInstall;
        hc->packFromCache += evt.u.botHostPackReq.fromCache;
        if (!botHostCodeCustom) {
            /* -bothost-code official: no brain file goes to a host. The
             * host runs a brain from its own install. */
            return;
        }
        hc->packQBrain[hc->packQueue] = (uint8_t)b;
        memcpy(hc->packQBits[hc->packQueue], evt.u.botHostPackReq.bits,
               sizeof(hc->packQBits[0]));
        hc->packQueue++;
        return;
    }
    if (evt.type == CTRL_BOT_HOST_BRAIN_NOTE) {
        /* Release mode: the brain the host runs for one brain of the list.
         * Only the host's own note, only for the current list, and only
         * when the server sends no code: with custom code a host runs the
         * server's brain or none. The name goes to every lobby, so it must
         * be a brain folder's name, or empty with NONE. */
        const char *name = evt.u.botHostBrainNote.brain;
        uint8_t status = evt.u.botHostBrainNote.status;
        int b = evt.u.botHostBrainNote.serverBrain;
        if (evt.u.botHostBrainNote.idx != BOT_HOST_BRAIN_NOTE_IDX_SELF ||
            botHostCodeCustom ||
            evt.u.botHostBrainNote.gen != udpServer.brainManifestGen ||
            b >= udpServer.brainManifest.brainCount ||
            (status == BOT_HOST_BRAIN_NOTE_NONE ? name[0] != '\0'
                                                : !brainSyncNameSafe(name))) {
            return;
        }
        if ((!hc->brainNoteHave[b] || hc->brainNote[b] != status ||
             strcmp(hc->brainNoteName[b], name) != 0) &&
            b == botHostDefaultBrain(botHostSim)) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\": %s", hc->name,
                            status == BOT_HOST_BRAIN_NOTE_SAME
                            ? "runs the server's brain, the same as its install"
                            : status == BOT_HOST_BRAIN_NOTE_DIFFERS
                            ? "runs its installed copy of the server's brain, a "
                            "different version"
                            : status == BOT_HOST_BRAIN_NOTE_MISSING
                            ? "does not have the server's brain installed; it "
                            "runs its own default brain"
                            : "has no brain installed; it runs no bot");
        }
        hc->brainNoteHave[b] = true;
        hc->brainNote[b] = status;
        SDL_strlcpy(hc->brainNoteName[b], name, sizeof(hc->brainNoteName[b]));
        return;
    }
    if (evt.type == CTRL_BOT_HOST_LIMITS) {
        /* Dynamic slots: the host's start, ceiling and reserve. */
        if (!hc->limHave || hc->limStart != evt.u.botHostLimits.start ||
            hc->limCeil != evt.u.botHostLimits.ceiling ||
            hc->limReserve != evt.u.botHostLimits.reserve ||
            hc->limLess != evt.u.botHostLimits.less) {
            char start[16], reserve[24];
            if (evt.u.botHostLimits.start == BOT_HOST_LIMIT_NONE) {
                SDL_strlcpy(start, "the server's", sizeof(start));
            } else {
                SDL_snprintf(start, sizeof(start), "%u",
                             (unsigned)evt.u.botHostLimits.start);
            }
            if (evt.u.botHostLimits.reserve == BOT_HOST_LIMIT_NONE) {
                SDL_strlcpy(reserve, "the server's", sizeof(reserve));
            } else {
                SDL_snprintf(reserve, sizeof(reserve), "%u%%",
                             (unsigned)evt.u.botHostLimits.reserve);
            }
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\": dynamic slots, start "
                            "%s, ceiling %u, CPU reserve %s, less capacity "
                            "%u (0 none)",
                            hc->name, start, (unsigned)evt.u.botHostLimits.ceiling,
                            reserve, (unsigned)evt.u.botHostLimits.less);
        }
        hc->limHave = true;
        hc->limStart = evt.u.botHostLimits.start;
        hc->limCeil = evt.u.botHostLimits.ceiling;
        hc->limReserve = evt.u.botHostLimits.reserve;
        hc->limLess = evt.u.botHostLimits.less;
        /* A new reserve during a game: the next raise or step down uses
         * it. The rest of the place's dynamic state stays. */
        botHostOvr[h + 1].reservePct = (double)botHostDynReserve(h + 1);
        return;
    }
    if (evt.type == CTRL_BOT_HOST_CPU_FREE) {
        /* The whole machine's free CPU, only the percent. */
        hc->cpuFree = evt.u.botHostCpuFree.free;
        hc->cpuFreeTick = udpServer.tickCount;
        return;
    }
    if (evt.type == CTRL_BOT_HOST_REC) {
        serverBotRecOnControl(h, &evt);
        return;
    }
    if (evt.type == CTRL_BOT_HOST_SLOTS) {
        uint8_t rs = evt.u.botHostSlots.refuseSeat;
        /* At most BOT_HOST_MAX_SLOTS, as the join takes them. */
        if (evt.u.botHostSlots.slots > BOT_HOST_MAX_SLOTS) {
            evt.u.botHostSlots.slots = BOT_HOST_MAX_SLOTS;
        }
        if (evt.u.botHostSlots.slots != hc->slots) {
            /* A change only, and at most one line each
             * BOT_HOST_CPU_LOG_TICKS (10 s) for each host, so a host whose
             * slots go up and down does not fill the log. The next line
             * counts the changes it left out. */
            if (hc->slotsLogged &&
                udpServer.tickCount - hc->slotsLogTick <
                    BOT_HOST_CPU_LOG_TICKS) {
                hc->slotsUnlogged++;
            } else if (hc->slotsUnlogged > 0) {
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] Bot Host \"%s\" now offers this "
                                "server %u slots (%u changes before this "
                                "one not logged)", hc->name,
                                (unsigned)evt.u.botHostSlots.slots,
                                (unsigned)hc->slotsUnlogged);
                hc->slotsUnlogged = 0;
                hc->slotsLogged = true;
                hc->slotsLogTick = udpServer.tickCount;
            } else {
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] Bot Host \"%s\" now offers this "
                                "server %u slots", hc->name,
                                (unsigned)evt.u.botHostSlots.slots);
                hc->slotsLogged = true;
                hc->slotsLogTick = udpServer.tickCount;
            }
        }
        if (botHostSlotFloorRefuses((int)evt.u.botHostSlots.slots,
                                    botHostFloor[h + 1],
                                    (int)hc->slots)) {
            /* The host's own Max bots, not a lobby command: there is
             * nothing to refuse, since the host may also leave. The bots
             * over its slots stay until a place has room for them (a 0
             * gives them all back below). The lobby box does not offer
             * this value. */
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" offers %u slots, below "
                            "its slot floor %d (it runs %d bots and the "
                            "other places have room for %d of them)",
                            hc->name, (unsigned)evt.u.botHostSlots.slots,
                            botHostFloor[h + 1], botHostFloorBots[h + 1],
                            botHostFloorBots[h + 1] - botHostFloor[h + 1]);
        }
        hc->slots = evt.u.botHostSlots.slots;
        {
            /* 0 slots: the host gives every bot back at once, as when it
             * leaves (a player set Max bots 0 on their own Bot Host row).
             * The host stays connected, so it takes bots again when it
             * offers slots again. A lower Max above 0 moves the bots over
             * it by the spread, to a place with room. */
            int seatHost[MAX_TANKS], s2;
            uint32_t back;
            for (s2 = 0; s2 < MAX_TANKS; s2++) {
                seatHost[s2] = udpServer.botSeats[s2].state != BOT_SEAT_LOCAL
                                   ? udpServer.botSeats[s2].host : -1;
            }
            back = botHostSim == NULL ? 0
                   : botHostSeatsToGiveBack(seatHost, MAX_TANKS, h,
                                            evt.u.botHostSlots.slots);
            for (s2 = 0; s2 < MAX_TANKS; s2++) {
                if ((back & (1u << s2)) == 0) continue;
                botSeatFallBack(botHostSim, s2, "its host offers 0 slots",
                                true);
                /* Not the seat's fault: it may go to another host at once,
                 * or back to this one when it offers slots again (up to
                 * BOT_HOST_GIVE_BACK_MAX times a game). */
                botSeatGivenBack(botHostSim, s2);
            }
        }
        if (rs < MAX_TANKS) {
            BotHostSeat *seat = &udpServer.botSeats[rs];
            if (seat->state == BOT_SEAT_PENDING && seat->host == h &&
                seat->gen == evt.u.botHostSlots.refuseGen) {
                /* Another server took the host's last slot first. The seat
                 * stays in-process (with -bothostsonly it waits for a Bot
                 * Host); it may go to a host again when one has a free
                 * slot. */
                if (botHostNoLocal) {
                    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                    "[bothost] bot %d: Bot Host \"%s\" is "
                                    "full (another server was first); it "
                                    "waits for a Bot Host",
                                    (int)rs, hc->name);
                    botSeatWaitNote(rs, "Bot Host \"%s\" was full%s",
                                    hc->name, "");
                } else {
                    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                    "[bothost] bot %d: Bot Host \"%s\" is "
                                    "full (another server was first); it "
                                    "stays in-process", (int)rs, hc->name);
                }
                botSeatReset(rs, false);
            }
        }
        return;
    }
    if (evt.type == CTRL_BOT_HOST_FILE_REQ) {
        if (evt.u.botHostFileReq.gen != udpServer.brainManifestGen) return;
        /* -bothost-code official: no brain file goes to a host. */
        if (!botHostCodeCustom) return;
        if (hc->fileReqCount >= (int)(sizeof(hc->fileReq) / sizeof(hc->fileReq[0]))) {
            return;
        }
        /* At most each file of the list once, and a few asked again (the
         * host itself asks again at most 3 times a list):
         * each request loads and hashes a file on the tick thread. */
        {
            int files = 0, b;
            for (b = 0; b < udpServer.brainManifest.brainCount; b++) {
                files += udpServer.brainManifest.brains[b].fileCount;
            }
            if (hc->fileReqTaken >= files + BOT_HOST_FILE_REQ_EXTRA) return;
            hc->fileReqTaken++;
        }
        hc->fileReq[hc->fileReqCount++] =
            ((uint32_t)evt.u.botHostFileReq.brain << 16) |
            evt.u.botHostFileReq.file;
        return;
    }
    if (evt.u.botHostSync.gen != udpServer.brainManifestGen) return;
    {
        bool wasReady = hc->syncReady && hc->syncGen == evt.u.botHostSync.gen;
        hc->syncGen = evt.u.botHostSync.gen;
        hc->syncDone = evt.u.botHostSync.done;
        hc->syncTotal = evt.u.botHostSync.total;
        hc->syncReady = evt.u.botHostSync.ready != 0;
        botHostSyncWatchReport(&hc->syncWatch, hc->syncGen, hc->syncDone,
                               udpServer.tickCount);
        if (hc->syncReady && !wasReady) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" holds the brain files "
                            "(generation %u, %u bytes downloaded)",
                            hc->name, (unsigned)hc->syncGen, (unsigned)hc->syncDone);
        }
    }
}

int serverBotHostSyncRow(int h, bool needed, bool skipsGame) {
    const BotHostConn *hc;
    BotHostSyncRowIn in;
    if (h < 0 || h >= MAX_BOT_HOSTS) return BOT_HOST_SYNC_ROW_WAITING;
    hc = &udpServer.botHosts[h];
    memset(&in, 0, sizeof(in));
    in.synced = botHostSynced(h);
    in.sameServer = hc->sameServerSent;
    in.late = hc->syncLate || skipsGame;
    in.needed = needed;
    in.reported = hc->syncGen == udpServer.brainManifestGen &&
                  udpServer.brainManifestGen != 0;
    return botHostSyncRowState(&in);
}

/* The lobby's row for host h. */
static void botHostFillRow(int h, ControlEvent *evt) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_STATUS;
    evt->u.botHostStatus.idx = (uint8_t)h;
    if (!hc->connected) return;
    evt->u.botHostStatus.connected = 1;
    evt->u.botHostStatus.used = (uint8_t)botHostUsedSlots(h);
    {
        int s;
        for (s = 0; s < MAX_TANKS; s++) {
            if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL &&
                udpServer.botSeats[s].host == h) {
                evt->u.botHostStatus.seats |= (uint16_t)(1u << s);
            }
        }
    }
    evt->u.botHostStatus.slots = hc->slots;
    SDL_strlcpy(evt->u.botHostStatus.name, hc->name,
                sizeof(evt->u.botHostStatus.name));
    serverBotRecRow(h, &evt->u.botHostStatus.recState,
                    &evt->u.botHostStatus.recPercent,
                    &evt->u.botHostStatus.recBotsDone,
                    &evt->u.botHostStatus.recBots);
    evt->u.botHostStatus.state = (uint8_t)serverBotHostSyncRow(
        h, botHostNeedsFiles(botHostSim, h), botHostSkipsGame(botHostSim, h));
    if (evt->u.botHostStatus.state == BOT_HOST_SYNC_READY) {
        evt->u.botHostStatus.percent = 100;
        return;
    }
    if (hc->sameServerSent) return;
    if (hc->syncGen == udpServer.brainManifestGen && hc->syncTotal > 0) {
        uint64_t pct = (uint64_t)hc->syncDone * 100u / hc->syncTotal;
        evt->u.botHostStatus.percent = (uint8_t)(pct > 99 ? 99 : pct);
    }
}

/* The server's own row, below the hosts: the bots it runs itself against
 * its own capacity answer. Not a connection: it has no kick or move. */
static int botHostServerSlotsRow(ServerSim *sim);
static void botHostSampleServerCpu(ServerSim *sim, int bots);
static void botHostFillServerRow(ControlEvent *evt) {
    ServerSim *sim = botHostSim;
    int s, n = 0, slots;
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_STATUS;
    evt->u.botHostStatus.idx = (uint8_t)MAX_BOT_HOSTS;
    if (sim == NULL || !udpServer.botHostEnabled) return;
    evt->u.botHostStatus.connected = 1;
    evt->u.botHostStatus.state = BOT_HOST_SYNC_READY;
    evt->u.botHostStatus.percent = 100;
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL) continue;
        if (!botManagerIsBot(sim, (BYTE)s)) continue;
        if (botManagerIsRemote(sim, (BYTE)s)) continue;
        evt->u.botHostStatus.seats |= (uint16_t)(1u << s);
        n++;
    }
    botHostSampleServerCpu(sim, n);
    slots = botHostServerSlotsRow(sim);
    evt->u.botHostStatus.used = (uint8_t)n;
    evt->u.botHostStatus.slots = (uint8_t)(slots > MAX_TANKS ? MAX_TANKS : slots);
    SDL_strlcpy(evt->u.botHostStatus.name, serverSimGetServerName(sim),
                sizeof(evt->u.botHostStatus.name));
}

/* The rows last sent to the lobby, so a row goes out only when it changes. */
static ControlEvent botHostRowSent[MAX_BOT_HOSTS + 1];

/* The server row's held seats (CTRL_BOT_HOST_HELD): the lobby bot seats
 * with no bot running anywhere, less any seat a Bot Host has. Only for the
 * lobby's list: the row's used count and the placement leave them out. */
static void botHostFillServerHeld(ControlEvent *evt) {
    uint16_t held = serverSimHeldBotSeats(botHostSim);
    int s;
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL) {
            held &= (uint16_t)~(1u << s);
        }
    }
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_HELD;
    evt->u.botHostHeld.idx = (uint8_t)MAX_BOT_HOSTS;
    evt->u.botHostHeld.held = held;
}

/* The held seats last sent, and whether any were since the row came. */
static uint16_t botHostHeldSent;
static bool     botHostHeldSentHave;

/* The server's own CPU estimate for the bots it runs itself, measured the
 * way a Bot Host measures its own (bot_host_cpu.h). */
static BotHostCpuMeter botHostServerCpu;
static bool            botHostServerCpuInit;
static uint8_t         botHostServerCpuValue = (uint8_t)BOT_HOST_CPU_UNKNOWN;

/* The server's full-budget estimate for one more bot of its own
 * (botHostCpuMilliBudget): the think budget the bot runners would give it
 * (botManagerComputePerBotTargetMs with one more bot) over the 20 ms
 * between thinks, over the logical cores. Worked out every
 * BOT_HOST_SERVER_BUDGET_TICKS so the lobby row does not change each tick. */
#define BOT_HOST_SERVER_BUDGET_TICKS 100u   /* 2 s */
#define BOT_HOST_THINK_EVERY_MS      20.0   /* one think per tick */
static uint32_t botHostServerBudgetMilli = BOT_HOST_CPU_MILLI_UNKNOWN;
static uint32_t botHostServerBudgetTick;
static int      botHostServerBotsNow;

static void botHostSampleServerCpu(ServerSim *sim, int bots) {
    if (!botHostServerCpuInit) {
        botHostCpuMeterInit(&botHostServerCpu);
        botHostServerCpuInit = true;
    }
    botHostServerCpuValue = botHostCpuMeterSample(
        &botHostServerCpu, SDL_GetTicksNS(), botManagerThinkMsTotal(sim),
        SDL_GetNumLogicalCPUCores(), bots);
    botHostServerBotsNow = bots;
    if (botHostServerBudgetMilli == BOT_HOST_CPU_MILLI_UNKNOWN ||
        udpServer.tickCount - botHostServerBudgetTick >=
            BOT_HOST_SERVER_BUDGET_TICKS) {
        botHostServerBudgetMilli = botHostCpuMilliBudget(
            botManagerComputePerBotTargetMs(sim, bots + 1),
            BOT_HOST_THINK_EVERY_MS, SDL_GetNumLogicalCPUCores());
        botHostServerBudgetTick = udpServer.tickCount;
    }
}

/* The per-bot value the lobby shows for row h (MAX_BOT_HOSTS: the server's
 * own row) and where it comes from (BOT_HOST_CPU_SRC_*): the measured
 * value while its bots think in a game; the last measured value of that
 * host in this server session; the full-budget estimate; else none, with
 * *milli BOT_HOST_CPU_MILLI_UNKNOWN. *budget (may be NULL) gets the
 * full-budget estimate, or BOT_HOST_CPU_MILLI_UNKNOWN. */
static uint8_t botHostCpuShown(int h, uint32_t *milli, uint32_t *budget) {
    uint32_t meas, bud;
    int bots;
    bool running = botHostSim != NULL &&
                   serverSimGetState(botHostSim) == serverStateRunning;
    if (h == MAX_BOT_HOSTS) {
        meas = botHostServerCpuInit ? botHostServerCpu.perBotMilli
                                    : BOT_HOST_CPU_MILLI_UNKNOWN;
        bud = botHostServerBudgetMilli;
        bots = botHostServerBotsNow;
    } else {
        const BotHostConn *hc = &udpServer.botHosts[h];
        meas = hc->cpuBotHave ? hc->cpuBot : BOT_HOST_CPU_MILLI_UNKNOWN;
        if (meas == BOT_HOST_CPU_MILLI_UNKNOWN) {
            meas = botHostCpuLastGet(hc->name);
        }
        bud = hc->cpuBudgetHave ? hc->cpuBudget : BOT_HOST_CPU_MILLI_UNKNOWN;
        bots = botHostUsedSlots(h);
    }
    if (budget != NULL) *budget = bud;
    if (meas != BOT_HOST_CPU_MILLI_UNKNOWN) {
        *milli = meas;
        return (running && bots > 0) ? (uint8_t)BOT_HOST_CPU_SRC_MEASURED
                                     : (uint8_t)BOT_HOST_CPU_SRC_LAST;
    }
    if (bud != BOT_HOST_CPU_MILLI_UNKNOWN) {
        *milli = bud;
        return (uint8_t)BOT_HOST_CPU_SRC_BUDGET;
    }
    *milli = BOT_HOST_CPU_MILLI_UNKNOWN;
    return (uint8_t)BOT_HOST_CPU_SRC_NONE;
}

/* The CPU byte of row h (MAX_BOT_HOSTS: the server's own row). */
static uint8_t botHostRowCpu(int h, const ControlEvent *row) {
    if (!row->u.botHostStatus.connected) return (uint8_t)BOT_HOST_CPU_UNKNOWN;
    if (h == MAX_BOT_HOSTS) return botHostServerCpuValue;
    return udpServer.botHosts[h].cpu;
}

/* The CPU bytes last sent to the lobby, one per row. */
static uint8_t botHostCpuSent[MAX_BOT_HOSTS + 1];
static bool    botHostCpuSentInit;

/* Row h's per-bot value and owner for CTRL_BOT_HOST_CPU_BOT. False for a
 * row from an older host, which then shows the CTRL_BOT_HOST_CPU text. */
static bool botHostRowCpuBot(int h, const ControlEvent *row, uint32_t *milli,
                             uint8_t *owner, uint8_t *source) {
    const BotHostConn *hc;
    if (!row->u.botHostStatus.connected) return false;
    *owner = (uint8_t)BOT_HOST_CPU_OWNER_NONE;
    if (h == MAX_BOT_HOSTS) {
        *source = botHostCpuShown(h, milli, NULL);
        return true;
    }
    hc = &udpServer.botHosts[h];
    /* An older host sends neither value; its row shows the byte. */
    if (!hc->cpuBotHave && !hc->cpuBudgetHave) return false;
    *source = botHostCpuShown(h, milli, NULL);
    if (hc->playerHost && hc->ownerSlot < MAX_TANKS) *owner = hc->ownerSlot;
    return true;
}

static void botHostFillCpuBot(int h, uint32_t milli, uint8_t owner,
                              uint8_t source, ControlEvent *evt) {
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_CPU_BOT;
    evt->u.botHostCpuBot.idx = (uint8_t)h;
    evt->u.botHostCpuBot.owner = owner;
    evt->u.botHostCpuBot.milli = milli;
    evt->u.botHostCpuBot.source = source;
}

/* The game ping of a player host's player (the player list's value), or
 * 0 when there is none yet or the host is not a player's own. */
static int botHostOwnerPing(const BotHostConn *hc) {
    const UdpServerClient *c;
    if (!hc->playerHost || hc->ownerSlot >= MAX_TANKS) return 0;
    c = &udpServer.clients[hc->ownerSlot];
    return c->connected ? (int)c->pingMs : 0;
}

/* Row h's lag for CTRL_BOT_HOST_LAG (botHostRowPing): a player host's
 * player's game ping, else the placement's smoothed lag in whole ms (at
 * least 1), or BOT_HOST_LAG_UNKNOWN. */
static uint16_t botHostRowLag(int h, const ControlEvent *row) {
    const BotHostConn *hc;
    if (h >= MAX_BOT_HOSTS || !row->u.botHostStatus.connected) {
        return (uint16_t)BOT_HOST_LAG_UNKNOWN;
    }
    hc = &udpServer.botHosts[h];
    return botHostRowPing(hc->playerHost, botHostOwnerPing(hc), hc->lagKnown,
                          hc->lagMs);
}

/* The lags last sent to the lobby, one per Bot Host row, and when. */
#define BOT_HOST_LAG_SEND_TICKS 50   /* at most once each second */
static bool     botHostLagSentHave[MAX_BOT_HOSTS];
static uint16_t botHostLagSent[MAX_BOT_HOSTS];
static uint32_t botHostLagSentTick[MAX_BOT_HOSTS];

static void botHostFillLag(int h, uint16_t lag, ControlEvent *evt) {
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_LAG;
    evt->u.botHostLag.idx = (uint8_t)h;
    evt->u.botHostLag.lagMs = lag;
}

/* The upload bytes last sent to the lobby, one per Bot Host row, and when. */
static bool     botHostRecBytesSentHave[MAX_BOT_HOSTS];
static uint32_t botHostRecBytesSent[MAX_BOT_HOSTS];
static uint32_t botHostRecBytesSentTick[MAX_BOT_HOSTS];

/* Row h's CTRL_BOT_HOST_REC_BYTES, or false when the host is not uploading
 * or did not say its bytes (an older host). */
static bool botHostFillRecBytes(int h, ControlEvent *evt) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    if (!hc->connected || hc->recState != BOT_HOST_REC_STATE_UPLOADING ||
        hc->recTotalKiB == 0) {
        return false;
    }
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_REC_BYTES;
    evt->u.botHostRecBytes.idx = (uint8_t)h;
    evt->u.botHostRecBytes.sentKiB = hc->recSentKiB;
    evt->u.botHostRecBytes.totalKiB = hc->recTotalKiB;
    return true;
}

/* The per-bot values last sent to the lobby, one per row. */
static bool     botHostCpuBotSentHave[MAX_BOT_HOSTS + 1];
static uint32_t botHostCpuBotSent[MAX_BOT_HOSTS + 1];
static uint8_t  botHostCpuBotOwnerSent[MAX_BOT_HOSTS + 1];
static uint8_t  botHostCpuBotSrcSent[MAX_BOT_HOSTS + 1];

/* The log line for a row's CPU estimate: the first one, then a change at
 * most each BOT_HOST_CPU_LOG_TICKS (defined at the top of this file), so
 * the log does not fill. */
static uint32_t botHostCpuLogTick[MAX_BOT_HOSTS + 1];
static bool     botHostCpuLogged[MAX_BOT_HOSTS + 1];

static void botHostLogCpu(int h, const ControlEvent *row, uint8_t cpu) {
    char pct[8];
    if (cpu == BOT_HOST_CPU_UNKNOWN) return;
    if (botHostCpuLogged[h] &&
        udpServer.tickCount - botHostCpuLogTick[h] < BOT_HOST_CPU_LOG_TICKS) {
        return;
    }
    botHostCpuLogged[h] = true;
    botHostCpuLogTick[h] = udpServer.tickCount;
    if (cpu == BOT_HOST_CPU_UNDER_ONE) {
        SDL_strlcpy(pct, "<1%", sizeof(pct));
    } else {
        SDL_snprintf(pct, sizeof(pct), "%u%%", (unsigned)cpu);
    }
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] CPU estimate: %s \"%s\" %s of its machine's "
                    "CPU, %u bots",
                    h == MAX_BOT_HOSTS ? "the server" : "Bot Host",
                    row->u.botHostStatus.name, pct,
                    (unsigned)row->u.botHostStatus.used);
}

static void botHostFillCpu(int h, uint8_t cpu, ControlEvent *evt) {
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_CPU;
    evt->u.botHostCpu.idx = (uint8_t)h;
    evt->u.botHostCpu.cpu = cpu;
}

/* The free CPU percent place i (0: the server, h + 1: Bot Host h) tries
 * to keep: the reserve the host sent (a Bot Host program's --cpu-reserve,
 * or the Keep CPU free a player picked for their own computer), else a
 * player's computer -bothost-client-reserve-pct, else
 * -bothost-raise-reserve-pct (botHostReserveFor). */
static int botHostDynReserve(int i) {
    const BotHostConn *hc;
    if (i <= 0) {
        return botHostDynOwnReserve >= 0 ? botHostDynOwnReserve
                                         : botHostDynRaiseReserve;
    }
    hc = &udpServer.botHosts[i - 1];
    return botHostReserveFor(hc->playerHost, hc->limHave,
                             hc->limReserve == BOT_HOST_LIMIT_NONE
                                 ? -1 : (int)hc->limReserve,
                             botHostDynClientReserve, botHostDynRaiseReserve);
}

/* CTRL_BOT_HOST_ROW_LIMITS of Bot Host h: its Max bots (what it offers),
 * its reserve, and the slots its CPU estimate says fit. */
static void botHostFillRowLimits(int h, ControlEvent *evt) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    int fits;
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_ROW_LIMITS;
    evt->u.botHostRowLimits.idx = (uint8_t)h;
    evt->u.botHostRowLimits.ceiling =
        (uint8_t)(hc->slots > MAX_TANKS ? MAX_TANKS : hc->slots);
    evt->u.botHostRowLimits.reserve = (uint8_t)botHostDynReserve(h + 1);
    botHostOvrEnsure();
    fits = botHostOverrunFits(&botHostOvr[h + 1], botHostOvrConfig(),
                              botHostUsedSlots(h));
    evt->u.botHostRowLimits.fits =
        fits < 0 ? (uint8_t)BOT_HOST_LIMIT_NONE
                 : (uint8_t)(fits > MAX_TANKS ? MAX_TANKS : fits);
    /* The host brain's "less capacity" top, for the box's amber band. */
    evt->u.botHostRowLimits.less =
        hc->limHave && hc->limLess <= MAX_TANKS ? hc->limLess : 0u;
}

/* CTRL_BOT_HOST_BRAIN_NOTE of Bot Host h for the lobby: the brain its
 * host runs for the server's default brain in release mode. False when the
 * host sent no note (an older host, or a server with custom code). */
static bool botHostFillRowBrainNote(int h, ControlEvent *evt) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    int b = botHostDefaultBrain(botHostSim);
    if (!hc->connected || b < 0 || !hc->brainNoteHave[b] ||
        botHostCodeCustom) {
        return false;
    }
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_BOT_HOST_BRAIN_NOTE;
    evt->u.botHostBrainNote.idx = (uint8_t)h;
    evt->u.botHostBrainNote.status = hc->brainNote[b];
    SDL_strlcpy(evt->u.botHostBrainNote.brain, hc->brainNoteName[b],
                sizeof(evt->u.botHostBrainNote.brain));
    return true;
}

/* A lobby row event goes on the sim's control bus, as the other lobby
 * controls do, so every subscriber gets it: the UDP players and
 * spectators, and a client in the server's own process too. With no sim
 * yet, only the UDP clients can be reached. */
static void botHostPublishRow(const ControlEvent *evt) {
    if (botHostSim != NULL) {
        serverSimPublishControl(botHostSim, evt);
    } else {
        serverBroadcastLobbyControl(evt);
    }
}

static void botHostBroadcastRows(void) {
    int h;
    if (!botHostCpuSentInit) {
        memset(botHostCpuSent, BOT_HOST_CPU_UNKNOWN, sizeof(botHostCpuSent));
        botHostCpuSentInit = true;
    }
    for (h = 0; h <= MAX_BOT_HOSTS; h++) {
        ControlEvent evt;
        if (h < MAX_BOT_HOSTS) {
            botHostFillRow(h, &evt);
        } else {
            botHostFillServerRow(&evt);
        }
        if (memcmp(&evt.u.botHostStatus, &botHostRowSent[h].u.botHostStatus,
                   sizeof(evt.u.botHostStatus)) != 0) {
            botHostRowSent[h] = evt;
            botHostPublishRow(&evt);
        }
        if (h == MAX_BOT_HOSTS) {
            /* The held seats after the server's row, when they change. A
             * client forgets them when the row goes, so they go again when
             * it comes back. */
            if (!evt.u.botHostStatus.connected) {
                botHostHeldSentHave = false;
            } else {
                ControlEvent he;
                botHostFillServerHeld(&he);
                if (!botHostHeldSentHave ||
                    he.u.botHostHeld.held != botHostHeldSent) {
                    botHostHeldSentHave = true;
                    botHostHeldSent = he.u.botHostHeld.held;
                    botHostPublishRow(&he);
                }
            }
        }
        {
            /* The CPU estimate after its row, when it changes. A client
             * forgets it when the row goes, so a gone row's unknown is
             * only noted here. */
            uint8_t cpu = botHostRowCpu(h, &evt);
            if (cpu != botHostCpuSent[h]) {
                botHostCpuSent[h] = cpu;
                if (evt.u.botHostStatus.connected) {
                    ControlEvent ce;
                    botHostFillCpu(h, cpu, &ce);
                    botHostPublishRow(&ce);
                    botHostLogCpu(h, &evt, cpu);
                }
            }
        }
        {
            /* One bot's part, after the byte above, when it changes. */
            uint32_t milli = BOT_HOST_CPU_MILLI_UNKNOWN;
            uint8_t owner = (uint8_t)BOT_HOST_CPU_OWNER_NONE;
            uint8_t source = (uint8_t)BOT_HOST_CPU_SRC_NONE;
            if (!botHostRowCpuBot(h, &evt, &milli, &owner, &source)) {
                botHostCpuBotSentHave[h] = false;
            } else if (!botHostCpuBotSentHave[h] ||
                       milli != botHostCpuBotSent[h] ||
                       owner != botHostCpuBotOwnerSent[h] ||
                       source != botHostCpuBotSrcSent[h]) {
                ControlEvent ce;
                botHostCpuBotSentHave[h] = true;
                botHostCpuBotSent[h] = milli;
                botHostCpuBotOwnerSent[h] = owner;
                botHostCpuBotSrcSent[h] = source;
                botHostFillCpuBot(h, milli, owner, source, &ce);
                botHostPublishRow(&ce);
            }
        }
        if (h < MAX_BOT_HOSTS) {
            /* The row's computer and slot override, when they change. */
            if (!evt.u.botHostStatus.connected) {
                botHostRowSlotsSentHave[h] = false;
            } else {
                ControlEvent re;
                botHostFillRowSlots(h, &re);
                if (!botHostRowSlotsSentHave[h] ||
                    memcmp(&re.u.botHostRowSlots,
                           &botHostRowSlotsSent[h].u.botHostRowSlots,
                           sizeof(re.u.botHostRowSlots)) != 0) {
                    botHostRowSlotsSentHave[h] = true;
                    botHostRowSlotsSent[h] = re;
                    botHostPublishRow(&re);
                }
            }
        }
        if (h < MAX_BOT_HOSTS) {
            /* The row's Max bots, reserve and fit, when they change. */
            if (!evt.u.botHostStatus.connected) {
                botHostRowLimitsSentHave[h] = false;
            } else {
                ControlEvent le;
                botHostFillRowLimits(h, &le);
                if (!botHostRowLimitsSentHave[h] ||
                    memcmp(&le.u.botHostRowLimits,
                           &botHostRowLimitsSent[h].u.botHostRowLimits,
                           sizeof(le.u.botHostRowLimits)) != 0) {
                    botHostRowLimitsSentHave[h] = true;
                    botHostRowLimitsSent[h] = le;
                    botHostPublishRow(&le);
                }
            }
        }
        if (h < MAX_BOT_HOSTS) {
            /* The brain the row's host runs (release mode), when it
             * changes. */
            ControlEvent ne;
            if (!evt.u.botHostStatus.connected ||
                !botHostFillRowBrainNote(h, &ne)) {
                botHostRowBrainSentHave[h] = false;
            } else if (!botHostRowBrainSentHave[h] ||
                       memcmp(&ne.u.botHostBrainNote,
                              &botHostRowBrainSent[h].u.botHostBrainNote,
                              sizeof(ne.u.botHostBrainNote)) != 0) {
                botHostRowBrainSentHave[h] = true;
                botHostRowBrainSent[h] = ne;
                botHostPublishRow(&ne);
            }
        }
        if (h < MAX_BOT_HOSTS) {
            /* The host's lag, the lobby's ping for the row: when it changes
             * by BOT_HOST_LAG_SEND_STEP_MS or more, at most once a second. */
            uint16_t lag = botHostRowLag(h, &evt);
            if (!evt.u.botHostStatus.connected) {
                botHostLagSentHave[h] = false;
            } else if (lag == BOT_HOST_LAG_UNKNOWN && !botHostLagSentHave[h]) {
                /* Nothing measured yet: the row shows no ping. */
            } else if (!botHostLagSentHave[h] ||
                       (udpServer.tickCount - botHostLagSentTick[h] >=
                            BOT_HOST_LAG_SEND_TICKS &&
                        ((lag == BOT_HOST_LAG_UNKNOWN) !=
                             (botHostLagSent[h] == BOT_HOST_LAG_UNKNOWN) ||
                         abs((int)lag - (int)botHostLagSent[h]) >=
                             BOT_HOST_LAG_SEND_STEP_MS))) {
                ControlEvent le;
                botHostLagSentHave[h] = true;
                botHostLagSent[h] = lag;
                botHostLagSentTick[h] = udpServer.tickCount;
                botHostFillLag(h, lag, &le);
                botHostPublishRow(&le);
            }
        }
        if (h < MAX_BOT_HOSTS) {
            /* The upload's bytes, for the lobby's time left: when they
             * change, at most once a second. */
            ControlEvent be;
            if (!evt.u.botHostStatus.connected ||
                !botHostFillRecBytes(h, &be)) {
                botHostRecBytesSentHave[h] = false;
            } else if (!botHostRecBytesSentHave[h] ||
                       (be.u.botHostRecBytes.sentKiB != botHostRecBytesSent[h] &&
                        udpServer.tickCount - botHostRecBytesSentTick[h] >=
                            BOT_HOST_LAG_SEND_TICKS)) {
                botHostRecBytesSentHave[h] = true;
                botHostRecBytesSent[h] = be.u.botHostRecBytes.sentKiB;
                botHostRecBytesSentTick[h] = udpServer.tickCount;
                botHostPublishRow(&be);
            }
        }
    }
}

/* CTRL_BOT_TIMING: every bot's think timing, the bots in the server's
 * process and the bots on each Bot Host, for the System Info of every
 * player and spectator. Once a second while the game has bots, then once
 * with no bots when the last bot goes, so a client stops showing them. */
#define BOT_TIMING_SEND_TICKS 50   /* once a second */
static bool     botTimingSentHave;
static bool     botTimingSentBots;
static uint32_t botTimingSentTick;

void serverServiceBotTiming(ServerSim *sim) {
    OverrunRecord rec;
    ControlEvent evt;
    bool bots;
    int len;

    if (sim == NULL) return;
    bots = serverSimHasAnyBot(sim);
    if (!bots && !botTimingSentBots) return;
    if (bots && botTimingSentHave && botTimingSentBots &&
        udpServer.tickCount - botTimingSentTick < BOT_TIMING_SEND_TICKS) {
        return;
    }
    serverSimFillOverrunRecord(sim, 0, false, &rec);
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_TIMING;
    len = overrunRecordEncode(&rec, evt.u.botTiming.bytes,
                              (int)sizeof(evt.u.botTiming.bytes));
    if (len <= 0) return;
    evt.u.botTiming.len = (uint16_t)len;
    serverSimPublishControl(sim, &evt);
    botTimingSentHave = true;
    botTimingSentBots = bots;
    botTimingSentTick = udpServer.tickCount;
}

void serverEnumBotHostRows(void (*deliver)(void *, const ControlEvent *),
                           void *deliverCtx) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        ControlEvent evt;
        if (!udpServer.botHosts[h].connected) continue;
        botHostFillRow(h, &evt);
        deliver(deliverCtx, &evt);
        if (botHostRowCpu(h, &evt) != BOT_HOST_CPU_UNKNOWN) {
            ControlEvent ce;
            botHostFillCpu(h, botHostRowCpu(h, &evt), &ce);
            deliver(deliverCtx, &ce);
        }
        {
            uint32_t milli;
            uint8_t owner, source;
            if (botHostRowCpuBot(h, &evt, &milli, &owner, &source)) {
                ControlEvent ce;
                botHostFillCpuBot(h, milli, owner, source, &ce);
                deliver(deliverCtx, &ce);
            }
        }
        if (botHostRowLag(h, &evt) != BOT_HOST_LAG_UNKNOWN) {
            ControlEvent le;
            botHostFillLag(h, botHostRowLag(h, &evt), &le);
            deliver(deliverCtx, &le);
        }
        {
            ControlEvent re;
            botHostFillRowSlots(h, &re);
            deliver(deliverCtx, &re);
        }
        {
            ControlEvent le;
            botHostFillRowLimits(h, &le);
            deliver(deliverCtx, &le);
        }
        {
            ControlEvent be;
            if (botHostFillRecBytes(h, &be)) deliver(deliverCtx, &be);
        }
        {
            ControlEvent ne;
            if (botHostFillRowBrainNote(h, &ne)) deliver(deliverCtx, &ne);
        }
    }
    {
        ControlEvent evt;
        botHostFillServerRow(&evt);
        if (evt.u.botHostStatus.connected) {
            deliver(deliverCtx, &evt);
            if (botHostRowCpu(MAX_BOT_HOSTS, &evt) != BOT_HOST_CPU_UNKNOWN) {
                ControlEvent ce;
                botHostFillCpu(MAX_BOT_HOSTS,
                               botHostRowCpu(MAX_BOT_HOSTS, &evt), &ce);
                deliver(deliverCtx, &ce);
            }
            {
                uint32_t milli;
                uint8_t owner, source;
                if (botHostRowCpuBot(MAX_BOT_HOSTS, &evt, &milli, &owner,
                                     &source)) {
                    ControlEvent ce;
                    botHostFillCpuBot(MAX_BOT_HOSTS, milli, owner, source, &ce);
                    deliver(deliverCtx, &ce);
                }
            }
            {
                ControlEvent he;
                botHostFillServerHeld(&he);
                if (he.u.botHostHeld.held != 0) deliver(deliverCtx, &he);
            }
        }
    }
}

/* Queue one control event on a host's control channel. False when the
 * channel is full: the host is then too far behind to keep. */
static bool botHostSendEvent(int h, const ControlEvent *evt) {
    BotHostConn *hc = &udpServer.botHosts[h];
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(evt->type);
    uint8_t msg[CHANNEL_CONTROL_SEG];
    size_t bodyLen = 0;

    if (!hc->connected || enc == NULL) return false;
    if (enc(evt, NULL, msg + 3, sizeof(msg) - 3, &bodyLen) != ENCODE_OK) {
        WB_LOG_ERROR(WB_LOG_CAT_NET, "[bothost] encode failed type=%s",
                     controlEventDiagName(evt->type));
        return false;
    }
    msg[0] = (uint8_t)evt->type;
    packU16(msg + 1, (uint16_t)bodyLen);
    if (!channelSend(&hc->channelMux, CHANNEL_CONTROL, msg,
                     (uint16_t)(3 + bodyLen))) {
        WB_LOG_WARN(WB_LOG_CAT_NET,
                    "[bothost] control channel full for Bot Host \"%s\"",
                    hc->name);
        return false;
    }
    return true;
}

bool serverBotHostSendEvent(int h, const ControlEvent *evt) {
    if (h < 0 || h >= MAX_BOT_HOSTS) return false;
    return botHostSendEvent(h, evt);
}

/* Send a whole table as one event per entry; an empty table is one event
 * with count 0. */
static void botHostSendTable(int h, ControlEventType type, BYTE seat,
                             const ScnTable *t) {
    ControlEvent evt;
    uint8_t count = (t != NULL) ? t->count : 0;
    uint8_t i;

    if (count > SCN_TABLE_MAX) count = SCN_TABLE_MAX;
    memset(&evt, 0, sizeof(evt));
    evt.type = type;
    evt.u.botTableEntry.seat  = seat;
    evt.u.botTableEntry.count = count;
    if (count == 0) {
        (void)botHostSendEvent(h, &evt);
        return;
    }
    for (i = 0; i < count; i++) {
        evt.u.botTableEntry.idx = i;
        SDL_strlcpy(evt.u.botTableEntry.key, t->kv[i].key,
                    sizeof(evt.u.botTableEntry.key));
        SDL_strlcpy(evt.u.botTableEntry.value, t->kv[i].value,
                    sizeof(evt.u.botTableEntry.value));
        (void)botHostSendEvent(h, &evt);
    }
}

/* The brain's name from its path: the folder that holds its init.lua
 * ("Brains/GoalHunter/init.lua" gives "GoalHunter"). The production copy in
 * opt/ gives its parent's name ("Brains/GoalHunter/opt/init.lua" gives
 * "GoalHunter", not "opt"). The host finds the brain by that name in its
 * own brain folders (brainListResolve), as a scenario names a brain. A
 * path with no folder gives its file name without ".lua". The same rule as
 * the capacity cache's brain name (brainCapacityNameFromPath). */
void serverBotHostBrainName(const char *path, char *out, size_t sz) {
    if (out == NULL || sz == 0) return;
    brainCapacityNameFromPath(path, out, sz);
}

/* The brain file's version stamp: a CRC-32 of its bytes as brainSyncLoadFile
 * reads them (LF line endings), 0 when it cannot be read. The host warns
 * when its copy differs. */
static uint32_t botHostBrainVersion(const char *path) {
    size_t size = 0;
    void *data;
    uint32_t crc;
    if (path == NULL || path[0] == '\0') return 0;
    data = brainSyncLoadFile(path, &size);
    if (data == NULL) return 0;
    crc = SDL_crc32(0, data, size);
    SDL_free(data);
    return crc;
}

/* The seat's player name, from the roster. A bot seat that runs
 * in-process has no UDP client, so udpServer.clients[s] has no name.
 * The last name read is kept so that the operator listing, which has no
 * ServerSim, can print it too. */
static char botSeatNames[MAX_TANKS][PLAYER_NAME_LEN];

static const char *botSeatName(ServerSim *sim, int s) {
    GameSim *gs = serverSimGetGameSim(sim);
    if (gs != NULL) {
        botSeatNames[s][0] = '\0';
        playersGetPlayerName(&gs->plyrs, (BYTE)s, botSeatNames[s],
                             sizeof(botSeatNames[s]), true);
    }
    return botSeatNames[s];
}

/* What a seat's brain is built from now: brain, AI level, team and init
 * argument. */
static void botSeatCurrent(ServerSim *sim, int s, char *brain, size_t brainSz,
                           uint8_t *ai, uint8_t *team,
                           char *initArg, size_t argSz) {
    const char *path = botManagerGetBrainPath(sim, (BYTE)s);
    const LobbyPlayer *lp = serverSimGetLobbyPlayer(sim, (BYTE)s);
    serverBotHostBrainName(path, brain, brainSz);
    *ai = (uint8_t)botManagerGetBotAi(sim, (BYTE)s);
    *team = (lp != NULL) ? lp->teamNumber : 0;
    initArg[0] = '\0';
    if (path != NULL) {
        botManagerBuildInitArg(sim, (BYTE)s, path, NULL, initArg, argSz);
    }
}

/* The index of brain in the current manifest, or -1. */
static int botHostManifestIndex(const char *brain) {
    const BrainSyncManifest *man = &udpServer.brainManifest;
    int b;
    if (brain == NULL || brain[0] == '\0') return -1;
    for (b = 0; b < man->brainCount; b++) {
        if (strcmp(man->brains[b].name, brain) == 0) return b;
    }
    return -1;
}

/* The index in the manifest of the server's default brain, the one a bot
 * given no other brain runs; -1 when there is none. */
static int botHostDefaultBrain(const ServerSim *sim) {
    char brain[BOT_HOST_BRAIN_NAME_LEN];
    const char *path = sim != NULL ? serverSimGetBotBrainPath(sim) : NULL;
    if (path == NULL || path[0] == '\0') return -1;
    serverBotHostBrainName(path, brain, sizeof(brain));
    return botHostManifestIndex(brain);
}

/* What decides where a seat may run (bot_host_guard.h), worked out once:
 * its brain's index in the manifest, whether its view is culled, and
 * whether its init arg and table are on the list a player's official-only
 * host takes. */
typedef struct {
    int  brain;
    bool culled;
    bool tokensAllowed;
} BotSeatFitInfo;

/* The last fit info of each seat, and what it was built from. */
typedef struct {
    bool           valid;
    ServerSim     *sim;
    uint32_t       manifestGen;
    bool           havePath;
    char           path[256];
    uint8_t        ai, team, mode, difficulty;
    bool           haveTable;
    ScnTable       table;
    BotSeatFitInfo info;
} BotSeatFitCache;
static BotSeatFitCache botSeatFitCache[MAX_TANKS];
/* How many times a seat's fit info was built (serverBotHostFitBuilds). */
static unsigned botSeatFitBuilds;

static void botSeatFitInfoBuild(ServerSim *sim, int s, BotSeatFitInfo *out) {
    char brain[BOT_HOST_BRAIN_NAME_LEN];
    char initArg[BOT_HOST_INIT_ARG_LEN];
    uint8_t ai = 0, team = 0;
    botSeatCurrent(sim, s, brain, sizeof(brain), &ai, &team, initArg,
                   sizeof(initArg));
    out->brain = botHostManifestIndex(brain);
    out->culled = ai == (uint8_t)aiYes;
    out->tokensAllowed =
        botHostInitArgAllowed(initArg) &&
        botHostInitTableAllowed(botManagerGetBotInitTable(sim, (BYTE)s));
    botSeatFitBuilds++;
}

/* Two init tables hold the same entries. */
static bool botSeatFitTableSame(const ScnTable *a, bool haveA,
                                const ScnTable *b, bool haveB) {
    int i;
    if (haveA != haveB) return false;
    if (!haveA) return true;
    if (a->count != b->count) return false;
    for (i = 0; i < a->count && i < SCN_TABLE_MAX; i++) {
        if (strcmp(a->kv[i].key, b->kv[i].key) != 0 ||
            strcmp(a->kv[i].value, b->kv[i].value) != 0) {
            return false;
        }
    }
    return true;
}

/* A seat's fit info, worked out again only when what it is built from
 * changed: the brain path, AI level, team, lobby mode and difficulty, init
 * table or manifest generation. Building it reads and parses the brain's
 * modes.txt (botManagerBuildInitArg), and the placement asks for every bot
 * seat each tick while a Bot Host is open. An edit to a brain's files on
 * disk, modes.txt among them, makes a new manifest generation
 * (botHostRefreshManifest), so it builds every seat again. The file read
 * itself is not cached: other callers need it fresh. */
static void botSeatFitInfo(ServerSim *sim, int s, BotSeatFitInfo *out) {
    BotSeatFitCache *c;
    const char *path;
    const ScnTable *table;
    const LobbyPlayer *lp;
    uint8_t ai, team, mode = 0, difficulty = 0;
    if (s < 0 || s >= MAX_TANKS) {
        botSeatFitInfoBuild(sim, s, out);
        return;
    }
    c = &botSeatFitCache[s];
    path = botManagerGetBrainPath(sim, (BYTE)s);
    table = botManagerGetBotInitTable(sim, (BYTE)s);
    lp = serverSimGetLobbyPlayer(sim, (BYTE)s);
    ai = (uint8_t)botManagerGetBotAi(sim, (BYTE)s);
    team = (lp != NULL) ? lp->teamNumber : 0;
    if (sim != NULL) {
        mode = sim->botConfigs[s].mode;
        difficulty = sim->botConfigs[s].difficulty;
    }
    if (c->valid && c->sim == sim &&
        c->manifestGen == udpServer.brainManifestGen &&
        c->havePath == (path != NULL) &&
        (path == NULL || strcmp(c->path, path) == 0) && c->ai == ai &&
        c->team == team && c->mode == mode && c->difficulty == difficulty &&
        botSeatFitTableSame(&c->table, c->haveTable, table, table != NULL)) {
        *out = c->info;
        return;
    }
    botSeatFitInfoBuild(sim, s, &c->info);
    c->valid = true;
    c->sim = sim;
    c->manifestGen = udpServer.brainManifestGen;
    c->havePath = path != NULL;
    SDL_strlcpy(c->path, path != NULL ? path : "", sizeof(c->path));
    c->ai = ai;
    c->team = team;
    c->mode = mode;
    c->difficulty = difficulty;
    c->haveTable = table != NULL;
    if (table != NULL) {
        c->table = *table;
    } else {
        memset(&c->table, 0, sizeof(c->table));
    }
    *out = c->info;
}

/* The seat's bot is gone or a new one has it: its fit info is built again
 * at the next ask. */
static void botSeatFitForget(int s) {
    if (s >= 0 && s < MAX_TANKS) botSeatFitCache[s].valid = false;
}

/* True when a host runs only official brains: the server sends none
 * (-bothost-code official), or the host said so (a player's built-in host
 * built with WINBOLO_BOTHOST_OFFICIAL_ONLY). */
static bool botHostOfficialOnly(int h) {
    return !botHostCodeCustom ||
           (udpServer.botHosts[h].caps & BRAIN_PACK_CAP_OFFICIAL_ONLY) != 0;
}

/* True when a seat with info may run on Bot Host h: a bot with an unculled
 * view runs on a player's computer only when that host said it takes one
 * (BRAIN_PACK_CAP_FULL_MAP; a host that has not sent its caps yet, or an
 * older host, has not); a host that runs only official brains takes a bot
 * only when its install holds the bot's brain, or the bot runs the server's
 * default brain and the host said it runs its own installed brain for it;
 * and a player's official-only host takes only the init tokens on the
 * list. */
static bool botSeatFitsHost(const BotSeatFitInfo *info, int h) {
    const BotHostConn *hc;
    BotHostSeatFit fit;
    if (h < 0 || h >= MAX_BOT_HOSTS) return false;
    hc = &udpServer.botHosts[h];
    memset(&fit, 0, sizeof(fit));
    fit.playerHost = hc->playerHost;
    fit.officialOnly = botHostOfficialOnly(h);
    fit.culled = info->culled;
    fit.brainInPlace = info->brain >= 0 && info->brain < BRAIN_SYNC_MAX_BRAINS &&
                       hc->brainInPlace[info->brain];
    fit.tokensAllowed = info->tokensAllowed;
    fit.fullMapOk = (hc->caps & BRAIN_PACK_CAP_FULL_MAP) != 0;
    /* Release mode: the host's own installed brain may stand in for the
     * server's default brain only. */
    fit.defaultBrain = info->brain >= 0 &&
                       info->brain < BRAIN_SYNC_MAX_BRAINS &&
                       info->brain == botHostDefaultBrain(botHostSim);
    fit.runsInstalled = !botHostCodeCustom && fit.defaultBrain &&
                        hc->brainNoteHave[info->brain] &&
                        hc->brainNote[info->brain] != BOT_HOST_BRAIN_NOTE_NONE;
    return botHostSeatMayRunOn(&fit);
}

/* True when seat s may run on Bot Host h now. */
static bool botSeatHostMayRun(ServerSim *sim, int s, int h) {
    BotSeatFitInfo info;
    if (sim == NULL || h < 0 || h >= MAX_BOT_HOSTS) return false;
    botSeatFitInfo(sim, s, &info);
    return botSeatFitsHost(&info, h);
}

static bool botHostTokenEmpty(const uint8_t *token) {
    int i;
    for (i = 0; i < BOT_HOST_TOKEN_LEN; i++) {
        if (token[i] != 0) return false;
    }
    return true;
}

/* Send a seat's assign and then its init table. reload asks the host for a
 * new brain now. */
static void botSeatSendAssign(ServerSim *sim, int s, bool reload) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    ControlEvent evt;

    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_ASSIGN;
    seat->gen++;
    botSeatCurrent(sim, s, seat->brain, sizeof(seat->brain), &seat->ai,
                   &seat->team, seat->initArg, sizeof(seat->initArg));
    evt.u.botHostAssign.seat   = (uint8_t)s;
    evt.u.botHostAssign.reload = reload ? 1 : 0;
    evt.u.botHostAssign.ai     = seat->ai;
    evt.u.botHostAssign.team   = seat->team;
    evt.u.botHostAssign.gen    = seat->gen;
    if (!botHostTokenEmpty(seat->token)) {
        /* The assign that places the seat on its host. */
        seat->placeGen = seat->gen;
        /* Only this host's recording of (seat, place) is merged. */
        serverBotRecNotePlaced(seat->host, (uint8_t)s, seat->placeGen);
    }
    evt.u.botHostAssign.startTick = (uint32_t)serverSimGetTick(sim);
    evt.u.botHostAssign.brainVersion =
        botHostBrainVersion(botManagerGetBrainPath(sim, (BYTE)s));
    memcpy(evt.u.botHostAssign.token, seat->token, BOT_HOST_TOKEN_LEN);
    SDL_strlcpy(evt.u.botHostAssign.name, botSeatName(sim, s),
                sizeof(evt.u.botHostAssign.name));
    SDL_strlcpy(evt.u.botHostAssign.brain, seat->brain,
                sizeof(evt.u.botHostAssign.brain));
    SDL_strlcpy(evt.u.botHostAssign.initArg, seat->initArg,
                sizeof(evt.u.botHostAssign.initArg));
    (void)botHostSendEvent(seat->host, &evt);
    botHostSendTable(seat->host, CTRL_BOT_INIT_TABLE, (BYTE)s,
                     botManagerGetBotInitTable(sim, (BYTE)s));
}

static void botSeatSendUnassign(int s) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    ControlEvent evt;
    if (seat->host < 0 || !udpServer.botHosts[seat->host].connected) return;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_UNASSIGN;
    evt.u.botHostUnassign.seat = (uint8_t)s;
    (void)botHostSendEvent(seat->host, &evt);
}

/* Take a seat's bot connection down without a word to anyone: no console
 * line for the players, no WBN event, no leave message. The seat's name
 * stays, because it is the bot's. */
static void botSlotRelease(ServerSim *sim, int s) {
    UdpServerClient *c = &udpServer.clients[s];

    if (!c->connected || !c->botSlot) return;
    {
        uint8_t kbuf[PACKET_HEADER_SIZE];
        packHeader(kbuf, PACKET_KICKED, 0);
        srvSendTo(kbuf, sizeof(kbuf), &c->addr);
    }
    c->connected = false;
    c->botSlot = false;
    serverSimUnregisterSubscriber(sim, c->controlSub);
    c->controlSub = SUBSCRIBER_HANDLE_INVALID;
    c->connId = 0;
    c->inboundCmdSeq = 0;
    c->pingMs = 0;
    udpServer.pendingSimRemove[s] = false;
    udpServer.controlSyncInProgress[s] = false;
    serverCleanupMapDownload(s);
    channelMuxInit(&udpServer.channelMux[s]);
    udpServer.channelFramesRx[s] = 0;
    udpServer.mapGen[s] = 0;
    udpServer.mapEventQueues[s].nextSeq = 1;
    udpServer.mapEventQueues[s].ackedSeq = 1;
    udpServer.mapEventQueueDrops[s] = 0;
    udpServer.mapChannelStalled[s] = false;
    bulkSenderReset(&udpServer.bulkSend[s]);
    bulkReceiverInit(&udpServer.bulkRecvUp[s]);
    udpServerResetRoundLogLimits(s);
    udpServerResetMapReaskLimit(s);
    /* The slot's copy of the terrain goes back to the tick's, which every
     * in-process bot reads. */
    serverSimSetShadowCulled(sim, (BYTE)s, false);
    serverSimShadowSeed(sim, (BYTE)s);
}

static void botSeatReset(int s, bool noReturn) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    uint16_t gen = seat->gen;
    uint8_t giveBacks = seat->giveBacks;
    uint32_t giveBackStarts = seat->giveBackStarts;
    memset(seat, 0, sizeof(*seat));
    seat->state = BOT_SEAT_LOCAL;
    seat->host = -1;
    seat->gen = gen;
    seat->noReturn = noReturn;
    seat->giveBacks = giveBacks;
    seat->giveBackStarts = giveBackStarts;
}

/* Seat s came back from its host by no fault of its own, by something the
 * host chose (it offers 0 slots, or it left): it may go to a host again at
 * once, up to BOT_HOST_GIVE_BACK_MAX times a game. After that it stays
 * in-process to the next game (noReturn), since each give-back makes the
 * server build the brain.
 *
 * The moves the server itself decides are not counted here, and clear
 * noReturn directly: a move by the spread or for overruns (each has its
 * own spacing and a penalty that grows with each move, botHostOvrMv), new
 * brain files, a new init table, and a host that may not run the bot.
 * Counting them made a bot the server moved four times in one game stay
 * on the server for the rest of it. */
static void botSeatGivenBack(ServerSim *sim, int s) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    uint32_t starts = sim != NULL ? botManagerGameStarts(sim) : 0u;
    /* -bothostsonly: no brain is built on the server for it, so there is
     * nothing to count: it waits for a Bot Host, however often it came
     * back (botSeatLocalOfferable). */
    if (botHostNoLocal) return;
    if (seat->giveBackStarts != starts) {
        seat->giveBackStarts = starts;
        seat->giveBacks = 0;
    }
    if (seat->giveBacks < 255u) seat->giveBacks++;
    if (seat->giveBacks > BOT_HOST_GIVE_BACK_MAX) {
        if (seat->giveBacks == BOT_HOST_GIVE_BACK_MAX + 1) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] bot %d came back from a Bot Host %d "
                            "times this game; it stays in-process to the "
                            "next game", s, (int)seat->giveBacks);
        }
        seat->noReturn = true;
        return;
    }
    seat->noReturn = false;
}

/* True while the server's own child Bot Host is linked. Then the
 * server's process is not capped at its slots: a bot the child does
 * not run thinks in the server's process (the DS rule). */
static bool botHostDsChildLinked(void) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            udpServer.botHosts[h].localChild) {
            return true;
        }
    }
    return false;
}

/* The server's child ended by itself too often in this game, or could not
 * start again after a crash (transportUdpServerDsChildLost): no seat waits
 * for it. Cleared at its next start (transportUdpServerDsChildBegin). */
static bool dsChildLostGame;
/* The server dropped its own child while it still wanted it (a crash, a
 * stall, a link timeout). Cleared when the child is linked again and
 * holds the brain files (botHostDsChildBackStep), or when the server gives
 * the child up. */
static bool dsChildDropped;

/* The server wants its own child, and the child is away: dropped and not
 * yet linked and synced again, or lost for this game. Meanwhile no bot gets
 * its brain in the server's process: a seat that leaves any host waits for
 * a Bot Host (botSeatFallBack), and the placement does not move a bot to
 * the server (botHostPlaceStep). False with -bots-in-process, with no
 * child, and once the server gave its child up: those run bots in the
 * server's process. */
static bool botHostDsChildAway(void) {
    if (!udpServer.dsChildWanted) return false;
    return dsChildLostGame || dsChildDropped;
}

/* No brain may be built in the server's process now: never with
 * -bothostsonly, else while the server's own child is away. A seat that
 * leaves a host then waits for a Bot Host with no brain, and the placement
 * moves no bot to the server. */
static bool botHostNoBrainHere(void) {
    return botHostNoLocal || botHostDsChildAway();
}

/* With -bothostsonly, why seat s waits for a Bot Host now. */
static void botSeatWaitNote(int s, const char *fmt, const char *a,
                            const char *b) {
    if (!botHostNoLocal || s < 0 || s >= MAX_TANKS) return;
    SDL_snprintf(botSeatWaitWhy[s], sizeof(botSeatWaitWhy[s]), fmt,
                 a != NULL ? a : "", b != NULL ? b : "");
}

/* Each service pass: the dropped child counts as back once it is linked
 * and holds the current brain files. */
static void botHostDsChildBackStep(void) {
    int h;
    if (!dsChildDropped) return;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            udpServer.botHosts[h].localChild && botHostSynced(h)) {
            dsChildDropped = false;
            return;
        }
    }
}

/* A seat leaves its host. hold: no brain may be built in the server's
 * process (botHostNoBrainHere), or the host was the server's own child: no
 * brain is built here (botManagerHoldRemote), and the seat may go to a host
 * again at once.
 * Otherwise its brain comes back in-process. */
static void botSeatLeaveHost(ServerSim *sim, int s, const char *why,
                             bool tellHost, bool hold) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    bool wasRemote;
    const char *hostName = "?";
    uint64_t hostConn = 0;

    if (seat->state == BOT_SEAT_LOCAL) return;
    if (seat->host >= 0) {
        hostName = udpServer.botHosts[seat->host].name;
        hostConn = udpServer.botHosts[seat->host].connId;
    }
    botSlotRelease(sim, s);
    wasRemote = botManagerIsRemote(sim, (BYTE)s);
    if (tellHost) botSeatSendUnassign(s);
    if (hold && (wasRemote || botManagerIsWaitingHost(sim, (BYTE)s))) {
        if (botHostNoLocal) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" waits for a Bot Host "
                            "with no brain, its tank braking: it left Bot "
                            "Host \"%s\" (%s, game tick %u)",
                            s, botSeatName(sim, s), hostName, why,
                            (unsigned)serverSimGetTick(sim));
            botSeatWaitNote(s, "%s, Bot Host \"%s\"", why, hostName);
        } else {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" held with no brain, its "
                            "tank braking, until a Bot Host takes it: Bot "
                            "Host \"%s\" lost (%s, game tick %u)",
                            s, botSeatName(sim, s), hostName, why,
                            (unsigned)serverSimGetTick(sim));
        }
        WB_LOG_INFO(WB_LOG_CAT_NET,
                    "[bothost] bot %d held from Bot Host \"%s\" (%s)",
                    s, hostName, why);
        botSeatReset(s, false);
        seat->lostHostConn = hostConn;
        botHostOvrMovesNote(&botHostOvrMv, s, BOT_HOST_MOVE_FORCED,
                            udpServer.tickCount);
        if (wasRemote) (void)botManagerHoldRemote(sim, (BYTE)s);
        return;
    }
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] bot %d \"%s\" back in-process from Bot Host "
                    "\"%s\" (%s, game tick %u)",
                    s, botSeatName(sim, s), hostName, why,
                    (unsigned)serverSimGetTick(sim));
    WB_LOG_INFO(WB_LOG_CAT_NET,
                "[bothost] bot %d back in-process from Bot Host \"%s\" (%s)",
                s, hostName, why);
    botSeatReset(s, true);
    seat->lostHostConn = hostConn;
    /* A fall-back has no penalty: the seat's m stays (an overrun move
     * counts itself as voluntary after this). */
    botHostOvrMovesNote(&botHostOvrMv, s, BOT_HOST_MOVE_FORCED,
                        udpServer.tickCount);
    /* The bot runs on the server even past its slots: the placement step
     * warns the players when the server is over them (botHostOverStep). */
    if (wasRemote && !botManagerClearRemote(sim, (BYTE)s)) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] bot %d held: its brain could not be "
                        "built in-process", s);
    }
}

/* Every way off a host but the server's own child dropping
 * (botHostDrop). While the child is away the seat waits for a Bot Host
 * with no brain, so a brain that may have ended the child is not built in
 * the server's process. With -bothostsonly it waits the same way, always
 * (botHostNoBrainHere). */
static void botSeatFallBack(ServerSim *sim, int s, const char *why,
                            bool tellHost) {
    botSeatLeaveHost(sim, s, why, tellHost, botHostNoBrainHere());
}

void serverBotSlotLost(ServerSim *sim, int slot, const char *why) {
    if (slot < 0 || slot >= MAX_TANKS) return;
    if (udpServer.botSeats[slot].state == BOT_SEAT_LOCAL) {
        /* No seat behind it any more: just let the connection go. */
        botSlotRelease(sim, slot);
        return;
    }
    botSeatFallBack(sim, slot, why, true);
}

static void botHostDrop(ServerSim *sim, int h, const char *why) {
    BotHostConn *hc = &udpServer.botHosts[h];
    char addr[48];
    int s;
    bool hold;

    if (!hc->connected) return;
    /* The server's own child, lost while the server still wants it (it
     * crashed, stalled or timed out, and is started again): its bots are
     * held with no brain and the server brakes their tanks. They go to the
     * restarted child or to another Bot Host with a free slot at once
     * (botHostPlaceHeld); none is built in the server's process. A child
     * the server no longer wants (it cannot start) gives its bots back
     * in-process. The bots of another host that leaves while the child is
     * away are held the same way, and so are the bots of any host that
     * leaves with -bothostsonly. */
    hold = (hc->localChild && udpServer.dsChildWanted) ||
           botHostNoBrainHere();
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL &&
            udpServer.botSeats[s].host == h) {
            botSeatLeaveHost(sim, s, why, false, hold);
        }
    }
    if (hc->localChild && udpServer.dsChildWanted) dsChildDropped = true;
    /* A host that leaves is no fault of its seats: each may go to another
     * host at once, or back to this one when it returns (up to
     * BOT_HOST_GIVE_BACK_MAX times a game). Often the bots' own connections
     * ended just before the host's, so the seats that already came back
     * from it count too. Not for the server's own child: its bots are held
     * above, or run in the server's process when it is not wanted. */
    for (s = 0; s < MAX_TANKS && !hc->localChild; s++) {
        const BotHostSeat *seat = &udpServer.botSeats[s];
        if (seat->state == BOT_SEAT_LOCAL && seat->noReturn &&
            seat->lostHostConn != 0 && seat->lostHostConn == hc->connId) {
            botSeatGivenBack(sim, s);
        }
    }
    serverBotRecHostGone(h);
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] Bot Host \"%s\" at %s gone (%s)", hc->name,
                    botHostAddrStr(&hc->addr, addr, sizeof(addr)), why);
    WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] Bot Host \"%s\" gone (%s)",
                hc->name, why);
    botHostFileReset(hc);
    bulkSenderReset(&hc->bulk);
    memset(hc, 0, sizeof(*hc));
    botHostOvrResetHost(h + 1);
    memset(&botHostMachine[h], 0, sizeof(botHostMachine[h]));
    botHostMachine[h].other = -1;
    botHostMachineKnown[h] = false;
}

void serverBotHostPlayerGone(ServerSim *sim, int slot, const char *why) {
    int h;
    if (sim == NULL || slot < 0 || slot >= MAX_TANKS) return;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (hc->connected && hc->playerHost && hc->ownerSlot == slot) {
            uint8_t kbuf[PACKET_HEADER_SIZE];
            packHeader(kbuf, PACKET_KICKED, 0);
            srvSendTo(kbuf, sizeof(kbuf), &hc->addr);
            botHostDrop(sim, h, why);
        }
    }
    udpServer.playerTicketConnId[slot] = 0;
}

static void botHostAttachWideRecv(int h);

void serverSendBotHostAccept(int h, ServerSim *sim) {
    BotHostConn *hc = &udpServer.botHosts[h];
    uint8_t buf[PACKET_HEADER_SIZE + 9 + 8];
    int pos = PACKET_HEADER_SIZE;

    packHeader(buf, PACKET_JOIN_ACCEPT, hc->outSequence++);
    buf[pos++] = (uint8_t)BOT_HOST_ACCEPT_NO_SLOT;
    packU32(buf + pos, serverSimGetTick(sim));
    pos += 4;
    packU32(buf + pos, 0);  /* no map for a control connection */
    pos += 4;
    packConnId(buf + pos, hc->connId);
    pos += 8;
    srvSendTo(buf, pos, &hc->addr);
}

void serverAcceptBotHost(ServerSim *sim, const BoloAddr *fromAddr,
                         const char *name, const uint8_t *extra,
                         int extraLen, const uint8_t *joinCookie) {
    BotPoolJoinRule rule;
    BotPoolJoinVerdict verdict;
    char hostName[JOIN_BOT_HOST_NAME_LEN];
    char addr[48];
    uint8_t slots;
    uint16_t listenPort = 0;
    int h, freeIdx = -1, entry;
    const int baseLen = JOIN_BOT_HOST_KEY_LEN + 1 + JOIN_BOT_HOST_NAME_LEN;

    botHostAddrStr(fromAddr, addr, sizeof(addr));
    if (extraLen < baseLen) {
        if (botHostRefusalLogOk()) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host join from %s malformed",
                            addr);
        }
        return;
    }
    if (extraLen >= baseLen + 2) {
        listenPort = unpackU16(extra + baseLen);
    }
    if (extraLen >= baseLen + 2 + JOIN_BOT_HOST_PLAYER_LEN &&
        extra[baseLen + 2] == JOIN_BOT_HOST_DS_CHILD_MARK) {
        /* The server's own Bot Host child (src/server/ds_bot_child.c): the
         * server's secret, from this computer. It counts as the server's
         * own process: lag 0, no same-computer rule, no game bot limit of
         * its own. The key, the list and -noplayerbothosts do not apply. */
        const uint8_t *pm = extra + baseLen + 2;
        botHostOwnIpsRefresh();
        if (!udpServer.botHostEnabled || !udpServer.dsChildHaveSecret ||
            !botHostAddrIsServerMachine(botHostV4(fromAddr),
                                        botHostOwnIp, botHostOwnIpCount) ||
            !botHostBytesEqual(pm + 2, udpServer.dsChildSecret,
                               BOT_HOST_TICKET_LEN)) {
            if (botHostRefusalLogOk()) {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] server Bot Host child join from "
                                "%s refused: no such child", addr);
                WB_LOG_WARN(WB_LOG_CAT_NET, "[bothost] server Bot Host child "
                            "join from %s refused", addr);
            }
            serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0,
                                 NULL);
            return;
        }
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            /* One child: a new one replaces the old. */
            if (udpServer.botHosts[h].connected &&
                udpServer.botHosts[h].localChild) {
                botHostDrop(sim, h, "the server's Bot Host child joined "
                                    "again");
            }
        }
        slots = extra[JOIN_BOT_HOST_KEY_LEN];
        if (slots > BOT_HOST_MAX_SLOTS) slots = BOT_HOST_MAX_SLOTS;
        memcpy(hostName, extra + JOIN_BOT_HOST_KEY_LEN + 1, sizeof(hostName));
        hostName[sizeof(hostName) - 1] = '\0';
        if (hostName[0] == '\0') {
            SDL_strlcpy(hostName, "server child", sizeof(hostName));
        }
        freeIdx = botHostFreePlace(BOT_HOST_PLACE_CHILD);
        if (freeIdx < 0) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] server Bot Host child refused: %d Bot "
                            "Hosts already connected", MAX_BOT_HOSTS);
            serverSendJoinReject(fromAddr, STR_REJECT_SERVER_FULL, 0, NULL);
            return;
        }
        {
            BotHostConn *hc = &udpServer.botHosts[freeIdx];
            memset(hc, 0, sizeof(*hc));
            hc->addr = *fromAddr;
            hc->connected = true;
            hc->connId = serverNextConnId();
            SDL_strlcpy(hc->name, hostName, sizeof(hc->name));
            hc->slots = slots;
            hc->cpu = (uint8_t)BOT_HOST_CPU_UNKNOWN;
            hc->cpuFree = (uint8_t)BOT_HOST_FREE_UNKNOWN;
            botHostOvrResetHost(freeIdx + 1);
            hc->lagKnown = true;
            hc->lagMs = 0.0;
            hc->lagConnTick = udpServer.tickCount;
            hc->localChild = true;
            hc->lastReceivedTick = udpServer.tickCount;
            hc->outSequence = 1;
            channelMuxInit(&hc->channelMux);
            bulkSenderInit(&hc->bulk);
        }
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] the server's Bot Host child \"%s\" "
                        "connected from %s with %u slots",
                        hostName, addr, (unsigned)slots);
        WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] server Bot Host child \"%s\" "
                    "connected from %s slots=%u", hostName, addr,
                    (unsigned)slots);
        goto accepted;
    }
    if (extraLen >= baseLen + 2 + JOIN_BOT_HOST_PLAYER_LEN &&
        extra[baseLen + 2] == JOIN_BOT_HOST_PLAYER_MARK) {
        /* A player's own host: the ticket, not the key or the list. */
        const uint8_t *pm = extra + baseLen + 2;
        uint8_t owner = pm[1];
        const UdpServerClient *oc;
        if (!udpServer.botHostEnabled || udpServer.noPlayerBotHosts) {
            if (botHostRefusalLogOk()) {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] player Bot Host join from %s "
                                "refused: this server takes no player Bot "
                                "Host", addr);
            }
            serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0,
                                 NULL);
            return;
        }
        oc = owner < MAX_TANKS ? &udpServer.clients[owner] : NULL;
        if (oc == NULL || !oc->connected || oc->botSlot ||
            oc->connId == 0 ||
            udpServer.playerTicketConnId[owner] != oc->connId ||
            !boloAddrSameHost(&oc->addr, fromAddr) ||
            !botHostBytesEqual(pm + 2, udpServer.playerTicket[owner],
                               BOT_HOST_TICKET_LEN)) {
            if (botHostRefusalLogOk()) {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[bothost] player Bot Host join from %s "
                                "refused: no player %u with that ticket at "
                                "that address", addr, (unsigned)owner);
                WB_LOG_WARN(WB_LOG_CAT_NET, "[bothost] player Bot Host join "
                            "from %s refused (player %u)", addr,
                            (unsigned)owner);
            }
            serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0,
                                 NULL);
            return;
        }
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            /* One host per player: a new one replaces the old. */
            if (udpServer.botHosts[h].connected &&
                udpServer.botHosts[h].playerHost &&
                udpServer.botHosts[h].ownerSlot == owner) {
                botHostDrop(sim, h, "the player's Bot Host joined again");
            }
        }
        slots = extra[JOIN_BOT_HOST_KEY_LEN];
        if (slots > BOT_HOST_MAX_SLOTS) slots = BOT_HOST_MAX_SLOTS;
        /* Shown in the lobby's Bot Host rows: the player's name. A player
         * with no name sends an empty one, and each client shows its own
         * text for the row. */
        SDL_strlcpy(hostName, oc->playerName, sizeof(hostName));
        freeIdx = botHostFreePlace(BOT_HOST_PLACE_PLAYER);
        if (freeIdx < 0) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] player %u's Bot Host refused: no "
                            "place is free for it (%d Bot Hosts at most)",
                            (unsigned)owner, MAX_BOT_HOSTS);
            serverSendJoinReject(fromAddr, STR_REJECT_SERVER_FULL, 0, NULL);
            return;
        }
        {
            BotHostConn *hc = &udpServer.botHosts[freeIdx];
            memset(hc, 0, sizeof(*hc));
            hc->addr = *fromAddr;
            hc->connected = true;
            hc->connId = serverNextConnId();
            SDL_strlcpy(hc->name, hostName, sizeof(hc->name));
            hc->slots = slots;
            hc->cpu = (uint8_t)BOT_HOST_CPU_UNKNOWN;
            hc->cpuFree = (uint8_t)BOT_HOST_FREE_UNKNOWN;
            botHostOvrResetHost(freeIdx + 1);
            hc->lagKnown = false;
            hc->lagConnTick = udpServer.tickCount;
            hc->playerHost = true;
            hc->ownerSlot = owner;
            hc->ownerConnId = oc->connId;
            hc->lastReceivedTick = udpServer.tickCount;
            hc->outSequence = 1;
            channelMuxInit(&hc->channelMux);
            botHostAttachWideRecv(freeIdx);
            bulkSenderInit(&hc->bulk);
        }
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] player %u \"%s\" Bot Host connected from "
                        "%s with %u slots",
                        (unsigned)owner, hostName, addr, (unsigned)slots);
        WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] player %u Bot Host \"%s\" "
                    "connected from %s slots=%u", (unsigned)owner, hostName,
                    addr, (unsigned)slots);
        goto accepted;
    }
    /* The pool's proof first: a pool host need not be on the list or know
     * the key. A join without the proof is judged by the key and the list
     * as it is on a server in no pool. */
    memset(&rule, 0, sizeof(rule));
    rule.enabled = udpServer.botHostEnabled && udpServer.botHostOpen;
    rule.poolKey = serverBotPoolKey();
    rule.haveKey = udpServer.botHostKey[0] != '\0';
    memcpy(rule.key, udpServer.botHostKey,
           strlen(udpServer.botHostKey) < sizeof(rule.key)
               ? strlen(udpServer.botHostKey) : sizeof(rule.key));
    rule.haveList = udpServer.botHostAllowCount > 0;
    rule.listed = botHostListed(botHostV4(fromAddr), listenPort, &entry);
    verdict = botPoolJoinVerdict(&rule, joinCookie, extra,
                                 extraLen >= baseLen + 2
                                     ? extra + JOIN_BOT_HOST_KEY_LEN : NULL);
    SDL_memset(&rule, 0, sizeof(rule));
    if (verdict == BOT_POOL_JOIN_NO_HOSTS) {
        if (botHostRefusalLogOk()) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host join from %s refused: this "
                            "server takes no Bot Host", addr);
        }
        serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0, NULL);
        return;
    }
    if (verdict == BOT_POOL_JOIN_UNLISTED && serverBotPoolKey() != NULL) {
        /* This server invites unlisted hosts, so it answers them too: with
         * no answer a host with another pool key would join again every few
         * seconds and not wait BOT_POOL_REFUSED_WAIT_MS. The join's cookie
         * was right, so the answer goes to the host that asked. */
        if (botHostRefusalLogOk()) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host join from %s refused: not on "
                            "the -bothosts list, and no proof of the pool "
                            "key", addr);
        }
        serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0, NULL);
        return;
    }
    if (verdict == BOT_POOL_JOIN_UNLISTED) {
        /* Not on the list: ignored, as its announces are. */
        botHostLogIgnored(fromAddr, "Bot Host join");
        return;
    }
    if (verdict == BOT_POOL_JOIN_WRONG_KEY) {
        if (botHostRefusalLogOk()) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] Bot Host join from %s refused: wrong "
                            "key", addr);
            WB_LOG_WARN(WB_LOG_CAT_NET, "[bothost] Bot Host join from %s "
                        "refused", addr);
        }
        serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0, NULL);
        return;
    }
    if (listenPort != 0 &&
        (verdict == BOT_POOL_JOIN_POOL || udpServer.botHostAllowCount == 0)) {
        /* A host that proved a key from this address: the announces from
         * its listen port keep a place of their own among those from
         * unlisted addresses. */
        uint8_t lk[BOT_POOL_ADDR_KEY_LEN];
        botHostLimitKey(fromAddr, listenPort, lk);
        botPoolAnnounceLimitProven(&botHostAnnounceLimit, lk);
    }
    slots = extra[JOIN_BOT_HOST_KEY_LEN];
    if (slots > BOT_HOST_MAX_SLOTS) slots = BOT_HOST_MAX_SLOTS;
    memcpy(hostName, extra + JOIN_BOT_HOST_KEY_LEN + 1, sizeof(hostName));
    hostName[sizeof(hostName) - 1] = '\0';
    if (hostName[0] == '\0') {
        SDL_strlcpy(hostName, name, sizeof(hostName));
    }
    if (listenPort != 0) {
        /* The same host joining again on a new socket: the old connection
         * is gone. */
        BoloAddr la = *fromAddr;
        boloAddrSetPort(&la, listenPort);
        h = botHostFindByListen(&la);
        if (h >= 0) botHostDrop(sim, h, "it joined again");
    }
    freeIdx = botHostFreePlace(verdict == BOT_POOL_JOIN_POOL && entry < 0
                                   ? BOT_HOST_PLACE_POOL
                                   : BOT_HOST_PLACE_PROGRAM);
    if (freeIdx < 0) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\" from %s refused: no place "
                        "is free for it (%d Bot Hosts at most)",
                        hostName, addr, MAX_BOT_HOSTS);
        serverSendJoinReject(fromAddr, STR_REJECT_SERVER_FULL, 0, NULL);
        return;
    }
    {
        BotHostConn *hc = &udpServer.botHosts[freeIdx];
        memset(hc, 0, sizeof(*hc));
        hc->addr = *fromAddr;
        if (listenPort != 0) {
            hc->listenAddr = *fromAddr;
            boloAddrSetPort(&hc->listenAddr, listenPort);
        }
        hc->connected = true;
        hc->connId = serverNextConnId();
        SDL_strlcpy(hc->name, hostName, sizeof(hc->name));
        hc->slots = slots;
        hc->cpu = (uint8_t)BOT_HOST_CPU_UNKNOWN;
        hc->cpuFree = (uint8_t)BOT_HOST_FREE_UNKNOWN;
        botHostOvrResetHost(freeIdx + 1);
        hc->lagKnown = false;
        hc->lagConnTick = udpServer.tickCount;
        hc->poolHost = verdict == BOT_POOL_JOIN_POOL;
        hc->lastReceivedTick = udpServer.tickCount;
        hc->outSequence = 1;
        channelMuxInit(&hc->channelMux);
        botHostAttachWideRecv(freeIdx);
        bulkSenderInit(&hc->bulk);
    }
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] Bot Host \"%s\" connected from %s with %u "
                    "slots%s", hostName, addr, (unsigned)slots,
                    verdict == BOT_POOL_JOIN_POOL ? " (bot pool)" : "");
    WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] Bot Host \"%s\" connected from %s "
                "slots=%u pool=%d", hostName, addr, (unsigned)slots,
                verdict == BOT_POOL_JOIN_POOL ? 1 : 0);
accepted:
    {
        /* Its join order, its slot override (none, or -bothost-slots), and
         * a new salt round for every host. */
        BotHostConn *hc = &udpServer.botHosts[freeIdx];
        const char *player = hc->playerHost
            ? transportUdpServerGetPlayerName((BYTE)hc->ownerSlot) : NULL;
        hc->joinSeq = botHostJoinSeqNext++;
        botHostSlotOverrideJoin(&hc->slotOvr, &botHostSlotFlags, hc->name,
                                player);
        if (hc->slotOvr.locked) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\": at most %d slots "
                            "(-bothost-slots)",
                            hc->name, hc->slotOvr.override);
        }
        memset(&botHostMachine[freeIdx], 0, sizeof(botHostMachine[freeIdx]));
        botHostMachine[freeIdx].other = -1;
        /* No bot until its group is known (botHostMachineUpdate). */
        botHostMachineKnown[freeIdx] = false;
    }
    serverSendBotHostAccept(freeIdx, sim);
    if (botHostOvrConfig()->dynamic) {
        /* Dynamic slots: the host may offer its ceiling. */
        ControlEvent le;
        memset(&le, 0, sizeof(le));
        le.type = CTRL_BOT_HOST_LIMITS;
        le.u.botHostLimits.start = (uint8_t)BOT_HOST_LIMIT_NONE;
        le.u.botHostLimits.ceiling = (uint8_t)BOT_HOST_LIMIT_NONE;
        le.u.botHostLimits.reserve = (uint8_t)BOT_HOST_LIMIT_NONE;
        (void)botHostSendEvent(freeIdx, &le);
    }
    serverBotRecHostConnected(freeIdx,
                              serverSimGetState(sim) == serverStateLobby);
    /* The brain files go out now: the list first, then each file the host
     * asks for. */
    botHostRefreshManifest(sim, "Bot Host connected");
    {
        BotHostConn *hc = &udpServer.botHosts[freeIdx];
        hc->manifestOwed = true;
        botHostSyncWatchStart(&hc->syncWatch, udpServer.brainManifestGen,
                              udpServer.tickCount);
        /* A new host sends its caps at once; the list waits for them a
         * little (BRAIN_PACK_CAPS_WAIT_TICKS). */
        hc->joinTick = udpServer.tickCount;
    }
    botHostMachineRound("a Bot Host joined");
}

/* "GoalHunter 1a2b3c4d5e6f7a8b (current), ..." for the announce log line. */
static void botHostCacheText(const BotHostAnnounce *a, char *out, size_t sz) {
    int b;
    size_t n = 0;
    out[0] = '\0';
    if (a->brainCount == 0) {
        SDL_strlcpy(out, "none", sz);
        return;
    }
    for (b = 0; b < a->brainCount && n + 1 < sz; b++) {
        const BrainSyncBrain *cur =
            brainSyncFindBrain(&udpServer.brainManifest, a->brains[b].name);
        char hex[17];
        brainSyncVersionHex(a->brains[b].version, hex);
        n += (size_t)SDL_snprintf(out + n, sz - n, "%s%s %s%s",
                                  b > 0 ? ", " : "", a->brains[b].name, hex,
                                  (cur != NULL &&
                                   cur->version == a->brains[b].version)
                                      ? " (current)" : "");
    }
}

/* The place of address key lk in botHostAnnounceLogged, or -1. */
static int botHostAnnounceLoggedFind(const uint8_t *lk) {
    int i;
    for (i = 0; i < BOT_HOST_ANNOUNCE_LOGGED; i++) {
        if (botHostAnnounceLogged[i].used &&
            memcmp(botHostAnnounceLogged[i].key, lk,
                   BOT_POOL_ADDR_KEY_LEN) == 0) {
            return i;
        }
    }
    return -1;
}

/* True when a differs from the last announce logged from lk. */
static bool botHostAnnounceIsNews(const uint8_t *lk,
                                  const BotHostAnnounce *a) {
    int i = botHostAnnounceLoggedFind(lk);
    return i < 0 || memcmp(&botHostAnnounceLogged[i].a, a, sizeof(*a)) != 0;
}

static void botHostAnnounceLoggedSet(const uint8_t *lk,
                                     const BotHostAnnounce *a) {
    int i = botHostAnnounceLoggedFind(lk);
    if (i < 0) {
        i = botHostAnnounceLoggedNext;
        botHostAnnounceLoggedNext = (i + 1) % BOT_HOST_ANNOUNCE_LOGGED;
    }
    botHostAnnounceLogged[i].used = true;
    memcpy(botHostAnnounceLogged[i].key, lk, BOT_POOL_ADDR_KEY_LEN);
    botHostAnnounceLogged[i].a = *a;
}

void serverBotHostHandleAnnounce(ServerSim *sim, const uint8_t *buf, int len,
                                 const BoloAddr *fromAddr) {
    BotHostAnnounce a;
    char addr[48];
    int entry;
    bool changed = true;
    bool open = false;

    if (sim == NULL || !udpServer.botHostEnabled || !udpServer.botHostOpen) {
        return;
    }
    if (len < PACKET_HEADER_SIZE ||
        !botHostAnnounceDecode(buf + PACKET_HEADER_SIZE,
                               (size_t)(len - PACKET_HEADER_SIZE), &a)) {
        return;
    }
    if (!botHostListed(botHostV4(fromAddr), boloAddrPort(fromAddr),
                       &entry)) {
        if (serverBotPoolKey() == NULL) {
            botHostLogIgnored(fromAddr, "Bot Host announce");
            return;
        }
        /* In the bot pool: a host that is not on the list may be a pool
         * host, which shows only when it joins. */
        entry = -1;
    }
    /* A host already connected tells its slots over its connection. */
    if (botHostFindByListen(fromAddr) >= 0) return;
    botHostAddrStr(fromAddr, addr, sizeof(addr));
    if (entry >= 0) {
        changed = udpServer.botHostAnnounceTick[entry] == 0 ||
                  memcmp(&udpServer.botHostAnnounce[entry], &a, sizeof(a)) != 0;
        udpServer.botHostAnnounce[entry] = a;
        udpServer.botHostAnnounceTick[entry] = udpServer.tickCount;
        if (udpServer.botHostAnnounceTick[entry] == 0) {
            udpServer.botHostAnnounceTick[entry] = 1;
        }
    } else {
        /* Anyone may announce here, so each address is answered at most
         * once in each half second, and the addresses are counted in a
         * bounded table (bot_host_pool.h). An address that has not passed
         * a join here is written to the log only as often as a refused
         * join is, and an announce that says the same as the last one from
         * its address is not written again. */
        uint8_t lk[BOT_POOL_ADDR_KEY_LEN];
        botHostLimitKey(fromAddr, boloAddrPort(fromAddr), lk);
        if (!botPoolAnnounceLimitTake(&botHostAnnounceLimit, lk,
                                      udpServer.tickCount)) {
            return;
        }
        open = true;
        changed = botHostAnnounceIsNews(lk, &a) &&
                  (botPoolAnnounceLimitIsProven(&botHostAnnounceLimit, lk) ||
                   botHostRefusalLogOk());
        if (changed) botHostAnnounceLoggedSet(lk, &a);
    }
    if (changed) {
        char cached[512];
        botHostCacheText(&a, cached, sizeof(cached));
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\" at %s announces %u of %u "
                        "slots free; cached brains: %s",
                        a.name, addr, (unsigned)a.freeSlots, (unsigned)a.slots,
                        cached);
    }
    if (a.verMajor != BOLO_VERSION_MAJOR ||
        a.verMinor != BOLO_VERSION_MINOR ||
        a.verRevision != BOLO_VERSION_REVISION) {
        /* Its join would be refused for the version: no invite. Logged
         * once for each host. */
        bool log = false;
        if (entry >= 0) {
            log = !botHostVersionLogged[entry];
            botHostVersionLogged[entry] = true;
        } else {
            int i;
            log = changed;
            for (i = 0; i < botHostVersionLoggedCount; i++) {
                if (botHostAddrEqual(&botHostVersionLoggedAddr[i], fromAddr)) {
                    log = false;
                }
            }
            if (log) {
                int cap = (int)(sizeof(botHostVersionLoggedAddr) /
                                sizeof(botHostVersionLoggedAddr[0]));
                botHostVersionLoggedAddr[botHostVersionLoggedNext] = *fromAddr;
                botHostVersionLoggedNext = (botHostVersionLoggedNext + 1) % cap;
                if (botHostVersionLoggedCount < cap) {
                    botHostVersionLoggedCount++;
                }
            }
        }
        if (log) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" at %s not invited: it "
                            "runs WinBolo %u.%u.%u and this server %u.%u.%u "
                            "(logged once)", a.name, addr,
                            (unsigned)a.verMajor, (unsigned)a.verMinor,
                            (unsigned)a.verRevision, (unsigned)BOLO_VERSION_MAJOR,
                            (unsigned)BOLO_VERSION_MINOR,
                            (unsigned)BOLO_VERSION_REVISION);
            WB_LOG_WARN(WB_LOG_CAT_NET, "[bothost] Bot Host at %s not "
                        "invited: version %u.%u.%u", addr,
                        (unsigned)a.verMajor, (unsigned)a.verMinor,
                        (unsigned)a.verRevision);
        }
        return;
    }
    if (a.freeSlots == 0) return;
    if (!botHostWanted(sim, NULL)) {
        if (changed) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" not invited: no "
                            "player and no bot here now", a.name);
        }
        return;
    }
    if (botHostFreePlace(entry < 0 && serverBotPoolKey() != NULL
                             ? BOT_HOST_PLACE_POOL
                             : BOT_HOST_PLACE_PROGRAM) < 0) {
        if (changed) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] Bot Host \"%s\" not invited: no place "
                            "is free for it (%d Bot Hosts at most)", a.name,
                            MAX_BOT_HOSTS);
        }
        return;
    }
    {
        uint8_t inv[PACKET_HEADER_SIZE + BOT_HOST_LINK_SHORT_LEN];
        packHeader(inv, PACKET_BOT_HOST_INVITE, 0);
        inv[PACKET_HEADER_SIZE] = BOT_HOST_LINK_PROTO;
        srvSendTo(inv, sizeof(inv), fromAddr);
    }
    if (!open || changed) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\" at %s invited", a.name,
                        addr);
        WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] Bot Host \"%s\" at %s invited",
                    a.name, addr);
    }
}

/* The seat's own alliance row and every other seat's, straight onto the bot
 * connection: a connection that joins mid-round cannot learn the matrix
 * from the join replay. */
static void botSlotSendAlliances(ServerSim *sim, int s) {
    ControlEvent evt;
    int i;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_ALLIANCE_RESET;
    for (i = 0; i < MAX_TANKS; i++) {
        if (!sim->playerConnected[i]) continue;
        evt.u.allianceReset.allies[i] =
            (uint16_t)(sim->sim.plyrs->item[i].allie | (1u << i));
    }
    udpClientDeliverControl(&udpServer.clients[s], &evt);
}

/* May a bot connection for a seat of host `host` (-1: no seat waits for the
 * token) come from fromAddr? A player's host and the server's own child are
 * not on the -bothosts list, so their bot connections must come from the
 * computer their host connection came from: the player's, or this one for
 * the child (loopback or one of the server's own addresses). So must those
 * of a host of the bot pool, which need not be listed either. The bot
 * connection of any other host must come from a listed address, when there
 * is a list. */
bool serverBotSlotAddrAllowed(int host, const BoloAddr *fromAddr) {
    if (host >= 0 && host < MAX_BOT_HOSTS &&
        (udpServer.botHosts[host].playerHost ||
         udpServer.botHosts[host].localChild ||
         udpServer.botHosts[host].poolHost)) {
        return boloAddrSameHost(&udpServer.botHosts[host].addr, fromAddr);
    }
    return botHostIpListed(botHostV4(fromAddr));
}

static void botHostWaitingSeatLeave(ServerSim *sim, int s);

void serverBindBotSlot(ServerSim *sim, const BoloAddr *fromAddr,
                       const uint8_t *extra, int extraLen,
                       uint8_t clientType) {
    char addr[48];
    int s, found = -1;
    BotHostSeat *seat;
    UdpServerClient *c;
    bool culled;

    (void)clientType;
    botHostAddrStr(fromAddr, addr, sizeof(addr));
    if (extraLen < JOIN_BOT_SLOT_TOKEN_LEN) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] bot connection from %s malformed", addr);
        return;
    }
    for (s = 0; s < MAX_TANKS; s++) {
        seat = &udpServer.botSeats[s];
        if (seat->state != BOT_SEAT_PENDING) continue;
        if (botHostBytesEqual(seat->token, extra, JOIN_BOT_SLOT_TOKEN_LEN)) {
            found = s;
        }
    }
    if (!serverBotSlotAddrAllowed(
            found >= 0 ? udpServer.botSeats[found].host : -1, fromAddr)) {
        botHostLogIgnored(fromAddr, "bot connection");
        return;
    }
    if (found < 0 || udpServer.clients[found].connected ||
        !serverSimIsBot(sim, (BYTE)found)) {
        if (botHostRefusalLogOk()) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bot connection from %s refused: no "
                            "seat waits for its token", addr);
        }
        serverSendJoinReject(fromAddr, STR_REJECT_INCORRECT_PASSWORD, 0, NULL);
        return;
    }
    s = found;
    seat = &udpServer.botSeats[s];
    c = &udpServer.clients[s];

    /* The token is good for one bind. */
    memset(seat->token, 0, sizeof(seat->token));

    /* Taken from a normal accept, without anything a player would see:
     * no roster join, no announce, no WBN event, no lobby change. The name,
     * country and client type stay the bot's. */
    c->connected = true;
    c->botSlot = true;
    c->connId = serverNextConnId();
    c->nameStickySuffix = false;
    c->addr = *fromAddr;
    c->playerNum = (uint8_t)s;
    c->lastReceivedTick = udpServer.tickCount;
    c->outSequence = 1;
    c->inboundCmdSeq = 0;
    c->lastPingTime = udpServer.tickCount;
    c->pingMs = 0;
    c->wantRejoin = false;
    c->wbnWasVerified = false;
    wbnJoinClear(&c->wbnJoin);
    udpServer.pendingSimRemove[s] = false;
    udpServer.mapEventQueues[s].nextSeq = 1;
    udpServer.mapEventQueues[s].ackedSeq = 1;
    memset(udpServer.mapEventQueues[s].buffer, 0,
           sizeof(udpServer.mapEventQueues[s].buffer));
    udpServer.mapEventQueueDrops[s] = 0;
    udpServer.mapChannelStalled[s] = false;
    udpServer.mapGen[s] = 0;
    channelMuxInit(&udpServer.channelMux[s]);
    udpServer.channelFramesRx[s] = 0;
    bulkSenderInit(&udpServer.bulkSend[s]);
    bulkReceiverInit(&udpServer.bulkRecvUp[s]);
    udpServerResetRoundLogLimits(s);
    udpServerResetMapReaskLimit(s);

    /* The live map, as an in-process bot reads it. A plain bot is then fed
     * the changes inside its view like any player; a full-view bot gets
     * every change. */
    culled = (seat->ai == (uint8_t)aiYes);
    serverSimSetShadowCulled(sim, (BYTE)s, false);
    serverSimShadowSeed(sim, (BYTE)s);
    serverSimSetShadowCulled(sim, (BYTE)s, culled);
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] bot %d \"%s\" map view: culled=%d ai=%u",
                    s, botSeatName(sim, s), culled ? 1 : 0, (unsigned)seat->ai);
    {
        int mapLen = serverSimGetCompressedMapFor(sim, (BYTE)s,
                                                  udpServer.compressedMap,
                                                  (int)sizeof(udpServer.compressedMap));
        if (mapLen <= 0) {
            c->connected = false;
            c->botSlot = false;
            serverSimSetShadowCulled(sim, (BYTE)s, false);
            serverSimShadowSeed(sim, (BYTE)s);
            serverSendJoinReject(fromAddr, NETERR_MAPSERIALIZE, 0, NULL);
            return;
        }
        udpServer.compressedMapSize = (uint32_t)mapLen;
    }

    /* Registered before the accept goes out, so a full subscriber table
     * refuses the connection instead of accepting one that would get no
     * control event. The replay is queued on the channel and not flushed
     * while controlSyncInProgress is set, so it still follows the accept. */
    udpServer.controlSyncInProgress[s] = true;
    c->controlSub = serverSimRegisterSubscriber(sim, udpClientDeliverControl, c);
    udpServer.controlSyncInProgress[s] = false;
    if (c->controlSub == SUBSCRIBER_HANDLE_INVALID) {
        c->connected = false;
        c->botSlot = false;
        c->connId = 0;
        channelMuxInit(&udpServer.channelMux[s]);
        serverSimSetShadowCulled(sim, (BYTE)s, false);
        serverSimShadowSeed(sim, (BYTE)s);
        serverSendJoinReject(fromAddr, STR_REJECT_SERVER_FULL, 0, NULL);
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] bot %d \"%s\" connection refused: the "
                        "control subscriber table is full",
                        s, botSeatName(sim, s));
        WB_LOG_WARN(WB_LOG_CAT_NET, "[bothost] bot %d connection refused: "
                    "subscriber table full", s);
        botSeatFallBack(sim, s, "its connection could not be registered",
                        true);
        if (botHostNoLocal) {
            /* -bothostsonly: it waits for a Bot Host, as any bot with none
             * does, and is not offered again for a few seconds, so it is
             * not refused again each tick. */
            botSeatHeldRetryTick[s] =
                (udpServer.tickCount + BOT_NO_LOCAL_RETRY_TICKS) | 1u;
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" waits for a Bot Host: "
                            "its connection could not be registered",
                            s, botSeatName(sim, s));
        } else if (botManagerIsWaitingHost(sim, (BYTE)s)) {
            /* The server's own child is away, so the seat waits for a Bot
             * Host and would be offered again at once, and refused again,
             * each tick (botHostPlaceHeld). It leaves the game instead,
             * as a seat that waited too long does. */
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" leaves the game: no "
                            "Bot Host connection can be registered for it; "
                            "it comes back at the next game",
                            s, botSeatName(sim, s));
            botHostWaitingSeatLeave(sim, s);
        }
        return;
    }
    serverSendJoinAccept(s, sim, fromAddr);
    botSlotSendAlliances(sim, s);
    if (serverSimGetState(sim) != serverStateRunning) {
        transportUdpServerFlushChannel(s);
    }
    serverInitMapDownload(s);

    seat->state = BOT_SEAT_BOUND;
    seat->sinceTick = udpServer.tickCount;
    {
        /* The host connects its bots one by one (each brain loads first).
         * A bind is progress: the host's other pending seats wait again
         * from now, so a long queue does not time out behind it. */
        int o;
        for (o = 0; o < MAX_TANKS; o++) {
            BotHostSeat *other = &udpServer.botSeats[o];
            if (o != s && other->state == BOT_SEAT_PENDING &&
                other->host == seat->host) {
                other->sinceTick = udpServer.tickCount;
                other->sinceMs = SDL_GetTicks();
            }
        }
    }
    seat->mineSeedDone = false;
    seat->mineSeedColumn = 0;
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] bot %d \"%s\" bound to Bot Host \"%s\" from %s",
                    s, botSeatName(sim, s),
                    seat->host >= 0 ? udpServer.botHosts[seat->host].name : "?", addr);
    WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] bot %d bound from %s", s, addr);
}

bool serverBotSlotOnInput(ServerSim *sim, int slot) {
    BotHostSeat *seat = &udpServer.botSeats[slot];
    if (seat->state == BOT_SEAT_REMOTE) return true;
    if (seat->state != BOT_SEAT_BOUND) return false;
    {
        if (!botManagerSetRemote(sim, (BYTE)slot)) {
            botSeatFallBack(sim, slot, "seat cannot move", true);
            return false;
        }
        seat->state = BOT_SEAT_REMOTE;
        seat->sinceTick = udpServer.tickCount;
        seat->lastPollTick = udpServer.tickCount;
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] bot %d \"%s\" now thinks on Bot Host "
                        "\"%s\" (game tick %u)",
                        slot, botSeatName(sim, slot),
                        seat->host >= 0 ? udpServer.botHosts[seat->host].name : "?",
                        (unsigned)serverSimGetTick(sim));
    }
    return true;
}

void serverBotSlotTeamMsg(ServerSim *sim, int slot, const char *text) {
    if (!botManagerIsRemote(sim, (BYTE)slot)) return;
    botManagerDeliverInternalMessage(sim, (BYTE)slot, text);
}

void serverBotSlotStats(ServerSim *sim, int slot, const CmdBotStats *st) {
    botManagerSetRemoteStats(sim, (BYTE)slot, st);
}

bool serverBotSlotPingAllowed(ServerSim *sim, int slot) {
    return botManagerRemotePingAllowed(sim, (BYTE)slot);
}

void serverBotSlotOrderStatus(ServerSim *sim, int slot,
                              const ClientCommand *cmd) {
    if (!botManagerIsRemote(sim, (BYTE)slot)) return;
    (void)serverSimApplyCommand(sim, slot, cmd);
}

bool serverBotHostHandlePing(const uint8_t *buf, int len,
                             const BoloAddr *fromAddr) {
    int h = serverFindBotHost(fromAddr);
    BotHostConn *hc;
    uint32_t clientTime, echoed, now;
    uint8_t pong[PACKET_HEADER_SIZE + 8];

    if (h < 0) return false;
    hc = &udpServer.botHosts[h];
    hc->lastReceivedTick = udpServer.tickCount;
    if (len < PACKET_HEADER_SIZE + 8) return true;
    clientTime = unpackU32(buf + PACKET_HEADER_SIZE);
    echoed = unpackU32(buf + PACKET_HEADER_SIZE + 4);
    now = (uint32_t)srvNow();
    if (echoed > 0) hc->pingMs = (uint16_t)(now - echoed);
    if (clientTime == 0) return true;
    packHeader(pong, PACKET_PONG, 0);
    packU32(pong + PACKET_HEADER_SIZE, clientTime);
    packU32(pong + PACKET_HEADER_SIZE + 4, now);
    srvSendTo(pong, sizeof(pong), fromAddr);
    return true;
}

bool serverBotHostHandleChannel(const uint8_t *buf, int len,
                                const BoloAddr *fromAddr) {
    int h = serverFindBotHost(fromAddr);
    BotHostConn *hc;
    uint8_t out[CHANNEL_MAX_SEG];
    uint16_t outLen;

    if (h < 0) return false;
    hc = &udpServer.botHosts[h];
    hc->lastReceivedTick = udpServer.tickCount;
    if (len > PACKET_HEADER_SIZE) {
        (void)channelRecvFrame(&hc->channelMux, buf + PACKET_HEADER_SIZE,
                               len - PACKET_HEADER_SIZE);
    }
    /* The host sends its file requests and sync reports on CHANNEL_CONTROL
     * and nothing else. */
    outLen = sizeof(out);
    while (channelReceive(&hc->channelMux, CHANNEL_CONTROL, out, &outLen)) {
        botHostOnControl(h, out, outLen);
        if (!hc->connected) return true;
        outLen = sizeof(out);
    }
    /* Its brain recordings come on CHANNEL_BULK. */
    serverBotRecDrainBulk(h);
    return true;
}

bool serverBotHostHandleQuit(ServerSim *sim, const BoloAddr *fromAddr) {
    int h = serverFindBotHost(fromAddr);
    if (h < 0) return false;
    botHostDrop(sim, h, "quit");
    return true;
}

/* ── Bot manager hooks ─────────────────────────────────────────────────── */

static void botHookTeamMsg(void *ctx, BYTE seat, BYTE fromPlayer,
                           const char *msg) {
    BotHostSeat *bs;
    ControlEvent evt;
    (void)ctx;
    if (seat >= MAX_TANKS || msg == NULL) return;
    bs = &udpServer.botSeats[seat];
    if (bs->state != BOT_SEAT_REMOTE || bs->host < 0) return;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_TEAM_MSG;
    evt.u.botTeamMsg.seat = seat;
    evt.u.botTeamMsg.fromPlayer = fromPlayer;
    SDL_strlcpy(evt.u.botTeamMsg.text, msg, sizeof(evt.u.botTeamMsg.text));
    (void)botHostSendEvent(bs->host, &evt);
}

static void botHookHint(void *ctx, BYTE seat, const ScnTable *hint) {
    BotHostSeat *bs;
    (void)ctx;
    if (seat >= MAX_TANKS) return;
    bs = &udpServer.botSeats[seat];
    if (bs->state != BOT_SEAT_REMOTE || bs->host < 0) return;
    botHostSendTable(bs->host, CTRL_BOT_HINT, seat, hint);
}

static void botHookInitTable(void *ctx, BYTE seat) {
    ServerSim *sim = (ServerSim *)ctx;
    BotHostSeat *bs;
    if (seat >= MAX_TANKS) return;
    bs = &udpServer.botSeats[seat];
    if (bs->state == BOT_SEAT_LOCAL || bs->host < 0) return;
    if (!botSeatHostMayRun(sim, (int)seat, bs->host)) {
        /* The new table holds tokens its host may not take (a player's
         * official-only host, bot_host_guard.h): the bot comes back to the
         * server and reads the table there. */
        botSeatFallBack(sim, (int)seat, "its new init table is not for its "
                        "host", true);
        udpServer.botSeats[seat].noReturn = false;
        return;
    }
    botHostSendTable(bs->host, CTRL_BOT_INIT_TABLE, seat,
                     botManagerGetBotInitTable(sim, seat));
}

static bool botHookRoundStart(void *ctx, BYTE seat) {
    ServerSim *sim = (ServerSim *)ctx;
    BotHostSeat *bs;
    if (seat >= MAX_TANKS) return false;
    bs = &udpServer.botSeats[seat];
    if (bs->state == BOT_SEAT_REMOTE && bs->host >= 0 &&
        udpServer.botHosts[bs->host].connected &&
        udpServer.clients[seat].connected && udpServer.clients[seat].botSlot) {
        /* The host makes the round's new brain once the bot connection holds
         * the round's map. */
        bs->reloadOwed = true;
        bs->mineSeedDone = false;
        bs->mineSeedColumn = 0;
        return true;
    }
    /* No host to take it: the seat is built here. */
    botSlotRelease(sim, seat);
    botSeatSendUnassign(seat);
    botSeatReset(seat, false);
    return false;
}

static void botHookReleased(void *ctx, BYTE seat) {
    ServerSim *sim = (ServerSim *)ctx;
    if (seat >= MAX_TANKS) return;
    botSeatFitForget((int)seat);
    if (udpServer.botSeats[seat].state == BOT_SEAT_LOCAL) return;
    botSlotRelease(sim, seat);
    botSeatSendUnassign(seat);
    botSeatReset(seat, false);
}

static bool botHostRecHostedInfo(BYTE slot, uint16_t *placeGen,
                                 char *hostName);

/* The name of the host a seat's brain runs on: the lobby row's name. */
static bool botHookHostName(void *ctx, BYTE seat, char *out, size_t cap) {
    const BotHostSeat *bs;
    (void)ctx;
    if (seat >= MAX_TANKS || out == NULL || cap == 0) return false;
    bs = &udpServer.botSeats[seat];
    if (bs->state == BOT_SEAT_LOCAL || bs->host < 0 ||
        bs->host >= MAX_BOT_HOSTS || !udpServer.botHosts[bs->host].connected) {
        return false;
    }
    SDL_strlcpy(out, udpServer.botHosts[bs->host].name, cap);
    return out[0] != '\0';
}

/* A scenario takes a seat on a Bot Host off the field
 * (botManagerRemoveBotKeepSeat): while the server's own child is away its
 * brain is not built here for the park. */
static bool botHookNoBrainHere(void *ctx) {
    (void)ctx;
    return botHostNoBrainHere();
}

/* The bot manager's hooks for the seats on Bot Hosts. */
static void botHostSetHooks(ServerSim *sim) {
    BotRemoteHooks hooks;
    memset(&hooks, 0, sizeof(hooks));
    hooks.ctx         = sim;
    hooks.teamMsg     = botHookTeamMsg;
    hooks.hint        = botHookHint;
    hooks.initTable   = botHookInitTable;
    hooks.roundStart  = botHookRoundStart;
    hooks.released    = botHookReleased;
    hooks.hostName    = botHookHostName;
    hooks.noBrainHere = botHookNoBrainHere;
    botManagerSetRemoteHooks(sim, &hooks);
}

/* Turn Bot Hosts on or off to match the key and the list. */
static void botHostApplySettings(ServerSim *sim) {
    int s;
    bool want;

    udpServer.botHostOpen = botHostOpenToAll();
    want = udpServer.botHostOpen || !udpServer.noPlayerBotHosts ||
           udpServer.dsChildWanted;
    if (!want) {
        udpServer.botHostEnabled = false;
        botManagerSetRemoteHooks(sim, NULL);
        brainRecordSetHostedInfoFn(NULL);
        return;
    }
    if (udpServer.botHostEnabled) return;
    udpServer.botHostEnabled = true;
    udpServer.botHostLastState = -1;
    for (s = 0; s < MAX_TANKS; s++) {
        botSeatReset(s, false);
    }
    botHostSetHooks(sim);
    brainRecordSetHostedInfoFn(botHostRecHostedInfo);
    WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[bothost] Bot Host connections enabled");
    botHostRefreshManifest(sim, "start");
    udpServer.botHostQueryWhy = "server start";
}

/* brainrec.btr asks this per bot: a bot whose brain runs on a host gets the
 * hosted marker, with the gen of the assign that placed it there. */
static bool botHostRecHostedInfo(BYTE slot, uint16_t *placeGen,
                                 char *hostName) {
    const BotHostSeat *seat;
    if (slot >= MAX_TANKS || botHostSim == NULL) return false;
    seat = &udpServer.botSeats[slot];
    if (seat->state != BOT_SEAT_REMOTE || seat->host < 0 ||
        !botManagerIsRemote(botHostSim, slot)) {
        return false;
    }
    *placeGen = seat->placeGen;
    SDL_strlcpy(hostName, udpServer.botHosts[seat->host].name, 32);
    return true;
}

/* Say who may connect: the key and the list combine. */
static void botHostPrintRule(void) {
    if (!udpServer.botHostEnabled) return;
    if (udpServer.botHostAllowCount > 0 && udpServer.botHostKey[0] != '\0') {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Hosts taken: the %d listed, and each "
                        "must give the key", udpServer.botHostAllowCount);
    } else if (udpServer.botHostAllowCount > 0) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Hosts taken: the %d listed (no key)",
                        udpServer.botHostAllowCount);
    } else if (udpServer.botHostKey[0] != '\0') {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Hosts taken: any that gives the key "
                        "(no list, so none is asked for free slots)");
    }
    if (serverBotPoolKey() != NULL) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] Bot Hosts taken: the hosts of the bot "
                        "pool, from any address");
    }
    if (!udpServer.noPlayerBotHosts) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] each player's client runs a Bot Host for "
                        "this server's bots (-noplayerbothosts turns it off)");
    }
}

void serverBotHostPoolChanged(ServerSim *sim) {
    if (sim == NULL) return;
    botHostSim = sim;
    botHostApplySettings(sim);
}

bool serverBotHostCodeIsCustom(void) {
    return botHostCodeCustom;
}

void serverBotPoolFillUpdate(ServerSim *sim, BotPoolServerUpdate *u) {
    ServerState st;
    uint16_t held;
    int s, n;

    memset(u, 0, sizeof(*u));
    if (sim == NULL) return;
    st = serverSimGetState(sim);
    u->state = st == serverStateCountdown ? BOT_POOL_STATE_COUNTDOWN
             : st == serverStateRunning   ? BOT_POOL_STATE_RUNNING
             : st == serverStateGameOver  ? BOT_POOL_STATE_GAME_OVER
                                          : BOT_POOL_STATE_LOBBY;
    for (s = 0; s < MAX_TANKS; s++) {
        const BotHostSeat *seat = &udpServer.botSeats[s];
        if (udpServer.clients[s].connected && !udpServer.clients[s].botSlot) {
            u->humans++;
        }
        if (!botManagerIsBot(sim, (BYTE)s)) continue;
        u->bots++;
        if (seat->state == BOT_SEAT_LOCAL || seat->host < 0 ||
            seat->host >= MAX_BOT_HOSTS ||
            udpServer.botHosts[seat->host].localChild) {
            /* In this process or in the server's own child. */
            u->botsServer++;
        } else if (udpServer.botHosts[seat->host].playerHost) {
            u->botsPlayers++;
        } else {
            u->botsPool++;
        }
    }
    /* One bit for each seat. */
    held = serverSimHeldBotSeats(sim);
    for (s = 0; s < MAX_TANKS; s++) {
        if (held & (1u << s)) u->botsHeld++;
    }
    n = serverBotHostServerSlots(sim);
    u->ownSlots = (uint8_t)(n < 0 ? 0 : n > 255 ? 255 : n);
    u->wantsHosts = udpServer.botHostEnabled && udpServer.botHostOpen &&
                    botHostFreePlace(BOT_HOST_PLACE_POOL) >= 0 &&
                    botHostWanted(sim, NULL);
    for (s = 0; s < udpServer.brainManifest.brainCount &&
                u->brainCount < BOT_POOL_MAX_SERVER_BRAINS; s++) {
        const BrainSyncBrain *b = &udpServer.brainManifest.brains[s];
        BotPoolBrain *out = &u->brains[u->brainCount];
        if (strlen(b->name) > BOT_POOL_BRAIN_LEN) continue;
        SDL_strlcpy(out->name, b->name, sizeof(out->name));
        out->version = b->version;
        u->brainCount++;
    }
}

bool transportUdpServerSetBotHostKey(ServerSim *sim, const char *key) {
    if (sim == NULL) return false;
    botHostSim = sim;
    memset(udpServer.botHostKey, 0, sizeof(udpServer.botHostKey));
    if (key != NULL && strlen(key) > JOIN_BOT_HOST_KEY_LEN) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] -bothostkey is longer than %d characters",
                        JOIN_BOT_HOST_KEY_LEN);
        return false;
    }
    if (key != NULL) {
        SDL_strlcpy(udpServer.botHostKey, key, sizeof(udpServer.botHostKey));
    }
    botHostApplySettings(sim);
    return true;
}

bool transportUdpServerSetBotHostList(ServerSim *sim, const char *arg) {
    BotHostAddrList list;
    char err[256];
    int i, n = 0;

    if (sim == NULL) return false;
    botHostSim = sim;
    if (!botHostAddrListLoad(arg, &list, err, sizeof(err))) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET, "[bothost] -bothosts not used: %s", err);
        return false;
    }
    for (i = 0; i < list.count; i++) {
        struct in_addr ip;
        BoloAddr resolved;
        /* The allow list is IPv4: a name must give an IPv4 address. */
        if (bolo_resolve_addr(list.e[i].host, 0, AF_INET, &resolved) != 0 ||
            !boloAddrV4(&resolved, &ip)) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] -bothosts: cannot resolve \"%s\"; "
                            "list not used", list.e[i].host);
            return false;
        }
        udpServer.botHostAllow[n].ip = ip.s_addr;
        udpServer.botHostAllow[n].port = list.e[i].port;
        SDL_snprintf(udpServer.botHostAllowText[n],
                     sizeof(udpServer.botHostAllowText[n]), "%s:%u",
                     inet_ntoa(ip),
                     (unsigned)(list.e[i].port != 0
                                    ? list.e[i].port
                                    : BOT_HOST_DEFAULT_LISTEN_PORT));
        n++;
    }
    udpServer.botHostAllowCount = n;
    memset(udpServer.botHostAnnounce, 0, sizeof(udpServer.botHostAnnounce));
    memset(udpServer.botHostAnnounceTick, 0,
           sizeof(udpServer.botHostAnnounceTick));
    for (i = 0; i < n; i++) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[bothost] listed Bot Host: %s",
                        udpServer.botHostAllowText[i]);
    }
    botHostApplySettings(sim);
    return true;
}

void transportUdpServerSetPlayerBotHosts(ServerSim *sim, bool on) {
    if (sim == NULL) return;
    botHostSim = sim;
    udpServer.noPlayerBotHosts = !on;
    if (!on) {
        int h;
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            if (udpServer.botHosts[h].connected &&
                udpServer.botHosts[h].playerHost) {
                botHostDrop(sim, h, "player Bot Hosts turned off");
            }
        }
    }
    botHostApplySettings(sim);
}

/* ── The server's own Bot Host child ─────────────────────────────────── */

bool transportUdpServerDsChildBegin(ServerSim *sim,
                                    uint8_t *secretOut) {
    if (sim == NULL || secretOut == NULL) return false;
    botHostSim = sim;
    if (!serverFillRandomBytes(udpServer.dsChildSecret, BOT_HOST_TICKET_LEN)) {
        return false;
    }
    memcpy(secretOut, udpServer.dsChildSecret, BOT_HOST_TICKET_LEN);
    dsChildLostGame = false;
    udpServer.dsChildHaveSecret = true;
    udpServer.dsChildWanted = true;
    botHostApplySettings(sim);
    return udpServer.botHostEnabled;
}

void transportUdpServerDsChildEnd(ServerSim *sim, const char *why) {
    int h;
    udpServer.dsChildHaveSecret = false;
    memset(udpServer.dsChildSecret, 0, sizeof(udpServer.dsChildSecret));
    if (sim == NULL) return;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            udpServer.botHosts[h].localChild) {
            botHostDrop(sim, h, why != NULL ? why
                                            : "the server's Bot Host child "
                                              "stopped");
        }
    }
    /* dsChildWanted stays: a restart begins again with a new secret.
     * transportUdpServerDsChildGiveUp clears it. */
}

void transportUdpServerDsChildGiveUp(ServerSim *sim) {
    int s;
    udpServer.dsChildWanted = false;
    dsChildLostGame = false;
    dsChildDropped = false;
    if (sim == NULL) return;
    /* The child will not run at all: a seat still waiting for a host gets
     * its brain in the server's process, as every bot does with no child. */
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state == BOT_SEAT_LOCAL &&
            botManagerIsWaitingHost(sim, (BYTE)s)) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" runs in the server's "
                            "process: its Bot Host child will not start",
                            s, botSeatName(sim, s));
            (void)botManagerBuildWaiting(sim, (BYTE)s);
        }
    }
    botHostApplySettings(sim);
}

/* A waiting seat leaves the game. A seat the scenario owns goes back to
 * being held, as the scenario takes its bots out: the scenario fields it
 * again. Any other is added again at the next lobby or map rotation
 * (serverSimReAddLostBots). */
static void botHostWaitingSeatLeave(ServerSim *sim, int s) {
    const LobbyPlayer *lp = serverSimGetLobbyPlayer(sim, (BYTE)s);
    if (lp != NULL && lp->keepSeat) {
        serverSimUnfieldBot(sim, (BYTE)s);
    } else {
        botManagerLoseBot(sim, (BYTE)s);
    }
}

/* -bothostsonly, each service pass, at a safe point (not inside the bot
 * manager's hooks or the input path): in a running game that is not
 * paused, a seat that has waited -bothostsonly-wait for a Bot Host
 * (botManagerNoLocalWaitedTooLong) is dropped from the game as a lobby
 * Remove does, or a scenario's own seat goes back to being held, and the
 * players are told. In the lobby a seat waits with no limit. Then one
 * console line when the number of waiting bots changes. */
static void botHostNoLocalDropStep(ServerSim *sim) {
    int s, waiting = 0;
    bool counting = serverSimGetState(sim) == serverStateRunning &&
                    !serverSimIsGamePaused(sim) &&
                    !serverSimAreBotsPaused(sim);
    unsigned secs = (unsigned)(botManagerNoLocalWaitMs() / 1000u);
    for (s = 0; s < MAX_TANKS; s++) {
        char name[sizeof(botSeatNames[0])];
        const char *why;
        const char *args[1];
        const LobbyPlayer *lp;
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL ||
            !botManagerIsWaitingHost(sim, (BYTE)s)) {
            continue;
        }
        if (!counting || !botManagerNoLocalWaitedTooLong(sim, (BYTE)s)) {
            waiting++;
            continue;
        }
        SDL_strlcpy(name, botSeatName(sim, s), sizeof(name));
        why = botSeatWaitWhy[s][0] != '\0' ? botSeatWaitWhy[s]
                                           : "it has had no Bot Host";
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] bot %d \"%s\" dropped: no Bot Host took "
                        "it within %u s and -bothostsonly is set (%s)",
                        s, name, secs, why);
        WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] bot %d dropped: no Bot Host "
                    "took it within %u s and -bothostsonly is set (%s)",
                    s, secs, why);
        botSeatWaitWhy[s][0] = '\0';
        botSeatHeldRetryTick[s] = 0;
        lp = serverSimGetLobbyPlayer(sim, (BYTE)s);
        if (lp != NULL && lp->keepSeat) {
            /* A seat the scenario owns goes back to being held, as the
               scenario takes its bots out: the scenario fields it again. */
            serverSimUnfieldBot(sim, (BYTE)s);
        } else {
            serverSimRemoveBot(sim, (BYTE)s);
        }
        args[0] = name;
        botHostTellAll(sim, STR_BOTHOST_NO_LOCAL_DROPPED, 1, args);
    }
    if (waiting != botHostWaitingLogged) {
        botHostWaitingLogged = waiting;
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] %d bot%s wait%s for a Bot Host "
                        "(-bothostsonly)", waiting, waiting == 1 ? "" : "s",
                        waiting == 1 ? "s" : "");
    }
}

/* A seat still waiting for a Bot Host leaves the game, as a client that is
 * gone does, while the child is lost for the game, or once it has waited
 * BOT_WAIT_HOST_MAX_MS in a running game (botManagerWaitedTooLong). A seat
 * another host took or is taking stays: an offer ends first. With
 * -bothostsonly botHostNoLocalDropStep decides instead. */
static void botHostRemoveWaitingSeats(ServerSim *sim) {
    int s;
    if (sim == NULL) return;
    if (botHostNoLocal) {
        botHostNoLocalDropStep(sim);
        return;
    }
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL ||
            !botManagerIsWaitingHost(sim, (BYTE)s)) {
            continue;
        }
        if (dsChildLostGame) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" leaves the game: the "
                            "server's Bot Host child is lost for this game "
                            "(game tick %u)",
                            s, botSeatName(sim, s), (unsigned)serverSimGetTick(sim));
            WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] bot %d leaves the game: "
                        "the server's Bot Host child is lost for this game",
                        s);
        } else if (botManagerWaitedTooLong(sim, (BYTE)s)) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" leaves the game: it "
                            "waited %u s for a Bot Host; it comes back at "
                            "the next game (game tick %u)",
                            s, botSeatName(sim, s),
                            (unsigned)(BOT_WAIT_HOST_MAX_MS / 1000u),
                            (unsigned)serverSimGetTick(sim));
            WB_LOG_INFO(WB_LOG_CAT_NET, "[bothost] bot %d leaves the game: "
                        "it waited %u s for a Bot Host", s,
                        (unsigned)(BOT_WAIT_HOST_MAX_MS / 1000u));
        } else {
            continue;
        }
        botHostWaitingSeatLeave(sim, s);
    }
}

void transportUdpServerDsChildLost(ServerSim *sim, const char *why) {
    transportUdpServerDsChildEnd(sim, why);
    dsChildLostGame = true;
    botHostRemoveWaitingSeats(sim);
}

bool serverDsChildJoinSource(const BoloAddr *fromAddr) {
    if (!udpServer.dsChildWanted || fromAddr == NULL) return false;
    botHostOwnIpsRefresh();
    return botHostAddrIsServerMachine(botHostV4(fromAddr),
                                      botHostOwnIp, botHostOwnIpCount);
}

bool transportUdpServerDsChildConnected(void) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            udpServer.botHosts[h].localChild) {
            return true;
        }
    }
    return false;
}

/* The lockstep wait (bot_host_lockstep.h). */
static BotHostLockstep dsLock;
static bool dsLockArmed;
static int dsLockWaitMs = TRANSPORT_UDP_LOCKSTEP_WAIT_MS_DEFAULT;
static uint32_t dsLockStatArmed, dsLockStatMet, dsLockStatLate;
static double dsLockStatWaitMs;

void transportUdpServerSetLockstepWaitMs(int ms) {
    /* 0 to 18: a wait of the whole 20 ms tick or more would leave the tick
     * no time of its own. */
    if (ms < 0) ms = 0;
    if (ms > TRANSPORT_UDP_LOCKSTEP_WAIT_MS_MAX) {
        ms = TRANSPORT_UDP_LOCKSTEP_WAIT_MS_MAX;
    }
    dsLockWaitMs = ms;
}

int transportUdpServerGetLockstepWaitMs(void) {
    return dsLockWaitMs;
}

static void dsLockCounts(uint32_t *cnt) {
    int s;
    for (s = 0; s < MAX_TANKS; s++) {
        cnt[s] = udpServer.clients[s].inputNewCount;
    }
}

void transportUdpServerLockstepArm(ServerSim *sim) {
    bool on[MAX_TANKS];
    uint32_t cnt[MAX_TANKS];
    int s;
    dsLockArmed = false;
    /* A whole-game pause: the state stays running and the server keeps
     * sending, but the child's bots send no move, so the server does not
     * wait for one. (While only the bots are paused the child sends a
     * brake move for each snapshot, as for a think.) */
    if (sim == NULL || dsLockWaitMs <= 0 || !udpServer.botHostEnabled ||
        serverSimGetState(sim) != serverStateRunning ||
        serverSimIsGamePaused(sim)) {
        return;
    }
    for (s = 0; s < MAX_TANKS; s++) {
        const BotHostSeat *seat = &udpServer.botSeats[s];
        on[s] = seat->state == BOT_SEAT_REMOTE && seat->host >= 0 &&
                seat->host < MAX_BOT_HOSTS &&
                udpServer.botHosts[seat->host].connected &&
                udpServer.botHosts[seat->host].localChild &&
                udpServer.clients[s].connected && udpServer.clients[s].botSlot;
    }
    dsLockCounts(cnt);
    botHostLockstepArm(&dsLock, on, cnt, MAX_TANKS);
    dsLockArmed = dsLock.wanted > 0;
}

double transportUdpServerLockstepWait(ServerSim *sim) {
    Uint64 start, freq;
    double waited = 0.0;
    uint32_t cnt[MAX_TANKS];
    BotHostLockstepStep step;
    if (!dsLockArmed || sim == NULL) return 0.0;
    dsLockArmed = false;
    if (serverSimGetState(sim) != serverStateRunning) return 0.0;
    dsLockStatArmed++;
    start = SDL_GetPerformanceCounter();
    freq = SDL_GetPerformanceFrequency();
    for (;;) {
        dsLockCounts(cnt);
        waited = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 /
                 (double)freq;
        step = botHostLockstepStep(
            botHostLockstepMissing(&dsLock, cnt, MAX_TANKS), dsLock.wanted,
            waited, dsLockWaitMs);
        if (step != BOT_HOST_LOCKSTEP_WAIT) break;
        SDL_DelayNS(200000);   /* 0.2 ms */
        /* The packets only: this is still the same tick. */
        transportUdpServerRecvPacketsOnly(sim);
    }
    if (step == BOT_HOST_LOCKSTEP_MET) dsLockStatMet++;
    if (step == BOT_HOST_LOCKSTEP_LATE) dsLockStatLate++;
    if (step == BOT_HOST_LOCKSTEP_MET || step == BOT_HOST_LOCKSTEP_LATE) {
        if (botHostLockstepEnd(&dsLock, cnt, MAX_TANKS) > 0) {
            static uint32_t lastLogTick;
            static bool logged;
            /* At most one line in 30 s: a slow brain rests again and again. */
            if (!logged || udpServer.tickCount - lastLogTick >= 1500u) {
                logged = true;
                lastLogTick = udpServer.tickCount;
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] a bot in the server's child keeps "
                                "sending its move later than the %d ms the "
                                "server waits; the server does not wait for "
                                "it for the next %d ticks",
                                dsLockWaitMs, BOT_HOST_LOCKSTEP_REST_ARMS);
            }
        }
    }
    dsLockStatWaitMs += waited;
    return waited;
}

void transportUdpServerLockstepStats(uint32_t *armed, uint32_t *met,
                                     uint32_t *late, double *waitMs) {
    if (armed) *armed = dsLockStatArmed;
    if (met) *met = dsLockStatMet;
    if (late) *late = dsLockStatLate;
    if (waitMs) *waitMs = dsLockStatWaitMs;
}

/* ── Placement settings ───────────────────────────────────────────────── */

static int botHostSmallSlots = BOT_HOST_SMALL_SLOTS_DEFAULT;
static double botHostSmallBias = BOT_HOST_SMALL_BIAS_DEFAULT;
static BotHostPlaceLag botHostLag = {
    BOT_HOST_LAG_REF_MS_DEFAULT, BOT_HOST_LAG_MAX_MS_DEFAULT,
    BOT_HOST_LAG_GAIN_DEFAULT
};

void transportUdpServerSetBotHostLag(int refMs, int maxMs) {
    if (refMs < 0) refMs = BOT_HOST_LAG_REF_MS_DEFAULT;
    if (maxMs < 0) maxMs = BOT_HOST_LAG_MAX_MS_DEFAULT;
    if (refMs > 10000) refMs = 10000;
    if (maxMs > 60000) maxMs = 60000;
    botHostLag.refMs = (double)refMs;
    botHostLag.maxMs = (double)maxMs;
    if (refMs == 0) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[bothost] placement: lag not counted");
    } else if (maxMs == 0) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] placement: lag counts 1 + lag / %d ms, "
                        "no lag ceiling", refMs);
    } else {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] placement: lag counts 1 + lag / %d ms; "
                        "a host over %d ms gets no new bots while one at "
                        "or under it has room", refMs, maxMs);
    }
}

void transportUdpServerSetBotHostPlacement(int smallSlots, double bias) {
    if (smallSlots < 0) smallSlots = BOT_HOST_SMALL_SLOTS_DEFAULT;
    if (smallSlots > 255) smallSlots = 255;
    if (!(bias >= 0.0)) bias = BOT_HOST_SMALL_BIAS_DEFAULT; /* also a NaN */
    if (bias > 1.0) bias = 1.0;
    botHostSmallSlots = smallSlots;
    botHostSmallBias = bias;
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] placement: a host of %d slot%s or fewer counts "
                    "%.2f slot%s fewer",
                    smallSlots, smallSlots == 1 ? "" : "s", bias,
                    bias == 1.0 ? "" : "s");
}

/* Each player gets a ticket for the host inside its client: once a second
 * after its connection is made (so the join's own events are done), again
 * at each game start and in the lobby, since a client may begin a new
 * session for a round, and again when the bots' brain it names changes
 * (the lobby's first bot, or another brain), at most once a second. The
 * ticket is the same for the whole connection; a new connection (a
 * rejoin) gets a new one. */
#define BOT_HOST_TICKET_DELAY_TICKS 50

static void botHostServiceTickets(ServerSim *sim) {
    int s;
    uint32_t starts = botManagerGameStarts(sim);
    char brain[BOT_HOST_BRAIN_NAME_LEN];

    if (!udpServer.botHostEnabled || udpServer.noPlayerBotHosts) return;
    brain[0] = '\0';
    for (s = 0; s < MAX_TANKS; s++) {
        /* The brain the server's bots run, for the host's capacity. */
        const char *path;
        if (!botManagerIsBot(sim, (BYTE)s)) continue;
        path = botManagerGetBrainPath(sim, (BYTE)s);
        if (path == NULL || path[0] == '\0') continue;
        serverBotHostBrainName(path, brain, sizeof(brain));
        break;
    }
    for (s = 0; s < MAX_TANKS; s++) {
        UdpServerClient *c = &udpServer.clients[s];
        ControlEvent evt;
        if (!c->connected || c->botSlot || c->connId == 0) continue;
        if (udpServer.controlSyncInProgress[s]) continue;
        if (udpServer.playerTicketConnId[s] != c->connId) {
            if (!serverFillRandomBytes(udpServer.playerTicket[s],
                                       BOT_HOST_TICKET_LEN)) {
                continue;
            }
            udpServer.playerTicketConnId[s] = c->connId;
            /* First send after the delay. */
            udpServer.playerTicketTick[s] = udpServer.tickCount;
            udpServer.playerTicketStarts[s] = 0xFFFFFFFFu;
            continue;
        }
        if (udpServer.playerTicketStarts[s] == starts &&
            strcmp(udpServer.playerTicketBrain[s], brain) == 0) {
            continue;
        }
        if (udpServer.tickCount - udpServer.playerTicketTick[s] <
            BOT_HOST_TICKET_DELAY_TICKS) {
            continue;
        }
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_BOT_HOST_TICKET;
        evt.u.botHostTicket.player = (uint8_t)s;
        memcpy(evt.u.botHostTicket.ticket, udpServer.playerTicket[s],
               BOT_HOST_TICKET_LEN);
        SDL_strlcpy(evt.u.botHostTicket.brain, brain,
                    sizeof(evt.u.botHostTicket.brain));
        udpClientDeliverControl(c, &evt);
        if (udpServer.playerTicketStarts[s] == 0xFFFFFFFFu) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] player %d \"%s\" sent a Bot Host "
                            "ticket", s, c->playerName);
        } else if (udpServer.playerTicketStarts[s] == starts) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] player %d \"%s\" sent its Bot Host "
                            "ticket again: the bots' brain is now \"%s\"",
                            s, c->playerName, brain);
        }
        SDL_strlcpy(udpServer.playerTicketBrain[s], brain,
                    sizeof(udpServer.playerTicketBrain[s]));
        udpServer.playerTicketStarts[s] = starts;
        udpServer.playerTicketTick[s] = udpServer.tickCount;
    }
}

void serverBotHostsFree(void) {
    int h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        botHostFileReset(&udpServer.botHosts[h]);
        bulkSenderReset(&udpServer.botHosts[h].bulk);
        /* The open upload file and the piece being received. */
        serverBotRecHostGone(h);
    }
    brainSyncFree(&udpServer.brainManifest);
    free(udpServer.brainManifestBlob);
    udpServer.brainManifestBlob = NULL;
    udpServer.brainManifestBlobLen = 0;
    free(udpServer.brainManifestBlob2);
    udpServer.brainManifestBlob2 = NULL;
    udpServer.brainManifestBlob2Len = 0;
    udpServer.brainManifestGen = 0;
}

void serverBotHostsShutdown(ServerSim *sim) {
    /* A merge that still runs ends by itself; its answer has no host to go
     * to in the next server. */
    serverBotRecShutdown();
    if (sim != NULL) {
        /* The sim holds no hook into this transport any more. The bots a
         * host ran are not built in this process again here: the one
         * caller (serverInstanceShutdown) destroys the bot manager next,
         * and a brain for each such bot would be loaded only to be freed.
         * A caller that ticks the sim on after this must give those bots
         * back itself (botManagerClearRemote). */
        botManagerSetRemoteHooks(sim, NULL);
    }
    brainRecordSetHostedInfoFn(NULL);
    /* While the socket is still open: BYE to the bot pool. */
    serverBotPoolShutdown();
    udpServer.botHostEnabled = false;
    serverBotHostsFree();
    serverBotHostsReset();
}

void serverBotHostsReset(void) {
    int s, h;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        botHostFileReset(&udpServer.botHosts[h]);
        bulkSenderReset(&udpServer.botHosts[h].bulk);
        serverBotRecHostGone(h);
    }
    memset(udpServer.botHosts, 0, sizeof(udpServer.botHosts));
    memset(botHostRowSent, 0, sizeof(botHostRowSent));
    memset(botHostCpuSent, BOT_HOST_CPU_UNKNOWN, sizeof(botHostCpuSent));
    botHostCpuSentInit = true;
    memset(botHostCpuLogged, 0, sizeof(botHostCpuLogged));
    memset(botHostCpuBotSentHave, 0, sizeof(botHostCpuBotSentHave));
    memset(botHostLagSentHave, 0, sizeof(botHostLagSentHave));
    memset(botHostRecBytesSentHave, 0, sizeof(botHostRecBytesSentHave));
    memset(botHostRowSlotsSentHave, 0, sizeof(botHostRowSlotsSentHave));
    memset(botHostRowLimitsSentHave, 0, sizeof(botHostRowLimitsSentHave));
    memset(botHostRowBrainSentHave, 0, sizeof(botHostRowBrainSentHave));
    memset(botHostMachine, 0, sizeof(botHostMachine));
    for (h = 0; h < MAX_BOT_HOSTS; h++) botHostMachine[h].other = -1;
    memset(botHostMachineKnown, 0, sizeof(botHostMachineKnown));
    botHostMachineLogged[0] = '\0';
    botHostSaltHave = false;
    botHostRoundOwed = false;
    botHostRoundOwedWhy = "";
    botHostLimitLogged = -100;
    botHostServerCpuInit = false;
    botHostServerCpuValue = (uint8_t)BOT_HOST_CPU_UNKNOWN;
    for (h = 0; h <= MAX_BOT_HOSTS; h++) botHostOvrResetHost(h);
    botHostServerFreeHave = false;
    botHostServerFreeValue = (uint8_t)BOT_HOST_FREE_UNKNOWN;
    botHostRecWasOn = false;
    botPoolAnnounceLimitInit(&botHostAnnounceLimit);
    memset(botHostAnnounceLogged, 0, sizeof(botHostAnnounceLogged));
    botHostAnnounceLoggedNext = 0;
    memset(botHostVersionLogged, 0, sizeof(botHostVersionLogged));
    botHostVersionLoggedCount = 0;
    botHostVersionLoggedNext = 0;
    botHostRuleShown = false;
    botHostTestOtherComputer =
        SDL_getenv("WINBOLO_BOTHOST_TEST_OTHER_COMPUTER") != NULL;
    botHostPlaceStateReset();
    /* The per-seat placement bookkeeping starts again with the seats. */
    memset(botSeatFitTick, 0, sizeof(botSeatFitTick));
    memset(botSeatFitCache, 0, sizeof(botSeatFitCache));
    botSeatFitBuilds = 0;
    botHostOverWarnInit(&botHostOverWarn);
    memset(botHostBadGaveTick, 0, sizeof(botHostBadGaveTick));
    memset(botHostBadGave, 0, sizeof(botHostBadGave));
    for (s = 0; s < MAX_TANKS; s++) {
        memset(&udpServer.botSeats[s], 0, sizeof(udpServer.botSeats[s]));
        udpServer.botSeats[s].host = -1;
    }
    udpServer.botHostLastState = -1;
    dsChildLostGame = false;
    dsChildDropped = false;
    memset(botSeatWaitWhy, 0, sizeof(botSeatWaitWhy));
    memset(botSeatHeldRetryTick, 0, sizeof(botSeatHeldRetryTick));
    botHostWaitingLogged = 0;
}

/* ── Per-tick service ──────────────────────────────────────────────────── */

/* A full-view seat reads every mine on the map, as an in-process full-view
 * bot does from the server map. Its bot connection is sent the server's mine
 * list a few columns per tick once its map download is done; later mines
 * reach it through the event drain. */
static void botSeatSeedMines(ServerSim *sim, int s) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    GameSim *gs = serverSimGetGameSim(sim);
    int sent = 0;

    if (seat->mineSeedDone) return;
    if (serverSimIsShadowCulled(sim, (BYTE)s) || gs == NULL ||
        gs->mns == NULL || !gs->mns->minesHiddenMines) {
        seat->mineSeedDone = true;
        return;
    }
    while (seat->mineSeedColumn < MINES_ARRAY_SIZE &&
           sent < BOT_SEAT_MINES_PER_TICK) {
        int x = seat->mineSeedColumn;
        int y;
        bool full = false;
        for (y = 0; y < MINES_ARRAY_SIZE; y++) {
            GameEvent ev;
            uint8_t evBuf[GAME_EVENT_MAX_WIRE_SIZE];
            int evLen;
            if (!gs->mns->pos[x][y]) continue;
            memset(&ev, 0, sizeof(ev));
            ev.type = EVENT_MINE_VISIBLE;
            ev.data[0] = (BYTE)x;
            ev.data[1] = (BYTE)y;
            /* Bit 7 as for a mine everyone sees, and who laid it: 0x7F when
             * the server has no layer for it. */
            {
                BYTE layer = minesGetOwner(&gs->mns, (BYTE)x, (BYTE)y);
                ev.data[2] = (BYTE)(0x80 | (layer < MAX_TANKS ? layer : 0x7F));
            }
            evLen = packGameEvent(evBuf, &ev);
            if (!channelSend(&udpServer.channelMux[s], CHANNEL_GAME, evBuf,
                             (uint16_t)evLen)) {
                full = true;
                break;
            }
            sent++;
        }
        if (full) return;  /* the column again next tick */
        seat->mineSeedColumn++;
    }
    if (seat->mineSeedColumn >= MINES_ARRAY_SIZE) seat->mineSeedDone = true;
}

/* The wide bulk receive rings (channel_mux.h), one for each host place,
 * made the first time a host connects there and kept for the program's
 * life: about 1.3 MB each. A host's recording upload comes on CHANNEL_BULK,
 * and the built-in ring (24 KB) caps it near 1 MB/s. */
static void *s_wideRecv[MAX_BOT_HOSTS];

static void botHostAttachWideRecv(int h) {
    BotHostConn *hc;
    if (h < 0 || h >= MAX_BOT_HOSTS) return;
    hc = &udpServer.botHosts[h];
    if (s_wideRecv[h] == NULL) {
        s_wideRecv[h] = malloc(channelBulkWideRecvBytes(CHANNEL_BULK_WIDE_WINDOW,
                                                        CHANNEL_BULK_WIDE_SEG));
        if (s_wideRecv[h] == NULL) return;   /* the built-in ring stays */
    }
    (void)channelBulkUseWideRecv(&hc->channelMux, s_wideRecv[h],
                                 CHANNEL_BULK_WIDE_WINDOW, CHANNEL_BULK_WIDE_SEG);
}

uint32_t serverBotHostBulkWide(int h) {
    const ChannelState *c;
    if (h < 0 || h >= MAX_BOT_HOSTS) return 0;
    c = &udpServer.botHosts[h].channelMux.ch[CHANNEL_BULK];
    if (c->recvWindow <= CHANNEL_BULK_WINDOW) return 0;
    return (c->recvSegSize << 20) | (c->recvWindow & 0xFFFFFu);
}

static void botHostPump(int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    int frames;
    bulkSenderPump(&hc->bulk, &hc->channelMux);
    channelTick(&hc->channelMux, udpServer.tickCount, hc->pingMs);
    for (frames = 0; frames < MAP_DOWNLOAD_FRAMES_PER_TICK; frames++) {
        uint8_t cbuf[UDP_MAX_PAYLOAD];
        int frameLen = channelBuildFrame(&hc->channelMux,
                                         cbuf + PACKET_HEADER_SIZE,
                                         UDP_MAX_PAYLOAD - PACKET_HEADER_SIZE);
        if (frameLen <= 2) break;
        packHeader(cbuf, PACKET_CHANNEL, hc->outSequence++);
        srvSendTo(cbuf, PACKET_HEADER_SIZE + frameLen, &hc->addr);
    }
}

/* ── Placement ─────────────────────────────────────────────────────────── */

/* Ticks between two moves while a game runs, so bots do not jump around:
 * 3 s. In the first 10 s of a game a move may happen each tick, so the bots
 * of a game with no lobby reach their hosts at once. */
#define BOT_HOST_MOVE_TICKS        150
#define BOT_HOST_START_PLACE_TICKS 500
/* Ticks between looks at the server's own capacity answer. */
#define BOT_HOST_CAP_POLL_TICKS    50

/* The server's own slots: the smallest capacity answer among its bots'
 * brains, or the last one known, or the default for this machine (logical
 * cores - 1). */
static int botHostServerSlots(ServerSim *sim) {
    if (botHostNoLocal) {
        if (botHostSrvSlots.logged != 0) {
            botHostSrvSlots.logged = 0;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] the server counts as a host with 0 "
                            "slots (-bothostsonly)");
        }
        return 0;
    }
    if (!botHostSrvSlots.polled ||
        udpServer.tickCount - botHostSrvSlots.lastTick >=
            BOT_HOST_CAP_POLL_TICKS) {
        BotPoolStats ps;
        botHostSrvSlots.polled = true;
        botHostSrvSlots.lastTick = udpServer.tickCount;
        memset(&ps, 0, sizeof(ps));
        botManagerGetPoolStats(sim, &ps);
        /* The host bot capacity (-botcapacity, or the CPU speed test with
           the bot brain's answer) comes first. -1 (no cap) and -2 (the test
           still runs) fall back to the active brains' answer. */
        if (ps.hostBotCapacity >= 0) {
            botHostSrvSlots.known = ps.hostBotCapacity;
            botHostSrvSlots.knownFrom = "the server's host bot capacity";
        } else if (ps.brainCapacity > 0) {
            botHostSrvSlots.known = ps.brainCapacity;
            botHostSrvSlots.knownFrom = "the brain's capacity answer";
        }
    }
    if (serverSimGetServerBotSlots(sim) >= 0) {
        botHostSrvSlots.known = serverSimGetServerBotSlots(sim);
        botHostSrvSlots.knownFrom = "-botcapacity";
    }
    {
        int slots = botHostSrvSlots.known;
        const char *from = botHostSrvSlots.knownFrom;
        if (slots < 0) {
            BrainMachineInfo machine;
            memset(&machine, 0, sizeof(machine));
            brainCapacityGetMachine(&machine);
            slots = brainCapacityDefault(&machine);
            from = "this machine's default capacity";
        }
        if (slots != botHostSrvSlots.logged) {
            botHostSrvSlots.logged = slots;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] the server counts as a host with %d "
                            "slots (%s)", slots, from);
        }
        return slots;
    }
}

static int botHostServerSlotsRow(ServerSim *sim) {
    return botHostServerSlots(sim);
}

int serverBotHostServerSlots(ServerSim *sim) {
    if (sim == NULL) return 0;
    return botHostServerSlots(sim);
}

/* The bots the server runs itself now (in-process brains). */
int serverBotHostServerBots(ServerSim *sim) {
    int s, n = 0;
    if (sim == NULL) return 0;
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.botSeats[s].state != BOT_SEAT_LOCAL) continue;
        if (!botManagerIsBot(sim, (BYTE)s)) continue;
        if (botManagerIsRemote(sim, (BYTE)s)) continue;
        /* A seat waiting for a host has no brain here. */
        if (botManagerIsWaitingHost(sim, (BYTE)s)) continue;
        n++;
    }
    return n;
}

/* The bot may change where its brain runs now: in a running game not while
 * it carries a pill or its builder is out. */
static bool botSeatMayMove(ServerSim *sim, int s, bool running) {
    if (!running) return true;
    /* A held seat has no brain whose state a move could lose. */
    if (botManagerIsHeld(sim, (BYTE)s)) return true;
    if (sim->sim.tanks[s] != NULL &&
        tankGetNumCarriedPills(&sim->sim.tanks[s]) > 0) {
        return false;
    }
    if (sim->sim.lgmen[s] != NULL && lgmIsOut(&sim->sim.lgmen[s])) {
        return false;
    }
    return true;
}

/* An in-process bot seat that may be offered to a host. */
static bool botSeatLocalOfferable(ServerSim *sim, int s) {
    const BotHostSeat *seat = &udpServer.botSeats[s];
    const char *path;
    char brainName[BOT_HOST_BRAIN_NAME_LEN];
    if (seat->state != BOT_SEAT_LOCAL) return false;
    /* A seat that waits for a host (the server's child was lost, or
     * -bothostsonly) may go at once, however often it came back. */
    if (seat->noReturn && !botManagerIsWaitingHost(sim, (BYTE)s)) {
        return false;
    }
    if (!botManagerIsBot(sim, (BYTE)s)) return false;
    if (botManagerIsRemote(sim, (BYTE)s)) return false;
    if (udpServer.clients[s].connected) return false;
    path = botManagerGetBrainPath(sim, (BYTE)s);
    if (path == NULL || path[0] == '\0') return false;
    /* A host runs only brains whose files it was sent. */
    serverBotHostBrainName(path, brainName, sizeof(brainName));
    return brainSyncFindBrain(&udpServer.brainManifest, brainName) != NULL;
}

/* Offers in-process seat s to host h. */
static bool botSeatOffer(ServerSim *sim, int s, int h, const char *why) {
    BotHostSeat *seat = &udpServer.botSeats[s];
    if (h < 0 || h >= MAX_BOT_HOSTS || botHostEffSlots(h) <= 0) {
        /* A host with 0 slots (on the server's computer, its group not
         * known yet, or set to 0) never gets a bot, by any path. */
        return false;
    }
    if (!botSeatHostMayRun(sim, s, h)) {
        /* Not this bot on this host (bot_host_guard.h), by any path. */
        return false;
    }
    if (!serverFillRandomBytes(seat->token, sizeof(seat->token))) {
        WB_LOG_ERROR(WB_LOG_CAT_NET, "[bothost] no random bytes for a token");
        return false;
    }
    seat->state = BOT_SEAT_PENDING;
    seat->host = (int8_t)h;
    seat->sinceTick = udpServer.tickCount;
    seat->sinceMs = SDL_GetTicks();
    seat->reloadOwed = false;
    botSeatSendAssign(sim, s, false);
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] bot %d \"%s\" offered to Bot Host \"%s\" "
                    "(%s, %d/%u slots used)",
                    s, botSeatName(sim, s), udpServer.botHosts[h].name, why,
                    botHostUsedSlots(h), (unsigned)botHostEffSlots(h));
    return true;
}

/* Ticks after a join when a round trip of 0 ms still means "not measured
 * yet". */
#define BOT_HOST_LAG_WAIT_TICKS    250

/* Brings the smoothed lag of host h up to date, once a tick. */
static void botHostUpdateLag(int h) {
    BotHostConn *hc = &udpServer.botHosts[h];
    uint16_t raw;
    if (hc->localChild) {
        /* The server's own child: the same computer, lag 0. */
        hc->lagMs = 0.0;
        hc->lagKnown = true;
        return;
    }
    /* A player host counts its player's game ping, which is not smoothed
     * (one round trip per pong), so the smoothing below stays; with no
     * player ping yet it counts its own measured lag. */
    raw = botHostLagRaw(hc->playerHost, botHostOwnerPing(hc), hc->pingMs);
    /* 0 is the value before the first pong: count it only once the host
     * has been here long enough to have one (a LAN round trip can be
     * under 1 ms). */
    if (raw == 0 && udpServer.tickCount - hc->lagConnTick <
                    BOT_HOST_LAG_WAIT_TICKS) {
        return;
    }
    botHostLagSmooth(&hc->lagMs, &hc->lagKnown, (double)raw,
                     BOT_HOST_LAG_SMOOTH_TICKS);
}

/* ── Bot overruns on a host ────────────────────────────────────────────── */

/* The overrun rules (botHostOverrunProbe in bot_host_link.c): once a second
 * each host, the server's own process too, is probed for its bots' new
 * overruns over their new thinks. Index i is the place in the placement's
 * host table: 0 the server, h + 1 Bot Host h. */
#define BOT_HOST_OVR_PROBE_TICKS 50

static const BotHostOverrunCfg *botHostOvrConfig(void) {
    if (!botHostOvrCfgSet) {
        botHostOverrunCfgDefaults(&botHostOvrCfg);
        botHostOvrCfgSet = true;
    }
    return &botHostOvrCfg;
}

/* The newest free CPU percent of host i, or BOT_HOST_FREE_UNKNOWN when it is
 * older than two readings (a Bot Host sends one each 5 s). */
static uint8_t botHostOvrFree(int i) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    int secs = cfg->freeSampleSecs > 5 ? cfg->freeSampleSecs : 5;
    uint32_t fresh = (uint32_t)secs * 2u * 50u;
    if (i == 0) {
        if (botHostServerFreeValue > 100 ||
            udpServer.tickCount - botHostServerFreeTick > fresh) {
            return (uint8_t)BOT_HOST_FREE_UNKNOWN;
        }
        return botHostServerFreeValue;
    }
    {
        const BotHostConn *hc = &udpServer.botHosts[i - 1];
        if (!hc->connected || hc->cpuFree > 100 ||
            udpServer.tickCount - hc->cpuFreeTick > fresh) {
            return (uint8_t)BOT_HOST_FREE_UNKNOWN;
        }
        return hc->cpuFree;
    }
}

static const char *botHostOvrName(int i) {
    return i == 0 ? "the server" : udpServer.botHosts[i - 1].name;
}

static const char *botHostOvrKind(int i) {
    return i == 0 ? "" : "Bot Host ";
}

/* The numbers a decision used, for the console. */
static void botHostOvrNumbers(const BotHostOverrunReport *rep, char *out,
                              size_t sz) {
    char avg[16], cost[16], pred[16], lc[16], hb[16];
    if (rep->freeKnown) {
        SDL_snprintf(avg, sizeof(avg), "%.1f%%", rep->freeAvg);
    } else {
        SDL_strlcpy(avg, "unknown", sizeof(avg));
    }
    if (rep->costKnown) {
        SDL_snprintf(cost, sizeof(cost), "%.2f%%%s", rep->oneBotCost,
                     rep->costFromBudget ? " (full budget)" : "");
    } else {
        SDL_strlcpy(cost, "unknown", sizeof(cost));
    }
    if (rep->freeKnown && rep->costKnown) {
        SDL_snprintf(pred, sizeof(pred), "%.1f%%", rep->predicted);
    } else {
        SDL_strlcpy(pred, "unknown", sizeof(pred));
    }
    if (rep->lowestClean >= 0) {
        SDL_snprintf(lc, sizeof(lc), "%d%%", rep->lowestClean);
    } else {
        SDL_strlcpy(lc, "none", sizeof(lc));
    }
    if (rep->highestBad >= 0) {
        SDL_snprintf(hb, sizeof(hb), "%d%%", rep->highestBad);
    } else {
        SDL_strlcpy(hb, "none", sizeof(hb));
    }
    SDL_snprintf(out, sz, "free CPU average %s, one-bot cost %s, predicted "
                 "free %s, lowest clean free %s, highest bad free %s",
                 avg, cost, pred, lc, hb);
}

static void botHostOvrLimitText(int limit, int slots, char *out, size_t sz) {
    if (limit < 0) {
        SDL_snprintf(out, sz, "none (%d slots)", slots);
    } else {
        SDL_snprintf(out, sz, "%d", limit);
    }
}

/* The round log (.wbv) records: only with -record-bothost-data (or the
 * client's "Record Bot Host Data" setting) and while the log records. */
static bool botHostRecOn(void) {
    return botHostRecordData && logIsRecording();
}

static void botHostRecPut(const BotHostRecord *rec) {
    uint8_t buf[BOTHOST_RECORD_MAX_BYTES];
    int n = botHostRecordEncode(rec, buf, (int)sizeof(buf));
    if (n > 0) {
        logAddEvent(log_BotHostData, 0, 0, 0, 0, (unsigned short)n,
                    (char *)buf);
    }
}

bool serverBotHostRecordPut(const BotHostRecord *rec) {
    if (rec == NULL || !botHostRecOn()) return false;
    botHostRecPut(rec);
    return true;
}

static void botHostRecHost(int i) {
    BotHostRecord r;
    memset(&r, 0, sizeof(r));
    r.kind = BOTHOST_RECORD_HOST;
    r.host = (uint8_t)i;
    r.player = (uint8_t)BOTHOST_RECORD_NONE;
    if (i == 0) {
        SDL_strlcpy(r.name, "Server", sizeof(r.name));
    } else {
        const BotHostConn *hc = &udpServer.botHosts[i - 1];
        if (hc->playerHost && hc->ownerSlot < MAX_TANKS) {
            r.player = hc->ownerSlot;
        }
        SDL_strlcpy(r.name, hc->name, sizeof(r.name));
    }
    botHostRecPut(&r);
    botHostRecHostSent[i] = true;
}

/* A DECISION record. mv (may be NULL) is the overrun move it is about:
 * its rates, m, rule and stay go into the record. */
static void botHostRecDecision(int i, uint8_t decision,
                               const BotHostOverrunReport *rep, int seat,
                               int toHost, const char *reason,
                               const BotHostOvrMove *mv) {
    BotHostRecord r;
    if (!botHostRecOn()) return;
    memset(&r, 0, sizeof(r));
    r.kind = BOTHOST_RECORD_DECISION;
    r.host = (uint8_t)i;
    r.decision = decision;
    r.limitBefore = botHostRecordByte(rep->limitBefore);
    r.limitAfter = botHostRecordByte(rep->newLimit);
    r.badProbes = (uint8_t)BOTHOST_RECORD_NONE;
    r.probes = botHostRecordByte(rep->probes);
    r.flags = (uint8_t)((rep->costKnown ? BOTHOST_RECORD_DEC_COST : 0u) |
                        (rep->freeKnown ? BOTHOST_RECORD_DEC_FREE : 0u) |
                        (rep->costFromBudget ? BOTHOST_RECORD_DEC_BUDGET
                                             : 0u));
    r.predictedTenths = botHostRecordTenthsS(rep->predicted);
    r.costTenths = botHostRecordTenthsU(rep->oneBotCost);
    r.freeAvgTenths = botHostRecordTenthsU(rep->freeAvg);
    r.lowestClean = botHostRecordByte(rep->lowestClean);
    r.highestBad = botHostRecordByte(rep->highestBad);
    r.seat = botHostRecordByte(seat);
    r.toHost = botHostRecordByte(toHost);
    SDL_strlcpy(r.reason, reason != NULL ? reason : "", sizeof(r.reason));
    r.srcRate = (uint16_t)BOTHOST_RECORD_RATE_NONE;
    r.dstRate = (uint16_t)BOTHOST_RECORD_RATE_NONE;
    r.moves = (uint8_t)BOTHOST_RECORD_NONE;
    r.rule = (uint8_t)BOTHOST_RULE_NONE;
    r.staySecs = (uint16_t)BOTHOST_RECORD_SECS_NONE;
    r.needStaySecs = (uint16_t)BOTHOST_RECORD_SECS_NONE;
    if (mv != NULL) {
        r.srcRate = botHostRecordHundredthsU(mv->srcPct);
        if (mv->seat >= 0) {
            if (mv->dstKnown) r.dstRate = botHostRecordHundredthsU(mv->dstPct);
            r.moves = botHostRecordByte(mv->moves);
            r.rule = (uint8_t)mv->rule;
            r.staySecs = botHostRecordSecs(mv->staySecs);
            r.needStaySecs = botHostRecordSecs(mv->needStaySecs);
        }
    }
    botHostRecPut(&r);
}

/* The full-budget estimate of host i (0: the server) as the free CPU
 * check's one-bot cost while no measured cost is known. */
static void botHostOvrSetFallback(int i) {
    uint32_t milli, budget;
    (void)botHostCpuShown(i == 0 ? MAX_BOT_HOSTS : i - 1, &milli, &budget);
    botHostOvr[i].costFallbackKnown = budget != BOT_HOST_CPU_MILLI_UNKNOWN;
    botHostOvr[i].costFallback =
        botHostOvr[i].costFallbackKnown ? (double)budget / 1000.0 : 0.0;
}

/* A spread decision (BOTHOST_DECISION_PLACE or _SPREAD_MOVE) for the round
 * log, with the free CPU check of the host the bot goes to (to: 0 the
 * server, h + 1 Bot Host h), so the record holds the predicted free CPU the
 * move was made against. reason: why the bot moved (botHostSpreadReason). */
static void botHostRecSpread(uint8_t decision, int from, int to, int seat,
                             int bots, const char *reason) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    BotHostOverrunReport rep;
    if (!botHostRecOn() || to < 0 || to > MAX_BOT_HOSTS) return;
    botHostOvrEnsure();
    botHostOvrSetFallback(to);
    memset(&rep, 0, sizeof(rep));
    (void)botHostOverrunMayTake(&botHostOvr[to], cfg, bots,
                                botHostOvrFree(to), &rep);
    botHostRecDecision(from, decision, &rep, seat, to, reason, NULL);
}

/* The stay time of the placement in ticks (-bothost-overrun-stay-secs),
 * 0: none. */
static uint32_t botHostStayTicks(void) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    return cfg->staySecs > 0 ? (uint32_t)cfg->staySecs * 50u : 0u;
}

static void botHostTrailEnsure(void) {
    if (botHostTrailReady) return;
    botHostTrailReset(&botHostTrail);
    botHostTrailReady = true;
}

/* Marks each place whose bots run badly now (BotHostPlaceHost.bad): its
 * window overrun rate at or above the target rate, or its free CPU too
 * low for the bots it has (botHostOverrunFreeLow). A rate or free CPU not
 * known yet counts as good. why[i] gets the reason for the log. A place
 * that gave a bot for being bad within its wait is held (badHold): for a
 * bad rate the wait of that rate (botHostOverrunWaitSecs, also counted
 * from the last overrun move or raise while the wait scales), for low free
 * CPU the step time. short[i] gets the bots its free CPU is short by when
 * the free CPU batch may give them now (-bothost-free-batch, and no bot
 * given within the step time, so the free CPU numbers show the last one),
 * else 0. ratePct[i] gets its rate, below 0 when not known. Only while the
 * game runs, with the overrun check on or dynamic slots on (with the
 * check off, only the under-reserve move of a dynamic place). */
static void botHostPlaceMarkBad(BotHostPlaceHost *hosts, const char **why,
                                int *shortBy, double *ratePct) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    uint32_t step = (uint32_t)(cfg->stepSecs > 0 ? cfg->stepSecs : 1) * 50u;
    int i;
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        why[i] = NULL;
        shortBy[i] = 0;
        ratePct[i] = -1.0;
    }
    if (!(cfg->pct > 0.0) && !cfg->dynamic) return;
    botHostOvrEnsure();
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        double pct = 0.0, wait;
        bool rateBad, freshFree;
        int lack;
        uint32_t since, hold;
        if (i > 0 && !udpServer.botHosts[i - 1].connected) continue;
        if (hosts[i].bots <= 0) continue;
        rateBad = false;
        if (botHostOverrunRate(&botHostOvr[i], cfg, &pct)) {
            ratePct[i] = pct;
            rateBad = cfg->pct > 0.0 && pct >= cfg->pct;
        }
        botHostOvrSetFallback(i);
        lack = botHostOverrunFreeShort(&botHostOvr[i], cfg, hosts[i].bots,
                                       botHostOvrFree(i), NULL);
        if (rateBad) {
            why[i] = "overrun rate";
        } else if (lack > 0) {
            why[i] = "low free CPU";
        } else if ((cfg->pct > 0.0 ||
                    botHostOverrunDynamic(&botHostOvr[i], cfg)) &&
                   botHostOverrunUnderReserve(&botHostOvr[i], cfg,
                                              hosts[i].bots)) {
            /* A place under its reserve gives bots to a place with room,
             * one each step time; with no room they stay and keep running
             * (the spread finds no target). */
            why[i] = BOT_HOST_WHY_UNDER_RESERVE;
        }
        if (why[i] == NULL) continue;
        hosts[i].bad = true;
        since = udpServer.tickCount - botHostBadGaveTick[i];
        wait = rateBad ? botHostOverrunWaitSecs(cfg, pct)
                       : (double)(cfg->stepSecs > 0 ? cfg->stepSecs : 1);
        hold = (uint32_t)(wait * 50.0 + 0.5);
        hosts[i].badHold = botHostBadGave[i] && since < hold;
        if (rateBad && botHostOverrunScaled(cfg) &&
            (double)botHostOvr[i].sinceChange < wait) {
            /* An overrun move or a raise within the wait: the probes since
             * then are all the rate knows. */
            hosts[i].badHold = true;
        }
        /* The free CPU average covers the last window: after a bot left
         * (by this placement or by the overrun move) it needs the step
         * time to show that. */
        freshFree = (!botHostBadGave[i] || since >= step) &&
                    botHostOvr[i].sinceChange >= cfg->stepSecs;
        shortBy[i] = botHostOverrunBatchSize(cfg, lack, freshFree);
    }
}

/* The reason a spread decision records and the console shows. */
static const char *botHostSpreadReason(BotHostSpreadWhy why, int from,
                                       const char *const *badWhy) {
    switch (why) {
    case BOT_HOST_SPREAD_OVER_SLOTS:
        /* The place the bot leaves is over its slots, not the one it goes
         * to. */
        return from == 0 ? "the server is over its slots"
                         : "the Bot Host it leaves is over its slots";
    case BOT_HOST_SPREAD_LAG: return "lower lag";
    case BOT_HOST_SPREAD_BAD:
        return from >= 0 && from <= MAX_BOT_HOSTS && badWhy[from] != NULL
                   ? badWhy[from] : "overrun rate";
    default: return "the spread";
    }
}

/* The lowered limits and the free CPU check, as part of the placement: a
 * host at its lowered limit has no room, and a host whose free CPU does not
 * show room for one more bot takes none. The server stays the last
 * fall-back: this only changes where the spread puts bots. */
/* The table slots of place i with live limit lim: lim, plus the bots it
 * may take past its chosen limit (botHostDynExtra), never above its
 * ceiling. */
static int botHostDynTableSlots(int i, int lim) {
    int extra = botHostDynExtra[i];
    if (extra <= 0) return lim;
    lim += extra;
    if (lim > botHostDynOldCeil[i]) lim = botHostDynOldCeil[i];
    return lim;
}

/* Dynamic slots: each place with a live limit has at most that many slots
 * in the table the spread uses (with the extra of botHostDynExtra). The
 * lobby fills each place up to it. */
static void botHostDynApply(BotHostPlaceHost *hosts) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    int i, lim;
    botHostOvrEnsure();
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        if (i > 0 && !udpServer.botHosts[i - 1].connected) continue;
        if (!botHostOverrunDynamic(&botHostOvr[i], cfg)) continue;
        lim = botHostDynTableSlots(
            i, botHostOverrunLimit(&botHostOvr[i], hosts[i].slots));
        if (lim < hosts[i].slots) {
            hosts[i].slots = lim;
            if (i == 0) hosts[0].unlimited = false;
        } else if (lim > hosts[i].slots) {
            hosts[i].slots = lim;   /* an extra past the slots */
        }
    }
}

static void botHostOvrPlaceText(int i, char *out, size_t sz);

/* The bots past the chosen limits (botHostDynCapExtra), with a stderr
 * line when they change. */
static void botHostDynCapExtras(const BotHostPlaceHost *hosts, int gameBots) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    BotHostDynCapPlace places[1 + MAX_BOT_HOSTS];
    int i, given, need = gameBots;
    bool changed = false;
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        places[i].open = (i == 0 || udpServer.botHosts[i - 1].connected) &&
                         hosts[i].open;
        places[i].bots = hosts[i].bots;
        places[i].chosen = botHostDynChosen[i];
        places[i].ceiling = botHostDynOldCeil[i];
        places[i].fits = (i == 0 || udpServer.botHosts[i - 1].connected)
                             ? botHostOverrunFits(&botHostOvr[i], cfg,
                                                  hosts[i].bots)
                             : -1;
        need -= places[i].open ? places[i].chosen : places[i].bots;
    }
    given = botHostDynCapExtra(places, 1 + MAX_BOT_HOSTS, gameBots,
                               botHostDynExtra);
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        if (botHostDynExtra[i] != botHostDynExtraLogged[i]) changed = true;
    }
    if (!changed) return;
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        char place[96];
        if (botHostDynExtra[i] == botHostDynExtraLogged[i]) continue;
        botHostOvrPlaceText(i, place, sizeof(place));
        if (botHostDynExtra[i] > 0) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] dynamic slots: %s may run %d bot(s) "
                            "above its chosen limit of %d: %d bot(s) of the "
                            "game have no room under the places' limits "
                            "(owners left, or limits set lower) and it has "
                            "the most CPU room",
                            place, botHostDynExtra[i], botHostDynChosen[i], need);
        } else {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] dynamic slots: %s is back to its "
                            "chosen limit of %d", place,
                            botHostDynChosen[i]);
        }
        botHostDynExtraLogged[i] = botHostDynExtra[i];
    }
    if (given < need) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] dynamic slots: %d bot(s) have no room "
                        "even at the places' ceilings; the placement "
                        "puts them as before", need - given);
    }
}

/* Dynamic slots: each place's start, ceiling and reserve. The server
 * starts at its slots (cap) and goes up to -botcapacity-max; its table
 * slots become its live limit when that is above cap. A Bot Host that
 * sent CTRL_BOT_HOST_LIMITS starts at its start (a player's computer at
 * -bothost-client-start) and goes up to what it offers; one that sent
 * none keeps fixed slots. */
static void botHostDynSetup(BotHostPlaceHost *hosts, int gameBots) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    int h, cap = hosts[0].slots, ceil;
    /* -bothost-dynamic-above-limit 0: each live limit stops at the chosen
     * limit. */
    const bool capOn = cfg->dynamic && !botHostDynAboveLimit;
    botHostOvrEnsure();
    ceil = botHostDynServerMax;
    if (ceil < 0) {
        if (botHostDynMachineMax < 0) {
            BrainMachineInfo machine;
            memset(&machine, 0, sizeof(machine));
            brainCapacityGetMachine(&machine);
            botHostDynMachineMax = brainCapacityDefault(&machine);
            if (botHostDynMachineMax < 0) botHostDynMachineMax = 0;
        }
        ceil = botHostDynMachineMax;
    }
    if (ceil > MAX_TANKS) ceil = MAX_TANKS;
    if (botHostNoLocal) ceil = 0;   /* the server's limit stays 0 */
    if (ceil < cap) ceil = cap;
    botHostDynOldCeil[0] = ceil;
    botHostDynChosen[0] = capOn ? cap : ceil;
    botHostDynServerCeil = botHostDynChosen[0];
    botHostOverrunSetStart(&botHostOvr[0], cfg->dynamic ? cap : -1,
                           botHostDynServerCeil,
                           (double)botHostDynReserve(0), false);
    if (botHostOverrunDynamic(&botHostOvr[0], cfg) &&
        botHostOvr[0].limit > cap) {
        hosts[0].slots = botHostOvr[0].limit;
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        const BotHostConn *hc = &udpServer.botHosts[h];
        int start = -1, ceiling = hosts[h + 1].slots;
        botHostDynOldCeil[h + 1] = ceiling;
        botHostDynChosen[h + 1] = ceiling;
        if (!hc->connected) continue;
        if (cfg->dynamic && hc->limHave) {
            if (hc->limStart != BOT_HOST_LIMIT_NONE) {
                start = hc->limStart;
            } else if (hc->playerHost && botHostDynClientStart > 0) {
                start = botHostDynClientStart;
            } else {
                start = ceiling;
            }
            /* A Bot Host program offers its --slots-max; its chosen limit
             * is its --slots (its start), or the row's override. A
             * player's computer offers its Max bots, already chosen. */
            if (capOn && !hc->playerHost &&
                hc->limStart != BOT_HOST_LIMIT_NONE &&
                hc->slotOvr.override < 0 && hc->limStart < ceiling) {
                botHostDynChosen[h + 1] = hc->limStart;
            }
        }
        botHostOverrunSetStart(&botHostOvr[h + 1], start,
                               botHostDynChosen[h + 1],
                               (double)botHostDynReserve(h + 1), true);
    }
    if (capOn) {
        botHostDynCapExtras(hosts, gameBots);
    } else {
        memset(botHostDynExtra, 0, sizeof(botHostDynExtra));
        memset(botHostDynExtraLogged, 0, sizeof(botHostDynExtraLogged));
    }
}

static void botHostOvrApply(BotHostPlaceHost *hosts, bool log) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    int i;
    if (!(cfg->pct > 0.0)) {
        botHostDynApply(hosts);
        return;
    }
    botHostOvrEnsure();
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        BotHostOverrunReport rep;
        int lim;
        if (i > 0 && !udpServer.botHosts[i - 1].connected) continue;
        lim = botHostOverrunLimit(&botHostOvr[i], hosts[i].slots);
        if (botHostOverrunDynamic(&botHostOvr[i], cfg)) {
            lim = botHostDynTableSlots(i, lim);
        }
        if (lim < hosts[i].slots) {
            hosts[i].slots = lim;
            if (i == 0) hosts[0].unlimited = false;
        } else if (lim > hosts[i].slots) {
            hosts[i].slots = lim;   /* an extra past the slots */
        }
        if (!hosts[i].open) continue;
        if (hosts[i].bots >= hosts[i].slots &&
            (!hosts[i].unlimited || hosts[i].capped)) {
            continue;
        }
        botHostOvrSetFallback(i);
        if (botHostOverrunMayTake(&botHostOvr[i], cfg, hosts[i].bots,
                                  botHostOvrFree(i), &rep)) {
            if (log) botHostOvrRefuseWhy[i] = NULL;
            continue;
        }
        hosts[i].open = false;
        if (log && botHostOvrRefuseWhy[i] != rep.why) {
            char nums[200];
            botHostOvrRefuseWhy[i] = rep.why;
            botHostOvrNumbers(&rep, nums, sizeof(nums));
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] placement: %s\"%s\" takes no new bot "
                            "now (%s; %d bots; %s)",
                            botHostOvrKind(i), botHostOvrName(i), rep.why,
                            hosts[i].bots, nums);
            botHostRecDecision(i, BOTHOST_DECISION_PLACE_REFUSED, &rep, -1,
                               -1, rep.why, NULL);
        }
    }
}

/* The overruns and thinks of each host since its last CPU record. */
static uint32_t botHostOvrAccOver[1 + MAX_BOT_HOSTS];
static uint32_t botHostOvrAccThinks[1 + MAX_BOT_HOSTS];

/* "the server" or "Bot Host \"name\"" for the console. */
static void botHostOvrPlaceText(int i, char *out, size_t sz) {
    if (i == 0) {
        SDL_strlcpy(out, "the server", sz);
    } else {
        SDL_snprintf(out, sz, "Bot Host \"%s\"", udpServer.botHosts[i - 1].name);
    }
}

/* A rate for the console: "1.52%", or "none" for a host with no rate. */
static void botHostOvrRateText(bool known, double pct, char *out, size_t sz) {
    if (known) {
        SDL_snprintf(out, sz, "%.2f%%", pct);
    } else {
        SDL_strlcpy(out, "none", sz);
    }
}

/* One probe of every host, then the overrun move off each host whose rate
 * is above the target (botHostOvrPickMove). applied is the host table
 * after the lowered limits and the free CPU check (where a bot may go);
 * raw the table before them. Returns true when a bot moved. */
static bool botHostOvrProbeAll(ServerSim *sim, const BotHostPlaceHost *raw,
                               const BotHostPlaceHost *applied,
                               bool running) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    uint32_t over[1 + MAX_BOT_HOSTS], thinks[1 + MAX_BOT_HOSTS];
    int bots[1 + MAX_BOT_HOSTS];
    static BotHostOvrBot movable[1 + MAX_BOT_HOSTS][MAX_TANKS];
    int movableCount[1 + MAX_BOT_HOSTS];
    BotHostOverrunReport reps[1 + MAX_BOT_HOSTS];
    BotHostOverrunAction acts[1 + MAX_BOT_HOSTS];
    BotHostOvrHost oh[1 + MAX_BOT_HOSTS];
    bool recOn, moved = false;
    int i, s;

    botHostOvrEnsure();
    memset(over, 0, sizeof(over));
    memset(thinks, 0, sizeof(thinks));
    memset(bots, 0, sizeof(bots));
    memset(movableCount, 0, sizeof(movableCount));
    memset(acts, 0, sizeof(acts));

    /* The server's own free CPU, each sample. */
    {
        int secs = cfg->freeSampleSecs > 0 ? cfg->freeSampleSecs : 1;
        if (!botHostServerFreeHave ||
            udpServer.tickCount - botHostServerFreeTick >=
                (uint32_t)secs * 50u) {
            if (!botHostServerFreeHave) machineCpuFreeInit(&botHostServerFree);
            botHostServerFreeHave = true;
            botHostServerFreeValue = machineCpuFreeSample(&botHostServerFree);
            botHostServerFreeTick = udpServer.tickCount;
        }
    }

    /* Each bot's new thinks and overruns, counted to where its brain ran.
     * A bot that changed place (or whose counters went back, at a round
     * start) starts again from its counters now. The bots that may move
     * off their place now are listed per place. */
    for (s = 0; s < MAX_TANKS; s++) {
        BotInfo bi;
        int owner = -1;
        bool mayGo = false;
        memset(&bi, 0, sizeof(bi));
        if (botManagerIsBot(sim, (BYTE)s) &&
            botManagerGetBotInfo(sim, (BYTE)s, &bi)) {
            if (botManagerIsRemote(sim, (BYTE)s)) {
                int h = udpServer.botSeats[s].host;
                if (h >= 0 && h < MAX_BOT_HOSTS &&
                    udpServer.botHosts[h].connected) {
                    owner = h + 1;
                    mayGo = udpServer.botSeats[s].state == BOT_SEAT_REMOTE &&
                            botSeatMayMove(sim, s, running);
                }
            } else {
                owner = 0;
                mayGo = botSeatLocalOfferable(sim, s) &&
                        botSeatMayMove(sim, s, running);
            }
        }
        if (owner < 0) {
            botHostOvrSeat[s].owner = -1;
            continue;
        }
        bots[owner]++;
        if (botHostOvrSeat[s].owner == owner &&
            bi.thinkCount >= botHostOvrSeat[s].thinks &&
            bi.overrunCount >= botHostOvrSeat[s].overruns) {
            thinks[owner] += bi.thinkCount - botHostOvrSeat[s].thinks;
            over[owner] += bi.overrunCount - botHostOvrSeat[s].overruns;
        }
        botHostOvrSeat[s].owner = owner;
        botHostOvrSeat[s].thinks = bi.thinkCount;
        botHostOvrSeat[s].overruns = bi.overrunCount;
        if (mayGo) {
            BotHostOvrBot *b = &movable[owner][movableCount[owner]++];
            b->seat = s;
            b->moves = botHostOvrMovesCount(&botHostOvrMv, s);
            b->staySecs = botHostOvrMovesStay(&botHostOvrMv, s,
                                              udpServer.tickCount, 50);
            b->backTo = botHostTrailBackTo(&botHostTrail, s,
                                           udpServer.tickCount,
                                           botHostStayTicks());
            b->back = b->backTo >= 0;
        }
    }

    recOn = botHostRecOn();
    if (recOn && !botHostRecWasOn) {
        /* A new log: each host is named again first. */
        memset(botHostRecHostSent, 0, sizeof(botHostRecHostSent));
    }
    botHostRecWasOn = recOn;

    /* The probes. */
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        BotHostOverrunProbe in;
        BotHostOverrunReport *rep = &reps[i];
        BotHostOverrunAction act;
        char nums[200], before[32], after[32];

        memset(rep, 0, sizeof(*rep));
        if (i > 0 && !udpServer.botHosts[i - 1].connected) continue;
        /* -bothostsonly: the server thinks for no bot, so it has no rate,
         * no limit to raise and no bot to give. */
        if (i == 0 && botHostNoLocal) continue;
        if (recOn && !botHostRecHostSent[i]) botHostRecHost(i);

        memset(&in, 0, sizeof(in));
        in.overruns = over[i];
        in.thinks = thinks[i];
        in.bots = bots[i];
        in.slots = raw[i].slots;
        if (botHostOverrunDynamic(&botHostOvr[i], cfg)) {
            /* The live limit may go up to the ceiling: the chosen limit,
             * or with -bothost-dynamic-above-limit 1 the old ceiling. */
            in.slots = botHostDynChosen[i];
        }
        in.botCpu = i == 0 ? botHostServerCpuValue
                           : udpServer.botHosts[i - 1].cpu;
        in.freePct = botHostOvrFree(i);
        in.running = running;
        if (i == 0) {
            in.lagMs = 0.0;   /* the server's own process */
        } else {
            in.lagMs = udpServer.botHosts[i - 1].lagKnown
                           ? udpServer.botHosts[i - 1].lagMs : -1.0;
        }

        act = botHostOverrunProbe(&botHostOvr[i], cfg, &in, rep);
        acts[i] = act;

        if (recOn) {
            BotHostRecord r;
            memset(&r, 0, sizeof(r));
            r.kind = BOTHOST_RECORD_PROBE;
            r.host = (uint8_t)i;
            r.bots = botHostRecordByte(in.bots);
            r.slots = botHostRecordByte(in.slots);
            r.limit = botHostRecordByte(botHostOvr[i].limit);
            r.thinks = botHostRecordU16(in.thinks);
            r.overruns = botHostRecordU16(in.overruns);
            r.flags = (cfg->pct > 0.0 && in.thinks > 0 &&
                       rep->ratePct > cfg->pct)
                          ? (uint8_t)BOTHOST_RECORD_PROBE_BAD : (uint8_t)0;
            r.badProbes = (uint8_t)BOTHOST_RECORD_NONE;
            r.probes = botHostRecordByte(rep->probes);
            r.windowRate = rep->windowKnown
                               ? botHostRecordHundredthsU(rep->windowPct)
                               : (uint16_t)BOTHOST_RECORD_RATE_NONE;
            if (botHostOverrunDynamic(&botHostOvr[i], cfg)) {
                r.ceiling = botHostRecordByte(in.slots);
                r.start = botHostRecordByte(botHostOvr[i].start);
            } else {
                r.ceiling = (uint8_t)BOTHOST_RECORD_NONE;
                r.start = (uint8_t)BOTHOST_RECORD_NONE;
            }
            botHostRecPut(&r);
            botHostOvrAccOver[i] += in.overruns;
            botHostOvrAccThinks[i] += in.thinks;
            if (rep->sampled) {
                uint32_t shown, budget;
                uint8_t src = botHostCpuShown(i == 0 ? MAX_BOT_HOSTS : i - 1,
                                              &shown, &budget);
                memset(&r, 0, sizeof(r));
                r.kind = BOTHOST_RECORD_CPU;
                r.host = (uint8_t)i;
                r.shownMilli = shown;
                r.source = src;
                r.budgetMilli = budget;
                r.botCpu = in.botCpu;
                r.bots = botHostRecordByte(in.bots);
                r.overrunTenths =
                    botHostOvrAccThinks[i] > 0
                        ? botHostRecordU16((uint32_t)(
                              (double)botHostOvrAccOver[i] * 1000.0 /
                                  (double)botHostOvrAccThinks[i] + 0.5))
                        : (uint16_t)BOTHOST_RECORD_RATE_NONE;
                r.freePct = in.freePct;
                r.slots = botHostRecordByte(in.slots);
                botHostRecPut(&r);
                botHostOvrAccOver[i] = 0;
                botHostOvrAccThinks[i] = 0;
                memset(&r, 0, sizeof(r));
                r.kind = BOTHOST_RECORD_READING;
                r.host = (uint8_t)i;
                r.freePct = rep->sample.freePct;
                r.botCpu = rep->sample.botCpu;
                r.bots = rep->sample.bots;
                r.flags = (uint8_t)(
                    (rep->sample.ran ? BOTHOST_RECORD_READING_RAN : 0u) |
                    (rep->sample.bad ? BOTHOST_RECORD_READING_BAD : 0u));
                botHostRecPut(&r);
            }
        }

        if (act != BOT_HOST_OVR_RAISE && act != BOT_HOST_OVR_REFUSE) continue;
        botHostOvrNumbers(rep, nums, sizeof(nums));
        botHostOvrLimitText(rep->limitBefore, in.slots, before, sizeof(before));
        botHostOvrLimitText(rep->newLimit, in.slots, after, sizeof(after));
        if (act == BOT_HOST_OVR_RAISE &&
            botHostOverrunDynamic(&botHostOvr[i], cfg)) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] dynamic slots: %s\"%s\" limit goes "
                            "from %s to %s of %d (rate %.2f%% over %d s; "
                            "CPU reserve %.0f%%; %s)",
                            botHostOvrKind(i), botHostOvrName(i), before, after,
                            in.slots, rep->windowPct, rep->probes,
                            botHostOvr[i].reservePct, nums);
            botHostRecDecision(i, BOTHOST_DECISION_LIMIT_RAISE, rep, -1, -1,
                               rep->why, NULL);
        } else if (act == BOT_HOST_OVR_RAISE) {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] overruns: %s\"%s\" limit goes from %s "
                            "to %s (rate %.2f%% over %d s; %s)",
                            botHostOvrKind(i), botHostOvrName(i), before, after,
                            rep->windowPct, rep->probes, nums);
            botHostRecDecision(i, BOTHOST_DECISION_RAISE, rep, -1, -1,
                               rep->why, NULL);
        } else {
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] overruns: %s\"%s\" limit stays %s: %s "
                            "(%s)",
                            botHostOvrKind(i), botHostOvrName(i), before, rep->why,
                            nums);
            botHostRecDecision(i, BOTHOST_DECISION_RAISE_REFUSED, rep, -1,
                               -1, rep->why, NULL);
        }
    }

    /* What the move knows of each place: its window rate, its bots and
     * whether it may take one more bot now (the free CPU check and its
     * slots, from applied). */
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        const BotHostPlaceHost *a = &applied[i];
        memset(&oh[i], 0, sizeof(oh[i]));
        if (i > 0 && !udpServer.botHosts[i - 1].connected) continue;
        oh[i].rateKnown = botHostOverrunRate(&botHostOvr[i], cfg,
                                             &oh[i].ratePct);
        oh[i].bots = bots[i];
        oh[i].mayTake = a->open && a->slots > 0 &&
                        ((a->unlimited && !a->capped) ||
                         a->bots < a->slots);
        oh[i].lagMs = a->lagMs;
        oh[i].slots = a->slots;
    }

    /* The overrun move off each place over the target rate. */
    for (i = 0; i <= MAX_BOT_HOSTS; i++) {
        BotHostOverrunReport *rep = &reps[i];
        BotHostOvrMove mv;
        char from[64], to[64], srcRate[16], dstRate[16], nums[200];
        char before[32], after[32];
        int seat, dest, newLimit;

        if (acts[i] != BOT_HOST_OVR_OVER) continue;
        if (!botHostOvrPickMove(cfg, oh, 1 + MAX_BOT_HOSTS, i, movable[i],
                                movableCount[i], &botHostLag, &mv)) {
            /* Every host about as bad, or no bot may move: at most one
             * line each step time. */
            uint32_t gap = (uint32_t)(cfg->stepSecs > 0 ? cfg->stepSecs : 1) *
                           50u;
            if (botHostOvrNoBetterHave[i] &&
                udpServer.tickCount - botHostOvrNoBetterTick[i] < gap) {
                continue;
            }
            botHostOvrNoBetterHave[i] = true;
            botHostOvrNoBetterTick[i] = udpServer.tickCount;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] overruns: %s\"%s\" rate %.2f%% over "
                            "%d s is over %.2f%%, but %s; no bot moves",
                            botHostOvrKind(i), botHostOvrName(i), rep->windowPct,
                            rep->probes, cfg->pct, mv.why);
            botHostRecDecision(i, BOTHOST_DECISION_NO_BETTER, rep, -1, -1,
                               mv.why, &mv);
            continue;
        }
        botHostOvrNoBetterHave[i] = false;
        seat = mv.seat;
        dest = mv.to;
        botHostOvrPlaceText(i, from, sizeof(from));
        botHostOvrPlaceText(dest, to, sizeof(to));
        botHostOvrRateText(true, mv.srcPct, srcRate, sizeof(srcRate));
        botHostOvrRateText(mv.dstKnown, mv.dstPct, dstRate, sizeof(dstRate));

        if (botHostNoMoveOverrunDecision(&botHostNoMove, running) ==
            BOTHOST_DECISION_WOULD_MOVE) {
            /* -bothost-nomove: the bot stays; the decision is kept, and
             * the next one waits a step time. m does not change. */
            botHostOverrunHeld(&botHostOvr[i]);
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] overruns: bot %d \"%s\" would move "
                            "from %s to %s: source %s, target %s, m=%d, %s "
                            "(-bothost-nomove)",
                            seat, botSeatName(sim, seat), from, to, srcRate, dstRate,
                            mv.moves, botHostOvrRuleName(mv.rule));
            botHostRecDecision(i, BOTHOST_DECISION_WOULD_MOVE, rep, seat,
                               dest, "would move (moves off)", &mv);
            continue;
        }

        newLimit = botHostOverrunMoved(&botHostOvr[i], bots[i]);
        rep->limitBefore = rep->newLimit;
        rep->newLimit = newLimit;
        botHostOvrNumbers(rep, nums, sizeof(nums));
        botHostOvrLimitText(rep->limitBefore, raw[i].slots, before,
                            sizeof(before));
        botHostOvrLimitText(newLimit, raw[i].slots, after, sizeof(after));
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] overruns: bot %d \"%s\" moves from %s to "
                        "%s: source %s, target %s, m=%d, %s (severity %.1f, "
                        "wait %.0f s; stay %.0f s, needs %.0f s; limit of %s "
                        "goes from %s to %s for this game; %s)",
                        seat, botSeatName(sim, seat), from, to, srcRate, dstRate,
                        mv.moves, botHostOvrRuleName(mv.rule), rep->severity,
                        rep->waitSecs, mv.staySecs, mv.needStaySecs, from, before,
                        after, nums);
        botHostRecDecision(i, BOTHOST_DECISION_MOVE, rep, seat, dest,
                           "overruns", &mv);
        botHostRecDecision(i, BOTHOST_DECISION_CUT, rep, -1, -1, "overruns",
                           NULL);
        if (i == 0) {
            (void)botSeatOffer(sim, seat, dest - 1, "overruns on the server");
        } else {
            botSeatFallBack(sim, seat, "overruns on its Bot Host", true);
            udpServer.botSeats[seat].noReturn = false;
            if (dest > 0 && botSeatLocalOfferable(sim, seat)) {
                (void)botSeatOffer(sim, seat, dest - 1,
                                   "overruns on its Bot Host");
            }
        }
        botHostOvrMovesNote(&botHostOvrMv, seat, BOT_HOST_MOVE_VOLUNTARY,
                            udpServer.tickCount);
        botHostTrailNote(&botHostTrail, seat, i, udpServer.tickCount);
        /* The target took a bot: it takes no other in this pass (its free
         * CPU check waits for a reading with that bot). */
        oh[dest].bots++;
        oh[dest].mayTake = false;
        oh[i].bots--;
        moved = true;
    }
    return moved;
}

void transportUdpServerSetBotHostOverrun(const BotHostOverrunFlags *f) {
    BotHostOverrunCfg *cfg = &botHostOvrCfg;
    (void)botHostOvrConfig();
    if (f == NULL) return;
    if (f->pct >= 0.0) cfg->pct = f->pct > 100.0 ? 100.0 : f->pct;
    if (f->emergencyPct >= 0.0) {
        cfg->emergencyPct = f->emergencyPct > 100.0 ? 100.0 : f->emergencyPct;
    }
    if (f->gain >= 0.0) {
        cfg->gain = f->gain < 0.01 ? 0.01 : f->gain > 1.0 ? 1.0 : f->gain;
    }
    if (f->staySecs >= 0) {
        cfg->staySecs = f->staySecs > 3600 ? 3600 : f->staySecs;
    }
    if (f->stayFactor >= 0.0) {
        cfg->stayFactor = f->stayFactor < 1.0 ? 1.0
                        : f->stayFactor > 10.0 ? 10.0 : f->stayFactor;
    }
    if (f->windowSecs >= 0) {
        cfg->windowSecs = f->windowSecs < 1 ? 1
                        : f->windowSecs > BOT_HOST_OVR_MAX_PROBES
                              ? BOT_HOST_OVR_MAX_PROBES : f->windowSecs;
    }
    if (f->stepSecs >= 0) {
        cfg->stepSecs = f->stepSecs < 1 ? 1
                      : f->stepSecs > 3600 ? 3600 : f->stepSecs;
    }
    if (f->stepMinSecs >= 0) {
        cfg->stepMinSecs = f->stepMinSecs < 1 ? 1
                         : f->stepMinSecs > 3600 ? 3600 : f->stepMinSecs;
    }
    if (f->freeBatch >= 0) cfg->freeBatch = f->freeBatch != 0;
    if (f->freeSampleSecs >= 0) {
        cfg->freeSampleSecs = f->freeSampleSecs < 1 ? 1
                            : f->freeSampleSecs > 60 ? 60 : f->freeSampleSecs;
    }
    if (f->freeHistorySecs >= 0) cfg->freeHistorySecs = f->freeHistorySecs;
    if (cfg->freeHistorySecs < cfg->freeSampleSecs) {
        cfg->freeHistorySecs = cfg->freeSampleSecs;
    }
    if (cfg->freeHistorySecs >
        cfg->freeSampleSecs * BOT_HOST_FREE_MAX_READINGS) {
        cfg->freeHistorySecs = cfg->freeSampleSecs * BOT_HOST_FREE_MAX_READINGS;
    }
    if (!(cfg->pct > 0.0)) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] overruns: the check is off (dynamic "
                        "slots still probe each place)");
        return;
    }
    {
        char wait[96];
        if (botHostOverrunScaled(cfg)) {
            SDL_snprintf(wait, sizeof(wait),
                         "each %d s / (rate / %.2f%%), never below %d s",
                         cfg->stepSecs, cfg->pct, cfg->stepMinSecs);
        } else {
            SDL_snprintf(wait, sizeof(wait), "each %d s", cfg->stepSecs);
        }
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] overruns: a host over %.2f%% overruns in "
                        "%d s gives one bot to a better host, at most one "
                        "%s; the target at most %.2f x the source rate for "
                        "each move so far; stay %d s x %.2f per move; at "
                        "%.2f%% the emergency rule; free CPU each %d s, %d s "
                        "kept; low free CPU gives %s",
                        cfg->pct, cfg->windowSecs, wait, cfg->gain, cfg->staySecs,
                        cfg->stayFactor, cfg->emergencyPct, cfg->freeSampleSecs,
                        cfg->freeHistorySecs,
                        cfg->freeBatch ? "the bots it is short by in one step"
                               : "one bot a step");
    }
}

void transportUdpServerSetBotHostDynamic(const BotHostDynamicFlags *f) {
    BotHostOverrunCfg *cfg = &botHostOvrCfg;
    (void)botHostOvrConfig();
    if (f == NULL) return;
    if (f->dynamic >= 0) cfg->dynamic = f->dynamic != 0;
    if (f->serverMax >= 0) {
        botHostDynServerMax = f->serverMax > MAX_TANKS ? MAX_TANKS
                                                       : f->serverMax;
    }
    if (f->clientStart >= 0) {
        botHostDynClientStart = f->clientStart > MAX_TANKS ? MAX_TANKS
                                                           : f->clientStart;
    }
    if (f->raiseReservePct >= 0) {
        botHostDynRaiseReserve = f->raiseReservePct > 100 ? 100
                                                          : f->raiseReservePct;
    }
    if (f->clientReservePct >= 0) {
        botHostDynClientReserve = f->clientReservePct > 100
                                      ? 100 : f->clientReservePct;
    }
    if (f->raiseLagMaxMs >= 0) cfg->raiseLagMaxMs = f->raiseLagMaxMs;
    if (f->raiseStep >= 0) {
        cfg->raiseStep = f->raiseStep < 1 ? 1
                       : f->raiseStep > MAX_TANKS ? MAX_TANKS : f->raiseStep;
    }
    if (f->raiseAfterCutSecs >= 0) {
        cfg->raiseAfterCutSecs = f->raiseAfterCutSecs > 3600
                                     ? 3600 : f->raiseAfterCutSecs;
    }
    if (f->carryLimit >= 0) cfg->carryLimit = f->carryLimit != 0;
    if (f->reserveRecentSecs >= 0) {
        cfg->reserveRecentSecs = f->reserveRecentSecs > 3600
                                     ? 3600 : f->reserveRecentSecs;
    }
    if (f->aboveLimit >= 0) botHostDynAboveLimit = f->aboveLimit != 0;
    if (!cfg->dynamic) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] dynamic slots: off (fixed slots); the "
                        "server and each Bot Host program try to keep %d%% "
                        "CPU free, a player's computer %d%%",
                        botHostDynRaiseReserve, botHostDynClientReserve);
        return;
    }
    {
        char ceil[32], lag[32], start[32];
        if (botHostDynServerMax < 0) {
            SDL_strlcpy(ceil, "logical CPUs - 1", sizeof(ceil));
        } else {
            SDL_snprintf(ceil, sizeof(ceil), "%d", botHostDynServerMax);
        }
        if (cfg->raiseLagMaxMs > 0) {
            SDL_snprintf(lag, sizeof(lag), "%d ms", cfg->raiseLagMaxMs);
        } else {
            SDL_strlcpy(lag, "no limit", sizeof(lag));
        }
        if (botHostDynClientStart > 0) {
            SDL_snprintf(start, sizeof(start), "%d", botHostDynClientStart);
        } else {
            SDL_strlcpy(start, "its slots", sizeof(start));
        }
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] dynamic slots: the server's ceiling %s, a "
                        "player's computer starts at %s; a limit goes up by "
                        "at most %d each %d s while it keeps its CPU reserve "
                        "free (the server and Bot Host programs %d%%, a "
                        "player's computer %d%%), lag at most %s, %d s after "
                        "a step down; the limit %s into the next game",
                        ceil, start, cfg->raiseStep, cfg->stepSecs,
                        botHostDynRaiseReserve, botHostDynClientReserve, lag,
                        cfg->raiseAfterCutSecs,
                        cfg->carryLimit ? "carries" : "does not carry");
        WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[bothost] dynamic slots "
                                        "(-bothost-dynamic-above-limit %d): %s",
                        botHostDynAboveLimit ? 1 : 0,
                        botHostDynAboveLimit
                                    ? "a limit may go up to the old ceiling (the server's "
                                      "-botcapacity-max, a Bot Host program's --slots-max)"
                                    : "a limit stops at the chosen value (-botcapacity, "
                                      "Max bots, or the brain's answer); only bots with no "
                                      "room under any limit go past one, to the place with "
                                      "the most CPU room");
    }
}

void transportUdpServerSetOwnReserve(int pct) {
    botHostDynOwnReserve = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    /* A new value during a game: the server's next raise or step down
     * uses it, as for a player's computer. */
    botHostOvr[0].reservePct = (double)botHostDynOwnReserve;
}

void transportUdpServerSetBotHostSpreadEven(bool on) {
    botHostSpreadEven = on;
    if (on) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[bothost] placement: the even spread "
                                        "(-bothost-spread-even): bots also move between "
                                        "good hosts to even out their counts and lag");
    }
}

void transportUdpServerSetBotHostEnforceServerLimit(bool on) {
    botHostEnforceServerLimit = on;
    if (botHostNoLocal) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] placement: the server takes no bot "
                        "(-bothostsonly), whatever "
                        "-bothost-enforce-server-limit says");
        return;
    }
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] placement: the server's bot limit "
                    "(-bothost-enforce-server-limit %d): %s", on ? 1 : 0,
                    on ? "no bot is placed on the server past its own slots; with "
                    "no Bot Host to take one, every bot runs on the server and "
                    "the players are told the bots may play worse"
                    : "the server takes bots past its slots, as before");
}

void transportUdpServerSetBotHostCode(bool custom) {
    botHostCodeCustom = custom;
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] brain code (-bothost-code %s): %s",
                    custom ? "custom" : "official",
                    custom ? "Bot Hosts download this server's brain files; a "
                     "player's built-in host built to run only official "
                     "brains still takes none"
                    : "no brain file goes to a Bot Host; a bot runs on a "
                     "host only when the host's install holds its brain, "
                     "file for file");
}

void transportUdpServerSetBotHostNoMove(bool on) {
    botHostNoMoveInit(&botHostNoMove, on);
    if (on) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET, "Bot moves during the game are off "
                                        "(-bothost-nomove)");
    }
}

void transportUdpServerSetBotHostRecord(bool on) {
    botHostRecordData = on;
    if (on) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] the bot placement data goes into the "
                        "round log (.wbv)");
    }
}

/* Moves bot s from place from to place to by the placement (0 the server,
 * h + 1 Bot Host h), with its record and console line. toBots: the bots
 * of to before the move, for the record. False when the offer of a server
 * bot was not made. */
static bool botHostPlaceGive(ServerSim *sim, int from, int to, int s,
                             int toBots, const char *reason) {
    /* Not a bot the target host may run (bot_host_guard.h): no move. */
    if (to > 0 && !botSeatHostMayRun(sim, s, to - 1)) return false;
    if (from == 0) {
        if (to <= 0) return false;
        if (!botSeatOffer(sim, s, to - 1, reason)) return false;
        botHostTrailNote(&botHostTrail, s, 0, udpServer.tickCount);
        botHostRecSpread(BOTHOST_DECISION_PLACE, 0, to, s, toBots, reason);
        return true;
    }
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] bot %d \"%s\" moves from Bot Host \"%s\" to "
                    "%s%s%s (%s)",
                    s, botSeatName(sim, s), udpServer.botHosts[from - 1].name,
                    to == 0 ? "the server" : "Bot Host \"",
                    to == 0 ? "" : udpServer.botHosts[to - 1].name,
                    to == 0 ? "" : "\"", reason);
    botHostRecSpread(BOTHOST_DECISION_SPREAD_MOVE, from, to, s, toBots,
                     reason);
    botSeatFallBack(sim, s, reason, true);
    udpServer.botSeats[s].noReturn = false;
    botHostTrailNote(&botHostTrail, s, from, udpServer.tickCount);
    if (to > 0 && botSeatLocalOfferable(sim, s)) {
        (void)botSeatOffer(sim, s, to - 1, reason);
    }
    return true;
}

/* The reason each bot of a free CPU batch records. */
static const char BOT_HOST_BATCH_REASON[] = "low free CPU, batch";

/* The free CPU batch (-bothost-free-batch): bad place from, whose free CPU
 * is short by want bots, gives up to want bots in this one step, each to
 * the place botHostPlaceBadBatch picks (the server first, then the best
 * good host). Each place takes as many as its free slots and its free CPU
 * room (botHostOverrunFreeRoom) let it, then no more of this batch. It
 * stops when no good place is left or no bot may go. Its limit then
 * becomes its bots less the bots given, for this game, and its probes
 * start again. */
static void botHostPlaceGiveBatch(ServerSim *sim,
                                  const BotHostPlaceHost *hosts,
                                  const BotHostPlaceHost *raw, int from,
                                  int want, const int *cand, int candCount) {
    const BotHostOverrunCfg *cfg = botHostOvrConfig();
    BotHostPlaceHost tbl[1 + MAX_BOT_HOSTS];
    BotHostOverrunReport rep;
    int dests[MAX_TANKS], left[MAX_TANKS];
    int room[1 + MAX_BOT_HOSTS], took[1 + MAX_BOT_HOSTS];
    bool used[MAX_TANKS];
    int planned, given = 0, k, j, nLeft, botsBefore, lack, newLimit;
    char place[64], before[32], after[32], nums[200], each[400];
    size_t eachLen = 0;

    if (want > MAX_TANKS) want = MAX_TANKS;
    memcpy(tbl, hosts, sizeof(tbl));
    botsBefore = hosts[from].bots;
    botHostOvrSetFallback(from);
    memset(&rep, 0, sizeof(rep));
    lack = botHostOverrunFreeShort(&botHostOvr[from], cfg, botsBefore,
                                   botHostOvrFree(from), &rep);
    /* The bots each place's free CPU has room for now. */
    for (k = 0; k <= MAX_BOT_HOSTS; k++) {
        took[k] = 0;
        room[k] = 0;
        if (k == from || !hosts[k].open) continue;
        if (k > 0 && !udpServer.botHosts[k - 1].connected) continue;
        botHostOvrSetFallback(k);
        room[k] = botHostOverrunFreeRoom(&botHostOvr[k], cfg, hosts[k].bots,
                                         botHostOvrFree(k), want);
    }
    planned = botHostPlaceBadBatch(tbl, 1 + MAX_BOT_HOSTS, botHostSmallSlots,
                                   botHostSmallBias, &botHostLag, from, want,
                                   room, dests);
    memset(used, 0, sizeof(used));
    for (k = 0; k < planned; k++) {
        int s;
        nLeft = 0;
        for (j = 0; j < candCount; j++) {
            if (!used[j]) left[nLeft++] = cand[j];
        }
        s = botHostTrailPickSeat(&botHostTrail, left, nLeft, dests[k],
                                 udpServer.tickCount, botHostStayTicks(),
                                 false);
        if (s < 0) continue;
        for (j = 0; j < candCount; j++) {
            if (cand[j] == s) used[j] = true;
        }
        if (!botHostPlaceGive(sim, from, dests[k], s,
                              raw[dests[k]].bots + took[dests[k]],
                              BOT_HOST_BATCH_REASON)) {
            continue;
        }
        took[dests[k]]++;
        given++;
    }
    if (given <= 0) return;
    /* How many each place took, in the order of the batch. */
    each[0] = '\0';
    for (k = 0; k < planned; k++) {
        int d = dests[k];
        char name[64];
        if (took[d] <= 0) continue;
        for (j = 0; j < k; j++) {
            if (dests[j] == d) break;
        }
        if (j < k) continue;
        botHostOvrPlaceText(d, name, sizeof(name));
        SDL_snprintf(each + eachLen, sizeof(each) - eachLen, "%s%s took %d",
                     eachLen > 0 ? ", " : "", name, took[d]);
        eachLen = SDL_strlen(each);
    }
    botHostBadGave[from] = true;
    botHostBadGaveTick[from] = udpServer.tickCount;
    rep.limitBefore = botHostOvr[from].limit;
    newLimit = botHostOverrunMovedN(&botHostOvr[from], botsBefore, given);
    rep.newLimit = newLimit;
    botHostRecDecision(from, BOTHOST_DECISION_CUT, &rep, -1, -1,
                       BOT_HOST_BATCH_REASON, NULL);
    botHostOvrPlaceText(from, place, sizeof(place));
    botHostOvrLimitText(rep.limitBefore, raw[from].slots, before,
                        sizeof(before));
    botHostOvrLimitText(newLimit, raw[from].slots, after, sizeof(after));
    botHostOvrNumbers(&rep, nums, sizeof(nums));
    WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                    "[bothost] bad place: %s free CPU is short by %d bots "
                    "(%s): gave %d of %d bots in one step (%s); limit goes "
                    "from %s to %s for this game; wait %d s before it gives "
                    "another",
                    place, lack, nums, given, want, each, before, after,
                    cfg->stepSecs);
}

/* A newswire line for the players and the spectators, from a string id
 * and its string arguments (the player, the other, string1, string2). The
 * round log gets the same line as a server message. */
static void botHostTellAll(ServerSim *sim, langid id, int argCount,
                           const char *const args[]) {
    MessageArgs fmt;
    const char *text;
    char pstr[256];
    size_t len;
    serverSendServerMessage(sim, id, argCount, args);
    if (!logIsRecording()) return;
    memset(&fmt, 0, sizeof(fmt));
    if (argCount > 0) {
        SDL_strlcpy(fmt.playerName, args[0], sizeof(fmt.playerName));
    }
    if (argCount > 1) {
        SDL_strlcpy(fmt.otherName, args[1], sizeof(fmt.otherName));
    }
    if (argCount > 2) SDL_strlcpy(fmt.string1, args[2], sizeof(fmt.string1));
    if (argCount > 3) SDL_strlcpy(fmt.string2, args[3], sizeof(fmt.string2));
    text = langGetTextFmt(id, &fmt);
    if (text == NULL) return;
    len = strlen(text);
    if (len > 255) len = 255;
    pstr[0] = (char)(unsigned char)len;
    memcpy(pstr + 1, text, len);
    logAddEvent(log_MessageServer, 0, 0, 0, 0, 0, pstr);
}

/* -bothost-enforce-server-limit, each placement step. No bot is held for
 * lack of a slot: a bot that is held so gets its brain on the server again
 * at once. A server over its own slots while no good Bot Host can take a
 * bot, and no offer waits for an answer, keeps every bot running and tells
 * the players once (botHostOverWarnStep). While a host can take one, the
 * spread moves it there. raw: the slots as the places offer them; hosts:
 * the table the spread uses (the lowered limits, the bad places). */
static void botHostOverStep(ServerSim *sim, const BotHostPlaceHost *raw,
                            const BotHostPlaceHost *hosts, bool anyPending) {
    bool hostTakes;
    int h, child = -1, overBots, overSlots;

    hostTakes = anyPending ||
                botHostPlaceGoodHost(hosts, 1 + MAX_BOT_HOSTS,
                                     botHostSmallSlots, botHostSmallBias,
                                     &botHostLag) >= 1;
    /* With the server's own child linked, raw[0] keeps only the slots the
     * child does not take: count the server's full slots against the bots
     * of the server's process plus the child's. */
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected &&
            udpServer.botHosts[h].localChild) {
            child = h + 1;
            break;
        }
    }
    botHostOverCount(raw, 1 + MAX_BOT_HOSTS, botHostServerSlots(sim), child,
                     &overBots, &overSlots);
    if (botHostOverWarnStep(&botHostOverWarn, overBots, overSlots,
                            hostTakes)) {
        char bots[12], slots[12];
        const char *args[4];
        snprintf(bots, sizeof(bots), "%d", overBots);
        snprintf(slots, sizeof(slots), "%d", overSlots);
        args[0] = "";
        args[1] = "";
        args[2] = bots;
        args[3] = slots;
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] the server runs %d bots for its %d slots "
                        "and no Bot Host has a slot: every bot runs on the "
                        "server, and they may play worse (game tick %u)",
                        overBots, overSlots, (unsigned)serverSimGetTick(sim));
        botHostTellAll(sim, STR_BOTHOST_OVER_SLOTS, 4, args);
    }
}

/* Offers one seat that waits for a host (botManagerHoldRemote) to a Bot
 * Host with a free slot that may run it: the server's own child first,
 * then the others in order. True when one was offered. Such a seat has no
 * brain on the server, so it is not part of the spread, which weighs
 * where brains run best. hosts: the table the spread uses. A host other
 * than the child needs its row open (it holds the brain files, and its
 * free CPU check lets it take a bot) and a bot fewer than its live limit,
 * as for any other placement; the child takes its bots back up to the
 * slots it offers, without waiting for its limit to go up. */
static bool botHostPlaceHeld(ServerSim *sim, const BotHostPlaceHost *hosts) {
    int s, pass, h;
    for (s = 0; s < MAX_TANKS; s++) {
        if (!botManagerIsWaitingHost(sim, (BYTE)s)) continue;
        if (!botSeatLocalOfferable(sim, s)) continue;
        /* -bothostsonly: a seat whose connection could not be registered
         * waits a few seconds before it is offered again. */
        if (botSeatHeldRetryTick[s] != 0) {
            if ((int32_t)(udpServer.tickCount - botSeatHeldRetryTick[s]) < 0) {
                continue;
            }
            botSeatHeldRetryTick[s] = 0;
        }
        for (pass = 0; pass < 2; pass++) {
            for (h = 0; h < MAX_BOT_HOSTS; h++) {
                const BotHostConn *hc = &udpServer.botHosts[h];
                if (!hc->connected) continue;
                if ((pass == 0) != hc->localChild) continue;
                if (!botHostTakesBots(sim, h)) continue;
                if (hc->localChild) {
                    if (botHostUsedSlots(h) >= botHostEffSlots(h)) continue;
                } else if (!hosts[h + 1].open ||
                           hosts[h + 1].bots >= hosts[h + 1].slots) {
                    continue;
                }
                if (!botSeatHostMayRun(sim, s, h)) continue;
                if (botSeatOffer(sim, s, h, "it waits for a Bot Host")) {
                    return true;
                }
            }
        }
    }
    return false;
}

/* One placement move: index 0 of the host table is the server itself, index
 * h + 1 is Bot Host h. */
static void botHostPlaceStep(ServerSim *sim, ServerState st) {
    BotHostPlaceHost hosts[1 + MAX_BOT_HOSTS], raw[1 + MAX_BOT_HOSTS];
    /* The bots that may move off each place now, in seat order: the
     * server's own first, then each host's. */
    int localSeats[MAX_TANKS], localCount = 0;
    int hostSeats[MAX_BOT_HOSTS][MAX_TANKS], hostCount[MAX_BOT_HOSTS];
    const char *badWhy[1 + MAX_BOT_HOSTS];
    int badShort[1 + MAX_BOT_HOSTS];
    double badRate[1 + MAX_BOT_HOSTS];
    const int *cand;
    int candCount;
    int candTo[MAX_TANKS], candToCount = 0;
    BotHostSpreadWhy why = BOT_HOST_SPREAD_NONE;
    const char *reason;
    bool running = (st == serverStateRunning);
    bool mayMove;
    bool anyPending = false, anyHost = false;
    int s, h, from = -1, to = -1;

    botHostTrailEnsure();
    for (h = 0; h <= MAX_BOT_HOSTS; h++) {
        badWhy[h] = NULL;
        badShort[h] = 0;
        badRate[h] = -1.0;
    }

    if (running && botHostPlace.lastSt != serverStateRunning) {
        botHostPlace.runStartTick = udpServer.tickCount;
    }
    botHostPlace.lastSt = st;

    memset(hosts, 0, sizeof(hosts));
    /* The server's slots first: the child's slots are capped at them. */
    hosts[0].slots = botHostServerSlots(sim);
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        hostCount[h] = 0;
        if (!hc->connected) continue;
        /* Lowered by the row's override; 0 for a host on a computer
         * another counts. */
        hosts[h + 1].slots = (uint8_t)botHostEffSlots(h);
        hosts[h + 1].bots = botHostUsedSlots(h);
        hosts[h + 1].open = botHostTakesBots(sim, h);
        botHostUpdateLag(h);
        hosts[h + 1].lagMs = hc->lagKnown ? hc->lagMs : -1.0;
        if (hosts[h + 1].open) anyHost = true;
    }

    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        /* The server's own child takes the server's slots (at most all of
         * them): the server's process keeps only what the child does not
         * take. */
        if (udpServer.botHosts[h].connected &&
            udpServer.botHosts[h].localChild && hosts[h + 1].open) {
            int left = (int)hosts[0].slots - (int)hosts[h + 1].slots;
            hosts[0].slots = left > 0 ? left : 0;
        }
    }
    hosts[0].bots = serverBotHostServerBots(sim);
    /* While the server's own child is away no bot moves to the server's
     * process: a host over its slots keeps its bot until the child or
     * another host has room. */
    botHostDsChildBackStep();
    hosts[0].open = !botHostNoBrainHere();
    hosts[0].unlimited = true;
    /* -bothost-enforce-server-limit: no bot past its slots after all. Not
     * with the server's own child linked: then the server's process is not
     * capped at its slots. */
    hosts[0].capped = botHostEnforceServerLimit && !botHostDsChildLinked();
    hosts[0].lagMs = 0.0;  /* the server's own process */
    /* Dynamic slots: each place's start, ceiling and reserve. */
    botHostDynSetup(hosts, botHostGameBots(sim));
    for (s = 0; s < MAX_TANKS; s++) {
        BotHostSeat *seat = &udpServer.botSeats[s];
        botHostNoMoveSeat(&botHostNoMove, s, serverSimIsBot(sim, (BYTE)s),
                          seat->state == BOT_SEAT_BOUND ||
                              seat->state == BOT_SEAT_REMOTE,
                          udpServer.tickCount);
        botHostOvrMovesSeat(&botHostOvrMv, s, serverSimIsBot(sim, (BYTE)s),
                            udpServer.tickCount);
        if (!serverSimIsBot(sim, (BYTE)s)) {
            botHostTrailClear(&botHostTrail, s);
            botSeatFitForget(s);
            botSeatWaitWhy[s][0] = '\0';
            botSeatHeldRetryTick[s] = 0;
        }
        if (seat->state == BOT_SEAT_PENDING) anyPending = true;
        if (seat->state == BOT_SEAT_LOCAL) {
            /* The spread looks only at a bot that may still be placed
             * (-bothost-nomove). */
            if (botSeatLocalOfferable(sim, s) &&
                !botManagerIsWaitingHost(sim, (BYTE)s) &&
                botSeatMayMove(sim, s, running) &&
                botHostNoMoveMayPlace(&botHostNoMove, s, running,
                                      udpServer.tickCount,
                                      BOT_HOST_START_PLACE_TICKS)) {
                localSeats[localCount++] = s;
            }
        } else if ((seat->state == BOT_SEAT_REMOTE ||
                    seat->state == BOT_SEAT_BOUND) &&
                   seat->host >= 0 && seat->host < MAX_BOT_HOSTS &&
                   botSeatMayMove(sim, s, running)) {
            /* A bound seat may move as well: a seat becomes REMOTE only at
             * its first input, and no input is taken outside a running
             * game, so in the lobby every seat on a host is BOUND. Without
             * them a host whose slots were lowered in the lobby would keep
             * all its bots. botSeatFallBack takes a bound seat back. */
            hostSeats[seat->host][hostCount[seat->host]++] = s;
        }
    }
    /* A host that may run none of the bots (bot_host_guard.h: its install
     * lacks their brains, or it is a player's host and they see the whole
     * map or carry tokens off the list) takes none. The bots already on a
     * Bot Host count too (their slot holds the bot connection, not a
     * player): a host that joins while every bot runs on other hosts may
     * take them by the lag rule. With no open host (none connected) this
     * is skipped: it would build every bot's init argument and leave
     * anyHost false. The early return stays below botHostOverStep, so with
     * no Bot Host a held bot still gets its brain on the server again. */
    if (anyHost) {
        BotSeatFitInfo fitInfo[MAX_TANKS];
        bool fitHave[MAX_TANKS];
        for (s = 0; s < MAX_TANKS; s++) {
            fitHave[s] = serverSimIsBot(sim, (BYTE)s) &&
                         (!udpServer.clients[s].connected ||
                          udpServer.clients[s].botSlot);
            if (fitHave[s]) botSeatFitInfo(sim, s, &fitInfo[s]);
        }
        anyHost = false;
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            bool fits = false;
            if (!hosts[h + 1].open) continue;
            for (s = 0; s < MAX_TANKS && !fits; s++) {
                fits = fitHave[s] && botSeatFitsHost(&fitInfo[s], h);
            }
            hosts[h + 1].open = fits;
            if (fits) anyHost = true;
        }
    }
    mayMove = botHostNoMoveMayMove(&botHostNoMove, running);
    hosts[0].movable = (localCount > 0);
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        /* A host's bots stay put while any offer waits for its answer, and
         * all game long with -bothost-nomove. */
        hosts[h + 1].movable = (hostCount[h] > 0) && !anyPending && mayMove;
    }

    /* The overrun check: a probe each second, then the lowered limits and
     * the free CPU check on the table the spread uses. Only while the game
     * runs: in the lobby no bot thinks, so there is no reading to judge, and
     * the lobby fills each host up to its slots (the CPU test, the
     * override, the same-computer groups and Max bots already set
     * those). */
    memcpy(raw, hosts, sizeof(raw));
    /* A place whose slots just went down below its bots: its extra bots
     * move at once (the cut flag), see the wait below. */
    for (h = 0; h <= MAX_BOT_HOSTS; h++) {
        if (botHostPlace.lastSlots[h] >= 0 &&
            raw[h].slots < botHostPlace.lastSlots[h] &&
            raw[h].bots > raw[h].slots) {
            botHostPlace.cut[h] = true;
        }
        if (raw[h].bots <= raw[h].slots) botHostPlace.cut[h] = false;
        botHostPlace.lastSlots[h] = raw[h].slots;
    }
    if (running) {
        botHostOvrApply(hosts, true);
    } else {
        botHostDynApply(hosts);
    }
    if (running && (!botHostPlace.probed ||
                    udpServer.tickCount - botHostPlace.lastProbeTick >=
                        BOT_HOST_OVR_PROBE_TICKS)) {
        botHostPlace.probed = true;
        botHostPlace.lastProbeTick = udpServer.tickCount;
        /* The probes run with the overrun check on, and with dynamic slots
         * on: the dynamic raise, the under-reserve move and the lobby
         * row's fit need them even with -bothost-overrun-pct 0. */
        if ((botHostOvrConfig()->pct > 0.0 || botHostOvrConfig()->dynamic) &&
            botHostOvrProbeAll(sim, raw, hosts, running)) {
            botHostPlace.lastMoveTick = udpServer.tickCount;
            return;
        }
        memcpy(hosts, raw, sizeof(hosts));
        botHostOvrApply(hosts, false);
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            hosts[h + 1].movable = hosts[h + 1].movable && mayMove;
        }
    }
    if (!mayMove) {
        /* -bothost-nomove while the game runs: a host that offers fewer
         * slots than it has bots gives one back to the server (a
         * fall-back); no other bot leaves its place. */
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            if (hostCount[h] <= 0 || anyPending) continue;
            if (!botHostNoMoveGiveBack(&botHostNoMove, running,
                                       raw[h + 1].bots, raw[h + 1].slots)) {
                continue;
            }
            if (udpServer.tickCount - botHostPlace.lastMoveTick <
                BOT_HOST_MOVE_TICKS) {
                break;
            }
            s = hostSeats[h][0];
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[bothost] bot %d \"%s\" goes back to the server: "
                            "Bot Host \"%s\" offers %d slots for %d bots",
                            s, botSeatName(sim, s), udpServer.botHosts[h].name,
                            raw[h + 1].slots, raw[h + 1].bots);
            botSeatFallBack(sim, s, "its host offers fewer slots", true);
            botHostPlace.lastMoveTick = udpServer.tickCount;
            return;
        }
    }

    /* While the game runs, which places run their bots badly. In the lobby
     * no bot thinks, so every place counts as good there. */
    if (running) botHostPlaceMarkBad(hosts, badWhy, badShort, badRate);
    /* -bothostsonly: the server runs no bot, so it is never over its
     * slots. */
    if (botHostEnforceServerLimit && !botHostNoLocal) {
        botHostOverStep(sim, raw, hosts, anyPending);
    }
    /* Seats held after the server's child was lost go before any spread
     * move, paused or not, -bothost-nomove or not: they have no brain. */
    if (botHostPlaceHeld(sim, hosts)) {
        botHostPlace.lastMoveTick = udpServer.tickCount;
        return;
    }
    /* A paused game runs no tick, so no bot thinks and no host reports
     * new think times: the spread moves no bot on what was measured
     * before the pause. Below botHostOverStep, which must run each tick. */
    if (running && serverSimIsGamePaused(sim)) return;
    if (!anyHost) return;
    if (!botHostPlaceRebalanceKeep(hosts, 1 + MAX_BOT_HOSTS,
                                   botHostSmallSlots, botHostSmallBias,
                                   &botHostLag, botHostSpreadEven, &from,
                                   &to, &why)) {
        return;
    }
    if (running) {
        bool early = udpServer.tickCount - botHostPlace.runStartTick <
                     BOT_HOST_START_PLACE_TICKS;
        bool spaced = udpServer.tickCount - botHostPlace.lastMoveTick >=
                      BOT_HOST_MOVE_TICKS;
        /* A place set lower than its bots gives them at once. */
        bool cut = why == BOT_HOST_SPREAD_OVER_SLOTS && botHostPlace.cut[from];
        if (!spaced && !(early && from == 0) && !cut) return;
    }
    /* Which bot: the first that did not leave the target place within the
     * stay time. A move off a place over its slots is forced: with no
     * other bot, that one goes. */
    if (from == 0) {
        cand = localSeats;
        candCount = localCount;
    } else {
        cand = hostSeats[from - 1];
        candCount = hostCount[from - 1];
    }
    if (why == BOT_HOST_SPREAD_BAD && badShort[from] > 0) {
        botHostPlaceGiveBatch(sim, hosts, raw, from, badShort[from], cand,
                              candCount);
        botHostPlace.lastMoveTick = udpServer.tickCount;
        return;
    }
    if (to > 0) {
        /* Only the bots that may run on the target host. */
        int k;
        candToCount = 0;
        for (k = 0; k < candCount; k++) {
            if (botSeatHostMayRun(sim, cand[k], to - 1)) {
                candTo[candToCount++] = cand[k];
            }
        }
        cand = candTo;
        candCount = candToCount;
    }
    s = botHostTrailPickSeat(&botHostTrail, cand, candCount, to,
                             udpServer.tickCount, botHostStayTicks(),
                             why == BOT_HOST_SPREAD_OVER_SLOTS);
    if (s < 0) return;
    reason = botHostSpreadReason(why, from, badWhy);
    if (!botHostPlaceGive(sim, from, to, s, raw[to].bots, reason)) return;
    botHostPlace.lastMoveTick = udpServer.tickCount;
    if (why != BOT_HOST_SPREAD_BAD) return;
    botHostBadGave[from] = true;
    botHostBadGaveTick[from] = udpServer.tickCount;
    if (badWhy[from] == BOT_HOST_WHY_UNDER_RESERVE &&
        !botHostOverrunDynamic(&botHostOvr[from], botHostOvrConfig())) {
        /* The next reserve move needs a full window with the bot gone. */
        botHostOverrunGave(&botHostOvr[from]);
    }
    if (badWhy[from] == BOT_HOST_WHY_UNDER_RESERVE &&
        botHostOverrunDynamic(&botHostOvr[from], botHostOvrConfig())) {
        /* Under its reserve counts as a step down of its limit, and the
         * next reserve move needs a full window with the bot gone. */
        BotHostOverrunReport rep;
        memset(&rep, 0, sizeof(rep));
        rep.lowestClean = rep.highestBad = -1;
        rep.limitBefore = botHostOvr[from].limit;
        rep.newLimit = botHostOverrunMovedN(&botHostOvr[from],
                                            raw[from].bots, 1);
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[bothost] dynamic slots: \"%s\" limit goes from %d "
                        "to %d: %s",
                        botHostOvrName(from), rep.limitBefore, rep.newLimit,
                        BOT_HOST_WHY_UNDER_RESERVE);
        botHostRecDecision(from, BOTHOST_DECISION_CUT, &rep, -1, -1,
                           BOT_HOST_WHY_UNDER_RESERVE, NULL);
        return;
    }
    {
        const BotHostOverrunCfg *cfg = botHostOvrConfig();
        char place[64];
        botHostOvrPlaceText(from, place, sizeof(place));
        if (cfg->pct > 0.0 && badRate[from] >= cfg->pct) {
            /* Its next rate is measured from the thinks since this bot
             * left, so a short wait judges on a short window. */
            if (botHostOverrunScaled(cfg)) {
                botHostOverrunGave(&botHostOvr[from]);
            }
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bad place: %s gave bot %d: rate "
                            "%.2f%% is severity %.1f (target %.2f%%); wait "
                            "%.0f s before it gives another",
                            place, s, badRate[from], badRate[from] / cfg->pct,
                            cfg->pct, botHostOverrunWaitSecs(cfg, badRate[from]));
        } else {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[bothost] bad place: %s gave bot %d: %s; wait "
                            "%d s before it gives another",
                            place, s, reason, cfg->stepSecs);
        }
    }
}

/* The slot floor of every place, each tick: the table the placement
 * counts room in (each connected host's slots after its override and
 * same-computer group, open when it takes bots now; the server with its
 * own slots), cut to each place's live limit as the placement does
 * (botHostLiveTableSlots: a host offers its ceiling, but room past its
 * live limit is no room), then botHostPlaceSlotFloor for each. The server's floor goes
 * to the sim, which sends it with CTRL_SERVER_BOT_SLOTS; each Bot Host's
 * goes with its CTRL_BOT_HOST_ROW_SLOTS. With no Bot Host (single player
 * too) the server's floor is all its bots. */
static void botHostUpdateFloors(ServerSim *sim) {
    BotHostPlaceHost hosts[1 + MAX_BOT_HOSTS];
    int h;
    memset(hosts, 0, sizeof(hosts));
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (!udpServer.botHosts[h].connected) continue;
        hosts[h + 1].slots = botHostEffSlots(h);
        hosts[h + 1].bots = botHostUsedSlots(h);
        hosts[h + 1].open = botHostTakesBots(sim, h);
    }
    hosts[0].slots = botHostServerSlots(sim);
    hosts[0].bots = serverBotHostServerBots(sim);
    hosts[0].open = true;
    botHostOvrEnsure();
    for (h = 0; h <= MAX_BOT_HOSTS; h++) {
        if (h > 0 && !udpServer.botHosts[h - 1].connected) continue;
        hosts[h].slots = botHostLiveTableSlots(
            &botHostOvr[h], botHostOvrConfig(), hosts[h].slots,
            botHostDynExtra[h], botHostDynOldCeil[h]);
    }
    for (h = 0; h <= MAX_BOT_HOSTS; h++) {
        int bots = hosts[h].bots;
        if (bots > MAX_TANKS) bots = MAX_TANKS;
        botHostFloor[h] = botHostPlaceSlotFloor(hosts, 1 + MAX_BOT_HOSTS, h);
        botHostFloorBots[h] = bots;
    }
    /* The server and its own child are one place for the server's floor:
     * the server's own slots cover the bots of both, and the child's
     * room is not room elsewhere. The child's own row keeps its floor
     * from the table above. A bot that waits for a Bot Host while the
     * child is away (botManagerIsWaitingHost) has no brain anywhere and
     * is in no row: it counts as the server's too, linked child or not. */
    {
        BotHostPlaceHost one[1 + MAX_BOT_HOSTS];
        int bots, s, waiting = 0;
        memcpy(one, hosts, sizeof(one));
        for (s = 0; s < MAX_TANKS; s++) {
            if (udpServer.botSeats[s].state == BOT_SEAT_LOCAL &&
                botManagerIsWaitingHost(sim, (BYTE)s)) {
                waiting++;
            }
        }
        one[0].bots += waiting;
        for (h = 0; h < MAX_BOT_HOSTS; h++) {
            if (udpServer.botHosts[h].connected &&
                udpServer.botHosts[h].localChild) {
                one[0].bots += one[h + 1].bots;
                one[h + 1].bots = 0;
                one[h + 1].open = false;
                break;
            }
        }
        bots = one[0].bots > MAX_TANKS ? MAX_TANKS : one[0].bots;
        botHostFloor[0] = botHostPlaceSlotFloor(one, 1 + MAX_BOT_HOSTS, 0);
        botHostFloorBots[0] = bots;
    }
    /* -bothostsonly: the server runs no bot and its slots are locked at 0.
     * A waiting bot has no brain anywhere and is no bot of the server's, so
     * the server's floor is 0. */
    if (botHostNoLocal) {
        botHostFloor[0] = 0;
        botHostFloorBots[0] = 0;
    }
    serverSimSetServerBotSlotsFloor(sim, botHostFloor[0], botHostFloorBots[0]);
}

void serverBotHostPlaceStepForTest(ServerSim *sim, int st) {
    botHostPlaceStep(sim, (ServerState)st);
}

void serverBotHostUpdateFloorsForTest(ServerSim *sim) {
    botHostUpdateFloors(sim);
}

void serverBotHostServiceTicketsForTest(ServerSim *sim) {
    botHostServiceTickets(sim);
}

uint32_t serverBotHostSaltRoundsForTest(void) {
    return botHostSaltSeq;
}

void serverBotHostMachineRoundForTest(const char *why) {
    botHostMachineRound(why);
}

void serverBotHostMachineTickForTest(void) {
    botHostMachineRoundDue();
    botHostMachineUpdate();
}

bool serverBotHostMachineKnownGetForTest(int h) {
    if (h < 0 || h >= MAX_BOT_HOSTS) return false;
    return botHostMachineKnown[h];
}

void serverBotHostHooksForTest(ServerSim *sim) {
    botHostSetHooks(sim);
}

void serverBotHostMachineKnownForTest(int h) {
    if (h < 0 || h >= MAX_BOT_HOSTS) return;
    botHostMachineKnown[h] = true;
}

bool serverBotHostSeatMayRunForTest(ServerSim *sim, int s, int h) {
    if (s < 0 || s >= MAX_TANKS) return false;
    return botSeatHostMayRun(sim, s, h);
}

void serverBotHostControlForTest(ServerSim *sim, int h,
                                 const ControlEvent *evt) {
    uint8_t msg[512];
    size_t len = 0;
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(evt->type);
    if (h < 0 || h >= MAX_BOT_HOSTS || enc == NULL ||
        enc(evt, NULL, msg + 3, sizeof(msg) - 3, &len) != ENCODE_OK) {
        return;
    }
    botHostSim = sim;
    msg[0] = (uint8_t)evt->type;
    packU16(msg + 1, (uint16_t)len);
    botHostOnControl(h, msg, (uint16_t)(len + 3));
}

unsigned serverBotHostFitBuilds(void) {
    return botSeatFitBuilds;
}

BotHostSyncWait serverBotHostSyncStep(int h, bool needed, bool skipsGame) {
    BotHostConn *hc;
    BotHostSyncWait wait = BOT_HOST_SYNC_WAIT_ON;
    if (h < 0 || h >= MAX_BOT_HOSTS) return BOT_HOST_SYNC_WAIT_ON;
    hc = &udpServer.botHosts[h];
    if (!hc->connected) return BOT_HOST_SYNC_WAIT_ON;
    /* The host acks the bulk bytes it gets: progress while a large packed
     * file keeps its reported bytes flat. An ack proves the bytes reached
     * the host; a piece that only went out does not (a wide send ring
     * holds more than a whole large file unacked). */
    botHostSyncWatchAcked(&hc->syncWatch,
                          hc->channelMux.ch[CHANNEL_BULK].ackedSeq,
                          udpServer.tickCount);
    if (!needed) {
        /* No bot in the game, or the host offers 0 slots: nothing waits
         * for its files, and its clocks pause until they are needed. The
         * time before the pause still counts. The files still go to it. */
        botHostSyncWatchHold(&hc->syncWatch, udpServer.tickCount);
        return BOT_HOST_SYNC_WAIT_ON;
    }
    botHostSyncWatchResume(&hc->syncWatch, udpServer.tickCount);
    if (!botHostSynced(h) && !hc->syncLate && !hc->sameServerSent &&
        !skipsGame) {
        wait = botHostSyncWatchCheck(&hc->syncWatch, udpServer.tickCount);
    }
    if (wait == BOT_HOST_SYNC_WAIT_ON) return wait;
    hc->syncLate = true;
    hc->skipGame = true;
    if (wait == BOT_HOST_SYNC_WAIT_STALLED) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\" made no progress "
                        "on the brain files for %d s (%u of %u "
                        "bytes); the lobby does not wait for it and "
                        "it takes no bots this game",
                        hc->name, BOT_HOST_SYNC_STALL_TICKS / 50,
                        (unsigned)hc->syncDone, (unsigned)hc->syncTotal);
    } else {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[bothost] Bot Host \"%s\" is still getting "
                        "the brain files after %d s; the lobby does "
                        "not wait for it and it takes no bots this "
                        "game",
                        hc->name, BOT_HOST_SYNC_LIMIT_TICKS / 50);
    }
    return wait;
}

bool serverBotHostLateBack(int h, bool inLobby) {
    BotHostConn *hc;
    if (h < 0 || h >= MAX_BOT_HOSTS) return false;
    hc = &udpServer.botHosts[h];
    /* Only in the lobby, before the game starts: once it runs, a late host
     * stays out of it. Only with every file of the current generation. */
    if (!inLobby || !hc->connected) return false;
    if (!hc->syncLate && !hc->skipGame) return false;
    if (!botHostSynced(h)) return false;
    hc->syncLate = false;
    hc->skipGame = false;
    hc->skipUntilStarts = 0;
    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                    "[bothost] host \"%s\" synced late, bots back "
                    "(generation %u)",
                    hc->name, (unsigned)hc->syncGen);
    return true;
}

void transportUdpServerSetNoLocalBots(bool on) {
    botHostNoLocal = on;
}

bool transportUdpServerNoLocalBots(void) {
    return botHostNoLocal;
}

/* The fit info (botSeatFitInfo) of the bot a lobby Add Bot would make now
 * on team (0: the join rule's team): the lobby's brain, the lobby's AI
 * setting, no init table, and the mode and difficulty the add gives it
 * (serverSimApplyNewBotDefaults). False when the lobby's brain is not in
 * the brain files, so no host may run the bot. */
static bool botHostNewBotFitInfo(ServerSim *sim, int team,
                                 BotSeatFitInfo *out) {
    char brain[BOT_HOST_BRAIN_NAME_LEN];
    char initArg[BOT_HOST_INIT_ARG_LEN];
    const char *path = serverSimGetBotBrainPath(sim);
    uint8_t mode = 0, level = BOT_DIFFICULTY_HARD;
    if (path == NULL || path[0] == '\0') return false;
    serverBotHostBrainName(path, brain, sizeof(brain));
    out->brain = botHostManifestIndex(brain);
    if (out->brain < 0) return false;
    out->culled = serverSimGetBotAiType(sim) == aiYes;
    (void)serverSimResolveNewBotConfig(sim, team, path, true, &mode, &level);
    initArg[0] = '\0';
    botInitArgAppendForBrainPath(initArg, sizeof(initArg), path, mode, level,
                                 -1);
    out->tokensAllowed = botHostInitArgAllowed(initArg);
    return true;
}

/* -bothostsonly: whether Bot Host h may take a lobby bot for the Add Bot
 * room count: connected, not the server's own child, not sitting out this
 * game for late brain files, and holding the brain files or still getting
 * them. A host without the files counts: they go to every host, with or
 * without a bot in the game, and with no bot in the game nothing makes a
 * host late, so asking for the files first would refuse the first Add Bot
 * of every lobby. The bot waits until the files are in, as any waiting
 * bot does. */
static bool botHostNoLocalTakes(ServerSim *sim, int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    return hc->connected && !hc->localChild && !botHostSkipsGame(sim, h);
}

/* -bothostsonly: whether Bot Host h may run a bot with fit info, as
 * botSeatFitsHost answers it. Before the host holds the brain files the
 * server does not know which brains its install holds: that part of the
 * answer is taken as yes, and the rest (a player's computer and a full map
 * view, the init tokens) is asked as usual. */
static bool botHostNoLocalFits(const BotSeatFitInfo *info, int h) {
    const BotHostConn *hc = &udpServer.botHosts[h];
    BotHostSeatFit fit;
    if (botHostSynced(h)) return botSeatFitsHost(info, h);
    memset(&fit, 0, sizeof(fit));
    fit.playerHost = hc->playerHost;
    fit.officialOnly = botHostOfficialOnly(h);
    fit.culled = info->culled;
    fit.brainInPlace = true;
    fit.tokensAllowed = info->tokensAllowed;
    fit.fullMapOk = (hc->caps & BRAIN_PACK_CAP_FULL_MAP) != 0;
    return botHostSeatMayRunOn(&fit);
}

int transportUdpServerNoLocalBotsRoom(ServerSim *sim, int team) {
    const BotHostOverrunCfg *cfg;
    BotSeatFitInfo newInfo, seatInfo[MAX_TANKS];
    bool seatHave[MAX_TANKS];
    BotHostDynCapPlace places[1 + MAX_BOT_HOSTS];
    int extra[1 + MAX_BOT_HOSTS];
    int slots[MAX_BOT_HOSTS], bots[MAX_BOT_HOSTS], h, s, waiting = 0;
    bool open[MAX_BOT_HOSTS], fitsNew[MAX_BOT_HOSTS];
    if (sim == NULL) return 0;
    /* A bot whose brain is not in the brain files is never offered to a
     * host (botSeatLocalOfferable). */
    if (!botHostNewBotFitInfo(sim, team, &newInfo)) return 0;
    cfg = botHostOvrConfig();
    botHostOvrEnsure();
    for (s = 0; s < MAX_TANKS; s++) {
        seatHave[s] = serverSimIsBot(sim, (BYTE)s) &&
                      (!udpServer.clients[s].connected ||
                       udpServer.clients[s].botSlot);
        if (seatHave[s]) botSeatFitInfo(sim, s, &seatInfo[s]);
        if (udpServer.botSeats[s].state == BOT_SEAT_LOCAL &&
            botManagerIsWaitingHost(sim, (BYTE)s)) {
            waiting++;
        }
    }
    /* The placement's table, as the next placement step builds it with the
     * new bot in the game: each host's slots (0 while its computer is not
     * known, and for a player's host on the server's computer), and its
     * row open when it may run one of the game's bots or the new one. */
    memset(places, 0, sizeof(places));
    places[0].open = false;   /* the server runs no bot */
    places[0].bots = serverBotHostServerBots(sim);
    places[0].fits = -1;
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        bool any = false;
        open[h] = false;
        fitsNew[h] = false;
        slots[h] = 0;
        bots[h] = 0;
        places[h + 1].fits = -1;
        if (!udpServer.botHosts[h].connected) continue;
        slots[h] = botHostEffSlots(h);
        bots[h] = botHostUsedSlots(h);
        if (botHostNoLocalTakes(sim, h)) {
            fitsNew[h] = botHostNoLocalFits(&newInfo, h);
            any = fitsNew[h];
            for (s = 0; s < MAX_TANKS && !any; s++) {
                any = seatHave[s] && botHostNoLocalFits(&seatInfo[s], h);
            }
            open[h] = any;
        }
        places[h + 1].open = open[h];
        places[h + 1].bots = bots[h];
        places[h + 1].chosen = botHostDynChosen[h + 1];
        places[h + 1].ceiling = botHostDynOldCeil[h + 1];
        places[h + 1].fits = botHostOverrunFits(&botHostOvr[h + 1], cfg,
                                                bots[h]);
    }
    /* Dynamic slots: the lobby fills each host up to its live limit, plus
     * the bots it may take past its chosen limit (botHostDynCapExtras)
     * when the game's bots, the new one with them, have no room under the
     * chosen limits. */
    memset(extra, 0, sizeof(extra));
    if (cfg->dynamic && !botHostDynAboveLimit) {
        (void)botHostDynCapExtra(places, 1 + MAX_BOT_HOSTS,
                                 botHostGameBots(sim) + 1, extra);
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (!open[h]) continue;
        if (botHostOverrunDynamic(&botHostOvr[h + 1], cfg)) {
            int lim = botHostOverrunLimit(&botHostOvr[h + 1], slots[h]);
            if (extra[h + 1] > 0) {
                lim += extra[h + 1];
                if (lim > botHostDynOldCeil[h + 1]) {
                    lim = botHostDynOldCeil[h + 1];
                }
            }
            slots[h] = lim;
        }
        /* Only a host that may run the new bot gives it room. */
        if (!fitsNew[h]) open[h] = false;
    }
    return botHostNoLocalRoom(slots, bots, open, MAX_BOT_HOSTS, waiting);
}

void serverServiceBotHosts(ServerSim *sim) {
    int h, s;
    ServerState st;

    if (sim == NULL) return;
    st = serverSimGetState(sim);
    if (udpServer.botHostEnabled && !botHostRuleShown) {
        botHostRuleShown = true;
        botHostPrintRule();
    }
    serverBotPoolService(sim);

    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        if (udpServer.tickCount - hc->lastReceivedTick > BOT_HOST_TIMEOUT_TICKS) {
            botHostDrop(sim, h, "timed out");
        } else if (!botHostOwnerHere(h)) {
            uint8_t kbuf[PACKET_HEADER_SIZE];
            packHeader(kbuf, PACKET_KICKED, 0);
            srvSendTo(kbuf, sizeof(kbuf), &hc->addr);
            botHostDrop(sim, h, "its player left");
        }
    }
    botHostDsChildBackStep();
    /* A waiting seat that was offered to another host while the server's
     * child is lost for the game, and that the host refused or did not
     * connect, leaves the game too; so does one that waited too long. */
    botHostRemoveWaitingSeats(sim);
    botHostServiceTickets(sim);
    botHostMachineRoundDue();
    botHostMachineUpdate();
    botHostTellSameServer();
    botHostUpdateGameBotLimit(sim);

    /* A new round or the lobby: a seat that came back from a host may be
     * offered again, and a bound seat's host makes the round's brain. A map
     * rotation goes from one round to the next inside one tick, so the
     * state can read Running on both sides of it; the game start count
     * shows that round start too. */
    if ((int)st != udpServer.botHostLastState ||
        botManagerGameStarts(sim) != udpServer.botHostLastGameStarts) {
        udpServer.botHostLastGameStarts = botManagerGameStarts(sim);
        if ((st == serverStateLobby &&
             udpServer.botHostLastState != (int)serverStateLobby &&
             udpServer.botHostLastState != -1) ||
            (st == serverStateRunning &&
             udpServer.botHostLastState == (int)serverStateRunning)) {
            /* Back to the lobby, or a map rotation into the next round:
             * a game ended, and hosts may have slots free again. */
            udpServer.botHostQueryWhy = "a game ended";
        }
        if (st == serverStateLobby &&
            udpServer.botHostLastState != (int)serverStateLobby) {
            /* Back in the lobby: the game a late host sat out is over, and
             * a slot override from the last lobby goes (one from
             * -bothost-slots stays). */
            for (h = 0; h < MAX_BOT_HOSTS; h++) {
                udpServer.botHosts[h].skipGame = false;
                if (udpServer.botHostLastState != -1) {
                    botHostSlotOverrideNewLobby(&udpServer.botHosts[h].slotOvr);
                }
            }
            /* The hosts send their recordings of it now, at full speed.
             * (Game over asked already; this asks a host that joined in
             * the game, or one whose upload failed.) */
            if (udpServer.botHostLastState != -1) serverBotRecOnLobby();
            /* The players are sent their tickets again. */
            for (s = 0; s < MAX_TANKS; s++) {
                udpServer.playerTicketStarts[s] = 0xFFFFFFFEu;
            }
        }
        if (st == serverStateRunning &&
            (udpServer.botHostLastState == (int)serverStateLobby ||
             udpServer.botHostLastState == (int)serverStateCountdown)) {
            /* A game starts: a host still sending stops (HOLD) and goes
             * on after the game. A map rotation (Running on both sides)
             * needs no HOLD: no UPLOAD goes out while a game runs. */
            serverBotRecOnGameStart();
        }
        if (udpServer.botHostEnabled &&
            (st == serverStateLobby || st == serverStateRunning)) {
            /* A new round or the lobby: the brain files may have changed. */
            botHostRefreshManifest(sim, st == serverStateLobby ? "lobby"
                                                               : "round start");
        }
        if ((st == serverStateLobby || st == serverStateRunning) &&
            udpServer.botHostEnabled) {
            /* A new salt for each lobby and each game. */
            botHostMachineRound(st == serverStateLobby ? "lobby" : "game");
        }
        if (st == serverStateLobby || st == serverStateRunning) {
            for (s = 0; s < MAX_TANKS; s++) {
                udpServer.botSeats[s].noReturn = false;
            }
            /* The overrun limits are for one game only. */
            botHostOvrNewGame();
            /* Each bot's voluntary moves start at 0 again when the game
             * ends: back in the lobby, or a map rotation straight into the
             * next game (Running on both sides). */
            if (st == serverStateLobby ||
                udpServer.botHostLastState == (int)serverStateRunning) {
                botHostOvrMovesReset(&botHostOvrMv);
                botHostTrailReset(&botHostTrail);
                botHostTrailReady = true;
                memset(botHostBadGave, 0, sizeof(botHostBadGave));
            }
        }
        if (st == serverStateRunning) {
            for (s = 0; s < MAX_TANKS; s++) {
                BotHostSeat *seat = &udpServer.botSeats[s];
                if (seat->state == BOT_SEAT_BOUND) {
                    seat->reloadOwed = true;
                    seat->mineSeedDone = false;
                    seat->mineSeedColumn = 0;
                }
            }
        }
        udpServer.botHostLastState = (int)st;
    }

    for (s = 0; s < MAX_TANKS; s++) {
        BotHostSeat *seat = &udpServer.botSeats[s];
        if (seat->state == BOT_SEAT_LOCAL) continue;

        if (!serverSimIsBot(sim, (BYTE)s)) {
            /* The bot is gone; the bot manager's hook missed it. */
            botSlotRelease(sim, s);
            botSeatSendUnassign(s);
            botSeatReset(s, false);
            continue;
        }
        if (seat->host < 0 || !udpServer.botHosts[seat->host].connected) {
            botSeatFallBack(sim, s, "Bot Host gone", false);
            continue;
        }
        if (!botHostSynced(seat->host)) {
            /* The brain files changed and the host does not hold the new
             * ones yet: the seat runs in-process until it does, and then
             * goes back to a host. */
            botSeatFallBack(sim, s, "brain files changed", true);
            udpServer.botSeats[s].noReturn = false;
            continue;
        }
        if (seat->state == BOT_SEAT_PENDING) {
            /* The server's own child has no pending timeout: it loads its
             * brains one by one at low priority, and the link timeout
             * ("gone") covers a child that hangs. */
            if (!udpServer.botHosts[seat->host].localChild &&
                botHostPendingExpired(udpServer.tickCount, seat->sinceTick,
                                      SDL_GetTicks(), seat->sinceMs)) {
                if (botHostNoLocal) {
                    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                    "[bothost] bot %d: Bot Host \"%s\" did "
                                    "not connect it; it waits for a Bot "
                                    "Host",
                                    s, udpServer.botHosts[seat->host].name);
                    botSeatWaitNote(s, "Bot Host \"%s\" did not connect "
                                    "it%s",
                                    udpServer.botHosts[seat->host].name, "");
                } else {
                    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                    "[bothost] bot %d: Bot Host \"%s\" did "
                                    "not connect it; it stays in-process",
                                    s, udpServer.botHosts[seat->host].name);
                }
                botSeatSendUnassign(s);
                {
                    uint64_t conn = udpServer.botHosts[seat->host].connId;
                    botSeatReset(s, true);
                    seat->lostHostConn = conn;
                }
            }
            continue;
        }
        if (!udpServer.clients[s].connected || !udpServer.clients[s].botSlot) {
            botSeatFallBack(sim, s, "bot connection gone", true);
            continue;
        }
        if (seat->reloadOwed ||
            udpServer.tickCount - botSeatFitTick[s] >= BOT_SEAT_POLL_TICKS) {
            /* The bot's brain, AI level or tokens changed so that its host
             * may not run it (bot_host_guard.h): it comes back. */
            botSeatFitTick[s] = udpServer.tickCount;
            if (!botSeatHostMayRun(sim, s, seat->host)) {
                botSeatFallBack(sim, s, "its host may not run this bot now",
                                true);
                udpServer.botSeats[s].noReturn = false;
                continue;
            }
        }
        if (st != serverStateRunning) continue;
        if (!udpServer.mapDownload[s].downloadComplete) continue;

        if (seat->reloadOwed) {
            seat->reloadOwed = false;
            botSeatSendAssign(sim, s, true);
            seat->lastPollTick = udpServer.tickCount;
        } else if (seat->state == BOT_SEAT_REMOTE &&
                   udpServer.tickCount - seat->lastPollTick >= BOT_SEAT_POLL_TICKS) {
            char brain[BOT_HOST_BRAIN_NAME_LEN];
            char initArg[BOT_HOST_INIT_ARG_LEN];
            uint8_t ai, team;
            seat->lastPollTick = udpServer.tickCount;
            botSeatCurrent(sim, s, brain, sizeof(brain), &ai, &team,
                           initArg, sizeof(initArg));
            if (strcmp(brain, seat->brain) != 0 || ai != seat->ai) {
                /* An in-process bot swaps its brain at once
                 * (botManagerSetBrainIdx), so the host does too. */
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] bot %d: brain or AI level changed, "
                                "Bot Host \"%s\" makes a new brain",
                                s, udpServer.botHosts[seat->host].name);
                botSeatSendAssign(sim, s, true);
            } else if (strcmp(initArg, seat->initArg) != 0 ||
                       team != seat->team) {
                /* An in-process bot reads its init arg when its brain is
                 * next built, at the round start, so the host gets it now
                 * for that brain and the running one is left alone. */
                WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                "[bothost] bot %d: init arg or team changed, "
                                "Bot Host \"%s\" keeps it for the next "
                                "brain",
                                s, udpServer.botHosts[seat->host].name);
                botSeatSendAssign(sim, s, false);
            }
        }
        botSeatSeedMines(sim, s);
    }

    /* Placement: the proportional spread over the hosts and the server
     * itself, one move at a time (botHostPlaceStep). */
    if (udpServer.botHostEnabled &&
        (st == serverStateLobby || st == serverStateCountdown ||
         st == serverStateRunning)) {
        botHostPlaceStep(sim, st);
    }
    /* Brain sync: look at the files again now and then in the lobby, give
     * up waiting on a host past the time limit, and feed each host its
     * next transfer. */
    if (udpServer.botHostEnabled && st == serverStateLobby &&
        udpServer.tickCount % BOT_HOST_MANIFEST_POLL_TICKS == 0) {
        botHostRefreshManifest(sim, "brain files changed");
    }
    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        /* A late host that now holds every file may take bots after all. */
        (void)serverBotHostLateBack(h, st == serverStateLobby);
        if (serverBotHostSyncStep(h, botHostNeedsFiles(sim, h),
                                  botHostSkipsGame(sim, h)) !=
            BOT_HOST_SYNC_WAIT_ON) {
            hc->skipUntilStarts = botManagerGameStarts(sim) +
                ((st == serverStateLobby || st == serverStateCountdown) ? 1u : 0u);
        }
        botHostServiceFiles(sim, h);
    }
    /* Uploads and merges only between games: game over and the lobby.
     * A map rotation is never between games, so it uploads as it goes. */
    serverBotRecService(sim, serverBotRecUploadsNow(
                                 (int)st, serverSimIsMapRotateEnabled(sim)));
    botHostUpdateFloors(sim);
    botHostBroadcastRows();

    /* Finding hosts: ask the listed ones for free slots when the first
     * player comes into an empty lobby (and at the start and after each
     * game, set above), and let a connected host with no seats go once no
     * bots have been wanted for a while. */
    if (udpServer.botHostEnabled) {
        int humans = 0;
        bool wanted = botHostWanted(sim, &humans);
        /* A server with no lobby (-nolobby, -maprotate) gets the same
         * query when the first player joins its empty game. */
        if (humans > 0 && udpServer.botHostLastHumans == 0) {
            if (st == serverStateLobby) {
                udpServer.botHostQueryWhy = "a player joined the empty lobby";
            } else if (st == serverStateCountdown || st == serverStateRunning) {
                udpServer.botHostQueryWhy = "a player joined the empty game";
            }
        }
        udpServer.botHostLastHumans = humans;
        if (wanted) {
            udpServer.botHostUnwantedSince = 0;
        } else if (udpServer.botHostUnwantedSince == 0) {
            udpServer.botHostUnwantedSince = udpServer.tickCount | 1u;
        } else if (udpServer.tickCount - udpServer.botHostUnwantedSince >
                   BOT_HOST_IDLE_RELEASE_TICKS) {
            for (h = 0; h < MAX_BOT_HOSTS; h++) {
                uint8_t kbuf[PACKET_HEADER_SIZE];
                if (!serverBotHostIdleReleasable(h)) continue;
                packHeader(kbuf, PACKET_KICKED, 0);
                srvSendTo(kbuf, sizeof(kbuf), &udpServer.botHosts[h].addr);
                botHostDrop(sim, h, "not needed now: no player and no bot");
            }
        }
        if (udpServer.botHostQueryWhy != NULL) {
            botHostSendQueries(udpServer.botHostQueryWhy);
            udpServer.botHostQueryWhy = NULL;
        }
    }

    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        if (udpServer.botHosts[h].connected) botHostPump(h);
    }
}

void transportUdpServerPrintBotHosts(void) {
    int h, s;
    bool any = false;
    char addr[48];

    for (h = 0; h < MAX_BOT_HOSTS; h++) {
        BotHostConn *hc = &udpServer.botHosts[h];
        if (!hc->connected) continue;
        if (!any) {
            fprintf(stdout, "\nBot Hosts:\n");
            any = true;
        }
        fprintf(stdout, "Bot Host \"%s\"%s: %d/%d slots used (Ping:%ums Addr:%s)\n",
                hc->name, hc->playerHost ? " (a player's own)" : "",
                botHostUsedSlots(h), botHostEffSlots(h),
                (unsigned)hc->pingMs,
                botHostAddrStr(&hc->addr, addr, sizeof(addr)));
        {
            ControlEvent row;
            static const char *const states[] = {
                "waiting for its brain file report", "getting brain files",
                "holds the brain files", "late with the brain files"
            };
            botHostFillRow(h, &row);
            fprintf(stdout, "    brain files: %s (%u%%)\n",
                    states[row.u.botHostStatus.state & 3],
                    (unsigned)row.u.botHostStatus.percent);
        }
        for (s = 0; s < MAX_TANKS; s++) {
            const BotHostSeat *seat = &udpServer.botSeats[s];
            const char *what;
            if (seat->state == BOT_SEAT_LOCAL || seat->host != h) continue;
            what = seat->state == BOT_SEAT_REMOTE ? "thinking"
                 : seat->state == BOT_SEAT_BOUND  ? "connected"
                                                  : "offered";
            fprintf(stdout, "    player %d \"%s\": %s\n", s,
                    botSeatNames[s], what);
        }
    }
    if (!any && udpServer.botHostEnabled) {
        fprintf(stdout, "\nBot Hosts: none connected\n");
    }
    for (h = 0; h < udpServer.botHostAllowCount; h++) {
        BoloAddr la;
        const BotHostAnnounce *a = &udpServer.botHostAnnounce[h];
        botHostEntryAddr(h, &la);
        if (h == 0) fprintf(stdout, "Bot Host list (-bothosts):\n");
        if (botHostFindByListen(&la) >= 0) {
            fprintf(stdout, "    %s: connected\n", udpServer.botHostAllowText[h]);
        } else if (udpServer.botHostAnnounceTick[h] == 0) {
            fprintf(stdout, "    %s: not heard from\n",
                    udpServer.botHostAllowText[h]);
        } else {
            fprintf(stdout, "    %s: \"%s\" announced %u of %u slots free, "
                            "%u s ago\n",
                    udpServer.botHostAllowText[h], a->name,
                    (unsigned)a->freeSlots, (unsigned)a->slots,
                    (unsigned)((udpServer.tickCount -
                                udpServer.botHostAnnounceTick[h]) / 50));
        }
    }
}
