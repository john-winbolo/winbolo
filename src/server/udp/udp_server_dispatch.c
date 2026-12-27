/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          UDP Server Dispatch
 *Filename:      udp_server_dispatch.c
 *Author:        John Morrison
 *Purpose:
 *  Every inbound packet the server parses, split out of
 *  transport_udp_server.c: the packet-type switch and one
 *  handler per packet type, reached from both the polled
 *  receive path and the recv-thread drain.
 *    - Liveness and carrier traffic: ping, the standalone
 *      channel frame, the command tick and quit.
 *    - Map traffic: the download re-ask, the live-map
 *      resync request, and the lobby map list, search,
 *      preview, use-local and upload-begin requests.
 *    - The completed round's log request.
 *    - The WinBolo.net reauth, and the two hole-punch
 *      packets the tracker path answers.
 *********************************************************/

#include <stdio.h>   /* fprintf, stderr, FILENAME_MAX */
#include <stdlib.h>  /* malloc, free */
#include <string.h>  /* memcpy, memcmp, memset, strlen, strncpy */

#include "transport_udp_internal.h"        /* packHeader, packU32, unpackU16,
                                            * unpackU32, getPacketType,
                                            * PACKET_HEADER_SIZE, UDP_MAX_PAYLOAD,
                                            * UDP_MAX_SEND,
                                            * and SDL3/SDL.h for SDL_strlen /
                                            * SDL_strlcpy / SDL_strcasecmp /
                                            * SDL_snprintf */
#include "transport_udp_server_internal.h" /* udpServer, srvSendTo, SpectatorConn,
                                            * ClientMapDownload, MAP_XFER_*,
                                            * punchQueue, PUNCH_QUEUE_SIZE,
                                            * PUNCH_BURST_PACKETS,
                                            * LOBBY_REQ_COOLDOWN_TICKS,
                                            * s_roundLogSource, s_roundLogSourceSet,
                                            * serverSendRoundLogErr, unpackConnId,
                                            * serverFindClient, serverFindSpectator,
                                            * serverDrainBulk, serverCleanupMapDownload,
                                            * serverDisconnectClient,
                                            * serverHandleJoinRequest,
                                            * serverSendJoinAccept,
                                            * serverRebaseBulkAndRearmDownload,
                                            * lobbyClientMayEdit, the five entry
                                            * points transport_udp_server.c still
                                            * owns, and via bolo_addr.h the
                                            * BoloAddr helpers the punch and
                                            * quit paths use */
#include "transport_udp.h"   /* UdpServerClient, RoundLogReadResult,
                              * ROUND_LOG_READ_OK, ROUND_LOG_READ_TOO_LARGE,
                              * lobbyAnyOtherUploadActive, uploadFilenameIsSafe */
#include "netpacks.h"        /* the PACKET_* ids the type switch reads,
                              * LOBBY_REJECT_*, ROUND_LOG_ERR_*,
                              * MAP_DOWNLOAD_MAX_SIZE */
#include "wire_limits.h"     /* LOBBY_MAP_UPLOAD_MAX_BYTES,
                              * LOBBY_PACKAGE_UPLOAD_MAX_BYTES, LOBBY_LOCK_MAP */
#include "global.h"          /* BYTE, MAX_TANKS, MAP_STR_SIZE, TRUE */
#include "bolo_map.h"        /* map, mapCreate, mapDestroy, mapGetPos,
                              * mapCalcChecksum, mapLoadCompressedMap,
                              * MAP_ARRAY_SIZE */
#include "pillbox.h"         /* pillboxes, struct pillsObj, pillsCreate,
                              * pillsDestroy, pillsExistPos */
#include "bases.h"           /* bases, basesCreate, basesDestroy, basesExistPos */
#include "starts.h"          /* starts, startsCreate, startsDestroy */
#include "client_command.h"  /* ClientCommand, CMD_CHAT */
#include "transport_command_codec.h" /* commandCodecDecode */
#include "channel_mux.h"     /* channelRecvFrame */
#include "lobby_bot_pools.h"   /* LOBBY_BOT_CATALOG_WIRE_MAX */
#include "bulk_transfer.h"   /* BulkStreamHeader, bulkSenderBusy, bulkSenderBegin,
                              * bulkReceiverInit, BULK_KIND_PREVIEW,
                              * BULK_KIND_ROUND_LOG, BULK_PATH_MAX */
#include "upload_policy.h"   /* UPLOAD_POLICY_OFF, UPLOAD_POLICY_PERSIST,
                              * SCRIPT_UPLOAD_OFF, UPLOAD_KIND_MAP / _SCRIPT */
#include "game_sim.h"        /* GameSim — serverSimGetGameSim(sim)->mp / ->pb / ->bs */
#include "server_sim.h"      /* ServerSim, ServerState, ServerMapEntry, and the sim
                              * accessors the handlers read and write */
#include "server_sim_internal.h"  /* sim->clientKnownMap, serverSimGetPillsForSlot,
                                   * serverSimGetCompressedMapFor — sim co-owner */
#include "server_sim_lifecycle.h" /* serverSimGetMapDirRoot */
#include "../sim/server_sim_shared.h" /* serverSimResolveMapPath */
#include "server_sim_scenario.h"  /* serverSimScenarioListDir, ScnDirEntry —
                                   * the scenarios this server offers, read
                                   * through the lister registered on the sim;
                                   * serverSimHasScriptUploadAccept */
#include "scenario_identity.h"     /* the scenario-list trailer and the
                                      identity the details reply carries */
#include "scenario_details.h"     /* SCN_DETAILS_MAX — the largest details
                                   * blob a DETAILS_REQ answers with */
#include "client_sim_internal.h"  /* LOBBY_MAP_LIST_MAX cap shared with the wire */
#include "../server_lifecycle.h"  /* serverInstanceRecordProbeReply */
#include "../../common/md5.h"     /* md5Compute, md5ToHex */
#include "../../common/wb_log.h"  /* WB_LOG_DEBUG / INFO / WARN, WB_LOG_CAT_NET */

/* Bounds on serving the last completed round's log (PACKET_ROUND_LOG_REQ).
 * The BulkSender's busy guard is per peer, so it bounds one client's byte
 * stream and nothing else: every client has its own sender holding its own
 * malloc'd copy of the blob, and sixteen simultaneous requests would be
 * sixteen simultaneous transfers. The concurrency cap is what supplies the
 * fleet-wide bound the guard does not (worst case 2 x ROUND_LOG_MAX_BYTES
 * resident); the interval and the per-round attempt ceiling bound how often
 * one client can ask. */
#define ROUND_LOG_MAX_CONCURRENT  2
#define ROUND_LOG_MIN_REQ_TICKS   100  /* 2s at 50 Hz, between requests */
#define ROUND_LOG_MAX_ATTEMPTS    3    /* transfers started per client, per round */

/* Minimum interval between map-download re-asks from one client.
 *
 * A re-ask is the most expensive thing one small datagram can ask this server
 * to do: it recompresses that slot's whole copy of the terrain, re-sends
 * JOIN_ACCEPT and re-bases the bulk channel, then streams the map again. The
 * first READY of a download is not a re-ask and is never held off — this
 * bounds only the restart path.
 *
 * It has to sit *under* the honest client's fastest re-ask, not outside it.
 * A client whose stream head was consumed before its buffers existed sees no
 * progress while the server thinks it is streaming, so its watchdog re-asks on
 * the short MAP_DL_READY_RESEND_TICKS threshold (~1s) and every one of those
 * lands here on the restart path. Holding those off would drop half of a
 * recovery the client only gets MAP_DL_MAX_RESTARTS attempts at — the wedge
 * this path exists to clear. Half a second serves every one of them and still
 * takes a client that asks in a tight loop from hundreds of restarts a second
 * down to two. */
#define MAP_REASK_MIN_TICKS 25  /* 0.5s at 50 Hz, between re-asks */

static void handlePing(ServerSim *sim, uint8_t *buf, int len,
                       BoloAddr *fromAddr) {
    serverHandlePing(buf, len, fromAddr);
    /* Spectators aren't in clients[]; refresh their liveness too. */
    {
        int sIdx = serverFindSpectator(fromAddr);
        if (sIdx >= 0) {
            udpServer.spectators[sIdx].lastReceivedTick = udpServer.tickCount;
        }
    }
}

static void handleChannel(ServerSim *sim, uint8_t *buf, int len,
                          BoloAddr *fromAddr) {
    /* Standalone channel frame (client → server, sent when no input
     * rides this tick).  Body is one frame directly after the header. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0) {
        if (serverBotHostHandleChannel(buf, len, fromAddr)) return;
        /* Spectator acks ride the same standalone-frame path; consume
         * them into the spectator's own mux.  No bulk-receive drain —
         * a spectator never uploads. */
        int sIdx = serverFindSpectator(fromAddr);
        if (sIdx >= 0) {
            udpServer.spectators[sIdx].lastReceivedTick = udpServer.tickCount;
            channelRecvFrame(&udpServer.spectators[sIdx].channelMux,
                             buf + PACKET_HEADER_SIZE,
                             len - PACKET_HEADER_SIZE);
        }
        return;
    }
    udpServer.clients[clientIdx].lastReceivedTick = udpServer.tickCount;
    if (channelRecvFrame(&udpServer.channelMux[clientIdx],
                         buf + PACKET_HEADER_SIZE,
                         len - PACKET_HEADER_SIZE) >= 0) {
        udpServer.channelFramesRx[clientIdx]++;
        serverDrainBulk(sim, clientIdx);
    }
}

static void handleCommandTick(ServerSim *sim, uint8_t *buf, int len,
                              BoloAddr *fromAddr) {
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0) {
        /* A tankless spectator may send CMD_CHAT — and nothing else,
         * and only while the server is in lobby/countdown. This branch
         * is the hard isolation boundary: a viewer has no slot or sim
         * state to mutate, so a decoded command of any other type is
         * dropped here. The cmdSeq dedup mirrors the player path so the
         * spectator's reliable carrier acks and retransmits coherently. */
        int sIdx = serverFindSpectator(fromAddr);
        if (sIdx < 0) return;
        SpectatorConn *sp = &udpServer.spectators[sIdx];
        ServerState st = serverSimGetState(sim);
        bool lobbyish =
            (st == serverStateLobby || st == serverStateCountdown);
        sp->lastReceivedTick = udpServer.tickCount;
        if (len < PACKET_HEADER_SIZE + 1) return;
        uint8_t scount = buf[PACKET_HEADER_SIZE];
        size_t spos = PACKET_HEADER_SIZE + 1;
        for (uint8_t i = 0; i < scount; i++) {
            if (spos + 2 > (size_t)len) break;
            uint16_t entryLen = unpackU16(buf + spos);
            spos += 2;
            if (spos + entryLen > (size_t)len) break;
            ClientCommand cmd;
            if (!commandCodecDecode(buf + spos, entryLen, &cmd)) {
                spos += entryLen;
                continue;
            }
            spos += entryLen;
            if (cmd.cmdSeq <= sp->inboundCmdSeq) continue;
            if (cmd.cmdSeq != sp->inboundCmdSeq + 1) continue;
            sp->inboundCmdSeq = cmd.cmdSeq;
            if (cmd.type == CMD_CHAT && lobbyish) {
                serverSimReceiveSpectatorChat(sim, (uint8_t)sIdx,
                                              cmd.u.chat.body,
                                              cmd.u.chat.bodyLen);
            }
        }
        uint8_t sackBuf[PACKET_HEADER_SIZE + 4];
        packHeader(sackBuf, PACKET_COMMAND_ACK, sp->outSequence++);
        packU32(sackBuf + PACKET_HEADER_SIZE, sp->inboundCmdSeq);
        srvSendTo(sackBuf, sizeof(sackBuf), &sp->addr);
        return;
    }
    UdpServerClient *client = &udpServer.clients[clientIdx];
    /* A command datagram is traffic like an input or a ping, so refresh the
     * liveness clock here — before the length check, so a packet that fails to
     * parse still counts as the client being alive. Without it a client whose
     * only traffic is commands ages toward the timeout while it is talking to
     * us. Same placement as the spectator branch above. */
    client->lastReceivedTick = udpServer.tickCount;
    if (len < PACKET_HEADER_SIZE + 1) return;
    uint8_t count = buf[PACKET_HEADER_SIZE];
    size_t pos = PACKET_HEADER_SIZE + 1;
    for (uint8_t i = 0; i < count; i++) {
        if (pos + 2 > (size_t)len) break;
        uint16_t entryLen = unpackU16(buf + pos);
        pos += 2;
        if (pos + entryLen > (size_t)len) break;
        ClientCommand cmd;
        if (!commandCodecDecode(buf + pos, entryLen, &cmd)) {
            pos += entryLen;
            continue;
        }
        pos += entryLen;
        if (cmd.cmdSeq <= client->inboundCmdSeq) continue;
        if (cmd.cmdSeq != client->inboundCmdSeq + 1) continue;
        if (client->botSlot) {
            client->inboundCmdSeq = cmd.cmdSeq;
            /* While the bots or the game are paused no brain thinks, so a
             * hosted bot's chat, ping and team messages (sent before its
             * host saw the pause) are dropped; they are still acked. Its
             * think stats are kept. */
            if (serverSimGetPauseFlags(sim) != 0 &&
                (cmd.type == CMD_CHAT || cmd.type == CMD_PING ||
                 cmd.type == CMD_BOT_TEAM_MSG)) {
                continue;
            }
            /* A Bot Host bot sends what an in-process bot queues: chat, a
             * smart ping, its team messages and its think stats. */
            switch (cmd.type) {
            case CMD_CHAT:
                (void)serverSimApplyCommand(sim, clientIdx, &cmd);
                break;
            case CMD_PING:
                if (serverBotSlotPingAllowed(sim, clientIdx)) {
                    (void)serverSimApplyCommand(sim, clientIdx, &cmd);
                }
                break;
            case CMD_BOT_TEAM_MSG:
                cmd.u.botTeamMsg.text[sizeof(cmd.u.botTeamMsg.text) - 1] = '\0';
                serverBotSlotTeamMsg(sim, clientIdx, cmd.u.botTeamMsg.text);
                break;
            case CMD_BOT_STATS:
                serverBotSlotStats(sim, clientIdx, &cmd.u.botStats);
                break;
            default:
                break;
            }
            continue;
        }
        /* Only a Bot Host bot connection sends these. */
        if (cmd.type == CMD_BOT_TEAM_MSG || cmd.type == CMD_BOT_STATS) {
            client->inboundCmdSeq = cmd.cmdSeq;
            continue;
        }
        (void)serverSimApplyCommand(sim, clientIdx, &cmd);
        client->inboundCmdSeq = cmd.cmdSeq;
    }
    uint8_t ackBuf[PACKET_HEADER_SIZE + 4];
    packHeader(ackBuf, PACKET_COMMAND_ACK, client->outSequence++);
    packU32(ackBuf + PACKET_HEADER_SIZE, client->inboundCmdSeq);
    srvSendTo(ackBuf, sizeof(ackBuf), &client->addr);
}

static void handleQuit(ServerSim *sim, uint8_t *buf, int len,
                       BoloAddr *fromAddr) {
    int clientIdx = serverFindClient(fromAddr);
    char fromText[BOLO_ADDR_STR_LEN];
    boloAddrFormat(fromAddr, fromText, sizeof(fromText));
    WB_LOG_INFO(WB_LOG_CAT_NET,
        "PACKET_QUIT from %s clientIdx=%d",
        fromText, clientIdx);
    if (clientIdx >= 0 && udpServer.clients[clientIdx].botSlot) {
        serverBotSlotLost(sim, clientIdx, "quit");
        return;
    }
    if (clientIdx >= 0) {
        serverCleanupMapDownload(clientIdx);
        serverDisconnectClient(sim, clientIdx, TRUE);
        serverSimRemovePlayer(sim, (BYTE)clientIdx);
        /* Broadcast lobby update if in lobby/countdown state */
        if (serverSimIsLobbyEnabled(sim) &&
            (serverSimGetState(sim) == serverStateLobby || serverSimGetState(sim) == serverStateCountdown)) {
            serverSimPublishLobbySlot(sim, (BYTE)clientIdx);
        }
    }
}

static void handleMapDlReady(ServerSim *sim, uint8_t *buf, int len,
                             BoloAddr *fromAddr) {
    /* Client's join-download buffers are armed (its JOIN_ACCEPT
     * landed). Body: [connId u64]. First ask for an armed-but-unbegun
     * download simply releases it (serverBeginMapTransferIfReady).
     * A re-ask while a stream is — or already was — in flight means
     * the client cannot complete that stream (its head was consumed
     * before the buffers existed, or the transfer finished into a
     * receiver that had been reset mid-body): the channel has acked
     * those bytes, so only a full restart behind a CHANNEL_BULK
     * re-base can deliver the map again. connId must match the slot's
     * so an address-spoofed READY can't reset a healthy client's
     * transfer or re-gate its snapshots. A resync in flight is left
     * alone — it owns the channel, and its own request/stall machinery
     * recovers it. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx >= 0 && len >= PACKET_HEADER_SIZE + 8) {
        uint64_t reqConnId = unpackConnId(buf + PACKET_HEADER_SIZE);
        UdpServerClient *cl = &udpServer.clients[clientIdx];
        ClientMapDownload *dl = &udpServer.mapDownload[clientIdx];
        if (cl->connId != 0 && reqConnId != cl->connId) return;
        cl->lastReceivedTick = udpServer.tickCount;
        if (dl->xferKind == MAP_XFER_RESYNC || dl->resyncInProgress) {
            return;
        }
        if (dl->xferKind == MAP_XFER_DOWNLOAD && !dl->xferBegun) {
            dl->readySeen = TRUE;
        } else if (udpServer.mapReaskSeen[clientIdx] &&
                   (uint32_t)(udpServer.tickCount -
                              udpServer.mapReaskLastTick[clientIdx]) <
                       MAP_REASK_MIN_TICKS) {
            /* Inside the interval: drop it. The client's own watchdog
             * asks again after its resend window, and that ask lands
             * outside this one. Nothing is sent back — a re-ask has no
             * reply of its own, and answering would hand back a second
             * datagram for the one that was refused. */
            udpServer.mapReaskThrottled[clientIdx]++;
            WB_LOG_DEBUG(WB_LOG_CAT_NET,
                "MAP_DL_READY re-ask slot=%d inside the %d-tick "
                "interval -> throttled (%u so far)",
                clientIdx, MAP_REASK_MIN_TICKS,
                (unsigned)udpServer.mapReaskThrottled[clientIdx]);
        } else {
            /* Stamp for every re-ask the server acts on, so the
             * interval measures from the last restart it actually
             * paid for. */
            udpServer.mapReaskSeen[clientIdx] = true;
            udpServer.mapReaskLastTick[clientIdx] = udpServer.tickCount;
            /* Restart from this slot's own copy of the terrain rather
             * than from whatever the shared staging buffer happens to
             * hold: serverInitMapDownload copies staging, and staging
             * carries the blob of whichever slot joined or resynced
             * last. So recompress this slot's copy into staging, then
             * re-send JOIN_ACCEPT so the size the client expects
             * matches the blob it is about to be sent — the client
             * drops a stream whose header size disagrees with the size
             * its accept carried, so a restart off another slot's blob
             * leaves it stuck on "Downloading map" instead of
             * recovering it. Staging, then accept, then re-arm, the
             * same order transportUdpServerOnLobbyMapChange uses. A
             * compress that will not fit the wire size leaves staging's
             * size alone and restarts exactly as before. */
            int mapLen = serverSimGetCompressedMapFor(
                sim, (BYTE)clientIdx, udpServer.compressedMap,
                (int)sizeof(udpServer.compressedMap));
            WB_LOG_INFO(WB_LOG_CAT_NET,
                "MAP_DL_READY re-ask slot=%d (kind=%d begun=%d "
                "complete=%d) -> restarting download",
                clientIdx, (int)dl->xferKind, (int)dl->xferBegun,
                (int)dl->downloadComplete);
            if (mapLen > 0 && mapLen <= (int)MAP_DOWNLOAD_MAX_SIZE) {
                udpServer.compressedMapSize = (uint32_t)mapLen;
                serverSendJoinAccept(clientIdx, sim,
                                     &udpServer.clients[clientIdx].addr);
            }
            serverRebaseBulkAndRearmDownload(clientIdx);
            dl->readySeen = TRUE;
        }
    }
}

static void handleMapResyncRequest(ServerSim *sim, uint8_t *buf, int len,
                                   BoloAddr *fromAddr) {
    /* Client detected its terrain diverged (a dropped EVENT_MAP_CHANGE)
     * and asks for a fresh copy of the live map. Body: [resyncGen u32].
     * Only an established slot may ask — this is a data re-send the
     * client is already entitled to, not a state assertion.
     *
     * The compress + queue-cut must be atomic w.r.t. serverSimTick:
     * if a sim tick assigned a new EVENT_MAP_CHANGE a seq between the
     * compress and the cut, that change would be both baked into the
     * blob AND retained at seq >= cut, and apply twice. Packet handling
     * and the sim tick run on the same thread (the recv thread only
     * enqueues raw datagrams into recvQueue; serverProcessPacket and
     * serverSimTick are both driven from the timer/drain thread), so a
     * synchronous handler is naturally atomic. Keep it synchronous. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx >= 0 && len >= PACKET_HEADER_SIZE + 4) {
        uint32_t reqGen = unpackU32(buf + PACKET_HEADER_SIZE);
        ClientMapDownload *dl = &udpServer.mapDownload[clientIdx];

        udpServer.clients[clientIdx].lastReceivedTick = udpServer.tickCount;

        if (dl->resyncInProgress) {
            /* Idempotent: a resync is already armed/in-flight for this
             * slot. Do NOT re-compress or re-cut — re-cutting would
             * advance ackedSeq past changes enqueued since the first cut
             * and drop them (the exact desync this recovers from). The
             * bulk channel retransmits its own unacked segments, so
             * there is nothing to re-poke. */
        } else {
            /* Idle slot: compress this slot's copy of the terrain into
             * its download buffer — the client is asking for the map
             * it was given, not some other slot's — cut the map-event
             * queue so the blob and the queue can't both carry the
             * same change, then arm a resync transfer.
             * It begins on CHANNEL_BULK once the channel is idle
             * (serverServiceMapTransfer) and rides the snapshot trailer. */
            int mapLen = serverSimGetCompressedMapFor(
                sim, (BYTE)clientIdx, udpServer.compressedMap,
                (int)sizeof(udpServer.compressedMap));
            if (mapLen > 0 && mapLen <= (int)MAP_DOWNLOAD_MAX_SIZE) {
                udpServer.compressedMapSize = (uint32_t)mapLen;
                if (dl->compressedMap != NULL) free(dl->compressedMap);
                dl->compressedMap = (BYTE *)malloc(udpServer.compressedMapSize);
                memcpy(dl->compressedMap, udpServer.compressedMap,
                       udpServer.compressedMapSize);
                dl->mapSize = udpServer.compressedMapSize;
                /* The cut: the blob carries every change up to
                 * nextSeq-1, so empty the queue. Changes during the
                 * transfer land at seq >= nextSeq and are held by the
                 * send gate until completion. */
                udpServer.mapEventQueues[clientIdx].ackedSeq =
                    udpServer.mapEventQueues[clientIdx].nextSeq;
                dl->resyncGen = reqGen;
                dl->resyncInProgress = TRUE;
                /* Tag map-change events sent from here on with this
                 * request's generation. The client drops any map event
                 * tagged older than the generation it installs, so a
                 * stale change still in flight on the channel can't
                 * apply on top of the freshly downloaded blob. */
                udpServer.mapGen[clientIdx] = reqGen;
                /* Arm the resync stream (downloadComplete stays true for
                 * this established slot — only resyncInProgress gates the
                 * held map events). */
                dl->xferKind = MAP_XFER_RESYNC;
                dl->xferBegun = false;
                dl->xferStartSeq = 0;
                dl->xferEndSeq = 0;

                /* Self-check: the blob the client will install must
                 * round-trip back to this slot's copy of the terrain
                 * and its record of the pill squares — the same two the
                 * snapshot header's checksum is stamped from. If it
                 * doesn't, the client can never match that checksum and
                 * loops resync requests until it self-kicks, so decode
                 * the blob into scratch structures and compare
                 * tile-for-tile against that copy. The pill list
                 * follows the same rule as the terrain: the check is
                 * against what the client was actually given, not
                 * against the live state, because comparing against the
                 * live map would report a difference on every resync
                 * from a culled slot, whose copy lags the live map by
                 * design. The live map and pill list are used only for
                 * a slot with no records bound. Resyncs are infrequent;
                 * the cost is acceptable for the diagnosis. */
                {
                    map *known = sim->clientKnownMap[clientIdx] != NULL
                                     ? &sim->clientKnownMap[clientIdx]
                                     : &serverSimGetGameSim(sim)->mp;
                    struct pillsObj slotPills;
                    pillboxes slotPb = &slotPills;
                    bool useSlotPills =
                        serverSimGetPillsForSlot(sim, (BYTE)clientIdx,
                                                 &slotPills);
                    pillboxes *knownPb = useSlotPills
                                     ? &slotPb
                                     : &serverSimGetGameSim(sim)->pb;
                    uint16_t knownSum = mapCalcChecksum(known,
                                           &serverSimGetGameSim(sim)->bs,
                                           knownPb);
                    map rtMap; pillboxes rtPb; bases rtBs; starts rtSs;
                    mapCreate(&rtMap);
                    pillsCreate(&rtPb);
                    basesCreate(&rtBs);
                    startsCreate(&rtSs);
                    if (mapLoadCompressedMap(&rtMap, &rtPb, &rtBs, &rtSs,
                                             udpServer.compressedMap, mapLen)) {
                        uint16_t rtSum = mapCalcChecksum(&rtMap, &rtBs, &rtPb);
                        if (rtSum != knownSum) {
                            /* Dedupe: an unconverged divergence repeats on every
                             * resync request and floods the log. Dump full per-tile
                             * detail only when the (copy,blob) checksum pair changes;
                             * identical repeats get one concise line. The state is
                             * process-wide and this runs on the single drain thread. */
                            static uint32_t s_lastResyncDiffSig = 0xFFFFFFFFu;
                            uint32_t sig = ((uint32_t)knownSum << 16) | (uint32_t)rtSum;
                            const char *mapName = serverSimGetMapName(sim);
                            if (sig == s_lastResyncDiffSig) {
                                WB_LOG_WARN(WB_LOG_CAT_NET,
                                    "map resync still not converging on '%s' "
                                    "(client copy sum=%u blob sum=%u, client %d gen=%u) - detail suppressed",
                                    mapName, (unsigned)knownSum, (unsigned)rtSum,
                                    clientIdx, (unsigned)reqGen);
                            } else {
                                bases *liveBs = &serverSimGetGameSim(sim)->bs;
                                int diffs = 0, realDiffs = 0, shown = 0, xx, yy;
                                s_lastResyncDiffSig = sig;
                                for (yy = 0; yy < MAP_ARRAY_SIZE; yy++) {
                                    for (xx = 0; xx < MAP_ARRAY_SIZE; xx++) {
                                        BYTE kv = mapGetPos(known, (BYTE)xx, (BYTE)yy);
                                        BYTE rv = mapGetPos(&rtMap, (BYTE)xx, (BYTE)yy);
                                        if (kv != rv) {
                                            /* Terrain under a base/pill is folded to ROAD
                                             * by the checksum (it is not authoritative), so
                                             * such a tile can never be the real cause of
                                             * non-convergence — flag it benign. */
                                            bool onBase = (basesExistPos(liveBs, (BYTE)xx, (BYTE)yy) ||
                                                           basesExistPos(&rtBs, (BYTE)xx, (BYTE)yy));
                                            bool onPill = (pillsExistPos(knownPb, (BYTE)xx, (BYTE)yy) ||
                                                           pillsExistPos(&rtPb, (BYTE)xx, (BYTE)yy));
                                            diffs++;
                                            if (!onBase && !onPill) { realDiffs++; }
                                            if (shown < 8) {
                                                WB_LOG_WARN(WB_LOG_CAT_NET,
                                                    "map resync blob diff @(%d,%d) "
                                                    "clientcopy=%s(%u) roundtrip=%s(%u) [%s] map='%s'",
                                                    xx, yy,
                                                    resyncTerrainName(kv), (unsigned)kv,
                                                    resyncTerrainName(rv), (unsigned)rv,
                                                    onBase ? "base" : (onPill ? "pill" : "REAL"),
                                                    mapName);
                                                shown++;
                                            }
                                        }
                                    }
                                }
                                WB_LOG_WARN(WB_LOG_CAT_NET,
                                    "map resync blob does NOT round-trip on '%s': "
                                    "%d differing tile(s) (%d genuine, %d under base/pill fixup) "
                                    "(client copy sum=%u blob sum=%u) - %s",
                                    mapName, diffs, realDiffs, diffs - realDiffs,
                                    (unsigned)knownSum, (unsigned)rtSum,
                                    realDiffs ? "client cannot converge"
                                              : "benign structure fixup only");
                            }
                        }
                    } else {
                        WB_LOG_WARN(WB_LOG_CAT_NET,
                            "map resync blob failed self-check decode (gen=%u, %d bytes)",
                            (unsigned)reqGen, mapLen);
                    }
                    mapDestroy(&rtMap);
                    pillsDestroy(&rtPb);
                    basesDestroy(&rtBs);
                    startsDestroy(&rtSs);
                    WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                                    "[UDP SERVER] Client %d map resync gen=%u (%d bytes) clientcopysum=%u",
                                    clientIdx, reqGen, mapLen, (unsigned)knownSum);
                }
            } else {
                WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                                "[UDP SERVER] Client %d map resync: compress failed (%d)",
                                clientIdx, mapLen);
            }
        }
    }
}

static void handleLobbyMapListReq(ServerSim *sim, uint8_t *buf, int len,
                                  BoloAddr *fromAddr) {
    /* [header 8] [pathLen 1] [path N] — any lobby client may
     * ask. Response is sent back to the requester only
     * (wire-only handshake per ARCHITECTURE.md §"Load-bearing
     * wire-only exceptions"). */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby ||
        len < PACKET_HEADER_SIZE + 1) return;
    if (udpServer.clientReqCooldownTicks[clientIdx] > 0) return;
    udpServer.clientReqCooldownTicks[clientIdx] = LOBBY_REQ_COOLDOWN_TICKS;
    uint8_t pathLen = buf[PACKET_HEADER_SIZE];
    if (pathLen > 255 ||
        len < PACKET_HEADER_SIZE + 1 + pathLen) return;
    char relPath[256];
    memset(relPath, 0, sizeof(relPath));
    if (pathLen > 0) {
        memcpy(relPath, buf + PACKET_HEADER_SIZE + 1, pathLen);
    }

    bool safe = true;
    if (relPath[0] == '/' || relPath[0] == '\\') safe = false;
    else if (relPath[0] != '\0' && relPath[1] == ':') safe = false;
    else {
        for (const char *s = relPath; *s;) {
            if (s[0] == '.' && s[1] == '.' &&
                (s[2] == '\0' || s[2] == '/' || s[2] == '\\')) {
                safe = false; break;
            }
            while (*s && *s != '/' && *s != '\\') s++;
            while (*s == '/' || *s == '\\') s++;
        }
    }

    /* Cap matches LOBBY_MAP_LIST_MAX on the client so a
     * directory's full content survives end-to-end. Stack-
     * resident; each ServerMapEntry is ~152 bytes → ~76 KB,
     * fine for any normal thread stack. */
    ServerMapEntry entries[LOBBY_MAP_LIST_MAX];
    int got = -1;
    if (safe) {
        got = serverSimEnumerateMapDir(sim,
            relPath[0] == '\0' ? NULL : relPath,
            entries, LOBBY_MAP_LIST_MAX);
    }
    if (got < 0) got = 0;

    /* Chunked send: each frame fits in UDP_MAX_SEND and
     * carries [header][pathLen][path][final][count][entries],
     * each entry [nameLen 1][name M][isFolder 1][modTime 8 BE]
     * [scripted 1]. Last chunk sets final=1; empty result is a
     * single chunk with count=0, final=1. Lost final-chunk
     * failure mode is accepted — chooser shows a partial list
     * until next req. */
    uint8_t rsp[UDP_MAX_PAYLOAD];
    int i = 0;
    do {
        int rpos = PACKET_HEADER_SIZE;
        packHeader(rsp, PACKET_LOBBY_MAP_LIST_RSP, 0);
        rsp[rpos++] = pathLen;
        if (pathLen > 0) {
            memcpy(rsp + rpos, relPath, pathLen);
            rpos += pathLen;
        }
        int finalPos = rpos;
        rsp[rpos++] = 0;
        int countPos = rpos;
        rsp[rpos++] = 0;
        int written = 0;
        for (; i < got; i++) {
            int nameLen = (int)SDL_strlen(entries[i].name);
            if (nameLen > 127) nameLen = 127;
            if (rpos + 1 + nameLen + 1 + 8 + 1 > UDP_MAX_SEND) break;
            rsp[rpos++] = (uint8_t)nameLen;
            memcpy(rsp + rpos, entries[i].name, nameLen);
            rpos += nameLen;
            rsp[rpos++] = entries[i].isFolder ? 1 : 0;
            uint64_t mt = (uint64_t)entries[i].modTime;
            for (int b = 7; b >= 0; b--) {
                rsp[rpos++] = (uint8_t)((mt >> (b * 8)) & 0xFF);
            }
            rsp[rpos++] = entries[i].scripted ? 1 : 0;
            written++;
        }
        rsp[countPos] = (uint8_t)written;
        rsp[finalPos] = (i >= got) ? 1 : 0;
        srvSendTo(rsp, rpos, fromAddr);
    } while (i < got);
}

/* One byte of length ahead of each string, so a string longer than 255 would
 * be unsendable. They are cut to fit rather than costing the entry: a list is
 * for choosing from, and a description that ends early still names the thing.
 * The file name is what a later selection will send back, so it is the one
 * that must survive whole — SCN_DIR_FILE_LEN is 128, well inside the
 * byte, and an entry whose name would not fit is left out by the lister. */
static int scnListPackStr(uint8_t *buf, int pos, const char *s) {
    size_t n = (s != NULL) ? strlen(s) : 0;

    if (n > 255) n = 255;
    buf[pos++] = (uint8_t)n;
    if (n > 0) {
        memcpy(buf + pos, s, n);
        pos += (int)n;
    }
    return pos;
}

int udpServerPackScenarioListChunk(uint8_t *buf, int bufLen,
                                   const ScnDirEntry *entries, int count,
                                   int first, int *next) {
    int     pos = PACKET_HEADER_SIZE;
    int     finalPos;
    int     countPos;
    int     written = 0;
    int     i;
    uint8_t blob[SCN_IDENTITY_BLOB_MAX];

    if (buf == NULL || next == NULL || bufLen < PACKET_HEADER_SIZE + 2) {
        if (next != NULL) *next = first;
        return 0;
    }
    packHeader(buf, PACKET_LOBBY_SCENARIO_LIST_RSP, 0);
    finalPos = pos;
    buf[pos++] = 0;
    countPos = pos;
    buf[pos++] = 0;

    for (i = first; i < count && written < 255; i++) {
        const ScnDirEntry *e = &entries[i];
        size_t fileLen = strlen(e->file);
        size_t nameLen = strlen(e->name);
        size_t descLen = strlen(e->description);
        int    need;
        int    idLen;

        if (fileLen > 255) fileLen = 255;
        if (nameLen > 255) nameLen = 255;
        if (descLen > 255) descLen = 255;
        idLen = (int)scnIdentityBlobWrite(blob, sizeof(blob), e->author,
                                          e->updated);
        need = 1 + (int)fileLen + 1 + (int)nameLen + 1 + (int)descLen + 4 + 9 +
               idLen;
        if (pos + need > bufLen) break;

        pos = scnListPackStr(buf, pos, e->file);
        pos = scnListPackStr(buf, pos, e->name);
        pos = scnListPackStr(buf, pos, e->description);
        buf[pos++] = e->maxPlayers;
        buf[pos++] = e->bots;
        buf[pos++] = e->bound ? 1 : 0;
        /* The manifest kind, as one byte beside bound. A chooser has to tell
           a mod from an unbound scenario, and bound does not answer that:
           both are false for the two of them. Set means the script keeps the
           round's win condition, which is what a mod does. */
        buf[pos++] = e->keepsWinCondition ? 1 : 0;
        /* Where the server got the file, and its Workshop item (0 for none),
           most significant byte first. */
        buf[pos++] = e->source;
        packU32(buf + pos, (uint32_t)(e->workshopId >> 32));
        packU32(buf + pos + 4, (uint32_t)(e->workshopId & 0xFFFFFFFFu));
        pos += 8;
        /* Who wrote it and when it last changed, as a scenario_identity.h
           blob: two zero lengths for a script that states neither. */
        memcpy(buf + pos, blob, (size_t)idLen);
        pos += idLen;
        written++;
    }

    buf[countPos] = (uint8_t)written;
    *next = i;
    buf[finalPos] = (i >= count) ? 1 : 0;
    return pos;
}

static void handleLobbyScenarioListReq(ServerSim *sim, uint8_t *buf, int len,
                                       BoloAddr *fromAddr) {
    /* [header 8] and nothing else — the scenarios directory is flat, so there
     * is no path to ask about. Any lobby client may ask, and the response goes
     * back to the requester only (wire-only handshake per ARCHITECTURE.md
     * §"Load-bearing wire-only exceptions"), exactly as the map list is. */
    int clientIdx = serverFindClient(fromAddr);
    (void)buf;

    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby ||
        len < PACKET_HEADER_SIZE) return;
    if (udpServer.clientReqCooldownTicks[clientIdx] > 0) return;
    udpServer.clientReqCooldownTicks[clientIdx] = LOBBY_REQ_COOLDOWN_TICKS;

    {
        /* Cap matches LOBBY_SCENARIO_LIST_MAX on the client so a directory's
         * full content survives end-to-end. Stack-resident; each ScnDirEntry
         * is ~530 bytes → ~68 KB, in line with the map list's ~76 KB. */
        ScnDirEntry entries[LOBBY_SCENARIO_LIST_MAX];
        uint8_t     rsp[UDP_MAX_PAYLOAD];
        int         got = serverSimScenarioListDir(sim, entries,
                                                   LOBBY_SCENARIO_LIST_MAX);
        int         i   = 0;

        if (got < 0) got = 0;
        do {
            int nextIdx = i;
            int rlen = udpServerPackScenarioListChunk(rsp, UDP_MAX_SEND,
                                                      entries, got, i,
                                                      &nextIdx);
            if (rlen <= 0) break;
            srvSendTo(rsp, rlen, fromAddr);
            /* An entry that fits in no chunk would spin this loop. One cannot
               — the widest is 527 bytes (row, tag and identity blob) against
               UDP_MAX_SEND — so this is the check that says so rather than a case that happens. */
            if (nextIdx == i) break;
            i = nextIdx;
        } while (i < got);
    }
}

static void handleLobbyMapUseLocal(ServerSim *sim, uint8_t *buf, int len,
                                   BoloAddr *fromAddr) {
    /* [header 8] [totalLen 4] [nameLen 1] [name N]
     *           [relPathLen 1] [relPath M] [md5 32]
     *
     * Pre-upload optimisation: if our local data/maps/<relPath>
     * matches the supplied MD5, install it directly and reply
     * UPLOAD_DONE — no byte transfer needed. On any miss
     * (permission, path/name unsafe, file missing, MD5
     * mismatch) reply MAP_USE_LOCAL_NACK and let the client
     * fall back to the regular UPLOAD_BEGIN + bulk-stream flow. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby ||
        len < PACKET_HEADER_SIZE + 4 + 1 + 1 + 32) return;
    int rpos = PACKET_HEADER_SIZE;
    uint32_t totalLen =
        ((uint32_t)buf[rpos + 0] << 24) |
        ((uint32_t)buf[rpos + 1] << 16) |
        ((uint32_t)buf[rpos + 2] <<  8) |
        ((uint32_t)buf[rpos + 3]);
    rpos += 4;
    uint8_t nameLen = buf[rpos++];
    if (nameLen == 0 || nameLen > 127 ||
        rpos + nameLen + 1 + 32 > (int)len) return;
    char nameBuf[128];
    memset(nameBuf, 0, sizeof(nameBuf));
    memcpy(nameBuf, buf + rpos, nameLen);
    rpos += nameLen;
    uint8_t relLen = buf[rpos++];
    if (relLen == 0 || relLen > 255 ||
        rpos + relLen + 32 > (int)len) return;
    char relBuf[256];
    memset(relBuf, 0, sizeof(relBuf));
    memcpy(relBuf, buf + rpos, relLen);
    rpos += relLen;
    char wantMd5Hex[33];
    memcpy(wantMd5Hex, buf + rpos, 32);
    wantMd5Hex[32] = '\0';

    /* NACK helper for every miss path: server echoes the
     * announce name so the client correlates the reply to
     * the right in-flight USE_LOCAL. */
    #define SEND_USE_LOCAL_NACK() do { \
        uint8_t nack[PACKET_HEADER_SIZE + 1 + 128]; \
        int npos = PACKET_HEADER_SIZE; \
        packHeader(nack, PACKET_LOBBY_MAP_USE_LOCAL_NACK, 0); \
        nack[npos++] = (uint8_t)nameLen; \
        if (nameLen > 0) { memcpy(nack + npos, nameBuf, nameLen); npos += nameLen; } \
        srvSendTo(nack, npos, fromAddr); \
    } while (0)

    if (!lobbyClientMayEdit(sim, clientIdx)) {
        SEND_USE_LOCAL_NACK();
        return;
    }

    /* Single-thread the upload slot. USE_LOCAL writes to
     * sim->pendingUpload* the same as UPLOAD_DONE, so a
     * USE_LOCAL landing while another client's upload is
     * in flight would clobber their pending preview. */
    if (lobbyAnyOtherUploadActive(udpServer.clientUploadActive,
                                   clientIdx)) {
        SEND_USE_LOCAL_NACK();
        return;
    }

    /* Name safety: must end in ".map", no separators, no
     * leading dot. Mirrors the UPLOAD_BEGIN guards so a
     * malicious relPath can't bypass them. */
    bool nameSafe = true;
    if (nameBuf[0] == '.') nameSafe = false;
    for (int i = 0; i < nameLen; i++) {
        char ch = nameBuf[i];
        if (ch == '/' || ch == '\\' || ch == ':') {
            nameSafe = false; break;
        }
    }
    if (nameSafe) {
        if (nameLen < 4 ||
            SDL_strcasecmp(nameBuf + nameLen - 4, ".map") != 0) {
            nameSafe = false;
        }
    }
    if (totalLen == 0 || totalLen > LOBBY_MAP_UPLOAD_MAX_BYTES || !nameSafe) {
        SEND_USE_LOCAL_NACK();
        return;
    }

    /* Try to read data/maps/<relPath>. serverSimReadMapFile
     * handles the path-safety check (".." rejection, etc.). */
    uint8_t *bytes = NULL;
    size_t   byteLen = 0;
    if (!serverSimReadMapFile(sim, relBuf, &bytes, &byteLen) ||
        bytes == NULL ||
        (uint32_t)byteLen != totalLen) {
        if (bytes) free(bytes);
        SEND_USE_LOCAL_NACK();
        return;
    }

    uint8_t haveMd5[16];
    md5Compute(bytes, byteLen, haveMd5);
    char haveMd5Hex[33];
    md5ToHex(haveMd5, haveMd5Hex);
    if (memcmp(haveMd5Hex, wantMd5Hex, 32) != 0) {
        free(bytes);
        SEND_USE_LOCAL_NACK();
        return;
    }

    /* MD5 match — install as preview directly from the local
     * file. The file already lives at its final path, so we
     * just reload it; there is no temp-staging step in the
     * in-memory upload model. */
    free(bytes);  /* serverSimReloadMap re-reads it via its own path */

    /* The same resolve serverSimReadMapFile made when it checked the MD5
       above, so the file that is previewed is the file that was compared: a
       map under the virtual Uploads folder lives in the persist directory
       when one is configured, not under the map root. */
    char localPath[FILENAME_MAX];
    serverSimResolveMapPath(sim, relBuf, localPath, sizeof(localPath));
    bool previewed = false;
    if (serverSimReloadMap(sim, localPath)) {
        /* Display name: the announce name without ".map". */
        char displayName[MAP_STR_SIZE];
        SDL_strlcpy(displayName, nameBuf, sizeof(displayName));
        {
            size_t dlen = SDL_strlen(displayName);
            if (dlen >= 4 &&
                SDL_strcasecmp(displayName + dlen - 4, ".map") == 0) {
                displayName[dlen - 4] = '\0';
            }
        }
        serverSimSetMapName(sim, displayName);
        previewed = true;
    }

    uint8_t done[PACKET_HEADER_SIZE + 2 + 256];
    int dpos = PACKET_HEADER_SIZE;
    packHeader(done, PACKET_LOBBY_MAP_UPLOAD_DONE, 0);
    done[dpos++] = previewed ? 0 : LOBBY_REJECT_INVALID;
    done[dpos++] = (uint8_t)relLen;
    if (relLen > 0) { memcpy(done + dpos, relBuf, relLen); dpos += relLen; }
    srvSendTo(done, dpos, fromAddr);
    #undef SEND_USE_LOCAL_NACK
}

/* Whether a script upload's name belongs to a script another directory
 * already offers: the merged listing holds it and the landing directory does
 * not. A name the landing directory holds is the uploader's own earlier file,
 * and sending it again replaces it. The listing merges names without regard
 * to case, so the match here does the same, and the landing directory is
 * asked for the listing's spelling rather than the wire's, so a file sent
 * again in another case is still the uploader's own. The host's accept
 * callback asks again, directory by directory, when the bytes are in. */
static bool lobbyScriptNameTaken(ServerSim *sim, const char *name) {
    ScnDirEntry *rows;
    char         path[FILENAME_MAX];
    char         listed[SCN_DIR_FILE_LEN];
    SDL_PathInfo info;
    int          got;
    int          i;

    rows = (ScnDirEntry *)calloc(LOBBY_SCENARIO_LIST_MAX, sizeof(*rows));
    if (rows == NULL) return false;
    got = serverSimScenarioListDir(sim, rows, LOBBY_SCENARIO_LIST_MAX);
    listed[0] = '\0';
    for (i = 0; i < got; i++) {
        if (SDL_strcasecmp(rows[i].file, name) == 0) {
            SDL_strlcpy(listed, rows[i].file, sizeof(listed));
            break;
        }
    }
    free(rows);
    if (listed[0] == '\0') return false;
    SDL_snprintf(path, sizeof(path), "%s/%s",
                 serverSimGetScriptUploadDir(sim), listed);
    return !(SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE);
}

static void handleLobbyMapUploadBegin(ServerSim *sim, uint8_t *buf, int len,
                                      BoloAddr *fromAddr) {
    /* [header 8] [kind 1] [totalLen 4] [nameLen 1] [name N]
     * [bulkStartSeq 4]
     * Only host
     * / admin / openHost may push files. Per-client wire-only
     * ACK (handshake/reliability). kind is UPLOAD_KIND_MAP or
     * UPLOAD_KIND_SCRIPT; it picks the lock, the policy, the cap, the
     * name rule and where the bytes land. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby ||
        len < PACKET_HEADER_SIZE + 6) return;
    uint8_t kind = buf[PACKET_HEADER_SIZE + 0];
    /* Cooldown gate — silent break used to leave the client at
     * upload-status=1 (BEGIN sent, awaiting ACK) indefinitely,
     * jamming further picks. Reply with COOLDOWN so the client's
     * upload pump transitions to status=4 and frees the slot. */
    if (udpServer.clientReqCooldownTicks[clientIdx] > 0) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_COOLDOWN;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }
    udpServer.clientReqCooldownTicks[clientIdx] = LOBBY_REQ_COOLDOWN_TICKS;
    if (!lobbyClientMayEdit(sim, clientIdx)) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_NOT_HOST;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }
    /* The map lock is about the map; a script upload does not change it. */
    if (kind == UPLOAD_KIND_MAP &&
        (serverSimGetServerLocks(sim) & LOBBY_LOCK_MAP)) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_LOCKED;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }
    /* A script needs its own policy on, somewhere to land, and something
     * registered to take it; without any of them the bytes are never asked
     * for. */
    if ((kind == UPLOAD_KIND_MAP &&
         udpServer.uploadPolicy == UPLOAD_POLICY_OFF) ||
        (kind == UPLOAD_KIND_SCRIPT &&
         (udpServer.scriptUploadPolicy == SCRIPT_UPLOAD_OFF ||
          serverSimGetScriptUploadDir(sim)[0] == '\0' ||
          !serverSimHasScriptUploadAccept(sim)))) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_UPLOAD_DISABLED;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }
    /* Single-thread the upload slot. The sim has one preview
     * pending-upload slot; allowing two clients to race
     * truncates the loser's bytes on the global temp file
     * and overwrites their pending paths. Same-client
     * retry is fine — the clientUploadBuf cleanup below
     * handles that — only OTHER clients trigger this gate. */
    if (lobbyAnyOtherUploadActive(udpServer.clientUploadActive,
                                   clientIdx)) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_UPLOAD_BUSY;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }
    uint32_t totalLen =
        ((uint32_t)buf[PACKET_HEADER_SIZE + 1] << 24) |
        ((uint32_t)buf[PACKET_HEADER_SIZE + 2] << 16) |
        ((uint32_t)buf[PACKET_HEADER_SIZE + 3] <<  8) |
        ((uint32_t)buf[PACKET_HEADER_SIZE + 4]);
    uint8_t nameLen = buf[PACKET_HEADER_SIZE + 5];
    uint32_t maxLen = (kind == UPLOAD_KIND_SCRIPT)
                      ? LOBBY_PACKAGE_UPLOAD_MAX_BYTES
                      : LOBBY_MAP_UPLOAD_MAX_BYTES;
    if ((kind != UPLOAD_KIND_MAP && kind != UPLOAD_KIND_SCRIPT) ||
        nameLen == 0 || nameLen > 127 ||
        len < PACKET_HEADER_SIZE + 6 + nameLen + 4 ||
        totalLen == 0 || totalLen > maxLen) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_INVALID;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }
    char nameBuf[128];
    memset(nameBuf, 0, sizeof(nameBuf));
    memcpy(nameBuf, buf + PACKET_HEADER_SIZE + 6, nameLen);

    if (!uploadFilenameIsSafe(kind, nameBuf, nameLen)) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_INVALID;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }

    /* A script whose name a higher directory holds would never be the file
     * a pick of that name loads, so it is refused before the bytes come. */
    if (kind == UPLOAD_KIND_SCRIPT && lobbyScriptNameTaken(sim, nameBuf)) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_NAME_TAKEN;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }

    /* PERSIST keeps scripts for good, so its directory has caps; the session
     * directory is emptied instead. */
    if (kind == UPLOAD_KIND_SCRIPT &&
        udpServer.scriptUploadPolicy == SCRIPT_UPLOAD_PERSIST &&
        !udpServerScriptUploadFitsCaps(serverSimGetScriptUploadDir(sim),
                                       nameBuf, totalLen)) {
        uint8_t ack[PACKET_HEADER_SIZE + 1];
        packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
        ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_UPLOAD_LIMIT_HIT;
        srvSendTo(ack, sizeof(ack), fromAddr);
        return;
    }

    if (kind == UPLOAD_KIND_MAP &&
        udpServer.uploadPolicy == UPLOAD_POLICY_PERSIST) {
        ServerMapEntry entries[256];
        int got = serverSimEnumerateMapDir(sim, "Uploads",
                                            entries,
                                            (int)(sizeof(entries) /
                                                  sizeof(entries[0])));
        if (got < 0) got = 0;
        int fileCount = 0;
        uint64_t totalBytes = 0;
        for (int i = 0; i < got; i++) {
            if (!entries[i].isFolder) {
                fileCount++;
                totalBytes += (uint64_t)entries[i].size;
            }
        }
        if (fileCount >= udpServer.uploadMaxFiles ||
            totalBytes + totalLen > udpServer.uploadMaxStorageBytes) {
            uint8_t ack[PACKET_HEADER_SIZE + 1];
            packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
            ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_UPLOAD_LIMIT_HIT;
            srvSendTo(ack, sizeof(ack), fromAddr);
            return;
        }
    }

    /* A script lands in a buffer sized for it here rather than a fixed slot:
     * at LOBBY_PACKAGE_UPLOAD_MAX_BYTES a slot per client is too much to keep
     * static. A retry from the same client lets go of the old one first. */
    if (udpServer.bulkRecvUp[clientIdx].dst ==
            udpServer.clientScriptUploadBuf[clientIdx]) {
        udpServer.bulkRecvUp[clientIdx].dst = NULL;
    }
    free(udpServer.clientScriptUploadBuf[clientIdx]);
    udpServer.clientScriptUploadBuf[clientIdx] = NULL;
    if (kind == UPLOAD_KIND_SCRIPT) {
        udpServer.clientScriptUploadBuf[clientIdx] = (uint8_t *)malloc(totalLen);
        if (udpServer.clientScriptUploadBuf[clientIdx] == NULL) {
            uint8_t ack[PACKET_HEADER_SIZE + 1];
            packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
            ack[PACKET_HEADER_SIZE] = LOBBY_REJECT_INVALID;
            srvSendTo(ack, sizeof(ack), fromAddr);
            return;
        }
    }

    udpServer.clientUploadKind[clientIdx]   = kind;
    udpServer.clientUploadActive[clientIdx] = true;
    udpServer.clientUploadTotal[clientIdx]  = totalLen;
    udpServer.upload_last_progress_ms[clientIdx] = SDL_GetTicks();
    SDL_strlcpy(udpServer.clientUploadName[clientIdx], nameBuf,
                sizeof(udpServer.clientUploadName[clientIdx]));
    /* Fresh receiver for this transfer; the bulk stream that follows
     * carries the bytes (no offset reassembly). */
    bulkReceiverInit(&udpServer.bulkRecvUp[clientIdx]);
    /* The sender's bulk sequence boundary. An aborted upload may have left
     * gaps in this direction; skip its tail before accepting the next
     * stream. */
    channelResetExpected(&udpServer.channelMux[clientIdx], CHANNEL_BULK,
        unpackU32(buf + PACKET_HEADER_SIZE + 6 + nameLen));

    uint8_t ack[PACKET_HEADER_SIZE + 1];
    packHeader(ack, PACKET_LOBBY_MAP_UPLOAD_ACK, 0);
    ack[PACKET_HEADER_SIZE] = 0;
    srvSendTo(ack, sizeof(ack), fromAddr);
}

static void handleLobbyMapSearchReq(ServerSim *sim, uint8_t *buf, int len,
                                    BoloAddr *fromAddr) {
    /* [header 8] [pathLen 1] [path N] [queryLen 1] [query M].
     * Recursive search of data/maps/<path> for .map files
     * whose basename contains <query>. Read-only, any
     * connected client may issue. Per-client wire-only RSP. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby ||
        len < PACKET_HEADER_SIZE + 2) return;
    if (udpServer.clientReqCooldownTicks[clientIdx] > 0) return;
    udpServer.clientReqCooldownTicks[clientIdx] = LOBBY_REQ_COOLDOWN_TICKS;
    int rpos = PACKET_HEADER_SIZE;
    uint8_t pathLen = buf[rpos++];
    if (pathLen > 255 ||
        rpos + pathLen + 1 > (int)len) return;
    char relPath[256];
    memset(relPath, 0, sizeof(relPath));
    if (pathLen > 0) {
        memcpy(relPath, buf + rpos, pathLen);
    }
    rpos += pathLen;
    uint8_t qLen = buf[rpos++];
    if (qLen > 127 || rpos + qLen > (int)len) return;
    char query[128];
    memset(query, 0, sizeof(query));
    if (qLen > 0) {
        memcpy(query, buf + rpos, qLen);
    }

    ServerMapEntry entries[LOBBY_MAP_LIST_MAX];
    int got = serverSimSearchMapDir(sim,
        relPath[0] == '\0' ? NULL : relPath,
        query, entries, LOBBY_MAP_LIST_MAX, false);
    if (got < 0) got = 0;

    /* Chunked send — every chunk repeats the full path+query
     * prefix so the client can filter stale responses from a
     * prior navigation. Final chunk sets final=1; empty
     * result is a single chunk with count=0, final=1. */
    uint8_t rsp[UDP_MAX_PAYLOAD];
    int i = 0;
    do {
        int wpos = PACKET_HEADER_SIZE;
        packHeader(rsp, PACKET_LOBBY_MAP_SEARCH_RSP, 0);
        rsp[wpos++] = pathLen;
        if (pathLen > 0) {
            memcpy(rsp + wpos, relPath, pathLen);
            wpos += pathLen;
        }
        rsp[wpos++] = qLen;
        if (qLen > 0) {
            memcpy(rsp + wpos, query, qLen);
            wpos += qLen;
        }
        int finalPos = wpos;
        rsp[wpos++] = 0;
        int countPos = wpos;
        rsp[wpos++] = 0;
        int written = 0;
        for (; i < got; i++) {
            int nameLen = (int)SDL_strlen(entries[i].name);
            if (nameLen > 127) nameLen = 127;
            if (wpos + 1 + nameLen + 1 + 8 > UDP_MAX_SEND) break;
            rsp[wpos++] = (uint8_t)nameLen;
            memcpy(rsp + wpos, entries[i].name, nameLen);
            wpos += nameLen;
            rsp[wpos++] = entries[i].isFolder ? 1 : 0;
            uint64_t mt = (uint64_t)entries[i].modTime;
            for (int b = 7; b >= 0; b--) {
                rsp[wpos++] = (uint8_t)((mt >> (b * 8)) & 0xFF);
            }
            written++;
        }
        rsp[countPos] = (uint8_t)written;
        rsp[finalPos] = (i >= got) ? 1 : 0;
        srvSendTo(rsp, wpos, fromAddr);
    } while (i < got);
}

static void handleLobbyMapPreviewReq(ServerSim *sim, uint8_t *buf, int len,
                                     BoloAddr *fromAddr) {
    /* [header 8] [pathLen 1] [path N]. Reads data/maps/<path>
     * from the server's filesystem and streams the bytes back
     * over CHANNEL_BULK behind a stream header. Client rasterises
     * locally — server has no dep on a renderer or image encoder,
     * and the protocol is the same shape in SP-host (loopback)
     * and MP. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        len < PACKET_HEADER_SIZE + 1) return;
    int rpos = PACKET_HEADER_SIZE;
    uint8_t pathLen = buf[rpos++];
    if (pathLen == 0 || pathLen > 255 ||
        rpos + pathLen > len) return;
    char relPath[256];
    memset(relPath, 0, sizeof(relPath));
    memcpy(relPath, buf + rpos, pathLen);

    uint8_t *mapBytes = NULL;
    size_t   mapLen   = 0;
    bool ok = serverSimReadMapFile(sim, relPath,
                                    &mapBytes, &mapLen);
    if (!ok) {
        uint8_t err[PACKET_HEADER_SIZE + 1 + 256 + 1];
        packHeader(err, PACKET_LOBBY_MAP_PREVIEW_ERR, 0);
        int wpos = PACKET_HEADER_SIZE;
        err[wpos++] = pathLen;
        memcpy(err + wpos, relPath, pathLen);
        wpos += pathLen;
        err[wpos++] = 1;  /* not-found / unreadable */
        srvSendTo(err, wpos, fromAddr);
        return;
    }

    /* One transfer at a time on this client's bulk byte stream: if a
     * transfer is already in flight, reject with PREVIEW_ERR and let
     * the client re-request via PREVIEW_REQ once it drains. */
    if (bulkSenderBusy(&udpServer.bulkSend[clientIdx])) {
        uint8_t err[PACKET_HEADER_SIZE + 1 + 256 + 1];
        packHeader(err, PACKET_LOBBY_MAP_PREVIEW_ERR, 0);
        int wpos = PACKET_HEADER_SIZE;
        err[wpos++] = pathLen;
        memcpy(err + wpos, relPath, pathLen);
        wpos += pathLen;
        err[wpos++] = 3;  /* transient: bulk channel busy */
        srvSendTo(err, wpos, fromAddr);
        free(mapBytes);
        return;
    }

    /* Monotonic per-process preview sequence, carried in the stream
     * header so the client can match a completed blob to the request
     * it issued. udpServer is a single global, so a process-wide
     * counter is fine; collisions across long sessions wrap harmlessly. */
    static uint32_t s_previewSeq = 0;
    uint32_t seq = ++s_previewSeq;

    /* Frame the preview as a sized blob on CHANNEL_BULK: the stream
     * header (kind/gen/total/path) then the map bytes, fed onto the
     * reliable stream by bulkSenderPump as the window drains. */
    BulkStreamHeader sh;
    memset(&sh, 0, sizeof(sh));
    sh.kind = BULK_KIND_PREVIEW;
    sh.gen = seq;
    sh.totalSize = (uint32_t)mapLen;
    sh.pathLen = pathLen;
    memcpy(sh.path, relPath, pathLen);
    sh.path[pathLen] = '\0';

    if (!bulkSenderBegin(&udpServer.bulkSend[clientIdx], &sh,
                         mapBytes, (uint32_t)mapLen)) {
        uint8_t err[PACKET_HEADER_SIZE + 1 + 256 + 1];
        packHeader(err, PACKET_LOBBY_MAP_PREVIEW_ERR, 0);
        int wpos = PACKET_HEADER_SIZE;
        err[wpos++] = pathLen;
        memcpy(err + wpos, relPath, pathLen);
        wpos += pathLen;
        err[wpos++] = 3;  /* internal: could not stage transfer */
        srvSendTo(err, wpos, fromAddr);
    }
    free(mapBytes);
}

static void handleLobbyScenarioDetailsReq(ServerSim *sim, uint8_t *buf,
                                          int len,
                                          BoloAddr *fromAddr) {
    /* [header 8] [fileLen 1] [file N] [flags 1, not sent by a client from
     * before it]. One script file's details, for the
     * lobby's details dialog, streamed back over CHANNEL_BULK behind a
     * BULK_KIND_SCENARIO_DETAILS stream header: the committed map's own
     * script if the name is its, else the file of that name in the
     * scenarios directory, else a not-found answer, so the client always
     * has something to stop waiting on.
     *
     * A request that finds this client's bulk stream busy (a preview or a
     * round log draining) is dropped rather than answered. The client asks
     * one file at a time and asks again when no answer comes, so a drop
     * costs one re-ask and a busy server is never made to hold a queue. */
    int         clientIdx = serverFindClient(fromAddr);
    int         rpos      = PACKET_HEADER_SIZE;
    uint8_t     fileLen;
    char        file[BULK_PATH_MAX + 1];
    uint8_t    *blob;
    int         got;
    bool        wantPage;
    BulkStreamHeader sh;
    static uint32_t s_detailsSeq = 0;

    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        len < PACKET_HEADER_SIZE + 1) return;
    fileLen = buf[rpos++];
    if (fileLen == 0 || rpos + fileLen > len) return;
    memcpy(file, buf + rpos, fileLen);
    file[fileLen] = '\0';
    /* A name with a NUL inside it is not a name either list could hold. */
    if (strlen(file) != fileLen) return;
    rpos += fileLen;
    wantPage = rpos < len && (buf[rpos] & BULK_SCN_DETAILS_WANT_PAGE) != 0;
    if (bulkSenderBusy(&udpServer.bulkSend[clientIdx])) return;

    blob = (uint8_t *)malloc(BULK_SCN_DETAILS_BLOB_MAX);
    if (blob == NULL) return;
    /* bulk_transfer.h lays the found answer out. The identity blob is
       always there, two zero lengths when the lookup does not find the
       file, so the client reads one shape. */
    got = serverSimScenarioDetails(sim, file, blob + 3, SCN_DETAILS_MAX);
    if (got >= 0) {
        int  sGot;
        int  at = 3 + got;
        char author[SCN_AUTHOR_LEN];
        char updated[SCN_UPDATED_LEN];

        sGot = serverSimScenarioSettingsDecl(sim, file, blob + at + 2,
                                             SCN_SETTINGS_BLOB_MAX);
        if (sGot < 0) sGot = 0;
        blob[0]      = BULK_SCN_DETAILS_FOUND;
        blob[1]      = (uint8_t)((unsigned)got >> 8);
        blob[2]      = (uint8_t)((unsigned)got & 0xFFu);
        blob[at]     = (uint8_t)((unsigned)sGot >> 8);
        blob[at + 1] = (uint8_t)((unsigned)sGot & 0xFFu);
        at += 2 + sGot;
        /* author and updated are "" when the lookup fails. */
        (void)serverSimScenarioIdentity(sim, file, author, sizeof(author),
                                        updated, sizeof(updated));
        at += (int)scnIdentityBlobWrite(blob + at,
                                        BULK_SCN_DETAILS_BLOB_MAX - (size_t)at,
                                        author, updated);
        if (wantPage) {
            int pGot = serverSimScenarioPage(sim, file, blob + at + 2,
                                             SCN_PAGE_BLOB_MAX);
            if (pGot < 0) pGot = 0;
            blob[at]     = (uint8_t)((unsigned)pGot >> 8);
            blob[at + 1] = (uint8_t)((unsigned)pGot & 0xFFu);
            at += 2 + pGot;
        }
        got = at - 1;
    } else {
        blob[0] = BULK_SCN_DETAILS_NOT_FOUND;
        got     = 0;
    }

    memset(&sh, 0, sizeof(sh));
    sh.kind      = BULK_KIND_SCENARIO_DETAILS;
    sh.gen       = ++s_detailsSeq;
    sh.totalSize = (uint32_t)(1 + got);
    sh.pathLen   = fileLen;
    memcpy(sh.path, file, (size_t)fileLen + 1);
    (void)bulkSenderBegin(&udpServer.bulkSend[clientIdx], &sh, blob,
                          sh.totalSize);
    free(blob);   /* bulkSenderBegin copied it into its own buffer */
}

static void handleLobbyBrainDocsReq(ServerSim *sim, uint8_t *buf, int len,
                                    BoloAddr *fromAddr) {
    /* [header 8] [brainIdx 1]. One brain's commands.txt, for the lobby's
     * docs dialog, streamed back compressed over CHANNEL_BULK behind a
     * BULK_KIND_BRAIN_DOCS stream header, or a not-found answer the client
     * can stop waiting on.
     *
     * A spectator is answered too, but only while it watches the live
     * lobby: it reads the same team chat a player does, and its bulk stream
     * is then free of the delayed feed, which has it the rest of the time.
     *
     * A request that finds the bulk stream busy (the join map download, a
     * preview) is dropped rather than answered, the same as a script
     * details request: the client asks again when no answer comes, and a
     * busy server is never made to hold a queue. */
    int              clientIdx = serverFindClient(fromAddr);
    int              brainIdx;
    uint32_t         gen  = 0;
    uint16_t         rawLen = 0, zLen = 0;
    const uint8_t   *z    = NULL;
    uint8_t         *blob;
    uint32_t         blobLen;
    BulkSender      *sender;
    BulkStreamHeader sh;

    if (!serverSimIsLobbyEnabled(sim) || len < PACKET_HEADER_SIZE + 1) return;
    if (clientIdx >= 0) {
        sender = &udpServer.bulkSend[clientIdx];
    } else {
        int sIdx = serverFindSpectator(fromAddr);
        if (sIdx < 0 || !udpServer.spectators[sIdx].live) return;
        sender = &udpServer.spectators[sIdx].bulkSend;
    }
    if (bulkSenderBusy(sender)) return;
    brainIdx = buf[PACKET_HEADER_SIZE];

    blob = (uint8_t *)malloc(BULK_BRAIN_DOCS_BLOB_MAX);
    if (blob == NULL) return;
    if (serverSimGetBrainDocs(sim, brainIdx, &gen, &rawLen, &z, &zLen) &&
        (size_t)zLen + 3 <= BULK_BRAIN_DOCS_BLOB_MAX) {
        blob[0] = BULK_BRAIN_DOCS_FOUND;
        blob[1] = (uint8_t)(rawLen >> 8);
        blob[2] = (uint8_t)(rawLen & 0xFFu);
        memcpy(blob + 3, z, zLen);
        blobLen = 3u + zLen;
    } else {
        blob[0] = BULK_BRAIN_DOCS_NOT_FOUND;
        blobLen = 1;
        gen     = 0;
    }

    memset(&sh, 0, sizeof(sh));
    sh.kind      = BULK_KIND_BRAIN_DOCS;
    sh.gen       = gen;
    sh.totalSize = blobLen;
    sh.pathLen   = (uint8_t)SDL_snprintf(sh.path, sizeof(sh.path), "%d",
                                         brainIdx);
    (void)bulkSenderBegin(sender, &sh, blob, blobLen);
    free(blob);   /* bulkSenderBegin copied it into its own buffer */
}

static void handleLobbyBotPoolReq(ServerSim *sim, uint8_t *buf, int len,
                                  BoloAddr *fromAddr) {
    /* [header 8]. The server's bot-name catalogue, streamed back over
     * CHANNEL_BULK behind a BULK_KIND_BOT_POOL stream header, or an answer
     * that says there is none. Players only: a spectator adds no bots.
     *
     * A request that finds this client's bulk stream busy is dropped rather
     * than answered, the same as a brain docs request: the client asks
     * again when no answer comes. */
    int              clientIdx = serverFindClient(fromAddr);
    const uint8_t   *cat = NULL;
    uint32_t         catLen = 0, id = 0;
    uint8_t          none = BULK_BOT_POOL_NONE;
    uint8_t         *blob;
    uint32_t         blobLen;
    BulkStreamHeader sh;

    (void)buf;
    if (clientIdx < 0 || !serverSimIsLobbyEnabled(sim) ||
        len < PACKET_HEADER_SIZE) return;
    if (bulkSenderBusy(&udpServer.bulkSend[clientIdx])) return;

    /* Size the answer to the catalogue held, usually a few kilobytes, rather
     * than to the cap. The none answer is one byte and needs no allocation. */
    if (serverSimGetBotPoolBlob(sim, &cat, &catLen, &id) &&
        catLen <= LOBBY_BOT_CATALOG_WIRE_MAX) {
        blob = (uint8_t *)malloc(1u + catLen);
        if (blob == NULL) return;
        blob[0] = BULK_BOT_POOL_FOUND;
        memcpy(blob + 1, cat, catLen);
        blobLen = 1u + catLen;
    } else {
        blob    = &none;
        blobLen = 1;
        id      = 0;
    }

    memset(&sh, 0, sizeof(sh));
    sh.kind      = BULK_KIND_BOT_POOL;
    sh.gen       = id;
    sh.totalSize = blobLen;
    sh.pathLen   = 0;
    (void)bulkSenderBegin(&udpServer.bulkSend[clientIdx], &sh, blob, blobLen);
    if (blob != &none) {
        free(blob);   /* bulkSenderBegin copied it into its own buffer */
    }
}

/* Answer a PACKET_LOBBY_SCRIPT_FETCH_REQ on this client's CHANNEL_BULK as a
 * BULK_KIND_SCRIPT_PACKAGE blob: [status 1] then bytes, which only a
 * BULK_SCRIPT_FOUND answer carries. gen echoes the request's reqSeq and the
 * path is the name it asked for. */
static void serverSendScriptPackage(int clientIdx, uint32_t reqSeq,
                                    const char *file, int fileLen,
                                    uint8_t status, const uint8_t *bytes,
                                    uint32_t len) {
    BulkStreamHeader sh;
    uint8_t         *blob;

    blob = (uint8_t *)malloc((size_t)len + 1);
    if (blob == NULL) return;
    blob[0] = status;
    if (len > 0) memcpy(blob + 1, bytes, len);

    memset(&sh, 0, sizeof(sh));
    sh.kind      = BULK_KIND_SCRIPT_PACKAGE;
    sh.gen       = reqSeq;
    sh.totalSize = len + 1;
    sh.pathLen   = (uint8_t)fileLen;
    memcpy(sh.path, file, (size_t)fileLen + 1);
    (void)bulkSenderBegin(&udpServer.bulkSend[clientIdx], &sh, blob,
                          sh.totalSize);
    free(blob);   /* bulkSenderBegin copied it into its own buffer */
}

static void handleLobbyScriptFetchReq(ServerSim *sim, uint8_t *buf, int len,
                                      BoloAddr *fromAddr) {
    /* [header 8] [reqSeq 4 BE] [fileLen 1] [file N]. A copy of one of the
     * server's script files, for a player to keep, streamed back over
     * CHANNEL_BULK behind a BULK_KIND_SCRIPT_PACKAGE stream header. Every
     * refusal past the drops below is answered with a status byte, so the
     * client has something to stop waiting on.
     *
     * Players only. A spectator's bulk sender carries the delayed feed it
     * connected for, and an address that is neither has no session to
     * answer. A request that finds this client's bulk stream busy is dropped
     * rather than answered, since the answer would queue behind the same
     * busy sender; the client asks again when no answer comes. */
    int                    clientIdx = serverFindClient(fromAddr);
    int                    rpos      = PACKET_HEADER_SIZE;
    uint32_t               reqSeq;
    int                    fileLen;
    char                   file[BULK_PATH_MAX + 1];
    uint8_t               *bytes    = NULL;
    uint32_t               bytesLen = 0;
    ServerScriptReadResult rr;
    uint8_t                status;

    if (clientIdx < 0) return;
    if (len < PACKET_HEADER_SIZE + 4 + 1) return;
    reqSeq  = unpackU32(buf + rpos);
    rpos   += 4;
    fileLen = buf[rpos++];
    if (fileLen == 0 || fileLen > BULK_PATH_MAX || rpos + fileLen > len) {
        return;
    }
    memcpy(file, buf + rpos, (size_t)fileLen);
    file[fileLen] = '\0';
    /* A name with a NUL inside it is not a name any listing could hold. */
    if (strlen(file) != (size_t)fileLen) return;
    if (!serverSimIsLobbyEnabled(sim) ||
        serverSimGetState(sim) != serverStateLobby) {
        return;
    }
    if (bulkSenderBusy(&udpServer.bulkSend[clientIdx])) return;

    /* A request inside the cooldown is answered, unlike the list requests
     * the cooldown drops, and does not restart it. */
    if (udpServer.clientReqCooldownTicks[clientIdx] > 0) {
        WB_LOG_INFO(WB_LOG_CAT_NET,
            "script copy of %s for client %d refused: asked too soon",
            file, clientIdx);
        serverSendScriptPackage(clientIdx, reqSeq, file, fileLen,
                                BULK_SCRIPT_BUSY, NULL, 0);
        return;
    }
    udpServer.clientReqCooldownTicks[clientIdx] = LOBBY_REQ_COOLDOWN_TICKS;

    if (!serverSimGetScriptSharing(sim)) {
        WB_LOG_INFO(WB_LOG_CAT_NET,
            "script copy of %s for client %d refused: sharing is off",
            file, clientIdx);
        serverSendScriptPackage(clientIdx, reqSeq, file, fileLen,
                                BULK_SCRIPT_DISABLED, NULL, 0);
        return;
    }

    rr = serverSimScriptFileRead(sim, file, &bytes, &bytesLen);
    switch (rr) {
    case SERVER_SCRIPT_READ_FOUND:
        status = BULK_SCRIPT_FOUND;
        WB_LOG_INFO(WB_LOG_CAT_NET,
            "script copy of %s for client %d: %u bytes", file, clientIdx,
            (unsigned)bytesLen);
        break;
    case SERVER_SCRIPT_READ_DISABLED:
        status = BULK_SCRIPT_DISABLED;
        WB_LOG_INFO(WB_LOG_CAT_NET,
            "script copy of %s for client %d refused: scripts are off",
            file, clientIdx);
        break;
    case SERVER_SCRIPT_READ_TOO_LARGE:
        status = BULK_SCRIPT_TOO_LARGE;
        WB_LOG_INFO(WB_LOG_CAT_NET,
            "script copy of %s for client %d refused: too large",
            file, clientIdx);
        break;
    case SERVER_SCRIPT_READ_NOT_FOUND:
    default:
        status = BULK_SCRIPT_NOT_FOUND;
        WB_LOG_INFO(WB_LOG_CAT_NET,
            "script copy of %s for client %d refused: not found",
            file, clientIdx);
        break;
    }
    if (status != BULK_SCRIPT_FOUND) {
        free(bytes);
        bytes    = NULL;
        bytesLen = 0;
    }
    serverSendScriptPackage(clientIdx, reqSeq, file, fileLen, status, bytes,
                            bytesLen);
    free(bytes);
}

static void handleRoundLogReq(ServerSim *sim, uint8_t *buf, int len,
                              BoloAddr *fromAddr) {
    /* [header 8] [reqSeq 4 BE]. Hands back the last completed round's
     * .wbv over CHANNEL_BULK behind a BULK_KIND_ROUND_LOG stream
     * header, so a client that joined after the round can replay what
     * its lobby recap describes. Gates run cheapest-refusal first and
     * every one of them answers with PACKET_ROUND_LOG_ERR. */
    uint32_t reqSeq;
    int clientIdx;
    int j;
    int concurrent = 0;
    ServerState st;
    uint8_t *blob = NULL;
    uint32_t blobLen = 0;
    char logName[BULK_PATH_MAX + 1];
    size_t nameLen;
    RoundLogReadResult rr;
    BulkStreamHeader sh;

    if (len < PACKET_HEADER_SIZE + 4) return;
    reqSeq = unpackU32(buf + PACKET_HEADER_SIZE);

    /* Players only. A spectator's bulk sender is saturated by the
     * delayed feed it connected to receive, so serving one there
     * would starve the thing it came for. An address that is neither
     * gets nothing: there is no session to answer, and this file's
     * other lobby handlers drop unknown senders the same way. */
    clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0) {
        if (serverFindSpectator(fromAddr) >= 0) {
            serverSendRoundLogErr(reqSeq, ROUND_LOG_ERR_DISABLED,
                                  fromAddr);
        }
        return;
    }

    /* Lobby and game-over only. While a game runs CHANNEL_BULK
     * belongs to joiner map downloads and desync resyncs, so the
     * refusal is transient — the state will change. */
    st = serverSimGetState(sim);
    if (st != serverStateLobby && st != serverStateGameOver) {
        serverSendRoundLogErr(reqSeq, ROUND_LOG_ERR_BUSY, fromAddr);
        return;
    }

    /* No source registered means no recorder in this build, which the
     * transport reports as "disabled" without knowing the recorder
     * exists. Serve policy is asked per request, never latched. */
    if (!s_roundLogSourceSet || !s_roundLogSource.serveEnabled()) {
        serverSendRoundLogErr(reqSeq, ROUND_LOG_ERR_DISABLED, fromAddr);
        return;
    }

    /* Per-client bounds. A busy sender means this client already has a
     * transfer on its byte stream — its own round log, or a map
     * preview draining — and the interval plus the per-round ceiling
     * stop it re-asking in a loop. */
    if (bulkSenderBusy(&udpServer.bulkSend[clientIdx]) ||
        udpServer.roundLogServed[clientIdx] >= ROUND_LOG_MAX_ATTEMPTS ||
        (udpServer.roundLogReqSeen[clientIdx] &&
         (uint32_t)(udpServer.tickCount -
                    udpServer.roundLogLastReqTick[clientIdx]) <
             ROUND_LOG_MIN_REQ_TICKS)) {
        serverSendRoundLogErr(reqSeq, ROUND_LOG_ERR_RATE_LIMITED,
                              fromAddr);
        return;
    }
    /* Stamp the clock for every request the server considers, served
     * or not, so the interval holds whatever the answer turns out to
     * be. */
    udpServer.roundLogReqSeen[clientIdx] = true;
    udpServer.roundLogLastReqTick[clientIdx] = udpServer.tickCount;

    /* Fleet-wide cap. Transient: the client retries and gets in when
     * one of the transfers ahead of it finishes. */
    for (j = 0; j < MAX_TANKS; j++) {
        if (bulkSenderBusy(&udpServer.bulkSend[j]) &&
            udpServer.bulkSend[j].kind == BULK_KIND_ROUND_LOG) {
            concurrent++;
        }
    }
    if (concurrent >= ROUND_LOG_MAX_CONCURRENT) {
        serverSendRoundLogErr(reqSeq, ROUND_LOG_ERR_BUSY, fromAddr);
        return;
    }

    /* The source owns the cap check, so an over-cap log is refused
     * without ever being read. A read failure reports as "none": the
     * round is not gettable and the client can do nothing different
     * with the distinction. */
    rr = s_roundLogSource.read(&blob, &blobLen, logName,
                               sizeof(logName));
    if (rr != ROUND_LOG_READ_OK) {
        serverSendRoundLogErr(reqSeq,
                              (rr == ROUND_LOG_READ_TOO_LARGE)
                                  ? ROUND_LOG_ERR_TOO_LARGE
                                  : ROUND_LOG_ERR_NONE,
                              fromAddr);
        return;
    }

    /* gen echoes reqSeq so the client can match the blob to the
     * request it issued and drop a superseded one; the path carries
     * the basename only. */
    memset(&sh, 0, sizeof(sh));
    sh.kind = BULK_KIND_ROUND_LOG;
    sh.gen = reqSeq;
    sh.totalSize = blobLen;
    nameLen = strlen(logName);
    if (nameLen > BULK_PATH_MAX) nameLen = BULK_PATH_MAX;
    sh.pathLen = (uint8_t)nameLen;
    memcpy(sh.path, logName, nameLen);
    sh.path[nameLen] = '\0';

    if (bulkSenderBegin(&udpServer.bulkSend[clientIdx], &sh,
                        blob, blobLen)) {
        udpServer.roundLogServed[clientIdx]++;
    } else {
        serverSendRoundLogErr(reqSeq, ROUND_LOG_ERR_BUSY, fromAddr);
    }
    free(blob);   /* bulkSenderBegin copied it into its own buffer */
}

static void handleWbnReauth(ServerSim *sim, uint8_t *buf, int len,
                            BoloAddr *fromAddr) {
    /* Wire: [header 8] [wbnJoinKey 65]. */
    int clientIdx = serverFindClient(fromAddr);
    if (clientIdx < 0) return;
    ClientCommand cmd;
    if (!commandCodecDecode(buf, len, &cmd)) return;
    (void)serverSimApplyCommand(sim, clientIdx, &cmd);
}

/* Queues a punch burst toward joiner in the first free punch queue slot;
 * dropped when every slot is busy. */
static void punchQueueAdd(const BoloAddr *joiner) {
    int slot;
    for (slot = 0; slot < PUNCH_QUEUE_SIZE; slot++) {
        if (punchQueue[slot].packetsRemaining == 0) break;
    }
    if (slot >= PUNCH_QUEUE_SIZE) return;
    punchQueue[slot].addr             = *joiner;
    punchQueue[slot].packetsRemaining = PUNCH_BURST_PACKETS;
    punchQueue[slot].ticksUntilNext   = 0;
}

static void handlePunchNotify(ServerSim *sim, uint8_t *buf, int len,
                              BoloAddr *fromAddr) {
    /* Wire: [header 8] [joiner reflexive IP 4 BE] [joiner port 2 BE].
     * Total 14 bytes. Tracker pushed this through our keepalive's NAT
     * mapping; the body tells us where to fire punch packets. */
    if (len < PACKET_HEADER_SIZE + 6) return;
    {
        struct in_addr joinerIp;
        BoloAddr joiner;
        memcpy(&joinerIp, buf + PACKET_HEADER_SIZE, 4);
        boloAddrFromV4(joinerIp, unpackU16(buf + PACKET_HEADER_SIZE + 4),
                       &joiner);
        /* As handlePunchNotify6: an unspecified, loopback or link-local
         * address names no host the burst could reach from here. */
        if (boloAddrIsUnspecified(&joiner) || boloAddrIsLoopback(&joiner) ||
            boloAddrIsLinkLocal(&joiner)) {
            return;
        }
        punchQueueAdd(&joiner);
    }
}

static void handlePunchNotify6(ServerSim *sim, uint8_t *buf, int len,
                               BoloAddr *fromAddr) {
    /* Wire: [header 8] [punch address body 19]: the joiner's address as the
     * tracker saw it, of either family. A loopback or link-local address
     * names no host the burst could reach from here, so it is dropped;
     * unpackPunchAddr already refuses an unspecified one. */
    BoloAddr joiner;
    if (!unpackPunchAddr(buf + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE,
                         &joiner)) {
        return;
    }
    if (boloAddrIsLoopback(&joiner) || boloAddrIsLinkLocal(&joiner)) return;
    punchQueueAdd(&joiner);
}

static void handlePunchProbeReply(ServerSim *sim, uint8_t *buf, int len,
                                  BoloAddr *fromAddr) {
    /* Wire: [header 8] [reflexive IP 4 bytes network order]
     *       [reflexive port 2 bytes BE]. Total 14 bytes. */
    if (len < PACKET_HEADER_SIZE + 6) return;
    char reflexiveIp[64];
    uint16_t reflexivePort;
    struct in_addr addr;
    BoloAddr reflexive;
    memcpy(&addr, buf + PACKET_HEADER_SIZE, 4);
    reflexivePort = unpackU16(buf + PACKET_HEADER_SIZE + 4);
    boloAddrFromV4(addr, reflexivePort, &reflexive);
    if (!boloAddrFormatHost(&reflexive, reflexiveIp, sizeof(reflexiveIp))) {
        return;
    }
    serverInstanceRecordProbeReply(reflexiveIp, reflexivePort);
}

static void handlePunchProbeReply6(ServerSim *sim, uint8_t *buf, int len,
                                   BoloAddr *fromAddr) {
    /* Wire: [header 8] [punch address body 19]: the server's address as the
     * tracker saw it. An IPv6 address is recorded as the IPv6 probe result;
     * a family-4 body is the IPv4 result, as PACKET_PUNCH_PROBE_REPLY. */
    char reflexiveIp[64];
    BoloAddr reflexive;
    if (!unpackPunchAddr(buf + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE,
                         &reflexive)) {
        return;
    }
    if (!boloAddrFormatHost(&reflexive, reflexiveIp, sizeof(reflexiveIp))) {
        return;
    }
    if (boloAddrIsV4(&reflexive)) {
        serverInstanceRecordProbeReply(reflexiveIp, boloAddrPort(&reflexive));
    } else {
        serverInstanceRecordProbeReply6(reflexiveIp, boloAddrPort(&reflexive));
    }
}

/* Process a single received packet — extracted from the recv loop so both
 * the polled fallback and the recv-thread drain path can share it. */
void serverProcessPacket(ServerSim *sim, uint8_t *buf, int len,
                         BoloAddr *fromAddr) {
    uint8_t pktType;

    /* Check for old-protocol info request before new-protocol handling */
    if (isOldProtocolInfoRequest(buf, len)) {
        serverHandleInfoRequest(fromAddr, sim);
        return;
    }

    pktType = getPacketType(buf, len);

    /* A Bot Host control connection sends its join, pings, channel frames
     * and its quit, and nothing else. */
    if (serverFindBotHost(fromAddr) >= 0) {
        switch (pktType) {
        case PACKET_JOIN_REQUEST:
            serverHandleJoinRequest(buf, len, fromAddr, sim);
            break;
        case PACKET_PING:
            (void)serverBotHostHandlePing(buf, len, fromAddr);
            break;
        case PACKET_CHANNEL:
            (void)serverBotHostHandleChannel(buf, len, fromAddr);
            break;
        case PACKET_QUIT:
            (void)serverBotHostHandleQuit(sim, fromAddr);
            break;
        default:
            break;
        }
        return;
    }

    /* A Bot Host bot connection plays a bot: what a bot has no use for
     * (the lobby, uploads, logs, WBN) is dropped. */
    {
        int bIdx = serverFindClient(fromAddr);
        if (bIdx >= 0 && udpServer.clients[bIdx].botSlot) {
            switch (pktType) {
            case PACKET_JOIN_REQUEST:
            case PACKET_INPUT:
            case PACKET_PING:
            case PACKET_CHANNEL:
            case PACKET_COMMAND_TICK:
            case PACKET_QUIT:
            case PACKET_MAP_DL_READY:
            case PACKET_MAP_RESYNC_REQUEST:
                break;
            default:
                return;
            }
        }
    }

    switch (pktType) {
        case PACKET_BOT_HOST_ANNOUNCE:
            serverBotHostHandleAnnounce(sim, buf, len, fromAddr);
            break;
        case PACKET_BOT_POOL_CHALLENGE:
        case PACKET_BOT_POOL_REGISTERED:
        case PACKET_BOT_POOL_UPDATE_ACK:
        case PACKET_BOT_POOL_ERROR:
            /* From the bot pool's tracker; from any other address they are
             * dropped. */
            (void)serverBotPoolHandlePacket(buf, len, fromAddr);
            break;
        case PACKET_JOIN_REQUEST:
            serverHandleJoinRequest(buf, len, fromAddr, sim);
            break;
        case PACKET_INPUT:
            serverHandleInput(buf, len, fromAddr, sim);
            break;
        case PACKET_PING:
            handlePing(sim, buf, len, fromAddr);
            break;
        case PACKET_CHANNEL:
            handleChannel(sim, buf, len, fromAddr);
            break;
        case PACKET_COMMAND_TICK:
            handleCommandTick(sim, buf, len, fromAddr);
            break;
        case PACKET_QUIT:
            handleQuit(sim, buf, len, fromAddr);
            break;
        case PACKET_MAP_DL_READY:
            handleMapDlReady(sim, buf, len, fromAddr);
            break;
        case PACKET_MAP_RESYNC_REQUEST:
            handleMapResyncRequest(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_MAP_LIST_REQ:
            handleLobbyMapListReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_SCENARIO_LIST_REQ:
            handleLobbyScenarioListReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_MAP_USE_LOCAL:
            handleLobbyMapUseLocal(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_MAP_UPLOAD_BEGIN:
            handleLobbyMapUploadBegin(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_MAP_SEARCH_REQ:
            handleLobbyMapSearchReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_MAP_PREVIEW_REQ:
            handleLobbyMapPreviewReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_SCENARIO_DETAILS_REQ:
            handleLobbyScenarioDetailsReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_BRAIN_DOCS_REQ:
            handleLobbyBrainDocsReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_BOT_POOL_REQ:
            handleLobbyBotPoolReq(sim, buf, len, fromAddr);
            break;
        case PACKET_LOBBY_SCRIPT_FETCH_REQ:
            handleLobbyScriptFetchReq(sim, buf, len, fromAddr);
            break;
        case PACKET_ROUND_LOG_REQ:
            handleRoundLogReq(sim, buf, len, fromAddr);
            break;
        case PACKET_WBN_REAUTH:
            handleWbnReauth(sim, buf, len, fromAddr);
            break;
        case PACKET_PUNCH_NOTIFY:
            handlePunchNotify(sim, buf, len, fromAddr);
            break;
        case PACKET_PUNCH_PROBE_REPLY:
            handlePunchProbeReply(sim, buf, len, fromAddr);
            break;
        case PACKET_PUNCH_NOTIFY6:
            handlePunchNotify6(sim, buf, len, fromAddr);
            break;
        case PACKET_PUNCH_PROBE_REPLY6:
            handlePunchProbeReply6(sim, buf, len, fromAddr);
            break;
        default:
            break;
        }
}
