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
 *Name:          Client Command
 *Filename:      client_command.h
 *Purpose:
 *  Tagged-union request a client submits to a server
 *  simulation. Single in-memory shape for both transports:
 *  UDP clients encode it on the wire, local/SP-host clients
 *  hand it directly to serverSimApplyCommand. One variant
 *  per command, keyed by ClientCommandType.
 *********************************************************/

#ifndef CLIENT_COMMAND_H
#define CLIENT_COMMAND_H

#include <stdbool.h>
#include <stdint.h>

#include "wire_limits.h"  /* PACKET_MAX_PLAYER_NAME */
#include "input_packet.h" /* BOT_ORDER_ROUTE_MAX */
#include "round_stats.h"  /* ROUND_STATS_LOGKEY_LEN — CmdRatingPosted key */

#ifndef LOBBY_TEAM_NAME_LEN
#define LOBBY_TEAM_NAME_LEN 32
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CMD_NONE = 0,
    CMD_TEAM_SET,
    CMD_READY,
    CMD_LOBBY_BOT_CONFIG,
    CMD_LOBBY_TEAM_META,
    CMD_LOBBY_TEAM_CLEAR,
    CMD_LOBBY_SETTING,
    CMD_CHAT,
    CMD_ALLIANCE_REQUEST,
    CMD_ALLIANCE_ACCEPT,
    CMD_ALLIANCE_LEAVE,
    CMD_GAME_VOTE_TOGGLE,
    CMD_LOBBY_REMOVE_BOT,
    CMD_LOBBY_SET_BOT_BRAIN,
    CMD_LOBBY_OPEN_HOST,
    CMD_MAP_SKIP_VOTE,
    CMD_NAME_CHANGE,
    CMD_LOCK_TOGGLE,
    CMD_LOBBY_ADD_BOT,
    CMD_LOBBY_SET_MAP,
    CMD_LOBBY_PREVIEW_CANCEL,
    CMD_LOBBY_PREVIEW_COMMIT,
    CMD_LOBBY_PREVIEW_RANDOM,
    CMD_LOBBY_KICK,
    CMD_LOBBY_TRANSFER_HOST,
    CMD_LOBBY_SET_PASSWORD,
    CMD_BALANCE_REQUEST,
    CMD_BALANCE_APPLY,
    CMD_BALANCE_DISMISS,
    CMD_WBN_REAUTH,
    CMD_LOBBY_CLAIM_START,
    CMD_RATING_POSTED,
    CMD_VIEW_STATE,
    CMD_VIEW_CYCLE,
    CMD_PLAYER_MUTE,
    CMD_VOICE_STATE,
    CMD_PING,
    CMD_PLAYER_PING_MUTE,
    CMD_LOBBY_RELOAD_SCENARIO,
    CMD_SET_SCRIPT_LIST,
    CMD_SET_SCRIPT_SETTING,
    /* PACKET_PAUSE_SET. A manual pause on or off. The server refuses it
     * from every player at present; a server pauses from its console or
     * its own -cmd-stdin. */
    CMD_PAUSE_SET,
    /* PACKET_PLAYER_PAUSE. A human player asking to pause the whole game,
     * or to resume it, under the Pauses per player rules
     * (serverSimPlayerPause). */
    CMD_PLAYER_PAUSE,
    /* Bot Host bot connections only; the server refuses both from any other
     * connection. */
    CMD_BOT_TEAM_MSG,
    CMD_BOT_STATS,
    /* A bot's report on a person's order. Bots only: the server refuses it
     * from a seat no bot sits in. */
    CMD_BOT_ORDER_STATUS
} ClientCommandType;

/* Reject codes returned by serverSimApplyCommand. The dispatcher
 * surfaces these to the originating client via CTRL_COMMAND_REJECTED.
 * Codes 1-7 are intentionally aligned 1:1 with the existing
 * LOBBY_REJECT_* constants in src/bolo/internal/netpacks.h so the
 * UDP server's map-upload arms can reuse the same numeric values. */
typedef enum {
    CMD_OK = 0,
    CMD_REJECT_NOT_HOST,
    CMD_REJECT_LOCKED,
    CMD_REJECT_INVALID,
    CMD_REJECT_UPLOAD_BUSY,
    CMD_REJECT_UPLOAD_DISABLED,
    CMD_REJECT_UPLOAD_LIMIT_HIT,
    CMD_REJECT_COOLDOWN,
    CMD_REJECT_BAD_STATE,
    /* NameChange-specific reject codes. Surfaced to the originating
     * client via CTRL_COMMAND_REJECTED.reasonCode; the lobby toast
     * (lobbyRenderRejectToast in imgui_lobby.cpp) maps each onto a
     * STR_NAME_INVALID_* / STR_DLGSETNAME_INUSE_ERR lang string. */
    CMD_REJECT_NAME_EMPTY,
    CMD_REJECT_NAME_RESERVED_PREFIX,
    CMD_REJECT_NAME_RESERVED_SUFFIX,
    CMD_REJECT_NAME_MIXED_SCRIPTS,
    CMD_REJECT_NAME_INVALID,
    CMD_REJECT_NAME_TAKEN,
    /* Lobby add-bot refused because the game bot limit is already
     * reached, or the CPU speed test is still running. Surfaced to the host via the reject toast as a
     * dedicated "bot limit reached" line rather than the generic
     * CMD_REJECT_INVALID. */
    CMD_REJECT_BOT_LIMIT,
    /* A lobby setting the map's scenario fixes: the game type, ranked,
     * and the AI policy that would take every bot off the roster. The
     * toast says the scenario decides it rather than the generic
     * "invalid", which tells a host nothing about a setting that was
     * theirs a map ago. Appended: the values ride the wire. */
    CMD_REJECT_SCENARIO,
    /* A lobby Add Bot, or a lobby team move, onto a team the map's
     * scenario does not allow: a new team while the scenario's policy says
     * no extra teams. A refused Add Bot is refused whole, so no bot is made
     * and no seat is taken; a refused move leaves the seat where it was.
     * Appended like
     * the one above. A client older than this value has no line for it
     * and its toast shows the generic "rejected" line. */
    CMD_REJECT_SCENARIO_TEAM,
    /* A lower slot override of a Bot Host row, below its slot floor: the
     * place runs more bots than the new value and the other places have no
     * room for the extra ones (botHostSlotFloorRefuses). Appended like the
     * two above; an older client shows the generic "rejected" line. */
    CMD_REJECT_SLOT_FLOOR,
    /* A lobby Add Bot on a server started with -bothostsonly when no Bot
     * Host has room for another bot: the server runs no bot itself.
     * Appended like the ones above; an older client shows the generic
     * "rejected" line. */
    CMD_REJECT_NO_BOT_HOST
} CmdResult;

/* CMD_TEAM_SET — set the team number for a lobby slot. Sender must
 * be moving its own slot, or be host/admin/openHost to move another
 * slot. Both fields validated against MAX_TANKS. */
typedef struct {
    uint8_t slot;
    uint8_t team;
} CmdTeamSet;

/* CMD_LOBBY_CLAIM_START — set a slot's reserved start. targetSlot ==
 * senderSlot is a self-claim (target start must be free and one the
 * sender's team side accepts, or a sentinel below); targetSlot != senderSlot
 * is host-only (lobbyClientMayEdit) and swaps when the target start is
 * occupied. startIdx is 1-based; 0xFF releases the slot's start and leaves
 * it empty until the next lobby event moves reservations, while
 * START_CLAIM_TEAM_SIDE releases it and picks a fresh start on the slot's
 * team side at once (0xFF when the side is full). */
#define START_CLAIM_TEAM_SIDE 0xFE
typedef struct {
    uint8_t targetSlot;
    uint8_t startIdx;
} CmdLobbyClaimStart;

/* CMD_READY — toggle ready state for the sender's slot. The wire
 * carries a playerNum byte for backward compatibility but the
 * server uses senderSlot per the attribution contract. */
typedef struct {
    bool ready;
} CmdReady;

/* CMD_LOBBY_BOT_CONFIG — update mode/difficulty/personality (+ optional
 * rename) for a bot slot. nameLen == 0 means "keep current name".
 * mode indexes the brain's own mode list (brain_list.h) and difficulty
 * indexes that mode's level list.
 * Bot-config validation runs against the connected-player table
 * via transportUdpServerGetPlayerName; the stub for non-server
 * binaries returns NULL (no collision) on every slot. */
typedef struct {
    uint8_t slot;
    uint8_t difficulty;
    uint8_t personality;
    uint8_t mode;
    uint8_t nameLen;
    char    name[PACKET_MAX_PLAYER_NAME];
} CmdLobbyBotConfig;

/* CMD_LOBBY_TEAM_META — set color, naming pool, start side, and
 * optional name for a team. nameLen == 0 means "no name set". teamId is
 * 1..MAX_TANKS-1 (team 0 is unassigned). */
typedef struct {
    uint8_t teamId;
    uint8_t color;
    uint8_t namingPool;
    uint8_t startSide;   /* START_SIDE_* (start_sides.h) */
    uint8_t nameLen;
    char    name[LOBBY_TEAM_NAME_LEN];
} CmdLobbyTeamMeta;

/* CMD_LOBBY_TEAM_CLEAR — drop a team's metadata back to defaults. */
typedef struct {
    uint8_t teamId;
} CmdLobbyTeamClear;

/* CMD_LOBBY_SETTING — set one of the LST_* settings. valueLen is
 * the actual payload length (max 32). */
typedef struct {
    uint8_t settingType;
    uint8_t valueLen;
    uint8_t value[32];
} CmdLobbySetting;

/* CMD_CHAT — broadcast or directed chat. destPlayer == 0xFF means
 * "all players"; any other value targets a specific slot. body is
 * not NUL-terminated; bodyLen counts the used prefix. */
typedef struct {
    uint8_t  destPlayer;
    uint16_t bodyLen;
    char     body[PACKET_MAX_CHAT_MESSAGE];
} CmdChat;

/* Team-addressed chat. destPlayer carries the target team in a bounded
 * range above the slot/sentinel space: CHAT_DEST_TEAM_BASE + teamNumber,
 * team 1..16 -> 0x81..0x90. Use the bounded predicate, NOT (d & 0x80) —
 * 0x80 aliases the 0xFF broadcast sentinel and would swallow broadcast
 * chat. Every routing site checks 0xFF (broadcast) first, then
 * CHAT_DEST_IS_TEAM, then slot unicast. */
#define CHAT_DEST_BROADCAST  0xFF   /* everybody, the sentinel above */
#define CHAT_DEST_TEAM_BASE 0x80
#define CHAT_DEST_IS_TEAM(d) ((d) >= 0x81 && (d) <= 0x90)
#define CHAT_DEST_TEAM_OF(d) ((uint8_t)((d) - CHAT_DEST_TEAM_BASE))

/* CMD_ALLIANCE_REQUEST — sender wants to ally with toPlayer.
 * Sender is senderSlot (the wire's fromPlayer byte is vestigial). */
typedef struct {
    uint8_t toPlayer;
} CmdAllianceRequest;

/* CMD_ALLIANCE_ACCEPT — sender (the accepter) admits newMember
 * to their alliance. Wire's fromPlayer = accepter is vestigial;
 * sender comes from senderSlot. */
typedef struct {
    uint8_t newMember;
} CmdAllianceAccept;

/* CMD_ALLIANCE_LEAVE — sender leaves their alliance. No payload —
 * the leaver is always senderSlot. */
typedef struct {
    uint8_t _unused;
} CmdAllianceLeave;

/* CMD_GAME_VOTE_TOGGLE — toggle / set a game-time vote (e.g.
 * surrender). kind selects the vote; toggleMode is the per-vote
 * payload semantic (0/1/2 in current usage). */
typedef struct {
    uint8_t kind;
    uint8_t toggleMode;
} CmdGameVoteToggle;

/* CMD_LOBBY_REMOVE_BOT — host-gated removal of a bot from the
 * lobby. slot must reference an active bot. */
typedef struct {
    uint8_t slot;
} CmdLobbyRemoveBot;

/* CMD_LOBBY_SET_BOT_BRAIN — host-gated reassignment of a bot's
 * brain. brainIdx == 0xFF resolves to the CLI-configured default;
 * other values must index into the server's brain catalogue. */
typedef struct {
    uint8_t slot;
    uint8_t brainIdx;
} CmdLobbySetBotBrain;

/* CMD_LOBBY_OPEN_HOST — slot-0 only: toggle the "any connected
 * player may edit lobby state" mode. Gated by LOBBY_LOCK_OPEN_HOST. */
typedef struct {
    bool openHost;
} CmdLobbyOpenHost;

/* CMD_MAP_SKIP_VOTE — no payload; the sender is voting to skip
 * the current map. Gated by LOBBY_LOCK_MAP. */
typedef struct {
    uint8_t _unused;
} CmdMapSkipVote;

typedef struct {
    char newName[PACKET_MAX_PLAYER_NAME];
} CmdNameChange;

typedef struct {
    bool allow;
} CmdLockToggle;

/* CMD_LOBBY_ADD_BOT — host-gated add. teamNumber == 0 → server picks;
 * name empty → "Bot N" fallback. Path byte from the wire is dropped
 * (server uses its own configured brain path). */
typedef struct {
    uint8_t teamNumber;
    uint8_t nameLen;
    char    name[PACKET_MAX_PLAYER_NAME];
} CmdLobbyAddBot;

/* CMD_LOBBY_SET_MAP — host-gated map reload. relPath is relative to
 * data/maps/; the arm rejects absolute paths, Windows drive letters,
 * and ".." segments before calling serverSimReloadMap. */
typedef struct {
    uint8_t relPathLen;
    char    relPath[256];
} CmdLobbySetMap;

/* How many scripts CMD_SET_SCRIPT_LIST carries, and how long each name may
 * be. Both are this header's own copies of numbers that live elsewhere —
 * LOBBY_SCRIPT_LIST_MAX and LOBBY_SCENARIO_FILE_LEN in control_event.h, and
 * SCN_DIR_FILE_LEN in the scenario library — for the reason the lengths in
 * control_event.h are its own: a header on the gui include path cannot reach
 * into another layer to read a number. server_command_dispatch.c is where
 * all of them are held against each other, because it is the translation
 * unit that sees both sides. */
#define CMD_SCRIPT_LIST_MAX      10
#define CMD_SCRIPT_LIST_FILE_LEN 128

/* CMD_SET_SCRIPT_LIST — the host setting the whole ordered list of scripts
 * the lobby will run, number one first and highest priority. Each name is a
 * file in one of the server's scenario directories, not a path; count 0
 * clears the list.
 *
 * The whole list in one command, not a per-index edit. Two admins editing a
 * lobby cannot then race on an index, a move and a remove and a reorder are
 * all one round trip, and the server's state is a straight assignment rather
 * than a splice it has to get right.
 *
 * files[] is a fixed rectangle rather than a packed blob, which is what
 * makes the whole union 1284 bytes instead of 264. That is paid in two
 * places and nowhere else: the UDP client's outbound command queue
 * (OUT_CMD_QUEUE_CAP is 64, so about 65 KB once per connected client) and a
 * bot job's pending commands (BOT_PENDING_CMD_MAX is 6, and one more for an
 * order status, so about 9 KB per bot). A packed blob would save most of that and cost a hidden cap — ten
 * names at the full 127 characters would not fit a buffer sized for the
 * ordinary case, and the refusal would land in the encoder where nobody can
 * see it. The rectangle cannot refuse a list the host can build. */
typedef struct {
    uint8_t count;   /* 0..CMD_SCRIPT_LIST_MAX */
    char    files[CMD_SCRIPT_LIST_MAX][CMD_SCRIPT_LIST_FILE_LEN];
} CmdSetScriptList;

/* How long a setting's id may be, with its terminator. This header's own
 * copy of SCN_SETTING_ID_LEN (scenario_settings.h), held against it in
 * server_command_dispatch.c for the reason CMD_SCRIPT_LIST_FILE_LEN is. */
#define CMD_SCRIPT_SETTING_ID_LEN 32

/* CMD_SET_SCRIPT_SETTING — the host choosing a value for one of a script's
 * own settings. file is the script's file name as the lobby's lists carry
 * it, id is the setting's id. The server checks the value against the
 * declaration it reads for file, falls back to the default for a value the
 * declaration does not allow, and answers with a CTRL_LOBBY_SCRIPT_SETTING.
 *
 * A client sends this only to a server that has sent it a
 * CTRL_LOBBY_SCRIPT_SETTING: an older server cannot decode it, and an
 * undecodable command stalls the sender's command stream. */
typedef struct {
    char    file[CMD_SCRIPT_LIST_FILE_LEN];
    char    id[CMD_SCRIPT_SETTING_ID_LEN];
    int32_t value;
} CmdSetScriptSetting;

/* CMD_PAUSE_SET — a manual pause turned on or off. target is a
 * SimPauseTarget (server_sim.h): 0 = the bots, 1 = the whole game. The
 * server refuses it from every player at present, with CMD_REJECT_NOT_HOST;
 * a server pauses from its console or its own -cmd-stdin. */
typedef struct {
    uint8_t target;
    bool    paused;
} CmdPauseSet;

/* CMD_PLAYER_PAUSE — a player's own pause of the whole game. paused true
 * asks to pause the game, false asks to resume it. The server checks the
 * Pauses per player setting, the sender's count, the time limits and the
 * game state (serverSimPlayerPause in server_sim.h). */
typedef struct {
    bool paused;
} CmdPlayerPause;

typedef struct {
    uint8_t _unused;
} CmdLobbyPreviewCancel;

/* The lobby host asking the server to read its map's script again. Nothing
 * to carry: which script is the server's own business, and the answer comes
 * back as a line addressed to whoever asked. */
typedef struct {
    uint8_t _unused;
} CmdLobbyReloadScenario;

typedef struct {
    uint8_t _unused;
} CmdLobbyPreviewCommit;

typedef struct {
    uint8_t seedLen;
    char    seed[64];
} CmdLobbyPreviewRandom;

/* CMD_LOBBY_KICK — host-gated. Cannot kick host (slot 0) or self. */
typedef struct {
    uint8_t slot;
} CmdLobbyKick;

/* CMD_LOBBY_TRANSFER_HOST — host-only (openHost does NOT grant this).
 * Hand the host role to another connected human. */
typedef struct {
    uint8_t slot;
} CmdLobbyTransferHost;

/* CMD_LOBBY_SET_PASSWORD — host or admin only (openHost does NOT
 * grant this — would let a connected player lock the host out).
 * pwLen == 0 clears the password. */
typedef struct {
    uint8_t pwLen;
    char    password[64];
} CmdLobbySetPassword;

/* CMD_BALANCE_REQUEST — host-only ranked-server WBN matchmaking
 * request. Spawns a worker thread that calls WBN and writes the
 * proposed teams back into the sim's BalanceProposal. */
typedef struct {
    uint8_t teamSize;
    bool    includeBots;
} CmdBalanceRequest;

/* CMD_BALANCE_APPLY — host-only: accept the pending BalanceProposal
 * and apply the team assignments. */
typedef struct {
    uint8_t _unused;
} CmdBalanceApply;

/* CMD_BALANCE_DISMISS — host-only: discard the pending BalanceProposal. */
typedef struct {
    uint8_t _unused;
} CmdBalanceDismiss;

/* CMD_WBN_REAUTH — sender re-presents their WBN join token to
 * upgrade their connected-player flags after a Steam linkage or
 * supporter-tier change. Token is the same fixed-size wire envelope
 * the join handshake uses (see WBN_JOIN_KEY_WIRE_LEN in
 * internal/transport_udp.h — pinned to 65 here so this public header
 * does not reach into an internal one). */
typedef struct {
    char token[65];
} CmdWbnReauth;

/* CMD_RATING_POSTED — the sender's rating or comment on the finished
 * round's WinBolo.net page has just been accepted. key names the round
 * (the summary's wbnLogKey); the server passes it through untouched so
 * the receiving clients can tell whether the nudge is for the round
 * their own recap is showing. */
typedef struct {
    char key[ROUND_STATS_LOGKEY_LEN];
} CmdRatingPosted;
/* CMD_PLAYER_MUTE — mute or unmute one player for the sending client
 * only. The server stops forwarding that player's voice to the sender;
 * their chat still arrives. Session-scoped: nothing is persisted, and the mask is cleared
 * when the sender's slot is released. */
typedef struct {
    uint8_t targetPlayer;
    uint8_t muted;        /* 0 = unmute, non-zero = mute */
} CmdPlayerMute;

/* CMD_PLAYER_PING_MUTE — mute or unmute one player's smart pings for the
 * sending client only, independent of the voice mute above. The server
 * stops delivering that player's EVENT_PING to the sender. Session-scoped:
 * nothing is persisted, and the mask is cleared when the sender's slot is
 * released. Mirrors CmdPlayerMute so the two read as siblings. */
typedef struct {
    uint8_t targetPlayer;
    uint8_t muted;        /* 0 = unmute, non-zero = mute */
} CmdPlayerPingMute;

/* CMD_VOICE_STATE — the sender's own mic status. Sent when it changes,
 * not per tick. Self-reported and untrusted, like the client hint bits:
 * a client lying about its own mic costs nothing. */
typedef struct {
    uint8_t hasMic;      /* 0/1 — voice enabled and an input device opened */
    uint8_t selfMuted;   /* 0/1 — has a mic but is not transmitting */
} CmdVoiceState;

/* CmdViewState.kind — which kind of thing the sender is looking
 * through. Values are on the wire, so they are fixed. */
typedef enum {
    VIEW_KIND_TANK = 0,
    VIEW_KIND_PILL = 1,
    VIEW_KIND_BASE = 2,
    VIEW_KIND_ALLY = 3
} ViewStateKind;

/* CMD_VIEW_CYCLE.direction — which way the request steps through the
 * watchable items. Values are on the wire, so they are fixed. */
typedef enum {
    VIEW_CYCLE_NEXT  = 0,
    VIEW_CYCLE_PREV  = 1,
    VIEW_CYCLE_LEFT  = 2,
    VIEW_CYCLE_RIGHT = 3,
    VIEW_CYCLE_UP    = 4,
    VIEW_CYCLE_DOWN  = 5
} ViewCycleDirection;

/* CmdViewCycle.from when the sender is not watching anything yet. */
#define VIEW_CYCLE_FROM_NONE 0xFF

/* CMD_VIEW_STATE — which view the sender's client is in. kind:
 * 0=tank, 1=pill, 2=base, 3=ally; target is the item index (pill/
 * base) or player number (ally), ignored for tank. The server
 * stores the claim and grants at most the rect the view policies
 * allow — it never trusts the claim itself. */
typedef struct {
    uint8_t kind;
    uint8_t target;
} CmdViewState;

/* CMD_VIEW_CYCLE — ask the server for the next thing to watch. kind
 * says which sort of item the sender wants (VIEW_KIND_*); direction is
 * a ViewCycleDirection. from is what the sender is stepping away from
 * (VIEW_CYCLE_FROM_NONE when it is watching nothing yet); the server
 * copies it back in its answer, so a late reply to an earlier press can
 * be told apart from the reply to the current one. */
typedef struct {
    uint8_t kind;
    uint8_t direction;
    uint8_t from;
} CmdViewCycle;

/* CMD_PING — place a smart ping on the map for the sender's team. kind is
 * a PING_KIND_* (input_packet.h); worldX/worldY are WORLD units (256 per map
 * tile), so the marker sits where the cursor was, not on a tile centre. The
 * server checks the game is running, the sender still occupies a player slot
 * (dead is fine — a player waiting to respawn may still ping; only an empty
 * slot is refused), the kind is known and the point is on the map, then
 * rate-limits before turning it into an EVENT_PING. */
typedef struct {
    uint8_t  kind;
    uint16_t worldX;
    uint16_t worldY;
} CmdPing;

/* CMD_BOT_TEAM_MSG — a bot team message from a brain running on a Bot Host.
 * The server takes it only from a Bot Host bot connection and fans it out to
 * the sending bot's allied bots, wherever their brains run. Humans never
 * receive it. text is never empty. */
#define CMD_BOT_TEAM_MSG_LEN   (PACKET_MAX_CHAT_MESSAGE + 2)
typedef struct {
    char text[CMD_BOT_TEAM_MSG_LEN];
} CmdBotTeamMsg;

/* CMD_BOT_STATS — a Bot Host bot's think statistics, sent about once a second
 * from its bot connection. Times are in tenths of a millisecond. The server
 * shows them in the operator's info and status output. */
#define CMD_BOT_STATS_HOST_LEN 32
typedef struct {
    uint16_t lastThinkTenths;
    uint16_t avgThinkTenths;
    uint16_t maxThinkTenths;
    uint16_t targetTenths;
    uint32_t thinkCount;
    uint32_t overrunCount;
    uint32_t killCount;     /* thinks cut short by the time budget */
    uint8_t  tier;          /* the brain's tier this tick, 0 for unknown */
    char     hostName[CMD_BOT_STATS_HOST_LEN];
} CmdBotStats;

/* CMD_BOT_ORDER_STATUS — how a bot is getting on with the order a person gave
 * it. to is that person's slot; state, reason and kind are BOT_ORDER_STATE_*,
 * BOT_ORDER_REASON_* and BOT_ORDER_KIND_* (input_packet.h); id, mx, my and
 * eta are as in EVENT_BOT_ORDER_STATUS, which the server turns this into. */
typedef struct CmdBotOrderStatus {
    uint8_t to;
    uint8_t state;
    uint8_t reason;
    uint8_t kind;
    uint8_t id;
    uint8_t mx;
    uint8_t my;
    uint8_t eta;
    uint8_t routeCount;     /* corners in route, 0 for no route to show */
    uint8_t route[2 * BOT_ORDER_ROUTE_MAX];   /* x, y of each */
} CmdBotOrderStatus;

/* ClientCommand — variant tag + payload that travels client→server.
 *
 * cmdSeq: per-command sequence number assigned by the client; used
 * for reject correlation and inbound dedupe on the reliable bus.
 * Zero from callers that do not yet maintain a counter. */
typedef struct ClientCommand {
    ClientCommandType type;
    uint32_t cmdSeq;
    union {
        CmdTeamSet           teamSet;
        CmdReady             ready;
        CmdLobbyBotConfig    lobbyBotConfig;
        CmdLobbyTeamMeta     lobbyTeamMeta;
        CmdLobbyTeamClear    lobbyTeamClear;
        CmdLobbySetting      lobbySetting;
        CmdChat              chat;
        CmdAllianceRequest   allianceRequest;
        CmdAllianceAccept    allianceAccept;
        CmdAllianceLeave     allianceLeave;
        CmdGameVoteToggle    gameVoteToggle;
        CmdLobbyRemoveBot    lobbyRemoveBot;
        CmdLobbySetBotBrain  lobbySetBotBrain;
        CmdLobbyOpenHost     lobbyOpenHost;
        CmdMapSkipVote       mapSkipVote;
        CmdNameChange          nameChange;
        CmdLockToggle          lockToggle;
        CmdLobbyAddBot         lobbyAddBot;
        CmdLobbySetMap         lobbySetMap;
        CmdLobbyPreviewCancel  lobbyPreviewCancel;
        CmdLobbyReloadScenario lobbyReloadScenario;
        CmdLobbyPreviewCommit  lobbyPreviewCommit;
        CmdLobbyPreviewRandom  lobbyPreviewRandom;
        CmdLobbyKick           lobbyKick;
        CmdLobbyTransferHost   lobbyTransferHost;
        CmdLobbySetPassword    lobbySetPassword;
        CmdBalanceRequest      balanceRequest;
        CmdBalanceApply        balanceApply;
        CmdBalanceDismiss      balanceDismiss;
        CmdWbnReauth           wbnReauth;
        CmdLobbyClaimStart     lobbyClaimStart;
        CmdRatingPosted        ratingPosted;
        CmdViewState           viewState;
        CmdViewCycle           viewCycle;
        CmdPlayerMute          playerMute;
        CmdVoiceState          voiceState;
        CmdPing                ping;
        CmdPlayerPingMute      playerPingMute;
        CmdSetScriptList       setScriptList;
        CmdSetScriptSetting    setScriptSetting;
        CmdPauseSet            pauseSet;
        CmdPlayerPause         playerPause;
        CmdBotTeamMsg          botTeamMsg;
        CmdBotStats            botStats;
        CmdBotOrderStatus      botOrderStatus;
    } u;
} ClientCommand;

#ifdef __cplusplus
}
#endif

#endif /* CLIENT_COMMAND_H */
