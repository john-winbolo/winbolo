/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The built-in Bot Host as a child process: the parts with no process in
 * them (bothost_child.h). The child's arguments, the Windows command line
 * quoting, the status and hello lines, the ticket in hex, the machine id
 * lines, the relay frames and the restart counter. The unit tests run all
 * of it.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#ifdef _WIN32
/* Winsock 2 before windows.h: control_event.h reaches platform_net.h. */
#include <winsock2.h>
#include <windows.h>
#include <process.h>
#define childGetPid() ((unsigned)_getpid())
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#define childGetPid() ((unsigned)getpid())
#endif

#include "bothost_child.h"
#include "../bothost/bothost_optout.h" /* BOT_HOST_MAX_AUTO */
#include "game_limits.h"                /* MAX_TANKS */
#include "control_event.h"              /* BOT_HOST_BRAIN_NAME_LEN */
#include "machine_id.h"

/* ---- Arguments ------------------------------------------------------- */

typedef struct {
    char        *buf;
    size_t       size;
    size_t       used;
    const char **argv;
    int          max;
    int          argc;
    bool         ok;
} ArgBuild;

static void argAdd(ArgBuild *b, const char *s) {
    size_t n;
    if (!b->ok) return;
    if (s == NULL) s = "";
    n = strlen(s) + 1;
    /* One place is kept for the NULL at the end. */
    if (b->argc + 1 >= b->max || b->used + n > b->size) {
        b->ok = false;
        return;
    }
    memcpy(b->buf + b->used, s, n);
    b->argv[b->argc++] = b->buf + b->used;
    b->used += n;
}

static void argAddInt(ArgBuild *b, const char *opt, long v) {
    char num[32];
    snprintf(num, sizeof(num), "%ld", v);
    argAdd(b, opt);
    argAdd(b, num);
}

int botHostChildBuildArgs(const BotHostChildParams *p, const char *exe,
                          char *buf, size_t bufSize,
                          const char **argv, int maxArgv) {
    ArgBuild b;
    if (p == NULL || exe == NULL || buf == NULL || argv == NULL ||
        maxArgv < 2) {
        return -1;
    }
    memset(&b, 0, sizeof(b));
    b.buf = buf;
    b.size = bufSize;
    b.argv = argv;
    b.max = maxArgv;
    b.ok = true;

    argAdd(&b, exe);
    argAdd(&b, "--embed-child");
    /* The child ends when the game's pipe closes, on every system. */
    argAdd(&b, "--exit-on-stdin-close");
    argAdd(&b, "--server");
    argAdd(&b, p->serverHost);
    argAddInt(&b, "--port", (long)p->serverPort);
    argAddInt(&b, "--player", (long)p->player);
    argAdd(&b, "--brain");
    argAdd(&b, p->brain);
    argAdd(&b, "--name");
    argAdd(&b, p->name);
    argAdd(&b, "--cachedir");
    argAdd(&b, p->cacheDir);
    argAddInt(&b, "--slots", (long)(p->slots > 0 ? p->slots : 0));
    if (p->officialOnly) argAdd(&b, "--official-only");
    if (p->record) argAdd(&b, "--record");
    if (p->recordMinFreeGb > 0.0) {
        char num[32];
        snprintf(num, sizeof(num), "%.3f", p->recordMinFreeGb);
        argAdd(&b, "--record-min-free-gb");
        argAdd(&b, num);
    }
    if (p->cpuSpeedFile != NULL && p->cpuSpeedFile[0] != '\0') {
        argAdd(&b, "--cpu-speed-file");
        argAdd(&b, p->cpuSpeedFile);
    }
    /* The dedicated server's own child (ds_bot_child.h). */
    if (p->dsChild) argAdd(&b, "--ds-child");
    if (p->lockstep) argAdd(&b, "--lockstep");
    if (p->threads > 0) argAddInt(&b, "--threads", (long)p->threads);
    if (p->haveLuaSeed) argAddInt(&b, "--brain-lua-seed", p->luaSeed);
    if (p->noBudgetKill) argAdd(&b, "--brain-no-budget-kill");
    if (p->brainTier > 0) argAddInt(&b, "--brain-tier", (long)p->brainTier);
    if (!b.ok) return -1;
    argv[b.argc] = NULL;
    return b.argc;
}

/* The rules of CommandLineToArgvW: backslashes are plain unless a quote
 * follows them; then each pair is one backslash, and an odd one makes the
 * quote plain. */
bool botHostChildQuoteWinArg(const char *arg, char *out, size_t outSize,
                             size_t *len) {
    size_t at = *len;
    const char *c;
    bool quote = arg[0] == '\0' || strpbrk(arg, " \t\n\v\"") != NULL;

#define PUT(ch)                                                          \
    do {                                                                 \
        if (at + 1 >= outSize) return false;                             \
        out[at++] = (ch);                                                \
    } while (0)

    if (!quote) {
        for (c = arg; *c != '\0'; c++) PUT(*c);
    } else {
        PUT('"');
        for (c = arg;; c++) {
            size_t slashes = 0, i;
            while (*c == '\\') {
                slashes++;
                c++;
            }
            if (*c == '\0') {
                /* Before the closing quote: every backslash doubled. */
                for (i = 0; i < slashes * 2; i++) PUT('\\');
                break;
            }
            if (*c == '"') {
                for (i = 0; i < slashes * 2 + 1; i++) PUT('\\');
                PUT('"');
            } else {
                for (i = 0; i < slashes; i++) PUT('\\');
                PUT(*c);
            }
        }
        PUT('"');
    }
#undef PUT
    out[at] = '\0';
    *len = at;
    return true;
}

/* ---- The line codec -------------------------------------------------- */

void botHostChildFormatStatus(const BotHostChildStatus *st, char *out,
                              size_t outSize) {
    snprintf(out, outSize, "status %d %d %d %d %d %d %d",
             st->running ? 1 : 0, st->connected ? 1 : 0,
             st->refused ? 1 : 0, st->slots, st->bots,
             st->sameServer ? 1 : 0, st->consentAsking ? 1 : 0);
}

/* One number at *s: one or more spaces, then key (may be ""), then a
 * decimal number from lo to hi. *s moves past it. False, with *s as it
 * was, when there is none or it is out of range. The child is not trusted:
 * every number it sends is read here, with its limits. */
static bool takeNumber(const char **s, const char *key, long lo, long hi,
                       long *out) {
    const char *c = *s;
    size_t klen = strlen(key);
    char *end;
    long v;
    if (*c != ' ') return false;
    while (*c == ' ') c++;
    if (strncmp(c, key, klen) != 0) return false;
    c += klen;
    if (!((*c >= '0' && *c <= '9') || *c == '-')) return false;
    errno = 0;
    v = strtol(c, &end, 10);
    if (end == c || errno == ERANGE || v < lo || v > hi) return false;
    *s = end;
    *out = v;
    return true;
}

bool botHostChildParseStatus(const char *line, BotHostChildStatus *out) {
    /* The limits of each number: the flags are 0 or 1; a host has at most
     * MAX_TANKS slots and bots (BOT_HOST_MAX_SLOTS is MAX_TANKS). */
    static const long hi[7] = { 1, 1, 1, MAX_TANKS, MAX_TANKS, 1, 1 };
    long v[7];
    const char *c;
    int i;
    if (line == NULL || out == NULL) return false;
    if (strncmp(line, "status", 6) != 0) return false;
    c = line + 6;
    for (i = 0; i < 7; i++) {
        if (!takeNumber(&c, "", 0, hi[i], &v[i])) return false;
    }
    /* Nothing but spaces and the line's end after them. */
    while (*c == ' ' || *c == '\r' || *c == '\n') c++;
    if (*c != '\0') return false;
    out->running = v[0] != 0;
    out->connected = v[1] != 0;
    out->refused = v[2] != 0;
    out->slots = (int)v[3];
    out->bots = (int)v[4];
    out->sameServer = v[5] != 0;
    out->consentAsking = v[6] != 0;
    return true;
}

bool botHostChildParseFrameLine(const char *line, int *us) {
    long v;
    const char *c;
    if (line == NULL) return false;
    if (strncmp(line, "frame", 5) != 0) return false;
    c = line + 5;
    if (!takeNumber(&c, "", 0, BOT_HOST_CHILD_FRAME_US_MAX, &v)) return false;
    while (*c == ' ' || *c == '\r' || *c == '\n') c++;
    if (*c != '\0') return false;
    if (us != NULL) *us = (int)v;
    return true;
}

/* A brain name a line may carry: shorter than BOT_HOST_BRAIN_NAME_LEN,
 * printable ASCII only. */
static bool brainLineNameOk(const char *name, size_t len) {
    size_t i;
    if (len >= BOT_HOST_BRAIN_NAME_LEN) return false;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c > 0x7e) return false;
    }
    return true;
}

bool botHostChildFormatBrainLine(const char *name, char *out,
                                 size_t outSize) {
    if (name == NULL || out == NULL) return false;
    if (!brainLineNameOk(name, strlen(name))) return false;
    if ((size_t)snprintf(out, outSize, "brain %s", name) >= outSize) {
        return false;
    }
    return true;
}

bool botHostChildParseBrainLine(const char *line, char *name,
                                size_t nameSize) {
    const char *c;
    size_t len;
    if (line == NULL || name == NULL || nameSize == 0) return false;
    if (strncmp(line, "brain ", 6) != 0) return false;
    c = line + 6;
    len = strlen(c);
    while (len > 0 && (c[len - 1] == '\r' || c[len - 1] == '\n')) len--;
    if (!brainLineNameOk(c, len) || len >= nameSize) return false;
    memcpy(name, c, len);
    name[len] = '\0';
    return true;
}

bool botHostChildFrameSendDue(bool sentAny, int sentUs, uint32_t sentMs,
                              int us, uint32_t nowMs) {
    int step, diff;
    if (!sentAny) return true;
    if (nowMs - sentMs < BOT_HOST_CHILD_FRAME_GAP_MS) return false;
    step = sentUs / 10;
    if (step < BOT_HOST_CHILD_FRAME_MIN_STEP_US) {
        step = BOT_HOST_CHILD_FRAME_MIN_STEP_US;
    }
    diff = us > sentUs ? us - sentUs : sentUs - us;
    return diff >= step;
}

void botHostChildFormatHello(int protocol, bool officialOnly, bool fullMap,
                             bool shippedTable, char *out, size_t outSize) {
    snprintf(out, outSize, "hello %d official=%d fullmap=%d table=%d",
             protocol, officialOnly ? 1 : 0, fullMap ? 1 : 0,
             shippedTable ? 1 : 0);
}

bool botHostChildParseHello(const char *line, int *protocol,
                            bool *officialOnly, bool *fullMap,
                            bool *shippedTable) {
    long proto, off, full = 0, table = 0;
    const char *c;
    if (line == NULL) return false;
    if (strncmp(line, "hello", 5) != 0) return false;
    c = line + 5;
    /* The protocol is a small number; the flags are 0 or 1. Text after
     * the last field read is left alone (a later protocol may add some). */
    if (!takeNumber(&c, "", 0, BOT_HOST_CHILD_PROTOCOL_MAX, &proto) ||
        !takeNumber(&c, "official=", 0, 1, &off)) {
        return false;
    }
    if (strncmp(c, " fullmap=", 9) != 0) {
        /* Protocol 1 had no fullmap=; the caller refuses that protocol. */
        full = -1;
    } else if (!takeNumber(&c, "fullmap=", 0, 1, &full)) {
        return false;
    } else if (strncmp(c, " table=", 7) != 0) {
        /* No table=: a child with no table. */
        table = 0;
    } else if (!takeNumber(&c, "table=", 0, 1, &table)) {
        return false;
    }
    if (protocol != NULL) *protocol = (int)proto;
    if (officialOnly != NULL) *officialOnly = off != 0;
    if (fullMap != NULL) *fullMap = full == 1;
    if (shippedTable != NULL) *shippedTable = table == 1;
    return true;
}

bool botHostChildHelloMatches(int protocol, bool officialOnly, bool fullMap,
                              bool shippedTable, bool wantOfficial,
                              bool wantTable) {
    if (protocol != BOT_HOST_CHILD_PROTOCOL) return false;
    if (officialOnly != wantOfficial) return false;
    if (fullMap != botHostChildBuildFullMap()) return false;
    if (wantOfficial && wantTable && !shippedTable) return false;
    return true;
}

bool botHostChildBuildFullMap(void) {
#if defined(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
    return true;
#else
    return false;
#endif
}

void botHostChildTicketHex(const uint8_t *ticket, size_t len, char *out,
                           size_t outSize) {
    static const char digits[] = "0123456789abcdef";
    size_t i;
    if (outSize == 0) return;
    for (i = 0; i < len && 2 * i + 2 < outSize; i++) {
        out[2 * i] = digits[ticket[i] >> 4];
        out[2 * i + 1] = digits[ticket[i] & 15];
    }
    out[2 * i] = '\0';
}

static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void botHostChildFormatFirstLines(const uint8_t *ticket, size_t ticketLen,
                                  int max, char *ticketLine,
                                  size_t ticketLineSize, char *maxLine,
                                  size_t maxLineSize) {
    char hex[128];
    botHostChildTicketHex(ticket, ticketLen, hex, sizeof(hex));
    snprintf(ticketLine, ticketLineSize, "ticket %s", hex);
    snprintf(maxLine, maxLineSize, "max %d", max);
}

bool botHostChildTicketParse(const char *hex, uint8_t *ticket, size_t len) {
    size_t i;
    if (hex == NULL || strlen(hex) < 2 * len) return false;
    for (i = 0; i < len; i++) {
        int hi = hexValue(hex[2 * i]);
        int lo = hexValue(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        ticket[i] = (uint8_t)((hi << 4) | lo);
    }
    /* Nothing but line ends after the digits. */
    for (i = 2 * len; hex[i] != '\0'; i++) {
        if (hex[i] != '\r' && hex[i] != '\n') return false;
    }
    return true;
}

bool botHostChildSaltReply(const char *askLine, bool allowed, char *out,
                           size_t outSize) {
    uint8_t salt[MACHINE_SALT_LEN], hash[MACHINE_HASH_LEN];
    char sh[2 * MACHINE_SALT_LEN + 1], hh[2 * MACHINE_HASH_LEN + 1];
    if (askLine == NULL || out == NULL ||
        strncmp(askLine, "saltask ", 8) != 0 ||
        !botHostChildTicketParse(askLine + 8, salt, sizeof(salt))) {
        return false;
    }
    botHostChildTicketHex(salt, sizeof(salt), sh, sizeof(sh));
    if (allowed && machineIdAnswerSalt(salt, hash)) {
        botHostChildTicketHex(hash, sizeof(hash), hh, sizeof(hh));
        snprintf(out, outSize, "saltanswer %s %s", sh, hh);
    } else {
        snprintf(out, outSize, "saltanswer %s none", sh);
    }
    return true;
}

bool botHostChildSaltAnswerParse(const char *line, const uint8_t *salt,
                                 uint8_t *hash) {
    char sh[2 * MACHINE_SALT_LEN + 1];
    const char *c;
    if (line == NULL || salt == NULL || hash == NULL ||
        strncmp(line, "saltanswer ", 11) != 0) {
        return false;
    }
    c = line + 11;
    botHostChildTicketHex(salt, MACHINE_SALT_LEN, sh, sizeof(sh));
    if (strncmp(c, sh, 2 * MACHINE_SALT_LEN) != 0 ||
        c[2 * MACHINE_SALT_LEN] != ' ') {
        return false;
    }
    return botHostChildTicketParse(c + 2 * MACHINE_SALT_LEN + 1, hash,
                                   MACHINE_HASH_LEN);
}

/* ---- The relay codec ------------------------------------------------- */

size_t botHostRelayEncode(uint8_t type, uint8_t sock, uint32_t ipNet,
                          uint16_t portNet, const uint8_t *data, size_t len,
                          uint8_t *out, size_t outSize) {
    size_t body = 0;
    if (out == NULL || sock >= BOT_HOST_RELAY_MAX_SOCKS) return 0;
    if (type == BOT_HOST_RELAY_SEND || type == BOT_HOST_RELAY_RECV) {
        if (len > BOT_HOST_RELAY_MAX_DATAGRAM || (len > 0 && data == NULL)) {
            return 0;
        }
        body = BOT_HOST_RELAY_ADDR + len;
    } else if (type != BOT_HOST_RELAY_OPEN && type != BOT_HOST_RELAY_CLOSE) {
        return 0;
    }
    if (outSize < BOT_HOST_RELAY_HDR + body) return 0;
    out[0] = type;
    out[1] = sock;
    out[2] = (uint8_t)(body & 0xFF);
    out[3] = (uint8_t)(body >> 8);
    if (body > 0) {
        /* Both already in network order: copied as they are in memory. */
        memcpy(out + BOT_HOST_RELAY_HDR, &ipNet, 4);
        memcpy(out + BOT_HOST_RELAY_HDR + 4, &portNet, 2);
        if (len > 0) {
            memcpy(out + BOT_HOST_RELAY_HDR + BOT_HOST_RELAY_ADDR, data, len);
        }
    }
    return BOT_HOST_RELAY_HDR + body;
}

bool botHostRelayParseHeader(const uint8_t *hdr, uint8_t *type,
                             uint8_t *sock, uint16_t *bodyLen) {
    uint16_t len;
    if (hdr == NULL) return false;
    len = (uint16_t)(hdr[2] | (hdr[3] << 8));
    if (hdr[1] >= BOT_HOST_RELAY_MAX_SOCKS) return false;
    switch (hdr[0]) {
    case BOT_HOST_RELAY_OPEN:
    case BOT_HOST_RELAY_CLOSE:
        if (len != 0) return false;
        break;
    case BOT_HOST_RELAY_SEND:
    case BOT_HOST_RELAY_RECV:
        if (len < BOT_HOST_RELAY_ADDR ||
            len > BOT_HOST_RELAY_ADDR + BOT_HOST_RELAY_MAX_DATAGRAM) {
            return false;
        }
        break;
    default:
        return false;
    }
    if (type != NULL) *type = hdr[0];
    if (sock != NULL) *sock = hdr[1];
    if (bodyLen != NULL) *bodyLen = len;
    return true;
}

bool botHostRelayParseBody(const uint8_t *body, uint16_t bodyLen,
                           uint32_t *ipNet, uint16_t *portNet,
                           const uint8_t **data, size_t *len) {
    if (body == NULL || bodyLen < BOT_HOST_RELAY_ADDR) return false;
    if (ipNet != NULL) memcpy(ipNet, body, 4);
    if (portNet != NULL) memcpy(portNet, body + 4, 2);
    if (data != NULL) *data = body + BOT_HOST_RELAY_ADDR;
    if (len != NULL) *len = (size_t)bodyLen - BOT_HOST_RELAY_ADDR;
    return true;
}

void botHostRelayRateInit(BotHostRelayRate *r) {
    if (r == NULL) return;
    memset(r, 0, sizeof(*r));
}

bool botHostRelayRateTake(BotHostRelayRate *r, uint32_t nowMs, size_t bytes,
                          uint32_t maxPerSec) {
    if (r == NULL) return false;
    /* A new second: the count starts again. */
    if (!r->started || nowMs - r->windowStartMs >= 1000u) {
        r->started = true;
        r->windowStartMs = nowMs;
        r->windowBytes = 0;
    }
    if ((uint64_t)r->windowBytes + (uint64_t)bytes > (uint64_t)maxPerSec) {
        return false;
    }
    r->windowBytes += (uint32_t)bytes;
    return true;
}

bool botHostChildHostIsIpv4(const char *host) {
    int part;
    const char *c = host;
    if (c == NULL) return false;
    for (part = 0; part < 4; part++) {
        int digits = 0, v = 0;
        if (part > 0) {
            if (*c != '.') return false;
            c++;
        }
        while (*c >= '0' && *c <= '9' && digits < 4) {
            v = v * 10 + (*c - '0');
            digits++;
            c++;
        }
        if (digits == 0 || digits > 3 || v > 255) return false;
    }
    return *c == '\0';
}

/* ---- The child's datagram queue -------------------------------------- */

void botHostDgramRingInit(BotHostDgramRing *r, uint8_t *bytes,
                          uint32_t size) {
    if (r == NULL) return;
    memset(r, 0, sizeof(*r));
    r->bytes = bytes;
    r->size = bytes != NULL ? size : 0;
}

void botHostDgramRingClear(BotHostDgramRing *r) {
    if (r == NULL) return;
    r->head = 0;
    r->count = 0;
    r->end = 0;
}

bool botHostDgramRingPush(BotHostDgramRing *r, uint32_t ipNet,
                          uint16_t portNet, const uint8_t *data,
                          size_t len) {
    BotHostDgramSlot *s;
    uint32_t need, off;
    if (r == NULL || r->bytes == NULL || len > 0xFFFFu ||
        (len > 0 && data == NULL)) {
        return false;
    }
    if (r->count >= BOT_HOST_DGRAM_RING_SLOTS) return false;
    /* An empty datagram takes one byte, so no two start at one place. */
    need = len > 0 ? (uint32_t)len : 1u;
    if (need > r->size) return false;
    if (r->count == 0) {
        off = 0;
    } else {
        uint32_t start = r->slot[r->head].off;  /* the oldest's bytes */
        if (r->end > start) {
            /* One run, start to end: the room after it, else the room
             * before it (the bytes after the end are then not used until
             * the ring wraps back). */
            if (r->size - r->end >= need) {
                off = r->end;
            } else if (start >= need) {
                off = 0;
            } else {
                return false;
            }
        } else if (start - r->end >= need) {
            /* Wrapped: the free bytes are from the end to the start. */
            off = r->end;
        } else {
            return false;
        }
    }
    s = &r->slot[(r->head + r->count) % BOT_HOST_DGRAM_RING_SLOTS];
    s->ipNet = ipNet;
    s->portNet = portNet;
    s->len = (uint16_t)len;
    s->off = off;
    if (len > 0) memcpy(r->bytes + off, data, len);
    r->end = off + need;
    r->count++;
    return true;
}

int botHostDgramRingPop(BotHostDgramRing *r, uint8_t *buf, int maxLen,
                        uint32_t *ipNet, uint16_t *portNet) {
    const BotHostDgramSlot *s;
    int n;
    if (r == NULL || r->count <= 0) return -1;
    s = &r->slot[r->head];
    n = (int)s->len;
    if (maxLen < 0) maxLen = 0;
    if (n > maxLen) n = maxLen;
    if (n > 0 && buf != NULL) memcpy(buf, r->bytes + s->off, (size_t)n);
    if (ipNet != NULL) *ipNet = s->ipNet;
    if (portNet != NULL) *portNet = s->portNet;
    r->head = (r->head + 1) % BOT_HOST_DGRAM_RING_SLOTS;
    r->count--;
    if (r->count == 0) botHostDgramRingClear(r);
    return n;
}

/* ---- One line of the game's input ------------------------------------ */

int botHostChildGetLine(FILE *in, char *out, size_t outSize) {
    size_t n;
    int c;
    if (in == NULL || out == NULL || outSize < 2 || outSize > 0x7FFFFFFF) {
        return -1;
    }
    if (fgets(out, (int)outSize, in) == NULL) return -1;
    n = strlen(out);
    if ((n == 0 || out[n - 1] != '\n') && n + 1 >= outSize) {
        /* out is full and the line goes on: a line of exactly the size
         * ends here; a longer one is read to its newline and dropped. */
        c = fgetc(in);
        if (c != '\n' && c != EOF) {
            while (c != '\n' && c != EOF) c = fgetc(in);
            out[0] = '\0';
            return 0;
        }
    }
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) {
        out[--n] = '\0';
    }
    return 1;
}

/* ---- The sandbox's paths --------------------------------------------- */

bool botHostChildBundleContents(const char *exeDir, char *out,
                                size_t outSize) {
    static const char tail[] = ".app/Contents/MacOS";
    const size_t tailLen = sizeof(tail) - 1;
    size_t n;
    if (out == NULL || outSize == 0) return false;
    out[0] = '\0';
    if (exeDir == NULL) return false;
    n = strlen(exeDir);
    while (n > 0 && exeDir[n - 1] == '/') n--;
    /* A name before ".app": at least "/x". */
    if (n < tailLen + 2) return false;
    if (SDL_strncasecmp(exeDir + n - tailLen, tail, tailLen) != 0) {
        return false;
    }
    n -= sizeof("/MacOS") - 1;
    if (n + 1 > outSize) return false;
    memcpy(out, exeDir, n);
    out[n] = '\0';
    return true;
}

void botHostChildCleanPath(char *path, size_t size) {
#ifdef _WIN32
    (void)path;
    (void)size;
#else
    char *real;
    if (path == NULL || size == 0 || path[0] == '\0') return;
    real = realpath(path, NULL);
    if (real == NULL) return;
    if (strlen(real) < size) SDL_strlcpy(path, real, size);
    free(real);
#endif
}

bool botHostChildSandboxAdd(const char **list, int *count, const char *path) {
    if (list == NULL || count == NULL || path == NULL || path[0] == '\0') {
        return false;
    }
    if (*count >= BOT_HOST_SANDBOX_MAX_PATHS) return false;
    list[(*count)++] = path;
    return true;
}

/* ---- The restart counter --------------------------------------------- */

void botHostChildRestartInit(BotHostChildRestart *r) {
    if (r == NULL) return;
    memset(r, 0, sizeof(*r));
}

bool botHostChildRestartAfterExit(BotHostChildRestart *r, uint32_t nowMs) {
    if (r == NULL) return false;
    if (r->restarts >= BOT_HOST_CHILD_MAX_RESTARTS) {
        r->waiting = false;
        return false;
    }
    r->restarts++;
    r->waiting = true;
    r->waitUntilMs = nowMs + BOT_HOST_CHILD_RESTART_WAIT_MS;
    return true;
}

bool botHostChildRestartDue(BotHostChildRestart *r, uint32_t nowMs) {
    if (r == NULL || !r->waiting) return false;
    if ((int32_t)(nowMs - r->waitUntilMs) < 0) return false;
    r->waiting = false;
    return true;
}

/* ---- A copy of the install's files ----------------------------------- */

typedef struct {
    const char *src;
    const char *dst;
    bool        recurse;
    const char *exeName;  /* not NULL: only it and the DLLs */
    bool        ok;
} CopyTree;

bool botHostChildCopyWanted(const char *name, const char *exeName) {
    size_t n;
    if (name == NULL) return false;
    if (exeName != NULL && SDL_strcasecmp(name, exeName) == 0) return true;
    n = strlen(name);
    return n > 4 && SDL_strcasecmp(name + n - 4, ".dll") == 0;
}

/* Sets a file's modify time (SDL_Time, ns since 1970). */
static bool setModifyTime(const char *path, SDL_Time t) {
#ifdef _WIN32
    wchar_t wpath[1100];
    HANDLE h;
    ULARGE_INTEGER u;
    FILETIME ft;
    BOOL ok;
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath,
                            (int)(sizeof(wpath) / sizeof(wpath[0]))) == 0) {
        return false;
    }
    h = CreateFileW(wpath, FILE_WRITE_ATTRIBUTES,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    /* FILETIME: 100 ns since 1601. */
    u.QuadPart = (ULONGLONG)(t / 100) + 116444736000000000ull;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    ok = SetFileTime(h, NULL, NULL, &ft);
    CloseHandle(h);
    return ok != 0;
#else
    struct timespec ts[2];
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = (time_t)(t / 1000000000);
    ts[1].tv_nsec = (long)(t % 1000000000);
    return utimensat(AT_FDCWD, path, ts, 0) == 0;
#endif
}

/* True when the copy at to is the source file si describes: the same
 * size and the same modify time (the copy takes the source's time). */
static bool copyIsCurrent(const char *to, const SDL_PathInfo *si) {
    SDL_PathInfo di;
    return SDL_GetPathInfo(to, &di) && di.type == SDL_PATHTYPE_FILE &&
           di.size == si->size && di.modify_time == si->modify_time;
}

/* Copies from to to through a temporary file of this process, then a
 * rename, so no child of another game starts a half-written file. The
 * copy takes the source's modify time. */
static bool copyFile(const char *from, const char *to,
                     const SDL_PathInfo *si) {
    SDL_IOStream *in = SDL_IOFromFile(from, "rb");
    SDL_IOStream *out;
    char buf[65536], tmp[1100];
    bool ok = true;
    if (in == NULL) return false;
    SDL_snprintf(tmp, sizeof(tmp), "%s.%u.tmp", to, childGetPid());
    out = SDL_IOFromFile(tmp, "wb");
    if (out == NULL) {
        SDL_CloseIO(in);
        return false;
    }
    for (;;) {
        size_t n = SDL_ReadIO(in, buf, sizeof(buf));
        if (n == 0) break;
        if (SDL_WriteIO(out, buf, n) != n) {
            ok = false;
            break;
        }
    }
    SDL_CloseIO(in);
    if (!SDL_CloseIO(out)) ok = false;
    if (ok && !setModifyTime(tmp, si->modify_time)) ok = false;
    if (ok && !SDL_RenamePath(tmp, to)) {
        /* Another game may have put the same file there first (or runs
         * the old one): that copy counts when it is current. */
        ok = copyIsCurrent(to, si);
    }
    (void)SDL_RemovePath(tmp);
    return ok;
}

/* Removes path and, for a folder, all in it. */
static bool removeTree(const char *path);

typedef struct {
    const char *base;
    bool        ok;
} RemoveTree;

static SDL_EnumerationResult SDLCALL removeOne(void *ud, const char *dir,
                                               const char *name) {
    RemoveTree *rt = (RemoveTree *)ud;
    char p[1100];
    (void)dir;
    if (SDL_strcmp(name, ".") == 0 || SDL_strcmp(name, "..") == 0) {
        return SDL_ENUM_CONTINUE;
    }
    SDL_snprintf(p, sizeof(p), "%s/%s", rt->base, name);
    if (!removeTree(p)) rt->ok = false;
    return SDL_ENUM_CONTINUE;
}

static bool removeTree(const char *path) {
    SDL_PathInfo pi;
    RemoveTree rt;
    if (!SDL_GetPathInfo(path, &pi)) return true;
    rt.base = path;
    rt.ok = true;
    if (pi.type == SDL_PATHTYPE_DIRECTORY) {
        (void)SDL_EnumerateDirectory(path, removeOne, &rt);
    }
    if (!SDL_RemovePath(path)) rt.ok = false;
    return rt.ok;
}

typedef struct {
    const char *src;
    const char *dst;
    bool        ok;
} PruneTree;

/* An entry of the copy with no source entry of the same name and kind is
 * removed: a brain file taken out of the install leaves the copy too. */
static SDL_EnumerationResult SDLCALL pruneOne(void *ud, const char *dir,
                                              const char *name) {
    PruneTree *pt = (PruneTree *)ud;
    char from[1100], to[1100];
    SDL_PathInfo si, di;
    size_t n;
    (void)dir;
    if (SDL_strcmp(name, ".") == 0 || SDL_strcmp(name, "..") == 0) {
        return SDL_ENUM_CONTINUE;
    }
    /* Another game's temporary file: not this copy's to remove. */
    n = strlen(name);
    if (n > 4 && SDL_strcmp(name + n - 4, ".tmp") == 0) {
        return SDL_ENUM_CONTINUE;
    }
    SDL_snprintf(from, sizeof(from), "%s/%s", pt->src, name);
    SDL_snprintf(to, sizeof(to), "%s/%s", pt->dst, name);
    if (!SDL_GetPathInfo(to, &di)) return SDL_ENUM_CONTINUE;
    if (SDL_GetPathInfo(from, &si) && si.type == di.type) {
        return SDL_ENUM_CONTINUE;
    }
    if (!removeTree(to)) pt->ok = false;
    return SDL_ENUM_CONTINUE;
}

static SDL_EnumerationResult SDLCALL copyOne(void *ud, const char *dir,
                                             const char *name) {
    CopyTree *ct = (CopyTree *)ud;
    char from[1024], to[1024];
    SDL_PathInfo si;
    (void)dir;
    if (SDL_strcmp(name, ".") == 0 || SDL_strcmp(name, "..") == 0) {
        return SDL_ENUM_CONTINUE;
    }
    SDL_snprintf(from, sizeof(from), "%s/%s", ct->src, name);
    SDL_snprintf(to, sizeof(to), "%s/%s", ct->dst, name);
    if (!SDL_GetPathInfo(from, &si)) return SDL_ENUM_CONTINUE;
    if (si.type == SDL_PATHTYPE_DIRECTORY) {
        if (ct->exeName == NULL && ct->recurse &&
            !botHostChildCopyTree(from, to, true)) {
            ct->ok = false;
        }
        return SDL_ENUM_CONTINUE;
    }
    if (si.type != SDL_PATHTYPE_FILE) return SDL_ENUM_CONTINUE;
    if (ct->exeName != NULL && !botHostChildCopyWanted(name, ct->exeName)) {
        return SDL_ENUM_CONTINUE;
    }
    /* Reused only when it is the same file: the same size and the same
     * time (an installer may put back a file of the same size with an
     * older time). */
    if (copyIsCurrent(to, &si)) return SDL_ENUM_CONTINUE;
    if (!copyFile(from, to, &si)) ct->ok = false;
    return SDL_ENUM_CONTINUE;
}

bool botHostChildCopyTree(const char *src, const char *dst, bool recurse) {
    CopyTree ct;
    PruneTree pt;
    SDL_PathInfo si;
    if (src == NULL || dst == NULL) return false;
    if (!SDL_GetPathInfo(src, &si) || si.type != SDL_PATHTYPE_DIRECTORY) {
        return false;
    }
    if (!SDL_CreateDirectory(dst)) return false;
    /* First what the source no longer has, then the copy. */
    pt.src = src;
    pt.dst = dst;
    pt.ok = true;
    (void)SDL_EnumerateDirectory(dst, pruneOne, &pt);
    ct.src = src;
    ct.dst = dst;
    ct.recurse = recurse;
    ct.exeName = NULL;
    ct.ok = pt.ok;
    if (!SDL_EnumerateDirectory(src, copyOne, &ct)) return false;
    return ct.ok;
}

bool botHostChildCopyProgramFiles(const char *src, const char *dst,
                                  const char *exeName) {
    CopyTree ct;
    if (src == NULL || dst == NULL || exeName == NULL) return false;
    if (!SDL_CreateDirectory(dst)) return false;
    ct.src = src;
    ct.dst = dst;
    ct.recurse = false;
    ct.exeName = exeName;
    ct.ok = true;
    if (!SDL_EnumerateDirectory(src, copyOne, &ct)) return false;
    return ct.ok;
}

/* ---- The failure rule and the environment ---------------------------- */

BotHostChildStart botHostChildFailRule(BotHostChildFail f, bool sandbox) {
    /* No brain runs without the OS sandbox unless the user switched the
     * sandbox off: so in the sandbox, every failure means no bots. */
    if (sandbox) return BOT_HOST_CHILD_START_NO_BOTS;
    if (f == BOT_HOST_CHILD_FAIL_RESTART_LIMIT) {
        return BOT_HOST_CHILD_START_NO_BOTS;
    }
    return BOT_HOST_CHILD_START_INPROC;
}

bool botHostChildEnvKeep(const char *entry) {
    static const char *const names[] = {
        "SystemRoot", "windir", "SystemDrive", "NUMBER_OF_PROCESSORS",
        "PROCESSOR_ARCHITECTURE", "PROCESSOR_IDENTIFIER", "PROCESSOR_LEVEL",
        "PROCESSOR_REVISION", "LANG", "LANGUAGE", "TZ",
    };
    const char *eq;
    size_t n, i;
    if (entry == NULL) return false;
    eq = strchr(entry, '=');
    /* Windows keeps "=C:=C:\..." entries (the drives' folders): no name. */
    if (eq == NULL || eq == entry) return false;
    n = (size_t)(eq - entry);
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strlen(names[i]) == n && SDL_strncasecmp(entry, names[i], n) == 0) {
            return true;
        }
    }
    if (n > 3 && SDL_strncasecmp(entry, "LC_", 3) == 0) return true;
    if (n > 8 && SDL_strncasecmp(entry, "WINBOLO_", 8) == 0) return true;
    return false;
}

int botHostDsChildMax(void) {
    return BOT_HOST_MAX_AUTO;
}

BotHostDsWhere botHostDsChildWhere(const BotHostDsChildIn *in,
                                   const char **why) {
    const char *w = NULL;
    BotHostDsWhere where = BOT_HOST_DS_CHILD;
    if (in == NULL) {
        w = "no settings";
        where = BOT_HOST_DS_INPROC;
    } else if (in->inProcessAsked) {
        w = "-bots-in-process";
        where = BOT_HOST_DS_INPROC;
    } else if (in->brainDebug) {
        w = "-brain-debug records the brains in the server's process";
        where = BOT_HOST_DS_INPROC;
    } else if (in->repeatable) {
        w = "-seed, -brain-lua-seed and -brain-no-budget-kill ask for a "
            "repeatable game, and a game with the child is not repeatable";
        where = BOT_HOST_DS_INPROC;
    } else if (in->allowUnsafe) {
        w = "-allow-unsafe-brains: the child runs its brains only in the "
            "Lua sandbox";
        where = BOT_HOST_DS_INPROC;
    } else if (in->tried) {
        switch (in->start) {
        case BOT_HOST_CHILD_STARTED:
            where = BOT_HOST_DS_CHILD;
            break;
        case BOT_HOST_CHILD_START_WAIT:
            where = BOT_HOST_DS_WAIT;
            break;
        case BOT_HOST_CHILD_START_INPROC:
        case BOT_HOST_CHILD_START_NO_BOTS:
        default:
            w = "the child or its sandbox cannot start";
            where = BOT_HOST_DS_INPROC;
            break;
        }
    }
    if (why != NULL) *why = w;
    return where;
}

bool botHostChildStatusLate(uint32_t lastMs, uint32_t nowMs) {
    return (uint32_t)(nowMs - lastMs) >= BOT_HOST_CHILD_STATUS_WAIT_MS;
}

bool botHostDsChildUnlinkedStep(BotHostDsUnlinked *u, bool linked,
                                uint32_t nowMs) {
    if (u == NULL) return false;
    if (linked) {
        u->unlinked = false;
        return false;
    }
    if (!u->unlinked) {
        u->unlinked = true;
        u->sinceMs = nowMs;
        return false;
    }
    return (uint32_t)(nowMs - u->sinceMs) >= BOT_HOST_DS_CHILD_UNLINKED_MS;
}

void botHostChildStallInit(BotHostChildStall *s) {
    if (s == NULL) return;
    memset(s, 0, sizeof(*s));
}

bool botHostChildStallStep(BotHostChildStall *s, uint32_t progress,
                           uint32_t passMs) {
    if (s == NULL) return false;
    if (!s->have || progress != s->progress) {
        s->have = true;
        s->progress = progress;
        s->stillMs = 0;
        return false;
    }
    if (passMs > BOT_HOST_CHILD_STALL_PASS_MS) {
        passMs = BOT_HOST_CHILD_STALL_PASS_MS;
    }
    s->stillMs += passMs;
    if (s->stillMs > BOT_HOST_CHILD_STALL_MS) s->stillMs = BOT_HOST_CHILD_STALL_MS;
    return s->stillMs >= BOT_HOST_CHILD_STALL_MS;
}
