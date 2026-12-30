/*
 * $Id$
 *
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
*Name:          Network Packet Types
*Filename:      netpacks.h
*Author:        John Morrison
*Creation Date: 30/10/99
*Last Modified: 20/09/02
*Purpose:
*  Defines all the different network packet types
*********************************************************/

#ifndef _NETPACKS_H
#define _NETPACKS_H

#include "global.h"
#include "platform_net.h"  /* struct in_addr */
#include "wire_limits.h"   /* PACKET_MAX_CHAT_MESSAGE */
#include "view_policy.h"   /* ViewPolicy — INFO_PACKET.view_policies helpers */
#include "server_voice_mode.h"  /* ServerVoiceMode — INFO_PACKET.flags voice bits */
#include "playername_validate.h"  /* playerNameValidate / playerNameCompare */
#include "byte_order.h"    /* INFO_PACKET's little-endian numbers */
#include <stddef.h>        /* offsetof */

#define MAX_UDPPACKET_SIZE 1024
#define MAX_TCPPACKET_SIZE 1024

/* Version bytes derived from WINBOLO_VERSION via CMake.
 * Encoding: each digit of the version string (skipping dots) becomes one byte.
 * E.g. "1.19" -> MAJOR=0x01, MINOR=0x01, REVISION=0x09.
 * BOLO_VERSION_MAJOR/MINOR/REVISION are defined as compile definitions by CMake. */
#define BOLO_VERSION_MAJORPOS    4
#define BOLO_VERSION_MINORPOS    5
#define BOLO_VERSION_REVISIONPOS 6

/* Bolo header — first 8 bytes of every legacy packet */
#ifndef _BOLOHEADER_DEFINED
#define _BOLOHEADER_DEFINED
typedef struct {
  BYTE signature[4];    /* 'Bolo'                */
  BYTE versionMajor;    /* BOLO_VERSION_MAJOR    */
  BYTE versionMinor;    /* BOLO_VERSION_MINOR    */
  BYTE versionRevision; /* BOLO_VERSION_REVISION */
  BYTE type;            /* Packet Type           */
} BOLOHEADER;
BOLO_STATIC_ASSERT(sizeof(BOLOHEADER) == 8, BOLOHEADER_must_be_8_bytes);
#endif

/* Game ID — uniquely identifies a game session */
#ifndef _GAMEID_DEFINED
#define _GAMEID_DEFINED
#pragma pack(push, 1)
typedef struct BOLO_PACK_ATTR {
  struct in_addr serveraddress;
  unsigned short serverport;
  uint16_t _padding;
  uint32_t start_time;
} GAMEID;
#pragma pack(pop)
#endif

/* Info packet response — 76-byte wire format for game browser */
#ifndef _INFO_PACKET_DEFINED
#define _INFO_PACKET_DEFINED
#pragma pack(push, 1)
typedef struct BOLO_PACK_ATTR {
  BOLOHEADER h;
  char mapname[MAP_STR_SIZE];
  GAMEID gameid;
  BYTE gametype;
  BYTE allow_mines;
  BYTE allow_AI;
  BYTE flags;             /* INFO_FLAG_* bits (was spare1)                */
  int32_t start_delay;
  int32_t time_limit;
  WORD num_players;
  WORD free_pills;
  WORD free_bases;
  BYTE has_password;
  BYTE spectator_count;   /* spectators present (0 for now — future work) */
  BYTE num_humans;        /* human players among num_players              */
  BYTE num_bots;          /* AI bots among num_players                    */
  BYTE max_players;       /* server's join-slot cap (MAX_TANKS when unset) */
  char map_md5[32];       /* 32 lowercase hex chars, no NUL; zero-filled  */
                          /* when the map is random/unknown               */
  BYTE view_policies;     /* 2 bits per ViewCategory: pill = bits 0-1,    */
                          /* base = bits 2-3, ally = bits 4-5; bit 6 is   */
                          /* classic mode, bit 7 is allies in trees       */
  BYTE view_policies2;    /* overviewWindow = bits 0-1, lineOfSight =     */
                          /* bits 2-3; bit 4 is positional sound; bits    */
                          /* 5-7 spare                                    */
} INFO_PACKET;
#pragma pack(pop)
BOLO_STATIC_ASSERT(sizeof(INFO_PACKET) == 113, INFO_PACKET_must_be_113_bytes);

/* INFO_PACKET's multi-byte numbers - serverport, start_delay, time_limit,
 * num_players, free_pills and free_bases - are little-endian on the wire, as
 * every server and the tracker have always had them; start_time and
 * serveraddress are in network order in the struct already. A sender puts a
 * packet on the wire with infoPacketEncode, and a reader takes those six
 * fields from the received bytes with INFO_PACKET_GET16 / INFO_PACKET_GET32
 * rather than from the struct. */
static inline void infoPacketEncode(BYTE *out, const INFO_PACKET *pkt) {
  memcpy(out, pkt, sizeof(*pkt));   /* the byte fields, and the two in network order */
  byteOrderPutLe16(out + offsetof(INFO_PACKET, gameid.serverport), pkt->gameid.serverport);
  byteOrderPutLe32(out + offsetof(INFO_PACKET, start_delay), (uint32_t) pkt->start_delay);
  byteOrderPutLe32(out + offsetof(INFO_PACKET, time_limit), (uint32_t) pkt->time_limit);
  byteOrderPutLe16(out + offsetof(INFO_PACKET, num_players), pkt->num_players);
  byteOrderPutLe16(out + offsetof(INFO_PACKET, free_pills), pkt->free_pills);
  byteOrderPutLe16(out + offsetof(INFO_PACKET, free_bases), pkt->free_bases);
}
#define INFO_PACKET_GET16(bytes, field) \
  byteOrderGetLe16((const BYTE *) (bytes) + offsetof(INFO_PACKET, field))
#define INFO_PACKET_GET32(bytes, field) \
  byteOrderGetLe32((const BYTE *) (bytes) + offsetof(INFO_PACKET, field))

/* The scripts a round runs, appended to the reply to an info request (and to
 * that reply only: the tracker update stays sizeof(INFO_PACKET)). The bytes
 * start at 113, straight after the INFO_PACKET:
 *
 *   [scenarioNameLen 1][scenarioName][scenarioDescLen 1][scenarioDesc]
 *   [maxPlayers 1][modCount 1][modCount x [nameLen 1][name]]
 *
 * Names are at most 63 bytes and the description at most
 * WBN_SCENARIO_DESC_MAX, each cut on a UTF-8 character boundary. A round with
 * no scenario writes a name length of 0, a description length of 0 and a cap
 * of 0; no mods is a count of 0. No NULs are written. A reader drops a tail
 * whose lengths run past their caps or past the packet, and ignores bytes
 * after the last mod, so a later field can go on the end. */
#define WBN_SCENARIO_DESC_MAX 200
#define INFO_SCRIPT_TAIL_MAX (1 + 63 + 1 + WBN_SCENARIO_DESC_MAX + 1 + 1 + 9 * (1 + 63))
BOLO_STATIC_ASSERT(sizeof(INFO_PACKET) + INFO_SCRIPT_TAIL_MAX <= MAX_UDPPACKET_SIZE,
                   INFO_PACKET_and_script_tail_fit_one_udp_packet);

/* The name and description the host gave the server, after the last mod of
 * the script bytes, and only when the host gave at least one of them:
 *
 *   [serverNameLen 1][serverName][serverDescLen 1][serverDesc]
 *
 * UTF-8, no NULs, each cut on a character boundary: the name to at most
 * INFO_SERVER_NAME_MAX bytes and the description to at most
 * INFO_SERVER_DESC_MAX. A server with neither writes nothing here, so its
 * reply is byte for byte what a server from before this field sent. A game
 * finder from #449 on, which reads the script bytes, ignores these as "after
 * the last mod". One from before #449 already refuses any reply longer than
 * the INFO_PACKET, so it cannot read a current server whether or not these
 * bytes are there; the field changes nothing for it.
 *
 * The whole reply has to stay inside MAX_UDPPACKET_SIZE, because that is the
 * receive buffer of every game finder, and a Windows recvfrom drops a
 * datagram longer than its buffer outright. INFO_REPLY_TAIL_CAP is the room
 * after the INFO_PACKET. The name always fits whole beside the largest
 * script bytes; the description takes what is left, which is all of it
 * unless the round runs many mods with long names. In the worst case (843
 * script bytes and a 32-byte name) 34 bytes of description fit. */
#define INFO_SERVER_NAME_MAX 32
#define INFO_SERVER_DESC_MAX 200
#define INFO_REPLY_TAIL_CAP (MAX_UDPPACKET_SIZE - sizeof(INFO_PACKET))
BOLO_STATIC_ASSERT(INFO_SCRIPT_TAIL_MAX + 1 + INFO_SERVER_NAME_MAX + 1 <= INFO_REPLY_TAIL_CAP,
                   INFO_server_name_always_fits_after_the_script_tail);

/* Historical INFO_PACKET wire size, before the flags/count/md5 fields were
 * appended. Servers older than those additions send this; discovery accepts
 * it and parses only the common prefix. */
#define INFO_PACKET_LEGACY_SIZE 76

/* INFO_PACKET wire size before view_policies was appended. Discovery
 * accepts this length and reports the built-in view defaults for it. */
#define INFO_PACKET_PRE_VIEWS_SIZE 111

/* INFO_PACKET wire size before view_policies2 was appended. Discovery
 * accepts this length, reads view_policies from it, and reports the
 * built-in overview defaults for the byte it does not have. */
#define INFO_PACKET_PRE_VIEWS2_SIZE 112

/* Pack the three per-category policies, the classic-mode flag and the
 * allies-in-trees flag into INFO_PACKET.view_policies. Classic mode
 * rides bit 6 and allies in trees bit 7, beside the ally visibility
 * they sit alongside. */
static inline BYTE infoPacketPackViewPolicies(ViewPolicy pill,
                                              ViewPolicy base,
                                              ViewPolicy ally,
                                              bool classic,
                                              bool alliesInTrees) {
  return (BYTE)(((unsigned)pill & 0x3u)
              | (((unsigned)base & 0x3u) << 2)
              | (((unsigned)ally & 0x3u) << 4)
              | (classic ? 0x40u : 0u)
              | (alliesInTrees ? 0x80u : 0u));
}

/* Read the three policies, the classic-mode flag and the allies-in-trees
 * flag back out of a received INFO_PACKET. INFO_PACKET_PRE_VIEWS2_SIZE
 * is the shortest length that carries the byte, so that is what this
 * needs rather than the full layout — a packet that stops before
 * view_policies2 still reports everything it does carry. Anything
 * shorter predates view_policies, so it reports the built-in defaults
 * (pill always, base off, ally always, classic mode off, allies in
 * trees off) instead of whatever the short read left in the struct.
 *
 * Those are meaning B in view_policy.h — what a sender that named no
 * rules is assumed to have meant. Not the VIEW_POLICY_STOCK_* set: a
 * change to what a stock server runs must not move what an old
 * advertisement is read as. */
static inline void infoPacketReadViewPolicies(const INFO_PACKET *info,
                                              size_t len,
                                              ViewPolicy *pill,
                                              ViewPolicy *base,
                                              ViewPolicy *ally,
                                              bool *classic,
                                              bool *alliesInTrees) {
  if (info == NULL || len < (size_t)INFO_PACKET_PRE_VIEWS2_SIZE) {
    if (pill) *pill = viewPolicyAlways;
    if (base) *base = viewPolicyOff;
    if (ally) *ally = viewPolicyAlways;
    if (classic) *classic = false;
    if (alliesInTrees) *alliesInTrees = false;
    return;
  }
  if (pill) *pill = (ViewPolicy)(info->view_policies & 0x3u);
  if (base) *base = (ViewPolicy)((info->view_policies >> 2) & 0x3u);
  if (ally) *ally = (ViewPolicy)((info->view_policies >> 4) & 0x3u);
  if (classic) *classic = (info->view_policies & 0x40u) != 0;
  if (alliesInTrees) *alliesInTrees = (info->view_policies & 0x80u) != 0;
}

/* Pack the overview window, the line-of-sight mode and the
 * positional-sound flag into INFO_PACKET.view_policies2. Two bits each
 * for the first two — the window at bits 0-1, line of sight at bits
 * 2-3 — and positional sound at bit 4, so bits 5-7 stay clear for
 * whatever needs them next. Both modes are masked, so a value from a
 * newer sender cannot reach the other bits. */
static inline BYTE infoPacketPackViewPolicies2(uint8_t overviewWindow,
                                               uint8_t lineOfSight,
                                               bool positionalSound) {
  return (BYTE)(((unsigned)overviewWindow & 0x3u)
              | (((unsigned)lineOfSight & 0x3u) << 2)
              | (positionalSound ? 0x10u : 0u));
}

/* Read the overview window, the line-of-sight mode and the
 * positional-sound flag back out of a received INFO_PACKET. A packet
 * shorter than the full layout predates the byte, so it reports the
 * built-in defaults — the expanded window with nothing blocking sight
 * inside it, and positional sound off. Two bits can also hold a value
 * neither enum names; that reports the default as well, so a browser row
 * never shows a mode this build cannot name. Meaning B in view_policy.h,
 * so not the OVERVIEW_WINDOW_STOCK / LINE_OF_SIGHT_STOCK pair. */
static inline void infoPacketReadViewPolicies2(const INFO_PACKET *info,
                                               size_t len,
                                               uint8_t *overviewWindow,
                                               uint8_t *lineOfSight,
                                               bool *positionalSound) {
  unsigned window = (unsigned)overviewWindowExpanded;
  unsigned sight  = (unsigned)lineOfSightOff;
  bool sound = false;
  if (info != NULL && len >= sizeof(INFO_PACKET)) {
    unsigned w = (unsigned)info->view_policies2 & 0x3u;
    unsigned s = ((unsigned)info->view_policies2 >> 2) & 0x3u;
    if (w < (unsigned)OVERVIEW_WINDOW_COUNT) window = w;
    if (s < (unsigned)LINE_OF_SIGHT_COUNT) sight = s;
    sound = (info->view_policies2 & 0x10u) != 0;
  }
  if (overviewWindow) *overviewWindow = (uint8_t)window;
  if (lineOfSight) *lineOfSight = (uint8_t)sight;
  if (positionalSound) *positionalSound = sound;
}
#endif

/* INFO_PACKET.flags bit values (the byte that was spare1). */
#define INFO_FLAG_ALLOW_NEW_PLAYERS 0x01u
#define INFO_FLAG_LOCKED            0x02u
#define INFO_FLAG_RANKED            0x04u
#define INFO_FLAG_RANDOM_MAP        0x08u
#define INFO_FLAG_ALLOW_SPECTATORS  0x10u
#define INFO_FLAG_IN_LOBBY          0x20u

/* The server's voice mode rides the top two bits of the same byte, which
 * were the only two left. serverVoiceOn is 0, so a server built before
 * this encoding existed sends both bits clear and reads back as on —
 * which is what those servers do. The two bits can hold a fourth value
 * the enum does not use; it reads as on for the same reason. */
#define INFO_FLAG_VOICE_MASK        0xC0u
#define INFO_FLAG_VOICE_SHIFT       6

/* Pack a voice mode into the bits to OR into INFO_PACKET.flags. Only
 * bits 6-7 are returned, so an out-of-range mode cannot reach the other
 * INFO_FLAG_* bits sharing the byte. */
static inline BYTE infoPacketPackVoiceMode(ServerVoiceMode mode) {
  return (BYTE)(((unsigned)mode << INFO_FLAG_VOICE_SHIFT) & INFO_FLAG_VOICE_MASK);
}

/* Read the voice mode back out of a received flags byte. The reserved
 * fourth value reports serverVoiceOn rather than a mode that does not
 * exist, so an encoding this build does not recognise reads as the mode
 * every server ran before the field existed. */
static inline ServerVoiceMode infoPacketReadVoiceMode(BYTE flags) {
  unsigned mode = ((unsigned)flags & INFO_FLAG_VOICE_MASK) >> INFO_FLAG_VOICE_SHIFT;
  switch (mode) {
    case (unsigned)serverVoiceOff:       return serverVoiceOff;
    case (unsigned)serverVoiceProximity: return serverVoiceProximity;
    default:                             return serverVoiceOn;
  }
}

/* Packet types */
/* Info Packet */
#define BOLOPACKET_INFOREQUEST   13
#define BOLOPACKET_INFORESPONSE  14
/* Ping packet */
#define BOLOPACKET_PINGREQUEST 15
#define BOLOPACKET_PINGRESPONSE 16
/* Password Packet */
#define BOLOPACKET_PASSWORDCHECK 17  /* Check password  */
#define BOLOPACKET_PASSWORDACCEPT 18 /* Password OK     */
#define BOLOPACKET_PASSWORDFAIL 19   /* Password failed */
/* Check for player name availability */
#define BOLOPACKET_NAMECHECK 20       /* Check name        */
#define BOLOPACKET_NAMEACCEPT 21      /* Name check OK     */
#define BOLOPACKET_NAMEFAIL 22        /* Name check failed */
/* Player Data */
#define BOLOPACKET_PLAYERDATAREQUEST 23  /* Check name      */
#define BOLOPACKET_PLAYERDATARESPONSE 24 /* Name check OK   */
/* Player number */
#define BOLOPACKET_PLAYERNUMREQUEST 25   /* Check name      */
#define BOLOPACKET_PLAYERNUMRESPONSE 26  /* Name check OK   */
/* New player packet info */
#define BOLOPACKET_PLAYERNEWPLAYER 27    /* New Player data */
/* Base Data */
#define BOLOPACKET_BASESDATAREQUEST 29
#define BOLOPACKET_BASESDATARESPONSE 30
/* Starts Data */
#define BOLOPACKET_STARTSDATAREQUEST 31
#define BOLOPACKET_STARTSDATARESPONSE 32
/* Pillbox Data */
#define BOLOPACKET_PILLSDATAREQUEST 33
#define BOLOPACKET_PILLSDATARESPONSE 34
/* Map Download data */
#define BOLOPACKET_MAPDATAREQUEST 35
#define BOLOPACKET_MAPDATARESPONSE 36
/* Message Packet to a single player packet */
#define BOLOPACKET_MESSAGE 37
/* Change player name Packet */
#define BOLOCHANGENAME_DATA 38
/* Packet OK/Fail */
#define BOLOPACKET_VALID 39
#define BOLOPACKET_INVALID 40
#define BOLOPACKET_PLAYERLEAVE 41
/* Game Time request/Response */
#define BOLOPACKET_TIMEREQUEST 42
#define BOLOPACKET_TIMERESPONSE 43
/* Message to all players */
#define BOLOPACKET_MESSAGE_ALL_PLAYERS 44

/* Data Packet */
#define BOLOPACKET_TOKEN 50
#define BOLOPACKET_DATA 28
/* Player Position/LGM/Shells etc */
#define BOLOPOSITION_DATA 29
/* Client Data - Shells etc */
#define BOLOCLIENT_DATA 45

/* Alliance packets */
#define BOLOLEAVEALLIANCE_DATA 46
#define BOLOREQUESTALLIANCE_DATA 47
#define BOLOACCEPTALLIANCE_DATA 48

#define BOLOALLOWNEWPLAYERS 51
#define BOLONOALLOWNEWPLAYERS 52
#define BOLOREJOINREQUEST 53

#define BOLOLGMRETURN 54

#define BOLOREQUEST_STARTPOS 55
#define BOLORESPONSE_STARTPOS 56

#define BOLOPACKET_SERVERKEYREQUEST 57
#define BOLOPACKET_SERVERKEYRESPONSE 58

#define BOLOPACKET_CLIENTKEY 59

#define BOLOPACKET_PACKETREREQUEST 60
#define BOLOPACKET_PACKETQUIT 61



/* LGM Out working */
#define BOLOPACKET_LGM_OUTWORKING 62

/* Game is Locked */
#define BOLOPACKET_GAMELOCKED 63

/* Max Players reached */
#define BOLOPACKET_MAXPLAYERS 64

/* All your missing packets */
#define BOLOPACKET_RETRANSMITTED_PACKETS 65

/* Server message packet */
#define BOLOSERVERMESSAGE 49

/* RSA message packet */
#define BOLOPACKET_RSACHECK 66
#define BOLOPACKET_RSARESPONSE 67
#define BOLOPACKET_RSAACCEPT 68
#define BOLOPACKET_RSAFAIL 69

/* ---- Input-based protocol ---- */

/* Client -> Server */
#define PACKET_INPUT           101   /* InputPacket (with redundancy) */
#define PACKET_JOIN_REQUEST    102   /* Player name + version */
#define PACKET_CHAT_MESSAGE    103   /* Text message */
#define PACKET_PING            104   /* Ping request */

/* Server -> Client */
#define PACKET_STATE_SNAPSHOT  110   /* Tank positions + events */
#define PACKET_JOIN_ACCEPT     111   /* Player number + map data */
/* PACKET_JOIN_REJECT — server tells joiner why join failed.
 * Wire format (unversioned/lockstep):
 *   [header 8] [langid 2 BE] [argCount 1] [per arg: lenByte (0..PLAYER_NAME_LEN-1) + bytes]
 * argCount is 0..4. Arg slots map to MessageArgs in order:
 *   #1 -> playerName, #2 -> otherName, #3 -> string1, #4 -> string2.
 * Client renders via langGetTextFmt(langid, &args). */
#define PACKET_JOIN_REJECT     112
#define PACKET_PLAYER_JOINED   113   /* New player info */
#define PACKET_PLAYER_LEFT     114   /* Player disconnected */
/* PACKET_CHAT_BROADCAST — server fan-out for chat AND server-source
 * messages.  Wire format depends on the first byte after the header
 * (fromPlayer):
 *   fromPlayer < MAX_TANKS  : player chat — unchanged
 *     [header 8] [fromPlayer 1] [destPlayer 1] [message N]
 *   fromPlayer == 0xFF      : server-source localized
 *     [header 8] [0xFF] [destPlayer=0xFF] [langid 2 BE] [argCount 1] [args...]
 *     Same arg encoding as PACKET_JOIN_REJECT above.
 *   fromPlayer == 0xFE      : server-source raw English (transitional)
 *     [header 8] [0xFE] [destPlayer=0xFF] [message N]
 *     Used by un-localized server-ops broadcasts (admin "say", lock
 *     toggle, ping enforcement). These stay English on the wire
 *     until they are given langids and move to 0xFF. */
#define PACKET_CHAT_BROADCAST  115
#define PACKET_FULL_STATE      116   /* Periodic full reconciliation */
#define PACKET_MAP_DELTA       117   /* Terrain changes */
#define PACKET_BASE_STATE      118   /* Base ownership/stock change */
#define PACKET_PILL_STATE      119   /* Pill health/ownership change */
#define PACKET_PONG            120   /* Ping response */
#define PACKET_GAME_EVENT      121   /* Explosion, mine hit, etc. */
/* 122 (MAP_DOWNLOAD) and 105 (MAP_ACK) retired: the compressed map now streams
 * on CHANNEL_BULK behind a bulk-transfer stream header (join download +
 * resync), so there is no per-chunk carrier or ack packet. */
#define PACKET_MAP_RESYNC_REQUEST 158 /* client -> server: re-send the live map
                                       * after the client detects its terrain has
                                       * diverged (a dropped EVENT_MAP_CHANGE).
                                       * Body: [resyncGen u32] — a client-chosen
                                       * nonzero id carried in the resync stream
                                       * header so a superseded resync is dropped
                                       * by the client's gen gate. */
#define PACKET_QUIT            106   /* Graceful disconnect (client -> server) */
/* 107 retired (PLAYER_LIST): the roster is maintained by reliable
 * CTRL_PLAYER_JOIN/CTRL_PLAYER_LEFT events on CHANNEL_CONTROL. */
#define PACKET_NAME_CHANGE     123   /* Player name change (bidirectional) */

/* Alliance packets (new protocol) */
#define PACKET_ALLIANCE_REQUEST  124  /* client -> server: request alliance */
#define PACKET_ALLIANCE_ACCEPT   125  /* client -> server: accept alliance */
#define PACKET_ALLIANCE_LEAVE    126  /* client -> server: leave alliance */
#define PACKET_ALLIANCE_UPDATE   127  /* server -> clients: alliance state broadcast */
#define PACKET_LOCK_TOGGLE       128  /* client -> server: toggle allow new players */
#define PACKET_SERVER_SHUTDOWN   129  /* server -> clients: server is shutting down */

/* Lobby packets — Client -> Server */
#define PACKET_LOBBY_TEAM_SET    130  /* { playerNum, teamNumber } */
#define PACKET_LOBBY_READY       131  /* { playerNum, ready } */
#define PACKET_LOBBY_ADD_BOT     132  /* { brainPath } — request server add a bot */
#define PACKET_LOBBY_REMOVE_BOT  133  /* { playerNum } — request server remove a bot */

/* Lobby packets — Server -> Client.  Slot 140 (formerly the composite
 * PACKET_LOBBY_STATE) is retired: slot and settings updates are now
 * encoded as separate packets via the control-event codec. */
#define PACKET_LOBBY_UPDATE      141  /* Single-player delta: { playerNum, teamNumber, ready, isBot } */
#define PACKET_COUNTDOWN         142  /* { secondsRemaining } */
#define PACKET_GAME_START        143  /* Signal to transition from lobby to game */
#define PACKET_GAME_OVER         144  /* Signal game ended, return to lobby */
#define PACKET_LOBBY_MAP_CHANGE  145  /* Server changed map, clients must re-download */
#define PACKET_WBN_REAUTH       146  /* Client -> Server: re-authenticate WBN token after lobby reset */
#define PACKET_WBN_REKEY        160  /* Server -> Client: rotate WBN session key */

/* Team balance packets */
#define PACKET_BALANCE_REQUEST   147  /* Client(host) -> Server: request WBN balance
                                       * body: [teamSize 1] [includeBots 1]
                                       * includeBots: 1 = bots take part (WBN
                                       * marks them non-WBN players and
                                       * places them into teams); 0 = bots
                                       * are removed from the lobby before
                                       * the proposal is applied. */
#define PACKET_BALANCE_PROPOSAL  148  /* Server -> Clients: proposed team assignments */
#define PACKET_BALANCE_APPLY     149  /* Client(host) -> Server: confirm and apply proposal */
#define PACKET_BALANCE_DISMISS   150  /* Client(host) -> Server: dismiss proposal */
#define PACKET_MAP_SKIP_VOTE    151  /* Client -> Server: toggle skip vote */
#define PACKET_MAP_SKIP_STATE   152  /* Server -> Clients: current vote tally */

/* UDP hole-punching coordination via tracker. The tracker server uses the
 * same numbers, so both must change together. 153-157 avoids the 130-133
 * lobby packets. */
#define PACKET_PUNCH_REQUEST        153   /* joiner → tracker */
#define PACKET_PUNCH_NOTIFY         154   /* tracker → host */
#define PACKET_PUNCH_REQUEST_ACK    155   /* tracker → joiner */
#define PACKET_PUNCH_PROBE_REQUEST  156   /* host → tracker */
#define PACKET_PUNCH_PROBE_REPLY    157   /* tracker → host */

/* The same three punch packets for an address of either family. 153, 154 and
 * 157 carry a 4-byte IPv4 address and stay for IPv4 targets and for trackers
 * that know only them. These three carry the punch address body
 * [family 1][address 16][port 2, big endian], PUNCH_ADDR_WIRE_SIZE bytes after
 * the header: family 6 is an IPv6 address in all 16 bytes, family 4 is an IPv4
 * address in the first 4 bytes and 12 zero bytes. No scope id is carried, so a
 * link-local address is never sent. The numbers must match the tracker
 * server's; they are not fixed until the tracker uses them.
 *   PACKET_PUNCH_REQUEST6: joiner → tracker over IPv6; body is the host's
 *     address. The tracker takes the joiner's address from the datagram.
 *   PACKET_PUNCH_NOTIFY6: tracker → host; body is the joiner's address as
 *     the tracker saw it.
 *   PACKET_PUNCH_PROBE_REPLY6: tracker → host, the answer to a
 *     PACKET_PUNCH_PROBE_REQUEST that reached the tracker over IPv6; body is
 *     the host's address as the tracker saw it. */
#define PACKET_PUNCH_REQUEST6       232   /* joiner → tracker */
#define PACKET_PUNCH_NOTIFY6        233   /* tracker → host */
#define PACKET_PUNCH_PROBE_REPLY6   234   /* tracker → host */

#define PUNCH_ADDR_WIRE_SIZE        19    /* family 1 + address 16 + port 2 */
#define PUNCH_ADDR_FAMILY_V4        4
#define PUNCH_ADDR_FAMILY_V6        6

/* Server -> Client: lobby-wide settings (map, game type, limits, ...).
 * Produced by the CTRL_LOBBY_SETTINGS codec encoder; replaces the
 * settings-tail portion of the legacy composite PACKET_LOBBY_STATE.
 * Layout matches the per-field shape of serverSimFillLobbySettingsEvent. */
#define PACKET_LOBBY_SETTINGS       159

/* ── Lobby Layout A — Client → Server (160-174) ─────────────────── */
#define PACKET_LOBBY_SET_SETTING    199  /* { settingType 1, valueLen 1, value N } */
#define PACKET_LOBBY_OPEN_HOST      161  /* { bool 1 } */
#define PACKET_LOBBY_TEAM_META      162  /* { teamId 1, color 1, namingPool 1,
                                          *   startSide 1, nameLen 1, name N } */
#define PACKET_LOBBY_TEAM_CLEAR     163  /* { teamId 1 } */
#define PACKET_LOBBY_BOT_CONFIG     164  /* { slot 1, difficulty 1,
                                          *   personality 1, nameLen 1,
                                          *   name N } */
#define PACKET_LOBBY_KICK           165  /* { slot 1 } */
#define PACKET_KICKED               198  /* server -> kicked client: immediate
                                          *   disconnect notification with
                                          *   "you were kicked" semantics */
#define PACKET_LOBBY_SET_BOT_BRAIN  166  /* { slot 1, pathLen 1, path N } */
#define PACKET_LOBBY_SET_MAP        167  /* { pathLen 1, path N } */
#define PACKET_LOBBY_MAP_LIST_REQ   168  /* { pathLen 1, path N } */
#define PACKET_LOBBY_MAP_UPLOAD_BEGIN  169  /* { kind 1, totalLen 4, nameLen 1,
                                              *   name N, [bulkStartSeq 4] }
                                              * kind is UPLOAD_KIND_MAP or
                                              * UPLOAD_KIND_SCRIPT
                                              * (upload_policy.h) and picks
                                              * the cap (LOBBY_MAP_UPLOAD_MAX_
                                              * BYTES or LOBBY_PACKAGE_UPLOAD_
                                              * MAX_BYTES) and the name rule
                                              * (.map, or .scenario / .lua;
                                              * uploadFilenameIsSafe). The
                                              * bytes then stream over
                                              * CHANNEL_BULK behind a bulk-
                                              * transfer stream header; 170 (the
                                              * old CHUNK carrier) is retired. */
#define PACKET_LOBBY_MAP_USE_LOCAL     196  /* client -> server: "I want to
                                              * install this map; if you
                                              * already have a file with
                                              * the same MD5 at this rel
                                              * path under data/maps/,
                                              * use it instead and skip
                                              * the upload."
                                              * { totalLen 4, nameLen 1,
                                              *   name N, relPathLen 1,
                                              *   relPath M, md5 16 } */
#define PACKET_LOBBY_MAP_USE_LOCAL_NACK 197  /* server -> client: "I do
                                              * not have a matching file
                                              * — please upload."
                                              * { nameLen 1, name N } */
#define PACKET_LOBBY_MAP_SEARCH_REQ    171  /* { pathLen 1, path N, queryLen 1, query M } */
#define PACKET_LOBBY_PREVIEW_CANCEL    172  /* (no payload) */
#define PACKET_LOBBY_PREVIEW_COMMIT    173  /* (no payload) */
#define PACKET_LOBBY_PREVIEW_RANDOM    174  /* { seedLen 1, seed N } */

/* ── Lobby Layout A — Server → Client (175-186) ─────────────────── */
#define PACKET_LOBBY_SETTING_CHG    175  /* echo of CLIENT SET_SETTING */
#define PACKET_LOBBY_OPEN_HOST_CHG  176  /* { bool 1 } */
#define PACKET_LOBBY_TEAM_META_CHG  177  /* same payload as TEAM_META */
#define PACKET_LOBBY_BOT_CONFIG_CHG 178  /* same payload as BOT_CONFIG */
#define PACKET_LOBBY_TRANSFER_HOST  179  /* { slot 1 } client(host) -> server */
#define PACKET_LOBBY_BRAIN_LIST     181  /* { count 1, for each: nameLen 1, name,
                                          *   verLen 1, ver, pathLen 1, path } */
#define PACKET_LOBBY_BOT_BRAIN_CHG  182  /* { slot 1, pathLen 1, path N } */
#define PACKET_LOBBY_MAP_LIST_RSP   183  /* server reply to MAP_LIST_REQ */
#define PACKET_LOBBY_MAP_UPLOAD_ACK 184  /* { status 1 } */
#define PACKET_LOBBY_MAP_UPLOAD_DONE 185 /* map: { status 1, pathLen 1, path N }
                                          * script (the BEGIN said
                                          * UPLOAD_KIND_SCRIPT): { status 1,
                                          *   reason 1, a 2 BE, b 2 BE,
                                          *   textLen 1, text N }
                                          * reason is SCRIPT_REFUSE_*
                                          * (upload_policy.h) with its two
                                          * numbers, 0 when taken; text is
                                          * the file's name when taken and
                                          * the operator's line otherwise,
                                          * never shown to a player. */
#define PACKET_LOBBY_MAP_SEARCH_RSP 186  /* server reply to MAP_SEARCH_REQ */
#define PACKET_LOBBY_SYNC_COMPLETE  180  /* server -> joiner: final event of the
                                          * join sync replay; marks the roster
                                          * burst done so live lobby sounds can
                                          * resume.  No payload. */

/* 187/188 retired: control events ride CHANNEL_CONTROL, acked by the
 * channel-frame trailer.  The former standalone carrier and its ACK are gone. */

/* Server Maps preview-fetch protocol. The client never reads
 * server map files directly: in MP the file lives on a remote
 * host, so the server sources the bytes and streams them back.
 * The client then rasterises locally via its existing
 * minimapRenderPixels path, so neither side pays a hard dep on
 * an image encoder. */
#define PACKET_LOBBY_MAP_PREVIEW_REQ   189  /* client → server
                                              { pathLen 1, path N }
                                              path is relative to
                                              data/maps/ (e.g.
                                              "Uploads/Foo.map").
                                              The map bytes stream back
                                              over CHANNEL_BULK behind a
                                              bulk-transfer stream header;
                                              190/191 (the old BEGIN/CHUNK
                                              carriers) are retired. */
#define PACKET_LOBBY_MAP_PREVIEW_ERR   192  /* server → client
                                              { pathLen 1, path N,
                                                err 1 } 1=not-found
                                              2=too-large 3=internal */

#define PACKET_LOBBY_SET_PASSWORD      193  /* client(host) → server
                                              { pwLen 1, pw N }
                                              pwLen 0 clears the
                                              password. Server stores
                                              the new value, updates
                                              its hasPassword flag,
                                              and rebroadcasts the
                                              lobby state so all
                                              clients see the
                                              password lock indicator
                                              flip. Password text is
                                              never echoed to other
                                              clients. */

/* In-game vote system (back-to-lobby + surrender).
 * Vote-kind values match GAME_VOTE_KIND_*. */
#define PACKET_GAME_VOTE_TOGGLE        194  /* client → server
                                              { kind 1, on 1 }
                                              on: 0=no, 1=yes,
                                                  2=open-widget-only
                                              (open-only is used when
                                              re-pressing the menu
                                              while a vote is already
                                              running — leaves the
                                              caller's existing vote
                                              alone). For surrender,
                                              the server infers the
                                              voter's team from their
                                              own slot. */
#define PACKET_COMMAND_REJECTED        200  /* server → client (unicast)
                                              { origCmdSeq u32, origCmdType u8,
                                                reasonCode u8, origSlot u8 } */
#define PACKET_COMMAND_TICK            201  /* client → server
                                              { count u8, for each:
                                                entryLen u16,
                                                codecPacket entryLen bytes
                                                  (per commandCodecEncode) } */
#define PACKET_COMMAND_ACK             202  /* server → client (unicast)
                                              { highestProcessedCmdSeq u32 } */
#define PACKET_BALANCE_FAILED          203  /* server → host (unicast)
                                              { reasonCode u8 } — fired when
                                              the balance worker finishes
                                              without a usable proposal */
#define PACKET_SHELL_DEATH             204  /* server → shell owner (unicast)
                                              { fireTick u32, impactWX u16,
                                                impactWY u16, owner u8,
                                                outcome u8 } — the firing
                                              client culls its predicted shell
                                              and draws the impact */
#define PACKET_LOBBY_CLAIM_START       205  /* client → server
                                              { targetSlot, startIdx } */

#define PACKET_JOIN_CHALLENGE          206  /* server → joiner: a retry cookie
                                              proving the joiner's source
                                              address before any slot is
                                              allocated (anti-spoof) */
#define JOIN_COOKIE_LEN                16   /* HMAC-MD5 digest carried in the
                                              JOIN_REQUEST tail and the
                                              JOIN_CHALLENGE body */

#define PACKET_CHANNEL                 207  /* bidirectional: one channel frame
                                              (the format defined in
                                              channel_mux.c) directly after
                                              PACKET_HEADER_SIZE; no other
                                              fields. Sent standalone when no
                                              snapshot / input rides this tick;
                                              otherwise the same frame is
                                              appended as a trailer on the
                                              snapshot / input datagram. */

#define PACKET_LOBBY_BOT_POOL_CHUNK    208  /* server → joiner: one fragment of
                                              the compressed bot-pool catalog.
                                              { seq 1, count 1, fragLen 2 BE,
                                                frag N }. Reassembled seq
                                                0..count-1 then installed. */

#define PACKET_GAME_VOTE_STATE         195  /* server → all clients
                                              { kind 1, active 1,
                                                triggerSrc 1, teamId 1,
                                                threshold 1, yesCount 1,
                                                secondsRemaining 1,
                                                votes 2 (uint16 BE
                                                bitmask of slot
                                                votes) }
                                              broadcast on every
                                              state change AND once
                                              per second while a vote
                                              is running (drives the
                                              countdown). */

#define PACKET_ROUND_STATS             209  /* server → all: end-of-round
                                              scoreboard + awards */

#define PACKET_ROUND_LOG_REQ           210  /* client → server
                                              { reqSeq 4 BE } — ask for the
                                              last completed round's .wbv.
                                              The bytes stream back over
                                              CHANNEL_BULK behind a
                                              BULK_KIND_ROUND_LOG stream
                                              header whose gen echoes reqSeq,
                                              so a reply to a superseded
                                              request is droppable. */
#define PACKET_ROUND_LOG_ERR           211  /* server → client
                                              { reqSeq 4 BE, code 1 } — a
                                              refused ROUND_LOG_REQ. Every
                                              refusal is answered, so the
                                              client can tell "no" from a
                                              lost request. */

/* PACKET_ROUND_LOG_ERR codes. BUSY and RATE_LIMITED are transient — the
 * client may ask again — while DISABLED, NONE and TOO_LARGE hold for as
 * long as the round does. */
#define ROUND_LOG_ERR_DISABLED      1  /* server does not serve round logs, or
                                        * is not in a state where it can */
#define ROUND_LOG_ERR_NONE          2  /* no completed round to serve */
#define ROUND_LOG_ERR_BUSY          3  /* concurrent-transfer cap reached */
#define ROUND_LOG_ERR_TOO_LARGE     4  /* round log exceeds ROUND_LOG_MAX_BYTES */
#define ROUND_LOG_ERR_RATE_LIMITED  5  /* this client asked too soon, or too
                                        * many times this round */

#define PACKET_RATING_POSTED           212  /* client → server
                                              { key 32 } — the sender has just
                                              rated or commented on the
                                              finished round's WinBolo.net
                                              page. The server neither reads
                                              nor checks the key; it fans the
                                              event out so the other clients
                                              re-read that page. */

#define PACKET_MAP_DL_READY            213  /* client → server
                                              { connId 8 } — "my join-download
                                              buffers are armed; begin the map
                                              stream". Sent when JOIN_ACCEPT
                                              arms the download, and re-sent by
                                              the client's download watchdog.
                                              A re-ask while a stream is (or
                                              was) in flight is answered with a
                                              full restart behind a
                                              CHANNEL_BULK re-base, so a
                                              transfer whose head the client
                                              missed (accept lost, stream
                                              already flowing) is recoverable.
                                              connId must match the slot's; a
                                              mismatch is dropped (an
                                              address-spoofed READY could
                                              otherwise reset a healthy
                                              client's stream). */
#define PACKET_VIEW_STATE              214  /* client → server
                                              { kind 1, target 1 } — the view
                                              the sender's client is in: 0=tank,
                                              1=pill, 2=base, 3=ally, with the
                                              item index (pill/base) or player
                                              number (ally) in target. The
                                              server stores the claim per slot
                                              and grants at most what the view
                                              policies allow. */

#define PACKET_VIEW_CYCLE              215  /* client → server
                                              { kind 1, direction 1, from 1 } —
                                              "give me the next thing to watch".
                                              kind is the sort of item wanted
                                              (0=tank, 1=pill, 2=base, 3=ally),
                                              direction is a ViewCycleDirection
                                              (next/previous plus the four
                                              scroll directions), and from is
                                              what the sender is watching now
                                              (0xFF when it is watching
                                              nothing). The server picks from
                                              live state and answers with
                                              CTRL_VIEW_TARGET. */

#define PACKET_PLAYER_MUTE             216  /* client → server
                                              { targetPlayer 1, muted 1 }
                                              per-recipient mute: the
                                              server stops forwarding
                                              that player's voice to the
                                              sender. Chat is not muted.
                                              Not echoed to anyone else. */

#define PACKET_VOICE_STATE             217  /* client → server
                                              { hasMic 1, selfMuted 1 }
                                              the sender's own mic status,
                                              sent when it changes. Lands
                                              in the sender's clientFlags
                                              and rides the snapshot and
                                              lobby slot from there. */

#define PACKET_MAP_PING                218  /* client → server
                                              { kind 1, worldX 2, worldY 2 } —
                                              a smart ping the sender wants
                                              placed on the map for its team.
                                              kind is a PING_KIND_*
                                              (input_packet.h) and the position
                                              is in WORLD units (256 per map
                                              tile), big-endian like every
                                              other u16 on this bus. Named
                                              MAP_PING because PACKET_PING is
                                              already the latency probe. */

#define PACKET_PLAYER_PING_MUTE        220  /* client → server
                                              { targetPlayer 1, muted 1 }
                                              per-recipient smart-ping mute,
                                              independent of PLAYER_MUTE: the
                                              server stops delivering that
                                              player's EVENT_PING to the
                                              sender. Not echoed to anyone
                                              else. */

#define PACKET_LOBBY_RELOAD_SCENARIO   221  /* client → server
                                              (no payload) the lobby host
                                              asks the server to read its
                                              map's script again. The new
                                              settings take effect at the
                                              next round; the round in
                                              progress keeps what it started
                                              with. */

#define PACKET_LOBBY_BRAIN_DOCS_CHUNK  222  /* RETIRED: nothing sends it.
                                              Server → client: one fragment
                                              of ONE brain's lobby texts.
                                              { brainIdx 1, seq 1, count 1,
                                                fragLen 2 BE, frag N }.
                                              The reassembled blob is
                                              { announceLen 2 BE, announce,
                                                docsLen 2 BE, docs } — the
                                              brain's announce.txt and
                                              commands.txt. Sent beside the
                                              brain list, once per brain that
                                              ships the files. */

#define PACKET_LOBBY_SCENARIO_LIST_REQ 223 /* client → server
                                              (no payload) what scenarios does
                                              this server offer on their own,
                                              independently of any map. The
                                              directory is flat, unlike the map
                                              chooser's tree, so there is no
                                              path to ask about. */

#define PACKET_LOBBY_SCENARIO_LIST_RSP 224 /* server → the one client that
                                              asked, chunked the way
                                              MAP_LIST_RSP is:
                                              { final 1, count 1, entries }
                                              each entry
                                              { fileLen 1, file M,
                                                nameLen 1, name N,
                                                descLen 1, desc D,
                                                maxPlayers 1, bots 1,
                                                bound 1,
                                                keepsWinCondition 1,
                                                source 1,
                                                workshopId 8 BE,
                                                authorLen 1, author A,
                                                updatedLen 1, updated U }
                                              source is SCN_DIR_SOURCE_*
                                              (0 server, 1 upload,
                                              2 Workshop); workshopId is 0
                                              for none. The last four
                                              fields are one
                                              scenario_identity.h blob, two
                                              zero lengths for a script that
                                              states neither. An entry cut short
                                              is a malformed chunk.
                                              Entries are packed until the next
                                              will not fit in UDP_MAX_SEND;
                                              the last chunk sets final, and an
                                              empty directory is one chunk with
                                              count 0 and final 1. A string
                                              longer than its length byte is
                                              cut rather than dropping the
                                              entry. */

#define PACKET_SET_SCRIPT_LIST         226  /* client -> server
                                              { count 1, then count entries
                                                of { fileLen 1, file N } }
                                              the whole ordered script list
                                              the lobby is to run, at most
                                              CMD_SCRIPT_LIST_MAX entries.
                                              The whole list and not one
                                              index, so two hosts editing at
                                              once cannot interleave into a
                                              list neither of them asked for,
                                              and the server's state is a
                                              straight assignment rather than
                                              a splice. count 0 clears the
                                              list, and a one-row list picks
                                              a single script.
                                              The fields allow
                                              8 + 4 + 1 + 10 * (1 + 127)
                                              = 1293 bytes, which
                                              COMMAND_MAX_WIRE_BYTES (1400)
                                              holds for decoding. A sender
                                              may put at most
                                              COMMAND_MAX_SEND_BYTES (1221)
                                              on the wire, so the encoder
                                              and the client refuse a list
                                              longer than that. */

#define PACKET_LOBBY_SCENARIO_DETAILS_REQ 227 /* client -> server
                                              { fileLen 1, file N }
                                              one script file's details
                                              (scenario_details.h), asked
                                              for when the lobby's details
                                              dialog opens. file is a name
                                              from the lobby's script list
                                              or the scenario listing: the
                                              committed map's own script is
                                              looked for first, then the
                                              scenarios directory. The
                                              answer streams back over
                                              CHANNEL_BULK as a
                                              BULK_KIND_SCENARIO_DETAILS
                                              transfer whose path is the
                                              file, found or not, so the
                                              only thing a lost request
                                              costs is the client's
                                              re-ask. */

#define PACKET_LOBBY_SCRIPT_FETCH_REQ 228    /* client -> server
                                              { reqSeq 4 BE, fileLen 1,
                                                file N }
                                              a copy of one of the server's
                                              scripts, asked for from the
                                              lobby. file is a name from the
                                              scenario listing. The answer
                                              streams back over CHANNEL_BULK
                                              as a BULK_KIND_SCRIPT_PACKAGE
                                              transfer whose gen echoes
                                              reqSeq and whose path is the
                                              file. A request that finds the
                                              client's bulk stream busy is
                                              dropped, and the client asks
                                              again. */

#define PACKET_SET_SCRIPT_SETTING      229  /* client -> server
                                              { fileLen 1, file N,
                                                idLen 1, id M, value 4 BE }
                                              the host's value for one of a
                                              script's own settings
                                              (scenario_settings.h). Sent
                                              only to a server that has sent
                                              a CTRL_LOBBY_SCRIPT_SETTING,
                                              because an older one cannot
                                              decode it. */

#define PACKET_LOBBY_BRAIN_DOCS_REQ    230  /* client -> server
                                              { brainIdx 1 }
                                              one brain's commands.txt, asked
                                              for when a player opens it from
                                              the lobby. The answer streams
                                              back over CHANNEL_BULK as a
                                              BULK_KIND_BRAIN_DOCS transfer
                                              whose gen is the docs
                                              generation
                                              CTRL_LOBBY_BRAIN_ANNOUNCE
                                              carries. A request that finds
                                              the client's bulk stream busy
                                              is dropped, and the client
                                              asks again. */

/* 237: 232 to 234 are the IPv6 punch packets. */
#define PACKET_PAUSE_SET               237  /* client -> server
                                              { target 1, paused 1 }
                                              the manual pause of the bots
                                              (target 0) or of the whole
                                              game (target 1). The server
                                              refuses it from every player
                                              at present; a server pauses
                                              from its console or its own
                                              -cmd-stdin, and the change
                                              reaches every client as
                                              CTRL_PAUSE_STATE. A server
                                              older than
                                              this cannot decode it, so its
                                              command sequence for that
                                              client stops and it drops
                                              every later command from
                                              that client. No client sends
                                              it at present. */

#define PACKET_PLAYER_PAUSE            238  /* client -> server
                                              { paused 1 }
                                              a human player asking to
                                              pause the whole game (1) or
                                              to resume it (0), under the
                                              Pauses per player rules. The
                                              server answers with a command
                                              accept or reject, and a
                                              change reaches every client
                                              as CTRL_PAUSE_STATE. */

#define PACKET_LOBBY_BOT_POOL_REQ      231  /* client -> server
                                              { } (header only)
                                              the server's bot-name
                                              catalogue, asked for by a
                                              client whose own pools have
                                              another id than the one
                                              CTRL_LOBBY_BOT_POOL_INFO
                                              named. The answer streams
                                              back over CHANNEL_BULK as a
                                              BULK_KIND_BOT_POOL transfer
                                              whose gen is the catalogue
                                              id. A request that finds the
                                              client's bulk stream busy is
                                              dropped, and the client asks
                                              again. */

#define PACKET_BOT_ORDER_STATUS        239  /* Bot Host bot -> server
                                              { to, state, reason, kind, id,
                                              mx, my, eta, corners: u8 each,
                                              then x, y u8 of each corner }
                                              how a bot is getting on with
                                              a person's order
                                              (CMD_BOT_ORDER_STATUS). The
                                              server passes it to that
                                              person only. Refused from any
                                              connection that is not a Bot
                                              Host bot. */

/* The Bot Host packets take 241 to 245: 232 to 234 are the IPv6 punch
 * packets above, whose numbers the tracker shares. */
#define PACKET_BOT_TEAM_MSG            241  /* Bot Host bot -> server
                                              { textLen u8, text }
                                              a team message from a brain on
                                              a Bot Host (CMD_BOT_TEAM_MSG).
                                              Refused from any connection
                                              that is not a Bot Host bot. */

#define PACKET_BOT_STATS               242  /* Bot Host bot -> server
                                              { think stats, tier, host name }
                                              a Bot Host bot's think
                                              statistics (CMD_BOT_STATS).
                                              Refused from any connection
                                              that is not a Bot Host bot. */

/* How a Bot Host and a server find each other (bot_host_link.h). None of the
 * three belongs to a connection. */
#define PACKET_BOT_HOST_ANNOUNCE       243  /* Bot Host -> server game port
                                              { BotHostAnnounce }
                                              "I am open to take bots".
                                              Taken only from a host on the
                                              server's -bothosts list (any
                                              host when the server has a key
                                              and no list, or is in a bot
                                              pool). */
#define PACKET_BOT_HOST_QUERY          244  /* server -> Bot Host listen port
                                              { proto 1 }
                                              "do you have free slots?" The
                                              host answers with an ANNOUNCE
                                              when the server is on its
                                              --servers list or its bot
                                              pool's. */
#define PACKET_BOT_HOST_INVITE         245  /* server -> Bot Host listen port
                                              { proto 1 }
                                              "connect now": the host opens
                                              its control connection. */
/* The bot pool (bot_host_pool.h): a Bot Host or a server and the tracker.
 * None belongs to a connection, and none is built with packHeader: byte 3
 * is the pool protocol version, and no sequence follows it. */
#define PACKET_BOT_POOL_HELLO          246  /* client -> tracker */
#define PACKET_BOT_POOL_CHALLENGE      247  /* tracker -> client */
#define PACKET_BOT_POOL_REGISTER       248  /* client -> tracker */
#define PACKET_BOT_POOL_REGISTERED     249  /* tracker -> client */
#define PACKET_BOT_POOL_UPDATE         250  /* client -> tracker */
#define PACKET_BOT_POOL_UPDATE_ACK     251  /* tracker -> client */
#define PACKET_BOT_POOL_SERVERS        252  /* tracker -> Bot Host */
#define PACKET_BOT_POOL_BYE            253  /* client -> tracker */
#define PACKET_BOT_POOL_ERROR          254  /* tracker -> client */
#define PACKET_JOIN_SIGN_IN            240  /* server -> joiner
                                              { serverKey[WBN_JOIN_KEY_WIRE_LEN] }
                                              answer to a rejoin JOIN into
                                              a locked game whose rejoin
                                              record is a WinBolo.net
                                              signed-in player, from an
                                              address that is not the
                                              record's. Nobody is seated.
                                              The joiner gets a player_key
                                              for serverKey and sends the
                                              JOIN again with the key. The
                                              server checks the key on its
                                              WinBolo.net worker and sends
                                              this packet again while the
                                              check runs. Sent only to a
                                              JOIN with
                                              JOIN_FLAG_SIGN_IN_FIRST. */

#ifndef GAME_VOTE_KIND_BACK_TO_LOBBY
#define GAME_VOTE_KIND_BACK_TO_LOBBY  1
#define GAME_VOTE_KIND_SURRENDER      2

#define GAME_VOTE_TOGGLE_NO          0
#define GAME_VOTE_TOGGLE_YES         1
#define GAME_VOTE_TOGGLE_OPEN_ONLY   2

#define GAME_VOTE_ACTIVE_NONE        0
#define GAME_VOTE_ACTIVE_RUNNING     1
#define GAME_VOTE_ACTIVE_PASSED      2
#define GAME_VOTE_ACTIVE_FAILED      3
#define GAME_VOTE_ACTIVE_CANCELLED   4

#define GAME_VOTE_TRIGGER_MANUAL          0
#define GAME_VOTE_TRIGGER_BASE_MONOPOLY   1
#define GAME_VOTE_TRIGGER_POST_SURRENDER  2
#endif

/* Vote timeout in seconds */
#define GAME_VOTE_DEADLINE_SECONDS  30

/* Grace period after a vote becomes unanimous before the effect
 * fires. Voters can change their mind during this window. */
#define GAME_VOTE_PASS_GRACE_SECONDS 5

/* Percentage of eligible YES votes needed for a vote to pass.
 * Compared as `yesCount * 100 >= eligibleCount * PCT_x100`, so
 * fractional percentages like 50.1 are expressed by multiplying
 * by 10 (e.g. 50.1 → 501 with PCT_DENOM=1000). For now we ship
 * exact unanimity. */
#define GAME_VOTE_PASS_PCT_NUM    100
#define GAME_VOTE_PASS_PCT_DENOM  100

/* LobbySettingType (LST_*) lives in public/wire_limits.h so the GUI
 * lobby can reach the enum without including internal/netpacks.h —
 * same pattern as LOBBY_LOCK_* and LOBBY_TIME_MINUTES_*.
 *
 * allowNewPlayers stays on PACKET_LOCK_TOGGLE — not duplicated here.
 * serverLocks is read-only (CLI on bolod) — no SET_SETTING for it. */

/* LST_TIME_MINUTES accepted range: 1..4320 minutes (72 hours).
 * Defended at the wire so downstream ticks arithmetic
 * (minutes * 60 * GAME_NUMGAMETICKS_SEC) can't be coaxed
 * toward int32_t overflow by a malicious client.
 * LOBBY_TIME_MINUTES_MIN/MAX are in public/wire_limits.h so the
 * GUI lobby can pre-validate before sending. */
static inline bool lobbyTimeMinutesIsValid(uint16_t minutes) {
    return minutes >= LOBBY_TIME_MINUTES_MIN &&
           minutes <= LOBBY_TIME_MINUTES_MAX;
}

/* Callback shape matching transportUdpServerGetPlayerName so the
 * ADD_BOT / BOT_CONFIG handlers can pass it through verbatim. May
 * return NULL for slots without a connected player; lobbyBotNameAcceptable
 * skips NULL returns rather than treating them as collisions. */
typedef const char *(*LobbyBotNameLookupFn)(BYTE slot);

/* Validate + uniqueness-check a candidate bot name from the wire.
 *
 * Pure: no globals, no I/O. Callers handle the empty-name branch
 * externally (ADD_BOT falls through to "Bot N" pool naming;
 * BOT_CONFIG treats empty nameLen as "no name change"), so rawName
 * is expected to be non-empty.
 *
 * Step 1: playerNameValidate(rawName -> validatedOut). On failure,
 * writes *validateErrOut (if non-NULL) and returns false.
 *
 * Step 2: uniqueness — for each j in [0, MAX_TANKS) with j != skipSlot,
 * fetch getName(j) and compare via playerNameCompare. A NULL return
 * from getName means "no player in that slot" and is skipped. On a
 * match, writes *collisionSlotOut (if non-NULL) and returns false.
 *
 * skipSlot: pass the bot's own slot from BOT_CONFIG so a no-op or
 * normalization-preserving rename doesn't self-collide. ADD_BOT
 * passes -1 (or any out-of-range index) so every slot participates.
 *
 * Returns true if the name is acceptable. validateErrOut /
 * collisionSlotOut are not touched on the success path; on failure
 * exactly one of them is written (validator failures don't reach
 * the uniqueness loop). */
static inline bool lobbyBotNameAcceptable(
    const char *rawName,
    char *validatedOut, size_t validatedOutSize,
    int skipSlot,
    LobbyBotNameLookupFn getName,
    PlayerNameValidationError *validateErrOut,
    int *collisionSlotOut) {
    PlayerNameValidationError err = PLAYER_NAME_OK;
    if (!playerNameValidate(rawName, validatedOut, validatedOutSize, &err)) {
        if (validateErrOut) *validateErrOut = err;
        return false;
    }
    if (getName != NULL) {
        BYTE j;
        for (j = 0; j < MAX_TANKS; j++) {
            if ((int)j == skipSlot) continue;
            const char *other = getName(j);
            if (other != NULL &&
                playerNameCompare(other, validatedOut) == 0) {
                if (collisionSlotOut) *collisionSlotOut = (int)j;
                return false;
            }
        }
    }
    return true;
}

/* Reject reason codes. Carried in PACKET_LOBBY_MAP_UPLOAD_ACK and
 * in CTRL_COMMAND_REJECTED control events. */
#define LOBBY_REJECT_NOT_HOST          1   /* sender lacks authority */
#define LOBBY_REJECT_LOCKED            2   /* setting is in serverLocks bitmask */
#define LOBBY_REJECT_INVALID           3   /* malformed payload / out-of-range value */
#define LOBBY_REJECT_UPLOAD_BUSY       4   /* another client's map upload is in flight */
#define LOBBY_REJECT_UPLOAD_DISABLED   5   /* host disabled map uploads */
#define LOBBY_REJECT_UPLOAD_LIMIT_HIT  6   /* per-map storage cap reached */
#define LOBBY_REJECT_COOLDOWN          7   /* per-client request cooldown active */
#define LOBBY_REJECT_NAME_TAKEN        8   /* a script of that name is in a
                                            * higher-precedence directory */
#define LOBBY_REJECT_TIMEOUT           9   /* client-side only: no reply from
                                            * the server in time; retrying is
                                            * the fix, not a different file */

/* Alliance update event types */
#define ALLIANCE_EVENT_REQUEST  0
#define ALLIANCE_EVENT_ACCEPT   1
#define ALLIANCE_EVENT_LEAVE    2
#define ALLIANCE_EVENT_RESET    3   /* full per-player ally bitmap; CTRL_ALLIANCE_RESET */

/* Magic bytes for new protocol packets */
#define BOLO_NEW_MAGIC_0  'W'
#define BOLO_NEW_MAGIC_1  'B'

/* Wire packet header layout (8 bytes):
 *   [magic0 1][magic1 1][packetType 1][reserved 1][sequence 4]
 * Used by every packet type below; client_net.c builds packets
 * directly and transport_local.c decodes them, so the constant
 * is exposed here rather than buried in transport_udp_internal.h. */
#define PACKET_HEADER_SIZE 8

/* PACKET_MAX_PLAYER_NAME lives in public/wire_limits.h (included above
 * via the file-top include list) alongside PACKET_MAX_CHAT_MESSAGE. */

/* Maximum compressed map size (zlib over bases + pills + starts + 256x256). The map
 * streams on CHANNEL_BULK (no per-chunk packet), but this still bounds the blob
 * the sender stages and the receiver allocates. */
#define MAP_DOWNLOAD_MAX_SIZE 65536

/* Number of redundant inputs per packet (for packet loss) — each input
 * rides in 4 consecutive 50/s packets (2 new inputs per packet), so a
 * 3-packet loss burst no longer starves the server's input queue */
#define INPUT_REDUNDANCY_COUNT 8

/* Client timeout in ticks (20 seconds at 50 ticks/sec) */
#define CLIENT_TIMEOUT_TICKS 1000

/* Ping interval in ticks (~0.4 seconds at the 50 Hz game-tick clock) */
#define PING_INTERVAL_TICKS 20

/* How long a scenario-list request stays in flight before the client gives up
 * on it (~5 seconds at 50 ticks/sec). The response carries nothing to tell a
 * stale chunk from a current one, so being in flight is what makes a chunk the
 * client's; this is what ends that when the answer never arrives, so the
 * chooser can ask again. */
#define LOBBY_SCENARIO_LIST_TIMEOUT_TICKS 250

#define INFOREQUESTHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_INFOREQUEST }
#define TOKENHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_TOKEN }
#define DATAHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_DATA }
#define GENERICHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION }
#define MESSAGEHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_MESSAGE }
#define MESSAGEHEADER_ALLPLAYERS { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_MESSAGE_ALL_PLAYERS }
#define POSHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPOSITION_DATA }
#define VALIDHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_VALID }
#define INVALIDHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_INVALID }
#define TIMEHEADER { { {'B','o','l','o'}, BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_TIMERESPONSE }, 0, 0 }
#define CLIENTHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOCLIENT_DATA }
#define SEVERMSGHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOSERVERMESSAGE }
#define ALLOWPLAYERSHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOALLOWNEWPLAYERS }
#define DISALLOWPLAYERSHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLONOALLOWNEWPLAYERS }
#define REQUESTHEADER { { {'B','o','l','o'}, BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOREJOINREQUEST }, 0 }
#define LGMRETURNHEADER { { {'B','o','l','o'}, BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOLGMRETURN }, 0, 0, 0 }
#define LGMWORKINGHEADER { { {'B','o','l','o'}, BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOPACKET_LGM_OUTWORKING }, 0, 0, 0, 0, 0 }

#define STARTREQUESTHEADER { 'B','o','l','o', BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLOREQUEST_STARTPOS }
#define STARTRESPONSEHEADER { { {'B','o','l','o'}, BOLO_VERSION_MAJOR, BOLO_VERSION_MINOR, BOLO_VERSION_REVISION, BOLORESPONSE_STARTPOS }, 0, 0, 0, 0, 0 }

/* Size of the request packet */
#define BOLOPACKET_REQUEST_SIZE 8
/* position of the request/response part */
#define BOLOPACKET_REQUEST_TYPEPOS 7

/* Size of the mandatory token packet data */
#define BOLOPACKET_MAND_DATA 17

/* Optional Data in the data packets */
#define BOLO_PACKET_MAPDATA 10
#define BOLO_PACKET_SHELLDATA 11
#define BOLO_PACKET_TKDATA 12
#define BOLO_PACKET_PNBDATA 13
#define BOLO_PACKET_MNTDATA 14
#define BOLO_PACKET_SHELLNHDATA 15
/* Game Time request/Response */
#define BOLOPACKET_TIMEREQUEST 42
#define BOLOPACKET_TIMERESPONSE 43

/* Size of the option data header */
#define BOLO_PACKET_OPTDATAHEADER 2


#define BOLO_PACKET_CRC_SIZE 2

/* Mines */
#define ALL_MINES_VISIBLE 0xC0
#define HIDDEN_MINES 0x80
/* "Bolo" string and size of */
#define BOLO_SIGNITURE "Bolo"
#define BOLO_SIGNITURE_SIZE 4

/* String displayed in single player games rather then address */
#define NET_SINGLE_PLAYER_GAME "Single Player Game\0"



#endif /* _NETPACKS_H */

