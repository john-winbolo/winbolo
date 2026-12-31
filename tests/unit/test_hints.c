/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The on-screen hints (src/bolo/hints.c), checked against the engine.
 *
 * Every case builds a small arena of open grass on a running server sim and
 * fires real shells in it: shellsAddItem and shellsUpdate for a tank's,
 * pillsUpdate for a pillbox's. What the hint said is compared with what the
 * shell did.
 *
 *   1. hints_shot_matches_engine: the shot line stops on the square, and for
 *      a shell that runs out at the point, the real shell does, for every
 *      half bradian and four gunsight lengths from two places in a square.
 *   2. hints_wall_cover_matches_engine: a new wall stops hintsWallCover
 *      shells and no more.
 *   3. hints_pill_shots_match_engine: hintsPillShotsBeforeDeath counts the
 *      shells pillsUpdate fires while pillsDamagePos takes the pillbox down.
 *   4. hints_rings: one ring for each standing pillbox that is not the
 *      player's side's, and the inside flag is the pillbox's own
 *      range test. hints_shot_shows_near_pill: the shot line is there only
 *      while the gun points within HINT_SHOT_SHOW_BRADIANS of a pillbox in
 *      reach.
 *      hints_rings_fade_with_distance: a ring comes up as the tank nears it.
 *      hints_rings_anger: the client's count of a pillbox's anger is the
 *      engine's own, hit by hit and as it calms.
 *      hints_rings_in_sight: a pillbox behind a wall or outside the block
 *      the player sees has no ring, and has one again once it is in sight.
 *      hints_shot_and_blocker_in_sight: nor does it bring up the shot line,
 *      stop it, or get a blocker.
 *   5. hints_blocker_pill: with a pillbox carried, the pillbox's real shot
 *      stops on the square offered and the tank's real shot from the square
 *      to stand on lands on the pillbox.
 *   6. hints_blocker_walls: with trees and no pillbox, one wall against a
 *      pillbox that dies before the wall does and two against a whole one,
 *      both checked the same way.
 *   7. hints_blocker_none: nothing to build with asks for trees; a boat, a pillbox out of
 *      reach, and squares inside a second pillbox's reach offer nothing.
 *      hints_blocker_tight: a lake shore with one tree on the line of fire
 *      still gets a square, checked with real shells.
 *   8. hints_blocker_standing_cover: cover already built is still given a
 *      square to shoot from.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "bases.h"
#include "pillbox.h"
#include "players.h"
#include "shells.h"
#include "tank.h"
#include "util.h"
#include "hints.h"
#include "overview_map.h"
#include "test_harness.h"

#define HT_HALF 12      /* the arena reaches this many squares each way */
#define HT_ME   0       /* the player the hints are for */

typedef struct {
    ServerSim *sim;
    GameSim   *gs;
    int        cx, cy;  /* the middle square of the arena */
} HtFixture;

typedef struct {
    bool  hit;      /* the shell stopped on something */
    int   mx, my;   /* the square, for a hit */
    WORLD endX, endY; /* where it ran out, for a miss */
} HtEngine;

static WORLD ht_mid(int m) {
    return (WORLD) ((m << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE);
}

static void ht_pill(HtFixture *f, BYTE slot, int mx, int my, BYTE owner,
                    BYTE armour) {
    f->gs->pb->item[slot].x        = (BYTE) mx;
    f->gs->pb->item[slot].y        = (BYTE) my;
    f->gs->pb->item[slot].owner    = owner;
    f->gs->pb->item[slot].armour   = armour;
    f->gs->pb->item[slot].inTank   = FALSE;
    f->gs->pb->item[slot].speed    = (BYTE) f->gs->rules.pill_attack_ticks;
    f->gs->pb->item[slot].reload   = 0;
    f->gs->pb->item[slot].coolDown = 0;
    f->gs->pb->item[slot].justSeen = FALSE;
    f->gs->pb->active[slot]        = TRUE;
}

static void ht_grass(HtFixture *f) {
    int x, y;
    for (y = f->cy - HT_HALF; y <= f->cy + HT_HALF; y++) {
        for (x = f->cx - HT_HALF; x <= f->cx + HT_HALF; x++) {
            mapSetPos(f->gs, &f->gs->mp, (BYTE) x, (BYTE) y, GRASS, FALSE, TRUE);
        }
    }
}

/* A running sim with an arena of grass that holds no base, every pillbox off
 * the map, and trees hiding nothing. */
static int ht_setup(HtFixture *f) {
    BYTE i;
    int  cx, cy;
    bool found = false;

    memset(f, 0, sizeof(*f));
    f->sim = ut_make_running_sim("Host");
    UT_ASSERT(f->sim != NULL);
    f->gs = serverSimGetGameSim(f->sim);
    UT_ASSERT(f->gs != NULL && f->gs->tanks[HT_ME] != NULL);
    UT_ASSERT(pillsGetNumPills(&f->gs->pb) >= 4);

    for (cy = 40; cy <= 215 && !found; cy += 5) {
        for (cx = 40; cx <= 215 && !found; cx += 5) {
            bool clear = true;
            int  x, y;
            for (y = cy - HT_HALF; y <= cy + HT_HALF && clear; y++) {
                for (x = cx - HT_HALF; x <= cx + HT_HALF && clear; x++) {
                    if (basesExistPos(&f->gs->bs, (BYTE) x, (BYTE) y) == TRUE) {
                        clear = false;
                    }
                }
            }
            if (clear) {
                f->cx = cx;
                f->cy = cy;
                found = true;
            }
        }
    }
    UT_ASSERT_MSG(found, "no block of the map without a base in it");
    ht_grass(f);
    for (i = 0; i < f->gs->pb->numPills; i++) {
        f->gs->pb->active[i] = FALSE;
    }
    f->gs->rules.tree_hide_distance = 65535;
    /* Lag compensation off, so a shell tests a tank where it stands. */
    f->gs->lagCompTicks = 0;
    return 0;
}

static void ht_tank_at(HtFixture *f, WORLD x, WORLD y) {
    f->gs->tanks[HT_ME]->x = x;
    f->gs->tanks[HT_ME]->y = y;
}

/* Fly the shell at the head of the list until it ends, and say how. */
static int ht_fly(HtFixture *f, HtEngine *out) {
    tank tanks[MAX_TANKS];
    lgm *lgms[MAX_TANKS];
    int  t;

    memset(out, 0, sizeof(*out));
    UT_ASSERT(f->gs->shs != NULL);
    for (t = 0; t < 400; t++) {
        BYTE  n = 0;
        BYTE  c;
        int   wx = 0, wy = 0;
        /* A shell that runs out is dropped by the update that ends it, one
         * update after its last move, so where it was going into that
         * update is where it ended. */
        WORLD lastX = f->gs->shs->x;
        WORLD lastY = f->gs->shs->y;
        for (c = 0; c < MAX_TANKS; c++) {
            if (f->sim->playerConnected[c] && f->gs->tanks[c] != NULL) {
                tanks[n] = f->gs->tanks[c];
                lgms[n]  = &f->gs->lgmen[c];
                n++;
            }
        }
        shellsUpdate(f->gs, tanks, n, lgms, &f->gs->ss);
        if (shellsDebugHitLogCount() > 0) {
            UT_ASSERT(shellsDebugHitLogGet(0, &wx, &wy, NULL, NULL) == 1);
            out->hit = true;
            out->mx  = wx >> TANK_SHIFT_MAPSIZE;
            out->my  = wy >> TANK_SHIFT_MAPSIZE;
            break;
        }
        if (f->gs->shs == NULL || f->gs->shs->shellDead == TRUE) {
            out->endX = lastX;
            out->endY = lastY;
            break;
        }
    }
    UT_ASSERT_MSG(t < 400, "the shell never ended");
    /* The server drops a dead shell on its next update. */
    {
        BYTE n = 0;
        BYTE c;
        for (c = 0; c < MAX_TANKS; c++) {
            if (f->sim->playerConnected[c] && f->gs->tanks[c] != NULL) {
                tanks[n] = f->gs->tanks[c];
                lgms[n]  = &f->gs->lgmen[c];
                n++;
            }
        }
        shellsUpdate(f->gs, tanks, n, lgms, &f->gs->ss);
    }
    UT_ASSERT(f->gs->shs == NULL);
    return 0;
}

/* One real shell from the player's tank. */
static int ht_tank_shot(HtFixture *f, WORLD x, WORLD y, TURNTYPE angle,
                        BYTE sightLen, HtEngine *out) {
    TURNTYPE len = (TURNTYPE) sightLen / 2;
    shellsDebugHitLogClear();
    shellsAddItem(f->gs, &f->gs->shs, x, y, angle, len, HT_ME, NEUTRAL,
                  DMG_NO_PILL, FALSE);
    return ht_fly(f, out);
}

/* One real shell from pillbox slot at the player's tank, which is standing
 * still: the pillbox is armed and pillsUpdate picks the aim. */
static int ht_pill_shot(HtFixture *f, BYTE slot, HtEngine *out) {
    bool conn[MAX_TANKS];
    memset(conn, 0, sizeof(conn));
    conn[HT_ME] = true;
    f->gs->pb->item[slot].reload   = f->gs->pb->item[slot].speed;
    f->gs->pb->item[slot].justSeen = TRUE;
    shellsDebugHitLogClear();
    UT_ASSERT(f->gs->shs == NULL);
    pillsUpdate(f->gs, f->gs->tanks, conn, MAX_TANKS);
    UT_ASSERT_MSG(f->gs->shs != NULL, "the pillbox did not fire");
    return ht_fly(f, out);
}

static void ht_self(HtFixture *f, HintSelf *self, WORLD x, WORLD y) {
    memset(self, 0, sizeof(*self));
    self->alive       = true;
    self->x           = x;
    self->y           = y;
    self->sightLen    = (BYTE) f->gs->rules.gunsight_max;
    self->player      = HT_ME;
    self->reloadTicks = tankReloadTicks(f->gs, f->gs->tanks[HT_ME]);
    ht_tank_at(f, x, y);
}

/* ------------------------------------------------------------------ */

/* The things the shot test fires at, put back before every shot. */
static void ht_shot_scene(HtFixture *f) {
    int cx = f->cx, cy = f->cy;
    mapSetPos(f->gs, &f->gs->mp, (BYTE) (cx + 3), (BYTE) (cy - 2), BUILDING, FALSE, TRUE);
    mapSetPos(f->gs, &f->gs->mp, (BYTE) (cx + 3), (BYTE) (cy - 1), HALFBUILDING, FALSE, TRUE);
    mapSetPos(f->gs, &f->gs->mp, (BYTE) (cx - 4), (BYTE) (cy + 1), FOREST, FALSE, TRUE);
    mapSetPos(f->gs, &f->gs->mp, (BYTE) (cx - 3), (BYTE) (cy + 3), FOREST, FALSE, TRUE);
    mapSetPos(f->gs, &f->gs->mp, (BYTE) (cx + 1), (BYTE) (cy + 4), RUBBLE, FALSE, TRUE);
    mapSetPos(f->gs, &f->gs->mp, (BYTE) (cx - 1), (BYTE) (cy + 5), SWAMP, FALSE, TRUE);
    ht_pill(f, 0, cx, cy - 5, NEUTRAL, 15);     /* would shoot the player */
    ht_pill(f, 1, cx + 5, cy + 2, HT_ME, 15);   /* the player's own */
    ht_pill(f, 2, cx - 2, cy - 2, NEUTRAL, 0);  /* dead: stops nothing */
    ht_pill(f, 3, cx - 6, cy - 1, NEUTRAL, 15);
    f->gs->pb->item[3].inTank = TRUE;           /* carried: stops nothing */
}

int run_hints_shot_matches_engine(void) {
    static const BYTE lens[4] = { 2, 5, 9, 14 };
    static const int  offs[2][2] = { { 128, 128 }, { 37, 201 } };
    HtFixture f;
    int       a, l, o, hits = 0, misses = 0;
    int       seen[HINT_STOP_PLANNED + 1];

    memset(seen, 0, sizeof(seen));
    UT_ASSERT(ht_setup(&f) == 0);
    for (o = 0; o < 2; o++) {
        WORLD x = (WORLD) ((f.cx << TANK_SHIFT_MAPSIZE) + offs[o][0]);
        WORLD y = (WORLD) ((f.cy << TANK_SHIFT_MAPSIZE) + offs[o][1]);
        ht_tank_at(&f, x, y);
        for (l = 0; l < 4; l++) {
            for (a = 0; a < 512; a++) {
                TURNTYPE angle = (TURNTYPE) a * 0.5f;
                HintShot hint;
                HtEngine eng;

                ht_shot_scene(&f);
                hintsWalkShot(f.gs, x, y, angle, (float) lens[l] / 2.0f, false,
                              HT_ME, HT_ME, MAX_PILLS, NULL, 0, &hint);
                UT_ASSERT(ht_tank_shot(&f, x, y, angle, lens[l], &eng) == 0);
                UT_ASSERT(hint.stop <= HINT_STOP_PLANNED);
                seen[hint.stop]++;
                UT_ASSERT_MSG((hint.stop != HINT_STOP_RANGE) == eng.hit,
                              "angle %.1f length %d from %d,%d: the hint says "
                              "stop %d, the shell %s",
                              (double) angle, lens[l], offs[o][0], offs[o][1],
                              (int) hint.stop, eng.hit ? "hit" : "ran out");
                if (eng.hit) {
                    hits++;
                    UT_ASSERT_MSG(hint.stopMX == eng.mx && hint.stopMY == eng.my,
                                  "angle %.1f length %d: the hint stops on "
                                  "%d,%d, the shell on %d,%d",
                                  (double) angle, lens[l], hint.stopMX,
                                  hint.stopMY, eng.mx, eng.my);
                } else {
                    misses++;
                    UT_ASSERT_MSG(fabsf(hint.toX * 256.0f - (float) eng.endX) < 0.5f &&
                                  fabsf(hint.toY * 256.0f - (float) eng.endY) < 0.5f,
                                  "angle %.1f length %d: the hint ends at "
                                  "%.1f,%.1f, the shell at %d,%d",
                                  (double) angle, lens[l],
                                  (double) (hint.toX * 256.0f),
                                  (double) (hint.toY * 256.0f), eng.endX,
                                  eng.endY);
                }
            }
        }
    }
    /* Every kind of stop the scene holds came up. */
    UT_ASSERT(hits > 100 && misses > 100);
    UT_ASSERT(seen[HINT_STOP_ENEMY_PILL] > 0);
    UT_ASSERT(seen[HINT_STOP_OWN_PILL] > 0);
    UT_ASSERT(seen[HINT_STOP_WALL] > 0);
    UT_ASSERT(seen[HINT_STOP_TREES] > 0);
    UT_ASSERT(seen[HINT_STOP_PLANNED] == 0);
    serverSimDestroy(f.sim);
    return 0;
}

int run_hints_wall_cover_matches_engine(void) {
    HtFixture f;
    HtEngine  eng;
    WORLD     x, y;
    int       stopped = 0, i;
    int       wx, wy;

    UT_ASSERT(ht_setup(&f) == 0);
    x  = ht_mid(f.cx);
    y  = ht_mid(f.cy);
    wx = f.cx + 3;
    wy = f.cy;
    ht_tank_at(&f, x, y);
    mapSetPos(f.gs, &f.gs->mp, (BYTE) wx, (BYTE) wy, BUILDING, FALSE, TRUE);
    /* East is a quarter turn. */
    for (i = 0; i < 20; i++) {
        UT_ASSERT(ht_tank_shot(&f, x, y, 64.0f, 14, &eng) == 0);
        if (!eng.hit) break;
        UT_ASSERT(eng.mx == wx && eng.my == wy);
        stopped++;
    }
    UT_ASSERT_MSG(stopped == hintsWallCover(f.gs),
                  "the wall stopped %d shells, the hint says %d", stopped,
                  hintsWallCover(f.gs));
    UT_ASSERT(mapGetPos(&f.gs->mp, (BYTE) wx, (BYTE) wy) == RUBBLE);
    serverSimDestroy(f.sim);
    return 0;
}

int run_hints_pill_shots_match_engine(void) {
    HtFixture f;
    BYTE      armour;
    BYTE      reload;
    bool      conn[MAX_TANKS];

    UT_ASSERT(ht_setup(&f) == 0);
    memset(conn, 0, sizeof(conn));
    conn[HT_ME] = true;
    reload = tankReloadTicks(f.gs, f.gs->tanks[HT_ME]);
    UT_ASSERT(reload > 0);
    ht_tank_at(&f, ht_mid(f.cx + 4), ht_mid(f.cy));
    for (armour = 1; armour <= 15; armour++) {
        int  fired = 0, wait = 0, guard;
        int  want = hintsPillShotsBeforeDeath(f.gs, armour, reload);

        ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, armour);
        f.gs->pb->item[0].reload   = f.gs->pb->item[0].speed;
        f.gs->pb->item[0].justSeen = TRUE;
        for (guard = 0; guard < 20000 && f.gs->pb->item[0].armour > 0; guard++) {
            if (wait == 0) {
                pillsDamagePos(f.gs, (BYTE) f.cx, (BYTE) f.cy, TRUE, TRUE, HT_ME,
                               DMG_NO_PILL);
                if (f.gs->pb->item[0].armour == 0) break;
                wait = reload;
            }
            if (wait > 0) wait--;
            pillsUpdate(f.gs, f.gs->tanks, conn, MAX_TANKS);
            while (f.gs->shs != NULL) {
                shells dead = f.gs->shs;
                shellsDeleteItem(&f.gs->shs, &dead);
                fired++;
            }
        }
        UT_ASSERT_MSG(fired == want,
                      "armour %d: the pillbox fired %d shells, the hint says %d",
                      armour, fired, want);
    }
    /* A whole pillbox outlasts one wall, and a pillbox one shot from dead
     * fires nothing more. */
    UT_ASSERT(hintsPillShotsBeforeDeath(f.gs, 15, reload) > hintsWallCover(f.gs));
    UT_ASSERT(hintsPillShotsBeforeDeath(f.gs, 1, reload) == 0);
    serverSimDestroy(f.sim);
    return 0;
}

int run_hints_shot_shows_near_pill(void) {
    HtFixture f;
    HintSelf  self;
    HintSet   set;
    float     edge = (float) HINT_SHOT_SHOW_BRADIANS;
    WORLD     reach;
    int       owner;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    reach = (WORLD) (f.gs->rules.gunsight_max * 128 + HINT_SHOT_SHOW_EXTRA);

    /* No pillbox anywhere: no line, whichever way the gun points. */
    ht_self(&f, &self, ht_mid(f.cx), ht_mid(f.cy));
    hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
    UT_ASSERT(!set.shot.valid);

    /* A pillbox five squares due north, the enemy's and then the player's
     * own: the line is up to the angle either side and gone just past it. */
    for (owner = 0; owner < 2; owner++) {
        ht_pill(&f, 0, f.cx, f.cy - 5, owner == 0 ? NEUTRAL : HT_ME, 15);
        self.angle = 0.0f;
        hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
        UT_ASSERT(set.shot.valid);
        UT_ASSERT(set.shot.stop == (owner == 0 ? HINT_STOP_ENEMY_PILL
                                               : HINT_STOP_OWN_PILL));
        self.angle = edge;
        hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
        UT_ASSERT(set.shot.valid && set.shot.stop == HINT_STOP_RANGE);
        self.angle = edge + 0.5f;
        hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
        UT_ASSERT(!set.shot.valid);
        self.angle = 256.0f - edge;
        hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
        UT_ASSERT(set.shot.valid);
        self.angle = 256.0f - edge - 0.5f;
        hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
        UT_ASSERT(!set.shot.valid);
        self.angle = 128.0f;
        hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
        UT_ASSERT(!set.shot.valid);
    }

    /* Straight at it, at the furthest it counts and one world unit past. */
    ht_pill(&f, 0, f.cx, f.cy - 5, NEUTRAL, 15);
    self.angle = 0.0f;
    self.y = (WORLD) (ht_mid(f.cy - 5) + reach);
    hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
    UT_ASSERT(set.shot.valid && set.shot.stop == HINT_STOP_RANGE);
    self.y = (WORLD) (ht_mid(f.cy - 5) + reach + 1);
    hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
    UT_ASSERT(!set.shot.valid);

    /* A dead pillbox is nothing to aim at. */
    self.y = ht_mid(f.cy);
    f.gs->pb->item[0].armour = 0;
    hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
    UT_ASSERT(!set.shot.valid);
    serverSimDestroy(f.sim);
    return 0;
}

int run_hints_rings(void) {
    HtFixture f;
    HintSelf  self;
    HintSet   set;
    double    amount = 0.0;
    WORLD     range;
    int       i;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    range = (WORLD) f.gs->rules.pill_range;
    ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, 15);
    ht_pill(&f, 1, f.cx + 3, f.cy, HT_ME, 15);
    ht_pill(&f, 2, f.cx - 3, f.cy, NEUTRAL, 0);
    ht_pill(&f, 3, f.cx, f.cy + 3, NEUTRAL, 15);
    f.gs->pb->item[3].inTank = TRUE;

    /* On the edge of the reach, and one world unit past it. */
    for (i = 0; i < 2; i++) {
        WORLD x = (WORLD) (ht_mid(f.cx) + range + i);
        WORLD y = ht_mid(f.cy);
        bool  engine;
        ht_self(&f, &self, x, y);
        hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
        /* One for the pillbox that would shoot the player; none for the
         * player's own, the dead one or the carried one. */
        UT_ASSERT_MSG(set.ringCount == 1, "%d rings", set.ringCount);
        UT_ASSERT(set.rings[0].pill == 0);
        UT_ASSERT(fabsf(set.rings[0].mapX - ((float) f.cx + 0.5f)) < 0.001f);
        UT_ASSERT(fabsf(set.rings[0].mapY - ((float) f.cy + 0.5f)) < 0.001f);
        UT_ASSERT(fabsf(set.rings[0].radius - (float) range / 256.0f) < 0.001f);
        engine = utilIsItemInRange(ht_mid(f.cx), ht_mid(f.cy), x, y, range,
                                   &amount) == TRUE;
        UT_ASSERT(set.rings[0].inside == engine);
        UT_ASSERT(set.rings[0].inside == (i == 0));
    }
    /* An ally's pillbox is the player's side's too. */
    if (f.gs->tanks[1] == NULL) {
        serverSimAddPlayer(f.sim, 1, "Ally", false);
    }
    if (f.gs->tanks[1] != NULL) {
        ht_pill(&f, 2, f.cx - 3, f.cy, 1, 15);
        ht_self(&f, &self, ht_mid(f.cx), ht_mid(f.cy + 4));
        hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
        UT_ASSERT(playersIsAllie(&f.gs->plyrs, 1, HT_ME) != TRUE);
        UT_ASSERT(set.ringCount == 2 && set.rings[1].pill == 2);
        playersAcceptAlliance(f.gs, &f.gs->plyrs, HT_ME, HT_ME, 1, FALSE);
        UT_ASSERT(playersIsAllie(&f.gs->plyrs, 1, HT_ME) == TRUE);
        hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
        UT_ASSERT(set.ringCount == 1 && set.rings[0].pill == 0);
    }
    /* A dead tank has no rings. */
    self.alive = false;
    hintsBuild(f.gs, &self, HINT_PART_ALL, &set);
    UT_ASSERT(set.ringCount == 0 && !set.shot.valid && set.blockerCount == 0);
    serverSimDestroy(f.sim);
    return 0;
}

/* A ring comes up as the tank drives towards the pillbox: none from
 * HINT_RING_FADE_START squares outside its edge, stronger with every step
 * nearer, and whole from HINT_RING_FADE_FULL in. */
int run_hints_rings_fade_with_distance(void) {
    HtFixture f;
    HintSelf  self;
    HintSet   set;
    float     last = 0.0f;
    int       range, start, full, d;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    range = f.gs->rules.pill_range;
    start = range + (int) (HINT_RING_FADE_START * 256.0f);
    full  = range + (int) (HINT_RING_FADE_FULL * 256.0f);
    ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, 15);
    for (d = start + 64; d >= 0; d -= 16) {
        ht_self(&f, &self, (WORLD) (ht_mid(f.cx) + d), ht_mid(f.cy));
        hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
        if (d >= start) {
            UT_ASSERT_MSG(set.ringCount == 0, "a ring %d units away", d);
            continue;
        }
        UT_ASSERT_MSG(set.ringCount == 1, "no ring %d units away", d);
        if (d <= full) {
            UT_ASSERT(set.rings[0].strength == 1.0f);
        } else {
            UT_ASSERT_MSG(set.rings[0].strength > last &&
                              set.rings[0].strength < 1.0f,
                          "strength %f at %d after %f",
                          (double) set.rings[0].strength, d, (double) last);
        }
        last = set.rings[0].strength;
    }
    serverSimDestroy(f.sim);
    return 0;
}

/* The anger worked out from the armour alone against the engine's own pillbox:
 * shot three times, then left to calm down. */
int run_hints_rings_anger(void) {
    HtFixture f;
    HintSelf  self;
    HintSet   set;
    HintHeat  heat;
    float     last = 0.0f;
    uint32_t  tick = 1000;
    int       calm, hits, i;
    pillbox  *pill;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    memset(&heat, 0, sizeof(heat));
    calm = f.gs->rules.pill_attack_ticks;
    ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, 15);
    pill = &f.gs->pb->item[0];
    ht_self(&f, &self, ht_mid(f.cx + 3), ht_mid(f.cy));
    self.heat = &heat;
    hintsHeatUpdate(&heat, f.gs, tick, false);
    hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
    UT_ASSERT(set.ringCount == 1 && set.rings[0].anger == 0.0f);

    for (hits = 0; hits < 3; hits++) {
        pillsDamagePos(f.gs, (BYTE) f.cx, (BYTE) f.cy, TRUE, TRUE, HT_ME,
                       DMG_NO_PILL);
        hintsHeatUpdate(&heat, f.gs, ++tick, false);
        hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
        UT_ASSERT_MSG(heat.speed[0] == pill->speed, "speed %d, engine %d",
                      heat.speed[0], pill->speed);
        UT_ASSERT(set.rings[0].anger > last && set.rings[0].anger <= 1.0f);
        last = set.rings[0].anger;
        pillsUpdate(f.gs, f.gs->tanks, f.sim->playerConnected, 0);
    }
    /* The updates come in uneven steps, as frames do. */
    hintsHeatUpdate(&heat, f.gs, ++tick, false);
    for (i = 1; pill->speed < calm; i++) {
        UT_ASSERT(i < 20000);
        pillsUpdate(f.gs, f.gs->tanks, f.sim->playerConnected, 0);
        tick++;
        if (i % 7 != 0 && i % 45 != 0) continue;
        hintsHeatUpdate(&heat, f.gs, tick, false);
        UT_ASSERT_MSG(heat.speed[0] == pill->speed,
                      "speed %d, engine %d after %d ticks", heat.speed[0],
                      pill->speed, i);
    }
    hintsHeatUpdate(&heat, f.gs, tick, false);
    hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
    UT_ASSERT(set.rings[0].anger == 0.0f);

    /* A new game starts calm, or as loaded when its pillboxes start heated. */
    pill->speed = (BYTE) f.gs->rules.pill_attack_min_ticks;
    hintsHeatUpdate(&heat, f.gs, 5, false);
    UT_ASSERT(heat.speed[0] == calm);
    hintsHeatUpdate(&heat, f.gs, 4, true);
    hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
    UT_ASSERT(set.rings[0].anger == 1.0f);
    serverSimDestroy(f.sim);
    return 0;
}

/* The rings against the client's own map of what is in sight, with the line of
 * sight setting on and off. */
int run_hints_rings_in_sight(void) {
    static OverviewMap om;
    HtFixture          f;
    HintSelf           self;
    HintSet            set;
    OverviewViewInputs in;
    int                dy;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    ht_pill(&f, 0, f.cx + 6, f.cy, NEUTRAL, 15);    /* behind the wall */
    ht_pill(&f, 1, f.cx - 6, f.cy, NEUTRAL, 15);    /* in the open */
    ht_pill(&f, 2, f.cx + 6, f.cy + 1, HT_ME, 15);  /* the player's, behind it */
    ht_pill(&f, 3, f.cx, f.cy < 128 ? f.cy + 40 : f.cy - 40, NEUTRAL,
            15);                                    /* outside the block */
    for (dy = -3; dy <= 3; dy++) {
        mapSetPos(f.gs, &f.gs->mp, (BYTE) (f.cx + 2), (BYTE) (f.cy + dy),
                  BUILDING, FALSE, TRUE);
    }
    ht_self(&f, &self, ht_mid(f.cx), ht_mid(f.cy));
    self.seen = &om;
    overviewViewInputsDefaults(&in);

    /* Line of sight on: only the one in the open. */
    in.lineOfSight = lineOfSightBuildingsAndTrees;
    overviewMapReset(&om);
    overviewMapUpdate(&om, f.gs, HT_ME, &in, true, 0, (BYTE) f.cx, (BYTE) f.cy);
    hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
    UT_ASSERT_MSG(set.ringCount == 1, "%d rings", set.ringCount);
    UT_ASSERT(set.rings[0].pill == 1);

    /* The wall down: all but the player's and the one outside the block. */
    ht_grass(&f);
    overviewMapUpdate(&om, f.gs, HT_ME, &in, true, 0, (BYTE) f.cx, (BYTE) f.cy);
    hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
    UT_ASSERT_MSG(set.ringCount == 2, "%d rings", set.ringCount);

    /* The wall back up with the setting off: a wall hides nothing. */
    for (dy = -3; dy <= 3; dy++) {
        mapSetPos(f.gs, &f.gs->mp, (BYTE) (f.cx + 2), (BYTE) (f.cy + dy),
                  BUILDING, FALSE, TRUE);
    }
    in.lineOfSight = lineOfSightOff;
    overviewMapUpdate(&om, f.gs, HT_ME, &in, true, 0, (BYTE) f.cx, (BYTE) f.cy);
    hintsBuild(f.gs, &self, HINT_PART_RINGS, &set);
    UT_ASSERT_MSG(set.ringCount == 2, "%d rings", set.ringCount);
    serverSimDestroy(f.sim);
    return 0;
}

/* The shot line and the blockers for a pillbox marked in and out of sight. */
int run_hints_shot_and_blocker_in_sight(void) {
    static OverviewMap om;
    HtFixture          f;
    HintSelf           self;
    HintSet            set;
    int                px, py;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    px = f.cx;
    py = f.cy - 5;
    ht_pill(&f, 0, px, py, NEUTRAL, 15);
    ht_self(&f, &self, ht_mid(f.cx), ht_mid(f.cy));   /* the gun points north */
    self.carriedPills = 1;
    self.seen         = &om;

    overviewMapReset(&om);
    hintsBuild(f.gs, &self, HINT_PART_ALL, &set);
    UT_ASSERT(set.ringCount == 0 && !set.shot.valid && set.blockerCount == 0);

    om.flags[px][py] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    hintsBuild(f.gs, &self, HINT_PART_ALL, &set);
    UT_ASSERT(set.ringCount == 1 && set.blockerCount > 0);
    UT_ASSERT(set.shot.valid && set.shot.stop == HINT_STOP_ENEMY_PILL);
    UT_ASSERT(set.shot.stopMX == px && set.shot.stopMY == py);

    /* A second one, in sight and off to the side of the gun, brings the line
     * up; it runs on over the one out of sight. */
    om.flags[px][py] = OVERVIEW_F_HIDDEN;
    ht_pill(&f, 1, px + 1, py - 1, NEUTRAL, 15);
    om.flags[px + 1][py - 1] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
    hintsBuild(f.gs, &self, HINT_PART_SHOT, &set);
    UT_ASSERT(set.shot.valid && set.shot.stop == HINT_STOP_RANGE);
    serverSimDestroy(f.sim);
    return 0;
}

/* Build what a blocker hint asks for, stand the tank on its square, and
 * check with real shells: the pillbox's stop on the cover for as many shots
 * as the cover is good for, and the tank's lands on the pillbox. */
static int ht_check_blocker(HtFixture *f, const HintBlocker *b, BYTE targetSlot) {
    HtEngine eng;
    WORLD    sx = (WORLD) (b->standX * 256.0f), sy = (WORLD) (b->standY * 256.0f);
    TURNTYPE aim;
    BYTE     before;
    int      i, cover = 1;

    UT_ASSERT(abs((int) b->blockMX - (int) b->targetMX) <= 1 &&
              abs((int) b->blockMY - (int) b->targetMY) <= 1);
    UT_ASSERT(!(b->blockMX == b->targetMX && b->blockMY == b->targetMY));
    /* The square to shoot from is at the full reach of the gun. */
    {
        float dx = b->standX - (float) b->targetMX - 0.5f;
        float dy = b->standY - (float) b->targetMY - 0.5f;
        float dist = sqrtf(dx * dx + dy * dy);
        float full = (float) f->gs->rules.gunsight_max / 2.0f;
        UT_ASSERT_MSG(dist >= full - HINT_STAND_RANGE_BAND &&
                      dist <= full + HINT_STAND_RANGE_BAND,
                      "the square to shoot from is %.2f squares from the "
                      "pillbox, not at the gun's full %.1f",
                      (double) dist, (double) full);
    }
    UT_ASSERT((int) b->standX == b->standMX && (int) b->standY == b->standMY);
    if (b->build == HINT_BUILD_PILL) {
        ht_pill(f, 1, b->blockMX, b->blockMY, HT_ME, 15);
    } else if (b->build == HINT_BUILD_WALL || b->build == HINT_BUILD_TWO_WALLS) {
        mapSetPos(f->gs, &f->gs->mp, b->blockMX, b->blockMY, BUILDING, FALSE, TRUE);
        cover = hintsWallCover(f->gs);
    }
    ht_tank_at(f, sx, sy);
    f->gs->tanks[HT_ME]->armour = 40;

    /* The tank's own shot first, while the cover is whole. Trees in the way
     * go down one a shell. */
    aim = shellAngleFromTarget(sx, sy, (WORLD) (b->aimX * 256.0f),
                               (WORLD) (b->aimY * 256.0f));
    for (i = 0; i < 8; i++) {
        HintShot shot;
        hintsWalkShot(f->gs, sx, sy, aim, (float) f->gs->rules.gunsight_max / 2.0f,
                      false, HT_ME, HT_ME, MAX_PILLS, NULL, 0, &shot);
        if (shot.stop != HINT_STOP_TREES) break;
        UT_ASSERT(ht_tank_shot(f, sx, sy, aim, (BYTE) f->gs->rules.gunsight_max,
                               &eng) == 0);
    }
    before = f->gs->pb->item[targetSlot].armour;
    UT_ASSERT(ht_tank_shot(f, sx, sy, aim, (BYTE) f->gs->rules.gunsight_max,
                           &eng) == 0);
    UT_ASSERT_MSG(eng.hit && eng.mx == b->targetMX && eng.my == b->targetMY,
                  "the tank's shot from %d,%d ended on %d,%d (hit %d), not "
                  "the pillbox at %d,%d",
                  b->standMX, b->standMY, eng.mx, eng.my, (int) eng.hit,
                  b->targetMX, b->targetMY);
    UT_ASSERT(f->gs->pb->item[targetSlot].armour == before - 1);
    f->gs->pb->item[targetSlot].armour = before;
    f->gs->pb->item[targetSlot].speed  = (BYTE) f->gs->rules.pill_attack_ticks;

    /* The pillbox's shots: on the cover for as long as it lasts. */
    for (i = 0; i < cover; i++) {
        UT_ASSERT(ht_pill_shot(f, targetSlot, &eng) == 0);
        UT_ASSERT_MSG(eng.hit && eng.mx == b->blockMX && eng.my == b->blockMY,
                      "shot %d from the pillbox ended on %d,%d (hit %d), not "
                      "the cover at %d,%d",
                      i + 1, eng.mx, eng.my, (int) eng.hit, b->blockMX,
                      b->blockMY);
    }
    if (b->build == HINT_BUILD_TWO_WALLS) {
        /* The first wall is rubble now. Built on again, the square stops
         * as many more. */
        UT_ASSERT(mapGetPos(&f->gs->mp, b->blockMX, b->blockMY) == RUBBLE);
        mapSetPos(f->gs, &f->gs->mp, b->blockMX, b->blockMY, BUILDING, FALSE, TRUE);
        for (i = 0; i < cover; i++) {
            UT_ASSERT(ht_pill_shot(f, targetSlot, &eng) == 0);
            UT_ASSERT_MSG(eng.hit && eng.mx == b->blockMX && eng.my == b->blockMY,
                          "shot %d at the second wall ended on %d,%d, not the "
                          "cover at %d,%d",
                          i + 1, eng.mx, eng.my, b->blockMX, b->blockMY);
        }
    }
    UT_ASSERT_MSG(f->gs->tanks[HT_ME]->armour == 40,
                  "the tank was hit behind its cover");
    return 0;
}

/* The tank's places the blocker cases are run from, as offsets in squares
 * from the pillbox. */
static const int ht_from[6][2] = { { 4, 5 }, { -5, 3 }, { 6, 0 }, { 0, -6 },
                                   { -4, -4 }, { 2, 7 } };

int run_hints_blocker_pill(void) {
    int from;

    for (from = 0; from < 6; from++) {
        HtFixture f;
        HintSelf  self;
        HintSet   set;
        int       k;

        UT_ASSERT(ht_setup(&f) == 0);
        memset(&set, 0, sizeof(set));
        ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, 15);
        ht_self(&f, &self, ht_mid(f.cx + ht_from[from][0]),
                ht_mid(f.cy + ht_from[from][1]));
        self.carriedPills = 1;
        hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
        UT_ASSERT_MSG(set.blockerCount >= 1 && set.blockerCount <= HINT_MAX_BLOCKERS,
                      "from %d,%d: %d blockers", ht_from[from][0],
                      ht_from[from][1], set.blockerCount);
        for (k = 0; k < set.blockerCount; k++) {
            const HintBlocker *b = &set.blockers[k];
            /* On the tank's side of the pillbox. */
            int dot = ((int) b->blockMX - f.cx) * ht_from[from][0] +
                      ((int) b->blockMY - f.cy) * ht_from[from][1];
            UT_ASSERT(b->build == HINT_BUILD_PILL);
            UT_ASSERT(b->targetMX == f.cx && b->targetMY == f.cy);
            UT_ASSERT_MSG(dot > 0, "blocker %d,%d is not on the tank's side",
                          b->blockMX, b->blockMY);
        }
        /* The first one, built and shot at for real. */
        UT_ASSERT(ht_check_blocker(&f, &set.blockers[0], 0) == 0);
        serverSimDestroy(f.sim);
    }
    return 0;
}

int run_hints_blocker_walls(void) {
    int from, twoWalls = 0;

    for (from = 0; from < 6; from++) {
        int pass;
        /* A pillbox one wall outlasts, then a whole one. */
        for (pass = 0; pass < 2; pass++) {
            HtFixture f;
            HintSelf  self;
            HintSet   set;
            BYTE      armour = pass == 0 ? 3 : 15;
            int       need;

            UT_ASSERT(ht_setup(&f) == 0);
            memset(&set, 0, sizeof(set));
            ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, armour);
            ht_self(&f, &self, ht_mid(f.cx + ht_from[from][0]),
                    ht_mid(f.cy + ht_from[from][1]));
            self.trees = (BYTE) (2 * f.gs->rules.lgm_cost_building);
            need = hintsPillShotsBeforeDeath(f.gs, armour, self.reloadTicks);
            hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
            UT_ASSERT(set.blockerCount >= 1);
            if (need <= hintsWallCover(f.gs)) {
                UT_ASSERT(set.blockers[0].build == HINT_BUILD_WALL);
            } else {
                UT_ASSERT(set.blockers[0].build == HINT_BUILD_TWO_WALLS);
                twoWalls++;
            }
            UT_ASSERT(ht_check_blocker(&f, &set.blockers[0], 0) == 0);

            /* Trees for one wall only: never two. */
            if (pass == 1) {
                self.trees = (BYTE) f.gs->rules.lgm_cost_building;
                ht_grass(&f);
                ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, armour);
                ht_tank_at(&f, self.x, self.y);
                hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
                UT_ASSERT(set.blockerCount >= 1);
                UT_ASSERT(set.blockers[0].build == HINT_BUILD_WALL);
            }
            serverSimDestroy(f.sim);
        }
    }
    UT_ASSERT_MSG(twoWalls > 0, "no place gave two walls against a whole pillbox");
    return 0;
}

int run_hints_blocker_tight(void) {
    int pass;

    /* The shore with the tree, then with a wall over the square that suits
     * best, so only a point off a square's middle may be left. */
    for (pass = 0; pass < 2; pass++) {
        HtFixture f;
        HintSelf  self;
        HintSet   set;
        int       x, y, k, px, py;

        UT_ASSERT(ht_setup(&f) == 0);
        px = f.cx - 4;
        py = f.cy - 2;
        for (y = -9; y <= 13; y++) {
            for (x = 6; x <= 12; x++) {
                mapSetPos(f.gs, &f.gs->mp, (BYTE) (px + x), (BYTE) (py + y),
                          RIVER, FALSE, TRUE);
            }
        }
        mapSetPos(f.gs, &f.gs->mp, (BYTE) (px + 3), (BYTE) (py + 4), FOREST,
                  FALSE, TRUE);
        if (pass == 1) {
            mapSetPos(f.gs, &f.gs->mp, (BYTE) (px + 4), (BYTE) (py + 6),
                      BUILDING, FALSE, TRUE);
        }
        ht_pill(&f, 0, px, py, NEUTRAL, 15);
        ht_self(&f, &self, (WORLD) (px * 256 + 1275), (WORLD) (py * 256 + 2184));
        self.trees = 4;
        memset(&set, 0, sizeof(set));
        hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
        for (k = 0; k < set.blockerCount; k++) {
            printf("tight %d: build %d,%d stop %.2f,%.2f\n", pass,
                   set.blockers[k].blockMX - px, set.blockers[k].blockMY - py,
                   (double) set.blockers[k].standX - px,
                   (double) set.blockers[k].standY - py);
        }
        UT_ASSERT_MSG(set.blockerCount >= 1, "pass %d: nothing offered", pass);
        UT_ASSERT(ht_check_blocker(&f, &set.blockers[0], 0) == 0);
        serverSimDestroy(f.sim);
    }
    return 0;
}

int run_hints_blocker_none(void) {
    HtFixture f;
    HintSelf  self;
    HintSet   set;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, 15);

    /* Nothing to build with. */
    ht_self(&f, &self, ht_mid(f.cx + 4), ht_mid(f.cy + 5));
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    UT_ASSERT(set.blockerCount >= 1 && set.wallTrees == f.gs->rules.lgm_cost_building);
    UT_ASSERT(set.blockers[0].build == HINT_BUILD_NEED_TREES);

    /* With a pillbox aboard there is one; on a boat there is not. */
    self.carriedPills = 1;
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    UT_ASSERT(set.blockerCount >= 1);
    self.onBoat = true;
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    UT_ASSERT(set.blockerCount == 0);
    self.onBoat = false;

    /* The pillbox out of reach: its range and three squares more. */
    self.x = (WORLD) (ht_mid(f.cx) + f.gs->rules.pill_range +
                      HINT_BLOCKER_REACH_EXTRA + 1);
    self.y = ht_mid(f.cy);
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    UT_ASSERT(set.blockerCount == 0);
    self.x = (WORLD) (ht_mid(f.cx) + f.gs->rules.pill_range +
                      HINT_BLOCKER_REACH_EXTRA);
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    UT_ASSERT(set.blockerCount >= 1);

    /* A second pillbox whose reach covers every square round the first:
     * nothing is offered. The tank is nearer the first, so that is still the
     * one looked at. */
    ht_self(&f, &self, ht_mid(f.cx + 4), ht_mid(f.cy + 5));
    self.carriedPills = 1;
    ht_pill(&f, 1, f.cx - 4, f.cy - 2, NEUTRAL, 15);
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    UT_ASSERT_MSG(set.blockerCount == 0,
                  "%d blockers inside a second pillbox's reach",
                  set.blockerCount);
    serverSimDestroy(f.sim);
    return 0;
}

int run_hints_blocker_standing_cover(void) {
    HtFixture f;
    HintSelf  self;
    HintSet   set;
    HtEngine  eng;
    int       k, found = -1;

    UT_ASSERT(ht_setup(&f) == 0);
    memset(&set, 0, sizeof(set));
    ht_pill(&f, 0, f.cx, f.cy, NEUTRAL, 15);
    /* The player's own pillbox already south of it, and nothing aboard. */
    ht_pill(&f, 1, f.cx, f.cy + 1, HT_ME, 15);
    ht_self(&f, &self, ht_mid(f.cx + 1), ht_mid(f.cy + 6));
    hintsBuild(f.gs, &self, HINT_PART_BLOCKERS, &set);
    for (k = 0; k < set.blockerCount; k++) {
        /* With nothing aboard only standing cover can be offered. */
        UT_ASSERT(set.blockers[k].build == HINT_BUILD_NONE);
        if (set.blockers[k].blockMX == f.cx && set.blockers[k].blockMY == f.cy + 1) {
            found = k;
        }
    }
    UT_ASSERT_MSG(found >= 0, "the pillbox already built was not offered");
    ht_tank_at(&f, ht_mid(set.blockers[found].standMX),
               ht_mid(set.blockers[found].standMY));
    f.gs->tanks[HT_ME]->armour = 40;
    UT_ASSERT(ht_pill_shot(&f, 0, &eng) == 0);
    UT_ASSERT(eng.hit && eng.mx == f.cx && eng.my == f.cy + 1);
    UT_ASSERT(f.gs->tanks[HT_ME]->armour == 40);
    serverSimDestroy(f.sim);
    return 0;
}
