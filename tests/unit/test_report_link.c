/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Tests for the report form's address in src/client_frontend/report_link.c:
 * the form's own example, percent-encoding of names, the server parameter
 * (key, IPv6 host:port, none), the version's allowed characters, the length
 * limit shortening the map name at a character boundary, and the time text.
 */

#include "test_harness.h"

#include <string.h>

#include "client_frontend/report_link.h"

/* 2026-12-10T14:32:05Z */
#define EXAMPLE_TIME ((int64_t)1796913125)
#define EXAMPLE_KEY  "0123456789abcdef0123456789abcdef"

static ReportLinkFields exampleFields(void) {
    ReportLinkFields f;
    memset(&f, 0, sizeof(f));
    f.player = "Rival";
    f.verified = true;
    f.serverKey = EXAMPLE_KEY;
    f.serverHostPort = "game.example.org:27500";
    f.map = "Everard Island";
    f.when = EXAMPLE_TIME;
    f.platform = "deck";
    f.version = "1.2.3";
    f.reason = REPORT_REASON_CHAT;
    return f;
}

int run_report_link_example(void) {
    ReportLinkFields f = exampleFields();
    char url[REPORT_LINK_BUF_SIZE];
    const size_t n = reportLinkBuild(&f, url, sizeof(url));
    const char *want =
        "https://www.winbolo.net/report?player=Rival&verified=1"
        "&server=" EXAMPLE_KEY "&map=Everard%20Island"
        "&time=2026-12-10T14%3A32%3A05Z&platform=deck&version=1.2.3"
        "&reason=chat";
    UT_ASSERT_MSG(strcmp(url, want) == 0, "got %s", url);
    UT_ASSERT(n == strlen(want));

    /* Each reason has its word; no reason leaves the parameter out. */
    static const struct { ReportReason r; const char *tail; } reasons[] = {
        { REPORT_REASON_VOICE, "&reason=voice" },
        { REPORT_REASON_NAME, "&reason=name" },
        { REPORT_REASON_CHEATING, "&reason=cheating" },
        { REPORT_REASON_OTHER, "&reason=other" },
    };
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
        f.reason = reasons[i].r;
        reportLinkBuild(&f, url, sizeof(url));
        const size_t tl = strlen(reasons[i].tail);
        UT_ASSERT_MSG(strlen(url) > tl &&
                      strcmp(url + strlen(url) - tl, reasons[i].tail) == 0,
                      "got %s", url);
    }
    f.reason = REPORT_REASON_NONE;
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "reason=") == NULL);

    /* Unverified. */
    f.verified = false;
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "&verified=0&") != NULL);
    return 0;
}

int run_report_link_encoding(void) {
    ReportLinkFields f = exampleFields();
    char url[REPORT_LINK_BUF_SIZE];

    /* Spaces, the query's own characters and a hash are all encoded, so a
     * name cannot add or end a parameter. */
    f.player = "A b&c=d#e?f+g/h%";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "?player=A%20b%26c%3Dd%23e%3Ff%2Bg%2Fh%25&verified=")
                  != NULL, "got %s", url);

    /* Unreserved characters stay as they are. */
    f.player = "Az09-._~";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "?player=Az09-._~&") != NULL, "got %s", url);

    /* Non-ASCII goes as its UTF-8 bytes: e-acute, a CJK character and an
     * emoji (four bytes). */
    f.player = "Jos\xc3\xa9 \xe6\x88\xa6 \xf0\x9f\x9a\x80";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "?player=Jos%C3%A9%20%E6%88%A6%20%F0%9F%9A%80&")
                  != NULL, "got %s", url);

    /* The map name is encoded the same way. */
    f.map = "Fort & Bay #2";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "&map=Fort%20%26%20Bay%20%232&") != NULL,
                  "got %s", url);

    /* An empty or missing name leaves an empty value, not a broken one. */
    f.player = NULL;
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "?player=&verified=1") != NULL, "got %s", url);
    return 0;
}

int run_report_link_server(void) {
    ReportLinkFields f = exampleFields();
    char url[REPORT_LINK_BUF_SIZE];

    /* A key in capitals goes lowercased. */
    f.serverKey = "0123456789ABCDEF0123456789ABCDEF";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "&server=" EXAMPLE_KEY "&") != NULL, "got %s", url);

    /* No key: host:port, its colon encoded. */
    f.serverKey = "";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "&server=game.example.org%3A27500&") != NULL,
                  "got %s", url);

    /* Not a key (wrong length, not hex): host:port is used instead. */
    f.serverKey = "0123456789abcdef0123456789abcde";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "&server=game.example.org%3A27500&") != NULL);
    f.serverKey = "0123456789abcdef0123456789abcdeg";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "&server=game.example.org%3A27500&") != NULL);
    f.serverKey = EXAMPLE_KEY "0";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "&server=game.example.org%3A27500&") != NULL);

    /* IPv4 and bracketed IPv6. */
    f.serverKey = NULL;
    f.serverHostPort = "192.0.2.7:27500";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "&server=192.0.2.7%3A27500&") != NULL, "got %s", url);
    f.serverHostPort = "[2001:db8::1]:27500";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "&server=%5B2001%3Adb8%3A%3A1%5D%3A27500&") != NULL,
                  "got %s", url);

    /* A single-player game: no server parameter at all. */
    f.serverHostPort = "";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "server=") == NULL, "got %s", url);
    UT_ASSERT(strstr(url, "&verified=1&map=Everard%20Island&") != NULL);
    f.serverHostPort = NULL;
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "server=") == NULL);

    UT_ASSERT(reportLinkServerKeyValid(EXAMPLE_KEY));
    UT_ASSERT(!reportLinkServerKeyValid(NULL));
    UT_ASSERT(!reportLinkServerKeyValid(""));
    return 0;
}

int run_report_link_version(void) {
    char v[REPORT_LINK_VERSION_MAX + 1];

    reportLinkCleanVersion("1.2.3-beta+5 (git_ab12)", v, sizeof(v));
    UT_ASSERT_MSG(strcmp(v, "1.2.3-beta+5 (git_ab12)") == 0, "got %s", v);

    /* Characters the form does not take are dropped. */
    reportLinkCleanVersion("2.2.1a/<x>&y=z#\"\xc3\xa9", v, sizeof(v));
    UT_ASSERT_MSG(strcmp(v, "2.2.1axyz") == 0, "got %s", v);

    /* At most 40 characters. */
    reportLinkCleanVersion("0123456789012345678901234567890123456789ABCDEF",
                           v, sizeof(v));
    UT_ASSERT(strlen(v) == REPORT_LINK_VERSION_MAX);
    UT_ASSERT(strcmp(v, "0123456789012345678901234567890123456789") == 0);

    reportLinkCleanVersion(NULL, v, sizeof(v));
    UT_ASSERT(v[0] == '\0');

    /* In the address: the space and plus are encoded; nothing else of the
     * version's set needs it except the brackets. */
    ReportLinkFields f = exampleFields();
    f.version = "1.2 (b+1)_x;drop";
    char url[REPORT_LINK_BUF_SIZE];
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT_MSG(strstr(url, "&version=1.2%20%28b%2B1%29_xdrop&") != NULL,
                  "got %s", url);

    /* A version with nothing left leaves the parameter out. */
    f.version = "&&&";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "version=") == NULL);
    return 0;
}

int run_report_link_length_cap(void) {
    ReportLinkFields f = exampleFields();
    char url[REPORT_LINK_BUF_SIZE];

    /* A map name of 1,000 two-byte characters (6 encoded characters each)
     * cannot fit: it is shortened, the rest of the address is whole, and the
     * cut is between characters, never inside one. */
    static char map[2001];
    for (int i = 0; i < 1000; i++) {
        map[i * 2] = (char)0xC3;
        map[i * 2 + 1] = (char)0xA9;
    }
    map[2000] = '\0';
    f.map = map;
    const size_t n = reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(n > 0 && n <= REPORT_LINK_MAX_LEN);
    UT_ASSERT(strlen(url) == n);
    UT_ASSERT(strstr(url, "&time=2026-12-10T14%3A32%3A05Z&platform=deck"
                          "&version=1.2.3&reason=chat") != NULL);
    const char *m = strstr(url, "&map=");
    const char *t = strstr(url, "&time=");
    UT_ASSERT(m && t && t > m);
    const size_t mapEnc = (size_t)(t - (m + 5));
    UT_ASSERT_MSG(mapEnc % 6 == 0, "map cut inside a character: %u",
                  (unsigned)mapEnc);
    /* Within one character of the limit: nothing more would have fitted. */
    UT_ASSERT_MSG(n + 6 > REPORT_LINK_MAX_LEN, "length %u", (unsigned)n);

    /* A long ASCII name is cut to the exact limit. */
    static char longMap[3000];
    memset(longMap, 'm', sizeof(longMap) - 1);
    longMap[sizeof(longMap) - 1] = '\0';
    f.map = longMap;
    UT_ASSERT(reportLinkBuild(&f, url, sizeof(url)) == REPORT_LINK_MAX_LEN);

    /* A short name is untouched. */
    f.map = "Everard Island";
    reportLinkBuild(&f, url, sizeof(url));
    UT_ASSERT(strstr(url, "&map=Everard%20Island&") != NULL);

    /* A smaller buffer shortens the map to fit it instead. */
    char small[200];
    f.map = longMap;
    const size_t ns = reportLinkBuild(&f, small, sizeof(small));
    UT_ASSERT(ns == sizeof(small) - 1 && strlen(small) == ns);
    UT_ASSERT(strstr(small, "&reason=chat") != NULL);

    /* A buffer too small for even the address without the map: "". */
    char tiny[40];
    UT_ASSERT(reportLinkBuild(&f, tiny, sizeof(tiny)) == 0);
    UT_ASSERT(tiny[0] == '\0');
    return 0;
}

int run_report_link_time(void) {
    char t[REPORT_LINK_TIME_SIZE];
    reportLinkFormatTime(EXAMPLE_TIME, t);
    UT_ASSERT_MSG(strcmp(t, "2026-12-10T14:32:05Z") == 0, "got %s", t);
    reportLinkFormatTime(0, t);
    UT_ASSERT_MSG(strcmp(t, "1970-01-01T00:00:00Z") == 0, "got %s", t);
    /* A leap day, and the day after one. */
    reportLinkFormatTime(951868799, t);
    UT_ASSERT_MSG(strcmp(t, "2000-02-29T23:59:59Z") == 0, "got %s", t);
    reportLinkFormatTime(1709251200, t);
    UT_ASSERT_MSG(strcmp(t, "2024-03-01T00:00:00Z") == 0, "got %s", t);
    /* 2100 is not a leap year. */
    reportLinkFormatTime(4107585600LL, t);
    UT_ASSERT_MSG(strcmp(t, "2100-03-01T12:00:00Z") == 0, "got %s", t);

    /* The platform words. */
    const char *p = reportLinkPlatform(false);
    UT_ASSERT(strcmp(p, "windows") == 0 || strcmp(p, "mac") == 0 ||
              strcmp(p, "linux") == 0);
    UT_ASSERT(strcmp(reportLinkPlatform(true), "deck") == 0);
    return 0;
}
