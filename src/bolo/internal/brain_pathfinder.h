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
 *Name:          Brain Pathfinder
 *Filename:      brain_pathfinder.h
 *Author:        John Morrison
 *Purpose:
 *  C-accelerated A* pathfinder for Lua brains.
 *  Each brain instance gets its own BrainPathfinder
 *  with isolated state (danger grid, config, A* working
 *  memory). No per-search malloc — all arrays are
 *  pre-allocated in the struct.
 *********************************************************/

#ifndef BRAIN_PATHFINDER_H
#define BRAIN_PATHFINDER_H

#include "global.h"
#include "brain.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BRAINPATHFINDER_TYPEDEF
#define BRAINPATHFINDER_TYPEDEF
typedef struct BrainPathfinder BrainPathfinder;
#endif

/* A* open-set heap entry */
typedef struct {
  float f;
  uint16_t x;
  uint16_t y;
  uint8_t boat;   /* 0 = on foot, 1 = in boat */
  uint8_t _pad;
} BrainPFHeapEntry;

/* ── Incremental Dijkstra slate ──
 * One slate holds all the state of a single full-map Dijkstra search.
 * The pathfinder owns N slates (see DIJKSTRA_NUM_SLATES) so the brain
 * can run multiple parallel searches with different parameters
 * (e.g. normal-danger vs lowered-pill-danger) and double-buffer the
 * recompute cycle so lookups always have a finished result available. */
#define DIJKSTRA_NUM_SLATES 4

typedef struct {
  float    *g_cost;       /* per-node best cost-from-source (NODE_COUNT) */
  uint8_t  *closed;       /* closed bitset (NODE_COUNT/8) */
  uint8_t  *dir_at;       /* per-node arrival direction (NODE_COUNT) */
  int16_t  *shells_at;    /* per-node remaining shells (NODE_COUNT) — exact mode only */
  BrainPFHeapEntry *heap;
  int32_t  *heap_pos;     /* per-node heap index (NODE_COUNT); -1 if not in heap */
  int       heap_capacity;
  int       open_count;

  int   done;         /* 1 if the search has emptied its heap */
  int   exact;        /* 1 = track per-node shell budget for wall_shoot */
  int   allow_boat;   /* 0 = never transition to boat nodes (land-only search) */
  int   kind;         /* user-defined tag for the freshness/lookup matcher */
  int   src_x, src_y;
  int   in_boat;
  int   src_shells;
  int   expanded;     /* nodes expanded since Start */
  int   peak_open;    /* peak heap size since Start */
  float max_cost;     /* hard cap on f; 0 = unlimited */
  float danger_scale; /* per-slate danger weighting (overrides pf->danger_scale) */
  uint32_t version;
  uint32_t started_tick;   /* tick passed to Start; identifies "recency" for lookups */
  uint32_t completed_tick; /* tick when done flipped true; 0 while running */
  /* Tank heading at the slate root, set by
   * brainPathfinderDijkstraSetSourceHeading only while the "start_heading"
   * config key is on. has_src_heading 0 = no heading (the old behaviour: the
   * root's first steps pay no turn cost). src_heading is the Bolo direction
   * 0..255 (0 = north, clockwise), read when the slate was started. */
  int      has_src_heading;
  int      src_heading;
} DijkstraSlate;

/* Per-instance pathfinder state */
struct BrainPathfinder {
  /* Terrain map pointer (set each tick, not owned) */
  const BYTE *map;

  /* Ground heights and the height_step_block rule, from
   * brainPathfinderSetHeights. heights is this pathfinder's own copy,
   * [(x * 256) + y], and NULL until a game with the rule on gives it one.
   * step_block 0 is the rule off: no edge is blocked by a step. */
  BYTE *heights;
  int   step_block;

  /* Spatial grids */
  uint16_t danger_grid[65536];        /* pill danger values */
  int16_t  overlay_grid[65536];       /* modder-extensible custom cost layer */
  int16_t  influence_grid[65536];     /* territorial influence: +friendly, -hostile */
  /* Influence tail (brainPathfinderRebuildInfluenceTail): the stamped cores
   * grown outward over passable ground, weakening with distance and slowed
   * inside a live neutral pill's range. expand_grid is the cached net tail
   * (friendly - hostile); influence_base_grid is the stamps alone, kept by
   * the merge so a viz can tell stamped ground from tail-claimed ground. */
  int16_t  influence_base_grid[65536];
  int16_t  expand_grid[65536];
  uint8_t  neutral_zone[65536];       /* 1 = inside a live neutral pill's range */
  uint8_t  tail_dist[65536];          /* scratch: BFS step distance, 255 = unreached */
  /* Deep-water margin for the tail: 1 = this tile is within `deep_margin`
   * king-moves of a deep-sea tile or of the map edge (off-map counts as deep
   * sea). Masked tiles never receive a grown tail value and never pass one on,
   * so the tail cannot paint a front line out over the sea or along the map
   * border. Scratch, not a cache: the map the brain hands us is its own
   * fogged view, one buffer whose contents change in place as tiles are
   * discovered, so the mask is rebuilt on every tail rebuild (~0.3ms, and the
   * rebuild only runs on a stamp-set change or every EXPAND_REFRESH_TICKS). */
  uint8_t  deep_margin_mask[65536];
  /* Standoff influence grid (GoalHunter INF_STANDOFF_GRID): a second
   * influence grid, read only by the pill-take standoff penalties. Pills AND
   * bases always stamp it (the main grid drops the bases once many pills are
   * live), with the main grid's stamps and tail rules. standoff_grid is the
   * merged grid, standoff_expand its own cached tail. standoff_mode: 0 = not
   * built (reads fall back to influence_grid), 1 = mirror (the bases already
   * stamp the main grid, so reads use influence_grid: no second build),
   * 2 = own grid (standoff_grid). */
  int16_t  standoff_grid[65536];
  int16_t  standoff_expand[65536];
  int      standoff_mode;
  int16_t  danger_offset_grid[65536]; /* per-search danger adjustment (negative = subtract) */
  /* Enemy-view pill danger (GoalHunter BUILDER_TRIP_RACE_FAST): the danger
   * an ENEMY tank takes from the pills that shoot it (ours and live
   * neutrals), on one local window loaded by
   * brainPathfinderLoadEnemyDangerWindow; 0 outside the window. Read only
   * by a search run with enemy_view = 1; danger_grid stays our own view. */
  uint16_t enemy_danger_grid[65536];
  int enemy_win_x0, enemy_win_y0, enemy_win_size; /* size 0 = none loaded */
  /* BUILDER_TRIP_RACE_REACH: more windows added on top of the first one
   * (brainPathfinderAddEnemyDangerWindow), cleared with it. n_more past
   * ENEMY_WIN_MORE_MAX = the whole grid is cleared. */
#define ENEMY_WIN_MORE_MAX 64
  int enemy_more_x0[ENEMY_WIN_MORE_MAX], enemy_more_y0[ENEMY_WIN_MORE_MAX];
  int enemy_more_size[ENEMY_WIN_MORE_MAX];
  int enemy_more_n;
  /* BUILDER_TRIP_RACE_REACH flood result (brainPathfinderReachFlood):
   * reach_n squares (map index y * 256 + x) with their arrival tick.
   * Allocated on the first flood (65536 each). */
  int32_t *reach_sq;
  float *reach_t;
  uint8_t *reach_seen;      /* scratch, all 0 between floods */
  int reach_n;
  /* The last capped search (brainPathfinderCostToView with max_cost >= 0):
   * the closed node nearest the destination by the search heuristic (ties:
   * the lower cost). last_best_x = -1 after an uncapped search. */
  int last_best_x, last_best_y;
  float last_best_g;
  /* Capped search scratch (NODE_COUNT floats, allocated on the first capped
   * search): the drive cost to each node along its best path with the
   * terrain cost and turns only (no danger, mines, overlay or water drain),
   * the part of the cost that measures drive time. The cap is on this. */
  float *cap_g;
  /* Coastal boat band: 1 where a water/boat tile lies within
   * BRAINPF_COASTAL_BAND euclidean tiles of land. Lets the land-only SHORT
   * Dijkstra slate take near-shore boat shortcuts without expanding the open
   * ocean. Computed once per map in brainPathfinderSetMap. */
  uint8_t  coastal_boat_mask[65536];
  const BYTE *coastal_mask_map;       /* map ptr the mask was computed for (recompute on change) */
  int coastal_builds;                 /* coastal mask builds so far (log only) */
  /* LGM overlay: 0 = the terrain decides, BRAIN_PF_LGM_BLOCKED = a wall,
   * BRAIN_PF_LGM_ROAD = road speed (a dead pillbox). Stamped by the brain
   * each tick with live pills and enemy bases the LGM can't walk onto —
   * the engine's mapGetManSpeed returns speed 0 there (basesCantDrive:
   * non-ally, non-neutral, armour > capture), but the brain LGM sim only
   * sees terrain type (refbase = walkable), so it would otherwise march the
   * LGM straight into an enemy base. */
  uint8_t  lgm_block[65536];
  /* The man's speed per terrain type (0..15) and on his blessed tile, for
   * the LGM walk sim. brainPathfinderCreate seeds them with the classic
   * bolo_map.h numbers; a brain may push the live man_speed_* rules with
   * brainPathfinderSetManSpeed. Nobody pushing = the classic walk. */
  uint8_t  man_speed[16];
  uint8_t  man_speed_blessed;
  /* The man arrives when he is within this many world units of his
   * destination on both axes (the lgm_arrive_tolerance rule, classic
   * LGM_MAX_GOAL 16). brainPathfinderSetLgmArrive sets it. */
  uint8_t  lgm_arrive;

  /* Per-terrain-type tables (indexed 0..15) */
  float terrain_cost_table[16];      /* land mode costs */
  float terrain_cost_boat_table[16]; /* boat mode costs */
  float terrain_speed_table[16];

  /* Config scalars */
  float turn_cost;
  float wall_shoot_cost;
  float wall_shoot_shells;
  float wall_escalate_free;    /* walls charged plain wall_shoot_cost (default 1) */
  float wall_escalate_factor;  /* cost multiplier per wall past that (default 2) */
  float shell_reserve;
  float road_build_cost;
  float tree_reserve;
  float mine_penalty;
  float estimate_samples;
  float danger_scale;          /* multiplier for danger component in cost (default 1.0) */

  /* Resource drain config */
  float water_drain_rate;    /* shells+mines lost per river tile on foot (default 6) */
  float shell_loss_cost;     /* A* cost per shell lost to water drain (default 3) */
  float mine_loss_cost;      /* A* cost per mine lost to water drain (default 2) */
  float armour_drain_rate;   /* armour lost per unit of danger-exposure (default 0.02) */
  float road_build_danger_max; /* don't assume road-build when danger >= this (default 10) */
  float min_shells;          /* prune paths arriving with fewer shells (default 0) */
  float min_mines;           /* prune paths arriving with fewer mines (default 0) */
  float min_armour;          /* prune paths arriving with less armour (default 0) */
  /* nextstep_foot_sea_rule: 0 = off (historical behaviour), non-zero = on.
   * When on, brainPathfinderDijkstraNextStep applies the on-foot deep-sea /
   * diagonal-corner rule the A* expansion (brain_pathfinder.c:1514) and the
   * Dijkstra edge builder (:2024) already apply, so a tank that is not in a
   * boat can never be handed a deep-sea tile, or a deep-sea diagonal corner
   * cut, as its next step. Set from Lua via
   * cpf_set_config("nextstep_foot_sea_rule", 1). */
  float nextstep_foot_sea_rule;
  /* nextstep_chain_veer: 0 = off (historical behaviour), non-zero = on.
   * The slate's g_cost is cost FROM THE SLATE ROOT, so the two fallbacks in
   * brainPathfinderDijkstraNextStep (veer round a live obstacle, and "tank
   * drifted off the traced chain") that take the lowest-g neighbour step
   * TOWARD THE ROOT -- back to the tile the tank just left. When on, both
   * fallbacks first take the neighbour that touches the traced chain furthest
   * toward the destination, and use the old pick only when no neighbour
   * touches the chain ahead. Set from Lua via
   * cpf_set_config("nextstep_chain_veer", 1). */
  float nextstep_chain_veer;
  /* start_heading: 0 = off (historical behaviour), non-zero = on. The
   * Dijkstra slate root has no arrival direction, so its first steps paid no
   * turn cost and a full reverse was as cheap as straight ahead. When on,
   * brainPathfinderDijkstraSetSourceHeading records the tank heading on the
   * slate and the root's first steps pay the same turn_lut cost as any other
   * step. Set from Lua via cpf_set_config("start_heading", 1). */
  float start_heading;

  /* Last tile the rule above vetoed, for the brain's debug print only.
   * sea_veto_seq increments on every veto, so the Lua wrapper can tell a
   * fresh veto from a stale record without a tick number. Never read by any
   * decision. */
  uint32_t sea_veto_seq;
  int16_t  sea_veto_from_x, sea_veto_from_y;
  int16_t  sea_veto_rej_x,  sea_veto_rej_y;
  int16_t  sea_veto_pick_x, sea_veto_pick_y;

  /* Last answer of brainPathfinderDijkstraNextStep, for the route keep
   * (GoalHunter PF_REROUTE_KEEP_MARGIN / PF_REROUTE_KEEP_FRAC). Written on
   * every call; no decision in this file reads it. ns_valid 0 = the last
   * call gave no step. ns_slate is the slate that answered, ns_fresh 1 when
   * it was the most recently started slate of the kind (0 = a newer slate
   * has not reached the destination yet and an older one answered).
   * ns_mode: 1 = step on the traced chain, 2 = veer round an obstacle,
   * 3 = chain-rank pick with the tank off the chain, 4 = lowest-g neighbour
   * with the tank off the chain. ns_chain holds the traced chain of that
   * slate, destination first (ns_chain[0]) toward the root. */
  int      ns_valid;
  int      ns_slate;
  int      ns_fresh;
  int      ns_mode;
  uint32_t ns_started;
  uint32_t ns_version;
  int      ns_chain_len;
  int      ns_chain[512];
  /* Route saved by brainPathfinderDijkstraRouteSave from the ns_* answer:
   * the chain the tank was following, priced again later with the current
   * grids by brainPathfinderDijkstraRouteReprice. */
  int      keep_len;
  int      keep_exact;
  float    keep_danger_scale;
  int      keep_chain[512];

  /* A* working state — doubled for boat/land state pairs.
   * Node index = (boat ? 65536 : 0) + y*256 + x
   * NODE_COUNT = 131072 = 256*256*2 */
  float    g_cost[131072];
  uint32_t parent[131072];
  uint8_t  closed[16384];      /* bitset: 131072 / 8 */
  int16_t  shells_at[131072];
  int16_t  trees_at[131072];
  int16_t  mines_at[131072];
  int16_t  armour_at[131072];
  uint8_t  dir_at[131072];

  /* Epoch versioning: a node's per-search state (g_cost / closed /
   * parent / dir_at / shells_at / ...) is valid only when
   * epoch[i] == current_epoch. A fresh search bumps current_epoch,
   * making all nodes uniformly stale in O(1) rather than memset'ing
   * the 2 MB of per-node arrays.
   *
   * Epoch 0 is reserved as "never touched" so a zero-initialized
   * struct reads as fully stale. current_epoch starts at 1. */
  uint32_t epoch[131072];
  uint32_t current_epoch;

  /* Precomputed per-tile per-direction edge base cost.
   * edge_cost[ni*8 + d] = base terrain cost of stepping from ni in direction d
   *                       (or COST_INF if blocked / out of bounds / diagonal
   *                       through impassable corner). Lazily allocated by
   * brainPathfinderRebuildEdgeCosts() so empty/test pathfinders don't pay
   * the 4MB allocation up front. Reused across many searches.
   *
   * Note: this is the STATIC portion only. Danger, overlay, mine penalty,
   * water-drain etc. still get applied in the inner loop at runtime. */
  float   *edge_cost;          /* malloc'd: 131072 * 8 floats = 4MB */
  int      edge_cost_valid;    /* 0 = stale (rebuild needed), 1 = current */
  const BYTE *edge_cost_map;   /* map pointer the cache was built from */
  /* The map bytes the table was built from. The brain's map is one buffer
   * that changes in place as squares are seen or changed, so the pointer
   * compare above never sees those changes. brainPathfinderSyncEdgeCosts
   * compares the live map with this copy and rebuilds only the entries
   * next to a square whose terrain type changed. */
  BYTE     edge_cost_src[65536];

  /* Binary min-heap */
  BrainPFHeapEntry *heap;
  int heap_capacity;
  int open_count;

  /* Search metadata */
  int status;   /* 0=running, 1=done, -1=failed */
  int dest_x, dest_y;
  int src_x, src_y;
  int next_x, next_y;
  int age;
  int in_boat;

  /* Short-circuit cache for brainPathfinderPathTo. When a completed search
   * (status == 1) is asked again with identical inputs and nothing that
   * feeds the A* cost has changed since, return the stored next_x/next_y
   * without re-running A*. Mutators that can change an A* result set this
   * flag; a fresh search clears it. */
  uint8_t cache_dirty;

  /* Debug logging — when non-NULL, A* writes verbose trace to this file */
  void *astarLog;  /* FILE* — void* to avoid stdio include in header */
  const uint32_t *astarLogTickPtr;  /* pointer to current tick counter */

  /* Cooperative abort flag (SDL_AtomicInt *). When non-NULL, A* /
   * Dijkstra inner loops poll it at outer-iteration checkpoints; on
   * non-zero they break and return whatever they've computed so far.
   * Set once at bot creation by botManagerAddBot to point at the
   * BotContext's abort_flag. void * so this header doesn't pull in
   * SDL3 — the .c file casts on read. */
  void *abort_flag;

  /* The owning tank's acceleration modifier, raw off the tank with 0
   * meaning classic. Pushed each think by the bot manager, which has the
   * tank in hand; the stop predictor reads it so a modified bot's braking
   * maths matches what the engine will actually do. Zero-initialised, so a
   * pathfinder nobody pushes to predicts for an unmodified tank. */
  uint8_t accel_pct;

  /* The movement rules this sim runs on, pushed each think beside the
   * modifier above. The stop predictor brakes and steps at these rather
   * than at the numbers tank.c used to hold, so a bot on a sim whose rules
   * were tuned predicts against the rates it will actually move at.
   * brainPathfinderCreate seeds them with the classic values, so a
   * pathfinder nobody pushes to predicts the classic game. */
  float   brake_rate;
  float   terrain_decel_rate;
  int32_t min_move;

  /* The shell rules this sim runs on, pushed on the same carrier and in
   * the same place as the movement rules above. The shot simulator flies
   * its trajectory on these rather than on the constants shells.c used to
   * read, so a bot on a tuned sim predicts the shell it will actually
   * fire. brainPathfinderCreate seeds them with the classic values, so a
   * pathfinder nobody pushes to simulates the classic shell. */
  int32_t shell_life;
  int32_t shell_speed;
  int32_t shell_start_add;
  int32_t gunsight_max;
  /* The rest of the shell rules the shot simulator reads: the length a
   * pill's shell flies (pill_fire_length) and the circle a shell must
   * reach to hit a tank (tank_hit_radius). Pushed beside the ones above. */
  float   pill_fire_length;
  int32_t tank_hit_radius;
  /* 1 (default): the shot simulator flies the engine's own shell for each
   * shooter (pill: utilCalcAngle and pill_fire_length; tanks hit on the
   * engine's hit zone). 0: the old answers (atan2 angle for both shooters,
   * PILLBOX_FIRE_DISTANCE, a 128 box and whole-square lengths in the tank
   * test), for the presets that keep the old bot (SHOT_SIM_ENGINE_EXACT). */
  int32_t shot_sim_exact;

  /* ── Incremental Dijkstra slates ──
   * Each slate holds the full state of one Dijkstra search. The brain
   * can use them however it wants — typical pattern is double-buffered
   * pairs (current + previous fallback) for two danger-scale variants
   * (normal vs lowered-pill-danger). All slates are lazy-allocated on
   * first use (~700 KB each, ~960 KB with exact mode). */
  DijkstraSlate dij_slates[DIJKSTRA_NUM_SLATES];
};

/*********************************************************
 * Public API
 *********************************************************/

BrainPathfinder *brainPathfinderCreate(void);
void brainPathfinderDestroy(BrainPathfinder *pf);
void brainPathfinderSetMap(BrainPathfinder *pf, const BYTE *map);
/* Coastal mask builds so far on this pathfinder (log only). */
int brainPathfinderCoastalBuilds(const BrainPathfinder *pf);
/* The ground heights, [(x * 256) + y], and the sim's height_step_block. With
 * the rule above 0, a step between two squares taller than it is an edge no
 * path crosses, as the sim will not let a tank cross it. Called each tick
 * beside brainPathfinderSetMap; NULL heights or a rule of 0 turns it off. */
void brainPathfinderSetHeights(BrainPathfinder *pf, const BYTE *heights,
                               int stepBlock);

/* Set the cooperative abort flag the inner A* / Dijkstra loops poll.
 * `flag` is an SDL_AtomicInt * (void * here so callers without SDL
 * available don't need to depend on it). NULL disables polling. */
void brainPathfinderSetAbortFlag(BrainPathfinder *pf, void *flag);

/* Set the owning tank's acceleration modifier, the raw percentage byte
 * off the tank with 0 meaning classic — so a pathfinder nobody has
 * pushed to reads as an unmodified tank. Pushed each think by the bot
 * manager so the stop predictor brakes at the rate the engine will. */
void brainPathfinderSetAccelPct(BrainPathfinder *pf, uint8_t pct);

/* Push this sim's movement rules. Called each think beside the modifier
 * above, from the one place that holds the sim. */
void brainPathfinderSetMoveRules(BrainPathfinder *pf, float brakeRate,
                                 float terrainDecelRate, int32_t minMove);

/* Push this sim's shell rules, beside the movement rules and from the
 * same place. The shot simulator has no sim of its own to read, so this
 * is how a tuned shell reaches it. */
void brainPathfinderSetShellRules(BrainPathfinder *pf, int32_t shellLife,
                                  int32_t shellSpeed, int32_t shellStartAdd,
                                  int32_t gunsightMax);

/* Push the length a pill's shell flies and the tank hit circle, from the
 * same place as the shell rules above. */
void brainPathfinderSetShotRules(BrainPathfinder *pf, float pillFireLength,
                                 int32_t tankHitRadius);

/* Pick the engine-exact shot simulator (1, the default) or the old one
 * (0). The Lua shot calls set it from SHOT_SIM_ENGINE_EXACT. */
void brainPathfinderSetShotSimExact(BrainPathfinder *pf, int exact);

/*
 * Eagerly allocate the per-slate working arrays for every slate AND touch
 * every page so the OS commits backing pages now instead of lazy-faulting
 * them on the first dijkstra_start call. Without this, tick 1 of the
 * first dijkstra_start pays ~1-2 ms of page-fault cost on a fresh process.
 *
 * Idempotent: arrays already allocated are left in place. Safe to call
 * multiple times. Call once after brainPathfinderCreate() at brain
 * instance setup.
 */
void brainPathfinderDijkstraPreheat(BrainPathfinder *pf);

/* Debug logging — writes detailed A* info to astar_costto.log */
void brainPathfinderEnableLog(int enable);
void brainPathfinderEnableLogPath(const char *path);
int brainPathfinderIsLogEnabled(void);
void brainPathfinderSetLogTick(int tick);
void brainPathfinderSetLogCaller(const char *caller);
/* Independent toggle for the per-step incremental Dijkstra log
 * (dijkstra.log). Off by default; the per-tick STEP entries are
 * high-frequency and add measurable overhead, so this isn't piggy-
 * backed on the cost_to debug toggle. */
void brainPathfinderEnableDijkstraLog(int enable);

/* Incremental cost_to: reset clears accumulated state,
 * then subsequent cost_to calls reuse closed nodes from prior searches */
void brainPathfinderCostToReset(BrainPathfinder *pf,
                                 int sx, int sy, int in_boat,
                                 int shells, int trees, int mines, int armour);
float brainPathfinderCostToIncremental(BrainPathfinder *pf,
                                        int dx, int dy, int budget);

/* Full Dijkstra from (sx,sy). Expands every reachable node — no heuristic,
 * no destination, no budget. After it returns, the per-node g_cost array
 * holds the minimum cost to every reachable tile.
 *
 * Returns wall-clock microseconds taken. Out-params (if non-NULL) report
 * how many nodes were expanded and the peak open-list size. */
double brainPathfinderDijkstraFrom(BrainPathfinder *pf,
                                    int sx, int sy, int in_boat,
                                    int shells, int trees, int mines, int armour,
                                    int *out_expanded, int *out_peak_open);

/* ── Incremental (split-across-ticks) Dijkstra, multi-slate ──
 * Each slate (0..DIJKSTRA_NUM_SLATES-1) is an independent search work
 * area with its own g_cost, closed set, heap, etc. Pattern:
 *
 *   brainPathfinderDijkstraStart(pf, slate, tick, sx, sy, ...,
 *                                max_cost, exact, danger_scale, kind);
 *   // ... each tick:
 *   int done = brainPathfinderDijkstraStep(pf, slate, tick, budget);
 *   // lookup, by-kind so brain doesn't need to know slate indices:
 *   float c = brainPathfinderDijkstraLookupByKind(pf, kind, x, y, boat);
 *
 * tick: a monotonically-increasing counter the caller provides. Used to
 *       determine slate "recency" — newer slates are preferred for
 *       lookups even if still running.
 * kind: caller-defined matcher tag. LookupByKind only considers slates
 *       with the same kind, picking the one with the highest started_tick.
 *       If that slate hasn't reached the destination yet, the next-newest
 *       slate of the same kind is tried, and so on. Lets the brain run
 *       multiple parallel searches with different parameters and have a
 *       single lookup pick the freshest valid result.
 */
void  brainPathfinderDijkstraStart(BrainPathfinder *pf, int slate, uint32_t tick,
                                    int sx, int sy, int in_boat,
                                    int shells, int trees, int mines, int armour,
                                    float max_cost, int exact,
                                    float danger_scale, int kind, int allow_boat);
/* Give the slate root the tank heading (Bolo direction 0..255) so its first
 * steps pay the turn cost. Call right after Start, before the first Step.
 * Does nothing unless the "start_heading" config key is on; Start clears it. */
void  brainPathfinderDijkstraSetSourceHeading(BrainPathfinder *pf, int slate,
                                               int heading);
int   brainPathfinderDijkstraStep(BrainPathfinder *pf, int slate, uint32_t tick, int budget);

/* Route keep (GoalHunter PF_REROUTE_KEEP_MARGIN). See the ns_* and keep_*
 * fields above.
 *
 * RouteSave: copy the chain of the last NextStep answer into the saved
 * route. Returns its length, 0 when the last call gave no step.
 *
 * RouteReprice: cost of the saved route from tile (fx,fy) to its end (the
 * destination), priced again with the current edge costs, danger, overlay
 * and mines, by the same formula as the slate expansion, including the turn
 * cost at each square (the turn at (fx,fy) itself is priced from the
 * direction the route arrived there). COST_INF when (fx,fy) is not on the
 * saved route or a step can no longer be made. O(route length, max 512).
 *
 * KeepCheck: compare the last NextStep answer (the new slate) with keeping
 * the old step (ox,oy) from tank tile (tx,ty), destination (dx,dy).
 *   *g_new  = new slate cost from the tank to the destination;
 *   *g_keep = new slate cost from the tank to (ox,oy)
 *             + RouteReprice(ox,oy).
 * Returns 0 when both values are set, else a reason not to keep:
 *   1 no answer, 2 an older slate answered (the newest has not reached the
 *   destination), 3 (ox,oy) has overlay 32767, 4 (ox,oy) is not reached by
 *   the new slate, 5 (ox,oy) is not on the saved route or the saved route
 *   ends somewhere else. */
int   brainPathfinderDijkstraRouteSave(BrainPathfinder *pf);
float brainPathfinderDijkstraRouteReprice(const BrainPathfinder *pf,
                                          int fx, int fy);
int   brainPathfinderDijkstraKeepCheck(const BrainPathfinder *pf,
                                       int tx, int ty, int ox, int oy,
                                       int dx, int dy,
                                       float *g_new, float *g_keep);
float brainPathfinderDijkstraCostAt(BrainPathfinder *pf, int slate,
                                     int x, int y, int boat);
int   brainPathfinderDijkstraStatus(BrainPathfinder *pf, int slate,
                                     int *out_expanded, int *out_peak_open,
                                     int *out_done);
void  brainPathfinderDijkstraCopySlate(BrainPathfinder *pf, int src, int dst);

/* High-level lookup: iterate all active slates of matching kind in
 * started_tick descending order, return the first one that has a finite
 * g_cost for the destination. The newest slate wins even if still
 * running; the older slate (or older still) serves as fallback. Returns
 * COST_INF if no slate of the kind has reached the destination yet. */
float brainPathfinderDijkstraLookupByKind(BrainPathfinder *pf, int kind,
                                           int x, int y, int boat);

/* Same as above, but subtracts a target pill's danger contribution along
 * the slate's realized path. After picking a slate (same recency rule
 * as LookupByKind), walks the parent chain from (x,y) back toward the
 * source. For each non-source tile, calls pcontrib_lookup(user, tile_key)
 * to get the pill's per-tile danger contribution, scales it by the
 * slate's danger_scale and the per-tile inv_speed (matching the slate's
 * own expansion formula), and accumulates a subtraction from the
 * returned cost. Result is the "as-if-the-target-pill-were-dead" cost
 * for the realized path — exact, no path-walk approximation in Lua.
 * Returns COST_INF if no slate has the destination, or the unmodified
 * lookup cost if pcontrib_lookup is NULL. Result is clamped at 0. */
typedef float (*BrainPFTileLookupFn)(void *user, int tile_key);
float brainPathfinderDijkstraLookupSubtractByKind(BrainPathfinder *pf, int kind,
                                                   int x, int y, int boat,
                                                   BrainPFTileLookupFn pcontrib_lookup,
                                                   void *user);

/* Trace the Dijkstra parent chain from (dx,dy) back to the source.
 * Returns the first step on the optimal path.
 * Returns 1 on success (out_next_x/y populated), 0 if unreachable.
 *
 * obstacles/n_obstacles/penalty: an OPTIONAL live obstacle set evaluated at
 * trace time (no slate recompute). Each entry is a packed tile key (y*256+x).
 * When the optimal next tile is an obstacle, the step veers to the cheapest
 * non-obstacle neighbour by effective cost (g_cost + penalty), so moving
 * allies are dodged instantly without baking anything into the slate. Pass
 * obstacles=NULL / n_obstacles=0 for the plain optimal-path behaviour.
 *
 * tank_in_boat: the tank's LIVE boat state (0 on foot, 1 afloat), or -1 when
 * the caller does not know it. Only the on-foot deep-sea rule
 * ("nextstep_foot_sea_rule") reads it; -1 falls back to the boat state the
 * slate was seeded with, which is stale for a few ticks after the tank boards
 * or leaves a boat. */
int brainPathfinderDijkstraNextStep(BrainPathfinder *pf, int kind,
                                     int sx, int sy,
                                     int dx, int dy,
                                     const int *obstacles, int n_obstacles,
                                     float penalty, int tank_in_boat,
                                     int *out_next_x, int *out_next_y);

/* Debug read-out for the on-foot deep-sea rule applied inside the function
 * above (config key "nextstep_foot_sea_rule"). Returns the running veto
 * sequence number (0 = never vetoed) and fills in the tile the tank was on,
 * the tile the rule rejected, and the tile picked instead (-1,-1 when nothing
 * legal was left). Observation only — no search reads it. */
uint32_t brainPathfinderGetSeaVeto(const BrainPathfinder *pf,
                                   int *from_x, int *from_y,
                                   int *rej_x, int *rej_y,
                                   int *pick_x, int *pick_y);

/* Find the slate index that the brain should reuse next when starting a
 * search of the given kind. Picks the slate with the LOWEST started_tick
 * among slates of matching kind (LRU within kind), so the freshest
 * matching slate is preserved as a fallback. If no slate has the kind
 * yet, picks the oldest slate of any kind (or an unused slot). */
int brainPathfinderDijkstraPickReuseSlate(BrainPathfinder *pf, int kind);

/* Find the freshest slate of given kind. Returns -1 if none. */
int brainPathfinderDijkstraFindBest(BrainPathfinder *pf, int kind);

/* Read-only access to a slate's metadata so the brain can mirror state
 * for debugging / scheduler decisions. */
const DijkstraSlate *brainPathfinderDijkstraGetSlate(BrainPathfinder *pf, int slate);

/* Trace the path from the slate's search source to (dx, dy). */
int brainPathfinderDijkstraTracePath(BrainPathfinder *pf, int slate,
                                      int dx, int dy,
                                      int *path_x, int *path_y,
                                      int max_steps);

/* Multi-slate trace: walks slates of `kind` in started_tick descending
 * order, returns the trace from the first slate where (dx, dy) has a
 * finite cost. Mirrors brainPathfinderDijkstraLookupByKind's slate
 * selection so a cost found via fallback to an older slate is matched
 * by a path traced from THAT slate. Use this instead of
 * DijkstraTracePath(FindBest(...), ...) when consumers need the path
 * to correspond to whichever slate actually has the destination. */
int brainPathfinderDijkstraTracePathByKind(BrainPathfinder *pf, int kind,
                                            int dx, int dy,
                                            int *path_x, int *path_y,
                                            int max_steps);

/* Precomputed neighbor edge cost grid. Recomputes the static portion of
 * compute_cost (terrain base + diagonal corner blocking) for every tile,
 * for every direction. Speeds up Dijkstra/A* inner loops by ~30-40%.
 * Call this whenever the map changes (which is rare for the brain). */
void  brainPathfinderRebuildEdgeCosts(BrainPathfinder *pf);

/* Bring the edge cost grid up to date with the live map. If the grid is not
 * valid, or the map pointer changed, this is a full rebuild. Otherwise it
 * compares the map with the bytes the grid was built from and rebuilds the
 * entries out of each square next to a square whose terrain type changed
 * (both layers, all 8 directions). Above BRAINPF_EDGE_SYNC_FULL_AT changed
 * squares it does a full rebuild instead. Gives the same grid as a full
 * rebuild. Returns the number of squares whose terrain type changed, or -1
 * when it did a full rebuild. */
int   brainPathfinderSyncEdgeCosts(BrainPathfinder *pf);

/* Configuration */
void brainPathfinderSetTerrainCost(BrainPathfinder *pf, int type, float cost);
void brainPathfinderSetBoatCost(BrainPathfinder *pf, int type, float cost);
void brainPathfinderSetTerrainSpeed(BrainPathfinder *pf, int type, float speed);
void brainPathfinderSetConfig(BrainPathfinder *pf, const char *key, float value);

/* Danger overlay */
void brainPathfinderClearDanger(BrainPathfinder *pf);
/* Stamp pill danger in a Manhattan-distance circle.
 * Formula: penalty = (base_danger + anger) * proximity_falloff
 * base_danger: base pill danger (e.g. PILL_DANGER_BASE = 15)
 * anger:       additive anger bonus (e.g. PILL_DANGER_ANGER * anger_value)
 * Multiple stamps accumulate (stack). */
void brainPathfinderStampPill(BrainPathfinder *pf, int cx, int cy,
                               int radius, float base_danger, float anger);
void brainPathfinderSetDanger(BrainPathfinder *pf, int x, int y, float value);

/* Influence grid (territorial control: positive=friendly, negative=hostile) */
void brainPathfinderClearInfluence(BrainPathfinder *pf);
void brainPathfinderStampInfluence(BrainPathfinder *pf, int cx, int cy,
                                    int radius, int strength);
int16_t brainPathfinderInfluenceAt(BrainPathfinder *pf, int x, int y);

/* Influence tail. Rebuild reads the stamped influence_grid (cells with
 * |v| >= seed_min are the cores), grows each side outward over passable
 * ground with a step-cost BFS (land 1, shallow water water_step, cells in
 * neutral_zone neutral_step; buildings / deep sea / pillboxes block), capped
 * at `radius` steps, valued start*(1 - d/(radius+1)), and caches the net
 * (friendly - hostile; an exact tie goes to the hostile side, -1, so the
 * front line never has a signless zero seam) in expand_grid. Merge writes
 * influence_grid = stamped where |stamped| >= |tail|, else tail, keeping the
 * stamps in influence_base_grid. Call Merge every tick after stamping;
 * Rebuild only when the stamped set changes.
 * deep_margin > 0 additionally forbids the tail from claiming any tile within
 * that many king-moves of deep sea or of the map edge (off-map counts as deep
 * sea): such a tile gets no tail value and passes none on, so no front line is
 * drawn out over the water or along the border. Stamped cores still seed, so a
 * core standing near the shore keeps growing inland. 0 = old behaviour.
 * enemy_tail selects WHICH sides grow. 1 = old behaviour, both: the friendly
 * pass adds and the hostile pass subtracts in the one signed expand_grid, so
 * the two tails cancel and the front line settles midway between the sides.
 * 0 = only our cores grow; hostile stamps keep their raw discs but spread no
 * further, so nothing cancels the friendly tail and the front line forms at
 * the edge of the enemy's disc. The tail can still only overwrite a stamp it
 * outweighs (Merge compares magnitudes), so the enemy's footprint is intact
 * and only its outer, weakest ring can be claimed. */
void brainPathfinderClearNeutralZones(BrainPathfinder *pf);
void brainPathfinderStampNeutralZone(BrainPathfinder *pf, int cx, int cy, int radius);
void brainPathfinderRebuildInfluenceTail(BrainPathfinder *pf, int seed_min, int radius,
                                         int start, int neutral_step, int water_step,
                                         int deep_margin, int enemy_tail);
void brainPathfinderMergeInfluenceTail(BrainPathfinder *pf);
/* The tail value at (x,y) if the tail won the last merge there, else 0. */
int16_t brainPathfinderInfluenceTailAt(BrainPathfinder *pf, int x, int y);

/* Standoff influence grid (see standoff_grid). The brain builds it right
 * after the main grid, only on a think that rebuilt the main grid:
 *   StandoffMirror        mode 1: reads answer from influence_grid;
 *   StandoffClear         mode 2, standoff_grid = 0;
 *   StandoffStamp         StampInfluence into standoff_grid;
 *   StandoffRebuildTail   RebuildInfluenceTail seeded from standoff_grid into
 *                         standoff_expand (same rules and neutral zones);
 *   StandoffMerge         MergeInfluenceTail of standoff_expand into it.
 * StandoffInfluenceAt reads the grid the mode names (0 = influence_grid). */
void brainPathfinderStandoffMirror(BrainPathfinder *pf);
void brainPathfinderStandoffClear(BrainPathfinder *pf);
void brainPathfinderStandoffStamp(BrainPathfinder *pf, int cx, int cy,
                                  int radius, int strength);
void brainPathfinderStandoffRebuildTail(BrainPathfinder *pf, int seed_min, int radius,
                                        int start, int neutral_step, int water_step,
                                        int deep_margin, int enemy_tail);
void brainPathfinderStandoffMerge(BrainPathfinder *pf);
int brainPathfinderStandoffInfluenceAt(BrainPathfinder *pf, int x, int y);
/* Diagnostics after a merge: out[7] = { tail cells +, tail cells -, cells
 * where the tail WON the merge +, -, front-line cells on the stamps alone,
 * front-line cells on the merged grid, cells at the -1 tie value }. */
void brainPathfinderInfluenceTailStats(BrainPathfinder *pf, int *out);

/* Custom overlay (modder extension point) */
void brainPathfinderSetOverlay(BrainPathfinder *pf, int x, int y, float value);
void brainPathfinderClearOverlay(BrainPathfinder *pf);
float brainPathfinderGetOverlay(const BrainPathfinder *pf, int x, int y);
float brainPathfinderGetDanger(const BrainPathfinder *pf, int x, int y);

/* Per-search danger offset — subtracted from danger on the fly during A*.
 * Use to model a specific pill as dead without touching the danger grid.
 * Set negative values to reduce effective danger; clear after the search. */
void brainPathfinderSetDangerOffset(BrainPathfinder *pf, int x, int y, int16_t value);
void brainPathfinderClearDangerOffset(BrainPathfinder *pf);

/* Pathfinding — returns: 0=running, 1=done, -1=failed */
int brainPathfinderPathTo(BrainPathfinder *pf,
                           int sx, int sy, int dx, int dy,
                           int in_boat, int shells, int trees,
                           int mines, int armour,
                           int budget,
                           int *next_x, int *next_y);

/* One-shot A* cost query (clobbers main search state) */
float brainPathfinderCostTo(BrainPathfinder *pf,
                             int sx, int sy, int dx, int dy,
                             int in_boat, int shells, int trees,
                             int mines, int armour, int budget);

/* Same as CostTo but with allow_boat control. When allow_boat=0,
 * tiles that would put the tank in a boat (TT_BOAT or water entered
 * from land in a boat) are treated as impassable. Halves the search
 * space when boat exploration isn't needed. */
float brainPathfinderCostToEx(BrainPathfinder *pf,
                               int sx, int sy, int dx, int dy,
                               int in_boat, int shells, int trees,
                               int mines, int armour, int budget,
                               int allow_boat);

/* CostToEx with two per-search options (GoalHunter trip race):
 *   max_cost >= 0: a node whose cost would exceed it is not opened; the
 *     closed node nearest the destination is kept for
 *     brainPathfinderLastSearchBest. max_cost < 0 = no cap.
 *   enemy_view = 1: price tiles as an enemy tank sees them: pill danger
 *     from enemy_danger_grid (no danger_grid, no danger_offset_grid), no
 *     overlay, no mine penalty. Terrain, walls and water stay.
 * max_cost < 0 and enemy_view = 0 is exactly CostToEx. */
float brainPathfinderCostToView(BrainPathfinder *pf,
                                 int sx, int sy, int dx, int dy,
                                 int in_boat, int shells, int trees,
                                 int mines, int armour, int budget,
                                 int allow_boat, float max_cost,
                                 int enemy_view);

/* The last capped search's nearest closed node; returns 0 when none. */
int brainPathfinderLastSearchBest(const BrainPathfinder *pf,
                                  int *x, int *y, float *g);

/* Clear the last enemy-view window and load a new size x size one with its
 * top-left square at (x0, y0): vals row-major, same rounding as
 * brainPathfinderSetDanger. vals NULL or size 0 = clear only. */
void brainPathfinderLoadEnemyDangerWindow(BrainPathfinder *pf, int x0, int y0,
                                          int size, const float *vals);

/* Add one more size x size enemy-view window on top of the loaded ones
 * (no clear first; a square in two windows takes the later value). The
 * next brainPathfinderLoadEnemyDangerWindow clears all of them. */
void brainPathfinderAddEnemyDangerWindow(BrainPathfinder *pf, int x0, int y0,
                                         int size, const float *vals);

/* GoalHunter BUILDER_TRIP_RACE_REACH: every square an ENEMY tank starting
 * on foot at (sx, sy) can reach by drive tick t_cap, with its arrival tick.
 * One Dijkstra ordered by the enemy-view cost (compute_cost_view: terrain,
 * the enemy-view danger window, no mine penalty, no overlay, 0 shells so a
 * wall stays shut, no turn cost); the armour drain never closes a square
 * (danger only adds cost). A square's arrival tick is the drive time along
 * its cheapest path that arrives by t_cap: per step DMUL8 x 256 x the mean
 * of 1 / speed of the two squares (speed[16]: wu per tick by terrain type,
 * the boat's speed (speed[TT_BOAT]) on water in a boat); a step onto a
 * square of speed 0 is not taken. block (nblock map indices y * 256 + x,
 * may be NULL): squares a tank cannot drive onto (live pills: the pf map
 * has them as their pedestal terrain); shut like a speed-0 square, corners
 * too. Not bounded by area: only by t_cap.
 * time_order 0: as above; the heap is ordered by cost but cut by drive
 * time, so a square closes on its cheapest path and a faster, costlier one
 * is lost: the ticks are upper bounds and a square reached only that way is
 * missed. time_order 1 (GoalHunter C.TRIP_RACE_REACH_TIME_ORDER): the heap
 * is ordered by drive time, so each tick is the fastest drive and every
 * square reachable by t_cap is listed; the enemy-view danger then only
 * sets which squares are passable (it never closes one), it no longer
 * steers the path.
 * Returns the reached square count (start included, tick 0); the squares
 * are in pf->reach_sq / pf->reach_t in arrival order of the search. */
int brainPathfinderReachFlood(BrainPathfinder *pf, int sx, int sy,
                              const float speed[16], float t_cap,
                              const int32_t *block, int nblock,
                              int time_order);

/* Cost estimation (straight-line sample) */
float brainPathfinderEstimateCost(BrainPathfinder *pf,
                                   int sx, int sy, int dx, int dy, int in_boat);

/* Query */
float brainPathfinderDangerAt(BrainPathfinder *pf, int x, int y);

/* LGM travel-time estimation */
int brainPathfinderLgmTravelTicks(BrainPathfinder *pf,
                                   WORLD sx, WORLD sy, WORLD dx, WORLD dy,
                                   BYTE blessX, BYTE blessY,
                                   int maxTicks, int stuckTicks);
int brainPathfinderLgmTravelTicksMap(BrainPathfinder *pf,
                                      BYTE smx, BYTE smy, BYTE dmx, BYTE dmy,
                                      BYTE blessX, BYTE blessY,
                                      int maxTicks, int stuckTicks);

/* Longest walk any caller may ask for the positions of. 128 engine ticks is
 * twice a shell's maximum life (shellLifeTicks caps at 63 for a pillbox), and
 * the only caller is the builder pool's shell gate, which asks for
 * LGM_SHELL_PREDICT_TICKS (63) of them. Bounds the on-stack path buffer. */
#define BRAIN_LGM_WALK_PATH_MAX 128

/* The SAME walk, with the man's per-tick WORLD positions written out.
 * pathX[i]/pathY[i] is where he stands at the end of tick i+1; returns how
 * many entries were written (<= pathMax, and 0 if he could not take a step).
 * The walk is identical to brainPathfinderLgmTravelTicksMap's — same speeds,
 * same blessed-tile rule, same stuck/abort exits — so the positions belong to
 * the same trip its tick count prices. */
int brainPathfinderLgmWalkPathMap(BrainPathfinder *pf,
                                   BYTE smx, BYTE smy, BYTE dmx, BYTE dmy,
                                   BYTE blessX, BYTE blessY,
                                   int maxTicks, int stuckTicks,
                                   WORLD *pathX, WORLD *pathY, int pathMax);

/* The same walk again, from a start given in WORLD units instead of a map
 * square's centre. The engine puts the builder down on the tank's own
 * position moved LGM_START_OFFSET towards his target (lgm.c
 * lgmApplyStartOffset), not on the centre of the tank's square; a caller
 * that needs where he is tick by tick starts him there. The destination is
 * still the centre of square (dmx, dmy), as lgmNewPrimaryRequest sets it. */
int brainPathfinderLgmWalkPath(BrainPathfinder *pf,
                                WORLD sx, WORLD sy, BYTE dmx, BYTE dmy,
                                BYTE blessX, BYTE blessY,
                                int maxTicks, int stuckTicks,
                                WORLD *pathX, WORLD *pathY, int pathMax);

/* The man's speed on square (mx, my) as every LGM walk sim above sees it:
 * the terrain speed, or 0 on a square marked LGM-impassable. 0 means he
 * cannot walk there. */
int brainPathfinderLgmManSpeed(BrainPathfinder *pf, BYTE mx, BYTE my);

/* The squares the LGM walk above could ever end on, from start (smx, smy):
 * one flood over the squares he can step onto (man speed > 0, or the
 * blessed square), 4-way, with the map's edge wrapping as the walk's
 * BYTE square maths does. mark[my * 256 + mx] is set to 1 on each
 * such square and 0 on the rest (256 * 256 bytes). Returns the
 * count of marked squares, or -1 (mark not filled) with no map, no memory,
 * or an abort.
 *
 * It is NOT the same answer as the walk. The walk is not a search: each
 * tick the man heads straight at the target and slides along what stops
 * him, so he can get stuck on a square the flood reaches. What holds is
 * one way only: a square left at 0 is one the walk never reaches
 * (brainPathfinderLgmTravelTicksMap gives -1 for it, start square apart);
 * a square at 1 may be reached or not. */
int brainPathfinderLgmReachFlood(BrainPathfinder *pf, BYTE smx, BYTE smy,
                                 BYTE blessX, BYTE blessY, uint8_t *mark);

/* LGM overlay: clear all, then mark (mx,my) tiles the LGM can't cross
 * (live pills, enemy bases) and tiles he crosses at road speed whatever the
 * terrain (dead pills: mapGetManSpeed with man_dead_pill_terrain_speed 0).
 * Brain stamps these each tick before LGM reach checks. A blocked mark is
 * not overwritten by a road mark. */
#define BRAIN_PF_LGM_BLOCKED 1
#define BRAIN_PF_LGM_ROAD    2
/* The brain map's terrain type for road: the lgm_man_speed index. */
#define BRAIN_PF_TERRAIN_ROAD 4
void brainPathfinderClearLgmBlock(BrainPathfinder *pf);
void brainPathfinderSetLgmBlock(BrainPathfinder *pf, BYTE mx, BYTE my);
void brainPathfinderSetLgmRoad(BrainPathfinder *pf, BYTE mx, BYTE my);

/* The man's walk speed on terrain `type` (0..15), or on his blessed tile when
 * `type` is -1, for every LGM walk sim above. Speed is clamped to 0..255.
 * Out-of-range types are ignored. */
void brainPathfinderSetManSpeed(BrainPathfinder *pf, int type, int speed);

/* The man's arrival box half-size (the lgm_arrive_tolerance rule) for every
 * LGM walk sim above. A value outside 1..255 is ignored. */
void brainPathfinderSetLgmArrive(BrainPathfinder *pf, int tolerance);

/* Tank travel-time estimation (straight-line, tick-by-tick simulation) */
int brainPathfinderEstimateTankTravelTicks(BrainPathfinder *pf,
                                            int sx, int sy,
                                            int dx, int dy,
                                            int in_boat,
                                            int maxTicks, int stuckTicks);

/* Debug: trace full path after a completed search.
 * Fills path_x/path_y arrays, returns number of steps (0 if no path). */
int brainPathfinderTracePath(BrainPathfinder *pf,
                              int *path_x, int *path_y, int max_steps);

/* Like brainPathfinderTracePath but takes explicit destination and
 * skips the pf->status check. Use this after a cost_to call: cost_to
 * resets status/dest to -1 at the end (so the next path_to starts
 * fresh) but the closed/parent state is still readable in the current
 * epoch, which is enough to walk the path. Returns 0 if dest isn't in
 * the closed set (i.e., the search didn't reach it). */
int brainPathfinderTraceLastSearchPath(BrainPathfinder *pf,
                                        int dx, int dy,
                                        int *path_x, int *path_y,
                                        int max_steps);

/* Scan influence grid for front-line cells (where positive/negative neighbors meet).
 * Writes up to max_points pairs into out_x[], out_y[].
 * Skips cells where both values are 0 (unclaimed vs unclaimed).
 * Returns number of front-line points found. */
int brainPathfinderFindFrontLine(BrainPathfinder *pf,
                                  int *out_x, int *out_y, int max_points);

/* ── Shot path simulation ──────────────────────────────────────
 * Quick geometric simulation of a shell flying from (origin_wx,
 * origin_wy) toward (target_wx, target_wy), as if fired by a tank
 * or pillbox. Mirrors the real shell physics from shellsAddItem +
 * shellsUpdate (shell_speed, the shell_start_add initial offset, the
 * 24.8 fixed-point per-tick step) so tile crossings match what an
 * actual fired shell would touch. The numbers come off the
 * pathfinder, which the bot manager pushes each think — these have
 * no sim to read and must not fall back to the constants, or a
 * tuned sim would fire one shell and predict another.
 *
 * Does NOT short-circuit on collision — the full geometric flight
 * to the shooter's max range is recorded. Callers can intersect
 * the returned tiles against terrain/objects themselves. */

#define BRAIN_SHOT_SHOOTER_TANK 0
#define BRAIN_SHOT_SHOOTER_PILL 1

/* hit_type: 0 = map tile traversal, 1 = tank hit at this position.
 * When hit_type==1, hit_id is the player number of the tank hit
 * and mx/my is the tile the shell was on when the hit occurred. */
typedef struct {
  uint8_t mx;
  uint8_t my;
  uint8_t hit_type;
  uint8_t hit_id;
} BrainShotTile;

#define BRAIN_SHOT_HIT_TILE 0
#define BRAIN_SHOT_HIT_TANK 1

/* Tank position for simulate_shot_with_tanks. */
typedef struct {
  WORLD wx, wy;
  uint8_t player_num;
} BrainShotTankPos;

/* Returns the number of unique tiles written to out_tiles
 * (de-duplicated against the previous tile, never against earlier
 * tiles — a shot that loops would record both visits, but real
 * shells fly straight so this is a non-issue).
 *
 * pf:           the pathfinder carrying this sim's shell rules.
 * shooter_type: BRAIN_SHOT_SHOOTER_TANK or BRAIN_SHOT_SHOOTER_PILL.
 * sight_len:    tank's sightLen (1..gunsight_max). Pass 0 to use
 *               the pathfinder's gunsight_max. Ignored when
 *               shooter_type is PILL (the pill's shell flies
 *               pill_fire_length).
 *
 * The angle is the one each shooter's own code fires at: utilCalcAngle
 * for a pill (pillsTargetTank), shellAngleFromTarget for a tank (when
 * shot_sim_exact is 0, shellAngleFromTarget for both).
 *
 * Returns 0 if pf is NULL, origin == target, out_tiles is NULL, or
 * max_tiles<=0. Stops early (returning max_tiles) if the buffer fills. */
int brainPathfinderSimulateShot(const BrainPathfinder *pf,
                                 WORLD origin_wx, WORLD origin_wy,
                                 WORLD target_wx, WORLD target_wy,
                                 int shooter_type, int sight_len,
                                 BrainShotTile *out_tiles, int max_tiles);

/* Same as brainPathfinderSimulateShot but takes the firing angle
 * directly (0..255 bradians, FLOAT) instead of deriving it from
 * origin → target geometry. Use this when you want a bit-exact
 * match to a real shell — the engine stores tank.angle as a float
 * and shellsAddItem fires at that exact value, so a brain that has
 * the float angle (BrainInfo.tank_angle) gets sub-brad precision by
 * passing it here. Integer callers can promote freely. */
int brainPathfinderSimulateShotAngle(const BrainPathfinder *pf,
                                     WORLD origin_wx, WORLD origin_wy,
                                     float angle,
                                     int shooter_type, int sight_len,
                                     BrainShotTile *out_tiles, int max_tiles);

/* Same as brainPathfinderSimulateShot but also checks for tank hits.
 * Tank positions are passed via tanks/num_tanks. When the shell enters
 * a tank's hit zone (utilIsTankHit with tank_hit_radius: the engine's
 * circle, or its 128 box under BOLO_LEGACY_SQUARE_COLLISION), a
 * hit_type=1 entry is emitted at that point in the sequence
 * (interspersed with tile entries). The shell stops on the first tank
 * hit (same as the engine). owner_player is the firing player — own
 * tank is excluded from hit checks. With shot_sim_exact 0 the test is
 * the old 128 box. */
int brainPathfinderSimulateShotWithTanks(const BrainPathfinder *pf,
                                          WORLD origin_wx, WORLD origin_wy,
                                          WORLD target_wx, WORLD target_wy,
                                          int shooter_type, int sight_len,
                                          const BrainShotTankPos *tanks, int num_tanks,
                                          uint8_t owner_player,
                                          BrainShotTile *out_tiles, int max_tiles);

/* ── Serialization (for exact trace replay) ────────────────── */

/* Serialize the full pathfinder state (grids, config, Dijkstra slates)
 * into a malloc'd binary blob. Returns the blob and sets *out_size.
 * Caller frees with free(). Returns NULL on failure. */
unsigned char *brainPathfinderSerialize(BrainPathfinder *pf, size_t *out_size);

/* Restore pathfinder state from a blob previously returned by
 * brainPathfinderSerialize. Returns 1 on success, 0 on failure.
 * Does NOT allocate the pathfinder itself — caller must pass an
 * existing (created) BrainPathfinder. */
int brainPathfinderDeserialize(BrainPathfinder *pf,
                                const unsigned char *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* BRAIN_PATHFINDER_H */
