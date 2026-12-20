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
 *Name:          Transport UDP
 *Filename:      transport_udp.h
 *Author:        John Morrison
 *Purpose:
 *  UDP network transport for multiplayer games.
 *  Client side: sends InputPackets to server, receives
 *  state snapshots.
 *  Server side: receives inputs from clients, broadcasts
 *  state snapshots.
 *********************************************************/

#ifndef TRANSPORT_UDP_H
#define TRANSPORT_UDP_H

#include "global.h"
#include "platform_net.h"
#include "bolo_addr.h"       /* BoloAddr — UdpServerClient.addr */
#include "input_packet.h"
#include "transport.h"
#include "netpacks.h"
#include "gametype.h"
#include "client_connect_state.h"
#include "server_sim.h"      /* SubscriberHandle */
#include "bot_host_machine.h" /* BotHostDynamicFlags */

/* Forward declarations */
struct ClientSim;
struct ServerSim;

/*********************************************************
 * Snapshot wire format types are defined in input_packet.h:
 *   SnapshotHeader, TankSnapshot, GameEvent
 *********************************************************/

/* Header prepended to every new-protocol UDP packet */
typedef struct {
    uint8_t  magic[2];      /* BOLO_NEW_MAGIC_0, BOLO_NEW_MAGIC_1 */
    uint8_t  packetType;    /* PACKET_* constant */
    uint8_t  reserved;
    uint32_t sequence;      /* Monotonic sequence number */
} PacketHeader;

/* WBN join key: 64-char hex string + null */
#define WBN_JOIN_KEY_WIRE_LEN 65

/* JOIN_REQUEST flags byte (after the WBN join key on the wire).  Bit 0 is
 * a client rejoin request; bit 1 is a client assertion that it is signed
 * in and will authenticate via PACKET_WBN_REAUTH after JOIN_ACCEPT.  The
 * will-authenticate bit is untrusted — it only lets the collision policy
 * admit provisionally instead of rejecting; it never grants priority. */
#define JOIN_FLAG_WANT_REJOIN       0x01
#define JOIN_FLAG_WILL_AUTHENTICATE 0x02
/* bit 2: client requests a tankless spectator connection rather than a tank
 * slot.  Branches the join handler to the spectator-accept path. */
#define JOIN_FLAG_SPECTATOR         0x04
/* bit 3: the joiner is a Bot Host bot connection for a bot seat the server
 * already holds. JOIN_BOT_SLOT_TOKEN_LEN bytes of one-time token follow the
 * address-proof cookie. The server binds the connection to the seat the token
 * was issued for, without a roster join; it never takes a free seat. */
#define JOIN_FLAG_BOT_SLOT          0x08
/* bit 4: the joiner is a Bot Host control connection. A key
 * (JOIN_BOT_HOST_KEY_LEN bytes), a slot count (1 byte), a host name
 * (JOIN_BOT_HOST_NAME_LEN bytes) and the host's listen port (2 bytes,
 * big-endian; left out by an older host) follow the cookie. Accepted only
 * when the server runs with -bothostkey or -bothosts, the key matches (with
 * a key) and the host is on the list (with a list), or when the server is in
 * a bot pool and the key field holds the pool's proof (botPoolJoinProof).
 * The connection holds no tank seat and is not shown to players. */
#define JOIN_FLAG_BOT_HOST          0x10

#define JOIN_BOT_SLOT_TOKEN_LEN     16
#define JOIN_BOT_HOST_KEY_LEN       64
#define JOIN_BOT_HOST_NAME_LEN      32
/* A player's own Bot Host (the one inside a WinBolo client) adds to the Bot
 * Host join, after the listen port: JOIN_BOT_HOST_PLAYER_MARK (1 byte), its
 * player number (1 byte) and the CTRL_BOT_HOST_TICKET ticket the server sent
 * that player (BOT_HOST_TICKET_LEN bytes). The ticket stands in for the key
 * and the list: the server takes the host only while that player is
 * connected and only from the player's address. */
#define JOIN_BOT_HOST_PLAYER_MARK   0x50
#define JOIN_BOT_HOST_PLAYER_LEN    (1 + 1 + 16)
/* The dedicated server's own Bot Host child (ds_bot_child.h) joins the same
 * way with this mark, a player number it does not use and the 16-byte
 * secret the server gave it on its stdin in place of the ticket. The server
 * takes it only from its own computer (a loopback address or one of its
 * own addresses) and only with the secret of the child it started. */
#define JOIN_BOT_HOST_DS_CHILD_MARK 0x51
/* Most bot connections one Bot Host may offer. */
#define BOT_HOST_MAX_SLOTS          MAX_TANKS
/* Most Bot Host control connections one server holds at once. */
#define MAX_BOT_HOSTS               8
/* bit 5: this client can show the rejoin question. A Join (no
 * JOIN_FLAG_WANT_REJOIN) with this bit, while a rejoin record has the
 * name, is not seated: the server answers with a JOIN_REJECT that carries
 * STR_REJECT_CAN_REJOIN, and the client sends the JOIN again with
 * JOIN_FLAG_WANT_REJOIN, or without this bit to join as a new player.
 * Only the GUI client sets it. Bits 3 and 4 are taken by the Bot Host
 * joins of another change, so this is bit 5. */
#define JOIN_FLAG_ASK_REJOIN        0x20
/* bit 6: this client can answer PACKET_JOIN_SIGN_IN. A rejoin JOIN into a
 * locked game, where the rejoin record is a WinBolo.net signed-in player
 * and the address is not the record's, is then not seated: the server
 * sends PACKET_JOIN_SIGN_IN, and the client sends the JOIN again with a
 * player_key for the server key in the wbnJoinKey field. A JOIN without
 * this bit gets the game-locked reject. Only the desktop GUI client sets
 * it. */
#define JOIN_FLAG_SIGN_IN_FIRST     0x40

/* JOIN_ACCEPT slot byte the server sends to a tankless spectator in place of a
 * real 0..MAX_TANKS-1 slot — the viewer holds no tank.  A spectator client keys
 * its accept handling off this sentinel; a player-join client sees it as an
 * out-of-range slot (>= MAX_TANKS) and rejects the accept. */
#define SPECTATOR_ACCEPT_NO_SLOT    0xFFu
/* JOIN_ACCEPT slot byte the server sends to a Bot Host control connection. The
 * connection holds no tank seat, like a spectator, but is not one. */
#define BOT_HOST_ACCEPT_NO_SLOT     0xFEu

/* Cap on concurrent tankless spectator connections held transport-side in
 * spectators[], independent of the MAX_TANKS player slots.  The operator's
 * -maxspectators cap is enforced as min(maxSpectators, MAX_SPECTATORS). */
#define MAX_SPECTATORS 32

/* Spectator status wire shape — a small reliable message carried on the
 * spectator's own CHANNEL_CONTROL.  While the delayed ring holds less than
 * specDelayTicks of history (cold start at ring creation / segment youth), the
 * server re-sends a countdown instead of seeding live state: a status-type byte
 * followed by the big-endian ticks remaining until head - specDelayTicks
 * becomes seekable.  The client mirrors this shape to decode the wait.
 *   [u8 SPEC_CTRL_COUNTDOWN][u32 remainingTicks]   (5 bytes, big-endian) */
#define SPEC_CTRL_COUNTDOWN      1   /* status-type byte */
#define SPEC_CTRL_COUNTDOWN_LEN  5   /* type byte + u32 remainingTicks */

/* Per-record transport header the server prepends to each forward-feed blob
 * (BULK_KIND_SPEC_RECORD) ahead of the raw ring payload, big-endian:
 *   [u8 isKeyframe][u32 gameTick][u32 segment]
 * The spectator client strips this to recover the payload. (The seed blob,
 * BULK_KIND_SPEC_SEED, carries no such header — it is the raw keyframe.) */
#define SPEC_RECORD_HEADER_LEN   9

/* ── Deferred WBN PLAYER_JOIN bookkeeping (pure core) ────────────────
 * A slot owes WBN a PLAYER_JOIN event once we learn its identity for
 * the current session: keyed when a reauth fills the slot's WBN key,
 * or anonymous when a grace window elapses with no reauth.  Because
 * winbolonetEndSession empties every per-slot key at a round boundary,
 * the next reauth re-fires the join for the new session — which is how
 * a "return to lobby = new game" gets a fresh join burst.
 *
 * Exposed as a value-only core so the join/reauth/grace/disconnect
 * sequencing is unit-testable without sockets or the WBN HTTP layer;
 * transport_udp_server.c holds one WbnJoinState per UdpServerClient and
 * performs the actual winbolonetAddEvent calls off these return values. */
typedef struct {
    bool     pending;       /* a join event is owed for this slot/session */
    uint32_t deadlineTick;  /* emit anonymous once the tick counter reaches this */
} WbnJoinState;

/* Arm a deferred join with an anonymous-fallback deadline graceTicks
 * ahead of nowTick. */
void wbnJoinArm(WbnJoinState *s, uint32_t nowTick, uint32_t graceTicks);

/* A reauth verify just succeeded.  wasParticipant is whether the slot
 * already held a WBN key for this session *before* the verify.  Clears
 * any pending anonymous fallback and returns TRUE iff the caller should
 * emit a keyed PLAYER_JOIN — i.e. the key went absent->present, which
 * is a fresh join or a post-rotation re-registration.  A repeat verify
 * on an already-keyed slot (wasParticipant) returns FALSE so an
 * idempotent rekey resend never double-counts. */
bool wbnJoinOnReauth(WbnJoinState *s, bool wasParticipant);

/* Per-tick poll.  Returns TRUE exactly once — when the grace window has
 * elapsed with the join still pending — so the caller emits an
 * anonymous PLAYER_JOIN.  nowTick uses the same monotonic counter
 * passed to wbnJoinArm. */
bool wbnJoinOnTick(WbnJoinState *s, uint32_t nowTick);

/* Slot left (or is being recycled) before the join resolved: drop the
 * owed event so no orphan anonymous join is emitted for a player who
 * never got a keyed one. */
void wbnJoinClear(WbnJoinState *s);

/* Should this slot receive a PACKET_WBN_REKEY on session rotation?
 * Gated on the slot being connected and having been a WBN player last
 * round (the durable per-connection wbnWasVerified bit).  It deliberately
 * does NOT read the sim-side PLAYER_FLAG_WBN_VERIFIED: serverSimReturnToLobby
 * clears that flag on every slot immediately before the rekey broadcast
 * runs, so a flag-based gate would match nobody and strand every player
 * un-keyed for the new round. */
bool wbnRekeyTargetSelected(bool connected, bool wbnWasVerified);

/* The clientFlags a connection's seat is given: the client's hint bits
 * (PLAYER_CLIENT_HINT_MASK) merged with what the server decided from
 * WinBolo.net.  Every place the server builds a connection's flags goes
 * through here so the Supporter rule lives in one place:
 *   - wbnVerified: PLAYER_FLAG_WBN_VERIFIED is set, PLAYER_FLAG_SUPPORTER
 *     comes from wbnSupporter alone and the client's hint for it is dropped,
 *     and PLAYER_FLAG_WBN_STEAM_LINKED follows wbnSteamLinked.
 *   - otherwise: PLAYER_FLAG_SUPPORTER is the client's hint, and
 *     wbnSteamLinked and wbnSupporter are ignored.
 * PLAYER_FLAG_STEAM_BUILD is the client's hint either way.  The mic bits
 * are not part of this; callers carry them across themselves. */
uint8_t playerClientFlagsMerge(uint8_t clientHints, bool wbnVerified,
                               bool wbnSteamLinked, bool wbnSupporter);

/* JOIN name-collision verdict.  Pure value core so the policy is
 * unit-testable without sockets or the WBN layer.  The will-auth flag is
 * client-asserted and only ever downgrades a reject to a provisional
 * admit — it never grants priority. */
typedef enum {
    JOIN_COLLISION_REJECT_IN_USE,      /* unverified squatter, joiner won't auth */
    JOIN_COLLISION_REJECT_VERIFIED,    /* squatter is verified; flag irrelevant */
    JOIN_COLLISION_ADMIT_PROVISIONAL,  /* unverified squatter, joiner will auth */
} JoinCollisionVerdict;

/* Decide the verdict for an incoming joiner whose validated name already
 * matches a connected slot.  incomingWillAuth is the client-asserted
 * "signed in, will authenticate" JOIN flag; existingIsVerified is whether
 * the matched slot already holds PLAYER_FLAG_WBN_VERIFIED. */
JoinCollisionVerdict joinCollisionDecide(bool incomingWillAuth,
                                         bool existingIsVerified);

/* Reauth-time resolution of a pending provisional name claim.  Pure value
 * core: given whether the desired bare name is currently held and, if so,
 * whether the holder is WBN-verified, decide what to do with the
 * reclaiming slot.  The squatter-suffix-pool-exhaustion fallback is a
 * runtime concern handled at the call site, not encoded here. */
typedef enum {
    CLAIM_RESOLVE_PROMOTE_FREE,      /* bare name free → promote the slot to it */
    CLAIM_RESOLVE_PREEMPT_SQUATTER,  /* unverified holder → rename it off, then promote */
    CLAIM_RESOLVE_KEEP_TEMP,         /* verified holder → slot keeps its temp name */
} ClaimResolveAction;

ClaimResolveAction claimResolveDecide(bool bareNameHeld, bool holderIsVerified);

/* Join request packet (client -> server) */
typedef struct {
    PacketHeader hdr;
    char playerName[PACKET_MAX_PLAYER_NAME];
    char password[MAP_STR_SIZE];
    uint8_t versionMajor;
    uint8_t versionMinor;
    uint8_t versionRevision;
    char wbnJoinKey[WBN_JOIN_KEY_WIRE_LEN];
} JoinRequestPacket;

/* Join accept packet (server -> client) */
typedef struct {
    PacketHeader hdr;
    uint8_t playerNum;
    uint32_t serverTick;
} JoinAcceptPacket;

/* Join reject packet (server -> client) */
typedef struct {
    PacketHeader hdr;
    char reason[64];
} JoinRejectPacket;

/* Player joined/left notification */
typedef struct {
    PacketHeader hdr;
    uint8_t playerNum;
    char playerName[PACKET_MAX_PLAYER_NAME];
} PlayerEventPacket;

/* Ping/pong packet */
typedef struct {
    PacketHeader hdr;
    uint32_t clientTime;   /* Timestamp from client for RTT measurement */
    uint32_t serverTime;   /* Server timestamp (only in pong) */
} PingPacket;

/*********************************************************
 * UDP Transport — Client Side
 *********************************************************/

/* State of the client join handshake — UdpClientJoinState and
 * UDP_CLIENT_* values are defined in client_connect_state.h as
 * aliases for ClientConnectState. */

/* Creates a client-side UDP transport that connects to a server.
 * Returns a Transport struct with sendInput and tick callbacks.
 * serverAddr/serverPort: the server to connect to.
 * playerName: name to use in join request.
 * password: game password (empty string if none).
 * trackerAddr: "" or NULL = no punch fallback (LAN/manual-connect).
 * trackerPort: ignored if trackerAddr empty.
 * spectator: true requests a tankless spectator connection (JOIN carries
 *   JOIN_FLAG_SPECTATOR; the accept lands in UDP_CLIENT_SPECTATING with no
 *   tank slot or map download) instead of a normal player join. */
Transport transportUdpClientCreate(struct ClientSim *clientSim,
                                   const char *serverAddr,
                                   unsigned short serverPort,
                                   const char *playerName,
                                   const char *fallbackCountry,
                                   const char *password,
                                   const char *wbnApiToken,
                                   const char *wbnServerKey,
                                   bool wantRejoin,
                                   const char *trackerAddr,
                                   unsigned short trackerPort,
                                   bool spectator);

/* Destroys a client-side UDP transport. */
void transportUdpClientDestroy(Transport *t);

/* Turns a new client transport into a Bot Host bot connection: its JOINs
 * carry JOIN_FLAG_BOT_SLOT and the one-time token
 * (JOIN_BOT_SLOT_TOKEN_LEN bytes) from the server's CTRL_BOT_HOST_ASSIGN.
 * Call it right after the connect, before the first tick. */
bool transportUdpClientSetBotSlotToken(Transport *t, const uint8_t *token);

/* Returns the client join state (for UI to display connecting/error). */
UdpClientJoinState transportUdpClientGetJoinState(Transport *t);

/* Returns the assigned player number after successful join. */
BYTE transportUdpClientGetPlayerNum(Transport *t);

/* Returns TRUE if a new snapshot is available.
 * If TRUE, copies the snapshot header, tank data, shell data,
 * base/pill state, and game events into the output params.
 * Arrays may be NULL if not needed. */
bool transportUdpClientGetSnapshot(Transport *t,
                                   SnapshotHeader *hdr,
                                   TankSnapshot *tanks,
                                   int maxTanks,
                                   ShellSnapshot *shellsOut,
                                   int maxShells,
                                   BaseSnapshot *basesOut,
                                   int maxBases,
                                   PillSnapshot *pillsOut,
                                   int maxPills,
                                   GameEvent *eventsOut,
                                   int maxEvents);

/* Returns the current ping in milliseconds. */
uint16_t transportUdpClientGetPing(Transport *t);

/* Returns client-side network stats: packets/sec received, packets/sec sent,
 * bytes/sec received, bytes/sec sent, cumulative error count, the
 * snapshots-received / snapshots-lost counts from the most recently
 * completed 1-second window (loss is inferred from serverTick gaps),
 * and the cumulative inferred-lost snapshot count since join.
 * Out pointers after numErrors may be NULL. */
void transportUdpClientGetNetStats(Transport *t, int *ppsRecv, int *ppsSent,
                                   int *bpsRecv, int *bpsSent, int *numErrors,
                                   int *snapshotsRecv, int *snapshotsLost,
                                   int *snapshotsLostTotal);

/* Client timing estimates (client_timing.{c,h}): clock offset in 10ms
 * server-tick units, snapshot inter-arrival jitter in milliseconds, RTT floor
 * in milliseconds, and pipeline depth in server-tick units.  Out pointers may
 * be NULL.  The jitter value drives the render-clock interpolation's adaptive
 * display delay (clientSimRenderPrepare -> interpRenderControl); clock offset,
 * RTT, and pipeline depth are read-only (Net Info readout). */
void transportUdpClientGetTimingStats(Transport *t, int *clockOffsetTicks,
                                      int *jitterMs, int *rttMs,
                                      int *pipelineDepthTicks);

/* Enqueue a ClientCommand on the reliable carrier. Assigns cmdSeq,
 * appends to the per-connection out-queue, and eager-sends a
 * PACKET_COMMAND_TICK if the queue was empty. Retransmits until the
 * server returns PACKET_COMMAND_ACK with the matching seq. */
struct ClientCommand;
void transportUdpClientSubmitCommand(Transport *t,
                                     const struct ClientCommand *cmd);

/* ── Layout A lobby commands — Client → Server ───────────────────── */
void transportUdpClientSendLobbyMapListRequest(Transport *t, const char *relPath);
/* No argument: the scenarios directory is flat, so there is no path to ask
 * about. */
void transportUdpClientSendLobbyScenarioListRequest(Transport *t);
void transportUdpClientSendLobbyMapSearchRequest(Transport *t,
                                                 const char *relPath,
                                                 const char *query);
/* Request the raw .map bytes of data/maps/<relPath> for an in-chooser
 * preview. Reply streams back over CHANNEL_BULK behind a bulk-transfer
 * stream header (or _ERR) into the ClientSim's lobbyMapPreview* accumulator. */
void transportUdpClientSendLobbyMapPreviewRequest(Transport *t,
                                                  const char *relPath);
void transportUdpClientSendLobbyMapUploadBegin(Transport *t, uint32_t totalLen,
                                               const char *name);
/* Writes the body of PACKET_LOBBY_MAP_UPLOAD_BEGIN (everything after the
 * packet header): { kind 1, totalLen 4, nameLen 1, name N,
 * bulkStartSeq 4 }. A name over 255 bytes is cut to 255. Returns the
 * body length, or 0 if `cap` is too small. The client's BEGIN sender
 * uses it; exposed so a unit test can hold the bytes to hand-written
 * hex. */
size_t transportUdpClientBuildUploadBeginBody(uint8_t *out, size_t cap,
                                              uint8_t kind, uint32_t totalLen,
                                              const char *name,
                                              uint32_t bulkStartSeq);
/* Writes the body of PACKET_LOBBY_SCRIPT_FETCH_REQ (everything after the
 * packet header): { reqSeq 4 BE, fileLen 1, file N }. Returns the body
 * length, or 0 if `cap` is too small or the name is empty or longer than
 * BULK_PATH_MAX. The client's fetch sender uses it; exposed so a unit test
 * can hold the bytes to hand-written hex. */
size_t transportUdpClientBuildScriptFetchReqBody(uint8_t *out, size_t cap,
                                                 uint32_t reqSeq,
                                                 const char *file);
/* Pre-upload optimisation: try to skip the byte transfer if the server
 * already has an identical file at relPath (relative to data/maps/).
 * Server replies PACKET_LOBBY_MAP_UPLOAD_DONE on match, or
 * PACKET_LOBBY_MAP_USE_LOCAL_NACK on miss — caller falls back to
 * UploadBegin/Chunk on NACK. */
void transportUdpClientSendLobbyMapUseLocal(Transport *t, uint32_t totalLen,
                                             const char *name,
                                             const char *relPath,
                                             const char md5Hex[32]);

/* Lobby map upload entry points — the chunked PACKET_LOBBY_MAP_UPLOAD_*
 * state machine that used to live in imgui_lobby's per-frame pump. The
 * transport owns the read, validation, USE_LOCAL pre-check, chunk
 * dispatch, ACK/DONE state machine, and the watchdog. Both return
 * false on file-not-found / validate-failed / no-transport /
 * upload-already-in-flight; on true the transport pump (driven by
 * udpClientTick) carries the upload to completion. The frontend reads
 * progress via the lobbyMapUpload* status fields on ClientSim. */
bool transportUdpClientStartLobbyMapUploadFromPath(Transport *t,
                                                    const char *localFilePath);
/* The path the map upload's USE_LOCAL pre-check names for localFilePath:
 * "data/maps/<rest>" gives "<rest>", and "<workshopDir>/<rest>" gives
 * "Workshop/<rest>". Either separator is accepted in both arguments, and
 * workshopDir may be NULL or "". Returns false with out "" for a path under
 * neither, or one that does not fit. Exposed so a unit test can hold the
 * derivation to its cases without a connected transport. */
bool transportUdpClientUseLocalRelPath(const char *localFilePath,
                                       const char *workshopDir,
                                       char *out, size_t outLen);
bool transportUdpClientStartLobbyMapUploadFromBytes(Transport *t,
                                                     const uint8_t *buf,
                                                     size_t len,
                                                     const char *mapName);
/* The same for a .scenario or .lua (UPLOAD_KIND_SCRIPT). Returns false,
 * sending nothing, when the file is missing, empty, over
 * LOBBY_PACKAGE_UPLOAD_MAX_BYTES, or not named .scenario / .lua. No
 * USE_LOCAL step: a script has no data/maps twin. The server applies
 * the full name rule. */
bool transportUdpClientStartLobbyScriptUpload(Transport *t,
                                              const char *localFilePath);

/* Current upload progress as 0..100 (bytesSent / fileLen * 100). */
uint8_t transportUdpClientGetLobbyMapUploadProgressPercent(Transport *t);

/* True while a lobby map change of this client's is under way: a map command
 * not yet acked, a re-join after a map change, or an upload not yet over.
 * Never latched; see the definition for how each part ends. */
bool transportUdpClientMapChangeBusy(Transport *t);

/* Server-side: validates a length-prefixed upload filename against the
 * reserved-name / control-char / suffix-cap rules for the upload's kind
 * (UPLOAD_KIND_MAP: .map; UPLOAD_KIND_SCRIPT: .scenario or .lua).
 * Exposed for unit coverage of the validation matrix; production
 * callers live in the server transport. */
bool uploadFilenameIsSafe(uint8_t kind, const char *name, size_t nameLen);

/* Client-side: parsers for the chunked MAP_LIST_RSP / MAP_SEARCH_RSP
 * responses. The dispatcher in transport_udp_client.c calls these per
 * packet; exposing them lets unit tests feed crafted byte streams
 * through the accumulator path without standing up a full transport
 * context. `buf` includes the 8-byte packet header. */
struct ClientSim;
void udpClientHandleLobbyMapListRsp(struct ClientSim *cs,
                                    const uint8_t *buf, int len);
void udpClientHandleLobbyMapSearchRsp(struct ClientSim *cs,
                                      const uint8_t *buf, int len);

/* The same, for the chunked SCENARIO_LIST_RSP. No path in this one: the
 * scenarios directory is flat, so a response belongs to the request that is
 * in flight and there is nothing to recognise a stale one by. */
void udpClientHandleLobbyScenarioListRsp(struct ClientSim *cs,
                                         const uint8_t *buf, int len);
/* Client-side handler for a failed MAP_PREVIEW request. The map bytes
 * themselves now arrive over CHANNEL_BULK and are reassembled by the
 * transport's bulk receiver; ERR flags the request failed. `buf` includes
 * the 8-byte packet header. */
void udpClientHandleLobbyMapPreviewErr(struct ClientSim *cs,
                                       const uint8_t *buf, int len);

/* Re-authenticate WBN token after lobby reset between rounds. */
void transportUdpClientSendWbnReauth(Transport *t);

/* ── Voice (CHANNEL_VOICE) ───────────────────────────────────────── */

/* Frame one encoded 20 ms audio frame and queue it on the best-effort
 * voice channel, stamped with this connection's next voice sequence
 * number and the caller's flags byte. Dropped silently when the client is
 * not connected or the frame is too large for one segment. */
void transportUdpClientSendVoice(Transport *t, const uint8_t *opus,
                                 int opusLen, uint8_t flags);

/* Pop the oldest voice frame received from the server, writing its payload
 * to out. Returns the payload length, or 0 when none is pending. */
int transportUdpClientReceiveVoice(Transport *t, uint8_t *fromPlayer,
                                   uint8_t *seq, uint8_t *flags,
                                   uint8_t *out, int outCap);

/* What became of the voice this connection queued: segments framed onto the
 * wire, segments the ring dropped to make room, and segments a frame had no
 * budget left to carry. Any out pointer may be NULL. */
void transportUdpClientGetVoiceChannelStats(Transport *t, uint32_t *outSent,
                                            uint32_t *outRingDropped,
                                            uint32_t *outBudgetSkipped);

/* The WinBolo.net server key held for the connected server, copied into
 * out (outSize bytes); "" when there is none. Returns whether there is one. */
bool transportUdpClientGetWbnServerKey(Transport *t, char *out, size_t outSize);

/* Returns the server's reject reason string after a failed join.
 * Returns NULL if no reject reason is available. */
const char *transportUdpClientGetJoinRejectReason(Transport *t);

/* Cumulative count of successful map resyncs (desync recovery) this session,
 * for the Net Info overlay. */
uint32_t transportUdpClientGetMapResyncCount(Transport *t);

/* Report the result of a full-sync map-checksum compare (matched / mismatch).
 * Drives the map-resync state machine: starts a resync on a mismatch (subject
 * to suppression + backoff) or disconnects after the backoff cap. Called from
 * the snapshot apply path; a no-op unless the client is connected. */
void transportUdpClientReportMapChecksum(Transport *t, bool matched);

/* Returns the downloaded map data after successful join.
 * Returns NULL if no map has been downloaded yet.
 * outLen receives the length of the compressed data. */
const BYTE *transportUdpClientGetMapData(Transport *t, int *outLen);

/* Monotonic count of installed maps discarded by a re-accept arming a fresh
 * download. Never decreases, so a caller can latch "the map was invalidated"
 * by comparing against an earlier sample — the invalidation itself is a
 * transient that a polling observer can step over. */
uint32_t transportUdpClientGetMapInvalidateCount(Transport *t);
/* The serverTick of the newest snapshot taken (0: none yet). */
uint32_t transportUdpClientGetNewestSnapshotTick(Transport *t);

/* Returns map-download progress as 0..100. Returns 100 when nothing is
 * in flight (no buffer allocated yet, or zero-sized total — neither
 * happens in practice). */
uint8_t transportUdpClientGetMapDownloadPercent(Transport *t);

/* ── Last completed round's replay log (BULK_KIND_ROUND_LOG) ─────── */
/* Backing calls for the clientSimGetRoundLog* / clientSimTakeRoundLog
 * wrappers in public/client_net.h; the states they speak in are that
 * header's ClientRoundLogState. */

/* Send PACKET_ROUND_LOG_REQ with a fresh reqSeq, freeing anything held for an
 * earlier request first. Returns true once the request is on its way; returns
 * false and leaves every field untouched unless the client is connected. */
bool transportUdpClientSendRoundLogRequest(Transport *t);

/* Current transfer state as a ClientRoundLogState; CLIENT_ROUND_LOG_IDLE with
 * no transport context. */
int transportUdpClientGetRoundLogState(Transport *t);

/* Transfer progress as 0..100, read live from the bulk receiver. 0 unless a
 * transfer is in flight. */
uint8_t transportUdpClientGetRoundLogPercent(Transport *t);

/* Hand a completed blob to the caller: returns it, writes its length through
 * outLen (may be NULL), clears the context's pointer and returns the state to
 * idle. NULL unless a completed blob is held. The caller then owns the buffer
 * and releases it with plain free(). */
uint8_t *transportUdpClientTakeRoundLog(Transport *t, size_t *outLen);

/* ── A copy of one of the server's scripts (BULK_KIND_SCRIPT_PACKAGE) ── */
/* Backing calls for the clientSimNetSendLobbyScriptFetch /
 * clientSimGetScriptFetch* / clientSimTakeScriptFetch /
 * clientSimClearScriptFetch wrappers in public/client_net.h; the states they
 * speak in are that header's ClientScriptFetchState. localTick runs at 100/s.
 *
 * A request with no answer is sent again after SCRIPT_FETCH_TIMEOUT_TICKS, up
 * to SCRIPT_FETCH_SENDS sends in all. A BUSY answer sends it again after
 * SCRIPT_FETCH_BUSY_RETRY_TICKS, up to SCRIPT_FETCH_BUSY_RETRIES times. An
 * answer that has started arriving fails with no answer after
 * SCRIPT_FETCH_NO_PROGRESS_TICKS without a further byte. */
#define SCRIPT_FETCH_TIMEOUT_TICKS     200  /* 2s without an answer           */
#define SCRIPT_FETCH_SENDS             3    /* sends of one request in all    */
#define SCRIPT_FETCH_BUSY_RETRY_TICKS  100  /* 1s after a BUSY answer         */
#define SCRIPT_FETCH_BUSY_RETRIES      3    /* re-requests after BUSY answers */
#define SCRIPT_FETCH_NO_PROGRESS_TICKS 1000 /* 10s of a stalled transfer      */

bool transportUdpClientSendScriptFetch(Transport *t, const char *file);
int transportUdpClientGetScriptFetchState(Transport *t);
int transportUdpClientGetScriptFetchStatus(Transport *t);
uint8_t transportUdpClientGetScriptFetchPercent(Transport *t);
bool transportUdpClientTakeScriptFetch(Transport *t, uint8_t **outBytes,
                                       size_t *outLen, char *nameOut,
                                       size_t nameCap);
void transportUdpClientClearScriptFetch(Transport *t);


/*********************************************************
 * UDP Transport — Server Side
 *********************************************************/

/* Ping enforcement thresholds */
#define PING_WARN_THRESHOLD_MS  400   /* RTT ms — warn after consecutive breaches */
#define PING_KICK_THRESHOLD_MS  500   /* RTT ms — kick after consecutive breaches */
#define PING_WARN_COUNT         3     /* consecutive pings at warn threshold before warning */
#define PING_KICK_COUNT         5     /* consecutive pings at kick threshold before kick */

/* Per-client connection info tracked by the server */
typedef struct UdpServerClient {
    BoloAddr addr;
    BoloAddr localAddr;          /* The server address this client's join was
                                  * sent to (port 0), updated with addr on a
                                  * re-home. Every send to the client names it
                                  * as the source, so a host with several
                                  * addresses answers from the one the client
                                  * dialled. Empty when the socket reported
                                  * none; the system then picks. */
    bool connected;
    uint64_t connId;             /* Random per-session id the client echoes on
                                  * its INPUT packets. Lets the slot survive a
                                  * NAT rebind: a connId match from a new source
                                  * address re-homes addr. 0 until assigned at
                                  * join; 0 on the wire means "absent". */
    uint8_t playerNum;
    char playerName[PACKET_MAX_PLAYER_NAME];
    uint32_t lastReceivedTick;   /* For timeout detection */
    uint32_t outSequence;        /* Outgoing packet sequence */
    uint32_t inboundCmdSeq;      /* Highest contiguously processed cmdSeq from
                                  * PACKET_COMMAND_TICK on this client. 0 before
                                  * the client sends its first command. Updated
                                  * atomically with serverSimApplyCommand. */
    uint32_t lastPingTime;       /* When we last sent a ping */
    uint16_t pingMs;             /* Last measured ping */
    uint32_t lastPongSentMs;     /* SDL_GetTicks() when last PONG was sent */
    char countryCode[3];         /* ISO 3166-1 alpha-2 from GeoIP lookup */
    uint16_t inputsThisTick;     /* Inputs applied this tick cycle (for rate limiting) */
    /* The newest input tick that came (any input in a packet, applied or
     * not), and how many times it rose: the lockstep wait for the server's
     * own Bot Host child (transportUdpServerLockstepWait) waits for a rise. */
    uint32_t inputNewestTick;
    bool     inputNewestHave;
    uint32_t inputNewCount;
    bool wantRejoin;             /* Client requested rejoin (restore pills/bases) */
    uint8_t pingWarnStrikes;     /* consecutive pings >= warn threshold */
    uint8_t pingKickStrikes;     /* consecutive pings >= kick threshold */
    bool    pingWarned;          /* warning already sent this streak */
    uint16_t lastEnforcedPingMs; /* pingMs value last time enforcement ran */
    bool    nameStickySuffix;    /* server-renamed by verified-priority
                                  * collision; keep the suffixed name for the
                                  * rest of the session.  Cleared on disconnect. */
    /* Provisional-claim bookkeeping: set when a will-authenticate joiner
     * was admitted under a temporary -unverified[-N] name because its
     * desired bare name was held by an unverified squatter.  Reauth
     * (transportUdpServerHandleWbnReauth) verifies against claimDesiredName
     * and, on success, resolves the claim — promoting this slot to the bare
     * name and renaming the squatter.  Cleared on resolve and on
     * disconnect/slot-reset. */
    bool claimPending;
    char claimDesiredName[PACKET_MAX_PLAYER_NAME];
    /* Set once at JOIN_REQUEST and not refreshed mid-connection.  Server does
     * not push updates if e.g. a Steam Deck docks mid-game; this is
     * intentional, not a bug. */
    uint8_t clientType;          /* immutable after JOIN_REQUEST */
    uint8_t clientHints;         /* immutable after JOIN_REQUEST; SUPPORTER|STEAM_BUILD only */
    WbnJoinState wbnJoin;        /* deferred PLAYER_JOIN bookkeeping for this
                                  * slot/session — armed at join and at each
                                  * session rotation, resolved by reauth or
                                  * the per-tick grace sweep. */
    bool wbnWasVerified;         /* Durable per-connection "this client is a
                                  * WBN player" bit, set at join/reauth and
                                  * held across rounds.  The rekey-rotation
                                  * gate reads THIS, not the sim-side
                                  * PLAYER_FLAG_WBN_VERIFIED, because
                                  * serverSimReturnToLobby clears that flag
                                  * just before the rekey broadcast runs.
                                  * Cleared on disconnect/slot-reset. */
    /* WEB (CLIENT_TYPE_WEB) join-code identity, cached from the first verify
     * that succeeds.  WinBolo.net never consumes a join code and binds it to
     * this server's address and port, so the code verifies again under every
     * new server key: the server keeps it and re-verifies it to keep the code
     * alive (it expires after 30 minutes without a verify) and to fetch the
     * player_key each new game gives it.  player_name and is_logged_in never
     * change for a code, so the identity is cached once.  Zeroed at JOIN and
     * on disconnect/slot-clear. */
    bool wbnWebIdentityCached;                  /* first WEB verify has succeeded */
    bool wbnWebIsLoggedIn;                      /* cached is_logged_in */
    bool wbnWebSupporter;                       /* cached supporter */
    char wbnWebName[PACKET_MAX_PLAYER_NAME];    /* cached WBN player_name */
    char wbnWebCountry[3];                      /* cached ISO-2 + NUL */
    int  wbnWebUserId;                          /* cached user_id, -1 when null */
    char wbnWebJoinCode[WBN_JOIN_KEY_WIRE_LEN]; /* the code the REAUTH carried,
                                                 * "" until one arrives */
    bool wbnWebCodeDead;                        /* WinBolo.net answered 404:
                                                 * the code is gone for good */
    bool wbnWebKeyless;                         /* seated unverified because its
                                                 * account was already seated
                                                 * verified: no key, no
                                                 * re-verify, no keyed events
                                                 * for the rest of the
                                                 * connection */
    uint32_t wbnWebNextVerifyTick;              /* tick the keep-alive verify
                                                 * is next due */
    uint8_t  wbnWebRetries;                     /* verifies that failed in a
                                                 * row before any succeeded;
                                                 * see WBN_WEB_RETRY_LIMIT */
    /* Bit N set = this client has muted player N's voice. Only the voice
     * fan-out consults it; chat is never muted. Slots are recycled, so it is
     * cleared on disconnect. */
    PlayerBitMap voiceMuteMask;
    SubscriberHandle controlSub; /* per-client subscription on the server's
                                  * control-event bus; the deliver callback
                                  * encodes via the codec table and unicasts
                                  * to this client.  SUBSCRIBER_HANDLE_INVALID
                                  * when no subscription is active. */
    bool botSlot;                /* this connection is a Bot Host bot
                                  * connection bound to the bot seat of the
                                  * same index. It is not a player: it never
                                  * joined the roster and is never counted,
                                  * listed or announced. Cleared when the
                                  * connection is released. */
} UdpServerClient;

/* The port the server's socket is actually bound to, valid once
 * transportUdpServerCreate has returned true. With a requested port of 0
 * this is the OS-assigned one; otherwise it is the requested port. */
unsigned short transportUdpServerGetBoundPort(void);

/* Creates a server-side UDP transport.
 * Binds to the given port and starts accepting connections.
 * sim: the authoritative ServerSim that inputs will be applied to.
 *      sim->maxPlayers is the join-slot cap (set by the lifecycle layer
 *      before calling here).
 * password: game password (empty string if none). */
bool transportUdpServerCreate(unsigned short port,
                              const char *addrToUse,
                              struct ServerSim *sim,
                              const char *password);

/* Destroys the server-side UDP transport. */
void transportUdpServerDestroy(void);

/* Server per-tick API. Call once per tick after serverSimTick().
 * Use the recv/drainRecvQueue pair (selected via
 * transportUdpServerHasRecvThread) to receive inputs, then
 * transportUdpServerDrainEvents and transportUdpServerSend. */
void transportUdpServerRecv(struct ServerSim *sim);
void transportUdpServerSend(struct ServerSim *sim);

/* Drain the recv thread's packet queue (use when recv thread is active). */
void transportUdpServerDrainRecvQueue(struct ServerSim *sim);
/* The packets that wait (the socket, or the recv thread's queue), with no
 * new tick: the tick count, the cooldowns and the per-tick input count stay
 * as they are. For a wait inside a tick (transportUdpServerLockstepWait). */
void transportUdpServerRecvPacketsOnly(struct ServerSim *sim);

/* Enable runtime network impairment on both the inbound (client->server)
 * and outbound (server->client) datagram paths from an impairment spec
 * ("delay=75,jitter=30,loss=2,burst=2"; see netImpairParseConfig). On a
 * parse failure impairment is left off and a warning is logged. Drives off
 * the process-global bolo_rand stream, so seed it (bolo_srand) for a
 * reproducible run. */
void transportUdpServerSetNetImpair(const char *spec);

/* Run deferred sim-side removals for slots force-disconnected from inside
 * a control deliver callback (queue overflow). Call at a safe point in the
 * tick, outside any control-event publish. */
void transportUdpServerDrainPendingRemovals(struct ServerSim *sim);

/* Returns true if a dedicated recv thread is running. */
bool transportUdpServerHasRecvThread(void);

/* Datagrams the recv thread has queued that the next drain will consume.
 * Zero means the thread has nothing waiting — either none arrived or it
 * has not been scheduled yet, which the caller cannot tell apart. */
int transportUdpServerRecvQueuePending(void);

/* The three below exist only in the test build of the server library
 * (server_static_test, compiled with WB_ENABLE_NETIMPAIR, which is what
 * WinBoloUnitTests links). The shipping server_static has no counters and no
 * clock pointer, so a player's server pays nothing for them. */
#if WB_ENABLE_NETIMPAIR
/* Datagrams the recv thread has read since it started; it only goes up. A
 * loopback test waits for it to reach the number its clients have put on
 * the wire before it ticks the server. */
uint32_t transportUdpServerRecvSeenCount(void);

/* Datagrams the server has put on the wire since create; it only goes up.
 * The other half of the same check, for the server->client leg. */
uint32_t transportUdpServerWireSentCount(void);

/* Hand the server a clock of the caller's own instead of SDL_GetTicks. The
 * round trip the server measures and its impairment layer read it, as the
 * client's pair read transportUdpClientSetVirtualClock's. Process wide.
 * NULL, the default, restores the wall clock. */
void transportUdpServerSetClock(uint64_t (*fn)(void));
#endif

/* Drain sim events into per-client reliable queues.
 * Call after each serverSimTick() so events aren't lost when
 * multiple ticks run before transportUdpServerSend(). */
void transportUdpServerDrainEvents(struct ServerSim *sim);

/* Returns the number of currently connected clients. */
int transportUdpServerGetClientCount(void);

/* Returns the number of currently connected tankless spectators. */
int transportUdpServerGetSpectatorCount(void);

/* Returns ping for a given player (0 if not connected). */
uint16_t transportUdpServerGetClientPing(BYTE playerNum);

/* The round trip in ms the server's lag-compensation ping estimate uses for
 * a player (serverSimComputeLagCompTicks, used when the input has no view
 * tick). A human: his ping, the same as transportUdpServerGetClientPing. A
 * bot whose brain thinks on a remote Bot Host: that host's smoothed lag, so
 * the bot gets the rewind a human that far away gets. Any other bot, or a
 * host with no lag measured yet: 0. Only the rewind reads it; the ping shown
 * for a bot stays 0. */
uint16_t transportUdpServerGetLagCompPingMs(BYTE playerNum);

/* Test seam: overwrite a connected slot's measured ping so the high-ping
 * enforcement path (transportUdpServerEnforcePing) can be driven
 * deterministically. Real RTT over the unit tests' loopback socket is ~0ms and
 * would need seconds of wall-clock impairment to cross
 * PING_KICK_THRESHOLD_MS. No production caller — the measurement itself is
 * written by the PONG handler. No-op for an out-of-range or unconnected slot. */
void transportUdpServerSetClientPingForTest(BYTE playerNum, uint16_t pingMs);

/* Age an outstanding verify's hold on the anonymous PLAYER_JOIN fallback to
 * this tick, so the sweep stops deferring to it. Lets a case reach the
 * lapsed-hold path without running WBN_REAUTH_HOLD_TICKS ticks of clock. */
void transportUdpServerExpireReauthHoldForTest(BYTE playerNum);

/* Test seam: makes a web slot's join-code keep-alive verify due on this
 * tick, so a case reaches it without running WBN_WEB_REVERIFY_TICKS ticks
 * of clock. */
void transportUdpServerDueWebReverifyForTest(BYTE playerNum);

/* Test seam: makes the WinBolo.net check of a rejoin into a locked game
 * run as if WinBolo.net runs: a fake server key, and verify jobs that only
 * transportUdpServerLockedSignInResultForTest answers. Reset it to false
 * at the end of the case. */
void transportUdpServerSetLockedRejoinWbnForTest(bool on);

/* Test seam: true while a locked-game rejoin check under name waits for
 * its WinBolo.net result. */
bool transportUdpServerLockedSignInPendingForTest(const char *name);

/* Test seam: gives the waiting check under name the result WinBolo.net
 * would give. WinBolo.net verifies the key under the name the joiner asked
 * for, so the key is accepted only when keyOwner is that name; NULL is a
 * failed verify. Returns false when no check under name waits. */
bool transportUdpServerLockedSignInResultForTest(const char *name,
                                                 const char *keyOwner);

/* Test seam: makes the check under name lapse at this tick, so the next
 * JOIN from it is refused without running the whole wait. */
void transportUdpServerExpireLockedSignInForTest(const char *name);

/* Test seam: read a slot's high-ping enforcement tally. Deliberately NOT gated
 * on the slot being connected — the thing worth asserting is that a freed slot
 * carries no strikes into its next occupant. Any out pointer may be NULL.
 * No-op for an out-of-range slot. */
void transportUdpServerGetPingStrikesForTest(BYTE playerNum,
                                             uint8_t *outKickStrikes,
                                             uint8_t *outWarnStrikes,
                                             bool *outWarned,
                                             uint16_t *outLastEnforcedMs);

/* Writes "ip:port" for a connected player into out; returns false (and an
 * empty string) for an out-of-range slot or one with no UDP client (bots,
 * the in-process host). out must be non-NULL with outLen > 0. */
bool transportUdpServerGetClientAddrStr(BYTE playerNum, char *out, size_t outLen);

/* Check all connected clients and warn/kick for sustained high ping. */
void transportUdpServerEnforcePing(struct ServerSim *sim);

/* Kick a player by name (case-insensitive match). */
void transportUdpServerKickPlayer(struct ServerSim *sim, const char *playerName);

/* Resolve playerName to a connected human slot and make it the lobby
 * host. Returns true if a matching player was found and set. */
bool transportUdpServerSetHostByName(struct ServerSim *sim, const char *playerName);

/* Dispatcher-side hooks for the ranked-only commands. The full
 * bodies live in transport_udp_server.c because they touch
 * udpServer.clients[] state, winbolonet, and SDL threading. */
bool transportUdpServerStartBalanceRequest(struct ServerSim *sim,
                                           uint8_t teamSize,
                                           bool includeBots);
void transportUdpServerHandleWbnReauth(struct ServerSim *sim,
                                       BYTE slot,
                                       const char *token);

/* The tail of the above, once its client/verify comes back off the
 * WinBolo.net worker. Runs on the tick thread out of
 * winbolonetThreadDrainResults, for a result whose kind is
 * WBN_JOB_VERIFY. id names the job the reauth was queued as; the slot
 * and connection it was queued for are held in the server transport and
 * looked up from it. A result whose slot has since been freed or reused
 * is dropped. */
void udpServerApplyReauthResult(struct ServerSim *sim, uint32_t id,
                                int status, const char *response);

/* Lock/unlock the game to prevent new players from joining.
 * Broadcasts a server message event to all clients. */
void transportUdpServerSetLock(struct ServerSim *sim, bool locked);
bool transportUdpServerGetLock(void);

/* Broadcast a server message to all connected clients (for "say" command). */
void transportUdpServerSendServerMessage(const char *message);

/* Print player status to stdout (for "status" command).
 * If toFile is TRUE, also write to "status.txt". */
void transportUdpServerPrintStatus(bool toFile);

/* Check for client timeouts — safe to call in any server state.
 * Disconnects clients that haven't sent packets within CLIENT_TIMEOUT_TICKS. */
void transportUdpServerCheckTimeouts(struct ServerSim *sim);

/* Returns true if any flag in `active` (MAX_TANKS-sized boolean
 * array) is set for an index other than `exceptIdx`. Pure
 * function — no globals, no side effects. Used by the
 * UPLOAD_BEGIN and USE_LOCAL handlers to single-thread map
 * uploads through the sim's lone preview slot: letting two
 * clients race purely produces data-loss UX. Public so unit
 * tests can verify the predicate without seeding udpServer. */
bool lobbyAnyOtherUploadActive(const bool *active, int exceptIdx);

/* Reset per-client and per-slot state for a fresh game.  Marks every
 * connected client as needing a player-list refresh, flags map download
 * complete, and clears reliable / map event queue sequence numbers for
 * all slots.  Callers run this on the countdown→running transition
 * before publishing the CTRL_GAME_PHASE_RUNNING event so the resets
 * land before the codec encodes PACKET_GAME_START. */
void transportUdpServerOnGameStart(struct ServerSim *sim);

/* The transport's own monotonic tick counter — advances every call to
 * transportUdpServerRecv / transportUdpServerDrainRecvQueue regardless of
 * sim state.  Used by callers that need a "clock that never freezes"
 * (e.g. the lobby retransmit cadence in server_lifecycle.c, which can't
 * gate on sim->tick because that field stops advancing during countdown
 * and gameOver states). */
uint32_t transportUdpServerGetTickCount(void);

/* Bot Host. SetBotHostKey turns Bot Host connections on with this key (an
 * empty key turns them off) and hands the bot manager the hooks for seats
 * whose brains run on a host. PrintBotHosts writes one line per connected
 * host to stdout for the info and status commands. */
bool transportUdpServerSetBotHostKey(struct ServerSim *sim, const char *key);
/* -botpool: this server is in the bot pool (bot_host_pool.h) under key. It
 * registers with the tracker at host:port (port 0: the default) from the
 * game port socket, and takes the Bot Hosts that prove the key. A NULL or
 * empty host sets the key with no tracker (the unit tests). key NULL turns
 * the pool off. Only WinBoloDS calls it: a game hosted from a client is
 * never in a pool. False for a bad key, region or host. */
struct BotPoolKey;
bool transportUdpServerSetBotPool(struct ServerSim *sim, const char *host,
                                  uint16_t port,
                                  const struct BotPoolKey *key,
                                  uint8_t keyId, const char *region);
/* -bothosts: the Bot Hosts this server may use, "ip[:port],..." or a file of
 * them (see botHostAddrListLoad). The port is the host's listen port
 * (BOT_HOST_DEFAULT_LISTEN_PORT when left out). Turns Bot Host connections
 * on as a key does. False when the list cannot be read or a host name does
 * not resolve. */
bool transportUdpServerSetBotHostList(struct ServerSim *sim, const char *arg);
/* The players' own Bot Hosts (on unless -noplayerbothosts): each player is
 * sent a ticket, and the Bot Host inside that player's client joins with it
 * in place of a key. Turns Bot Host connections on as a key does. */
void transportUdpServerSetPlayerBotHosts(struct ServerSim *sim, bool on);
/* -bothostsonly: the server never runs bots itself. They run on players'
 * computers or in WinBoloBotHost programs, which can be on the server's
 * computer. The server's own slots stay 0 (dynamic slots too) and no bot
 * moves to the server. A bot with no Bot Host waits with no brain, its
 * tank braking (botManagerIsWaitingHost); in a running game one that no
 * host takes within -bothostsonly-wait is dropped from the game. Set before
 * the first tick; the bot manager's own switch is
 * botManagerSetNoLocalBrains. */
void transportUdpServerSetNoLocalBots(bool on);
bool transportUdpServerNoLocalBots(void);
/* With -bothostsonly, how many more bots the Bot Hosts have room for now,
 * less the bots that wait for one, for the bot a lobby Add Bot would make
 * on team (0: the join rule's team). It counts as the placement places: a
 * host that may run that bot (its brain, the lobby's AI setting, its init
 * tokens), not sitting out the game, and its slots as the lobby fills them,
 * dynamic slots with the bots it may take past its chosen limit. A host
 * still getting the brain files counts. A lobby Add Bot is refused at 0
 * (CMD_REJECT_NO_BOT_HOST). */
int  transportUdpServerNoLocalBotsRoom(struct ServerSim *sim, int team);
/* The server's own Bot Host child (src/server/ds_bot_child.c). Begin
 * makes a new secret of BOT_HOST_TICKET_LEN bytes (the child joins with
 * it, JOIN_BOT_HOST_DS_CHILD_MARK) and turns Bot Host connections on. False when no secret can be made.
 * End forgets the secret and drops the child: while the server still
 * wants it, its bots wait with no brain for a Bot Host (the restarted
 * child or another); when it does not, they come back in-process. GiveUp
 * is for a child that will not start again: the server no longer wants
 * it, so a bot still waiting gets its brain in-process, Bot Host
 * connections are on only when the key, the list or the players' own
 * hosts want them, and the join rate limit applies to this computer
 * again. Connected: the child is joined now. */
bool transportUdpServerDsChildBegin(struct ServerSim *sim,
                                    uint8_t *secretOut);
void transportUdpServerDsChildEnd(struct ServerSim *sim, const char *why);
void transportUdpServerDsChildGiveUp(struct ServerSim *sim);
/* The server's child is lost for this game (it ended by itself more than
 * BOT_HOST_CHILD_MAX_RESTARTS times, or could not start again after a
 * crash): it is dropped, and each bot still held for it leaves the game.
 * The server still wants the child: its next start, at the next game,
 * begins afresh. */
void transportUdpServerDsChildLost(struct ServerSim *sim, const char *why);
bool transportUdpServerDsChildConnected(void);
/* Lockstep with the child (bot_host_lockstep.h). After the snapshot send,
 * Arm keeps the input count of each seat the child runs. Before the next
 * sim tick, Wait takes packets until each of these seats sent a new move,
 * or until the wait time (-bothost-child-wait-ms; 0: no wait). A move
 * that comes later takes the late-input rule of every player (the jitter
 * buffer and the stall-advance). Wait returns the ms it waited. */
#define TRANSPORT_UDP_LOCKSTEP_WAIT_MS_DEFAULT 15
/* The most -bothost-child-wait-ms takes: below the 20 ms tick. */
#define TRANSPORT_UDP_LOCKSTEP_WAIT_MS_MAX 18
void transportUdpServerSetLockstepWaitMs(int ms);
int transportUdpServerGetLockstepWaitMs(void);
void transportUdpServerLockstepArm(struct ServerSim *sim);
double transportUdpServerLockstepWait(struct ServerSim *sim);
void transportUdpServerLockstepStats(uint32_t *armed, uint32_t *met,
                                     uint32_t *late, double *waitMs);
/* Placement: a host of smallSlots slots or fewer counts bias slots fewer,
 * so it fills a little later (-bothost-small-slots, -bothost-small-bias).
 * A negative value keeps that default (BOT_HOST_SMALL_SLOTS_DEFAULT,
 * BOT_HOST_SMALL_BIAS_DEFAULT in bot_host_link.h). */
void transportUdpServerSetBotHostPlacement(int smallSlots, double bias);
/* The lag rules of the bot placement (BotHostPlaceLag in bot_host_link.h):
 * refMs (0: lag not counted) and maxMs (0: no ceiling); below 0: the
 * default. */
void transportUdpServerSetBotHostLag(int refMs, int maxMs);
/* The overrun move of the bot placement (BotHostOverrunCfg in
 * bot_host_link.h). Each value below 0 keeps its default. */
typedef struct {
    double pct;          /* the target rate in percent; 0: the check is off */
    double emergencyPct; /* the emergency rate in percent; 0: no emergency */
    double gain;         /* the target rate part for each move of a bot */
    double stayFactor;   /* the stay time grows by this for each move */
    int staySecs;        /* the stay time after the first move */
    int windowSecs;      /* the time the rate is counted over */
    int stepSecs;        /* at most one move per host in this time */
    int stepMinSecs;     /* the shortest wait, for a rate far over */
    int freeBatch;       /* 1: low free CPU gives up to n bots a step */
    int freeSampleSecs;  /* the free CPU sample time */
    int freeHistorySecs; /* the free CPU history kept */
} BotHostOverrunFlags;
void transportUdpServerSetBotHostOverrun(const BotHostOverrunFlags *f);
/* Dynamic bot slots: BotHostDynamicFlags (bot_host_machine.h). */
void transportUdpServerSetBotHostDynamic(const BotHostDynamicFlags *f);
/* The free CPU percent the server keeps for its own bots, in place of
 * -bothost-raise-reserve-pct (0 to 100; other values are clamped). A
 * client that hosts the game in its own process sets it from the host's
 * Keep CPU free box. Bot Host programs keep -bothost-raise-reserve-pct.
 * Call with the server mutex held. */
void transportUdpServerSetOwnReserve(int pct);
/* Writes what the placement measured and chose into the round log (.wbv)
 * as log_BotHostData records (bothost_record.h). Off by default. */
void transportUdpServerSetBotHostRecord(bool on);
/* -bothost-spread-even: the old proportional spread of the bot placement,
 * which also moves bots between good hosts to even out their counts and
 * lag. Off by default: a bot stays where it runs well
 * (botHostPlaceRebalanceKeep in bot_host_link.h). */
void transportUdpServerSetBotHostSpreadEven(bool on);
/* -bothost-enforce-server-limit <0|1>: 1 (the default), the placement puts
 * no bot on the server past its own slots, and a bot past them moves to a
 * good Bot Host with a slot. No bot is held: with no such host every bot
 * runs on the server, and the players are told once that the bots may play
 * worse. 0, the placement puts bots on the server past its slots, as
 * before. */
void transportUdpServerSetBotHostEnforceServerLimit(bool on);
/* -bothost-code official|custom. Official (false, the default): the
 * server sends no brain file to any Bot Host and places a bot only on a host
 * whose install holds its brain, file for file, or, for a bot of the
 * server's default brain, on a host that runs its own installed brain for it
 * (CTRL_BOT_HOST_BRAIN_NOTE). Custom (true): hosts download the server's
 * brain files. */
void transportUdpServerSetBotHostCode(bool custom);
/* -bothost-nomove: no bot moves between places while a game runs; each bot
 * is placed once (BotHostNoMove in bot_host_link.h). Off by default. */
void transportUdpServerSetBotHostNoMove(bool on);
/* -bothost-slots name=N: the most slots Bot Host `name` (its listed name,
 * or the player's name for a player's own host) is given, locked for the
 * lobby. Once per host; several flags are allowed. False, with the reason
 * in err, for bad input. */
bool transportUdpServerAddBotHostSlots(const char *arg, char *err,
                                       size_t errSz);
/* The lobby's slot override of Bot Host row `row` (LST_BOT_HOST_SLOTS):
 * value 0 up to the slots the host reports, or 0xFF for none; player is
 * the player who set it. Only for a player's own host, by that player: a
 * dedicated host's Max bots is its own --slots-max. */
enum {
    BOT_HOST_SLOT_SET_OK = 0,
    BOT_HOST_SLOT_SET_LOCKED,    /* -bothost-slots locks the row */
    BOT_HOST_SLOT_SET_INVALID,   /* above the host's slots, or no such row */
    BOT_HOST_SLOT_SET_NOT_OWNER, /* only a player's own host, by that player */
    BOT_HOST_SLOT_SET_FLOOR,     /* below the row's slot floor: its extra
                                  * bots have no room elsewhere */
};
struct ServerSim;
int  serverBotHostSetSlotOverride(struct ServerSim *sim, int row, int value,
                                  int player);
void transportUdpServerPrintBotHosts(void);

/* -brain-debug session blocks, for the Bot Hosts' recordings: RecOpen when
 * a block opens (dir is "debug_sessions/<name>", tick the server tick),
 * RecClose when it closes. The hosts record their bots into a folder of the
 * same name and send it after the game; the server merges it into dir. */
void transportUdpServerRecOpen(const char *dir, uint32_t tick);
void transportUdpServerRecClose(void);
/* Console: "cleardebug" deletes debug_sessions/ except the open block and
 * tells every Bot Host, now and when it next connects, to delete its
 * recordings of this server. "brainmerge <session dir> <host dir>" merges a
 * host's recordings by hand. Each writes one line into msg; false on a
 * refusal or failure. */
bool transportUdpServerClearDebug(char *msg, size_t msgLen);
bool transportUdpServerBrainMerge(const char *sessionDir, const char *hostDir,
                                  char *msg, size_t msgLen);

/* Refresh the server's compressed map data and re-prime each connected
 * client for download (resend JOIN_ACCEPT, reset chunk tracking).
 * Callers run this before publishing CTRL_LOBBY_MAP_CHANGE so the
 * per-client prep work lands before the codec encodes the
 * PACKET_LOBBY_MAP_CHANGE notification through the subscriber path. */
void transportUdpServerOnLobbyMapChange(struct ServerSim *sim);

/* ── Round-log source ─────────────────────────────────────────────────
 * Where PACKET_ROUND_LOG_REQ gets its bytes.  The replay recorder
 * (server_dedicated_log.c) registers itself here at install time and the
 * transport calls only through this table, naming no recorder symbol.  That
 * direction matters: a direct call the other way would pull the recorder —
 * and the WinBolo.net upload it needs — into every target that links the
 * transport, including the unit tests, the gym and the fuzz harnesses.  With
 * no source registered the server answers ROUND_LOG_ERR_DISABLED, which is
 * the honest answer for a build with no recorder in it. */
typedef enum {
    ROUND_LOG_READ_OK = 0,
    ROUND_LOG_READ_NONE,       /* no completed round to serve             */
    ROUND_LOG_READ_TOO_LARGE,  /* over ROUND_LOG_MAX_BYTES; never read    */
    ROUND_LOG_READ_ERROR       /* stat / open / read / allocation failure */
} RoundLogReadResult;

typedef struct {
    /* Whether the last completed round may be served right now.  Asked on
     * every request rather than latched, so a policy that depends on runtime
     * state (whether WinBolo.net is running, say) tracks that state. */
    bool (*serveEnabled)(void);
    /* Read the last completed round's log.  On ROUND_LOG_READ_OK, *outBuf is
     * a malloc'd buffer of *outLen bytes the caller owns and frees, and
     * outName holds the log file's basename; nothing is written on any other
     * result.  The size is checked before the read, so a file over the cap
     * never enters memory. */
    RoundLogReadResult (*read)(uint8_t **outBuf, uint32_t *outLen,
                               char *outName, size_t outNameSize);
} RoundLogSource;

/* Install the round-log source, or clear it by passing NULL (or a table with
 * a NULL member).  The struct is copied, so the caller need not keep it
 * alive, and the registration outlives a transport create/destroy cycle. */
void transportUdpServerSetRoundLogSource(const RoundLogSource *src);

/* Broadcast PACKET_WBN_REKEY to every connected WBN-participating client
 * carrying the current server_key.  Called after each round-end
 * winbolonetBeginSession succeeds so still-connected clients can mint a
 * fresh player_key against the rotated session and re-auth via the
 * existing lobby-snapshot machinery.  No-op when WBN isn't running. */
void transportUdpServerBroadcastWbnRekey(struct ServerSim *sim);

/* Boot every connected client and bot, notifying real clients with
 * PACKET_SERVER_SHUTDOWN first so they leave cleanly. Used by the no-lobby
 * map-rotation path at a round boundary — the next round carries nobody
 * forward. */
void transportUdpServerDisconnectAll(struct ServerSim *sim);

/* Set a bot's name in the server transport client array so it appears
 * in lobby state/update broadcasts. Call after botManagerAddBot(). */
void transportUdpServerSetBotName(BYTE playerNum, const char *name);

/* Get a connected client's player name (NULL if slot invalid/disconnected). */
const char *transportUdpServerGetPlayerName(BYTE playerNum);

/* Set or clear clientSlot's mute bit for targetPlayer. Both indices are
 * bounds-checked against MAX_TANKS; a slot with no connected client is a
 * no-op. The mute is private to clientSlot — nothing about it is sent on
 * to the muted player. */
void transportUdpServerSetVoiceMute(BYTE clientSlot, BYTE targetPlayer,
                                    bool muted);

/* Read clientSlot's mute bitmask (0 for an invalid or disconnected slot).
 * Exists for the unit test — the fan-out and delivery paths read the field
 * directly. */
PlayerBitMap transportUdpServerGetVoiceMuteMask(BYTE clientSlot);

/* Turn voice forwarding on or off for the whole server. Off still drains
 * every client's voice ring — a client that sends anyway must not fill its
 * ring and stall — but forwards nothing and accepts nothing. Set once at
 * startup from ServerInstanceConfig.voiceMode, which turns it off only for
 * serverVoiceOff; a server that never calls this forwards voice. */
void transportUdpServerSetVoiceEnabled(bool enabled);

/* Read the cumulative voice segment counts: forwarded, dropped by the
 * per-tick per-client flood cap, and withheld from a recipient by the
 * concurrent-talker cap. Any out-param may be NULL. All are totals over every
 * slot, for measurement and for an operator diagnosing a client flooding the
 * voice channel.
 *
 * The last two count different events and are deliberately separate: a
 * dropped segment was refused on arrival and reached nobody, while a
 * talker-capped one was accepted and forwarded — just not to the recipients
 * already hearing their limit of simultaneous voices. It is therefore counted
 * once per recipient it was withheld from, not once per segment. */
void transportUdpServerGetVoiceStats(uint32_t *outAccepted,
                                     uint32_t *outDropped,
                                     uint32_t *outTalkerCapped);

/* Get a connected client's 2-char ISO country code (NULL if slot invalid
 * or disconnected). The pointer is into the transport's per-slot storage
 * — durable across serverSimResetGameWorld, which destroys the sim's
 * mirror in `players->item[i].location`. */
const char *transportUdpServerGetClientCountryCode(BYTE playerNum);

/* Get a connected client's clientType (CLIENT_TYPE_* constant) as
 * recorded at join time. Returns CLIENT_TYPE_UNKNOWN if slot invalid
 * or disconnected. Durable across serverSimResetGameWorld. */
uint8_t transportUdpServerGetClientType(BYTE playerNum);

/* Get a slot's connection id (0 if slot invalid or unassigned). */
uint64_t transportUdpServerGetClientConnId(BYTE playerNum);

/* Resolve the slot owning an inbound INPUT by its connection id. Returns the
 * matching connected slot, or -1 when connId is 0 or matches no slot (the
 * caller then falls back to an IP:port lookup). On a match from a source
 * address that differs from the slot's stored one, *outRehome is set true so
 * the caller re-homes the slot. A pure read of the client table — it does not
 * mutate, so the match-and-rehome decision is testable in isolation.
 *
 * A Bot Host bot connection (botSlot) is never re-homed: a match from another
 * address returns UDP_SERVER_CONN_ID_REFUSED, and the caller drops the packet
 * with no IP:port fallback. A connId is not a secret, and whoever a bot's
 * slot is re-homed to drives that bot's tank and is sent its snapshots. A
 * host whose address really changed loses the connection and the bot goes
 * back to the server. */
#define UDP_SERVER_CONN_ID_REFUSED (-2)
int transportUdpServerFindByConnId(const UdpServerClient *clients,
                                   uint64_t connId,
                                   const BoloAddr *fromAddr,
                                   bool *outRehome);

/* Send an INFO_RESPONSE packet to the tracker server so the game
 * appears in the server browser. */
void transportUdpServerSendTrackerUpdate(struct ServerSim *sim,
                                         const char *trackerAddr,
                                         unsigned short trackerPort);

/* Override the public address advertised in INFO_PACKET responses
 * (broadcast info requests + tracker updates).  Pass externalPort=0 (or
 * a NULL/empty externalIp) to revert to the internal port and zero
 * address.
 *
 * Used by the GUI host's UPnP/NAT-PMP path: once libplum reports the
 * external mapping, future INFO_PACKETs advertise the gateway's
 * external IP:port rather than the host's internal port (which
 * joiners on the public Internet can't reach). */
void transportUdpServerSetPublicAddress(const char *externalIp,
                                        unsigned short externalPort);

/* Send an 8-byte WBKA + game-token sentinel to the tracker over the
 * same socket the server is bound to, so the host's NAT mapping for
 * that source port stays alive between heavier tracker updates and
 * the tracker can disambiguate multiple games behind one NAT via the
 * (sourceIp, starttime) tuple. Sent to the tracker's IPv4 address and,
 * when the socket is dual stack, this machine has an IPv6 route and the
 * tracker has an IPv6 address, to that address too, so the tracker can
 * reach the server over either family. */
void transportUdpServerSendNatKeepalive(struct ServerSim *sim,
                                        const char *trackerAddr,
                                        unsigned short trackerPort);

/* Send an 8-byte PACKET_PUNCH_PROBE_REQUEST to the tracker on the
 * server's socket. The tracker replies (PACKET_PUNCH_PROBE_REPLY)
 * with the source IP:port it sees us as, so we can detect symmetric
 * NAT (libplum's external address vs the tracker's reflexive view)
 * and confirm bidirectional reachability before joiners attempt to
 * connect. Sent over IPv6 as well under the same conditions as the
 * keepalive; the tracker answers that one with PACKET_PUNCH_PROBE_REPLY6. */
void transportUdpServerSendPunchProbe(const char *trackerAddr,
                                      unsigned short trackerPort);

/* Send one punch packet per queued entry, throttled to roughly
 * PUNCH_BURST_INTERVAL ticks between sends. Called from the server
 * lifecycle tick. */
void transportUdpServerDrainPunchQueue(void);

/* Splice channel-delivered game events into `events` ahead of the map-tail
 * events staged at [tailStart, tailStart+tailCount), preserving game-then-map
 * order. Counts are clamped to `cap` so the splice never indexes past
 * events[cap]. Returns the new total event count. */
int spliceGameEventsBeforeTail(GameEvent *events, int tailStart, int tailCount,
                               const GameEvent *chan, int chanCount, int cap);

/* ── Test-only channel-mux scaffolding ───────────────────────────────────
 * Honest access to the parallel reliable-ordered channel layer (channel_mux.c)
 * for the loopback channel integration test.  Reliable game events now ride
 * channel 0 (CHANNEL_GAME); the other channels still run empty.
 *   *Send:    queue a whole message on a slot/channel's send side.
 *   *Receive: pop the next in-order message off a channel's receive side.
 *   *Stats:   read receive-side expectedSeq, send-side ackedSeq, and the
 *             running count of channel frames consumed on that endpoint.
 *   *PendingRemove: read a slot's deferred-disconnect flag (set when a
 *             channel send overflows mid-tick, cleared by the removal drain). */
bool transportUdpServerChannelTestSend(int slot, uint8_t ch,
                                       const uint8_t *msg, uint16_t len);
bool transportUdpServerTestPendingRemove(int slot);
/* Read a slot's liveness clock — the transport tick at which the server last
 * received anything from that client, which transportUdpServerCheckTimeouts
 * measures the disconnect against. A test watches it across a known-quiet
 * window to tell which inbound packets refresh it. 0 for an out-of-range or
 * unconnected slot, so a dropped slot is distinguishable from a stale one. */
uint32_t transportUdpServerTestLastReceivedTick(int slot);
/* Read the server address a connected slot's sends go out from (its stored
 * localAddr). False, with *out cleared, for an out-of-range or unconnected
 * slot. */
bool transportUdpServerTestClientLocalAddr(int slot, BoloAddr *out);
/* Read a slot's server-side join-download-complete flag. The client reports
 * CONNECTED once it has the full map, but the server only flips this once the
 * download's bytes are acked back on CHANNEL_BULK — a round-trip later. A test
 * that drives the real game-event producer must wait on this, not just on the
 * client's connect state, or the producer skips the slot as still-downloading. */
bool transportUdpServerTestDownloadComplete(int slot);
/* Read a slot's own voice counters: segments it sent that the pump accepted,
 * segments it sent that the per-tick credit dropped, and frames forwarded to
 * it as a recipient. Any out-param may be NULL; all read 0 for an
 * out-of-range slot. */
void transportUdpServerTestVoiceSlotStats(int slot, uint32_t *outAccepted,
                                          uint32_t *outDropPerTickCap,
                                          uint32_t *outForwarded);
/* Stage one terrain change for a slot as a real tick does: mutate the live
 * server map, write the tile into every slot's copy of the terrain (so the
 * checksum each client is sent tracks the change), and enqueue an
 * EVENT_MAP_CHANGE into the slot's map-event hold queue, so it flows through
 * the real hold → tagged channelSend(CHANNEL_MAP) drain. Call between ticks. */
bool transportUdpServerTestAddMapEvent(ServerSim *sim, int slot, uint8_t x,
                                       uint8_t y, uint8_t terrain);
/* How many map events a slot's queue has ever been given, and whether any of
 * them was for a given square. Both read the queue the drain writes, so a test
 * can tell "this client was sent that change" from "this client was not" —
 * what the viewport cull turns on. The square lookup scans the whole ring, so
 * it still answers for events already sent and acked. */
uint32_t transportUdpServerTestMapQueueCount(int slot);
bool transportUdpServerTestMapQueueHasSquare(int slot, uint8_t x, uint8_t y);
/* How much of that queue the snapshot drain still owes the map channel. The
 * count above is cumulative (everything the slot was ever given); this is the
 * live depth, which a full send window holds above zero until acks free it. */
uint32_t transportUdpServerTestMapQueueOutstanding(int slot);
/* Queue one whole game event on a slot's reliable game channel (CHANNEL_GAME),
 * as the real producer does — lets a test stage a distinguishable ch0 event
 * (e.g. one left unacked across game start). False on a bad slot/event or a
 * full window. */
bool transportUdpServerTestAddGameEvent(int slot, const GameEvent *ev);
/* Queue one whole game event on a slot's best-effort effect channel
 * (CHANNEL_GAME_EFFECT), as the real producer does for an ephemeral event —
 * lets a test stage the sound/explosion burst a busy tick raises. Returns what
 * the enqueue reported: false on a bad slot/event or an oversized segment. A
 * full ring still returns true (the oldest pending segment is dropped to make
 * room), so read channelGetBestEffortStats for that loss. */
bool transportUdpServerTestAddEffectEvent(int slot, const GameEvent *ev);
/* Fabricate a connected slot with a fresh channel mux so a server unit test can
 * drive transportUdpServerOnGameStart over two distinct slots without sockets. */
void transportUdpServerTestForceConnect(int slot, BYTE playerNum);
/* Decode the CTRL_CHANNEL_RESET this slot has queued on CHANNEL_CONTROL into its
 * two channel baselines. False if none is queued / it fails to decode. */
bool transportUdpServerTestPeekChannelReset(int slot, uint32_t *ch0Baseline,
                                            uint32_t *ch1Baseline);
void transportUdpServerChannelTestStats(int slot, uint8_t ch,
                                        uint32_t *expectedSeq,
                                        uint32_t *ackedSeq,
                                        uint32_t *framesRx);
bool transportUdpClientChannelTestReceive(Transport *t, uint8_t ch,
                                          uint8_t *out, uint16_t *outLen);
void transportUdpClientChannelTestStats(Transport *t, uint8_t ch,
                                        uint32_t *expectedSeq,
                                        uint32_t *ackedSeq,
                                        uint32_t *framesRx);
/* Begin a real map resync now (fresh generation + request), bypassing the
 * checksum-mismatch trigger; the server accept + blob install advance
 * installedMapGen as the harness pumps. Returns false if one is already
 * outstanding. */
bool transportUdpClientTestBeginResync(Transport *t);
/* Overwrite the map-event ack the client stamps into every InputPacket. A
 * real client leaves it at its initial 1 for the life of the connection —
 * map events ride CHANNEL_MAP with their own acks — so the only way to put
 * any other value on the wire is this seam. A test uses it to prove the
 * server's hold-buffer cursor is owned by its own drain and not by whatever
 * a client claims. */
void transportUdpClientTestSetMapEventAck(Transport *t, uint32_t ack);
/* Read installedMapGen (the generation gate floor) and mapResyncCount
 * (cumulative successful installs). */
void transportUdpClientTestMapState(Transport *t, uint32_t *installedMapGen,
                                    uint32_t *mapResyncCount);
/* Drive the real resync finalize on a caller-supplied blob (arming the resync
 * precondition with a fresh generation). A corrupt blob must leave
 * installedMapGen/mapResyncCount unchanged; a valid one advances them. Returns
 * false on bad args or allocation failure. */
bool transportUdpClientTestFinalizeResync(Transport *t, const BYTE *buf, int len);
/* Read the resync debounce state: whether a resync is in flight and the
 * consecutive-mismatch streak that gates a new request. */
void transportUdpClientTestResyncState(Transport *t, bool *resyncActive,
                                       uint32_t *mismatchStreak);
#if WB_ENABLE_NETIMPAIR
void transportUdpClientTestUploadTimeout(Transport *t);
void transportUdpClientTestDropUploadReply(Transport *t, uint8_t packet_type);
/* True while a bot-name catalogue answer is part way in on CHANNEL_BULK. */
bool transportUdpClientTestBotPoolArriving(Transport *t);
/* Drop the next `count` inbound packets of packet_type before the client
 * processes them, as if the server's datagrams were lost on the wire. Other
 * packet types pass. DropNextLeft reads how many drops are still pending, so
 * a test can check the drop really happened. */
void transportUdpClientTestDropNext(Transport *t, uint8_t packet_type,
                                    int count);
int  transportUdpClientTestDropNextLeft(Transport *t);
/* The same for outbound packets: drop the next `count` datagrams of
 * packet_type the client sends, as if they were lost on the way to the
 * server. */
void transportUdpClientTestDropNextOut(Transport *t, uint8_t packet_type,
                                       int count);
int  transportUdpClientTestDropNextOutLeft(Transport *t);
/* Lockstep for a loopback test. WireSent reads how many datagrams the client
 * has put on the wire to the server, for the harness to compare with
 * transportUdpServerRecvSeenCount. ExpectRx hands the client the server's
 * transportUdpServerWireSentCount: the client's next read then waits for any
 * of those datagrams still on the way. Single client only, since the server
 * count is for every peer. 0 turns the wait off. */
uint32_t transportUdpClientTestWireSent(Transport *t);
void     transportUdpClientTestExpectRx(Transport *t, uint32_t serverSent);
/* Hand the client a clock of the caller's own instead of SDL_GetTicks. Two
 * things read it and they have to agree: the impairment layer's delivery
 * times, and the client's own round-trip measurement (the PING stamp and the
 * PONG that subtracts it). net_impair.c takes nowMs as a parameter and reads
 * no clock itself, so a caller that advances a counter a fixed amount per
 * tick makes a delay= spec deliver on an exact tick count, cost no real time,
 * and be the round trip the client then measures across it. Process wide, and
 * it covers both directions (impairIn and impairOut) on every client in the
 * process. NULL restores the wall clock. The command queue's resend timer
 * reads it as well, so a resend costs a fixed number of ticks. Nothing else
 * moves — join retries, the lobby-alone timer and the upload pump keep
 * SDL_GetTicks. */
void transportUdpClientSetVirtualClock(uint64_t (*fn)(void));
#endif
/* Read a connected spectator's armed seed blob (the spectator-owned copy of the
 * delayed ring keyframe). Returns the blob pointer with *outLen set to its
 * length and *outKind to the in-flight BulkSender kind (BULK_KIND_SPEC_SEED once
 * armed); NULL when the slot is invalid, disconnected, or not yet seeded.
 * outLen / outKind may be NULL. The pointer is freed when the seed completes. */
const uint8_t *transportUdpServerGetSpectatorSeed(int s, uint32_t *outLen,
                                                  uint8_t *outKind);
/* Read a connected spectator's forward-feed cursor: *outSeq = lastEmittedSeq
 * (the highest ring recordSeq emitted as a forward record) and *outKind = the
 * in-flight BulkSender kind (BULK_KIND_SPEC_RECORD once the feed has armed a
 * record). Returns false when the slot is invalid or disconnected; outSeq /
 * outKind may be NULL. */
bool transportUdpServerGetSpectatorFeedSeq(int s, uint32_t *outSeq,
                                           uint8_t *outKind);
/* Read a connected spectator's cold-start countdown state: returns true while
 * the spectator is waiting for the delayed ring to accumulate specDelayTicks of
 * history (no seed armed yet), with *outRemaining set to the ticks still owed;
 * false once it has transitioned to the normal seed, or when the slot is
 * invalid / disconnected. outRemaining may be NULL. */
bool transportUdpServerGetSpectatorCountdown(int s, uint32_t *outRemaining);
/* Test-only: mark a connected spectator's whole CHANNEL_BULK send window acked,
 * simulating a peer that keeps up so the seed completes and the forward feed's
 * window keeps draining without a real spectator channel endpoint. */
void transportUdpServerTestSpectatorAckBulk(int s);
/* Read a spectator's CHANNEL_CONTROL send sequence (nextSeq). The deliver
 * allowlist (serverSpectatorDeliverControl) is the only bus writer of that
 * channel for a live spectator, so a test can publish one control event and
 * check whether this advanced (event passed) or held (event dropped). Outside
 * the bus the server also writes the countdown, a channel reset on a lobby map
 * re-arm, and CTRL_PAUSE_STATE when the pause state changes (or a spectator
 * connects while a pause is on) and every 2 seconds while the game is
 * paused; with no pause on and no map change, those leave it alone. Returns 0 for an invalid slot. */
uint32_t transportUdpServerGetSpectatorControlSeq(int s);

/* Player-slot peer of the above: read a connected client's CHANNEL_CONTROL
 * send sequence (nextSeq). udpClientDeliverControl is the only writer, so a
 * test can publish one control event and check whether this advanced (the
 * per-recipient filters passed it) or held (filtered). Returns 0 for an
 * invalid slot. */
uint32_t transportUdpServerGetClientControlSeq(int slot);

/* Read how many map events have been dropped for a player slot because that
 * client's reliable map-event queue was full. A non-zero value means the
 * slot's copy of the terrain is deliberately stale for the dropped squares
 * until the catch-up sweep pays them back. Counted per connection: the join
 * that resets the slot's queue resets this too. Returns 0 for an invalid
 * slot. */
uint32_t transportUdpServerGetMapEventDrops(int slot);

/* Read how many map-download re-asks have been refused for a player slot for
 * arriving inside MAP_REASK_MIN_TICKS of the last one the server acted on. A
 * re-ask restarts the whole download — recompress, re-accept, re-base, stream
 * again — so this counts the times one client was stopped from driving that
 * work in a loop. Counted per connection: the join that resets the slot
 * resets this too. Returns 0 for an invalid slot. */
uint32_t transportUdpServerGetMapReaskThrottled(int slot);

/* True when spectator slot s is a live control-bus subscriber (lobby/countdown),
 * false when it is a delayed-ring reader or the slot is out of range. Lets a
 * test observe the live↔delayed cutover. */
bool transportUdpServerGetSpectatorLive(int s);

#endif /* TRANSPORT_UDP_H */
