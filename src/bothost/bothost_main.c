/*
 * WinBoloBotHost - runs WinBoloDS servers' bot brains on another machine.
 *
 * The host is given its servers by a list (--servers), by the tracker of a
 * bot pool (--pool, bot_host_pool.h), or by both, and listens on a UDP port
 * of its own (--listen). It tells each server it is open to take bots (a
 * PACKET_BOT_HOST_ANNOUNCE) at start, every BOT_HOST_ANNOUNCE_MS while it
 * has free slots, and each time its free slots change. A server that wants
 * bots run answers with an INVITE; a server may also ask first (a QUERY,
 * which the host answers with an ANNOUNCE). On an INVITE the host opens a
 * tankless control connection to that server. The connection always starts
 * from the host's side, so it works from behind a NAT.
 *
 * Over a control connection the server hands the host bot seats
 * (CTRL_BOT_HOST_ASSIGN with a one-time token). For each seat the host opens
 * a bot connection - a normal UDP client connection that joins with
 * JOIN_FLAG_BOT_SLOT and the token - and runs the seat's brain against that
 * connection's ClientSim, through the same think path the server's
 * in-process bot pool uses (botRunner*).
 *
 * Several servers at once: one control connection per server; the slots
 * (--slots) are one pool for all of them. A slot is taken when a server's
 * assign arrives and freed when the server takes the seat back, the round
 * ends without it, or the connection drops. Each server is told the slots
 * it may use (CTRL_BOT_HOST_SLOTS: its own seats plus the pool's free ones);
 * an assign that finds the pool full is turned down, and that seat stays
 * in-process on its server. Seats of every server think in the same worker
 * pool with the same per-slot budget, and the brain cache is shared: a brain
 * version is kept once, whichever server sent it.
 *
 * Players never see the host or its connections: the server binds each bot
 * connection to the existing bot seat without a roster change.
 *
 * Usage:
 *   WinBoloBotHost --servers ADDR[:PORT],... [--listen PORT] [--key KEY]
 *                  [--slots N] [--slots-max N] [--cpu-reserve PCT]
 *                  [--threads N] [--name NAME] [--cachedir DIR] [--record]
 *                  [--quiet] [--interactive]
 *   WinBoloBotHost --pool HOST[:PORT] --pool-key KEY|@FILE
 *                  [--pool-key-id N] [--region TEXT]
 *                  [--pool-code official|custom] [the options above]
 *
 * Dynamic slots: a server that knows them sends the CTRL_BOT_HOST_LIMITS
 * hello. The host then offers it its ceiling (--slots-max) and tells it
 * its start (--slots) and the free CPU it tries to keep (--cpu-reserve);
 * the server starts the host at --slots and raises it while it has free
 * CPU. An older server sends no hello and gets at most --slots.
 *
 * --quiet: no INFO or WARN event lines on stderr (wb_log_set_console);
 * ERROR lines, option errors and the usage text still print, and every
 * line still goes to the log file when WINBOLO_LOG is set.
 * --interactive: commands from stdin, one per line (info, help, quit).
 * A reader thread reads stdin and hands whole lines to the main loop,
 * which runs them; the answers go to stdout.
 */

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#include <fcntl.h>   /* fcntl(F_GETFD): is fd 0 open (--interactive) */
#endif

#include <SDL3/SDL.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>   /* _NSGetExecutablePath */
#endif
#ifndef WINBOLO_BOTHOST_EMBED
#include <SDL3/SDL_main.h>
#endif

#include <signal.h>
#include <stdio.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bolo_rand.h"
#include "client_sim.h"
#include "client_net.h"
#include "client_command.h"
#include "client_connect_state.h"
#include "control_event.h"
#include "brain_list.h"
#include "gui_message.h"
#include "platform_net.h"
#include "server_sim.h"
#include "scenario_table.h"
#include "tank.h"
#include "messages.h"
#include "braincore.h"
#include "bot_manager.h"
#include "bot_worker_pool.h"
#include "channel_mux.h"
#include "bulk_transfer.h"
#include "brain_sync.h"
#include "brain_pack.h"
#include "bot_host_link.h"
#include "bot_host_pool.h"      /* the bot pool: the tracker, the join proof */
#include "bot_pool_resolver.h"
#include "machine_cpu_free.h"
#include "client_sim_internal.h"
#include "transport_control_codec.h"
#include "machine_id.h"   /* machineIdInit, machineIdAnswerSalt */
#include "transport_udp.h"
#include "transport_udp_internal.h"
#include "../gui/lang.h"
#include "bothost_rec.h"
#include "brain_record_host.h"   /* brainRecMakeAbsolute */
#include "../gui/clientmutex.h"
#include "../gui/sdl3/luabrainshandler.h"
#include "../common/sentry_integration.h"
#include "../common/wb_log.h"
#include "../common/prefs.h"
#include "brain_capacity.h"
#include "bot_host_cpu.h"   /* BotHostCpuMeter */
#include "bot_host_guard.h" /* the init token list, the salt limit */
#include "bothost_optout.h"   /* botHostMaxOffer, botHostSlotsResolve */
#ifdef WINBOLO_BOTHOST_EMBED
#include "bothost_embed.h"
#else
#include "../bothost_child/bothost_child.h" /* the --embed-child mode */
#include "bothost_console.h"   /* --interactive: lines and commands */
#endif

/* ------------------------------------------------------------------ */
/* Settings                                                            */
/* ------------------------------------------------------------------ */

#define BOT_HOST_TICK_MS           20      /* one think per 20 ms */
#define BOT_HOST_PING_MS           500     /* control connection keepalive */
#define BOT_HOST_JOIN_RETRY_MS     1000    /* join resend while joining */
#define BOT_HOST_JOIN_GIVE_UP_MS   10000   /* no answer to a join this long */
#define BOT_HOST_SILENCE_MS        5000    /* no packet this long: dropped */
#define BOT_HOST_REANNOUNCE_WAIT_MS 5000   /* wait before announcing after a drop */
#define BOT_HOST_ANNOUNCE_MS       30000   /* announce again while slots are free */
#define BOT_HOST_STATS_TICKS       50      /* CMD_BOT_STATS about once a second */
#define BOT_HOST_CONNECT_MS        30000   /* a bot connection must join in this */
#define BOT_HOST_MAX_SERVERS       BOT_HOST_LINK_MAX_ADDRS
/* hostSet (bot_host_pool.h) is indexed by the same place numbers as
 * servers[], and an UPDATE to the tracker has a row for each place. */
BOLO_STATIC_ASSERT(BOT_POOL_MAX_SERVERS == BOT_HOST_MAX_SERVERS,
                   bot_pool_server_places_drift);
BOLO_STATIC_ASSERT(BOT_POOL_MAX_ROWS >= BOT_HOST_MAX_SERVERS,
                   bot_pool_update_rows_drift);
/* A server's place number names its brain stage folders (brainSyncStageDir):
 * a place past the tags could never take a custom brain. */
BOLO_STATIC_ASSERT(BOT_HOST_MAX_SERVERS <= BRAIN_SYNC_STAGE_TAGS,
                   bot_host_places_past_stage_tags);

static uint16_t optListenPort  = BOT_HOST_DEFAULT_LISTEN_PORT;
/* --slots: the bots a server with dynamic slots starts this host at; 0
 * until parseArgs gives it the option or the ceiling. */
static int      optSlots       = 0;
/* The top of the brain's "less capacity" band beside optSlots (the host
 * inside a client asks its brain; capacity_bands), sent to a server with
 * dynamic slots for the lobby's Max bots box. 0: none. */
static int      optSlotsLess   = 0;
/* --slots-max: the ceiling for a server with dynamic slots; 0 for
 * max(--slots, logical CPUs - 1), at most BOT_HOST_MAX_SLOTS. */
static int      optSlotsMax    = 0;
/* --cpu-reserve: the free CPU percent this host tries to keep. The server
 * gives it no raise and no new bot that would take the free CPU under it;
 * the bots may still push the CPU past it when no other place has room. */
static int      optCpuReserve  = BOT_HOST_RAISE_RESERVE_PCT_DEFAULT;
static int      optThreads     = 0;
static char     optKey[JOIN_BOT_HOST_KEY_LEN + 1];
static char     optName[JOIN_BOT_HOST_NAME_LEN];
/* The name the bot stats carry. Empty for a player's own host when the
 * player has no name: each client then shows its own text for it, as the
 * lobby's Bot Host rows do. */
static char     optStatsName[JOIN_BOT_HOST_NAME_LEN];
/* The brain cache: the servers' brain files, one folder per version. */
static char     optCacheDir[512];
static BotHostAddrList optServers;
/* The bot pool (bot_host_pool.h): --pool turns it on. The Bot Host program
 * only; the host inside a client and the --embed-child mode are never in a
 * pool. */
#ifdef WINBOLO_BOTHOST_EMBED
#define hostPoolOn false
#else
static bool       hostPoolOn;
static char       optPoolHost[256];
static uint16_t   optPoolPort = BOT_POOL_DEFAULT_PORT;
static BotPoolKey optPoolKey;
static uint8_t    optPoolKeyId = 1;
static char       optPoolRegion[BOT_POOL_REGION_LEN + 1];
/* The host's places for servers: which are --servers entries, which come
 * from the tracker's list, and the wait after a pool server refused. Place
 * i of it is servers[i]. */
static BotPoolServerSet hostSet;
#endif
/* --pool-code official (the default): for a server that comes only from
 * the pool this host runs the brains of its own install and takes no brain
 * file. custom: what the server's -bothost-code allows. A --servers entry
 * is not changed by it. */
static bool       optPoolOfficial = true;

static volatile sig_atomic_t hostQuit = 0;

/* The Bot Host inside a WinBolo client (bothost_embed.c builds this file
 * with WINBOLO_BOTHOST_EMBED). It serves the one server the player is on,
 * listens on no port and joins with the player's ticket, not a key. */
#ifdef WINBOLO_BOTHOST_EMBED
#define HOST_EMBED 1
#else
#define HOST_EMBED 0
#endif
static uint8_t  embedPlayer;
static uint8_t  embedTicket[BOT_HOST_TICKET_LEN];
static char     embedBrain[BOT_HOST_BRAIN_NAME_LEN];
/* A new name for embedBrain from the client's main thread (or the child's
 * "brain" line), taken by the host's thread (embedBrainTake). Guarded by
 * embedBrainLock. */
static SDL_SpinLock embedBrainLock;
static char     embedBrainNext[BOT_HOST_BRAIN_NAME_LEN];
static bool     embedBrainNextHave;
/* A fixed slot count (a test option); 0: the brain's capacity answer. */
static int      embedSlotsFixed;
/* The capacity answer was read for this manifest generation. */
static uint32_t embedCapacityGen;
/* The server refused the host: it does not try again. */
static bool     embedRefused;
/* The player's Max bots plus 1, so 0 (the start value) is
 * BOT_HOST_MAX_AUTO. Max 0: the host offers the server 0 slots and takes no
 * new seat, but stays connected, so it can offer its slots again. Set by
 * the client's main thread (botHostInprocSetMax), read by the host's
 * thread. */
static SDL_AtomicInt embedMaxPlus1;
/* The player's Keep CPU free, in percent (bothost_optout.h); 0: none
 * picked, so the server keeps its -bothost-client-reserve-pct. Set by the
 * client's main thread (botHostInprocSetReserve), read by the host's
 * thread, which sends it with its dynamic slots answer. */
static SDL_AtomicInt embedReservePct;
/* WINBOLO_BOTHOST_OFFICIAL_ONLY (a CMake option, on by default): the Bot
 * Host inside a client runs only the brains of its own install, checked
 * file by file with SHA-256. No brain file is taken from a server. When the
 * server's brain differs from the install, the host runs its own installed
 * brain on a -bothost-code official server (botHostReleaseBrainPick), and
 * offers 0 slots on a custom one.
 * The Bot Host program is never built with it: its operator chose to run
 * it, and a server's -bothost-code tells it what it may take. For a server
 * that comes only from the bot pool, --pool-code decides too
 * (svOfficialOnly). */
#if HOST_EMBED && defined(WINBOLO_BOTHOST_OFFICIAL_ONLY)
#define HOST_OFFICIAL_ONLY_BUILD 1
#else
#define HOST_OFFICIAL_ONLY_BUILD 0
#endif
/* The Bot Host child (WinBoloBotHost --embed-child --official-only) runs
 * this embed copy too: the game that starts it passes its own rule, so the
 * child keeps the same rule as the game's in-process host. Set before the
 * host starts (botHostInprocSetOfficialOnly); it can only add the rule. */
static bool embedOfficialOnlyRun;
#define HOST_OFFICIAL_ONLY \
    (HOST_EMBED && (HOST_OFFICIAL_ONLY_BUILD || embedOfficialOnlyRun))
/* The build's own table of the brain files it shipped, with the SHA-256 of
 * each (cmake/brain_shipped_table.cmake writes it). An official-only
 * build compiles it into the game and into the Bot Host child
 * (winbolo_use_brain_shipped_table sets WINBOLO_BRAIN_SHIPPED_TABLE).
 * With HOST_OFFICIAL_ONLY, the host runs a brain only when the install's
 * files are the shipped ones (syncShippedSame). */
#if HOST_EMBED && defined(WINBOLO_BRAIN_SHIPPED_TABLE)
#include "brain_shipped_table.h"
#define HOST_SHIPPED_TABLE 1
#else
#define HOST_SHIPPED_TABLE 0
#endif
/* WINBOLO_BOTHOST_ALLOW_FULL_MAP (a CMake option, on by default): this host
 * tells the server it takes bots that see the whole map
 * (BRAIN_PACK_CAP_FULL_MAP), and the host inside a client runs them. OFF:
 * the host inside a client sends such a bot back to the server. */
#if defined(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
#define HOST_ALLOW_FULL_MAP 1
#else
#define HOST_ALLOW_FULL_MAP 0
#endif
/* The player's answer, for this join, to "this server wants to send its
 * own bot code" (BOT_HOST_EMBED_CONSENT_*): asked only by a client built
 * without WINBOLO_BOTHOST_OFFICIAL_ONLY, when a server in custom mode
 * sends brain files that differ from the install. Set by the client's main
 * thread (botHostEmbedConsentAnswer), read by the host's thread;
 * botHostEmbedStart clears it. */
#ifdef WINBOLO_BOTHOST_EMBED
static SDL_AtomicInt embedConsent;
#endif
/* The owner of this computer lets the host record its bots' brains for a
 * -brain-debug server: --record for the Bot Host program, -bothost-record
 * for the host inside a client. Off by default. Set before the host starts
 * (parseArgs, botHostEmbedSetRecord). */
static bool recordAllowed;
/* --ds-child (botHostInprocSetDsChild): the dedicated server's own child.
 * --lockstep (botHostInprocSetLockstep): a think for each new snapshot.
 * Both set before the host starts; false in WinBoloBotHost itself. */
static bool embedDsChild;
static bool embedLockstep;

#ifdef WINBOLO_BOTHOST_EMBED
/* The server is on this computer (CTRL_BOT_HOST_SAME_SERVER): the host
 * stops for this join (bothost_optout.h). The host's thread sets it;
 * botHostEmbedStart clears it. embedSameServerNow is the copy the client's
 * main thread reads (botHostEmbedGetStatus). */
static BotHostRun    embedRun;
static SDL_AtomicInt embedSameServerNow;
#endif

/* The most time a brain's code may take when a bot is built on this host:
 * its top-level code (with the modules it requires), its capacity code and
 * brain.open together, all run without the LuaJIT compiler. A stop of the
 * Bot Host inside a client ends it at once. */
#define BOT_HOST_BRAIN_CHUNK_BUDGET_MS 10000u

/* The host thread's progress count (botHostInprocProgress): one more each
 * pass of its loop and around each long step that is not stuck (a brain
 * build, the capacity query, a check of the brain files, and each file the
 * brain cache reads and hashes: brainSyncSetProgressFn). */
static SDL_AtomicInt hostProgress;
static void hostProgressNote(void) { (void)SDL_AddAtomicInt(&hostProgress, 1); }

/* The flag that stops a brain's code at once when the host stops; NULL
 * for the standalone host (its process just ends). */
#ifdef WINBOLO_BOTHOST_EMBED
static SDL_AtomicInt *hostBuildStopFlag(void);
#else
static SDL_AtomicInt *hostBuildStopFlag(void) { return NULL; }
#endif

/* The host is stopped for this join: the server is on this computer. */
static bool hostStopped(void) {
#ifdef WINBOLO_BOTHOST_EMBED
    return botHostRunStopped(&embedRun);
#else
    return false;
#endif
}

/* The host offers no slots now (the Bot Host inside a client only): its
 * player set Max bots 0, or it stopped for this join. */
static bool hostWithheld(void) {
    return HOST_EMBED &&
           (SDL_GetAtomicInt(&embedMaxPlus1) == 1 || hostStopped());
}

/* One line on stderr and in the log file (wb_log_console). The Bot Host
 * inside a client has no console of its own, so for it the file is where
 * the line is read. Connection, pool and seat lines are NET; brain files
 * and brain loading are LUA. */
#define HOST_EVENT(...)  WB_CONSOLE_INFO(WB_LOG_CAT_NET, __VA_ARGS__)
#define HOST_WARN(...)   WB_CONSOLE_WARN(WB_LOG_CAT_NET, __VA_ARGS__)
#define HOST_ERROR(...)  WB_CONSOLE_ERROR(WB_LOG_CAT_NET, __VA_ARGS__)
#define BRAIN_EVENT(...) WB_CONSOLE_INFO(WB_LOG_CAT_LUA, __VA_ARGS__)
#define BRAIN_WARN(...)  WB_CONSOLE_WARN(WB_LOG_CAT_LUA, __VA_ARGS__)
#define BRAIN_ERROR(...) WB_CONSOLE_ERROR(WB_LOG_CAT_LUA, __VA_ARGS__)

#ifndef WINBOLO_BOTHOST_EMBED
static void signalHandler(int sig) {
    (void)sig;
    hostQuit = 1;
}

static void hostMessageHandler(const char *message, const char *title) {
    HOST_WARN("[bothost] [%s] %s", title ? title : "WinBolo",
              message ? message : "");
}
#endif

static uint32_t nowMs(void) {
    return (uint32_t)SDL_GetTicks();
}

/* ------------------------------------------------------------------ */
/* Seats                                                               */
/* ------------------------------------------------------------------ */

/* One bot seat a server handed this host. A seat belongs to one server
 * (srv) and is that server's seat number seat; two servers may each have a
 * seat 3. */
typedef struct {
    bool        used;
    int         srv;
    uint8_t     seat;
    uint16_t    gen;
    uint8_t     token[JOIN_BOT_SLOT_TOKEN_LEN];
    char        name[BOT_HOST_EVT_NAME_LEN];
    char        brainName[BOT_HOST_BRAIN_NAME_LEN];
    char        initArg[BOT_HOST_INIT_ARG_LEN];
    uint8_t     ai;
    uint8_t     team;
    uint32_t    startTick;
    uint32_t    brainVersion;

    /* The init table arriving after an assign, or a live game.bot_init
     * update. awaitTable is set by an assign until its table is complete. */
    ScnTable    tableIn;
    bool        awaitTable;
    /* A scenario hint arriving entry by entry. */
    ScnTable    hintIn;

    /* A brain is owed: built once the table is complete and the bot
     * connection is in the game. */
    bool        wantBuild;
    bool        buildFailed;

    ClientSim  *cs;
    uint32_t    connectStartMs;
    bool        lobbyNoted;
    BotContext  bot;
    BotJobCtx   job;
    ClientSimBrainRelay relay;

    /* The gen of the assign that placed the seat here: its recording file
     * is named after it, and the server's marker for the bot carries it. */
    uint16_t    placeGen;

    /* The bot connection's own input tick counter: two half-steps a think. */
    uint32_t    inputTick;
    /* The packet tick minus inputTick of the last input sent. A seat placed
     * mid-round has its packet ticks moved past the server's
     * lastProcessedInput (clientBuildInputPacket), and the server's hosted
     * marker carries that number, so the recording uses it too. */
    uint32_t    recSeqOffset;
    uint32_t    statsTick;
    double      thinkMsSum;
    uint32_t    killCount;
    uint32_t    teamMsgsOut;   /* CMD_BOT_TEAM_MSG sent */
    uint32_t    teamMsgsIn;    /* CTRL_BOT_TEAM_MSG received */

    /* Pings asked for during the think, sent after it (CMD_PING). */
    ClientCommand pings[BOT_PENDING_CMD_MAX];
    int           pingCount;
    /* The order status asked for during the think, sent after it
     * (CMD_BOT_ORDER_STATUS). */
    ClientCommand orderStatus;
    bool          hasOrderStatus;

    /* --lockstep: the newest snapshot's serverTick when the brains last
     * thought. */
    uint32_t    lockTick;

    /* The pool capture, made on the seat's worker right after its think.
     * The main thread sets the plan before the dispatch (poolExpr NULL:
     * no capture this tick); the worker sets poolDoneExpr and poolBuf;
     * the main thread reads them only after botWorkerPoolRun returns and
     * hands poolBuf to hostRecSeatThink the same tick. */
    const char   *poolExpr;
    uint8_t       poolMode;
    int           poolRrIndex;
    int           poolRrCount;
    const char   *poolDoneExpr;
    char         *poolBuf;
} HostSeat;

/* The pool: one entry per slot, whichever server holds it. */
static HostSeat seats[BOT_HOST_MAX_SLOTS];

/* ------------------------------------------------------------------ */
/* Servers                                                             */
/* ------------------------------------------------------------------ */

typedef enum {
    CTL_IDLE,        /* announcing; waiting for an INVITE */
    CTL_JOINING,
    CTL_CONNECTED
} CtlState;

/* The most installed brains release mode picks from. */
#define BOT_HOST_INSTALLED_MAX 16

/* Brain sync with one server. The server sends the list of its brain files
 * (the manifest) when the host connects and each time the files change. The
 * host keeps each brain version in its own folder of the cache,
 * <cache>/<brain>/<version>/, asks for each file it does not hold, and
 * reports its progress. The server gives it bots only once it reports that
 * it holds every file. */
typedef struct {
    BulkReceiver      bulk;
    bool              haveManifest;
    uint32_t          gen;         /* the manifest's generation */
    BrainSyncManifest man;
    uint32_t         *need;        /* (brain << 16) | file, to download */
    int               needCount;
    int               nextReq;     /* need[] entries asked for so far */
    int               gotCount;    /* need[] entries written */
    uint32_t          done;        /* raw bytes written */
    uint32_t          total;       /* raw bytes to write */
    bool              ready;
    /* The file being received. */
    bool              fileActive;
    uint32_t          fileId;
    uint32_t          fileGot;
    uint8_t          *fileBuf;
    uint32_t          syncStartMs;
    int               retries;     /* files asked for again this manifest */
    /* Where this manifest's received files go: the cache, or the session
     * folder of the Bot Host inside a client. */
    char              root[600];
    /* The packed sync (a v2 manifest, brain_pack.h). installRoot: the
     * host's own brain folder, only read; "" when none. */
    bool              packMode;
    char              installRoot[600];
    bool              inPlace[BRAIN_SYNC_MAX_BRAINS];
    bool              staged[BRAIN_SYNC_MAX_BRAINS];
    /* Per brain: the files asked for in the stream, and those that came
     * in and passed their checks. */
    uint8_t           packBits[BRAIN_SYNC_MAX_BRAINS][BRAIN_PACK_BITMAP_BYTES];
    uint8_t           packGot[BRAIN_SYNC_MAX_BRAINS][BRAIN_PACK_BITMAP_BYTES];
    BrainPackReader  *readers[BRAIN_SYNC_MAX_BRAINS];
    uint32_t          packSeq[BRAIN_SYNC_MAX_BRAINS];
    int               packPending;  /* streams not yet ended */
    uint32_t          packWire;     /* compressed bytes received */
    int               fromInstall;
    int               fromCache;
    /* installOnly: this manifest's brains run only from the install
     * (the server's -bothost-code official, or svOfficialOnly); no file
     * is asked for. refused: the manifest cannot be run that way (a v1 or
     * debug-mode list): no bot runs here. */
    bool              installOnly;
    bool              refused;
    /* Release mode (the server's -bothost-code official, the manifest's
     * noCode): a brain the install does not hold the same still runs, as
     * the install's own copy, or as its default brain when it is not
     * installed (botHostReleaseBrainPick). brainStatus: a
     * BOT_HOST_BRAIN_NOTE_* for the server's brain, and runBrain the brain
     * run for it. installed: the brains of the install this host may run,
     * by name, sorted. */
    bool              release;
    uint8_t           brainStatus;
    char              runBrain[BOT_HOST_BRAIN_NAME_LEN];
    char              installed[BOT_HOST_INSTALLED_MAX][BOT_HOST_BRAIN_NAME_LEN];
    int               installedCount;
    /* The last manifest as it came, kept while it waits: for the player's
     * answer (embedConsent) or for the player to turn bots on again
     * (hostWithheld). pending: it waits now. */
    uint8_t          *lastBuf;
    uint32_t          lastLen;
    uint32_t          lastGen;
    bool              pending;
    int               pendWhy;     /* SYNC_PEND_* */
    /* The time the last list from the server was taken, and the newest
     * list that came too soon after it (botHostManifestMustWait). */
    bool              manTaken;
    uint32_t          manTakenMs;
    uint8_t          *heldBuf;
    uint32_t          heldLen;
    uint32_t          heldGen;
} HostSync;

/* Why a manifest waits (HostSync.pending). */
#define SYNC_PEND_WITHHELD 1   /* the player turned bots off on this computer */
#define SYNC_PEND_CONSENT  2   /* the player's answer to the server's code */

typedef struct {
    char       host[BOT_HOST_LINK_HOST_LEN];
    uint16_t   port;
    char       label[BOT_HOST_LINK_HOST_LEN + 8];   /* "host:port" */
    BoloAddr   addr;
    int        sockFamily;  /* the family createUdpSocket opened sock with */
    bool       resolved;
    bool       resolveLogged;
    /* The server refused the key: it is not tried again. An empty place
     * (vacant) has it set too, so nothing is sent for it. */
    bool       refused;
    /* With --pool the host has BOT_HOST_MAX_SERVERS places; this one holds
     * no server now. */
    bool       vacant;
    /* A --servers entry (else a server of the bot pool's list). */
    bool       fromList;
    /* A pool server refused the join: not tried until the wait is over
     * (BOT_POOL_REFUSED_WAIT_MS), the server is restarted, or it leaves
     * the list and comes back. */
    bool       poolWait;
    /* The last join sent carried the pool's proof, not --key. */
    bool       sentProof;
    /* The server left the pool's list and its connection is over: the
     * place is emptied at the top of the next loop. */
    bool       freeOwed;

    /* The control connection. */
    SOCKET     sock;
    CtlState   state;
    uint8_t    cookie[JOIN_COOKIE_LEN];
    bool       haveCookie;
    uint32_t   outSeq;
    uint32_t   lastRecvMs;
    uint32_t   lastJoinMs;
    uint32_t   joinStartMs;
    uint32_t   lastPingMs;
    uint32_t   serverNow;      /* last PONG's server time, echoed back */
    uint16_t   rttMs;
    ChannelMux mux;
    /* The slot count last sent in CTRL_BOT_HOST_SLOTS, -1 for none. */
    int        lastSlotsSent;
    /* The server sent the dynamic slots hello (CTRL_BOT_HOST_LIMITS): it
     * is offered the ceiling. lastLimitsSent: the answer last sent, packed
     * (hostLimitsPacked), -1 for none. */
    bool       limHello;
    int        lastLimitsSent;
    /* The CPU byte last sent in CTRL_BOT_HOST_CPU, -1 for none. */
    int        lastCpuSent;
    /* The per-bot value last sent in CTRL_BOT_HOST_CPU_BOT; 0 for none, so
     * the first one (unknown too) goes out. */
    uint32_t   lastCpuBotSent;
    /* The full-budget estimate last sent in CTRL_BOT_HOST_CPU_BUDGET; 0 for
     * none. */
    uint32_t   lastCpuBudgetSent;
    /* The free CPU reading last sent in CTRL_BOT_HOST_CPU_FREE (its
     * hostFreeSeq), 0 for none. */
    uint32_t   lastFreeSeqSent;

    HostSync   sync;
    /* The same-computer salts answered on this connection (a server may
     * not collect hashes; bot_host_guard.h). */
    BotHostSaltLimit saltLimit;
    /* Server-bound bulk: the brain recordings this host sends. */
    BulkSender recBulk;
    /* The server's wide bulk receive ring (its UPLOAD's a field), and
     * whether this connection's send ring is now the wide one. */
    uint32_t   wideWin;
    uint32_t   wideSeg;
    bool       wideOn;

    /* Announcing while idle. */
    bool       announceDue;
    uint32_t   announceAtMs;
    int        lastAnnouncedFree;
} HostServer;

static HostServer servers[BOT_HOST_MAX_SERVERS];
static int        serverCount;

/* This host's estimate of the machine's CPU its bots use (bot_host_cpu.h):
 * the think time of every brain think, sampled each think loop. Only the
 * percent goes to the servers. */
static double          hostThinkMsTotal;
static BotHostCpuMeter hostCpuMeter;
/* The full-budget estimate of one bot's part of this machine's CPU
 * (botHostCpuMilliBudget): the think budget a new bot would get here over
 * the time between thinks, over the logical cores. Worked out in the tick
 * loop every BOT_HOST_BUDGET_EVERY_MS. */
static uint32_t hostCpuBudgetMilli = BOT_HOST_CPU_MILLI_UNKNOWN;
static uint64_t hostCpuBudgetAtMs;
#define BOT_HOST_BUDGET_EVERY_MS 2000u
static uint8_t         hostCpuValue = (uint8_t)BOT_HOST_CPU_UNKNOWN;
/* The free CPU of this whole machine, read each BOT_HOST_FREE_MS
 * (machine_cpu_free.h). Only the percent goes to the servers. hostFreeSeq
 * counts the readings, so each one is sent once. */
#define BOT_HOST_FREE_MS 5000u
static MachineCpuFree  hostFreeMeter;
static uint8_t         hostFreeValue = (uint8_t)MACHINE_CPU_FREE_UNKNOWN;
static uint32_t        hostFreeSeq;
static uint32_t        hostFreeAtMs;
static SOCKET     listenSock = INVALID_SOCKET;
static int        listenFamily = AF_INET;

static int serverIndex(const HostServer *sv) {
    return (int)(sv - servers);
}

/* The join to sv carries the pool's proof and not --key: every server in
 * the pool's list takes it, a --servers entry that is in the list too. So
 * neither --key nor the pool key itself ever goes to a pool-only server. */
static bool svUsesProof(const HostServer *sv) {
#ifdef WINBOLO_BOTHOST_EMBED
    (void)sv;
    return false;
#else
    if (!hostPoolOn || sv->vacant) return false;
    if (!sv->fromList) return true;
    return hostSet.e[serverIndex(sv)].inPool;
#endif
}

/* This host runs only the brains of its own install for sv, and takes no
 * brain file from it. */
static bool svOfficialOnly(const HostServer *sv) {
    if (HOST_OFFICIAL_ONLY) return true;
    return hostPoolOn && optPoolOfficial && !sv->fromList && !sv->vacant;
}

/* Another place holds the same server and comes first: a lower place, or
 * one that is joining or connected now. A --servers name that resolved
 * late can give the address of a server the pool's list already put in a
 * place of its own. */
static bool svShadowed(const HostServer *sv) {
    int i, me = serverIndex(sv);
    if (!hostPoolOn || !sv->resolved) return false;
    for (i = 0; i < serverCount; i++) {
        const HostServer *o = &servers[i];
        if (i == me || o->vacant || !o->resolved ||
            !boloAddrEqual(&o->addr, &sv->addr)) {
            continue;
        }
        if (o->state != CTL_IDLE) return true;
        if (i < me && !o->refused) return true;
    }
    return false;
}

/* No announce, join or invite for sv now. */
static bool svSkipped(const HostServer *sv) {
    return sv->refused || sv->vacant || sv->poolWait || sv->freeOwed ||
           svShadowed(sv);
}

/* sv is joining or connected, or no longer is: the pool's set of servers
 * keeps the place of a server that left the list only while it is. */
static void svPlaceBusy(HostServer *sv) {
#ifndef WINBOLO_BOTHOST_EMBED
    if (hostPoolOn) botPoolSetBusy(&hostSet, serverIndex(sv));
#else
    (void)sv;
#endif
}

static void svPlaceIdle(HostServer *sv) {
#ifndef WINBOLO_BOTHOST_EMBED
    if (hostPoolOn && botPoolSetIdle(&hostSet, serverIndex(sv))) {
        sv->freeOwed = true;
    }
#else
    (void)sv;
#endif
}

/* ------------------------------------------------------------------ */
/* The slot pool                                                       */
/* ------------------------------------------------------------------ */

static int poolUsed(void) {
    int i, n = 0;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        if (seats[i].used) n++;
    }
    return n;
}

static int hostCeiling(void);

/* The free slots this host announces (botHostAnnounceFree): against the
 * ceiling a server with dynamic slots is offered, so a host whose start
 * one server fills is still invited by another while it has room. */
static int poolFree(void) {
    return botHostAnnounceFree(hostCeiling(), poolUsed());
}

static int poolUsedFor(int srv) {
    int i, n = 0;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        if (seats[i].used && seats[i].srv == srv) n++;
    }
    return n;
}

/* The index of brain name in the manifest of hs, or -1. */
static int syncBrainIndex(const HostSync *hs, const char *name) {
    int b;
    if (!hs->haveManifest || name == NULL) return -1;
    for (b = 0; b < hs->man.brainCount; b++) {
        if (strcmp(hs->man.brains[b].name, name) == 0) return b;
    }
    return -1;
}

/* The Bot Host inside a client offers this server no slot now: its brain
 * list was refused, it waits for the player's answer or for bots to be
 * turned on again, or (official brains only) its install does not hold
 * the server's bot brain. In release mode only an install with no brain
 * at all offers none: it runs its own brain for the others. */
static bool syncOffersNone(const HostSync *hs) {
    int b;
    if (!HOST_EMBED) return false;
    if (hs->refused || hs->pending) return true;
    if (hs->haveManifest && hs->release) {
        return !botHostReleaseOffersSlots(hs->brainStatus);
    }
    /* The server's own child takes each brain the server finds in place
     * (seat by seat): its -brain is only the default brain, and -bot-init
     * may give the bots others. */
    if (hs->haveManifest && hs->installOnly && !embedDsChild) {
        /* With no bot's brain named yet (the lobby had no bot when the
         * ticket was sent), any brain in place offers. */
        b = syncBrainIndex(hs, embedBrain);
        return !botHostInstallOnlyOffersSlots(b, hs->inPlace,
                                              hs->man.brainCount);
    }
    return false;
}

/* The most bots this host runs (its ceiling): the Bot Host program's
 * --slots-max, at least --slots; the host inside a client its player's
 * Max bots, or the brain's answer when the player set none. */
static int hostCeiling(void) {
#ifdef WINBOLO_BOTHOST_EMBED
    return botHostMaxCeiling(SDL_GetAtomicInt(&embedMaxPlus1) - 1, optSlots);
#else
    return optSlotsMax > optSlots ? optSlotsMax : optSlots;
#endif
}

/* The slots server srv counts on in all: the ceiling for a server that
 * sent the dynamic slots hello, else at most the start (--slots, or the
 * brain's answer). */
static int capFor(int srv) {
    bool hello = srv >= 0 && srv < serverCount && servers[srv].limHello;
    return botHostMaxOffer(hostCeiling(), optSlots, hello);
}

/* The slots server srv may use now: its own seats and the free ones, at
 * most capFor (a lowered Max shows the server its bots are over it); none
 * while the player set Max 0 or the host stopped (hostWithheld), or while
 * the host may run none of the server's bots (syncOffersNone). */
static int poolSlotsFor(int srv) {
    int cap, n, free;
    if (hostWithheld()) return 0;
    if (srv >= 0 && srv < serverCount && syncOffersNone(&servers[srv].sync)) {
        return 0;
    }
    cap = capFor(srv);
    free = cap - poolUsed();
    n = poolUsedFor(srv) + (free > 0 ? free : 0);
    return n < cap ? n : cap;
}

static HostSeat *seatFind(int srv, uint8_t seat) {
    int i;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        if (seats[i].used && seats[i].srv == srv && seats[i].seat == seat) {
            return &seats[i];
        }
    }
    return NULL;
}

static HostSeat *seatTakeFree(int srv) {
    int i;
    if (hostWithheld()) return NULL;
    if (poolUsed() >= capFor(srv)) return NULL;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        if (!seats[i].used) return &seats[i];
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Control connection                                                  */
/* ------------------------------------------------------------------ */

static void ctlCloseSocket(HostServer *sv) {
    if (sv->sock != INVALID_SOCKET) {
        udpCloseSocket(sv->sock);
        sv->sock = INVALID_SOCKET;
    }
}

static bool svResolve(HostServer *sv) {
    if (sv->vacant) return false;
    if (bolo_resolve_addr(sv->host, sv->port, BOLO_RESOLVE_PREFER,
                          &sv->addr) != 0) {
        if (!sv->resolveLogged) {
            sv->resolveLogged = true;
            HOST_WARN("[bothost] cannot resolve server \"%s\"; "
                      "trying again later", sv->host);
        }
        sv->resolved = false;
        return false;
    }
    sv->resolved = true;
#ifndef WINBOLO_BOTHOST_EMBED
    if (hostPoolOn && sv->fromList) {
        /* So the pool's list finds this place for the same server. */
        BotPoolSetEntry *e = &hostSet.e[serverIndex(sv)];
        if (boloAddrV4Bytes(&sv->addr, e->addr)) {
            e->port = boloAddrPort(&sv->addr);
        }
    }
#endif
    return true;
}

static void ctlSendJoin(HostServer *sv) {
    uint8_t buf[PACKET_HEADER_SIZE + PACKET_MAX_PLAYER_NAME + MAP_STR_SIZE + 3 +
                WBN_JOIN_KEY_WIRE_LEN + 1 + 2 + 2 + JOIN_COOKIE_LEN +
                JOIN_BOT_HOST_KEY_LEN + 1 + JOIN_BOT_HOST_NAME_LEN + 2 +
                JOIN_BOT_HOST_PLAYER_LEN];
    int pos = PACKET_HEADER_SIZE;
    uint8_t *keyField;
    bool proof = svUsesProof(sv);

    memset(buf, 0, sizeof(buf));
    packHeader(buf, PACKET_JOIN_REQUEST, sv->outSeq++);
    SDL_strlcpy((char *)buf + pos, optName, PACKET_MAX_PLAYER_NAME);
    pos += PACKET_MAX_PLAYER_NAME;
    pos += MAP_STR_SIZE;                    /* no game password */
    buf[pos++] = BOLO_VERSION_MAJOR;
    buf[pos++] = BOLO_VERSION_MINOR;
    buf[pos++] = BOLO_VERSION_REVISION;
    pos += WBN_JOIN_KEY_WIRE_LEN;           /* no WinBolo.net key */
    buf[pos++] = JOIN_FLAG_BOT_HOST;
    buf[pos++] = 0;                         /* client type: unknown */
    buf[pos++] = 0;                         /* client hints */
    pos += 2;                               /* no fallback country */
    if (sv->haveCookie) {
        memcpy(buf + pos, sv->cookie, JOIN_COOKIE_LEN);
    }
    pos += JOIN_COOKIE_LEN;
    keyField = buf + pos;
    sv->sentProof = proof;
    if (!proof) memcpy(keyField, optKey, strlen(optKey));
    pos += JOIN_BOT_HOST_KEY_LEN;
    buf[pos++] = (uint8_t)poolSlotsFor(serverIndex(sv));
    SDL_strlcpy((char *)buf + pos, optName, JOIN_BOT_HOST_NAME_LEN);
    pos += JOIN_BOT_HOST_NAME_LEN;
    packU16(buf + pos, optListenPort);
    pos += 2;
#ifndef WINBOLO_BOTHOST_EMBED
    if (proof && sv->haveCookie) {
        /* The pool's proof, made again for each join sent: it covers the
         * cookie and the slots, name and port just written. With no cookie
         * yet the field stays zero; the server answers with one. */
        botPoolJoinProof(&optPoolKey, sv->cookie,
                         keyField + JOIN_BOT_HOST_KEY_LEN, keyField);
    }
#endif
    if (HOST_EMBED) {
        /* The player's own host: its ticket stands in for the key. The
         * server's own child sends the server's secret the same way. */
        buf[pos++] = embedDsChild ? JOIN_BOT_HOST_DS_CHILD_MARK
                                  : JOIN_BOT_HOST_PLAYER_MARK;
        buf[pos++] = embedPlayer;
        memcpy(buf + pos, embedTicket, BOT_HOST_TICKET_LEN);
        pos += BOT_HOST_TICKET_LEN;
    }
    udpSendTo(sv->sock, sv->sockFamily, buf, pos, &sv->addr);
    sv->lastJoinMs = nowMs();
}

/* Start a join on a new socket, so the server sees a new address and never
 * mistakes it for a connection that went away. */
static void ctlStartJoin(HostServer *sv) {
    ctlCloseSocket(sv);
    if (!sv->resolved && !svResolve(sv)) return;
    sv->sock = createUdpSocket(false, &sv->sockFamily);
    if (sv->sock == INVALID_SOCKET) {
        HOST_WARN("[bothost] cannot open a UDP socket");
        return;
    }
    sv->state = CTL_JOINING;
    svPlaceBusy(sv);
    sv->haveCookie = false;
    sv->outSeq = 1;
    sv->lastRecvMs = nowMs();
    sv->joinStartMs = nowMs();
    channelMuxInit(&sv->mux);
    sv->wideWin = 0;
    sv->wideSeg = 0;
    sv->wideOn = false;
    ctlSendJoin(sv);
}

static void ctlSendPing(HostServer *sv) {
    uint8_t buf[PACKET_HEADER_SIZE + 8];
    uint32_t t = nowMs();
    if (t == 0) t = 1;
    packHeader(buf, PACKET_PING, sv->outSeq++);
    packU32(buf + PACKET_HEADER_SIZE, t);
    packU32(buf + PACKET_HEADER_SIZE + 4, 0);
    udpSendTo(sv->sock, sv->sockFamily, buf, sizeof(buf), &sv->addr);
    sv->lastPingMs = t;
}

static void ctlSendQuit(HostServer *sv) {
    uint8_t buf[PACKET_HEADER_SIZE];
    if (sv->sock == INVALID_SOCKET || sv->state != CTL_CONNECTED) return;
    packHeader(buf, PACKET_QUIT, sv->outSeq++);
    udpSendTo(sv->sock, sv->sockFamily, buf, sizeof(buf), &sv->addr);
}

/* The wide bulk send rings, one for each server place, made the first time
 * a server asks for an upload into a wide ring and kept for the program's
 * life: about 2.1 MB each. */
static void *s_wideSend[BOT_HOST_MAX_SERVERS];

/* Move the bulk send side to the wide ring the server offered, once the
 * channel is idle (channelBulkUseWideSend needs no unacked segment). */
static void ctlWidenBulk(HostServer *sv) {
    int srv = serverIndex(sv);
    if (sv->wideOn || sv->wideWin == 0 || srv < 0 ||
        srv >= BOT_HOST_MAX_SERVERS) {
        return;
    }
    if (bulkSenderBusy(&sv->recBulk) || !channelBulkSendIdle(&sv->mux)) return;
    if (s_wideSend[srv] == NULL) {
        s_wideSend[srv] = malloc(channelBulkWideSendBytes(CHANNEL_BULK_WIDE_WINDOW,
                                                          CHANNEL_MAX_SEG));
        if (s_wideSend[srv] == NULL) {
            sv->wideWin = 0;   /* the built-in ring stays */
            return;
        }
    }
    sv->wideOn = channelBulkUseWideSend(&sv->mux, s_wideSend[srv], sv->wideWin,
                                        sv->wideSeg);
    if (!sv->wideOn) sv->wideWin = 0;   /* a size it does not take */
}

/* Send the channel's acks and the host's sync messages. */
static void ctlPump(HostServer *sv) {
    int frames, maxFrames;
    if (sv->state != CTL_CONNECTED) return;
    /* The mux counts 20 ms ticks, as the server's does: its retransmit
     * timeout is in ticks (at least 2), and a count of loop passes (about
     * 1 ms each) resent the whole unacked tail before the server, which
     * acks once a tick, could answer. */
    channelTick(&sv->mux, nowMs() / BOT_HOST_TICK_MS, sv->rttMs);
    ctlWidenBulk(sv);
    bulkSenderPump(&sv->recBulk, &sv->mux);
    /* While an upload is under way, as many frames as the window gives. */
    maxFrames = (bulkSenderBusy(&sv->recBulk) || !channelBulkSendIdle(&sv->mux))
                    ? 512 : 4;
    for (frames = 0; frames < maxFrames; frames++) {
        uint8_t buf[UDP_MAX_PAYLOAD];
        int len = channelBuildFrame(&sv->mux, buf + PACKET_HEADER_SIZE,
                                    UDP_MAX_PAYLOAD - PACKET_HEADER_SIZE);
        if (len <= 2) break;
        packHeader(buf, PACKET_CHANNEL, sv->outSeq++);
        udpSendTo(sv->sock, sv->sockFamily, buf, PACKET_HEADER_SIZE + len,
                  &sv->addr);
    }
}

static void ctlSendEvent(HostServer *sv, const ControlEvent *evt) {
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(evt->type);
    uint8_t msg[CHANNEL_CONTROL_SEG];
    size_t bodyLen = 0;
    if (enc == NULL ||
        enc(evt, NULL, msg + 3, sizeof(msg) - 3, &bodyLen) != ENCODE_OK) {
        return;
    }
    msg[0] = (uint8_t)evt->type;
    packU16(msg + 1, (uint16_t)bodyLen);
    if (!channelSend(&sv->mux, CHANNEL_CONTROL, msg, (uint16_t)(3 + bodyLen))) {
        HOST_WARN("[bothost] control channel to %s full; a message is "
                  "lost", sv->label);
    }
}

/* The recorder's way to the servers. */
static void recIoSendEvent(int srv, const ControlEvent *evt) {
    if (srv < 0 || srv >= serverCount) return;
    if (servers[srv].state != CTL_CONNECTED) return;
    ctlSendEvent(&servers[srv], evt);
}

static bool recIoBulkIdle(int srv) {
    if (srv < 0 || srv >= serverCount) return false;
    return servers[srv].state == CTL_CONNECTED &&
           !bulkSenderBusy(&servers[srv].recBulk);
}

static bool recIoBulkSend(int srv, const BulkStreamHeader *h,
                          const uint8_t *blob, uint32_t len) {
    if (!recIoBulkIdle(srv)) return false;
    if (!bulkSenderBegin(&servers[srv].recBulk, h, blob, len)) return false;
    /* Into the channel's stream buffer now, not on the next pass. */
    bulkSenderPump(&servers[srv].recBulk, &servers[srv].mux);
    return true;
}

/* Nothing of the recorder's bulk data is waiting to be sent or for the
 * server's acknowledgement. */
static bool recIoBulkAcked(int srv) {
    if (!recIoBulkIdle(srv)) return false;
    return channelBulkSendIdle(&servers[srv].mux);
}

static void recIoBulkWide(int srv, uint32_t wide) {
    HostServer *sv;
    uint32_t win = wide & 0xFFFFFu, seg = wide >> 20;
    if (srv < 0 || srv >= serverCount) return;
    sv = &servers[srv];
    if (sv->wideOn) return;   /* already wide for this connection */
    if (win < CHANNEL_BULK_WINDOW || seg < CHANNEL_BULK_SEG) {
        sv->wideWin = 0;
        return;
    }
    if (win > CHANNEL_BULK_WIDE_WINDOW) win = CHANNEL_BULK_WIDE_WINDOW;
    if (seg > CHANNEL_MAX_SEG) seg = CHANNEL_MAX_SEG;
    sv->wideWin = win;
    sv->wideSeg = seg;
}

/* Tell the server the slots it may use, and turn down an assign when
 * refuseSeat is a seat. */
static void ctlSendSlots(HostServer *sv, uint8_t refuseSeat, uint16_t refuseGen) {
    ControlEvent evt;
    int slots = poolSlotsFor(serverIndex(sv));
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_SLOTS;
    evt.u.botHostSlots.slots = (uint8_t)slots;
    evt.u.botHostSlots.refuseSeat = refuseSeat;
    evt.u.botHostSlots.refuseGen = refuseGen;
    ctlSendEvent(sv, &evt);
    sv->lastSlotsSent = slots;
}

/* The dynamic slots answer, packed to see a change: start, ceiling,
 * reserve and the brain's less capacity top (0 none). The host inside a
 * client leaves its start to the server (-bothost-client-start), and sends
 * the player's Keep CPU free as its reserve; with none picked it leaves
 * that to the server too (-bothost-client-reserve-pct). */
static void hostLimits(uint8_t *start, uint8_t *ceiling, uint8_t *reserve,
                       uint8_t *less) {
    int c = hostStopped() ? 0 : hostCeiling();
    *ceiling = (uint8_t)(c > BOT_HOST_MAX_SLOTS ? BOT_HOST_MAX_SLOTS : c);
    *less = (uint8_t)(optSlotsLess > optSlots &&
                              optSlotsLess <= BOT_HOST_MAX_SLOTS
                          ? optSlotsLess : 0);
    if (HOST_EMBED) {
        int keep = SDL_GetAtomicInt(&embedReservePct);
        *start = (uint8_t)BOT_HOST_LIMIT_NONE;
        *reserve = keep > 0 ? (uint8_t)keep : (uint8_t)BOT_HOST_LIMIT_NONE;
    } else {
        *start = (uint8_t)(optSlots < c ? optSlots : c);
        *reserve = (uint8_t)optCpuReserve;
    }
}

static int hostLimitsPacked(void) {
    uint8_t s, c, r, l;
    hostLimits(&s, &c, &r, &l);
    return (int)s | ((int)c << 8) | ((int)r << 16) | ((int)l << 24);
}

/* Tell a server with dynamic slots this host's start, ceiling and
 * reserve. */
static void ctlSendLimits(HostServer *sv) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_LIMITS;
    hostLimits(&evt.u.botHostLimits.start, &evt.u.botHostLimits.ceiling,
               &evt.u.botHostLimits.reserve, &evt.u.botHostLimits.less);
    ctlSendEvent(sv, &evt);
    sv->lastLimitsSent = hostLimitsPacked();
}

/* ------------------------------------------------------------------ */
/* Brain sync                                                          */
/* ------------------------------------------------------------------ */

/* Files asked for and not yet received, at most. */
#define BOT_HOST_SYNC_REQ_WINDOW 8
/* The largest packed chunk the server sends: zlib's worst case for one
 * BRAIN_SYNC_CHUNK_BYTES piece, the 4-byte length, and some room. */
#define BOT_HOST_SYNC_CHUNK_WIRE_MAX (BRAIN_SYNC_CHUNK_BYTES + \
                                      BRAIN_SYNC_CHUNK_BYTES / 1000u + 1024u)

/* The brain versions in the cache, for the announce. Read again after a
 * sync writes a new version. */
static BotHostLinkBrain cacheBrains[BOT_HOST_LINK_MAX_BRAINS];
static int              cacheBrainCount;
static bool             cacheListDirty = true;

/* The CTRL_BOT_HOST_SYNC_CAPS bits this host sends. */
static uint8_t hostSyncCaps(const HostServer *sv) {
    uint8_t caps = BRAIN_PACK_CAP_PACKED;
    if (svOfficialOnly(sv)) caps |= BRAIN_PACK_CAP_OFFICIAL_ONLY;
    if (HOST_ALLOW_FULL_MAP) caps |= BRAIN_PACK_CAP_FULL_MAP;
    return caps;
}

static void syncSendProgress(HostServer *sv) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_SYNC;
    evt.u.botHostSync.gen = sv->sync.gen;
    evt.u.botHostSync.done = sv->sync.done;
    evt.u.botHostSync.total = sv->sync.total;
    evt.u.botHostSync.ready = sv->sync.ready ? 1 : 0;
    ctlSendEvent(sv, &evt);
}

static void syncRequestFile(HostServer *sv, uint32_t id) {
    ControlEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_BOT_HOST_FILE_REQ;
    evt.u.botHostFileReq.gen = sv->sync.gen;
    evt.u.botHostFileReq.brain = (uint8_t)(id >> 16);
    evt.u.botHostFileReq.file = (uint16_t)(id & 0xffffu);
    ctlSendEvent(sv, &evt);
}

/* Ask for files until BOT_HOST_SYNC_REQ_WINDOW are on the way. */
static void syncRequestMore(HostServer *sv) {
    HostSync *hs = &sv->sync;
    while (hs->nextReq < hs->needCount &&
           hs->nextReq - hs->gotCount < BOT_HOST_SYNC_REQ_WINDOW) {
        syncRequestFile(sv, hs->need[hs->nextReq++]);
    }
}

static void syncDropFile(HostSync *hs) {
    free(hs->fileBuf);
    hs->fileBuf = NULL;
    hs->fileActive = false;
    hs->fileGot = 0;
}

/* A file came in damaged or could not be written: forget its bytes and ask
 * for it again, a few times a manifest at most. After that the host stays
 * not ready for this server, which runs its bots in-process. */
#define BOT_HOST_SYNC_MAX_RETRIES 3
static void syncRetryFile(HostServer *sv, uint32_t id) {
    HostSync *hs = &sv->sync;
    hs->done -= hs->fileGot;
    syncDropFile(hs);
    if (hs->retries >= BOT_HOST_SYNC_MAX_RETRIES) {
        if (hs->retries == BOT_HOST_SYNC_MAX_RETRIES) {
            hs->retries++;   /* the files still on the way are ignored */
            BRAIN_WARN("[bothost] too many bad brain files from %s; "
                       "this host waits for its next brain file list",
                       sv->label);
        }
        return;
    }
    hs->retries++;
    syncRequestFile(sv, id);
}

static void syncDropReaders(HostSync *hs) {
    int b;
    for (b = 0; b < BRAIN_SYNC_MAX_BRAINS; b++) {
        brainPackReaderFree(hs->readers[b]);
        hs->readers[b] = NULL;
    }
    hs->packPending = 0;
}

/* Forget release mode's brain pick (a new manifest, or none). */
static void syncClearRelease(HostSync *hs) {
    hs->release = false;
    hs->brainStatus = BOT_HOST_BRAIN_NOTE_SAME;
    hs->runBrain[0] = '\0';
    hs->installedCount = 0;
}

/* Forget the manifest and any transfer under way (connection lost). */
static void syncReset(HostSync *hs) {
    free(hs->heldBuf);
    hs->heldBuf = NULL;
    hs->heldLen = hs->heldGen = 0;
    hs->manTaken = false;
    free(hs->lastBuf);
    hs->lastBuf = NULL;
    hs->lastLen = hs->lastGen = 0;
    hs->pending = false;
    hs->installOnly = false;
    hs->refused = false;
    syncClearRelease(hs);
    syncDropReaders(hs);
    hs->packMode = false;
    memset(hs->inPlace, 0, sizeof(hs->inPlace));
    memset(hs->staged, 0, sizeof(hs->staged));
    if (hs->bulk.state == BULK_RECV_BODY) free(hs->bulk.dst);
    bulkReceiverInit(&hs->bulk);
    syncDropFile(hs);
    brainSyncFree(&hs->man);
    free(hs->need);
    hs->need = NULL;
    hs->needCount = hs->nextReq = hs->gotCount = 0;
    hs->haveManifest = false;
    hs->ready = false;
    hs->gen = 0;
    hs->done = hs->total = 0;
}

/* The session folder of the Bot Host inside a client: the brain files it
 * receives from its server live there only while it is connected
 * (brain_pack.h). Made when the first file list comes. */
static BrainSession embedSession = { "", -1 };

static void syncSessionEnd(void) {
    if (!HOST_EMBED || embedSession.dir[0] == '\0') return;
    if (!brainSessionEnd(optCacheDir, &embedSession)) {
        BRAIN_WARN("[bothost] the brain session folder could not be "
                   "removed; the next start tries again");
    }
}

/* Where received brain files go: the per-version cache, or for the Bot
 * Host inside a client its session folder. False when it cannot be made. */
static bool syncRootFor(char *out, size_t sz) {
    if (!HOST_EMBED) {
        SDL_strlcpy(out, optCacheDir, sz);
        return true;
    }
    if (embedSession.dir[0] == '\0' &&
        !brainSessionCreate(optCacheDir, &embedSession)) {
        return false;
    }
    SDL_strlcpy(out, embedSession.dir, sz);
    return true;
}

#ifdef __APPLE__
/* The folder that holds this program, with a '/' at its end, from the
 * system's own record of the program's path. False when it is not known
 * or does not fit. */
static bool syncProgramDir(char *out, size_t sz) {
    char raw[PATH_MAX], real[PATH_MAX];
    uint32_t rawSz = (uint32_t)sizeof(raw);
    char *cut;
    if (_NSGetExecutablePath(raw, &rawSz) != 0) return false;
    if (realpath(raw, real) == NULL) return false;
    cut = strrchr(real, '/');
    if (cut == NULL) return false;
    cut[1] = '\0';
    if (strlen(real) >= sz) return false;
    SDL_strlcpy(out, real, sz);
    return true;
}
#endif

/* The host's own brain folder, the release brains next to its program: a
 * source of files only, never written. WINBOLO_BOTHOST_INSTALL_DIR names
 * another one ("none": no install). "" when there is none. */
static void syncInstallRoot(char *out, size_t sz) {
    const char *env = SDL_getenv("WINBOLO_BOTHOST_INSTALL_DIR");
    const char *base;
    static const char *const names[] = {
        "Brains", "brains",
#ifdef __APPLE__
        /* In an application bundle the brains are in Contents/Resources,
         * beside the program's Contents/MacOS (syncProgramDir). */
        "../Resources/Brains",
#endif
    };
    int i;
    out[0] = '\0';
    if (env != NULL && env[0] != '\0') {
        if (SDL_strcasecmp(env, "none") != 0) SDL_strlcpy(out, env, sz);
        return;
    }
    base = SDL_GetBasePath();
#ifdef __APPLE__
    {
        /* In an application bundle, inside the child's sandbox,
         * SDL_GetBasePath gives nothing: the host then found no brain
         * folder and a player's computer ran no bot. */
        static char own[PATH_MAX + 2];
        if (base == NULL && syncProgramDir(own, sizeof(own))) base = own;
    }
#endif
    if (base == NULL) return;
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
        SDL_PathInfo pi;
        char dir[600];
        SDL_snprintf(dir, sizeof(dir), "%s%s", base, names[i]);
        if (SDL_GetPathInfo(dir, &pi) && pi.type == SDL_PATHTYPE_DIRECTORY) {
            SDL_strlcpy(out, dir, sz);
            return;
        }
    }
}

/* The init.lua a seat of brain br runs: in the install when the brain runs
 * in place, else in the received files' folder. */
static bool syncBrainInitPath(const HostSync *hs, const BrainSyncBrain *br,
                              char *out, size_t sz) {
    ptrdiff_t b = br - hs->man.brains;
    if (b >= 0 && b < hs->man.brainCount && hs->inPlace[b]) {
        return (size_t)SDL_snprintf(out, sz, "%s/%s/init.lua", hs->installRoot,
                                    br->name) < sz;
    }
    return brainSyncCacheFile(out, sz, hs->root, br->name, br->version,
                              "init.lua");
}

#ifdef WINBOLO_BOTHOST_EMBED
static int embedCapacityFor(const HostServer *sv, int *lessOut);
#else
/* Only the Bot Host inside a client asks the brain (HOST_EMBED is 0). */
static int embedCapacityFor(const HostServer *sv, int *lessOut) {
    (void)sv;
    *lessOut = 0;
    return optSlots;
}
#endif

/* The slots this computer offers: the server's bot brain's own answer for
 * this machine, once its files are here. It is set before the ready
 * report, so the server never places more. Not while the player has set
 * Max bots 0 on this computer, nor while the host may run none of the
 * server's bots: the brain's code does not run then. */
static void syncCapacityIfOwed(HostServer *sv) {
    HostSync *hs = &sv->sync;
    int cap, less = 0;
    if (!HOST_EMBED || embedSlotsFixed != 0 || !hs->ready) return;
    if (embedCapacityGen == hs->gen) return;
    if (hostWithheld() || syncOffersNone(hs)) return;
    cap = embedCapacityFor(sv, &less);
    embedCapacityGen = hs->gen;
    optSlotsLess = less > cap ? less : 0;
    if (cap != optSlots) {
        HOST_EVENT("[bothost] Bot Host \"%s\": brain \"%s\" can run %d "
                   "bots on this computer; slots %d -> %d", optName,
                   embedBrain, cap, optSlots, cap);
        optSlots = cap;
    }
}

static bool syncNeeds(const HostSync *hs, uint32_t id);

/* A file of brain b was missing or wrong in its version folder after the
 * stage moved in: ask the server for it again, as for a damaged file.
 * False when this manifest has had its retries. */
static bool syncAskAgain(HostServer *sv, int b, int file) {
    HostSync *hs = &sv->sync;
    const BrainSyncFile *f = &hs->man.brains[b].files[file];
    uint32_t id = ((uint32_t)b << 16) | (uint32_t)file;
    if (hs->retries >= BOT_HOST_SYNC_MAX_RETRIES) return false;
    hs->retries++;
    if (syncNeeds(hs, id)) {
        /* Asked for and written before: it counts as not come. */
        if (brainPackBitGet(hs->packGot[b], file)) {
            hs->packGot[b][file >> 3] &= (uint8_t)~(1u << (file & 7));
            hs->gotCount--;
            hs->done -= f->size;
        }
        syncRequestFile(sv, id);
    } else {
        /* Held or copied in when the list came: now it is downloaded. need
         * has room for every file of the list, and id is not in it. */
        hs->need[hs->needCount++] = id;
        hs->total += f->size;
        syncRequestMore(sv);
    }
    return true;
}

static void syncFinishIfDone(HostServer *sv) {
    HostSync *hs = &sv->sync;
    int b, bad;
    if (hs->ready || hs->gotCount < hs->needCount) return;
    if (hs->packPending > 0) return;
    for (b = 0; b < hs->man.brainCount; b++) {
        if (!hs->staged[b]) continue;
        /* This also checks each file of the brain in its version folder:
         * each is read and hashed here, for each brain that had files
         * staged. */
        if (!brainSyncCommitStage(hs->root, &hs->man.brains[b],
                                  serverIndex(sv), hs->man.haveSha, &bad)) {
            if (bad >= 0) {
                BRAIN_WARN("[bothost] brain file \"%s/%s\" is missing or "
                           "wrong after the move into place%s",
                           hs->man.brains[b].name,
                           hs->man.brains[b].files[bad].path,
                           hs->retries < BOT_HOST_SYNC_MAX_RETRIES
                               ? "; it is asked for again" : "");
                hs->staged[b] = false;
                if (syncAskAgain(sv, b, bad)) {
                    syncSendProgress(sv);
                    return;
                }
                BRAIN_WARN("[bothost] the files of brain \"%s\" are not "
                           "all in place after %d files were asked for "
                           "again; this host waits for its next brain "
                           "file list (sent again when it connects "
                           "again)", hs->man.brains[b].name,
                           BOT_HOST_SYNC_MAX_RETRIES);
                return;
            }
            BRAIN_WARN("[bothost] the files of brain \"%s\" could not be "
                       "moved into place; this host waits for its next "
                       "brain file list (sent again when it connects "
                       "again)", hs->man.brains[b].name);
            return;
        }
        hs->staged[b] = false;
    }
    hs->ready = true;
    cacheListDirty = true;
    if (hs->packMode) {
        BRAIN_EVENT("[bothost] brain files from %s ready (generation %u): "
                    "%u bytes of files, %u bytes on the wire, %d from "
                    "the install, %d from the cache, %d received, in %u "
                    "ms",
                    sv->label, (unsigned)hs->gen, (unsigned)hs->done,
                    (unsigned)hs->packWire, hs->fromInstall, hs->fromCache,
                    hs->needCount, (unsigned)(nowMs() - hs->syncStartMs));
    } else {
        BRAIN_EVENT("[bothost] brain files from %s ready (generation %u): "
                    "%u bytes downloaded (%u bytes on the wire) in %u "
                    "ms",
                    sv->label, (unsigned)hs->gen, (unsigned)hs->done,
                    (unsigned)hs->packWire,
                    (unsigned)(nowMs() - hs->syncStartMs));
    }
    syncCapacityIfOwed(sv);
    syncSendProgress(sv);
}

/* The stage folder tags (server places) of the other packed transfers
 * that are under way now: their stage folders are not removed as
 * leftovers. */
static uint32_t syncLiveStageTags(const HostServer *sv) {
    uint32_t tags = 0;
    int i;
    for (i = 0; i < serverCount && i < BRAIN_SYNC_STAGE_TAGS; i++) {
        const HostSync *o = &servers[i].sync;
        if (&servers[i] == sv) continue;
        if (o->haveManifest && o->packMode && !o->ready) tags |= 1u << i;
    }
    return tags;
}

/* Take a new manifest m (its brains and files become hs->man) and start
 * its download, as the host always did. */
static void syncProcessManifest(HostServer *sv, BrainSyncManifest m,
                                uint32_t gen) {
    HostSync *hs = &sv->sync;
    BrainSyncPlan plan;
    int b;

    syncDropFile(hs);
    brainSyncFree(&hs->man);
    free(hs->need);
    hs->need = NULL;
    hs->installOnly = false;
    hs->refused = false;
    syncClearRelease(hs);
    hs->man = m;
    hs->gen = gen;
    hs->haveManifest = true;
    hs->ready = false;
    hs->nextReq = hs->gotCount = 0;
    hs->needCount = 0;
    hs->done = 0;
    hs->total = 0;
    hs->syncStartMs = nowMs();
    hs->retries = 0;
    syncDropReaders(hs);
    hs->packWire = 0;
    hs->packMode = hs->man.haveSha;
    hs->fromInstall = hs->fromCache = 0;
    memset(hs->inPlace, 0, sizeof(hs->inPlace));
    memset(hs->staged, 0, sizeof(hs->staged));
    memset(&plan, 0, sizeof(plan));
    if (!syncRootFor(hs->root, sizeof(hs->root))) {
        BRAIN_WARN("[bothost] cannot make a brain session folder under "
                   "\"%s\"", optCacheDir);
        return;
    }
    if (hs->packMode) {
        syncInstallRoot(hs->installRoot, sizeof(hs->installRoot));
        if (!brainSyncPlanPacked(&hs->man, hs->root,
                                 hs->installRoot[0] != '\0' ? hs->installRoot
                                                            : NULL,
                                 serverIndex(sv), syncLiveStageTags(sv),
                                 &plan)) {
            BRAIN_WARN("[bothost] cannot check the brain cache at "
                       "\"%s\"", hs->root);
            free(plan.need);
            return;
        }
    } else if (!brainSyncPlanCache(&hs->man, hs->root, &plan)) {
        BRAIN_WARN("[bothost] cannot check the brain cache at \"%s\"",
                   hs->root);
        free(plan.need);
        return;
    }
    hs->need = plan.need;
    hs->needCount = plan.needCount;
    hs->total = plan.needBytes;
    /* No file of this list is written yet (syncOnChunk and syncPackFile
     * mark each one they write). */
    memset(hs->packGot, 0, sizeof(hs->packGot));
    BRAIN_EVENT("[bothost] brain file list from %s, generation %u (%s): "
                "%d brains; %d files held, %d copied from another "
                "version, %d from the install, %d to download (%u "
                "bytes)",
                sv->label, (unsigned)gen,
                hs->packMode ? "packed" : "one by one", hs->man.brainCount, plan.haveCount, plan.copyCount,
                plan.installCount, plan.needCount, (unsigned)plan.needBytes);
    if (hs->packMode) {
        hs->fromInstall = plan.installCount;
        hs->fromCache = plan.haveCount + plan.copyCount;
        for (b = 0; b < hs->man.brainCount; b++) {
            const BrainSyncBrain *br = &hs->man.brains[b];
            ControlEvent evt;
            hs->inPlace[b] = plan.inPlace[b];
            hs->staged[b] = plan.staged[b];
            brainPackBitsFromPlan(&plan, b, hs->packBits[b]);
            memset(hs->packGot[b], 0, sizeof(hs->packGot[b]));
            hs->packSeq[b] = 0;
            if (brainPackBitCount(hs->packBits[b], br->fileCount) > 0) {
                hs->readers[b] = brainPackReaderNew(br, (uint8_t)b,
                                                    hs->packBits[b]);
                if (hs->readers[b] != NULL) hs->packPending++;
            }
            memset(&evt, 0, sizeof(evt));
            evt.type = CTRL_BOT_HOST_PACK_REQ;
            evt.u.botHostPackReq.gen = gen;
            evt.u.botHostPackReq.brain = (uint8_t)b;
            evt.u.botHostPackReq.fileCount = (uint16_t)br->fileCount;
            evt.u.botHostPackReq.fromInstall = (uint16_t)plan.installOf[b];
            evt.u.botHostPackReq.fromCache = (uint16_t)plan.cacheOf[b];
            /* A reader that could not be made: an empty bitmap, and the
             * files come one at a time below. */
            if (hs->readers[b] != NULL) {
                memcpy(evt.u.botHostPackReq.bits, hs->packBits[b],
                       sizeof(evt.u.botHostPackReq.bits));
            }
            ctlSendEvent(sv, &evt);
        }
        /* Every file is asked for in the streams; one that fails is asked
         * for again the old way once every stream has ended. */
        hs->nextReq = hs->needCount;
        if (hs->packPending == 0) {
            hs->nextReq = 0;
        }
        /* Nothing to keep: the brains run from the install. */
        if (HOST_EMBED && hs->needCount == 0) {
            bool anyStaged = false;
            for (b = 0; b < hs->man.brainCount; b++) {
                if (hs->staged[b] || !hs->inPlace[b]) anyStaged = true;
            }
            if (!anyStaged) syncSessionEnd();
        }
    }
    for (b = 0; b < hs->man.brainCount; b++) {
        char hex[17];
        brainSyncVersionHex(hs->man.brains[b].version, hex);
        BRAIN_EVENT("[bothost]   brain \"%s\" version %s",
                    hs->man.brains[b].name, hex);
    }
    if (plan.copyCount > 0) cacheListDirty = true;
    syncSendProgress(sv);
    if (hs->needCount == 0) {
        syncFinishIfDone(sv);
        return;
    }
    syncRequestMore(sv);
}

/* Forget the current manifest and its transfer, but not the bulk
 * receiver (this may run inside its callback). */
static void syncDropManifest(HostServer *sv) {
    HostSync *hs = &sv->sync;
    syncDropReaders(hs);
    syncDropFile(hs);
    brainSyncFree(&hs->man);
    free(hs->need);
    hs->need = NULL;
    hs->needCount = hs->nextReq = hs->gotCount = 0;
    hs->haveManifest = false;
    hs->ready = false;
    hs->installOnly = false;
    hs->refused = false;
    syncClearRelease(hs);
    hs->done = hs->total = 0;
    memset(hs->inPlace, 0, sizeof(hs->inPlace));
    memset(hs->staged, 0, sizeof(hs->staged));
}

/* True when brain name in the install folder root is, file for file, the
 * one this build shipped (brainShippedTable). Else one line names the file
 * and the brain is not run here. A build without the table (not
 * official-only) takes any. */
static bool syncShippedSame(const char *root, const char *name) {
#if HOST_SHIPPED_TABLE
    char file[BRAIN_SYNC_PATH_MAX];
    BrainSyncShippedResult r = brainSyncShippedCheck(
        brainShippedTable, brainShippedCount, root, name, file, sizeof(file));
    if (r == BRAIN_SYNC_SHIPPED_OK) return true;
    if (file[0] != '\0') {
        HOST_WARN("[bothost] Bot Host \"%s\": brain \"%s\" is not run: "
                  "file \"%s\" is %s; this client runs only the brain "
                  "files it shipped with", optName, name, file,
                  brainSyncShippedResultText(r));
    } else {
        HOST_WARN("[bothost] Bot Host \"%s\": brain \"%s\" is not run: "
                  "the brain is %s; this client runs only the brain files "
                  "it shipped with", optName, name,
                  brainSyncShippedResultText(r));
    }
    return false;
#else
    (void)root;
    (void)name;
    return true;
#endif
}

/* The folder names of the install, for syncScanInstalled. */
typedef struct {
    char names[BOT_HOST_INSTALLED_MAX * 4][BOT_HOST_BRAIN_NAME_LEN];
    int  count;
} SyncDirNames;

static SDL_EnumerationResult SDLCALL syncCollectName(void *userdata,
                                                     const char *dirname,
                                                     const char *fname) {
    SyncDirNames *dn = (SyncDirNames *)userdata;
    (void)dirname;
    if (dn->count >= (int)(sizeof(dn->names) / sizeof(dn->names[0]))) {
        return SDL_ENUM_SUCCESS;
    }
    if (strlen(fname) >= BOT_HOST_BRAIN_NAME_LEN) return SDL_ENUM_CONTINUE;
    SDL_strlcpy(dn->names[dn->count++], fname, BOT_HOST_BRAIN_NAME_LEN);
    return SDL_ENUM_CONTINUE;
}

static int syncNameCompare(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

/* Release mode: list the brains of the install this host may run, each a
 * folder with its init.lua. An official-only client takes only the ones
 * it shipped, file for file. */
static void syncScanInstalled(HostSync *hs) {
    SyncDirNames *dn;
    int i;
    hs->installedCount = 0;
    if (hs->installRoot[0] == '\0') return;
    dn = (SyncDirNames *)calloc(1, sizeof(*dn));
    if (dn == NULL) return;
    (void)SDL_EnumerateDirectory(hs->installRoot, syncCollectName, dn);
    qsort(dn->names, (size_t)dn->count, sizeof(dn->names[0]), syncNameCompare);
    for (i = 0; i < dn->count && hs->installedCount < BOT_HOST_INSTALLED_MAX;
         i++) {
        char init[700];
        SDL_PathInfo pi;
        if (!brainSyncNameSafe(dn->names[i])) continue;
        SDL_snprintf(init, sizeof(init), "%s/%s/init.lua", hs->installRoot,
                     dn->names[i]);
        if (!SDL_GetPathInfo(init, &pi) || pi.type != SDL_PATHTYPE_FILE) {
            continue;
        }
        if (HOST_OFFICIAL_ONLY &&
            !syncShippedSame(hs->installRoot, dn->names[i])) {
            continue;
        }
        SDL_strlcpy(hs->installed[hs->installedCount++], dn->names[i],
                    BOT_HOST_BRAIN_NAME_LEN);
    }
    free(dn);
}

/* Release mode: the brain this host runs for a bot of brain name, and its
 * BOT_HOST_BRAIN_NOTE_* (botHostReleaseBrainPick). */
static int syncReleasePick(const HostSync *hs, const char *name, char *run,
                           size_t runSz) {
    const char *list[BOT_HOST_INSTALLED_MAX];
    int i, b = syncBrainIndex(hs, name);
    for (i = 0; i < hs->installedCount; i++) list[i] = hs->installed[i];
    return botHostReleaseBrainPick(name, b >= 0 && hs->inPlace[b], list,
                                   hs->installedCount, run, runSz);
}

/* The server's brain, as far as this host knows it: the ticket's brain on a
 * player's computer, else the first brain of the list. */
static const char *syncServerBrain(const HostSync *hs) {
    if (embedBrain[0] != '\0') return embedBrain;
    if (hs->haveManifest && hs->man.brainCount > 0) {
        return hs->man.brains[0].name;
    }
    return "";
}

/* Tell the server, for each brain of its list, which brain this host runs
 * for it, and why. The server knows which one is its default brain; this
 * host may not. */
static void syncSendBrainNotes(HostServer *sv) {
    const HostSync *hs = &sv->sync;
    int b;
    for (b = 0; b < hs->man.brainCount; b++) {
        ControlEvent evt;
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_BOT_HOST_BRAIN_NOTE;
        evt.u.botHostBrainNote.idx = (uint8_t)BOT_HOST_BRAIN_NOTE_IDX_SELF;
        evt.u.botHostBrainNote.serverBrain = (uint8_t)b;
        evt.u.botHostBrainNote.gen = hs->gen;
        evt.u.botHostBrainNote.status = (uint8_t)syncReleasePick(
            hs, hs->man.brains[b].name, evt.u.botHostBrainNote.brain,
            sizeof(evt.u.botHostBrainNote.brain));
        ctlSendEvent(sv, &evt);
    }
}

/* The init.lua of brain name in the install. */
static bool syncInstallInitPath(const HostSync *hs, const char *name,
                                char *out, size_t sz) {
    if (hs->installRoot[0] == '\0' || name == NULL || name[0] == '\0') {
        return false;
    }
    return (size_t)SDL_snprintf(out, sz, "%s/%s/init.lua", hs->installRoot,
                                name) < sz;
}

/* A manifest of the official brains only (the server's -bothost-code
 * official, or svOfficialOnly): no file is asked for. Each brain runs
 * from the install when the install holds it file for file (SHA-256); in
 * release mode the install's own brain may run in its place, else it does
 * not run. A v1 list (no SHA-256) or a debug-mode one (a debug brain
 * writes into its own folder) is refused: no bot runs here for it. */
static void syncInstallOnlyManifest(HostServer *sv, BrainSyncManifest m,
                                    uint32_t gen) {
    HostSync *hs = &sv->sync;
    int b, held = 0;

    syncDropManifest(sv);
    hs->man = m;
    hs->gen = gen;
    hs->haveManifest = true;
    hs->installOnly = true;
    hs->packMode = true;
    hs->syncStartMs = nowMs();
    hs->retries = 0;
    hs->packWire = 0;
    hs->fromInstall = hs->fromCache = 0;
    /* No server byte is written in this mode: no folder to write into. */
    hs->root[0] = '\0';
    if (!m.haveSha || m.debugMode) {
        /* Refused: nothing of this manifest is taken, not even the files a
         * server sends unasked (syncTakesData). */
        hs->refused = true;
        hs->packMode = false;
        HOST_WARN("[bothost] Bot Host \"%s\": the brain file list from %s "
                  "is %s; this host runs only the brains of its own install, "
                  "so it runs no bot for this server", optName, sv->label,
                  !m.haveSha ? "the old form (no SHA-256)"
                             : "for a -brain-debug server");
        syncSendProgress(sv);
        return;
    }
    syncInstallRoot(hs->installRoot, sizeof(hs->installRoot));
    if (hs->installRoot[0] == '\0') {
        /* Without this line "not the same as this install" below reads as
         * a changed file, when no folder was looked at. */
        const char *base = SDL_GetBasePath();
        BRAIN_WARN("[bothost] no Brains folder found from \"%s\": this "
                   "host has no install to run brains from",
                   base != NULL ? base : "(no base path)");
    }
    for (b = 0; b < hs->man.brainCount; b++) {
        const BrainSyncBrain *br = &hs->man.brains[b];
        ControlEvent evt;
        hostProgressNote();
        hs->inPlace[b] = hs->installRoot[0] != '\0' &&
                         brainSyncInstallMatches(hs->installRoot, br) &&
                         (!HOST_OFFICIAL_ONLY ||
                          syncShippedSame(hs->installRoot, br->name));
        if (hs->inPlace[b]) {
            held++;
            hs->fromInstall += br->fileCount;
        }
        /* No file is asked for: an empty bitmap. Every file from the
         * install tells the server this brain runs here. */
        memset(&evt, 0, sizeof(evt));
        evt.type = CTRL_BOT_HOST_PACK_REQ;
        evt.u.botHostPackReq.gen = gen;
        evt.u.botHostPackReq.brain = (uint8_t)b;
        evt.u.botHostPackReq.fileCount = (uint16_t)br->fileCount;
        evt.u.botHostPackReq.fromInstall =
            hs->inPlace[b] ? (uint16_t)br->fileCount : 0;
        ctlSendEvent(sv, &evt);
        BRAIN_EVENT("[bothost]   brain \"%s\": %s", br->name,
                    hs->inPlace[b]
                        ? "the same as this install; it runs from there"
                        : "not the same as this install");
    }
    HOST_EVENT("[bothost] Bot Host \"%s\": official brains only; %d of the "
               "%d brains of %s (generation %u) are the same as this install; "
               "no file is downloaded", optName, held, hs->man.brainCount,
               sv->label, (unsigned)gen);
    /* Release mode: the server sends no code, so a brain that differs runs
     * as this install's own copy, and a brain not installed runs as the
     * default installed brain. The server's own child runs only a brain
     * that matches file for file: it is on the server's computer, with the
     * server's brains. So does an official-only client on a server with
     * custom code. */
    if (hs->man.noCode && !(HOST_EMBED && embedDsChild)) {
        const char *want = syncServerBrain(hs);
        hs->release = true;
        syncScanInstalled(hs);
        hs->brainStatus = (uint8_t)syncReleasePick(hs, want, hs->runBrain,
                                                   sizeof(hs->runBrain));
        switch (hs->brainStatus) {
        case BOT_HOST_BRAIN_NOTE_DIFFERS:
            HOST_EVENT("[bothost] Bot Host \"%s\": brain \"%s\" differs from "
                       "the server's; this host runs its installed copy",
                       optName, hs->runBrain);
            break;
        case BOT_HOST_BRAIN_NOTE_MISSING:
            HOST_EVENT("[bothost] Bot Host \"%s\": brain \"%s\" is not "
                       "installed; this host runs its installed \"%s\"",
                       optName, want, hs->runBrain);
            break;
        case BOT_HOST_BRAIN_NOTE_NONE:
            HOST_WARN("[bothost] Bot Host \"%s\": no brain is installed; "
                      "this host runs no bot", optName);
            break;
        default:
            break;
        }
        syncSendBrainNotes(sv);
    }
    syncFinishIfDone(sv);
}

#ifdef WINBOLO_BOTHOST_EMBED
/* True when running manifest m means running code that is not the
 * install's: a v1 list, or a brain whose files differ from the install. */
static bool syncNeedsConsent(const BrainSyncManifest *m) {
    char root[600];
    int b;
    if (!m->haveSha) return true;
    syncInstallRoot(root, sizeof(root));
    if (root[0] == '\0') return m->brainCount > 0;
    for (b = 0; b < m->brainCount; b++) {
        hostProgressNote();
        if (!brainSyncInstallMatches(root, &m->brains[b])) return true;
    }
    return false;
}
#endif

/* Keep manifest m waiting (why: SYNC_PEND_*): no file is asked for and no
 * brain code runs; the host offers 0 slots (syncOffersNone). */
static void syncPend(HostServer *sv, BrainSyncManifest *m, uint32_t gen,
                     int why) {
    HostSync *hs = &sv->sync;
    syncDropManifest(sv);
    brainSyncFree(m);
    hs->gen = gen;
    hs->pending = true;
    hs->pendWhy = why;
    syncSendProgress(sv);
}

static void syncOnManifest(HostServer *sv, const uint8_t *buf, uint32_t len,
                           uint32_t gen) {
    HostSync *hs = &sv->sync;
    BrainSyncManifest m;

    if (buf != hs->lastBuf) {
        /* From the server (not the kept copy of a list that waited for the
         * player). Too soon after the last one: only the newest is kept,
         * and syncServiceHeld takes it when the time is up. */
        if (botHostManifestMustWait(hs->manTaken, hs->manTakenMs, nowMs())) {
            uint8_t *copy = (uint8_t *)malloc(len > 0 ? len : 1);
            if (copy != NULL) memcpy(copy, buf, len);
            free(hs->heldBuf);
            hs->heldBuf = copy;
            hs->heldLen = copy != NULL ? len : 0;
            hs->heldGen = gen;
            return;
        }
        hs->manTaken = true;
        hs->manTakenMs = nowMs();
    }
    if (!brainSyncManifestDecode(buf, len, &m)) {
        BRAIN_WARN("[bothost] the brain file list from %s is damaged; "
                   "ignored", sv->label);
        return;
    }
    if (HOST_EMBED && buf != hs->lastBuf) {
        /* Kept, so it can wait for the player. */
        uint8_t *copy = (uint8_t *)malloc(len > 0 ? len : 1);
        if (copy != NULL) memcpy(copy, buf, len);
        free(hs->lastBuf);
        hs->lastBuf = copy;
        hs->lastLen = copy != NULL ? len : 0;
        hs->lastGen = gen;
    }
    hs->pending = false;
    hs->pendWhy = 0;
    if (svOfficialOnly(sv) || m.noCode) {
        syncInstallOnlyManifest(sv, m, gen);
        return;
    }
    if (HOST_EMBED && hostWithheld()) {
        /* Bots are off on this computer: nothing is downloaded. */
        HOST_EVENT("[bothost] Bot Host \"%s\": bots are off on this "
                   "computer; the brain files of %s are not downloaded",
                   optName, sv->label);
        syncPend(sv, &m, gen, SYNC_PEND_WITHHELD);
        return;
    }
#ifdef WINBOLO_BOTHOST_EMBED
    if (syncNeedsConsent(&m)) {
        int c = SDL_GetAtomicInt(&embedConsent);
        if (c != BOT_HOST_EMBED_CONSENT_YES) {
            if (c == BOT_HOST_EMBED_CONSENT_NONE) {
                SDL_SetAtomicInt(&embedConsent, BOT_HOST_EMBED_CONSENT_ASKING);
                HOST_EVENT("[bothost] Bot Host \"%s\": %s wants to send its "
                           "own bot code; the player is asked first", optName,
                           sv->label);
            }
            syncPend(sv, &m, gen, SYNC_PEND_CONSENT);
            return;
        }
    }
#endif
    syncProcessManifest(sv, m, gen);
}

/* A list that came too soon after the last one is taken when the time is
 * up. */
static void syncServiceHeld(HostServer *sv) {
    HostSync *hs = &sv->sync;
    uint8_t *buf;
    uint32_t len, gen;
    if (hs->heldBuf == NULL ||
        botHostManifestMustWait(hs->manTaken, hs->manTakenMs, nowMs())) {
        return;
    }
    buf = hs->heldBuf;
    len = hs->heldLen;
    gen = hs->heldGen;
    hs->heldBuf = NULL;
    hs->heldLen = hs->heldGen = 0;
    syncOnManifest(sv, buf, len, gen);
    free(buf);
}

/* The Bot Host inside a client: a manifest that waits goes on once its
 * reason is gone, and a download stops when the player turns bots off. */
static void syncServicePending(HostServer *sv) {
#ifdef WINBOLO_BOTHOST_EMBED
    HostSync *hs = &sv->sync;
    if (hs->pending && hs->lastBuf != NULL) {
        bool go = false;
        if (hs->pendWhy == SYNC_PEND_WITHHELD) go = !hostWithheld();
        if (hs->pendWhy == SYNC_PEND_CONSENT) {
            go = !hostWithheld() && SDL_GetAtomicInt(&embedConsent) ==
                                        BOT_HOST_EMBED_CONSENT_YES;
        }
        if (go) {
            syncOnManifest(sv, hs->lastBuf, hs->lastLen, hs->lastGen);
        }
        return;
    }
    if (hostWithheld() && hs->haveManifest && !hs->ready &&
        !hs->installOnly && hs->lastBuf != NULL) {
        ControlEvent caps;
        HOST_EVENT("[bothost] Bot Host \"%s\": bots are off on this "
                   "computer; the brain file download from %s stops",
                   optName, sv->label);
        syncDropManifest(sv);
        hs->pending = true;
        hs->pendWhy = SYNC_PEND_WITHHELD;
        memset(&caps, 0, sizeof(caps));
        caps.type = CTRL_BOT_HOST_SYNC_CAPS;
        caps.u.botHostSyncCaps.caps =
            (uint8_t)(hostSyncCaps(sv) | BRAIN_PACK_CAP_RESET);
        ctlSendEvent(sv, &caps);
        syncSendProgress(sv);
    }
#else
    (void)sv;
#endif
}

/* Parse "<brain>/<file>/<offset>". */
static bool syncParseChunkPath(const char *p, uint32_t *bi, uint32_t *fi,
                               uint32_t *off) {
    unsigned long v[3];
    int i;
    for (i = 0; i < 3; i++) {
        char *end = NULL;
        if (*p < '0' || *p > '9') return false;
        v[i] = strtoul(p, &end, 10);
        if (end == p) return false;
        p = end;
        if (i < 2) {
            if (*p != '/') return false;
            p++;
        }
    }
    if (*p != '\0') return false;
    *bi = (uint32_t)v[0];
    *fi = (uint32_t)v[1];
    *off = (uint32_t)v[2];
    return true;
}

/* True when the host may take brain file data of kind
 * (BOT_HOST_SYNC_DATA_*) for generation gen from sv: never on a host that
 * runs only its install's brains (HOST_OFFICIAL_ONLY, a pool server with
 * --pool-code official, or an install-only or refused manifest). Checked
 * before a piece is taken in and again before it is written. */
static bool syncTakesData(const HostServer *sv, int kind, uint32_t gen) {
    const HostSync *hs = &sv->sync;
    BotHostSyncTake t;
    t.officialOnly = svOfficialOnly(sv);
    t.installOnly = hs->installOnly;
    t.refused = hs->refused;
    t.haveManifest = hs->haveManifest;
    t.ready = hs->ready;
    t.packMode = hs->packMode;
    t.gen = hs->gen;
    return botHostSyncTakesData(&t, kind, gen);
}

/* id is one of the files this host asked for. */
static bool syncNeeds(const HostSync *hs, uint32_t id) {
    int i;
    for (i = 0; i < hs->needCount; i++) {
        if (hs->need[i] == id) return true;
    }
    return false;
}

static void syncOnChunk(HostServer *sv, const BulkStreamHeader *h,
                        const uint8_t *buf) {
    HostSync *hs = &sv->sync;
    const BrainSyncBrain *br;
    const BrainSyncFile *f;
    uint32_t bi, fi, off, id;
    int64_t n;
    char path[1024];

    if (!syncTakesData(sv, BOT_HOST_SYNC_DATA_CHUNK, h->gen)) return;
    if (hs->retries > BOT_HOST_SYNC_MAX_RETRIES) return;
    if (!syncParseChunkPath(h->path, &bi, &fi, &off)) return;
    if (bi >= (uint32_t)hs->man.brainCount) return;
    br = &hs->man.brains[bi];
    if (fi >= (uint32_t)br->fileCount) return;
    f = &br->files[fi];
    id = (bi << 16) | fi;
    /* Only a file this host asked for and has not written yet: a file the
     * server sends twice must not count twice in gotCount, or the sync
     * would end with a file still missing. */
    if (!syncNeeds(hs, id) || brainPackBitGet(hs->packGot[bi], (int)fi)) {
        return;
    }
    if (off == 0) {
        syncDropFile(hs);
        hs->fileBuf = (uint8_t *)malloc(f->size > 0 ? f->size : 1);
        if (hs->fileBuf == NULL) return;
        hs->fileActive = true;
        hs->fileId = id;
        hs->fileGot = 0;
    }
    if (!hs->fileActive || hs->fileId != id || off != hs->fileGot) {
        return;
    }
    n = brainSyncChunkUnpack(buf, h->totalSize, hs->fileBuf + off,
                             f->size - off);
    if (n < 0 || (n == 0 && f->size != 0)) {
        BRAIN_WARN("[bothost] a piece of \"%s/%s\" is damaged",
                   br->name, f->path);
        syncRetryFile(sv, id);
        return;
    }
    hs->fileGot += (uint32_t)n;
    hs->done += (uint32_t)n;
    hs->packWire += h->totalSize;
    hostProgressNote();
    if (hs->fileGot < f->size) {
        syncSendProgress(sv);
        return;
    }
    if (hs->packMode) {
        char stage[1100];
        if (!brainSyncDataIs(f, hs->fileBuf, f->size) ||
            !brainSyncStageDir(stage, sizeof(stage), hs->root, br->name,
                               br->version, serverIndex(sv)) ||
            (size_t)SDL_snprintf(path, sizeof(path), "%s/%s", stage, f->path)
                >= sizeof(path) ||
            !brainSyncWriteFile(path, hs->fileBuf, f->size)) {
            BRAIN_WARN("[bothost] brain file \"%s/%s\" failed its check "
                       "or could not be written", br->name, f->path);
            syncRetryFile(sv, id);
            return;
        }
        hs->staged[bi] = true;
    } else if (brainSyncHash(BRAIN_SYNC_HASH_SEED, hs->fileBuf, f->size) != f->hash ||
        !brainSyncCacheFile(path, sizeof(path), hs->root, br->name,
                            br->version, f->path) ||
        !brainSyncWriteFile(path, hs->fileBuf, f->size)) {
        BRAIN_WARN("[bothost] brain file \"%s/%s\" failed its check or "
                   "could not be written", br->name, f->path);
        syncRetryFile(sv, id);
        return;
    }
    syncDropFile(hs);
    brainPackBitSet(hs->packGot[bi], (int)fi);
    hs->gotCount++;
    syncRequestMore(sv);
    syncSendProgress(sv);
    syncFinishIfDone(sv);
}

typedef struct {
    HostServer *sv;
    int         brain;
} SyncPackCtx;

/* One whole file of a packed stream: check it against the v2 manifest and
 * write it into the brain's stage folder. A file that fails is left for
 * the one-at-a-time way. */
static bool syncPackFile(void *ctx, int file, const uint8_t *data,
                         uint32_t size) {
    SyncPackCtx *pc = (SyncPackCtx *)ctx;
    HostSync *hs = &pc->sv->sync;
    const BrainSyncBrain *br = &hs->man.brains[pc->brain];
    const BrainSyncFile *f;
    char stage[1100], path[1400];
    if (file < 0 || file >= br->fileCount) return false;
    f = &br->files[file];
    if (!brainSyncDataIs(f, data, size)) {
        BRAIN_WARN("[bothost] brain file \"%s/%s\" from %s failed its "
                   "check; it is asked for again", br->name, f->path,
                   pc->sv->label);
        return false;
    }
    if (!brainSyncStageDir(stage, sizeof(stage), hs->root, br->name,
                           br->version, serverIndex(pc->sv)) ||
        (size_t)SDL_snprintf(path, sizeof(path), "%s/%s", stage, f->path)
            >= sizeof(path) ||
        !brainSyncWriteFile(path, data, size)) {
        BRAIN_WARN("[bothost] brain file \"%s/%s\" could not be "
                   "written", br->name, f->path);
        return false;
    }
    brainPackBitSet(hs->packGot[pc->brain], file);
    hs->staged[pc->brain] = true;
    hs->gotCount++;
    hs->done += size;
    return true;
}

/* Every stream has ended: the files that did not come or failed their
 * checks go to the end of need[] and are asked for one at a time. */
static void syncPackFallback(HostServer *sv) {
    HostSync *hs = &sv->sync;
    int i, got = 0, missing;
    uint32_t *order = (uint32_t *)malloc(sizeof(uint32_t) *
                                         (size_t)(hs->needCount > 0 ? hs->needCount : 1));
    if (order == NULL) return;
    for (i = 0; i < hs->needCount; i++) {
        uint32_t id = hs->need[i];
        if (brainPackBitGet(hs->packGot[id >> 16], (int)(id & 0xffffu))) {
            order[got++] = id;
        }
    }
    missing = got;
    for (i = 0; i < hs->needCount; i++) {
        uint32_t id = hs->need[i];
        if (!brainPackBitGet(hs->packGot[id >> 16], (int)(id & 0xffffu))) {
            order[missing++] = id;
        }
    }
    memcpy(hs->need, order, sizeof(uint32_t) * (size_t)hs->needCount);
    free(order);
    hs->gotCount = got;
    hs->nextReq = got;
    if (got < hs->needCount) {
        BRAIN_WARN("[bothost] %d brain files from %s did not come in the "
                   "packed stream; they are asked for one at a time",
                   hs->needCount - got, sv->label);
        syncRequestMore(sv);
    }
}

/* Parse "<brain>/<seq>". */
static bool syncParsePackPath(const char *p, uint32_t *bi, uint32_t *seq) {
    char *end = NULL;
    if (*p < '0' || *p > '9') return false;
    *bi = (uint32_t)strtoul(p, &end, 10);
    if (end == p || *end != '/') return false;
    p = end + 1;
    if (*p < '0' || *p > '9') return false;
    *seq = (uint32_t)strtoul(p, &end, 10);
    return end != p && *end == '\0';
}

static void syncOnPack(HostServer *sv, const BulkStreamHeader *h,
                       const uint8_t *buf) {
    HostSync *hs = &sv->sync;
    uint32_t bi, seq;
    BrainPackStatus st;
    SyncPackCtx pc;

    if (!syncTakesData(sv, BOT_HOST_SYNC_DATA_PACK, h->gen)) return;
    if (!syncParsePackPath(h->path, &bi, &seq) ||
        bi >= (uint32_t)hs->man.brainCount || hs->readers[bi] == NULL) {
        return;
    }
    hs->packWire += h->totalSize;
    pc.sv = sv;
    pc.brain = (int)bi;
    if (seq != hs->packSeq[bi]) {
        st = BRAIN_PACK_BAD;
    } else {
        hs->packSeq[bi]++;
        st = brainPackReaderFeed(hs->readers[bi], buf, h->totalSize,
                                 syncPackFile, &pc);
    }
    if (st != BRAIN_PACK_MORE) {
        if (st == BRAIN_PACK_BAD) {
            BRAIN_WARN("[bothost] the packed files of brain \"%s\" from "
                       "%s are damaged", hs->man.brains[bi].name,
                       sv->label);
        }
        brainPackReaderFree(hs->readers[bi]);
        hs->readers[bi] = NULL;
        hs->packPending--;
        if (hs->packPending == 0) syncPackFallback(sv);
    }
    syncSendProgress(sv);
    syncFinishIfDone(sv);
}

static uint8_t *syncBulkBegin(void *ctx, const BulkStreamHeader *h) {
    const HostServer *sv = (const HostServer *)ctx;
    /* Stopped for this join: no brain files. */
    if (hostStopped()) return NULL;
    if (h->kind == BULK_KIND_BRAIN_MANIFEST) {
        if (h->totalSize == 0 || h->totalSize > BRAIN_SYNC_MANIFEST_MAX) {
            return NULL;
        }
    } else if (h->kind == BULK_KIND_BRAIN_CHUNK) {
        if (h->totalSize < 4 || h->totalSize > BOT_HOST_SYNC_CHUNK_WIRE_MAX ||
            !syncTakesData(sv, BOT_HOST_SYNC_DATA_CHUNK, h->gen)) {
            return NULL;
        }
    } else if (h->kind == BULK_KIND_BRAIN_PACK) {
        if (h->totalSize == 0 || h->totalSize > BRAIN_PACK_PIECE_MAX ||
            !syncTakesData(sv, BOT_HOST_SYNC_DATA_PACK, h->gen)) {
            return NULL;
        }
    } else {
        return NULL;
    }
    return (uint8_t *)malloc(h->totalSize);
}

static void syncBulkComplete(void *ctx, const BulkStreamHeader *h,
                             uint8_t *buf) {
    HostServer *sv = (HostServer *)ctx;
    if (hostStopped()) {
        free(buf);
        return;
    }
    if (h->kind == BULK_KIND_BRAIN_MANIFEST) {
        syncOnManifest(sv, buf, h->totalSize, h->gen);
    } else if (h->kind == BULK_KIND_BRAIN_CHUNK) {
        syncOnChunk(sv, h, buf);
    } else if (h->kind == BULK_KIND_BRAIN_PACK) {
        syncOnPack(sv, h, buf);
    }
    free(buf);
}

static void syncDrainBulk(HostServer *sv) {
    BulkRecvSink sink;
    uint8_t frag[CHANNEL_MAX_SEG];
    uint16_t fragLen = sizeof(frag);
    sink.onBegin = syncBulkBegin;
    sink.onComplete = syncBulkComplete;
    sink.ctx = sv;
    while (channelReceive(&sv->mux, CHANNEL_BULK, frag, &fragLen)) {
        bulkReceiverFeed(&sv->sync.bulk, frag, fragLen, &sink);
        fragLen = sizeof(frag);
    }
}

/* ------------------------------------------------------------------ */
/* Seat work                                                           */
/* ------------------------------------------------------------------ */

static void seatPrintCount(void) {
    /* Built whole, so the log file gets one line. */
    char line[1024];
    size_t len;
    int i;
    SDL_snprintf(line, sizeof(line), "Bot Host \"%s\": %d/%d slots used",
                 optName, poolUsed(), hostCeiling());
    for (i = 0; i < serverCount; i++) {
        int n = poolUsedFor(i);
        len = strlen(line);
        if (n > 0 && len < sizeof(line)) {
            SDL_snprintf(line + len, sizeof(line) - len, ", %d for %s", n,
                         servers[i].label);
        }
    }
    HOST_EVENT("%s", line);
}

static HostSeat *seatForCs(ClientSim *cs) {
    int i;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        if (seats[i].used && seats[i].cs == cs) return &seats[i];
    }
    return NULL;
}

/* The brain's chat, queued during the think as an in-process bot's is and
 * sent after it. Runs on a worker thread; writes only this seat's job. */
static void seatChatSend(ClientSim *cs, uint8_t fromPlayer, uint8_t destPlayer,
                         const char *message) {
    HostSeat *hs;
    BotJobCtx *j;
    ClientCommand *cmd;
    size_t msgLen;

    (void)fromPlayer;
    if (cs == NULL || message == NULL || message[0] == '\0') return;
    hs = seatForCs(cs);
    if (hs == NULL) return;
    j = &hs->job;
    if (j->pendingCmdCount >= BOT_PENDING_CMD_MAX) return;
    cmd = &j->pendingCmds[j->pendingCmdCount++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = CMD_CHAT;
    cmd->u.chat.destPlayer = destPlayer;
    msgLen = strlen(message);
    if (msgLen > PACKET_MAX_CHAT_MESSAGE) msgLen = PACKET_MAX_CHAT_MESSAGE;
    cmd->u.chat.bodyLen = (uint16_t)msgLen;
    memcpy(cmd->u.chat.body, message, msgLen);
}

/* The brain's internal team message: queued like an in-process bot's, then
 * sent to the server as CMD_BOT_TEAM_MSG, which fans it out to the allied
 * bots. Worker thread; this seat's job only. */
static void seatRelayInternalMsg(void *ctx, BYTE fromPlayer, const char *msg) {
    HostSeat *hs = (HostSeat *)ctx;
    BotJobCtx *j = &hs->job;
    (void)fromPlayer;
    if (msg == NULL || msg[0] == '\0') return;
    if (j->pendingInternalMsgCount >= BOT_PENDING_INTERNAL_MSG_MAX) {
        memmove(j->pendingInternalMsg[0], j->pendingInternalMsg[1],
                (size_t)(BOT_PENDING_INTERNAL_MSG_MAX - 1) * BRAIN_INBOX_MSG_LEN);
        j->pendingInternalMsgCount = BOT_PENDING_INTERNAL_MSG_MAX - 1;
    }
    SDL_strlcpy(j->pendingInternalMsg[j->pendingInternalMsgCount], msg,
                BRAIN_INBOX_MSG_LEN);
    j->pendingInternalMsgCount++;
}

/* The brain's smart ping. The server holds a Bot Host seat to the same gap
 * between pings as an in-process bot. Worker thread; this seat only. */
static void seatRelayPing(void *ctx, BYTE fromPlayer, uint8_t kind,
                          uint16_t worldX, uint16_t worldY) {
    HostSeat *hs = (HostSeat *)ctx;
    ClientCommand *cmd;
    (void)fromPlayer;
    if (hs->pingCount >= BOT_PENDING_CMD_MAX) return;
    cmd = &hs->pings[hs->pingCount++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = CMD_PING;
    cmd->u.ping.kind = kind;
    cmd->u.ping.worldX = worldX;
    cmd->u.ping.worldY = worldY;
}

/* The brain's order status. Apart from the pings, so neither can take the
 * other's place. Worker thread; this seat only. */
static void seatRelayOrderStatus(void *ctx, BYTE fromPlayer,
                                 const CmdBotOrderStatus *status) {
    HostSeat *hs = (HostSeat *)ctx;
    (void)fromPlayer;
    if (status == NULL || hs->hasOrderStatus) return;
    memset(&hs->orderStatus, 0, sizeof(hs->orderStatus));
    hs->orderStatus.type = CMD_BOT_ORDER_STATUS;
    hs->orderStatus.u.botOrderStatus = *status;
    hs->hasOrderStatus = true;
}

static void seatDestroyBrain(HostSeat *hs) {
    hostRecSeatGone((int)(hs - seats));
    free(hs->poolBuf);
    hs->poolBuf = NULL;
    hs->poolDoneExpr = NULL;
    if (hs->bot.brain.L != NULL || hs->bot.brain.running) {
        luaBrainInstanceDestroy(&hs->bot.brain);
    }
    memset(&hs->bot.brain, 0, sizeof(hs->bot.brain));
}

static void seatCloseConnection(HostSeat *hs) {
    seatDestroyBrain(hs);
    if (hs->cs != NULL) {
        clientSimDestroy(hs->cs);  /* sends PACKET_QUIT, frees the transport */
        hs->cs = NULL;
    }
}

static void seatClear(HostSeat *hs, const char *why) {
    if (!hs->used) return;
    HOST_EVENT("[bothost] bot %d \"%s\" of %s stopped (%s); team "
               "messages sent %u, received %u", (int)hs->seat, hs->name,
               servers[hs->srv].label, why, (unsigned)hs->teamMsgsOut,
               (unsigned)hs->teamMsgsIn);
    seatCloseConnection(hs);
    memset(hs, 0, sizeof(*hs));
    seatPrintCount();
}

/* Clear every seat of server srv, or of every server when srv is -1. */
static void clearSeats(int srv, const char *why) {
    int i;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        if (seats[i].used && (srv < 0 || seats[i].srv == srv)) {
            seatClear(&seats[i], why);
        }
    }
}

/* Open the seat's bot connection with its token. */
static bool seatOpenConnection(HostSeat *hs) {
    const HostServer *sv = &servers[hs->srv];
    hs->cs = clientSimAlloc();
    if (hs->cs == NULL) return false;
    clientSimCreate(hs->cs);
    clientSimSetIsBot(hs->cs, true);
    /* In a client this connection runs on the host's thread: keep it away
     * from the screen, the sound and the dialogs. */
    clientSimSetNoFrontEnd(hs->cs, true);
    clientSimSetMyLastPlayerName(hs->cs, hs->name);
    clientSimSetChatSendFunc(hs->cs, seatChatSend);
    hs->relay.ctx = hs;
    hs->relay.internalMsg = seatRelayInternalMsg;
    hs->relay.ping = seatRelayPing;
    hs->relay.orderStatus = seatRelayOrderStatus;
    clientSimSetBrainRelay(hs->cs, &hs->relay);
    *clientSimGetAllowComputerTanks(hs->cs) = (aiType)hs->ai;

    clientSimConnectUdp(hs->cs, sv->host, sv->port, hs->name, "", "", "", "",
                        false, NULL, 0, false);
    if (clientSimGetConnectState(hs->cs) == CLIENT_CONNECT_ERROR ||
        !clientSimHasTransport(hs->cs)) {
        clientSimDestroy(hs->cs);
        hs->cs = NULL;
        return false;
    }
    (void)transportUdpClientSetBotSlotToken(&hs->cs->transport, hs->token);
    hs->connectStartMs = nowMs();
    hs->lobbyNoted = false;
    hs->inputTick = 0;
    hs->recSeqOffset = 0;
    return true;
}

/* Build the seat's brain the way the bot pool builds an in-process one. */
static void seatBuildBrain(HostSeat *hs) {
    char path[512];
    char runName[BOT_HOST_BRAIN_NAME_LEN];
    const BrainSyncBrain *br;
    const HostSync *sync = &servers[hs->srv].sync;
    bool own = false;

    hs->wantBuild = false;
    hostProgressNote();
    seatDestroyBrain(hs);
    SDL_strlcpy(runName, hs->brainName, sizeof(runName));
    /* The brain runs from the cache: the server's own files, sent to this
     * host. */
    br = (sync->haveManifest && sync->ready)
             ? brainSyncFindBrain(&sync->man, hs->brainName) : NULL;
    if (sync->haveManifest && sync->ready && sync->release &&
        (br == NULL || !sync->inPlace[br - sync->man.brains])) {
        /* Release mode: the install does not hold the bot's brain the
         * same. Its own copy runs, or its default brain when the brain is
         * not installed. The server sends such a bot only when its brain is
         * the server's default one. */
        int why = syncReleasePick(sync, hs->brainName, runName,
                                  sizeof(runName));
        if (why == BOT_HOST_BRAIN_NOTE_NONE ||
            !syncInstallInitPath(sync, runName, path, sizeof(path))) {
            HOST_WARN("[bothost] bot %d: no installed brain can run for "
                      "\"%s\" of %s; it goes back to the server",
                      (int)hs->seat, hs->brainName, servers[hs->srv].label);
            hs->buildFailed = true;
            return;
        }
        HOST_EVENT("[bothost] bot %d: brain \"%s\" of %s %s; it runs this "
                   "install's \"%s\"", (int)hs->seat, hs->brainName,
                   servers[hs->srv].label,
                   why == BOT_HOST_BRAIN_NOTE_DIFFERS
                       ? "differs from this install"
                       : "is not installed",
                   runName);
        own = true;
    } else if (br == NULL || !syncBrainInitPath(sync, br, path, sizeof(path))) {
        BRAIN_WARN("[bothost] bot %d: the brain \"%s\" of %s is not in "
                   "the cache; it goes back to the server",
                   (int)hs->seat, hs->brainName, servers[hs->srv].label);
        hs->buildFailed = true;
        return;
    }
    if (!own && sync->installOnly && !sync->inPlace[br - sync->man.brains]) {
        HOST_WARN("[bothost] bot %d: brain \"%s\" of %s is not the same as "
                  "this install; it goes back to the server", (int)hs->seat,
                  hs->brainName, servers[hs->srv].label);
        hs->buildFailed = true;
        return;
    }
    if (HOST_EMBED && !embedDsChild && !HOST_ALLOW_FULL_MAP &&
        (aiType)hs->ai != aiYes) {
        /* Built with WINBOLO_BOTHOST_ALLOW_FULL_MAP OFF: a bot that sees
         * the whole map never runs on a player's computer, because the
         * player could read what it sees. */
        HOST_WARN("[bothost] bot %d: its AI level sees the whole map; it "
                  "goes back to the server", (int)hs->seat);
        hs->buildFailed = true;
        return;
    }
    if (HOST_EMBED && !embedDsChild && sync->installOnly &&
        (!botHostInitArgAllowed(hs->initArg) ||
         !botHostInitTableAllowed(&hs->bot.initTable))) {
        HOST_WARN("[bothost] bot %d: its init tokens are not on the list "
                  "this host takes; it goes back to the server",
                  (int)hs->seat);
        hs->buildFailed = true;
        return;
    }

    hs->bot.sim = NULL;
    hs->bot.cs = hs->cs;
    hs->bot.playerNum = hs->seat;
    hs->bot.ai = (aiType)hs->ai;
    hs->bot.active = true;
    SDL_strlcpy(hs->bot.brainPath, path, sizeof(hs->bot.brainPath));
    hs->bot.lastThinkMs = 0.0;
    hs->bot.maxThinkMs = 0.0;
    hs->bot.thinkCount = 0;
    hs->bot.overrunCount = 0;
    hs->bot.consecutiveCrashes = 0;
    hs->bot.lastPingTick = 0;
    hs->thinkMsSum = 0.0;
    hs->killCount = 0;
    *clientSimGetAllowComputerTanks(hs->cs) = (aiType)hs->ai;

    /* Both slots are per thread (THREAD_LOCAL in luabrainshandler.c): the
     * game thread's own bots stage theirs on that thread, so the two never
     * meet. The create below takes them on this thread. */
    luaBrainsSetNextStartEngineTick((unsigned int)hs->startTick);
    luaBrainsSetNextInitArg(hs->initArg);
    BRAIN_EVENT("Bot %d: brain init arg '%s'", (int)hs->seat,
                hs->initArg);
    if (!(HOST_EMBED
              /* A player's computer: never --allow-unsafe-brains. A debug
               * brain on any host only when its owner lets it record. */
              ? luaBrainInstanceCreateLimited(
                    &hs->bot.brain, path, runName, hs->cs,
                    (aiType)hs->ai, sync->man.debugMode && recordAllowed,
                    (int)hs->seat, &hs->bot.initTable, true,
                    BOT_HOST_BRAIN_CHUNK_BUDGET_MS, hostBuildStopFlag())
              : luaBrainInstanceCreateLimited(
                    &hs->bot.brain, path, runName, hs->cs,
                    (aiType)hs->ai, sync->man.debugMode && recordAllowed,
                    (int)hs->seat, &hs->bot.initTable, false,
                    BOT_HOST_BRAIN_CHUNK_BUDGET_MS, hostBuildStopFlag()))) {
        BRAIN_ERROR("[bothost] bot %d: brain \"%s\" failed to load; it "
                    "goes back to the server", (int)hs->seat,
                    runName);
        memset(&hs->bot.brain, 0, sizeof(hs->bot.brain));
        hs->buildFailed = true;
        return;
    }
    hostProgressNote();
    botRunnerWireBrain(&hs->bot);
    hs->bot.builtInit = hs->bot.initTable;
    hostRecSeatBuilt((int)(hs - seats), hs->srv, hs->bot.brain.L);
    HOST_EVENT("[bothost] bot %d \"%s\" of %s runs brain \"%s\" (ai %d) on "
               "Bot Host \"%s\"", (int)hs->seat, hs->name,
               servers[hs->srv].label, runName, (int)hs->ai, optName);
}

/* ------------------------------------------------------------------ */
/* Control events                                                      */
/* ------------------------------------------------------------------ */

static void onAssign(HostServer *sv, const ControlEvent *evt) {
    int srv = serverIndex(sv);
    uint8_t s = evt->u.botHostAssign.seat;
    HostSeat *hs;
    static const uint8_t zero[JOIN_BOT_SLOT_TOKEN_LEN] = {0};
    bool newPlacement;

    if (s >= MAX_TANKS) return;
    hs = seatFind(srv, s);
    newPlacement = memcmp(evt->u.botHostAssign.token, zero,
                          JOIN_BOT_SLOT_TOKEN_LEN) != 0;
    if (!newPlacement && hs == NULL) return;    /* an update for a seat gone */
    if (newPlacement && hs != NULL) {
        seatCloseConnection(hs);
    }
    if (newPlacement && syncOffersNone(&sv->sync)) {
        /* This host may run none of the server's bots now. */
        HOST_WARN("[bothost] bot %d of %s turned down: this host "
                  "offers no slot now", (int)s, sv->label);
        if (hs != NULL) seatClear(hs, "this host offers no slot now");
        ctlSendSlots(sv, s, evt->u.botHostAssign.gen);
        return;
    }
    if (newPlacement) {
        bool wasUsed = hs != NULL;
        if (hs == NULL) hs = seatTakeFree(srv);
        if (hs == NULL) {
            /* Every slot is taken (another server was first): the seat
             * stays in-process on its server. */
            HOST_WARN("[bothost] bot %d of %s turned down: all %d "
                      "slots are taken", (int)s, sv->label,
                      capFor(srv));
            ctlSendSlots(sv, s, evt->u.botHostAssign.gen);
            return;
        }
        memset(hs, 0, sizeof(*hs));
        hs->used = true;
        hs->srv = srv;
        hs->seat = s;
        memcpy(hs->token, evt->u.botHostAssign.token, JOIN_BOT_SLOT_TOKEN_LEN);
        hs->placeGen = evt->u.botHostAssign.gen;
        hs->wantBuild = true;
        if (!wasUsed) seatPrintCount();
    } else if (evt->u.botHostAssign.reload) {
        hs->wantBuild = true;
        hs->buildFailed = false;
    }
    hs->gen = evt->u.botHostAssign.gen;
    hs->ai = evt->u.botHostAssign.ai;
    hs->team = evt->u.botHostAssign.team;
    hs->startTick = evt->u.botHostAssign.startTick;
    hs->brainVersion = evt->u.botHostAssign.brainVersion;
    SDL_strlcpy(hs->name, evt->u.botHostAssign.name, sizeof(hs->name));
    SDL_strlcpy(hs->brainName, evt->u.botHostAssign.brain,
                sizeof(hs->brainName));
    SDL_strlcpy(hs->initArg, evt->u.botHostAssign.initArg,
                sizeof(hs->initArg));
    hs->awaitTable = true;
    scnTableClear(&hs->tableIn);

    if (newPlacement) {
        HOST_EVENT("[bothost] bot %d \"%s\" of %s assigned (brain "
                   "\"%s\")", (int)s, hs->name, sv->label,
                   hs->brainName);
        if (!seatOpenConnection(hs)) {
            HOST_ERROR("[bothost] bot %d: cannot open its connection",
                       (int)s);
            memset(hs, 0, sizeof(*hs));
            seatPrintCount();
        }
    } else if (evt->u.botHostAssign.reload) {
        HOST_EVENT("[bothost] bot %d \"%s\": new brain owed (brain "
                   "\"%s\")", (int)s, hs->name, hs->brainName);
    } else {
        HOST_EVENT("[bothost] bot %d \"%s\": settings kept for the next "
                   "brain (team %u, init arg '%s')", (int)s, hs->name,
                   (unsigned)hs->team, hs->initArg);
    }
}

static void onUnassign(HostServer *sv, const ControlEvent *evt) {
    HostSeat *hs = seatFind(serverIndex(sv), evt->u.botHostUnassign.seat);
    if (hs != NULL) seatClear(hs, "server took it back");
}

/* Collect one table entry; true when the table is complete. */
static bool tableTake(ScnTable *t, const ControlEvent *evt) {
    uint8_t idx = evt->u.botTableEntry.idx;
    uint8_t count = evt->u.botTableEntry.count;
    if (count == 0) {
        scnTableClear(t);
        return true;
    }
    if (idx == 0) scnTableClear(t);
    (void)scnTableSet(t, evt->u.botTableEntry.key, evt->u.botTableEntry.value);
    return idx + 1 >= count;
}

static void onInitTable(HostServer *sv, const ControlEvent *evt) {
    uint8_t s = evt->u.botTableEntry.seat;
    HostSeat *hs = seatFind(serverIndex(sv), s);
    char why[256];
    if (hs == NULL) return;
    if (!tableTake(&hs->tableIn, evt)) return;
    if (HOST_EMBED && !embedDsChild &&
        servers[serverIndex(sv)].sync.installOnly &&
        !botHostInitTableAllowed(&hs->tableIn)) {
        /* Tokens off the list this host takes (bot_host_guard.h): the
         * brain does not read them; the bot goes back to the server. */
        HOST_WARN("[bothost] bot %d \"%s\": its init table holds tokens "
                  "this host does not take; it goes back to the server",
                  (int)s, hs->name);
        scnTableClear(&hs->tableIn);
        hs->awaitTable = false;
        hs->buildFailed = true;
        return;
    }
    hs->bot.initTable = hs->tableIn;
    BRAIN_EVENT("[bothost] bot %d \"%s\": init table with %d entries%s",
                (int)s, hs->name, evt->u.botTableEntry.count,
                hs->awaitTable ? " (for the next brain)" : "");
    if (hs->awaitTable) {
        /* The table that goes with an assign: the next brain reads it. */
        hs->awaitTable = false;
        return;
    }
    /* game.bot_init: the running brain is told, as in-process. */
    if (!hs->bot.brain.running || hs->bot.brain.L == NULL) return;
    why[0] = '\0';
    if (brainCoreUpdateInitTable(hs->bot.brain.L, &hs->bot.initTable, why,
                                 sizeof(why))) {
        WB_LOG_INFO(WB_LOG_CAT_LUA, "brain %d: init table replaced, on_init ran",
                    (int)s);
    } else if (why[0] != '\0') {
        WB_LOG_WARN(WB_LOG_CAT_LUA, "brain %d: on_init raised: %s", (int)s, why);
    }
}

static void onHint(HostServer *sv, const ControlEvent *evt) {
    uint8_t s = evt->u.botTableEntry.seat;
    HostSeat *hs = seatFind(serverIndex(sv), s);
    char err[256];
    if (hs == NULL) return;
    if (!tableTake(&hs->hintIn, evt)) return;
    BRAIN_EVENT("[bothost] bot %d \"%s\": hint with %d entries", (int)s,
                hs->name, evt->u.botTableEntry.count);
    if (!hs->bot.brain.running || hs->bot.brain.L == NULL) return;
    err[0] = '\0';
    if (brainCoreCallScenarioHint(hs->bot.brain.L, &hs->hintIn, err,
                                  sizeof(err)) == BRAIN_HINT_ERROR) {
        WB_LOG_WARN(WB_LOG_CAT_LUA, "brain %d: on_scenario_hint error: %s",
                    (int)s, err);
    }
}

static void onTeamMsg(HostServer *sv, const ControlEvent *evt) {
    HostSeat *hs = seatFind(serverIndex(sv), evt->u.botTeamMsg.seat);
    MessageState *ms;
    if (hs == NULL || hs->cs == NULL) return;
    ms = clientSimGetMessages(hs->cs);
    if (ms == NULL) return;
    messageInboxPushLine(ms, evt->u.botTeamMsg.fromPlayer,
                         evt->u.botTeamMsg.text);
    hs->teamMsgsIn++;
}

/* The server's salt: the answer is SHA-256 of this computer's id and the
 * salt, so the server can find its hosts on one computer. A salt this
 * program answered before gets no answer. */
static void onMachineSalt(HostServer *sv, const ControlEvent *evt) {
    ControlEvent a;
    if (HOST_EMBED &&
        !botHostMaxRunsHost(SDL_GetAtomicInt(&embedMaxPlus1) - 1)) {
        /* Max bots 0: the host stops on the client's next frame
         * (bothost_embed_service.c); until then it gives no hash. */
        HOST_EVENT("[bothost] %s: Max slots 0; no same-computer "
                   "answer", sv->label);
        return;
    }
    if (!botHostSaltLimitTake(&sv->saltLimit, nowMs())) {
        /* Too many, or too soon after the last: a server gets few hashes
         * of this computer (bot_host_guard.h). */
        HOST_WARN("[bothost] %s: a same-computer salt over the limit "
                  "for this connection; no answer", sv->label);
        return;
    }
    memset(&a, 0, sizeof(a));
    a.type = CTRL_BOT_HOST_MACHINE_ANSWER;
    memcpy(a.u.botHostMachineAnswer.salt, evt->u.botHostMachineSalt.salt,
           sizeof(a.u.botHostMachineAnswer.salt));
    if (!machineIdAnswerSalt(evt->u.botHostMachineSalt.salt,
                             a.u.botHostMachineAnswer.hash)) {
        HOST_WARN("[bothost] %s: a same-computer salt this program "
                  "answered before (or no machine id); no answer",
                  sv->label);
        return;
    }
    ctlSendEvent(sv, &a);
}

/* The server knows dynamic slots: from now on it is offered the ceiling,
 * and it is sent the start, ceiling and reserve (the service sends them
 * again when one changes). */
static void onLimits(HostServer *sv, const ControlEvent *evt) {
    (void)evt;
    if (!sv->limHello) {
        HOST_EVENT("[bothost] Bot Host \"%s\": %s has dynamic slots; this "
                   "host starts at %d and goes up to %d", optName, sv->label,
                   optSlots < hostCeiling() ? optSlots : hostCeiling(),
                   hostCeiling());
    }
    sv->limHello = true;
    sv->lastLimitsSent = -1;
}

/* The server is on this computer: the host stops for this join. Its bots
 * (none should be here) go back, the brain files on the way are dropped
 * and the session folder goes; 0 slots go out on the next service
 * (poolSlotsFor). The connection stays, so the lobby keeps the row. */
static void onSameServer(HostServer *sv, const ControlEvent *evt) {
#ifdef WINBOLO_BOTHOST_EMBED
    if (!botHostRunSameServer(&embedRun, evt->u.botHostSameServer.kind)) {
        return;
    }
    HOST_EVENT("[bothost] Bot Host \"%s\": the server %s is on this "
               "computer; this Bot Host stops for this join (no brain files, "
               "no CPU readings, 0 slots)", optName, sv->label);
    clearSeats(serverIndex(sv), "same computer as the server");
    syncReset(&sv->sync);
    syncSessionEnd();
    SDL_SetAtomicInt(&embedSameServerNow, 1);
#else
    (void)sv;
    (void)evt;
#endif
}

static void ctlHandleControl(HostServer *sv, const uint8_t *msg, uint16_t len) {
    ControlEvent evt;
    ControlDecodeBodyFn dec;
    uint16_t bodyLen;

    if (len < 3) return;
    bodyLen = unpackU16(msg + 1);
    if ((size_t)bodyLen + 3 > len) return;
    dec = transportControlCodecBodyDecoder((ControlEventType)msg[0]);
    if (dec == NULL) return;
    memset(&evt, 0, sizeof(evt));
    if (!dec(msg + 3, bodyLen, &evt)) return;
    switch (evt.type) {
        case CTRL_BOT_HOST_ASSIGN:   onAssign(sv, &evt);    break;
        case CTRL_BOT_HOST_UNASSIGN: onUnassign(sv, &evt);  break;
        case CTRL_BOT_INIT_TABLE:    onInitTable(sv, &evt); break;
        case CTRL_BOT_HINT:          onHint(sv, &evt);      break;
        case CTRL_BOT_TEAM_MSG:      onTeamMsg(sv, &evt);   break;
        case CTRL_BOT_HOST_MACHINE_SALT: onMachineSalt(sv, &evt); break;
        case CTRL_BOT_HOST_SAME_SERVER:  onSameServer(sv, &evt);  break;
        case CTRL_BOT_HOST_LIMITS:       onLimits(sv, &evt);      break;
        case CTRL_BOT_HOST_REC:
            hostRecOnEvent(serverIndex(sv), &evt);
            break;
        default: break;
    }
}

/* Back to announcing after a wait. */
static void svGoIdle(HostServer *sv) {
    ctlCloseSocket(sv);
    sv->state = CTL_IDLE;
    /* The Bot Host inside a client has no listen port and gets no invite:
     * ctlService joins again once announceAtMs is reached. */
    sv->announceDue = true;
    sv->announceAtMs = nowMs() + BOT_HOST_REANNOUNCE_WAIT_MS;
    sv->lastAnnouncedFree = poolFree();
    svPlaceIdle(sv);
}

/* The control connection dropped: the server's seats go back to it, which
 * runs them in-process; the host announces again. problem: the server
 * stopped answering (a WARN line); a server that closed the connection
 * itself is a normal event. */
static void ctlDrop(HostServer *sv, const char *why, bool problem) {
    if (problem) {
        HOST_WARN("[bothost] connection to %s ended (%s)", sv->label, why);
    } else {
        HOST_EVENT("[bothost] connection to %s ended (%s)", sv->label, why);
    }
    clearSeats(serverIndex(sv), "connection to the server ended");
    syncReset(&sv->sync);
    syncSessionEnd();
    bulkSenderReset(&sv->recBulk);
    hostRecServerDown(serverIndex(sv));
    svGoIdle(sv);
}

static void ctlReceive(HostServer *sv) {
    uint8_t buf[UDP_MAX_PAYLOAD + 64];
    BoloAddr from;
    int len;

    if (sv->sock == INVALID_SOCKET) return;
    while ((len = udpRecvFrom(sv->sock, buf, sizeof(buf), &from)) > 0) {
        uint8_t type;
        if (!boloAddrEqual(&from, &sv->addr)) {
            continue;
        }
        if (len < PACKET_HEADER_SIZE) continue;
        type = getPacketType(buf, len);
        sv->lastRecvMs = nowMs();
        switch (type) {
            case PACKET_JOIN_CHALLENGE:
                if (sv->state == CTL_JOINING &&
                    len >= PACKET_HEADER_SIZE + JOIN_COOKIE_LEN) {
                    memcpy(sv->cookie, buf + PACKET_HEADER_SIZE,
                           JOIN_COOKIE_LEN);
                    sv->haveCookie = true;
                    ctlSendJoin(sv);
                }
                break;
            case PACKET_JOIN_ACCEPT:
                if (sv->state == CTL_JOINING) {
                    sv->state = CTL_CONNECTED;
                    sv->lastPingMs = 0;
                    sv->lastSlotsSent = -1;
                    sv->limHello = false;
                    sv->lastLimitsSent = -1;
                    sv->lastCpuSent = -1;
                    sv->lastCpuBotSent = 0;
                    sv->lastCpuBudgetSent = 0;
                    sv->lastFreeSeqSent = 0;
                    syncReset(&sv->sync);
                    botHostSaltLimitInit(&sv->saltLimit);
                    bulkSenderInit(&sv->recBulk);
                    hostRecServerUp(serverIndex(sv), sv->label);
                    {
                        /* The packed brain sync; WINBOLO_BOTHOST_SYNC_V1=1
                         * keeps the old way (the server waits a moment for
                         * caps that never come, as from an older host). */
                        const char *v1 = SDL_getenv("WINBOLO_BOTHOST_SYNC_V1");
                        if (v1 == NULL || SDL_strcmp(v1, "1") != 0) {
                            ControlEvent caps;
                            memset(&caps, 0, sizeof(caps));
                            caps.type = CTRL_BOT_HOST_SYNC_CAPS;
                            caps.u.botHostSyncCaps.caps = hostSyncCaps(sv);
                            ctlSendEvent(sv, &caps);
                        }
                    }
                    HOST_EVENT("[bothost] connected to %s as Bot Host "
                               "\"%s\" (%d slots free)",
                               sv->label, optName, poolFree());
                    seatPrintCount();
                }
                break;
            case PACKET_JOIN_REJECT: {
                uint16_t id = 0;
                if (len >= PACKET_HEADER_SIZE + 2) {
                    id = unpackU16(buf + PACKET_HEADER_SIZE);
                }
                if (sv->state != CTL_JOINING) break;
#ifndef WINBOLO_BOTHOST_EMBED
                if (id == STR_REJECT_INCORRECT_PASSWORD && svUsesProof(sv) &&
                    !sv->sentProof) {
                    /* A --servers entry that came into the pool's list
                     * after this join went out with --key: the next join
                     * carries the proof. */
                    svGoIdle(sv);
                    return;
                }
                if (id == STR_REJECT_INCORRECT_PASSWORD && svUsesProof(sv)) {
                    /* A pool server: it may have another key, or have left
                     * the pool. Not for good: tried again after a wait. */
                    HOST_WARN("[bothost] %s refused this host's pool "
                              "proof (or takes no Bot Host); it is "
                              "tried again in %u minutes", sv->label,
                              (unsigned)(BOT_POOL_REFUSED_WAIT_MS / 60000u));
                    botPoolSetRefuse(&hostSet, serverIndex(sv),
                                     SDL_GetTicks());
                    sv->poolWait = true;
                    ctlCloseSocket(sv);
                    sv->state = CTL_IDLE;
                    sv->announceDue = false;
                    svPlaceIdle(sv);
                    return;
                }
#endif
                if (id == STR_REJECT_INCORRECT_PASSWORD) {
                    HOST_WARN("[bothost] %s refused the key (or takes "
                              "no Bot Host); it is not tried again",
                              sv->label);
                    sv->refused = true;
                    embedRefused = true;
                    ctlCloseSocket(sv);
                    sv->state = CTL_IDLE;
                    sv->announceDue = false;
                    svPlaceIdle(sv);
                    return;
                }
                HOST_WARN("[bothost] %s refused the join (reason %u)",
                          sv->label, (unsigned)id);
                svGoIdle(sv);
                return;
            }
            case PACKET_PONG:
                if (len >= PACKET_HEADER_SIZE + 8) {
                    uint32_t sent = unpackU32(buf + PACKET_HEADER_SIZE);
                    sv->serverNow = unpackU32(buf + PACKET_HEADER_SIZE + 4);
                    sv->rttMs = (uint16_t)(nowMs() - sent);
                    /* Echo the server time back at once, with clientTime 0,
                     * so the server measures the round trip and not the
                     * gap to the next 500 ms PING. Same as a game client. */
                    {
                        uint8_t echo[PACKET_HEADER_SIZE + 8];
                        packHeader(echo, PACKET_PING, sv->outSeq++);
                        packU32(echo + PACKET_HEADER_SIZE, 0);
                        packU32(echo + PACKET_HEADER_SIZE + 4, sv->serverNow);
                        udpSendTo(sv->sock, sv->sockFamily, echo, sizeof(echo), &sv->addr);
                    }
                }
                break;
            case PACKET_CHANNEL:
                if (sv->state == CTL_CONNECTED) {
                    uint8_t msg[CHANNEL_MAX_SEG];
                    uint16_t msgLen = sizeof(msg);
                    (void)channelRecvFrame(&sv->mux, buf + PACKET_HEADER_SIZE,
                                           len - PACKET_HEADER_SIZE);
                    while (channelReceive(&sv->mux, CHANNEL_CONTROL, msg,
                                          &msgLen)) {
                        ctlHandleControl(sv, msg, msgLen);
                        msgLen = sizeof(msg);
                    }
                    syncDrainBulk(sv);
                }
                break;
            case PACKET_KICKED:
                if (sv->state == CTL_CONNECTED) {
                    ctlDrop(sv, "the server closed it", false);
                    return;
                }
                break;
            default:
                break;
        }
    }
}

static void ctlService(HostServer *sv) {
    uint32_t t = nowMs();
    switch (sv->state) {
        case CTL_IDLE:
            if (HOST_EMBED && !svSkipped(sv) && sv->announceDue &&
                (int32_t)(t - sv->announceAtMs) >= 0) {
                sv->announceDue = false;
                ctlStartJoin(sv);
            }
            break;
        case CTL_JOINING:
            if (t - sv->joinStartMs >= BOT_HOST_JOIN_GIVE_UP_MS) {
                HOST_WARN("[bothost] %s did not answer the join",
                          sv->label);
                svGoIdle(sv);
                break;
            }
            if (t - sv->lastJoinMs >= BOT_HOST_JOIN_RETRY_MS) {
                ctlSendJoin(sv);
            }
            break;
        case CTL_CONNECTED:
            if (t - sv->lastRecvMs >= BOT_HOST_SILENCE_MS) {
                ctlDrop(sv, "no reply", true);
                break;
            }
            if (sv->lastPingMs == 0 || t - sv->lastPingMs >= BOT_HOST_PING_MS) {
                ctlSendPing(sv);
            }
            syncServiceHeld(sv);
            syncServicePending(sv);
            syncCapacityIfOwed(sv);
            if (sv->limHello && hostLimitsPacked() != sv->lastLimitsSent) {
                ctlSendLimits(sv);
            }
            if (poolSlotsFor(serverIndex(sv)) != sv->lastSlotsSent) {
                ctlSendSlots(sv, BOT_HOST_SLOTS_NO_REFUSE, 0);
            }
            if ((int)hostCpuValue != sv->lastCpuSent) {
                ControlEvent evt;
                memset(&evt, 0, sizeof(evt));
                evt.type = CTRL_BOT_HOST_CPU;
                evt.u.botHostCpu.idx = (uint8_t)BOT_HOST_CPU_IDX_SELF;
                evt.u.botHostCpu.cpu = hostCpuValue;
                ctlSendEvent(sv, &evt);
                sv->lastCpuSent = (int)hostCpuValue;
            }
            if (hostCpuMeter.perBotMilli != sv->lastCpuBotSent) {
                /* One bot's part, finer than the byte above. It stays at
                 * the last game's value while no bot thinks. */
                ControlEvent evt;
                memset(&evt, 0, sizeof(evt));
                evt.type = CTRL_BOT_HOST_CPU_BOT;
                evt.u.botHostCpuBot.idx = (uint8_t)BOT_HOST_CPU_IDX_SELF;
                evt.u.botHostCpuBot.owner = (uint8_t)BOT_HOST_CPU_OWNER_NONE;
                evt.u.botHostCpuBot.milli = hostCpuMeter.perBotMilli;
                ctlSendEvent(sv, &evt);
                sv->lastCpuBotSent = hostCpuMeter.perBotMilli;
            }
            if (hostCpuBudgetMilli != BOT_HOST_CPU_MILLI_UNKNOWN &&
                hostCpuBudgetMilli != sv->lastCpuBudgetSent) {
                /* The full-budget estimate, which the server shows until a
                 * measured value exists. Only the number goes out. */
                ControlEvent evt;
                memset(&evt, 0, sizeof(evt));
                evt.type = CTRL_BOT_HOST_CPU_BUDGET;
                evt.u.botHostCpuBudget.milli = hostCpuBudgetMilli;
                ctlSendEvent(sv, &evt);
                sv->lastCpuBudgetSent = hostCpuBudgetMilli;
            }
            if (hostFreeSeq != 0 && hostFreeSeq != sv->lastFreeSeqSent) {
                ControlEvent evt;
                memset(&evt, 0, sizeof(evt));
                evt.type = CTRL_BOT_HOST_CPU_FREE;
                evt.u.botHostCpuFree.free = hostFreeValue;
                ctlSendEvent(sv, &evt);
                sv->lastFreeSeqSent = hostFreeSeq;
            }
            ctlPump(sv);
            break;
    }
}

/* ------------------------------------------------------------------ */
/* Announce, query and invite                                          */
/* ------------------------------------------------------------------ */

/* Only the stand-alone host has a listen port, a --servers list and a pool. The
 * Bot Host inside a client announces nothing: it joins its one server with
 * the player's ticket. */
#ifndef WINBOLO_BOTHOST_EMBED
static void announceSend(HostServer *sv, const BoloAddr *to) {
    BotHostAnnounce a;
    uint8_t buf[PACKET_HEADER_SIZE + 1024];
    int len;

    if (cacheListDirty) {
        cacheListDirty = false;
        cacheBrainCount = botHostLinkListCache(optCacheDir, cacheBrains,
                                               BOT_HOST_LINK_MAX_BRAINS);
    }
    memset(&a, 0, sizeof(a));
    a.verMajor = BOLO_VERSION_MAJOR;
    a.verMinor = BOLO_VERSION_MINOR;
    a.verRevision = BOLO_VERSION_REVISION;
    a.listenPort = optListenPort;
    /* The whole pool is the ceiling: the free slots count against it. */
    a.slots = (uint8_t)hostCeiling();
    a.freeSlots = (uint8_t)poolFree();
    SDL_strlcpy(a.name, optName, sizeof(a.name));
    a.brainCount = (uint8_t)cacheBrainCount;
    memcpy(a.brains, cacheBrains, sizeof(a.brains));
    len = botHostAnnounceEncode(&a, buf + PACKET_HEADER_SIZE,
                                sizeof(buf) - PACKET_HEADER_SIZE);
    if (len < 0) return;
    packHeader(buf, PACKET_BOT_HOST_ANNOUNCE, 0);
    udpSendTo(listenSock, listenFamily, buf, PACKET_HEADER_SIZE + len, to);
    (void)sv;
}

/* Announce to each idle server: at start, again every BOT_HOST_ANNOUNCE_MS
 * while slots are free, and at once when the free slots change. */
static void announceService(void) {
    int i, freeNow = poolFree();
    uint32_t t = nowMs();
    for (i = 0; i < serverCount; i++) {
        HostServer *sv = &servers[i];
        bool due;
        if (svSkipped(sv) || sv->state != CTL_IDLE) continue;
        due = (sv->announceDue && (int32_t)(t - sv->announceAtMs) >= 0) ||
              freeNow != sv->lastAnnouncedFree;
        if (!due) continue;
        sv->lastAnnouncedFree = freeNow;
        if (freeNow > 0) {
            sv->announceDue = true;
            sv->announceAtMs = t + BOT_HOST_ANNOUNCE_MS;
        } else {
            sv->announceDue = false;
        }
        if (!sv->resolved && !svResolve(sv)) continue;
        announceSend(sv, &sv->addr);
    }
}

/* The place that holds the server at a. Two places can hold the same one
 * for a time (svShadowed): one that is not skipped comes first. */
static HostServer *serverForAddr(const BoloAddr *a) {
    HostServer *found = NULL;
    int i;
    for (i = 0; i < serverCount; i++) {
        if (!servers[i].resolved || !boloAddrEqual(&servers[i].addr, a)) {
            continue;
        }
        if (!svSkipped(&servers[i])) return &servers[i];
        if (found == NULL) found = &servers[i];
    }
    return found;
}

/* ---- The bot pool ---------------------------------------------------- */

/* The registration with the pool's tracker, sent from the listen socket. */
static BotPoolClient    hostPool;
static BotPoolResolver *hostPoolResolver;
static bool             hostPoolHaveAddr;
static BoloAddr         hostPoolAddr;
static bool             hostPoolFailLogged;
static uint8_t          hostPoolInstanceId[BOT_POOL_ID_LEN];
static uint8_t          hostPoolErrorLogged;
/* The brains of the install folder, read once: the install is not written
 * while the program runs. */
static BotHostLinkBrain hostPoolInstall[BOT_POOL_MAX_HOST_BRAINS];
static int              hostPoolInstallCount;
/* When the REGISTER body and the UPDATE body were last built, and the
 * values of the UPDATE that change all the time (the free CPU, each
 * server's ping), which are read only as often as an UPDATE goes out
 * anyway: an UPDATE is sent at once for every change in its body. */
#define HOST_POOL_DETAILS_MS 10000u
#define HOST_POOL_UPDATE_MS  250u
#define HOST_POOL_SLOW_MS    15000u
static uint32_t hostPoolDetailsAt, hostPoolUpdateAt, hostPoolSlowAt;
static bool     hostPoolBuiltAny;
static uint8_t  hostPoolCpuShown = BOT_POOL_CPU_UNKNOWN;
static uint16_t hostPoolPingShown[BOT_HOST_MAX_SERVERS];

static void hostPoolRandom(void *ctx, uint8_t *out, size_t n) {
    (void)ctx;
    machineRandomBytes(out, n);
}

/* An empty place. */
static void svInitVacant(HostServer *sv) {
    memset(sv, 0, sizeof(*sv));
    sv->sock = INVALID_SOCKET;
    sv->state = CTL_IDLE;
    sv->vacant = true;
    sv->refused = true;
    sv->lastAnnouncedFree = -1;
    sv->lastSlotsSent = -1;
    bulkReceiverInit(&sv->sync.bulk);
}

/* A place for the server host:port, announcing at once. */
static void svInit(HostServer *sv, const char *host, uint16_t port,
                   bool fromList) {
    svInitVacant(sv);
    sv->vacant = false;
    sv->refused = false;
    sv->fromList = fromList;
    SDL_strlcpy(sv->host, host, sizeof(sv->host));
    sv->port = port;
    SDL_snprintf(sv->label, sizeof(sv->label), "%s:%u", sv->host,
                 (unsigned)sv->port);
    sv->announceDue = true;
    sv->announceAtMs = nowMs();
}

/* Empty place i for another server. Everything the host keeps by place
 * number starts again: the seats (none is left: the connection is over),
 * the brain sync, the recording upload and the recorder's row, the socket.
 * The wide send ring of the place (s_wideSend) stays: the next join of
 * the place clears it before use. */
static void hostPoolFreePlace(int i) {
    HostServer *sv = &servers[i];
    HOST_EVENT("[bothost] %s left the bot pool; its place is free",
               sv->label);
    clearSeats(i, "the server left the bot pool");
    syncReset(&sv->sync);
    bulkSenderReset(&sv->recBulk);
    hostRecServerDown(i);
    ctlCloseSocket(sv);
    svInitVacant(sv);
    hostPoolPingShown[i] = BOT_POOL_PING_UNKNOWN;
}

/* The tracker sent a new list of servers. */
static void hostPoolApplyList(void) {
    BotPoolSetChange chg;
    int i;

    botPoolSetApplyList(&hostSet, &hostPool.list, &chg);
    for (i = 0; i < BOT_HOST_MAX_SERVERS; i++) {
        HostServer *sv = &servers[i];
        const BotPoolSetEntry *e = &hostSet.e[i];
        if (chg.freed[i]) hostPoolFreePlace(i);
        if (chg.leaving[i]) {
            HOST_EVENT("[bothost] %s left the bot pool; this host "
                       "stays until that server ends the connection",
                       sv->label);
        }
        if (chg.added[i]) {
            char host[32];
            struct in_addr v4;
            SDL_snprintf(host, sizeof(host), "%u.%u.%u.%u",
                         (unsigned)e->addr[0], (unsigned)e->addr[1],
                         (unsigned)e->addr[2], (unsigned)e->addr[3]);
            svInit(sv, host, e->port, false);
            memcpy(&v4, e->addr, 4);
            boloAddrFromV4(v4, e->port, &sv->addr);
            sv->resolved = true;
            HOST_EVENT("[bothost] bot pool server %s added%s",
                       sv->label,
                       (e->flags & BOT_POOL_ENTRY_WANTS) ? " (wants hosts)"
                                                         : "");
        }
        if (chg.announce[i] && !sv->vacant) {
            /* New in the list, restarted, or it wants hosts now: the
             * announce goes at once. The set ends the wait after a refused
             * proof for the first two. A --servers entry that refused
             * --key is tried again too: it gets the proof now. */
            sv->poolWait = botPoolSetRefused(&hostSet, i, SDL_GetTicks());
            sv->refused = false;
            if (sv->state == CTL_IDLE) {
                sv->announceDue = true;
                sv->announceAtMs = nowMs();
            }
        }
    }
    if (chg.noRoom > 0) {
        HOST_WARN("[bothost] the bot pool has %d more server%s than "
                  "this host has places for (%d); not served",
                  chg.noRoom, chg.noRoom == 1 ? "" : "s", BOT_HOST_MAX_SERVERS);
    }
}

static void hostPoolOnPacket(const uint8_t *buf, int len,
                             const BoloAddr *from) {
    uint8_t a[4], b[4];
    unsigned ev;

    if (!hostPoolOn || !hostPoolHaveAddr || len <= 0) return;
    if (!boloAddrV4Bytes(from, a) || !boloAddrV4Bytes(&hostPoolAddr, b) ||
        memcmp(a, b, 4) != 0 ||
        boloAddrPort(from) != boloAddrPort(&hostPoolAddr)) {
        return;
    }
    ev = botPoolClientOnPacket(&hostPool, buf, (size_t)len, SDL_GetTicks());
    if (ev & BOT_POOL_EV_REGISTERED) {
        hostPoolErrorLogged = 0;
        HOST_EVENT("[bothost] registered with the bot pool at %s:%u; it "
                   "sees this host at %u.%u.%u.%u:%u", optPoolHost,
                   (unsigned)optPoolPort, (unsigned)hostPool.seenAddr[0],
                   (unsigned)hostPool.seenAddr[1],
                   (unsigned)hostPool.seenAddr[2],
                   (unsigned)hostPool.seenAddr[3], (unsigned)hostPool.seenPort);
    }
    if (ev & BOT_POOL_EV_SERVERS) {
        HOST_EVENT("[bothost] the bot pool lists %u server%s (list "
                   "version %u)", (unsigned)hostPool.list.count,
                   hostPool.list.count == 1 ? "" : "s",
                   (unsigned)hostPool.list.version);
        hostPoolApplyList();
    }
    if ((ev & BOT_POOL_EV_ERROR) && hostPoolErrorLogged != hostPool.lastError) {
        hostPoolErrorLogged = hostPool.lastError;
        HOST_WARN("[bothost] the tracker at %s:%u answers with error "
                  "%u: %s", optPoolHost, (unsigned)optPoolPort,
                  (unsigned)hostPool.lastError,
                  botPoolErrorText(hostPool.lastError));
    }
}

/* The REGISTER body: what this host is, the brains of its install first
 * and then those of its cache. */
static void hostPoolSetDetails(void) {
    BotPoolHostDetails d;
    BotHostLinkBrain cache[BOT_POOL_MAX_HOST_BRAINS];
    uint8_t body[BOT_POOL_MAX_BODY];
    int i, n, cacheCount;

    memset(&d, 0, sizeof(d));
    memcpy(d.instanceId, hostPoolInstanceId, BOT_POOL_ID_LEN);
    d.build[0] = BOLO_VERSION_MAJOR;
    d.build[1] = BOLO_VERSION_MINOR;
    d.build[2] = BOLO_VERSION_REVISION;
    d.linkProto = BOT_HOST_LINK_PROTO;
    d.listenPort = optListenPort;
    d.slots = (uint8_t)optSlots;
    d.slotsMax = (uint8_t)optSlotsMax;
    d.cpuReserve = (uint8_t)optCpuReserve;
    d.flags = optPoolOfficial ? BOT_POOL_HOST_OFFICIAL
                              : BOT_POOL_HOST_TAKES_FILES;
    if (HOST_ALLOW_FULL_MAP) d.flags |= BOT_POOL_HOST_FULL_MAP;
    botPoolCleanText(optPoolRegion, d.region, BOT_POOL_REGION_LEN);
    botPoolCleanText(optName, d.name, BOT_POOL_NAME_LEN);
    for (i = 0; i < hostPoolInstallCount &&
                d.brainCount < BOT_POOL_MAX_HOST_BRAINS; i++) {
        BotPoolBrain *b = &d.brains[d.brainCount++];
        SDL_strlcpy(b->name, hostPoolInstall[i].name, sizeof(b->name));
        b->version = hostPoolInstall[i].version;
        b->flags = BOT_POOL_BRAIN_INSTALL;
    }
    cacheCount = botHostLinkListCache(optCacheDir, cache,
                                      BOT_POOL_MAX_HOST_BRAINS);
    for (i = 0; i < cacheCount && d.brainCount < BOT_POOL_MAX_HOST_BRAINS;
         i++) {
        BotPoolBrain *b = &d.brains[d.brainCount++];
        SDL_strlcpy(b->name, cache[i].name, sizeof(b->name));
        b->version = cache[i].version;
        b->flags = 0;
    }
    n = botPoolHostDetailsEncode(&d, body, sizeof(body));
    if (n > 0) botPoolClientSetDetails(&hostPool, body, (size_t)n);
}

/* The UPDATE body: the slots, and a row for each server this host knows
 * that has an IPv4 address. */
static void hostPoolSetUpdate(void) {
    BotPoolHostUpdate u;
    uint8_t body[BOT_POOL_MAX_BODY];
    int i, n;

    memset(&u, 0, sizeof(u));
    u.freeSlots = (uint8_t)poolFree();
    u.slotsInUse = (uint8_t)poolUsed();
    u.freeCpu = hostPoolCpuShown;
    u.listVersion = hostPool.listVersion;
    for (i = 0; i < serverCount && u.rowCount < BOT_POOL_MAX_ROWS; i++) {
        const HostServer *sv = &servers[i];
        BotPoolHostRow *row;
        if (sv->vacant || !sv->resolved) continue;
        row = &u.rows[u.rowCount];
        if (!boloAddrV4Bytes(&sv->addr, row->addr)) continue;
        row->family = BOT_POOL_FAMILY_V4;
        row->port = boloAddrPort(&sv->addr);
        row->state = sv->state == CTL_CONNECTED ? BOT_POOL_ROW_CONNECTED
                   : (sv->state == CTL_JOINING ||
                      (sv->announceDue && !svSkipped(sv)))
                         ? BOT_POOL_ROW_ANNOUNCING
                         : BOT_POOL_ROW_KNOWN;
        n = poolUsedFor(i);
        row->seats = (uint8_t)(n > 255 ? 255 : n);
        row->pingMs = sv->state == CTL_CONNECTED ? hostPoolPingShown[i]
                                                 : BOT_POOL_PING_UNKNOWN;
        u.rowCount++;
    }
    n = botPoolHostUpdateEncode(&u, body, sizeof(body));
    if (n > 0) botPoolClientSetUpdate(&hostPool, body, (size_t)n);
}

static void hostPoolStart(void) {
    char root[600];
    int i;

    machineRandomBytes(hostPoolInstanceId, sizeof(hostPoolInstanceId));
    botPoolClientInit(&hostPool, BOT_POOL_ROLE_HOST, optPoolKeyId,
                      &optPoolKey, hostPoolRandom, NULL);
    for (i = 0; i < BOT_HOST_MAX_SERVERS; i++) {
        hostPoolPingShown[i] = BOT_POOL_PING_UNKNOWN;
    }
    syncInstallRoot(root, sizeof(root));
    hostPoolInstallCount = botHostLinkListInstall(root, hostPoolInstall,
                                                  BOT_POOL_MAX_HOST_BRAINS);
    hostPoolResolver = botPoolResolverStart(optPoolHost, optPoolPort);
    if (hostPoolResolver == NULL) {
        HOST_WARN("[bothost] cannot start the lookup of %s; this host "
                  "does not register with the bot pool", optPoolHost);
        return;
    }
    HOST_EVENT("[bothost] bot pool at %s:%u (key id %u%s%s); brains for "
               "its servers: %s", optPoolHost, (unsigned)optPoolPort,
               (unsigned)optPoolKeyId,
               optPoolRegion[0] != '\0' ? ", region " : "", optPoolRegion,
               optPoolOfficial ? "only this host's own install (--pool-code "
                                 "official)"
                               : "what each server's -bothost-code allows "
                                 "(--pool-code custom)");
}

/* Each loop, before anything is received: the places owed back, the
 * tracker's address, the waits after a refusal, and the packets owed to
 * the tracker. */
static void hostPoolService(void) {
    uint8_t pkt[BOT_POOL_MAX_PACKET];
    uint32_t t = nowMs();
    uint64_t now = SDL_GetTicks();
    BoloAddr a;
    bool failed = false;
    int i, n, guard = 0;
    uint8_t silent;

    if (!hostPoolOn) return;
    for (i = 0; i < BOT_HOST_MAX_SERVERS; i++) {
        HostServer *sv = &servers[i];
        if (sv->freeOwed) hostPoolFreePlace(i);
        if (sv->poolWait && !botPoolSetRefused(&hostSet, i, now)) {
            sv->poolWait = false;
            if (!sv->vacant && sv->state == CTL_IDLE) {
                HOST_EVENT("[bothost] %s: the wait after its refusal is "
                           "over; announcing again", sv->label);
                sv->announceDue = true;
                sv->announceAtMs = t;
            }
        }
    }
    if (hostPoolResolver == NULL) return;
    if (botPoolResolverGet(hostPoolResolver, &a, &failed) &&
        (!hostPoolHaveAddr || !boloAddrEqual(&a, &hostPoolAddr))) {
        if (hostPoolHaveAddr) {
            HOST_EVENT("[bothost] %s has another address now; "
                       "registering there", optPoolHost);
            botPoolClientTrackerMoved(&hostPool, now);
        }
        hostPoolAddr = a;
        hostPoolHaveAddr = true;
    }
    if (failed && !hostPoolFailLogged) {
        HOST_WARN("[bothost] cannot resolve %s to an IPv4 address%s",
                  optPoolHost, hostPoolHaveAddr ? "; the last address is kept"
                                                : "; trying again");
    }
    hostPoolFailLogged = failed;
    if (!hostPoolHaveAddr) return;

    if (!hostPoolBuiltAny || t - hostPoolSlowAt >= HOST_POOL_SLOW_MS) {
        hostPoolSlowAt = t;
        hostPoolCpuShown = hostFreeValue == (uint8_t)MACHINE_CPU_FREE_UNKNOWN
                               ? (uint8_t)BOT_POOL_CPU_UNKNOWN : hostFreeValue;
        for (i = 0; i < serverCount; i++) {
            hostPoolPingShown[i] = servers[i].state == CTL_CONNECTED
                                       ? servers[i].rttMs
                                       : (uint16_t)BOT_POOL_PING_UNKNOWN;
        }
    }
    if (!hostPoolBuiltAny || t - hostPoolDetailsAt >= HOST_POOL_DETAILS_MS) {
        hostPoolDetailsAt = t;
        hostPoolSetDetails();
    }
    if (!hostPoolBuiltAny || t - hostPoolUpdateAt >= HOST_POOL_UPDATE_MS) {
        hostPoolUpdateAt = t;
        hostPoolSetUpdate();
    }
    hostPoolBuiltAny = true;
    while (guard++ < 4 &&
           (n = botPoolClientTick(&hostPool, now, pkt, sizeof(pkt))) > 0) {
        udpSendTo(listenSock, listenFamily, pkt, n, &hostPoolAddr);
    }
    silent = botPoolClientSilent(&hostPool);
    if (silent != 0) {
        HOST_WARN("[bothost] the tracker at %s:%u %s", optPoolHost,
                  (unsigned)optPoolPort, botPoolSilentText(silent));
    }
}

/* BYE on a normal exit. */
static void hostPoolStop(void) {
    uint8_t pkt[BOT_POOL_MAX_PACKET];
    int n;
    if (!hostPoolOn) return;
    n = botPoolClientBye(&hostPool, pkt, sizeof(pkt));
    if (n > 0 && hostPoolHaveAddr && listenSock != INVALID_SOCKET) {
        udpSendTo(listenSock, listenFamily, pkt, n, &hostPoolAddr);
        HOST_EVENT("[bothost] left the bot pool");
    }
    botPoolResolverStop(hostPoolResolver);
    hostPoolResolver = NULL;
    SDL_memset(&optPoolKey, 0, sizeof(optPoolKey));
    SDL_memset(&hostPool, 0, sizeof(hostPool));
}

/* QUERY and INVITE on the listen port. */
static void listenReceive(void) {
    static BoloAddr logged[32];
    static int loggedCount = 0;
    uint8_t buf[UDP_MAX_PAYLOAD + 64];
    BoloAddr from;
    int len;

    if (listenSock == INVALID_SOCKET) return;
    while ((len = udpRecvFrom(listenSock, buf, sizeof(buf), &from)) > 0) {
        uint8_t type = getPacketType(buf, len);
        HostServer *sv;
        if (type >= PACKET_BOT_POOL_HELLO && type <= PACKET_BOT_POOL_ERROR) {
            /* The bot pool's tracker; from any other address dropped. */
            hostPoolOnPacket(buf, len, &from);
            continue;
        }
        if (type != PACKET_BOT_HOST_QUERY && type != PACKET_BOT_HOST_INVITE) {
            continue;
        }
        if (!botHostLinkShortValid(buf + PACKET_HEADER_SIZE,
                                   (size_t)(len - PACKET_HEADER_SIZE))) {
            continue;
        }
        sv = serverForAddr(&from);
        if (sv == NULL) {
            int k;
            bool seen = false;
            for (k = 0; k < loggedCount; k++) {
                if (boloAddrEqual(&logged[k], &from)) {
                    seen = true;
                }
            }
            if (!seen) {
                char fromText[BOLO_ADDR_STR_LEN];
                if (!boloAddrFormat(&from, fromText, sizeof(fromText))) {
                    SDL_strlcpy(fromText, "?", sizeof(fromText));
                }
                if (loggedCount < 32) logged[loggedCount++] = from;
                HOST_WARN("[bothost] %s from %s ignored: not on the "
                          "--servers list%s (logged once)",
                          type == PACKET_BOT_HOST_QUERY ? "query" : "invite",
                          fromText,
                          hostPoolOn ? " or the bot pool's" : "");
            }
            continue;
        }
        if (svSkipped(sv)) continue;
        if (type == PACKET_BOT_HOST_QUERY) {
            HOST_EVENT("[bothost] %s asks for free slots: %d free",
                       sv->label, poolFree());
            announceSend(sv, &from);
            if (sv->state == CTL_IDLE) sv->lastAnnouncedFree = poolFree();
            continue;
        }
        if (sv->state != CTL_IDLE) continue;
        if (poolFree() == 0) {
            HOST_EVENT("[bothost] %s invites this host, but no slot is "
                       "free", sv->label);
            continue;
        }
        HOST_EVENT("[bothost] %s invites this host; connecting",
                   sv->label);
        ctlStartJoin(sv);
    }
}
#endif /* !WINBOLO_BOTHOST_EMBED */

/* ------------------------------------------------------------------ */
/* The think loop                                                      */
/* ------------------------------------------------------------------ */

/* The per-bot budget. serialMsEwma is the serial work in each tick that
 * runs before the brain workers and so delays them: the seats' network
 * ticks and the think setup. The work after the workers (sending the
 * inputs, the recorder, the stats) is not in it, and there is no reserve
 * for a game sim: this host runs none. --budget-legacy on puts back the
 * old formula: the work after the workers is in serialMsEwma, and the
 * server's 6 ms sim reserve comes off the budget. */
static double serialMsEwma = 0.0;
static double lastTargetMs = 0.0;
/* The newest setup on this host (the first seconds of a bot's bind, a
 * brain build, a first think), for every server's bots: thinks near one
 * are not overruns (botHostThinkOverran). */
static BotHostSetupWatch hostSetup;
static bool   optBudgetLegacy = false;

/* Tick timing for the once-a-minute log line: ticks with bots, how many
 * took longer than one tick, the longest, and the averages of the parts.
 * startLateMax is how late the main loop started a tick (ms). */
typedef struct {
    uint32_t ticks, over;
    double   sumTotal, sumBefore, sumBrain, sumAfter, sumTarget;
    double   maxTotal, maxBrain, maxAfter;
    uint32_t startLateMax;
} HostTickStats;
static HostTickStats tickStats;
#define BOT_HOST_TICK_STATS_TICKS 3000   /* one line a minute */
static int    jobIndices[BOT_HOST_MAX_SLOTS];

/* The client's main-thread game and drawing time a frame, in us: the
 * average botHostEmbedSetClientFrameMs keeps, set here directly or, in the
 * client's child process, from its "frame" lines. Only the Bot Host of a
 * client sets it. */
static SDL_AtomicInt hostClientFrameUs;

/* The per-bot budget for `bots` bots, by the formula --budget-legacy
 * picks. Inside a client the budget keeps one runner and the client's
 * frame time for the client itself. */
static double hostTargetMs(int runners, int bots) {
    if (optBudgetLegacy) {
        return botRunnerTargetMs(serialMsEwma, runners, bots);
    }
    if (HOST_EMBED) {
        double clientMs = SDL_GetAtomicInt(&hostClientFrameUs) / 1000.0;
        return botRunnerTargetMsReserve(serialMsEwma, clientMs,
                                        botRunnerRunnersKeepOne(runners),
                                        bots);
    }
    return botRunnerTargetMsReserve(serialMsEwma, 0.0, runners, bots);
}

static void hostThinkJob(int index, void *userData) {
    HostSeat *hs = &seats[index];
    GameSim *gs = clientSimGetGameSim(hs->cs);
    TankModifiers mods;
    (void)userData;

    /* Inside a client the brains think at low OS priority, so the client's
     * game and drawing come first. Set for this job only, and put back at
     * its end: the pool's threads also run the single player and server
     * bots, which keep normal priority. No pool thread sets any other
     * priority, so normal is the one to put back. */
    if (HOST_EMBED) {
        (void)SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    }

    memset(&mods, 0, sizeof(mods));
    if (MY_TANK(hs->cs) != NULL) {
        tankGetModifiers(MY_TANK(hs->cs), &mods);
    }
    /* The brain plans with this connection's measured round trip
     * (info.ping_ms): the smoothed ping the client's ping display shows.
     * 0 until the first PONG, and a 0 leaves info.ping_ms unset. */
    hs->cs->brainPingMs = clientSimGetNetPing(hs->cs);
    botRunnerPrepareThink(&hs->bot, gs, &mods);
    botRunnerThink(&hs->job, lastTargetMs, hs->inputTick);

    /* The pool capture, here on the worker, as the server does it
     * (bot_manager.c runBotThinkJob). botRunnerThink has measured
     * lastThinkMs and taken off the budget hook before this, so the
     * capture can neither be stopped by the budget nor count as think
     * time. Skipped after a budget stop (the brain state is partial) and
     * after a crash (the seat goes). The seq is the one the recorder
     * uses: the think's own input packet sets the new offset. */
    hs->poolDoneExpr = NULL;
    free(hs->poolBuf);   /* NULL: the recorder takes it every tick */
    hs->poolBuf = NULL;
    if (hs->poolExpr != NULL && !hs->job.wasKilled && !hs->job.needRemove &&
        hs->bot.brain.L != NULL) {
        uint32_t seq = hs->job.hasInput ? hs->job.pkt1.tick
                                        : hs->inputTick + hs->recSeqOffset;
        if (hostRecPoolWanted(hs->poolMode, seq, hs->poolRrIndex,
                              hs->poolRrCount)) {
            hs->poolBuf = botBrainEvalLuaString(hs->bot.brain.L,
                                                hs->poolExpr);
            hs->poolDoneExpr = hs->poolExpr;
        }
    }

    /* Lua collection in the time left before the think deadline, as the
     * server does it (bot_manager.c runBotThinkJob): after the think and the
     * pool capture, outside lastThinkMs, ending 2 ms before the deadline. */
    if (!hs->job.needRemove) {
        botRunnerCollectGarbage(&hs->bot);
    }
    if (HOST_EMBED) {
        (void)SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_NORMAL);
    }
}

static void seatSendStats(HostSeat *hs) {
    ClientCommand cmd;
    double avg;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = CMD_BOT_STATS;
    avg = hs->bot.thinkCount > 0 ? hs->thinkMsSum / hs->bot.thinkCount : 0.0;
#define TENTHS(ms) ((uint16_t)((ms) * 10.0 > 65535.0 ? 65535 : (ms) * 10.0))
    cmd.u.botStats.lastThinkTenths = TENTHS(hs->bot.lastThinkMs);
    cmd.u.botStats.avgThinkTenths  = TENTHS(avg);
    cmd.u.botStats.maxThinkTenths  = TENTHS(hs->bot.maxThinkMs);
    cmd.u.botStats.targetTenths    = TENTHS(lastTargetMs);
#undef TENTHS
    cmd.u.botStats.thinkCount   = hs->bot.thinkCount;
    cmd.u.botStats.overrunCount = hs->bot.overrunCount;
    cmd.u.botStats.killCount    = hs->killCount;
    cmd.u.botStats.tier         = 0;
    SDL_strlcpy(cmd.u.botStats.hostName, optStatsName,
                sizeof(cmd.u.botStats.hostName));
    clientSimSubmitCommand(hs->cs, &cmd);
}

/* Bot connections: keep them ticking, notice when they end, and build the
 * brains that are owed. */
static bool seatsService(void) {
    int i;
    bool built = false;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        HostSeat *hs = &seats[i];
        ClientConnectState st;
        if (!hs->used || hs->cs == NULL) continue;
        clientSimNetTick(hs->cs);
        st = clientSimGetConnectState(hs->cs);
        if (st == CLIENT_CONNECT_JOINING || st == CLIENT_CONNECT_DOWNLOADING_MAP) {
            /* A bind: the join and the map load are setup work, for the
             * first BOT_HOST_SETUP_BIND_MS. A connection still joining
             * after that is waiting on its server, and the host's
             * overruns must be counted while it waits. */
            if (botHostSetupBindCounts(nowMs() - hs->connectStartMs)) {
                botHostSetupNote(&hostSetup, nowMs());
            }
            if (nowMs() - hs->connectStartMs > BOT_HOST_CONNECT_MS) {
                seatClear(hs, "its connection did not join");
            }
            continue;
        }
        if (st != CLIENT_CONNECT_CONNECTED) {
            const char *why = "its connection ended";
            if (st == CLIENT_CONNECT_KICKED) why = "the server released it";
            else if (st == CLIENT_CONNECT_ERROR) why = "its connection was refused";
            else if (st == CLIENT_CONNECT_SERVER_SHUTDOWN) why = "the server shut down";
            seatClear(hs, why);
            continue;
        }
        /* A new round sends the connection back through a map download.
         * The join limit counts from the last moment it was connected, not
         * from the first join, so a seat that has played for a while is not
         * dropped the moment the next round starts. */
        hs->connectStartMs = nowMs();
        if (!hs->lobbyNoted) {
            hs->lobbyNoted = true;
            if (clientSimIsInLobby(hs->cs)) {
                clientSimSetMapDownloadComplete(hs->cs, true);
                clientSimSetNetStatus(hs->cs, netLobby);
            }
        }
        if (hs->buildFailed) {
            /* Give the seat back: the server runs it in-process. */
            seatClear(hs, "no brain here");
            continue;
        }
        if (hs->wantBuild && !hs->awaitTable) {
            seatBuildBrain(hs);
            botHostSetupNote(&hostSetup, nowMs());
            built = true;
        }
    }
    return built;
}

/* Seats whose bots are paused this tick (SIM_PAUSE_FLAG_BOTS from their
 * server): a brake input in place of the think. */
static int pausedIndices[BOT_HOST_MAX_SLOTS];

/* startLate is how late the loop started this tick (ms). */
static void hostTick(uint32_t startLate) {
    int i, active = 0, runners, pausedCount = 0;
    bool anyFirst = false;
    bool built, setupNear;
    Uint64 setupStart, brainStart, brainEnd, sendEnd;
    double freq = (double)SDL_GetPerformanceFrequency();

    setupStart = SDL_GetPerformanceCounter();
    built = seatsService();
    if (embedLockstep) {
        for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
            if (seats[i].used && seats[i].cs != NULL) {
                seats[i].lockTick = clientSimGetNewestSnapshotTick(seats[i].cs);
            }
        }
    }

    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        HostSeat *hs = &seats[i];
        netStatus ns;
        if (!hs->used || hs->cs == NULL) continue;
        if (!hs->bot.brain.running || hs->wantBuild || hs->awaitTable) continue;
        if (clientSimGetConnectState(hs->cs) != CLIENT_CONNECT_CONNECTED) continue;
        ns = clientSimGetNetStatus(hs->cs);
        if (ns == netLobby || ns == netLobbyCountdown) continue;
        if (clientSimIsInLobby(hs->cs)) continue;
        if (MY_TANK(hs->cs) == NULL) continue;
        /* The whole game is paused: no think and no input (the server's
         * game does not tick); the connection stays alive in
         * seatsService. */
        if (clientSimGetServerPauseFlags(hs->cs) & SIM_PAUSE_FLAG_GAME) {
            continue;
        }

        hs->job.bot = &hs->bot;
        hs->job.sim = NULL;
        hs->job.needRemove = false;
        hs->job.hasInput = false;
        hs->job.wasKilled = false;
        hs->job.pendingCmdCount = 0;
        hs->job.pendingInternalMsgCount = 0;
        hs->pingCount = 0;
        hs->hasOrderStatus = false;
        hs->inputTick += 2;
        /* The bots are paused: no think, but a brake input, so the server
         * keeps getting this bot's input (and the server's child keeps its
         * lockstep fed), as a paused bot on the server does. */
        if (clientSimGetServerPauseFlags(hs->cs) & SIM_PAUSE_FLAG_BOTS) {
            pausedIndices[pausedCount++] = i;
            continue;
        }
        jobIndices[active++] = i;
    }
    for (i = 0; i < pausedCount; i++) {
        HostSeat *hs = &seats[pausedIndices[i]];
        botRunnerBrakeInput(&hs->job, hs->inputTick);
        if (hs->job.hasInput) {
            hs->recSeqOffset = hs->job.pkt1.tick - hs->inputTick;
            clientSimNetRecordInput(hs->cs, &hs->job.pkt1);
            clientSimNetSendInput(hs->cs, &hs->job.pkt2);
        }
    }
    botManagerSetHostActiveBots(poolUsed());

    runners = botWorkerPoolGetSize() + 1;
    if (optThreads > runners) runners = optThreads;
    lastTargetMs = hostTargetMs(runners, active);
    {
        /* The budget a new bot would get: one more than the bots this host
         * runs now. The brain picks its tier from this budget; the budget
         * does not depend on the tier. */
        uint64_t tickMs = SDL_GetTicks();
        if (hostCpuBudgetMilli == BOT_HOST_CPU_MILLI_UNKNOWN ||
            tickMs - hostCpuBudgetAtMs >= BOT_HOST_BUDGET_EVERY_MS) {
            double newBotMs = hostTargetMs(runners, poolUsed() + 1);
            hostCpuBudgetMilli = botHostCpuMilliBudget(
                newBotMs, (double)BOT_HOST_TICK_MS,
                SDL_GetNumLogicalCPUCores());
            hostCpuBudgetAtMs = tickMs;
        }
    }
    for (i = 0; i < active; i++) {
        HostSeat *hs = &seats[jobIndices[i]];
        int k;
        /* No host tier in the Bot Host program yet (0): each bot keeps the
         * per-bot tier rule. */
        botRunnerBeginTick(&hs->bot, lastTargetMs,
                           botManagerGetBrainTierOverride(), 0);
        if (hs->bot.brain.isFirst) anyFirst = true;
        /* The pool capture plan for the worker: the recorder's state and
         * the seat's round-robin place, the same count as the recorder's
         * below. When a seat goes between the think and the recorder the
         * count there can differ; then the recorder frees the capture or
         * makes it itself. */
        hs->poolExpr = hostRecSeatPoolPlan(
            hs->srv, servers[hs->srv].sync.man.debugMode, &hs->poolMode);
        hs->poolRrIndex = 0;
        hs->poolRrCount = 0;
        for (k = 0; k < active && hs->poolExpr != NULL; k++) {
            if (seats[jobIndices[k]].srv != hs->srv) continue;
            if (k < i) hs->poolRrIndex++;
            hs->poolRrCount++;
        }
    }

    if (anyFirst) botHostSetupNote(&hostSetup, nowMs());
    brainStart = SDL_GetPerformanceCounter();
    if (anyFirst) {
        for (i = 0; i < active; i++) hostThinkJob(jobIndices[i], NULL);
    } else if (active > 0) {
        botWorkerPoolRun(jobIndices, active, hostThinkJob, NULL);
    }
    brainEnd = SDL_GetPerformanceCounter();
    setupNear = botHostSetupNear(&hostSetup, nowMs());

    for (i = 0; i < active; i++) {
        HostSeat *hs = &seats[jobIndices[i]];
        BotJobCtx *j = &hs->job;
        int q;

        if (hs->bot.thinkCount > 0) hs->thinkMsSum += hs->bot.lastThinkMs;
        if (hs->bot.thinkCount != hs->bot.thinkCountSeen) {
            hs->bot.thinkCountSeen = hs->bot.thinkCount;
            hostThinkMsTotal += hs->bot.lastThinkMs;
        }

        for (q = 0; q < j->pendingInternalMsgCount; q++) {
            ClientCommand cmd;
            memset(&cmd, 0, sizeof(cmd));
            cmd.type = CMD_BOT_TEAM_MSG;
            SDL_strlcpy(cmd.u.botTeamMsg.text, j->pendingInternalMsg[q],
                        sizeof(cmd.u.botTeamMsg.text));
            clientSimSubmitCommand(hs->cs, &cmd);
            hs->teamMsgsOut++;
        }
        j->pendingInternalMsgCount = 0;

        if (j->needRemove) {
            /* The in-process crash rule: the seat goes back to the server,
             * whose bot pool then kicks the bot as it would its own. */
            BRAIN_ERROR("[bothost] bot %d: brain crashed %u ticks in a "
                        "row", (int)hs->seat,
                        (unsigned)hs->bot.consecutiveCrashes);
            seatClear(hs, "brain crashed");
            continue;
        }
        if (j->wasKilled) {
            hs->bot.wasKilled = true;
            /* Near a setup the stop is the setup's, not the bot's. */
            if (!setupNear) hs->bot.overrunCount++;
            hs->killCount++;
            continue;
        }
        if (j->hasInput) {
            hs->recSeqOffset = j->pkt1.tick - hs->inputTick;
            clientSimNetRecordInput(hs->cs, &j->pkt1);
            clientSimNetSendInput(hs->cs, &j->pkt2);
            for (q = 0; q < j->pendingCmdCount; q++) {
                clientSimSubmitCommand(hs->cs, &j->pendingCmds[q]);
            }
            for (q = 0; q < hs->pingCount; q++) {
                clientSimSubmitCommand(hs->cs, &hs->pings[q]);
            }
            if (hs->hasOrderStatus) {
                clientSimSubmitCommand(hs->cs, &hs->orderStatus);
            }
            if (botHostThinkOverran(hs->bot.lastThinkMs, lastTargetMs,
                                    setupNear)) {
                hs->bot.overrunCount++;
            }
        }
        j->pendingCmdCount = 0;
        hs->pingCount = 0;
        hs->hasOrderStatus = false;
    }

    /* The brain recordings: each seat that thought, in the order the
     * server would capture pools (round robin among one server's seats). */
    for (i = 0; i < active; i++) {
        HostSeat *hs = &seats[jobIndices[i]];
        int k, rrIndex = 0, rrCount = 0;
        char *poolBuf = hs->poolBuf;
        const char *poolDoneExpr = hs->poolDoneExpr;
        hs->poolBuf = NULL;
        hs->poolDoneExpr = NULL;
        if (!hs->used || hs->bot.brain.L == NULL || hs->job.wasKilled ||
            hs->job.needRemove) {
            free(poolBuf);
            continue;
        }
        for (k = 0; k < active; k++) {
            const HostSeat *o = &seats[jobIndices[k]];
            if (!o->used || o->srv != hs->srv) continue;
            if (k < i) rrIndex++;
            rrCount++;
        }
        hostRecSeatThink(jobIndices[i], hs->srv, hs->seat, hs->placeGen,
                         hs->inputTick + hs->recSeqOffset,
                         hs->startTick + hs->inputTick / 2u,
                         (float)hs->bot.lastThinkMs, hs->bot.brain.L,
                         &hs->bot.brain.overlay,
                         servers[hs->srv].sync.man.debugMode, rrIndex,
                         rrCount, poolBuf, poolDoneExpr);
    }
    hostRecService(nowMs());

    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        HostSeat *hs = &seats[i];
        if (!hs->used || hs->cs == NULL || !hs->bot.brain.running) continue;
        if (clientSimGetConnectState(hs->cs) != CLIENT_CONNECT_CONNECTED) continue;
        if (++hs->statsTick >= BOT_HOST_STATS_TICKS) {
            hs->statsTick = 0;
            seatSendStats(hs);
        }
    }

    /* Stopped for this join: no CPU readings. */
    if (!hostStopped()) {
        hostCpuValue = botHostCpuMeterSample(&hostCpuMeter, SDL_GetTicksNS(),
                                             hostThinkMsTotal,
                                             SDL_GetNumLogicalCPUCores(),
                                             poolUsed());
        if (hostFreeSeq == 0 || nowMs() - hostFreeAtMs >= BOT_HOST_FREE_MS) {
            hostFreeAtMs = nowMs();
            hostFreeValue = machineCpuFreeSample(&hostFreeMeter);
            hostFreeSeq++;
            if (hostFreeSeq == 0) hostFreeSeq = 1;
        }
    }

    sendEnd = SDL_GetPerformanceCounter();
    if (active > 0) {
        HostTickStats *ts = &tickStats;
        double before = (double)(brainStart - setupStart) * 1000.0 / freq;
        double brain = (double)(brainEnd - brainStart) * 1000.0 / freq;
        double after = (double)(sendEnd - brainEnd) * 1000.0 / freq;
        double total = before + brain + after;
        ts->ticks++;
        if (total > (double)BOT_HOST_TICK_MS) ts->over++;
        ts->sumTotal += total;
        ts->sumBefore += before;
        ts->sumBrain += brain;
        ts->sumAfter += after;
        ts->sumTarget += lastTargetMs;
        if (total > ts->maxTotal) ts->maxTotal = total;
        if (brain > ts->maxBrain) ts->maxBrain = brain;
        if (after > ts->maxAfter) ts->maxAfter = after;
        if (startLate > ts->startLateMax) ts->startLateMax = startLate;
        if (ts->ticks >= BOT_HOST_TICK_STATS_TICKS) {
            double n = (double)ts->ticks;
            HOST_EVENT("[bothost] ticks %u: %u over %d ms, longest "
                       "%.1f ms, avg %.1f ms (before the brains %.2f, "
                       "brains %.1f max %.1f, after %.2f max %.1f), "
                       "target avg %.1f ms, latest start %u ms",
                       (unsigned)ts->ticks, (unsigned)ts->over,
                       BOT_HOST_TICK_MS, ts->maxTotal, ts->sumTotal / n,
                       ts->sumBefore / n, ts->sumBrain / n, ts->maxBrain,
                       ts->sumAfter / n, ts->maxAfter, ts->sumTarget / n,
                       (unsigned)ts->startLateMax);
            memset(ts, 0, sizeof(*ts));
        }
    }
    /* A tick that built a brain or ran a first think has one-time setup
     * in it (the brain build, the recording's first file). Such a sample
     * is not the normal serial work. As the first sample it would seed the
     * average high and hold the budget at its 1 ms floor for many ticks,
     * so those ticks are left out. */
    if (!built && !anyFirst) {
        double serialMs = (double)(brainStart - setupStart);
        if (optBudgetLegacy) serialMs += (double)(sendEnd - brainEnd);
        serialMs = serialMs * 1000.0 / freq;
        serialMsEwma = botRunnerEwma(serialMsEwma, serialMs);
    }
}

/* ------------------------------------------------------------------ */
/* Arguments                                                           */
/* ------------------------------------------------------------------ */

#ifndef WINBOLO_BOTHOST_EMBED
static void printUsage(const char *prog) {
    fprintf(stderr,
            "Usage: %s --servers ADDR[:PORT],... [options]\n"
            "       %s --pool HOST[:PORT] --pool-key KEY|@FILE [options]\n"
            "Runs WinBoloDS servers' bots on this machine.\n"
            "  --servers LIST  the servers this host offers its slots to\n"
            "                  (required without --pool): ADDR[:PORT] entries\n"
            "                  split by commas, or @FILE, or a file name (one\n"
            "                  entry per line, # comments). PORT is the\n"
            "                  server's game port (default %d).\n"
            "  --pool HOST[:PORT]  join the bot pool of the tracker at this\n"
            "                  address (default port %d): the host learns the\n"
            "                  pool's servers from it, as well as --servers\n"
            "  --pool-key KEY|@FILE  the pool's key, %d to %d characters with\n"
            "                  no space, or a file that holds it\n"
            "  --pool-key-id N which of the tracker's pool keys this is, 1 to\n"
            "                  255 (default 1)\n"
            "  --region TEXT   this host's region for the pool, up to %d\n"
            "                  characters\n"
            "  --pool-code official|custom  the brains run for the pool's\n"
            "                  servers. official (default): only the brains of\n"
            "                  this host's own install; no brain file is taken\n"
            "                  from a server. custom: what each server's\n"
            "                  -bothost-code allows. --servers entries are not\n"
            "                  changed by it\n"
            "  --listen PORT   UDP port for the servers' queries and invites\n"
            "                  (default %d). List it in the server's -bothosts.\n"
            "  --slots N       bots this host runs at most, for all servers\n"
            "                  together (default: --slots-max); with a\n"
            "                  server that has dynamic slots, the bots it\n"
            "                  starts a game with\n"
            "  --slots-max N   with dynamic slots, the most bots the server\n"
            "                  may raise this host to (default: logical\n"
            "                  CPUs - 1, or --slots when that is larger, at\n"
            "                  most %d)\n"
            "  --cpu-reserve P the free CPU percent this host tries to keep:\n"
            "                  the server gives it no raise and no new bot\n"
            "                  that would take it under P; the bots may still\n"
            "                  push the CPU past it when no other place has\n"
            "                  room (default %d)\n"
            "  --threads N     brain threads (default: one per CPU core)\n"
            "  --key KEY       the servers' -bothostkey, when they have one\n"
            "  --name NAME     the name the server operators and players see\n"
            "                  (default: Bot Host)\n"
            "  --cachedir DIR  where the servers' brain files are kept\n"
            "                  (default: bothost_cache next to this program)\n"
            "  --record        let a -brain-debug server record the bots this\n"
            "                  host runs for it (default: nothing is recorded)\n"
            "  --record-min-free-gb N  with --record: only while the cache's\n"
            "                  disk has N GB free (default 50)\n"
            "  --budget-legacy on|off  on: the old think budget (the\n"
            "                  recorder's work and the server's 6 ms sim\n"
            "                  reserve come off each bot's budget). Default\n"
            "                  off\n"
            "  --quiet         print no event lines on stderr, only errors.\n"
            "                  With WINBOLO_LOG set the lines still go to the\n"
            "                  log file; without it they are recorded nowhere\n"
            "  --interactive   read commands from stdin, one per line: info\n"
            "                  (slots, servers, CPU, bot pool), help, quit\n"
            "                  (stops as Ctrl+C does). The answers go to\n"
            "                  stdout, with --quiet too\n",
            prog, prog, BOT_HOST_DEFAULT_SERVER_PORT, BOT_POOL_DEFAULT_PORT,
            BOT_POOL_KEY_MIN, BOT_POOL_KEY_MAX, BOT_POOL_REGION_LEN,
            BOT_HOST_DEFAULT_LISTEN_PORT, BOT_HOST_MAX_SLOTS,
            BOT_HOST_RAISE_RESERVE_PCT_DEFAULT);
}

static double optRecordMinFreeGb = 50.0;
/* --quiet: no INFO or WARN event lines on stderr. --interactive: commands
 * from stdin. */
static bool optQuiet;
static bool optInteractive;

/* v as a whole number (all of it, no text after the digits) into *out. */
static bool argLong(const char *v, long *out) {
    char *end = NULL;
    long n;
    if (v == NULL || v[0] == '\0') return false;
    errno = 0;
    n = strtol(v, &end, 10);
    if (errno != 0 || end == v || *end != '\0') return false;
    *out = n;
    return true;
}

/* v as a number (all of it) into *out. */
static bool argDouble(const char *v, double *out) {
    char *end = NULL;
    double n;
    if (v == NULL || v[0] == '\0') return false;
    errno = 0;
    n = strtod(v, &end);
    if (errno != 0 || end == v || *end != '\0') return false;
    *out = n;
    return true;
}

static bool parseArgs(int argc, char **argv) {
    int i;
    long n;
    bool haveServers = false;
    bool haveSlotsMax = false, haveSlots = false;
    bool havePool = false, havePoolKey = false;
    const char *poolOnly = NULL;   /* a pool option that needs --pool */
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            printUsage(argv[0]);
            return false;
        }
        if (strcmp(a, "--record") == 0) {
            recordAllowed = true;
            continue;
        }
        if (strcmp(a, "--quiet") == 0) {
            optQuiet = true;
            continue;
        }
        if (strcmp(a, "--interactive") == 0) {
            optInteractive = true;
            continue;
        }
        if (v == NULL) {
            fprintf(stderr, "%s needs a value\n", a);
            return false;
        }
        if (strcmp(a, "--servers") == 0) {
            char err[256];
            if (!botHostAddrListLoad(v, &optServers, err, sizeof(err))) {
                fprintf(stderr, "--servers: %s\n", err);
                return false;
            }
            haveServers = true;
        } else if (strcmp(a, "--server") == 0 || strcmp(a, "--port") == 0) {
            fprintf(stderr, "%s is gone: use --servers ADDR[:PORT],...\n", a);
            return false;
        } else if (strcmp(a, "--listen") == 0) {
            if (!argLong(v, &n) || n <= 0 || n > 65535) {
                fprintf(stderr, "bad port %s\n", v);
                return false;
            }
            optListenPort = (uint16_t)n;
        } else if (strcmp(a, "--slots") == 0) {
            if (!argLong(v, &n) || n < 1 || n > BOT_HOST_MAX_SLOTS) {
                fprintf(stderr, "--slots takes a whole number from 1 to %d, "
                                "not %s\n", BOT_HOST_MAX_SLOTS, v);
                return false;
            }
            optSlots = (int)n;
            haveSlots = true;
        } else if (strcmp(a, "--slots-max") == 0) {
            if (!argLong(v, &n) || n < 1 || n > BOT_HOST_MAX_SLOTS) {
                fprintf(stderr, "--slots-max takes a whole number from 1 to "
                                "%d, not %s\n", BOT_HOST_MAX_SLOTS, v);
                return false;
            }
            optSlotsMax = (int)n;
            haveSlotsMax = true;
        } else if (strcmp(a, "--cpu-reserve") == 0) {
            if (!botHostParsePercent(v, &optCpuReserve)) {
                fprintf(stderr, "--cpu-reserve takes 0 to 100\n");
                return false;
            }
        } else if (strcmp(a, "--threads") == 0) {
            if (!argLong(v, &n)) {
                fprintf(stderr, "--threads takes a whole number, not %s\n",
                        v);
                return false;
            }
            optThreads = n < 0 ? 0 : n > INT_MAX ? INT_MAX : (int)n;
        } else if (strcmp(a, "--key") == 0) {
            if (strlen(v) > JOIN_BOT_HOST_KEY_LEN) {
                fprintf(stderr, "--key takes up to %d characters\n",
                        JOIN_BOT_HOST_KEY_LEN);
                return false;
            }
            SDL_strlcpy(optKey, v, sizeof(optKey));
        } else if (strcmp(a, "--pool") == 0) {
            if (!botPoolParseHostPort(v, BOT_POOL_DEFAULT_PORT, optPoolHost,
                                      sizeof(optPoolHost), &optPoolPort)) {
                fprintf(stderr, "--pool takes HOST[:PORT], not %s\n", v);
                return false;
            }
            havePool = true;
        } else if (strcmp(a, "--pool-key") == 0) {
            /* The key is never printed, not in an error either. */
            char err[160];
            if (!botPoolKeyLoad(v, &optPoolKey, err, sizeof(err))) {
                fprintf(stderr, "--pool-key: %s\n", err);
                return false;
            }
            havePoolKey = true;
            poolOnly = a;
        } else if (strcmp(a, "--pool-key-id") == 0) {
            if (!botPoolParseKeyId(v, &optPoolKeyId)) {
                fprintf(stderr, "--pool-key-id takes a whole number from 1 "
                                "to 255, not %s\n", v);
                return false;
            }
            poolOnly = a;
        } else if (strcmp(a, "--region") == 0) {
            if (!botPoolRegionOk(v)) {
                fprintf(stderr, "--region takes up to %d characters with no "
                                "space, not %s\n", BOT_POOL_REGION_LEN, v);
                return false;
            }
            SDL_strlcpy(optPoolRegion, v, sizeof(optPoolRegion));
            poolOnly = a;
        } else if (strcmp(a, "--pool-code") == 0) {
            if (strcmp(v, "official") == 0) {
                optPoolOfficial = true;
            } else if (strcmp(v, "custom") == 0) {
                optPoolOfficial = false;
            } else {
                fprintf(stderr, "--pool-code takes official or custom, not "
                                "%s\n", v);
                return false;
            }
            poolOnly = a;
        } else if (strcmp(a, "--name") == 0) {
            SDL_strlcpy(optName, v, sizeof(optName));
        } else if (strcmp(a, "--cachedir") == 0) {
            SDL_strlcpy(optCacheDir, v, sizeof(optCacheDir));
        } else if (strcmp(a, "--budget-legacy") == 0) {
            if (strcmp(v, "on") == 0 || strcmp(v, "1") == 0) {
                optBudgetLegacy = true;
            } else if (strcmp(v, "off") == 0 || strcmp(v, "0") == 0) {
                optBudgetLegacy = false;
            } else {
                fprintf(stderr, "--budget-legacy takes on or off\n");
                return false;
            }
        } else if (strcmp(a, "--record-min-free-gb") == 0) {
            if (!argDouble(v, &optRecordMinFreeGb)) {
                fprintf(stderr, "--record-min-free-gb takes a number, not "
                                "%s\n", v);
                return false;
            }
            if (optRecordMinFreeGb < 0.0) optRecordMinFreeGb = 0.0;
        } else {
            fprintf(stderr, "unknown option %s\n", a);
            printUsage(argv[0]);
            return false;
        }
        i++;
    }
    if (havePool && !havePoolKey) {
        fprintf(stderr, "--pool needs --pool-key KEY|@FILE\n");
        return false;
    }
    if (!havePool && poolOnly != NULL) {
        fprintf(stderr, "%s needs --pool HOST[:PORT]\n", poolOnly);
        return false;
    }
    hostPoolOn = havePool;
    if (!haveServers && !havePool) {
        fprintf(stderr, "--servers or --pool is required\n");
        printUsage(argv[0]);
        return false;
    }
    if (optCacheDir[0] == '\0') {
        const char *base = SDL_GetBasePath();
        SDL_snprintf(optCacheDir, sizeof(optCacheDir), "%sbothost_cache",
                     base != NULL ? base : "");
    }
    {
        /* Cache paths use '/' throughout; drop a trailing separator. */
        size_t n = strlen(optCacheDir);
        char *c;
        for (c = optCacheDir; *c != '\0'; c++) {
            if (*c == '\\') *c = '/';
        }
        while (n > 1 && optCacheDir[n - 1] == '/') optCacheDir[--n] = '\0';
    }
    if (!brainRecMakeAbsolute(optCacheDir, sizeof(optCacheDir))) {
        fprintf(stderr, "--cachedir %s: cannot make it a full path\n",
                optCacheDir);
        return false;
    }
    if (optName[0] == '\0') {
        /* Every player sees the name, so the computer's own name is used
         * only when the owner gives it with --name. */
        SDL_strlcpy(optName, "Bot Host", sizeof(optName));
    }
    SDL_strlcpy(optStatsName, optName, sizeof(optStatsName));
    if (haveSlotsMax && haveSlots && optSlotsMax < optSlots) {
        fprintf(stderr, "--slots-max %d is below --slots %d: the most bots "
                        "cannot be fewer than the start\n", optSlotsMax,
                optSlots);
        return false;
    }
    botHostSlotsResolve(haveSlots ? optSlots : 0, optSlotsMax,
                        SDL_GetNumLogicalCPUCores(), &optSlots,
                        &optSlotsMax);
    if (optSlotsMax < optSlots) optSlotsMax = optSlots;
    return true;
}

#endif /* !WINBOLO_BOTHOST_EMBED */

/* ------------------------------------------------------------------ */
/* Main                                                                */
/* ------------------------------------------------------------------ */

#ifndef WINBOLO_BOTHOST_EMBED
static bool openListenSocket(void) {
    BoloAddr a;
    listenSock = createUdpSocket(true, &listenFamily);
    if (listenSock == INVALID_SOCKET) return false;
    boloAddrAny(listenFamily, optListenPort, &a);
    if (bind(listenSock, (const struct sockaddr *)&a.ss, a.len) != 0) {
        closesocket(listenSock);
        listenSock = INVALID_SOCKET;
        return false;
    }
#ifdef _WIN32
    {
        /* An announce to a server that is not running yet comes back as an
         * ICMP "port unreachable", which Windows would report on the next
         * receive. It means nothing here. */
        BOOL off = FALSE;
        DWORD got = 0;
        (void)WSAIoctl(listenSock, _WSAIOW(IOC_VENDOR, 12), &off, sizeof(off),
                       NULL, 0, &got, NULL, NULL);
    }
#endif
    return true;
}

/* ------------------------------------------------------------------ */
/* The console (--interactive)                                         */
/* ------------------------------------------------------------------ */

/* When the main loop started, for info's running time. */
static Uint64 hostStartTicks;

/* Whole lines from the reader thread to the main loop, oldest first. The
 * reader waits while the queue is full, so no line is lost. */
#define CONSOLE_QUEUE_LEN 8
typedef struct {
    char line[BOT_HOST_CONSOLE_LINE_MAX + 1];
    bool overlong;
} ConsoleLine;
static SDL_Mutex  *consoleLock;
static ConsoleLine consoleQueue[CONSOLE_QUEUE_LEN];   /* consoleLock */
static int         consoleHead, consoleCount;         /* consoleLock */

/* The reader thread: one whole line. */
static void consoleOnLine(void *ctx, const char *line, bool overlong) {
    (void)ctx;
    for (;;) {
        SDL_LockMutex(consoleLock);
        if (consoleCount < CONSOLE_QUEUE_LEN) {
            ConsoleLine *c = &consoleQueue[(consoleHead + consoleCount) %
                                           CONSOLE_QUEUE_LEN];
            SDL_strlcpy(c->line, line, sizeof(c->line));
            c->overlong = overlong;
            consoleCount++;
            SDL_UnlockMutex(consoleLock);
            return;
        }
        SDL_UnlockMutex(consoleLock);
        SDL_Delay(5);
    }
}

/* The reader thread. It reads fd 0 (the stdin handle on Windows) itself
 * and not through stdio: a thread blocked in a stdio read holds the
 * stream's lock, and on some C libraries exit then waits for it while it
 * flushes the streams. Nothing waits for this thread: it is detached, and
 * the process ends while it is blocked in its read. At the end of the
 * input (or a read error) it ends, and the host runs on. */
static int SDLCALL consoleReader(void *data) {
    BotHostConsoleSplit split;
    char buf[512];
    (void)data;
    botHostConsoleSplitInit(&split);
    for (;;) {
#ifdef _WIN32
        DWORD got = 0;
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        if (in == NULL || in == INVALID_HANDLE_VALUE ||
            !ReadFile(in, buf, (DWORD)sizeof(buf), &got, NULL) || got == 0) {
            break;
        }
#else
        ssize_t got = read(0, buf, sizeof(buf));
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
#endif
        botHostConsoleSplitFeed(&split, buf, (size_t)got, consoleOnLine,
                                NULL);
    }
    botHostConsoleSplitEnd(&split, consoleOnLine, NULL);
    return 0;
}

/* True when the program was started with a stdin. main asks this before
 * anything else runs: with fd 0 closed (not /dev/null), the next descriptor
 * the program opens gets the number 0, and the reader would take what comes
 * in on it as commands. */
static bool consoleStdinIsOpen(void) {
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    return in != NULL && in != INVALID_HANDLE_VALUE;
#else
    return fcntl(0, F_GETFD) != -1;
#endif
}

static bool consoleStart(void) {
    SDL_Thread *t;
    consoleLock = SDL_CreateMutex();
    if (consoleLock == NULL) return false;
    t = SDL_CreateThread(consoleReader, "bothost-console", NULL);
    if (t == NULL) return false;
    SDL_DetachThread(t);
    return true;
}

/* The text of one info answer, built whole so it prints as one block. */
typedef struct {
    char   buf[8192];
    size_t len;
} InfoText;

static void infoAdd(InfoText *t, SDL_PRINTF_FORMAT_STRING const char *fmt,
                    ...) SDL_PRINTF_VARARG_FUNC(2);
static void infoAdd(InfoText *t, const char *fmt, ...) {
    va_list ap;
    int n;
    if (t->len >= sizeof(t->buf) - 1) return;
    va_start(ap, fmt);
    n = SDL_vsnprintf(t->buf + t->len, sizeof(t->buf) - t->len, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    t->len += (size_t)n;
    if (t->len > sizeof(t->buf) - 1) t->len = sizeof(t->buf) - 1;
}

/* A CPU percent byte of this host (hostCpuValue, hostFreeValue) as text:
 * 0 to 100, BOT_HOST_CPU_UNDER_ONE, or any other value for unknown
 * (BOT_HOST_CPU_UNKNOWN, MACHINE_CPU_FREE_UNKNOWN). */
static void infoCpuByte(uint8_t v, char *out, size_t cap) {
    if (v == BOT_HOST_CPU_UNDER_ONE) {
        SDL_strlcpy(out, "<1% of this machine's CPU", cap);
    } else if (v > 100) {
        SDL_strlcpy(out, "unknown", cap);
    } else {
        SDL_snprintf(out, cap, "%u%% of this machine's CPU", (unsigned)v);
    }
}

/* A per-bot value (thousandths of a percent) as text. */
static void infoCpuMilli(uint32_t milli, char *out, size_t cap) {
    char pct[16];
    if (milli == BOT_HOST_CPU_MILLI_UNKNOWN) {
        SDL_strlcpy(out, "unknown", cap);
        return;
    }
    botHostCpuFormatMilli(milli, pct, sizeof(pct));
    SDL_snprintf(out, cap, "%s%% of this machine's CPU", pct);
}

/* The state of server i, in the words of the host's event lines. */
static void infoServerState(int i, char *out, size_t cap) {
    const HostServer *sv = &servers[i];
    if (sv->refused) {
        SDL_strlcpy(out, "refused the key, not tried again", cap);
    } else if (sv->poolWait) {
        uint64_t until = hostSet.e[i].refusedUntilMs, now = SDL_GetTicks();
        unsigned min = until > now
                           ? (unsigned)((until - now + 59999u) / 60000u) : 0u;
        SDL_snprintf(out, cap, "refused this host's pool proof, tried again "
                               "in %u min", min);
    } else if (!sv->resolved) {
        SDL_strlcpy(out, "cannot resolve the name", cap);
    } else if (sv->state == CTL_CONNECTED) {
        SDL_snprintf(out, cap, "connected, ping %u ms", (unsigned)sv->rttMs);
        if (sv->limHello) {
            size_t n = strlen(out);
            SDL_snprintf(out + n, cap - n, ", dynamic slots");
        }
    } else if (sv->state == CTL_JOINING) {
        SDL_strlcpy(out, "connecting", cap);
    } else if (svShadowed(sv)) {
        SDL_strlcpy(out, "the same server as another entry", cap);
    } else {
        SDL_strlcpy(out, "not connected, waiting for an invite", cap);
    }
}

/* info: the host's state now, one item a line ("Label: value"). */
static void consolePrintInfo(void) {
    static InfoText t;
    char a[160], b[160];
    uint64_t up = (SDL_GetTicks() - hostStartTicks) / 1000u;
    int i, shown = 0;

    t.len = 0;
    t.buf[0] = '\0';
    infoAdd(&t, "Bot Host: \"%s\"\n", optName);
    if (up < 60) {
        infoAdd(&t, "Running for: %u s\n", (unsigned)up);
    } else if (up < 3600) {
        infoAdd(&t, "Running for: %u min %u s\n", (unsigned)(up / 60),
                (unsigned)(up % 60));
    } else {
        infoAdd(&t, "Running for: %u h %u min\n", (unsigned)(up / 3600),
                (unsigned)(up / 60 % 60));
    }
    infoAdd(&t, "Listening on: UDP port %u\n", (unsigned)optListenPort);
    infoAdd(&t, "Slots used: %d/%d\n", poolUsed(), hostCeiling());
    infoAdd(&t, "Slots free: %d\n", poolFree());
    infoAdd(&t, "Slots: %d (--slots); with dynamic slots up to %d "
                "(--slots-max)\n", optSlots, optSlotsMax);
    for (i = 0; i < serverCount; i++) {
        const HostServer *sv = &servers[i];
        int n = poolUsedFor(i);
        if (sv->vacant) continue;
        infoServerState(i, a, sizeof(a));
        infoAdd(&t, "Server: %s, %s, %s, %d bot%s\n", sv->label, a,
                !sv->fromList ? "from the bot pool"
                : (hostPoolOn && hostSet.e[i].inPool)
                    ? "from --servers and the bot pool"
                    : "from --servers",
                n, n == 1 ? "" : "s");
        shown++;
    }
    if (shown == 0) infoAdd(&t, "Server: none\n");
    infoCpuByte(hostCpuValue, a, sizeof(a));
    infoAdd(&t, "CPU of the bots: %s\n", a);
    infoCpuByte(hostFreeValue, a, sizeof(a));
    infoAdd(&t, "Free CPU: %s\n", a);
    infoAdd(&t, "Keep CPU free: %d%% (--cpu-reserve)\n", optCpuReserve);
    infoCpuMilli(hostCpuMeter.perBotMilli, a, sizeof(a));
    infoAdd(&t, "CPU per bot, measured: %s\n", a);
    infoCpuMilli(hostCpuBudgetMilli, a, sizeof(a));
    infoAdd(&t, "CPU per bot, full budget: %s\n", a);
    if (!hostPoolOn) {
        infoAdd(&t, "Bot pool: off\n");
    } else {
        if (hostPool.haveList) {
            SDL_snprintf(b, sizeof(b), ", it lists %u server%s",
                         (unsigned)hostPool.list.count,
                         hostPool.list.count == 1 ? "" : "s");
        } else {
            b[0] = '\0';
        }
        infoAdd(&t, "Bot pool: %s:%u, %s%s\n", optPoolHost,
                (unsigned)optPoolPort,
                hostPool.haveSession ? "registered" : "not registered",
                b);
    }
    if (!recordAllowed) {
        infoAdd(&t, "Brain recordings: off\n");
    } else {
        infoAdd(&t, "Brain recordings: %s/recordings (only while %.0f GB "
                    "are free)\n", optCacheDir, optRecordMinFreeGb);
    }
    fputs(t.buf, stdout);
    fflush(stdout);
}

/* One line from stdin, on the main loop. */
static void consoleRun(const ConsoleLine *c) {
    char word[BOT_HOST_CONSOLE_LINE_MAX + 1];
    char out[BOT_HOST_CONSOLE_LINE_MAX + 80];
    if (c->overlong) {
        fputs(botHostConsoleOverlongText(), stdout);
        fflush(stdout);
        return;
    }
    switch (botHostConsoleParse(c->line, word, sizeof(word))) {
    case BOT_HOST_CMD_NONE:
        return;
    case BOT_HOST_CMD_QUIT:
        fputs("Stopping the Bot Host\n", stdout);
        fflush(stdout);
        hostQuit = 1;
        return;
    case BOT_HOST_CMD_INFO:
        consolePrintInfo();
        return;
    case BOT_HOST_CMD_HELP:
        fputs(botHostConsoleHelpText(), stdout);
        fflush(stdout);
        return;
    case BOT_HOST_CMD_UNKNOWN:
    default:
        botHostConsoleUnknownText(word, out, sizeof(out));
        fputs(out, stdout);
        fflush(stdout);
        return;
    }
}

/* The main loop: run the lines the reader thread has handed over. After a
 * quit the rest are not run. */
static void consoleService(void) {
    ConsoleLine got[CONSOLE_QUEUE_LEN];
    int i, n;
    if (consoleLock == NULL) return;
    SDL_LockMutex(consoleLock);
    n = consoleCount;
    for (i = 0; i < n; i++) {
        got[i] = consoleQueue[(consoleHead + i) % CONSOLE_QUEUE_LEN];
    }
    consoleHead = (consoleHead + n) % CONSOLE_QUEUE_LEN;
    consoleCount = 0;
    SDL_UnlockMutex(consoleLock);
    for (i = 0; i < n && !hostQuit; i++) consoleRun(&got[i]);
}

int main(int argc, char *argv[]) {
    uint32_t nextTick;
    int i;
    /* Asked first, before the program opens any descriptor of its own. */
    const bool stdinOpen = consoleStdinIsOpen();

    /* The game's built-in Bot Host as a child process (bothost_child.h). */
    if (botHostChildWanted(argc, argv)) return botHostChildMain(argc, argv);

    bolo_srand((uint64_t)time(NULL) ^ (uint64_t)getpid());
    sentryInit("WinBoloBotHost", argc, argv);
    atexit(sentryClose);

    if (!parseArgs(argc, argv)) return 1;
    /* --quiet: from here on only ERROR lines print on stderr. */
    if (optQuiet) wb_log_set_console(false);
    if (optInteractive && !stdinOpen) {
        HOST_WARN("[bothost] --interactive: stdin is closed; no commands "
                  "are read");
        optInteractive = false;
    }
    /* This computer's id and the salts answered before, read now, so two
     * programs on one computer both answer a new salt. */
    (void)machineIdInit();

    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);
#ifdef SIGBREAK
    signal(SIGBREAK, signalHandler);
#endif
#ifdef SIGPIPE
    /* --interactive answers on stdout. With stdout a pipe whose reader has
     * gone, the write then fails and the host runs on; left at its default,
     * the signal would end the host at its next answer. */
    if (optInteractive) signal(SIGPIPE, SIG_IGN);
#endif

    if (!SDL_Init(0)) {
        HOST_ERROR("Error: SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    wb_log_init("WinBolo", "WinBoloBotHost", "winbolo-bothost.log");
    atexit(wb_log_shutdown);

    botHostCpuMeterInit(&hostCpuMeter);
    machineCpuFreeInit(&hostFreeMeter);
    if (!serverSimBotPoolInit(optThreads)) {
        BRAIN_ERROR("Error: cannot start %d brain threads", optThreads);
        return 1;
    }
    prefsInit("WinBolo.json");
    if (!clientMutexCreate()) {
        HOST_ERROR("Error: failed to create client mutex");
        return 1;
    }
    guiMessageSetHandler(hostMessageHandler);
    langSetup();
    if (bolo_net_init() != 0) {
        HOST_ERROR("Error: network start failed");
        return 1;
    }
    if (!openListenSocket()) {
        HOST_ERROR("Error: cannot listen on UDP port %u (another "
                   "program may use it; see --listen)",
                   (unsigned)optListenPort);
        return 1;
    }

    memset(seats, 0, sizeof(seats));
    memset(servers, 0, sizeof(servers));
    botPoolSetInit(&hostSet);
    /* With a pool every place exists from the start, most of them empty:
     * the --servers entries take theirs first, and the servers of the
     * pool's list fill the rest as they come. */
    serverCount = hostPoolOn ? BOT_HOST_MAX_SERVERS : optServers.count;
    for (i = 0; i < serverCount; i++) {
        HostServer *sv = &servers[i];
        if (i >= optServers.count) {
            svInitVacant(sv);
            continue;
        }
        svInit(sv, optServers.e[i].host,
               optServers.e[i].port != 0 ? optServers.e[i].port
                                         : BOT_HOST_DEFAULT_SERVER_PORT,
               true);
        if (hostPoolOn) {
            /* Its place in the pool's set; svResolve gives it the address
             * the pool's list is matched by. */
            static const uint8_t none[4] = { 0, 0, 0, 0 };
            (void)botPoolSetAddListed(&hostSet, none, 0);
        }
        (void)svResolve(sv);
    }

    HOST_EVENT("[bothost] WinBoloBotHost \"%s\": %d slots for %d "
               "server%s%s, listening on UDP port %u; with dynamic slots "
               "up to %d, trying to keep %d%% CPU free",
               optName, optSlots, optServers.count,
               optServers.count == 1 ? "" : "s",
               hostPoolOn ? " and the servers of the bot pool" : "",
               (unsigned)optListenPort, optSlotsMax, optCpuReserve);
    for (i = 0; i < optServers.count; i++) {
        HOST_EVENT("[bothost]   server %s", servers[i].label);
    }
    if (hostPoolOn) hostPoolStart();
    BRAIN_EVENT("[bothost] brain cache: %s", optCacheDir);
    if (!recordAllowed) {
        HOST_EVENT("[bothost] brain recordings: off (--record lets a "
                   "-brain-debug server record the bots it has here)");
    } else {
        /* Brain recordings for -brain-debug servers. print2 starts off and
         * is turned on per block (its log goes into the block's folder);
         * the jsonl log is not recorded here. */
        static const HostRecIo io = { recIoSendEvent, recIoBulkIdle,
                                      recIoBulkSend, recIoBulkWide,
                                      recIoBulkAcked };
        char recRoot[600];
        SDL_snprintf(recRoot, sizeof(recRoot), "%s/recordings", optCacheDir);
        luaBrainsSetDebugParts(0, 1, 1, 0);
        hostRecInit(optCacheDir, optName, optRecordMinFreeGb, &io);
        luaBrainsSetExtraWriteRoot(recRoot);
        HOST_EVENT("[bothost] brain recordings: %s (only while %.0f GB "
                   "are free)", recRoot, optRecordMinFreeGb);
    }

    hostStartTicks = SDL_GetTicks();
    if (optInteractive) {
        if (!consoleStart()) {
            HOST_ERROR("Error: cannot start the --interactive reader: %s",
                       SDL_GetError());
            return 1;
        }
        fputs("Type help for the list of commands\n", stdout);
        fflush(stdout);
    }

    nextTick = nowMs();
    while (!hostQuit) {
        uint32_t t;
        bool anyUsable = false;
        consoleService();
        if (hostQuit) break;
        hostPoolService();
        listenReceive();
        for (i = 0; i < serverCount; i++) {
            ctlReceive(&servers[i]);
            ctlService(&servers[i]);
            if (!servers[i].refused) anyUsable = true;
        }
        hostRecPumpUploads();
        /* In a pool the host stays up with no usable server, and with no
         * server at all: the tracker may send one at any time. */
        if (!anyUsable && !hostPoolOn) {
            HOST_ERROR("[bothost] every server refused this host");
            break;
        }
        t = nowMs();
        if ((int32_t)(t - nextTick) >= 0) {
            hostTick(t - nextTick);
            nextTick += BOT_HOST_TICK_MS;
            /* After a long stall, start counting again from now. */
            if ((int32_t)(t - nextTick) > 10 * BOT_HOST_TICK_MS) {
                nextTick = t + BOT_HOST_TICK_MS;
            }
        }
        announceService();
        SDL_Delay(1);
    }

    HOST_EVENT("[bothost] stopping");
    clearSeats(-1, "the host stops");
    hostRecShutdown();
    for (i = 0; i < serverCount; i++) {
        bulkSenderReset(&servers[i].recBulk);
        ctlSendQuit(&servers[i]);
        ctlCloseSocket(&servers[i]);
        syncReset(&servers[i].sync);
    }
    hostPoolStop();
    if (listenSock != INVALID_SOCKET) closesocket(listenSock);

    clientMutexDestroy();
    langCleanup();
    serverSimBotPoolDestroy();
    SDL_Quit();
    return hostQuit ? 0 : 2;
}
#endif /* !WINBOLO_BOTHOST_EMBED */

/* ------------------------------------------------------------------ */
/* The Bot Host inside a client                                        */
/* ------------------------------------------------------------------ */

#ifdef WINBOLO_BOTHOST_EMBED

static SDL_Thread   *embedThread;
static SDL_AtomicInt embedStop;
static SDL_AtomicInt *hostBuildStopFlag(void) { return &embedStop; }
static SDL_AtomicInt embedAlive;      /* the thread runs its loop */
static SDL_AtomicInt embedConnected;  /* the control connection is up */
static SDL_AtomicInt embedSlotsNow;
static SDL_AtomicInt embedUsedNow;
static SDL_AtomicInt embedRefusedNow;
static bool          embedSendQuit;
static double        embedRecordMinFreeGb = 50.0;
/* recordAllowed as it was when this host started: it set the recording up. */
static bool          embedRecordOn;
static int           embedSavedParts[4];

/* The longest a brain's chunk run and capacity() may take together when
 * this host asks a brain how many bots it can run. It runs on the host's
 * thread, not the game's, and a stop of the host ends it at once
 * (embedStop), so the limit is generous: a slow computer must not lose a
 * stock brain's answer. */
#define BOT_HOST_CAPACITY_BUDGET_MS 10000u

static int embedCapacityFor(const HostServer *sv, int *lessOut) {
    BrainMachineInfo machine;
    const BrainSyncBrain *br = NULL;
    char path[512];
    int cap = BRAIN_CAPACITY_UNKNOWN;

    *lessOut = 0;
    hostProgressNote();

    brainCapacityGetMachine(&machine);
    if (sv->sync.haveManifest && sv->sync.release &&
        sv->sync.brainStatus != BOT_HOST_BRAIN_NOTE_SAME) {
        /* Release mode with a brain of its own: that brain answers. */
        if (syncInstallInitPath(&sv->sync, sv->sync.runBrain, path,
                                sizeof(path))) {
            cap = luaBrainQueryCapacityLimited(path, sv->sync.runBrain,
                                               BOT_HOST_CAPACITY_BUDGET_MS,
                                               &embedStop);
            if (cap >= 0) {
                int less = brainCapacityLookupNameLess(sv->sync.runBrain);
                if (less > cap) *lessOut = less;
            }
        }
    } else if (sv->sync.haveManifest) {
        /* Only the ticket's own brain: one not in the list gives the
         * default answer. */
        br = brainSyncFindBrain(&sv->sync.man, embedBrain);
    }
    if (br != NULL && syncBrainInitPath(&sv->sync, br, path, sizeof(path))) {
        /* The answer is kept by brain name and version, so the brain is
         * asked once. */
        cap = luaBrainQueryCapacityLimited(path, br->name,
                                           BOT_HOST_CAPACITY_BUDGET_MS,
                                           &embedStop);
        /* The brain's "less capacity" top, kept beside its answer. */
        if (cap >= 0) {
            int less = brainCapacityLookupNameLess(br->name);
            if (less > cap) *lessOut = less;
        }
    }
    hostProgressNote();
    if (cap < 0) cap = brainCapacityDefault(&machine);
    if (cap > BOT_HOST_MAX_SLOTS) cap = BOT_HOST_MAX_SLOTS;
    if (cap < 0) cap = 0;
    return cap;
}

static void embedPublish(void) {
    int i, connected = 0;
    for (i = 0; i < serverCount; i++) {
        if (servers[i].state == CTL_CONNECTED) connected = 1;
    }
    SDL_SetAtomicInt(&embedConnected, connected);
    SDL_SetAtomicInt(&embedSlotsNow, optSlots);
    SDL_SetAtomicInt(&embedUsedNow, poolUsed());
    SDL_SetAtomicInt(&embedRefusedNow, embedRefused ? 1 : 0);
}

/* --lockstep: the brains think when every seat in a game has a snapshot
 * newer than the one they last thought on, so each server tick gets one
 * think. With no seat in a game, or when a snapshot is late (a seat
 * joins, the server waits in its lobby), the 20 ms clock rules: at most
 * LOCKSTEP_MAX_WAIT_MS after the last think. The sockets are drained
 * here only (clientSimNetDrainSnapshots); the transport's own tick still
 * runs once a think, in seatsService. */
#define LOCKSTEP_MAX_WAIT_MS (2 * BOT_HOST_TICK_MS)
static bool lockstepDue(uint32_t sinceLastMs) {
    int i, fresh = 0, stale = 0;
    for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
        HostSeat *hs = &seats[i];
        netStatus ns;
        if (!hs->used || hs->cs == NULL) continue;
        if (clientSimGetConnectState(hs->cs) != CLIENT_CONNECT_CONNECTED) {
            continue;
        }
        ns = clientSimGetNetStatus(hs->cs);
        if (ns == netLobby || ns == netLobbyCountdown) continue;
        if (clientSimIsInLobby(hs->cs)) continue;
        clientSimNetDrainSnapshots(hs->cs);
        if (clientSimGetNewestSnapshotTick(hs->cs) != hs->lockTick) {
            fresh++;
        } else {
            stale++;
        }
    }
    if (fresh > 0 && stale == 0) return true;
    if (fresh + stale == 0) return sinceLastMs >= BOT_HOST_TICK_MS;
    return sinceLastMs >= LOCKSTEP_MAX_WAIT_MS;
}

/* The host's thread: a new brain name for the server's bots
 * (botHostInprocSetBrain). The offer, the capacity answer and, in release
 * mode, the brain this host runs for them are worked out again; the host
 * is not restarted. */
static void embedBrainTake(void) {
    char name[BOT_HOST_BRAIN_NAME_LEN];
    bool have;
    int i;
    SDL_LockSpinlock(&embedBrainLock);
    have = embedBrainNextHave;
    if (have) SDL_strlcpy(name, embedBrainNext, sizeof(name));
    embedBrainNextHave = false;
    SDL_UnlockSpinlock(&embedBrainLock);
    if (!have || strcmp(name, embedBrain) == 0) return;
    HOST_EVENT("[bothost] Bot Host \"%s\": the server's bots now run brain "
               "\"%s\" (was \"%s\")", optName, name, embedBrain);
    SDL_strlcpy(embedBrain, name, sizeof(embedBrain));
    embedCapacityGen = 0;
    for (i = 0; i < serverCount; i++) {
        HostServer *sv = &servers[i];
        HostSync *hs = &sv->sync;
        if (hs->haveManifest && hs->release) {
            hs->brainStatus = (uint8_t)syncReleasePick(
                hs, syncServerBrain(hs), hs->runBrain, sizeof(hs->runBrain));
            if (sv->state == CTL_CONNECTED) syncSendBrainNotes(sv);
        }
    }
}

static int SDLCALL embedThreadFn(void *arg) {
    uint32_t nextTick = nowMs();
    uint32_t lastTickMs = nextTick;
    int i;
    (void)arg;

    for (i = 0; i < serverCount; i++) ctlStartJoin(&servers[i]);
    while (!SDL_GetAtomicInt(&embedStop)) {
        uint32_t t;
        bool anyUsable = false;
        embedBrainTake();
        hostProgressNote();
        for (i = 0; i < serverCount; i++) {
            ctlReceive(&servers[i]);
            ctlService(&servers[i]);
            if (!servers[i].refused) anyUsable = true;
        }
        hostRecPumpUploads();
        if (!anyUsable) {
            HOST_WARN("[bothost] Bot Host \"%s\": the server refused it",
                      optName);
            break;
        }
        t = nowMs();
        if (embedLockstep) {
            /* A lockstep tick has no schedule, so no late start. */
            if (lockstepDue(t - lastTickMs)) {
                hostTick(0);
                lastTickMs = t;
            }
        } else if ((int32_t)(t - nextTick) >= 0) {
            hostTick(t - nextTick);
            nextTick += BOT_HOST_TICK_MS;
            if ((int32_t)(t - nextTick) > 10 * BOT_HOST_TICK_MS) {
                nextTick = t + BOT_HOST_TICK_MS;
            }
        }
        embedPublish();
        SDL_Delay(1);
    }

    /* Stop: give every bot back at once. A normal stop tells the server
     * (each bot connection's quit, then the host's); a vanish says
     * nothing, as a crash would, and the server times the host out. */
    if (embedSendQuit) {
        clearSeats(-1, "the player left");
    } else {
        /* Only for a program that ends next: the bot connections are
         * left as they are, so none sends its quit. */
        for (i = 0; i < BOT_HOST_MAX_SLOTS; i++) {
            if (seats[i].used) seatDestroyBrain(&seats[i]);
        }
    }
    hostRecShutdown();
    for (i = 0; i < serverCount; i++) {
        bulkSenderReset(&servers[i].recBulk);
        if (embedSendQuit) ctlSendQuit(&servers[i]);
        ctlCloseSocket(&servers[i]);
        syncReset(&servers[i].sync);
    }
    syncSessionEnd();
    embedPublish();
    SDL_SetAtomicInt(&embedConnected, 0);
    SDL_SetAtomicInt(&embedUsedNow, 0);
    SDL_SetAtomicInt(&embedAlive, 0);
    return 0;
}

int botHostEmbedDefaultSlots(void) {
    BrainMachineInfo machine;
    int n;
    brainCapacityGetMachine(&machine);
    n = brainCapacityDefault(&machine);
    if (n > BOT_HOST_MAX_SLOTS) n = BOT_HOST_MAX_SLOTS;
    return n;
}

bool botHostInprocStart(const BotHostEmbedConfig *cfg) {
    /* As main() does: the id and the answered salts, read once. */
    (void)machineIdInit();
    HostServer *sv;
    size_t n;
    char *c;

    if (cfg == NULL || cfg->serverHost == NULL || cfg->ticket == NULL) {
        return false;
    }
    if (embedThread != NULL) botHostInprocStop(true);

    memset(seats, 0, sizeof(seats));
    memset(servers, 0, sizeof(servers));
    memset(optKey, 0, sizeof(optKey));
    optListenPort = 0;
    listenSock = INVALID_SOCKET;
    serialMsEwma = 0.0;
    lastTargetMs = 0.0;
    hostThinkMsTotal = 0.0;
    botHostCpuMeterInit(&hostCpuMeter);
    hostCpuValue = (uint8_t)BOT_HOST_CPU_UNKNOWN;
    machineCpuFreeInit(&hostFreeMeter);
    hostFreeValue = (uint8_t)MACHINE_CPU_FREE_UNKNOWN;
    hostFreeSeq = 0;
    hostFreeAtMs = 0;
    embedPlayer = cfg->player;
    memcpy(embedTicket, cfg->ticket, sizeof(embedTicket));
    SDL_strlcpy(embedBrain, cfg->brain != NULL ? cfg->brain : "",
                sizeof(embedBrain));
    SDL_LockSpinlock(&embedBrainLock);
    embedBrainNextHave = false;
    SDL_UnlockSpinlock(&embedBrainLock);
    embedSlotsFixed = cfg->slots > 0 ? cfg->slots : 0;
    if (embedSlotsFixed > BOT_HOST_MAX_SLOTS) embedSlotsFixed = BOT_HOST_MAX_SLOTS;
    embedCapacityGen = 0;
    embedRefused = false;
    /* A new join: the player is asked again if the server sends code.
     * The server's own child takes the server's code: its operator chose
     * it. */
    SDL_SetAtomicInt(&embedConsent, embedDsChild
                                        ? BOT_HOST_EMBED_CONSENT_YES
                                        : BOT_HOST_EMBED_CONSENT_NONE);
    /* A new join: the host runs as normal, and the server checks again. */
    botHostRunJoin(&embedRun);
    SDL_SetAtomicInt(&embedSameServerNow, 0);
    embedSendQuit = true;
    if (cfg->recordMinFreeGb > 0.0) embedRecordMinFreeGb = cfg->recordMinFreeGb;
    /* Until the brain's own answer comes with its files: the default. */
    optSlots = embedSlotsFixed > 0 ? embedSlotsFixed : botHostEmbedDefaultSlots();
    SDL_strlcpy(optName, (cfg->name != NULL && cfg->name[0] != '\0')
                             ? cfg->name : "Player",
                sizeof(optName));
    SDL_strlcpy(optStatsName, cfg->name != NULL ? cfg->name : "",
                sizeof(optStatsName));
    SDL_strlcpy(optCacheDir, cfg->cacheDir != NULL ? cfg->cacheDir : "",
                sizeof(optCacheDir));
    for (c = optCacheDir; *c != '\0'; c++) {
        if (*c == '\\') *c = '/';
    }
    n = strlen(optCacheDir);
    while (n > 1 && optCacheDir[n - 1] == '/') optCacheDir[--n] = '\0';
    if (optCacheDir[0] == '\0' ||
        !brainRecMakeAbsolute(optCacheDir, sizeof(optCacheDir))) {
        WB_LOG_ERROR(WB_LOG_CAT_NET, "[bothost] no brain cache folder");
        return false;
    }
    (void)SDL_CreateDirectory(optCacheDir);
    /* Session folders a crash left (their lock is free); one another
     * running client holds is kept. */
    (void)brainSessionSweep(optCacheDir);

    serverCount = 1;
    sv = &servers[0];
    SDL_strlcpy(sv->host, cfg->serverHost, sizeof(sv->host));
    sv->port = cfg->serverPort != 0 ? cfg->serverPort
                                    : BOT_HOST_DEFAULT_SERVER_PORT;
    SDL_snprintf(sv->label, sizeof(sv->label), "%s:%u", sv->host,
                 (unsigned)sv->port);
    sv->sock = INVALID_SOCKET;
    sv->state = CTL_IDLE;
    sv->lastAnnouncedFree = -1;
    sv->lastSlotsSent = -1;
    bulkReceiverInit(&sv->sync.bulk);
    if (!svResolve(sv)) {
        WB_LOG_ERROR(WB_LOG_CAT_NET, "[bothost] cannot resolve %s", sv->label);
        return false;
    }

    {
        /* Brain recordings for a -brain-debug server, as the Bot Host
         * program makes them: print2 per block, no jsonl log. The settings
         * are the program's own, so they go back when the host stops.
         * Note: these luaBrains settings are for the whole process, not
         * for this host alone. While the host runs they also apply to any
         * other bots the client runs in its own process. The client runs
         * one Bot Host at a time; if other bots must ever record in
         * another way at the same time, these need per-host options. */
        static const HostRecIo io = { recIoSendEvent, recIoBulkIdle,
                                      recIoBulkSend, recIoBulkWide,
                                      recIoBulkAcked };
        char recRoot[600];
        luaBrainsGetDebugParts(&embedSavedParts[0], &embedSavedParts[1],
                               &embedSavedParts[2], &embedSavedParts[3]);
        embedRecordOn = recordAllowed;
        if (embedRecordOn) {
            /* Only with -bothost-record: a player's computer records
             * nothing by default. */
            SDL_snprintf(recRoot, sizeof(recRoot), "%s/recordings",
                         optCacheDir);
            luaBrainsSetDebugParts(0, 1, 1, 0);
            hostRecInit(optCacheDir, optName, embedRecordMinFreeGb, &io);
            luaBrainsSetExtraWriteRoot(recRoot);
        }
    }

    SDL_SetAtomicInt(&embedStop, 0);
    SDL_SetAtomicInt(&embedAlive, 1);
    SDL_SetAtomicInt(&embedConnected, 0);
    SDL_SetAtomicInt(&embedSlotsNow, optSlots);
    SDL_SetAtomicInt(&embedUsedNow, 0);
    SDL_SetAtomicInt(&embedRefusedNow, 0);
    HOST_EVENT("[bothost] Bot Host \"%s\" starts in this program for %s: "
               "player %u, %d slots%s, brain cache %s", optName, sv->label,
               (unsigned)embedPlayer, optSlots,
               embedSlotsFixed > 0 ? " (fixed)" : "", optCacheDir);
    /* Reading and hashing the brain files of a new list or a finished
     * download counts as progress, file by file. */
    brainSyncSetProgressFn(hostProgressNote);
    embedThread = SDL_CreateThread(embedThreadFn, "bothost", NULL);
    if (embedThread == NULL) {
        SDL_SetAtomicInt(&embedAlive, 0);
        hostRecShutdown();
        if (embedRecordOn) {
            luaBrainsSetExtraWriteRoot("");
            luaBrainsSetDebugParts(embedSavedParts[0], embedSavedParts[1],
                                   embedSavedParts[2], embedSavedParts[3]);
        }
        WB_LOG_ERROR(WB_LOG_CAT_NET, "[bothost] cannot start its thread: %s",
                     SDL_GetError());
        return false;
    }
    return true;
}

void botHostInprocStop(bool tellServer) {
    if (embedThread == NULL) return;
    embedSendQuit = tellServer;
    SDL_SetAtomicInt(&embedStop, 1);
    SDL_WaitThread(embedThread, NULL);
    embedThread = NULL;
    if (embedRecordOn) {
        luaBrainsSetExtraWriteRoot("");
        luaBrainsSetDebugParts(embedSavedParts[0], embedSavedParts[1],
                               embedSavedParts[2], embedSavedParts[3]);
    }
    HOST_EVENT("[bothost] Bot Host \"%s\" stopped (%s)", optName,
               tellServer ? "the server was told" : "without a word");
}

bool botHostInprocRunning(void) {
    return embedThread != NULL;
}

uint32_t botHostInprocProgress(void) {
    return (uint32_t)SDL_GetAtomicInt(&hostProgress);
}

void botHostEmbedSweepSessions(const char *cacheDir) {
    int n;
    if (cacheDir == NULL || cacheDir[0] == '\0') return;
    n = brainSessionSweep(cacheDir);
    if (n > 0) {
        HOST_EVENT("[bothost] removed %d brain session folders left from an "
                   "earlier run", n);
    }
}

void botHostInprocSetMax(int max) {
    int v;
    if (max < 0) max = BOT_HOST_MAX_AUTO;
    if (max > BOT_HOST_MAX_TOP) max = BOT_HOST_MAX_TOP;
    v = max + 1;
    if (SDL_GetAtomicInt(&embedMaxPlus1) == v) return;
    SDL_SetAtomicInt(&embedMaxPlus1, v);
    if (embedThread == NULL) return;
    if (max == 0) {
        HOST_EVENT("[bothost] Bot Host \"%s\": the player set Max slots 0; "
                   "it offers 0 slots and stops", optName);
    } else if (max < 0) {
        HOST_EVENT("[bothost] Bot Host \"%s\": the player set Max slots to "
                   "the brain's answer", optName);
    } else {
        HOST_EVENT("[bothost] Bot Host \"%s\": the player set Max slots %d",
                   optName, max);
    }
}

int botHostEmbedGetMax(void) {
    return SDL_GetAtomicInt(&embedMaxPlus1) - 1;
}

bool botHostInprocSetBrain(const char *name) {
    if (name == NULL ||
        SDL_strlen(name) >= BOT_HOST_BRAIN_NAME_LEN ||
        (name[0] != '\0' && !brainSyncNameSafe(name))) {
        return false;
    }
    SDL_LockSpinlock(&embedBrainLock);
    SDL_strlcpy(embedBrainNext, name, sizeof(embedBrainNext));
    embedBrainNextHave = true;
    SDL_UnlockSpinlock(&embedBrainLock);
    return true;
}

void botHostInprocSetReserve(int pct) {
    if (pct > 0) pct = botHostReserveClamp(pct);
    if (pct < 0) pct = 0;
    if (SDL_GetAtomicInt(&embedReservePct) == pct) return;
    SDL_SetAtomicInt(&embedReservePct, pct);
    /* The host's thread sees the new answer and sends it to each server
     * that knows dynamic slots. */
    if (embedThread == NULL) return;
    HOST_EVENT("[bothost] Bot Host \"%s\": the player set Keep CPU free "
               "to %d%%", optName, pct);
}

int botHostInprocAddClientFrameMs(double ms) {
    static double ewma = 0.0;   /* main thread only */
    double us;
    if (ms < 0.0) ms = 0.0;
    ewma = botRunnerEwma(ewma, ms);
    us = ewma * 1000.0 + 0.5;
    botHostInprocSetClientFrameUs(us > 1000000.0 ? 1000000 : (int)us);
    return SDL_GetAtomicInt(&hostClientFrameUs);
}

void botHostInprocSetClientFrameUs(int us) {
    /* At most 1 s, as BOT_HOST_CHILD_FRAME_US_MAX for the child's line. */
    if (us < 0) us = 0;
    if (us > 1000000) us = 1000000;
    SDL_SetAtomicInt(&hostClientFrameUs, us);
}

void botHostInprocGetStatus(BotHostEmbedStatus *out) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->running   = embedThread != NULL && SDL_GetAtomicInt(&embedAlive) != 0;
    out->connected = SDL_GetAtomicInt(&embedConnected) != 0;
    out->refused   = SDL_GetAtomicInt(&embedRefusedNow) != 0;
    out->slots     = SDL_GetAtomicInt(&embedSlotsNow);
    out->bots      = SDL_GetAtomicInt(&embedUsedNow);
    out->sameServer = SDL_GetAtomicInt(&embedSameServerNow) != 0;
    out->consentAsking = SDL_GetAtomicInt(&embedConsent) ==
                         BOT_HOST_EMBED_CONSENT_ASKING;
}

void botHostInprocConsentAnswer(bool yes) {
    if (SDL_GetAtomicInt(&embedConsent) != BOT_HOST_EMBED_CONSENT_ASKING) {
        return;
    }
    SDL_SetAtomicInt(&embedConsent, yes ? BOT_HOST_EMBED_CONSENT_YES
                                        : BOT_HOST_EMBED_CONSENT_NO);
    HOST_EVENT("[bothost] Bot Host \"%s\": the player said %s to the "
               "server's own bot code for this join", optName,
               yes ? "yes" : "no");
}

void botHostInprocSetRecord(bool on) {
    recordAllowed = on;
}

void botHostInprocSetOfficialOnly(bool on) {
    if (on) embedOfficialOnlyRun = true;
}

void botHostInprocSetDsChild(bool on) {
    embedDsChild = on;
}

void botHostInprocSetLockstep(bool on) {
    embedLockstep = on;
}

void botHostInprocSetBrainOptions(int threads, bool haveLuaSeed, long luaSeed,
                                  bool noBudgetKill, int brainTier) {
    if (threads > 0) optThreads = threads;
    if (haveLuaSeed) botManagerSetBrainLuaSeed(luaSeed);
    if (noBudgetKill) botManagerSetSlowMoDebug(1);
    if (brainTier >= 1 && brainTier <= 10) {
        botManagerSetBrainTierOverride(brainTier);
    }
}

bool botHostEmbedOfficialOnly(void) {
    return HOST_OFFICIAL_ONLY != 0;
}

bool botHostEmbedShippedTable(void) {
    return HOST_SHIPPED_TABLE != 0;
}

#endif /* WINBOLO_BOTHOST_EMBED */
