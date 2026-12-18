/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          UDP Server Tracker
 *Filename:      udp_server_tracker.c
 *Author:        John Morrison
 *Purpose:
 *  The server transport's outward-facing address work,
 *  split out of transport_udp_server.c.
 *    - Reports the game to the tracker as an
 *      INFO_RESPONSE.
 *    - Keeps the server's NAT mapping toward the tracker
 *      open, and drives the hole-punch queue that opens
 *      one toward a joiner.
 *    - Holds the public-address override those advertise.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#include "transport_udp_internal.h"        /* packHeader, packU32 */
#include "transport_udp_server_internal.h" /* udpServer, srvSendTo, buildInfoPacket,
                                            * PunchQueueEntry, INFO_PACKET,
                                            * serverSimGetTimeCreated, and via
                                            * bolo_addr.h bolo_resolve_addr */
#include "../../common/wb_log.h"

/* Public-address override populated by transportUdpServerSetPublicAddress
 * once libplum negotiates a UPnP/NAT-PMP/PCP mapping.  When non-empty the
 * INFO_PACKET build sites advertise these instead of the internal port
 * and a zero address. */
char           udpServerPublicIp[64];
unsigned short udpServerPublicPort;

PunchQueueEntry punchQueue[PUNCH_QUEUE_SIZE];

/* The tracker's addresses, looked up at most once every
 * TRACKER_ADDR_CACHE_MS. The update, the keepalive and the probe run on the
 * server tick, and a name lookup can block, so they share one answer rather
 * than each asking every time it sends: the probe alone is sent every ten
 * seconds. A lookup that fails is not kept, so the next send asks again, as
 * every send did before.
 *
 * first is the address BOLO_RESOLVE_PREFER gives. second6 is the tracker's
 * IPv6 address for a keepalive or probe sent a second time over IPv6: the
 * tracker can only push a punch notify or a probe reply to the server over a
 * path the server opened, so an IPv6 path is kept open beside the IPv4 one.
 * It is set when the server socket is dual stack, first is IPv4, this
 * machine has an IPv6 route and the tracker's name has an IPv6 address. A
 * tracker with no IPv4 address gives its IPv6 one as first and is not sent
 * to twice. Read and written on the tick thread only. */
#define TRACKER_ADDR_CACHE_MS 60000u

static struct {
    bool           valid;
    char           name[256];
    unsigned short port;
    int            sockFamily;
    uint64_t       atMs;
    BoloAddr       first;
    bool           haveSecond6;
    BoloAddr       second6;
} s_trackerAddrs;

void udpServerTrackerAddrCacheReset(void) {
    memset(&s_trackerAddrs, 0, sizeof(s_trackerAddrs));
}

/* Gives the tracker's address in *first and returns true, or returns false
 * when its name does not resolve. When second6 is not NULL, *haveSecond6
 * says whether *second6 holds the IPv6 address to send to as well. */
static bool trackerAddrs(const char *trackerAddr, unsigned short trackerPort,
                         BoloAddr *first, BoloAddr *second6,
                         bool *haveSecond6) {
    uint64_t now = SDL_GetTicks();

    if (!s_trackerAddrs.valid ||
        s_trackerAddrs.port != trackerPort ||
        s_trackerAddrs.sockFamily != udpServer.sockFamily ||
        strcmp(s_trackerAddrs.name, trackerAddr) != 0 ||
        now - s_trackerAddrs.atMs >= TRACKER_ADDR_CACHE_MS) {
        BoloAddr route;

        s_trackerAddrs.valid = false;
        if (strlen(trackerAddr) >= sizeof(s_trackerAddrs.name) ||
            bolo_resolve_addr(trackerAddr, trackerPort, BOLO_RESOLVE_PREFER,
                              &s_trackerAddrs.first) != 0) {
            return false;
        }
        s_trackerAddrs.haveSecond6 =
            udpServer.sockFamily == AF_INET6 &&
            boloAddrIsV4(&s_trackerAddrs.first) &&
            boloAddrLocalForRoute(AF_INET6, &route) &&
            bolo_resolve_addr(trackerAddr, trackerPort, AF_INET6,
                              &s_trackerAddrs.second6) == 0 &&
            boloAddrFamily(&s_trackerAddrs.second6) == AF_INET6 &&
            !boloAddrIsV4(&s_trackerAddrs.second6);
        snprintf(s_trackerAddrs.name, sizeof(s_trackerAddrs.name), "%s",
                 trackerAddr);
        s_trackerAddrs.port       = trackerPort;
        s_trackerAddrs.sockFamily = udpServer.sockFamily;
        s_trackerAddrs.atMs       = now;
        s_trackerAddrs.valid      = true;
    }
    *first = s_trackerAddrs.first;
    if (second6 != NULL && haveSecond6 != NULL) {
        *haveSecond6 = s_trackerAddrs.haveSecond6;
        if (s_trackerAddrs.haveSecond6) {
            *second6 = s_trackerAddrs.second6;
        }
    }
    return true;
}

/* Send an INFO_RESPONSE packet to the tracker so the game is listed. */
void transportUdpServerSendTrackerUpdate(ServerSim *sim,
                                         const char *trackerAddr,
                                         unsigned short trackerPort) {
    INFO_PACKET pkt;
    BYTE buf[sizeof(INFO_PACKET)];
    BoloAddr dest;

    if (trackerAddr == NULL ||
        !trackerAddrs(trackerAddr, trackerPort, &dest, NULL, NULL)) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET, "[TRACKER] Failed to resolve %s",
                        trackerAddr != NULL ? trackerAddr : "(null)");
        return;
    }

    buildInfoPacket(sim, &pkt);
    infoPacketEncode(buf, &pkt);

    srvSendToNoSource(buf, sizeof(buf), &dest);
}

void transportUdpServerSetPublicAddress(const char *externalIp,
                                        unsigned short externalPort) {
    if (externalPort == 0 || externalIp == NULL || externalIp[0] == '\0') {
        udpServerPublicIp[0] = '\0';
        udpServerPublicPort  = 0;
        return;
    }
    strncpy(udpServerPublicIp, externalIp, sizeof(udpServerPublicIp) - 1);
    udpServerPublicIp[sizeof(udpServerPublicIp) - 1] = '\0';
    udpServerPublicPort = externalPort;
}

void transportUdpServerSendNatKeepalive(ServerSim *sim,
                                        const char *trackerAddr,
                                        unsigned short trackerPort) {
    BoloAddr dest;
    BoloAddr dest6;
    bool haveDest6 = false;
    uint8_t buf[8];

    if (udpServer.sock == INVALID_SOCKET) return;
    if (trackerAddr == NULL || trackerAddr[0] == '\0') return;

    if (!trackerAddrs(trackerAddr, trackerPort, &dest, &dest6,
                      &haveDest6)) return;

    buf[0] = 'W';
    buf[1] = 'B';
    buf[2] = 'K';
    buf[3] = 'A';
    /* 4-byte game token = serverSimGetTimeCreated(sim), big-endian. Tracker's exact-
     * match path uses (sourceIp, starttime) so multiple games behind one
     * NAT each refresh their own entry. */
    packU32(buf + 4, (uint32_t)serverSimGetTimeCreated(sim));

    srvSendToNoSource(buf, sizeof(buf), &dest);
    if (haveDest6) {
        srvSendToNoSource(buf, sizeof(buf), &dest6);
    }
}

void transportUdpServerSendPunchProbe(const char *trackerAddr,
                                      unsigned short trackerPort) {
    BoloAddr dest;
    BoloAddr dest6;
    bool haveDest6 = false;
    uint8_t buf[PACKET_HEADER_SIZE];

    if (udpServer.sock == INVALID_SOCKET) return;
    if (trackerAddr == NULL || trackerAddr[0] == '\0') return;

    if (!trackerAddrs(trackerAddr, trackerPort, &dest, &dest6,
                      &haveDest6)) return;

    packHeader(buf, PACKET_PUNCH_PROBE_REQUEST, 0);

    srvSendToNoSource(buf, sizeof(buf), &dest);
    if (haveDest6) {
        srvSendToNoSource(buf, sizeof(buf), &dest6);
    }
}

void transportUdpServerDrainPunchQueue(void) {
    int i;
    if (udpServer.sock == INVALID_SOCKET) return;
    for (i = 0; i < PUNCH_QUEUE_SIZE; i++) {
        PunchQueueEntry *e = &punchQueue[i];
        uint8_t sentinel;
        if (e->packetsRemaining == 0) continue;
        if (e->ticksUntilNext > 0) {
            e->ticksUntilNext--;
            continue;
        }
        /* 1-byte sentinel — joiner's recv loop drops anything shorter
         * than PACKET_HEADER_SIZE (8 bytes), so this is harmless on
         * arrival; its only purpose is to open our outbound NAT
         * mapping toward the joiner. */
        sentinel = 'P';
        srvSendToNoSource(&sentinel, 1, &e->addr);
        e->packetsRemaining--;
        e->ticksUntilNext = PUNCH_BURST_INTERVAL;
    }
}
