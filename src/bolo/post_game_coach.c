/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Post-Game Coach
*Filename:      post_game_coach.c
*Purpose:
*  Reads one round's recording and works out the numbers
*  the recap's Post-Game Coach view shows (post_game_coach.h).
*
*  Two passes. The first walks log.dat (docs/replay-format.md)
*  and keeps what changes: each pillbox's owner, place and
*  state, each base's owner, every tank's square once a
*  second, and the server-tick anchors. It reads the
*  attribution track for the sides, captures, kills, lost
*  builders, pillbox placements and pillboxes shot dead.
*  The second samples the round every five seconds and
*  derives the stages from those.
*
*  The pill line follows the bot brain's front model
*  (brains/GoalHunter/pill_portfolio.lua): each side's
*  pillboxes and, while few pillboxes are owned, its bases
*  stamp an influence that falls off with distance; the
*  front is where the two sides' influence meets; a pill
*  line is two or more of a side's pillboxes close together
*  with one of them on the front.
*
*  Nothing here is global and nothing calls the viewer's
*  decoder, so this may run on a worker thread while the
*  reel plays the same recording.
*********************************************************/

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "post_game_coach.h"
#include "post_game_coach_work.h"
#include "attribution_track.h"
#include "byte_order.h"
#include "global.h"            /* NEUTRAL, MAX_TANKS, LAST_DEATH_BY_* */
#include "log.h"               /* LOG_* opcodes, logitem codes */
#include "sim_rules_names.h"   /* SIM_RULE_pill_range */

/* ── What the numbers are measured against ─────────────────────────
 * Distances are map squares between square centres. */
#define COACH_CLASSIC_PILL_RANGE   8     /* PILLBOX_RANGE in squares, when the recording gives no rule */
#define COACH_WORLD_PER_SQUARE     256
#define COACH_CLOSE_SQ             4.0f  /* two pillboxes this near support each other */
#define COACH_BESIDE_SQ            1.5f  /* a spike this near a base is right beside it */
#define COACH_AT_LINE_SQ           10.0f /* a tank this near a line pillbox is at the line */
#define COACH_BASES_NEAR_SQ        20.0f /* a safe base this near the line can refill its defenders */
#define COACH_INF_PILL_RADIUS      8     /* the brain's influence stamps */
#define COACH_INF_PILL_STRENGTH    60
#define COACH_INF_BASE_RADIUS      12
#define COACH_INF_BASE_STRENGTH    100
#define COACH_INF_BASES_MAX_PILLS  4     /* bases stamp only while this few pillboxes are owned */
#define COACH_FRONT_NEAR           3     /* a pillbox this near the front is on it */
#define COACH_LINE_HOLD_SAMPLES    6     /* a line is formed or gone once it has been so for 30 s */
#define COACH_OPENING_SAMPLES      24    /* two minutes: safe bases are not counted before this */
#define COACH_FEW_SAFE             2
#define COACH_CLOSED_SAMPLES       12    /* down to few safe bases for a minute */
#define COACH_WHY_WINDOW_MS        60000u
#define COACH_WHY_LOSS_MS          70000u
#define COACH_WHY_LINE_SAMPLES     12
#define COACH_SPIKE_SHORT_MS       60000u
#define COACH_NEAR_BREAK_BEFORE_MS 75000u
#define COACH_NEAR_BREAK_AFTER_MS  15000u
#define COACH_MIN_ROUND_MS         60000u
#define COACH_SECONDS_MAX          (COACH_SAMPLES_MAX * (COACH_SAMPLE_MS / 1000u))
#define COACH_HEAT_LOW_ARMOUR      5     /* a pillbox with this much armour or less is low (full is 15) */
#define COACH_WIN_LEAD             4     /* ahead by this many pillboxes and bases at the end is a win */
#define COACH_GAME_TOURNAMENT      2     /* gameTournament and gameStrictTournament (gametype.h) */
#define COACH_GAME_STRICT          3
#define COACH_VOTE_SURRENDER       2     /* GAME_VOTE_KIND_SURRENDER (client_sim.h) */

/* ── small helpers ──────────────────────────────────────────────── */

static float coachDist(int x1, int y1, int x2, int y2) {
    float dx = (float)(x1 - x2), dy = (float)(y1 - y2);
    return sqrtf(dx * dx + dy * dy);
}

static bool trkPush(Work *w, TrkList *l, const TrkEv *e) {
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        TrkEv *g = (TrkEv *)realloc(l->v, (size_t)cap * sizeof(TrkEv));
        if (g == NULL) {
            w->oom = true;
            return false;
        }
        l->v = g;
        l->cap = cap;
    }
    l->v[l->n++] = *e;
    return true;
}

static int8_t sideOf(const Work *w, uint8_t slot) {
    return slot < COACH_SLOTS ? w->side[slot] : (int8_t)-1;
}

static uint8_t pillStateOf(const uint8_t cur[5]) {
    if (cur[4]) return PILL_IN_TANK;
    return cur[3] == 0 ? PILL_DEAD : PILL_ON_MAP;
}

/* Note a pillbox or base whose owner, place or state differs from the last
 * one noted. */
static void noteChanges(Work *w, uint32_t ms) {
    int i;
    if (!w->started) return;
    for (i = 0; i < w->nPills; i++) {
        const uint8_t *c = w->pillCur[i];
        uint8_t st = pillStateOf(c);
        PillCh *last = w->pchN[i] ? &w->pch[i][w->pchN[i] - 1] : NULL;
        if (last && last->owner == c[2] && last->state == st && last->x == c[0] &&
            last->y == c[1]) {
            continue;
        }
        if (w->pchN[i] == w->pchCap[i]) {
            int cap = w->pchCap[i] ? w->pchCap[i] * 2 : 32;
            PillCh *g = (PillCh *)realloc(w->pch[i], (size_t)cap * sizeof(PillCh));
            if (g == NULL) {
                w->oom = true;
                return;
            }
            w->pch[i] = g;
            w->pchCap[i] = cap;
        }
        last = &w->pch[i][w->pchN[i]++];
        last->ms = ms;
        last->owner = c[2];
        last->state = st;
        last->x = c[0];
        last->y = c[1];
    }
    for (i = 0; i < w->nPills; i++) {
        ArmourCh *last = w->achN[i] ? &w->ach[i][w->achN[i] - 1] : NULL;
        if (last && last->armour == w->pillCur[i][3]) continue;
        if (w->achN[i] == w->achCap[i]) {
            int cap = w->achCap[i] ? w->achCap[i] * 2 : 32;
            ArmourCh *g = (ArmourCh *)realloc(w->ach[i], (size_t)cap * sizeof(ArmourCh));
            if (g == NULL) {
                w->oom = true;
                return;
            }
            w->ach[i] = g;
            w->achCap[i] = cap;
        }
        last = &w->ach[i][w->achN[i]++];
        last->ms = ms;
        last->armour = w->pillCur[i][3];
    }
    for (i = 0; i < w->nBases; i++) {
        BaseCh *last = w->bchN[i] ? &w->bch[i][w->bchN[i] - 1] : NULL;
        if (last && last->owner == w->baseCur[i][2]) continue;
        if (w->bchN[i] == w->bchCap[i]) {
            int cap = w->bchCap[i] ? w->bchCap[i] * 2 : 16;
            BaseCh *g = (BaseCh *)realloc(w->bch[i], (size_t)cap * sizeof(BaseCh));
            if (g == NULL) {
                w->oom = true;
                return;
            }
            w->bch[i] = g;
            w->bchCap[i] = cap;
        }
        last = &w->bch[i][w->bchN[i]++];
        last->ms = ms;
        last->owner = w->baseCur[i][2];
    }
}

/* Fill the tank squares for every whole second up to ms. */
static void noteSeconds(Work *w, uint32_t ms) {
    uint32_t sec = ms / 1000u;
    int s;
    if (!w->started) return;
    while (w->nSecs <= sec && w->nSecs < COACH_SECONDS_MAX) {
        for (s = 0; s < COACH_SLOTS; s++) {
            w->tx[(size_t)s * COACH_SECONDS_MAX + w->nSecs] = w->tankX[s];
            w->ty[(size_t)s * COACH_SECONDS_MAX + w->nSecs] = w->tankY[s];
            if (w->tankX[s]) w->seen[s] = true;
        }
        w->nSecs++;
    }
}

/* The same every COACH_FRAME_MS, with the place in the square and the armour. */
static void noteFrames(Work *w, uint32_t ms) {
    int want = (int)(ms / COACH_FRAME_MS) + 1, s;
    const int most = (int)(COACH_SECONDS_MAX * (1000u / COACH_FRAME_MS));
    if (!w->started) return;
    if (want > most) want = most;
    if (want > w->capFrames) {
        int cap = w->capFrames ? w->capFrames * 2 : 4096;
        TankFrame *g;
        while (cap < want) cap *= 2;
        g = (TankFrame *)realloc(w->frames, (size_t)cap * COACH_SLOTS * sizeof(TankFrame));
        if (g == NULL) {
            w->oom = true;
            return;
        }
        w->frames = g;
        w->capFrames = cap;
    }
    for (; w->nFrames < want; w->nFrames++) {
        TankFrame *f = &w->frames[(size_t)w->nFrames * COACH_SLOTS];
        for (s = 0; s < COACH_SLOTS; s++) {
            f[s].x = w->tankX[s];
            f[s].y = w->tankY[s];
            f[s].sub = w->tankSub[s];
            f[s].armour = w->tankArmour[s];
        }
    }
}

/* ── log.dat ────────────────────────────────────────────────────── */

static bool need(Work *w, size_t n) {
    if (w->p + n > w->len) {
        w->bad = true;
        return false;
    }
    return true;
}

static void applyEvent(Work *w, uint8_t code, const uint8_t *q, size_t n, uint32_t absMs) {
    switch (code) {
        case log_PlayerLocation:
            if (n >= 3 && q[0] < COACH_SLOTS) {
                if (q[1] == 0 || q[2] == 0 || q[1] == 255 || q[2] == 255) {
                    w->tankX[q[0]] = 0;
                    w->tankY[q[0]] = 0;
                } else {
                    w->tankX[q[0]] = q[1];
                    w->tankY[q[0]] = q[2];
                    if (n >= 4) w->tankSub[q[0]] = q[3];
                }
            }
            break;
        case log_TankSetStock:
            if (n >= 4 && q[0] < COACH_SLOTS) w->tankArmour[q[0]] = q[3];
            break;
        case log_KillPlayer:
        case log_PlayerQuit:
            if (n >= 1 && q[0] < COACH_SLOTS) {
                if (code == log_KillPlayer && w->started) {
                    TrkEv k;
                    memset(&k, 0, sizeof(k));
                    k.ms = absMs - w->startAbsMs;
                    k.a = q[0];
                    trkPush(w, &w->logKills, &k);
                }
                w->tankX[q[0]] = 0;
                w->tankY[q[0]] = 0;
            }
            break;
        case log_PillSetOwner:
            if (n >= 2 && q[0] < w->nPills) w->pillCur[q[0]][2] = q[1];
            break;
        case log_PillSetHealth:
            if (w->ver >= 3) {
                if (n >= 2 && q[0] < w->nPills) w->pillCur[q[0]][3] = q[1];
            } else if (n >= 1 && (q[0] >> 4) < w->nPills) {
                w->pillCur[q[0] >> 4][3] = (uint8_t)(q[0] & 15);
            }
            break;
        case log_PillSetPlace:
            if (n >= 3 && q[0] < w->nPills) {
                w->pillCur[q[0]][0] = q[1];
                w->pillCur[q[0]][1] = q[2];
            }
            break;
        case log_PillSetInTank:
            if (n >= 1 && (q[0] >> 4) < w->nPills) {
                w->pillCur[q[0] >> 4][4] = (uint8_t)(q[0] & 15);
            }
            break;
        case log_BaseSetOwner:
            if (n >= 2 && q[0] < w->nBases) w->baseCur[q[0]][2] = q[1];
            break;
        case log_GameSettings:
            /* A Pascal blob; the game type is its byte 7. */
            if (n >= 9 && q[0] >= 8) w->gameType = q[8];
            break;
        case log_RuleSet:
            if (n >= 11 && q[2] == 8 &&
                (((unsigned)q[0] << 8) | q[1]) == (unsigned)SIM_RULE_pill_range) {
                uint64_t bits = 0;
                double v;
                int i;
                for (i = 0; i < 8; i++) bits = (bits << 8) | q[3 + i];
                memcpy(&v, &bits, sizeof(v));
                if (v == v && v >= 0.0 && v <= 65535.0) {
                    w->pillRange = (int)(v / COACH_WORLD_PER_SQUARE + 0.5);
                }
            }
            break;
        case log_GameVoteStart:
            if (n >= 3 && q[0] == COACH_VOTE_SURRENDER) {
                w->voteSlot = q[1];
                w->voteTeam = q[2];
            }
            break;
        case log_GameVoteEnd:
            if (n >= 2 && q[0] == COACH_VOTE_SURRENDER && q[1] && w->started && !w->surrendered) {
                w->surrendered = true;
                w->surrenderSlot = w->voteSlot;
                w->surrenderTeam = w->voteTeam;
            }
            break;
        case log_ServerTick:
            if (n >= 4 && w->started) {
                if (w->nAnchors == w->capAnchors) {
                    int cap = w->capAnchors ? w->capAnchors * 2 : 256;
                    Anchor *g = (Anchor *)realloc(w->anchors, (size_t)cap * sizeof(Anchor));
                    if (g == NULL) {
                        w->oom = true;
                        return;
                    }
                    w->anchors = g;
                    w->capAnchors = cap;
                }
                w->anchors[w->nAnchors].tick = ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) |
                                               ((uint32_t)q[2] << 8) | q[3];
                w->anchors[w->nAnchors].ms = absMs - w->startAbsMs;
                /* The tick restarts with a round; anchors that run backwards
                   belong to an earlier one. */
                if (w->nAnchors > 0 &&
                    w->anchors[w->nAnchors].tick <= w->anchors[w->nAnchors - 1].tick) {
                    w->anchors[0] = w->anchors[w->nAnchors];
                    w->nAnchors = 0;
                }
                w->nAnchors++;
            }
            break;
        default:
            break;
    }
}

/* A snapshot body, after its opcode. Sets *hadWorld when it carries map runs. */
static bool readSnapshot(Work *w, bool *hadWorld) {
    const uint8_t *d = w->d;
    size_t n;
    int i, runs = 0;

    if (!need(w, 8)) return false;
    w->p += 8;

    /* pillboxes */
    if (!need(w, 1)) return false;
    n = d[w->p++];
    if (!need(w, n)) return false;
    if (n >= 1 && d[w->p] > 0 && d[w->p] <= COACH_SLOTS) {
        int count = d[w->p];
        size_t rec = (n - 1) / (size_t)count;
        if (rec >= 6) {
            for (i = 0; i < count; i++) {
                const uint8_t *r = d + w->p + 1 + (size_t)i * rec;
                w->pillCur[i][0] = r[0];
                w->pillCur[i][1] = r[1];
                w->pillCur[i][3] = r[2];   /* armour */
                w->pillCur[i][2] = r[3];   /* owner */
                w->pillCur[i][4] = r[5];   /* in a tank */
            }
            w->nPills = count;
        }
    }
    w->p += n;

    /* bases */
    if (!need(w, 1)) return false;
    n = d[w->p++];
    if (!need(w, n)) return false;
    if (n >= 1 && d[w->p] > 0 && d[w->p] <= COACH_SLOTS) {
        int count = d[w->p];
        size_t rec = (n - 1) / (size_t)count;
        if (rec >= 3) {
            for (i = 0; i < count; i++) {
                const uint8_t *r = d + w->p + 1 + (size_t)i * rec;
                w->baseCur[i][0] = r[0];
                w->baseCur[i][1] = r[1];
                w->baseCur[i][2] = r[2];
            }
            w->nBases = count;
        }
    }
    w->p += n;

    /* starts */
    if (!need(w, 1)) return false;
    n = d[w->p++];
    if (!need(w, n)) return false;
    w->p += n;

    /* map runs */
    for (;;) {
        uint8_t dl;
        if (!need(w, 4)) return false;
        dl = d[w->p];
        if (dl == 4 && d[w->p + 1] == 255 && d[w->p + 2] == 255 && d[w->p + 3] == 255) {
            w->p += 4;
            break;
        }
        if (dl < 4 || !need(w, dl)) {
            w->bad = true;
            return false;
        }
        w->p += dl;
        runs++;
    }
    *hadWorld = runs > 0;

    /* player blocks */
    for (i = 0; i < COACH_SLOTS; i++) {
        const uint8_t *b;
        if (!need(w, 1)) return false;
        n = d[w->p++];
        if (!need(w, n)) return false;
        b = d + w->p;
        if (n >= 5 && b[0] < COACH_SLOTS) {
            uint8_t s = b[0];
            if (b[1] && !(b[2] == 0 || b[3] == 0 || b[2] == 255 || b[3] == 255)) {
                w->tankX[s] = b[2];
                w->tankY[s] = b[3];
                w->tankSub[s] = b[4];
                /* The stocks follow three strings: the name, the place and
                   the alliances. */
                if (n > 11) {
                    size_t o = 11;
                    int k;
                    for (k = 0; k < 3 && o < n; k++) o += 1u + b[o];
                    if (o + 4 <= n) w->tankArmour[s] = b[o + 2];
                }
            } else {
                w->tankX[s] = 0;
                w->tankY[s] = 0;
            }
        } else if (n >= 2 && b[0] < COACH_SLOTS) {
            w->tankX[b[0]] = 0;
            w->tankY[b[0]] = 0;
        }
        w->p += n;
    }
    return true;
}

static bool readLog(Work *w) {
    const uint8_t *d = w->d;
    bool first = true, wantStart = true;

    if (w->len < 10 || memcmp(d, "WBOLOMOV", 8) != 0) return false;
    w->ver = d[8];
    if (w->ver < 2) return false;
    w->p = 9;
    if (!need(w, 1)) return false;
    w->p += 1u + d[w->p];
    if (!need(w, 49)) return false;
    w->gameType = d[w->p];
    w->p += 1 + 1 + 1 + 1 + 1 + 3 + 4 + 2 + 4 + 32;

    while (w->p < w->len && !w->bad && !w->oom) {
        uint8_t  op = d[w->p++];
        uint32_t absMs = (uint32_t)((w->ticks + 1) * 20u);
        if (op == LOG_QUIT) {
            break;
        } else if (op == LOG_NOEVENTS) {
            unsigned wait;
            if (!need(w, 1)) break;
            wait = d[w->p++];
            if (wait == 0) wait = 1;
            w->ticks += 1u + wait;
        } else if (op == LOG_NOEVENTS_LONG) {
            unsigned wait;
            if (!need(w, 2)) break;
            wait = (unsigned)d[w->p] | ((unsigned)d[w->p + 1] << 8);
            w->p += 2;
            if (wait == 0) wait = 1;
            w->ticks += 1u + wait;
        } else if (op == LOG_EVENT || op == LOG_EVENT_LONG) {
            unsigned count, i;
            if (!need(w, op == LOG_EVENT ? 1 : 2)) break;
            count = d[w->p++];
            if (op == LOG_EVENT_LONG) count |= (unsigned)d[w->p++] << 8;
            for (i = 0; i < count; i++) {
                uint8_t code;
                size_t  n;
                if (!need(w, 3)) break;
                code = d[w->p];
                n = ((size_t)d[w->p + 1] << 8) | d[w->p + 2];
                w->p += 3;
                if (!need(w, n)) break;
                applyEvent(w, code, d + w->p, n, absMs);
                w->p += n;
            }
            if (w->bad) break;
            w->ticks++;
            if (w->started) noteChanges(w, absMs - w->startAbsMs);
        } else if (op == LOG_EVENT_SNAPSHOT) {
            bool hadWorld = false, opened = false;
            if (!readSnapshot(w, &hadWorld)) break;
            w->ticks++;
            absMs = (uint32_t)(w->ticks * 20u);
            if (first) {
                first = false;
                if (hadWorld) {
                    wantStart = false;
                    w->started = true;
                    opened = true;
                    w->startAbsMs = 0;
                }
            } else if (wantStart && hadWorld) {
                wantStart = false;
                w->started = true;
                opened = true;
                w->startAbsMs = absMs;
            }
            /* The snapshot that opens the round is the world at its start. */
            if (w->started) noteChanges(w, opened ? 0 : absMs - w->startAbsMs);
        } else {
            w->bad = true;
            break;
        }
        if (w->started) {
            uint32_t now = (uint32_t)(w->ticks * 20u);
            if (now >= w->startAbsMs) {
                w->endMs = now - w->startAbsMs;
                noteSeconds(w, w->endMs);
                noteFrames(w, w->endMs);
            }
        }
    }
    return w->started && !w->oom;
}

/* ── attribution.trk ────────────────────────────────────────────── */

static uint32_t tickToMs(const Work *w, uint32_t tick) {
    int lo = 0, hi = w->nAnchors;
    const Anchor *a;
    uint64_t ms;
    if (w->nAnchors == 0) return tick * 10u > w->endMs ? w->endMs : tick * 10u;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (w->anchors[mid].tick <= tick) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) {
        a = &w->anchors[0];
        ms = a->ms >= (uint64_t)(a->tick - tick) * 10u ? a->ms - (uint64_t)(a->tick - tick) * 10u : 0;
    } else if (lo >= w->nAnchors) {
        a = &w->anchors[w->nAnchors - 1];
        ms = a->ms + (uint64_t)(tick - a->tick) * 10u;
    } else {
        const Anchor *b = &w->anchors[lo];
        a = &w->anchors[lo - 1];
        ms = a->ms + (uint64_t)(tick - a->tick) * (b->ms - a->ms) / (b->tick - a->tick);
    }
    return ms > w->endMs ? w->endMs : (uint32_t)ms;
}

/* A recording from before the log carried the server's tick: the server falls
 * a little behind its 100 ticks a second, so a tick is not quite 10 ms. The
 * log and the track both have every kill, in the same order, so those give
 * the time of a tick. They are used up to the first one that does not match. */
static void anchorsFromKills(Work *w, const uint8_t *t, size_t len) {
    size_t q = sizeof(AttrTrackHeader);
    int    k = 0;
    if (w->nAnchors != 0 || w->logKills.n == 0) return;
    free(w->anchors);
    w->capAnchors = 0;
    w->anchors = (Anchor *)calloc((size_t)w->logKills.n + 1u, sizeof(Anchor));
    if (w->anchors == NULL) {
        w->oom = true;
        return;
    }
    w->capAnchors = w->logKills.n + 1;
    w->nAnchors = 1;               /* the round's start is tick 0 */
    while (q < len && k < w->logKills.n) {
        size_t size = attrTrackRecordSize(t[q]);
        if (size == 0 || q + size > len) break;
        if (t[q] == ATTR_REC_KILL) {
            const Anchor *last = &w->anchors[w->nAnchors - 1];
            uint32_t tick = byteOrderGetLe32(t + q + 1);
            AttrKillRecord r;
            memcpy(&r, t + q, sizeof(r));
            if (r.killed != w->logKills.v[k].a) break;
            if (tick > last->tick && w->logKills.v[k].ms > last->ms) {
                w->anchors[w->nAnchors].tick = tick;
                w->anchors[w->nAnchors].ms = w->logKills.v[k].ms;
                w->nAnchors++;
            }
            k++;
        }
        q += size;
    }
    if (w->nAnchors == 1) w->nAnchors = 0;
}

static bool readTrack(Work *w, const uint8_t *t, size_t len) {
    AttrTrackHeader h;
    size_t q = sizeof(AttrTrackHeader);
    int i;

    if (t == NULL || len < sizeof(AttrTrackHeader)) return false;
    memcpy(&h, t, sizeof(h));
    if (memcmp(h.magic, ATTRIBUTION_TRACK_MAGIC, 4) != 0 || h.version < 2) return false;
    for (i = 0; i < COACH_SLOTS && i < MAX_TANKS; i++) {
        size_t k;
        w->team[i] = h.slots[i].team;
        w->isBot[i] = h.slots[i].isBot;
        for (k = 0; k + 1 < COACH_NAME_LEN && k < sizeof(h.slots[i].name) && h.slots[i].name[k]; k++) {
            w->name[i][k] = h.slots[i].name[k];
        }
        w->name[i][k] = '\0';
    }
    anchorsFromKills(w, t, len);
    while (q < len) {
        uint8_t type = t[q];
        size_t  size = attrTrackRecordSize(type);
        TrkEv   e;
        uint32_t ms;
        if (size == 0 || q + size > len) break;
        ms = tickToMs(w, byteOrderGetLe32(t + q + 1));
        memset(&e, 0, sizeof(e));
        e.ms = ms;
        switch (type) {
            case ATTR_REC_DAMAGE: {
                AttrDamageRecord r;
                memcpy(&r, t + q, sizeof(r));
                if (r.target == ATTR_TGT_PILL) {
                    e.a = r.targetIndex;
                    e.b = r.attacker;
                    e.c = (uint8_t)(byteOrderGetLe16(t + q + offsetof(AttrDamageRecord, amount)) > 255
                                        ? 255
                                        : byteOrderGetLe16(t + q + offsetof(AttrDamageRecord, amount)));
                    e.x = r.mapX;
                    e.y = r.mapY;
                    trkPush(w, r.destroyed ? &w->deadPills : &w->pillHits, &e);
                } else if (r.target == ATTR_TGT_TANK) {
                    e.a = r.targetIndex;
                    e.b = r.attacker;
                    e.c = r.source;
                    e.x = r.mapX;
                    e.y = r.mapY;
                    trkPush(w, &w->tankHits, &e);
                }
                break;
            }
            case ATTR_REC_KILL: {
                AttrKillRecord r;
                memcpy(&r, t + q, sizeof(r));
                e.a = r.killer;
                e.b = r.killed;
                e.c = r.deathCause;
                e.x = r.mapX;
                e.y = r.mapY;
                trkPush(w, &w->kills, &e);
                break;
            }
            case ATTR_REC_CAPTURE: {
                AttrCaptureRecord r;
                memcpy(&r, t + q, sizeof(r));
                e.a = r.target;
                e.b = r.targetIndex;
                e.c = r.newOwner;
                e.d = r.captureClass;
                e.x = r.mapX;
                e.y = r.mapY;
                trkPush(w, &w->caps, &e);
                break;
            }
            case ATTR_REC_LGM: {
                AttrLgmRecord r;
                memcpy(&r, t + q, sizeof(r));
                e.a = r.victim;
                e.b = r.killer;
                e.x = r.mapX;
                e.y = r.mapY;
                trkPush(w, &w->lgms, &e);
                break;
            }
            case ATTR_REC_ACTION: {
                AttrActionRecord r;
                memcpy(&r, t + q, sizeof(r));
                if (r.action == ATTR_ACT_BUILD) {
                    e.a = r.player;
                    e.x = r.mapX;
                    e.y = r.mapY;
                    trkPush(w, &w->places, &e);
                }
                break;
            }
            default:
                break;
        }
        q += size;
    }
    return !w->oom;
}

/* ── the state of things at a time ──────────────────────────────── */

/* The pillbox's last change at or before ms, or NULL. */
static const PillCh *pillAt(const Work *w, int i, uint32_t ms, int *idx) {
    int lo = 0, hi = w->pchN[i];
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (w->pch[i][mid].ms <= ms) lo = mid + 1;
        else hi = mid;
    }
    if (idx) *idx = lo - 1;
    return lo > 0 ? &w->pch[i][lo - 1] : NULL;
}

static int8_t baseSideAt(const Work *w, int i, uint32_t ms) {
    int k;
    int8_t s = -1;
    for (k = 0; k < w->bchN[i] && w->bch[i][k].ms <= ms; k++) s = sideOf(w, w->bch[i][k].owner);
    return s;
}

typedef struct {
    int    n;
    uint8_t x[COACH_SLOTS], y[COACH_SLOTS], idx[COACH_SLOTS];
    int8_t side[COACH_SLOTS];
} Live;

/* The live pillboxes on the map at ms. */
static void liveAt(const Work *w, uint32_t ms, Live *l) {
    int i;
    l->n = 0;
    for (i = 0; i < w->nPills; i++) {
        const PillCh *c = pillAt(w, i, ms, NULL);
        if (c == NULL || c->state != PILL_ON_MAP) continue;
        l->x[l->n] = c->x;
        l->y[l->n] = c->y;
        l->idx[l->n] = (uint8_t)i;
        l->side[l->n] = sideOf(w, c->owner);
        l->n++;
    }
}

/* Whether no pillbox of the other side reaches the square. */
static bool safeFrom(const Work *w, const Live *l, int8_t side, int x, int y) {
    int i;
    for (i = 0; i < l->n; i++) {
        if (l->side[i] >= 0 && l->side[i] != side &&
            coachDist(l->x[i], l->y[i], x, y) <= (float)w->pillRange) {
            return false;
        }
    }
    return true;
}

/* Who ends up with pillbox i after change `from`: the first later change that
 * is not a dead pillbox. Returns COACH_TAKER_OWN / COACH_TAKER_ENEMY for `side`, or
 * -1 when nobody does before the round ends. */
static int claimant(const Work *w, int i, int from, int8_t side) {
    int k;
    for (k = from + 1; k < w->pchN[i]; k++) {
        const PillCh *c = &w->pch[i][k];
        if (c->state == PILL_DEAD) continue;
        return sideOf(w, c->owner) == side ? COACH_TAKER_OWN : COACH_TAKER_ENEMY;
    }
    return -1;
}

/* ── the pill line ──────────────────────────────────────────────── */

#define COACH_PAD 16
#define COACH_GRID (256 + 2 * COACH_PAD)

static void stamp(int16_t *g, int x, int y, int radius, int strength, int sign) {
    int dx, dy;
    for (dy = -radius; dy <= radius; dy++) {
        for (dx = -radius; dx <= radius; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > radius * radius) continue;
            g[(y + dy + COACH_PAD) * COACH_GRID + (x + dx + COACH_PAD)] +=
                (int16_t)(sign * (int)((float)strength * (1.0f - sqrtf((float)d2) / (float)(radius + 1))));
        }
    }
}

static int sgn(int v) {
    return v > 0 ? 1 : (v < 0 ? -1 : 0);
}

/* Whether a square within COACH_FRONT_NEAR of (x, y) is on the front: holds
 * influence and has a neighbour, up, down, left or right, of the other sign. */
static bool nearFront(const int16_t *g, int x, int y) {
    int dx, dy;
    for (dy = -COACH_FRONT_NEAR; dy <= COACH_FRONT_NEAR; dy++) {
        for (dx = -COACH_FRONT_NEAR; dx <= COACH_FRONT_NEAR; dx++) {
            int cx, cy, s;
            if (dx * dx + dy * dy > COACH_FRONT_NEAR * COACH_FRONT_NEAR) continue;
            cx = x + dx + COACH_PAD;
            cy = y + dy + COACH_PAD;
            s = sgn(g[cy * COACH_GRID + cx]);
            if (s == 0) continue;
            if (sgn(g[cy * COACH_GRID + cx + 1]) == -s || sgn(g[cy * COACH_GRID + cx - 1]) == -s ||
                sgn(g[(cy + 1) * COACH_GRID + cx]) == -s || sgn(g[(cy - 1) * COACH_GRID + cx]) == -s) {
                return true;
            }
        }
    }
    return false;
}

/* Each side's pill line at ms. */
static void lineAt(const Work *w, uint32_t ms, int16_t *grid, LineSample out[2]) {
    Live l;
    int i, j, s, owned = 0;

    liveAt(w, ms, &l);
    memset(grid, 0, (size_t)COACH_GRID * COACH_GRID * sizeof(int16_t));
    for (i = 0; i < l.n; i++) {
        if (l.side[i] < 0) continue;
        owned++;
        stamp(grid, l.x[i], l.y[i], COACH_INF_PILL_RADIUS, COACH_INF_PILL_STRENGTH, l.side[i] == 0 ? 1 : -1);
    }
    if (owned <= COACH_INF_BASES_MAX_PILLS) {
        for (i = 0; i < w->nBases; i++) {
            int8_t bs = baseSideAt(w, i, ms);
            if (bs < 0) continue;
            stamp(grid, w->baseCur[i][0], w->baseCur[i][1], COACH_INF_BASE_RADIUS, COACH_INF_BASE_STRENGTH,
                  bs == 0 ? 1 : -1);
        }
    }
    for (s = 0; s < 2; s++) {
        int  lab[COACH_SLOTS], size[COACH_SLOTS];
        bool front[COACH_SLOTS], hasFront[COACH_SLOTS];
        float sx = 0, sy = 0;
        int minX = 255, maxX = 0, minY = 255, maxY = 0;
        out[s].n = 0;
        out[s].mask = 0;
        out[s].cx = out[s].cy = 0;
        out[s].span = 0;
        for (i = 0; i < l.n; i++) {
            lab[i] = i;
            size[i] = 0;
            hasFront[i] = false;
            front[i] = l.side[i] == s && nearFront(grid, l.x[i], l.y[i]);
        }
        /* Join pillboxes that are close together into clumps. */
        for (i = 0; i < l.n; i++) {
            if (l.side[i] != s) continue;
            for (j = i + 1; j < l.n; j++) {
                int a, b, k;
                if (l.side[j] != s) continue;
                if (coachDist(l.x[i], l.y[i], l.x[j], l.y[j]) > COACH_CLOSE_SQ) continue;
                a = lab[i];
                b = lab[j];
                if (a == b) continue;
                for (k = 0; k < l.n; k++) {
                    if (lab[k] == b) lab[k] = a;
                }
            }
        }
        for (i = 0; i < l.n; i++) {
            if (l.side[i] != s) continue;
            size[lab[i]]++;
            if (front[i]) hasFront[lab[i]] = true;
        }
        for (i = 0; i < l.n; i++) {
            if (l.side[i] != s || size[lab[i]] < 2 || !hasFront[lab[i]]) continue;
            out[s].n++;
            out[s].mask |= (uint16_t)(1u << l.idx[i]);
            sx += l.x[i];
            sy += l.y[i];
            if (l.x[i] < minX) minX = l.x[i];
            if (l.x[i] > maxX) maxX = l.x[i];
            if (l.y[i] < minY) minY = l.y[i];
            if (l.y[i] > maxY) maxY = l.y[i];
        }
        if (out[s].n) {
            out[s].cx = sx / out[s].n;
            out[s].cy = sy / out[s].n;
            out[s].span = (uint8_t)((maxX - minX > maxY - minY ? maxX - minX : maxY - minY) + 1);
        }
    }
}

static void addLineEvent(CoachRound *g, int s, uint32_t ms, uint8_t kind, const LineSample *ls) {
    CoachLineEvent *e;
    if (g->nLineEvents[s] >= COACH_LINE_EVENTS_MAX) return;
    e = &g->lineEvents[s][g->nLineEvents[s]++];
    e->ms = ms;
    e->kind = kind;
    e->x = (uint8_t)(ls->cx + 0.5f);
    e->y = (uint8_t)(ls->cy + 0.5f);
    e->span = ls->span;
}

static void lineEvents(const Work *w, CoachRound *g, int s) {
    const LineSample *ls = w->line[s];
    int n = g->nSamples, i, j;
    bool had = false, ever = false;

    g->lineFormedMs[s] = COACH_NONE_MS;
    g->lineBrokenMs[s] = COACH_NONE_MS;
    for (i = 0; i < n; i++) {
        if (!had && ls[i].n >= 2) {
            bool hold = true;
            for (j = i; j < n && j < i + COACH_LINE_HOLD_SAMPLES; j++) {
                if (ls[j].n < 2) hold = false;
            }
            if (!hold) continue;
            had = true;
            addLineEvent(g, s, (uint32_t)i * COACH_SAMPLE_MS, ever ? COACH_LINE_REFORMED : COACH_LINE_FORMED,
                         &ls[i]);
            if (!ever) g->lineFormedMs[s] = (uint32_t)i * COACH_SAMPLE_MS;
            ever = true;
        } else if (had && ls[i].n <= 1) {
            bool gone = i + COACH_LINE_HOLD_SAMPLES <= n;
            uint16_t went;
            int took = 0, p;
            for (j = i; gone && j < i + COACH_LINE_HOLD_SAMPLES; j++) {
                if (ls[j].n > 1) gone = false;
            }
            if (!gone) continue;
            had = false;
            j = i - 1;
            while (j > 0 && ls[j].n == 0) j--;
            /* Who ended up with the line pillboxes that went. */
            went = (uint16_t)(ls[j].mask & ~ls[i].mask);
            for (p = 0; p < w->nPills; p++) {
                int idx;
                if (!(went & (1u << p))) continue;
                pillAt(w, p, (uint32_t)j * COACH_SAMPLE_MS, &idx);
                if (claimant(w, p, idx, (int8_t)s) == COACH_TAKER_ENEMY) took++;
            }
            addLineEvent(g, s, (uint32_t)i * COACH_SAMPLE_MS, took > 0 ? COACH_LINE_BROKEN : COACH_LINE_ENDED,
                         &ls[j]);
            if (took > 0 && g->lineBrokenMs[s] == COACH_NONE_MS) {
                g->lineBrokenMs[s] = (uint32_t)i * COACH_SAMPLE_MS;
            }
        }
        if (had && g->lineBrokenMs[s] == COACH_NONE_MS && ls[i].n > g->lineMax[s]) {
            g->lineMax[s] = ls[i].n;
        }
    }
}

/* ── why a line broke ───────────────────────────────────────────── */

static int tanksNear(const Work *w, int8_t side, uint32_t sec, const uint8_t *px, const uint8_t *py,
                     int n) {
    int s, k, count = 0;
    if (sec >= w->nSecs) return 0;
    for (s = 0; s < COACH_SLOTS; s++) {
        uint8_t x, y;
        if (w->side[s] != side) continue;
        x = w->tx[(size_t)s * COACH_SECONDS_MAX + sec];
        y = w->ty[(size_t)s * COACH_SECONDS_MAX + sec];
        if (x == 0) continue;
        for (k = 0; k < n; k++) {
            if (coachDist(x, y, px[k], py[k]) <= COACH_AT_LINE_SQ) {
                count++;
                break;
            }
        }
    }
    return count;
}

static void whyBroke(const Work *w, CoachRound *g, int owner, CoachWhy *y) {
    uint32_t T = g->lineBrokenMs[owner], from, sec;
    int k, i, n = 0, secs = 0, none = 0, out = 0;
    uint8_t px[COACH_SLOTS], py[COACH_SLOTS];
    const LineSample *ls = NULL;
    uint32_t lineMs = 0;
    Live l;
    int8_t att = (int8_t)(1 - owner);

    if (T == COACH_NONE_MS) return;
    /* The line at its fullest in the minute before it broke, the earliest
       such moment: how it stood before the attack took it apart. */
    for (k = (int)(T / COACH_SAMPLE_MS) - 1; k >= 0 && k >= (int)(T / COACH_SAMPLE_MS) - COACH_WHY_LINE_SAMPLES; k--) {
        if (w->line[owner][k].n >= 2 && (ls == NULL || w->line[owner][k].n >= ls->n)) {
            ls = &w->line[owner][k];
            lineMs = (uint32_t)k * COACH_SAMPLE_MS;
        }
    }
    if (ls == NULL) return;
    liveAt(w, lineMs, &l);
    for (i = 0; i < l.n; i++) {
        if (ls->mask & (1u << l.idx[i])) {
            px[n] = l.x[i];
            py[n] = l.y[i];
            n++;
        }
    }
    if (n < 2) return;

    y->present = 1;
    y->owner = (uint8_t)owner;
    y->ms = T;
    y->lineMs = lineMs;
    y->x = (uint8_t)(ls->cx + 0.5f);
    y->y = (uint8_t)(ls->cy + 0.5f);
    y->linePills = (uint8_t)n;
    {
        int minX = px[0], maxX = px[0], minY = py[0], maxY = py[0];
        for (k = 1; k < n; k++) {
            if (px[k] < minX) minX = px[k];
            if (px[k] > maxX) maxX = px[k];
            if (py[k] < minY) minY = py[k];
            if (py[k] > maxY) maxY = py[k];
        }
        y->span = (uint8_t)((maxX - minX > maxY - minY ? maxX - minX : maxY - minY) + 1);
    }
    for (k = 0; k < n; k++) {
        int close = 0;
        for (i = 0; i < l.n; i++) {
            if (l.side[i] != owner || (l.x[i] == px[k] && l.y[i] == py[k])) continue;
            if (coachDist(l.x[i], l.y[i], px[k], py[k]) <= COACH_CLOSE_SQ) close++;
        }
        if (close <= 1) {
            y->weakX[y->weakPills] = px[k];
            y->weakY[y->weakPills] = py[k];
            y->weakPills++;
        }
    }
    for (i = 0; i < l.n; i++) {
        if (l.side[i] != att) continue;
        for (k = 0; k < n; k++) {
            if (coachDist(l.x[i], l.y[i], px[k], py[k]) <= (float)w->pillRange) {
                y->enemyPills++;
                break;
            }
        }
    }

    /* Who was at the line, second by second. */
    from = T > COACH_WHY_WINDOW_MS ? T - COACH_WHY_WINDOW_MS : 0;
    for (sec = from / 1000u; sec <= T / 1000u; sec++) {
        int d = tanksNear(w, (int8_t)owner, sec, px, py, n);
        int a = tanksNear(w, att, sec, px, py, n);
        secs++;
        if (d == 0) none++;
        if (a > d) out++;
    }
    if (secs) {
        y->noDefenderPct = (uint8_t)(100 * none / secs);
        y->outnumberedPct = (uint8_t)(100 * out / secs);
    }
    for (sec = T / 1000u;; sec--) {
        int a;
        if (tanksNear(w, (int8_t)owner, sec, px, py, n) != 0) break;
        a = tanksNear(w, att, sec, px, py, n);
        if (a > y->tailAttackers) y->tailAttackers = (uint8_t)a;
        y->tailNoDefenderS++;
        if (sec == from / 1000u) break;
    }

    /* What the defenders lost on the way. */
    from = T > COACH_WHY_LOSS_MS ? T - COACH_WHY_LOSS_MS : 0;
    for (i = 0; i < w->kills.n; i++) {
        const TrkEv *e = &w->kills.v[i];
        if (e->ms < from || e->ms > T || sideOf(w, e->b) != owner) continue;
        if (y->tanksLost < 255) y->tanksLost++;
        if (e->c == LAST_DEATH_BY_SHELL && e->a >= COACH_SLOTS && y->tanksLostToPills < 255) y->tanksLostToPills++;
    }
    for (i = 0; i < w->lgms.n; i++) {
        const TrkEv *e = &w->lgms.v[i];
        if (e->ms < from || e->ms > T || sideOf(w, e->a) != owner) continue;
        if (y->buildersLost < 255) y->buildersLost++;
    }

    /* Bases the defenders could refill at. */
    from = T > COACH_WHY_WINDOW_MS ? T - COACH_WHY_WINDOW_MS : 0;
    liveAt(w, from, &l);
    for (i = 0; i < w->nBases; i++) {
        int bx = w->baseCur[i][0], by = w->baseCur[i][1];
        if (baseSideAt(w, i, from) != owner) continue;
        if (!safeFrom(w, &l, (int8_t)owner, bx, by)) continue;
        if (sqrtf((bx - ls->cx) * (bx - ls->cx) + (by - ls->cy) * (by - ls->cy)) <= COACH_BASES_NEAR_SQ) {
            if (y->safeBasesNear == 0) {
                y->safeBaseX = (uint8_t)bx;
                y->safeBaseY = (uint8_t)by;
            }
            y->safeBasesNear++;
        }
    }

    /* What to call each cause. The thresholds come from 826 attacked pill
       lines in recorded games: lines break about twice as often when the
       attackers have more tanks there, or no defender is there, for a good
       part of the attack; when the line is two or three pillboxes; and when
       one safe base or none is near. Lost tanks and builders add a little. */
    y->tagTanks = (y->outnumberedPct >= 40 || y->noDefenderPct >= 40) ? COACH_CAUSE_COST
                : (y->outnumberedPct <= 10 && y->noDefenderPct <= 10) ? COACH_CAUSE_FINE
                                                                      : COACH_CAUSE_SMALL;
    y->tagThin = (y->linePills <= 3 || y->weakPills * 3 >= y->linePills * 2) ? COACH_CAUSE_COST
                                                                              : COACH_CAUSE_FINE;
    y->tagLosses = (y->buildersLost >= 2 || y->tanksLost >= 2) ? COACH_CAUSE_SMALL : COACH_CAUSE_HIDDEN;
    y->tagBases = y->safeBasesNear <= 1 ? COACH_CAUSE_COST
                : y->safeBasesNear >= 3 ? COACH_CAUSE_FINE
                                        : COACH_CAUSE_HIDDEN;
}

/* ── the pass ───────────────────────────────────────────────────── */

static void freeWork(Work *w) {
    int i;
    for (i = 0; i < COACH_SLOTS; i++) {
        free(w->pch[i]);
        free(w->bch[i]);
        free(w->ach[i]);
    }
    free(w->tx);
    free(w->ty);
    free(w->anchors);
    free(w->caps.v);
    free(w->kills.v);
    free(w->lgms.v);
    free(w->places.v);
    free(w->deadPills.v);
    free(w->pillHits.v);
    free(w->tankHits.v);
    free(w->logKills.v);
    free(w->frames);
    free(w->line[0]);
    free(w->line[1]);
    free(w);
}

/* "pill_range": N in the scripts.json member, in world units. */
static int rulesJsonPillRange(const char *json) {
    const char *p = json ? strstr(json, "\"pill_range\"") : NULL;
    long v;
    if (p == NULL) return 0;
    p = strchr(p, ':');
    if (p == NULL) return 0;
    v = strtol(p + 1, NULL, 10);
    if (v <= 0 || v > 65535) return 0;
    return (int)((v + COACH_WORLD_PER_SQUARE / 2) / COACH_WORLD_PER_SQUARE);
}

static bool fail(CoachRound *out, Work *w, CoachFail why) {
    memset(out, 0, sizeof(*out));
    out->fail = (uint8_t)why;
    if (w) freeWork(w);
    return false;
}

bool coachRoundDerive(const uint8_t *logDat, size_t logLen,
                    const uint8_t *track, size_t trackLen,
                    const char *rulesJson,
                    const CoachOptions *opt, CoachRound *g) {
    Work *w;
    int i, k, s, teams[2] = { 0, 0 }, nTeams = 0, viewer = -1;
    int16_t *grid;
    uint32_t firstBreak;

    if (g == NULL) return false;
    memset(g, 0, sizeof(*g));
    if (logDat == NULL) return fail(g, NULL, COACH_FAIL_FORMAT);
    w = (Work *)calloc(1, sizeof(Work));
    if (w == NULL) return fail(g, NULL, COACH_FAIL_MEMORY);
    w->tx = (uint8_t *)calloc(COACH_SLOTS, COACH_SECONDS_MAX);
    w->ty = (uint8_t *)calloc(COACH_SLOTS, COACH_SECONDS_MAX);
    if (w->tx == NULL || w->ty == NULL) return fail(g, w, COACH_FAIL_MEMORY);
    memset(w->tankArmour, COACH_ARMOUR_UNKNOWN, sizeof(w->tankArmour));
    w->d = logDat;
    w->len = logLen;
    w->pillRange = rulesJsonPillRange(rulesJson);
    if (w->pillRange == 0) w->pillRange = (opt && opt->pillRange > 0) ? opt->pillRange : COACH_CLASSIC_PILL_RANGE;

    /* The first two versions of the log came before the track. */
    if (logLen >= 10 && memcmp(logDat, "WBOLOMOV", 8) == 0 && logDat[8] < 2) return fail(g, w, COACH_FAIL_NO_TRACK);
    if (!readLog(w)) return fail(g, w, w->oom ? COACH_FAIL_MEMORY : COACH_FAIL_FORMAT);
    /* The classic game: a tournament or a strict tournament. An open game,
       where tanks start armed, and a scenario's round are played otherwise. */
    if (w->gameType != COACH_GAME_TOURNAMENT && w->gameType != COACH_GAME_STRICT) {
        return fail(g, w, COACH_FAIL_NOT_CLASSIC);
    }
    if (!readTrack(w, track, trackLen)) return fail(g, w, w->oom ? COACH_FAIL_MEMORY : COACH_FAIL_NO_TRACK);
    if (w->endMs < COACH_MIN_ROUND_MS) return fail(g, w, COACH_FAIL_SHORT);

    /* The two sides: the teams of the seats that had a tank in the round. */
    for (i = 0; i < COACH_SLOTS; i++) {
        w->side[i] = -1;
        if (!w->seen[i] || w->team[i] == 0) continue;
        for (k = 0; k < nTeams; k++) {
            if (teams[k] == w->team[i]) break;
        }
        if (k == nTeams) {
            if (nTeams == 2) return fail(g, w, COACH_FAIL_SIDES);
            teams[nTeams++] = w->team[i];
        }
    }
    if (nTeams != 2) return fail(g, w, COACH_FAIL_SIDES);
    if (opt && opt->bySlot) {
        for (i = 0; i < COACH_SLOTS && viewer < 0; i++) {
            if (w->seen[i] && w->team[i] != 0 && (opt->slot < 0 || opt->slot == i)) viewer = i;
        }
    } else if (opt && opt->viewerName && opt->viewerName[0]) {
        for (i = 0; i < COACH_SLOTS; i++) {
            if (w->seen[i] && strncmp(w->name[i], opt->viewerName, COACH_NAME_LEN - 1) == 0) viewer = i;
        }
    }
    if (viewer < 0) return fail(g, w, COACH_FAIL_VIEWER);
    for (i = 0; i < COACH_SLOTS; i++) {
        /* A seat that never had a tank still owns what it captured for its team. */
        if (w->team[i] == 0) continue;
        if (w->team[i] == w->team[viewer]) w->side[i] = 0;
        else if (w->team[i] == teams[0] || w->team[i] == teams[1]) w->side[i] = 1;
        if (w->seen[i] && w->side[i] >= 0) g->sideSize[w->side[i]]++;
    }
    g->equalSides = (g->sideSize[0] == g->sideSize[1] && g->sideSize[0] >= 1 && g->sideSize[0] <= 3)
                        ? g->sideSize[0] : 0;
    g->logVersion = w->ver;
    g->pillRange = (uint8_t)w->pillRange;
    g->durMs = w->endMs;
    g->nSamples = (uint16_t)(w->endMs / COACH_SAMPLE_MS + 1);
    if (g->nSamples > COACH_SAMPLES_MAX) g->nSamples = COACH_SAMPLES_MAX;
    g->nMinutes = (uint16_t)(w->endMs / 60000u + 1);
    if (g->nMinutes > COACH_MINUTES_MAX) g->nMinutes = COACH_MINUTES_MAX;

    /* Samples: what each side held, and its pill line. */
    grid = (int16_t *)malloc((size_t)COACH_GRID * COACH_GRID * sizeof(int16_t));
    w->line[0] = (LineSample *)calloc(g->nSamples, sizeof(LineSample));
    w->line[1] = (LineSample *)calloc(g->nSamples, sizeof(LineSample));
    if (grid == NULL || w->line[0] == NULL || w->line[1] == NULL) {
        free(grid);
        return fail(g, w, COACH_FAIL_MEMORY);
    }
    for (k = 0; k < g->nSamples; k++) {
        uint32_t ms = (uint32_t)k * COACH_SAMPLE_MS;
        Live l;
        LineSample both[2];
        liveAt(w, ms, &l);
        for (i = 0; i < l.n; i++) {
            if (l.side[i] >= 0) g->pills[l.side[i]][k]++;
        }
        for (i = 0; i < w->nBases; i++) {
            int8_t bs = baseSideAt(w, i, ms);
            if (bs < 0) continue;
            g->bases[bs][k]++;
            if (safeFrom(w, &l, bs, w->baseCur[i][0], w->baseCur[i][1])) g->safeBases[bs][k]++;
        }
        lineAt(w, ms, grid, both);
        for (s = 0; s < 2; s++) {
            w->line[s][k] = both[s];
            g->linePills[s][k] = both[s].n;
        }
    }
    free(grid);
    for (s = 0; s < 2; s++) lineEvents(w, g, s);

    /* Pillboxes taken from the other side. */
    g->openEndMs = g->durMs;
    for (i = 0; i < w->caps.n; i++) {
        const TrkEv *e = &w->caps.v[i];
        int8_t sd = sideOf(w, e->c);
        if (e->c < COACH_SLOTS && e->d != ATTR_CAP_ALLY) {
            CoachPlayer *pl = &g->players[e->c];
            if (e->a == ATTR_CAP_TGT_PILL) pl->pillsTaken++;
            else pl->basesTaken++;
        }
        if (sd < 0 || e->a != ATTR_CAP_TGT_PILL || e->d != ATTR_CAP_ENEMY) continue;
        if (e->ms < g->openEndMs) {
            g->openEndMs = e->ms;
            g->openX = e->x;
            g->openY = e->y;
        }
        if (e->ms / 60000u < COACH_MINUTES_MAX && g->steals[sd][e->ms / 60000u] < 255) {
            g->steals[sd][e->ms / 60000u]++;
        }
        g->stealShare[sd].num++;
        g->stealShare[0].den++;
        g->stealShare[1].den++;
    }
    k = (int)(g->openEndMs / COACH_SAMPLE_MS);
    if (k >= g->nSamples) k = g->nSamples - 1;
    for (s = 0; s < 2; s++) {
        g->basesAtOpen[s] = g->bases[s][k];
        g->pillsAtOpen[s] = g->pills[s][k];
    }
    firstBreak = g->lineBrokenMs[0] < g->lineBrokenMs[1] ? g->lineBrokenMs[0] : g->lineBrokenMs[1];
    if (firstBreak != COACH_NONE_MS) {
        uint32_t a = firstBreak > COACH_NEAR_BREAK_BEFORE_MS ? firstBreak - COACH_NEAR_BREAK_BEFORE_MS : 0;
        uint32_t b = firstBreak + COACH_NEAR_BREAK_AFTER_MS;
        for (i = 0; i < w->caps.n; i++) {
            const TrkEv *e = &w->caps.v[i];
            int8_t sd = sideOf(w, e->c);
            if (sd < 0 || e->a != ATTR_CAP_TGT_PILL || e->d != ATTR_CAP_ENEMY) continue;
            if (e->ms >= a && e->ms <= b && g->stealsNearBreak[sd] < 255) g->stealsNearBreak[sd]++;
        }
    }

    /* Bases closed off. */
    for (s = 0; s < 2; s++) {
        int run = 0;
        g->closedMs[s] = COACH_NONE_MS;
        g->deadLostMs[s] = COACH_NONE_MS;
        for (k = COACH_OPENING_SAMPLES; k < g->nSamples; k++) {
            g->fewSafe[s].den++;
            /* Few safe bases, and at least one base an enemy pillbox reaches:
               a side that only owns two bases is small, not closed off. */
            if (g->safeBases[s][k] <= COACH_FEW_SAFE && g->bases[s][k] > g->safeBases[s][k]) {
                g->fewSafe[s].num++;
                run++;
                if (run == COACH_CLOSED_SAMPLES && g->closedMs[s] == COACH_NONE_MS) {
                    int at = k - COACH_CLOSED_SAMPLES + 1;
                    g->closedMs[s] = (uint32_t)at * COACH_SAMPLE_MS;
                    g->basesAtClosed[s] = g->bases[s][at];
                    g->safeAtClosed[s] = g->safeBases[s][at];
                    {
                        Live l;
                        int p;
                        liveAt(w, g->closedMs[s], &l);
                        for (i = 0; i < w->nBases; i++) {
                            if (baseSideAt(w, i, g->closedMs[s]) != s ||
                                safeFrom(w, &l, (int8_t)s, w->baseCur[i][0], w->baseCur[i][1])) {
                                continue;
                            }
                            g->closedX[s] = w->baseCur[i][0];
                            g->closedY[s] = w->baseCur[i][1];
                            break;
                        }
                        /* The enemy pillboxes that reached any of its bases. */
                        for (p = 0; p < l.n; p++) {
                            bool reaches = false;
                            if (l.side[p] != 1 - s) continue;
                            for (i = 0; i < w->nBases && !reaches; i++) {
                                if (baseSideAt(w, i, g->closedMs[s]) != s) continue;
                                reaches = coachDist(l.x[p], l.y[p], w->baseCur[i][0], w->baseCur[i][1]) <=
                                          (float)w->pillRange;
                            }
                            if (!reaches || g->nClosedPills[s] >= COACH_SLOTS) continue;
                            g->closedPillX[s][g->nClosedPills[s]] = l.x[p];
                            g->closedPillY[s][g->nClosedPills[s]] = l.y[p];
                            g->nClosedPills[s]++;
                        }
                    }
                }
            } else {
                run = 0;
            }
        }
    }

    /* Pillboxes put down: spikes, and ones on their own in enemy reach. */
    for (i = 0; i < w->places.n; i++) {
        const TrkEv *e = &w->places.v[i];
        int8_t sd = sideOf(w, e->a);
        Live l;
        bool reach = false, lone = true, spike = false, beside = false;
        int enemyPills = 0, p, pill = -1, pidx = -1;
        if (e->a < COACH_SLOTS) g->players[e->a].pillsPlaced++;
        if (sd < 0) continue;
        liveAt(w, e->ms + 100u, &l);
        for (p = 0; p < l.n; p++) {
            float d = coachDist(l.x[p], l.y[p], e->x, e->y);
            if (l.x[p] == e->x && l.y[p] == e->y) continue;
            if (l.side[p] == sd && d <= COACH_CLOSE_SQ) lone = false;
            if (l.side[p] == 1 - sd && d <= (float)w->pillRange) {
                reach = true;
                enemyPills++;
            }
        }
        if (reach) {
            g->lonePlaced[sd].den++;
            if (lone) g->lonePlaced[sd].num++;
        }
        for (p = 0; p < w->nBases; p++) {
            float d = coachDist(w->baseCur[p][0], w->baseCur[p][1], e->x, e->y);
            if (baseSideAt(w, p, e->ms) != 1 - sd || d > (float)w->pillRange) continue;
            spike = true;
            if (d <= COACH_BESIDE_SQ) beside = true;
        }
        if (!spike) continue;
        /* The pillbox that was put there, and what became of it. */
        for (p = 0; p < w->nPills && pill < 0; p++) {
            int q;
            for (q = 0; q < w->pchN[p]; q++) {
                const PillCh *c = &w->pch[p][q];
                if (c->state == PILL_ON_MAP && c->x == e->x && c->y == e->y &&
                    c->ms + 2000u >= e->ms && c->ms <= e->ms + 2000u) {
                    pill = p;
                    pidx = q;
                    break;
                }
            }
        }
        if (pill < 0) continue;
        {
            uint32_t placed = w->pch[pill][pidx].ms;
            uint32_t life = pidx + 1 < w->pchN[pill] ? w->pch[pill][pidx + 1].ms - placed
                                                     : g->durMs - placed;
            int taker = pidx + 1 < w->pchN[pill] ? claimant(w, pill, pidx, sd) : COACH_TAKER_STANDING;
            if (taker < 0) taker = COACH_TAKER_DEAD;
            if (placed + COACH_SPIKE_SHORT_MS <= g->durMs) {
                g->spikesDown[sd].den++;
                if (life < COACH_SPIKE_SHORT_MS) g->spikesDown[sd].num++;
            }
            if (g->nSpikes[sd] < COACH_SPIKES_MAX) {
                CoachSpike *sp = &g->spikes[sd][g->nSpikes[sd]++];
                sp->ms = placed;
                sp->lifeMs = life;
                sp->x = e->x;
                sp->y = e->y;
                sp->beside = beside;
                sp->alone = lone;
                sp->enemyPills = (uint8_t)enemyPills;
                sp->taker = (uint8_t)taker;
            }
        }
    }

    /* Own pillboxes the enemy shot down: who picked them up. */
    for (i = 0; i < w->deadPills.n; i++) {
        const TrkEv *e = &w->deadPills.v[i];
        const PillCh *c;
        int idx, who;
        int8_t sd;
        if (e->a >= w->nPills) continue;
        c = pillAt(w, e->a, e->ms > 200u ? e->ms - 200u : 0, &idx);
        if (c == NULL || c->state != PILL_ON_MAP) continue;
        sd = sideOf(w, c->owner);
        if (sd < 0 || sideOf(w, e->b) != 1 - sd) continue;
        who = claimant(w, e->a, idx, sd);
        if (who < 0) continue;
        g->deadLost[sd].den++;
        if (who == COACH_TAKER_ENEMY) {
            g->deadLost[sd].num++;
            if (g->deadLostMs[sd] == COACH_NONE_MS) {
                g->deadLostMs[sd] = e->ms;
                g->deadLostX[sd] = c->x;
                g->deadLostY[sd] = c->y;
            }
            if (g->nDeadKept[sd] < COACH_DEAD_MARKS_MAX) {
                g->deadKeptX[sd][g->nDeadKept[sd]] = c->x;
                g->deadKeptY[sd][g->nDeadKept[sd]] = c->y;
                g->nDeadKept[sd]++;
            }
        }
    }

    /* Heating: a side's shots at its own standing pillbox, which make it
       fire faster. A hit on one already low on armour is more likely an
       attempt to take it down, and is not counted. */
    for (i = 0; i < w->pillHits.n; i++) {
        const TrkEv *e = &w->pillHits.v[i];
        const PillCh *c;
        int8_t sd;
        int before = e->c, q;
        if (e->a >= w->nPills) continue;
        c = pillAt(w, e->a, e->ms > 200u ? e->ms - 200u : 0, NULL);
        if (c == NULL || c->state != PILL_ON_MAP) continue;
        sd = sideOf(w, c->owner);
        if (sd < 0 || sideOf(w, e->b) != sd) continue;
        /* Armour before the hit: what the log shows after it, plus what it took. */
        for (q = 0; q < w->achN[e->a] && w->ach[e->a][q].ms <= e->ms + 40u; q++) {
            before = w->ach[e->a][q].armour + e->c;
        }
        if (before <= COACH_HEAT_LOW_ARMOUR) continue;
        if (g->heatHits[sd] < 65535) g->heatHits[sd]++;
        if (e->b < COACH_SLOTS) g->players[e->b].heatHits++;
    }

    /* The players. */
    for (i = 0; i < COACH_SLOTS; i++) {
        CoachPlayer *pl = &g->players[i];
        if (!w->seen[i] || w->side[i] < 0) {
            memset(pl, 0, sizeof(*pl));
            continue;
        }
        pl->present = 1;
        pl->side = (uint8_t)w->side[i];
        pl->isBot = w->isBot[i];
        memcpy(pl->name, w->name[i], COACH_NAME_LEN);
    }
    for (i = 0; i < w->kills.n; i++) {
        uint8_t v = w->kills.v[i].b;
        if (v < COACH_SLOTS && g->players[v].present) g->players[v].tanksLost++;
    }
    for (i = 0; i < w->lgms.n; i++) {
        uint8_t v = w->lgms.v[i].a;
        if (v < COACH_SLOTS && g->players[v].present) g->players[v].buildersLost++;
    }

    /* Who won: the side the other gave up to, else the side that ended with
       every base, else the side well ahead. */
    {
        int last = g->nSamples - 1;
        int lead = (g->bases[0][last] + g->pills[0][last]) - (g->bases[1][last] + g->pills[1][last]);
        g->winner = -1;
        if (g->bases[0][last] > 0 && g->bases[1][last] == 0) g->winner = 0;
        else if (g->bases[1][last] > 0 && g->bases[0][last] == 0) g->winner = 1;
        else if (lead >= COACH_WIN_LEAD) g->winner = 0;
        else if (lead <= -COACH_WIN_LEAD) g->winner = 1;
        /* A side that gave up lost, whatever it still held. The vote names
           the team; one that does not is the team of whoever started it. */
        if (w->surrendered) {
            int gaveUp = -1;
            if (w->surrenderTeam != 0) {
                gaveUp = w->surrenderTeam == w->team[viewer] ? 0
                       : (w->surrenderTeam == teams[0] || w->surrenderTeam == teams[1]) ? 1 : -1;
            }
            if (gaveUp < 0) gaveUp = sideOf(w, w->surrenderSlot);
            if (gaveUp >= 0) g->winner = (int8_t)(1 - gaveUp);
        }
    }

    /* Why a line broke: the viewer's own, unless the viewer's side won and
       broke the other's. */
    {
        int owner = g->lineBrokenMs[0] != COACH_NONE_MS ? 0 : 1;
        if (g->winner == 0 && g->lineBrokenMs[1] != COACH_NONE_MS) owner = 1;
        whyBroke(w, g, owner, &g->why);
        /* The viewer's own line, for the coach, whichever the views show. */
        if (owner == 0) g->ownLine = g->why;
        else if (g->lineBrokenMs[0] != COACH_NONE_MS) whyBroke(w, g, 0, &g->ownLine);
    }

    /* The viewer's own play. */
    coachPlayerDerive(w, viewer, &g->self);

    freeWork(w);
    return true;
}

/* ── the bands file ─────────────────────────────────────────────── */

bool coachBandsParse(const char *text, size_t len, CoachBands *out) {
    static const char *const rows[COACH_BAND_COUNT] = { "steal_share", "dead_lost", "few_safe" };
    size_t p = 0;
    bool any = false;

    if (out == NULL) return false;
    memset(out, 0, sizeof(*out));
    if (text == NULL) return false;
    while (p < len) {
        char line[128];
        size_t n = 0;
        char *eq;
        while (p < len && text[p] != '\n') {
            if (n + 1 < sizeof(line) && text[p] != '\r') line[n++] = text[p];
            p++;
        }
        p++;
        line[n] = '\0';
        eq = strchr(line, '=');
        if (line[0] == '#' || eq == NULL || strncmp(line, "shape", 5) != 0) continue;
        if (line[5] < '1' || line[5] > '3' || line[6] != '.') continue;
        *eq = '\0';
        {
            int shape = line[5] - '0', r;
            const char *key = line + 7;
            if (strcmp(key, "games") == 0) {
                out->games[shape] = (uint32_t)strtoul(eq + 1, NULL, 10);
                continue;
            }
            for (r = 0; r < COACH_BAND_COUNT; r++) {
                char *end;
                long a, b, c;
                if (strcmp(key, rows[r]) != 0) continue;
                a = strtol(eq + 1, &end, 10);
                if (*end != ',') break;
                b = strtol(end + 1, &end, 10);
                if (*end != ',') break;
                c = strtol(end + 1, &end, 10);
                if (a < 0 || a > b || b > c || c > 100) break;
                out->band[shape][r].have = 1;
                out->band[shape][r].lowPct = (uint8_t)a;
                out->band[shape][r].midPct = (uint8_t)b;
                out->band[shape][r].highPct = (uint8_t)c;
                any = true;
            }
        }
    }
    out->loaded = any ? 1 : 0;
    return any;
}
