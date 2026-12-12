/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * report_link.c - the address of WinBolo.net's report form, with the player
 * and the game filled in. See report_link.h.
 */

#include "report_link.h"

#include <stdio.h>
#include <string.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

/* ---- Percent-encoding ----------------------------------------------------- */

/* RFC 3986's unreserved characters: the only ones written as they are. */
static bool isUnreserved(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
           c == '~';
}

/* Characters byte `c` takes once encoded. */
static size_t encodedByteLen(unsigned char c) {
    return isUnreserved(c) ? 1u : 3u;
}

/* Characters `s` (n bytes) takes once encoded. */
static size_t encodedLen(const char *s, size_t n) {
    size_t len = 0;
    for (size_t i = 0; i < n; i++) len += encodedByteLen((unsigned char)s[i]);
    return len;
}

/* Bytes in the UTF-8 character starting at s[0], of the n left: the lead
 * byte and the continuation bytes (10xxxxxx) after it. A stray continuation
 * byte counts as a character of its own. */
static size_t utf8CharLen(const char *s, size_t n) {
    size_t len = 1;
    while (len < n && (((unsigned char)s[len]) & 0xC0u) == 0x80u) len++;
    return len;
}

/* Bytes of `s` (n bytes) that fit in `room` encoded characters, cut at a
 * UTF-8 character boundary. */
static size_t utf8FitBytes(const char *s, size_t n, size_t room) {
    size_t used = 0;
    size_t i = 0;
    while (i < n) {
        const size_t clen = utf8CharLen(s + i, n - i);
        const size_t elen = encodedLen(s + i, clen);
        if (used + elen > room) break;
        used += elen;
        i += clen;
    }
    return i;
}

/* A growing string in a fixed buffer. Writes stop at the buffer's end; ok
 * goes false when anything was cut. */
typedef struct {
    char  *buf;
    size_t cap;   /* bytes, NUL included */
    size_t len;
    bool   ok;
} LinkOut;

static void outByte(LinkOut *o, char c) {
    if (o->len + 1 >= o->cap) {
        o->ok = false;
        return;
    }
    o->buf[o->len++] = c;
    o->buf[o->len] = '\0';
}

static void outText(LinkOut *o, const char *s) {
    for (; *s; s++) outByte(o, *s);
}

static void outEncoded(LinkOut *o, const char *s, size_t n) {
    static const char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s[i];
        if (isUnreserved(c)) {
            outByte(o, (char)c);
        } else {
            outByte(o, '%');
            outByte(o, hex[c >> 4]);
            outByte(o, hex[c & 0x0Fu]);
        }
    }
}

/* "&name=" (or "?name=" for the first) and the value, encoded. */
static void outParam(LinkOut *o, bool *first, const char *name,
                     const char *value, size_t valueLen) {
    outByte(o, *first ? '?' : '&');
    *first = false;
    outText(o, name);
    outByte(o, '=');
    outEncoded(o, value, valueLen);
}

/* ---- The fields ----------------------------------------------------------- */

bool reportLinkServerKeyValid(const char *key) {
    if (!key) return false;
    size_t n = 0;
    for (; key[n]; n++) {
        const char c = key[n];
        const bool hexDigit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                              (c >= 'A' && c <= 'F');
        if (!hexDigit || n >= 32) return false;
    }
    return n == 32;
}

void reportLinkCleanVersion(const char *in, char *out, size_t outSize) {
    if (!out || outSize == 0) return;
    size_t n = 0;
    if (in) {
        for (; *in && n < REPORT_LINK_VERSION_MAX && n + 1 < outSize; in++) {
            const char c = *in;
            const bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                              (c >= '0' && c <= '9') || c == '.' || c == '-' ||
                              c == '+' || c == '_' || c == '(' || c == ')' ||
                              c == ' ';
            if (keep) out[n++] = c;
        }
    }
    out[n] = '\0';
}

void reportLinkFormatTime(int64_t when, char out[REPORT_LINK_TIME_SIZE]) {
    /* Days and seconds into the day, the day counted from 1970-01-01, then
     * the civil date from the day count (Howard Hinnant's days_from_civil
     * run backwards): no gmtime, so no thread or platform differences. */
    int64_t days = when / 86400;
    int64_t secs = when % 86400;
    if (secs < 0) {
        secs += 86400;
        days -= 1;
    }
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    const int64_t day = doy - (153 * mp + 2) / 5 + 1;
    const int64_t month = mp < 10 ? mp + 3 : mp - 9;
    const int64_t year = yoe + era * 400 + (month <= 2 ? 1 : 0);
    if (year < 0 || year > 9999) {
        snprintf(out, REPORT_LINK_TIME_SIZE, "1970-01-01T00:00:00Z");
        return;
    }
    /* Written through a buffer with room for any int, so the compiler can
     * see nothing is cut; the values above always make 20 characters. */
    char text[96];
    snprintf(text, sizeof(text), "%04d-%02d-%02dT%02d:%02d:%02dZ",
             (int)year, (int)month, (int)day, (int)(secs / 3600),
             (int)(secs / 60 % 60), (int)(secs % 60));
    memcpy(out, text, REPORT_LINK_TIME_SIZE - 1);
    out[REPORT_LINK_TIME_SIZE - 1] = '\0';
}

const char *reportLinkPlatform(bool steamDeck) {
#if defined(__EMSCRIPTEN__)
    (void)steamDeck;
    return "web";
#elif defined(__ANDROID__)
    (void)steamDeck;
    return "android";
#elif defined(__IPHONEOS__) || (defined(__APPLE__) && TARGET_OS_IOS)
    (void)steamDeck;
    return "ios";
#else
    if (steamDeck) return "deck";
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "mac";
#else
    return "linux";
#endif
#endif
}

const char *reportLinkReasonWord(ReportReason reason) {
    switch (reason) {
        case REPORT_REASON_CHAT:     return "chat";
        case REPORT_REASON_VOICE:    return "voice";
        case REPORT_REASON_NAME:     return "name";
        case REPORT_REASON_CHEATING: return "cheating";
        case REPORT_REASON_OTHER:    return "other";
        case REPORT_REASON_NONE:
        default:                     return NULL;
    }
}

/* ---- The address ---------------------------------------------------------- */

static size_t safeLen(const char *s) {
    return s ? strlen(s) : 0;
}

/* Writes the address with `mapBytes` bytes of the map name into o. */
static void writeLink(LinkOut *o, const ReportLinkFields *f,
                      const char *server, const char *version,
                      const char *timeText, size_t mapBytes) {
    bool first = true;
    outText(o, REPORT_LINK_BASE);
    const char *player = f->player ? f->player : "";
    outParam(o, &first, "player", player, strlen(player));
    outParam(o, &first, "verified", f->verified ? "1" : "0", 1);
    if (server[0] != '\0') {
        outParam(o, &first, "server", server, strlen(server));
    }
    outParam(o, &first, "map", f->map ? f->map : "", mapBytes);
    outParam(o, &first, "time", timeText, strlen(timeText));
    if (f->platform && f->platform[0] != '\0') {
        outParam(o, &first, "platform", f->platform, strlen(f->platform));
    }
    if (version[0] != '\0') {
        outParam(o, &first, "version", version, strlen(version));
    }
    const char *reason = reportLinkReasonWord(f->reason);
    if (reason) {
        outParam(o, &first, "reason", reason, strlen(reason));
    }
}

size_t reportLinkBuild(const ReportLinkFields *f, char *out, size_t outSize) {
    if (!out || outSize == 0) return 0;
    out[0] = '\0';
    if (!f) return 0;

    /* The server: the key, lowercased, when it is one; else host:port. */
    char server[300];
    server[0] = '\0';
    if (reportLinkServerKeyValid(f->serverKey)) {
        for (size_t i = 0; i < 32; i++) {
            char c = f->serverKey[i];
            if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
            server[i] = c;
        }
        server[32] = '\0';
    } else if (f->serverHostPort) {
        snprintf(server, sizeof(server), "%s", f->serverHostPort);
    }

    char version[REPORT_LINK_VERSION_MAX + 1];
    reportLinkCleanVersion(f->version, version, sizeof(version));

    char timeText[REPORT_LINK_TIME_SIZE];
    reportLinkFormatTime(f->when, timeText);

    /* Measure the address without the map name, then give the map what is
     * left of the length limit (and of the buffer), cut at a character. */
    char scratch[REPORT_LINK_BUF_SIZE];
    LinkOut measured = { scratch, sizeof(scratch), 0, true };
    writeLink(&measured, f, server, version, timeText, 0);
    size_t limit = REPORT_LINK_MAX_LEN;
    if (outSize - 1 < limit) limit = outSize - 1;
    if (!measured.ok || measured.len > limit) return 0;

    const char *map = f->map ? f->map : "";
    const size_t mapBytes = utf8FitBytes(map, safeLen(map), limit - measured.len);

    LinkOut o = { out, outSize, 0, true };
    writeLink(&o, f, server, version, timeText, mapBytes);
    if (!o.ok) {
        out[0] = '\0';
        return 0;
    }
    return o.len;
}
