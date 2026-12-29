/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * post_game_coach_pages.c — the Post-Game Coach's pages: which few things in a round are
 * worth a page each, and in what order.
 *
 * Every candidate is a yes-or-no reading of a CoachRound the pass in
 * post_game_coach.c has already filled, from the viewer's side. A candidate that
 * happened is ranked by its weight times how badly it happened. The weights
 * are measured, not chosen: each is how many more of a hundred recorded sides
 * lost when the thing happened to them than when it did not, over the
 * WinBolo.net tournament games between equal sides. A candidate whose
 * measure came out as no difference has weight 0 and is never shown.
 */

#include <string.h>

#include "public/post_game_coach.h"

/* Shares that count as "most". */
#define COACH_MOST_NUM        2
#define COACH_MOST_DEN        3
/* Fewest pillboxes shot down, or spikes, before a share of them says much. */
#define COACH_DEAD_MIN        3
/* Spikes put down alone and gone inside this long. */
#define COACH_SPIKE_SHORT_MS  60000u
#define COACH_LONE_SPIKES     2
/* A spike that stood this long went well. */
#define COACH_SPIKE_LONG_MS   180000u
/* Bases and pillboxes behind at the end of the opening. */
#define COACH_OPEN_BEHIND     2
/* Builders lost in the minute before a line broke. */
#define COACH_BUILDERS        2
/* Pillboxes changing sides before the count of them says much. */
#define COACH_STEALS_MIN      4
/* How long before the moment the replay starts. */
#define COACH_LEAD_IN_MS      5000u
#define COACH_LINE_LEAD_MS    60000u

typedef struct {
    uint8_t weight;      /* points of losing (fixes) or winning (wells) it goes with */
    uint8_t lostIn10;    /* fixes: of ten recorded sides it happened to, how many lost */
} CoachMeasure;

/* Indexed by CoachFix. Measured over 1216 sides of 608 games, half of
 * which lost. A cause of a broken line is weighed over all sides, and dropped
 * when, among sides whose line broke, those it applied to lost no more often
 * than the rest. A candidate is also dropped when its difference is under
 * five points with one very active player's games left out. */
static const CoachMeasure kFix[COACH_FIX_COUNT] = {
    { 0, 0 },
    { 26, 7 },  /* COACH_FIX_LINE_THIN: 69% lost with it, 43% without */
    { 23, 7 },  /* COACH_FIX_LINE_TANKS: 69% against 46% */
    { 27, 8 },  /* COACH_FIX_LINE_BASES: 75% against 49% */
    { 0, 0 },   /* COACH_FIX_LINE_BUILDERS: 67% against 68% of the other sides whose line broke */
    { 12, 6 },  /* COACH_FIX_NO_LINE: 61% against 49% */
    { 30, 7 },  /* COACH_FIX_DEAD_PILLS: 69% against 39% */
    { 43, 8 },  /* COACH_FIX_CLOSED: 82% against 39% */
    { 0, 0 },   /* COACH_FIX_LONE_SPIKES: 58% against 49%, and 50% against 50% without that player */
    { 21, 6 },  /* COACH_FIX_OPENING: 65% against 44% */
};

/* Indexed by CoachWell: how many more of a hundred sides won with it. */
static const CoachMeasure kWell[COACH_WELL_COUNT] = {
    { 0, 0 },
    { 26, 0 },  /* COACH_WELL_BROKE_LINE: 67% won with it, 42% without */
    { 26, 0 },  /* COACH_WELL_LINE_HELD: 65% against 38% */
    { 34, 0 },  /* COACH_WELL_KEPT_DEAD: 81% against 47% */
    { 43, 0 },  /* COACH_WELL_CLOSED: 82% against 39% */
    { 74, 0 },  /* COACH_WELL_STEALS: 94% against 20% */
    { 16, 0 },  /* COACH_WELL_OPENING: 57% against 41% */
    { 12, 0 },  /* COACH_WELL_SPIKE: 56% against 44% */
};

int coachFixWeight(int fix) {
    return fix > 0 && fix < COACH_FIX_COUNT ? kFix[fix].weight : 0;
}

int coachWellWeight(int well) {
    return well > 0 && well < COACH_WELL_COUNT ? kWell[well].weight : 0;
}

static uint32_t before(uint32_t ms, uint32_t lead) {
    return ms > lead ? ms - lead : 0;
}

static int clampPct(int v, int lo) {
    return v < lo ? lo : v > 100 ? 100 : v;
}

/* Marks a fix as having happened. severity is 1..100: how badly. */
static CoachItem *fixOn(CoachItem *f, int kind, int severity) {
    CoachItem *it = &f[kind];
    if (kFix[kind].weight == 0) return NULL;
    it->kind = (uint8_t)kind;
    it->lostIn10 = kFix[kind].lostIn10;
    it->score = (uint16_t)(kFix[kind].weight * severity);
    it->ms = COACH_NONE_MS;
    return it;
}

static CoachItem *wellOn(CoachItem *w, int kind) {
    CoachItem *it = &w[kind];
    if (kWell[kind].weight == 0) return NULL;
    it->kind = (uint8_t)kind;
    it->score = (uint16_t)(kWell[kind].weight * 100);
    it->ms = COACH_NONE_MS;
    return it;
}

static const CoachLineEvent *firstLineEvent(const CoachRound *g, int side, int kind) {
    int i;
    for (i = 0; i < g->nLineEvents[side]; i++) {
        if (g->lineEvents[side][i].kind == kind) return &g->lineEvents[side][i];
    }
    return NULL;
}

void coachPagesCandidates(const CoachRound *g, CoachItem fixes[COACH_FIX_COUNT],
                             CoachItem wells[COACH_WELL_COUNT]) {
    CoachItem *it;
    const CoachWhy *y;
    int i;

    memset(fixes, 0, sizeof(CoachItem) * COACH_FIX_COUNT);
    memset(wells, 0, sizeof(CoachItem) * COACH_WELL_COUNT);
    if (g == NULL || g->fail != COACH_OK) return;
    y = &g->ownLine;

    /* The viewer's pill line broke: each cause the why block tagged as
       having cost the line. */
    if (y->present && y->owner == 0) {
        uint32_t from = before(y->ms, COACH_LINE_LEAD_MS);
        if (y->tagThin == COACH_CAUSE_COST && (it = fixOn(fixes, COACH_FIX_LINE_THIN, 100)) != NULL) {
            /* From when the line stood at its fullest, so the pillboxes the
               page marks are all on the map. */
            it->ms = y->lineMs > from && y->lineMs < y->ms ? y->lineMs : from;
            it->atMs = y->ms; it->x = y->x; it->y = y->y; it->span = y->span;
            it->a = y->linePills; it->b = y->weakPills;
        }
        if (y->tagTanks == COACH_CAUSE_COST) {
            int worst = y->outnumberedPct > y->noDefenderPct ? y->outnumberedPct : y->noDefenderPct;
            if ((it = fixOn(fixes, COACH_FIX_LINE_TANKS, clampPct(worst, 50))) != NULL) {
                it->ms = from; it->atMs = y->ms; it->x = y->x; it->y = y->y; it->span = y->span;
                it->variant = y->noDefenderPct >= y->outnumberedPct;
            }
        }
        if (y->tagBases == COACH_CAUSE_COST &&
            (it = fixOn(fixes, COACH_FIX_LINE_BASES, y->safeBasesNear == 0 ? 100 : 70)) != NULL) {
            it->ms = from; it->atMs = y->ms; it->x = y->x; it->y = y->y; it->span = y->span;
            it->a = y->safeBasesNear;
        }
        if (y->buildersLost >= COACH_BUILDERS &&
            (it = fixOn(fixes, COACH_FIX_LINE_BUILDERS, y->buildersLost > COACH_BUILDERS ? 100 : 70)) != NULL) {
            it->ms = from; it->atMs = y->ms; it->x = y->x; it->y = y->y; it->span = y->span;
            it->a = y->buildersLost;
        }
    }

    /* They had a pill line and the viewer's side never did. */
    if (g->lineFormedMs[0] == COACH_NONE_MS && g->lineFormedMs[1] != COACH_NONE_MS &&
        (it = fixOn(fixes, COACH_FIX_NO_LINE, 100)) != NULL) {
        const CoachLineEvent *e = firstLineEvent(g, 1, COACH_LINE_FORMED);
        it->atMs = g->lineFormedMs[1];
        if (e != NULL) { it->ms = before(e->ms, COACH_LEAD_IN_MS); it->x = e->x; it->y = e->y; it->span = e->span; }
    }

    /* The enemy kept most of the pillboxes it shot down. */
    if (g->deadLost[0].den >= COACH_DEAD_MIN &&
        g->deadLost[0].num * COACH_MOST_DEN >= g->deadLost[0].den * COACH_MOST_NUM &&
        (it = fixOn(fixes, COACH_FIX_DEAD_PILLS, 100 * g->deadLost[0].num / g->deadLost[0].den)) != NULL) {
        it->a = g->deadLost[0].den; it->b = g->deadLost[0].num;
        if (g->deadLostMs[0] != COACH_NONE_MS) {
            it->ms = before(g->deadLostMs[0], COACH_LEAD_IN_MS * 2);
            it->atMs = g->deadLostMs[0];
            it->x = g->deadLostX[0]; it->y = g->deadLostY[0];
        }
    }

    /* Bases closed off. The longer it lasted, the more it cost. */
    if (g->closedMs[0] != COACH_NONE_MS) {
        int share = g->fewSafe[0].den > 0 ? 100 * g->fewSafe[0].num / g->fewSafe[0].den : 50;
        if ((it = fixOn(fixes, COACH_FIX_CLOSED, clampPct(share, 50))) != NULL) {
            it->ms = g->closedMs[0]; it->atMs = g->closedMs[0];
            it->x = g->closedX[0]; it->y = g->closedY[0];
            it->a = g->basesAtClosed[0]; it->b = g->safeAtClosed[0];
        }
    }

    /* Spikes put down alone that the other side had inside a minute. */
    {
        int n = 0;
        const CoachSpike *first = NULL;
        for (i = 0; i < g->nSpikes[0]; i++) {
            const CoachSpike *sp = &g->spikes[0][i];
            if (!sp->alone || sp->lifeMs >= COACH_SPIKE_SHORT_MS) continue;
            if (sp->taker != COACH_TAKER_ENEMY && sp->taker != COACH_TAKER_DEAD) continue;
            if (first == NULL) first = sp;
            n++;
        }
        if (n >= COACH_LONE_SPIKES && (it = fixOn(fixes, COACH_FIX_LONE_SPIKES, clampPct(25 * n + 25, 50))) != NULL) {
            it->ms = before(first->ms, COACH_LEAD_IN_MS); it->atMs = first->ms;
            it->x = first->x; it->y = first->y; it->a = (uint16_t)n;
        }
    }

    /* Behind at the end of the opening. */
    if (g->openEndMs < g->durMs) {
        int mine = g->basesAtOpen[0] + g->pillsAtOpen[0];
        int theirs = g->basesAtOpen[1] + g->pillsAtOpen[1];
        if (theirs - mine >= COACH_OPEN_BEHIND &&
            (it = fixOn(fixes, COACH_FIX_OPENING, clampPct(20 * (theirs - mine) + 20, 50))) != NULL) {
            it->ms = 0; it->atMs = g->openEndMs;
            it->a = (uint16_t)mine; it->b = (uint16_t)theirs;
        }
        if (mine >= theirs && (it = wellOn(wells, COACH_WELL_OPENING)) != NULL) {
            it->atMs = g->openEndMs; it->a = (uint16_t)mine; it->b = (uint16_t)theirs;
        }
    }

    /* What went well. */
    if (g->lineBrokenMs[1] != COACH_NONE_MS && (it = wellOn(wells, COACH_WELL_BROKE_LINE)) != NULL) {
        const CoachLineEvent *e = firstLineEvent(g, 1, COACH_LINE_BROKEN);
        it->atMs = g->lineBrokenMs[1];
        if (e != NULL) { it->ms = before(e->ms, COACH_LINE_LEAD_MS); it->x = e->x; it->y = e->y; it->span = e->span; }
    }
    if (g->lineFormedMs[0] != COACH_NONE_MS && g->lineBrokenMs[0] == COACH_NONE_MS &&
        (it = wellOn(wells, COACH_WELL_LINE_HELD)) != NULL) {
        const CoachLineEvent *e = firstLineEvent(g, 0, COACH_LINE_FORMED);
        it->atMs = g->lineFormedMs[0];
        if (e != NULL) { it->ms = before(e->ms, COACH_LEAD_IN_MS); it->x = e->x; it->y = e->y; it->span = e->span; }
    }
    if (g->deadLost[0].den >= COACH_DEAD_MIN &&
        (g->deadLost[0].den - g->deadLost[0].num) * COACH_MOST_DEN >= g->deadLost[0].den * COACH_MOST_NUM &&
        (it = wellOn(wells, COACH_WELL_KEPT_DEAD)) != NULL) {
        it->a = g->deadLost[0].den; it->b = (uint16_t)(g->deadLost[0].den - g->deadLost[0].num);
    }
    if (g->closedMs[1] != COACH_NONE_MS && (it = wellOn(wells, COACH_WELL_CLOSED)) != NULL) {
        it->ms = g->closedMs[1]; it->atMs = g->closedMs[1];
        it->x = g->closedX[1]; it->y = g->closedY[1];
    }
    if (g->stealShare[0].den >= COACH_STEALS_MIN && g->stealShare[0].num * 2 > g->stealShare[0].den &&
        (it = wellOn(wells, COACH_WELL_STEALS)) != NULL) {
        it->a = g->stealShare[0].num; it->b = (uint16_t)(g->stealShare[0].den - g->stealShare[0].num);
    }
    for (i = 0; i < g->nSpikes[0]; i++) {
        const CoachSpike *sp = &g->spikes[0][i];
        if (sp->lifeMs < COACH_SPIKE_LONG_MS) continue;
        if ((it = wellOn(wells, COACH_WELL_SPIKE)) != NULL) {
            it->ms = before(sp->ms, COACH_LEAD_IN_MS); it->atMs = sp->ms; it->spanMs = sp->lifeMs;
            it->x = sp->x; it->y = sp->y;
        }
        break;
    }
}

/* Moves the highest-scored of all[1..count) not yet taken into out[]. Ties go
 * to the lower kind, so the order never depends on anything but the round. */
static int takeBest(CoachItem *all, int count, CoachItem *out, int max) {
    int n = 0;
    while (n < max) {
        int best = 0, k;
        for (k = 1; k < count; k++) {
            if (all[k].kind == 0) continue;
            if (best == 0 || all[k].score > all[best].score) best = k;
        }
        if (best == 0) break;
        out[n++] = all[best];
        all[best].kind = 0;
    }
    return n;
}

void coachPagesBuild(const CoachRound *g, CoachPages *out) {
    CoachItem fixes[COACH_FIX_COUNT], wells[COACH_WELL_COUNT];
    memset(out, 0, sizeof(*out));
    if (g == NULL || g->fail != COACH_OK) return;
    coachPagesCandidates(g, fixes, wells);
    /* A side that won gets one thing to work on; the rest of its pages are
       what went well. */
    out->nFix = (uint8_t)takeBest(fixes, COACH_FIX_COUNT, out->fix, g->winner == 0 ? 1 : COACH_FIX_MAX);
    out->nWell = (uint8_t)takeBest(wells, COACH_WELL_COUNT, out->well, COACH_WELL_MAX);
}

/* ── the player's own play ──────────────────────────────────────── */

/* Indexed by CoachSelfFix: how many more of a hundred players lost the round
 * when it happened to them twice or more (once for a slow start) than when it
 * never did, over 2,960 player rounds of five minutes or more. Those with no
 * armour in the recording are left out of the two that need it. */
static const uint8_t kSelfFix[COACH_SELF_COUNT] = {
    0,
    22,  /* COACH_SELF_WATER: 68% against 46% */
    21,  /* COACH_SELF_REFUEL: 58% against 37% */
    30,  /* COACH_SELF_MANY: 68% against 38% */
    21,  /* COACH_SELF_NOTHING: 62% against 41% */
    20,  /* COACH_SELF_STAY: 54% with one against 46%, and too few had two to go by */
    4,   /* COACH_SELF_SOONER: 50% against 46% */
};

#define SELF_WELL_KILLS    2        /* pillboxes shot down in one attack */
#define SELF_WELL_PICKUPS  3        /* shot down in the round, before the share says anything */
#define SELF_WELL_STEALS   4
#define SELF_WELL_LIFE_MS  360000u

int coachSelfFixWeight(int fix) {
    return fix > 0 && fix < COACH_SELF_COUNT ? kSelfFix[fix] : 0;
}

static CoachItem *selfOn(CoachItem *all, int kind, const CoachSelfThing *t, int score) {
    CoachItem *it = &all[kind];
    it->kind = (uint8_t)kind;
    it->score = (uint16_t)score;
    it->ms = t->ms == COACH_NONE_MS ? COACH_NONE_MS : t->fromMs;
    it->atMs = t->ms;
    it->x = t->x;
    it->y = t->y;
    it->a = t->value;
    it->b = t->count;
    return it;
}

void coachSelfPagesBuild(const CoachRound *g, CoachPages *out) {
    CoachItem fixes[COACH_SELF_COUNT], wells[COACH_SELF_WELL_COUNT];
    const CoachSelf *s;
    const CoachSelfThing *t;
    int k;

    memset(out, 0, sizeof(*out));
    memset(fixes, 0, sizeof(fixes));
    memset(wells, 0, sizeof(wells));
    out->self = 1;
    if (g == NULL || g->fail != COACH_OK || !g->self.present) return;
    s = &g->self;

    for (k = 1; k < COACH_SELF_COUNT; k++) {
        t = &s->fix[k];
        if (t->count == 0) continue;
        /* Once can be bad luck; again and again is a habit. */
        selfOn(fixes, k, t, kSelfFix[k] * (t->count == 1 ? 50 : t->count == 2 ? 75 : 100));
    }
    if (fixes[COACH_SELF_SOONER].kind != 0) {
        CoachItem *it = &fixes[COACH_SELF_SOONER];
        it->variant = s->firstHitMs == COACH_NONE_MS;
        it->spanMs = it->variant ? 0 : s->firstHitMs;
    }

    t = &s->well[COACH_SELF_WELL_KILLS];
    if (t->value >= SELF_WELL_KILLS) selfOn(wells, COACH_SELF_WELL_KILLS, t, 500);
    t = &s->well[COACH_SELF_WELL_STEALS];
    if (t->count >= SELF_WELL_STEALS) selfOn(wells, COACH_SELF_WELL_STEALS, t, 400);
    t = &s->well[COACH_SELF_WELL_LIFE];
    if (t->count > 0 && s->longestLifeMs >= SELF_WELL_LIFE_MS) {
        /* A long life is a count over the round: no one moment to watch. */
        CoachItem *it = selfOn(wells, COACH_SELF_WELL_LIFE, t, 300);
        it->ms = COACH_NONE_MS;
        it->spanMs = s->longestLifeMs;
    }
    t = &s->well[COACH_SELF_WELL_PICKUP];
    if (s->pillsShotDown >= SELF_WELL_PICKUPS && t->count * 4 >= s->pillsShotDown * 3) {
        selfOn(wells, COACH_SELF_WELL_PICKUP, t, 200);
    }
    t = &s->well[COACH_SELF_WELL_START];
    if (t->count > 0) selfOn(wells, COACH_SELF_WELL_START, t, 100)->spanMs = s->firstHitMs;

    out->nFix = (uint8_t)takeBest(fixes, COACH_SELF_COUNT, out->fix, COACH_FIX_MAX);
    out->nWell = (uint8_t)takeBest(wells, COACH_SELF_WELL_COUNT, out->well, COACH_WELL_MAX);
}
