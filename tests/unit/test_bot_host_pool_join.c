/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot pool join tests
 *Filename:      test_bot_host_pool_join.c
 *Purpose:
 *  A live server and Bot Host joins made here, packet by
 *  packet: which joins a server in the bot pool takes (the
 *  pool's proof, from the address its cookie was made for),
 *  which it refuses, that a join with no proof is judged by
 *  -bothostkey and -bothosts alone, with and without a pool,
 *  where a pool host's bot connections may come from, which
 *  announces from unlisted addresses are answered with an
 *  invite, and which places pool hosts leave free.
 *
 *  Every address is a loopback address.
 *********************************************************/

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"            /* MAP_STR_SIZE */
#include "platform_net.h"
#include "bolo_addr.h"
#include "wire_limits.h"       /* PACKET_MAX_PLAYER_NAME */
#include "netpacks.h"
#include "transport_udp.h"     /* WBN_JOIN_KEY_WIRE_LEN, JOIN_FLAG_BOT_HOST */
#include "transport_udp_internal.h" /* packHeader, getPacketType */
#include "transport_udp_server_internal.h"
#include "bot_host_link.h"
#include "bot_host_pool.h"
#include "threads.h"
#include "test_harness.h"
#include "loopback_harness.h"

static const char PJ_POOL_KEY[] = "winbolo-pool-test-key-0001";
#define PJ_LISTEN_PORT 27600

/* A Bot Host join as the Bot Host program sends it. */
static int pjJoinPacket(uint8_t *buf, const uint8_t *cookie,
                        const uint8_t keyField[JOIN_BOT_HOST_KEY_LEN],
                        uint8_t slots, const char *hostName,
                        uint16_t listenPort) {
    int pos = PACKET_HEADER_SIZE;
    memset(buf, 0, 512);
    packHeader(buf, PACKET_JOIN_REQUEST, 1);
    SDL_strlcpy((char *)buf + pos, "Bot Host", PACKET_MAX_PLAYER_NAME);
    pos += PACKET_MAX_PLAYER_NAME;
    pos += MAP_STR_SIZE;
    buf[pos++] = BOLO_VERSION_MAJOR;
    buf[pos++] = BOLO_VERSION_MINOR;
    buf[pos++] = BOLO_VERSION_REVISION;
    pos += WBN_JOIN_KEY_WIRE_LEN;
    buf[pos++] = JOIN_FLAG_BOT_HOST;
    buf[pos++] = 0;
    buf[pos++] = 0;
    pos += 2;
    if (cookie != NULL) memcpy(buf + pos, cookie, JOIN_COOKIE_LEN);
    pos += JOIN_COOKIE_LEN;
    memcpy(buf + pos, keyField, JOIN_BOT_HOST_KEY_LEN);
    pos += JOIN_BOT_HOST_KEY_LEN;
    buf[pos++] = slots;
    SDL_strlcpy((char *)buf + pos, hostName, JOIN_BOT_HOST_NAME_LEN);
    pos += JOIN_BOT_HOST_NAME_LEN;
    buf[pos++] = (uint8_t)(listenPort >> 8);
    buf[pos++] = (uint8_t)listenPort;
    return pos;
}

/* The pool's proof for a join with these fields and this cookie. */
static void pjProof(const BotPoolKey *key, const uint8_t cookie[16],
                    uint8_t slots, const char *hostName, uint16_t listenPort,
                    uint8_t out[64]) {
    uint8_t tail[BOT_POOL_JOIN_TAIL_LEN];
    memset(tail, 0, sizeof(tail));
    tail[0] = slots;
    SDL_strlcpy((char *)tail + 1, hostName, JOIN_BOT_HOST_NAME_LEN);
    tail[33] = (uint8_t)(listenPort >> 8);
    tail[34] = (uint8_t)listenPort;
    botPoolJoinProof(key, cookie, tail, out);
}

static bool pjCookie(const BoloAddr *a, uint8_t out[JOIN_COOKIE_LEN]) {
    return serverCookieCompute(a, serverCookieCurrentWindow(), out);
}

/* Send a join from `from` with the cookie made for cookieFor. slotsSent
 * may differ from the slots the key field was made for. */
static void pjSend(LoopbackHarness *h, const BoloAddr *from,
                   const BoloAddr *cookieFor, const uint8_t keyField[64],
                   uint8_t slotsSent, const char *hostName) {
    uint8_t buf[512], cookie[JOIN_COOKIE_LEN];
    BoloAddr src = *from;
    int len;
    threadsWaitForMutex();
    (void)pjCookie(cookieFor, cookie);
    len = pjJoinPacket(buf, cookie, keyField, slotsSent, hostName,
                       PJ_LISTEN_PORT);
    serverProcessPacket(h->sim, buf, len, &src);
    threadsReleaseMutex();
}

/* A join from `from` with the pool's proof, all of it right. */
static void pjSendProof(LoopbackHarness *h, const BotPoolKey *key,
                        const BoloAddr *from, const char *hostName) {
    uint8_t cookie[JOIN_COOKIE_LEN], proof[64];
    threadsWaitForMutex();
    (void)pjCookie(from, cookie);
    threadsReleaseMutex();
    pjProof(key, cookie, 3, hostName, PJ_LISTEN_PORT, proof);
    pjSend(h, from, from, proof, 3, hostName);
}

/* The connected host at a, or -1; *pool says whether it is a pool host. */
static int pjHost(const BoloAddr *a, bool *pool) {
    int idx;
    threadsWaitForMutex();
    idx = serverFindBotHost(a);
    if (idx >= 0 && pool != NULL) *pool = udpServer.botHosts[idx].poolHost;
    threadsReleaseMutex();
    return idx;
}

static void pjDrop(LoopbackHarness *h, const BoloAddr *a) {
    threadsWaitForMutex();
    (void)serverBotHostHandleQuit(h->sim, a);
    threadsReleaseMutex();
}

static void pjPlainKey(uint8_t out[64], const char *text) {
    memset(out, 0, 64);
    memcpy(out, text, strlen(text));
}

int run_bot_pool_join_paths(void) {
    LoopbackHarness h;
    BotPoolKey key, otherKey;
    BoloAddr a, aBot, b, c, d, listed, listedBot, e, eBot;
    uint8_t zero[64], plain[64], proof[64], cookie[JOIN_COOKIE_LEN];
    char err[64];
    char why[160];
    bool pool = false, ok;
    int idx;

    UT_ASSERT(botPoolKeyFromText(PJ_POOL_KEY, strlen(PJ_POOL_KEY), &key, err,
                                 sizeof(err)));
    UT_ASSERT(botPoolKeyFromText("another-pool-key-000002", 23, &otherKey,
                                 err, sizeof(err)));
    (void)boloAddrParse("127.0.0.2", 40100, &a);
    (void)boloAddrParse("127.0.0.2", 40177, &aBot);
    (void)boloAddrParse("127.0.0.3", 40100, &b);
    (void)boloAddrParse("127.0.0.4", 40100, &c);
    (void)boloAddrParse("127.0.0.5", 40100, &d);
    (void)boloAddrParse("127.0.0.9", 40100, &listed);
    (void)boloAddrParse("127.0.0.9", 40155, &listedBot);
    (void)boloAddrParse("127.0.0.6", 40100, &e);
    (void)boloAddrParse("127.0.0.6", 40199, &eBot);
    memset(zero, 0, sizeof(zero));

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "Joiner", /*lobbyMode*/ true,
                                       /*impairSpec*/ NULL, /*seed*/ 1u),
                  "harness start failed");

#define PJ_CHECK(cond, ...)                                                 \
    do {                                                                    \
        if (!(cond)) {                                                      \
            loopbackHarnessStop(&h);                                        \
            /* MSVC hands __VA_ARGS__ on as one argument. */                \
            snprintf(why, sizeof(why), __VA_ARGS__);                        \
            UT_ASSERT_MSG(0, "%s", why);                                    \
        }                                                                   \
    } while (0)

    /* ---- A server in the pool, with neither a key nor a list. ---- */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotPool(h.sim, NULL, 0, &key, 1, NULL);
    threadsReleaseMutex();
    PJ_CHECK(ok, "the pool key was not taken");

    /* No proof: refused. */
    pjSend(&h, &b, &b, zero, 3, "host-b");
    PJ_CHECK(pjHost(&b, NULL) < 0, "a join with an empty key field was "
                                   "taken by a pool server");
    /* The pool key itself in the key field: refused. */
    pjPlainKey(plain, PJ_POOL_KEY);
    pjSend(&h, &b, &b, plain, 3, "host-b");
    PJ_CHECK(pjHost(&b, NULL) < 0, "the raw pool key was taken as a proof");
    /* Another pool's key. */
    pjSendProof(&h, &otherKey, &b, "host-b");
    PJ_CHECK(pjHost(&b, NULL) < 0, "a proof made with another key was taken");
    /* The proof made for host A's address, sent from B with A's cookie:
     * the cookie is not B's, so the join is not even looked at. */
    threadsWaitForMutex();
    (void)pjCookie(&a, cookie);
    threadsReleaseMutex();
    pjProof(&key, cookie, 3, "host-a", PJ_LISTEN_PORT, proof);
    pjSend(&h, &b, &a, proof, 3, "host-a");
    PJ_CHECK(pjHost(&b, NULL) < 0, "a proof was taken from another address "
                                   "than its cookie was made for");
    /* The same proof from B with B's own cookie: the proof is wrong. */
    pjSend(&h, &b, &b, proof, 3, "host-a");
    PJ_CHECK(pjHost(&b, NULL) < 0, "the proof of another cookie was taken");
    /* A proof made for 3 slots in a join that says 5. */
    threadsWaitForMutex();
    (void)pjCookie(&b, cookie);
    threadsReleaseMutex();
    pjProof(&key, cookie, 3, "host-b", PJ_LISTEN_PORT, proof);
    pjSend(&h, &b, &b, proof, 5, "host-b");
    PJ_CHECK(pjHost(&b, NULL) < 0, "a join whose slots were changed after "
                                   "the proof was made was taken");

    /* The right proof from A: taken, as a pool host. */
    pjSendProof(&h, &key, &a, "host-a");
    idx = pjHost(&a, &pool);
    PJ_CHECK(idx >= 0, "a join with the right proof was refused");
    PJ_CHECK(pool, "the host that joined with the proof is not a pool host");
    /* Its bot connections come from its own address, any port, and from
     * no other. */
    threadsWaitForMutex();
    ok = serverBotSlotAddrAllowed(idx, &aBot) &&
         !serverBotSlotAddrAllowed(idx, &b);
    threadsReleaseMutex();
    PJ_CHECK(ok, "the address rule for a pool host's bot connections");
    pjDrop(&h, &a);

    /* ---- The pool and -bothostkey together. ---- */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotHostKey(h.sim, "sesame-key");
    threadsReleaseMutex();
    PJ_CHECK(ok, "the key was not taken");
    pjPlainKey(plain, "sesame-key");
    pjSend(&h, &c, &c, plain, 2, "host-c");
    idx = pjHost(&c, &pool);
    PJ_CHECK(idx >= 0, "-bothostkey no longer lets a host in beside a pool");
    PJ_CHECK(!pool, "a host that gave -bothostkey counts as a pool host");
    pjDrop(&h, &c);
    pjPlainKey(plain, "sesame-kez");
    pjSend(&h, &c, &c, plain, 2, "host-c");
    PJ_CHECK(pjHost(&c, NULL) < 0, "a wrong -bothostkey was taken");
    pjSendProof(&h, &key, &a, "host-a");
    PJ_CHECK(pjHost(&a, &pool) >= 0 && pool,
             "the proof is refused when -bothostkey is set too");
    pjDrop(&h, &a);

    /* ---- The pool and a -bothosts list (no key). ---- */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotHostKey(h.sim, "") &&
         transportUdpServerSetBotHostList(h.sim, "127.0.0.9:27600");
    threadsReleaseMutex();
    PJ_CHECK(ok, "the list was not taken");
    pjSend(&h, &listed, &listed, zero, 2, "host-listed");
    idx = pjHost(&listed, &pool);
    PJ_CHECK(idx >= 0 && !pool, "a listed host is no longer taken by the "
                                "list alone beside a pool");
    threadsWaitForMutex();
    ok = serverBotSlotAddrAllowed(idx, &listedBot) &&
         !serverBotSlotAddrAllowed(idx, &eBot);
    threadsReleaseMutex();
    PJ_CHECK(ok, "the address rule for a listed host's bot connections");
    pjDrop(&h, &listed);
    pjSend(&h, &d, &d, zero, 2, "host-d");
    PJ_CHECK(pjHost(&d, NULL) < 0, "an unlisted host with no proof was "
                                   "taken");
    pjSendProof(&h, &key, &e, "host-e");
    idx = pjHost(&e, &pool);
    PJ_CHECK(idx >= 0 && pool, "a pool host that is not on the -bothosts "
                               "list was refused");
    threadsWaitForMutex();
    ok = serverBotSlotAddrAllowed(idx, &eBot) &&
         !serverBotSlotAddrAllowed(idx, &listedBot) &&
         !serverBotSlotAddrAllowed(-1, &eBot);
    threadsReleaseMutex();
    PJ_CHECK(ok, "an unlisted pool host's bot connections must come from "
                 "its own address and only for its own seats");
    pjDrop(&h, &e);

    /* ---- No pool: the list and the key alone decide. ---- */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotPool(h.sim, NULL, 0, NULL, 0, NULL);
    threadsReleaseMutex();
    PJ_CHECK(ok && serverBotPoolKey() == NULL, "the pool did not turn off");
    pjSendProof(&h, &key, &e, "host-e");
    PJ_CHECK(pjHost(&e, NULL) < 0, "a proof was taken by a server in no "
                                   "pool");
    pjSend(&h, &listed, &listed, zero, 2, "host-listed");
    PJ_CHECK(pjHost(&listed, &pool) >= 0 && !pool, "the list alone");
    pjDrop(&h, &listed);
    /* A key only. */
    threadsWaitForMutex();
    udpServer.botHostAllowCount = 0;
    ok = transportUdpServerSetBotHostKey(h.sim, "sesame-key");
    threadsReleaseMutex();
    PJ_CHECK(ok, "the key was not taken");
    pjPlainKey(plain, "sesame-key");
    pjSend(&h, &d, &d, plain, 2, "host-d");
    PJ_CHECK(pjHost(&d, &pool) >= 0 && !pool, "the key alone");
    pjDrop(&h, &d);
    pjSendProof(&h, &key, &d, "host-d");
    PJ_CHECK(pjHost(&d, NULL) < 0, "a proof was taken in place of the key");
    /* Nothing set: no Bot Host from outside. */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotHostKey(h.sim, "");
    threadsReleaseMutex();
    pjPlainKey(plain, "sesame-key");
    pjSend(&h, &d, &d, plain, 2, "host-d");
    PJ_CHECK(pjHost(&d, NULL) < 0, "a host was taken with no key, list or "
                                   "pool set");
    pjSend(&h, &d, &d, zero, 2, "host-d");
    PJ_CHECK(pjHost(&d, NULL) < 0, "a host was taken with nothing set");

#undef PJ_CHECK
    loopbackHarnessStop(&h);
    return 0;
}

/* ---- Announces from unlisted addresses ----------------------------------- */

static SOCKET paOpenSocket(BoloAddr *me) {
    BoloAddr addr;
    unsigned long nonblock = 1;
    struct sockaddr_storage ss;
    socklen_t len = sizeof(ss);
    SOCKET s;
    if (!boloAddrParse("127.0.0.1", 0, &addr)) return INVALID_SOCKET;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    if (bind(s, (const struct sockaddr *)&addr.ss, addr.len) != 0 ||
        getsockname(s, (struct sockaddr *)&ss, &len) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    ioctlsocket(s, FIONBIO, &nonblock);
    boloAddrClear(me);
    memcpy(&me->ss, &ss, len);
    me->len = len;
    return s;
}

/* An announce from the socket's address, given straight to the server. */
static void paAnnounce(LoopbackHarness *h, const BoloAddr *from,
                       uint8_t revision, const char *name) {
    BotHostAnnounce a;
    uint8_t buf[PACKET_HEADER_SIZE + 256];
    BoloAddr src = *from;
    int len;
    memset(&a, 0, sizeof(a));
    a.verMajor = BOLO_VERSION_MAJOR;
    a.verMinor = BOLO_VERSION_MINOR;
    a.verRevision = revision;
    a.listenPort = boloAddrPort(from);
    a.slots = 4;
    a.freeSlots = 4;
    SDL_strlcpy(a.name, name, sizeof(a.name));
    len = botHostAnnounceEncode(&a, buf + PACKET_HEADER_SIZE,
                                sizeof(buf) - PACKET_HEADER_SIZE);
    packHeader(buf, PACKET_BOT_HOST_ANNOUNCE, 0);
    threadsWaitForMutex();
    serverProcessPacket(h->sim, buf, PACKET_HEADER_SIZE + len, &src);
    threadsReleaseMutex();
}

/* The invites waiting on the socket, read for a short while. */
static int paInvites(SOCKET s, const BoloAddr *server) {
    uint8_t in[512];
    int n, tries, invites = 0;
    for (tries = 0; tries < 20; tries++) {
        while ((n = loopbackRecvFromServer(s, in, sizeof(in), server)) > 0) {
            if (getPacketType(in, n) == PACKET_BOT_HOST_INVITE) invites++;
        }
        if (invites > 0) break;
        SDL_Delay(5);
    }
    return invites;
}

/* A player is connected: the server wants bots run only then. */
static bool paPlayerSeated(LoopbackHarness *h, void *user) {
    bool seated = false;
    int s;
    (void)h;
    (void)user;
    threadsWaitForMutex();
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.clients[s].connected && !udpServer.clients[s].botSlot) {
            seated = true;
        }
    }
    threadsReleaseMutex();
    return seated;
}

static void paTicks(uint32_t n) {
    threadsWaitForMutex();
    udpServer.tickCount += n;
    threadsReleaseMutex();
}

int run_bot_pool_announce_invite(void) {
    LoopbackHarness h;
    BotPoolKey key;
    BoloAddr serverAddr, me1, me2, me3;
    SOCKET s1 = INVALID_SOCKET, s2 = INVALID_SOCKET, s3 = INVALID_SOCKET;
    char err[64];
    char why[160];
    bool ok;
    int got;

    UT_ASSERT(botPoolKeyFromText(PJ_POOL_KEY, strlen(PJ_POOL_KEY), &key, err,
                                 sizeof(err)));
    UT_ASSERT_MSG(loopbackHarnessStart(&h, "Joiner", /*lobbyMode*/ true,
                                       /*impairSpec*/ NULL, /*seed*/ 1u),
                  "harness start failed");
    s1 = paOpenSocket(&me1);
    s2 = paOpenSocket(&me2);
    s3 = paOpenSocket(&me3);

#define PA_CHECK(cond, ...)                                                 \
    do {                                                                    \
        if (!(cond)) {                                                      \
            if (s1 != INVALID_SOCKET) closesocket(s1);                      \
            if (s2 != INVALID_SOCKET) closesocket(s2);                      \
            if (s3 != INVALID_SOCKET) closesocket(s3);                      \
            loopbackHarnessStop(&h);                                        \
            /* MSVC hands __VA_ARGS__ on as one argument. */                \
            snprintf(why, sizeof(why), __VA_ARGS__);                        \
            UT_ASSERT_MSG(0, "%s", why);                                    \
        }                                                                   \
    } while (0)

    PA_CHECK(s1 != INVALID_SOCKET && s2 != INVALID_SOCKET &&
             s3 != INVALID_SOCKET, "no loopback socket");
    PA_CHECK(boloAddrParse("127.0.0.1", h.port, &serverAddr),
             "no server address");
    PA_CHECK(loopbackHarnessPumpUntil(&h, 500, paPlayerSeated, NULL) >= 0,
             "the player did not join");

    /* No key, list or pool: an announce is not answered. */
    paAnnounce(&h, &me1, BOLO_VERSION_REVISION, "host-1");
    PA_CHECK(paInvites(s1, &serverAddr) == 0, "an announce was answered by "
                                              "a server that takes no host");

    /* In the pool: an announce from any address is answered. */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotPool(h.sim, NULL, 0, &key, 1, NULL);
    threadsReleaseMutex();
    PA_CHECK(ok, "the pool key was not taken");
    paTicks(30);
    paAnnounce(&h, &me1, BOLO_VERSION_REVISION, "host-1");
    got = paInvites(s1, &serverAddr);
    PA_CHECK(got == 1, "a pool server sent %d invites for an announce", got);
    /* The same address again within half a second: not answered. Another
     * address in the same half second: answered. */
    paAnnounce(&h, &me1, BOLO_VERSION_REVISION, "host-1");
    PA_CHECK(paInvites(s1, &serverAddr) == 0, "a second announce in half a "
                                              "second was answered");
    paAnnounce(&h, &me2, BOLO_VERSION_REVISION, "host-2");
    PA_CHECK(paInvites(s2, &serverAddr) == 1, "one host's announce kept "
                                              "another host's from an "
                                              "answer");
    paTicks(30);
    paAnnounce(&h, &me1, BOLO_VERSION_REVISION, "host-1");
    PA_CHECK(paInvites(s1, &serverAddr) == 1, "no answer after the half "
                                              "second");

    /* A host of another WinBolo version is not invited. */
    paAnnounce(&h, &me3, (uint8_t)(BOLO_VERSION_REVISION + 1), "host-3");
    PA_CHECK(paInvites(s3, &serverAddr) == 0, "a host of another version "
                                              "was invited");
    paTicks(30);
    paAnnounce(&h, &me3, (uint8_t)(BOLO_VERSION_REVISION + 1), "host-3");
    PA_CHECK(paInvites(s3, &serverAddr) == 0, "a host of another version "
                                              "was invited the second time");
    paTicks(30);
    paAnnounce(&h, &me3, BOLO_VERSION_REVISION, "host-3");
    PA_CHECK(paInvites(s3, &serverAddr) == 1, "the same host with the "
                                              "server's version was not "
                                              "invited");

    /* A pool packet from an address that is not the tracker's is not
     * taken (this server has no tracker at all). */
    {
        uint8_t pkt[BOT_POOL_ERROR_LEN];
        BotPoolError e;
        memset(&e, 0, sizeof(e));
        e.code = BOT_POOL_ERR_NO_POOL;
        (void)botPoolErrorEncode(&e, pkt, sizeof(pkt));
        threadsWaitForMutex();
        ok = !serverBotPoolHandlePacket(pkt, sizeof(pkt), &me1) &&
             !serverBotPoolRegistered();
        threadsReleaseMutex();
        PA_CHECK(ok, "a pool packet from a stranger was taken");
    }

#undef PA_CHECK
    closesocket(s1);
    closesocket(s2);
    closesocket(s3);
    loopbackHarnessStop(&h);
    return 0;
}

/* ---- The places for Bot Hosts --------------------------------------------- */

/* A join of a player's own host or of the server's child: the mark, the
 * player number and the 16-byte ticket or secret after the listen port. */
static void pjSendMarked(LoopbackHarness *h, const BoloAddr *from,
                         uint8_t mark, uint8_t player, const uint8_t *ticket) {
    uint8_t buf[512], cookie[JOIN_COOKIE_LEN], zero[JOIN_BOT_HOST_KEY_LEN];
    BoloAddr src = *from;
    int len;
    memset(zero, 0, sizeof(zero));
    threadsWaitForMutex();
    (void)pjCookie(from, cookie);
    len = pjJoinPacket(buf, cookie, zero, 2, "marked", 0);
    buf[len++] = mark;
    buf[len++] = player;
    memcpy(buf + len, ticket, BOT_HOST_TICKET_LEN);
    len += BOT_HOST_TICKET_LEN;
    serverProcessPacket(h->sim, buf, len, &src);
    threadsReleaseMutex();
}

/* What the server tells the tracker: it wants more pool hosts. */
static bool pjWantsHosts(LoopbackHarness *h) {
    BotPoolServerUpdate u;
    threadsWaitForMutex();
    serverBotPoolFillUpdate(h->sim, &u);
    threadsReleaseMutex();
    return u.wantsHosts;
}

/* The refusals waiting on the socket, read for a short while. */
static int paRejects(SOCKET s, const BoloAddr *server) {
    uint8_t in[512];
    int n, tries, rejects = 0;
    for (tries = 0; tries < 20; tries++) {
        while ((n = loopbackRecvFromServer(s, in, sizeof(in), server)) > 0) {
            if (getPacketType(in, n) == PACKET_JOIN_REJECT) rejects++;
        }
        if (rejects > 0) break;
        SDL_Delay(5);
    }
    return rejects;
}

/* Pool hosts leave one of the 8 places to the server's own child and two to
 * the players' hosts; a host of the key leaves the child's. An unlisted host
 * with no proof is told so by a server that has a list and a pool. */
int run_bot_pool_host_places(void) {
    LoopbackHarness h;
    BotPoolKey key;
    BoloAddr serverAddr, me, pool[7], key1, key2, player, child;
    SOCKET sock = INVALID_SOCKET;
    uint8_t secret[BOT_HOST_TICKET_LEN], ticket[BOT_HOST_TICKET_LEN];
    uint8_t plain[64], zero[64];
    char err[64], why[160], name[32];
    int i, s, owner = -1;
    bool ok;

    UT_ASSERT(botPoolKeyFromText(PJ_POOL_KEY, strlen(PJ_POOL_KEY), &key, err,
                                 sizeof(err)));
    for (i = 0; i < 7; i++) {
        snprintf(name, sizeof(name), "127.0.0.%d", 20 + i);
        UT_ASSERT(boloAddrParse(name, 40100, &pool[i]));
    }
    (void)boloAddrParse("127.0.0.40", 40100, &key1);
    (void)boloAddrParse("127.0.0.41", 40100, &key2);
    (void)boloAddrParse("127.0.0.1", 40201, &player);
    (void)boloAddrParse("127.0.0.1", 40202, &child);
    memset(zero, 0, sizeof(zero));
    memset(ticket, 0x5a, sizeof(ticket));
    pjPlainKey(plain, "sesame-key");

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "Joiner", /*lobbyMode*/ true,
                                       /*impairSpec*/ NULL, /*seed*/ 1u),
                  "harness start failed");
    sock = paOpenSocket(&me);

#define PP_CHECK(cond, ...)                                                 \
    do {                                                                    \
        if (!(cond)) {                                                      \
            if (sock != INVALID_SOCKET) closesocket(sock);                  \
            loopbackHarnessStop(&h);                                        \
            /* MSVC hands __VA_ARGS__ on as one argument. */                \
            snprintf(why, sizeof(why), __VA_ARGS__);                        \
            UT_ASSERT_MSG(0, "%s", why);                                    \
        }                                                                   \
    } while (0)

    PP_CHECK(sock != INVALID_SOCKET, "no loopback socket");
    PP_CHECK(boloAddrParse("127.0.0.1", h.port, &serverAddr),
             "no server address");
    PP_CHECK(loopbackHarnessPumpUntil(&h, 500, paPlayerSeated, NULL) >= 0,
             "the player did not join");

    threadsWaitForMutex();
    ok = transportUdpServerDsChildBegin(h.sim, secret) &&
         transportUdpServerSetBotPool(h.sim, NULL, 0, &key, 1, NULL) &&
         transportUdpServerSetBotHostKey(h.sim, "sesame-key");
    for (s = 0; s < MAX_TANKS; s++) {
        if (udpServer.clients[s].connected && !udpServer.clients[s].botSlot) {
            owner = s;
            udpServer.playerTicketConnId[s] = udpServer.clients[s].connId;
            memcpy(udpServer.playerTicket[s], ticket, sizeof(ticket));
        }
    }
    threadsReleaseMutex();
    PP_CHECK(ok && owner >= 0, "the server's settings were not taken");

    /* The child is wanted and not connected, and no player's host is here:
     * 5 of the 8 places are for the pool. */
    for (i = 0; i < 5; i++) {
        PP_CHECK(pjWantsHosts(&h), "no more hosts wanted with %d", i);
        snprintf(name, sizeof(name), "pool-%d", i);
        pjSendProof(&h, &key, &pool[i], name);
        PP_CHECK(pjHost(&pool[i], NULL) >= 0, "pool host %d was refused", i);
    }
    PP_CHECK(!pjWantsHosts(&h), "hosts wanted with no place for one");
    pjSendProof(&h, &key, &pool[5], "pool-5");
    PP_CHECK(pjHost(&pool[5], NULL) < 0, "a pool host took a place that is "
                                         "kept");

    /* A player's host and a host of the key get in, and still leave the
     * child's place. */
    pjSendMarked(&h, &player, JOIN_BOT_HOST_PLAYER_MARK, (uint8_t)owner,
                 ticket);
    PP_CHECK(pjHost(&player, NULL) >= 0, "the player's host was refused");
    pjSend(&h, &key1, &key1, plain, 2, "key-1");
    PP_CHECK(pjHost(&key1, NULL) >= 0, "the host of the key was refused");
    pjSend(&h, &key2, &key2, plain, 2, "key-2");
    PP_CHECK(pjHost(&key2, NULL) < 0, "a host of the key took the child's "
                                      "place");
    pjSendMarked(&h, &child, JOIN_BOT_HOST_DS_CHILD_MARK, 0xff, secret);
    PP_CHECK(pjHost(&child, NULL) >= 0, "the server's child was refused");

    /* The child stops, to start again: its place stays free. */
    threadsWaitForMutex();
    transportUdpServerDsChildEnd(h.sim, "test");
    threadsReleaseMutex();
    pjSend(&h, &key2, &key2, plain, 2, "key-2");
    PP_CHECK(pjHost(&key2, NULL) < 0, "the place of a child that starts "
                                      "again was taken");
    /* It will not start again: the place is for anyone else. */
    threadsWaitForMutex();
    transportUdpServerDsChildGiveUp(h.sim);
    threadsReleaseMutex();
    pjSend(&h, &key2, &key2, plain, 2, "key-2");
    PP_CHECK(pjHost(&key2, NULL) >= 0, "the place of a child given up was "
                                       "still kept");

    /* -noplayerbothosts: nothing is kept for the players' hosts. */
    threadsWaitForMutex();
    transportUdpServerSetPlayerBotHosts(h.sim, false);
    threadsReleaseMutex();
    pjSendProof(&h, &key, &pool[5], "pool-5");
    PP_CHECK(pjHost(&pool[5], NULL) >= 0, "a place was kept for players' "
                                          "hosts that may not join");

    /* An unlisted host with no proof, on a server with a list: refused with
     * an answer while the server is in a pool, ignored when it is not. */
    threadsWaitForMutex();
    ok = transportUdpServerSetBotHostKey(h.sim, "") &&
         transportUdpServerSetBotHostList(h.sim, "127.0.0.9:27600");
    threadsReleaseMutex();
    PP_CHECK(ok, "the list was not taken");
    pjSend(&h, &me, &me, zero, 2, "unlisted");
    PP_CHECK(paRejects(sock, &serverAddr) == 1, "an unlisted host got no "
                                                "answer from a pool server");
    threadsWaitForMutex();
    ok = transportUdpServerSetBotPool(h.sim, NULL, 0, NULL, 0, NULL);
    threadsReleaseMutex();
    PP_CHECK(ok, "the pool did not turn off");
    pjSend(&h, &me, &me, zero, 2, "unlisted");
    PP_CHECK(paRejects(sock, &serverAddr) == 0, "an unlisted host was "
                                                "answered with no pool");

#undef PP_CHECK
    closesocket(sock);
    loopbackHarnessStop(&h);
    return 0;
}
