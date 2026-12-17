/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot pool tests
 *Filename:      test_bot_host_pool.c
 *Purpose:
 *  The bot pool (bot_host_pool.h): HMAC-SHA256 against the
 *  RFC 4231 vectors, each packet of tests/fixtures/bot_pool
 *  decoded and encoded again byte for byte (the tracker
 *  holds the same files), the join proof vector, damaged
 *  and cut input, the options and the key, the
 *  registration client against a tracker made here, the
 *  Bot Host's set of servers, and the announce limit.
 *********************************************************/

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bot_host_pool.h"
#include "netpacks.h"
#include "test_harness.h"

#ifndef WB_BOT_POOL_FIXTURE_DIR
#define WB_BOT_POOL_FIXTURE_DIR "tests/fixtures/bot_pool"
#endif

static const char POOL_KEY_TEXT[] = "winbolo-pool-test-key-0001";

static BotPoolKey poolTestKey(void) {
    BotPoolKey k;
    char err[64];
    (void)botPoolKeyFromText(POOL_KEY_TEXT, strlen(POOL_KEY_TEXT), &k, err,
                             sizeof(err));
    return k;
}

static int poolHexVal(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Hex text to bytes; -1 for anything that is not pairs of hex digits. */
static int poolUnhex(const char *hex, uint8_t *out, int cap) {
    int n = 0;
    while (*hex != '\0') {
        int hi, lo;
        if (*hex == ' ' || *hex == '\n' || *hex == '\r' || *hex == '\t') {
            hex++;
            continue;
        }
        hi = poolHexVal(hex[0]);
        lo = hi >= 0 ? poolHexVal(hex[1]) : -1;
        if (lo < 0 || n >= cap) return -1;
        out[n++] = (uint8_t)((hi << 4) | lo);
        hex += 2;
    }
    return n;
}

/* A fixture file: hex bytes, with lines that start with # left out. */
static int poolFixture(const char *name, uint8_t *out, int cap) {
    char path[600], line[512];
    FILE *f;
    int n = 0;
    snprintf(path, sizeof(path), "%s/%s.hex", WB_BOT_POOL_FIXTURE_DIR, name);
    f = fopen(path, "r");
    if (f == NULL) {
        fprintf(stderr, "no fixture at %s\n", path);
        return -1;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        int got;
        if (line[0] == '#') continue;
        got = poolUnhex(line, out + n, cap - n);
        if (got < 0) {
            fclose(f);
            fprintf(stderr, "bad hex in %s\n", path);
            return -1;
        }
        n += got;
    }
    fclose(f);
    return n;
}

static void poolFill(uint8_t *out, uint8_t first, int n) {
    int i;
    for (i = 0; i < n; i++) out[i] = (uint8_t)(first + i);
}

/* ---- HMAC-SHA256 --------------------------------------------------------- */

int run_bot_pool_hmac_rfc4231(void) {
    static const struct {
        int keyByte, keyLen;      /* keyByte -1: 0x01, 0x02, ... */
        const char *text;         /* NULL: dataByte, dataLen */
        int dataByte, dataLen;
        const char *want;         /* 64 hex digits, or 32 for a cut one */
    } v[] = {
        { 0x0b, 20, "Hi There", 0, 0,
          "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7" },
        { 0xaa, 20, NULL, 0xdd, 50,
          "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe" },
        { -1, 25, NULL, 0xcd, 50,
          "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b" },
        { 0x0c, 20, "Test With Truncation", 0, 0,
          "a3b6167473100ee06e0c796c2955552b" },
        { 0xaa, 131, "Test Using Larger Than Block-Size Key - Hash Key First",
          0, 0,
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54" },
        { 0xaa, 131, "This is a test using a larger than block-size key and "
                     "a larger than block-size data. The key needs to be "
                     "hashed before being used by the HMAC algorithm.", 0, 0,
          "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2" },
    };
    uint8_t key[131], data[256], want[32], got[32], got2[32];
    size_t i;

    for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
        int k, dataLen, wantLen;
        for (k = 0; k < v[i].keyLen; k++) {
            key[k] = (uint8_t)(v[i].keyByte < 0 ? k + 1 : v[i].keyByte);
        }
        if (v[i].text != NULL) {
            dataLen = (int)strlen(v[i].text);
            memcpy(data, v[i].text, (size_t)dataLen);
        } else {
            dataLen = v[i].dataLen;
            memset(data, v[i].dataByte, (size_t)dataLen);
        }
        wantLen = poolUnhex(v[i].want, want, sizeof(want));
        UT_ASSERT(wantLen == 32 || wantLen == 16);
        botPoolHmac(key, (size_t)v[i].keyLen, data, (size_t)dataLen, got);
        UT_ASSERT_MSG(memcmp(got, want, (size_t)wantLen) == 0,
                      "RFC 4231 vector %d", (int)i);
        /* The same message in two pieces gives the same value. */
        botPoolHmac2(key, (size_t)v[i].keyLen, data, (size_t)(dataLen / 2),
                     data + dataLen / 2, (size_t)(dataLen - dataLen / 2),
                     got2);
        UT_ASSERT(memcmp(got, got2, 32) == 0);
    }
    /* Test case 2: a key shorter than the hash. */
    botPoolHmac((const uint8_t *)"Jefe", 4,
                (const uint8_t *)"what do ya want for nothing?", 28, got);
    UT_ASSERT(poolUnhex("5bdcc146bf60754e6a042426089575c7"
                        "5a003f089d2739839dec58b964ec3843", want, 32) == 32);
    UT_ASSERT(memcmp(got, want, 32) == 0);
    /* A message past the stack buffer the function starts with. */
    {
        static uint8_t big[5000];
        uint8_t a[32], b[32];
        memset(big, 0x5a, sizeof(big));
        botPoolHmac(key, 20, big, sizeof(big), a);
        botPoolHmac2(key, 20, big, 100, big + 100, sizeof(big) - 100, b);
        UT_ASSERT(memcmp(a, b, 32) == 0);
    }
    UT_ASSERT(botPoolBytesEqual(got, want, 32));
    want[31] ^= 1;
    UT_ASSERT(!botPoolBytesEqual(got, want, 32));
    return 0;
}

/* ---- The fixtures -------------------------------------------------------- */

static const uint8_t HOST_CNONCE[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
static const uint8_t SRV_CNONCE[8] = { 0x21, 0x22, 0x23, 0x24,
                                       0x25, 0x26, 0x27, 0x28 };
static const char HOST_TNONCE_HEX[] = "5cbbabaa1800b4395d53d641757a1387";
static const char SRV_TNONCE_HEX[] = "2eef9606b8316c23432cca2a6a1f097a";
#define HOST_SESSION 0x0a0b0c0d0e0f1011ull
#define SRV_SESSION  0x5152535455565758ull

int run_bot_pool_fixtures(void) {
    BotPoolKey key = poolTestKey();
    uint8_t in[BOT_POOL_MAX_PACKET], out[BOT_POOL_MAX_PACKET];
    uint8_t hostT[16], srvT[16], hostSk[32], srvSk[32], want[32];
    uint8_t body[BOT_POOL_MAX_BODY];
    static BotPoolRegister reg;
    int n, m, b;

    UT_ASSERT(poolUnhex(HOST_TNONCE_HEX, hostT, 16) == 16);
    UT_ASSERT(poolUnhex(SRV_TNONCE_HEX, srvT, 16) == 16);

    /* The session keys the fixtures were made with. */
    botPoolSessionKey(&key, HOST_CNONCE, hostT, hostSk);
    UT_ASSERT(poolUnhex("97a402effc3603fa9b8e10e9ca6aa0ec"
                        "745653361ee02751fb5fab36870d9b1c", want, 32) == 32);
    UT_ASSERT(memcmp(hostSk, want, 32) == 0);
    botPoolSessionKey(&key, SRV_CNONCE, srvT, srvSk);
    UT_ASSERT(poolUnhex("2b0006bf6fdcb83f8f78ff1f5838965c"
                        "7f6a5edfa046dd29c97a747d8cb15ef2", want, 32) == 32);
    UT_ASSERT(memcmp(srvSk, want, 32) == 0);

    /* HELLO */
    {
        BotPoolHello h;
        n = poolFixture("hello_host", in, sizeof(in));
        UT_ASSERT(n == BOT_POOL_HELLO_LEN);
        UT_ASSERT(botPoolHelloDecode(in, (size_t)n, &h));
        UT_ASSERT(h.role == BOT_POOL_ROLE_HOST && h.keyId == 1);
        UT_ASSERT(memcmp(h.clientNonce, HOST_CNONCE, 8) == 0);
        UT_ASSERT(botPoolHelloEncode(&h, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
        n = poolFixture("hello_server", in, sizeof(in));
        UT_ASSERT(n == BOT_POOL_HELLO_LEN);
        UT_ASSERT(botPoolHelloDecode(in, (size_t)n, &h));
        UT_ASSERT(h.role == BOT_POOL_ROLE_SERVER && h.keyId == 1);
        UT_ASSERT(memcmp(h.clientNonce, SRV_CNONCE, 8) == 0);
        UT_ASSERT(botPoolHelloEncode(&h, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* CHALLENGE */
    {
        BotPoolChallenge c;
        n = poolFixture("challenge_host", in, sizeof(in));
        UT_ASSERT(n == BOT_POOL_CHALLENGE_LEN);
        UT_ASSERT(botPoolChallengeDecode(in, (size_t)n, &c));
        UT_ASSERT(memcmp(c.clientNonce, HOST_CNONCE, 8) == 0);
        UT_ASSERT(memcmp(c.trackerNonce, hostT, 16) == 0);
        UT_ASSERT(botPoolChallengeEncode(&c, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
        n = poolFixture("challenge_server", in, sizeof(in));
        UT_ASSERT(botPoolChallengeDecode(in, (size_t)n, &c));
        UT_ASSERT(memcmp(c.trackerNonce, srvT, 16) == 0);
        UT_ASSERT(botPoolChallengeEncode(&c, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* REGISTER from the host */
    {
        BotPoolHostDetails d;
        n = poolFixture("register_host", in, sizeof(in));
        UT_ASSERT(n > BOT_POOL_REGISTER_FIXED);
        UT_ASSERT(botPoolRegisterDecode(in, (size_t)n, &key, &reg));
        UT_ASSERT(reg.role == BOT_POOL_ROLE_HOST && reg.keyId == 1);
        UT_ASSERT(memcmp(reg.clientNonce, HOST_CNONCE, 8) == 0);
        UT_ASSERT(memcmp(reg.trackerNonce, hostT, 16) == 0);
        UT_ASSERT(n == BOT_POOL_REGISTER_FIXED + reg.bodyLen);
        UT_ASSERT(botPoolHostDetailsDecode(reg.body, reg.bodyLen, &d));
        for (b = 0; b < 8; b++) UT_ASSERT(d.instanceId[b] == 0x11 + b);
        UT_ASSERT(d.build[0] == 1 && d.build[1] == 9 && d.build[2] == 2);
        UT_ASSERT(d.linkProto == 3 && d.listenPort == 27600);
        UT_ASSERT(d.slots == 3 && d.slotsMax == 6 && d.cpuReserve == 20);
        UT_ASSERT(d.flags == (BOT_POOL_HOST_OFFICIAL | BOT_POOL_HOST_FULL_MAP));
        UT_ASSERT(strcmp(d.region, "eu") == 0);
        UT_ASSERT(strcmp(d.name, "vps-london") == 0);
        UT_ASSERT(d.brainCount == 2);
        UT_ASSERT(strcmp(d.brains[0].name, "GoalHunter") == 0);
        UT_ASSERT(d.brains[0].version == 0x0001000200030004ull);
        UT_ASSERT(d.brains[0].flags == 1);
        UT_ASSERT(strcmp(d.brains[1].name, "Roost") == 0);
        UT_ASSERT(d.brains[1].version == 7 && d.brains[1].flags == 0);
        m = botPoolHostDetailsEncode(&d, body, sizeof(body));
        UT_ASSERT(m == reg.bodyLen && memcmp(body, reg.body, (size_t)m) == 0);
        UT_ASSERT(botPoolRegisterEncode(&reg, &key, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* REGISTER from the server */
    {
        BotPoolServerDetails d;
        n = poolFixture("register_server", in, sizeof(in));
        UT_ASSERT(n > BOT_POOL_REGISTER_FIXED);
        UT_ASSERT(botPoolRegisterDecode(in, (size_t)n, &key, &reg));
        UT_ASSERT(reg.role == BOT_POOL_ROLE_SERVER);
        UT_ASSERT(memcmp(reg.clientNonce, SRV_CNONCE, 8) == 0);
        UT_ASSERT(botPoolServerDetailsDecode(reg.body, reg.bodyLen, &d));
        for (b = 0; b < 8; b++) UT_ASSERT(d.instanceId[b] == 0x31 + b);
        for (b = 0; b < 8; b++) UT_ASSERT(d.startId[b] == 0x41 + b);
        UT_ASSERT(d.build[0] == 1 && d.build[1] == 9 && d.build[2] == 2);
        UT_ASSERT(d.linkProto == 3 && d.gamePort == 27500);
        UT_ASSERT(d.advFamily == 0);
        UT_ASSERT(d.flags == BOT_POOL_SERVER_LOBBY);
        UT_ASSERT(strcmp(d.region, "us") == 0);
        UT_ASSERT(strcmp(d.name, "WinBolo US") == 0);
        m = botPoolServerDetailsEncode(&d, body, sizeof(body));
        UT_ASSERT(m == reg.bodyLen && memcmp(body, reg.body, (size_t)m) == 0);
        UT_ASSERT(botPoolRegisterEncode(&reg, &key, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* REGISTERED */
    {
        BotPoolRegistered r;
        n = poolFixture("registered_host", in, sizeof(in));
        UT_ASSERT(n == BOT_POOL_REGISTERED_LEN);
        UT_ASSERT(botPoolRegisteredDecode(in, (size_t)n, &key, hostT, &r));
        UT_ASSERT(r.sessionId == HOST_SESSION);
        UT_ASSERT(r.updateSecs == 15 && r.timeoutSecs == 60);
        UT_ASSERT(r.family == 4 && r.port == 27600);
        UT_ASSERT(r.addr[0] == 192 && r.addr[1] == 0 && r.addr[2] == 2 &&
                  r.addr[3] == 10);
        UT_ASSERT(botPoolRegisteredEncode(&r, &key, hostT, out,
                                          sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
        /* The MAC covers the tracker nonce: another nonce is refused. */
        UT_ASSERT(!botPoolRegisteredDecode(in, (size_t)n, &key, srvT, &r));
        n = poolFixture("registered_server", in, sizeof(in));
        UT_ASSERT(botPoolRegisteredDecode(in, (size_t)n, &key, srvT, &r));
        UT_ASSERT(r.sessionId == SRV_SESSION && r.port == 27500);
        UT_ASSERT(r.addr[0] == 198 && r.addr[1] == 51 && r.addr[2] == 100 &&
                  r.addr[3] == 20);
        UT_ASSERT(botPoolRegisteredEncode(&r, &key, srvT, out,
                                          sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* UPDATE from the host */
    {
        BotPoolSession s;
        BotPoolHostUpdate u;
        n = poolFixture("update_host", in, sizeof(in));
        UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_UPDATE);
        UT_ASSERT(s.sessionId == HOST_SESSION && s.seq == 1);
        UT_ASSERT(botPoolSessionMacOk(in, (size_t)n, hostSk));
        UT_ASSERT(!botPoolSessionMacOk(in, (size_t)n, srvSk));
        UT_ASSERT(botPoolHostUpdateDecode(s.body, s.bodyLen, &u));
        UT_ASSERT(u.freeSlots == 2 && u.slotsInUse == 1 && u.freeCpu == 55);
        UT_ASSERT(u.listVersion == 2 && u.rowCount == 1);
        UT_ASSERT(u.rows[0].family == 4 && u.rows[0].port == 27500);
        UT_ASSERT(u.rows[0].addr[0] == 198 && u.rows[0].addr[3] == 20);
        UT_ASSERT(u.rows[0].state == BOT_POOL_ROW_CONNECTED);
        UT_ASSERT(u.rows[0].seats == 1 && u.rows[0].pingMs == 85);
        m = botPoolHostUpdateEncode(&u, body, sizeof(body));
        UT_ASSERT(m == s.bodyLen && memcmp(body, s.body, (size_t)m) == 0);
        UT_ASSERT(botPoolSessionEncode(s.op, s.sessionId, s.seq, body,
                                       (size_t)m, hostSk, out,
                                       sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* UPDATE from the server */
    {
        BotPoolSession s;
        BotPoolServerUpdate u;
        n = poolFixture("update_server", in, sizeof(in));
        UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_UPDATE);
        UT_ASSERT(s.sessionId == SRV_SESSION && s.seq == 1);
        UT_ASSERT(botPoolSessionMacOk(in, (size_t)n, srvSk));
        UT_ASSERT(botPoolServerUpdateDecode(s.body, s.bodyLen, &u));
        UT_ASSERT(u.state == BOT_POOL_STATE_RUNNING && u.humans == 3);
        UT_ASSERT(u.bots == 4 && u.botsServer == 1 && u.botsPool == 2);
        UT_ASSERT(u.botsPlayers == 1 && u.botsHeld == 0 && u.ownSlots == 2);
        UT_ASSERT(u.wantsHosts && u.brainCount == 1);
        UT_ASSERT(strcmp(u.brains[0].name, "GoalHunter") == 0);
        m = botPoolServerUpdateEncode(&u, body, sizeof(body));
        UT_ASSERT(m == s.bodyLen && memcmp(body, s.body, (size_t)m) == 0);
        UT_ASSERT(botPoolSessionEncode(s.op, s.sessionId, s.seq, body,
                                       (size_t)m, srvSk, out,
                                       sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* UPDATE_ACK */
    {
        BotPoolSession s;
        BotPoolUpdateAck a;
        n = poolFixture("update_ack_host", in, sizeof(in));
        UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_UPDATE_ACK);
        UT_ASSERT(s.sessionId == HOST_SESSION && s.seq == 2);
        UT_ASSERT(botPoolSessionMacOk(in, (size_t)n, hostSk));
        UT_ASSERT(botPoolUpdateAckDecode(s.body, s.bodyLen, &a));
        UT_ASSERT(a.listVersion == 2 && a.hosts == 1 && a.servers == 1 &&
                  a.freeSlots == 2);
        m = botPoolUpdateAckEncode(&a, body, sizeof(body));
        UT_ASSERT(m == 8 && s.bodyLen == 8);
        UT_ASSERT(botPoolSessionEncode(s.op, s.sessionId, s.seq, body,
                                       (size_t)m, hostSk, out,
                                       sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* SERVERS */
    {
        BotPoolSession s;
        static BotPoolServerList l;
        n = poolFixture("servers_host", in, sizeof(in));
        UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_SERVERS);
        UT_ASSERT(s.sessionId == HOST_SESSION && s.seq == 1);
        UT_ASSERT(botPoolSessionMacOk(in, (size_t)n, hostSk));
        UT_ASSERT(botPoolServerListDecode(s.body, s.bodyLen, &l));
        UT_ASSERT(l.version == 2 && l.count == 1);
        UT_ASSERT(l.e[0].family == 4 && l.e[0].port == 27500);
        UT_ASSERT(l.e[0].addr[0] == 198 && l.e[0].addr[1] == 51 &&
                  l.e[0].addr[2] == 100 && l.e[0].addr[3] == 20);
        for (b = 0; b < 8; b++) UT_ASSERT(l.e[0].startId[b] == 0x41 + b);
        UT_ASSERT(l.e[0].flags == 0 && strcmp(l.e[0].region, "us") == 0);
        m = botPoolServerListEncode(&l, body, sizeof(body));
        UT_ASSERT(m == s.bodyLen && memcmp(body, s.body, (size_t)m) == 0);
        UT_ASSERT(botPoolSessionEncode(s.op, s.sessionId, s.seq, body,
                                       (size_t)m, hostSk, out,
                                       sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* BYE */
    {
        BotPoolSession s;
        n = poolFixture("bye_host", in, sizeof(in));
        UT_ASSERT(n == BOT_POOL_SESSION_FIXED);
        UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_BYE && s.bodyLen == 0);
        UT_ASSERT(s.sessionId == HOST_SESSION && s.seq == 2);
        UT_ASSERT(botPoolSessionMacOk(in, (size_t)n, hostSk));
        UT_ASSERT(botPoolSessionEncode(s.op, s.sessionId, s.seq, NULL, 0,
                                       hostSk, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    /* ERROR */
    {
        BotPoolError e;
        n = poolFixture("error_no_pool", in, sizeof(in));
        UT_ASSERT(n == BOT_POOL_ERROR_LEN);
        UT_ASSERT(botPoolErrorDecode(in, (size_t)n, &e));
        UT_ASSERT(e.code == BOT_POOL_ERR_NO_POOL && e.highest == 1);
        UT_ASSERT(memcmp(e.id, HOST_CNONCE, 8) == 0);
        UT_ASSERT(botPoolErrorEncode(&e, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
        n = poolFixture("error_session_unknown", in, sizeof(in));
        UT_ASSERT(botPoolErrorDecode(in, (size_t)n, &e));
        UT_ASSERT(e.code == BOT_POOL_ERR_SESSION);
        UT_ASSERT(e.id[0] == 0x0a && e.id[7] == 0x11);
        UT_ASSERT(botPoolErrorEncode(&e, out, sizeof(out)) == n);
        UT_ASSERT(memcmp(in, out, (size_t)n) == 0);
    }
    return 0;
}

/* ---- The join proof ------------------------------------------------------ */

int run_bot_pool_join_proof(void) {
    BotPoolKey key = poolTestKey(), other;
    BotPoolJoinRule rule;
    uint8_t cookie[16], cookie2[16], tail[35], proof[64], zero[64];
    uint8_t plain[64];
    char err[64];

    poolFill(cookie, 0xa0, 16);
    memset(tail, 0, sizeof(tail));
    tail[0] = 3;
    memcpy(tail + 1, "vps-london", 10);
    tail[33] = (uint8_t)(27600 >> 8);
    tail[34] = (uint8_t)(27600 & 0xff);
    botPoolJoinProof(&key, cookie, tail, proof);
    UT_ASSERT_MSG(memcmp(proof, "7a807c86f4f10b3ce44e36511456d34d"
                                "8431d8c0d5c60f96cd6f0e4723dfd1d8", 64) == 0,
                  "the join proof vector");

    memset(zero, 0, sizeof(zero));
    memset(plain, 0, sizeof(plain));
    memcpy(plain, "sesame", 6);
    memcpy(cookie2, cookie, 16);
    cookie2[0] ^= 1;
    UT_ASSERT(botPoolKeyFromText("another-pool-key-000002", 23, &other, err,
                                 sizeof(err)));

    /* A server in the pool with neither a key nor a list. */
    memset(&rule, 0, sizeof(rule));
    rule.enabled = true;
    rule.poolKey = &key;
    rule.listed = true;   /* no list: every address counts as listed */
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, tail) ==
              BOT_POOL_JOIN_POOL);
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, zero, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    /* The proof of another cookie (another address or time). */
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie2, proof, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    /* Another slot count than the proof was made for. */
    tail[0] = 4;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    tail[0] = 3;
    /* No cookie, or a join too short to hold the listen port. */
    UT_ASSERT(botPoolJoinVerdict(&rule, NULL, proof, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, NULL) ==
              BOT_POOL_JOIN_WRONG_KEY);
    /* Another pool's key. */
    rule.poolKey = &other;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    /* The pool key itself in the key field is not a proof. */
    {
        uint8_t raw[64];
        memset(raw, 0, sizeof(raw));
        memcpy(raw, key.bytes, key.len);
        rule.poolKey = &key;
        UT_ASSERT(botPoolJoinVerdict(&rule, cookie, raw, tail) ==
                  BOT_POOL_JOIN_WRONG_KEY);
    }

    /* No pool: -bothostkey and -bothosts alone decide. */
    memset(&rule, 0, sizeof(rule));
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_NO_HOSTS);
    rule.enabled = true;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_NO_HOSTS);
    rule.haveKey = true;
    memcpy(rule.key, plain, 64);
    rule.listed = true;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_PLAIN);
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, zero, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    /* A list and a key: both. */
    rule.haveList = true;
    rule.listed = false;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_UNLISTED);
    rule.listed = true;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_PLAIN);
    /* A list alone: the list is the proof. */
    rule.haveKey = false;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, zero, tail) ==
              BOT_POOL_JOIN_PLAIN);
    rule.listed = false;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, zero, tail) ==
              BOT_POOL_JOIN_UNLISTED);

    /* The pool with a key and a list: the proof passes from an address
     * that is not listed; without the proof the key and the list decide
     * as they do with no pool. */
    rule.poolKey = &key;
    rule.haveKey = true;
    rule.haveList = true;
    rule.listed = false;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, tail) ==
              BOT_POOL_JOIN_POOL);
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_UNLISTED);
    rule.listed = true;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, plain, tail) ==
              BOT_POOL_JOIN_PLAIN);
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, zero, tail) ==
              BOT_POOL_JOIN_WRONG_KEY);
    /* Bot Host connections off: nothing passes, the proof neither. */
    rule.enabled = false;
    UT_ASSERT(botPoolJoinVerdict(&rule, cookie, proof, tail) ==
              BOT_POOL_JOIN_NO_HOSTS);
    return 0;
}

/* ---- Damaged and cut input ----------------------------------------------- */

int run_bot_pool_damaged_input(void) {
    static const char *const names[] = {
        "hello_host", "hello_server", "challenge_host", "challenge_server",
        "register_host", "register_server", "registered_host",
        "registered_server", "update_host", "update_server",
        "update_ack_host", "servers_host", "bye_host", "error_no_pool",
        "error_session_unknown",
    };
    BotPoolKey key = poolTestKey();
    uint8_t in[BOT_POOL_MAX_PACKET], cut[BOT_POOL_MAX_PACKET + 8];
    uint8_t hostT[16], srvT[16], hostSk[32], srvSk[32];
    static BotPoolRegister reg;
    static BotPoolServerList list;
    size_t f;
    int n, len, i;

    UT_ASSERT(poolUnhex(HOST_TNONCE_HEX, hostT, 16) == 16);
    UT_ASSERT(poolUnhex(SRV_TNONCE_HEX, srvT, 16) == 16);
    botPoolSessionKey(&key, HOST_CNONCE, hostT, hostSk);
    botPoolSessionKey(&key, SRV_CNONCE, srvT, srvSk);

    for (f = 0; f < sizeof(names) / sizeof(names[0]); f++) {
        bool server = strstr(names[f], "server") != NULL;
        const uint8_t *tn = server ? srvT : hostT;
        const uint8_t *sk = server ? srvSk : hostSk;
        uint8_t op;
        n = poolFixture(names[f], in, sizeof(in));
        UT_ASSERT(n > 0);
        op = in[2];
        /* Every shorter length, and one byte more, is refused by the
         * decoder of its packet (HELLO alone may be longer: its tail is
         * spare room). */
        for (len = 0; len <= n + 1; len++) {
            BotPoolHello h;
            BotPoolChallenge c;
            BotPoolRegistered r;
            BotPoolSession s;
            BotPoolError e;
            bool ok = false;
            if (len == n) continue;
            memset(cut, 0, sizeof(cut));
            memcpy(cut, in, (size_t)(len < n ? len : n));
            switch (op) {
                case PACKET_BOT_POOL_HELLO:
                    ok = botPoolHelloDecode(cut, (size_t)len, &h) && len < n;
                    break;
                case PACKET_BOT_POOL_CHALLENGE:
                    ok = botPoolChallengeDecode(cut, (size_t)len, &c);
                    break;
                case PACKET_BOT_POOL_REGISTER:
                    ok = botPoolRegisterDecode(cut, (size_t)len, &key, &reg);
                    break;
                case PACKET_BOT_POOL_REGISTERED:
                    ok = botPoolRegisteredDecode(cut, (size_t)len, &key, tn,
                                                 &r);
                    break;
                case PACKET_BOT_POOL_ERROR:
                    ok = botPoolErrorDecode(cut, (size_t)len, &e);
                    break;
                default:
                    ok = botPoolSessionDecode(cut, (size_t)len, &s) &&
                         botPoolSessionMacOk(cut, (size_t)len, sk);
                    break;
            }
            UT_ASSERT_MSG(!ok, "%s cut to %d of %d bytes was taken",
                          names[f], len, n);
        }
        /* One bit changed anywhere in a packet with a MAC is refused. */
        if (op != PACKET_BOT_POOL_HELLO && op != PACKET_BOT_POOL_CHALLENGE &&
            op != PACKET_BOT_POOL_ERROR) {
            for (i = 0; i < n; i++) {
                BotPoolRegistered r;
                BotPoolSession s;
                bool ok;
                memcpy(cut, in, (size_t)n);
                cut[i] ^= 0x04;
                if (op == PACKET_BOT_POOL_REGISTER) {
                    ok = botPoolRegisterDecode(cut, (size_t)n, &key, &reg);
                } else if (op == PACKET_BOT_POOL_REGISTERED) {
                    ok = botPoolRegisteredDecode(cut, (size_t)n, &key, tn, &r);
                } else {
                    ok = botPoolSessionDecode(cut, (size_t)n, &s) &&
                         botPoolSessionMacOk(cut, (size_t)n, sk);
                }
                UT_ASSERT_MSG(!ok, "%s with byte %d changed was taken",
                              names[f], i);
            }
        }
        /* The wrong magic, packet number or version. */
        memcpy(cut, in, (size_t)n);
        cut[0] = 'X';
        UT_ASSERT(!botPoolIsPacket(cut, (size_t)n, NULL));
        memcpy(cut, in, (size_t)n);
        cut[3] = 2;
        UT_ASSERT(!botPoolIsPacket(cut, (size_t)n, NULL));
        memcpy(cut, in, (size_t)n);
        cut[2] = 255;
        UT_ASSERT(!botPoolIsPacket(cut, (size_t)n, NULL));
        cut[2] = 245;
        UT_ASSERT(!botPoolIsPacket(cut, (size_t)n, NULL));
    }

    /* The bodies: every cut is refused, a count or a length over its limit
     * is refused, and bytes after the last field are passed by. */
    {
        BotPoolHostDetails hd;
        BotPoolServerDetails sd;
        BotPoolHostUpdate hu;
        BotPoolServerUpdate su;
        BotPoolUpdateAck ack;
        uint8_t body[BOT_POOL_MAX_BODY + 4];
        int bn;

        n = poolFixture("register_host", in, sizeof(in));
        UT_ASSERT(botPoolRegisterDecode(in, (size_t)n, &key, &reg));
        bn = reg.bodyLen;
        memcpy(body, reg.body, (size_t)bn);
        for (len = 0; len < bn; len++) {
            UT_ASSERT_MSG(!botPoolHostDetailsDecode(body, (size_t)len, &hd),
                          "host details cut to %d", len);
        }
        body[bn] = 0x99;   /* one byte of a later version */
        UT_ASSERT(botPoolHostDetailsDecode(body, (size_t)bn + 1, &hd));
        UT_ASSERT(hd.brainCount == 2);
        /* Region length 9; name length 33; 13 brains; a brain name of 65. */
        memcpy(body, reg.body, (size_t)bn);
        body[18] = 9;
        UT_ASSERT(!botPoolHostDetailsDecode(body, (size_t)bn, &hd));
        memcpy(body, reg.body, (size_t)bn);
        body[21] = 33;
        UT_ASSERT(!botPoolHostDetailsDecode(body, (size_t)bn, &hd));
        memcpy(body, reg.body, (size_t)bn);
        UT_ASSERT(body[32] == 2);
        body[32] = 13;
        UT_ASSERT(!botPoolHostDetailsDecode(body, (size_t)bn, &hd));
        memcpy(body, reg.body, (size_t)bn);
        body[33] = 65;
        UT_ASSERT(!botPoolHostDetailsDecode(body, (size_t)bn, &hd));
        /* A zero byte inside a name. */
        memcpy(body, reg.body, (size_t)bn);
        body[24] = 0;
        UT_ASSERT(!botPoolHostDetailsDecode(body, (size_t)bn, &hd));

        n = poolFixture("register_server", in, sizeof(in));
        UT_ASSERT(botPoolRegisterDecode(in, (size_t)n, &key, &reg));
        bn = reg.bodyLen;
        memcpy(body, reg.body, (size_t)bn);
        for (len = 0; len < bn; len++) {
            UT_ASSERT(!botPoolServerDetailsDecode(body, (size_t)len, &sd));
        }
        body[bn] = 0;
        UT_ASSERT(botPoolServerDetailsDecode(body, (size_t)bn + 1, &sd));
        body[14] = 6;   /* an address family that is not 0 or 4 */
        UT_ASSERT(!botPoolServerDetailsDecode(body, (size_t)bn, &sd));

        {
            BotPoolSession s;
            n = poolFixture("update_host", in, sizeof(in));
            UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
            memcpy(body, s.body, s.bodyLen);
            for (len = 0; len < s.bodyLen; len++) {
                UT_ASSERT(!botPoolHostUpdateDecode(body, (size_t)len, &hu));
            }
            body[7] = 17;   /* rows */
            UT_ASSERT(!botPoolHostUpdateDecode(body, s.bodyLen, &hu));

            n = poolFixture("update_server", in, sizeof(in));
            UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
            memcpy(body, s.body, s.bodyLen);
            for (len = 0; len < s.bodyLen; len++) {
                UT_ASSERT(!botPoolServerUpdateDecode(body, (size_t)len, &su));
            }
            body[9] = 5;    /* brains */
            UT_ASSERT(!botPoolServerUpdateDecode(body, s.bodyLen, &su));

            n = poolFixture("update_ack_host", in, sizeof(in));
            UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
            for (len = 0; len < s.bodyLen; len++) {
                UT_ASSERT(!botPoolUpdateAckDecode(s.body, (size_t)len, &ack));
            }

            n = poolFixture("servers_host", in, sizeof(in));
            UT_ASSERT(botPoolSessionDecode(in, (size_t)n, &s));
            memcpy(body, s.body, s.bodyLen);
            for (len = 0; len < s.bodyLen; len++) {
                UT_ASSERT(!botPoolServerListDecode(body, (size_t)len, &list));
            }
            body[4] = 17;   /* entries */
            UT_ASSERT(!botPoolServerListDecode(body, s.bodyLen, &list));
        }
    }

    /* A REGISTER whose length field names more than the packet holds, and
     * one as long as a packet may be. */
    n = poolFixture("register_host", in, sizeof(in));
    memcpy(cut, in, (size_t)n);
    cut[30] = 0xff;
    cut[31] = 0xff;
    UT_ASSERT(!botPoolRegisterDecode(cut, (size_t)n, &key, &reg));
    memset(&reg, 0, sizeof(reg));
    reg.role = BOT_POOL_ROLE_HOST;
    reg.keyId = 1;
    reg.bodyLen = BOT_POOL_MAX_BODY;
    UT_ASSERT(botPoolRegisterEncode(&reg, &key, cut, sizeof(cut)) ==
              BOT_POOL_MAX_PACKET);
    UT_ASSERT(botPoolRegisterDecode(cut, BOT_POOL_MAX_PACKET, &key, &reg));
    reg.bodyLen = BOT_POOL_MAX_BODY + 1;
    UT_ASSERT(botPoolRegisterEncode(&reg, &key, cut, sizeof(cut)) < 0);
    /* Encoders refuse a buffer that is too small and a count over the
     * limit. */
    {
        BotPoolHostDetails hd;
        BotPoolHello h;
        uint8_t tiny[8];
        memset(&hd, 0, sizeof(hd));
        memset(&h, 0, sizeof(h));
        UT_ASSERT(botPoolHostDetailsEncode(&hd, tiny, sizeof(tiny)) < 0);
        UT_ASSERT(botPoolHelloEncode(&h, tiny, sizeof(tiny)) < 0);
        hd.brainCount = BOT_POOL_MAX_HOST_BRAINS + 1;
        UT_ASSERT(botPoolHostDetailsEncode(&hd, cut, sizeof(cut)) < 0);
    }
    return 0;
}

/* ---- The key, the options and the names ---------------------------------- */

int run_bot_pool_key_and_options(void) {
    BotPoolKey key;
    BotPoolServerOpts opts;
    char err[256], path[512], arg[540], host[64], out[40];
    uint16_t port;
    uint8_t id;
    FILE *f;

    /* The key. */
    UT_ASSERT(botPoolKeyLoad(POOL_KEY_TEXT, &key, err, sizeof(err)));
    UT_ASSERT(key.len == strlen(POOL_KEY_TEXT));
    UT_ASSERT(memcmp(key.bytes, POOL_KEY_TEXT, key.len) == 0);
    UT_ASSERT(!botPoolKeyLoad("fifteen-chars-0", &key, err, sizeof(err)));
    UT_ASSERT(err[0] != '\0' && strstr(err, "fifteen") == NULL);
    UT_ASSERT(botPoolKeyLoad("sixteen-chars-01", &key, err, sizeof(err)));
    UT_ASSERT(botPoolKeyLoad("0123456789abcdef0123456789abcdef"
                             "0123456789abcdef0123456789abcdef", &key, err,
                             sizeof(err)));
    UT_ASSERT(!botPoolKeyLoad("0123456789abcdef0123456789abcdef"
                              "0123456789abcdef0123456789abcdefX", &key, err,
                              sizeof(err)));
    UT_ASSERT(!botPoolKeyLoad("a key with spaces in it", &key, err,
                              sizeof(err)));
    UT_ASSERT(strstr(err, "with") == NULL);
    UT_ASSERT(!botPoolKeyLoad("tab\tin-the-key-00000", &key, err,
                              sizeof(err)));

    /* The key from a file: the white space at its end is dropped. */
    UT_ASSERT(utScratchPath(path, sizeof(path), "bot_pool_key.txt"));
    f = fopen(path, "wb");
    UT_ASSERT(f != NULL);
    fprintf(f, "%s \t\r\n\n", POOL_KEY_TEXT);
    fclose(f);
    snprintf(arg, sizeof(arg), "@%s", path);
    UT_ASSERT_MSG(botPoolKeyLoad(arg, &key, err, sizeof(err)), "%s", err);
    UT_ASSERT(key.len == strlen(POOL_KEY_TEXT));
    UT_ASSERT(memcmp(key.bytes, POOL_KEY_TEXT, key.len) == 0);
    f = fopen(path, "wb");
    UT_ASSERT(f != NULL);
    fprintf(f, "two words-in-this-key\n");
    fclose(f);
    UT_ASSERT(!botPoolKeyLoad(arg, &key, err, sizeof(err)));
    UT_ASSERT(strstr(err, "words") == NULL);
    f = fopen(path, "wb");
    UT_ASSERT(f != NULL);
    {
        int i;
        for (i = 0; i < 400; i++) fputc('k', f);
    }
    fclose(f);
    UT_ASSERT(!botPoolKeyLoad(arg, &key, err, sizeof(err)));
    remove(path);
    UT_ASSERT(!botPoolKeyLoad(arg, &key, err, sizeof(err)));

    /* host[:port]. */
    UT_ASSERT(botPoolParseHostPort("tracker.example", 50000, host,
                                   sizeof(host), &port));
    UT_ASSERT(strcmp(host, "tracker.example") == 0 && port == 50000);
    UT_ASSERT(botPoolParseHostPort("127.0.0.1:51234", 50000, host,
                                   sizeof(host), &port));
    UT_ASSERT(strcmp(host, "127.0.0.1") == 0 && port == 51234);
    UT_ASSERT(!botPoolParseHostPort("host:", 50000, host, sizeof(host),
                                    &port));
    UT_ASSERT(!botPoolParseHostPort("host:0", 50000, host, sizeof(host),
                                    &port));
    UT_ASSERT(!botPoolParseHostPort("host:70000", 50000, host, sizeof(host),
                                    &port));
    UT_ASSERT(!botPoolParseHostPort("host:12x", 50000, host, sizeof(host),
                                    &port));
    UT_ASSERT(!botPoolParseHostPort(":500", 50000, host, sizeof(host),
                                    &port));
    UT_ASSERT(!botPoolParseHostPort("", 50000, host, sizeof(host), &port));

    /* The key id and the region. */
    UT_ASSERT(botPoolParseKeyId("1", &id) && id == 1);
    UT_ASSERT(botPoolParseKeyId("255", &id) && id == 255);
    UT_ASSERT(!botPoolParseKeyId("0", &id));
    UT_ASSERT(!botPoolParseKeyId("256", &id));
    UT_ASSERT(!botPoolParseKeyId("2a", &id));
    UT_ASSERT(!botPoolParseKeyId("", &id));
    UT_ASSERT(botPoolRegionOk("") && botPoolRegionOk("eu-west"));
    UT_ASSERT(botPoolRegionOk("12345678") && !botPoolRegionOk("123456789"));
    UT_ASSERT(!botPoolRegionOk("eu west") && !botPoolRegionOk("\xc3\xa9"));

    /* The server's options. None: the pool is off. */
    UT_ASSERT(botPoolServerOptsCheck(NULL, NULL, NULL, NULL, true,
                                     "tracker.example", 50000, &opts, err,
                                     sizeof(err)));
    UT_ASSERT(!opts.on);
    /* A key and no -botpool: the -tracker address. */
    UT_ASSERT(botPoolServerOptsCheck(NULL, POOL_KEY_TEXT, NULL, NULL, true,
                                     "tracker.example", 50123, &opts, err,
                                     sizeof(err)));
    UT_ASSERT(opts.on && strcmp(opts.host, "tracker.example") == 0);
    UT_ASSERT(opts.port == 50123 && opts.keyId == 1 && opts.region[0] == 0);
    /* -notracker and no -botpool: no address. */
    UT_ASSERT(!botPoolServerOptsCheck(NULL, POOL_KEY_TEXT, NULL, NULL, false,
                                      "", 0, &opts, err, sizeof(err)));
    UT_ASSERT(!opts.on && strstr(err, "-notracker") != NULL);
    /* -notracker with -botpool: the pool still runs. */
    UT_ASSERT(botPoolServerOptsCheck("127.0.0.1:50999", POOL_KEY_TEXT, "7",
                                     "us", false, "", 0, &opts, err,
                                     sizeof(err)));
    UT_ASSERT(opts.on && strcmp(opts.host, "127.0.0.1") == 0);
    UT_ASSERT(opts.port == 50999 && opts.keyId == 7);
    UT_ASSERT(strcmp(opts.region, "us") == 0);
    UT_ASSERT(botPoolServerOptsCheck("pool.example", POOL_KEY_TEXT, NULL,
                                     NULL, true, "tracker.example", 50123,
                                     &opts, err, sizeof(err)));
    UT_ASSERT(strcmp(opts.host, "pool.example") == 0 &&
              opts.port == BOT_POOL_DEFAULT_PORT);
    /* What the server must not start with; the key is never in the text. */
    UT_ASSERT(!botPoolServerOptsCheck("pool.example", NULL, NULL, NULL, true,
                                      "t", 1, &opts, err, sizeof(err)));
    UT_ASSERT(strstr(err, "-botpoolkey") != NULL);
    UT_ASSERT(!botPoolServerOptsCheck(NULL, NULL, "2", NULL, true, "t", 1,
                                      &opts, err, sizeof(err)));
    UT_ASSERT(!botPoolServerOptsCheck(NULL, NULL, NULL, "eu", true, "t", 1,
                                      &opts, err, sizeof(err)));
    UT_ASSERT(!botPoolServerOptsCheck("pool.example", "short-secret", NULL,
                                      NULL, true, "t", 1, &opts, err,
                                      sizeof(err)));
    UT_ASSERT(!opts.on && strstr(err, "short-secret") == NULL);
    UT_ASSERT(!botPoolServerOptsCheck("pool.example:x", POOL_KEY_TEXT, NULL,
                                      NULL, true, "t", 1, &opts, err,
                                      sizeof(err)));
    UT_ASSERT(strstr(err, POOL_KEY_TEXT) == NULL);
    UT_ASSERT(!botPoolServerOptsCheck("pool.example", POOL_KEY_TEXT, "0",
                                      NULL, true, "t", 1, &opts, err,
                                      sizeof(err)));
    UT_ASSERT(!botPoolServerOptsCheck("pool.example", POOL_KEY_TEXT, NULL,
                                      "too-long-region", true, "t", 1, &opts,
                                      err, sizeof(err)));
    UT_ASSERT(!opts.on);

    /* A name for a REGISTER: the tracker refuses a byte under 0x20, 0x7F
     * and anything that is not UTF-8, and the cut to the limit must not
     * fall inside a character. */
    botPoolCleanText("plain name", out, BOT_POOL_NAME_LEN);
    UT_ASSERT(strcmp(out, "plain name") == 0);
    botPoolCleanText("a\x01" "b\x7f" "c\td", out, BOT_POOL_NAME_LEN);
    UT_ASSERT(strcmp(out, "abcd") == 0);
    /* 31 letters and a two-byte character: its second byte would be the
     * 33rd, so the whole character is left out. */
    botPoolCleanText("0123456789012345678901234567890\xc3\xa9", out,
                     BOT_POOL_NAME_LEN);
    UT_ASSERT(strcmp(out, "0123456789012345678901234567890") == 0);
    /* 30 letters and a three-byte character: its last byte would be the
     * 33rd, and the 32nd byte falls inside it. */
    botPoolCleanText("012345678901234567890123456789\xe2\x82\xac", out,
                     BOT_POOL_NAME_LEN);
    UT_ASSERT(strlen(out) == 30);
    /* 29 letters and the same character: it ends on the 32nd byte. */
    botPoolCleanText("01234567890123456789012345678\xe2\x82\xacxyz", out,
                     BOT_POOL_NAME_LEN);
    UT_ASSERT(strcmp(out, "01234567890123456789012345678\xe2\x82\xac") == 0);
    /* Bytes that are not UTF-8: a lone continuation byte, a cut
     * character, an overlong form, a surrogate. */
    botPoolCleanText("a\x80" "b\xc3" "c\xc0\xaf" "d\xed\xa0\x80" "e", out,
                     BOT_POOL_NAME_LEN);
    UT_ASSERT(strcmp(out, "abcde") == 0);
    botPoolCleanText("r\xc3\xa9gion-long", out, BOT_POOL_REGION_LEN);
    UT_ASSERT(strcmp(out, "r\xc3\xa9gion-") == 0);
    botPoolCleanText("", out, BOT_POOL_NAME_LEN);
    UT_ASSERT(out[0] == '\0');
    return 0;
}

/* ---- The registration client --------------------------------------------- */

/* Random bytes the test knows: a counter. */
static void poolCountRandom(void *ctx, uint8_t *out, size_t n) {
    uint8_t *next = (uint8_t *)ctx;
    size_t i;
    for (i = 0; i < n; i++) out[i] = (*next)++;
}

/* The tracker's side of one client, made here. */
typedef struct {
    BotPoolKey key;
    uint8_t    trackerNonce[16];
    uint8_t    clientNonce[8];
    uint8_t    sessionKey[32];
    uint64_t   sessionId;
    uint32_t   outSeq;
    uint32_t   lastSeqIn;
} PoolFakeTracker;

/* A CHALLENGE for the HELLO in pkt. */
static int fakeChallenge(PoolFakeTracker *t, const uint8_t *pkt, int len,
                         uint8_t *out) {
    BotPoolHello h;
    BotPoolChallenge c;
    if (!botPoolHelloDecode(pkt, (size_t)len, &h)) return -1;
    memcpy(t->clientNonce, h.clientNonce, 8);
    memcpy(c.clientNonce, h.clientNonce, 8);
    memcpy(c.trackerNonce, t->trackerNonce, 16);
    return botPoolChallengeEncode(&c, out, BOT_POOL_MAX_PACKET);
}

/* A REGISTERED for the REGISTER in pkt, opening session id. */
static int fakeRegistered(PoolFakeTracker *t, const uint8_t *pkt, int len,
                          uint64_t id, uint8_t lastAddrByte, uint8_t *out) {
    static BotPoolRegister reg;
    BotPoolRegistered r;
    if (!botPoolRegisterDecode(pkt, (size_t)len, &t->key, &reg)) return -1;
    if (memcmp(reg.trackerNonce, t->trackerNonce, 16) != 0) return -1;
    memset(&r, 0, sizeof(r));
    memcpy(r.clientNonce, reg.clientNonce, 8);
    r.sessionId = id;
    r.updateSecs = 15;
    r.timeoutSecs = 60;
    r.family = 4;
    r.addr[0] = 192;
    r.addr[3] = lastAddrByte;
    r.port = 27600;
    t->sessionId = id;
    t->outSeq = 0;
    t->lastSeqIn = 0;
    botPoolSessionKey(&t->key, reg.clientNonce, t->trackerNonce,
                      t->sessionKey);
    return botPoolRegisteredEncode(&r, &t->key, t->trackerNonce, out,
                                   BOT_POOL_MAX_PACKET);
}

static int fakeAck(PoolFakeTracker *t, uint32_t listVersion, uint8_t *out) {
    BotPoolUpdateAck a;
    uint8_t body[8];
    memset(&a, 0, sizeof(a));
    a.listVersion = listVersion;
    a.hosts = 1;
    a.servers = 1;
    (void)botPoolUpdateAckEncode(&a, body, sizeof(body));
    return botPoolSessionEncode(PACKET_BOT_POOL_UPDATE_ACK, t->sessionId,
                                ++t->outSeq, body, 8, t->sessionKey, out,
                                BOT_POOL_MAX_PACKET);
}

static int fakeServers(PoolFakeTracker *t, uint32_t version, int count,
                       uint8_t *out) {
    static BotPoolServerList l;
    uint8_t body[BOT_POOL_MAX_BODY];
    int i, n;
    memset(&l, 0, sizeof(l));
    l.version = version;
    l.count = (uint8_t)count;
    for (i = 0; i < count; i++) {
        l.e[i].family = 4;
        l.e[i].addr[0] = 10;
        l.e[i].addr[3] = (uint8_t)(i + 1);
        l.e[i].port = 27500;
    }
    n = botPoolServerListEncode(&l, body, sizeof(body));
    return botPoolSessionEncode(PACKET_BOT_POOL_SERVERS, t->sessionId,
                                ++t->outSeq, body, (size_t)n, t->sessionKey,
                                out, BOT_POOL_MAX_PACKET);
}

static int fakeError(const uint8_t id[8], uint8_t code, uint8_t *out) {
    BotPoolError e;
    memcpy(e.id, id, 8);
    e.code = code;
    e.highest = 1;
    return botPoolErrorEncode(&e, out, BOT_POOL_MAX_PACKET);
}

/* True when pkt is an UPDATE of the tracker's session with a good MAC and
 * a number above the last one. */
static bool fakeTakesUpdate(PoolFakeTracker *t, const uint8_t *pkt, int len) {
    BotPoolSession s;
    if (!botPoolSessionDecode(pkt, (size_t)len, &s)) return false;
    if (s.op != PACKET_BOT_POOL_UPDATE || s.sessionId != t->sessionId) {
        return false;
    }
    if (!botPoolSessionMacOk(pkt, (size_t)len, t->sessionKey)) return false;
    if (s.seq <= t->lastSeqIn) return false;
    t->lastSeqIn = s.seq;
    return true;
}

static void fakeInit(PoolFakeTracker *t, uint8_t nonceFirst) {
    memset(t, 0, sizeof(*t));
    t->key = poolTestKey();
    poolFill(t->trackerNonce, nonceFirst, 16);
}

/* Run a new client through HELLO, CHALLENGE, REGISTER and REGISTERED at
 * time now. 0 on success. */
static int poolOpenSession(BotPoolClient *c, PoolFakeTracker *t, uint64_t now,
                           uint64_t sessionId) {
    uint8_t pkt[BOT_POOL_MAX_PACKET], ans[BOT_POOL_MAX_PACKET];
    int n, m;
    n = botPoolClientTick(c, now, pkt, sizeof(pkt));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN);
    m = fakeChallenge(t, pkt, n, ans);
    UT_ASSERT(m > 0);
    UT_ASSERT(botPoolClientOnPacket(c, ans, (size_t)m, now) ==
              BOT_POOL_EV_CHALLENGE);
    n = botPoolClientTick(c, now, pkt, sizeof(pkt));
    UT_ASSERT(n > BOT_POOL_REGISTER_FIXED);
    m = fakeRegistered(t, pkt, n, sessionId, 10, ans);
    UT_ASSERT(m > 0);
    UT_ASSERT(botPoolClientOnPacket(c, ans, (size_t)m, now) &
              BOT_POOL_EV_REGISTERED);
    return 0;
}

int run_bot_pool_client_register(void) {
    static BotPoolClient c;
    PoolFakeTracker t;
    BotPoolKey key = poolTestKey();
    uint8_t pkt[BOT_POOL_MAX_PACKET], pkt2[BOT_POOL_MAX_PACKET];
    uint8_t ans[BOT_POOL_MAX_PACKET], first[8];
    uint8_t rnd = 0x40;
    static const uint8_t details[] = { 1, 2, 3, 4, 5 };
    static const uint8_t update[] = { 9, 8, 7 };
    static const uint64_t helloAt[] = { 0, 5000, 15000, 35000, 75000,
                                        135000, 195000 };
    BotPoolHello h;
    size_t k;
    int n, m, len;
    uint64_t t0;

    fakeInit(&t, 0x70);
    botPoolClientInit(&c, BOT_POOL_ROLE_HOST, 1, &key, poolCountRandom, &rnd);
    botPoolClientSetDetails(&c, details, sizeof(details));
    botPoolClientSetUpdate(&c, update, sizeof(update));

    /* No answer: HELLO at once, then after 5, 10, 20 and 40 s, then every
     * 60 s, each with the same client nonce, and nothing in between. */
    for (k = 0; k < sizeof(helloAt) / sizeof(helloAt[0]); k++) {
        uint64_t at = 1000 + helloAt[k];
        if (k > 0) {
            UT_ASSERT_MSG(botPoolClientTick(&c, at - 1, pkt,
                                            sizeof(pkt)) == 0,
                          "a HELLO before %u ms", (unsigned)helloAt[k]);
        }
        n = botPoolClientTick(&c, at, pkt, sizeof(pkt));
        UT_ASSERT_MSG(n == BOT_POOL_HELLO_LEN, "no HELLO at %u ms",
                      (unsigned)helloAt[k]);
        UT_ASSERT(botPoolHelloDecode(pkt, (size_t)n, &h));
        UT_ASSERT(h.role == BOT_POOL_ROLE_HOST && h.keyId == 1);
        if (k == 0) memcpy(first, h.clientNonce, 8);
        UT_ASSERT(memcmp(first, h.clientNonce, 8) == 0);
        UT_ASSERT(botPoolClientTick(&c, at, pkt2, sizeof(pkt2)) == 0);
        /* The missing answer is told once, with the second HELLO. */
        UT_ASSERT_MSG(botPoolClientSilent(&c) ==
                          (k == 1 ? BOT_POOL_SILENT_HELLO : 0),
                      "the missing answer at HELLO %d", (int)k);
    }
    UT_ASSERT(!c.haveSession);

    /* A CHALLENGE for another nonce, a cut one, and one with a changed
     * byte are dropped. */
    t0 = 1000 + 195000 + 100;
    m = fakeChallenge(&t, pkt, n, ans);
    UT_ASSERT(m == BOT_POOL_CHALLENGE_LEN);
    ans[5] ^= 1;
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0) == 0);
    ans[5] ^= 1;
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m - 1, t0) == 0);
    UT_ASSERT(c.reg == BOT_POOL_REG_HELLO);
    /* The real one: the REGISTER goes at once, and the same bytes again
     * 2, 4 and 8 s after the CHALLENGE. */
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0) ==
              BOT_POOL_EV_CHALLENGE);
    len = botPoolClientTick(&c, t0, pkt, sizeof(pkt));
    UT_ASSERT(len == BOT_POOL_REGISTER_FIXED + (int)sizeof(details));
    {
        static BotPoolRegister reg;
        UT_ASSERT(botPoolRegisterDecode(pkt, (size_t)len, &key, &reg));
        UT_ASSERT(reg.role == BOT_POOL_ROLE_HOST && reg.keyId == 1);
        UT_ASSERT(memcmp(reg.clientNonce, first, 8) == 0);
        UT_ASSERT(memcmp(reg.trackerNonce, t.trackerNonce, 16) == 0);
        UT_ASSERT(reg.bodyLen == sizeof(details));
        UT_ASSERT(memcmp(reg.body, details, sizeof(details)) == 0);
    }
    UT_ASSERT(botPoolClientTick(&c, t0 + 1999, pkt2, sizeof(pkt2)) == 0);
    UT_ASSERT(botPoolClientTick(&c, t0 + 2000, pkt2, sizeof(pkt2)) == len);
    UT_ASSERT(memcmp(pkt, pkt2, (size_t)len) == 0);
    UT_ASSERT(botPoolClientTick(&c, t0 + 3999, pkt2, sizeof(pkt2)) == 0);
    UT_ASSERT(botPoolClientTick(&c, t0 + 4000, pkt2, sizeof(pkt2)) == len);
    UT_ASSERT(memcmp(pkt, pkt2, (size_t)len) == 0);
    UT_ASSERT(botPoolClientTick(&c, t0 + 8000, pkt2, sizeof(pkt2)) == len);
    UT_ASSERT(memcmp(pkt, pkt2, (size_t)len) == 0);
    UT_ASSERT(botPoolClientTick(&c, t0 + 14999, pkt2, sizeof(pkt2)) == 0);
    UT_ASSERT(botPoolClientSilent(&c) == 0);
    /* A second CHALLENGE while the REGISTER is out changes nothing. */
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0 + 9000) == 0);
    /* No REGISTERED 15 s after the CHALLENGE: a HELLO with a new nonce. */
    n = botPoolClientTick(&c, t0 + 15000, pkt2, sizeof(pkt2));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN);
    UT_ASSERT(botPoolHelloDecode(pkt2, (size_t)n, &h));
    UT_ASSERT(memcmp(h.clientNonce, first, 8) != 0);
    /* As with a wrong key: told once, and not as a tracker that is away. */
    UT_ASSERT(botPoolClientSilent(&c) == BOT_POOL_SILENT_REGISTER);
    UT_ASSERT(botPoolClientSilent(&c) == 0);
    UT_ASSERT(strstr(botPoolSilentText(BOT_POOL_SILENT_REGISTER), "key") !=
              NULL);
    UT_ASSERT(strstr(botPoolSilentText(BOT_POOL_SILENT_HELLO), "address") !=
              NULL);
    /* The REGISTERED of the registration given up is dropped. */
    m = fakeRegistered(&t, pkt, len, 0x1111, 10, ans);
    UT_ASSERT(m == BOT_POOL_REGISTERED_LEN);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0 + 15001) == 0);
    UT_ASSERT(!c.haveSession);

    /* The new one through to a session. A REGISTERED with a wrong MAC or
     * for another key is dropped first. */
    t0 += 15010;
    m = fakeChallenge(&t, pkt2, n, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0) ==
              BOT_POOL_EV_CHALLENGE);
    len = botPoolClientTick(&c, t0, pkt, sizeof(pkt));
    UT_ASSERT(len > 0);
    m = fakeRegistered(&t, pkt, len, 0x2222, 10, ans);
    ans[40] ^= 1;
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0) == 0);
    ans[40] ^= 1;
    ans[13] ^= 1;   /* the session id, under the MAC */
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0) == 0);
    ans[13] ^= 1;
    UT_ASSERT(!c.haveSession);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0) ==
              BOT_POOL_EV_REGISTERED);
    UT_ASSERT(c.haveSession && c.sessionId == 0x2222);
    UT_ASSERT(c.listVersion == 0);
    /* The UPDATE goes at once, with number 1 and this client's body. */
    n = botPoolClientTick(&c, t0, pkt, sizeof(pkt));
    {
        BotPoolSession s;
        UT_ASSERT(botPoolSessionDecode(pkt, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_UPDATE && s.seq == 1);
        UT_ASSERT(s.bodyLen == sizeof(update));
        UT_ASSERT(memcmp(s.body, update, sizeof(update)) == 0);
    }
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));
    UT_ASSERT(botPoolClientTick(&c, t0, pkt, sizeof(pkt)) == 0);
    /* The same REGISTERED again (the tracker answered a resent REGISTER)
     * does not start the session again. */
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, t0 + 10) == 0);
    UT_ASSERT(c.outSeq == 1);
    /* The tracker stops answering after that: told again. */
    UT_ASSERT(botPoolClientTick(&c, t0 + 45000, pkt, sizeof(pkt)) ==
              BOT_POOL_HELLO_LEN);
    UT_ASSERT(botPoolClientSilent(&c) == 0);
    for (k = 0; k < 3; k++) {
        (void)botPoolClientTick(&c, t0 + 50000, pkt, sizeof(pkt));
    }
    UT_ASSERT(botPoolClientSilent(&c) == BOT_POOL_SILENT_HELLO);
    return 0;
}

int run_bot_pool_client_session(void) {
    static BotPoolClient c;
    PoolFakeTracker t, old;
    BotPoolKey key = poolTestKey();
    uint8_t pkt[BOT_POOL_MAX_PACKET], ans[BOT_POOL_MAX_PACKET];
    uint8_t sid[8], rnd = 0x10;
    static const uint8_t details[] = { 1, 2, 3 };
    uint8_t update[4] = { 0, 0, 0, 0 };
    BotPoolSession s;
    int n, m;
    uint64_t now = 50000;

    fakeInit(&t, 0x30);
    botPoolClientInit(&c, BOT_POOL_ROLE_HOST, 1, &key, poolCountRandom, &rnd);
    botPoolClientSetDetails(&c, details, sizeof(details));
    botPoolClientSetUpdate(&c, update, sizeof(update));
    UT_ASSERT(poolOpenSession(&c, &t, now, 0xabc001) == 0);
    n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));

    /* The answers: an ACK, then the list. */
    m = fakeAck(&t, 3, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_ACK);
    UT_ASSERT(c.haveAck && c.lastAck.listVersion == 3);
    m = fakeServers(&t, 3, 2, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_SERVERS);
    UT_ASSERT(c.haveList && c.list.count == 2 && c.listVersion == 3);
    /* The same packet again (an old sequence number) is dropped. */
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) == 0);
    /* A list with a wrong MAC, and one for another session. */
    m = fakeServers(&t, 4, 1, ans);
    ans[m - 1] ^= 1;
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) == 0);
    UT_ASSERT(c.list.count == 2 && c.listVersion == 3);
    t.sessionId ^= 1;
    m = fakeServers(&t, 4, 1, ans);
    t.sessionId ^= 1;
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) == 0);
    UT_ASSERT(c.list.count == 2);
    /* The number of a packet with a wrong MAC was not counted: the next
     * good one, with that number or a higher one, is taken. */
    m = fakeServers(&t, 5, 1, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_SERVERS);
    UT_ASSERT(c.list.count == 1 && c.listVersion == 5);

    /* UPDATEs: nothing for 15 s with no change; one at once on a change,
     * but at most one a second. */
    UT_ASSERT(botPoolClientTick(&c, now + 14999, pkt, sizeof(pkt)) == 0);
    n = botPoolClientTick(&c, now + 15000, pkt, sizeof(pkt));
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));
    now += 15000;
    m = fakeAck(&t, 5, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_ACK);
    update[0] = 1;
    botPoolClientSetUpdate(&c, update, sizeof(update));
    UT_ASSERT(botPoolClientTick(&c, now + 500, pkt, sizeof(pkt)) == 0);
    n = botPoolClientTick(&c, now + 1000, pkt, sizeof(pkt));
    UT_ASSERT(botPoolSessionDecode(pkt, (size_t)n, &s));
    UT_ASSERT(s.body[0] == 1 && s.seq == 3);
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));
    /* The same body set again sends nothing. */
    botPoolClientSetUpdate(&c, update, sizeof(update));
    UT_ASSERT(botPoolClientTick(&c, now + 3000, pkt, sizeof(pkt)) == 0);
    now += 1000;
    m = fakeAck(&t, 5, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_ACK);
    UT_ASSERT(botPoolClientLive(&c, now + 1000));

    /* The tracker goes silent. The UPDATEs go on, and 45 s after the last
     * ACK a HELLO goes out; the session and the list are kept. */
    n = botPoolClientTick(&c, now + 15000, pkt, sizeof(pkt));
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));
    n = botPoolClientTick(&c, now + 30000, pkt, sizeof(pkt));
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));
    UT_ASSERT(botPoolClientTick(&c, now + 44999, pkt, sizeof(pkt)) == 0);
    n = botPoolClientTick(&c, now + 45000, pkt, sizeof(pkt));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN && pkt[2] == PACKET_BOT_POOL_HELLO);
    UT_ASSERT(!botPoolClientLive(&c, now + 45000));
    n = botPoolClientTick(&c, now + 45000, pkt, sizeof(pkt));
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));   /* the 15 s UPDATE is due too */
    UT_ASSERT(c.haveSession && c.sessionId == 0xabc001);
    UT_ASSERT(c.haveList && c.list.count == 1 && c.listVersion == 5);
    /* Minutes later still silent: HELLOs by the same waits, the list
     * still held. */
    n = botPoolClientTick(&c, now + 50000, pkt, sizeof(pkt));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN);
    now += 600000;
    while (botPoolClientTick(&c, now, pkt, sizeof(pkt)) > 0) {
    }
    UT_ASSERT(c.haveSession && c.haveList && c.list.count == 1);

    /* The tracker comes back as a new process: it knows no session. Its
     * ERROR 3 for this session starts nothing new (a HELLO is under way)
     * and drops nothing. */
    old = t;
    fakeInit(&t, 0x90);
    {
        int i;
        for (i = 0; i < 8; i++) sid[i] = (uint8_t)(0xabc001ull >> (56 - 8 * i));
    }
    m = fakeError(sid, BOT_POOL_ERR_SESSION, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_ERROR);
    UT_ASSERT(c.haveSession && c.haveList && c.lastError == 3);
    /* An ERROR for an id this client does not hold is dropped. */
    sid[7] ^= 0x55;
    m = fakeError(sid, BOT_POOL_ERR_REFUSED, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) == 0);
    sid[7] ^= 0x55;
    /* The next HELLO is answered: a new session, numbers from 1, the list
     * version held back to 0 so the tracker sends the list again; the list
     * itself stays until that comes. */
    now += 60000;
    n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN);
    m = fakeChallenge(&t, pkt, n, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_CHALLENGE);
    n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
    m = fakeRegistered(&t, pkt, n, 0xabc002, 10, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_REGISTERED);
    UT_ASSERT(c.sessionId == 0xabc002 && c.listVersion == 0);
    UT_ASSERT(c.haveList && c.list.count == 1);
    n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
    UT_ASSERT(botPoolSessionDecode(pkt, (size_t)n, &s) && s.seq == 1);
    UT_ASSERT(fakeTakesUpdate(&t, pkt, n));
    /* A packet of the old session is dropped now. */
    m = fakeServers(&old, 9, 3, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) == 0);
    m = fakeServers(&t, 1, 3, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_SERVERS);
    UT_ASSERT(c.list.count == 3 && c.listVersion == 1);
    m = fakeAck(&t, 1, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_ACK);

    /* ERROR 3 with a live session and nothing under way: a HELLO at once,
     * the session kept. */
    {
        int i;
        for (i = 0; i < 8; i++) sid[i] = (uint8_t)(0xabc002ull >> (56 - 8 * i));
    }
    m = fakeError(sid, BOT_POOL_ERR_SESSION, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now + 100) ==
              BOT_POOL_EV_ERROR);
    n = botPoolClientTick(&c, now + 100, pkt, sizeof(pkt));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN && c.haveSession);
    /* "Pool full" for that HELLO: tried again after 60 s, not before; the
     * session still stands. */
    m = fakeError(c.clientNonce, BOT_POOL_ERR_FULL, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now + 200) ==
              BOT_POOL_EV_ERROR);
    UT_ASSERT(c.haveSession && c.reg == BOT_POOL_REG_WAIT);
    UT_ASSERT(botPoolClientTick(&c, now + 200 + 59999, pkt, sizeof(pkt)) !=
              BOT_POOL_HELLO_LEN);
    n = botPoolClientTick(&c, now + 200 + 60000, pkt, sizeof(pkt));
    UT_ASSERT(n == BOT_POOL_HELLO_LEN);
    now += 60200;
    /* The other errors: 10 minutes. */
    {
        static const uint8_t codes[] = { BOT_POOL_ERR_VERSION,
                                         BOT_POOL_ERR_KEY_ID,
                                         BOT_POOL_ERR_REFUSED,
                                         BOT_POOL_ERR_NO_POOL };
        size_t k;
        for (k = 0; k < sizeof(codes); k++) {
            m = fakeError(c.clientNonce, codes[k], ans);
            if (codes[k] == BOT_POOL_ERR_VERSION) ans[3] = 2;
            UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
                      BOT_POOL_EV_ERROR);
            UT_ASSERT(c.lastError == codes[k] && c.haveSession);
            UT_ASSERT(c.reg == BOT_POOL_REG_WAIT);
            while (botPoolClientTick(&c, now + 599999, pkt, sizeof(pkt)) > 0) {
                UT_ASSERT(pkt[2] != PACKET_BOT_POOL_HELLO);
            }
            now += 600000;
            for (;;) {
                n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
                UT_ASSERT_MSG(n > 0, "no HELLO 10 minutes after error %u",
                              (unsigned)codes[k]);
                if (pkt[2] == PACKET_BOT_POOL_HELLO) break;
            }
        }
    }
    /* Open again, then: the details change. A HELLO goes out, the old
     * session stays until the new REGISTERED, and the REGISTER carries the
     * new details. */
    m = fakeChallenge(&t, pkt, n, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_CHALLENGE);
    n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
    m = fakeRegistered(&t, pkt, n, 0xabc003, 10, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now) ==
              BOT_POOL_EV_REGISTERED);
    while (botPoolClientTick(&c, now, pkt, sizeof(pkt)) > 0) {
    }
    {
        static const uint8_t details2[] = { 7, 7, 7, 7 };
        static BotPoolRegister reg;
        botPoolClientSetDetails(&c, details2, sizeof(details2));
        n = botPoolClientTick(&c, now + 10, pkt, sizeof(pkt));
        UT_ASSERT(n == BOT_POOL_HELLO_LEN);
        UT_ASSERT(c.haveSession && c.sessionId == 0xabc003);
        m = fakeChallenge(&t, pkt, n, ans);
        UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now + 20) ==
                  BOT_POOL_EV_CHALLENGE);
        n = botPoolClientTick(&c, now + 20, pkt, sizeof(pkt));
        UT_ASSERT(botPoolRegisterDecode(pkt, (size_t)n, &key, &reg));
        UT_ASSERT(reg.bodyLen == sizeof(details2));
        UT_ASSERT(memcmp(reg.body, details2, sizeof(details2)) == 0);
        /* The tracker sees this client at another address now. */
        m = fakeRegistered(&t, pkt, n, 0xabc004, 11, ans);
        UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, now + 30) ==
                  (BOT_POOL_EV_REGISTERED | BOT_POOL_EV_ADDR_CHANGED));
        UT_ASSERT(c.sessionId == 0xabc004 && c.seenAddr[3] == 11);
        /* The same details set again start nothing. */
        botPoolClientSetDetails(&c, details2, sizeof(details2));
        while ((n = botPoolClientTick(&c, now + 40, pkt, sizeof(pkt))) > 0) {
            UT_ASSERT(pkt[2] == PACKET_BOT_POOL_UPDATE);
        }
    }
    now += 1000;

    /* The tracker's name gives another address: a HELLO at once with a new
     * nonce, the session kept until the new tracker answers. */
    {
        uint8_t before[8];
        memcpy(before, c.clientNonce, 8);
        botPoolClientTrackerMoved(&c, now);
        n = botPoolClientTick(&c, now, pkt, sizeof(pkt));
        UT_ASSERT(n == BOT_POOL_HELLO_LEN);
        UT_ASSERT(memcmp(pkt + 6, before, 8) != 0);
        UT_ASSERT(c.haveSession && c.sessionId == 0xabc004);
    }

    /* BYE: once, with the next number, and the client says nothing after
     * it. */
    {
        uint32_t seq = c.outSeq;
        n = botPoolClientBye(&c, pkt, sizeof(pkt));
        UT_ASSERT(n == BOT_POOL_SESSION_FIXED);
        UT_ASSERT(botPoolSessionDecode(pkt, (size_t)n, &s));
        UT_ASSERT(s.op == PACKET_BOT_POOL_BYE && s.seq == seq + 1);
        UT_ASSERT(s.sessionId == 0xabc004);
        UT_ASSERT(botPoolSessionMacOk(pkt, (size_t)n, t.sessionKey));
        UT_ASSERT(botPoolClientBye(&c, pkt, sizeof(pkt)) == 0);
        UT_ASSERT(botPoolClientTick(&c, now + 100000, pkt, sizeof(pkt)) == 0);
    }

    /* A server takes no SERVERS packet, and a client with no session says
     * no BYE. */
    fakeInit(&t, 0x60);
    botPoolClientInit(&c, BOT_POOL_ROLE_SERVER, 1, &key, poolCountRandom,
                      &rnd);
    botPoolClientSetDetails(&c, details, sizeof(details));
    UT_ASSERT(botPoolClientBye(&c, pkt, sizeof(pkt)) == 0);
    botPoolClientInit(&c, BOT_POOL_ROLE_SERVER, 1, &key, poolCountRandom,
                      &rnd);
    botPoolClientSetDetails(&c, details, sizeof(details));
    UT_ASSERT(poolOpenSession(&c, &t, 1000, 0x777) == 0);
    m = fakeServers(&t, 1, 1, ans);
    UT_ASSERT(botPoolClientOnPacket(&c, ans, (size_t)m, 1000) == 0);
    UT_ASSERT(!c.haveList);
    return 0;
}

/* ---- The Bot Host's servers ---------------------------------------------- */

static void poolListSet(BotPoolServerList *l, int i, uint8_t last,
                        uint16_t port, uint8_t startFirst, uint8_t flags) {
    memset(&l->e[i], 0, sizeof(l->e[i]));
    l->e[i].family = 4;
    l->e[i].addr[0] = 10;
    l->e[i].addr[3] = last;
    l->e[i].port = port;
    poolFill(l->e[i].startId, startFirst, 8);
    l->e[i].flags = flags;
}

int run_bot_pool_server_set(void) {
    static BotPoolServerSet s;
    static BotPoolServerList l;
    BotPoolSetChange chg;
    static const uint8_t listedAddr[4] = { 10, 0, 0, 9 };
    uint8_t a1[4] = { 10, 0, 0, 1 }, a2[4] = { 10, 0, 0, 2 };
    uint8_t a3[4] = { 10, 0, 0, 3 };
    uint32_t gen1;
    int i, p1, p2, p3;

    botPoolSetInit(&s);
    /* A --servers entry takes the first place, for good. */
    UT_ASSERT(botPoolSetAddListed(&s, listedAddr, 27500) == 0);

    /* A list of two: both added after it, both announced to at once. An
     * IPv6 entry is passed by, and of two entries with one address and
     * port the first stays. */
    memset(&l, 0, sizeof(l));
    l.version = 1;
    l.count = 4;
    poolListSet(&l, 0, 1, 27500, 0x10, 0);
    poolListSet(&l, 1, 2, 27500, 0x20, BOT_POOL_ENTRY_WANTS);
    poolListSet(&l, 2, 1, 27500, 0x99, BOT_POOL_ENTRY_CUSTOM);
    poolListSet(&l, 3, 7, 27500, 0x30, 0);
    l.e[3].family = 6;
    botPoolSetApplyList(&s, &l, &chg);
    p1 = botPoolSetFind(&s, a1, 27500);
    p2 = botPoolSetFind(&s, a2, 27500);
    UT_ASSERT(p1 == 1 && p2 == 2);
    UT_ASSERT(chg.added[p1] && chg.added[p2] && chg.announce[p1] &&
              chg.announce[p2] && chg.noRoom == 0);
    UT_ASSERT(s.e[p1].startId[0] == 0x10 && s.e[p1].flags == 0);
    UT_ASSERT(!s.e[p1].fromList && s.e[p1].inPool);
    for (i = 3; i < BOT_POOL_MAX_SERVERS; i++) UT_ASSERT(!s.e[i].used);
    gen1 = s.e[p1].gen;

    /* The same list again changes nothing. */
    botPoolSetApplyList(&s, &l, &chg);
    for (i = 0; i < BOT_POOL_MAX_SERVERS; i++) {
        UT_ASSERT(!chg.added[i] && !chg.freed[i] && !chg.announce[i] &&
                  !chg.leaving[i]);
    }
    /* "Wants hosts" turns on for server 1: announce at once. Staying on
     * for server 2 is no reason. */
    l.e[0].flags = BOT_POOL_ENTRY_WANTS;
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(chg.announce[p1] && !chg.announce[p2] && !chg.added[p1]);

    /* A refused host tries again: not for 5 minutes, then yes. */
    botPoolSetRefuse(&s, p1, 1000);
    UT_ASSERT(botPoolSetRefused(&s, p1, 1000));
    UT_ASSERT(botPoolSetRefused(&s, p1, 1000 + BOT_POOL_REFUSED_WAIT_MS - 1));
    UT_ASSERT(!botPoolSetRefused(&s, p1, 1000 + BOT_POOL_REFUSED_WAIT_MS));
    UT_ASSERT(!botPoolSetRefused(&s, p1, 1000));
    /* The wait ends early when the server's start id changes. */
    botPoolSetRefuse(&s, p1, 5000);
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(botPoolSetRefused(&s, p1, 6000) && !chg.announce[p1]);
    poolListSet(&l, 0, 1, 27500, 0x11, BOT_POOL_ENTRY_WANTS);
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(chg.announce[p1] && !chg.added[p1]);
    UT_ASSERT(!botPoolSetRefused(&s, p1, 6000));
    UT_ASSERT(s.e[p1].gen == gen1);
    /* And when the server leaves the list and is added again. */
    botPoolSetRefuse(&s, p2, 5000);
    l.count = 1;
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(chg.freed[p2] && !s.e[p2].used);
    l.count = 2;
    botPoolSetApplyList(&s, &l, &chg);
    p2 = botPoolSetFind(&s, a2, 27500);
    UT_ASSERT(p2 == 2 && chg.added[p2] && chg.announce[p2]);
    UT_ASSERT(!botPoolSetRefused(&s, p2, 6000));

    /* A server leaves the list while the host is connected: the place is
     * kept, and it cannot go to another server. */
    botPoolSetBusy(&s, p1);
    l.count = 2;
    poolListSet(&l, 0, 3, 27500, 0x40, 0);     /* server 3 in place of 1 */
    botPoolSetApplyList(&s, &l, &chg);
    p3 = botPoolSetFind(&s, a3, 27500);
    UT_ASSERT(chg.leaving[p1] && !chg.freed[p1]);
    UT_ASSERT(s.e[p1].used && s.e[p1].busy && !s.e[p1].inPool);
    UT_ASSERT(botPoolSetFind(&s, a1, 27500) == p1);
    UT_ASSERT(p3 == 3 && chg.added[p3]);
    /* The server ends the connection: the place is given back, and the
     * next new server takes it, with a new generation. */
    UT_ASSERT(botPoolSetIdle(&s, p1));
    UT_ASSERT(!s.e[p1].used && botPoolSetFind(&s, a1, 27500) < 0);
    l.count = 3;
    poolListSet(&l, 2, 8, 27501, 0x50, 0);
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(chg.added[p1] && s.e[p1].used && s.e[p1].addr[3] == 8);
    UT_ASSERT(s.e[p1].port == 27501 && s.e[p1].gen != gen1);
    UT_ASSERT(!s.e[p1].busy && !s.e[p1].refused);

    /* A server that left while busy and comes back before the connection
     * ends keeps its place and is in the pool again. */
    botPoolSetBusy(&s, p3);
    l.count = 1;
    poolListSet(&l, 0, 2, 27500, 0x20, 0);
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(chg.leaving[p3] && chg.freed[p1]);
    l.count = 2;
    poolListSet(&l, 1, 3, 27500, 0x40, 0);
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(botPoolSetFind(&s, a3, 27500) == p3 && s.e[p3].inPool);
    UT_ASSERT(!chg.added[p3]);
    UT_ASSERT(!botPoolSetIdle(&s, p3));
    UT_ASSERT(s.e[p3].used);
    /* Going idle while in the list never gives the place back. */
    botPoolSetBusy(&s, p2);
    UT_ASSERT(!botPoolSetIdle(&s, p2) && s.e[p2].used);

    /* The --servers entry is never freed, in the list or out of it, and a
     * list entry with its address uses its place. */
    l.count = 1;
    poolListSet(&l, 0, 9, 27500, 0x60, BOT_POOL_ENTRY_WANTS);
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(!chg.added[0] && chg.announce[0] && s.e[0].inPool);
    UT_ASSERT(s.e[0].fromList);
    /* The two pool servers are idle and off the list: both places free. */
    UT_ASSERT(chg.freed[p2] && chg.freed[p3]);
    UT_ASSERT(!s.e[p2].used && !s.e[p3].used);
    l.count = 0;
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(s.e[0].used && !s.e[0].inPool && !chg.freed[0]);
    botPoolSetBusy(&s, 0);
    UT_ASSERT(!botPoolSetIdle(&s, 0) && s.e[0].used);

    /* More servers than places: the rest are counted, not added. */
    botPoolSetInit(&s);
    UT_ASSERT(botPoolSetAddListed(&s, listedAddr, 27500) == 0);
    UT_ASSERT(botPoolSetAddListed(&s, listedAddr, 27501) == 1);
    l.count = BOT_POOL_MAX_SERVERS;
    for (i = 0; i < BOT_POOL_MAX_SERVERS; i++) {
        poolListSet(&l, i, (uint8_t)(100 + i), 27500, 0x70, 0);
    }
    botPoolSetApplyList(&s, &l, &chg);
    UT_ASSERT(chg.noRoom == 2);
    for (i = 0; i < BOT_POOL_MAX_SERVERS; i++) UT_ASSERT(s.e[i].used);
    return 0;
}

/* ---- The announce limit -------------------------------------------------- */

static void poolAddrKey(uint8_t key[BOT_POOL_ADDR_KEY_LEN], int n) {
    memset(key, 0, BOT_POOL_ADDR_KEY_LEN);
    key[0] = 4;
    key[1] = 203;
    key[2] = (uint8_t)(n >> 16);
    key[3] = (uint8_t)(n >> 8);
    key[4] = (uint8_t)n;
    key[17] = 0x6b;
    key[18] = 0xd0;
}

int run_bot_pool_announce_limit(void) {
    static BotPoolAnnounceLimit l;
    uint8_t a[BOT_POOL_ADDR_KEY_LEN], b[BOT_POOL_ADDR_KEY_LEN];
    uint8_t k[BOT_POOL_ADDR_KEY_LEN];
    int i, taken;

    botPoolAnnounceLimitInit(&l);
    poolAddrKey(a, 1);
    poolAddrKey(b, 2);
    /* Each address once in each half second, each on its own. */
    UT_ASSERT(botPoolAnnounceLimitTake(&l, a, 100));
    UT_ASSERT(botPoolAnnounceLimitTake(&l, b, 100));
    UT_ASSERT(!botPoolAnnounceLimitTake(&l, a, 110));
    UT_ASSERT(!botPoolAnnounceLimitTake(&l, a, 124));
    UT_ASSERT(!botPoolAnnounceLimitTake(&l, b, 124));
    UT_ASSERT(botPoolAnnounceLimitTake(&l, a, 125));
    UT_ASSERT(botPoolAnnounceLimitTake(&l, b, 126));
    /* The same address on another port is another host. */
    memcpy(k, a, sizeof(k));
    k[18] ^= 1;
    UT_ASSERT(botPoolAnnounceLimitTake(&l, k, 126));

    /* Many addresses that passed no join fill the table: the rest are not
     * answered until places come free. */
    botPoolAnnounceLimitInit(&l);
    taken = 0;
    for (i = 0; i < 1000; i++) {
        poolAddrKey(k, 1000 + i);
        if (botPoolAnnounceLimitTake(&l, k, 500)) taken++;
    }
    UT_ASSERT(taken == BOT_POOL_ANNOUNCE_OTHERS);
    UT_ASSERT(!botPoolAnnounceLimitTake(&l, a, 500));
    UT_ASSERT(botPoolAnnounceLimitTake(&l, a, 500 +
                                       BOT_POOL_ANNOUNCE_GAP_TICKS));

    /* A host that passed a join is answered while the table is full, at
     * its own rate. */
    botPoolAnnounceLimitInit(&l);
    botPoolAnnounceLimitProven(&l, a);
    UT_ASSERT(botPoolAnnounceLimitIsProven(&l, a));
    UT_ASSERT(!botPoolAnnounceLimitIsProven(&l, b));
    for (i = 0; i < 1000; i++) {
        poolAddrKey(k, 1000 + i);
        (void)botPoolAnnounceLimitTake(&l, k, 900);
    }
    UT_ASSERT(!botPoolAnnounceLimitTake(&l, b, 900));
    UT_ASSERT(botPoolAnnounceLimitTake(&l, a, 900));
    UT_ASSERT(!botPoolAnnounceLimitTake(&l, a, 910));
    for (i = 0; i < 1000; i++) {
        poolAddrKey(k, 3000 + i);
        (void)botPoolAnnounceLimitTake(&l, k, 925);
    }
    UT_ASSERT(botPoolAnnounceLimitTake(&l, a, 925));
    /* A proven host's first announce is answered at tick 0 too. */
    botPoolAnnounceLimitProven(&l, b);
    UT_ASSERT(botPoolAnnounceLimitTake(&l, b, 0));

    /* The proven places are bounded: the one proven longest ago goes, and
     * one proven again stays. */
    botPoolAnnounceLimitInit(&l);
    botPoolAnnounceLimitProven(&l, a);
    botPoolAnnounceLimitProven(&l, b);
    for (i = 0; i < BOT_POOL_ANNOUNCE_PROVEN - 2; i++) {
        poolAddrKey(k, 5000 + i);
        botPoolAnnounceLimitProven(&l, k);
    }
    botPoolAnnounceLimitProven(&l, a);        /* a is the newest now */
    poolAddrKey(k, 6000);
    botPoolAnnounceLimitProven(&l, k);        /* b, the oldest, goes */
    UT_ASSERT(botPoolAnnounceLimitIsProven(&l, a));
    UT_ASSERT(!botPoolAnnounceLimitIsProven(&l, b));
    UT_ASSERT(botPoolAnnounceLimitIsProven(&l, k));
    return 0;
}
