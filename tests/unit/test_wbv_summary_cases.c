/*
 * wbvsummary on hand-built recordings, and its parts on their own.
 *
 * This file includes src/logviewer/lv_summary.c, so a test can reach its
 * static functions; WinBoloUnitTests compiles lv_summary.c here and nowhere
 * else (test_wbv_summary_json.c uses it through lv_summary.h).
 *
 * The recordings are written byte by byte: a header, a snapshot, blocks of
 * records and LOG_QUIT, version 2 (framed, plaintext) or version 1
 * (unframed, each byte XORed with the code of the record before it), and an
 * attribution.trk when the test needs one. Each block and each step of a
 * LOG_NOEVENTS_LONG wait is 20 ms of playback. With no log_ServerTick and
 * no base captures the track's ticks go on the playback clock at 10 ms a
 * tick from the game start, which is 0 here.
 *
 *   wbvsummary_track_round      the track is used only for a round still
 *                               open at the end of the log, and only when it
 *                               holds records; otherwise a warning says so;
 *   wbvsummary_seat_stays       a track record goes to the stay in the seat
 *                               at its time, when a player left, another sat
 *                               down and the first came back;
 *   wbvsummary_account          the signed-in flag from a version 1 join, and
 *                               from a join made in the lobby, of a recording
 *                               with no log_PlayerAccount;
 *   wbvsummary_account_record   the flag from log_PlayerAccount records;
 *   wbvsummary_seat_change_v1   a seat that changes hands within one step of
 *                               a version 1 log is two stays;
 *   wbvsummary_map_scan         a version 1 log with a map change at every
 *                               step costs about what version 2 does;
 *   wbvsummary_many_stays       a thousand entries in a round cost a long
 *                               quiet log about what two do;
 *   wbvsummary_scenario_winner  a scenario's team score names the team of
 *                               the players on that server team;
 *   wbvsummary_surrender_team   a surrender vote with no starter still gives
 *                               the winner, from the vote's team;
 *   wbvsummary_award_seats      no award for a seat that held two players;
 *   wbvsummary_clock_clamp      a track tick far off the clock gives the last
 *                               time there is, not a wrapped one;
 *   wbvsummary_event_budget     the events held while playing are one budget
 *                               across the rounds;
 *   wbvsummary_time_limit       a time limit decides a round that lasted it,
 *                               not one that ran long, at start plus limit;
 *   wbvsummary_out_files        the tool's output files: names in use by
 *                               another run, a stale tracks.json, a failure;
 *   wbvsummary_doc_size         a file at every collection cap still gives a
 *                               summary.json under 8 MB;
 *   wbvsummary_time_capped      a whole log that playback stops short of at
 *                               the decoder's time cap is not "truncated";
 *   wbvsummary_pill_kills       each pill_destroyed event gets its own
 *                               track record, and finding them costs the
 *                               events plus the records, not one times the
 *                               other;
 *   wbvsummary_map_run_bounds   a map with no deep sea in a row, or a square
 *                               that is not a terrain kind, is written as
 *                               runs that fit their buffer.
 */
#include "lv_summary.c"
#include "tools/wbvsummary/write_outputs.h"

#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#define tcMkdir(p) _mkdir(p)
#else
#include <unistd.h>
#define tcMkdir(p) mkdir((p), 0755)
#endif

#include "cJSON.h"
#include "zip.h"
#include "test_harness.h"

#ifndef WB_WBV_FIXTURE_DIR
#define WB_WBV_FIXTURE_DIR "tests/fixtures/wbv"
#endif


/* --- A log.dat, byte by byte --------------------------------------------- */

typedef struct {
    uint8_t *p;
    size_t   len, cap;
    int      version;
    uint8_t  key;          /* version 1: the code of the record before */
    bool     oom;
    /* The block being built. */
    uint8_t  pend[4096];
    size_t   pendLen;
    struct { uint8_t code; size_t at, n; } ev[64];
    int      nEv;
} TcLog;

static void tcRaw(TcLog *b, const void *src, size_t n) {
    const uint8_t *s = (const uint8_t *) src;
    size_t i;
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 65536;
        uint8_t *g;
        while (cap < b->len + n) cap *= 2;
        g = (uint8_t *) realloc(b->p, cap);
        if (g == NULL) {
            b->oom = true;
            return;
        }
        b->p = g;
        b->cap = cap;
    }
    for (i = 0; i < n; i++) b->p[b->len++] = (uint8_t) (s[i] ^ b->key);
}

static void tcByte(TcLog *b, uint8_t v) {
    tcRaw(b, &v, 1);
}

/* The header: version, map "Test", open game, 16 players, game 2.0.2, no
   address, port, create time (so a version 1 key of 0) or WinBolo.net key. */
static void tcHeader(TcLog *b, int version) {
    static const uint8_t rest[] = {
        0x04, 'T', 'e', 's', 't',
        0x01, 0x00, 0x00, 0x00, 0x10,
        0x02, 0x00, 0x02,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
    };
    uint8_t key[32];
    memset(b, 0, sizeof(*b));
    b->version = version;
    tcRaw(b, "WBOLOMOV", 8);
    tcByte(b, (uint8_t) version);
    tcRaw(b, rest, sizeof(rest));
    memset(key, 0, sizeof(key));
    tcRaw(b, key, sizeof(key));
}

/* A snapshot: no start delay or game length, no items, one map run of grass
   and the terminator, then a block for each seat, named or empty. */
static void tcSnapshot(TcLog *b, const char *const names[MAX_TANKS]) {
    static const uint8_t body[] = {
        0x05,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x01, 0x00, 0x01, 0x00,
        0x05, 0x00, 0x00, 0x02, 0x87,
        0x04, 0xFF, 0xFF, 0xFF,
    };
    int i;
    tcRaw(b, body, sizeof(body));
    for (i = 0; i < MAX_TANKS; i++) {
        if (names == NULL || names[i] == NULL) {
            static const uint8_t empty[] = { 0x02, 0x00, 0x00 };
            tcRaw(b, empty, sizeof(empty));
        } else {
            uint8_t d[96];
            size_t n = strlen(names[i]), k = 0;
            memset(d, 0, sizeof(d));
            k = 11;                     /* two header bytes, nine fixed fields */
            d[k++] = (uint8_t) n;
            memcpy(d + k, names[i], n);
            k += n;
            d[k++] = 4;
            memcpy(d + k, "[XX]", 4);
            k += 4;
            d[k++] = 0;                 /* no allies */
            k += 4;                     /* stocks */
            tcByte(b, (uint8_t) k);
            tcRaw(b, d, k);
        }
    }
}

static void tcEvent(TcLog *b, uint8_t code, const void *payload, size_t n) {
    b->ev[b->nEv].code = code;
    b->ev[b->nEv].at = b->pendLen;
    b->ev[b->nEv].n = n;
    memcpy(b->pend + b->pendLen, payload, n);
    b->pendLen += n;
    b->nEv++;
}

/* Write the records added since the last block as one LOG_EVENT block. */
static void tcFlush(TcLog *b) {
    int i;
    if (b->nEv == 0) return;
    tcByte(b, LOG_EVENT);
    tcByte(b, (uint8_t) b->nEv);
    for (i = 0; i < b->nEv; i++) {
        tcByte(b, b->ev[i].code);
        if (b->version >= LOG_VERSION_V2) {
            tcByte(b, (uint8_t) (b->ev[i].n >> 8));
            tcByte(b, (uint8_t) b->ev[i].n);
        }
        tcRaw(b, b->pend + b->ev[i].at, b->ev[i].n);
        if (b->version < LOG_VERSION_V2) b->key = b->ev[i].code;
    }
    b->nEv = 0;
    b->pendLen = 0;
}

static void tcWait(TcLog *b, uint32_t steps) {
    tcFlush(b);
    while (steps > 0) {
        uint32_t k = steps > 65535u ? 65535u : steps;
        tcByte(b, LOG_NOEVENTS_LONG);
        tcByte(b, (uint8_t) k);
        tcByte(b, (uint8_t) (k >> 8));
        steps -= k;
    }
}

static void tcQuit(TcLog *b) {
    tcFlush(b);
    tcByte(b, LOG_QUIT);
}

static void tcJoin(TcLog *b, uint8_t slot, const char *name, uint8_t flags) {
    uint8_t p[64];
    size_t n = strlen(name);
    p[0] = slot;
    p[1] = 'X';
    p[2] = 'X';
    p[3] = flags;
    p[4] = 0;
    p[5] = (uint8_t) n;
    memcpy(p + 6, name, n);
    tcEvent(b, log_PlayerJoined, p, 6 + n);
}

static void tcLeave(TcLog *b, uint8_t slot) {
    tcEvent(b, log_PlayerQuit, &slot, 1);
}

static void tcOne(TcLog *b, uint8_t code, uint8_t v) {
    tcEvent(b, code, &v, 1);
}

static void tcTwo(TcLog *b, uint8_t code, uint8_t v1, uint8_t v2) {
    uint8_t p[2] = { v1, v2 };
    tcEvent(b, code, p, 2);
}

static void tcVoteStart(TcLog *b, uint8_t kind, uint8_t starter, uint8_t team) {
    uint8_t p[3] = { kind, starter, team };
    tcEvent(b, log_GameVoteStart, p, 3);
}

static void tcTeamScore(TcLog *b, uint8_t team, int32_t score) {
    uint8_t p[7] = { 1, team, (uint8_t) ((uint32_t) score >> 24),
                     (uint8_t) ((uint32_t) score >> 16), (uint8_t) ((uint32_t) score >> 8),
                     (uint8_t) score, 0 };
    tcEvent(b, log_ScnScore, p, sizeof(p));
}

static void tcMapChange(TcLog *b, uint8_t x, uint8_t y, uint8_t t) {
    uint8_t p[3] = { x, y, t };
    tcEvent(b, log_MapChange, p, 3);
}

/* --- An attribution.trk -------------------------------------------------- */

typedef struct {
    AttrTrackHeader h;
    uint8_t  rec[4096];
    size_t   len;
} TcTrack;

static void tcTrackInit(TcTrack *t) {
    memset(t, 0, sizeof(*t));
    memcpy(t->h.magic, ATTRIBUTION_TRACK_MAGIC, 4);
    t->h.version = ATTRIBUTION_TRACK_VERSION;
    t->h.slotCount = MAX_TANKS;
}

static void tcTrackAdd(TcTrack *t, const void *rec) {
    t->len += attrTrackEncodeRecord(t->rec + t->len, (const uint8_t *) rec);
    t->h.recordCount++;
}

static void tcTrackKill(TcTrack *t, uint32_t tick, uint8_t killer, uint8_t killed) {
    AttrKillRecord k;
    memset(&k, 0, sizeof(k));
    k.type = ATTR_REC_KILL;
    k.tick = tick;
    k.killer = killer;
    k.killed = killed;
    k.deathCause = LAST_DEATH_BY_SHELL;
    tcTrackAdd(t, &k);
}

static void tcTrackShot(TcTrack *t, uint32_t tick, uint8_t player) {
    AttrActionRecord a;
    memset(&a, 0, sizeof(a));
    a.type = ATTR_REC_ACTION;
    a.tick = tick;
    a.player = player;
    a.action = ATTR_ACT_SHELL;
    tcTrackAdd(t, &a);
}

/* --- Running one ------------------------------------------------------------ */

/* The recording as a .wbv in memory: log.dat, and the track when given.
   The zip is written to the test's own scratch directory on the way, so two
   tests of this file running at once (ctest -j) each have a file of their
   own. They used to share one name in the build directory and failed when
   run together. */
static uint8_t *tcZip(const TcLog *b, const TcTrack *t, size_t *zlen) {
    char zipPath[1024];
    zipFile zf;
    zip_fileinfo zi;
    bool ok;
    char *bytes;

    if (!utScratchPath(zipPath, sizeof(zipPath), "cases.wbv")) return NULL;
    remove(zipPath);
    zf = zipOpen(zipPath, APPEND_STATUS_CREATE);
    if (zf == NULL) return NULL;
    memset(&zi, 0, sizeof(zi));
    ok = zipOpenNewFileInZip(zf, "log.dat", &zi, NULL, 0, NULL, 0, NULL, Z_DEFLATED, 6) == ZIP_OK &&
         zipWriteInFileInZip(zf, b->p, (unsigned) b->len) == ZIP_OK &&
         zipCloseFileInZip(zf) == ZIP_OK;
    if (ok && t != NULL) {
        uint8_t *m = (uint8_t *) malloc(sizeof(AttrTrackHeader) + t->len);
        ok = m != NULL;
        if (ok) {
            attrTrackEncodeHeader(m, &t->h);
            memcpy(m + sizeof(AttrTrackHeader), t->rec, t->len);
            ok = zipOpenNewFileInZip(zf, ATTRIBUTION_TRACK_MEMBER, &zi, NULL, 0, NULL, 0, NULL,
                                     Z_DEFLATED, 6) == ZIP_OK &&
                 zipWriteInFileInZip(zf, m, (unsigned) (sizeof(AttrTrackHeader) + t->len)) ==
                     ZIP_OK &&
                 zipCloseFileInZip(zf) == ZIP_OK;
        }
        free(m);
    }
    ok = (zipClose(zf, NULL) == ZIP_OK) && ok;
    if (!ok) {
        remove(zipPath);
        return NULL;
    }
    {
        FILE *f = fopen(zipPath, "rb");
        long sz;
        if (f == NULL) return NULL;
        fseek(f, 0, SEEK_END);
        sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        bytes = (char *) malloc((size_t) sz);
        if (bytes == NULL || fread(bytes, 1, (size_t) sz, f) != (size_t) sz) {
            free(bytes);
            bytes = NULL;
        }
        fclose(f);
        *zlen = (size_t) sz;
    }
    remove(zipPath);
    return (uint8_t *) bytes;
}

/* The summary of b (and t) as parsed JSON, or NULL; *ms is the run's time. */
static cJSON *tcRun(TcLog *b, const TcTrack *t, double *seconds) {
    LvSummaryOptions opt;
    LvSummaryOutput out;
    size_t zl = 0;
    uint8_t *zip;
    clock_t c0;
    int rc;
    cJSON *doc;

    if (b->oom) return NULL;
    zip = tcZip(b, t, &zl);
    if (zip == NULL) return NULL;
    memset(&opt, 0, sizeof(opt));
    opt.wantTracks = true;
    opt.toolGit = "test";
    c0 = clock();
    rc = lvSummaryRun(zip, zl, &opt, &out);
    if (seconds != NULL) *seconds = (double) (clock() - c0) / CLOCKS_PER_SEC;
    free(zip);
    if (rc != LV_SUMMARY_OK) {
        fprintf(stderr, "lvSummaryRun gave %d\n", rc);
        return NULL;
    }
    doc = cJSON_Parse(out.summary);
    lvSummaryOutputFree(&out);
    return doc;
}

static void tcFree(TcLog *b) {
    free(b->p);
    b->p = NULL;
}

static cJSON *tcRound(cJSON *doc, int n) {
    return cJSON_GetArrayItem(cJSON_GetObjectItem(doc, "rounds"), n);
}

/* The nth (0-based) entry named name in a round's players, or NULL. */
static cJSON *tcPlayer(cJSON *round, const char *name, int nth) {
    cJSON *p;
    cJSON_ArrayForEach(p, cJSON_GetObjectItem(round, "players")) {
        cJSON *nm = cJSON_GetObjectItem(p, "name");
        if (cJSON_IsString(nm) && strcmp(nm->valuestring, name) == 0 && nth-- == 0) return p;
    }
    return NULL;
}

static int tcCount(cJSON *round, const char *name) {
    int n = 0;
    while (tcPlayer(round, name, n) != NULL) n++;
    return n;
}

static cJSON *tcStat(cJSON *player, const char *key) {
    return cJSON_GetObjectItem(cJSON_GetObjectItem(player, "stats"), key);
}

static int tcInt(cJSON *item) {
    return cJSON_IsNumber(item) ? item->valueint : -999;
}

static bool tcWarned(cJSON *doc, const char *code) {
    cJSON *w;
    cJSON_ArrayForEach(w, cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "decode"), "warnings")) {
        if (cJSON_IsString(w) && strcmp(w->valuestring, code) == 0) return true;
    }
    return false;
}

static void tcPrint(cJSON *doc) {
    char *s = cJSON_Print(doc);
    if (s != NULL) fprintf(stderr, "%s\n", s);
    free(s);
}

/* Two humans, Ann in seat 0 and Bob in seat 1, from the first block. */
static void tcTwoPlayers(TcLog *b, int version) {
    tcHeader(b, version);
    tcSnapshot(b, NULL);
    tcJoin(b, 0, "Ann", 0);
    tcJoin(b, 1, "Bob", 0);
    tcFlush(b);
}

/* --- The track and the round it belongs to ------------------------------- */

int run_wbvsummary_track_round(void) {
    TcLog b;
    TcTrack t;
    cJSON *doc, *ann;

    /* The log goes back to the lobby before it ends: the track (cleared at
       each round start) cannot be said to be this round's. */
    tcTwoPlayers(&b, LOG_VERSION_V2);
    tcWait(&b, 500);
    tcOne(&b, log_LobbyEnter, 0);
    tcWait(&b, 100);
    tcQuit(&b);
    tcTrackInit(&t);
    tcTrackKill(&t, 100, 0, 1);
    doc = tcRun(&b, &t, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    ann = tcPlayer(tcRound(doc, 0), "Ann", 0);
    UT_ASSERT(ann != NULL);
    if (!cJSON_IsNull(tcStat(ann, "kills_of")) || !tcWarned(doc, "attribution_unmatched")) {
        tcPrint(doc);
        cJSON_Delete(doc);
        UT_FAIL("a track for a round that had ended was used");
    }
    cJSON_Delete(doc);

    /* A track with no records says nothing: the round's own figures stand. */
    tcTwoPlayers(&b, LOG_VERSION_V2);
    tcWait(&b, 500);
    tcQuit(&b);
    tcTrackInit(&t);
    doc = tcRun(&b, &t, NULL);
    UT_ASSERT(doc != NULL);
    ann = tcPlayer(tcRound(doc, 0), "Ann", 0);
    UT_ASSERT(ann != NULL);
    if (!cJSON_IsNull(tcStat(ann, "kills_of")) || !tcWarned(doc, "attribution_empty")) {
        tcPrint(doc);
        cJSON_Delete(doc);
        tcFree(&b);
        UT_FAIL("an empty track was used");
    }
    cJSON_Delete(doc);

    /* The same round with a record in the track: it is used. */
    tcTrackKill(&t, 100, 0, 1);
    doc = tcRun(&b, &t, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    ann = tcPlayer(tcRound(doc, 0), "Ann", 0);
    UT_ASSERT(ann != NULL);
    UT_ASSERT_MSG(tcInt(tcStat(ann, "kills")) == 1 && cJSON_IsArray(tcStat(ann, "kills_of")),
                  "the track of the round open at the end was not used");
    UT_ASSERT(!tcWarned(doc, "attribution_unmatched") && !tcWarned(doc, "attribution_empty"));
    cJSON_Delete(doc);
    return 0;
}

/* --- A seat's stays ------------------------------------------------------------ */

int run_wbvsummary_seat_stays(void) {
    TcLog b;
    TcTrack t;
    cJSON *doc, *round, *ann, *bob;

    /* Seat 4: Ann from the start to 10 s, Bob from 11 s to 21 s, Ann again
       from 22 s to the end at 42 s. Zed in seat 0 throughout. */
    tcHeader(&b, LOG_VERSION_V2);
    tcSnapshot(&b, NULL);
    tcJoin(&b, 4, "Ann", 0);
    tcJoin(&b, 0, "Zed", 0);
    tcWait(&b, 500);
    tcLeave(&b, 4);
    tcWait(&b, 50);
    tcJoin(&b, 4, "Bob", 0);
    tcWait(&b, 500);
    tcLeave(&b, 4);
    tcWait(&b, 50);
    tcJoin(&b, 4, "Ann", 0);
    tcWait(&b, 1000);
    tcQuit(&b);
    /* At 30 s and 32 s: Ann's second stay. */
    tcTrackInit(&t);
    tcTrackShot(&t, 3000, 4);
    tcTrackKill(&t, 3200, 4, 0);
    doc = tcRun(&b, &t, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    round = tcRound(doc, 0);
    ann = tcPlayer(round, "Ann", 0);
    bob = tcPlayer(round, "Bob", 0);
    UT_ASSERT(ann != NULL && bob != NULL && tcCount(round, "Ann") == 1);
    if (tcInt(tcStat(ann, "shells_fired")) != 1 || tcInt(tcStat(ann, "kills")) != 1 ||
        tcInt(tcStat(bob, "shells_fired")) != 0 || tcInt(tcStat(bob, "kills")) != 0) {
        tcPrint(round);
        cJSON_Delete(doc);
        UT_FAIL("records from Ann's second stay went to someone else");
    }
    cJSON_Delete(doc);
    return 0;
}

/* --- Signed in or not ------------------------------------------------------------ */

int run_wbvsummary_account(void) {
    TcLog b;
    cJSON *doc, *p;
    static const char *const annSeated[MAX_TANKS] = { "Ann" };
    LvSummaryOutput out;
    char path[512];
    const char *dir;

    /* Version 1: the flag is the join record's. */
    tcTwoPlayers(&b, LOG_VERSION_V1);
    tcJoin(&b, 2, "Cat", 1);
    tcWait(&b, 200);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    p = tcPlayer(tcRound(doc, 0), "Cat", 0);
    UT_ASSERT(p != NULL);
    if (!cJSON_IsTrue(cJSON_GetObjectItem(p, "account")) ||
        !cJSON_IsNull(cJSON_GetObjectItem(tcPlayer(tcRound(doc, 0), "Ann", 0), "account"))) {
        tcPrint(tcRound(doc, 0));
        cJSON_Delete(doc);
        UT_FAIL("a version 1 join's flag must give true when set and null when not");
    }
    cJSON_Delete(doc);

    /* Version 2: Ann joins, signed in, in the lobby, and is in the round's
       snapshot when it starts. */
    tcHeader(&b, LOG_VERSION_V2);
    tcSnapshot(&b, NULL);
    tcOne(&b, log_LobbyEnter, 0);
    tcFlush(&b);
    tcJoin(&b, 0, "Ann", 1);
    tcWait(&b, 50);
    tcOne(&b, log_LobbyExit, 0);
    tcFlush(&b);
    tcSnapshot(&b, annSeated);
    tcWait(&b, 200);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    p = tcPlayer(tcRound(doc, 0), "Ann", 0);
    UT_ASSERT_MSG(p != NULL, "no round with Ann in it");
    if (!cJSON_IsTrue(cJSON_GetObjectItem(p, "account"))) {
        tcPrint(doc);
        cJSON_Delete(doc);
        UT_FAIL("the flag from a join in the lobby was lost");
    }
    cJSON_Delete(doc);

    /* The version 1 fixture's joining player has a join without the flag,
       which says nothing. */
    dir = getenv("WB_WBV_FIXTURE_DIR");
    if (dir == NULL || dir[0] == '\0') dir = WB_WBV_FIXTURE_DIR;
    snprintf(path, sizeof(path), "%s/spectator_v1.wbv", dir);
    {
        FILE *f = fopen(path, "rb");
        long sz;
        uint8_t *bytes;
        LvSummaryOptions opt;
        int rc;
        UT_ASSERT_MSG(f != NULL, "cannot read %s", path);
        fseek(f, 0, SEEK_END);
        sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        bytes = (uint8_t *) malloc((size_t) sz);
        UT_ASSERT(bytes != NULL && fread(bytes, 1, (size_t) sz, f) == (size_t) sz);
        fclose(f);
        memset(&opt, 0, sizeof(opt));
        rc = lvSummaryRun(bytes, (size_t) sz, &opt, &out);
        free(bytes);
        UT_ASSERT(rc == LV_SUMMARY_OK);
    }
    doc = cJSON_Parse(out.summary);
    lvSummaryOutputFree(&out);
    UT_ASSERT(doc != NULL);
    p = tcPlayer(tcRound(doc, 0), "Joiner", 0);
    UT_ASSERT(p != NULL);
    UT_ASSERT_MSG(cJSON_IsNull(cJSON_GetObjectItem(p, "account")),
                  "spectator_v1's Joiner has an account");
    cJSON_Delete(doc);
    return 0;
}

/* account of the nth entry called name in the first round: 1, 0, -1 for null
   or -2 for no such entry. */
static int tcAccount(cJSON *doc, const char *name, int nth) {
    const cJSON *p = tcPlayer(tcRound(doc, 0), name, nth);
    const cJSON *a = p != NULL ? cJSON_GetObjectItem(p, "account") : NULL;
    return cJSON_IsTrue(a) ? 1 : cJSON_IsFalse(a) ? 0 : cJSON_IsNull(a) ? -1 : -2;
}

static bool tcBot(cJSON *doc, const char *name) {
    return cJSON_IsTrue(cJSON_GetObjectItem(tcPlayer(tcRound(doc, 0), name, 0), "bot"));
}

#define TC_EXPECT_ACCOUNT(doc, name, nth, want)                                 \
    do {                                                                        \
        int got_ = tcAccount(doc, name, nth);                                   \
        if (got_ != (want)) tcPrint(doc);                                       \
        UT_ASSERT_MSG(got_ == (want), "%s's account is %d, expected %d", name, got_, want); \
    } while (0)

int run_wbvsummary_account_record(void) {
    static const char *const seated[MAX_TANKS] = { "Ann", "Bob", "Cat", "Dee", "Eve", "Fay" };
    TcLog b;
    cJSON *doc;

    /* A lobby and its round, with the empty snapshot the server writes just
       before the round starts. Ann signs in after joining; Bob never does;
       Cat is a bot; Dee is a bot with the signed-in bit set; Eve has a join
       without the flag and no record; Fay was seated before the file began. */
    tcHeader(&b, LOG_VERSION);
    tcSnapshot(&b, NULL);
    tcOne(&b, log_LobbyEnter, 0);
    tcFlush(&b);
    tcJoin(&b, 0, "Ann", 0);
    tcJoin(&b, 1, "Bob", 0);
    tcJoin(&b, 2, "Cat", 0x20);
    tcJoin(&b, 3, "Dee", 0x21);
    tcJoin(&b, 4, "Eve", 0);
    tcTwo(&b, log_PlayerAccount, 0, 0x00);
    tcTwo(&b, log_PlayerAccount, 1, 0x02);
    tcTwo(&b, log_PlayerAccount, 2, 0x20);
    tcTwo(&b, log_PlayerAccount, 3, 0x21);
    tcTwo(&b, log_PlayerAccount, 5, 0x01);
    tcWait(&b, 50);
    tcTwo(&b, log_PlayerAccount, 0, 0x01);
    tcWait(&b, 50);
    tcSnapshot(&b, NULL);
    tcOne(&b, log_LobbyExit, 0);
    tcFlush(&b);
    tcSnapshot(&b, seated);
    tcWait(&b, 200);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    TC_EXPECT_ACCOUNT(doc, "Ann", 0, 1);
    TC_EXPECT_ACCOUNT(doc, "Bob", 0, 0);
    TC_EXPECT_ACCOUNT(doc, "Cat", 0, 0);
    TC_EXPECT_ACCOUNT(doc, "Dee", 0, 0);
    TC_EXPECT_ACCOUNT(doc, "Eve", 0, -1);
    TC_EXPECT_ACCOUNT(doc, "Fay", 0, 1);
    UT_ASSERT(!tcBot(doc, "Ann") && !tcBot(doc, "Bob") && tcBot(doc, "Cat") &&
              tcBot(doc, "Dee") && !tcBot(doc, "Eve") && !tcBot(doc, "Fay"));
    cJSON_Delete(doc);

    /* In a round. Ann signs in during it and keeps the flag although it is
       then taken away; Bob, signed in, leaves and Cat takes his seat within
       one step and has no record of her own. Dee has a record as the file
       ends. */
    tcTwoPlayers(&b, LOG_VERSION);
    tcTwo(&b, log_PlayerAccount, 0, 0);
    tcTwo(&b, log_PlayerAccount, 1, 1);
    tcJoin(&b, 2, "Dee", 0);
    tcTwo(&b, log_PlayerAccount, 2, 0);
    tcWait(&b, 100);
    tcTwo(&b, log_PlayerAccount, 0, 1);
    tcWait(&b, 100);
    tcTwo(&b, log_PlayerAccount, 0, 0);
    tcLeave(&b, 1);
    tcJoin(&b, 1, "Cat", 0);
    tcWait(&b, 100);
    tcTwo(&b, log_PlayerAccount, 2, 1);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    TC_EXPECT_ACCOUNT(doc, "Ann", 0, 1);
    TC_EXPECT_ACCOUNT(doc, "Bob", 0, 1);
    TC_EXPECT_ACCOUNT(doc, "Cat", 0, -1);
    TC_EXPECT_ACCOUNT(doc, "Dee", 0, 1);
    cJSON_Delete(doc);

    /* The same name back in the same seat is one entry: true only when both
       stays were signed in. Ann signs in again; Bob does not. */
    tcTwoPlayers(&b, LOG_VERSION);
    tcTwo(&b, log_PlayerAccount, 0, 1);
    tcTwo(&b, log_PlayerAccount, 1, 1);
    tcWait(&b, 100);
    tcLeave(&b, 0);
    tcLeave(&b, 1);
    tcWait(&b, 100);
    tcJoin(&b, 0, "Ann", 0);
    tcJoin(&b, 1, "Bob", 0);
    tcTwo(&b, log_PlayerAccount, 0, 0);
    tcTwo(&b, log_PlayerAccount, 1, 0);
    tcWait(&b, 50);
    tcTwo(&b, log_PlayerAccount, 0, 1);
    tcWait(&b, 100);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    TC_EXPECT_ACCOUNT(doc, "Ann", 0, 1);
    TC_EXPECT_ACCOUNT(doc, "Bob", 0, 0);
    cJSON_Delete(doc);

    /* A join's flag in a recording from before 2.0.0 may be the one the seat
       was left with. */
    tcTwoPlayers(&b, LOG_VERSION_V1);
    tcJoin(&b, 2, "Cat", 1);
    tcWait(&b, 200);
    tcQuit(&b);
    UT_ASSERT(b.p[19] == 2 && b.p[20] == 0 && b.p[21] == 2);
    b.p[19] = 1;
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    TC_EXPECT_ACCOUNT(doc, "Cat", 0, -1);
    cJSON_Delete(doc);
    return 0;
}

/* --- A seat changing hands in one step -------------------------------------- */

int run_wbvsummary_seat_change_v1(void) {
    int version;
    for (version = LOG_VERSION_V1; version <= LOG_VERSION_V2; version++) {
        TcLog b;
        cJSON *doc, *round, *ann, *bob;
        tcHeader(&b, version);
        tcSnapshot(&b, NULL);
        tcJoin(&b, 0, "Zed", 0);
        tcJoin(&b, 2, "Ann", 0);
        tcWait(&b, 200);
        /* Ann goes and Bob sits down in her seat, in the one block. */
        tcLeave(&b, 2);
        tcJoin(&b, 2, "Bob", 0);
        tcWait(&b, 200);
        tcQuit(&b);
        doc = tcRun(&b, NULL, NULL);
        tcFree(&b);
        UT_ASSERT(doc != NULL);
        round = tcRound(doc, 0);
        ann = tcPlayer(round, "Ann", 0);
        bob = tcPlayer(round, "Bob", 0);
        if (ann == NULL || bob == NULL || !cJSON_IsNumber(cJSON_GetObjectItem(ann, "left_ms")) ||
            tcInt(cJSON_GetObjectItem(ann, "present_ms")) < 3000) {
            tcPrint(round);
            cJSON_Delete(doc);
            UT_FAIL("version %d: Ann's stay and Bob's are not two stays", version);
        }
        cJSON_Delete(doc);
    }
    return 0;
}

/* --- Cost ------------------------------------------------------------------------ */

/* A log of steps steps, each with a map change, at version. */
static void tcMapLog(TcLog *b, int version, uint32_t steps) {
    uint32_t i;
    tcHeader(b, version);
    tcSnapshot(b, NULL);
    tcJoin(b, 0, "Ann", 0);
    tcFlush(b);
    for (i = 0; i < steps; i++) {
        tcMapChange(b, (uint8_t) (10 + i % 50), 10, (uint8_t) (i % 8));
        tcFlush(b);
    }
    tcQuit(b);
}

/* A log of 1001 stays in seat 1, each joining and leaving, then a long
   wait. With same, every stay is one player coming back: one entry. */
static void tcStaysLog(TcLog *b, bool same) {
    char name[16];
    int i;
    tcHeader(b, LOG_VERSION_V2);
    tcSnapshot(b, NULL);
    tcJoin(b, 0, "Ann", 0);
    tcFlush(b);
    for (i = 0; i < 1000; i++) {
        snprintf(name, sizeof(name), "P%d", same ? 0 : i);
        tcJoin(b, 1, name, 0);
        tcFlush(b);
        tcLeave(b, 1);
        tcFlush(b);
    }
    tcWait(b, 3000000);
    tcQuit(b);
}

/* The work being measured may take at most twice the time of the same
   decoding without it, and a quarter of a second more. */
static bool tcCostOk(double slow, double fast) {
    return slow <= 2.0 * fast + 0.25;
}

int run_wbvsummary_map_scan(void) {
    TcLog b;
    cJSON *doc;
    double v1 = 0, v2 = 0;
    const uint32_t steps = 1000000;
    bool whole;

    /* A version 1 log, whose map changes are read from the records the
       same as version 2's, against the version 2 log of the same game. */
    tcMapLog(&b, LOG_VERSION_V2, steps);
    doc = tcRun(&b, NULL, &v2);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    cJSON_Delete(doc);
    tcMapLog(&b, LOG_VERSION_V1, steps);
    doc = tcRun(&b, NULL, &v1);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    whole = strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "decode"), "status")->valuestring,
                   "ok") == 0 &&
            tcInt(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "log"), "total_ms")) >=
                (int) (steps * SUM_STEP_MS);
    cJSON_Delete(doc);
    UT_ASSERT_MSG(whole, "the version 1 log was not read to its end");
    fprintf(stderr, "wbvsummary_map_scan: %u steps, version 1 %.2f s, version 2 %.2f s\n",
            steps, v1, v2);
    UT_ASSERT_MSG(tcCostOk(v1, v2), "version 1 map changes took %.2f s, version 2 %.2f s", v1, v2);
    return 0;
}

int run_wbvsummary_many_stays(void) {
    TcLog b;
    cJSON *doc;
    double many = 0, one = 0;

    tcStaysLog(&b, true);
    doc = tcRun(&b, NULL, &one);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    UT_ASSERT(cJSON_GetArraySize(cJSON_GetObjectItem(tcRound(doc, 0), "players")) == 2);
    cJSON_Delete(doc);
    tcStaysLog(&b, false);
    doc = tcRun(&b, NULL, &many);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    UT_ASSERT(cJSON_GetArraySize(cJSON_GetObjectItem(tcRound(doc, 0), "players")) == 1001);
    cJSON_Delete(doc);
    fprintf(stderr, "wbvsummary_many_stays: 1001 entries %.2f s, 2 entries %.2f s\n", many, one);
    UT_ASSERT_MSG(tcCostOk(many, one), "1001 entries took %.2f s, 2 took %.2f s", many, one);
    return 0;
}

/* --- Server teams ------------------------------------------------------------------ */

/* Ann (seat 0) is on server team 2 and Bob (seat 1) on server team 1; with
   no alliance each is a team of their own in the summary. */
static void tcServerTeams(TcLog *b) {
    tcTwoPlayers(b, LOG_VERSION_V2);
    tcTwo(b, log_TeamSet, 0, 2);
    tcTwo(b, log_TeamSet, 1, 1);
    tcWait(b, 50);
}

static int tcTeamOf(cJSON *round, const char *name) {
    return tcInt(cJSON_GetObjectItem(tcPlayer(round, name, 0), "team"));
}

int run_wbvsummary_scenario_winner(void) {
    TcLog b;
    cJSON *doc, *round, *res;

    tcServerTeams(&b);
    tcTeamScore(&b, 2, 10);
    tcTeamScore(&b, 1, 5);
    tcWait(&b, 50);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    round = tcRound(doc, 0);
    res = cJSON_GetObjectItem(round, "result");
    if (strcmp(cJSON_GetObjectItem(res, "reason")->valuestring, "scenario") != 0 ||
        tcInt(cJSON_GetObjectItem(res, "winner_team")) != tcTeamOf(round, "Ann") ||
        tcTeamOf(round, "Ann") == tcTeamOf(round, "Bob")) {
        tcPrint(round);
        cJSON_Delete(doc);
        UT_FAIL("server team 2 won, which is Ann's team, %d", tcTeamOf(round, "Ann"));
    }
    cJSON_Delete(doc);
    return 0;
}

int run_wbvsummary_surrender_team(void) {
    TcLog b;
    cJSON *doc, *round, *res;

    /* Started by the server (no seat), for server team 1: Bob's. */
    tcServerTeams(&b);
    tcVoteStart(&b, GAME_VOTE_KIND_SURRENDER, NEUTRAL, 1);
    tcWait(&b, 50);
    tcTwo(&b, log_GameVoteEnd, GAME_VOTE_KIND_SURRENDER, 1);
    tcWait(&b, 50);
    tcQuit(&b);
    doc = tcRun(&b, NULL, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    round = tcRound(doc, 0);
    res = cJSON_GetObjectItem(round, "result");
    if (strcmp(cJSON_GetObjectItem(res, "reason")->valuestring, "surrender") != 0 ||
        tcInt(cJSON_GetObjectItem(res, "winner_team")) != tcTeamOf(round, "Ann")) {
        tcPrint(round);
        cJSON_Delete(doc);
        UT_FAIL("Bob's server team surrendered, so Ann's team %d won", tcTeamOf(round, "Ann"));
    }
    cJSON_Delete(doc);
    return 0;
}

/* --- Awards ------------------------------------------------------------------------- */

int run_wbvsummary_award_seats(void) {
    TcLog b;
    TcTrack t;
    cJSON *doc, *round, *a;
    int bobPid;

    /* Ann in seat 0 kills Cat three times, leaves, and Bob takes the seat. */
    tcHeader(&b, LOG_VERSION_V2);
    tcSnapshot(&b, NULL);
    tcJoin(&b, 0, "Ann", 0);
    tcJoin(&b, 1, "Cat", 0);
    tcWait(&b, 500);
    tcLeave(&b, 0);
    tcWait(&b, 10);
    tcJoin(&b, 0, "Bob", 0);
    tcWait(&b, 500);
    tcQuit(&b);
    tcTrackInit(&t);
    tcTrackKill(&t, 100, 0, 1);
    tcTrackKill(&t, 300, 0, 1);
    tcTrackKill(&t, 500, 0, 1);
    doc = tcRun(&b, &t, NULL);
    tcFree(&b);
    UT_ASSERT(doc != NULL);
    round = tcRound(doc, 0);
    UT_ASSERT(tcPlayer(round, "Bob", 0) != NULL);
    UT_ASSERT(tcInt(tcStat(tcPlayer(round, "Ann", 0), "kills")) == 3);
    bobPid = tcInt(cJSON_GetObjectItem(tcPlayer(round, "Bob", 0), "pid"));
    cJSON_ArrayForEach(a, cJSON_GetObjectItem(round, "awards")) {
        if (tcInt(cJSON_GetObjectItem(a, "pid")) == bobPid) {
            tcPrint(cJSON_GetObjectItem(round, "awards"));
            cJSON_Delete(doc);
            UT_FAIL("Bob was given an award for what Ann did in the seat");
        }
    }
    cJSON_Delete(doc);
    return 0;
}

/* --- Parts on their own ------------------------------------------------------- */

int run_wbvsummary_clock_clamp(void) {
    SumRound r;
    SumClock c;
    const uint32_t last = (UINT32_MAX / SUM_STEP_MS) * SUM_STEP_MS;
    uint32_t got;

    memset(&r, 0, sizeof(r));
    memset(&c, 0, sizeof(c));
    /* Fitted through two captures a tick apart and the whole clock apart. */
    c.mode = 1;
    c.tE = 0;
    c.tL = 1;
    c.msE = 0;
    c.msL = UINT32_MAX;
    got = tickToMs(&r, &c, UINT32_MAX);
    UT_ASSERT_MSG(got == last, "calibrated clock: tick 0xFFFFFFFF gave %u, not %u", got, last);
    got = tickToMs(&r, &c, 0);
    UT_ASSERT_MSG(got == 0, "calibrated clock: tick 0 gave %u", got);
    c.tE = 1000;
    c.tL = 1001;
    got = tickToMs(&r, &c, 0);
    UT_ASSERT_MSG(got == 0, "calibrated clock: a tick before the fit gave %u", got);

    /* 10 ms a tick. */
    c.mode = 2;
    got = tickToMs(&r, &c, UINT32_MAX);
    UT_ASSERT_MSG(got == last, "approximate clock: tick 0xFFFFFFFF gave %u, not %u", got, last);
    return 0;
}

int run_wbvsummary_event_budget(void) {
    LvSummaryOptions opt;
    SumRound *r1, *r2;
    SumEvent e;
    uint32_t i;
    bool over;

    memset(&S, 0, sizeof(S));
    memset(&opt, 0, sizeof(opt));
    S.opt = &opt;
    r1 = (SumRound *) calloc(1, sizeof(SumRound));
    r2 = (SumRound *) calloc(1, sizeof(SumRound));
    UT_ASSERT(r1 != NULL && r2 != NULL);
    e = evNew(20, EV_KILL);
    for (i = 0; i < SUM_EVENTS_HELD_MAX; i++) evAdd(r1, &e);
    evAdd(r2, &e);
    over = r2->evOverflow && r2->nev == 0;
    free(r1->ev);
    free(r2->ev);
    free(r1);
    free(r2);
    memset(&S, 0, sizeof(S));
    UT_ASSERT_MSG(over, "a second round could hold events past the budget the first used up");
    return 0;
}

int run_wbvsummary_time_limit(void) {
    SumRound r;

    /* A one minute limit. */
    memset(&r, 0, sizeof(r));
    r.settings.have = true;
    r.settings.len = LV_GAME_SETTINGS_MIN_LEN;
    r.settings.b[9] = 2;
    r.settings.b[11] = 1;
    r.startMs = 20;

    /* A record shorter than any server wrote is not a settings record: it
       is read by the viewer's decoder, which takes none of it. */
    r.settings.len = LV_GAME_SETTINGS_MIN_LEN - 1;
    r.endMs = 20 + 60040;
    roundResult(&r);
    UT_ASSERT_MSG(r.reasonCode != 3, "a settings record cut short still gave a time limit");
    r.settings.len = LV_GAME_SETTINGS_MIN_LEN;

    /* Ten minutes: the server was left running past the end, and the round
       was not ended by its time. */
    r.endMs = 20 + 600000;
    roundResult(&r);
    UT_ASSERT_MSG(r.reasonCode != 3, "a ten minute round was decided by a one minute limit");

    /* A minute and a little: decided when the minute was up. */
    r.endMs = 20 + 60040;
    roundResult(&r);
    UT_ASSERT_MSG(r.reasonCode == 3, "a round that lasted its limit gave reason %d", r.reasonCode);
    UT_ASSERT_MSG(r.decidedMs == 20 + 60000, "decided at %lld, not when the minute was up",
                  (long long) r.decidedMs);
    return 0;
}

/* --- The tool's files -------------------------------------------------------- */

/* The directory the tool writes into, under the test's scratch directory. */
static char kTcDir[1024];

static void tcPath(char *out, size_t n, const char *name) {
    snprintf(out, n, "%s/%s", kTcDir, name);
}

static bool tcIsFile(const char *name) {
    char p[1200];
    struct stat st;
    tcPath(p, sizeof(p), name);
    return stat(p, &st) == 0 && (st.st_mode & S_IFMT) == S_IFREG;
}

static bool tcExists(const char *name) {
    char p[1200];
    struct stat st;
    tcPath(p, sizeof(p), name);
    return stat(p, &st) == 0;
}

static void tcPutFile(const char *name, const char *text) {
    char p[1200];
    FILE *f;
    tcPath(p, sizeof(p), name);
    f = fopen(p, "wb");
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static void tcMkdirIn(const char *name) {
    char p[1200];
    tcPath(p, sizeof(p), name);
    tcMkdir(p);
}

/* Remove the test's directory and what the cases put in it. */
static void tcClean(void) {
    static const char *const names[] = {
        "summary.json/x", "summary.json", "tracks.json", ".summary.json.part",
        ".tracks.json.part",
    };
    char p[1200];
    size_t i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        tcPath(p, sizeof(p), names[i]);
        remove(p);
    }
#ifndef _WIN32
    {
        /* And any temporary file a failed case left. */
        char cmd[1200];
        snprintf(cmd, sizeof(cmd), "rm -rf '%s'", kTcDir);
        if (system(cmd) != 0) {
            /* nothing more to do */
        }
    }
#else
    _rmdir(kTcDir);
#endif
}

/* Names in the directory other than the two outputs and the case's own. */
static int tcStrays(void) {
#ifndef _WIN32
    char cmd[1200];
    FILE *f;
    int n = 0;
    char line[256];
    snprintf(cmd, sizeof(cmd), "ls -A '%s'", kTcDir);
    f = popen(cmd, "r");
    if (f == NULL) return -1;
    while (fgets(line, sizeof(line), f) != NULL) {
        line[strcspn(line, "\n")] = '\0';
        if (strcmp(line, "summary.json") != 0 && strcmp(line, "tracks.json") != 0 &&
            strcmp(line, ".summary.json.part") != 0 && strcmp(line, ".tracks.json.part") != 0) {
            fprintf(stderr, "left behind: %s\n", line);
            n++;
        }
    }
    pclose(f);
    return n;
#else
    return 0;
#endif
}

int run_wbvsummary_out_files(void) {
    LvSummaryOutput out;
    char doc[] = "{\"a\":1}\n";
    char trk[] = "{\"b\":2}\n";
    int ok;

    memset(&out, 0, sizeof(out));
    out.summary = doc;
    out.summaryLen = strlen(doc);
    out.tracks = trk;
    out.tracksLen = strlen(trk);
    UT_ASSERT(utScratchPath(kTcDir, sizeof(kTcDir), "out"));

    /* Another run is writing in the same directory, or left its parts. */
    tcClean();
    UT_ASSERT(tcMkdir(kTcDir) == 0);
    tcMkdirIn(".summary.json.part");
    tcMkdirIn(".tracks.json.part");
    ok = wbvsummaryWriteOutputs(kTcDir, &out);
    UT_ASSERT_MSG(ok && tcIsFile("summary.json") && tcIsFile("tracks.json"),
                  "the outputs were not written beside another run's parts");
    UT_ASSERT(tcStrays() == 0);

    /* No tracks this time: the older tracks.json goes. */
    out.tracks = NULL;
    out.tracksLen = 0;
    ok = wbvsummaryWriteOutputs(kTcDir, &out);
    UT_ASSERT(ok && tcIsFile("summary.json") && !tcExists("tracks.json"));

    /* summary.json cannot be written (a directory with something in it is
       there): the run fails, and leaves no tracks.json and no summary.json
       file of its own or from before. */
    tcClean();
    UT_ASSERT(tcMkdir(kTcDir) == 0);
    tcPutFile("tracks.json", "old");
    tcMkdirIn("summary.json");
    tcPutFile("summary.json/x", "x");
    out.tracks = trk;
    out.tracksLen = strlen(trk);
    ok = wbvsummaryWriteOutputs(kTcDir, &out);
    UT_ASSERT(!ok);
    UT_ASSERT_MSG(!tcIsFile("tracks.json") && !tcIsFile("summary.json"),
                  "a failed run left an output file in place");
    UT_ASSERT(tcStrays() == 0);
    tcClean();
    return 0;
}

/* --- The size of summary.json -------------------------------------------- */

/* A round filled with the longest entries there are: every number at its
   widest, every name of bytes that are not UTF-8. */
static SumRound *tcBigRound(int n, int players, uint32_t events, uint32_t changes,
                            uint32_t heldRows) {
    SumRound *r = (SumRound *) calloc(1, sizeof(SumRound));
    uint32_t k;
    int i;
    if (r == NULL) return NULL;
    r->n = n;
    r->startMs = 4000000000u;
    r->endMs = 4294967280u;
    r->firstJoin = r->startMs;
    r->lastLeave = r->endMs;
    memset(r->mapName, 0xFF, sizeof(r->mapName) - 1);
    memset(r->canon, 'f', 64);
    r->hasBounds = true;
    r->map.numPills = MAX_PILLS;
    r->map.numBases = MAX_BASES;
    r->map.numStarts = MAX_STARTS;
    for (i = 0; i < MAX_TANKS; i++) r->curPid[i] = -1;
    r->pl = (SumPlayer *) calloc((size_t) players, sizeof(SumPlayer));
    r->np = r->cap = players;
    for (i = 0; r->pl != NULL && i < players; i++) {
        SumPlayer *p = &r->pl[i];
        memset(p->name, 0xFF, sizeof(p->name) - 1);
        p->slot = i % MAX_TANKS;
        p->account = 1;
        p->joinedMs = r->startMs;
        p->leftMs = r->endMs;
        p->presentMs = 4294967280u;
        p->team = 1 + i % 16;
        p->kills = p->deaths = p->tKills = p->tDeaths = UINT32_MAX;
        p->distance = UINT64_MAX;
        p->dmgTanks = p->dmgPills = p->dmgBases = p->dmgTaken = UINT64_MAX;
        p->aliveMs = p->idleMs = 4294967280u;
    }
    r->ev = (SumEvent *) calloc(events, sizeof(SumEvent));
    r->nev = r->evCap = events;
    for (k = 0; r->ev != NULL && k < events; k++) {
        SumEvent *e = &r->ev[k];
        e->ms = 4294967280u;
        e->type = (k % 2) ? EV_PILL_CAPTURE : EV_KILL;
        e->a = e->b = e->from = (int16_t) (players - 1);
        e->i = 15;
        e->x = e->y = 255;
        e->cause = 0;
        e->carried = 255;
    }
    for (i = 0; i < MAX_PILLS + MAX_BASES; i++) {
        SumItem *it = i < MAX_PILLS ? &r->pill[i] : &r->base[i - MAX_PILLS];
        it->seen = true;
        it->x0 = it->y0 = 255;
        it->ch = (SumChange *) calloc(changes, sizeof(SumChange));
        it->n = it->cap = changes;
        for (k = 0; it->ch != NULL && k < changes; k++) {
            it->ch[k].ms = 4294967280u;
            it->ch[k].owner = (int16_t) (players - 1);
            it->ch[k].state = 2;
            it->ch[k].x = it->ch[k].y = 255;
        }
    }
    for (i = 0; i < 2; i++) {
        SumHeld *h = i == 0 ? &r->heldPills : &r->heldBases;
        h->rows = (SumHeldRow *) calloc(heldRows, sizeof(SumHeldRow));
        h->n = h->cap = heldRows;
        for (k = 0; h->rows != NULL && k < heldRows; k++) {
            int c;
            h->rows[k].ms = 4294967280u;
            for (c = 0; c < SUM_HELD_COLS; c++) h->rows[k].c[c] = 16;
        }
    }
    return r;
}

int run_wbvsummary_doc_size(void) {
    const size_t limit = 8u * 1024u * 1024u;
    LvSummaryOptions opt;
    SumTrackOut tk;
    LogViewerState *lv;
    SumDoc d;
    const int rounds = SUM_ROUNDS_MAX;
    const int mainPlayers = SUM_PIDS_MAX - (SUM_ROUNDS_MAX - 1);
    size_t sizes[2] = { 0, 0 };
    int i, pretty, a, b;
    bool ok = true;

    memset(&S, 0, sizeof(S));
    memset(&opt, 0, sizeof(opt));
    memset(&tk, 0, sizeof(tk));
    opt.maxEvents = LV_SUMMARY_DEFAULT_MAX_EVENTS;
    opt.toolGit = "test";
    lv = lv_decoderCreate(false);
    UT_ASSERT(lv != NULL);
    S.lv = lv;
    S.opt = &opt;

    /* The main round holds most of the file's players, each of whom killed
       every other; the others one player each. Each round is past every cap
       summary.json has. */
    for (i = 0; i < rounds; i++) {
        S.rounds[i] = tcBigRound(i + 1, i == 0 ? mainPlayers : 1,
                                 LV_SUMMARY_DEFAULT_MAX_EVENTS + 1, 2000, 3000);
        if (S.rounds[i] == NULL || S.rounds[i]->pl == NULL || S.rounds[i]->ev == NULL) ok = false;
        S.numRounds++;
    }
    S.rounds[0]->playMs = 1;
    S.rounds[0]->trkApplied = true;
    tk.pairs = (int (*)[2]) malloc((size_t) mainPlayers * (size_t) mainPlayers * sizeof(tk.pairs[0]));
    if (tk.pairs == NULL) ok = false;
    for (a = 0; tk.pairs != NULL && a < mainPlayers; a++) {
        for (b = 0; b < mainPlayers; b++) {
            tk.pairs[tk.npairs][0] = a;
            tk.pairs[tk.npairs][1] = b;
            tk.npairs++;
        }
    }

    memset(&d, 0, sizeof(d));
    d.mainRound = 0;
    d.trackRound = 0;
    d.tk = &tk;
    for (pretty = 0; ok && pretty < 2; pretty++) {
        char *text = NULL;
        size_t len = 0;
        opt.pretty = pretty != 0;
        ok = summaryWrite(&d, &text, &len);
        sizes[pretty] = len;
        free(text);
    }
    free(tk.pairs);
    for (i = 0; i < S.numRounds; i++) roundFree(S.rounds[i]);
    memset(&S, 0, sizeof(S));
    lv_decoderDestroy(lv);
    UT_ASSERT_MSG(ok, "could not build or write the document");
    fprintf(stderr, "wbvsummary_doc_size: %zu bytes, %zu pretty\n", sizes[0], sizes[1]);
    UT_ASSERT_MSG(sizes[0] < limit && sizes[1] < limit,
                  "summary.json is %zu bytes (%zu pretty), over %zu", sizes[0], sizes[1], limit);
    return 0;
}

/* --- The end of a long log ---------------------------------------------- */

int run_wbvsummary_time_capped(void) {
    bool capped = false;
    const uint32_t cap = LV_TOTAL_TIME_MAX_MS;
    const uint32_t stop = cap + SUM_END_SLACK_MS;

    /* Read to LOG_QUIT, or cut short: as before. */
    UT_ASSERT(!sumEndTruncated(LV_PLAY_END_QUIT, false, 60000, 60000, true, &capped) && !capped);
    UT_ASSERT(sumEndTruncated(LV_PLAY_END_SHORT, false, 60000, 60000, false, &capped) && !capped);

    /* Stopped at the cap, in a log the load read through to its LOG_QUIT:
       whole, but only the first part is reported. */
    UT_ASSERT_MSG(!sumEndTruncated(LV_PLAY_END_NONE, true, stop, cap, true, &capped),
                  "a whole log stopped at the time cap reads as truncated");
    UT_ASSERT_MSG(capped, "no time_capped for a log stopped at the time cap");

    /* Stopped at the cap in a log with no LOG_QUIT: truncated, and capped. */
    UT_ASSERT(sumEndTruncated(LV_PLAY_END_NONE, true, stop, cap, false, &capped) && capped);
    return 0;
}

/* --- Who destroyed a pillbox -------------------------------------------- */

static SumTrkPillKill tcPillKill(uint8_t x, uint8_t y, uint32_t ms, uint8_t attacker) {
    SumTrkPillKill k;
    k.ms = ms;
    k.attacker = attacker;
    k.x = x;
    k.y = y;
    return k;
}

int run_wbvsummary_pill_kills(void) {
    SumTrkPillKill few[7];
    SumTrkPillKill *many;
    SumPillKills ix;
    uint8_t who;
    const uint32_t n = 300000;
    uint32_t i, found;

    /* The track's records, in its order. */
    few[0] = tcPillKill(40, 40, 100, 9);
    few[1] = tcPillKill(10, 10, 1000, 1);
    few[2] = tcPillKill(10, 10, 5000, 2);
    few[3] = tcPillKill(20, 20, 1000, 3);
    few[4] = tcPillKill(10, 10, 5100, 4);
    few[5] = tcPillKill(40, 40, 9000, 8);
    few[6] = tcPillKill(10, 10, 60000, 5);
    UT_ASSERT(pillKillsBuild(&ix, few, 7));

    /* Each event takes its own square's record nearest in time, in order. */
    who = 0xEE;
    UT_ASSERT(pillKillsTake(&ix, 10, 10, 1500, &who) && who == 1);
    UT_ASSERT_MSG(pillKillsTake(&ix, 20, 20, 1200, &who) && who == 3,
                  "a record on another square was not found after one was used");
    /* Two pillboxes destroyed on one square 100 ms apart: a record each. */
    UT_ASSERT(pillKillsTake(&ix, 10, 10, 5050, &who) && who == 2);
    UT_ASSERT_MSG(pillKillsTake(&ix, 10, 10, 5060, &who) && who == 4, "a record was used twice");
    /* Nothing within two seconds: no record, and the later one is kept. */
    UT_ASSERT(!pillKillsTake(&ix, 10, 10, 20000, &who));
    UT_ASSERT(pillKillsTake(&ix, 10, 10, 59000, &who) && who == 5);
    /* A record long before the event is passed over for the one in time. */
    UT_ASSERT(pillKillsTake(&ix, 40, 40, 9500, &who) && who == 8);
    /* A square with no record, and a square whose records are all used. */
    UT_ASSERT(!pillKillsTake(&ix, 30, 30, 1000, &who));
    UT_ASSERT(!pillKillsTake(&ix, 10, 10, 60000, &who));
    UT_ASSERT_MSG(ix.passed == 7, "%llu records passed, of 7", (unsigned long long) ix.passed);
    pillKillsFree(&ix);

    /* Cost. 300,000 records on one square and 300,000 events on it that none
       of them is in time for: the records are each passed once, however many
       events ask. Looking through every record for every event, as this once
       did, is 90,000,000,000 looks here and far more for a track at its size
       cap; one crafted upload could hold the tool for hours. */
    many = (SumTrkPillKill *) malloc((size_t) n * sizeof(SumTrkPillKill));
    UT_ASSERT(many != NULL);
    for (i = 0; i < n; i++) many[i] = tcPillKill(1, 1, 1000 + i % 500, 2);
    UT_ASSERT(pillKillsBuild(&ix, many, n));
    found = 0;
    for (i = 0; i < n; i++) {
        if (pillKillsTake(&ix, 1, 1, 3600000 + i * 20, &who)) found++;
    }
    UT_ASSERT(found == 0);
    UT_ASSERT_MSG(ix.passed == n, "%llu looks at %u records", (unsigned long long) ix.passed, n);
    pillKillsFree(&ix);

    /* Records that are all still to come when the events ask: none is
       passed, and every event looks at one. */
    for (i = 0; i < n; i++) many[i].ms = 3600000 + i % 500;
    UT_ASSERT(pillKillsBuild(&ix, many, n));
    for (i = 0; i < n; i++) {
        if (pillKillsTake(&ix, 1, 1, 0, &who)) found++;
    }
    UT_ASSERT(found == 0 && ix.passed == 0);
    pillKillsFree(&ix);
    free(many);

    /* No records at all. */
    UT_ASSERT(pillKillsBuild(&ix, NULL, 0));
    UT_ASSERT(!pillKillsTake(&ix, 1, 1, 0, &who));
    pillKillsFree(&ix);
    /* An index that could not be built answers "no record". */
    UT_ASSERT(!pillKillsTake(&ix, 1, 1, 0, &who));
    return 0;
}

/* --- A map with no deep sea in a row ------------------------------------- */

int run_wbvsummary_map_run_bounds(void) {
    struct {
        bmapRun run;
        uint8_t after[64];
    } guarded;
    struct mapObj *mo;
    map mv;
    BYTE xPos = 0, yPos = 0;
    SumMap m, back;
    SumBuf out;
    int calls = 0, x, y, i;
    bool same = true;

    /* Every square grass, the last column and row too, and two squares that
       are not a terrain kind: what a damaged recording's map can hold and a
       map the game loaded never does. */
    mo = (struct mapObj *) malloc(sizeof(struct mapObj));
    UT_ASSERT(mo != NULL);
    memset(mo->mapItem, GRASS, sizeof(mo->mapItem));
    mo->mapItem[50][50] = 0x40;
    mo->mapItem[0][60] = 0xF0;
    mv = mo;

    /* The viewer's run builder, which Save Map uses as well: every run fits
       its buffer and the rows are all reached. It used to carry on past
       column 255 to column 0 and write past the end of the run. */
    memset(&guarded, 0xA5, sizeof(guarded));
    while (yPos < 0xFF && calls < 100000) {
        int32_t len = lv_mapPrepareRun(&mv, &guarded.run, &xPos, &yPos);
        calls++;
        UT_ASSERT_MSG(len >= 4 && len <= (int32_t) sizeof(guarded.run),
                      "a run of %d bytes at row %d", (int) len, (int) yPos);
        for (i = 0; i < (int) sizeof(guarded.after); i++) {
            UT_ASSERT_MSG(guarded.after[i] == 0xA5, "a run was written past its buffer");
        }
    }
    UT_ASSERT_MSG(yPos == 0xFF, "the runs stopped at row %d", (int) yPos);
    /* The last is the run that ends a map file, land in the last row or not. */
    UT_ASSERT_MSG(guarded.run.datalen == 4 && guarded.run.startx == 0xFF &&
                      guarded.run.endx == 0xFF,
                  "the last run is %d/%d/%d/%d", (int) guarded.run.datalen, (int) guarded.run.y,
                  (int) guarded.run.startx, (int) guarded.run.endx);

    /* And through wbvsummary: the map tracks.json carries reads back as the
       same squares, with the last column and the two odd squares deep sea.
       The last row is never written. */
    memset(&m, 0, sizeof(m));
    memset(&back, 0, sizeof(back));
    memset(&out, 0, sizeof(out));
    m.terrain = (uint8_t *) malloc(65536);
    back.terrain = (uint8_t *) malloc(65536);
    UT_ASSERT(m.terrain != NULL && back.terrain != NULL);
    for (x = 0; x < 256; x++) memcpy(m.terrain + x * 256, mo->mapItem[x], 256);
    UT_ASSERT(mapWriteBmap(&m, &out));
    UT_ASSERT_MSG(mapParseBmap((const uint8_t *) out.p, out.len, &back),
                  "the map written does not read back");
    for (x = 0; x < 256 && same; x++) {
        for (y = 0; y < 256 && same; y++) {
            uint8_t want = (x == 255 || y == 255 || (x == 50 && y == 50) || (x == 0 && y == 60))
                               ? DEEP_SEA : GRASS;
            if (back.terrain[x * 256 + y] != want) {
                fprintf(stderr, "square %d,%d reads back %d, not %d\n", x, y,
                        (int) back.terrain[x * 256 + y], (int) want);
                same = false;
            }
        }
    }
    free(out.p);
    free(m.terrain);
    free(back.terrain);
    free(mo);
    UT_ASSERT(same);
    return 0;
}
