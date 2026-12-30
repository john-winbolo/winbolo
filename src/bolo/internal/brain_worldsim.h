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
 *Filename:      brain_worldsim.h
 *Author:        John Morrison
 *Purpose:
 *  C-accelerated forward state simulator for Lua brains.
 *  Predicts armor damage, pill anger escalation, and LGM
 *  survival along a candidate path. Each brain instance
 *  gets its own BrainWorldSim with isolated state.
 *  No per-run malloc — all arrays are pre-allocated.
 *********************************************************/

#ifndef BRAIN_WORLDSIM_H
#define BRAIN_WORLDSIM_H

#include "global.h"
#include "brain.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BRAINWORLDSIM_TYPEDEF
#define BRAINWORLDSIM_TYPEDEF
typedef struct BrainWorldSim BrainWorldSim;
#endif

#define WSIM_MAX_PILLS   16
#define WSIM_MAX_TANKS    8
#define WSIM_MAX_PATH   256
/* Ticks of our tank's track a run records (C.LGM_SHELL_HULL_TRACK): the
 * longest shell flight, 63 moves and the expiry tick after them. */
#define WSIM_TRACK_MAX   64
/* Ticks of the track a run keeps for the builder pill shot prediction
 * (C.BUILDER_HOLD_UNDER_PILL_FIRE, wsim_our_track_long): the whole builder
 * trip. The longest trip seen in the p1 arena was 274 brain ticks; 288
 * adds the lag shift at 250 ms RTT (13 ticks) and one tick. Only that
 * reader asks for more than WSIM_TRACK_MAX; the run itself is unchanged. */
#define WSIM_TRACK_LONG_MAX 288
/* Shell speed, WU a sim tick (the classic rule): the real turn model's
 * push delay (a shell pushes our tank when it lands). */
/* (The shell speed is BrainWorldSim.shell_speed, the shell_speed rule.) */

typedef struct {
  uint8_t  mx, my;
  uint8_t  health;          /* 0-15 */
  uint8_t  owner;           /* player id, 0xFF = neutral */
  uint8_t  pill_id;         /* original pill index for result mapping */
  uint8_t  speed;           /* current fire interval (6..100 ticks) */
  uint8_t  cooldown;        /* ticks of speed-halving chain remaining */
  uint8_t  just_seen;       /* first-sight delay flag */
  uint16_t reload;          /* ticks since last shot (fires when reload >= speed) */
  uint16_t shots_at_us;     /* output: shots fired at our tank */
} WSimPill;

typedef struct {
  int32_t  wx, wy;          /* world coordinates (0..65535) */
  uint8_t  direction;       /* bolo angle 0-255 */
  uint8_t  speed;           /* WU/tick */
  uint8_t  is_ours;
  uint8_t  owner;
  int16_t  armour;          /* signed for death detection */
  float    slide_vx;        /* knockback X velocity (WU/tick) */
  float    slide_vy;        /* knockback Y velocity (WU/tick) */
  /* The game's WinBolo push (tank.c bumpX/bumpY, 512ths of a WU), used
   * instead of slide_vx/vy while drive_while_sliding is on. */
  int32_t  bump_x;
  int32_t  bump_y;
} WSimTank;

typedef struct {
  uint8_t mx, my;
} WSimPathPoint;

typedef struct {
  int32_t  wx, wy;          /* current world position (0..65535) */
  int32_t  dest_wx, dest_wy;/* destination world position */
  int16_t  dispatch_tick;   /* sim tick when LGM is spawned from tank */
  uint8_t  active;          /* 0=not dispatched yet, 1=walking, 2=arrived, 3=dead */
  uint8_t  speed;           /* WU/tick (~4) */
} WSimLGM;

#define WSIM_MAX_HITS 64

typedef struct {
  int16_t  mx, my;            /* map tile where hit occurred */
  int16_t  armour_after;      /* armour remaining after this hit */
  int16_t  tick;              /* sim tick of the hit */
  uint8_t  pill_idx;          /* which pill fired (index into sim pills) */
} WSimHitRecord;

typedef struct {
  int16_t  armour_remaining;
  int16_t  damage_taken;
  int16_t  damage_during_dwell; /* subset of damage_taken suffered while the
                                 * tank was stationary at its destination
                                 * (see BrainWorldSim::dwell_ticks).
                                 * Always 0 when dwell_ticks is 0 — a
                                 * no-dwell run has no parked ticks at all. */
  int16_t  ticks_simulated;
  int16_t  arrival_tick;      /* when tank reached destination, or -1 */
  uint8_t  killed;            /* did armor reach 0? */
  /* The run stopped because it ran out of ticks (max_ticks reached, or the
   * cooperative abort flag fired) rather than reaching a natural end.
   * A truncated run means UNKNOWN, not SAFE: the tank neither arrived-and-
   * dwelled nor died, so whatever was going to happen next was never
   * simulated. Callers must not read a low damage_taken from a truncated
   * run as evidence the trip is survivable. */
  uint8_t  truncated;
  /* Exit leg (brainWorldSimSetExitStart): the subset of damage_taken
   * taken from the arrival tick on, and the ticks the exit leg ran
   * (arrival tick included). Both 0 when there was no exit leg or it
   * ended at once because no pill that fired at us had us in range. */
  int16_t  exit_damage;
  int16_t  exit_ticks;
  uint8_t  lgm_survived;     /* 0=not dispatched, 1=survived, 2=killed */
  int16_t  lgm_arrival_tick;  /* when LGM reached dest, or -1 */
  int16_t  lgm_death_tick;    /* when LGM died, or -1 */
  uint16_t pill_shots[WSIM_MAX_PILLS];
  uint8_t  pill_final_health[WSIM_MAX_PILLS];
  uint8_t  pill_final_speed[WSIM_MAX_PILLS];
  /* Per-hit position log */
  WSimHitRecord hits[WSIM_MAX_HITS];
  int16_t  num_hits;
} WSimResult;

struct BrainWorldSim {
  const BYTE *map;
  float terrain_speed[16];

  WSimPill      pills[WSIM_MAX_PILLS];
  int           num_pills;
  WSimTank      tanks[WSIM_MAX_TANKS];
  int           num_tanks;
  int           our_tank_idx;
  WSimPathPoint path[WSIM_MAX_PATH];
  int           num_path;
  WSimLGM       lgm;

  int           attack_target;       /* pill index we're shooting, or -1 */
  int           tank_shoot_interval; /* ticks between our shots (default 8) */
  int           shell_damage;        /* armor per hit (default 5) */

  /* Pill numbers the rules name, seeded from the classic table at create */
  int           pill_range;            /* WU a pill fires within */
  int           pill_attack_ticks;     /* calm fire interval */
  int           pill_attack_min_ticks; /* interval at full anger */
  int           pill_cooldown_ticks;   /* ticks an anger chain runs for */
  /* Live-rule numbers a brain may push through brainWorldSimSetRules. The
   * classic defaults reproduce the numbers the sim used before they existed,
   * and all three survive brainWorldSimClear like the rules above. */
  int           tank_shoot_interval_base; /* our shot interval a clear restores (8) */
  int           pill_hit_damage;       /* health one shell takes off a pill (1) */
  int           forest_range;          /* WU a pill can see into forest (768) */
  /* Knob fixes a brain pushes through brainWorldSimSetFixes. The defaults
   * (0, 0, 0) are the old model, bit for bit, and a clear keeps them.
   *   drive_while_sliding: our tank drives along its path while a shell
   *     push moves it, and the push is the game's WinBolo push
   *     (tank_slide_step along the shell angle, then each tick the
   *     magnitude loses (magnitude >> tank_bump_decay_shift) + 1).
   *     0 = the old 26 WU * 0.80 slide, with no driving while it lasts.
   *   hit_full_dist / hit_far_frac: a moving tank hit at d squares from
   *     the pill takes full shell damage up to hit_full_dist, then down
   *     in a line to hit_far_frac of it at pill range. Both 0 = the old
   *     1 - dist/range discount with its floor of 1. */
  int           drive_while_sliding;
  /* pill_cooldown_step (WSIM_PILL_COOLDOWN_STEP, 2026-12-06): when a
   * pill's cooldown runs out its speed (reload) goes up by 1 and a new
   * cooldown of pill_cooldown_ticks starts while speed < pill_attack_ticks,
   * as the engine does (pillbox.c:744-751). 0 = the old model: the speed
   * doubles once and the cooldown stops. A clear keeps it. */
  int           pill_cooldown_step;
  /* route_rejoin (WSIM_OWN_PILLS_SOLID, 2026-12-16): while a push moves
   * our tank, and until it is back on its route, the tank drives to the
   * nearest route square from the last waypoint it reached on that it
   * can drive to in a straight square line (ties go to the earlier
   * square), not straight at the next waypoint across the squares
   * between. A step into a square it cannot enter slides along
   * one axis (the bigger first) instead of holding. 0 = the old model.
   * A clear keeps it. */
  int           route_rejoin;
  float         hit_full_dist;         /* squares */
  float         hit_far_frac;          /* 0..1 */
  int           tank_slide_step;       /* WU of the first push tick (32) */
  int           tank_bump_decay_shift; /* push decay shift (2) */
  /* Ticks the tank stands still on the destination tile once it reaches the
   * end of its path. N gives exactly N parked ticks, counting the arrival
   * tick itself (the tank is already standing there when that tick's pills
   * fire). 0 (the default) reproduces the historical behaviour of stopping
   * dead on arrival — the sim then only answers "can I survive the drive?"
   * and is bit-identical to the pre-dwell simulator on every route.
   *
   * Non-zero answers the more useful question "can I survive the drive AND
   * the job I drove there to do?". Callers pass the time the tank actually
   * has to stand there: for a pill placement that is the LGM round trip
   * (walk out + build + walk back). While parked the tank takes FULL shell
   * damage — see the distance discount in brainWorldSimRun. */
  int           dwell_ticks;

  /* Exit leg (WSIM_CAPTURE_EXIT_MAX). path[0 .. exit_start-1] is the
   * incoming path, and its last square is the arrival square;
   * path[exit_start ..] is the exit leg. After the arrival the tank keeps
   * driving the exit leg until it is out of pill_range of every live pill
   * that fired at our tank in this run (shots_at_us > 0), or the exit leg
   * ends. With no such pill in range at the arrival, the run ends there as
   * before. 0 (the default, restored by a clear) = no exit leg. Ignored
   * when dwell_ticks > 0 or exit_start is not inside the path. */
  int           exit_start;

  /* Real speed (brainWorldSimSetRealSpeed, C.LGM_SHELL_HULL_TRACK only).
   * 0 (the default, and what a clear restores) is the old model: our tank
   * moves terrain_speed WU every tick from tick 1. On: our tank starts at
   * the speed brainWorldSimAddTank gave it (BrainInfo speed, WU/tick * 4)
   * and each tick changes speed as tank.c tankAccel does with the
   * accelerate key held: down by real_decel_rate while above the
   * terrain_speed of the square the tank stands on this tick (so entering
   * forest, swamp, crater, rubble or river slows it 0.25 a tick toward that
   * square's top speed), else up by real_accel_rate to it. Then, as
   * tankMoveUnified does, floor(speed) adds to a residual and the tank
   * moves the residual once it reaches real_min_move. A step onto a square
   * with terrain_speed 0 (building, half building) is not taken: the
   * engine's building nudge pushes the tank back and keeps its speed. */
  int           real_speed;
  float         real_accel_rate;       /* WU/tick per tick (0.25) */
  float         real_decel_rate;       /* WU/tick per tick (0.25) */
  int           real_min_move;         /* WU (6) */

  /* Real turn (brainWorldSimSetRealTurn, the builder send steer only).
   * 0 (the default, and what a clear restores) is the old model: our tank
   * moves straight at the next waypoint. On, with real_speed on: our tank
   * starts on the heading brainWorldSimAddTank gave it and each tick turns
   * toward the waypoint centre as tank.c tankTurn does with the turn key
   * held: turn_rate[terrain] bradians a tick, an eighth of it for the first
   * 6 ticks of a turn to one side. It moves its residual along the 16-way
   * heading (utilGet16Dir, utilCalcDistance), as tankMoveUnified does.
   * A waypoint is reached when the tank enters its square. */
  int           real_turn;
  float         turn_rate[16];         /* bradians/tick, by terrain type */
  /* The turn speed cap (brainWorldSimSetTurnCap; 0 = off, the default and
   * what a clear restores). With real_turn on: past turn_cap_start
   * bradians of heading error the top speed is turn_cap_base times
   * 1 - (error - start) / WSIM_TURN_CAP_RAMP, at least turn_cap_floor;
   * above the cap plus one the tank brakes. Mirrors steering.lua's turn
   * cap. */
  float         turn_cap_base;         /* WU/tick */
  float         turn_cap_start;        /* bradians */
  float         turn_cap_floor;        /* WU/tick */

  /* Hold keys (brainWorldSimSetHoldKeys, C.BUILDER_OUT_DODGE). 0 (the
   * default, and what a clear restores) drives our tank along its path.
   * On, with real_speed and real_turn set for their rates: our tank
   * ignores the path and holds the same keys every tick, as the engine
   * does (tank.c): two tankTurn calls a tick (the keys tick and the game
   * tick), each turn_rate / 2 with the first 6 calls to one side at an
   * eighth; tankAccel with the accelerate key, the brake key
   * (hold_brake_rate more off) or neither; the tankMoveUnified residual
   * move on the 16-way heading; then the WinBolo push (bump, tank.c
   * tankBumpStep / tankBumpDecay, no axis stop); then the circle building
   * nudge (tankNudgeBuildings: radius hold_hit_radius, hold_nudge_iter
   * passes, against building and half building squares and the
   * hold_solid squares). A shell hit on our tank comes only from
   * hold_push: hit tick and shell angle; the push (tank_slide_step along
   * the angle, in 512ths) is set for the next tick, as tankShellKnockback
   * after shellsUpdate. The pills' own hits take armour but do not push.
   * The run goes to max_ticks (or our death): no path ends it.
   * engine_push (brainWorldSimSetEnginePush): the same push and nudge on
   * our tank in path mode (after its drive), for the plan's track. Hold
   * keys implies it. A clear turns both off and drops the pushes and the
   * solid squares; the radius and pass count survive it. */
  int           hold_keys;
  int           engine_push;
  int           hold_turn;             /* -1 left, 0 none, +1 right */
  int           hold_accel;            /* +1 accelerate, 0 none, -1 brake */
  float         hold_brake_rate;       /* WU/tick per tick (tank_brake_rate) */
  int           hold_hit_radius;       /* WU (tank_hit_radius) */
  int           hold_nudge_iter;       /* passes (tank_nudge_iterations) */
  int           hold_push_n;
  int           hold_push_tick[WSIM_MAX_HITS];
  float         hold_push_angle[WSIM_MAX_HITS];
  int           hold_solid_n;
  uint8_t       hold_solid_mx[2 * WSIM_MAX_PILLS];
  uint8_t       hold_solid_my[2 * WSIM_MAX_PILLS];
  /* Solid squares for our drive (WSIM_OWN_PILLS_SOLID, 2026-12-16): our
   * and allied live pills. The engine treats a pill with armour > 0 as a
   * wall (tank.c), so our tank never drives or is pushed into one. A clear
   * empties the list. */
  int           solid_n;
  uint8_t       solid_mx[WSIM_MAX_PILLS];
  uint8_t       solid_my[WSIM_MAX_PILLS];

  /* Cooperative abort flag (SDL_AtomicInt *). Polled at the per-tick
   * checkpoint in brainWorldSimRun. NULL disables polling. void * so
   * this header doesn't pull in SDL3 — the .c file casts on read. */
  void *abort_flag;

  /* Our tank's track (C.LGM_SHELL_HULL_TRACK): its world position at the
   * end of each simulated tick, track_wx[t - 1] for tick t, for the first
   * WSIM_TRACK_LONG_MAX ticks of the last run (wsim_our_track gives the
   * first WSIM_TRACK_MAX). track_n is how many ticks were
   * recorded; a run resets it. Output only: nothing in the run reads it. */
  /* Builder-out dodge (brainWorldSimDodge): its scratch, made on the
   * first dodge run and freed by brainWorldSimDestroy. */
  struct WSimDodgeRun *dodge;
  /* The shell_speed rule (WU a tick): the old real-turn push waits the
   * shell's flight at this speed. */
  int           shell_speed;
  /* The lgm_arrive_tolerance rule (WU, classic 16): the builder's arrival
   * box is this times WSIM_LGM_ARRIVE_LEEWAY_MULT. */
  int           lgm_arrive_tolerance;
  int32_t       track_wx[WSIM_TRACK_LONG_MAX];
  int32_t       track_wy[WSIM_TRACK_LONG_MAX];
  int           track_n;
};

/*********************************************************
 * Init (call once before any parallel use)
 *********************************************************/
void wsim_init_tables(void);

/*********************************************************
 * Lifecycle
 *********************************************************/
BrainWorldSim *brainWorldSimCreate(void);
void brainWorldSimDestroy(BrainWorldSim *sim);

/*********************************************************
 * Setup (call before each run)
 *********************************************************/
void brainWorldSimClear(BrainWorldSim *sim);
void brainWorldSimSetMap(BrainWorldSim *sim, const BYTE *map);
void brainWorldSimSetTerrainSpeed(BrainWorldSim *sim, int type, float speed);
/* Push live rule numbers. Any argument <= 0 keeps the current value, so a
 * brain can set only the numbers it knows. With the classic values this
 * leaves every result exactly as it was. */
void brainWorldSimSetRules(BrainWorldSim *sim, int shell_damage, int pill_range,
                           int pill_attack_ticks, int pill_attack_min_ticks,
                           int pill_cooldown_ticks, int pill_hit_damage,
                           int shoot_interval, int forest_range);
/* Set the knob fixes (see the BrainWorldSim fields). (0, 0, 0) is the old
 * model. A clear keeps them. hit_far_frac is clamped to 0..1 and
 * hit_full_dist to >= 0. */
void brainWorldSimSetFixes(BrainWorldSim *sim, int drive_while_sliding,
                           float hit_full_dist, float hit_far_frac);
/* Set the pill_cooldown_step fix (0 = the old model). A clear keeps it. */
void brainWorldSimSetCooldownStep(BrainWorldSim *sim, int on);
/* Set the route_rejoin fix (0 = the old model). A clear keeps it. */
void brainWorldSimSetRouteRejoin(BrainWorldSim *sim, int on);
/* Add a solid square for our drive (an own or allied live pill). A clear
 * empties the list; squares past WSIM_MAX_PILLS are dropped. */
void brainWorldSimAddSolid(BrainWorldSim *sim, int mx, int my);
/* The damage one pill shell does to a MOVING tank dsq (WU squared) from the
 * pill, under the sim's rules and fixes. A parked tank takes shell_damage. */
int brainWorldSimHitDamage(const BrainWorldSim *sim, int dsq);

/* Set the cooperative abort flag the per-tick sim loop polls.
 * `flag` is an SDL_AtomicInt * (void * here so callers without SDL
 * available don't need to depend on it). NULL disables polling. */
void brainWorldSimSetAbortFlag(BrainWorldSim *sim, void *flag);

void brainWorldSimAddPill(BrainWorldSim *sim, int mx, int my,
                          int health, float anger, int owner, int pill_id);
/* WSIM_CAPTURE_ENGAGED_PILLS (2026-12-16): mark the pill added last as
 * already engaged with our tank. It has seen us before the run starts, so
 * it skips the first-sight tick. since_shot is the sim ticks since its last
 * shot at us: its first sim shot comes at speed - since_shot, never before
 * tick 1. since_shot < 0 = unknown, the first shot is due on tick 1. A later
 * shot waits its full fire interval as usual. Call it after the anger
 * steps below, which set the interval. */
void brainWorldSimSetLastPillEngaged(BrainWorldSim *sim, int since_shot);
/* WSIM_CAPTURE_ENGAGED_PILLS (2026-12-16): set the fire interval of the
 * pill added last the way the engine does it: `steps` hits halve the
 * interval (attack_ticks / 2^steps, floored at pill_attack_min_ticks) and
 * each pill_cooldown_ticks since the last hit adds 1 back, up to
 * attack_ticks. The cooldown runs on from there. brainWorldSimAddPill's
 * linear map stays for every other caller. steps < 0 is a no-op. */
void brainWorldSimSetLastPillAngerSteps(BrainWorldSim *sim, int steps,
                                        int since_hit);
void brainWorldSimAddTank(BrainWorldSim *sim, int wx, int wy,
                          int dir, int speed, int is_ours,
                          int owner, int armour);
void brainWorldSimSetPath(BrainWorldSim *sim,
                          const WSimPathPoint *pts, int count);
void brainWorldSimSetAttackTarget(BrainWorldSim *sim, int pill_index);
void brainWorldSimSetLGM(BrainWorldSim *sim, int dispatch_tick,
                         int dest_mx, int dest_my, int speed);

/* Ticks to keep simulating after arrival, with the tank held stationary on
 * the destination tile. 0 (default, and what brainWorldSimClear restores)
 * keeps the old stop-on-arrival behaviour. */
void brainWorldSimSetDwell(BrainWorldSim *sim, int dwell_ticks);
void brainWorldSimSetExitStart(BrainWorldSim *sim, int exit_start);
/* Turn the real-speed model on or off for the next run (see the
 * BrainWorldSim real_speed fields). A rate or min move <= 0 takes the
 * classic rule. A clear turns it off. */
/* rates: 16 turn rates by terrain type, NULL = the classic rates; pct:
 * the tank's turn modifier (100 = none). */
/* The turn speed cap's ramp: past the start, the cap falls from the base
 * to the floor over this many bradians of heading error. The same number
 * as util.lua U.TURN_CAP_RAMP (steering.lua's turn cap); the start and the
 * floor come from Lua (U.TURN_CAP_START, U.TURN_CAP_FLOOR). */
#define WSIM_TURN_CAP_RAMP 70.0f

void brainWorldSimSetTurnCap(BrainWorldSim *sim, float base, float start,
                             float floor_spd);
void brainWorldSimSetRealTurn(BrainWorldSim *sim, int on, const float *rates,
                              int pct);
void brainWorldSimSetRealSpeed(BrainWorldSim *sim, int on, float accel_rate,
                               float decel_rate, int min_move);

/* Hold keys for the next run (see the BrainWorldSim hold fields). turn:
 * -1 left, 0 none, +1 right; accel: +1 accelerate, 0 none, -1 brake. A
 * brake rate <= 0 takes the classic rule. Set real
 * speed and real turn first. A clear turns it off and drops the pushes
 * and the solid squares. */
void brainWorldSimSetHoldKeys(BrainWorldSim *sim, int on, int turn, int accel,
                              float brake_rate);
/* The engine push on our tank in any mode (see BrainWorldSim::engine_push).
 * A radius or pass count <= 0 takes the classic rule. */
void brainWorldSimSetEnginePush(BrainWorldSim *sim, int on, int hit_radius,
                                int nudge_iter);
/* A shell hit on our tank on run tick `tick` from shell angle `angle`
 * (bradians), for hold keys. A full list drops it. */
void brainWorldSimAddPush(BrainWorldSim *sim, int tick, float angle);
/* A square the hold-keys nudge treats as solid (a live pill, a base our
 * tank cannot drive on). A full list drops it. */
void brainWorldSimAddHoldSolid(BrainWorldSim *sim, int mx, int my);

/*********************************************************
 * Run simulation
 *********************************************************/
WSimResult brainWorldSimRun(BrainWorldSim *sim, int max_ticks);

/* Our tank's track from the last run: copies up to max_ticks positions
 * (tick 1 first) into wx / wy and returns how many. 0 = none recorded. */
int brainWorldSimOurTrack(const BrainWorldSim *sim, int max_ticks,
                          int32_t *wx, int32_t *wy);

/* ------------------------------------------------------------------ */
/* Builder-out dodge (GoalHunter C.BUILDER_OUT_DODGE): one pass, tick by  */
/* tick, of our tank, our builder, the pills and every shell, in the      */
/* engine's own order (server_sim_tick.c: tankUpdate, lgmUpdate,          */
/* pillsUpdate, shellsUpdate). Every physics number comes from the live   */
/* rules (BrainRules, info.rules); what the brain cannot see (a pill's    */
/* reload counter, a shell's sub-unit accumulator) comes from what it saw.*/
/* ------------------------------------------------------------------ */
#define WSIM_DODGE_MAX_SHELLS 128   /* shells in the air at the start */
#define WSIM_DODGE_MAX_PILLS   32   /* pills on the ground */
#define WSIM_DODGE_MAX_BASES   32
#define WSIM_DODGE_MAX_TANKS   16   /* other tanks */
#define WSIM_DODGE_MAX_WALK   128   /* his walk out, one place a tick */
#define WSIM_DODGE_MAX_CANDS    8
#define WSIM_DODGE_LIVE_MAX   512   /* shells alive in one run */

/* A shell in the air now, as the brain sees it. */
typedef struct {
  int32_t x, y;        /* WORLD, now */
  float   angle;       /* bradians */
  int16_t life;        /* moves left (the engine's length); -1 = not known */
  uint8_t owner;       /* player number; 0xFF = a pill's shell */
  uint8_t pill;        /* a pill's shell: index into pills[]; 0xFF = none */
  uint8_t onboat;      /* fired from a boat (shells.c mapIsPassable) */
  uint8_t base_class;  /* WSIM_DODGE_BASE_*: which base stop flag applies */
  int32_t id;          /* for the log */
} WSimDodgeShell;

#define WSIM_DODGE_BASE_PILL    0  /* a pill's shell */
#define WSIM_DODGE_BASE_OURS    1  /* our tank's shell */
#define WSIM_DODGE_BASE_HOSTILE 2  /* a hostile tank's shell */
#define WSIM_DODGE_BASE_OTHER   3  /* any other tank's shell */

/* A pill on the ground. */
typedef struct {
  uint8_t mx, my;
  uint8_t alive;       /* armour > 0 (pillsHitSlot, pillsDeadPos) */
  uint8_t fires;       /* alive and shoots at our tank */
  int16_t reload;      /* its fire interval as seen (ticks) */
  int16_t wait;        /* ticks from now to its next possible shot (>= 1) */
  int32_t id;
} WSimDodgePill;

/* A base: whether it stops each class of shell (shellsCalcCollision
 * basesCanHit), whether our tank may drive on it (basesCantDrive) and
 * whether our builder may walk on it (mapGetManSpeed). */
typedef struct {
  uint8_t mx, my;
  uint8_t stops[4];
  uint8_t tank_ok;
  uint8_t man_ok;
} WSimDodgeBase;

typedef struct {
  int32_t x, y;
  uint8_t player;
} WSimDodgeTank;

#define WSIM_DODGE_GO    0
#define WSIM_DODGE_DWELL 1
#define WSIM_DODGE_BACK  2

typedef struct {
  const BrainRules *rules;   /* the live rules (info.rules) */
  int mod_speed, mod_accel, mod_turn, mod_taken;  /* info.mods (0 = 100) */
  int player;                /* our player number */
  int32_t tank_x, tank_y;    /* our tank now */
  int tank_dir;              /* bradians */
  int tank_speed;            /* info.speed (WU a tick * 4) */
  int tank_armour;
  int tank_onboat;
  int horizon;               /* ticks */
  /* The plan's path, and the steering turn cap it drives with. */
  WSimPathPoint path[WSIM_MAX_PATH];
  int n_path;
  float turn_cap_base, turn_cap_start, turn_cap_floor;
  /* Our builder: where he is now, his errand phase, the spot, the ticks
   * of his stand left (phases GO and DWELL: the lgm_build_ticks rule for a
   * stand not begun), his walk out (phase GO, one place a
   * tick from tick 1, brainPathfinderLgmWalkPath). */
  int32_t man_x, man_y;
  int phase;
  uint8_t dest_mx, dest_my;
  int dwell_left;
  int go_n;
  int32_t go_x[WSIM_DODGE_MAX_WALK], go_y[WSIM_DODGE_MAX_WALK];
  uint8_t bless_x, bless_y;  /* his blessed square on the way home */
  /* GoalHunter C.BUILDER_SIM_STUCK_BLESS: 1 = on the way home with no
   * blessed square, a square with man speed 0 under him is blessed (the
   * wall he just built; the engine blesses his job square). 0: he stays. */
  int stuck_bless;
  /* GoalHunter C.BUILDER_OUT_DODGE_PLAN_FALLBACK: 1 = with no clean
   * input, an input is picked only when its kill is strictly later than
   * the plan's; else the plan is kept (RULE_KEEP). 0: the latest kill of
   * the inputs, the plan not counted. */
  int plan_fallback;
  /* GoalHunter C.BUILDER_OUT_DODGE_MARGIN: a blast on open ground that
   * misses our builder by less than this (WU) counts as a kill. A shell
   * that ends on a tank or on a solid square gets none.
   * brainWorldSimDodgePick only: with no input clean at the margin, it runs
   * the inputs again without it. 0: the engine's own reach. */
  int margin_wu;
  /* The input delay: each pill shot is also tried this many ticks early
   * and late (ghost shells: they test our builder, they push nothing). */
  int jitter_down;
  /* A tank's shell tests our builder rewound 1 .. rewind_max ticks. */
  int rewind_max;
  WSimDodgeShell shells[WSIM_DODGE_MAX_SHELLS]; int n_shells;
  WSimDodgePill  pills[WSIM_DODGE_MAX_PILLS];   int n_pills;
  WSimDodgeBase  bases[WSIM_DODGE_MAX_BASES];   int n_bases;
  WSimDodgeTank  tanks[WSIM_DODGE_MAX_TANKS];   int n_tanks;
} WSimDodgeIn;

/* One candidate: the plan (drives path[]), or keys held the whole run. */
typedef struct {
  int plan;
  int turn;   /* -1 left, 0 none, 1 right */
  int accel;  /* 1 accelerate, 0 none, -1 brake */
} WSimDodgeCand;

#define WSIM_DODGE_HOW_PILL    1
#define WSIM_DODGE_HOW_TANK    2   /* our tank */
#define WSIM_DODGE_HOW_TANK_P  3   /* another tank */
#define WSIM_DODGE_HOW_BASE    4
#define WSIM_DODGE_HOW_WALL    5   /* terrain the shell cannot cross */
#define WSIM_DODGE_HOW_EXPIRY  6

#define WSIM_DODGE_SRC_AIR   0   /* a shell in the air at the start */
#define WSIM_DODGE_SRC_PILL  1   /* a pill's shot */
#define WSIM_DODGE_SRC_GHOST 2   /* a pill's shot tried early or late */

typedef struct {
  int dead;          /* the run kills our builder */
  int tick;          /* the tick he dies on */
  int how;           /* WSIM_DODGE_HOW_* */
  int src;           /* WSIM_DODGE_SRC_* */
  int32_t src_id;    /* the shell id (SRC_AIR) or the pill id */
  int fire_tick;     /* a pill shot's fire tick */
  int rewind;
  int32_t blast_x, blast_y, man_x, man_y;
  int damage;        /* armour our tank loses */
  int hits;          /* shells that hit our tank */
  int ticks;         /* ticks run */
} WSimDodgeOut;

/* The shell_speed rule for the old real-turn push queue (<= 0 keeps). */
void brainWorldSimSetShellSpeed(BrainWorldSim *sim, int shell_speed);

/* The push and hit rules (tank_slide_step, tank_bump_decay_shift,
 * tank_nudge_iterations, tank_hit_radius) for the knockback and the engine
 * push. A value below 0 (below 1 for the passes and the radius) keeps the
 * current one; a new sim holds the classic values. A clear keeps them. */
void brainWorldSimSetPushRules(BrainWorldSim *sim, int slide_step,
                               int bump_decay_shift, int nudge_iter,
                               int hit_radius);

/* The lgm_arrive_tolerance rule (WU) for the builder's arrival in a run
 * (below 1 keeps the current one; a new sim holds the classic 16, a clear
 * keeps it). */
void brainWorldSimSetLgmArrive(BrainWorldSim *sim, int tolerance);

/* The distance (WU) at which a run counts the builder arrived: the rule
 * times WSIM_LGM_ARRIVE_LEEWAY_MULT (classic 16 x 2 = 32). */
int brainWorldSimLgmArriveDist(const BrainWorldSim *sim);

/* Runs one candidate. Returns 0 when the input cannot be run. */
int brainWorldSimDodge(BrainWorldSim *sim, const WSimDodgeIn *in,
                       const WSimDodgeCand *cand, WSimDodgeOut *out);

/* Our tank after ticks 1 .. n of the last run (the engine-match tests). */
int brainWorldSimDodgeTrack(const BrainWorldSim *sim, int n, int32_t *wx, int32_t *wy);
/* Our builder after ticks 1 .. n of the last run (the engine-match tests). */
int brainWorldSimDodgeManTrack(const BrainWorldSim *sim, int n, int32_t *wx, int32_t *wy);

/* The reach filter's counts from the last brainWorldSimDodge run. */
int brainWorldSimDodgeKept(const BrainWorldSim *sim, int *kept, int *dropped);

#define WSIM_DODGE_RULE_PLAN   0   /* the plan is clean: no pick */
#define WSIM_DODGE_RULE_CLEAN  1   /* the clean input with least damage */
#define WSIM_DODGE_RULE_LATEST 2   /* none clean: the latest kill */
#define WSIM_DODGE_RULE_KEEP   3   /* none clean, none later than the plan */

/* The candidates (cands[0] the plan) and the pick: the plan clean = no
 * pick (-1, RULE_PLAN) and no other run; else the clean input with the
 * least tank damage (the first on a tie), else the input whose kill is
 * latest (the first on a tie); with in->plan_fallback, only an input
 * whose kill is strictly later than the plan's, else no pick (-1,
 * RULE_KEEP). outs[i] for i < *n_run. kept / dropped:
 * the shells and pills the reach filter kept and dropped. */
/* The pick from runs already made (outs[0] the plan, which kills him):
 * brainWorldSimDodgePick's rule, without the runs. Returns the index
 * (-1 none) and sets *rule (RULE_CLEAN, RULE_LATEST or RULE_KEEP). */
int brainWorldSimDodgeChoose(const WSimDodgeOut *outs, int n_run,
                             int plan_fallback, int *rule);

int brainWorldSimDodgePick(BrainWorldSim *sim, const WSimDodgeIn *in,
                           const WSimDodgeCand *cands, int n_cands,
                           WSimDodgeOut *outs, int *n_run, int *rule,
                           int *kept, int *dropped);

#ifdef __cplusplus
}
#endif

#endif /* BRAIN_WORLDSIM_H */
