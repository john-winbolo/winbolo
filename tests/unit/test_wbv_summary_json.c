/*
 * wbvsummary's JSON (src/logviewer/lv_summary.c, docs/summary-format.md).
 *
 * wbvsummary_goldens runs every recording in tests/fixtures/wbv through
 * lvSummaryRun, pretty-printed, and requires summary.json and tracks.json to
 * match the committed <name>.summary.json and <name>.tracks.json byte for
 * byte. wbvsummary_capture rewrites them and is dispatch-only:
 *
 *   WB_WBV_FIXTURE_DIR=tests/fixtures/wbv \
 *       ./WinBoloUnitTests --test wbvsummary_capture
 *
 * The others:
 *   wbvsummary_determinism  each recording twice gives the same bytes;
 *   wbvsummary_privacy      a version 0 recording built from spectator_v1.wbv
 *                           whose join records carry an IP address, and
 *                           every fixture, give no trace of the address;
 *   wbvsummary_map_hash     --map on each fixture's map file gives the
 *                           canon_hash of the round recorded on it, and the
 *                           map in tracks.json hashes the same;
 *   wbvsummary_limits       a log.dat declared past the limit, and one whose
 *                           stream inflates past what it declares, both
 *                           give LV_SUMMARY_ERR_LIMIT;
 *   wbvsummary_truncated    a recording cut off part way still gives a
 *                           summary, marked "truncated";
 *   wbvsummary_rejects      not a zip, no log.dat, no WBOLOMOV, a version
 *                           byte of 4.
 *
 * Every scratch file is written in the working directory and removed.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "unzip.h"
#include "zip.h"
#include "zlib.h"

#include "lv_global.h"
#include "backend.h"
#include "logviewer.h"
#include "blocks.h"
#include "lv_log.h"
#include "lv_summary.h"
#include "test_harness.h"

#ifndef WB_WBV_FIXTURE_DIR
#define WB_WBV_FIXTURE_DIR "tests/fixtures/wbv"
#endif
#ifndef WB_BASELINE_MAPS_DIR
#define WB_BASELINE_MAPS_DIR "tests/baseline/maps"
#endif

/* Each fixture, and the map file its round was started from. */
static const struct {
    const char *name;
    const char *map;
} s_fixtures[] = {
    { "road_spit_shell_open",    "Road Spit Minefield.map" },
    { "boat_bank_road_fast",     "Boat Bank.map" },
    { "builder_yard_pill_place", "Builder Yard.map" },
    { "spectator_v1",            "Everard Island.map" },
    { "spectator_v2",            "Everard Island.map" },
    /* Four bots in two teams and a player who leaves and comes back:
       kills, captures, a steal, builders lost and a pause. */
    { "ds_teams_record",         "Everard Island.map" },
};
#define NUM_FIXTURES (sizeof(s_fixtures) / sizeof(s_fixtures[0]))

static const char *fixtureDir(void) {
    const char *dir = getenv("WB_WBV_FIXTURE_DIR");
    if (dir == NULL || dir[0] == '\0') {
        dir = WB_WBV_FIXTURE_DIR;
    }
    return dir;
}

static char *readAll(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    long sz;
    char *buf;
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) {
        fclose(f);
        return NULL;
    }
    buf = (char *) malloc((size_t) sz + 1);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t) sz, f) != (size_t) sz) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    buf[sz] = '\0';
    *len = (size_t) sz;
    return buf;
}

static bool writeAll(const char *path, const void *p, size_t n) {
    FILE *f = fopen(path, "wb");
    bool ok;
    if (f == NULL) {
        return false;
    }
    ok = fwrite(p, 1, n, f) == n;
    if (fclose(f) != 0) {
        ok = false;
    }
    return ok;
}

static void testOptions(LvSummaryOptions *opt, bool pretty) {
    memset(opt, 0, sizeof(*opt));
    opt->pretty = pretty;
    opt->wantTracks = true;
    opt->toolGit = "test";
}

/* Run the summary over the bytes of a file. */
static int runFile(const char *path, bool pretty, LvSummaryOutput *out) {
    LvSummaryOptions opt;
    size_t len = 0;
    char *bytes = readAll(path, &len);
    int rc;
    memset(out, 0, sizeof(*out));
    if (bytes == NULL) {
        return -1;
    }
    testOptions(&opt, pretty);
    rc = lvSummaryRun((const uint8_t *) bytes, len, &opt, out);
    free(bytes);
    return rc;
}

static void printDiff(const char *expected, const char *actual) {
    const char *e = expected;
    const char *a = actual;
    int shown = 0;
    fprintf(stderr, "--- expected\n+++ actual\n");
    while ((*e != '\0' || *a != '\0') && shown < 60) {
        const char *eEnd = strchr(e, '\n');
        const char *aEnd = strchr(a, '\n');
        size_t eLen = eEnd != NULL ? (size_t) (eEnd - e) : strlen(e);
        size_t aLen = aEnd != NULL ? (size_t) (aEnd - a) : strlen(a);
        if (!(*e != '\0' && *a != '\0' && eLen == aLen && memcmp(e, a, eLen) == 0)) {
            if (*e != '\0') fprintf(stderr, "-%.*s\n", (int) eLen, e);
            if (*a != '\0') fprintf(stderr, "+%.*s\n", (int) aLen, a);
            shown++;
        }
        e = *e != '\0' ? (eEnd != NULL ? eEnd + 1 : e + eLen) : e;
        a = *a != '\0' ? (aEnd != NULL ? aEnd + 1 : a + aLen) : a;
    }
}

/* A NULL document is compared as the empty text. */
static bool sameAsFile(const char *path, const char *actual, size_t actualLen) {
    size_t expectedLen = 0;
    char *expected = readAll(path, &expectedLen);
    bool same;
    if (expected == NULL) {
        fprintf(stderr, "missing %s: generate it with WB_WBV_FIXTURE_DIR=%s "
                        "./WinBoloUnitTests --test wbvsummary_capture\n",
                path, fixtureDir());
        return false;
    }
    if (actual == NULL) {
        actual = "";
        actualLen = 0;
    }
    same = expectedLen == actualLen && memcmp(expected, actual, actualLen) == 0;
    if (!same) {
        printDiff(expected, actual);
    }
    free(expected);
    return same;
}

int run_wbvsummary_goldens(void) {
    const char *dir = fixtureDir();
    size_t i;

    for (i = 0; i < NUM_FIXTURES; i++) {
        char path[512];
        LvSummaryOutput out;
        int rc;
        bool same;

        snprintf(path, sizeof(path), "%s/%s.wbv", dir, s_fixtures[i].name);
        rc = runFile(path, true, &out);
        UT_ASSERT_MSG(rc == LV_SUMMARY_OK, "%s: lvSummaryRun gave %d", path, rc);
        snprintf(path, sizeof(path), "%s/%s.summary.json", dir, s_fixtures[i].name);
        same = sameAsFile(path, out.summary, out.summaryLen);
        if (!same) {
            lvSummaryOutputFree(&out);
            UT_FAIL("summary.json of %s differs from %s", s_fixtures[i].name, path);
        }
        snprintf(path, sizeof(path), "%s/%s.tracks.json", dir, s_fixtures[i].name);
        same = sameAsFile(path, out.tracks, out.tracksLen);
        lvSummaryOutputFree(&out);
        UT_ASSERT_MSG(same, "tracks.json of %s differs from %s", s_fixtures[i].name, path);
    }
    return 0;
}

int run_wbvsummary_capture(void) {
    const char *dir = fixtureDir();
    size_t i;

    for (i = 0; i < NUM_FIXTURES; i++) {
        char path[512];
        LvSummaryOutput out;
        int rc;

        snprintf(path, sizeof(path), "%s/%s.wbv", dir, s_fixtures[i].name);
        rc = runFile(path, true, &out);
        UT_ASSERT_MSG(rc == LV_SUMMARY_OK, "%s: lvSummaryRun gave %d", path, rc);
        snprintf(path, sizeof(path), "%s/%s.summary.json", dir, s_fixtures[i].name);
        if (!writeAll(path, out.summary, out.summaryLen)) {
            lvSummaryOutputFree(&out);
            UT_FAIL("cannot write %s", path);
        }
        fprintf(stderr, "wbvsummary_capture: wrote %zu bytes -> %s\n", out.summaryLen, path);
        snprintf(path, sizeof(path), "%s/%s.tracks.json", dir, s_fixtures[i].name);
        if (!writeAll(path, out.tracks != NULL ? out.tracks : "",
                      out.tracks != NULL ? out.tracksLen : 0)) {
            lvSummaryOutputFree(&out);
            UT_FAIL("cannot write %s", path);
        }
        fprintf(stderr, "wbvsummary_capture: wrote %zu bytes -> %s\n", out.tracksLen, path);
        lvSummaryOutputFree(&out);
    }
    return 0;
}

int run_wbvsummary_determinism(void) {
    const char *dir = fixtureDir();
    size_t i;
    int pass;

    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < NUM_FIXTURES; i++) {
            char path[512];
            LvSummaryOutput a, b;
            bool same;

            snprintf(path, sizeof(path), "%s/%s.wbv", dir, s_fixtures[i].name);
            UT_ASSERT(runFile(path, pass == 1, &a) == LV_SUMMARY_OK);
            UT_ASSERT(runFile(path, pass == 1, &b) == LV_SUMMARY_OK);
            same = a.summaryLen == b.summaryLen &&
                   memcmp(a.summary, b.summary, a.summaryLen) == 0 &&
                   a.tracksLen == b.tracksLen &&
                   (a.tracksLen == 0 || memcmp(a.tracks, b.tracks, a.tracksLen) == 0);
            lvSummaryOutputFree(&a);
            lvSummaryOutputFree(&b);
            UT_ASSERT_MSG(same, "%s: two runs gave different output", s_fixtures[i].name);
        }
    }
    return 0;
}

/* --- Building recordings ------------------------------------------------ */

/* Inflate one member of a zip file. */
static uint8_t *unzipMember(const char *zipPath, const char *member, size_t *len) {
    unzFile zf = unzOpen(zipPath);
    unz_file_info info;
    uint8_t *buf;
    int got;

    *len = 0;
    if (zf == NULL) {
        return NULL;
    }
    if (unzLocateFile(zf, member, 0) != UNZ_OK ||
        unzGetCurrentFileInfo(zf, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK ||
        unzOpenCurrentFile(zf) != UNZ_OK) {
        unzClose(zf);
        return NULL;
    }
    buf = (uint8_t *) malloc(info.uncompressed_size + 1);
    if (buf == NULL) {
        unzCloseCurrentFile(zf);
        unzClose(zf);
        return NULL;
    }
    got = unzReadCurrentFile(zf, buf, (unsigned) info.uncompressed_size);
    unzCloseCurrentFile(zf);
    unzClose(zf);
    if (got != (int) info.uncompressed_size) {
        free(buf);
        return NULL;
    }
    *len = (size_t) got;
    return buf;
}

/* A zip holding one member, written to path. level 0 stores it. */
static bool zipOne(const char *path, const char *member, const void *data, size_t len,
                   int level) {
    zipFile zf = zipOpen(path, APPEND_STATUS_CREATE);
    zip_fileinfo zi;
    bool ok;
    if (zf == NULL) {
        return false;
    }
    memset(&zi, 0, sizeof(zi));
    ok = zipOpenNewFileInZip(zf, member, &zi, NULL, 0, NULL, 0, NULL,
                             level == 0 ? 0 : Z_DEFLATED, level) == ZIP_OK;
    if (ok) {
        ok = zipWriteInFileInZip(zf, data, (unsigned) len) == ZIP_OK;
        ok = (zipCloseFileInZip(zf) == ZIP_OK) && ok;
    }
    ok = (zipClose(zf, NULL) == ZIP_OK) && ok;
    return ok;
}

static int runBytes(const uint8_t *bytes, size_t len, size_t maxInflated,
                    LvSummaryOutput *out) {
    LvSummaryOptions opt;
    testOptions(&opt, false);
    opt.maxInflated = maxInflated;
    return lvSummaryRun(bytes, len, &opt, out);
}

static int runZip(const char *path, size_t maxInflated, LvSummaryOutput *out) {
    size_t len = 0;
    char *bytes = readAll(path, &len);
    int rc;
    memset(out, 0, sizeof(*out));
    if (bytes == NULL) {
        return -1;
    }
    rc = runBytes((const uint8_t *) bytes, len, maxInflated, out);
    free(bytes);
    return rc;
}

/* Where each log_PlayerJoined's payload starts in log.dat, and the key its
   bytes are XORed with, from a listener on the decoder. */
#define V0_JOINS_MAX 16
static struct {
    int    n;
    size_t pos[V0_JOINS_MAX];
    BYTE   key[V0_JOINS_MAX];
} s_joins;

static void joinListener(void *ctx, BYTE code, const BYTE *bytes, int len, int frameLen) {
    (void) ctx; (void) bytes; (void) len; (void) frameLen;
    if (code == log_PlayerJoined && s_joins.n < V0_JOINS_MAX) {
        s_joins.pos[s_joins.n] = lv_logGetCurrentPosition();
        s_joins.key[s_joins.n] = lv_blocksGetKey();
        s_joins.n++;
    }
}

static void findJoins(const char *wbvPath) {
    LvDecodeObserver obs;
    LogViewerState *lv;
    size_t len = 0;
    char *bytes = readAll(wbvPath, &len);

    memset(&s_joins, 0, sizeof(s_joins));
    if (bytes == NULL) {
        return;
    }
    memset(&obs, 0, sizeof(obs));
    obs.record = joinListener;
    lv = lv_decoderCreate(false);
    lv_screenSetHideLobby(0);
    lv_screenSetObserver(&obs);
    if (lv_screenLoadMapFromMemory((uint8_t *) bytes, len)) {
        lv->fastForwarding = TRUE;
        while (lv->isPlaying && lv->timeRunning + 20 <= lv->totalTimeMs + 60000) {
            lv_screenLogTick();
        }
    }
    lv_screenSetObserver(NULL);
    lv_decoderDestroy(lv);
}

/* The address in the hand-built version 0 recording. */
static const int kIp[4] = { 203, 0, 113, 77 };

/* Every run of digits in text, in order, as numbers; true when four in a
   row are the address, whatever lies between them. */
static bool hasFourNumbers(const char *text) {
    long nums[4] = { -1, -1, -1, -1 };
    const char *p = text;
    while (*p != '\0') {
        if (*p >= '0' && *p <= '9') {
            long v = 0;
            while (*p >= '0' && *p <= '9') {
                v = v * 10 + (*p - '0');
                if (v > 100000) v = 100000;
                p++;
            }
            nums[0] = nums[1];
            nums[1] = nums[2];
            nums[2] = nums[3];
            nums[3] = v;
            if (nums[0] == kIp[0] && nums[1] == kIp[1] && nums[2] == kIp[2] &&
                nums[3] == kIp[3]) {
                return true;
            }
        } else {
            p++;
        }
    }
    return false;
}

static int b64val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* Standard padded base64 into out (malloc'd). */
static uint8_t *b64decode(const char *s, size_t *len) {
    size_t n = strlen(s), o = 0, i;
    uint8_t *out = (uint8_t *) malloc(n / 4 * 3 + 3);
    *len = 0;
    if (out == NULL) {
        return NULL;
    }
    for (i = 0; i + 3 < n + 0 && i + 4 <= n; i += 4) {
        int a = b64val(s[i]), b = b64val(s[i + 1]);
        int c = s[i + 2] == '=' ? 0 : b64val(s[i + 2]);
        int d = s[i + 3] == '=' ? 0 : b64val(s[i + 3]);
        uint32_t v;
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            free(out);
            return NULL;
        }
        v = ((uint32_t) a << 18) | ((uint32_t) b << 12) | ((uint32_t) c << 6) | (uint32_t) d;
        out[o++] = (uint8_t) (v >> 16);
        if (s[i + 2] != '=') out[o++] = (uint8_t) (v >> 8);
        if (s[i + 3] != '=') out[o++] = (uint8_t) v;
    }
    *len = o;
    return out;
}

static bool bytesHaveIp(const uint8_t *b, size_t n) {
    size_t i;
    for (i = 0; i + 4 <= n; i++) {
        if (b[i] == kIp[0] && b[i + 1] == kIp[1] && b[i + 2] == kIp[2] && b[i + 3] == kIp[3]) {
            return true;
        }
    }
    return false;
}

/* The address as text, as four numbers, or as four bytes in a base64 field
   of tracks.json. */
static bool outputHasIp(const LvSummaryOutput *out) {
    if (out->summary != NULL && (strstr(out->summary, "203.0.113.77") != NULL ||
                                 hasFourNumbers(out->summary))) {
        return true;
    }
    if (out->tracks != NULL) {
        cJSON *t = cJSON_Parse(out->tracks);
        cJSON *tank;
        bool found = strstr(out->tracks, "203.0.113.77") != NULL || hasFourNumbers(out->tracks);
        if (t == NULL) {
            return true;   /* unreadable counts as a failure */
        }
        cJSON_ArrayForEach(tank, cJSON_GetObjectItem(t, "tanks")) {
            cJSON *xy = cJSON_GetObjectItem(tank, "xy_b64");
            size_t n = 0;
            uint8_t *raw = cJSON_IsString(xy) ? b64decode(xy->valuestring, &n) : NULL;
            if (raw != NULL && bytesHaveIp(raw, n)) found = true;
            free(raw);
        }
        {
            cJSON *bm = cJSON_GetObjectItem(cJSON_GetObjectItem(t, "map"), "bmap_b64");
            size_t n = 0;
            uint8_t *raw = cJSON_IsString(bm) ? b64decode(bm->valuestring, &n) : NULL;
            if (raw != NULL && bytesHaveIp(raw, n)) found = true;
            free(raw);
        }
        cJSON_Delete(t);
        return found;
    }
    return false;
}

int run_wbvsummary_privacy(void) {
    const char *dir = fixtureDir();
    char v0Path[1024];
    char v1Path[512];
    size_t logLen = 0, i;
    uint8_t *log;
    LvSummaryOutput out;
    int rc, j;
    cJSON *doc, *round, *pl;
    int joiners = 0;

    UT_ASSERT(utScratchPath(v0Path, sizeof(v0Path), "privacy_v0.wbv"));

    /* Version 0 is version 1 with the four bytes after the seat in each
       join record holding the player's address in place of the country,
       the account flags and the spare byte. Same length, same keys. */
    snprintf(v1Path, sizeof(v1Path), "%s/spectator_v1.wbv", dir);
    findJoins(v1Path);
    UT_ASSERT_MSG(s_joins.n > 0, "spectator_v1.wbv has no join record to put an address in");
    log = unzipMember(v1Path, "log.dat", &logLen);
    UT_ASSERT_MSG(log != NULL && logLen > 9, "cannot read log.dat from %s", v1Path);
    UT_ASSERT(log[8] == LOG_VERSION_V1);
    log[8] = LOG_VERSION_V0;
    for (j = 0; j < s_joins.n; j++) {
        size_t at = s_joins.pos[j] + 1;   /* past the seat */
        int k;
        if (at + 4 > logLen) {
            free(log);
            UT_FAIL("join record %d runs off the log", j);
        }
        for (k = 0; k < 4; k++) {
            log[at + (size_t) k] = (uint8_t) (kIp[k] ^ s_joins.key[j]);
        }
    }
    if (!zipOne(v0Path, "log.dat", log, logLen, 6)) {
        free(log);
        remove(v0Path);
        UT_FAIL("cannot write %s", v0Path);
    }
    free(log);

    rc = runZip(v0Path, 0, &out);
    remove(v0Path);
    UT_ASSERT_MSG(rc == LV_SUMMARY_OK, "version 0 recording: lvSummaryRun gave %d", rc);
    UT_ASSERT_MSG(!outputHasIp(&out), "the address appears in the version 0 output");

    /* It decoded as version 0, with the joined players, and no account. */
    doc = cJSON_Parse(out.summary);
    lvSummaryOutputFree(&out);
    UT_ASSERT(doc != NULL);
    UT_ASSERT(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "source"), "log_version")->valueint == 0);
    round = cJSON_GetArrayItem(cJSON_GetObjectItem(doc, "rounds"), 0);
    UT_ASSERT(round != NULL);
    cJSON_ArrayForEach(pl, cJSON_GetObjectItem(round, "players")) {
        UT_ASSERT(cJSON_IsNull(cJSON_GetObjectItem(pl, "account")));
        joiners++;
    }
    cJSON_Delete(doc);
    UT_ASSERT_MSG(joiners >= 2, "version 0 recording lists %d players", joiners);

    /* And none of the fixtures carries it either. */
    for (i = 0; i < NUM_FIXTURES; i++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.wbv", dir, s_fixtures[i].name);
        UT_ASSERT(runFile(path, false, &out) == LV_SUMMARY_OK);
        UT_ASSERT_MSG(!outputHasIp(&out), "%s: the address appears", s_fixtures[i].name);
        lvSummaryOutputFree(&out);
    }
    return 0;
}

/* The canon_hash of a --map document or a summary round. */
static bool hashOfMapFile(const uint8_t *bytes, size_t len, char out[65]) {
    char *json = NULL;
    size_t jl = 0;
    cJSON *doc;
    cJSON *h;
    bool ok = false;
    if (lvSummaryMapFile(bytes, len, false, &json, &jl) != LV_SUMMARY_OK) {
        return false;
    }
    doc = cJSON_Parse(json);
    free(json);
    h = cJSON_GetObjectItem(doc, "canon_hash");
    if (cJSON_IsString(h) && strlen(h->valuestring) == 64) {
        memcpy(out, h->valuestring, 65);
        ok = true;
    }
    cJSON_Delete(doc);
    return ok;
}

int run_wbvsummary_map_hash(void) {
    const char *dir = fixtureDir();
    size_t i;

    for (i = 0; i < NUM_FIXTURES; i++) {
        char path[512], fileHash[65], bmapHash[65];
        LvSummaryOutput out;
        cJSON *doc, *trk, *round;
        const char *roundHash;
        size_t mapLen = 0, bmLen = 0;
        char *mapBytes;
        uint8_t *bm;
        int mainRound;

        snprintf(path, sizeof(path), "%s/%s", WB_BASELINE_MAPS_DIR, s_fixtures[i].map);
        mapBytes = readAll(path, &mapLen);
        UT_ASSERT_MSG(mapBytes != NULL, "cannot read %s", path);
        UT_ASSERT_MSG(hashOfMapFile((const uint8_t *) mapBytes, mapLen, fileHash),
                      "%s is not read as a map", path);
        free(mapBytes);

        snprintf(path, sizeof(path), "%s/%s.wbv", dir, s_fixtures[i].name);
        UT_ASSERT(runFile(path, false, &out) == LV_SUMMARY_OK);
        doc = cJSON_Parse(out.summary);
        trk = cJSON_Parse(out.tracks);
        lvSummaryOutputFree(&out);
        UT_ASSERT(doc != NULL && trk != NULL);
        mainRound = cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "log"), "main_round")->valueint;
        round = cJSON_GetArrayItem(cJSON_GetObjectItem(doc, "rounds"), mainRound);
        roundHash = cJSON_GetObjectItem(cJSON_GetObjectItem(round, "map"), "canon_hash")->valuestring;
        UT_ASSERT_MSG(strcmp(roundHash, fileHash) == 0,
                      "%s: round hash %s, map file %s hash %s", s_fixtures[i].name,
                      roundHash, s_fixtures[i].map, fileHash);

        /* The map tracks.json carries is the same map. */
        bm = b64decode(cJSON_GetObjectItem(cJSON_GetObjectItem(trk, "map"), "bmap_b64")->valuestring,
                       &bmLen);
        UT_ASSERT(bm != NULL);
        UT_ASSERT_MSG(hashOfMapFile(bm, bmLen, bmapHash), "%s: bmap_b64 is not a map",
                      s_fixtures[i].name);
        free(bm);
        UT_ASSERT_MSG(strcmp(bmapHash, fileHash) == 0, "%s: bmap_b64 hashes %s, not %s",
                      s_fixtures[i].name, bmapHash, fileHash);
        cJSON_Delete(doc);
        cJSON_Delete(trk);
    }
    return 0;
}

/* Set the uncompressed size of the one member of a zip, in its local header
   and its central directory entry. */
static void zipForgeSize(uint8_t *zip, size_t len, uint32_t size) {
    size_t i;
    for (i = 0; i + 46 <= len; i++) {
        if (zip[i] == 'P' && zip[i + 1] == 'K' && zip[i + 2] == 3 && zip[i + 3] == 4) {
            zip[i + 22] = (uint8_t) size;
            zip[i + 23] = (uint8_t) (size >> 8);
            zip[i + 24] = (uint8_t) (size >> 16);
            zip[i + 25] = (uint8_t) (size >> 24);
        }
        if (zip[i] == 'P' && zip[i + 1] == 'K' && zip[i + 2] == 1 && zip[i + 3] == 2) {
            zip[i + 24] = (uint8_t) size;
            zip[i + 25] = (uint8_t) (size >> 8);
            zip[i + 26] = (uint8_t) (size >> 16);
            zip[i + 27] = (uint8_t) (size >> 24);
        }
    }
}

int run_wbvsummary_limits(void) {
    char path[1024];
    const size_t big = 4u * 1024u * 1024u;
    const size_t limit = 1024u * 1024u;
    uint8_t *log = (uint8_t *) calloc(big, 1);
    size_t zl = 0;
    char *zip;
    LvSummaryOutput out;
    int rc;

    UT_ASSERT(log != NULL);
    UT_ASSERT(utScratchPath(path, sizeof(path), "limits.wbv"));
    memcpy(log, "WBOLOMOV\x03", 9);

    /* Declared past the limit: refused before anything is inflated. */
    UT_ASSERT(zipOne(path, "log.dat", log, big, 9));
    rc = runZip(path, limit, &out);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_LIMIT, "declared too big: gave %d", rc);
    UT_ASSERT(out.summary == NULL && out.tracks == NULL);

    /* Declared under the limit, inflates past it: the zip says 100 bytes. */
    zip = readAll(path, &zl);
    remove(path);
    free(log);
    UT_ASSERT(zip != NULL);
    zipForgeSize((uint8_t *) zip, zl, 100);
    rc = runBytes((const uint8_t *) zip, zl, limit, &out);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_LIMIT, "inflates past its size: gave %d", rc);
    UT_ASSERT(out.summary == NULL);

    /* The same, with a limit above what it inflates to: still refused, for
       going on past the size it declared. */
    rc = runBytes((const uint8_t *) zip, zl, big * 2, &out);
    free(zip);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_LIMIT, "inflates past its declared size: gave %d", rc);
    return 0;
}

int run_wbvsummary_truncated(void) {
    const char *dir = fixtureDir();
    char path[1024];
    char src[512];
    size_t logLen = 0;
    uint8_t *log;
    LvSummaryOutput out;
    cJSON *doc, *decode;
    int rc;

    UT_ASSERT(utScratchPath(path, sizeof(path), "truncated.wbv"));
    snprintf(src, sizeof(src), "%s/road_spit_shell_open.wbv", dir);
    log = unzipMember(src, "log.dat", &logLen);
    UT_ASSERT(log != NULL && logLen > 4000);
    /* Half the log: well past the opening snapshot, well short of the end. */
    UT_ASSERT(zipOne(path, "log.dat", log, logLen / 2, 6));
    free(log);
    rc = runZip(path, 0, &out);
    remove(path);
    UT_ASSERT_MSG(rc == LV_SUMMARY_OK, "cut recording: gave %d", rc);
    doc = cJSON_Parse(out.summary);
    lvSummaryOutputFree(&out);
    UT_ASSERT(doc != NULL);
    decode = cJSON_GetObjectItem(doc, "decode");
    UT_ASSERT(strcmp(cJSON_GetObjectItem(decode, "status")->valuestring, "truncated") == 0);
    UT_ASSERT(cJSON_IsNumber(cJSON_GetObjectItem(decode, "stopped_ms")));
    UT_ASSERT(cJSON_GetArraySize(cJSON_GetObjectItem(doc, "rounds")) >= 1);
    cJSON_Delete(doc);
    return 0;
}

int run_wbvsummary_rejects(void) {
    char path[1024];
    static const uint8_t notZip[] = "this is not a zip file at all";
    uint8_t log[64];
    LvSummaryOutput out;
    int rc;

    UT_ASSERT(utScratchPath(path, sizeof(path), "rejects.wbv"));

    rc = runBytes(notZip, sizeof(notZip), 0, &out);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_OPEN, "not a zip: gave %d", rc);

    memset(log, 0, sizeof(log));
    memcpy(log, "WBOLOMOV\x03", 9);
    UT_ASSERT(zipOne(path, "other.dat", log, sizeof(log), 6));
    rc = runZip(path, 0, &out);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_OPEN, "no log.dat: gave %d", rc);

    memcpy(log, "WBOLOMOX\x03", 9);
    UT_ASSERT(zipOne(path, "log.dat", log, sizeof(log), 6));
    rc = runZip(path, 0, &out);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_OPEN, "no WBOLOMOV: gave %d", rc);

    memcpy(log, "WBOLOMOV\x04", 9);
    UT_ASSERT(zipOne(path, "log.dat", log, sizeof(log), 6));
    rc = runZip(path, 0, &out);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_VERSION, "version 4: gave %d", rc);

    /* A header and nothing after it: no opening snapshot. */
    memcpy(log, "WBOLOMOV\x03", 9);
    UT_ASSERT(zipOne(path, "log.dat", log, sizeof(log), 6));
    rc = runZip(path, 0, &out);
    remove(path);
    UT_ASSERT_MSG(rc == LV_SUMMARY_ERR_DECODE, "no snapshot: gave %d", rc);
    UT_ASSERT(out.summary == NULL);
    return 0;
}
