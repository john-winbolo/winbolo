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
 *Name:          Server Lifecycle
 *Filename:      server_lifecycle.h
 *Author:        John Morrison
 *Purpose:
 *  Shared startup / per-tick / shutdown for the dedicated
 *  server and the in-process GUI host. Single instance per
 *  process.
 *********************************************************/

#ifndef SERVER_LIFECYCLE_H
#define SERVER_LIFECYCLE_H

#include "global.h"  /* GAME_TICK_LENGTH */
#include "server_sim.h"
#include "server_voice_mode.h"  /* ServerVoiceMode — the voiceMode field below */
#include "slow_tick_record.h"   /* SlowTickParts — serverLifecycleSlowTickCheck */
#include "upload_policy.h"

#define SERVER_TICK_LENGTH (GAME_TICK_LENGTH * 2)

/* Override the operator-controlled upload policies and storage caps.
 * Called once at startup after transportUdpServerCreate. A maxFiles or
 * maxStorageBytes value of 0 leaves that cap at the create-time default
 * (64 files / 8 MiB) — lets the GUI host-and-play path use ServerInstanceConfig
 * zero-init without explicit values. policy is always applied (0 = ALLOW).
 * persistDir is the absolute directory PERSIST-policy uploads are written to;
 * NULL or "" leaves it unset (writes fall back to "<mapDirRoot>/Uploads").
 * The script* arguments are the same for player scripts: scriptPolicy is
 * always applied (0 = ALLOW), a scriptMaxFiles or scriptMaxStorageBytes of 0
 * keeps the create-time default (32 files / 64 MiB). */
void transportUdpServerSetUploadConfig(UploadPolicy policy,
                                       uint8_t maxFiles,
                                       uint32_t maxStorageBytes,
                                       const char *persistDir,
                                       ScriptUploadPolicy scriptPolicy,
                                       uint8_t scriptMaxFiles,
                                       uint32_t scriptMaxStorageBytes);

typedef struct {
  unsigned short udpPort;
  const char    *bindAddr;        /* "" or NULL = the any address */
  const char    *password;        /* "" or NULL = no password */
  BYTE           maxPlayers;
  BYTE           maxSpectators;    /* cap on spectator connections; 0 = spectating disabled */
  uint16_t       specDelaySeconds; /* spectator view delay in seconds; 0 = live (no floor) */

  bool           acceptRemoteClients; /* false = skip UDP bind, WBN, tracker
                                         and NAT portmap setup; serverInstanceTick
                                         short-circuits per-tick UDP send/drain;
                                         serverInstanceShutdown skips matching
                                         teardown. */

  bool           useWbn;          /* false = skip winbolonetCreateServer */
  BYTE           compTanks;       /* AI type — only used when useWbn */

  bool           useTracker;      /* false = skip tracker periodic update */
  const char    *trackerAddr;     /* required if useTracker */
  unsigned short trackerPort;     /* required if useTracker */

  bool           useNatKeepalive; /* fire transportUdpServerSendNatKeepalive
                                     on the tracker connection ~every 25s,
                                     to keep the host's NAT mapping alive
                                     for tracker push-back. */

  bool           useNatPortmap;   /* request UPnP/NAT-PMP/PCP port mapping
                                     via libplum on startup, release on
                                     shutdown.  Hosted MP sets true;
                                     dedicated defaults false (admins
                                     control routers). */

  bool           mdnsAdvertise;   /* advertise the game on the LAN via mDNS
                                     (_winbolo._udp.local). Listen-server
                                     hosts set true; dedicated defaults
                                     false (opt in with -mdns). */

  ServerVoiceMode voiceMode;      /* the voice mode the server runs.
                                     serverVoiceOff forwards no voice at all —
                                     the server still drains each client's
                                     voice ring so a client that sends anyway
                                     cannot stall on it. serverVoiceProximity
                                     is not implemented and forwards like
                                     serverVoiceOn. Zero-init =
                                     serverVoiceOn; the dedicated server sets
                                     serverVoiceOff from -no-voice. */

  /* What the game finder shows for this server in place of its address:
   * a short name and a longer description. NULL or "" = none, and the
   * finder falls back to the address. Sanitised and cut to
   * SERVER_NAME_MAX / SERVER_DESC_MAX bytes by the sim's setters. */
  const char    *serverName;
  const char    *serverDescription;

  /* Operator-controlled handling for client-pushed map uploads.
   * Zero-init = ALLOW + transport defaults (64 files / 8 MiB), so the GUI
   * host-and-play path needs no explicit plumbing. */
  UploadPolicy   uploadPolicy;
  uint8_t        uploadMaxFiles;        /* 0 = leave transport default (64) */
  uint32_t       uploadMaxStorageBytes; /* 0 = leave transport default (8 MiB) */

  /* Absolute directory for PERSIST-policy uploaded maps. NULL = the
   * built-in "<mapDirRoot>/Uploads". A GUI host points this under the
   * prefs path since its maps root is a read-only bundle. */
  const char    *uploadPersistDir;

  /* Operator-controlled handling for player-uploaded scripts.
   * Zero-init = ALLOW + transport defaults (32 files / 64 MiB). */
  ScriptUploadPolicy scriptUploadPolicy;
  uint8_t        scriptUploadMaxFiles;        /* 0 = leave transport default (32) */
  uint32_t       scriptUploadMaxStorageBytes; /* 0 = leave transport default (64 MiB) */

  /* Absolute directory for PERSIST-policy uploaded scripts. NULL = the
   * built-in "<mapDirRoot>/Uploads/Scripts". */
  const char    *scriptUploadDir;
  bool           noScriptSharing; /* refuse players' requests for script copies; zero-init shares */

  /* Directory ALLOW-policy uploaded scripts land in for the session, emptied
   * at startup, at shutdown and when the lobby resets. NULL = the built-in
   * "<mapDirRoot>/Uploads/Session-<udpPort>", one per server on a shared map
   * root. A GUI host points this under the prefs path, as it does
   * uploadPersistDir. */
  const char    *scriptSessionDir;

  /* Initial state + lobby/per-sim toggles applied by serverInstanceStartup.
   * Zero-init means "don't touch what serverSimCreate* set" for the lobby
   * branch, and "match the new-cfg defaults (false / 0 / NULL / aiNone)"
   * for the rest. lobbyEnabled and skipLobby are mutually exclusive;
   * skipLobby wins if both are set. */
  bool           lobbyEnabled;        /* true → host wants a lobby. Joiners
                                       * follow whatever phase the server
                                       * reports. */
  bool           skipLobby;           /* true → enter running state directly
                                       * (tutorial, gym, bg_game, braintest,
                                       * headless --fast). Mutually exclusive
                                       * with lobbyEnabled. */
  bool           teamSidesNoLobby;    /* -teamsides: a skipLobby start puts
                                       * teams 1 and 2 on the default side
                                       * pair for the map's shape, as a
                                       * lobby start does. Not used without
                                       * skipLobby. Zero-init = no sides. */
  bool           emptyResetEnabled;   /* serverSimSetEmptyResetEnabled */
  bool           randomStartSides;    /* the default team sides and each
                                       * team's first start on its side are
                                       * drawn at random (GameSim
                                       * randomSideStarts). false keeps
                                       * team 1 on north or east and each
                                       * team's first start chosen by the
                                       * fixed ranking. The dedicated
                                       * server leaves it false. */
  bool           hasPassword;         /* serverSimSetHasPassword */
  const char    *botBrainPath;        /* serverSimSetBotBrainPath; NULL =
                                       * leave unset */
  BYTE           botAiType;           /* serverSimSetBotAiType; aiNone =
                                       * leave unset */
  bool           autoLockOnGameStart; /* serverSimSetAutoLockOnGameStart */
  bool           ranked;              /* serverSimSetRanked. ranked forces
                                       * autoLockOnGameStart inside startup. */
  bool           openHost;            /* serverSimSetOpenHost */
  bool           allowGuests;         /* serverSimSetAllowGuests: logged-out
                                       * web players may join. Reported to
                                       * WinBolo.net only. */
  uint32_t       serverLocks;         /* serverSimSetServerLocks bitmask */
  BYTE           viewPlayer;          /* sim->sim.viewPlayer at startup —
                                       * SP/host/headless designate which
                                       * slot the in-process renderer
                                       * watches. Zero-init = slot 0, the
                                       * SP convention. */
} ServerInstanceConfig;

/* Bind UDP transport, optionally register with WBN, store tracker config
 * for use by serverInstanceTick. The sim must already be created (via
 * serverSimCreate / serverSimCreateRandomMap / serverSimCreateCompressed)
 * with all desired fields set: lobbyEnabled, emptyResetEnabled,
 * autoCloseOnEmpty, hasPassword, mapDirFiles, randomMapEnabled,
 * randomMapConfig, etc. Returns false on UDP bind failure; caller still
 * owns the sim and is responsible for serverSimDestroy. */
bool serverInstanceStartup(ServerSim *sim, const ServerInstanceConfig *cfg);

/* One periodic slice: receive packets, run sim tick(s), drain events,
 * send snapshots, broadcast lobby/state-transition packets, run
 * auto-close + empty-reset checks, and run WBN/tracker periodic
 * updates when their thresholds elapse. Acquires the threading mutex
 * internally to match servermain.c's existing pattern.
 *
 * Caller drives the cadence: dedicated server calls in a 20 ms
 * catch-up loop from its timer callback; the GUI host (commit 3)
 * will call once per 20 ms tick of its own loop. */
void serverInstanceTick(ServerSim *sim);

/* Reverse of startup: stop UDP recv thread (sends PACKET_SERVER_SHUTDOWN
 * to all connected clients), winbolonetDestroy(TRUE) if WBN was active,
 * botManagerDestroy(sim). Does NOT destroy or free sim — caller owns. */
void serverInstanceShutdown(ServerSim *sim);

/* Hands WinBolo.net the result of the round the server is closing with, when
 * it has one that was not reported as the round ended. serverInstanceShutdown
 * calls it before its WinBolo.net quit. A caller that quits the WinBolo.net
 * session itself before the shutdown (the game host uploading its last round
 * log) calls it before that quit: a result that reaches WinBolo.net after
 * the quit is refused. Safe to call twice. */
void serverInstanceReportClosingRound(ServerSim *sim);

/* Live delayed-stream spectator ring for this instance. The full type lives in
 * internal/spectator_ring.h (T2 sim-internal); only a pointer is exposed here
 * so this header's wider consumers need not pull that header in. */
struct SpectatorRing;

/* Create the live ring and register it with the log tap (serverInstanceStartup
 * calls this for a real MP host once the spectator cap / delay are set). No-op
 * leaving the ring NULL when spectating is disabled (maxSpectators == 0). */
void serverInstanceCreateSpectatorRing(ServerSim *sim);

/* Unregister the tap then free the ring (serverInstanceShutdown calls this).
 * NULL-safe and idempotent. */
void serverInstanceDestroySpectatorRing(void);

/* The live ring handle, or NULL when spectating is disabled / no server is up.
 * For the serve path (2d-c+) and tests. */
struct SpectatorRing *serverInstanceGetSpectatorRing(void);

/* Round-end log-upload hooks for WinBoloDS. Only the dedicated-server
 * binary ships server_dedicated_log.c (it touches servermain.c-owned
 * globals and the http stack); the other server_static consumers
 * (WinBolo, WinBoloHeadless, winbolo_gym, WinBoloUnitTests) leave
 * these unset and the lifecycle treats them as no-ops. WinBoloDS
 * registers serverDedicatedLogStashCurrentRound /
 * serverDedicatedLogFlushPendingUpload via serverDedicatedLogInstall
 * at startup. */
void serverLifecycleSetRoundLogHooks(void (*stash)(void),
                                     void (*flush)(void));

typedef enum {
  SERVER_PORTMAP_DISABLED,    /* not requested (dedicated default,
                                 joiners, or BOLO_PORTMAP=OFF builds) */
  SERVER_PORTMAP_PENDING,     /* requested, libplum still working      */
  SERVER_PORTMAP_SUCCEEDED,   /* gateway accepted; externalIp/Port set */
  SERVER_PORTMAP_FAILED,      /* deadline elapsed without a mapping    */
  SERVER_PORTMAP_HOLE_PUNCH_OK,    /* libplum failed but tracker probe
                                      round-trips — joiners on most
                                      networks can still connect via
                                      hole-punching */
  SERVER_PORTMAP_SYMMETRIC_NAT,    /* libplum succeeded but the tracker
                                      sees a different reflexive address
                                      than libplum reported — symmetric
                                      NAT layer means joiners cannot
                                      hole-punch through */
  SERVER_PORTMAP_IPV6_OK           /* no IPv4 path (the status would be
                                      FAILED) but the tracker probe
                                      round-tripped over IPv6, so joiners
                                      with IPv6 can connect; externalIp
                                      is the IPv6 address the tracker saw
                                      (no brackets) */
} ServerPortmapStatus;

typedef struct {
  ServerPortmapStatus status;
  char           externalIp[64];   /* the mapped address when SUCCEEDED,
                                      the tracker's view of the server
                                      otherwise (IPv6 for IPV6_OK), or "" */
  unsigned short externalPort;     /* its port, or 0 */
  unsigned short internalPort;     /* the host's bound UDP port (for UI) */
} ServerPortmapInfo;

/* Snapshot the current port-mapping status.  Takes the threading mutex
 * briefly so the caller never sees a half-written externalIp from
 * libplum's worker thread. */
void serverInstanceGetPortmapInfo(ServerPortmapInfo *out);

/* Whether the running server instance is firing NAT-keepalive "punch"
 * packets at the public tracker (i.e. the equivalent of NOT passing
 * -no-natpunch). FALSE when no instance is running, when keepalive is
 * disabled via gameFront / CLI override, or when the tracker itself
 * is off. Read by the lobby UI so it can hide the "Checking server
 * reachability..." badge for LAN hosts and other no-punch configs. */
bool serverInstanceIsNatPunchActive(void);

/* Called from the recv path when a PACKET_PUNCH_PROBE_REPLY arrives.
 * The reflexive address is what the tracker sees as our external
 * IP:port — used to detect symmetric NAT and confirm bidirectional
 * reachability. Takes the threading mutex briefly to update state
 * read by serverInstanceGetPortmapInfo. */
void serverInstanceRecordProbeReply(const char *reflexiveIp,
                                    unsigned short reflexivePort);

/* The same for a PACKET_PUNCH_PROBE_REPLY6 carrying an IPv6 address: the
 * tracker answered the probe the server sent over IPv6. Kept apart from the
 * IPv4 reply; it decides SERVER_PORTMAP_IPV6_OK when there is no IPv4 path.
 * reflexiveIp is the address text with no brackets. */
void serverInstanceRecordProbeReply6(const char *reflexiveIp,
                                     unsigned short reflexivePort);

#if defined(WB_ENABLE_NETIMPAIR) && WB_ENABLE_NETIMPAIR
/* Test builds only (server_static_test). Sets the port-map state that
 * serverInstanceGetPortmapInfo reads, as a test cannot run libplum or wait
 * out the timeouts: whether port mapping was asked for, the mapped address
 * (NULL for none), whether libplum gave up, and whether both probe
 * deadlines have passed. Clears every recorded probe reply and the manual
 * probe. (false, NULL, 0, false, false) is the state with no server running. */
void serverInstanceTestSetPortmapState(bool useNatPortmap,
                                       const char *mappedIp,
                                       unsigned short mappedPort,
                                       bool portmapTimedOut,
                                       bool probesTimedOut);
#endif

typedef enum {
  MANUAL_PROBE_IDLE,         /* never run, or reset on shutdown */
  MANUAL_PROBE_IN_PROGRESS,  /* probe sent, waiting for reply */
  MANUAL_PROBE_SUCCESS,      /* reply arrived within timeout */
  MANUAL_PROBE_TIMEOUT       /* no reply within ~2 s */
} ManualProbeState;

/* Trigger a fresh punch probe to the tracker on the next tick. The
 * lobby's "Test connectivity" button uses this to force an immediate
 * reachability check rather than waiting for the periodic probe. */
void serverInstanceTriggerManualProbe(void);

/* Snapshot the manual probe's current state. Returns IDLE when no
 * manual test has run since startup or shutdown. */
ManualProbeState serverInstanceGetManualProbeState(void);

/* Last tick / EWMA wall-clock in ms. Both 0 until the first tick has
 * been recorded. Producer-thread only — caller must hold the server
 * mutex; reads file-statics without synchronisation. */
void serverLifecycleGetTickStats(double *outLastMs, double *outEwmaMs);

/* Last serverSimTick × 2 / EWMA wall-clock in ms. Both 0 until the
 * first running-state tick has been recorded. Producer-thread only —
 * same locking rules as serverLifecycleGetTickStats. */
void serverLifecycleGetSimStats(double *outLastMs, double *outEwmaMs);

/* Total wall-clock time, in nanoseconds, serverInstanceTick has spent since
 * the process started: every tick from its start to its end, less the time
 * it waited for the threads mutex. Covers the whole tick — network receive
 * and send, the simulation, the bots' brains (run on the tick's thread or
 * on the bot pool's workers while the tick waits for them), and the
 * WinBolo.net and tracker work. Safe to call from any thread without the
 * server mutex; callers take the difference between two reads. */
uint64_t serverLifecycleGetBusyNs(void);

/* The worst tick recorded since the last reset, in ms, and how many ticks
 * cost at least SERVER_TICK_LENGTH ms. Both 0 until the first tick has been
 * recorded, and both describe the round in progress — the round start clears
 * them. They survive where the EWMA does not: a few expensive frames decay
 * out of the average long before anyone asks the server what happened, while
 * these can be read once the round is over. Producer-thread only — same
 * locking rules as serverLifecycleGetTickStats. */
void serverLifecycleGetTickPeak(double *outPeakMs,
                                unsigned int *outOverBudget);

/* Drop the peak and the over-budget count so they describe the round that is
 * starting rather than an accumulation across map rotations. Called from the
 * two authoritative round starts. */
void serverLifecycleResetTickPeak(void);

/* The overrun lines on the server's console (serverSimPrintOverrunStats)
 * while a round runs: once at one minute of game time into the round, then
 * every five minutes (at 5, 10, 15 minutes and so on). The overrun record in
 * the round log (serverSimLogOverrunStats) is more frequent: every 30
 * seconds (at 0:30, 1:00, 1:30 and so on), so it is also there at each frame
 * that prints. Counted in running server frames of SERVER_TICK_LENGTH ms, 50
 * a second, from the round start that serverLifecycleResetTickPeak marks. */
#define SERVER_OVERRUN_STATS_FIRST_FRAMES    (60u * 1000u / SERVER_TICK_LENGTH)       /* 1 minute */
#define SERVER_OVERRUN_STATS_INTERVAL_FRAMES (5u * 60u * 1000u / SERVER_TICK_LENGTH)  /* 5 minutes */
#define SERVER_OVERRUN_RECORD_INTERVAL_FRAMES (30u * 1000u / SERVER_TICK_LENGTH)      /* 30 seconds */

/* TRUE when the running frame with this number (1 for the round's first)
 * prints the overrun lines. */
static inline bool serverOverrunStatsDue(uint32_t roundFrames) {
  return roundFrames == SERVER_OVERRUN_STATS_FIRST_FRAMES ||
         (roundFrames > 0 && roundFrames % SERVER_OVERRUN_STATS_INTERVAL_FRAMES == 0);
}

/* TRUE when the running frame with this number (1 for the round's first)
 * adds the overrun record to the round log. */
static inline bool serverOverrunRecordDue(uint32_t roundFrames) {
  return roundFrames > 0 && roundFrames % SERVER_OVERRUN_RECORD_INTERVAL_FRAMES == 0;
}

/* Count one running frame of the round, for serverInstanceTick. TRUE when
 * the frame is one that prints the overrun lines (serverOverrunStatsDue) or
 * adds the overrun record (serverOverrunRecordDue). */
bool serverLifecycleCountRoundFrame(void);

/* For the frames serverLifecycleCountRoundFrame names: print the overrun
 * lines to the console when serverOverrunStatsDue says so and
 * serverLifecycleSetOverrunConsolePrint turned the print on, and add the
 * overrun record to the round log when serverOverrunRecordDue says so. The
 * caller holds the threads mutex. */
void serverLifecycleReportOverrunStats(ServerSim *sim);

/* Turn the overrun lines on stdout on or off. Off by default. WinBoloDS
 * (servermain.c) turns them on; the client hosts, which run the same tick,
 * leave them off and write only the round log's record. */
void serverLifecycleSetOverrunConsolePrint(bool on);

/* The round log's stop hook (logSetStopHook): adds the round-end overrun
 * record, so a round shorter than 30 seconds still has one. Writes one for each
 * round start at most, and none before the round's first running frame. */
void serverLifecycleLogRoundEndOverrunStats(ServerSim *sim);

/* The gap and the pause of the log_SlowTick record for a frame that started
 * at tickStart and ended at tickEnd (SDL_GetPerformanceCounter counts, freq
 * counts a second), in ms: the gap from the start of the frame before, the
 * pause from the end of the frame before. Both 0 for the first frame, and
 * for the first frame after serverLifecycleSlowTickForget. Then this frame
 * is the frame before for the next call. serverInstanceTick calls it for
 * each frame. */
void serverLifecycleSlowTickGap(uint64_t tickStart, uint64_t tickEnd, double freq,
                                double *outGapMs, double *outPauseMs);

/* The log_SlowTick record for the frame that has just ended, when it took
 * more than 20 ms or started late (slowTickRecordReason) and a round log is
 * recording. tick is the game tick the frame started on; tickStart, tickEnd
 * and freq as for serverLifecycleSlowTickGap, which this calls, so the frame
 * becomes the frame before for the next one. gamePaused: the frame belongs
 * to a paused game, which runs no tick to write the record out, so it adds
 * none, but it is still the frame before for the next one. Called after
 * the frame's end is measured, so the record's own write is not part of the
 * time it reports; that cost falls in the next frame's "other". A normal
 * frame costs a few subtractions and two compares here. Does nothing while
 * serverLifecycleSetSlowTickRecord has the records off. Returns true when it
 * added a record. serverInstanceTick calls it for each frame. */
bool serverLifecycleSlowTickCheck(uint32_t tick, uint64_t tickStart,
                                  uint64_t tickEnd, double freq, bool gamePaused,
                                  const SlowTickParts *parts);

/* Forget the frame before, so the next frame is not "started late" by the
 * time no frame ran. serverInstanceShutdown calls it (the next game hosted
 * in the same process starts fresh), and so does a single-player resume
 * from a pause (gameFrontSetServerPaused). */
void serverLifecycleSlowTickForget(void);

/* Turn the log_SlowTick records on or off. On by default. WinBoloDS turns
 * them off for -asap, where frames run back-to-back with no 20 ms clock. */
void serverLifecycleSetSlowTickRecord(bool on);

/* Feed the EWMA with the wall-clock cost of the tick that just
 * completed. Producer-thread only — called from inside
 * serverInstanceTick after the final mutex release. */
void serverLifecycleRecordTickMs(double ms);

/* A single catch-up burst that runs more owed ticks than this leaves one
 * warning line in the log. Five ticks is 100 ms of debt, the point at which
 * a slot that has fallen behind stops recovering on its own. */
#define SERVER_HITCH_WARN_TICKS 5

/* Runs one owed tick. Returns false to stop the catch-up immediately —
 * the shutdown handshake uses this. */
typedef bool (*ServerTickStepFn)(void *ctx);

/* Runs the ticks the wall clock owes, advancing *oldTick by
 * SERVER_TICK_LENGTH and *ticks by one per tick run. Returns how many ran.
 *
 * The debt is (nowMs - *oldTick) and a tick is owed while that is strictly
 * greater than SERVER_TICK_LENGTH, so the burst stops with one tick length
 * still on the clock. Uncapped on purpose: the server's tick clock stays
 * aligned with wall time, which every client's input counter assumes.
 * A burst longer than SERVER_HITCH_WARN_TICKS logs one line carrying the
 * debt, the tick count and the slowest single step.
 *
 * ticks may be NULL; oldTick and step may not. */
uint32_t serverTickCatchUp(uint32_t nowMs, uint32_t *oldTick, uint32_t *ticks,
                           ServerTickStepFn step, void *ctx);

/* ── -brain-debug recording blocks ───────────────────────────────────────
 * A -brain-debug game is recorded as a run of blocks, one dir each under
 * debug_sessions/. A block ends after SERVER_BRAINDBG_BLOCK_TICKS_DEFAULT
 * engine ticks of game time (-bd-block-ticks N; 0 = no tick limit) or
 * after 3 minutes of wall clock, whichever comes first.
 *
 * While the game runs a block is "<ts>_<B>[_<label>]", the name BrainTest
 * has always read (and still reads after a crash). When the game's
 * recording closes, every block is renamed into ONE series
 * "<ts>_1[_<label>]_part<K>of<N>", the shape brainrec_split parts have. */
#define SERVER_BRAINDBG_BLOCK_TICKS_DEFAULT 10500u   /* 1:45 of game time */

/* Engine ticks per block; 0 turns the tick limit off (wall clock only). */
void     serverLifecycleSetBraindbgBlockTicks(uint32_t ticks);
uint32_t serverLifecycleGetBraindbgBlockTicks(void);

/* True when a block that has run ticksInBlock engine ticks and msInBlock
 * wall-clock ms is due to end. blockTicks 0 = no tick limit. */
bool serverLifecycleBraindbgBlockDue(uint32_t ticksInBlock, uint32_t blockTicks,
                                     uint64_t msInBlock);

/* A block dir path: root "/" "<ts>_<block>[_<label>]" when partN is 0
 * (the live name), else root "/" "<ts>_1[_<label>]_part<partK>of<partN>"
 * (the closed name). label may be NULL or "". */
void serverLifecycleBraindbgBlockName(char *out, size_t outSz, const char *root,
                                      const char *ts, int block, const char *label,
                                      int partK, int partN);

/* Rename blocks 1..blocks of one game under root from their live names to
 * the part series. A block already renamed is skipped. Returns true when
 * every block has its part name; false leaves the rest for a later call
 * (a dir with an open file in it cannot be renamed on Windows). */
bool serverLifecycleBraindbgRenameSeries(const char *root, const char *ts,
                                         const char *label, int blocks);

/* Rename every finished game's blocks that are still waiting. The dedicated
 * server calls this after the bots are gone (their brains hold log files
 * open in the last block). */
void serverLifecycleBraindbgFinishPending(void);

/* Cut each player<N>.jsonl that a closed game left whole in part 1 into its
 * parts, so every part carries its own jsonl, the same as a brainrec_split
 * part. The cut for part K is the first "===TICK n===" of part K's own
 * print2_bot<N>.log. Lines before the first tick row stay in part 1. Runs on
 * the final names (<ts>_1[_<label>]_part<K>of<parts>). Returns false when a
 * file could not be sliced; that file is left whole in part 1. */
bool serverLifecycleBraindbgSliceJsonl(const char *root, const char *ts, const char *label,
                                       int parts);

#endif /* SERVER_LIFECYCLE_H */
