/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * post_game_coach_player.c — the Post-Game Coach's checks on one player's own
 * play: how they died near pillboxes, how soon they went for one, and what
 * they did well.
 *
 * The round is walked once in COACH_FRAME_MS steps. A stretch in range of
 * pillboxes that would shoot the player is an attack, and it goes on until
 * they have been out of range for a while or have died. "In range" is
 * distance alone: the recording's walls and trees are not looked at. A
 * neutral pillbox counts, since it shoots everyone.
 *
 * The limits come from recorded tournament games: of the attacks that began
 * on 10 armour or less 32% ended in death against 8% of those on full armour,
 * and 7% with one pillbox in range against 17% with three.
 */

#include <math.h>
#include <string.h>

#include "attribution_track.h"
#include "global.h"            /* LAST_DEATH_BY_* */
#include "post_game_coach_work.h"

#define SELF_OUT_MS          2000u   /* out of range this long ends an attack */
#define SELF_LOW_ENTRY       15      /* going in on this much armour or less is low */
#define SELF_VERY_LOW        10      /* the time to leave */
#define SELF_STAY_MS         3000u   /* staying this long after that is staying */
#define SELF_MANY_PILLS      3
#define SELF_HITS_FOR_NOTHING 5
#define SELF_DEATH_BEFORE_MS 400u    /* a kill record this near the tank's last frame is its death */
#define SELF_DEATH_AFTER_MS  800u
#define SELF_SUNK_MS         3000u   /* hit this recently, a drowning was not a slip */
#define SELF_SOON_MS         45000u  /* a first hit later than this is late */
#define SELF_FAST_MS         25000u  /* and one this soon is a good start */
#define SELF_JOIN_MS         20000u  /* in the round this soon: they had an opening */
#define SELF_LEAD_MS         8000u   /* how much of the time before a death is worth seeing */

typedef struct {
    int     n;
    uint8_t x[COACH_SLOTS], y[COACH_SLOTS];
} Near;

typedef struct {
    bool     open;
    uint32_t fromMs, lastMs;
    uint8_t  entry;      /* armour going in */
    uint32_t lowMs;      /* when armour first got very low in range */
    Near     reach;      /* the pillboxes in range at the last look */
} Attack;

/* Whether pillbox owner would shoot slot. */
static bool shootsAt(const Work *w, uint8_t owner, int slot) {
    if (owner >= COACH_SLOTS) return true;
    if (owner == slot) return false;
    return w->team[owner] == 0 || w->team[owner] != w->team[slot];
}

/* Who held pillbox i just before ms, and whether it stood then. */
static bool standingOwner(const Work *w, int i, uint32_t ms, uint8_t *owner) {
    const PillCh *c = NULL;
    int k;
    if (i >= w->nPills) return false;
    for (k = 0; k < w->pchN[i] && w->pch[i][k].ms + 40u < ms; k++) c = &w->pch[i][k];
    if (c == NULL || c->state != PILL_ON_MAP) return false;
    *owner = c->owner;
    return true;
}

/* The player's hits on pillboxes that would shoot them, from fromMs to toMs;
 * *killed is how many of those shot one down. */
static int hitsOnPills(const Work *w, int slot, uint32_t fromMs, uint32_t toMs, int *killed) {
    const TrkList *lists[2] = { &w->pillHits, &w->deadPills };
    int l, i, n = 0;
    *killed = 0;
    for (l = 0; l < 2; l++) {
        for (i = 0; i < lists[l]->n; i++) {
            const TrkEv *e = &lists[l]->v[i];
            uint8_t owner;
            if (e->ms > toMs) break;
            if (e->ms < fromMs || e->b != slot) continue;
            if (standingOwner(w, e->a, e->ms, &owner) && !shootsAt(w, owner, slot)) continue;
            n++;
            if (l == 1) (*killed)++;
        }
    }
    return n;
}

static int hitsFromPills(const Work *w, int slot, uint32_t fromMs, uint32_t toMs) {
    int i, n = 0;
    for (i = 0; i < w->tankHits.n; i++) {
        const TrkEv *e = &w->tankHits.v[i];
        if (e->ms > toMs) break;
        if (e->ms >= fromMs && e->a == slot && e->b >= COACH_SLOTS && e->c == ATTR_SRC_SHELL) n++;
    }
    return n;
}

static bool hitLately(const Work *w, int slot, uint32_t ms) {
    int i;
    for (i = 0; i < w->tankHits.n; i++) {
        const TrkEv *e = &w->tankHits.v[i];
        if (e->ms > ms + 100u) break;
        if (e->a == slot && e->ms + SELF_SUNK_MS >= ms) return true;
    }
    return false;
}

/* Counts one more of t, and keeps this one when it is the worst so far. */
static void note(CoachSelfThing *t, bool worse, int value, uint32_t fromMs, uint32_t ms, int x, int y,
                 const Near *reach) {
    int i;
    t->count++;
    if (t->count > 1 && !worse) return;
    t->value = (uint16_t)value;
    t->ms = ms;
    t->fromMs = fromMs;
    t->x = (uint8_t)x;
    t->y = (uint8_t)y;
    t->nPills = 0;
    if (reach == NULL) return;
    for (i = 0; i < reach->n && i < COACH_SELF_PILLS_MAX; i++) {
        t->pillX[i] = reach->x[i];
        t->pillY[i] = reach->y[i];
        t->nPills++;
    }
}

/* The player's death that goes with the tank's last frame, or NULL. */
static const TrkEv *deathAt(const Work *w, int slot, uint32_t lastMs) {
    int i;
    for (i = 0; i < w->kills.n; i++) {
        const TrkEv *e = &w->kills.v[i];
        if (e->b != slot || e->ms + SELF_DEATH_BEFORE_MS < lastMs) continue;
        return e->ms <= lastMs + COACH_FRAME_MS + SELF_DEATH_AFTER_MS ? e : NULL;
    }
    return NULL;
}

/* What an attack came to: dead is the death it ended in, or NULL. */
static void closeAttack(const Work *w, int slot, const Attack *a, const TrkEv *dead, CoachSelf *out) {
    int killed = 0, dealt, hits, afterLow = 0;
    uint32_t end = dead != NULL ? dead->ms : a->lastMs;
    uint32_t from;
    CoachSelfThing *t;

    if (out->attacks < 65535) out->attacks++;
    dealt = hitsOnPills(w, slot, a->fromMs, end + 200u, &killed);
    if (dead == NULL) {
        if (killed > 0) {
            t = &out->well[COACH_SELF_WELL_KILLS];
            note(t, killed > t->value, killed, a->fromMs, end, 0, 0, NULL);
            /* The place is the first pillbox that was near. */
            if (t->ms == end && a->reach.n > 0) {
                t->x = a->reach.x[0];
                t->y = a->reach.y[0];
            }
        }
        return;
    }
    /* A pillbox's shell has no player as its killer. */
    if (dead->c != LAST_DEATH_BY_SHELL || dead->a < COACH_SLOTS) return;
    from = end > SELF_LEAD_MS ? end - SELF_LEAD_MS : 0;
    if (a->entry != COACH_ARMOUR_UNKNOWN && a->entry <= SELF_LOW_ENTRY) {
        t = &out->fix[COACH_SELF_REFUEL];
        note(t, a->entry < t->value, a->entry, from, end, dead->x, dead->y, &a->reach);
        return;
    }
    if (a->reach.n >= SELF_MANY_PILLS) {
        t = &out->fix[COACH_SELF_MANY];
        note(t, a->reach.n > t->value, a->reach.n, from, end, dead->x, dead->y, &a->reach);
        return;
    }
    hits = hitsFromPills(w, slot, a->fromMs, end + 200u);
    if (hits >= SELF_HITS_FOR_NOTHING && dealt == 0) {
        t = &out->fix[COACH_SELF_NOTHING];
        note(t, hits > t->value, hits, from, end, dead->x, dead->y, &a->reach);
        return;
    }
    if (a->lowMs != COACH_NONE_MS && end >= a->lowMs + SELF_STAY_MS) {
        hitsOnPills(w, slot, a->lowMs, end + 200u, &afterLow);
        if (afterLow == 0) {
            int secs = (int)((end - a->lowMs + 500u) / 1000u);
            t = &out->fix[COACH_SELF_STAY];
            if (a->lowMs < from + 2000u) from = a->lowMs > 2000u ? a->lowMs - 2000u : 0;
            note(t, secs > t->value, secs, from, end, dead->x, dead->y, &a->reach);
        }
    }
}

/* Whether the side that shot pillbox i down at ms is the next to hold it. */
static bool pickedUp(const Work *w, int i, uint32_t ms, int slot) {
    int k;
    for (k = 0; k < w->pchN[i]; k++) {
        const PillCh *c = &w->pch[i][k];
        if (c->ms + 40u < ms || c->state == PILL_DEAD) continue;
        if (c->ms <= ms && c->state == PILL_ON_MAP) continue;
        return !shootsAt(w, c->owner, slot);
    }
    return false;
}

void coachPlayerDerive(const Work *w, int slot, CoachSelf *out) {
    int      at[COACH_SLOTS];
    Attack   a;
    uint32_t firstMs = COACH_NONE_MS, lifeMs = 0;
    bool     alive = false;
    int      f, i;

    memset(out, 0, sizeof(*out));
    memset(at, 0, sizeof(at));
    memset(&a, 0, sizeof(a));
    out->firstHitMs = COACH_NONE_MS;
    if (slot < 0 || slot >= COACH_SLOTS || !w->seen[slot]) return;
    out->present = 1;
    out->slot = (uint8_t)slot;

    for (f = 0; f <= w->nFrames; f++) {
        const uint32_t ms = (uint32_t)f * COACH_FRAME_MS;
        const TankFrame *t = f < w->nFrames ? &w->frames[(size_t)f * COACH_SLOTS + (size_t)slot] : NULL;
        const bool here = t != NULL && t->x != 0;
        Near reach;

        if (!here) {
            if (alive) {
                const uint32_t last = ms - COACH_FRAME_MS;
                const TrkEv *dead = f < w->nFrames ? deathAt(w, slot, last) : NULL;
                alive = false;
                if (last - lifeMs > out->longestLifeMs) {
                    CoachSelfThing *lw = &out->well[COACH_SELF_WELL_LIFE];
                    out->longestLifeMs = last - lifeMs;
                    lw->count = 1;
                    lw->value = (uint16_t)((last - lifeMs) / 1000u);
                    lw->fromMs = lifeMs;
                    lw->ms = last;
                }
                if (a.open) closeAttack(w, slot, &a, dead, out);
                a.open = false;
                /* Not one who was under fire: a hit can sink the boat. */
                if (dead != NULL && dead->c == LAST_DEATH_BY_DEEPSEA && !hitLately(w, slot, dead->ms)) {
                    note(&out->fix[COACH_SELF_WATER], false, 0,
                         dead->ms > SELF_LEAD_MS ? dead->ms - SELF_LEAD_MS : 0, dead->ms, dead->x, dead->y, NULL);
                }
            }
            continue;
        }
        if (firstMs == COACH_NONE_MS) firstMs = ms;
        if (!alive) {
            alive = true;
            lifeMs = ms;
        }
        out->aliveMs += COACH_FRAME_MS;
        if (t->armour != COACH_ARMOUR_UNKNOWN) out->hasArmour = 1;

        reach.n = 0;
        for (i = 0; i < w->nPills; i++) {
            const PillCh *c;
            float dx, dy;
            while (at[i] + 1 < w->pchN[i] && w->pch[i][at[i] + 1].ms <= ms) at[i]++;
            if (w->pchN[i] == 0 || w->pch[i][at[i]].ms > ms) continue;
            c = &w->pch[i][at[i]];
            if (c->state != PILL_ON_MAP || !shootsAt(w, c->owner, slot)) continue;
            dx = (float)t->x + (float)(t->sub >> 4) / 16.0f - (float)c->x - 0.5f;
            dy = (float)t->y + (float)(t->sub & 15) / 16.0f - (float)c->y - 0.5f;
            if (dx * dx + dy * dy > (float)(w->pillRange * w->pillRange)) continue;
            reach.x[reach.n] = c->x;
            reach.y[reach.n] = c->y;
            reach.n++;
        }
        if (reach.n > 0) {
            if (!a.open) {
                a.open = true;
                a.fromMs = ms;
                a.entry = t->armour;
                a.lowMs = COACH_NONE_MS;
            }
            a.lastMs = ms;
            a.reach = reach;
            if (t->armour > SELF_VERY_LOW) a.lowMs = COACH_NONE_MS;
            else if (a.lowMs == COACH_NONE_MS) a.lowMs = ms;
        } else if (a.open && ms - a.lastMs > SELF_OUT_MS) {
            closeAttack(w, slot, &a, NULL, out);
            a.open = false;
        }
    }

    for (i = 0; i < w->kills.n; i++) {
        if (w->kills.v[i].b == slot) out->deaths++;
    }

    /* The pillboxes they shot down, and who had them next. */
    {
        CoachSelfThing *p = &out->well[COACH_SELF_WELL_PICKUP];
        for (i = 0; i < w->deadPills.n; i++) {
            const TrkEv *e = &w->deadPills.v[i];
            uint8_t owner;
            if (e->b != slot || e->a >= w->nPills) continue;
            if (standingOwner(w, e->a, e->ms, &owner) && !shootsAt(w, owner, slot)) continue;
            out->pillsShotDown++;
            if (pickedUp(w, e->a, e->ms, slot)) p->count++;
        }
        p->value = out->pillsShotDown;
        p->ms = COACH_NONE_MS;
    }
    {
        CoachSelfThing *st = &out->well[COACH_SELF_WELL_STEALS];
        for (i = 0; i < w->caps.n; i++) {
            const TrkEv *e = &w->caps.v[i];
            if (e->c != slot || e->a != ATTR_CAP_TGT_PILL || e->d != ATTR_CAP_ENEMY) continue;
            note(st, false, 0, e->ms > SELF_LEAD_MS ? e->ms - SELF_LEAD_MS : 0, e->ms, e->x, e->y, NULL);
        }
    }

    /* Their first hit on a pillbox, for a player who was there for the
       opening. */
    if (firstMs != COACH_NONE_MS && firstMs <= SELF_JOIN_MS) {
        const TrkList *lists[2] = { &w->pillHits, &w->deadPills };
        uint32_t hit = COACH_NONE_MS;
        int l, hx = 0, hy = 0;
        for (l = 0; l < 2; l++) {
            for (i = 0; i < lists[l]->n; i++) {
                const TrkEv *e = &lists[l]->v[i];
                uint8_t owner;
                if (e->b != slot || e->ms >= hit) continue;
                if (standingOwner(w, e->a, e->ms, &owner) && !shootsAt(w, owner, slot)) continue;
                hit = e->ms;
                hx = e->x;
                hy = e->y;
                break;
            }
        }
        if (hit != COACH_NONE_MS) out->firstHitMs = hit > firstMs ? hit - firstMs : 0;
        if (hit == COACH_NONE_MS ? w->endMs >= firstMs + 4u * SELF_SOON_MS : out->firstHitMs > SELF_SOON_MS) {
            note(&out->fix[COACH_SELF_SOONER], true,
                 hit == COACH_NONE_MS ? 0 : (int)(out->firstHitMs / 1000u), firstMs,
                 hit == COACH_NONE_MS ? w->endMs : hit, hx, hy, NULL);
        } else if (hit != COACH_NONE_MS && out->firstHitMs <= SELF_FAST_MS) {
            note(&out->well[COACH_SELF_WELL_START], true, (int)(out->firstHitMs / 1000u),
                 hit > SELF_LEAD_MS ? hit - SELF_LEAD_MS : 0, hit, hx, hy, NULL);
        }
    }
}
