/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Hints
 *Filename:      hints.c
 *Purpose:
 *  The on-screen hints for a new player. See hints.h.
 *********************************************************/

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "hints.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "players.h"
#include "shells.h"
#include "tank.h"
#include "util.h"
#include "client_sim.h"
#include "overview_types.h"
#include "client_sim_internal.h"

#define HINT_WORLD_PER_SQUARE 256.0f


/* How far to each side of the line through the pillbox and the blocker a
 * square to shoot from may lie, as a cosine: 45 degrees. */
#define HINT_STAND_WEDGE_COS 0.70710678f

/* How many bradians each side of the pillbox's middle the gun is swung
 * when looking for the angles that hit it. */
#define HINT_AIM_SWEEP 16

/* How many squares each way from the pillbox are looked at for a square to
 * shoot from; past this, with the classic gun, none is in reach. */
#define HINT_STAND_SPAN 9

/* The most squares to shoot from that are tried for one blocker. */
#define HINT_STAND_TRIES 64

/* How far off the middle of a square the other points tried in it are, in
 * world units, and how many squares further from the tank a square's middle
 * may be and still be offered before one of them: a middle is the easier
 * place to stop on. */
#define HINT_STAND_OFFSET    64
#define HINT_STAND_OFF_COST  2.0f

static WORLD hintSquareMiddle(int m) {
    return (WORLD) ((m << TANK_SHIFT_MAPSIZE) + MAP_SQUARE_MIDDLE);
}

static float hintToSquares(WORLD w) {
    return (float) w / HINT_WORLD_PER_SQUARE;
}

/* Whether pillbox i is one the hints treat as standing on its square: live,
 * on the map, and not known to have left the square the client holds. */
static bool hintPillStands(pillboxes *pb, BYTE i) {
    if (i >= (*pb)->numPills || i >= MAX_PILLS) return false;
    if ((*pb)->active[i] == FALSE) return false;
    if ((*pb)->item[i].armour == 0 || (*pb)->item[i].inTank != FALSE) return false;
    if (pillsGetPosState(pb, i) == PILL_SQUARE_MOVED) return false;
    return true;
}

/* Whether pillbox i would shoot this player: the test pillsUpdate makes. */
static bool hintPillHostile(struct GameSim *gs, BYTE i, BYTE player) {
    BYTE owner = (*gs->pb).item[i].owner;
    if (owner == player) return false;
    return playersIsAllie(&gs->plyrs, owner, player) != TRUE;
}

/* The standing pillbox on a square, MAX_PILLS for none. */
static BYTE hintPillAt(pillboxes *pb, int mx, int my) {
    BYTE i;
    for (i = 0; i < (*pb)->numPills && i < MAX_PILLS; i++) {
        if ((*pb)->item[i].x == mx && (*pb)->item[i].y == my &&
            hintPillStands(pb, i)) {
            return i;
        }
    }
    return MAX_PILLS;
}

static BYTE hintTerrain(struct GameSim *gs, int mx, int my) {
    BYTE pos = mapGetPos(&gs->mp, (BYTE) mx, (BYTE) my);
    if (pos >= MINE_START && pos <= MINE_END) pos -= MINE_SUBTRACT;
    return pos;
}

/* Whether the player can see pillbox i's square now: in a live block, and not
 * hidden by what stops sight. The map sets the bit for exactly those. A NULL
 * seen is everything in sight. */
static bool hintPillInSight(struct GameSim *gs, const OverviewMap *seen, BYTE i) {
    if (seen == NULL) return true;
    return (seen->flags[(*gs->pb).item[i].x][(*gs->pb).item[i].y] &
            OVERVIEW_F_SIGHT) != 0;
}

/* hintsWalkShot, with a pillbox out of the player's sight not stopping the
 * shell, so the end of the line does not give away where one stands. With pastTrees
 * trees do not stop it either: one shell turns a tree to grass, so they are
 * only in the way of the first shots. */
static void hintWalkShotSeen(struct GameSim *gs, WORLD x, WORLD y,
                             TURNTYPE angle, float len, bool onBoat,
                             BYTE shooter, BYTE viewer, BYTE firingPill,
                             const BYTE *planned, int plannedCount,
                             const OverviewMap *seen, bool pastTrees,
                             HintShot *out) {
    int32_t xStep = 0, yStep = 0, xAcc = 0, yAcc = 0;
    WORLD   wx, wy;
    int     ticks, t, i;

    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    if (gs == NULL) return;
    out->valid = true;
    out->fromX = hintToSquares(x);
    out->fromY = hintToSquares(y);
    out->stop  = HINT_STOP_RANGE;

    /* The shell's first place and its life, from the engine's own sums
     * (shellsAddItem), and its step a tick (shellsUpdate). */
    shellSpawnPos(x, y, angle, gs->rules.shell_speed, gs->rules.shell_start_add,
                  &wx, &wy);
    ticks = shellLifeTicks(len, gs->rules.shell_life, gs->rules.shell_start_add);
    if (ticks > 255) ticks = 255; /* a shell's life is held in a byte */
    utilCalcDistanceHP(&xStep, &yStep, angle, gs->rules.shell_speed);

    for (t = 0; t < ticks; t++) {
        int  mx, my;
        BYTE pill;
        bool base;

        shellAdvance1Tick(&wx, &wy, &xAcc, &yAcc, xStep, yStep);
        mx = wx >> TANK_SHIFT_MAPSIZE;
        my = wy >> TANK_SHIFT_MAPSIZE;

        for (i = 0; i < plannedCount; i++) {
            if (planned[i * 2] == mx && planned[i * 2 + 1] == my) {
                out->stop = HINT_STOP_PLANNED;
            }
        }
        /* The engine's order from here: a pillbox, a base, the ground
         * (shellsCalcCollision). */
        pill = hintPillAt(&gs->pb, mx, my);
        if (out->stop == HINT_STOP_RANGE && pill != MAX_PILLS &&
            pill != firingPill && hintPillInSight(gs, seen, pill)) {
            out->stop = hintPillHostile(gs, pill, viewer) ? HINT_STOP_ENEMY_PILL
                                                          : HINT_STOP_OWN_PILL;
        }
        base = basesExistPos(&gs->bs, (BYTE) mx, (BYTE) my) == TRUE;
        if (out->stop == HINT_STOP_RANGE && base) {
            if (onBoat || basesCanHit(gs, (BYTE) mx, (BYTE) my, shooter) == TRUE) {
                BYTE owner = basesGetOwnerPos(&gs->bs, (BYTE) mx, (BYTE) my);
                bool own = owner == viewer ||
                           playersIsAllie(&gs->plyrs, owner, viewer) == TRUE;
                out->stop = own ? HINT_STOP_OWN_BASE : HINT_STOP_ENEMY_BASE;
            }
        }
        if (out->stop == HINT_STOP_RANGE && !base &&
            !(pastTrees && hintTerrain(gs, mx, my) == FOREST) &&
            mapIsPassable(&gs->mp, (BYTE) mx, (BYTE) my, onBoat) == FALSE) {
            switch (hintTerrain(gs, mx, my)) {
                case BUILDING:
                case HALFBUILDING: out->stop = HINT_STOP_WALL;   break;
                case FOREST:       out->stop = HINT_STOP_TREES;  break;
                case BOAT:         out->stop = HINT_STOP_BOAT;   break;
                default:           out->stop = HINT_STOP_GROUND; break;
            }
        }
        if (out->stop != HINT_STOP_RANGE) {
            out->stopMX = (BYTE) mx;
            out->stopMY = (BYTE) my;
            break;
        }
    }
    out->toX = hintToSquares(wx);
    out->toY = hintToSquares(wy);
}

void hintsWalkShot(struct GameSim *gs, WORLD x, WORLD y, TURNTYPE angle,
                   float len, bool onBoat, BYTE shooter, BYTE viewer,
                   BYTE firingPill, const BYTE *planned, int plannedCount,
                   HintShot *out) {
    hintWalkShotSeen(gs, x, y, angle, len, onBoat, shooter, viewer, firingPill,
                     planned, plannedCount, NULL, false, out);
}

int hintsWallCover(const struct GameSim *gs) {
    /* The first shell leaves a damaged wall with building_life left, and
     * each one after takes one off; the shell that takes the last turns it
     * to rubble (buildingAddItem). A life of one is rubble on the first. */
    int life = gs != NULL ? gs->rules.building_life : 0;
    return life <= 1 ? 1 : life + 1;
}

int hintsPillShotsBeforeDeath(const struct GameSim *gs, BYTE armour,
                              BYTE reloadTicks) {
    int speed, minSpeed, divisor, damage, reload, tankWait, shots, left, guard;

    if (gs == NULL || armour == 0) return 0;
    speed    = gs->rules.pill_attack_ticks;
    minSpeed = gs->rules.pill_attack_min_ticks;
    divisor  = gs->rules.pill_angry_divisor;
    damage   = gs->rules.pill_shell_damage;
    if (damage < 1) return 0;   /* a pillbox the rules do not let shells hurt */
    if (divisor < 1) divisor = 1;
    if (speed < 1) speed = 1;
    if (minSpeed < 1) minSpeed = 1;

    /* The pillbox has reloaded and is looking at the tank; the tank fires on
     * the first tick. The pillbox does not calm down between hits that come
     * this close together, so its cooling is left out. */
    reload   = speed;
    tankWait = 0;
    shots    = 0;
    left     = armour;
    for (guard = 0; guard < 20000 && left > 0; guard++) {
        if (tankWait == 0) {
            left -= damage;
            if (left <= 0) break;
            if (speed > minSpeed) {
                speed /= divisor;
                if (speed < minSpeed) speed = minSpeed;
            }
            tankWait = reloadTicks;
        }
        if (tankWait > 0) tankWait--;
        if (reload < speed) reload++;
        if (reload >= speed) {
            shots++;
            reload = 0;
        }
    }
    return shots;
}

/* ------------------------------------------------------------------ */
/* Rings                                                               */
/* ------------------------------------------------------------------ */

/* How strongly to draw a ring whose edge is this many map squares from the
 * tank; the distance is below 0 inside it. */
static float hintRingStrength(float outside) {
    if (outside <= HINT_RING_FADE_FULL) return 1.0f;
    if (outside >= HINT_RING_FADE_START) return 0.0f;
    return (HINT_RING_FADE_START - outside) /
           (HINT_RING_FADE_START - HINT_RING_FADE_FULL);
}

/* How angry a pillbox is, 0 to 1: how far its time between shots has come
 * down from the calm one towards the least the rules allow. */
static float hintAnger(const struct GameSim *gs, const HintHeat *heat, BYTE i) {
    int   calm = gs->rules.pill_attack_ticks;
    int   most = gs->rules.pill_attack_min_ticks;
    float anger;
    if (heat == NULL || !heat->known || calm <= most) return 0.0f;
    anger = (float) (calm - (int) heat->speed[i]) / (float) (calm - most);
    return anger < 0.0f ? 0.0f : anger > 1.0f ? 1.0f : anger;
}

void hintsHeatUpdate(HintHeat *heat, const struct GameSim *gs, uint32_t tick,
                     bool startHeated) {
    int      calm, most, divisor, damage;
    uint32_t elapsed;
    BYTE     i;
    bool     fresh;

    if (heat == NULL) return;
    if (gs == NULL || gs->pb == NULL) {
        memset(heat, 0, sizeof(*heat));
        return;
    }
    calm    = gs->rules.pill_attack_ticks;
    most    = gs->rules.pill_attack_min_ticks;
    divisor = gs->rules.pill_angry_divisor;
    damage  = gs->rules.pill_shell_damage;
    if (divisor < 1) divisor = 1;
    if (damage < 1) damage = 1;
    fresh   = !heat->known || tick < heat->tick;
    elapsed = fresh ? 0 : tick - heat->tick;

    for (i = 0; i < MAX_PILLS; i++) {
        const pillbox *pill  = &(*gs->pb).item[i];
        int            speed = heat->speed[i], cool = heat->coolDown[i], lost;
        uint32_t       left  = elapsed;

        if (i >= (*gs->pb).numPills || pill->inTank != FALSE || fresh ||
            speed == 0) {
            /* One put down from a tank is calm. */
            speed = calm;
            if (fresh && startHeated && pill->speed != 0 && pill->speed < calm) {
                speed = pill->speed < most ? most : pill->speed;
            }
            heat->speed[i]    = (BYTE) speed;
            heat->coolDown[i] =
                (BYTE) (speed < calm ? gs->rules.pill_cooldown_ticks : 0);
            heat->armour[i]   = pill->armour;
            continue;
        }
        /* The engine's own cooling (pillsUpdate), for the time gone by. */
        while (cool > 0 && left >= (uint32_t) cool) {
            left -= (uint32_t) cool;
            speed++;
            cool = speed < calm ? gs->rules.pill_cooldown_ticks : 0;
        }
        if (cool > 0) cool -= (int) left;
        /* The engine's own anger (pillsDamagePos), once for each shell. */
        for (lost = (int) heat->armour[i] - (int) pill->armour; lost > 0;
             lost -= damage) {
            cool = gs->rules.pill_cooldown_ticks;
            if (speed > most) {
                speed /= divisor;
                if (speed < most) speed = most;
            }
        }
        heat->speed[i]    = (BYTE) speed;
        heat->coolDown[i] = (BYTE) cool;
        heat->armour[i]   = pill->armour;
    }
    heat->tick  = tick;
    heat->known = true;
}

static void hintsRings(struct GameSim *gs, const HintSelf *self, HintSet *set) {
    BYTE  i;
    float range = (float) gs->rules.pill_range;

    set->ringCount = 0;
    for (i = 0; i < (*gs->pb).numPills && i < MAX_PILLS; i++) {
        HintRing *r;
        float     dx, dy, dist, strength;
        if (!hintPillStands(&gs->pb, i)) continue;
        /* The player's side's pillboxes do not shoot at the player. */
        if (!hintPillHostile(gs, i, self->player)) continue;
        if (!hintPillInSight(gs, self->seen, i)) continue;
        /* The pillbox's own test: the tank's middle within range of its own
         * (utilIsItemInRange). */
        dx = (float) self->x - (float) hintSquareMiddle((*gs->pb).item[i].x);
        dy = (float) self->y - (float) hintSquareMiddle((*gs->pb).item[i].y);
        dist     = sqrtf(dx * dx + dy * dy);
        strength = hintRingStrength((dist - range) / HINT_WORLD_PER_SQUARE);
        if (strength <= 0.0f) continue;
        r = &set->rings[set->ringCount++];
        r->mapX   = (float) (*gs->pb).item[i].x + 0.5f;
        r->mapY   = (float) (*gs->pb).item[i].y + 0.5f;
        r->radius = range / HINT_WORLD_PER_SQUARE;
        r->pill   = i;
        r->inside = dist <= range;
        r->strength = strength;
        r->anger    = hintAnger(gs, self->heat, i);
    }
}

/* ------------------------------------------------------------------ */
/* Blockers                                                            */
/* ------------------------------------------------------------------ */

/* Whether the middle of a square is inside the reach of a pillbox that would
 * shoot the player, the one in slot except left out. */
static bool hintSquareInOtherRing(struct GameSim *gs, const HintSelf *self,
                                  int mx, int my, BYTE except) {
    BYTE  i;
    float range = (float) gs->rules.pill_range;
    for (i = 0; i < (*gs->pb).numPills && i < MAX_PILLS; i++) {
        float dx, dy;
        if (i == except) continue;
        if (!hintPillStands(&gs->pb, i)) continue;
        if (!hintPillHostile(gs, i, self->player)) continue;
        dx = (float) (mx - (*gs->pb).item[i].x) * HINT_WORLD_PER_SQUARE;
        dy = (float) (my - (*gs->pb).item[i].y) * HINT_WORLD_PER_SQUARE;
        if (sqrtf(dx * dx + dy * dy) <= range) return true;
    }
    return false;
}

static bool hintOnMap(int mx, int my) {
    return mx > 0 && my > 0 && mx < MAP_ARRAY_LAST && my < MAP_ARRAY_LAST;
}

/* Open ground: where the builder can put up a wall or a pillbox (lgm.c), and
 * where a tank can stop. Forest is left out: asking for a wall there cuts the
 * tree instead. A square the client knows is mined is left out too. */
static bool hintOpenGround(struct GameSim *gs, int mx, int my) {
    BYTE pos;
    if (!hintOnMap(mx, my)) return false;
    if (hintPillAt(&gs->pb, mx, my) != MAX_PILLS) return false;
    if (basesExistPos(&gs->bs, (BYTE) mx, (BYTE) my) == TRUE) return false;
    pos = mapGetPos(&gs->mp, (BYTE) mx, (BYTE) my);
    return pos == GRASS || pos == SWAMP || pos == CRATER || pos == ROAD ||
           pos == RUBBLE;
}

/* Cover already standing on a square: a wall, or a pillbox of the player's
 * side. */
static bool hintCoverStands(struct GameSim *gs, const HintSelf *self, int mx,
                            int my) {
    BYTE pill, pos;
    if (!hintOnMap(mx, my)) return false;
    pill = hintPillAt(&gs->pb, mx, my);
    if (pill != MAX_PILLS) return !hintPillHostile(gs, pill, self->player);
    pos = hintTerrain(gs, mx, my);
    return pos == BUILDING || pos == HALFBUILDING;
}

/* The pillbox's shot at a tank standing still at a point, with the planned
 * squares built on: true when it stops on (bx, by). The aim is the engine's
 * own for a tank that is not moving (pillsTargetTank). */
static bool hintPillShotStopsOn(struct GameSim *gs, const HintSelf *self,
                                BYTE target, WORLD tx, WORLD ty, int bx, int by,
                                const BYTE *planned, int plannedCount) {
    HintShot shot;
    WORLD    px = hintSquareMiddle((*gs->pb).item[target].x);
    WORLD    py = hintSquareMiddle((*gs->pb).item[target].y);
    TURNTYPE dir = pillsTargetTank(gs, &gs->mp, &gs->pb, &gs->bs, px, py, tx,
                                   ty, 0, 0, FALSE, 0, FALSE);
    hintsWalkShot(gs, px, py, dir, gs->rules.pill_fire_length, false, NEUTRAL,
                  self->player, target, planned, plannedCount, &shot);
    return shot.stop != HINT_STOP_RANGE && shot.stopMX == bx && shot.stopMY == by;
}

/* The gun angles from a point that land a shell on the target
 * pillbox with the planned squares built on. True when a run of them at
 * least HINT_AIM_RUN_MIN bradians wide does; aim is the middle of the widest
 * run. The shell is given the longest gunsight, and trees do not stop it. */
static bool hintTankCanHit(struct GameSim *gs, const HintSelf *self, BYTE target,
                           WORLD tx, WORLD ty, const BYTE *planned,
                           int plannedCount, TURNTYPE *aim) {
    WORLD    px = hintSquareMiddle((*gs->pb).item[target].x);
    WORLD    py = hintSquareMiddle((*gs->pb).item[target].y);
    TURNTYPE mid = shellAngleFromTarget(tx, ty, px, py);
    float    len = (float) gs->rules.gunsight_max / 2.0f;
    int      d, run = 0, best = 0, bestEnd = 0;

    for (d = -HINT_AIM_SWEEP; d <= HINT_AIM_SWEEP; d++) {
        HintShot shot;
        TURNTYPE a = (TURNTYPE) fmodf(mid + (float) d + 256.0f, 256.0f);
        hintWalkShotSeen(gs, tx, ty, a, len, false, self->player, self->player,
                         MAX_PILLS, planned, plannedCount, NULL, true, &shot);
        if (shot.stop == HINT_STOP_ENEMY_PILL &&
            shot.stopMX == (*gs->pb).item[target].x &&
            shot.stopMY == (*gs->pb).item[target].y) {
            run++;
            if (run > best) {
                best    = run;
                bestEnd = d;
            }
        } else {
            run = 0;
        }
    }
    if (best < HINT_AIM_RUN_MIN) return false;
    if (aim != NULL) {
        float off = (float) bestEnd - (float) (best - 1) * 0.5f;
        *aim = (TURNTYPE) fmodf(mid + off + 256.0f, 256.0f);
    }
    return true;
}

typedef struct HintStand {
    WORLD x, y;
    float cost;   /* squares from the tank, and more off a middle */
} HintStand;

static int hintStandCmp(const void *a, const void *b) {
    const HintStand *sa = (const HintStand *) a;
    const HintStand *sb = (const HintStand *) b;
    if (sa->cost < sb->cost) return -1;
    if (sa->cost > sb->cost) return 1;
    /* A fixed order for squares equally near, so the hint does not flicker. */
    if (sa->y != sb->y) return (int) sa->y - (int) sb->y;
    return (int) sa->x - (int) sb->x;
}

/* Whether a tank can sit off the middle of a square towards (ox, oy) without
 * something solid in the squares on that side. */
static bool hintRoomBeside(struct GameSim *gs, int mx, int my, int ox, int oy) {
    int side[3][2] = { { mx + ox, my }, { mx, my + oy }, { mx + ox, my + oy } };
    int i;
    for (i = 0; i < 3; i++) {
        if (!hintOnMap(side[i][0], side[i][1])) return false;
        if (hintPillAt(&gs->pb, side[i][0], side[i][1]) != MAX_PILLS) return false;
        if (mapIsPassable(&gs->mp, (BYTE) side[i][0], (BYTE) side[i][1],
                          FALSE) == FALSE) {
            return false;
        }
    }
    return true;
}

/* A point to stop on and shoot from for one blocker square: the nearest to
 * the tank, a square's middle for choice, among the open squares behind the blocker at the full reach of
 * the gun, where the pillbox's shot stops on the blocker and the tank's
 * still reaches the pillbox. */
static bool hintFindStand(struct GameSim *gs, const HintSelf *self, BYTE target,
                          int bx, int by, const BYTE *planned, int plannedCount,
                          WORLD *outX, WORLD *outY, TURNTYPE *aim) {
    /* The middle of a square, and four points round it. */
    static const int at[5][2] = { { 0, 0 }, { -1, -1 }, { 1, -1 }, { -1, 1 },
                                  { 1, 1 } };
    HintStand cand[(2 * HINT_STAND_SPAN + 1) * (2 * HINT_STAND_SPAN + 1) * 5];
    int       count = 0, i, k, dx, dy;
    int       pmx = (*gs->pb).item[target].x;
    int       pmy = (*gs->pb).item[target].y;
    float     ux = (float) (bx - pmx), uy = (float) (by - pmy);
    float     ulen = sqrtf(ux * ux + uy * uy);
    float     full = (float) gs->rules.gunsight_max / 2.0f;

    if (ulen <= 0.0f) return false;
    ux /= ulen;
    uy /= ulen;
    for (dy = -HINT_STAND_SPAN; dy <= HINT_STAND_SPAN; dy++) {
        for (dx = -HINT_STAND_SPAN; dx <= HINT_STAND_SPAN; dx++) {
            float dist = sqrtf((float) (dx * dx + dy * dy));
            int   sx = pmx + dx, sy = pmy + dy;
            /* Only at the full reach of the gun: never nearer. */
            if (dist < full - HINT_STAND_RANGE_BAND ||
                dist > full + HINT_STAND_RANGE_BAND) {
                continue;
            }
            if (((float) dx * ux + (float) dy * uy) / dist < HINT_STAND_WEDGE_COS) {
                continue;
            }
            if (sx == bx && sy == by) continue;
            if (!hintOpenGround(gs, sx, sy)) continue;
            if (hintSquareInOtherRing(gs, self, sx, sy, target)) continue;
            for (k = 0; k < 5; k++) {
                WORLD x = (WORLD) (hintSquareMiddle(sx) + at[k][0] * HINT_STAND_OFFSET);
                WORLD y = (WORLD) (hintSquareMiddle(sy) + at[k][1] * HINT_STAND_OFFSET);
                float tx = hintToSquares(x) - hintToSquares(self->x);
                float ty = hintToSquares(y) - hintToSquares(self->y);
                if (k > 0) {
                    float px = hintToSquares(x) - (float) pmx - 0.5f;
                    float py = hintToSquares(y) - (float) pmy - 0.5f;
                    float reach = sqrtf(px * px + py * py);
                    if (reach < full - HINT_STAND_RANGE_BAND ||
                        reach > full + HINT_STAND_RANGE_BAND) {
                        continue;
                    }
                    if (!hintRoomBeside(gs, sx, sy, at[k][0], at[k][1])) continue;
                }
                cand[count].x    = x;
                cand[count].y    = y;
                cand[count].cost = sqrtf(tx * tx + ty * ty) +
                                   (k > 0 ? HINT_STAND_OFF_COST : 0.0f);
                count++;
            }
        }
    }
    qsort(cand, (size_t) count, sizeof(cand[0]), hintStandCmp);
    /* The pillbox's shot is one walk and settles most of them; the sweep of
     * the gun is the costly test, and only so many of those are made. */
    for (i = 0, k = 0; i < count && k < HINT_STAND_TRIES; i++) {
        if (!hintPillShotStopsOn(gs, self, target, cand[i].x, cand[i].y, bx,
                                 by, planned, plannedCount)) {
            continue;
        }
        k++;
        if (!hintTankCanHit(gs, self, target, cand[i].x, cand[i].y, planned,
                            plannedCount, aim)) {
            continue;
        }
        *outX = cand[i].x;
        *outY = cand[i].y;
        return true;
    }
    return false;
}

static void hintsBlockers(struct GameSim *gs, const HintSelf *self, HintSet *set) {
    /* The squares round a pillbox, by offset. */
    static const int ring[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 },
                                    { 0, 1 },  { -1, 1 }, { -1, 0 }, { -1, -1 } };
    BYTE  i, target = MAX_PILLS;
    float bestDist = 0.0f;
    float reach = (float) gs->rules.pill_range + (float) HINT_BLOCKER_REACH_EXTRA;
    bool  hasPill, hasWall, hasTwoWalls;
    int   order[8], n, k, pmx, pmy, pass;
    float score[8];
    float tdx, tdy, tlen;

    set->blockerCount = 0;
    set->wallTrees    = gs->rules.lgm_cost_building;
    /* A boat's shell stops on the shore, so there is nothing to line up. */
    if (self->onBoat) return;

    /* The nearest pillbox in sight that would shoot the player, if it is
     * within reach. */
    for (i = 0; i < (*gs->pb).numPills && i < MAX_PILLS; i++) {
        float dx, dy, dist;
        if (!hintPillStands(&gs->pb, i)) continue;
        if (!hintPillHostile(gs, i, self->player)) continue;
        if (!hintPillInSight(gs, self->seen, i)) continue;
        dx = (float) self->x - (float) hintSquareMiddle((*gs->pb).item[i].x);
        dy = (float) self->y - (float) hintSquareMiddle((*gs->pb).item[i].y);
        dist = sqrtf(dx * dx + dy * dy);
        if (dist > reach) continue;
        if (target == MAX_PILLS || dist < bestDist) {
            target   = i;
            bestDist = dist;
        }
    }
    if (target == MAX_PILLS) return;
    pmx = (*gs->pb).item[target].x;
    pmy = (*gs->pb).item[target].y;

    hasPill     = self->carriedPills > 0;
    hasWall     = (int) self->trees >= gs->rules.lgm_cost_building;
    hasTwoWalls = (int) self->trees >= 2 * gs->rules.lgm_cost_building;

    /* The squares round the pillbox, the ones on the tank's side first. */
    tdx  = (float) self->x - (float) hintSquareMiddle(pmx);
    tdy  = (float) self->y - (float) hintSquareMiddle(pmy);
    tlen = sqrtf(tdx * tdx + tdy * tdy);
    if (tlen <= 0.0f) return;
    for (k = 0; k < 8; k++) {
        float len = sqrtf((float) (ring[k][0] * ring[k][0] + ring[k][1] * ring[k][1]));
        score[k] = ((float) ring[k][0] * tdx + (float) ring[k][1] * tdy) / (len * tlen);
        order[k] = k;
    }
    for (n = 1; n < 8; n++) {
        int   o = order[n], j = n - 1;
        while (j >= 0 && score[order[j]] < score[o]) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = o;
    }

    /* The three nearest the tank's side are looked at; two are offered. With
     * nothing to build with, cover already standing is looked for first, and
     * only when there is none is a wall shown that the tank has not the trees
     * for. */
    for (pass = 0; pass < 2; pass++) {
        if (pass == 1 && (hasPill || hasWall || set->blockerCount > 0)) break;
        for (n = 0; n < 3 && set->blockerCount < HINT_MAX_BLOCKERS; n++) {
            HintBlocker *b = &set->blockers[set->blockerCount];
            int          bx = pmx + ring[order[n]][0];
            int          by = pmy + ring[order[n]][1];
            BYTE         planned[2] = { 0, 0 };
            int          plannedCount = 0;
            WORLD        sx = 0, sy = 0;
            TURNTYPE     aim = 0;
            bool         standing = hintCoverStands(gs, self, bx, by);

            memset(b, 0, sizeof(*b));
            if (!standing) {
                if (!hasPill && !hasWall && pass == 0) continue;
                if (!hintOpenGround(gs, bx, by)) continue;
                if (hintSquareInOtherRing(gs, self, bx, by, target)) continue;
                /* The tank's own square cannot be built on. */
                if (bx == (self->x >> TANK_SHIFT_MAPSIZE) &&
                    by == (self->y >> TANK_SHIFT_MAPSIZE)) {
                    continue;
                }
                planned[0]   = (BYTE) bx;
                planned[1]   = (BYTE) by;
                plannedCount = 1;
            }
            if (!hintFindStand(gs, self, target, bx, by, planned, plannedCount, &sx,
                               &sy, &aim)) {
                continue;
            }
            b->targetMX = (BYTE) pmx;
            b->targetMY = (BYTE) pmy;
            b->blockMX  = (BYTE) bx;
            b->blockMY  = (BYTE) by;
            b->standMX  = (BYTE) (sx >> TANK_SHIFT_MAPSIZE);
            b->standMY  = (BYTE) (sy >> TANK_SHIFT_MAPSIZE);
            b->standX   = hintToSquares(sx);
            b->standY   = hintToSquares(sy);
            if (standing) {
                b->build = HINT_BUILD_NONE;
            } else if (hasPill) {
                b->build = HINT_BUILD_PILL;
            } else if (!hasWall) {
                b->build = HINT_BUILD_NEED_TREES;
            } else {
                /* A wall takes hintsWallCover shells and is then rubble. When
                 * the pillbox gets more than that off before it dies, and there
                 * are the trees for it, the hint asks for two: the same square
                 * built on again once the first is down. A second wall further
                 * along the pillbox's line was tried and dropped: it also stands
                 * in the tank's own line to the pillbox. */
                int need = hintsPillShotsBeforeDeath(gs, (*gs->pb).item[target].armour,
                                                     self->reloadTicks);
                b->build = (need > hintsWallCover(gs) && hasTwoWalls)
                               ? HINT_BUILD_TWO_WALLS
                               : HINT_BUILD_WALL;
            }
            /* Where on the pillbox the aimed shot lands, for the view's line. */
            {
                HintShot shot;
                hintWalkShotSeen(gs, sx, sy, aim,
                                 (float) gs->rules.gunsight_max / 2.0f, false,
                                 self->player, self->player, MAX_PILLS, planned,
                                 plannedCount, NULL, true, &shot);
                b->aimX = shot.toX;
                b->aimY = shot.toY;
            }
            set->blockerCount++;
        }
    }
}

/* ------------------------------------------------------------------ */

/* Whether the gun points near a pillbox a shell could reach: the test for
 * drawing the shot line at all. Every standing pillbox in sight counts,
 * whoever's. */
static bool hintGunNearPill(struct GameSim *gs, const HintSelf *self) {
    BYTE  i;
    float reach = (float) gs->rules.gunsight_max / 2.0f * HINT_WORLD_PER_SQUARE +
                  (float) HINT_SHOT_SHOW_EXTRA;
    for (i = 0; i < (*gs->pb).numPills && i < MAX_PILLS; i++) {
        WORLD px, py;
        float dx, dy, off;
        if (!hintPillStands(&gs->pb, i)) continue;
        if (!hintPillInSight(gs, self->seen, i)) continue;
        px = hintSquareMiddle((*gs->pb).item[i].x);
        py = hintSquareMiddle((*gs->pb).item[i].y);
        dx = (float) px - (float) self->x;
        dy = (float) py - (float) self->y;
        if (sqrtf(dx * dx + dy * dy) > reach) continue;
        if (px == self->x && py == self->y) return true;
        off = fabsf(fmodf((float) shellAngleFromTarget(self->x, self->y, px, py) -
                          (float) self->angle + 384.0f, 256.0f) - 128.0f);
        if (off <= (float) HINT_SHOT_SHOW_BRADIANS) return true;
    }
    return false;
}

void hintsBuild(struct GameSim *gs, const HintSelf *self, unsigned parts,
                HintSet *set) {
    if (set == NULL) return;
    if (gs == NULL || self == NULL || !self->alive) {
        if (parts & HINT_PART_RINGS) set->ringCount = 0;
        if (parts & HINT_PART_SHOT) memset(&set->shot, 0, sizeof(set->shot));
        if (parts & HINT_PART_BLOCKERS) set->blockerCount = 0;
        return;
    }
    if (parts & HINT_PART_RINGS) hintsRings(gs, self, set);
    if (parts & HINT_PART_SHOT) {
        if (hintGunNearPill(gs, self)) {
            hintWalkShotSeen(gs, self->x, self->y, self->angle,
                             (float) self->sightLen / 2.0f, self->onBoat,
                             self->player, self->player, MAX_PILLS, NULL, 0,
                             self->seen, false, &set->shot);
        } else {
            memset(&set->shot, 0, sizeof(set->shot));
        }
    }
    if (parts & HINT_PART_BLOCKERS) hintsBlockers(gs, self, set);
}

bool clientHintsBuild(struct ClientSim *cs, unsigned parts, HintHeat *heat,
                      HintSet *set) {
    HintSelf        self;
    struct GameSim *gs;
    tank           *tnk;
    float           angle = 0.0f;

    if (set == NULL) return false;
    memset(&self, 0, sizeof(self));
    gs = cs != NULL ? clientSimGetGameSim(cs) : NULL;
    hintsHeatUpdate(heat, gs, gs != NULL ? clientSimGetLastServerTick(cs) : 0,
                    gs != NULL && (clientSimIsLobbyPillsStartHeated(cs) ||
                                   gs->rules.pill_start_from_map != 0));
    if (gs == NULL || clientSimGetMyPlayerNum(cs) >= MAX_TANKS ||
        MY_TANK(cs) == NULL || tankIsDestroyed(&MY_TANK(cs))) {
        hintsBuild(NULL, NULL, parts, set);
        return false;
    }
    tnk = &MY_TANK(cs);
    /* Where the screen draws the tank and its gun, which is what the
     * gunsight is worked out from too (clientRenderFrame). */
    clientSimGetRenderedTankPos(cs, &self.x, &self.y, &angle);
    self.alive        = true;
    self.angle        = (TURNTYPE) angle;
    self.sightLen     = tankGetGunsightLength(tnk);
    self.onBoat       = tankIsOnBoat(tnk) == TRUE;
    self.player       = clientSimGetMyPlayerNum(cs);
    /* The pillbox table is what the server keeps a client's carried
     * pillboxes in: one in a tank is owned by the player carrying it. The
     * tank's own list is filled only by this client's builder. */
    {
        BYTE i, carried = 0;
        for (i = 0; i < (*gs->pb).numPills && i < MAX_PILLS; i++) {
            if ((*gs->pb).active[i] != FALSE && (*gs->pb).item[i].inTank != FALSE &&
                (*gs->pb).item[i].owner == self.player) {
                carried++;
            }
        }
        self.carriedPills = carried;
    }
    self.trees        = tankGetTrees(tnk);
    self.reloadTicks  = tankReloadTicks(gs, *tnk);
    self.seen         = clientSimGetOverviewMap(cs);
    self.heat         = heat;
    hintsBuild(gs, &self, parts, set);
    return true;
}
