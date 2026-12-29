/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * test_post_game_coach.c — the recap's Post-Game Coach numbers (src/bolo/post_game_coach.c),
 * checked against recordings written by hand here, byte by byte, in the
 * layout docs/replay-format.md gives.
 *
 * The round every test starts from is two against two on an empty map:
 *
 *   Alpha (seat 0) and Charlie (seat 2) are team 1, with bases down the
 *   west side at x=40 and a pill line of three at x=97.
 *   Bravo (seat 1) and Delta (seat 3) are team 2, with bases down the east
 *   side at x=160 and a pill line of three at x=104.
 *
 * The east side breaks the west's line a little after minute three, spikes
 * two of the west's bases after minute five, and the west's one spike lasts
 * twenty seconds. Each test changes one thing about that round or reads one
 * part of the coaching.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "attribution_track.h"
#include "byte_order.h"
#include "post_game_coach.h"
#include "global.h"
#include "log.h"
#include "sim_rules_names.h"
#include "test_harness.h"

/* ── a recording under construction ─────────────────────────────── */

typedef struct {
    uint8_t *d;
    size_t   n, cap;
    uint32_t ticks;          /* the walker's tick count so far */
    uint8_t  ev[4096];       /* the block being gathered */
    size_t   evN;
    unsigned evCount;
    int      version;
    uint8_t *trk;            /* attribution records, already little-endian */
    size_t   trkN, trkCap;
    uint32_t trkCount;
    uint32_t tickBase;       /* the server tick at the round's start */
} Rec;

static void recRaw(Rec *r, const void *src, size_t n) {
    if (r->n + n > r->cap) {
        r->cap = (r->n + n) * 2 + 256;
        r->d = (uint8_t *)realloc(r->d, r->cap);
    }
    memcpy(r->d + r->n, src, n);
    r->n += n;
}

static void recByte(Rec *r, uint8_t v) {
    recRaw(r, &v, 1);
}

static void recHeader(Rec *r, int version, uint8_t gameType) {
    uint8_t zeros[64];
    memset(zeros, 0, sizeof(zeros));
    memset(r, 0, sizeof(*r));
    r->version = version;
    recRaw(r, "WBOLOMOV", 8);
    recByte(r, (uint8_t)version);
    recByte(r, 4);
    recRaw(r, "test", 4);
    recByte(r, gameType);
    recRaw(r, zeros, 4);           /* hidden mines, AI, password, max players */
    recRaw(r, zeros, 3);           /* version */
    recRaw(r, zeros, 4 + 2 + 4);   /* address, port, time */
    recRaw(r, zeros, 32);          /* key */
}

/* Write out the gathered events as one block, which is one tick. */
static void recFlush(Rec *r) {
    if (r->evCount == 0) return;
    recByte(r, LOG_EVENT);
    recByte(r, (uint8_t)r->evCount);
    recRaw(r, r->ev, r->evN);
    r->evN = 0;
    r->evCount = 0;
    r->ticks++;
}

/* Move on so the next block's events happen at `ms` from the recording's
 * start: an event block read with the tick count at T is at (T + 1) * 20. */
static void recAt(Rec *r, uint32_t ms) {
    uint32_t want = ms / 20u - 1u;
    recFlush(r);
    while (r->ticks < want) {
        uint32_t gap = want - r->ticks;
        if (gap == 1) {
            recByte(r, LOG_EVENT);   /* an empty block is one tick */
            recByte(r, 0);
            r->ticks++;
        } else {
            uint32_t count = gap - 1 > 65535u ? 65535u : gap - 1;
            recByte(r, LOG_NOEVENTS_LONG);
            recByte(r, (uint8_t)(count & 0xFF));
            recByte(r, (uint8_t)(count >> 8));
            r->ticks += 1 + count;
        }
    }
}

static void recEvent(Rec *r, uint8_t code, const uint8_t *payload, size_t n) {
    r->ev[r->evN++] = code;
    r->ev[r->evN++] = (uint8_t)(n >> 8);
    r->ev[r->evN++] = (uint8_t)(n & 0xFF);
    memcpy(r->ev + r->evN, payload, n);
    r->evN += n;
    r->evCount++;
}

/* End the recording with `ms` on the walker's clock. */
static void recQuit(Rec *r, uint32_t ms) {
    recAt(r, ms + 20);
    recByte(r, LOG_QUIT);
}

typedef struct {
    uint8_t x, y, owner, armour;
} RecPill;

typedef struct {
    uint8_t x, y, owner;
} RecBase;

/* A snapshot: the pillboxes, the bases, no starts, one map run when `world`
 * is set, and a tank for every seat with a square. */
static void recSnapshot(Rec *r, const RecPill *pills, int nPills, const RecBase *bases, int nBases,
                        const uint8_t tanks[MAX_TANKS][2], bool world) {
    uint8_t zeros[8];
    int i;
    memset(zeros, 0, sizeof(zeros));
    recFlush(r);
    recByte(r, LOG_EVENT_SNAPSHOT);
    recRaw(r, zeros, 8);
    recByte(r, (uint8_t)(1 + nPills * 9));
    recByte(r, (uint8_t)nPills);
    for (i = 0; i < nPills; i++) {
        uint8_t p[9] = { pills[i].x, pills[i].y, pills[i].armour, pills[i].owner, 100, 0, 0, 0, 0 };
        recRaw(r, p, 9);
    }
    recByte(r, (uint8_t)(1 + nBases * 10));
    recByte(r, (uint8_t)nBases);
    for (i = 0; i < nBases; i++) {
        uint8_t b[10] = { bases[i].x, bases[i].y, bases[i].owner, 90, 90, 90, 0, 0, 0, 0 };
        recRaw(r, b, 10);
    }
    recByte(r, 1);                 /* starts: a count of none */
    recByte(r, 0);
    if (world) {
        uint8_t run[5] = { 5, 10, 10, 10, 0 };
        recRaw(r, run, 5);
    }
    {
        uint8_t end[4] = { 4, 255, 255, 255 };
        recRaw(r, end, 4);
    }
    for (i = 0; i < MAX_TANKS; i++) {
        if (tanks[i][0]) {
            uint8_t p[5] = { (uint8_t)i, 1, tanks[i][0], tanks[i][1], 0 };
            recByte(r, 5);
            recRaw(r, p, 5);
        } else {
            uint8_t p[2] = { (uint8_t)i, 0 };
            recByte(r, 2);
            recRaw(r, p, 2);
        }
    }
    r->ticks++;
}

static void recTank(Rec *r, uint8_t slot, uint8_t x, uint8_t y) {
    uint8_t p[5] = { slot, x, y, 0, 0 };
    recEvent(r, log_PlayerLocation, p, 5);
}

static void recPillHealth(Rec *r, uint8_t pill, uint8_t armour) {
    if (r->version >= 3) {
        uint8_t p[2] = { pill, armour };
        recEvent(r, log_PillSetHealth, p, 2);
    } else {
        uint8_t p = (uint8_t)((pill << 4) | armour);
        recEvent(r, log_PillSetHealth, &p, 1);
    }
}

static void recPillOwner(Rec *r, uint8_t pill, uint8_t owner) {
    uint8_t p[3] = { pill, owner, 0 };
    recEvent(r, log_PillSetOwner, p, 3);
}

static void recPillInTank(Rec *r, uint8_t pill, bool in) {
    uint8_t p = (uint8_t)((pill << 4) | (in ? 1 : 0));
    recEvent(r, log_PillSetInTank, &p, 1);
}

static void recBaseOwner(Rec *r, uint8_t base, uint8_t owner) {
    uint8_t p[3] = { base, owner, 0 };
    recEvent(r, log_BaseSetOwner, p, 3);
}

static void recServerTick(Rec *r, uint32_t tick) {
    uint8_t p[4] = { (uint8_t)(tick >> 24), (uint8_t)(tick >> 16), (uint8_t)(tick >> 8), (uint8_t)tick };
    recEvent(r, log_ServerTick, p, 4);
}

static void recRule(Rec *r, uint16_t rule, double value) {
    uint8_t p[11];
    uint64_t bits;
    int i;
    memcpy(&bits, &value, 8);
    p[0] = (uint8_t)(rule >> 8);
    p[1] = (uint8_t)rule;
    p[2] = 8;
    for (i = 0; i < 8; i++) p[3 + i] = (uint8_t)(bits >> (56 - 8 * i));
    recEvent(r, log_RuleSet, p, 11);
}

/* A settings blob: 18 bytes, with the game type set. */
static void recSettings(Rec *r, uint8_t gameType) {
    uint8_t p[19];
    memset(p, 0, sizeof(p));
    p[0] = 18;
    p[8] = gameType;
    recEvent(r, log_GameSettings, p, 19);
}

/* ── its attribution track ──────────────────────────────────────── */

/* A track record at `ms` of round time: with no server-tick anchors a tick
 * is 10 ms; tickBase moves the server's clock for the anchor test. */
static void trkAdd(Rec *r, void *rec, uint32_t ms) {
    uint8_t out[32];
    uint32_t tick = r->tickBase + ms / 10u;
    size_t sz;
    memcpy((uint8_t *)rec + 1, &tick, 4);
    sz = attrTrackEncodeRecord(out, (const uint8_t *)rec);
    if (r->trkN + sz > r->trkCap) {
        r->trkCap = (r->trkN + sz) * 2 + 256;
        r->trk = (uint8_t *)realloc(r->trk, r->trkCap);
    }
    memcpy(r->trk + r->trkN, out, sz);
    r->trkN += sz;
    r->trkCount++;
}

static void trkPillDead(Rec *r, uint32_t ms, uint8_t pill, uint8_t attacker, uint8_t x, uint8_t y) {
    AttrDamageRecord d;
    memset(&d, 0, sizeof(d));
    d.type = ATTR_REC_DAMAGE;
    d.source = ATTR_SRC_SHELL;
    d.target = ATTR_TGT_PILL;
    d.targetIndex = pill;
    d.attacker = attacker;
    d.amount = 1;
    d.destroyed = 1;
    d.mapX = x;
    d.mapY = y;
    trkAdd(r, &d, ms);
}

/* A hit on a pillbox that leaves it standing. */
static void trkPillHit(Rec *r, uint32_t ms, uint8_t pill, uint8_t attacker, uint16_t amount) {
    AttrDamageRecord d;
    memset(&d, 0, sizeof(d));
    d.type = ATTR_REC_DAMAGE;
    d.source = ATTR_SRC_SHELL;
    d.target = ATTR_TGT_PILL;
    d.targetIndex = pill;
    d.attacker = attacker;
    d.amount = amount;
    trkAdd(r, &d, ms);
}

static void trkCapture(Rec *r, uint32_t ms, uint8_t target, uint8_t index, uint8_t newOwner,
                       uint8_t prevOwner, uint8_t cls, uint8_t x, uint8_t y) {
    AttrCaptureRecord c;
    memset(&c, 0, sizeof(c));
    c.type = ATTR_REC_CAPTURE;
    c.target = target;
    c.targetIndex = index;
    c.newOwner = newOwner;
    c.prevOwner = prevOwner;
    c.captureClass = cls;
    c.mapX = x;
    c.mapY = y;
    trkAdd(r, &c, ms);
}

static void trkKill(Rec *r, uint32_t ms, uint8_t killer, uint8_t killed, uint8_t cause) {
    AttrKillRecord k;
    memset(&k, 0, sizeof(k));
    k.type = ATTR_REC_KILL;
    k.killer = killer;
    k.killed = killed;
    k.deathCause = cause;
    trkAdd(r, &k, ms);
}

static void trkLgm(Rec *r, uint32_t ms, uint8_t victim, uint8_t killer) {
    AttrLgmRecord l;
    memset(&l, 0, sizeof(l));
    l.type = ATTR_REC_LGM;
    l.victim = victim;
    l.killer = killer;
    trkAdd(r, &l, ms);
}

static void trkPlace(Rec *r, uint32_t ms, uint8_t player, uint8_t x, uint8_t y) {
    AttrActionRecord a;
    memset(&a, 0, sizeof(a));
    a.type = ATTR_REC_ACTION;
    a.player = player;
    a.action = ATTR_ACT_BUILD;
    a.mapX = x;
    a.mapY = y;
    trkAdd(r, &a, ms);
}

/* The whole track: the header for the given teams, then the records. */
static uint8_t *trkBuild(const Rec *r, const uint8_t teams[MAX_TANKS], const char *const names[MAX_TANKS],
                         size_t *len) {
    AttrTrackHeader h;
    uint8_t *out = (uint8_t *)malloc(sizeof(h) + r->trkN + 1);
    int i;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, ATTRIBUTION_TRACK_MAGIC, 4);
    h.version = ATTRIBUTION_TRACK_VERSION;
    h.slotCount = MAX_TANKS;
    h.recordCount = r->trkCount;
    for (i = 0; i < MAX_TANKS; i++) {
        h.slots[i].team = teams[i];
        if (names[i]) strncpy(h.slots[i].name, names[i], sizeof(h.slots[i].name) - 1);
    }
    h.slots[3].isBot = 1;
    attrTrackEncodeHeader(out, &h);
    if (r->trkN) memcpy(out + sizeof(h), r->trk, r->trkN);
    *len = sizeof(h) + r->trkN;
    return out;
}

static void recFree(Rec *r) {
    free(r->d);
    free(r->trk);
    memset(r, 0, sizeof(*r));
}

/* ── the round the tests start from ─────────────────────────────── */

#define SEAT_ALPHA   0
#define SEAT_BRAVO   1
#define SEAT_CHARLIE 2
#define SEAT_DELTA   3

static const char *const kNames[MAX_TANKS] = { "Alpha", "Bravo", "Charlie", "Delta" };
static const uint8_t     kTeams[MAX_TANKS] = { 1, 2, 1, 2 };

static const RecPill kPills[8] = {
    { 97, 100, SEAT_ALPHA, 15 },  { 97, 103, SEAT_ALPHA, 15 },  { 97, 106, SEAT_CHARLIE, 15 },
    { 60, 110, SEAT_CHARLIE, 15 },                                   /* the west's rear pillbox */
    { 104, 100, SEAT_BRAVO, 15 }, { 104, 103, SEAT_BRAVO, 15 }, { 104, 106, SEAT_DELTA, 15 },
    { 155, 112, SEAT_DELTA, 15 },                                    /* the east's rear pillbox */
};
static const RecBase kBases[6] = {
    { 40, 100, SEAT_ALPHA }, { 40, 110, SEAT_ALPHA }, { 40, 120, SEAT_CHARLIE },
    { 160, 100, SEAT_BRAVO }, { 160, 110, SEAT_BRAVO }, { 160, 120, SEAT_DELTA },
};
static const uint8_t kTanks[MAX_TANKS][2] = { { 95, 101 }, { 106, 101 }, { 50, 110 }, { 150, 110 } };

/* What a test may change about the round. */
typedef struct {
    int      version;        /* 0 = 3 */
    uint8_t  gameType;       /* 0 = tournament */
    int      settings;       /* 1 = a settings record follows the snapshot */
    uint8_t  settingsType;   /* its game type; 0 = the header's */
    uint32_t tickBase;       /* with anchors written when not 0 */
    int      pillRangeRule;  /* world units; 0 = no rule change */
    uint32_t endMs;          /* 0 = 400 s */
    bool     westTakesOwnLine;   /* the west lifts its own line instead of losing it */
    bool     eastTakesBases;     /* the east ends with every base */
    bool     lobbyFirst;         /* an opening snapshot with no map, then the round's */
    int      surrender;          /* 1 the west's team gives up, 2 Delta starts a vote with no team */
    bool     heating;            /* Alpha shoots the west's own pillbox, full and then low */
} RoundOpt;

/* An enemy shoots a pillbox dead, then drives over it. */
static void stealPill(Rec *r, uint32_t deadMs, uint8_t pill, uint8_t taker, uint8_t prev, uint8_t x,
                      uint8_t y, uint32_t base) {
    recAt(r, base + deadMs);
    recPillHealth(r, pill, 0);
    trkPillDead(r, deadMs, pill, taker, x, y);
    recAt(r, base + deadMs + 3000);
    recPillInTank(r, pill, true);
    recPillOwner(r, pill, taker);
    trkCapture(r, deadMs + 3000, ATTR_CAP_TGT_PILL, pill, taker, prev, ATTR_CAP_ENEMY, x, y);
}

static void placePill(Rec *r, uint32_t ms, uint8_t pill, uint8_t player, uint8_t x, uint8_t y,
                      uint32_t base) {
    uint8_t p[3] = { pill, x, y };
    recAt(r, base + ms);
    recEvent(r, log_PillSetPlace, p, 3);
    recPillHealth(r, pill, 15);
    recPillInTank(r, pill, false);
    trkPlace(r, ms, player, x, y);
}

static void buildRound(Rec *r, const RoundOpt *o) {
    static const uint8_t noTanks[MAX_TANKS][2] = { { 0, 0 } };
    uint32_t base = 0;   /* the recording's ms at the round's start */
    uint32_t end = o->endMs ? o->endMs : 400000u;
    uint32_t t;

    recHeader(r, o->version ? o->version : 3, o->gameType ? o->gameType : 2);
    r->tickBase = o->tickBase;
    if (o->lobbyFirst) {
        recSnapshot(r, kPills, 0, kBases, 0, noTanks, false);
        recAt(r, 30000);
        recSnapshot(r, kPills, 8, kBases, 6, kTanks, true);
        base = r->ticks * 20u;
    } else {
        recSnapshot(r, kPills, 8, kBases, 6, kTanks, true);
    }
    if (o->settings) {
        recSettings(r, o->settingsType ? o->settingsType : (uint8_t)(o->gameType ? o->gameType : 2));
    }
    if (o->pillRangeRule) recRule(r, (uint16_t)SIM_RULE_pill_range, (double)o->pillRangeRule);
    if (o->tickBase) {
        /* Anchors every 20 s: the server's clock runs from tickBase. */
        for (t = 1000; t < end; t += 20000) {
            recAt(r, base + t);
            recServerTick(r, o->tickBase + t / 10u);
            recFlush(r);
        }
        /* The anchor test adds its own track records to this quiet round. */
        recQuit(r, base + end);
        return;
    }
    if (o->heating) {
        /* Full armour: heating. */
        recAt(r, base + 90000);
        recPillHealth(r, 2, 14);
        trkPillHit(r, 90000, 2, SEAT_ALPHA, 1);
        /* Bravo takes it down to five. */
        recAt(r, base + 95000);
        recPillHealth(r, 2, 5);
        trkPillHit(r, 95000, 2, SEAT_BRAVO, 9);
        /* Low on armour: a shot from its own side is not heating. */
        recAt(r, base + 98000);
        recPillHealth(r, 2, 4);
        trkPillHit(r, 98000, 2, SEAT_ALPHA, 1);
    }
    if (o->surrender) {
        uint8_t start[3] = { 2, SEAT_DELTA, (uint8_t)(o->surrender == 1 ? 1 : 0) };
        uint8_t done[2] = { 2, 1 };
        recAt(r, base + 100000);
        recEvent(r, log_GameVoteStart, start, 3);
        recAt(r, base + 110000);
        recEvent(r, log_GameVoteEnd, done, 2);
    }
    if (end <= 148000) {
        recQuit(r, base + end);
        return;
    }

    /* Alpha is shot by a pillbox and comes back away from the line. */
    recAt(r, base + 148000);
    recTank(r, SEAT_ALPHA, 0, 0);
    trkKill(r, 148000, NEUTRAL, SEAT_ALPHA, LAST_DEATH_BY_SHELL);
    recAt(r, base + 150000);
    recTank(r, SEAT_ALPHA, 45, 110);
    recTank(r, SEAT_BRAVO, 100, 102);
    recTank(r, SEAT_DELTA, 101, 104);
    trkLgm(r, 160000, SEAT_CHARLIE, SEAT_DELTA);
    trkLgm(r, 190000, SEAT_ALPHA, SEAT_BRAVO);

    if (o->westTakesOwnLine) {
        /* The west picks its own line up and puts it back a minute later. */
        recAt(r, base + 201000);
        recPillInTank(r, 0, true);
        recPillInTank(r, 1, true);
        recAt(r, base + 280000);
        recPillInTank(r, 0, false);
        recPillInTank(r, 1, false);
        recQuit(r, base + end);
        return;
    }

    stealPill(r, 201000, 0, SEAT_BRAVO, SEAT_ALPHA, 97, 100, base);
    stealPill(r, 211000, 1, SEAT_DELTA, SEAT_ALPHA, 97, 103, base);

    /* Charlie lifts the rear pillbox to spike with. */
    recAt(r, base + 250000);
    recPillInTank(r, 3, true);

    /* The east spikes two of the west's bases. */
    placePill(r, 301000, 0, SEAT_BRAVO, 41, 100, base);
    placePill(r, 311000, 1, SEAT_DELTA, 44, 110, base);

    /* The west's spike, right beside a base, alone, in reach of the east's
       rear pillbox. It is shot down twenty seconds later and taken. */
    placePill(r, 320000, 3, SEAT_CHARLIE, 159, 110, base);
    stealPill(r, 340000, 3, SEAT_DELTA, SEAT_CHARLIE, 159, 110, base);

    if (o->eastTakesBases) {
        recAt(r, base + 360000);
        recBaseOwner(r, 0, SEAT_BRAVO);
        recBaseOwner(r, 1, SEAT_BRAVO);
        recBaseOwner(r, 2, SEAT_DELTA);
        trkCapture(r, 360000, ATTR_CAP_TGT_BASE, 0, SEAT_BRAVO, SEAT_ALPHA, ATTR_CAP_ENEMY, 40, 100);
        trkCapture(r, 360000, ATTR_CAP_TGT_BASE, 1, SEAT_BRAVO, SEAT_ALPHA, ATTR_CAP_ENEMY, 40, 110);
        trkCapture(r, 360000, ATTR_CAP_TGT_BASE, 2, SEAT_DELTA, SEAT_CHARLIE, ATTR_CAP_ENEMY, 40, 120);
    }
    recQuit(r, base + end);
}

/* The round as the player called viewer sees it or, bySlot, as the one in
 * slot does. */
static bool planForViewer(const RoundOpt *o, const char *viewer, bool bySlot, int slot, CoachRound *g) {
    Rec r;
    CoachOptions opt;
    uint8_t *trk;
    size_t trkLen;
    bool ok;
    buildRound(&r, o);
    trk = trkBuild(&r, kTeams, kNames, &trkLen);
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = viewer;
    opt.bySlot = bySlot;
    opt.slot = slot;
    ok = coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g);
    free(trk);
    recFree(&r);
    return ok;
}

static bool planFor(const RoundOpt *o, const char *viewer, CoachRound *g) {
    return planForViewer(o, viewer, false, 0, g);
}

/* CoachRound is a few kilobytes of arrays; the tests keep theirs off the stack. */
static CoachRound *newPlan(void) {
    return (CoachRound *)calloc(1, sizeof(CoachRound));
}

/* ── the tests ──────────────────────────────────────────────────── */

/* Sides, the length, what each side holds over time and who won. */
int run_post_game_coach_sides_and_series(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->fail == COACH_OK);
    UT_CHECK(g->sideSize[0] == 2 && g->sideSize[1] == 2);
    UT_CHECK(g->equalSides == 2);
    UT_CHECK(g->logVersion == 3);
    UT_CHECK(g->pillRange == 8);
    UT_CHECK_MSG(g->durMs == 400000u, "durMs %u", g->durMs);
    UT_CHECK(g->nSamples == 81);
    UT_CHECK(g->nMinutes == 7);
    /* The start: four pillboxes and three bases a side, all bases safe. */
    UT_CHECK(g->pills[0][0] == 4 && g->pills[1][0] == 4);
    UT_CHECK(g->bases[0][0] == 3 && g->bases[1][0] == 3);
    UT_CHECK(g->safeBases[0][0] == 3 && g->safeBases[1][0] == 3);
    UT_CHECK(g->linePills[0][0] == 3 && g->linePills[1][0] == 3);
    /* 215 s: two of the west's line are gone and are in the east's tanks. */
    UT_CHECK_MSG(g->pills[0][43] == 2 && g->pills[1][43] == 4, "pills %d %d", g->pills[0][43],
                 g->pills[1][43]);
    UT_CHECK(g->linePills[0][43] == 0);
    /* The end: the east has put both down and taken the west's spike. */
    UT_CHECK_MSG(g->pills[0][80] == 1 && g->pills[1][80] == 6, "pills %d %d", g->pills[0][80],
                 g->pills[1][80]);
    UT_CHECK(g->safeBases[0][80] == 1 && g->safeBases[1][80] == 3);
    UT_CHECK(g->winner == 1);
    /* The players, with the viewer's side as side 0. */
    UT_CHECK(g->players[SEAT_ALPHA].present && g->players[SEAT_ALPHA].side == 0);
    UT_CHECK(g->players[SEAT_CHARLIE].side == 0);
    UT_CHECK(g->players[SEAT_BRAVO].side == 1 && g->players[SEAT_DELTA].side == 1);
    UT_CHECK(g->players[SEAT_DELTA].isBot == 1 && g->players[SEAT_BRAVO].isBot == 0);
    UT_CHECK(strcmp(g->players[SEAT_CHARLIE].name, "Charlie") == 0);
    UT_CHECK(!g->players[4].present);
    UT_CHECK(g->players[SEAT_BRAVO].pillsTaken == 1 && g->players[SEAT_DELTA].pillsTaken == 2);
    UT_CHECK(g->players[SEAT_BRAVO].pillsPlaced == 1 && g->players[SEAT_CHARLIE].pillsPlaced == 1);
    UT_CHECK(g->players[SEAT_ALPHA].tanksLost == 1 && g->players[SEAT_ALPHA].buildersLost == 1);
    UT_CHECK(g->players[SEAT_CHARLIE].buildersLost == 1 && g->players[SEAT_BRAVO].tanksLost == 0);
done:
    free(g);
    return rc;
}

/* The same round seen from the other side: every side-indexed number swaps. */
int run_post_game_coach_viewer_side(void) {
    RoundOpt o;
    CoachRound *a = newPlan(), *b = newPlan();
    int rc = 0, k;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", a));
    UT_CHECK(planFor(&o, "Delta", b));
    UT_CHECK(b->winner == 0 && a->winner == 1);
    UT_CHECK(b->players[SEAT_DELTA].side == 0 && b->players[SEAT_ALPHA].side == 1);
    for (k = 0; k < a->nSamples; k++) {
        UT_CHECK(a->pills[0][k] == b->pills[1][k] && a->pills[1][k] == b->pills[0][k]);
        UT_CHECK(a->safeBases[0][k] == b->safeBases[1][k]);
        UT_CHECK(a->linePills[0][k] == b->linePills[1][k] && a->linePills[1][k] == b->linePills[0][k]);
    }
    UT_CHECK(a->lineBrokenMs[0] == b->lineBrokenMs[1]);
    UT_CHECK(a->stealShare[1].num == b->stealShare[0].num);
    UT_CHECK(a->nSpikes[0] == b->nSpikes[1] && a->nSpikes[1] == b->nSpikes[0]);
    /* The loser is told why its own line broke; the winner how it broke the
       other side's. Either way it is the west's line. */
    UT_CHECK(a->why.present && a->why.owner == 0);
    UT_CHECK(b->why.present && b->why.owner == 1);
    UT_CHECK(a->why.ms == b->why.ms && a->why.linePills == b->why.linePills);
    /* Picked by slot, it is the same round; -1 is the first player, and a
       slot with nobody in it is nobody. */
    UT_CHECK(planForViewer(&o, NULL, true, SEAT_DELTA, a));
    UT_CHECK(memcmp(a, b, sizeof(*a)) == 0);
    UT_CHECK(planForViewer(&o, NULL, true, -1, a) && a->players[a->self.slot].present);
    UT_CHECK(!planForViewer(&o, NULL, true, COACH_SLOTS - 1, a) && a->fail == COACH_FAIL_VIEWER);
done:
    free(a);
    free(b);
    return rc;
}

/* The opening ends at the first pillbox taken from the other side; steals
 * are counted by minute and by side. */
int run_post_game_coach_opening_and_steals(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK_MSG(g->openEndMs == 204000u, "openEndMs %u", g->openEndMs);
    UT_CHECK(g->openX == 97 && g->openY == 100);
    UT_CHECK(g->basesAtOpen[0] == 3 && g->basesAtOpen[1] == 3);
    /* Sampled at 200 s, a second before the first pillbox is shot down. */
    UT_CHECK(g->pillsAtOpen[0] == 4 && g->pillsAtOpen[1] == 4);
    UT_CHECK(g->steals[1][3] == 2 && g->steals[1][5] == 1 && g->steals[1][4] == 0);
    UT_CHECK(g->steals[0][3] == 0 && g->steals[0][5] == 0);
    UT_CHECK(g->stealShare[0].num == 0 && g->stealShare[0].den == 3);
    UT_CHECK(g->stealShare[1].num == 3 && g->stealShare[1].den == 3);
    /* Around the first break, 215 s: the two line pillboxes, not the spike. */
    UT_CHECK(g->stealsNearBreak[1] == 2 && g->stealsNearBreak[0] == 0);
    /* All three of the west's pillboxes the east shot down, the east kept. */
    UT_CHECK(g->deadLost[0].num == 3 && g->deadLost[0].den == 3);
    UT_CHECK(g->deadLost[1].den == 0);
done:
    free(g);
    return rc;
}

/* A round nobody takes a pillbox in is all opening and has no break. */
int run_post_game_coach_quiet_round(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    o.endMs = 140000;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->openEndMs == g->durMs);
    UT_CHECK(g->lineFormedMs[0] == 0 && g->lineFormedMs[1] == 0);
    UT_CHECK(g->lineBrokenMs[0] == COACH_NONE_MS && g->lineBrokenMs[1] == COACH_NONE_MS);
    UT_CHECK(g->closedMs[0] == COACH_NONE_MS && g->closedMs[1] == COACH_NONE_MS);
    UT_CHECK(g->nSpikes[0] == 0 && g->nSpikes[1] == 0);
    UT_CHECK(!g->why.present);
    UT_CHECK(g->winner == -1);
    UT_CHECK(g->stealShare[0].den == 0);
done:
    free(g);
    return rc;
}

/* Each side's line forms at the start; the west's is broken when the east
 * ends up with its pillboxes. */
int run_post_game_coach_line_broken(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->lineFormedMs[0] == 0 && g->lineFormedMs[1] == 0);
    UT_CHECK_MSG(g->nLineEvents[0] == 2, "west line events %d", g->nLineEvents[0]);
    UT_CHECK(g->lineEvents[0][0].kind == COACH_LINE_FORMED && g->lineEvents[0][0].ms == 0);
    /* Three pillboxes from y=100 to y=106 cover seven squares. */
    UT_CHECK_MSG(g->lineEvents[0][0].span == 7, "formed span %d", g->lineEvents[0][0].span);
    UT_CHECK(g->lineEvents[0][1].kind == COACH_LINE_BROKEN);
    UT_CHECK_MSG(g->lineEvents[0][1].ms == 215000u, "broken at %u", g->lineEvents[0][1].ms);
    UT_CHECK(g->lineBrokenMs[0] == 215000u);
    UT_CHECK(g->lineMax[0] == 3);
    /* The east's line is never broken. With the west's line gone the front
       moves away from it, so it ends as a line with its pillboxes still the
       east's. */
    UT_CHECK(g->lineBrokenMs[1] == COACH_NONE_MS);
    UT_CHECK_MSG(g->nLineEvents[1] == 2, "east line events %d", g->nLineEvents[1]);
    UT_CHECK(g->lineEvents[1][1].kind == COACH_LINE_ENDED);
    UT_CHECK(g->pills[1][80] == 6);
done:
    free(g);
    return rc;
}

/* A side that lifts its own line has not had it broken, and gets a
 * "re-formed" event when it puts the line back. */
int run_post_game_coach_line_taken_apart(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    o.westTakesOwnLine = true;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK_MSG(g->nLineEvents[0] == 3, "west line events %d", g->nLineEvents[0]);
    UT_CHECK(g->lineEvents[0][1].kind == COACH_LINE_ENDED);
    UT_CHECK_MSG(g->lineEvents[0][1].ms == 205000u, "apart at %u", g->lineEvents[0][1].ms);
    UT_CHECK(g->lineEvents[0][2].kind == COACH_LINE_REFORMED && g->lineEvents[0][2].ms == 280000u);
    UT_CHECK(g->lineBrokenMs[0] == COACH_NONE_MS);
    UT_CHECK(!g->why.present);
done:
    free(g);
    return rc;
}

/* The minute before the west's line broke: nobody there to defend it, the
 * east there in numbers, a thin line, no safe base near. */
int run_post_game_coach_why_line_broke(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    const CoachWhy *y = &g->why;
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(y->present && y->owner == 0 && y->ms == 215000u);
    /* Whole for all of the minute before, so from its start. */
    UT_CHECK_MSG(y->lineMs == 155000u, "fullest at %u", y->lineMs);
    UT_CHECK_MSG(y->x == 97 && y->y == 103, "middle %d,%d", y->x, y->y);
    UT_CHECK_MSG(y->span == 7, "span %d", y->span);
    UT_CHECK(y->linePills == 3);
    /* The end pillboxes of a row of three have one neighbour each. */
    UT_CHECK(y->weakPills == 2);
    UT_CHECK(y->enemyPills == 3);
    UT_CHECK_MSG(y->noDefenderPct == 100 && y->outnumberedPct == 100, "none %d out %d",
                 y->noDefenderPct, y->outnumberedPct);
    UT_CHECK_MSG(y->tailNoDefenderS == 61 && y->tailAttackers == 2, "tail %d of %d", y->tailNoDefenderS,
                 y->tailAttackers);
    UT_CHECK(y->tanksLost == 1 && y->tanksLostToPills == 1);
    UT_CHECK(y->buildersLost == 2);
    UT_CHECK(y->safeBasesNear == 0);
    UT_CHECK(y->tagTanks == COACH_CAUSE_COST);
    UT_CHECK(y->tagThin == COACH_CAUSE_COST);
    UT_CHECK(y->tagLosses == COACH_CAUSE_SMALL);
    UT_CHECK(y->tagBases == COACH_CAUSE_COST);
done:
    free(g);
    return rc;
}

/* Where the coach's replay markers go: the weak line pillboxes, the dead
 * pillboxes the enemy kept, and the enemy pillboxes over the bases. */
int run_post_game_coach_marks(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    const CoachWhy *y = &g->why;
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    /* The two ends of the row of three. */
    UT_CHECK(y->weakPills == 2);
    UT_CHECK_MSG(y->weakX[0] == 97 && y->weakY[0] == 100, "weak 0 %d,%d", y->weakX[0], y->weakY[0]);
    UT_CHECK_MSG(y->weakX[1] == 97 && y->weakY[1] == 106, "weak 1 %d,%d", y->weakX[1], y->weakY[1]);
    UT_CHECK(g->ownLine.weakX[1] == 97 && g->ownLine.weakY[1] == 106);
    /* No safe base near the line, so nowhere to mark. */
    UT_CHECK(y->safeBasesNear == 0 && y->safeBaseX == 0 && y->safeBaseY == 0);
    /* The three the east shot down and kept, where each was shot down. */
    UT_CHECK_MSG(g->nDeadKept[0] == 3, "dead kept %d", g->nDeadKept[0]);
    UT_CHECK(g->deadKeptX[0][0] == 97 && g->deadKeptY[0][0] == 100);
    UT_CHECK(g->deadKeptX[0][1] == 97 && g->deadKeptY[0][1] == 103);
    UT_CHECK(g->deadKeptX[0][2] == 159 && g->deadKeptY[0][2] == 110);
    UT_CHECK(g->nDeadKept[1] == 0);
    /* Closed off at 305 s by the one spike down by then; the second went
       down at 311 s. */
    UT_CHECK_MSG(g->nClosedPills[0] == 1, "closed pills %d", g->nClosedPills[0]);
    UT_CHECK(g->closedPillX[0][0] == 41 && g->closedPillY[0][0] == 100);
    UT_CHECK(g->nClosedPills[1] == 0);
done:
    free(g);
    return rc;
}

/* Pillboxes put down in reach of an enemy base. */
int run_post_game_coach_spikes(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    const CoachSpike *s;
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    /* The west's: beside the base, alone, one enemy pillbox in reach, down in
       twenty seconds and kept by the east. */
    UT_CHECK_MSG(g->nSpikes[0] == 1, "west spikes %d", g->nSpikes[0]);
    s = &g->spikes[0][0];
    UT_CHECK(s->ms == 320000u && s->x == 159 && s->y == 110);
    UT_CHECK(s->beside == 1 && s->alone == 1 && s->enemyPills == 1);
    UT_CHECK_MSG(s->lifeMs == 20000u, "life %u", s->lifeMs);
    UT_CHECK(s->taker == COACH_TAKER_ENEMY);
    UT_CHECK(g->spikesDown[0].num == 1 && g->spikesDown[0].den == 1);
    UT_CHECK(g->lonePlaced[0].num == 1 && g->lonePlaced[0].den == 1);
    /* The east's two stand to the end; only the first is right beside. */
    UT_CHECK_MSG(g->nSpikes[1] == 2, "east spikes %d", g->nSpikes[1]);
    UT_CHECK(g->spikes[1][0].beside == 1 && g->spikes[1][1].beside == 0);
    UT_CHECK(g->spikes[1][0].taker == COACH_TAKER_STANDING);
    UT_CHECK(g->spikes[1][0].lifeMs == 99000u && g->spikes[1][1].lifeMs == 89000u);
    UT_CHECK(g->spikes[1][0].enemyPills == 0);
    UT_CHECK(g->spikesDown[1].num == 0 && g->spikesDown[1].den == 2);
    /* Neither was in reach of a west pillbox, so neither counts as put down
       under fire. */
    UT_CHECK(g->lonePlaced[1].den == 0);
done:
    free(g);
    return rc;
}

/* A side is closed off once it has had two safe bases or fewer for a minute. */
int run_post_game_coach_bases_closed_off(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->safeBases[0][60] == 3);
    UT_CHECK(g->safeBases[0][61] == 2);
    UT_CHECK(g->safeBases[0][63] == 1);
    UT_CHECK_MSG(g->closedMs[0] == 305000u, "closed at %u", g->closedMs[0]);
    UT_CHECK(g->basesAtClosed[0] == 3 && g->safeAtClosed[0] == 2);
    /* The base the first spike sits beside. */
    UT_CHECK(g->closedX[0] == 40 && g->closedY[0] == 100);
    UT_CHECK(g->closedMs[1] == COACH_NONE_MS);
    /* Samples from minute two on: 57 of them, the last 20 with few safe. */
    UT_CHECK_MSG(g->fewSafe[0].num == 20 && g->fewSafe[0].den == 57, "few safe %d/%d",
                 g->fewSafe[0].num, g->fewSafe[0].den);
    /* The west's spike covered one east base for the four samples it stood. */
    UT_CHECK_MSG(g->fewSafe[1].num == 4 && g->fewSafe[1].den == 57, "east few safe %d/%d",
                 g->fewSafe[1].num, g->fewSafe[1].den);
done:
    free(g);
    return rc;
}

/* A side that owns only two bases, both safe, is small and not closed off. */
int run_post_game_coach_small_side_not_closed(void) {
    Rec r;
    CoachRound *g = newPlan();
    CoachOptions opt;
    RecBase bases[6];
    uint8_t *trk = NULL;
    size_t trkLen = 0;
    int rc = 0;
    memcpy(bases, kBases, sizeof(bases));
    bases[2].owner = NEUTRAL;
    recHeader(&r, 3, 2);
    recSnapshot(&r, kPills, 8, bases, 6, kTanks, true);
    recQuit(&r, 300000);
    trk = trkBuild(&r, kTeams, kNames, &trkLen);
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = "Alpha";
    UT_CHECK(coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g));
    UT_CHECK(g->bases[0][30] == 2 && g->safeBases[0][30] == 2);
    UT_CHECK(g->closedMs[0] == COACH_NONE_MS);
    UT_CHECK(g->fewSafe[0].num == 0 && g->fewSafe[0].den == 37);
done:
    free(trk);
    recFree(&r);
    free(g);
    return rc;
}

/* A side that ends with every base has won, whatever the pillboxes say. */
int run_post_game_coach_winner_all_bases(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    o.eastTakesBases = true;
    UT_CHECK(planFor(&o, "Bravo", g));
    UT_CHECK(g->winner == 0);
    UT_CHECK(g->bases[0][80] == 6 && g->bases[1][80] == 0);
    UT_CHECK(g->players[SEAT_BRAVO].basesTaken == 2 && g->players[SEAT_DELTA].basesTaken == 1);
done:
    free(g);
    return rc;
}

/* A side that gives up has lost. */
int run_post_game_coach_winner_surrender(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    o.endMs = 140000;
    o.surrender = 1;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->winner == 1);
    UT_CHECK(planFor(&o, "Bravo", g));
    UT_CHECK(g->winner == 0);
    /* A vote with no team is the team of whoever started it: Delta's. */
    o.surrender = 2;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->winner == 0);
done:
    free(g);
    return rc;
}

/* A side's shots at its own pillbox count as heating unless it is low. */
int run_post_game_coach_heating(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    o.endMs = 140000;
    o.heating = true;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK_MSG(g->heatHits[0] == 1 && g->heatHits[1] == 0, "heat %d %d", g->heatHits[0], g->heatHits[1]);
    UT_CHECK(g->players[SEAT_ALPHA].heatHits == 1 && g->players[SEAT_BRAVO].heatHits == 0);
    o.heating = false;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->heatHits[0] == 0);
done:
    free(g);
    return rc;
}

/* The reach of a pillbox comes from the recording: a rule change in the log,
 * or the opening rules in scripts.json. */
int run_post_game_coach_pill_range_rule(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    Rec r;
    CoachOptions opt;
    uint8_t *trk = NULL;
    size_t trkLen = 0;
    int rc = 0;
    memset(&o, 0, sizeof(o));
    memset(&r, 0, sizeof(r));
    o.pillRangeRule = 2 * 256;
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->pillRange == 2);
    /* With a reach of two squares only the pillbox right beside a base is a
       spike, and one base stops being safe, not two. */
    UT_CHECK_MSG(g->nSpikes[1] == 1 && g->nSpikes[0] == 1, "spikes %d %d", g->nSpikes[0], g->nSpikes[1]);
    UT_CHECK(g->safeBases[0][80] == 2);
    UT_CHECK(g->closedMs[0] == 305000u);

    memset(&o, 0, sizeof(o));
    buildRound(&r, &o);
    trk = trkBuild(&r, kTeams, kNames, &trkLen);
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = "Alpha";
    UT_CHECK(coachRoundDerive(r.d, r.n, trk, trkLen, "{\"rules\":{\"pill_range\": 1024,\"x\":1}}", &opt, g));
    UT_CHECK(g->pillRange == 4);
    /* The caller's own value is used only when the recording gives none. */
    opt.pillRange = 6;
    UT_CHECK(coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g));
    UT_CHECK(g->pillRange == 6);
done:
    free(trk);
    recFree(&r);
    free(g);
    return rc;
}

/* An older recording packs a pillbox's index and armour into one byte. */
int run_post_game_coach_version_two_log(void) {
    RoundOpt o;
    CoachRound *a = newPlan(), *b = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", a));
    o.version = 2;
    UT_CHECK(planFor(&o, "Alpha", b));
    UT_CHECK(b->logVersion == 2);
    b->logVersion = 3;
    UT_CHECK(memcmp(a, b, sizeof(*a)) == 0);
done:
    free(a);
    free(b);
    return rc;
}

/* A recording that opens in the lobby: times count from the round's start. */
int run_post_game_coach_lobby_first(void) {
    RoundOpt o;
    CoachRound *a = newPlan(), *b = newPlan();
    int rc = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", a));
    o.lobbyFirst = true;
    UT_CHECK(planFor(&o, "Alpha", b));
    UT_CHECK_MSG(b->durMs == 400000u, "durMs %u", b->durMs);
    UT_CHECK(b->lineBrokenMs[0] == a->lineBrokenMs[0]);
    UT_CHECK(b->openEndMs == a->openEndMs);
    UT_CHECK(b->closedMs[0] == a->closedMs[0]);
    UT_CHECK(memcmp(&a->why, &b->why, sizeof(a->why)) == 0);
done:
    free(a);
    free(b);
    return rc;
}

/* Track ticks are the server's; the log's tick anchors place them. */
int run_post_game_coach_tick_anchors(void) {
    Rec r;
    RoundOpt o;
    CoachRound *g = newPlan();
    CoachOptions opt;
    uint8_t *trk = NULL;
    size_t trkLen = 0;
    int rc = 0;
    memset(&o, 0, sizeof(o));
    memset(&r, 0, sizeof(r));
    o.tickBase = 500000;
    o.endMs = 200000;
    buildRound(&r, &o);
    /* A capture 90 s in, by the server's clock. */
    trkCapture(&r, 90000, ATTR_CAP_TGT_PILL, 0, SEAT_BRAVO, SEAT_ALPHA, ATTR_CAP_ENEMY, 97, 100);
    trk = trkBuild(&r, kTeams, kNames, &trkLen);
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = "Alpha";
    UT_CHECK(coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g));
    UT_CHECK_MSG(g->openEndMs == 90000u, "openEndMs %u", g->openEndMs);
    UT_CHECK(g->steals[1][1] == 1);
done:
    free(trk);
    recFree(&r);
    free(g);
    return rc;
}

/* Recordings there is no coaching for, and why. */
int run_post_game_coach_none(void) {
    Rec r;
    RoundOpt o;
    CoachRound *g = newPlan();
    CoachOptions opt;
    uint8_t *trk = NULL;
    size_t trkLen = 0;
    uint8_t teams[MAX_TANKS];
    int rc = 0;
    memset(&r, 0, sizeof(r));
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = "Alpha";

    memset(&o, 0, sizeof(o));
    o.gameType = 4;
    UT_CHECK(!planFor(&o, "Alpha", g));
    UT_CHECK(g->fail == COACH_FAIL_NOT_CLASSIC && g->nSamples == 0);

    /* An open game, and a strict tournament, which is a classic one. */
    o.gameType = 1;
    UT_CHECK(!planFor(&o, "Alpha", g));
    UT_CHECK(g->fail == COACH_FAIL_NOT_CLASSIC);
    o.gameType = 3;
    UT_CHECK(planFor(&o, "Alpha", g));

    /* The settings the round was played with say what the header's did not:
       a lobby that changed the game type after the recording opened. */
    memset(&o, 0, sizeof(o));
    o.settings = 1;
    o.settingsType = 1;
    UT_CHECK(!planFor(&o, "Alpha", g));
    UT_CHECK(g->fail == COACH_FAIL_NOT_CLASSIC);
    o.gameType = 1;
    o.settingsType = 2;
    UT_CHECK(planFor(&o, "Alpha", g));

    memset(&o, 0, sizeof(o));
    UT_CHECK(!planFor(&o, "Echo", g));
    UT_CHECK(g->fail == COACH_FAIL_VIEWER);
    UT_CHECK(!planFor(&o, NULL, g));
    UT_CHECK(g->fail == COACH_FAIL_VIEWER);

    o.endMs = 40000;
    UT_CHECK(!planFor(&o, "Alpha", g));
    UT_CHECK(g->fail == COACH_FAIL_SHORT);

    memset(&o, 0, sizeof(o));
    buildRound(&r, &o);
    UT_CHECK(!coachRoundDerive(r.d, r.n, NULL, 0, NULL, &opt, g));
    UT_CHECK(g->fail == COACH_FAIL_NO_TRACK);

    /* Three teams, then one. */
    memcpy(teams, kTeams, sizeof(teams));
    teams[SEAT_DELTA] = 3;
    trk = trkBuild(&r, teams, kNames, &trkLen);
    UT_CHECK(!coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g));
    UT_CHECK(g->fail == COACH_FAIL_SIDES);
    free(trk);
    memset(teams, 0, sizeof(teams));
    teams[0] = teams[1] = teams[2] = teams[3] = 1;
    trk = trkBuild(&r, teams, kNames, &trkLen);
    UT_CHECK(!coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g));
    UT_CHECK(g->fail == COACH_FAIL_SIDES);
    free(trk);
    trk = trkBuild(&r, kTeams, kNames, &trkLen);

    /* Not a recording, an unframed one, and one cut off at every length:
       none may read past the end, and a cut one either fails or gives a
       shorter round. */
    UT_CHECK(!coachRoundDerive((const uint8_t *)"nonsense", 8, trk, trkLen, NULL, &opt, g));
    UT_CHECK(g->fail == COACH_FAIL_FORMAT);
    /* The log versions from before there was a track. */
    r.d[8] = 1;
    UT_CHECK(!coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, g));
    UT_CHECK(g->fail == COACH_FAIL_NO_TRACK);
    r.d[8] = 3;
    {
        size_t cut;
        for (cut = 0; cut < r.n; cut += 7) {
            uint8_t *copy = (uint8_t *)malloc(cut ? cut : 1);
            memcpy(copy, r.d, cut);
            if (coachRoundDerive(copy, cut, trk, trkLen, NULL, &opt, g)) {
                UT_CHECK(g->durMs <= 400000u && g->durMs >= 60000u);
            } else {
                UT_CHECK(g->fail == COACH_FAIL_FORMAT || g->fail == COACH_FAIL_SHORT ||
                         g->fail == COACH_FAIL_SIDES || g->fail == COACH_FAIL_VIEWER);
            }
            free(copy);
        }
        for (cut = sizeof(AttrTrackHeader); cut < trkLen; cut += 5) {
            UT_CHECK(coachRoundDerive(r.d, r.n, trk, cut, NULL, &opt, g));
        }
    }
done:
    free(trk);
    recFree(&r);
    free(g);
    return rc;
}

/* ── a .wbv ─────────────────────────────────────────────────────── */

typedef struct {
    uint8_t *d;
    size_t   n, cap;
    uint8_t  dir[1024];
    size_t   dirN;
    unsigned count;
} Zip;

static void zipRaw(Zip *z, const void *src, size_t n) {
    if (z->n + n > z->cap) {
        z->cap = (z->n + n) * 2 + 256;
        z->d = (uint8_t *)realloc(z->d, z->cap);
    }
    memcpy(z->d + z->n, src, n);
    z->n += n;
}

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

static void zipAdd(Zip *z, const char *name, const uint8_t *data, size_t len, bool deflated) {
    uint8_t local[30], central[46];
    uint8_t *body = (uint8_t *)malloc(len + len / 8 + 64);
    size_t bodyLen = len, nameLen = strlen(name);
    uint32_t offset = (uint32_t)z->n;
    if (deflated) {
        z_stream zs;
        memset(&zs, 0, sizeof(zs));
        deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
        zs.next_in = (Bytef *)data;
        zs.avail_in = (uInt)len;
        zs.next_out = body;
        zs.avail_out = (uInt)(len + len / 8 + 64);
        deflate(&zs, Z_FINISH);
        bodyLen = zs.total_out;
        deflateEnd(&zs);
    } else {
        memcpy(body, data, len);
    }
    memset(local, 0, sizeof(local));
    put32(local, 0x04034b50u);
    put16(local + 8, deflated ? 8 : 0);
    put32(local + 18, (uint32_t)bodyLen);
    put32(local + 22, (uint32_t)len);
    put16(local + 26, (uint32_t)nameLen);
    zipRaw(z, local, 30);
    zipRaw(z, name, nameLen);
    zipRaw(z, body, bodyLen);
    memset(central, 0, sizeof(central));
    put32(central, 0x02014b50u);
    put16(central + 10, deflated ? 8 : 0);
    put32(central + 20, (uint32_t)bodyLen);
    put32(central + 24, (uint32_t)len);
    put16(central + 28, (uint32_t)nameLen);
    put32(central + 42, offset);
    memcpy(z->dir + z->dirN, central, 46);
    memcpy(z->dir + z->dirN + 46, name, nameLen);
    z->dirN += 46 + nameLen;
    z->count++;
    free(body);
}

static void zipEnd(Zip *z) {
    uint8_t eocd[22];
    uint32_t dirAt = (uint32_t)z->n;
    zipRaw(z, z->dir, z->dirN);
    memset(eocd, 0, sizeof(eocd));
    put32(eocd, 0x06054b50u);
    put16(eocd + 8, z->count);
    put16(eocd + 10, z->count);
    put32(eocd + 12, (uint32_t)z->dirN);
    put32(eocd + 16, dirAt);
    zipRaw(z, eocd, 22);
}

/* The round from a .wbv's bytes is the round from its members, stored or
 * deflated, and its scripts.json rules are read. */
int run_post_game_coach_from_wbv(void) {
    static const char rules[] = "{\"rules\":{\"pill_range\":1536}}";
    Rec r;
    RoundOpt o;
    Zip z, z2;
    CoachRound *a = newPlan(), *b = newPlan();
    CoachOptions opt;
    uint8_t *trk = NULL;
    size_t trkLen = 0;
    int rc = 0;
    memset(&o, 0, sizeof(o));
    memset(&z, 0, sizeof(z));
    memset(&z2, 0, sizeof(z2));
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = "Alpha";
    buildRound(&r, &o);
    trk = trkBuild(&r, kTeams, kNames, &trkLen);
    UT_CHECK(coachRoundDerive(r.d, r.n, trk, trkLen, NULL, &opt, a));

    zipAdd(&z, "log.dat", r.d, r.n, true);
    zipAdd(&z, ATTRIBUTION_TRACK_MEMBER, trk, trkLen, false);
    zipEnd(&z);
    UT_CHECK(coachRoundFromWbv(z.d, z.n, &opt, b));
    UT_CHECK(memcmp(a, b, sizeof(*a)) == 0);

    zipAdd(&z2, "scripts.json", (const uint8_t *)rules, sizeof(rules) - 1, true);
    zipAdd(&z2, ATTRIBUTION_TRACK_MEMBER, trk, trkLen, true);
    zipAdd(&z2, "log.dat", r.d, r.n, false);
    zipEnd(&z2);
    UT_CHECK(coachRoundFromWbv(z2.d, z2.n, &opt, b));
    UT_CHECK(b->pillRange == 6);

    /* Not an archive, and an archive cut short. */
    UT_CHECK(!coachRoundFromWbv(r.d, r.n, &opt, b));
    UT_CHECK(b->fail == COACH_FAIL_FORMAT);
    UT_CHECK(!coachRoundFromWbv(z.d, z.n - 30, &opt, b));
    UT_CHECK(!coachRoundFromWbv(NULL, 0, &opt, b));
done:
    free(trk);
    free(z.d);
    free(z2.d);
    recFree(&r);
    free(a);
    free(b);
    return rc;
}

/* The bands file. */
int run_post_game_coach_bands_parse(void) {
    static const char text[] =
        "# winning sides, lower quartile, median, upper quartile\n"
        "shape1.games=120\r\n"
        "shape1.steal_share=52,61,74\n"
        "shape2.dead_lost=20,35,50\n"
        "shape2.few_safe=0,4,19\n"
        "shape2.unknown_row=1,2,3\n"
        "shape3.steal_share=70,60,80\n"      /* out of order: skipped */
        "shape4.steal_share=1,2,3\n"         /* no such shape: skipped */
        "shape3.games=9";
    CoachBands b;
    UT_ASSERT(coachBandsParse(text, sizeof(text) - 1, &b));
    UT_ASSERT(b.loaded == 1);
    UT_ASSERT(b.games[1] == 120 && b.games[2] == 0 && b.games[3] == 9);
    UT_ASSERT(b.band[1][COACH_BAND_STEAL_SHARE].have == 1);
    UT_ASSERT(b.band[1][COACH_BAND_STEAL_SHARE].lowPct == 52);
    UT_ASSERT(b.band[1][COACH_BAND_STEAL_SHARE].midPct == 61);
    UT_ASSERT(b.band[1][COACH_BAND_STEAL_SHARE].highPct == 74);
    UT_ASSERT(b.band[1][COACH_BAND_DEAD_LOST].have == 0);
    UT_ASSERT(b.band[2][COACH_BAND_DEAD_LOST].midPct == 35);
    UT_ASSERT(b.band[2][COACH_BAND_FEW_SAFE].lowPct == 0 && b.band[2][COACH_BAND_FEW_SAFE].highPct == 19);
    UT_ASSERT(b.band[3][COACH_BAND_STEAL_SHARE].have == 0);
    UT_ASSERT(!coachBandsParse("nothing here\n", 13, &b));
    UT_ASSERT(b.loaded == 0);
    UT_ASSERT(!coachBandsParse(NULL, 0, &b));
    return 0;
}

/* ── the coach ──────────────────────────────────────────────────── */

/* A round with nothing in it but a result, for the coach's ranking. */
static CoachRound *coachPlan(int winner) {
    CoachRound *g = newPlan();
    int s;
    if (g == NULL) return NULL;
    g->fail = COACH_OK;
    g->winner = (int8_t)winner;
    g->durMs = 600000u;
    g->openEndMs = 60000u;
    g->basesAtOpen[0] = g->basesAtOpen[1] = 4;
    for (s = 0; s < 2; s++) {
        g->lineFormedMs[s] = g->lineBrokenMs[s] = g->closedMs[s] = g->deadLostMs[s] = COACH_NONE_MS;
    }
    /* Level at the opening is something that went well; most tests want a
       clean slate, so the viewer starts one base behind. */
    g->basesAtOpen[0] = 3;
    return g;
}

static void coachOwnLine(CoachRound *g, uint8_t thin, uint8_t tanks, uint8_t bases, uint8_t builders) {
    CoachWhy *y = &g->ownLine;
    g->lineFormedMs[0] = 100000u;
    g->lineBrokenMs[0] = 300000u;
    y->present = 1;
    y->owner = 0;
    y->ms = 300000u;
    y->x = 90;
    y->y = 91;
    y->span = 9;
    y->linePills = 3;
    y->weakPills = 2;
    y->tagThin = thin;
    y->tagTanks = tanks;
    y->tagBases = bases;
    y->outnumberedPct = 60;
    y->noDefenderPct = 80;
    y->buildersLost = builders;
}

/* The biggest cost first, and never more than three pages of fixes. */
int run_post_game_coach_pages_order(void) {
    CoachRound *g = coachPlan(1);
    CoachPages c;
    int rc = 0;
    UT_CHECK(g != NULL);
    coachOwnLine(g, COACH_CAUSE_COST, COACH_CAUSE_COST, COACH_CAUSE_FINE, 0);
    g->closedMs[0] = 400000u;
    g->closedX[0] = 40;
    g->closedY[0] = 41;
    g->basesAtClosed[0] = 5;
    g->safeAtClosed[0] = 1;
    g->fewSafe[0].num = 80;
    g->fewSafe[0].den = 100;
    g->deadLost[0].num = 3;
    g->deadLost[0].den = 3;
    g->deadLostMs[0] = 250000u;
    g->basesAtOpen[0] = 2;      /* two behind at the opening */
    coachPagesBuild(g, &c);
    UT_CHECK_MSG(c.nFix == COACH_FIX_MAX, "fixes %d", c.nFix);
    /* Closed off for 80% of the time: 43 x 80. Every dead pillbox kept:
       30 x 100. A thin line: 26 x 100. Tanks away from the line for 80% of
       the minute, 23 x 80, and the opening, 21 x 60, do not make the three. */
    UT_CHECK_MSG(c.fix[0].kind == COACH_FIX_CLOSED && c.fix[0].score == 3440, "first %d %d", c.fix[0].kind,
                 c.fix[0].score);
    UT_CHECK_MSG(c.fix[1].kind == COACH_FIX_DEAD_PILLS && c.fix[1].score == 3000, "second %d %d",
                 c.fix[1].kind, c.fix[1].score);
    UT_CHECK_MSG(c.fix[2].kind == COACH_FIX_LINE_THIN && c.fix[2].score == 2600, "third %d %d", c.fix[2].kind,
                 c.fix[2].score);
    /* What each page shows and where the replay goes. */
    UT_CHECK(c.fix[0].ms == 400000u && c.fix[0].x == 40 && c.fix[0].y == 41);
    UT_CHECK(c.fix[0].a == 5 && c.fix[0].b == 1 && c.fix[0].lostIn10 == 8);
    UT_CHECK(c.fix[1].a == 3 && c.fix[1].b == 3 && c.fix[1].atMs == 250000u);
    UT_CHECK(c.fix[2].ms == 240000u && c.fix[2].atMs == 300000u && c.fix[2].x == 90 && c.fix[2].y == 91);
    /* A thin line's page starts where the line stood at its fullest. */
    g->ownLine.lineMs = 270000u;
    coachPagesBuild(g, &c);
    UT_CHECK(c.fix[2].kind == COACH_FIX_LINE_THIN && c.fix[2].ms == 270000u);
    g->ownLine.lineMs = 0;
    coachPagesBuild(g, &c);
    UT_CHECK(c.fix[2].span == 9 && c.fix[0].span == 0);
    UT_CHECK(c.fix[2].a == 3 && c.fix[2].b == 2);
    UT_CHECK(c.nWell == 0);
done:
    free(g);
    return rc;
}

/* Fewer than three things wrong gives fewer than three pages. */
int run_post_game_coach_pages_fewer(void) {
    CoachRound *g = coachPlan(1);
    CoachPages c;
    CoachItem fx[COACH_FIX_COUNT], wl[COACH_WELL_COUNT];
    int rc = 0;
    UT_CHECK(g != NULL);
    coachOwnLine(g, COACH_CAUSE_SMALL, COACH_CAUSE_COST, COACH_CAUSE_FINE, 0);
    coachPagesBuild(g, &c);
    UT_CHECK_MSG(c.nFix == 1 && c.fix[0].kind == COACH_FIX_LINE_TANKS, "fixes %d first %d", c.nFix,
                 c.fix[0].kind);
    /* Nobody at the line for more of the minute than they were outnumbered. */
    UT_CHECK(c.fix[0].variant == 1 && c.fix[0].score == 23 * 80);
    UT_CHECK(c.fix[1].kind == 0 && c.fix[2].kind == 0);
    /* A round with nothing to say has no page, and no coaching has none either. */
    g->ownLine.present = 0;
    coachPagesBuild(g, &c);
    UT_CHECK(c.nFix == 0 && c.nWell == 0);
    g->fail = COACH_FAIL_SIDES;
    coachOwnLine(g, COACH_CAUSE_COST, COACH_CAUSE_COST, COACH_CAUSE_COST, 3);
    coachPagesBuild(g, &c);
    UT_CHECK(c.nFix == 0 && c.nWell == 0);
    coachPagesCandidates(g, fx, wl);
    UT_CHECK(fx[COACH_FIX_LINE_THIN].kind == 0);
done:
    free(g);
    return rc;
}

/* What the recorded games say makes no difference is never a page. */
int run_post_game_coach_pages_no_difference(void) {
    CoachRound *g = coachPlan(1);
    CoachPages c;
    CoachItem fx[COACH_FIX_COUNT], wl[COACH_WELL_COUNT];
    int rc = 0, i;
    UT_CHECK(g != NULL);
    /* Three builders lost before the line broke, and three spikes put down
       alone and gone in twenty seconds: both happened, neither is shown. */
    coachOwnLine(g, COACH_CAUSE_FINE, COACH_CAUSE_FINE, COACH_CAUSE_FINE, 3);
    g->nSpikes[0] = 3;
    for (i = 0; i < 3; i++) {
        g->spikes[0][i].ms = 200000u + 10000u * (uint32_t)i;
        g->spikes[0][i].lifeMs = 20000u;
        g->spikes[0][i].alone = 1;
        g->spikes[0][i].taker = COACH_TAKER_ENEMY;
    }
    UT_CHECK(coachFixWeight(COACH_FIX_LINE_BUILDERS) == 0);
    UT_CHECK(coachFixWeight(COACH_FIX_LONE_SPIKES) == 0);
    coachPagesCandidates(g, fx, wl);
    UT_CHECK(fx[COACH_FIX_LINE_BUILDERS].kind == 0 && fx[COACH_FIX_LONE_SPIKES].kind == 0);
    coachPagesBuild(g, &c);
    UT_CHECK_MSG(c.nFix == 0, "fixes %d first %d", c.nFix, c.fix[0].kind);
    /* Every candidate that can be shown has a weight, and a fix has the
       comparison its page gives. */
    for (i = 1; i < COACH_FIX_COUNT; i++) {
        if (i == COACH_FIX_LINE_BUILDERS || i == COACH_FIX_LONE_SPIKES) continue;
        UT_CHECK_MSG(coachFixWeight(i) >= 5, "fix %d weight %d", i, coachFixWeight(i));
    }
    for (i = 1; i < COACH_WELL_COUNT; i++) UT_CHECK(coachWellWeight(i) >= 5);
    UT_CHECK(coachFixWeight(0) == 0 && coachFixWeight(COACH_FIX_COUNT) == 0);
done:
    free(g);
    return rc;
}

/* A side that won: what went well, strongest first, and one thing to work on. */
int run_post_game_coach_pages_winner(void) {
    CoachRound *g = coachPlan(0);
    CoachPages c;
    int rc = 0;
    UT_CHECK(g != NULL);
    /* Things to fix: three of them, of which a winner is shown the biggest. */
    coachOwnLine(g, COACH_CAUSE_COST, COACH_CAUSE_COST, COACH_CAUSE_COST, 0);
    g->ownLine.safeBasesNear = 0;
    /* Things that went well: broke their line, took 9 pillboxes and lost 3,
       closed their bases off, a spike that stood four minutes. */
    g->lineFormedMs[1] = 120000u;
    g->lineBrokenMs[1] = 350000u;
    g->nLineEvents[1] = 2;
    g->lineEvents[1][0].ms = 120000u;
    g->lineEvents[1][0].kind = COACH_LINE_FORMED;
    g->lineEvents[1][1].ms = 350000u;
    g->lineEvents[1][1].kind = COACH_LINE_BROKEN;
    g->lineEvents[1][1].x = 120;
    g->lineEvents[1][1].y = 121;
    g->stealShare[0].num = 9;
    g->stealShare[0].den = 12;
    g->closedMs[1] = 450000u;
    g->nSpikes[0] = 1;
    g->spikes[0][0].ms = 200000u;
    g->spikes[0][0].lifeMs = 240000u;
    coachPagesBuild(g, &c);
    UT_CHECK_MSG(c.nFix == 1 && c.fix[0].kind == COACH_FIX_LINE_BASES, "fixes %d first %d", c.nFix,
                 c.fix[0].kind);
    UT_CHECK_MSG(c.nWell == COACH_WELL_MAX, "wells %d", c.nWell);
    UT_CHECK_MSG(c.well[0].kind == COACH_WELL_STEALS && c.well[1].kind == COACH_WELL_CLOSED, "wells %d %d",
                 c.well[0].kind, c.well[1].kind);
    UT_CHECK(c.well[0].a == 9 && c.well[0].b == 3);
    UT_CHECK(c.well[1].ms == 450000u);
    /* The same round for the side that lost it has all three fixes. */
    g->winner = 1;
    coachPagesBuild(g, &c);
    UT_CHECK(c.nFix == 3);
    UT_CHECK(c.fix[0].kind == COACH_FIX_LINE_BASES && c.fix[1].kind == COACH_FIX_LINE_THIN &&
             c.fix[2].kind == COACH_FIX_LINE_TANKS);
    /* A draw is coached as a loss is. */
    g->winner = -1;
    coachPagesBuild(g, &c);
    UT_CHECK(c.nFix == 3);
done:
    free(g);
    return rc;
}

/* From a recording: the side whose line broke is told why, and the side that
 * broke it is told it did well; each has the other line's block to hand. */
int run_post_game_coach_pages_from_round(void) {
    RoundOpt o;
    CoachRound *g = newPlan();
    CoachPages c;
    int rc = 0, i, found = 0;
    memset(&o, 0, sizeof(o));
    UT_CHECK(planFor(&o, "Alpha", g));
    UT_CHECK(g->ownLine.present && g->ownLine.owner == 0 && g->ownLine.ms == 215000u);
    coachPagesBuild(g, &c);
    UT_CHECK_MSG(c.nFix == 3, "fixes %d", c.nFix);
    for (i = 0; i < c.nFix; i++) {
        if (c.fix[i].kind == COACH_FIX_LINE_BASES) {
            found = 1;
            UT_CHECK(c.fix[i].ms == 155000u && c.fix[i].atMs == 215000u);
            UT_CHECK(c.fix[i].x == 97 && c.fix[i].y == 103);
        }
        if (i > 0) UT_CHECK(c.fix[i].score <= c.fix[i - 1].score);
        UT_CHECK(c.fix[i].kind != COACH_FIX_LINE_BUILDERS && c.fix[i].kind != COACH_FIX_LONE_SPIKES);
    }
    UT_CHECK(found);
    /* The east broke that line. Its own line was not broken. */
    UT_CHECK(planFor(&o, "Bravo", g));
    UT_CHECK(g->ownLine.present == 0);
    coachPagesBuild(g, &c);
    found = 0;
    for (i = 0; i < c.nWell; i++) found |= c.well[i].kind == COACH_WELL_BROKE_LINE || c.well[i].kind == COACH_WELL_STEALS;
    UT_CHECK_MSG(found, "wells %d: %d %d", c.nWell, c.well[0].kind, c.well[1].kind);
    for (i = 0; i < c.nFix; i++) UT_CHECK(c.fix[i].kind < COACH_FIX_LINE_THIN || c.fix[i].kind > COACH_FIX_LINE_BUILDERS);
done:
    free(g);
    return rc;
}

/* ── one player's own play ──────────────────────────────────────── */

static void recStock(Rec *r, uint8_t slot, uint8_t armour) {
    uint8_t p[6] = { slot, 20, 0, armour, 0, 0 };
    recEvent(r, log_TankSetStock, p, 6);
}

static void trkTankHit(Rec *r, uint32_t ms, uint8_t slot) {
    AttrDamageRecord d;
    memset(&d, 0, sizeof(d));
    d.type = ATTR_REC_DAMAGE;
    d.source = ATTR_SRC_SHELL;
    d.target = ATTR_TGT_TANK;
    d.targetIndex = slot;
    d.attacker = NEUTRAL;
    d.amount = 5;
    trkAdd(r, &d, ms);
}

static void recDeath(Rec *r, uint32_t ms, uint8_t slot, uint8_t cause) {
    uint8_t p[2] = { slot, 255 };
    recAt(r, ms);
    recEvent(r, log_KillPlayer, p, 2);
    trkKill(r, ms, cause == LAST_DEATH_BY_SHELL ? NEUTRAL : slot, slot, cause);
}

/* Alpha at `home`, out of everything's range, then beside the east's front
 * pillboxes or its rear one, over and over: each stay ends as it says. */
#define FAR_X  80
#define REAR_X 152    /* 3 squares from the east's rear pillbox, on its own */
#define REAR_Y 112
#define FRONT_X 101   /* 3 squares from the middle one of the east's front three */
#define FRONT_Y 103

static void goTo(Rec *r, uint32_t ms, uint8_t armour, uint8_t x, uint8_t y) {
    recAt(r, ms);
    recStock(r, SEAT_ALPHA, armour);
    recTank(r, SEAT_ALPHA, x, y);
}

/* lag: the server's tick runs this many ms a second behind the log's clock,
 * with nothing in the log to say so. */
static CoachRound *selfRound(Rec *r, uint32_t lag) {
    CoachRound *g = newPlan();
    CoachOptions opt;
    uint8_t *trk;
    size_t len = 0;
    uint32_t i, q;
    recHeader(r, 3, 2);
    recSnapshot(r, kPills, 8, kBases, 6, kTanks, true);
    goTo(r, 1000, 40, FAR_X, 100);

    /* 70 s: in on 10 armour, and dead. */
    goTo(r, 70000, 10, REAR_X, REAR_Y);
    recDeath(r, 71000, SEAT_ALPHA, LAST_DEATH_BY_SHELL);
    goTo(r, 75000, 40, FAR_X, 100);
    /* 90 s: again, on 5, the worse of the two. */
    goTo(r, 90000, 5, REAR_X, REAR_Y);
    recDeath(r, 92000, SEAT_ALPHA, LAST_DEATH_BY_SHELL);
    goTo(r, 95000, 40, FAR_X, 100);
    /* 110 s: full armour, three pillboxes in range. */
    goTo(r, 110000, 40, FRONT_X, FRONT_Y);
    recDeath(r, 113000, SEAT_ALPHA, LAST_DEATH_BY_SHELL);
    goTo(r, 115000, 40, FAR_X, 100);
    /* 130 s: one pillbox, five hits, none back. */
    goTo(r, 130000, 40, REAR_X, REAR_Y);
    for (i = 0; i < 5; i++) trkTankHit(r, 130500 + i * 400, SEAT_ALPHA);
    recDeath(r, 133000, SEAT_ALPHA, LAST_DEATH_BY_SHELL);
    goTo(r, 135000, 40, FAR_X, 100);
    /* 150 s: hits it, then stays on 10 for five seconds. */
    goTo(r, 150000, 40, REAR_X, REAR_Y);
    trkPillHit(r, 150500, 7, SEAT_ALPHA, 1);
    goTo(r, 152000, 10, REAR_X, REAR_Y);
    recDeath(r, 157000, SEAT_ALPHA, LAST_DEATH_BY_SHELL);
    goTo(r, 160000, 40, FAR_X, 100);
    /* 180 s: drowns; and at 200 s again, with a hit just before. */
    recDeath(r, 180000, SEAT_ALPHA, LAST_DEATH_BY_DEEPSEA);
    goTo(r, 185000, 40, FAR_X, 100);
    trkTankHit(r, 199000, SEAT_ALPHA);
    recDeath(r, 200000, SEAT_ALPHA, LAST_DEATH_BY_DEEPSEA);
    goTo(r, 205000, 40, FAR_X, 100);
    /* 220 s: in range for 4 s, shoots it down and lives; the side has it next. */
    goTo(r, 220000, 40, REAR_X, REAR_Y);
    recAt(r, 223000);
    recPillHealth(r, 7, 0);
    trkPillDead(r, 223000, 7, SEAT_ALPHA, 155, 112);
    recAt(r, 226000);
    recPillInTank(r, 7, true);
    recPillOwner(r, 7, SEAT_CHARLIE);
    trkCapture(r, 226000, ATTR_CAP_TGT_PILL, 7, SEAT_CHARLIE, SEAT_DELTA, ATTR_CAP_ENEMY, 155, 112);
    recQuit(r, 300000);

    /* The server's clock: every tick a little behind. */
    for (q = 0; lag != 0 && q < r->trkN; q += (uint32_t)attrTrackRecordSize(r->trk[q])) {
        uint32_t t = byteOrderGetLe32(r->trk + q + 1);
        t -= t * lag / 1000u;
        r->trk[q + 1] = (uint8_t)t;
        r->trk[q + 2] = (uint8_t)(t >> 8);
        r->trk[q + 3] = (uint8_t)(t >> 16);
        r->trk[q + 4] = (uint8_t)(t >> 24);
    }
    memset(&opt, 0, sizeof(opt));
    opt.viewerName = "Alpha";
    trk = trkBuild(r, kTeams, kNames, &len);
    coachRoundDerive(r->d, r->n, trk, len, NULL, &opt, g);
    free(trk);
    return g;
}

int run_post_game_coach_self_checks(void) {
    Rec r;
    CoachRound *g = selfRound(&r, 0);
    const CoachSelf *s = &g->self;
    int rc = 0;
    UT_CHECK(g->fail == COACH_OK);
    UT_CHECK(s->present && s->hasArmour && s->slot == SEAT_ALPHA);
    UT_CHECK(s->deaths == 7);
    UT_CHECK(s->fix[COACH_SELF_REFUEL].count == 2);
    UT_CHECK(s->fix[COACH_SELF_REFUEL].value == 5);
    UT_CHECK(s->fix[COACH_SELF_REFUEL].ms / 1000 == 92);
    UT_CHECK(s->fix[COACH_SELF_REFUEL].fromMs / 1000 == 84);
    UT_CHECK(s->fix[COACH_SELF_REFUEL].nPills == 1);
    UT_CHECK(s->fix[COACH_SELF_REFUEL].pillX[0] == 155);
    UT_CHECK(s->fix[COACH_SELF_MANY].count == 1 && s->fix[COACH_SELF_MANY].value == 3);
    UT_CHECK(s->fix[COACH_SELF_NOTHING].count == 1 && s->fix[COACH_SELF_NOTHING].value == 5);
    UT_CHECK(s->fix[COACH_SELF_STAY].count == 1 && s->fix[COACH_SELF_STAY].value == 5);
    UT_CHECK(s->fix[COACH_SELF_WATER].count == 1);
    UT_CHECK(s->fix[COACH_SELF_WATER].ms / 1000 == 180);
    UT_CHECK(s->fix[COACH_SELF_SOONER].count == 1);
    UT_CHECK(s->firstHitMs / 1000 == 150);
    UT_CHECK(s->pillsShotDown == 1);
    UT_CHECK(s->well[COACH_SELF_WELL_KILLS].count == 1);
    UT_CHECK(s->well[COACH_SELF_WELL_PICKUP].count == 1);
done:
    recFree(&r);
    free(g);
    return rc;
}

/* The track's clock runs behind and the log has no server ticks: the kills
 * give the time, and the same things are found. */
int run_post_game_coach_self_clock(void) {
    Rec r, r2;
    CoachRound *a = selfRound(&r, 0), *b = selfRound(&r2, 60);
    int k, rc = 0;
    UT_CHECK(a->fail == COACH_OK && b->fail == COACH_OK);
    for (k = 1; k < COACH_SELF_COUNT; k++) UT_CHECK(a->self.fix[k].count == b->self.fix[k].count);
    UT_CHECK(b->self.fix[COACH_SELF_WATER].ms / 1000 == 180);
    UT_CHECK(b->self.pillsShotDown == 1);
done:
    recFree(&r);
    recFree(&r2);
    free(a);
    free(b);
    return rc;
}

int run_post_game_coach_self_pages(void) {
    Rec r;
    CoachRound *g = selfRound(&r, 0);
    CoachPages p;
    int rc = 0;
    coachSelfPagesBuild(g, &p);
    UT_CHECK(p.self == 1 && p.nFix == COACH_FIX_MAX);
    /* Two low attacks come before one of each of the rest. */
    UT_CHECK(p.fix[0].kind == COACH_SELF_REFUEL && p.fix[0].a == 5 && p.fix[0].b == 2);
    UT_CHECK(p.fix[1].kind == COACH_SELF_MANY);
    UT_CHECK(p.fix[2].kind == COACH_SELF_WATER);
    UT_CHECK(p.fix[0].ms < p.fix[0].atMs);
    UT_CHECK(p.nWell == 0);
    g->self.well[COACH_SELF_WELL_KILLS].value = 2;
    g->self.longestLifeMs = 400000;
    g->self.well[COACH_SELF_WELL_LIFE].count = 1;
    coachSelfPagesBuild(g, &p);
    UT_CHECK(p.nWell == 2 && p.well[0].kind == COACH_SELF_WELL_KILLS);
    UT_CHECK(p.well[1].kind == COACH_SELF_WELL_LIFE && p.well[1].ms == COACH_NONE_MS);
    g->fail = COACH_FAIL_SHORT;
    coachSelfPagesBuild(g, &p);
    UT_CHECK(p.nFix == 0 && p.nWell == 0);
done:
    recFree(&r);
    free(g);
    return rc;
}
