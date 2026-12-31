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
 *Name:          Client Simulation
 *Filename:      client_sim.h
 *Author:        John Morrison
 *Purpose:
 *  ClientSim struct that embeds GameSim as its first member.
 *  Holds all client-side game state that was previously
 *  scattered across screen.c globals.
 *********************************************************/

#ifndef CLIENT_SIM_H
#define CLIENT_SIM_H

#include <stdio.h>    /* For FILENAME_MAX */
#include <time.h>     /* For time_t */
#include "global.h"   /* For PlayerBitMap (via platform_types.h), BYTE, etc. */
#include "input_packet.h"
#include "client_enums.h" /* For aiType, buildSelect, gameType, labelLen, netType, netStatus */
#include "viewport_types.h" /* For screen, screenMines, screenGunsight */
#include "overview_types.h" /* For OverviewMap — clientSimGetOverviewMap return */
#include "wire_limits.h"  /* For PACKET_MAX_PLAYER_NAME */
#include "alliance_enums.h" /* For pillAlliance, baseAlliance */
#include "screentank.h"     /* For tankAlliance */
#include "bot_host_rec_eta.h" /* For BotHostRecRate */
#include "screenlgm.h"      /* For screenLgm  — clientSimPrepareOverviewEntities */
#include "screenbullet.h"   /* For screenBullets — clientSimPrepareOverviewEntities */
#include "brain.h"  /* For BuildInfo, ObjectInfo */
#include "bolo_addr.h" /* BoloAddr — clientSimGetServerAddr */
#include "brain_list.h"   /* BrainList — value type used by clientSimGetLobbyBrainList */
#include "round_stats.h"  /* RoundStatsSummary — clientSimGetLastRoundStats return */
#include "overrun_record.h" /* OverrunRecord — clientSimGetBotTiming */
#include "upload_policy.h" /* UploadPolicy, ScriptUploadPolicy — upload-policy getters */
#include "view_policy.h"   /* ViewPolicy / ViewCategory — clientSimGetViewPolicy */
#include "ping_display.h" /* PingBand — clientSimGetPlayerPingBand return */
#include "server_voice_mode.h" /* ServerVoiceMode — clientSimGetServerVoiceMode return */
#include "pause_state.h"  /* SIM_PAUSE_FLAG_*, SimPauseReason — the server pause getters */
#include "scenario_panel.h" /* ScnPanelList, SCN_PANEL_IDS, SCN_MARKERS_MAX —
                             * the scenario presentation reads below */

#ifndef GAMESIM_TYPEDEF
#define GAMESIM_TYPEDEF
typedef struct GameSim GameSim;
#endif

/* Declared here, before the function pointer types below name it in their
 * parameter lists; the typedef follows them. */
struct ClientSim;

/* Forward declarations for state types whose full layout lives in
 * src/bolo/internal/. External callers reach them only through the
 * pointer-returning accessors below. */
#ifndef INTERPCONTEXT_TYPEDEF
#define INTERPCONTEXT_TYPEDEF
typedef struct InterpContext InterpContext;
#endif
#ifndef MESSAGESTATE_TYPEDEF
#define MESSAGESTATE_TYPEDEF
typedef struct MessageState  MessageState;
#endif
#ifndef SCROLLSTATE_TYPEDEF
#define SCROLLSTATE_TYPEDEF
typedef struct ScrollState   ScrollState;
#endif

/* Messages status on/off */
#define MSG_NEWSWIRE 0
#define MSG_ASSISTANT 1
#define MSG_AI 2
#define MSG_NETWORK 3
#define MSG_NETSTATUS 4

/* Client-side mirror of server lobby slot state */
typedef struct {
    bool connected;
    char playerName[PACKET_MAX_PLAYER_NAME];
    uint8_t teamNumber;    /* 0 = unassigned, 1-16 */
    bool ready;
    bool isBot;
    uint16_t pingMs;       /* Player ping in ms */
    char countryCode[3];   /* ISO 3166-1 alpha-2 (e.g. "US") */
    uint8_t clientFlags;   /* PLAYER_FLAG_* bits */
    uint8_t clientType;    /* ClientType enum */
    uint8_t startIdx;      /* reserved map start, 1-based; 0xFF = none */
    bool fielded;          /* On the field this round. False for a seat held
                              in the roster with no tank behind it — the
                              roster draws those dimmed. */
} ClientLobbySlot;

/* Client-side mirror of a server spectator roster slot. Spectators
 * have no team/ready/bot/ping/start, so this is a trimmed slot. */
typedef struct {
    bool    connected;
    char    playerName[PACKET_MAX_PLAYER_NAME];
    char    countryCode[3];   /* ISO 3166-1 alpha-2 + NUL; "" if unknown */
    uint8_t clientType;       /* ClientType enum */
    uint8_t clientFlags;      /* PLAYER_FLAG_* bits */
} ClientSpectatorSlot;

/* Client-side mirror of one row of the server's Bot Host list
 * (CTRL_BOT_HOST_STATUS). A Bot Host runs bot brains for the server on
 * another machine; it is not a player and has no roster slot. state is a
 * BOT_HOST_SYNC_* value (control_event.h). */
/* One row per Bot Host (MAX_BOT_HOSTS), then the server's own row: the
 * bots it runs itself, against its own capacity. */
#define CLIENT_BOT_HOST_ROWS     9
#define CLIENT_BOT_HOST_SERVER_ROW (CLIENT_BOT_HOST_ROWS - 1)
/* A Bot Host's brain sync state, as CTRL_BOT_HOST_STATUS carries it.
 *   WAITING - connected, the manifest not yet answered, or the game
 *             needs no files from it (no bot, or the host offers 0
 *             slots); the lobby does not wait for it.
 *   SYNCING - downloading brain files; the lobby holds Ready.
 *   READY   - holds the server's brain files; it can take bots.
 *   LATE    - still downloading after the sync time limit, or no
 *             progress for 10 s; the lobby no longer waits for it, and
 *             it takes no bots this game. */
enum {
    BOT_HOST_SYNC_WAITING = 0,
    BOT_HOST_SYNC_SYNCING = 1,
    BOT_HOST_SYNC_READY   = 2,
    BOT_HOST_SYNC_LATE    = 3
};
/* A Bot Host's brain recording state (-brain-debug servers only).
 *   NONE      - not recording, nothing to send.
 *   RECORDING - recording its bots.
 *   LOWDISK   - not recording: its disk is low.
 *   UPLOADING - sending its recordings to the server.
 *   MERGING   - sent; the server merges them. */
enum {
    BOT_HOST_REC_STATE_NONE      = 0,
    BOT_HOST_REC_STATE_RECORDING = 1,
    BOT_HOST_REC_STATE_LOWDISK   = 2,
    BOT_HOST_REC_STATE_UPLOADING = 3,
    BOT_HOST_REC_STATE_MERGING   = 4
};
#define CLIENT_BOT_HOST_NAME_LEN 32
/* A brain's name on a row (== BOT_HOST_BRAIN_NAME_LEN of control_event.h,
 * checked in client_sim_control.c). */
#define CLIENT_BOT_HOST_BRAIN_LEN 64
typedef struct {
    bool    connected;
    uint8_t state;
    uint8_t percent;   /* brain sync progress, 0..100 */
    uint8_t used;      /* bot seats it runs */
    uint8_t slots;     /* bot seats it offers */
    uint16_t seats;    /* its bots: bit n for player n */
    /* The server's row only (CTRL_BOT_HOST_HELD): the lobby bot seats with
     * no bot running yet, bit n for player n. Listed with the row's bots by
     * name, and not in used or seats. 0 from an older server. */
    uint16_t held;
    uint8_t recState;  /* BOT_HOST_REC_STATE_* */
    uint8_t recPercent; /* recording upload progress, 0..100 */
    uint8_t recBotsDone; /* bots whose recordings are sent */
    uint8_t recBots;     /* bots with recordings to send */
    /* How much of its machine's CPU the row's bots use, as the machine
     * estimates it (CTRL_BOT_HOST_CPU, bot_host_cpu.h): 0..100,
     * BOT_HOST_CPU_UNDER_ONE, or BOT_HOST_CPU_UNKNOWN until the server
     * sends one (an older server never does). */
    uint8_t cpu;
    /* The part of its machine's CPU one of the row's bots uses, in
     * thousandths of a percent (CTRL_BOT_HOST_CPU_BOT): cpuBotHave once the
     * server sends one (an older server or host never does, and the row
     * then shows cpu), cpuBot BOT_HOST_CPU_MILLI_UNKNOWN while there is no
     * estimate yet, cpuBotOwner the player whose own computer the host is
     * or BOT_HOST_CPU_OWNER_NONE. */
    bool     cpuBotHave;
    uint8_t  cpuBotOwner;
    uint32_t cpuBot;
    /* Where cpuBot comes from (BOT_HOST_CPU_SRC_*): the full budget shows
     * as "At most", the others as "Estimated". */
    uint8_t  cpuBotSrc;
    /* The lag the server measures to the host (CTRL_BOT_HOST_LAG), in ms:
     * the row's ping. BOT_HOST_LAG_UNKNOWN until the server sends one (an
     * older server never does). */
    uint16_t lagMs;
    /* CTRL_BOT_HOST_ROW_SLOTS: rowSlotsHave once the server sends one (an
     * older server never does). machineKind is a BOT_HOST_MACHINE_* of
     * bot_host_machine.h and machineOther the row of the host it shares a
     * computer with (0xFF: none); machineZero: that gives it 0 slots.
     * slotOverride: the row's override, 0..16 or 0xFF for none;
     * slotLocked: -bothost-slots set it. */
    bool    rowSlotsHave;
    uint8_t machineKind;
    uint8_t machineOther;
    bool    machineZero;
    uint8_t slotOverride;
    bool    slotLocked;
    /* The slot floor from the same event: the lowest Max bots the row may
     * be set to now (its bots less the room the other places have for
     * them), and the bots it runs. 0 and 0 from an older server. */
    uint8_t slotFloor;
    uint8_t slotFloorBots;
    /* CTRL_BOT_HOST_ROW_LIMITS: rowLimitsHave once the server sends one
     * (an older server never does). limitCeiling: the row's Max bots;
     * limitReserve: the free CPU percent it tries to keep; limitFits: the
     * slots its CPU estimate says fit while it keeps that free, 0xFF
     * before the first reading. limitLess: the top of the host brain's
     * "less capacity" band, 0 for none (an older server or host). */
    bool    rowLimitsHave;
    uint8_t limitCeiling;
    uint8_t limitReserve;
    uint8_t limitFits;
    uint8_t limitLess;
    /* CTRL_BOT_HOST_REC_BYTES while the row uploads its recordings:
     * recBytesHave once the server sends one (an older server or host
     * never does), recRate the samples for the time left. Cleared when
     * the upload ends. */
    bool     recBytesHave;
    uint32_t recSentKiB;
    uint32_t recTotalKiB;
    BotHostRecRate recRate;
    /* CTRL_BOT_HOST_BRAIN_NOTE: in release mode, the brain the row's host
     * runs (brainNoteName) and why (BOT_HOST_BRAIN_NOTE_*). SAME (0, also
     * from an older server or host) shows no line. */
    uint8_t brainNote;
    char    brainNoteName[CLIENT_BOT_HOST_BRAIN_LEN];
    char    name[CLIENT_BOT_HOST_NAME_LEN];
} ClientBotHostRow;

/* Live per-slot scoreboard counters, accumulated on the client from the
 * reliable game-event stream (clientSimApplyGameEvents). Field names
 * mirror RoundPlayerSummary so the end-of-round recap and the live board
 * read the same way; dmgDealt and builds are absent because no client
 * event carries them. */
typedef struct {
    uint16_t kills;
    uint16_t deaths;
    uint16_t baseCaptures;
    uint16_t pillCaptures;
    uint16_t lgmKills;
    uint16_t lgmDeaths;
} ClientPlayerStats;

/* Callback typedefs for new transport message sending.
 *
 * NetChatSendFunc receives the owning ClientSim so the callback body
 * can route the chat through the sim's own transport — making it safe
 * to reuse a single callback function for every ClientSim (host human,
 * bots) instead of one closure per sim. Pre-cs argument, the SDL3
 * frontend's callback hard-coded `humanSim` as the routing target,
 * which broke when wired onto a bot's ClientSim. */
typedef void (*NetChatSendFunc)(struct ClientSim *cs, uint8_t fromPlayer,
                                uint8_t destPlayer, const char *message);
typedef void (*NetNameChangeSendFunc)(const char *newName);
typedef void (*NetAllianceRequestFunc)(uint8_t toPlayer);
typedef void (*NetAllianceAcceptFunc)(uint8_t toPlayer);
typedef void (*NetAllianceLeaveFunc)(void);
typedef void (*NetLockToggleSendFunc)(bool allow);

/* Forward decl — full definition in bolo/control_event.h. Kept opaque
 * here so client_sim.h doesn't pull control_event.h's include closure
 * into every TU. */
struct ControlEvent;

/* Read-only observer for ControlEvents arriving at this ClientSim.
 * Invoked from clientSimApplyControl before any state mutation, so
 * the callback sees every event the dispatcher receives (including
 * self-skip cases). The event is const and the callback returns
 * void — observers cannot influence dispatch. Single slot per
 * ClientSim; intended for the WinBoloHeadless --log-events test
 * harness, not for production code. */
typedef void (*ControlObserverCb)(void *ctx, const struct ControlEvent *evt);

/* Maximum predicted shells the client can track at once */
#define MAX_PREDICTED_SHELLS 8

/* Brain event ring buffer size — used to size cached event arrays
 * inside ClientSim and external mirror arrays (e.g. winbolo_gym
 * cachedEvents). */
#define MAX_BRAIN_EVENTS 512

/* Received smart pings this client is still drawing. Small: a ping lives
 * PING_DISPLAY_MS and the server rate-limits each sender, so a full team
 * cannot keep more than a handful alive at once. Oldest is overwritten when
 * it fills — a flood should push the stale ones off, not drop the new ones. */
#define MAX_CLIENT_PINGS 16

/* One received ping, in the shape the renderer wants: who sent it, which
 * kind, where in WORLD units, and the SDL_GetTicks() millisecond it landed
 * so the drawer can age it without knowing anything about sim ticks.
 *
 * The sender's name is copied in beside the slot rather than looked up when
 * the marker is drawn. Two reasons: the map overview renders off a snapshot
 * and has no sim to ask, and a slot can be left and taken by somebody else
 * inside the five seconds a ping lives — the name that goes on the marker
 * should be the one that sent it. Empty for a slot that was not in use. */
typedef struct {
    uint8_t  sender;
    uint8_t  kind;      /* PING_KIND_* */
    uint16_t worldX;
    uint16_t worldY;
    uint32_t recvMs;
    char     senderName[PACKET_MAX_PLAYER_NAME];
} ClientPing;

/* A client-side predicted shell, created instantly on fire input
 * and removed once the server has processed the fire tick. */
typedef struct {
    WORLD x;
    WORLD y;
    float fx;            /* float position accumulator — authoritative position */
    float fy;
    float vx;            /* float velocity per tick (shell_speed * cos/sin) */
    float vy;
    TURNTYPE angle;
    uint8_t length;
    uint8_t owner;
    bool onBoat;         /* Was the shell launched from a boat */
    uint32_t fireTick;   /* The input tick that created this shell */
    bool active;
} PredictedShell;

/* A render-only forward-projection of another player's shell. Anchored to
 * the latest snapshot and dead-reckoned forward by the snapshot's age so a
 * human sees incoming shells at their true present position rather than
 * ~RTT/2 in the past. Built for human clients only; the bot AI keeps reading
 * the raw serverShellSnaps. Shells fly deterministically until impact, so the
 * straight-line projection is exact between hits. */
typedef struct {
    float fx;            /* float position accumulator (world units) */
    float fy;
    float vx;            /* per-game-tick velocity (shell_speed * cos/sin) */
    float vy;
    uint8_t angle;       /* snapshot angle (bradians 0-255), for render frame */
    uint8_t owner;
    uint8_t length;      /* remaining life, decremented per advance */
    bool active;
} ProjectedShell;

#ifndef CLIENTSIM_TYPEDEF
#define CLIENTSIM_TYPEDEF
typedef struct ClientSim ClientSim;
#endif

/* Forward declaration — full definition in client_sim_internal.h */
struct ViewPort;

/* MY_TANK, MY_LGM, and clientSimFromSim moved to
 * src/bolo/internal/client_sim_internal.h — they need GameSim's
 * full layout, which the public header does not expose. */

/*********************************************************
 *NAME:          clientSimAlloc
 *PURPOSE:
 *  Allocates a ClientSim on the heap, zero-initialised.
 *  Caller must follow with clientSimCreate() to populate
 *  before use. Pairs with clientSimDestroy, which frees
 *  the pointer.
 *
 *  After ClientSim opacity, external callers cannot
 *  declare a ClientSim by value (incomplete type) or
 *  embed it as a struct field. Use this for the
 *  allocation and release with clientSimDestroy.
 *********************************************************/
ClientSim *clientSimAlloc(void);

/* Lifecycle API — initializes/destroys the ClientSim struct.
 * Game settings (game type, hidden mines, start delay, length)
 * are not parameters: the UDP path installs them via JOIN_ACCEPT,
 * the local path inherits them from the bound ServerSim, and
 * direct callers use the clientSimSet{GameType,HiddenMines,
 * GmeStartDelay,GmeLength} setters when needed. */
bool clientSimCreate(ClientSim *cs);
void clientSimDestroy(ClientSim *cs);
/* Resets the transient game world (tanks, LGMs, per-tick sim systems)
 * to a clean slate on entering the lobby, leaving the map, player
 * identity, connection, and lobby mirror intact. Mirrors
 * serverSimResetGameWorld so the last round doesn't linger behind the
 * lobby. Driven by CTRL_GAME_PHASE_LOBBY so it is identical on SP,
 * host, and remote clients. */
void clientSimResetWorld(ClientSim *cs);
void clientSimSetPlayerNum(ClientSim *cs, BYTE playerNum);

/*********************************************************
 *NAME:          clientSimSetupSelf
 *PURPOSE:
 *  Initialise the local self-record on a freshly-created
 *  ClientSim. Replaces the inline tankCreate +
 *  playersSetSelf + playersSetClientType +
 *  playersSetClientFlags sequences in screen.c and
 *  bot_manager.c. Pure data-model init — no UI side effects.
 *  The caller is responsible for any frontend updates
 *  (frontEndSetPlayer, frontEndUpdateTankStatusBars).
 *
 *  cs->myPlayerNum must already be set (via
 *  clientSimSetPlayerNum) before this call.
 *
 *ARGUMENTS:
 *  cs          - The ClientSim to initialise self on
 *  playerNum   - The player slot for the self-record
 *  playerName  - Display name (or brain name for bots)
 *  clientType  - CLIENT_TYPE_* enum value; pass 0 for bots
 *  clientFlags - PLAYER_FLAG_* bitmask; pass 0 for bots
 *********************************************************/
void clientSimSetupSelf(ClientSim *cs, BYTE playerNum,
                        const char *playerName,
                        uint8_t clientType, uint8_t clientFlags);

/*********************************************************
 *NAME:          clientSimOnAssignedSlot
 *PURPOSE:
 *  Single entry point for "we just learned our slot from
 *  the server."  Both the SP local-transport connect path
 *  (clientSimConnectLocalBody) and the UDP JOIN_ACCEPT
 *  handler MUST call this and only this — internally it
 *  runs the setPlayerNum + setupSelf + applyLocalTankPrefs
 *  sequence that both transports need.
 *
 *  Centralising removes the asymmetric-runtime bug class
 *  where the UDP path forgot to call clientSimSetupSelf
 *  and ran with MY_TANK(cs) == NULL for the lifetime of
 *  the session, crashing every per-frame code path the
 *  moment inLobby flipped to false.
 *
 *ARGUMENTS:
 *  cs          - Freshly-allocated ClientSim
 *  playerNum   - Slot the server assigned us
 *  playerName  - Display name (must outlive the call)
 *  clientType  - CLIENT_TYPE_* from JOIN context
 *  clientFlags - PLAYER_FLAG_* bitmask
 *********************************************************/
void clientSimOnAssignedSlot(ClientSim *cs, BYTE playerNum,
                             const char *playerName,
                             uint8_t clientType, uint8_t clientFlags);

void clientSimKeysTick(ClientSim *cs, const InputPacket *pkt);
void clientSimGameTick(ClientSim *cs, const InputPacket *pkt, bool isBrain);
void clientSimSyncFromSnapshot(ClientSim *cs, const SnapshotHeader *hdr,
                               const TankSnapshot *tanks, int tankCount,
                               const ShellSnapshot *shellSnaps, int shellCount,
                               const TkExplosionSnapshot *tkExplSnaps, int tkExplosionCount,
                               const BaseSnapshot *baseSnaps, int baseCount,
                               const PillSnapshot *pillSnaps, int pillCount,
                               const GameEvent *events, int eventCount,
                               BYTE playerNum);
/* Buffer reliable game events for brain consumption and apply their
 * effect/sim side effects. Carries no snapshot-frame state, so both the
 * snapshot apply path and the reliable-channel drain route game events
 * through it. `events` may be NULL. */
void clientSimApplyGameEvents(ClientSim *cs, const GameEvent *events,
                              int eventCount, BYTE playerNum);
void clientSimDisplayTick(ClientSim *cs, bool isBrain);

/* Advance predicted shells by one tick (move forward, decrement length) */
void clientSimAdvancePredictedShells(ClientSim *cs);

/* No-op — predicted shells expire naturally via length counter */
void clientSimReconcilePredictedShells(ClientSim *cs, uint32_t lastProcessedInput);

/* Forward-projection of other players' shells (render-only, human clients).
 * Projects each snapshot shell by its age so incoming shells are drawn at
 * their true present position instead of ~RTT/2 in the past, returning dodge
 * time at high ping. The projection is capped so a wild ping estimate cannot
 * fling a shell arbitrarily far ahead. */
#define PROJECTION_MAX_TICKS 10   /* ~200ms / 20ms game tick */

/* Convert a one-way-latency ping (ms) to a capped snapshot age in game ticks
 * (20ms each), the unit the projection velocity steps in. Pure helper. */
int  clientShellProjectAgeTicks(uint16_t pingMs);

/* Pure projection: derive the per-tick velocity from angle+shellSpeed and the
 * anchored float position snap + velocity*ageTicks. Takes the speed rather
 * than reading a constant, so it stays unit-testable without a ClientSim
 * while still following the sim's shell_speed. */
void clientShellProject(uint16_t snapX, uint16_t snapY, uint8_t angle,
                        int ageTicks, int shellSpeed,
                        float *outFx, float *outFy,
                        float *outVx, float *outVy);

/* (Re)build the projected-shell array from the current serverShellSnaps,
 * anchoring each to snap + velocity*age and matching against the previous
 * frame's shells by owner+nearest-position so the float accumulator carries
 * smoothly across snapshots. Call for human clients only. */
void clientSimRebuildProjectedShells(ClientSim *cs, uint16_t pingMs);

/* Store the min-over-window RTT (ms) the snapshot path uses to anchor
 * remote-shell forward-projection. The transport sets this each PONG; it is
 * the functional (not display) ping. */
void clientSimSetProjectionPing(ClientSim *cs, uint16_t pingMs);

/* Advance projected shells one game tick (move forward, cull on visual
 * collision, decrement length) between snapshots. */
void clientSimAdvanceProjectedShells(ClientSim *cs);

/* Brain state accessors — used by screen.c for brain input handling.
 * Each takes a ClientSim* so multiple instances can have independent brain state. */
uint32_t *clientSimGetBrainHoldKeys(ClientSim *cs);
uint32_t *clientSimGetBrainTapKeys(ClientSim *cs);
BuildInfo **clientSimGetBrainBuildInfo(ClientSim *cs);
PlayerBitMap *clientSimGetBrainsWantAllies(ClientSim *cs);
PlayerBitMap *clientSimGetBrainsMessageDest(ClientSim *cs);
char *clientSimGetBrainsMessage(ClientSim *cs);
unsigned short *clientSimGetBrainsNumObjects(ClientSim *cs);
ObjectInfo *clientSimGetBrainObjects(ClientSim *cs);
aiType *clientSimGetAllowComputerTanks(ClientSim *cs);
aiType clientSimGetAiType(ClientSim *cs);
void clientSimSetAiType(ClientSim *cs, aiType value);

/* Network state accessors (per-instance) */
netType clientSimGetNetType(ClientSim *cs);
netStatus clientSimGetNetStatus(ClientSim *cs);
void clientSimSetNetType(ClientSim *cs, netType value);
void clientSimSetNetStatus(ClientSim *cs, netStatus value);

/* Submit a ClientCommand to the bound server. UDP transports enqueue
 * into the reliable carrier (retransmit until ACKed); local transports
 * apply directly under the threads mutex. cmdSeq is assigned internally
 * for UDP; ignored for local. */
struct ClientCommand;
void clientSimSubmitCommand(ClientSim *cs, const struct ClientCommand *cmd);

/* Callback setters (per-instance) */
void clientSimSetChatSendFunc(ClientSim *cs, NetChatSendFunc func);
void clientSimSetNameChangeSendFunc(ClientSim *cs, NetNameChangeSendFunc func);
void clientSimSetAllianceRequestFunc(ClientSim *cs, NetAllianceRequestFunc func);
void clientSimSetAllianceAcceptFunc(ClientSim *cs, NetAllianceAcceptFunc func);
void clientSimSetAllianceLeaveFunc(ClientSim *cs, NetAllianceLeaveFunc func);
void clientSimSetLockToggleSendFunc(ClientSim *cs, NetLockToggleSendFunc func);

/* Install (or clear, with cb=NULL) a read-only control-event observer.
 * Preserved across clientSimCreate's memset for the same reason the
 * transport binding is: the observer is owned by an external party
 * (the test harness) whose lifetime is independent of the ClientSim. */
void clientSimSetControlObserver(ClientSim *cs, ControlObserverCb cb, void *ctx);

/* Transport-specific observer slot. Installed by the UDP transport for
 * side-effects that live outside the bolo library (joinState transitions,
 * re-join trigger, WBN re-auth, ACH_LONELY_LOBBY). Kept distinct from
 * the test observer so a test harness doesn't displace it. */
void clientSimSetTransportControlObserver(ClientSim *cs, ControlObserverCb cb, void *ctx);

/* Pending alliance request from another player. Returns 0xFF when none.
 * Set by the CTRL_ALLIANCE_REQUEST subscriber arm; frontends poll once
 * per frame and pop the dialog when non-0xFF, then call clear. */
BYTE clientSimGetPendingAllianceRequest(const ClientSim *cs);
void clientSimClearPendingAllianceRequest(ClientSim *cs);

/* A buffer this big holds any one lobby chat line: a player name, ": ", and
 * a whole chat body. */
#define LOBBY_CHAT_LINE_MAX 640

/* Write "<name>: <message>" into `out`, which is how EVERY line in a lobby
 * chat log reads. Returns the length, or -1 when it would not fit.
 *
 * Exported because two sides must agree on the spelling: the appends below
 * write the lines, and the lobby's bot-announce poll builds the same string
 * to search the history for it — that search is how it learns whether its
 * append landed (a full buffer drops one silently) before it hangs the
 * brain's docs off that line. Two hand-written copies of "%s: %s" would let
 * a change to one of them turn the search into a permanent miss. */
int clientSimFormatLobbyChatLine(char *out, size_t cap, const char *name,
                                 const char *message);

/* Lobby chat helper — appends "name: message\n" to lobbyChatHistory */
void clientSimAppendLobbyChat(ClientSim *cs, const char *name, const char *message);
/* Team lobby chat helper — appends "name: message\n" to lobbyTeamChatHistory */
void clientSimAppendLobbyTeamChat(ClientSim *cs, const char *name, const char *message);

/* Clear the lobby chat log (broadcast + team). Mirrors the game-start clear the
 * CTRL_GAME_PHASE_RUNNING handler does; used by the spectator transport at the
 * live->delayed cutover, which a spectator reaches instead of the running flip. */
void clientSimClearLobbyChatHistory(ClientSim *cs);

/* Player-to-player chat delivery: routes to lobby chat or in-game inbox
   depending on whether the client is still in the lobby.
   `destPlayer` is what the sender addressed the line to (CHAT_DEST_BROADCAST,
   a slot, or CHAT_DEST_TEAM_BASE + team). The caller has already decided this
   seat may SEE the line; the dest is here because a hosted BOT additionally
   drops an enemy's broadcast, which is chatter and not an order. */
void clientSimIncomingMessage(ClientSim *cs, BYTE playerNum, BYTE destPlayer,
                              char *messageStr);

/* Message functions (per-instance) */
void clientSimMessageSendAllPlayers(ClientSim *cs, BYTE playerNum, char *message);
void clientSimMessageSendPlayer(ClientSim *cs, BYTE playerNum, BYTE destPlayer, char *message);
void clientSimSendChangePlayerName(ClientSim *cs, BYTE playerNum, char *newName);
/* Reads the local player's name into value, which holds at most
   valueSize bytes including the NUL; longer names are truncated. */
void clientSimGetPlayerName(ClientSim *cs, char *value, size_t valueSize);
bool clientSimSetPlayerName(ClientSim *cs, char *value);

/* High-level send-message wrappers used by the players-panel UI. */
void clientSimSendMessageAllPlayers(ClientSim *cs, char *messageStr);
void clientSimSendMessageAllAllies(ClientSim *cs, char *messageStr);
void clientSimSendMessageAllNearby(ClientSim *cs, char *messageStr);
void clientSimSendMessageAllSelected(ClientSim *cs, char *messageStr);

void clientSimRequestAlliance(ClientSim *cs, BYTE playerNum, BYTE requestTo);
void clientSimAllianceAccept(ClientSim *cs, BYTE playerNum);
void clientSimLeaveAlliance(ClientSim *cs, BYTE playerNum);

/* Local-player alliance actions (disambiguate from the targeted variants above). */
void clientSimLeaveAllianceSelf(ClientSim *cs);
void clientSimRequestAllianceSelected(ClientSim *cs);

void clientSimSetAllowNewPlayers(ClientSim *cs, bool allow);

/* Players-panel selection helpers — operate on local player check-state. */
void clientSimTogglePlayerCheckState(ClientSim *cs, BYTE playerNum);
void clientSimCheckAllNonePlayers(ClientSim *cs, bool isChecked);
void clientSimCheckAlliedPlayers(ClientSim *cs);
void clientSimCheckNearbyPlayers(ClientSim *cs);
int  clientSimGetNumCheckedPlayers(ClientSim *cs);
int  clientSimGetNumAllies(ClientSim *cs);
int  clientSimGetNumNearbyTanks(ClientSim *cs);

/* Tank preferences (per-instance) — operate on the local player's tank */
bool clientSimGetTankAutoSlowdown(ClientSim *cs);
void clientSimSetTankAutoSlowdown(ClientSim *cs, bool useSlowdown);
bool clientSimGetTankAutoHideGunsight(ClientSim *cs);
void clientSimSetTankAutoHideGunsight(ClientSim *cs, bool useAutohide);
void clientSimSetGunsight(ClientSim *cs, bool shown);
BYTE clientSimGetTank256Dir(ClientSim *cs);

/* Death-state queries for the local-player tank. Used by frontends to
 * decide whether to render death-screen effects without holding a tank
 * pointer themselves. */
int  clientSimGetMyTankDeathWait(ClientSim *cs);
int  clientSimGetMyTankLastDeath(ClientSim *cs);

/* True from the tick the classic main view cuts to static through to the
 * respawn, which is where the map overview fades to black: the player watches
 * their own explosion first, and black is the last thing they see before the
 * tank is back. What killed them decides where that starts. False the moment
 * the tank is back. */
bool clientSimIsMyTankDeathBlackout(ClientSim *cs);

/* Game info (per-instance) */
bool clientSimGetAllowHiddenMines(ClientSim *cs);
BYTE clientSimGetNumPlayers(ClientSim *cs);

/* Game type (open/tournament/strict) for the running sim — distinct from
 * clientSimGetLobbyGameType, which reflects the pre-load lobby selection. */
gameType clientSimGetGameType(const ClientSim *cs);

/* Per-player accessors that forward to the embedded players struct. */
uint16_t clientSimGetPlayerPing(ClientSim *cs, BYTE playerNum);
/* Colour band for that ping, tracked with hysteresis so a player parked on a
 * threshold doesn't strobe between colours. Player rows should use this
 * rather than re-deriving a band from the number. */
PingBand clientSimGetPlayerPingBand(ClientSim *cs, BYTE playerNum);
uint8_t  clientSimGetPlayerClientFlags(ClientSim *cs, BYTE playerNum);
uint8_t  clientSimGetPlayerClientType(ClientSim *cs, BYTE playerNum);
/* destSize is the size of dest in bytes, including the NUL; a longer
 * location is truncated rather than overrunning the caller. */
void     clientSimGetPlayerLocation(ClientSim *cs, BYTE playerNum, char *dest,
                                    size_t destSize);
uint8_t  clientSimGetPlayerAccountFlags(ClientSim *cs, BYTE playerNum);
/* The player's name alone, without the location the players list adds to
 * it, into dest (destSize bytes, NUL included). False, with dest "", when
 * nobody is in that slot. */
bool     clientSimGetPlayerNameOf(ClientSim *cs, BYTE playerNum, char *dest,
                                  size_t destSize);
void     clientSimGetPlayerCountryCode(ClientSim *cs, BYTE playerNum, char *dest);
bool     clientSimIsPlayerAlly(ClientSim *cs, BYTE playerA, BYTE playerB);

void netGetStats(ClientSim *cs, char *status, int *ping, int *ppsec, int *retrans);
void netGetServerAddressStr(ClientSim *cs, char *dest);
void netGetOurAddressStr(ClientSim *cs, char *dest);
void netSecond(void);
bool netSetup(ClientSim *cs, netType value, unsigned short myPort, char *targetIp, unsigned short targetPort, char *password, bool usCreate, char *trackerAddr, unsigned short trackerPort, bool useTracker, bool wantRejoin, bool useWinboloNet, const char *wbnApiToken, const char *wbnServerKey);
void netDestroy(ClientSim *cs);
void netSendTrackerUpdate(void);
void netProcessedDnsLookup(ClientSim *cs, char *ip, char *host);

/* Queues an asynchronous reverse-DNS lookup of the server address 'ip' on the
 * background DNS thread (for the lobby / net-info UI only — visual, never used
 * to connect). Debounced: safe to call every frame; a lookup is queued at most
 * once per distinct IP. A no-op when the DNS thread isn't running. */
void clientSimRequestServerHostname(ClientSim *cs, const char *ip);

/* Reverse-DNS of the server address, for the lobby / net-info UI only (visual,
 * never used to connect). Returns true and fills 'out' with the resolved
 * hostname when a PTR record is known for 'ip'; returns false (out untouched)
 * if 'ip' has no resolved name yet or resolved to no PTR record. Thread-safe:
 * guards the shared fields with the client mutex. */
bool clientSimGetServerHostname(ClientSim *cs, const char *ip, char *out, size_t outLen);

/*********************************************************
 * Read accessors.
 *
 * One per externally-read ClientSim field. Callers outside
 * src/bolo/client_sim.c, client_sim_control.c,
 * client_snapshot.c, and transport_udp_client.c use these
 * instead of touching fields directly. No mutator versions
 * here — writes go through the public mutator/control-event
 * API. Indexed accessors are bounds-checked: out-of-range
 * returns NULL for pointer types, false/0 for scalars.
 *********************************************************/

/* Scalar (bool/enum) accessors */
bool         clientSimIsRunning(const ClientSim *cs);
bool         clientSimIsBot(const ClientSim *cs);
bool         clientSimIsInPillView(const ClientSim *cs);
/* True in any of the item views (pill, base or ally) — i.e. whenever the
 * camera is parked on something instead of following the local tank. */
bool         clientSimIsInItemView(const ClientSim *cs);
/* What the camera is parked on. The kind is a ViewStateKind value
 * (VIEW_KIND_TANK / _PILL / _BASE / _ALLY in client_command.h); the target is
 * the pill or base index, or the ally's player number, and is 0 in tank
 * view. */
uint8_t      clientSimGetViewKind(const ClientSim *cs);
BYTE         clientSimGetViewTarget(const ClientSim *cs);
bool         clientSimIsNeedScreenReCalc(const ClientSim *cs);
bool         clientSimIsInLobby(const ClientSim *cs);
/* True once the round this client was playing has ended: the game-over
 * hold after the server ends the round (netLobby with inLobby still false),
 * the lobby itself, and a countdown to the next round. False for a new
 * client and all through a running round. The in-game overlays that belong
 * to a round (a scenario's popup) are closed on this, not left on screen. */
bool         clientSimIsRoundOver(const ClientSim *cs);
bool         clientSimIsMapDownloadComplete(const ClientSim *cs);

/* Monotonic count of installed maps this client has discarded because a
 * re-accept armed a fresh download (a mid-lobby map change, or a
 * return-to-lobby). The initial join does not count — nothing was installed
 * to discard. Never decreases.
 *
 * Sample it before triggering a map change and compare afterwards to
 * establish that the change really did invalidate the installed map. The
 * invalidation itself is a transient — the old map is gone only until the
 * new one lands — so an observer polling clientSimGetServerMapData for NULL
 * can step over the whole window and see nothing. */
uint32_t     clientSimGetMapInvalidateCount(const ClientSim *cs);
/* The serverTick of the newest snapshot the UDP transport took (0: none,
 * or not UDP). It moves as soon as a snapshot comes, before the sim syncs
 * from it; the Bot Host's lockstep (--lockstep) waits on it. */
uint32_t     clientSimGetNewestSnapshotTick(const ClientSim *cs);
/* Map-download progress as 0..100. Returns 100 for the local transport
 * (no download needed) and 0 when no transport is bound. UDP path reads
 * mapDownloadReceived/Total from the transport. */
uint8_t      clientSimGetMapDownloadPercent(const ClientSim *cs);
bool         clientSimIsMapSkipAvailable(const ClientSim *cs);
bool         clientSimIsLobbyAvailable(const ClientSim *cs);
bool         clientSimIsMapSkipMyVote(const ClientSim *cs);
bool         clientSimIsLobbyHiddenMines(const ClientSim *cs);
/* Pillboxes start heated: whether the game will start each pillbox at the
 * speed the map file gives it, and how many of the lobby map's pillboxes
 * start faster than normal. The lobby offers the option only when the
 * count is not zero. Both are raw mirrors of the lobby-settings event. */
bool         clientSimIsLobbyPillsStartHeated(const ClientSim *cs);
uint8_t      clientSimGetLobbyHeatedPillCount(const ClientSim *cs);
/* The server's Pauses per player setting: how many times each human player
 * may pause the game in one game, 0 (players cannot pause) to
 * SIM_PAUSES_PER_PLAYER_MAX. From the lobby-settings event; a value above
 * the top reads as the top. 0 for a NULL sim and until the first event
 * lands. */
uint8_t      clientSimGetPausesPerPlayer(const ClientSim *cs);
/* Whether the server accepts smart pings. Positive on purpose: the value
 * is stored and sent in the negative sense (see lobbySmartPingsOff) so a
 * server that predates the setting reads as allowed, and this accessor is
 * where that flips back so no UI code has to think in negatives. Answers
 * true for a NULL sim and until the first lobby-settings event lands. */
bool         clientSimIsLobbyAllowSmartPings(const ClientSim *cs);
/* Whether the round composes the mods on the lobby's pick list. Positive
 * for the same reason as the accessor above: the value is stored and sent
 * in the negative sense (see lobbyModsOff), and this is where that flips
 * back so no UI code has to think in negatives. Answers true for a NULL sim
 * and until the first lobby-settings event lands.
 *
 * The byte itself sits in the fixed part of the settings body, ahead of the
 * scenario tail, so adding it moved that tail down rather than extending the
 * body's end. A body written by a build without the byte does not decode
 * against one that has it, and the project does not mix the two.
 *
 * Mods only. A scenario on the pick list plays whatever this answers, so a
 * lobby reading false is not a lobby running nothing. */
bool         clientSimGetLobbyModsEnabled(const ClientSim *cs);
bool         clientSimIsBalanceProposalActive(const ClientSim *cs);
/* SDL_GetTicks() at the most recent non-empty CTRL_BALANCE_PROPOSAL
 * arrival — used by the lobby's "Teams balanced" status label so the
 * success state outlives the auto-apply clear publish that follows
 * the proposal arrival on the same mutex hold. Returns 0 if no
 * proposal has arrived this session. */
uint64_t     clientSimGetLastBalanceProposalArrivedMs(const ClientSim *cs);
/* SDL_GetTicks at the most recent CTRL_BALANCE_FAILED arrival (0 if
 * never), and the carried reason byte. Reason 0 means "no failure on
 * record"; non-zero values follow the wire enum in control_event.h
 * (1=http, 2=wbn error body, 3=internal). */
uint64_t     clientSimGetLastBalanceFailedMs(const ClientSim *cs);
uint8_t      clientSimGetLastBalanceFailedReason(const ClientSim *cs);
bool         clientSimIsLabelOwnTank(const ClientSim *cs);
buildSelect  clientSimGetCurrentBuildSelect(const ClientSim *cs);
gameType     clientSimGetLobbyGameType(const ClientSim *cs);
labelLen     clientSimGetLabelMessage(const ClientSim *cs);
labelLen     clientSimGetLabelTankLabel(const ClientSim *cs);

/* Scalar (integer) accessors */
BYTE           clientSimGetMyPlayerNum(const ClientSim *cs);
/* True when this ClientSim connected as a tankless spectator. Such a sim
 * holds no tank and never claims a player slot, so its myPlayerNum stays 0
 * (an alias of real slot 0); callers use this to tell a viewer apart from
 * the player who actually occupies slot 0. */
bool           clientSimIsSpectator(const ClientSim *cs);
BYTE           clientSimGetXOffset(const ClientSim *cs);
BYTE           clientSimGetYOffset(const ClientSim *cs);
/* Sub-tile view offset in 1/256-tile units (0..255). Renderer adds this
 * as a sub-pixel drag offset so the view glides across tile boundaries
 * instead of snapping each tile shift. */
int            clientSimGetSubPosX(const ClientSim *cs);
int            clientSimGetSubPosY(const ClientSim *cs);
BYTE           clientSimGetPillViewX(const ClientSim *cs);
BYTE           clientSimGetPillViewY(const ClientSim *cs);
BYTE           clientSimGetPendingBuildAction(const ClientSim *cs);
BYTE           clientSimGetPendingBuildX(const ClientSim *cs);
BYTE           clientSimGetPendingBuildY(const ClientSim *cs);
int            clientSimGetCursorPosX(const ClientSim *cs);
int            clientSimGetCursorPosY(const ClientSim *cs);
int            clientSimGetGmeStartDelay(const ClientSim *cs);
int            clientSimGetCountdownSeconds(const ClientSim *cs);
int            clientSimGetServerShellCount(const ClientSim *cs);
int            clientSimGetPredictedShellCount(const ClientSim *cs);
int            clientSimGetProjectedShellCount(const ClientSim *cs);
int            clientSimGetBrainEventCount(const ClientSim *cs);
int32_t        clientSimGetGmeLength(const ClientSim *cs);
int32_t        clientSimGetLobbyTimeLimit(const ClientSim *cs);
uint8_t        clientSimGetLobbyAiType(const ClientSim *cs);
uint8_t        clientSimGetLobbyPillCount(const ClientSim *cs);
uint8_t        clientSimGetLobbyBaseCount(const ClientSim *cs);
uint8_t        clientSimGetLobbyStartCount(const ClientSim *cs);
uint8_t        clientSimGetBrainLastAssistMsg(const ClientSim *cs);
uint32_t       clientSimGetLastServerTick(const ClientSim *cs);
unsigned short clientSimGetServerPort(const ClientSim *cs);
time_t         clientSimGetTimeStart(const ClientSim *cs);

/* String (char[]) accessors */
const char *clientSimGetMapName(const ClientSim *cs);
const char *clientSimGetLobbyChatHistory(const ClientSim *cs);
const char *clientSimGetLobbyTeamChatHistory(const ClientSim *cs);
const char *clientSimGetMyLastPlayerName(const ClientSim *cs);

/* Indexed-array accessors (bounds-checked; out-of-range
 * returns NULL for pointer types, false/0 for scalars). */
const ClientLobbySlot *clientSimGetLobbySlot(const ClientSim *cs, BYTE n);

/* Live scoreboard counters for one player slot; out-of-range slot
 * returns NULL. Zeroed at the start of each game. */
const ClientPlayerStats *clientSimGetPlayerStats(const ClientSim *cs,
                                                 BYTE playerNum);

/* Spectator roster slot mirror; out-of-range idx returns NULL. */
const ClientSpectatorSlot *clientSimGetSpectatorSlot(const ClientSim *cs, uint8_t idx);

/* Bot Host list row mirror; out-of-range idx returns NULL. */
const ClientBotHostRow *clientSimGetBotHostRow(const ClientSim *cs, uint8_t idx);

/* The connected Bot Host rows (not the server's own row) that run no bot
 * now, in row order: up to cap row numbers into idx. Returns how many.
 * System Info lists the hosts by their bots (CTRL_BOT_TIMING), so it shows
 * these below that list; without them a host that joins a game in progress
 * is not seen there until it gets a bot. */
int clientSimBotHostRowsNoBots(const ClientSim *cs, uint8_t *idx, int cap);

/* True while the game has a bot: a bot among the lobby's players, or a
 * Bot Host row (the server's own included) that runs one. The lobby shows
 * its Bot Hosts list only then: with no bot the list has nothing to say. */
bool clientSimGameHasBot(const ClientSim *cs);

/* The bots' think timing from the server's last CTRL_BOT_TIMING (sent once
 * a second while the game has bots), read into out. False when none came
 * (an older server, or a game with no bots yet). */
bool clientSimGetBotTiming(const ClientSim *cs, OverrunRecord *out);

/* The ticket of the last CTRL_BOT_HOST_TICKET: the server lets this
 * player's computer run bots for it. False when none came on this
 * connection. ticket takes BOT_HOST_TICKET_LEN bytes and brain
 * BOT_HOST_BRAIN_NAME_LEN; either may be NULL. *gen rises with each ticket. */
bool clientSimGetBotHostTicket(const ClientSim *cs, uint8_t *player,
                               uint8_t *ticket, char *brain, uint32_t *gen);

/* A bot connection of the Bot Host inside the program: it never reaches the
 * front end (screen, sound, dialogs), as it runs on the host's thread. */
void clientSimSetNoFrontEnd(ClientSim *cs, bool v);
bool clientSimGetNoFrontEnd(const ClientSim *cs);

/* True while a connected Bot Host is still downloading the server's brain
 * files and the lobby waits for it. *percent, when not NULL, is the lowest
 * progress among those hosts. */
bool clientSimBotHostSyncing(const ClientSim *cs, int *percent);

/* ── What a scenario is presenting ─────────────────────────────────
 * The four CTRL_SCN_* events store here and the render pass reads.
 * Everything below is dropped on the return to lobby. */

/* One scenario score row: the number and the label the scenario gave
 * it. valid separates a row nothing has sent from one sent a zero. */
typedef struct {
    bool    valid;
    int32_t score;
    char    label[16];
} ClientScnScore;

/* One scenario map marker. A marker SCN_MARKER_KIND_CLEAR removed, or
 * one nothing has set, reads back with active false; kind is therefore
 * only ever SQUARE or FOLLOW. */
typedef struct {
    bool    active;
    uint8_t kind;      /* ScnMarkerKind */
    uint8_t x, y;      /* SCN_MARKER_KIND_SQUARE */
    uint8_t slot;      /* SCN_MARKER_KIND_FOLLOW */
    uint8_t colour;
} ClientScnMarker;

/* The most announcements a client keeps on screen at once. A line that
 * arrives with this many up pushes the oldest out. */
#define SCN_ANNOUNCE_STACK_MAX 4

/* One scenario announcement as the client keeps it. arrivedTick is
 * lastServerTick as it stood when the line landed, so a drawer works out
 * what is left of ticks against the same clock the scenario counted in
 * rather than against wall time. hasPos 0 is the usual place, else posX and
 * posY are the centre of the line as position bytes across and down the
 * view (SCN_ANNOUNCE_POS_MAX is the far edge). */
typedef struct {
    char     text[PACKET_MAX_CHAT_MESSAGE + 1];
    uint16_t ticks;
    uint32_t arrivedTick;
    uint8_t  hasPos;
    uint8_t  posX, posY;
} ClientScnAnnounce;

/* The decoded display list panel `id` holds, or NULL for an out-of-range
 * id or a panel nothing has sent a list to. A list that arrived empty
 * reads back as a non-NULL list of count 0 — that is a panel cleared on
 * purpose, not one that was never used. The pointer is into the
 * ClientSim and stays good until the next control event is applied, so
 * a caller draws from it rather than holding it across frames. */
const ScnPanelList *clientSimGetScnPanel(const ClientSim *cs, uint8_t id);

/* The same, for the one script of the round's list that sent it. owner is
 * that script's position on the list, the index clientSimGetLobbyScript*
 * takes. clientSimGetScnPanel above answers with the lowest owner whose
 * list has something in it (or, when every list is empty, the lowest owner
 * with a list at all), which is the one panel a frontend with room for
 * only one shows. */
const ScnPanelList *clientSimGetScnPanelOf(const ClientSim *cs, uint8_t id,
                                           uint8_t owner);

/* How many arriving panel lists scnPanelParse refused, and this client
 * therefore dropped instead of drawing. */
uint32_t clientSimGetScnPanelRejectCount(const ClientSim *cs);

/* How many announcements this client holds, oldest first, and the one at
 * index i of them (0 is the oldest), or NULL past the end. A held line may
 * have run out on the clock already: the drawer tells with
 * scnAnnounceRemaining. */
int clientSimGetScnAnnounceCount(const ClientSim *cs);
const ClientScnAnnounce *clientSimGetScnAnnounceAt(const ClientSim *cs,
                                                   int i);

/* Puts a scenario announcement up: the arm CTRL_SCN_ANNOUNCE calls for a
 * line addressed to this client. Empty text takes every line down. A line
 * with the same text as one already held replaces that one and becomes the
 * newest, so a repeated line does not stack on itself. Lines whose time ran
 * out by nowTick are dropped first, then the oldest if the stack is still
 * full. */
void clientSimScnAnnouncePush(ClientSim *cs, const char *text, uint16_t ticks,
                              uint32_t nowTick, bool hasPos, uint8_t posX,
                              uint8_t posY);

/* Holds the announcements while a popup is open, so the player never has
 * white text and a popup on screen at once. The frontend calls it every
 * frame, before it draws the lines, with hold true while its popup overlay
 * is open. While held the frontend draws no line and no status line, and
 * every line's clock stands still: a line that was up when the hold began
 * keeps the time it had left, and a line that arrived during the hold gets
 * its whole time from the moment the hold ends. A line whose time had run
 * out before the hold stays out. nowTick is clientSimGetLastServerTick. */
void clientSimScnAnnounceHold(ClientSim *cs, bool hold, uint32_t nowTick);

/* True while clientSimScnAnnounceHold holds the lines. */
bool clientSimScnAnnounceIsHeld(const ClientSim *cs);

/* The newest announcement held, or NULL when there is none. outTicks gets
 * how long it was asked to stay up and outArrivedTick the server tick
 * it landed at — both on clientSimGetLastServerTick's clock, which is
 * the clock the scenario counted in. Either out pointer may be NULL. */
const char *clientSimGetScnAnnounce(const ClientSim *cs, uint16_t *outTicks,
                                    uint32_t *outArrivedTick);

/* Where the newest announcement held goes. True, with *outX and *outY the
 * centre of the line as position bytes across and down the view (0 to
 * SCN_ANNOUNCE_POS_MAX), when the script gave it a position; false, with
 * both left alone, when it goes in the usual place or there is no line.
 * Either out pointer may be NULL. */
bool clientSimGetScnAnnouncePos(const ClientSim *cs, uint8_t *outX,
                                uint8_t *outY);

/* The status line on screen, or NULL when there is none. outEndsAt gets
 * the server tick its countdown runs to, on clientSimGetLastServerTick's
 * clock, or SCN_STATUS_NO_COUNTDOWN when it has none. outEndsAt may be
 * NULL. */
const char *clientSimGetScnStatus(const ClientSim *cs, uint32_t *outEndsAt);

/* Take the oldest popup a scenario sent (game.popup) off the client's
 * queue and copy it into out, NUL-terminated and cut to outCap. Returns
 * false, leaving out alone, when nothing is waiting. The frontend calls it
 * when its popup overlay is free, so popups show one after another. */
bool clientSimTakeScnPopup(ClientSim *cs, char *out, size_t outCap);

/* Marker `id`; out-of-range id returns NULL. */
const ClientScnMarker *clientSimGetScnMarker(const ClientSim *cs, uint8_t id);

/* A scenario's score for one player slot, and for one team (teams run
 * 1..MAX_TANKS-1). Out-of-range index returns NULL. */
const ClientScnScore *clientSimGetScnPlayerScore(const ClientSim *cs, BYTE slot);
const ClientScnScore *clientSimGetScnTeamScore(const ClientSim *cs, BYTE team);

/* Count of currently-connected lobby slots (humans + bots).
 * Matches what the lobby UI's player table renders. */
BYTE clientSimGetLobbyNumConnected(const ClientSim *cs);
/*********************************************************
 *NAME:          clientSimGetVoiceTalkingMap
 *PURPOSE:
 *  Who the server says is producing voice right now, one
 *  bit per player slot.
 *
 *  Meaningful in the lobby and the countdown only. There
 *  voice is all-talk, so the set says nothing a listener
 *  could not already hear. In a running game voice follows
 *  the alliance and the server does not send the set at
 *  all, so this reads empty — by design, not because the
 *  events were missed. The server sends one empty set as
 *  the round starts, so nobody is left showing as talking.
 *
 *  The set is raw: it names everyone talking, including
 *  players this client has muted. That is the point of it —
 *  a muted player's voice never arrives, so this is the
 *  only thing that says they are speaking. Intersecting it
 *  with the local mute list is the caller's job.
 *
 *ARGUMENTS:
 *  cs - The ClientSim to read
 *********************************************************/
PlayerBitMap clientSimGetVoiceTalkingMap(const ClientSim *cs);

/*********************************************************
 *NAME:          clientSimGetVoiceEveryone
 *PURPOSE:
 *  Whether the running round's voice goes to every player
 *  because a scenario turned that on (CTRL_VOICE_EVERYONE),
 *  rather than to the talker's allies alone.
 *
 *  False outside a running round: the lobby and the
 *  countdown are all-talk whatever the flag says, so there
 *  is nothing to show there.
 *
 *ARGUMENTS:
 *  cs - The ClientSim to read
 *********************************************************/
bool clientSimGetVoiceEveryone(const ClientSim *cs);

/*********************************************************
 *NAME:          clientSimGetServerPauseFlags
 *               clientSimGetServerPauseReason
 *PURPOSE:
 *  The server's pause state as the last CTRL_PAUSE_STATE
 *  stated it: the SIM_PAUSE_FLAG_* bits on, and the
 *  SimPauseReason of the game pause when it is on, else of
 *  the bot pause. 0 when nothing is paused, before any
 *  event, and for a NULL ClientSim.
 *
 *ARGUMENTS:
 *  cs - The ClientSim to read
 *********************************************************/
uint8_t clientSimGetServerPauseFlags(const ClientSim *cs);
uint8_t clientSimGetServerPauseReason(const ClientSim *cs);

/*********************************************************
 *NAME:          clientSimGetServerPauseWho
 *PURPOSE:
 *  Who set the pause the last CTRL_PAUSE_STATE names: a
 *  player slot (for a player's pause, the pauser) or
 *  SIM_PAUSE_WHO_*. Read it only while a flag is on.
 *  SIM_PAUSE_WHO_NONE for a NULL ClientSim.
 *
 *ARGUMENTS:
 *  cs - The ClientSim to read
 *********************************************************/
uint8_t clientSimGetServerPauseWho(const ClientSim *cs);

/*********************************************************
 *NAME:          clientSimGetServerPausesPerPlayer
 *               clientSimGetMyPausesLeft
 *               clientSimGetPausesLeftOf
 *PURPOSE:
 *  The players' pauses as the last CTRL_PAUSE_STATE stated
 *  them: the server's Pauses per player setting (0 until an
 *  event arrives; a server where players cannot pause sends
 *  none with nothing paused), and the pauses a player slot
 *  may still start. clientSimGetMyPausesLeft is this
 *  player's own entry: 0 for a spectator. 0 for a slot that
 *  cannot pause, a slot out of range and a NULL ClientSim.
 *  clientSimGetPausesPerPlayer is the lobby settings' copy
 *  of the same setting.
 *
 *ARGUMENTS:
 *  cs   - The ClientSim to read
 *  slot - The player slot
 *********************************************************/
uint8_t clientSimGetServerPausesPerPlayer(const ClientSim *cs);
uint8_t clientSimGetMyPausesLeft(const ClientSim *cs);
uint8_t clientSimGetPausesLeftOf(const ClientSim *cs, uint8_t slot);

/*********************************************************
 *NAME:          clientSimGetServerPauseSecondsLeft
 *               clientSimGetServerPauseCountdown
 *               clientSimGetServerPauseCooldown
 *               clientSimGetServerPauseOthersResumeIn
 *PURPOSE:
 *  The times of a player's pause, counted down from the last
 *  CTRL_PAUSE_STATE: the server sends the seconds when the
 *  state changes, and these take off the time since the
 *  event arrived. Each is rounded up to whole seconds, so it
 *  reads 0 only once the server acts, and never goes below
 *  0. SecondsLeft is the time until the pause ends by
 *  itself (0 with no player's pause, or once its countdown
 *  has started); Countdown the countdown before play starts
 *  again; Cooldown the time until a player may pause again;
 *  OthersResumeIn the time until a player other than the
 *  pauser may resume (SIM_TIMEOUT_OTHERS_RESUME_SECONDS
 *  less the time the pause has run; 0 with no player's
 *  pause, and in the countdown). 0 for a NULL ClientSim.
 *
 *ARGUMENTS:
 *  cs    - The ClientSim to read
 *  nowMs - SDL_GetTicks() now
 *********************************************************/
uint32_t clientSimGetServerPauseSecondsLeft(const ClientSim *cs, uint64_t nowMs);
uint32_t clientSimGetServerPauseCountdown(const ClientSim *cs, uint64_t nowMs);
uint32_t clientSimGetServerPauseCooldown(const ClientSim *cs, uint64_t nowMs);
uint32_t clientSimGetServerPauseOthersResumeIn(const ClientSim *cs, uint64_t nowMs);

bool                   clientSimIsMapSkipVote(const ClientSim *cs, BYTE n);
uint8_t                clientSimGetBalanceProposal(const ClientSim *cs, BYTE n);

/* In-game vote system — public mirror of wire constants from
 * netpacks.h. Keep these in lockstep with PACKET_GAME_VOTE_* in
 * netpacks.h; numeric values are wire-stable. */
#ifndef GAME_VOTE_KIND_BACK_TO_LOBBY
#define GAME_VOTE_KIND_BACK_TO_LOBBY  1
#define GAME_VOTE_KIND_SURRENDER      2
#define GAME_VOTE_TOGGLE_NO           0
#define GAME_VOTE_TOGGLE_YES          1
#define GAME_VOTE_TOGGLE_OPEN_ONLY    2
#define GAME_VOTE_ACTIVE_NONE         0
#define GAME_VOTE_ACTIVE_RUNNING      1
#define GAME_VOTE_ACTIVE_PASSED       2
#define GAME_VOTE_ACTIVE_FAILED       3
#define GAME_VOTE_ACTIVE_CANCELLED    4
#define GAME_VOTE_TRIGGER_MANUAL          0
#define GAME_VOTE_TRIGGER_BASE_MONOPOLY   1
#define GAME_VOTE_TRIGGER_POST_SURRENDER  2
#endif

/* In-game vote mirror accessors. kind = GAME_VOTE_KIND_*. The
 * snapshot mirrors the wire payload; widgetVisible is local-only. */
typedef struct {
    uint8_t  kind;
    uint8_t  active;
    uint8_t  triggerSrc;
    uint8_t  teamId;
    uint8_t  threshold;
    uint8_t  yesCount;
    uint8_t  noCount;
    uint8_t  eligibleCount;
    uint8_t  secondsRemaining;
    uint16_t votes;
    bool     widgetVisible;
    uint32_t concludedAtMs;   /* SDL_GetTicks() at conclusion, 0 = still running */
} ClientGameVoteSnapshot;

bool clientSimGetGameVote(const ClientSim *cs, uint8_t kind,
                          ClientGameVoteSnapshot *out);
void clientSimSetGameVoteWidgetVisible(ClientSim *cs, uint8_t kind, bool visible);

/* Whether the local player is part of a vote's electorate — i.e. whether
 * this vote should be visible to them at all. Surrender votes belong to
 * the surrendering team (teamId) and are private to it: non-members get
 * neither the widget nor the newswire lines, and the server declines to
 * send them the state in the first place (see udpClientDeliverControl).
 * Every other kind is open to all connected players. Mirrors the server's
 * eligibility rule in gameVoteEligibleMask(). teamId comes from the vote
 * snapshot; kind is GAME_VOTE_KIND_*. */
bool clientSimMayAnswerGameVote(const ClientSim *cs, uint8_t kind,
                                uint8_t teamId);

/* Per-frame tick that emits "Returning to lobby in N" newswire lines
 * for a vote-driven back-to-lobby transition. Server just enters
 * gameOver and lets countdownTicks drain; the client times its own
 * 3/2/1 announcement off the local clock so we don't pay for a
 * per-second chat broadcast. Call this from the main render loop. */
void clientSimTickLobbyReturnCountdown(ClientSim *cs);
/* Returns true if local player has voted yes on this kind. */
bool clientSimGameVoteMyVote(const ClientSim *cs, uint8_t kind);

/* Seconds remaining until the server forces a return to lobby (e.g.
 * triggered by a vote pass). 0 = no pending forced transition.
 * Sourced from the snapshot header's returnToLobbyTicks. */
uint8_t clientSimGetReturnToLobbySecs(const ClientSim *cs);

/* Array-pointer accessors (return pointer to backing storage).
 * brainMap is returned non-const because external callers
 * memset it and pass it to writers; the other arrays are
 * read-only externally so far. */
BYTE                 *clientSimGetBrainMap(ClientSim *cs);
const ShellSnapshot  *clientSimGetServerShellSnaps(const ClientSim *cs);
const PredictedShell *clientSimGetPredictedShells(const ClientSim *cs);
const ProjectedShell *clientSimGetProjectedShells(const ClientSim *cs);
const GameEvent      *clientSimGetBrainEvents(const ClientSim *cs);

/* Copy out the smart pings this client is still showing, newest last, and
 * drop the ones older than PING_DISPLAY_MS on the way. nowMs is the caller's
 * SDL_GetTicks() reading — the ping ring is written from the network thread
 * and read from the render thread, so the clock comes from the caller rather
 * than being sampled twice. Returns how many entries were written into `out`
 * (never more than maxOut, never more than MAX_CLIENT_PINGS). */
int clientSimGetPings(const ClientSim *cs, uint32_t nowMs,
                      ClientPing *out, int maxOut);

/* How a bot is getting on with the order this player gave it. state, reason
 * and kind are BOT_ORDER_STATE_*, BOT_ORDER_REASON_* and BOT_ORDER_KIND_*
 * (input_packet.h). id is the 0-based pill, base or tank number,
 * BOT_ORDER_NO_ID for none. mx and my are both 0 when the square is not
 * known. secondsLeft counts down as game time passes and stops at 0; -1 when
 * the bot gave no time. route is the bot's way there as straight lines between
 * map squares, from where the bot was; a very long one stops short. */
typedef struct {
    uint8_t state;
    uint8_t reason;
    uint8_t kind;
    uint8_t id;
    uint8_t mx;
    uint8_t my;
    int     secondsLeft;
    uint8_t routeCount;                       /* 0 for no route */
    uint8_t route[2 * BOT_ORDER_ROUTE_MAX];   /* x, y of each corner */
} BotOrderStatusView;

/* A bot repeats a live status every 10 seconds, so one not repeated for this
 * long is dropped. An ended one is not repeated and is kept a short time. */
#define BOT_ORDER_STATUS_SILENT_SECONDS 25
#define BOT_ORDER_STATUS_ENDED_SECONDS   5

/* The newest status from the bot in botSlot. False, leaving out alone, when
 * there is none or its time is up. All times are game time, so a paused game
 * does not age a status. */
bool clientSimGetBotOrderStatus(const ClientSim *cs, uint8_t botSlot,
                                BotOrderStatusView *out);

/* Reflect and persist (within the session) this client's per-player smart-ping
 * mute — the state the players-menu toggle shows. Setting it only records the
 * toggle; the caller sends CMD_PLAYER_PING_MUTE separately, and the server is
 * the authority that actually stops delivering the muted player's pings. */
void clientSimSetPingMuted(ClientSim *cs, uint8_t player, bool muted);
bool clientSimIsPingMuted(const ClientSim *cs, uint8_t player);

/* This client's chat mute on one player, or on one spectator by roster index.
 * A muted player's chat lines (CTRL_CHAT) and a muted spectator's lobby lines
 * (CTRL_SPECTATOR_CHAT) are dropped on arrival, with no sound. Client-only:
 * nothing is sent to the server. The mute goes with the slot: clear it when
 * the slot's player changes, which mute_session.c does from the saved list. */
void clientSimSetChatMuted(ClientSim *cs, uint8_t player, bool muted);
bool clientSimIsChatMuted(const ClientSim *cs, uint8_t player);
void clientSimSetSpectatorChatMuted(ClientSim *cs, uint8_t specIdx, bool muted);
bool clientSimIsSpectatorChatMuted(const ClientSim *cs, uint8_t specIdx);

/* The overview's fog memory: the tile every square carried the last time the
 * player could see it, plus the regions they can see right now. Maintained
 * every display tick. NULL when cs is NULL. */
const OverviewMap    *clientSimGetOverviewMap(const ClientSim *cs);

/* The IPv4 address of the server, for the brain API's 4-byte field: the
 * stored address when it is IPv4 (plain or mapped), zero otherwise. */
struct in_addr clientSimGetServerAddress(const ClientSim *cs);

/* The server address the UDP transport resolved at connect, IPv4 or IPv6.
 * Returns false and clears *out when none is stored. */
bool clientSimGetServerAddr(const ClientSim *cs, BoloAddr *out);

/* Cross-struct / interior-pointer accessors — return
 * non-const pointers because callers continue to mutate
 * these substructs through their existing APIs (same
 * exception class as serverSimGetGameSim). */
GameSim       *clientSimGetGameSim(ClientSim *cs);
MessageState  *clientSimGetMessages(ClientSim *cs);
ScrollState   *clientSimGetScroll(ClientSim *cs);
InterpContext *clientSimGetInterpCtx(ClientSim *cs);
screen        *clientSimGetView(ClientSim *cs);
screenMines   *clientSimGetMineView(ClientSim *cs);
/* The squares of the back buffer the player cannot see into. All false while
 * buildings do not block sight. */
screenHidden  *clientSimGetHiddenView(ClientSim *cs);

/* Bundled viewport accessor — for bolo-internal callers (viewport.c,
 * screen.c, etc.) that want to operate on the whole ViewPort substruct
 * rather than poking individual scalar fields. The scalar accessors
 * above still exist and are the preferred entry point for external
 * callers. */
const struct ViewPort *clientSimViewport(const ClientSim *cs);
struct ViewPort       *clientSimViewportMut(ClientSim *cs);

/* Writable scalar slots — for callees that write through an
 * address (scroll*, pillsGetNextView, pillsMoveView). Use the
 * by-value clientSimGet<X> accessors for plain reads; these are
 * only for the pass-by-pointer case. */
BYTE *clientSimGetXOffsetPtr(ClientSim *cs);
BYTE *clientSimGetYOffsetPtr(ClientSim *cs);
BYTE *clientSimGetPillViewXPtr(ClientSim *cs);
BYTE *clientSimGetPillViewYPtr(ClientSim *cs);

/* Writable buffer access — pair with const-returning
 * clientSimGetMapName. Used by sites that strcpy/strncpy
 * into mapName or pass &mapName[0] to a buffer-filling
 * function (utilExtractMapName). MAP_STR_SIZE is the buffer
 * capacity; caller bounds-checks. */
char *clientSimGetMapNameMutable(ClientSim *cs);

/*********************************************************
 * Mutators.
 *
 * Add a mutator here whenever a caller outside the
 * marker-including files needs to write a ClientSim field
 * that doesn't yet have a setter. Keep one mutator per
 * field; coarse "do everything at once" calls don't belong
 * here.
 *********************************************************/

void clientSimSetBalanceProposalActive(ClientSim *cs, bool active);
void clientSimClearBalanceProposal(ClientSim *cs);
void clientSimSetMapSkipMyVote(ClientSim *cs, bool vote);

/* Viewport / cursor / view state */
void clientSimSetXOffset(ClientSim *cs, BYTE v);
void clientSimSetYOffset(ClientSim *cs, BYTE v);
void clientSimSetCursorPosX(ClientSim *cs, int v);
void clientSimSetCursorPosY(ClientSim *cs, int v);
void clientSimSetNeedScreenReCalc(ClientSim *cs, bool v);
void clientSimSetInPillView(ClientSim *cs, bool v);
void clientSimSetPillViewX(ClientSim *cs, BYTE v);
void clientSimSetPillViewY(ClientSim *cs, BYTE v);
void clientSimSetView(ClientSim *cs, screen v);
void clientSimSetMineView(ClientSim *cs, screenMines v);

/* Game / round state */
void clientSimSetGmeStartDelay(ClientSim *cs, int v);
void clientSimSetGmeLength(ClientSim *cs, int32_t v);
void clientSimSetGameType(ClientSim *cs, gameType v);
void clientSimSetHiddenMines(ClientSim *cs, bool v);
void clientSimSetTimeStart(ClientSim *cs, time_t v);
void clientSimSetRunning(ClientSim *cs, bool v);
void clientSimSetCurrentBuildSelect(ClientSim *cs, buildSelect v);
void clientSimSetLocalTransport(ClientSim *cs, bool isLocal);

/* Pending build input (set as a triple) */
void clientSimSetPendingBuild(ClientSim *cs, BYTE action, BYTE x, BYTE y);

/* Brain state */
void clientSimSetBrainLastAssistMsg(ClientSim *cs, uint8_t v);
void clientSimSetBrainEventCount(ClientSim *cs, int v);

/* Label state */
void clientSimSetLabelMessage(ClientSim *cs, labelLen v);
void clientSimSetLabelTankLabel(ClientSim *cs, labelLen v);
void clientSimSetLabelOwnTank(ClientSim *cs, bool v);

/* Last-player-name buffer (copy semantics — strcpy into the field,
 * matching the existing call site behavior; caller bounds-checks). */
void clientSimSetMyLastPlayerName(ClientSim *cs, const char *name);

/* Lobby state */
void clientSimSetInLobby(ClientSim *cs, bool v);
void clientSimSetMapDownloadComplete(ClientSim *cs, bool v);

/* Server endpoint info — the port is set by the frontend once the join
 * lands; consumed by brain info. The address is stored by the UDP transport
 * itself (clientSimGetServerAddr). */
void clientSimSetServerPort(ClientSim *cs, unsigned short v);

/* Bot flag — set by bot_manager.c when creating a bot's ClientSim.
 * Distinguishes bot sims from human sims (bot sims must not trigger
 * frontend UI calls). */
void clientSimSetIsBot(ClientSim *cs, bool v);

/* Session-type flags — set by gamefront when starting a single-player
 * or LAN-only host session. The lobby UI uses these to hide
 * multiplayer-only controls and strip WBN-verified badges. */
bool clientSimIsSinglePlayer(const ClientSim *cs);

/* True when the active transport is the UDP client (vs the local /
 * in-process transport used by SP-host and MP-host's own client).
 * UI code that needs to differentiate "expects a MAP_CHANGE packet"
 * vs "the server is in-process and there is no packet" should gate
 * on this. */
bool clientSimIsUdpTransport(const ClientSim *cs);

/* True when the bound transport advances the server itself — its tick()
 * runs serverSimTick, as the active local transport does
 * (clientSimConnectLocal). False for the passive local transport
 * (clientSimConnectLocalPassive — the host's timer thread ticks the
 * server) and for UDP (the remote server ticks itself). Frontend tick
 * loops use this to decide whether an extra keys-half clientSimNetTick
 * would double-step the sim (active local) or is a harmless snapshot
 * pull that halves apply latency (passive local / UDP). */
bool clientSimTransportTicksServer(const ClientSim *cs);
bool clientSimIsLanOnly(const ClientSim *cs);
void clientSimSetIsSinglePlayer(ClientSim *cs, bool v);
void clientSimSetIsLanOnly(ClientSim *cs, bool v);

/* True when the lobby should play the game-start sound (lobbyGameStart):
 * the round is running and this is not a single player game. Single
 * player starts silently, as it plays no countdown sound and shows no
 * countdown either. The desktop lobby and the browser lobby both ask
 * this on the way out of the lobby. */
bool clientSimWantsLobbyStartCue(const ClientSim *cs);

/* ────────────────────────────────────────────────────────────────
 * Layout A lobby accessors (client-side mirror of server state).
 * Indexed accessors return 0 / "" / NULL for out-of-range indices.
 * ──────────────────────────────────────────────────────────────── */
bool        clientSimGetLobbyOpenHost(const ClientSim *cs);
BYTE        clientSimGetLobbyHostSlot(const ClientSim *cs);
bool        clientSimGetLobbyAutoLockOnGameStart(const ClientSim *cs);
/* Ranked-game flag (LST_RANKED). When true, the server forbids bots
 * and the "Open" game type, and removes any existing bots. UI is
 * visible to every player (so they can see the ranked badge) but
 * only host/admin may toggle. */
bool        clientSimGetLobbyRanked(const ClientSim *cs);
/* Server's authoritative allowNewPlayers flag, mirrored on every client
 * via CTRL_LOBBY_SETTINGS. The lobby's "Allow New Players: [ ] Now"
 * checkbox reads this so it reflects real server state rather than the
 * host's last-clicked intent. */
bool        clientSimGetLobbyAllowNewPlayers(const ClientSim *cs);

/* True iff the host process has winbolo.net signed in / running. Used
 * by the lobby UI to hide WBN-only affordances (Balance from WBN) on
 * remote clients when the host isn't authenticated to WBN — without
 * this the button would be visible but every click would be dropped
 * by the server's wbnRunning guard. Mirrored via CTRL_LOBBY_SETTINGS. */
bool        clientSimGetLobbyWbnAvailable(const ClientSim *cs);
uint32_t    clientSimGetLobbyServerLocks(const ClientSim *cs);

/* The scenario the lobby's map is running, mirrored via
 * CTRL_LOBBY_SETTINGS. The source is 0 when there is no scenario, and
 * non-zero values follow the LobbyScenarioSource enum in control_event.h
 * (1=beside the map, 2=one the host picked). The three strings are empty
 * whenever the source is 0, and never NULL. extraTeams is what the
 * scenario says about a host adding teams of its own. */
uint8_t     clientSimGetLobbyScenarioSource(const ClientSim *cs);
const char *clientSimGetLobbyScenarioName(const ClientSim *cs);
const char *clientSimGetLobbyScenarioFileName(const ClientSim *cs);
const char *clientSimGetLobbyScenarioDescription(const ClientSim *cs);
bool        clientSimGetLobbyScenarioExtraTeams(const ClientSim *cs);

/* True when that script declared itself a mod — scenario.kind = "mod" in
 * its manifest — which means it changes how the game plays and leaves
 * winning and losing where the map and the server's rules left them. The
 * engine holds it to that: the ops that end or decide a round raise when a
 * mod calls them.
 *
 * False in two different situations, so it is not read on its own.
 * clientSimGetLobbyScenarioSource(cs) == 0 means there is no script at all.
 * A non-zero source with this false means a scenario, which may end the
 * round. So the three states a caller can tell apart are: source 0, no
 * script; source non-zero and this false, a scenario; source non-zero and
 * this true, a mod. */
bool        clientSimGetLobbyScenarioKeepsWinCondition(const ClientSim *cs);

/* True when that script is tied to the one map it was written against.
 * A bound script is not one a lobby may take off on its own: it arrives with
 * its map and goes when the map does, so a chooser showing it locks the row
 * rather than offering a remove that the server would refuse. An unbound one
 * is added and dropped freely.
 *
 * Read after the source, like the flag above it: false with
 * clientSimGetLobbyScenarioSource(cs) == 0 means there is no script at all
 * rather than an unbound one.
 *
 * clientSimGetLobbyScenarioListBound answers the same question for a row of
 * the server's catalogue. This one answers it for the script actually
 * attached, which need not be in that catalogue at all — a map's own script
 * is not in the scenarios directory. */
bool        clientSimGetLobbyScenarioBound(const ClientSim *cs);

/* True when the server runs its scenario scripts with the full Lua library
 * and no limits (-allow-unsafe-scripts) rather than in the sandbox, so a
 * lobby can warn a player before they play.
 *
 * The server only says so beside an attached script, so false with
 * clientSimGetLobbyScenarioSource(cs) == 0 means there is no script at all,
 * not that the server sandboxes. A server that predates the field reads as
 * sandboxed, which it was. */
bool        clientSimGetLobbyScenarioUnsafe(const ClientSim *cs);

/* True when the attached list fields its own bots (a script in it said
 * needs_bots), so the server refuses the AI policy that takes every bot off
 * the roster and the lobby greys that row. False with no script attached.
 * A server that predates the field reads as true, because every such server
 * refused that policy for any script. */
bool        clientSimGetLobbyScenarioNeedsBots(const ClientSim *cs);

/* The lobby's ordered script list: one scenario deciding the round and mods
 * behind it changing how it plays, in the order they load. Mirrored from
 * CTRL_LOBBY_SCRIPT_LIST, which the server publishes whole on every change,
 * so these answer the last complete list and never a half-installed one.
 *
 * Entry 0 is the script the round is decided by and names the same file the
 * attached-scenario accessors above describe. Every one of these tolerates a
 * NULL cs and an index out of range, because a chooser reads them a frame at
 * a time while a new list may land between two reads: the string accessors
 * answer "" and the flags answer false.
 *
 * KeepsWinCondition and Bound are the same two questions
 * clientSimGetLobbyScenarioKeepsWinCondition and
 * clientSimGetLobbyScenarioBound ask about the attached script, asked per
 * row. There is no description here: the catalogue response carries every
 * description, keyed by the same file name, and a chooser already holds it.
 *
 * clientSimGetLobbyScriptSeq ticks once per whole list installed, so a
 * chooser can tell a list has changed without comparing the rows. */
int         clientSimGetLobbyScriptCount(const ClientSim *cs);
const char *clientSimGetLobbyScriptFile(const ClientSim *cs, int i);
const char *clientSimGetLobbyScriptName(const ClientSim *cs, int i);
bool        clientSimGetLobbyScriptKeepsWinCondition(const ClientSim *cs, int i);
bool        clientSimGetLobbyScriptBound(const ClientSim *cs, int i);
/* Whether the dedicated server's operator fixed row i on the list
 * (-mod-required, or a -mod-locked list): the server refuses a list that
 * leaves it off, so a chooser offers no way to. False from a server that
 * predates the flag, which has no such rows. */
bool        clientSimGetLobbyScriptRequired(const ClientSim *cs, int i);
/* Where the server got the file, one of SERVER_SCENARIO_SOURCE_*
 * (server_sim.h), and the Workshop item it came from, 0 for none. The map's
 * own script reads SERVER. SERVER and 0 out of range. */
uint8_t     clientSimGetLobbyScriptSource(const ClientSim *cs, int i);
uint64_t    clientSimGetLobbyScriptWorkshopId(const ClientSim *cs, int i);
uint32_t    clientSimGetLobbyScriptSeq(const ClientSim *cs);

/* The rules that scenario's own manifest sets, mirrored via
 * CTRL_SCENARIO_RULES: which rule, and what the author set it to. The rule
 * is a SimRuleIndex (public/sim_rules_names.h), which is what names it and
 * what simRulesClassicValue and simRulesDescribeChange take, so a caller
 * draws a row without knowing anything about scenarios.
 *
 * 0 rows for a lobby with no scenario, and for one whose scenario changes no
 * rule: a caller with nothing to list draws nothing either way. -1 / 0 for a
 * NULL cs or an index out of range. */
int         clientSimGetScenarioRulesCount(const ClientSim *cs);
int         clientSimGetScenarioRuleIndex(const ClientSim *cs, int idx);
double      clientSimGetScenarioRuleValue(const ClientSim *cs, int idx);

/* Server map-upload policy as last broadcast in the lobby-settings event.
 * Defaults to UPLOAD_POLICY_ALLOW until the first event arrives. */
UploadPolicy clientSimGetUploadPolicy(const ClientSim *cs);

/* Server script-upload policy as last broadcast in the lobby-settings event.
 * Defaults to SCRIPT_UPLOAD_ALLOW until the first event arrives, and for a
 * NULL cs. */
ScriptUploadPolicy clientSimGetScriptUploadPolicy(const ClientSim *cs);

/* Whether the server lets players save a copy of its mods and scenarios.
 * Positive on purpose: the client stores it in the negative sense (see
 * lobbyScriptSharingOff) so a zeroed client reads as sharing, and this
 * accessor is where that flips back. Answers true for a NULL cs and until
 * the first lobby-settings event lands. */
bool clientSimGetScriptSharing(const ClientSim *cs);

/* Server visibility rules (pillboxes / bases / allied tanks) as last
 * broadcast in the lobby-settings event. Raw mirror. Until the first event
 * arrives the policies read back the set an unconfigured server starts on
 * (Key for pillboxes, off for bases and allied tanks, matching serverSimInit)
 * and the decays read back 0 seconds; a payload that predates the fields
 * carries viewPolicyAlways and a zero decay for every category and is
 * mirrored as it stands. Out-of-range categories read back viewPolicyAlways
 * and 0. */
ViewPolicy  clientSimGetViewPolicy(const ClientSim *cs, ViewCategory cat);
uint16_t    clientSimGetViewDecaySecs(const ClientSim *cs, ViewCategory cat);

/* True when the server has classic mode on, as last broadcast in the
 * lobby-settings event. Reads back false until the first event arrives,
 * and a payload that predates the field leaves it false too. */
bool        clientSimGetClassicMode(const ClientSim *cs);

/* True when the server is sending allies who stand in trees, as last
 * broadcast in the lobby-settings event. Reads back false until the first
 * event arrives, and a payload that predates the field leaves it false
 * too — which matches the classic behaviour the option turns off. */
bool        clientSimGetAlliesInTrees(const ClientSim *cs);

/* True when the server sends sounds with the side they are on and a
 * banded distance, as last broadcast in the lobby-settings event. Reads
 * back false until the first event arrives, and false plays every sound
 * centred, which is the classic behaviour. */
bool        clientSimGetPositionalSound(const ClientSim *cs);
/* The lobby's Server max bots (CTRL_SERVER_BOT_SLOTS): value is the
 * number in use and recommended the CPU test's, each 0..16, -1 for none
 * (no cap) or -2 while the test runs; locked when -botcapacity set it.
 * False, and *out untouched, until a server sends one (an older server
 * never does). */
typedef struct {
    int  value;
    int  recommended;
    bool locked;
    /* The slot floor: the server's bots less the room the Bot Hosts have
     * for them, and the bots it runs. 0 and 0 from an older server: no
     * floor. The lobby does not show them: the server still sends them
     * for older clients, whose Server max bots box reads them. */
    int  floor;
    int  bots;
    /* The top of the recommended value's "less capacity" band: above
     * recommended and at most less, bots play a little weaker; above less,
     * much weaker. -1: none (an older server, or no band). */
    int  less;
} ClientServerBotSlots;
bool        clientSimGetServerBotSlots(const ClientSim *cs,
                                       ClientServerBotSlots *out);
/* The server's host bot capacity from the lobby settings: how many bots it
 * runs in its own process at full strength, 0..16; -1 for no cap (also
 * before any settings arrive); -2 while its CPU speed test runs. */
int         clientSimGetLobbyHostBotCapacity(const ClientSim *cs);

/* What the server last asked the map overview for in the lobby-settings
 * event: which block of squares it keeps live around the player's own tank
 * (OverviewWindow), and what stops the player seeing inside that block
 * (LineOfSightMode). The client honours both rather than choosing for
 * itself, but the server keeps sending the same map data either way, so a
 * modified client can ignore them and see what an honest one cannot. Both
 * read back Expanded and off until the first event arrives, and a payload
 * that predates the fields leaves them there too. */
uint8_t     clientSimGetOverviewWindow(const ClientSim *cs);
uint8_t     clientSimGetLineOfSight(const ClientSim *cs);

/* What the server does with the voice its clients send it, as last broadcast
 * in the lobby-settings event. serverVoiceOff means voice sent from here is
 * dropped, so a client on such a server captures and sends none. Reads back
 * serverVoiceOn until the first event arrives, which is what every server did
 * before the setting existed. */
ServerVoiceMode clientSimGetServerVoiceMode(const ClientSim *cs);

uint8_t     clientSimGetLobbyTeamInUse(const ClientSim *cs, BYTE teamId);
uint8_t     clientSimGetLobbyTeamColor(const ClientSim *cs, BYTE teamId);
uint8_t     clientSimGetLobbyTeamPool(const ClientSim *cs, BYTE teamId);
/* The team's START_SIDE_* choice as last broadcast; START_SIDE_ANY (0)
 * until the first team-meta event for that team arrives. */
uint8_t     clientSimGetLobbyTeamStartSide(const ClientSim *cs, BYTE teamId);
const char *clientSimGetLobbyTeamName(const ClientSim *cs, BYTE teamId);

/* Which of the brain's declared modes this bot runs in — an index into
 * brainListLoadModes(<the slot's brain>)'s list, 0 being the default mode
 * every ordinary game uses. clientSimGetLobbyBotDifficulty is then an index
 * into THAT mode's level list. */
uint8_t     clientSimGetLobbyBotMode(const ClientSim *cs, BYTE slot);
uint8_t     clientSimGetLobbyBotDifficulty(const ClientSim *cs, BYTE slot);
uint8_t     clientSimGetLobbyBotPersonality(const ClientSim *cs, BYTE slot);
/* Returns the catalogue index of the brain assigned to a lobby bot slot.
 * 0xFF means the bot uses the server's default brain; for any other
 * value the caller can look up clientSimGetLobbyBrainList(cs)->entries[idx]
 * to recover the display name and wire path. Out-of-range slot returns
 * 0xFF. */
uint8_t     clientSimGetLobbyBotBrain(const ClientSim *cs, BYTE slot);

const BrainList *clientSimGetLobbyBrainList(const ClientSim *cs);

/* A brain's LOBBY TEXTS, indexed the same way as the brain list above.
 *   announce — the brain's announce.txt: the message the lobby drops into
 *              team chat when a bot running this brain joins your team.
 *   docs     — the brain's commands.txt: the long text that message opens.
 * Both come from the server rather than off the local disk, because the
 * server picks the brain and this machine need not have it. The announce
 * line comes with the join (CTRL_LOBBY_BRAIN_ANNOUNCE); the docs only once
 * asked for with clientSimLobbyBrainDocsWant. Both always return a
 * NUL-terminated string, "" when there is nothing (yet), so a caller tests
 * the first byte rather than for NULL. */
const char *clientSimGetLobbyBrainAnnounce(const ClientSim *cs, int brainIdx);
const char *clientSimGetLobbyBrainDocs(const ClientSim *cs, int brainIdx);

/* True when the server said this brain ships a commands.txt, whether or not
 * the text has been fetched. The lobby only makes an announce line clickable
 * for a brain this answers true for. */
bool clientSimLobbyBrainHasDocs(const ClientSim *cs, int brainIdx);

/* Where a brain's commands.txt has got to, for the docs dialog. */
typedef enum {
    CLIENT_BRAIN_DOCS_NONE = 0,   /* the brain ships none, or unknown index */
    CLIENT_BRAIN_DOCS_WAITING,    /* not here yet: asked for, or about to be */
    CLIENT_BRAIN_DOCS_READY,      /* clientSimGetLobbyBrainDocs has it */
    CLIENT_BRAIN_DOCS_FAILED      /* the server did not send it */
} ClientBrainDocsState;
ClientBrainDocsState clientSimGetLobbyBrainDocsState(const ClientSim *cs,
                                                     int brainIdx);

/* Ask for a brain's commands.txt. The UDP transport's tick sends one request
 * at a time (PACKET_LOBBY_BRAIN_DOCS_REQ) and the answer lands from
 * CHANNEL_BULK. A brain already asked for, or already held, is left alone;
 * one that FAILED is asked for again only when retryFailed is true, which
 * the dialog passes once as it opens and not on every frame. A server in
 * this process has no transport: the lobby reads its docs with
 * serverSimGetBrainDocs and hands them to clientSimLobbyBrainDocsPut
 * instead. */
void clientSimLobbyBrainDocsWant(ClientSim *cs, int brainIdx,
                                 bool retryFailed);

/* Install a brain's commands.txt from its compressed form: `gen` is the
 * generation it was read at, z/zLen the brainDocsCompress output and rawLen
 * the text's length. Taken only when gen is the generation the last
 * CTRL_LOBBY_BRAIN_ANNOUNCE for the brain named; answers false otherwise, or
 * when the bytes do not inflate to rawLen, and then marks the docs FAILED
 * only for the second reason. */
bool clientSimLobbyBrainDocsPut(ClientSim *cs, int brainIdx, uint32_t gen,
                                const uint8_t *z, size_t zLen, size_t rawLen);

/* Last finished round's scoreboard + awards, or NULL if none has been
 * received since the last countdown (round-only scope). */
const RoundStatsSummary *clientSimGetLastRoundStats(const ClientSim *cs);

/* Counter bumped each time another player reports having rated or commented
 * on the round clientSimGetLastRoundStats describes. Only movement matters —
 * a caller holding its own last-seen value re-reads that round's WinBolo.net
 * page when the two differ. 0 for a NULL cs. */
uint32_t clientSimGetRatingPostedSeq(const ClientSim *cs);

/* Server-supplied map directory listing — populated asynchronously
 * by PACKET_LOBBY_MAP_LIST_RSP after the client sends a
 * MAP_LIST_REQ. Use the InFlight/Ready/Path triple to coordinate
 * "we asked, waiting" vs "stale response for a different path"
 * vs "have a fresh listing". */
const char *clientSimGetLobbyMapListPath(const ClientSim *cs);
int         clientSimGetLobbyMapListCount(const ClientSim *cs);
const char *clientSimGetLobbyMapListName(const ClientSim *cs, int idx);
bool        clientSimGetLobbyMapListIsFolder(const ClientSim *cs, int idx);
int64_t     clientSimGetLobbyMapListModTime(const ClientSim *cs, int idx);
/* Whether the server said this map has a script beside it. False for a
 * folder, for an index out of range, and for every entry from a server
 * that runs no scenario library. */
bool        clientSimGetLobbyMapListScripted(const ClientSim *cs, int idx);
bool        clientSimGetLobbyMapListReady(const ClientSim *cs);
const char *clientSimGetLobbyMapListReqPath(const ClientSim *cs);
bool        clientSimGetLobbyMapListInFlight(const ClientSim *cs);
/* Monotonic counter, ticked whenever the server's map directory changes
 * under the client: a completed MAP_LIST_RSP, a completed MAP_SEARCH_RSP,
 * or a finished upload (which invalidates the cached listing as well as
 * bumping this). A caller holding its own last-seen value re-reads the
 * caches when the two differ; only movement matters. 0 for a NULL cs. */
uint32_t    clientSimGetLobbyMapListSeq(const ClientSim *cs);

/* The scenarios the server offers on their own, independently of any map —
 * populated asynchronously by PACKET_LOBBY_SCENARIO_LIST_RSP after the client
 * sends a SCENARIO_LIST_REQ (clientSimNetSendLobbyScenarioListRequest).
 *
 * No path triple, unlike the map list above: the directory is flat, so there
 * is only "we asked, waiting" and "have a listing". File is the name in the
 * server's directory, which is what identifies a scenario; Name and
 * Description are what its manifest says. MaxPlayers is the human cap the
 * scenario asks for, 0 leaving the server's own. Bots is the seats its lobby
 * template asks for. Bound says it is tied to the map it was written against,
 * so a chooser can say why one it can see is not one it may pick.
 *
 * This is what is on offer; a host picks from it with CMD_SET_SCRIPT_LIST,
 * and the clientSimGetLobbyScript* accessors answer what was picked. "" / 0 /
 * false for a NULL cs or an index out of range. */
int         clientSimGetLobbyScenarioListCount(const ClientSim *cs);
const char *clientSimGetLobbyScenarioListFile(const ClientSim *cs, int idx);
const char *clientSimGetLobbyScenarioListName(const ClientSim *cs, int idx);
const char *clientSimGetLobbyScenarioListDescription(const ClientSim *cs,
                                                     int idx);
int         clientSimGetLobbyScenarioListMaxPlayers(const ClientSim *cs,
                                                    int idx);
int         clientSimGetLobbyScenarioListBots(const ClientSim *cs, int idx);
bool        clientSimGetLobbyScenarioListBound(const ClientSim *cs, int idx);
/* The script keeps the round's win condition, which is what a mod does and a
 * scenario does not. Read with Bound rather than instead of it: a mod and an
 * unbound scenario are both unbound, so Bound alone cannot tell them apart,
 * and a chooser listing the two separately reads this one. */
bool        clientSimGetLobbyScenarioListKeepsWinCondition(const ClientSim *cs,
                                                           int idx);
/* Where the server got the file, one of SERVER_SCENARIO_SOURCE_*
 * (server_sim.h): its own directories, a player's upload, or the Workshop.
 * And the Workshop item it came from, 0 for none. SERVER and 0 out of
 * range. */
uint8_t     clientSimGetLobbyScenarioListSource(const ClientSim *cs, int idx);
uint64_t    clientSimGetLobbyScenarioListWorkshopId(const ClientSim *cs,
                                                    int idx);
/* Who wrote the row and when it last changed (scenario_identity.h): the
 * author already cleaned and the time as "YYYY-MM-DDTHH:MMZ", each "" for
 * not stated and for idx out of range. */
const char *clientSimGetLobbyScenarioListAuthor(const ClientSim *cs, int idx);
const char *clientSimGetLobbyScenarioListUpdated(const ClientSim *cs,
                                                 int idx);
bool        clientSimGetLobbyScenarioListReady(const ClientSim *cs);
bool        clientSimGetLobbyScenarioListInFlight(const ClientSim *cs);
/* Ticked on each completed response, so a caller holding its own last-seen
 * value re-reads the list when the two differ. 0 for a NULL cs. */
uint32_t    clientSimGetLobbyScenarioListSeq(const ClientSim *cs);

/* Monotonic counter, ticked on every PACKET_LOBBY_MAP_CHANGE the
 * client receives. UI code can cache the last-seen value to detect
 * map changes even when the download cycle completes inside a single
 * render frame (the loopback-host case, where the `complete = false;
 * ...; true` transition is too short for a frame-edge detector). */
uint32_t    clientSimGetLobbyMapChangeSeq(const ClientSim *cs);

/* Recursive search cache — populated by PACKET_LOBBY_MAP_SEARCH_RSP.
 * Same shape as the list cache but names are relative paths from
 * lobbyMapSearchPath. ReqPath/ReqQuery hold the most recent request
 * so the chooser can tell whether the cached response matches the
 * currently-active path/query pair. */
const char *clientSimGetLobbyMapSearchPath(const ClientSim *cs);
const char *clientSimGetLobbyMapSearchQuery(const ClientSim *cs);
int         clientSimGetLobbyMapSearchCount(const ClientSim *cs);
const char *clientSimGetLobbyMapSearchName(const ClientSim *cs, int idx);
bool        clientSimGetLobbyMapSearchIsFolder(const ClientSim *cs, int idx);
int64_t     clientSimGetLobbyMapSearchModTime(const ClientSim *cs, int idx);
bool        clientSimGetLobbyMapSearchReady(const ClientSim *cs);
const char *clientSimGetLobbyMapSearchReqPath(const ClientSim *cs);
const char *clientSimGetLobbyMapSearchReqQuery(const ClientSim *cs);
bool        clientSimGetLobbyMapSearchInFlight(const ClientSim *cs);

/* Server-map preview byte stream — populated asynchronously by the
 * CHANNEL_BULK preview receiver (or _ERR) after the client sends a
 * MAP_PREVIEW_REQ (see clientSimNetSendLobbyMapPreviewRequest). The GUI
 * polls Ready/Error/Path each frame; on Ready it rasterises Bytes/Len
 * into the chooser preview, then calls clientSimClearLobbyMapPreview.
 * ReqPath echoes the path we asked for so a stale response (user moved
 * on to another map) can be ignored. */
bool           clientSimGetLobbyMapPreviewReady(const ClientSim *cs);
bool           clientSimGetLobbyMapPreviewInFlight(const ClientSim *cs);
bool           clientSimGetLobbyMapPreviewError(const ClientSim *cs);
const char    *clientSimGetLobbyMapPreviewReqPath(const ClientSim *cs);
const char    *clientSimGetLobbyMapPreviewPath(const ClientSim *cs);
const uint8_t *clientSimGetLobbyMapPreviewBytes(const ClientSim *cs);
uint32_t       clientSimGetLobbyMapPreviewLen(const ClientSim *cs);
void           clientSimClearLobbyMapPreview(ClientSim *cs);

/* One script file's details (scenario_details.h), fetched for the lobby's
 * details dialog when it opens and kept per file name until the dialog
 * forgets them.
 *
 * Want names a file the dialog needs. Asking again for a file already asked
 * for, answered, or given up on does nothing, so the dialog can ask every
 * frame. Over UDP the transport's tick sends the requests, one file at a
 * time, and asks again when an answer does not come; a file nobody answers
 * for after a few tries is given up on and reads NONE until Forget.
 *
 * Put is the same answer from a caller that read a server in this process
 * itself, which has no transport to ask over: found false for a file the
 * server does not know.
 *
 * Get answers what is known about a file. FOUND sets *bytes and *len, which
 * is 0 bytes for a file that sets no rule and describes nothing; the bytes
 * were checked whole when they came in and stay good until the next Want,
 * Put or Forget. NONE is a file the server does not know, or one given up
 * on. */
typedef enum {
    CLIENT_SCN_DETAILS_UNKNOWN = 0,  /* never asked for */
    CLIENT_SCN_DETAILS_WAITING,      /* asked for, no answer yet */
    CLIENT_SCN_DETAILS_FOUND,
    CLIENT_SCN_DETAILS_NONE
} ClientScnDetailsState;

void clientSimLobbyScenarioDetailsWant(ClientSim *cs, const char *file);
void clientSimLobbyScenarioDetailsPut(ClientSim *cs, const char *file,
                                      bool found, const uint8_t *bytes,
                                      size_t len);
void clientSimLobbyScenarioDetailsForget(ClientSim *cs);
ClientScnDetailsState clientSimGetLobbyScenarioDetails(const ClientSim *cs,
                                                       const char *file,
                                                       const uint8_t **bytes,
                                                       size_t *len);

/* One file's settings block (scenario_settings.h), beside its details.
 * Put stores it on the slot the details were put on, so it goes after
 * clientSimLobbyScenarioDetailsPut with found true; a blob that does not
 * read is stored as no settings. Get answers false while no block is known
 * for file (no answer yet), and true with *bytes and *len otherwise, which
 * is 0 bytes for a file that declares none. The bytes stay good until the
 * next Want, Put or Forget. */
void clientSimLobbyScenarioSettingsPut(ClientSim *cs, const char *file,
                                       const uint8_t *bytes, size_t len);
bool clientSimGetLobbyScenarioSettings(const ClientSim *cs, const char *file,
                                       const uint8_t **bytes, size_t *len);

/* Who wrote one file and when it last changed (scenario_identity.h), beside
 * its details. Put stores the pair on the slot the details were put on, so
 * it goes after clientSimLobbyScenarioDetailsPut with found true; the author
 * is cleaned and an updated not in the one form is stored as "". Get answers
 * false while the pair is not known for file (no answer yet), and true
 * otherwise with *author and *updated, each "" for not stated. The strings
 * stay good until the next Want, Put or Forget. */
void clientSimLobbyScenarioIdentityPut(ClientSim *cs, const char *file,
                                       const char *author,
                                       const char *updated);
bool clientSimGetLobbyScenarioIdentity(const ClientSim *cs, const char *file,
                                       const char **author,
                                       const char **updated);

/* The values the host chose for scripts' settings, from
 * CTRL_LOBBY_SCRIPT_SETTING. Get answers false when none is held for
 * file's setting id, which means the declared default. Supported is true
 * once the server has sent one such event, which is how a client knows
 * the server takes clientSimNetSendSetScriptSetting. */
#define LOBBY_SCRIPT_SETTING_VALUES_MAX 48
bool     clientSimGetLobbyScriptSetting(const ClientSim *cs, const char *file,
                                        const char *id, int32_t *out);
/* Whether the server's operator holds file's setting id (a
 * CTRL_LOBBY_SCRIPT_SETTING LOCK): the server refuses a change to it, and
 * the dialog shows it read-only. False from a server too old to send one. */
bool     clientSimGetLobbyScriptSettingLocked(const ClientSim *cs,
                                              const char *file,
                                              const char *id);
bool     clientSimLobbyScriptSettingsSupported(const ClientSim *cs);

/* Spectator feed drain — the session uses these to pull the captured seed and
 * the ordered forward records the bulk sink reassembled while connected as a
 * tankless spectator. The bytes are raw: these only capture and expose them,
 * and the caller feeds them to the decoder.
 *
 * One forward record handed back by clientSimSpectatorPopRecord: the server's
 * 9-byte transport header is already stripped. payload is owned by the caller
 * (free it) and is NULL when payloadLen is 0. */
typedef struct {
    bool      isKeyframe;
    uint32_t  gameTick;
    uint32_t  segment;
    uint8_t  *payload;     /* caller-owned; NULL when payloadLen == 0 */
    uint32_t  payloadLen;
} ClientSpectatorRecord;

/* True once the seed blob has been fully received. */
bool     clientSimSpectatorSeedReady(const ClientSim *cs);
/* Hand the seed blob to the caller, transferring ownership (*outBlob must be
 * freed). Returns false (outputs untouched) if no seed is ready; the feed no
 * longer holds the seed after a successful take. */
bool     clientSimSpectatorTakeSeed(ClientSim *cs, uint8_t **outBlob,
                                    uint32_t *outLen);
/* Number of forward records currently queued. */
uint32_t clientSimSpectatorRecordCount(const ClientSim *cs);
/* Pop the oldest queued forward record into *out (ownership of out->payload
 * passes to the caller). Returns false (out untouched) when the queue is empty. */
bool     clientSimSpectatorPopRecord(ClientSim *cs, ClientSpectatorRecord *out);
/* Latest cold-start countdown the server sent while the delayed ring fills.
 * Returns true and writes *outRemaining (remaining game ticks, ~50/sec) once a
 * countdown has been received; false (untouched) before the first one. */
bool     clientSimSpectatorCountdown(const ClientSim *cs, uint32_t *outRemaining);

/* True while a tankless spectator is in live-lobby mode (fed the live lobby
 * control bus); false once it has been cut to the delayed ring feed. Mirrored
 * one-way from the transport's specLiveLobby. Stays false for a non-spectator
 * sim. The spectator session host reads this to alternate the read-only lobby
 * and the delayed game view. */
bool     clientSimSpectatorIsLiveLobby(const ClientSim *cs);

/* Map upload progress reflection. status: 0=idle, 1=announce sent,
 * 2=ack received (chunks in flight), 3=done, 4=rejected. */
uint8_t     clientSimGetLobbyMapUploadStatus(const ClientSim *cs);
uint8_t     clientSimGetLobbyMapUploadRejectCode(const ClientSim *cs);
/* The directory this computer copies its Workshop items to. A map picked
   from it is offered to the server as "Workshop/<name>" before it is
   uploaded. "" or NULL clears it. */
void        clientSimSetWorkshopMapDir(ClientSim *cs, const char *dir);
const char *clientSimGetLobbyMapUploadFinalPath(const ClientSim *cs);
/* Which kind of upload the status, reject-code, final-path and
 * progress-percent accessors above describe: UPLOAD_KIND_MAP or
 * UPLOAD_KIND_SCRIPT (upload_policy.h), set when an upload starts.
 * UPLOAD_KIND_MAP for NULL and before any upload. */
uint8_t     clientSimGetLobbyUploadKind(const ClientSim *cs);
/* Why the server refused a script upload, one of SCRIPT_REFUSE_*
 * (upload_policy.h), and the two numbers the reason carries: which 0 is the
 * first (a line, or the api the script asks for) and 1 the second (the api
 * the server runs). SCRIPT_REFUSE_NONE and 0 for NULL, for a map, while an
 * upload runs and after one the server took. */
uint8_t     clientSimGetLobbyScriptRefuseReason(const ClientSim *cs);
int32_t     clientSimGetLobbyScriptRefuseNumber(const ClientSim *cs, int which);
/* True (and clears the flag) if the server NACK'd a USE_LOCAL request
 * since the last call — drives the BEGIN/CHUNK fallback inside the
 * UDP transport's upload pump. No frontend caller. */
bool        clientSimConsumeUseLocalFallback(ClientSim *cs);

/* Winbolo.net preview reflection. status: 0=idle, 1=in-flight,
 * 2=ok, 3=error. errMsg is server-supplied when status == 3. */
uint8_t     clientSimGetLobbyWbnPreviewStatus(const ClientSim *cs);
const char *clientSimGetLobbyWbnPreviewErrMsg(const ClientSim *cs);
void        clientSimSetLobbyWbnPreviewStatus(ClientSim *cs, uint8_t status);
void        clientSimSetLobbyWbnPreviewErrMsg(ClientSim *cs, const char *msg);

/* Last reject from server (toast pair). Both 0 = no pending message.
 * clientSimClearLobbyLastReject clears both fields atomically after
 * the toast has been rendered. */
uint8_t clientSimGetLobbyLastRejectPacket(const ClientSim *cs);
uint8_t clientSimGetLobbyLastRejectReason(const ClientSim *cs);
void    clientSimClearLobbyLastReject(ClientSim *cs);

/* View control — mutates viewport/cursor state by composing the
 * underlying viewport ops with ClientSim's tank/scroll/gameSim. */
void         clientSimTankView(ClientSim *cs);
void         clientSimSetCursorPos(ClientSim *cs, BYTE posX, BYTE posY);
bool         clientSimGetCursorPos(ClientSim *cs, BYTE *posX, BYTE *posY);
/* Enter an item view, or cycle to the next item once in it, with horz and
 * vert both 0; step to the nearest item in that direction otherwise.
 * Cycling wraps around the items; it drops back to the tank view only when
 * there is nothing of that kind left to watch.
 * clientSimStepView steps within whichever item view is current and does
 * nothing in the tank view.
 * Pill and base selection is made here on the client, which holds every pill
 * and base position from the map. Which ally to watch is the server's answer
 * to a request, so clientSimAllyView — and clientSimStepView while in an ally
 * view — sends one, and the view changes when the answer arrives. */
void         clientSimPillView(ClientSim *cs, int horz, int vert);
void         clientSimBaseView(ClientSim *cs, int horz, int vert);
void         clientSimAllyView(ClientSim *cs, int horz, int vert);
void         clientSimStepView(ClientSim *cs, int horz, int vert);
/* Report the current view to the server (CMD_VIEW_STATE) when it has changed
 * since the last report, and an unchanged item view again once a second, so
 * a view the server has dropped is taken up again. Called once per display
 * tick.
 * clientSimResetViewStateReport forgets what was last reported, so the next
 * tick sends again — used where the client resets its view for a new round or
 * a freshly installed map. */
void         clientSimSyncViewState(ClientSim *cs);
void         clientSimResetViewStateReport(ClientSim *cs);
void         clientSimRecalc(ClientSim *cs);
/* Refill the back buffer. sight is the mask of squares the player cannot see
 * into, worked out by the caller and NULL for a view nothing blocks sight in;
 * struct ViewSight is declared in the viewport's own header, so a caller that
 * has no use for it never needs the definition. */
struct ViewSight;
void         clientSimUpdateView(ClientSim *cs, updateType value,
                                 const struct ViewSight *sight);
void         clientSimPanX(ClientSim *cs, int dxTiles);
void         clientSimPanY(ClientSim *cs, int dyTiles);
bool         clientSimTankIsDead(ClientSim *cs);
bool         clientSimTankScroll(ClientSim *cs);
void         clientSimCenterTank(ClientSim *cs);
void         clientSimSetAutoScroll(ClientSim *cs, bool isAuto);
void         clientSimSetAutoScrollOverride(ClientSim *cs, bool value);
/* While suspended the window is not moved to follow the tank by any scroll
   mechanism: a view that places the window itself (the 3D view) is the only
   thing moving it. Ending the suspension puts the manual hold back as it was
   when it began and drops any slide or look towards a threat under way. */
void         clientSimSetScrollSuspended(ClientSim *cs, bool suspended);
/* Scroll-method selector. Values match ScrollMechanism (0 = winbolo v1 manual,
   1 = winbolo v1 autoscroll, 2 = enhanced, 3 = andrew enhanced). Exposed as
   int so GUI callers needn't include the internal scroll header. Process-global. */
int          clientSimGetScrollMechanism(void);
void         clientSimSetScrollMechanism(int mech);

/* Whether the overview window in force (clientSimGetOverviewWindow) places the
   block of live squares from the classic view, as against centring it on the
   tank. It is the one thing a GUI caller has to know about the two windows
   apart from their names: with the block on the classic view the scroll keys
   are what drags it, so they go back to the classic scroll, and with the block
   on the tank they move nothing and the map overview pans its own camera with
   them instead. False for a NULL sim. */
bool         clientSimOverviewWindowFollowsView(const ClientSim *cs);

/* The centre of the block of live squares round the player's own tank, in map
   squares and including the sub-square part, for a camera that has to follow
   the block rather than the tank. That is the classic view's own centre, under
   the window placed from that view. False — leaving the outputs alone — under
   the window whose block is centred on the tank, where the tank position is
   what to follow, and whenever there is no live tank view to read that centre
   from. */
bool         clientSimGetOverviewWindowCentreF(const ClientSim *cs, float *outX,
                                               float *outY);

/* My-tank helpers for clients that need the local tank's current map
 * tile (e.g. gamepad build cursor).  Return false when the local tank
 * is destroyed / not yet spawned.
 *
 * clientSimGetMyTankMapPos also returns false while the tank is dead and
 * waiting to respawn: the underlying read gives the map origin then rather
 * than anywhere the tank is. It leaves *mapX / *mapY alone when it fails, so
 * a caller keeps whatever fallback it seeded them with. */
bool         clientSimGetMyTankMapPos(ClientSim *cs, BYTE *mapX, BYTE *mapY);

/* The same position at sub-square precision: map squares with the fraction
 * giving where inside the square the tank sits. Same false cases as the
 * BYTE version; the map overview's follow camera glides on this where the
 * whole-square read would step a square at a time. */
bool         clientSimGetMyTankMapPosF(ClientSim *cs, float *mapX, float *mapY);
/* The local player's builder while it is out of the tank, on foot or under
   its parachute, in map squares and fractions of one. False, with nothing
   written, while it is in the tank or there is none. */
bool         clientSimGetMyLgmMapPosF(ClientSim *cs, float *mapX, float *mapY);

/* Where inside its square the local tank is standing, in world units across
 * the square - the fraction the F version returns, as the whole number it is
 * really kept as. Same false cases as the other two, and it leaves *subX /
 * *subY alone when it fails, so a caller keeps whatever it seeded them with.
 * Line of sight wants this: which corner of a wall the player can see round
 * turns on where in the square they are, not just on which square it is. */
bool         clientSimGetMyTankSubPos(ClientSim *cs, BYTE *subX, BYTE *subY);
bool         clientSimGetGunsightTile(ClientSim *cs, BYTE *mapX, BYTE *mapY);

/* The gunsight's map square and the pixel offset inside it, for a caller that
   draws the crosshair itself. False, with nothing written, when there is no
   tank, when the tank is dead and waiting to respawn, or when the player has
   the sight hidden — the Show Gunsight preference and auto-hide drive the same
   flag. Unlike clientSimGetGunsightTile this never reports the map origin for a
   dead tank. */
bool         clientSimGetGunsightPos(ClientSim *cs, BYTE *mapX, BYTE *mapY,
                                     BYTE *pixelX, BYTE *pixelY);

/* Where the local tank's shell would land, as clientSimGetGunsightPos reports
   it but whether or not the player has the sight hidden: the far end of the
   line of fire, for a caller that keeps its marks off that line. False, with
   nothing written, when there is no tank or it is dead and waiting to
   respawn. */
bool         clientSimGetShotEnd(ClientSim *cs, BYTE *mapX, BYTE *mapY,
                                 BYTE *pixelX, BYTE *pixelY);

/* False when the local player has no tank, or has one that is dead and
   waiting to respawn. The overview uses this to stop a dead tank's position
   revealing map or dragging the camera. */
bool         clientSimIsMyTankAlive(const ClientSim *cs);

/* Fill the three per-frame entity lists over the whole map, for a caller that
   does its own visibility filtering. The caller creates and destroys the
   lists. Positions come back as absolute map squares, since the rect starts
   at 0,0. */
void clientSimPrepareOverviewEntities(ClientSim *cs, screenTanks *tks,
                                      screenLgm *lgms, screenBullets *sb);

/* Everything the map overview's render reads from the sim, as plain data.
   The host fills it with the client mutex held and draws from it after the
   mutex is released, so the render's own time — most of it SDL flushing at
   each render-target switch — is no longer spent inside the lock that a hosted
   server's timer thread waits on.

   The memory is copied only when the sim's generation counter has moved since
   the last fill; the entity lists are rebuilt on every fill and have already
   been through the live-square filter, so they hold exactly what is drawn.
   Filled from a NULL sim, it reads as no map, nothing alive and no item view.
   The handle is the host's to create and destroy. */
typedef struct OverviewSnapshot OverviewSnapshot;

/* One pill or base and the number the views draw on it, at its absolute map
   square. The snapshot lists every one the sim has; whether a square shows
   its number is the render's decision, made against the memory's tile for
   that square alone. Whether the square is live is not asked. */
typedef struct OverviewItemLabel {
  BYTE mapX;
  BYTE mapY;
  BYTE number;   /* the value drawn, already decremented as the views do */
  bool isBase;
  bool dead;     /* a base someone holds whose armour is down to the level
                    it can be taken at: the cross the base status shows.
                    False for a pillbox and for a base nobody holds */
} OverviewItemLabel;

OverviewSnapshot *overviewSnapshotCreate(void);
void              overviewSnapshotDestroy(OverviewSnapshot *s);

/* Fill from the live sim. Call with the client mutex held; render from the
   result with it released. */
void clientSimFillOverviewSnapshot(ClientSim *cs, OverviewSnapshot *s);

/* Readers for the render. Each takes a NULL snapshot as nothing to draw. */
const OverviewMap   *overviewSnapshotMap(const OverviewSnapshot *s);
/* The ground heights as they stood when the map copy above was taken:
   MAP_ARRAY_SIZE x MAP_ARRAY_SIZE bytes in MAP_HEIGHT_PER_WALL units, indexed
   the way OverviewMap.tile is, heights[(x * MAP_ARRAY_SIZE) + y]. NULL when
   the map is flat, and for a NULL snapshot or one filled from no sim, so a
   drawer can skip its height work on one test. The whole map's heights are
   here whatever the player has seen: they come with the map file, as the
   terrain the memory is seeded from does. */
const uint8_t       *overviewSnapshotHeights(const OverviewSnapshot *s);
/* The height_step_block rule as it stood at the same fill: the tallest step
   a tank can cross, 0 with the rule off or for a NULL snapshot. */
int                  overviewSnapshotHeightStepBlock(const OverviewSnapshot *s);
const screenTanks   *overviewSnapshotTanks(const OverviewSnapshot *s);
const screenLgm     *overviewSnapshotLgms(const OverviewSnapshot *s);
const screenBullets *overviewSnapshotBullets(const OverviewSnapshot *s);
/* Whether the local player's own tank survived the filter — the reticle is
   drawn only when the tank sprite was. */
bool    overviewSnapshotSelfDrawn(const OverviewSnapshot *s);
BYTE    overviewSnapshotMyPlayerNum(const OverviewSnapshot *s);
/* The local tank, on the same terms as clientSimIsMyTankAlive and
   clientSimGetMyTankMapPosF: dead and waiting to respawn reads as not alive,
   and the position is written only for a living tank. */
bool    overviewSnapshotTankAlive(const OverviewSnapshot *s);
bool    overviewSnapshotTankPos(const OverviewSnapshot *s, float *mapX,
                                float *mapY);
bool    overviewSnapshotBlackout(const OverviewSnapshot *s);
/* The player's own fireball while it flies after their tank has died: its
   middle in squares, as exact as the sim has it. False, with nothing
   written, while there is none. Its entry is in overviewSnapshotBullets
   even where the square it is on is not live. */
bool    overviewSnapshotOwnFireball(const OverviewSnapshot *s, float *mapX,
                                    float *mapY);
/* The gunsight as clientSimGetGunsightPos reported it: false, with nothing
   written, when it declined. */
bool    overviewSnapshotGunsight(const OverviewSnapshot *s, BYTE *mapX,
                                 BYTE *mapY, BYTE *pixelX, BYTE *pixelY);
bool    overviewSnapshotInItemView(const OverviewSnapshot *s);
uint8_t overviewSnapshotViewKind(const OverviewSnapshot *s);
BYTE    overviewSnapshotViewTarget(const OverviewSnapshot *s);
/* The square an item view watches — clientSimGetPillViewX / Y at fill time. */
void    overviewSnapshotItemViewSquare(const OverviewSnapshot *s, int *mapX,
                                       int *mapY);
/* The centre of the live block as clientSimGetOverviewWindowCentreF reported
   it, at sub-square precision: false, with nothing written, where it declined
   — the window that centres its block on the tank, and no live view to read a
   centre from. A camera that follows the block falls back to the tank there. */
bool    overviewSnapshotWindowCentre(const OverviewSnapshot *s, float *mapX,
                                     float *mapY);
/* Every pill and base at its square, with the number the classic view puts
   on it: the first the sim lists at that square, counted from 0. */
int                      overviewSnapshotItemLabelCount(const OverviewSnapshot *s);
const OverviewItemLabel *overviewSnapshotItemLabels(const OverviewSnapshot *s);

/* The smart pings the overview draws on the ground, oldest first — the same
   list clientSimGetPings hands the classic view, taken at fill time so the
   render half never reads the ring the network thread writes. Always a valid
   pointer for a non-NULL snapshot; the count is what matters. */
const ClientPing *overviewSnapshotPings(const OverviewSnapshot *s);
int               overviewSnapshotPingCount(const OverviewSnapshot *s);

/* The scenario's map markers, by id, SCN_MARKERS_MAX of them. Never NULL for
 * a snapshot that exists; a marker nothing has set, or one a scenario
 * cleared, reads back with active false. Taken with the rest of the frame's
 * reads, so the overview's render half never touches the live store the
 * control events write. */
const ClientScnMarker *overviewSnapshotScnMarkers(const OverviewSnapshot *s);

void         clientSimShowMessages(ClientSim *cs, BYTE msgType, bool isShown);
void         clientSimNetStatusMessage(ClientSim *cs, char *messageStr);
/* Puts a line on this client's own message line as the assistant's, under
 * the heading top (a repeat of the last heading shows none), shown or hidden
 * with the assistant's messages. Nothing is sent to the server. Both strings
 * are copied; a longer one is cut at 255 bytes. */
void         clientSimAssistantMessage(ClientSim *cs, const char *top,
                                       const char *bottom);
/* A newswire line from this program itself (top line "WinBolo"). */
void         clientSimNewswireText(ClientSim *cs, const char *text);

/* Submits a build request for the local LGM through InputPacket,
 * gated on tank armour and net status. */
void         clientSimManMove(ClientSim *cs, buildSelect buildS);

/* Same as clientSimManMove but takes absolute map coords directly,
 * bypassing the mouse/touch cursor + xOffset flow. Used by the
 * gamepad build cursor which already tracks the absolute target tile. */
void         clientSimManMoveToMap(ClientSim *cs, BYTE mapX, BYTE mapY, buildSelect buildS);

/* Cycle the current build selection by `delta` (positive or negative)
 * through the standard order: Trees -> Road -> Building -> Pillbox -> Mine. */
void         clientSimCycleBuildSelect(ClientSim *cs, int delta);

/* True for a seat the roster holds with nobody on the field. Such a seat
 * keeps its players-table identity, so the table still reads it as a live
 * player; what it does not have is a tank. playerNum is 0-based here, as
 * the players table and the lobby mirror both are. False when cs is NULL,
 * when the slot is out of range, and for every seat that is on the field. */
bool         clientSimSlotIsUnfielded(const ClientSim *cs, BYTE playerNum);

/* Whether the screen tank list gives other tanks their full interpolated
 * world position (square, pixel and world offset all from it) instead of
 * the game pixel the players list stores. The front end turns it on for
 * the Smooth animation mode, so other tanks glide the way the own tank
 * does. Off by default; the players list, which brains read, is the same
 * either way. The getter answers false when cs is NULL. */
void         clientSimSetFineTankPositions(ClientSim *cs, bool on);
bool         clientSimGetFineTankPositions(const ClientSim *cs);

/* Alliance accessors. playerNum is 1-based (legacy screen-facade
 * convention); the function converts to 0-based internally. */
tankAlliance clientSimGetTankAlliance(ClientSim *cs, BYTE playerNum);
pillAlliance clientSimGetPillAlliance(ClientSim *cs, BYTE pillNum);
baseAlliance clientSimGetBaseAlliance(ClientSim *cs, BYTE baseNum);

/* Map-position lookups for the frontend label/click overlays.
 * mx/my are screen-relative; the accessors fold in viewport offsets. */
BYTE         clientSimGetPillNumPos(ClientSim *cs, BYTE mx, BYTE my);
BYTE         clientSimGetBaseNumPos(ClientSim *cs, BYTE mx, BYTE my);

/* --- Live-sim map / pill / base / start readers ---
 * Wrap direct access to the running sim's map / pillboxes / bases /
 * starts so consumers don't need bolo_map.h / pillbox.h / bases.h /
 * starts.h. Distinct from clientSimGetLobbyPillCount and friends
 * (those are pre-load lobby snapshots from the server's map-info
 * broadcast); these report counts and per-position state from the
 * live ClientSim. */
BYTE         clientSimGetMapTerrain(const ClientSim *cs, BYTE x, BYTE y);

/* --- Ground heights ---
 * One byte a square, in MAP_HEIGHT_PER_WALL units (types.h): 8 is the height
 * of one wall, 0 the flat ground of a map with no heights. A tank has no
 * height of its own; it stands at the height of the square under it.
 *
 * Every whole-array reader here uses one layout, the one OverviewMap.tile
 * has: heights[(x * MAP_ARRAY_SIZE) + y] is the square at (x, y).
 *
 * clientSimGetMapHeight       - one square; 0 for a NULL sim.
 * clientSimMapHasHeights      - whether any square is above 0. Walks the
 *                               array; ask once per map, not per frame.
 * clientSimGetMapHeights      - the sim's own array, CLIENT_SIM_HEIGHT_BYTES
 *                               long. Valid only while the caller holds the
 *                               client mutex; NULL for a NULL sim or one with
 *                               no map.
 * clientSimCopyMapHeights     - the same bytes copied into out, for a caller
 *                               that draws with the mutex released. False,
 *                               copying nothing, for a NULL sim or out, or a
 *                               cap under CLIENT_SIM_HEIGHT_BYTES.
 * A 3D view that already holds an OverviewSnapshot reads
 * overviewSnapshotHeights instead and needs none of these. */
#define CLIENT_SIM_HEIGHT_BYTES (MAP_ARRAY_SIZE * MAP_ARRAY_SIZE)
BYTE           clientSimGetMapHeight(const ClientSim *cs, BYTE x, BYTE y);
bool           clientSimMapHasHeights(const ClientSim *cs);
const uint8_t *clientSimGetMapHeights(const ClientSim *cs);
bool           clientSimCopyMapHeights(const ClientSim *cs, uint8_t *out,
                                       size_t cap);
/* The two height rules this client's game is running on: the percent of
 * speed a unit of climb costs, and the tallest step a tank can cross. 0 for
 * either is the rule off, and what a NULL sim answers. */
int            clientSimGetHeightSlopeSpeed(const ClientSim *cs);
int            clientSimGetHeightStepBlock(const ClientSim *cs);
/* Whether the height_sight rule is on in this client's game. */
bool           clientSimGetHeightSight(const ClientSim *cs);
bool         clientSimMapIsMine(const ClientSim *cs, BYTE x, BYTE y);
bool         clientSimPillExistsAt(const ClientSim *cs, BYTE x, BYTE y);
BYTE         clientSimPillGetScreenHealthAt(ClientSim *cs, BYTE x, BYTE y);
bool         clientSimBaseExistsAt(const ClientSim *cs, BYTE x, BYTE y);
baseAlliance clientSimBaseGetAllianceAt(ClientSim *cs, BYTE x, BYTE y);
bool         clientSimBaseAmOwnerAt(ClientSim *cs, BYTE player, BYTE x, BYTE y);

BYTE         clientSimGetPillCount(const ClientSim *cs);
BYTE         clientSimGetBaseCount(const ClientSim *cs);
BYTE         clientSimGetStartCount(const ClientSim *cs);

/* The counts above are slot counts. The pill and base readers below return
 * false for a number out of range and for a slot whose item is not on the
 * map. */
bool         clientSimGetPill(ClientSim *cs, BYTE i,
                              BYTE *x, BYTE *y, BYTE *owner, BYTE *armour,
                              bool *inTank);
bool         clientSimGetBase(ClientSim *cs, BYTE i,
                              BYTE *x, BYTE *y, BYTE *owner);
bool         clientSimGetBaseStats(ClientSim *cs, BYTE i,
                                   BYTE *shells, BYTE *mines, BYTE *armour);
/* The base whose stock the status panel's base bars show: the nearest
   neutral or allied base nearer the player's own tank than the
   base_status_range rule allows. 0 when no base is that near or there is no
   tank. */
BYTE         clientSimGetStatusBase(ClientSim *cs);
bool         clientSimGetStart(ClientSim *cs, BYTE i,
                               BYTE *x, BYTE *y, BYTE *dir);

/* Local tank stat accessors. */
void         clientSimGetTankStats(ClientSim *cs, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount, BYTE *treesAmount);
/* What a full tank holds on this sim: the four caps the stats above are
   drawn against. A scenario can change any of them, so a bar that divides
   by a literal 40 draws the wrong length the moment one does. This is the
   frontend's only route to the rules — src/gui/ cannot see the sim. */
void         clientSimGetTankFullStats(ClientSim *cs, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount, BYTE *treesAmount);

/* Whether this sim is running the classic game's numbers, every rule of
   them, and which rule is the first that is not.
   clientSimRulesFirstDifference answers with the index the scenario surface
   names a rule by, or -1 when the whole table is classic.

   Asked by code whose own numbers describe the classic game and which has
   nothing sensible to do on a sim running anything else — the observation
   writers, whose normalisation is a fixed scale a model was trained
   against. This is their only route to the question: the table itself is
   internal, and a caller outside src/bolo/ can reach the brain's view of it,
   which carries part of the table and would call a sim classic on the
   strength of the part it can see. */
bool         clientSimRulesAreClassic(ClientSim *cs);
int          clientSimRulesFirstDifference(ClientSim *cs);
/* What a full base holds on this sim: the three caps the base status bars
   are drawn against, reached the same way and for the same reason as the
   tank's caps above. */
void         clientSimGetBaseFullStats(ClientSim *cs, BYTE *shellsAmount, BYTE *minesAmount, BYTE *armourAmount);
void         clientSimGetKillsDeaths(ClientSim *cs, int *kills, int *deaths);

/*********************************************************
 *NAME:          clientSaveMap
 *PURPOSE:
 * Saves the map. Returns whether the operation was
 * successful or not.
 *
 *ARGUMENTS:
 *  fileName - path and filename to save
 *********************************************************/
bool clientSaveMap(ClientSim *cs, char *fileName);

/* Notifies the local LGM and player table that the server connection
 * has been lost; called by the frontend when a UDP shutdown is seen. */
void         clientSimConnectionLost(ClientSim *cs);

#endif /* CLIENT_SIM_H */
