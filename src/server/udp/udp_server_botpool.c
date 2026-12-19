/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          UDP server: the bot pool
 *Filename:      udp_server_botpool.c
 *Purpose:
 *  A dedicated server's place in the bot pool
 *  (bot_host_pool.h): it registers with the tracker from
 *  the game port socket, tells it the game's numbers, and
 *  says BYE on a normal exit. The Bot Hosts of the pool
 *  learn this server from the tracker and then announce
 *  and join as any Bot Host does (udp_server_bothost.c).
 *
 *  The tracker's name is looked up on a thread of its own,
 *  at the start and every few minutes, so the server tick
 *  never waits on a lookup.
 *
 *  Only WinBoloDS options turn the pool on. A game hosted
 *  from a client never calls transportUdpServerSetBotPool.
 *********************************************************/

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "transport_udp_server_internal.h"
#include "bot_host_pool.h"
#include "bot_pool_resolver.h"
#include "bot_host_link.h"   /* BOT_HOST_LINK_PROTO */
#include "machine_id.h"      /* machineRandomBytes */
#include "server_sim.h"
#include "server_sim_lifecycle.h" /* serverSimGetPassword */
#include "../../common/wb_log.h" /* WB_LOG_* */

/* The details and the numbers are built again this often (ticks). */
#define POOL_REFRESH_TICKS    25u

static struct {
    bool          on;          /* a pool key is set */
    bool          haveTracker; /* and a tracker to register with */
    BotPoolKey    key;
    uint8_t       keyId;
    char          region[BOT_POOL_REGION_LEN + 1];
    char          host[256];
    uint16_t      port;
    uint8_t       instanceId[BOT_POOL_ID_LEN];
    uint8_t       startId[BOT_POOL_ID_LEN];
    BotPoolResolver *resolver;
    bool          haveAddr;
    BoloAddr      addr;
    bool          failLogged;
    bool          clientInit;
    BotPoolClient client;
    uint32_t      refreshTick;
    bool          refreshAny;
    uint8_t       errorLogged; /* the last ERROR code written to the log */
    bool          ackLogged;
    uint8_t       ackHosts, ackServers;
} s_pool;

static void poolRandom(void *ctx, uint8_t *out, size_t n) {
    (void)ctx;
    machineRandomBytes(out, n);
}

static void poolResolverStop(void) {
    botPoolResolverStop(s_pool.resolver);
    s_pool.resolver = NULL;
}

const BotPoolKey *serverBotPoolKey(void) {
    return s_pool.on ? &s_pool.key : NULL;
}

bool transportUdpServerSetBotPool(struct ServerSim *sim, const char *host,
                                  uint16_t port, const BotPoolKey *key,
                                  uint8_t keyId, const char *region) {
    poolResolverStop();
    memset(&s_pool, 0, sizeof(s_pool));
    if (sim == NULL) return false;
    if (key == NULL) {
        /* Off. */
        serverBotHostPoolChanged(sim);
        return true;
    }
    if (key->len < BOT_POOL_KEY_MIN || key->len > BOT_POOL_KEY_MAX ||
        (region != NULL && !botPoolRegionOk(region)) ||
        (host != NULL && strlen(host) >= sizeof(s_pool.host))) {
        serverBotHostPoolChanged(sim);
        return false;
    }
    s_pool.on = true;
    s_pool.key = *key;
    s_pool.keyId = keyId;
    if (region != NULL) {
        SDL_strlcpy(s_pool.region, region, sizeof(s_pool.region));
    }
    machineRandomBytes(s_pool.instanceId, sizeof(s_pool.instanceId));
    machineRandomBytes(s_pool.startId, sizeof(s_pool.startId));
    if (host != NULL && host[0] != '\0') {
        SDL_strlcpy(s_pool.host, host, sizeof(s_pool.host));
        s_pool.port = port != 0 ? port : BOT_POOL_DEFAULT_PORT;
        s_pool.resolver = botPoolResolverStart(s_pool.host, s_pool.port);
        if (s_pool.resolver == NULL) {
            WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                            "[botpool] cannot start the lookup of %s; this "
                            "server does not register", s_pool.host);
        } else {
            s_pool.haveTracker = true;
            WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                            "[botpool] this server registers with the bot "
                            "pool at %s:%u (key id %u%s%s)", s_pool.host,
                            (unsigned)s_pool.port, (unsigned)keyId,
                            s_pool.region[0] != '\0' ? ", region " : "",
                            s_pool.region);
        }
    }
    serverBotHostPoolChanged(sim);
    return true;
}

/* The REGISTER body as the game is now. */
static void poolSetDetails(ServerSim *sim) {
    BotPoolServerDetails d;
    uint8_t body[BOT_POOL_MAX_BODY];
    const char *name = serverSimGetServerName(sim);
    const char *pw = serverSimGetPassword(sim);
    int n;

    memset(&d, 0, sizeof(d));
    memcpy(d.instanceId, s_pool.instanceId, BOT_POOL_ID_LEN);
    d.build[0] = BOLO_VERSION_MAJOR;
    d.build[1] = BOLO_VERSION_MINOR;
    d.build[2] = BOLO_VERSION_REVISION;
    d.linkProto = BOT_HOST_LINK_PROTO;
    d.gamePort = udpServerPublicPort != 0 ? udpServerPublicPort
                                          : udpServer.boundPort;
    /* Family 0: the tracker lists the address this packet comes from. */
    d.advFamily = 0;
    memcpy(d.startId, s_pool.startId, BOT_POOL_ID_LEN);
    if (serverBotHostCodeIsCustom()) d.flags |= BOT_POOL_SERVER_CUSTOM;
    if (serverSimIsLobbyEnabled(sim)) d.flags |= BOT_POOL_SERVER_LOBBY;
    if (pw != NULL && pw[0] != '\0') d.flags |= BOT_POOL_SERVER_PASSWORD;
    botPoolCleanText(s_pool.region, d.region, BOT_POOL_REGION_LEN);
    botPoolCleanText(name != NULL ? name : "", d.name, BOT_POOL_NAME_LEN);
    n = botPoolServerDetailsEncode(&d, body, sizeof(body));
    if (n > 0) botPoolClientSetDetails(&s_pool.client, body, (size_t)n);
}

static void poolSetUpdate(ServerSim *sim) {
    BotPoolServerUpdate u;
    uint8_t body[BOT_POOL_MAX_BODY];
    int n;
    serverBotPoolFillUpdate(sim, &u);
    n = botPoolServerUpdateEncode(&u, body, sizeof(body));
    if (n > 0) botPoolClientSetUpdate(&s_pool.client, body, (size_t)n);
}

/* The tracker's address from the lookup thread. */
static void poolTakeAddr(void) {
    BoloAddr a;
    bool have, failed = false;
    char text[64];

    if (s_pool.resolver == NULL) return;
    have = botPoolResolverGet(s_pool.resolver, &a, &failed);
    if (failed && !s_pool.failLogged) {
        s_pool.failLogged = true;
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[botpool] cannot resolve %s to an IPv4 address%s",
                        s_pool.host,
                        have ? "; the last address is kept" : "; trying again");
    } else if (!failed) {
        s_pool.failLogged = false;
    }
    if (!have) return;
    if (s_pool.haveAddr && boloAddrEqual(&s_pool.addr, &a)) return;
    if (s_pool.haveAddr) {
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[botpool] %s is at %s now; registering there",
                        s_pool.host,
                        boloAddrFormat(&a, text, sizeof(text)) ? text : "?");
        botPoolClientTrackerMoved(&s_pool.client, SDL_GetTicks());
    }
    s_pool.addr = a;
    s_pool.haveAddr = true;
}

void serverBotPoolService(struct ServerSim *sim) {
    uint8_t pkt[BOT_POOL_MAX_PACKET];
    uint64_t now;
    int n, guard = 0;
    uint8_t silent;

    if (sim == NULL || !s_pool.on || !s_pool.haveTracker ||
        udpServer.sock == INVALID_SOCKET) {
        return;
    }
    if (!s_pool.clientInit) {
        botPoolClientInit(&s_pool.client, BOT_POOL_ROLE_SERVER, s_pool.keyId,
                          &s_pool.key, poolRandom, NULL);
        s_pool.clientInit = true;
    }
    poolTakeAddr();
    if (!s_pool.haveAddr) return;
    if (!s_pool.refreshAny ||
        udpServer.tickCount - s_pool.refreshTick >= POOL_REFRESH_TICKS) {
        s_pool.refreshAny = true;
        s_pool.refreshTick = udpServer.tickCount;
        poolSetDetails(sim);
        poolSetUpdate(sim);
    }
    now = SDL_GetTicks();
    while (guard++ < 4 &&
           (n = botPoolClientTick(&s_pool.client, now, pkt, sizeof(pkt))) > 0) {
        srvSendToNoSource(pkt, n, &s_pool.addr);
    }
    silent = botPoolClientSilent(&s_pool.client);
    if (silent != 0) {
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[botpool] the tracker at %s:%u %s", s_pool.host,
                        (unsigned)s_pool.port, botPoolSilentText(silent));
    }
}

bool serverBotPoolHandlePacket(const uint8_t *buf, int len,
                               const BoloAddr *fromAddr) {
    uint8_t a[4], b[4];
    unsigned ev;

    if (!s_pool.on || !s_pool.haveTracker || !s_pool.clientInit ||
        !s_pool.haveAddr || buf == NULL || len <= 0 || fromAddr == NULL) {
        return false;
    }
    /* Only the tracker's own address and port. */
    if (!boloAddrV4Bytes(fromAddr, a) || !boloAddrV4Bytes(&s_pool.addr, b) ||
        memcmp(a, b, 4) != 0 ||
        boloAddrPort(fromAddr) != boloAddrPort(&s_pool.addr)) {
        return false;
    }
    ev = botPoolClientOnPacket(&s_pool.client, buf, (size_t)len,
                               SDL_GetTicks());
    if (ev & BOT_POOL_EV_REGISTERED) {
        s_pool.errorLogged = 0;
        s_pool.ackLogged = false;
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[botpool] registered with the bot pool at %s:%u; "
                        "it sees this server at %u.%u.%u.%u:%u",
                        s_pool.host, (unsigned)s_pool.port,
                        (unsigned)s_pool.client.seenAddr[0],
                        (unsigned)s_pool.client.seenAddr[1],
                        (unsigned)s_pool.client.seenAddr[2],
                        (unsigned)s_pool.client.seenAddr[3],
                        (unsigned)s_pool.client.seenPort);
        WB_LOG_INFO(WB_LOG_CAT_NET, "[botpool] registered at %s:%u",
                    s_pool.host, (unsigned)s_pool.port);
    }
    if ((ev & BOT_POOL_EV_ACK) &&
        (!s_pool.ackLogged ||
         s_pool.ackHosts != s_pool.client.lastAck.hosts ||
         s_pool.ackServers != s_pool.client.lastAck.servers)) {
        s_pool.ackLogged = true;
        s_pool.ackHosts = s_pool.client.lastAck.hosts;
        s_pool.ackServers = s_pool.client.lastAck.servers;
        WB_CONSOLE_INFO(WB_LOG_CAT_NET,
                        "[botpool] the pool has %u Bot Host%s and %u "
                        "server%s", (unsigned)s_pool.ackHosts,
                        s_pool.ackHosts == 1 ? "" : "s", (unsigned)s_pool.ackServers,
                        s_pool.ackServers == 1 ? "" : "s");
    }
    if ((ev & BOT_POOL_EV_ERROR) &&
        s_pool.errorLogged != s_pool.client.lastError) {
        s_pool.errorLogged = s_pool.client.lastError;
        WB_CONSOLE_WARN(WB_LOG_CAT_NET,
                        "[botpool] the tracker at %s:%u answers with error "
                        "%u: %s", s_pool.host, (unsigned)s_pool.port,
                        (unsigned)s_pool.client.lastError,
                        botPoolErrorText(s_pool.client.lastError));
        WB_LOG_WARN(WB_LOG_CAT_NET, "[botpool] tracker error %u",
                    (unsigned)s_pool.client.lastError);
    }
    return true;
}

void serverBotPoolShutdown(void) {
    if (s_pool.on && s_pool.haveTracker && s_pool.clientInit &&
        s_pool.haveAddr && udpServer.sock != INVALID_SOCKET) {
        uint8_t pkt[BOT_POOL_MAX_PACKET];
        int n = botPoolClientBye(&s_pool.client, pkt, sizeof(pkt));
        if (n > 0) {
            srvSendToNoSource(pkt, n, &s_pool.addr);
            WB_CONSOLE_INFO(WB_LOG_CAT_NET, "[botpool] left the bot pool");
        }
    }
    poolResolverStop();
    /* The key goes with the server. */
    SDL_memset(&s_pool, 0, sizeof(s_pool));
}

bool serverBotPoolRegistered(void) {
    return s_pool.on && s_pool.clientInit && s_pool.client.haveSession;
}
