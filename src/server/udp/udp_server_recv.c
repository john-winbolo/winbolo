/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          UDP Server Recv
 *Filename:      udp_server_recv.c
 *Author:        John Morrison
 *Purpose:
 *  The server transport's inbound datagram path, split
 *  out of transport_udp_server.c.
 *    - The dedicated recv thread and the single-producer
 *      / single-consumer ring it fills.
 *    - The two per-tick drain entry points that empty it,
 *      polled and threaded.
 *    - The network impairment rig those two feed, on the
 *      inbound and the outbound paths.
 *********************************************************/

#include <stdio.h>                         /* fprintf, stderr — queue-full warning */

#include "transport_udp_internal.h"        /* UDP_MAX_PAYLOAD, udpRecvFrom,
                                            * udpRecvFromLocal, SDL3 */
#include "transport_udp_server_internal.h" /* udpServer, RecvQueueEntry, RECV_QUEUE_SIZE,
                                            * serverProcessPacket, srvSendToWire,
                                            * LOBBY_REQ_COOLDOWN_TICKS */
#include "server_sim.h"                    /* ServerSim */
#include "net_impair.h"                    /* NetImpair, netImpairPop, NET_IMPAIR_MAX_PACKET,
                                            * WB_ENABLE_NETIMPAIR */
#include "../../common/wb_log.h"           /* WB_LOG_INFO, WB_LOG_WARN, WB_LOG_CAT_NET */
#include "../../common/mp_diag_log.h"      /* mpDiagLog */

/* ---- Server dedicated recv thread ----
 * A background thread continuously polls the server socket and queues
 * packets into an SPSC ring buffer.  The timer callback drains the
 * queue each tick, keeping packet processing on the main thread.
 *
 * The ring is drained once per 20ms server tick, so it must hold a full
 * tick's worth of inbound bursts (many clients plus join/info-request and
 * resync traffic) or packets are dropped. Each entry is ~1.4 KB, so 1024
 * slots cost ~1.4 MB — cheap insurance against burst-driven drops. */

static RecvQueueEntry recvQueue[RECV_QUEUE_SIZE];
static SDL_AtomicInt  recvQueueHead;  /* written by recv thread */
static SDL_AtomicInt  recvQueueTail;  /* written by timer thread */
static SDL_AtomicInt  recvThreadRunning;
static SDL_Thread    *recvThread = NULL;
static SOCKET         recvThreadSock = INVALID_SOCKET; /* copy for thread */
static uint32_t       recvDropCount = 0; /* packets dropped due to full queue */
#if WB_ENABLE_NETIMPAIR
static SDL_AtomicInt  recvSeenTotal;     /* every datagram read, queued or not */
#endif

static int SDLCALL serverRecvThreadFunc(void *userdata) {
    (void)userdata;
    SOCKET sock = recvThreadSock;

    while (SDL_GetAtomicInt(&recvThreadRunning)) {
        fd_set readfds;
        struct timeval tv;
        int selRet;

        if (sock == INVALID_SOCKET) break;

        FD_ZERO(&readfds);
        FD_SET(sock, &readfds);
        tv.tv_sec = 0;
        tv.tv_usec = 1000; /* 1ms timeout */

        selRet = select((int)(sock + 1), &readfds, NULL, NULL, &tv);
        if (selRet <= 0) continue;

        /* Drain all available packets from the socket */
        while (SDL_GetAtomicInt(&recvThreadRunning)) {
            int head = SDL_GetAtomicInt(&recvQueueHead);
            int tail = SDL_GetAtomicInt(&recvQueueTail);
            int next = (head + 1) % RECV_QUEUE_SIZE;

            if (next == tail) {
                /* Queue full — drop packet by reading and discarding */
                uint8_t discard[UDP_MAX_PAYLOAD];
                BoloAddr discardAddr;
                int ret = udpRecvFrom(sock, discard, (int)sizeof(discard),
                                      &discardAddr);
                if (ret <= 0) break;
                recvDropCount++;
#if WB_ENABLE_NETIMPAIR
                SDL_AddAtomicInt(&recvSeenTotal, 1);
#endif
                if ((recvDropCount & 255) == 1) {
                    fprintf(stderr, "[UDP SERVER] Recv queue full, dropped %u packets\n",
                            recvDropCount);
                }
                continue;
            }

            {
                RecvQueueEntry *entry = &recvQueue[head];
                /* udpRecvFromLocal reads the source into a sockaddr_storage
                 * and converts it; a source of another family reads as -1.
                 * It also records the address the datagram was sent to. */
                int ret = udpRecvFromLocal(sock, entry->data, UDP_MAX_PAYLOAD,
                                           &entry->fromAddr, &entry->localAddr);
                if (ret <= 0) break; /* No more data or error */
                entry->len = ret;
                SDL_SetAtomicInt(&recvQueueHead, next);
#if WB_ENABLE_NETIMPAIR
                /* After the head moves, so a reader that sees the count
                 * also sees the entry in the ring. */
                SDL_AddAtomicInt(&recvSeenTotal, 1);
#endif
            }
        }
    }
    return 0;
}

/* Empty the ring and start the recv thread on a copy of the server socket.
 * The copy is what lets transportUdpServerDestroy close the socket without
 * racing the thread. A thread that fails to start leaves recvThreadRunning
 * clear, and the caller falls back to the polled receive path. */
void udpServerRecvThreadStart(SOCKET sock) {
    SDL_SetAtomicInt(&recvQueueHead, 0);
    SDL_SetAtomicInt(&recvQueueTail, 0);
    recvDropCount = 0;
#if WB_ENABLE_NETIMPAIR
    SDL_SetAtomicInt(&recvSeenTotal, 0);
#endif
    recvThreadSock = sock;
    SDL_SetAtomicInt(&recvThreadRunning, 1);
    recvThread = SDL_CreateThread(serverRecvThreadFunc, "SrvRecv", NULL);
    if (recvThread) {
        WB_LOG_INFO(WB_LOG_CAT_NET, "recv thread started");
    } else {
        WB_LOG_WARN(WB_LOG_CAT_NET,
            "failed to create recv thread, using polled fallback: %s",
            SDL_GetError());
        SDL_SetAtomicInt(&recvThreadRunning, 0);
    }
}

/* Ask the recv thread to stop and wait for it. A no-op when no thread is
 * running, so the caller can run it unconditionally. */
void udpServerRecvThreadStop(void) {
    if (recvThread) {
        SDL_SetAtomicInt(&recvThreadRunning, 0);
        SDL_WaitThread(recvThread, NULL);
        recvThread = NULL;
        recvThreadSock = INVALID_SOCKET;
    }
}

/* Packets the recv thread discarded because the ring was full, since the
 * thread last started. */
uint32_t udpServerRecvDropCount(void) {
    return recvDropCount;
}

/* Runtime network impairment (delay/jitter/loss/burst) on the server's
 * inbound (client->server) and outbound (server->client) datagram paths.
 * Disabled unless transportUdpServerSetNetImpair() enables them.  Driven
 * only from the per-tick recv/drain entry points — never from the recv
 * thread, since bolo_rand is not thread-safe. */
NetImpair srvImpairIn;
NetImpair srvImpairOut;

bool srvImpairPeerFixed(const NetImpair *ni, const BoloAddr *addr) {
    struct in_addr v4;
    if (!ni->cfg.lanOnly) {
        return true;
    }
    if (boloAddrV4(addr, &v4)) {
        if (!netImpairAddrIsLan(ntohl(v4.s_addr))) {
            return false;  /* an internet peer already has its own lag */
        }
    } else {
        /* IPv6: loopback, link-local fe80::/10 and unique local fc00::/7. */
        const uint8_t *b = boloAddrV6Bytes(addr);
        if (!boloAddrIsLoopback(addr) && !boloAddrIsLinkLocal(addr) &&
            (b == NULL || (b[0] & 0xfe) != 0xfc)) {
            return false;
        }
    }
    /* udpServer.botHostAllow is the -bothosts list, IPv4 in network order.
     * A listed host is on the LAN, but its bots must not get the extra
     * lag. Any port matches: a host's bot connections come from ports of
     * their own. */
    {
        int i;
        for (i = 0; i < udpServer.botHostAllowCount; i++) {
            if (boloAddrIsV4(addr) &&
                udpServer.botHostAllow[i].ip == v4.s_addr) {
                return false;
            }
        }
    }
    return true;
}

bool srvImpairPeer(const NetImpair *ni, const BoloAddr *addr) {
    if (!srvImpairPeerFixed(ni, addr)) return false;
    if (!ni->cfg.lanOnly) return true;
    /* A connected Bot Host that is not a player's (one taken by the key,
     * or the server's own child) and each of its bot connections: the same
     * rule. Here the port must match too, as such a host can be on the
     * computer of a player who is to get the lag. A player's built-in host
     * keeps the lag: its bots play over that player's link. */
    {
        int i;
        int h = serverFindBotHost(addr);
        if (h >= 0 && !udpServer.botHosts[h].playerHost) return false;
        for (i = 0; i < MAX_TANKS; i++) {
            int sh;
            if (!udpServer.clients[i].connected ||
                !udpServer.clients[i].botSlot ||
                !boloAddrEqual(&udpServer.clients[i].addr, addr)) {
                continue;
            }
            sh = udpServer.botSeats[i].host;
            if (sh >= 0 && sh < MAX_BOT_HOSTS &&
                udpServer.botHosts[sh].connected &&
                !udpServer.botHosts[sh].playerHost) {
                return false;
            }
        }
    }
    return true;
}

void transportUdpServerSetNetImpair(const char *spec) {
#if WB_ENABLE_NETIMPAIR
    NetImpairConfig cfg;
    if (spec == NULL || !netImpairParseConfig(spec, &cfg)) {
        WB_LOG_WARN(WB_LOG_CAT_NET,
            "netimpair: bad spec '%s' — impairment left off",
            spec ? spec : "(null)");
        return;
    }
    netImpairEnable(&srvImpairIn, &cfg);
    netImpairEnable(&srvImpairOut, &cfg);
    WB_LOG_INFO(WB_LOG_CAT_NET,
        "netimpair enabled: delay=%ums jitter=%ums loss=%u%% burst=%u "
        "lanonly=%d",
        (unsigned)cfg.baseDelayMs, (unsigned)cfg.jitterMs,
        (unsigned)cfg.lossPercent, (unsigned)cfg.burstLossLen,
        cfg.lanOnly ? 1 : 0);
#else
    /* Impairment tooling compiled out (WB_ENABLE_NETIMPAIR == 0). */
    (void)spec;
#endif
}

/* Decrement each connected client's per-tick rate-limit window for
 * lobby setter packets (LOBBY_SET_SETTING, LOBBY_PREVIEW_RANDOM, etc.).
 * Called once per server tick from whichever receive path is active —
 * without this, a client's cooldown would stick at LOBBY_REQ_COOLDOWN_TICKS
 * after its first rate-limited request and every subsequent one would be
 * silently dropped. */
static void udpServerTickPerClientCooldowns(void) {
    for (int i = 0; i < MAX_TANKS; i++) {
        SDL_assert(udpServer.clientReqCooldownTicks[i] <= LOBBY_REQ_COOLDOWN_TICKS);
        if (udpServer.clientReqCooldownTicks[i] > 0) {
            udpServer.clientReqCooldownTicks[i]--;
        }
    }
}

/* Handle one datagram with its source and local address recorded in
 * udpServer for the length of serverProcessPacket, so srvSendTo can answer
 * from the address it arrived on. serverProcessPacket returns on every path,
 * so the clear after it runs on every path too. localAddr NULL means none
 * was reported. Both receive paths below hand every datagram through here,
 * from serverInstanceTick with the server mutex held, so one datagram is
 * handled at a time. */
static void srvHandleDatagram(ServerSim *sim, uint8_t *buf, int len,
                              BoloAddr *fromAddr, const BoloAddr *localAddr) {
    udpServer.rxFromAddr = *fromAddr;
    if (localAddr != NULL) {
        udpServer.rxLocalAddr = *localAddr;
    } else {
        boloAddrClear(&udpServer.rxLocalAddr);
    }
    serverProcessPacket(sim, buf, len, fromAddr);
    boloAddrClear(&udpServer.rxFromAddr);
    boloAddrClear(&udpServer.rxLocalAddr);
}

#if WB_ENABLE_NETIMPAIR
/* A console "netimpair" request the tick thread has not yet put in place.
 * Written and read with the server mutex held: the console thread writes
 * it, srvDrainImpair reads it. */
static bool            s_impairPending = false;
static bool            s_impairPendingOff = false;
static NetImpairConfig s_impairPendingCfg;

bool transportUdpServerNetImpairRequest(const char *spec) {
    NetImpairConfig cfg;
    if (spec == NULL) {
        s_impairPendingOff = true;
        s_impairPending = true;
        return true;
    }
    if (!netImpairParseConfig(spec, &cfg)) {
        return false;
    }
    s_impairPendingCfg = cfg;
    s_impairPendingOff = false;
    s_impairPending = true;
    return true;
}

void transportUdpServerNetImpairDescribe(char *msg, size_t msgLen) {
    NetImpairConfig tmp;   /* the pending config with the clamps that
                            * netImpairSetConfig makes */
    const NetImpairConfig *cfg = &srvImpairIn.cfg;
    bool on = netImpairEnabled(&srvImpairIn);
    if (s_impairPending) {
        on = !s_impairPendingOff;
        if (on) {
            tmp = s_impairPendingCfg;
            if (tmp.burstLossLen < 1) tmp.burstLossLen = 1;
            if (tmp.lossPercent > 100) tmp.lossPercent = 100;
            if (tmp.dupPercent > 100) tmp.dupPercent = 100;
            cfg = &tmp;
        }
    }
    if (!on) {
        snprintf(msg, msgLen, "off");
    } else {
        netImpairDescribe(cfg, msg, msgLen);
    }
}

/* Put a console request in place. Tick thread, server mutex held. Off
 * delivers every queued packet now, then clears both layers. */
static void srvApplyImpairRequest(ServerSim *sim) {
    char desc[96];
    if (!s_impairPending) {
        return;
    }
    s_impairPending = false;
    if (s_impairPendingOff) {
        uint8_t pbuf[NET_IMPAIR_MAX_PACKET];
        BoloAddr paddr;
        int plen;
        while ((plen = netImpairPop(&srvImpairIn, pbuf, sizeof(pbuf),
                                    &paddr, UINT64_MAX)) > 0) {
            srvHandleDatagram(sim, pbuf, plen, &paddr, NULL);
        }
        while ((plen = netImpairPop(&srvImpairOut, pbuf, sizeof(pbuf),
                                    &paddr, UINT64_MAX)) > 0) {
            srvSendToWire(pbuf, plen, &paddr);
        }
        netImpairInit(&srvImpairIn);
        netImpairInit(&srvImpairOut);
        mpDiagLog("[netimpair] console: off");
        return;
    }
    netImpairSetConfig(&srvImpairIn, &s_impairPendingCfg);
    netImpairSetConfig(&srvImpairOut, &s_impairPendingCfg);
    netImpairDescribe(&srvImpairIn.cfg, desc, sizeof(desc));
    mpDiagLog("[netimpair] console: %s", desc);
}
#endif

/* Release any datagrams now due from the impairment queues: inbound
 * packets back into serverProcessPacket, outbound packets onto the wire.
 * Both pops are no-ops while their layer is disabled (nothing queued), so
 * the disabled path is byte-for-byte the direct path.  Called from the
 * per-tick recv/drain entry points only — never the recv thread. The
 * inbound queue keeps no local address, so a delayed datagram is handled
 * with none. */
static void srvDrainImpair(ServerSim *sim) {
    uint8_t pbuf[NET_IMPAIR_MAX_PACKET];
    BoloAddr paddr;
    uint64_t now = srvNow();
    int plen;

#if WB_ENABLE_NETIMPAIR
    srvApplyImpairRequest(sim);
#endif
    while ((plen = netImpairPop(&srvImpairIn, pbuf, sizeof(pbuf),
                                &paddr, now)) > 0) {
        srvHandleDatagram(sim, pbuf, plen, &paddr, NULL);
    }
    while ((plen = netImpairPop(&srvImpairOut, pbuf, sizeof(pbuf),
                                &paddr, now)) > 0) {
        srvSendToWire(pbuf, plen, &paddr);
    }

#if WB_ENABLE_NETIMPAIR
    /* Once-per-second impairment-queue summary so genuine injected loss
     * (overflow = the 512-slot queue filled, the only drop path when loss=0)
     * can be told apart from jitter-induced reordering — which is not loss at
     * all but shows up on the per-player [netstat] line as stale= when an
     * overtaken packet arrives after a newer one and is discarded. If overflow
     * holds at 0 while stale climbs, the "loss" is reordering, not drops. */
    if (netImpairEnabled(&srvImpairIn) || netImpairEnabled(&srvImpairOut)) {
        static uint64_t lastImpairLogMs = 0;
        if (now - lastImpairLogMs >= 1000) {
            lastImpairLogMs = now;
            mpDiagLog("[netimpair] in: q=%d overflow=%u  out: q=%d overflow=%u",
                      srvImpairIn.count, (unsigned)srvImpairIn.overflowDrops,
                      srvImpairOut.count, (unsigned)srvImpairOut.overflowDrops);
        }
    }
#endif
}

/* The packets alone, with no new tick: the socket (polled fallback) or the
 * recv thread's queue. transportUdpServerRecv and
 * transportUdpServerDrainRecvQueue start a tick and then call these; the
 * lockstep wait (transportUdpServerLockstepWait) calls them inside a tick,
 * so the tick count, the cooldowns and the per-tick input count stay as
 * they are. */
static void srvRecvPackets(ServerSim *sim) {
    uint8_t buf[UDP_MAX_PAYLOAD];
    BoloAddr fromAddr;
    BoloAddr localAddr;
    int len;

    while ((len = udpRecvFromLocal(udpServer.sock, buf, sizeof(buf), &fromAddr,
                                   &localAddr)) > 0) {
        if (netImpairEnabled(&srvImpairIn) &&
            srvImpairPeer(&srvImpairIn, &fromAddr)) {
            netImpairOffer(&srvImpairIn, buf, len, &fromAddr,
                           srvNow());
        } else {
            srvHandleDatagram(sim, buf, len, &fromAddr, &localAddr);
        }
    }
    srvDrainImpair(sim);
}

static void srvDrainQueuePackets(ServerSim *sim) {
    int head, tail;

    tail = SDL_GetAtomicInt(&recvQueueTail);
    head = SDL_GetAtomicInt(&recvQueueHead);

    while (tail != head) {
        RecvQueueEntry *entry = &recvQueue[tail];
        if (netImpairEnabled(&srvImpairIn) &&
            srvImpairPeer(&srvImpairIn, &entry->fromAddr)) {
            netImpairOffer(&srvImpairIn, entry->data, entry->len,
                           &entry->fromAddr, srvNow());
        } else {
            srvHandleDatagram(sim, entry->data, entry->len, &entry->fromAddr,
                              &entry->localAddr);
        }
        tail = (tail + 1) % RECV_QUEUE_SIZE;
        SDL_SetAtomicInt(&recvQueueTail, tail);
        /* Re-read head in case more packets arrived during processing */
        head = SDL_GetAtomicInt(&recvQueueHead);
    }
    srvDrainImpair(sim);
}

void transportUdpServerRecvPacketsOnly(ServerSim *sim) {
    if (!udpServer.running) return;
    if (recvThread != NULL) {
        srvDrainQueuePackets(sim);
    } else {
        srvRecvPackets(sim);
    }
}

/* Receive all pending packets from clients (polled fallback) */
void transportUdpServerRecv(ServerSim *sim) {
    int c;

    if (!udpServer.running) return;

    udpServerTickPerClientCooldowns();

    for (c = 0; c < MAX_TANKS; c++) {
        udpServer.clients[c].inputsThisTick = 0;
    }

    udpServer.tickCount++;

    srvRecvPackets(sim);
}

/* Drain the recv thread's packet queue (called from timer callback) */
void transportUdpServerDrainRecvQueue(ServerSim *sim) {
    int c;

    if (!udpServer.running) return;

    udpServerTickPerClientCooldowns();

    for (c = 0; c < MAX_TANKS; c++) {
        udpServer.clients[c].inputsThisTick = 0;
    }

    udpServer.tickCount++;

    srvDrainQueuePackets(sim);
}

/* Returns true if a dedicated recv thread is running */
bool transportUdpServerHasRecvThread(void) {
    return recvThread != NULL;
}

/* Datagrams the recv thread has queued that the next drain will consume.
 * Reads the same two atomics the drain does, so it is safe to call from
 * another thread and costs nothing but two loads.
 *
 * For the loopback tests: they pump the client and the server in lockstep
 * and need the thread to have delivered before the server tick runs, and
 * asking is the only way to know it has. */
int transportUdpServerRecvQueuePending(void) {
    int head = SDL_GetAtomicInt(&recvQueueHead);
    int tail = SDL_GetAtomicInt(&recvQueueTail);
    int n = head - tail;
    if (n < 0) n += RECV_QUEUE_SIZE;
    return n;
}

#if WB_ENABLE_NETIMPAIR
/* Datagrams the recv thread has read off the socket since it started, the
 * ones it had to drop for a full ring included. It only goes up, so a
 * loopback test that knows how many datagrams its clients have put on the
 * wire can wait for this to reach that number before it ticks the server,
 * and know that the drain will see every one of them. Test build only
 * (server_static_test); a shipping server keeps no such count. */
uint32_t transportUdpServerRecvSeenCount(void) {
    return (uint32_t)SDL_GetAtomicInt(&recvSeenTotal);
}
#endif
