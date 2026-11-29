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

/*
 * gh_pt2_v2.c -- the pill take evaluator v2 in C (pilltake_v2.lua,
 * pt2_start.lua and the shadow.lua ray walks it uses).
 *
 * This is a line-by-line port of pilltake_v2.lua M.evaluate_lua. The Lua
 * stays the reference: the parity test (tests/unit/test_gh_pt2_v2_parity.c)
 * runs both on the same inputs and compares a digest of every field of
 * the result and of the map reads.
 *
 * Rules the port keeps, so the result is the same as the Lua's:
 *   - Every Lua number is a C double, and each expression keeps the Lua's
 *     order of operations. shadow.lua's f32() is a (float) cast here.
 *     sin, cos, atan, atan2, fmod and floor are the same C library calls
 *     LuaJIT makes. math.rad is x * 0.017453292519943295 (LuaJIT's). The
 *     Lua's x ^ 2 is x * x here. tostring of a number is "%.14g".
 *   - Every callback in inp and inp.env is called with the same arguments
 *     as the Lua calls it. env.ttype and env.pill_on are called once per
 *     square per step (the map does not change inside one step) and the
 *     other reads use the answer; env.count_reads(n), when given, gets the
 *     number of ttype reads taken from that cache. env.is_ally and
 *     env.cover_of_pill are called once per pill per step.
 *   - env.base_stops is not called for a square with no entry in
 *     env.base_at (when given): U.base_tile_stops_tank_shell returns false
 *     there before it reads anything.
 *   - Every table.sort with an order function is LuaJIT's quicksort
 *     (lib_table.c auxsort), step for step, so equal keys end in the same
 *     order.
 *   - Tables the Lua shares (a ray view and its base ray's square lists,
 *     the lane of the chosen aim, the plan's extra table, the wall
 *     search's paths) are one table in the result here too.
 *   - The job cache (rays, square reads, square facts) lives as long as
 *     the Lua's job.cache: one group run, or one lone evaluate.
 *   - The evaluate stops at the same points as the Lua's slicer (unit()
 *     in evaluate_lua) and goes on from there at the next step.
 */

#include "gh_pt2_v2.h"
#include "gh_pt2_walk.h"
/* Two engine calls for the C lgm_reach (cr_reach). Declared here, not by
 * including brain_lua_glue.h / brain_pathfinder.h: those bring windows.h
 * into this file, whose near/far macros and QueryPerformanceCounter
 * declaration clash with the names here. Same signatures as there. */
typedef struct BrainPathfinder BrainPathfinder;
BrainPathfinder *brainCoreLgmWalkPathfinder(lua_State *L, int idx);
int brainPathfinderLgmTravelTicksMap(BrainPathfinder *pf,
                                     unsigned char smx, unsigned char smy,
                                     unsigned char dmx, unsigned char dmy,
                                     unsigned char blessX, unsigned char blessY,
                                     int maxTicks, int stuckTicks);

#include <lauxlib.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <malloc.h>   /* _heapmin (PT2_V2_DOLL_HEAP_TRIM) */
#elif defined(__GLIBC__)
#include <malloc.h>   /* malloc_trim (PT2_V2_DOLL_HEAP_TRIM) */
#endif

/* PT2_WALK_CHECK=1 (a check build only, never shipped): every tank shot
 * walk runs both ways (ts_walk_ticks and ts_walk_jump) and the results
 * are compared. */
#ifndef PT2_WALK_CHECK
#define PT2_WALK_CHECK 0
#endif

/* PT2_DDA_CHECK=1 (a check build only, never shipped): every jump walk
 * also runs the jump walk as it was (ts_walk_jump_div, a division per
 * square change), and the change ticks and squares of the whole life
 * are made both ways (pt2w_next2 and Pt2wAxis). All results are
 * compared; the counts go to stderr. */
#ifndef PT2_DDA_CHECK
#define PT2_DDA_CHECK 0
#endif

/* PT2_AIMW_CHECK=1 (a check build only, never shipped): every aim_wide
 * call also runs aim_wide as it was (every 1/16 brad sample each side,
 * no known clear shots) and compares the answer and the shot count; the
 * counts go to stderr. */
#ifndef PT2_AIMW_CHECK
#define PT2_AIMW_CHECK 0
#endif

/* aim_wide's known clear shots kept for one origin (aw_note). */
#define PT2_AWM_N 16

/* ── Engine constants (shadow.lua) ──────────────────────────────────── */
#define PT2_RADIANS_MAX   (2.0 * 3.14159)
#define PT2_SHELL_SPEED   32.0
#define PT2_START_ADD     5.0
#define PT2_SHELL_LIFE    8.0
#define PT2_PILL_FIRE_LEN 8.5
#define PT2_TANK_FIRE_LEN 7.0
#define PT2_TS_MAX_TANKS 64
#define PT2_TANK_HIT_R    112.0
#define PT2_LUA_RAD       0.017453292519943295
#define PT2_PI            3.141592653589793
#define PT2_TWO_PI        (2 * 3.141592653589793)
#define PT2_MAX_T         128   /* > life_ticks(8.5) = 64 */
#define PT2_MAXAIMS       9
#define PT2_MAP_SQ        65536
#define PT2_TT_N          64    /* inp.c_std.cost keys 0 .. 63 */
#define PT2_STD_LIST      8     /* inp.c_std.water / nobuild: at most 8 */
#define PT2_STAY_MAX      32    /* inp.c_std.rects: at most 32 */
#define PT2_MAXRADII      16
#define WS_MAXK           8     /* the wall search: at most 8 blockers */

/* Wedge edge margins (pilltake_v2.lua). */
#define EDGE_IN 24
#define SLACK   4
#define NBIN    128
enum { K_NONE, K_WALL, K_HALF, K_BOAT, K_FOREST, K_ALLY, K_HOST };

/* The slicer's unit weights (P1b, Andrew approved Nov 23). */
#define SLICE_W_CAST  2
#define SLICE_W_SHOT  2
#define SLICE_W_NODE  2
#define SLICE_W_POINT 3
#define SLICE_PER_SURVIVOR 52
#define S6_TRIES 32

/* pt2_start.lua */
#define LGM_BUILD_TIME   20
#define LGM_TICKS_PER_SQ 16
#define SHELL_ARMOUR     5
#define HEAT_MAX_HITS    4

static const double s_aims9[PT2_MAXAIMS][2] = {
    { 128, 128 }, { 24, 24 }, { 255 - 24, 24 }, { 24, 255 - 24 }, { 255 - 24, 255 - 24 },
    { 128, 24 }, { 231, 128 }, { 128, 231 }, { 24, 128 },
};
/* pilltake_v2 M.FIRE_AIMS: attack_shield's fire aims (AIM_INSET_FIRE 16),
 * the points aim_wide turns the gun to. */
static const double s_fire9[PT2_MAXAIMS][2] = {
    { 128, 128 }, { 16, 16 }, { 240, 16 }, { 16, 240 }, { 240, 240 },
    { 128, 16 }, { 240, 128 }, { 128, 240 }, { 16, 128 },
};

/* Block kinds (shadow.lua). */
enum { BK_ALLY_PILL, BK_PLANNED, BK_WALL, BK_HALF_WALL, BK_BOAT, BK_FOREST };
static const char *s_bk_name[] = { "ally_pill", "planned", "wall", "half_wall", "boat", "forest" };

/* tank_shot why. */
enum { TS_OK, TS_SHORT, TS_WALL, TS_PILL, TS_BASE, TS_PLANNED, TS_BOAT, TS_TANK, TS_NARROW };
static const char *s_ts_name[] = { "ok", "short", "wall", "pill", "base", "planned", "boat", "tank", "narrow" };

/* Why codes for rejects and leeway points. */
enum { W_NONE, W_A_OUT, W_OUTGOING, W_OVERLAP, W_CHAIN, W_QMARK, W_CANT };

/* Square facts (slot_ok's ctx.sqf). */
enum { SF_NIL, SF_TRUE, SF_AREA, SF_PILL, SF_WALL, SF_NOBUILD };
static const char *s_sf_name[] = { "", "", "area", "pill", "wall", "not_buildable" };

/* The profile macros of gh_pt2_old.c: no profile here. */
#define PCALL(e, L, na, nr, cat) lua_call((L), (na), (nr))
#define PCOUNT(e, cat) do { } while (0)
#define PTIME(e, cat, stmt) do { stmt; } while (0)

/* ── PT2_C_PROF: the section profiler (debug only, log only) ─────────
 * gh_pt2_v2.prof(true) turns it on for this lua_State. Each timed
 * function pushes its section on a stack when it starts and pops it
 * when it returns. The time since the last push or pop goes to the
 * section on top, so each section gets its own (self) time and the
 * rows add up to the time spent in begin and step. other_begin and
 * other_step are the time in l_begin / l_step that is in no section.
 * gh_pt2_v2.prof_take() gives { [section] = { n, us } } and the
 * counts, and starts again from zero. When the profiler is off, each
 * timed function costs one test of a thread-local pointer (t_pf). */
enum {
    P_other_begin,
    P_other_step,
    P_std_setup,
    P_ev_read_inp,
    P_step_reads,
    P_step_end,
    P_slots_push,
    P_pill_index,
    P_aim_wedges,
    P_centre_wedges,
    P_wedge_set,
    P_offsets,
    P_sq_read,
    P_points_of_ring,
    P_cant,
    P_A_in_range,
    P_point_of_ring,
    P_eval_point,
    P_tank_shot,
    P_tank_shot_walk,
    P_tank_shot_walk_angle,
    P_aim_wide,
    P_nudge_aim,
    P_predict,
    P_base_ray,
    P_ray_view,
    P_cast,
    P_cast_walk,
    P_pills_in_range,
    P_clear_aims_of,
    P_full_of,
    P_plan_point,
    P_plan_empty,
    P_search_walls_all,
    P_sqf_get,
    P_slot_ok,
    P_ws_input_key,
    P_ws_run,
    P_ws_enum,
    P_ws_dfs,
    P_ws_take,
    P_ws_keys,
    P_wm_store,
    P_wm_load,
    P_trip,
    P_confirm_plan,
    P_start_check,
    P_wall_ticks,
    P_rise_check,
    P_rise_shells,
    P_trip_ticks,
    P_lgm_ticks,
    P_pill_speed,
    P_ps_pill_interval,
    P_extra_cover,
    P_leeway,
    P_blocker_place,
    P_score_of,
    P_rerank,
    P_hold_point,
    P_hold_safe,
    P_memo_get,
    P_memo_put,
    P_push_result,
    P_push_rec,
    P_lsort,
    P_lgm_reach_c,
    P_cb_anger_of,
    P_cb_banned,
    P_cb_count_reads,
    P_cb_cover_of_pill,
    P_cb_is_ally,
    P_cb_lgm_reach,
    P_cb_lgm_ticks,
    P_cb_pill_interval,
    P_cb_pill_name,
    P_cb_pill_on,
    P_cb_score_fn,
    P_cb_square_test,
    P_cb_ttype,
    P_cb_v2_wkey,
    P_hit_key,
    P_hit_ref,
    P_hit_emu,
    P_hit_copy,
    P_pcc_part,
    P_plan_pc,
    P_dl_track,
    P_N
};
static const char *s_pf_name[] = {
    "other_begin",
    "other_step",
    "std_setup",
    "ev_read_inp",
    "step_reads",
    "step_end",
    "slots_push",
    "pill_index",
    "aim_wedges",
    "centre_wedges",
    "wedge_set",
    "offsets",
    "sq_read",
    "points_of_ring",
    "cant",
    "A_in_range",
    "point_of_ring",
    "eval_point",
    "tank_shot",
    "tank_shot_walk",
    "tank_shot_walk_angle",
    "aim_wide",
    "nudge_aim",
    "predict",
    "base_ray",
    "ray_view",
    "cast",
    "cast_walk",
    "pills_in_range",
    "clear_aims_of",
    "full_of",
    "plan_point",
    "plan_empty",
    "search_walls_all",
    "sqf_get",
    "slot_ok",
    "ws_input_key",
    "ws_run",
    "ws_enum",
    "ws_dfs",
    "ws_take",
    "ws_keys",
    "wm_store",
    "wm_load",
    "trip",
    "confirm_plan",
    "start_check",
    "wall_ticks",
    "rise_check",
    "rise_shells",
    "trip_ticks",
    "lgm_ticks",
    "pill_speed",
    "ps_pill_interval",
    "extra_cover",
    "leeway",
    "blocker_place",
    "score_of",
    "rerank",
    "hold_point",
    "hold_safe",
    "memo_get",
    "memo_put",
    "push_result",
    "push_rec",
    "lsort",
    "lgm_reach_c",
    "cb_anger_of",
    "cb_banned",
    "cb_count_reads",
    "cb_cover_of_pill",
    "cb_is_ally",
    "cb_lgm_reach",
    "cb_lgm_ticks",
    "cb_pill_interval",
    "cb_pill_name",
    "cb_pill_on",
    "cb_score_fn",
    "cb_square_test",
    "cb_ttype",
    "cb_v2_wkey",
    "hit_key",
    "hit_ref",
    "hit_emu",
    "hit_copy",
    "pcc_part",
    "plan_pc",
    "dl_track"
};
enum {
    C_walk_cast_steps,
    C_walk_tshot_steps,
    C_rise_inner,
    C_tt_miss,
    C_po_hit,
    C_po_miss,
    C_ring_points,
    C_steps,
    C_ts_reuse,
    C_aw_short,
    C_aw_saved,
    C_reach_c,
    /* the tank shot walk split (tank_shot_walk_angle, log only): counts
     * of every walk, and the zw_ns_* sums of the sampled walks (1 in
     * ZW_SAMPLE), as TSC ticks here and ns in prof_take */
    C_zw_walks,
    C_zw_jump,
    C_zw_ticks,
    C_zw_tank_walks,   /* walks with other tanks in the evaluate */
    C_zw_tank_kept,    /* tanks the path box kept, summed */
    C_zw_tank_none,    /* walks with tanks where the box kept none */
    C_zw_lane_out,
    C_zw_boats,
    C_zw_extra_walks,
    C_zw_extra_n,
    C_zw_extra_find,
    C_zw_extra_scan,
    C_zw_bs_calls,
    C_zw_bs_lua,
    C_zw_nl,
    C_zw_why_ok,
    C_zw_why_short,
    C_zw_why_wall,
    C_zw_why_pill,
    C_zw_why_base,
    C_zw_why_planned,
    C_zw_why_boat,
    C_zw_why_tank,
    C_zw_smp,
    C_zw_smp_jump,
    C_zw_out,
    C_zw_ns_out,
    C_zw_ns_setup,
    C_zw_ns_reserve,
    C_zw_ns_loop,
    C_zw_ns_loop_jump,
    C_zw_ns_after,
    C_zw_ns_whole,
    C_zw_ns_timer,
    C_zw_ns_qpc,
    C_zw_ns_rewalk,
    C_zw_tsc_mhz,
    /* the cache study parts (log only): *_t are times (pf ticks here,
     * us in prof_take), the rest are counts; see PT_ENTER */
    C_pt_evals,
    C_pt_lazy_evals,
    C_pt_filter_t,
    C_pt_ring_t,
    C_pt_shot_t,
    C_pt_stub_t,
    C_pt_ray_t,
    C_pt_rej_t,
    C_pt_score_fn_t,
    C_pt_full_of_t,
    C_pt_plan_t,
    C_pt_plan_empty_t,
    C_pt_score_of_t,
    C_pt_rerank_t,
    C_pt_leeway_t,
    C_pt_sort_t,
    C_pt_hold_t,
    C_pt_ring_n,
    C_pt_shot_ok,
    C_pt_stub_n,
    C_pt_must_cut,
    C_pt_lazy_n,
    C_pt_full_rec,
    C_pt_rej_n,
    C_pt_tank_pts,
    C_pt_tank_rej,
    C_pt_score_fn_n,
    C_pt_full_of_n,
    C_pt_singles,
    C_pt_single_plans,
    C_pt_plan_skipped,
    C_pt_plan_cut,
    C_pt_plan_n,
    C_pt_plan_ph1,
    C_pt_plan_ph2,
    C_pt_plan_ph3,
    C_pt_plan_ph4,
    C_pt_plan_ph5,
    C_pt_plan_ph1_t,
    C_pt_plan_ph2_t,
    C_pt_plan_ph3_t,
    C_pt_plan_ph4_t,
    C_pt_plan_ph5_t,
    C_pt_leeway_n,
    C_N
};
static const char *s_pc_name[] = {
    "walk_cast_steps",
    "walk_tshot_steps",
    "rise_inner",
    "tt_miss",
    "po_hit",
    "po_miss",
    "ring_points",
    "steps",
    "ts_reuse",
    "aw_short",
    "aw_saved",
    "reach_c",
    "zw_walks",
    "zw_jump",
    "zw_ticks",
    "zw_tank_walks",
    "zw_tank_kept",
    "zw_tank_none",
    "zw_lane_out",
    "zw_boats",
    "zw_extra_walks",
    "zw_extra_n",
    "zw_extra_find",
    "zw_extra_scan",
    "zw_bs_calls",
    "zw_bs_lua",
    "zw_nl",
    "zw_why_ok",
    "zw_why_short",
    "zw_why_wall",
    "zw_why_pill",
    "zw_why_base",
    "zw_why_planned",
    "zw_why_boat",
    "zw_why_tank",
    "zw_smp",
    "zw_smp_jump",
    "zw_out",
    "zw_ns_out",
    "zw_ns_setup",
    "zw_ns_reserve",
    "zw_ns_loop",
    "zw_ns_loop_jump",
    "zw_ns_after",
    "zw_ns_whole",
    "zw_ns_timer",
    "zw_ns_qpc",
    "zw_ns_rewalk",
    "zw_tsc_mhz",
    "pt_evals",
    "pt_lazy_evals",
    "pt_filter_t",
    "pt_ring_t",
    "pt_shot_t",
    "pt_stub_t",
    "pt_ray_t",
    "pt_rej_t",
    "pt_score_fn_t",
    "pt_full_of_t",
    "pt_plan_t",
    "pt_plan_empty_t",
    "pt_score_of_t",
    "pt_rerank_t",
    "pt_leeway_t",
    "pt_sort_t",
    "pt_hold_t",
    "pt_ring_n",
    "pt_shot_ok",
    "pt_stub_n",
    "pt_must_cut",
    "pt_lazy_n",
    "pt_full_rec",
    "pt_rej_n",
    "pt_tank_pts",
    "pt_tank_rej",
    "pt_score_fn_n",
    "pt_full_of_n",
    "pt_singles",
    "pt_single_plans",
    "pt_plan_skipped",
    "pt_plan_cut",
    "pt_plan_n",
    "pt_plan_ph1",
    "pt_plan_ph2",
    "pt_plan_ph3",
    "pt_plan_ph4",
    "pt_plan_ph5",
    "pt_plan_ph1_t",
    "pt_plan_ph2_t",
    "pt_plan_ph3_t",
    "pt_plan_ph4_t",
    "pt_plan_ph5_t",
    "pt_leeway_n"
};
typedef char pt2_pc_names_ok[(sizeof(s_pc_name) / sizeof(s_pc_name[0]) == C_N) ? 1 : -1];
#define PF_DEPTH 64
typedef struct {
    int     on;
    int     sp, skip;
    int     stk[PF_DEPTH];
    int64_t last;
    int64_t tk[P_N];
    double  n[P_N];
    double  cnt[C_N];
    uint64_t zw_n;              /* walks seen, for the 1 in ZW_SAMPLE pick */
    /* the cache study (log only): planned single keys, stub and record set hashes */
#define PT_CUT_MAX 2048
    int      pt_ncut;
    int      pt_cut[PT_CUT_MAX];
    uint64_t pt_stub_h, pt_rec_h;
    int64_t  zw_tsc0, zw_qpc0;  /* the TSC calibration start */
} Pt2Prof;
#if defined(_WIN32)
__declspec(dllimport) int __stdcall QueryPerformanceCounter(long long *count);
__declspec(dllimport) int __stdcall QueryPerformanceFrequency(long long *freq);
static int64_t pf_clock(void) { long long v; QueryPerformanceCounter(&v); return (int64_t)v; }
static double pf_tick_us(void) {
    static double us = 0;
    if (us == 0) { long long f; QueryPerformanceFrequency(&f); us = 1e6 / (double)f; }
    return us;
}
#else
#include <time.h>
static int64_t pf_clock(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
static double pf_tick_us(void) { return 1e-3; }
#endif
#if defined(_MSC_VER)
#define PF_TLS __declspec(thread)
#else
#define PF_TLS __thread
#endif
static PF_TLS Pt2Prof *t_pf;
/* the cache study parts (log only): see PT_ENTER */
static PF_TLS int t_pt_part, t_pt_tank, t_pt_ph;
static PF_TLS int64_t t_pt_aim;
/* The walk split timer: the TSC on x86 (a few ns a read), else pf_clock.
 * prof_take turns the TSC sums to ns by the TSC rate against pf_clock
 * since the first sample. */
#define ZW_SAMPLE 64
#define ZW_OUT_TSC 100000   /* TSC ticks: about 22 us at 4.6 GHz */
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#define ZW_TSC() ((int64_t)__rdtsc())
#define ZW_HAS_TSC 1
#elif defined(__x86_64__) || defined(__i386__)
#include <x86intrin.h>
#define ZW_TSC() ((int64_t)__rdtsc())
#define ZW_HAS_TSC 1
#else
#define ZW_TSC() pf_clock()
#define ZW_HAS_TSC 0
#endif
static void pf_push(int s) {
    Pt2Prof *p = t_pf;
    p->n[s] += 1;
    if (p->sp + 1 >= PF_DEPTH) { p->skip++; return; }
    int64_t t = pf_clock();
    p->tk[p->stk[p->sp]] += t - p->last;
    p->last = t;
    p->stk[++p->sp] = s;
}
static void pf_pop(void) {
    Pt2Prof *p = t_pf;
    if (p->skip) { p->skip--; return; }
    int64_t t = pf_clock();
    p->tk[p->stk[p->sp]] += t - p->last;
    p->last = t;
    if (p->sp > 0) p->sp--;
}
/* the start of a begin or step: the stack is cleared (a luaL_error or a
 * yield left it as it was) and root is the section of no function */
static void pf_enter(Pt2Prof *p, int root) {
    t_pf = p->on ? p : NULL;
    t_pt_part = 0; t_pt_ph = 0;
    if (!t_pf) return;
    p->sp = 0; p->skip = 0; p->stk[0] = root;
    p->n[root] += 1;
    p->last = pf_clock();
}
static void pf_leave(void) {
    Pt2Prof *p = t_pf;
    if (!p) return;
    int64_t t = pf_clock();
    p->tk[p->stk[p->sp]] += t - p->last;
    p->sp = 0;
    t_pf = NULL;
}
#define PB(s) do { if (t_pf) pf_push(s); } while (0)
#define PE() do { if (t_pf) pf_pop(); } while (0)
/* the hit path's own zones (hit_*, pcc_part, plan_pc, dl_track): their
 * timer calls cost about 600 us per evaluate, so they are in a build
 * with PT2_V2_HIT_ZONES only */
#ifdef PT2_V2_HIT_ZONES
#define HB(s) PB(s)
#define HE() PE()
#else
#define HB(s) do { } while (0)
#define HE() do { } while (0)
#endif
#define PC(c, k) do { if (t_pf) t_pf->cnt[c] += (k); } while (0)
#define PLC(s, L, na, nr) do { PB(s); lua_call((L), (na), (nr)); PE(); } while (0)
/* The cache study parts (log only, with the profiler on): the time of the
 * outermost part function on the stack goes to its C_pt_*_t counter; a
 * part function called inside another part adds nothing. t_pt_part is 0
 * outside every part. Inside a ring point (point_of_ring) eval_point also
 * marks the end of the shot test (t_pt_aim) and a tank stop (t_pt_tank),
 * and score_fn is timed on its own. t_pt_ph tags the plan_point calls by
 * the ev_run branch. gh_pt2_v2.prof_cut() gives the planned singles of the
 * evaluate. None of it changes a result. */
#define PT_ENTER(c) int64_t pt0_ = 0; int pt_mine_ = 0; \
    if (t_pf && !t_pt_part) { t_pt_part = (c); pt_mine_ = 1; pt0_ = pf_clock(); }
#define PT_LEAVE(c) do { if (pt_mine_) { t_pf->cnt[c] += (double)(pf_clock() - pt0_); t_pt_part = 0; } } while (0)
#define PT_PH(x) do { if (t_pf) t_pt_ph = (x); } while (0)
#define PT_KEY(e, deg) ((e)->ri * 4096 + (int)floor((deg) * 8 + 0.5))
static uint64_t pt_mix(uint64_t k) {
    k += 0x9E3779B97F4A7C15ull; k ^= k >> 30; k *= 0xBF58476D1CE4E5B9ull;
    k ^= k >> 27; k *= 0x94D049BB133111EBull; k ^= k >> 31;
    return k;
}


/* ── Arena ──────────────────────────────────────────────────────────── */
typedef struct Chunk {
    struct Chunk *next;
    size_t used, cap;
    double data[1];
} Chunk;

typedef struct {
    Chunk *head, *cur;
    size_t csz;   /* the chunk size; 0: 1 MB */
    double ntot;  /* bytes given out since the last free */
    double cb;    /* the bytes of its chunks (ar_bytes) */
} Arena;

static void ar_free(Arena *a) {
    Chunk *c = a->head;
    while (c) { Chunk *n = c->next; free(c); c = n; }
    a->head = a->cur = NULL;
    a->ntot = 0; a->cb = 0;
}

static void *ar_alloc(lua_State *L, Arena *a, size_t n) {
    n = (n + 15) & ~(size_t)15;
    for (;;) {
        Chunk *c = a->cur;
        if (c && c->used + n <= c->cap) {
            void *p = (unsigned char *)c->data + c->used;
            c->used += n;
            a->ntot += (double)n;
            return p;
        }
        if (c && c->next) {
            a->cur = c->next;
            a->cur->used = 0;
            continue;
        }
        size_t base = a->csz ? a->csz : (size_t)(1u << 20);
        size_t cap = n > base ? n : base;
        Chunk *nc = (Chunk *)malloc(sizeof(Chunk) + cap);
        if (!nc) { luaL_error(L, "gh_pt2_v2: out of memory"); return NULL; }
        nc->next = NULL; nc->used = 0; nc->cap = cap;
        a->cb += (double)cap;
        if (c) c->next = nc; else a->head = nc;
        a->cur = nc;
    }
}

/* ── Hash map: two 64-bit key words to one value ───────────────────── */
typedef union { double d; void *p; int64_t i; } HVal;
typedef struct {
    uint64_t *k1, *k2;
    HVal     *v;
    uint8_t  *u;
    int       cap, n;
} HMap;

static uint64_t hm_hash(uint64_t a, uint64_t b) {
    uint64_t h = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull + (a << 6) + (a >> 2));
    h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29;
    return h;
}

static void hm_free(HMap *m) {
    free(m->k1); free(m->k2); free(m->v); free(m->u);
    memset(m, 0, sizeof(*m));
}

static void hm_clear(HMap *m) {
    if (m->u) memset(m->u, 0, (size_t)m->cap);
    m->n = 0;
}

static HVal *hm_find(HMap *m, uint64_t a, uint64_t b) {
    if (!m->cap) return NULL;
    uint64_t mask = (uint64_t)m->cap - 1;
    uint64_t i = hm_hash(a, b) & mask;
    while (m->u[i]) {
        if (m->k1[i] == a && m->k2[i] == b) return &m->v[i];
        i = (i + 1) & mask;
    }
    return NULL;
}

static void hm_resize(lua_State *L, HMap *m, int nc) {
    int oc = m->cap;
    uint64_t *k1 = (uint64_t *)malloc(sizeof(uint64_t) * (size_t)nc);
    uint64_t *k2 = (uint64_t *)malloc(sizeof(uint64_t) * (size_t)nc);
    HVal *v = (HVal *)malloc(sizeof(HVal) * (size_t)nc);
    uint8_t *u = (uint8_t *)calloc((size_t)nc, 1);
    if (!k1 || !k2 || !v || !u) {
        free(k1); free(k2); free(v); free(u);
        luaL_error(L, "gh_pt2_v2: out of memory");
        return;
    }
    uint64_t mask = (uint64_t)nc - 1;
    for (int j = 0; j < oc; j++) {
        if (!m->u[j]) continue;
        uint64_t i = hm_hash(m->k1[j], m->k2[j]) & mask;
        while (u[i]) i = (i + 1) & mask;
        u[i] = 1; k1[i] = m->k1[j]; k2[i] = m->k2[j]; v[i] = m->v[j];
    }
    free(m->k1); free(m->k2); free(m->v); free(m->u);
    m->k1 = k1; m->k2 = k2; m->v = v; m->u = u; m->cap = nc;
}
static void hm_grow(lua_State *L, HMap *m) { hm_resize(L, m, m->cap ? m->cap * 2 : 256); }
/* PT2_V2_DOLL_HM_FIT: a map under 30% full is made again at the smallest
 * size (from 256) that holds its keys at 70% full at most */
static void hm_fit(lua_State *L, HMap *m) {
    if (m->cap <= 256 || (double)m->n * 10 >= (double)m->cap * 3) return;
    int nc = 256;
    while ((double)nc * 7 < (double)m->n * 10) nc *= 2;
    if (nc < m->cap) hm_resize(L, m, nc);
}

/* The slot of key (a, b), made when new (*isnew = 1). */
static HVal *hm_put(lua_State *L, HMap *m, uint64_t a, uint64_t b, int *isnew) {
    HVal *f = hm_find(m, a, b);
    if (f) { *isnew = 0; return f; }
    if ((m->n + 1) * 4 >= m->cap * 3) hm_grow(L, m);
    uint64_t mask = (uint64_t)m->cap - 1;
    uint64_t i = hm_hash(a, b) & mask;
    while (m->u[i]) i = (i + 1) & mask;
    m->u[i] = 1; m->k1[i] = a; m->k2[i] = b; m->v[i].i = 0;
    m->n++;
    *isnew = 1;
    return &m->v[i];
}

static uint64_t dbits(double d) {
    union { double d; uint64_t u; } o;
    if (d == 0) d = 0;   /* -0 and 0 are one Lua key */
    o.d = d;
    return o.u;
}

/* ── Pills, shared tables ──────────────────────────────────────────── */
typedef struct {
    int    has_mx;
    double mx, my, health;
    int    in_tank, pos_unknown;
    int    ally;       /* -1 not asked yet (this step) */
    int    cover_set;
    double cover;
    int    skip;       /* chain_skip: -1 not asked yet */
    uint32_t gen;      /* the step the asks above belong to */
} Pill;

/* Output memo: an object is pushed once per output (mg == the output's
 * generation), later places get the same Lua table. memo -1: a team
 * record's object (PT2_TEAM_DOLL), its memo is in Pt2Ctx.tmemo. */
typedef struct { int memo; uint32_t mg; } Memo;

/* PT2_TEAM_DOLL stats (Pt2Ctx.tst, per Lua state; gh_pt2_v2.team_stat) */
enum { TST_LOOK, TST_HIT, TST_MISS, TST_RJ_PILLN, TST_RJ_PILL, TST_RJ_VIEW, TST_RJ_TERR, TST_RJ_TANK,
       TST_PUB, TST_PUB_BYTES, TST_PUB_BIG, TST_HIT_US, TST_SH_N, TST_SH_BAD,
       TST_CL_GO, TST_CL_HOLD, TST_CL_WAIT, TST_CL_DUP, TST_CL_REQ,
       TST_NET1_N, TST_NET1_B, TST_NET1_US, TST_NET2_N, TST_NET2_B, TST_NET2_US, TST_NET4_N, TST_NET4_B, TST_NET4_US,
       TST_PUB_MIX, TST_N };
static const char *s_tst_name[TST_N] = { "look", "hit", "miss", "rj_pilln", "rj_pill", "rj_view", "rj_terr", "rj_tank",
       "pub", "pub_bytes", "pub_big", "hit_us", "sh_n", "sh_bad",
       "cl_go", "cl_hold", "cl_wait", "cl_dup", "cl_req",
       "net1_n", "net1_b", "net1_us", "net2_n", "net2_b", "net2_us", "net4_n", "net4_b", "net4_us", "pub_mix" };

/* offsets(reach): kept per floor(reach), as the Lua's OFFS. */
typedef struct { int key; int n; double *o; } Offs;

typedef struct {
    uint32_t  gen;          /* one per step */
    uint32_t *tt_stamp;
    double   *tt_val;
    uint32_t *po_stamp;
    int      *po_val;
    uint32_t *ba_stamp;
    Offs     *offs; int n_offs, cap_offs;
    uint32_t  mgen;         /* output generation */
    Pt2Prof   pf;           /* PT2_C_PROF (gh_pt2_v2.prof) */
    void     *dle;          /* PT2_V2_DOLL_EVENT_LOG (log only): DlEv */
    void     *dm;           /* PT2_V2_DOLL_MEM_LOG (log only): DmAgg */
    /* gh_pt2_v2.doll_opts (memory only, no result change):
     * real_fill  PT2_V2_DOLL_REAL_FILL: an arena's given-out count (ntot)
     *            leaves out the lane block bytes a walk gives back
     * scratch_out PT2_V2_DOLL_SCRATCH_OUT: a stored part is made in the
     *            evaluate's arena and only its kept record is copied to
     *            the slot arena
     * poison     PT2_V2_DOLL_SCRATCH_POISON (debug): the evaluate's arena
     *            is filled with 0xA5 before it is freed
     * copy_share PT2_V2_DOLL_COPY_SHARE: one copy map per evaluate and
     *            slot arena, so a part two kept records reach is copied once
     * pobj_small PT2_V2_DOLL_POBJ_SMALL: a part that is not a POINT is made
     *            without the predict query fields (PO_SMALL bytes)
     * hm_fit     PT2_V2_DOLL_HM_FIT: doll_sync makes a job map under 30%
     *            full smaller (70% full at most)
     * pobj_free  PT2_V2_DOLL_POBJ_FREE: doll_sync frees the parts no store
     *            entry needs; a part's read and child lists get smaller at
     *            pcc_pop
     * spar_kb    PT2_V2_DOLL_SPAR_CHUNK_KB: the slot arena chunk size (KB;
     *            0 = DL_SPAR_CHUNK, 64 KB)
     * heap_trim  PT2_V2_DOLL_HEAP_TRIM: after 16 MB of doll frees, the C
     *            heap gives its free pages back to the system (trim_acc:
     *            the bytes freed since the last trim) */
    int       dl_real_fill, dl_scratch_out, dl_poison, dl_copy_share, dl_pobj_small, dl_hm_fit, dl_pobj_free;
    int       dl_spar_kb, dl_heap_trim;
    double    dl_trim_acc, dl_trim_n;
    /* PT2_TEAM_DOLL: the output memo of team record objects (their Memo
     * is marked -1: a team record is read only, so its output memo is
     * kept here, by object place; tmg: the output it belongs to); the
     * team tick, player and mask (gh_pt2_v2.team_now); the stats (TST_*) */
    HMap      tmemo; uint32_t tmg;
    double    tm_now; int tm_pn, tm_set; uint32_t tm_mask;
    double    tst[TST_N];
    double    wu_tot, wu_mk;   /* PT2_SLICE_WORK_UNITS: work units of l_step (work_of) */
} Pt2Ctx;

typedef struct { int64_t sq; double shots; int kind; double t; int pill; Memo m; } Blk;

/* A ray: a base ray (src = NULL: shadow.cast's own table) or a view of
 * one (ray_view: it shares the base's sq and sq_t tables, and its block
 * table when no planned blocker is on the ray). */
typedef struct Ray {
    double  angle;
    int     tank;
    double  t;
    int     link;     /* pill index, 0 = none */
    double  link_t;
    double  cover, front;
    int     n_sq, n_block;
    int64_t *sq;
    double  *sq_t;
    Blk    **blk;
    double  end_x, end_y;
    int     X;
    struct Ray *src;
    int     own_blk;
    int     cut_blk, cut_front, cut;
    int     has_bar;
    double  bar;
    int     link_cover, ok;
    Memo    m, m_sq, m_sqt, m_bl;
} Ray;

typedef struct { int n, cap; int *v; Memo m, m_ic; } PList;
typedef struct { int n; int64_t *v; Memo m; } Lane;
typedef struct { int n; int v[PT2_MAXAIMS]; Memo m; } Aims;
typedef struct { int n; int ai[PT2_MAXAIMS]; Lane *ln[PT2_MAXAIMS]; Memo m; } Lanes;
typedef struct { int n, cap; int64_t *sq; double *shots; Memo m; } Extra;
typedef struct { int n; Ray **v; Memo m; } RayList;
typedef struct { int n; int *v; Memo m; } IList;
typedef struct { int64_t sq; double mx, my, shots; int kind_pill; } PlanE;
typedef struct { int n, cap; PlanE *v; Memo m; } Plan;
typedef struct { double x, y; int ok; int why; int why_arg; } LeePt;
typedef struct { double fx, fy, d; int safe; int why_pill; } Hold;
typedef struct { double mx, my, shots; } PlanSq;
typedef struct { double mx, my, cover_now; int np; PlanSq *pl; } StartPill;
typedef struct {
    double mx, my, cover_now;
    int has_to; double to;
    int np; PlanSq *pl;      /* np < 0: no planned */
    int has_count, count;
} StartLink;
typedef struct { double sq, mx, my, shots; } XWall;
/* rec.wall_base */
typedef struct { Ray *r; double need; int n_on; int64_t *on_sq; double *on_v; } UBase;
typedef struct { int nf; int64_t *forbid; int nU; UBase *U; } WallBase;
/* rec.slot_memo */
typedef struct { int n, cap; int64_t *sq; uint8_t *v; } SlotMemo;

/* Optional record fields. */
#define RF_EXTRA_IN  0x00001
#define RF_OMXY      0x00002
#define RF_POS       0x00004
#define RF_BASE      0x00008
#define RF_PLAN      0x00010
#define RF_SCORED    0x00020
#define RF_UNSEARCH  0x00040
#define RF_BAND      0x00080
#define RF_LEEWAY    0x00100
#define RF_WHYUNSAFE 0x00200
#define RF_HOLD      0x00400
#define RF_START     0x00800
#define RF_KMAX      0x01000
#define RF_XCOVER    0x02000
#define RF_LAZY      0x04000
#define RF_ANEED     0x08000
#define RF_LB        0x10000
#define RF_KMIN      0x20000
#define RF_AIMNB     0x40000
#define RF_FBP       0x80000

typedef struct Rec {
    double  px, py, nudge_wu;
    PList  *T;
    RayList *rays;
    PList  *chain;
    int     chain_mode;
    int     aim_idx;
    Lane   *lane;
    Aims   *clear;
    Lanes  *lanes;
    double  aims_done;
    Extra  *extra_in;
    int     covered;
    IList  *uncovered;
    int     safe, max_ok;
    double  kills;
    int     ally_cover;
    double  need, have, depth;
    int     finish;
    unsigned flags;
    double  omx, omy;
    double  deg, cx, cy, mx, my, radius;
    double  base;
    Plan   *plan;
    Extra  *extra;
    double  n_built, blk, score;
    double  tier_min;
    int     in_band;
    double  leeway;
    LeePt  *lpts;
    Hold   *hold;
    /* start_check */
    int     start_now;
    double  exposure, shells_through;
    int     start_why;          /* 0 nil, 1 bystander, 2 armour, 3 unreachable */
    int     n_sp; StartPill *sp; int has_sp;
    int     n_sc; StartLink *sc; int has_sc;
    double  kmax;
    int     n_xc; XWall *xc;
    WallBase *wb;
    SlotMemo *sm;
    /* the lazy stub */
    double  a_need, a_bar, lb, kmin;
    int     aimnb;              /* RF_AIMNB: PT2_AIM_AVOID_CHAIN_NEIGHBOUR */
    double  bp_tier, wall_far;  /* RF_FBP: PT2_FAVOR_BLOCKER_PLACE */
    struct Rec *done;           /* the lone pass: the plan's record */
    /* PT2_V2_CACHE: the point store key of the evaluate that made this
     * record (has_ck = 0: not from the store, so its plan is not kept) */
    uint64_t ck1, ck2; int has_ck;
    /* PT2_V2_DOLL: clear and lanes are a stored record's (read only; a
     * write makes own copies first) */
    int     alsh;
    Memo    m, m_ri;
} Rec;

static const char *s_start_why[] = { NULL, "bystander", "armour", "unreachable" };

typedef struct { double deg, cx, cy, mx, my; int why, why_arg; } Reject;
typedef struct { Rec *rec; Reject *rej; } AllE;

/* A wedge (make_wedge) and a wedge set (wedge_set). */
typedef struct {
    double sq, mx, my;
    int    kind;
    double shots;
    int    pill;
    double c, lo_o, hi_o, lo_i, hi_i, near, far;
} Wedge;
typedef struct {
    int     n;
    Wedge  *list;
    int     bin_n[NBIN];
    Wedge **bin[NBIN];
    double  ax, ay;
    int     X;
} WSet;

/* A wall search solution. */
typedef struct {
    int      n;
    int64_t  sq[WS_MAXK];
    uint8_t  pill[WS_MAXK];
    uint32_t mask;
    int      keys;
    double   depth;
    int      two;
    double   trip;
    int      order[WS_MAXK];   /* 1-based places in sq */
    char     key[80];
} Sol;
typedef struct { int n, cap; Sol **v; } SolList;
/* search_walls_all's out: per aim place i (aims[i]) */
typedef struct { int has; double k; SolList sols; int best; } AimOut;
typedef struct { int nA; AimOut a[PT2_MAXAIMS]; } WSOut;

/* The job: the cache one group run keeps (pilltake_v2.lua new_cache): the
 * plain rays, the square reads and the square facts. The pills it has
 * seen are in its uservalue table ({ pills, pidx }). */
typedef struct { int kind; double shots; int pill; } SqV;
typedef struct {
    Arena  ar;
    HMap   rays;      /* (X, ray key) -> Ray * */
    HMap   sqm;       /* key -> SqV * */
    HMap   sqf;       /* sq -> SF_* */
    int64_t *sqf_new; int n_sqf_new, cap_sqf_new;   /* sqf keys not yet in the Lua cache */
    Pill **pills;     /* 1-based */
    int    npills, cap_pills;
    int    freed;
    uint64_t wsig;   /* PT2_V2_CACHE: pc_csig(e, 1) of the last run (rays, sqm, sqf read it) */
    int    wsig_set;
    /* PT2_V2_CACHE: an evaluate on this job has begun and not pushed its
     * result (pc_free keeps the store of a busy job) */
    int    busy;
    /* PT2_V2_CACHE: the ring point store, kept with the job from run to
     * run (pilltake_v2.lua keeps the job's cache table per target). par
     * holds the kept records; pts: evaluate key -> PEnt *, pls: plan key
     * -> PPlan *, flt: ring point key -> the quick filter's answer. */
    Arena  par;
    HMap   pts, pls, flt;
    /* PT2_V2_CACHE watch area (pilltake_v2.lua pc_finish, l_pc_watch):
     * rpm, per square, what the entry's runs (pc_on) read there: the
     * PCM_* bits below. */
    unsigned char *rpm;
    int    rp_n;
    /* PT2_V2_CACHE_PART_LOG (log only): the parts' read cells */
    struct PccJob *pcc;
    /* PT2_V2_DOLL: the job is kept for the whole game (per player and
     * source); its parts (pcc) say what each kept part read. drun: the
     * group run (doll_sync adds 1); dlost: a part was not marked (no
     * memory, too deep, too many slots), so pilltake_v2.lua starts a new
     * job; dsnap: the map at the last sync. */
    int    doll, drun, dlost, dsnap_set;
    unsigned dvis;
    unsigned flt_gen;     /* PT2_V2_DOLL: 1 more each time flt loses entries (the pcc filter rows) */
    unsigned char *dsnap;
    unsigned char *dacc;  /* PT2_V2_DOLL: the change classes (CH_T, CH_F) seen inside a group run */
    /* PT2_V2_DOLL_WEDGE_NARROW: the least ts_s1 (tank shell first step)
     * of the job's evaluates, for the cant test bound in doll_sync */
    double dl_s1min; int dl_s1set;
    /* PT2_V2_DOLL (log): the bytes of the standoff points and plans stored,
     * dropped by doll_sync and stored again after a drop, since the last
     * sync; dlb_bits: a bit per key hash of the dropped ones (2^23 bits) */
    double dlb_store, dlb_drop, dlb_rebuilt;
    uint64_t *dlb_bits;
    int    dl_src, dl_p;  /* PT2_V2_DOLL_EVENT_LOG (log only): the source (0 take, 1 dbl) and player */
    /* PT2_V2_DOLL: the stored points and plans of each goal pill slot
     * (PccSlot) in their own arena: a slot whose parts all go frees it */
    Arena *spar;          /* PCC_MAXSLOT arenas, or NULL */
    double sp_freed;      /* bytes freed so far (log) */
    double sp_live, sp_dead;  /* at the last sync: the stored and the dropped bytes in the slot arenas */
    double sp_dropn;      /* slot arenas dropped by PT2_V2_DOLL_SLOT_DEAD_MAX */
    /* PT2_V2_DOLL_MEM_LOG (log only): each stored record's bytes and hits
     * (DlMem); dm_zb: the bytes pc_free left for the job's GC */
    struct DlMem *dm;
    double dm_zb;
    int dm_src1;          /* the job's source + 1 (inp._v2_dl_src at begin), 0: not known */
    /* PT2_TEAM_DOLL: the team records this job holds (made or used; let go
     * when the job goes), and their bytes */
    struct TBlob **tb;
    int ntb, captb;
    double tb_bytes;
} Job;

/* -- PT2_V2_DOLL_MEM_LOG (log only) ------------------------------------
 * A side map per kept job: each stored ray, standoff point, plan and
 * filter answer, with the bytes its making took, the group run that
 * stored it and its hits (any, and in a later group run). Drops, stores
 * over a live key and job ends add to per player sums (Pt2Ctx dm) by
 * the hits the record had. gh_pt2_v2.dl_mem(job, src) writes it all with
 * the byte parts of the job and the process. It changes no result. */
static int g_dm_on;
enum { DMK_RAY, DMK_PT, DMK_PL, DMK_FLT, DMK_N };
#define DM_NHB 5
typedef struct {
    double st_n, st_b, rp_n, rp_b, hit_a, hit_l;
    double dr_n, dr_b, dr_l0_n, dr_l0_b, dr_a0_n, dr_a0_b;
    double en_n, en_b, en_l0_n, en_l0_b, en_a0_n, en_a0_b;
    double hb_n[DM_NHB], hb_b[DM_NHB];   /* later-run hits at drop or end: 0, 1, 2-3, 4-15, 16+ */
} DmK;
typedef struct { DmK k[3][DMK_N]; double zomb, zomb_max, njobs_end; } DmAgg;
typedef struct DlMem { HMap h[DMK_N]; int src; } DlMem;
static int dl_hm_del(HMap *m, uint64_t a, uint64_t b);
static Pt2Ctx *get_ctx(lua_State *L);
static double dl_hm_bytes(const HMap *m);
static void dl_trim(lua_State *L, double freed);
/* v: nb (bits 0-27) | store drun (28-47) | later hits (48-55) | any hits (56-63) */
static DmAgg *dm_agg(Pt2Ctx *c) {
    if (!c) return NULL;
    if (!c->dm) c->dm = calloc(1, sizeof(DmAgg));
    return (DmAgg *)c->dm;
}
static int dm_hb(unsigned hl) { return hl == 0 ? 0 : hl == 1 ? 1 : hl < 4 ? 2 : hl < 16 ? 3 : 4; }
/* a record goes (end = 0: drop, 1: job end, 2: stored over) */
static void dm_gone(Pt2Ctx *c, int src, int k, uint64_t v, int end) {
    DmAgg *g = dm_agg(c);
    if (!g) return;
    DmK *q = &g->k[src < 0 || src > 2 ? 2 : src][k];
    double nb = (double)(v & 0x0FFFFFFFull);
    unsigned hl = (unsigned)((v >> 48) & 255), ha = (unsigned)(v >> 56);
    if (end == 2) { q->rp_n += 1; q->rp_b += nb; }
    else if (end == 1) {
        q->en_n += 1; q->en_b += nb;
        if (!hl) { q->en_l0_n += 1; q->en_l0_b += nb; }
        if (!ha) { q->en_a0_n += 1; q->en_a0_b += nb; }
    } else {
        q->dr_n += 1; q->dr_b += nb;
        if (!hl) { q->dr_l0_n += 1; q->dr_l0_b += nb; }
        if (!ha) { q->dr_a0_n += 1; q->dr_a0_b += nb; }
    }
    int b = dm_hb(hl);
    q->hb_n[b] += 1; q->hb_b[b] += nb;
}
static void dm_store(lua_State *L, Job *j, int k, uint64_t a, uint64_t b, double nb) {
    if (!g_dm_on || !j) return;
    if (!j->dm) {
        j->dm = (DlMem *)calloc(1, sizeof(DlMem));
        if (!j->dm) return;
        j->dm->src = j->dm_src1 > 0 && j->dm_src1 <= 3 ? j->dm_src1 - 1 : 2;
    }
    int isnew;
    HVal *v = hm_put(L, &j->dm->h[k], a, b, &isnew);
    if (!isnew) dm_gone(get_ctx(L), j->dm->src, k, (uint64_t)v->i, 2);
    DmAgg *g = dm_agg(get_ctx(L));
    if (g) { g->k[j->dm->src][k].st_n += 1; g->k[j->dm->src][k].st_b += nb; }
    uint64_t n = nb < 0 ? 0 : (nb > 268435455.0 ? 268435455u : (uint64_t)nb);
    v->i = (int64_t)(n | ((uint64_t)(j->drun & 0xFFFFF) << 28));
}
static void dm_hit(lua_State *L, Job *j, int k, uint64_t a, uint64_t b) {
    if (!g_dm_on || !j || !j->dm) return;
    HVal *v = hm_find(&j->dm->h[k], a, b);
    if (!v) return;
    uint64_t x = (uint64_t)v->i;
    unsigned hl = (unsigned)((x >> 48) & 255), ha = (unsigned)(x >> 56);
    int later = (int)((x >> 28) & 0xFFFFF) != (j->drun & 0xFFFFF);
    if (ha < 255) ha++;
    if (later && hl < 255) hl++;
    x = (x & 0x0000FFFFFFFFFFFFull) | ((uint64_t)hl << 48) | ((uint64_t)ha << 56);
    v->i = (int64_t)x;
    DmAgg *g = dm_agg(get_ctx(L));
    if (g) { g->k[j->dm->src][k].hit_a += 1; if (later) g->k[j->dm->src][k].hit_l += 1; }
}
static void dm_drop(lua_State *L, Job *j, int k, uint64_t a, uint64_t b) {
    if (!g_dm_on || !j || !j->dm) return;
    HVal *v = hm_find(&j->dm->h[k], a, b);
    if (!v) return;
    dm_gone(get_ctx(L), j->dm->src, k, (uint64_t)v->i, 0);
    dl_hm_del(&j->dm->h[k], a, b);
}
static void dm_clear(lua_State *L, Job *j, int k) {
    if (!g_dm_on || !j || !j->dm) return;
    HMap *m = &j->dm->h[k];
    for (int i = 0; i < m->cap; i++) if (m->u[i]) dm_gone(get_ctx(L), j->dm->src, k, (uint64_t)m->v[i].i, 0);
    hm_clear(m);
}
/* the job ends: its live records go to the end sums */
static void dm_end(lua_State *L, Job *j) {
    if (!j || !j->dm) return;
    Pt2Ctx *c = get_ctx(L);
    for (int k = 0; k < DMK_N; k++) {
        HMap *m = &j->dm->h[k];
        for (int i = 0; i < m->cap; i++) if (m->u[i]) dm_gone(c, j->dm->src, k, (uint64_t)m->v[i].i, 1);
        hm_free(m);
    }
    DmAgg *g = dm_agg(c);
    if (g) g->njobs_end += 1;
    free(j->dm); j->dm = NULL;
}

/* rpm bits: a ring point (raw, nudged or the builder's origin); a group
 * pill (an evaluate's A); the reads: ttype, pill_on, the square flags
 * (sqf), base_stops, a builder walk's box (lgm_reach) */
enum { PCM_RING = 1, PCM_GROUP = 2, PCM_TT = 4, PCM_PO = 8, PCM_SQF = 16, PCM_BASE = 32, PCM_WALK = 64 };
#define PCM_READS (PCM_TT | PCM_PO | PCM_SQF | PCM_BASE | PCM_WALK)

/* ── The Lua stack of one step ─────────────────────────────────────── */
/* step(st, paused): 1 = the state, 2 = paused; then the slots below, in
 * this order, from the state's uservalue table. */
enum {
    S_ST = 1, S_PAUSED,
    S_INP, S_M, S_OLD, S_ENV, S_PILLS, S_PIDX, S_MEMO,
    S_TTYPE, S_PILL_ON, S_IS_ALLY, S_COVER, S_BASE_STOPS,
    S_IN_MAP, S_STAY_IN, S_STANDABLE, S_BUILDABLE, S_LGM_REACH,
    S_SCORE_FN, S_BANNED, S_ANGER_OF, S_CHAIN_SKIP, S_BASE_AT,
    S_PILL_NAME, S_COUNT_READS, S_LGM_TICKS, S_PILL_INTERVAL, S_WKEY,
    S_WMT, S_WM, S_SLICE, S_CLK, S_JOB, S_SQF,
    S_TOP = S_SQF
};
#define N_SLOTS (S_TOP - S_INP + 1)

/* The wall search's solution memo entry (PT2_WALL_MEMO), kept as a
 * userdata in the goal's memo table. */
typedef struct {
    double slow, nodes;
    int    nA, nsol;
    /* then nA x WMAim, then nsol x Sol (aim by aim) */
} WMBlob;
typedef struct { int has; double k; int nsol; int best; } WMAim;

struct St;
typedef struct St Ev;
static void tm_net_unique(Ev *e, int lvl, uint64_t a, uint64_t b, double cb, double us);

/* ── The evaluate state (one evaluate; a userdata) ─────────────────── */
/* PT2_V2_DOLL_COPY_SHARE: a slot arena's copy map (gen: its job's sp_freed then) */
typedef struct RlMap { Arena *dst; HMap m; double gen; } RlMap;
struct St {
    lua_State *L;
    Pt2Ctx    *c;
    Job       *job;
    Arena      ar;          /* records, views, plans: this evaluate */
    Arena     *arp;         /* where NEW allocates: &ar, or &job->par (PT2_V2_CACHE) */
    /* PT2_V2_DOLL_SCRATCH_OUT: the knob (from Pt2Ctx at begin), the chunk
     * ranges of ar (sorted; rl_cb: ar.cb when made) and the poison knob */
    int        dl_so, dl_poison;
    struct RlRange *rl_r; int rl_nr, rl_cap; double rl_cb;
    HMap       rl_map;      /* the copy map, cleared for each kept record */
    /* PT2_V2_DOLL_COPY_SHARE: the copy map of each slot arena (rl_ms, rl_nm)
     * and the scratch the copies are made in first (rl_tmp) */
    struct RlMap *rl_ms; int rl_nm, rl_cm; Arena rl_tmp; int dl_cs;
    int        dl_ps;       /* PT2_V2_DOLL_POBJ_SMALL */
    int        done;        /* the result was made */
    int        pc;          /* where step goes on */
    /* inp */
    int    A;
    double radius, angle_step, approach_offset, num_pill_blockers, pill_drop_shots;
    double wall_shots, build_max, build_cost, bar_single, bar_chain, bar_other;
    int    chains, link_covers, leeway_on, own_pill_rank, orth_only, aim_nudge, keep_all;
    int    team_dump;   /* PT2_TEAM_LOG (log only): write the scored points to stderr */
    int    link_clear_front;
    double link_cut_min_shots;
    /* PT2_DG_* (degraded search study, all off by default): dg_step keeps
     * every dg_step-th standoff point (dg_stagger: the phase moves one per
     * ring), dg_fine also keeps a skipped point in a blocker shadow,
     * dg_win/dg_center keep only the points near the last best (local
     * search), dg_early stops after a ring with a safe best that needs no
     * built blocker (or a chain), dg_kcap/dg_tries cap the wall search
     * and its retries (a second full pass when no safe best), dg_reuse
     * keeps banned and score_fn answers across the rings */
    int    dg_step, dg_stagger, dg_fine, dg_early, dg_kcap, dg_tries, dg_reuse;
    double dg_win, dg_center;
    int    dg_fb;               /* 1 = the full second pass ran */
    int    dg_kcap_now, dg_tries_now;
    signed char *dg_ban;        /* per step index: -1 unknown, 0 or 1 */
    int    dg_nban;
    double *dg_sk, *dg_sv; int dg_scap;   /* score_fn reuse: keys, values */
    double max_chain, leeway_ring_wu, leeway_top, pill_range, range_margin;
    double blocker_min_dist, nudge_step_wu, nudge_max_steps;
    int    has_leeway_min; double leeway_min;
    int    has_band; double band;
    int    has_fma; double finish_max_anger;
    double finish_min_armour, armour;
    int    has_armour;
    int    pec, swb, rise, chains_only, xcover_later, has_cache;
    int    aim_nb_on;
    int    fbp_on; double carried_pills;
    int    qsf;                    /* PT2_QUICK_SIDE_FIRST */
    int    mtie, has_tank; double tank_wx, tank_wy;   /* PT2_MIRROR_SAFE_TIE */
    int    has_prev; double prev_px, prev_py;          /* the last plan's point */
    /* PT2_QUICK_SIDE_FIRST: the lowest score per M.qsf_key over the rings
     * (qsf_floor), and the floor of the compare now (has_cmpf) */
    int    nqf; double qf_key[64], qf_min[64];
    int    has_cmpf; double cmpf;
    double extra_cover_walls, anger_bump;
    int    xcover_skip_pill_line;
    double min_lane_brad;          /* BLOCKER_MIN_LANE_BRAD: aim_wide, 0 = off */
    int    has_pat, has_pamt, has_pad, has_pct, has_trl;
    double pill_attack_ticks, pill_attack_min_ticks, pill_angry_divisor, pill_cooldown_ticks, tank_reload;
    int    has_env_speed; double env_speed;
    int    aim9; int naims;
    int    wall_memo; double wall_memo_max; int wkey;
    int    has_clk;
    int    has_score_fn;
    /* env */
    double T_BUILDING, T_HALFBUILD, T_BOAT, T_FOREST;
    double e_wall_shots, e_half_wall_shots, e_boat_shots;
    int    forest_transparent;
    double sh_speed, sh_add, sh_life, sh_hit_r, pill_len;
    int    ts_boats, ts_nt;
    double ts_t[2 * PT2_TS_MAX_TANKS];
    /* the tanks one tank shot walk tests: the ones in its path box
     * (tank_shot_walk_angle__p), ts_wn of them at ts_wt */
    int    ts_wn;
    const double *ts_wt;
    double ts_f[2 * PT2_TS_MAX_TANKS];
    int    om_set, om_sent;
    double omx, omy, sent_omx, sent_omy;
    /* ctx */
    PList *hostile;
    int    finish;
    double tt_hits;
    int    bs_on, ba_tab;
    /* the tank shot walk: its life (once per evaluate), the origin square
     * of the last origin, and the last walk's result for the reuse */
    double ts_life;
    int    om_has; uint64_t om_kx, om_ky; double om_mx, om_my;
    double tt_miss_n;           /* in-map ttype misses (stamped) */
    double unc_n;               /* Lua reads a stamp does not keep */
    uint64_t walk_serial;
    Pt2wKey tsm_key; int tsm_ok, tsm_why; double tsm_tt;
    double ts_last_angle;       /* the gun angle (float) of the last tank shot walk */
    /* aim_wide's known clear shots (aw_note, aw_hit): the gun angles of
     * the shots from one origin to A, with one planned blocker set, in
     * one step, that reached A */
    int    awm_on, awm_xn, awm_n;
    uint64_t awm_ox, awm_oy; double awm_tmx, awm_tmy; const Extra *awm_x; uint32_t awm_gen;
    double awm_a[PT2_AWM_N];
#if PT2_AIMW_CHECK
    int    aw_quiet;            /* the check's run of the old aim_wide: no notes */
#endif
    HMap   reach;           /* reach_cache */
    /* inp.c_reach (cr_setup): lgm_reach answered here, by the same walk */
    int    cr_on, cr_max, cr_stuck;
    BrainPathfinder *cr_pf;
    HMap   lgt;             /* lgm_ticks memo: value 0 = false, else t + 1 */
    HMap   lgt_v;
    /* c_std */
    int    n_map, n_stay, n_std, n_bld;
    unsigned char std_ok[PT2_TT_N];
    double nb[PT2_STD_LIST]; int nb_n;
    int    no_builder;
    double st_r[4 * PT2_STAY_MAX]; int st_n;
    /* shells */
    double ts_s1, ts_slast, ts_step, ts_hit;
    double ps_s1, ps_slast, ps_step, ps_hit;
    WSet  *asets;
    WSet **cws; int n_cws;      /* centre wedges by pill index (this evaluate) */
    HMap   cwm;                 /* centre wedges: X -> WSet * */
    /* stat */
    double sq_reads, casts, casts_confirm, ray_reuse, nudged, planned, confirm_fail, wall_nodes;
    double cant, survive, lone, plan_skipped, lazy_n, plan_cut, must_cut, must_cut_wrong;
    double co_stop, co_single_eval, wall_slow, confirm_retry, confirm_rescued, reach_calls;
    double aimnb_moved;
    double leeway_more, leeway_more_fail, leeway_single;
    double n_shot, memo_nodes;
    /* the slicer */
    int    sl_on;
    double paused;
    /* the evaluate's own state (evaluate_lua's locals) */
    double T0;
    double surv1; int has_surv1;
    double n_eval, n_reject;
    double pcx, pcy;
    int    lazy, co;
    int    no_chain;            /* 0 nil, 1 "single" */
    Rec   *best;
    AllE  *all; int nall, capall;
    int    nradii; double radii[PT2_MAXRADII];
    /* PT2_FARTHEST_RING: far = inp.farthest_ring and a ring_radii list;
     * far_single: a ring stopped "no chain", the run goes on */
    int    far, far_single, nring; double ring[PT2_MAXRADII];
    int    ri;                  /* ring index */
    double R;
    double nsteps;
    /* the ring's points */
    int    np, cap_pp;
    double *pp_deg, *pp_cx, *pp_cy, *pp_mx, *pp_my, *pp_px, *pp_py;
    int    *pp_hasA, *pp_cant;
    int    q;                   /* point index */
    Rec  **cands; int ncands, cap_cands;      /* 1-based */
    Rec  **scored; int nscored, cap_scored;   /* 1-based */
    Rec  **singles; int nsingles;             /* 1-based */
    Rec  **order; int norder;                 /* 1-based */
    Rec  **top; int ntop;
    int    has_singles_co;
    int    lone_r;
    double m; int has_m;
    int    ci;                  /* loop index */
    Rec   *X, *Lr;
    int    again;
    int    any;
    double sb;                  /* kmin_of's shots per blocker */
    /* the slicer (M.slicer) */
    double sl_ticks, sl_budget; int sl_has_budget;
    double sl_slices, sl_start, sl_last, sl_over;
    double sl_wu[64];
    /* the wall search's scratch */
    HMap   wsmask, wslane, wsseen;
    double co_bc;
    /* PT2_V2_CACHE (inp.v2_pcache): the ring point store is on; csig =
     * the hash of every input the kept parts read that is the same for
     * the whole run. rb_*: the box of the tank shot walks made while a
     * part is made for the store (rb_on). */
    int    pc_on;
    uint64_t csig;
    int    rb_on, rb_inf, rb_any;
    double pc_lost_ts, pc_lost_aw, pc_lost_ts_us;  /* fill runs: walks a memo would have given (log only) */
    int    pc_wdrop;      /* this run dropped the kept job's rays, sqm and sqf (pc_csig(e, 1) changed) */
    int    pc_lost;       /* inp._v2_pc_lost (log only): count the memo answers a store run skips */
    int    pc_nomemo;     /* inp._v2_pc_nomemo (check runs, log only): as rb_on for the memos */
    double rb_x0, rb_y0, rb_x1, rb_y1;
    /* store stats: evaluate hits / misses / tank misses / not kept; plan
     * hits / misses / tank misses / not kept */
    double pc_eh, pc_em, pc_et, pc_en, pc_ph, pc_pm, pc_pt, pc_pn;
    /* PT2_V2_CACHE_PART_LOG (log only): the part being made (pcc_stk),
     * the context part (filter, post or A level), its ring point angle,
     * this evaluate's slot (the A square) and the clock */
    int    pcc_on, pcc_slot, pcc_n, pcc_run;
    struct PObj *pcc_stk[32];
    struct PObj *pcc_ctx, *pcc_alev, *pcc_last_pt;
    double pcc_deg;
    int64_t pcc_t0;
    int    pcc_time;      /* the parts get their C time (the part log); a doll run only marks */
    /* PT2_V2_DOLL (inp._v2_doll): the job is the kept one; a store
     * answer adds the work units its part took when made (the slicer sees
     * the same work as with no store). dl_*: stats (rays from an earlier
     * run, rays cast, casts counted for a kept part; the 30 deg slices of
     * the ring points with a store answer / a part made again) */
    int    doll;
    int    dl_wdrop;
    int    dl_skip;       /* PT2_V2_DOLL_CHECK (log only): store finds skipped (1 points, plans; 2 rays; 4 filter; 8 squares; 16 points; 32 plans) */
    double dl_ray_old, dl_ray_cast, dl_emu_casts;
    unsigned short dsl_h[12], dsl_m[12];
    /* PT2_V2_DOLL_EVENT_LOG (log only): this evaluate's log fields */
    int    dle_on, dle_p, dle_src, dle_asq;
    uint32_t dle_ev;
    double dle_tick;
    uint64_t dle_csig;
    const void *dle_cv;
    double dl_nbc;        /* PT2_V2_DOLL: the bytes of the parts made inside the part being made */
    int    dl_narrow;     /* PT2_V2_DOLL_NARROW_KEYS: the world signature and filter key leave out what they do not read */
    /* PT2_TEAM_DOLL (inp._v2_tm bits: 1 the team store, 2 the shadow
     * check, 4 PT2_TEAM_NET_LOG): tm_vh the pill + base view hash of this
     * group run, tm_cap the team store cap (bytes per member, 0: none),
     * tm_margin the doll margin (squares), tm_ph the pill index table
     * hashes (tm_ph[n]: of indices 1..n), tm_bm a square bit map */
    int    tm_on, tm_sh, tm_net, tm_src, tm_phn, tm_phcap;
    uint64_t tm_vh;
    double tm_cap, tm_margin;
    uint64_t *tm_ph;
    uint32_t *tm_bm;
    HMap   tm_rl;
    Arena  tm_tmp;
    void  *tm_st;          /* the team store of this run (TStore) */
    int    tm_shrun;       /* PT2_TEAM_DOLL_SHADOW: a check run (base_ray keeps no new ray) */
};

/* PT2_LINK_CLEAR_FRONT with PT2_LINK_CUT_MIN_SHOTS (OLD.link_cut). */
static int link_cut(const Ev *e, double front) {
    return front > 0 && front >= e->link_cut_min_shots;
}

static double NB[8][2];
static int    s_nb_ready = 0;

/* ── Helpers ────────────────────────────────────────────────────────── */
static double f32(double x) { return (double)(float)x; }

static double round_double(double x) {
    if (x >= 0) return floor(x + 0.5);
    return -floor(-x + 0.5);
}

/* LuaJIT lj_num2bit: round to int32 the way bit.* does. */
static int32_t lj_tobit(double n) {
    union { double d; uint64_t u; } o;
    o.d = n + 6755399441055744.0;
    return (int32_t)(uint32_t)o.u;
}

static double rsh8(double x) {
    return (double)(int32_t)(((uint32_t)lj_tobit(x)) >> 8);
}

/* Lua's a % b. */
static double luamod(double a, double b) { return a - floor(a / b) * b; }

static double calc_angle(double o1x, double o1y, double o2x, double o2y) {
    double ddx = o2x - o1x, ddy = o2y - o1y;
    double gx = ddx < 0 ? -ddx : ddx;
    double gy = ddy < 0 ? -ddy : ddy;
    double a = atan(gx / gy);
    a = (a / PT2_RADIANS_MAX) * 360.0;
    double r = f32((256.0 / 360.0) * a);
    if (ddx <= 0 && ddy <= 0) r = f32(256.0 - r);
    else if (ddx > 0 && ddy >= 0) r = f32(128.0 - r);
    else if (ddx <= 0 && ddy >= 0) r = f32(r + 128);
    return r;
}

static double tank_angle(double ox, double oy, double tx, double ty) {
    double dx = tx - ox, dy = ty - oy;
    if (dx == 0 && dy == 0) return 0;
    double a = f32(f32(atan2(dx, -dy)) * f32(128.0 / 3.14159265358979323846));
    a = fmod(fmod(a, 256.0) + 256.0, 256.0);
    return f32(a);
}

static double sincos_args(double angle) {
    double a = f32(angle - 64);
    if (a < 0) a = f32(a + 256.0);
    double db = (360.0 / 256.0) * a;
    return (db / 360.0) * PT2_RADIANS_MAX;
}

static double life_ticks(const Ev *e, double len) {
    double t = 1 + floor(f32(e->sh_life * f32(len))) - e->sh_add;
    return t < 0 ? 0 : t;
}

static void calc_distance_both(double angle, double speed, double *ox, double *oy,
                               double *hx, double *hy) {
    double db = sincos_args(angle);
    double c = cos(db), s = sin(db);
    *ox = round_double(speed * c);
    *oy = round_double(speed * s);
    *hx = round_double(speed * c * 256.0);
    *hy = round_double(speed * s * 256.0);
}

typedef struct {
    int     fast;
    int32_t xi, yi, xci, yci, xsi, ysi;
    double  x, y, xc, yc, xs, ys;
} Walk;
typedef char pt2_arith_shift_ok[((-256 >> 8) == -1) ? 1 : -1];

static int whole_in(double v, double lim) { return v == floor(v) && v > -lim && v < lim; }

static void walk_init(Walk *w, double x, double y, double xs, double ys) {
    w->x = x; w->y = y; w->xc = 0; w->yc = 0; w->xs = xs; w->ys = ys;
    w->fast = whole_in(x, 1073741824.0) && whole_in(y, 1073741824.0)
              && whole_in(xs, 1048576.0) && whole_in(ys, 1048576.0);
    if (w->fast) {
        w->xi = (int32_t)x; w->yi = (int32_t)y; w->xci = 0; w->yci = 0;
        w->xsi = (int32_t)xs; w->ysi = (int32_t)ys;
    }
}

static void walk_step(Walk *w, double *mx, double *my, double *sq) {
    if (w->fast) {
        w->xci += w->xsi; w->yci += w->ysi;
        int32_t xm = w->xci >> 8, ym = w->yci >> 8;
        w->xci -= xm * 256; w->yci -= ym * 256;
        w->xi += xm; w->yi += ym;
        int32_t mxi = (int32_t)((uint32_t)w->xi >> 8), myi = (int32_t)((uint32_t)w->yi >> 8);
        w->x = (double)w->xi; w->y = (double)w->yi;
        *mx = (double)mxi; *my = (double)myi;
        *sq = (double)((int64_t)myi * 256 + mxi);
    } else {
        w->xc = w->xc + w->xs; w->yc = w->yc + w->ys;
        double xm = floor(w->xc / 256), ym = floor(w->yc / 256);
        w->xc = w->xc - xm * 256; w->yc = w->yc - ym * 256;
        w->x = w->x + xm; w->y = w->y + ym;
        *mx = rsh8(w->x); *my = rsh8(w->y);
        *sq = *my * 256 + *mx;
    }
}

/* tostring(n) / n .. "" of a Lua number: LuaJIT's "%.14g", with its
 * names for the special values. */
static void fmt_num(char *buf, size_t sz, double v) {
    if (v != v) { snprintf(buf, sz, "nan"); return; }
    if (v == HUGE_VAL) { snprintf(buf, sz, "inf"); return; }
    if (v == -HUGE_VAL) { snprintf(buf, sz, "-inf"); return; }
    snprintf(buf, sz, "%.14g", v);
}

/* A growing byte string. */
typedef struct { char *p; size_t n, cap; lua_State *L; } SBuf;
static void sb_init(SBuf *b, lua_State *L) { b->p = NULL; b->n = 0; b->cap = 0; b->L = L; }
static void sb_free(SBuf *b) { free(b->p); b->p = NULL; b->n = b->cap = 0; }
static void sb_add(SBuf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 1024;
        while (nc < b->n + n + 1) nc *= 2;
        char *np = (char *)realloc(b->p, nc);
        if (!np) { luaL_error(b->L, "gh_pt2_v2: out of memory"); return; }
        b->p = np; b->cap = nc;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}
static void sb_str(SBuf *b, const char *s) { sb_add(b, s, strlen(s)); }
static void sb_num(SBuf *b, double v) { char t[64]; fmt_num(t, sizeof(t), v); sb_str(b, t); }

/* ── Lua calls ──────────────────────────────────────────────────────── */
#if PT2_WALK_CHECK
static uint64_t s_wc_lua;       /* Lua callbacks made (the walk check build) */
#define WC_LUA() (s_wc_lua++)
#else
#define WC_LUA() ((void)0)
#endif

static int call_b2(Ev *e, int fn, double a, double b) {
    lua_State *L = e->L;
    WC_LUA();
    lua_pushvalue(L, fn);
    lua_pushnumber(L, a);
    lua_pushnumber(L, b);
    PLC(P_cb_square_test, L, 2, 1);
    int r = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return r;
}

static double ttype(Ev *e, double mx, double my);
static int pill_on(Ev *e, double mx, double my);
static void pc_mark(Ev *e, double mx, double my, int bit);

static int in_map(Ev *e, double mx, double my) {
    if (!e->n_map) { pc_mark(e, mx, my, PCM_SQF); return call_b2(e, S_IN_MAP, mx, my); }
    return mx >= 0 && mx <= 255 && my >= 0 && my <= 255;
}

static int stay_in(Ev *e, double mx, double my) {
    if (!e->n_stay) { pc_mark(e, mx, my, PCM_SQF); return call_b2(e, S_STAY_IN, mx, my); }
    if (e->st_n == 0) return 1;
    for (int i = 0; i < e->st_n; i++) {
        const double *r = e->st_r + 4 * i;
        if (mx >= r[0] && mx <= r[2] && my >= r[1] && my <= r[3]) return 1;
    }
    return 0;
}

static int standable(Ev *e, double mx, double my) {
    if (!e->n_std) { pc_mark(e, mx, my, PCM_SQF); return call_b2(e, S_STANDABLE, mx, my); }
    double tt = ttype(e, mx, my);
    if (!(tt >= 0 && tt < PT2_TT_N && tt == floor(tt)) || !e->std_ok[(int)tt]) return 0;
    return pill_on(e, mx, my) == 0;
}

static int buildable(Ev *e, double mx, double my) {
    if (!e->n_bld) { pc_mark(e, mx, my, PCM_SQF); return call_b2(e, S_BUILDABLE, mx, my); }
    if (e->no_builder) return 0;
    double tt = ttype(e, mx, my);
    for (int i = 0; i < e->nb_n; i++) if (tt == e->nb[i]) return 0;
    return 1;
}

static void set_om(Ev *e, double mx, double my) {
    e->omx = mx; e->omy = my; e->om_set = 1;
}

static void sync_om(Ev *e) {
    if (!e->om_set) return;
    if (e->om_sent && e->sent_omx == e->omx && e->sent_omy == e->omy) return;
    lua_State *L = e->L;
    lua_pushnumber(L, e->omx); lua_setfield(L, S_ENV, "omx");
    lua_pushnumber(L, e->omy); lua_setfield(L, S_ENV, "omy");
    e->om_sent = 1; e->sent_omx = e->omx; e->sent_omy = e->omy;
}

/* (e)->arp: the evaluate's arena (&e->ar), or the job's store arena
 * while a part is made for the store (PT2_V2_CACHE) */
#define NEW(e, T) ((T *)ar_alloc((e)->L, (e)->arp, sizeof(T)))
#define NEWN(e, T, n) ((T *)ar_alloc((e)->L, (e)->arp, sizeof(T) * (size_t)((n) > 0 ? (n) : 1)))
#define JNEW(e, T) ((T *)ar_alloc((e)->L, &(e)->job->ar, sizeof(T)))
#define JNEWN(e, T, n) ((T *)ar_alloc((e)->L, &(e)->job->ar, sizeof(T) * (size_t)((n) > 0 ? (n) : 1)))

static void pill_read(lua_State *L, int idx, Pill *p) {
    lua_getfield(L, idx, "mx");
    p->has_mx = !lua_isnil(L, -1);
    p->mx = lua_tonumber(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "my");
    p->my = lua_tonumber(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "health");
    p->health = lua_isnil(L, -1) ? 0 : lua_tonumber(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "in_tank");
    p->in_tank = lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "pos_unknown");
    p->pos_unknown = lua_toboolean(L, -1);
    lua_pop(L, 1);
    p->ally = -1; p->skip = -1; p->cover_set = 0;
}

/* The pill index of the table at stack index idx (added when new). The
 * list belongs to the job, so an index stays the same for its life. */
static int pill_index__p(Ev *e, int idx) {
    lua_State *L = e->L;
    Job *j = e->job;
    if (idx < 0) idx = lua_gettop(L) + idx + 1;
    lua_pushvalue(L, idx);
    lua_rawget(L, S_PIDX);
    if (lua_type(L, -1) == LUA_TNUMBER) {
        int k = (int)lua_tonumber(L, -1);
        lua_pop(L, 1);
        return k;
    }
    lua_pop(L, 1);
    if (j->npills + 1 >= j->cap_pills) {
        int nc = j->cap_pills ? j->cap_pills * 2 : 64;
        Pill **np = (Pill **)realloc(j->pills, sizeof(Pill *) * (size_t)nc);
        if (!np) { luaL_error(L, "gh_pt2_v2: out of memory"); return 0; }
        j->pills = np; j->cap_pills = nc;
    }
    int k = ++j->npills;
    Pill *p = (Pill *)ar_alloc(L, &j->ar, sizeof(Pill));
    j->pills[k] = p;
    memset(p, 0, sizeof(*p));
    pill_read(L, idx, p);
    lua_pushvalue(L, idx);
    lua_rawseti(L, S_PILLS, k);
    lua_pushvalue(L, idx);
    lua_pushinteger(L, k);
    lua_rawset(L, S_PIDX);
    return k;
}
static int pill_index(Ev *e, int idx) { PB(P_pill_index); int r_ = pill_index__p(e, idx); PE(); return r_; }

/* ── PT2_V2_CACHE_PART_LOG (log only) ──────────────────────────────────
 * Each part a store run makes or uses gets a PObj: a ray (base_ray), a
 * ring point's evaluate (eval_point_pc), a centre wedge set, a ring
 * angle's filter work (FILT) and its later work (POST: scores, plans
 * with no store, leeway, hold), a plan (plan_point_pc) and the
 * evaluate's A level work (ALEV). A PObj keeps the squares it read
 * (also on a memo answer: then the memo's own part is its child), its
 * children and its own C time. pc_part_make takes the parts the last run
 * used; pc_part_q says which parts a change set hits. It changes no
 * result: rpm and every memo stay as they are. */
/* PO_AWS (PT2_V2_DOLL): the aim wedge set of goal pill A (aim_wedges, the
 * cant test's wedges), a child of the A level */
enum { PO_RAY = 1, PO_POINT, PO_CWM, PO_FILT, PO_POST, PO_PLAN, PO_ALEV, PO_AWS, PO_N };
enum { PR_T = 1, PR_P = 2, PR_B = 4, PR_W = 8 };
typedef struct PObj PObj;
/* Nov 27 (PT2_V2_DOLL_POBJ_SMALL): the fields in size order, the times
 * as float (a time is only shown), the squares as int16 (0..255, -1), and
 * the predict query (pq_th ..) last: only a POINT has it, so the other
 * kinds are made without it (PO_SMALL bytes, 128 against 192 before). */
struct PObj {
    PObj **ch; uint32_t *rd;      /* children; reads: square << 8 | PR_* */
    PObj *owner;
    PObj *lp;                     /* the last parent that took it as a child (lpi: its index there) */
    uint64_t ka, kb;              /* PT2_V2_DOLL: the store key (kind's map) */
    int slot_k, run;
    int drun;                     /* PT2_V2_DOLL, RAY: the group run that last cast or counted it */
    int edrun;                    /* PT2_V2_DOLL: a dl_emu walk in group run edrun at graph edit egen */
    int evrun;                    /* PT2_V2_DOLL_EVENT_LOG (log only): the group run of its last log record */
    int nrd, caprd, nsrt, nch, capch, lpi;
    int qi;                       /* pc_part_make scratch */
    unsigned vis;                 /* PT2_V2_DOLL: walk scratch */
    unsigned egen;
    float t, t_run;               /* own C time in us (FILT, POST, ALEV, CWM: the most in one run) */
    int16_t x, y, ox, oy;         /* POINT: the ring point and its origin; RAY: the pill */
    int16_t deg10;
    uint8_t kind, pq, big;        /* big: made with the predict query fields */
    uint8_t gc;                   /* PT2_V2_DOLL_POBJ_FREE: pcc_sweep mark */
    /* PT2_V2_DOLL_WEDGE_NARROW, POINT: the predict query on the centre
     * wedge set (bearing from pill X, the distances wedge_state takes) */
    double pq_th, pq_dmn, pq_dmx;
};
#define PO_SMALL (offsetof(PObj, pq_th))
#define PO_BYTES(o) ((double)((o)->big ? sizeof(PObj) : PO_SMALL))
#define PCC_MAXSLOT 128
#define PCC_CXN 361
#define PCC_FRN 8
#define PCC_FSN 361
typedef struct PccFlt { uint64_t k1, k2; int64_t v; unsigned g; } PccFlt;
typedef struct {
    int k, run;
    double finish, co;
    uint64_t wsig, skh;
} PccSlot;
typedef struct PccJob {
    int run;
    PObj **objs; int nobj, capobj;
    int sweep_n;                          /* PT2_V2_DOLL_POBJ_FREE: nobj after the last pcc_sweep */
    HMap om;
    PccSlot slot[PCC_MAXSLOT]; int nslot;
    unsigned gedit;                       /* 1 more at each new child link or cleared child list */
    /* the FILT (0) and POST (1) parts of each slot by ring angle (deg10 / 10,
     * PCC_CXN) without the om look up */
    PObj **cx[PCC_MAXSLOT][2];
    /* the filter answers (flt) of each slot, ring kind (far) and ring index
     * by ring step: a copy of flt entries, good while g == flt_gen + 1 */
    struct PccFlt *fr[PCC_MAXSLOT][2][PCC_FRN];
} PccJob;
typedef struct { PObj *ctx; double deg; } PccSave;

static void pcc_free(Job *j) {
    PccJob *pj = j->pcc;
    if (!pj) return;
    for (int i = 0; i < pj->nobj; i++) { free(pj->objs[i]->rd); free(pj->objs[i]->ch); free(pj->objs[i]); }
    free(pj->objs);
    hm_free(&pj->om);
    for (int s = 0; s < PCC_MAXSLOT; s++) {
        free(pj->cx[s][0]); free(pj->cx[s][1]);
        for (int f = 0; f < 2; f++) for (int r = 0; r < PCC_FRN; r++) free(pj->fr[s][f][r]);
    }
    free(pj);
    j->pcc = NULL;
}

/* cap grows to hold need items of sz; 0 when out of memory */
static int pcc_grow(void **p, int *cap, int need, size_t sz) {
    if (need <= *cap) return 1;
    int nc = *cap ? *cap * 2 : 8;
    while (nc < need) nc *= 2;
    void *q = realloc(*p, sz * (size_t)nc);
    if (!q) return 0;
    *p = q; *cap = nc;
    return 1;
}

static PObj *pcc_tgt(Ev *e) { return e->pcc_n ? e->pcc_stk[e->pcc_n - 1] : e->pcc_ctx; }
static int pcc_accum(int kind) { return kind == PO_FILT || kind == PO_POST || kind == PO_ALEV || kind == PO_CWM; }
static void pcc_use(PccJob *pj, PObj *o) { if (o->run != pj->run) { o->run = pj->run; o->t_run = 0; } }

/* the time since the last tick to the part now open */
static void pcc_tick(Ev *e) {
    if (!e->pcc_run || !e->pcc_time) return;
    int64_t now = pf_clock();
    PObj *o = pcc_tgt(e);
    if (o) {
        pcc_use(e->job->pcc, o);
        o->t_run += (float)((double)(now - e->pcc_t0) * pf_tick_us());
        if (!pcc_accum(o->kind) || o->t_run > o->t) o->t = o->t_run;
    }
    e->pcc_t0 = now;
}

static int pcc_slot_k(Ev *e) { return e->job->pcc->slot[e->pcc_slot].k; }

static PObj *pcc_obj(Ev *e, int kind, uint64_t a, uint64_t b, int clear) {
    PccJob *pj = e->job->pcc;
    int isnew;
    HVal *v = hm_put(e->L, &pj->om, pt_mix(a + (uint64_t)kind * 0x9E3779B97F4A7C15ull), b, &isnew);
    PObj *o = (PObj *)v->p;
    if (!o) {
        size_t osz = (kind == PO_POINT || !e->dl_ps) ? sizeof(PObj) : PO_SMALL;
        o = (PObj *)calloc(1, osz);
        if (!o) return NULL;
        o->big = osz == sizeof(PObj);
        if (!pcc_grow((void **)&pj->objs, &pj->capobj, pj->nobj + 1, sizeof(PObj *))) { free(o); return NULL; }
        pj->objs[pj->nobj++] = o;
        o->kind = (uint8_t)kind; o->slot_k = pcc_slot_k(e); o->deg10 = -1; o->run = -1;
        o->x = o->y = o->ox = o->oy = -1;
        o->ka = a; o->kb = b;
        v->p = o;
    } else if (clear) {
        o->nrd = 0; o->nsrt = 0; o->nch = 0; o->t = 0; o->t_run = 0; o->pq = 0;
        pj->gedit++;
    }
    pcc_use(pj, o);
    return o;
}

static int pcc_rd_lt(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a >> 8, y = *(const uint32_t *)b >> 8;
    return x < y ? -1 : x > y;
}
static void pcc_dedupe(PObj *o) {
    if (o->nrd > 1) {
        qsort(o->rd, (size_t)o->nrd, sizeof(uint32_t), pcc_rd_lt);
        int n = 0;
        for (int i = 0; i < o->nrd; i++) {
            if (n && (o->rd[n - 1] >> 8) == (o->rd[i] >> 8)) o->rd[n - 1] |= o->rd[i] & 255u;
            else o->rd[n++] = o->rd[i];
        }
        o->nrd = n;
    }
    o->nsrt = o->nrd;
}

static void pcc_mark(Ev *e, double mx, double my, int bits) {
    if (!e->pcc_run || !bits) return;
    if (!(mx >= 0 && mx <= 255 && my >= 0 && my <= 255)) return;
    PObj *o = pcc_tgt(e);
    if (!o) return;
    uint32_t v = ((uint32_t)((int)my * 256 + (int)mx) << 8) | (uint32_t)bits;
    if (o->nrd && o->rd[o->nrd - 1] == v) return;
    if (!pcc_grow((void **)&o->rd, &o->caprd, o->nrd + 1, sizeof(uint32_t))) { e->job->dlost = 1; return; }
    o->rd[o->nrd++] = v;
    if (o->nrd > 2 * o->nsrt + 256) pcc_dedupe(o);
}
static void pcc_box(Ev *e, double ax, double ay, double bx, double by) {
    if (!e->pcc_run) return;
    double x0 = (ax < bx ? ax : bx) - 1, x1 = (ax < bx ? bx : ax) + 1;
    double y0 = (ay < by ? ay : by) - 1, y1 = (ay < by ? by : ay) + 1;
    for (double y = y0; y <= y1; y++) for (double x = x0; x <= x1; x++) pcc_mark(e, x, y, PR_W | PR_T);
}

static void pcc_child(Ev *e, PObj *p, PObj *c) {
    if (!p || !c || p == c) return;
    /* the link of the last call (checked: the list can change) */
    if (c->lp == p && c->lpi < p->nch && p->ch[c->lpi] == c) return;
    for (int i = 0; i < p->nch; i++) if (p->ch[i] == c) { c->lp = p; c->lpi = i; return; }
    if (!pcc_grow((void **)&p->ch, &p->capch, p->nch + 1, sizeof(PObj *))) { e->job->dlost = 1; return; }
    c->lp = p; c->lpi = p->nch;
    p->ch[p->nch++] = c;
    if (!c->owner) c->owner = p;
    e->job->pcc->gedit++;
}

/* a part is made now: its reads and time go to it until pcc_pop */
static PObj *pcc_push(Ev *e, int kind, uint64_t a, uint64_t b) {
    if (!e->pcc_run) return NULL;
    if (e->pcc_n >= 32) { e->job->dlost = 1; return NULL; }
    pcc_tick(e);
    PObj *o = pcc_obj(e, kind, a, b, 1);
    if (!o) { e->job->dlost = 1; return NULL; }
    if (e->pcc_deg >= 0 && (kind == PO_POINT || kind == PO_PLAN)) o->deg10 = (int16_t)floor(e->pcc_deg * 10 + 0.5);
    e->pcc_stk[e->pcc_n++] = o;
    return o;
}
/* PT2_V2_DOLL_POBJ_FREE: a read or child list at most 2 times too big */
static void pcc_trim(PObj *o) {
    if (o->caprd > 16 && o->caprd > 2 * o->nrd) {
        int nc = o->nrd < 8 ? 8 : o->nrd;
        void *q = realloc(o->rd, sizeof(uint32_t) * (size_t)nc);
        if (q) { o->rd = (uint32_t *)q; o->caprd = nc; }
    }
    if (o->capch > 16 && o->capch > 2 * o->nch) {
        int nc = o->nch < 8 ? 8 : o->nch;
        void *q = realloc(o->ch, sizeof(PObj *) * (size_t)nc);
        if (q) { o->ch = (PObj **)q; o->capch = nc; }
    }
}
static void pcc_pop(Ev *e, PObj *o) {
    if (!o || !e->pcc_run) return;
    pcc_tick(e);
    if (e->pcc_n && e->pcc_stk[e->pcc_n - 1] == o) e->pcc_n--;
    pcc_dedupe(o);
    if (e->c && e->c->dl_pobj_free) pcc_trim(o);
    pcc_child(e, pcc_tgt(e), o);
}
/* a memo answer: the part that made it is a child of the part open now */
static PObj *pcc_ref(Ev *e, int kind, uint64_t a, uint64_t b) {
    if (!e->pcc_run) return NULL;
    PccJob *pj = e->job->pcc;
    HVal *v = hm_find(&pj->om, pt_mix(a + (uint64_t)kind * 0x9E3779B97F4A7C15ull), b);
    if (!v || !v->p) { e->job->dlost = 1; return NULL; }
    PObj *o = (PObj *)v->p;
    pcc_use(pj, o);
    pcc_child(e, pcc_tgt(e), o);
    return o;
}
/* pcc_ref with the part itself (kept in the store entry) */
static PObj *pcc_ref_o(Ev *e, PObj *o) {
    pcc_use(e->job->pcc, o);
    pcc_child(e, pcc_tgt(e), o);
    return o;
}
/* the context part of kind at deg10 (pcc_obj, no clear) */
static PObj *pcc_ctx_obj(Ev *e, int kind, int d10) {
    PccJob *pj = e->job->pcc;
    int ki = kind == PO_FILT ? 0 : (kind == PO_POST ? 1 : -1), si = e->pcc_slot;
    if (ki < 0 || d10 < 0 || d10 % 10 || d10 / 10 >= PCC_CXN || si < 0 || si >= PCC_MAXSLOT)
        return pcc_obj(e, kind, (uint64_t)pcc_slot_k(e), (uint64_t)d10, 0);
    PObj **a = pj->cx[si][ki];
    if (!a) {
        a = (PObj **)calloc(PCC_CXN, sizeof(PObj *));
        if (!a) return pcc_obj(e, kind, (uint64_t)pcc_slot_k(e), (uint64_t)d10, 0);
        pj->cx[si][ki] = a;
    }
    PObj *o = a[d10 / 10];
    if (o) { pcc_use(pj, o); return o; }
    o = pcc_obj(e, kind, (uint64_t)pcc_slot_k(e), (uint64_t)d10, 0);
    a[d10 / 10] = o;
    return o;
}

/* the context part: kind (FILT or POST) at ring angle deg, or the A
 * level for deg < 0 */
static PccSave pcc_enter__p(Ev *e, int kind, double deg) {
    PccSave s = { e->pcc_ctx, e->pcc_deg };
    if (!e->pcc_run) return s;
    pcc_tick(e);
    if (deg >= 0) {
        int d10 = (int)floor(deg * 10 + 0.5);
        PObj *o = pcc_ctx_obj(e, kind, d10);
        if (o) { o->deg10 = d10; e->pcc_ctx = o; }
        e->pcc_deg = deg;
    } else {
        e->pcc_ctx = e->pcc_alev; e->pcc_deg = -1;
    }
    return s;
}
static PccSave pcc_enter(Ev *e, int kind, double deg) {
    if (!e->pcc_run) { PccSave s = { e->pcc_ctx, e->pcc_deg }; return s; }
    HB(P_pcc_part); PccSave s_ = pcc_enter__p(e, kind, deg); HE(); return s_;
}
static void pcc_leave(Ev *e, PccSave s) {
    if (!e->pcc_run) return;
    pcc_tick(e);
    e->pcc_ctx = s.ctx; e->pcc_deg = s.deg;
}

static double pcc_rdeg(const Rec *r) { return (r && (r->flags & RF_POS)) ? r->deg : -1; }
#define PCC_IN(e, kind, deg) PccSave pcs_ = pcc_enter((e), (kind), (deg))
#define PCC_OUT(e) pcc_leave((e), pcs_)
static void pcc_stop(Ev *e) { if (e->pcc_run) { pcc_tick(e); e->pcc_run = 0; } }

/* PT2_V2_CACHE: mark what a store run reads on a square (rpm) */
static void pc_mark(Ev *e, double mx, double my, int bit) {
    if (e->pcc_run) {
        int pb = ((bit & PCM_TT) ? PR_T : 0) | ((bit & PCM_PO) ? PR_P : 0) | ((bit & PCM_SQF) ? PR_T | PR_P : 0)
               | ((bit & PCM_BASE) ? PR_B : 0) | ((bit & PCM_WALK) ? PR_W | PR_T : 0);
        pcc_mark(e, mx, my, pb);
    }
    if (!e->pc_on || !e->job || !e->job->rpm) return;
    if (!(mx >= 0 && mx <= 255 && my >= 0 && my <= 255)) return;
    unsigned char *q = &e->job->rpm[(int)my * 256 + (int)mx];
    if (!*q) e->job->rp_n += 1;
    *q |= (unsigned char)bit;
}
static void pc_mark_box(Ev *e, double ax, double ay, double bx, double by) {
    if (!e->pc_on || !e->job || !e->job->rpm) return;
    double x0 = (ax < bx ? ax : bx) - 1, x1 = (ax < bx ? bx : ax) + 1;
    double y0 = (ay < by ? ay : by) - 1, y1 = (ay < by ? by : ay) + 1;
    for (double y = y0; y <= y1; y++) for (double x = x0; x <= x1; x++) pc_mark(e, x, y, PCM_WALK);
}

static Pill *PI(Ev *e, int k) {
    Pill *p = e->job->pills[k];
    if (p->gen != e->c->gen) { p->gen = e->c->gen; p->ally = -1; p->skip = -1; p->cover_set = 0; }
    return p;
}

static void push_pill(Ev *e, int k) { lua_rawgeti(e->L, S_PILLS, k); }

static int alive(Ev *e, int k) {
    Pill *p = PI(e, k);
    return p->health > 0 && !p->in_tank && !p->pos_unknown && p->has_mx;
}

static int is_ally(Ev *e, int k) {
    Pill *p = PI(e, k);
    if (p->ally < 0) {
        lua_State *L = e->L;
        lua_pushvalue(L, S_IS_ALLY);
        push_pill(e, k);
        PLC(P_cb_is_ally, L, 1, 1);
        p->ally = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    return p->ally;
}

static double cover_of_pill(Ev *e, int k) {
    Pill *p = PI(e, k);
    if (!p->cover_set) {
        lua_State *L = e->L;
        lua_pushvalue(L, S_COVER);
        push_pill(e, k);
        PLC(P_cb_cover_of_pill, L, 1, 1);
        p->cover = lua_tonumber(L, -1);
        p->cover_set = 1;
        lua_pop(L, 1);
    }
    return p->cover;
}

static int chain_skip(Ev *e, int k) {
    Pill *p = PI(e, k);
    if (p->skip < 0) {
        lua_State *L = e->L;
        if (!lua_toboolean(L, S_CHAIN_SKIP)) {
            p->skip = 0;
        } else {
            push_pill(e, k);
            lua_gettable(L, S_CHAIN_SKIP);
            p->skip = lua_toboolean(L, -1);
            lua_pop(L, 1);
        }
    }
    return p->skip;
}

static double call_ttype(Ev *e, double mx, double my) {
    lua_State *L = e->L;
    WC_LUA();
    lua_pushvalue(L, S_TTYPE);
    lua_pushnumber(L, mx);
    lua_pushnumber(L, my);
    PLC(P_cb_ttype, L, 2, 1);
    double v = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : NAN;
    lua_pop(L, 1);
    return v;
}

static double ttype(Ev *e, double mx, double my) {
    if (mx >= 0 && mx <= 255 && my >= 0 && my <= 255) {
        int k = (int)my * 256 + (int)mx;
        Pt2Ctx *c = e->c;
        if (c->tt_stamp[k] == c->gen) { e->tt_hits += 1; if (e->pcc_run) pcc_mark(e, mx, my, PR_T); return c->tt_val[k]; }
        double v = call_ttype(e, mx, my);
        pc_mark(e, mx, my, PCM_TT);
        PC(C_tt_miss, 1);
        e->tt_miss_n += 1;
        c->tt_stamp[k] = c->gen;
        c->tt_val[k] = v;
        return v;
    }
    e->unc_n += 1;
    return call_ttype(e, mx, my);
}

static int call_pill_on(Ev *e, double mx, double my) {
    lua_State *L = e->L;
    WC_LUA();
    lua_pushvalue(L, S_PILL_ON);
    lua_pushnumber(L, mx);
    lua_pushnumber(L, my);
    PLC(P_cb_pill_on, L, 2, 1);
    int k = 0;
    if (lua_istable(L, -1)) k = pill_index(e, -1);
    lua_pop(L, 1);
    return k;
}

static int pill_on(Ev *e, double mx, double my) {
    if (mx >= 0 && mx <= 255 && my >= 0 && my <= 255) {
        int k = (int)my * 256 + (int)mx;
        Pt2Ctx *c = e->c;
        if (c->po_stamp[k] == c->gen) { PC(C_po_hit, 1); if (e->pcc_run) pcc_mark(e, mx, my, PR_P); return c->po_val[k]; }
        PC(C_po_miss, 1);
        int v = call_pill_on(e, mx, my);
        pc_mark(e, mx, my, PCM_PO);
        c->po_stamp[k] = c->gen;
        c->po_val[k] = v;
        return v;
    }
    e->unc_n += 1;
    return call_pill_on(e, mx, my);
}

static int base_stops(Ev *e, double mx, double my) {
    lua_State *L = e->L;
    PC(C_zw_bs_calls, 1);
    if (!e->bs_on) return 0;
    if (e->ba_tab) {
        double key = my * 256 + mx;
        int has;
        if (key >= 0 && key < PT2_MAP_SQ && key == floor(key)) {
            has = e->c->ba_stamp[(int)key] == e->c->gen;
        } else {
            e->unc_n += 1;
            lua_pushnumber(L, key);
            lua_rawget(L, S_BASE_AT);
            has = !lua_isnil(L, -1);
            lua_pop(L, 1);
        }
        if (!has) return 0;
    }
    PC(C_zw_bs_lua, 1);
    e->unc_n += 1;
    pc_mark(e, mx, my, PCM_BASE);
    sync_om(e);
    return call_b2(e, S_BASE_STOPS, mx, my);
}

/* ── Lists ──────────────────────────────────────────────────────────── */
static PList *plist_new(Ev *e, int cap) {
    PList *l = NEW(e, PList);
    memset(l, 0, sizeof(*l));
    l->cap = cap > 0 ? cap : 4;
    l->v = NEWN(e, int, l->cap);
    return l;
}

static void plist_push(Ev *e, PList *l, int k) {
    if (l->n >= l->cap) {
        int nc = l->cap * 2;
        int *nv = NEWN(e, int, nc);
        memcpy(nv, l->v, sizeof(int) * (size_t)l->n);
        l->v = nv; l->cap = nc;
    }
    l->v[l->n++] = k;
}

/* in_chain[k]: the 1-based place of pill k in the chain, or 0. */
static int in_chain(const PList *chain, int k) {
    if (!chain || !k) return 0;
    for (int i = 0; i < chain->n; i++) if (chain->v[i] == k) return i + 1;
    return 0;
}

static Extra *extra_new(Ev *e) {
    Extra *x = NEW(e, Extra);
    memset(x, 0, sizeof(*x));
    x->cap = 4;
    x->sq = NEWN(e, int64_t, 4);
    x->shots = NEWN(e, double, 4);
    return x;
}

static int extra_find(const Extra *x, int64_t sq) {
    if (!x) return -1;
    for (int i = 0; i < x->n; i++) if (x->sq[i] == sq) return i;
    return -1;
}

static void extra_set(Ev *e, Extra *x, int64_t sq, double shots) {
    int i = extra_find(x, sq);
    if (i >= 0) { x->shots[i] = shots; return; }
    if (x->n >= x->cap) {
        int nc = x->cap * 2;
        int64_t *ns = NEWN(e, int64_t, nc);
        double *nsh = NEWN(e, double, nc);
        memcpy(ns, x->sq, sizeof(int64_t) * (size_t)x->n);
        memcpy(nsh, x->shots, sizeof(double) * (size_t)x->n);
        x->sq = ns; x->shots = nsh; x->cap = nc;
    }
    x->sq[x->n] = sq; x->shots[x->n] = shots; x->n++;
}

/* ── shadow.cast ────────────────────────────────────────────────────── */
/* The ray's lists from the walk's buffers, in arena a (the job's for a
 * plain ray, the evaluate's for the others). */
static void ray_keep(Ev *e, Arena *a, Ray *res, const int64_t *sq_list, const double *sq_t,
                     const Blk *block, int nsq, int nblk) {
    lua_State *L = e->L;
    res->sq = (int64_t *)ar_alloc(L, a, sizeof(int64_t) * (size_t)(nsq > 0 ? nsq : 1));
    res->sq_t = (double *)ar_alloc(L, a, sizeof(double) * (size_t)(nsq > 0 ? nsq : 1));
    res->blk = (Blk **)ar_alloc(L, a, sizeof(Blk *) * (size_t)(nblk > 0 ? nblk : 1));
    memcpy(res->sq, sq_list, sizeof(int64_t) * (size_t)nsq);
    memcpy(res->sq_t, sq_t, sizeof(double) * (size_t)nsq);
    Blk *bs = (Blk *)ar_alloc(L, a, sizeof(Blk) * (size_t)(nblk > 0 ? nblk : 1));
    for (int i = 0; i < nblk; i++) {
        bs[i] = block[i];
        bs[i].m.memo = 0; bs[i].m.mg = 0;
        res->blk[i] = &bs[i];
    }
}

/* keep = 0: scratch (hold_safe), only hit / link / cover are read. */
static Ray *cast_walk__p(Ev *e, Arena *a, double sx, double sy, double tx, double ty, double len,
                      const Extra *extra, int keep, Ray *scratch) {
    int64_t sq_list[PT2_MAX_T];
    double  sq_t[PT2_MAX_T];
    Blk     block[PT2_MAX_T];
    Ray *res = keep ? (Ray *)ar_alloc(e->L, a, sizeof(Ray)) : scratch;
    memset(res, 0, sizeof(*res));
    double angle = calc_angle(sx, sy, tx, ty);
    res->angle = angle;
    double xa, ya, xs, ys;
    calc_distance_both(angle, e->sh_speed, &xa, &ya, &xs, &ys);
    Walk w;
    walk_init(&w, sx + e->sh_add * xa, sy + e->sh_add * ya, xs, ys);
    double n = life_ticks(e, len);
    double r = e->sh_hit_r;
    double r2 = r * r;
    int nsq = 0, nblk = 0;
    double last_sq = -1;
    double cover = 0, front = 0;
    int link = 0; double link_t = 0;
    int tank = 0; double hit_t = n;
    for (double t = 1; t <= n; t++) {
        double mx, my, sq;
        walk_step(&w, &mx, &my, &sq);
        PC(C_walk_cast_steps, 1);
        int new_sq = sq != last_sq;
        if (new_sq) {
            int p = pill_on(e, mx, my);
            if (p) {
                if (is_ally(e, p)) {
                    double s = cover_of_pill(e, p);
                    cover = cover + s;
                    if (!link) front = front + s;
                    if (nblk < PT2_MAX_T) {
                        Blk *b = &block[nblk];
                        b->sq = (int64_t)sq; b->shots = s; b->kind = BK_ALLY_PILL; b->t = t; b->pill = p;
                    }
                    nblk++;
                } else if (!link) {
                    link = p; link_t = t;
                }
            }
        }
        double dx = w.x - tx, dy = w.y - ty;
        if (dx < r && dx > -r && dy < r && dy > -r && dx * dx + dy * dy < r2) {
            tank = 1; hit_t = t;
            break;
        }
        if (new_sq) {
            if (nsq < PT2_MAX_T) { sq_list[nsq] = (int64_t)sq; sq_t[nsq] = t; }
            nsq++;
            double s = 0; int kind = -1;
            int ei = extra_find(extra, (int64_t)sq);
            if (ei >= 0) {
                s = extra->shots[ei]; kind = BK_PLANNED;
            } else {
                double tt = ttype(e, mx, my);
                if (tt == e->T_BUILDING) { s = e->e_wall_shots; kind = BK_WALL; }
                else if (tt == e->T_HALFBUILD) { s = e->e_half_wall_shots; kind = BK_HALF_WALL; }
                else if (tt == e->T_BOAT) { s = e->e_boat_shots; kind = BK_BOAT; }
                else if (tt == e->T_FOREST && !e->forest_transparent) { s = 1; kind = BK_FOREST; }
            }
            if (kind >= 0) {
                cover = cover + s;
                if (!link) front = front + s;
                if (nblk < PT2_MAX_T) {
                    Blk *b = &block[nblk];
                    b->sq = (int64_t)sq; b->shots = s; b->kind = kind; b->t = t; b->pill = 0;
                }
                nblk++;
            }
            last_sq = sq;
        }
    }
    if (nsq > PT2_MAX_T || nblk > PT2_MAX_T) luaL_error(e->L, "gh_pt2_v2: ray too long");
    res->tank = tank; res->t = hit_t;
    res->link = link; res->link_t = link_t;
    res->cover = cover; res->front = front;
    res->n_sq = nsq; res->n_block = nblk;
    res->end_x = w.x; res->end_y = w.y;
    if (keep) ray_keep(e, a, res, sq_list, sq_t, block, nsq, nblk);
    return res;
}
static Ray *cast_walk(Ev *e, Arena *a, double sx, double sy, double tx, double ty, double len, const Extra *extra, int keep, Ray *scratch) { PB(P_cast_walk); Ray * r_ = cast_walk__p(e, a, sx, sy, tx, ty, len, extra, keep, scratch); PE(); return r_; }

/* ── shadow.tank_shot ───────────────────────────────────────────────── */
static int ts_tank_hit(const Ev *e, double x, double y) {
    double r = e->sh_hit_r, r2 = r * r;
    const double *t = e->ts_wt;
    for (int i = 0; i < e->ts_wn; i++) {
        double dx = x - t[2 * i], dy = y - t[2 * i + 1];
        if (dx < r && dx > -r && dy < r && dy > -r && dx * dx + dy * dy < r2) return 1;
    }
    return 0;
}

/* The lane of a walk that can give one (lane_out): the Lane and room for
 * PT2_MAX_T squares are one arena block taken before the walk, so the
 * walk writes the squares where they stay (no copy). After the walk the
 * block is cut to the squares used (TS_OK) or given back (any other
 * stop), but only while it is still the arena's last block: a block with
 * anything allocated after it stays as it is. A lane lives as long as
 * the arena, as before. */
typedef struct { Lane *l; Chunk *c; Arena *a; size_t off, end; } LaneRes;
#define LANE_HDR ((sizeof(Lane) + 15) & ~(size_t)15)
static int64_t *lane_reserve(Ev *e, LaneRes *r) {
    unsigned char *p = (unsigned char *)ar_alloc(e->L, e->arp, LANE_HDR + sizeof(int64_t) * PT2_MAX_T);
    r->a = e->arp;
    r->c = e->arp->cur;
    r->off = (size_t)(p - (unsigned char *)r->c->data);
    r->end = r->c->used;
    r->l = (Lane *)p;
    return (int64_t *)(p + LANE_HDR);
}
/* PT2_V2_DOLL_REAL_FILL: the bytes given back leave the arena's ntot */
static void lane_cut(Ev *e, LaneRes *r, size_t used) {
    if (e->c && e->c->dl_real_fill && r->c->used > used) r->a->ntot -= (double)(r->c->used - used);
    r->c->used = used;
}
static Lane *lane_done(Ev *e, LaneRes *r, int ok, int nl) {
    int last = r->a->cur == r->c && r->c->used == r->end;
    if (!ok) {
        if (last) lane_cut(e, r, r->off);
        return NULL;
    }
    Lane *l = r->l;
    memset(l, 0, sizeof(*l));
    l->n = nl;
    l->v = (int64_t *)((unsigned char *)l + LANE_HDR);
    if (last) lane_cut(e, r, r->off + ((LANE_HDR + sizeof(int64_t) * (size_t)(nl > 0 ? nl : 1) + 15) & ~(size_t)15));
    return l;
}

/* Where a tank shot walk stopped: the tick and the square (the walk
 * check build compares these and the lane). */
typedef struct { double t, mx, my; } TsStop;

/* The tank shot walk, one walk_step per tick. Used when the square jump
 * below is not exact (tanks to test each tick, a walk off the integer
 * fast path, a very long life). */
static int ts_walk_ticks(Ev *e, Walk *w, double n, double omx, double omy, double tmx, double tmy,
                         const Extra *extra, int64_t *lane, int *nl_out, TsStop *st) {
    int nl = 0;
    double last_sq = -1;
    double mx = -1, my = -1, sq;
    int why = TS_SHORT;
    double t;
    for (t = 1; t <= n; t++) {
        walk_step(w, &mx, &my, &sq);
        PC(C_walk_tshot_steps, 1);
        int new_sq = 0;
        if (sq != last_sq) {
            last_sq = sq;
            if (mx == tmx && my == tmy) { why = TS_OK; break; }
            if (!(mx == omx && my == omy)) {
                new_sq = 1;
                if (nl < PT2_MAX_T) lane[nl] = (int64_t)sq;
                nl++;
                if (pill_on(e, mx, my)) { why = TS_PILL; break; }
            }
        }
        if (e->ts_wn > 0 && ts_tank_hit(e, w->x, w->y)) { why = TS_TANK; break; }
        if (new_sq) {
            if (extra_find(extra, (int64_t)sq) >= 0) { why = TS_PLANNED; break; }
            double tt = ttype(e, mx, my);
            if (tt == e->T_BUILDING || tt == e->T_HALFBUILD) { why = TS_WALL; break; }
            if (e->ts_boats && tt == e->T_BOAT) { why = TS_BOAT; break; }
            if (base_stops(e, mx, my)) { why = TS_BASE; break; }
        }
    }
    if (why == TS_SHORT) t = t - 1;
    *nl_out = nl;
    st->t = t; st->mx = mx; st->my = my;
    return why;
}

/* The same walk, jumping from one tick where the square changes to the
 * next (gh_pt2_walk.h). Exact when there are no tanks to test (the only
 * test made on a tick with no new square), the walk is on walk_step's
 * integer fast path and the life is at most PT2W_MAX_T ticks: on the
 * ticks it skips, the per-tick walk only steps. The square reads use the
 * square's index once (pill_on, ttype and base_at stamps) and make the
 * same calls as before on a cache miss. The next change tick on each
 * axis comes from the last one by an add (Pt2wAxis), not a division:
 * the same ticks and squares as pt2w_next2. */
static int ts_walk_jump(Ev *e, const Walk *w, int32_t N, double omx, double omy, double tmx, double tmy,
                        const Extra *extra, int64_t *lane, int *nl_out, TsStop *st) {
    Pt2Ctx *c = e->c;
    const int32_t x0 = w->xi, y0 = w->yi, xs = w->xsi, ys = w->ysi;
    int nl = 0;
    double last_sq = -1;
    double mx = -1, my = -1;
    int why = TS_SHORT;
    int32_t t = 1;
    Pt2wAxis ax, ay;
    pt2w_ax_init(&ax, x0, xs);
    pt2w_ax_init(&ay, y0, ys);
    while (t <= N) {
        int32_t mxi = pt2w_ax_sq(&ax), myi = pt2w_ax_sq(&ay);
        mx = (double)mxi; my = (double)myi;
        int64_t sqi = (int64_t)myi * 256 + mxi;
        double sq = (double)sqi;
        if (sq != last_sq) {
            last_sq = sq;
            if (mx == tmx && my == tmy) { why = TS_OK; break; }
            if (!(mx == omx && my == omy)) {
                if (nl < PT2_MAX_T) lane[nl] = sqi;
                nl++;
                /* mxi, myi >= 0 (unsigned shift): in the map when both <= 255. */
                int in = mxi <= 255 && myi <= 255;
                int k = (int)(sqi & (PT2_MAP_SQ - 1));
                int p;
                if (in && c->po_stamp[k] == c->gen) { PC(C_po_hit, 1); p = c->po_val[k]; }
                else p = pill_on(e, mx, my);
                if (p) { why = TS_PILL; break; }
                if (extra_find(extra, sqi) >= 0) { why = TS_PLANNED; break; }
                double tt;
                if (in && c->tt_stamp[k] == c->gen) { e->tt_hits += 1; tt = c->tt_val[k]; }
                else tt = ttype(e, mx, my);
                if (tt == e->T_BUILDING || tt == e->T_HALFBUILD) { why = TS_WALL; break; }
                if (e->ts_boats && tt == e->T_BOAT) { why = TS_BOAT; break; }
                /* base_stops: no Lua call for a square with no base_at
                 * stamp; a key past the stamp table goes the Lua way. */
                if (e->bs_on && (!e->ba_tab || sqi >= PT2_MAP_SQ || c->ba_stamp[k] == c->gen)
                    && base_stops(e, mx, my)) { why = TS_BASE; break; }
            }
        }
        t = ax.k < ay.k ? ax.k : ay.k;
        if (t > N) break;
        pt2w_ax_pass(&ax, &ay, t);
    }
    if (why == TS_SHORT) t = N;
    PC(C_walk_tshot_steps, t);
    *nl_out = nl;
    st->t = (double)t; st->mx = mx; st->my = my;
    return why;
}

#if PT2_DDA_CHECK
/* The check build only: the jump walk as it was, one pt2w_next2 (two
 * divisions) per square change. */
static int ts_walk_jump_div(Ev *e, const Walk *w, int32_t N, double omx, double omy, double tmx, double tmy,
                        const Extra *extra, int64_t *lane, int *nl_out, TsStop *st) {
    Pt2Ctx *c = e->c;
    const int32_t x0 = w->xi, y0 = w->yi, xs = w->xsi, ys = w->ysi;
    int nl = 0;
    double last_sq = -1;
    double mx = -1, my = -1;
    int why = TS_SHORT;
    int32_t t = 1;
    while (t <= N) {
        int32_t xi = pt2w_pos(x0, xs, t), yi = pt2w_pos(y0, ys, t);
        int32_t mxi = (int32_t)((uint32_t)xi >> 8), myi = (int32_t)((uint32_t)yi >> 8);
        mx = (double)mxi; my = (double)myi;
        int64_t sqi = (int64_t)myi * 256 + mxi;
        double sq = (double)sqi;
        if (sq != last_sq) {
            last_sq = sq;
            if (mx == tmx && my == tmy) { why = TS_OK; break; }
            if (!(mx == omx && my == omy)) {
                if (nl < PT2_MAX_T) lane[nl] = sqi;
                nl++;
                /* mxi, myi >= 0 (unsigned shift): in the map when both <= 255. */
                int in = mxi <= 255 && myi <= 255;
                int k = (int)(sqi & (PT2_MAP_SQ - 1));
                int p;
                if (in && c->po_stamp[k] == c->gen) { PC(C_po_hit, 1); p = c->po_val[k]; }
                else p = pill_on(e, mx, my);
                if (p) { why = TS_PILL; break; }
                if (extra_find(extra, sqi) >= 0) { why = TS_PLANNED; break; }
                double tt;
                if (in && c->tt_stamp[k] == c->gen) { e->tt_hits += 1; tt = c->tt_val[k]; }
                else tt = ttype(e, mx, my);
                if (tt == e->T_BUILDING || tt == e->T_HALFBUILD) { why = TS_WALL; break; }
                if (e->ts_boats && tt == e->T_BOAT) { why = TS_BOAT; break; }
                /* base_stops: no Lua call for a square with no base_at
                 * stamp; a key past the stamp table goes the Lua way. */
                if (e->bs_on && (!e->ba_tab || sqi >= PT2_MAP_SQ || c->ba_stamp[k] == c->gen)
                    && base_stops(e, mx, my)) { why = TS_BASE; break; }
            }
        }
        t = pt2w_next2(x0, xs, y0, ys, t);
    }
    if (why == TS_SHORT) t = N;
    PC(C_walk_tshot_steps, t);
    *nl_out = nl;
    st->t = (double)t; st->mx = mx; st->my = my;
    return why;
}
#endif

#if PT2_WALK_CHECK
/* The walk check build: every tank shot walk the jump can take runs both
 * ways and the results are compared (stop reason, stop tick and square,
 * lane). The counts and the time of each way go to stderr. */
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#include <time.h>
static uint64_t wc_tsc(void) { return __rdtsc(); }
static struct {
    uint64_t walks, compared, bad, tsc_ticks, tsc_jump, tsc0;
    double   wall0;
    int      started;
    uint64_t why_n[TS_NARROW + 1];
    /* idea 3: the life ticks and origin square kept */
    uint64_t lo_cmp, lo_bad, tsc_ru_walk;
    /* idea 4: the reuse against a new walk */
    uint64_t ru_cmp, ru_bad, ru_why[TS_NARROW + 1];
    /* the last walk's stop and lane (for the reuse compare) */
    TsStop   m_st; int m_nl; int64_t m_lane[PT2_MAX_T];
} s_wc;
static double wc_wall(void) { struct timespec ts; timespec_get(&ts, TIME_UTC); return ts.tv_sec + ts.tv_nsec * 1e-9; }
static void wc_report(void) {
    if (!s_wc.started) return;
    double us = (wc_wall() - s_wc.wall0) * 1e6;
    double tpu = us > 0 ? (double)(wc_tsc() - s_wc.tsc0) / us : 0;
    double cn = s_wc.compared ? (double)s_wc.compared : 1;
    fprintf(stderr, "PT2_WALK_CHECK walks=%llu compared=%llu mismatches=%llu tsc_per_us=%.1f ticks_ns=%.1f jump_ns=%.1f"
            " ok=%llu short=%llu wall=%llu pill=%llu base=%llu planned=%llu boat=%llu tank=%llu\n",
            (unsigned long long)s_wc.walks, (unsigned long long)s_wc.compared, (unsigned long long)s_wc.bad, tpu,
            tpu > 0 ? s_wc.tsc_ticks / cn / tpu * 1000 : 0, tpu > 0 ? s_wc.tsc_jump / cn / tpu * 1000 : 0,
            (unsigned long long)s_wc.why_n[TS_OK], (unsigned long long)s_wc.why_n[TS_SHORT],
            (unsigned long long)s_wc.why_n[TS_WALL], (unsigned long long)s_wc.why_n[TS_PILL],
            (unsigned long long)s_wc.why_n[TS_BASE], (unsigned long long)s_wc.why_n[TS_PLANNED],
            (unsigned long long)s_wc.why_n[TS_BOAT], (unsigned long long)s_wc.why_n[TS_TANK]);
    double rn = s_wc.ru_cmp ? (double)s_wc.ru_cmp : 1;
    fprintf(stderr, "PT2_WALK_CHECK3 life_origin_compared=%llu life_origin_mismatches=%llu\n",
            (unsigned long long)s_wc.lo_cmp, (unsigned long long)s_wc.lo_bad);
    fprintf(stderr, "PT2_WALK_CHECK4 skipped_walk_ns=%.1f\n", tpu > 0 ? s_wc.tsc_ru_walk / rn / tpu * 1000 : 0);
    fprintf(stderr, "PT2_WALK_CHECK4 reuse_compared=%llu reuse_mismatches=%llu ok=%llu short=%llu pill=%llu"
            " planned=%llu other=%llu\n",
            (unsigned long long)s_wc.ru_cmp, (unsigned long long)s_wc.ru_bad,
            (unsigned long long)s_wc.ru_why[TS_OK], (unsigned long long)s_wc.ru_why[TS_SHORT],
            (unsigned long long)s_wc.ru_why[TS_PILL], (unsigned long long)s_wc.ru_why[TS_PLANNED],
            (unsigned long long)(s_wc.ru_cmp - s_wc.ru_why[TS_OK] - s_wc.ru_why[TS_SHORT]
                                 - s_wc.ru_why[TS_PILL] - s_wc.ru_why[TS_PLANNED]));
    fflush(stderr);
}

/* idea 3: the evaluate's life and the kept origin square against fresh ones. */
static void wc_life_origin_check(Ev *e, double n, double ox, double oy, double omx, double omy) {
    double f[3] = { life_ticks(e, PT2_TANK_FIRE_LEN), rsh8(ox), rsh8(oy) }, k[3] = { n, omx, omy };
    s_wc.lo_cmp++;
    if (memcmp(f, k, sizeof(f)) != 0) {
        s_wc.lo_bad++;
        if (s_wc.lo_bad <= 20)
            fprintf(stderr, "PT2_WALK_CHECK3 MISMATCH life/origin kept=(%.17g,%g,%g) fresh=(%.17g,%g,%g)\n",
                    n, omx, omy, f[0], f[1], f[2]);
    }
}

static void wc_memo_keep(Ev *e, const TsStop *st, int nl, const int64_t *lane) {
    (void)e;
    s_wc.m_st = *st; s_wc.m_nl = nl;
    memcpy(s_wc.m_lane, lane, sizeof(int64_t) * (size_t)(nl < PT2_MAX_T ? nl : PT2_MAX_T));
}

static int tank_shot_walk_angle(Ev *e, double ox, double oy, double angle, double tmx, double tmy,
                                const Extra *extra, Lane **lane_out);

/* idea 4: a reuse is checked against a new walk made in its place: the
 * same stop reason, stop tick and square, lane, the same tt_hits added,
 * and no Lua callback in the new walk. The new walk's result is used. */
static int wc_reuse_check(Ev *e, double ox, double oy, double angle, double tmx, double tmy,
                          const Extra *extra) {
    int why0 = e->tsm_why;
    double tt0 = e->tsm_tt;
    TsStop st0 = s_wc.m_st;
    int nl0 = s_wc.m_nl;
    int64_t lane0[PT2_MAX_T];
    memcpy(lane0, s_wc.m_lane, sizeof(lane0));
    double h0 = e->tt_hits;
    uint64_t lua0 = s_wc_lua;
    uint64_t t0 = wc_tsc();
    int why = tank_shot_walk_angle(e, ox, oy, angle, tmx, tmy, extra, NULL);
    s_wc.tsc_ru_walk += wc_tsc() - t0;
    int same = why == why0 && s_wc.m_nl == nl0 && memcmp(&s_wc.m_st, &st0, sizeof(st0)) == 0
               && e->tt_hits - h0 == tt0 && s_wc_lua == lua0;
    for (int i = 0; same && i < nl0 && i < PT2_MAX_T; i++) same = s_wc.m_lane[i] == lane0[i];
    s_wc.ru_cmp++;
    s_wc.ru_why[why]++;
    if (!same) {
        s_wc.ru_bad++;
        if (s_wc.ru_bad <= 20)
            fprintf(stderr, "PT2_WALK_CHECK4 MISMATCH o=(%g,%g) angle=%.9g tm=(%g,%g) kept: why=%d t=%g sq=(%g,%g) nl=%d tt=%g"
                    "  new: why=%d t=%g sq=(%g,%g) nl=%d tt=%g lua=%llu\n", ox, oy, angle, tmx, tmy,
                    why0, st0.t, st0.mx, st0.my, nl0, tt0, why, s_wc.m_st.t, s_wc.m_st.mx, s_wc.m_st.my,
                    s_wc.m_nl, e->tt_hits - h0, (unsigned long long)(s_wc_lua - lua0));
    }
    return why;
}
#endif

#if PT2_DDA_CHECK && !PT2_WALK_CHECK
/* The DDA check build: each jump walk against the division walk (stop
 * reason, stop tick and square, lane), and the change ticks and squares
 * of the whole life both ways. The division walk runs second, so the
 * game reads are the same as a normal build's on the walk that counts. */
static struct {
    int      started;
    uint64_t walks, ticks_walks, bad, seq_walks, seq_events, seq_bad, lane_out, lane_ok;
} s_dc;
static void dc_report(void) {
    if (!s_dc.started) return;
    fprintf(stderr, "PT2_DDA_CHECK jump_walks=%llu ticks_walks=%llu walk_mismatches=%llu seq_walks=%llu"
            " seq_events=%llu seq_mismatches=%llu lane_walks=%llu lanes_kept=%llu fallbacks=0\n",
            (unsigned long long)s_dc.walks, (unsigned long long)s_dc.ticks_walks, (unsigned long long)s_dc.bad,
            (unsigned long long)s_dc.seq_walks, (unsigned long long)s_dc.seq_events,
            (unsigned long long)s_dc.seq_bad, (unsigned long long)s_dc.lane_out, (unsigned long long)s_dc.lane_ok);
    fflush(stderr);
}
static void dc_check(Ev *e, const Walk *w, int32_t N, double omx, double omy, double tmx, double tmy,
                     const Extra *extra, int why, const int64_t *lane, int nl, const TsStop *st) {
    if (!s_dc.started) { s_dc.started = 1; atexit(dc_report); }
    s_dc.walks++;
    /* The change ticks and squares of the whole life, both ways. */
    {
        const int32_t x0 = w->xi, y0 = w->yi, xs = w->xsi, ys = w->ysi;
        Pt2wAxis ax, ay;
        pt2w_ax_init(&ax, x0, xs);
        pt2w_ax_init(&ay, y0, ys);
        int32_t ta = 1, tb = 1;
        int bad = 0;
        s_dc.seq_walks++;
        while (ta <= N || tb <= N) {
            int32_t mxa = (int32_t)((uint32_t)pt2w_pos(x0, xs, ta) >> 8), mya = (int32_t)((uint32_t)pt2w_pos(y0, ys, ta) >> 8);
            int32_t mxb = pt2w_ax_sq(&ax), myb = pt2w_ax_sq(&ay);
            s_dc.seq_events++;
            if (ta != tb || mxa != mxb || mya != myb) { bad = 1; break; }
            ta = pt2w_next2(x0, xs, y0, ys, ta);
            tb = ax.k < ay.k ? ax.k : ay.k;
            if (tb > N) { if (ta <= N) bad = 1; break; }
            pt2w_ax_pass(&ax, &ay, tb);
        }
        if (bad) {
            s_dc.seq_bad++;
            if (s_dc.seq_bad <= 20)
                fprintf(stderr, "PT2_DDA_CHECK SEQ MISMATCH x0=%d y0=%d xs=%d ys=%d N=%d ta=%d tb=%d\n",
                        (int)x0, (int)y0, (int)xs, (int)ys, (int)N, (int)ta, (int)tb);
        }
    }
    /* The whole walk, the division way. */
    int64_t lane2[PT2_MAX_T];
    int nl2 = 0;
    TsStop st2;
    double h0 = e->tt_hits, m0 = e->tt_miss_n, u0 = e->unc_n;
    int why2 = ts_walk_jump_div(e, w, N, omx, omy, tmx, tmy, extra, lane2, &nl2, &st2);
    e->tt_hits = h0; e->tt_miss_n = m0; e->unc_n = u0;
    int same = why == why2 && nl == nl2 && st->t == st2.t && st->mx == st2.mx && st->my == st2.my;
    for (int i = 0; same && i < nl && i < PT2_MAX_T; i++) same = lane[i] == lane2[i];
    if (!same) {
        s_dc.bad++;
        if (s_dc.bad <= 20)
            fprintf(stderr, "PT2_DDA_CHECK MISMATCH x0=%d y0=%d xs=%d ys=%d N=%d dda: why=%d t=%g sq=(%g,%g) nl=%d"
                    "  div: why=%d t=%g sq=(%g,%g) nl=%d\n", (int)w->xi, (int)w->yi, (int)w->xsi, (int)w->ysi,
                    (int)N, why, st->t, st->mx, st->my, nl, why2, st2.t, st2.mx, st2.my, nl2);
    }
    if ((s_dc.walks & 262143) == 0) dc_report();
}
#endif

/* rsh8 of the origin, kept for the last origin. */
static void ts_origin(Ev *e, double ox, double oy, double *omx, double *omy) {
    uint64_t kx = pt2w_bits(ox), ky = pt2w_bits(oy);
    if (!(e->om_has && e->om_kx == kx && e->om_ky == ky)) {
        e->om_has = 1; e->om_kx = kx; e->om_ky = ky;
        e->om_mx = rsh8(ox); e->om_my = rsh8(oy);
    }
    *omx = e->om_mx; *omy = e->om_my;
}

static void ts_key(const Ev *e, double ox, double oy, double angle, double tmx, double tmy,
                   const Extra *extra, uint64_t serial, Pt2wKey *k) {
    k->ox = pt2w_bits(ox); k->oy = pt2w_bits(oy); k->angle = pt2w_bits(angle);
    k->tmx = pt2w_bits(tmx); k->tmy = pt2w_bits(tmy);
    k->extra = extra; k->extra_n = extra ? extra->n : -1;
    k->gen = e->c->gen; k->serial = serial;
}

/* The walk split (log only, profiler on): the counts of every walk, and
 * the parts' TSC ticks of a sampled walk (zs): setup (lane reserve to
 * the origin square; reserve is the lane_reserve part of it), loop (the walk), after (the reuse key and the
 * lane cut), whole (all three), timer (an empty pair of TSC reads),
 * qpc (one pf_clock, the zone profiler's timer) and rewalk (the stamp
 * reads of the lane's squares again, warm: memory reads only). The
 * extra_find calls of a walk come from its stop: one per lane square
 * past the pill test. Nothing here changes a read, a stamp or a call. */
static volatile uint32_t zw_sink;
static void zw_note(Ev *e, Pt2Prof *p, int zs, int64_t z0, int64_t zr, int64_t z1, int64_t z2, int jump, int why,
                    int nl, const int64_t *lane, const Extra *extra, int lane_out) {
    int64_t z3 = zs ? ZW_TSC() : 0;
    double *k = p->cnt;
    k[C_zw_walks] += 1;
    k[jump ? C_zw_jump : C_zw_ticks] += 1;
    if (e->ts_nt > 0) {
        k[C_zw_tank_walks] += 1;
        k[C_zw_tank_kept] += e->ts_wn;
        if (e->ts_wn == 0) k[C_zw_tank_none] += 1;
    }
    if (lane_out) k[C_zw_lane_out] += 1;
    if (e->ts_boats) k[C_zw_boats] += 1;
    k[C_zw_nl] += nl;
    int nf = nl - (why == TS_PILL ? 1 : 0);
    if (nf < 0) nf = 0;
    k[C_zw_extra_find] += nf;
    if (extra) {
        k[C_zw_extra_walks] += 1;
        k[C_zw_extra_n] += extra->n;
        k[C_zw_extra_scan] += (double)nf * extra->n;
    }
    switch (why) {
    case TS_OK: k[C_zw_why_ok] += 1; break;
    case TS_SHORT: k[C_zw_why_short] += 1; break;
    case TS_WALL: k[C_zw_why_wall] += 1; break;
    case TS_PILL: k[C_zw_why_pill] += 1; break;
    case TS_BASE: k[C_zw_why_base] += 1; break;
    case TS_PLANNED: k[C_zw_why_planned] += 1; break;
    case TS_BOAT: k[C_zw_why_boat] += 1; break;
    case TS_TANK: k[C_zw_why_tank] += 1; break;
    default: break;
    }
    if (!zs) return;
    if (!p->zw_tsc0) { p->zw_tsc0 = ZW_TSC(); p->zw_qpc0 = pf_clock(); }
    /* a sample longer than ZW_OUT_TSC (a thread switch, a page fault
     * storm) goes to zw_out / zw_ns_out, not to the parts */
    if (z3 - z0 > ZW_OUT_TSC) { k[C_zw_out] += 1; k[C_zw_ns_out] += (double)(z3 - z0); return; }
    k[C_zw_smp] += 1;
    k[C_zw_ns_setup] += (double)(z1 - z0);
    k[C_zw_ns_reserve] += (double)(zr - z0);
    k[C_zw_ns_loop] += (double)(z2 - z1);
    if (jump) { k[C_zw_smp_jump] += 1; k[C_zw_ns_loop_jump] += (double)(z2 - z1); }
    k[C_zw_ns_after] += (double)(z3 - z2);
    k[C_zw_ns_whole] += (double)(z3 - z0);
    int64_t ta = ZW_TSC(), tb = ZW_TSC();
    k[C_zw_ns_timer] += (double)(tb - ta);
    ta = ZW_TSC(); (void)pf_clock(); tb = ZW_TSC();
    k[C_zw_ns_qpc] += (double)(tb - ta);
    {
        const Pt2Ctx *c = e->c;
        int m = nl < PT2_MAX_T ? nl : PT2_MAX_T;
        uint32_t acc = 0;
        ta = ZW_TSC();
        for (int i = 0; i < m; i++) {
            int q = (int)(lane[i] & (PT2_MAP_SQ - 1));
            acc += c->po_stamp[q] + c->tt_stamp[q] + c->ba_stamp[q] + (uint32_t)c->po_val[q];
        }
        tb = ZW_TSC();
        zw_sink = acc;
        k[C_zw_ns_rewalk] += (double)(tb - ta);
    }
}

/* The tanks a tank shot walk can hit: the ones whose place is inside the
 * box of the walk's path, made bigger by the hit radius. walk_step moves
 * the shell by floor(t * xs / 256) after t ticks (the carry is exact on
 * the integer path, and within a rounding on the other), so every place
 * the walk tests lies between x0 and x0 + n * xs / 256 (and the same in
 * y). A tank further than the hit radius from that box fails ts_tank_hit's
 * |dx| < r or |dy| < r test on every tick, so leaving it out changes no
 * walk. The box has 2 more world units each side for the rounding. With
 * no tank left, the walk can take the jump walk, which is exact when no
 * tank is tested. A life that is not a finite number keeps every tank. */
/* PT2_V2_CACHE: the walk's path box into the box of the part being made
 * for the store (rb_on), with or without tanks now: a later run with a
 * tank in the box makes the part again. A life that is not a finite
 * number: every tank counts (rb_inf). */
static void rb_note(Ev *e, const Walk *w, double n) {
    if (!(n >= 0 && n <= 1e6)) { e->rb_inf = 1; return; }
    double x0 = w->x, y0 = w->y;
    double x1 = x0 + n * w->xs / 256, y1 = y0 + n * w->ys / 256;
    double m = e->sh_hit_r + 2;
    double xlo = (x0 < x1 ? x0 : x1) - m, xhi = (x0 < x1 ? x1 : x0) + m;
    double ylo = (y0 < y1 ? y0 : y1) - m, yhi = (y0 < y1 ? y1 : y0) + m;
    if (!(xlo == xlo && xhi == xhi && ylo == ylo && yhi == yhi)) { e->rb_inf = 1; return; }
    if (!e->rb_any) { e->rb_any = 1; e->rb_x0 = xlo; e->rb_x1 = xhi; e->rb_y0 = ylo; e->rb_y1 = yhi; return; }
    if (xlo < e->rb_x0) e->rb_x0 = xlo;
    if (xhi > e->rb_x1) e->rb_x1 = xhi;
    if (ylo < e->rb_y0) e->rb_y0 = ylo;
    if (yhi > e->rb_y1) e->rb_y1 = yhi;
}

static void ts_path_box(Ev *e, const Walk *w, double n) {
    e->ts_wt = e->ts_t;
    e->ts_wn = e->ts_nt;
    if (e->rb_on) rb_note(e, w, n);
    if (e->ts_nt <= 0 || !(n >= 0 && n <= 1e6)) return;
    double x0 = w->x, y0 = w->y;
    double x1 = x0 + n * w->xs / 256, y1 = y0 + n * w->ys / 256;
    double m = e->sh_hit_r + 2;
    double xlo = (x0 < x1 ? x0 : x1) - m, xhi = (x0 < x1 ? x1 : x0) + m;
    double ylo = (y0 < y1 ? y0 : y1) - m, yhi = (y0 < y1 ? y1 : y0) + m;
    int k = 0;
    for (int i = 0; i < e->ts_nt; i++) {
        double tx = e->ts_t[2 * i], ty = e->ts_t[2 * i + 1];
        /* a NaN place fails both tests and is kept */
        if (tx < xlo || tx > xhi || ty < ylo || ty > yhi) continue;
        e->ts_f[2 * k] = tx; e->ts_f[2 * k + 1] = ty; k++;
    }
    e->ts_wt = e->ts_f;
    e->ts_wn = k;
}

/* shadow.tank_shot_angle: the shot at gun angle angle (brad, float). */
static int tank_shot_walk_angle__p(Ev *e, double ox, double oy, double angle, double tmx, double tmy,
                                const Extra *extra, Lane **lane_out) {
    /* the walk split (log only, profiler on): 1 walk in ZW_SAMPLE is timed */
    Pt2Prof *zp = t_pf;
    int zs = zp && ((++zp->zw_n) % ZW_SAMPLE) == 0;
    int64_t z0 = zs ? ZW_TSC() : 0, z1 = 0, z2 = 0, zr;
    int64_t lane_tmp[PT2_MAX_T];
    LaneRes lres;
    int64_t *lane = lane_out ? lane_reserve(e, &lres) : lane_tmp;
    zr = zs ? ZW_TSC() : 0;
    angle = f32(angle);
    e->ts_last_angle = angle;
    double xa, ya, xs, ys;
    calc_distance_both(angle, e->sh_speed, &xa, &ya, &xs, &ys);
    Walk w;
    walk_init(&w, ox + e->sh_add * xa, oy + e->sh_add * ya, xs, ys);
    double n = e->ts_life;
    double omx, omy;
    ts_origin(e, ox, oy, &omx, &omy);
#if PT2_WALK_CHECK
    wc_life_origin_check(e, n, ox, oy, omx, omy);
#endif
    int nl, why;
    TsStop st;
    double tt0 = e->tt_hits, tm0 = e->tt_miss_n, unc0 = e->unc_n;
    ts_path_box(e, &w, n);
    /* n <= PT2W_MAX_T is false for a NaN life (no ticks either way). */
    int jump = w.fast && e->ts_wn <= 0 && n <= PT2W_MAX_T;
    if (zs) z1 = ZW_TSC();
#if PT2_WALK_CHECK
    {
        int64_t lane2[PT2_MAX_T];
        int nl2 = 0, why2;
        TsStop st2;
        Walk w2 = w;
        if (!s_wc.started) { s_wc.started = 1; s_wc.wall0 = wc_wall(); s_wc.tsc0 = wc_tsc(); atexit(wc_report); }
        s_wc.walks++;
        /* the walk made (jump, or ticks with the path box's tanks) against
         * the per-tick walk with every tank (ts_path_box off) */
        int boxed = e->ts_wn != e->ts_nt;
        const double *wt = e->ts_wt; int wn = e->ts_wn;
#define WC_REF() (e->ts_wt = e->ts_t, e->ts_wn = e->ts_nt, \
        why2 = ts_walk_ticks(e, &w2, n, omx, omy, tmx, tmy, extra, lane2, &nl2, &st2), \
        e->ts_wt = wt, e->ts_wn = wn)
#define WC_RUN() (jump ? ts_walk_jump(e, &w, (int32_t)n, omx, omy, tmx, tmy, extra, lane, &nl, &st) \
                       : ts_walk_ticks(e, &w, n, omx, omy, tmx, tmy, extra, lane, &nl, &st))
        if (jump || boxed) {
            uint64_t a0, a1, b0, b1;
            if (s_wc.walks & 1) {
                b0 = wc_tsc(); why = WC_RUN(); b1 = wc_tsc();
                a0 = wc_tsc(); WC_REF(); a1 = wc_tsc();
            } else {
                a0 = wc_tsc(); WC_REF(); a1 = wc_tsc();
                b0 = wc_tsc(); why = WC_RUN(); b1 = wc_tsc();
            }
#undef WC_REF
#undef WC_RUN
            s_wc.tsc_ticks += a1 - a0; s_wc.tsc_jump += b1 - b0;
            s_wc.compared++;
            int same = why == why2 && nl == nl2 && st.t == st2.t && st.mx == st2.mx && st.my == st2.my;
            for (int i = 0; same && i < nl && i < PT2_MAX_T; i++) same = lane[i] == lane2[i];
            if (!same) {
                s_wc.bad++;
                if (s_wc.bad <= 20)
                    fprintf(stderr, "PT2_WALK_CHECK MISMATCH x0=%d y0=%d xs=%d ys=%d n=%g o=(%g,%g) tm=(%g,%g)"
                            " ticks: why=%d t=%g sq=(%g,%g) nl=%d  jump: why=%d t=%g sq=(%g,%g) nl=%d\n",
                            (int)w2.xi, (int)w2.yi, (int)w2.xsi, (int)w2.ysi, n, omx, omy, tmx, tmy,
                            why2, st2.t, st2.mx, st2.my, nl2, why, st.t, st.mx, st.my, nl);
            }
        } else {
            why = ts_walk_ticks(e, &w, n, omx, omy, tmx, tmy, extra, lane, &nl, &st);
        }
        s_wc.why_n[why]++;
        if ((s_wc.walks & 262143) == 0) wc_report();
    }
#elif PT2_DDA_CHECK
    if (jump) {
        why = ts_walk_jump(e, &w, (int32_t)n, omx, omy, tmx, tmy, extra, lane, &nl, &st);
        dc_check(e, &w, (int32_t)n, omx, omy, tmx, tmy, extra, why, lane, nl, &st);
    } else {
        why = ts_walk_ticks(e, &w, n, omx, omy, tmx, tmy, extra, lane, &nl, &st);
        s_dc.ticks_walks++;
    }
#else
    if (jump) why = ts_walk_jump(e, &w, (int32_t)n, omx, omy, tmx, tmy, extra, lane, &nl, &st);
    else why = ts_walk_ticks(e, &w, n, omx, omy, tmx, tmy, extra, lane, &nl, &st);
#endif
    if (zs) z2 = ZW_TSC();
    /* Kept for the reuse: a walk again with the same key reads the same
     * squares, all from the stamps (every read here was stamped), so it
     * would add this walk's ttype reads to tt_hits and stop the same way. */
    e->walk_serial++;
    ts_key(e, ox, oy, angle, tmx, tmy, extra, e->walk_serial, &e->tsm_key);
    e->tsm_ok = e->unc_n == unc0;
    e->tsm_why = why;
    e->tsm_tt = (e->tt_hits - tt0) + (e->tt_miss_n - tm0);
#if PT2_WALK_CHECK
    wc_memo_keep(e, &st, nl, lane);
#endif
    if (lane_out) {
        if (why == TS_OK && nl > PT2_MAX_T) luaL_error(e->L, "gh_pt2_v2: lane too long");
        Lane *l = lane_done(e, &lres, why == TS_OK, nl);
        if (l) *lane_out = l;
#if PT2_DDA_CHECK && !PT2_WALK_CHECK
        s_dc.lane_out++;
        if (l) s_dc.lane_ok++;
#endif
    }
    if (zp) zw_note(e, zp, zs, z0, zr, z1, z2, jump, why, nl, lane, extra, lane_out != NULL);
    return why;
}

static int tank_shot_walk_angle(Ev *e, double ox, double oy, double angle, double tmx, double tmy, const Extra *extra, Lane **lane_out) { PB(P_tank_shot_walk_angle); int r_ = tank_shot_walk_angle__p(e, ox, oy, angle, tmx, tmy, extra, lane_out); PE(); return r_; }

/* The same walk, when the last walk made had the same key (aim_wide's
 * centre walk right after tank_shot's walk at the same angle): its stop
 * reason, with the ttype reads it would count. Else a new walk. */
static int tank_shot_walk_again(Ev *e, double ox, double oy, double angle, double tmx, double tmy,
                                const Extra *extra) {
    /* PT2_V2_CACHE: a part made for the store walks each shot, so its
     * box has every walk (the walk gives the same stop reason) */
    if (e->tsm_ok && e->rb_on && e->pc_lost) {
        /* log only: would the memo have given this walk? (the walk runs) */
        Pt2wKey k;
        ts_key(e, ox, oy, f32(angle), tmx, tmy, extra, e->walk_serial, &k);
        if (pt2w_key_same(&k, &e->tsm_key)) {
            int64_t t0 = pf_clock();
            int r = tank_shot_walk_angle(e, ox, oy, angle, tmx, tmy, extra, NULL);
            e->pc_lost_ts += 1; e->pc_lost_ts_us += (double)(pf_clock() - t0) * pf_tick_us();
            return r;
        }
    }
    if (e->tsm_ok && !e->rb_on && !e->pc_nomemo) {
        Pt2wKey k;
        ts_key(e, ox, oy, f32(angle), tmx, tmy, extra, e->walk_serial, &k);
        if (pt2w_key_same(&k, &e->tsm_key)) {
#if PT2_WALK_CHECK
            return wc_reuse_check(e, ox, oy, angle, tmx, tmy, extra);
#else
            PC(C_ts_reuse, 1);
            e->tt_hits += e->tsm_tt;
            return e->tsm_why;
#endif
        }
    }
    return tank_shot_walk_angle(e, ox, oy, angle, tmx, tmy, extra, NULL);
}

static int tank_shot_walk__p(Ev *e, double ox, double oy, double ax, double ay, double tmx, double tmy,
                          const Extra *extra, Lane **lane_out) {
    return tank_shot_walk_angle(e, ox, oy, tank_angle(ox, oy, ax, ay), tmx, tmy, extra, lane_out);
}
static int tank_shot_walk(Ev *e, double ox, double oy, double ax, double ay, double tmx, double tmy, const Extra *extra, Lane **lane_out) { PB(P_tank_shot_walk); int r_ = tank_shot_walk__p(e, ox, oy, ax, ay, tmx, tmy, extra, lane_out); PE(); return r_; }

static Ray *cast__p(Ev *e, Arena *a, double sx, double sy, double tx, double ty, double len,
                 const Extra *extra, int keep, Ray *scratch) {
    return cast_walk(e, a, sx, sy, tx, ty, len, extra, keep, scratch);
}
static Ray *cast(Ev *e, Arena *a, double sx, double sy, double tx, double ty, double len, const Extra *extra, int keep, Ray *scratch) { PB(P_cast); Ray * r_ = cast__p(e, a, sx, sy, tx, ty, len, extra, keep, scratch); PE(); return r_; }

/* shadow.tank_shot: the walk. */
static int tank_shot__p(Ev *e, double ox, double oy, double ax, double ay, double tmx, double tmy,
                     const Extra *extra, Lane **lane_out) {
    return tank_shot_walk(e, ox, oy, ax, ay, tmx, tmy, extra, lane_out);
}
static int tank_shot(Ev *e, double ox, double oy, double ax, double ay, double tmx, double tmy, const Extra *extra, Lane **lane_out) { PB(P_tank_shot); int r_ = tank_shot__p(e, ox, oy, ax, ay, tmx, tmy, extra, lane_out); PE(); return r_; }

/* ── table.sort ─────────────────────────────────────────────────────── */
/* LuaJIT lib_table.c auxsort over a[l..u] (1-based, as the Lua list),
 * comparison for comparison, so equal keys end in the same order. */
typedef int (*LtFn)(void *cx, void *a, void *b);

static void auxsort(lua_State *L, void **a, int l, int u, LtFn lt, void *cx) {
    while (l < u) {
        int i, j; void *t;
        if (lt(cx, a[u], a[l])) { t = a[l]; a[l] = a[u]; a[u] = t; }
        if (u - l == 1) break;
        i = (l + u) / 2;
        if (lt(cx, a[i], a[l])) { t = a[i]; a[i] = a[l]; a[l] = t; }
        else { if (lt(cx, a[u], a[i])) { t = a[i]; a[i] = a[u]; a[u] = t; } }
        if (u - l == 2) break;
        void *P = a[i]; t = a[i]; a[i] = a[u - 1]; a[u - 1] = t;
        i = l; j = u - 1;
        for (;;) {
            while (lt(cx, a[++i], P)) { if (i >= u) luaL_error(L, "invalid order function for sorting"); }
            while (lt(cx, P, a[--j])) { if (j <= l) luaL_error(L, "invalid order function for sorting"); }
            if (j < i) break;
            t = a[i]; a[i] = a[j]; a[j] = t;
        }
        t = a[u - 1]; a[u - 1] = a[i]; a[i] = t;
        if (i - l < u - i) { j = l; i = i - 1; l = i + 2; } else { j = i + 1; i = u; u = j - 2; }
        auxsort(L, a, j, i, lt, cx);
    }
}
/* table.sort(list) of n entries at a[1..n] */
static void lsort(lua_State *L, void **a, int n, LtFn lt, void *cx) { PT_ENTER(C_pt_sort_t); PB(P_lsort); auxsort(L, a, 1, n, lt, cx); PE(); PT_LEAVE(C_pt_sort_t); }

/* ── Wedges ─────────────────────────────────────────────────────────── */
static double bearing(double dx, double dy) { return atan2(dx, -dy); }
static double wrap(double a) {
    if (a > PT2_PI) a = a - PT2_TWO_PI; else if (a <= -PT2_PI) a = a + PT2_TWO_PI;
    if (a > PT2_PI) a = a - PT2_TWO_PI; else if (a <= -PT2_PI) a = a + PT2_TWO_PI;
    return a;
}
static int bin_of(double th) {
    double b = floor((th + PT2_PI) / PT2_TWO_PI * NBIN);
    if (b >= NBIN) b = NBIN - 1; else if (b < 0) b = 0;
    return (int)b;
}
static double min4(double a, double b, double c, double d) {
    double m = a; if (b < m) m = b; if (c < m) m = c; if (d < m) m = d; return m;
}
static double max4(double a, double b, double c, double d) {
    double m = a; if (b > m) m = b; if (c > m) m = c; if (d > m) m = d; return m;
}
static double max3(double a, double b, double c) {
    double m = a; if (b > m) m = b; if (c > m) m = c; return m;
}
static double dmin(double a, double b) { return a < b ? a : b; }
static double dmax(double a, double b) { return a > b ? a : b; }

static int span(double ax, double ay, double x0, double y0, double x1, double y1,
                double *c, double *lo, double *hi) {
    if (ax >= x0 && ax <= x1 && ay >= y0 && ay <= y1) return 0;
    double cc = bearing((x0 + x1) * 0.5 - ax, (y0 + y1) * 0.5 - ay);
    double r1 = wrap(bearing(x0 - ax, y0 - ay) - cc);
    double r2 = wrap(bearing(x1 - ax, y0 - ay) - cc);
    double r3 = wrap(bearing(x0 - ax, y1 - ay) - cc);
    double r4 = wrap(bearing(x1 - ax, y1 - ay) - cc);
    *c = cc; *lo = min4(r1, r2, r3, r4); *hi = max4(r1, r2, r3, r4);
    return 1;
}

static double box_near(double ax, double ay, double x0, double y0, double x1, double y1) {
    double dx = max3(x0 - ax, 0, ax - x1);
    double dy = max3(y0 - ay, 0, ay - y1);
    return sqrt(dx * dx + dy * dy);
}
static double box_far(double ax, double ay, double x0, double y0, double x1, double y1) {
    double dx = dmax(fabs(x0 - ax), fabs(x1 - ax));
    double dy = dmax(fabs(y0 - ay), fabs(y1 - ay));
    return sqrt(dx * dx + dy * dy);
}

static int make_wedge(double ax, double ay, double mx, double my, int kind, double shots, int pill, Wedge *w) {
    double x0 = mx * 256, y0 = my * 256;
    double x1 = x0 + 255, y1 = y0 + 255;
    double c, lo_o, hi_o;
    if (!span(ax, ay, x0 - EDGE_IN, y0 - EDGE_IN, x1 + EDGE_IN, y1 + EDGE_IN, &c, &lo_o, &hi_o)) return 0;
    double ci, lo_i, hi_i;
    int has_i = span(ax, ay, x0 + EDGE_IN, y0 + EDGE_IN, x1 - EDGE_IN, y1 - EDGE_IN, &ci, &lo_i, &hi_i);
    w->sq = my * 256 + mx; w->mx = mx; w->my = my; w->kind = kind; w->shots = shots; w->pill = pill;
    w->c = c; w->lo_o = lo_o; w->hi_o = hi_o;
    w->near = box_near(ax, ay, x0, y0, x1, y1); w->far = box_far(ax, ay, x0, y0, x1, y1);
    if (has_i) { w->lo_i = wrap(ci + lo_i - c); w->hi_i = wrap(ci + hi_i - c); }
    else { w->lo_i = 1; w->hi_i = -1; }
    return 1;
}

static int wedge_lt(void *cx, void *pa, void *pb) {
    (void)cx;
    const Wedge *a = (const Wedge *)pa, *b = (const Wedge *)pb;
    if (a->near != b->near) return a->near < b->near;
    return a->sq < b->sq;
}

/* wedge_set(list): the list sorted (nearest first) and the angle bins.
 * ws[1..n] holds the wedges (1-based). */
static WSet *wedge_set__p(Ev *e, Wedge **ws, int n) {
    lsort(e->L, (void **)ws, n, wedge_lt, NULL);
    WSet *s = NEW(e, WSet);
    memset(s, 0, sizeof(*s));
    s->n = n;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {
            for (int b = 0; b < NBIN; b++) {
                s->bin[b] = NEWN(e, Wedge *, s->bin_n[b]);
                s->bin_n[b] = 0;
            }
        }
        for (int i = 1; i <= n; i++) {
            Wedge *w = ws[i];
            double a0 = w->c + w->lo_o, a1 = w->c + w->hi_o;
            double b0 = floor((a0 + PT2_PI) / PT2_TWO_PI * NBIN);
            double b1 = floor((a1 + PT2_PI) / PT2_TWO_PI * NBIN);
            for (double b = b0; b <= b1; b++) {
                int bb = (int)luamod(b, NBIN);
                if (pass == 0) s->bin_n[bb]++;
                else s->bin[bb][s->bin_n[bb]++] = w;
            }
        }
    }
    return s;
}
static WSet *wedge_set(Ev *e, Wedge **ws, int n) { PB(P_wedge_set); WSet * r_ = wedge_set__p(e, ws, n); PE(); return r_; }

/* offsets(reach): square offsets by near distance, kept by floor(reach)
 * (the first reach of a key wins, as the Lua's OFFS). */
typedef struct { double dx, dy, d; } Off;
static int off_lt(void *cx, void *pa, void *pb) {
    (void)cx;
    const Off *a = (const Off *)pa, *b = (const Off *)pb;
    if (a->d != b->d) return a->d < b->d;
    if (a->dy != b->dy) return a->dy < b->dy;
    return a->dx < b->dx;
}
static Offs *offsets__p(Ev *e, double reach) {
    Pt2Ctx *c = e->c;
    double key = floor(reach);
    for (int i = 0; i < c->n_offs; i++) if (c->offs[i].key == key) return &c->offs[i];
    if (c->n_offs >= c->cap_offs) {
        int nc = c->cap_offs ? c->cap_offs * 2 : 8;
        Offs *no = (Offs *)realloc(c->offs, sizeof(Offs) * (size_t)nc);
        if (!no) luaL_error(e->L, "gh_pt2_v2: out of memory");
        c->offs = no; c->cap_offs = nc;
    }
    double R = ceil(reach / 256) + 1;
    int side = (int)(2 * R + 1);
    Off *tmp = (Off *)malloc(sizeof(Off) * (size_t)side * (size_t)side);
    void **pt = (void **)malloc(sizeof(void *) * ((size_t)side * (size_t)side + 1));
    if (!tmp || !pt) { free(tmp); free(pt); luaL_error(e->L, "gh_pt2_v2: out of memory"); }
    int n = 0;
    for (double dy = -R; dy <= R; dy++) {
        for (double dx = -R; dx <= R; dx++) {
            if (dx != 0 || dy != 0) {
                double nx = dmax(0, fabs(dx) * 256 - 128);
                double ny = dmax(0, fabs(dy) * 256 - 128);
                double d = sqrt(nx * nx + ny * ny);
                if (d <= reach) { tmp[n].dx = dx; tmp[n].dy = dy; tmp[n].d = d; n++; pt[n] = &tmp[n - 1]; }
            }
        }
    }
    lsort(e->L, pt, n, off_lt, NULL);
    Offs *o = &c->offs[c->n_offs];
    o->key = key; o->n = n;
    o->o = (double *)malloc(sizeof(double) * 2 * (size_t)(n > 0 ? n : 1));
    if (!o->o) { free(tmp); free(pt); luaL_error(e->L, "gh_pt2_v2: out of memory"); }
    for (int i = 0; i < n; i++) { Off *f = (Off *)pt[i + 1]; o->o[2 * i] = f->dx; o->o[2 * i + 1] = f->dy; }
    c->n_offs++;
    free(tmp); free(pt);
    return o;
}
static Offs *offsets(Ev *e, double reach) { PB(P_offsets); Offs * r_ = offsets__p(e, reach); PE(); return r_; }

/* sq_read: what square (mx, my) holds, read once per job. */
static SqV *sq_read__p(Ev *e, double mx, double my) {
    double key = my * 256 + mx;
    int isnew;
    HVal *hv = hm_put(e->L, &e->job->sqm, dbits(key), 0, &isnew);
    if (!isnew && !(e->dl_skip & 8)) { if (e->pcc_run) pcc_mark(e, mx, my, PR_T | PR_P); return (SqV *)hv->p; }
    hv->p = NULL;
    SqV *v = JNEW(e, SqV);
    v->kind = K_NONE; v->shots = 0; v->pill = 0;
    if (in_map(e, mx, my)) {
        int p = pill_on(e, mx, my);
        if (p) {
            if (is_ally(e, p)) { v->kind = K_ALLY; v->shots = cover_of_pill(e, p); v->pill = p; }
            else { v->kind = K_HOST; v->shots = 0; v->pill = p; }
        } else {
            double tt = ttype(e, mx, my);
            if (tt == e->T_BUILDING) { v->kind = K_WALL; v->shots = e->e_wall_shots; }
            else if (tt == e->T_HALFBUILD) { v->kind = K_HALF; v->shots = e->e_half_wall_shots; }
            else if (tt == e->T_BOAT) { v->kind = K_BOAT; v->shots = e->e_boat_shots; }
            else if (tt == e->T_FOREST && !e->forest_transparent) { v->kind = K_FOREST; v->shots = 1; }
        }
    }
    /* the slot may have moved while the callbacks ran (a new pill does
     * not touch sqm, but keep to the rule: look it up again) */
    hv = hm_find(&e->job->sqm, dbits(key), 0);
    hv->p = v;
    e->sq_reads += 1;
    return v;
}
static SqV *sq_read(Ev *e, double mx, double my) { PB(P_sq_read); SqV * r_ = sq_read__p(e, mx, my); PE(); return r_; }

/* The centre wedges of hostile pill X (ctx.cw: once per evaluate). */
static WSet *centre_wedges__p(Ev *e, int X) {
    int isnew;
    HVal *hv = hm_put(e->L, &e->cwm, (uint64_t)X, 0, &isnew);
    if (!isnew) { if (e->pcc_run) pcc_ref(e, PO_CWM, (uint64_t)pcc_slot_k(e), (uint64_t)X); return (WSet *)hv->p; }
    hv->p = NULL;
    Pill *P = PI(e, X);
    PObj *po_ = e->pcc_run ? pcc_push(e, PO_CWM, (uint64_t)pcc_slot_k(e), (uint64_t)X) : NULL;
    if (po_) { po_->x = (int)P->mx; po_->y = (int)P->my; }
    double reach = e->pill_range + e->range_margin;
    Offs *o = offsets(e, reach);
    Wedge **ws = NEWN(e, Wedge *, o->n + 1);
    int n = 0;
    double sx = P->mx * 256 + 128, sy = P->my * 256 + 128;
    double xmx = P->mx, xmy = P->my;
    double *fmx = NEWN(e, double, o->n), *fmy = NEWN(e, double, o->n);
    SqV **fv = NEWN(e, SqV *, o->n);
    int nf = 0;
    for (int i = 0; i < o->n; i++) {
        double mx = xmx + o->o[2 * i], my = xmy + o->o[2 * i + 1];
        SqV *v = sq_read(e, mx, my);
        if (v->kind != K_NONE) { fmx[nf] = mx; fmy[nf] = my; fv[nf] = v; nf++; }
    }
    for (int i = 0; i < nf; i++) {
        Wedge *w = NEW(e, Wedge);
        if (make_wedge(sx, sy, fmx[i], fmy[i], fv[i]->kind, fv[i]->shots, fv[i]->pill, w)) ws[++n] = w;
    }
    WSet *set = wedge_set(e, ws, n);
    set->X = X;
    pcc_pop(e, po_);
    hv = hm_find(&e->cwm, (uint64_t)X, 0);
    hv->p = set;
    return set;
}
static WSet *centre_wedges(Ev *e, int X) { PB(P_centre_wedges); WSet * r_ = centre_wedges__p(e, X); PE(); return r_; }

/* The aim wedges of start pill A: one set per aim point. */
static WSet *aim_wedges__p(Ev *e, int A) {
    Pill *P = PI(e, A);
    double reach = e->ts_slast + 400;
    Offs *o = offsets(e, reach);
    double *fmx = NEWN(e, double, o->n), *fmy = NEWN(e, double, o->n);
    SqV **fv = NEWN(e, SqV *, o->n);
    int nf = 0;
    double amx = P->mx, amy = P->my;
    /* PT2_V2_DOLL: its reads go to its own part (PO_AWS), a child of the
     * A level, so doll_sync can say which standoff points' cant tests a
     * changed square can reach */
    PObj *po_ = e->doll && e->pcc_run ? pcc_push(e, PO_AWS, (uint64_t)pcc_slot_k(e), 0) : NULL;
    if (po_) { po_->x = (int)P->mx; po_->y = (int)P->my; }
    for (int i = 0; i < o->n; i++) {
        double mx = amx + o->o[2 * i], my = amy + o->o[2 * i + 1];
        SqV *v = sq_read(e, mx, my);
        int k = v->kind;
        if (k == K_WALL || k == K_HALF || k == K_ALLY || k == K_HOST || (e->ts_boats && k == K_BOAT)) {
            fmx[nf] = mx; fmy[nf] = my; fv[nf] = v; nf++;
        }
    }
    pcc_pop(e, po_);
    WSet *sets = NEWN(e, WSet, e->naims);
    for (int ai = 0; ai < e->naims; ai++) {
        double ax = PI(e, A)->mx * 256 + s_aims9[ai][0], ay = PI(e, A)->my * 256 + s_aims9[ai][1];
        Wedge **ws = NEWN(e, Wedge *, nf + 1);
        int n = 0;
        for (int i = 0; i < nf; i++) {
            Wedge *w = NEW(e, Wedge);
            if (make_wedge(ax, ay, fmx[i], fmy[i], fv[i]->kind, fv[i]->shots, fv[i]->pill, w)) ws[++n] = w;
        }
        WSet *s = wedge_set(e, ws, n);
        sets[ai] = *s;
        sets[ai].ax = ax; sets[ai].ay = ay;
    }
    return sets;
}
static WSet *aim_wedges(Ev *e, int A) { PB(P_aim_wedges); WSet * r_ = aim_wedges__p(e, A); PE(); return r_; }

static int wedge_state(const Wedge *w, double th, double dmn, double dmx) {
    double rel = wrap(th - w->c);
    if (rel < w->lo_o || rel > w->hi_o) return 0;
    if (w->near > dmx + SLACK || w->far < dmn - SLACK) return 0;
    dmn = dmn + SLACK; dmx = dmx - SLACK;
    if (rel >= w->lo_i && rel <= w->hi_i && w->near >= dmn && w->far <= dmx) return 2;
    return 1;
}

/* CANT(A) at (px, py). */
static int cant__p(Ev *e, WSet *sets, double px, double py) {
    double own = floor(py / 256) * 256 + floor(px / 256);
    for (int ai = 0; ai < e->naims; ai++) {
        WSet *set = &sets[ai];
        double dx = px - set->ax, dy = py - set->ay;
        double d = sqrt(dx * dx + dy * dy);
        double th = bearing(dx, dy);
        double dmx = d - e->ts_s1, dmn = d - e->ts_slast;
        int blocked = 0;
        if (dmx > SLACK) {
            int b = bin_of(th);
            for (int i = 0; i < set->bin_n[b]; i++) {
                Wedge *w = set->bin[b][i];
                if (w->sq != own && wedge_state(w, th, dmn, dmx) == 2) { blocked = 1; break; }
            }
        }
        if (!blocked) return 0;
    }
    return 1;
}
static int cant(Ev *e, WSet *sets, double px, double py) { PB(P_cant); int r_ = cant__p(e, sets, px, py); PE(); return r_; }

/* predict: what X's shell meets at (px, py), from X's centre wedges. */
typedef struct { int sure; int link; int used; double cover, front; int reach; } Pred;
static void predict__p(Ev *e, WSet *set, double px, double py, Pred *out) {
    Pill *X = PI(e, set->X);
    double sx = X->mx * 256 + 128, sy = X->my * 256 + 128;
    double dx = px - sx, dy = py - sy;
    double d = sqrt(dx * dx + dy * dy);
    double th = bearing(dx, dy);
    out->sure = 1; out->link = 0; out->used = 0; out->cover = 0; out->front = 0; out->reach = 0;
    double hit_at = d - e->ps_hit;
    if (e->ps_slast < hit_at - e->ps_step - SLACK) { out->reach = 1; hit_at = e->ps_slast; }
    else if (e->ps_slast < hit_at + e->ps_step + SLACK) out->sure = 0;
    double dmax_in = hit_at;
    double dmax_out = hit_at + e->ps_step;
    /* PT2_V2_DOLL_WEDGE_NARROW: the query, on the point part that reads
     * the set (a wedge that wedge_state gives 0 here is not used) */
    if (e->pcc_run) {
        PObj *t = pcc_tgt(e);
        if (t && t->kind == PO_POINT) { t->pq_th = th; t->pq_dmn = e->ps_s1; t->pq_dmx = dmax_out; t->pq = 1; }
    }
    int b = bin_of(th);
    int nb = set->bin_n[b];
    Wedge **ins = NEWN(e, Wedge *, nb), **maybe = NEWN(e, Wedge *, nb);
    int nin = 0, nmb = 0;
    for (int i = 0; i < nb; i++) {
        Wedge *w = set->bin[b][i];
        int s = wedge_state(w, th, e->ps_s1, dmax_out);
        if (s != 0) {
            if (s == 2 && wedge_state(w, th, e->ps_s1, dmax_in) == 2) ins[nin++] = w;
            else maybe[nmb++] = w;
        }
    }
    Wedge *link = NULL;
    for (int i = 0; i < nin; i++) {
        Wedge *w = ins[i];
        if (w->kind == K_HOST && (!link || w->near < link->near)) link = w;
    }
    for (int i = 0; i < nmb; i++) {
        Wedge *w = maybe[i];
        if (w->kind == K_HOST) {
            if (!link || w->near <= link->far) out->sure = 0;
        } else {
            out->sure = 0;
        }
    }
    double cover = 0, front = 0;
    int infront = 0;
    for (int i = 0; i < nin; i++) {
        Wedge *w = ins[i];
        if (w->kind != K_HOST) {
            cover = cover + w->shots;
            if (link) {
                if (w->far < link->near) {
                    front = front + w->shots;
                    if (!e->link_clear_front) infront = 1;
                } else if (w->near <= link->far) out->sure = 0;
            } else {
                front = front + w->shots;
            }
        }
    }
    if (link && e->link_clear_front && link_cut(e, front)) infront = 1;
    out->cover = cover; out->front = front;
    if (link) { out->link = link->pill; out->used = !infront; }
}
static void predict(Ev *e, WSet *set, double px, double py, Pred *out) { PB(P_predict); predict__p(e, set, px, py, out); PE(); }

static double ar_bytes(const Arena *a);
/* PT2_V2_DOLL: the arena a stored point or plan of this evaluate goes in:
 * its goal pill slot's, else par */
#define DL_SPAR_CHUNK ((size_t)64 * 1024)
static Arena *dl_arena(Ev *e, int *si) {
    Job *j = e->job;
    *si = -1;
    if (!e->doll || !e->pcc_on || !j->pcc || e->pcc_slot < 0 || e->pcc_slot >= PCC_MAXSLOT) return &j->par;
    if (!j->spar) {
        j->spar = (Arena *)calloc(PCC_MAXSLOT, sizeof(Arena));
        if (!j->spar) return &j->par;
    }
    Arena *a = &j->spar[e->pcc_slot];
    a->csz = e->c && e->c->dl_spar_kb > 0 ? (size_t)e->c->dl_spar_kb * 1024 : DL_SPAR_CHUNK;
    *si = e->pcc_slot;
    return a;
}
static double dl_par_bytes(const Job *j) {
    double n = ar_bytes(&j->par);
    if (j->spar) for (int s = 0; s < PCC_MAXSLOT; s++) n += ar_bytes(&j->spar[s]);
    return n;
}
static void dl_spar_free_all(Job *j) {
    if (!j->spar) return;
    for (int s = 0; s < PCC_MAXSLOT; s++) { j->sp_freed += ar_bytes(&j->spar[s]); ar_free(&j->spar[s]); }
}

/* ── PT2_V2_DOLL_EVENT_LOG (log only) ─────────────────────────────────
 * Each doll store lookup (ray, filter answer, ring point, plan) writes a
 * 48-byte record: a hit, or the why of a miss (made again after a drop
 * and the change that dropped it, a cold job and why it was new, a new
 * key and the key field that changed, first use). doll_sync writes the
 * changes it saw and the A levels (rings) they hit; a new job writes a
 * reset record. The keys here are this log's own (pill squares, not the
 * job's pill numbers), so they hold over a new job. It changes no
 * result: the store, the parts and the work units are as with no log. */
enum { DLV_CHG = 1, DLV_PILL, DLV_SYNC, DLV_RESET, DLV_RING, DLV_RAY = 10, DLV_FLT, DLV_PT, DLV_PL };
enum { DLR_HIT = 0, DLR_HITRUN, DLR_DROP, DLR_NEWKEY, DLR_COLD, DLR_FIRST, DLR_TANK, DLR_GONE };
/* drop codes (code), for DLR_DROP and DLV_RING */
enum { DC_NONE = 0, DC_TERR, DC_FOREST, DC_BASE, DC_PILLSQ, DC_PILLREACH, DC_PILLBOX, DC_MARGIN, DC_BOX,
       DC_CENTRE, DC_SLOTPILL, DC_FRING, DC_FSLOT, DC_FREACH, DC_WDROP, DC_MAXB, DC_DROPPLANS, DC_SQ };
enum { DF_CHILD = 1, DF_SLOT = 2, DF_NOTKEPT = 4, DF_STALE = 8 };
#pragma pack(push, 1)
typedef struct {
    uint32_t tick, ev;
    float    us, ov, nv;
    uint32_t bytes;
    uint16_t asq, xsq, osq, deg10, csq, ckind;
    uint8_t  p, src, lvl, res, code, flags, depth, field;
    uint32_t run;
} DlRec;
#pragma pack(pop)
typedef char dl_rec_size_ok[(sizeof(DlRec) == 48) ? 1 : -1];
typedef struct { uint8_t st, code, flags, field; uint16_t csq, ckind; float ov, nv, us; uint32_t tick; } DlSeen;
enum { DS_LIVE = 1, DS_DROP, DS_COLD };
#define DLE_NCSV 160
typedef struct { int n, pad; double v[DLE_NCSV]; } DlCsv;
typedef struct DlEv {
    FILE    *f;
    unsigned char *buf; size_t nb;
    HMap     seen[2], loose[2], rk[2], csv;
    Arena    pool;
    lua_State *L;
    uint32_t nev;
    double   nrec, bytes;
    const void *wlast[2];   /* the last run inputs (DlCsv) by source: the why of a wsig drop */
    /* BrainTest doll layers (debug only): a copy of each record since the
     * last dl_viz_take; f is NULL when only the layers asked for records */
    DlRec   *vz;
    uint32_t vzn, vzcap;
    double   vz_lost;
} DlEv;

static void dle_flush(DlEv *d) {
    if (d->f && d->nb) { fwrite(d->buf, 1, d->nb, d->f); d->bytes += (double)d->nb; fflush(d->f); }
    d->nb = 0;
}
static void dle_put(DlEv *d, const DlRec *r) {
    if (!d) return;
    if (d->vz) {
        if (d->vzn < d->vzcap) d->vz[d->vzn++] = *r;
        else d->vz_lost += 1;
    }
    if (!d->f) return;
    if (d->nb + sizeof(DlRec) > (1u << 20)) dle_flush(d);
    memcpy(d->buf + d->nb, r, sizeof(DlRec));
    d->nb += sizeof(DlRec);
    d->nrec += 1;
}
static void dle_close(DlEv *d) {
    if (!d) return;
    dle_flush(d);
    if (d->f) fclose(d->f);
    free(d->buf);
    free(d->vz);
    for (int s = 0; s < 2; s++) { hm_free(&d->seen[s]); hm_free(&d->loose[s]); hm_free(&d->rk[s]); }
    hm_free(&d->csv);
    ar_free(&d->pool);
    free(d);
}

static const char *s_dle_csv_name[] = {
    "A", "finish", "co", "lazy", "chains", "max_chain", "link_covers", "link_clear_front",
    "link_cut_min_shots", "orth_only", "aim_nudge", "nudge_step_wu", "nudge_max_steps",
    "pill_range", "range_margin", "blocker_min_dist", "num_pill_blockers", "pill_drop_shots",
    "wall_shots", "build_max", "build_cost", "bar_single", "bar_chain", "bar_other",
    "aim_nb_on", "min_lane_brad", "naims", "aim9", "wall_memo", "wall_memo_max", "wkey",
    "T_BUILDING", "T_HALFBUILD", "T_BOAT", "T_FOREST", "e_wall_shots", "e_half_wall_shots",
    "e_boat_shots", "forest_transparent", "sh_speed", "sh_add", "sh_life", "sh_hit_r",
    "pill_len", "ts_boats", "no_builder", "cr_on", "cr_max", "cr_stuck", "bs_on", "ba_tab",
    "n_map", "n_stay", "n_std", "n_bld", "nb_n", "st_n", "ts_life",
    "ts_s1", "ts_slast", "ts_step", "ts_hit", "ps_s1", "ps_slast", "ps_step", "ps_hit",
    "has_env_speed", "env_speed", "keep_all", "has_band", "radius", "approach_offset", NULL
};
#define DLE_NV ((int)(sizeof(s_dle_csv_name) / sizeof(s_dle_csv_name[0])) - 1)
/* a pill's square by the job's pill number (no PI: no pill gen change) */
static uint32_t dle_sq_of(Ev *e, int k) {
    if (!e->job || k < 1 || k > e->job->npills || !e->job->pills[k]) return 0xFFFF;
    const Pill *p = e->job->pills[k];
    if (!(p->mx >= 0 && p->mx <= 255 && p->my >= 0 && p->my <= 255)) return 0xFFFF;
    return (uint32_t)((int)p->my * 256 + (int)p->mx);
}
/* pc_csig(e, 0)'s inputs in its order, with the goal pill as its square
 * and the chain skip set by its pills' squares (the job's pill numbers
 * change with a new job). Fields: 0.. the list above, 100 + i std_ok,
 * 130 nb, 140 st_r, 200 the chain skip set. */
static void dle_csv(Ev *e, DlCsv *o) {
    lua_State *L = e->L;
    const double v[] = {
        (double)dle_sq_of(e, (int)e->A), e->finish, e->co, e->lazy, e->chains, e->max_chain, e->link_covers, e->link_clear_front,
        e->link_cut_min_shots, e->orth_only, e->aim_nudge, e->nudge_step_wu, e->nudge_max_steps,
        e->pill_range, e->range_margin, e->blocker_min_dist, e->num_pill_blockers, e->pill_drop_shots,
        e->wall_shots, e->build_max, e->build_cost, e->bar_single, e->bar_chain, e->bar_other,
        e->aim_nb_on, e->min_lane_brad, e->naims, e->aim9, e->wall_memo, e->wall_memo_max, e->wkey,
        e->T_BUILDING, e->T_HALFBUILD, e->T_BOAT, e->T_FOREST, e->e_wall_shots, e->e_half_wall_shots,
        e->e_boat_shots, e->forest_transparent, e->sh_speed, e->sh_add, e->sh_life, e->sh_hit_r,
        e->pill_len, e->ts_boats, e->no_builder, e->cr_on, e->cr_max, e->cr_stuck, e->bs_on, e->ba_tab,
        e->n_map, e->n_stay, e->n_std, e->n_bld, e->nb_n, e->st_n, e->ts_life,
        e->ts_s1, e->ts_slast, e->ts_step, e->ts_hit, e->ps_s1, e->ps_slast, e->ps_step, e->ps_hit,
        e->has_env_speed, e->env_speed, e->keep_all, e->has_band, e->radius, e->approach_offset
    };
    typedef char dle_nv_ok[(sizeof(v) / sizeof(v[0]) == (size_t)DLE_NV) ? 1 : -1];
    int n = 0;
    for (size_t i = 0; i < sizeof(v) / sizeof(v[0]) && n < DLE_NCSV; i++) o->v[n++] = v[i];
    for (int i = 0; i < PT2_TT_N && n < DLE_NCSV; i++) o->v[n++] = e->std_ok[i];
    for (int i = 0; i < e->nb_n && n < DLE_NCSV; i++) o->v[n++] = e->nb[i];
    for (int i = 0; i < 4 * e->st_n && n < DLE_NCSV; i++) o->v[n++] = e->st_r[i];
    uint64_t sk = 0;
    if (lua_istable(L, S_CHAIN_SKIP)) {
        lua_pushnil(L);
        while (lua_next(L, S_CHAIN_SKIP)) {
            if (lua_toboolean(L, -1) && lua_istable(L, -2)) {
                lua_getfield(L, -2, "mx");
                lua_getfield(L, -3, "my");
                if (lua_isnumber(L, -2) && lua_isnumber(L, -1))
                    sk += pt_mix((uint64_t)(lua_tonumber(L, -1) * 256 + lua_tonumber(L, -2)) * 2654435761ull + 17);
                lua_pop(L, 2);
            }
            lua_pop(L, 1);
        }
    }
    if (n < DLE_NCSV) o->v[n++] = (double)(sk >> 11);
    o->n = n;
}
static int dle_field_of(const Ev *e, int i) {
    if (i < DLE_NV) return i;
    i -= DLE_NV;
    if (i < PT2_TT_N) return 100 + i;
    i -= PT2_TT_N;
    if (i < e->nb_n) return 130;
    i -= e->nb_n;
    if (i < 4 * e->st_n) return 140;
    return 200;
}
static uint64_t dle_csv_hash(const DlCsv *c) {
    uint64_t h = 0x84222325CBF29CE4ull ^ (uint64_t)c->n;
    for (int i = 0; i < c->n; i++) h = pt_mix(h ^ dbits(c->v[i])) + 0x9E3779B97F4A7C15ull;
    return h;
}
static uint64_t dle_k(uint64_t h, double v) { return pt_mix(h ^ dbits(v)) + 0x632BE59BD9B4E019ull; }

static DlEv *dle_of(Ev *e) { return (e && e->c && e->dle_on) ? (DlEv *)e->c->dle : NULL; }
static void dle_rec0(Ev *e, DlRec *r, int lvl) {
    memset(r, 0, sizeof(*r));
    r->tick = (uint32_t)e->dle_tick; r->ev = e->dle_ev; r->p = (uint8_t)e->dle_p; r->src = (uint8_t)e->dle_src;
    r->lvl = (uint8_t)lvl; r->asq = (uint16_t)e->dle_asq; r->xsq = 0xFFFF; r->osq = 0xFFFF; r->deg10 = 0xFFFF;
    r->csq = 0xFFFF; r->depth = (uint8_t)e->pcc_n; r->run = e->job ? (uint32_t)e->job->drun : 0;
}
static DlSeen *dle_seen(DlEv *d, int src, int lvl, uint64_t key, int make) {
    HMap *m = &d->seen[src & 1];
    uint64_t a = pt_mix(key + (uint64_t)lvl * 0x9E3779B97F4A7C15ull);
    if (!make) { HVal *v = hm_find(m, a, (uint64_t)lvl); return v ? (DlSeen *)v->p : NULL; }
    int isnew;
    HVal *v = hm_put(d->L, m, a, (uint64_t)lvl, &isnew);
    if (isnew || !v->p) {
        DlSeen *s = (DlSeen *)ar_alloc(d->L, &d->pool, sizeof(DlSeen));
        memset(s, 0, sizeof(*s));
        v->p = s;
    }
    return (DlSeen *)v->p;
}
/* the why of a miss: from what this log saw of the key; else the loose
 * key (the same place, other run inputs): the first field that changed */
static void dle_why(Ev *e, DlEv *d, DlRec *r, uint64_t key, uint64_t loose, const DlCsv *now) {
    DlSeen *s = dle_seen(d, e->dle_src, r->lvl, key, 0);
    if (s && s->st == DS_DROP) {
        r->res = DLR_DROP; r->code = s->code; r->flags |= s->flags; r->field = s->field; r->csq = s->csq;
        r->ckind = s->ckind; r->ov = s->ov; r->nv = s->nv;
        return;
    }
    if (s && s->st == DS_COLD) { r->res = DLR_COLD; r->code = s->code; return; }
    if (s && s->st == DS_LIVE) { r->res = DLR_GONE; return; }
    if (loose) {
        HVal *lv = hm_find(&d->loose[e->dle_src & 1], pt_mix(loose + (uint64_t)r->lvl * 0x51ull), (uint64_t)r->lvl);
        if (lv && lv->p && now) {
            const DlCsv *old = (const DlCsv *)lv->p;
            int n = old->n < now->n ? old->n : now->n;
            for (int i = 0; i < n; i++) {
                if (old->v[i] != now->v[i] && !(old->v[i] != old->v[i] && now->v[i] != now->v[i])) {
                    r->res = DLR_NEWKEY; r->field = (uint8_t)(r->lvl == DLV_PL ? 220 + i : dle_field_of(e, i));
                    r->ov = (float)old->v[i]; r->nv = (float)now->v[i];
                    return;
                }
            }
            if (old->n != now->n) { r->res = DLR_NEWKEY; r->field = 255; r->ov = (float)old->n; r->nv = (float)now->n; return; }
            /* the same inputs: another key part (the plan's record) */
            r->res = DLR_NEWKEY; r->field = 254;
            return;
        }
    }
    r->res = DLR_FIRST;
}
static const DlCsv *dle_csv_ref(DlEv *d, const DlCsv *c) {
    int isnew;
    HVal *v = hm_put(d->L, &d->csv, dle_csv_hash(c), (uint64_t)c->n, &isnew);
    if (isnew || !v->p) {
        DlCsv *n = (DlCsv *)ar_alloc(d->L, &d->pool, sizeof(int) * 2 + sizeof(double) * (size_t)c->n);
        n->n = c->n;
        memcpy(n->v, c->v, sizeof(double) * (size_t)c->n);
        v->p = n;
    }
    return (const DlCsv *)v->p;
}
static void dle_loose_set(Ev *e, DlEv *d, int lvl, uint64_t loose, const DlCsv *c) {
    if (!loose || !c) return;
    int isnew;
    HVal *v = hm_put(d->L, &d->loose[e->dle_src & 1], pt_mix(loose + (uint64_t)lvl * 0x51ull), (uint64_t)lvl, &isnew);
    v->p = (void *)c;
}
/* the key is in the store now; rk: the job's key to this log's key (for doll_sync) */
static void dle_live(Ev *e, DlEv *d, int lvl, uint64_t key, uint64_t rk1, uint64_t rk2, float us) {
    DlSeen *s = dle_seen(d, e->dle_src, lvl, key, 1);
    s->st = DS_LIVE; s->code = 0; s->flags = 0; s->us = us; s->tick = (uint32_t)e->dle_tick;
    int isnew;
    HVal *v = hm_put(d->L, &d->rk[e->dle_src & 1], pt_mix(rk1 + (uint64_t)lvl * 0x9E3779B97F4A7C15ull), rk2, &isnew);
    v->i = (int64_t)key;
}
static uint64_t dle_rk(DlEv *d, int src, int lvl, uint64_t rk1, uint64_t rk2) {
    HVal *v = hm_find(&d->rk[src & 1], pt_mix(rk1 + (uint64_t)lvl * 0x9E3779B97F4A7C15ull), rk2);
    return v ? (uint64_t)v->i : 0;
}
/* the bytes used in an arena's chunks so far */
static double dle_ar_used(const Arena *a) {
    double n = 0;
    for (const Chunk *c = a->head; c; c = c->next) { n += (double)c->used; if (c == a->cur) break; }
    return n;
}
static int64_t dle_t0(DlEv *d) { return d ? pf_clock() : 0; }
static float dle_us(int64_t t0) { return (float)((double)(pf_clock() - t0) * pf_tick_us()); }

/* ── Exact rays ─────────────────────────────────────────────────────── */
static Ray *base_ray__p(Ev *e, int X, double px, double py) {
    double k = (py + 4096) * 131072 + (px + 4096);
    HVal *hv = (e->dl_skip & 2) ? NULL : hm_find(&e->job->rays, (uint64_t)X, dbits(k));
    DlEv *dle = dle_of(e);
    uint64_t dlk = dle ? dle_k(dle_k(0x7261790000000001ull, (double)dle_sq_of(e, X)), k) : 0;
    if (hv) {
        PObj *ro = e->pcc_run ? pcc_ref(e, PO_RAY, (uint64_t)X, dbits(k)) : NULL;
        /* PT2_V2_DOLL: a ray kept from an earlier group run counts as a
         * cast once per group run, as a new job per run casts it */
        if (e->doll && ro && ro->drun != e->job->drun) {
            ro->drun = e->job->drun;
            e->casts += 1; e->dl_ray_old += 1;
            if (dle) {
                DlRec r; dle_rec0(e, &r, DLV_RAY);
                r.xsq = (uint16_t)dle_sq_of(e, X);
                r.osq = (uint16_t)((int)floor(py / 256) * 256 + (int)floor(px / 256));
                DlSeen *s = dle_seen(dle, e->dle_src, DLV_RAY, dlk, 0);
                r.res = DLR_HIT; r.us = s ? s->us : 0;
                dle_put(dle, &r);
            }
        } else e->ray_reuse += 1;
        dm_hit(e->L, e->job, DMK_RAY, (uint64_t)X, dbits(k));
        return (Ray *)hv->p;
    }
    DlRec dlr;
    int64_t dlt0 = 0;
    if (dle) {
        dle_rec0(e, &dlr, DLV_RAY);
        dlr.xsq = (uint16_t)dle_sq_of(e, X);
        dlr.osq = (uint16_t)((int)floor(py / 256) * 256 + (int)floor(px / 256));
        dle_why(e, dle, &dlr, dlk, 0, NULL);
        dlt0 = pf_clock();
    }
    Pill *P = PI(e, X);
    double sx = P->mx * 256 + 128, sy = P->my * 256 + 128;
    PObj *po_ = e->pcc_run ? pcc_push(e, PO_RAY, (uint64_t)X, dbits(k)) : NULL;
    if (po_) { po_->x = (int)P->mx; po_->y = (int)P->my; }
    double dmb0 = e->job->ar.ntot;
    int64_t tmt0 = e->tm_net ? pf_clock() : 0;
    /* PT2_TEAM_DOLL_SHADOW check run: the ray is made in the evaluate's
     * arena and not kept (it has no part) */
    Ray *r = cast(e, e->tm_shrun ? &e->ar : &e->job->ar, sx, sy, px, py, e->pill_len, NULL, 1, NULL);
    pcc_pop(e, po_);
    r->X = X;
    if (e->tm_shrun) return r;
    if (e->tm_net) {
        double us = (double)(pf_clock() - tmt0) * pf_tick_us(), cb = 40 + 6.0 * r->n_sq + 12.0 * r->n_block;
        e->c->tst[TST_NET1_N] += 1; e->c->tst[TST_NET1_B] += cb; e->c->tst[TST_NET1_US] += us;
        tm_net_unique(e, 1, pt_mix((uint64_t)dle_sq_of(e, X) * 1315423911ull + (uint64_t)r->n_sq * 7 + (uint64_t)r->n_block),
                      dbits(k) ^ pt_mix(dbits(r->end_x) * 3 + dbits(r->end_y)), cb, us);
    }
    int isnew;
    hv = hm_put(e->L, &e->job->rays, (uint64_t)X, dbits(k), &isnew);
    hv->p = r;
    dm_store(e->L, e->job, DMK_RAY, (uint64_t)X, dbits(k), e->job->ar.ntot - dmb0);
    /* PT2_V2_DOLL: a kept part's answer this run counted it already */
    if (!(e->doll && po_ && po_->drun == e->job->drun)) e->casts += 1;
    if (e->doll) { e->dl_ray_cast += 1; if (po_) po_->drun = e->job->drun; }
    if (dle) {
        dlr.us = dle_us(dlt0);
        dle_put(dle, &dlr);
        dle_live(e, dle, DLV_RAY, dlk, (uint64_t)X, dbits(k), dlr.us);
    }
    return r;
}
static Ray *base_ray(Ev *e, int X, double px, double py) { PB(P_base_ray); Ray * r_ = base_ray__p(e, X, px, py); PE(); return r_; }

static Ray *ray_view__p(Ev *e, Ray *b, const Extra *extra) {
    Ray *v = NEW(e, Ray);
    memset(v, 0, sizeof(*v));
    v->X = b->X; v->angle = b->angle; v->tank = b->tank; v->t = b->t; v->link = b->link; v->link_t = b->link_t;
    v->sq = b->sq; v->sq_t = b->sq_t; v->n_sq = b->n_sq; v->end_x = b->end_x; v->end_y = b->end_y;
    v->cover = b->cover; v->front = b->front; v->blk = b->blk; v->n_block = b->n_block;
    v->src = b; v->own_blk = 0;
    if (extra && extra->n > 0) {
        int any = 0;
        const int64_t *sql = b->sq;
        for (int k = 0; k < b->n_sq; k++) if (extra_find(extra, sql[k]) >= 0) { any = 1; break; }
        if (any) {
            Blk **blk = NEWN(e, Blk *, b->n_block + b->n_sq);
            int n = 0, bi = 0;
            double cover = 0;
            for (int k = 0; k < b->n_sq; k++) {
                int64_t s = sql[k]; double t = b->sq_t[k];
                while (bi < b->n_block && b->blk[bi]->t <= t) {
                    Blk *be = b->blk[bi];
                    if (be->kind == BK_ALLY_PILL || !(be->sq == s && extra_find(extra, s) >= 0)) {
                        blk[n++] = be; cover = cover + be->shots;
                    }
                    bi++;
                }
                int xi = extra_find(extra, s);
                if (xi >= 0) {
                    Blk *nb = NEW(e, Blk);
                    memset(nb, 0, sizeof(*nb));
                    nb->sq = s; nb->shots = extra->shots[xi]; nb->kind = BK_PLANNED; nb->t = t; nb->pill = 0;
                    blk[n++] = nb; cover = cover + extra->shots[xi];
                }
            }
            while (bi < b->n_block) {
                Blk *be = b->blk[bi];
                blk[n++] = be; cover = cover + be->shots;
                bi++;
            }
            double front = 0;
            if (!b->link) front = cover;
            if (b->link) {
                front = 0;
                for (int i = 0; i < n; i++) {
                    Blk *be = blk[i];
                    if (be->t < b->link_t || (be->t == b->link_t && be->kind == BK_ALLY_PILL)) front = front + be->shots;
                }
            }
            v->blk = blk; v->n_block = n; v->cover = cover; v->front = front; v->own_blk = 1;
        }
    }
    int cut = 0;
    if (v->link) {
        for (int i = 0; i < v->n_block; i++) if (v->blk[i]->t < v->link_t) { cut = 1; break; }
    }
    v->cut_blk = cut;
    v->cut_front = v->link != 0 && v->front > 0;
    v->cut = cut;
    return v;
}
static Ray *ray_view(Ev *e, Ray *b, const Extra *extra) { PB(P_ray_view); Ray * r_ = ray_view__p(e, b, extra); PE(); return r_; }

/* ── One tank point ─────────────────────────────────────────────────── */
static int A_in_range__p(Ev *e, double px, double py) {
    double pr = e->pill_range + e->range_margin;
    PList *h = e->hostile;
    for (int i = 0; i < h->n; i++) {
        if (h->v[i] == e->A) {
            Pill *P = PI(e, e->A);
            double cx = P->mx * 256 + 128, cy = P->my * 256 + 128;
            double dx = cx - px, dy = cy - py;
            return dx * dx + dy * dy <= pr * pr;
        }
    }
    return 0;
}
static int A_in_range(Ev *e, double px, double py) { PB(P_A_in_range); int r_ = A_in_range__p(e, px, py); PE(); return r_; }

static PList *pills_in_range__p(Ev *e, double px, double py) {
    double pr = e->pill_range + e->range_margin;
    double pr2 = pr * pr;
    PList *T = plist_new(e, 8);
    for (int i = 0; i < e->hostile->n; i++) {
        int p = e->hostile->v[i];
        Pill *P = PI(e, p);
        double cx = P->mx * 256 + 128, cy = P->my * 256 + 128;
        double dx = cx - px, dy = cy - py;
        if (dx * dx + dy * dy <= pr2) plist_push(e, T, p);
    }
    return T;
}
static PList *pills_in_range(Ev *e, double px, double py) { PB(P_pills_in_range); PList * r_ = pills_in_range__p(e, px, py); PE(); return r_; }

/* aim_wide's known clear shots. A shot from (px, py) at gun angle ang
 * that reached A (TS_OK) with the planned blockers x, in this step, with
 * no tanks tested: the origin bits, A, the set (pointer and size) and the
 * step are the key. A note with another key starts a new list; the list
 * keeps the first PT2_AWM_N angles. pilltake_v2.lua's aw_note is the same. */
static void aw_note(Ev *e, double px, double py, double ang, double tmx, double tmy, const Extra *x) {
    if (e->ts_nt > 0) return;
#if PT2_AIMW_CHECK
    if (e->aw_quiet) return;
#endif
    uint64_t kx = pt2w_bits(px), ky = pt2w_bits(py);
    int xn = x ? x->n : -1;
    if (!(e->awm_on && e->awm_ox == kx && e->awm_oy == ky && e->awm_tmx == tmx && e->awm_tmy == tmy
          && e->awm_x == x && e->awm_xn == xn && e->awm_gen == e->c->gen)) {
        e->awm_on = 1; e->awm_ox = kx; e->awm_oy = ky; e->awm_tmx = tmx; e->awm_tmy = tmy;
        e->awm_x = x; e->awm_xn = xn; e->awm_gen = e->c->gen; e->awm_n = 0;
    }
    if (e->awm_n < PT2_AWM_N) e->awm_a[e->awm_n++] = ang;
}

/* (b - c) in brad, in [-128, 128). */
static double aw_diff(double b, double c) { return luamod(b - c + 128, 256) - 128; }

/* Is a known clear shot (same key) past gun angle f on this side (side
 * -1 or 1) of the clear centre shot c, and less than 64 brad from c?
 * Blockers are whole squares and the shells are checked every 32 wu, so
 * no blocker stops a shell between two shells that reach A: every shot
 * from c out to that shot, f and the samples before f too, reaches A. */
static int aw_hit_test(const Ev *e, double px, double py, double tmx, double tmy, const Extra *x,
                       double c, double f, double side);
static int aw_hit(Ev *e, double px, double py, double tmx, double tmy, const Extra *x,
                  double c, double f, double side) {
    if (e->ts_nt > 0 || !e->awm_on) return 0;
    /* PT2_V2_CACHE: a part made for the store walks each shot (its box);
     * log only: count the answers the memo would have given */
    if (e->rb_on) { if (e->pc_lost && aw_hit_test(e, px, py, tmx, tmy, x, c, f, side)) e->pc_lost_aw += 1; return 0; }
    if (e->pc_nomemo) return 0;
    return aw_hit_test(e, px, py, tmx, tmy, x, c, f, side);
}
static int aw_hit_test(const Ev *e, double px, double py, double tmx, double tmy, const Extra *x,
                       double c, double f, double side) {
    if (!(e->awm_ox == pt2w_bits(px) && e->awm_oy == pt2w_bits(py) && e->awm_tmx == tmx && e->awm_tmy == tmy
          && e->awm_x == x && e->awm_xn == (x ? x->n : -1) && e->awm_gen == e->c->gen)) return 0;
    double df = side * aw_diff(f, c);
    if (!(df > 0)) return 0;
    for (int i = 0; i < e->awm_n; i++) {
        double d = side * aw_diff(e->awm_a[i], c);
        if (d > df && d < 64) return 1;
    }
    return 0;
}

#if PT2_AIMW_CHECK
static struct {
    int      started;
    uint64_t calls, off, centre_fail, sides, short_hits[2], far_ok, far_fail, old_walks, new_walks, bad;
} s_ac;
#define AC(x) (x)
#else
#define AC(x) ((void)0)
#endif

/* pilltake_v2 aim_wide (C.BLOCKER_MIN_LANE_BRAD): the shell at the fire
 * aim of aim ai and at aim_lane.wide_enough's samples each side (step
 * 1/16 brad, n = ceil(mlb / step) of them) must all reach A, as
 * attack.lua's shield lane check asks.
 * Each side tests the far sample (n steps out) first: when it reaches A,
 * so does every sample between it and the centre (whole square blockers,
 * as aw_hit), and the side is wide enough. A known clear shot past the
 * far sample (aw_hit) gives the same with no walk. Only when the far
 * sample is stopped are the inner samples walked, in the old order, for
 * how far the side reaches. n_shot counts the shots the old one-by-one
 * test takes (the slicer's work), the same in every case. */
static int aim_wide__p(Ev *e, double px, double py, int ai, const Extra *extra) {
    double mlb = e->min_lane_brad;
    if (!(mlb > 0)) return 1;
    Pill *A = PI(e, e->A);
    double dx = A->mx * 256 + s_fire9[ai - 1][0] - px, dy = A->my * 256 + s_fire9[ai - 1][1] - py;
    double a0 = luamod(atan2(dx, -dy) * 256 / PT2_TWO_PI, 256);
    const double step = 1.0 / 16.0;
    e->n_shot += 1;
    double ac = luamod(a0, 256);
    if (tank_shot_walk_again(e, px, py, ac, A->mx, A->my, extra) != TS_OK) return 0;
    double c = f32(ac);
    aw_note(e, px, py, c, A->mx, A->my, extra);
    double n = ceil(mlb / step - 1e-9);
    double reach[2];
    for (int s = 0; s < 2; s++) {
        double side = s ? 1 : -1, r = 0, cnt = 0;
        if (n >= 1) {
            double fa = luamod(a0 + side * n * step, 256);
            if (aw_hit(e, px, py, A->mx, A->my, extra, c, f32(fa), side)) {
                r = n * step; cnt = n;
                PC(C_aw_short, 1); PC(C_aw_saved, n);
                AC(s_ac.short_hits[s]++);
            } else if (AC(s_ac.new_walks++), tank_shot_walk_angle(e, px, py, fa, A->mx, A->my, extra, NULL) == TS_OK) {
                aw_note(e, px, py, e->ts_last_angle, A->mx, A->my, extra);
                r = n * step; cnt = n;
                PC(C_aw_saved, n - 1);
                AC(s_ac.far_ok++);
            } else {
                AC(s_ac.far_fail++);
                cnt = n;
                for (double k = 1; k < n; k++) {
                    AC(s_ac.new_walks++);
                    if (tank_shot_walk_angle(e, px, py, luamod(a0 + side * k * step, 256), A->mx, A->my, extra, NULL)
                        != TS_OK) { cnt = k; break; }
                    aw_note(e, px, py, e->ts_last_angle, A->mx, A->my, extra);
                    r = k * step;
                }
                /* the old test: cnt walks; this one: the far one and cnt - 1 (or n - 1) inner ones */
                PC(C_aw_saved, cnt - (1 + (cnt < n ? cnt : n - 1)));
            }
        }
        e->n_shot += cnt;
        reach[s] = r;
    }
    return reach[0] >= mlb - 1e-9 && reach[1] >= mlb - 1e-9;
}

#if PT2_AIMW_CHECK
/* The check build only: aim_wide as it was, every sample in turn. */
static int aim_wide_old(Ev *e, double px, double py, int ai, const Extra *extra) {
    double mlb = e->min_lane_brad;
    if (!(mlb > 0)) return 1;
    Pill *A = PI(e, e->A);
    double dx = A->mx * 256 + s_fire9[ai - 1][0] - px, dy = A->my * 256 + s_fire9[ai - 1][1] - py;
    double a0 = luamod(atan2(dx, -dy) * 256 / PT2_TWO_PI, 256);
    const double step = 1.0 / 16.0;
    e->n_shot += 1;
    if (tank_shot_walk_again(e, px, py, luamod(a0, 256), A->mx, A->my, extra) != TS_OK) return 0;
    double n = ceil(mlb / step - 1e-9);
    double reach[2];
    for (int s = 0; s < 2; s++) {
        double side = s ? 1 : -1, r = 0;
        for (double k = 1; k <= n; k++) {
            e->n_shot += 1;
            if (tank_shot_walk_angle(e, px, py, luamod(a0 + side * k * step, 256), A->mx, A->my, extra, NULL)
                != TS_OK) break;
            r = k * step;
        }
        reach[s] = r;
    }
    return reach[0] >= mlb - 1e-9 && reach[1] >= mlb - 1e-9;
}

static void ac_report(void) {
    if (!s_ac.started) return;
    fprintf(stderr, "PT2_AIMW_CHECK calls=%llu off=%llu centre_fail=%llu sides=%llu short_left=%llu short_right=%llu"
            " far_ok=%llu far_fail=%llu old_side_walks=%llu new_side_walks=%llu mismatches=%llu\n",
            (unsigned long long)s_ac.calls, (unsigned long long)s_ac.off, (unsigned long long)s_ac.centre_fail,
            (unsigned long long)s_ac.sides, (unsigned long long)s_ac.short_hits[0],
            (unsigned long long)s_ac.short_hits[1], (unsigned long long)s_ac.far_ok,
            (unsigned long long)s_ac.far_fail, (unsigned long long)s_ac.old_walks,
            (unsigned long long)s_ac.new_walks, (unsigned long long)s_ac.bad);
    fflush(stderr);
}

/* The new aim_wide, then the old one beside it: the old one's walks
 * leave no trace on the counts, the reuse key or the known clear shots,
 * so the game goes on as in a normal build. */
static int aim_wide(Ev *e, double px, double py, int ai, const Extra *extra) {
    if (!s_ac.started) { s_ac.started = 1; atexit(ac_report); }
    double ns0 = e->n_shot;
    PB(P_aim_wide); int r_ = aim_wide__p(e, px, py, ai, extra); PE();
    double ns1 = e->n_shot;
    double h0 = e->tt_hits, m0 = e->tt_miss_n, u0 = e->unc_n;
    uint64_t ws0 = e->walk_serial; Pt2wKey k0 = e->tsm_key; int ok0 = e->tsm_ok, why0 = e->tsm_why;
    double tt0 = e->tsm_tt, la0 = e->ts_last_angle;
    e->aw_quiet = 1;
    int r2 = aim_wide_old(e, px, py, ai, extra);
    e->aw_quiet = 0;
    double ns2 = e->n_shot;
    e->tt_hits = h0; e->tt_miss_n = m0; e->unc_n = u0;
    e->walk_serial = ws0; e->tsm_key = k0; e->tsm_ok = ok0; e->tsm_why = why0; e->tsm_tt = tt0; e->ts_last_angle = la0;
    e->n_shot = ns1;
    s_ac.calls++;
    if (!(e->min_lane_brad > 0)) s_ac.off++;
    else if (ns2 - ns1 == 1) s_ac.centre_fail++;
    else { s_ac.sides += 2; s_ac.old_walks += (uint64_t)(ns2 - ns1 - 1); }
    if (r_ != r2 || ns1 - ns0 != ns2 - ns1) {
        s_ac.bad++;
        if (s_ac.bad <= 20) {
            Pill *A = PI(e, e->A);
            fprintf(stderr, "PT2_AIMW_CHECK MISMATCH p=(%.17g,%.17g) ai=%d A=(%g,%g) extra_n=%d new=%d/%g old=%d/%g\n",
                    px, py, ai, A->mx, A->my, extra ? extra->n : -1, r_, ns1 - ns0, r2, ns2 - ns1);
        }
    }
    if ((s_ac.calls & 262143) == 0) ac_report();
    return r_;
}
#else
static int aim_wide(Ev *e, double px, double py, int ai, const Extra *extra) { PB(P_aim_wide); int r_ = aim_wide__p(e, px, py, ai, extra); PE(); return r_; }
#endif

static int nudge_aim__p(Ev *e, double px, double py, const Extra *extra, const int *shorts, int nshorts,
                     double *onx, double *ony, double *onw, int *oai, Lane **oln) {
    Pill *A = PI(e, e->A);
    double acx = A->mx * 256 + 128, acy = A->my * 256 + 128;
    double dx = acx - px, dy = acy - py;
    double d = sqrt(dx * dx + dy * dy);
    if (d < 1) return 0;
    int live[PT2_MAXAIMS];
    int nlive = nshorts;
    for (int i = 0; i < nshorts; i++) live[i] = shorts[i];
    double tx = A->mx * 256, ty = A->my * 256;
    for (double step = 1; step <= e->nudge_max_steps; step++) {
        double nw = step * e->nudge_step_wu;
        double frac = nw / d;
        double nx = floor(px + dx * frac + 0.5), ny = floor(py + dy * frac + 0.5);
        double mx = floor(nx / 256), my = floor(ny / 256);
        if (in_map(e, mx, my) && stay_in(e, mx, my) && standable(e, mx, my)) {
            set_om(e, mx, my);
            int n = 0;
            for (int i = 0; i < nlive; i++) {
                int ai = live[i];
                Lane *ln = NULL;
                A = PI(e, e->A);
                int why = tank_shot(e, nx, ny, tx + s_aims9[ai - 1][0], ty + s_aims9[ai - 1][1], A->mx, A->my,
                                    extra, &ln);
                e->n_shot += 1;
                if (why == TS_OK) aw_note(e, nx, ny, e->ts_last_angle, PI(e, e->A)->mx, PI(e, e->A)->my, extra);
                if (why == TS_OK && !aim_wide(e, nx, ny, ai, extra)) why = TS_NARROW;
                if (why == TS_OK) { *onx = nx; *ony = ny; *onw = nw; *oai = ai; *oln = ln; return 1; }
                if (why == TS_SHORT) live[n++] = ai;
            }
            nlive = n;
            if (n == 0) return 0;
        }
    }
    return 0;
}
static int nudge_aim(Ev *e, double px, double py, const Extra *extra, const int *shorts, int nshorts, double *onx, double *ony, double *onw, int *oai, Lane **oln) { PB(P_nudge_aim); int r_ = nudge_aim__p(e, px, py, extra, shorts, nshorts, onx, ony, onw, oai, oln); PE(); return r_; }

static Rec *rec_new(Ev *e) {
    Rec *r = NEW(e, Rec);
    memset(r, 0, sizeof(*r));
    return r;
}

/* ri[X]: the 1-based place of X in T, or 0. */
static int ri_of(const Rec *r, int X) {
    for (int i = 0; i < r->T->n; i++) if (r->T->v[i] == X) return i + 1;
    return 0;
}

static Rec *eval_point__p(Ev *e, double px, double py, Extra *extra, int aim_fixed, int nudge, int exact,
                       int lazy, int *why, int *why_arg) {
    *why = W_NONE; *why_arg = 0;
    int hasA = A_in_range(e, px, py);
    if (!hasA) { *why = W_A_OUT; return NULL; }
    set_om(e, floor(px / 256), floor(py / 256));
    int aim_idx = 0;
    Lane *lane = NULL;
    int a1 = 1, a2 = e->naims;
    if (aim_fixed) { a1 = aim_fixed; a2 = aim_fixed; }
    int why_out = TS_SHORT;
    int shorts[PT2_MAXAIMS]; int nshorts = 0;
    for (int ai = a1; ai <= a2; ai++) {
        Pill *A = PI(e, e->A);
        Lane *ln = NULL;
        int w = tank_shot(e, px, py, A->mx * 256 + s_aims9[ai - 1][0], A->my * 256 + s_aims9[ai - 1][1],
                          A->mx, A->my, extra, &ln);
        e->n_shot += 1;
        if (t_pf && w == TS_TANK) t_pt_tank = 1;
        if (w == TS_OK) aw_note(e, px, py, e->ts_last_angle, PI(e, e->A)->mx, PI(e, e->A)->my, extra);
        if (w == TS_OK && !aim_wide(e, px, py, ai, extra)) w = TS_NARROW;
        if (w == TS_OK) { aim_idx = ai; lane = ln; break; }
        why_out = w;
        if (w == TS_SHORT) shorts[nshorts++] = ai;
    }
    double nudge_wu = 0;
    if (!aim_idx && nudge && nshorts > 0 && e->aim_nudge && !aim_fixed) {
        double nx, ny, nw; int nai; Lane *nln;
        if (nudge_aim(e, px, py, extra, shorts, nshorts, &nx, &ny, &nw, &nai, &nln)) {
            if (A_in_range(e, nx, ny)) {
                px = nx; py = ny; nudge_wu = nw; aim_idx = nai; lane = nln;
                e->nudged += 1;
            }
            set_om(e, floor(px / 256), floor(py / 256));
        }
    }
    if (t_pf) t_pt_aim = pf_clock();
    if (!aim_idx) { *why = W_OUTGOING; *why_arg = why_out; return NULL; }
    PList *T = pills_in_range(e, px, py);
    int A = e->A;
    if (lazy) {
        double bar = e->finish ? 0 : e->bar_single;
        if (e->co) {
            Pred pr;
            predict(e, centre_wedges(e, A), px, py, &pr);
            int Y = pr.link;
            if (pr.sure && !(Y && pr.used && Y != A && !chain_skip(e, Y))) {
                e->must_cut += 1;
                PC(C_pt_must_cut, 1);
                Rec *s = rec_new(e);
                s->flags = RF_LAZY;
                s->px = px; s->py = py; s->nudge_wu = nudge_wu; s->T = T; s->aim_idx = aim_idx;
                s->chain = plist_new(e, 1); plist_push(e, s->chain, A); s->kills = 1;
                s->a_bar = bar;
                return s;
            }
        }
        Ray *vA = ray_view(e, base_ray(e, A, px, py), extra);
        if (e->link_clear_front) vA->cut = vA->link != 0 && link_cut(e, vA->front);
        int nxt = (e->chains && e->max_chain >= 2 && !vA->cut) ? vA->link : 0;
        if (!nxt || nxt == A || chain_skip(e, nxt)) {
            e->lazy_n += 1;
            PC(C_pt_lazy_n, 1);
            Rec *s = rec_new(e);
            s->flags = RF_LAZY | RF_ANEED;
            s->px = px; s->py = py; s->nudge_wu = nudge_wu; s->T = T; s->aim_idx = aim_idx;
            s->chain = plist_new(e, 1); plist_push(e, s->chain, A); s->kills = 1;
            s->a_need = bar - vA->cover;
            return s;
        }
    }
    RayList *rays = NEW(e, RayList);
    memset(rays, 0, sizeof(*rays));
    rays->n = T->n;
    rays->v = NEWN(e, Ray *, T->n);
    for (int i = 0; i < T->n; i++) {
        int X = T->v[i];
        Ray *v;
        if (exact) {
            Pill *P = PI(e, X);
            double sx = P->mx * 256 + 128, sy = P->my * 256 + 128;
            Ray *r = cast(e, e->arp, sx, sy, px, py, e->pill_len, extra, 1, NULL);
            r->X = X;
            e->casts_confirm += 1;
            v = ray_view(e, r, NULL);
        } else {
            v = ray_view(e, base_ray(e, X, px, py), extra);
        }
        if (e->link_clear_front) v->cut = v->link != 0 && link_cut(e, v->front);
        rays->v[i] = v;
    }
    Rec *out = rec_new(e);
    out->T = T; out->rays = rays;
    PList *chain = plist_new(e, 4);
    plist_push(e, chain, A);
    int chain_mode = 0;
    if (e->chains) {
        int cur = A;
        while (chain->n < e->max_chain) {
            int i = ri_of(out, cur);
            Ray *r = i ? rays->v[i - 1] : NULL;
            int nxt = (r && !r->cut) ? r->link : 0;
            if (!nxt || in_chain(chain, nxt) || chain_skip(e, nxt)) break;
            plist_push(e, chain, nxt);
            chain_mode = 1;
            cur = nxt;
        }
    }
    int covered_all = 1;
    IList *unc = NEW(e, IList);
    memset(unc, 0, sizeof(*unc));
    unc->v = NEWN(e, int, T->n);
    double need_A = 0, have_A = 0;
    int ally_cover = 0;
    for (int i = 0; i < T->n; i++) {
        int X = T->v[i];
        Ray *r = rays->v[i];
        double bar;
        int ci = in_chain(chain, X);
        if (X == A && e->finish) bar = 0;
        else if (X == A && !chain_mode) bar = e->bar_single;
        else if (ci) bar = e->bar_chain;
        else bar = e->bar_other;
        r->bar = bar;
        r->has_bar = 1;
        r->link_cover = e->link_covers && ci && !r->cut && r->link != 0 && ci < chain->n
                        && r->link == chain->v[ci];
        int ok;
        if (ci) ok = r->link_cover || r->cover >= bar;
        else ok = !r->tank || r->cover >= bar;
        r->ok = ok;
        if (X == A) { need_A = bar; have_A = r->cover; }
        if (!ok) { covered_all = 0; unc->v[unc->n++] = i + 1; }
        if (ok && (r->tank || ci)) {
            for (int k = 0; k < r->n_block; k++) if (r->blk[k]->kind == BK_ALLY_PILL) ally_cover = 1;
        }
    }
    int last = chain->v[chain->n - 1];
    int li = ri_of(out, last);
    double depth = li ? rays->v[li - 1]->cover : 0;
    out->px = px; out->py = py; out->nudge_wu = nudge_wu;
    out->chain = chain; out->chain_mode = chain_mode; out->aim_idx = aim_idx; out->lane = lane;
    Aims *ca = NEW(e, Aims); memset(ca, 0, sizeof(*ca));
    ca->n = 1; ca->v[0] = aim_idx;
    Lanes *ls = NEW(e, Lanes); memset(ls, 0, sizeof(*ls));
    ls->n = 1; ls->ai[0] = aim_idx; ls->ln[0] = lane;
    out->clear = ca; out->lanes = ls;
    out->aims_done = aim_fixed ? aim_fixed : aim_idx;
    if (extra) { out->extra_in = extra; out->flags |= RF_EXTRA_IN; }
    out->covered = covered_all; out->uncovered = unc;
    out->safe = covered_all; out->max_ok = 1;
    out->kills = chain_mode ? chain->n : 1;
    out->ally_cover = ally_cover; out->need = need_A; out->have = have_A; out->depth = depth;
    out->finish = e->finish;
    return out;
}
static Rec *eval_point(Ev *e, double px, double py, Extra *extra, int aim_fixed, int nudge, int exact, int lazy, int *why, int *why_arg) { PB(P_eval_point); Rec * r_ = eval_point__p(e, px, py, extra, aim_fixed, nudge, exact, lazy, why, why_arg); PE(); return r_; }

static Aims *aims_copy(Ev *e, const Aims *a);
static Lanes *lanes_copy(Ev *e, const Lanes *a);

/* Every clear aim of a record (clear_aims_of). */
static Aims *clear_aims_of__p(Ev *e, Rec *rec) {
    if (rec->aims_done < e->naims) {
        if (rec->alsh) { rec->clear = aims_copy(e, rec->clear); rec->lanes = lanes_copy(e, rec->lanes); rec->alsh = 0; }
        set_om(e, floor(rec->px / 256), floor(rec->py / 256));
        for (int ai = (int)rec->aims_done + 1; ai <= e->naims; ai++) {
            Pill *A = PI(e, e->A);
            Lane *ln = NULL;
            int w = tank_shot(e, rec->px, rec->py, A->mx * 256 + s_aims9[ai - 1][0],
                              A->my * 256 + s_aims9[ai - 1][1], A->mx, A->my,
                              (rec->flags & RF_EXTRA_IN) ? rec->extra_in : NULL, &ln);
            e->n_shot += 1;
            if (w == TS_OK)
                aw_note(e, rec->px, rec->py, e->ts_last_angle, PI(e, e->A)->mx, PI(e, e->A)->my,
                        (rec->flags & RF_EXTRA_IN) ? rec->extra_in : NULL);
            if (w == TS_OK && !aim_wide(e, rec->px, rec->py, ai, (rec->flags & RF_EXTRA_IN) ? rec->extra_in : NULL))
                w = TS_NARROW;
            if (w == TS_OK) {
                rec->clear->v[rec->clear->n++] = ai;
                rec->lanes->ai[rec->lanes->n] = ai; rec->lanes->ln[rec->lanes->n] = ln; rec->lanes->n++;
            }
        }
        rec->aims_done = e->naims;
    }
    return rec->clear;
}
static Aims *clear_aims_of(Ev *e, Rec *rec) { PB(P_clear_aims_of); Aims * r_ = clear_aims_of__p(e, rec); PE(); return r_; }

/* sq % 256 and floor(sq / 256), as the Lua takes them */
static double sq_mx(int64_t sq) { return luamod((double)sq, 256); }
static double sq_my(int64_t sq) { return floor((double)sq / 256); }

/* ── Wall search ────────────────────────────────────────────────────── */
/* The square's own facts (ctx.sqf, the job's table): read once per job.
 * The Lua cache table (inp._v2_cache.sqf) gets each new fact too, so a
 * Lua run on the same job (job_done's extra_cover) reads it there. */
static int sqf_get__p(Ev *e, int64_t sq, double mx, double my) {
    lua_State *L = e->L;
    HVal *hv = (e->dl_skip & 8) ? NULL : hm_find(&e->job->sqf, (uint64_t)sq, 0);
    if (hv) { if (e->pcc_run) pcc_mark(e, mx, my, PR_T | PR_P); return (int)hv->i; }
    int f = SF_NIL;
    int lt = !(e->dl_skip & 8) && lua_istable(L, S_SQF);
    if (lt) {
        lua_pushnumber(L, (double)sq);
        lua_rawget(L, S_SQF);
        if (lua_type(L, -1) == LUA_TSTRING) {
            const char *v = lua_tostring(L, -1);
            if (!strcmp(v, "area")) f = SF_AREA;
            else if (!strcmp(v, "pill")) f = SF_PILL;
            else if (!strcmp(v, "wall")) f = SF_WALL;
            else f = SF_NOBUILD;
        } else if (lua_toboolean(L, -1)) f = SF_TRUE;
        lua_pop(L, 1);
    }
    if (f != SF_NIL && e->pcc_run) pcc_mark(e, mx, my, PR_T | PR_P);
    if (f == SF_NIL) {
        pc_mark(e, mx, my, PCM_SQF);
        if (!in_map(e, mx, my) || !stay_in(e, mx, my)) f = SF_AREA;
        else if (pill_on(e, mx, my)) f = SF_PILL;
        else {
            double tt = ttype(e, mx, my);
            if (tt == e->T_BUILDING || tt == e->T_HALFBUILD) f = SF_WALL;
            else if (!buildable(e, mx, my)) f = SF_NOBUILD;
            else f = SF_TRUE;
        }
        if (lt) {
            lua_pushnumber(L, (double)sq);
            if (f == SF_TRUE) lua_pushboolean(L, 1); else lua_pushstring(L, s_sf_name[f]);
            lua_rawset(L, S_SQF);
        }
    }
    int isnew;
    hv = hm_put(L, &e->job->sqf, (uint64_t)sq, 0, &isnew);
    hv->i = f;
    return f;
}
static int sqf_get(Ev *e, int64_t sq, double mx, double my) { PB(P_sqf_get); int r_ = sqf_get__p(e, sq, mx, my); PE(); return r_; }

static int lane_has(const Lane *l, int64_t s) {
    if (!l) return 0;
    for (int i = 0; i < l->n; i++) if (l->v[i] == s) return 1;
    return 0;
}

static int list_has(const int64_t *v, int n, int64_t s) {
    for (int i = 0; i < n; i++) if (v[i] == s) return 1;
    return 0;
}

/* ── inp.c_reach: lgm_reach in C ─────────────────────────────────────
 * The live inp.lgm_reach (pilltake_v2_old.lua world_inp) is
 *   |mx - omx| + |my - omy| <= 1, or else
 *   cpf.lgm_travel_ticks_map(omx, omy, mx, my, 0, 0, max, stuck) ~= -1
 * and world_inp puts { fn = that function, max, stuck, cpf, wrap } in
 * inp.c_reach. cr_setup turns the C copy on only while all of these hold:
 * inp.lgm_reach is still c_reach.fn (a capture or a bench replay puts its
 * own function there and keeps the callback), cpf.lgm_travel_ticks_map is
 * still the real wrapper (c_reach.wrap), and the global
 * cpf_lgm_travel_ticks_map is still braincore's walk. The C then runs the
 * same walk (brainPathfinderLgmTravelTicksMap) on the same pathfinder, with
 * no Lua call between, so each answer is the callback's answer. It is
 * checked again at each step. */
static void cr_setup(Ev *e) {
    lua_State *L = e->L;
    int t0 = lua_gettop(L);
    e->cr_on = 0;
    e->cr_pf = NULL;
    lua_getfield(L, S_INP, "c_reach");
    if (lua_istable(L, -1)) {
        int t = lua_gettop(L);
        lua_getfield(L, t, "fn");                       /* t + 1 */
        lua_getfield(L, t, "max");                      /* t + 2 */
        lua_getfield(L, t, "stuck");                    /* t + 3 */
        lua_getfield(L, t, "wrap");                     /* t + 4 */
        lua_getfield(L, t, "cpf");                      /* t + 5 */
        int ok = lua_rawequal(L, t + 1, S_LGM_REACH) && lua_isfunction(L, t + 1)
            && lua_type(L, t + 2) == LUA_TNUMBER && lua_type(L, t + 3) == LUA_TNUMBER
            && lua_isfunction(L, t + 4) && lua_istable(L, t + 5);
        if (ok) {
            lua_getfield(L, t + 5, "lgm_travel_ticks_map");
            ok = lua_rawequal(L, -1, t + 4);
            lua_pop(L, 1);
        }
        if (ok) {
            double mx = lua_tonumber(L, t + 2), st = lua_tonumber(L, t + 3);
            ok = mx == floor(mx) && st == floor(st) && fabs(mx) < 1e9 && fabs(st) < 1e9;
            if (ok) { e->cr_max = (int)mx; e->cr_stuck = (int)st; }
        }
        if (ok) {
            lua_getglobal(L, "cpf_lgm_travel_ticks_map");
            e->cr_pf = brainCoreLgmWalkPathfinder(L, -1);
            lua_pop(L, 1);
            e->cr_on = e->cr_pf != NULL;
        }
    }
    lua_settop(L, t0);
}

/* the C copy of the callback: 1 with *rc set, or 0 = ask the callback
 * (a square the Lua would not pass to the walk as a map square) */
static int cr_reach__p(Ev *e, double omx, double omy, double mx, double my, int *rc) {
    if (!(omx >= 0 && omx <= 255 && omy >= 0 && omy <= 255 && mx >= 0 && mx <= 255
          && my >= 0 && my <= 255 && omx == floor(omx) && omy == floor(omy)
          && mx == floor(mx) && my == floor(my))) return 0;
    PC(C_reach_c, 1);
    if (fabs(mx - omx) + fabs(my - omy) <= 1) { *rc = 1; return 1; }
    *rc = brainPathfinderLgmTravelTicksMap(e->cr_pf, (unsigned char)omx, (unsigned char)omy, (unsigned char)mx, (unsigned char)my,
                                           0, 0, e->cr_max, e->cr_stuck) != -1;
    return 1;
}
static int cr_reach(Ev *e, double omx, double omy, double mx, double my, int *rc) { PB(P_lgm_reach_c); int r_ = cr_reach__p(e, omx, omy, mx, my, rc); PE(); return r_; }

/* slot_ok: may a planned blocker go on square k (0-based) of ray r? */
static int slot_ok__p(Ev *e, Rec *rec, Ray *r, int k, const Lane *lane, const int64_t *forbid, int nf) {
    lua_State *L = e->L;
    int64_t sq = r->sq[k];
    double mx = sq_mx(sq), my = sq_my(sq);
    int X = r->X;
    if (lane_has(lane, sq)) return 0;
    if (list_has(forbid, nf, sq)) return 0;
    if (r->link && r->sq_t[k] <= r->link_t) return 0;
    if (e->orth_only && X == e->A) {
        Pill *P = PI(e, X);
        if (fabs(mx - P->mx) + fabs(my - P->my) != 1) return 0;
    }
    int f = sqf_get(e, sq, mx, my);
    if (f == SF_AREA) return 0;
    double cx = mx * 256 + 128, cy = my * 256 + 128;
    double dxp = cx - rec->px, dyp = cy - rec->py;
    double bd = e->blocker_min_dist * 256;
    if (dxp * dxp + dyp * dyp < bd * bd) return 0;
    Pill *P = PI(e, X);
    double sx = P->mx * 256 + 128, sy = P->my * 256 + 128;
    double d1 = (cx - sx) * (cx - sx) + (cy - sy) * (cy - sy);
    double d2 = (rec->px - sx) * (rec->px - sx) + (rec->py - sy) * (rec->py - sy);
    if (d1 >= d2) return 0;
    if (f != SF_TRUE) return 0;
    int om = (rec->flags & RF_OMXY) != 0;
    double rk = ((om ? rec->omx : 0) * 256 + (om ? rec->omy : 0)) * 65536 + (double)sq;
    HVal *hv = hm_find(&e->reach, dbits(rk), 0);
    int rc;
    if (hv) {
        rc = (int)hv->i;
        if (e->pcc_run) { if (om) pcc_box(e, rec->omx, rec->omy, mx, my); else pcc_mark(e, mx, my, PR_W | PR_T); }
    } else {
        /* the builder's walk (brainPathfinderLgmTravelTicksMap) heads
         * straight at the square and slides on walls: it stays in the
         * box of its two ends, +1 */
        if (om) pc_mark_box(e, rec->omx, rec->omy, mx, my);
        else pc_mark(e, mx, my, PCM_WALK);
        if (!(om && e->cr_on && cr_reach(e, rec->omx, rec->omy, mx, my, &rc))) {
            lua_pushvalue(L, S_LGM_REACH);
            if (om) { lua_pushnumber(L, rec->omx); lua_pushnumber(L, rec->omy); }
            else { lua_pushnil(L); lua_pushnil(L); }
            lua_pushnumber(L, mx);
            lua_pushnumber(L, my);
            PLC(P_cb_lgm_reach, L, 4, 1);
            rc = lua_toboolean(L, -1);
            lua_pop(L, 1);
        }
        int isnew;
        hv = hm_put(L, &e->reach, dbits(rk), 0, &isnew);
        hv->i = rc;
        e->reach_calls += 1;
    }
    return rc;
}
static int slot_ok(Ev *e, Rec *rec, Ray *r, int k, const Lane *lane, const int64_t *forbid, int nf) { PB(P_slot_ok); int r_ = slot_ok__p(e, rec, r, k, lane, forbid, nf); PE(); return r_; }

/* trip: the builder's shortest trip from (ox, oy) through n squares. Every
 * order is tried in the Lua's order (the lists for 1 .. 3, then the swap
 * walk of perms); the first strict minimum wins. */
static const int s_perm3[6][3] = { {1,2,3}, {1,3,2}, {2,1,3}, {2,3,1}, {3,1,2}, {3,2,1} };
typedef struct { int n; double ox, oy, mx[WS_MAXK], my[WS_MAXK], best; int border[WS_MAXK]; int a[WS_MAXK + 1]; } TripCx;
static void trip_try(TripCx *t, const int *pm) {
    double x = t->ox, y = t->oy, len = 0;
    for (int i = 0; i < t->n; i++) {
        int q = pm[i] - 1;
        double mx = t->mx[q], my = t->my[q];
        len = len + sqrt((mx - x) * (mx - x) + (my - y) * (my - y));
        x = mx; y = my;
    }
    if (len < t->best) { t->best = len; for (int i = 0; i < t->n; i++) t->border[i] = pm[i]; }
}
static void trip_gen(TripCx *t, int k) {
    if (k > t->n) { trip_try(t, t->a + 1); return; }
    for (int i = k; i <= t->n; i++) {
        int s = t->a[k]; t->a[k] = t->a[i]; t->a[i] = s;
        trip_gen(t, k + 1);
        s = t->a[k]; t->a[k] = t->a[i]; t->a[i] = s;
    }
}
static double trip__p(double ox, double oy, const int64_t *sqs, int n, int *order) {
    TripCx t;
    t.n = n; t.ox = ox; t.oy = oy; t.best = HUGE_VAL;
    for (int i = 0; i < n; i++) { t.mx[i] = sq_mx(sqs[i]); t.my[i] = sq_my(sqs[i]); }
    if (n == 1) { int p[1] = { 1 }; trip_try(&t, p); }
    else if (n == 2) { int p1[2] = { 1, 2 }, p2[2] = { 2, 1 }; trip_try(&t, p1); trip_try(&t, p2); }
    else if (n == 3) { for (int i = 0; i < 6; i++) trip_try(&t, s_perm3[i]); }
    else if (n == 0) { t.best = 0; }
    else { for (int i = 1; i <= n; i++) t.a[i] = i; trip_gen(&t, 1); }
    for (int i = 0; i < n; i++) order[i] = t.border[i];
    return t.best;
}
static double trip(double ox, double oy, const int64_t *sqs, int n, int *order) { PB(P_trip); double r_ = trip__p(ox, oy, sqs, n, order); PE(); return r_; }

/* One uncovered path of the search. */
typedef struct {
    Ray   *r;
    double need;
    UBase *ub;
    int    nc;
    int64_t *cand;
} UPath;

static int ub_on(const UBase *u, int64_t s, double *v) {
    for (int i = 0; i < u->n_on; i++) if (u->on_sq[i] == s) { *v = u->on_v[i]; return 1; }
    return 0;
}

static void sols_push(Ev *e, SolList *l, Sol *s) {
    if (l->n >= l->cap) {
        int nc = l->cap ? l->cap * 2 : 16;
        Sol **nv = NEWN(e, Sol *, nc);
        if (l->n) memcpy(nv, l->v, sizeof(Sol *) * (size_t)l->n);
        l->v = nv; l->cap = nc;
    }
    l->v[l->n++] = s;
}

/* The search state (WS). */
typedef struct {
    Ev *e;
    int nU, nC;
    double P, W, nodes;
    int64_t *C;
    uint32_t *mk;
    double *onv;          /* [j * nC + i]; NAN: not on that path */
    int **pc; int *npc;
    double *rem;
    uint8_t *used;
    int64_t pick[WS_MAXK];
    uint8_t kind[WS_MAXK];
    SolList *sols;
    UPath *U;
    int nch;
} WSE;

static void sol_add(WSE *S, int n, uint32_t m) {
    Sol *so = NEW(S->e, Sol);
    memset(so, 0, sizeof(*so));
    so->n = n;
    for (int i = 0; i < n; i++) { so->sq[i] = S->pick[i]; so->pill[i] = S->kind[i]; }
    so->mask = m;
    sols_push(S->e, S->sols, so);
}

static void ws_enum__p(WSE *S, int pl, int wl, uint32_t m, int depth) {
    S->nodes = S->nodes + 1;
    int nU = S->nU, nC = S->nC;
    int j = -1;
    for (int jj = 0; jj < nU; jj++) if (S->rem[jj] > 0) { j = jj; break; }
    if (j < 0) {
        if (pl == 0 && wl == 0) sol_add(S, depth, m);
        return;
    }
    if (pl + wl == 0) return;
    double P = S->P, W = S->W;
    for (int jj = j; jj < nU; jj++) {
        double need = S->rem[jj];
        if (need > 0) {
            int fr = 0;
            for (int q = 0; q < S->npc[jj]; q++) if (!S->used[S->pc[jj][q]]) fr++;
            int np = fr < pl ? fr : pl;
            int nw = fr - np;
            if (nw > wl) nw = wl;
            if (np * P + nw * W < need) return;
        }
    }
    int *pc = S->pc[j];
    int npc = S->npc[j];
    int outl[256];
    int n_out = 0;
    for (int q = 0; q < npc; q++) {
        int i = pc[q];
        if (S->used[i]) continue;
        S->used[i] = 1;
        outl[n_out++] = i;
        uint32_t m2 = m & S->mk[i];
        if (m2 != 0) {
            int64_t s = S->C[i];
            for (int pass = 1; pass <= 2; pass++) {
                int kind; double shots;
                if (pass == 1 && pl > 0) { kind = 1; shots = P; }
                else if (pass == 2 && wl > 0) { kind = 0; shots = W; }
                else continue;
                S->pick[depth] = s; S->kind[depth] = (uint8_t)kind;
                for (int jj = 0; jj < nU; jj++) {
                    double ev = S->onv[jj * nC + i];
                    if (ev == ev) S->rem[jj] = S->rem[jj] - (shots - ev);
                }
                ws_enum__p(S, kind ? pl - 1 : pl, kind ? wl : wl - 1, m2, depth + 1);
                for (int jj = 0; jj < nU; jj++) {
                    double ev = S->onv[jj * nC + i];
                    if (ev == ev) S->rem[jj] = S->rem[jj] + (shots - ev);
                }
            }
        }
    }
    for (int q = 0; q < n_out; q++) S->used[outl[q]] = 0;
}
static void ws_enum(WSE *S, int pl, int wl, uint32_t m, int depth) { PB(P_ws_enum); ws_enum__p(S, pl, wl, m, depth); PE(); }

static int i64_cmp(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}
static int int_cmp(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return x < y ? -1 : x > y;
}

/* the key of a set: sq * 2 + (pill and 1 or 0), sorted, joined by "," */
static void sol_key(const int64_t *sq, const uint8_t *pill, int n, char *out, size_t sz) {
    int64_t ks[WS_MAXK];
    for (int i = 0; i < n; i++) ks[i] = sq[i] * 2 + (pill[i] ? 1 : 0);
    qsort(ks, (size_t)n, sizeof(int64_t), i64_cmp);
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        char t[32];
        fmt_num(t, sizeof(t), (double)ks[i]);
        size_t tl = strlen(t);
        if (o + tl + 2 >= sz) break;
        if (i > 0) out[o++] = ',';
        memcpy(out + o, t, tl); o += tl;
        out[o] = 0;
    }
}

static uint64_t str_hash(const char *s) {
    uint64_t h = 1469598103934665603ull;
    while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ull; }
    return h;
}

static uint32_t mask_of(Ev *e, int64_t s) {
    HVal *hv = hm_find(&e->wsmask, (uint64_t)s, 0);
    return hv ? (uint32_t)hv->i : 0;
}

/* the slow search (a blocker that adds no cover on a path) */
static void ws_dfs__p(WSE *S, int pl, int wl, uint32_t m) {
    Ev *e = S->e;
    S->nodes = S->nodes + 1;
    int nU = S->nU;
    UPath *U = S->U;
    int j = -1;
    for (int jj = 0; jj < nU; jj++) if (S->rem[jj] > 0) { j = jj; break; }
    if (j < 0) {
        if (pl == 0 && wl == 0) {
            char key[80];
            sol_key(S->pick, S->kind, S->nch, key, sizeof(key));
            uint64_t h = str_hash(key);
            int isnew;
            HVal *hv = hm_put(e->L, &e->wsseen, h, 0, &isnew);
            SolList *bl = isnew ? NULL : (SolList *)hv->p;
            int seen = 0;
            if (bl) for (int i = 0; i < bl->n; i++) if (!strcmp(bl->v[i]->key, key)) { seen = 1; break; }
            if (!seen) {
                if (!bl) {
                    bl = NEW(e, SolList); memset(bl, 0, sizeof(*bl));
                    hv->p = bl;
                }
                sol_add(S, S->nch, m);
                Sol *so = S->sols->v[S->sols->n - 1];
                memcpy(so->key, key, sizeof(key));
                sols_push(e, bl, so);
            }
        }
        return;
    }
    if (pl + wl == 0) return;
    for (int jj = 0; jj < nU; jj++) {
        double need = S->rem[jj];
        if (need > 0) {
            int fr = 0;
            for (int q = 0; q < U[jj].nc; q++)
                if (!list_has(S->pick, S->nch, U[jj].cand[q])) fr++;
            int np = fr < pl ? fr : pl;
            int nw = fr - np < wl ? fr - np : wl;
            if (np * e->pill_drop_shots + nw * e->wall_shots < need) return;
        }
    }
    for (int q = 0; q < U[j].nc; q++) {
        int64_t s = U[j].cand[q];
        uint32_t m2 = m & mask_of(e, s);
        if (m2 == 0 || list_has(S->pick, S->nch, s)) continue;
        for (int pass = 1; pass <= 2; pass++) {
            int kind; double shots;
            if (pass == 1 && pl > 0) { kind = 1; shots = e->pill_drop_shots; }
            else if (pass == 2 && wl > 0) { kind = 0; shots = e->wall_shots; }
            else continue;
            S->pick[S->nch] = s; S->kind[S->nch] = (uint8_t)kind; S->nch++;
            for (int jj = 0; jj < nU; jj++) {
                double ev;
                if (ub_on(U[jj].ub, s, &ev)) S->rem[jj] = S->rem[jj] - (shots - ev);
            }
            ws_dfs__p(S, kind ? pl - 1 : pl, kind ? wl : wl - 1, m2);
            for (int jj = 0; jj < nU; jj++) {
                double ev;
                if (ub_on(U[jj].ub, s, &ev)) S->rem[jj] = S->rem[jj] + (shots - ev);
            }
            S->nch--;
        }
    }
}
static void ws_dfs(WSE *S, int pl, int wl, uint32_t m) { PB(P_ws_dfs); ws_dfs__p(S, pl, wl, m); PE(); }

/* ws_take: the solutions of size k go to each aim still without one */
static uint32_t ws_take__p(Ev *e, WSOut *found, uint32_t active, int nA, SolList *sols, double k) {
    uint32_t got = 0;
    for (int i = 1; i <= nA; i++) {
        uint32_t bi = 1u << (i - 1);
        if (active & bi) {
            AimOut *a = &found->a[i - 1];
            int any = 0;
            for (int q = 0; q < sols->n; q++) {
                if (sols->v[q]->mask & bi) {
                    if (!any) { memset(&a->sols, 0, sizeof(a->sols)); any = 1; }
                    sols_push(e, &a->sols, sols->v[q]);
                }
            }
            if (any) { a->has = 1; a->k = k; got |= bi; }
        }
    }
    return active & ~got;
}
static uint32_t ws_take(Ev *e, WSOut *found, uint32_t active, int nA, SolList *sols, double k) { PB(P_ws_take); uint32_t r_ = ws_take__p(e, found, active, nA, sols, k); PE(); return r_; }

/* The last chain pill's ray (rec.rays[rec.ri[last]]) or NULL. */
static Ray *last_ray(Rec *rec) {
    int last = rec->chain->v[rec->chain->n - 1];
    int i = ri_of(rec, last);
    return i ? rec->rays->v[i - 1] : NULL;
}

/* ex[sq]: the shots of the last non ally-pill block on sq, else 0 */
static double ray_ex(const Ray *r, int64_t sq) {
    double v = 0;
    for (int b = 0; b < r->n_block; b++) {
        const Blk *be = r->blk[b];
        if (be->kind != BK_ALLY_PILL && be->sq == sq) v = be->shots;
    }
    return v;
}

static void ws_keys__p(Ev *e, Sol *so, Rec *rec, UPath *U, int nU, Ray *lr) {
    if (so->keys) return;
    double depth = lr ? lr->cover : 0;
    int two = 0;
    for (int i = 0; i < so->n; i++) {
        double shots = so->pill[i] ? e->pill_drop_shots : e->wall_shots;
        if (lr) {
            int on = 0;
            for (int k = 0; k < lr->n_sq; k++) if (lr->sq[k] == so->sq[i]) { on = 1; break; }
            if (on) depth = depth + shots - ray_ex(lr, so->sq[i]);
        }
        int n = 0;
        double ev;
        for (int j = 0; j < nU; j++) if (ub_on(U[j].ub, so->sq[i], &ev)) n++;
        if (n >= 2) two = 1;
    }
    int om = (rec->flags & RF_OMXY) != 0;
    so->trip = trip(om ? rec->omx : floor(rec->px / 256), om ? rec->omy : floor(rec->py / 256),
                    so->sq, so->n, so->order);
    sol_key(so->sq, so->pill, so->n, so->key, sizeof(so->key));
    so->depth = depth; so->two = two; so->keys = 1;
}
static void ws_keys(Ev *e, Sol *so, Rec *rec, UPath *U, int nU, Ray *lr) { PB(P_ws_keys); ws_keys__p(e, so, rec, U, nU, lr); PE(); }

static WSOut *ws_run__p(Ev *e, Rec *rec, const Aims *aims, UPath *U, int nU) {
    WSOut *out = NEW(e, WSOut);
    memset(out, 0, sizeof(*out));
    int nA = aims->n;
    out->nA = nA;
    double npb = e->num_pill_blockers;
    double P = e->pill_drop_shots, W = e->wall_shots;
    double kcap = e->build_max;
    if ((rec->flags & RF_KMAX) && rec->kmax < kcap) kcap = rec->kmax;
    if (e->dg_kcap_now > 0 && e->dg_kcap_now < kcap) kcap = e->dg_kcap_now;   /* PT2_DG_KCAP */
    if (kcap < 1) return out;
    double bp = dmin(npb, kcap);
    double bw = kcap - bp;
    int slow = P < W;
    for (int j = 0; j < nU; j++) {
        double fr = U[j].nc;
        double np = dmin(fr, bp);
        double nw = dmin(fr - np, bw);
        if (np * P + nw * W < U[j].need) return out;
        for (int q = 0; q < U[j].nc; q++) {
            double ev = 0;
            ub_on(U[j].ub, U[j].cand[q], &ev);
            if (ev >= W) slow = 1;
        }
    }
    uint32_t active = (1u << nA) - 1;
    int any = 0;
    WSE S;
    memset(&S, 0, sizeof(S));
    S.e = e; S.nU = nU; S.P = P; S.W = W; S.U = U;
    S.rem = NEWN(e, double, nU > 0 ? nU : 1);
    if (slow) {
        e->wall_slow += 1;
        for (int j = 0; j < nU; j++) S.rem[j] = U[j].need;
        S.nodes = 0;
        for (double k = 1; k <= kcap; k++) {
            SolList *sols = NEW(e, SolList); memset(sols, 0, sizeof(*sols));
            S.sols = sols;
            hm_clear(&e->wsseen);
            double p = dmin(npb, k);
            S.nch = 0;
            ws_dfs(&S, (int)p, (int)(k - p), active);
            if (sols->n > 0) active = ws_take(e, out, active, nA, sols, k);
            for (int i = 0; i < nA; i++) if (out->a[i].has) any = 1;
            if (any) break;
        }
        e->wall_nodes = e->wall_nodes + S.nodes;
    } else {
        int tot = 0;
        for (int j = 0; j < nU; j++) tot += U[j].nc;
        int64_t *Cs = NEWN(e, int64_t, tot > 0 ? tot : 1);
        int nC = 0;
        for (int j = 0; j < nU; j++)
            for (int q = 0; q < U[j].nc; q++)
                if (!list_has(Cs, nC, U[j].cand[q])) Cs[nC++] = U[j].cand[q];
        qsort(Cs, (size_t)nC, sizeof(int64_t), i64_cmp);
        S.C = Cs; S.nC = nC;
        S.mk = NEWN(e, uint32_t, nC > 0 ? nC : 1);
        for (int i = 0; i < nC; i++) S.mk[i] = mask_of(e, Cs[i]);
        S.onv = NEWN(e, double, nU * nC > 0 ? nU * nC : 1);
        S.pc = NEWN(e, int *, nU > 0 ? nU : 1);
        S.npc = NEWN(e, int, nU > 0 ? nU : 1);
        S.used = NEWN(e, uint8_t, nC > 0 ? nC : 1);
        memset(S.used, 0, (size_t)(nC > 0 ? nC : 1));
        for (int j = 0; j < nU; j++) {
            for (int i = 0; i < nC; i++) {
                double ev;
                S.onv[j * nC + i] = ub_on(U[j].ub, Cs[i], &ev) ? ev : NAN;
            }
            if (U[j].nc > 256) luaL_error(e->L, "gh_pt2_v2: a path has over 256 squares");
            S.pc[j] = NEWN(e, int, U[j].nc > 0 ? U[j].nc : 1);
            S.npc[j] = U[j].nc;
            for (int q = 0; q < U[j].nc; q++) {
                int64_t s = U[j].cand[q];
                int lo = 0, hi = nC - 1, at = 0;
                while (lo <= hi) {
                    int mid = (lo + hi) / 2;
                    if (Cs[mid] == s) { at = mid; break; }
                    if (Cs[mid] < s) lo = mid + 1; else hi = mid - 1;
                }
                S.pc[j][q] = at;
            }
            qsort(S.pc[j], (size_t)U[j].nc, sizeof(int), int_cmp);
            S.rem[j] = U[j].need;
        }
        S.nodes = 0;
        for (double k = 1; k <= kcap; k++) {
            SolList *sols = NEW(e, SolList); memset(sols, 0, sizeof(*sols));
            S.sols = sols;
            double p = dmin(npb, k);
            ws_enum(&S, (int)p, (int)(k - p), active, 0);
            if (sols->n > 0) active = ws_take(e, out, active, nA, sols, k);
            for (int i = 0; i < nA; i++) if (out->a[i].has) any = 1;
            if (any) break;
        }
        e->wall_nodes = e->wall_nodes + S.nodes;
    }
    if (!any) return out;
    Ray *lr = last_ray(rec);
    for (int i = 0; i < nA; i++) {
        AimOut *f = &out->a[i];
        if (!f->has) continue;
        Sol *best = NULL;
        int bi = 0;
        for (int q = 0; q < f->sols.n; q++) {
            Sol *so = f->sols.v[q];
            ws_keys(e, so, rec, U, nU, lr);
            int b;
            if (!best) b = 1;
            else if (so->depth != best->depth) b = so->depth > best->depth;
            else if (so->two != best->two) b = so->two;
            else if (fabs(so->trip - best->trip) > 1e-9) b = so->trip < best->trip;
            else b = strcmp(so->key, best->key) < 0;
            if (b) { best = so; bi = q; }
        }
        f->best = bi;
    }
    return out;
}
static WSOut *ws_run(Ev *e, Rec *rec, const Aims *aims, UPath *U, int nU) { PB(P_ws_run); WSOut * r_ = ws_run__p(e, rec, aims, U, nU); PE(); return r_; }

/* ws_input_key (S4b): every input the search and its pick read. */
static void ws_input_key__p(Ev *e, Rec *rec, const Aims *aims, UPath *U, int nU, SBuf *b) {
    for (int i = 0; i < aims->n; i++) { if (i) sb_str(b, ","); sb_num(b, aims->v[i]); }
    sb_str(b, "|"); sb_num(b, e->num_pill_blockers);
    sb_str(b, "|"); sb_num(b, e->build_max);
    sb_str(b, "|"); sb_num(b, e->pill_drop_shots);
    sb_str(b, "|"); sb_num(b, e->wall_shots);
    sb_str(b, "|"); if (rec->flags & RF_KMAX) sb_num(b, rec->kmax); else sb_str(b, "nil");
    int om = (rec->flags & RF_OMXY) != 0;
    sb_str(b, "|"); sb_num(b, om ? rec->omx : floor(rec->px / 256));
    sb_str(b, "|"); sb_num(b, om ? rec->omy : floor(rec->py / 256));
    for (int j = 0; j < nU; j++) {
        sb_str(b, "|"); sb_num(b, U[j].need);
        for (int q = 0; q < U[j].nc; q++) {
            int64_t s = U[j].cand[q];
            double ev = 0;
            ub_on(U[j].ub, s, &ev);
            sb_str(b, " "); sb_num(b, (double)s); sb_str(b, ":"); sb_num(b, ev);
            sb_str(b, ":"); sb_num(b, (double)mask_of(e, s));
        }
    }
    Ray *lr = last_ray(rec);
    if (lr) {
        sb_str(b, "|L "); sb_num(b, lr->cover);
        for (int k = 0; k < lr->n_sq; k++) {
            int64_t q = lr->sq[k];
            int cs = 0;
            for (int j = 0; j < nU && !cs; j++) cs = list_has(U[j].cand, U[j].nc, q);
            if (cs) {
                sb_str(b, " "); sb_num(b, (double)q); sb_str(b, ":"); sb_num(b, ray_ex(lr, q));
            }
        }
    }
}
static void ws_input_key(Ev *e, Rec *rec, const Aims *aims, UPath *U, int nU, SBuf *b) { PB(P_ws_input_key); ws_input_key__p(e, rec, aims, U, nU, b); PE(); }

/* The memo entry of a search: one userdata, the WSOut flat. */
static void wm_store__p(Ev *e, WSOut *o, double slow, double nodes) {
    lua_State *L = e->L;
    int nsol = 0;
    for (int i = 0; i < o->nA; i++) if (o->a[i].has) nsol += o->a[i].sols.n;
    size_t sz = sizeof(WMBlob) + sizeof(WMAim) * (size_t)o->nA + sizeof(Sol) * (size_t)nsol;
    WMBlob *b = (WMBlob *)lua_newuserdata(L, sz);
    b->slow = slow; b->nodes = nodes; b->nA = o->nA; b->nsol = nsol;
    WMAim *wa = (WMAim *)(b + 1);
    Sol *ws = (Sol *)(wa + o->nA);
    int q = 0;
    for (int i = 0; i < o->nA; i++) {
        AimOut *a = &o->a[i];
        wa[i].has = a->has; wa[i].k = a->k; wa[i].best = a->best;
        wa[i].nsol = a->has ? a->sols.n : 0;
        for (int s = 0; s < wa[i].nsol; s++) ws[q++] = *a->sols.v[s];
    }
}
static void wm_store(Ev *e, WSOut *o, double slow, double nodes) { PB(P_wm_store); wm_store__p(e, o, slow, nodes); PE(); }

static WSOut *wm_load__p(Ev *e, const WMBlob *b) {
    WSOut *out = NEW(e, WSOut);
    memset(out, 0, sizeof(*out));
    out->nA = b->nA;
    const WMAim *wa = (const WMAim *)(b + 1);
    const Sol *ws = (const Sol *)(wa + b->nA);
    int q = 0;
    for (int i = 0; i < b->nA; i++) {
        AimOut *a = &out->a[i];
        a->has = wa[i].has; a->k = wa[i].k; a->best = wa[i].best;
        for (int s = 0; s < wa[i].nsol; s++) {
            Sol *so = NEW(e, Sol);
            *so = ws[q++];
            sols_push(e, &a->sols, so);
        }
    }
    return out;
}
static WSOut *wm_load(Ev *e, const WMBlob *b) { PB(P_wm_load); WSOut * r_ = wm_load__p(e, b); PE(); return r_; }

static double wm_getn(lua_State *L, int t, const char *k) {
    lua_getfield(L, t, k);
    double v = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return v;
}
static void wm_setn(lua_State *L, int t, const char *k, double v) {
    lua_pushnumber(L, v);
    lua_setfield(L, t, k);
}

static WSOut *search_walls_all__p(Ev *e, Rec *rec, const Aims *aims) {
    lua_State *L = e->L;
    int nA = aims->n;
    if (nA == 0) { WSOut *o = NEW(e, WSOut); memset(o, 0, sizeof(*o)); return o; }
    hm_clear(&e->wslane);
    for (int i = 0; i < nA; i++) {
        uint32_t bi = 1u << i;
        Lane *l = NULL;
        for (int q = 0; q < rec->lanes->n; q++) if (rec->lanes->ai[q] == aims->v[i]) { l = rec->lanes->ln[q]; break; }
        if (!l) continue;
        for (int k = 0; k < l->n; k++) {
            int isnew;
            HVal *hv = hm_put(L, &e->wslane, (uint64_t)l->v[k], 0, &isnew);
            hv->i = isnew ? (int64_t)bi : (int64_t)((uint32_t)hv->i | bi);
        }
    }
    uint32_t all_aims = (1u << nA) - 1;
    WallBase *base = rec->wb;
    if (!base) {
        base = NEW(e, WallBase);
        memset(base, 0, sizeof(*base));
        int cap = 1;
        for (int i = 0; i < rec->T->n; i++) cap += rec->rays->v[i]->n_sq;
        base->forbid = NEWN(e, int64_t, cap);
        for (int i = 0; i < rec->T->n; i++) {
            int X = rec->T->v[i];
            Ray *r = rec->rays->v[i];
            if (in_chain(rec->chain, X) && r->link && !r->cut && in_chain(rec->chain, r->link)) {
                for (int k = 0; k < r->n_sq; k++)
                    if (r->sq_t[k] <= r->link_t && !list_has(base->forbid, base->nf, r->sq[k]))
                        base->forbid[base->nf++] = r->sq[k];
            }
        }
        base->nU = rec->uncovered->n;
        base->U = NEWN(e, UBase, base->nU > 0 ? base->nU : 1);
        for (int u = 0; u < base->nU; u++) {
            Ray *r = rec->rays->v[rec->uncovered->v[u] - 1];
            UBase *ub = &base->U[u];
            ub->r = r;
            ub->need = r->bar - r->cover;
            ub->n_on = r->n_sq;
            ub->on_sq = NEWN(e, int64_t, r->n_sq > 0 ? r->n_sq : 1);
            ub->on_v = NEWN(e, double, r->n_sq > 0 ? r->n_sq : 1);
            for (int k = 0; k < r->n_sq; k++) {
                ub->on_sq[k] = r->sq[k];
                ub->on_v[k] = ray_ex(r, r->sq[k]);
            }
        }
        rec->wb = base;
    }
    int nU = base->nU;
    UPath *U = NEWN(e, UPath, nU > 0 ? nU : 1);
    for (int j = 0; j < nU; j++) {
        U[j].r = base->U[j].r; U[j].need = base->U[j].need; U[j].ub = &base->U[j];
        U[j].nc = 0; U[j].cand = NEWN(e, int64_t, base->U[j].r->n_sq > 0 ? base->U[j].r->n_sq : 1);
    }
    SlotMemo *memo = rec->sm;
    if (!memo) {
        memo = NEW(e, SlotMemo); memset(memo, 0, sizeof(*memo));
        rec->sm = memo;
    }
    hm_clear(&e->wsmask);
    for (int j = 0; j < nU; j++) {
        Ray *r = U[j].r;
        for (int k = 0; k < r->n_sq; k++) {
            int64_t s = r->sq[k];
            HVal *hv = hm_find(&e->wsmask, (uint64_t)s, 0);
            uint32_t m;
            if (hv) m = (uint32_t)hv->i;
            else {
                HVal *lv = hm_find(&e->wslane, (uint64_t)s, 0);
                m = lv ? (all_aims & ~(uint32_t)lv->i) : all_aims;
                if (m != 0) {
                    int at = -1;
                    for (int q = 0; q < memo->n; q++) if (memo->sq[q] == s) { at = q; break; }
                    int l;
                    if (at >= 0) l = memo->v[at];
                    else {
                        l = 0;
                        for (int j2 = 0; j2 < nU && !l; j2++) {
                            double ev;
                            if (ub_on(U[j2].ub, s, &ev)) {
                                Ray *r2 = U[j2].r;
                                for (int k2 = 0; k2 < r2->n_sq; k2++) {
                                    if (r2->sq[k2] == s) {
                                        if (slot_ok(e, rec, r2, k2, NULL, base->forbid, base->nf)) l = 1;
                                        break;
                                    }
                                }
                            }
                        }
                        if (memo->n >= memo->cap) {
                            int nc = memo->cap ? memo->cap * 2 : 32;
                            int64_t *ns = NEWN(e, int64_t, nc);
                            uint8_t *nv = NEWN(e, uint8_t, nc);
                            if (memo->n) { memcpy(ns, memo->sq, sizeof(int64_t) * (size_t)memo->n); memcpy(nv, memo->v, (size_t)memo->n); }
                            memo->sq = ns; memo->v = nv; memo->cap = nc;
                        }
                        memo->sq[memo->n] = s; memo->v[memo->n] = (uint8_t)l; memo->n++;
                    }
                    if (!l) m = 0;
                }
                int isnew;
                hv = hm_put(L, &e->wsmask, (uint64_t)s, 0, &isnew);
                hv->i = (int64_t)m;
            }
            if (m != 0) U[j].cand[U[j].nc++] = s;
        }
    }
    int wm = e->wall_memo;
    int has_wkey = lua_toboolean(L, S_WKEY);
    if (!wm && !has_wkey) return ws_run(e, rec, aims, U, nU);
    SBuf kb;
    sb_init(&kb, L);
    ws_input_key(e, rec, aims, U, nU, &kb);
    if (has_wkey) {
        lua_pushvalue(L, S_WKEY);
        lua_pushlstring(L, kb.p ? kb.p : "", kb.n);
        PLC(P_cb_v2_wkey, L, 1, 0);
    }
    if (!wm) { sb_free(&kb); return ws_run(e, rec, aims, U, nU); }
    /* PT2_WALL_MEMO: the C entries sit in the goal's table (inp._wm_t)
     * beside the Lua's, under "C|" .. key */
    int t0 = lua_gettop(L);
    lua_pushstring(L, "C|");
    lua_pushlstring(L, kb.p ? kb.p : "", kb.n);
    lua_concat(L, 2);
    int ki = lua_gettop(L);
    sb_free(&kb);
    lua_getfield(L, S_INP, "_wm_t");
    int mt = lua_gettop(L);
    int has_mt = lua_istable(L, mt);
    int iswm = lua_istable(L, S_WM);
    if (has_mt) {
        lua_pushvalue(L, ki);
        lua_rawget(L, mt);
        if (lua_type(L, -1) == LUA_TUSERDATA) {
            WMBlob *b = (WMBlob *)lua_touserdata(L, -1);
            if (iswm) {
                wm_setn(L, S_WM, "hits", wm_getn(L, S_WM, "hits") + 1);
                wm_setn(L, S_WM, "hit_nodes", wm_getn(L, S_WM, "hit_nodes") + b->nodes);
            }
            e->wall_slow = e->wall_slow + b->slow;
            e->wall_nodes = e->wall_nodes + b->nodes;
            e->memo_nodes = e->memo_nodes + b->nodes;
            WSOut *o = wm_load(e, b);
            lua_settop(L, t0);
            return o;
        }
        lua_pop(L, 1);
    }
    if (iswm) wm_setn(L, S_WM, "misses", wm_getn(L, S_WM, "misses") + 1);
    double s0 = e->wall_slow, n0 = e->wall_nodes;
    WSOut *out = ws_run(e, rec, aims, U, nU);
    if (!has_mt) { lua_settop(L, t0); return out; }
    if (iswm && wm_getn(L, S_WM, "n") >= e->wall_memo_max) {
        lua_newtable(L);
        lua_replace(L, mt);
        lua_newtable(L);
        lua_getfield(L, S_INP, "_wm_goal");
        lua_pushvalue(L, mt);
        lua_settable(L, -3);
        lua_setfield(L, S_WM, "by");
        wm_setn(L, S_WM, "n", 0);
        wm_setn(L, S_WM, "full", wm_getn(L, S_WM, "full") + 1);
        lua_pushvalue(L, mt);
        lua_setfield(L, S_INP, "_wm_t");
    }
    lua_pushvalue(L, ki);
    wm_store(e, out, e->wall_slow - s0, e->wall_nodes - n0);
    lua_rawset(L, mt);
    if (iswm) {
        wm_setn(L, S_WM, "miss_nodes", wm_getn(L, S_WM, "miss_nodes") + e->wall_nodes - n0);
        wm_setn(L, S_WM, "n", wm_getn(L, S_WM, "n") + 1);
    }
    lua_settop(L, t0);
    return out;
}
static WSOut *search_walls_all(Ev *e, Rec *rec, const Aims *aims) { PB(P_search_walls_all); WSOut * r_ = search_walls_all__p(e, rec, aims); PE(); return r_; }

/* ── Start check (pt2_start.lua) ────────────────────────────────────── */
#define PS_SHELL_ARMOUR  5
#define PS_HEAT_MAX_HITS 4

static double ps_pill_interval__p(Ev *e, double anger) {
    int on = e->rise;
    double bump = e->anger_bump;
    double hits = 0; int at_min = 0;
    if (!(bump <= 0)) {
        double a = anger;
        if (on) {
            hits = ceil(a / bump - 1e-6);
            if (hits < 0) hits = 0;
            if (hits >= 3) { hits = PS_HEAT_MAX_HITS; at_min = 1; }
        } else {
            hits = floor(a / bump + 0.5);
            if (hits < 0) hits = 0; else if (hits > PS_HEAT_MAX_HITS) hits = PS_HEAT_MAX_HITS;
        }
    }
    double r = e->pill_attack_ticks, lo = e->pill_attack_min_ticks;
    if (at_min) r = lo;
    else if (on) {
        double div = e->pill_angry_divisor;
        if (div < 1) div = 1;
        for (double i = 1; i <= hits; i++) {
            if (r > lo) { r = floor(r / div); if (r < lo) r = lo; }
        }
    } else {
        for (double i = 1; i <= hits; i++) r = floor(r / 2);
    }
    if (r < lo) r = lo;
    if (r < 1) r = 1;
    return r;
}
static double ps_pill_interval(Ev *e, double anger) { PB(P_ps_pill_interval); double r_ = ps_pill_interval__p(e, anger); PE(); return r_; }

/* pill_speed: inp.pill_interval(X), else from the pill's anger */
static double pill_speed__p(Ev *e, int X) {
    lua_State *L = e->L;
    if (lua_toboolean(L, S_PILL_INTERVAL)) {
        lua_pushvalue(L, S_PILL_INTERVAL);
        push_pill(e, X);
        PLC(P_cb_pill_interval, L, 1, 1);
        int has = lua_toboolean(L, -1);
        double iv = lua_tonumber(L, -1);
        lua_pop(L, 1);
        if (has) return iv;
    }
    double anger = 0;
    int got = 0;
    if (lua_toboolean(L, S_ANGER_OF)) {
        lua_pushvalue(L, S_ANGER_OF);
        push_pill(e, X);
        PLC(P_cb_pill_interval, L, 1, 1);
        if (lua_toboolean(L, -1)) { anger = lua_tonumber(L, -1); got = 1; }
        lua_pop(L, 1);
    }
    if (!got) {
        push_pill(e, X);
        lua_getfield(L, -1, "anger");
        anger = lua_isnil(L, -1) ? 0 : lua_tonumber(L, -1);
        lua_pop(L, 2);
    }
    return ps_pill_interval(e, anger);
}
static double pill_speed(Ev *e, int X) { PB(P_pill_speed); double r_ = pill_speed__p(e, X); PE(); return r_; }

/* ctx.lgm_ticks (with its memo); has = 0: no answer (nil) */
static double lgm_ticks__p(Ev *e, double ox, double oy, double mx, double my, double bx, double by, int *has) {
    lua_State *L = e->L;
    double k = ((ox * 256 + oy) * 256 + mx) * 256 + my;
    k = (k * 256 + bx) * 256 + by;
    HVal *hv = hm_find(&e->lgt, dbits(k), 0);
    double v;
    if (hv) v = hv->d;
    else {
        lua_pushvalue(L, S_LGM_TICKS);
        lua_pushnumber(L, ox); lua_pushnumber(L, oy);
        lua_pushnumber(L, mx); lua_pushnumber(L, my);
        lua_pushnumber(L, bx); lua_pushnumber(L, by);
        PLC(P_cb_lgm_ticks, L, 6, 1);
        if (lua_type(L, -1) == LUA_TNUMBER) v = lua_tonumber(L, -1);
        else v = NAN;      /* nil or false */
        lua_pop(L, 1);
        int isnew;
        hv = hm_put(L, &e->lgt, dbits(k), 0, &isnew);
        hv->d = v;
    }
    *has = v == v;
    return v;
}
static double lgm_ticks(Ev *e, double ox, double oy, double mx, double my, double bx, double by, int *has) { PB(P_lgm_ticks); double r_ = lgm_ticks__p(e, ox, oy, mx, my, bx, by, has); PE(); return r_; }

/* PS.trip_ticks; returns 0 for nil */
static int trip_ticks__p(Ev *e, double ox, double oy, double mx, double my, int has_b, double bmx, double bmy,
                      double *out) {
    if (lua_toboolean(e->L, S_LGM_TICKS)) {
        int has;
        double t = lgm_ticks(e, ox, oy, mx, my, has_b ? bmx : mx, has_b ? bmy : my, &has);
        if (has) {
            if (t < 0) return 0;
            *out = t;
            return 1;
        }
    }
    double dx = mx - ox, dy = my - oy;
    *out = sqrt(dx * dx + dy * dy) * LGM_TICKS_PER_SQ;
    return 1;
}
static int trip_ticks(Ev *e, double ox, double oy, double mx, double my, int has_b, double bmx, double bmy, double *out) { PB(P_trip_ticks); int r_ = trip_ticks__p(e, ox, oy, mx, my, has_b, bmx, bmy, out); PE(); return r_; }

/* PS.wall_ticks over the plan; NULL for nil */
static double *wall_ticks__p(Ev *e, double ox, double oy, const Plan *walls) {
    double tx = ox, ty = oy;
    double t = 0;
    double *out = NEWN(e, double, walls->n);
    for (int i = 0; i < walls->n; i++) {
        const PlanE *w = &walls->v[i];
        if (i == 0) {
            if (!trip_ticks(e, ox, oy, w->mx, w->my, 0, 0, 0, &t)) return NULL;
        } else {
            const PlanE *p = &walls->v[i - 1];
            double back, go;
            if (!trip_ticks(e, p->mx, p->my, tx, ty, 1, p->mx, p->my, &back)) return NULL;
            if (!trip_ticks(e, tx, ty, w->mx, w->my, 0, 0, 0, &go)) return NULL;
            t = t + LGM_BUILD_TIME + back + go;
        }
        out[i] = t;
    }
    return out;
}
static double *wall_ticks(Ev *e, double ox, double oy, const Plan *walls) { PB(P_wall_ticks); double * r_ = wall_ticks__p(e, ox, oy, walls); PE(); return r_; }

static double shells_through(double exposure, double interval, double cover_now) {
    if (exposure <= 0) return 0;
    double v = ceil(exposure / interval) - cover_now;
    return v > 0 ? v : 0;
}

typedef struct { double t, shots; } CovE;
typedef struct { double speed; int has_to; int to; int nc; CovE *cov; int count; } RisePill;

static double rise_shells__p(Ev *e, RisePill *ps, int n, double exposure, double flight) {
    double attack = e->pill_attack_ticks, lo = e->pill_attack_min_ticks;
    double div = e->pill_angry_divisor; if (div < 1) div = 1;
    double cool_t = e->pill_cooldown_ticks;
    double reload = e->tank_reload; if (reload < 1) reload = 1;
    double *speed = NEWN(e, double, n), *cnt = NEWN(e, double, n), *cool = NEWN(e, double, n);
    double *used = NEWN(e, double, n), *lh = NEWN(e, double, n);
    for (int i = 0; i < n; i++) {
        speed[i] = ps[i].speed; cnt[i] = ps[i].speed;
        cool[i] = ps[i].speed < attack ? cool_t : 0;
        used[i] = 0; lh[i] = 0;
    }
    double total = 0;
    for (double t = 0; t <= exposure - 1; t++) {
        PC(C_rise_inner, n);
        for (int i = 0; i < n; i++) {
            double h = lh[i];
            lh[i] = 0;
            if (i == 0 && t >= flight && luamod(t - flight, reload) == 0) h = h + 1;
            for (double q = 1; q <= h; q++) {
                if (speed[i] > lo) { speed[i] = floor(speed[i] / div); if (speed[i] < lo) speed[i] = lo; }
                cool[i] = cool_t;
            }
        }
        for (int i = 0; i < n; i++) {
            if (cnt[i] < speed[i]) cnt[i] = cnt[i] + 1;
            if (cool[i] > 0) {
                cool[i] = cool[i] - 1;
                if (cool[i] == 0) {
                    speed[i] = speed[i] + 1;
                    if (speed[i] < attack) cool[i] = cool_t;
                }
            }
            if (cnt[i] >= speed[i]) {
                cnt[i] = 0;
                double avail = -used[i];
                for (int c = 0; c < ps[i].nc; c++) if (ps[i].cov[c].t <= t) avail = avail + ps[i].cov[c].shots;
                if (avail > 0) used[i] = used[i] + 1;
                else if (ps[i].has_to) lh[ps[i].to - 1] = lh[ps[i].to - 1] + 1;
                else if (ps[i].count) total = total + 1;
            }
        }
    }
    return total;
}
static double rise_shells(Ev *e, RisePill *ps, int n, double exposure, double flight) { PB(P_rise_shells); double r_ = rise_shells__p(e, ps, n, exposure, flight); PE(); return r_; }

static double rise_check__p(Ev *e, Rec *rec, double ox, double oy, double exp) {
    PList *chain = rec->chain;
    int n = chain->n;
    double *ts = wall_ticks(e, ox, oy, rec->plan);
    RisePill *ps = NEWN(e, RisePill, n);
    StartLink *keep = NEWN(e, StartLink, n);
    for (int k = 1; k <= n; k++) {
        int X = chain->v[k - 1];
        Pill *P = PI(e, X);
        RisePill *rp = &ps[k - 1];
        StartLink *kp = &keep[k - 1];
        memset(rp, 0, sizeof(*rp)); memset(kp, 0, sizeof(*kp));
        rp->speed = pill_speed(e, X);
        kp->mx = P->mx; kp->my = P->my; kp->np = -1;
        double cover_now = 0;
        PlanSq *pl = NULL; int np = -1;
        if (k < n) { rp->has_to = 1; rp->to = k + 1; kp->has_to = 1; kp->to = k + 1; }
        else {
            Ray *r = rec->rays->v[ri_of(rec, X) - 1];
            pl = NEWN(e, PlanSq, r->n_block);
            for (int j = 0; j < r->n_block; j++) {
                Blk *b = r->blk[j];
                if (b->kind == BK_PLANNED) {
                    if (np < 0) np = 0;
                    pl[np].mx = sq_mx(b->sq); pl[np].my = sq_my(b->sq); pl[np].shots = b->shots; np++;
                } else cover_now = cover_now + b->shots;
            }
            rp->count = np >= 0;
            kp->has_count = 1; kp->count = rp->count;
        }
        kp->cover_now = cover_now; kp->np = np; kp->pl = pl;
        int nc = (cover_now > 0 ? 1 : 0) + (np > 0 ? np : 0);
        rp->cov = NEWN(e, CovE, nc);
        rp->nc = 0;
        if (cover_now > 0) { rp->cov[0].t = 0; rp->cov[0].shots = cover_now; rp->nc = 1; }
        for (int q = 0; q < np; q++) {
            double t = HUGE_VAL;
            if (ts) {
                for (int i = 0; i < rec->plan->n; i++) {
                    PlanE *w = &rec->plan->v[i];
                    /* wt[my * 256 + mx] = ts[i]: the last plan entry on a square wins */
                    if (w->my * 256 + w->mx == pl[q].my * 256 + pl[q].mx) t = ts[i];
                }
            }
            rp->cov[rp->nc].t = t; rp->cov[rp->nc].shots = pl[q].shots; rp->nc++;
        }
    }
    Pill *A = PI(e, chain->v[0]);
    double fdx = A->mx * 256 + 128 - rec->px, fdy = A->my * 256 + 128 - rec->py;
    double flight = ceil(sqrt(fdx * fdx + fdy * fdy) / e->env_speed);
    rec->n_sc = n; rec->sc = keep; rec->has_sc = 1;
    return rise_shells(e, ps, n, exp, flight);
}
static double rise_check(Ev *e, Rec *rec, double ox, double oy, double exp) { PB(P_rise_check); double r_ = rise_check__p(e, rec, ox, oy, exp); PE(); return r_; }

static void start_check__p(Ev *e, Rec *rec) {
    rec->flags |= RF_START;
    rec->start_now = 1; rec->exposure = 0; rec->shells_through = 0; rec->has_sp = 0; rec->start_why = 0;
    rec->has_sc = 0;
    Plan *plan = rec->plan;
    if (!plan || plan->n == 0) return;
    int om = (rec->flags & RF_OMXY) != 0;
    double ox = om ? rec->omx : floor(rec->px / 256);
    double oy = om ? rec->omy : floor(rec->py / 256);
    double *ts = wall_ticks(e, ox, oy, plan);
    if (!ts) { rec->start_now = 0; rec->exposure = -1; rec->start_why = 3; return; }
    double exp = ts[plan->n - 1];
    double shells = 0;
    StartPill *pills = NEWN(e, StartPill, rec->T->n);
    int npl = 0;
    for (int i = 0; i < rec->T->n; i++) {
        int X = rec->T->v[i];
        Ray *r = rec->rays->v[i];
        PlanSq *pl = NEWN(e, PlanSq, r->n_block);
        int np = 0; double now_sh = 0;
        for (int k = 0; k < r->n_block; k++) {
            Blk *b = r->blk[k];
            if (b->kind == BK_PLANNED) { pl[np].mx = sq_mx(b->sq); pl[np].my = sq_my(b->sq); pl[np].shots = b->shots; np++; }
            else now_sh = now_sh + b->shots;
        }
        if (np > 0) {
            int ci = in_chain(rec->chain, X);
            if (!ci) {
                if (r->tank && now_sh < (r->has_bar ? r->bar : 0)) {
                    rec->start_now = 0; rec->exposure = exp; rec->start_why = 1;
                    return;
                }
            } else if (!r->link_cover) {
                shells = shells + shells_through(exp, pill_speed(e, X), now_sh);
                StartPill *sp = &pills[npl++];
                sp->mx = PI(e, X)->mx; sp->my = PI(e, X)->my; sp->cover_now = now_sh; sp->np = np; sp->pl = pl;
            }
        }
    }
    if (npl > 0 && e->rise) shells = rise_check(e, rec, ox, oy, exp);
    rec->exposure = exp; rec->shells_through = shells;
    rec->sp = pills; rec->n_sp = npl; rec->has_sp = 1;
    rec->start_now = e->armour - shells * PS_SHELL_ARMOUR >= e->finish_min_armour;
    if (!rec->start_now) rec->start_why = 2;
}
static void start_check(Ev *e, Rec *rec) { PB(P_start_check); start_check__p(e, rec); PE(); }

/* ── Extra cover walls ──────────────────────────────────────────────── */
typedef struct { int64_t sq; double mx, my, d; } XCand;
static int xc_lt(void *cx, void *a, void *b) {
    (void)cx;
    const XCand *x = (const XCand *)a, *y = (const XCand *)b;
    if (x->d != y->d) return x->d < y->d;
    return x->sq < y->sq;
}

/* PT2_EXTRA_COVER_SKIP_PILL_LINE (Nov 24, Andrew's yes): pill_on_ray as
 * the Lua. A friendly pill blocks ray r: a planned pill drop on one of its
 * squares, or a placed friendly pill it meets (BK_ALLY_PILL). */
static int pill_on_ray(const Rec *rec, const Ray *r) {
    for (int k = 0; k < r->n_block; k++)
        if (r->blk[k]->kind == BK_ALLY_PILL) return 1;
    if (rec->plan) {
        for (int i = 0; i < rec->plan->n; i++) {
            if (!rec->plan->v[i].kind_pill) continue;
            for (int k = 0; k < r->n_sq; k++)
                if (r->sq[k] == rec->plan->v[i].sq) return 1;
        }
    }
    return 0;
}

static void extra_cover__p(Ev *e, Rec *rec) {
    rec->flags |= RF_XCOVER;
    rec->n_xc = 0; rec->xc = NULL;
    double n = dmin(e->extra_cover_walls, e->build_max - (rec->plan ? rec->plan->n : 0));
    if (n <= 0 || !rec->chain) return;
    Ray *r = last_ray(rec);
    if (!r) return;
    if (e->xcover_skip_pill_line && pill_on_ray(rec, r)) return;
    Lane *lane = NULL;
    for (int q = 0; q < rec->lanes->n; q++) if (rec->lanes->ai[q] == rec->aim_idx) { lane = rec->lanes->ln[q]; break; }
    int cap = 1;
    for (int i = 0; i < rec->T->n; i++) cap += rec->rays->v[i]->n_sq;
    int64_t *forbid = NEWN(e, int64_t, cap); int nf = 0;
    for (int i = 0; i < rec->T->n; i++) {
        int X = rec->T->v[i];
        Ray *ry = rec->rays->v[i];
        if (in_chain(rec->chain, X) && ry->link && !ry->cut && in_chain(rec->chain, ry->link)) {
            for (int k = 0; k < ry->n_sq; k++)
                if (ry->sq_t[k] <= ry->link_t && !list_has(forbid, nf, ry->sq[k])) forbid[nf++] = ry->sq[k];
        }
    }
    int om = (rec->flags & RF_OMXY) != 0;
    double ox = om ? rec->omx : floor(rec->px / 256);
    double oy = om ? rec->omy : floor(rec->py / 256);
    XCand *cs = NEWN(e, XCand, r->n_sq);
    void **cp = NEWN(e, void *, r->n_sq + 1);
    int nc = 0;
    for (int k = 0; k < r->n_sq; k++) {
        int64_t q = r->sq[k];
        int used = 0;
        if (rec->plan) for (int i = 0; i < rec->plan->n; i++) if (rec->plan->v[i].sq == q) { used = 1; break; }
        if (!used && slot_ok(e, rec, r, k, lane, forbid, nf)) {
            XCand *c = &cs[nc];
            c->sq = q; c->mx = sq_mx(q); c->my = sq_my(q);
            c->d = (c->mx - ox) * (c->mx - ox) + (c->my - oy) * (c->my - oy);
            cp[++nc] = c;
        }
    }
    if (nc == 0) return;
    lsort(e->L, cp, nc, xc_lt, NULL);
    int m = (int)dmin(n, nc);
    rec->xc = NEWN(e, XWall, m);
    for (int i = 0; i < m; i++) {
        XCand *c = (XCand *)cp[i + 1];
        rec->xc[i].sq = c->sq; rec->xc[i].mx = c->mx; rec->xc[i].my = c->my; rec->xc[i].shots = e->wall_shots;
    }
    rec->n_xc = m;
}
static void extra_cover(Ev *e, Rec *rec) { PT_ENTER(C_pt_hold_t); PB(P_extra_cover); PCC_IN(e, PO_POST, pcc_rdeg(rec)); extra_cover__p(e, rec); PCC_OUT(e); PE(); PT_LEAVE(C_pt_hold_t); }

/* ── Plans ──────────────────────────────────────────────────────────── */
static int same_chain(const PList *a, const PList *b) {
    if (a->n != b->n) return 0;
    for (int i = 0; i < a->n; i++) if (a->v[i] != b->v[i]) return 0;
    return 1;
}

static Rec *confirm_plan__p(Ev *e, Rec *rec, int ai, const PlanE *items, int n) {
    Extra *extra = extra_new(e);
    Plan *plan = NEW(e, Plan); memset(plan, 0, sizeof(*plan));
    plan->v = NEWN(e, PlanE, n); plan->cap = n;
    for (int i = 0; i < n; i++) {
        extra_set(e, extra, items[i].sq, items[i].shots);
        PlanE *p = &plan->v[plan->n++];
        *p = items[i];
        p->mx = sq_mx(items[i].sq); p->my = sq_my(items[i].sq);
    }
    int why, wa;
    Rec *f = eval_point(e, rec->px, rec->py, extra, ai, 0, 0, 0, &why, &wa);
    if (f && f->covered && same_chain(f->chain, rec->chain)) {
        f->nudge_wu = rec->nudge_wu;
        f->plan = plan; f->extra = extra; f->flags |= RF_PLAN;
        if (rec->flags & RF_OMXY) { f->omx = rec->omx; f->omy = rec->omy; f->flags |= RF_OMXY; }
        else f->flags &= ~RF_OMXY;
        f->clear = rec->clear; f->lanes = rec->lanes; f->alsh = rec->alsh;
        return f;
    }
    return NULL;
}
static Rec *confirm_plan(Ev *e, Rec *rec, int ai, const PlanE *items, int n) { PB(P_confirm_plan); Rec * r_ = confirm_plan__p(e, rec, ai, items, n); PE(); return r_; }

static void plan_empty__p(Ev *e, Rec *rec) {
    rec->plan = NEW(e, Plan); memset(rec->plan, 0, sizeof(*rec->plan));
    rec->extra = extra_new(e);
    rec->flags |= RF_PLAN;
}
static void plan_empty(Ev *e, Rec *rec) { PT_ENTER(C_pt_plan_empty_t); PB(P_plan_empty); PCC_IN(e, PO_POST, pcc_rdeg(rec)); plan_empty__p(e, rec); PCC_OUT(e); PE(); PT_LEAVE(C_pt_plan_empty_t); }

/* the items of solution so in its trip order */
static PlanE *sol_items(Ev *e, const Sol *so) {
    PlanE *it = NEWN(e, PlanE, so->n);
    for (int m = 0; m < so->n; m++) {
        int oi = so->order[m] - 1;
        it[m].sq = so->sq[oi];
        it[m].kind_pill = so->pill[oi];
        it[m].shots = so->pill[oi] ? e->pill_drop_shots : e->wall_shots;
        it[m].mx = sq_mx(so->sq[oi]); it[m].my = sq_my(so->sq[oi]);
    }
    return it;
}

/* PT2_AIM_AVOID_CHAIN_NEIGHBOUR (Nov 24, Andrew's yes): nb_set, aim_beside
 * and aim_nb as the Lua. The squares of a record's chain members: every
 * chain pill but A, and every blocker on a chain pill's ray. n = 0: none. */
typedef struct { int n; int64_t *sq; } NbSet;
static NbSet nb_set(Ev *e, const Rec *rec) {
    NbSet o; o.n = 0; o.sq = NULL;
    if (!rec->chain) return o;
    Pill *A = PI(e, e->A);
    int64_t a_sq = (int64_t)(A->my * 256 + A->mx);
    int cap = 0;
    for (int c = 0; c < rec->chain->n; c++) {
        cap += 1;
        int i = rec->rays ? ri_of(rec, rec->chain->v[c]) : 0;
        if (i) cap += rec->rays->v[i - 1]->n_block;
    }
    o.sq = NEWN(e, int64_t, cap + 1);
    for (int c = 0; c < rec->chain->n; c++) {
        int X = rec->chain->v[c];
        if (X != e->A) { Pill *P = PI(e, X); o.sq[o.n++] = (int64_t)(P->my * 256 + P->mx); }
        int i = rec->rays ? ri_of(rec, X) : 0;
        if (i) {
            Ray *r = rec->rays->v[i - 1];
            for (int k = 0; k < r->n_block; k++) if (r->blk[k]->sq != a_sq) o.sq[o.n++] = r->blk[k]->sq;
        }
    }
    return o;
}
static int nb_has(const NbSet *s, int64_t q) {
    for (int i = 0; i < s->n; i++) if (s->sq[i] == q) return 1;
    return 0;
}
static int aim_beside(Ev *e, int ai, const NbSet *s) {
    if (!s || s->n == 0) return 0;
    double ox = s_aims9[ai - 1][0], oy = s_aims9[ai - 1][1];
    int dx = ox < 128 ? -1 : (ox > 128 ? 1 : 0);
    int dy = oy < 128 ? -1 : (oy > 128 ? 1 : 0);
    Pill *A = PI(e, e->A);
    double ax = A->mx, ay = A->my;
    if (dx && nb_has(s, (int64_t)(ay * 256 + ax + dx))) return 1;
    if (dy && nb_has(s, (int64_t)((ay + dy) * 256 + ax))) return 1;
    if (dx && dy && nb_has(s, (int64_t)((ay + dy) * 256 + ax + dx))) return 1;
    return 0;
}
static void aim_nb(Ev *e, Rec *fin) {
    if (!e->aim_nb_on) return;
    NbSet s = nb_set(e, fin);
    int nb = aim_beside(e, fin->aim_idx, &s);
    if (nb && fin->covered && fin->plan->n == 0) {
        Aims *aims = clear_aims_of(e, fin);
        for (int i = 0; i < aims->n; i++) {
            int ai = aims->v[i];
            if (!aim_beside(e, ai, &s)) {
                fin->aim_idx = ai;
                for (int j = 0; j < fin->lanes->n; j++)
                    if (fin->lanes->ai[j] == ai) { fin->lane = fin->lanes->ln[j]; break; }
                nb = 0;
                e->aimnb_moved += 1;
                break;
            }
        }
    }
    fin->aimnb = nb;
    fin->flags |= RF_AIMNB;
}

typedef struct { Sol *so; int ai; int n; int nb; } S6Pair;
static int s6_lt(void *cx, void *pa, void *pb) {
    (void)cx;
    const S6Pair *x = (const S6Pair *)pa, *y = (const S6Pair *)pb;
    const Sol *a = x->so, *b = y->so;
    if (x->nb != y->nb) return !x->nb;
    if (a->depth != b->depth) return a->depth > b->depth;
    if (a->two != b->two) return a->two;
    if (fabs(a->trip - b->trip) > 1e-9) return a->trip < b->trip;
    if (x->n != y->n) return x->n < y->n;
    return strcmp(a->key, b->key) < 0;
}

static Rec *plan_point__p(Ev *e, Rec *rec) {
    if (rec->covered) { plan_empty(e, rec); return rec; }
    Aims *aims = clear_aims_of(e, rec);
    WSOut *all = search_walls_all(e, rec, aims);
    /* PT2_AIM_AVOID_CHAIN_NEIGHBOUR: an aim beside a chain member last */
    NbSet nbs; nbs.n = 0; nbs.sq = NULL;
    if (e->aim_nb_on) nbs = nb_set(e, rec);
    int bi = -1, best_nb = 0;
    for (int i = 0; i < aims->n && i < all->nA; i++) {
        AimOut *s = &all->a[i];
        if (!s->has) continue;
        int nb = aim_beside(e, aims->v[i], &nbs);
        int b = 0;
        if (bi < 0) b = 1;
        else {
            AimOut *bo = &all->a[bi];
            Sol *ss = s->sols.v[s->best], *bs = bo->sols.v[bo->best];
            if (nb != best_nb) b = !nb;
            else if (s->k != bo->k) b = s->k < bo->k;
            else if (ss->depth != bs->depth) b = ss->depth > bs->depth;
            else if (ss->two != bs->two) b = ss->two;
            else if (fabs(ss->trip - bs->trip) > 1e-9) b = ss->trip < bs->trip;
        }
        if (b) { bi = i; best_nb = nb; }
    }
    e->planned += 1;
    if (bi >= 0) {
        AimOut *bo = &all->a[bi];
        Sol *bs = bo->sols.v[bo->best];
        Rec *f = confirm_plan(e, rec, aims->v[bi], sol_items(e, bs), bs->n);
        if (f) return f;
        e->confirm_fail += 1;
        int tot = 0;
        for (int i = 0; i < aims->n && i < all->nA; i++)
            if (all->a[i].has && all->a[i].k == bo->k) tot += all->a[i].sols.n;
        S6Pair *pr = NEWN(e, S6Pair, tot);
        void **pp = NEWN(e, void *, tot + 1);
        int np = 0;
        for (int i = 0; i < aims->n && i < all->nA; i++) {
            AimOut *a = &all->a[i];
            if (a->has && a->k == bo->k) {
                int nb = aim_beside(e, aims->v[i], &nbs);
                for (int q = 0; q < a->sols.n; q++) {
                    pr[np].so = a->sols.v[q]; pr[np].ai = aims->v[i]; pr[np].n = i + 1; pr[np].nb = nb;
                    pp[np + 1] = &pr[np];
                    np++;
                }
            }
        }
        lsort(e->L, pp, np, s6_lt, NULL);
        int tries = 1;
        for (int i = 2; i <= np; i++) {
            if (tries >= S6_TRIES) break;
            if (e->dg_tries_now > 0 && tries >= e->dg_tries_now) break;   /* PT2_DG_TRIES */
            S6Pair *q = (S6Pair *)pp[i];
            tries++;
            e->confirm_retry += 1;
            f = confirm_plan(e, rec, q->ai, sol_items(e, q->so), q->so->n);
            if (f) { e->confirm_rescued += 1; return f; }
        }
    }
    plan_empty(e, rec);
    return rec;
}
/* ── PT2_BSOL_PROBE (log only, default off) ─────────────────────────────
 * Env WINBOLO_PT2_BSOL_PROBE=1: one line per blocker search (plan_point)
 * to the file WINBOLO_PT2_BSOL_FILE (else stderr). It reads state only
 * (no Lua calls, no pill_index, raw table reads), so with it on or off
 * the search and its result are the same. Pills are named by square
 * (my*256+mx), as the pill index is per job. K: the key parts, G: the
 * squares and pills the search read, TK: the tank places (own part). */
static const unsigned char *pc_world(lua_State *L);
static int s_bsol = -1;
static FILE *s_bsol_f = NULL;
static void bs_h(uint64_t *h, double v) { *h = pt_mix(*h ^ dbits(v)) + 0x9E3779B97F4A7C15ull; }
static double bs_psq(Ev *e, int k) {
    if (k <= 0 || !e->job || k > e->job->npills) return -1;
    Pill *p = e->job->pills[k];
    if (!p->has_mx || p->pos_unknown) return -2;
    return p->my * 256 + p->mx;
}
static void bs_pill(Ev *e, uint64_t *h, int k) {
    if (k <= 0 || !e->job || k > e->job->npills) { bs_h(h, -1); return; }
    Pill *p = e->job->pills[k];
    bs_h(h, bs_psq(e, k)); bs_h(h, p->health); bs_h(h, p->in_tank); bs_h(h, p->pos_unknown);
    bs_h(h, (p->gen == e->c->gen) ? p->ally : -1);
}
static int bs_cmp_d(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y;
}
static int bs_cmp_sm(const void *a, const void *b) {
    const int64_t *x = (const int64_t *)a, *y = (const int64_t *)b; return x[0] < y[0] ? -1 : x[0] > y[0];
}
static int bsol_on(void) {
    if (s_bsol < 0) {
        const char *v = getenv("WINBOLO_PT2_BSOL_PROBE");
        s_bsol = (v && v[0] && v[0] != '0') ? 1 : 0;
        if (s_bsol) {
            const char *f = getenv("WINBOLO_PT2_BSOL_FILE");
            s_bsol_f = (f && f[0]) ? fopen(f, "a") : NULL;
            if (s_bsol_f) setvbuf(s_bsol_f, NULL, _IOFBF, 1 << 16);
            else s_bsol_f = stderr;
        }
    }
    return s_bsol;
}
static void bsol_log(Ev *e, Rec *rec, Rec *res, double us) {
    lua_State *L = e->L;
    int top = lua_gettop(L);
    double tick = -1, pn = -1;
    char src[16] = "take";
    lua_getfield(L, S_INP, "_v2_pc_now"); if (lua_isnumber(L, -1)) tick = lua_tonumber(L, -1);
    lua_getfield(L, S_INP, "_v2_pc_pn"); if (lua_isnumber(L, -1)) pn = lua_tonumber(L, -1);
    lua_getfield(L, S_INP, "_v2_pc_src");
    if (lua_type(L, -1) == LUA_TSTRING) { snprintf(src, sizeof(src), "%s", lua_tostring(L, -1)); }
    lua_settop(L, top);
    /* chain skip set: pill squares, sorted (raw reads of the key tables) */
    double cs[64]; int ncs = 0;
    if (lua_istable(L, S_CHAIN_SKIP)) {
        lua_pushnil(L);
        while (lua_next(L, S_CHAIN_SKIP)) {
            if (lua_toboolean(L, -1) && lua_istable(L, -2) && ncs < 64) {
                lua_pushstring(L, "mx"); lua_rawget(L, -3);
                lua_pushstring(L, "my"); lua_rawget(L, -4);
                cs[ncs++] = (lua_isnumber(L, -2) && lua_isnumber(L, -1)) ? lua_tonumber(L, -1) * 256 + lua_tonumber(L, -2) : -2;
                lua_pop(L, 2);
            }
            lua_pop(L, 1);
        }
    }
    lua_settop(L, top);
    qsort(cs, (size_t)ncs, sizeof(double), bs_cmp_d);
    char csb[512]; int o = 0; csb[0] = 0;
    for (int i = 0; i < ncs && o < 480; i++) o += snprintf(csb + o, sizeof(csb) - (size_t)o, "%s%.0f", i ? "." : "", cs[i]);
    if (!ncs) snprintf(csb, sizeof(csb), "-");
    /* clear aim mask (after tanks) */
    uint32_t cm = 0;
    if (rec->clear) for (int i = 0; i < rec->clear->n; i++) cm |= 1u << (rec->clear->v[i] & 31);
    /* chain and target pills (squares, in order) */
    uint64_t hch = 0x1234567ull, hT = 0x7654321ull, hx = 0xABCDEFull;
    if (rec->chain) for (int i = 0; i < rec->chain->n; i++) bs_h(&hch, bs_psq(e, rec->chain->v[i]));
    bs_h(&hch, rec->chain_mode);
    if (rec->T) for (int i = 0; i < rec->T->n; i++) bs_h(&hT, bs_psq(e, rec->T->v[i]));
    if ((rec->flags & RF_EXTRA_IN) && rec->extra_in)
        for (int i = 0; i < rec->extra_in->n; i++) { bs_h(&hx, (double)rec->extra_in->sq[i]); bs_h(&hx, rec->extra_in->shots[i]); }
    /* per ray link (ally) pill: square, ray cover, link_cover (full yes/no), cut */
    char alb[768]; int ao = 0; alb[0] = 0;
    const unsigned char *W = pc_world(L);
    uint64_t G = 0x47454F4Dull, TK = 0x54414E4Bull;
    int nr = rec->rays ? rec->rays->n : 0;
    for (int i = 0; i < nr; i++) {
        Ray *r = rec->rays->v[i];
        if (r->link && ao < 720)
            ao += snprintf(alb + ao, sizeof(alb) - (size_t)ao, "%s%.0f:%d:%g:%g:%d", ao ? "." : "", bs_psq(e, r->link),
                           r->link_cover, r->cover, r->front, r->cut);
        /* geometry: the ray's squares, their t, map bytes, blockers, pills */
        bs_h(&G, r->angle); bs_h(&G, r->tank); bs_h(&G, r->t); bs_h(&G, r->X > 0 ? bs_psq(e, r->X) : -1);
        bs_pill(e, &G, r->X); bs_pill(e, &G, r->link); bs_h(&G, r->link_t);
        bs_h(&G, r->n_sq);
        for (int k = 0; k < r->n_sq; k++) {
            int64_t q = r->sq[k];
            bs_h(&G, (double)q); bs_h(&G, r->sq_t ? r->sq_t[k] : 0);
            bs_h(&G, (W && q >= 0 && q < PT2_MAP_SQ) ? W[q] : 999);
        }
        bs_h(&G, r->n_block);
        for (int k = 0; k < r->n_block && r->blk; k++) {
            Blk *b = r->blk[k];
            if (!b) continue;
            bs_h(&G, (double)b->sq); bs_h(&G, b->shots); bs_h(&G, b->kind); bs_h(&G, b->t);
            bs_pill(e, &G, b->pill);
        }
    }
    if (!ao) snprintf(alb, sizeof(alb), "-");
    bs_pill(e, &G, e->A);
    if (rec->T) for (int i = 0; i < rec->T->n; i++) bs_pill(e, &G, rec->T->v[i]);
    if (rec->chain) for (int i = 0; i < rec->chain->n; i++) bs_pill(e, &G, rec->chain->v[i]);
    /* the aims' lanes (tank shot squares) */
    if (rec->lanes) for (int i = 0; i < rec->lanes->n; i++) {
        bs_h(&G, rec->lanes->ai[i]);
        Lane *ln = rec->lanes->ln[i];
        if (ln) for (int k = 0; k < ln->n; k++) { int64_t q = ln->v[k]; bs_h(&G, (double)q); bs_h(&G, (W && q >= 0 && q < PT2_MAP_SQ) ? W[q] : 999); }
    }
    /* candidate squares and their slot_ok (builder reach from om, or from
     * the builder's own place when om is not set), sorted */
    int nsm = rec->sm ? rec->sm->n : 0;
    if (nsm > 0) {
        int64_t *sv = (int64_t *)malloc(sizeof(int64_t) * 2 * (size_t)nsm);
        if (sv) {
            for (int i = 0; i < nsm; i++) { sv[2 * i] = rec->sm->sq[i]; sv[2 * i + 1] = rec->sm->v[i]; }
            qsort(sv, (size_t)nsm, sizeof(int64_t) * 2, bs_cmp_sm);
            for (int i = 0; i < nsm; i++) { bs_h(&G, (double)sv[2 * i]); bs_h(&G, (double)sv[2 * i + 1]); }
            free(sv);
        }
    }
    bs_h(&G, nsm);
    for (int i = 0; i < e->ts_nt && i < PT2_TS_MAX_TANKS; i++) { bs_h(&TK, floor(e->ts_t[2 * i] / 256)); bs_h(&TK, floor(e->ts_t[2 * i + 1] / 256)); }
    int om = (rec->flags & RF_OMXY) != 0;
    double kmax = (rec->flags & RF_KMAX) ? rec->kmax : -1;
    /* K: every key part (not the point or the geometry) */
    uint64_t K = 0x4B4559ull;
    bs_h(&K, e->num_pill_blockers); bs_h(&K, kmax); bs_h(&K, e->finish); bs_h(&K, rec->finish); bs_h(&K, cm);
    bs_h(&K, e->co); bs_h(&K, e->lazy); bs_h(&K, e->no_chain); bs_h(&K, e->dg_kcap_now); bs_h(&K, e->dg_tries_now);
    bs_h(&K, om); bs_h(&K, om ? rec->omx : -1); bs_h(&K, om ? rec->omy : -1);
    bs_h(&K, (double)(hch >> 11)); bs_h(&K, (double)(hT >> 11)); bs_h(&K, (double)(hx >> 11));
    for (int i = 0; i < ncs; i++) bs_h(&K, cs[i]);
    for (int i = 0; alb[i]; i++) bs_h(&K, (unsigned char)alb[i]);
    bs_h(&K, e->build_max); bs_h(&K, e->pill_drop_shots); bs_h(&K, e->wall_shots);
    /* result */
    char blb[256]; int bo = 0; blb[0] = 0;
    int np = (res && (res->flags & RF_PLAN) && res->plan) ? res->plan->n : -1;
    for (int i = 0; i < np && bo < 230; i++)
        bo += snprintf(blb + bo, sizeof(blb) - (size_t)bo, "%s%.0f:%d", i ? "." : "", (double)res->plan->v[i].sq, res->plan->v[i].kind_pill);
    if (bo == 0) snprintf(blb, sizeof(blb), "-");
    Pill *A = (e->job && e->A > 0 && e->A <= e->job->npills) ? e->job->pills[e->A] : NULL;
    fprintf(s_bsol_f,
        "BSOL t=%.0f p=%.0f src=%s A=%.0f ri=%d far=%d deg=%.2f px=%.0f py=%.0f nud=%.0f cov=%d "
        "npb=%g kmax=%g fin=%d rfin=%d cm=%u co=%d lazy=%d nc=%d kc=%d tl=%d/%d om=%d,%.0f,%.0f "
        "ch=%016llx T=%016llx xin=%016llx cs=%s al=%s K=%016llx G=%016llx TK=%016llx "
        "nrays=%d nsm=%d res=%d aim=%d bl=%s us=%.1f\n",
        tick, pn, src, A ? A->my * 256 + A->mx : -1, e->ri, e->far, (rec->flags & RF_POS) ? rec->deg : -1,
        rec->px, rec->py, rec->nudge_wu, rec->covered,
        e->num_pill_blockers, kmax, e->finish, rec->finish, cm, e->co, e->lazy, e->no_chain, e->dg_kcap_now,
        S6_TRIES, e->dg_tries_now, om, om ? rec->omx : -1, om ? rec->omy : -1,
        (unsigned long long)hch, (unsigned long long)hT, (unsigned long long)hx, csb, alb,
        (unsigned long long)K, (unsigned long long)G, (unsigned long long)TK,
        nr, nsm, np, res ? res->aim_idx : -1, blb, us);
    static volatile int bs_n_ = 0;
    if ((++bs_n_ & 31) == 0) fflush(s_bsol_f);
}

static Rec *plan_point(Ev *e, Rec *rec) {
    PT_ENTER(C_pt_plan_t);
    int bs_ = bsol_on();
    int64_t bs0_ = bs_ ? pf_clock() : 0;
    PB(P_plan_point); Rec * r_ = plan_point__p(e, rec); PE();
    if (bs_) bsol_log(e, rec, r_, (double)(pf_clock() - bs0_) * pf_tick_us());
    if (pt_mine_) {
        double dt = (double)(pf_clock() - pt0_);
        int ph = (t_pt_ph >= 1 && t_pt_ph <= 5) ? t_pt_ph : 0;
        t_pf->cnt[C_pt_plan_n] += 1;
        if (ph) { t_pf->cnt[C_pt_plan_ph1 + ph - 1] += 1; t_pf->cnt[C_pt_plan_ph1_t + ph - 1] += dt; }
    }
    PT_LEAVE(C_pt_plan_t);
    return r_;
}

/* ── Leeway ─────────────────────────────────────────────────────────── */
static void nb_init(void) {
    if (s_nb_ready) return;
    for (int k = 0; k <= 7; k++) {
        double a = k * PT2_PI / 4;
        NB[k][0] = cos(a); NB[k][1] = sin(a);
    }
    s_nb_ready = 1;
}

static double leeway__p(Ev *e, Rec *rec, double ring_wu, LeePt **out) {
    double n = 0;
    LeePt *res = NEWN(e, LeePt, 8);
    for (int k = 0; k < 8; k++) {
        double qx = floor(rec->px + NB[k][0] * ring_wu + 0.5);
        double qy = floor(rec->py + NB[k][1] * ring_wu + 0.5);
        int why, wa;
        Rec *q = eval_point(e, qx, qy, (rec->flags & RF_PLAN) ? rec->extra : NULL, 0, 0, 0, 0, &why, &wa);
        int ok = q && q->covered && q->max_ok && q->chain->n == rec->chain->n;
        if (ok) n = n + 1;
        if (!ok && q) {
            why = W_NONE; wa = 0;
            if (q->uncovered->n > 0) { why = W_OVERLAP; wa = q->rays->v[q->uncovered->v[0] - 1]->X; }
            if (why == W_NONE && q->chain->n != rec->chain->n) why = W_CHAIN;
        }
        res[k].x = qx; res[k].y = qy; res[k].ok = ok;
        if (ok) { res[k].why = W_NONE; res[k].why_arg = 0; }
        else if (why == W_NONE) { res[k].why = W_QMARK; res[k].why_arg = 0; }
        else { res[k].why = why; res[k].why_arg = wa; }
    }
    *out = res;
    return n;
}
static double leeway(Ev *e, Rec *rec, double ring_wu, LeePt **out) { PT_ENTER(C_pt_leeway_t); if (pt_mine_) t_pf->cnt[C_pt_leeway_n] += 1; PB(P_leeway); PCC_IN(e, PO_POST, pcc_rdeg(rec)); double r_ = leeway__p(e, rec, ring_wu, out); PCC_OUT(e); PE(); PT_LEAVE(C_pt_leeway_t); return r_; }

/* PT2_FAVOR_BLOCKER_PLACE (Nov 24, Andrew's yes): blocker_place as the
 * Lua. bp_tier from the record's friendly blocker pills (its planned pill
 * drops and the placed friendly pills on its chain pills' rays) within
 * BLOCKER_NEAR_SQ squares of A; wall_far the largest floored distance from
 * a planned wall to the firing square. */
#define BLOCKER_NEAR_SQ 2.0
static void blocker_place__p(Ev *e, Rec *fin) {
    if (!e->fbp_on) return;
    Pill *A = PI(e, e->A);
    int any = 0, far = 0;
    double lim = BLOCKER_NEAR_SQ * BLOCKER_NEAR_SQ;
    double fmx = floor(fin->px / 256), fmy = floor(fin->py / 256);
    double wf = 0;
    if (fin->plan) {
        for (int i = 0; i < fin->plan->n; i++) {
            PlanE *q = &fin->plan->v[i];
            if (q->kind_pill) {
                double dx = q->mx - A->mx, dy = q->my - A->my;
                any = 1;
                if (dx * dx + dy * dy > lim) far = 1;
            } else {
                double dx = q->mx - fmx, dy = q->my - fmy;
                double d = floor(sqrt(dx * dx + dy * dy));
                if (d > wf) wf = d;
            }
        }
    }
    if (fin->chain) {
        for (int c = 0; c < fin->chain->n; c++) {
            int i = fin->rays ? ri_of(fin, fin->chain->v[c]) : 0;
            if (!i) continue;
            Ray *r = fin->rays->v[i - 1];
            for (int k = 0; k < r->n_block; k++) {
                Blk *b = r->blk[k];
                if (b->kind != BK_ALLY_PILL) continue;
                double bx = (double)(b->sq % 256), by = floor((double)b->sq / 256);
                double dx = bx - A->mx, dy = by - A->my;
                any = 1;
                if (dx * dx + dy * dy > lim) far = 1;
            }
        }
    }
    if (e->carried_pills > 0) fin->bp_tier = !any ? 2 : (far ? 1 : 0);
    else fin->bp_tier = far ? 1 : 0;
    fin->wall_far = wf;
    fin->flags |= RF_FBP;
}
static void blocker_place(Ev *e, Rec *fin) { PB(P_blocker_place); blocker_place__p(e, fin); PE(); }

/* ── Score and rank ─────────────────────────────────────────────────── */
static void score_of__p(Ev *e, Rec *fin) {
    fin->n_built = fin->plan->n;
    fin->blk = (e->own_pill_rank && fin->ally_cover) ? 2 : 1;
    fin->score = fin->base + fin->n_built * e->build_cost;
    fin->flags |= RF_SCORED;
    aim_nb(e, fin);
    blocker_place(e, fin);
    if (e->swb && fin->safe) start_check(e, fin);
}
static void score_of(Ev *e, Rec *fin) { PT_ENTER(C_pt_score_of_t); PB(P_score_of); PCC_IN(e, PO_POST, pcc_rdeg(fin)); score_of__p(e, fin); PCC_OUT(e); PE(); PT_LEAVE(C_pt_score_of_t); }

static void carry(Rec *fin, const Rec *rec) {
    fin->deg = rec->deg; fin->cx = rec->cx; fin->cy = rec->cy; fin->mx = rec->mx; fin->my = rec->my;
    fin->radius = rec->radius;
    fin->base = rec->base;
    fin->flags |= RF_POS | RF_BASE;
}

/* OLD.better(a, b, cap, band) */
static int old_better(Ev *e, const Rec *a, const Rec *b) {
    if (a->safe != b->safe) return a->safe;
    if (a->kills != b->kills) return a->kills > b->kills;
    if (e->has_band && e->band > 0) {
        double sa = a->score, sb = b->score;
        double ta = (a->flags & RF_BAND) ? a->tier_min : sa;
        double tb = (b->flags & RF_BAND) ? b->tier_min : sb;
        double m = sa;
        if (sb < m) m = sb;
        if (ta < m) m = ta;
        if (tb < m) m = tb;
        int ia = sa <= m + e->band, ib = sb <= m + e->band;
        if (ia != ib) return ia;
        if (!ia && sa != sb) return sa < sb;
    }
    if (a->kills >= 2 && a->depth != b->depth) return a->depth > b->depth;
    if (a->blk != b->blk) return a->blk > b->blk;
    if (a->kills >= 2 && a->score != b->score) return a->score < b->score;
    double cap = e->has_leeway_min ? e->leeway_min : 8;
    double la = dmin((a->flags & RF_LEEWAY) ? a->leeway : -1, cap);
    double lb = dmin((b->flags & RF_LEEWAY) ? b->leeway : -1, cap);
    if (la != lb) return la > lb;
    return a->score < b->score;
}

/* M.better(a, b, cap, band, pec, swb, no_s0, far, inp) */
static int better(Ev *e, const Rec *a, const Rec *b, int no_s0) {
    int keys = a->safe == b->safe && a->kills == b->kills;
    /* PT2_QUICK_SIDE_FIRST: the place keys only when both are in the band */
    if (keys && e->qsf && e->has_band && e->band > 0) {
        double sa = a->score, sb = b->score;
        double m = sa;
        if (sb < m) m = sb;
        double ta = (a->flags & RF_BAND) ? a->tier_min : sa;
        double tb = (b->flags & RF_BAND) ? b->tier_min : sb;
        if (ta < m) m = ta;
        if (tb < m) m = tb;
        if (e->has_cmpf && e->cmpf < m) m = e->cmpf;
        keys = sa <= m + e->band && sb <= m + e->band;
    }
    if (keys) {
        double ta = (a->flags & RF_FBP) ? a->bp_tier : 0, tb = (b->flags & RF_FBP) ? b->bp_tier : 0;
        if (ta != tb) return ta < tb;
        double wa = (a->flags & RF_FBP) ? a->wall_far : 0, wb = (b->flags & RF_FBP) ? b->wall_far : 0;
        if (wa != wb) return wa < wb;
        int na = (a->flags & RF_AIMNB) ? a->aimnb : 0, nb = (b->flags & RF_AIMNB) ? b->aimnb : 0;
        if (na != nb) return nb;
        if (e->far) {
            double ra = (a->flags & RF_POS) ? a->radius : 0, rb = (b->flags & RF_POS) ? b->radius : 0;
            if (ra != rb) return ra > rb;
        }
    }
    if ((e->pec || e->swb) && e->has_band && e->band > 0 && a->safe == b->safe && a->kills == b->kills) {
        double sa = a->score, sb = b->score;
        double m = sa;
        if (sb < m) m = sb;
        double ta = (a->flags & RF_BAND) ? a->tier_min : sa;
        double tb = (b->flags & RF_BAND) ? b->tier_min : sb;
        if (ta < m) m = ta;
        if (tb < m) m = tb;
        if (sa <= m + e->band && sb <= m + e->band) {
            if (e->pec) {
                double na = (a->flags & RF_SCORED) ? a->n_built : 0, nb = (b->flags & RF_SCORED) ? b->n_built : 0;
                if (na != nb) return na < nb;
            }
            if (e->swb) {
                int ga = (a->flags & RF_START) ? a->start_now : 0, gb = (b->flags & RF_START) ? b->start_now : 0;
                if (ga != gb) return ga;
            }
        }
    }
    if (old_better(e, a, b)) return 1;
    if (old_better(e, b, a)) return 0;
    if (no_s0) return 0;
    /* PT2_MIRROR_SAFE_TIE: nearer the tank, then north (smaller py) */
    if (e->mtie) {   /* px, py: every record has them (push_rec) */
        if (e->has_prev) {
            int pa = a->px == e->prev_px && a->py == e->prev_py;
            int pb = b->px == e->prev_px && b->py == e->prev_py;
            if (pa != pb) return pa;
        }
        if (e->has_tank) {
            double ax = a->px - e->tank_wx, ay = a->py - e->tank_wy;
            double bx = b->px - e->tank_wx, by = b->py - e->tank_wy;
            double d2a = ax * ax + ay * ay, d2b = bx * bx + by * by;
            if (d2a != d2b) return d2a < d2b;
        }
        if (a->py != b->py) return a->py < b->py;
        double ga = (a->flags & RF_POS) ? a->deg : 0, gb = (b->flags & RF_POS) ? b->deg : 0;
        double ma = ga < 360 - ga ? ga : 360 - ga, mb = gb < 360 - gb ? gb : 360 - gb;
        if (ma != mb) return ma < mb;
    }
    double da = (a->flags & RF_POS) ? a->deg : 0, db = (b->flags & RF_POS) ? b->deg : 0;
    if (da != db) return da < db;
    return ((a->flags & RF_POS) ? a->radius : 0) > ((b->flags & RF_POS) ? b->radius : 0);
}
static int better_lt(void *cx, void *a, void *b) { return better((Ev *)cx, (Rec *)a, (Rec *)b, 0); }

static void set_band(Ev *e, Rec **sc, int n) {
    if (!e->has_band || !(e->band > 0)) return;
    double kmin[64]; int ksafe[64]; double kkills[64]; int nk = 0;
    for (int i = 1; i <= n; i++) {
        Rec *r = sc[i];
        int j;
        for (j = 0; j < nk; j++) if (ksafe[j] == r->safe && kkills[j] == r->kills) break;
        if (j == nk) {
            if (nk >= 64) luaL_error(e->L, "gh_pt2_v2: too many tiers");
            ksafe[nk] = r->safe; kkills[nk] = r->kills; kmin[nk] = r->score; nk++;
        } else if (r->score < kmin[j]) kmin[j] = r->score;
    }
    for (int i = 1; i <= n; i++) {
        Rec *r = sc[i];
        for (int j = 0; j < nk; j++) {
            if (ksafe[j] == r->safe && kkills[j] == r->kills) {
                r->tier_min = kmin[j];
                r->in_band = r->score <= r->tier_min + e->band;
                r->flags |= RF_BAND;
                break;
            }
        }
    }
}

static void rerank__p(Ev *e) {
    set_band(e, e->scored, e->nscored);
    lsort(e->L, (void **)e->scored, e->nscored, better_lt, e);
}
static void rerank(Ev *e) { PT_ENTER(C_pt_rerank_t); PB(P_rerank); rerank__p(e); PE(); PT_LEAVE(C_pt_rerank_t); }

static int pre_rank(void *cx, void *pa, void *pb) {
    (void)cx;
    const Rec *a = (const Rec *)pa, *b = (const Rec *)pb;
    if (a->kills != b->kills) return a->kills > b->kills;
    if (a->covered != b->covered) return a->covered;
    if (a->base != b->base) return a->base < b->base;
    return ((a->flags & RF_POS) ? a->deg : 0) < ((b->flags & RF_POS) ? b->deg : 0);
}

/* ── Hold point ─────────────────────────────────────────────────────── */
static int hold_safe__p(Ev *e, Rec *b, double hx, double hy, int *why_pill) {
    double pr = e->pill_range + e->range_margin;
    Ray scratch;
    for (int i = 0; i < e->hostile->n; i++) {
        int p = e->hostile->v[i];
        Pill *P = PI(e, p);
        double sx = P->mx * 256 + 128, sy = P->my * 256 + 128;
        double dx = sx - hx, dy = sy - hy;
        if (dx * dx + dy * dy <= pr * pr) {
            int ci = in_chain(b->chain, p);
            double bar;
            if (p == e->A && e->finish) bar = 0;
            else if (p == e->A && !b->chain_mode) bar = e->bar_single;
            else if (ci) bar = e->bar_chain;
            else bar = e->bar_other;
            Ray *r = cast(e, e->arp, sx, sy, hx, hy, e->pill_len, NULL, 0, &scratch);
            int linked = e->link_covers && ci && r->link != 0 && ci < b->chain->n
                         && r->link == b->chain->v[ci]
                         && !(e->link_clear_front && link_cut(e, r->front));
            if (r->tank && !linked && r->cover < bar) { *why_pill = p; return 0; }
        }
    }
    return 1;
}
static int hold_safe(Ev *e, Rec *b, double hx, double hy, int *why_pill) { PB(P_hold_safe); int r_ = hold_safe__p(e, b, hx, hy, why_pill); PE(); return r_; }

static Hold *hold_point__p(Ev *e, Rec *b) {
    double ux = sin(b->deg * PT2_LUA_RAD), uy = -cos(b->deg * PT2_LUA_RAD);
    double d0 = e->approach_offset;
    double dmax = d0 + (e->pill_range + e->range_margin) / 256;
    int first_why = 0;
    double d = d0;
    Hold *h = NEW(e, Hold);
    while (d <= dmax + 1e-6) {
        double fx = b->cx + ux * d, fy = b->cy + uy * d;
        double mx = floor(fx), my = floor(fy);
        if (in_map(e, mx, my) && stay_in(e, mx, my) && standable(e, mx, my)) {
            int wp = 0;
            if (hold_safe(e, b, floor(fx * 256), floor(fy * 256), &wp)) {
                h->fx = fx; h->fy = fy; h->d = d; h->safe = 1; h->why_pill = 0;
                return h;
            }
            if (!first_why) first_why = wp;
        }
        d = d + 64.0 / 256.0;
    }
    h->fx = b->cx + ux * d0; h->fy = b->cy + uy * d0; h->d = d0; h->safe = 0;
    h->why_pill = first_why;
    return h;
}
static Hold *hold_point(Ev *e, Rec *b) { PT_ENTER(C_pt_hold_t); PB(P_hold_point); PCC_IN(e, PO_POST, pcc_rdeg(b)); Hold * r_ = hold_point__p(e, b); PCC_OUT(e); PE(); PT_LEAVE(C_pt_hold_t); return r_; }

/* ── Output ─────────────────────────────────────────────────────────── */
/* An object goes out once per output; later places get the same table. */
static int tm_mget(Ev *e, Memo *m);
static void tm_mput(Ev *e, Memo *m);
static int memo_get__p(Ev *e, Memo *m) {
    if (m->memo < 0) return tm_mget(e, m);
    if (!m->memo || m->mg != e->c->mgen) return 0;
    lua_rawgeti(e->L, S_MEMO, m->memo);
    return 1;
}
static int memo_get(Ev *e, Memo *m) { PB(P_memo_get); int r_ = memo_get__p(e, m); PE(); return r_; }
static int s_memo_n;
static void memo_put__p(Ev *e, Memo *m) {
    if (m->memo < 0) { tm_mput(e, m); return; }
    lua_State *L = e->L;
    int k = (int)lua_objlen(L, S_MEMO) + 1;
    lua_pushvalue(L, -1);
    lua_rawseti(L, S_MEMO, k);
    m->memo = k; m->mg = e->c->mgen;
}
static void memo_put(Ev *e, Memo *m) { PB(P_memo_put); memo_put__p(e, m); PE(); }

static void setnum(lua_State *L, const char *k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); }
static void setbool(lua_State *L, const char *k, int v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); }

static void push_plist(Ev *e, PList *l) {
    lua_State *L = e->L;
    if (memo_get(e, &l->m)) return;
    lua_createtable(L, l->n, 0);
    for (int i = 0; i < l->n; i++) { push_pill(e, l->v[i]); lua_rawseti(L, -2, i + 1); }
    memo_put(e, &l->m);
}

static void push_in_chain(Ev *e, PList *chain) {
    lua_State *L = e->L;
    if (memo_get(e, &chain->m_ic)) return;
    lua_createtable(L, 0, chain->n);
    for (int i = 0; i < chain->n; i++) {
        push_pill(e, chain->v[i]);
        lua_pushinteger(L, i + 1);
        lua_rawset(L, -3);
    }
    memo_put(e, &chain->m_ic);
}

static void push_ri(Ev *e, Rec *r) {
    lua_State *L = e->L;
    if (memo_get(e, &r->m_ri)) return;
    lua_createtable(L, 0, r->T->n);
    for (int i = 0; i < r->T->n; i++) {
        push_pill(e, r->T->v[i]);
        lua_pushinteger(L, i + 1);
        lua_rawset(L, -3);
    }
    memo_put(e, &r->m_ri);
}

static void push_lane(Ev *e, Lane *l) {
    lua_State *L = e->L;
    if (!l) { lua_pushnil(L); return; }
    if (memo_get(e, &l->m)) return;
    lua_createtable(L, l->n, 0);
    for (int i = 0; i < l->n; i++) { lua_pushnumber(L, (double)l->v[i]); lua_rawseti(L, -2, i + 1); }
    memo_put(e, &l->m);
}

static void push_aims(Ev *e, Aims *a) {
    lua_State *L = e->L;
    if (memo_get(e, &a->m)) return;
    lua_createtable(L, a->n, 0);
    for (int i = 0; i < a->n; i++) { lua_pushinteger(L, a->v[i]); lua_rawseti(L, -2, i + 1); }
    memo_put(e, &a->m);
}

static void push_lanes(Ev *e, Lanes *ls) {
    lua_State *L = e->L;
    if (memo_get(e, &ls->m)) return;
    lua_createtable(L, 0, ls->n);
    for (int i = 0; i < ls->n; i++) {
        if (!ls->ln[i]) continue;
        push_lane(e, ls->ln[i]);
        lua_rawseti(L, -2, ls->ai[i]);
    }
    memo_put(e, &ls->m);
}

static void push_extra(Ev *e, Extra *x) {
    lua_State *L = e->L;
    if (memo_get(e, &x->m)) return;
    lua_createtable(L, 0, x->n);
    for (int i = 0; i < x->n; i++) {
        lua_pushnumber(L, (double)x->sq[i]);
        lua_pushnumber(L, x->shots[i]);
        lua_rawset(L, -3);
    }
    memo_put(e, &x->m);
}

static void push_blk(Ev *e, Blk *b) {
    lua_State *L = e->L;
    if (memo_get(e, &b->m)) return;
    lua_createtable(L, 0, 5);
    setnum(L, "sq", (double)b->sq);
    setnum(L, "shots", b->shots);
    lua_pushstring(L, s_bk_name[b->kind]); lua_setfield(L, -2, "kind");
    setnum(L, "t", b->t);
    if (b->pill) { push_pill(e, b->pill); lua_setfield(L, -2, "pill"); }
    memo_put(e, &b->m);
}

static void push_ray(Ev *e, Ray *r) {
    lua_State *L = e->L;
    if (memo_get(e, &r->m)) return;
    lua_createtable(L, 0, 24);
    memo_put(e, &r->m);
    Ray *b = r->src ? r->src : r;
    setnum(L, "angle", r->angle);
    lua_pushstring(L, r->tank ? "tank" : "reach"); lua_setfield(L, -2, "hit");
    setnum(L, "t", r->t);
    if (r->link) {
        push_pill(e, r->link); lua_setfield(L, -2, "link");
        setnum(L, "link_t", r->link_t);
    }
    setnum(L, "cover", r->cover);
    setnum(L, "front", r->front);
    if (!memo_get(e, &b->m_sq)) {
        lua_createtable(L, r->n_sq, 0);
        for (int i = 0; i < r->n_sq; i++) { lua_pushnumber(L, (double)r->sq[i]); lua_rawseti(L, -2, i + 1); }
        memo_put(e, &b->m_sq);
    }
    lua_setfield(L, -2, "sq");
    if (!memo_get(e, &b->m_sqt)) {
        lua_createtable(L, r->n_sq, 0);
        for (int i = 0; i < r->n_sq; i++) { lua_pushnumber(L, r->sq_t[i]); lua_rawseti(L, -2, i + 1); }
        memo_put(e, &b->m_sqt);
    }
    lua_setfield(L, -2, "sq_t");
    Ray *bo = r->own_blk ? r : b;
    if (!memo_get(e, &bo->m_bl)) {
        lua_createtable(L, r->n_block, 0);
        for (int i = 0; i < r->n_block; i++) { push_blk(e, r->blk[i]); lua_rawseti(L, -2, i + 1); }
        memo_put(e, &bo->m_bl);
    }
    lua_setfield(L, -2, "block");
    setnum(L, "n_sq", r->n_sq);
    setnum(L, "n_block", r->n_block);
    setnum(L, "end_x", r->end_x);
    setnum(L, "end_y", r->end_y);
    if (r->X) { push_pill(e, r->X); lua_setfield(L, -2, "X"); }
    if (r->src) {
        setbool(L, "cut_blk", r->cut_blk);
        setbool(L, "cut_front", r->cut_front);
        setbool(L, "cut", r->cut);
    }
    if (r->has_bar) {
        setnum(L, "bar", r->bar);
        setbool(L, "link_cover", r->link_cover);
        setbool(L, "ok", r->ok);
    }
}

static void push_raylist(Ev *e, RayList *rl) {
    lua_State *L = e->L;
    if (memo_get(e, &rl->m)) return;
    lua_createtable(L, rl->n, 0);
    memo_put(e, &rl->m);
    for (int i = 0; i < rl->n; i++) { push_ray(e, rl->v[i]); lua_rawseti(L, -2, i + 1); }
}

static void push_pill_name(Ev *e, int p) {
    lua_State *L = e->L;
    lua_pushvalue(L, S_PILL_NAME);
    lua_pushvalue(L, S_INP);
    push_pill(e, p);
    PLC(P_cb_pill_name, L, 2, 1);
}

static void push_why(Ev *e, int why, int arg) {
    lua_State *L = e->L;
    switch (why) {
    case W_A_OUT: lua_pushstring(L, "A_OUT_OF_RANGE"); break;
    case W_OUTGOING: lua_pushfstring(L, "OUTGOING:%s", s_ts_name[arg]); break;
    case W_OVERLAP:
        lua_pushstring(L, "OVERLAP:");
        push_pill_name(e, arg);
        lua_concat(L, 2);
        break;
    case W_CHAIN: lua_pushstring(L, "CHAIN"); break;
    case W_QMARK: lua_pushstring(L, "?"); break;
    case W_CANT: lua_pushstring(L, "CANT"); break;
    default: lua_pushnil(L); break;
    }
}

static void push_plansq(Ev *e, PlanSq *pl, int n) {
    lua_State *L = e->L;
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) {
        lua_createtable(L, 0, 3);
        setnum(L, "mx", pl[i].mx); setnum(L, "my", pl[i].my); setnum(L, "shots", pl[i].shots);
        lua_rawseti(L, -2, i + 1);
    }
}

static void push_plan(Ev *e, Plan *p) {
    lua_State *L = e->L;
    if (memo_get(e, &p->m)) return;
    lua_createtable(L, p->n, 0);
    memo_put(e, &p->m);
    for (int i = 0; i < p->n; i++) {
        PlanE *pe = &p->v[i];
        lua_createtable(L, 0, 5);
        setnum(L, "sq", (double)pe->sq); setnum(L, "mx", pe->mx); setnum(L, "my", pe->my);
        setnum(L, "shots", pe->shots);
        lua_pushstring(L, pe->kind_pill ? "pill" : "wall"); lua_setfield(L, -2, "kind");
        lua_rawseti(L, -2, i + 1);
    }
}

static void push_rec__p(Ev *e, Rec *r) {
    lua_State *L = e->L;
    if (memo_get(e, &r->m)) return;
    lua_createtable(L, 0, 56);
    memo_put(e, &r->m);
    setnum(L, "px", r->px); setnum(L, "py", r->py); setnum(L, "nudge_wu", r->nudge_wu);
    push_plist(e, r->T); lua_setfield(L, -2, "T");
    push_raylist(e, r->rays); lua_setfield(L, -2, "rays");
    push_ri(e, r); lua_setfield(L, -2, "ri");
    push_plist(e, r->chain); lua_setfield(L, -2, "chain");
    push_in_chain(e, r->chain); lua_setfield(L, -2, "in_chain");
    setbool(L, "chain_mode", r->chain_mode);
    setnum(L, "aim_idx", r->aim_idx);
    push_lane(e, r->lane); lua_setfield(L, -2, "lane");
    push_aims(e, r->clear); lua_setfield(L, -2, "clear_aims");
    push_lanes(e, r->lanes); lua_setfield(L, -2, "lanes");
    setnum(L, "aims_done", r->aims_done);
    if (r->flags & RF_EXTRA_IN) { push_extra(e, r->extra_in); lua_setfield(L, -2, "extra_in"); }
    setbool(L, "covered", r->covered);
    if (!memo_get(e, &r->uncovered->m)) {
        lua_createtable(L, r->uncovered->n, 0);
        for (int i = 0; i < r->uncovered->n; i++) { lua_pushinteger(L, r->uncovered->v[i]); lua_rawseti(L, -2, i + 1); }
        memo_put(e, &r->uncovered->m);
    }
    lua_setfield(L, -2, "uncovered");
    setbool(L, "safe", r->safe); setbool(L, "max_ok", r->max_ok);
    setnum(L, "kills", r->kills);
    setbool(L, "ally_cover", r->ally_cover);
    setnum(L, "need", r->need); setnum(L, "have", r->have); setnum(L, "depth", r->depth);
    setbool(L, "finish", r->finish);
    if (r->flags & RF_OMXY) { setnum(L, "omx", r->omx); setnum(L, "omy", r->omy); }
    if (r->flags & RF_POS) {
        setnum(L, "deg", r->deg); setnum(L, "cx", r->cx); setnum(L, "cy", r->cy);
        setnum(L, "mx", r->mx); setnum(L, "my", r->my); setnum(L, "radius", r->radius);
    }
    if (r->flags & RF_BASE) setnum(L, "base", r->base);
    if (r->flags & RF_PLAN) {
        push_plan(e, r->plan); lua_setfield(L, -2, "plan");
        push_extra(e, r->extra); lua_setfield(L, -2, "extra");
    }
    if (r->flags & RF_KMAX) setnum(L, "kmax", r->kmax);
    if (r->flags & RF_SCORED) {
        setnum(L, "n_built", r->n_built); setnum(L, "blk", r->blk); setnum(L, "score", r->score);
    }
    if (r->flags & RF_UNSEARCH) setbool(L, "unsearched", 1);
    if (r->flags & RF_AIMNB) setbool(L, "aimnb", r->aimnb);
    if (r->flags & RF_FBP) { setnum(L, "bp_tier", r->bp_tier); setnum(L, "wall_far", r->wall_far); }
    if (r->flags & RF_BAND) { setnum(L, "tier_min", r->tier_min); setbool(L, "in_band", r->in_band); }
    if (r->flags & RF_LEEWAY) {
        setnum(L, "leeway", r->leeway);
        lua_createtable(L, 8, 0);
        for (int k = 0; k < 8; k++) {
            LeePt *q = &r->lpts[k];
            lua_createtable(L, 0, 4);
            setnum(L, "x", q->x); setnum(L, "y", q->y); setbool(L, "ok", q->ok);
            if (!q->ok) { push_why(e, q->why, q->why_arg); lua_setfield(L, -2, "why"); }
            lua_rawseti(L, -2, k + 1);
        }
        lua_setfield(L, -2, "leeway_pts");
    }
    if (r->flags & RF_WHYUNSAFE) { lua_pushstring(L, "LEEWAY"); lua_setfield(L, -2, "why_unsafe"); }
    if (r->flags & RF_START) {
        setbool(L, "start_now", r->start_now);
        setnum(L, "exposure", r->exposure);
        setnum(L, "shells_through", r->shells_through);
        if (r->start_why) { lua_pushstring(L, s_start_why[r->start_why]); lua_setfield(L, -2, "start_why"); }
        if (r->has_sp) {
            lua_createtable(L, r->n_sp, 0);
            for (int i = 0; i < r->n_sp; i++) {
                StartPill *sp = &r->sp[i];
                lua_createtable(L, 0, 4);
                setnum(L, "mx", sp->mx); setnum(L, "my", sp->my); setnum(L, "cover_now", sp->cover_now);
                push_plansq(e, sp->pl, sp->np); lua_setfield(L, -2, "planned");
                lua_rawseti(L, -2, i + 1);
            }
            lua_setfield(L, -2, "start_pills");
        }
        if (r->has_sc) {
            lua_createtable(L, r->n_sc, 0);
            for (int i = 0; i < r->n_sc; i++) {
                StartLink *sc = &r->sc[i];
                lua_createtable(L, 0, 6);
                setnum(L, "mx", sc->mx); setnum(L, "my", sc->my); setnum(L, "cover_now", sc->cover_now);
                if (sc->has_to) setnum(L, "to", sc->to);
                if (sc->np >= 0) { push_plansq(e, sc->pl, sc->np); lua_setfield(L, -2, "planned"); }
                if (sc->has_count) setbool(L, "count", sc->count);
                lua_rawseti(L, -2, i + 1);
            }
            lua_setfield(L, -2, "start_chain");
        }
    }
    if (r->flags & RF_HOLD) {
        Hold *h = r->hold;
        lua_createtable(L, 0, 5);
        setnum(L, "fx", h->fx); setnum(L, "fy", h->fy); setnum(L, "d", h->d);
        setbool(L, "safe", h->safe);
        if (!h->safe) {
            if (h->why_pill) push_pill_name(e, h->why_pill); else lua_pushstring(L, "no_square");
            lua_setfield(L, -2, "why");
        }
        lua_setfield(L, -2, "hold");
    }
    if ((r->flags & RF_XCOVER) && r->n_xc > 0) {
        lua_createtable(L, r->n_xc, 0);
        for (int i = 0; i < r->n_xc; i++) {
            XWall *w = &r->xc[i];
            lua_createtable(L, 0, 5);
            setnum(L, "sq", (double)w->sq); setnum(L, "mx", w->mx); setnum(L, "my", w->my);
            setnum(L, "shots", w->shots);
            lua_pushstring(L, "wall"); lua_setfield(L, -2, "kind");
            lua_rawseti(L, -2, i + 1);
        }
        lua_setfield(L, -2, "extra_cover");
    }
}
static void push_rec(Ev *e, Rec *r) { PB(P_push_rec); push_rec__p(e, r); PE(); }

/* ── Setup ──────────────────────────────────────────────────────────── */
static int std_list(lua_State *L, int t, const char *k, double *v, int max, int *n) {
    lua_getfield(L, t, k);
    int ok = lua_istable(L, -1);
    if (ok) {
        int lt = lua_gettop(L);
        lua_getfield(L, lt, "n");
        ok = lua_type(L, -1) == LUA_TNUMBER;
        double c = ok ? lua_tonumber(L, -1) : 0;
        lua_pop(L, 1);
        if (!ok || c < 0 || c > max || c != floor(c)) ok = 0;
        for (int i = 0; ok && i < (int)c; i++) {
            lua_rawgeti(L, lt, i + 1);
            if (lua_isnil(L, -1)) v[i] = NAN;
            else if (lua_type(L, -1) == LUA_TNUMBER) v[i] = lua_tonumber(L, -1);
            else ok = 0;
            lua_pop(L, 1);
        }
        if (ok) *n = (int)c;
    }
    lua_pop(L, 1);
    return ok;
}

/* inp.c_std (as gh_pt2_old.c std_setup) */
static void std_setup__p(Ev *e) {
    lua_State *L = e->L;
    int t0 = lua_gettop(L);
    e->n_map = e->n_stay = e->n_std = e->n_bld = 0;
    lua_getfield(L, S_INP, "c_std");
    if (!lua_istable(L, -1)) { lua_settop(L, t0); return; }
    int t = lua_gettop(L);
    double cost[PT2_TT_N], wt[PT2_STD_LIST];
    int nw = 0;
    for (int i = 0; i < PT2_TT_N; i++) cost[i] = 9999;
    int ok_std = 0;
    lua_getfield(L, t, "cost");
    if (lua_istable(L, -1)) {
        int ct = lua_gettop(L);
        ok_std = 1;
        lua_pushnil(L);
        while (lua_next(L, ct) != 0) {
            if (lua_type(L, -2) != LUA_TNUMBER || lua_type(L, -1) != LUA_TNUMBER) ok_std = 0;
            else {
                double k = lua_tonumber(L, -2);
                if (k < 0 || k >= PT2_TT_N || k != floor(k)) ok_std = 0;
                else cost[(int)k] = lua_tonumber(L, -1);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (ok_std) ok_std = std_list(L, t, "water", wt, PT2_STD_LIST, &nw);
    if (ok_std) {
        for (int i = 0; i < PT2_TT_N; i++) {
            int w = 0;
            for (int j = 0; j < nw; j++) if ((double)i == wt[j]) w = 1;
            e->std_ok[i] = !(cost[i] >= 9999) && !w;
        }
    }
    int ok_bld = std_list(L, t, "nobuild", e->nb, PT2_STD_LIST, &e->nb_n);
    lua_getfield(L, t, "no_builder");
    e->no_builder = lua_toboolean(L, -1);
    lua_pop(L, 1);
    int ok_stay = 1;
    e->st_n = 0;
    lua_getfield(L, t, "rects");
    if (lua_istable(L, -1)) {
        int rt = lua_gettop(L);
        for (int i = 1; ok_stay; i++) {
            lua_rawgeti(L, rt, i);
            if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
            if (!lua_istable(L, -1) || e->st_n >= PT2_STAY_MAX) ok_stay = 0;
            for (int j = 0; ok_stay && j < 4; j++) {
                lua_rawgeti(L, -1, j + 1);
                if (lua_type(L, -1) != LUA_TNUMBER) ok_stay = 0;
                else e->st_r[4 * e->st_n + j] = lua_tonumber(L, -1);
                lua_pop(L, 1);
            }
            if (ok_stay) e->st_n++;
            lua_pop(L, 1);
        }
    } else if (lua_toboolean(L, -1)) ok_stay = 0;
    lua_pop(L, 1);
    static const struct { const char *k; int slot; } fs[4] = {
        { "in_map", S_IN_MAP }, { "stay_in", S_STAY_IN },
        { "standable", S_STANDABLE }, { "buildable", S_BUILDABLE },
    };
    int on[4];
    for (int i = 0; i < 4; i++) {
        lua_getfield(L, t, fs[i].k);
        on[i] = !lua_isnil(L, -1) && lua_rawequal(L, -1, fs[i].slot);
        lua_pop(L, 1);
    }
    e->n_map = on[0];
    e->n_stay = on[1] && ok_stay;
    e->n_std = on[2] && ok_std;
    e->n_bld = on[3] && ok_bld;
    lua_settop(L, t0);
}
static void std_setup(Ev *e) { PB(P_std_setup); std_setup__p(e); PE(); }

static double getnum(lua_State *L, int t, const char *k, double def, int *has) {
    lua_getfield(L, t, k);
    int h = lua_type(L, -1) == LUA_TNUMBER;
    double v = h ? lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    if (has) *has = h;
    return v;
}

static int getbool(lua_State *L, int t, const char *k) {
    lua_getfield(L, t, k);
    int v = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return v;
}

static Pt2Ctx *get_ctx(lua_State *L) {
    lua_getfield(L, LUA_REGISTRYINDEX, "gh_pt2_v2_ctx");
    Pt2Ctx *c = (Pt2Ctx *)lua_touserdata(L, -1);
    lua_pop(L, 1);
    if (!c) luaL_error(L, "gh_pt2_v2: no ctx");
    return c;
}

static void dle_close_ctx(Pt2Ctx *c);
static int ctx_gc(lua_State *L) {
    Pt2Ctx *c = (Pt2Ctx *)lua_touserdata(L, 1);
    dle_close_ctx(c);
    free(c->tt_stamp); free(c->tt_val); free(c->po_stamp); free(c->po_val); free(c->ba_stamp);
    for (int i = 0; i < c->n_offs; i++) free(c->offs[i].o);
    free(c->offs);
    free(c->dm);
    memset(c, 0, sizeof(*c));
    return 0;
}

static void tm_job_free(Job *j);
static void job_watch_free(Job *j) {
    tm_job_free(j);
    pcc_free(j);
    free(j->dsnap); j->dsnap = NULL; j->dsnap_set = 0;
    free(j->dacc); j->dacc = NULL;
    free(j->rpm);
    j->rpm = NULL;
    j->rp_n = 0;
}

static int job_gc(lua_State *L) {
    Job *j = (Job *)lua_touserdata(L, 1);
    if (j->freed) return 0;
    dm_end(L, j);
    if (j->dm_zb > 0) { DmAgg *g = dm_agg(get_ctx(L)); if (g) g->zomb -= j->dm_zb; j->dm_zb = 0; }
    job_watch_free(j);
    ar_free(&j->ar);
    hm_free(&j->rays); hm_free(&j->sqm); hm_free(&j->sqf);
    free(j->pills); free(j->sqf_new);
    j->pills = NULL; j->sqf_new = NULL;
    ar_free(&j->par); hm_free(&j->pts); hm_free(&j->pls); hm_free(&j->flt); j->flt_gen++;
    dl_spar_free_all(j); free(j->spar); j->spar = NULL;
    free(j->dlb_bits); j->dlb_bits = NULL;
    j->freed = 1;
    return 0;
}

static int ev_gc(lua_State *L) {
    Ev *e = (Ev *)lua_touserdata(L, 1);
    /* PT2_V2_DOLL_SCRATCH_POISON (debug): a kept pointer into this arena
     * reads 0xA5 bytes after this (a wrong answer or a crash) */
    if (e->dl_poison) for (Chunk *c = e->ar.head; c; c = c->next) memset(c->data, 0xA5, c->cap);
    ar_free(&e->ar);
    free(e->rl_r); e->rl_r = NULL; hm_free(&e->rl_map);
    for (int i = 0; i < e->rl_nm; i++) hm_free(&e->rl_ms[i].m);
    free(e->rl_ms); e->rl_ms = NULL; e->rl_nm = e->rl_cm = 0; ar_free(&e->rl_tmp);
    hm_free(&e->reach); hm_free(&e->lgt); hm_free(&e->lgt_v); hm_free(&e->cwm);
    hm_free(&e->wsmask); hm_free(&e->wslane); hm_free(&e->wsseen);
    free(e->tm_ph); e->tm_ph = NULL; free(e->tm_bm); e->tm_bm = NULL;
    hm_free(&e->tm_rl); ar_free(&e->tm_tmp);
    return 0;
}

/* push a new job userdata (its uservalue: { pills, pidx }) */
static void job_new(lua_State *L) {
    Job *j = (Job *)lua_newuserdata(L, sizeof(Job));
    memset(j, 0, sizeof(*j));
    if (luaL_newmetatable(L, "gh_pt2_v2_job_mt")) {
        lua_pushcfunction(L, job_gc);
        lua_setfield(L, -2, "__gc");
    }
    lua_setmetatable(L, -2);
    lua_createtable(L, 2, 0);
    lua_newtable(L); lua_rawseti(L, -2, 1);
    lua_newtable(L); lua_rawseti(L, -2, 2);
    lua_setfenv(L, -2);
}

/* Each step: the map reads are cached for this step only. */
static void step_reads__p(Ev *e) {
    lua_State *L = e->L;
    Pt2Ctx *c = e->c;
    c->gen++;
    if (c->gen == 0) {
        memset(c->tt_stamp, 0, sizeof(uint32_t) * PT2_MAP_SQ);
        memset(c->po_stamp, 0, sizeof(uint32_t) * PT2_MAP_SQ);
        memset(c->ba_stamp, 0, sizeof(uint32_t) * PT2_MAP_SQ);
        c->gen = 1;
    }
    e->om_sent = 0;
    e->tt_hits = 0;
    e->bs_on = lua_toboolean(L, S_BASE_STOPS);
    e->ba_tab = lua_istable(L, S_BASE_AT);
    if (e->bs_on && e->ba_tab) {
        lua_pushnil(L);
        while (lua_next(L, S_BASE_AT) != 0) {
            lua_pop(L, 1);
            if (lua_type(L, -1) == LUA_TNUMBER) {
                double key = lua_tonumber(L, -1);
                if (key >= 0 && key < PT2_MAP_SQ && key == floor(key)) c->ba_stamp[(int)key] = c->gen;
            }
        }
    }
}
static void step_reads(Ev *e) { PB(P_step_reads); step_reads__p(e); PE(); }

static void step_end__p(Ev *e) {
    lua_State *L = e->L;
    sync_om(e);
    if (e->tt_hits > 0 && lua_toboolean(L, S_COUNT_READS)) {
        lua_pushvalue(L, S_COUNT_READS);
        lua_pushnumber(L, e->tt_hits);
        PLC(P_cb_count_reads, L, 1, 0);
    }
    e->tt_hits = 0;
}
static void step_end(Ev *e) { PB(P_step_end); step_end__p(e); PE(); }

static double rise_on(lua_State *L, int inp) {
    lua_getfield(L, inp, "start_anger_rise");
    if (!lua_isnil(L, -1)) { int v = lua_toboolean(L, -1); lua_pop(L, 1); return v; }
    lua_pop(L, 1);
    lua_getglobal(L, "package");
    int on = 1;
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "loaded");
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "constants");
            if (lua_istable(L, -1)) {
                lua_getfield(L, -1, "PT2_START_ANGER_RISE");
                if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) on = 0;
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return on;
}

static void ev_read_inp__p(Ev *e) {
    lua_State *L = e->L;
    e->radius = getnum(L, S_INP, "radius", 0, NULL);
    e->angle_step = getnum(L, S_INP, "angle_step", 2, NULL);
    e->approach_offset = getnum(L, S_INP, "approach_offset", 0, NULL);
    e->num_pill_blockers = getnum(L, S_INP, "num_pill_blockers", 0, NULL);
    e->pill_drop_shots = getnum(L, S_INP, "pill_drop_shots", 0, NULL);
    e->wall_shots = getnum(L, S_INP, "wall_shots", 0, NULL);
    e->build_max = getnum(L, S_INP, "build_max", 0, NULL);
    e->build_cost = getnum(L, S_INP, "build_cost", 0, NULL);
    e->bar_single = getnum(L, S_INP, "bar_single", 0, NULL);
    e->bar_chain = getnum(L, S_INP, "bar_chain", 0, NULL);
    {
        int h;
        double bo = getnum(L, S_INP, "bar_other", 0, &h);
        e->bar_other = h ? bo : e->wall_shots;
    }
    e->chains = getbool(L, S_INP, "chains");
    e->link_covers = getbool(L, S_INP, "link_covers");
    e->link_clear_front = getbool(L, S_INP, "link_clear_front");
    {
        lua_getfield(L, S_OLD, "link_cut");
        lua_pop(L, 1);
    }
    e->link_cut_min_shots = getnum(L, S_INP, "link_cut_min_shots", 0, NULL);
    e->leeway_on = getbool(L, S_INP, "leeway_on");
    e->own_pill_rank = getbool(L, S_INP, "own_pill_rank");
    e->orth_only = getbool(L, S_INP, "orth_only");
    e->aim_nudge = getbool(L, S_INP, "aim_nudge");
    e->keep_all = getbool(L, S_INP, "keep_all");
    e->team_dump = getbool(L, S_INP, "team_dump");
    e->dg_step = (int)getnum(L, S_INP, "dg_step", 0, NULL);
    e->dg_stagger = getbool(L, S_INP, "dg_stagger");
    e->dg_fine = getbool(L, S_INP, "dg_fine");
    e->dg_early = getbool(L, S_INP, "dg_early");
    e->dg_kcap = (int)getnum(L, S_INP, "dg_kcap", 0, NULL);
    e->dg_tries = (int)getnum(L, S_INP, "dg_tries", 0, NULL);
    e->dg_reuse = getbool(L, S_INP, "dg_reuse");
    e->dg_win = getnum(L, S_INP, "dg_win", 0, NULL);
    e->dg_center = getnum(L, S_INP, "dg_center", 0, NULL);
    e->dg_kcap_now = e->dg_kcap; e->dg_tries_now = e->dg_tries;
    e->max_chain = getnum(L, S_INP, "max_chain", 0, NULL);
    e->leeway_ring_wu = getnum(L, S_INP, "leeway_ring_wu", 0, NULL);
    e->leeway_top = getnum(L, S_INP, "leeway_top", 0, NULL);
    e->pill_range = getnum(L, S_INP, "pill_range", 0, NULL);
    e->range_margin = getnum(L, S_INP, "range_margin", 0, NULL);
    e->blocker_min_dist = getnum(L, S_INP, "blocker_min_dist", 0, NULL);
    e->nudge_step_wu = getnum(L, S_INP, "nudge_step_wu", 0, NULL);
    e->nudge_max_steps = getnum(L, S_INP, "nudge_max_steps", 0, NULL);
    e->leeway_min = getnum(L, S_INP, "leeway_min", 0, &e->has_leeway_min);
    e->band = getnum(L, S_INP, "travel_band", 0, &e->has_band);
    e->finish_max_anger = getnum(L, S_INP, "finish_max_anger", 0, &e->has_fma);
    e->finish_min_armour = getnum(L, S_INP, "finish_min_armour", 5, NULL);
    e->armour = getnum(L, S_INP, "armour", 0, &e->has_armour);
    e->pec = getbool(L, S_INP, "prefer_existing_cover");
    e->swb = getbool(L, S_INP, "start_while_building");
    e->aim_nb_on = getbool(L, S_INP, "aim_avoid_nb");
    e->fbp_on = getbool(L, S_INP, "favor_blocker_place");
    e->qsf = getbool(L, S_INP, "quick_side_first");
    e->mtie = getbool(L, S_INP, "mirror_tie");
    {
        int hx, hy;
        e->tank_wx = getnum(L, S_INP, "tank_wx", 0, &hx);
        e->tank_wy = getnum(L, S_INP, "tank_wy", 0, &hy);
        e->has_tank = hx && hy;
        e->prev_px = getnum(L, S_INP, "prev_px", 0, &hx);
        e->prev_py = getnum(L, S_INP, "prev_py", 0, &hy);
        e->has_prev = hx && hy;
    }
    e->carried_pills = getnum(L, S_INP, "carried_pills", 0, NULL);
    e->chains_only = getbool(L, S_INP, "chains_only");
    e->xcover_later = getbool(L, S_INP, "_xcover_later");
    e->extra_cover_walls = getnum(L, S_INP, "extra_cover_walls", 0, NULL);
    e->xcover_skip_pill_line = getbool(L, S_INP, "xcover_skip_pill_line");
    e->min_lane_brad = getnum(L, S_INP, "min_lane_brad", 0, NULL);
    e->anger_bump = getnum(L, S_INP, "anger_bump", 0.3333, NULL);
    e->pill_attack_ticks = getnum(L, S_INP, "pill_attack_ticks", 100, &e->has_pat);
    e->pill_attack_min_ticks = getnum(L, S_INP, "pill_attack_min_ticks", 6, &e->has_pamt);
    e->pill_angry_divisor = getnum(L, S_INP, "pill_angry_divisor", 2, &e->has_pad);
    e->pill_cooldown_ticks = getnum(L, S_INP, "pill_cooldown_ticks", 32, &e->has_pct);
    e->tank_reload = getnum(L, S_INP, "tank_reload", 13, &e->has_trl);
    e->env_speed = getnum(L, S_ENV, "shell_speed", 32, &e->has_env_speed);
    e->rise = (int)rise_on(L, S_INP);
    {
        int h;
        double ap = getnum(L, S_INP, "aim_points", 0, &h);
        e->aim9 = h && ap == 9;
        e->naims = e->aim9 ? 9 : 5;
    }
    e->wall_memo = getbool(L, S_INP, "wall_memo");
    e->wall_memo_max = getnum(L, S_INP, "wall_memo_max", 2000, NULL);
    e->has_clk = lua_toboolean(L, S_CLK);
    e->T_BUILDING = getnum(L, S_ENV, "T_BUILDING", NAN, NULL);
    e->T_HALFBUILD = getnum(L, S_ENV, "T_HALFBUILD", NAN, NULL);
    e->T_BOAT = getnum(L, S_ENV, "T_BOAT", NAN, NULL);
    e->T_FOREST = getnum(L, S_ENV, "T_FOREST", NAN, NULL);
    e->e_wall_shots = getnum(L, S_ENV, "wall_shots", 0, NULL);
    e->e_half_wall_shots = getnum(L, S_ENV, "half_wall_shots", 0, NULL);
    e->e_boat_shots = getnum(L, S_ENV, "boat_shots", 0, NULL);
    e->forest_transparent = getbool(L, S_ENV, "forest_transparent");
    e->sh_speed = getnum(L, S_ENV, "shell_speed", PT2_SHELL_SPEED, NULL);
    e->sh_add = getnum(L, S_ENV, "shell_start_add", PT2_START_ADD, NULL);
    e->sh_life = getnum(L, S_ENV, "shell_life", PT2_SHELL_LIFE, NULL);
    e->sh_hit_r = getnum(L, S_ENV, "tank_hit_r", PT2_TANK_HIT_R, NULL);
    e->pill_len = getnum(L, S_ENV, "pill_fire_len", PT2_PILL_FIRE_LEN, NULL);
    /* shell_range(env, len) for the tank and the pill */
    {
        double lt = life_ticks(e, PT2_TANK_FIRE_LEN), lp = life_ticks(e, e->pill_len);
        e->ts_life = lt;
        e->tsm_ok = 0;
        e->ts_s1 = (e->sh_add + 1) * e->sh_speed; e->ts_slast = (e->sh_add + lt) * e->sh_speed;
        e->ts_step = e->sh_speed; e->ts_hit = e->sh_hit_r;
        e->ps_s1 = (e->sh_add + 1) * e->sh_speed; e->ps_slast = (e->sh_add + lp) * e->sh_speed;
        e->ps_step = e->sh_speed; e->ps_hit = e->sh_hit_r;
    }
    e->ts_boats = getbool(L, S_ENV, "ts_boats");
    e->ts_nt = 0;
    lua_getfield(L, S_ENV, "ts_tanks");
    if (lua_istable(L, -1)) {
        int tl = lua_gettop(L);
        int nn = 0;
        for (;; nn++) {
            lua_rawgeti(L, tl, nn + 1);
            int isnil = lua_isnil(L, -1);
            if (!isnil) {
                if (nn >= 2 * PT2_TS_MAX_TANKS)
                    luaL_error(L, "gh_pt2_v2: env.ts_tanks has over %d numbers", 2 * PT2_TS_MAX_TANKS);
                e->ts_t[nn] = lua_tonumber(L, -1);
            }
            lua_pop(L, 1);
            if (isnil) break;
        }
        if (nn % 2 != 0) luaL_error(L, "gh_pt2_v2: env.ts_tanks has %d numbers", nn);
        e->ts_nt = nn / 2;
    }
    e->ts_wt = e->ts_t;
    e->ts_wn = e->ts_nt;
    lua_pop(L, 1);
    lua_getfield(L, S_INP, "ring_radii");
    e->nring = 0;
    if (lua_istable(L, -1)) {
        for (int i = 1;; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
            if (e->nring >= PT2_MAXRADII) luaL_error(L, "gh_pt2_v2: over %d ring radii", PT2_MAXRADII);
            e->ring[e->nring++] = lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    e->far = getbool(L, S_INP, "farthest_ring") && e->nring > 0;
    lua_getfield(L, S_INP, "radii_offsets");
    e->nradii = 0;
    if (lua_istable(L, -1)) {
        for (int i = 1;; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
            if (e->nradii >= PT2_MAXRADII) luaL_error(L, "gh_pt2_v2: over %d radii", PT2_MAXRADII);
            e->radii[e->nradii++] = lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
}
static void ev_read_inp(Ev *e) { PB(P_ev_read_inp); ev_read_inp__p(e); PE(); }

/* The slots of a step, from the state's table (fenv) */
static void slots_push__p(lua_State *L) {
    lua_settop(L, 2);
    lua_getfenv(L, S_ST);
    int t = lua_gettop(L);
    for (int i = S_INP; i <= S_TOP; i++) lua_rawgeti(L, t, i);
    lua_remove(L, t);
    if (lua_gettop(L) != S_TOP) luaL_error(L, "gh_pt2_v2: stack");
}
static void slots_push(lua_State *L) { PB(P_slots_push); slots_push__p(L); PE(); }

/* ── The slicer (M.slicer) ──────────────────────────────────────────── */
static double work_of(Ev *e) {
    return SLICE_W_CAST * (e->casts + e->casts_confirm) + SLICE_W_SHOT * e->n_shot
        + SLICE_W_NODE * (e->wall_nodes - e->memo_nodes) + SLICE_W_POINT * e->n_eval;
}

/* 1: stop here (the Lua's yield) */
static int unit_fn(Ev *e, double est, int has_est, int fin) {
    if (!e->sl_on) return 0;
    double wu = work_of(e);
    int si = (int)e->sl_slices;
    if (fin) { if (si < 64) e->sl_wu[si] = wu - e->sl_start; return 0; }
    if (has_est && !e->sl_has_budget) {
        double t = e->sl_ticks < 1 ? 1 : e->sl_ticks;
        double b = ceil(est / t);
        e->sl_budget = b < 1 ? 1 : b;
        e->sl_has_budget = 1;
    }
    if (e->sl_has_budget && wu - e->sl_last > e->sl_budget) e->sl_over += 1;
    e->sl_last = wu;
    if (!e->sl_has_budget || wu - e->sl_start < e->sl_budget || e->sl_slices >= e->sl_ticks) return 0;
    if (si < 64) e->sl_wu[si] = wu - e->sl_start;
    e->sl_start = wu;
    e->sl_slices += 1;
    return 1;
}

#define UNIT(n, est, has_est) do { \
        if (unit_fn(e, (est), (has_est), 0)) { e->pc = (n); step_end(e); return 0; } \
        case (n):; \
    } while (0)

static void vec_push(Ev *e, Rec ***v, int *n, int *cap, Rec *r) {
    if (*n + 1 >= *cap) {
        int nc = *cap ? *cap * 2 : 64;
        Rec **nv = NEWN(e, Rec *, nc);
        if (*n) memcpy(nv, *v, sizeof(Rec *) * (size_t)(*n + 1));
        *v = nv; *cap = nc;
    }
    (*v)[++(*n)] = r;
}

static void all_push(Ev *e, Rec *rec, Reject *rj) {
    if (e->nall >= e->capall) {
        int nc = e->capall ? e->capall * 2 : 256;
        AllE *na = NEWN(e, AllE, nc);
        if (e->nall) memcpy(na, e->all, sizeof(AllE) * (size_t)e->nall);
        e->all = na; e->capall = nc;
    }
    e->all[e->nall].rec = rec; e->all[e->nall].rej = rj; e->nall++;
}

static double kmin_of(Ev *e, double need) {
    if (need <= 0) return 0;
    return ceil(need / e->sb);
}

static int single_lt(void *cx, void *pa, void *pb) {
    (void)cx;
    const Rec *a = (const Rec *)pa, *b = (const Rec *)pb;
    int ha = (a->flags & RF_LB) != 0, hb = (b->flags & RF_LB) != 0;
    if (ha != hb || (ha && a->lb != b->lb)) {
        if (!ha || !hb) return 0;   /* nil < number: not met (all or none have lb) */
        return a->lb < b->lb;
    }
    return a->deg < b->deg;
}
static int order_lt(void *cx, void *pa, void *pb) {
    (void)cx;
    const Rec *a = (const Rec *)pa, *b = (const Rec *)pb;
    if (a->base != b->base) return a->base < b->base;
    return a->deg < b->deg;
}
static int co_lt(void *cx, void *pa, void *pb) {
    (void)cx;
    const Rec *a = (const Rec *)pa, *b = (const Rec *)pb;
    if ((a->kmin == 0) != (b->kmin == 0)) return a->kmin == 0;
    if (a->lb != b->lb) return a->lb < b->lb;
    return a->deg < b->deg;
}

/* ── PT2_V2_CACHE: the ring point store ─────────────────────────────── */
/* The slow parts of a ring point, kept in the job (Job.par, pts, pls)
 * from run to run of one target: the point's evaluate (the shot test,
 * the stub or the full record, or the reject) and the plan made from a
 * full record. score_fn, the sort, the band cut, score_of, rerank and
 * leeway run fresh each run. A part is kept only when no tank was in the
 * box of its tank shot walks; a later run with a tank in that box makes
 * the part again. pilltake_v2.lua drops the job's cache table when an
 * input the parts read changes (pill, base, terrain, age). */
typedef struct { int inf, any; double x0, y0, x1, y1; } PBox;
/* w_*: PT2_V2_DOLL, the work units the part took (n_shot, casts_confirm,
 * wall_nodes, memo_nodes) */
typedef struct { Rec *r; int why, wa; PBox b; double w_shot, w_conf, w_nodes, w_memo; int si; double nb; PObj *po; } PEnt;
typedef struct {
    Rec      *out;            /* NULL: the plan is on the record itself */
    Aims     *clr;
    Lanes    *lns;
    double    aims_done;
    WallBase *wb;
    SlotMemo  sm; int has_sm;
    Plan     *plan;
    Extra    *extra;
    PBox      b;
    double    w_shot, w_conf, w_nodes, w_memo;
    int       si;   /* PT2_V2_DOLL: its slot arena (-1: par) */
    double    nb;   /* PT2_V2_DOLL: the bytes its making took in that arena */
    PObj     *po;   /* its part (NULL: none made) */
} PPlan;

/* PT2_V2_DOLL (log): the stored and dropped bytes of standoff points and
 * plans, and the bytes stored again for a key that doll_sync dropped (a
 * bit per key hash: a hash shared by two keys can count wrong, rarely) */
#define DLB_BITS (1u << 23)
static uint32_t dlb_h(int kind, uint64_t a, uint64_t b) {
    uint64_t h = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull) * 0xC2B2AE3D27D4EB4Full ^ (uint64_t)kind;
    h ^= h >> 31; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 29;
    return (uint32_t)(h & (DLB_BITS - 1));
}
static void dlb_store(Job *j, int kind, uint64_t a, uint64_t b, double nb) {
    j->dlb_store += nb;
    if (!j->dlb_bits) return;
    uint32_t h = dlb_h(kind, a, b);
    uint64_t m = 1ull << (h & 63);
    if (j->dlb_bits[h >> 6] & m) { j->dlb_rebuilt += nb; j->dlb_bits[h >> 6] &= ~m; }
}
static void dlb_drop(Job *j, HMap *hm, int kind, uint64_t a, uint64_t b) {
    HVal *v = hm_find(hm, a, b);
    if (!v || !v->p) return;
    j->dlb_drop += kind == PO_POINT ? ((const PEnt *)v->p)->nb : ((const PPlan *)v->p)->nb;
    if (!j->dlb_bits) j->dlb_bits = (uint64_t *)calloc(DLB_BITS / 64, sizeof(uint64_t));
    if (!j->dlb_bits) return;
    uint32_t h = dlb_h(kind, a, b);
    j->dlb_bits[h >> 6] |= 1ull << (h & 63);
}

static void rb_start(Ev *e) { e->rb_on = 1; e->rb_inf = 0; e->rb_any = 0; }
static void rb_stop(Ev *e, PBox *b) {
    e->rb_on = 0;
    b->inf = e->rb_inf; b->any = e->rb_any;
    b->x0 = e->rb_x0; b->y0 = e->rb_y0; b->x1 = e->rb_x1; b->y1 = e->rb_y1;
}

/* Is a tank of this run in box b? A place that is not a number is in
 * every box, as ts_path_box keeps it. */
static int pc_tank_in(const Ev *e, const PBox *b) {
    if (e->ts_nt <= 0) return 0;
    if (b->inf) return 1;
    if (!b->any) return 0;
    for (int i = 0; i < e->ts_nt; i++) {
        double tx = e->ts_t[2 * i], ty = e->ts_t[2 * i + 1];
        if (tx < b->x0 || tx > b->x1 || ty < b->y0 || ty > b->y1) continue;
        return 1;
    }
    return 0;
}

static Aims *aims_copy(Ev *e, const Aims *a) {
    if (!a) return NULL;
    Aims *c = NEW(e, Aims);
    *c = *a; c->m.memo = 0; c->m.mg = 0;
    return c;
}
static Lanes *lanes_copy(Ev *e, const Lanes *a) {
    if (!a) return NULL;
    Lanes *c = NEW(e, Lanes);
    *c = *a; c->m.memo = 0; c->m.mg = 0;
    return c;
}
/* a kept record as a new record of this evaluate: its own clear aims and
 * lanes (clear_aims_of adds to them); the rest is shared and read only */
static Rec *rec_from_store(Ev *e, const Rec *s) {
    Rec *c = NEW(e, Rec);
    *c = *s;
    memset(&c->m, 0, sizeof(c->m)); memset(&c->m_ri, 0, sizeof(c->m_ri));
    /* every aim done: no write comes, so the stored lists are shared */
    c->alsh = s->aims_done >= e->naims;
    c->clear = c->alsh ? s->clear : aims_copy(e, s->clear);
    c->lanes = c->alsh ? s->lanes : lanes_copy(e, s->lanes);
    return c;
}

/* -- PT2_V2_DOLL_SCRATCH_OUT -------------------------------------------
 * A stored part (standoff point, plan) is made in the evaluate's arena
 * (e->ar). Then its kept record is copied to the slot arena: each object
 * the record reaches that is in e->ar is copied once (rl map: old place
 * and size to the copy) and the copy's pointers are set the same way.
 * What is not in e->ar (the job's rays, other stored records) is shared,
 * as before. The scratch of the making stays in e->ar and goes with the
 * evaluate. The copy is the record as it was made, so the same results. */
typedef struct RlRange { uintptr_t lo, hi; } RlRange;
/* PT2_V2_DOLL_COPY_SHARE (x->share): the map lives the whole evaluate
 * (one per slot arena), so a part an earlier kept record took is not
 * copied again. A part can change after its copy, so each object is first
 * made in scratch (x->tmp) with its pointers set, and the earlier copy is
 * taken only when its bytes are the same; else a new copy. */
/* x->all (PT2_TEAM_DOLL): every object the record reaches is copied (a
 * team record holds no pointer out of its own arena), and each copied
 * object's Memo is marked -1 (its output memo is per Lua state). */
typedef struct { Ev *e; Arena *dst; HMap *map; int share, depth, all; } Rl;
#define RL_MK(x, mm) do { if ((x)->all) { (mm).memo = -1; (mm).mg = 0; } } while (0)
static int rl_rng_lt(const void *a, const void *b) {
    uintptr_t x = ((const RlRange *)a)->lo, y = ((const RlRange *)b)->lo;
    return x < y ? -1 : x > y;
}
/* e->ar's chunk ranges, made again when a chunk was added */
static void rl_ranges(Ev *e) {
    if (e->rl_r && e->rl_cb == e->ar.cb) return;
    int n = 0;
    for (const Chunk *c = e->ar.head; c; c = c->next) n++;
    if (n + 1 > e->rl_cap) {
        int nc = n * 2 + 8;
        RlRange *r = (RlRange *)realloc(e->rl_r, sizeof(RlRange) * (size_t)nc);
        if (!r) { luaL_error(e->L, "gh_pt2_v2: out of memory"); return; }
        e->rl_r = r; e->rl_cap = nc;
    }
    n = 0;
    for (const Chunk *c = e->ar.head; c; c = c->next) {
        e->rl_r[n].lo = (uintptr_t)c->data; e->rl_r[n].hi = (uintptr_t)c->data + c->cap; n++;
    }
    qsort(e->rl_r, (size_t)n, sizeof(RlRange), rl_rng_lt);
    e->rl_nr = n; e->rl_cb = e->ar.cb;
}
static int rl_in(const Ev *e, const void *p) {
    uintptr_t a = (uintptr_t)p;
    int lo = 0, hi = e->rl_nr - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (a < e->rl_r[m].lo) hi = m - 1;
        else if (a >= e->rl_r[m].hi) lo = m + 1;
        else return 1;
    }
    return 0;
}
/* p (sz bytes): its copy in dst when p is in e->ar (*nw = 1 the first
 * time: the caller sets the copy's pointers), else p */
static void *rl_mem(Rl *x, const void *p, size_t sz, int *nw) {
    *nw = 0;
    if (!p || (!x->all && !rl_in(x->e, p))) return (void *)p;
    if (x->share) {
        void *t = ar_alloc(x->e->L, &x->e->rl_tmp, sz > 0 ? sz : 1);
        if (sz) memcpy(t, p, sz);
        *nw = 1;
        return t;
    }
    int isnew;
    HVal *v = hm_put(x->e->L, x->map, (uint64_t)(uintptr_t)p, (uint64_t)sz, &isnew);
    if (!isnew) return v->p;
    void *d = ar_alloc(x->e->L, x->dst, sz > 0 ? sz : 1);
    if (sz) memcpy(d, p, sz);
    v->p = d;
    *nw = 1;
    return d;
}
/* share: c (the scratch made for p, its pointers set) to its place in
 * dst: the earlier copy when its bytes are the same, else a new copy */
static void *rl_done(Rl *x, const void *p, void *c, size_t sz) {
    if (!x->share) return c;
    int isnew;
    HVal *v = hm_put(x->e->L, x->map, (uint64_t)(uintptr_t)p, (uint64_t)sz, &isnew);
    if (!isnew && v->p && (sz == 0 || memcmp(v->p, c, sz) == 0)) return v->p;
    void *d = ar_alloc(x->e->L, x->dst, sz > 0 ? sz : 1);
    if (sz) memcpy(d, c, sz);
    v->p = d;
    return d;
}
static size_t rl_n(int n) { return n > 0 ? (size_t)n : 0; }
/* an array with no pointers: share compares p itself with the earlier copy */
static void *rl_leaf(Rl *x, const void *p, size_t sz) {
    if (!x->share) { int nw; return rl_mem(x, p, sz, &nw); }
    if (!p || (!x->all && !rl_in(x->e, p))) return (void *)p;
    return rl_done(x, p, (void *)p, sz);
}
#define RL_ARR(x, f, T, n) do { (f) = (T *)rl_leaf((x), (f), sizeof(T) * rl_n(n)); } while (0)
static Ray *rl_ray(Rl *x, Ray *r) {
    int nw;
    Ray *c = (Ray *)rl_mem(x, r, sizeof(Ray), &nw);
    if (!nw) return c;
    if (++x->depth > 100000) luaL_error(x->e->L, "gh_pt2_v2: copy too deep");
    RL_MK(x, c->m); RL_MK(x, c->m_sq); RL_MK(x, c->m_sqt); RL_MK(x, c->m_bl);
    RL_ARR(x, c->sq, int64_t, c->n_sq);
    RL_ARR(x, c->sq_t, double, c->n_sq);
    if (c->blk) {
        Blk **b0 = c->blk;
        Blk **b = (Blk **)rl_mem(x, b0, sizeof(Blk *) * rl_n(c->n_block), &nw);
        if (nw) {
            for (int i = 0; i < c->n_block; i++) { RL_ARR(x, b[i], Blk, 1); if (x->all && b[i]) RL_MK(x, b[i]->m); }
            b = (Blk **)rl_done(x, b0, b, sizeof(Blk *) * rl_n(c->n_block));
        }
        c->blk = b;
    }
    c->src = rl_ray(x, c->src);
    x->depth--;
    return (Ray *)rl_done(x, r, c, sizeof(Ray));
}
static void rl_lane_f(Rl *x, Lane *l) { RL_ARR(x, l->v, int64_t, l->n); }
static Lane *rl_lane(Rl *x, Lane *l) {
    int nw;
    Lane *c = (Lane *)rl_mem(x, l, sizeof(Lane), &nw);
    if (nw) { RL_MK(x, c->m); rl_lane_f(x, c); c = (Lane *)rl_done(x, l, c, sizeof(Lane)); }
    return c;
}
static void rl_lanes_f(Rl *x, Lanes *l) {
    for (int i = 0; i < l->n && i < PT2_MAXAIMS; i++) l->ln[i] = rl_lane(x, l->ln[i]);
}
static Lanes *rl_lanes(Rl *x, Lanes *l) {
    int nw;
    Lanes *c = (Lanes *)rl_mem(x, l, sizeof(Lanes), &nw);
    if (nw) { RL_MK(x, c->m); rl_lanes_f(x, c); c = (Lanes *)rl_done(x, l, c, sizeof(Lanes)); }
    return c;
}
static PList *rl_plist(Rl *x, PList *l) {
    int nw;
    PList *c = (PList *)rl_mem(x, l, sizeof(PList), &nw);
    if (nw) { RL_MK(x, c->m); RL_MK(x, c->m_ic); RL_ARR(x, c->v, int, c->cap); c = (PList *)rl_done(x, l, c, sizeof(PList)); }
    return c;
}
static Extra *rl_extra(Rl *x, Extra *l) {
    int nw;
    Extra *c = (Extra *)rl_mem(x, l, sizeof(Extra), &nw);
    if (nw) {
        RL_MK(x, c->m);
        RL_ARR(x, c->sq, int64_t, c->cap); RL_ARR(x, c->shots, double, c->cap);
        c = (Extra *)rl_done(x, l, c, sizeof(Extra));
    }
    return c;
}
static Plan *rl_plan(Rl *x, Plan *l) {
    int nw;
    Plan *c = (Plan *)rl_mem(x, l, sizeof(Plan), &nw);
    if (nw) { RL_MK(x, c->m); RL_ARR(x, c->v, PlanE, c->cap); c = (Plan *)rl_done(x, l, c, sizeof(Plan)); }
    return c;
}
static void rl_sm_f(Rl *x, SlotMemo *m) { RL_ARR(x, m->sq, int64_t, m->cap); RL_ARR(x, m->v, uint8_t, m->cap); }
static WallBase *rl_wb(Rl *x, WallBase *b) {
    int nw;
    WallBase *c = (WallBase *)rl_mem(x, b, sizeof(WallBase), &nw);
    if (!nw) return c;
    RL_ARR(x, c->forbid, int64_t, c->nf);
    if (c->U) {
        UBase *u0 = c->U;
        UBase *u = (UBase *)rl_mem(x, u0, sizeof(UBase) * rl_n(c->nU), &nw);
        if (nw) {
            for (int i = 0; i < c->nU; i++) {
                RL_ARR(x, u[i].on_sq, int64_t, u[i].n_on);
                RL_ARR(x, u[i].on_v, double, u[i].n_on);
                u[i].r = rl_ray(x, u[i].r);
            }
            u = (UBase *)rl_done(x, u0, u, sizeof(UBase) * rl_n(c->nU));
        }
        c->U = u;
    }
    return (WallBase *)rl_done(x, b, c, sizeof(WallBase));
}
static Rec *rl_rec(Rl *x, Rec *r);
/* the pointers of a record copy */
static void rl_rec_f(Rl *x, Rec *c) {
    int nw;
    c->T = rl_plist(x, c->T);
    c->chain = rl_plist(x, c->chain);
    if (c->rays) {
        RayList *rl0 = c->rays;
        RayList *rl = (RayList *)rl_mem(x, rl0, sizeof(RayList), &nw);
        if (nw) {
            RL_MK(x, rl->m);
            if (rl->v) {
                Ray **v0 = rl->v;
                Ray **v = (Ray **)rl_mem(x, v0, sizeof(Ray *) * rl_n(rl->n), &nw);
                if (nw) {
                    for (int i = 0; i < rl->n; i++) v[i] = rl_ray(x, v[i]);
                    v = (Ray **)rl_done(x, v0, v, sizeof(Ray *) * rl_n(rl->n));
                }
                rl->v = v;
            }
            rl = (RayList *)rl_done(x, rl0, rl, sizeof(RayList));
        }
        c->rays = rl;
    }
    c->lane = rl_lane(x, c->lane);
    RL_ARR(x, c->clear, Aims, 1);
    if (x->all && c->clear) RL_MK(x, c->clear->m);
    c->lanes = rl_lanes(x, c->lanes);
    c->extra_in = rl_extra(x, c->extra_in);
    if (c->uncovered) {
        IList *u0 = c->uncovered;
        IList *u = (IList *)rl_mem(x, u0, sizeof(IList), &nw);
        if (nw) { RL_MK(x, u->m); RL_ARR(x, u->v, int, u->n); u = (IList *)rl_done(x, u0, u, sizeof(IList)); }
        c->uncovered = u;
    }
    c->plan = rl_plan(x, c->plan);
    c->extra = rl_extra(x, c->extra);
    RL_ARR(x, c->lpts, LeePt, 8);
    RL_ARR(x, c->hold, Hold, 1);
    if (c->sp) {
        StartPill *sp0 = c->sp;
        StartPill *sp = (StartPill *)rl_mem(x, sp0, sizeof(StartPill) * rl_n(c->n_sp), &nw);
        if (nw) {
            for (int i = 0; i < c->n_sp; i++) RL_ARR(x, sp[i].pl, PlanSq, sp[i].np);
            sp = (StartPill *)rl_done(x, sp0, sp, sizeof(StartPill) * rl_n(c->n_sp));
        }
        c->sp = sp;
    }
    if (c->sc) {
        StartLink *sc0 = c->sc;
        StartLink *sc = (StartLink *)rl_mem(x, sc0, sizeof(StartLink) * rl_n(c->n_sc), &nw);
        if (nw) {
            for (int i = 0; i < c->n_sc; i++) RL_ARR(x, sc[i].pl, PlanSq, sc[i].np);
            sc = (StartLink *)rl_done(x, sc0, sc, sizeof(StartLink) * rl_n(c->n_sc));
        }
        c->sc = sc;
    }
    RL_ARR(x, c->xc, XWall, c->n_xc);
    c->wb = rl_wb(x, c->wb);
    if (c->sm) {
        SlotMemo *m0 = c->sm;
        SlotMemo *m = (SlotMemo *)rl_mem(x, m0, sizeof(SlotMemo), &nw);
        if (nw) { rl_sm_f(x, m); m = (SlotMemo *)rl_done(x, m0, m, sizeof(SlotMemo)); }
        c->sm = m;
    }
    c->done = rl_rec(x, c->done);
}
static Rec *rl_rec(Rl *x, Rec *r) {
    int nw;
    Rec *c = (Rec *)rl_mem(x, r, sizeof(Rec), &nw);
    if (nw) {
        if (++x->depth > 100000) luaL_error(x->e->L, "gh_pt2_v2: copy too deep");
        RL_MK(x, c->m); RL_MK(x, c->m_ri);
        if (x->all) c->alsh = 0;
        rl_rec_f(x, c);
        x->depth--;
        c = (Rec *)rl_done(x, r, c, sizeof(Rec));
    }
    return c;
}
static void rl_start(Rl *x, Ev *e, Arena *dst) {
    memset(x, 0, sizeof(*x));
    x->e = e; x->dst = dst; x->map = &e->rl_map;
    if (e->dl_cs && e->job) {
        /* the map of dst; all maps start again when a slot arena was freed */
        double gen = e->job->sp_freed;
        int i;
        for (i = 0; i < e->rl_nm; i++) if (e->rl_ms[i].dst == dst) break;
        if (i == e->rl_nm) {
            if (e->rl_nm == e->rl_cm) {
                int nc = e->rl_cm ? e->rl_cm * 2 : 8;
                RlMap *m = (RlMap *)realloc(e->rl_ms, sizeof(RlMap) * (size_t)nc);
                if (!m) { luaL_error(e->L, "gh_pt2_v2: out of memory"); return; }
                e->rl_ms = m; e->rl_cm = nc;
            }
            memset(&e->rl_ms[i], 0, sizeof(RlMap));
            e->rl_ms[i].dst = dst; e->rl_ms[i].gen = gen;
            e->rl_nm++;
        }
        for (int k = 0; k < e->rl_nm; k++)
            if (e->rl_ms[k].gen != gen) { if (e->rl_ms[k].m.n) hm_clear(&e->rl_ms[k].m); e->rl_ms[k].gen = gen; }
        x->map = &e->rl_ms[i].m;
        x->share = 1;
        e->rl_tmp.csz = (size_t)64 * 1024;
    }
    rl_ranges(e);
}
static void rl_end(Rl *x) {
    if (x->share) {
        /* the scratch is used again by the next copy */
        Arena *t = &x->e->rl_tmp;
        if (t->head) { t->head->used = 0; t->cur = t->head; t->ntot = 0; }
        return;
    }
    if (x->map->n) hm_clear(x->map);
}

static void pc_key(const Ev *e, double px, double py, int aim_fixed, int nudge, int lazy,
                   uint64_t *k1, uint64_t *k2) {
    uint64_t f = (uint64_t)aim_fixed * 4 + (uint64_t)(nudge ? 2 : 0) + (uint64_t)(lazy ? 1 : 0);
    *k1 = pt_mix(e->csig ^ dbits(px));
    *k2 = pt_mix(dbits(py) ^ pt_mix(e->csig + 0x5bd1e995ull * (f + 1)));
}


/* every live key of src: now st (cold, or dropped by code) */
static void dle_mark_all(DlEv *d, int src, int st, int code) {
    HMap *m = &d->seen[src & 1];
    for (int i = 0; i < m->cap; i++) {
        if (!m->u[i] || !m->v[i].p) continue;
        DlSeen *s = (DlSeen *)m->v[i].p;
        if (s->st != DS_LIVE) continue;
        s->st = (uint8_t)st; s->code = (uint8_t)code; s->flags = 0; s->csq = 0xFFFF; s->ckind = 0;
    }
}
static void dle_close_ctx(Pt2Ctx *c) {
    if (c && c->dle) { dle_close((DlEv *)c->dle); c->dle = NULL; }
}
/* gh_pt2_v2.dl_ev_open(path): this lua_State's event log (log only).
 * Writes path .. ".fields" (the key field names) too. */
static int l_dl_ev_open(lua_State *L) {
    const char *path = luaL_checkstring(L, 1);
    Pt2Ctx *c = get_ctx(L);
    if (c->dle) { lua_pushboolean(L, 1); return 1; }
    DlEv *d = (DlEv *)calloc(1, sizeof(DlEv));
    if (!d) { lua_pushboolean(L, 0); return 1; }
    d->buf = (unsigned char *)malloc(1u << 20);
    d->f = fopen(path, "wb");
    if (!d->buf || !d->f) { if (d->f) fclose(d->f); free(d->buf); free(d); lua_pushboolean(L, 0); return 1; }
    d->L = L;
    char fp[1024];
    snprintf(fp, sizeof(fp), "%s.fields", path);
    FILE *ff = fopen(fp, "w");
    if (ff) {
        for (int i = 0; s_dle_csv_name[i]; i++) fprintf(ff, "%d %s\n", i, s_dle_csv_name[i]);
        for (int i = 0; i < PT2_TT_N; i++) fprintf(ff, "%d std_ok_%d\n", 100 + i, i);
        fprintf(ff, "130 nb\n140 st_r\n200 chain_skip\n220 plan_point_key\n221 omx\n222 omy\n223 kmax\n224 aims_done\n"
                    "225 clear_n\n226 nudge_flags\n254 other_key_part\n255 csv_len\n");
        fclose(ff);
    }
    c->dle = d;
    lua_pushboolean(L, 1);
    return 1;
}
/* gh_pt2_v2.dl_ev_reset(src, code, tick, player): a new job for src (code:
 * 1 open, 2 time, 3 age, 4 rules, 5 lost, 6 busy, 7 nojob, 8 nomap) */
static int l_dl_ev_reset(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    DlEv *d = (DlEv *)c->dle;
    if (!d) return 0;
    int src = (int)luaL_checkinteger(L, 1) & 1, code = (int)luaL_checkinteger(L, 2);
    dle_mark_all(d, src, DS_COLD, code);
    DlRec r;
    memset(&r, 0, sizeof(r));
    r.tick = (uint32_t)luaL_optnumber(L, 3, 0); r.p = (uint8_t)luaL_optinteger(L, 4, 255);
    r.src = (uint8_t)src; r.lvl = DLV_RESET; r.code = (uint8_t)code;
    r.asq = r.xsq = r.osq = r.deg10 = r.csq = 0xFFFF;
    dle_put(d, &r);
    return 0;
}
/* gh_pt2_v2.dl_ev_stats(): records, bytes written */
static int l_dl_ev_stats(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    DlEv *d = (DlEv *)c->dle;
    if (!d) return 0;
    lua_pushnumber(L, d->nrec);
    lua_pushnumber(L, d->bytes + (double)d->nb);
    return 2;
}
/* gh_pt2_v2.dl_viz(): the BrainTest doll layers (debug only) want the
 * records: keep a copy of each (with no event log, the records are made
 * for the layers only, no file). Returns true when on. */
#define DLV_VZCAP (1u << 18)
static int l_dl_viz(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    DlEv *d = (DlEv *)c->dle;
    if (!d) {
        d = (DlEv *)calloc(1, sizeof(DlEv));
        if (!d) { lua_pushboolean(L, 0); return 1; }
        d->L = L;
        c->dle = d;
    }
    if (!d->vz) {
        d->vz = (DlRec *)malloc(sizeof(DlRec) * DLV_VZCAP);
        d->vzcap = d->vz ? DLV_VZCAP : 0;
        d->vzn = 0;
    }
    lua_pushboolean(L, d->vz != NULL);
    return 1;
}
/* gh_pt2_v2.dl_viz_take(): the records kept since the last take, as a
 * list of tables (the DlRec fields by name), and the count lost (list
 * full). Empties the list. */
static int l_dl_viz_take(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    DlEv *d = (DlEv *)c->dle;
    if (!d || !d->vz) { lua_newtable(L); lua_pushnumber(L, 0); return 2; }
    lua_createtable(L, (int)d->vzn, 0);
    for (uint32_t i = 0; i < d->vzn; i++) {
        const DlRec *r = &d->vz[i];
        lua_createtable(L, 0, 21);
#define VZF(nm, v) (lua_pushnumber(L, (lua_Number)(v)), lua_setfield(L, -2, nm))
        VZF("tick", r->tick); VZF("ev", r->ev); VZF("us", r->us); VZF("ov", r->ov); VZF("nv", r->nv);
        VZF("asq", r->asq); VZF("xsq", r->xsq); VZF("osq", r->osq); VZF("deg10", r->deg10);
        VZF("csq", r->csq); VZF("ckind", r->ckind); VZF("src", r->src); VZF("lvl", r->lvl);
        VZF("res", r->res); VZF("code", r->code); VZF("flags", r->flags); VZF("field", r->field);
        VZF("run", r->run); VZF("bytes", r->bytes); VZF("p", r->p); VZF("depth", r->depth);
#undef VZF
        lua_rawseti(L, -2, (int)i + 1);
    }
    lua_pushnumber(L, d->vz_lost);
    d->vzn = 0; d->vz_lost = 0;
    return 2;
}
/* gh_pt2_v2.dl_ev_flush() */
static int l_dl_ev_flush(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    if (c->dle) dle_flush((DlEv *)c->dle);
    return 0;
}

/* PT2_V2_DOLL: a store answer for part o (POINT or PLAN). The rays its
 * making used (o's parts, all levels) count as casts once per group run,
 * and the part's own work units are added: the slicer then sees the work
 * a run with a new job does, and yields at the same places. */
static void dl_emu_walk(Ev *e, PObj *o) {
    Job *j = e->job;
    for (int i = 0; i < o->nch; i++) {
        PObj *c = o->ch[i];
        if (c->vis == j->dvis) continue;
        c->vis = j->dvis;
        if (c->kind == PO_RAY) {
            if (c->drun != j->drun) { c->drun = j->drun; e->casts += 1; e->dl_emu_casts += 1; }
        } else dl_emu_walk(e, c);
    }
}
static void dl_emu(Ev *e, PObj *o, double w_shot, double w_conf, double w_nodes, double w_memo) {
    if (!o) { e->job->dlost = 1; return; }
    Job *j = e->job;
    /* a walk of o in this group run with no graph edit since found every
     * ray counted: a new walk adds no cast */
    if (!(o->edrun == j->drun && o->egen == j->pcc->gedit)) {
        j->dvis++;
        o->vis = j->dvis;
        dl_emu_walk(e, o);
        o->edrun = j->drun; o->egen = j->pcc->gedit;
    }
    e->n_shot += w_shot; e->casts_confirm += w_conf;
    e->wall_nodes += w_nodes; e->memo_nodes += w_memo;
}
/* PT2_V2_DOLL stats: a ring point's store answer (hit) or new part, by
 * its 30 deg slice */
static void dl_slice(Ev *e, int hit) {
    if (!e->doll || e->pcc_deg < 0) return;
    int s = ((int)floor(e->pcc_deg * 10 + 0.5) / 300) % 12;
    if (s < 0) s = 0;
    if (hit) { if (e->dsl_h[s] < 65535) e->dsl_h[s]++; }
    else if (e->dsl_m[s] < 65535) e->dsl_m[s]++;
}

/* ── PT2_TEAM_DOLL: the team store of standoff point records ──────────
 * Design: D:/Development/pt2_prof_nov25/teamdoll/design.txt.
 * One store per (team mask, source), process wide (a DS or a Bot Host:
 * every bot of the team in this process). A team record (TBlob) is one
 * standoff point answer (eval_point_pc's PEnt fields and its record, deep
 * copied with every object it reaches) in its own arena, read only after
 * it is made, with what a teammate needs to test it: the part tree of the
 * point (kinds, keys, read lists, children), the maker's map bytes on
 * every square those parts read (and the margin disks), the pill index
 * table hash and the pill + base view hash. A bot's new record goes to its
 * pending list with the tick; the first team access of a later tick takes
 * the pending lists in player order (0..15), so a look up on tick T finds
 * only records made before T, whatever thread runs first. Refcounted: a
 * job holds each record it made or used until the job goes. */
static const unsigned char *pc_world(lua_State *L);
#if defined(_MSC_VER)
#include <intrin.h>
static void tm_lock(volatile long *l) { while (_InterlockedExchange(l, 1)) { while (*l) _mm_pause(); } }
static void tm_unlock(volatile long *l) { _InterlockedExchange(l, 0); }
static long tm_inc(volatile long *p) { return _InterlockedIncrement(p); }
static long tm_dec(volatile long *p) { return _InterlockedDecrement(p); }
#else
static void tm_lock(volatile long *l) { while (__sync_lock_test_and_set(l, 1)) { while (*l) { } } }
static void tm_unlock(volatile long *l) { __sync_lock_release(l); }
static long tm_inc(volatile long *p) { return __sync_add_and_fetch(p, 1); }
static long tm_dec(volatile long *p) { return __sync_sub_and_fetch(p, 1); }
#endif

/* the output memo of team record objects (Memo.memo == -1) */
static int tm_mget(Ev *e, Memo *m) {
    Pt2Ctx *c = e->c;
    if (c->tmg != c->mgen) { if (c->tmemo.n) hm_clear(&c->tmemo); c->tmg = c->mgen; return 0; }
    HVal *v = hm_find(&c->tmemo, (uint64_t)(uintptr_t)m, 0x7EA3ull);
    if (!v) return 0;
    lua_rawgeti(e->L, S_MEMO, (int)v->i);
    return 1;
}
static void tm_mput(Ev *e, Memo *m) {
    Pt2Ctx *c = e->c;
    lua_State *L = e->L;
    if (c->tmg != c->mgen) { if (c->tmemo.n) hm_clear(&c->tmemo); c->tmg = c->mgen; }
    int k = (int)lua_objlen(L, S_MEMO) + 1;
    lua_pushvalue(L, -1);
    lua_rawseti(L, S_MEMO, k);
    int isnew;
    HVal *v = hm_put(L, &c->tmemo, (uint64_t)(uintptr_t)m, 0x7EA3ull, &isnew);
    v->i = k;
}

typedef struct {
    uint8_t kind, pq; int16_t x, y, ox, oy, deg10; int slot_k; uint64_t ka, kb;
    double pq_th, pq_dmn, pq_dmx; int rd0, nrd, ch0, nch;
} TNode;
typedef struct TBlob {
    volatile long ref;
    Arena ar;
    uint64_t k1, k2;
    Rec *r; int why, wa; PBox b; double w_shot, w_conf, w_nodes, w_memo;
    TNode *nd; int nnd; uint32_t *rd; int *ci;
    uint16_t *tsq; uint8_t *tv; int nt;
    int pn; uint64_t ph, vh;
    double lastuse, serial, nbytes, tick, us, cbytes;
    int creator;
} TBlob;
static void tb_unref(TBlob *b) {
    if (b && tm_dec(&b->ref) == 0) { ar_free(&b->ar); free(b); }
}
/* the job takes over one ref of b (0: no room, the ref is let go) */
static int tm_hold(Job *j, TBlob *b) {
    if (!pcc_grow((void **)&j->tb, &j->captb, j->ntb + 1, sizeof(TBlob *))) { tb_unref(b); j->dlost = 1; return 0; }
    j->tb[j->ntb++] = b;
    j->tb_bytes += b->nbytes;
    return 1;
}
static void tm_job_free(Job *j) {
    for (int i = 0; i < j->ntb; i++) tb_unref(j->tb[i]);
    free(j->tb);
    j->tb = NULL; j->ntb = j->captb = 0; j->tb_bytes = 0;
}

/* ── the stores ── */
#define TS_N 32
#define TS_P 16
#define TS_CL 64
typedef struct { TBlob *b; double tick; } TPend;
enum { TCE_REQ = 1, TCE_TOUCH, TCE_DONE };
typedef struct { int ev, asq; double tick; } TCev;
typedef struct {
    int asq, holder;
    double since, touch, done, seen;
    double req_t[TS_P], wait0[TS_P], last_run[TS_P];
} TClaim;
enum { TSS_MERGED, TSS_REPL, TSS_EVICT, TSS_EVICT_B, TSS_AGE, TSS_LAPSE_T, TSS_LAPSE_N, TSS_WON, TSS_RESET,
       TSS_N1, TSS_N1B, TSS_N1US, TSS_N2, TSS_N2B, TSS_N2US, TSS_N4, TSS_N4B, TSS_N4US, TSS_BYTES_MAX, TSS_BYTES, TSS_N };
static const char *s_tss_name[TSS_N] = { "merged", "repl", "evict", "evict_b", "age", "lapse_t", "lapse_n", "won", "reset",
       "u1_n", "u1_b", "u1_us", "u2_n", "u2_b", "u2_us", "u4_n", "u4_b", "u4_us", "bytes_max", "bytes" };
typedef struct {
    volatile long lock;
    int used, src; uint32_t mask; double lastacc;
    HMap map; double bytes, serial, cap, mt, age_t, cl_n; int has_mt, members;
    TPend *pend[TS_P]; int np[TS_P], cp[TS_P];
    TCev *cev[TS_P]; int nce[TS_P], cce[TS_P];
    TClaim cl[TS_CL]; int ncl;
    HMap net1, net2, net4;
    double st[TSS_N];
} TStore;
static TStore s_ts[TS_N];
static volatile long s_tsg;

static int tm_popc(uint32_t m) { int n = 0; while (m) { n += (int)(m & 1u); m >>= 1; } return n; }

/* every record and claim goes (lock held) */
static void ts_clear(TStore *s) {
    for (int i = 0; i < s->map.cap; i++) if (s->map.u && s->map.u[i] && s->map.v[i].p) tb_unref((TBlob *)s->map.v[i].p);
    hm_free(&s->map);
    for (int p = 0; p < TS_P; p++) {
        for (int i = 0; i < s->np[p]; i++) tb_unref(s->pend[p][i].b);
        s->np[p] = 0; s->nce[p] = 0;
    }
    s->ncl = 0;
    hm_free(&s->net1); hm_free(&s->net2); hm_free(&s->net4);
    s->bytes = 0; s->has_mt = 0; s->mt = 0; s->age_t = 0;
    s->st[TSS_RESET] += 1;
}
/* the store of (mask, src): found, or made (the least used one goes when
 * all are taken) */
static TStore *ts_get(uint32_t mask, int src) {
    tm_lock(&s_tsg);
    TStore *f = NULL, *fr = NULL, *old = NULL;
    for (int i = 0; i < TS_N; i++) {
        TStore *s = &s_ts[i];
        if (s->used && s->mask == mask && s->src == src) { f = s; break; }
        if (!s->used && !fr) fr = s;
        if (s->used && (!old || s->lastacc < old->lastacc)) old = s;
    }
    if (!f) {
        f = fr ? fr : old;
        tm_lock(&f->lock);
        if (f->used) ts_clear(f);
        f->used = 1; f->mask = mask; f->src = src; f->members = tm_popc(mask);
        tm_unlock(&f->lock);
    }
    tm_unlock(&s_tsg);
    return f;
}

static TClaim *cl_get(TStore *s, int asq, int make, double now) {
    for (int i = 0; i < s->ncl; i++) if (s->cl[i].asq == asq) { s->cl[i].seen = now; return &s->cl[i]; }
    if (!make) return NULL;
    TClaim *c = NULL;
    if (s->ncl < TS_CL) c = &s->cl[s->ncl++];
    else {
        /* the claim not held seen longest ago (else the oldest) */
        for (int i = 0; i < s->ncl; i++) {
            TClaim *q = &s->cl[i];
            if (!c || (q->holder < 0 && c->holder >= 0) || ((q->holder < 0) == (c->holder < 0) && q->seen < c->seen)) c = q;
        }
    }
    memset(c, 0, sizeof(*c));
    c->asq = asq; c->holder = -1; c->since = c->touch = -1; c->done = -1; c->seen = now;
    for (int p = 0; p < TS_P; p++) { c->req_t[p] = -1; c->wait0[p] = -1; c->last_run[p] = -1; }
    return c;
}

static int tb_lt(const void *a, const void *b) {
    const TBlob *x = *(const TBlob *const *)a, *y = *(const TBlob *const *)b;
    if (x->lastuse != y->lastuse) return x->lastuse < y->lastuse ? -1 : 1;
    return x->serial < y->serial ? -1 : (x->serial > y->serial);
}
/* drop records: the least used first, until bytes <= goal; age > 0: also
 * each record not used since now - age */
static void ts_evict(TStore *s, double goal, double now, double age) {
    int n = 0;
    TBlob **a = (TBlob **)malloc(sizeof(TBlob *) * (size_t)(s->map.n + 1));
    if (!a) return;
    for (int i = 0; i < s->map.cap; i++) if (s->map.u[i] && s->map.v[i].p) a[n++] = (TBlob *)s->map.v[i].p;
    qsort(a, (size_t)n, sizeof(TBlob *), tb_lt);
    for (int i = 0; i < n; i++) {
        TBlob *b = a[i];
        int byage = age > 0 && b->lastuse < now - age;
        if (!byage && !(goal >= 0 && s->bytes > goal)) break;
        dl_hm_del(&s->map, b->k1, b->k2);
        s->bytes -= b->nbytes;
        s->st[byage ? TSS_AGE : TSS_EVICT] += 1;
        if (!byage) s->st[TSS_EVICT_B] += b->nbytes;
        tb_unref(b);
    }
    free(a);
}

/* the merge (lock held): the pending records and claim events of ticks
 * before now, in player order; then the claim decisions and the cap */
static void ts_merge(lua_State *L, TStore *s, double now) {
    if (s->has_mt && now < s->mt) ts_clear(s);          /* the ticks went back: a new game */
    if (s->has_mt && now <= s->mt) return;
    for (int p = 0; p < TS_P; p++) {
        int k = 0;
        for (int i = 0; i < s->np[p]; i++) {
            TPend *q = &s->pend[p][i];
            if (q->tick >= now) { s->pend[p][k++] = *q; continue; }
            TBlob *b = q->b;
            int isnew;
            HVal *v = hm_put(L, &s->map, b->k1, b->k2, &isnew);
            if (!isnew && v->p) {
                TBlob *o = (TBlob *)v->p;
                s->bytes -= o->nbytes;
                s->st[TSS_REPL] += 1;
                tb_unref(o);
            }
            v->p = b;
            s->serial += 1;
            b->serial = s->serial;
            b->lastuse = b->tick;
            s->bytes += b->nbytes;
            s->st[TSS_MERGED] += 1;
        }
        s->np[p] = k;
    }
    for (int p = 0; p < TS_P; p++) {
        int k = 0;
        for (int i = 0; i < s->nce[p]; i++) {
            TCev *q = &s->cev[p][i];
            if (q->tick >= now) { s->cev[p][k++] = *q; continue; }
            TClaim *c = cl_get(s, q->asq, q->ev != TCE_TOUCH, now);
            if (!c) continue;
            if (q->ev == TCE_REQ) c->req_t[p] = q->tick;
            else if (q->ev == TCE_TOUCH) { if (c->holder == p) c->touch = q->tick; }
            else {
                c->done = q->tick;
                c->last_run[p] = q->tick;
                c->req_t[p] = -1;
                if (c->holder == p) c->holder = -1;
            }
        }
        s->nce[p] = k;
    }
    for (int i = 0; i < s->ncl; i++) {
        TClaim *c = &s->cl[i];
        if (c->holder >= 0) {
            if (now - c->touch > 3) { c->holder = -1; s->st[TSS_LAPSE_T] += 1; }
            else if (s->cl_n > 0 && now - c->since > s->cl_n) { c->holder = -1; s->st[TSS_LAPSE_N] += 1; }
        }
        for (int p = 0; p < TS_P; p++) if (c->req_t[p] >= 0 && now - c->req_t[p] > 3) c->req_t[p] = -1;
        if (c->holder < 0) {
            for (int p = 0; p < TS_P; p++) {
                if (c->req_t[p] < 0) continue;
                c->holder = p; c->since = now; c->touch = now; c->req_t[p] = -1;
                s->st[TSS_WON] += 1;
                break;
            }
        }
    }
    if (s->cap > 0 && s->bytes > s->cap) ts_evict(s, s->cap * 0.9, now, 0);
    if (now - s->age_t >= 100) { s->age_t = now; ts_evict(s, -1, now, 3000); }
    if (s->bytes > s->st[TSS_BYTES_MAX]) s->st[TSS_BYTES_MAX] = s->bytes;
    s->st[TSS_BYTES] = s->bytes;
    s->mt = now; s->has_mt = 1;
}

static int ts_pend_grow(void **p, int *cap, int need, size_t sz) { return pcc_grow(p, cap, need, sz); }

/* the store of this evaluate (NULL: the team store is off this run) */
static TStore *tm_store(Ev *e) {
    if (!e->tm_on || !e->doll || !e->c || !e->c->tm_set) return NULL;
    TStore *s = (TStore *)e->tm_st;
    if (!s || s->mask != e->c->tm_mask || s->src != e->tm_src) { s = ts_get(e->c->tm_mask, e->tm_src); e->tm_st = s; }
    return s;
}

/* ── the pill index table hash (indices 1..n) ── */
static uint64_t tm_pill_h(uint64_t h, const Pill *p) {
    h = pt_mix(h ^ (uint64_t)(p->has_mx ? 1 : 0)) + dbits(p->mx);
    h = pt_mix(h ^ dbits(p->my)) + (uint64_t)(p->in_tank ? 3 : 5) + (uint64_t)(p->pos_unknown ? 7 : 11);
    return pt_mix(h);
}
static uint64_t tm_ph(Ev *e, int n) {
    Job *j = e->job;
    if (n > j->npills) return 0;
    if (n > e->tm_phn) {
        if (n + 1 > e->tm_phcap) {
            int nc = (j->npills + 1) * 2 + 16;
            uint64_t *q = (uint64_t *)realloc(e->tm_ph, sizeof(uint64_t) * (size_t)nc);
            if (!q) return 0;
            e->tm_ph = q; e->tm_phcap = nc;
        }
        if (e->tm_phn == 0) e->tm_ph[0] = 0x51A7E0ull;
        for (int k = e->tm_phn + 1; k <= n; k++) e->tm_ph[k] = tm_pill_h(e->tm_ph[k - 1], j->pills[k]);
        e->tm_phn = n;
    }
    return e->tm_ph[n];
}

/* ── the value hash and the compact size of a record (the shadow check
 * and PT2_TEAM_NET_LOG). The compact size is the bytes a record would need
 * on the wire: each number in its smallest fitting form (squares 2 bytes,
 * pill indices 1, shots and times 4). ── */
typedef struct { uint64_t h; double cb; int depth; uint64_t *gv; } RH;
/* the shadow check: the hash after each field group of the top record */
#define RH_G(n_) do { if (x->gv && x->depth == 1) x->gv[n_] = x->h; } while (0)
static void rh_d(RH *x, double v) { x->h = pt_mix(x->h ^ dbits(v)) + 0x9E3779B97F4A7C15ull; }
static void rh_i(RH *x, int64_t v) { x->h = pt_mix(x->h ^ (uint64_t)v) + 0x632BE59BD9B4E019ull; }
static void rh_ray(RH *x, const Ray *r) {
    if (!r) { rh_i(x, -7); x->cb += 1; return; }
    if (++x->depth > 64) { x->depth--; return; }
    rh_d(x, r->angle); rh_i(x, r->tank); rh_d(x, r->t); rh_i(x, r->link); rh_d(x, r->link_t);
    rh_d(x, r->cover); rh_d(x, r->front); rh_i(x, r->n_sq); rh_i(x, r->n_block);
    for (int i = 0; r->sq && i < r->n_sq; i++) { rh_i(x, r->sq[i]); if (r->sq_t) rh_d(x, r->sq_t[i]); }
    for (int i = 0; r->blk && i < r->n_block; i++) {
        const Blk *b = r->blk[i];
        if (!b) { rh_i(x, -9); continue; }
        rh_i(x, b->sq); rh_d(x, b->shots); rh_i(x, b->kind); rh_d(x, b->t); rh_i(x, b->pill);
    }
    rh_d(x, r->end_x); rh_d(x, r->end_y); rh_i(x, r->X); rh_i(x, r->own_blk); rh_i(x, r->cut_blk);
    rh_i(x, r->cut_front); rh_i(x, r->cut); rh_i(x, r->has_bar); rh_d(x, r->bar); rh_i(x, r->link_cover); rh_i(x, r->ok);
    x->cb += 40 + 6.0 * r->n_sq + 12.0 * r->n_block;
    rh_ray(x, r->src);
    x->depth--;
}
static void rh_pl(RH *x, const PList *l) {
    if (!l) { rh_i(x, -3); x->cb += 1; return; }
    rh_i(x, l->n);
    for (int i = 0; l->v && i < l->n; i++) rh_i(x, l->v[i]);
    x->cb += 1 + (double)l->n;
}
static void rh_lane(RH *x, const Lane *l) {
    if (!l) { rh_i(x, -4); x->cb += 1; return; }
    rh_i(x, l->n);
    for (int i = 0; l->v && i < l->n; i++) rh_i(x, l->v[i]);
    x->cb += 1 + 2.0 * l->n;
}
static void rh_extra(RH *x, const Extra *l) {
    if (!l) { rh_i(x, -5); x->cb += 1; return; }
    rh_i(x, l->n);
    for (int i = 0; i < l->n; i++) { if (l->sq) rh_i(x, l->sq[i]); if (l->shots) rh_d(x, l->shots[i]); }
    x->cb += 1 + 6.0 * l->n;
}
static void rh_rec(RH *x, const Rec *r) {
    if (!r) { rh_i(x, -1); x->cb += 1; return; }
    if (++x->depth > 64) { x->depth--; return; }
    rh_d(x, r->px); rh_d(x, r->py); rh_d(x, r->nudge_wu); RH_G(0);
    rh_pl(x, r->T); RH_G(1);
    if (r->rays) { rh_i(x, r->rays->n); for (int i = 0; r->rays->v && i < r->rays->n; i++) rh_ray(x, r->rays->v[i]); }
    else rh_i(x, -2); RH_G(2);
    rh_pl(x, r->chain); rh_i(x, r->chain_mode); rh_i(x, r->aim_idx);
    rh_lane(x, r->lane); RH_G(3);
    if (r->clear) { rh_i(x, r->clear->n); for (int i = 0; i < r->clear->n && i < PT2_MAXAIMS; i++) rh_i(x, r->clear->v[i]); x->cb += 1 + r->clear->n; }
    else rh_i(x, -6); RH_G(4);
    if (r->lanes) {
        rh_i(x, r->lanes->n);
        for (int i = 0; i < r->lanes->n && i < PT2_MAXAIMS; i++) { rh_i(x, r->lanes->ai[i]); rh_lane(x, r->lanes->ln[i]); }
    } else rh_i(x, -8); RH_G(5);
    rh_d(x, r->aims_done);
    rh_extra(x, r->extra_in);
    rh_i(x, r->covered); RH_G(6);
    if (r->uncovered) { rh_i(x, r->uncovered->n); for (int i = 0; r->uncovered->v && i < r->uncovered->n; i++) rh_i(x, r->uncovered->v[i]); x->cb += 1 + r->uncovered->n; }
    rh_i(x, r->safe); rh_i(x, r->max_ok); rh_d(x, r->kills); rh_i(x, r->ally_cover); RH_G(7);
    rh_d(x, r->need); rh_d(x, r->have); rh_d(x, r->depth); rh_i(x, r->finish); rh_i(x, (int64_t)r->flags); RH_G(8);
    rh_d(x, r->omx); rh_d(x, r->omy); rh_d(x, r->deg); rh_d(x, r->cx); rh_d(x, r->cy);
    rh_d(x, r->mx); rh_d(x, r->my); rh_d(x, r->radius); rh_d(x, r->base); RH_G(9);
    if (r->plan) {
        rh_i(x, r->plan->n);
        for (int i = 0; r->plan->v && i < r->plan->n; i++) {
            const PlanE *p = &r->plan->v[i];
            rh_i(x, p->sq); rh_d(x, p->mx); rh_d(x, p->my); rh_d(x, p->shots); rh_i(x, p->kind_pill);
        }
        x->cb += 1 + 9.0 * r->plan->n;
    }
    rh_extra(x, r->extra); RH_G(10);
    rh_d(x, r->n_built); rh_d(x, r->blk); rh_d(x, r->score); rh_d(x, r->tier_min); rh_i(x, r->in_band); rh_d(x, r->leeway); RH_G(11);
    if (r->lpts) for (int i = 0; i < 8; i++) { rh_d(x, r->lpts[i].x); rh_d(x, r->lpts[i].y); rh_i(x, r->lpts[i].ok); rh_i(x, r->lpts[i].why); rh_i(x, r->lpts[i].why_arg); }
    if (r->hold) { rh_d(x, r->hold->fx); rh_d(x, r->hold->fy); rh_d(x, r->hold->d); rh_i(x, r->hold->safe); rh_i(x, r->hold->why_pill); x->cb += 16; }
    rh_i(x, r->start_now); rh_d(x, r->exposure); rh_d(x, r->shells_through); rh_i(x, r->start_why); RH_G(12);
    for (int i = 0; r->sp && i < r->n_sp; i++) {
        rh_d(x, r->sp[i].mx); rh_d(x, r->sp[i].my); rh_d(x, r->sp[i].cover_now); rh_i(x, r->sp[i].np);
        for (int q = 0; r->sp[i].pl && q < r->sp[i].np; q++) { rh_d(x, r->sp[i].pl[q].mx); rh_d(x, r->sp[i].pl[q].my); rh_d(x, r->sp[i].pl[q].shots); }
        x->cb += 8 + 8.0 * (r->sp[i].np > 0 ? r->sp[i].np : 0);
    }
    for (int i = 0; r->sc && i < r->n_sc; i++) {
        rh_d(x, r->sc[i].mx); rh_d(x, r->sc[i].my); rh_d(x, r->sc[i].cover_now); rh_i(x, r->sc[i].has_to); rh_d(x, r->sc[i].to);
        rh_i(x, r->sc[i].np); rh_i(x, r->sc[i].has_count); rh_i(x, r->sc[i].count);
        for (int q = 0; r->sc[i].pl && q < r->sc[i].np; q++) { rh_d(x, r->sc[i].pl[q].mx); rh_d(x, r->sc[i].pl[q].my); rh_d(x, r->sc[i].pl[q].shots); }
        x->cb += 14 + 8.0 * (r->sc[i].np > 0 ? r->sc[i].np : 0);
    }
    rh_d(x, r->kmax); RH_G(13);
    for (int i = 0; r->xc && i < r->n_xc; i++) { rh_d(x, r->xc[i].sq); rh_d(x, r->xc[i].mx); rh_d(x, r->xc[i].my); rh_d(x, r->xc[i].shots); x->cb += 10; }
    if (r->wb) {
        rh_i(x, r->wb->nf);
        for (int i = 0; r->wb->forbid && i < r->wb->nf; i++) rh_i(x, r->wb->forbid[i]);
        x->cb += 2 + 2.0 * r->wb->nf;
        for (int i = 0; r->wb->U && i < r->wb->nU; i++) {
            const UBase *u = &r->wb->U[i];
            rh_ray(x, u->r); rh_d(x, u->need); rh_i(x, u->n_on);
            for (int q = 0; q < u->n_on; q++) { if (u->on_sq) rh_i(x, u->on_sq[q]); if (u->on_v) rh_d(x, u->on_v[q]); }
            x->cb += 6 + 6.0 * u->n_on;
        }
    }
    if (r->sm) {
        rh_i(x, r->sm->n);
        for (int i = 0; i < r->sm->n; i++) { if (r->sm->sq) rh_i(x, r->sm->sq[i]); if (r->sm->v) rh_i(x, r->sm->v[i]); }
        x->cb += 2 + 3.0 * r->sm->n;
    }
    rh_d(x, r->a_need); rh_d(x, r->a_bar); rh_d(x, r->lb); rh_d(x, r->kmin); rh_i(x, r->aimnb);
    rh_d(x, r->bp_tier); rh_d(x, r->wall_far); RH_G(14);
    x->cb += 160;
    rh_rec(x, r->done);
    x->depth--;
}

/* ── the part tree of a point (its subtree in the maker's pcc) ── */
typedef struct { PObj **v; int n, cap; int nrd, nch; PObj **a; int na, capa; int *rs; int nrs, caprs; } TWalk;
static void tw_add(Job *j, TWalk *w, PObj *o) {
    if (!o || o->vis == j->dvis) return;
    o->vis = j->dvis;
    if (!pcc_grow((void **)&w->v, &w->cap, w->n + 1, sizeof(PObj *))) return;
    w->v[w->n++] = o;
    w->nrd += o->nrd; w->nch += o->nch;
    for (int i = 0; i < o->nch; i++) tw_add(j, w, o->ch[i]);
}
/* the context of a point (its read squares only, not its parts): the
 * open parts on the stack, the context part (a FILT / POST at the ring
 * angle, or the A level), the A level and the A level's wedge sets (CWM,
 * AWS). A point's shot walk reads the wedge stamps, so its record is good
 * only while these squares are the same. */
static void tw_anc1(Job *j, TWalk *w, PObj *o) {
    if (!o || o->vis == j->dvis) return;
    o->vis = j->dvis;
    if (!pcc_grow((void **)&w->a, &w->capa, w->na + 1, sizeof(PObj *))) return;
    w->a[w->na++] = o;
}
static void tw_anc(Ev *e, TWalk *w) {
    Job *j = e->job;
    for (int i = 0; i < e->pcc_n; i++) tw_anc1(j, w, e->pcc_stk[i]);
    tw_anc1(j, w, e->pcc_ctx);
    PObj *al = e->pcc_alev;
    tw_anc1(j, w, al);
    for (int i = 0; al && i < al->nch; i++) {
        PObj *c = al->ch[i];
        if (c && (c->kind == PO_CWM || c->kind == PO_AWS)) tw_anc1(j, w, c);
    }
}

/* the squares of the record's rays (a ray keeps its squares in sq, not
 * as part reads): its views, their base rays, the wall bases' rays and
 * the plan's record */
static void tw_ray(TWalk *w, const Ray *r, int depth) {
    for (; r && depth < 8; r = r->src, depth++)
        for (int i = 0; r->sq && i < r->n_sq; i++) {
            if (!pcc_grow((void **)&w->rs, &w->caprs, w->nrs + 1, sizeof(int))) return;
            w->rs[w->nrs++] = (int)r->sq[i];
        }
}
static void tw_rec(TWalk *w, const Rec *r, int depth) {
    if (!r || depth > 8) return;
    for (int i = 0; r->rays && r->rays->v && i < r->rays->n; i++) tw_ray(w, r->rays->v[i], 0);
    for (int i = 0; r->wb && r->wb->U && i < r->wb->nU; i++) tw_ray(w, r->wb->U[i].r, 0);
    tw_rec(w, r->done, depth + 1);
}

/* the squares to test on the map: the read squares of the parts and of
 * the context, the margin disks of a point and its origin, a ray or wedge
 * set's centre, a plan's box + margin (bm: a bit per square, cleared
 * after) */
static int tw_squares(Ev *e, const TWalk *w, int **out) {
    if (!e->tm_bm) { e->tm_bm = (uint32_t *)calloc(PT2_MAP_SQ / 32, sizeof(uint32_t)); if (!e->tm_bm) return -1; }
    uint32_t *bm = e->tm_bm;
    int *v = NULL, n = 0, cap = 0, bad = 0;
    int mr = (int)ceil(e->tm_margin);
    double m2 = e->tm_margin * e->tm_margin;
#define TW_SQ(s_) do { int s__ = (s_); if (!bad && s__ >= 0 && s__ < PT2_MAP_SQ && !(bm[s__ >> 5] & (1u << (s__ & 31)))) {         if (!pcc_grow((void **)&v, &cap, n + 1, sizeof(int))) bad = 1;         else { bm[s__ >> 5] |= 1u << (s__ & 31); v[n++] = s__; } } } while (0)
    for (int i = 0; i < w->nrs && !bad; i++) TW_SQ(w->rs[i]);
    for (int i = 0; i < w->na && !bad; i++) {
        const PObj *o = w->a[i];
        for (int r = 0; r < o->nrd; r++) TW_SQ((int)(o->rd[r] >> 8));
        if ((o->kind == PO_RAY || o->kind == PO_CWM) && o->x >= 0 && o->y >= 0) TW_SQ(o->y * 256 + o->x);
    }
    for (int i = 0; i < w->n && !bad; i++) {
        const PObj *o = w->v[i];
        int x0 = 256, y0 = 256, x1 = -1, y1 = -1;
        for (int r = 0; r < o->nrd; r++) {
            int sq = (int)(o->rd[r] >> 8);
            TW_SQ(sq);
            int x = sq & 255, y = sq >> 8;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        if ((o->kind == PO_RAY || o->kind == PO_CWM) && o->x >= 0 && o->y >= 0) TW_SQ(o->y * 256 + o->x);
        if (o->kind == PO_POINT) {
            int cx[2] = { o->x, o->ox }, cy[2] = { o->y, o->oy };
            for (int q = 0; q < 2; q++) {
                if (cx[q] < 0) continue;
                for (int dy = -mr; dy <= mr; dy++) for (int dx = -mr; dx <= mr; dx++) {
                    if ((double)(dx * dx + dy * dy) > m2) continue;
                    int x = cx[q] + dx, y = cy[q] + dy;
                    if (x >= 0 && x <= 255 && y >= 0 && y <= 255) TW_SQ(y * 256 + x);
                }
            }
        }
        if (o->kind == PO_PLAN && x1 >= 0) {
            for (int y = y0 - mr; y <= y1 + mr; y++) for (int x = x0 - mr; x <= x1 + mr; x++)
                if (x >= 0 && x <= 255 && y >= 0 && y <= 255) TW_SQ(y * 256 + x);
        }
    }
#undef TW_SQ
    for (int i = 0; i < n; i++) bm[v[i] >> 5] = 0;
    if (bad) { free(v); return -1; }
    *out = v;
    return n;
}

/* a team record of a new point (r in e->ar or the slot arena; po its part) */
static TBlob *tm_make(Ev *e, Rec *r, PObj *po, uint64_t k1, uint64_t k2, int why, int wa, const PBox *b,
                      double ws, double wc, double wn, double wm, double us) {
    lua_State *L = e->L;
    Job *j = e->job;
    const unsigned char *m = pc_world(L);
    if (!m) return NULL;
    /* no part tree: no read squares to test, no team record */
    if (!po) return NULL;
    TWalk w; memset(&w, 0, sizeof(w));
    if (po) { j->dvis++; tw_add(j, &w, po); tw_anc(e, &w); }
    tw_rec(&w, r, 0);
    int *sq = NULL;
    int nt = tw_squares(e, &w, &sq);
    free(w.a); free(w.rs);
    if (nt < 0) { free(w.v); return NULL; }
    /* a square the record reads changed in this group run (a run goes
     * over ticks): its parts may be of the older map, so it is not shared */
    if (j->dacc) for (int i = 0; i < nt; i++) if (j->dacc[sq[i]]) {
        e->c->tst[TST_PUB_MIX] += 1;
        free(w.v); free(sq);
        return NULL;
    }
    /* pass 1: the record's bytes (a copy to scratch) */
    double rb = 0;
    if (r) {
        Arena *t = &e->tm_tmp;
        if (!t->csz) t->csz = (size_t)256 * 1024;
        if (t->head) { t->head->used = 0; t->cur = t->head; t->ntot = 0; }
        Rl x; memset(&x, 0, sizeof(x));
        x.e = e; x.dst = t; x.map = &e->tm_rl; x.all = 1;
        if (e->tm_rl.n) hm_clear(&e->tm_rl);
        rl_rec(&x, r);
        rb = t->ntot;
    }
    size_t ex = (size_t)w.n * sizeof(TNode) + (size_t)w.nrd * sizeof(uint32_t) + (size_t)w.nch * sizeof(int)
              + (size_t)nt * (sizeof(uint16_t) + 1) + 6 * 16;
    TBlob *tb = (TBlob *)calloc(1, sizeof(TBlob));
    if (!tb) { free(w.v); free(sq); return NULL; }
    tb->ar.csz = (size_t)rb + ex + 256;
    if (r) {
        Rl x; memset(&x, 0, sizeof(x));
        x.e = e; x.dst = &tb->ar; x.map = &e->tm_rl; x.all = 1;
        if (e->tm_rl.n) hm_clear(&e->tm_rl);
        tb->r = rl_rec(&x, r);
    }
    tb->nnd = w.n;
    if (w.n) {
        tb->nd = (TNode *)ar_alloc(L, &tb->ar, sizeof(TNode) * (size_t)w.n);
        tb->rd = (uint32_t *)ar_alloc(L, &tb->ar, sizeof(uint32_t) * (size_t)(w.nrd > 0 ? w.nrd : 1));
        tb->ci = (int *)ar_alloc(L, &tb->ar, sizeof(int) * (size_t)(w.nch > 0 ? w.nch : 1));
        if (e->tm_rl.n) hm_clear(&e->tm_rl);
        for (int i = 0; i < w.n; i++) {
            int isnew;
            HVal *v = hm_put(L, &e->tm_rl, (uint64_t)(uintptr_t)w.v[i], 0x70B1ull, &isnew);
            v->i = i;
        }
        int ri = 0, cii = 0;
        for (int i = 0; i < w.n; i++) {
            const PObj *o = w.v[i];
            TNode *t = &tb->nd[i];
            memset(t, 0, sizeof(*t));
            t->kind = o->kind; t->pq = o->pq; t->x = o->x; t->y = o->y; t->ox = o->ox; t->oy = o->oy;
            t->deg10 = o->deg10; t->slot_k = o->slot_k; t->ka = o->ka; t->kb = o->kb;
            if (o->big) { t->pq_th = o->pq_th; t->pq_dmn = o->pq_dmn; t->pq_dmx = o->pq_dmx; }
            t->rd0 = ri; t->nrd = o->nrd;
            if (o->nrd) memcpy(tb->rd + ri, o->rd, sizeof(uint32_t) * (size_t)o->nrd);
            ri += o->nrd;
            t->ch0 = cii; t->nch = 0;
            for (int c = 0; c < o->nch; c++) {
                HVal *v = o->ch[c] ? hm_find(&e->tm_rl, (uint64_t)(uintptr_t)o->ch[c], 0x70B1ull) : NULL;
                if (!v) continue;
                tb->ci[cii++] = (int)v->i;
                t->nch++;
            }
        }
        hm_clear(&e->tm_rl);
    }
    tb->nt = nt;
    if (nt) {
        tb->tsq = (uint16_t *)ar_alloc(L, &tb->ar, sizeof(uint16_t) * (size_t)nt);
        tb->tv = (uint8_t *)ar_alloc(L, &tb->ar, (size_t)nt);
        for (int i = 0; i < nt; i++) { tb->tsq[i] = (uint16_t)sq[i]; tb->tv[i] = m[sq[i]]; }
    }
    free(sq); free(w.v);
    tb->k1 = k1; tb->k2 = k2; tb->why = why; tb->wa = wa; tb->b = *b;
    tb->w_shot = ws; tb->w_conf = wc; tb->w_nodes = wn; tb->w_memo = wm;
    tb->pn = j->npills; tb->ph = tm_ph(e, j->npills); tb->vh = e->tm_vh;
    tb->tick = e->c->tm_now; tb->us = us; tb->creator = e->c->tm_pn;
    tb->nbytes = sizeof(TBlob) + ar_bytes(&tb->ar);
    if (e->tm_net) {   /* the compact size: PT2_TEAM_NET_LOG only (a walk of the whole record) */
        RH h; memset(&h, 0, sizeof(h));
        rh_rec(&h, tb->r);
        tb->cbytes = h.cb + 24.0 * tb->nnd + 3.0 * (tb->nt + (w.nrd > 0 ? w.nrd : 0)) + 32;
    }
    tb->ref = 1;
    return tb;
}

/* the record goes to this bot's pending list (one more ref) */
static void tm_pub(Ev *e, TStore *s, TBlob *tb) {
    int p = e->c->tm_pn;
    if (p < 0 || p >= TS_P) return;
    tm_inc(&tb->ref);
    tm_lock(&s->lock);
    if (s->mask == e->c->tm_mask && ts_pend_grow((void **)&s->pend[p], &s->cp[p], s->np[p] + 1, sizeof(TPend))) {
        s->pend[p][s->np[p]].b = tb; s->pend[p][s->np[p]].tick = e->c->tm_now; s->np[p]++;
        tm_unlock(&s->lock);
    } else {
        tm_unlock(&s->lock);
        tb_unref(tb);
    }
    e->c->tst[TST_PUB] += 1; e->c->tst[TST_PUB_BYTES] += tb->nbytes;
    if (tb->nbytes > e->c->tst[TST_PUB_BIG]) e->c->tst[TST_PUB_BIG] = tb->nbytes;
}

/* the team record of (k1, k2), with a ref (NULL: none) */
static TBlob *tm_find(Ev *e, TStore *s, uint64_t k1, uint64_t k2) {
    double now = e->c->tm_now;
    TBlob *b = NULL;
    tm_lock(&s->lock);
    if (s->mask == e->c->tm_mask) {
        s->lastacc = now;
        if (e->tm_cap > 0) s->cap = e->tm_cap * (s->members > 0 ? s->members : 1);
        ts_merge(e->L, s, now);
        HVal *v = hm_find(&s->map, k1, k2);
        if (v && v->p) {
            b = (TBlob *)v->p;
            tm_inc(&b->ref);
            if (now > b->lastuse) b->lastuse = now;
        }
    }
    tm_unlock(&s->lock);
    return b;
}

/* may this bot use team record b? 0: yes, else the TST_RJ_* why */
static int tm_check(Ev *e, const TBlob *b) {
    Job *j = e->job;
    if (b->pn > j->npills) return TST_RJ_PILLN;
    if (tm_ph(e, b->pn) != b->ph) return TST_RJ_PILL;
    if (b->vh != e->tm_vh) return TST_RJ_VIEW;
    const unsigned char *m = pc_world(e->L);
    if (!m) return TST_RJ_TERR;
    for (int i = 0; i < b->nt; i++) if (m[b->tsq[i]] != b->tv[i]) return TST_RJ_TERR;
    if (pc_tank_in(e, &b->b)) return TST_RJ_TANK;
    return 0;
}

/* this bot's own parts for team record b (its point part, NULL: none): a
 * part of this job with the same key is used as it is when it is a context
 * part or its store entry is live; else it is made (again) from b */
static PObj *tm_nodes(Ev *e, const TBlob *b) {
    if (!e->pcc_run || !b->nnd || !e->job->pcc) return NULL;
    Job *j = e->job;
    PccJob *pj = j->pcc;
    PObj **loc = (PObj **)malloc(sizeof(PObj *) * (size_t)b->nnd);
    unsigned char *fr = (unsigned char *)calloc((size_t)b->nnd, 1);
    if (!loc || !fr) { free(loc); free(fr); j->dlost = 1; return NULL; }
    for (int i = 0; i < b->nnd; i++) {
        const TNode *t = &b->nd[i];
        HVal *v = hm_find(&pj->om, pt_mix(t->ka + (uint64_t)t->kind * 0x9E3779B97F4A7C15ull), t->kb);
        PObj *o = v ? (PObj *)v->p : NULL;
        int reuse = 0;
        if (o && i > 0) {
            if (t->kind != PO_RAY && t->kind != PO_POINT && t->kind != PO_PLAN) reuse = 1;
            else {
                HMap *sm = t->kind == PO_RAY ? &j->rays : (t->kind == PO_POINT ? &j->pts : &j->pls);
                HVal *sv = hm_find(sm, t->ka, t->kb);
                reuse = sv && sv->p;
            }
        }
        if (!reuse) {
            o = pcc_obj(e, t->kind, t->ka, t->kb, 1);
            if (!o) { free(loc); free(fr); j->dlost = 1; return NULL; }
            o->slot_k = t->slot_k; o->x = t->x; o->y = t->y; o->ox = t->ox; o->oy = t->oy; o->deg10 = t->deg10;
            o->pq = t->pq;
            if (o->big) { o->pq_th = t->pq_th; o->pq_dmn = t->pq_dmn; o->pq_dmx = t->pq_dmx; }
            else o->pq = 0;
            if (t->nrd) {
                if (!pcc_grow((void **)&o->rd, &o->caprd, t->nrd, sizeof(uint32_t))) { free(loc); free(fr); j->dlost = 1; return NULL; }
                memcpy(o->rd, b->rd + t->rd0, sizeof(uint32_t) * (size_t)t->nrd);
            }
            o->nrd = o->nsrt = t->nrd;
            fr[i] = 1;
        }
        loc[i] = o;
    }
    for (int i = 0; i < b->nnd; i++) {
        if (!fr[i]) continue;
        const TNode *t = &b->nd[i];
        for (int c = 0; c < t->nch; c++) pcc_child(e, loc[i], loc[b->ci[t->ch0 + c]]);
    }
    PObj *root = loc[0];
    free(loc); free(fr);
    return root;
}

/* PT2_TEAM_DOLL_SHADOW: the point made fresh (no store, no parts, the
 * work counts put back) against team record b. 1: the same. */
static Rec *eval_point(Ev *e, double px, double py, Extra *extra, int aim_fixed, int nudge, int exact, int lazy, int *why, int *why_arg);
static int tm_shadow(Ev *e, const TBlob *b, double px, double py, int aim_fixed, int nudge, int lazy) {
    size_t o0 = offsetof(Ev, sq_reads), o1 = offsetof(Ev, memo_nodes) + sizeof(double);
    unsigned char sv[1024];
    if (o1 - o0 > sizeof(sv)) return 1;
    memcpy(sv, (unsigned char *)e + o0, o1 - o0);
    double ne = e->n_eval, nr = e->n_reject;
    int rbo = e->rb_on, rbi = e->rb_inf, rba = e->rb_any;
    double bx0 = e->rb_x0, by0 = e->rb_y0, bx1 = e->rb_x1, by1 = e->rb_y1;
    int pr = e->pcc_run;
    Arena *save = e->arp;
    e->pcc_run = 0; e->tm_shrun = 1; e->arp = &e->ar;
    int why = 0, wa = 0;
    Rec *r = eval_point(e, px, py, NULL, aim_fixed, nudge, 0, lazy, &why, &wa);
    e->pcc_run = pr; e->tm_shrun = 0; e->arp = save;
    memcpy((unsigned char *)e + o0, sv, o1 - o0);
    e->n_eval = ne; e->n_reject = nr;
    e->rb_on = rbo; e->rb_inf = rbi; e->rb_any = rba;
    e->rb_x0 = bx0; e->rb_y0 = by0; e->rb_x1 = bx1; e->rb_y1 = by1;
    RH h1, h2; memset(&h1, 0, sizeof(h1)); memset(&h2, 0, sizeof(h2));
    uint64_t g1[16], g2[16];
    memset(g1, 0, sizeof(g1)); memset(g2, 0, sizeof(g2));
    h1.gv = g1; h2.gv = g2;
    if (r) { r->ck1 = b->k1; r->ck2 = b->k2; r->has_ck = 1; }
    rh_rec(&h1, r); rh_rec(&h2, b->r);
    int g0 = -1;
    for (int g = 0; g < 15 && g0 < 0; g++) if (g1[g] != g2[g]) g0 = g;
    int same = why == b->why && wa == b->wa && h1.h == h2.h && (r == NULL) == (b->r == NULL);
    e->c->tst[TST_SH_N] += 1;
    if (!same) {
        e->c->tst[TST_SH_BAD] += 1;
        if (e->c->tst[TST_SH_BAD] <= 50)
            fprintf(stderr, "PT2_TEAM_SHADOW bad p=%d t=%.0f maker=%d made=%.0f nnd=%d nt=%d pcc=%d grp=%d pt=(%.0f,%.0f) why=%d/%d wa=%d/%d rec=%d/%d h=%016llx/%016llx\n",
                e->c->tm_pn, e->c->tm_now, b->creator, b->tick, b->nnd, b->nt, e->pcc_run, g0, px, py, why, b->why, wa, b->wa, r != NULL, b->r != NULL,
                (unsigned long long)h1.h, (unsigned long long)h2.h);
        /* the first ray that differs (its view and its base ray) */
        if (g0 == 2 && r && b->r && r->rays && b->r->rays && e->c->tst[TST_SH_BAD] <= 50) {
            for (int i = 0; i < r->rays->n && i < b->r->rays->n; i++) {
                const Ray *a1 = r->rays->v[i], *a2 = b->r->rays->v[i];
                RH q1, q2; memset(&q1, 0, sizeof(q1)); memset(&q2, 0, sizeof(q2));
                rh_ray(&q1, a1); rh_ray(&q2, a2);
                if (q1.h == q2.h) continue;
                for (int k = 0; k < 2; k++) {
                    const Ray *v = k ? a2 : a1;
                    const Ray *sr = v ? v->src : NULL;
                    fprintf(stderr, "PT2_TEAM_SHADOW ray %s i=%d X=%d ang=%.4f tank=%d t=%.0f link=%d lt=%.0f cov=%.2f fr=%.2f nsq=%d nb=%d end=(%.0f,%.0f) cut=%d ok=%d bar=%.2f"
                            " | src X=%d tank=%d t=%.0f link=%d cov=%.2f fr=%.2f nsq=%d nb=%d end=(%.0f,%.0f)\n",
                            k ? "rec" : "new", i, v ? v->X : -1, v ? v->angle : 0, v ? v->tank : -1, v ? v->t : 0, v ? v->link : -1,
                            v ? v->link_t : 0, v ? v->cover : 0, v ? v->front : 0, v ? v->n_sq : -1, v ? v->n_block : -1,
                            v ? v->end_x : 0, v ? v->end_y : 0, v ? v->cut : -1, v ? v->ok : -1, v ? v->bar : 0,
                            sr ? sr->X : -1, sr ? sr->tank : -1, sr ? sr->t : 0, sr ? sr->link : -1, sr ? sr->cover : 0,
                            sr ? sr->front : 0, sr ? sr->n_sq : -1, sr ? sr->n_block : -1, sr ? sr->end_x : 0, sr ? sr->end_y : 0);
                    for (int q = 0; v && q < v->n_block && q < 8; q++) if (v->blk && v->blk[q])
                        fprintf(stderr, "PT2_TEAM_SHADOW blk %s q=%d sq=%lld shots=%.2f kind=%d t=%.0f pill=%d\n", k ? "rec" : "new", q,
                                (long long)v->blk[q]->sq, v->blk[q]->shots, v->blk[q]->kind, v->blk[q]->t, v->blk[q]->pill);
                }
                break;
            }
        }
    }
    return same;
}

/* PT2_TEAM_NET_LOG: a unique record per team (log only); key, compact
 * bytes and C us */
static void tm_net_unique(Ev *e, int lvl, uint64_t a, uint64_t b, double cb, double us) {
    if (!e->c || !e->c->tm_set) return;
    TStore *s = (TStore *)e->tm_st;
    if (!s || s->mask != e->c->tm_mask || s->src != e->tm_src) { s = ts_get(e->c->tm_mask, e->tm_src); e->tm_st = s; }
    tm_lock(&s->lock);
    if (s->mask == e->c->tm_mask) {
        HMap *m = lvl == 1 ? &s->net1 : (lvl == 2 ? &s->net2 : &s->net4);
        int o = lvl == 1 ? TSS_N1 : (lvl == 2 ? TSS_N2 : TSS_N4);
        int isnew;
        HVal *v = hm_put(e->L, m, a, b, &isnew);
        if (isnew) { v->i = 1; s->st[o] += 1; s->st[o + 1] += cb; s->st[o + 2] += us; }
        /* a big set starts again (the uniques of about one game minute) */
        if (m->n > 200000) hm_clear(m);
    }
    tm_unlock(&s->lock);
}

/* eval_point(px, py, NULL, aim_fixed, nudge, 0, lazy) through the store */
static Rec *eval_point_pc(Ev *e, double px, double py, int aim_fixed, int nudge, int lazy,
                          int *why, int *why_arg) {
    if (!e->pc_on) return eval_point(e, px, py, NULL, aim_fixed, nudge, 0, lazy, why, why_arg);
    uint64_t k1, k2;
    HB(P_hit_key);
    pc_key(e, px, py, aim_fixed, nudge, lazy, &k1, &k2);
    HVal *hv = (e->dl_skip & 17) ? NULL : hm_find(&e->job->pts, k1, k2);
    int tin_ = hv && hv->p ? pc_tank_in(e, &((PEnt *)hv->p)->b) : 0;
    HE();
    DlEv *dle = dle_of(e);
    DlRec dlr;
    uint64_t dlk = 0, dll = 0;
    double dlf = (double)aim_fixed * 4 + (nudge ? 2 : 0) + (lazy ? 1 : 0);
    if (dle) {
        dlk = dle_k(dle_k(dle_k(e->dle_csig, px), py), dlf);
        dll = dle_k(dle_k(dle_k(0x706f696e74000001ull + (uint64_t)e->dle_asq, px), py), dlf);
        dle_rec0(e, &dlr, DLV_PT);
        dlr.osq = (uint16_t)((int)floor(py / 256) * 256 + (int)floor(px / 256));
        dlr.deg10 = (uint16_t)(e->pcc_deg >= 0 ? (int)floor(e->pcc_deg * 10 + 0.5) : 0xFFFF);
        dlr.field = (uint8_t)dlf;
    }
    /* PT2_TEAM_DOLL: a miss in our own store looks in the team store */
    if (!(hv && hv->p) && e->tm_on && !(e->dl_skip & 17)) {
        TStore *ts = tm_store(e);
        TBlob *tb = ts ? tm_find(e, ts, k1, k2) : NULL;
        if (ts) e->c->tst[TST_LOOK] += 1;
        if (ts && !tb) e->c->tst[TST_MISS] += 1;
        if (tb) {
            int rj = tm_check(e, tb);
            if (rj) { e->c->tst[rj] += 1; tb_unref(tb); }
            else {
                PObj *root = e->pcc_run ? tm_nodes(e, tb) : NULL;
                int tsi;
                Arena *tdar = dl_arena(e, &tsi);
                Arena *tsave = e->arp;
                e->arp = tdar;
                PEnt *tpe = NEW(e, PEnt);
                e->arp = tsave;
                memset(tpe, 0, sizeof(*tpe));
                tpe->r = tb->r; tpe->why = tb->why; tpe->wa = tb->wa; tpe->b = tb->b; tpe->si = tsi; tpe->po = root;
                tpe->w_shot = tb->w_shot; tpe->w_conf = tb->w_conf; tpe->w_nodes = tb->w_nodes; tpe->w_memo = tb->w_memo;
                if (e->tm_sh) tm_shadow(e, tb, px, py, aim_fixed, nudge, lazy);
                double hus = tb->us;
                if (tm_hold(e->job, tb)) {
                    int isnew;
                    hv = hm_put(e->L, &e->job->pts, k1, k2, &isnew);
                    hv->p = tpe;
                    tin_ = 0;
                    e->c->tst[TST_HIT] += 1;
                    e->c->tst[TST_HIT_US] += hus;
                }
            }
        }
    }
    if (hv && hv->p) {
        PEnt *pe = (PEnt *)hv->p;
        if (!tin_) {
            e->pc_eh += 1;
            dm_hit(e->L, e->job, DMK_PT, k1, k2);
            if (dle) {
                PObj *po = e->pcc_run ? (PObj *)NULL : NULL;
                HVal *pv = e->job->pcc ? hm_find(&e->job->pcc->om, pt_mix(k1 + (uint64_t)PO_POINT * 0x9E3779B97F4A7C15ull), k2) : NULL;
                po = pv ? (PObj *)pv->p : NULL;
                DlSeen *s = dle_seen(dle, e->dle_src, DLV_PT, dlk, 0);
                dlr.res = (po && po->evrun == e->job->drun) ? DLR_HITRUN : DLR_HIT;
                if (po) po->evrun = e->job->drun;
                dlr.us = s ? s->us : 0;
                dle_put(dle, &dlr);
                dle_loose_set(e, dle, DLV_PT, dll, (const DlCsv *)e->dle_cv);
            }
            HB(P_hit_ref);
            if (e->pcc_run) e->pcc_last_pt = pe->po ? pcc_ref_o(e, pe->po) : pcc_ref(e, PO_POINT, k1, k2);
            HE();
            HB(P_hit_emu);
            if (e->doll) { dl_emu(e, e->pcc_run ? e->pcc_last_pt : NULL, pe->w_shot, pe->w_conf, pe->w_nodes, pe->w_memo); dl_slice(e, 1); }
            HE();
            *why = pe->why; *why_arg = pe->wa;
            if (!pe->r) {
                if (pe->why != W_A_OUT) set_om(e, floor(px / 256), floor(py / 256));
                return NULL;
            }
            HB(P_hit_copy);
            Rec *c = rec_from_store(e, pe->r);
            HE();
            set_om(e, floor(c->px / 256), floor(c->py / 256));
            return c;
        }
        e->pc_et += 1;
        if (dle) dlr.res = DLR_TANK;
    } else {
        e->pc_em += 1;
        if (dle) dle_why(e, dle, &dlr, dlk, dll, (const DlCsv *)e->dle_cv);
    }
    dl_slice(e, 0);
    int dsi;
    Arena *dar = dl_arena(e, &dsi);
    double dnt0 = dar->ntot, *dnb = NULL;
    double dnc0 = e->dl_nbc;   /* the parts made inside this one count as theirs */
    e->dl_nbc = 0;
    int64_t dlt0 = dle ? pf_clock() : 0;
    double dlb0 = dle ? dle_ar_used(dar) : 0;
    double w0s = e->n_shot, w0c = e->casts_confirm, w0n = e->wall_nodes, w0m = e->memo_nodes;
    Arena *save = e->arp;
    /* PT2_V2_DOLL_SCRATCH_OUT: made in e->ar, the kept record copied */
    int so = e->dl_so && e->doll;
    e->arp = so ? &e->ar : dar;
    rb_start(e);
    PObj *po_ = e->pcc_run ? pcc_push(e, PO_POINT, k1, k2) : NULL;
    if (po_) { po_->x = (int)floor(px / 256); po_->y = (int)floor(py / 256); }
    uint64_t dlb_k1 = k1, dlb_k2 = k2;
    int64_t tmt0 = (e->tm_on || e->tm_net) ? pf_clock() : 0;
    Rec *r = eval_point(e, px, py, NULL, aim_fixed, nudge, 0, lazy, why, why_arg);
    double tmus = (e->tm_on || e->tm_net) ? (double)(pf_clock() - tmt0) * pf_tick_us() : 0;
    pcc_pop(e, po_);
    if (e->pcc_run) e->pcc_last_pt = po_;
    PBox b;
    rb_stop(e, &b);
    if (pc_tank_in(e, &b)) {
        e->pc_en += 1;
        if (hv) { hv->p = NULL; dm_drop(e->L, e->job, DMK_PT, k1, k2); }
    } else {
        e->arp = dar;
        PEnt *pe = NEW(e, PEnt);
        memset(pe, 0, sizeof(*pe));
        pe->why = *why; pe->wa = *why_arg; pe->b = b; pe->si = dsi; pe->po = po_;
        dnb = &pe->nb;
        pe->w_shot = e->n_shot - w0s; pe->w_conf = e->casts_confirm - w0c;
        pe->w_nodes = e->wall_nodes - w0n; pe->w_memo = e->memo_nodes - w0m;
        /* PT2_TEAM_DOLL: the kept record is the team record (one copy
         * per team), published to the team at the next tick */
        TStore *ts = tm_store(e);
        TBlob *tb = NULL;
        if (r) { r->ck1 = k1; r->ck2 = k2; r->has_ck = 1; }
        if (ts) {
            tb = tm_make(e, r, po_, k1, k2, *why, *why_arg, &b, pe->w_shot, pe->w_conf, pe->w_nodes, pe->w_memo, tmus);
            if (tb && !tm_hold(e->job, tb)) tb = NULL;
            if (tb) { pe->r = tb->r; tm_pub(e, ts, tb); }
        }
        if (e->tm_net) {
            RH h; memset(&h, 0, sizeof(h));
            rh_rec(&h, r);
            double cb = tb ? tb->cbytes : h.cb + 32;
            e->c->tst[TST_NET2_N] += 1; e->c->tst[TST_NET2_B] += cb; e->c->tst[TST_NET2_US] += tmus;
            tm_net_unique(e, 2, k1, k2 ^ h.h, cb, tmus);
        }
        if (r && !tb) {
            Rec *sn = NEW(e, Rec);
            *sn = *r;
            sn->clear = aims_copy(e, r->clear);
            sn->lanes = lanes_copy(e, r->lanes);
            sn->alsh = 0;
            if (so) {
                /* sn and its clear and lanes are in dar: set their pointers */
                Rl x; rl_start(&x, e, dar);
                rl_rec_f(&x, sn);
                if (sn->lanes) rl_lanes_f(&x, sn->lanes);
                rl_end(&x);
            }
            pe->r = sn;
        }
        int isnew;
        HVal *v = hm_put(e->L, &e->job->pts, k1, k2, &isnew);
        v->p = pe;
    }
    e->arp = save;
    {
        double tot_ = dar->ntot - dnt0;
        if (dnb) { *dnb = tot_ - e->dl_nbc; if (e->doll) dlb_store(e->job, PO_POINT, dlb_k1, dlb_k2, *dnb); dm_store(e->L, e->job, DMK_PT, dlb_k1, dlb_k2, *dnb); }
        e->dl_nbc = dnc0 + tot_;
    }
    if (dle) {
        dlr.us = dle_us(dlt0);
        double b1 = dle_ar_used(dar);
        dlr.bytes = (uint32_t)(b1 > dlb0 ? b1 - dlb0 : 0);
        if (pc_tank_in(e, &b)) dlr.flags |= DF_NOTKEPT;
        if (po_) po_->evrun = e->job->drun;
        dle_put(dle, &dlr);
        if (!(dlr.flags & DF_NOTKEPT)) dle_live(e, dle, DLV_PT, dlk, k1, k2, dlr.us);
        dle_loose_set(e, dle, DLV_PT, dll, (const DlCsv *)e->dle_cv);
    }
    return r;
}

static void plan_key(const Rec *rec, uint64_t *k1, uint64_t *k2) {
    unsigned fl = rec->flags & (RF_KMAX | RF_OMXY | RF_EXTRA_IN);
    uint64_t a = rec->ck1 ^ pt_mix(dbits(rec->omx) + 0x51ull) ^ pt_mix(dbits(rec->omy) * 3 + 0x77ull);
    uint64_t b = rec->ck2 ^ pt_mix(((fl & RF_KMAX) ? dbits(rec->kmax) : 0x12345ull) + fl)
               ^ pt_mix((uint64_t)rec->aims_done * 7 + (uint64_t)(rec->clear ? rec->clear->n : 0) * 131
                        + dbits(rec->nudge_wu));
    *k1 = pt_mix(a); *k2 = pt_mix(b + 0x2545F4914F6CDD1Dull);
}

/* plan_point(rec) through the store: a record from the store (has_ck)
 * that is not covered */
static Rec *plan_point_pc__p(Ev *e, Rec *rec) {
    if (!e->pc_on || !rec->has_ck || rec->covered) return plan_point(e, rec);
    uint64_t k1, k2;
    plan_key(rec, &k1, &k2);
    HVal *hv = (e->dl_skip & 33) ? NULL : hm_find(&e->job->pls, k1, k2);
    DlEv *dle = dle_of(e);
    DlRec dlr;
    uint64_t dlk = 0, dll = 0;
    DlCsv dlc;
    if (dle) {
        unsigned fl = rec->flags & (RF_KMAX | RF_OMXY | RF_EXTRA_IN);
        uint64_t pk = dle_rk(dle, e->dle_src, DLV_PT, rec->ck1, rec->ck2);
        dlc.n = 7;
        dlc.v[0] = (double)(pk >> 11); dlc.v[1] = rec->omx; dlc.v[2] = rec->omy;
        dlc.v[3] = (fl & RF_KMAX) ? rec->kmax : -1; dlc.v[4] = rec->aims_done;
        dlc.v[5] = rec->clear ? rec->clear->n : 0; dlc.v[6] = rec->nudge_wu * 16 + fl;
        dlk = dle_csv_hash(&dlc) ^ 0x706c616e00000001ull;
        dll = dle_k(dle_k(0x706c616e6c000001ull + (uint64_t)e->dle_asq, rec->px), rec->py);
        dle_rec0(e, &dlr, DLV_PL);
        dlr.osq = (uint16_t)((int)floor(rec->py / 256) * 256 + (int)floor(rec->px / 256));
        dlr.deg10 = (uint16_t)((rec->flags & RF_POS) ? (int)floor(rec->deg * 10 + 0.5) : 0xFFFF);
    }
    if (hv && hv->p) {
        PPlan *pp = (PPlan *)hv->p;
        if (!pc_tank_in(e, &pp->b)) {
            e->pc_ph += 1;
            dm_hit(e->L, e->job, DMK_PL, k1, k2);
            if (dle) {
                DlSeen *s = dle_seen(dle, e->dle_src, DLV_PL, dlk, 0);
                HVal *pv = e->job->pcc ? hm_find(&e->job->pcc->om, pt_mix(k1 + (uint64_t)PO_PLAN * 0x9E3779B97F4A7C15ull), k2) : NULL;
                PObj *po = pv ? (PObj *)pv->p : NULL;
                dlr.res = (po && po->evrun == e->job->drun) ? DLR_HITRUN : DLR_HIT;
                if (po) po->evrun = e->job->drun;
                dlr.us = s ? s->us : 0;
                dle_put(dle, &dlr);
                dle_loose_set(e, dle, DLV_PL, dll, dle_csv_ref(dle, &dlc));
            }
            e->planned += 1;
            HB(P_hit_ref);
            PObj *pro = e->pcc_run ? (pp->po ? pcc_ref_o(e, pp->po) : pcc_ref(e, PO_PLAN, k1, k2)) : NULL;
            HE();
            HB(P_hit_emu);
            if (e->doll) dl_emu(e, pro, pp->w_shot, pp->w_conf, pp->w_nodes, pp->w_memo);
            HE();
            HB(P_hit_copy);
            /* every aim done: no write comes, so the stored lists are shared */
            int ash = pp->aims_done >= e->naims;
            Aims *ca = ash ? pp->clr : aims_copy(e, pp->clr);
            Lanes *ls = ash ? pp->lns : lanes_copy(e, pp->lns);
            rec->clear = ca; rec->lanes = ls; rec->aims_done = pp->aims_done; rec->alsh = ash;
            rec->wb = pp->wb;
            if (pp->has_sm) {
                SlotMemo *m = NEW(e, SlotMemo);
                *m = pp->sm; m->cap = m->n;   /* a new memo entry gets new arrays */
                rec->sm = m;
            } else rec->sm = NULL;
            if (!pp->out) {
                rec->plan = pp->plan; rec->extra = pp->extra; rec->flags |= RF_PLAN;
                HE();
                return rec;
            }
            Rec *c = NEW(e, Rec);
            *c = *pp->out;
            memset(&c->m, 0, sizeof(c->m)); memset(&c->m_ri, 0, sizeof(c->m_ri));
            c->clear = ca; c->lanes = ls; c->alsh = ash;
            HE();
            return c;
        }
        e->pc_pt += 1;
        if (dle) dlr.res = DLR_TANK;
    } else {
        e->pc_pm += 1;
        if (dle) dle_why(e, dle, &dlr, dlk, dll, &dlc);
    }
    int dsi;
    Arena *dar = dl_arena(e, &dsi);
    double dnt0 = dar->ntot, *dnb = NULL;
    double dnc0 = e->dl_nbc;   /* the parts made inside this one count as theirs */
    e->dl_nbc = 0;
    int64_t dlt0 = dle ? pf_clock() : 0;
    double dlb0 = dle ? dle_ar_used(dar) : 0;
    double w0s = e->n_shot, w0c = e->casts_confirm, w0n = e->wall_nodes, w0m = e->memo_nodes;
    Arena *save = e->arp;
    /* PT2_V2_DOLL_SCRATCH_OUT: made in e->ar, the kept record copied */
    int so = e->dl_so && e->doll;
    e->arp = so ? &e->ar : dar;
    rb_start(e);
    PObj *po_ = e->pcc_run ? pcc_push(e, PO_PLAN, k1, k2) : NULL;
    uint64_t dlb_k1 = 0, dlb_k2 = 0;
    /* PT2_V2_DOLL: the plan takes the point's record (its clear aims,
     * lanes): the point's part is its child, so a dropped point drops it */
    if (po_ && e->doll) {
        HVal *pv = hm_find(&e->job->pcc->om, pt_mix(rec->ck1 + (uint64_t)PO_POINT * 0x9E3779B97F4A7C15ull), rec->ck2);
        PObj *pto = pv ? (PObj *)pv->p : NULL;
        if (!pto) e->job->dlost = 1;
        else if (pto != po_) {
            int have = 0;
            for (int i = 0; i < po_->nch; i++) if (po_->ch[i] == pto) { have = 1; break; }
            if (!have) {
                if (!pcc_grow((void **)&po_->ch, &po_->capch, po_->nch + 1, sizeof(PObj *))) e->job->dlost = 1;
                else { po_->ch[po_->nch++] = pto; e->job->pcc->gedit++; }
            }
        }
    }
    Rec *res = plan_point(e, rec);
    pcc_pop(e, po_);
    PBox b;
    rb_stop(e, &b);
    if (pc_tank_in(e, &b)) {
        e->pc_pn += 1;
        if (hv) { hv->p = NULL; dm_drop(e->L, e->job, DMK_PL, k1, k2); }
    } else {
        e->arp = dar;
        PPlan *pp = NEW(e, PPlan);
        memset(pp, 0, sizeof(*pp));
        pp->b = b; pp->si = dsi; pp->po = po_;
        dnb = &pp->nb;
        pp->w_shot = e->n_shot - w0s; pp->w_conf = e->casts_confirm - w0c;
        pp->w_nodes = e->wall_nodes - w0n; pp->w_memo = e->memo_nodes - w0m;
        pp->clr = aims_copy(e, rec->clear);
        pp->lns = lanes_copy(e, rec->lanes);
        pp->aims_done = rec->aims_done;
        pp->wb = rec->wb;
        if (rec->sm) { pp->sm = *rec->sm; pp->has_sm = 1; }
        if (res == rec) { pp->plan = rec->plan; pp->extra = rec->extra; }
        else {
            Rec *o = NEW(e, Rec);
            *o = *res;
            o->clear = NULL; o->lanes = NULL; o->alsh = 0;
            pp->out = o;
        }
        if (so) {
            Rl x; rl_start(&x, e, dar);
            if (pp->lns) rl_lanes_f(&x, pp->lns);
            pp->wb = rl_wb(&x, pp->wb);
            if (pp->has_sm) rl_sm_f(&x, &pp->sm);
            pp->plan = rl_plan(&x, pp->plan);
            pp->extra = rl_extra(&x, pp->extra);
            if (pp->out) rl_rec_f(&x, pp->out);
            rl_end(&x);
        }
        int isnew;
        HVal *v = hm_put(e->L, &e->job->pls, k1, k2, &isnew);
        v->p = pp;
        dlb_k1 = k1; dlb_k2 = k2;
    }
    e->arp = save;
    {
        double tot_ = dar->ntot - dnt0;
        if (dnb) { *dnb = tot_ - e->dl_nbc; if (e->doll) dlb_store(e->job, PO_PLAN, dlb_k1, dlb_k2, *dnb); dm_store(e->L, e->job, DMK_PL, dlb_k1, dlb_k2, *dnb); }
        e->dl_nbc = dnc0 + tot_;
    }
    if (dle) {
        dlr.us = dle_us(dlt0);
        double b1 = dle_ar_used(dar);
        dlr.bytes = (uint32_t)(b1 > dlb0 ? b1 - dlb0 : 0);
        if (pc_tank_in(e, &b)) dlr.flags |= DF_NOTKEPT;
        if (po_) po_->evrun = e->job->drun;
        dle_put(dle, &dlr);
        if (!(dlr.flags & DF_NOTKEPT)) dle_live(e, dle, DLV_PL, dlk, k1, k2, dlr.us);
        dle_loose_set(e, dle, DLV_PL, dll, dle_csv_ref(dle, &dlc));
    }
    return res;
}

static Rec *plan_point_pc(Ev *e, Rec *rec) {
    HB(P_plan_pc);
    PCC_IN(e, PO_POST, pcc_rdeg(rec));
    Rec *r_ = plan_point_pc__p(e, rec);
    PCC_OUT(e);
    HE();
    return r_;
}

/* the bytes of an arena's chunks */
static double ar_bytes(const Arena *a) { return a->cb; }

/* PT2_V2_DOLL: a group run goes over ticks, and the map can change and
 * change back in it. Each evaluate start and step adds the map's changes
 * from the job's snap to dacc (doll_sync takes them too) and snaps again.
 * dacc keeps a forest only change as CH_F; doll_sync makes it CH_T when
 * forest is not see-through. */
static const unsigned char *pc_world(lua_State *L);
static void dl_class(unsigned a, unsigned b, int ft, unsigned char *out) {
    a &= 0x0F; b &= 0x0F;
    if (a == b) return;
    int fa = (a == 5 || a == 13), fb = (b == 5 || b == 13);
    unsigned ga = fa ? a + 2 : a, gb = fb ? b + 2 : b;
    if (ga != gb || (fa != fb && !ft)) *out |= 1;   /* CH_T */
    else if (fa != fb) *out |= 2;                   /* CH_F */
}
static void dl_track(lua_State *L, Job *j) {
    if (!j || !j->doll || !j->dsnap_set || !j->dsnap) return;
    const unsigned char *m = pc_world(L);
    if (!m || memcmp(j->dsnap, m, PT2_MAP_SQ) == 0) return;
    if (!j->dacc) j->dacc = (unsigned char *)calloc(PT2_MAP_SQ, 1);
    if (!j->dacc) { j->dlost = 1; return; }
    for (int k = 0; k < PT2_MAP_SQ; k++) if (j->dsnap[k] != m[k]) dl_class(j->dsnap[k], m[k], 1, &j->dacc[k]);
    memcpy(j->dsnap, m, PT2_MAP_SQ);
}

/* csig: the inputs of this run that the kept parts read and that are the
 * same over the run. A change gives other keys (the old parts are not
 * found). */
static void cs_add(uint64_t *h, double v) { *h = pt_mix(*h ^ dbits(v)) + 0x9E3779B97F4A7C15ull; }
static uint64_t pc_csig(Ev *e, int world) {
    lua_State *L = e->L;
    uint64_t h = 0x84222325CBF29CE4ull;
    const double v[] = {
        e->A, e->finish, e->co, e->lazy, e->chains, e->max_chain, e->link_covers, e->link_clear_front,
        e->link_cut_min_shots, e->orth_only, e->aim_nudge, e->nudge_step_wu, e->nudge_max_steps,
        e->pill_range, e->range_margin, e->blocker_min_dist, e->num_pill_blockers, e->pill_drop_shots,
        e->wall_shots, e->build_max, e->build_cost, e->bar_single, e->bar_chain, e->bar_other,
        e->aim_nb_on, e->min_lane_brad, e->naims, e->aim9, e->wall_memo, e->wall_memo_max, e->wkey,
        e->T_BUILDING, e->T_HALFBUILD, e->T_BOAT, e->T_FOREST, e->e_wall_shots, e->e_half_wall_shots,
        e->e_boat_shots, e->forest_transparent, e->sh_speed, e->sh_add, e->sh_life, e->sh_hit_r,
        e->pill_len, e->ts_boats, e->no_builder, e->cr_on, e->cr_max, e->cr_stuck, e->bs_on, e->ba_tab,
        e->n_map, e->n_stay, e->n_std, e->n_bld, e->nb_n, e->st_n, e->ts_life,
        e->ts_s1, e->ts_slast, e->ts_step, e->ts_hit, e->ps_s1, e->ps_slast, e->ps_step, e->ps_hit,
        e->has_env_speed, e->env_speed, e->keep_all, e->has_band, e->radius, e->approach_offset
    };
    /* world: the run inputs the job's rays, sqm and sqf read (not the
     * goal pill, finish or the chain skip set; not co, lazy or
     * num_pill_blockers either: only the points and plans read them, and
     * their keys hold the full csig) */
    for (size_t i = world ? 2 : 0; i < sizeof(v) / sizeof(v[0]); i++) {
        if (world && e->dl_narrow && (i == 2 || i == 3 || i == 16)) continue;
        cs_add(&h, v[i]);
    }
    for (int i = 0; i < PT2_TT_N; i++) cs_add(&h, e->std_ok[i]);
    for (int i = 0; i < e->nb_n; i++) cs_add(&h, e->nb[i]);
    for (int i = 0; i < 4 * e->st_n; i++) cs_add(&h, e->st_r[i]);
    if (world) return h;
    /* PT2_DG_KCAP / PT2_DG_TRIES: a capped pass keeps its own plans */
    if (e->dg_kcap_now > 0) cs_add(&h, 1000 + e->dg_kcap_now);
    if (e->dg_tries_now > 0) cs_add(&h, 2000 + e->dg_tries_now);
    /* the chain skip set (inp.chain_skip): its pills, in any order */
    uint64_t sk = 0;
    if (lua_istable(L, S_CHAIN_SKIP)) {
        lua_pushnil(L);
        while (lua_next(L, S_CHAIN_SKIP)) {
            if (lua_toboolean(L, -1) && lua_istable(L, -2)) {
                int k = pill_index(e, -2);
                sk += pt_mix((uint64_t)k * 2654435761ull + 17);
            }
            lua_pop(L, 1);
        }
    }
    cs_add(&h, (double)(sk >> 11));
    return h;
}

static void pc_pill_remap(lua_State *L, Job *j);
static void pcc_begin(Ev *e, Job *j, int prun);

/* PT2_V2_DOLL: the filter answer row of this slot, ring kind and ring
 * index (NULL: none, or out of range) */
static PccFlt *flt_row(Ev *e) {
    PccJob *pj = e->pcc_run ? e->job->pcc : NULL;
    int si = e->pcc_slot, f = e->far ? 1 : 0, r = e->ri;
    if (!pj || si < 0 || si >= PCC_MAXSLOT || r < 0 || r >= PCC_FRN || e->nsteps > PCC_FSN) return NULL;
    PccFlt *row = pj->fr[si][f][r];
    if (!row) row = pj->fr[si][f][r] = (PccFlt *)calloc(PCC_FSN, sizeof(PccFlt));
    return row;
}
/* flt look up through the row (exact: an entry of the row is in flt) */
static int flt_get(Ev *e, int s, uint64_t k1, uint64_t k2, int64_t *out) {
    PccFlt *row = flt_row(e);
    unsigned g = e->job->flt_gen + 1;
    if (row && row[s].g == g && row[s].k1 == k1 && row[s].k2 == k2) { *out = row[s].v; dm_hit(e->L, e->job, DMK_FLT, k1, k2); return 1; }
    HVal *v = hm_find(&e->job->flt, k1, k2);
    if (!v) return 0;
    *out = v->i;
    dm_hit(e->L, e->job, DMK_FLT, k1, k2);
    if (row) { row[s].k1 = k1; row[s].k2 = k2; row[s].v = v->i; row[s].g = g; }
    return 1;
}
static void flt_row_put(Ev *e, int s, uint64_t k1, uint64_t k2, int64_t v) {
    PccFlt *row = flt_row(e);
    if (row) { row[s].k1 = k1; row[s].k2 = k2; row[s].v = v; row[s].g = e->job->flt_gen + 1; }
}
static const unsigned char *pc_world(lua_State *L);

static double score_fn_call(Ev *e, double deg, double mx, double my, double cx, double cy);
/* PT2_DG_REUSE: score_fn reads only deg, mx and my (not cx, cy), and its
 * inputs do not change in one evaluate, so a repeat (deg, mx, my) on
 * another ring takes the first answer */
static double score_fn(Ev *e, double deg, double mx, double my, double cx, double cy) {
    if (!e->dg_reuse) return score_fn_call(e, deg, mx, my, cx, cy);
    if (!e->dg_sk) {
        e->dg_scap = 4096;
        e->dg_sk = NEWN(e, double, e->dg_scap); e->dg_sv = NEWN(e, double, e->dg_scap);
        for (int i = 0; i < e->dg_scap; i++) e->dg_sk[i] = -1;
    }
    double key = floor(deg * 16 + 0.5) * 65536 + my * 256 + mx;
    uint64_t h = pt_mix(dbits(key)) & (uint64_t)(e->dg_scap - 1);
    for (int n = 0; n < e->dg_scap; n++) {
        if (e->dg_sk[h] == key) return e->dg_sv[h];
        if (e->dg_sk[h] < 0) {
            double v = score_fn_call(e, deg, mx, my, cx, cy);
            e->dg_sk[h] = key; e->dg_sv[h] = v;
            return v;
        }
        h = (h + 1) & (uint64_t)(e->dg_scap - 1);
    }
    return score_fn_call(e, deg, mx, my, cx, cy);
}
static double score_fn_call(Ev *e, double deg, double mx, double my, double cx, double cy) {
    lua_State *L = e->L;
    lua_pushvalue(L, S_SCORE_FN);
    lua_pushnumber(L, deg); lua_pushnumber(L, mx); lua_pushnumber(L, my);
    lua_pushnumber(L, cx); lua_pushnumber(L, cy);
    int64_t pt_s0 = t_pf ? pf_clock() : 0;
    PLC(P_cb_score_fn, L, 5, 1);
    if (t_pf) { t_pf->cnt[C_pt_score_fn_t] += (double)(pf_clock() - pt_s0); t_pf->cnt[C_pt_score_fn_n] += 1; }
    double v = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return v;
}

/* PT2_DG_FINE: is the standoff point in a blocker shadow? A pill X in
 * range has a wedge (wall, forest, boat, ally pill) that covers or may
 * cover its shell path to the point (predict on the centre wedges of X;
 * built blockers are not in the wedges). */
static int dg_shadow(Ev *e, double px, double py) {
    PList *T = pills_in_range(e, px, py);
    for (int i = 0; i < T->n; i++) {
        Pred pr;
        predict(e, centre_wedges(e, T->v[i]), px, py, &pr);
        if (pr.cover > 0 || !pr.sure) return 1;
    }
    return 0;
}

static void points_of_ring__p(Ev *e) {
    lua_State *L = e->L;
    e->np = 0;
    e->nsteps = floor(360 / e->angle_step + 0.5);
    int need = (int)(e->nsteps > 0 ? e->nsteps : 0) + 1;
    if (need > e->cap_pp) {
        e->cap_pp = need;
        e->pp_deg = NEWN(e, double, need); e->pp_cx = NEWN(e, double, need); e->pp_cy = NEWN(e, double, need);
        e->pp_mx = NEWN(e, double, need); e->pp_my = NEWN(e, double, need);
        e->pp_px = NEWN(e, double, need); e->pp_py = NEWN(e, double, need);
        e->pp_hasA = NEWN(e, int, need); e->pp_cant = NEWN(e, int, need);
    }
    PccSave pfs_ = { e->pcc_ctx, e->pcc_deg };
    if (e->dg_reuse && !e->dg_ban) {
        e->dg_nban = need;
        e->dg_ban = NEWN(e, signed char, need);
        memset(e->dg_ban, -1, (size_t)need);
    }
    for (double s = 0; s <= e->nsteps - 1; s++) {
        double deg = s * e->angle_step;
        /* PT2_DG_LOCAL_WIN: only the points near dg_center */
        if (e->dg_win > 0) {
            double dd = fabs(fmod(deg - e->dg_center + 540.0, 360.0) - 180.0);
            if (dd > e->dg_win + 1e-9) continue;
        }
        /* PT2_DG_STEP: a coarse point, else (PT2_DG_FINE) only a point in
         * a blocker shadow (dg_shadow) */
        int dg_skip = 0;
        if (e->dg_step > 1) {
            int ph = e->dg_stagger ? (e->ri % e->dg_step) : 0;
            dg_skip = (((int)s + e->dg_step - ph) % e->dg_step) != 0;
            if (dg_skip && !e->dg_fine) continue;
        }
        if (e->pcc_run) (void)pcc_enter(e, PO_FILT, deg);
        if (lua_toboolean(L, S_BANNED)) {
            int ban = -1;
            if (e->dg_ban && (int)s < e->dg_nban) ban = e->dg_ban[(int)s];
            if (ban < 0) {
                lua_pushvalue(L, S_BANNED);
                lua_pushnumber(L, deg);
                PLC(P_cb_banned, L, 1, 1);
                ban = lua_toboolean(L, -1);
                lua_pop(L, 1);
                if (e->dg_ban && (int)s < e->dg_nban) e->dg_ban[(int)s] = (signed char)ban;
            }
            if (ban) continue;
        }
        double cx = e->pcx + sin(deg * PT2_LUA_RAD) * e->R;
        double cy = e->pcy - cos(deg * PT2_LUA_RAD) * e->R;
        if (dg_skip && !dg_shadow(e, floor(cx * 256), floor(cy * 256))) continue;
        double mx = floor(cx), my = floor(cy);
        pc_mark(e, mx, my, PCM_RING);
        /* PT2_V2_CACHE: the quick filter's answer for this ring point
         * (bit 1 kept, 2 the point passes, 4 hasA, 8 cant); banned above
         * stays fresh; a Lua stay_in or standable (no C list) stays fresh */
        int64_t fa = 0;
        uint64_t fk1 = 0, fk2 = 0;
        int fon = e->pc_on && e->n_stay && e->n_std;
        DlEv *dle = fon && e->doll ? dle_of(e) : NULL;
        DlRec dlr;
        uint64_t dlk = 0, dll = 0;
        int64_t dlt0 = 0;
        if (fon) {
            /* PT2_V2_DOLL: the answer reads only the world inputs (wsig),
             * the goal pill A and the map (doll_sync drops changed ring
             * squares and pills), so its key is narrower than csig */
            uint64_t fsig = e->doll && e->dl_narrow ? pt_mix(e->job->wsig ^ pt_mix(dbits(e->A) + 0x243f6a8885a308d3ull)) : e->csig;
            fk1 = pt_mix(fsig ^ dbits(cx) ^ 0x6a09e667f3bcc909ull);
            fk2 = pt_mix(dbits(cy) + pt_mix(dbits(e->R) ^ dbits(deg)));
            if (!(e->dl_skip & 4)) (void)flt_get(e, (int)s, fk1, fk2, &fa);
        }
        if (dle) {
            dlk = dle_k(dle_k(dle_k(dle_k(e->dle_csig ^ 0x666c740000000001ull, cx), cy), e->R), deg);
            dll = dle_k(dle_k(dle_k(dle_k(0x666c746c00000001ull + (uint64_t)e->dle_asq, cx), cy), e->R), deg);
            dle_rec0(e, &dlr, DLV_FLT);
            dlr.osq = (uint16_t)((mx >= 0 && mx <= 255 && my >= 0 && my <= 255) ? (int)(my * 256 + mx) : 0xFFFF);
            dlr.deg10 = (uint16_t)(int)floor(deg * 10 + 0.5);
            if (fa & 1) {
                DlSeen *s = dle_seen(dle, e->dle_src, DLV_FLT, dlk, 0);
                dlr.res = DLR_HIT; dlr.us = s ? s->us : 0; dlr.field = (uint8_t)(fa & 15);
                dle_put(dle, &dlr);
                dle_loose_set(e, dle, DLV_FLT, dll, (const DlCsv *)e->dle_cv);
                dle = NULL;
            } else {
                dle_why(e, dle, &dlr, dlk, dll, (const DlCsv *)e->dle_cv);
                dlt0 = pf_clock();
            }
        }
        /* PT2_V2_DOLL: the entry also keeps its ring square and its slot
         * (the A square), for doll_sync (bits 8 and up; the answer is in
         * bits 0 to 3) */
        int64_t fx = 0;
        if (fon && e->doll) {
            Pill *GA = PI(e, e->A);
            int64_t sqc = (mx >= 0 && mx <= 255 && my >= 0 && my <= 255) ? (int64_t)(my * 256 + mx) : 0xFFFF;
            fx = (sqc << 8) | ((int64_t)(GA->my * 256 + GA->mx) << 24);
        }
        int pass;
        if (fa & 1) pass = (fa & 2) != 0;
        else pass = in_map(e, mx, my) && stay_in(e, mx, my) && standable(e, mx, my);
        if (pass) {
            e->n_eval += 1;
            PC(C_ring_points, 1);
            double px = floor(cx * 256), py = floor(cy * 256);
            int hasA, is_cant = 0;
            if (fa & 1) { hasA = (fa & 4) != 0; is_cant = (fa & 8) != 0; }
            else {
                hasA = A_in_range(e, px, py);
                if (hasA) is_cant = cant(e, e->asets, px, py);
            }
            if (hasA) { if (is_cant) e->cant += 1; else e->survive += 1; }
            if (fon && !(fa & 1)) {
                int isnew;
                HVal *v = hm_put(L, &e->job->flt, fk1, fk2, &isnew);
                /* PT2_V2_DOLL_WEDGE_NARROW: the standoff point in its square
                 * (bits 40 to 55), for the cant test of doll_sync */
                int64_t fo = fx ? ((((int64_t)(px - mx * 256) & 255) << 40) | (((int64_t)(py - my * 256) & 255) << 48)) : 0;
                v->i = (1 | 2 | (hasA ? 4 : 0) | (is_cant ? 8 : 0)) | fx | fo;
                flt_row_put(e, (int)s, fk1, fk2, v->i);
                dm_store(L, e->job, DMK_FLT, fk1, fk2, 0);
                if (dle) {
                    dlr.us = dle_us(dlt0); dlr.field = (uint8_t)(1 | 2 | (hasA ? 4 : 0) | (is_cant ? 8 : 0));
                    dle_put(dle, &dlr);
                    dle_live(e, dle, DLV_FLT, dlk, fk1, fk2, dlr.us);
                    dle_loose_set(e, dle, DLV_FLT, dll, (const DlCsv *)e->dle_cv);
                }
            }
            int q = e->np++;
            e->pp_deg[q] = deg; e->pp_cx[q] = cx; e->pp_cy[q] = cy; e->pp_mx[q] = mx; e->pp_my[q] = my;
            e->pp_px[q] = px; e->pp_py[q] = py; e->pp_hasA[q] = hasA; e->pp_cant[q] = is_cant;
        } else if (fon && !(fa & 1)) {
            int isnew;
            HVal *v = hm_put(L, &e->job->flt, fk1, fk2, &isnew);
            v->i = 1 | fx;
            flt_row_put(e, (int)s, fk1, fk2, v->i);
            dm_store(L, e->job, DMK_FLT, fk1, fk2, 0);
            if (dle) {
                dlr.us = dle_us(dlt0); dlr.field = 1;
                dle_put(dle, &dlr);
                dle_live(e, dle, DLV_FLT, dlk, fk1, fk2, dlr.us);
                dle_loose_set(e, dle, DLV_FLT, dll, (const DlCsv *)e->dle_cv);
            }
        }
    }
    pcc_leave(e, pfs_);
}
static void points_of_ring(Ev *e) { PT_ENTER(C_pt_filter_t); PB(P_points_of_ring); points_of_ring__p(e); PE(); PT_LEAVE(C_pt_filter_t); }

static void point_of_ring__p(Ev *e, int q) {
    double deg = e->pp_deg[q], cx = e->pp_cx[q], cy = e->pp_cy[q], mx = e->pp_mx[q], my = e->pp_my[q];
    double px = e->pp_px[q], py = e->pp_py[q];
    Rec *rec = NULL;
    int why = W_NONE, wa = 0;
    if (!e->pp_hasA[q]) why = W_A_OUT;
    else if (e->pp_cant[q]) why = W_CANT;
    else {
        int64_t pt_e0 = t_pf ? pf_clock() : 0;
        if (t_pf) { t_pt_tank = 0; t_pt_aim = 0; }
        e->pcc_last_pt = NULL;
        rec = eval_point_pc(e, px, py, 0, 1, e->lazy, &why, &wa);
        if (t_pf) {
            int64_t pt_e1 = pf_clock();
            int64_t pa = t_pt_aim ? t_pt_aim : pt_e1;
            double *k = t_pf->cnt;
            uint64_t key = (uint64_t)PT_KEY(e, deg);
            k[C_pt_shot_t] += (double)(pa - pt_e0);
            if (!rec) { k[C_pt_rej_t] += (double)(pt_e1 - pa); k[C_pt_rej_n] += 1; }
            else if (rec->flags & RF_LAZY) { k[C_pt_stub_t] += (double)(pt_e1 - pa); k[C_pt_stub_n] += 1; t_pf->pt_stub_h ^= pt_mix(key); }
            else { k[C_pt_ray_t] += (double)(pt_e1 - pa); k[C_pt_full_rec] += 1; t_pf->pt_rec_h ^= pt_mix(key); }
            if (rec) k[C_pt_shot_ok] += 1;
            if (t_pt_tank) { k[C_pt_tank_pts] += 1; if (!rec) k[C_pt_tank_rej] += 1; }
        }
    }
    if (rec) {
        if (rec->nudge_wu > 0) {
            cx = rec->px / 256; cy = rec->py / 256;
            mx = floor(cx); my = floor(cy);
        }
        rec->deg = deg; rec->cx = cx; rec->cy = cy; rec->mx = mx; rec->my = my; rec->radius = e->R;
        rec->flags |= RF_POS;
        rec->base = score_fn(e, deg, mx, my, cx, cy);
        rec->flags |= RF_BASE;
        double ax = cx + sin(deg * PT2_LUA_RAD) * e->approach_offset;
        double ay = cy - cos(deg * PT2_LUA_RAD) * e->approach_offset;
        rec->omx = floor(ax); rec->omy = floor(ay); rec->flags |= RF_OMXY;
        if (e->pcc_run && e->pcc_last_pt) { e->pcc_last_pt->ox = (int)rec->omx; e->pcc_last_pt->oy = (int)rec->omy; }
        pc_mark(e, mx, my, PCM_RING);
        pc_mark(e, rec->omx, rec->omy, PCM_RING);
        vec_push(e, &e->cands, &e->ncands, &e->cap_cands, rec);
    } else {
        e->n_reject += 1;
        if (e->keep_all) {
            Reject *rj = NEW(e, Reject);
            rj->deg = deg; rj->cx = cx; rj->cy = cy; rj->mx = mx; rj->my = my; rj->why = why; rj->why_arg = wa;
            all_push(e, NULL, rj);
        }
    }
}
static void point_of_ring(Ev *e, int q) { PT_ENTER(C_pt_ring_t); if (t_pf) t_pf->cnt[C_pt_ring_n] += 1; PB(P_point_of_ring); PCC_IN(e, PO_FILT, e->pp_deg[q]); point_of_ring__p(e, q); PCC_OUT(e); PE(); PT_LEAVE(C_pt_ring_t); }

/* the full record of a lazy stub q */
static Rec *full_of__p(Ev *e, Rec *q) {
    int why, wa;
    Rec *full = eval_point_pc(e, q->px, q->py, q->aim_idx, 0, 0, &why, &wa);
    if (!full) luaL_error(e->L, "gh_pt2_v2: a lazy point has no full record");
    full->nudge_wu = q->nudge_wu;
    full->deg = q->deg; full->cx = q->cx; full->cy = q->cy; full->mx = q->mx; full->my = q->my;
    full->radius = q->radius; full->flags |= RF_POS;
    full->base = q->base; full->flags |= RF_BASE;
    full->omx = q->omx; full->omy = q->omy; full->flags |= RF_OMXY;
    return full;
}
static Rec *full_of(Ev *e, Rec *q) { PT_ENTER(C_pt_full_of_t); if (pt_mine_) t_pf->cnt[C_pt_full_of_n] += 1; PB(P_full_of); PCC_IN(e, PO_FILT, pcc_rdeg(q)); Rec * r_ = full_of__p(e, q); PCC_OUT(e); PE(); PT_LEAVE(C_pt_full_of_t); return r_; }

static double qsf_key(const Rec *r) { return (r->safe ? 1000 : 0) + r->kills; }
static int qsf_on(Ev *e) { return e->qsf && e->has_band && e->band > 0; }

/* M.qsf_note: each scored record's score into the floor */
static void qsf_note(Ev *e) {
    for (int i = 1; i <= e->nscored; i++) {
        Rec *r = e->scored[i];
        double k = qsf_key(r);
        int j;
        for (j = 0; j < e->nqf; j++) if (e->qf_key[j] == k) break;
        if (j == e->nqf) {
            if (e->nqf >= 64) luaL_error(e->L, "gh_pt2_v2: too many floor keys");
            e->qf_key[j] = k; e->qf_min[j] = r->score; e->nqf++;
        } else if (r->score < e->qf_min[j]) e->qf_min[j] = r->score;
    }
}

static void scored_push(Ev *e, Rec *r) { vec_push(e, &e->scored, &e->nscored, &e->cap_scored, r); }

/* evaluate_lua as a resumable step: 0 = stopped for a yield, 1 = done */
static int ev_run(Ev *e) {
    Rec *rec, *fin;
    switch (e->pc) {
    case 0:
    dg_again:
        /* PT2_FARTHEST_RING: the rings are ring_radii (absolute, far to
         * near), every one runs; else radius + radii_offsets */
        for (e->ri = 0; e->ri < (e->far ? e->nring : e->nradii); e->ri++) {
            e->R = e->far ? e->ring[e->ri] : e->radius + e->radii[e->ri];
            e->ncands = 0;
            if (t_pf && e->ri == 0) {
                t_pf->cnt[C_pt_evals] += 1;
                if (e->lazy) t_pf->cnt[C_pt_lazy_evals] += 1;
            }
            points_of_ring(e);
            if (!e->has_surv1) {
                e->surv1 = e->survive; e->has_surv1 = 1;
                UNIT(1, SLICE_PER_SURVIVOR * e->surv1, 1);
            }
            for (e->q = 0; e->q < e->np; e->q++) {
                point_of_ring(e, e->q);
                UNIT(2, 0, 0);
            }
            if (!e->lazy) lsort(e->L, (void **)e->cands, e->ncands, pre_rank, NULL);
            e->lone_r = e->ncands > 0;
            for (int i = 1; i <= e->ncands; i++) if (e->cands[i]->T->n != 1) { e->lone_r = 0; break; }
            e->nscored = 0;
            e->has_singles_co = 0;
            if (e->lazy) {
                e->nsingles = 0;
                e->singles = NEWN(e, Rec *, e->ncands + 1);
                for (e->ci = 1; e->ci <= e->ncands; e->ci++) {
                    rec = e->cands[e->ci];
                    if (rec->flags & RF_LAZY) { e->singles[++e->nsingles] = rec; continue; }
                    PT_PH(1);
                    fin = plan_point_pc(e, rec);
                    carry(fin, rec);
                    score_of(e, fin);
                    scored_push(e, fin);
                    UNIT(3, 0, 0);
                }
                e->co_bc = e->build_cost;
                e->sb = e->wall_shots;
                if (e->co) e->has_singles_co = 1;
                if (e->num_pill_blockers > 0 && e->pill_drop_shots > e->sb) e->sb = e->pill_drop_shots;
                if (!e->co) {
                    for (int i = 1; i <= e->nsingles; i++) {
                        Rec *q = e->singles[i];
                        q->lb = q->base + kmin_of(e, q->a_need) * e->co_bc;
                        q->flags |= RF_LB;
                    }
                }
                lsort(e->L, (void **)e->singles, e->nsingles, single_lt, NULL);
                if (t_pf) t_pf->cnt[C_pt_singles] += e->nsingles;
                e->has_m = 0;
                if (!e->co) {
                    for (e->ci = 1; e->ci <= e->nsingles; e->ci++) {
                        Rec *q = e->singles[e->ci];
                        if (e->has_m && q->lb > e->m + e->band) {
                            e->plan_skipped += e->nsingles - e->ci + 1;
                            if (t_pf) t_pf->cnt[C_pt_plan_skipped] += e->nsingles - e->ci + 1;
                            break;
                        }
                        if (t_pf) {
                            t_pf->cnt[C_pt_single_plans] += 1;
                            if (t_pf->pt_ncut < PT_CUT_MAX) t_pf->pt_cut[t_pf->pt_ncut++] = PT_KEY(e, q->deg);
                        }
                        PT_PH(2);
                        Rec *full = full_of(e, q);
                        fin = NULL;
                        if (!full->covered && e->has_m && e->co_bc > 0) {
                            double kmax = floor((e->m + e->band - full->base) / e->co_bc + 1e-9);
                            double km = 0;
                            for (int u = 0; u < full->uncovered->n; u++) {
                                Ray *r = full->rays->v[full->uncovered->v[u] - 1];
                                double k = kmin_of(e, r->bar - r->cover);
                                if (k > km) km = k;
                            }
                            if (km > kmax) {
                                plan_empty(e, full);
                                e->plan_cut += 1;
                                if (t_pf) t_pf->cnt[C_pt_plan_cut] += 1;
                                fin = full;
                            } else {
                                full->kmax = kmax; full->flags |= RF_KMAX;
                            }
                        }
                        if (!fin) fin = plan_point_pc(e, full);
                        carry(fin, full);
                        score_of(e, fin);
                        scored_push(e, fin);
                        if (fin->safe && fin->kills == 1 && (!e->has_m || fin->score < e->m)) { e->m = fin->score; e->has_m = 1; }
                        UNIT(4, 0, 0);
                    }
                }
            } else if (e->lone_r && e->has_band && e->band > 0) {
                e->lone += 1;
                e->has_m = 0;
                e->norder = 0;
                e->order = NEWN(e, Rec *, e->ncands + 1);
                for (int i = 1; i <= e->ncands; i++) {
                    rec = e->cands[i];
                    rec->done = NULL;
                    if (rec->covered) {
                        plan_empty(e, rec);
                        score_of(e, rec);
                        if (rec->safe && (!e->has_m || rec->score < e->m)) { e->m = rec->score; e->has_m = 1; }
                    } else e->order[++e->norder] = rec;
                }
                lsort(e->L, (void **)e->order, e->norder, order_lt, NULL);
                for (e->ci = 1; e->ci <= e->norder; e->ci++) {
                    rec = e->order[e->ci];
                    if (e->has_m && rec->base > e->m + e->band) break;
                    PT_PH(3);
                    fin = plan_point_pc(e, rec);
                    carry(fin, rec);
                    score_of(e, fin);
                    rec->done = fin;
                    if (fin->safe && (!e->has_m || fin->score < e->m)) { e->m = fin->score; e->has_m = 1; }
                    UNIT(5, 0, 0);
                }
                for (int i = 1; i <= e->ncands; i++) {
                    rec = e->cands[i];
                    fin = rec->covered ? rec : rec->done;
                    if (!fin) {
                        fin = rec;
                        plan_empty(e, fin);
                        fin->flags |= RF_UNSEARCH;
                        score_of(e, fin);
                        e->plan_skipped += 1;
                        if (t_pf) t_pf->cnt[C_pt_plan_skipped] += 1;
                    }
                    scored_push(e, fin);
                }
            } else {
                for (e->ci = 1; e->ci <= e->ncands; e->ci++) {
                    rec = e->cands[e->ci];
                    PT_PH(4);
                    fin = plan_point_pc(e, rec);
                    carry(fin, rec);
                    score_of(e, fin);
                    scored_push(e, fin);
                    UNIT(6, 0, 0);
                }
            }
            rerank(e);
            if (e->leeway_on) {
                e->ntop = (int)dmin(e->leeway_top, e->nscored);
                if (e->ntop < 0) e->ntop = 0;
                e->top = NEWN(e, Rec *, e->ntop + 1);
                for (int i = 1; i <= e->ntop; i++) e->top[i] = e->scored[i];
                e->again = 1;
                while (e->again) {
                    e->again = 0;
                    e->X = NULL;
                    for (int i = 1; i <= e->nscored; i++) {
                        Rec *r = e->scored[i];
                        if (r->safe && r->kills >= 2) { e->X = r; break; }
                    }
                    if (e->X) {
                        e->Lr = e->X;
                        if (e->X->flags & RF_LEEWAY) {
                            for (int i = 1; i <= e->nscored; i++) {
                                Rec *r = e->scored[i];
                                if (r->safe && r->kills == e->X->kills && r->score < e->Lr->score) e->Lr = r;
                            }
                        }
                        if (!(e->Lr->flags & RF_LEEWAY)) {
                            UNIT(7, 0, 0);
                            e->Lr->leeway = leeway(e, e->Lr, e->leeway_ring_wu, &e->Lr->lpts);
                            e->Lr->flags |= RF_LEEWAY;
                            e->leeway_more += 1;
                            if (e->Lr->leeway < e->leeway_min) {
                                e->Lr->safe = 0; e->Lr->flags |= RF_WHYUNSAFE;
                                e->leeway_more_fail += 1;
                            }
                            e->again = 1;
                            rerank(e);
                        }
                    }
                }
                if (!e->X) {
                    int any = 0;
                    for (int i = 1; i <= e->ntop; i++) {
                        Rec *r = e->top[i];
                        if (r->kills < 2 && !(r->flags & RF_LEEWAY)) {
                            r->leeway = leeway(e, r, e->leeway_ring_wu, &r->lpts);
                            r->flags |= RF_LEEWAY;
                            e->leeway_single += 1;
                            any = 1;
                        }
                    }
                    if (any) rerank(e);
                }
            }
            if (e->co && e->has_singles_co && e->nsingles > 0
                && !(e->far && (e->far_single || (e->best && e->best->safe && e->best->kills >= 2)))) {
                int has_chain = 0;
                for (int i = 1; i <= e->nscored; i++) {
                    Rec *r = e->scored[i];
                    if (r->safe && r->kills >= 2) { has_chain = 1; break; }
                }
                if (!has_chain) {
                    for (int i = 1; i <= e->nsingles; i++) {
                        Rec *q = e->singles[i];
                        if (!(q->flags & RF_ANEED)) {
                            PCC_IN(e, PO_POST, pcc_rdeg(q));
                            Ray *v = ray_view(e, base_ray(e, e->A, q->px, q->py), NULL);
                            PCC_OUT(e);
                            q->a_need = q->a_bar - v->cover;
                            q->flags |= RF_ANEED;
                        }
                        q->kmin = kmin_of(e, q->a_need);
                        q->lb = q->base + q->kmin * e->build_cost;
                        q->flags |= RF_KMIN | RF_LB;
                    }
                    lsort(e->L, (void **)e->singles, e->nsingles, co_lt, NULL);
                    for (e->ci = 1; e->ci <= e->nsingles; e->ci++) {
                        e->co_single_eval += 1;
                        {
                            PT_PH(5);
                            if (t_pf && t_pf->pt_ncut < PT_CUT_MAX)
                                t_pf->pt_cut[t_pf->pt_ncut++] = (1 << 20) + PT_KEY(e, e->singles[e->ci]->deg);
                            Rec *full = full_of(e, e->singles[e->ci]);
                            fin = plan_point_pc(e, full);
                            carry(fin, full);
                            if (fin->safe) { e->no_chain = 1; break; }
                        }
                        UNIT(8, 0, 0);
                    }
                }
            }
            if (e->no_chain && e->far) { e->far_single = 1; e->no_chain = 0; }
            else if (e->no_chain) { e->co_stop += 1; e->best = NULL; break; }
            else {
                for (int i = 1; i <= e->nscored; i++) all_push(e, e->scored[i], NULL);
                if (qsf_on(e)) {
                    qsf_note(e);
                    if (e->nscored >= 1) {
                        double k = qsf_key(e->scored[1]);
                        for (int j = 0; j < e->nqf; j++)
                            if (e->qf_key[j] == k) { e->has_cmpf = 1; e->cmpf = e->qf_min[j]; break; }
                    }
                }
                if (e->nscored >= 1 && (!e->best || better(e, e->scored[1], e->best, 0))) e->best = e->scored[1];
                e->has_cmpf = 0;
                if (e->best && e->best->safe && !e->far) break;
                /* PT2_DG_EARLY: a safe best that builds nothing, or a chain */
                if (e->dg_early && e->best && e->best->safe
                    && (e->best->kills >= 2 || !((e->best->flags & RF_PLAN) && e->best->plan->n > 0))) break;
            }
        }
        if (e->far_single && !(e->best && e->best->safe && e->best->kills >= 2)) {
            e->no_chain = 1;
            e->co_stop += 1;
            e->best = NULL;
        }
        /* PT2_DG_KCAP / PT2_DG_TRIES: no safe best on the capped pass, so
         * the full pass runs (with its own plan keys) */
        if ((e->dg_kcap_now > 0 || e->dg_tries_now > 0) && !e->no_chain && !(e->best && e->best->safe)) {
            e->dg_fb = 1;
            e->dg_kcap_now = 0; e->dg_tries_now = 0;
            if (e->pc_on) e->csig = pc_csig(e, 0);
            e->best = NULL; e->far_single = 0; e->nall = 0;
            goto dg_again;
        }
        if (e->best && e->best->safe && (e->best->flags & RF_PLAN) && e->best->plan->n > 0) {
            e->best->hold = hold_point(e, e->best);
            e->best->flags |= RF_HOLD;
        }
        if (e->best && e->best->safe && e->extra_cover_walls > 0 && !e->xcover_later) extra_cover(e, e->best);
        unit_fn(e, 0, 0, 1);
        e->pc = 99;
        return 1;
    default:
        return 1;
    }
}

static void stat_put(lua_State *L, const char *k, double v) { setnum(L, k, v); }

/* PT2_TEAM_LOG (log only): one PT2TALL line with this evaluate's ranking
 * inputs and every scored standoff point (e->all), for the offline team
 * take summary study. It reads only; it changes no record and no result.
 * Per point: deg radius px py safe kills score base tier_min bp_tier
 * wall_far aimnb n_built start_now depth blk leeway exposure shells_through
 * need have nT flags; -1 = not set (its flag is off). */
static void team_dump(Ev *e) {
    lua_State *L = e->L;
    const char *head = "?";
    lua_getfield(L, S_INP, "_prof_head");
    if (lua_type(L, -1) == LUA_TSTRING) head = lua_tostring(L, -1);
    double amx = -1, amy = -1;
    lua_getfield(L, S_INP, "A");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "mx"); amx = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : -1; lua_pop(L, 1);
        lua_getfield(L, -1, "my"); amy = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : -1; lua_pop(L, 1);
    }
    lua_pop(L, 1);
    int bi = -1, n = 0;
    for (int i = 0; i < e->nall; i++) if (e->all[i].rec) { if (e->all[i].rec == e->best) bi = n; n++; }
    size_t cap = 512 + (size_t)n * 200, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) { lua_pop(L, 1); return; }
    len += (size_t)snprintf(buf + len, cap - len,
        "PT2TALL %s A=(%.0f,%.0f) n=%d best=%d bestdeg=%.1f bestrad=%.3f lazy=%d band=%g has_band=%d cmpf=%g has_cmpf=%d"
        " qsf=%d pec=%d swb=%d far=%d mtie=%d lmin=%g has_lmin=%d prev=%d,%.0f,%.0f tank=%d,%.0f,%.0f |",
        head, amx, amy, n, bi, e->best ? e->best->deg : -1, e->best ? e->best->radius : -1, e->lazy,
        e->band, e->has_band, e->has_cmpf ? e->cmpf : 0, e->has_cmpf,
        e->qsf, e->pec, e->swb, e->far, e->mtie, e->has_leeway_min ? e->leeway_min : 0, e->has_leeway_min,
        e->has_prev, e->prev_px, e->prev_py, e->has_tank, e->tank_wx, e->tank_wy);
    if (len >= cap) len = cap - 1;
    for (int i = 0; i < e->nall && len < cap - 220; i++) {
        Rec *r = e->all[i].rec;
        if (!r) continue;
        unsigned f = r->flags;
        len += (size_t)snprintf(buf + len, cap - len,
            " %.1f,%.3f,%.0f,%.0f,%d,%g,%.7g,%.7g,%.7g,%g,%g,%d,%g,%d,%g,%g,%g,%g,%g,%g,%g,%d,%x;",
            (f & RF_POS) ? r->deg : -1, (f & RF_POS) ? r->radius : -1, r->px, r->py, r->safe, r->kills,
            (f & RF_SCORED) ? r->score : -1, (f & RF_BASE) ? r->base : -1,
            (f & RF_BAND) ? r->tier_min : -1, (f & RF_FBP) ? r->bp_tier : -1, (f & RF_FBP) ? r->wall_far : -1,
            (f & RF_AIMNB) ? r->aimnb : -1, (f & RF_SCORED) ? r->n_built : -1,
            (f & RF_START) ? r->start_now : -1, r->depth, (f & RF_SCORED) ? r->blk : -1,
            (f & RF_LEEWAY) ? r->leeway : -1, (f & RF_START) ? r->exposure : -1,
            (f & RF_START) ? r->shells_through : -1, r->need, r->have, r->T ? r->T->n : 0, f);
        if (len >= cap) len = cap - 1;
    }
    if (len < cap - 2) { buf[len++] = 10; buf[len] = 0; }
    fputs(buf, stderr);
    fflush(stderr);
    free(buf);
    lua_pop(L, 1);
}
static void push_result__p(Ev *e) {
    lua_State *L = e->L;
    if (e->job) e->job->busy = 0;
    if (e->team_dump) team_dump(e);
    e->c->mgen++;
    if (e->c->mgen == 0) e->c->mgen = 1;
    lua_newtable(L);
    lua_replace(L, S_MEMO);
    /* M.last_work */
    lua_createtable(L, 0, 8);
    setnum(L, "casts", e->casts + e->casts_confirm);
    setnum(L, "shots", e->n_shot);
    setnum(L, "nodes", e->wall_nodes);
    setnum(L, "points", e->n_eval);
    setnum(L, "cant", e->cant);
    setnum(L, "survive", e->survive);
    setnum(L, "planned", e->planned);
    if (e->has_surv1) setnum(L, "surv1", e->surv1);
    lua_setfield(L, S_M, "last_work");
    lua_createtable(L, 0, 8);
    int res = lua_gettop(L);
    if (e->best) { push_rec(e, e->best); lua_setfield(L, res, "best"); }
    if (e->keep_all) {
        lua_createtable(L, e->nall, 0);
        for (int i = 0; i < e->nall; i++) {
            if (e->all[i].rec) push_rec(e, e->all[i].rec);
            else {
                Reject *rj = e->all[i].rej;
                lua_createtable(L, 0, 6);
                setnum(L, "deg", rj->deg); setnum(L, "cx", rj->cx); setnum(L, "cy", rj->cy);
                setnum(L, "mx", rj->mx); setnum(L, "my", rj->my);
                push_why(e, rj->why, rj->why_arg); lua_setfield(L, -2, "rejected");
            }
            lua_rawseti(L, -2, i + 1);
        }
        lua_setfield(L, res, "all");
    }
    setnum(L, "n_eval", e->n_eval);
    setnum(L, "n_reject", e->n_reject);
    push_plist(e, e->hostile); lua_setfield(L, res, "hostile");
    lua_pushvalue(L, S_INP); lua_setfield(L, res, "inp");
    if (e->no_chain) { lua_pushstring(L, "single"); lua_setfield(L, res, "no_chain"); }
    if (qsf_on(e)) {
        lua_createtable(L, 0, e->nqf);
        for (int j = 0; j < e->nqf; j++) {
            lua_pushnumber(L, e->qf_key[j]); lua_pushnumber(L, e->qf_min[j]); lua_settable(L, -3);
        }
        lua_setfield(L, res, "qsf_floor");
    }
    lua_createtable(L, 0, 2);
    lua_createtable(L, 0, 40);
    stat_put(L, "sq_reads", e->sq_reads); stat_put(L, "casts", e->casts);
    stat_put(L, "casts_confirm", e->casts_confirm); stat_put(L, "ray_reuse", e->ray_reuse);
    stat_put(L, "nudged", e->nudged); stat_put(L, "planned", e->planned);
    stat_put(L, "confirm_fail", e->confirm_fail); stat_put(L, "wall_nodes", e->wall_nodes);
    stat_put(L, "cant", e->cant); stat_put(L, "survive", e->survive); stat_put(L, "lone", e->lone);
    stat_put(L, "plan_skipped", e->plan_skipped); stat_put(L, "lazy", e->lazy_n);
    stat_put(L, "plan_cut", e->plan_cut); stat_put(L, "must_cut", e->must_cut);
    stat_put(L, "must_cut_wrong", e->must_cut_wrong); stat_put(L, "co_stop", e->co_stop);
    stat_put(L, "co_single_eval", e->co_single_eval);
    stat_put(L, "loss_pass", 0); stat_put(L, "loss_safe", 0);
    stat_put(L, "chain_agree", 0); stat_put(L, "chain_differ", 0); stat_put(L, "chain_unsure", 0);
    stat_put(L, "wall_slow", e->wall_slow);
    stat_put(L, "confirm_checked", 0); stat_put(L, "confirm_mismatch", 0); stat_put(L, "confirm_winner", 0);
    stat_put(L, "confirm_retry", e->confirm_retry); stat_put(L, "confirm_rescued", e->confirm_rescued);
    stat_put(L, "reach_calls", e->reach_calls); stat_put(L, "reach_sq_calls", 0); stat_put(L, "reach_differs", 0);
    stat_put(L, "leeway_more", e->leeway_more); stat_put(L, "leeway_more_fail", e->leeway_more_fail);
    stat_put(L, "leeway_single", e->leeway_single);
    stat_put(L, "aimnb_moved", e->aimnb_moved);
    if (e->dg_kcap || e->dg_tries) stat_put(L, "dg_fb", e->dg_fb);
    if (e->pc_on) {
        stat_put(L, "pc_eh", e->pc_eh); stat_put(L, "pc_em", e->pc_em);
        stat_put(L, "pc_et", e->pc_et); stat_put(L, "pc_en", e->pc_en);
        stat_put(L, "pc_ph", e->pc_ph); stat_put(L, "pc_pm", e->pc_pm);
        stat_put(L, "pc_pt", e->pc_pt); stat_put(L, "pc_pn", e->pc_pn);
        stat_put(L, "pc_bytes", dl_par_bytes(e->job));
        stat_put(L, "pc_wdrop", e->pc_wdrop);
        stat_put(L, "pc_lost_ts", e->pc_lost_ts); stat_put(L, "pc_lost_aw", e->pc_lost_aw);
        stat_put(L, "pc_lost_ts_us", e->pc_lost_ts_us);
    }
    if (e->doll) {
        /* D1 rays (from an earlier run / cast), D3 30 deg slices (with a
         * ring point; all its points from the store), D4 the rings (all
         * the evaluate's points from the store) */
        int sl_n = 0, sl_clean = 0, tot = 0, miss = 0;
        for (int i = 0; i < 12; i++) {
            int h = e->dsl_h[i], m = e->dsl_m[i];
            if (h + m == 0) continue;
            sl_n++; if (m == 0) sl_clean++;
            tot += h + m; miss += m;
        }
        stat_put(L, "dl_ray_old", e->dl_ray_old); stat_put(L, "dl_ray_cast", e->dl_ray_cast);
        stat_put(L, "dl_emu_casts", e->dl_emu_casts);
        stat_put(L, "dl_wdrop", e->dl_wdrop);
        stat_put(L, "dl_sl_n", sl_n); stat_put(L, "dl_sl_clean", sl_clean);
        stat_put(L, "dl_ring_n", tot > 0); stat_put(L, "dl_ring_clean", tot > 0 && miss == 0);
    }
    lua_setfield(L, -2, "stat");
    {
        static const char *tmk[] = { "wedges", "masks", "cast", "aim", "walls", "confirm", "leeway",
                                     "score_fn", "start", "xcover", "total", "pir", "nudge", "evb",
                                     "dfs", "sort", NULL };
        lua_createtable(L, 0, 16);
        for (int i = 0; tmk[i]; i++) setnum(L, tmk[i], 0);
        lua_setfield(L, -2, "tm");
    }
    lua_setfield(L, res, "v2");
}
static void push_result(Ev *e) { PB(P_push_result); push_result__p(e); PE(); }

/* gh_pt2_v2.begin(inp, M, OLD [, ticks]): a new evaluate state */
static int l_begin__p(lua_State *L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checktype(L, 2, LUA_TTABLE);
    luaL_checktype(L, 3, LUA_TTABLE);
    int has_ticks = lua_type(L, 4) == LUA_TNUMBER;
    double ticks = has_ticks ? lua_tonumber(L, 4) : 0;
    lua_settop(L, 3);
    Pt2Ctx *c = get_ctx(L);
    if (!c->tt_stamp) {
        c->tt_stamp = (uint32_t *)calloc(PT2_MAP_SQ, sizeof(uint32_t));
        c->tt_val = (double *)calloc(PT2_MAP_SQ, sizeof(double));
        c->po_stamp = (uint32_t *)calloc(PT2_MAP_SQ, sizeof(uint32_t));
        c->po_val = (int *)calloc(PT2_MAP_SQ, sizeof(int));
        c->ba_stamp = (uint32_t *)calloc(PT2_MAP_SQ, sizeof(uint32_t));
        if (!c->tt_stamp || !c->tt_val || !c->po_stamp || !c->po_val || !c->ba_stamp)
            return luaL_error(L, "gh_pt2_v2: out of memory");
    }
    nb_init();
    /* 4: the state */
    Ev *e = (Ev *)lua_newuserdata(L, sizeof(Ev));
    memset(e, 0, sizeof(*e));
    e->arp = &e->ar;
    if (luaL_newmetatable(L, "gh_pt2_v2_ev_mt")) {
        lua_pushcfunction(L, ev_gc);
        lua_setfield(L, -2, "__gc");
    }
    lua_setmetatable(L, -2);
    int st = lua_gettop(L);
    /* 5: the slot table */
    lua_createtable(L, S_TOP, 0);
    int t = lua_gettop(L);
#define SLOT(i) lua_rawseti(L, t, (i))
    lua_pushvalue(L, 1); SLOT(S_INP);
    lua_pushvalue(L, 2); SLOT(S_M);
    lua_pushvalue(L, 3); SLOT(S_OLD);
    lua_getfield(L, 1, "env");
    if (!lua_istable(L, -1)) return luaL_error(L, "gh_pt2_v2.begin: inp.env is not a table");
    int env = lua_gettop(L);
    lua_pushvalue(L, env); SLOT(S_ENV);
    /* the job: inp._v2_cache.c_job, else a new one */
    lua_getfield(L, 1, "_v2_cache");
    int cache = lua_gettop(L);
    int has_cache = lua_istable(L, cache);
    int jobi = 0;
    if (has_cache) {
        lua_getfield(L, cache, "c_job");
        if (lua_type(L, -1) != LUA_TUSERDATA) {
            lua_pop(L, 1);
            job_new(L);
            lua_pushvalue(L, -1);
            lua_setfield(L, cache, "c_job");
        }
    } else job_new(L);
    jobi = lua_gettop(L);
    lua_pushvalue(L, jobi); SLOT(S_JOB);
    lua_getfenv(L, jobi);
    lua_rawgeti(L, -1, 1); SLOT(S_PILLS);
    lua_rawgeti(L, -1, 2); SLOT(S_PIDX);
    lua_pop(L, 1);
    if (has_cache) {
        lua_getfield(L, cache, "sqf");
        SLOT(S_SQF);
    }
    lua_newtable(L); SLOT(S_MEMO);
    static const struct { int env; const char *k; int slot; } fs[] = {
        { 1, "ttype", S_TTYPE }, { 1, "pill_on", S_PILL_ON }, { 1, "is_ally", S_IS_ALLY },
        { 1, "cover_of_pill", S_COVER }, { 1, "base_stops", S_BASE_STOPS },
        { 0, "in_map", S_IN_MAP }, { 0, "stay_in", S_STAY_IN }, { 0, "standable", S_STANDABLE },
        { 0, "buildable", S_BUILDABLE }, { 0, "lgm_reach", S_LGM_REACH }, { 0, "score_fn", S_SCORE_FN },
        { 0, "banned", S_BANNED }, { 0, "anger_of", S_ANGER_OF }, { 0, "chain_skip", S_CHAIN_SKIP },
        { 1, "base_at", S_BASE_AT }, { 1, "count_reads", S_COUNT_READS }, { 0, "lgm_ticks", S_LGM_TICKS },
        { 0, "pill_interval", S_PILL_INTERVAL }, { 0, "v2_wkey", S_WKEY }, { 0, "v2_clock", S_CLK },
        { 0, NULL, 0 }
    };
    for (int i = 0; fs[i].k; i++) {
        lua_getfield(L, fs[i].env ? env : 1, fs[i].k);
        SLOT(fs[i].slot);
    }
    lua_getfield(L, 3, "pill_name"); SLOT(S_PILL_NAME);
    lua_getfield(L, 2, "WM"); SLOT(S_WM);
#undef SLOT
    lua_settop(L, t);
    lua_setfenv(L, st);       /* the state keeps its slots */
    /* run the setup as a step: slots in place */
    lua_pushvalue(L, st);
    lua_replace(L, 1);
    lua_settop(L, 1);
    lua_pushnil(L);
    slots_push(L);
    e->L = L; e->c = c;
    e->dl_so = c->dl_scratch_out; e->dl_poison = c->dl_poison; e->dl_cs = c->dl_copy_share; e->dl_ps = c->dl_pobj_small;
    Job *j = (Job *)lua_touserdata(L, S_JOB);
    e->job = j;
    j->busy = 1;
    /* PT2_V2_CACHE: the point store needs the job's cache table (a group
     * run) and inp.v2_pcache. The kept job's pills are read again: their
     * place and health now (pilltake_v2.lua drops the cache table when a
     * pill the kept parts read has changed). */
    lua_getfield(L, S_INP, "v2_pcache");
    e->pc_on = has_cache && lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, S_INP, "_v2_pc_nomemo");
    e->pc_nomemo = lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, S_INP, "_v2_pc_lost");
    e->pc_lost = lua_toboolean(L, -1);
    lua_pop(L, 1);
    /* PT2_V2_DOLL: the kept job of the whole game (pilltake_v2.lua
     * doll_cache); its first run snaps the map for doll_sync */
    lua_getfield(L, S_INP, "_v2_doll");
    e->doll = e->pc_on && lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, S_INP, "_v2_dl_skip");
    e->dl_skip = e->doll && lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 0;
    lua_pop(L, 1);
    if (e->doll) {
        if (!j->doll) { j->doll = 1; if (j->drun < 1) j->drun = 1; }
        if (!j->dsnap_set) {
            const unsigned char *wm = pc_world(L);
            if (!j->dsnap) j->dsnap = (unsigned char *)malloc(PT2_MAP_SQ);
            if (wm && j->dsnap) { memcpy(j->dsnap, wm, PT2_MAP_SQ); j->dsnap_set = 1; }
            else j->dlost = 1;
        }
        else dl_track(L, j);
    }
    if (e->pc_on) {
        lua_getfield(L, S_INP, "_v2_cache");
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "pc_drop_plans");
            int dp = lua_toboolean(L, -1);
            lua_pop(L, 1);
            if (dp) {
                dm_clear(L, j, DMK_PL);
                hm_clear(&j->pls);
                lua_pushnil(L); lua_setfield(L, -2, "pc_drop_plans");
            }
            lua_getfield(L, -1, "pc_max_bytes");
            double mb = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0;
            lua_pop(L, 1);
            if (mb > 0 && dl_par_bytes(j) > mb) {
                dm_clear(L, j, DMK_PT); dm_clear(L, j, DMK_PL); dm_clear(L, j, DMK_FLT);
                hm_clear(&j->pts); hm_clear(&j->pls); hm_clear(&j->flt); j->flt_gen++;
                ar_free(&j->par); dl_spar_free_all(j);
                lua_pushnumber(L, 1);
                lua_setfield(L, -2, "pc_resets");
            }
        }
        lua_pop(L, 1);
        pc_pill_remap(L, j);
        for (int k = 1; k <= j->npills; k++) {
            lua_rawgeti(L, S_PILLS, k);
            if (lua_istable(L, -1)) pill_read(L, lua_gettop(L), j->pills[k]);
            lua_pop(L, 1);
        }
    }
    step_reads(e);
    std_setup(e);
    cr_setup(e);
    ev_read_inp(e);
    e->sl_on = has_ticks;
    e->sl_ticks = ticks; e->sl_slices = 1;
    /* PT2_TEAM_DOLL: a new job takes inp.pills in list order first, so
     * teammates give each pill the same index (team records name pills by
     * index) */
    {
        lua_getfield(L, S_INP, "_v2_tm");
        int tmb = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 0;
        lua_pop(L, 1);
        e->tm_on = e->doll && (tmb & 1); e->tm_sh = e->tm_on && (tmb & 2); e->tm_net = e->doll && (tmb & 4);
        e->tm_phn = 0;
        if (e->tm_on || e->tm_net) {
            lua_getfield(L, S_INP, "_v2_tm_vs");
            size_t vl = 0;
            const char *vs = lua_tolstring(L, -1, &vl);
            uint64_t h = 0x7EA4D011ull;
            for (size_t i = 0; vs && i < vl; i++) h = pt_mix(h ^ (uint64_t)(unsigned char)vs[i]) + i;
            e->tm_vh = pt_mix(h + vl);
            lua_pop(L, 1);
            e->tm_cap = getnum(L, S_INP, "_v2_tm_cap", 0, NULL);
            e->tm_margin = getnum(L, S_INP, "_v2_tm_margin", 0, NULL);
            e->tm_src = (int)getnum(L, S_INP, "_v2_dl_src", 1, NULL) & 1;
        }
        if (e->tm_on && j->npills == 0) {
            lua_getfield(L, S_INP, "pills");
            int pl = lua_gettop(L);
            for (int i = 1; lua_istable(L, pl); i++) {
                lua_rawgeti(L, pl, i);
                if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
                if (lua_istable(L, -1)) pill_index(e, -1);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
    }
    lua_getfield(L, S_INP, "A");
    if (!lua_istable(L, -1)) return luaL_error(L, "gh_pt2_v2.begin: inp.A is not a table");
    e->A = pill_index(e, -1);
    lua_pop(L, 1);
    e->hostile = plist_new(e, 16);
    lua_getfield(L, S_INP, "pills");
    {
        int pl = lua_gettop(L);
        for (int i = 1;; i++) {
            lua_rawgeti(L, pl, i);
            if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
            int k = lua_istable(L, -1) ? pill_index(e, -1) : 0;
            lua_pop(L, 1);
            if (k && alive(e, k) && !is_ally(e, k)) plist_push(e, e->hostile, k);
        }
    }
    lua_pop(L, 1);
    {
        Pill *A = PI(e, e->A);
        int fin = 0;
        if (e->has_fma && !(e->finish_max_anger < 0) && A->health == 1
            && !(e->armour < e->finish_min_armour)) {
            double anger = 0;
            int got = 0;
            if (lua_toboolean(L, S_ANGER_OF)) {
                lua_pushvalue(L, S_ANGER_OF);
                push_pill(e, e->A);
                PLC(P_cb_anger_of, L, 1, 1);
                if (lua_toboolean(L, -1)) { anger = lua_tonumber(L, -1); got = 1; }
                lua_pop(L, 1);
            }
            if (!got) {
                push_pill(e, e->A);
                lua_getfield(L, -1, "anger");
                anger = lua_toboolean(L, -1) ? lua_tonumber(L, -1) : 0;
                lua_pop(L, 2);
            }
            fin = anger <= e->finish_max_anger;
        }
        e->finish = fin;
    }
    Pill *A = PI(e, e->A);
    e->pcx = A->mx + 0.5; e->pcy = A->my + 0.5;
    e->dl_narrow = getnum(L, S_INP, "_v2_dl_narrow", 0, NULL) != 0;
    e->lazy = (!e->keep_all) && e->has_band && e->band > 0;
    e->co = e->chains_only;
    if (e->co) e->lazy = 1;
    if (e->pc_on) {
        e->csig = pc_csig(e, 0);
        /* PT2_V2_DOLL_MEM_LOG (log only): the job's source for its sums */
        if (g_dm_on && !e->job->dm_src1) {
            lua_getfield(L, S_INP, "_v2_dl_src");
            if (lua_isnumber(L, -1)) e->job->dm_src1 = ((int)lua_tointeger(L, -1) & 1) + 1;
            lua_pop(L, 1);
            if (e->job->dm && e->job->dm_src1) e->job->dm->src = e->job->dm_src1 - 1;
        }
        /* PT2_V2_DOLL_EVENT_LOG (log only) */
        e->dle_on = 0;
        if (e->doll && e->c->dle) {
            DlEv *d = (DlEv *)e->c->dle;
            lua_getfield(L, S_INP, "_v2_dl_src");
            e->dle_src = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) & 1 : 1;
            lua_pop(L, 1);
            lua_getfield(L, S_INP, "_v2_pc_now");
            e->dle_tick = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0;
            lua_pop(L, 1);
            lua_getfield(L, S_INP, "_v2_pc_pn");
            e->dle_p = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 255;
            lua_pop(L, 1);
            e->dle_asq = (int)dle_sq_of(e, (int)e->A);
            e->dle_ev = ++d->nev;
            DlCsv cv;
            dle_csv(e, &cv);
            e->dle_cv = dle_csv_ref(d, &cv);
            e->dle_csig = dle_csv_hash(&cv);
            j->dl_src = e->dle_src; j->dl_p = e->dle_p;
            e->dle_on = 1;
        }
        /* a kept job's rays, square reads and square facts are keyed by
         * place only: a change of a run input they read (the builder dead
         * or back, the stay area, a shell rule) drops them */
        uint64_t ws = pc_csig(e, 1);
        if (j->wsig_set && j->wsig != ws) {
            dm_clear(L, j, DMK_RAY);
            if (e->doll) { dm_clear(L, j, DMK_PT); dm_clear(L, j, DMK_PL); dm_clear(L, j, DMK_FLT); }
            hm_clear(&j->rays); hm_clear(&j->sqm); hm_clear(&j->sqf);
            /* PT2_V2_DOLL: the kept parts' links to their rays are by
             * place, so the points, plans and filter answers go too */
            if (e->doll) { hm_clear(&j->pts); hm_clear(&j->pls); hm_clear(&j->flt); j->flt_gen++; e->dl_wdrop = 1; dl_spar_free_all(j); }
            if (e->dle_on) {
                DlEv *d = (DlEv *)e->c->dle;
                dle_mark_all(d, e->dle_src, DS_DROP, DC_WDROP);
                /* a RESET record, code 20: the first world input that changed */
                DlRec r;
                dle_rec0(e, &r, DLV_RESET);
                r.code = 20; r.field = 254;
                const DlCsv *o = (const DlCsv *)d->wlast[e->dle_src & 1], *n = (const DlCsv *)e->dle_cv;
                if (o && n) {
                    int nn = (o->n < n->n ? o->n : n->n) - 1;   /* not the chain skip (the last) */
                    for (int i = 2; i < nn; i++)
                        if (o->v[i] != n->v[i] && !(o->v[i] != o->v[i] && n->v[i] != n->v[i])) {
                            r.field = (uint8_t)dle_field_of(e, i); r.ov = (float)o->v[i]; r.nv = (float)n->v[i];
                            break;
                        }
                    if (r.field == 254 && o->n != n->n) { r.field = 255; r.ov = (float)o->n; r.nv = (float)n->n; }
                }
                dle_put(d, &r);
            }
            j->n_sqf_new = 0;
            e->pc_wdrop = 1;
            lua_getfield(L, S_INP, "_v2_cache");
            if (lua_istable(L, -1)) {
                static const char *tk[] = { "rays", "sqm", "sqf", NULL };
                for (int i = 0; tk[i]; i++) {
                    lua_getfield(L, -1, tk[i]);
                    if (lua_istable(L, -1)) {
                        int t = lua_gettop(L);
                        lua_pushnil(L);
                        while (lua_next(L, t)) {
                            lua_pop(L, 1);
                            lua_pushvalue(L, -1);
                            lua_pushnil(L);
                            lua_rawset(L, t);
                        }
                    }
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
        }
        j->wsig = ws; j->wsig_set = 1;
        if (e->dle_on) ((DlEv *)e->c->dle)->wlast[e->dle_src & 1] = e->dle_cv;
        if (!j->rpm && !e->doll) j->rpm = (unsigned char *)calloc(PT2_MAP_SQ, 1);
        Pill *GA = PI(e, e->A);
        pc_mark(e, GA->mx, GA->my, PCM_GROUP);
    }
    e->pcc_on = 0; e->pcc_run = 0; e->pcc_n = 0; e->pcc_deg = -1;
    if (e->pc_on) {
        lua_getfield(L, S_INP, "_v2_pc_part");
        int prun = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 0;
        lua_pop(L, 1);
        /* the part log times its parts; a doll run only marks them */
        if (prun > 0) { e->pcc_time = 1; pcc_begin(e, j, prun); }
        else if (e->doll) { e->pcc_time = 0; pcc_begin(e, j, j->drun); }
        if (e->doll && !e->pcc_run) j->dlost = 1;
    }
    if (e->doll && (!j->dl_s1set || e->ts_s1 < j->dl_s1min)) { j->dl_s1min = e->ts_s1; j->dl_s1set = 1; }
    int64_t tmt4 = e->tm_net ? pf_clock() : 0;
    e->asets = aim_wedges(e, e->A);
    if (e->tm_net) {
        /* PT2_TEAM_NET_LOG (log only): D4 aim wedges, compact: per aim 4
         * bytes + 12 per wedge (square 2, kind 1, shots 2, pill 1, the
         * angles as 3 x 2) */
        double us = (double)(pf_clock() - tmt4) * pf_tick_us(), cb = 0;
        uint64_t h = 0xD4ull;
        for (int ai = 0; ai < e->naims; ai++) { cb += 4 + 12.0 * e->asets[ai].n; h = pt_mix(h + (uint64_t)e->asets[ai].n); }
        e->c->tst[TST_NET4_N] += 1; e->c->tst[TST_NET4_B] += cb; e->c->tst[TST_NET4_US] += us;
        tm_net_unique(e, 4, (uint64_t)dle_sq_of(e, e->A), h, cb, us);
    }
    step_end(e);
    pcc_stop(e);
    lua_settop(L, 1);
    return 1;
}

/* PT2_V2_CACHE_PART_LOG (log only): this evaluate's slot (its A square)
 * in the job's part list, for run prun (pilltake_v2.lua inp._v2_pc_part) */
static void pcc_begin(Ev *e, Job *j, int prun) {
    lua_State *L = e->L;
    if (!j->pcc) {
        j->pcc = (PccJob *)calloc(1, sizeof(PccJob));
        if (!j->pcc) return;
        j->pcc->run = -1;
    }
    PccJob *pj = j->pcc;
    pj->run = prun;
    Pill *A = PI(e, e->A);
    int k = (int)A->my * 256 + (int)A->mx;
    int si;
    for (si = 0; si < pj->nslot; si++) if (pj->slot[si].k == k) break;
    if (si == pj->nslot) {
        if (pj->nslot >= PCC_MAXSLOT) return;
        pj->nslot++;
        memset(&pj->slot[si], 0, sizeof(PccSlot));
        pj->slot[si].k = k;
    }
    PccSlot *sl = &pj->slot[si];
    sl->run = prun; sl->finish = e->finish; sl->co = e->co; sl->wsig = j->wsig;
    /* the chain skip set by its pills' squares */
    uint64_t sk = 0;
    if (lua_istable(L, S_CHAIN_SKIP)) {
        lua_pushnil(L);
        while (lua_next(L, S_CHAIN_SKIP)) {
            if (lua_toboolean(L, -1) && lua_istable(L, -2)) {
                lua_getfield(L, -2, "mx");
                lua_getfield(L, -3, "my");
                if (lua_isnumber(L, -2) && lua_isnumber(L, -1))
                    sk += pt_mix((uint64_t)(lua_tonumber(L, -1) * 256 + lua_tonumber(L, -2)) * 2654435761ull + 17);
                lua_pop(L, 2);
            }
            lua_pop(L, 1);
        }
    }
    sl->skh = sk;
    e->pcc_slot = si;
    e->pcc_on = 1; e->pcc_run = 1; e->pcc_n = 0; e->pcc_deg = -1;
    e->pcc_t0 = pf_clock();
    e->pcc_alev = NULL; e->pcc_ctx = NULL;
    PObj *o = pcc_obj(e, PO_ALEV, (uint64_t)k, 0, 0);
    /* PT2_V2_DOLL: the A level runs again each evaluate, so it keeps only
     * this evaluate's reads (doll_sync checks them before the next) */
    if (o && e->doll) { o->nrd = 0; o->nsrt = 0; o->nch = 0; pj->gedit++; }
    e->pcc_alev = o; e->pcc_ctx = o;
    if (!o) e->pcc_on = e->pcc_run = 0;
}

/* gh_pt2_v2.step(st [, paused]): true, result when done; false when the
 * slicer asks for a yield */
static int l_step__p(lua_State *L) {
    Ev *e = (Ev *)luaL_checkudata(L, 1, "gh_pt2_v2_ev_mt");
    if (e->done) return luaL_error(L, "gh_pt2_v2.step: the evaluate is done");
    if (lua_type(L, 2) == LUA_TNUMBER) e->paused += lua_tonumber(L, 2);
    slots_push(L);
    e->L = L;
    e->c = get_ctx(L);
    e->job = (Job *)lua_touserdata(L, S_JOB);
    if (e->pcc_on && e->job && e->job->pcc) {
        e->pcc_run = 1; e->pcc_n = 0; e->pcc_ctx = e->pcc_alev; e->pcc_deg = -1; e->pcc_t0 = pf_clock();
    }
    if (e->doll) { HB(P_dl_track); dl_track(L, e->job); HE(); }
    cr_setup(e);
    if (e->pc != 0) step_reads(e);
    else {
        /* the first step goes on from the setup's reads */
        e->om_sent = 0;
    }
    if (!ev_run(e)) { pcc_stop(e); lua_pushboolean(L, 0); return 1; }
    step_end(e);
    pcc_stop(e);
    push_result(e);
    e->done = 1;
    lua_pushboolean(L, 1);
    lua_insert(L, -2);
    return 2;
}

/* begin and step with the profiler around them (PT2_C_PROF) */
static int l_begin(lua_State *L) {
    pf_enter(&get_ctx(L)->pf, P_other_begin);
    int r = l_begin__p(L);
    pf_leave();
    return r;
}

static int l_step(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    pf_enter(&c->pf, P_other_step);
    PC(C_steps, 1);
    Ev *ew = (Ev *)luaL_checkudata(L, 1, "gh_pt2_v2_ev_mt");
    double w0 = work_of(ew);
    int r = l_step__p(L);
    c->wu_tot += work_of(ew) - w0;
    pf_leave();
    return r;
}

/* ── PT2_TEAM_DOLL Lua calls ── */
/* gh_pt2_v2.team_now(pn, allies, tick): this Lua state's player, its team
 * mask (allies | own bit) and the engine tick, for the team stores */
static int l_team_now(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    int pn = (int)luaL_checkinteger(L, 1);
    uint32_t al = (uint32_t)luaL_checknumber(L, 2);
    double t = luaL_checknumber(L, 3);
    c->tm_pn = pn;
    c->tm_mask = al | (pn >= 0 && pn < 32 ? 1u << pn : 0);
    c->tm_now = t;
    c->tm_set = pn >= 0 && pn < TS_P;
    return 0;
}
static void tm_cev(TStore *s, int p, int ev, int asq, double t) {
    if (!pcc_grow((void **)&s->cev[p], &s->cce[p], s->nce[p] + 1, sizeof(TCev))) return;
    TCev *q = &s->cev[p][s->nce[p]++];
    q->ev = ev; q->asq = asq; q->tick = t;
}
/* gh_pt2_v2.team_claim(src, asq, N, M): "hold" (this bot holds the claim
 * on the goal: compute), "go" (a teammate finished it after our last run:
 * compute, the team records are there), "wait" (not this tick), "dup"
 * (waited more than M ticks: compute it, a duplicate) */
static int l_team_claim(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    int src = (int)luaL_checkinteger(L, 1), asq = (int)luaL_checkinteger(L, 2);
    double N = luaL_optnumber(L, 3, 50), Mw = luaL_optnumber(L, 4, 100);
    if (!c->tm_set) { lua_pushliteral(L, "go"); return 1; }
    TStore *s = ts_get(c->tm_mask, src);
    int p = c->tm_pn;
    double now = c->tm_now;
    const char *res;
    tm_lock(&s->lock);
    s->lastacc = now;
    s->cl_n = N;
    ts_merge(L, s, now);
    TClaim *k = cl_get(s, asq, 1, now);
    c->tst[TST_CL_REQ] += 1;
    if (k->holder == p) {
        tm_cev(s, p, TCE_TOUCH, asq, now);
        res = "hold"; c->tst[TST_CL_HOLD] += 1;
    } else if (k->done >= 0 && k->done > k->last_run[p]) {
        res = "go"; c->tst[TST_CL_GO] += 1;
    } else {
        if (k->wait0[p] < 0) k->wait0[p] = now;
        if (now - k->wait0[p] > Mw) { res = "dup"; c->tst[TST_CL_DUP] += 1; }
        else {
            tm_cev(s, p, TCE_REQ, asq, now);
            res = "wait"; c->tst[TST_CL_WAIT] += 1;
        }
    }
    if (res[0] == 'g' || res[0] == 'd') {
        k->last_run[p] = now; k->wait0[p] = -1;
        /* our own requests still pending go */
        int n = 0;
        for (int i = 0; i < s->nce[p]; i++) if (!(s->cev[p][i].ev == TCE_REQ && s->cev[p][i].asq == asq)) s->cev[p][n++] = s->cev[p][i];
        s->nce[p] = n;
    }
    if (res[0] == 'h') k->wait0[p] = -1;
    tm_unlock(&s->lock);
    lua_pushstring(L, res);
    return 1;
}
/* gh_pt2_v2.team_claim_done(src, asq): our run of the goal ended */
static int l_team_claim_done(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    int src = (int)luaL_checkinteger(L, 1), asq = (int)luaL_checkinteger(L, 2);
    if (!c->tm_set) return 0;
    TStore *s = ts_get(c->tm_mask, src);
    tm_lock(&s->lock);
    tm_cev(s, c->tm_pn, TCE_DONE, asq, c->tm_now);
    tm_unlock(&s->lock);
    return 0;
}
/* gh_pt2_v2.team_stat(): { [name] = n } this Lua state's counters, and
 * the team stores' (s0_ take, s1_ dbl) */
static int l_team_stat(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    lua_createtable(L, 0, TST_N + 2 * TSS_N);
    for (int i = 0; i < TST_N; i++) { lua_pushnumber(L, c->tst[i]); lua_setfield(L, -2, s_tst_name[i]); }
    lua_pushnumber(L, c->wu_tot); lua_setfield(L, -2, "wu");
    if (c->tm_set) {
        for (int src = 0; src < 2; src++) {
            TStore *s = ts_get(c->tm_mask, src);
            char nm[64];
            tm_lock(&s->lock);
            for (int i = 0; i < TSS_N; i++) {
                snprintf(nm, sizeof(nm), "s%d_%s", src, s_tss_name[i]);
                lua_pushnumber(L, s->st[i]); lua_setfield(L, -2, nm);
            }
            snprintf(nm, sizeof(nm), "s%d_n", src);
            lua_pushnumber(L, s->map.n); lua_setfield(L, -2, nm);
            snprintf(nm, sizeof(nm), "s%d_members", src);
            lua_pushnumber(L, s->members); lua_setfield(L, -2, nm);
            tm_unlock(&s->lock);
        }
    }
    return 1;
}
/* gh_pt2_v2.wu_mark(): the work units mark; wu_since(): units since it
 * (PT2_SLICE_WORK_UNITS: casts, shots, wall nodes, points; work_of) */
static int l_wu_mark(lua_State *L) { Pt2Ctx *c = get_ctx(L); c->wu_mk = c->wu_tot; return 0; }
static int l_wu_since(lua_State *L) { Pt2Ctx *c = get_ctx(L); lua_pushnumber(L, c->wu_tot - c->wu_mk); return 1; }

/* gh_pt2_v2.prof(on): the profiler on or off for this lua_State (debug
 * only; it changes no result) */
static int l_prof(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    c->pf.on = lua_toboolean(L, 1);
    return 0;
}

/* gh_pt2_v2.prof_take(): { [section] = { n = calls, us = self time },
 * count = { [name] = n } } since the last take; then all are zero */
static int l_prof_take(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    Pt2Prof *p = &c->pf;
    double us = pf_tick_us();
    lua_createtable(L, 0, P_N + 1);
    for (int i = 0; i < P_N; i++) {
        if (p->n[i] == 0 && p->tk[i] == 0) continue;
        lua_createtable(L, 0, 2);
        setnum(L, "n", p->n[i]);
        setnum(L, "us", (double)p->tk[i] * us);
        lua_setfield(L, -2, s_pf_name[i]);
    }
    /* the walk split's TSC sums to ns (whole numbers) */
    double tpu = 0;
    if (p->zw_tsc0) {
#if ZW_HAS_TSC
        double qus = (double)(pf_clock() - p->zw_qpc0) * us;
        tpu = qus > 0 ? (double)(ZW_TSC() - p->zw_tsc0) / qus : 0;
#else
        tpu = 1.0 / us;
#endif
    }
    p->cnt[C_zw_ns_out] = tpu > 0 ? floor(p->cnt[C_zw_ns_out] * 1000.0 / tpu + 0.5) : 0;
    for (int i = C_zw_ns_setup; i <= C_zw_ns_rewalk; i++)
        p->cnt[i] = tpu > 0 ? floor(p->cnt[i] * 1000.0 / tpu + 0.5) : 0;
    p->cnt[C_zw_tsc_mhz] = p->cnt[C_zw_smp] > 0 ? floor(tpu + 0.5) : 0;
    {
        static const int pt_t[] = { C_pt_filter_t, C_pt_ring_t, C_pt_shot_t, C_pt_stub_t, C_pt_ray_t,
            C_pt_rej_t, C_pt_score_fn_t, C_pt_full_of_t, C_pt_plan_t, C_pt_plan_empty_t, C_pt_score_of_t,
            C_pt_rerank_t, C_pt_leeway_t, C_pt_sort_t, C_pt_hold_t, C_pt_plan_ph1_t, C_pt_plan_ph2_t,
            C_pt_plan_ph3_t, C_pt_plan_ph4_t, C_pt_plan_ph5_t };
        for (size_t i = 0; i < sizeof(pt_t) / sizeof(pt_t[0]); i++)
            p->cnt[pt_t[i]] = floor(p->cnt[pt_t[i]] * us + 0.5);
    }
    lua_createtable(L, 0, C_N);
    for (int i = 0; i < C_N; i++) {
        lua_pushnumber(L, p->cnt[i]);
        lua_setfield(L, -2, s_pc_name[i]);
    }
    lua_setfield(L, -2, "count");
    memset(p->tk, 0, sizeof(p->tk));
    memset(p->n, 0, sizeof(p->n));
    memset(p->cnt, 0, sizeof(p->cnt));
    return 1;
}

/* gh_pt2_v2.prof_cut() (log only, cache study): "stub_h rec_h k1,k2,..."
 * for the ring points since the last call: the hash of the stub keys, the
 * hash of the full record keys, and the keys of the singles that were
 * planned (full_of in the lazy loop). key = ring index * 4096 + deg * 8;
 * a single planned in the co block has 1 << 20 added.
 * Then all are zero. */
static int l_prof_cut(lua_State *L) {
    Pt2Prof *p = &get_ctx(L)->pf;
    luaL_Buffer b;
    char tmp[64];
    luaL_buffinit(L, &b);
    snprintf(tmp, sizeof(tmp), "%016llx %016llx ", (unsigned long long)p->pt_stub_h, (unsigned long long)p->pt_rec_h);
    luaL_addstring(&b, tmp);
    for (int i = 0; i < p->pt_ncut; i++) {
        snprintf(tmp, sizeof(tmp), i ? ",%d" : "%d", p->pt_cut[i]);
        luaL_addstring(&b, tmp);
    }
    if (p->pt_ncut == 0) luaL_addstring(&b, "-");
    luaL_pushresult(&b);
    p->pt_ncut = 0; p->pt_stub_h = 0; p->pt_rec_h = 0;
    return 1;
}

/* gh_pt2_v2.evaluate(inp, M, OLD) */
static int l_evaluate(lua_State *L) {
    lua_settop(L, 3);
    lua_pushcfunction(L, l_begin);
    lua_insert(L, 1);
    lua_call(L, 3, 1);
    lua_pushcfunction(L, l_step);
    lua_insert(L, 1);
    lua_call(L, 1, 2);
    return 1;
}

/* gh_pt2_v2.slices(st): the slicer's record { slices, wu = {}, over, budget } */
static int l_slices(lua_State *L) {
    Ev *e = (Ev *)luaL_checkudata(L, 1, "gh_pt2_v2_ev_mt");
    lua_createtable(L, 0, 4);
    setnum(L, "slices", e->sl_slices);
    setnum(L, "over", e->sl_over);
    if (e->sl_has_budget) setnum(L, "budget", e->sl_budget);
    lua_createtable(L, (int)e->sl_slices, 0);
    for (int i = 1; i <= (int)e->sl_slices && i < 64; i++) {
        lua_pushnumber(L, e->sl_wu[i]);
        lua_rawseti(L, -2, i);
    }
    lua_setfield(L, -2, "wu");
    return 1;
}

/* gh_pt2_v2.area_sig(x0, y0, x1, y1) -> h_terrain, h_forest
 * PT2_V2_CACHE: two hashes of the raw terrain in a map square box (the
 * engine map, not the brain's terrain change detector). h_terrain has
 * each forest square read as grass (a mined forest as a mined grass), so
 * a forest that is cut or grows does not change it. h_forest has only
 * the places of the forest squares. nil when there is no world. */
/* gh_pt2_v2.pc_free(job): PT2_V2_CACHE, a cache entry pilltake_v2.lua
 * drops: free the job's ring point store now (not at the job's GC, which
 * can come late: Lua does not see this memory). A busy job keeps it.
 * Returns true when freed. */
static int l_pc_free(lua_State *L) {
    Job *j = (Job *)luaL_checkudata(L, 1, "gh_pt2_v2_job_mt");
    if (j->freed || j->busy) { lua_pushboolean(L, 0); return 1; }
    dm_end(L, j);
    double fr0 = dl_hm_bytes(&j->pts) + dl_hm_bytes(&j->pls) + dl_hm_bytes(&j->flt) + ar_bytes(&j->par) + dl_par_bytes(j);
    hm_free(&j->pts); hm_free(&j->pls); hm_free(&j->flt); j->flt_gen++;
    ar_free(&j->par);
    dl_spar_free_all(j); free(j->spar); j->spar = NULL;
    job_watch_free(j);
    dl_trim(L, fr0);
    /* PT2_V2_DOLL_MEM_LOG: what stays until the job's GC (rays, square reads) */
    if (g_dm_on && j->dm_zb == 0) {
        DmAgg *g = dm_agg(get_ctx(L));
        j->dm_zb = ar_bytes(&j->ar) + dl_hm_bytes(&j->rays) + dl_hm_bytes(&j->sqm) + dl_hm_bytes(&j->sqf)
                 + (double)j->cap_pills * sizeof(Pill *);
        if (g) { g->zomb += j->dm_zb; if (g->zomb > g->zomb_max) g->zomb_max = g->zomb; }
    }
    lua_pushboolean(L, 1);
    return 1;
}

/* PT2_V2_CACHE: a kept job meets the pills of a new run as new tables (the
 * world makes them again). A new table of a placed pill (not in a tank)
 * takes the index of the job's pill on the same square, so the kept parts
 * (their pill indices: chains, square reads, rays) name the same pill, and
 * the re-read and the callbacks (is_ally, cover) see the pill now. */
static void pc_pill_remap(lua_State *L, Job *j) {
    if (j->npills <= 0) return;
    lua_getfield(L, S_INP, "pills");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }
    int lst = lua_gettop(L);
    unsigned char *taken = (unsigned char *)calloc((size_t)j->npills + 1, 1);
    if (!taken) { lua_pop(L, 1); return; }
    int n = (int)lua_objlen(L, lst);
    /* pass 0: the indices of tables the job knows; pass 1: the new tables */
    for (int pass = 0; pass < 2; pass++)
    for (int i = 1; i <= n; i++) {
        lua_rawgeti(L, lst, i);
        int t = lua_gettop(L);
        if (lua_istable(L, t)) {
            lua_pushvalue(L, t);
            lua_rawget(L, S_PIDX);
            int known = lua_type(L, -1) == LUA_TNUMBER;
            if (known && pass == 0) { int k = (int)lua_tonumber(L, -1); if (k >= 1 && k <= j->npills) taken[k] = 1; }
            lua_pop(L, 1);
            if (!known && pass == 1) {
                Pill q; memset(&q, 0, sizeof(q));
                pill_read(L, t, &q);
                if (q.has_mx && !q.in_tank) {
                    for (int k = 1; k <= j->npills; k++) {
                        const Pill *o = j->pills[k];
                        if (taken[k] || !o->has_mx || o->in_tank || o->mx != q.mx || o->my != q.my) continue;
                        taken[k] = 1;
                        lua_pushvalue(L, t); lua_rawseti(L, S_PILLS, k);
                        lua_pushvalue(L, t); lua_pushinteger(L, k); lua_rawset(L, S_PIDX);
                        break;
                    }
                }
            }
        }
        lua_pop(L, 1);
    }
    free(taken);
    lua_pop(L, 1);
}

/* -- PT2_TEAM_ANGER: the team's anger board (one per process) ----------
 * Each bot posts its own reading of every pill (world id, anger,
 * anger_tick) once per tick (ta_post). A bot reads the posts of the
 * other bots of its team (ta_read): a post made on this tick is not
 * seen, the post before it is. So a read sees only posts of earlier
 * ticks and does not depend on the order the threads run in. Team:
 * player q counts when q is in the reader's allies mask and the reader
 * is in the mask q posted. A spin lock keeps the rows whole (bots can
 * think on worker threads at the same time). */
#define TA_PLAYERS 16
#define TA_PILLS   64
typedef struct { double post; uint32_t mask; unsigned char has[TA_PILLS]; double anger[TA_PILLS], atick[TA_PILLS]; } TaSnap;
typedef struct { TaSnap cur, prev; int live; } TaRow;
static TaRow s_ta[TA_PLAYERS];
static volatile long s_ta_lock;
#if defined(_MSC_VER)
#include <intrin.h>
static void ta_lock(void) { while (_InterlockedExchange(&s_ta_lock, 1)) { while (s_ta_lock) _mm_pause(); } }
static void ta_unlock(void) { _InterlockedExchange(&s_ta_lock, 0); }
#else
static void ta_lock(void) { while (__sync_lock_test_and_set(&s_ta_lock, 1)) { while (s_ta_lock) { } } }
static void ta_unlock(void) { __sync_lock_release(&s_ta_lock); }
#endif
/* ta_post(player, mask, tick, flat): flat = { id, anger, anger_tick, ... } */
static int l_ta_post(lua_State *L) {
    int p = (int)luaL_checkinteger(L, 1);
    uint32_t mask = (uint32_t)luaL_checknumber(L, 2);
    double tick = luaL_checknumber(L, 3);
    luaL_checktype(L, 4, LUA_TTABLE);
    if (p < 0 || p >= TA_PLAYERS) return 0;
    TaSnap s;
    memset(&s, 0, sizeof(s));
    s.post = tick; s.mask = mask;
    int n = (int)lua_objlen(L, 4);
    for (int i = 1; i + 2 <= n; i += 3) {
        lua_rawgeti(L, 4, i); lua_rawgeti(L, 4, i + 1); lua_rawgeti(L, 4, i + 2);
        int id = (int)lua_tonumber(L, -3);
        if (id >= 0 && id < TA_PILLS) { s.has[id] = 1; s.anger[id] = lua_tonumber(L, -2); s.atick[id] = lua_tonumber(L, -1); }
        lua_pop(L, 3);
    }
    ta_lock();
    TaRow *r = &s_ta[p];
    if (!r->live || r->cur.post != tick) r->prev = r->cur;
    r->cur = s; r->live = 1;
    ta_unlock();
    return 0;
}
/* ta_read(player, mask, now): flat { id, anger, anger_tick, from, ... },
 * per pill the team post with the newest anger_tick (a tie: the higher
 * anger, then the lower player), only ticks before now */
static int l_ta_read(lua_State *L) {
    int me = (int)luaL_checkinteger(L, 1);
    uint32_t mask = (uint32_t)luaL_checknumber(L, 2);
    double now = luaL_checknumber(L, 3);
    double ba[TA_PILLS], bt[TA_PILLS];
    int bq[TA_PILLS];
    for (int k = 0; k < TA_PILLS; k++) bq[k] = -1;
    ta_lock();
    for (int q = 0; q < TA_PLAYERS; q++) {
        if (q == me || !(mask & (1u << q)) || !s_ta[q].live) continue;
        const TaSnap *s = s_ta[q].cur.post < now ? &s_ta[q].cur : &s_ta[q].prev;
        if (!(s->post < now)) continue;
        if (me < 0 || me >= 32 || !(s->mask & (1u << me))) continue;
        for (int k = 0; k < TA_PILLS; k++) {
            if (!s->has[k] || s->atick[k] > now) continue;
            if (bq[k] < 0 || s->atick[k] > bt[k] || (s->atick[k] == bt[k] && s->anger[k] > ba[k])) {
                bq[k] = q; ba[k] = s->anger[k]; bt[k] = s->atick[k];
            }
        }
    }
    ta_unlock();
    lua_newtable(L);
    int n = 0;
    for (int k = 0; k < TA_PILLS; k++) {
        if (bq[k] < 0) continue;
        lua_pushnumber(L, k); lua_rawseti(L, -2, ++n);
        lua_pushnumber(L, ba[k]); lua_rawseti(L, -2, ++n);
        lua_pushnumber(L, bt[k]); lua_rawseti(L, -2, ++n);
        lua_pushnumber(L, bq[k]); lua_rawseti(L, -2, ++n);
    }
    return 1;
}

static int l_area_sig(lua_State *L) {
    int x0 = (int)luaL_checknumber(L, 1), y0 = (int)luaL_checknumber(L, 2);
    int x1 = (int)luaL_checknumber(L, 3), y1 = (int)luaL_checknumber(L, 4);
    lua_getfield(L, LUA_REGISTRYINDEX, "winbolo_world_ptr_ptr");
    const unsigned char **wpp = (const unsigned char **)lua_touserdata(L, -1);
    lua_pop(L, 1);
    if (!wpp || !*wpp) { lua_pushnil(L); return 1; }
    const unsigned char *w = *wpp;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 255) x1 = 255;
    if (y1 > 255) y1 = 255;
    uint32_t ht = 2166136261u, hf = 2166136261u;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            unsigned t = w[y * 256 + x] & 0x0F;
            if (t == 5 || t == 13) {           /* FOREST, MINE_FOREST */
                hf = (hf ^ (uint32_t)(y * 256 + x)) * 16777619u;
                t += 2;                        /* GRASS, MINE_GRASS */
            }
            ht = (ht ^ t) * 16777619u;
        }
    }
    lua_pushnumber(L, (double)ht);
    lua_pushnumber(L, (double)hf);
    return 2;
}


/* ── PT2_V2_CACHE watch area ────────────────────────────────────────
 * An entry's watch (pilltake_v2.lua pc_cache, pc_finish): wm per square,
 * PCW_TERRAIN = a terrain or base change here drops the entry,
 * PCW_PILL = a pill here (or a pill change here) drops it; snap the map
 * at the group run's start. */
enum { PCW_TERRAIN = 1, PCW_PILL = 2 };
typedef struct { unsigned char wm[PT2_MAP_SQ]; unsigned char snap[PT2_MAP_SQ]; int has_snap; } PWatch;

static const unsigned char *pc_world(lua_State *L) {
    lua_getfield(L, LUA_REGISTRYINDEX, "winbolo_world_ptr_ptr");
    const unsigned char **wpp = (const unsigned char **)lua_touserdata(L, -1);
    lua_pop(L, 1);
    return (wpp && *wpp) ? *wpp : NULL;
}

/* pc_watch_new(): a new watch (no map: nil) */
static int l_pc_watch_new(lua_State *L) {
    if (!pc_world(L)) { lua_pushnil(L); return 1; }
    PWatch *w = (PWatch *)lua_newuserdata(L, sizeof(PWatch));
    memset(w, 0, sizeof(*w));
    luaL_newmetatable(L, "gh_pt2_v2_watch_mt");
    lua_setmetatable(L, -2);
    return 1;
}

/* pc_snap(W): the map now into W's snap; false with no map */
static int l_pc_snap(lua_State *L) {
    PWatch *w = (PWatch *)luaL_checkudata(L, 1, "gh_pt2_v2_watch_mt");
    const unsigned char *m = pc_world(L);
    if (!m) { lua_pushboolean(L, 0); return 1; }
    memcpy(w->snap, m, PT2_MAP_SQ);
    w->has_snap = 1;
    lua_pushboolean(L, 1);
    return 1;
}

/* pc_wsig(W, snap): the terrain hash over the PCW_TERRAIN squares (forest
 * read as grass) and the forest squares' hash; of the snap or the map now */
static int l_pc_wsig(lua_State *L) {
    PWatch *w = (PWatch *)luaL_checkudata(L, 1, "gh_pt2_v2_watch_mt");
    const unsigned char *m = lua_toboolean(L, 2) ? (w->has_snap ? w->snap : NULL) : pc_world(L);
    if (!m) { lua_pushnil(L); return 1; }
    uint32_t ht = 2166136261u, hf = 2166136261u;
    for (int k = 0; k < PT2_MAP_SQ; k++) {
        if (!(w->wm[k] & PCW_TERRAIN)) continue;
        unsigned t = m[k] & 0x0F;
        if (t == 5 || t == 13) {               /* FOREST, MINE_FOREST */
            hf = (hf ^ (uint32_t)k) * 16777619u;
            t += 2;                            /* GRASS, MINE_GRASS */
        }
        ht = (ht ^ (uint32_t)k) * 16777619u;
        ht = (ht ^ t) * 16777619u;
    }
    lua_pushnumber(L, (double)ht);
    lua_pushnumber(L, (double)hf);
    return 2;
}

/* pc_wdiff(W, max) (log only, PT2_V2_CACHE_DROP_LOG): the PCW_TERRAIN
 * squares where the map now differs from W's snap, as pc_wsig reads them.
 * Returns n (all changed), nt (terrain hash changes), nf (forest only) and
 * a list of at most max { k, old, new, kind } (kind 1 = terrain, 2 =
 * forest only; old/new are the tile type, m & 0x0F, or 255 for the sea). */
static int l_pc_wdiff(lua_State *L) {
    PWatch *w = (PWatch *)luaL_checkudata(L, 1, "gh_pt2_v2_watch_mt");
    int mx = (int)luaL_optinteger(L, 2, 8);
    const unsigned char *m = pc_world(L);
    if (!m || !w->has_snap) { lua_pushnil(L); return 1; }
    int n = 0, nt = 0, nf = 0, i = 0;
    lua_createtable(L, mx > 0 ? mx : 0, 0);
    for (int k = 0; k < PT2_MAP_SQ; k++) {
        if (!(w->wm[k] & PCW_TERRAIN)) continue;
        unsigned a = w->snap[k] & 0x0F, b = m[k] & 0x0F;
        int fa = (a == 5 || a == 13), fb = (b == 5 || b == 13);
        unsigned ga = fa ? a + 2 : a, gb = fb ? b + 2 : b;
        int kind = (ga != gb) ? 1 : (fa != fb) ? 2 : 0;
        if (!kind) continue;
        n++; if (kind == 1) nt++; else nf++;
        if (i < mx) {
            lua_createtable(L, 4, 0);
            lua_pushinteger(L, k); lua_rawseti(L, -2, 1);
            lua_pushinteger(L, w->snap[k] == 0xFF ? 255 : (int)a); lua_rawseti(L, -2, 2);
            lua_pushinteger(L, m[k] == 0xFF ? 255 : (int)b); lua_rawseti(L, -2, 3);
            lua_pushinteger(L, kind); lua_rawseti(L, -2, 4);
            lua_rawseti(L, -2, ++i);
        }
    }
    lua_pushinteger(L, n); lua_pushinteger(L, nt); lua_pushinteger(L, nf);
    lua_pushvalue(L, -4);
    return 4;
}

/* pc_wq(W, mx, my): the watch bits of a square (0 off the map) */
static int l_pc_wq(lua_State *L) {
    PWatch *w = (PWatch *)luaL_checkudata(L, 1, "gh_pt2_v2_watch_mt");
    double mx = luaL_checknumber(L, 2), my = luaL_checknumber(L, 3);
    int v = 0;
    if (mx >= 0 && mx <= 255 && my >= 0 && my <= 255 && mx == floor(mx) && my == floor(my))
        v = w->wm[(int)my * 256 + (int)mx];
    lua_pushinteger(L, v);
    return 1;
}

static void pc_disk(PWatch *w, int cx, int cy, double r, int bit) {
    int ri = (int)ceil(r);
    double r2 = r * r;
    for (int dy = -ri; dy <= ri; dy++) {
        int y = cy + dy;
        if (y < 0 || y > 255) continue;
        for (int dx = -ri; dx <= ri; dx++) {
            int x = cx + dx;
            if (x < 0 || x > 255) continue;
            if ((double)(dx * dx + dy * dy) <= r2) w->wm[y * 256 + x] |= (unsigned char)bit;
        }
    }
}

/* pc_watch(job, W, reach, margin, pills): W's watch from the job's marks.
 * reach: the pill reach in squares (pill_range + range_margin); margin:
 * PT2_V2_CACHE_MARGIN; pills: { x1, y1, x2, y2, ... } the placed pills'
 * squares (at the run's start). The watched pills: the group pills, and
 * each pill within reach + margin of a ring point. PCW_TERRAIN: each
 * watched pill's disk (reach + margin), each ring point's disk (margin),
 * and every square a store run read. PCW_PILL: the watched pills' squares
 * and every square within reach + margin of a ring point (a pill that
 * comes there can shoot it). Returns the watched pills, the PCW_TERRAIN
 * squares, and per read kind the read squares outside the disks. */
static int l_pc_watch(lua_State *L) {
    Job *j = (Job *)luaL_checkudata(L, 1, "gh_pt2_v2_job_mt");
    PWatch *w = (PWatch *)luaL_checkudata(L, 2, "gh_pt2_v2_watch_mt");
    double reach = luaL_checknumber(L, 3), margin = luaL_checknumber(L, 4);
    luaL_checktype(L, 5, LUA_TTABLE);
    memset(w->wm, 0, PT2_MAP_SQ);
    const unsigned char *rp = j->rpm;
    double R1 = reach + margin;
    int ns = 0, nt = 0, nring = 0;
    int out[7] = { 0, 0, 0, 0, 0, 0, 0 };
    if (rp) {
        for (int k = 0; k < PT2_MAP_SQ; k++) {
            if (rp[k] & PCM_RING) { pc_disk(w, k & 255, k >> 8, R1, PCW_PILL); nring++; }
        }
        /* the watched pills: their disks */
        int n = (int)lua_objlen(L, 5);
        for (int i = 1; i + 1 <= n; i += 2) {
            lua_rawgeti(L, 5, i); lua_rawgeti(L, 5, i + 1);
            double px = lua_tonumber(L, -2), py = lua_tonumber(L, -1);
            lua_pop(L, 2);
            if (!(px >= 0 && px <= 255 && py >= 0 && py <= 255)) continue;
            int k = (int)py * 256 + (int)px;
            if ((w->wm[k] & PCW_PILL) || (rp[k] & PCM_GROUP)) { pc_disk(w, (int)px, (int)py, R1, PCW_TERRAIN); ns++; }
        }
        for (int k = 0; k < PT2_MAP_SQ; k++) {
            if (rp[k] & PCM_GROUP) { w->wm[k] |= PCW_PILL; pc_disk(w, k & 255, k >> 8, R1, PCW_TERRAIN); }
            if (rp[k] & PCM_RING) pc_disk(w, k & 255, k >> 8, margin, PCW_TERRAIN);
        }
        /* the reads outside the disks (by kind), then watched too */
        for (int k = 0; k < PT2_MAP_SQ; k++) {
            int r = rp[k] & PCM_READS;
            if (!r) continue;
            if (!(w->wm[k] & PCW_TERRAIN)) {
                for (int b = 2; b < 7; b++) if (r & (1 << b)) out[b] += 1;
                w->wm[k] |= PCW_TERRAIN | PCW_PILL;
            }
        }
        for (int k = 0; k < PT2_MAP_SQ; k++) if (w->wm[k] & PCW_TERRAIN) { nt++; w->wm[k] |= PCW_PILL; }
    }
    lua_pushinteger(L, ns);
    lua_pushinteger(L, nt);
    lua_pushinteger(L, nring);
    lua_createtable(L, 0, 5);
    static const char *nm[7] = { NULL, NULL, "tt", "po", "sqf", "base", "walk" };
    for (int b = 2; b < 7; b++) { lua_pushinteger(L, out[b]); lua_setfield(L, -2, nm[b]); }
    return 4;
}


/* ── PT2_V2_CACHE_PART_LOG (log only): the parts of a store run ─────── */
typedef struct { int kind, slot_k, deg10, x, y, ox, oy, home; double t; int rd0, nrd, ch0, nch; } PPo;
typedef struct {
    int nobj; PPo *o; uint32_t *rd; int *ch;
    int nslot; PccSlot slot[PCC_MAXSLOT];
    unsigned char snap[PT2_MAP_SQ]; int has_snap;
} PPart;

static int part_gc(lua_State *L) {
    PPart *p = (PPart *)lua_touserdata(L, 1);
    free(p->o); free(p->rd); free(p->ch);
    p->o = NULL; p->rd = NULL; p->ch = NULL; p->nobj = 0;
    return 0;
}

static int pcc_member(int kind) {
    return kind == PO_POINT || kind == PO_FILT || kind == PO_POST || kind == PO_PLAN || kind == PO_ALEV;
}

static int pcc_sel(PObj *o, PObj ***lst, int *n, int *cap) {
    if (o->qi >= 0) return 1;
    if (!pcc_grow((void **)lst, cap, *n + 1, sizeof(PObj *))) return 0;
    o->qi = *n;
    (*lst)[(*n)++] = o;
    for (int i = 0; i < o->nch; i++) if (!pcc_sel(o->ch[i], lst, n, cap)) return 0;
    return 1;
}

static void part_home(PPart *p, int i, int h) {
    PPo *o = &p->o[i];
    for (int c = 0; c < o->nch; c++) {
        int ci = p->ch[o->ch0 + c];
        PPo *q = &p->o[ci];
        if (q->home < 0 && !pcc_member(q->kind)) { q->home = h; part_home(p, ci, h); }
    }
}

static const char *s_po_name[PO_N] = { "-", "ray", "point", "cwm", "filt", "post", "plan", "alev", "aws" };

/* pc_part_make(job, W [, k]): the parts the job's last run used (only
 * slot k's, with k), and W's snap (the run's start). Returns the part (nil
 * with no parts), an info table (counts and bytes, of the part and of the
 * job's whole part list) and the slots { { k, finish, co, wsig, skh, t } }. */
static int l_pc_part_make(lua_State *L) {
    Job *j = (Job *)luaL_checkudata(L, 1, "gh_pt2_v2_job_mt");
    PWatch *w = (PWatch *)luaL_checkudata(L, 2, "gh_pt2_v2_watch_mt");
    int has_k = !lua_isnoneornil(L, 3);
    int fk = has_k ? (int)luaL_checkinteger(L, 3) : -1;
    PccJob *pj = j->pcc;
    if (!pj || j->freed) { lua_pushnil(L); return 1; }
    for (int i = 0; i < pj->nobj; i++) pj->objs[i]->qi = -1;
    PObj **sel = NULL; int ns = 0, cap = 0, ok = 1;
    for (int i = 0; i < pj->nobj && ok; i++) {
        PObj *o = pj->objs[i];
        if (pcc_member(o->kind) && o->run == pj->run && (!has_k || o->slot_k == fk)) ok = pcc_sel(o, &sel, &ns, &cap);
    }
    if (!ok || ns == 0) { free(sel); lua_pushnil(L); return 1; }
    int nrd = 0, nch = 0;
    for (int i = 0; i < ns; i++) { nrd += sel[i]->nrd; nch += sel[i]->nch; }
    PPart *p = (PPart *)lua_newuserdata(L, sizeof(PPart));
    memset(p, 0, sizeof(*p));
    if (luaL_newmetatable(L, "gh_pt2_v2_part_mt")) {
        lua_pushcfunction(L, part_gc);
        lua_setfield(L, -2, "__gc");
    }
    lua_setmetatable(L, -2);
    p->o = (PPo *)calloc((size_t)ns, sizeof(PPo));
    p->rd = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)(nrd > 0 ? nrd : 1));
    p->ch = (int *)malloc(sizeof(int) * (size_t)(nch > 0 ? nch : 1));
    if (!p->o || !p->rd || !p->ch) { free(sel); lua_pop(L, 1); lua_pushnil(L); return 1; }
    p->nobj = ns;
    int ri = 0, ci = 0;
    for (int i = 0; i < ns; i++) {
        PObj *s = sel[i];
        PPo *o = &p->o[i];
        o->kind = s->kind; o->slot_k = s->slot_k; o->deg10 = s->deg10;
        o->x = s->x; o->y = s->y; o->ox = s->ox; o->oy = s->oy; o->t = s->t;
        o->home = pcc_member(s->kind) ? i : -1;
        o->rd0 = ri; o->nrd = s->nrd;
        memcpy(p->rd + ri, s->rd, sizeof(uint32_t) * (size_t)s->nrd); ri += s->nrd;
        o->ch0 = ci; o->nch = s->nch;
        for (int c = 0; c < s->nch; c++) p->ch[ci++] = s->ch[c]->qi;
    }
    free(sel);
    for (int i = 0; i < ns; i++) if (pcc_member(p->o[i].kind)) part_home(p, i, i);
    memcpy(p->snap, w->snap, PT2_MAP_SQ);
    p->has_snap = w->has_snap;
    for (int s = 0; s < pj->nslot; s++) {
        if (pj->slot[s].run != pj->run || (has_k && pj->slot[s].k != fk)) continue;
        p->slot[p->nslot++] = pj->slot[s];
    }
    /* info */
    lua_createtable(L, 0, 24);
    int cnt[PO_N] = { 0 }, allc[PO_N] = { 0 };
    double rdk[PO_N] = { 0 }, allrd = 0, allb = 0, b = 0;
    for (int i = 0; i < ns; i++) {
        cnt[p->o[i].kind]++; rdk[p->o[i].kind] += p->o[i].nrd;
        b += (double)sizeof(PObj) + 4.0 * p->o[i].nrd + 8.0 * p->o[i].nch;
    }
    for (int i = 0; i < pj->nobj; i++) {
        PObj *o = pj->objs[i];
        allc[o->kind]++; allrd += o->nrd;
        allb += PO_BYTES(o) + 4.0 * o->caprd + 8.0 * o->capch;
    }
    char nm[32];
    for (int k = 1; k < PO_N; k++) {
        snprintf(nm, sizeof(nm), "n_%s", s_po_name[k]); setnum(L, nm, cnt[k]);
        snprintf(nm, sizeof(nm), "rd_%s", s_po_name[k]); setnum(L, nm, rdk[k]);
        snprintf(nm, sizeof(nm), "all_%s", s_po_name[k]); setnum(L, nm, allc[k]);
    }
    setnum(L, "bytes", b); setnum(L, "all_rd", allrd); setnum(L, "all_bytes", allb);
    setnum(L, "all_n", pj->nobj);
    /* slots */
    double *th = (double *)calloc((size_t)ns, sizeof(double));
    lua_createtable(L, p->nslot, 0);
    for (int s = 0; s < p->nslot; s++) {
        double t = 0;
        for (int i = 0; i < ns; i++) {
            PPo *o = &p->o[i];
            int h = o->home;
            if (h >= 0 && p->o[h].slot_k == p->slot[s].k) t += o->t;
        }
        lua_createtable(L, 0, 6);
        setnum(L, "k", p->slot[s].k);
        setnum(L, "finish", p->slot[s].finish);
        setnum(L, "co", p->slot[s].co);
        char hx[40];
        snprintf(hx, sizeof(hx), "%016llx", (unsigned long long)p->slot[s].wsig);
        lua_pushstring(L, hx); lua_setfield(L, -2, "wsig");
        snprintf(hx, sizeof(hx), "%016llx", (unsigned long long)p->slot[s].skh);
        lua_pushstring(L, hx); lua_setfield(L, -2, "skh");
        setnum(L, "t", t);
        lua_rawseti(L, -2, s + 1);
    }
    free(th);
    return 3;
}

enum { CH_T = 1, CH_F = 2, CH_B = 4, CH_PO = 8, CH_PA = 16 };
enum { WH_P = 1, WH_B = 2, WH_T = 4, WH_F = 8 };
#define WH_HIT (WH_P | WH_B | WH_T)
typedef struct { int o, n, fh, fa; } PChg;   /* squares (-1 none) */

static uint32_t part_h(const PPart *p, int i, const uint32_t *d, uint32_t *h, unsigned char *st) {
    if (st[i] == 2) return h[i];
    if (st[i] == 1) return d[i];   /* a loop: its own hits only */
    st[i] = 1;
    uint32_t f = d[i];
    const PPo *o = &p->o[i];
    for (int c = 0; c < o->nch; c++) f |= part_h(p, p->ch[o->ch0 + c], d, h, st);
    h[i] = f; st[i] = 2;
    return f;
}

static int part_slot(const PPart *p, int k) {
    for (int s = 0; s < p->nslot; s++) if (p->slot[s].k == k) return s;
    return -1;
}

typedef struct { int key, i; } PKey;
static int pkey_lt(const void *a, const void *b) {
    const PKey *x = (const PKey *)a, *y = (const PKey *)b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->i < y->i ? -1 : x->i > y->i;
}

static void part_why(char *buf, size_t n, size_t *at, const char *name, int cells, int kept,
                     const int *why, double T, double Tk) {
    if (*at >= n) return;
    int w = snprintf(buf + *at, n - *at, " %s=%d,%d,%d,%d,%d,%d,%.1f,%.1f", name, cells, kept,
                     why[0], why[1], why[2], why[3], T, Tk);
    if (w > 0) *at += (size_t)w;
}
static void part_doll(char *buf, size_t n, size_t *at, const char *name, int cells, int kept, int reasm,
                      int rebuild, const int *why, double T, double Tk) {
    if (*at >= n) return;
    int w = snprintf(buf + *at, n - *at, " %s=%d,%d,%d,%d,%d,%d,%d,%d,%.1f,%.1f", name, cells, kept, reasm,
                     rebuild, why[0], why[1], why[2], why[3], T, Tk);
    if (w > 0) *at += (size_t)w;
}
static void why_add(int *why, int f) {
    if (f & WH_P) why[0]++; else if (f & WH_B) why[1]++; else if (f & WH_T) why[2]++; else if (f & WH_F) why[3]++;
}

/* pc_part_q(part, pills, bases, reach, margin [, cmp [, carried]]): which
 * parts the changes since the part's snap hit. pills: { o_mx, o_my, n_mx,
 * n_my, fh, fa, ... } one change per 6 (a square -1 = none; fh: a hostile
 * change as rule B counts it, fa: an ally change); bases: { mx, my, ... }
 * the changed bases; the map: cmp's snap, else the map now. Rules: O (the
 * read watch: a pill change on a read square or within reach + margin of a
 * ring point), B (Andrew: a hostile change within reach of a ring point,
 * an ally change on a ray's square), B1 (B with reach + margin). Returns
 * the stats string and { [k] = "fO,fB,fB1,t" } (a slot's whole hits). */
static int l_pc_part_q(lua_State *L) {
    PPart *p = (PPart *)luaL_checkudata(L, 1, "gh_pt2_v2_part_mt");
    luaL_checktype(L, 2, LUA_TTABLE);
    luaL_checktype(L, 3, LUA_TTABLE);
    double reach = luaL_checknumber(L, 4), margin = luaL_checknumber(L, 5);
    PPart *cmp = lua_isuserdata(L, 6) ? (PPart *)luaL_checkudata(L, 6, "gh_pt2_v2_part_mt") : NULL;
    int carried = lua_toboolean(L, 7);
    double R1 = reach + margin;
    const unsigned char *m = cmp ? (cmp->has_snap ? cmp->snap : NULL) : pc_world(L);
    int ns = p->nobj;
    unsigned char *chg = (unsigned char *)calloc(PT2_MAP_SQ, 1);
    uint32_t *d = (uint32_t *)calloc((size_t)ns + 1, sizeof(uint32_t));
    uint32_t *h = (uint32_t *)calloc((size_t)ns + 1, sizeof(uint32_t));
    uint32_t *mg = (uint32_t *)calloc((size_t)ns + 1, sizeof(uint32_t));
    double *th = (double *)calloc((size_t)ns + 1, sizeof(double));
    unsigned char *st = (unsigned char *)calloc((size_t)ns + 1, 1);
    PKey *ks = (PKey *)calloc((size_t)ns + 1, sizeof(PKey));
    PChg pc[256]; int npc = 0;
    if (!chg || !d || !h || !mg || !th || !st || !ks) {
        free(chg); free(d); free(h); free(mg); free(th); free(st); free(ks);
        lua_pushnil(L); return 1;
    }
    int nterr = 0, nfor = 0;
    if (m && p->has_snap) {
        for (int k = 0; k < PT2_MAP_SQ; k++) {
            unsigned a = p->snap[k] & 0x0F, b = m[k] & 0x0F;
            if (a == b) continue;
            int fa = (a == 5 || a == 13), fb = (b == 5 || b == 13);
            unsigned ga = fa ? a + 2 : a, gb = fb ? b + 2 : b;
            if (ga != gb) { chg[k] |= CH_T; nterr++; }
            else if (fa != fb) { chg[k] |= CH_F; nfor++; }
        }
    }
    int nb = (int)lua_objlen(L, 3);
    for (int i = 1; i + 1 <= nb; i += 2) {
        lua_rawgeti(L, 3, i); lua_rawgeti(L, 3, i + 1);
        int x = (int)lua_tonumber(L, -2), y = (int)lua_tonumber(L, -1);
        lua_pop(L, 2);
        if (x >= 0 && x <= 255 && y >= 0 && y <= 255) chg[y * 256 + x] |= CH_B;
    }
    int np = (int)lua_objlen(L, 2);
    for (int i = 1; i + 5 <= np && npc < 256; i += 6) {
        double v[6];
        for (int q = 0; q < 6; q++) { lua_rawgeti(L, 2, i + q); v[q] = lua_tonumber(L, -1); lua_pop(L, 1); }
        PChg *c = &pc[npc++];
        c->o = (v[0] >= 0 && v[0] <= 255 && v[1] >= 0 && v[1] <= 255) ? (int)v[1] * 256 + (int)v[0] : -1;
        c->n = (v[2] >= 0 && v[2] <= 255 && v[3] >= 0 && v[3] <= 255) ? (int)v[3] * 256 + (int)v[2] : -1;
        c->fh = v[4] != 0; c->fa = v[5] != 0;
        if (c->o >= 0) { chg[c->o] |= CH_PO; if (c->fa) chg[c->o] |= CH_PA; }
        if (c->n >= 0) { chg[c->n] |= CH_PO; if (c->fa) chg[c->n] |= CH_PA; }
    }
    /* each part's own hits: d (O | B << 4 | B1 << 8), mg the margin disks */
    int mr = (int)ceil(margin);
    for (int i = 0; i < ns; i++) {
        const PPo *o = &p->o[i];
        int why = 0, pO = 0, pB = 0;
        for (int r = 0; r < o->nrd; r++) {
            uint32_t v = p->rd[o->rd0 + r];
            int c = chg[v >> 8];
            if (!c) continue;
            int bits = (int)(v & 255u);
            if ((c & CH_T) && (bits & (PR_T | PR_W))) why |= WH_T;
            if ((c & CH_F) && (bits & PR_W)) why |= WH_F;
            if ((c & CH_B) && (bits & PR_B)) why |= WH_B;
            if (c & CH_PO) pO = 1;
            if ((c & CH_PA) && o->kind == PO_RAY) pB = 1;
        }
        uint32_t f0 = (uint32_t)(why | (pO ? WH_P : 0)), f1 = (uint32_t)(why | (pB ? WH_P : 0)), f2 = f1;
        if (o->kind == PO_POINT && o->x >= 0) {
            for (int c = 0; c < npc; c++) {
                int sq[2] = { pc[c].o, pc[c].n };
                for (int q = 0; q < 2; q++) {
                    if (sq[q] < 0) continue;
                    double dx = (sq[q] & 255) - o->x, dy = (sq[q] >> 8) - o->y, d2 = dx * dx + dy * dy;
                    if (d2 <= R1 * R1) { f0 |= WH_P; if (pc[c].fh) f2 |= WH_P; }
                    if (pc[c].fh && d2 <= reach * reach) f1 |= WH_P;
                }
            }
            int cx[2] = { o->x, o->ox }, cy[2] = { o->y, o->oy };
            int mw = 0;
            for (int q = 0; q < 2; q++) {
                if (cx[q] < 0) continue;
                for (int dy = -mr; dy <= mr; dy++) for (int dx = -mr; dx <= mr; dx++) {
                    if ((double)(dx * dx + dy * dy) > margin * margin) continue;
                    int x = cx[q] + dx, y = cy[q] + dy;
                    if (x < 0 || x > 255 || y < 0 || y > 255) continue;
                    int c = chg[y * 256 + x];
                    if (c & CH_T) mw |= WH_T;
                    if (c & CH_B) mw |= WH_B;
                    if (c & CH_PO) mw |= WH_P;   /* O: a pill there is in reach + margin too */
                }
            }
            mg[i] = (uint32_t)(mw | ((mw & ~WH_P) << 4) | ((mw & ~WH_P) << 8));
        }
        if (o->kind == PO_ALEV) {
            for (int c = 0; c < npc; c++) {
                if (pc[c].o != o->slot_k && pc[c].n != o->slot_k) continue;
                f0 |= WH_P;
                if (pc[c].fh) { f1 |= WH_P; f2 |= WH_P; }
            }
        }
        d[i] = f0 | (f1 << 4) | (f2 << 8);
    }
    for (int i = 0; i < ns; i++) part_h(p, i, d, h, st);
    for (int i = 0; i < ns; i++) if (p->o[i].home >= 0) th[p->o[i].home] += p->o[i].t;

    char buf[4096]; size_t at = 0;
    at += (size_t)snprintf(buf, sizeof(buf), "nobj=%d nterr=%d nfor=%d npill=%d nbase=%d", ns, nterr, nfor, npc, nb / 2);
    /* the partitions: P1 (slot), P2 (slot, 60 deg), P3 (slot, 30 deg) */
    int nsl = p->nslot > 0 ? p->nslot : 1;
    uint32_t *cf = (uint32_t *)calloc((size_t)nsl * 13, sizeof(uint32_t));
    double *ct = (double *)calloc((size_t)nsl * 13, sizeof(double));
    unsigned char *cn = (unsigned char *)calloc((size_t)nsl * 13, 1);
    int pushed = 0;
    if (cf && ct && cn) {
    static const char *rn[3] = { "O", "B", "B1" };
    for (int part = 1; part <= 3; part++) {
        memset(cf, 0, sizeof(uint32_t) * (size_t)nsl * 13);
        memset(ct, 0, sizeof(double) * (size_t)nsl * 13);
        memset(cn, 0, (size_t)nsl * 13);
        for (int i = 0; i < ns; i++) {
            const PPo *o = &p->o[i];
            if (!pcc_member(o->kind)) continue;
            int s = part_slot(p, o->slot_k);
            if (s < 0) continue;
            int c;
            if (part == 1 || o->deg10 < 0) c = 12;
            else {
                int s12 = (o->deg10 / 300) % 12;
                c = part == 2 ? s12 / 2 : s12;
            }
            cf[s * 13 + c] |= h[i] | mg[i];
            ct[s * 13 + c] += th[i];
            cn[s * 13 + c] = 1;
        }
        for (int r = 0; r < 3; r++) {
            int cells = 0, kept = 0, why[4] = { 0, 0, 0, 0 };
            double T = 0, Tk = 0;
            for (int s = 0; s < p->nslot; s++) {
                int fa = (int)((cf[s * 13 + 12] >> (4 * r)) & 15u);
                if (part == 1) {
                    cells++;
                    T += ct[s * 13 + 12];
                    why_add(why, fa);
                    if (!(fa & WH_HIT)) { kept++; Tk += ct[s * 13 + 12]; }
                    continue;
                }
                T += ct[s * 13 + 12];
                if (!(fa & WH_HIT)) Tk += ct[s * 13 + 12];
                for (int c = 0; c < 12; c++) {
                    if (!cn[s * 13 + c]) continue;
                    int f = (int)((cf[s * 13 + c] >> (4 * r)) & 15u) | fa;
                    cells++;
                    T += ct[s * 13 + c];
                    why_add(why, f);
                    if (!(f & WH_HIT)) { kept++; Tk += ct[s * 13 + c]; }
                }
            }
            char nm[16];
            snprintf(nm, sizeof(nm), "P%d%s", part, rn[r]);
            part_why(buf, sizeof(buf), &at, nm, cells, kept, why, T, Tk);
        }
    }
    /* the slot table: P1's hits per slot */
    lua_pushnil(L);    /* the string goes here */
    lua_createtable(L, 0, p->nslot);
    {
        /* again the P1 cells */
        memset(cf, 0, sizeof(uint32_t) * (size_t)nsl * 13);
        memset(ct, 0, sizeof(double) * (size_t)nsl * 13);
        for (int i = 0; i < ns; i++) {
            const PPo *o = &p->o[i];
            if (!pcc_member(o->kind)) continue;
            int s = part_slot(p, o->slot_k);
            if (s < 0) continue;
            cf[s * 13 + 12] |= h[i] | mg[i];
            ct[s * 13 + 12] += th[i];
        }
        for (int s = 0; s < p->nslot; s++) {
            char sv[96];
            uint32_t f = cf[s * 13 + 12];
            snprintf(sv, sizeof(sv), "%u,%u,%u,%.1f", f & 15u, (f >> 4) & 15u, (f >> 8) & 15u, ct[s * 13 + 12]);
            lua_pushstring(L, sv);
            lua_rawseti(L, -2, p->slot[s].k);
        }
    }
    /* the dolls (no margin disks): D1 rays, D1c centre wedges, D2 ring
     * points (a ring angle's evaluates and filter), D3 60 deg slices, D4 the
     * slot's A level, D5 the slot's plans and later work */
    {
        int nk = 0;
        for (int i = 0; i < ns; i++) {
            const PPo *o = &p->o[i];
            if ((o->kind == PO_POINT || o->kind == PO_FILT) && o->deg10 >= 0) {
                int s = part_slot(p, o->slot_k);
                if (s < 0) continue;
                ks[nk].key = s * 4000 + o->deg10; ks[nk].i = i; nk++;
            }
        }
        qsort(ks, (size_t)nk, sizeof(PKey), pkey_lt);
        static const char *dn[2] = { "O", "B" };
        for (int r = 0; r < 2; r++) {
            int sh = 4 * r;
            int why[4];
            double Tall = 0, Tlost = 0;
            for (int i = 0; i < ns; i++) Tall += p->o[i].t;
            /* D1, D1c */
            for (int kind = PO_RAY; kind <= PO_CWM; kind += 2) {
                int cells = 0, kept = 0, reasm = 0, dir = 0; double T = 0, Tk = 0;
                memset(why, 0, sizeof(why));
                for (int i = 0; i < ns; i++) {
                    const PPo *o = &p->o[i];
                    if (o->kind != kind) continue;
                    int f = (int)((d[i] >> sh) & 15u) & WH_HIT;
                    int fi = (int)((h[i] >> sh) & 15u) & WH_HIT;
                    cells++; T += o->t;
                    if (f) { dir++; why_add(why, f); Tlost += o->t; }
                    else { Tk += o->t; if (fi) reasm++; else kept++; }
                }
                char nm[16]; snprintf(nm, sizeof(nm), "%s%s", kind == PO_RAY ? "D1" : "D1c", dn[r]);
                part_doll(buf, sizeof(buf), &at, nm, cells, kept, reasm, dir, why, T, Tk);
            }
            /* D2 and D3 from the sorted ring angles */
            int c2 = 0, k2 = 0, a2 = 0, b2 = 0, w2[4] = { 0, 0, 0, 0 };
            double T2 = 0, Tk2 = 0;
            int c3 = 0, k3 = 0, a3 = 0;
            double T3 = 0, Tk3 = 0;
            int *slot_ch = (int *)calloc((size_t)nsl, sizeof(int));
            for (int a = 0; a < nk;) {
                int b = a;
                int s = ks[a].key / 4000;
                int s6 = ((ks[a].key % 4000) / 300) % 12 / 2;
                /* a slice: from a while the same slot and 60 deg */
                while (b < nk && ks[b].key / 4000 == s && ((ks[b].key % 4000) / 300) % 12 / 2 == s6) b++;
                int sl_ch = 0; double sl_t = 0;
                for (int g = a; g < b;) {
                    int e2 = g;
                    while (e2 < b && ks[e2].key == ks[g].key) e2++;
                    int dir = 0, inner = 0; double t = 0;
                    for (int q = g; q < e2; q++) {
                        int i = ks[q].i;
                        dir |= (int)((d[i] >> sh) & 15u) & WH_HIT;
                        inner |= (int)((h[i] >> sh) & 15u) & WH_HIT;
                        t += p->o[i].t;
                    }
                    c2++; T2 += t; sl_t += t;
                    if (dir) { b2++; why_add(w2, dir); Tlost += t; sl_ch = 1; }
                    else {
                        Tk2 += t;
                        if (inner) { a2++; sl_ch = 1; } else k2++;
                    }
                    g = e2;
                }
                c3++; T3 += sl_t;
                if (sl_ch) { a3++; slot_ch[s] = 1; } else { k3++; Tk3 += sl_t; }
                a = b;
            }
            part_doll(buf, sizeof(buf), &at, r ? "D2B" : "D2O", c2, k2, a2, b2, w2, T2, Tk2);
            int z[4] = { 0, 0, 0, 0 };
            part_doll(buf, sizeof(buf), &at, r ? "D3B" : "D3O", c3, k3, a3, 0, z, T3, Tk3);
            /* D4, D5 per slot */
            int c4 = 0, k4 = 0, a4 = 0, b4 = 0, w4[4] = { 0, 0, 0, 0 };
            int c5 = 0, k5 = 0, a5 = 0, b5 = 0, w5[4] = { 0, 0, 0, 0 };
            double T4 = 0, Tk4 = 0, T5 = 0, Tk5 = 0;
            for (int s = 0; s < p->nslot; s++) {
                int dir4 = 0, in4 = 0, dir5 = 0; double t4 = 0, t5 = 0;
                for (int i = 0; i < ns; i++) {
                    const PPo *o = &p->o[i];
                    if (o->slot_k != p->slot[s].k || !pcc_member(o->kind)) continue;
                    int f = (int)((d[i] >> sh) & 15u), fi = (int)((h[i] >> sh) & 15u);
                    if (o->kind == PO_ALEV) { dir4 |= f & WH_HIT; in4 |= fi & WH_HIT; t4 += o->t; }
                    else if (o->kind == PO_PLAN || o->kind == PO_POST) { dir5 |= f; t5 += o->t; }
                }
                if (carried) dir5 |= WH_P;
                c4++; T4 += t4;
                if (dir4) { b4++; why_add(w4, dir4); Tlost += t4; }
                else { Tk4 += t4; if (in4 || slot_ch[s]) a4++; else k4++; }
                c5++; T5 += t5;
                if (dir5) { b5++; why_add(w5, dir5); Tlost += t5; }
                else { Tk5 += t5; if (dir4 || in4 || slot_ch[s]) a5++; else k5++; }
            }
            free(slot_ch);
            part_doll(buf, sizeof(buf), &at, r ? "D4B" : "D4O", c4, k4, a4, b4, w4, T4, Tk4);
            part_doll(buf, sizeof(buf), &at, r ? "D5B" : "D5O", c5, k5, a5, b5, w5, T5, Tk5);
            if (at < sizeof(buf)) {
                int w = snprintf(buf + at, sizeof(buf) - at, " DA%s=%.1f,%.1f", dn[r], Tall, Tlost);
                if (w > 0) at += (size_t)w;
            }
        }
    }
    lua_pushstring(L, buf);
    lua_replace(L, -3);
    pushed = 1;
    }
    free(cf); free(ct); free(cn);
    free(chg); free(d); free(h); free(mg); free(th); free(st); free(ks);
    if (!pushed) { lua_pushstring(L, buf); lua_pushnil(L); }
    return 2;
}

/* â”€â”€ PT2_V2_DOLL: the kept job's sync â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
 * One job per player and source for the whole game (pilltake_v2.lua
 * doll_cache). Before each group run, doll_sync takes the changes since
 * the last sync (the map against the job's snap, the pill and base
 * changes from the Lua) and drops each kept part they hit: a ray (D1), a
 * ring point's evaluate (D2), a plan (D5), a filter answer, a square read
 * or fact. A part is hit by its own reads, or when one of its parts (all
 * levels) is hit. Pill rule B (Andrew): a hostile pill change hits a ring
 * point within reach + margin; an ally pill change hits a ray that read
 * its square; "exact" also lets any pill change on a read square hit.
 * A ray or a pill's centre wedges: a change of that pill. The A level of
 * a slot (D4): its reads and its rays; a hit drops the slot's points,
 * plans and filter answers. The rest is made again from the kept parts
 * on the next read. */
static int dl_hm_del(HMap *m, uint64_t a, uint64_t b) {
    if (!m->cap) return 0;
    uint64_t mask = (uint64_t)m->cap - 1;
    uint64_t i = hm_hash(a, b) & mask;
    while (m->u[i]) {
        if (m->k1[i] == a && m->k2[i] == b) break;
        i = (i + 1) & mask;
    }
    if (!m->u[i]) return 0;
    m->u[i] = 0; m->n--;
    uint64_t q = i;
    for (;;) {
        q = (q + 1) & mask;
        if (!m->u[q]) break;
        uint64_t k = hm_hash(m->k1[q], m->k2[q]) & mask;
        /* q stays when its home k is in (i, q] (cyclic) */
        if (i <= q ? (i < k && k <= q) : (i < k || k <= q)) continue;
        m->k1[i] = m->k1[q]; m->k2[i] = m->k2[q]; m->v[i] = m->v[q]; m->u[i] = 1;
        m->u[q] = 0; i = q;
    }
    return 1;
}

static double dl_hm_bytes(const HMap *m) { return (double)m->cap * (2 * sizeof(uint64_t) + sizeof(HVal) + 1); }
static double dl_pcc_bytes(const Job *j) {
    double n = 0;
    const PccJob *pj = j->pcc;
    if (pj) {
        n += sizeof(PccJob) + (double)pj->capobj * sizeof(PObj *) + dl_hm_bytes(&pj->om);
        for (int i = 0; i < pj->nobj; i++) {
            const PObj *o = pj->objs[i];
            n += PO_BYTES(o) + (double)o->caprd * sizeof(uint32_t) + (double)o->capch * sizeof(PObj *);
        }
        for (int s = 0; s < PCC_MAXSLOT; s++) {
            n += (pj->cx[s][0] ? PCC_CXN * sizeof(PObj *) : 0) + (pj->cx[s][1] ? PCC_CXN * sizeof(PObj *) : 0);
            for (int f = 0; f < 2; f++) for (int r = 0; r < PCC_FRN; r++) if (pj->fr[s][f][r]) n += PCC_FSN * sizeof(PccFlt);
        }
    }
    return n;
}
static double dl_bytes(const Job *j) {
    double n = sizeof(Job) + ar_bytes(&j->ar) + dl_par_bytes(j);
    n += dl_hm_bytes(&j->rays) + dl_hm_bytes(&j->sqm) + dl_hm_bytes(&j->sqf)
       + dl_hm_bytes(&j->pts) + dl_hm_bytes(&j->pls) + dl_hm_bytes(&j->flt);
    n += dl_pcc_bytes(j);
    if (j->dsnap) n += 2 * PT2_MAP_SQ;
    n += (double)j->cap_pills * sizeof(Pill *);
    n += j->tb_bytes;   /* PT2_TEAM_DOLL: the team records it holds */
    return n;
}

/* -- PT2_V2_DOLL_MEM_LOG (log only): the byte parts -------------------- */
#ifdef _WIN32
typedef struct {
    unsigned long cb, PageFaultCount;
    size_t PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
           QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage;
} DmPmc;
typedef struct { unsigned long cb; size_t cbAllocated, cbCommitted, cbReserved, cbMaxReserve; } DmHsum;
__declspec(dllimport) void *__stdcall GetCurrentProcess(void);
__declspec(dllimport) int __stdcall K32GetProcessMemoryInfo(void *p, DmPmc *m, unsigned long cb);
__declspec(dllimport) unsigned long __stdcall GetProcessHeaps(unsigned long n, void **h);
__declspec(dllimport) int __stdcall HeapSummary(void *h, unsigned long fl, DmHsum *s);
#endif
typedef struct { uintptr_t lo, hi; } DmRange;
typedef struct { lua_State *L; DmRange *r; int nr; HMap seen; double b; } DmWalk;
static int dm_rng_lt(const void *a, const void *b) {
    uintptr_t x = ((const DmRange *)a)->lo, y = ((const DmRange *)b)->lo;
    return x < y ? -1 : x > y;
}
/* p (sz bytes) is in a store arena chunk and not counted yet: count it */
static int dmw_add(DmWalk *w, const void *p, double sz) {
    if (!p || sz <= 0) return 0;
    uintptr_t a = (uintptr_t)p;
    int lo = 0, hi = w->nr - 1, in = 0;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (a < w->r[m].lo) hi = m - 1;
        else if (a >= w->r[m].hi) lo = m + 1;
        else { in = 1; break; }
    }
    if (!in) return 0;
    int isnew;
    hm_put(w->L, &w->seen, (uint64_t)a, 0, &isnew);
    if (!isnew) return 0;
    w->b += (double)(((size_t)sz + 15) & ~(size_t)15);
    return 1;
}
static int dm_n(int n) { return n < 0 ? 0 : (n > 100000 ? 100000 : n); }
static void dmw_ray(DmWalk *w, const Ray *r, int depth) {
    if (!r || depth > 4 || !dmw_add(w, r, sizeof(Ray))) return;
    int ns = dm_n(r->n_sq), nb = dm_n(r->n_block);
    dmw_add(w, r->sq, 8.0 * ns); dmw_add(w, r->sq_t, 8.0 * ns);
    if (r->blk && dmw_add(w, r->blk, 8.0 * nb))
        for (int i = 0; i < nb; i++) dmw_add(w, r->blk[i], sizeof(Blk));
    dmw_ray(w, r->src, depth + 1);
}
static void dmw_lane(DmWalk *w, const Lane *l) { if (l && dmw_add(w, l, sizeof(Lane))) dmw_add(w, l->v, 8.0 * dm_n(l->n)); }
static void dmw_lanes(DmWalk *w, const Lanes *l) {
    if (!l || !dmw_add(w, l, sizeof(Lanes))) return;
    for (int i = 0; i < l->n && i < PT2_MAXAIMS; i++) dmw_lane(w, l->ln[i]);
}
static void dmw_plist(DmWalk *w, const PList *l) { if (l && dmw_add(w, l, sizeof(PList))) dmw_add(w, l->v, 4.0 * dm_n(l->cap)); }
static void dmw_extra(DmWalk *w, const Extra *x) {
    if (x && dmw_add(w, x, sizeof(Extra))) { dmw_add(w, x->sq, 8.0 * dm_n(x->cap)); dmw_add(w, x->shots, 8.0 * dm_n(x->cap)); }
}
static void dmw_plan(DmWalk *w, const Plan *p) { if (p && dmw_add(w, p, sizeof(Plan))) dmw_add(w, p->v, (double)sizeof(PlanE) * dm_n(p->cap)); }
static void dmw_wb(DmWalk *w, const WallBase *b) {
    if (!b || !dmw_add(w, b, sizeof(WallBase))) return;
    dmw_add(w, b->forbid, 8.0 * dm_n(b->nf));
    if (b->U && dmw_add(w, b->U, (double)sizeof(UBase) * dm_n(b->nU)))
        for (int i = 0; i < dm_n(b->nU); i++) {
            dmw_add(w, b->U[i].on_sq, 8.0 * dm_n(b->U[i].n_on)); dmw_add(w, b->U[i].on_v, 8.0 * dm_n(b->U[i].n_on));
            dmw_ray(w, b->U[i].r, 0);
        }
}
static void dmw_sm(DmWalk *w, const SlotMemo *m) { if (m) { dmw_add(w, m->sq, 8.0 * dm_n(m->cap)); dmw_add(w, m->v, dm_n(m->cap)); } }
static void dmw_rec(DmWalk *w, const Rec *r, int depth) {
    if (!r || depth > 4 || !dmw_add(w, r, sizeof(Rec))) return;
    dmw_plist(w, r->T); dmw_plist(w, r->chain);
    if (r->rays && dmw_add(w, r->rays, sizeof(RayList))) {
        int n = dm_n(r->rays->n);
        if (dmw_add(w, r->rays->v, 8.0 * n)) for (int i = 0; i < n; i++) dmw_ray(w, r->rays->v[i], 0);
    }
    dmw_lane(w, r->lane);
    dmw_add(w, r->clear, sizeof(Aims));
    dmw_lanes(w, r->lanes);
    dmw_extra(w, r->extra_in); dmw_extra(w, r->extra);
    if (r->uncovered && dmw_add(w, r->uncovered, sizeof(IList))) dmw_add(w, r->uncovered->v, 4.0 * dm_n(r->uncovered->n));
    dmw_plan(w, r->plan);
    if (r->sp && dmw_add(w, r->sp, (double)sizeof(StartPill) * dm_n(r->n_sp)))
        for (int i = 0; i < dm_n(r->n_sp); i++) dmw_add(w, r->sp[i].pl, (double)sizeof(PlanSq) * dm_n(r->sp[i].np));
    if (r->sc && dmw_add(w, r->sc, (double)sizeof(StartLink) * dm_n(r->n_sc)))
        for (int i = 0; i < dm_n(r->n_sc); i++) dmw_add(w, r->sc[i].pl, (double)sizeof(PlanSq) * dm_n(r->sc[i].np));
    dmw_add(w, r->xc, (double)sizeof(XWall) * dm_n(r->n_xc));
    dmw_wb(w, r->wb);
    if (r->sm && dmw_add(w, r->sm, sizeof(SlotMemo))) dmw_sm(w, r->sm);
    dmw_add(w, r->hold, sizeof(Hold));
    dmw_rec(w, r->done, depth + 1);
}
static void dm_put_k(char *buf, size_t cap, size_t *at, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (*at < cap) { int n = vsnprintf(buf + *at, cap - *at, fmt, ap); if (n > 0) *at += (size_t)n; }
    if (*at > cap) *at = cap;
    va_end(ap);
}
static void dm_put_hm(char *b, size_t cap, size_t *at, const char *nm, const HMap *m) {
    dm_put_k(b, cap, at, " %s_n=%d %s_cap=%d %s_b=%.0f", nm, m->n, nm, m->cap, nm, dl_hm_bytes(m));
}
static void dm_put_ar(char *b, size_t cap, size_t *at, const char *nm, const Arena *a) {
    int nc = 0;
    double fill = 0;
    for (const Chunk *c = a->head; c; c = c->next) { nc++; fill += (double)c->used; }
    /* used: bytes given out (ntot, counts lane blocks cut back later);
     * fill: the bytes in the chunks now */
    dm_put_k(b, cap, at, " %s_cb=%.0f %s_used=%.0f %s_fill=%.0f %s_nc=%d", nm, a->cb, nm, a->ntot, nm, fill, nm, nc);
}
/* gh_pt2_v2.dl_mem_on(on): PT2_V2_DOLL_MEM_LOG; the side maps start now */
static int l_dl_mem_on(lua_State *L) { g_dm_on = lua_toboolean(L, 1); return 0; }
/* gh_pt2_v2.doll_opts(real_fill, scratch_out, poison, copy_share, pobj_small, hm_fit, pobj_free, spar_kb, heap_trim): the doll cache's memory knobs (Pt2Ctx);
 * none changes a result */
static int l_doll_opts(lua_State *L) {
    Pt2Ctx *c = get_ctx(L);
    c->dl_real_fill = lua_toboolean(L, 1);
    c->dl_scratch_out = lua_toboolean(L, 2);
    c->dl_poison = lua_toboolean(L, 3);
    c->dl_copy_share = lua_toboolean(L, 4);
    c->dl_pobj_small = lua_toboolean(L, 5);
    c->dl_hm_fit = lua_toboolean(L, 6);
    c->dl_pobj_free = lua_toboolean(L, 7);
    c->dl_spar_kb = (int)luaL_optnumber(L, 8, 0);
    if (c->dl_spar_kb < 0 || c->dl_spar_kb > 65536) c->dl_spar_kb = 0;
    c->dl_heap_trim = lua_toboolean(L, 9);
    return 0;
}
/* gh_pt2_v2.dl_mem_end(job, src): a doll job pilltake_v2.lua drops (before pc_free) */
static int l_dl_mem_end(lua_State *L) {
    Job *j = (Job *)luaL_checkudata(L, 1, "gh_pt2_v2_job_mt");
    int src = (int)luaL_optnumber(L, 2, 2);
    if (j->dm) j->dm->src = src < 0 || src > 2 ? 2 : src;
    dm_end(L, j);
    return 0;
}
/* gh_pt2_v2.dl_mem(job or nil, src): a "k=v ..." string of the job's byte
 * parts, its records' hit sums, the player's sums and the process */
static int l_dl_mem(lua_State *L) {
    Job *j = lua_isuserdata(L, 1) ? (Job *)luaL_checkudata(L, 1, "gh_pt2_v2_job_mt") : NULL;
    int src = (int)luaL_optnumber(L, 2, 2);
    if (src < 0 || src > 2) src = 2;
    size_t cap = 16384, at = 0;
    char *b = (char *)malloc(cap);
    if (!b) { lua_pushstring(L, "oom"); return 1; }
    b[0] = 0;
    int64_t t0 = pf_clock();
#ifdef _WIN32
    {
        DmPmc pm; memset(&pm, 0, sizeof(pm)); pm.cb = sizeof(pm);
        K32GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof(pm));
        void *hs[64]; unsigned long nh = GetProcessHeaps(64, hs);
        double ha = 0, hc = 0, hr = 0;
        for (unsigned long i = 0; i < nh && i < 64; i++) {
            DmHsum s; memset(&s, 0, sizeof(s)); s.cb = sizeof(s);
            if (HeapSummary(hs[i], 0, &s)) { ha += (double)s.cbAllocated; hc += (double)s.cbCommitted; hr += (double)s.cbReserved; }
        }
        dm_put_k(b, cap, &at, "ws=%.0f ws_peak=%.0f priv=%.0f nheap=%lu heap_alloc=%.0f heap_commit=%.0f heap_res=%.0f",
                 (double)pm.WorkingSetSize, (double)pm.PeakWorkingSetSize, (double)pm.PrivateUsage, nh, ha, hc, hr);
    }
#else
    dm_put_k(b, cap, &at, "ws=0 ws_peak=0 priv=0 nheap=0 heap_alloc=0 heap_commit=0 heap_res=0");
#endif
    DmAgg *g = dm_agg(get_ctx(L));
    if (g) dm_put_k(b, cap, &at, " zomb=%.0f zomb_max=%.0f njobs_end=%.0f", g->zomb, g->zomb_max, g->njobs_end);
    static const char *kn[DMK_N] = { "ray", "pt", "pl", "flt" };
    if (g) {
        /* the player's sums of this source (the ended jobs and this one) */
        for (int k = 0; k < DMK_N; k++) {
            const DmK *q = &g->k[src][k];
            dm_put_k(b, cap, &at, " a_%s=%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f",
                     kn[k], q->st_n, q->st_b, q->rp_n, q->rp_b, q->hit_a, q->hit_l, q->dr_n, q->dr_b, q->dr_l0_n, q->dr_l0_b,
                     q->dr_a0_n, q->dr_a0_b, q->en_n, q->en_b, q->en_l0_n, q->en_l0_b, q->en_a0_n, q->en_a0_b);
            dm_put_k(b, cap, &at, " h_%s=", kn[k]);
            for (int i = 0; i < DM_NHB; i++) dm_put_k(b, cap, &at, "%s%.0f:%.0f", i ? "," : "", q->hb_n[i], q->hb_b[i]);
        }
    }
    if (j && !j->freed) {
        if (j->dm) j->dm->src = src;
        dm_put_k(b, cap, &at, " drun=%d dl_bytes=%.0f sizeof_job=%u", j->drun, dl_bytes(j), (unsigned)sizeof(Job));
        dm_put_ar(b, cap, &at, "ar", &j->ar);
        dm_put_ar(b, cap, &at, "par", &j->par);
        /* slot arenas: chunk bytes, given out, live record bytes (nb) */
        double scb = 0, sused = 0, slive = 0, sfill = 0; int nsa = 0, nsc = 0;
        double lb[PCC_MAXSLOT]; memset(lb, 0, sizeof(lb));
        int pnull = 0, lnull = 0;
        for (int i = 0; i < j->pts.cap; i++) if (j->pts.u[i]) {
            const PEnt *pe = (const PEnt *)j->pts.v[i].p;
            if (!pe) { pnull++; continue; }
            if (pe->si >= 0 && pe->si < PCC_MAXSLOT) lb[pe->si] += pe->nb;
        }
        for (int i = 0; i < j->pls.cap; i++) if (j->pls.u[i]) {
            const PPlan *pp = (const PPlan *)j->pls.v[i].p;
            if (!pp) { lnull++; continue; }
            if (pp->si >= 0 && pp->si < PCC_MAXSLOT) lb[pp->si] += pp->nb;
        }
        if (j->spar) for (int s = 0; s < PCC_MAXSLOT; s++) if (j->spar[s].head) {
            nsa++; scb += j->spar[s].cb; sused += j->spar[s].ntot; slive += lb[s];
            for (const Chunk *c = j->spar[s].head; c; c = c->next) { nsc++; sfill += (double)c->used; }
        }
        dm_put_k(b, cap, &at, " spar_n=%d spar_nc=%d spar_cb=%.0f spar_used=%.0f spar_fill=%.0f spar_live=%.0f pts_null=%d pls_null=%d",
                 nsa, nsc, scb, sused, sfill, slive, pnull, lnull);
        /* the bytes a stored point or plan can reach in the store arenas
         * (the kept record) against the bytes its making took (nb) */
        {
            DmWalk w; memset(&w, 0, sizeof(w)); w.L = L;
            int nr = 0;
            for (const Chunk *c = j->par.head; c; c = c->next) nr++;
            nr += nsc;
            w.r = (DmRange *)malloc(sizeof(DmRange) * (size_t)(nr + 1));
            if (w.r) {
                for (const Chunk *c = j->par.head; c; c = c->next) { w.r[w.nr].lo = (uintptr_t)c->data; w.r[w.nr].hi = (uintptr_t)c->data + c->used; w.nr++; }
                if (j->spar) for (int s = 0; s < PCC_MAXSLOT; s++)
                    for (const Chunk *c = j->spar[s].head; c; c = c->next) { w.r[w.nr].lo = (uintptr_t)c->data; w.r[w.nr].hi = (uintptr_t)c->data + c->used; w.nr++; }
                qsort(w.r, (size_t)w.nr, sizeof(DmRange), dm_rng_lt);
                double pnb = 0, lnb = 0, prb = 0, lrb = 0;
                for (int i = 0; i < j->pts.cap; i++) if (j->pts.u[i] && j->pts.v[i].p) {
                    const PEnt *pe = (const PEnt *)j->pts.v[i].p;
                    double b0 = w.b;
                    dmw_add(&w, pe, sizeof(PEnt));
                    dmw_rec(&w, pe->r, 0);
                    prb += w.b - b0; pnb += pe->nb;
                }
                for (int i = 0; i < j->pls.cap; i++) if (j->pls.u[i] && j->pls.v[i].p) {
                    const PPlan *pp = (const PPlan *)j->pls.v[i].p;
                    double b0 = w.b;
                    dmw_add(&w, pp, sizeof(PPlan));
                    dmw_rec(&w, pp->out, 0);
                    dmw_add(&w, pp->clr, sizeof(Aims)); dmw_lanes(&w, pp->lns);
                    dmw_wb(&w, pp->wb); dmw_plan(&w, pp->plan); dmw_extra(&w, pp->extra);
                    if (pp->has_sm) dmw_sm(&w, &pp->sm);
                    lrb += w.b - b0; lnb += pp->nb;
                }
                dm_put_k(b, cap, &at, " pt_nb=%.0f pt_reach=%.0f pl_nb=%.0f pl_reach=%.0f walk_seen=%d",
                         pnb, prb, lnb, lrb, w.seen.n);
                free(w.r);
            }
            hm_free(&w.seen);
        }
        dm_put_hm(b, cap, &at, "rays", &j->rays);
        dm_put_hm(b, cap, &at, "sqm", &j->sqm);
        dm_put_hm(b, cap, &at, "sqf", &j->sqf);
        dm_put_hm(b, cap, &at, "pts", &j->pts);
        dm_put_hm(b, cap, &at, "pls", &j->pls);
        dm_put_hm(b, cap, &at, "flt", &j->flt);
        dm_put_k(b, cap, &at, " dsnap=%d dacc=%d dlb_bits=%d rpm=%d pills_cap=%d sqfnew_cap=%d",
                 j->dsnap ? PT2_MAP_SQ : 0, j->dacc ? PT2_MAP_SQ : 0, j->dlb_bits ? (int)(DLB_BITS / 8) : 0,
                 j->rpm ? PT2_MAP_SQ : 0, j->cap_pills * (int)sizeof(Pill *), j->cap_sqf_new * (int)sizeof(int64_t));
        PccJob *pj = j->pcc;
        if (pj) {
            double n[PO_N] = { 0 }, rdc[PO_N] = { 0 }, rdu[PO_N] = { 0 }, chc[PO_N] = { 0 }, chu[PO_N] = { 0 };
            double dn[PO_N] = { 0 }, db[PO_N] = { 0 }, nb[PO_N] = { 0 };
            for (int i = 0; i < pj->nobj; i++) {
                const PObj *o = pj->objs[i];
                int k = o->kind > 0 && o->kind < PO_N ? o->kind : 0;
                n[k]++; nb[k] += PO_BYTES(o); rdc[k] += (double)o->caprd * 4; rdu[k] += (double)o->nrd * 4;
                chc[k] += (double)o->capch * 8; chu[k] += (double)o->nch * 8;
                /* a ray, standoff point or plan part whose record is not stored now */
                HMap *m = k == PO_RAY ? &j->rays : (k == PO_POINT ? &j->pts : (k == PO_PLAN ? &j->pls : NULL));
                if (m) {
                    HVal *v = hm_find(m, o->ka, o->kb);
                    if (!v || !v->p) { dn[k]++; db[k] += PO_BYTES(o) + (double)o->caprd * 4 + (double)o->capch * 8; }
                }
            }
            int ncx = 0, nfr = 0;
            for (int s = 0; s < PCC_MAXSLOT; s++) {
                ncx += (pj->cx[s][0] != NULL) + (pj->cx[s][1] != NULL);
                for (int f = 0; f < 2; f++) for (int r = 0; r < PCC_FRN; r++) nfr += pj->fr[s][f][r] != NULL;
            }
            dm_put_k(b, cap, &at, " sizeof_pobj=%u nobj=%d capobj=%d nslot=%d pccjob=%u cx_n=%d cx_b=%.0f fr_n=%d fr_b=%.0f",
                     (unsigned)sizeof(PObj), pj->nobj, pj->capobj, pj->nslot, (unsigned)sizeof(PccJob),
                     ncx, (double)ncx * PCC_CXN * sizeof(PObj *), nfr, (double)nfr * PCC_FSN * sizeof(PccFlt));
            dm_put_hm(b, cap, &at, "om", &pj->om);
            static const char *pn[PO_N] = { "x", "ray", "point", "cwm", "filt", "post", "plan", "alev", "aws" };
            for (int k = 1; k < PO_N; k++)
                dm_put_k(b, cap, &at, " o_%s=%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f", pn[k], n[k], rdc[k], rdu[k], chc[k], chu[k], dn[k], db[k], nb[k]);
        }
        if (j->dm) {
            /* the live records: n, bytes, never hit in a later run, never hit */
            for (int k = 0; k < DMK_N; k++) {
                const HMap *m = &j->dm->h[k];
                double ln = 0, lbb = 0, l0n = 0, l0b = 0, a0n = 0, a0b = 0;
                for (int i = 0; i < m->cap; i++) if (m->u[i]) {
                    uint64_t v = (uint64_t)m->v[i].i;
                    double nb = (double)(v & 0x0FFFFFFFull);
                    ln++; lbb += nb;
                    if (!((v >> 48) & 255)) { l0n++; l0b += nb; }
                    if (!(v >> 56)) { a0n++; a0b += nb; }
                }
                dm_put_k(b, cap, &at, " l_%s=%.0f,%.0f,%.0f,%.0f,%.0f,%.0f", kn[k], ln, lbb, l0n, l0b, a0n, a0b);
            }
            double sb = 0;
            for (int k = 0; k < DMK_N; k++) sb += dl_hm_bytes(&j->dm->h[k]);
            dm_put_k(b, cap, &at, " dm_side_b=%.0f", sb);
        }
    }
    dm_put_k(b, cap, &at, " dm_us=%.0f", (double)(pf_clock() - t0) * pf_tick_us());
    lua_pushstring(L, b);
    free(b);
    return 1;
}

typedef struct { int sq; int c; } DlSq;
/* DL_OWNP: a wedge set's own hit is pill changes on its squares only;
 * DL_PONLY: the part is dirty by such hits only (PT2_V2_DOLL_PILL_NARROW).
 * DL_OWNW: a wedge set's own hit has blocking-square changes (terrain on
 * its read squares) that its users test by angle; DL_WONLY: the part is
 * dirty by such hits (and maybe pill-only hits) only
 * (PT2_V2_DOLL_WEDGE_NARROW) */
enum { DL_OWN = 1, DL_DIRTY = 2, DL_DONE = 4, DL_BUSY = 8, DL_OWNP = 16, DL_PONLY = 32, DL_OWNW = 64, DL_WONLY = 128 };

/* -- PT2_V2_DOLL_WEDGE_NARROW ------------------------------------------
 * A terrain change on square B that a wedge set read (the centre wedges
 * of pill X, PO_CWM; the aim wedges of goal pill A, PO_AWS) changes only
 * B's wedge in the set: the old and the new wedge of B have the same
 * angle range and distances (make_wedge reads only B's place; only the
 * kind and shots differ), so their union is that one wedge. The set's
 * other wedges, their nearest-first order (near, then square) and their
 * bins stay as they were. A user of the set reads it at one bearing:
 *   predict (a standoff point's lazy test, centre wedges of X = goal pill
 *     A): only the wedges with wedge_state != 0 at the point's bearing
 *     from X; the point keeps that query (pq_th, pq_dmn, pq_dmx).
 *   cant (a standoff point's filter answer, aim wedges of A): from each
 *     aim point, only the wedges with wedge_state == 2 at the standoff point.
 * Mode 2 (per point) drops a standoff point whose query B's wedge can
 * meet, and a filter answer (with cant read: bits 2 and 4) whose
 * standoff point is in B's inner range from any of the 9 aim points and at least
 * B's far distance + the least ts_s1 behind it. Mode 1 (per slice) drops
 * each of the 12 slices (30 deg around the goal pill) that meets B's
 * range: from X for the centre wedges (the slice of the point's bearing),
 * from each aim point, widened by the most the bearing from the aim point
 * and from the goal pill centre can differ there, for the aim wedges. No
 * standoff point or plan reads the aim wedges (only cant does), so an A
 * level dirty only by its aim wedge set does not drop its slot. Rays on
 * B, a part whose own reads have B (not a wedge set), and a pill change of
 * X itself drop as before. */
typedef struct {
    int qi, kind, x, y;        /* the wedge set part (its index, kind, the pill square) */
    int s0, n;                 /* its changed squares B in t_dl_wsq[s0 .. s0 + n) */
    Wedge *w; int wok;         /* B's wedges: CWM n (from X), AWS 9 n (from each aim point) */
    unsigned char *wv;         /* 0: make_wedge gave none (the set has no such wedge) */
    unsigned mask; int mok;    /* mode 1: the slices B's wedges meet */
} DlW;
static PF_TLS int t_dl_wn;            /* PT2_V2_DOLL_WEDGE_NARROW mode (0 off) */
static PF_TLS int *t_dl_wsq; static PF_TLS int t_dl_wsqn, t_dl_wsqcap;
static PF_TLS DlW *t_dl_wr; static PF_TLS int t_dl_wrn, t_dl_wrcap;
static PF_TLS int *t_dl_wri;          /* part index -> record index + 1 */
static PF_TLS int t_dl_wns;           /* the part count t_dl_wri has */
static PF_TLS double t_dl_ws1;        /* the job's least ts_s1 (-1e9: not known) */
static PF_TLS int64_t t_dl_wclk;      /* the test time (pf_clock ticks) */
static PF_TLS double t_dl_wtests, t_dl_wpkeep;
#define DLW_EPS 1e-7

/* B (square sq) of wedge set part o (index o->qi): 0 when out of memory */
static int dl_w_add(const PObj *o, int sq) {
    if (!t_dl_wri) {
        t_dl_wri = (int *)calloc((size_t)t_dl_wns + 1, sizeof(int));
        if (!t_dl_wri) return 0;
    }
    int ri = t_dl_wri[o->qi] - 1;
    if (ri < 0) {
        if (!pcc_grow((void **)&t_dl_wr, &t_dl_wrcap, t_dl_wrn + 1, sizeof(DlW))) return 0;
        ri = t_dl_wrn++;
        DlW *r = &t_dl_wr[ri];
        memset(r, 0, sizeof(*r));
        r->qi = o->qi; r->kind = o->kind; r->x = o->x; r->y = o->y; r->s0 = t_dl_wsqn;
        t_dl_wri[o->qi] = ri + 1;
    }
    if (!pcc_grow((void **)&t_dl_wsq, &t_dl_wsqcap, t_dl_wsqn + 1, sizeof(int))) return 0;
    t_dl_wsq[t_dl_wsqn++] = sq;
    t_dl_wr[ri].n++;
    return 1;
}
static void dl_w_free(void) {
    for (int i = 0; i < t_dl_wrn; i++) { free(t_dl_wr[i].w); free(t_dl_wr[i].wv); }
    free(t_dl_wr); free(t_dl_wsq); free(t_dl_wri);
    t_dl_wr = NULL; t_dl_wsq = NULL; t_dl_wri = NULL;
    t_dl_wrn = t_dl_wrcap = t_dl_wsqn = t_dl_wsqcap = 0;
}
/* the wedges of B (as the set's maker made them); 0 when out of memory */
static int dl_w_wedges(DlW *r) {
    if (r->wok) return 1;
    int na = r->kind == PO_AWS ? PT2_MAXAIMS : 1, nw = na * r->n;
    r->w = (Wedge *)calloc((size_t)nw + 1, sizeof(Wedge));
    r->wv = (unsigned char *)calloc((size_t)nw + 1, 1);
    if (!r->w || !r->wv) return 0;
    for (int b = 0; b < r->n; b++) {
        int sq = t_dl_wsq[r->s0 + b];
        double mx = sq & 255, my = sq >> 8;
        for (int a = 0; a < na; a++) {
            double ax, ay;
            if (r->kind == PO_AWS) { ax = r->x * 256.0 + s_aims9[a][0]; ay = r->y * 256.0 + s_aims9[a][1]; }
            else { ax = r->x * 256.0 + 128; ay = r->y * 256.0 + 128; }
            r->wv[b * na + a] = (unsigned char)make_wedge(ax, ay, mx, my, K_WALL, 0, 0, &r->w[b * na + a]);
        }
    }
    r->wok = 1;
    return 1;
}
/* the 30 deg slice (0 to 11) of bearing th */
static int dl_w_slice(double th) {
    double deg = th * 180 / PT2_PI;
    if (deg < 0) deg += 360;
    int s = (int)floor(deg / 30);
    return s < 0 ? 0 : (s > 11 ? 11 : s);
}
/* the slices that the bearings m - h .. m + h meet */
static unsigned dl_w_smask(double m, double h) {
    if (h >= PT2_PI) return 0xFFFu;
    unsigned k = 0;
    for (int s = 0; s < 12; s++) {
        double ms = (30.0 * s + 15) * PT2_PI / 180;
        if (fabs(wrap(m - ms)) <= h + PT2_PI / 12 + DLW_EPS) k |= 1u << s;
    }
    return k;
}
/* mode 1: the slices of r's B wedges */
static unsigned dl_w_mask(DlW *r) {
    if (r->mok) return r->mask;
    unsigned k = 0;
    if (!dl_w_wedges(r)) k = 0xFFFu;
    int na = r->kind == PO_AWS ? PT2_MAXAIMS : 1;
    for (int b = 0; k != 0xFFFu && b < r->n; b++) {
        for (int a = 0; a < na; a++) {
            if (!r->wv[b * na + a]) continue;
            const Wedge *w = &r->w[b * na + a];
            if (r->kind == PO_CWM) {
                /* predict: the outer range, any distance */
                k |= dl_w_smask(w->c + (w->lo_o + w->hi_o) / 2, (w->hi_o - w->lo_o) / 2);
                continue;
            }
            /* cant: state 2 needs the inner range (none: never 2) and the
             * standoff point P at least far + ts_s1 from the aim point a; seen
             * from the goal pill centre O (v = |a - O| away) its bearing
             * is at most asin(v / |P - O|) off, |P - O| >= that - v */
            if (w->lo_i > w->hi_i) continue;
            double vx = s_aims9[a][0] - 128, vy = s_aims9[a][1] - 128, v = sqrt(vx * vx + vy * vy);
            double dlo = w->far + t_dl_ws1, del;
            if (v <= 0) del = 0;
            else if (dlo - v > v) del = asin(v / (dlo - v)) + DLW_EPS;
            else { k = 0xFFFu; break; }
            k |= dl_w_smask(w->c + (w->lo_i + w->hi_i) / 2, (w->hi_i - w->lo_i) / 2 + del);
        }
    }
    r->mask = k; r->mok = 1;
    return k;
}
/* a standoff point o whose centre wedge set ch has B hits: 1 when B's
 * wedge can be in its predict query (it must be made again) */
static int dl_w_point(const PObj *o, const PObj *ch) {
    int64_t t0 = pf_clock();
    t_dl_wtests += 1;
    int hit = 1;
    int ri = (t_dl_wri && ch->qi >= 0) ? t_dl_wri[ch->qi] - 1 : -1;
    if (ri >= 0 && o->pq) {
        DlW *r = &t_dl_wr[ri];
        if (t_dl_wn == 1) hit = (int)((dl_w_mask(r) >> dl_w_slice(o->pq_th)) & 1u);
        else if (!dl_w_wedges(r)) hit = 1;
        else {
            hit = 0;
            for (int b = 0; !hit && b < r->n; b++) {
                if (!r->wv[b]) continue;
                const Wedge *w = &r->w[b];
                /* wedge_state(w, th, dmn, dmx) != 0, with a hair of room */
                double rel = wrap(o->pq_th - w->c);
                if (rel < w->lo_o - DLW_EPS || rel > w->hi_o + DLW_EPS) continue;
                if (w->near > o->pq_dmx + SLACK + DLW_EPS || w->far < o->pq_dmn - SLACK - DLW_EPS) continue;
                hit = 1;
            }
        }
    }
    if (!hit) t_dl_wpkeep += 1;
    t_dl_wclk += pf_clock() - t0;
    return hit;
}
/* a filter answer (ring square sq, value v: bits 2 and 4 = cant read,
 * bits 40 to 55 the standoff point in its square) of a slot whose aim wedge
 * set r has B hits: 1 when it must go */
static int dl_w_flt(DlW *r, int sq, int64_t v) {
    if ((v & 6) != 6) return 0;   /* no cant test was read */
    int64_t t0 = pf_clock();
    t_dl_wtests += 1;
    double px = (sq & 255) * 256.0 + (double)((v >> 40) & 255), py = (sq >> 8) * 256.0 + (double)((v >> 48) & 255);
    int hit = 1;
    if (t_dl_wn == 1) {
        double ox = r->x * 256.0 + 128, oy = r->y * 256.0 + 128;
        hit = (int)((dl_w_mask(r) >> dl_w_slice(bearing(px - ox, py - oy))) & 1u);
    } else if (dl_w_wedges(r)) {
        hit = 0;
        for (int b = 0; !hit && b < r->n; b++) {
            for (int a = 0; a < PT2_MAXAIMS; a++) {
                if (!r->wv[b * PT2_MAXAIMS + a]) continue;
                const Wedge *w = &r->w[b * PT2_MAXAIMS + a];
                if (w->lo_i > w->hi_i) continue;
                double ax = r->x * 256.0 + s_aims9[a][0], ay = r->y * 256.0 + s_aims9[a][1];
                double dx = px - ax, dy = py - ay;
                double rel = wrap(bearing(dx, dy) - w->c);
                if (rel < w->lo_i - DLW_EPS || rel > w->hi_i + DLW_EPS) continue;
                /* state 2: far <= d - ts_s1 - SLACK */
                if (w->far > sqrt(dx * dx + dy * dy) - t_dl_ws1 + DLW_EPS) continue;
                hit = 1; break;
            }
        }
    }
    t_dl_wclk += pf_clock() - t0;
    return hit;
}

/* PT2_V2_DOLL_EVENT_LOG (log only): why a part was dropped */
typedef struct { uint8_t code, flags, field; uint16_t csq, ckind; float ov, nv; } DlCause;
static PF_TLS const unsigned char *t_dl_om, *t_dl_nm;   /* doll_sync's old and new map (log only) */
static void dl_cz(DlCause *z, int code, int sq, int kind, double ov, double nv, int field) {
    if (!z) return;
    z->code = (uint8_t)code; z->csq = (uint16_t)(sq < 0 ? 0xFFFF : sq); z->ckind = (uint16_t)kind;
    z->ov = (float)ov; z->nv = (float)nv; z->field = (uint8_t)field; z->flags = 0;
}
static void dl_cz_sq(DlCause *z, int code, int sq, int kind) {
    if (!z) return;
    dl_cz(z, code, sq, kind, t_dl_om ? (t_dl_om[sq] & 0x0F) : -1, t_dl_nm ? (t_dl_nm[sq] & 0x0F) : -1, 0);
}
static void dl_cz_pc(DlCause *z, int code, int sq, int kind, const PChg *p) {
    if (!z) return;
    dl_cz(z, code, sq, kind, p->o, p->n, (p->fh ? 1 : 0) | (p->fa ? 2 : 0));
}
static int dl_own(const PObj *o, const unsigned char *chg, const DlSq *cs, int ncs, const PChg *pc, int npc,
                  double R1, double margin, int exact, double S, DlCause *cz) {
    int k = o->kind;
    /* S >= 0 (PT2_V2_DOLL_PILL_NARROW, rule B): a pill change hits a ring
     * point or plan within S (pill range + PT2_V2_DOLL_PILL_SHOOT_R_EXTRA)
     * of its old or new square; a wedge set hit by pill changes on its
     * squares only is a pill-only hit (2), which a point or plan does not
     * take from it (its own S test has that pill change) */
    int narrow = S >= 0 && !exact, pon = 0, wq = 0;
    /* PT2_V2_DOLL_WEDGE_NARROW: a terrain change on a wedge set's read
     * square is a wedge hit (4) that its users test by angle */
    int wn = t_dl_wn && !exact;
    if (k == PO_AWS) {
        /* the aim wedges: the A level's own reads before (a pill there
         * counts only when exact, as for the A level) */
        for (int r = 0; r < o->nrd; r++) {
            uint32_t v = o->rd[r];
            int sq = (int)(v >> 8), c = chg[sq], bits = (int)(v & 255u);
            if (!c) continue;
            if ((c & CH_T) && (bits & (PR_T | PR_W))) {
                if (!wn) { dl_cz_sq(cz, DC_TERR, sq, k); return 1; }
                if (!wq) dl_cz_sq(cz, DC_TERR, sq, k);
                if (!dl_w_add(o, sq)) return 1;
                wq = 1; continue;
            }
            if ((c & CH_F) && (bits & PR_W)) { dl_cz_sq(cz, DC_FOREST, sq, k); return 1; }
            if ((c & CH_B) && (bits & PR_B)) { dl_cz_sq(cz, DC_BASE, sq, k); return 1; }
            if ((c & CH_PO) && (bits & PR_P) && exact) {
                if (cz) { for (int q = 0; q < npc; q++) if (pc[q].o == sq || pc[q].n == sq) { dl_cz_pc(cz, DC_PILLSQ, sq, k, &pc[q]); break; } }
                return 1;
            }
        }
        return wq ? 4 : 0;
    }
    if (k != PO_RAY && k != PO_CWM && k != PO_POINT && k != PO_PLAN && k != PO_ALEV) return 0;
    int x0 = 256, y0 = 256, x1 = -1, y1 = -1;
    for (int r = 0; r < o->nrd; r++) {
        uint32_t v = o->rd[r];
        int sq = (int)(v >> 8);
        if (k == PO_PLAN) {
            int x = sq & 255, y = sq >> 8;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
        int c = chg[sq];
        if (!c) continue;
        int bits = (int)(v & 255u);
        if ((c & CH_T) && (bits & (PR_T | PR_W))) {
            if (wn && k == PO_CWM) {
                if (!wq && !pon) dl_cz_sq(cz, DC_TERR, sq, k);
                if (!dl_w_add(o, sq)) return 1;
                wq = 1; continue;
            }
            dl_cz_sq(cz, DC_TERR, sq, k); return 1;
        }
        if ((c & CH_F) && (bits & PR_W)) { dl_cz_sq(cz, DC_FOREST, sq, k); return 1; }
        if ((c & CH_B) && (bits & PR_B)) { dl_cz_sq(cz, DC_BASE, sq, k); return 1; }
        if ((c & CH_PO) && (bits & PR_P)) {
            /* a ray or wedge set keeps what is on its squares (the link
             * pill, ally cover): any pill change on them; rule B lets
             * the other parts take only the in-range test below */
            if (exact || k == PO_RAY || k == PO_CWM) {
                if (cz && !pon && !wq) { for (int q = 0; q < npc; q++) if (pc[q].o == sq || pc[q].n == sq) { dl_cz_pc(cz, DC_PILLSQ, sq, k, &pc[q]); break; } }
                if (narrow && k == PO_CWM) { pon = 1; continue; }
                return 1;
            }
        }
    }
    if ((k == PO_RAY || k == PO_CWM) && o->x >= 0 && o->x <= 255 && o->y >= 0 && o->y <= 255
        && (chg[o->y * 256 + o->x] & CH_PO)) {
        int sq = o->y * 256 + o->x;
        if (cz) { dl_cz(cz, DC_CENTRE, sq, k, -1, -1, 0); for (int q = 0; q < npc; q++) if (pc[q].o == sq || pc[q].n == sq) { dl_cz_pc(cz, DC_CENTRE, sq, k, &pc[q]); break; } }
        return 1;
    }
    if (pon || wq) return (pon ? 2 : 0) | (wq ? 4 : 0);
    if (k == PO_ALEV && o->slot_k >= 0 && o->slot_k < PT2_MAP_SQ && (chg[o->slot_k] & CH_PO)) {
        int sq = o->slot_k;
        if (cz) { dl_cz(cz, DC_SLOTPILL, sq, k, -1, -1, 0); for (int q = 0; q < npc; q++) if (pc[q].o == sq || pc[q].n == sq) { dl_cz_pc(cz, DC_SLOTPILL, sq, k, &pc[q]); break; } }
        return 1;
    }
    if (k == PO_POINT && o->x >= 0) {
        /* narrow: any pill (hostile or ally) within S; else a hostile
         * pill within R1 */
        double Rp = narrow ? S : R1;
        for (int c = 0; c < npc; c++) {
            if (!narrow && !pc[c].fh) continue;
            int sq[2] = { pc[c].o, pc[c].n };
            for (int q = 0; q < 2; q++) {
                if (sq[q] < 0) continue;
                double dx = (sq[q] & 255) - o->x, dy = (sq[q] >> 8) - o->y;
                if (dx * dx + dy * dy <= Rp * Rp) { dl_cz_pc(cz, DC_PILLREACH, sq[q], k, &pc[c]); return 1; }
            }
        }
        /* the margin disks of the point and its builder origin */
        int cx[2] = { o->x, o->ox }, cy[2] = { o->y, o->oy };
        for (int i = 0; i < ncs; i++) {
            if (!(cs[i].c & (CH_T | CH_B))) continue;
            int x = cs[i].sq & 255, y = cs[i].sq >> 8;
            for (int q = 0; q < 2; q++) {
                if (cx[q] < 0) continue;
                double dx = x - cx[q], dy = y - cy[q];
                if (dx * dx + dy * dy <= margin * margin) { dl_cz_sq(cz, DC_MARGIN, cs[i].sq, k); return 1; }
            }
        }
    }
    if (k == PO_PLAN && x1 >= 0) {
        /* the plan's points test the hostile pills in range (by place,
         * not by a square read): a pill change in reach of its box */
        double Rb = narrow ? S : R1;
        for (int c = 0; c < npc; c++) {
            int sq[2] = { pc[c].o, pc[c].n };
            for (int q = 0; q < 2; q++) {
                if (sq[q] < 0) continue;
                int x = sq[q] & 255, y = sq[q] >> 8;
                if (x >= x0 - Rb && x <= x1 + Rb && y >= y0 - Rb && y <= y1 + Rb) { dl_cz_pc(cz, DC_PILLBOX, sq[q], k, &pc[c]); return 1; }
            }
        }
        /* a builder walk can leave its box: a terrain, forest or base
         * change in the box of the plan's reads + margin */
        int mr = (int)ceil(margin);
        for (int i = 0; i < ncs; i++) {
            if (!(cs[i].c & (CH_T | CH_F | CH_B))) continue;
            int x = cs[i].sq & 255, y = cs[i].sq >> 8;
            if (x >= x0 - mr && x <= x1 + mr && y >= y0 - mr && y <= y1 + mr) { dl_cz_sq(cz, DC_BOX, cs[i].sq, k); return 1; }
        }
    }
    return 0;
}

static PF_TLS DlCause *t_dl_cz;   /* doll_sync's causes by part (log only) */
static PF_TLS int t_dl_narrow;    /* PT2_V2_DOLL_PILL_NARROW on (rule B) */
/* PT2_V2_DOLL_POBJ_FREE: free the parts that no store entry needs. Live
 * parts: the context kinds (FILT, POST, ALEV, AWS, CWM), a RAY, POINT or
 * PLAN with its store entry, and each child of a live part. It runs when
 * nobj is 25% (and 4096) more than after the last sweep. Only doll_sync
 * calls it (never in an evaluate: a busy job does not sync). */
static double pcc_sweep(Job *j) {
    PccJob *pj = j->pcc;
    if (!pj || pj->nobj < pj->sweep_n + pj->sweep_n / 4 + 4096) return 0;
    PObj **stk = (PObj **)malloc(sizeof(PObj *) * (size_t)pj->nobj);
    if (!stk) return 0;
    double fb = 0;
    int ns = 0;
    for (int i = 0; i < pj->nobj; i++) pj->objs[i]->gc = 0;
    for (int i = 0; i < pj->nobj; i++) {
        PObj *o = pj->objs[i];
        HMap *m = o->kind == PO_RAY ? &j->rays : (o->kind == PO_POINT ? &j->pts : (o->kind == PO_PLAN ? &j->pls : NULL));
        int live = 1;
        if (m) { HVal *v = hm_find(m, o->ka, o->kb); live = v && v->p; }
        if (live && !o->gc) { o->gc = 1; stk[ns++] = o; }
    }
    while (ns) {
        PObj *o = stk[--ns];
        for (int i = 0; i < o->nch; i++) {
            PObj *c = o->ch[i];
            if (c && !c->gc) { c->gc = 1; stk[ns++] = c; }
        }
    }
    free(stk);
    int n = 0;
    for (int i = 0; i < pj->nobj; i++) {
        PObj *o = pj->objs[i];
        if (o->gc) { pj->objs[n++] = o; continue; }
        dl_hm_del(&pj->om, pt_mix(o->ka + (uint64_t)o->kind * 0x9E3779B97F4A7C15ull), o->kb);
        fb += PO_BYTES(o) + (double)o->caprd * sizeof(uint32_t) + (double)o->capch * sizeof(PObj *);
        free(o->rd); free(o->ch); free(o);
    }
    pj->nobj = n; pj->sweep_n = n;
    if (pj->capobj > 2 * n + 1024) {
        int nc = n + n / 4 + 64;
        void *q = realloc(pj->objs, sizeof(PObj *) * (size_t)nc);
        if (q) { pj->objs = (PObj **)q; pj->capobj = nc; }
    }
    return fb;
}

/* PT2_V2_DOLL_HEAP_TRIM: freed bytes of the doll; after 16 MB the C heap
 * gives its free pages back to the system (Windows _heapmin, glibc
 * malloc_trim) */
static void dl_trim(lua_State *L, double freed) {
    Pt2Ctx *c = get_ctx(L);
    if (!c || !c->dl_heap_trim || !(freed > 0)) return;
    c->dl_trim_acc += freed;
    if (c->dl_trim_acc < 16.0 * 1048576) return;
    c->dl_trim_acc = 0;
    c->dl_trim_n++;
#if defined(_WIN32)
    _heapmin();
#elif defined(__GLIBC__)
    malloc_trim(0);
#endif
}

static int dl_dirty(PObj *o, unsigned char *fl) {
    int i = o->qi;
    if (i < 0) return 0;
    if (fl[i] & DL_DONE) return (fl[i] & DL_DIRTY) != 0;
    if (fl[i] & DL_BUSY) return 0;
    fl[i] |= DL_BUSY;
    int own = (fl[i] & DL_OWN) != 0;
    /* full: a hit that is not pill-only (DL_OWNP is set only when narrow)
     * or wedge-only (DL_OWNW, PT2_V2_DOLL_WEDGE_NARROW) */
    int full = own && !(fl[i] & (DL_OWNP | DL_OWNW));
    int hp = own && (fl[i] & DL_OWNP), hw = own && (fl[i] & DL_OWNW);
    /* narrow: a ring point or plan takes a pill change by its own S test,
     * not from a pill-only child (the wedge set of a pill X near it) */
    int skipp = t_dl_narrow && (o->kind == PO_POINT || o->kind == PO_PLAN);
    for (int c = 0; !full && c < o->nch; c++) {
        PObj *ch = o->ch[c];
        /* the A level runs again each run: only the rays and wedges it read */
        if (o->kind == PO_ALEV && ch->kind != PO_RAY && ch->kind != PO_CWM && ch->kind != PO_AWS) continue;
        if (dl_dirty(ch, fl)) {
            int cf = ch->qi >= 0 ? fl[ch->qi] : 0;
            int d0 = full || hp || hw;
            if (!(cf & (DL_PONLY | DL_WONLY))) full = 1;
            else {
                /* the wedge hits: a standoff point tests its predict query;
                 * the A level keeps them for its slot's filter answers */
                if (cf & DL_WONLY) {
                    if (o->kind == PO_POINT && ch->kind == PO_CWM) { if (dl_w_point(o, ch)) full = 1; }
                    else if (o->kind == PO_ALEV && ch->kind == PO_AWS) hw = 1;
                    else full = 1;
                }
                /* the A level takes a pill-only child as a full hit (as before) */
                if (cf & DL_PONLY) {
                    if (o->kind == PO_ALEV) full = 1;
                    else if (!skipp) hp = 1;
                }
            }
            int d1 = full || hp || hw;
            if (t_dl_cz && ch->qi >= 0 && d1 && (!d0 || full)) { t_dl_cz[i] = t_dl_cz[ch->qi]; t_dl_cz[i].flags |= DF_CHILD; }
        }
    }
    int d = full || hp || hw;
    int ponly = d && !full && hp && o->kind != PO_ALEV;
    int wonly = d && !full && hw;
    fl[i] = (unsigned char)((fl[i] & ~DL_BUSY) | DL_DONE | (d ? DL_DIRTY : 0) | (ponly ? DL_PONLY : 0) | (wonly ? DL_WONLY : 0));
    return d;
}

static void dl_stat(lua_State *L, const char *k, double v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); }

/* gh_pt2_v2.doll_sync(job, pills, bases, reach, margin, forest_transparent,
 * exact, tick, dead_max, S): S (squares, PT2_V2_DOLL_PILL_NARROW; nil or
 * < 0: the wide rule) is the pill shoot radius of rule B. pills { o_mx, o_my, n_mx, n_my, fh, fa, ... } and bases { mx,
 * my, ... } as pc_part_q takes them (reach and margin in squares). Returns
 * a stats table, or a string when the job must be new ("lost", "busy",
 * "nojob", "nomap"). */
static int l_doll_sync(lua_State *L) {
    Job *j = (Job *)luaL_checkudata(L, 1, "gh_pt2_v2_job_mt");
    luaL_checktype(L, 2, LUA_TTABLE);
    luaL_checktype(L, 3, LUA_TTABLE);
    double reach = luaL_checknumber(L, 4), margin = luaL_checknumber(L, 5);
    int ft = lua_toboolean(L, 6), exact = lua_toboolean(L, 7);
    double S = luaL_optnumber(L, 10, -1);
    if (exact) S = -1;
    /* PT2_V2_DOLL_WEDGE_NARROW: 0 off, 1 per slice, 2 per standoff point */
    int wn = (int)luaL_optnumber(L, 11, 0);
    if (exact || wn < 0 || wn > 2) wn = 0;
    if (j->freed || j->busy || j->dlost || !j->doll || !j->dsnap_set || !j->dsnap) {
        lua_pushstring(L, j->dlost ? "lost" : (j->busy ? "busy" : "nojob"));
        return 1;
    }
    const unsigned char *m = pc_world(L);
    if (!m) { lua_pushstring(L, "nomap"); return 1; }
    int64_t t0 = pf_clock();
    double spf0 = j->sp_freed, swf = 0;
    j->drun++;
    int nb = (int)lua_objlen(L, 3), np = (int)lua_objlen(L, 2);
    int same = nb == 0 && np == 0 && memcmp(j->dsnap, m, PT2_MAP_SQ) == 0;
    if (same && j->dacc) for (int k = 0; k < PT2_MAP_SQ; k++) if (j->dacc[k]) { same = 0; break; }
    lua_createtable(L, 0, 32);
    /* the byte counts since the last sync (log) */
    dl_stat(L, "b_store", j->dlb_store); dl_stat(L, "b_rebuilt", j->dlb_rebuilt);
    j->dlb_store = 0; j->dlb_rebuilt = 0;
    if (same) {
        dl_stat(L, "changed", 0);
        dl_stat(L, "bytes", dl_bytes(j));
        dl_stat(L, "us", (double)(pf_clock() - t0) * pf_tick_us());
        DlEv *dle0 = (DlEv *)get_ctx(L)->dle;
        if (dle0) {
            DlRec r;
            memset(&r, 0, sizeof(r));
            r.tick = (uint32_t)luaL_optnumber(L, 8, 0); r.p = (uint8_t)j->dl_p; r.src = (uint8_t)j->dl_src;
            r.lvl = DLV_SYNC; r.run = (uint32_t)j->drun; r.asq = r.xsq = r.osq = r.deg10 = r.csq = 0xFFFF;
            r.us = (float)((double)(pf_clock() - t0) * pf_tick_us()); r.bytes = (uint32_t)(dl_bytes(j) / 1024);
            dle_put(dle0, &r);
        }
        return 1;
    }
    unsigned char *chg = (unsigned char *)calloc(PT2_MAP_SQ, 1);
    int npc_cap = np / 6 + 1;
    PChg *pc = (PChg *)calloc((size_t)npc_cap, sizeof(PChg));
    if (!chg || !pc) { free(chg); free(pc); lua_pop(L, 1); lua_pushstring(L, "lost"); return 1; }
    int nterr = 0, nfor = 0, npc = 0;
    for (int k = 0; k < PT2_MAP_SQ; k++) {
        unsigned a = j->dsnap[k] & 0x0F, b = m[k] & 0x0F;
        if (a == b) continue;
        int fa = (a == 5 || a == 13), fb = (b == 5 || b == 13);
        /* forest as grass (map types 5 to 7, 13 to 15), as pc_part_q does */
        unsigned ga = fa ? a + 2 : a, gb = fb ? b + 2 : b;
        if (ga != gb || (fa != fb && !ft)) { chg[k] |= CH_T; nterr++; }
        else if (fa != fb) { chg[k] |= CH_F; nfor++; }
    }
    int nmid = 0;
    if (j->dacc) {
        for (int k = 0; k < PT2_MAP_SQ; k++) {
            unsigned char c = j->dacc[k];
            if (!c) continue;
            nmid++;
            /* a forest change: terrain if the run did not have forest as see-through */
            if (c & 1) chg[k] |= CH_T;
            if (c & 2) chg[k] |= ft ? CH_F : CH_T;
        }
        memset(j->dacc, 0, PT2_MAP_SQ);
    }
    for (int i = 1; i + 1 <= nb; i += 2) {
        lua_rawgeti(L, 3, i); lua_rawgeti(L, 3, i + 1);
        int x = (int)lua_tonumber(L, -2), y = (int)lua_tonumber(L, -1);
        lua_pop(L, 2);
        if (x >= 0 && x <= 255 && y >= 0 && y <= 255) chg[y * 256 + x] |= CH_B;
    }
    int nh = 0, na = 0;
    for (int i = 1; i + 5 <= np && npc < npc_cap; i += 6) {
        double v[6];
        for (int q = 0; q < 6; q++) { lua_rawgeti(L, 2, i + q); v[q] = lua_tonumber(L, -1); lua_pop(L, 1); }
        PChg *c = &pc[npc++];
        c->o = (v[0] >= 0 && v[0] <= 255 && v[1] >= 0 && v[1] <= 255) ? (int)v[1] * 256 + (int)v[0] : -1;
        c->n = (v[2] >= 0 && v[2] <= 255 && v[3] >= 0 && v[3] <= 255) ? (int)v[3] * 256 + (int)v[2] : -1;
        c->fh = v[4] != 0; c->fa = v[5] != 0;
        nh += c->fh; na += c->fa;
        if (c->o >= 0) { chg[c->o] |= CH_PO; if (c->fa) chg[c->o] |= CH_PA; }
        if (c->n >= 0) { chg[c->n] |= CH_PO; if (c->fa) chg[c->n] |= CH_PA; }
    }
    int ncs = 0;
    for (int k = 0; k < PT2_MAP_SQ; k++) if (chg[k]) ncs++;
    DlSq *cs = (DlSq *)malloc(sizeof(DlSq) * (size_t)(ncs + 1));
    if (!cs) { free(chg); free(pc); lua_pop(L, 1); lua_pushstring(L, "lost"); return 1; }
    ncs = 0;
    for (int k = 0; k < PT2_MAP_SQ; k++) if (chg[k]) { cs[ncs].sq = k; cs[ncs].c = chg[k]; ncs++; }
    double n_ray0 = j->rays.n, n_pt0 = j->pts.n, n_pl0 = j->pls.n, n_flt0 = j->flt.n;
    double d_ray = 0, d_pt = 0, d_pl = 0, d_flt = 0, d_sqm = 0, d_sqf = 0, own_n = 0, slots = 0;
    double own_k[PO_N] = { 0 }, dir_k[PO_N] = { 0 };
    PccJob *pj = j->pcc;
    int ns = pj ? pj->nobj : 0;
    unsigned char *fl = (unsigned char *)calloc((size_t)ns + 1, 1);
    unsigned char *sdirty = (unsigned char *)calloc(PT2_MAP_SQ, 1);
    if (!fl || !sdirty) { free(chg); free(pc); free(cs); free(fl); free(sdirty); lua_pop(L, 1); lua_pushstring(L, "lost"); return 1; }
    /* PT2_V2_DOLL_EVENT_LOG (log only) */
    DlEv *dle = (DlEv *)get_ctx(L)->dle;
    uint32_t dtick = (uint32_t)luaL_optnumber(L, 8, 0);
    DlCause *cz = NULL;
    int *sobj = NULL;
    if (dle) {
        cz = (DlCause *)calloc((size_t)ns + 1, sizeof(DlCause));
        sobj = (int *)malloc(sizeof(int) * PT2_MAP_SQ);
        if (!cz || !sobj) { free(cz); free(sobj); cz = NULL; sobj = NULL; dle = NULL; }
        else for (int k = 0; k < PT2_MAP_SQ; k++) sobj[k] = -1;
        t_dl_om = j->dsnap; t_dl_nm = m;
        if (dle) {
            DlRec r;
            for (int i = 0; i < ncs; i++) {
                memset(&r, 0, sizeof(r));
                r.tick = dtick; r.p = (uint8_t)j->dl_p; r.src = (uint8_t)j->dl_src; r.lvl = DLV_CHG; r.run = (uint32_t)j->drun;
                r.asq = r.xsq = r.osq = r.deg10 = 0xFFFF; r.csq = (uint16_t)cs[i].sq; r.field = (uint8_t)cs[i].c;
                r.ov = (float)(j->dsnap[cs[i].sq] & 0x0F); r.nv = (float)(m[cs[i].sq] & 0x0F);
                dle_put(dle, &r);
            }
            for (int i = 0; i < npc; i++) {
                memset(&r, 0, sizeof(r));
                r.tick = dtick; r.p = (uint8_t)j->dl_p; r.src = (uint8_t)j->dl_src; r.lvl = DLV_PILL; r.run = (uint32_t)j->drun;
                r.asq = r.xsq = r.osq = r.deg10 = r.csq = 0xFFFF;
                r.ov = (float)pc[i].o; r.nv = (float)pc[i].n; r.field = (uint8_t)((pc[i].fh ? 1 : 0) | (pc[i].fa ? 2 : 0));
                dle_put(dle, &r);
            }
        }
    }
    t_dl_cz = cz;
    t_dl_narrow = S >= 0;
    t_dl_wn = wn; t_dl_wns = ns; t_dl_ws1 = j->dl_s1set ? j->dl_s1min : -1e9;
    t_dl_wclk = 0; t_dl_wtests = 0; t_dl_wpkeep = 0;
    /* the slots whose A level is dirty by its aim wedge set only
     * (sdirty 2): the record of each such set */
    int *swl = NULL, nswl = 0, capswl = 0;
    double wn_slots = 0, wn_fkeep = 0;
    if (ncs > 0 && ns > 0) {
        double R1 = reach + margin;
        for (int i = 0; i < ns; i++) pj->objs[i]->qi = i;
        for (int i = 0; i < ns; i++) {
            PObj *o = pj->objs[i];
            int ow = dl_own(o, chg, cs, ncs, pc, npc, R1, margin, exact, S, cz ? &cz[i] : NULL);
            if (ow) {
                fl[i] |= DL_OWN | (ow == 1 ? 0 : ((ow & 2 ? DL_OWNP : 0) | (ow & 4 ? DL_OWNW : 0)));
                own_n++; own_k[o->kind]++;
            }
        }
        for (int i = 0; i < ns; i++) {
            PObj *o = pj->objs[i];
            if (o->kind != PO_ALEV || !dl_dirty(o, fl) || o->slot_k < 0 || o->slot_k >= PT2_MAP_SQ) continue;
            int sk = o->slot_k;
            if (!(fl[i] & DL_WONLY)) {
                if (sdirty[sk] != 1) {
                    if (!sdirty[sk]) slots++;
                    else wn_slots--;
                    sdirty[sk] = 1;
                    if (sobj) sobj[sk] = i;
                }
                continue;
            }
            if (sdirty[sk] == 1) continue;
            if (!sdirty[sk]) { sdirty[sk] = 2; slots++; wn_slots++; if (sobj) sobj[sk] = i; }
            /* the aim wedge sets of this A level with wedge hits */
            for (int c = 0; c < o->nch; c++) {
                PObj *ch = o->ch[c];
                if (ch->kind != PO_AWS || ch->qi < 0 || !(fl[ch->qi] & DL_WONLY)) continue;
                int ri = t_dl_wri ? t_dl_wri[ch->qi] - 1 : -1;
                if (ri < 0 || !pcc_grow((void **)&swl, &capswl, nswl + 2, sizeof(int))) {
                    /* no record: the slot drops whole */
                    sdirty[sk] = 1; wn_slots--;
                    break;
                }
                swl[nswl++] = sk; swl[nswl++] = ri;
            }
        }
        if (dle) {
            /* D4: each A level (ring), dirty or clean */
            for (int i = 0; i < ns; i++) {
                PObj *o = pj->objs[i];
                if (o->kind != PO_ALEV) continue;
                DlRec r;
                memset(&r, 0, sizeof(r));
                r.tick = dtick; r.p = (uint8_t)j->dl_p; r.src = (uint8_t)j->dl_src; r.lvl = DLV_RING; r.run = (uint32_t)j->drun;
                r.asq = (uint16_t)(o->slot_k >= 0 && o->slot_k < PT2_MAP_SQ ? o->slot_k : 0xFFFF);
                r.xsq = r.osq = r.deg10 = 0xFFFF; r.csq = 0xFFFF;
                if (fl[i] & DL_DIRTY) {
                    r.res = DLR_DROP; r.code = cz[i].code; r.flags = cz[i].flags; r.csq = cz[i].csq;
                    r.ckind = cz[i].ckind; r.ov = cz[i].ov; r.nv = cz[i].nv; r.field = cz[i].field;
                } else r.res = DLR_HIT;
                dle_put(dle, &r);
            }
        }
        for (int i = 0; i < ns; i++) {
            PObj *o = pj->objs[i];
            int k = o->kind;
            if (k != PO_RAY && k != PO_POINT && k != PO_PLAN) continue;
            int d = dl_dirty(o, fl);
            int vslot = 0;
            /* a slot dirty by aim wedges only (2) keeps its points and plans:
             * they do not read the aim wedges (only cant does) */
            if (!d && k != PO_RAY && o->slot_k >= 0 && o->slot_k < PT2_MAP_SQ && sdirty[o->slot_k] == 1) { d = 1; vslot = 1; }
            if (!d) continue;
            dir_k[k]++;
            double del;
            if (k == PO_RAY) d_ray += (del = dl_hm_del(&j->rays, o->ka, o->kb));
            else if (k == PO_POINT) { dlb_drop(j, &j->pts, PO_POINT, o->ka, o->kb); d_pt += (del = dl_hm_del(&j->pts, o->ka, o->kb)); }
            else { dlb_drop(j, &j->pls, PO_PLAN, o->ka, o->kb); d_pl += (del = dl_hm_del(&j->pls, o->ka, o->kb)); }
            if (del > 0) dm_drop(L, j, k == PO_RAY ? DMK_RAY : (k == PO_POINT ? DMK_PT : DMK_PL), o->ka, o->kb);
            if (dle && del > 0) {
                int lvl = k == PO_RAY ? DLV_RAY : (k == PO_POINT ? DLV_PT : DLV_PL);
                uint64_t key = dle_rk(dle, j->dl_src, lvl, o->ka, o->kb);
                DlSeen *s = key ? dle_seen(dle, j->dl_src, lvl, key, 0) : NULL;
                if (s) {
                    DlCause z = cz[i];
                    if (vslot) {
                        int si = sobj[o->slot_k];
                        z = si >= 0 ? cz[si] : z;
                        z.flags |= DF_SLOT;
                    }
                    s->st = DS_DROP; s->code = z.code; s->flags = z.flags; s->field = z.field; s->csq = z.csq;
                    s->ckind = z.ckind; s->ov = z.ov; s->nv = z.nv; s->tick = dtick;
                }
            }
        }
        for (int i = 0; i < ns; i++) pj->objs[i]->qi = -1;
    }
    t_dl_cz = NULL;
    t_dl_narrow = 0;
    /* PT2_V2_DOLL: a slot arena with no stored point or plan left goes */
    /* PT2_V2_DOLL_SLOT_DEAD_MAX (dead_max > 0): a slot arena whose dropped
     * bytes are more than dead_max x its stored bytes goes with all its
     * points and plans (they are made again when asked) */
    double dead_max = luaL_optnumber(L, 9, 0);
    if (j->spar && (d_pt > 0 || d_pl > 0 || dead_max > 0 || dle)) {
        j->sp_dead = 0; j->sp_live = 0;
        int live[PCC_MAXSLOT];
        double lb[PCC_MAXSLOT], drop[PCC_MAXSLOT];
        memset(live, 0, sizeof(live));
        memset(lb, 0, sizeof(lb));
        memset(drop, 0, sizeof(drop));
        for (int i = 0; i < j->pts.cap; i++)
            if (j->pts.u[i] && j->pts.v[i].p) {
                const PEnt *pe = (const PEnt *)j->pts.v[i].p;
                int s = pe->si; if (s >= 0 && s < PCC_MAXSLOT) { live[s]++; lb[s] += pe->nb; }
            }
        for (int i = 0; i < j->pls.cap; i++)
            if (j->pls.u[i] && j->pls.v[i].p) {
                const PPlan *pp = (const PPlan *)j->pls.v[i].p;
                int s = pp->si; if (s >= 0 && s < PCC_MAXSLOT) { live[s]++; lb[s] += pp->nb; }
            }
        int ndrop = 0;
        for (int s = 0; s < PCC_MAXSLOT; s++) {
            if (!j->spar[s].head) continue;
            double dead = j->spar[s].ntot - lb[s];
            if (live[s] && dead_max > 0 && dead > dead_max * lb[s]) { drop[s] = 1; ndrop++; live[s] = 0; }
            else { j->sp_live += lb[s]; j->sp_dead += dead > 0 ? dead : 0; }
        }
        if (ndrop) {
            for (int i = 0; i < j->pts.cap; i++)
                if (j->pts.u[i] && j->pts.v[i].p) {
                    int s = ((PEnt *)j->pts.v[i].p)->si;
                    if (s >= 0 && s < PCC_MAXSLOT && drop[s]) { dlb_drop(j, &j->pts, PO_POINT, j->pts.k1[i], j->pts.k2[i]); dm_drop(L, j, DMK_PT, j->pts.k1[i], j->pts.k2[i]); j->pts.v[i].p = NULL; d_pt += dl_hm_del(&j->pts, j->pts.k1[i], j->pts.k2[i]); i--; }
                }
            for (int i = 0; i < j->pls.cap; i++)
                if (j->pls.u[i] && j->pls.v[i].p) {
                    int s = ((PPlan *)j->pls.v[i].p)->si;
                    if (s >= 0 && s < PCC_MAXSLOT && drop[s]) { dlb_drop(j, &j->pls, PO_PLAN, j->pls.k1[i], j->pls.k2[i]); dm_drop(L, j, DMK_PL, j->pls.k1[i], j->pls.k2[i]); j->pls.v[i].p = NULL; d_pl += dl_hm_del(&j->pls, j->pls.k1[i], j->pls.k2[i]); i--; }
                }
            j->sp_dropn += ndrop;
        }
        for (int s = 0; s < PCC_MAXSLOT; s++)
            if (!live[s] && j->spar[s].head) { j->sp_freed += ar_bytes(&j->spar[s]); ar_free(&j->spar[s]); }
    }
    /* the filter answers: their ring square changed, or their slot, or a
     * pill changed in reach of the ring square (the cant test reads the
     * wedges of each hostile pill in range). PT2_V2_DOLL_PILL_NARROW:
     * a pill change within S of the ring square (the cant test's pills in
     * range, and the wedges of a pill X that a pill near the ring square
     * shades) */
    if (j->flt.n > 0) {
        int cap = j->flt.cap, nd = 0;
        double R1f = S >= 0 ? S : reach + margin;
        uint64_t *dk = (uint64_t *)malloc(sizeof(uint64_t) * 2 * (size_t)(j->flt.n + 1));
        if (dk) {
            for (int i = 0; i < cap; i++) {
                if (!j->flt.u[i]) continue;
                int64_t v = j->flt.v[i].i;
                int sq = (int)((v >> 8) & 0xFFFF), sk = (int)((v >> 24) & 0xFFFF);
                int drop = (sq != 0xFFFF && chg[sq]) || sdirty[sk] == 1;
                /* PT2_V2_DOLL_WEDGE_NARROW: a slot dirty by aim wedges only
                 * drops the answers whose cant test B's wedges can meet */
                if (!drop && sdirty[sk] == 2 && sq != 0xFFFF) {
                    for (int q = 0; !drop && q + 1 < nswl; q += 2)
                        if (swl[q] == sk && dl_w_flt(&t_dl_wr[swl[q + 1]], sq, v)) drop = 1;
                    if (!drop && (v & 6) == 6) wn_fkeep += 1;
                }
                DlCause fz;
                memset(&fz, 0, sizeof(fz));
                if (dle && drop) {
                    if (sq != 0xFFFF && chg[sq]) { dl_cz_sq(&fz, DC_FRING, sq, PO_FILT); fz.field = chg[sq]; }
                    else if (sobj && sobj[sk] >= 0) { fz = cz[sobj[sk]]; fz.flags |= DF_SLOT; }
                    else dl_cz(&fz, DC_FSLOT, sk, PO_FILT, -1, -1, 0);
                }
                for (int c = 0; !drop && sq != 0xFFFF && c < npc; c++) {
                    int ps[2] = { pc[c].o, pc[c].n };
                    for (int q = 0; q < 2; q++) {
                        if (ps[q] < 0) continue;
                        double dx = (ps[q] & 255) - (sq & 255), dy = (ps[q] >> 8) - (sq >> 8);
                        if (dx * dx + dy * dy <= R1f * R1f) { drop = 1; if (dle) dl_cz_pc(&fz, DC_FREACH, ps[q], PO_FILT, &pc[c]); break; }
                    }
                }
                if (drop) {
                    dk[2 * nd] = j->flt.k1[i]; dk[2 * nd + 1] = j->flt.k2[i]; nd++;
                    if (dle) {
                        uint64_t key = dle_rk(dle, j->dl_src, DLV_FLT, j->flt.k1[i], j->flt.k2[i]);
                        DlSeen *s = key ? dle_seen(dle, j->dl_src, DLV_FLT, key, 0) : NULL;
                        if (s) {
                            s->st = DS_DROP; s->code = fz.code; s->flags = fz.flags; s->field = fz.field; s->csq = fz.csq;
                            s->ckind = fz.ckind; s->ov = fz.ov; s->nv = fz.nv; s->tick = dtick;
                        }
                    }
                }
            }
            if (nd) j->flt_gen++;
            for (int i = 0; i < nd; i++) { d_flt += dl_hm_del(&j->flt, dk[2 * i], dk[2 * i + 1]); dm_drop(L, j, DMK_FLT, dk[2 * i], dk[2 * i + 1]); }
            free(dk);
        } else j->dlost = 1;
    }
    /* the square reads and facts of each changed square */
    for (int i = 0; i < ncs; i++) {
        d_sqm += dl_hm_del(&j->sqm, dbits((double)cs[i].sq), 0);
        d_sqf += dl_hm_del(&j->sqf, (uint64_t)(int64_t)cs[i].sq, 0);
    }
    /* PT2_V2_DOLL_POBJ_FREE: the parts no store entry needs (before the
     * map fit, so om can get smaller) */
    if (get_ctx(L)->dl_pobj_free) swf = pcc_sweep(j);
    /* PT2_V2_DOLL_HM_FIT: the job's maps after the drops */
    if (get_ctx(L)->dl_hm_fit) {
        hm_fit(L, &j->rays); hm_fit(L, &j->sqm); hm_fit(L, &j->sqf);
        hm_fit(L, &j->pts); hm_fit(L, &j->pls); hm_fit(L, &j->flt);
        if (j->pcc) hm_fit(L, &j->pcc->om);
    }
    memcpy(j->dsnap, m, PT2_MAP_SQ);
    dl_stat(L, "changed", 1);
    dl_stat(L, "nterr", nterr); dl_stat(L, "nfor", nfor); dl_stat(L, "nbase", nb / 2);
    dl_stat(L, "nhost", nh); dl_stat(L, "nally", na); dl_stat(L, "nsq", ncs); dl_stat(L, "nmid", nmid);
    dl_stat(L, "nobj", ns); dl_stat(L, "own", own_n);
    dl_stat(L, "own_ray", own_k[PO_RAY]); dl_stat(L, "own_cwm", own_k[PO_CWM]); dl_stat(L, "own_point", own_k[PO_POINT]);
    dl_stat(L, "own_plan", own_k[PO_PLAN]); dl_stat(L, "own_alev", own_k[PO_ALEV]);
    dl_stat(L, "dir_ray", dir_k[PO_RAY]); dl_stat(L, "dir_point", dir_k[PO_POINT]); dl_stat(L, "dir_plan", dir_k[PO_PLAN]);
    dl_stat(L, "slots", slots);
    dl_stat(L, "n_ray", n_ray0); dl_stat(L, "n_pt", n_pt0); dl_stat(L, "n_pl", n_pl0); dl_stat(L, "n_flt", n_flt0);
    dl_stat(L, "d_ray", d_ray); dl_stat(L, "d_pt", d_pt); dl_stat(L, "d_pl", d_pl); dl_stat(L, "d_flt", d_flt);
    dl_stat(L, "d_sqm", d_sqm); dl_stat(L, "d_sqf", d_sqf);
    dl_stat(L, "b_drop", j->dlb_drop); j->dlb_drop = 0;
    dl_stat(L, "wn_us", (double)t_dl_wclk * pf_tick_us()); dl_stat(L, "wn_tests", t_dl_wtests);
    dl_stat(L, "wn_keep", t_dl_wpkeep); dl_stat(L, "wn_fkeep", wn_fkeep); dl_stat(L, "wn_slots", wn_slots);
    free(swl);
    dl_w_free(); t_dl_wn = 0; t_dl_wns = 0;
    dl_stat(L, "bytes", dl_bytes(j));
    /* the parts of bytes: rays (ar), points and plans (par), part marks */
    dl_stat(L, "b_ar", ar_bytes(&j->ar)); dl_stat(L, "b_par", dl_par_bytes(j)); dl_stat(L, "b_pcc", dl_pcc_bytes(j));
    dl_stat(L, "b_live", j->sp_live); dl_stat(L, "b_dead", j->sp_dead); dl_stat(L, "sp_dropn", j->sp_dropn);
    dl_stat(L, "n_obj", pj ? pj->nobj : 0);
    free(chg); free(pc); free(cs); free(fl); free(sdirty);
    dl_trim(L, j->sp_freed - spf0 + swf);
    dl_stat(L, "trim_n", get_ctx(L)->dl_trim_n);
    double us_ = (double)(pf_clock() - t0) * pf_tick_us();
    if (dle) {
        DlRec r;
        memset(&r, 0, sizeof(r));
        r.tick = dtick; r.p = (uint8_t)j->dl_p; r.src = (uint8_t)j->dl_src; r.lvl = DLV_SYNC; r.run = (uint32_t)j->drun;
        r.asq = r.xsq = r.osq = r.deg10 = r.csq = 0xFFFF; r.field = 1; r.us = (float)us_;
        r.ov = (float)ncs; r.nv = (float)own_n; r.bytes = (uint32_t)(dl_bytes(j) / 1024);
        /* the slot arenas: stored and dropped MB */
        r.csq = (uint16_t)fmin(65534, floor(j->sp_live / 1048576 + 0.5));
        r.ckind = (uint16_t)fmin(65534, floor(j->sp_dead / 1048576 + 0.5));
        dle_put(dle, &r);
    }
    free(cz); free(sobj);
    t_dl_om = t_dl_nm = NULL;
    dl_stat(L, "us", us_);
    return 1;
}

static const luaL_Reg gh_pt2_v2_lib[] = {
    { "area_sig", l_area_sig },
    { "ta_post", l_ta_post },
    { "ta_read", l_ta_read },
    { "pc_watch_new", l_pc_watch_new },
    { "pc_snap", l_pc_snap },
    { "pc_wsig", l_pc_wsig },
    { "pc_wq", l_pc_wq },
    { "pc_wdiff", l_pc_wdiff },
    { "pc_watch", l_pc_watch },
    { "pc_part_make", l_pc_part_make },
    { "pc_part_q", l_pc_part_q },
    { "pc_free", l_pc_free },
    { "doll_sync", l_doll_sync },
    { "dl_mem_on", l_dl_mem_on },
    { "doll_opts", l_doll_opts },
    { "dl_mem_end", l_dl_mem_end },
    { "dl_mem", l_dl_mem },
    { "dl_ev_open", l_dl_ev_open },
    { "dl_ev_reset", l_dl_ev_reset },
    { "dl_ev_stats", l_dl_ev_stats },
    { "dl_ev_flush", l_dl_ev_flush },
    { "dl_viz", l_dl_viz },
    { "dl_viz_take", l_dl_viz_take },
    { "begin", l_begin },
    { "step", l_step },
    { "team_now", l_team_now },
    { "team_claim", l_team_claim },
    { "team_claim_done", l_team_claim_done },
    { "team_stat", l_team_stat },
    { "wu_mark", l_wu_mark },
    { "wu_since", l_wu_since },
    { "evaluate", l_evaluate },
    { "slices", l_slices },
    { "prof", l_prof },
    { "prof_take", l_prof_take },
    { "prof_cut", l_prof_cut },
    { NULL, NULL }
};

void naPt2V2Register(lua_State *L) {
    Pt2Ctx *c = (Pt2Ctx *)lua_newuserdata(L, sizeof(Pt2Ctx));
    memset(c, 0, sizeof(*c));
    if (luaL_newmetatable(L, "gh_pt2_v2_ctx_mt")) {
        lua_pushcfunction(L, ctx_gc);
        lua_setfield(L, -2, "__gc");
    }
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, "gh_pt2_v2_ctx");
    luaL_newlib(L, gh_pt2_v2_lib);
    lua_setglobal(L, "gh_pt2_v2");
}
