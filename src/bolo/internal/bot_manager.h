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
 *Name:          Bot Manager
 *Filename:      bot_manager.h
 *Author:        John Morrison
 *Purpose:
 *  Manages AI bot players. Each bot has its own ClientSim,
 *  passive transport, and LuaBrainInstance. Replaces
 *  server_brains.c.
 *********************************************************/

#ifndef BOT_MANAGER_H
#define BOT_MANAGER_H

#include "global.h"
#include "client_enums.h"  /* aiType, gameType */
#include "brain_list.h"      /* BrainModes — the mode/level token pair */
#include "brain_pathfinder.h"
#include "brain_overlay.h"
#include "server_sim.h"    /* BotInfo, BotPoolStats, BRAIN_GOAL_MAX_CANDIDATES, SubscriberHandle */
#include "transport.h"     /* Transport */
#include "client_snapshot.h"
#include "input_packet.h"  /* SnapshotHeader, TankSnapshot, ... MAX_SNAPSHOT_* */
#include "control_event.h"
#include "client_command.h"  /* ClientCommand — per-bot pending command queue */
#include "messages.h"        /* BRAIN_INBOX_MSG_LEN — deferred internal-message queue */
#include "../gui/sdl3/luabrainshandler.h"  /* LuaBrainInstance */

/* Forward declarations */
struct ServerSim;
struct lua_State;

/* Per-bot context. Owns the bot's ClientSim, passive transport, brain
 * instance, and the abort-flag plumbing the count hook and C bindings
 * (cpf_/wsim_/NA) read to cut think short on budget overrun. */
typedef struct {
    /* Back-pointer to the owning ServerSim. Set by botManagerAddBot so
     * Lua bindings that only get a lua_State (via lua_getextraspace)
     * can route back to the per-sim BotManager without a global. */
    struct ServerSim *sim;
    ClientSim      *cs;
    Transport       transport;
    LuaBrainInstance brain;
    /* Filesystem path to the brain script for this bot. Captured at
     * botManagerAddBot time so botManagerGetBotInfo can surface the
     * brain identity without confusing it with the player display
     * name (multiple bots commonly share one brain script). */
    char            brainPath[256];
    /* The init table this bot was created with, handed to its brain VM
     * as BRAIN_INIT. Kept for the life of the bot so a brain swap
     * (botManagerSetBrainIdx) hands the new VM the same configuration
     * the first one got. Empty when the creator passed none.
     *
     * This is the LIVE record: game.bot_init replaces it mid-life, and what
     * it holds is what the brain's BRAIN_INIT says now. It is therefore not
     * what a park is keyed on — see builtInit. */
    ScnTable        initTable;
    /* The table the VM in this context was actually BUILT with, written
     * once where the brain instance is created and never again.
     *
     * The park test compares a spawn against this rather than against
     * initTable, because the two answer different questions. initTable says
     * what the brain was last told; builtInit says what this VM came into
     * the world reading, which is the only thing that decides whether a new
     * VM is needed. A script that warms its seats with a team table and then
     * tunes each life with game.bot_init would otherwise mismatch on the
     * next fielding and pay for a VM it already has. */
    ScnTable        builtInit;
    /* The table the bot was ADDED with: the -bot-init table, a scenario
     * spawn's own table when the spawn fields a seat the scenario holds, or
     * an empty one for a lobby Add Bot. Written where the context is
     * prepared for a build, and never again, with one exception.
     *
     * The exception is a scenario spawn onto a FREE seat. That bot is not
     * one of the scenario's held seats, so nothing takes it out at the round
     * end and it plays on into later rounds. Its spawn table is the
     * scenario's, so the spawn empties this copy just after the add
     * (botManagerForgetAddedInit). initTable and builtInit still hold the
     * spawn's table, so the brain reads it this round and the park test is
     * not changed.
     *
     * game.bot_init changes initTable and not this. A round start puts
     * initTable back to this (botManagerResetInitTablesToAdded), so a table
     * a scenario handed the bot in one round is not still steering its brain
     * in the next, which may be a plain round with no scenario at all. */
    ScnTable        addedInit;
    BYTE            playerNum;
    bool            active;
    /* The runner is built and idle, with cs, transport, controlSub, brain,
     * brainPath and initTable all holding, and the next fielding of the seat
     * handed them instead of building them again. Two ways in:
     * botManagerRemoveBotKeepSeat, which takes a seat off the field and keeps
     * everything behind it, and botManagerWarmRunner, which builds one for a
     * seat that has never been fielded. active stays false the whole time a
     * context is parked, because
     * a parked runner is not ticked, not counted, and not a bot as far as
     * botManagerIsBot is concerned; every other field is the next life's to
     * set. Cleared by the resume in botManagerAddBot and by
     * botManagerReleaseParkedRunner. */
    bool            parked;
    /* Set by botManagerWarmRunner on a runner built ahead of the round with
     * the template's table, which may be empty, and cleared with parked by the
     * resume in botManagerAddBot and by botManagerReleaseParkedRunner. It lets
     * the match test tell a runner built before there was a table from one
     * whose table changed: the first is the ordinary cost of a spawn carrying
     * configuration the team did not, the second is a script handing the same
     * seat two different tables. */
    bool            warmed;
    aiType          ai;
    /* Wall-clock duration of this bot's most recent brain.think call,
     * in milliseconds. Updated every botManagerTick. Surfaced via
     * botManagerGetLastThinkMs so HUDs / perf graphs can read it. */
    double          lastThinkMs;
    /* -brain-model-clock only (zero otherwise): the model ms of the most
     * recent think (the brain reads it as brain.lastThinkMs), the model
     * clock at that think's end in ns (the next think starts at or after
     * it), and the brain's double take part count after it (log only). */
    double          mcLastModelMs;
    uint64_t        mcEndNs;
    double          mcDblParts;
    /* The last budget kill was the model kill (1), or the wall deadline
     * (0: the real kill, or with the model clock on the 1000 ms hang stop).
     * Set by brainBudgetHook on the worker, read after the join. */
    int             killByModel;
    /* The brain clock (brainClockUs) when the last think's Lua call returned,
     * and the C time after that return up to the think's end, in us. The
     * next think gets both (brain.last_ret_us, brain.last_post_us) beside
     * its own kill deadline (brain.deadline_us). Written by the bot's worker
     * only, like lastThinkMs. */
    double          lastRetUs;
    double          lastPostUs;
    /* The last think's C time before its Lua call, in parts (log only;
     * brain.gap_*, luaBrainSetGap). Written by the bot's worker only. */
    LuaBrainGap     lastGap;
    /* Number of ticks this bot's think exceeded targetMs * 1.5. Counts
     * every overrun; see lastOverrunWarnTick for the rate-limited log.
     * Reset at each round start (botManagerOnGameStart) and when a parked
     * runner is handed back to its seat (botResumeParkedRunner). */
    Uint32          overrunCount;
    /* Total brain.think calls timed this game. Denominator for the overrun
     * rate — lastThinkMs + overrunCount alone can't tell a spike-now from a
     * spike-an-hour-ago. Written by the worker next to lastThinkMs; reset
     * with overrunCount/maxThinkMs at both of those points. */
    Uint32          thinkCount;
    /* thinkCount when this think was last added to a running think time
     * total (BotManager thinkMsTotal, the Bot Host's own): a dead bot's
     * worker returns before the think and leaves lastThinkMs as it was,
     * so a think is added only when thinkCount moved. */
    Uint32          thinkCountSeen;
    /* High-water mark of lastThinkMs this game (ms). The magnitude behind
     * overrunCount: the count says how often, this says how bad. Written by
     * the worker next to lastThinkMs; reset alongside the other two. */
    double          maxThinkMs;
    /* Last tick at which a budget-overrun warning was logged for this
     * bot. Limits the warning to at most one per ~50 ticks. */
    Uint32          lastOverrunWarnTick;
    /* Set by the count hook when SDL_GetPerformanceCounter() passes
     * thinkDeadlineCounter; polled by C bindings (cpf/wsim/NA) at
     * their outer-loop checkpoints so they can return a partial result
     * cheaply instead of running to completion past the budget. The
     * hook also raises luaL_error("tick_budget_exceeded") in the same
     * step, so once C returns to Lua the longjmp unwinds to the
     * brainCoreCallThink pcall within ~1000 instructions. Reset to 0
     * each tick before dispatch.  */
    SDL_AtomicInt   abort_flag;
    /* Absolute SDL_GetPerformanceCounter() value at which this bot's
     * think budget elapses. Set per-tick by runBotThinkJob from
     * t0 + sim->botMgr.lastTargetMs * SDL_GetPerformanceFrequency() / 1000
     * so the count hook does one cheap compare against `now`. */
    Uint64          thinkDeadlineCounter;
    /* Where in Lua the budget ran out, as "<short_src>:<line>", captured
     * allocation-free by brainBudgetHook immediately before it raises
     * tick_budget_exceeded. Read by braincore.c's killed branch (to label
     * the partial print2 flush) via botManagerLastKillSite(), and by
     * botLogKill() for the killbot.log line. Rewritten on every kill, so
     * it always describes the most recent one; "" before the first kill.
     * Written by the worker thread, read by the producer under the same
     * done-semaphore visibility model as lastThinkMs. */
    char            killSite[128];
    /* One-tick edge signal set by the producer when the previous tick
     * was aborted by the budget hook. Surfaced to the brain via
     * brain.wasKilled; reset to false immediately after being passed,
     * so a brain only sees it for the single tick that follows an
     * abort. */
    bool            wasKilled;
    /* Consecutive crashes (brain.think Lua errors) since the last
     * successful tick. Reset to 0 on any successful tick. Once it
     * reaches BOT_CRASH_KICK_THRESHOLD the producer kicks the bot
     * with a server-text broadcast naming it. See runBotThinkJobImpl
     * and the kick loop in botManagerTick. */
    Uint32          consecutiveCrashes;
    /* The bot's lua_State stores BotContext * via lua_getextraspace(L).
     * Set up exactly once during botManagerAddBot after the brain
     * instance is created; the count hook and every cpf_/wsim_/NA
     * binding cast lua_getextraspace(L) back to BotContext * to read
     * abort_flag and thinkDeadlineCounter without per-binding plumbing. */
    SubscriberHandle controlSub;
    /* Sim tick of the last smart ping this bot was allowed to queue, plus
     * one, so that zero can mean "never" — tick 0 is a real tick. Written
     * and read only by this bot's own worker (botManagerQueuePing), so it
     * needs no lock. The gap it enforces is BOT_PING_MIN_GAP_TICKS; the
     * server's own ping rate limit still applies after it. */
    uint32_t        lastPingTick;
    /* Bot Host. remote is true while this seat's brain runs on a Bot Host:
     * the seat, its tank, its ClientSim and its control subscription stay
     * here and the brain does not, so botManagerTick passes the seat by.
     * held is true when the seat came back from a Bot Host and the
     * in-process build failed: the seat keeps its tank, its name and its
     * stats, thinks nothing, and is built again at the next round start.
     * waitHost is true for a held seat whose brain is never built here,
     * not at a round start either: it left its Bot Host while the
     * server's own child was lost or away (a crash, a stall, a link
     * timeout), or the server runs with -bothostsonly
     * (botManagerSetNoLocalBrains). It waits for the child or another Bot
     * Host to take it, or leaves the game. waitHostFrames counts the
     * frames of a running, unpaused game the seat has waited so
     * (botManagerWaitedTooLong, botManagerNoLocalWaitedTooLong).
     * remoteStats is the last CMD_BOT_STATS the host sent for the seat. */
    bool            remote;
    bool            held;
    bool            waitHost;
    uint32_t        waitHostFrames;
    bool            remoteStatsValid;
    CmdBotStats     remoteStats;
    /* -brain-lag-ms state (test only): the snapshots and brain maps this
     * bot has been sent but not yet "received", and the inputs it has sent
     * that have not yet "arrived". NULL when the option is off, which is
     * every real game. Owned here; freed by botTearDownRunner. */
    struct BotLagState *lag;
    /* The pinned tier line (-brain-tier, -brain-tier-player) was written to
     * stderr for this bot this round. Cleared at each round start, so the
     * line comes once per bot per game. */
    bool            tierPinLogged;
} BotContext;

/* The host tier (CAPACITY_HOST_TIER in the GoalHunter constants): one
 * capacity tier for every bot this host runs. Fed each tick with the average
 * over the bots of think ms / target ms; botManagerHostTierStep smooths it
 * and moves the tier at most 1 step per dropHoldS (down) and only after
 * raiseHoldS with no drop condition (up). Passed to each brain as
 * brain.host_tier. */
typedef struct {
    int      tier;           /* 1..10; anything else means "not set up yet" */
    double   ratioEwma;      /* smoothed average think ms / target ms */
    bool     seeded;         /* ratioEwma holds a value */
    bool     dropped;        /* lastDropTick holds a value */
    uint32_t lastDropTick;   /* game tick of the last drop */
    uint32_t calmSinceTick;  /* last tick with a drop condition, or of the last raise */
    /* Cheaper-only (cfg->cheaperOnly): the smoothed ratio measured while the
     * host ran at each tier (index 1..10), and whether it has a value. */
    double   tierRatio[11];
    bool     tierSeen[11];
} BotHostTier;

/* The host tier's rule values. A brain sends them (brain.host_drop_hold_s,
 * host_raise_hold_s, host_drop_ratio, host_raise_ratio); these are the
 * defaults when no brain has. */
typedef struct {
    double dropHoldS;   /* seconds between two drops (1) */
    double raiseHoldS;  /* seconds with no drop condition before a raise (10) */
    double dropRatio;   /* drop condition: smoothed ratio over this (1.2) */
    double raiseRatio;  /* raise only with the smoothed ratio under this (0.7) */
    double cheaperOnly; /* != 0: a drop must be cheaper (CAPACITY_DROP_CHEAPER_ONLY, 1) */
    double cheaperMin;  /* "cheaper" = at least this fraction lower (0.05) */
} BotHostTierCfg;

/* Per-bot scratch carried across the three within-tick stages
 * (snapshot/sync, brain tick, input dispatch). One instance per bot
 * slot lives in sim->botMgr.jobs[] so the worker thread sees only its
 * own indexed entry — packets and the needRemove flag stay thread-local
 * to that bot. */
typedef struct {
    BotContext *bot;
    ServerSim  *sim;
    SnapshotHeader      hdr;
    TankSnapshot        tanks[MAX_TANKS];
    ShellSnapshot       shells[MAX_SNAPSHOT_SHELLS];
    TkExplosionSnapshot tkExplosions[MAX_SNAPSHOT_TK_EXPLOSIONS];
    BaseSnapshot        bases[MAX_SNAPSHOT_BASES];
    PillSnapshot        pills[MAX_SNAPSHOT_PILLS];
    GameEvent           events[MAX_SNAPSHOT_EVENTS];
    InputPacket         pkt1, pkt2;
    bool                needRemove;  /* worker → producer: brain tick failed */
    bool                hasInput;    /* worker → producer: pkt1/pkt2 valid */
    /* worker → producer: brain.think was aborted by the count hook this
     * tick (tick_budget_exceeded). The bot stays alive; the producer
     * surfaces the kill to the next tick via bot->wasKilled. */
    bool                wasKilled;
    /* Deferred ClientCommand queue: worker threads CAN'T call
     * clientSimSubmitCommand directly because it acquires threadsMutex,
     * which the producer (timer thread) holds for the duration of
     * botManagerTick — that would deadlock the worker against the
     * producer's wait-for-workers in botWorkerPoolRun.  Instead the
     * worker pushes commands here from inside the brain-think stage,
     * and the producer drains the queue in Stage 3 (serial, already
     * under the mutex) via serverSimApplyCommand.  4 slots covers
     * /info state + /info extra in a single tick, the bot's own smart
     * pings, and a couple of future-proofing extras.
     *
     * An order status has a place of its own on top: chat and pings share
     * BOT_PENDING_CMD_MAX places and an order status takes none of them.
     * pendingCmdCount counts everything queued, pendingOrderStatusCount the
     * order statuses among it. */
#define BOT_PENDING_CMD_MAX 6
#define BOT_PENDING_ORDER_STATUS_MAX 1
    ClientCommand       pendingCmds[BOT_PENDING_CMD_MAX +
                                    BOT_PENDING_ORDER_STATUS_MAX];
    int                 pendingCmdCount;
    int                 pendingOrderStatusCount;
    /* Deferred internal (messagedest == 0) bot-to-bot messages.
     *
     * These used to be delivered straight from the worker thread:
     * brainDataExtractInfo called botManagerDeliverInternalMessage, which
     * pushes into EVERY allied bot's MessageState inbox. That is a write into
     * another bot's ClientSim from inside the parallel brain-think stage,
     * while that bot's own worker may be counting, peeking and clearing the
     * same ring (messageInboxPush / messageInboxClear in messages.c take no
     * lock). So whether a message landed before or after the receiver read
     * its inbox was decided by thread interleaving.
     *
     * The worker now only writes into its OWN job slot here, and Stage 3
     * (serial, producer thread) delivers in ascending jobIndices order.
     *
     * SEMANTIC CHANGE, deliberate: every internal message now arrives on the
     * NEXT tick for EVERY receiver. Before this, with jobs run serially
     * (-threads 1), a receiver with a HIGHER slot number than the sender saw
     * the message on the SAME tick and a lower-numbered one saw it next tick;
     * with -threads > 1 which of those happened was a race. Uniform next-tick
     * delivery is deterministic and independent of thread count, but it is
     * NOT byte-identical to the old -threads 1 behaviour, so same-seed
     * reference baselines shift once when this lands.
     *
     * Sizing: a brain can only emit ONE internal message per think — the
     * sendmessage buffer is a single slot that brain_data.c clears after
     * extraction, and the brain batches several /info lines into it. The
     * array is headroom for future multi-send paths; on overflow the OLDEST
     * queued message is dropped (with a debug line) so the freshest state
     * still gets through, matching what messageInboxPush does when a
     * receiver's ring fills. */
#define BOT_PENDING_INTERNAL_MSG_MAX 4
    char                pendingInternalMsg[BOT_PENDING_INTERNAL_MSG_MAX]
                                          [BRAIN_INBOX_MSG_LEN];
    int                 pendingInternalMsgCount;
    /* worker → producer: pool-breakdown JSON prefetched in parallel on the
     * bot's own worker right after its think (see runBotThinkJob). Producer
     * hands ownership to brain_record (brainRecordStashPoolJson) in Stage 3
     * so brainRecordTick's serial section only WRITES the bytes instead of
     * paying the per-bot Lua serialization single-threaded. */
    char               *poolJson;
} BotJobCtx;

/* What the bot manager asks of the Bot Host side for a seat whose brain
 * runs on a Bot Host. Every member may be NULL. All are called on the
 * producer thread, between ticks or in Stage 3, never from a worker.
 *   teamMsg    - an allied bot's internal team message for that seat
 *   hint       - a scenario hint for that seat
 *   initTable  - the seat's init table changed (game.bot_init)
 *   roundStart - a round starts; true when the host takes the reload, false
 *                when the seat must be rebuilt in-process
 *   released   - the seat is leaving the field or the game; the host must
 *                let it go and its bot connection is released
 *   hostName   - the name of the Bot Host the seat's brain runs on, as the
 *                lobby's Bot Host rows show it, into out (cap bytes); false
 *                when the seat has no connected host
 *   noBrainHere - true when a seat that leaves its Bot Host must get no
 *                brain in this process now (the server's own child is
 *                away); NULL answers false */
typedef struct BotRemoteHooks {
    void  *ctx;
    void (*teamMsg)(void *ctx, BYTE seat, BYTE fromPlayer, const char *msg);
    void (*hint)(void *ctx, BYTE seat, const ScnTable *hint);
    void (*initTable)(void *ctx, BYTE seat);
    bool (*roundStart)(void *ctx, BYTE seat);
    void (*released)(void *ctx, BYTE seat);
    bool (*hostName)(void *ctx, BYTE seat, char *out, size_t cap);
    bool (*noBrainHere)(void *ctx);
} BotRemoteHooks;

/* A bot that left the game because the server's own Bot Host child was lost
 * for that game (botManagerLoseBot): what it takes to add the same bot
 * again (serverSimReAddLostBots). */
typedef struct {
    BYTE           slot;
    char           name[PLAYER_NAME_LEN];
    char           brainPath[256];
    aiType         ai;
    uint8_t        team;
    LobbyBotConfig cfg;
    ScnTable       init;    /* the table it was added with (addedInit) */
} BotLostSeat;

typedef struct BotManager {
    struct ServerSim *sim;  /* back-pointer; callbacks read it */

    BotContext   bots[MAX_TANKS];
    int          numBots;

    /* Runners built since this manager was initialised: one per brain VM
     * this server has paid for. Monotonic, never reset by a round.
     *
     * A resume costs none of it, so the difference across a wave is the
     * plain answer to "did the spawns reuse the warmed runners or rebuild
     * them?" — which is otherwise only visible as a WARN in the log and as
     * lag on the wave that paid. Read by the tests through
     * botManagerRunnerBuildCount. */
    uint32_t     runnerBuilds;

    /* Slot+1 of the bot currently mid-teardown in botManagerRemoveBot
     * (0 = none). The teardown deactivates the context BEFORE calling
     * serverSimRemovePlayer, so botManagerIsBot alone would misread the
     * departing bot as a human — which used to trip the last-human-left
     * lobby reset on every seeded-bot removal (and with scenario
     * re-seeding, loop the server to death). */
    BYTE         removingBotSlot;

    /* The bot pause (server_sim.h, SIM_PAUSE_BOTS), set by the sim's pause
     * module. While it is on, botManagerTick still syncs each bot's view of
     * the game, so the bot comes back with a current map, but it runs no
     * brain think and arms no budget hook. Each bot is sent a brake-only
     * input instead, so its tank slows to a stop and never fires. No think
     * time, overrun or budget kill is counted, and no pool breakdown or
     * decision record is taken. */
    bool         paused;

    /* Total concurrent brain-tick runners including the producer thread.
     * Saved by botManagerInit after validation; read by the budget formula
     * to scale per-bot time when more bots than runners are active. */
    int          threadsConfig;

    /* Pending thread-count request from the BrainTest panel. -1 = no
     * pending change. Applied at the top of botManagerTick (between ticks),
     * never mid-dispatch. Single-producer (main thread) so a plain int
     * is fine — no atomics needed. */
    int          pendingThreads;

    /* Default debug mode for newly-created bots. Hosts override via
     * botManagerSetDefaultDebugMode (BrainTest sets true at startup;
     * release game leaves false). */
    bool         defaultDebugMode;

    /* Runtime debug mode tracker. Flipped by botManagerToggleAllBrainDebugMode
     * so the toggle alternates correctly across calls. */
    bool         brainDebugMode;

    /* EWMA of the serial-stage cost (ms) of recent ticks. Seeded by the
     * first call to botManagerRecordSerialMs to avoid biasing toward zero. */
    double       serialMsEwma;
    /* Last serial-stage cost (ms). Companion to serialMsEwma so the
     * server `info` summary can show last + EWMA together. */
    double       lastSerialMs;

    /* Wall-clock cost of the most recent dispatched brain-think stage, in
     * milliseconds. Set per-tick at the end of botManagerTick. The frame
     * recorder (botManagerRecordFrameMs) takes it off the whole frame's
     * work to get the frame's non-brain ms for the sim reserve. */
    double       lastBrainPhaseMs;
    /* The think time of every in-process brain think so far (ms), for the
     * server's CPU estimate in the lobby (bot_host_cpu.h). Only grows. */
    double       thinkMsTotal;
    /* Sim reserve (-brain-sim-reserve auto): the envelope of the non-brain
     * ms per frame (whole frame work minus the brain dispatch: sim, serial,
     * network, mutex). Up at once to a bigger frame, down 2% per frame
     * toward a smaller one. reserveFrames counts the frames recorded since
     * the round start; the first BOT_SIM_RESERVE_WARMUP_FRAMES use the
     * fixed 6 ms while the envelope collects data. */
    double       nonBrainEnvMs;
    uint32_t     reserveFrames;
    /* EWMA of the brain-think stage cost (ms). Display-only — the budget
     * formula reads serialMsEwma, not this. */
    double       brainPhaseMsEwma;

    /* Per-bot brain-tick budget computed for the current tick. Set per-tick
     * before dispatch so the input-send overrun check and any future server
     * info command can read the same number the brains were given. */
    double       lastTargetMs;
    /* The sim reserve that lastTargetMs kept back (same tick). */
    double       lastReserveMs;

    /* The DS frame's start (SDL performance counter), set by the host
     * through botManagerSetFrameStart just before the frame's sim tick and
     * taken (then zeroed) by botManagerTick. 0 = not set this frame; the
     * tick then uses its own start. */
    uint64_t     frameStartCounter;
    /* After-think GC moved out of the think jobs (bots > runners): the
     * frame deadline the GC run works to. Written by the producer before
     * the GC run, read by its jobs. */
    bool         deferGc;
    uint64_t     gcDeadlineCounter;

    BotJobCtx    jobs[MAX_TANKS];
    int          jobIndices[MAX_TANKS];
    /* jobIndices in dispatch order: longest last think first, ties by
     * slot. Only the pool reads it; every serial stage walks jobIndices. */
    int          dispatchOrder[MAX_TANKS];

    void       (*preThinkHook)(int playerNum);

    /* Bot Host side. Zeroed unless a Bot Host key is set. */
    BotRemoteHooks remoteHooks;
    /* Counts botManagerOnGameStart calls. A map rotation ends one round and
     * starts the next inside one server tick, so the server state alone does
     * not show the Bot Host code that a new round began. */
    uint32_t       gameStarts;

    /* The host tier for all bots on this host (see BotHostTier). Set back to
     * tier 10 at each round start. hostCfg holds the values the first brain
     * that sent them sent (hostCfgSet), else the defaults. */
    BotHostTier    hostTier;
    BotHostTierCfg hostCfg;
    bool           hostCfgSet;
    /* The bots that left because the server's Bot Host child was lost for
     * the game, one entry a seat, to be added again at the next lobby or
     * map rotation (serverSimReAddLostBots). */
    BotLostSeat    lost[MAX_TANKS];
    int            lostCount;
} BotManager;

/* ---- One bot's think, shared by the in-process pool and the Bot Host ----
 *
 * The in-process pool and the Bot Host run a bot through these same calls,
 * so the two cannot prepare, budget or run a brain differently.
 *
 * botRunnerWireBrain    - after luaBrainInstanceCreate: the lua_State's
 *                         extraspace, the abort flag and its pathfinder and
 *                         world-sim plumbing.
 * botRunnerBeginTick    - before the think stage: the brain's tick inputs
 *                         (last think, target, killed, tier) and a clear
 *                         abort flag.
 * botRunnerPrepareThink - after the bot's ClientSim took its snapshot:
 *                         display explosions dropped, the brain map filled
 *                         from `world` (the full map for a full-view bot,
 *                         the view window otherwise), the pathfinder's
 *                         acceleration and rules set from `mods` and
 *                         world->rules, and the brain keys cleared. The
 *                         in-process pool passes the server's GameSim and
 *                         the server tank's modifiers; the Bot Host passes
 *                         the bot's own ClientSim world and own tank.
 * botRunnerThink        - the think itself: deadline, budget hook, brain
 *                         tick and both input packets stamped for `tick`.
 * botRunnerBrakeInput   - while the bots are paused, in place of the think:
 *                         no brain runs, the build order is cleared and both
 *                         input packets for `tick` only slow the tank down
 *                         (j->hasInput); none for a dead tank, and newTank is
 *                         left for the first think after the pause.
 * botRunnerTargetMs     - the per-bot budget from the 20 ms formula, with
 *                         the server's 6 ms reserve for its game sim.
 * botRunnerTargetMsReserve - the same formula with the caller's own sim
 *                         reserve. The Bot Host runs no game sim and
 *                         passes 0. */
void   botRunnerWireBrain(BotContext *bot);
void   botRunnerBeginTick(BotContext *bot, double targetMs, int pinTier,
                          int hostTier);
void   botRunnerPrepareThink(BotContext *bot, GameSim *world,
                             const TankModifiers *mods);
void   botRunnerThink(BotJobCtx *j, double targetMs, uint32_t tick);
void   botRunnerBrakeInput(BotJobCtx *j, uint32_t tick);
double botRunnerTargetMs(double serialMsEwma, int runners, int activeBots);
double botRunnerTargetMsReserve(double serialMsEwma, double reservedSimMs,
                                int runners, int activeBots);
/* The Bot Host inside a player's client counts one runner less, so one
 * core stays for the client's own game and drawing: runners - 1, and at
 * least 1. */
int    botRunnerRunnersKeepOne(int runners);
/* The moving average of the Bot Host's timings: the first sample (prev
 * <= 0) as it is, then 0.1 of the new sample and 0.9 of prev. */
double botRunnerEwma(double prev, double sample);
/* The server's sim reserve in botRunnerTargetMs, for the Bot Host's
 * --budget-legacy option. */
#define BOT_RUNNER_SERVER_SIM_RESERVE_MS 6.0

/* The BRAIN_INIT_ARG a brain built for this seat now would read: `staged`
 * (may be NULL) plus the seat's mode and difficulty tokens when the brain
 * at brainPath ships a modes.txt. */
void botManagerBuildInitArg(struct ServerSim *sim, BYTE playerNum,
                            const char *brainPath, const char *staged,
                            char *arg, size_t argSz);

/* ---- Bot Host seats ----
 * SetRemote: the seat's brain now runs on a Bot Host. The in-process brain
 *   is destroyed; the player, tank, ClientSim and subscription stay.
 * ClearRemote: the seat comes back in-process. False when the brain could
 *   not be built here; the seat is then held until the next round start.
 * SetRemoteStats: the host's latest CMD_BOT_STATS for the seat. */
void botManagerSetRemoteHooks(struct ServerSim *sim,
                              const BotRemoteHooks *hooks);
bool botManagerIsRemote(const struct ServerSim *sim, BYTE playerNum);
uint32_t botManagerGameStarts(const struct ServerSim *sim);
/* The think time of every in-process brain think so far (ms). */
double botManagerThinkMsTotal(const struct ServerSim *sim);
/* True when brains are built in debug mode (they then load their source,
 * not opt/), which is what the Bot Host brain manifest lists. */
bool botManagerDefaultDebugMode(const struct ServerSim *sim);
bool botManagerIsHeld(const struct ServerSim *sim, BYTE playerNum);
bool botManagerSetRemote(struct ServerSim *sim, BYTE playerNum);
bool botManagerClearRemote(struct ServerSim *sim, BYTE playerNum);
/* The server's own child is away (it was the seat's host and was lost, or
 * the seat leaves another host meanwhile): the seat leaves its host but no
 * brain is built here. It is held with waitHost
 * (no brain, the server brakes its tank) until a host takes it
 * (botManagerSetRemote) or it is removed. False when it was not remote. */
bool botManagerHoldRemote(struct ServerSim *sim, BYTE playerNum);
/* True for a seat held by botManagerHoldRemote. */
bool botManagerIsWaitingHost(const struct ServerSim *sim, BYTE playerNum);
/* How long a seat held by botManagerHoldRemote may wait for a Bot Host,
 * counted in a running game only (not in the lobby, the countdown or a
 * pause): after that it leaves the game and comes back at the next one,
 * as the bots of a child lost for the game do (botManagerLoseBot). */
#define BOT_WAIT_HOST_MAX_MS     60000u
#define BOT_WAIT_HOST_MAX_FRAMES \
    (BOT_WAIT_HOST_MAX_MS / (uint32_t)(GAME_TICK_LENGTH * 2))
/* True for a waiting seat that has waited BOT_WAIT_HOST_MAX_FRAMES frames
 * of a running game (botManagerTick counts them). */
bool botManagerWaitedTooLong(const struct ServerSim *sim, BYTE playerNum);
/* A seat held by botManagerHoldRemote gets its brain here after all (the
 * server's child cannot start at all now). False when it was not waiting
 * or the build failed (it stays held to the next round start). */
bool botManagerBuildWaiting(struct ServerSim *sim, BYTE playerNum);
/* The bot leaves the game (botManagerRemoveBot) because the server's own
 * Bot Host child was lost for the game; what it takes to add it again is
 * kept (one entry a seat: a later loss of the same seat replaces it). */
void botManagerLoseBot(struct ServerSim *sim, BYTE playerNum);
/* The bots botManagerLoseBot kept, and forgetting them. */
int  botManagerLostCount(const struct ServerSim *sim);
const BotLostSeat *botManagerLostGet(const struct ServerSim *sim, int i);
void botManagerLostClear(struct ServerSim *sim);
void botManagerSetRemoteStats(struct ServerSim *sim, BYTE playerNum,
                              const CmdBotStats *st);
const char *botManagerGetBrainPath(const struct ServerSim *sim,
                                   BYTE playerNum);
aiType botManagerGetBotAi(const struct ServerSim *sim, BYTE playerNum);
/* A smart ping from a Bot Host seat may go to the server: the same
 * BOT_PING_MIN_GAP_TICKS gap an in-process bot is held to. True records it. */
bool botManagerRemotePingAllowed(struct ServerSim *sim, BYTE playerNum);
/* The Bot Host's count of the bots it runs, which its brains read where an
 * in-process brain reads the server's active bot count. */
void botManagerSetHostActiveBots(int count);

/*********************************************************
 *NAME:          botManagerInit
 *PURPOSE:
 *  Eager-inits the worldsim trig tables and creates the bot
 *  worker pool. Call once at process startup.
 *
 *  `threads` is the total number of concurrent brain-tick
 *  runners including the producer (main) thread; the pool
 *  is sized to threads-1 since the producer runs one job
 *  inline. Pass 0 to auto-size from logical CPU cores.
 *  threads > logical cores is a fatal config error and
 *  returns false. threads > MAX_TANKS clamps silently.
 *
 *RETURNS:
 *  true on success. false if `threads` exceeds the logical
 *  core count, or if pool creation fails.
 *********************************************************/
bool botManagerInit(int threads);

/*********************************************************
 *NAME:          botManagerInitInSim
 *PURPOSE:
 *  Initialise a per-sim BotManager embedded in a ServerSim.
 *  Zeros the BotManager, plants the sim back-pointer, and
 *  seeds threadsConfig. threads <= 0 means "use the worker
 *  pool's current size + 1" (falling back to 1 if the pool
 *  isn't created yet); otherwise clamps to logical cores
 *  and MAX_TANKS.
 *********************************************************/
void botManagerInitInSim(BotManager *bm, struct ServerSim *sim, int threads);

/*********************************************************
 *NAME:          botManagerSetDefaultDebugMode
 *PURPOSE:
 *  Set the BRAIN_DEBUG_MODE value bots inherit at creation.
 *  BrainTest calls this with true at startup so its bots
 *  load with viz-supporting code active. The release game
 *  doesn't call it — default stays false, bots load from
 *  stripped opt/ source.
 *
 *  Affects bots created AFTER this call. Live bots are
 *  unchanged; use botManagerToggleAllBrainDebugMode to flip
 *  the runtime global on existing brains.
 *********************************************************/
void botManagerSetDefaultDebugMode(struct ServerSim *sim, bool enabled);

/*********************************************************
 *NAME:          botManagerRequestThreads
 *PURPOSE:
 *  Request a live resize of the worker pool. `total_runners`
 *  is the total number of concurrent brain-tick runners
 *  INCLUDING the producer (main thread). 1 = serial (no
 *  workers); N>1 = pool of size N-1 plus producer.
 *
 *  Doesn't touch the pool immediately — stashes the value as
 *  pending. The next botManagerTick() call applies it before
 *  dispatching, guaranteeing the resize happens between ticks
 *  and never mid-dispatch. Safe to call from the main thread
 *  any time (e.g. from a panel slider during render).
 *********************************************************/
void botManagerRequestThreads(struct ServerSim *sim, int total_runners);

/*********************************************************
 *NAME:          botManagerGetThreads
 *PURPOSE:
 *  Returns the current total runner count (workers + producer).
 *  1 means serial dispatch. Reflects the live state, not any
 *  pending request.
 *********************************************************/
int  botManagerGetThreads(const struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerGetPendingThreads
 *PURPOSE:
 *  Returns the pending thread-count request, or -1 if no
 *  resize is pending. Lets the panel UI render an "applying"
 *  annotation between the slider change and the next tick
 *  applying it. Cleared to -1 by the apply step (whether the
 *  pool create succeeded or fell back to serial).
 *********************************************************/
int  botManagerGetPendingThreads(const struct ServerSim *sim);

/* ── Bot mode and difficulty ─────────────────────────────────────
 * LobbyBotConfig carries a mode index and a difficulty index (server_sim.h),
 * both into the brain's own modes.txt manifest (brain_list.h). At brain
 * create time bot_manager turns the pair into the two BRAIN_INIT_ARG tokens
 * "mode=<modekey>;difficulty=<levelkey>" using the KEYS from that manifest.
 *
 * botDifficultyName / botDifficultyFromName below stay the 0/1/2 <-> word
 * mapping for the DEFAULT mode only — the dedicated server's -difficulty
 * flag, the "Chosen Difficulty" preference and the single-player skill
 * guess. Every mode and difficulty currently runs the same brain code —
 * the tokens are plumbing, so the brain can start honouring them without
 * another protocol change. */

/* botDifficultyName / botDifficultyFromName are declared on
 * public/server_sim.h — the GUI and the dedicated server's argument parse
 * both need them, and they are implemented in bot_manager.c alongside the
 * token assembly below. */

/*********************************************************
 *NAME:          botInitArgAppendToken
 *PURPOSE:
 *  Appends one ';'-separated token to a BRAIN_INIT_ARG string
 *  (no separator when the buffer is empty). Whole-token or
 *  nothing: if the token would not fit in argSz it is dropped
 *  and false is returned, because half a token is a silently
 *  different bot, not a shorter one.
 *
 *ARGUMENTS:
 *  arg   - NUL-terminated buffer holding the arg so far
 *  argSz - full size of that buffer (BRAIN_INIT_ARG_MAX)
 *  token - token to append, e.g. "difficulty=hard"
 *********************************************************/
bool botInitArgAppendToken(char *arg, size_t argSz, const char *token);

/* True when the ';'/','-separated init arg already carries a token that
 * starts with `key` ("mode=", "difficulty="). Matched at token starts only,
 * so a "cfg=DIFFICULTY=..." write is not mistaken for a difficulty token.
 * botInitArgAppendModeTokens uses it to let an explicit token win over the
 * lobby config. */
bool botInitArgHasKey(const char *arg, const char *key);

/*********************************************************
 *NAME:          botInitArgAppendModeTokens
 *PURPOSE:
 *  Appends the pair "mode=<modekey>;difficulty=<levelkey>"
 *  to a BRAIN_INIT_ARG string, using the KEYS out of the
 *  brain's own mode manifest (brain_list.h). The indices are
 *  clamped against that manifest first, so a stale index can
 *  never name a mode or level the brain never declared: an
 *  out-of-range mode falls back to mode 0 and an out-of-range
 *  level to that mode's own default.
 *
 *  Each token is appended independently under the whole-token-
 *  or-nothing rule of botInitArgAppendToken, mode first, so an
 *  arg with room for only one keeps the mode and logs the
 *  dropped difficulty. A token whose key the arg already
 *  carries ("difficulty=medium" from a bench or a scenario) is
 *  not appended: the explicit one wins.
 *
 *  botManagerStageInitArg calls this only for a brain that
 *  SHIPS a modes.txt; a brain without one keeps its init arg
 *  untouched (it may parse the whole string as one value).
 *
 *ARGUMENTS:
 *  arg              - NUL-terminated buffer holding the arg so far
 *  argSz            - full size of that buffer (BRAIN_INIT_ARG_MAX)
 *  modes            - the brain's mode list; must hold >= 1 mode
 *  modeIdx          - LobbyBotConfig.mode for this slot
 *  levelIdx         - LobbyBotConfig.difficulty for this slot
 *  playerNumForLog  - slot number, used only in the drop warning
 *********************************************************/
void botInitArgAppendModeTokens(char *arg, size_t argSz,
                                const BrainModes *modes,
                                uint8_t modeIdx, uint8_t levelIdx,
                                int playerNumForLog);

/* The gate and append botManagerStageInitArg runs on a staged arg: when the
 * brain at brainPath ships a modes.txt (brainListLoadModesForPath, opt/
 * paths included), append its mode and difficulty tokens with
 * botInitArgAppendModeTokens; otherwise leave arg untouched. Kept as its own
 * function so the unit test drives the same code the stage runs. */
void botInitArgAppendForBrainPath(char *arg, size_t argSz,
                                  const char *brainPath,
                                  uint8_t modeIdx, uint8_t levelIdx,
                                  int playerNumForLog);

/*********************************************************
 *NAME:          botManagerAddBot
 *PURPOSE:
 *  Creates a bot with its own ClientSim, passive transport,
 *  brain map, and LuaBrainInstance. Registers the player
 *  in the ServerSim.
 *
 *  A slot holding a runner parked by
 *  botManagerRemoveBotKeepSeat takes it back instead, when
 *  brainPath and init are the ones it was built with: the
 *  seat is fielded, the map is reloaded and the tank is
 *  rebuilt, and no ClientSim, subscription or brain VM is
 *  made. A parked runner built on anything else is released
 *  first and the full build below runs.
 *
 *ARGUMENTS:
 *  sim         - The ServerSim to attach to
 *  playerNum   - Player slot (0..MAX_TANKS-1)
 *  brainPath   - Path to the brain .lua file/directory
 *  brainName   - Display name for the bot
 *  ai          - AI advantage level
 *  game        - Game type
 *  hiddenMines - Whether hidden mines are enabled
 *  team        - Team for the slot, 0 for none. Goes into the
 *                config serverSimAddBot takes, which writes it
 *                and then picks the slot's lobby start from it,
 *                so a bot lands near its team rather than being
 *                moved onto the team afterwards.
 *  init        - This bot's configuration, reaching its brain
 *                as the BRAIN_INIT table. Copied into the
 *                BotContext, so the caller keeps ownership.
 *                NULL for a bot with no configuration.
 *********************************************************/
bool botManagerAddBot(struct ServerSim *sim, BYTE playerNum,
                      const char *brainPath, const char *brainName,
                      aiType ai, gameType game, bool hiddenMines,
                      BYTE team, const ScnTable *init);

/* Swap the brain script on an already-added bot, identified by its
 * catalogue index. brainIdx == 0xFF resolves to the CLI-configured
 * default brain via serverSimGetBrainPathForIdx. Returns false when
 * the slot is empty / out-of-range or the index does not resolve to
 * a path. */
bool botManagerSetBrainIdx(struct ServerSim *sim, BYTE playerNum,
                           uint8_t brainIdx);

/*********************************************************
 *NAME:          botRunnerCollectGarbage
 *PURPOSE:
 *  After a bot's think (and the pool capture), run Lua
 *  collection in the time left before the bot's think
 *  deadline, for a brain that set BRAIN_GC_MODE = "slack"
 *  (brain_gc.h). Call on the thread that ran the think.
 *  For any other brain it only samples the heap.
 *********************************************************/
void botRunnerCollectGarbage(BotContext *bot);

/*********************************************************
 *NAME:          botManagerTick
 *PURPOSE:
 *  Called once per game tick. For each active bot:
 *  gets snapshot, syncs ClientSim, runs brain, builds
 *  and sends 2 input packets.
 *
 *ARGUMENTS:
 *  sim - The ServerSim
 *  ai  - AI advantage level (for brain map updates)
 *********************************************************/
void botManagerTick(struct ServerSim *sim, aiType ai);

/*********************************************************
 *NAME:          botManagerSetPreThinkHook
 *PURPOSE:
 *  Register a callback invoked just before each bot's
 *  brain.think runs. Called with the bot's playerNum.
 *  Called with -1 immediately after each think completes.
 *  Pass NULL to clear. Used by BrainTest to track which
 *  bot is currently thinking (for overlay registration).
 *********************************************************/
void botManagerSetPreThinkHook(struct ServerSim *sim,
                               void (*hook)(int playerNum));

/*********************************************************
 *NAME:          botManagerOnGameStart
 *PURPOSE:
 *  Called when a new round starts (countdown→running, and the
 *  no-lobby map-rotate / in-place start paths). Reloads each
 *  bot's map from the server, recreates its tank, and gives it
 *  a FRESH Lua brain: the old lua_State is closed (Brain.close)
 *  and a new one opened, so nothing the brain remembered from
 *  the previous round or the lobby survives. A bot whose brain
 *  fails to reload is removed.
 *
 *ARGUMENTS:
 *  sim - The ServerSim
 *********************************************************/
void botManagerOnGameStart(struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerSetTeams
 *PURPOSE:
 *  Apply mutual alliance bits between every pair of slots
 *  in [0, numPlayers) that share a team in teamOf[]. Writes
 *  to both the server sim's plyrs and every active bot's
 *  cs.sim.plyrs, so each bot's local view of friend/foe
 *  matches the server. Headless-only helper for harnesses
 *  (BrainTest, bg_game) that bypass the lobby/alliance
 *  packet flow. Idempotent.
 *
 *ARGUMENTS:
 *  sim        - The ServerSim
 *  teamOf     - Array of length numPlayers; teamOf[i] is the
 *               team id for slot i (any small int; only
 *               equality matters)
 *  numPlayers - Length of teamOf (clamped to MAX_TANKS)
 *********************************************************/
void botManagerSetTeams(struct ServerSim *sim,
                        const BYTE *teamOf, BYTE numPlayers);

/*********************************************************
 *NAME:          botManagerDeliverInternalMessage
 *PURPOSE:
 *  Fans an internal (messagedest=0) brain message from
 *  fromPlayer's bot into every allied bot's MessageState
 *  inbox. Used by brain_data.c so the GoalHunter
 *  coordination slate (/info state, /info extra) and any
 *  future bot-to-bot signalling can ride the same brain API
 *  as real chat without touching the chat wire or any
 *  human's newswire. Non-bot allies are skipped because
 *  there is no inbox to write into and human visibility is
 *  the whole thing we are avoiding here. No-op for slots
 *  that aren't active bots in this sim.
 *
 *ARGUMENTS:
 *  sim        - The ServerSim hosting the bot manager
 *  fromPlayer - Slot of the bot that produced the message
 *  msg        - C string (no length prefix); will be wrapped
 *               into the inbox Pascal-string format. May be
 *               truncated to PACKET_MAX_CHAT_MESSAGE bytes.
 *********************************************************/
void botManagerDeliverInternalMessage(struct ServerSim *sim,
                                      BYTE fromPlayer,
                                      const char *msg);

/*********************************************************
 *NAME:          botManagerQueueInternalMessage
 *PURPOSE:
 *  Thread-safe front end to botManagerDeliverInternalMessage
 *  for callers running on a bot worker thread (i.e. anything
 *  reached from brain.think). Copies the message into the
 *  SENDING bot's own BotJobCtx slot — which only that bot's
 *  worker touches — instead of writing into every allied
 *  bot's inbox from inside the parallel stage. Stage 3 of
 *  botManagerTick then performs the real fan-out serially,
 *  in ascending jobIndices order.
 *
 *  Use this from worker context. Call the Deliver function
 *  directly only from the producer thread.
 *
 *  See the BotJobCtx pendingInternalMsg comment for the
 *  deliberate semantic change: messages now always arrive on
 *  the following tick, for every receiver.
 *
 *ARGUMENTS:
 *  sim        - The ServerSim hosting the bot manager
 *  fromPlayer - Slot of the bot that produced the message
 *  msg        - C string (no length prefix). Truncated to the
 *               inbox slot size; on queue overflow the oldest
 *               pending message is dropped.
 *********************************************************/
void botManagerQueueInternalMessage(struct ServerSim *sim,
                                    BYTE fromPlayer,
                                    const char *msg);

/* Shortest gap, in sim ticks, between two smart pings from one bot. A bot
 * thinks every tick and can decide to ping on any of them, so without a
 * floor of its own a re-planning bot could put a marker on the team's map
 * fifty times a second. Twenty-five ticks is half a second. Requests that
 * arrive inside the gap are dropped and the brain is not told. */
#define BOT_PING_MIN_GAP_TICKS 25

/*********************************************************
 *NAME:          botManagerQueuePing
 *PURPOSE:
 *  Queues a CMD_PING from a bot's own player slot, for the
 *  producer thread to apply in Stage 3 of botManagerTick.
 *  Called from brain_data.c when a brain's think returned a
 *  ping request, which happens on a bot worker thread — the
 *  same reason the bot's chat is queued rather than sent.
 *
 *  Rate-limited to one ping per bot per
 *  BOT_PING_MIN_GAP_TICKS; extras are dropped in silence.
 *  The command still passes the server's own ping gates when
 *  it is applied, so a queued ping is not a granted one.
 *
 *ARGUMENTS:
 *  sim        - The ServerSim hosting the bot manager
 *  fromPlayer - Slot of the bot placing the ping
 *  kind       - A PING_KIND_* value
 *  worldX     - World X, 256 units to a map square
 *  worldY     - World Y, 256 units to a map square
 *********************************************************/
void botManagerQueuePing(struct ServerSim *sim, BYTE fromPlayer,
                         uint8_t kind, uint16_t worldX, uint16_t worldY);

/*********************************************************
 *NAME:          botManagerQueueOrderStatus
 *PURPOSE:
 *  Queues a CMD_BOT_ORDER_STATUS from a bot's own player
 *  slot, the way botManagerQueuePing queues a ping: called on
 *  a bot worker thread, applied by the producer thread in
 *  Stage 3 of botManagerTick. One per think; a second is
 *  dropped. It does not use the ping's gap or its queue
 *  places. The server's own checks and rate limit apply when
 *  it is applied.
 *
 *ARGUMENTS:
 *  sim        - The ServerSim hosting the bot manager
 *  fromPlayer - Slot of the bot
 *  status     - The status, and the player it is for
 *********************************************************/
void botManagerQueueOrderStatus(struct ServerSim *sim, BYTE fromPlayer,
                                const CmdBotOrderStatus *status);

/* Bot-comms debug logger. Appends to "botmsg_debug.log" in the CWD, but ONLY
 * when bot debug mode is on (set via -braindebug / SetDefaultDebugMode) — a
 * no-op otherwise. Used to audit the internal message bus on a dedicated server
 * where SDL_Log output isn't visible. */
void botMsgDebugLog(const char *fmt, ...);

/*********************************************************
 *NAME:          botManagerRemoveBot
 *PURPOSE:
 *  Destroys a bot's brain, transport, and ClientSim.
 *  Removes the player from the ServerSim.
 *
 *ARGUMENTS:
 *  sim       - The ServerSim
 *  playerNum - Player slot to remove
 *********************************************************/
void botManagerRemoveBot(struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerRemoveBotKeepSeat
 *PURPOSE:
 *  Takes a bot off the field and parks its runner, leaving
 *  the player in the ServerSim. For a seat that is being
 *  taken off the field and kept: the roster entry, the team
 *  and the alliance are the caller's to keep, and the
 *  ClientSim, the control subscription and the brain wait
 *  in the context for the next fielding of the seat.
 *
 *  The tank, the man and the base timer are NOT this call's
 *  — the seat's owner takes those back, because the tank
 *  leaves the world.
 *
 *ARGUMENTS:
 *  sim       - The ServerSim
 *  playerNum - Player slot whose bot comes off the field
 *********************************************************/
void botManagerRemoveBotKeepSeat(struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerReleaseParkedRunner
 *PURPOSE:
 *  Destroys a parked runner — brain, control subscription
 *  and ClientSim — without touching the roster seat in
 *  front of it. A no-op on a slot holding no parked runner,
 *  so a caller can hand it any slot.
 *
 *  For the two places one slot's runner must go: the seat
 *  itself leaving the roster (serverSimRemoveBot) and
 *  botManagerDestroy. Use the plural below for a round
 *  ending.
 *
 *ARGUMENTS:
 *  sim       - The ServerSim
 *  playerNum - Player slot to release
 *********************************************************/
void botManagerReleaseParkedRunner(struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerReleaseParkedRunners
 *PURPOSE:
 *  The same for every slot: the round is over, so no parked
 *  runner carries into the next one.
 *
 *  A parked brain keeps its state table — that is what
 *  makes a resume worth having within a round, and what
 *  makes one across a round boundary wrong: the brain would
 *  open the new round still remembering the last one's
 *  goal, owners and influence (see the round-start comment
 *  in botManagerOnGameStart). The map does not come into
 *  it; every resume reloads that.
 *
 *  Called at the three round ends — serverSimReturnToLobby,
 *  the map rotation, and the empty reset — and at a countdown
 *  abandoned (serverSimAbortCountdown), where the round the
 *  warm built them for never starts. Not at the round START:
 *  that path only runs when the pool holds an active bot, and
 *  a round whose bots were all parked has none.
 *
 *ARGUMENTS:
 *  sim - The ServerSim
 *********************************************************/
void botManagerReleaseParkedRunners(struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerWarmRunner
 *PURPOSE:
 *  Build a runner for a seat that has none and park it, so
 *  the fielding that wants it is a resume rather than a
 *  build. No roster change: the seat is not fielded, not
 *  counted and not announced — only the ClientSim, the
 *  control subscription and the brain come into being.
 *
 *  Built with the table the caller hands it, which is the
 *  seat's — the one its team was written with. A spawn that
 *  names the seat with that table, or with none of its own
 *  and so with the seat's, matches this runner and resumes
 *  it. A spawn carrying a different table does not match and
 *  rebuilds. The context is marked warmed, so a rebuild
 *  where the seat's table was empty and the spawn's is not
 *  is reported at INFO as the expected cost of a spawn
 *  carrying configuration its team did not, rather than as a
 *  script handing the seat two different tables.
 *
 *  Returns false, having built nothing, when the slot
 *  already holds a runner (active or parked), when no brain
 *  path is given, or when the build fails.
 *
 *ARGUMENTS:
 *  sim       - The ServerSim
 *  playerNum - The seat to warm
 *  brainPath - Path to the brain .lua the seat will run
 *  brainName - Display name for the bot (the seat's)
 *  ai        - AI advantage level
 *  init      - The table to build it with; copied, and NULL
 *              means no pairs
 *********************************************************/
bool botManagerWarmRunner(struct ServerSim *sim, BYTE playerNum,
                          const char *brainPath, const char *brainName,
                          aiType ai, const ScnTable *init);

/*********************************************************
 *NAME:          botManagerDestroy
 *PURPOSE:
 *  Removes all active bots.
 *
 *ARGUMENTS:
 *  sim - The ServerSim
 *********************************************************/
void botManagerDestroy(struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerGetNumBots
 *PURPOSE:
 *  Returns the number of currently active bots.
 *********************************************************/
BYTE botManagerGetNumBots(const struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerIsBot
 *PURPOSE:
 *  Returns whether the given player slot is an active bot.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to check
 *********************************************************/
bool botManagerIsBot(const struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerSeatBrainName
 *PURPOSE:
 *  The name of the brain last loaded for a seat's bot, as
 *  botManagerGetBotInfo gives it: "GoalHunter" for
 *  Brains/GoalHunter/init.lua. Unlike botManagerGetBotInfo
 *  it still answers while the bot is being removed, when
 *  the seat no longer reads as an active bot. "" when no
 *  brain was loaded for the seat.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to name the brain of
 *  out       - Receives the name
 *  outCap    - Size of out in bytes
 *********************************************************/
void botManagerSeatBrainName(const struct ServerSim *sim, BYTE playerNum,
                             char *out, size_t outCap);

/*********************************************************
 *NAME:          botManagerHasRunner
 *PURPOSE:
 *  Whether the pool holds a runner for this slot at all —
 *  an active bot's, or one parked behind a held seat.
 *  Distinct from botManagerIsBot, which answers only for a
 *  bot on the field; the warm pass needs the wider question
 *  so it does not build a second runner for a seat that has
 *  one waiting.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to check
 *********************************************************/
bool botManagerHasRunner(const struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerGetBrainPathfinder
 *PURPOSE:
 *  Returns the BrainPathfinder for the given bot slot,
 *  or NULL if the slot is not an active bot.
 *  Read-only access for debug overlays.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to query
 *********************************************************/
BrainPathfinder *botManagerGetBrainPathfinder(const struct ServerSim *sim,
                                              BYTE playerNum);

/*********************************************************
 *NAME:          botManagerGetOverlayCmds
 *PURPOSE:
 *  Returns the per-bot overlay command buffer the brain
 *  populates each tick via overlay_* Lua calls. Read-only
 *  access for renderers (BrainTest, recording capture).
 *  Returns NULL if the slot is not an active bot.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to query
 *********************************************************/
OverlayCmdBuffer *botManagerGetOverlayCmds(const struct ServerSim *sim,
                                           BYTE playerNum);

/*********************************************************
 *NAME:          botManagerGetLastThinkMs
 *PURPOSE:
 *  Wall-clock duration of the bot's most recent
 *  brain.think() call, in milliseconds. Updated every
 *  botManagerTick. Returns 0 if the slot is inactive.
 *  Used by debug HUDs and perf graphs.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to query
 *********************************************************/
double botManagerGetLastThinkMs(const struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerComputePerBotTargetMs
 *PURPOSE:
 *  Returns the per-bot brain-tick budget estimate, in
 *  milliseconds, for the given bot count, with the fixed
 *  6 ms sim reserve. This is the figure for bot-count
 *  estimates (the lobby's bot host rows): it does not move
 *  with the live sim reserve, so an estimate does not jump
 *  after a round. The target the brains are given each
 *  tick uses the live reserve (-brain-sim-reserve) instead;
 *  read it from botManagerGetPoolStats / GetBotInfo.
 *  Folds in an EWMA of recent serial-stage cost so the
 *  budget tightens when the rest of the tick gets busier
 *  and loosens when it doesn't.
 *
 *  Producer-thread only — reads the EWMA without
 *  synchronisation. Returns the full tick target if the
 *  EWMA hasn't been seeded yet or no bots are active.
 *
 *ARGUMENTS:
 *  activeBots - Number of bots that will dispatch this tick
 *********************************************************/
double botManagerComputePerBotTargetMs(const struct ServerSim *sim,
                                       int activeBots);

/*********************************************************
 *NAME:          botManagerSetFrameStart
 *PURPOSE:
 *  The host gives the start of this frame (an SDL
 *  performance counter) before the frame's sim tick. When
 *  bots are more than runners, the after-think GC runs
 *  after all thinks, up to 20 ms from this start minus the
 *  2 ms safety margin. Without it the tick uses its own
 *  start. Producer thread only.
 *********************************************************/
void botManagerSetFrameStart(struct ServerSim *sim, uint64_t counter);

/*********************************************************
 *NAME:          botManagerSetSlowMoDebug / botManagerGetSlowMoDebug
 *PURPOSE:
 *  BrainTest "slow-motion" debug mode. When enabled, every
 *  brain.think() is handed an oversized per-tick budget, so it
 *  runs its full capacity tier and is never truncated by the
 *  budget hook, and the consecutive-crash kick is suppressed so
 *  a crashing / over-budget bot stays in the game for
 *  inspection instead of being removed.
 *
 *  Default OFF. The real game / WinBoloDS never enables it, so
 *  production timing and behaviour are unchanged — this only
 *  affects a host that explicitly turns it on (BrainTest). The
 *  matching wall-clock slowdown is paced by the host's tick
 *  scheduler, not here.
 *
 *  ALSO suppresses the consecutive-crash kick, so a brain that
 *  crashes every tick is not removed from the game.
 *
 *  Process-global (a debug toggle, not per-sim game state).
 *********************************************************/
void botManagerSetSlowMoDebug(int on);
int  botManagerGetSlowMoDebug(void);

/*********************************************************
 *NAME:          botManagerSetModelClock
 *PURPOSE:
 *  -brain-model-clock <profile> (measurement runs only). The brain's
 *  clocks (clock_us, os.clock, brain.lastThinkMs, brain.targetMs) read
 *  MODEL time made from the C work counts and the cost table
 *  (brain_cost_table.h) x the profile's speed, so a seeded game is the
 *  same game on any PC and any -threads, and the brain plans as on the
 *  profile's host. The caller also turns on slow-mo (no truncation, no
 *  crash kick). Returns 0 for an unknown profile. Process-global; set
 *  before any brain loads. Off by default.
 *********************************************************/
int  botManagerSetModelClock(const char *profile);
int  botManagerGetModelClockOn(void);
/* The profile names, comma separated, for help and errors. */
const char *botManagerModelClockProfiles(void);

/*********************************************************
 *NAME:          botManagerSetModelKill
 *PURPOSE:
 *  -brain-model-kill on|off (with -brain-model-clock only). On: the
 *  budget hook kills a think when its MODEL elapsed time reaches the
 *  model target (brain.targetMs), the same rule as the real kill on wall
 *  time, through the same tick_budget_exceeded path (brain.wasKilled next
 *  tick, overrun count, killbot.log). Model time only, so it is
 *  deterministic. Default: on when the model clock is on. Off: model runs
 *  as before (no think is killed). Returns 0 for a bad spec.
 *  Process-global. botManagerGetModelKillOn is 1 only with the model
 *  clock on and the kill not turned off.
 *********************************************************/
int  botManagerSetModelKill(const char *spec);
int  botManagerGetModelKillOn(void);
/* The model kill limit in ns for a model target in ms (rounded); 0 for a
 * target <= 0. */
uint64_t botManagerModelKillLimitNs(double targetMs);
/* 1 when a think with this model elapsed ns is at or past the limit; never
 * for limit 0 (the model kill is off). */
int  botManagerModelKillDue(uint64_t elapsedNs, uint64_t limitNs);
/* The model kill's share of the fixed think cost, in ps, after hookFires
 * budget hook fires (1000 Lua instructions each): the fixed cost (the dead
 * one for a dead tank) x hookFires / the typical fire count of a think,
 * rounded down, and the whole fixed cost from that count on. 0 at 0 fires.
 * The model ms the brain reads always has the whole fixed cost. */
uint64_t botManagerModelFixedSoFarPs(uint32_t hookFires, int dead);

/*********************************************************
 *NAME:          botManagerSetNoLocalBrains / botManagerNoLocalBrains
 *PURPOSE:
 *  WinBoloDS -bothostsonly: no bot brain is ever built in this
 *  process. A bot added, a round start and a seat back from
 *  its Bot Host all leave the seat waiting for a Bot Host
 *  (botManagerIsWaitingHost, the state botManagerHoldRemote
 *  gives): its player, tank and ClientSim are there, it has no
 *  brain, its tank brakes, and a Bot Host may take it
 *  (botManagerSetRemote). A brain swap on such a seat records
 *  the new path only, and no runner is warmed ahead of a round.
 *
 *  Default OFF. Process-global, like the debug toggles above.
 *********************************************************/
void botManagerSetNoLocalBrains(bool on);
bool botManagerNoLocalBrains(void);

/*********************************************************
 *NAME:          botManagerSetNoLocalWaitMs / botManagerNoLocalWaitMs
 *               botManagerNoLocalWaitedTooLong
 *PURPOSE:
 *  With -bothostsonly, how long a seat may wait for a Bot Host in
 *  a running game (-bothostsonly-wait, default
 *  BOT_NO_LOCAL_WAIT_DEFAULT_MS) before the server drops it. It
 *  counts the frames of a running, unpaused game only, as
 *  waitHostFrames does: from when the seat began to wait, or
 *  from the game start for a seat already waiting then. 0 drops
 *  a waiting seat at once. WaitedTooLong: true for a waiting
 *  seat that has waited that long.
 *********************************************************/
#define BOT_NO_LOCAL_WAIT_DEFAULT_MS 30000u
void     botManagerSetNoLocalWaitMs(uint32_t ms);
uint32_t botManagerNoLocalWaitMs(void);
bool     botManagerNoLocalWaitedTooLong(const struct ServerSim *sim,
                                        BYTE playerNum);

/*********************************************************
 *NAME:          botManagerSetBrainTierOverride
 *PURPOSE:
 *  Pin every brain's capacity tier to `tier` (1..10); 0 restores
 *  the dynamic controller. For A/B measurement runs.
 *
 *  The tier is normally derived from lastThinkMs / targetMs, both
 *  wall-clock quantities, so the same seed yields different tiers
 *  on different runs -- and a different tier is a different brain.
 *  Pinning it makes brain decisions reproducible while leaving all
 *  timing telemetry reporting real measured values.
 *
 *  Process-global (a debug toggle, not per-sim game state).
 *********************************************************/
void botManagerSetBrainTierOverride(int tier);
int  botManagerGetBrainTierOverride(void);

/*********************************************************
 *NAME:          botManagerSetBrainTierPlayer
 *PURPOSE:
 *  Test only (-brain-tier-player <player>:<tier>): pin one player's
 *  capacity tier to `tier` (1..10) for the whole game; 0 clears it.
 *  `player` is the 0-based player number the server logs print
 *  ("bot N"). Wins over -brain-tier and over the host tier for that
 *  player. Returns false for a player or tier out of range.
 *
 *  Process-global (a debug toggle, not per-sim game state).
 *********************************************************/
bool botManagerSetBrainTierPlayer(int player, int tier);
int  botManagerGetBrainTierPlayer(int player);

/*********************************************************
 *NAME:          botManagerHostTierReset / botManagerHostTierStep
 *PURPOSE:
 *  The host tier rule as pure functions (unit tested).
 *  Reset: tier 10, no history, calm from `tick`.
 *  Step: feed one tick's average think ms / target ms. The
 *  smoothed ratio (0.8 old + 0.2 new) over cfg->dropRatio is a
 *  drop condition: it drops 1 step if cfg->dropHoldS has passed
 *  since the last drop. With cfg->cheaperOnly, the ratio is also
 *  smoothed per tier, and tier t drops to t-1 only when t-1 is at
 *  least cfg->cheaperMin lower than t; a t-1 with no value yet
 *  counts as cheaper only if the step down to t was itself cheaper
 *  (or t is 10). A drop that is not cheaper does not happen and
 *  does not start the drop hold. Under cfg->raiseRatio, with no drop
 *  condition for cfg->raiseHoldS, it raises 1 step. Holds are in
 *  game ticks, 50 per second. Returns the tier.
 *********************************************************/
void botManagerHostTierReset(BotHostTier *h, uint32_t tick);
int  botManagerHostTierStep(BotHostTier *h, const BotHostTierCfg *cfg,
                            double ratio, uint32_t tick);

/*********************************************************
 *NAME:          botManagerSetBrainLuaSeed
 *PURPOSE:
 *  Seed each brain's Lua math.random deterministically; 0 leaves
 *  the VM default. The per-bot seed is this value combined with the
 *  bot's player number, so bots still differ from each other but
 *  identically across runs.
 *
 *  PUC-Lua 5.4 auto-seeds its generator per process, and the brain
 *  draws from it for decisions that persist (replan_offset staggers
 *  a bot's entire replan cadence), so runs otherwise diverge from
 *  the first tick.
 *
 *  Process-global (a debug toggle, not per-sim game state).
 *********************************************************/
void botManagerSetBrainLuaSeed(long seed);
long botManagerGetBrainLuaSeed(void);

/*********************************************************
 *NAME:          botManagerSetBrainLagMs
 *PURPOSE:
 *  Test only (-brain-lag-ms). Make every in-server brain play as a
 *  client with this round trip: it sees snapshots (and its terrain)
 *  half a round trip late, its inputs reach the server half a round
 *  trip late, it predicts its own tank like a UDP client, its inputs
 *  carry viewTick so its shots get the rewind a client with that view
 *  age gets, and info.ping_ms is the round trip. 0 (the default) is
 *  the zero-lag path, unchanged. Clamped to 0..BOT_LAG_MAX_RTT_MS.
 *  Call before any bot is added. Process-global, like the seed.
 *********************************************************/
#define BOT_LAG_MAX_RTT_MS 600
void botManagerSetBrainLagMs(int rttMs);
int  botManagerGetBrainLagMs(void);

/* Splits a round trip into whole 20 ms frames: the total is the round
 * trip rounded to the nearest frame (half up), the down leg (snapshot
 * age) takes the smaller half and the up leg (input delay) the rest.
 * 60 ms = 1 down + 2 up, 150 ms = 4 + 4. Negative counts as 0; above
 * BOT_LAG_MAX_RTT_MS counts as the maximum. Pure. */
void botLagSplitFrames(int rttMs, int *downFrames, int *upFrames);

/*********************************************************
 *NAME:          botManagerFlushBrainLogs
 *PURPOSE:
 *  Invokes each active bot brain's _G.__brain_flush_logs()
 *  Lua hook, which drains the batched print2 log to disk
 *  immediately. Intended for the host to call when the sim
 *  is paused so the on-screen tick's log is readable.
 *
 *  Producer-thread only, and only safe to call between
 *  ticks (no brain.think() in flight) — it enters each
 *  bot's lua_State directly.
 *
 *ARGUMENTS:
 *  sim - The ServerSim whose bots to flush
 *********************************************************/
void botManagerFlushBrainLogs(struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerRecordSerialMs
 *PURPOSE:
 *  Feed the EWMA with the serial-stage cost of the tick
 *  that just completed (the parts of botManagerTick that
 *  are not the parallel brain-think dispatch). The next
 *  call to botManagerComputePerBotTargetMs uses the
 *  updated EWMA.
 *
 *  Producer-thread only — writes the EWMA without
 *  synchronisation. The first call seeds the EWMA
 *  directly to avoid an init bias toward zero.
 *
 *ARGUMENTS:
 *  ms - Wall-clock milliseconds spent in the tick's
 *       serial stages (snapshot/sync + input send).
 *********************************************************/
void botManagerRecordSerialMs(struct ServerSim *sim, double ms);

/*********************************************************
 *NAME:          botManagerSetSimReserve
 *PURPOSE:
 *  -brain-sim-reserve auto|<ms> (process-global). The ms
 *  the per-bot target keeps back for the frame's non-brain
 *  work (sim, serial, network, mutex).
 *  "auto" (the default): reserve = clamp(1.5 x env + 0.5,
 *  1, 6) ms, env = the envelope of the measured non-brain
 *  ms per frame (up at once, down 2% per frame); 6 ms for
 *  the first 50 frames of a round. Under the model clock,
 *  "auto" is a fixed reserve per profile with no wall-clock
 *  measurement: clamp(1.5 x 300 us x speed + 500 us,
 *  1000 us, 6000 us).
 *  "<ms>": that fixed reserve, live and model alike ("6" is
 *  the old fixed reserve). 0..20.
 *
 *RETURNS:
 *  1 on success, 0 if the text is neither auto nor a ms
 *  value in range.
 *********************************************************/
int  botManagerSetSimReserve(const char *spec);

/*********************************************************
 *NAME:          botManagerRecordFrameMs
 *PURPOSE:
 *  Feed the sim reserve envelope with one running frame's
 *  whole work ms (no sleep to the next frame). The frame's
 *  non-brain ms is that minus the frame's brain dispatch
 *  ms (lastBrainPhaseMs). Producer thread only, once per
 *  frame that ran the bot tick.
 *********************************************************/
void botManagerRecordFrameMs(struct ServerSim *sim, double frameWorkMs);

/*********************************************************
 *NAME:          botManagerGetSimReserveMs
 *PURPOSE:
 *  The sim reserve the next target uses, in ms: the model
 *  reserve under the model clock, else the live one.
 *********************************************************/
double botManagerGetSimReserveMs(const struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerSimReserveEnvStep
 *PURPOSE:
 *  One envelope step (pure; for tests): up at once to a
 *  bigger sample, else down 2% of the gap.
 *********************************************************/
double botManagerSimReserveEnvStep(double env, double sampleMs);

/*********************************************************
 *NAME:          botManagerSimReserveFromEnv
 *PURPOSE:
 *  reserve = clamp(1.5 x env + 0.5, 1, 6) ms (pure).
 *********************************************************/
double botManagerSimReserveFromEnv(double envMs);

/*********************************************************
 *NAME:          botManagerModelSimReserveUs
 *PURPOSE:
 *  The model clock's auto reserve in us for a profile
 *  speed (pure, integer): clamp(450 x speedMilli / 1000 +
 *  500, 1000, 6000).
 *********************************************************/
uint32_t botManagerModelSimReserveUs(uint32_t speedMilli);

/*********************************************************
 *NAME:          botManagerHasAnyBot
 *PURPOSE:
 *  Returns whether any bot slot is currently active. Used
 *  by the server `info` command to decide whether to print
 *  the bot pool summary block. Producer-thread only — caller
 *  must hold the server mutex; reads sim->botMgr.bots[] without
 *  synchronisation.
 *********************************************************/
bool botManagerHasAnyBot(const struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerGetBotInfo
 *PURPOSE:
 *  Fills `out` with telemetry for the given bot slot.
 *  Returns false (and zeros `out`) when the slot is not an
 *  active bot.
 *
 *  Producer-thread only — caller must hold the server mutex
 *  so no brain tick is in flight; the accessor reads the
 *  bot's lastThinkMs / overrunCount and walks sim->botMgr.bots[]
 *  without synchronisation.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to query
 *  out       - Output struct to fill
 *********************************************************/
bool botManagerGetBotInfo(const struct ServerSim *sim, BYTE playerNum,
                          BotInfo *out);

/*********************************************************
 *NAME:          botManagerGetClientAllieRow
 *PURPOSE:
 *  [ALLY-AUDIT] support: one row of a bot's CLIENT-side alliance
 *  matrix (cs->sim.plyrs->item[row].allie) — the matrix the tank
 *  renderer actually reads (client_render → playersMakeScreenTanks),
 *  as opposed to the server matrix. Returns 0 when the bot/row
 *  doesn't exist.
 *
 *ARGUMENTS:
 *  botPlayer - Bot slot whose ClientSim to read
 *  row       - Player row within that client's matrix
 *********************************************************/
uint32_t botManagerGetClientAllieRow(const struct ServerSim *sim,
                                     BYTE botPlayer, BYTE row);

/*********************************************************
 *NAME:          botManagerSyncClientAlliances
 *PURPOSE:
 *  Copies the SERVER alliance matrix into every in-process bot
 *  ClientSim's players object. The tank renderer colours sprites
 *  from the followed bot's CLIENT-side matrix; if that copy misses
 *  the CTRL_ALLIANCE_RESET at startup, allies render as red enemies.
 *  Called by serverSimReapplyTeamAlliances after publishing the
 *  control event (which remains the path for remote clients).
 *********************************************************/
void botManagerSyncClientAlliances(struct ServerSim *sim);

/*********************************************************
*NAME:          botManagerRunnerBuildCount
*PURPOSE:
*  How many brain runners this server has built, counting
*  from the manager's own start. A resumed park costs none,
*  so the difference across a wave says whether its spawns
*  reused the warmed runners or paid for new VMs.
*
*  Monotonic and never reset by a round, so a caller takes
*  the reading it wants to measure from and subtracts.
*  Zero for a NULL sim.
*********************************************************/
uint32_t botManagerRunnerBuildCount(const struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerGetPoolStats
 *PURPOSE:
 *  Fills `out` with pool-wide telemetry: worker count,
 *  active bots, serial-stage EWMA, the per-bot target the
 *  next tick will use, the most recent brain-dispatch
 *  wall-clock, and the sum of per-bot overrun counters.
 *
 *  Producer-thread only — caller must hold the server mutex;
 *  reads sim->botMgr EWMAs and walks sim->botMgr.bots[] without
 *  synchronisation.
 *
 *ARGUMENTS:
 *  out - Output struct to fill (must not be NULL)
 *********************************************************/
void botManagerGetPoolStats(const struct ServerSim *sim, BotPoolStats *out);

/*********************************************************
 *NAME:          botManagerGetActiveBotCount
 *PURPOSE:
 *  Returns the count of currently-active bot slots.
 *
 *  Worker-thread safe. Reads only bots[i].active, which the
 *  producer thread mutates between ticks (add/remove run
 *  producer-side), so worker-thread reads during brain.think
 *  see a stable count. Worst case on a 1→2 transition is
 *  the new bot's first tick observes the new count one tick
 *  early — fine for safety guards.
 *
 *  The heavier botManagerGetPoolStats remains producer-only;
 *  use this when only the active-bot count is needed.
 *********************************************************/
int botManagerGetActiveBotCount(const struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerActiveBotCountForLua
 *PURPOSE:
 *  Active-bot count for the sim that owns the bot whose
 *  lua_State this is. Used by brain C bindings that have
 *  only an L (e.g. GoalHunter's pillcontrib overlay) and
 *  need to gate on multi-bot vs single-bot mode.
 *
 *  Returns 0 when L has no associated bot (e.g. the
 *  singleton GUI brain) so callers using a `> 1` multi-bot
 *  check still let the binding run.
 *********************************************************/
int botManagerActiveBotCountForLua(struct lua_State *L);

/*********************************************************
 *NAME:          botManagerSetLuaGlobalString
 *PURPOSE:
 *  Set a string-valued global in the bot's Lua state by
 *  pushing the value on the stack. Use this instead of
 *  building `_G.name="value"` source text, which breaks on
 *  any value holding a backslash or a quote (Windows
 *  paths). Returns false when the bot is inactive.
 *
 *ARGUMENTS:
 *  playerNum - Player slot
 *  name      - Global name
 *  value     - String value
 *********************************************************/
bool botManagerSetLuaGlobalString(struct ServerSim *sim, BYTE playerNum,
                                  const char *name, const char *value);

/*********************************************************
 *NAME:          botManagerSetBotInitTable
 *PURPOSE:
 *  Replace a bot's init table: the bot's own copy (what a
 *  later brain swap rebuilds its VM from) and, when the
 *  brain is running, the BRAIN_INIT global plus a call to
 *  the brain's Brain.on_init(t).
 *
 *  A seat off the field takes it too while its runner is
 *  parked: the VM is still standing, so the global is
 *  written where it sits and the refield resumes onto it.
 *
 *  Producer thread only, between ticks — the brain's Lua
 *  state belongs to a worker during the think stage.
 *
 *  Returns false when the seat has no runner at all, or
 *  when the brain's on_init raised (which is logged, not
 *  fatal).
 *
 *ARGUMENTS:
 *  playerNum - Bot slot
 *  init      - The new table; NULL empties it
 *********************************************************/
bool botManagerSetBotInitTable(struct ServerSim *sim, BYTE playerNum,
                               const ScnTable *init);

/*********************************************************
 *NAME:          botManagerGetBotInitTable
 *PURPOSE:
 *  The init table a bot is holding now — the one it was
 *  created with, or the last one handed to it. NULL when
 *  the seat has no runner, fielded or parked. The pointer
 *  is the bot's own and lives as long as the runner does.
 *********************************************************/
const ScnTable *botManagerGetBotInitTable(struct ServerSim *sim,
                                          BYTE playerNum);

/*********************************************************
 *NAME:          botManagerResetInitTablesToAdded
 *PURPOSE:
 *  Put every playing bot's init table back to the one it
 *  was added with, undoing any game.bot_init a scenario
 *  made. Only the bot's own copy is written; the brain
 *  reads it at the round-start reload that follows
 *  (botManagerOnGameStart), so no Lua state is touched.
 *
 *  A parked runner is left alone: it is released at the
 *  round end, and its VM still holds whatever it was told.
 *
 *  Producer thread only, between ticks.
 *********************************************************/
void botManagerResetInitTablesToAdded(struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerForgetAddedInit
 *PURPOSE:
 *  Empty the table a playing bot was added with, so the
 *  next round start puts it on an empty table. The table
 *  the brain holds now (initTable) is not changed.
 *
 *  For a scenario spawn onto a free seat: the bot outlives
 *  the scenario, and the table it was spawned with is the
 *  scenario's. Nothing for a seat with no playing bot.
 *
 *  Producer thread only, between ticks.
 *********************************************************/
void botManagerForgetAddedInit(struct ServerSim *sim, BYTE playerNum);

/*********************************************************
 *NAME:          botManagerEvalLuaString
 *PURPOSE:
 *  Compile + run a Lua chunk in the bot's state and return
 *  the resulting string (NULL if the chunk doesn't produce
 *  a string, the bot is inactive, or evaluation fails).
 *  Caller owns the returned buffer and must free() it.
 *
 *  Used by BrainTest's panel system to poll
 *  brain.get_pool_breakdown() etc. on demand.
 *
 *ARGUMENTS:
 *  playerNum - Player slot
 *  src       - Lua chunk; should `return <something>`
 *********************************************************/
char *botManagerEvalLuaString(struct ServerSim *sim, BYTE playerNum,
                              const char *src);

/*********************************************************
 *NAME:          botManagerExecLua
 *PURPOSE:
 *  Compile + run a string of Lua code in the given bot's
 *  Lua state. Used by hosts (e.g. BrainTest) to push UI
 *  toggle state into the brain's globals each frame.
 *  Errors are swallowed; returns false on any failure.
 *
 *ARGUMENTS:
 *  playerNum - Bot slot
 *  src       - Lua source string (NUL-terminated)
 *********************************************************/
bool botManagerExecLua(struct ServerSim *sim, BYTE playerNum,
                       const char *src);

/*********************************************************
 *NAME:          botManagerScenarioHint
 *PURPOSE:
 *  Hand one bot's brain a scenario's hint: the table's
 *  pairs are built on that bot's Lua stack and its
 *  on_scenario_hint is called with them. No part of the
 *  table is ever compiled, so a scenario author's bytes
 *  never reach the VM as code.
 *
 *  Returns true when the brain had a handler and it
 *  returned. False is the bot being inactive, its brain
 *  not running, the brain not defining the handler, or
 *  the handler raising — the last of which is the only
 *  one that leaves a line in the log. The funnel's arm
 *  answers its script the same either way: a scenario
 *  cannot know which brains a server runs.
 *
 *ARGUMENTS:
 *  playerNum - Bot slot
 *  hint      - the pairs to hand it; a verb is one of them
 *********************************************************/
bool botManagerScenarioHint(struct ServerSim *sim, BYTE playerNum,
                            const ScnTable *hint);

/*********************************************************
 *NAME:          botManagerToggleAllBrainDebugMode
 *PURPOSE:
 *  Flip the BRAIN_DEBUG_MODE Lua global on every active bot.
 *  Used by BrainTest's debug-toggle hotkey so the user can
 *  feel production perf without reloading the bot. Returns
 *  the new value (true = debug now on).
 *
 *  Note: only affects un-stripped Lua source. For brains
 *  loaded from stripped opt/, the lua_strip pass already
 *  removed `if BRAIN_DEBUG_MODE then ... end` blocks at
 *  build time, so toggling has no runtime effect there.
 *********************************************************/
bool botManagerToggleAllBrainDebugMode(struct ServerSim *sim);

/*********************************************************
 *NAME:          botManagerShouldAbort
 *PURPOSE:
 *  Returns true if the bot whose lua_State this is has had
 *  its tick-budget exceeded for the current tick. Inner C
 *  loops invoked from cpf_/wsim_/NA bindings poll this at
 *  their natural checkpoint and break out with a partial
 *  result; the count hook then raises tick_budget_exceeded
 *  on the Lua side once control returns to the VM.
 *
 *  Works because botManagerAddBot stashes BotContext * in
 *  lua_getextraspace(L). Returns false if the lua_State has
 *  no associated bot (e.g. the singleton GUI brain) so loops
 *  outside the worker pool stay unbounded.
 *********************************************************/
bool botManagerShouldAbort(struct lua_State *L);

/*********************************************************
 *NAME:          botManagerLastKillSite
 *PURPOSE:
 *  Returns the "<short_src>:<line>" captured by the count
 *  hook the last time it killed this bot's think, or "" if
 *  the lua_State has no associated bot / has never been
 *  killed. Never returns NULL. Points at BotContext storage
 *  that outlives the call within the tick — braincore.c uses
 *  it to label the partial print2 flush it performs on the
 *  kill path.
 *********************************************************/
const char *botManagerLastKillSite(struct lua_State *L);

/*********************************************************
 *NAME:          botManagerGetGoalInfo
 *PURPOSE:
 *  Reads the brain's current goal and last evaluated
 *  candidate pool from the Lua state. Returns false if
 *  the bot slot is not active or has no Lua state.
 *
 *ARGUMENTS:
 *  playerNum - Player slot to query
 *  out       - Output struct to fill
 *********************************************************/
bool botManagerGetGoalInfo(const struct ServerSim *sim, BYTE playerNum,
                           BrainGoalInfo *out);

/* The same three queries on a brain's own lua_State, for a brain that no
 * ServerSim holds (the Bot Host's seats). botBrainEvalLuaString returns a
 * malloc'd string the caller frees, or NULL. */
bool  botBrainGetGoalInfo(struct lua_State *L, BrainGoalInfo *out);
char *botBrainEvalLuaString(struct lua_State *L, const char *src);
bool  botBrainExecLua(struct lua_State *L, const char *src);

#endif /* BOT_MANAGER_H */
