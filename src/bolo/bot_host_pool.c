/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot Host pool
 *Filename:      bot_host_pool.c
 *Purpose:
 *  The bot pool of bot_host_pool.h: HMAC-SHA256, the pool
 *  key, the packet codecs, the join proof, the registration
 *  client and the Bot Host's set of servers. No sockets.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bot_host_pool.h"
#include "machine_id.h"   /* machineSha256 */
#include "netpacks.h"     /* PACKET_BOT_POOL_* */

/* ---- Bytes --------------------------------------------------------------- */

static void putU16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint16_t getU16(const uint8_t *p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}

static void putU32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t getU32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void putU64(uint8_t *p, uint64_t v) {
    int i;
    for (i = 7; i >= 0; i--) {
        p[i] = (uint8_t)v;
        v >>= 8;
    }
}

static uint64_t getU64(const uint8_t *p) {
    uint64_t v = 0;
    int i;
    for (i = 0; i < 8; i++) v = (v << 8) | p[i];
    return v;
}

static void putHeader(uint8_t *p, uint8_t op) {
    p[0] = 'W';
    p[1] = 'B';
    p[2] = op;
    p[3] = BOT_POOL_PROTO;
}

/* A writer that stops, and says so, when the buffer is full. */
typedef struct {
    uint8_t *buf;
    size_t   cap;
    size_t   pos;
    bool     bad;
} PoolOut;

static void outBytes(PoolOut *o, const void *p, size_t n) {
    if (o->bad || n > o->cap - o->pos) {
        o->bad = true;
        return;
    }
    if (n > 0) memcpy(o->buf + o->pos, p, n);
    o->pos += n;
}

static void outU8(PoolOut *o, uint8_t v) {
    outBytes(o, &v, 1);
}

static void outU16(PoolOut *o, uint16_t v) {
    uint8_t b[2];
    putU16(b, v);
    outBytes(o, b, 2);
}

static void outU32(PoolOut *o, uint32_t v) {
    uint8_t b[4];
    putU32(b, v);
    outBytes(o, b, 4);
}

static void outU64(PoolOut *o, uint64_t v) {
    uint8_t b[8];
    putU64(b, v);
    outBytes(o, b, 8);
}

/* A length byte and the text; bad when the text is longer than max. */
static void outText(PoolOut *o, const char *text, size_t max) {
    size_t n = strlen(text);
    if (n > max) {
        o->bad = true;
        return;
    }
    outU8(o, (uint8_t)n);
    outBytes(o, text, n);
}

/* A reader that never goes past its end. */
typedef struct {
    const uint8_t *buf;
    size_t         len;
    size_t         pos;
    bool           bad;
} PoolIn;

static const uint8_t *inBytes(PoolIn *in, size_t n) {
    const uint8_t *p;
    if (in->bad || n > in->len - in->pos) {
        in->bad = true;
        return NULL;
    }
    p = in->buf + in->pos;
    in->pos += n;
    return p;
}

static void inCopy(PoolIn *in, uint8_t *out, size_t n) {
    const uint8_t *p = inBytes(in, n);
    if (p != NULL) memcpy(out, p, n);
}

static uint8_t inU8(PoolIn *in) {
    const uint8_t *p = inBytes(in, 1);
    return p != NULL ? p[0] : 0;
}

static uint16_t inU16(PoolIn *in) {
    const uint8_t *p = inBytes(in, 2);
    return p != NULL ? getU16(p) : 0;
}

static uint32_t inU32(PoolIn *in) {
    const uint8_t *p = inBytes(in, 4);
    return p != NULL ? getU32(p) : 0;
}

static uint64_t inU64(PoolIn *in) {
    const uint8_t *p = inBytes(in, 8);
    return p != NULL ? getU64(p) : 0;
}

/* A length byte and that many bytes of text into out (max + 1 bytes). Bad
 * for a length above max or a zero byte in the text. */
static void inText(PoolIn *in, char *out, size_t max) {
    size_t n = inU8(in);
    const uint8_t *p;
    out[0] = '\0';
    if (in->bad) return;
    if (n > max) {
        in->bad = true;
        return;
    }
    p = inBytes(in, n);
    if (p == NULL) return;
    if (memchr(p, 0, n) != NULL) {
        in->bad = true;
        return;
    }
    memcpy(out, p, n);
    out[n] = '\0';
}

/* ---- HMAC-SHA256 and the key ------------------------------------------- */

#define HMAC_BLOCK 64

void botPoolHmac2(const uint8_t *key, size_t keyLen, const uint8_t *a,
                  size_t aLen, const uint8_t *b, size_t bLen,
                  uint8_t out[BOT_POOL_HASH_LEN]) {
    uint8_t k[HMAC_BLOCK];
    uint8_t stack[HMAC_BLOCK + 2048];
    uint8_t outer[HMAC_BLOCK + BOT_POOL_HASH_LEN];
    uint8_t *inner = stack;
    size_t total = HMAC_BLOCK + aLen + bLen;
    size_t i;

    memset(k, 0, sizeof(k));
    if (keyLen > HMAC_BLOCK) {
        machineSha256(key, keyLen, k);
    } else if (keyLen > 0) {
        memcpy(k, key, keyLen);
    }
    if (total > sizeof(stack)) {
        inner = (uint8_t *)malloc(total);
        if (inner == NULL) {
            /* No memory: a value no caller can match by chance. */
            memset(out, 0, BOT_POOL_HASH_LEN);
            SDL_memset(k, 0, sizeof(k));
            return;
        }
    }
    for (i = 0; i < HMAC_BLOCK; i++) inner[i] = (uint8_t)(k[i] ^ 0x36);
    if (aLen > 0) memcpy(inner + HMAC_BLOCK, a, aLen);
    if (bLen > 0) memcpy(inner + HMAC_BLOCK + aLen, b, bLen);
    for (i = 0; i < HMAC_BLOCK; i++) outer[i] = (uint8_t)(k[i] ^ 0x5c);
    machineSha256(inner, total, outer + HMAC_BLOCK);
    machineSha256(outer, sizeof(outer), out);
    /* The key pads do not stay on the stack or the heap. */
    SDL_memset(inner, 0, HMAC_BLOCK);
    SDL_memset(outer, 0, HMAC_BLOCK);
    SDL_memset(k, 0, sizeof(k));
    if (inner != stack) free(inner);
}

void botPoolHmac(const uint8_t *key, size_t keyLen, const uint8_t *msg,
                 size_t msgLen, uint8_t out[BOT_POOL_HASH_LEN]) {
    botPoolHmac2(key, keyLen, msg, msgLen, NULL, 0, out);
}

bool botPoolBytesEqual(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

bool botPoolKeyFromText(const char *text, size_t len, BotPoolKey *out,
                        char *err, size_t errSz) {
    size_t i;
    if (err != NULL && errSz > 0) err[0] = '\0';
    if (text == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    if (len < BOT_POOL_KEY_MIN || len > BOT_POOL_KEY_MAX) {
        if (err != NULL) {
            SDL_snprintf(err, errSz, "the key has %u characters; it must "
                         "have %d to %d", (unsigned)len, BOT_POOL_KEY_MIN,
                         BOT_POOL_KEY_MAX);
        }
        return false;
    }
    for (i = 0; i < len; i++) {
        uint8_t c = (uint8_t)text[i];
        if (c <= 0x20 || c == 0x7f) {
            if (err != NULL) {
                SDL_snprintf(err, errSz, "the key has a space or a control "
                             "character in it");
            }
            return false;
        }
    }
    memcpy(out->bytes, text, len);
    out->len = len;
    return true;
}

bool botPoolKeyLoad(const char *arg, BotPoolKey *out, char *err,
                    size_t errSz) {
    char text[BOT_POOL_KEY_MAX + 64];
    size_t n;
    FILE *f;

    if (err != NULL && errSz > 0) err[0] = '\0';
    if (arg == NULL || out == NULL) return false;
    if (arg[0] != '@') {
        return botPoolKeyFromText(arg, strlen(arg), out, err, errSz);
    }
    f = fopen(arg + 1, "rb");
    if (f == NULL) {
        if (err != NULL) {
            SDL_snprintf(err, errSz, "cannot read the key file \"%s\"",
                         arg + 1);
        }
        return false;
    }
    n = fread(text, 1, sizeof(text), f);
    fclose(f);
    if (n == sizeof(text)) {
        /* Longer than any key with the white space a file may end in. */
        SDL_memset(text, 0, sizeof(text));
        if (err != NULL) {
            SDL_snprintf(err, errSz, "the key file \"%s\" is too long for "
                         "a key of at most %d characters", arg + 1,
                         BOT_POOL_KEY_MAX);
        }
        return false;
    }
    while (n > 0 && (text[n - 1] == '\r' || text[n - 1] == '\n' ||
                     text[n - 1] == ' ' || text[n - 1] == '\t')) {
        n--;
    }
    {
        bool ok = botPoolKeyFromText(text, n, out, err, errSz);
        SDL_memset(text, 0, sizeof(text));
        return ok;
    }
}

bool botPoolParseHostPort(const char *arg, uint16_t defPort, char *host,
                          size_t hostSz, uint16_t *port) {
    const char *colon;
    size_t hostLen;

    if (arg == NULL || host == NULL || port == NULL || hostSz == 0) {
        return false;
    }
    host[0] = '\0';
    *port = defPort;
    colon = strrchr(arg, ':');
    /* More than one colon and no brackets: an IPv6 address with no port. */
    if (colon != NULL && strchr(arg, ':') != colon && arg[0] != '[') {
        colon = NULL;
    }
    hostLen = colon != NULL ? (size_t)(colon - arg) : strlen(arg);
    if (arg[0] == '[') {
        /* "[address]" or "[address]:port". */
        const char *close = strchr(arg, ']');
        if (close == NULL) return false;
        if (close[1] == '\0') {
            colon = NULL;
        } else if (close[1] != ':' || colon != close + 1) {
            return false;
        }
        arg++;
        hostLen = (size_t)(close - arg);
    }
    if (hostLen == 0 || hostLen >= hostSz) return false;
    memcpy(host, arg, hostLen);
    host[hostLen] = '\0';
    if (colon != NULL) {
        const char *p = colon + 1;
        unsigned long v = 0;
        if (*p == '\0') return false;
        for (; *p != '\0'; p++) {
            if (*p < '0' || *p > '9') return false;
            v = v * 10 + (unsigned long)(*p - '0');
            if (v > 65535) return false;
        }
        if (v == 0) return false;
        *port = (uint16_t)v;
    }
    return true;
}

bool botPoolRegionOk(const char *text) {
    size_t i, n;
    if (text == NULL) return false;
    n = strlen(text);
    if (n > BOT_POOL_REGION_LEN) return false;
    for (i = 0; i < n; i++) {
        if ((uint8_t)text[i] <= 0x20 || (uint8_t)text[i] > 0x7e) return false;
    }
    return true;
}

bool botPoolParseKeyId(const char *text, uint8_t *out) {
    unsigned v = 0;
    const char *p;
    if (text == NULL || text[0] == '\0' || out == NULL) return false;
    for (p = text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') return false;
        v = v * 10 + (unsigned)(*p - '0');
        if (v > 255) return false;
    }
    if (v == 0) return false;
    *out = (uint8_t)v;
    return true;
}

bool botPoolServerOptsCheck(const char *poolArg, const char *keyArg,
                            const char *keyIdArg, const char *regionArg,
                            bool trackerUse, const char *trackerHost,
                            uint16_t trackerPort, BotPoolServerOpts *out,
                            char *err, size_t errSz) {
    char why[160];
    if (out == NULL || err == NULL || errSz == 0) return false;
    memset(out, 0, sizeof(*out));
    err[0] = '\0';
    out->keyId = 1;
    if (keyArg == NULL) {
        if (poolArg != NULL || keyIdArg != NULL || regionArg != NULL) {
            SDL_snprintf(err, errSz, "%s needs -botpoolkey <key|@file>",
                         poolArg != NULL ? "-botpool"
                         : keyIdArg != NULL ? "-botpoolkeyid"
                                            : "-botpoolregion");
            return false;
        }
        return true;
    }
    if (!botPoolKeyLoad(keyArg, &out->key, why, sizeof(why))) {
        SDL_snprintf(err, errSz, "-botpoolkey: %s", why);
        return false;
    }
    if (poolArg != NULL) {
        if (!botPoolParseHostPort(poolArg, BOT_POOL_DEFAULT_PORT, out->host,
                                  sizeof(out->host), &out->port)) {
            SDL_snprintf(err, errSz, "-botpool \"%s\" is not host[:port]",
                         poolArg);
            return false;
        }
    } else if (trackerUse && trackerHost != NULL && trackerHost[0] != '\0' &&
               strlen(trackerHost) < sizeof(out->host)) {
        SDL_strlcpy(out->host, trackerHost, sizeof(out->host));
        out->port = trackerPort != 0 ? trackerPort : BOT_POOL_DEFAULT_PORT;
    } else {
        SDL_snprintf(err, errSz, "-botpoolkey with -notracker needs "
                     "-botpool <host[:port]>: there is no tracker address "
                     "to use");
        return false;
    }
    if (keyIdArg != NULL && !botPoolParseKeyId(keyIdArg, &out->keyId)) {
        SDL_snprintf(err, errSz, "-botpoolkeyid \"%s\" is not a number from "
                     "1 to 255", keyIdArg);
        return false;
    }
    if (regionArg != NULL) {
        if (!botPoolRegionOk(regionArg)) {
            SDL_snprintf(err, errSz, "-botpoolregion \"%s\" must be at most "
                         "%d letters or digits with no space", regionArg,
                         BOT_POOL_REGION_LEN);
            return false;
        }
        SDL_strlcpy(out->region, regionArg, sizeof(out->region));
    }
    out->on = true;
    return true;
}

/* The length of the UTF-8 character that starts at p (n bytes left), or 0
 * when the bytes there are not one: a stray continuation byte, a cut or
 * overlong form, a surrogate, or a value past U+10FFFF. */
static size_t utf8CharLen(const uint8_t *p, size_t n) {
    size_t need, i;
    uint32_t cp, min;
    if (n == 0) return 0;
    if (p[0] < 0x80) return 1;
    if (p[0] >= 0xc2 && p[0] <= 0xdf) {
        need = 2; cp = p[0] & 0x1fu; min = 0x80u;
    } else if (p[0] >= 0xe0 && p[0] <= 0xef) {
        need = 3; cp = p[0] & 0x0fu; min = 0x800u;
    } else if (p[0] >= 0xf0 && p[0] <= 0xf4) {
        need = 4; cp = p[0] & 0x07u; min = 0x10000u;
    } else {
        return 0;
    }
    if (n < need) return 0;
    for (i = 1; i < need; i++) {
        if ((p[i] & 0xc0u) != 0x80u) return 0;
        cp = (cp << 6) | (p[i] & 0x3fu);
    }
    if (cp < min || cp > 0x10ffffu || (cp >= 0xd800u && cp <= 0xdfffu)) {
        return 0;
    }
    return need;
}

void botPoolCleanText(const char *text, char *out, size_t max) {
    const uint8_t *p = (const uint8_t *)text;
    size_t n, pos = 0, len = 0;
    if (out == NULL) return;
    out[0] = '\0';
    if (text == NULL) return;
    n = strlen(text);
    while (pos < n) {
        size_t cl = utf8CharLen(p + pos, n - pos);
        if (cl == 0 || (cl == 1 && (p[pos] < 0x20 || p[pos] == 0x7f))) {
            pos++;   /* one bad byte is dropped */
            continue;
        }
        if (len + cl > max) break;
        memcpy(out + len, p + pos, cl);
        len += cl;
        pos += cl;
    }
    out[len] = '\0';
}

/* ---- The packets ------------------------------------------------------- */

bool botPoolIsPacket(const uint8_t *buf, size_t len, uint8_t *op) {
    if (buf == NULL || len < BOT_POOL_HEADER_LEN) return false;
    if (buf[0] != 'W' || buf[1] != 'B') return false;
    if (buf[2] < PACKET_BOT_POOL_HELLO || buf[2] > PACKET_BOT_POOL_ERROR) {
        return false;
    }
    if (buf[3] != BOT_POOL_PROTO) return false;
    if (op != NULL) *op = buf[2];
    return true;
}

static bool headerIs(const uint8_t *buf, size_t len, uint8_t op) {
    uint8_t got;
    return botPoolIsPacket(buf, len, &got) && got == op;
}

int botPoolHelloEncode(const BotPoolHello *h, uint8_t *buf, size_t cap) {
    if (h == NULL || buf == NULL || cap < BOT_POOL_HELLO_LEN) return -1;
    memset(buf, 0, BOT_POOL_HELLO_LEN);
    putHeader(buf, PACKET_BOT_POOL_HELLO);
    buf[4] = h->role;
    buf[5] = h->keyId;
    memcpy(buf + 6, h->clientNonce, BOT_POOL_NONCE_LEN);
    return BOT_POOL_HELLO_LEN;
}

bool botPoolHelloDecode(const uint8_t *buf, size_t len, BotPoolHello *out) {
    if (out == NULL || len < BOT_POOL_HELLO_LEN ||
        len > BOT_POOL_MAX_PACKET ||
        !headerIs(buf, len, PACKET_BOT_POOL_HELLO)) {
        return false;
    }
    out->role = buf[4];
    out->keyId = buf[5];
    memcpy(out->clientNonce, buf + 6, BOT_POOL_NONCE_LEN);
    return true;
}

int botPoolChallengeEncode(const BotPoolChallenge *c, uint8_t *buf,
                           size_t cap) {
    if (c == NULL || buf == NULL || cap < BOT_POOL_CHALLENGE_LEN) return -1;
    putHeader(buf, PACKET_BOT_POOL_CHALLENGE);
    memcpy(buf + 4, c->clientNonce, BOT_POOL_NONCE_LEN);
    memcpy(buf + 12, c->trackerNonce, BOT_POOL_TRACKER_NONCE_LEN);
    return BOT_POOL_CHALLENGE_LEN;
}

bool botPoolChallengeDecode(const uint8_t *buf, size_t len,
                            BotPoolChallenge *out) {
    if (out == NULL || len != BOT_POOL_CHALLENGE_LEN ||
        !headerIs(buf, len, PACKET_BOT_POOL_CHALLENGE)) {
        return false;
    }
    memcpy(out->clientNonce, buf + 4, BOT_POOL_NONCE_LEN);
    memcpy(out->trackerNonce, buf + 12, BOT_POOL_TRACKER_NONCE_LEN);
    return true;
}

int botPoolRegisterEncode(const BotPoolRegister *r, const BotPoolKey *key,
                          uint8_t *buf, size_t cap) {
    uint8_t mac[BOT_POOL_HASH_LEN];
    size_t n;
    if (r == NULL || key == NULL || buf == NULL ||
        r->bodyLen > BOT_POOL_MAX_BODY) {
        return -1;
    }
    n = (size_t)BOT_POOL_REGISTER_FIXED + r->bodyLen;
    if (cap < n) return -1;
    putHeader(buf, PACKET_BOT_POOL_REGISTER);
    buf[4] = r->role;
    buf[5] = r->keyId;
    memcpy(buf + 6, r->clientNonce, BOT_POOL_NONCE_LEN);
    memcpy(buf + 14, r->trackerNonce, BOT_POOL_TRACKER_NONCE_LEN);
    putU16(buf + 30, r->bodyLen);
    memcpy(buf + 32, r->body, r->bodyLen);
    botPoolHmac(key->bytes, key->len, buf, 32u + r->bodyLen, mac);
    memcpy(buf + 32 + r->bodyLen, mac, BOT_POOL_MAC_LEN);
    return (int)n;
}

bool botPoolRegisterDecode(const uint8_t *buf, size_t len,
                           const BotPoolKey *key, BotPoolRegister *out) {
    uint8_t mac[BOT_POOL_HASH_LEN];
    uint16_t bodyLen;
    if (out == NULL || key == NULL || len < BOT_POOL_REGISTER_FIXED ||
        len > BOT_POOL_MAX_PACKET ||
        !headerIs(buf, len, PACKET_BOT_POOL_REGISTER)) {
        return false;
    }
    bodyLen = getU16(buf + 30);
    if (len != (size_t)BOT_POOL_REGISTER_FIXED + bodyLen) return false;
    botPoolHmac(key->bytes, key->len, buf, 32u + bodyLen, mac);
    if (!botPoolBytesEqual(mac, buf + 32 + bodyLen, BOT_POOL_MAC_LEN)) {
        return false;
    }
    out->role = buf[4];
    out->keyId = buf[5];
    memcpy(out->clientNonce, buf + 6, BOT_POOL_NONCE_LEN);
    memcpy(out->trackerNonce, buf + 14, BOT_POOL_TRACKER_NONCE_LEN);
    out->bodyLen = bodyLen;
    memcpy(out->body, buf + 32, bodyLen);
    return true;
}

int botPoolHostDetailsEncode(const BotPoolHostDetails *d, uint8_t *buf,
                             size_t cap) {
    PoolOut o = { buf, cap, 0, false };
    int b;
    if (d == NULL || buf == NULL ||
        d->brainCount > BOT_POOL_MAX_HOST_BRAINS) {
        return -1;
    }
    outBytes(&o, d->instanceId, BOT_POOL_ID_LEN);
    outBytes(&o, d->build, 3);
    outU8(&o, d->linkProto);
    outU16(&o, d->listenPort);
    outU8(&o, d->slots);
    outU8(&o, d->slotsMax);
    outU8(&o, d->cpuReserve);
    outU8(&o, d->flags);
    outText(&o, d->region, BOT_POOL_REGION_LEN);
    outText(&o, d->name, BOT_POOL_NAME_LEN);
    outU8(&o, d->brainCount);
    for (b = 0; b < d->brainCount; b++) {
        outText(&o, d->brains[b].name, BOT_POOL_BRAIN_LEN);
        outU64(&o, d->brains[b].version);
        outU8(&o, d->brains[b].flags);
    }
    return o.bad ? -1 : (int)o.pos;
}

bool botPoolHostDetailsDecode(const uint8_t *buf, size_t len,
                              BotPoolHostDetails *out) {
    PoolIn in = { buf, len, 0, false };
    int b;
    if (buf == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    inCopy(&in, out->instanceId, BOT_POOL_ID_LEN);
    inCopy(&in, out->build, 3);
    out->linkProto = inU8(&in);
    out->listenPort = inU16(&in);
    out->slots = inU8(&in);
    out->slotsMax = inU8(&in);
    out->cpuReserve = inU8(&in);
    out->flags = inU8(&in);
    inText(&in, out->region, BOT_POOL_REGION_LEN);
    inText(&in, out->name, BOT_POOL_NAME_LEN);
    out->brainCount = inU8(&in);
    if (in.bad || out->brainCount > BOT_POOL_MAX_HOST_BRAINS) return false;
    for (b = 0; b < out->brainCount; b++) {
        inText(&in, out->brains[b].name, BOT_POOL_BRAIN_LEN);
        out->brains[b].version = inU64(&in);
        out->brains[b].flags = inU8(&in);
    }
    /* Bytes after the last field are a later version's: passed by. */
    return !in.bad;
}

int botPoolServerDetailsEncode(const BotPoolServerDetails *d, uint8_t *buf,
                               size_t cap) {
    PoolOut o = { buf, cap, 0, false };
    if (d == NULL || buf == NULL) return -1;
    outBytes(&o, d->instanceId, BOT_POOL_ID_LEN);
    outBytes(&o, d->build, 3);
    outU8(&o, d->linkProto);
    outU16(&o, d->gamePort);
    outU8(&o, d->advFamily);
    outBytes(&o, d->advAddr, 4);
    outBytes(&o, d->startId, BOT_POOL_ID_LEN);
    outU8(&o, d->flags);
    outText(&o, d->region, BOT_POOL_REGION_LEN);
    outText(&o, d->name, BOT_POOL_NAME_LEN);
    return o.bad ? -1 : (int)o.pos;
}

bool botPoolServerDetailsDecode(const uint8_t *buf, size_t len,
                                BotPoolServerDetails *out) {
    PoolIn in = { buf, len, 0, false };
    if (buf == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    inCopy(&in, out->instanceId, BOT_POOL_ID_LEN);
    inCopy(&in, out->build, 3);
    out->linkProto = inU8(&in);
    out->gamePort = inU16(&in);
    out->advFamily = inU8(&in);
    inCopy(&in, out->advAddr, 4);
    inCopy(&in, out->startId, BOT_POOL_ID_LEN);
    out->flags = inU8(&in);
    inText(&in, out->region, BOT_POOL_REGION_LEN);
    inText(&in, out->name, BOT_POOL_NAME_LEN);
    if (in.bad) return false;
    return out->advFamily == 0 || out->advFamily == BOT_POOL_FAMILY_V4;
}

/* The MAC of a REGISTERED: bytes 0 to 30, then the tracker nonce. */
static void registeredMac(const uint8_t *buf, const BotPoolKey *key,
                          const uint8_t *trackerNonce,
                          uint8_t mac[BOT_POOL_HASH_LEN]) {
    botPoolHmac2(key->bytes, key->len, buf, 31, trackerNonce,
                 BOT_POOL_TRACKER_NONCE_LEN, mac);
}

int botPoolRegisteredEncode(const BotPoolRegistered *r, const BotPoolKey *key,
                            const uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN],
                            uint8_t *buf, size_t cap) {
    uint8_t mac[BOT_POOL_HASH_LEN];
    if (r == NULL || key == NULL || trackerNonce == NULL || buf == NULL ||
        cap < BOT_POOL_REGISTERED_LEN) {
        return -1;
    }
    putHeader(buf, PACKET_BOT_POOL_REGISTERED);
    memcpy(buf + 4, r->clientNonce, BOT_POOL_NONCE_LEN);
    putU64(buf + 12, r->sessionId);
    putU16(buf + 20, r->updateSecs);
    putU16(buf + 22, r->timeoutSecs);
    buf[24] = r->family;
    memcpy(buf + 25, r->addr, 4);
    putU16(buf + 29, r->port);
    registeredMac(buf, key, trackerNonce, mac);
    memcpy(buf + 31, mac, BOT_POOL_MAC_LEN);
    return BOT_POOL_REGISTERED_LEN;
}

bool botPoolRegisteredDecode(const uint8_t *buf, size_t len,
                             const BotPoolKey *key,
                             const uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN],
                             BotPoolRegistered *out) {
    uint8_t mac[BOT_POOL_HASH_LEN];
    if (out == NULL || key == NULL || trackerNonce == NULL ||
        len != BOT_POOL_REGISTERED_LEN ||
        !headerIs(buf, len, PACKET_BOT_POOL_REGISTERED)) {
        return false;
    }
    registeredMac(buf, key, trackerNonce, mac);
    if (!botPoolBytesEqual(mac, buf + 31, BOT_POOL_MAC_LEN)) return false;
    memcpy(out->clientNonce, buf + 4, BOT_POOL_NONCE_LEN);
    out->sessionId = getU64(buf + 12);
    out->updateSecs = getU16(buf + 20);
    out->timeoutSecs = getU16(buf + 22);
    out->family = buf[24];
    memcpy(out->addr, buf + 25, 4);
    out->port = getU16(buf + 29);
    return out->sessionId != 0;
}

void botPoolSessionKey(const BotPoolKey *key,
                       const uint8_t clientNonce[BOT_POOL_NONCE_LEN],
                       const uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN],
                       uint8_t out[BOT_POOL_HASH_LEN]) {
    uint8_t msg[4 + BOT_POOL_NONCE_LEN + BOT_POOL_TRACKER_NONCE_LEN];
    memcpy(msg, "WBPS", 4);
    memcpy(msg + 4, clientNonce, BOT_POOL_NONCE_LEN);
    memcpy(msg + 4 + BOT_POOL_NONCE_LEN, trackerNonce,
           BOT_POOL_TRACKER_NONCE_LEN);
    botPoolHmac(key->bytes, key->len, msg, sizeof(msg), out);
}

static bool sessionOp(uint8_t op) {
    return op == PACKET_BOT_POOL_UPDATE || op == PACKET_BOT_POOL_UPDATE_ACK ||
           op == PACKET_BOT_POOL_SERVERS || op == PACKET_BOT_POOL_BYE;
}

int botPoolSessionEncode(uint8_t op, uint64_t sessionId, uint32_t seq,
                         const uint8_t *body, size_t bodyLen,
                         const uint8_t sessionKey[BOT_POOL_HASH_LEN],
                         uint8_t *buf, size_t cap) {
    uint8_t mac[BOT_POOL_HASH_LEN];
    size_t n = (size_t)BOT_POOL_SESSION_FIXED + bodyLen;
    if (buf == NULL || sessionKey == NULL || !sessionOp(op) ||
        (body == NULL && bodyLen > 0) ||
        bodyLen > BOT_POOL_MAX_PACKET - BOT_POOL_SESSION_FIXED || cap < n) {
        return -1;
    }
    putHeader(buf, op);
    putU64(buf + 4, sessionId);
    putU32(buf + 12, seq);
    putU16(buf + 16, (uint16_t)bodyLen);
    if (bodyLen > 0) memcpy(buf + 18, body, bodyLen);
    botPoolHmac(sessionKey, BOT_POOL_HASH_LEN, buf, 18 + bodyLen, mac);
    memcpy(buf + 18 + bodyLen, mac, BOT_POOL_MAC_LEN);
    return (int)n;
}

bool botPoolSessionDecode(const uint8_t *buf, size_t len,
                          BotPoolSession *out) {
    uint8_t op;
    uint16_t bodyLen;
    if (out == NULL || len < BOT_POOL_SESSION_FIXED ||
        len > BOT_POOL_MAX_PACKET || !botPoolIsPacket(buf, len, &op) ||
        !sessionOp(op)) {
        return false;
    }
    bodyLen = getU16(buf + 16);
    if (len != (size_t)BOT_POOL_SESSION_FIXED + bodyLen) return false;
    out->op = op;
    out->sessionId = getU64(buf + 4);
    out->seq = getU32(buf + 12);
    out->bodyLen = bodyLen;
    out->body = buf + 18;
    return true;
}

bool botPoolSessionMacOk(const uint8_t *buf, size_t len,
                         const uint8_t sessionKey[BOT_POOL_HASH_LEN]) {
    uint8_t mac[BOT_POOL_HASH_LEN];
    if (buf == NULL || sessionKey == NULL || len < BOT_POOL_SESSION_FIXED ||
        len > BOT_POOL_MAX_PACKET) {
        return false;
    }
    botPoolHmac(sessionKey, BOT_POOL_HASH_LEN, buf, len - BOT_POOL_MAC_LEN,
                mac);
    return botPoolBytesEqual(mac, buf + len - BOT_POOL_MAC_LEN,
                             BOT_POOL_MAC_LEN);
}

int botPoolHostUpdateEncode(const BotPoolHostUpdate *u, uint8_t *buf,
                            size_t cap) {
    PoolOut o = { buf, cap, 0, false };
    int r;
    if (u == NULL || buf == NULL || u->rowCount > BOT_POOL_MAX_ROWS) {
        return -1;
    }
    outU8(&o, u->freeSlots);
    outU8(&o, u->slotsInUse);
    outU8(&o, u->freeCpu);
    outU32(&o, u->listVersion);
    outU8(&o, u->rowCount);
    for (r = 0; r < u->rowCount; r++) {
        const BotPoolHostRow *row = &u->rows[r];
        outU8(&o, row->family);
        outBytes(&o, row->addr, 4);
        outU16(&o, row->port);
        outU8(&o, row->state);
        outU8(&o, row->seats);
        outU16(&o, row->pingMs);
    }
    return o.bad ? -1 : (int)o.pos;
}

bool botPoolHostUpdateDecode(const uint8_t *buf, size_t len,
                             BotPoolHostUpdate *out) {
    PoolIn in = { buf, len, 0, false };
    int r;
    if (buf == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    out->freeSlots = inU8(&in);
    out->slotsInUse = inU8(&in);
    out->freeCpu = inU8(&in);
    out->listVersion = inU32(&in);
    out->rowCount = inU8(&in);
    if (in.bad || out->rowCount > BOT_POOL_MAX_ROWS) return false;
    for (r = 0; r < out->rowCount; r++) {
        BotPoolHostRow *row = &out->rows[r];
        row->family = inU8(&in);
        inCopy(&in, row->addr, 4);
        row->port = inU16(&in);
        row->state = inU8(&in);
        row->seats = inU8(&in);
        row->pingMs = inU16(&in);
    }
    return !in.bad;
}

int botPoolServerUpdateEncode(const BotPoolServerUpdate *u, uint8_t *buf,
                              size_t cap) {
    PoolOut o = { buf, cap, 0, false };
    int b;
    if (u == NULL || buf == NULL ||
        u->brainCount > BOT_POOL_MAX_SERVER_BRAINS) {
        return -1;
    }
    outU8(&o, u->state);
    outU8(&o, u->humans);
    outU8(&o, u->bots);
    outU8(&o, u->botsServer);
    outU8(&o, u->botsPool);
    outU8(&o, u->botsPlayers);
    outU8(&o, u->botsHeld);
    outU8(&o, u->ownSlots);
    outU8(&o, u->wantsHosts ? 1 : 0);
    outU8(&o, u->brainCount);
    for (b = 0; b < u->brainCount; b++) {
        outText(&o, u->brains[b].name, BOT_POOL_BRAIN_LEN);
        outU64(&o, u->brains[b].version);
    }
    return o.bad ? -1 : (int)o.pos;
}

bool botPoolServerUpdateDecode(const uint8_t *buf, size_t len,
                               BotPoolServerUpdate *out) {
    PoolIn in = { buf, len, 0, false };
    int b;
    if (buf == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    out->state = inU8(&in);
    out->humans = inU8(&in);
    out->bots = inU8(&in);
    out->botsServer = inU8(&in);
    out->botsPool = inU8(&in);
    out->botsPlayers = inU8(&in);
    out->botsHeld = inU8(&in);
    out->ownSlots = inU8(&in);
    out->wantsHosts = inU8(&in) != 0;
    out->brainCount = inU8(&in);
    if (in.bad || out->brainCount > BOT_POOL_MAX_SERVER_BRAINS) return false;
    for (b = 0; b < out->brainCount; b++) {
        inText(&in, out->brains[b].name, BOT_POOL_BRAIN_LEN);
        out->brains[b].version = inU64(&in);
    }
    return !in.bad;
}

int botPoolUpdateAckEncode(const BotPoolUpdateAck *a, uint8_t *buf,
                           size_t cap) {
    PoolOut o = { buf, cap, 0, false };
    if (a == NULL || buf == NULL) return -1;
    outU32(&o, a->listVersion);
    outU8(&o, a->hosts);
    outU8(&o, a->servers);
    outU16(&o, a->freeSlots);
    return o.bad ? -1 : (int)o.pos;
}

bool botPoolUpdateAckDecode(const uint8_t *buf, size_t len,
                            BotPoolUpdateAck *out) {
    PoolIn in = { buf, len, 0, false };
    if (buf == NULL || out == NULL) return false;
    out->listVersion = inU32(&in);
    out->hosts = inU8(&in);
    out->servers = inU8(&in);
    out->freeSlots = inU16(&in);
    return !in.bad;
}

int botPoolServerListEncode(const BotPoolServerList *l, uint8_t *buf,
                            size_t cap) {
    PoolOut o = { buf, cap, 0, false };
    int i;
    if (l == NULL || buf == NULL || l->count > BOT_POOL_MAX_SERVERS) {
        return -1;
    }
    outU32(&o, l->version);
    outU8(&o, l->count);
    for (i = 0; i < l->count; i++) {
        const BotPoolServerEntry *e = &l->e[i];
        uint8_t region[BOT_POOL_REGION_LEN];
        size_t n = strlen(e->region);
        if (n > BOT_POOL_REGION_LEN) return -1;
        memset(region, 0, sizeof(region));
        memcpy(region, e->region, n);
        outU8(&o, e->family);
        outBytes(&o, e->addr, 4);
        outU16(&o, e->port);
        outBytes(&o, e->startId, BOT_POOL_ID_LEN);
        outU8(&o, e->flags);
        outBytes(&o, region, sizeof(region));
    }
    return o.bad ? -1 : (int)o.pos;
}

bool botPoolServerListDecode(const uint8_t *buf, size_t len,
                             BotPoolServerList *out) {
    PoolIn in = { buf, len, 0, false };
    int i;
    if (buf == NULL || out == NULL) return false;
    memset(out, 0, sizeof(*out));
    out->version = inU32(&in);
    out->count = inU8(&in);
    if (in.bad || out->count > BOT_POOL_MAX_SERVERS) return false;
    for (i = 0; i < out->count; i++) {
        BotPoolServerEntry *e = &out->e[i];
        e->family = inU8(&in);
        inCopy(&in, e->addr, 4);
        e->port = inU16(&in);
        inCopy(&in, e->startId, BOT_POOL_ID_LEN);
        e->flags = inU8(&in);
        inCopy(&in, (uint8_t *)e->region, BOT_POOL_REGION_LEN);
        e->region[BOT_POOL_REGION_LEN] = '\0';
    }
    return !in.bad;
}

int botPoolErrorEncode(const BotPoolError *e, uint8_t *buf, size_t cap) {
    if (e == NULL || buf == NULL || cap < BOT_POOL_ERROR_LEN) return -1;
    putHeader(buf, PACKET_BOT_POOL_ERROR);
    memcpy(buf + 4, e->id, 8);
    buf[12] = e->code;
    buf[13] = e->highest;
    return BOT_POOL_ERROR_LEN;
}

bool botPoolErrorDecode(const uint8_t *buf, size_t len, BotPoolError *out) {
    if (out == NULL || len != BOT_POOL_ERROR_LEN || buf == NULL ||
        buf[0] != 'W' || buf[1] != 'B' || buf[2] != PACKET_BOT_POOL_ERROR) {
        /* The version byte is not checked: "version not known" comes from
         * a tracker that may speak another one. */
        return false;
    }
    memcpy(out->id, buf + 4, 8);
    out->code = buf[12];
    out->highest = buf[13];
    return true;
}

/* ---- The join proof ----------------------------------------------------- */

void botPoolJoinProof(const BotPoolKey *key,
                      const uint8_t cookie[BOT_POOL_JOIN_COOKIE_LEN],
                      const uint8_t tail[BOT_POOL_JOIN_TAIL_LEN],
                      uint8_t out[BOT_POOL_JOIN_PROOF_LEN]) {
    static const char hex[] = "0123456789abcdef";
    uint8_t msg[4 + BOT_POOL_JOIN_COOKIE_LEN + BOT_POOL_JOIN_TAIL_LEN];
    uint8_t mac[BOT_POOL_HASH_LEN];
    int i;
    memcpy(msg, "WBPJ", 4);
    memcpy(msg + 4, cookie, BOT_POOL_JOIN_COOKIE_LEN);
    memcpy(msg + 4 + BOT_POOL_JOIN_COOKIE_LEN, tail, BOT_POOL_JOIN_TAIL_LEN);
    botPoolHmac(key->bytes, key->len, msg, sizeof(msg), mac);
    for (i = 0; i < BOT_POOL_HASH_LEN; i++) {
        out[2 * i] = (uint8_t)hex[mac[i] >> 4];
        out[2 * i + 1] = (uint8_t)hex[mac[i] & 0x0f];
    }
}

BotPoolJoinVerdict botPoolJoinVerdict(const BotPoolJoinRule *rule,
                                      const uint8_t *cookie,
                                      const uint8_t keyField[BOT_POOL_JOIN_PROOF_LEN],
                                      const uint8_t *tail) {
    if (rule == NULL || keyField == NULL || !rule->enabled) {
        return BOT_POOL_JOIN_NO_HOSTS;
    }
    if (rule->poolKey != NULL && cookie != NULL && tail != NULL) {
        uint8_t want[BOT_POOL_JOIN_PROOF_LEN];
        botPoolJoinProof(rule->poolKey, cookie, tail, want);
        if (botPoolBytesEqual(keyField, want, sizeof(want))) {
            return BOT_POOL_JOIN_POOL;
        }
    }
    if (!rule->haveKey && !rule->haveList) {
        /* Only the pool lets a host in here, and its proof was wrong. */
        return rule->poolKey != NULL ? BOT_POOL_JOIN_WRONG_KEY
                                     : BOT_POOL_JOIN_NO_HOSTS;
    }
    if (rule->haveList && !rule->listed) return BOT_POOL_JOIN_UNLISTED;
    if (rule->haveKey &&
        !botPoolBytesEqual(keyField, rule->key, BOT_POOL_JOIN_PROOF_LEN)) {
        return BOT_POOL_JOIN_WRONG_KEY;
    }
    return BOT_POOL_JOIN_PLAIN;
}

/* ---- Announces from any address ---------------------------------------- */

void botPoolAnnounceLimitInit(BotPoolAnnounceLimit *l) {
    if (l != NULL) memset(l, 0, sizeof(*l));
}

void botPoolAnnounceLimitProven(BotPoolAnnounceLimit *l,
                                const uint8_t key[BOT_POOL_ADDR_KEY_LEN]) {
    int i, pick = 0;
    if (l == NULL || key == NULL) return;
    l->provenSeq++;
    for (i = 0; i < BOT_POOL_ANNOUNCE_PROVEN; i++) {
        BotPoolAnnounceSlot *s = &l->proven[i];
        if (s->used && memcmp(s->key, key, BOT_POOL_ADDR_KEY_LEN) == 0) {
            s->provenSeq = l->provenSeq;
            return;
        }
    }
    for (i = 0; i < BOT_POOL_ANNOUNCE_PROVEN; i++) {
        const BotPoolAnnounceSlot *s = &l->proven[i];
        if (!s->used) {
            pick = i;
            break;
        }
        /* The one proven longest ago goes. */
        if ((int32_t)(s->provenSeq - l->proven[pick].provenSeq) < 0) pick = i;
    }
    memset(&l->proven[pick], 0, sizeof(l->proven[pick]));
    memcpy(l->proven[pick].key, key, BOT_POOL_ADDR_KEY_LEN);
    l->proven[pick].used = true;
    l->proven[pick].provenSeq = l->provenSeq;
}

bool botPoolAnnounceLimitIsProven(const BotPoolAnnounceLimit *l,
                                  const uint8_t key[BOT_POOL_ADDR_KEY_LEN]) {
    int i;
    if (l == NULL || key == NULL) return false;
    for (i = 0; i < BOT_POOL_ANNOUNCE_PROVEN; i++) {
        if (l->proven[i].used &&
            memcmp(l->proven[i].key, key, BOT_POOL_ADDR_KEY_LEN) == 0) {
            return true;
        }
    }
    return false;
}

bool botPoolAnnounceLimitTake(BotPoolAnnounceLimit *l,
                              const uint8_t key[BOT_POOL_ADDR_KEY_LEN],
                              uint32_t now) {
    int i, freeIdx = -1;
    if (l == NULL || key == NULL) return false;
    for (i = 0; i < BOT_POOL_ANNOUNCE_PROVEN; i++) {
        BotPoolAnnounceSlot *s = &l->proven[i];
        if (!s->used || memcmp(s->key, key, BOT_POOL_ADDR_KEY_LEN) != 0) {
            continue;
        }
        if (s->answered && now - s->tick < BOT_POOL_ANNOUNCE_GAP_TICKS) {
            return false;
        }
        s->answered = true;
        s->tick = now;
        return true;
    }
    for (i = 0; i < BOT_POOL_ANNOUNCE_OTHERS; i++) {
        BotPoolAnnounceSlot *s = &l->others[i];
        if (s->used && now - s->tick >= BOT_POOL_ANNOUNCE_GAP_TICKS) {
            s->used = false;
        }
        if (s->used && memcmp(s->key, key, BOT_POOL_ADDR_KEY_LEN) == 0) {
            return false;
        }
        if (!s->used && freeIdx < 0) freeIdx = i;
    }
    if (freeIdx < 0) return false;
    memcpy(l->others[freeIdx].key, key, BOT_POOL_ADDR_KEY_LEN);
    l->others[freeIdx].tick = now;
    l->others[freeIdx].used = true;
    return true;
}

/* ---- The registration client ------------------------------------------- */

const char *botPoolErrorText(uint8_t code) {
    switch (code) {
        case BOT_POOL_ERR_VERSION: return "it does not know this pool "
                                          "protocol version";
        case BOT_POOL_ERR_KEY_ID:  return "it does not know this key id";
        case BOT_POOL_ERR_SESSION: return "it does not know this session";
        case BOT_POOL_ERR_FULL:    return "the pool is full";
        case BOT_POOL_ERR_REFUSED: return "it refuses this address";
        case BOT_POOL_ERR_NO_POOL: return "it has no bot pool";
        default:                   return "an error this program does not "
                                          "know";
    }
}

void botPoolClientInit(BotPoolClient *c, uint8_t role, uint8_t keyId,
                       const BotPoolKey *key, BotPoolRandomFn random,
                       void *randomCtx) {
    if (c == NULL) return;
    memset(c, 0, sizeof(*c));
    c->role = role;
    c->keyId = keyId;
    if (key != NULL) c->key = *key;
    c->random = random;
    c->randomCtx = randomCtx;
    c->reg = BOT_POOL_REG_WAIT;
    c->waitUntilMs = 0;
    c->updateMs = BOT_POOL_UPDATE_SECS_DEFAULT * 1000u;
}

/* A new registration: a new client nonce, and its HELLO at once. */
static void clientStartHello(BotPoolClient *c) {
    if (c->random != NULL) {
        c->random(c->randomCtx, c->clientNonce, BOT_POOL_NONCE_LEN);
    }
    c->reg = BOT_POOL_REG_HELLO;
    c->helloSends = 0;
    c->registerSends = 0;
    c->registerLen = 0;
    c->sendNow = true;
}

void botPoolClientSetDetails(BotPoolClient *c, const uint8_t *body,
                             size_t len) {
    if (c == NULL || body == NULL || len > BOT_POOL_MAX_BODY) return;
    if (len == c->detailsLen && memcmp(c->details, body, len) == 0) return;
    memcpy(c->details, body, len);
    c->detailsLen = (uint16_t)len;
    /* A session or a REGISTER made with the old details: register again. */
    if (c->haveSession || c->reg == BOT_POOL_REG_REGISTER) {
        c->detailsDirty = true;
    }
}

void botPoolClientSetUpdate(BotPoolClient *c, const uint8_t *body,
                            size_t len) {
    if (c == NULL || body == NULL ||
        len > BOT_POOL_MAX_PACKET - BOT_POOL_SESSION_FIXED) {
        return;
    }
    if (len == c->updateLen && memcmp(c->update, body, len) == 0) return;
    memcpy(c->update, body, len);
    c->updateLen = (uint16_t)len;
    c->updateDue = true;
}

/* The wait after the n-th HELLO with no CHALLENGE: 5 s, 10, 20, 40, then
 * 60 s each time. */
static uint32_t helloWaitMs(int sends) {
    switch (sends) {
        case 1:  return 5000u;
        case 2:  return 10000u;
        case 3:  return 20000u;
        case 4:  return 40000u;
        default: return 60000u;
    }
}

/* The same REGISTER goes out again 2 s, 4 s and 8 s after the CHALLENGE. */
static bool registerResendAt(int sends, uint32_t *afterMs) {
    static const uint32_t at[] = { 2000u, 4000u, 8000u };
    if (sends < 1 || sends > 3) return false;
    *afterMs = at[sends - 1];
    return true;
}

int botPoolClientTick(BotPoolClient *c, uint64_t nowMs, uint8_t *out,
                      size_t cap) {
    if (c == NULL || out == NULL || c->byeSent) return 0;

    if (c->reg == BOT_POOL_REG_WAIT && nowMs >= c->waitUntilMs) {
        clientStartHello(c);
    }
    if (c->reg == BOT_POOL_REG_NONE && c->haveSession) {
        if (nowMs - c->lastAckMs >= BOT_POOL_ACK_TIMEOUT_MS) {
            /* The tracker stopped answering: the session stays, and so
             * does the server list, until a new one is open. */
            clientStartHello(c);
        } else if (c->detailsDirty &&
                   (!c->detailsHelloAny ||
                    nowMs - c->lastDetailsHelloMs >= BOT_POOL_DETAILS_GAP_MS)) {
            c->detailsHelloAny = true;
            c->lastDetailsHelloMs = nowMs;
            clientStartHello(c);
        }
    }
    if (c->reg == BOT_POOL_REG_REGISTER &&
        nowMs - c->challengeMs >= BOT_POOL_REGISTER_GIVE_UP_MS) {
        c->silent |= BOT_POOL_SILENT_REGISTER;
        clientStartHello(c);
    }
    if (c->reg == BOT_POOL_REG_HELLO &&
        (c->sendNow || nowMs >= c->nextSendMs)) {
        BotPoolHello h;
        int n;
        /* Sent again: the one before had no answer. */
        if (!c->sendNow) c->silent |= BOT_POOL_SILENT_HELLO;
        h.role = c->role;
        h.keyId = c->keyId;
        memcpy(h.clientNonce, c->clientNonce, BOT_POOL_NONCE_LEN);
        n = botPoolHelloEncode(&h, out, cap);
        c->sendNow = false;
        c->helloSends++;
        c->nextSendMs = nowMs + helloWaitMs(c->helloSends);
        if (n > 0) return n;
    }
    if (c->reg == BOT_POOL_REG_REGISTER && c->registerLen > 0 &&
        (c->sendNow || (c->registerSends <= 3 && nowMs >= c->nextSendMs)) &&
        cap >= (size_t)c->registerLen) {
        uint32_t after;
        memcpy(out, c->registerPkt, (size_t)c->registerLen);
        c->sendNow = false;
        c->registerSends++;
        if (registerResendAt(c->registerSends, &after)) {
            c->nextSendMs = c->challengeMs + after;
        } else {
            c->nextSendMs = c->challengeMs + BOT_POOL_REGISTER_GIVE_UP_MS;
        }
        return c->registerLen;
    }
    if (c->haveSession) {
        bool due = !c->updateSent || c->updateDue ||
                   nowMs - c->lastUpdateMs >= c->updateMs;
        if (due && (!c->updateSent ||
                    nowMs - c->lastUpdateMs >= BOT_POOL_UPDATE_MIN_GAP_MS)) {
            int n = botPoolSessionEncode(PACKET_BOT_POOL_UPDATE, c->sessionId,
                                         c->outSeq + 1, c->update,
                                         c->updateLen, c->sessionKey, out,
                                         cap);
            if (n > 0) {
                c->outSeq++;
                c->updateSent = true;
                c->updateDue = false;
                c->lastUpdateMs = nowMs;
                return n;
            }
        }
    }
    return 0;
}

/* The packet's 8 id bytes are the session id. */
static bool idIsSession(const BotPoolClient *c, const uint8_t id[8]) {
    return c->haveSession && getU64(id) == c->sessionId;
}

static unsigned clientOnError(BotPoolClient *c, const uint8_t *buf,
                              size_t len, uint64_t nowMs) {
    BotPoolError e;
    bool pending, session;
    if (!botPoolErrorDecode(buf, len, &e)) return 0;
    pending = (c->reg == BOT_POOL_REG_HELLO ||
               c->reg == BOT_POOL_REG_REGISTER) &&
              memcmp(e.id, c->clientNonce, BOT_POOL_NONCE_LEN) == 0;
    session = idIsSession(c, e.id);
    if (!pending && !session) return 0;
    c->lastError = e.code;
    if (e.code == BOT_POOL_ERR_SESSION && session) {
        /* The tracker lost the session (it was restarted): register again.
         * The session and the list stay until the new one is open. */
        if (c->reg == BOT_POOL_REG_NONE) clientStartHello(c);
        return BOT_POOL_EV_ERROR;
    }
    if (pending) {
        /* No session is ever dropped for an ERROR: it has no MAC. Only the
         * registration under way waits. */
        c->reg = BOT_POOL_REG_WAIT;
        c->waitUntilMs = nowMs + (e.code == BOT_POOL_ERR_FULL
                                      ? BOT_POOL_FULL_RETRY_MS
                                      : BOT_POOL_ERROR_RETRY_MS);
    }
    return BOT_POOL_EV_ERROR;
}

unsigned botPoolClientOnPacket(BotPoolClient *c, const uint8_t *buf,
                               size_t len, uint64_t nowMs) {
    uint8_t op;

    if (c == NULL || buf == NULL || len < BOT_POOL_HEADER_LEN ||
        len > BOT_POOL_MAX_PACKET || c->byeSent) {
        return 0;
    }
    if (buf[0] == 'W' && buf[1] == 'B' && buf[2] == PACKET_BOT_POOL_ERROR) {
        return clientOnError(c, buf, len, nowMs);
    }
    if (!botPoolIsPacket(buf, len, &op)) return 0;

    if (op == PACKET_BOT_POOL_CHALLENGE) {
        BotPoolChallenge ch;
        BotPoolRegister *r;
        if (c->reg != BOT_POOL_REG_HELLO ||
            !botPoolChallengeDecode(buf, len, &ch) ||
            memcmp(ch.clientNonce, c->clientNonce, BOT_POOL_NONCE_LEN) != 0) {
            return 0;
        }
        r = (BotPoolRegister *)malloc(sizeof(*r));
        if (r == NULL) return 0;
        memcpy(c->trackerNonce, ch.trackerNonce, BOT_POOL_TRACKER_NONCE_LEN);
        r->role = c->role;
        r->keyId = c->keyId;
        memcpy(r->clientNonce, c->clientNonce, BOT_POOL_NONCE_LEN);
        memcpy(r->trackerNonce, c->trackerNonce, BOT_POOL_TRACKER_NONCE_LEN);
        r->bodyLen = c->detailsLen;
        memcpy(r->body, c->details, c->detailsLen);
        c->registerLen = botPoolRegisterEncode(r, &c->key, c->registerPkt,
                                               sizeof(c->registerPkt));
        free(r);
        if (c->registerLen <= 0) {
            c->registerLen = 0;
            return 0;
        }
        /* The session will be made with the details as they are now. */
        c->detailsDirty = false;
        c->reg = BOT_POOL_REG_REGISTER;
        c->challengeMs = nowMs;
        c->registerSends = 0;
        c->sendNow = true;
        return BOT_POOL_EV_CHALLENGE;
    }

    if (op == PACKET_BOT_POOL_REGISTERED) {
        BotPoolRegistered r;
        unsigned ev = BOT_POOL_EV_REGISTERED;
        if (c->reg != BOT_POOL_REG_REGISTER ||
            !botPoolRegisteredDecode(buf, len, &c->key, c->trackerNonce,
                                     &r) ||
            memcmp(r.clientNonce, c->clientNonce, BOT_POOL_NONCE_LEN) != 0) {
            return 0;
        }
        botPoolSessionKey(&c->key, c->clientNonce, c->trackerNonce,
                          c->sessionKey);
        c->haveSession = true;
        c->sessionId = r.sessionId;
        c->outSeq = 0;
        c->inSeq = 0;
        c->listVersion = 0;
        c->updateMs = (uint32_t)(r.updateSecs != 0
                                     ? r.updateSecs
                                     : BOT_POOL_UPDATE_SECS_DEFAULT) * 1000u;
        /* Never slower than the ack rule can stand. */
        if (c->updateMs > BOT_POOL_ACK_TIMEOUT_MS / 2u) {
            c->updateMs = BOT_POOL_ACK_TIMEOUT_MS / 2u;
        }
        c->updateSent = false;
        c->updateDue = true;
        c->lastAckMs = nowMs;
        c->reg = BOT_POOL_REG_NONE;
        c->registerLen = 0;
        c->silent = c->silentTold = 0;
        if (c->haveSeen && (memcmp(c->seenAddr, r.addr, 4) != 0 ||
                            c->seenPort != r.port)) {
            ev |= BOT_POOL_EV_ADDR_CHANGED;
        }
        c->haveSeen = true;
        memcpy(c->seenAddr, r.addr, 4);
        c->seenPort = r.port;
        return ev;
    }

    if (op == PACKET_BOT_POOL_UPDATE_ACK || op == PACKET_BOT_POOL_SERVERS) {
        BotPoolSession s;
        /* The session id, then the MAC, then the sequence number. */
        if (!c->haveSession || !botPoolSessionDecode(buf, len, &s) ||
            s.sessionId != c->sessionId ||
            !botPoolSessionMacOk(buf, len, c->sessionKey) ||
            s.seq <= c->inSeq) {
            return 0;
        }
        if (op == PACKET_BOT_POOL_UPDATE_ACK) {
            BotPoolUpdateAck a;
            if (!botPoolUpdateAckDecode(s.body, s.bodyLen, &a)) return 0;
            c->inSeq = s.seq;
            c->lastAck = a;
            c->haveAck = true;
            c->lastAckMs = nowMs;
            return BOT_POOL_EV_ACK;
        }
        if (c->role != BOT_POOL_ROLE_HOST) return 0;
        {
            BotPoolServerList *l = (BotPoolServerList *)malloc(sizeof(*l));
            bool ok;
            if (l == NULL) return 0;
            ok = botPoolServerListDecode(s.body, s.bodyLen, l);
            if (ok) {
                c->inSeq = s.seq;
                c->list = *l;
                c->haveList = true;
                c->listVersion = l->version;
            }
            free(l);
            return ok ? BOT_POOL_EV_SERVERS : 0;
        }
    }
    return 0;
}

void botPoolClientTrackerMoved(BotPoolClient *c, uint64_t nowMs) {
    (void)nowMs;
    if (c == NULL || c->byeSent) return;
    c->silent = c->silentTold = 0;
    clientStartHello(c);
}

uint8_t botPoolClientSilent(BotPoolClient *c) {
    uint8_t s;
    if (c == NULL) return 0;
    s = (uint8_t)(c->silent & ~c->silentTold);
    /* A CHALLENGE came: the tracker is there, so that says more. */
    if (s & BOT_POOL_SILENT_REGISTER) s = BOT_POOL_SILENT_REGISTER;
    c->silentTold |= s;
    return s;
}

const char *botPoolSilentText(uint8_t silent) {
    if (silent == BOT_POOL_SILENT_REGISTER) {
        return "is there but does not take the registration; check the pool "
               "key. Trying again";
    }
    return "does not answer; check its address and UDP port. Trying again";
}

int botPoolClientBye(BotPoolClient *c, uint8_t *out, size_t cap) {
    int n;
    if (c == NULL || out == NULL || !c->haveSession || c->byeSent) return 0;
    n = botPoolSessionEncode(PACKET_BOT_POOL_BYE, c->sessionId, c->outSeq + 1,
                             NULL, 0, c->sessionKey, out, cap);
    if (n <= 0) return 0;
    c->outSeq++;
    c->haveSession = false;
    c->byeSent = true;
    c->reg = BOT_POOL_REG_NONE;
    return n;
}

bool botPoolClientLive(const BotPoolClient *c, uint64_t nowMs) {
    return c != NULL && c->haveSession &&
           nowMs - c->lastAckMs < BOT_POOL_ACK_TIMEOUT_MS;
}

/* ---- A Bot Host's servers ---------------------------------------------- */

void botPoolSetInit(BotPoolServerSet *s) {
    if (s != NULL) memset(s, 0, sizeof(*s));
}

int botPoolSetFind(const BotPoolServerSet *s, const uint8_t addr[4],
                   uint16_t port) {
    int i;
    if (s == NULL || addr == NULL) return -1;
    for (i = 0; i < BOT_POOL_MAX_SERVERS; i++) {
        if (s->e[i].used && s->e[i].port == port &&
            memcmp(s->e[i].addr, addr, 4) == 0) {
            return i;
        }
    }
    return -1;
}

static int setFreePlace(const BotPoolServerSet *s) {
    int i;
    for (i = 0; i < BOT_POOL_MAX_SERVERS; i++) {
        if (!s->e[i].used) return i;
    }
    return -1;
}

int botPoolSetAddListed(BotPoolServerSet *s, const uint8_t addr[4],
                        uint16_t port) {
    int i;
    if (s == NULL || addr == NULL) return -1;
    i = setFreePlace(s);
    if (i < 0) return -1;
    memset(&s->e[i], 0, sizeof(s->e[i]));
    s->e[i].used = true;
    s->e[i].fromList = true;
    memcpy(s->e[i].addr, addr, 4);
    s->e[i].port = port;
    s->e[i].gen = ++s->nextGen;
    return i;
}

/* Entry k of the list counts: IPv4, and the first with its address and
 * port. */
static bool listEntryCounts(const BotPoolServerList *list, int k) {
    int j;
    if (list->e[k].family != BOT_POOL_FAMILY_V4) return false;
    for (j = 0; j < k; j++) {
        if (list->e[j].family == BOT_POOL_FAMILY_V4 &&
            list->e[j].port == list->e[k].port &&
            memcmp(list->e[j].addr, list->e[k].addr, 4) == 0) {
            return false;
        }
    }
    return true;
}

void botPoolSetApplyList(BotPoolServerSet *s, const BotPoolServerList *list,
                         BotPoolSetChange *out) {
    bool inList[BOT_POOL_MAX_SERVERS];
    BotPoolSetChange local;
    int i, k, count;

    if (out == NULL) out = &local;
    memset(out, 0, sizeof(*out));
    if (s == NULL || list == NULL) return;
    count = list->count <= BOT_POOL_MAX_SERVERS ? list->count
                                                : BOT_POOL_MAX_SERVERS;
    memset(inList, 0, sizeof(inList));
    for (k = 0; k < count; k++) {
        if (!listEntryCounts(list, k)) continue;
        i = botPoolSetFind(s, list->e[k].addr, list->e[k].port);
        if (i >= 0) inList[i] = true;
    }
    /* The servers that left the list first, so their places are free for
     * the new ones. */
    for (i = 0; i < BOT_POOL_MAX_SERVERS; i++) {
        BotPoolSetEntry *e = &s->e[i];
        if (!e->used || !e->inPool || inList[i]) continue;
        e->inPool = false;
        e->flags = 0;
        if (e->fromList) continue;
        if (e->busy) {
            out->leaving[i] = true;
        } else {
            memset(e, 0, sizeof(*e));
            out->freed[i] = true;
        }
    }
    for (k = 0; k < count; k++) {
        const BotPoolServerEntry *le = &list->e[k];
        BotPoolSetEntry *e;
        if (!listEntryCounts(list, k)) continue;
        i = botPoolSetFind(s, le->addr, le->port);
        if (i >= 0) {
            bool wasIn, restarted, wantsOn;
            e = &s->e[i];
            wasIn = e->inPool;
            restarted = wasIn && memcmp(e->startId, le->startId,
                                        BOT_POOL_ID_LEN) != 0;
            wantsOn = (le->flags & BOT_POOL_ENTRY_WANTS) != 0 &&
                      (!wasIn || (e->flags & BOT_POOL_ENTRY_WANTS) == 0);
            /* Added again, or restarted: a refusal no longer counts. */
            if (!wasIn || restarted) e->refused = false;
            e->inPool = true;
            memcpy(e->startId, le->startId, BOT_POOL_ID_LEN);
            e->flags = le->flags;
            if (!wasIn || restarted || wantsOn) out->announce[i] = true;
            continue;
        }
        i = setFreePlace(s);
        if (i < 0) {
            out->noRoom++;
            continue;
        }
        e = &s->e[i];
        memset(e, 0, sizeof(*e));
        e->used = true;
        e->inPool = true;
        memcpy(e->addr, le->addr, 4);
        e->port = le->port;
        memcpy(e->startId, le->startId, BOT_POOL_ID_LEN);
        e->flags = le->flags;
        e->gen = ++s->nextGen;
        out->added[i] = true;
        out->announce[i] = true;
    }
}

void botPoolSetBusy(BotPoolServerSet *s, int i) {
    if (s == NULL || i < 0 || i >= BOT_POOL_MAX_SERVERS) return;
    if (s->e[i].used) s->e[i].busy = true;
}

bool botPoolSetIdle(BotPoolServerSet *s, int i) {
    BotPoolSetEntry *e;
    if (s == NULL || i < 0 || i >= BOT_POOL_MAX_SERVERS) return false;
    e = &s->e[i];
    if (!e->used) return false;
    e->busy = false;
    if (e->fromList || e->inPool) return false;
    memset(e, 0, sizeof(*e));
    return true;
}

void botPoolSetRefuse(BotPoolServerSet *s, int i, uint64_t nowMs) {
    if (s == NULL || i < 0 || i >= BOT_POOL_MAX_SERVERS) return;
    if (!s->e[i].used) return;
    s->e[i].refused = true;
    s->e[i].refusedUntilMs = nowMs + BOT_POOL_REFUSED_WAIT_MS;
}

bool botPoolSetRefused(BotPoolServerSet *s, int i, uint64_t nowMs) {
    BotPoolSetEntry *e;
    if (s == NULL || i < 0 || i >= BOT_POOL_MAX_SERVERS) return false;
    e = &s->e[i];
    if (!e->used || !e->refused) return false;
    if (nowMs >= e->refusedUntilMs) e->refused = false;
    return e->refused;
}
