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
 *Name:          Brain World Simulator
 *Filename:      brain_worldsim.c
 *Author:        John Morrison
 *Purpose:
 *  Forward state simulator: predicts armor damage, pill
 *  anger escalation, crossfire, knockback, and LGM
 *  survival along a candidate path.
 *********************************************************/

#include "brain_worldsim.h"
#include "sim_rules.h"
#include "util.h"
#include "tank.h"
#include "pillbox.h"
#include "shells.h"
#include "lgm.h"
#include "bolo_map.h"
#include "hit_rules.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL3/SDL.h>

/* Game constants matching tank.h / global.h */
#define WSIM_SLIDE_INITIAL_SPEED 26.0f  /* WU/tick initial knockback speed */
#define WSIM_SLIDE_FRICTION      0.80f /* velocity multiplier per tick */
#define WSIM_SLIDE_STOP_THRESH   0.5f  /* stop sliding below this speed */
#define WSIM_PILL_FOREST_RANGE 768 /* 3 tiles — pills can't see into forest beyond this */
/* Leeway over the engine's builder arrival tolerance (the
 * lgm_arrive_tolerance rule): the c-sim counts the builder arrived within
 * this many times the rule. 2 x 16 = 32, the old fixed value. Andrew,
 * Dec 12. */
#define WSIM_LGM_ARRIVE_LEEWAY_MULT 2
#define WSIM_WU_PER_TILE    256

/* Bolo direction table (256 entries): dx, dy per unit.
 * Direction 0 = North (dy=-1), 64 = East (dx=1), etc.
 * We use a small lookup for sin/cos of bolo angles. */
static float wsim_sin_table[256];
static float wsim_cos_table[256];
static int wsim_tables_initialized = 0;

void wsim_init_tables(void) {
  if (wsim_tables_initialized) return;
  for (int i = 0; i < 256; i++) {
    double angle = (double)i * (2.0 * 3.14159265358979323846 / 256.0);
    wsim_sin_table[i] = (float)sin(angle);
    wsim_cos_table[i] = (float)-cos(angle);  /* bolo: 0=North=up=-Y */
  }
  wsim_tables_initialized = 1;
}

/* Distance squared between two world-coordinate points */
static int wsim_dist_sq(int x1, int y1, int x2, int y2) {
  int dx = x1 - x2;
  int dy = y1 - y2;
  return dx * dx + dy * dy;
}

/* Map tile lookup from world coordinates */
static int wsim_terrain_at(const BYTE *map, int wx, int wy) {
  int mx, my;
  if (!map) return 0;
  mx = wx >> 8;
  my = wy >> 8;
  if (mx < 0) mx = 0;
  if (mx > 255) mx = 255;
  if (my < 0) my = 0;
  if (my > 255) my = 255;
  return map[(my << 8) | mx] & 0x0F;
}

/* Our drive speed at a world point: the terrain speed, or 0 on a solid
 * square (WSIM_OWN_PILLS_SOLID: an own or allied live pill). With no solid
 * squares this is the terrain speed, the old model. */
static float wsim_drive_speed(const BrainWorldSim *sim, int wx, int wy) {
  int i, mx, my;
  if (sim->solid_n > 0) {
    mx = wx >> 8;
    my = wy >> 8;
    for (i = 0; i < sim->solid_n; i++) {
      if (sim->solid_mx[i] == mx && sim->solid_my[i] == my) return 0.0f;
    }
  }
  return sim->terrain_speed[wsim_terrain_at(sim->map, wx, wy)];
}

/* route_rejoin: a step (ax, ay) into a square the tank cannot enter
 * slides along one axis, the bigger one first. 1 = the tank moved. */
static int wsim_axis_step(const BrainWorldSim *sim, WSimTank *t, int ax, int ay) {
  int first_x = abs(ax) >= abs(ay);
  int k;
  for (k = 0; k < 2; k++) {
    int use_x = (k == 0) ? first_x : !first_x;
    if (use_x && ax != 0 && wsim_drive_speed(sim, t->wx + ax, t->wy) > 0.0f) {
      t->wx += ax;
      return 1;
    }
    if (!use_x && ay != 0 && wsim_drive_speed(sim, t->wx, t->wy + ay) > 0.0f) {
      t->wy += ay;
      return 1;
    }
  }
  return 0;
}

/* route_rejoin: the squares on the line from our tank's square to
 * (bx, by) (Bresenham on squares) can all be driven on. */
static int wsim_square_line_clear(const BrainWorldSim *sim, int ax, int ay,
                                  int bx, int by) {
  int dx = abs(bx - ax), dy = -abs(by - ay);
  int sx = ax < bx ? 1 : -1, sy = ay < by ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    if (wsim_drive_speed(sim, (ax << 8) + 128, (ay << 8) + 128) <= 0.0f) return 0;
    if (ax == bx && ay == by) return 1;
    {
      int e2 = 2 * err;
      if (e2 >= dy) { err += dy; ax += sx; }
      if (e2 <= dx) { err += dx; ay += sy; }
    }
  }
}

/* route_rejoin: the route square path[lo .. hi-1] nearest our tank's
 * square (Chebyshev squares) with a clear square line to it; ties go to
 * the later square (the clear line keeps it off a solid square). With no
 * clear line, the nearest square. */
static int wsim_rejoin_index(const BrainWorldSim *sim, const WSimTank *t,
                             int lo, int hi) {
  int mx = t->wx >> 8, my = t->wy >> 8;
  int best = -1, best_d = 1 << 30;
  int any = lo, any_d = 1 << 30, i;
  for (i = lo; i < hi; i++) {
    int dx = abs(sim->path[i].mx - mx);
    int dy = abs(sim->path[i].my - my);
    int d = dx > dy ? dx : dy;
    if (d < any_d) {
      any_d = d;
      any = i;
    }
    if (d <= best_d &&
        wsim_square_line_clear(sim, mx, my, sim->path[i].mx, sim->path[i].my)) {
      best_d = d;
      best = i;
    }
  }
  return best >= 0 ? best : any;
}

/* Check if terrain is forest */
static int wsim_is_forest(const BYTE *map, int wx, int wy) {
  return wsim_terrain_at(map, wx, wy) == 5; /* T_FOREST */
}

/* Bresenham line check: does the line from (ax,ay) to (bx,by) pass through
 * any alive pill's tile (other than the shooter)? Returns pill index or -1. */
static int wsim_line_hits_pill(BrainWorldSim *sim, int ax, int ay,
                               int bx, int by, int shooter_idx) {
  int amx = ax >> 8, amy = ay >> 8;
  int bmx = bx >> 8, bmy = by >> 8;
  int dx = abs(bmx - amx), dy = abs(bmy - amy);
  int sx = amx < bmx ? 1 : -1;
  int sy = amy < bmy ? 1 : -1;
  int err = dx - dy;
  int cx = amx, cy = amy;

  /* Skip the starting tile (shooter's tile) */
  while (cx != bmx || cy != bmy) {
    int e2 = err * 2;
    if (e2 > -dy) { err -= dy; cx += sx; }
    if (e2 <  dx) { err += dx; cy += sy; }

    /* Check if any pill occupies this tile */
    for (int i = 0; i < sim->num_pills; i++) {
      if (i == shooter_idx) continue;
      if (sim->pills[i].health > 0 &&
          sim->pills[i].mx == (uint8_t)cx &&
          sim->pills[i].my == (uint8_t)cy) {
        return i;
      }
    }
  }
  return -1;
}

/* Anger escalation: halve fire interval, start cooldown chain */
/* One shell hits a pill. pill_hit_damage is 1 under classic rules, which
   makes this the old health-- exactly. */
static void wsim_hit_pill(const BrainWorldSim *sim, WSimPill *pill) {
  if (pill->health > sim->pill_hit_damage) {
    pill->health = (uint8_t)(pill->health - sim->pill_hit_damage);
  } else {
    pill->health = 0;
  }
}

static void wsim_anger_pill(const BrainWorldSim *sim, WSimPill *pill) {
  if (pill->speed > sim->pill_attack_min_ticks) {
    pill->speed = (uint8_t)(pill->speed / 2);
    if (pill->speed < sim->pill_attack_min_ticks)
      pill->speed = (uint8_t)sim->pill_attack_min_ticks;
  }
  pill->cooldown = (uint8_t)sim->pill_cooldown_ticks;
}

/* Apply knockback slide to a tank for one tick (exponential decay) */
static void wsim_apply_slide(BrainWorldSim *sim, WSimTank *tank) {
  int dx, dy;
  int new_wx, new_wy;
  float spd;

  if (tank->slide_vx == 0.0f && tank->slide_vy == 0.0f) return;

  dx = (int)roundf(tank->slide_vx);
  dy = (int)roundf(tank->slide_vy);

  /* Check X axis */
  new_wx = tank->wx + dx;
  if (new_wx < 0) new_wx = 0;
  if (new_wx > 65535) new_wx = 65535;
  spd = wsim_drive_speed(sim, new_wx, tank->wy);
  if (spd > 0) {
    tank->wx = new_wx;
  } else {
    tank->slide_vx = 0.0f;
  }

  /* Check Y axis */
  new_wy = tank->wy + dy;
  if (new_wy < 0) new_wy = 0;
  if (new_wy > 65535) new_wy = 65535;
  spd = wsim_drive_speed(sim, tank->wx, new_wy);
  if (spd > 0) {
    tank->wy = new_wy;
  } else {
    tank->slide_vy = 0.0f;
  }

  /* Friction decay */
  tank->slide_vx *= WSIM_SLIDE_FRICTION;
  tank->slide_vy *= WSIM_SLIDE_FRICTION;

  /* Stop when below threshold */
  if (fabsf(tank->slide_vx) < WSIM_SLIDE_STOP_THRESH &&
      fabsf(tank->slide_vy) < WSIM_SLIDE_STOP_THRESH) {
    tank->slide_vx = 0.0f;
    tank->slide_vy = 0.0f;
  }
}

/* A tank is still being pushed: the old slide or the WinBolo push. */
static int wsim_sliding(const WSimTank *tank) {
  return tank->slide_vx != 0.0f || tank->slide_vy != 0.0f ||
         tank->bump_x != 0 || tank->bump_y != 0;
}

/* tank.c tankBumpStep: a push component's move this tick, its magnitude
 * >> 9 with the sign put back. */
static int32_t wsim_bump_step(int32_t bump) {
  return bump >= 0 ? (bump >> 9) : -((-bump) >> 9);
}

/* tank.c tankBumpDecay: the magnitude loses (magnitude >> shift) + 1 and
 * stops at zero. */
static int32_t wsim_bump_decay(int32_t bump, int32_t shift) {
  int32_t mag = bump >= 0 ? bump : -bump;
  mag -= (mag >> shift) + 1;
  if (mag <= 0) return 0;
  return bump >= 0 ? mag : -mag;
}

/* One tick of the WinBolo push (drive_while_sliding on). The game moves
 * the tank by the push after its drive step (tank.c Step 3). The terrain
 * test per axis is the one wsim_apply_slide uses: a push into terrain the
 * tank cannot enter stops that axis. */
static void wsim_apply_bump(BrainWorldSim *sim, WSimTank *tank) {
  int new_wx, new_wy;
  if (tank->bump_x == 0 && tank->bump_y == 0) return;

  new_wx = tank->wx + wsim_bump_step(tank->bump_x);
  if (new_wx < 0) new_wx = 0;
  if (new_wx > 65535) new_wx = 65535;
  if (wsim_drive_speed(sim, new_wx, tank->wy) > 0) {
    tank->wx = new_wx;
  } else {
    tank->bump_x = 0;
  }

  new_wy = tank->wy + wsim_bump_step(tank->bump_y);
  if (new_wy < 0) new_wy = 0;
  if (new_wy > 65535) new_wy = 65535;
  if (wsim_drive_speed(sim, tank->wx, new_wy) > 0) {
    tank->wy = new_wy;
  } else {
    tank->bump_y = 0;
  }

  tank->bump_x = wsim_bump_decay(tank->bump_x, sim->tank_bump_decay_shift);
  tank->bump_y = wsim_bump_decay(tank->bump_y, sim->tank_bump_decay_shift);
}

/* Moving-target damage for a hit at dsq (WU squared) from the pill.
 * Old model (hit_full_dist and hit_far_frac both 0): shell_damage *
 * (1 - dist/range), rounded half up, at least 1 inside half range.
 * New model: full damage up to hit_full_dist squares, then a line down to
 * hit_far_frac of it at pill range, rounded half up (the 1e-6 keeps an
 * exact .5 from rounding down on float error). No floor: the line ends at
 * hit_far_frac, not 0. */
static int wsim_moving_hit_damage(const BrainWorldSim *sim, int dsq) {
  int scaled;
  if (sim->hit_full_dist <= 0.0f && sim->hit_far_frac <= 0.0f) {
    float dist_frac = sqrtf((float)dsq) / (float)sim->pill_range;
    if (dist_frac > 1.0f) dist_frac = 1.0f;
    scaled = (int)(sim->shell_damage * (1.0f - dist_frac) + 0.5f);
    if (scaled < 1 && dsq <= (sim->pill_range/2) * (sim->pill_range/2)) {
      /* floor: very close shots always do at least 1 dmg */
      scaled = 1;
    }
    return scaled;
  }
  {
    double range_sq = (double)sim->pill_range / WSIM_WU_PER_TILE;
    double full = (double)sim->hit_full_dist;
    double d = sqrt((double)dsq) / WSIM_WU_PER_TILE;
    double frac;
    if (d > range_sq) d = range_sq;
    if (d <= full || range_sq <= full) return sim->shell_damage;
    frac = 1.0 - (1.0 - (double)sim->hit_far_frac) * (d - full) / (range_sq - full);
    scaled = (int)(sim->shell_damage * frac + 0.5 + 1e-6);
    return scaled;
  }
}

BrainWorldSim *brainWorldSimCreate(void) {
  BrainWorldSim *sim = (BrainWorldSim *)calloc(1, sizeof(BrainWorldSim));
  SimRules classic;
  if (!sim) return NULL;
  wsim_init_tables();
  sim->attack_target = -1;
  sim->tank_shoot_interval = 8;
  sim->tank_shoot_interval_base = 8;
  sim->pill_hit_damage = 1;
  sim->forest_range = WSIM_PILL_FOREST_RANGE;
  sim->dwell_ticks = 0;

  /* The shell damage, the four pill numbers and the ten terrain speeds a rule
     names come from the classic rules table, so the forward model starts on
     the same numbers the engine does; a brain that pushes its own through
     wsim_set_terrain_speed overwrites the speeds. */
  simRulesClassic(&classic);
  sim->shell_damage          = classic.shell_damage;
  sim->pill_range            = classic.pill_range;
  sim->pill_attack_ticks     = classic.pill_attack_ticks;
  sim->pill_attack_min_ticks = classic.pill_attack_min_ticks;
  sim->pill_cooldown_ticks   = classic.pill_cooldown_ticks;
  sim->tank_slide_step       = classic.tank_slide_step;
  sim->tank_bump_decay_shift = classic.tank_bump_decay_shift;
  sim->shell_speed           = (int) classic.shell_speed;
  sim->lgm_arrive_tolerance  = (int) classic.lgm_arrive_tolerance;
  sim->drive_while_sliding   = 0;
  sim->pill_cooldown_step    = 0;
  sim->route_rejoin          = 0;
  sim->hold_hit_radius       = (int) classic.tank_hit_radius;
  sim->hold_nudge_iter       = (int) classic.tank_nudge_iterations;
  sim->hold_brake_rate       = (float) classic.tank_brake_rate;
  sim->hit_full_dist         = 0.0f;
  sim->hit_far_frac          = 0.0f;
  sim->lgm.dispatch_tick     = -1;   /* no builder out, as brainWorldSimClear */
  sim->terrain_speed[0]  =  0; /* BUILDING */
  sim->terrain_speed[1]  = (float) classic.speed_river;
  sim->terrain_speed[2]  = (float) classic.speed_swamp;
  sim->terrain_speed[3]  = (float) classic.speed_crater;
  sim->terrain_speed[4]  = (float) classic.speed_road;
  sim->terrain_speed[5]  = (float) classic.speed_forest;
  sim->terrain_speed[6]  = (float) classic.speed_rubble;
  sim->terrain_speed[7]  = (float) classic.speed_grass;
  sim->terrain_speed[8]  =  0; /* HALFBUILD */
  sim->terrain_speed[9]  = (float) classic.speed_boat;
  sim->terrain_speed[10] = (float) classic.speed_deep_sea;
  sim->terrain_speed[11] = (float) classic.speed_refuel_base;
  sim->terrain_speed[12] = 16; /* PILLBOX */
  sim->terrain_speed[13] =  0;
  sim->terrain_speed[14] =  0;
  sim->terrain_speed[15] =  0;

  return sim;
}

void brainWorldSimDestroy(BrainWorldSim *sim) {
  if (sim) free(sim->dodge);
  free(sim);
}

void brainWorldSimClear(BrainWorldSim *sim) {
  const BYTE *saved_map = sim->map;
  float saved_speed[16];
  /* The rules the sim was built with survive a clear, the same way the
     terrain speeds beside them do — a clear drops the world, not the
     numbers the world runs on. */
  int saved_shell_damage = sim->shell_damage;
  int saved_pill_range = sim->pill_range;
  int saved_pill_attack_ticks = sim->pill_attack_ticks;
  int saved_pill_attack_min_ticks = sim->pill_attack_min_ticks;
  int saved_pill_cooldown_ticks = sim->pill_cooldown_ticks;
  memcpy(saved_speed, sim->terrain_speed, sizeof(saved_speed));

  sim->num_pills = 0;
  sim->num_tanks = 0;
  sim->our_tank_idx = -1;
  sim->num_path = 0;
  sim->attack_target = -1;
  sim->tank_shoot_interval = sim->tank_shoot_interval_base;
  sim->shell_damage = saved_shell_damage;
  sim->pill_range = saved_pill_range;
  sim->pill_attack_ticks = saved_pill_attack_ticks;
  sim->pill_attack_min_ticks = saved_pill_attack_min_ticks;
  sim->pill_cooldown_ticks = saved_pill_cooldown_ticks;
  sim->dwell_ticks = 0;
  sim->exit_start = 0;
  sim->real_speed = 0;
  sim->real_turn = 0;
  sim->turn_cap_base = 0.0f;
  sim->hold_keys = 0;
  sim->engine_push = 0;
  sim->hold_push_n = 0;
  sim->hold_solid_n = 0;
  sim->solid_n = 0;

  memset(&sim->lgm, 0, sizeof(sim->lgm));
  sim->lgm.dispatch_tick = -1;

  sim->map = saved_map;
  memcpy(sim->terrain_speed, saved_speed, sizeof(saved_speed));
}

void brainWorldSimSetMap(BrainWorldSim *sim, const BYTE *map) {
  sim->map = map;
}

void brainWorldSimSetAbortFlag(BrainWorldSim *sim, void *flag) {
  if (sim) sim->abort_flag = flag;
}

void brainWorldSimSetTerrainSpeed(BrainWorldSim *sim, int type, float speed) {
  if (type >= 0 && type < 16) {
    sim->terrain_speed[type] = speed;
  }
}

void brainWorldSimSetRules(BrainWorldSim *sim, int shell_damage, int pill_range,
                           int pill_attack_ticks, int pill_attack_min_ticks,
                           int pill_cooldown_ticks, int pill_hit_damage,
                           int shoot_interval, int forest_range) {
  if (!sim) return;
  /* Both ranges are squared into an int by the run loop. The rule bound is
     65535, whose square does not fit; 46340 is the largest value that does. */
  if (pill_range > 46340)   pill_range = 46340;
  if (forest_range > 46340) forest_range = 46340;
  if (shell_damage > 0)          sim->shell_damage = shell_damage;
  if (pill_range > 0)            sim->pill_range = pill_range;
  if (pill_attack_ticks > 0)     sim->pill_attack_ticks = pill_attack_ticks;
  if (pill_attack_min_ticks > 0) sim->pill_attack_min_ticks = pill_attack_min_ticks;
  if (pill_cooldown_ticks > 0)   sim->pill_cooldown_ticks = pill_cooldown_ticks;
  if (pill_hit_damage > 0)       sim->pill_hit_damage = pill_hit_damage;
  if (shoot_interval > 0) {
    sim->tank_shoot_interval_base = shoot_interval;
    sim->tank_shoot_interval = shoot_interval;
  }
  if (forest_range > 0)          sim->forest_range = forest_range;
}

void brainWorldSimSetShellSpeed(BrainWorldSim *sim, int shell_speed) {
  if (sim && shell_speed > 0) sim->shell_speed = shell_speed;
}

void brainWorldSimSetPushRules(BrainWorldSim *sim, int slide_step,
                               int bump_decay_shift, int nudge_iter,
                               int hit_radius) {
  if (!sim) return;
  if (slide_step >= 0)       sim->tank_slide_step = slide_step;
  if (bump_decay_shift >= 0) sim->tank_bump_decay_shift = bump_decay_shift;
  if (nudge_iter > 0)        sim->hold_nudge_iter = nudge_iter;
  if (hit_radius > 0)        sim->hold_hit_radius = hit_radius;
}

void brainWorldSimSetLgmArrive(BrainWorldSim *sim, int tolerance) {
  if (sim && tolerance > 0) sim->lgm_arrive_tolerance = tolerance;
}

int brainWorldSimLgmArriveDist(const BrainWorldSim *sim) {
  int tol = (sim && sim->lgm_arrive_tolerance > 0) ? sim->lgm_arrive_tolerance
                                                   : LGM_MAX_GOAL;
  return tol * WSIM_LGM_ARRIVE_LEEWAY_MULT;
}

int brainWorldSimHitDamage(const BrainWorldSim *sim, int dsq) {
  return sim ? wsim_moving_hit_damage(sim, dsq) : 0;
}

void brainWorldSimSetFixes(BrainWorldSim *sim, int drive_while_sliding,
                           float hit_full_dist, float hit_far_frac) {
  if (!sim) return;
  if (!(hit_full_dist > 0.0f)) hit_full_dist = 0.0f;   /* also NaN */
  if (!(hit_far_frac > 0.0f)) hit_far_frac = 0.0f;
  if (hit_far_frac > 1.0f) hit_far_frac = 1.0f;
  sim->drive_while_sliding = drive_while_sliding ? 1 : 0;
  sim->hit_full_dist = hit_full_dist;
  sim->hit_far_frac = hit_far_frac;
}

void brainWorldSimSetCooldownStep(BrainWorldSim *sim, int on) {
  if (!sim) return;
  sim->pill_cooldown_step = on ? 1 : 0;
}

void brainWorldSimSetRouteRejoin(BrainWorldSim *sim, int on) {
  if (!sim) return;
  sim->route_rejoin = on ? 1 : 0;
}

void brainWorldSimAddSolid(BrainWorldSim *sim, int mx, int my) {
  if (!sim || sim->solid_n >= WSIM_MAX_PILLS) return;
  if (mx < 0 || my < 0 || mx > 255 || my > 255) return;
  sim->solid_mx[sim->solid_n] = (uint8_t)mx;
  sim->solid_my[sim->solid_n] = (uint8_t)my;
  sim->solid_n++;
}

void brainWorldSimSetLastPillEngaged(BrainWorldSim *sim, int since_shot) {
  WSimPill *p;
  int r;
  if (!sim || sim->num_pills <= 0) return;
  p = &sim->pills[sim->num_pills - 1];
  p->just_seen = 1;
  /* reload counts the ticks since the pill's last shot, as in the engine
   * (pillbox.c:745-747). The run loop adds 1 before the fire test
   * (reload >= speed), so the first shot comes on sim tick
   * speed - reload, never before tick 1: reload is at most speed - 1.
   * since_shot < 0 (time unknown) = the first shot is due on tick 1. */
  r = p->speed > 0 ? p->speed - 1 : 0;
  if (since_shot >= 0 && since_shot < r) r = since_shot;
  p->reload = (uint16_t)r;
}

void brainWorldSimSetLastPillAngerSteps(BrainWorldSim *sim, int steps,
                                        int since_hit) {
  WSimPill *p;
  int spd;
  if (!sim || sim->num_pills <= 0 || steps < 0) return;
  p = &sim->pills[sim->num_pills - 1];
  /* The engine (pillbox.c:986-999): each hit halves the interval, floored
   * at pill_attack_min_ticks, and starts a cooldown. Each cooldown that
   * runs out adds 1 to the interval (pillbox.c:749-757) until it is back
   * at pill_attack_ticks. So `steps` hits, the last one since_hit ticks
   * ago, leave attack_ticks / 2^steps + since_hit / pill_cooldown_ticks. */
  if (steps > 15) steps = 15;
  spd = sim->pill_attack_ticks >> steps;
  if (spd < sim->pill_attack_min_ticks) spd = sim->pill_attack_min_ticks;
  if (steps > 0 && since_hit > 0 && sim->pill_cooldown_ticks > 0)
    spd += since_hit / sim->pill_cooldown_ticks;
  if (spd > sim->pill_attack_ticks) spd = sim->pill_attack_ticks;
  p->speed = (uint8_t)spd;
  /* The cooldown left before the next +1 (0 = calm, none running). Only
   * with the engine's +1 rule (pill_cooldown_step); the old rule would
   * double the interval when it runs out. */
  if (spd < sim->pill_attack_ticks && sim->pill_cooldown_ticks > 0
      && sim->pill_cooldown_step) {
    int left = sim->pill_cooldown_ticks
               - (since_hit > 0 ? since_hit % sim->pill_cooldown_ticks : 0);
    p->cooldown = (uint8_t)(left > 0 ? left : sim->pill_cooldown_ticks);
  } else {
    p->cooldown = 0;
  }
}

void brainWorldSimAddPill(BrainWorldSim *sim, int mx, int my,
                          int health, float anger, int owner, int pill_id) {
  WSimPill *p;
  if (sim->num_pills >= WSIM_MAX_PILLS) return;
  p = &sim->pills[sim->num_pills];
  p->mx = (uint8_t)mx;
  p->my = (uint8_t)my;
  p->health = (uint8_t)health;
  p->owner = (uint8_t)owner;
  p->pill_id = (uint8_t)pill_id;
  p->shots_at_us = 0;
  p->just_seen = 0;
  p->reload = 0;

  /* Convert anger (0..1 float) to fire speed.
   * anger=0 → the calm interval, anger=1 → the interval at full anger */
  if (anger <= 0.0f) {
    p->speed = (uint8_t)sim->pill_attack_ticks;
    p->cooldown = 0;
  } else {
    int spd = (int)(sim->pill_attack_ticks
                    - anger * (sim->pill_attack_ticks - sim->pill_attack_min_ticks));
    if (spd < sim->pill_attack_min_ticks) spd = sim->pill_attack_min_ticks;
    if (spd > sim->pill_attack_ticks) spd = sim->pill_attack_ticks;
    p->speed = (uint8_t)spd;
    /* If already angry, assume some cooldown remains */
    p->cooldown = (uint8_t)(anger * sim->pill_cooldown_ticks);
  }

  sim->num_pills++;
}

void brainWorldSimAddTank(BrainWorldSim *sim, int wx, int wy,
                          int dir, int speed, int is_ours,
                          int owner, int armour) {
  WSimTank *t;
  if (sim->num_tanks >= WSIM_MAX_TANKS) return;
  t = &sim->tanks[sim->num_tanks];
  t->wx = wx;
  t->wy = wy;
  t->direction = (uint8_t)dir;
  t->speed = (uint8_t)speed;
  t->is_ours = (uint8_t)is_ours;
  t->owner = (uint8_t)owner;
  t->armour = (int16_t)armour;
  t->slide_vx = 0.0f;
  t->slide_vy = 0.0f;
  t->bump_x = 0;
  t->bump_y = 0;

  if (is_ours) {
    sim->our_tank_idx = sim->num_tanks;
  }
  sim->num_tanks++;
}

void brainWorldSimSetPath(BrainWorldSim *sim,
                          const WSimPathPoint *pts, int count) {
  if (count > WSIM_MAX_PATH) count = WSIM_MAX_PATH;
  memcpy(sim->path, pts, count * sizeof(WSimPathPoint));
  sim->num_path = count;
}

void brainWorldSimSetAttackTarget(BrainWorldSim *sim, int pill_index) {
  sim->attack_target = pill_index;
}

void brainWorldSimSetLGM(BrainWorldSim *sim, int dispatch_tick,
                         int dest_mx, int dest_my, int speed) {
  sim->lgm.dispatch_tick = (int16_t)dispatch_tick;
  sim->lgm.dest_wx = (dest_mx << 8) + 128;
  sim->lgm.dest_wy = (dest_my << 8) + 128;
  sim->lgm.active = 0;
  sim->lgm.speed = (uint8_t)(speed > 0 ? speed : 4);
  sim->lgm.wx = 0;
  sim->lgm.wy = 0;
}

void brainWorldSimSetDwell(BrainWorldSim *sim, int dwell_ticks) {
  if (!sim) return;
  if (dwell_ticks < 0) dwell_ticks = 0;
  sim->dwell_ticks = dwell_ticks;
}

void brainWorldSimSetExitStart(BrainWorldSim *sim, int exit_start) {
  if (!sim) return;
  if (exit_start < 0) exit_start = 0;
  sim->exit_start = exit_start;
}

/* Exit leg stop rule: our tank is out of pill_range of every live pill
 * that fired at it in this run. A pill fires at dsq <= range^2, so out of
 * range is dsq > range^2. */
void brainWorldSimSetRealSpeed(BrainWorldSim *sim, int on, float accel_rate,
                               float decel_rate, int min_move) {
  SimRules classic;
  if (!sim) return;
  simRulesClassic(&classic);
  sim->real_speed = on ? 1 : 0;
  sim->real_accel_rate = (accel_rate > 0.0f) ? accel_rate
                                             : (float) classic.tank_accel_rate;
  sim->real_decel_rate = (decel_rate > 0.0f) ? decel_rate
                                             : (float) classic.tank_decel_rate;
  sim->real_min_move = (min_move > 0) ? min_move : (int) classic.tank_min_move;
}

/* The classic turn rates by terrain type (bolo_map.c mapGetTurnRate). A
 * pillbox square and a building turn at 0, as there. */
static void wsim_classic_turn(float *out) {
  SimRules classic;
  int i;
  simRulesClassic(&classic);
  for (i = 0; i < 16; i++) out[i] = 0.0f;
  out[1]  = classic.turn_river;
  out[2]  = classic.turn_swamp;
  out[3]  = classic.turn_crater;
  out[4]  = classic.turn_road;
  out[5]  = classic.turn_forest;
  out[6]  = classic.turn_rubble;
  out[7]  = classic.turn_grass;
  out[9]  = classic.turn_boat;
  out[10] = classic.turn_deep_sea;
  out[11] = classic.turn_refuel_base;
}

void brainWorldSimSetTurnCap(BrainWorldSim *sim, float base, float start,
                             float floor_spd) {
  if (!sim) return;
  sim->turn_cap_base = base;
  sim->turn_cap_start = start;
  sim->turn_cap_floor = floor_spd;
}

void brainWorldSimSetRealTurn(BrainWorldSim *sim, int on, const float *rates,
                              int pct) {
  int i;
  if (!sim) return;
  sim->real_turn = on ? 1 : 0;
  if (!on) return;
  if (rates) {
    for (i = 0; i < 16; i++) sim->turn_rate[i] = rates[i];
  } else {
    wsim_classic_turn(sim->turn_rate);
  }
  if (pct <= 0) pct = 100;
  for (i = 0; i < 16; i++) sim->turn_rate[i] = sim->turn_rate[i] * pct / 100;
}

/* The brain calls wsim_set_hold_keys for one thing: the builder send
 * check's dead-reckoned track (GoalHunter danger.lua M.our_track_hold,
 * C.BUILDER_SEND_GOAL_END_TRACK: no turn, no accelerate or brake key).
 * wsim_set_engine_push, wsim_add_push and wsim_add_hold_solid stay
 * test-only (tests/unit/test_wsim_hold_push.c). */
void brainWorldSimSetHoldKeys(BrainWorldSim *sim, int on, int turn, int accel,
                              float brake_rate) {
  SimRules classic;
  if (!sim) return;
  simRulesClassic(&classic);
  sim->hold_keys = on ? 1 : 0;
  sim->hold_turn = (turn < 0) ? -1 : (turn > 0 ? 1 : 0);
  sim->hold_accel = (accel < 0) ? -1 : (accel > 0 ? 1 : 0);
  sim->hold_brake_rate = (brake_rate > 0.0f) ? brake_rate
                                             : (float) classic.tank_brake_rate;
}

void brainWorldSimSetEnginePush(BrainWorldSim *sim, int on, int hit_radius,
                                int nudge_iter) {
  if (!sim) return;
  sim->engine_push = on ? 1 : 0;
  /* 0 keeps the rules brainWorldSimSetPushRules set (classic on a new
     sim). */
  if (hit_radius > 0) sim->hold_hit_radius = hit_radius;
  if (nudge_iter > 0) sim->hold_nudge_iter = nudge_iter;
}

void brainWorldSimAddPush(BrainWorldSim *sim, int tick, float angle) {
  if (!sim || sim->hold_push_n >= WSIM_MAX_HITS) return;
  sim->hold_push_tick[sim->hold_push_n] = tick;
  sim->hold_push_angle[sim->hold_push_n] = angle;
  sim->hold_push_n++;
}

void brainWorldSimAddHoldSolid(BrainWorldSim *sim, int mx, int my) {
  if (!sim || sim->hold_solid_n >= 2 * WSIM_MAX_PILLS) return;
  if (mx < 0 || my < 0 || mx > 255 || my > 255) return;
  sim->hold_solid_mx[sim->hold_solid_n] = (uint8_t)mx;
  sim->hold_solid_my[sim->hold_solid_n] = (uint8_t)my;
  sim->hold_solid_n++;
}

/* Hold keys: a square tank.c tankBuildingCollision calls solid, as far as
 * the brain knows it: a building or half building, or a hold_solid square. */
static int wsim_hold_solid(const BrainWorldSim *sim, int gx, int gy) {
  int t, i;
  if (gx < 0 || gy < 0 || gx > 255 || gy > 255) return 0;
  t = sim->map ? (sim->map[(gy << 8) | gx] & 0x0F) : 7;
  if (t == 0 || t == 8) return 1;
  for (i = 0; i < sim->hold_solid_n; i++) {
    if (sim->hold_solid_mx[i] == gx && sim->hold_solid_my[i] == gy) return 1;
  }
  return 0;
}

/* Hold keys: tank.c tankNudgeBuildings, circle mode, on our tank.
 * (see brainWorldSimSetHoldKeys). */
static void wsim_hold_nudge(const BrainWorldSim *sim, WSimTank *our) {
  const int R = sim->hold_hit_radius;
  const int TILE = 256;
  int cx = our->wx, cy = our->wy;
  int pass;
  for (pass = 0; pass < sim->hold_nudge_iter; pass++) {
    int cmx = cx >> 8, cmy = cy >> 8;
    int moved = 0, gx, gy;
    for (gy = cmy - 1; gy <= cmy + 1; gy++) {
      for (gx = cmx - 1; gx <= cmx + 1; gx++) {
        int minX, maxX, minY, maxY, qx, qy, dx, dy, d2;
        if (!wsim_hold_solid(sim, gx, gy)) continue;
        minX = gx << 8; maxX = minX + TILE;
        minY = gy << 8; maxY = minY + TILE;
        qx = cx < minX ? minX : (cx > maxX ? maxX : cx);
        qy = cy < minY ? minY : (cy > maxY ? maxY : cy);
        dx = cx - qx; dy = cy - qy;
        d2 = dx * dx + dy * dy;
        if (d2 >= R * R) continue;
        if (d2 > 0) {
          float dist = sqrtf((float)d2);
          float scale = ((float)R - dist) / dist;
          cx += (int)(dx * scale);
          cy += (int)(dy * scale);
        } else {
          int pL = cx - minX, pR = maxX - cx, pT = cy - minY, pB = maxY - cy;
          int m = pL, ax = 0;
          if (pR < m) { m = pR; ax = 1; }
          if (pT < m) { m = pT; ax = 2; }
          if (pB < m) { m = pB; ax = 3; }
          if      (ax == 0) cx -= (m + R);
          else if (ax == 1) cx += (m + R);
          else if (ax == 2) cy -= (m + R);
          else              cy += (m + R);
        }
        moved = 1;
      }
    }
    if (!moved) break;
  }
  if (cx < 0) cx = 0; else if (cx > 65535) cx = 65535;
  if (cy < 0) cy = 0; else if (cy > 65535) cy = 65535;
  our->wx = cx;
  our->wy = cy;
}

/* Hold keys: one tick of our tank's drive (tank.c tankTurn twice,
 * tankAccel, tankMoveUnified Step 2; wsim_engine_push_step does Steps
 * 3-4). spd, resid, ang, first_l, first_r are the tank's speed (WU/tick),
 * move residual, heading (bradians) and turn ramp counts, kept across
 * ticks by the caller (see brainWorldSimSetHoldKeys). */
static void wsim_hold_step(BrainWorldSim *sim, WSimTank *our,
                           float *spd, int *resid, float *ang,
                           int *first_l, int *first_r) {
  int terrain = wsim_terrain_at(sim->map, our->wx, our->wy);
  float cap = sim->terrain_speed[terrain];
  int k;
  /* tankTurn on the keys tick and on the game tick. */
  for (k = 0; k < 2; k++) {
    float amt = sim->turn_rate[terrain] / 2.0f;
    if (sim->hold_turn < 0) {
      if (*first_l < 6) { (*first_l)++; amt /= 8.0f; }
      *ang -= amt;
      if (*ang < 0.0f) *ang += 256.0f;
    } else {
      *first_l = 0;
    }
    if (sim->hold_turn > 0) {
      if (*first_r < 6) { (*first_r)++; amt /= 8.0f; }
      *ang += amt;
      if (*ang > 256.0f) *ang -= 256.0f;
    } else {
      *first_r = 0;
    }
  }
  /* tankAccel. */
  if (sim->hold_accel < 0 || *spd > cap) {
    float sub = *spd;
    if (*spd > cap) sub = *spd - sim->real_decel_rate;
    if (sim->hold_accel < 0) sub -= sim->hold_brake_rate;
    if (sub > *spd) {
      *spd = 0.0f;
    } else {
      *spd = sub;
      if (*spd < 0.0f) *spd = 0.0f;
    }
  } else if (*spd < cap && sim->hold_accel > 0) {
    *spd += sim->real_accel_rate;
    if (*spd > cap) *spd = cap;
  }
  /* Step 2: the residual move on the 16-way heading. */
  *resid += (int)*spd;
  if (*resid >= sim->real_min_move) {
    int ax, ay;
    utilCalcDistance(&ax, &ay, (TURNTYPE)utilGet16Dir((TURNTYPE)*ang), *resid);
    our->wx += ax;
    our->wy += ay;
    *resid = 0;
  }
}

/* Engine push (hold keys, or brainWorldSimSetEnginePush): our tank's push
 * after its drive this tick (tank.c tankMoveUnified Steps 3-4).
 * (see brainWorldSimSetHoldKeys). */
static void wsim_engine_push_step(BrainWorldSim *sim, WSimTank *our, int tick) {
  int k;
  /* A hit on the tick before sets the push (tankShellKnockback runs in
   * shellsUpdate, after this tank's move); a new hit replaces it. */
  for (k = 0; k < sim->hold_push_n; k++) {
    if (sim->hold_push_tick[k] == tick - 1) {
      int nx, ny;
      utilCalcDistance(&nx, &ny, (TURNTYPE)sim->hold_push_angle[k],
                       sim->tank_slide_step);
      our->bump_x = nx * 512;
      our->bump_y = ny * 512;
    }
  }
  /* Step 3: the push, with no stop of its own. */
  our->wx += wsim_bump_step(our->bump_x);
  our->wy += wsim_bump_step(our->bump_y);
  our->bump_x = wsim_bump_decay(our->bump_x, sim->tank_bump_decay_shift);
  our->bump_y = wsim_bump_decay(our->bump_y, sim->tank_bump_decay_shift);
  /* Step 4: the building nudge stops the move and the push. */
  wsim_hold_nudge(sim, our);
}

static int wsim_exit_clear(const BrainWorldSim *sim, const WSimTank *our) {
  int i;
  int r2 = sim->pill_range * sim->pill_range;
  for (i = 0; i < sim->num_pills; i++) {
    const WSimPill *p = &sim->pills[i];
    if (p->health == 0 || p->shots_at_us == 0) continue;
    if (wsim_dist_sq((p->mx << 8) + 128, (p->my << 8) + 128,
                     our->wx, our->wy) <= r2) {
      return 0;
    }
  }
  return 1;
}

/* ------------------------------------------------------------------ */
/* Simulation loop                                                     */
/* ------------------------------------------------------------------ */

/* Our tank's track: its position at the end of tick `tick` (1-based).
 * Each tick is written once; only the first WSIM_TRACK_LONG_MAX are kept. */
static void wsim_track_record(BrainWorldSim *sim, const WSimTank *our,
                              int tick) {
  if (tick < 1 || tick > WSIM_TRACK_LONG_MAX || tick <= sim->track_n) return;
  sim->track_wx[tick - 1] = our->wx;
  sim->track_wy[tick - 1] = our->wy;
  sim->track_n = tick;
}

int brainWorldSimOurTrack(const BrainWorldSim *sim, int max_ticks,
                          int32_t *wx, int32_t *wy) {
  int n = sim->track_n;
  int i;
  if (max_ticks < n) n = max_ticks;
  if (n < 0) n = 0;
  for (i = 0; i < n; i++) {
    wx[i] = sim->track_wx[i];
    wy[i] = sim->track_wy[i];
  }
  return n;
}

WSimResult brainWorldSimRun(BrainWorldSim *sim, int max_ticks) {
  WSimResult result;
  int tick;
  int path_idx = 0;  /* current waypoint index */
  WSimTank *our;
  int our_shoot_timer = 0;
  int initial_armour;
  int dwell_damage = 0;   /* damage our tank took while parked at the dest */
  /* Exit leg: with one, the incoming path ends at incoming_end and the
   * arrival is there. Without one incoming_end is num_path, the old code. */
  int exit_active = (sim->dwell_ticks <= 0 && sim->exit_start > 0 &&
                     sim->exit_start < sim->num_path);
  int incoming_end = exit_active ? sim->exit_start : sim->num_path;
  int in_exit = 0;        /* arrived, and driving the exit leg */
  int exit_tick0 = 0;     /* tick the exit leg began (the arrival tick) */
  int exit_armour0 = 0;   /* our armour at the arrival */
  /* Real speed: our speed in WU/tick and the move residual (tank.c). The
   * residual is not in BrainInfo, so it starts at 0. */
  float real_spd = 0.0f;
  int real_resid = 0;
  /* Real turn: our heading (bradians), and the side and tick count of the
   * turn in progress (tank.c firstLeft / firstRight). */
  float turn_angle = 0.0f;
  int turn_side = 0;
  int turn_first = 0;
  /* Real turn: a pill shell pushes our tank when it lands, not when it is
   * fired (the hit below is instant). Pushes wait here for their tick. */
  struct { int tick; int32_t bx, by; float vx, vy; } push_q[8];
  int push_n = 0;
  /* Hold keys: the turn ramp counts (tank.c firstLeft / firstRight). */
  int hold_first_l = 0, hold_first_r = 0;
  /* route_rejoin: a push moved our tank off its route. */
  int rejoin = 0;

  memset(&result, 0, sizeof(result));
  result.arrival_tick = -1;
  result.lgm_arrival_tick = -1;
  result.lgm_death_tick = -1;
  sim->track_n = 0;

  if (sim->our_tank_idx < 0 || sim->our_tank_idx >= sim->num_tanks) {
    return result;
  }

  our = &sim->tanks[sim->our_tank_idx];
  initial_armour = our->armour;
  real_spd = (float)our->speed / 4.0f;   /* BrainInfo speed is WU/tick * 4 */
  turn_angle = (float)our->direction;

  for (tick = 1; tick <= max_ticks; tick++) {
    int i;
    int our_wx, our_wy;
    int our_parked;   /* tank stationary at its destination this tick */

    /* Cooperative abort. Per-tick header is the natural checkpoint —
     * the rest of the body assumes a complete tick. Jumping to `done`
     * lets the existing post-loop block fill in result.armour /
     * pill_final_health from whatever state we already simulated; the
     * brain sees a shorter prediction (smaller ticks_simulated, no
     * arrival_tick) which is exactly the existing "ran out of budget"
     * shape callers already handle. A dwell window makes runs longer,
     * so this checkpoint is what keeps a big dwell_ticks from eating the
     * brain's per-tick budget — it just degrades to a truncated result. */
    if (sim->abort_flag &&
        SDL_GetAtomicInt((SDL_AtomicInt *)sim->abort_flag)) {
      result.truncated = 1;  /* aborted early == unknown, not safe */
      goto done;
    }

    /* ============================================================= */
    /* 1. MOVE OUR TANK along path waypoints at terrain speed        */
    /* ============================================================= */
    /* With drive_while_sliding the tank drives while a push moves it, as
     * in the game (tank.c: Step 2 drive, then Step 3 the push). */
    if (sim->hold_keys) {
      wsim_hold_step(sim, our, &real_spd, &real_resid, &turn_angle,
                     &hold_first_l, &hold_first_r);
    } else if (path_idx < sim->num_path &&
        (sim->drive_while_sliding || sim->engine_push ||
         !wsim_sliding(our))) {
      int wp = path_idx;   /* the waypoint driven to this tick */
      int dest_wx, dest_wy;
      int terrain = wsim_terrain_at(sim->map, our->wx, our->wy);
      float spd = sim->terrain_speed[terrain];
      int dx, dy, dist_sq;
      if (rejoin &&
          wsim_square_line_clear(sim, our->wx >> 8, our->wy >> 8,
                                 sim->path[path_idx].mx,
                                 sim->path[path_idx].my)) {
        /* route_rejoin: the push left a clear line to the waypoint, so
         * the tank drives on to it as before. */
        rejoin = 0;
      }
      if (rejoin) {
        /* route_rejoin: the line to the waypoint crosses a square the tank
         * cannot drive on. Back to the nearest route square from the last
         * waypoint reached on, in the leg being driven. On it, the route
         * goes on from there (a later square counts as reached). */
        int lo = path_idx > 0 ? path_idx - 1 : 0;
        int hi = in_exit ? sim->num_path : incoming_end;
        int j = wsim_rejoin_index(sim, our, lo, hi);
        if (sim->path[j].mx == (our->wx >> 8) &&
            sim->path[j].my == (our->wy >> 8)) {
          rejoin = 0;
          if (j > path_idx) path_idx = j;
          wp = path_idx;
        } else {
          wp = j;
        }
      }
      dest_wx = (sim->path[wp].mx << 8) + 128;
      dest_wy = (sim->path[wp].my << 8) + 128;
      dx = dest_wx - our->wx;
      dy = dest_wy - our->wy;
      dist_sq = dx * dx + dy * dy;

      if (spd > 0 && dist_sq > 0) {
        float dist = sqrtf((float)dist_sq);
        float move = spd;
        int turning = sim->real_speed && sim->real_turn;
        int turn_arrived = 0;
        if (turning) {
          /* tank.c tankTurn toward the waypoint centre, tankAccel with the
           * accelerate key held, then the tankMoveUnified residual move on
           * the 16-way heading. */
          float rate = sim->turn_rate[terrain];
          float want = (float)utilCalcAngle((WORLD)our->wx, (WORLD)our->wy,
                                            (WORLD)dest_wx, (WORLD)dest_wy);
          float diff = want - turn_angle;
          while (diff > 128.0f) diff -= 256.0f;
          while (diff <= -128.0f) diff += 256.0f;
          if (diff != 0.0f) {
            int side = (diff < 0.0f) ? -1 : 1;
            float amt = rate;
            if (side != turn_side) {
              turn_side = side;
              turn_first = 0;
            }
            if (turn_first < 6) {
              turn_first++;
              amt /= 8.0f;
            }
            if (fabsf(diff) <= amt) {
              turn_angle = want;
            } else {
              turn_angle += (float)side * amt;
            }
            if (turn_angle < 0.0f) turn_angle += 256.0f;
            if (turn_angle >= 256.0f) turn_angle -= 256.0f;
          } else {
            turn_side = 0;
          }
          {
            /* The turn speed cap: brake above cap + 1, else accelerate to
             * the lower of the terrain speed and the cap. */
            float top = spd;
            float brake_at = spd;
            if (sim->turn_cap_base > 0.0f) {
              float err = fabsf(diff);
              if (err > sim->turn_cap_start) {
                float f = (err - sim->turn_cap_start) / WSIM_TURN_CAP_RAMP;
                float cap;
                if (f > 1.0f) f = 1.0f;
                cap = sim->turn_cap_base * (1.0f - f);
                if (cap < sim->turn_cap_floor) cap = sim->turn_cap_floor;
                if (cap < top) {
                  top = cap;
                  brake_at = cap + 1.0f;
                }
              }
            }
            if (real_spd > brake_at) {
              real_spd -= sim->real_decel_rate;
              if (real_spd < 0.0f) real_spd = 0.0f;
            } else if (real_spd < top) {
              real_spd += sim->real_accel_rate;
              if (real_spd > top) real_spd = top;
            }
          }
          real_resid += (int)real_spd;
          if (real_resid >= sim->real_min_move) {
            int ax, ay;
            utilCalcDistance(&ax, &ay, (TURNTYPE)utilGet16Dir((TURNTYPE)turn_angle),
                             real_resid);
            real_resid = 0;
            /* The building nudge holds the tank, as the straight model.
             * route_rejoin: it slides along one axis instead. */
            if (wsim_drive_speed(sim, our->wx + ax, our->wy + ay) > 0.0f) {
              our->wx += ax;
              our->wy += ay;
            } else if (sim->route_rejoin) {
              wsim_axis_step(sim, our, ax, ay);
            }
          }
          turn_arrived = ((our->wx >> 8) == (dest_wx >> 8) &&
                          (our->wy >> 8) == (dest_wy >> 8));
        } else if (sim->real_speed) {
          /* tank.c tankAccel with the accelerate key held, then the
           * tankMoveUnified residual move. */
          if (real_spd > spd) {
            real_spd -= sim->real_decel_rate;
            if (real_spd < 0.0f) real_spd = 0.0f;
          } else if (real_spd < spd) {
            real_spd += sim->real_accel_rate;
            if (real_spd > spd) real_spd = spd;
          }
          real_resid += (int)real_spd;
          if (real_resid >= sim->real_min_move) {
            move = (float)real_resid;
            real_resid = 0;
          } else {
            move = 0.0f;
          }
        }
        if (!turning && (sim->real_speed || sim->solid_n > 0) && move > 0.0f) {
          /* A step onto a square the tank cannot drive on (a building or a
           * half building: terrain_speed 0) does not happen: the engine's
           * building nudge (tank.c tankMoveUnified Step 4, circle mode)
           * pushes the tank back out and keeps its speed. Hold it here.
           * A solid square (WSIM_OWN_PILLS_SOLID) holds the straight model
           * too; route_rejoin slides along one axis instead. */
          int nx = (move >= dist) ? dest_wx : our->wx + (int)(dx * move / dist);
          int ny = (move >= dist) ? dest_wy : our->wy + (int)(dy * move / dist);
          /* The straight model (no real speed) stops only at a solid
           * square: buildings stay as they were. */
          int blocked = wsim_drive_speed(sim, nx, ny) <= 0.0f;
          if (!sim->real_speed &&
              sim->terrain_speed[wsim_terrain_at(sim->map, nx, ny)] <= 0.0f) {
            blocked = 0;
          }
          if (blocked) {
            if (sim->route_rejoin) {
              wsim_axis_step(sim, our, nx - our->wx, ny - our->wy);
            }
            move = 0.0f;
          }
        }
        if (wp != path_idx) {
          /* route_rejoin: drive to the rejoin square; the next tick sees
           * the tank on it and takes the route on from there. */
          if (!turning && move > 0.0f) {
            if (move >= dist) {
              our->wx = dest_wx;
              our->wy = dest_wy;
            } else {
              our->wx += (int)(dx * move / dist);
              our->wy += (int)(dy * move / dist);
            }
          }
        } else if (turning ? turn_arrived : (move >= dist)) {
          /* Arrived at waypoint */
          if (!turning) {
            our->wx = dest_wx;
            our->wy = dest_wy;
          }
          path_idx++;
          if (path_idx >= incoming_end && result.arrival_tick < 0) {
            result.arrival_tick = (int16_t)tick;
            if (exit_active) {
              /* Exit leg: end here as before when no pill that fired at
               * us has us in range; else keep driving out. */
              if (wsim_exit_clear(sim, our)) goto done;
              in_exit = 1;
              exit_tick0 = tick;
              exit_armour0 = our->armour;
            }
            /* With no dwell requested, stop simulating — wsim then only
             * evaluates travel survivability, not prolonged combat at the
             * destination. With a dwell, fall through and keep running:
             * the tank now stands on the spot and the pills keep firing,
             * which is the part of the trip that actually kills bots that
             * park next to a hostile pillbox. */
            /* Engine push: the tank stands there and the run goes on. */
            if (sim->dwell_ticks <= 0 && !sim->engine_push) goto done;
          }
        } else if (!turning) {
          our->wx += (int)(dx * move / dist);
          our->wy += (int)(dy * move / dist);
        }
      } else if (spd <= 0) {
        /* Impassable terrain — skip to next waypoint */
        path_idx++;
        /* The incoming path ran out with no arrival: no exit leg either,
         * the same end as a path with none. */
        if (exit_active && !in_exit && path_idx >= incoming_end) {
          path_idx = sim->num_path;
        }
      }
    } else if (sim->dwell_ticks > 0 && result.arrival_tick >= 0 &&
               path_idx >= sim->num_path && sim->num_path > 0 &&
               (sim->drive_while_sliding || !wsim_sliding(our))) {
      /* Dwell hold. The tank has arrived and is standing on the spot, but
       * pill knockback keeps shoving it off the tile. A real parked bot
       * drives back onto its spot, so pull the tank home at terrain speed
       * once the slide has decayed. Without this, repeated knockback would
       * walk the tank out of pill range over a long dwell and standing
       * still would read far safer than it is. */
      int hold_wx = (sim->path[sim->num_path - 1].mx << 8) + 128;
      int hold_wy = (sim->path[sim->num_path - 1].my << 8) + 128;
      int terrain = wsim_terrain_at(sim->map, our->wx, our->wy);
      float spd = sim->terrain_speed[terrain];
      int dx = hold_wx - our->wx;
      int dy = hold_wy - our->wy;
      int dist_sq = dx * dx + dy * dy;
      if (spd > 0 && dist_sq > 0) {
        float dist = sqrtf((float)dist_sq);
        if (spd >= dist) {
          our->wx = hold_wx;
          our->wy = hold_wy;
        } else {
          our->wx += (int)(dx * spd / dist);
          our->wy += (int)(dy * spd / dist);
        }
      }
    }

    /* ============================================================= */
    /* 2. APPLY KNOCKBACK SLIDE                                      */
    /* ============================================================= */
    if (push_n > 0) {
      int q, k = 0;
      for (q = 0; q < push_n; q++) {
        if (push_q[q].tick <= tick) {
          /* A new hit replaces the push, as below. */
          our->bump_x = push_q[q].bx;
          our->bump_y = push_q[q].by;
          our->slide_vx = push_q[q].vx;
          our->slide_vy = push_q[q].vy;
        } else {
          push_q[k++] = push_q[q];
        }
      }
      push_n = k;
    }
    if (sim->hold_keys || sim->engine_push) {
      wsim_engine_push_step(sim, our, tick);
    } else {
      wsim_apply_slide(sim, our);
      wsim_apply_bump(sim, our);
    }
    if (sim->route_rejoin && !sim->hold_keys && wsim_sliding(our)) {
      rejoin = 1;
    }

    /* 2b. Proximity arrival — pill knockback can prevent exact waypoint
     * arrival, trapping the tank in a push-approach loop until death.
     * If we're within 1 tile of the final waypoint, count as arrived. */
    if (!sim->hold_keys && path_idx < incoming_end && result.arrival_tick < 0) {
      int last_idx = incoming_end - 1;
      int final_wx = (sim->path[last_idx].mx << 8) + 128;
      int final_wy = (sim->path[last_idx].my << 8) + 128;
      int fdx = final_wx - our->wx;
      int fdy = final_wy - our->wy;
      if (fdx * fdx + fdy * fdy <= 128 * 128) {
        result.arrival_tick = (int16_t)tick;
        if (exit_active) {
          if (wsim_exit_clear(sim, our)) goto done;
          in_exit = 1;
          exit_tick0 = tick;
          exit_armour0 = our->armour;
          path_idx = incoming_end;  /* drive the exit leg from here */
        }
        if (sim->dwell_ticks <= 0 && !in_exit && !sim->engine_push) goto done;
        /* Dwelling: retire the rest of the path so the tank stops
         * advancing and holds here (section 1's dwell-hold branch keys
         * off path_idx >= num_path). Close enough is arrived. */
        if (!in_exit) path_idx = sim->num_path;
      }
    }

    /* ============================================================= */
    /* 3. MOVE ENEMY TANKS (straight-line extrapolation)             */
    /* ============================================================= */
    for (i = 0; i < sim->num_tanks; i++) {
      WSimTank *t = &sim->tanks[i];
      if (t->is_ours) continue;
      wsim_apply_slide(sim, t);
      wsim_apply_bump(sim, t);
      if (!wsim_sliding(t) && t->speed > 0) {
        t->wx += (int)(wsim_sin_table[t->direction] * t->speed);
        t->wy += (int)(wsim_cos_table[t->direction] * t->speed);
        /* Clamp */
        if (t->wx < 0) t->wx = 0;
        if (t->wx > 32767) t->wx = 32767;
        if (t->wy < 0) t->wy = 0;
        if (t->wy > 32767) t->wy = 32767;
      }
    }

    our_wx = our->wx;
    our_wy = our->wy;
    wsim_track_record(sim, our, tick);

    /* Are we standing still at the end of the path this tick? Used below to
     * drop the moving-target damage discount and to attribute damage to the
     * dwell rather than the drive.
     *
     * All three terms are load-bearing, and dwell_ticks > 0 most of all: it
     * is what makes a no-dwell run bit-identical to the pre-dwell code on
     * EVERY route. Without it, `path_idx >= num_path` is also true when the
     * path was exhausted by the impassable-terrain skip above without the
     * tank ever arriving — that tick would fire pills at full damage and
     * credit it to damage_during_dwell, contradicting the documented
     * contract that dwell damage is 0 when no dwell was asked for. Worse, it
     * is unbounded rather than one tick: section 8 does not break while an
     * LGM is still pending, so a tank stranded mid-route would take full
     * undiscounted damage for the rest of max_ticks.
     *
     * arrival_tick >= 0 alone would imply path_idx >= num_path today (both
     * arrival sites retire the path), but the pair is stated explicitly so
     * "parked" cannot drift away from "at the end of the path". */
    our_parked = (sim->dwell_ticks > 0 &&
                  result.arrival_tick >= 0 &&
                  path_idx >= sim->num_path);

    /* ============================================================= */
    /* 4. DISPATCH LGM                                               */
    /* ============================================================= */
    if (sim->lgm.active == 0 && sim->lgm.dispatch_tick >= 0 &&
        tick >= sim->lgm.dispatch_tick) {
      sim->lgm.wx = our_wx;
      sim->lgm.wy = our_wy;
      sim->lgm.active = 1;
    }

    /* ============================================================= */
    /* 5. MOVE LGM toward destination                                */
    /* ============================================================= */
    if (sim->lgm.active == 1) {
      int ldx = sim->lgm.dest_wx - sim->lgm.wx;
      int ldy = sim->lgm.dest_wy - sim->lgm.wy;
      int ldist_sq = ldx * ldx + ldy * ldy;
      int arrive = brainWorldSimLgmArriveDist(sim);
      if (ldist_sq <= arrive * arrive) {
        sim->lgm.active = 2;
        result.lgm_arrival_tick = (int16_t)tick;
      } else {
        float ldist = sqrtf((float)ldist_sq);
        float lmove = (float)sim->lgm.speed;
        sim->lgm.wx += (int)(ldx * lmove / ldist);
        sim->lgm.wy += (int)(ldy * lmove / ldist);
      }
    }

    /* ============================================================= */
    /* 6. PILL FIRING                                                */
    /* ============================================================= */
    for (i = 0; i < sim->num_pills; i++) {
      WSimPill *pill = &sim->pills[i];
      int best_target = -1;  /* -1 = no target, 0..WSIM_MAX_TANKS = tank idx, 100 = lgm */
      int best_dist_sq = sim->pill_range * sim->pill_range + 1;
      int pill_wx, pill_wy;
      int j;

      if (pill->health == 0) continue;

      /* Advance reload timer */
      pill->reload++;

      /* Cooldown: anger decays over time */
      if (pill->cooldown > 0 && sim->pill_cooldown_step) {
        /* The engine rule (pillbox.c:744-751): +1 a cooldown, which
         * starts again while the pill is still faster than calm. */
        pill->cooldown--;
        if (pill->cooldown == 0) {
          if (pill->speed < 255) pill->speed++;
          if (pill->speed < sim->pill_attack_ticks)
            pill->cooldown = (uint8_t)sim->pill_cooldown_ticks;
        }
      } else if (pill->cooldown > 0) {
        pill->cooldown--;
        if (pill->cooldown == 0 && pill->speed < sim->pill_attack_ticks) {
          /* Anger expired: speed drifts back up (simplified) */
          pill->speed = (uint8_t)(pill->speed * 2);
          if (pill->speed > sim->pill_attack_ticks)
            pill->speed = (uint8_t)sim->pill_attack_ticks;
        }
      }

      pill_wx = (pill->mx << 8) + 128;
      pill_wy = (pill->my << 8) + 128;

      /* Find nearest non-allied target in range */
      for (j = 0; j < sim->num_tanks; j++) {
        WSimTank *t = &sim->tanks[j];
        int dsq;
        if (t->armour <= 0) continue;
        /* Pill won't fire at own team */
        if (pill->owner != 0xFF && pill->owner == t->owner) continue;
        dsq = wsim_dist_sq(pill_wx, pill_wy, t->wx, t->wy);
        if (dsq < best_dist_sq) {
          /* Tree cover: target in forest and >= 3 tiles away → hidden */
          if (wsim_is_forest(sim->map, t->wx, t->wy) &&
              dsq > sim->forest_range * sim->forest_range) {
            continue;
          }
          best_dist_sq = dsq;
          best_target = j;
        }
      }

      /* Check LGM as target.
       *
       * WARNING — THIS DOES NOT MATCH THE GAME. Real pillboxes never shoot
       * at LGMs: pillsUpdate (pillbox.c:358) picks "the closest non-allied
       * TANK in range" and pillbox.c never mentions LGMs at all. Real
       * builders die only to explosion splash, via lgmDeathCheck (called
       * from shells.c:397,402,481,486, minesexp.c:248, tankexp.c:320).
       *
       * So result.lgm_survived / lgm_death_tick from this branch are NOT a
       * real signal — do not build decisions on them. Kept as-is on purpose:
       * removing it is a separate call, and nothing calls
       * brainWorldSimSetLGM today (lgm.dispatch_tick stays -1), so in
       * practice this branch is dead. */
      if (sim->lgm.active == 1) {
        int dsq = wsim_dist_sq(pill_wx, pill_wy,
                               sim->lgm.wx, sim->lgm.wy);
        if (dsq < best_dist_sq) {
          if (!wsim_is_forest(sim->map, sim->lgm.wx, sim->lgm.wy) ||
              dsq <= sim->forest_range * sim->forest_range) {
            best_dist_sq = dsq;
            best_target = 100; /* sentinel: LGM */
          }
        }
      }

      if (best_target >= 0) {
        /* First-sight delay */
        if (!pill->just_seen) {
          pill->just_seen = 1;
          pill->reload = 0;
          continue;
        }

        /* Fire if reloaded */
        if (pill->reload >= pill->speed) {
          int target_wx, target_wy;
          int is_lgm_target, is_our_tank, intercepted;
          pill->reload = 0;

          /* Determine target position for line trace */
          is_lgm_target = (best_target == 100);
          is_our_tank = 0;
          if (is_lgm_target) {
            target_wx = sim->lgm.wx;
            target_wy = sim->lgm.wy;
          } else {
            target_wx = sim->tanks[best_target].wx;
            target_wy = sim->tanks[best_target].wy;
            is_our_tank = sim->tanks[best_target].is_ours;
          }

          /* Trace line for crossfire: does the shell hit another pill? */
          intercepted = wsim_line_hits_pill(sim, pill_wx, pill_wy,
                                            target_wx, target_wy, i);
          if (intercepted >= 0) {
            /* Shell hits another pill instead */
            WSimPill *hit_pill = &sim->pills[intercepted];
            if (hit_pill->health > 0) {
              wsim_hit_pill(sim, hit_pill);
              wsim_anger_pill(sim, hit_pill);
            }
          } else if (is_lgm_target) {
            /* LGM instant kill */
            sim->lgm.active = 3; /* dead */
            result.lgm_death_tick = (int16_t)tick;
          } else {
            /* Hit the target tank.
             * Distance-scaled hit: wsim has no shell travel time, so pills
             * hit the tank instantly regardless of range. In reality, shells
             * take ~64 ticks to cover 8 tiles and moving tanks frequently
             * duck the shot. Scale damage by 1 - dist/range so close shots
             * still do full damage but far-range shots contribute less.
             * TODO: proper shell-flight model (option B) for better fidelity.
             *
             * The discount is bought by movement, so it expires the moment
             * we stop moving. A tank parked on its drop spot ducks nothing:
             * every shell the pill leads onto that tile lands, at whatever
             * range. Give our tank full shell_damage while parked. Enemy
             * tanks keep the discount — we don't track where they're headed,
             * so we can't tell whether they're stationary. */
            WSimTank *t = &sim->tanks[best_target];
            int dsq = wsim_dist_sq(pill_wx, pill_wy, t->wx, t->wy);
            int scaled;
            if (is_our_tank && our_parked) {
              scaled = sim->shell_damage;
            } else {
              scaled = wsim_moving_hit_damage(sim, dsq);
            }
            t->armour -= scaled;
            if (is_our_tank && our_parked) {
              dwell_damage += scaled;
            }

            /* Record hit position if this is our tank */
            if (t->is_ours && result.num_hits < WSIM_MAX_HITS) {
              WSimHitRecord *hr = &result.hits[result.num_hits++];
              hr->mx = (int16_t)(t->wx >> 8);
              hr->my = (int16_t)(t->wy >> 8);
              hr->armour_after = t->armour;
              hr->tick = (int16_t)tick;
              hr->pill_idx = (uint8_t)i;
            }

            /* Knockback — compute initial velocity from pill toward tank */
            {
              float adx = (float)(t->wx - pill_wx);
              float ady = (float)(t->wy - pill_wy);
              float ang = atan2f(adx, -ady);  /* bolo coords */
              int32_t keep_bx = t->bump_x, keep_by = t->bump_y;
              float keep_vx = t->slide_vx, keep_vy = t->slide_vy;
              if (sim->drive_while_sliding) {
                /* tank.c tankShellKnockback (WinBolo push): the step
                 * along the shell angle, rounded like utilCalcDistance,
                 * in 512ths. A new hit replaces the push. */
                float step = (float)sim->tank_slide_step;
                t->bump_x = (int32_t)lroundf(step * sinf(ang)) * 512;
                t->bump_y = (int32_t)lroundf(step * (-cosf(ang))) * 512;
                t->slide_vx = 0.0f;
                t->slide_vy = 0.0f;
              } else {
                t->slide_vx = WSIM_SLIDE_INITIAL_SPEED * sinf(ang);
                t->slide_vy = WSIM_SLIDE_INITIAL_SPEED * (-cosf(ang));
              }
              if ((sim->hold_keys || sim->engine_push) && t->is_ours) {
                /* Engine push: only hold_push pushes our tank. */
                t->bump_x = keep_bx;
                t->bump_y = keep_by;
                t->slide_vx = keep_vx;
                t->slide_vy = keep_vy;
              } else if (sim->real_turn && t->is_ours) {
                /* Queue the push for the tick the shell lands: the flight
                 * at the shell_speed rule. A full queue drops it. */
                if (push_n < 8) {
                  float fl = sqrtf((float)dsq) / (float)sim->shell_speed;
                  push_q[push_n].tick = tick + (int)ceilf(fl);
                  push_q[push_n].bx = t->bump_x;
                  push_q[push_n].by = t->bump_y;
                  push_q[push_n].vx = t->slide_vx;
                  push_q[push_n].vy = t->slide_vy;
                  push_n++;
                }
                t->bump_x = keep_bx;
                t->bump_y = keep_by;
                t->slide_vx = keep_vx;
                t->slide_vy = keep_vy;
              }
            }

            if (is_our_tank) {
              pill->shots_at_us++;
            }
          }
        }
      } else {
        /* No target: clear first-sight flag */
        pill->just_seen = 0;
      }
    }

    /* ============================================================= */
    /* 7. OUR TANK SHOOTS (if attack_target set)                     */
    /* ============================================================= */
    if (sim->attack_target >= 0 && sim->attack_target < sim->num_pills) {
      our_shoot_timer++;
      if (our_shoot_timer >= sim->tank_shoot_interval) {
        WSimPill *target = &sim->pills[sim->attack_target];
        int target_wx = (target->mx << 8) + 128;
        int target_wy = (target->my << 8) + 128;
        int range_sq = wsim_dist_sq(our_wx, our_wy, target_wx, target_wy);

        if (range_sq <= sim->pill_range * sim->pill_range && target->health > 0) {
          int intercepted;
          our_shoot_timer = 0;

          /* Trace line for interception */
          intercepted = wsim_line_hits_pill(sim, our_wx, our_wy,
                                            target_wx, target_wy, -1);
          if (intercepted >= 0 && intercepted != sim->attack_target) {
            /* Hit a different pill */
            WSimPill *hit_pill = &sim->pills[intercepted];
            if (hit_pill->health > 0) {
              wsim_hit_pill(sim, hit_pill);
              wsim_anger_pill(sim, hit_pill);
            }
          } else {
            /* Hit the target pill */
            if (target->health > 0) {
              wsim_hit_pill(sim, target);
              wsim_anger_pill(sim, target);
            }
          }
        }
      }
    }

    /* ============================================================= */
    /* 8. CHECK TERMINATION                                          */
    /* ============================================================= */
    if (our->armour <= 0) {
      result.killed = 1;
      result.ticks_simulated = (int16_t)tick;
      break;
    }

    /* Exit leg done: out of range of every pill that fired at us. */
    if (in_exit && wsim_exit_clear(sim, our)) {
      result.ticks_simulated = (int16_t)tick;
      break;
    }

    /* Path complete, dwell served, and no pending LGM.
     * The dwell test is skipped when arrival_tick is unset — that means the
     * path ran out under us (impassable-terrain skips) rather than being
     * walked to its end, and there is no arrival to count a dwell from.
     *
     * The `+ 1` makes a dwell of N simulate exactly N parked ticks. The
     * arrival tick is itself a parked tick — the tank is already standing on
     * the spot when section 6 runs that tick — so the parked ticks are
     * arrival_tick .. arrival_tick + N - 1. Without it, N would buy N+1.
     * With dwell_ticks == 0 the test stays the tautology `tick - arrival
     * + 1 >= 0`, so the no-dwell condition is unchanged. */
    if (!sim->hold_keys && !sim->engine_push && path_idx >= sim->num_path &&
        (result.arrival_tick < 0 ||
         tick - result.arrival_tick + 1 >= sim->dwell_ticks) &&
        (sim->lgm.dispatch_tick < 0 || sim->lgm.active >= 2)) {
      result.ticks_simulated = (int16_t)tick;
      break;
    }

    result.ticks_simulated = (int16_t)tick;
  }

  /* Ran the clock out instead of reaching a natural end (death, or
   * arrival + dwell). `break` leaves tick <= max_ticks; only loop
   * exhaustion gets here with tick > max_ticks. Truncated == unknown. */
  if (tick > max_ticks) {
    result.truncated = 1;
  }

done:
  /* A run that ended inside the tick (an arrival, an abort) records where
   * the tank stands at that tick; a tick already recorded is kept. */
  if (tick <= max_ticks) wsim_track_record(sim, our, tick);
  /* Fill result */
  if (result.ticks_simulated == 0) {
    result.ticks_simulated = (int16_t)((result.arrival_tick >= 0) ? result.arrival_tick : 0);
  }
  result.armour_remaining = our->armour;
  result.damage_taken = (int16_t)(initial_armour - our->armour);
  result.damage_during_dwell = (int16_t)dwell_damage;
  if (in_exit) {
    result.exit_damage = (int16_t)(exit_armour0 - our->armour);
    result.exit_ticks = (int16_t)(result.ticks_simulated - exit_tick0 + 1);
  }

  /* LGM outcome */
  if (sim->lgm.dispatch_tick < 0) {
    result.lgm_survived = 0; /* not dispatched */
  } else if (sim->lgm.active == 3) {
    result.lgm_survived = 2; /* killed */
  } else if (sim->lgm.active == 2) {
    result.lgm_survived = 1; /* arrived OK */
  } else {
    result.lgm_survived = 1; /* still walking, assume ok */
  }

  /* Per-pill stats */
  for (int i = 0; i < sim->num_pills; i++) {
    result.pill_shots[i] = sim->pills[i].shots_at_us;
    result.pill_final_health[i] = sim->pills[i].health;
    result.pill_final_speed[i] = sim->pills[i].speed;
  }

  return result;
}

/* ================================================================== */
/* Builder-out dodge: one pass, tick by tick (brainWorldSimDodge)      */
/* ================================================================== */
/* Each tick runs the engine's game-tick order (server_sim_tick.c:
 * tankUpdate, then lgmUpdate, pillsUpdate, shellsUpdate) on what the
 * brain sees:
 *   1. our tank: tank.c tankTurn / tankAccel / tankMoveUnified Steps 2-4
 *      (the push and the wall glide through tankBumpStep, tankBumpDecay,
 *      tankStepSlide and tankNudgeAndGlide, the engine's own helpers);
 *   2. our builder: his walk out and his stand as the brain planned them,
 *      then lgm.c lgmReturn's walk home (lgmReturnStepCore);
 *   3. the pills: pillbox.c pillsUpdate's reload and first-sight timing,
 *      as seen, and its aim (pillsAimCore), firing a shell;
 *   4. the shells: shells.c shellsUpdate (shellAdvance1Tick, then
 *      shellsCalcCollision's pill / tank / base / terrain order); a hit on
 *      our tank damages it and pushes it (tankKnockbackPush); every
 *      explosion asks lgm.c lgmBlastCatches (hitRulesBuilderCaught)
 *      whether it catches our builder, and the first that does ends the
 *      run.
 * Every number comes from the rules the run is given. */

#define WSIM_DODGE_MAX_TICKS 256

typedef struct {
  int32_t x, y;
  int32_t xacc, yacc, xstep, ystep;
  float   angle;
  int     len;         /* moves left; -1 = not known */
  uint8_t owner, pill, onboat, base_class, src;
  int32_t id;
  int     fire_tick;
} WSimDShell;

struct WSimDodgeRun {
  WSimDShell sh[WSIM_DODGE_LIVE_MAX];
  int n;
  /* Our tank after tick t's tankUpdate ([0] = now). */
  int32_t tx[WSIM_DODGE_MAX_TICKS + 1], ty[WSIM_DODGE_MAX_TICKS + 1];
  float   tang[WSIM_DODGE_MAX_TICKS + 1], tspd[WSIM_DODGE_MAX_TICKS + 1];
  uint8_t tobs[WSIM_DODGE_MAX_TICKS + 1];
  /* Our builder after tick t's lgmUpdate, and whether he is out. */
  int32_t mx[WSIM_DODGE_MAX_TICKS + 1], my[WSIM_DODGE_MAX_TICKS + 1];
  uint8_t mout[WSIM_DODGE_MAX_TICKS + 1];
  uint8_t keep_shell[WSIM_DODGE_MAX_SHELLS];
  uint8_t keep_pill[WSIM_DODGE_MAX_PILLS];
  int kept, dropped;
};

typedef struct {
  const BrainWorldSim *sim;
  const WSimDodgeIn *in;
  int onboat;          /* our tank is on a boat */
  int margin;          /* WSimDodgeIn.margin_wu, or 0 in the run without it */
} WSimDCtx;

static int wsim_dodge_pill_at(const WSimDodgeIn *in, int mx, int my) {
  int i;
  for (i = 0; i < in->n_pills; i++) {
    if (in->pills[i].mx == mx && in->pills[i].my == my) return i;
  }
  return -1;
}

static int wsim_dodge_base_at(const WSimDodgeIn *in, int mx, int my) {
  int i;
  for (i = 0; i < in->n_bases; i++) {
    if (in->bases[i].mx == mx && in->bases[i].my == my) return i;
  }
  return -1;
}

/* The brain's terrain nibble (BrainInfo map: 0 building .. 12 pillbox). */
static int wsim_dodge_nibble(const BrainWorldSim *sim, int mx, int my) {
  if (mx < 0 || my < 0 || mx > 255 || my > 255 || !sim->map) return 10;
  return sim->map[(my << 8) | mx] & 0x0F;
}

/* bolo_map.c mapGetSpeed on what the brain sees. Under a dead pill the
 * brain sees only the pill, so the square plays as road. */
static int wsim_dodge_raw_cap(const WSimDCtx *c, int mx, int my) {
  const BrainRules *r = c->in->rules;
  int p = wsim_dodge_pill_at(c->in, mx, my);
  int b;
  if (p >= 0) {
    if (c->in->pills[p].alive) return MAP_SPEED_TPILLBOX;
    return c->onboat ? (BYTE) r->speed_boat : (BYTE) r->speed_road;
  }
  b = wsim_dodge_base_at(c->in, mx, my);
  if (b >= 0) return c->in->bases[b].tank_ok ? (BYTE) r->speed_refuel_base : 0;
  if (c->onboat) return (BYTE) r->speed_boat;
  switch (wsim_dodge_nibble(c->sim, mx, my)) {
  case 0:  return MAP_SPEED_TBUILDING;
  case 1:  return (BYTE) r->speed_river;
  case 2:  return (BYTE) r->speed_swamp;
  case 3:  return (BYTE) r->speed_crater;
  case 4:  return (BYTE) r->speed_road;
  case 5:  return (BYTE) r->speed_forest;
  case 6:  return (BYTE) r->speed_rubble;
  case 7:  return (BYTE) r->speed_grass;
  case 8:  return MAP_SPEED_THALFBUILDING;
  case 9:  return (BYTE) r->speed_boat;
  case 11: return 0;
  case 12: return MAP_SPEED_TPILLBOX;
  default: return (BYTE) r->speed_deep_sea;
  }
}

/* tank.c tankAccel's cap: the terrain cap with our speed modifier. */
static int wsim_dodge_cap(const WSimDCtx *c, int mx, int my) {
  int raw = wsim_dodge_raw_cap(c, mx, my);
  int d = (raw * tankModPct((unsigned) c->in->mod_speed)) / 100;
  if (raw > 0 && d < 1) d = 1;
  if (d > TANK_MOD_SPEED_CAP_MAX) d = TANK_MOD_SPEED_CAP_MAX;
  return d;
}

/* bolo_map.c mapGetTurnRate on what the brain sees. */
static TURNTYPE wsim_dodge_turn_rate(const WSimDCtx *c, int mx, int my) {
  const BrainRules *r = c->in->rules;
  int p = wsim_dodge_pill_at(c->in, mx, my);
  int b;
  if (p >= 0) {
    if (c->in->pills[p].alive) return MAP_TURN_TPILLBOX;
    return (TURNTYPE) r->turn_road;
  }
  b = wsim_dodge_base_at(c->in, mx, my);
  if (b >= 0) return c->in->bases[b].tank_ok ? (TURNTYPE) r->turn_refuel_base : 0;
  switch (wsim_dodge_nibble(c->sim, mx, my)) {
  case 0:  return MAP_TURN_TBUILDING;
  case 1:  return c->onboat ? (TURNTYPE) r->turn_boat : (TURNTYPE) r->turn_river;
  case 2:  return (TURNTYPE) r->turn_swamp;
  case 3:  return (TURNTYPE) r->turn_crater;
  case 4:  return (TURNTYPE) r->turn_road;
  case 5:  return (TURNTYPE) r->turn_forest;
  case 6:  return (TURNTYPE) r->turn_rubble;
  case 7:  return (TURNTYPE) r->turn_grass;
  case 8:  return MAP_TURN_THALFBUILDING;
  case 9:  return (TURNTYPE) r->turn_boat;
  case 11: return 0;
  case 12: return MAP_TURN_TPILLBOX;
  default: return c->onboat ? (TURNTYPE) r->turn_boat : (TURNTYPE) r->turn_deep_sea;
  }
}

/* bolo_map.c mapGetManSpeed on what the brain sees (LgmManSpeedFn). */
static int wsim_dodge_man_speed(void *ctx, BYTE mx, BYTE my) {
  const WSimDCtx *c = (const WSimDCtx *) ctx;
  const BrainRules *r = c->in->rules;
  int p = wsim_dodge_pill_at(c->in, mx, my);
  int b;
  if (p >= 0) {
    if (c->in->pills[p].alive) return MAP_MANSPEED_TPILLBOX;
    /* man_dead_pill_terrain_speed 0: road; else the terrain under it,
     * which the brain does not see: road as well. */
    return (BYTE) r->man_speed_road;
  }
  b = wsim_dodge_base_at(c->in, mx, my);
  if (b >= 0) return c->in->bases[b].man_ok ? (BYTE) r->man_speed_refuel_base : 0;
  switch (wsim_dodge_nibble(c->sim, mx, my)) {
  case 0:  return MAP_MANSPEED_TBUILDING;
  case 1:  return (BYTE) r->man_speed_river;
  case 2:  return (BYTE) r->man_speed_swamp;
  case 3:  return (BYTE) r->man_speed_crater;
  case 4:  return (BYTE) r->man_speed_road;
  case 5:  return (BYTE) r->man_speed_forest;
  case 6:  return (BYTE) r->man_speed_rubble;
  case 7:  return (BYTE) r->man_speed_grass;
  case 8:  return MAP_MANSPEED_THALFBUILDING;
  case 9:  return (BYTE) r->man_speed_boat;
  case 11: case 12: return 0;
  default: return (BYTE) r->man_speed_deep_sea;
  }
}

/* tank.c tankBuildingCollision on what the brain sees (TankSolidFn). */
static bool wsim_dodge_solid(void *ctx, WORLD fromX, WORLD fromY, WORLD x,
                             WORLD y, bool firstBump, BumpInfo *bumptype) {
  const WSimDCtx *c = (const WSimDCtx *) ctx;
  int mx = x >> 8, my = y >> 8;
  int t = wsim_dodge_nibble(c->sim, mx, my);
  int p, b;
  (void) fromX;
  (void) fromY;
  (void) firstBump;
  (void) bumptype;
  if (t == 0 || t == 8) return TRUE;
  p = wsim_dodge_pill_at(c->in, mx, my);
  if (p >= 0 && c->in->pills[p].alive) return TRUE;
  b = wsim_dodge_base_at(c->in, mx, my);
  if (b >= 0 && !c->in->bases[b].tank_ok) return TRUE;
  return FALSE;
}

/* pillbox.c pillsAimMovesEngine: our tank's predicted step happens. */
static bool wsim_dodge_aim_moves(void *ctx, BYTE mx, BYTE my) {
  return wsim_dodge_raw_cap((const WSimDCtx *) ctx, mx, my) > 0;
}

/* bolo_map.c mapIsPassable for a shell, on the brain's nibble. */
static int wsim_dodge_passable(int t, int onboat) {
  switch (t) {
  case 0: case 5: case 8: case 9: return 0;
  case 1: case 3: case 10:        return 1;
  case 2: case 4: case 6: case 7: return !onboat;
  default:                        return 1;   /* 11 / 12: the lists decide */
  }
}

/* lgm.c lgmBlastCatches: does an explosion at (wx, wy) catch a builder at
 * (lx, ly)? margin: the builder counts as this many WU nearer to a blast on
 * open ground (0 = the engine's test). */
static int wsim_dodge_catches(const WSimDCtx *c, int32_t lx, int32_t ly,
                              int32_t wx, int32_t wy, int square_hit, int margin) {
  double dx = (double) ((long) wx - (long) lx);
  double dy = (double) ((long) wy - (long) ly);
  int mx = (wx >> 8) & 0xFF, my = (wy >> 8) & 0xFF;
  int t = wsim_dodge_nibble(c->sim, mx, my);
  int p = wsim_dodge_pill_at(c->in, mx, my);
  int solid = square_hit || t == 0 || t == 8 ||
              (p >= 0 && c->in->pills[p].alive) ||
              wsim_dodge_base_at(c->in, mx, my) >= 0;
  int on = ((lx >> 8) == mx && (ly >> 8) == my);
  if (margin > 0) {
    double d = sqrt(dx * dx + dy * dy);
    double f = (d > margin) ? (d - margin) / d : 0.0;
    dx *= f;
    dy *= f;
  }
  return hitRulesBuilderCaught(solid != 0, on != 0, dx, dy,
                               c->in->rules->lgm_blast_shape,
                               c->in->rules->pill_range) ? 1 : 0;
}

/* Our tank, kept across ticks as tank.c keeps it. */
typedef struct {
  int32_t x, y;
  TURNTYPE angle;
  SPEEDTYPE speed;
  int resid;
  int first_l, first_r;
  int32_t bump_x, bump_y;
  double slide_x, slide_y, retention;
  int armour, destroyed, obstructed, onboat;
} WSimDTank;

/* tank.c tankTurn, once. */
static void wsim_dodge_turn(WSimDTank *t, TURNTYPE rate, int turn) {
  TURNTYPE amt;
  if (turn < 0) {
    amt = rate;
    if (t->first_l < 6) { t->first_l++; amt /= 8; }
    t->angle -= amt;
    if (t->angle < 0) t->angle = (TURNTYPE) (BRADIANS_MAX + t->angle);
  } else {
    t->first_l = 0;
  }
  if (turn > 0) {
    amt = rate;
    if (t->first_r < 6) { t->first_r++; amt /= 8; }
    t->angle += amt;
    if (t->angle > BRADIANS_MAX) t->angle = (TURNTYPE) (t->angle - BRADIANS_MAX);
  } else {
    t->first_r = 0;
  }
}

static float wsim_dodge_wrap(float d) {
  while (d > 128.0f) d -= 256.0f;
  while (d <= -128.0f) d += 256.0f;
  return d;
}

/* One tankUpdate of our tank with the keys held: tankTurn (on the keys
 * tick and the game tick), tankAccel, then tankMoveUnified Steps 2-4.
 * want >= 0 (the plan) stops a turn at that heading. */
static void wsim_dodge_tank_tick(const WSimDCtx *c, WSimDTank *t, int turn,
                                 int accel, float want) {
  const BrainRules *r = c->in->rules;
  int bmx = (t->x >> 8) & 0xFF, bmy = (t->y >> 8) & 0xFF;
  int accelPct = tankModPct((unsigned) c->in->mod_accel);
  TURNTYPE rate = wsim_dodge_turn_rate(c, bmx, bmy) *
                  tankModPct((unsigned) c->in->mod_turn) / 100;
  int k, xa = 0, ya = 0, moved = 0;
  WORLD obsMask = r->tank_collision_mac ? 0xFFF8 : TANK_GRID_MASK;
  WORLD sx = (WORLD) ((WORLD) t->x & obsMask), sy = (WORLD) ((WORLD) t->y & obsMask);
  if (t->destroyed) return;
  for (k = 0; k < 2; k++) {
    TURNTYPE before = t->angle;
    wsim_dodge_turn(t, rate, turn);
    if (want >= 0.0f && turn != 0) {
      /* The plan's steering stops at the heading it wants. */
      float d0 = wsim_dodge_wrap(want - before);
      float d1 = wsim_dodge_wrap(want - t->angle);
      if ((d0 >= 0.0f) != (d1 >= 0.0f) || d1 == 0.0f) {
        t->angle = want;
        turn = 0;
      }
    }
  }
  {
    /* tank.c tankAccel. */
    int displace = wsim_dodge_cap(c, bmx, bmy);
    SPEEDTYPE terrainDecel = (SPEEDTYPE) (r->tank_decel_rate * accelPct / 100);
    SPEEDTYPE slowKeyRate = (SPEEDTYPE) (r->tank_brake_rate * accelPct / 100);
    if (accel < 0 || t->speed > displace) {
      SPEEDTYPE sub = t->speed;
      if (t->speed > displace) sub = (SPEEDTYPE) (t->speed - terrainDecel);
      if (accel < 0) sub -= slowKeyRate;
      if (sub > t->speed) {
        t->speed = 0;
      } else {
        t->speed = sub;
        if (t->speed < 0) t->speed = 0;
      }
    } else if (t->speed < displace && accel > 0) {
      t->speed += r->tank_accel_rate * accelPct / 100;
      if (t->speed > displace) t->speed = (SPEEDTYPE) displace;
    }
  }
  /* Step 2: the move on the 16-way heading. */
  t->resid = (BYTE) (t->resid + (BYTE) t->speed);
  if (t->resid >= r->tank_min_move) {
    utilCalcDistance(&xa, &ya, (TURNTYPE) utilGet16Dir(t->angle), t->resid);
    t->x = (WORLD) (t->x + xa);
    t->y = (WORLD) (t->y + ya);
    moved = 1;
    t->resid = 0;
  }
  /* Step 3: the push. */
  t->x = (WORLD) (t->x + tankBumpStep(t->bump_x));
  t->y = (WORLD) (t->y + tankBumpStep(t->bump_y));
  t->bump_x = tankBumpDecay(t->bump_x, r->tank_bump_decay_shift);
  t->bump_y = tankBumpDecay(t->bump_y, r->tank_bump_decay_shift);
  if (t->slide_x != 0 || t->slide_y != 0) {
    t->x = (WORLD) (t->x + tankStepSlide(&t->slide_x, t->retention));
    t->y = (WORLD) (t->y + tankStepSlide(&t->slide_y, t->retention));
  }
  /* Step 4: the building nudge and the wall glide. */
  {
    WORLD nx = (WORLD) t->x, ny = (WORLD) t->y;
    BumpInfo bt = tankNudgeAndGlide(r->tank_collision_mac != 0,
                                    (int) r->tank_hit_radius,
                                    r->tank_wall_glide, t->angle,
                                    (int) r->tank_nudge_iterations,
                                    xa, ya, &nx, &ny,
                                    wsim_dodge_solid, (void *) c);
    t->x = nx;
    t->y = ny;
    if (moved) {
      t->obstructed = (bt & BumpInfo_SolidWall) &&
                      ((nx & obsMask) == sx) && ((ny & obsMask) == sy);
    }
  }
}

/* The plan's keys this tick: steer at the waypoint with the turn speed cap
 * (wsim_set_turn_cap), and the brake once the path is done. */
static void wsim_dodge_plan_keys(const WSimDCtx *c, const WSimDTank *t,
                                 int *idx, int *turn, int *accel,
                                 float *want) {
  const WSimDodgeIn *in = c->in;
  while (*idx < in->n_path &&
         ((t->x >> 8) & 0xFF) == in->path[*idx].mx &&
         ((t->y >> 8) & 0xFF) == in->path[*idx].my) {
    (*idx)++;
  }
  if (*idx >= in->n_path) {
    *turn = 0;
    *accel = -1;
    *want = -1.0f;
    return;
  }
  {
    int dx = (in->path[*idx].mx << 8) + 128, dy = (in->path[*idx].my << 8) + 128;
    float w = (float) utilCalcAngle((WORLD) t->x, (WORLD) t->y, (WORLD) dx, (WORLD) dy);
    float diff = wsim_dodge_wrap(w - t->angle);
    int bmx = (t->x >> 8) & 0xFF, bmy = (t->y >> 8) & 0xFF;
    float top = (float) wsim_dodge_cap(c, bmx, bmy);
    *turn = diff < 0.0f ? -1 : (diff > 0.0f ? 1 : 0);
    *want = w;
    if (in->turn_cap_base > 0.0f && fabsf(diff) > in->turn_cap_start) {
      float f = (fabsf(diff) - in->turn_cap_start) / WSIM_TURN_CAP_RAMP;
      float cap;
      if (f > 1.0f) f = 1.0f;
      cap = in->turn_cap_base * (1.0f - f);
      if (cap < in->turn_cap_floor) cap = in->turn_cap_floor;
      if (cap < top) {
        *accel = (t->speed > cap + 1.0f) ? -1 : (t->speed < cap ? 1 : 0);
        return;
      }
    }
    *accel = 1;
  }
}

/* shells.c shellsCalcCollision after one shellAdvance1Tick: 0 = flies on,
 * else WSIM_DODGE_HOW_*. *square_hit as the engine sets it; *our_hit: the
 * shell hit our tank. */
static int wsim_dodge_shell_hits(const WSimDCtx *c, const WSimDShell *s,
                                 int32_t nx, int32_t ny,
                                 int32_t our_x, int32_t our_y, int our_live,
                                 int *square_hit, int *our_hit) {
  const WSimDodgeIn *in = c->in;
  int mx = (nx >> 8) & 0xFF, my = (ny >> 8) & 0xFF;
  int p = wsim_dodge_pill_at(in, mx, my);
  int b, i, best = 256, who = -1;
  WORLD R = (WORLD) in->rules->tank_hit_radius;
  *square_hit = 0;
  *our_hit = 0;
  /* A live pill (not the pill that fired it). */
  if (p >= 0 && in->pills[p].alive && s->pill != p) {
    *square_hit = 1;
    return WSIM_DODGE_HOW_PILL;
  }
  /* The tanks in player order, never the one that fired it. */
  if (our_live && s->owner != in->player &&
      utilIsTankHit((WORLD) our_x, (WORLD) our_y, 0, (WORLD) nx, (WORLD) ny, 0, R)) {
    best = in->player;
    who = -2;
  }
  for (i = 0; i < in->n_tanks; i++) {
    const WSimDodgeTank *o = &in->tanks[i];
    if (o->player == s->owner || o->player >= best) continue;
    if (utilIsTankHit((WORLD) o->x, (WORLD) o->y, 0, (WORLD) nx, (WORLD) ny, 0, R)) {
      best = o->player;
      who = i;
    }
  }
  if (who == -2) { *our_hit = 1; return WSIM_DODGE_HOW_TANK; }
  if (who >= 0) return WSIM_DODGE_HOW_TANK_P;
  b = wsim_dodge_base_at(in, mx, my);
  if (b >= 0) {
    if (s->onboat || in->bases[b].stops[s->base_class & 3]) return WSIM_DODGE_HOW_BASE;
    return 0;
  }
  {
    int t = wsim_dodge_nibble(c->sim, mx, my);
    if (!wsim_dodge_passable(t, s->onboat)) {
      *square_hit = (t != 4);
      return WSIM_DODGE_HOW_WALL;
    }
  }
  return 0;
}

static void wsim_dodge_add_shell(struct WSimDodgeRun *run, const BrainRules *r,
                                 int32_t x, int32_t y, float angle, int len,
                                 uint8_t owner, uint8_t pill, uint8_t onboat,
                                 uint8_t base_class, uint8_t src, int32_t id,
                                 int fire_tick) {
  WSimDShell *s;
  if (run->n >= WSIM_DODGE_LIVE_MAX) return;
  s = &run->sh[run->n++];
  memset(s, 0, sizeof(*s));
  s->x = x; s->y = y; s->angle = angle; s->len = len;
  s->owner = owner; s->pill = pill; s->onboat = onboat;
  s->base_class = base_class; s->src = src; s->id = id;
  s->fire_tick = fire_tick;
  utilCalcDistanceHP(&s->xstep, &s->ystep, (TURNTYPE) angle, (int) r->shell_speed);
}

/* pillsUpdate's shot: pillsAimCore at our tank as it was after tick
 * aim_tick, spawned as shellsAddItem spawns it. */
static int wsim_dodge_fire(const WSimDCtx *c, struct WSimDodgeRun *run, int pi,
                           int fire_tick, int aim_tick, uint8_t src) {
  const BrainRules *r = c->in->rules;
  const WSimDodgePill *p = &c->in->pills[pi];
  PillAimRules ar;
  WORLD px = (WORLD) ((p->mx << 8) + MAP_SQUARE_MIDDLE);
  WORLD py = (WORLD) ((p->my << 8) + MAP_SQUARE_MIDDLE);
  WORLD sx, sy;
  TURNTYPE dir;
  int n0 = run->n;
  ar.aim_mac = (int) r->pill_aim_mac;
  ar.massage_range = (int) r->pill_massage_range;
  ar.massage_cosine = r->pill_massage_cosine;
  ar.aim_iterations = (int) r->pill_aim_iterations;
  ar.shell_speed = (int) r->shell_speed;
  ar.shell_start_add = (int) r->shell_start_add;
  ar.tank_hit_radius = (int) r->tank_hit_radius;
  dir = pillsAimCore(&ar, px, py, (WORLD) run->tx[aim_tick], (WORLD) run->ty[aim_tick],
                     (TURNTYPE) utilGet16Dir(run->tang[aim_tick]),
                     (BYTE) run->tspd[aim_tick], run->tobs[aim_tick] != 0,
                     wsim_dodge_aim_moves, (void *) c);
  shellSpawnPos(px, py, dir, (int) r->shell_speed, (int) r->shell_start_add, &sx, &sy);
  wsim_dodge_add_shell(run, r, sx, sy, dir,
                       shellLifeTicks(r->pill_fire_length, (int) r->shell_life,
                                      (int) r->shell_start_add),
                       0xFF, (uint8_t) pi, 0, WSIM_DODGE_BASE_PILL, src, p->id,
                       fire_tick);
  return run->n > n0;
}

static double wsim_dodge_seg_dist(double ax, double ay, double bx, double by,
                                  double px, double py) {
  double vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy, u = 0.0;
  if (l2 > 0.0) {
    u = ((px - ax) * vx + (py - ay) * vy) / l2;
    if (u < 0.0) u = 0.0; else if (u > 1.0) u = 1.0;
  }
  vx = ax + u * vx - px;
  vy = ay + u * vy - py;
  return sqrt(vx * vx + vy * vy);
}

/* The reach filter: rules-only bounds on how far our builder, our tank and
 * a shell can get over the horizon h (the run's clamped horizon). */
static void wsim_dodge_filter(const WSimDodgeIn *in, int h,
                              struct WSimDodgeRun *run) {
  const BrainRules *r = in->rules;
  int i, man_max = 0, cap_max = 0;
  int man[10], spd[10];
  double man_reach, tank_reach, tank_move, blast;
  man[0] = r->man_speed_road; man[1] = r->man_speed_grass; man[2] = r->man_speed_forest;
  man[3] = r->man_speed_river; man[4] = r->man_speed_swamp; man[5] = r->man_speed_crater;
  man[6] = r->man_speed_rubble; man[7] = r->man_speed_boat; man[8] = r->man_speed_deep_sea;
  man[9] = r->man_speed_refuel_base;
  spd[0] = r->speed_road; spd[1] = r->speed_grass; spd[2] = r->speed_forest;
  spd[3] = r->speed_river; spd[4] = r->speed_swamp; spd[5] = r->speed_crater;
  spd[6] = r->speed_rubble; spd[7] = r->speed_boat; spd[8] = r->speed_deep_sea;
  spd[9] = r->speed_refuel_base;
  for (i = 0; i < 10; i++) {
    int d = ((BYTE) spd[i] * tankModPct((unsigned) in->mod_speed)) / 100;
    if (d > TANK_MOD_SPEED_CAP_MAX) d = TANK_MOD_SPEED_CAP_MAX;
    if ((BYTE) man[i] > man_max) man_max = (BYTE) man[i];
    if (d > cap_max) cap_max = d;
  }
  /* A blast reaches his whole square on a solid square (its far corner),
   * and at most the pill_range rule on open ground. */
  blast = sqrt(2.0) * WSIM_WU_PER_TILE;
  if (r->pill_range > blast) blast = r->pill_range;
  if (in->margin_wu > 0) blast += in->margin_wu;
  man_reach = (double) man_max * h + blast;
  for (i = 0; i < in->go_n; i++) {
    /* His walk out: each of its places, then his walk from there. */
    double dx = (double) in->go_x[i] - in->man_x, dy = (double) in->go_y[i] - in->man_y;
    double d = sqrt(dx * dx + dy * dy) + (double) man_max * h + blast;
    if (d > man_reach) man_reach = d;
  }
  /* Our tank: its top speed, the largest push a hit gives in one tick
   * (tank_slide_step and the armour bonus) and the nudge out of a wall
   * (tank_hit_radius), each tick. */
  tank_move = (double) (cap_max + r->tank_slide_step + r->tank_slide_armour_bonus +
                        r->tank_hit_radius) * h;
  tank_reach = tank_move + r->tank_hit_radius + blast;
  run->kept = 0;
  run->dropped = 0;
  for (i = 0; i < in->n_shells && i < WSIM_DODGE_MAX_SHELLS; i++) {
    const WSimDodgeShell *s = &in->shells[i];
    int moves = (s->life >= 0 && s->life < h) ? s->life : h;
    int ex, ey;
    double dm, dt;
    utilCalcDistance(&ex, &ey, (TURNTYPE) s->angle, (int) r->shell_speed * moves);
    dm = wsim_dodge_seg_dist(s->x, s->y, s->x + ex, s->y + ey, in->man_x, in->man_y);
    dt = wsim_dodge_seg_dist(s->x, s->y, s->x + ex, s->y + ey, in->tank_x, in->tank_y);
    run->keep_shell[i] = (uint8_t) (dm <= man_reach || dt <= tank_reach);
    if (run->keep_shell[i]) run->kept++; else run->dropped++;
  }
  for (i = 0; i < in->n_pills && i < WSIM_DODGE_MAX_PILLS; i++) {
    const WSimDodgePill *p = &in->pills[i];
    double dx = (double) ((p->mx << 8) + MAP_SQUARE_MIDDLE) - in->tank_x;
    double dy = (double) ((p->my << 8) + MAP_SQUARE_MIDDLE) - in->tank_y;
    if (!p->fires || !p->alive) { run->keep_pill[i] = 0; continue; }
    /* A pill fires only at our tank within pill_range. */
    run->keep_pill[i] = (uint8_t) (sqrt(dx * dx + dy * dy) <= r->pill_range + tank_move);
    if (run->keep_pill[i]) run->kept++; else run->dropped++;
  }
}

/* A shell's end: the blast against our builder. A pill's shell catches
 * him where he is now; a tank's shell where he was 1 .. rewind_max ticks
 * ago (its owner's input delay, which the brain does not see). */
static int wsim_dodge_blast(const WSimDCtx *c, const struct WSimDodgeRun *run,
                            const WSimDShell *s, int e, int how,
                            int32_t bx, int32_t by, int sq, WSimDodgeOut *out) {
  int rw, r0 = (s->owner == 0xFF) ? 0 : 1;
  int r1 = (s->owner == 0xFF) ? 0 : c->in->rewind_max;
  int margin = (how == WSIM_DODGE_HOW_EXPIRY) ? c->margin : 0;
  for (rw = r0; rw <= r1; rw++) {
    int at = e - rw < 0 ? 0 : e - rw;
    if (!run->mout[at]) continue;
    if (wsim_dodge_catches(c, run->mx[at], run->my[at], bx, by, sq, margin)) {
      out->dead = 1;
      out->tick = e;
      out->how = how;
      out->src = s->src;
      out->src_id = s->id;
      out->fire_tick = s->fire_tick;
      out->rewind = rw;
      out->blast_x = bx; out->blast_y = by;
      out->man_x = run->mx[at]; out->man_y = run->my[at];
      out->ticks = e;
      return 1;
    }
  }
  return 0;
}

static int wsim_dodge_run(BrainWorldSim *sim, const WSimDodgeIn *in,
                          const WSimDodgeCand *cand, int margin,
                          WSimDodgeOut *out) {
  struct WSimDodgeRun *run;
  const BrainRules *r;
  WSimDCtx c;
  WSimDTank t;
  int h, e, i, path_idx = 0;
  int phase, dwell, man_home = 0, dmg;
  WORLD lx, ly;
  BYTE bless_x, bless_y;
  int16_t pr[WSIM_DODGE_MAX_PILLS];
  uint8_t pjs[WSIM_DODGE_MAX_PILLS];
  /* Late ghosts: a pill's shot tried 1 .. jitter_down ticks after it. */
  struct { int pill; int tick; } late[256];
  int n_late = 0;

  if (!sim || !in || !cand || !out || !in->rules) return 0;
  memset(out, 0, sizeof(*out));
  out->tick = -1;
  if (!sim->dodge) {
    sim->dodge = (struct WSimDodgeRun *) calloc(1, sizeof(struct WSimDodgeRun));
    if (!sim->dodge) return 0;
  }
  run = sim->dodge;
  r = in->rules;
  h = in->horizon;
  if (h > WSIM_DODGE_MAX_TICKS) h = WSIM_DODGE_MAX_TICKS;
  if (h < 1) return 0;
  c.sim = sim;
  c.in = in;
  c.onboat = in->tank_onboat;
  c.margin = margin;

  /* One shell's price on our tank: tank.c tankDamageAmount with a dealt
   * of 100 (a pill, or a tank whose modifier the brain does not see). */
  dmg = (int) (((int64_t) r->shell_damage * 100 *
                tankModPct((unsigned) in->mod_taken) * 100 + 500000) / 1000000);
  if (dmg > 255) dmg = 255;

  wsim_dodge_filter(in, h, run);

  memset(&t, 0, sizeof(t));
  t.x = in->tank_x; t.y = in->tank_y;
  t.angle = (TURNTYPE) in->tank_dir;
  t.speed = (SPEEDTYPE) in->tank_speed / 4.0f;
  t.armour = in->tank_armour;
  t.destroyed = in->tank_armour <= 0;
  t.onboat = in->tank_onboat;
  run->tx[0] = t.x; run->ty[0] = t.y; run->tang[0] = t.angle;
  run->tspd[0] = t.speed; run->tobs[0] = 0;

  lx = (WORLD) in->man_x; ly = (WORLD) in->man_y;
  bless_x = in->bless_x; bless_y = in->bless_y;
  phase = in->phase;
  dwell = in->dwell_left;
  run->mx[0] = lx; run->my[0] = ly; run->mout[0] = 1;

  /* The engine's list holds the newest shell first; the run steps from
   * the end of sh[] down, so the oldest goes in first. */
  run->n = 0;
  for (i = in->n_shells - 1; i >= 0; i--) {
    const WSimDodgeShell *s = &in->shells[i];
    if (i >= WSIM_DODGE_MAX_SHELLS || !run->keep_shell[i]) continue;
    wsim_dodge_add_shell(run, r, s->x, s->y, s->angle, s->life, s->owner,
                         s->pill, s->onboat, s->base_class, WSIM_DODGE_SRC_AIR,
                         s->id, 0);
  }
  for (i = 0; i < in->n_pills && i < WSIM_DODGE_MAX_PILLS; i++) {
    const WSimDodgePill *p = &in->pills[i];
    double amt;
    int R = p->reload;
    WORLD px = (WORLD) ((p->mx << 8) + MAP_SQUARE_MIDDLE);
    WORLD py = (WORLD) ((p->my << 8) + MAP_SQUARE_MIDDLE);
    /* pillbox.c pillsUpdate: the reload counts up whether a tank is in
     * range or not, and justSeen is cleared only on a ready tick with no
     * target. A pill still reloading has fired or first seen a tank since
     * (both set justSeen), so it fires on its first ready tick in range. A
     * ready pill has justSeen only while our tank is in its range now. */
    pr[i] = (int16_t) (R - p->wait < 0 ? 0 : R - p->wait);
    pjs[i] = (uint8_t) (p->wait > 1 ||
                        (!t.destroyed &&
                         utilIsItemInRange(px, py, (WORLD) t.x, (WORLD) t.y,
                                           (WORLD) r->pill_range, &amt)));
  }

  for (e = 1; e <= h; e++) {
    int turn = cand->turn, accel = cand->accel;
    float want = -1.0f;

    /* 1. tankUpdate. */
    if (cand->plan) wsim_dodge_plan_keys(&c, &t, &path_idx, &turn, &accel, &want);
    wsim_dodge_tank_tick(&c, &t, turn, accel, want);
    run->tx[e] = t.x; run->ty[e] = t.y; run->tang[e] = t.angle;
    run->tspd[e] = t.speed; run->tobs[e] = (uint8_t) t.obstructed;

    /* 2. lgmUpdate: our builder. */
    if (!man_home) {
      if (phase == WSIM_DODGE_GO) {
        if (e <= in->go_n) {
          lx = (WORLD) in->go_x[e - 1];
          ly = (WORLD) in->go_y[e - 1];
        }
        if (e >= in->go_n) phase = WSIM_DODGE_DWELL;
      } else if (phase == WSIM_DODGE_DWELL) {
        if (--dwell <= 0) phase = WSIM_DODGE_BACK;
      } else if (!t.destroyed && t.x != 0 && t.y != 0) {
        /* lgm.c lgmReturn (lgmCheckTankBoat, then lgmReturnStepCore). */
        int off = r->lgm_boat_return_offset;
        int dx = t.x - lx, dy = t.y - ly;
        bool boat = t.onboat && (dx < 0 ? -dx : dx) < off && (dy < 0 ? -dy : dy) < off;
        TURNTYPE ang = utilCalcAngle(lx, ly, (WORLD) t.x, (WORLD) t.y);
        BYTE obs = 0;
        int tol = r->lgm_return_tolerance;
        /* C.BUILDER_SIM_STUCK_BLESS: no blessed square, and his own square
         * has man speed 0 (the wall he built): bless it, so he walks off it
         * at the refuel base speed as from the engine's blessed job square. */
        if (in->stuck_bless && bless_x == 0 && bless_y == 0 && !boat) {
          BYTE smx = (BYTE) (lx >> 8), smy = (BYTE) (ly >> 8);
          if (wsim_dodge_man_speed((void *) &c, smx, smy) <= 0) {
            bless_x = smx;
            bless_y = smy;
          }
        }
        lgmReturnStepCore(&lx, &ly, &bless_x, &bless_y, ang, boat,
                          (int) r->man_speed_refuel_base,
                          wsim_dodge_man_speed, (void *) &c, &obs);
        if ((int) lx - t.x >= -tol && (int) lx - t.x <= tol &&
            (int) ly - t.y >= -tol && (int) ly - t.y <= tol) {
          man_home = 1;
        }
      }
    }
    run->mx[e] = lx; run->my[e] = ly; run->mout[e] = (uint8_t) !man_home;

    /* 3. pillsUpdate. */
    for (i = 0; i < in->n_pills && i < WSIM_DODGE_MAX_PILLS; i++) {
      const WSimDodgePill *p = &in->pills[i];
      double amt;
      WORLD px, py;
      if (!run->keep_pill[i]) continue;
      if (pr[i] < p->reload) pr[i]++;
      if (pr[i] < p->reload) continue;
      px = (WORLD) ((p->mx << 8) + MAP_SQUARE_MIDDLE);
      py = (WORLD) ((p->my << 8) + MAP_SQUARE_MIDDLE);
      if (t.destroyed ||
          !utilIsItemInRange(px, py, (WORLD) t.x, (WORLD) t.y, (WORLD) r->pill_range, &amt)) {
        pjs[i] = 0;
        continue;
      }
      if (pjs[i]) {
        int j;
        wsim_dodge_fire(&c, run, i, e, e, WSIM_DODGE_SRC_PILL);
        for (j = 1; j <= in->jitter_down; j++) {
          /* Early: fired j ticks before, at our tank then, and j moves
           * on by now. */
          int at = e - j < 0 ? 0 : e - j;
          if (wsim_dodge_fire(&c, run, i, e - j, at, WSIM_DODGE_SRC_GHOST)) {
            WSimDShell *g = &run->sh[run->n - 1];
            int m, gone = 0;
            for (m = 0; m < j && g->len != 0; m++) {
              WORLD gx = (WORLD) g->x, gy = (WORLD) g->y;
              int sq, oh, tk = at + m + 1 > e ? e : at + m + 1;
              shellAdvance1Tick(&gx, &gy, &g->xacc, &g->yacc, g->xstep, g->ystep);
              if (wsim_dodge_shell_hits(&c, g, gx, gy, run->tx[tk], run->ty[tk],
                                        !t.destroyed, &sq, &oh)) {
                gone = 1;
                break;
              }
              g->x = gx; g->y = gy;
              if (g->len > 0) g->len--;
            }
            if (gone) run->n--;
          }
          if (n_late < (int) (sizeof(late) / sizeof(late[0])) && e + j <= h) {
            late[n_late].pill = i;
            late[n_late].tick = e + j;
            n_late++;
          }
        }
      }
      pjs[i] = 1;
      pr[i] = 0;
    }
    for (i = 0; i < n_late; i++) {
      if (late[i].tick == e) {
        wsim_dodge_fire(&c, run, late[i].pill, e, e, WSIM_DODGE_SRC_GHOST);
      }
    }

    /* 4. shellsUpdate, the newest shell first. */
    for (i = run->n - 1; i >= 0; i--) {
      WSimDShell *s = &run->sh[i];
      int how, sq = 0, oh = 0;
      int32_t bx, by;
      if (s->len == 0) {
        /* Its life is spent: it ends where it is (shells.c expiry). */
        how = WSIM_DODGE_HOW_EXPIRY;
        bx = s->x; by = s->y;
      } else {
        WORLD nx = (WORLD) s->x, ny = (WORLD) s->y;
        shellAdvance1Tick(&nx, &ny, &s->xacc, &s->yacc, s->xstep, s->ystep);
        how = wsim_dodge_shell_hits(&c, s, nx, ny, t.x, t.y, !t.destroyed, &sq, &oh);
        bx = nx; by = ny;
        if (!how) {
          s->x = nx; s->y = ny;
          if (s->len > 0) s->len--;
          continue;
        }
      }
      if (oh && s->src != WSIM_DODGE_SRC_GHOST) {
        /* tank.c tankIsTankHitAtPosition: the damage, then the push on a
         * tank that lives; a new hit replaces the push. */
        int before = t.armour;
        out->hits++;
        out->damage += (dmg < before ? dmg : before);
        t.armour -= dmg;
        if (t.onboat) { t.onboat = 0; c.onboat = 0; t.speed = 0; }
        if (t.armour <= 0) {
          t.armour = 0;
          t.destroyed = 1;
        } else {
          TankPush push;
          tankKnockbackPush((int) r->tank_slide_mac, (int) r->tank_slide_step,
                            (int) r->tank_full_armour, (int) r->tank_slide_armour_bonus,
                            (int) r->tank_bump_decay_shift, (TURNTYPE) s->angle,
                            (BYTE) before, &push);
          t.bump_x = push.bumpX; t.bump_y = push.bumpY;
          t.slide_x = push.slideX; t.slide_y = push.slideY;
          t.retention = push.slideRetention;
        }
      }
      if (wsim_dodge_blast(&c, run, s, e, how, bx, by, sq, out)) return 1;
      /* The shell is gone; the ones after it were stepped already. */
      memmove(&run->sh[i], &run->sh[i + 1], (size_t) (run->n - i - 1) * sizeof(WSimDShell));
      run->n--;
    }
    out->ticks = e;
  }
  return 1;
}

int brainWorldSimDodge(BrainWorldSim *sim, const WSimDodgeIn *in,
                       const WSimDodgeCand *cand, WSimDodgeOut *out) {
  return wsim_dodge_run(sim, in, cand, in ? in->margin_wu : 0, out);
}

/* Our tank after ticks 1 .. n of the last brainWorldSimDodge run (n no
 * more than the ticks it ran: WSimDodgeOut.ticks). */
int brainWorldSimDodgeTrack(const BrainWorldSim *sim, int n, int32_t *wx, int32_t *wy) {
  int i;
  if (!sim || !sim->dodge) return 0;
  if (n > WSIM_DODGE_MAX_TICKS) n = WSIM_DODGE_MAX_TICKS;
  for (i = 0; i < n; i++) {
    wx[i] = sim->dodge->tx[i + 1];
    wy[i] = sim->dodge->ty[i + 1];
  }
  return n;
}

int brainWorldSimDodgeManTrack(const BrainWorldSim *sim, int n, int32_t *wx, int32_t *wy) {
  int i;
  if (!sim || !sim->dodge) return 0;
  if (n > WSIM_DODGE_MAX_TICKS) n = WSIM_DODGE_MAX_TICKS;
  for (i = 0; i < n; i++) {
    wx[i] = sim->dodge->mx[i + 1];
    wy[i] = sim->dodge->my[i + 1];
  }
  return n;
}

int brainWorldSimDodgeKept(const BrainWorldSim *sim, int *kept, int *dropped) {
  if (!sim || !sim->dodge) return 0;
  if (kept) *kept = sim->dodge->kept;
  if (dropped) *dropped = sim->dodge->dropped;
  return 1;
}

int brainWorldSimDodgeChoose(const WSimDodgeOut *outs, int n_run,
                             int plan_fallback, int *rule) {
  int i, pick = -1, best_dmg = 0, best_tick = -1;
  /* The clean input with the least damage, the first on a tie. */
  for (i = 1; i < n_run; i++) {
    if (!outs[i].dead && (pick < 0 || outs[i].damage < best_dmg)) {
      pick = i;
      best_dmg = outs[i].damage;
    }
  }
  if (pick >= 0) {
    *rule = WSIM_DODGE_RULE_CLEAN;
    return pick;
  }
  /* None clean: the latest kill, the first on a tie. With plan_fallback
   * the plan's kill is the mark to beat: an input that dies no later than
   * the plan is no better, so the plan is kept. */
  if (plan_fallback) best_tick = outs[0].tick;
  for (i = 1; i < n_run; i++) {
    if (outs[i].tick > best_tick) {
      pick = i;
      best_tick = outs[i].tick;
    }
  }
  *rule = (plan_fallback && pick < 0) ? WSIM_DODGE_RULE_KEEP
                                      : WSIM_DODGE_RULE_LATEST;
  return pick;
}

int brainWorldSimDodgePick(BrainWorldSim *sim, const WSimDodgeIn *in,
                           const WSimDodgeCand *cands, int n_cands,
                           WSimDodgeOut *outs, int *n_run, int *rule,
                           int *kept, int *dropped) {
  int i, pick;
  *n_run = 0;
  *rule = WSIM_DODGE_RULE_PLAN;
  if (kept) *kept = 0;
  if (dropped) *dropped = 0;
  if (n_cands < 1) return -1;
  if (!brainWorldSimDodge(sim, in, &cands[0], &outs[0])) return -1;
  *n_run = 1;
  brainWorldSimDodgeKept(sim, kept, dropped);
  if (!outs[0].dead) return -1;
  for (i = 1; i < n_cands; i++) {
    if (!brainWorldSimDodge(sim, in, &cands[i], &outs[i])) break;
    *n_run = i + 1;
  }
  pick = brainWorldSimDodgeChoose(outs, *n_run, in->plan_fallback, rule);
  if (in->margin_wu <= 0 || *rule == WSIM_DODGE_RULE_CLEAN) return pick;
  /* No input clears the margin: a near miss is still better than a kill,
   * so the engine's own reach decides, the plan first. */
  *rule = WSIM_DODGE_RULE_PLAN;
  *n_run = 0;
  for (i = 0; i < n_cands; i++) {
    if (!wsim_dodge_run(sim, in, &cands[i], 0, &outs[i])) break;
    *n_run = i + 1;
    if (i == 0 && !outs[0].dead) return -1;
  }
  if (*n_run < 1) return -1;
  return brainWorldSimDodgeChoose(outs, *n_run, in->plan_fallback, rule);
}
