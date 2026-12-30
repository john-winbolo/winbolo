/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The brain's one-pass dodge run (brain_worldsim.c brainWorldSimDodge)
 * against the engine (test_wsim_dodge.c).
 *
 * While our builder is out, GoalHunter's dodge (C.BUILDER_OUT_DODGE) runs
 * our tank, our builder, the pills and every shell one tick at a time in
 * the engine's order, from the live rules, and stops on the first blast
 * that kills him. Each case here sets one scene up in the engine and runs
 * it a tick at a time in server_sim_tick.c's order (tankUpdate, lgmUpdate,
 * pillsUpdate, shellsUpdate), and gives the brain run the same scene as the
 * brain sees it. The tank's place on every tick, the armour it loses and
 * the tick the builder dies on must be the same.
 *
 * Every case runs under three rule sets: the classic rules and two sets
 * that change the physics (WinBolo push and Mac push, faster and slower
 * shells, other speeds, ranges, blast shapes and tolerances).
 *
 *   run_wsim_dodge_still       - a still tank, a shell in the air hits it
 *   run_wsim_dodge_moving      - a tank driving east, accelerate held, a
 *       shell head on
 *   run_wsim_dodge_two_hits    - two shells: the second hit replaces the
 *       first push
 *   run_wsim_dodge_pill        - a pill fires at a still tank on its
 *       reload schedule; every shot hits
 *   run_wsim_dodge_pill_moving - a pill leads a tank driving north
 *   run_wsim_dodge_blast       - a pill's shot hits the tank and the blast
 *       kills the builder standing beside it
 *   run_wsim_dodge_blast_back  - the builder walks back to a driving tank
 *       under pill fire and a blast kills him on the way
 *   run_wsim_dodge_expiry      - a shell ends its life beside the builder
 *   run_wsim_dodge_margin      - a shell ends on open ground just out of
 *       reach of him: a kill only with margin_wu (GoalHunter
 *       C.BUILDER_OUT_DODGE_MARGIN), and the pick then keeps the plan
 *   run_wsim_dodge_stuck_bless - the builder walks home from the wall he
 *       just built (the engine blesses his job square; the brain run has
 *       no record of it and blesses the speed-0 square under him,
 *       GoalHunter C.BUILDER_SIM_STUCK_BLESS); off, he stays on the wall
 *   run_wsim_dodge_pick_clean  - the whole pick (brainWorldSimDodgePick):
 *       a shell will hit the tank rolling north and its blast kills the
 *       builder beside it. The plan (no path: brake) dies; accelerating
 *       (straight) takes the tank off the shell's line and is picked, rule
 *       clean. The
 *       engine then runs both: the plan's input kills him, the picked one
 *       does not (GoalHunter C.BUILDER_OUT_DODGE; the knob off is the Lua
 *       test test_builder_out_dodge.lua: no dodge run, no held keys)
 *   run_wsim_dodge_choose      - the pick from runs made (no engine): with
 *       no clean input, plan_fallback keeps the plan unless an input dies
 *       strictly later (GoalHunter C.BUILDER_OUT_DODGE_PLAN_FALLBACK)
 *
 * Turning is not compared: the first tick of a turn crosses a gunsight
 * pixel (tank.c tankVisibleTurn), and the brain does not see the gunsight.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "game_sim.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "mines.h"
#include "tank.h"
#include "lgm.h"
#include "shells.h"
#include "util.h"
#include "brain.h"
#include "brain_data.h"
#include "brain_worldsim.h"
#include "test_harness.h"

#define WD_TICKS  80
#define WD_HALF   14   /* the grass arena: this many squares each side */
#define WD_SQ     256
#define WD_BIG_WAIT 250 /* a builder at his stand for the whole run */

/* ---- The rule sets ---------------------------------------------------- */

typedef void (*WdRulesFn)(SimRules *r);

static void wd_rules_classic(SimRules *r) { (void) r; }

/* WinBolo push, faster shells, faster tank, a smaller hit circle, the
 * square blast shape. */
static void wd_rules_mod_a(SimRules *r) {
  r->shell_speed = 40;
  r->shell_damage = 8;
  r->shell_start_add = 4;
  r->shell_life = 10;
  r->pill_fire_length = 7.0f;
  r->tank_hit_radius = 96;
  r->tank_slide_mac = 0;
  r->tank_slide_step = 48;
  r->tank_bump_decay_shift = 3;
  r->speed_grass = 20;
  r->tank_accel_rate = 0.5f;
  r->tank_brake_rate = 0.5f;
  r->man_speed_grass = 12;
  r->pill_range = 1792;
  r->lgm_blast_shape = 1;
  r->lgm_return_tolerance = 24;
}

/* Mac push (the armour bonus and the slide retention), Mac collision,
 * Mac pill aim, slower shells, a slower tank, the open blast shape. */
static void wd_rules_mod_b(SimRules *r) {
  r->shell_speed = 24;
  r->shell_damage = 3;
  r->shell_start_add = 6;
  r->pill_fire_length = 9.0f;
  r->tank_slide_mac = 1;
  r->tank_slide_step = 20;
  r->tank_slide_armour_bonus = 16;
  r->tank_bump_decay_shift = 1;
  r->tank_collision_mac = 1;
  r->speed_grass = 10;
  r->tank_accel_rate = 0.125f;
  r->man_speed_grass = 20;
  r->pill_range = 2560;
  r->pill_aim_mac = 1;
  r->lgm_blast_shape = 0;
}

static const struct { const char *name; WdRulesFn fn; } WD_SETS[] = {
  { "classic", wd_rules_classic },
  { "mod_a",   wd_rules_mod_a },
  { "mod_b",   wd_rules_mod_b },
};
#define WD_NSETS ((int) (sizeof(WD_SETS) / sizeof(WD_SETS[0])))

/* ---- One scene -------------------------------------------------------- */

typedef struct {
  int dx, dy;          /* from the tank's centre, world units */
  TURNTYPE angle;
  float len;           /* shellsAddItem's len */
} WdShot;

typedef struct {
  const char *name;
  int tank_dx, tank_dy;  /* squares from the arena centre */
  TURNTYPE dir;
  int speed;
  tankButton tb;
  int accel;
  int n_shots;
  WdShot shots[2];
  int pill;              /* a pill, squares from the tank */
  int pill_dx, pill_dy;
  int pill_speed, pill_reload;
  int man_dx, man_dy;    /* the builder, world units from the tank */
  int man_back;          /* walking home (else standing at his stand) */
  int want_dead;         /* 1 he dies, 0 he lives, -1 either */
  int want_hits;         /* the tank is hit (some armour lost) */
  int man_wall;          /* a building under the builder, his job square
                          * (blessed in the engine); his track is compared */
  int stuck_bless;       /* WSimDodgeIn.stuck_bless */
  int plan;              /* the run is the plan (no path: it brakes) */
  int pick;              /* run brainWorldSimDodgePick first: the plan
                          * dies and the clean pick is this candidate
                          * (1 straight, 2 left, 3 right, 4 brake) */
} WdCase;

/* GoalHunter's candidates (danger.lua BOD_CAND_KEYS), the plan first. */
static const WSimDodgeCand WD_CANDS[5] = {
  { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 1 }, { 0, 1, 1 }, { 0, 0, -1 }
};

static BYTE wd_map[256 * 256];

static bool wd_free(GameSim *gs, int x, int y) {
  return !basesExistPos(&gs->bs, (BYTE) x, (BYTE) y) &&
         !pillsExistPos(&gs->pb, (BYTE) x, (BYTE) y) &&
         !minesExistPos(&gs->mns, &gs->mp, (BYTE) x, (BYTE) y);
}

static bool wd_find(GameSim *gs, int *ox, int *oy) {
  int x, y, dx, dy;
  for (y = 40; y <= 216; y += 4) {
    for (x = 40; x <= 216; x += 4) {
      bool ok = true;
      for (dy = -WD_HALF - 2; ok && dy <= WD_HALF + 2; dy++) {
        for (dx = -WD_HALF - 2; ok && dx <= WD_HALF + 2; dx++) {
          if (!wd_free(gs, x + dx, y + dy)) ok = false;
        }
      }
      if (ok) { *ox = x; *oy = y; return true; }
    }
  }
  return false;
}

/* The brain's map nibble for an engine terrain. */
static BYTE wd_nibble(BYTE t) {
  if (t >= MINE_START && t <= MINE_END) t = (BYTE) (t - MINE_SUBTRACT);
  if (t <= BOAT) return t;
  return 10;
}

static int wd_case(const WdCase *k, int set) {
  ServerSim *ss = ut_make_running_sim("P0");
  GameSim *gs;
  BrainWorldSim *ws;
  BrainRules br;
  WSimDodgeIn *in;
  WSimDodgeCand cand;
  WSimDodgeOut out;
  tank tanksArray[1];
  lgm *lgmPtrs[1];
  bool conn[MAX_TANKS];
  int ox, oy, x, y, i, t, eng_dead = -1, n;
  WORLD tx0, ty0;
  int32_t ex[WD_TICKS], ey[WD_TICKS], cx[WD_TICKS], cy[WD_TICKS];
  int32_t emx[WD_TICKS], emy[WD_TICKS], bmx[WD_TICKS], bmy[WD_TICKS];
  int eng_home = -1;
  BYTE arm0, arm1, s1, m1, t1;
  pillboxes pb;
  const char *sn = WD_SETS[set].name;

  UT_ASSERT_MSG(ss != NULL, "ut_make_running_sim returned NULL");
  gs = serverSimGetGameSim(ss);
  UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->lgmen[0] != NULL, "no slot-0 tank or builder");
  WD_SETS[set].fn(&gs->rules);
  UT_ASSERT_MSG(wd_find(gs, &ox, &oy), "no clear arena on the test map");
  for (y = -WD_HALF; y <= WD_HALF; y++) {
    for (x = -WD_HALF; x <= WD_HALF; x++) {
      mapSetPos(gs, &gs->mp, (BYTE) (ox + x), (BYTE) (oy + y), GRASS, FALSE, FALSE);
    }
  }
  pb = gs->pb;
  for (i = 0; i < pb->numPills; i++) pb->active[i] = 0;

  /* Our tank. */
  tx0 = (WORLD) (((ox + k->tank_dx) << 8) + 128);
  ty0 = (WORLD) (((oy + k->tank_dy) << 8) + 128);
  tankSetWorld(gs, &gs->tanks[0], tx0, ty0, k->dir, FALSE);
  tankSetDestroyed(&gs->tanks[0], FALSE);
  tankSetArmour(&gs->tanks[0], (BYTE) gs->rules.tank_full_armour);
  tankSetDeathWait(&gs->tanks[0], 0);
  tankSetOnBoat(&gs->tanks[0], FALSE);
  tankSetSpeed(&gs->tanks[0], k->speed);
  tankClearResidualSpeed(&gs->tanks[0]);
  gs->inStartFind = FALSE;

  /* The pill. */
  if (k->pill) {
    pb->item[0].x = (BYTE) (ox + k->tank_dx + k->pill_dx);
    pb->item[0].y = (BYTE) (oy + k->tank_dy + k->pill_dy);
    pb->item[0].armour = (BYTE) gs->rules.pill_max_armour;
    pb->item[0].inTank = FALSE;
    pb->item[0].owner = NEUTRAL;
    pb->item[0].speed = (BYTE) k->pill_speed;
    pb->item[0].reload = (BYTE) k->pill_reload;
    pb->item[0].coolDown = 0;
    pb->item[0].justSeen = TRUE;
    pb->active[0] = 1;
  }

  /* Our builder, out. */
  {
    lgm *man = &gs->lgmen[0];
    (*man)->isDead = FALSE;
    (*man)->inTank = FALSE;
    (*man)->onTop = FALSE;
    (*man)->x = (WORLD) (tx0 + k->man_dx);
    (*man)->y = (WORLD) (ty0 + k->man_dy);
    (*man)->blessX = 0;
    (*man)->blessY = 0;
    if (k->man_wall) {
      BYTE wmx = (BYTE) ((*man)->x >> 8), wmy = (BYTE) ((*man)->y >> 8);
      mapSetPos(gs, &gs->mp, wmx, wmy, BUILDING, FALSE, FALSE);
      (*man)->blessX = wmx;
      (*man)->blessY = wmy;
    }
    if (k->man_back) {
      (*man)->state = LGM_STATE_RETURN;
      (*man)->waitTime = 0;
    } else {
      (*man)->state = LGM_STATE_GOING;
      (*man)->waitTime = WD_BIG_WAIT;
    }
  }

  /* The shells in the air. */
  for (i = 0; i < k->n_shots; i++) {
    shellsAddItem(gs, &gs->shs, (WORLD) (tx0 + k->shots[i].dx), (WORLD) (ty0 + k->shots[i].dy),
                  k->shots[i].angle, k->shots[i].len, NEUTRAL, NEUTRAL, DMG_NO_PILL, FALSE);
  }

  /* The brain's view of the same scene. */
  for (y = 0; y < 256; y++) {
    for (x = 0; x < 256; x++) {
      wd_map[(y << 8) | x] = wd_nibble(mapGetPos(&gs->mp, (BYTE) x, (BYTE) y));
    }
  }
  in = (WSimDodgeIn *) calloc(1, sizeof(*in));
  UT_ASSERT_MSG(in != NULL, "no memory");
  brainDataRulesFromSim(&gs->rules, &br);
  in->rules = &br;
  in->player = 0;
  in->tank_x = tx0;
  in->tank_y = ty0;
  in->tank_dir = (int) k->dir;
  in->tank_speed = k->speed * 4;
  in->tank_armour = gs->rules.tank_full_armour;
  in->horizon = WD_TICKS;
  in->man_x = (int32_t) (WORLD) (tx0 + k->man_dx);
  in->man_y = (int32_t) (WORLD) (ty0 + k->man_dy);
  in->phase = k->man_back ? WSIM_DODGE_BACK : WSIM_DODGE_DWELL;
  in->dwell_left = WD_BIG_WAIT + 1;
  in->rewind_max = 1;
  in->stuck_bless = k->stuck_bless;
  {
    shells q = gs->shs;
    while (q != NULL && in->n_shells < WSIM_DODGE_MAX_SHELLS) {
      WSimDodgeShell *s = &in->shells[in->n_shells++];
      s->x = q->x; s->y = q->y; s->angle = (float) q->angle;
      s->life = q->length; s->owner = 0xFF; s->pill = 0xFF;
      s->onboat = 0; s->base_class = WSIM_DODGE_BASE_PILL; s->id = in->n_shells;
      q = q->next;
    }
  }
  if (k->pill) {
    WSimDodgePill *p = &in->pills[in->n_pills++];
    p->mx = pb->item[0].x; p->my = pb->item[0].y;
    p->alive = 1; p->fires = 1;
    p->reload = (int16_t) k->pill_speed;
    p->wait = (int16_t) (k->pill_speed - k->pill_reload);
    p->id = 0;
  }
  cand.plan = k->plan;
  cand.turn = 0;
  cand.accel = k->accel;

  /* The brain run. */
  wsim_init_tables();
  ws = brainWorldSimCreate();
  UT_ASSERT_MSG(ws != NULL, "brainWorldSimCreate returned NULL");
  brainWorldSimSetMap(ws, wd_map);
  if (k->pick) {
    WSimDodgeOut outs[5];
    int n_run = 0, rule = -1, pick;
    in->plan_fallback = 1;
    pick = brainWorldSimDodgePick(ws, in, WD_CANDS, 5, outs, &n_run, &rule, NULL, NULL);
    UT_ASSERT_MSG(n_run == 5 && outs[0].dead,
                  "%s/%s: the plan must kill him (runs %d, plan dead %d)", k->name, sn, n_run, outs[0].dead);
    UT_ASSERT_MSG(rule == WSIM_DODGE_RULE_CLEAN && pick == k->pick,
                  "%s/%s: pick %d rule %d, want pick %d rule clean (plan +%d straight %d left %d right %d brake %d)",
                  k->name, sn, pick, rule, k->pick, outs[0].tick, outs[1].dead ? outs[1].tick : 0,
                  outs[2].dead ? outs[2].tick : 0, outs[3].dead ? outs[3].tick : 0,
                  outs[4].dead ? outs[4].tick : 0);
  }
  UT_ASSERT_MSG(brainWorldSimDodge(ws, in, &cand, &out) == 1, "%s/%s: the run did not run", k->name, sn);
  n = brainWorldSimDodgeTrack(ws, out.ticks, cx, cy);
  brainWorldSimDodgeManTrack(ws, out.ticks, bmx, bmy);
  brainWorldSimDestroy(ws);
  free(in);

  /* The engine, in server_sim_tick.c's order. */
  memset(conn, 0, sizeof(conn));
  conn[0] = TRUE;
  tankGetStats(&gs->tanks[0], &s1, &m1, &arm0, &t1);
  for (t = 0; t < WD_TICKS; t++) {
    WORLD wx, wy;
    tankUpdate(gs, &gs->tanks[0], k->tb, FALSE, TRUE);
    tankGetWorld(&gs->tanks[0], &wx, &wy);
    ex[t] = (int32_t) wx;
    ey[t] = (int32_t) wy;
    lgmUpdate(gs, &gs->lgmen[0], &gs->tanks[0]);
    emx[t] = (int32_t) gs->lgmen[0]->x;
    emy[t] = (int32_t) gs->lgmen[0]->y;
    if (eng_home < 0 && gs->lgmen[0]->inTank) eng_home = t + 1;
    pillsUpdate(gs, gs->tanks, conn, MAX_TANKS);
    tanksArray[0] = gs->tanks[0];
    lgmPtrs[0] = &gs->lgmen[0];
    shellsUpdate(gs, tanksArray, 1, lgmPtrs, &gs->ss);
    if (gs->lgmen[0]->isDead) { eng_dead = t + 1; break; }
  }
  tankGetStats(&gs->tanks[0], &s1, &m1, &arm1, &t1);
  serverSimDestroy(ss);

  /* The same death tick, armour and track. */
  UT_ASSERT_MSG((out.dead ? out.tick : -1) == eng_dead,
                "%s/%s: the builder dies on tick %d in the engine, %d in the brain run",
                k->name, sn, eng_dead, out.dead ? out.tick : -1);
  if (k->want_dead >= 0) {
    UT_ASSERT_MSG((eng_dead > 0) == (k->want_dead != 0),
                  "%s/%s: the case wants the builder %s, the engine has him %s",
                  k->name, sn, k->want_dead ? "dead" : "alive", eng_dead > 0 ? "dead" : "alive");
  }
  {
    int last = (eng_dead > 0) ? eng_dead : t;
    if (last > WD_TICKS) last = WD_TICKS;
    UT_ASSERT_MSG(n >= last, "%s/%s: the brain run has %d ticks, the engine %d",
                  k->name, sn, n, last);
    for (t = 0; t < last; t++) {
      UT_ASSERT_MSG(ex[t] == cx[t] && ey[t] == cy[t],
                    "%s/%s: tick %d the engine has (%d,%d), the brain run (%d,%d)",
                    k->name, sn, t + 1, (int) ex[t], (int) ey[t], (int) cx[t], (int) cy[t]);
    }
  }
  UT_ASSERT_MSG((int) arm0 - (int) arm1 == out.damage,
                "%s/%s: the engine tank lost %d armour, the brain run %d",
                k->name, sn, (int) arm0 - (int) arm1, out.damage);
  if (k->want_hits) {
    UT_ASSERT_MSG(out.hits > 0, "%s/%s: no shell hit the tank", k->name, sn);
  }
  /* The builder's walk home off the wall: the engine's track, or (no
   * stuck bless) the brain run keeps him on his start place. */
  if (k->man_wall) {
    int last = (eng_home > 0) ? eng_home - 1 : WD_TICKS;
    UT_ASSERT_MSG(eng_home > 0, "%s/%s: the engine builder never got home", k->name, sn);
    for (t = 0; t < last && t < out.ticks; t++) {
      if (k->stuck_bless) {
        UT_ASSERT_MSG(emx[t] == bmx[t] && emy[t] == bmy[t],
                      "%s/%s: tick %d the engine builder is at (%d,%d), the brain run (%d,%d)",
                      k->name, sn, t + 1, (int) emx[t], (int) emy[t], (int) bmx[t], (int) bmy[t]);
      } else {
        UT_ASSERT_MSG(bmx[t] == (int32_t) (WORLD) (tx0 + k->man_dx) &&
                      bmy[t] == (int32_t) (WORLD) (ty0 + k->man_dy),
                      "%s/%s: tick %d no stuck bless, the brain builder moved to (%d,%d)",
                      k->name, sn, t + 1, (int) bmx[t], (int) bmy[t]);
      }
    }
  }
  return 0;
}

static int wd_all_sets(const WdCase *k) {
  int s;
  for (s = 0; s < WD_NSETS; s++) {
    if (wd_case(k, s) != 0) return 1;
  }
  return 0;
}

/* A shell from (dx, dy) off the tank, aimed at the tank's centre. */
static WdShot wd_shot_at(int dx, int dy, float len) {
  WdShot s;
  s.dx = dx;
  s.dy = dy;
  s.angle = utilCalcAngle((WORLD) (1000 + dx), (WORLD) (1000 + dy), 1000, 1000);
  s.len = len;
  return s;
}

int run_wsim_dodge_still(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "still";
  k.dir = TANK_EAST;
  k.tb = TNONE;
  k.n_shots = 1;
  k.shots[0] = wd_shot_at(-700, -300, 7.0f);
  k.man_dx = 0;
  k.man_dy = 2000;
  k.want_dead = 0;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_moving(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "moving";
  k.tank_dx = -4;
  k.dir = TANK_EAST;
  k.speed = 8;
  k.tb = TACCEL;
  k.accel = 1;
  k.n_shots = 1;
  k.shots[0].dx = 1400;
  k.shots[0].dy = 40;
  k.shots[0].angle = TANK_WEST;  /* head on, a little off the centre */
  k.shots[0].len = 7.0f;
  k.man_dx = -2000;
  k.man_dy = -1500;
  k.want_dead = 0;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_two_hits(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "two_hits";
  k.dir = TANK_NORTH;
  k.tb = TNONE;
  k.n_shots = 2;
  k.shots[0] = wd_shot_at(-500, 0, 7.0f);
  k.shots[1] = wd_shot_at(0, -1100, 7.0f);
  k.man_dx = 1800;
  k.man_dy = 1800;
  k.want_dead = 0;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_pill(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "pill";
  k.dir = TANK_NORTH;
  k.tb = TNONE;
  k.pill = 1;
  k.pill_dx = 5;
  k.pill_speed = 20;
  k.pill_reload = 6;
  k.man_dx = 0;
  k.man_dy = -2200;
  k.want_dead = 0;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_pill_moving(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "pill_moving";
  k.tank_dy = 6;
  k.dir = TANK_NORTH;
  k.speed = 6;
  k.tb = TACCEL;
  k.accel = 1;
  k.pill = 1;
  k.pill_dx = 1;
  k.pill_dy = -8;
  k.pill_speed = 16;
  k.pill_reload = 10;
  k.man_dx = -2500;
  k.man_dy = 0;
  k.want_dead = 0;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_blast(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "blast";
  k.dir = TANK_NORTH;
  k.tb = TNONE;
  k.pill = 1;
  k.pill_dx = 5;
  k.pill_speed = 20;
  k.pill_reload = 12;
  k.man_dx = 150;
  k.man_dy = 30;
  k.want_dead = 1;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_blast_back(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "blast_back";
  k.tank_dy = 3;
  k.dir = TANK_NORTH;
  k.speed = 4;
  k.tb = TACCEL;
  k.accel = 1;
  k.pill = 1;
  k.pill_dx = 0;
  k.pill_dy = -7;
  k.pill_speed = 12;
  k.pill_reload = 4;
  k.man_dx = 160;
  k.man_dy = -500;
  k.man_back = 1;
  k.want_dead = -1;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_stuck_bless(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "stuck_bless";
  k.dir = TANK_NORTH;
  k.tb = TNONE;
  k.man_dx = -300;   /* one square west of the tank: his new wall */
  k.man_dy = 40;
  k.man_back = 1;
  k.man_wall = 1;
  k.want_dead = 0;
  k.stuck_bless = 1;
  if (wd_all_sets(&k) != 0) return 1;
  k.name = "stuck_bless_off";
  k.stuck_bless = 0;
  return wd_all_sets(&k);
}

/* WSimDodgeIn.margin_wu: a shell whose life ends on open ground just out of
 * reach of a builder who stands still. The exact run lets him live, the run
 * with the margin counts a kill, and the pick keeps the plan, since every
 * input is only a near miss. */
int run_wsim_dodge_margin(void) {
  static const int dist[3] = { 100, 180, 400 };
  static const int dead0[3] = { 1, 0, 0 };
  static const int dead64[3] = { 1, 1, 0 };
  ServerSim *ss = ut_make_running_sim("P0");
  BrainWorldSim *ws;
  WSimDodgeIn *in;
  WSimDodgeOut out, outs[5];
  BrainRules br;
  int i, rule, n_run, pick;
  UT_ASSERT_MSG(ss != NULL, "no server sim");
  brainDataRulesFromSim(&serverSimGetGameSim(ss)->rules, &br);
  serverSimDestroy(ss);
  in = (WSimDodgeIn *) calloc(1, sizeof(*in));
  UT_ASSERT_MSG(in != NULL, "no memory");
  memset(wd_map, 7, sizeof(wd_map));   /* grass */
  in->rules = &br;
  in->tank_x = 100 * 256 + 128;
  in->tank_y = 100 * 256 + 128;
  in->tank_armour = br.tank_full_armour;
  in->horizon = 60;
  in->man_x = 110 * 256 + 128;
  in->man_y = 100 * 256 + 128;
  in->phase = WSIM_DODGE_DWELL;
  in->dwell_left = 1000;
  in->rewind_max = 1;
  in->plan_fallback = 1;
  in->n_shells = 1;
  in->shells[0].angle = 64.0f;         /* east, past him to the south */
  in->shells[0].life = 0;              /* it ends where it is */
  in->shells[0].owner = 0xFF;
  in->shells[0].pill = 0xFF;
  in->shells[0].base_class = WSIM_DODGE_BASE_PILL;
  wsim_init_tables();
  ws = brainWorldSimCreate();
  UT_ASSERT_MSG(ws != NULL, "brainWorldSimCreate returned NULL");
  brainWorldSimSetMap(ws, wd_map);
  for (i = 0; i < 3; i++) {
    in->shells[0].x = in->man_x;
    in->shells[0].y = in->man_y + dist[i];
    in->margin_wu = 0;
    UT_ASSERT(brainWorldSimDodge(ws, in, &WD_CANDS[4], &out) == 1);
    UT_ASSERT_MSG(out.dead == dead0[i], "blast %d away, no margin: dead %d", dist[i], out.dead);
    in->margin_wu = 64;
    UT_ASSERT(brainWorldSimDodge(ws, in, &WD_CANDS[4], &out) == 1);
    UT_ASSERT_MSG(out.dead == dead64[i], "blast %d away, margin 64: dead %d", dist[i], out.dead);
    rule = -1;
    pick = brainWorldSimDodgePick(ws, in, WD_CANDS, 5, outs, &n_run, &rule, NULL, NULL);
    UT_ASSERT_MSG(pick == -1, "blast %d away: pick %d, want the plan", dist[i], pick);
    UT_ASSERT_MSG(rule == (dead0[i] ? WSIM_DODGE_RULE_KEEP : WSIM_DODGE_RULE_PLAN),
                  "blast %d away: rule %d", dist[i], rule);
    UT_ASSERT_MSG(outs[0].dead == dead0[i], "blast %d away: the plan's result is the exact one", dist[i]);
  }
  brainWorldSimDestroy(ws);
  free(in);
  return 0;
}

int run_wsim_dodge_expiry(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  k.name = "expiry";
  k.dir = TANK_NORTH;
  k.tb = TNONE;
  k.n_shots = 1;
  /* Fired east from 2 squares west of the tank and 3 squares south: it
   * flies along the row the builder stands on and ends beside him. */
  k.shots[0].dx = -512;
  k.shots[0].dy = 768;
  k.shots[0].angle = TANK_EAST;
  k.shots[0].len = 1.0f;
  k.man_dx = 0;
  k.man_dy = 768;
  k.want_dead = -1;
  return wd_all_sets(&k);
}

int run_wsim_dodge_pick_clean(void) {
  WdCase k;
  memset(&k, 0, sizeof(k));
  /* A shell from 1000 west flies along the row of the tank's centre; the
   * tank rolls north at speed 6. The builder stands at his stand on the
   * tank's square, south-west of its centre, near where the shell blows
   * up on it. (From 1400 west the slow mod_b tank cannot get clear and
   * the shell runs out beside him.) */
  k.name = "pick_clean";
  k.dir = TANK_NORTH;
  k.speed = 6;           /* already rolling north */
  k.n_shots = 1;
  k.shots[0].dx = -1000;
  k.shots[0].dy = 0;
  k.shots[0].angle = TANK_EAST;
  k.shots[0].len = 7.0f;
  k.man_dx = -100;
  k.man_dy = 100;
  k.pick = 1;
  /* The picked input: accelerate north the whole run. He lives. */
  k.tb = TACCEL;
  k.accel = 1;
  k.want_dead = 0;
  if (wd_all_sets(&k) != 0) return 1;
  /* The plan: no path, so it brakes. The shell hits the tank and the
   * blast kills him. */
  k.name = "pick_clean_plan";
  k.pick = 0;
  k.plan = 1;
  k.tb = TDECEL;
  k.accel = -1;
  k.want_dead = 1;
  k.want_hits = 1;
  return wd_all_sets(&k);
}

/* The pick from runs already made. outs[0] is the plan, which kills him. */
static void wd_out(WSimDodgeOut *o, int dead, int tick, int damage) {
  memset(o, 0, sizeof(*o));
  o->dead = dead;
  o->tick = tick;
  o->damage = damage;
}

int run_wsim_dodge_choose(void) {
  WSimDodgeOut o[4];
  int rule = -1, pick;

  /* A clean input: the knob does not matter. */
  wd_out(&o[0], 1, 40, 0); wd_out(&o[1], 1, 30, 0);
  wd_out(&o[2], 0, 0, 3);  wd_out(&o[3], 0, 0, 1);
  pick = brainWorldSimDodgeChoose(o, 4, 1, &rule);
  UT_ASSERT_MSG(pick == 3 && rule == WSIM_DODGE_RULE_CLEAN, "clean on: pick %d rule %d", pick, rule);
  pick = brainWorldSimDodgeChoose(o, 4, 0, &rule);
  UT_ASSERT_MSG(pick == 3 && rule == WSIM_DODGE_RULE_CLEAN, "clean off: pick %d rule %d", pick, rule);

  /* None clean, none later than the plan (40): on keeps the plan, off
   * takes the latest of the inputs (the first on a tie). */
  wd_out(&o[1], 1, 30, 0); wd_out(&o[2], 1, 40, 0); wd_out(&o[3], 1, 12, 0);
  pick = brainWorldSimDodgeChoose(o, 4, 1, &rule);
  UT_ASSERT_MSG(pick == -1 && rule == WSIM_DODGE_RULE_KEEP, "none later on: pick %d rule %d", pick, rule);
  pick = brainWorldSimDodgeChoose(o, 4, 0, &rule);
  UT_ASSERT_MSG(pick == 2 && rule == WSIM_DODGE_RULE_LATEST, "none later off: pick %d rule %d", pick, rule);

  /* One input dies strictly later: both pick it. */
  wd_out(&o[3], 1, 41, 0);
  pick = brainWorldSimDodgeChoose(o, 4, 1, &rule);
  UT_ASSERT_MSG(pick == 3 && rule == WSIM_DODGE_RULE_LATEST, "later on: pick %d rule %d", pick, rule);
  pick = brainWorldSimDodgeChoose(o, 4, 0, &rule);
  UT_ASSERT_MSG(pick == 3 && rule == WSIM_DODGE_RULE_LATEST, "later off: pick %d rule %d", pick, rule);

  /* Only the plan ran. */
  pick = brainWorldSimDodgeChoose(o, 1, 1, &rule);
  UT_ASSERT_MSG(pick == -1 && rule == WSIM_DODGE_RULE_KEEP, "plan only on: pick %d rule %d", pick, rule);
  pick = brainWorldSimDodgeChoose(o, 1, 0, &rule);
  UT_ASSERT_MSG(pick == -1 && rule == WSIM_DODGE_RULE_LATEST, "plan only off: pick %d rule %d", pick, rule);
  return 0;
}
