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

/* src/bolo/net_impair.h */

#ifndef NET_IMPAIR_H
#define NET_IMPAIR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bolo_addr.h"      /* BoloAddr */

/*
 * WB_ENABLE_NETIMPAIR — master compile-time switch for the network
 * impairment tooling.  OFF (0) in every shipping build: the dedicated
 * server's `-netimpair` flag is removed from the CLI and its usage text,
 * and the client's WB_NETIMPAIR environment variable is ignored, so
 * impairment can never be enabled at runtime.  To use the tooling for
 * local lag/loss testing, change the 0 below to 1 and rebuild.
 */
#ifndef WB_ENABLE_NETIMPAIR
#define WB_ENABLE_NETIMPAIR 0
#endif

/*
 * Runtime, seedable network-impairment layer.  Wraps datagram send/recv
 * on either endpoint with configurable delay, jitter, loss, burst loss and
 * duplication so a developer can reproduce a lossy/laggy/duplicating path on
 * localhost.
 *
 * The module is pure: no sockets, no clock reads, no SDL.  The current
 * time is always passed in as a uint64_t nowMs.  All randomness comes
 * from the process-global bolo_rand() stream (src/bolo/public/bolo_rand.h)
 * — the module never seeds it — so a run made under a fixed bolo_srand()
 * seed produces the same drop/delay/reorder sequence every time.
 *
 * Per-datagram delay (base + per-packet jitter) is stored on each queued
 * packet, and netImpairPop releases the smallest-deliverAt packet that is
 * due.  Jitter therefore reorders packets naturally.
 */

typedef struct {
    uint32_t baseDelayMs;
    uint32_t jitterMs;
    uint32_t lossPercent;   /* 0-100 */
    uint32_t burstLossLen;  /* consecutive drops per loss event; min 1 */
    uint32_t dupPercent;    /* 0-100; chance a queued packet is duplicated */
    bool     lanOnly;       /* the caller impairs LAN peers only (see
                             * netImpairAddrIsLan); the layer itself does
                             * not read it */
} NetImpairConfig;

#define NET_IMPAIR_QUEUE_SIZE 512
#define NET_IMPAIR_MAX_PACKET 2048

typedef struct { /* one queued datagram */
    uint8_t data[NET_IMPAIR_MAX_PACKET];
    int len;
    BoloAddr addr;
    uint64_t deliverAt;
    bool inUse;
} NetImpairPacket;

typedef struct {
    bool enabled;
    NetImpairConfig cfg;
    NetImpairPacket queue[NET_IMPAIR_QUEUE_SIZE];
    int count;
    uint32_t burstRemaining;
    uint32_t overflowDrops;  /* packets dropped because the queue was full */
} NetImpair;

/* Zero the layer and leave it disabled. */
void netImpairInit(NetImpair *ni);

/* Parse "delay=75,jitter=30,loss=2,burst=2,dup=5,lanonly=1".  All keys
 * optional; defaults 0/0/0/1/0/0.  Unknown key or malformed value returns
 * false (out unspecified).  loss and dup clamp to 0-100; burst clamps to a
 * minimum of 1; lanonly must be 0 or 1. */
bool netImpairParseConfig(const char *spec, NetImpairConfig *out);

/* True when an IPv4 address (host byte order) is loopback (127.0.0.0/8),
 * private (10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16) or link-local
 * (169.254.0.0/16).  With lanonly=1 the server impairs only peers for
 * which this is true.  Carrier NAT (100.64.0.0/10) is left out on
 * purpose: those peers are on the internet side of the ISP, not on the
 * LAN.  The transport is IPv4 only, so there is no IPv6 form. */
bool netImpairAddrIsLan(uint32_t ipHostOrder);

/* Enable with the given config (re-initialises queue state). */
void netImpairEnable(NetImpair *ni, const NetImpairConfig *cfg);

/* Enable with a new config and keep the queued packets: each one keeps
 * the delivery time it got. Clamps as netImpairEnable does. For a change
 * while the layer runs (the WinBoloDS console's "netimpair" command). */
void netImpairSetConfig(NetImpair *ni, const NetImpairConfig *cfg);

/* "delay=75 jitter=30 loss=2 burst=1 dup=0 lanonly=1" for a log line. */
void netImpairDescribe(const NetImpairConfig *cfg, char *buf, size_t cap);

bool netImpairEnabled(const NetImpair *ni);

/* Offer a datagram to the layer.  Returns false (caller sends/processes
 * directly, nothing copied) when the layer is disabled or the datagram is
 * larger than NET_IMPAIR_MAX_PACKET.  Otherwise the packet is dropped or
 * queued and true is returned. */
bool netImpairOffer(NetImpair *ni, const uint8_t *data, int len,
                    const BoloAddr *addr, uint64_t nowMs);

/* Release the smallest-deliverAt packet whose deliverAt <= nowMs, copying
 * it out and freeing the slot.  Returns the packet length, or -1 if none
 * is due. */
int  netImpairPop(NetImpair *ni, uint8_t *buf, int maxLen,
                  BoloAddr *addr, uint64_t nowMs);

#endif /* NET_IMPAIR_H */
