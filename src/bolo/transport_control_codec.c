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
 *Name:          Transport Control Codec
 *Filename:      transport_control_codec.c
 *Author:        John Morrison
 *Purpose:
 *  Encoder table (keyed by ControlEventType) and decoder
 *  table (keyed by wire packet type) for ControlEvent.
 *
 *  Each variant has two flavors:
 *    - encodeFooBody / decodeFooBody — body-only, no
 *      PacketHeader. Drives the reliable carrier path
 *      indexed by ControlEventType (s_bodyEncoders /
 *      s_bodyDecoders).
 *    - encodeFoo / decodeFoo — legacy full-packet form
 *      used by the still-direct-send code paths. Each
 *      encoder wrapper packs the PacketHeader and (for
 *      alliance) the sub-type discriminator, then delegates
 *      to the body sibling. Wire output is byte-identical
 *      to the pre-split code.
 *
 *  Above every encodeFooBody is a one-line classification
 *  of how its body uses the `recipient` argument. The
 *  carrier path encodes lazily at send time against the
 *  recipient's then-current state, so anything mutable
 *  matters.
 *********************************************************/

#include "transport_control_codec.h"
#include "lobby_bot_pools.h"   /* LOBBY_BOT_CATALOG_WIRE_MAX */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../winbolonet/winbolonet_core.h" /* winbolonetKeyIsValid */
#include "channel_mux.h"   /* CHANNEL_CONTROL_SEG — the scenario rules
                            * fragment is pinned against it below */
#include "control_event.h"
#include "bot_host_cpu.h"   /* botHostCpuFromWire */
#include "netpacks.h"
#include "pause_state.h"   /* SIM_PAUSE_FLAG_* — the pause state's flags */
#include "player_flags.h"  /* CLIENT_TYPE_COUNT / CLIENT_TYPE_UNKNOWN */
#include "transport_udp_internal.h"

/* What one control event's BODY may occupy, which is the ceiling that decides
 * whether it is delivered at all.
 *
 * Two framings reach this file and they are not the same size. The wrapper
 * encoders write a packet — an 8-byte packet header and then the body — and
 * MAX_CONTROL_PACKET (1400, a buffer bound, not the UDP_MAX_SEND cap on what
 * goes on the wire) bounds that. The body encoders write into a
 * channel segment instead: udp_server_control.c hands one
 * CHANNEL_CONTROL_SEG bytes less the channel frame's type(1) and bodyLen(2),
 * and a body that does not fit is logged and dropped there with nothing said
 * to the client. That is 1021, 379 less than MAX_CONTROL_PACKET, so a variant
 * measured against the datagram alone can pass every assert in this file and
 * still never arrive.
 *
 * Every variant that rides the control channel is held against this below,
 * beside the datagram assert it already had. Both are kept: the datagram
 * framing is real for the paths that use it, and the segment is the tighter
 * of the two, so a variant that clears the segment clears both. */
#define CONTROL_BODY_MAX (CHANNEL_CONTROL_SEG - 3)

/* ================================================================
 * Encoders — paired body + full-packet wrapper for each variant.
 *
 * Signature (both body and wrapper):
 *   (const ControlEvent *evt,
 *    const struct UdpServerClient *recipient,
 *    uint8_t *buf, size_t bufCap, size_t *outLen)
 *
 * Wrappers preserve today's wire layout. Body encoders write only
 * the post-header bytes; for the three alliance siblings the body
 * also drops the sub-type discriminator (the carrier byte is
 * authoritative in the reliable path).
 * ================================================================ */

/* PACKET_ALLIANCE_UPDATE shares one wire shape across the three
 * sub-events: [header 8][event 1][fromPlayer 1][toPlayer 1].  For
 * LEAVE the third byte is unused on the wire and on the decode side.
 * The body-only flavor drops the leading event byte (the carrier's
 * ControlEventType already discriminates request/accept/leave). */
#define ALLIANCE_UPDATE_PAYLOAD 3
#define ALLIANCE_BODY_PAYLOAD   2
/* ACCEPT and LEAVE carry one byte more: the announce policy's quiet answer,
 * appended after the pair so neither existing field moves. A REQUEST is not a
 * newswire fact and keeps the two-byte body. */
#define ALLIANCE_QUIET_BODY_PAYLOAD 3
/* CTRL_ALLIANCE_RESET — full matrix carried as MAX_TANKS×uint16_t bigendian
 * (per-player ally bitmap). Discriminator byte ALLIANCE_EVENT_RESET prefixes
 * the wire-packet payload; the body-only flavor (reliable carrier) drops
 * the discriminator the same way ACCEPT/LEAVE bodies do. */
#define ALLIANCE_RESET_BODY_PAYLOAD   (2 * MAX_TANKS)
#define ALLIANCE_RESET_WIRE_PAYLOAD   (1 + ALLIANCE_RESET_BODY_PAYLOAD)

/* recipient: safe — ignored. */
static EncodeResult encodeAllianceRequestBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < ALLIANCE_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    buf[0] = evt->u.allianceRequest.fromPlayer;
    buf[1] = evt->u.allianceRequest.toPlayer;
    *outLen = ALLIANCE_BODY_PAYLOAD;
    return ENCODE_OK;
}

static EncodeResult encodeAllianceRequest(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    const size_t needed = PACKET_HEADER_SIZE + ALLIANCE_UPDATE_PAYLOAD;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_ALLIANCE_UPDATE, 0);
    buf[PACKET_HEADER_SIZE] = ALLIANCE_EVENT_REQUEST;
    size_t bodyLen = 0;
    EncodeResult r = encodeAllianceRequestBody(
        evt, recipient,
        buf + PACKET_HEADER_SIZE + 1,
        bufCap - PACKET_HEADER_SIZE - 1, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + 1 + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeAllianceAcceptBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)recipient;
    if (bufCap < ALLIANCE_QUIET_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    buf[0] = evt->u.allianceAccept.acceptedBy;
    buf[1] = evt->u.allianceAccept.newMember;
    buf[2] = evt->u.allianceAccept.quiet;
    *outLen = ALLIANCE_QUIET_BODY_PAYLOAD;
    return ENCODE_OK;
}

static EncodeResult encodeAllianceAccept(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    const size_t needed = PACKET_HEADER_SIZE + 1 + ALLIANCE_QUIET_BODY_PAYLOAD;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_ALLIANCE_UPDATE, 0);
    buf[PACKET_HEADER_SIZE] = ALLIANCE_EVENT_ACCEPT;
    size_t bodyLen = 0;
    EncodeResult r = encodeAllianceAcceptBody(
        evt, recipient,
        buf + PACKET_HEADER_SIZE + 1,
        bufCap - PACKET_HEADER_SIZE - 1, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + 1 + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeAllianceLeaveBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (bufCap < ALLIANCE_QUIET_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    buf[0] = evt->u.allianceLeave.playerNum;
    buf[1] = 0; /* unused for leave — preserved for wire compat */
    buf[2] = evt->u.allianceLeave.quiet;
    *outLen = ALLIANCE_QUIET_BODY_PAYLOAD;
    return ENCODE_OK;
}

static EncodeResult encodeAllianceLeave(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    const size_t needed = PACKET_HEADER_SIZE + 1 + ALLIANCE_QUIET_BODY_PAYLOAD;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_ALLIANCE_UPDATE, 0);
    buf[PACKET_HEADER_SIZE] = ALLIANCE_EVENT_LEAVE;
    size_t bodyLen = 0;
    EncodeResult r = encodeAllianceLeaveBody(
        evt, recipient,
        buf + PACKET_HEADER_SIZE + 1,
        bufCap - PACKET_HEADER_SIZE - 1, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + 1 + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeAllianceResetBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (bufCap < ALLIANCE_RESET_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    for (int i = 0; i < MAX_TANKS; i++) {
        packU16(buf + 2 * i, evt->u.allianceReset.allies[i]);
    }
    *outLen = ALLIANCE_RESET_BODY_PAYLOAD;
    return ENCODE_OK;
}

static EncodeResult encodeAllianceReset(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    const size_t needed = PACKET_HEADER_SIZE + ALLIANCE_RESET_WIRE_PAYLOAD;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_ALLIANCE_UPDATE, 0);
    buf[PACKET_HEADER_SIZE] = ALLIANCE_EVENT_RESET;
    size_t bodyLen = 0;
    EncodeResult r = encodeAllianceResetBody(
        evt, recipient,
        buf + PACKET_HEADER_SIZE + 1,
        bufCap - PACKET_HEADER_SIZE - 1, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + 1 + bodyLen;
    return ENCODE_OK;
}

/* PACKET_PLAYER_JOINED wire format:
 *   [header 8] [pNum 1] [name PACKET_MAX_PLAYER_NAME] [cc 2]
 *   [clientType 1] [clientFlags 1] [numAllies 1] [ally 1 × numAllies]
 *   [quiet 1]
 * The trailing numAllies/allies pair is an additive change from the
 * pre-codec wire format — receiving clients now have the join's full
 * alliance bitmap on the wire from the join event itself. quiet sits after
 * the variable-length ally list, which numAllies already sizes. */

/* recipient: safe — ignored. */
static EncodeResult encodePlayerJoinBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    BYTE numAllies = evt->u.playerJoin.numAllies;
    if (numAllies > MAX_TANKS) numAllies = MAX_TANKS;
    const size_t needed = 1 + PACKET_MAX_PLAYER_NAME + 2 + 1 + 1 + 1 + numAllies + 1;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.playerJoin.playerNum;
    memset(buf + pos, 0, PACKET_MAX_PLAYER_NAME);
    {
        size_t nameLen = strnlen(evt->u.playerJoin.name, PACKET_MAX_PLAYER_NAME - 1);
        if (nameLen > 0) memcpy(buf + pos, evt->u.playerJoin.name, nameLen);
    }
    pos += PACKET_MAX_PLAYER_NAME;
    buf[pos++] = (uint8_t)evt->u.playerJoin.country[0];
    buf[pos++] = (uint8_t)evt->u.playerJoin.country[1];
    buf[pos++] = evt->u.playerJoin.clientType;
    buf[pos++] = evt->u.playerJoin.clientFlags;
    buf[pos++] = numAllies;
    if (numAllies > 0) {
        memcpy(buf + pos, evt->u.playerJoin.allies, numAllies);
        pos += numAllies;
    }
    buf[pos++] = evt->u.playerJoin.quiet;
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodePlayerJoin(const ControlEvent *evt,
                                     const struct UdpServerClient *recipient,
                                     uint8_t *buf, size_t bufCap,
                                     size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_PLAYER_JOINED, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodePlayerJoinBody(evt, recipient,
                                          buf + PACKET_HEADER_SIZE,
                                          bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_PLAYER_LEFT wire format:
 *   [header 8] [playerNum 1] [name PACKET_MAX_PLAYER_NAME (NUL-padded)]
 *   [cc 2] [quiet 1] */

/* recipient: safe — ignored. */
static EncodeResult encodePlayerLeaveBody(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    (void)recipient;
    const size_t needed = 1 + PACKET_MAX_PLAYER_NAME + 2 + 1;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.playerLeave.playerNum;
    memset(buf + pos, 0, PACKET_MAX_PLAYER_NAME);
    {
        size_t nameLen = strnlen(evt->u.playerLeave.name, PACKET_MAX_PLAYER_NAME - 1);
        if (nameLen > 0) memcpy(buf + pos, evt->u.playerLeave.name, nameLen);
    }
    pos += PACKET_MAX_PLAYER_NAME;
    buf[pos++] = (uint8_t)evt->u.playerLeave.country[0];
    buf[pos++] = (uint8_t)evt->u.playerLeave.country[1];
    buf[pos++] = evt->u.playerLeave.quiet;
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodePlayerLeave(const ControlEvent *evt,
                                      const struct UdpServerClient *recipient,
                                      uint8_t *buf, size_t bufCap,
                                      size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_PLAYER_LEFT, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodePlayerLeaveBody(evt, recipient,
                                           buf + PACKET_HEADER_SIZE,
                                           bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_NAME_CHANGE wire format:
 *   [header 8] [playerNum 1] [newName PACKET_MAX_PLAYER_NAME (NUL-padded)]
 *   [quiet 1]
 * The client-to-server rename command is a different encoder
 * (transport_command_codec.c) and carries no quiet byte: a request is not a
 * fact, and the answer is stamped on the broadcast the server sends back. */

/* recipient: safe — ignored. */
static EncodeResult encodePlayerNameBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    const size_t needed = 1 + PACKET_MAX_PLAYER_NAME + 1;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    buf[0] = evt->u.playerName.playerNum;
    memset(buf + 1, 0, PACKET_MAX_PLAYER_NAME);
    {
        size_t nameLen = strnlen(evt->u.playerName.name, PACKET_MAX_PLAYER_NAME - 1);
        if (nameLen > 0) memcpy(buf + 1, evt->u.playerName.name, nameLen);
    }
    buf[1 + PACKET_MAX_PLAYER_NAME] = evt->u.playerName.quiet;
    *outLen = needed;
    return ENCODE_OK;
}

static EncodeResult encodePlayerName(const ControlEvent *evt,
                                     const struct UdpServerClient *recipient,
                                     uint8_t *buf, size_t bufCap,
                                     size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_NAME_CHANGE, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodePlayerNameBody(evt, recipient,
                                          buf + PACKET_HEADER_SIZE,
                                          bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_LOBBY_UPDATE wire format (variable length):
 *   [header 8] [playerNum 1] [connected 1]
 *   If connected:
 *     [nameLen 1] [name nameLen bytes] [teamNumber 1] [ready 1]
 *     [isBot 1] [pingMs 2 BE] [cc 2] [clientType 1] [clientFlags 1]
 *     [startIdx 1] [fielded 1] */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbySlotBody(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    (void)recipient;
    const ClientLobbySlot *slot = &evt->u.lobbySlot.slot;
    size_t nameLen = 0;
    if (slot->connected) {
        nameLen = strnlen(slot->playerName, PACKET_MAX_PLAYER_NAME - 1);
    }
    const size_t needed = 1 + 1
                          + (slot->connected ? (1 + nameLen + 1 + 1 + 1 + 2 + 2 + 1 + 1 + 1 + 1) : 0);
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.lobbySlot.playerNum;
    buf[pos++] = slot->connected ? 1 : 0;
    if (slot->connected) {
        buf[pos++] = (uint8_t)nameLen;
        if (nameLen > 0) {
            memcpy(buf + pos, slot->playerName, nameLen);
            pos += nameLen;
        }
        buf[pos++] = slot->teamNumber;
        buf[pos++] = slot->ready ? 1 : 0;
        buf[pos++] = slot->isBot ? 1 : 0;
        buf[pos++] = (uint8_t)(slot->pingMs >> 8);
        buf[pos++] = (uint8_t)(slot->pingMs & 0xFF);
        buf[pos++] = (uint8_t)slot->countryCode[0];
        buf[pos++] = (uint8_t)slot->countryCode[1];
        buf[pos++] = slot->clientType;
        buf[pos++] = slot->clientFlags;
        buf[pos++] = slot->startIdx;
        buf[pos++] = slot->fielded ? 1 : 0;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodeLobbySlot(const ControlEvent *evt,
                                    const struct UdpServerClient *recipient,
                                    uint8_t *buf, size_t bufCap,
                                    size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_UPDATE, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbySlotBody(evt, recipient,
                                         buf + PACKET_HEADER_SIZE,
                                         bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* CTRL_SPECTATOR_SLOT body wire format (variable length):
 *   [specIdx 1] [connected 1]
 *   If connected:
 *     [nameLen 1] [name nameLen bytes] [cc0 1] [cc1 1]
 *     [clientType 1] [clientFlags 1]
 * Delivered body-only on CHANNEL_CONTROL; there is no full-packet
 * wrapper or PACKET_* type for this event. */

/* recipient: safe — ignored. */
static EncodeResult encodeSpectatorSlotBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    const ClientSpectatorSlot *slot = &evt->u.spectatorSlot.slot;
    size_t nameLen = 0;
    if (slot->connected) {
        nameLen = strnlen(slot->playerName, PACKET_MAX_PLAYER_NAME - 1);
    }
    const size_t needed = 1 + 1
                          + (slot->connected ? (1 + nameLen + 1 + 1 + 1 + 1) : 0);
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.spectatorSlot.specIdx;
    buf[pos++] = slot->connected ? 1 : 0;
    if (slot->connected) {
        buf[pos++] = (uint8_t)nameLen;
        if (nameLen > 0) {
            memcpy(buf + pos, slot->playerName, nameLen);
            pos += nameLen;
        }
        buf[pos++] = (uint8_t)slot->countryCode[0];
        buf[pos++] = (uint8_t)slot->countryCode[1];
        buf[pos++] = slot->clientType;
        buf[pos++] = slot->clientFlags;
    }
    *outLen = pos;
    return ENCODE_OK;
}

/* CTRL_SPECTATOR_CHAT body wire format (variable length):
 *   [specIdx 1] [msgLen 1] [msg msgLen bytes]
 * msgLen is a single byte (room for 255), but the encoder clamps the message
 * to PACKET_MAX_CHAT_MESSAGE (128). Delivered body-only on CHANNEL_CONTROL; there
 * is no full-packet wrapper or PACKET_* type for this event. */

/* recipient: safe — ignored. */
static EncodeResult encodeSpectatorChatBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    size_t msgLen = evt->u.spectatorChat.bodyLen;
    if (msgLen > PACKET_MAX_CHAT_MESSAGE) msgLen = PACKET_MAX_CHAT_MESSAGE;
    const size_t needed = 1 + 1 + msgLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.spectatorChat.specIdx;
    buf[pos++] = (uint8_t)msgLen;
    if (msgLen > 0) {
        memcpy(buf + pos, evt->u.spectatorChat.body, msgLen);
        pos += msgLen;
    }
    *outLen = pos;
    return ENCODE_OK;
}

/* PACKET_LOBBY_SETTINGS wire format:
 *   [header 8] [mapName MAP_STR_SIZE] [gameType 1] [hiddenMines 1]
 *   [aiType 1] [gameLength 4 BE] [pillCount 1] [baseCount 1]
 *   [startCount 1] [mapSkipAvailable 1] [netStat 1] [hasLobby 1]
 *   [openHost 1] [autoLockOnGameStart 1] [serverLocks 4 BE]
 *   [ranked 1] [allowNewPlayers 1] [wbnAvailable 1] [uploadPolicy 1]
 *   [scriptUploadPolicy 1] [scriptSharing 1] [lobbyStartDelay 4 BE]
 *   [hostSlot 1]
 *   [pillView 1] [baseView 1] [allyView 1]
 *   [pillDecay 2 BE] [baseDecay 2 BE] [allyDecay 2 BE]
 *   [classicMode 1] [alliesInTrees 1] [voiceMode 1]
 *   [overviewWindow 1] [lineOfSight 1] [smartPingsOff 1] [modsOff 1]
 *   [positionalSound 1] [pillsStartHeated 1] [heatedPillCount 1]
 *   [pausesPerPlayer 1] [hostBotCapacity 1]
 *
 * A new field goes where it belongs in the layout, and every field
 * after it moves; the sender and the receiver are built from the same
 * source. The decoder still reads each trailing field only when the
 * body is long enough to hold it, and leaves one it does not reach at
 * its default, so a short body is never read past its end.
 * serverLocks is packed big-endian with packU32, matching every other
 * multi-byte field in the codec. */
#define LOBBY_SETTINGS_WIRE_PAYLOAD_BASE \
    (MAP_STR_SIZE + 1 + 1 + 1 + 4 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 4)
/* Trailing optional tail: ranked(1) + allowNewPlayers(1) + wbnAvailable(1)
 * + uploadPolicy(1) + scriptUploadPolicy(1) + scriptSharing(1)
 * + lobbyStartDelay(4)
 * + hostSlot(1) + three view
 * policies(3) + three view decay seconds(6) + classicMode(1)
 * + alliesInTrees(1) + voiceMode(1) + overviewWindow(1) + lineOfSight(1)
 * + smartPingsOff(1) + modsOff(1) + positionalSound(1)
 * + pillsStartHeated(1) + heatedPillCount(1) + pausesPerPlayer(1)
 * + hostBotCapacity(1). */
#define LOBBY_SETTINGS_WIRE_PAYLOAD \
    (LOBBY_SETTINGS_WIRE_PAYLOAD_BASE + 4 + 1 + 1 + 4 + 1 + 3 + 6 + 1 + 1 + 1 \
     + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1)

/* The scenario tail, written only when the lobby has one. A lobby with no
 * scenario writes exactly LOBBY_SETTINGS_WIRE_PAYLOAD bytes and nothing
 * more, which is what keeps a plain map's body the length it has always
 * been. source(1) + extraTeams(1), then the three strings, each a one-byte
 * length and that many bytes with no terminator — the same shape the team
 * name and the bot name use in this file — then the base game type(1) and
 * last what kind of script it is(1), whether it is bound to one map(1),
 * whether this server runs scripts without the sandbox(1) and whether the
 * list needs bots allowed(1), each appended behind what was already there
 * so none of the offsets ahead of it move.
 *
 * Worst case measured: 1 + 1 + 64 + 128 + 256 + 1 + 1 + 1 + 1 + 1 = 455, on
 * top of LOBBY_SETTINGS_WIRE_PAYLOAD's 87, so 542 bytes against a 1021-byte
 * segment. The two asserts behind the encoder are what hold that. */
#define LOBBY_SETTINGS_WIRE_SCENARIO_MAX                                   \
    (1 + 1 + (1 + (LOBBY_SCENARIO_NAME_LEN - 1))                           \
           + (1 + (LOBBY_SCENARIO_FILE_LEN - 1))                           \
           + (1 + (LOBBY_SCENARIO_DESC_LEN - 1))                           \
           + 1 + 1 + 1 + 1 + 1)

/* recipient: safe — ignored. */
static EncodeResult encodeLobbySettingsBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    const bool hasScenario =
        evt->u.lobbySettings.scenarioSource != lobbyScenarioNone;
    const size_t scnNameLen = hasScenario
        ? strnlen(evt->u.lobbySettings.scenarioName,
                  LOBBY_SCENARIO_NAME_LEN - 1) : 0;
    const size_t scnFileLen = hasScenario
        ? strnlen(evt->u.lobbySettings.scenarioFileName,
                  LOBBY_SCENARIO_FILE_LEN - 1) : 0;
    const size_t scnDescLen = hasScenario
        ? strnlen(evt->u.lobbySettings.scenarioDescription,
                  LOBBY_SCENARIO_DESC_LEN - 1) : 0;
    const size_t needed = LOBBY_SETTINGS_WIRE_PAYLOAD
        + (hasScenario
               ? (2 + 3 + 1 + 1 + 1 + scnNameLen + scnFileLen + scnDescLen)
               : 0);
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    memset(buf + pos, 0, MAP_STR_SIZE);
    {
        size_t mapLen = strnlen(evt->u.lobbySettings.mapName, MAP_STR_SIZE - 1);
        if (mapLen > 0) memcpy(buf + pos, evt->u.lobbySettings.mapName, mapLen);
    }
    pos += MAP_STR_SIZE;
    buf[pos++] = (uint8_t)evt->u.lobbySettings.lobbyGameType;
    buf[pos++] = evt->u.lobbySettings.lobbyHiddenMines ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyAiType;
    packU32(buf + pos, (uint32_t)evt->u.lobbySettings.lobbyTimeLimit);
    pos += 4;
    buf[pos++] = evt->u.lobbySettings.lobbyPillCount;
    buf[pos++] = evt->u.lobbySettings.lobbyBaseCount;
    buf[pos++] = evt->u.lobbySettings.lobbyStartCount;
    buf[pos++] = evt->u.lobbySettings.mapSkipAvailable ? 1 : 0;
    buf[pos++] = (uint8_t)evt->u.lobbySettings.netStat;
    buf[pos++] = evt->u.lobbySettings.hasLobby ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyOpenHost ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyAutoLockOnGameStart ? 1 : 0;
    packU32(buf + pos, evt->u.lobbySettings.lobbyServerLocks);
    pos += 4;
    buf[pos++] = evt->u.lobbySettings.lobbyRanked ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyAllowNewPlayers ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyWbnAvailable ? 1 : 0;
    buf[pos++] = (uint8_t)evt->u.lobbySettings.uploadPolicy;
    buf[pos++] = (uint8_t)evt->u.lobbySettings.scriptUploadPolicy;
    buf[pos++] = evt->u.lobbySettings.scriptSharing ? 1 : 0;
    packU32(buf + pos, (uint32_t)evt->u.lobbySettings.lobbyStartDelay);
    pos += 4;
    buf[pos++] = evt->u.lobbySettings.hostSlot;
    for (int vc = 0; vc < VIEW_CATEGORY_COUNT; vc++) {
        buf[pos++] = (uint8_t)evt->u.lobbySettings.viewPolicy[vc];
    }
    for (int vc = 0; vc < VIEW_CATEGORY_COUNT; vc++) {
        packU16(buf + pos, evt->u.lobbySettings.viewDecaySecs[vc]);
        pos += 2;
    }
    buf[pos++] = evt->u.lobbySettings.lobbyClassicMode ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyAlliesInTrees ? 1 : 0;
    buf[pos++] = (uint8_t)evt->u.lobbySettings.voiceMode;
    buf[pos++] = evt->u.lobbySettings.lobbyOverviewWindow;
    buf[pos++] = evt->u.lobbySettings.lobbyLineOfSight;
    /* Negative sense on the wire: 1 bans smart pings, 0 allows them. The
     * tail is append-only and a decoder leaves zero for a byte the sender
     * never wrote, so allowing them has to be the zero. */
    buf[pos++] = evt->u.lobbySettings.lobbySmartPingsOff ? 1 : 0;
    /* Negative sense again, and for the same reason: 1 means the round
     * composes none of the picked mods, 0 means it composes them all. */
    buf[pos++] = evt->u.lobbySettings.lobbyModsOff ? 1 : 0;
    /* Plain sense: 1 means sounds carry a side and a banded distance. */
    buf[pos++] = evt->u.lobbySettings.lobbyPositionalSound ? 1 : 0;
    /* Plain sense: 1 means the game keeps the map's pillbox speeds. Then
     * how many of the lobby map's pillboxes start faster than normal. */
    buf[pos++] = evt->u.lobbySettings.lobbyPillsStartHeated ? 1 : 0;
    buf[pos++] = evt->u.lobbySettings.lobbyHeatedPillCount;
    /* The Pauses per player count, 0 to SIM_PAUSES_PER_PLAYER_MAX. */
    buf[pos++] = evt->u.lobbySettings.lobbyPausesPerPlayer;
    /* The server's host bot capacity: 0..16, 0xFF no cap, 0xFE measuring. */
    buf[pos++] = evt->u.lobbySettings.lobbyHostBotCapacity;
    /* Nothing past here for a lobby with no scenario. */
    if (hasScenario) {
        buf[pos++] = (uint8_t)evt->u.lobbySettings.scenarioSource;
        buf[pos++] = evt->u.lobbySettings.scenarioExtraTeams ? 1 : 0;
        buf[pos++] = (uint8_t)scnNameLen;
        if (scnNameLen > 0) {
            memcpy(buf + pos, evt->u.lobbySettings.scenarioName, scnNameLen);
            pos += scnNameLen;
        }
        buf[pos++] = (uint8_t)scnFileLen;
        if (scnFileLen > 0) {
            memcpy(buf + pos, evt->u.lobbySettings.scenarioFileName, scnFileLen);
            pos += scnFileLen;
        }
        buf[pos++] = (uint8_t)scnDescLen;
        if (scnDescLen > 0) {
            memcpy(buf + pos, evt->u.lobbySettings.scenarioDescription,
                   scnDescLen);
            pos += scnDescLen;
        }
        /* Behind the strings, so the offsets above keep the places they
           already had. The game underneath a scripted round: a client
           resolves gameScripted through this to know what its first life is
           handed before any snapshot arrives. */
        buf[pos++] = evt->u.lobbySettings.scenarioBaseGame;
        /* And what kind of script it is: 1 for a mod, which leaves the win
           condition alone, 0 for a scenario, which may end the round. The
           zero is the scenario because a receiver that predates this byte
           leaves zero for it, and every server that predates it sent
           scenarios. */
        buf[pos++] = evt->u.lobbySettings.scenarioKeepsWinCondition ? 1 : 0;
        /* And whether the map decides it: 1 when the script is bound to one
           particular map, 0 when a host may add and drop it freely. Zero is
           unbound for the same append-only reason the byte above gives, and
           unbound is the one to read into silence — a lobby that believes a
           script is removable offers a button that fails, where one that
           believes a removable script is bound offers nothing at all. */
        buf[pos++] = evt->u.lobbySettings.scenarioBound ? 1 : 0;
        /* And whether this server runs scripts with the full library and no
           limits: 1 for -allow-unsafe-scripts, 0 for the sandbox. Zero is
           the sandbox because every server that predates this byte ran
           one. */
        buf[pos++] = evt->u.lobbySettings.scenarioUnsafe ? 1 : 0;
        /* And whether the list fields its own bots: 1 when a script in it
           said needs_bots, so the server refuses a lobby set to no bots.
           The decoder reads a missing byte as 1 — see scenarioNeedsBots. */
        buf[pos++] = evt->u.lobbySettings.scenarioNeedsBots ? 1 : 0;
    }
    *outLen = pos;
    return ENCODE_OK;
}

/* Compile-time guarantee that the lobby-settings worst case — every optional
 * field written and a full-length scenario tail behind them — fits, which
 * keeps the runtime ENCODE_OVERFLOW path in the body encoder unreachable as
 * long as the three scenario strings keep their lengths.
 *
 * Against the segment first, since that is the ceiling delivery applies; see
 * CONTROL_BODY_MAX. The scenario tail is what grows here, so this is the
 * assert that a longer file name or a wider list trips. */
BOLO_STATIC_ASSERT(
    LOBBY_SETTINGS_WIRE_PAYLOAD + LOBBY_SETTINGS_WIRE_SCENARIO_MAX <=
        CONTROL_BODY_MAX,
    lobby_settings_worst_case_fits_control_segment);

BOLO_STATIC_ASSERT(
    PACKET_HEADER_SIZE + LOBBY_SETTINGS_WIRE_PAYLOAD +
        LOBBY_SETTINGS_WIRE_SCENARIO_MAX <= MAX_CONTROL_PACKET,
    lobby_settings_worst_case_fits_MAX_CONTROL_PACKET);

static EncodeResult encodeLobbySettings(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_SETTINGS, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbySettingsBody(evt, recipient,
                                             buf + PACKET_HEADER_SIZE,
                                             bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_LOBBY_TEAM_META_CHG wire format:
 *   [header 8] [teamId 1] [color 1] [namingPool 1] [startSide 1]
 *   [nameLen 1] [name nameLen]
 * The `in_use` flag is not on the wire — the decoder reconstructs it
 * from (nameLen > 0 || color != 0 || pool != 0 || startSide != 0). */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyTeamMetaBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (evt->u.lobbyTeamMeta.teamId == 0 ||
        evt->u.lobbyTeamMeta.teamId >= MAX_TANKS) {
        return ENCODE_SKIP;
    }
    size_t nameLen = strnlen(evt->u.lobbyTeamMeta.name, LOBBY_TEAM_NAME_LEN - 1);
    const size_t needed = 5 + nameLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.lobbyTeamMeta.teamId;
    buf[pos++] = evt->u.lobbyTeamMeta.color;
    buf[pos++] = evt->u.lobbyTeamMeta.namingPool;
    buf[pos++] = evt->u.lobbyTeamMeta.startSide;
    buf[pos++] = (uint8_t)nameLen;
    if (nameLen > 0) {
        memcpy(buf + pos, evt->u.lobbyTeamMeta.name, nameLen);
        pos += nameLen;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyTeamMeta(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    /* Reproduce the body's validation guard before touching buf so the
     * wrapper short-circuits to ENCODE_SKIP without writing a header
     * the caller would then discard. */
    if (evt->u.lobbyTeamMeta.teamId == 0 ||
        evt->u.lobbyTeamMeta.teamId >= MAX_TANKS) {
        return ENCODE_SKIP;
    }
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_TEAM_META_CHG, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyTeamMetaBody(evt, recipient,
                                             buf + PACKET_HEADER_SIZE,
                                             bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_LOBBY_BOT_CONFIG_CHG wire format:
 *   [header 8] [slot 1] [difficulty 1] [personality 1] [mode 1]
 *   [nameLen 1] [name nameLen]
 * mode was appended after personality (rather than beside difficulty,
 * which it selects the meaning of) so the three older fields kept their
 * offsets; nameLen stays the last fixed byte with the name after it. */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBotConfigBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)recipient;
    if (evt->u.lobbyBotConfig.slot >= MAX_TANKS) return ENCODE_SKIP;
    size_t nameLen = strnlen(evt->u.lobbyBotConfig.name,
                             PACKET_MAX_PLAYER_NAME - 1);
    const size_t needed = 5 + nameLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = evt->u.lobbyBotConfig.slot;
    buf[pos++] = evt->u.lobbyBotConfig.difficulty;
    buf[pos++] = evt->u.lobbyBotConfig.personality;
    buf[pos++] = evt->u.lobbyBotConfig.mode;
    buf[pos++] = (uint8_t)nameLen;
    if (nameLen > 0) {
        memcpy(buf + pos, evt->u.lobbyBotConfig.name, nameLen);
        pos += nameLen;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyBotConfig(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    /* Mirror the body's guard at the wrapper so an invalid slot
     * short-circuits before we stamp a header. */
    if (evt->u.lobbyBotConfig.slot >= MAX_TANKS) return ENCODE_SKIP;
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_BOT_CONFIG_CHG, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyBotConfigBody(evt, recipient,
                                              buf + PACKET_HEADER_SIZE,
                                              bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_LOBBY_BOT_BRAIN_CHG wire format:
 *   [header 8] [slot 1] [brainIdx 1]
 * brainIdx == 0xFF signals "use the server's global bot brain";
 * any other value indexes into the server's brain catalogue. */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBotBrainBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (evt->u.lobbyBotBrain.slot >= MAX_TANKS) return ENCODE_SKIP;
    if (bufCap < 2) return ENCODE_OVERFLOW;
    buf[0] = evt->u.lobbyBotBrain.slot;
    buf[1] = evt->u.lobbyBotBrain.brainIdx;
    *outLen = 2;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyBotBrain(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    if (evt->u.lobbyBotBrain.slot >= MAX_TANKS) return ENCODE_SKIP;
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_BOT_BRAIN_CHG, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyBotBrainBody(evt, recipient,
                                             buf + PACKET_HEADER_SIZE,
                                             bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_LOBBY_BRAIN_LIST wire format:
 *   [header 8] [count 1]
 *   repeat count times:
 *     [nameLen 1] [name nameLen]
 *     [verLen 1]  [version verLen]
 * Disk paths stay server-private and are never sent. Worst-case
 * payload is 1 + BRAIN_LIST_MAX * (2 + (NAME_LEN-1) + (VER_LEN-1))
 * = 1 + 16 * (2 + 31 + 23) = 897 bytes, which fits comfortably in
 * a single UDP datagram. */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBrainListBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)recipient;
    const BrainList *list = &evt->u.lobbyBrainList.list;
    int count = list->count;
    if (count < 0) count = 0;
    if (count > BRAIN_LIST_MAX) count = BRAIN_LIST_MAX;
    /* Pre-compute total size; bail with ENCODE_OVERFLOW before any
     * write if the recipient buffer can't hold the worst case. */
    size_t needed = 1;
    for (int i = 0; i < count; i++) {
        const BrainListEntry *e = &list->entries[i];
        needed += 2
                + strnlen(e->name,    BRAIN_LIST_NAME_LEN - 1)
                + strnlen(e->version, BRAIN_LIST_VER_LEN  - 1);
    }
    if (bufCap < needed) return ENCODE_OVERFLOW;
    size_t pos = 0;
    buf[pos++] = (uint8_t)count;
    for (int i = 0; i < count; i++) {
        const BrainListEntry *e = &list->entries[i];
        uint8_t n = (uint8_t)strnlen(e->name,    BRAIN_LIST_NAME_LEN - 1);
        uint8_t v = (uint8_t)strnlen(e->version, BRAIN_LIST_VER_LEN  - 1);
        buf[pos++] = n;
        if (n > 0) { memcpy(buf + pos, e->name, n);    pos += n; }
        buf[pos++] = v;
        if (v > 0) { memcpy(buf + pos, e->version, v); pos += v; }
    }
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyBrainList(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_BRAIN_LIST, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyBrainListBody(evt, recipient,
                                              buf + PACKET_HEADER_SIZE,
                                              bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* Compile-time guarantee that the brain-list worst case fits inside
 * MAX_CONTROL_PACKET — keeps the runtime ENCODE_OVERFLOW path above
 * unreachable as long as the codec header keeps its budget. */
BOLO_STATIC_ASSERT(
    1 + (size_t)BRAIN_LIST_MAX *
            (2 + (BRAIN_LIST_NAME_LEN - 1) + (BRAIN_LIST_VER_LEN - 1))
        <= CONTROL_BODY_MAX,
    brain_list_worst_case_fits_control_segment);

BOLO_STATIC_ASSERT(
    PACKET_HEADER_SIZE + 1 +
        (size_t)BRAIN_LIST_MAX *
            (2 + (BRAIN_LIST_NAME_LEN - 1) + (BRAIN_LIST_VER_LEN - 1))
        <= MAX_CONTROL_PACKET,
    brain_list_worst_case_fits_MAX_CONTROL_PACKET);

/* PACKET_ROUND_STATS wire format:
 *   [header 8] [playerCount 1]
 *   repeat playerCount times (20 bytes each):
 *     [slot 1][isBot 1][kills 2][deaths 2][baseCaptures 2]
 *     [pillCaptures 2][dmgDealt 4][builds 2][lgmKills 2][lgmDeaths 2]
 *   [awardCount 1]
 *   repeat awardCount times (8 bytes each):
 *     [awardId 1][winnerSlot 1][subjectSlot 1][winnerIsBot 1][value 4]
 *   [keyLen 1] [wbnLogKey keyLen]
 *   [highlightCount 1]
 *   repeat highlightCount times (26 bytes each):
 *     [startTick 4][durationTicks 4][startMs 4][durationMs 4]
 *     [mapX 1][mapY 1][type 1][awardId 1][actorA 1][actorB 1][value 4]
 *   [hasScenarioScore 1]
 *   when that byte is 1, the scenario's own scoreboard follows:
 *     [labelLen 1] [scenarioScoreLabel labelLen]
 *     [scenarioScoreMask 2 BE]      bit i set = slot i was scored
 *     [scenarioTeamScoreMask 2 BE]  bit t set = team t was scored; bit 0 unused
 *     [scenarioScore MAX_TANKS x 4 BE signed]      per 0-based player slot
 *     [scenarioTeamScore MAX_TANKS x 4 BE signed]  per team; entry 0 unused
 * The masks carry what the numbers cannot: a row scored zero against a row
 * nobody scored. Both arrays cross whole either way, so a reader indexes
 * them the way the server does and consults the mask for what is in them.
 * The scoreboard is last so that adding it moved nothing above it. A round
 * without a scenario, or with one that never scored, spends one zero byte on
 * it and sends no arrays.
 * The ticks are the scorer's units and the ms are the server's conversion of
 * them; both cross so a client can take the time without modelling the sim's
 * cadence and the viewer's own calibration still has the ticks to work from.
 * HighlightWindow.score is the scorer's internal ranking magnitude and does
 * not cross; it decodes as 0.
 * Multi-byte fields are big-endian via packU16/packU32, matching every
 * other body encoder. */

/* recipient: safe — ignored. */
static EncodeResult encodeRoundStatsBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    const RoundStatsSummary *s = &evt->u.roundStats;
    uint8_t pc = s->playerCount;
    if (pc > MAX_TANKS) pc = MAX_TANKS;
    uint8_t ac = s->awardCount;
    if (ac > AWARD_COUNT) ac = AWARD_COUNT;
    uint8_t keyLen = (uint8_t)strnlen(s->wbnLogKey, ROUND_STATS_LOGKEY_LEN - 1);
    uint8_t hc = s->highlightCount;
    if (hc > ROUND_STATS_HIGHLIGHTS_WIRE_MAX) hc = ROUND_STATS_HIGHLIGHTS_WIRE_MAX;
    /* One below the field, so the length the decoder reads always leaves it
     * room for the terminator it writes. */
    uint8_t scnLabelLen =
        s->hasScenarioScore
            ? (uint8_t)strnlen(s->scenarioScoreLabel,
                               ROUND_STATS_SCN_LABEL_LEN - 1)
            : 0;

    /* Pre-compute total size; bail before any write if it can't fit. */
    size_t needed = 1 + (size_t)pc * 20 + 1 + (size_t)ac * 8 + 1 + keyLen +
                    1 + (size_t)hc * 26 + 1;
    if (s->hasScenarioScore) {
        needed += 1 + scnLabelLen + 4 + (size_t)MAX_TANKS * 8;
    }
    if (bufCap < needed) return ENCODE_OVERFLOW;

    size_t pos = 0;
    buf[pos++] = pc;
    for (uint8_t i = 0; i < pc; i++) {
        const RoundPlayerSummary *p = &s->players[i];
        buf[pos++] = p->slot;
        buf[pos++] = p->isBot;
        packU16(buf + pos, p->kills);        pos += 2;
        packU16(buf + pos, p->deaths);       pos += 2;
        packU16(buf + pos, p->baseCaptures); pos += 2;
        packU16(buf + pos, p->pillCaptures); pos += 2;
        packU32(buf + pos, p->dmgDealt);     pos += 4;
        packU16(buf + pos, p->builds);       pos += 2;
        packU16(buf + pos, p->lgmKills);     pos += 2;
        packU16(buf + pos, p->lgmDeaths);    pos += 2;
    }
    buf[pos++] = ac;
    for (uint8_t i = 0; i < ac; i++) {
        const AwardResult *a = &s->awards[i];
        buf[pos++] = a->awardId;
        buf[pos++] = a->winnerSlot;
        buf[pos++] = a->subjectSlot;
        buf[pos++] = a->winnerIsBot;
        packU32(buf + pos, a->value);        pos += 4;
    }
    buf[pos++] = keyLen;
    if (keyLen > 0) { memcpy(buf + pos, s->wbnLogKey, keyLen); pos += keyLen; }
    buf[pos++] = hc;
    for (uint8_t i = 0; i < hc; i++) {
        const HighlightWindow *h = &s->highlights[i];
        packU32(buf + pos, h->startTick);     pos += 4;
        packU32(buf + pos, h->durationTicks); pos += 4;
        packU32(buf + pos, h->startMs);       pos += 4;
        packU32(buf + pos, h->durationMs);    pos += 4;
        buf[pos++] = h->mapX;
        buf[pos++] = h->mapY;
        buf[pos++] = h->type;
        buf[pos++] = h->awardId;
        buf[pos++] = h->actorA;
        buf[pos++] = h->actorB;
        packU32(buf + pos, h->value);         pos += 4;
    }
    buf[pos++] = s->hasScenarioScore ? 1 : 0;
    if (s->hasScenarioScore) {
        buf[pos++] = scnLabelLen;
        if (scnLabelLen > 0) {
            memcpy(buf + pos, s->scenarioScoreLabel, scnLabelLen);
            pos += scnLabelLen;
        }
        packU16(buf + pos, s->scenarioScoreMask);     pos += 2;
        packU16(buf + pos, s->scenarioTeamScoreMask); pos += 2;
        /* Both arrays go whole, at their own index bases: scenarioScore by
         * 0-based slot, scenarioTeamScore by team number with entry 0 unused.
         * Sending them whole keeps the reader's indexing the same as the
         * server's, which a count-and-pairs form would not, and the masks
         * above say which entries of them mean anything. */
        for (int i = 0; i < MAX_TANKS; i++) {
            packU32(buf + pos, (uint32_t)s->scenarioScore[i]);     pos += 4;
        }
        for (int i = 0; i < MAX_TANKS; i++) {
            packU32(buf + pos, (uint32_t)s->scenarioTeamScore[i]); pos += 4;
        }
    }
    *outLen = pos;
    return ENCODE_OK;
}

/* CTRL_STATS_SEED body wire format — the row half of CTRL_ROUND_STATS and
 * nothing else (no awards, no highlights, no log key):
 *   [playerCount 1]
 *   playerCount x [slot 1][isBot 1][kills 2][deaths 2][baseCaptures 2]
 *                 [pillCaptures 2][dmgDealt 4][builds 2][lgmKills 2]
 *                 [lgmDeaths 2]                                   (20 bytes)
 * Multi-byte fields are big-endian via packU16/packU32, matching every other
 * body encoder. Delivered body-only inside a joiner's sync replay: no
 * standalone encoder and no PACKET_* type of its own. */

/* recipient: safe — ignored. */
static EncodeResult encodeStatsSeedBody(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    (void)recipient;
    uint8_t pc = evt->u.statsSeed.playerCount;
    if (pc > MAX_TANKS) pc = MAX_TANKS;

    if (bufCap < (size_t)1 + (size_t)pc * 20) return ENCODE_OVERFLOW;

    size_t pos = 0;
    buf[pos++] = pc;
    for (uint8_t i = 0; i < pc; i++) {
        const RoundPlayerSummary *p = &evt->u.statsSeed.players[i];
        buf[pos++] = p->slot;
        buf[pos++] = p->isBot;
        packU16(buf + pos, p->kills);        pos += 2;
        packU16(buf + pos, p->deaths);       pos += 2;
        packU16(buf + pos, p->baseCaptures); pos += 2;
        packU16(buf + pos, p->pillCaptures); pos += 2;
        packU32(buf + pos, p->dmgDealt);     pos += 4;
        packU16(buf + pos, p->builds);       pos += 2;
        packU16(buf + pos, p->lgmKills);     pos += 2;
        packU16(buf + pos, p->lgmDeaths);    pos += 2;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeStatsSeedBody(const uint8_t *buf, size_t len,
                                ControlEvent *outEvt) {
    if (len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_STATS_SEED;
    size_t pos = 0;

    /* Untrusted input. The claimed count must be backed by real bytes before
     * any row is read, and only MAX_TANKS of them can be stored — a count
     * past that is clamped, not trusted. */
    uint8_t claimed = buf[pos++];
    if (pos + (size_t)claimed * 20 > len) return false;
    uint8_t pc = claimed;
    if (pc > MAX_TANKS) pc = MAX_TANKS;

    for (uint8_t i = 0; i < pc; i++) {
        RoundPlayerSummary *p = &outEvt->u.statsSeed.players[i];
        p->slot         = buf[pos++];
        p->isBot        = buf[pos++];
        p->kills        = unpackU16(buf + pos); pos += 2;
        p->deaths       = unpackU16(buf + pos); pos += 2;
        p->baseCaptures = unpackU16(buf + pos); pos += 2;
        p->pillCaptures = unpackU16(buf + pos); pos += 2;
        p->dmgDealt     = unpackU32(buf + pos); pos += 4;
        p->builds       = unpackU16(buf + pos); pos += 2;
        p->lgmKills     = unpackU16(buf + pos); pos += 2;
        p->lgmDeaths    = unpackU16(buf + pos); pos += 2;
        /* The slot is what the client indexes its per-slot board by. Reject
         * the whole body rather than silently dropping the row: a valid
         * server never sends one, and a partial seed would read as truth. */
        if (p->slot >= MAX_TANKS) return false;
    }
    outEvt->u.statsSeed.playerCount = pc;
    return true;
}

/* PACKET_LOBBY_BOT_POOL_CHUNK wire format:
 *   [header 8] [seq 1] [count 1] [fragLen 2 BE] [frag fragLen]
 * Each fragment is one slice of the server's zlib-compressed bot-pool
 * catalog. RETIRED: nothing sends it now (CTRL_LOBBY_BOT_POOL_INFO and
 * BULK_KIND_BOT_POOL replaced it), and the codec stays so recordings that
 * hold it decode. */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBotPoolChunkBody(const ControlEvent *evt,
                                                const struct UdpServerClient *recipient,
                                                uint8_t *buf, size_t bufCap,
                                                size_t *outLen) {
    (void)recipient;
    uint16_t fl = evt->u.lobbyBotPoolChunk.fragLen;
    size_t pos = 0;
    if (fl > LOBBY_BOT_POOL_CHUNK_FRAG_MAX) return ENCODE_OVERFLOW;
    if (bufCap < (size_t)(4 + fl)) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.lobbyBotPoolChunk.seq;
    buf[pos++] = evt->u.lobbyBotPoolChunk.count;
    buf[pos++] = (uint8_t)((fl >> 8) & 0xFF);
    buf[pos++] = (uint8_t)(fl & 0xFF);
    if (fl > 0) { memcpy(buf + pos, evt->u.lobbyBotPoolChunk.frag, fl); pos += fl; }
    *outLen = pos;
    return ENCODE_OK;
}

/* PACKET_LOBBY_BRAIN_DOCS_CHUNK wire format:
 *   [header 8] [brainIdx 1] [seq 1] [count 1] [fragLen 2 BE] [frag fragLen]
 * One slice of ONE brain's announce.txt + commands.txt blob. RETIRED:
 * nothing sends it now (CTRL_LOBBY_BRAIN_ANNOUNCE and BULK_KIND_BRAIN_DOCS
 * replaced it), and the codec stays so recordings that hold it decode. */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBrainDocsChunkBody(const ControlEvent *evt,
                                                  const struct UdpServerClient *recipient,
                                                  uint8_t *buf, size_t bufCap,
                                                  size_t *outLen) {
    (void)recipient;
    uint16_t fl = evt->u.lobbyBrainDocsChunk.fragLen;
    size_t pos = 0;
    if (fl > LOBBY_BRAIN_DOCS_FRAG_MAX) return ENCODE_OVERFLOW;
    if (evt->u.lobbyBrainDocsChunk.brainIdx >= BRAIN_LIST_MAX) return ENCODE_OVERFLOW;
    if (bufCap < (size_t)(5 + fl)) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.lobbyBrainDocsChunk.brainIdx;
    buf[pos++] = evt->u.lobbyBrainDocsChunk.seq;
    buf[pos++] = evt->u.lobbyBrainDocsChunk.count;
    buf[pos++] = (uint8_t)((fl >> 8) & 0xFF);
    buf[pos++] = (uint8_t)(fl & 0xFF);
    if (fl > 0) { memcpy(buf + pos, evt->u.lobbyBrainDocsChunk.frag, fl); pos += fl; }
    *outLen = pos;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyBrainDocsChunk(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_BRAIN_DOCS_CHUNK, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyBrainDocsChunkBody(evt, recipient,
                                                   buf + PACKET_HEADER_SIZE,
                                                   bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

BOLO_STATIC_ASSERT(
    5 + LOBBY_BRAIN_DOCS_FRAG_MAX <= CONTROL_BODY_MAX,
    brain_docs_chunk_fits_control_segment);

BOLO_STATIC_ASSERT(
    PACKET_HEADER_SIZE + 5 + LOBBY_BRAIN_DOCS_FRAG_MAX <= MAX_CONTROL_PACKET,
    brain_docs_chunk_fits_MAX_CONTROL_PACKET);

/* The fragment cap above bounds ONE datagram; this one bounds how many of
 * them a brain's whole blob needs. seq and count are single bytes, so the
 * blob may not want more than 255 fragments:
 *   (2 + 512 + 2 + 16384 + 899) / 900 = 19 today.
 * Raising BRAIN_DOCS_MAX past about 229 KB breaks the build here rather than
 * wrapping the seq byte and reassembling two brains' texts into one. */
/* CTRL_LOBBY_BRAIN_ANNOUNCE body:
 *   [brainIdx 1] [docsGen 4 BE] [docsLen 2 BE] [announceLen 2 BE]
 *   [announce announceLen]
 * One brain's announce line and the length and generation of its
 * commands.txt, which travels on CHANNEL_BULK when asked for. A brain with
 * no docs says 0 for both numbers, and a body where only one of them is 0
 * does not decode. */
#define LOBBY_BRAIN_ANNOUNCE_FIXED 9

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBrainAnnounceBody(const ControlEvent *evt,
                                                 const struct UdpServerClient *recipient,
                                                 uint8_t *buf, size_t bufCap,
                                                 size_t *outLen) {
    (void)recipient;
    uint16_t al  = evt->u.lobbyBrainAnnounce.announceLen;
    uint16_t dl  = evt->u.lobbyBrainAnnounce.docsLen;
    uint32_t gen = evt->u.lobbyBrainAnnounce.docsGen;
    size_t   pos = 0;
    if (evt->u.lobbyBrainAnnounce.brainIdx >= BRAIN_LIST_MAX) return ENCODE_OVERFLOW;
    if (al > BRAIN_ANNOUNCE_MAX || dl > BRAIN_DOCS_MAX) return ENCODE_OVERFLOW;
    if ((gen == 0) != (dl == 0)) return ENCODE_OVERFLOW;
    if (bufCap < (size_t)(LOBBY_BRAIN_ANNOUNCE_FIXED + al)) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.lobbyBrainAnnounce.brainIdx;
    buf[pos++] = (uint8_t)((gen >> 24) & 0xFF);
    buf[pos++] = (uint8_t)((gen >> 16) & 0xFF);
    buf[pos++] = (uint8_t)((gen >> 8) & 0xFF);
    buf[pos++] = (uint8_t)(gen & 0xFF);
    buf[pos++] = (uint8_t)((dl >> 8) & 0xFF);
    buf[pos++] = (uint8_t)(dl & 0xFF);
    buf[pos++] = (uint8_t)((al >> 8) & 0xFF);
    buf[pos++] = (uint8_t)(al & 0xFF);
    if (al > 0) {
        memcpy(buf + pos, evt->u.lobbyBrainAnnounce.announce, al);
        pos += al;
    }
    *outLen = pos;
    return ENCODE_OK;
}

BOLO_STATIC_ASSERT(
    LOBBY_BRAIN_ANNOUNCE_FIXED + BRAIN_ANNOUNCE_MAX <= CONTROL_BODY_MAX,
    brain_announce_fits_control_segment);

/* docsLen travels in two bytes. */
BOLO_STATIC_ASSERT(BRAIN_DOCS_MAX <= 0xFFFF, brain_docs_len_fits_u16);

/* CTRL_LOBBY_BOT_POOL_INFO body: [id 4 BE] [len 4 BE]. Which catalogue the
 * server holds, and the length of its compressed blob; both 0 for none. A
 * body where only one of them is 0, or a length past
 * LOBBY_BOT_CATALOG_WIRE_MAX, does not decode. */
#define LOBBY_BOT_POOL_INFO_BODY_LEN 8

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyBotPoolInfoBody(const ControlEvent *evt,
                                               const struct UdpServerClient *recipient,
                                               uint8_t *buf, size_t bufCap,
                                               size_t *outLen) {
    uint32_t id  = evt->u.lobbyBotPoolInfo.id;
    uint32_t len = evt->u.lobbyBotPoolInfo.len;
    (void)recipient;
    if ((id == 0) != (len == 0)) return ENCODE_OVERFLOW;
    if (len > LOBBY_BOT_CATALOG_WIRE_MAX) return ENCODE_OVERFLOW;
    if (bufCap < LOBBY_BOT_POOL_INFO_BODY_LEN) return ENCODE_OVERFLOW;
    buf[0] = (uint8_t)(id >> 24);  buf[1] = (uint8_t)(id >> 16);
    buf[2] = (uint8_t)(id >> 8);   buf[3] = (uint8_t)id;
    buf[4] = (uint8_t)(len >> 24); buf[5] = (uint8_t)(len >> 16);
    buf[6] = (uint8_t)(len >> 8);  buf[7] = (uint8_t)len;
    *outLen = LOBBY_BOT_POOL_INFO_BODY_LEN;
    return ENCODE_OK;
}

static EncodeResult encodeRoundStats(const ControlEvent *evt,
                                     const struct UdpServerClient *recipient,
                                     uint8_t *buf, size_t bufCap,
                                     size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_ROUND_STATS, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeRoundStatsBody(evt, recipient,
                                          buf + PACKET_HEADER_SIZE,
                                          bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyBotPoolChunk(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_BOT_POOL_CHUNK, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyBotPoolChunkBody(evt, recipient,
                                                 buf + PACKET_HEADER_SIZE,
                                                 bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

static bool decodeRoundStatsBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ROUND_STATS;
    RoundStatsSummary *s = &outEvt->u.roundStats;
    size_t pos = 0;

    uint8_t pc = buf[pos++];
    if (pc > MAX_TANKS) return false;
    if (pos + (size_t)pc * 20 > len) return false;
    for (uint8_t i = 0; i < pc; i++) {
        RoundPlayerSummary *p = &s->players[i];
        p->slot         = buf[pos++];
        p->isBot        = buf[pos++];
        p->kills        = unpackU16(buf + pos); pos += 2;
        p->deaths       = unpackU16(buf + pos); pos += 2;
        p->baseCaptures = unpackU16(buf + pos); pos += 2;
        p->pillCaptures = unpackU16(buf + pos); pos += 2;
        p->dmgDealt     = unpackU32(buf + pos); pos += 4;
        p->builds       = unpackU16(buf + pos); pos += 2;
        p->lgmKills     = unpackU16(buf + pos); pos += 2;
        p->lgmDeaths    = unpackU16(buf + pos); pos += 2;
    }
    s->playerCount = pc;

    if (pos + 1 > len) return false;
    uint8_t ac = buf[pos++];
    if (ac > AWARD_COUNT) return false;
    if (pos + (size_t)ac * 8 > len) return false;
    for (uint8_t i = 0; i < ac; i++) {
        AwardResult *a = &s->awards[i];
        a->awardId     = buf[pos++];
        a->winnerSlot  = buf[pos++];
        a->subjectSlot = buf[pos++];
        a->winnerIsBot = buf[pos++];
        a->value       = unpackU32(buf + pos); pos += 4;
    }
    s->awardCount = ac;

    if (pos + 1 > len) return false;
    uint8_t keyLen = buf[pos++];
    if (keyLen > ROUND_STATS_LOGKEY_LEN - 1) return false;
    if (pos + keyLen > len) return false;
    if (keyLen > 0) memcpy(s->wbnLogKey, buf + pos, keyLen);
    s->wbnLogKey[keyLen] = '\0';
    pos += keyLen;
    /* The key crosses from a server we do not trust and the recap hands it
     * straight to WinBolo.net inside "logs/%s/download" and "logs/%s/comment"
     * — authenticated, redirect-following requests. Anything that is not the
     * 32-hex shape WBN issues is dropped here, at the only door it comes in
     * by, rather than at each URL. Dropping it and not the packet is
     * deliberate: the scoreboard, awards and highlights in the rest of the
     * body are still worth showing, and an empty key is already the ordinary
     * state of a LAN or single-player round, so every consumer handles it. */
    if (keyLen > 0 && !winbolonetKeyIsValid(s->wbnLogKey)) {
        s->wbnLogKey[0] = '\0';
    }

    if (pos + 1 > len) return false;
    uint8_t hc = buf[pos++];
    if (hc > ROUND_STATS_HIGHLIGHTS_WIRE_MAX) return false;
    if (pos + (size_t)hc * 26 > len) return false;
    for (uint8_t i = 0; i < hc; i++) {
        HighlightWindow *h = &s->highlights[i];
        h->startTick     = unpackU32(buf + pos); pos += 4;
        h->durationTicks = unpackU32(buf + pos); pos += 4;
        h->startMs       = unpackU32(buf + pos); pos += 4;
        h->durationMs    = unpackU32(buf + pos); pos += 4;
        h->mapX    = buf[pos++];
        h->mapY    = buf[pos++];
        h->type    = buf[pos++];
        h->awardId = buf[pos++];
        h->actorA  = buf[pos++];
        h->actorB  = buf[pos++];
        h->value   = unpackU32(buf + pos); pos += 4;
        /* score is not on the wire; the event-wide memset above leaves it 0. */
    }
    s->highlightCount = hc;

    /* The scenario's own scoreboard, on the end of the body. When the byte
     * says the group is absent every field of it keeps what the event-wide
     * memset above left it: the flag false, both masks and both arrays zero
     * and the label empty. That clearing is the point — a decoded event must
     * never show a score that was sitting in the caller's buffer from the
     * round before. */
    if (pos + 1 > len) return false;
    uint8_t hasScn = buf[pos++];
    if (hasScn > 1) return false;
    if (hasScn) {
        if (pos + 1 > len) return false;
        uint8_t scnLabelLen = buf[pos++];
        /* The field has no room for a terminator past its last byte, so a
         * length that fills it exactly is already one too many. */
        if (scnLabelLen > ROUND_STATS_SCN_LABEL_LEN - 1) return false;
        if (pos + scnLabelLen + 4 + (size_t)MAX_TANKS * 8 > len) return false;
        if (scnLabelLen > 0) {
            memcpy(s->scenarioScoreLabel, buf + pos, scnLabelLen);
        }
        s->scenarioScoreLabel[scnLabelLen] = '\0';
        pos += scnLabelLen;
        s->scenarioScoreMask     = unpackU16(buf + pos); pos += 2;
        s->scenarioTeamScoreMask = unpackU16(buf + pos); pos += 2;
        for (int i = 0; i < MAX_TANKS; i++) {
            s->scenarioScore[i] = (int32_t)unpackU32(buf + pos);     pos += 4;
        }
        for (int i = 0; i < MAX_TANKS; i++) {
            s->scenarioTeamScore[i] = (int32_t)unpackU32(buf + pos); pos += 4;
        }
        s->hasScenarioScore = true;
    }
    return true;
}

/* Compile-time guarantee that the round-stats worst case (every slot
 * present, every award won, a full-length key, a full clip list and a
 * scenario scoreboard with a full-length title) fits MAX_CONTROL_PACKET.
 * 8 + 1 + 16*20 + 1 + 18*8 + 1 + 32 + 1 + 12*26 = 820 without the
 * scoreboard, and 820 + 1 + 1 + 15 + 4 + 16*8 = 969 with it. */
BOLO_STATIC_ASSERT(
    1 + (size_t)MAX_TANKS * 20 + 1 +
        (size_t)AWARD_COUNT * 8 + 1 + (ROUND_STATS_LOGKEY_LEN - 1) + 1 +
        (size_t)ROUND_STATS_HIGHLIGHTS_WIRE_MAX * 26 + 1 + 1 +
        (ROUND_STATS_SCN_LABEL_LEN - 1) + 4 + (size_t)MAX_TANKS * 8
        <= CONTROL_BODY_MAX,
    round_stats_worst_case_fits_control_segment);

BOLO_STATIC_ASSERT(
    PACKET_HEADER_SIZE + 1 + (size_t)MAX_TANKS * 20 + 1 +
        (size_t)AWARD_COUNT * 8 + 1 + (ROUND_STATS_LOGKEY_LEN - 1) + 1 +
        (size_t)ROUND_STATS_HIGHLIGHTS_WIRE_MAX * 26 + 1 + 1 +
        (ROUND_STATS_SCN_LABEL_LEN - 1) + 4 + (size_t)MAX_TANKS * 8
        <= MAX_CONTROL_PACKET,
    round_stats_worst_case_fits_MAX_CONTROL_PACKET);

BOLO_STATIC_ASSERT(
    4 + LOBBY_BOT_POOL_CHUNK_FRAG_MAX <= CONTROL_BODY_MAX,
    bot_pool_chunk_worst_case_fits_control_segment);

BOLO_STATIC_ASSERT(
    PACKET_HEADER_SIZE + 4 + LOBBY_BOT_POOL_CHUNK_FRAG_MAX <= MAX_CONTROL_PACKET,
    bot_pool_chunk_worst_case_fits_MAX_CONTROL_PACKET);

/* CTRL_ROUND_RATING_POSTED body wire format (fixed length):
 *   [fromPlayer 1] [key RATING_POSTED_KEY_BODY_LEN]
 * A short key is NUL-padded out to fill the field, so the body is the same
 * size on every event and the decoder can reject anything else outright.
 * Delivered body-only on CHANNEL_CONTROL; there is no full-packet wrapper or
 * PACKET_* type for this event. */
#define RATING_POSTED_KEY_BODY_LEN (ROUND_STATS_LOGKEY_LEN - 1)

/* recipient: safe — ignored. */
static EncodeResult encodeRoundRatingPostedBody(const ControlEvent *evt,
                                                const struct UdpServerClient *recipient,
                                                uint8_t *buf, size_t bufCap,
                                                size_t *outLen) {
    (void)recipient;
    const size_t needed = 1 + RATING_POSTED_KEY_BODY_LEN;
    size_t keyLen = strnlen(evt->u.ratingPosted.key, RATING_POSTED_KEY_BODY_LEN);
    if (bufCap < needed) return ENCODE_OVERFLOW;
    buf[0] = evt->u.ratingPosted.fromPlayer;
    memset(buf + 1, 0, RATING_POSTED_KEY_BODY_LEN);
    memcpy(buf + 1, evt->u.ratingPosted.key, keyLen);
    *outLen = needed;
    return ENCODE_OK;
}

static bool decodeRoundRatingPostedBody(const uint8_t *buf, size_t len,
                                        ControlEvent *outEvt) {
    if (len != 1 + RATING_POSTED_KEY_BODY_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ROUND_RATING_POSTED;
    outEvt->u.ratingPosted.fromPlayer = buf[0];
    memcpy(outEvt->u.ratingPosted.key, buf + 1, RATING_POSTED_KEY_BODY_LEN);
    outEvt->u.ratingPosted.key[RATING_POSTED_KEY_BODY_LEN] = '\0';
    return true;
}

/* CTRL_VIEW_TARGET body wire format (fixed length):
 *   [origSlot 1] [kind 1] [target 1] [mapX 1] [mapY 1] [found 1] [fromEcho 1]
 * Every field is a single byte, so the body is the same size on every event
 * and the decoder can reject anything else outright. Delivered body-only on
 * CHANNEL_CONTROL; there is no full-packet wrapper or PACKET_* type for this
 * event. */
#define VIEW_TARGET_BODY_LEN 7

/* recipient: safe — ignored. */
static EncodeResult encodeViewTargetBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    if (bufCap < VIEW_TARGET_BODY_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.viewTarget.origSlot;
    buf[1] = evt->u.viewTarget.kind;
    buf[2] = evt->u.viewTarget.target;
    buf[3] = evt->u.viewTarget.mapX;
    buf[4] = evt->u.viewTarget.mapY;
    buf[5] = evt->u.viewTarget.found;
    buf[6] = evt->u.viewTarget.fromEcho;
    *outLen = VIEW_TARGET_BODY_LEN;
    return ENCODE_OK;
}

static bool decodeViewTargetBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len != VIEW_TARGET_BODY_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_VIEW_TARGET;
    outEvt->u.viewTarget.origSlot = buf[0];
    outEvt->u.viewTarget.kind     = buf[1];
    outEvt->u.viewTarget.target   = buf[2];
    outEvt->u.viewTarget.mapX     = buf[3];
    outEvt->u.viewTarget.mapY     = buf[4];
    outEvt->u.viewTarget.found    = buf[5];
    outEvt->u.viewTarget.fromEcho = buf[6];
    return true;
}

/* CTRL_VOICE_TALKING body wire format (fixed length):
 *   [talking 4]   PlayerBitMap, big-endian
 * One bitmap over the player slots, so the size does not move with the
 * number of talkers. Delivered body-only on CHANNEL_CONTROL; there is no
 * full-packet wrapper or PACKET_* type for this event. */
#define VOICE_TALKING_BODY_PAYLOAD 4

/* recipient: safe — ignored. */
static EncodeResult encodeVoiceTalkingBody(const ControlEvent *evt,
                                           const struct UdpServerClient *recipient,
                                           uint8_t *buf, size_t bufCap,
                                           size_t *outLen) {
    (void)recipient;
    if (bufCap < VOICE_TALKING_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.voiceTalking.talking);
    *outLen = VOICE_TALKING_BODY_PAYLOAD;
    return ENCODE_OK;
}

static bool decodeVoiceTalkingBody(const uint8_t *buf, size_t len,
                                   ControlEvent *outEvt) {
    if (len < VOICE_TALKING_BODY_PAYLOAD) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_VOICE_TALKING;
    outEvt->u.voiceTalking.talking = unpackU32(buf);
    return true;
}

/* CTRL_VOICE_EVERYONE body wire format (fixed length):
 *   [on 1]   0 = voice to allies only, 1 = voice to everyone
 * Any other byte is refused rather than read as true, so a corrupt body
 * cannot tell a player their voice goes further than it does. Delivered
 * body-only on CHANNEL_CONTROL. */
#define VOICE_EVERYONE_BODY_PAYLOAD 1

/* recipient: safe — ignored. */
static EncodeResult encodeVoiceEveryoneBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (bufCap < VOICE_EVERYONE_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    buf[0] = evt->u.voiceEveryone.on ? 1 : 0;
    *outLen = VOICE_EVERYONE_BODY_PAYLOAD;
    return ENCODE_OK;
}

static bool decodeVoiceEveryoneBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < VOICE_EVERYONE_BODY_PAYLOAD || buf[0] > 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_VOICE_EVERYONE;
    outEvt->u.voiceEveryone.on = (buf[0] == 1);
    return true;
}

/* CTRL_PAUSE_STATE body wire format (fixed length):
 *   [flags 1] [reason 1] [who 1] [timeLeftSec 2] [countdownSec 1]
 *   [cooldownSec 1] [pausesPerPlayer 1] [pausesLeft MAX_TANKS]
 * Big-endian timeLeftSec; pausesLeft is one byte per player slot, slot 0
 * first. A shorter body is refused. A longer one is read for its first
 * PAUSE_STATE_BODY_PAYLOAD bytes. flags is kept to the two bits
 * pause_state.h defines; the other fields are kept as they arrived.
 * Delivered body-only on CHANNEL_CONTROL. */
#define PAUSE_STATE_BODY_PAYLOAD (8 + MAX_TANKS)

/* recipient: safe — ignored. */
static EncodeResult encodePauseStateBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    if (bufCap < PAUSE_STATE_BODY_PAYLOAD) return ENCODE_OVERFLOW;
    buf[0] = evt->u.pauseState.flags;
    buf[1] = evt->u.pauseState.reason;
    buf[2] = evt->u.pauseState.who;
    packU16(buf + 3, evt->u.pauseState.timeLeftSec);
    buf[5] = evt->u.pauseState.countdownSec;
    buf[6] = evt->u.pauseState.cooldownSec;
    buf[7] = evt->u.pauseState.pausesPerPlayer;
    memcpy(buf + 8, evt->u.pauseState.pausesLeft, MAX_TANKS);
    *outLen = PAUSE_STATE_BODY_PAYLOAD;
    return ENCODE_OK;
}

static bool decodePauseStateBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len < PAUSE_STATE_BODY_PAYLOAD) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_PAUSE_STATE;
    outEvt->u.pauseState.flags =
        (uint8_t)(buf[0] & (SIM_PAUSE_FLAG_BOTS | SIM_PAUSE_FLAG_GAME));
    outEvt->u.pauseState.reason          = buf[1];
    outEvt->u.pauseState.who             = buf[2];
    outEvt->u.pauseState.timeLeftSec     = unpackU16(buf + 3);
    outEvt->u.pauseState.countdownSec    = buf[5];
    outEvt->u.pauseState.cooldownSec     = buf[6];
    outEvt->u.pauseState.pausesPerPlayer = buf[7];
    memcpy(outEvt->u.pauseState.pausesLeft, buf + 8, MAX_TANKS);
    return true;
}

/* CTRL_ENTITY_CHANGE body wire format (fixed length):
 *   [kind 1] [index 1] [added 1] [record 6]
 * The record region is the same six bytes whatever the kind, so the body is
 * one size and the decoder rejects anything else outright. A pillbox spends
 * all six (x, y, owner, armour, speed, inTank), a base all six (x, y, owner,
 * armour, shells, mines), a start the first three (x, y, dir) with the rest
 * zero. Delivered body-only on CHANNEL_CONTROL; there is no full-packet
 * wrapper or PACKET_* type for this event. */
#define ENTITY_CHANGE_BODY_LEN 9
#define ENTITY_CHANGE_REC_OFF  3

/* recipient: safe — ignored. Which items are on the map is public. */
static EncodeResult encodeEntityChangeBody(const ControlEvent *evt,
                                           const struct UdpServerClient *recipient,
                                           uint8_t *buf, size_t bufCap,
                                           size_t *outLen) {
    uint8_t *rec;
    (void)recipient;
    if (bufCap < ENTITY_CHANGE_BODY_LEN) return ENCODE_OVERFLOW;
    rec = buf + ENTITY_CHANGE_REC_OFF;
    buf[0] = evt->u.entityChange.kind;
    buf[1] = evt->u.entityChange.index;
    buf[2] = evt->u.entityChange.added ? 1u : 0u;
    memset(rec, 0, ENTITY_CHANGE_BODY_LEN - ENTITY_CHANGE_REC_OFF);
    switch (evt->u.entityChange.kind) {
    case ENTITY_KIND_PILL:
        rec[0] = evt->u.entityChange.rec.pill.x;
        rec[1] = evt->u.entityChange.rec.pill.y;
        rec[2] = evt->u.entityChange.rec.pill.owner;
        rec[3] = evt->u.entityChange.rec.pill.armour;
        rec[4] = evt->u.entityChange.rec.pill.speed;
        rec[5] = evt->u.entityChange.rec.pill.inTank ? 1u : 0u;
        break;
    case ENTITY_KIND_BASE:
        rec[0] = evt->u.entityChange.rec.base.x;
        rec[1] = evt->u.entityChange.rec.base.y;
        rec[2] = evt->u.entityChange.rec.base.owner;
        rec[3] = evt->u.entityChange.rec.base.armour;
        rec[4] = evt->u.entityChange.rec.base.shells;
        rec[5] = evt->u.entityChange.rec.base.mines;
        break;
    case ENTITY_KIND_START:
        rec[0] = evt->u.entityChange.rec.start.x;
        rec[1] = evt->u.entityChange.rec.start.y;
        rec[2] = evt->u.entityChange.rec.start.dir;
        break;
    default:
        /* No record to place. Sending the header alone would decode as a
         * kind this codec does know and name an item in the wrong list, so
         * there is nothing here to deliver. */
        return ENCODE_SKIP;
    }
    *outLen = ENTITY_CHANGE_BODY_LEN;
    return ENCODE_OK;
}

static bool decodeEntityChangeBody(const uint8_t *buf, size_t len,
                                   ControlEvent *outEvt) {
    const uint8_t *rec;
    if (len != ENTITY_CHANGE_BODY_LEN) return false;
    rec = buf + ENTITY_CHANGE_REC_OFF;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ENTITY_CHANGE;
    outEvt->u.entityChange.kind  = buf[0];
    outEvt->u.entityChange.index = buf[1];
    outEvt->u.entityChange.added = buf[2] ? 1u : 0u;
    switch (buf[0]) {
    case ENTITY_KIND_PILL:
        outEvt->u.entityChange.rec.pill.x      = rec[0];
        outEvt->u.entityChange.rec.pill.y      = rec[1];
        outEvt->u.entityChange.rec.pill.owner  = rec[2];
        outEvt->u.entityChange.rec.pill.armour = rec[3];
        outEvt->u.entityChange.rec.pill.speed  = rec[4];
        outEvt->u.entityChange.rec.pill.inTank = rec[5] ? 1u : 0u;
        break;
    case ENTITY_KIND_BASE:
        outEvt->u.entityChange.rec.base.x      = rec[0];
        outEvt->u.entityChange.rec.base.y      = rec[1];
        outEvt->u.entityChange.rec.base.owner  = rec[2];
        outEvt->u.entityChange.rec.base.armour = rec[3];
        outEvt->u.entityChange.rec.base.shells = rec[4];
        outEvt->u.entityChange.rec.base.mines  = rec[5];
        break;
    case ENTITY_KIND_START:
        outEvt->u.entityChange.rec.start.x   = rec[0];
        outEvt->u.entityChange.rec.start.y   = rec[1];
        outEvt->u.entityChange.rec.start.dir = rec[2];
        break;
    default:
        /* A kind with no list behind it: refuse rather than hand the
         * dispatcher an item it would have to guess the home of. */
        return false;
    }
    return true;
}

/* CTRL_ENTITY_SYNC body wire format (fixed length):
 *   [pills 2 BE] [bases 2 BE] [starts 2 BE]
 * One mask per list, bit i standing for index i, 0 based. Every list holds
 * at most 16 items, so the whole of one fits a u16 and the body is one size
 * whatever the lists hold; the decoder rejects any other length outright.
 * Delivered body-only on CHANNEL_CONTROL, as CTRL_ENTITY_CHANGE is: there is
 * no full-packet wrapper or PACKET_* type for this event. */
#define ENTITY_SYNC_BODY_LEN 6

/* recipient: safe — ignored. Which items are on the map is public. */
static EncodeResult encodeEntitySyncBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    if (bufCap < ENTITY_SYNC_BODY_LEN) return ENCODE_OVERFLOW;
    packU16(buf,     evt->u.entitySync.pills);
    packU16(buf + 2, evt->u.entitySync.bases);
    packU16(buf + 4, evt->u.entitySync.starts);
    *outLen = ENTITY_SYNC_BODY_LEN;
    return ENCODE_OK;
}

static bool decodeEntitySyncBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len != ENTITY_SYNC_BODY_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ENTITY_SYNC;
    outEvt->u.entitySync.pills  = unpackU16(buf);
    outEvt->u.entitySync.bases  = unpackU16(buf + 2);
    outEvt->u.entitySync.starts = unpackU16(buf + 4);
    return true;
}

/* CTRL_SIM_RULES body wire format (a fixed base and an optional tail):
 *   [one byte per CTRL_SIM_RULES_U8_FIELDS entry, in list order]
 *   [two bytes big-endian per U16 entry]
 *   [four bytes big-endian per U32 entry]
 *   [four bytes per F32 entry — the float's own bit pattern, most
 *    significant byte first]
 *   [the optional tail, one byte per rule: the CTRL_SIM_RULES_EXT_U8_FIELDS
 *    entries, then the CTRL_SIM_RULES_EXT2_U8_FIELDS entries, then the
 *    CTRL_SIM_RULES_EXT3_U8_FIELDS entries (classic at
 *    CTRL_SIM_RULES_LGM_BLAST_SHAPE_CLASSIC), then the
 *    CTRL_SIM_RULES_EXT4_U8_FIELDS entries (classic at zero), up to the
 *    last one that is not at its classic value; none at all when every
 *    one is classic]
 *
 * Every rule the event carries is written and every one is read back: both
 * halves are generated from the lists in control_event.h, so a rule the
 * encoder writes cannot be one the decoder forgets to set. A decoder that
 * skipped a field would leave it zero on every wire client, which is worse
 * than a stale value — a zero reload interval or a zero armour cap is not a
 * table the game can run on.
 *
 * The tail is one ordered list (control_event.h). A first-list rule is
 * classic at zero; building_life is classic at
 * CTRL_SIM_RULES_BUILDING_LIFE_CLASSIC, and an unfilled zero counts as
 * classic too; lgm_blast_shape is classic at
 * CTRL_SIM_RULES_LGM_BLAST_SHAPE_CLASSIC, and its zero is a real value that
 * is sent. So a classic game sends exactly the base body, and a game that
 * changes only building_life sends the first two lists with the first-list
 * rules at zero. The fourth list holds tank_free_steering and the three
 * ground height rules, classic at zero like the first; a game with any of
 * them on sends the tail as far as it, with building_life and
 * lgm_blast_shape at whatever they hold.
 *
 * The base is fixed length, so the decoder rejects a body shorter than it,
 * or longer than the base and the whole tail, rather than reading a
 * truncated table. A tail rule the body stops short of reads its classic
 * value: zero for a first-list or fourth-list rule,
 * CTRL_SIM_RULES_BUILDING_LIFE_CLASSIC for building_life and
 * CTRL_SIM_RULES_LGM_BLAST_SHAPE_CLASSIC for lgm_blast_shape. Delivered body-only on CHANNEL_CONTROL, as
 * CTRL_ENTITY_SYNC is: there is no full-packet wrapper or PACKET_* type. */

/* The float rules ride as their bit pattern, so the four bytes are exact
 * whatever the value is. Serialised through a uint32_t and packU32 rather
 * than memcpy'd wholesale, so the host's own byte order never reaches the
 * wire. */
BOLO_STATIC_ASSERT(sizeof(float) == 4, ctrl_sim_rules_float_is_four_bytes);

static void packF32(uint8_t *buf, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    packU32(buf, bits);
}

static float unpackF32(const uint8_t *buf) {
    uint32_t bits = unpackU32(buf);
    float    value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

/* recipient: safe — ignored. The table reads the same for every client. */
static EncodeResult encodeSimRulesBody(const ControlEvent *evt,
                                       const struct UdpServerClient *recipient,
                                       uint8_t *buf, size_t bufCap,
                                       size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    /* How many tail rules go out: up to and including the last one that is
       not at its classic value, so a classic tail is not sent at all. A
       first-list rule is classic at zero. The second list holds only
       building_life, classic at CTRL_SIM_RULES_BUILDING_LIFE_CLASSIC, and
       the zero of an event nobody filled counts as classic too. The third
       holds only lgm_blast_shape, classic at
       CTRL_SIM_RULES_LGM_BLAST_SHAPE_CLASSIC; its zero is the old WinBolo
       circle, a real value, so it is sent. A fourth-list rule is classic
       at zero, like a first-list one. */
    size_t extCount = 0;
    size_t extIdx = 0;
    size_t bodyLen;
#define SIM_RULES_EXT_LAST(name)                                             \
    extIdx++;                                                                \
    if (evt->u.simRules.name != 0) extCount = extIdx;
#define SIM_RULES_EXT2_LAST(name)                                            \
    extIdx++;                                                                \
    if (evt->u.simRules.name != 0 &&                                         \
        evt->u.simRules.name != CTRL_SIM_RULES_BUILDING_LIFE_CLASSIC)        \
        extCount = extIdx;
#define SIM_RULES_EXT3_LAST(name)                                            \
    extIdx++;                                                                \
    if (evt->u.simRules.name != CTRL_SIM_RULES_LGM_BLAST_SHAPE_CLASSIC)      \
        extCount = extIdx;
    CTRL_SIM_RULES_EXT_U8_FIELDS(SIM_RULES_EXT_LAST)
    CTRL_SIM_RULES_EXT2_U8_FIELDS(SIM_RULES_EXT2_LAST)
    CTRL_SIM_RULES_EXT3_U8_FIELDS(SIM_RULES_EXT3_LAST)
    CTRL_SIM_RULES_EXT4_U8_FIELDS(SIM_RULES_EXT_LAST)
#undef SIM_RULES_EXT_LAST
#undef SIM_RULES_EXT2_LAST
#undef SIM_RULES_EXT3_LAST
    bodyLen = CTRL_SIM_RULES_BASE_BODY_LEN + extCount;
    if (bufCap < bodyLen) return ENCODE_OVERFLOW;

#define SIM_RULES_PACK_U8(name)                                              \
    buf[pos++] = (uint8_t)evt->u.simRules.name;
#define SIM_RULES_PACK_U16(name)                                             \
    packU16(buf + pos, (uint16_t)evt->u.simRules.name); pos += 2;
#define SIM_RULES_PACK_U32(name)                                             \
    packU32(buf + pos, (uint32_t)evt->u.simRules.name); pos += 4;
#define SIM_RULES_PACK_F32(name)                                             \
    packF32(buf + pos, evt->u.simRules.name); pos += 4;

    CTRL_SIM_RULES_U8_FIELDS(SIM_RULES_PACK_U8)
    CTRL_SIM_RULES_U16_FIELDS(SIM_RULES_PACK_U16)
    CTRL_SIM_RULES_U32_FIELDS(SIM_RULES_PACK_U32)
    CTRL_SIM_RULES_F32_FIELDS(SIM_RULES_PACK_F32)
    extIdx = 0;
#define SIM_RULES_PACK_EXT_U8(name)                                          \
    if (extIdx++ < extCount) { SIM_RULES_PACK_U8(name) }
    /* building_life left at the zero of an event nobody filled goes out as
       its classic value once a rule after it puts it on the wire: zero is
       not a value its row allows, and the receiver would refuse the table. */
#define SIM_RULES_PACK_EXT2_U8(name)                                         \
    if (extIdx++ < extCount) {                                               \
        buf[pos++] = (uint8_t)(evt->u.simRules.name != 0                     \
                                   ? evt->u.simRules.name                    \
                                   : CTRL_SIM_RULES_BUILDING_LIFE_CLASSIC);  \
    }
    CTRL_SIM_RULES_EXT_U8_FIELDS(SIM_RULES_PACK_EXT_U8)
    CTRL_SIM_RULES_EXT2_U8_FIELDS(SIM_RULES_PACK_EXT2_U8)
    CTRL_SIM_RULES_EXT3_U8_FIELDS(SIM_RULES_PACK_EXT_U8)
    CTRL_SIM_RULES_EXT4_U8_FIELDS(SIM_RULES_PACK_EXT_U8)
#undef SIM_RULES_PACK_EXT_U8
#undef SIM_RULES_PACK_EXT2_U8

#undef SIM_RULES_PACK_U8
#undef SIM_RULES_PACK_U16
#undef SIM_RULES_PACK_U32
#undef SIM_RULES_PACK_F32

    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeSimRulesBody(const uint8_t *buf, size_t len,
                               ControlEvent *outEvt) {
    size_t pos = 0;
    size_t extIdx = 0;
    size_t extCount;
    /* The base body, then any part of the tail: a sender stops after the
       last rule it needs to send, and an older sender stops short of the
       rules added after it. Those keep their classic values. */
    if (len < CTRL_SIM_RULES_BASE_BODY_LEN ||
        len > CTRL_SIM_RULES_EXT4_BODY_LEN) return false;
    extCount = len - CTRL_SIM_RULES_BASE_BODY_LEN;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SIM_RULES;
    outEvt->u.simRules.building_life = CTRL_SIM_RULES_BUILDING_LIFE_CLASSIC;
    outEvt->u.simRules.lgm_blast_shape = CTRL_SIM_RULES_LGM_BLAST_SHAPE_CLASSIC;

#define SIM_RULES_UNPACK_U8(name)                                            \
    outEvt->u.simRules.name = (int32_t)buf[pos++];
#define SIM_RULES_UNPACK_U16(name)                                           \
    outEvt->u.simRules.name = (int32_t)unpackU16(buf + pos); pos += 2;
#define SIM_RULES_UNPACK_U32(name)                                           \
    outEvt->u.simRules.name = (int32_t)unpackU32(buf + pos); pos += 4;
#define SIM_RULES_UNPACK_F32(name)                                           \
    outEvt->u.simRules.name = unpackF32(buf + pos); pos += 4;

    CTRL_SIM_RULES_U8_FIELDS(SIM_RULES_UNPACK_U8)
    CTRL_SIM_RULES_U16_FIELDS(SIM_RULES_UNPACK_U16)
    CTRL_SIM_RULES_U32_FIELDS(SIM_RULES_UNPACK_U32)
    CTRL_SIM_RULES_F32_FIELDS(SIM_RULES_UNPACK_F32)
#define SIM_RULES_UNPACK_EXT_U8(name)                                        \
    if (extIdx++ < extCount) { SIM_RULES_UNPACK_U8(name) }
    CTRL_SIM_RULES_EXT_U8_FIELDS(SIM_RULES_UNPACK_EXT_U8)
    CTRL_SIM_RULES_EXT2_U8_FIELDS(SIM_RULES_UNPACK_EXT_U8)
    CTRL_SIM_RULES_EXT3_U8_FIELDS(SIM_RULES_UNPACK_EXT_U8)
    CTRL_SIM_RULES_EXT4_U8_FIELDS(SIM_RULES_UNPACK_EXT_U8)
#undef SIM_RULES_UNPACK_EXT_U8

#undef SIM_RULES_UNPACK_U8
#undef SIM_RULES_UNPACK_U16
#undef SIM_RULES_UNPACK_U32
#undef SIM_RULES_UNPACK_F32

    return true;
}

/* PACKET_LOBBY_MAP_CHANGE wire format: header only (no payload).
 * The lobbyMapChange union member carries no fields — receipt of
 * the packet is itself the signal that the server has loaded a new
 * map and the client should reset and re-download. */

/* recipient: safe — ignored. */
static EncodeResult encodeLobbyMapChangeBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

static EncodeResult encodeLobbyMapChange(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_MAP_CHANGE, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbyMapChangeBody(evt, recipient,
                                              buf + PACKET_HEADER_SIZE,
                                              bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeBalanceProposalBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < MAX_TANKS) return ENCODE_OVERFLOW;
    memcpy(buf, evt->u.balanceProposal.teamForSlot, MAX_TANKS);
    *outLen = MAX_TANKS;
    return ENCODE_OK;
}

static EncodeResult encodeBalanceProposal(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_BALANCE_PROPOSAL, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeBalanceProposalBody(evt, recipient,
                                               buf + PACKET_HEADER_SIZE,
                                               bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeMapSkipStateBody(const ControlEvent *evt,
                                           const struct UdpServerClient *recipient,
                                           uint8_t *buf, size_t bufCap,
                                           size_t *outLen) {
    (void)recipient;
    if (bufCap < MAX_TANKS) return ENCODE_OVERFLOW;
    memcpy(buf, evt->u.mapSkipState.votes, MAX_TANKS);
    *outLen = MAX_TANKS;
    return ENCODE_OK;
}

static EncodeResult encodeMapSkipState(const ControlEvent *evt,
                                       const struct UdpServerClient *recipient,
                                       uint8_t *buf, size_t bufCap,
                                       size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_MAP_SKIP_STATE, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeMapSkipStateBody(evt, recipient,
                                            buf + PACKET_HEADER_SIZE,
                                            bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* CTRL_GAME_PHASE_* — four sibling types, three of which (LOBBY,
 * RUNNING, GAME_OVER) carry no payload. Only COUNTDOWN puts a byte
 * on the wire (the seconds remaining). The full-packet wrapper
 * encodeGamePhase preserves today's direct-send behavior: COUNTDOWN
 * → PACKET_COUNTDOWN, RUNNING → PACKET_GAME_START, LOBBY/GAME_OVER
 * → ENCODE_SKIP (LOBBY has no wire form at all; CTRL_GAME_PHASE_GAME_OVER
 * is the phase transition — CTRL_GAME_OVER owns PACKET_GAME_OVER, so
 * emitting one here would double-send). */

/* recipient: safe — ignored. */
static EncodeResult encodeGamePhaseLobbyBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeGamePhaseCountdownBody(const ControlEvent *evt,
                                                 const struct UdpServerClient *recipient,
                                                 uint8_t *buf, size_t bufCap,
                                                 size_t *outLen) {
    (void)recipient;
    if (bufCap < 1) return ENCODE_OVERFLOW;
    buf[0] = (uint8_t)evt->u.gamePhase.countdownSeconds;
    *outLen = 1;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeGamePhaseRunningBody(const ControlEvent *evt,
                                               const struct UdpServerClient *recipient,
                                               uint8_t *buf, size_t bufCap,
                                               size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeGamePhaseGameOverBody(const ControlEvent *evt,
                                                const struct UdpServerClient *recipient,
                                                uint8_t *buf, size_t bufCap,
                                                size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

static EncodeResult encodeGamePhase(const ControlEvent *evt,
                                    const struct UdpServerClient *recipient,
                                    uint8_t *buf, size_t bufCap,
                                    size_t *outLen) {
    switch (evt->type) {
        case CTRL_GAME_PHASE_COUNTDOWN: {
            if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
            packHeader(buf, PACKET_COUNTDOWN, 0);
            size_t bodyLen = 0;
            EncodeResult r = encodeGamePhaseCountdownBody(
                evt, recipient,
                buf + PACKET_HEADER_SIZE,
                bufCap - PACKET_HEADER_SIZE, &bodyLen);
            if (r != ENCODE_OK) return r;
            *outLen = PACKET_HEADER_SIZE + bodyLen;
            return ENCODE_OK;
        }
        case CTRL_GAME_PHASE_RUNNING: {
            if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
            packHeader(buf, PACKET_GAME_START, 0);
            size_t bodyLen = 0;
            EncodeResult r = encodeGamePhaseRunningBody(
                evt, recipient,
                buf + PACKET_HEADER_SIZE,
                bufCap - PACKET_HEADER_SIZE, &bodyLen);
            if (r != ENCODE_OK) return r;
            *outLen = PACKET_HEADER_SIZE + bodyLen;
            return ENCODE_OK;
        }
        case CTRL_GAME_PHASE_LOBBY:
        case CTRL_GAME_PHASE_GAME_OVER:
        default:
            return ENCODE_SKIP;
    }
}

/* recipient: safe — ignored. */
static EncodeResult encodeGameOverBody(const ControlEvent *evt,
                                       const struct UdpServerClient *recipient,
                                       uint8_t *buf, size_t bufCap,
                                       size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

static EncodeResult encodeGameOver(const ControlEvent *evt,
                                   const struct UdpServerClient *recipient,
                                   uint8_t *buf, size_t bufCap,
                                   size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_GAME_OVER, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeGameOverBody(evt, recipient,
                                        buf + PACKET_HEADER_SIZE,
                                        bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeServerShutdownBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

static EncodeResult encodeServerShutdown(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_SERVER_SHUTDOWN, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeServerShutdownBody(evt, recipient,
                                              buf + PACKET_HEADER_SIZE,
                                              bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeLobbySyncCompleteBody(const ControlEvent *evt,
                                                const struct UdpServerClient *recipient,
                                                uint8_t *buf, size_t bufCap,
                                                size_t *outLen) {
    (void)evt; (void)recipient; (void)buf; (void)bufCap;
    *outLen = 0;
    return ENCODE_OK;
}

static EncodeResult encodeLobbySyncComplete(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_LOBBY_SYNC_COMPLETE, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeLobbySyncCompleteBody(evt, recipient,
                                                 buf + PACKET_HEADER_SIZE,
                                                 bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* PACKET_CHAT_BROADCAST wire format (variable length, three subtypes
 * discriminated by fromPlayer):
 *   [header 8] [fromPlayer 1] [destPlayer 1] [body bodyLen]
 * body is opaque to the codec — raw text when fromPlayer < MAX_TANKS
 * or == 0xFE, packed langid+args when fromPlayer == 0xFF.  Per-
 * recipient filtering (broadcast-skip-sender, unicast-only-dest)
 * lives in udpClientDeliverControl, matching CTRL_ALLIANCE_REQUEST. */

/* recipient: safe — ignored. */
static EncodeResult encodeChatBody(const ControlEvent *evt,
                                   const struct UdpServerClient *recipient,
                                   uint8_t *buf, size_t bufCap,
                                   size_t *outLen) {
    (void)recipient;
    if (evt->u.chat.bodyLen > CHAT_BODY_MAX) return ENCODE_OVERFLOW;
    const size_t needed = 2 + evt->u.chat.bodyLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    buf[0] = evt->u.chat.fromPlayer;
    buf[1] = evt->u.chat.destPlayer;
    if (evt->u.chat.bodyLen > 0) {
        memcpy(buf + 2, evt->u.chat.body, evt->u.chat.bodyLen);
    }
    *outLen = needed;
    return ENCODE_OK;
}

static EncodeResult encodeChat(const ControlEvent *evt,
                               const struct UdpServerClient *recipient,
                               uint8_t *buf, size_t bufCap,
                               size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_CHAT_BROADCAST, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeChatBody(evt, recipient,
                                    buf + PACKET_HEADER_SIZE,
                                    bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* CTRL_SERVER_TEXT → PACKET_CHAT_BROADCAST(fromPlayer=0xFE).  The wire
 * format is the same as a regular chat broadcast so existing UDP
 * clients keep their PACKET_CHAT_BROADCAST handler unchanged.
 * In-process subscribers consume CTRL_SERVER_TEXT directly. */

/* recipient: safe — ignored. */
static EncodeResult encodeServerTextBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    size_t textLen = strnlen(evt->u.serverText.text,
                             sizeof(evt->u.serverText.text));
    if (textLen > CHAT_BODY_MAX) textLen = CHAT_BODY_MAX;
    const size_t needed = 2 + textLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    buf[0] = 0xFE; /* server raw English */
    buf[1] = 0xFF; /* broadcast */
    if (textLen > 0) {
        memcpy(buf + 2, evt->u.serverText.text, textLen);
    }
    *outLen = needed;
    return ENCODE_OK;
}

static EncodeResult encodeServerText(const ControlEvent *evt,
                                     const struct UdpServerClient *recipient,
                                     uint8_t *buf, size_t bufCap,
                                     size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_CHAT_BROADCAST, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeServerTextBody(evt, recipient,
                                          buf + PACKET_HEADER_SIZE,
                                          bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* Pair for encodeServerTextBody: reads [0xFE][0xFF][text...] back into
 * a CTRL_SERVER_TEXT event. Without this, server-text broadcasts (the
 * "<team> has won the game" message and similar) ride CONTROL_TICK but
 * the client has no decoder, drops the event, and previously stalled
 * the reliable queue. */
static bool decodeServerTextBody(const uint8_t *buf, size_t bodyLen,
                                 ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL) return false;
    if (bodyLen < 2) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SERVER_TEXT;
    outEvt->u.serverText.destPlayer = 0xFF;  /* every recipient: udpClientDeliverControl
                                                already applied the destination filter
                                                server-side, so an event that arrives
                                                here is addressed to this client. */
    size_t textLen = bodyLen - 2;
    if (textLen >= sizeof(outEvt->u.serverText.text)) {
        textLen = sizeof(outEvt->u.serverText.text) - 1;
    }
    if (textLen > 0) {
        memcpy(outEvt->u.serverText.text, buf + 2, textLen);
    }
    outEvt->u.serverText.text[textLen] = '\0';
    return true;
}

/* Wire: [header 8] [kind 1] [active 1] [triggerSrc 1] [teamId 1]
 *   [threshold 1] [yes 1] [no 1] [eligible 1] [secsRemaining 1]
 *   [votes 2 BE] — 11-byte body. Same shape on every recipient. */

/* recipient: safe — ignored. */
static EncodeResult encodeGameVoteStateBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (bufCap < 11) return ENCODE_OVERFLOW;
    buf[0]  = evt->u.gameVoteState.kind;
    buf[1]  = evt->u.gameVoteState.active;
    buf[2]  = evt->u.gameVoteState.triggerSrc;
    buf[3]  = evt->u.gameVoteState.teamId;
    buf[4]  = evt->u.gameVoteState.threshold;
    buf[5]  = evt->u.gameVoteState.yesCount;
    buf[6]  = evt->u.gameVoteState.noCount;
    buf[7]  = evt->u.gameVoteState.eligibleCount;
    buf[8]  = evt->u.gameVoteState.secondsRemaining;
    packU16(buf + 9, evt->u.gameVoteState.votes);
    *outLen = 11;
    return ENCODE_OK;
}

static EncodeResult encodeGameVoteState(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_GAME_VOTE_STATE, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeGameVoteStateBody(evt, recipient,
                                             buf + PACKET_HEADER_SIZE,
                                             bufCap - PACKET_HEADER_SIZE, &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* Wire: [header 8] [origCmdSeq 4 BE] [origCmdType 1] [reasonCode 1]
 * [origSlot 1] — 7-byte body. serverSimApplyCommand publishes this on
 * every non-CMD_OK return; clients correlate by origCmdSeq and dismiss
 * when stale. Per-recipient filtering lives in udpClientDeliverControl
 * (matching CTRL_ALLIANCE_REQUEST) so non-originator slots never see
 * the event. */

/* recipient: safe — ignored. */
static EncodeResult encodeCommandRejectedBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < 7) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.commandRejected.origCmdSeq);
    buf[4] = evt->u.commandRejected.origCmdType;
    buf[5] = evt->u.commandRejected.reasonCode;
    buf[6] = evt->u.commandRejected.origSlot;
    *outLen = 7;
    return ENCODE_OK;
}

static EncodeResult encodeCommandRejected(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_COMMAND_REJECTED, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeCommandRejectedBody(evt, recipient,
                                               buf + PACKET_HEADER_SIZE,
                                               bufCap - PACKET_HEADER_SIZE,
                                               &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* recipient: safe — ignored. */
static EncodeResult encodeBalanceFailedBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (bufCap < 1) return ENCODE_OVERFLOW;
    buf[0] = evt->u.balanceFailed.reasonCode;
    *outLen = 1;
    return ENCODE_OK;
}

static EncodeResult encodeBalanceFailed(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_BALANCE_FAILED, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeBalanceFailedBody(evt, recipient,
                                             buf + PACKET_HEADER_SIZE,
                                             bufCap - PACKET_HEADER_SIZE,
                                             &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* Wire: [header 8] [fireTick 4 BE] [impactWX 2 BE] [impactWY 2 BE]
 * [owner 1] [outcome 1] — 10-byte body. Unicast to the shell's owner;
 * per-recipient filtering lives in udpClientDeliverControl (matching
 * CTRL_COMMAND_REJECTED) so non-owner slots never see it. */

/* recipient: safe — ignored. */
static EncodeResult encodeShellDeathBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    if (bufCap < 10) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.shellDeath.fireTick);
    packU16(buf + 4, evt->u.shellDeath.impactWX);
    packU16(buf + 6, evt->u.shellDeath.impactWY);
    buf[8] = evt->u.shellDeath.owner;
    buf[9] = evt->u.shellDeath.outcome;
    *outLen = 10;
    return ENCODE_OK;
}

static EncodeResult encodeShellDeath(const ControlEvent *evt,
                                     const struct UdpServerClient *recipient,
                                     uint8_t *buf, size_t bufCap,
                                     size_t *outLen) {
    if (bufCap < PACKET_HEADER_SIZE) return ENCODE_OVERFLOW;
    packHeader(buf, PACKET_SHELL_DEATH, 0);
    size_t bodyLen = 0;
    EncodeResult r = encodeShellDeathBody(evt, recipient,
                                          buf + PACKET_HEADER_SIZE,
                                          bufCap - PACKET_HEADER_SIZE,
                                          &bodyLen);
    if (r != ENCODE_OK) return r;
    *outLen = PACKET_HEADER_SIZE + bodyLen;
    return ENCODE_OK;
}

/* CTRL_CHANNEL_RESET — carrier-only (channel 2): a channel mask byte followed
 * by one big-endian u32 baseline for each set mask bit, in ascending channel
 * order (bit 0 -> game, bit 1 -> map, bit 3 -> bulk; bit 2 is the control
 * carrier and is never reset). No full-packet wrapper — this event has no
 * standalone wire form, it rides the reliable control channel exclusively. The
 * recipient argument is ignored; the per-client values live in the event. */

/* recipient: safe — ignored. */
static EncodeResult encodeChannelResetBody(const ControlEvent *evt,
                                           const struct UdpServerClient *recipient,
                                           uint8_t *buf, size_t bufCap,
                                           size_t *outLen) {
    uint8_t mask = evt->u.channelReset.channelMask;
    const uint32_t baselines[4] = {
        evt->u.channelReset.ch0Baseline,
        evt->u.channelReset.ch1Baseline,
        0u,                              /* ch2 (control) never carried */
        evt->u.channelReset.ch3Baseline,
    };
    size_t pos = 0;
    int c;
    (void)recipient;
    if (bufCap < 1) return ENCODE_OVERFLOW;
    buf[pos++] = mask;
    for (c = 0; c < 4; c++) {
        if (mask & (1u << c)) {
            if (pos + 4 > bufCap) return ENCODE_OVERFLOW;
            packU32(buf + pos, baselines[c]);
            pos += 4;
        }
    }
    *outLen = pos;
    return ENCODE_OK;
}

/* ================================================================
 * Decoders — body-only (the existing wire-packet dispatcher in
 * transportControlCodecDecoder already strips the PacketHeader
 * before calling into the codec). For PACKET_ALLIANCE_UPDATE the
 * thin wrapper decodeAllianceUpdate consumes the 1-byte sub-type
 * discriminator and delegates to one of three body decoders.
 *
 * Body decoder names match their ControlEventType for use in
 * s_bodyDecoders[].
 * ================================================================ */

static bool decodeAllianceRequestBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    if (len < ALLIANCE_BODY_PAYLOAD) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ALLIANCE_REQUEST;
    outEvt->u.allianceRequest.fromPlayer = buf[0];
    outEvt->u.allianceRequest.toPlayer   = buf[1];
    return true;
}

static bool decodeAllianceAcceptBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    if (len < ALLIANCE_QUIET_BODY_PAYLOAD) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ALLIANCE_ACCEPT;
    outEvt->u.allianceAccept.acceptedBy = buf[0];
    outEvt->u.allianceAccept.newMember  = buf[1];
    outEvt->u.allianceAccept.quiet      = buf[2];
    return true;
}

static bool decodeAllianceLeaveBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < ALLIANCE_QUIET_BODY_PAYLOAD) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ALLIANCE_LEAVE;
    outEvt->u.allianceLeave.playerNum = buf[0];
    outEvt->u.allianceLeave.quiet     = buf[2];
    return true;
}

static bool decodeAllianceResetBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < ALLIANCE_RESET_BODY_PAYLOAD) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_ALLIANCE_RESET;
    for (int i = 0; i < MAX_TANKS; i++) {
        outEvt->u.allianceReset.allies[i] = unpackU16(buf + 2 * i);
    }
    return true;
}

static bool decodeAllianceUpdate(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len < ALLIANCE_UPDATE_PAYLOAD) return false;
    switch (buf[0]) {
        case ALLIANCE_EVENT_REQUEST:
            return decodeAllianceRequestBody(buf + 1, len - 1, outEvt);
        case ALLIANCE_EVENT_ACCEPT:
            return decodeAllianceAcceptBody(buf + 1, len - 1, outEvt);
        case ALLIANCE_EVENT_LEAVE:
            return decodeAllianceLeaveBody(buf + 1, len - 1, outEvt);
        case ALLIANCE_EVENT_RESET:
            return decodeAllianceResetBody(buf + 1, len - 1, outEvt);
        default:
            return false;
    }
}

static bool decodePlayerJoinBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    /* Layout matches encodePlayerJoinBody's wire format. */
    const size_t fixedLen = 1 + PACKET_MAX_PLAYER_NAME + 2 + 1 + 1 + 1;
    if (len < fixedLen) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_PLAYER_JOIN;
    size_t pos = 0;
    outEvt->u.playerJoin.playerNum = buf[pos++];
    memcpy(outEvt->u.playerJoin.name, buf + pos, PACKET_MAX_PLAYER_NAME);
    outEvt->u.playerJoin.name[PACKET_MAX_PLAYER_NAME - 1] = '\0';
    pos += PACKET_MAX_PLAYER_NAME;
    outEvt->u.playerJoin.country[0] = (char)buf[pos++];
    outEvt->u.playerJoin.country[1] = (char)buf[pos++];
    outEvt->u.playerJoin.country[2] = '\0';
    outEvt->u.playerJoin.clientType  = buf[pos++];
    outEvt->u.playerJoin.clientFlags = buf[pos++];
    {
        BYTE numAllies = buf[pos++];
        if (numAllies > MAX_TANKS) numAllies = MAX_TANKS;
        if (pos + numAllies + 1 > len) return false;
        outEvt->u.playerJoin.numAllies = numAllies;
        if (numAllies > 0) {
            memcpy(outEvt->u.playerJoin.allies, buf + pos, numAllies);
        }
        pos += numAllies;
        outEvt->u.playerJoin.quiet = buf[pos];
    }
    return true;
}

static bool decodePlayerNameBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len < (size_t)(1 + PACKET_MAX_PLAYER_NAME + 1)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_PLAYER_NAME;
    outEvt->u.playerName.playerNum = buf[0];
    memcpy(outEvt->u.playerName.name, buf + 1, PACKET_MAX_PLAYER_NAME);
    outEvt->u.playerName.name[PACKET_MAX_PLAYER_NAME - 1] = '\0';
    outEvt->u.playerName.quiet = buf[1 + PACKET_MAX_PLAYER_NAME];
    return true;
}

static bool decodePlayerLeaveBody(const uint8_t *buf, size_t len,
                                  ControlEvent *outEvt) {
    /* Layout matches encodePlayerLeaveBody's wire format. */
    const size_t fixedLen = 1 + PACKET_MAX_PLAYER_NAME + 2 + 1;
    if (len < fixedLen) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_PLAYER_LEAVE;
    size_t pos = 0;
    outEvt->u.playerLeave.playerNum = buf[pos++];
    memcpy(outEvt->u.playerLeave.name, buf + pos, PACKET_MAX_PLAYER_NAME);
    outEvt->u.playerLeave.name[PACKET_MAX_PLAYER_NAME - 1] = '\0';
    pos += PACKET_MAX_PLAYER_NAME;
    outEvt->u.playerLeave.country[0] = (char)buf[pos++];
    outEvt->u.playerLeave.country[1] = (char)buf[pos++];
    outEvt->u.playerLeave.country[2] = '\0';
    outEvt->u.playerLeave.quiet = buf[pos];
    return true;
}

static bool decodeLobbySlotBody(const uint8_t *buf, size_t len,
                                ControlEvent *outEvt) {
    if (len < 2) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_SLOT;
    size_t pos = 0;
    BYTE playerNum = buf[pos++];
    if (playerNum >= MAX_TANKS) return false;
    outEvt->u.lobbySlot.playerNum = playerNum;
    ClientLobbySlot *slot = &outEvt->u.lobbySlot.slot;
    slot->connected = buf[pos++] ? true : false;
    if (slot->connected) {
        if (pos + 1 > len) return false;
        uint8_t nameLen = buf[pos++];
        if (nameLen > PACKET_MAX_PLAYER_NAME - 1) return false;
        if (pos + nameLen + 11 > len) return false;
        if (nameLen > 0) memcpy(slot->playerName, buf + pos, nameLen);
        slot->playerName[nameLen] = '\0';
        pos += nameLen;
        slot->teamNumber = buf[pos++];
        slot->ready  = buf[pos++] ? true : false;
        slot->isBot  = buf[pos++] ? true : false;
        slot->pingMs = (uint16_t)(buf[pos] << 8 | buf[pos + 1]);
        pos += 2;
        slot->countryCode[0] = (char)buf[pos++];
        slot->countryCode[1] = (char)buf[pos++];
        slot->countryCode[2] = '\0';
        slot->clientType  = buf[pos++];
        slot->clientFlags = buf[pos++];
        if (slot->clientType >= CLIENT_TYPE_COUNT)
            slot->clientType = CLIENT_TYPE_UNKNOWN;
        slot->startIdx = buf[pos++];
        slot->fielded  = buf[pos++] ? true : false;
    }
    return true;
}

static bool decodeSpectatorSlotBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < 2) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SPECTATOR_SLOT;
    size_t pos = 0;
    uint8_t specIdx = buf[pos++];
    if (specIdx >= MAX_SPECTATORS) return false;
    outEvt->u.spectatorSlot.specIdx = specIdx;
    ClientSpectatorSlot *slot = &outEvt->u.spectatorSlot.slot;
    slot->connected = buf[pos++] ? true : false;
    if (slot->connected) {
        if (pos + 1 > len) return false;
        uint8_t nameLen = buf[pos++];
        if (nameLen > PACKET_MAX_PLAYER_NAME - 1) return false;
        if (pos + nameLen + 4 > len) return false;
        if (nameLen > 0) memcpy(slot->playerName, buf + pos, nameLen);
        slot->playerName[nameLen] = '\0';
        pos += nameLen;
        slot->countryCode[0] = (char)buf[pos++];
        slot->countryCode[1] = (char)buf[pos++];
        slot->countryCode[2] = '\0';
        slot->clientType  = buf[pos++];
        slot->clientFlags = buf[pos++];
        if (slot->clientType >= CLIENT_TYPE_COUNT)
            slot->clientType = CLIENT_TYPE_UNKNOWN;
    }
    return true;
}

static bool decodeSpectatorChatBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < 2) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SPECTATOR_CHAT;
    size_t pos = 0;
    uint8_t specIdx = buf[pos++];
    if (specIdx >= MAX_SPECTATORS) return false;
    uint8_t msgLen = buf[pos++];
    if (pos + msgLen > len) return false;
    if (msgLen > PACKET_MAX_CHAT_MESSAGE) return false;
    outEvt->u.spectatorChat.specIdx = specIdx;
    outEvt->u.spectatorChat.bodyLen = msgLen;
    if (msgLen > 0) memcpy(outEvt->u.spectatorChat.body, buf + pos, msgLen);
    return true;
}

static bool decodeLobbySettingsBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < LOBBY_SETTINGS_WIRE_PAYLOAD_BASE) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_SETTINGS;
    size_t pos = 0;
    strncpy(outEvt->u.lobbySettings.mapName,
            (const char *)(buf + pos), MAP_STR_SIZE - 1);
    outEvt->u.lobbySettings.mapName[MAP_STR_SIZE - 1] = '\0';
    pos += MAP_STR_SIZE;
    outEvt->u.lobbySettings.lobbyGameType    = (gameType)buf[pos++];
    outEvt->u.lobbySettings.lobbyHiddenMines = buf[pos++] ? true : false;
    outEvt->u.lobbySettings.lobbyAiType      = buf[pos++];
    outEvt->u.lobbySettings.lobbyTimeLimit   = (int32_t)unpackU32(buf + pos);
    pos += 4;
    outEvt->u.lobbySettings.lobbyPillCount   = buf[pos++];
    outEvt->u.lobbySettings.lobbyBaseCount   = buf[pos++];
    outEvt->u.lobbySettings.lobbyStartCount  = buf[pos++];
    outEvt->u.lobbySettings.mapSkipAvailable = buf[pos++] ? true : false;
    outEvt->u.lobbySettings.netStat          = (netStatus)buf[pos++];
    outEvt->u.lobbySettings.hasLobby         = buf[pos++] ? true : false;
    outEvt->u.lobbySettings.lobbyOpenHost            = buf[pos++] ? true : false;
    outEvt->u.lobbySettings.lobbyAutoLockOnGameStart = buf[pos++] ? true : false;
    outEvt->u.lobbySettings.lobbyServerLocks         = unpackU32(buf + pos);
    pos += 4;
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyRanked = buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyAllowNewPlayers = buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyWbnAvailable = buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.uploadPolicy = (UploadPolicy)buf[pos++];
    }
    outEvt->u.lobbySettings.scriptUploadPolicy = SCRIPT_UPLOAD_ALLOW;
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scriptUploadPolicy =
            (ScriptUploadPolicy)buf[pos++];
    }
    outEvt->u.lobbySettings.scriptSharing = true;
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scriptSharing = buf[pos++] ? true : false;
    }
    if (len >= pos + 4) {
        outEvt->u.lobbySettings.lobbyStartDelay = (int32_t)unpackU32(buf + pos);
        pos += 4;
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.hostSlot = buf[pos++];
    }
    if (len >= pos + VIEW_CATEGORY_COUNT) {
        for (int vc = 0; vc < VIEW_CATEGORY_COUNT; vc++) {
            outEvt->u.lobbySettings.viewPolicy[vc] = (ViewPolicy)buf[pos++];
        }
    }
    if (len >= pos + (2 * VIEW_CATEGORY_COUNT)) {
        for (int vc = 0; vc < VIEW_CATEGORY_COUNT; vc++) {
            outEvt->u.lobbySettings.viewDecaySecs[vc] = unpackU16(buf + pos);
            pos += 2;
        }
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyClassicMode = buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyAlliesInTrees = buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        /* A byte this build does not recognise reads as ON, so an unknown
         * mode leaves voice working rather than silently disabling it. */
        switch (buf[pos++]) {
        case (uint8_t)serverVoiceOff:
            outEvt->u.lobbySettings.voiceMode = serverVoiceOff;
            break;
        case (uint8_t)serverVoiceProximity:
            outEvt->u.lobbySettings.voiceMode = serverVoiceProximity;
            break;
        default:
            outEvt->u.lobbySettings.voiceMode = serverVoiceOn;
            break;
        }
    }
    /* Both bytes are stored raw. The range check happens once, where the
     * client acts on them in clientSimApplyControl. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyOverviewWindow = buf[pos++];
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyLineOfSight = buf[pos++];
    }
    /* Absent means the sender predates the setting, and every such server
     * accepted smart pings — so the zero this arm leaves in place is the
     * right answer, not a guess. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbySmartPingsOff = buf[pos++] ? true : false;
    }
    /* The mods byte, in the fixed part of the body and ahead of the scenario
     * tail below. Adding it grew the fixed part and moved that tail down, so
     * a body written by a build without the byte does not decode against this
     * arm; the project does not mix builds across a wire change. The length
     * test below is a bounds check on a short body, not a version test. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyModsOff = buf[pos++] ? true : false;
    }
    /* Positional sound, also in the fixed part ahead of the scenario tail.
     * A short body leaves it false, which sends every sound centred. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyPositionalSound = buf[pos++] ? true : false;
    }
    /* Pillboxes start heated and the heated count, in the fixed part ahead
     * of the scenario tail as well. A short body leaves both zero: every
     * pillbox starts at the normal interval and the lobby offers nothing. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyPillsStartHeated =
            buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyHeatedPillCount = buf[pos++];
    }
    /* Pauses per player. Stored raw; the client clamps it where it applies
     * the event. A short body leaves it zero: players cannot pause. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyPausesPerPlayer = buf[pos++];
    }
    /* The host bot capacity, the last byte of the fixed part. A short body
     * reads as no cap, which the zero the memset left would not say: 0 is a
     * server that runs no bots. */
    outEvt->u.lobbySettings.lobbyHostBotCapacity =
        LOBBY_HOST_BOT_CAPACITY_WIRE_NONE;
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.lobbyHostBotCapacity = buf[pos++];
    }
    /* The scenario tail. A body that stops here came from a lobby with no
     * scenario, and the memset above has already left every field of it
     * empty with the source reading as lobbyScenarioNone. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioSource =
            (LobbyScenarioSource)buf[pos++];
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioExtraTeams = buf[pos++] ? true : false;
    }
    if (len >= pos + 1) {
        uint8_t nameLen = buf[pos++];
        if (nameLen > LOBBY_SCENARIO_NAME_LEN - 1) return false;
        if (len < pos + nameLen) return false;
        if (nameLen > 0) {
            memcpy(outEvt->u.lobbySettings.scenarioName, buf + pos, nameLen);
            pos += nameLen;
        }
        outEvt->u.lobbySettings.scenarioName[nameLen] = '\0';
    }
    if (len >= pos + 1) {
        uint8_t fileLen = buf[pos++];
        if (fileLen > LOBBY_SCENARIO_FILE_LEN - 1) return false;
        if (len < pos + fileLen) return false;
        if (fileLen > 0) {
            memcpy(outEvt->u.lobbySettings.scenarioFileName, buf + pos, fileLen);
            pos += fileLen;
        }
        outEvt->u.lobbySettings.scenarioFileName[fileLen] = '\0';
    }
    if (len >= pos + 1) {
        uint8_t descLen = buf[pos++];
        if (descLen > LOBBY_SCENARIO_DESC_LEN - 1) return false;
        if (len < pos + descLen) return false;
        if (descLen > 0) {
            memcpy(outEvt->u.lobbySettings.scenarioDescription, buf + pos,
                   descLen);
            pos += descLen;
        }
        outEvt->u.lobbySettings.scenarioDescription[descLen] = '\0';
    }
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioBaseGame = buf[pos++];
    }
    /* Absent means the sender predates the field, and every such server sent
     * scenarios, so the false the memset left is the right answer here too
     * rather than a guess. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioKeepsWinCondition =
            buf[pos++] ? true : false;
    }
    /* Absent means the sender predates this field as well, and false reads
       as unbound. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioBound = buf[pos++] ? true : false;
    }
    /* Absent means the sender predates this field too, and false reads as
       sandboxed, which every such server was. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioUnsafe = buf[pos++] ? true : false;
    }
    /* Absent means the sender predates this field, and every such server
       refused a lobby set to no bots whatever script was attached, so a
       missing byte reads as true. A body with no scenario tail at all
       leaves it false, beside a source that says there is no script. */
    if (len >= pos + 1) {
        outEvt->u.lobbySettings.scenarioNeedsBots = buf[pos++] ? true : false;
    } else if (outEvt->u.lobbySettings.scenarioSource != lobbyScenarioNone) {
        outEvt->u.lobbySettings.scenarioNeedsBots = true;
    }
    return true;
}

static bool decodeLobbyTeamMetaBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    /* Layout matches encodeLobbyTeamMetaBody. */
    if (len < 5) return false;
    uint8_t teamId    = buf[0];
    uint8_t color     = buf[1];
    uint8_t pool      = buf[2];
    uint8_t startSide = buf[3];
    uint8_t nameLen   = buf[4];
    if (teamId == 0 || teamId >= MAX_TANKS) return false;
    if (nameLen > LOBBY_TEAM_NAME_LEN - 1) return false;
    if (len < (size_t)(5 + nameLen)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_TEAM_META;
    outEvt->u.lobbyTeamMeta.teamId     = teamId;
    outEvt->u.lobbyTeamMeta.color      = color;
    outEvt->u.lobbyTeamMeta.namingPool = pool;
    outEvt->u.lobbyTeamMeta.startSide  = startSide;
    if (nameLen > 0) {
        memcpy(outEvt->u.lobbyTeamMeta.name, buf + 5, nameLen);
    }
    outEvt->u.lobbyTeamMeta.name[nameLen] = '\0';
    /* in_use is not on the wire — a team with any non-default field
     * is in use. */
    outEvt->u.lobbyTeamMeta.in_use =
        (nameLen > 0 || color != 0 || pool != 0 || startSide != 0) ? 1 : 0;
    return true;
}

static bool decodeLobbyBotConfigBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    /* Layout matches encodeLobbyBotConfigBody. */
    if (len < 5) return false;
    uint8_t slot    = buf[0];
    uint8_t diff    = buf[1];
    uint8_t pers    = buf[2];
    uint8_t mode    = buf[3];
    uint8_t nameLen = buf[4];
    if (slot >= MAX_TANKS) return false;
    if (nameLen > PACKET_MAX_PLAYER_NAME - 1) return false;
    if (len < (size_t)(5 + nameLen)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BOT_CONFIG;
    outEvt->u.lobbyBotConfig.slot        = slot;
    outEvt->u.lobbyBotConfig.difficulty  = diff;
    outEvt->u.lobbyBotConfig.personality = pers;
    outEvt->u.lobbyBotConfig.mode        = mode;
    if (nameLen > 0) {
        memcpy(outEvt->u.lobbyBotConfig.name, buf + 5, nameLen);
    }
    outEvt->u.lobbyBotConfig.name[nameLen] = '\0';
    return true;
}

static bool decodeLobbyBotBrainBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    /* Layout matches encodeLobbyBotBrainBody: [slot 1][brainIdx 1]. */
    if (len < 2) return false;
    uint8_t slot     = buf[0];
    uint8_t brainIdx = buf[1];
    if (slot >= MAX_TANKS) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BOT_BRAIN;
    outEvt->u.lobbyBotBrain.slot     = slot;
    outEvt->u.lobbyBotBrain.brainIdx = brainIdx;
    return true;
}

static bool decodeLobbyBrainListBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    /* Layout matches encodeLobbyBrainListBody: [count 1] then per
     * entry [nameLen 1][name][verLen 1][version]. */
    if (len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BRAIN_LIST;
    BrainList *list = &outEvt->u.lobbyBrainList.list;
    size_t pos = 0;
    uint8_t cnt = buf[pos++];
    if (cnt > BRAIN_LIST_MAX) cnt = BRAIN_LIST_MAX;
    int written = 0;
    for (uint8_t i = 0; i < cnt; i++) {
        if (pos + 1 > len) return false;
        uint8_t n = buf[pos++];
        if (n >= BRAIN_LIST_NAME_LEN || pos + n > len) return false;
        if (n > 0) memcpy(list->entries[written].name, buf + pos, n);
        list->entries[written].name[n] = '\0';
        pos += n;
        if (pos + 1 > len) return false;
        uint8_t v = buf[pos++];
        if (v >= BRAIN_LIST_VER_LEN || pos + v > len) return false;
        if (v > 0) memcpy(list->entries[written].version, buf + pos, v);
        list->entries[written].version[v] = '\0';
        pos += v;
        written++;
    }
    list->count = written;
    return true;
}

static bool decodeLobbyBotPoolChunkBody(const uint8_t *buf, size_t len,
                                        ControlEvent *outEvt) {
    /* Layout: [seq 1][count 1][fragLen 2 BE][frag fragLen]. */
    if (len < 4) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BOT_POOL_CHUNK;
    size_t pos = 0;
    outEvt->u.lobbyBotPoolChunk.seq   = buf[pos++];
    outEvt->u.lobbyBotPoolChunk.count = buf[pos++];
    uint16_t fl = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
    pos += 2;
    if (fl > LOBBY_BOT_POOL_CHUNK_FRAG_MAX) return false;
    if (pos + fl > len) return false;
    outEvt->u.lobbyBotPoolChunk.fragLen = fl;
    if (fl > 0) memcpy(outEvt->u.lobbyBotPoolChunk.frag, buf + pos, fl);
    return true;
}

static bool decodeLobbyBrainDocsChunkBody(const uint8_t *buf, size_t len,
                                          ControlEvent *outEvt) {
    /* Layout: [brainIdx 1][seq 1][count 1][fragLen 2 BE][frag fragLen]. */
    if (len < 5) return false;
    size_t pos = 0;
    uint8_t brainIdx = buf[pos++];
    if (brainIdx >= BRAIN_LIST_MAX) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BRAIN_DOCS_CHUNK;
    outEvt->u.lobbyBrainDocsChunk.brainIdx = brainIdx;
    outEvt->u.lobbyBrainDocsChunk.seq      = buf[pos++];
    outEvt->u.lobbyBrainDocsChunk.count    = buf[pos++];
    uint16_t fl = (uint16_t)(((uint16_t)buf[pos] << 8) | buf[pos + 1]);
    pos += 2;
    if (fl > LOBBY_BRAIN_DOCS_FRAG_MAX) return false;
    if (pos + fl > len) return false;
    outEvt->u.lobbyBrainDocsChunk.fragLen = fl;
    if (fl > 0) memcpy(outEvt->u.lobbyBrainDocsChunk.frag, buf + pos, fl);
    return true;
}

static bool decodeLobbyBotPoolInfoBody(const uint8_t *buf, size_t len,
                                       ControlEvent *outEvt) {
    uint32_t id, blobLen;
    if (len != LOBBY_BOT_POOL_INFO_BODY_LEN) return false;
    id      = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
              ((uint32_t)buf[2] << 8) | (uint32_t)buf[3];
    blobLen = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) |
              ((uint32_t)buf[6] << 8) | (uint32_t)buf[7];
    if ((id == 0) != (blobLen == 0)) return false;
    if (blobLen > LOBBY_BOT_CATALOG_WIRE_MAX) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BOT_POOL_INFO;
    outEvt->u.lobbyBotPoolInfo.id  = id;
    outEvt->u.lobbyBotPoolInfo.len = blobLen;
    return true;
}

static bool decodeLobbyBrainAnnounceBody(const uint8_t *buf, size_t len,
                                         ControlEvent *outEvt) {
    /* Layout: see encodeLobbyBrainAnnounceBody. */
    uint8_t  idx;
    uint32_t gen;
    uint16_t dl, al;
    if (len < LOBBY_BRAIN_ANNOUNCE_FIXED) return false;
    idx = buf[0];
    gen = ((uint32_t)buf[1] << 24) | ((uint32_t)buf[2] << 16) |
          ((uint32_t)buf[3] << 8) | (uint32_t)buf[4];
    dl  = (uint16_t)(((uint16_t)buf[5] << 8) | buf[6]);
    al  = (uint16_t)(((uint16_t)buf[7] << 8) | buf[8]);
    if (idx >= BRAIN_LIST_MAX) return false;
    if (dl > BRAIN_DOCS_MAX || al > BRAIN_ANNOUNCE_MAX) return false;
    if ((gen == 0) != (dl == 0)) return false;
    if (len != (size_t)LOBBY_BRAIN_ANNOUNCE_FIXED + al) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_BRAIN_ANNOUNCE;
    outEvt->u.lobbyBrainAnnounce.brainIdx    = idx;
    outEvt->u.lobbyBrainAnnounce.docsGen     = gen;
    outEvt->u.lobbyBrainAnnounce.docsLen     = dl;
    outEvt->u.lobbyBrainAnnounce.announceLen = al;
    if (al > 0) {
        memcpy(outEvt->u.lobbyBrainAnnounce.announce,
               buf + LOBBY_BRAIN_ANNOUNCE_FIXED, al);
    }
    outEvt->u.lobbyBrainAnnounce.announce[al] = '\0';
    return true;
}

static bool decodeLobbyMapChangeBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_MAP_CHANGE;
    return true;
}

static bool decodeBalanceProposalBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    if (len < MAX_TANKS) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BALANCE_PROPOSAL;
    memcpy(outEvt->u.balanceProposal.teamForSlot, buf, MAX_TANKS);
    return true;
}

static bool decodeMapSkipStateBody(const uint8_t *buf, size_t len,
                                   ControlEvent *outEvt) {
    if (len < MAX_TANKS) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_MAP_SKIP_STATE;
    memcpy(outEvt->u.mapSkipState.votes, buf, MAX_TANKS);
    return true;
}

static bool decodeGamePhaseLobbyBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_GAME_PHASE_LOBBY;
    return true;
}

static bool decodeGamePhaseCountdownBody(const uint8_t *buf, size_t len,
                                         ControlEvent *outEvt) {
    if (len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_GAME_PHASE_COUNTDOWN;
    outEvt->u.gamePhase.countdownSeconds = buf[0];
    return true;
}

static bool decodeGamePhaseRunningBody(const uint8_t *buf, size_t len,
                                       ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_GAME_PHASE_RUNNING;
    return true;
}

static bool decodeGamePhaseGameOverBody(const uint8_t *buf, size_t len,
                                        ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_GAME_PHASE_GAME_OVER;
    return true;
}

static bool decodeGameOverBody(const uint8_t *buf, size_t len,
                               ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_GAME_OVER;
    return true;
}

static bool decodeServerShutdownBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SERVER_SHUTDOWN;
    return true;
}

static bool decodeLobbySyncCompleteBody(const uint8_t *buf, size_t len,
                                        ControlEvent *outEvt) {
    (void)buf; (void)len;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_SYNC_COMPLETE;
    return true;
}

static bool decodeChatBody(const uint8_t *buf, size_t len,
                           ControlEvent *outEvt) {
    if (len < 2) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_CHAT;
    outEvt->u.chat.fromPlayer = buf[0];
    outEvt->u.chat.destPlayer = buf[1];
    {
        size_t bodyLen = len - 2;
        if (bodyLen > CHAT_BODY_MAX) bodyLen = CHAT_BODY_MAX;
        outEvt->u.chat.bodyLen = (uint16_t)bodyLen;
        if (bodyLen > 0) memcpy(outEvt->u.chat.body, buf + 2, bodyLen);
    }
    return true;
}

static bool decodeGameVoteStateBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < 11) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_GAME_VOTE_STATE;
    outEvt->u.gameVoteState.kind             = buf[0];
    outEvt->u.gameVoteState.active           = buf[1];
    outEvt->u.gameVoteState.triggerSrc       = buf[2];
    outEvt->u.gameVoteState.teamId           = buf[3];
    outEvt->u.gameVoteState.threshold        = buf[4];
    outEvt->u.gameVoteState.yesCount         = buf[5];
    outEvt->u.gameVoteState.noCount          = buf[6];
    outEvt->u.gameVoteState.eligibleCount    = buf[7];
    outEvt->u.gameVoteState.secondsRemaining = buf[8];
    outEvt->u.gameVoteState.votes            = unpackU16(buf + 9);
    return true;
}

static bool decodeCommandRejectedBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    if (len < 7) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_COMMAND_REJECTED;
    outEvt->u.commandRejected.origCmdSeq  = unpackU32(buf);
    outEvt->u.commandRejected.origCmdType = buf[4];
    outEvt->u.commandRejected.reasonCode  = buf[5];
    outEvt->u.commandRejected.origSlot    = buf[6];
    return true;
}

static bool decodeBalanceFailedBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BALANCE_FAILED;
    outEvt->u.balanceFailed.reasonCode = buf[0];
    return true;
}

static bool decodeShellDeathBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (len < 10) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SHELL_DEATH;
    outEvt->u.shellDeath.fireTick = unpackU32(buf);
    outEvt->u.shellDeath.impactWX = unpackU16(buf + 4);
    outEvt->u.shellDeath.impactWY = unpackU16(buf + 6);
    outEvt->u.shellDeath.owner    = buf[8];
    outEvt->u.shellDeath.outcome  = buf[9];
    return true;
}

static bool decodeChannelResetBody(const uint8_t *buf, size_t len,
                                   ControlEvent *outEvt) {
    uint8_t mask;
    size_t pos = 1;
    int c;
    uint32_t *const fields[4] = {
        &outEvt->u.channelReset.ch0Baseline,
        &outEvt->u.channelReset.ch1Baseline,
        NULL,                            /* ch2 (control) never carried */
        &outEvt->u.channelReset.ch3Baseline,
    };
    if (len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_CHANNEL_RESET;
    mask = buf[0];
    for (c = 0; c < 4; c++) {
        if (mask & (1u << c)) {
            uint32_t v;
            if (pos + 4 > len) return false;
            v = unpackU32(buf + pos);
            pos += 4;
            if (fields[c] != NULL) *fields[c] = v;
        }
    }
    outEvt->u.channelReset.channelMask = mask;
    return true;
}

/* ================================================================
 * The four a scenario presents with. Each is body-only on
 * CHANNEL_CONTROL, as CTRL_ENTITY_SYNC and CTRL_SIM_RULES are: no
 * full-packet wrapper, no PACKET_* type, so each registers in the
 * body tables and not in s_encoders.
 *
 * destTeam and destPlayer do not travel. They are recipient filters
 * read by udpClientDeliverControl before the encoder is reached, so
 * an event that arrives at a client is one addressed to it; every
 * decoder here sets destPlayer = 0xFF for the same reason
 * decodeServerTextBody does — 0 is a real slot, and a field a decoder
 * leaves alone is a zero on every wire client.
 * ================================================================ */

/* CTRL_SCN_PANEL body: [panel 1][len 2 BE][bytes × len]. */

/* recipient: safe — ignored. The list is the same for everyone it
 * reaches; who reaches it is settled before the encoder is called. */
static EncodeResult encodeScnPanelBody(const ControlEvent *evt,
                                       const struct UdpServerClient *recipient,
                                       uint8_t *buf, size_t bufCap,
                                       size_t *outLen) {
    size_t len;
    size_t needed;
    (void)recipient;
    len = evt->u.scnPanel.len;
    if (len > SCN_PANEL_MAX) return ENCODE_OVERFLOW;
    needed = 3 + len;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    buf[0] = evt->u.scnPanel.panel;
    packU16(buf + 1, (uint16_t)len);
    if (len > 0) {
        memcpy(buf + 3, evt->u.scnPanel.bytes, len);
    }
    *outLen = needed;
    return ENCODE_OK;
}

static bool decodeScnPanelBody(const uint8_t *buf, size_t len,
                               ControlEvent *outEvt) {
    size_t listLen;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < 3) return false;
    listLen = unpackU16(buf + 1);
    if (listLen > SCN_PANEL_MAX) return false;
    /* The declared length has to be exactly what follows it: a body
     * that says more than it carries would read past the buffer, and
     * one that says less is not the list that was sent. */
    if (len != 3 + listLen) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCN_PANEL;
    outEvt->u.scnPanel.destPlayer = 0xFF;
    outEvt->u.scnPanel.panel = buf[0];
    outEvt->u.scnPanel.len = (uint16_t)listLen;
    if (listLen > 0) {
        memcpy(outEvt->u.scnPanel.bytes, buf + 3, listLen);
    }
    return true;
}

/* CTRL_SCN_SCORE body: [kind 1][target 1][score 4 BE signed][labelLen 1]
 * [label × labelLen]. */

/* recipient: safe — ignored. A scenario's scores are public. */
static EncodeResult encodeScnScoreBody(const ControlEvent *evt,
                                       const struct UdpServerClient *recipient,
                                       uint8_t *buf, size_t bufCap,
                                       size_t *outLen) {
    size_t labelLen;
    size_t needed;
    (void)recipient;
    labelLen = strnlen(evt->u.scnScore.label, sizeof(evt->u.scnScore.label));
    /* One below the field, because that is what the decoder takes: label[]
     * has no room for a terminator past its last byte, so a label filling
     * all sixteen decodes as one byte too long and the body is refused.
     * Capped here so the encoder cannot put a body on the wire its own
     * decoder throws away. */
    if (labelLen > sizeof(evt->u.scnScore.label) - 1) {
        labelLen = sizeof(evt->u.scnScore.label) - 1;
    }
    needed = 7 + labelLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    buf[0] = evt->u.scnScore.kind;
    buf[1] = evt->u.scnScore.target;
    packU32(buf + 2, (uint32_t)evt->u.scnScore.score);
    buf[6] = (uint8_t)labelLen;
    if (labelLen > 0) {
        memcpy(buf + 7, evt->u.scnScore.label, labelLen);
    }
    *outLen = needed;
    return ENCODE_OK;
}

static bool decodeScnScoreBody(const uint8_t *buf, size_t len,
                               ControlEvent *outEvt) {
    size_t labelLen;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < 7) return false;
    labelLen = buf[6];
    /* label[] has no room for a terminator past its last byte, so a
     * length that fills it exactly is already one too many. */
    if (labelLen >= sizeof(outEvt->u.scnScore.label)) return false;
    if (len != 7 + labelLen) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCN_SCORE;
    outEvt->u.scnScore.kind = buf[0];
    outEvt->u.scnScore.target = buf[1];
    outEvt->u.scnScore.score = (int32_t)unpackU32(buf + 2);
    if (labelLen > 0) {
        memcpy(outEvt->u.scnScore.label, buf + 7, labelLen);
    }
    outEvt->u.scnScore.label[labelLen] = '\0';
    return true;
}

/* CTRL_SCN_ANNOUNCE body: [ticks 2 BE][text][0x00 x 1 y 1], where the last
 * three bytes are only there when the script gave the line a position.
 *
 * The text carries no terminator on the wire, the way the chat bodies do
 * it; the decoder terminates what it stores. A positioned line puts one
 * 0x00 after the text and the two position bytes after that: the centre of
 * the line across and down the view, 0 to SCN_ANNOUNCE_POS_MAX each. An
 * older client takes the whole rest of the body as the text: it stores the
 * text, the 0x00 ends the string there, and it draws the line where it
 * always drew one. The one thing it cannot take is a positioned line of
 * more than PACKET_MAX_CHAT_MESSAGE - 3 bytes, whose body is then past its
 * field: it skips that line and shows nothing, so the senders refuse one
 * (SCN_ANNOUNCE_POSITIONED_TEXT_MAX). A line with no position is sent
 * exactly as before, so an older client sees no difference at all for it. */

/* recipient: safe — ignored. */
static EncodeResult encodeScnAnnounceBody(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    size_t textLen;
    size_t needed;
    bool   positioned;
    (void)recipient;
    textLen = strnlen(evt->u.scnAnnounce.text, sizeof(evt->u.scnAnnounce.text));
    if (textLen > PACKET_MAX_CHAT_MESSAGE) textLen = PACKET_MAX_CHAT_MESSAGE;
    positioned = evt->u.scnAnnounce.hasPos != 0 && textLen > 0;
    needed = 2 + textLen + (positioned ? 3u : 0u);
    if (bufCap < needed) return ENCODE_OVERFLOW;
    packU16(buf, evt->u.scnAnnounce.ticks);
    if (textLen > 0) {
        memcpy(buf + 2, evt->u.scnAnnounce.text, textLen);
    }
    if (positioned) {
        buf[2 + textLen]     = 0x00;
        buf[2 + textLen + 1] = evt->u.scnAnnounce.posX;
        buf[2 + textLen + 2] = evt->u.scnAnnounce.posY;
    }
    *outLen = needed;
    return ENCODE_OK;
}

/* A position byte as this build reads it: past the max is the max. */
static uint8_t scnAnnouncePosByte(uint8_t b) {
    return (b > (uint8_t)SCN_ANNOUNCE_POS_MAX) ? (uint8_t)SCN_ANNOUNCE_POS_MAX
                                               : b;
}

static bool decodeScnAnnounceBody(const uint8_t *buf, size_t len,
                                  ControlEvent *outEvt) {
    size_t         textLen;
    const uint8_t *nul;
    bool           positioned = false;
    uint8_t        posX = 0;
    uint8_t        posY = 0;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < 2) return false;
    textLen = len - 2;
    /* The text runs to the first 0x00 or to the end of the body. What
     * follows a 0x00 is the extension: the two position bytes, and anything
     * after them that a later build adds and this one does not read. Fewer
     * than two bytes there is no position. */
    nul = (textLen > 0) ? (const uint8_t *)memchr(buf + 2, 0, textLen) : NULL;
    if (nul != NULL) {
        size_t extLen = textLen - (size_t)(nul - (buf + 2)) - 1;
        textLen = (size_t)(nul - (buf + 2));
        if (extLen >= 2) {
            positioned = true;
            posX = scnAnnouncePosByte(nul[1]);
            posY = scnAnnouncePosByte(nul[2]);
        }
    }
    /* A text longer than the field is refused rather than truncated: a
     * cut announcement is a different line from the one the scenario
     * wrote, and the sender had the same cap to measure against. */
    if (textLen >= sizeof(outEvt->u.scnAnnounce.text)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCN_ANNOUNCE;
    outEvt->u.scnAnnounce.destPlayer = 0xFF;
    outEvt->u.scnAnnounce.ticks = unpackU16(buf);
    /* A clear has no text to put anywhere, so it has no position. */
    if (positioned && textLen > 0) {
        outEvt->u.scnAnnounce.hasPos = 1;
        outEvt->u.scnAnnounce.posX   = posX;
        outEvt->u.scnAnnounce.posY   = posY;
    }
    if (textLen > 0) {
        memcpy(outEvt->u.scnAnnounce.text, buf + 2, textLen);
    }
    outEvt->u.scnAnnounce.text[textLen] = '\0';
    return true;
}

/* CTRL_SCN_STATUS body: [endsAt 4 BE][text, the rest of the body].
 *
 * endsAt is the server tick the countdown runs to, SCN_STATUS_NO_COUNTDOWN
 * for none. The text carries no terminator, as the announcement's does, and
 * an empty text is the clear. A 0x00 in the body ends the text: whatever
 * follows it is room for a later build to add fields, and this one skips
 * it, the way the announcement's position rides. */

/* recipient: safe — ignored. */
static EncodeResult encodeScnStatusBody(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    size_t textLen;
    size_t needed;
    (void)recipient;
    textLen = strnlen(evt->u.scnStatus.text, sizeof(evt->u.scnStatus.text));
    if (textLen > PACKET_MAX_CHAT_MESSAGE) textLen = PACKET_MAX_CHAT_MESSAGE;
    needed = 4 + textLen;
    if (bufCap < needed) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.scnStatus.endsAt);
    if (textLen > 0) {
        memcpy(buf + 4, evt->u.scnStatus.text, textLen);
    }
    *outLen = needed;
    return ENCODE_OK;
}

static bool decodeScnStatusBody(const uint8_t *buf, size_t len,
                                ControlEvent *outEvt) {
    size_t         textLen;
    const uint8_t *nul;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < 4) return false;
    textLen = len - 4;
    nul = (textLen > 0) ? (const uint8_t *)memchr(buf + 4, 0, textLen) : NULL;
    if (nul != NULL) {
        textLen = (size_t)(nul - (buf + 4));
    }
    if (textLen >= sizeof(outEvt->u.scnStatus.text)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCN_STATUS;
    outEvt->u.scnStatus.destPlayer = 0xFF;
    outEvt->u.scnStatus.endsAt = unpackU32(buf);
    if (textLen > 0) {
        memcpy(outEvt->u.scnStatus.text, buf + 4, textLen);
    }
    outEvt->u.scnStatus.text[textLen] = '\0';
    return true;
}

/* CTRL_SCN_POPUP body: [text, the whole body].
 *
 * The text carries no terminator and is 1 to SCN_POPUP_TEXT_MAX bytes; an
 * empty body is not a popup and is refused. A 0x00 in the body ends the
 * text: whatever follows it is room for a later build to add fields, and
 * this one skips it, as the status line's decoder does. */

/* recipient: safe — ignored. */
static EncodeResult encodeScnPopupBody(const ControlEvent *evt,
                                       const struct UdpServerClient *recipient,
                                       uint8_t *buf, size_t bufCap,
                                       size_t *outLen) {
    size_t textLen;
    (void)recipient;
    textLen = strnlen(evt->u.scnPopup.text, sizeof(evt->u.scnPopup.text));
    if (textLen == 0) return ENCODE_SKIP;   /* nothing to show */
    if (textLen > SCN_POPUP_TEXT_MAX) return ENCODE_OVERFLOW;
    if (bufCap < textLen) return ENCODE_OVERFLOW;
    memcpy(buf, evt->u.scnPopup.text, textLen);
    *outLen = textLen;
    return ENCODE_OK;
}

static bool decodeScnPopupBody(const uint8_t *buf, size_t len,
                               ControlEvent *outEvt) {
    size_t         textLen;
    const uint8_t *nul;
    if (buf == NULL || outEvt == NULL) return false;
    textLen = len;
    nul = (textLen > 0) ? (const uint8_t *)memchr(buf, 0, textLen) : NULL;
    if (nul != NULL) {
        textLen = (size_t)(nul - buf);
    }
    if (textLen == 0) return false;
    if (textLen >= sizeof(outEvt->u.scnPopup.text)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCN_POPUP;
    outEvt->u.scnPopup.destPlayer = 0xFF;
    memcpy(outEvt->u.scnPopup.text, buf, textLen);
    outEvt->u.scnPopup.text[textLen] = '\0';
    return true;
}

/* -- Bot Host events --------------------------------------------------
 *
 * Strings travel as [len 1][bytes len], with no terminator. A length that
 * does not fit the field it decodes into is refused, so a decoded event
 * always holds terminated strings. */

/* Writes one length-prefixed string. False when it does not fit. */
static bool botHostPutStr(uint8_t *buf, size_t cap, size_t *pos,
                          const char *str, size_t fieldCap) {
    size_t n = strnlen(str, fieldCap);
    if (n >= fieldCap || n > 255) return false;
    if (*pos + 1 + n > cap) return false;
    buf[(*pos)++] = (uint8_t)n;
    memcpy(buf + *pos, str, n);
    *pos += n;
    return true;
}

/* Reads one length-prefixed string into a field of fieldCap bytes. */
static bool botHostGetStr(const uint8_t *buf, size_t len, size_t *pos,
                          char *out, size_t fieldCap) {
    size_t n;
    if (*pos + 1 > len) return false;
    n = buf[(*pos)++];
    if (n >= fieldCap || *pos + n > len) return false;
    memcpy(out, buf + *pos, n);
    out[n] = '\0';
    *pos += n;
    return true;
}

/* CTRL_BOT_HOST_ASSIGN body:
 *   [seat 1][reload 1][ai 1][team 1][gen 2][startTick 4][brainVersion 4]
 *   [token BOT_HOST_TOKEN_LEN][name str][brain str][initArg str] */
#define BOT_HOST_ASSIGN_FIXED_LEN (4 + 2 + 4 + 4 + BOT_HOST_TOKEN_LEN)

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostAssignBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    if (bufCap < BOT_HOST_ASSIGN_FIXED_LEN) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botHostAssign.seat;
    buf[pos++] = evt->u.botHostAssign.reload;
    buf[pos++] = evt->u.botHostAssign.ai;
    buf[pos++] = evt->u.botHostAssign.team;
    packU16(buf + pos, evt->u.botHostAssign.gen);           pos += 2;
    packU32(buf + pos, evt->u.botHostAssign.startTick);     pos += 4;
    packU32(buf + pos, evt->u.botHostAssign.brainVersion);  pos += 4;
    memcpy(buf + pos, evt->u.botHostAssign.token, BOT_HOST_TOKEN_LEN);
    pos += BOT_HOST_TOKEN_LEN;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botHostAssign.name,
                       sizeof(evt->u.botHostAssign.name)) ||
        !botHostPutStr(buf, bufCap, &pos, evt->u.botHostAssign.brain,
                       sizeof(evt->u.botHostAssign.brain)) ||
        !botHostPutStr(buf, bufCap, &pos, evt->u.botHostAssign.initArg,
                       sizeof(evt->u.botHostAssign.initArg))) {
        return ENCODE_OVERFLOW;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotHostAssignBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < BOT_HOST_ASSIGN_FIXED_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_ASSIGN;
    outEvt->u.botHostAssign.seat   = buf[pos++];
    outEvt->u.botHostAssign.reload = buf[pos++];
    outEvt->u.botHostAssign.ai     = buf[pos++];
    outEvt->u.botHostAssign.team   = buf[pos++];
    outEvt->u.botHostAssign.gen          = unpackU16(buf + pos); pos += 2;
    outEvt->u.botHostAssign.startTick    = unpackU32(buf + pos); pos += 4;
    outEvt->u.botHostAssign.brainVersion = unpackU32(buf + pos); pos += 4;
    memcpy(outEvt->u.botHostAssign.token, buf + pos, BOT_HOST_TOKEN_LEN);
    pos += BOT_HOST_TOKEN_LEN;
    if (outEvt->u.botHostAssign.seat >= MAX_TANKS) return false;
    if (!botHostGetStr(buf, len, &pos, outEvt->u.botHostAssign.name,
                       sizeof(outEvt->u.botHostAssign.name)) ||
        !botHostGetStr(buf, len, &pos, outEvt->u.botHostAssign.brain,
                       sizeof(outEvt->u.botHostAssign.brain)) ||
        !botHostGetStr(buf, len, &pos, outEvt->u.botHostAssign.initArg,
                       sizeof(outEvt->u.botHostAssign.initArg))) {
        return false;
    }
    return pos == len;
}

/* CTRL_BOT_HOST_UNASSIGN body: [seat 1]. */
/* recipient: safe — ignored. */
static EncodeResult encodeBotHostUnassignBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < 1) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostUnassign.seat;
    *outLen = 1;
    return ENCODE_OK;
}

static bool decodeBotHostUnassignBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len != 1) return false;
    if (buf[0] >= MAX_TANKS) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_UNASSIGN;
    outEvt->u.botHostUnassign.seat = buf[0];
    return true;
}

/* CTRL_BOT_INIT_TABLE and CTRL_BOT_HINT body:
 *   [seat 1][idx 1][count 1][key str][value str]
 * count is at most SCN_TABLE_MAX, and idx is below count unless count is 0,
 * when idx is 0 and both strings are empty. */
static EncodeResult encodeBotTableEntryBody(const ControlEvent *evt,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    size_t pos = 0;
    if (bufCap < 3) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botTableEntry.seat;
    buf[pos++] = evt->u.botTableEntry.idx;
    buf[pos++] = evt->u.botTableEntry.count;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botTableEntry.key,
                       sizeof(evt->u.botTableEntry.key)) ||
        !botHostPutStr(buf, bufCap, &pos, evt->u.botTableEntry.value,
                       sizeof(evt->u.botTableEntry.value))) {
        return ENCODE_OVERFLOW;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotTableEntryBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt,
                                    ControlEventType type) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL || len < 3) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = type;
    outEvt->u.botTableEntry.seat  = buf[pos++];
    outEvt->u.botTableEntry.idx   = buf[pos++];
    outEvt->u.botTableEntry.count = buf[pos++];
    if (outEvt->u.botTableEntry.seat >= MAX_TANKS) return false;
    if (outEvt->u.botTableEntry.count > SCN_TABLE_MAX) return false;
    if (outEvt->u.botTableEntry.count == 0) {
        if (outEvt->u.botTableEntry.idx != 0) return false;
    } else if (outEvt->u.botTableEntry.idx >= outEvt->u.botTableEntry.count) {
        return false;
    }
    if (!botHostGetStr(buf, len, &pos, outEvt->u.botTableEntry.key,
                       sizeof(outEvt->u.botTableEntry.key)) ||
        !botHostGetStr(buf, len, &pos, outEvt->u.botTableEntry.value,
                       sizeof(outEvt->u.botTableEntry.value))) {
        return false;
    }
    return pos == len;
}

/* recipient: safe — ignored. */
static EncodeResult encodeBotInitTableBody(const ControlEvent *evt,
                                           const struct UdpServerClient *recipient,
                                           uint8_t *buf, size_t bufCap,
                                           size_t *outLen) {
    (void)recipient;
    return encodeBotTableEntryBody(evt, buf, bufCap, outLen);
}

static bool decodeBotInitTableBody(const uint8_t *buf, size_t len,
                                   ControlEvent *outEvt) {
    return decodeBotTableEntryBody(buf, len, outEvt, CTRL_BOT_INIT_TABLE);
}

/* recipient: safe — ignored. */
static EncodeResult encodeBotHintBody(const ControlEvent *evt,
                                      const struct UdpServerClient *recipient,
                                      uint8_t *buf, size_t bufCap,
                                      size_t *outLen) {
    (void)recipient;
    return encodeBotTableEntryBody(evt, buf, bufCap, outLen);
}

static bool decodeBotHintBody(const uint8_t *buf, size_t len,
                              ControlEvent *outEvt) {
    return decodeBotTableEntryBody(buf, len, outEvt, CTRL_BOT_HINT);
}

/* CTRL_BOT_TEAM_MSG body: [seat 1][fromPlayer 1][text str]. The text is
 * never empty. */
/* recipient: safe — ignored. */
static EncodeResult encodeBotTeamMsgBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    if (evt->u.botTeamMsg.text[0] == '\0') return ENCODE_SKIP;
    if (bufCap < 2) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botTeamMsg.seat;
    buf[pos++] = evt->u.botTeamMsg.fromPlayer;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botTeamMsg.text,
                       sizeof(evt->u.botTeamMsg.text))) {
        return ENCODE_OVERFLOW;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotTeamMsgBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL || len < 3) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_TEAM_MSG;
    outEvt->u.botTeamMsg.seat       = buf[pos++];
    outEvt->u.botTeamMsg.fromPlayer = buf[pos++];
    if (outEvt->u.botTeamMsg.seat >= MAX_TANKS ||
        outEvt->u.botTeamMsg.fromPlayer >= MAX_TANKS) {
        return false;
    }
    if (!botHostGetStr(buf, len, &pos, outEvt->u.botTeamMsg.text,
                       sizeof(outEvt->u.botTeamMsg.text))) {
        return false;
    }
    if (outEvt->u.botTeamMsg.text[0] == '\0') return false;
    return pos == len;
}

/* CTRL_BOT_HOST_STATUS body:
 *   [idx 1][connected 1][state 1][percent 1][used 1][slots 1][seats 2]
 *   [recState 1][recPercent 1][recBotsDone 1][recBots 1][name str]. seats
 * has bit n set for player n placed on the host. A row with connected 0
 * carries an empty name. */
#define BOT_HOST_STATUS_FIXED_LEN 12

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostStatusBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    if (bufCap < BOT_HOST_STATUS_FIXED_LEN) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botHostStatus.idx;
    buf[pos++] = evt->u.botHostStatus.connected;
    buf[pos++] = evt->u.botHostStatus.state;
    buf[pos++] = evt->u.botHostStatus.percent;
    buf[pos++] = evt->u.botHostStatus.used;
    buf[pos++] = evt->u.botHostStatus.slots;
    packU16(buf + pos, evt->u.botHostStatus.seats);
    pos += 2;
    buf[pos++] = evt->u.botHostStatus.recState;
    buf[pos++] = evt->u.botHostStatus.recPercent;
    buf[pos++] = evt->u.botHostStatus.recBotsDone;
    buf[pos++] = evt->u.botHostStatus.recBots;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botHostStatus.name,
                       sizeof(evt->u.botHostStatus.name))) {
        return ENCODE_OVERFLOW;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotHostStatusBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < BOT_HOST_STATUS_FIXED_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_STATUS;
    outEvt->u.botHostStatus.idx       = buf[pos++];
    outEvt->u.botHostStatus.connected = buf[pos++] ? 1 : 0;
    outEvt->u.botHostStatus.state     = buf[pos++];
    outEvt->u.botHostStatus.percent   = buf[pos++];
    outEvt->u.botHostStatus.used      = buf[pos++];
    outEvt->u.botHostStatus.slots     = buf[pos++];
    outEvt->u.botHostStatus.seats     = unpackU16(buf + pos);
    pos += 2;
    outEvt->u.botHostStatus.recState   = buf[pos++];
    outEvt->u.botHostStatus.recPercent = buf[pos++];
    outEvt->u.botHostStatus.recBotsDone = buf[pos++];
    outEvt->u.botHostStatus.recBots     = buf[pos++];
    if (outEvt->u.botHostStatus.recState > BOT_HOST_REC_STATE_MERGING ||
        outEvt->u.botHostStatus.recPercent > 100 ||
        outEvt->u.botHostStatus.recBots > MAX_TANKS ||
        outEvt->u.botHostStatus.recBotsDone >
            outEvt->u.botHostStatus.recBots) {
        return false;
    }
    if (outEvt->u.botHostStatus.idx >= BOT_HOST_STATUS_ROWS) return false;
    if (outEvt->u.botHostStatus.state > BOT_HOST_SYNC_LATE) return false;
    if (outEvt->u.botHostStatus.percent > 100) return false;
    if (outEvt->u.botHostStatus.used > MAX_TANKS ||
        outEvt->u.botHostStatus.slots > MAX_TANKS) {
        return false;
    }
    {
        /* Each bot the host runs is one seat bit. */
        uint16_t m = outEvt->u.botHostStatus.seats;
        int n = 0;
        while (m != 0) {
            n += (int)(m & 1u);
            m >>= 1;
        }
        if (n != outEvt->u.botHostStatus.used) return false;
    }
    if (!botHostGetStr(buf, len, &pos, outEvt->u.botHostStatus.name,
                       sizeof(outEvt->u.botHostStatus.name))) {
        return false;
    }
    return pos == len;
}

/* CTRL_BOT_HOST_CPU body: [idx 1][cpu 1]. idx is a row below
 * BOT_HOST_STATUS_ROWS, or BOT_HOST_CPU_IDX_SELF from a Bot Host. Bytes
 * after the two are skipped, so the message can grow; a cpu byte that is
 * not a percent or BOT_HOST_CPU_UNDER_ONE reads as unknown. */
#define BOT_HOST_CPU_LEN 2

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostCpuBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_CPU_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostCpu.idx;
    buf[1] = botHostCpuFromWire(evt->u.botHostCpu.cpu);
    *outLen = BOT_HOST_CPU_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostCpuBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_CPU_LEN) return false;
    if (buf[0] >= BOT_HOST_STATUS_ROWS && buf[0] != BOT_HOST_CPU_IDX_SELF) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_CPU;
    outEvt->u.botHostCpu.idx = buf[0];
    outEvt->u.botHostCpu.cpu = botHostCpuFromWire(buf[1]);
    return true;
}

/* CTRL_BOT_HOST_CPU_FREE body: [free 1]. Bytes after it are skipped, so
 * the message can grow; a byte above 100 reads as unknown. */
#define BOT_HOST_CPU_FREE_LEN 1

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostCpuFreeBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_CPU_FREE_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostCpuFree.free <= 100
                 ? evt->u.botHostCpuFree.free
                 : (uint8_t)BOT_HOST_CPU_UNKNOWN;
    *outLen = BOT_HOST_CPU_FREE_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostCpuFreeBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_CPU_FREE_LEN) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_CPU_FREE;
    outEvt->u.botHostCpuFree.free =
        buf[0] <= 100 ? buf[0] : (uint8_t)BOT_HOST_CPU_UNKNOWN;
    return true;
}

/* CTRL_BOT_HOST_CPU_BOT body: [idx 1][owner 1][milli 4][source 1]. Bytes
 * after the seven are skipped, so the message can grow; a milli that is 0
 * or above 100% reads as unknown. An older peer sends only the first six,
 * and the value then reads as measured. */
#define BOT_HOST_CPU_BOT_LEN     6
#define BOT_HOST_CPU_BOT_LEN_SRC 7

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostCpuBotBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    uint32_t milli;
    (void)recipient;
    if (bufCap < BOT_HOST_CPU_BOT_LEN_SRC) return ENCODE_OVERFLOW;
    milli = botHostCpuMilliFromWire(evt->u.botHostCpuBot.milli);
    buf[0] = evt->u.botHostCpuBot.idx;
    buf[1] = evt->u.botHostCpuBot.owner;
    packU32(buf + 2, milli);
    buf[6] = evt->u.botHostCpuBot.source;
    *outLen = BOT_HOST_CPU_BOT_LEN_SRC;
    return ENCODE_OK;
}

static bool decodeBotHostCpuBotBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_CPU_BOT_LEN) {
        return false;
    }
    if (buf[0] >= BOT_HOST_STATUS_ROWS && buf[0] != BOT_HOST_CPU_IDX_SELF) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_CPU_BOT;
    outEvt->u.botHostCpuBot.idx = buf[0];
    outEvt->u.botHostCpuBot.owner =
        buf[1] < MAX_TANKS ? buf[1] : (uint8_t)BOT_HOST_CPU_OWNER_NONE;
    outEvt->u.botHostCpuBot.milli = botHostCpuMilliFromWire(unpackU32(buf + 2));
    outEvt->u.botHostCpuBot.source =
        len >= BOT_HOST_CPU_BOT_LEN_SRC && buf[6] <= BOT_HOST_CPU_SRC_BUDGET
            ? buf[6] : (uint8_t)BOT_HOST_CPU_SRC_MEASURED;
    return true;
}

/* CTRL_SERVER_BOT_SLOTS body: [value 1][recommended 1][flags 1], bit 0 of
 * flags = locked, then [floor 1][bots 1] (the slot floor), then [less 1]
 * (the "less capacity" top, 0 none). An older server sends only the first
 * three (no floor) or five (no less band). Later bytes skipped. */
#define SERVER_BOT_SLOTS_LEN 3
#define SERVER_BOT_SLOTS_LEN_FLOOR 5
#define SERVER_BOT_SLOTS_LEN_LESS 6

/* recipient: safe — ignored. */
static EncodeResult encodeServerBotSlotsBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)recipient;
    if (bufCap < SERVER_BOT_SLOTS_LEN_LESS) return ENCODE_OVERFLOW;
    buf[0] = evt->u.serverBotSlots.value;
    buf[1] = evt->u.serverBotSlots.recommended;
    buf[2] = evt->u.serverBotSlots.locked ? 1u : 0u;
    buf[3] = evt->u.serverBotSlots.floor;
    buf[4] = evt->u.serverBotSlots.bots;
    buf[5] = evt->u.serverBotSlots.less;
    *outLen = SERVER_BOT_SLOTS_LEN_LESS;
    return ENCODE_OK;
}

static bool decodeServerBotSlotsBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < SERVER_BOT_SLOTS_LEN) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SERVER_BOT_SLOTS;
    outEvt->u.serverBotSlots.value = buf[0];
    outEvt->u.serverBotSlots.recommended = buf[1];
    outEvt->u.serverBotSlots.locked = (buf[2] & 1u) ? 1u : 0u;
    if (len >= SERVER_BOT_SLOTS_LEN_FLOOR && buf[3] <= MAX_TANKS &&
        buf[4] <= MAX_TANKS) {
        outEvt->u.serverBotSlots.floor = buf[3];
        outEvt->u.serverBotSlots.bots = buf[4];
    }
    if (len >= SERVER_BOT_SLOTS_LEN_LESS && buf[5] <= MAX_TANKS) {
        outEvt->u.serverBotSlots.less = buf[5];
    }
    return true;
}

/* CTRL_BOT_HOST_LAG body: [idx 1][lagMs 2]. Bytes after the three are
 * skipped, so the message can grow; a lag of 0 reads as unknown. */
#define BOT_HOST_LAG_LEN 3

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostLagBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_LAG_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostLag.idx;
    packU16(buf + 1, evt->u.botHostLag.lagMs == 0
                         ? (uint16_t)BOT_HOST_LAG_UNKNOWN
                         : evt->u.botHostLag.lagMs);
    *outLen = BOT_HOST_LAG_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostLagBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    uint16_t lag;
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_LAG_LEN) return false;
    if (buf[0] >= BOT_HOST_STATUS_ROWS) return false;
    lag = unpackU16(buf + 1);
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_LAG;
    outEvt->u.botHostLag.idx = buf[0];
    outEvt->u.botHostLag.lagMs = lag == 0 ? (uint16_t)BOT_HOST_LAG_UNKNOWN : lag;
    return true;
}

/* CTRL_BOT_HOST_MACHINE_SALT body: [salt 16]. Later bytes skipped. */
static EncodeResult encodeBotHostMachineSaltBody(const ControlEvent *evt,
                                                 const struct UdpServerClient *recipient,
                                                 uint8_t *buf, size_t bufCap,
                                                 size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_MACHINE_SALT_LEN) return ENCODE_OVERFLOW;
    memcpy(buf, evt->u.botHostMachineSalt.salt, BOT_HOST_MACHINE_SALT_LEN);
    *outLen = BOT_HOST_MACHINE_SALT_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostMachineSaltBody(const uint8_t *buf, size_t len,
                                         ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_MACHINE_SALT_LEN) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_MACHINE_SALT;
    memcpy(outEvt->u.botHostMachineSalt.salt, buf, BOT_HOST_MACHINE_SALT_LEN);
    return true;
}

/* CTRL_BOT_HOST_MACHINE_ANSWER body: [salt 16][hash 32]. Later bytes
 * skipped. */
#define BOT_HOST_MACHINE_ANSWER_LEN \
    (BOT_HOST_MACHINE_SALT_LEN + BOT_HOST_MACHINE_HASH_LEN)

static EncodeResult encodeBotHostMachineAnswerBody(const ControlEvent *evt,
                                                   const struct UdpServerClient *recipient,
                                                   uint8_t *buf, size_t bufCap,
                                                   size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_MACHINE_ANSWER_LEN) return ENCODE_OVERFLOW;
    memcpy(buf, evt->u.botHostMachineAnswer.salt, BOT_HOST_MACHINE_SALT_LEN);
    memcpy(buf + BOT_HOST_MACHINE_SALT_LEN, evt->u.botHostMachineAnswer.hash,
           BOT_HOST_MACHINE_HASH_LEN);
    *outLen = BOT_HOST_MACHINE_ANSWER_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostMachineAnswerBody(const uint8_t *buf, size_t len,
                                           ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_MACHINE_ANSWER_LEN) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_MACHINE_ANSWER;
    memcpy(outEvt->u.botHostMachineAnswer.salt, buf, BOT_HOST_MACHINE_SALT_LEN);
    memcpy(outEvt->u.botHostMachineAnswer.hash, buf + BOT_HOST_MACHINE_SALT_LEN,
           BOT_HOST_MACHINE_HASH_LEN);
    return true;
}

/* CTRL_BOT_HOST_ROW_SLOTS body: [idx][machineKind][machineOther]
 * [slotOverride][flags], flags bit 0 = locked, bit 1 = zero, then
 * [floor][bots] (the slot floor). An older server sends only the first
 * five: no floor. Later bytes skipped. A row that is not a Bot Host row,
 * or an override above 16 that is not "none", is refused. */
#define BOT_HOST_ROW_SLOTS_LEN 5
#define BOT_HOST_ROW_SLOTS_LEN_FLOOR 7

static EncodeResult encodeBotHostRowSlotsBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_ROW_SLOTS_LEN_FLOOR) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostRowSlots.idx;
    buf[1] = evt->u.botHostRowSlots.machineKind;
    buf[2] = evt->u.botHostRowSlots.machineOther;
    buf[3] = evt->u.botHostRowSlots.slotOverride;
    buf[4] = (uint8_t)((evt->u.botHostRowSlots.slotLocked ? 1u : 0u) |
                       (evt->u.botHostRowSlots.zero ? 2u : 0u));
    buf[5] = evt->u.botHostRowSlots.floor;
    buf[6] = evt->u.botHostRowSlots.bots;
    *outLen = BOT_HOST_ROW_SLOTS_LEN_FLOOR;
    return ENCODE_OK;
}

static bool decodeBotHostRowSlotsBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_ROW_SLOTS_LEN) {
        return false;
    }
    if (buf[0] >= BOT_HOST_STATUS_ROWS - 1) return false;   /* not the server row */
    if (buf[3] != BOT_HOST_SLOT_OVERRIDE_NONE && buf[3] > MAX_TANKS) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_ROW_SLOTS;
    outEvt->u.botHostRowSlots.idx = buf[0];
    outEvt->u.botHostRowSlots.machineKind = buf[1];
    outEvt->u.botHostRowSlots.machineOther =
        buf[2] < BOT_HOST_STATUS_ROWS - 1 ? buf[2]
                                          : (uint8_t)BOT_HOST_MACHINE_OTHER_NONE;
    outEvt->u.botHostRowSlots.slotOverride = buf[3];
    outEvt->u.botHostRowSlots.slotLocked = (buf[4] & 1u) ? 1u : 0u;
    outEvt->u.botHostRowSlots.zero = (buf[4] & 2u) ? 1u : 0u;
    if (len >= BOT_HOST_ROW_SLOTS_LEN_FLOOR && buf[5] <= MAX_TANKS &&
        buf[6] <= MAX_TANKS) {
        outEvt->u.botHostRowSlots.floor = buf[5];
        outEvt->u.botHostRowSlots.bots = buf[6];
    }
    return true;
}

/* CTRL_BOT_HOST_SYNC_CAPS body: [caps 1]. Later bytes skipped. */
static EncodeResult encodeBotHostSyncCapsBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < 1) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostSyncCaps.caps;
    *outLen = 1;
    return ENCODE_OK;
}

static bool decodeBotHostSyncCapsBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_SYNC_CAPS;
    outEvt->u.botHostSyncCaps.caps = buf[0];
    return true;
}

/* CTRL_BOT_HOST_CPU_BUDGET body: [milli 4]. Later bytes skipped. */
static EncodeResult encodeBotHostCpuBudgetBody(const ControlEvent *evt,
                                               const struct UdpServerClient *recipient,
                                               uint8_t *buf, size_t bufCap,
                                               size_t *outLen) {
    (void)recipient;
    if (bufCap < 4) return ENCODE_OVERFLOW;
    packU32(buf, botHostCpuMilliFromWire(evt->u.botHostCpuBudget.milli));
    *outLen = 4;
    return ENCODE_OK;
}

static bool decodeBotHostCpuBudgetBody(const uint8_t *buf, size_t len,
                                       ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < 4) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_CPU_BUDGET;
    outEvt->u.botHostCpuBudget.milli = botHostCpuMilliFromWire(unpackU32(buf));
    return true;
}

/* CTRL_BOT_HOST_SAME_SERVER body: [kind 1]. Later bytes skipped. */
static EncodeResult encodeBotHostSameServerBody(const ControlEvent *evt,
                                                const struct UdpServerClient *recipient,
                                                uint8_t *buf, size_t bufCap,
                                                size_t *outLen) {
    (void)recipient;
    if (bufCap < 1) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostSameServer.kind;
    *outLen = 1;
    return ENCODE_OK;
}

static bool decodeBotHostSameServerBody(const uint8_t *buf, size_t len,
                                        ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < 1) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_SAME_SERVER;
    outEvt->u.botHostSameServer.kind = buf[0];
    return true;
}

/* CTRL_BOT_TIMING body: a log_OverrunStats record (overrun_record.h), as
 * overrunRecordEncode wrote it. The decoder takes a body that
 * overrunRecordDecode reads, so a later record version, with more bytes
 * after the ones this build knows, passes through whole. */
BOLO_STATIC_ASSERT(OVERRUN_RECORD_MAX_BYTES <= CONTROL_BODY_MAX,
                   bot_timing_worst_case_fits_control_segment);

/* recipient: safe — ignored. */
static EncodeResult encodeBotTimingBody(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    size_t n = evt->u.botTiming.len;
    (void)recipient;
    if (n < OVERRUN_RECORD_HEAD_BYTES || n > sizeof(evt->u.botTiming.bytes)) {
        return ENCODE_OVERFLOW;
    }
    if (bufCap < n) return ENCODE_OVERFLOW;
    memcpy(buf, evt->u.botTiming.bytes, n);
    *outLen = n;
    return ENCODE_OK;
}

static bool decodeBotTimingBody(const uint8_t *buf, size_t len,
                                ControlEvent *outEvt) {
    OverrunRecord rec;
    if (buf == NULL || outEvt == NULL) return false;
    if (len > sizeof(outEvt->u.botTiming.bytes)) {
        len = sizeof(outEvt->u.botTiming.bytes);
    }
    if (!overrunRecordDecode(buf, (int)len, &rec)) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_TIMING;
    outEvt->u.botTiming.len = (uint16_t)len;
    memcpy(outEvt->u.botTiming.bytes, buf, len);
    return true;
}

/* CTRL_BOT_HOST_HELD body: [idx 1][held 2]. Bytes after the three are
 * skipped, so the message can grow. */
#define BOT_HOST_HELD_LEN 3

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostHeldBody(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_HELD_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostHeld.idx;
    packU16(buf + 1, evt->u.botHostHeld.held);
    *outLen = BOT_HOST_HELD_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostHeldBody(const uint8_t *buf, size_t len,
                                  ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_HELD_LEN) return false;
    if (buf[0] >= BOT_HOST_STATUS_ROWS) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_HELD;
    outEvt->u.botHostHeld.idx = buf[0];
    outEvt->u.botHostHeld.held = unpackU16(buf + 1);
    return true;
}

/* CTRL_BOT_HOST_LIMITS body: [start 1][ceiling 1][reserve 1], then
 * [less 1] (the host's "less capacity" top, 0 none; an older peer sends
 * three bytes: none). Later bytes skipped. A ceiling above 16 that is not
 * "none", or a reserve above 100 that is not "none", is refused. A less
 * above 16 reads as none. */
#define BOT_HOST_LIMITS_LEN 3
#define BOT_HOST_LIMITS_LEN_LESS 4

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostLimitsBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_LIMITS_LEN_LESS) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostLimits.start;
    buf[1] = evt->u.botHostLimits.ceiling;
    buf[2] = evt->u.botHostLimits.reserve;
    buf[3] = evt->u.botHostLimits.less;
    *outLen = BOT_HOST_LIMITS_LEN_LESS;
    return ENCODE_OK;
}

static bool decodeBotHostLimitsBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_LIMITS_LEN) {
        return false;
    }
    if (buf[1] != BOT_HOST_LIMIT_NONE && buf[1] > MAX_TANKS) {
        return false;
    }
    if (buf[2] != BOT_HOST_LIMIT_NONE && buf[2] > 100) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_LIMITS;
    outEvt->u.botHostLimits.start =
        buf[0] != BOT_HOST_LIMIT_NONE && buf[0] > MAX_TANKS
            ? (uint8_t)MAX_TANKS : buf[0];
    outEvt->u.botHostLimits.ceiling = buf[1];
    outEvt->u.botHostLimits.reserve = buf[2];
    if (len >= BOT_HOST_LIMITS_LEN_LESS && buf[3] <= MAX_TANKS) {
        outEvt->u.botHostLimits.less = buf[3];
    }
    return true;
}

/* CTRL_BOT_HOST_ROW_LIMITS body: [idx 1][ceiling 1][reserve 1][fits 1],
 * then [less 1] (the host's "less capacity" top, 0 none; an older server
 * sends four bytes: none). Later bytes skipped. A row that is not a Bot
 * Host row, a ceiling above 16 or a reserve above 100 is refused. A less
 * above 16 reads as none. */
#define BOT_HOST_ROW_LIMITS_LEN 4
#define BOT_HOST_ROW_LIMITS_LEN_LESS 5

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostRowLimitsBody(const ControlEvent *evt,
                                               const struct UdpServerClient *recipient,
                                               uint8_t *buf, size_t bufCap,
                                               size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_ROW_LIMITS_LEN_LESS) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostRowLimits.idx;
    buf[1] = evt->u.botHostRowLimits.ceiling;
    buf[2] = evt->u.botHostRowLimits.reserve;
    buf[3] = evt->u.botHostRowLimits.fits;
    buf[4] = evt->u.botHostRowLimits.less;
    *outLen = BOT_HOST_ROW_LIMITS_LEN_LESS;
    return ENCODE_OK;
}

static bool decodeBotHostRowLimitsBody(const uint8_t *buf, size_t len,
                                       ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_ROW_LIMITS_LEN) {
        return false;
    }
    if (buf[0] >= BOT_HOST_STATUS_ROWS - 1) return false;   /* not the server row */
    if (buf[1] > MAX_TANKS || buf[2] > 100) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_ROW_LIMITS;
    outEvt->u.botHostRowLimits.idx = buf[0];
    outEvt->u.botHostRowLimits.ceiling = buf[1];
    outEvt->u.botHostRowLimits.reserve = buf[2];
    outEvt->u.botHostRowLimits.fits = buf[3];
    if (len >= BOT_HOST_ROW_LIMITS_LEN_LESS && buf[4] <= MAX_TANKS) {
        outEvt->u.botHostRowLimits.less = buf[4];
    }
    return true;
}

/* CTRL_BOT_HOST_REC_BYTES body: [idx 1][sentKiB 4][totalKiB 4]. Later
 * bytes skipped. A row that is not a Bot Host row, or more sent than there
 * is to send, is refused. */
#define BOT_HOST_REC_BYTES_LEN 9

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostRecBytesBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_REC_BYTES_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostRecBytes.idx;
    packU32(buf + 1, evt->u.botHostRecBytes.sentKiB);
    packU32(buf + 5, evt->u.botHostRecBytes.totalKiB);
    *outLen = BOT_HOST_REC_BYTES_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostRecBytesBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    uint32_t sent, total;
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_REC_BYTES_LEN) {
        return false;
    }
    if (buf[0] >= BOT_HOST_STATUS_ROWS - 1) return false;   /* not the server row */
    sent = unpackU32(buf + 1);
    total = unpackU32(buf + 5);
    if (sent > total) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_REC_BYTES;
    outEvt->u.botHostRecBytes.idx = buf[0];
    outEvt->u.botHostRecBytes.sentKiB = sent;
    outEvt->u.botHostRecBytes.totalKiB = total;
    return true;
}

/* CTRL_BOT_HOST_BRAIN_NOTE body: [idx 1][status 1][serverBrain 1][gen 4]
 * [brain str]. Later bytes skipped. A row that is not a Bot Host row (and
 * not the host's own BOT_HOST_BRAIN_NOTE_IDX_SELF), or a status past
 * BOT_HOST_BRAIN_NOTE_NONE, is refused. */
#define BOT_HOST_BRAIN_NOTE_FIXED_LEN 7

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostBrainNoteBody(const ControlEvent *evt,
                                               const struct UdpServerClient *recipient,
                                               uint8_t *buf, size_t bufCap,
                                               size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    if (bufCap < BOT_HOST_BRAIN_NOTE_FIXED_LEN) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botHostBrainNote.idx;
    buf[pos++] = evt->u.botHostBrainNote.status;
    buf[pos++] = evt->u.botHostBrainNote.serverBrain;
    packU32(buf + pos, evt->u.botHostBrainNote.gen);
    pos += 4;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botHostBrainNote.brain,
                       sizeof(evt->u.botHostBrainNote.brain))) {
        return ENCODE_OVERFLOW;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotHostBrainNoteBody(const uint8_t *buf, size_t len,
                                       ControlEvent *outEvt) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL ||
        len < BOT_HOST_BRAIN_NOTE_FIXED_LEN) {
        return false;
    }
    if (buf[0] != BOT_HOST_BRAIN_NOTE_IDX_SELF &&
        buf[0] >= BOT_HOST_STATUS_ROWS - 1) {
        return false;   /* not a Bot Host row */
    }
    if (buf[1] > BOT_HOST_BRAIN_NOTE_NONE) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_BRAIN_NOTE;
    outEvt->u.botHostBrainNote.idx = buf[pos++];
    outEvt->u.botHostBrainNote.status = buf[pos++];
    outEvt->u.botHostBrainNote.serverBrain = buf[pos++];
    outEvt->u.botHostBrainNote.gen = unpackU32(buf + pos);
    pos += 4;
    return botHostGetStr(buf, len, &pos, outEvt->u.botHostBrainNote.brain,
                         sizeof(outEvt->u.botHostBrainNote.brain));
}

/* CTRL_BOT_HOST_PACK_REQ body: [gen 4][brain 1][fileCount 2]
 * [fromInstall 2][fromCache 2][bits (fileCount + 7) / 8]. A fileCount of 0
 * or above 8 * BOT_HOST_PACK_BITMAP_BYTES, or a body too short for its
 * bits, is refused; later bytes are skipped. */
#define BOT_HOST_PACK_REQ_HEAD 11

static EncodeResult encodeBotHostPackReqBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    size_t nb;
    uint16_t fc = evt->u.botHostPackReq.fileCount;
    (void)recipient;
    if (fc == 0 || fc > 8u * BOT_HOST_PACK_BITMAP_BYTES) return ENCODE_OVERFLOW;
    nb = ((size_t)fc + 7u) / 8u;
    if (bufCap < BOT_HOST_PACK_REQ_HEAD + nb) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.botHostPackReq.gen);
    buf[4] = evt->u.botHostPackReq.brain;
    packU16(buf + 5, fc);
    packU16(buf + 7, evt->u.botHostPackReq.fromInstall);
    packU16(buf + 9, evt->u.botHostPackReq.fromCache);
    memcpy(buf + BOT_HOST_PACK_REQ_HEAD, evt->u.botHostPackReq.bits, nb);
    *outLen = BOT_HOST_PACK_REQ_HEAD + nb;
    return ENCODE_OK;
}

static bool decodeBotHostPackReqBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    uint16_t fc;
    size_t nb;
    if (buf == NULL || outEvt == NULL || len < BOT_HOST_PACK_REQ_HEAD) {
        return false;
    }
    fc = unpackU16(buf + 5);
    if (fc == 0 || fc > 8u * BOT_HOST_PACK_BITMAP_BYTES) return false;
    nb = ((size_t)fc + 7u) / 8u;
    if (len < BOT_HOST_PACK_REQ_HEAD + nb) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_PACK_REQ;
    outEvt->u.botHostPackReq.gen = unpackU32(buf);
    outEvt->u.botHostPackReq.brain = buf[4];
    outEvt->u.botHostPackReq.fileCount = fc;
    outEvt->u.botHostPackReq.fromInstall = unpackU16(buf + 7);
    outEvt->u.botHostPackReq.fromCache = unpackU16(buf + 9);
    memcpy(outEvt->u.botHostPackReq.bits, buf + BOT_HOST_PACK_REQ_HEAD, nb);
    /* Bits past fileCount in the last byte are not files. */
    if (fc % 8u != 0) {
        outEvt->u.botHostPackReq.bits[nb - 1] &= (uint8_t)((1u << (fc % 8u)) - 1u);
    }
    return true;
}

/* CTRL_BOT_HOST_FILE_REQ body: [gen 4][brain 1][file 2]. */
#define BOT_HOST_FILE_REQ_LEN 7

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostFileReqBody(const ControlEvent *evt,
                                             const struct UdpServerClient *recipient,
                                             uint8_t *buf, size_t bufCap,
                                             size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_FILE_REQ_LEN) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.botHostFileReq.gen);
    buf[4] = evt->u.botHostFileReq.brain;
    packU16(buf + 5, evt->u.botHostFileReq.file);
    *outLen = BOT_HOST_FILE_REQ_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostFileReqBody(const uint8_t *buf, size_t len,
                                     ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len != BOT_HOST_FILE_REQ_LEN) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_FILE_REQ;
    outEvt->u.botHostFileReq.gen   = unpackU32(buf);
    outEvt->u.botHostFileReq.brain = buf[4];
    outEvt->u.botHostFileReq.file  = unpackU16(buf + 5);
    return true;
}

/* CTRL_BOT_HOST_SYNC body: [gen 4][done 4][total 4][ready 1]. done is at
 * most total. */
#define BOT_HOST_SYNC_LEN 13

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostSyncBody(const ControlEvent *evt,
                                          const struct UdpServerClient *recipient,
                                          uint8_t *buf, size_t bufCap,
                                          size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_SYNC_LEN) return ENCODE_OVERFLOW;
    packU32(buf, evt->u.botHostSync.gen);
    packU32(buf + 4, evt->u.botHostSync.done);
    packU32(buf + 8, evt->u.botHostSync.total);
    buf[12] = evt->u.botHostSync.ready ? 1 : 0;
    *outLen = BOT_HOST_SYNC_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostSyncBody(const uint8_t *buf, size_t len,
                                  ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len != BOT_HOST_SYNC_LEN) {
        return false;
    }
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_SYNC;
    outEvt->u.botHostSync.gen   = unpackU32(buf);
    outEvt->u.botHostSync.done  = unpackU32(buf + 4);
    outEvt->u.botHostSync.total = unpackU32(buf + 8);
    outEvt->u.botHostSync.ready = buf[12] ? 1 : 0;
    if (outEvt->u.botHostSync.done > outEvt->u.botHostSync.total) return false;
    return true;
}

/* CTRL_BOT_HOST_SLOTS body: [slots 1][refuseSeat 1][refuseGen 2]. slots is
 * at most BOT_HOST_MAX_SLOTS (MAX_TANKS); refuseSeat is a seat below
 * MAX_TANKS or BOT_HOST_SLOTS_NO_REFUSE. */
#define BOT_HOST_SLOTS_LEN 4

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostSlotsBody(const ControlEvent *evt,
                                           const struct UdpServerClient *recipient,
                                           uint8_t *buf, size_t bufCap,
                                           size_t *outLen) {
    (void)recipient;
    if (bufCap < BOT_HOST_SLOTS_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.botHostSlots.slots;
    buf[1] = evt->u.botHostSlots.refuseSeat;
    packU16(buf + 2, evt->u.botHostSlots.refuseGen);
    *outLen = BOT_HOST_SLOTS_LEN;
    return ENCODE_OK;
}

static bool decodeBotHostSlotsBody(const uint8_t *buf, size_t len,
                                   ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL || len != BOT_HOST_SLOTS_LEN) {
        return false;
    }
    if (buf[0] > MAX_TANKS) return false;
    if (buf[1] >= MAX_TANKS && buf[1] != BOT_HOST_SLOTS_NO_REFUSE) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_SLOTS;
    outEvt->u.botHostSlots.slots      = buf[0];
    outEvt->u.botHostSlots.refuseSeat = buf[1];
    outEvt->u.botHostSlots.refuseGen  = unpackU16(buf + 2);
    return true;
}

/* CTRL_BOT_HOST_TICKET body: [player 1][ticket BOT_HOST_TICKET_LEN]
 * [brain str]. */
#define BOT_HOST_TICKET_FIXED_LEN (1 + BOT_HOST_TICKET_LEN)

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostTicketBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    if (bufCap < BOT_HOST_TICKET_FIXED_LEN) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botHostTicket.player;
    memcpy(buf + pos, evt->u.botHostTicket.ticket, BOT_HOST_TICKET_LEN);
    pos += BOT_HOST_TICKET_LEN;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botHostTicket.brain,
                       sizeof(evt->u.botHostTicket.brain))) {
        return ENCODE_OVERFLOW;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotHostTicketBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < BOT_HOST_TICKET_FIXED_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_TICKET;
    outEvt->u.botHostTicket.player = buf[pos++];
    if (outEvt->u.botHostTicket.player >= MAX_TANKS) return false;
    memcpy(outEvt->u.botHostTicket.ticket, buf + pos, BOT_HOST_TICKET_LEN);
    pos += BOT_HOST_TICKET_LEN;
    if (!botHostGetStr(buf, len, &pos, outEvt->u.botHostTicket.brain,
                       sizeof(outEvt->u.botHostTicket.brain))) {
        return false;
    }
    return pos == len;
}

/* CTRL_BOT_HOST_REC body:
 *   [op 1][flags 1][state 1][percent 1][botsDone 1][botsTotal 1][a 4][b 4]
 *   [block str]. block holds only [A-Za-z0-9_-]; it is empty for HOLD,
 * UPLOAD, CLEAR, CLEARED and STATE. */
#define BOT_HOST_REC_FIXED_LEN 14

/* True when s is a session folder name a peer may use as one path part. */
static bool botHostRecBlockOk(const char *s) {
    size_t i;
    for (i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

/* recipient: safe — ignored. */
static EncodeResult encodeBotHostRecBody(const ControlEvent *evt,
                                         const struct UdpServerClient *recipient,
                                         uint8_t *buf, size_t bufCap,
                                         size_t *outLen) {
    size_t pos = 0;
    (void)recipient;
    if (bufCap < BOT_HOST_REC_FIXED_LEN) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.botHostRec.op;
    buf[pos++] = evt->u.botHostRec.flags;
    buf[pos++] = evt->u.botHostRec.state;
    buf[pos++] = evt->u.botHostRec.percent;
    buf[pos++] = evt->u.botHostRec.botsDone;
    buf[pos++] = evt->u.botHostRec.botsTotal;
    packU32(buf + pos, evt->u.botHostRec.a);
    pos += 4;
    packU32(buf + pos, evt->u.botHostRec.b);
    pos += 4;
    if (!botHostPutStr(buf, bufCap, &pos, evt->u.botHostRec.block,
                       sizeof(evt->u.botHostRec.block))) {
        return ENCODE_OVERFLOW;
    }
    /* A DONE of 4 GiB or more: the high half of the byte count. Only then,
     * so every other message stays as it was. */
    if (evt->u.botHostRec.bHi != 0) {
        if (bufCap - pos < 4) return ENCODE_OVERFLOW;
        packU32(buf + pos, evt->u.botHostRec.bHi);
        pos += 4;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeBotHostRecBody(const uint8_t *buf, size_t len,
                                 ControlEvent *outEvt) {
    size_t pos = 0;
    if (buf == NULL || outEvt == NULL) return false;
    if (len < BOT_HOST_REC_FIXED_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_BOT_HOST_REC;
    outEvt->u.botHostRec.op        = buf[pos++];
    outEvt->u.botHostRec.flags     = buf[pos++];
    outEvt->u.botHostRec.state     = buf[pos++];
    outEvt->u.botHostRec.percent   = buf[pos++];
    outEvt->u.botHostRec.botsDone  = buf[pos++];
    outEvt->u.botHostRec.botsTotal = buf[pos++];
    outEvt->u.botHostRec.a = unpackU32(buf + pos);
    pos += 4;
    outEvt->u.botHostRec.b = unpackU32(buf + pos);
    pos += 4;
    if (outEvt->u.botHostRec.op == 0 ||
        outEvt->u.botHostRec.op > BOT_HOST_REC_OP_MAX) {
        return false;
    }
    if (outEvt->u.botHostRec.percent > 100) return false;
    if (outEvt->u.botHostRec.botsDone > MAX_TANKS ||
        outEvt->u.botHostRec.botsTotal > MAX_TANKS) {
        return false;
    }
    if (!botHostGetStr(buf, len, &pos, outEvt->u.botHostRec.block,
                       sizeof(outEvt->u.botHostRec.block))) {
        return false;
    }
    if (!botHostRecBlockOk(outEvt->u.botHostRec.block)) return false;
    if (len - pos == 4) {
        outEvt->u.botHostRec.bHi = unpackU32(buf + pos);
        pos += 4;
    }
    return pos == len;
}

/* CTRL_SCN_MARKER body: [id 1][kind 1][x 1][y 1][slot 1][colour 1]. */
#define SCN_MARKER_BODY_LEN 6

/* recipient: safe — ignored. */
static EncodeResult encodeScnMarkerBody(const ControlEvent *evt,
                                        const struct UdpServerClient *recipient,
                                        uint8_t *buf, size_t bufCap,
                                        size_t *outLen) {
    (void)recipient;
    if (bufCap < SCN_MARKER_BODY_LEN) return ENCODE_OVERFLOW;
    buf[0] = evt->u.scnMarker.id;
    buf[1] = evt->u.scnMarker.kind;
    buf[2] = evt->u.scnMarker.x;
    buf[3] = evt->u.scnMarker.y;
    buf[4] = evt->u.scnMarker.slot;
    buf[5] = evt->u.scnMarker.colour;
    *outLen = SCN_MARKER_BODY_LEN;
    return ENCODE_OK;
}

static bool decodeScnMarkerBody(const uint8_t *buf, size_t len,
                                ControlEvent *outEvt) {
    if (buf == NULL || outEvt == NULL) return false;
    if (len != SCN_MARKER_BODY_LEN) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCN_MARKER;
    outEvt->u.scnMarker.destPlayer = 0xFF;
    outEvt->u.scnMarker.id = buf[0];
    outEvt->u.scnMarker.kind = buf[1];
    outEvt->u.scnMarker.x = buf[2];
    outEvt->u.scnMarker.y = buf[3];
    outEvt->u.scnMarker.slot = buf[4];
    outEvt->u.scnMarker.colour = buf[5];
    return true;
}

/* CTRL_SCENARIO_RULES body: [seq 1][fragCount 1][count 1] then count rows of
 * [rule 1][value 8, the double's bit pattern, most significant byte first].
 *
 * One fragment of a set, not the set: count is this fragment's rows and the
 * reader appends them until it has taken seq == fragCount - 1. An empty set
 * is one fragment carrying no rows.
 *
 * Variable length, and the length has to agree with the count: a body that
 * says more rows than it carries would read past the buffer and one that
 * says fewer is not the fragment that was sent. A count past the row cap, a
 * seq outside its own fragCount, a fragCount of zero and a rule index that
 * names no rule are all refused outright rather than clamped — a set a
 * client cannot read whole is one it must not half-show.
 *
 * The value rides as its bit pattern for the reason the float rules of
 * CTRL_SIM_RULES do: a fixed-point scale would round a rate, and this set is
 * what a lobby reads a rule's new value off. Serialised through two uint32_t
 * halves and packU32, so the host's own byte order never reaches the wire. */
BOLO_STATIC_ASSERT(sizeof(double) == 8, ctrl_scenario_rules_double_is_eight_bytes);

#define SCN_RULES_ROW_LEN 9
#define SCN_RULES_HDR_LEN 3

/* What the row cap is really held against: one control event is one channel
 * segment, and a segment carries CHANNEL_CONTROL_SEG bytes less the channel
 * frame's type(1) and bodyLen(2). control_event.h picks SCN_RULES_FRAG_ROWS
 * and cannot see channel_mux.h to check it; this is the file that can. The
 * whole-set ceiling that used to stand here is gone — a set of any size now
 * rides as many fragments as it needs. */
BOLO_STATIC_ASSERT(
    SCN_RULES_HDR_LEN + SCN_RULES_FRAG_ROWS * SCN_RULES_ROW_LEN <=
        CONTROL_BODY_MAX,
    scenario_rules_fragment_fits_one_control_segment);

static void packF64(uint8_t *buf, double value) {
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    packU32(buf, (uint32_t)(bits >> 32));
    packU32(buf + 4, (uint32_t)(bits & 0xFFFFFFFFu));
}

static double unpackF64(const uint8_t *buf) {
    uint64_t bits = ((uint64_t)unpackU32(buf) << 32) | (uint64_t)unpackU32(buf + 4);
    double   value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

/* recipient: safe — ignored. A scenario's own rules table is public. */
static EncodeResult encodeScenarioRulesBody(const ControlEvent *evt,
                                            const struct UdpServerClient *recipient,
                                            uint8_t *buf, size_t bufCap,
                                            size_t *outLen) {
    size_t count;
    size_t needed;
    size_t i;
    (void)recipient;

    /* Refused rather than clamped: a fragment the encoder quietly trimmed
       would arrive as a different set than the one the sim published, and
       the reader has no way to tell. */
    if (evt->u.scenarioRules.fragCount == 0) return ENCODE_OVERFLOW;
    if (evt->u.scenarioRules.seq >= evt->u.scenarioRules.fragCount) {
        return ENCODE_OVERFLOW;
    }
    count = evt->u.scenarioRules.count;
    if (count > (size_t)SCN_RULES_FRAG_ROWS) return ENCODE_OVERFLOW;

    needed = SCN_RULES_HDR_LEN + count * SCN_RULES_ROW_LEN;
    if (bufCap < needed) return ENCODE_OVERFLOW;

    buf[0] = evt->u.scenarioRules.seq;
    buf[1] = evt->u.scenarioRules.fragCount;
    buf[2] = (uint8_t)count;
    for (i = 0; i < count; i++) {
        uint8_t *row = buf + SCN_RULES_HDR_LEN + i * SCN_RULES_ROW_LEN;
        row[0] = evt->u.scenarioRules.rule[i];
        packF64(row + 1, evt->u.scenarioRules.value[i]);
    }
    *outLen = needed;
    return ENCODE_OK;
}

static bool decodeScenarioRulesBody(const uint8_t *buf, size_t len,
                                    ControlEvent *outEvt) {
    size_t  count;
    size_t  i;
    uint8_t seq;
    uint8_t fragCount;

    if (buf == NULL || outEvt == NULL) return false;
    if (len < SCN_RULES_HDR_LEN) return false;
    seq       = buf[0];
    fragCount = buf[1];
    count     = buf[2];
    if (fragCount == 0) return false;            /* no set has no fragments */
    if (seq >= fragCount) return false;          /* names no fragment of it */
    if (count > (size_t)SCN_RULES_FRAG_ROWS) return false;
    if (len != SCN_RULES_HDR_LEN + count * SCN_RULES_ROW_LEN) return false;
    for (i = 0; i < count; i++) {
        if (buf[SCN_RULES_HDR_LEN + i * SCN_RULES_ROW_LEN] >=
            CTRL_SCENARIO_RULES_MAX) {
            return false;   /* an index that names no rule */
        }
    }

    /* The memset is what zeroes the entries above count, so a fragment that
       shrinks cannot leave a stale row behind the new one. */
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_SCENARIO_RULES;
    outEvt->u.scenarioRules.seq       = seq;
    outEvt->u.scenarioRules.fragCount = fragCount;
    outEvt->u.scenarioRules.count     = (uint8_t)count;
    for (i = 0; i < count; i++) {
        const uint8_t *row = buf + SCN_RULES_HDR_LEN + i * SCN_RULES_ROW_LEN;
        outEvt->u.scenarioRules.rule[i]  = row[0];
        outEvt->u.scenarioRules.value[i] = unpackF64(row + 1);
    }
    return true;
}

/* CTRL_LOBBY_SCRIPT_LIST body:
 *   [final 1] [count 1] then count entries, each
 *   [flags 1] [fileLen 1] [file N] [nameLen 1] [name M]
 *   [source 1] [workshopId 8 BE]
 *
 * count is the entries in this chunk, never the whole list; final is 1 on
 * the last chunk of a list and 0 on every other. An empty list is one chunk
 * with count 0 and final 1, which is a body of two bytes and not no body at
 * all, because a host clearing its list has something to say.
 *
 * The two flags ride as bits of one byte rather than a byte each. There is
 * room for a second byte today, but a flag that costs nothing is a flag the
 * next one can be added beside without re-measuring the chunk size, and the
 * chunk size is the number this whole event is built around.
 *
 * Each string is a one-byte length and that many bytes with no terminator,
 * the shape the team name, the bot name and the scenario tail all use in
 * this file. A length past the field is refused rather than truncated: a
 * name the decoder cut short would name a different file to the one the
 * host picked, and the client would then ask the directory for it. */
#define LOBBY_SCRIPT_LIST_HDR_LEN 2
/* One entry at its widest: the flags byte, the two length bytes, both
 * strings at one short of their buffers, the source byte and the Workshop
 * id. 1 + 1 + 127 + 1 + 63 + 1 + 8 = 202. */
#define LOBBY_SCRIPT_ENTRY_MAX                                             \
    (1 + 1 + (LOBBY_SCENARIO_FILE_LEN - 1) + 1 +                           \
     (LOBBY_SCENARIO_NAME_LEN - 1) + 1 + 8)

/* Where LOBBY_SCRIPT_LIST_CHUNK is really held. control_event.h picks 5 by
 * this arithmetic and cannot see channel_mux.h to check it; this file can.
 * The segment is the ceiling delivery applies: a body past CONTROL_BODY_MAX
 * is logged and dropped in udp_server_control.c with nothing at all visible
 * to the client, so it is asserted first. 2 + 5 * 202 = 1012 against 1021. */
BOLO_STATIC_ASSERT(
    LOBBY_SCRIPT_LIST_HDR_LEN +
        LOBBY_SCRIPT_LIST_CHUNK * LOBBY_SCRIPT_ENTRY_MAX <= CONTROL_BODY_MAX,
    lobby_script_list_chunk_fits_one_control_segment);

BOLO_STATIC_ASSERT(
    PACKET_HEADER_SIZE + LOBBY_SCRIPT_LIST_HDR_LEN +
        LOBBY_SCRIPT_LIST_CHUNK * LOBBY_SCRIPT_ENTRY_MAX <= MAX_CONTROL_PACKET,
    lobby_script_list_chunk_fits_MAX_CONTROL_PACKET);

/* And what the chunk size costs in memory, which is the other ceiling it was
 * chosen against. Every byte the union grows is paid LOBBY_CHAT_BUFFER_MAX
 * times per ServerSim, so a variant wider than the widest one already there
 * is a cost that shows up in no profile. CTRL_ROUND_STATS is the widest;
 * five entries is 1048 bytes against its 1108, so this variant is free. Six
 * would be 1256 and would start charging for it: the segment refuses six
 * first, and this records what the second reason was. */
BOLO_STATIC_ASSERT(
    sizeof(((ControlEvent *)0)->u.lobbyScriptList) <=
        sizeof(((ControlEvent *)0)->u.roundStats),
    lobby_script_list_does_not_widen_the_control_event_union);

/* Bit 0 keeps the win condition, bit 1 is bound to a map, bit 2 is fixed
   on the list by the operator (LobbyScriptEntry.required). A decoder built
   before bit 2 masks the bits it knows and never sees it; the rest stay
   free on the same terms. */
#define LOBBY_SCRIPT_FLAG_KEEPS_WIN 0x01u
#define LOBBY_SCRIPT_FLAG_BOUND     0x02u
#define LOBBY_SCRIPT_FLAG_REQUIRED  0x04u

/* A Workshop id, most significant byte first, as two of the 32-bit halves
   every other field in this file is written with. */
static void packU64(uint8_t *buf, uint64_t value) {
    packU32(buf, (uint32_t)(value >> 32));
    packU32(buf + 4, (uint32_t)(value & 0xFFFFFFFFu));
}

static uint64_t unpackU64(const uint8_t *buf) {
    return ((uint64_t)unpackU32(buf) << 32) | (uint64_t)unpackU32(buf + 4);
}

/* recipient: safe, ignored. The list a lobby is running is public. */
static EncodeResult encodeLobbyScriptListBody(const ControlEvent *evt,
                                              const struct UdpServerClient *recipient,
                                              uint8_t *buf, size_t bufCap,
                                              size_t *outLen) {
    size_t count;
    size_t pos;
    size_t i;
    (void)recipient;

    count = evt->u.lobbyScriptList.count;
    /* Refused rather than clamped, as the rules fragment beside it is: a
       chunk the encoder quietly trimmed would install a list the host never
       set, and the reader has no way to tell that happened. */
    if (count > (size_t)LOBBY_SCRIPT_LIST_CHUNK) return ENCODE_OVERFLOW;

    pos = 0;
    if (bufCap < LOBBY_SCRIPT_LIST_HDR_LEN) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.lobbyScriptList.final ? 1 : 0;
    buf[pos++] = (uint8_t)count;
    for (i = 0; i < count; i++) {
        const LobbyScriptEntry *e = &evt->u.lobbyScriptList.entries[i];
        size_t  fileLen = strnlen(e->file, LOBBY_SCENARIO_FILE_LEN - 1);
        size_t  nameLen = strnlen(e->name, LOBBY_SCENARIO_NAME_LEN - 1);
        uint8_t flags   = 0;

        if (bufCap < pos + 1 + 1 + fileLen + 1 + nameLen + 1 + 8) {
            return ENCODE_OVERFLOW;
        }
        if (e->keepsWinCondition) flags |= LOBBY_SCRIPT_FLAG_KEEPS_WIN;
        if (e->bound)             flags |= LOBBY_SCRIPT_FLAG_BOUND;
        if (e->required)          flags |= LOBBY_SCRIPT_FLAG_REQUIRED;
        buf[pos++] = flags;
        buf[pos++] = (uint8_t)fileLen;
        if (fileLen > 0) {
            memcpy(buf + pos, e->file, fileLen);
            pos += fileLen;
        }
        buf[pos++] = (uint8_t)nameLen;
        if (nameLen > 0) {
            memcpy(buf + pos, e->name, nameLen);
            pos += nameLen;
        }
        buf[pos++] = e->source;
        packU64(buf + pos, e->workshopId);
        pos += 8;
    }
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeLobbyScriptListBody(const uint8_t *buf, size_t len,
                                      ControlEvent *outEvt) {
    size_t  count;
    size_t  pos;
    size_t  i;
    uint8_t final;

    if (buf == NULL || outEvt == NULL) return false;
    if (len < LOBBY_SCRIPT_LIST_HDR_LEN) return false;
    final = buf[0];
    count = buf[1];
    if (count > (size_t)LOBBY_SCRIPT_LIST_CHUNK) return false;

    /* The memset is what zeroes the entries above count, so a chunk that
       shrinks cannot leave a stale row behind the new one. */
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_SCRIPT_LIST;
    outEvt->u.lobbyScriptList.final = final ? 1 : 0;
    outEvt->u.lobbyScriptList.count = (uint8_t)count;

    pos = LOBBY_SCRIPT_LIST_HDR_LEN;
    for (i = 0; i < count; i++) {
        LobbyScriptEntry *e = &outEvt->u.lobbyScriptList.entries[i];
        uint8_t           fileLen;
        uint8_t           nameLen;

        if (len < pos + 2) return false;
        e->keepsWinCondition =
            (buf[pos] & LOBBY_SCRIPT_FLAG_KEEPS_WIN) ? true : false;
        e->bound = (buf[pos] & LOBBY_SCRIPT_FLAG_BOUND) ? true : false;
        e->required =
            (buf[pos] & LOBBY_SCRIPT_FLAG_REQUIRED) ? true : false;
        pos++;
        fileLen = buf[pos++];
        if (fileLen > LOBBY_SCENARIO_FILE_LEN - 1) return false;
        if (len < pos + fileLen) return false;
        if (fileLen > 0) memcpy(e->file, buf + pos, fileLen);
        e->file[fileLen] = '\0';
        pos += fileLen;

        if (len < pos + 1) return false;
        nameLen = buf[pos++];
        if (nameLen > LOBBY_SCENARIO_NAME_LEN - 1) return false;
        if (len < pos + nameLen) return false;
        if (nameLen > 0) memcpy(e->name, buf + pos, nameLen);
        e->name[nameLen] = '\0';
        pos += nameLen;

        if (len < pos + 1 + 8) return false;
        e->source     = buf[pos++];
        e->workshopId = unpackU64(buf + pos);
        pos += 8;
    }
    /* Exactly the entries it said it had. Trailing bytes mean the sender and
       this reader disagree about the entry shape, and a list read off a body
       neither of them agrees on is one to drop. */
    if (pos != len) return false;
    return true;
}

/* CTRL_LOBBY_SCRIPT_SETTING body:
 *   [op 1] [fileLen 1] [file N] [idLen 1] [id M] [value 4 BE]
 *
 * A CLEAR carries empty strings and a zero value, so every body has one
 * shape. A length past its field is refused, as the script list's are: a
 * name cut short would name another file's setting. */
#define LOBBY_SCRIPT_SETTING_BODY_MAX \
    (1 + 1 + (LOBBY_SCENARIO_FILE_LEN - 1) + 1 + (SCN_SETTING_ID_LEN - 1) + 4)

BOLO_STATIC_ASSERT(LOBBY_SCRIPT_SETTING_BODY_MAX <= CONTROL_BODY_MAX,
                   lobby_script_setting_fits_one_control_segment);

BOLO_STATIC_ASSERT(
    sizeof(((ControlEvent *)0)->u.lobbyScriptSetting) <=
        sizeof(((ControlEvent *)0)->u.roundStats),
    lobby_script_setting_does_not_widen_the_control_event_union);

/* recipient: safe, ignored. What the host chose is as public as the list it
   chose it for. */
static EncodeResult encodeLobbyScriptSettingBody(
    const ControlEvent *evt, const struct UdpServerClient *recipient,
    uint8_t *buf, size_t bufCap, size_t *outLen) {
    size_t fileLen;
    size_t idLen;
    size_t pos = 0;
    (void)recipient;

    fileLen = strnlen(evt->u.lobbyScriptSetting.file,
                      LOBBY_SCENARIO_FILE_LEN - 1);
    idLen   = strnlen(evt->u.lobbyScriptSetting.id, SCN_SETTING_ID_LEN - 1);
    if (bufCap < 1 + 1 + fileLen + 1 + idLen + 4) return ENCODE_OVERFLOW;
    buf[pos++] = evt->u.lobbyScriptSetting.op;
    buf[pos++] = (uint8_t)fileLen;
    memcpy(buf + pos, evt->u.lobbyScriptSetting.file, fileLen);
    pos += fileLen;
    buf[pos++] = (uint8_t)idLen;
    memcpy(buf + pos, evt->u.lobbyScriptSetting.id, idLen);
    pos += idLen;
    packU32(buf + pos, (uint32_t)evt->u.lobbyScriptSetting.value);
    pos += 4;
    *outLen = pos;
    return ENCODE_OK;
}

static bool decodeLobbyScriptSettingBody(const uint8_t *buf, size_t len,
                                         ControlEvent *outEvt) {
    size_t  pos = 0;
    uint8_t fileLen;
    uint8_t idLen;

    if (buf == NULL || outEvt == NULL || len < 1 + 1 + 1 + 4) return false;
    memset(outEvt, 0, sizeof(*outEvt));
    outEvt->type = CTRL_LOBBY_SCRIPT_SETTING;
    outEvt->u.lobbyScriptSetting.op = buf[pos++];
    fileLen = buf[pos++];
    if (fileLen > LOBBY_SCENARIO_FILE_LEN - 1 || len < pos + fileLen + 1) {
        return false;
    }
    memcpy(outEvt->u.lobbyScriptSetting.file, buf + pos, fileLen);
    outEvt->u.lobbyScriptSetting.file[fileLen] = '\0';
    pos += fileLen;
    idLen = buf[pos++];
    if (idLen > SCN_SETTING_ID_LEN - 1 || len != pos + idLen + 4) {
        return false;
    }
    memcpy(outEvt->u.lobbyScriptSetting.id, buf + pos, idLen);
    outEvt->u.lobbyScriptSetting.id[idLen] = '\0';
    pos += idLen;
    outEvt->u.lobbyScriptSetting.value = (int32_t)unpackU32(buf + pos);
    return true;
}

/* ================================================================
 * Encoder lookup — indexed by ControlEventType. Variants without
 * a wire form leave NULL slots (CTRL_MAP_DOWNLOAD_COMPLETE is
 * client-internal — published by the client on its own bus when
 * the map download finishes — and never crosses the wire).
 * ================================================================ */

static const ControlEncodeFn s_encoders[CTRL_EVENT_TYPE_COUNT] = {
    [CTRL_ALLIANCE_REQUEST]   = encodeAllianceRequest,
    [CTRL_ALLIANCE_ACCEPT]    = encodeAllianceAccept,
    [CTRL_ALLIANCE_LEAVE]     = encodeAllianceLeave,
    [CTRL_PLAYER_JOIN]        = encodePlayerJoin,
    [CTRL_PLAYER_NAME]        = encodePlayerName,
    [CTRL_LOBBY_SLOT]         = encodeLobbySlot,
    [CTRL_LOBBY_SETTINGS]     = encodeLobbySettings,
    [CTRL_LOBBY_MAP_CHANGE]   = encodeLobbyMapChange,
    /* CTRL_MAP_DOWNLOAD_COMPLETE intentionally absent (NULL). */
    [CTRL_BALANCE_PROPOSAL]   = encodeBalanceProposal,
    [CTRL_MAP_SKIP_STATE]     = encodeMapSkipState,
    [CTRL_GAME_PHASE_LOBBY]      = encodeGamePhase,
    [CTRL_GAME_PHASE_COUNTDOWN]  = encodeGamePhase,
    [CTRL_GAME_PHASE_RUNNING]    = encodeGamePhase,
    [CTRL_GAME_PHASE_GAME_OVER]  = encodeGamePhase,
    [CTRL_GAME_OVER]          = encodeGameOver,
    [CTRL_SERVER_SHUTDOWN]    = encodeServerShutdown,
    [CTRL_LOBBY_SYNC_COMPLETE] = encodeLobbySyncComplete,
    [CTRL_CHAT]               = encodeChat,
    [CTRL_PLAYER_LEAVE]       = encodePlayerLeave,
    [CTRL_LOBBY_TEAM_META]    = encodeLobbyTeamMeta,
    [CTRL_LOBBY_BOT_CONFIG]   = encodeLobbyBotConfig,
    [CTRL_LOBBY_BOT_BRAIN]    = encodeLobbyBotBrain,
    [CTRL_LOBBY_BRAIN_LIST]   = encodeLobbyBrainList,
    [CTRL_LOBBY_BOT_POOL_CHUNK] = encodeLobbyBotPoolChunk,
    [CTRL_LOBBY_BRAIN_DOCS_CHUNK] = encodeLobbyBrainDocsChunk,
    [CTRL_GAME_VOTE_STATE]    = encodeGameVoteState,
    [CTRL_SERVER_TEXT]        = encodeServerText,
    [CTRL_COMMAND_REJECTED]   = encodeCommandRejected,
    [CTRL_ALLIANCE_RESET]     = encodeAllianceReset,
    [CTRL_BALANCE_FAILED]     = encodeBalanceFailed,
    [CTRL_SHELL_DEATH]        = encodeShellDeath,
    [CTRL_ROUND_STATS]        = encodeRoundStats,
};

/* ================================================================
 * Body lookups — indexed by ControlEventType, 1:1 with s_encoders
 * above. Used by the reliable carrier path. Same NULL slots as s_encoders for
 * variants that have no wire form (CTRL_MAP_DOWNLOAD_COMPLETE).
 * ================================================================ */

static const ControlEncodeBodyFn s_bodyEncoders[CTRL_EVENT_TYPE_COUNT] = {
    [CTRL_ALLIANCE_REQUEST]      = encodeAllianceRequestBody,
    [CTRL_ALLIANCE_ACCEPT]       = encodeAllianceAcceptBody,
    [CTRL_ALLIANCE_LEAVE]        = encodeAllianceLeaveBody,
    [CTRL_PLAYER_JOIN]           = encodePlayerJoinBody,
    [CTRL_PLAYER_NAME]           = encodePlayerNameBody,
    [CTRL_LOBBY_SLOT]            = encodeLobbySlotBody,
    [CTRL_LOBBY_SETTINGS]        = encodeLobbySettingsBody,
    [CTRL_LOBBY_MAP_CHANGE]      = encodeLobbyMapChangeBody,
    /* CTRL_MAP_DOWNLOAD_COMPLETE intentionally absent (NULL). */
    [CTRL_BALANCE_PROPOSAL]      = encodeBalanceProposalBody,
    [CTRL_MAP_SKIP_STATE]        = encodeMapSkipStateBody,
    [CTRL_GAME_PHASE_LOBBY]      = encodeGamePhaseLobbyBody,
    [CTRL_GAME_PHASE_COUNTDOWN]  = encodeGamePhaseCountdownBody,
    [CTRL_GAME_PHASE_RUNNING]    = encodeGamePhaseRunningBody,
    [CTRL_GAME_PHASE_GAME_OVER]  = encodeGamePhaseGameOverBody,
    [CTRL_GAME_OVER]             = encodeGameOverBody,
    [CTRL_SERVER_SHUTDOWN]       = encodeServerShutdownBody,
    [CTRL_LOBBY_SYNC_COMPLETE]   = encodeLobbySyncCompleteBody,
    [CTRL_CHAT]                  = encodeChatBody,
    [CTRL_PLAYER_LEAVE]          = encodePlayerLeaveBody,
    [CTRL_LOBBY_TEAM_META]       = encodeLobbyTeamMetaBody,
    [CTRL_LOBBY_BOT_CONFIG]      = encodeLobbyBotConfigBody,
    [CTRL_LOBBY_BOT_BRAIN]       = encodeLobbyBotBrainBody,
    [CTRL_LOBBY_BRAIN_LIST]      = encodeLobbyBrainListBody,
    [CTRL_LOBBY_BOT_POOL_CHUNK]  = encodeLobbyBotPoolChunkBody,
    [CTRL_LOBBY_BRAIN_DOCS_CHUNK] = encodeLobbyBrainDocsChunkBody,
    [CTRL_GAME_VOTE_STATE]       = encodeGameVoteStateBody,
    [CTRL_SERVER_TEXT]           = encodeServerTextBody,
    [CTRL_COMMAND_REJECTED]      = encodeCommandRejectedBody,
    [CTRL_ALLIANCE_RESET]        = encodeAllianceResetBody,
    [CTRL_BALANCE_FAILED]        = encodeBalanceFailedBody,
    [CTRL_SHELL_DEATH]           = encodeShellDeathBody,
    [CTRL_CHANNEL_RESET]         = encodeChannelResetBody,
    [CTRL_SPECTATOR_SLOT]        = encodeSpectatorSlotBody,
    [CTRL_ROUND_STATS]           = encodeRoundStatsBody,
    [CTRL_SPECTATOR_CHAT]        = encodeSpectatorChatBody,
    [CTRL_ROUND_RATING_POSTED]   = encodeRoundRatingPostedBody,
    [CTRL_VIEW_TARGET]           = encodeViewTargetBody,
    [CTRL_STATS_SEED]            = encodeStatsSeedBody,
    [CTRL_VOICE_TALKING]         = encodeVoiceTalkingBody,
    [CTRL_ENTITY_CHANGE]         = encodeEntityChangeBody,
    [CTRL_ENTITY_SYNC]           = encodeEntitySyncBody,
    [CTRL_SIM_RULES]             = encodeSimRulesBody,
    [CTRL_SCN_PANEL]             = encodeScnPanelBody,
    [CTRL_SCN_SCORE]             = encodeScnScoreBody,
    [CTRL_SCN_ANNOUNCE]          = encodeScnAnnounceBody,
    [CTRL_SCN_MARKER]            = encodeScnMarkerBody,
    [CTRL_SCN_STATUS]            = encodeScnStatusBody,
    [CTRL_VOICE_EVERYONE]        = encodeVoiceEveryoneBody,
    [CTRL_SCN_POPUP]             = encodeScnPopupBody,
    [CTRL_SCENARIO_RULES]        = encodeScenarioRulesBody,
    [CTRL_LOBBY_SCRIPT_LIST]     = encodeLobbyScriptListBody,
    [CTRL_LOBBY_SCRIPT_SETTING]  = encodeLobbyScriptSettingBody,
    [CTRL_LOBBY_BRAIN_ANNOUNCE]  = encodeLobbyBrainAnnounceBody,
    [CTRL_LOBBY_BOT_POOL_INFO]   = encodeLobbyBotPoolInfoBody,
    [CTRL_PAUSE_STATE]           = encodePauseStateBody,
    [CTRL_BOT_HOST_ASSIGN]       = encodeBotHostAssignBody,
    [CTRL_BOT_HOST_UNASSIGN]     = encodeBotHostUnassignBody,
    [CTRL_BOT_INIT_TABLE]        = encodeBotInitTableBody,
    [CTRL_BOT_HINT]              = encodeBotHintBody,
    [CTRL_BOT_TEAM_MSG]          = encodeBotTeamMsgBody,
    [CTRL_BOT_HOST_STATUS]       = encodeBotHostStatusBody,
    [CTRL_BOT_HOST_FILE_REQ]     = encodeBotHostFileReqBody,
    [CTRL_BOT_HOST_SYNC]         = encodeBotHostSyncBody,
    [CTRL_BOT_HOST_SLOTS]        = encodeBotHostSlotsBody,
    [CTRL_BOT_HOST_REC]          = encodeBotHostRecBody,
    [CTRL_BOT_HOST_TICKET]       = encodeBotHostTicketBody,
    [CTRL_BOT_HOST_CPU]          = encodeBotHostCpuBody,
    [CTRL_BOT_HOST_CPU_FREE]     = encodeBotHostCpuFreeBody,
    [CTRL_BOT_HOST_CPU_BOT]      = encodeBotHostCpuBotBody,
    [CTRL_BOT_HOST_LAG]          = encodeBotHostLagBody,
    [CTRL_SERVER_BOT_SLOTS]      = encodeServerBotSlotsBody,
    [CTRL_BOT_HOST_MACHINE_SALT]   = encodeBotHostMachineSaltBody,
    [CTRL_BOT_HOST_MACHINE_ANSWER] = encodeBotHostMachineAnswerBody,
    [CTRL_BOT_HOST_ROW_SLOTS]      = encodeBotHostRowSlotsBody,
    [CTRL_BOT_HOST_SYNC_CAPS]      = encodeBotHostSyncCapsBody,
    [CTRL_BOT_HOST_PACK_REQ]       = encodeBotHostPackReqBody,
    [CTRL_BOT_HOST_CPU_BUDGET]     = encodeBotHostCpuBudgetBody,
    [CTRL_BOT_HOST_SAME_SERVER]    = encodeBotHostSameServerBody,
    [CTRL_BOT_TIMING]              = encodeBotTimingBody,
    [CTRL_BOT_HOST_HELD]           = encodeBotHostHeldBody,
    [CTRL_BOT_HOST_LIMITS]         = encodeBotHostLimitsBody,
    [CTRL_BOT_HOST_ROW_LIMITS]     = encodeBotHostRowLimitsBody,
    [CTRL_BOT_HOST_REC_BYTES]      = encodeBotHostRecBytesBody,
    [CTRL_BOT_HOST_BRAIN_NOTE]     = encodeBotHostBrainNoteBody,
};

static const ControlDecodeBodyFn s_bodyDecoders[CTRL_EVENT_TYPE_COUNT] = {
    [CTRL_ALLIANCE_REQUEST]      = decodeAllianceRequestBody,
    [CTRL_ALLIANCE_ACCEPT]       = decodeAllianceAcceptBody,
    [CTRL_ALLIANCE_LEAVE]        = decodeAllianceLeaveBody,
    [CTRL_PLAYER_JOIN]           = decodePlayerJoinBody,
    [CTRL_PLAYER_NAME]           = decodePlayerNameBody,
    [CTRL_LOBBY_SLOT]            = decodeLobbySlotBody,
    [CTRL_LOBBY_SETTINGS]        = decodeLobbySettingsBody,
    [CTRL_LOBBY_MAP_CHANGE]      = decodeLobbyMapChangeBody,
    /* CTRL_MAP_DOWNLOAD_COMPLETE intentionally absent (NULL). */
    [CTRL_BALANCE_PROPOSAL]      = decodeBalanceProposalBody,
    [CTRL_MAP_SKIP_STATE]        = decodeMapSkipStateBody,
    [CTRL_GAME_PHASE_LOBBY]      = decodeGamePhaseLobbyBody,
    [CTRL_GAME_PHASE_COUNTDOWN]  = decodeGamePhaseCountdownBody,
    [CTRL_GAME_PHASE_RUNNING]    = decodeGamePhaseRunningBody,
    [CTRL_GAME_PHASE_GAME_OVER]  = decodeGamePhaseGameOverBody,
    [CTRL_GAME_OVER]             = decodeGameOverBody,
    [CTRL_SERVER_SHUTDOWN]       = decodeServerShutdownBody,
    [CTRL_LOBBY_SYNC_COMPLETE]   = decodeLobbySyncCompleteBody,
    [CTRL_CHAT]                  = decodeChatBody,
    [CTRL_PLAYER_LEAVE]          = decodePlayerLeaveBody,
    [CTRL_LOBBY_TEAM_META]       = decodeLobbyTeamMetaBody,
    [CTRL_LOBBY_BOT_CONFIG]      = decodeLobbyBotConfigBody,
    [CTRL_LOBBY_BOT_BRAIN]       = decodeLobbyBotBrainBody,
    [CTRL_LOBBY_BRAIN_LIST]      = decodeLobbyBrainListBody,
    [CTRL_LOBBY_BOT_POOL_CHUNK]  = decodeLobbyBotPoolChunkBody,
    [CTRL_LOBBY_BRAIN_DOCS_CHUNK] = decodeLobbyBrainDocsChunkBody,
    [CTRL_GAME_VOTE_STATE]       = decodeGameVoteStateBody,
    [CTRL_SERVER_TEXT]           = decodeServerTextBody,
    [CTRL_COMMAND_REJECTED]      = decodeCommandRejectedBody,
    [CTRL_ALLIANCE_RESET]        = decodeAllianceResetBody,
    [CTRL_BALANCE_FAILED]        = decodeBalanceFailedBody,
    [CTRL_SHELL_DEATH]           = decodeShellDeathBody,
    [CTRL_CHANNEL_RESET]         = decodeChannelResetBody,
    [CTRL_SPECTATOR_SLOT]        = decodeSpectatorSlotBody,
    [CTRL_ROUND_STATS]           = decodeRoundStatsBody,
    [CTRL_SPECTATOR_CHAT]        = decodeSpectatorChatBody,
    [CTRL_ROUND_RATING_POSTED]   = decodeRoundRatingPostedBody,
    [CTRL_VIEW_TARGET]           = decodeViewTargetBody,
    [CTRL_STATS_SEED]            = decodeStatsSeedBody,
    [CTRL_VOICE_TALKING]         = decodeVoiceTalkingBody,
    [CTRL_ENTITY_CHANGE]         = decodeEntityChangeBody,
    [CTRL_ENTITY_SYNC]           = decodeEntitySyncBody,
    [CTRL_SIM_RULES]             = decodeSimRulesBody,
    [CTRL_SCN_PANEL]             = decodeScnPanelBody,
    [CTRL_SCN_SCORE]             = decodeScnScoreBody,
    [CTRL_SCN_ANNOUNCE]          = decodeScnAnnounceBody,
    [CTRL_SCN_MARKER]            = decodeScnMarkerBody,
    [CTRL_SCN_STATUS]            = decodeScnStatusBody,
    [CTRL_VOICE_EVERYONE]        = decodeVoiceEveryoneBody,
    [CTRL_SCN_POPUP]             = decodeScnPopupBody,
    [CTRL_SCENARIO_RULES]        = decodeScenarioRulesBody,
    [CTRL_LOBBY_SCRIPT_LIST]     = decodeLobbyScriptListBody,
    [CTRL_LOBBY_SCRIPT_SETTING]  = decodeLobbyScriptSettingBody,
    [CTRL_LOBBY_BRAIN_ANNOUNCE]  = decodeLobbyBrainAnnounceBody,
    [CTRL_LOBBY_BOT_POOL_INFO]   = decodeLobbyBotPoolInfoBody,
    [CTRL_PAUSE_STATE]           = decodePauseStateBody,
    [CTRL_BOT_HOST_ASSIGN]       = decodeBotHostAssignBody,
    [CTRL_BOT_HOST_UNASSIGN]     = decodeBotHostUnassignBody,
    [CTRL_BOT_INIT_TABLE]        = decodeBotInitTableBody,
    [CTRL_BOT_HINT]              = decodeBotHintBody,
    [CTRL_BOT_TEAM_MSG]          = decodeBotTeamMsgBody,
    [CTRL_BOT_HOST_STATUS]       = decodeBotHostStatusBody,
    [CTRL_BOT_HOST_FILE_REQ]     = decodeBotHostFileReqBody,
    [CTRL_BOT_HOST_SYNC]         = decodeBotHostSyncBody,
    [CTRL_BOT_HOST_SLOTS]        = decodeBotHostSlotsBody,
    [CTRL_BOT_HOST_REC]          = decodeBotHostRecBody,
    [CTRL_BOT_HOST_TICKET]       = decodeBotHostTicketBody,
    [CTRL_BOT_HOST_CPU]          = decodeBotHostCpuBody,
    [CTRL_BOT_HOST_CPU_FREE]     = decodeBotHostCpuFreeBody,
    [CTRL_BOT_HOST_CPU_BOT]      = decodeBotHostCpuBotBody,
    [CTRL_BOT_HOST_LAG]          = decodeBotHostLagBody,
    [CTRL_SERVER_BOT_SLOTS]      = decodeServerBotSlotsBody,
    [CTRL_BOT_HOST_MACHINE_SALT]   = decodeBotHostMachineSaltBody,
    [CTRL_BOT_HOST_MACHINE_ANSWER] = decodeBotHostMachineAnswerBody,
    [CTRL_BOT_HOST_ROW_SLOTS]      = decodeBotHostRowSlotsBody,
    [CTRL_BOT_HOST_SYNC_CAPS]      = decodeBotHostSyncCapsBody,
    [CTRL_BOT_HOST_PACK_REQ]       = decodeBotHostPackReqBody,
    [CTRL_BOT_HOST_CPU_BUDGET]     = decodeBotHostCpuBudgetBody,
    [CTRL_BOT_HOST_SAME_SERVER]    = decodeBotHostSameServerBody,
    [CTRL_BOT_TIMING]              = decodeBotTimingBody,
    [CTRL_BOT_HOST_HELD]           = decodeBotHostHeldBody,
    [CTRL_BOT_HOST_LIMITS]         = decodeBotHostLimitsBody,
    [CTRL_BOT_HOST_ROW_LIMITS]     = decodeBotHostRowLimitsBody,
    [CTRL_BOT_HOST_REC_BYTES]      = decodeBotHostRecBytesBody,
    [CTRL_BOT_HOST_BRAIN_NOTE]     = decodeBotHostBrainNoteBody,
};

ControlEncodeFn transportControlCodecEncoder(ControlEventType type) {
    if (type < 0 || type >= CTRL_EVENT_TYPE_COUNT) return NULL;
    return s_encoders[type];
}

ControlDecodeFn transportControlCodecDecoder(uint16_t packetType) {
    switch (packetType) {
        case PACKET_ALLIANCE_UPDATE:  return decodeAllianceUpdate;
        case PACKET_PLAYER_JOINED:    return decodePlayerJoinBody;
        case PACKET_NAME_CHANGE:      return decodePlayerNameBody;
        case PACKET_LOBBY_UPDATE:     return decodeLobbySlotBody;
        case PACKET_LOBBY_SETTINGS:   return decodeLobbySettingsBody;
        case PACKET_LOBBY_MAP_CHANGE: return decodeLobbyMapChangeBody;
        case PACKET_BALANCE_PROPOSAL: return decodeBalanceProposalBody;
        case PACKET_MAP_SKIP_STATE:   return decodeMapSkipStateBody;
        case PACKET_COUNTDOWN:        return decodeGamePhaseCountdownBody;
        case PACKET_GAME_START:       return decodeGamePhaseRunningBody;
        case PACKET_GAME_OVER:        return decodeGameOverBody;
        case PACKET_SERVER_SHUTDOWN:  return decodeServerShutdownBody;
        case PACKET_LOBBY_SYNC_COMPLETE: return decodeLobbySyncCompleteBody;
        case PACKET_CHAT_BROADCAST:   return decodeChatBody;
        case PACKET_PLAYER_LEFT:      return decodePlayerLeaveBody;
        case PACKET_LOBBY_TEAM_META_CHG:  return decodeLobbyTeamMetaBody;
        case PACKET_LOBBY_BOT_CONFIG_CHG: return decodeLobbyBotConfigBody;
        case PACKET_LOBBY_BOT_BRAIN_CHG:  return decodeLobbyBotBrainBody;
        case PACKET_LOBBY_BRAIN_LIST:     return decodeLobbyBrainListBody;
        case PACKET_LOBBY_BOT_POOL_CHUNK: return decodeLobbyBotPoolChunkBody;
        case PACKET_LOBBY_BRAIN_DOCS_CHUNK: return decodeLobbyBrainDocsChunkBody;
        case PACKET_GAME_VOTE_STATE:      return decodeGameVoteStateBody;
        case PACKET_COMMAND_REJECTED:     return decodeCommandRejectedBody;
        case PACKET_BALANCE_FAILED:       return decodeBalanceFailedBody;
        case PACKET_SHELL_DEATH:          return decodeShellDeathBody;
        case PACKET_ROUND_STATS:          return decodeRoundStatsBody;
        default:                      return NULL;
    }
}

ControlEncodeBodyFn transportControlCodecBodyEncoder(ControlEventType type) {
    if (type < 0 || type >= CTRL_EVENT_TYPE_COUNT) return NULL;
    return s_bodyEncoders[type];
}

ControlDecodeBodyFn transportControlCodecBodyDecoder(ControlEventType type) {
    if (type < 0 || type >= CTRL_EVENT_TYPE_COUNT) return NULL;
    return s_bodyDecoders[type];
}

/* ================================================================
 * Event type names
 * ================================================================ */

/* The one table of ControlEventType names. The switch is over the enum
 * type and has no default label, so -Wswitch (GCC, Clang) warns on a
 * missing case. MSVC has the same warning (C4062) but it is off by
 * default, so the pragma below makes it an error here. The
 * control_event_names unit test is what catches a missing name on every
 * compiler. A decoded wire byte can hold any value, so the fallback
 * return sits after the switch and answers NULL for a value outside the
 * enum. */
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(error: 4062)
#endif
const char *controlEventTypeName(ControlEventType type) {
    switch (type) {
    case CTRL_ALLIANCE_REQUEST:       return "CTRL_ALLIANCE_REQUEST";
    case CTRL_ALLIANCE_ACCEPT:        return "CTRL_ALLIANCE_ACCEPT";
    case CTRL_ALLIANCE_LEAVE:         return "CTRL_ALLIANCE_LEAVE";
    case CTRL_PLAYER_JOIN:            return "CTRL_PLAYER_JOIN";
    case CTRL_PLAYER_NAME:            return "CTRL_PLAYER_NAME";
    case CTRL_LOBBY_SLOT:             return "CTRL_LOBBY_SLOT";
    case CTRL_LOBBY_SETTINGS:         return "CTRL_LOBBY_SETTINGS";
    case CTRL_LOBBY_MAP_CHANGE:       return "CTRL_LOBBY_MAP_CHANGE";
    case CTRL_MAP_DOWNLOAD_COMPLETE:  return "CTRL_MAP_DOWNLOAD_COMPLETE";
    case CTRL_BALANCE_PROPOSAL:       return "CTRL_BALANCE_PROPOSAL";
    case CTRL_MAP_SKIP_STATE:         return "CTRL_MAP_SKIP_STATE";
    case CTRL_GAME_PHASE_LOBBY:       return "CTRL_GAME_PHASE_LOBBY";
    case CTRL_GAME_PHASE_COUNTDOWN:   return "CTRL_GAME_PHASE_COUNTDOWN";
    case CTRL_GAME_PHASE_RUNNING:     return "CTRL_GAME_PHASE_RUNNING";
    case CTRL_GAME_PHASE_GAME_OVER:   return "CTRL_GAME_PHASE_GAME_OVER";
    case CTRL_GAME_OVER:              return "CTRL_GAME_OVER";
    case CTRL_SERVER_SHUTDOWN:        return "CTRL_SERVER_SHUTDOWN";
    case CTRL_CHAT:                   return "CTRL_CHAT";
    case CTRL_PLAYER_LEAVE:           return "CTRL_PLAYER_LEAVE";
    case CTRL_LOBBY_TEAM_META:        return "CTRL_LOBBY_TEAM_META";
    case CTRL_LOBBY_BOT_CONFIG:       return "CTRL_LOBBY_BOT_CONFIG";
    case CTRL_LOBBY_BOT_BRAIN:        return "CTRL_LOBBY_BOT_BRAIN";
    case CTRL_LOBBY_BRAIN_LIST:       return "CTRL_LOBBY_BRAIN_LIST";
    case CTRL_LOBBY_BOT_POOL_CHUNK:   return "CTRL_LOBBY_BOT_POOL_CHUNK";
    case CTRL_GAME_VOTE_STATE:        return "CTRL_GAME_VOTE_STATE";
    case CTRL_SERVER_TEXT:            return "CTRL_SERVER_TEXT";
    case CTRL_COMMAND_REJECTED:       return "CTRL_COMMAND_REJECTED";
    case CTRL_ALLIANCE_RESET:         return "CTRL_ALLIANCE_RESET";
    case CTRL_BALANCE_FAILED:         return "CTRL_BALANCE_FAILED";
    case CTRL_SHELL_DEATH:            return "CTRL_SHELL_DEATH";
    case CTRL_CHANNEL_RESET:          return "CTRL_CHANNEL_RESET";
    case CTRL_SPECTATOR_SLOT:         return "CTRL_SPECTATOR_SLOT";
    case CTRL_SPECTATOR_CHAT:         return "CTRL_SPECTATOR_CHAT";
    case CTRL_LOBBY_SYNC_COMPLETE:    return "CTRL_LOBBY_SYNC_COMPLETE";
    case CTRL_ROUND_STATS:            return "CTRL_ROUND_STATS";
    case CTRL_ROUND_RATING_POSTED:    return "CTRL_ROUND_RATING_POSTED";
    case CTRL_VIEW_TARGET:            return "CTRL_VIEW_TARGET";
    case CTRL_STATS_SEED:             return "CTRL_STATS_SEED";
    case CTRL_VOICE_TALKING:          return "CTRL_VOICE_TALKING";
    case CTRL_ENTITY_CHANGE:          return "CTRL_ENTITY_CHANGE";
    case CTRL_ENTITY_SYNC:            return "CTRL_ENTITY_SYNC";
    case CTRL_SIM_RULES:              return "CTRL_SIM_RULES";
    case CTRL_LOBBY_BRAIN_DOCS_CHUNK: return "CTRL_LOBBY_BRAIN_DOCS_CHUNK";
    case CTRL_SCN_PANEL:              return "CTRL_SCN_PANEL";
    case CTRL_SCN_SCORE:              return "CTRL_SCN_SCORE";
    case CTRL_SCN_ANNOUNCE:           return "CTRL_SCN_ANNOUNCE";
    case CTRL_SCN_MARKER:             return "CTRL_SCN_MARKER";
    case CTRL_SCENARIO_RULES:         return "CTRL_SCENARIO_RULES";
    case CTRL_LOBBY_SCRIPT_LIST:      return "CTRL_LOBBY_SCRIPT_LIST";
    case CTRL_LOBBY_SCRIPT_SETTING:   return "CTRL_LOBBY_SCRIPT_SETTING";
    case CTRL_LOBBY_BRAIN_ANNOUNCE:   return "CTRL_LOBBY_BRAIN_ANNOUNCE";
    case CTRL_LOBBY_BOT_POOL_INFO:    return "CTRL_LOBBY_BOT_POOL_INFO";
    case CTRL_SCN_STATUS:             return "CTRL_SCN_STATUS";
    case CTRL_VOICE_EVERYONE:         return "CTRL_VOICE_EVERYONE";
    case CTRL_SCN_POPUP:              return "CTRL_SCN_POPUP";
    case CTRL_PAUSE_STATE:            return "CTRL_PAUSE_STATE";
    case CTRL_BOT_HOST_ASSIGN:        return "CTRL_BOT_HOST_ASSIGN";
    case CTRL_BOT_HOST_UNASSIGN:      return "CTRL_BOT_HOST_UNASSIGN";
    case CTRL_BOT_INIT_TABLE:         return "CTRL_BOT_INIT_TABLE";
    case CTRL_BOT_HINT:               return "CTRL_BOT_HINT";
    case CTRL_BOT_TEAM_MSG:           return "CTRL_BOT_TEAM_MSG";
    case CTRL_BOT_HOST_STATUS:        return "CTRL_BOT_HOST_STATUS";
    case CTRL_BOT_HOST_FILE_REQ:      return "CTRL_BOT_HOST_FILE_REQ";
    case CTRL_BOT_HOST_SYNC:          return "CTRL_BOT_HOST_SYNC";
    case CTRL_BOT_HOST_SLOTS:         return "CTRL_BOT_HOST_SLOTS";
    case CTRL_BOT_HOST_REC:           return "CTRL_BOT_HOST_REC";
    case CTRL_BOT_HOST_TICKET:        return "CTRL_BOT_HOST_TICKET";
    case CTRL_BOT_HOST_CPU:           return "CTRL_BOT_HOST_CPU";
    case CTRL_BOT_HOST_CPU_FREE:      return "CTRL_BOT_HOST_CPU_FREE";
    case CTRL_BOT_HOST_CPU_BOT:       return "CTRL_BOT_HOST_CPU_BOT";
    case CTRL_BOT_HOST_LAG:           return "CTRL_BOT_HOST_LAG";
    case CTRL_SERVER_BOT_SLOTS:       return "CTRL_SERVER_BOT_SLOTS";
    case CTRL_BOT_HOST_MACHINE_SALT:  return "CTRL_BOT_HOST_MACHINE_SALT";
    case CTRL_BOT_HOST_MACHINE_ANSWER: return "CTRL_BOT_HOST_MACHINE_ANSWER";
    case CTRL_BOT_HOST_ROW_SLOTS:     return "CTRL_BOT_HOST_ROW_SLOTS";
    case CTRL_BOT_HOST_SYNC_CAPS:     return "CTRL_BOT_HOST_SYNC_CAPS";
    case CTRL_BOT_HOST_PACK_REQ:      return "CTRL_BOT_HOST_PACK_REQ";
    case CTRL_BOT_HOST_CPU_BUDGET:    return "CTRL_BOT_HOST_CPU_BUDGET";
    case CTRL_BOT_HOST_SAME_SERVER:   return "CTRL_BOT_HOST_SAME_SERVER";
    case CTRL_BOT_TIMING:             return "CTRL_BOT_TIMING";
    case CTRL_BOT_HOST_HELD:          return "CTRL_BOT_HOST_HELD";
    case CTRL_BOT_HOST_LIMITS:        return "CTRL_BOT_HOST_LIMITS";
    case CTRL_BOT_HOST_ROW_LIMITS:    return "CTRL_BOT_HOST_ROW_LIMITS";
    case CTRL_BOT_HOST_REC_BYTES:     return "CTRL_BOT_HOST_REC_BYTES";
    case CTRL_BOT_HOST_BRAIN_NOTE:    return "CTRL_BOT_HOST_BRAIN_NOTE";
    case CTRL_EVENT_TYPE_COUNT:
        break;
    }
    return NULL;
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif

const char *controlEventDiagName(ControlEventType type) {
    const char *name = controlEventTypeName(type);
    return name != NULL ? name : "<unknown>";
}
