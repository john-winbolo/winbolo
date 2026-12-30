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
 *Name:          Bot Manager
 *Filename:      bot_manager.c
 *Author:        John Morrison
 *Purpose:
 *  Manages AI bot players. Each bot has its own ClientSim
 *  connected via a passive transport_local, with a
 *  LuaBrainInstance driving it. Replaces server_brains.c.
 *********************************************************/

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>

#include <SDL3/SDL.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include "global.h"
#include "pool_render_host.h"  /* poolRenderDupBrainString */
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "tank.h"
#include "players.h"
#include "messages.h"      /* messageInboxPushLine for botManagerDeliverInternalMessage */
#include "util.h"
#include "allience.h"
#include "mines.h"
#include "explosions.h"     /* botDropDisplayExplosions */
#include "tankexp.h"
#include "client_sim.h"
#include "client_net.h"
#include "client_sim_internal.h"
#include "client_sim_control.h"
#include "control_event.h"
#include "transport.h"
#include "client_snapshot.h"
#include "client_net.h"
#include "screenbrainmap.h"
#include "input_packet.h"
#include "bot_manager.h"
#include "brain_gc.h"
#include "bot_worker_pool.h"
#include "brain_list.h"    /* brainListLoadModesForPath — the mode/level keys */
#include "brain_worldsim.h"
#include "braincore.h"  /* brainCoreCallScenarioHint — the hint's stack work */
#include <lua.h>
#include <lauxlib.h>   /* luaL_loadstring for botManagerExecLua */
#include "../common/wb_log.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "brain_record.h"
#include "../gui/sdl3/luabrainshandler.h"

#include "brain_units.h"
#if defined(_WIN32)
/* The model clock study's thread CPU read, declared here to keep
 * windows.h out of this file. */
__declspec(dllimport) int __stdcall QueryThreadCycleTime(void *thread, unsigned long long *cycles);
__declspec(dllimport) void * __stdcall GetCurrentThread(void);
#endif
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

/* ---- Model clock study (log only; WINBOLO_MODELCLOCK_LOG=<file>) ----
 * See brain_units.h. Per think: wall ms, thread CPU ms, Lua hook fires,
 * Lua heap KB delta and the C unit counts. Written by the producer after
 * the brain phase, so the workers only fill per-bot slots. */
int g_brainUnitsOn = 0;
BU_TLS uint32_t g_brainUnits[BU_N];
static BU_TLS uint32_t t_buHookFires;
typedef struct {
    int      valid;
    double   wallMs;
    uint64_t cpu;        /* thread cycles (Windows) or ns (POSIX) */
    uint32_t hook;
    int      gcKb;
    int      dead;       /* the tank was dead this think */
    uint64_t modelNs;    /* this think's model ns (the chosen profile; strong, speed 1.0, when off) */
    uint32_t u[BU_N];
} BotModelClockRec;
static BotModelClockRec s_mc[MAX_TANKS];
static int    s_mcProbed[MAX_TANKS];
static FILE  *s_mcLog = NULL;
static int    s_mcInit = 0;
/* WINBOLO_MODELCLOCK_NOHOOK=1 (with the log on): skip the budget count
 * hook, to measure what the hook costs a think. Test runs only: with no
 * hook the budget kill cannot fire (use -brain-no-budget-kill). */
static int    s_mcNoHook = 0;
static double s_mcCpuPerMs = 1.0;   /* cycles per ms (Windows), ns per ms else */

/* ---- Model clock (-brain-model-clock <profile>; measurement runs only) ----
 * The brain's clocks read model time: per think, (the cost table's fixed
 * cost, or its dead cost for a dead tank, + sum of unit cost x the C work
 * counts so far) x the profile's speed. Integer picoseconds and ns only,
 * so the same seeded game gives the same model times on any PC and any
 * -threads. A think starts at max(tick x 20 ms, the bot's last think end)
 * on the model clock; outside a think (brain.open, producer calls) the
 * brain reads the tick's model time. */
#include "brain_cost_table.h"
int g_modelClockOn = 0;
static const BctProfile *s_mcProfile = &kBctProfiles[0];  /* strong (speed 1.0): the log's model column when off */
static BU_TLS int      t_mcInThink;
static BU_TLS int      t_mcDead;
static BU_TLS uint64_t t_mcBaseNs;
static uint64_t        s_mcIdleNs;     /* producer-written before dispatch */
static double          s_mcTargetMs;   /* model brain.targetMs this tick */
/* -brain-model-kill on|off: the budget kill on model time. -1 = not set
 * (on with the model clock), 0 = off, 1 = on. s_mcKillNs is this tick's
 * model kill limit (the model target in ns), 0 when the model kill is off;
 * producer-written before dispatch, like s_mcTargetMs. */
static int             s_mcKillMode = -1;
static uint64_t        s_mcKillNs;
/* Per runner, during a think with a model kill limit: the think's unit
 * model ps so far (the unit costs of botMcModelNs's sum, kept as the units
 * come in; the kill adds botMcFixedSoFarPs) and the brain to stop. */
BU_TLS int              g_buKillArmed;
static BU_TLS uint64_t  t_mcAccPs;
static BU_TLS lua_State *t_mcKillL;
static void brainBudgetHook(lua_State *L, lua_Debug *ar);

static uint64_t botMcModelNs(const uint32_t *u, int dead) {
    uint64_t ps = dead ? kBctDeadPs : kBctFixedPs;
    for (int k = 0; k < BU_N; k++) {
        if (kBctUnitPs[k] != 0) ps += kBctUnitPs[k] * (uint64_t)u[k];
    }
    /* ps x speedMilli / 1000 = host ps; / 1000 = ns */
    return ps * (uint64_t)s_mcProfile->speedMilli / 1000000ull;
}

double brainClockUs(void) {
    if (!g_modelClockOn) {
        Uint64 now  = SDL_GetPerformanceCounter();
        Uint64 freq = SDL_GetPerformanceFrequency();
        return (double)now / (double)freq * 1000000.0;
    }
    if (t_mcInThink) {
        return (double)(t_mcBaseNs + botMcModelNs(g_brainUnits, t_mcDead)) / 1000.0;
    }
    return (double)s_mcIdleNs / 1000.0;
}

int botManagerSetModelClock(const char *profile) {
    for (int k = 0; k < BCT_N_PROFILES; k++) {
        if (profile != NULL && strcmp(profile, kBctProfiles[k].name) == 0) {
            s_mcProfile = &kBctProfiles[k];
            g_modelClockOn = 1;
            g_brainUnitsOn = 1;
            return 1;
        }
    }
    return 0;
}

const char *botManagerModelClockProfiles(void) {
    static char buf[256];
    buf[0] = '\0';
    for (int k = 0; k < BCT_N_PROFILES; k++) {
        if (k) strncat(buf, ", ", sizeof(buf) - strlen(buf) - 1);
        strncat(buf, kBctProfiles[k].name, sizeof(buf) - strlen(buf) - 1);
        if (!kBctProfiles[k].measured) strncat(buf, " (not measured)", sizeof(buf) - strlen(buf) - 1);
    }
    return buf;
}

int botManagerGetModelClockOn(void) { return g_modelClockOn; }

int botManagerSetModelKill(const char *spec) {
    if (spec == NULL) return 0;
    if (strcmp(spec, "on") == 0)  { s_mcKillMode = 1; return 1; }
    if (strcmp(spec, "off") == 0) { s_mcKillMode = 0; return 1; }
    return 0;
}

int botManagerGetModelKillOn(void) {
    return g_modelClockOn && s_mcKillMode != 0;
}

uint64_t botManagerModelKillLimitNs(double targetMs) {
    if (!(targetMs > 0.0)) return 0;
    return (uint64_t)(targetMs * 1000000.0 + 0.5);
}

int botManagerModelKillDue(uint64_t elapsedNs, uint64_t limitNs) {
    return limitNs != 0 && elapsedNs >= limitNs;
}

/* The model ns of a ps sum (botMcModelNs's last step). */
static uint64_t botMcPsToNs(uint64_t ps) {
    return ps * (uint64_t)s_mcProfile->speedMilli / 1000000ull;
}

/* The model kill's share of the fixed (or dead) think cost so far. The
 * fixed cost is the fit's intercept: the think's plain Lua work, which the
 * C work counts do not see. On a real host that time passes over the whole
 * think, so the real kill (wall elapsed against the target) lands after
 * the think has done part of it. Charged up front, it made the model kill
 * land earlier than that, by up to the fixed cost x speed (3.09 ms on
 * weak); with a target at or below it, every think died on its first
 * instruction and no bot acted. So the kill charges it as the think runs:
 * in proportion to the Lua instructions so far (the budget hook's fires,
 * 1000 instructions each, the JIT off), full at the instruction count of a
 * typical think. The counts are the median of the thinks the model kill
 * did not stop in a weak DH-Oil Rig 2v2 game (seed 20261130, lua seed 42,
 * 2026-11-30): alive 187 (p10 82, p90 227), dead about 13. Instruction
 * counts only, so the kill place is the same in every run. The model ms
 * the brain reads (brainClockUs, brain.lastThinkMs) still has the whole
 * fixed cost: only the kill decision changes. */
#define BOT_MC_SPREAD_FIRES_ALIVE 187u
#define BOT_MC_SPREAD_FIRES_DEAD  13u
uint64_t botManagerModelFixedSoFarPs(uint32_t hookFires, int dead) {
    uint64_t full = dead ? kBctDeadPs : kBctFixedPs;
    uint64_t k = dead ? BOT_MC_SPREAD_FIRES_DEAD : BOT_MC_SPREAD_FIRES_ALIVE;
    uint64_t f = hookFires;
    return (f >= k) ? full : full * f / k;
}
static uint64_t botMcFixedSoFarPs(void) {
    return botManagerModelFixedSoFarPs(t_buHookFires, t_mcDead);
}

/* The think's model ns for the kill: the units so far plus the fixed share
 * above (botMcModelNs with botMcFixedSoFarPs in place of the fixed cost;
 * the same table and the same rounding as botMcUnitsStep's running sum). */
static uint64_t botMcKillNs(const uint32_t *u) {
    uint64_t ps = botMcFixedSoFarPs();
    for (int k = 0; k < BU_N; k++) {
        if (kBctUnitPs[k] != 0) ps += kBctUnitPs[k] * (uint64_t)u[k];
    }
    return botMcPsToNs(ps);
}

/* The think has reached its model limit: disarm and make the budget hook
 * fire on the next Lua instruction. The hook then sees the same sum
 * (botMcModelNs) at or past the limit and raises tick_budget_exceeded.
 * lua_sethook only sets the hook fields, so this is safe from inside a C
 * binding. */
static void botMcKillReached(void) {
    g_buKillArmed = 0;
    if (t_mcKillL != NULL) lua_sethook(t_mcKillL, brainBudgetHook, LUA_MASKCOUNT, 1);
}

/* The model kill raises only at a safe point: no C binding of the brain
 * is part way through its work below the Lua code that runs now. A brain
 * C module (gh_pt2_v2.c and others) can call Lua callbacks from inside a
 * binding. An error raised in such a callback longjmps through the C code
 * and can leave its state half made (a cache entry with a NULL value, for
 * example), which crashes the next think. So while a C function other
 * than the safe built-ins (pcall, xpcall, coroutine.resume) is on the
 * stack above the bottom frame, the
 * hook waits. The count-1 hook stays on, so the kill raises on the first
 * Lua instruction after that C function returns. That point depends only
 * on the instruction flow, so it is the same in every run. The safe list
 * is read once per runner thread (no allocation, so no GC effect).
 *
 * The safe list is for PUC Lua only. Under LuaJIT pcall, xpcall and
 * coroutine.resume are assembler fast functions: lua_tocfunction gives NULL
 * for them (lj_api.c), so the list stays empty, and botMcInBrainC skips
 * them by its f == NULL test (as it does every fast function). The result
 * is the same on both. */
static BU_TLS lua_CFunction t_mcSafeCf[4];
static BU_TLS int           t_mcSafeN = -1;

static void botMcSafeInit(lua_State *L) {
    int top = lua_gettop(L);
    t_mcSafeN = 0;
    lua_getglobal(L, "pcall");
    lua_getglobal(L, "xpcall");
    lua_getglobal(L, "coroutine");
    if (lua_istable(L, -1)) lua_getfield(L, -1, "resume");
    for (int i = top + 1; i <= lua_gettop(L) && t_mcSafeN < 4; i++) {
        lua_CFunction f = lua_tocfunction(L, i);
        if (f != NULL) t_mcSafeCf[t_mcSafeN++] = f;
    }
    lua_settop(L, top);
}

static int botMcInBrainC(lua_State *L) {
    lua_Debug d;
    for (int lv = 1; lua_getstack(L, lv, &d); lv++) {
        lua_Debug below;
        if (!lua_getstack(L, lv + 1, &below)) break;   /* the bottom frame */
        if (!lua_getinfo(L, "f", &d)) continue;
        lua_CFunction f = lua_tocfunction(L, -1);
        lua_pop(L, 1);
        if (f == NULL) continue;
        int safe = 0;
        for (int i = 0; i < t_mcSafeN; i++) {
            if (t_mcSafeCf[i] == f) { safe = 1; break; }
        }
        if (!safe) return 1;
    }
    return 0;
}

void botMcUnitsStep(int unit, uint32_t n) {
    if (unit < 0 || unit >= BU_N) return;
    t_mcAccPs += kBctUnitPs[unit] * (uint64_t)n;
    if (botManagerModelKillDue(botMcPsToNs(t_mcAccPs + botMcFixedSoFarPs()), s_mcKillNs)) botMcKillReached();
}

static uint64_t botMcThreadCpu(void) {
#if defined(_WIN32)
    unsigned long long c = 0;
    QueryThreadCycleTime(GetCurrentThread(), &c);
    return (uint64_t)c;
#else
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

static void botMcInit(void) {
    if (s_mcInit) return;
    s_mcInit = 1;
    const char *path = getenv("WINBOLO_MODELCLOCK_LOG");
    if ((path == NULL || path[0] == '\0') && g_modelClockOn) path = "modelclock.log";
    if (path == NULL || path[0] == '\0') return;
    s_mcLog = fopen(path, "w");
    if (s_mcLog == NULL) return;
#if defined(_WIN32)
    /* QueryThreadCycleTime counts TSC ticks: find the TSC rate against
     * the performance counter over about 100 ms. */
    {
        Uint64 q0 = SDL_GetPerformanceCounter();
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
        uint64_t c0 = __rdtsc();
        SDL_Delay(100);
        uint64_t c1 = __rdtsc();
#else
        uint64_t c0 = 0, c1 = 0;
        SDL_Delay(100);
#endif
        Uint64 q1 = SDL_GetPerformanceCounter();
        double ms = (double)(q1 - q0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        if (ms > 0 && c1 > c0) s_mcCpuPerMs = (double)(c1 - c0) / ms;
    }
#else
    s_mcCpuPerMs = 1e6;
#endif
    fprintf(s_mcLog, "# modelclock v2 cpu_per_ms=%.1f units=%d (u: idx:count, 0..95 pt2 P_*, 96 pf_pop, 97 dij_pop, 98 pt2 begin, 99 pt2 step)\n",
            s_mcCpuPerMs, BU_N);
    if (g_modelClockOn) {
        fprintf(s_mcLog, "# model clock profile=%s speed_milli=%u runners=%d serial_us=%u measured=%d table_host=\"%s\" table_commit=%s\n",
                s_mcProfile->name, s_mcProfile->speedMilli, s_mcProfile->runners,
                s_mcProfile->serialUs, s_mcProfile->measured, BCT_CALIB_HOST, BCT_CALIB_COMMIT);
    } else {
        fprintf(s_mcLog, "# model clock off: model_us = the strong (speed 1.0) profile's model (log only), tgt_ms = the real target\n");
    }
    fprintf(s_mcLog, "# tick bot wall_ms cpu_ms hook gc_kb dead model_us tgt_ms tier dbl_parts u...\n");
    {
        const char *nh = getenv("WINBOLO_MODELCLOCK_NOHOOK");
        s_mcNoHook = (nh != NULL && nh[0] == '1');
        if (s_mcNoHook) fprintf(s_mcLog, "# nohook: the budget count hook is off\n");
    }
    fflush(s_mcLog);
    g_brainUnitsOn = 1;
}

static void botMcProbe(int i, lua_State *L) {
    /* Once per bot: name the VM this brain really runs on, and with
     * WINBOLO_MODELCLOCK_JITOFF=1 turn the JIT off (a test of the
     * count hook with no compiled traces; slower, same game). Runs
     * here on the producer, after the brain phase. */
    if (s_mcLog != NULL && i >= 0 && i < MAX_TANKS && !s_mcProbed[i] && L != NULL) {
        const char *jo = getenv("WINBOLO_MODELCLOCK_JITOFF");
        const char *src = (jo != NULL && jo[0] == '1')
            ? "if jit then jit.off() jit.flush() end local t = jit and {jit.status()} or {} "
              "return (jit and (jit.version .. ' status=' .. tostring(t[1]))) or _VERSION"
            : "local t = jit and {jit.status()} or {} "
              "return (jit and (jit.version .. ' status=' .. tostring(t[1]))) or _VERSION";
        int top = lua_gettop(L);
        const char *vm = "?";
        if (luaL_loadstring(L, src) == 0 && lua_pcall(L, 0, 1, 0) == 0 && lua_isstring(L, -1)) {
            vm = lua_tostring(L, -1);
        }
        fprintf(s_mcLog, "# vm bot=%d %s\n", i, vm);
        lua_settop(L, top);
        s_mcProbed[i] = 1;
    }
}

/* Log only: the brain's capacity tier and its double take part count
 * (GoalHunter: the `state` upvalue of brain.get_capacity_state_json;
 * state._capacity_tier, state._pt2_dbl.n_parts). Raw reads with keys the
 * brain's own code already interned, so it allocates nothing. -1 when the
 * brain has no such state. */
static void botMcBrainStats(lua_State *L, int *tier, double *dblParts) {
    *tier = -1;
    *dblParts = -1;
    if (L == NULL) return;
    int top = lua_gettop(L);
    brainCoreGetGlobalRaw(L, "brain");
    if (lua_istable(L, -1)) {
        lua_pushliteral(L, "get_capacity_state_json");
        lua_rawget(L, -2);
        if (lua_isfunction(L, -1)) {
            for (int u = 1; u < 64; u++) {
                const char *nm = lua_getupvalue(L, -1, u);
                if (nm == NULL) break;
                if (lua_istable(L, -1)) {
                    lua_pushliteral(L, "tick");
                    lua_rawget(L, -2);
                    int isState = lua_isnumber(L, -1);
                    lua_pop(L, 1);
                    if (isState) {
                        lua_pushliteral(L, "_capacity_tier");
                        lua_rawget(L, -2);
                        *tier = lua_isnumber(L, -1) ? (int)lua_tonumber(L, -1) : 0;
                        lua_pop(L, 1);
                        lua_pushliteral(L, "_pt2_dbl");
                        lua_rawget(L, -2);
                        if (lua_istable(L, -1)) {
                            lua_pushliteral(L, "n_parts");
                            lua_rawget(L, -2);
                            *dblParts = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0;
                            lua_pop(L, 1);
                        } else {
                            *dblParts = 0;
                        }
                        lua_pop(L, 2);
                        break;
                    }
                }
                lua_pop(L, 1);
            }
        }
    }
    lua_settop(L, top);
}

static void botMcWrite(ServerSim *sim, const int *idx, int n) {
    if (s_mcLog == NULL) return;
    unsigned long tick = (unsigned long)serverSimGetTick(sim);
    if (tick % 600 == 0) {
        fprintf(s_mcLog, "# serial tick=%lu ms=%.4f\n", tick, sim->botMgr.serialMsEwma);
    }
    for (int k = 0; k < n; k++) {
        int i = idx[k];
        if (i < 0 || i >= MAX_TANKS || !s_mc[i].valid) continue;
        BotModelClockRec *r = &s_mc[i];
        BotContext *bot = &sim->botMgr.bots[i];
        int tier;
        double parts;
        botMcBrainStats(bot->brain.L, &tier, &parts);
        double dParts = (parts >= 0 && bot->mcDblParts >= 0 && parts >= bot->mcDblParts)
                        ? parts - bot->mcDblParts : 0;
        bot->mcDblParts = parts;
        fprintf(s_mcLog, "%lu %d %.4f %.4f %u %d %d %.3f %.4f %d %.0f", tick, i, r->wallMs,
                (double)r->cpu / s_mcCpuPerMs, r->hook, r->gcKb, r->dead,
                (double)r->modelNs / 1000.0,
                g_modelClockOn ? s_mcTargetMs : sim->botMgr.lastTargetMs, tier, dParts);
        for (int u = 0; u < BU_N; u++) {
            if (r->u[u]) fprintf(s_mcLog, " %d:%u", u, r->u[u]);
        }
        fputc('\n', s_mcLog);
        r->valid = 0;
    }
}

/* View size for brain map updates — 15x15 centered on tank */
#define BOT_VIEW_HALF 7

/* Consecutive brain.think() Lua errors before we give up and kick the
 * bot. A single bad tick (e.g. transient pill-take edge case) just
 * skips that frame — bot survives. 100 in a row (= 2 s at 50 Hz) is
 * "this brain is unrecoverable, stop wasting CPU on it" and triggers
 * removal + a server-text broadcast naming the kicked bot. */
#define BOT_CRASH_KICK_THRESHOLD 100

/* Defined below with the removal paths; the parking helpers above them need
 * it to let a runner go when nobody is going to resume it. */
static void botTearDownRunner(ServerSim *sim, BotContext *bot);

void botManagerRequestThreads(ServerSim *sim, int total_runners) {
    if (sim == NULL) return;
    if (total_runners < 1) total_runners = 1;
    int cores = SDL_GetNumLogicalCPUCores();
    if (total_runners > cores)    total_runners = cores;
    if (total_runners > MAX_TANKS) total_runners = MAX_TANKS;
    sim->botMgr.pendingThreads = total_runners;
}

int botManagerGetThreads(const ServerSim *sim) {
    return sim ? sim->botMgr.threadsConfig : 1;
}
int botManagerGetPendingThreads(const ServerSim *sim) {
    return sim ? sim->botMgr.pendingThreads : -1;
}

/* Bot chat send callback.
 * The default clientSimDefaultChatSend → clientSimNetSendChat path takes
 * threadsMutex inside clientSimSubmitCommand (client_net.c:429).  Bot
 * brains run on worker threads inside the producer's botWorkerPoolRun
 * call, during which the producer (timer thread) is HOLDING threadsMutex
 * — the worker would block forever waiting for it, and the producer in
 * turn is blocked waiting for the worker, deadlocking the whole game.
 *
 * Instead of submitting directly, we queue a CMD_CHAT on the bot's
 * BotJobCtx and let Stage 3 (serial, on the producer thread, already
 * under the mutex) drain the queue via serverSimApplyCommand.  Same
 * end-result (CTRL_CHAT publish → in-process subscribers receive),
 * just routed through the deferred queue. */
static void botManagerQueueingChatSendCallback(ClientSim *cs,
                                               uint8_t fromPlayer,
                                               uint8_t destPlayer,
                                               const char *message) {
    (void)fromPlayer;
    if (cs == NULL || message == NULL || message[0] == '\0') return;
    ServerSim *sim = (ServerSim *)clientSimGetBoundServerSim(cs);
    if (sim == NULL) return;
    BYTE pn = clientSimGetMyPlayerNum(cs);
    if (pn >= MAX_TANKS) return;
    BotJobCtx *j = &sim->botMgr.jobs[pn];
    if (j->pendingCmdCount - j->pendingOrderStatusCount >=
        BOT_PENDING_CMD_MAX) {
        /* Queue full — drop. Two ticks back-to-back without a Stage-3
         * drain shouldn't happen (drain runs every botManagerTick), and
         * even if it did, dropping bot chat is preferable to allocating
         * unbounded memory inside a worker. */
        return;
    }
    ClientCommand *cmd = &j->pendingCmds[j->pendingCmdCount++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = CMD_CHAT;
    cmd->u.chat.destPlayer = destPlayer;
    size_t msgLen = strlen(message);
    if (msgLen > PACKET_MAX_CHAT_MESSAGE) msgLen = PACKET_MAX_CHAT_MESSAGE;
    cmd->u.chat.bodyLen = (uint16_t)msgLen;
    memcpy(cmd->u.chat.body, message, msgLen);
}

/* Apply any pending pool-resize request. Called from botManagerTick
 * before any dispatch happens, so the resize lands in the gap between
 * ticks. */
static void applyPendingThreadResize(ServerSim *sim) {
    int want = sim->botMgr.pendingThreads;
    if (want < 0 || want == sim->botMgr.threadsConfig) {
        sim->botMgr.pendingThreads = -1;
        return;
    }
    botWorkerPoolDestroy();
    int workers = want - 1;
    if (workers > 0 && !botWorkerPoolCreate(workers)) {
        WB_LOG_WARN(WB_LOG_CAT_PLATFORM,
                    "botManager: pool create(%d) failed; staying serial",
                    workers);
        sim->botMgr.threadsConfig = 1;
    } else {
        sim->botMgr.threadsConfig = want;
    }
    sim->botMgr.pendingThreads = -1;
}

/* Diagnostic toggle for the per-tick brain budget kill path. When 1
 * (default) the count hook is installed for every brain.think(), fires
 * tick_budget_exceeded on overrun, and C bindings poll the abort flag
 * for partial returns. When 0 the hook is never installed, abort_flag
 * is never stamped, and brain.think runs to completion regardless of
 * how long it takes — the producer's post-tick overrun telemetry
 * (overrunCount, rate-limited slow-tick warning) still fires, so
 * operators still see overruns, just without the truncation. */
#ifndef BRAIN_BUDGET_ENFORCE
#define BRAIN_BUDGET_ENFORCE 1
#endif

/* EWMA smoothing factor — ~10-tick (200 ms) window. */
static const double kAlpha = 0.1;
/* Server tick target: 50 Hz → 20 ms. */
static const double kTickMs = 1000.0 / 50.0;
/* Sim reserve: the ms the per-bot target keeps back for the rest of the
 * frame (serverSimTick x 2, serial, network, mutex). The serial EWMA only
 * measures the serial stages inside botManagerTick itself. kReservedSimMs is
 * the old fixed reserve (a guess, never measured): the cap of the auto
 * reserve and its value for the first frames of a round. -brain-sim-reserve
 * auto (the default) measures the frame instead (botManagerRecordFrameMs);
 * -brain-sim-reserve <ms> fixes it. */
static const double kReservedSimMs = BOT_RUNNER_SERVER_SIM_RESERVE_MS;
static const double kSimReserveFloorMs = 1.0;
static const double kSimReserveGain = 1.5;      /* reserve = 1.5 x env + 0.5 */
static const double kSimReserveOffsetMs = 0.5;
static const double kSimReserveEnvDown = 0.02;  /* env falls 2% of the gap per frame */
#define BOT_SIM_RESERVE_WARMUP_FRAMES 50u
/* < 0 = auto; else the fixed reserve in ms. Process-global, like the model
 * clock and slow-mo toggles. */
static double s_simReserveFixedMs = -1.0;
/* Headroom subtracted from the per-tick budget. */
static const double kSafetyMs = 2.0;

/* BrainTest slow-motion debug mode (see bot_manager.h). Process-global; the
 * real game never sets it, so production timing is unchanged. When on, every
 * brain is handed BOT_SLOWMO_BUDGET_MS instead of its computed share — far above
 * any real tier cost, so the budget hook never truncates and the brain
 * auto-selects its top tier — and the consecutive-crash kick is suppressed.
 * (1 s is still finite, so a genuinely hung think is still aborted.) */
static int s_slowMoDebug = 0;
#define BOT_SLOWMO_BUDGET_MS 1000.0

/* Determinism aids for A/B measurement runs. Both process-global debug
 * toggles, like slow-mo above.
 *
 * s_brainTierOverride pins the brain's capacity tier (1..10, 0 = off). The
 * tier is normally chosen from lastThinkMs / targetMs, BOTH of which are
 * wall-clock derived -- lastThinkMs is measured per tick, and targetMs
 * subtracts a wall-clock EWMA -- so the same seed produces different tiers on
 * different runs, and a different tier is a different brain. Pinning the tier
 * is deliberately preferred over faking lastThinkMs: the fake would have to
 * cover targetMs too (the controller uses the ratio), and it would make every
 * piece of timing telemetry -- overrun warnings, killbot.log, /info -- report
 * numbers that never happened. This way the brain is deterministic and the
 * telemetry still tells the truth.
 *
 * s_brainLuaSeed makes Lua's math.random reproducible. Under PUC-Lua 5.4 the
 * generator is auto-seeded per process, and the brain draws from it for
 * decisions that persist -- replan_offset staggers a bot's whole replan
 * cadence -- so runs diverge from the first tick. 0 = leave alone. */
static int    s_brainTierOverride = 0;
static long   s_brainLuaSeed      = 0;
/* -brain-tier-player <player>:<tier> (test only): a pinned tier per player
 * (0 = none). Wins over s_brainTierOverride and the host tier. */
static int    s_playerTierPin[MAX_TANKS];

void botManagerSetPreThinkHook(ServerSim *sim,
                               void (*hook)(int playerNum)) {
    if (sim == NULL) return;
    sim->botMgr.preThinkHook = hook;
}

/* Recover the BotContext from a brain's lua_State. NULL when the
 * lua_State has no associated bot (e.g. the singleton GUI brain). */
static BotContext *botFromLua(lua_State *L) {
    if (L == NULL) return NULL;
    void *slot = lua_getextraspace(L);
    return slot ? *(BotContext **)slot : NULL;
}

/* The module name for a kill site: the file name of the chunk, with no
 * folders. short_src cuts a long chunk name at LUA_IDSIZE from the left,
 * so a Bot Host brain (chunk "/home/.../bothost_cache/<hash>/goals.lua")
 * printed as "[string "/home/andrew/winbolo-test/build-bh/bothost_ca..."]"
 * and the module was lost. A chunk whose source is code, not a name (it
 * holds a new line), keeps short_src. Returns a pointer into loc. */
static const char *brainKillSiteName(const lua_Debug *loc) {
    const char *src = loc->source;
    const char *base;
    const char *p;
    if (src == NULL || src[0] == '\0') return loc->short_src;
    if (src[0] == '@' || src[0] == '=') src++;
    if (strchr(src, '\n') != NULL) return loc->short_src;
    base = src;
    for (p = src; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return base[0] != '\0' ? base : loc->short_src;
}

/* Lua count hook installed for the duration of brain.think(). Fires
 * every ~1000 VM instructions; checks the per-bot deadline and, on
 * overrun, sets abort_flag and longjmps out via luaL_error. */
static void brainBudgetHook(lua_State *L, lua_Debug *ar) {
    (void)ar;
    t_buHookFires++;   /* model clock study count (log only) */
    BotContext *bot = botFromLua(L);
    if (bot == NULL) return;
    Uint64 now = SDL_GetPerformanceCounter();
    /* -brain-model-kill: the same kill on model time. The think's model
     * elapsed (what brain.lastThinkMs reads next tick) is checked against
     * the model target (brain.targetMs), as the real kill checks wall
     * elapsed against the real target. Model time only, so the kill lands
     * on the same instruction in every run of a seeded game. The wall
     * deadline (the no-kill 1000 ms) still stops a hung think. */
    int wallDue = now >= bot->thinkDeadlineCounter;
    int modelDue = !wallDue && s_mcKillNs != 0 && t_mcInThink &&
                   botManagerModelKillDue(botMcKillNs(g_brainUnits), s_mcKillNs);
    /* The model kill waits for a safe point (botMcInBrainC). The fixed
     * share can bring it due here (not on a unit count): set the count-1
     * hook, so the wait ends on the first instruction after the C call. */
    if (modelDue && botMcInBrainC(L)) { botMcKillReached(); return; }
    if (wallDue || modelDue) {
        SDL_SetAtomicInt(&bot->abort_flag, 1);
        /* Which limit fired, for killbot.log and the warning: the model
         * kill, or the wall deadline (with the model clock on that is the
         * 1000 ms hang stop, not a model kill). */
        bot->killByModel = modelDue ? 1 : 0;
        /* Record where the budget ran out, allocation-free, into per-bot
         * storage. braincore.c's killed branch reads it back via
         * botManagerLastKillSite() to head the partial print2 flush, and
         * botLogKill() appends it to the killbot.log line. Only ever runs
         * on the kill path, so normal ticks pay nothing. */
        {
            lua_Debug loc;
            if (lua_getstack(L, 0, &loc) && lua_getinfo(L, "Sl", &loc)) {
                SDL_snprintf(bot->killSite, sizeof(bot->killSite), "%s:%d",
                             brainKillSiteName(&loc), loc.currentline);
            } else {
                bot->killSite[0] = '\0';
            }
        }
        /* Raise. Longjmps unwind to the lua_pcall in brainCoreCallThink,
         * which detects the suffix and reports "killed" rather than the
         * real-error removal path. */
        luaL_error(L, "tick_budget_exceeded");
    }
}

/* Best-effort copy of _G.DEBUG_SESSION_DIR off the brain's lua_State so
 * killbot.log lands in the same per-session dir as the other logs.
 * Returns true if set & non-empty. */
static bool botReadSessionDir(lua_State *L, char *out, size_t outsz) {
    if (L == NULL || out == NULL || outsz == 0) return false;
    int top = lua_gettop(L);
    bool ok = false;
    out[0] = '\0';
    brainCoreGetGlobalRaw(L, "DEBUG_SESSION_DIR");
    if (lua_isstring(L, -1)) {
        const char *s = lua_tostring(L, -1);
        if (s && s[0]) {
            strncpy(out, s, outsz - 1);
            out[outsz - 1] = '\0';
            ok = true;
        }
    }
    lua_settop(L, top);
    return ok;
}

/* Append one line to killbot.log recording a budget-kill: which bot,
 * how long its think actually ran, the budget/target it was given, the
 * running overrun count, and the tick. Opened in append mode and closed
 * each call so the file is complete even if the run is interrupted. */
static void botLogKill(ServerSim *sim, int botIndex) {
    /* Off by default; armed only under -braindebug (same gate as botmsg_debug.log
     * / brainRecord). Production pays nothing and writes no killbot.log. */
    if (!sim->botMgr.defaultDebugMode) return;

    BotContext *bot = &sim->botMgr.bots[botIndex];

    char session_dir[512];
    bool has_session = botReadSessionDir(bot->brain.L, session_dir,
                                         sizeof(session_dir));
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%s/killbot.log",
                 has_session ? session_dir : ".");

    FILE *f = fopen(path, "a");
    if (f == NULL) return;

    time_t now = time(NULL);
    struct tm tm_local;
#ifdef _WIN32
    localtime_s(&tm_local, &now);
#else
    localtime_r(&now, &tm_local);
#endif
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_local);

    /* Kill site captured by brainBudgetHook ("<short_src>:<line>"). Empty
     * when the hook couldn't resolve a frame — suppress the " at " then. */
    const char *killSite = bot->killSite;
    /* A model kill is on model time: log model ms. A wall deadline stop
     * (the 1000 ms hang stop when the model clock is on) logs wall ms. */
    int    model  = bot->killByModel != 0;
    double took   = model ? bot->mcLastModelMs : bot->lastThinkMs;
    double budget = model ? s_mcTargetMs : sim->botMgr.lastTargetMs;

    fprintf(f,
            "[%s] tick=%u bot=%d KILLED%s: took=%.2fms budget=%.2fms "
            "over=%.2fms (%.0f%% of budget) overruns=%u%s%s\n",
            ts, (unsigned)serverSimGetTick(sim), botIndex,
            model ? " (model)" : "",
            took, budget, took - budget,
            budget > 0.0 ? (took / budget) * 100.0 : 0.0,
            (unsigned)bot->overrunCount,
            killSite[0] ? " at " : "", killSite);
    fclose(f);
}

bool botManagerShouldAbort(struct lua_State *L) {
    BotContext *bot = botFromLua((lua_State *)L);
    if (bot == NULL) return false;
    return SDL_GetAtomicInt(&bot->abort_flag) != 0;
}

const char *botManagerLastKillSite(struct lua_State *L) {
    BotContext *bot = botFromLua((lua_State *)L);
    if (bot == NULL) return "";
    return bot->killSite;
}

/* The Bot Host has no ServerSim: its brains read the count of bots it runs. */
static int botHostActiveBots = 0;

void botManagerSetHostActiveBots(int count) {
    botHostActiveBots = count;
}

int botManagerActiveBotCountForLua(struct lua_State *L) {
    BotContext *bot = botFromLua((lua_State *)L);
    if (bot == NULL) return 0;
    if (bot->sim == NULL) return botHostActiveBots;
    return botManagerGetActiveBotCount(bot->sim);
}

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

/* Updates the bot's brain map for the visible area around the tank.
 * Matches server_brains.c behavior (option b from plan). */
/* Updates the bot's brain map (fog-of-war) from the server's authoritative
 * map.  The bot's ClientSim map does not receive terrain change events
 * (boat placements, building destruction, etc.), so we must read from
 * the ServerSim's map to keep the brainMap current.
 *
 * For aiFull bots: refresh the entire 256x256 map every tick (~0.1ms).
 * For other AI modes: refresh only the visible rect around the tank. */
static void botUpdateBrainMap(BotContext *bot, GameSim *gs) {
    BYTE tx, ty;
    BYTE left, right, top, bottom;
    int x, y;

    if (MY_TANK(bot->cs) == NULL) {
        return;
    }

    tx = tankGetMX(&MY_TANK(bot->cs));
    ty = tankGetMY(&MY_TANK(bot->cs));

    if (bot->ai == aiFull) {
        /* aiFull: refresh full map every tick from server */
        screenBrainMapFillFromMap(bot->cs, &gs->mp, &gs->mns);
        return;
    }

    left   = (tx > BOT_VIEW_HALF) ? tx - BOT_VIEW_HALF : 0;
    top    = (ty > BOT_VIEW_HALF) ? ty - BOT_VIEW_HALF : 0;
    right  = (tx + BOT_VIEW_HALF < 255) ? tx + BOT_VIEW_HALF : 255;
    bottom = (ty + BOT_VIEW_HALF < 255) ? ty + BOT_VIEW_HALF : 255;

    /* Update only the visible rect from server map */
    for (y = top; ; y++) {
        for (x = left; ; x++) {
            screenBrainMapSetPos((BYTE (*)[MAP_ARRAY_SIZE])clientSimGetBrainMap(bot->cs),
                                 (BYTE)x, (BYTE)y,
                                 mapGetPos(&gs->mp, (BYTE)x, (BYTE)y),
                                 minesExistPos(&gs->mns, &gs->mp, (BYTE)x, (BYTE)y));
            if ((BYTE)x == right) break;
        }
        if ((BYTE)y == bottom) break;
    }
}

/* Copies the map, bases, pills, and starts from the ServerSim
 * into the bot's ClientSim using compressed serialization. */
static bool botLoadMapFromServer(BotContext *bot, ServerSim *sim) {
    BYTE *buf;
    int len;
    bool ok;

    if (bot->cs == NULL) return false;   /* mid-teardown / never built */

    buf = (BYTE *)malloc(MAP_COMPRESSED_MAX_SIZE);
    if (buf == NULL) {
        return false;
    }

    len = serverSimGetCompressedMap(sim, buf, MAP_COMPRESSED_MAX_SIZE);
    if (len <= 0) {
        free(buf);
        return false;
    }

    {
        GameSim *gs = clientSimGetGameSim(bot->cs);
        ok = mapLoadCompressedMap(&gs->mp, &gs->pb,
                                  &gs->bs, &gs->ss,
                                  buf, len);
        /* The map is this sim's now: cap what it brought against the rules. */
        if (ok) {
            mapClampToRules(gs);
        }
    }
    free(buf);

    /* The blob carries every pillbox, base and start the map has and not
     * which of them are still on it, so the load above puts them all back on
     * the map. Correct that straight away, while the load is still on this
     * call stack and nothing can have read the lists: the bot takes its map
     * directly rather than over a channel, so there is no transfer whose
     * completion could carry the masks. The fill says nothing when every
     * item is on the map, which is every round that runs no entity op. */
    if (ok) {
        ControlEvent evt;
        if (serverSimFillEntitySyncEvent(sim, &evt)) {
            clientSimApplyControl(bot->cs, &evt);
        }
    }
    return ok;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void botManagerSetSlowMoDebug(int on) { s_slowMoDebug = on ? 1 : 0; }
int  botManagerGetSlowMoDebug(void)   { return s_slowMoDebug; }

/* -bothostsonly (bot_manager.h): no brain is built in this process, and how
 * long a seat may wait for a Bot Host in a running game. */
static bool     s_noLocalBrains = false;
static uint32_t s_noLocalWaitMs = BOT_NO_LOCAL_WAIT_DEFAULT_MS;

void botManagerSetNoLocalBrains(bool on) { s_noLocalBrains = on; }
bool botManagerNoLocalBrains(void)       { return s_noLocalBrains; }
void botManagerSetNoLocalWaitMs(uint32_t ms) { s_noLocalWaitMs = ms; }
uint32_t botManagerNoLocalWaitMs(void)   { return s_noLocalWaitMs; }

/* With -bothostsonly a seat with no brain on a Bot Host waits for one: held,
 * its tank braking, never built here. A seat that already waits keeps the
 * time it has waited. */
static void botNoLocalWait(BotContext *bot) {
    bot->held = true;
    if (!bot->waitHost) {
        bot->waitHost = true;
        bot->waitHostFrames = 0;
    }
}

void botManagerSetBrainTierOverride(int tier) {
    s_brainTierOverride = (tier >= 1 && tier <= 10) ? tier : 0;
}
int  botManagerGetBrainTierOverride(void) { return s_brainTierOverride; }

bool botManagerSetBrainTierPlayer(int player, int tier) {
    if (player < 0 || player >= MAX_TANKS || tier < 0 || tier > 10) return false;
    s_playerTierPin[player] = tier;
    return true;
}
int  botManagerGetBrainTierPlayer(int player) {
    if (player < 0 || player >= MAX_TANKS) return 0;
    return s_playerTierPin[player];
}

/* ---- Host tier (CAPACITY_HOST_TIER) ---------------------------------- */

#define BOT_HOST_TIER_TICKS_PER_S 50.0
#define BOT_HOST_TIER_ALPHA       0.2   /* same smoothing as CAPACITY_EWMA_ALPHA */
#define BOT_HOST_TIER_KILL_MULT   1.5   /* same charge as CAPACITY_KILLED_COST_MULT */

void botManagerHostTierReset(BotHostTier *h, uint32_t tick) {
    if (h == NULL) return;
    memset(h, 0, sizeof(*h));
    h->tier = 10;
    h->calmSinceTick = tick;
}

/* Cheaper-only test for a drop from h->tier to h->tier - 1. A lower tier
 * with a value must be at least cheaperMin under the current tier. A lower
 * tier with no value yet is a probe: allowed from tier 10, or when the step
 * that brought the host down to this tier was itself cheaper. So under a
 * load that costs the same at every tier the host probes one tier, sees it
 * saves nothing, and stops there. */
static bool botHostTierDropIsCheaper(const BotHostTier *h, const BotHostTierCfg *cfg) {
    int t = h->tier;
    double keep = 1.0 - cfg->cheaperMin;
    if (cfg->cheaperOnly == 0.0) return true;
    if (h->tierSeen[t - 1]) {
        return h->tierRatio[t - 1] < h->tierRatio[t] * keep;
    }
    if (t >= 10 || !h->tierSeen[t + 1]) return true;
    return h->tierRatio[t] < h->tierRatio[t + 1] * keep;
}

int botManagerHostTierStep(BotHostTier *h, const BotHostTierCfg *cfg,
                           double ratio, uint32_t tick) {
    uint32_t dropTicks, raiseTicks;
    if (h == NULL || cfg == NULL) return 10;
    if (h->tier < 1 || h->tier > 10) botManagerHostTierReset(h, tick);
    if (!h->seeded) {
        h->ratioEwma = ratio;
        h->seeded = true;
    } else {
        h->ratioEwma = h->ratioEwma * (1.0 - BOT_HOST_TIER_ALPHA) + ratio * BOT_HOST_TIER_ALPHA;
    }
    dropTicks  = (uint32_t)(cfg->dropHoldS  * BOT_HOST_TIER_TICKS_PER_S + 0.5);
    raiseTicks = (uint32_t)(cfg->raiseHoldS * BOT_HOST_TIER_TICKS_PER_S + 0.5);
    /* Cheaper-only: this tick's ratio was measured at the current tier. */
    if (h->tierSeen[h->tier]) {
        h->tierRatio[h->tier] = h->tierRatio[h->tier] * (1.0 - BOT_HOST_TIER_ALPHA)
                              + ratio * BOT_HOST_TIER_ALPHA;
    } else {
        h->tierRatio[h->tier] = ratio;
        h->tierSeen[h->tier] = true;
    }
    if (h->ratioEwma > cfg->dropRatio) {
        /* A drop condition: the raise clock starts again. A drop that is not
         * cheaper does not happen and does not start the drop hold. */
        h->calmSinceTick = tick;
        if (h->tier > 1 && (!h->dropped || tick - h->lastDropTick >= dropTicks)
            && botHostTierDropIsCheaper(h, cfg)) {
            h->tier--;
            h->lastDropTick = tick;
            h->dropped = true;
        }
    } else if (h->ratioEwma < cfg->raiseRatio && h->tier < 10
               && tick - h->calmSinceTick >= raiseTicks) {
        h->tier++;
        h->calmSinceTick = tick;   /* the next raise waits raiseHoldS again */
    }
    return h->tier;
}

/* Feed this tick's host load into the host tier, before the tick inputs go
 * to the brains. The load is the average over the bots that have thought
 * this round of (last think ms / target ms), with the same ms the brains
 * read (model ms under the model clock) and a budget-killed think charged at
 * least 1.5 x the target, as the brain charges it. */
static void botHostTierUpdate(ServerSim *sim, int activeCount) {
    BotManager *bm = &sim->botMgr;
    double tgt = g_modelClockOn ? s_mcTargetMs : bm->lastTargetMs;
    double sum = 0.0;
    int n = 0;
    int k;
    for (k = 0; k < activeCount; k++) {
        BotContext *bot = &bm->bots[bm->jobIndices[k]];
        double ms;
        if (!bm->hostCfgSet) {
            double v[6];
            if (luaBrainGetHostTierCfg(&bot->brain, v)) {
                bm->hostCfg.dropHoldS   = v[0];
                bm->hostCfg.raiseHoldS  = v[1];
                bm->hostCfg.dropRatio   = v[2];
                bm->hostCfg.raiseRatio  = v[3];
                bm->hostCfg.cheaperOnly = v[4];
                bm->hostCfg.cheaperMin  = v[5];
                bm->hostCfgSet = true;
            }
        }
        if (bot->thinkCount == 0) continue;
        ms = g_modelClockOn ? bot->mcLastModelMs : bot->lastThinkMs;
        if (ms <= 0.0) continue;
        if (bot->wasKilled && ms < tgt * BOT_HOST_TIER_KILL_MULT) ms = tgt * BOT_HOST_TIER_KILL_MULT;
        if (tgt > 0.0) {
            sum += ms / tgt;
            n++;
        }
    }
    if (n == 0) return;
    {
        int prev = bm->hostTier.tier;
        int t = botManagerHostTierStep(&bm->hostTier, &bm->hostCfg, sum / n, serverSimGetTick(sim));
        if (t != prev && prev >= 1 && prev <= 10) {
            WB_LOG_INFO(WB_LOG_CAT_LUA, "host tier %d -> %d (smoothed ratio %.2f, %d bots)",
                        prev, t, bm->hostTier.ratioEwma, n);
        }
    }
}

void botManagerSetBrainLuaSeed(long seed) {
    s_brainLuaSeed = seed;
    /* Forwarded to the brain handler, which applies it inside
     * luaBrainInstanceCreate BEFORE brain.open runs. Seeding after create
     * returns would miss every draw open itself makes -- including
     * GoalHunter's replan_offset, which is the one that matters most. */
    luaBrainSetDefaultRandomSeed(seed);
}
long botManagerGetBrainLuaSeed(void)      { return s_brainLuaSeed; }

/* ---- -brain-lag-ms (test only) ----
 * An in-server brain normally reads the snapshot built this frame and its
 * inputs are queued for the very next half-steps: zero lag. With a round
 * trip set, each bot keeps a ring of the snapshots (and brain maps) it was
 * "sent" and reads the one s_brainLagDown frames old, and keeps its inputs
 * in a queue until s_brainLagUp frames have passed. Everything is counted
 * in frames, so a seeded run stays one canonical game. */
static int s_brainLagMs   = 0;
static int s_brainLagDown = 0;   /* frames a snapshot is old when read */
static int s_brainLagUp   = 0;   /* frames an input waits before it lands */

/* Ring of captured frames. Must hold the down leg plus the frame being
 * captured: BOT_LAG_MAX_RTT_MS is 30 frames, so at most 15 down. */
#define BOT_LAG_RING 16
/* Inputs in flight: two a frame, at most 15 frames up. */
#define BOT_LAG_INQ  64

typedef struct {
    SnapshotHeader      hdr;
    TankSnapshot        tanks[MAX_TANKS];
    ShellSnapshot       shells[MAX_SNAPSHOT_SHELLS];
    TkExplosionSnapshot tkExplosions[MAX_SNAPSHOT_TK_EXPLOSIONS];
    BaseSnapshot        bases[MAX_SNAPSHOT_BASES];
    PillSnapshot        pills[MAX_SNAPSHOT_PILLS];
    GameEvent           events[MAX_SNAPSHOT_EVENTS];
    /* The brain map as the server's terrain made it this frame. */
    BYTE                brainMap[MAP_ARRAY_SIZE][MAP_ARRAY_SIZE];
} BotLagFrame;

struct BotLagState {
    BotLagFrame frames[BOT_LAG_RING];
    uint32_t    captured;            /* frames captured since the last reset */
    InputPacket inq[BOT_LAG_INQ];
    uint32_t    inqHead;
    uint32_t    inqCount;
};

void botLagSplitFrames(int rttMs, int *downFrames, int *upFrames) {
    int total;
    if (rttMs < 0) rttMs = 0;
    if (rttMs > BOT_LAG_MAX_RTT_MS) rttMs = BOT_LAG_MAX_RTT_MS;
    total = (rttMs + 10) / 20;
    if (downFrames != NULL) *downFrames = total / 2;
    if (upFrames != NULL)   *upFrames   = total - total / 2;
}

void botManagerSetBrainLagMs(int rttMs) {
    if (rttMs < 0) rttMs = 0;
    if (rttMs > BOT_LAG_MAX_RTT_MS) rttMs = BOT_LAG_MAX_RTT_MS;
    s_brainLagMs = rttMs;
    botLagSplitFrames(rttMs, &s_brainLagDown, &s_brainLagUp);
}
int botManagerGetBrainLagMs(void) { return s_brainLagMs; }

/* The bot's lag state, made on first use; NULL when the option is off. */
static struct BotLagState *botLagState(BotContext *bot) {
    if (s_brainLagMs <= 0) return NULL;
    if (bot->lag == NULL) {
        bot->lag = (struct BotLagState *)calloc(1, sizeof(struct BotLagState));
    }
    return bot->lag;
}

/* Forget what is in flight: a new round or a new life on a parked runner
 * must not read the last world's snapshots or land its inputs. */
static void botLagReset(BotContext *bot) {
    if (bot->lag != NULL) {
        bot->lag->captured = 0;
        bot->lag->inqHead  = 0;
        bot->lag->inqCount = 0;
    }
}

/* Producer thread, under the mutex: hand the server every queued input
 * whose half-step is next (tick <= now + 1, the two ticks the zero-lag path
 * sends each frame), and keep the slot's ping at the round trip so the
 * server's fallback rewind and its view margin match a client's. */
static void botLagReleaseInputs(ServerSim *sim, BotContext *bot) {
    struct BotLagState *lag = bot->lag;
    uint32_t now = serverSimGetTick(sim);
    while (lag->inqCount > 0) {
        InputPacket *p = &lag->inq[lag->inqHead];
        if (p->tick > now + 1) break;
        bot->transport.sendInput(bot->transport.ctx, p);
        lag->inqHead = (lag->inqHead + 1) % BOT_LAG_INQ;
        lag->inqCount--;
    }
    if (bot->playerNum < MAX_TANKS) {
        sim->playerPing[bot->playerNum] = (uint16_t)s_brainLagMs;
    }
}

static void botLagQueueInput(BotContext *bot, const InputPacket *pkt) {
    struct BotLagState *lag = bot->lag;
    if (lag->inqCount == BOT_LAG_INQ) {
        /* Cannot happen at BOT_LAG_MAX_RTT_MS; never drop an input. */
        bot->transport.sendInput(bot->transport.ctx, pkt);
        return;
    }
    lag->inq[(lag->inqHead + lag->inqCount) % BOT_LAG_INQ] = *pkt;
    lag->inqCount++;
}

int botManagerSetSimReserve(const char *spec) {
    if (spec == NULL || spec[0] == '\0') return 0;
    if (strcmp(spec, "auto") == 0) {
        s_simReserveFixedMs = -1.0;
        return 1;
    }
    char *end = NULL;
    double ms = strtod(spec, &end);
    if (end == spec || *end != '\0' || !(ms >= 0.0 && ms <= kTickMs)) return 0;
    s_simReserveFixedMs = ms;
    return 1;
}

double botManagerSimReserveEnvStep(double env, double sampleMs) {
    if (sampleMs > env) return sampleMs;
    return env + kSimReserveEnvDown * (sampleMs - env);
}

double botManagerSimReserveFromEnv(double envMs) {
    double r = kSimReserveGain * envMs + kSimReserveOffsetMs;
    if (r < kSimReserveFloorMs) r = kSimReserveFloorMs;
    if (r > kReservedSimMs) r = kReservedSimMs;
    return r;
}

uint32_t botManagerModelSimReserveUs(uint32_t speedMilli) {
    /* 1.5 x (300 us x speed) + 500 us, speed = speedMilli / 1000. */
    uint32_t us = (uint32_t)(450ull * (uint64_t)speedMilli / 1000ull) + 500u;
    if (us < 1000u) us = 1000u;
    if (us > 6000u) us = 6000u;
    return us;
}

void botManagerRecordFrameMs(ServerSim *sim, double frameWorkMs) {
    if (sim == NULL) return;
    double nonBrain = frameWorkMs - sim->botMgr.lastBrainPhaseMs;
    if (nonBrain < 0.0) nonBrain = 0.0;
    sim->botMgr.nonBrainEnvMs =
        botManagerSimReserveEnvStep(sim->botMgr.nonBrainEnvMs, nonBrain);
    if (sim->botMgr.reserveFrames < 0xFFFFFFFFu) sim->botMgr.reserveFrames++;
}

/* The live (wall-clock) reserve: fixed, or auto from the envelope. */
static double botLiveSimReserveMs(const ServerSim *sim) {
    if (s_simReserveFixedMs >= 0.0) return s_simReserveFixedMs;
    if (sim->botMgr.reserveFrames < BOT_SIM_RESERVE_WARMUP_FRAMES) return kReservedSimMs;
    return botManagerSimReserveFromEnv(sim->botMgr.nonBrainEnvMs);
}

/* The model clock's reserve: fixed, or the profile's (no wall clock, so the
 * same seeded game stays the same game on any PC). */
static double botMcSimReserveMs(void) {
    if (s_simReserveFixedMs >= 0.0) return s_simReserveFixedMs;
    return (double)botManagerModelSimReserveUs(s_mcProfile->speedMilli) / 1000.0;
}

double botManagerGetSimReserveMs(const ServerSim *sim) {
    if (g_modelClockOn) return botMcSimReserveMs();
    if (sim == NULL) return kReservedSimMs;
    return botLiveSimReserveMs(sim);
}

/* The per-bot target with the given sim reserve. */
static double botPerBotTargetMs(const ServerSim *sim, int activeBots,
                                double reserveMs) {
    /* Slow-motion debug: hand out an oversized budget so the brain runs its
     * full tier and is never budget-killed. The same value drives the deadline
     * (no truncation) and the brain's targetMs (top tier). BrainTest paces the
     * wall-clock slowdown separately. */
    if (s_slowMoDebug) {
        return BOT_SLOWMO_BUDGET_MS;
    }
    if (sim == NULL || activeBots <= 0) {
        return kTickMs;
    }
    /* Parallelism comes from the live worker pool (N workers + the
     * producer running one job inline = N+1 runners). Read the pool size
     * directly as ground truth rather than relying solely on the per-sim
     * threadsConfig: depending on init order, threadsConfig can lag the
     * actual pool (e.g. when the BotManager is set up before the global
     * pool is created), which would under-count runners and starve the
     * per-bot budget. Fall back to threadsConfig only when it's larger —
     * the BrainTest resize path keeps it in sync with the pool, and it
     * covers the inline-serial pool==0 case. */
    int runners = botWorkerPoolGetSize() + 1;
    if (sim->botMgr.threadsConfig > runners) {
        runners = sim->botMgr.threadsConfig;
    }
    return botRunnerTargetMsReserve(sim->botMgr.serialMsEwma,
                                    reserveMs, runners, activeBots);
}

/* The target the brains are given: the live reserve (-brain-sim-reserve). */
static double botLivePerBotTargetMs(const ServerSim *sim, int activeBots) {
    return botPerBotTargetMs(sim, activeBots,
                             sim != NULL ? botLiveSimReserveMs(sim) : kReservedSimMs);
}

/* Bot-count estimates (the lobby's bot host rows) keep the fixed 6 ms
 * reserve, so they do not move with the live reserve. */
double botManagerComputePerBotTargetMs(const ServerSim *sim, int activeBots) {
    return botPerBotTargetMs(sim, activeBots, kReservedSimMs);
}

void botManagerSetFrameStart(ServerSim *sim, uint64_t counter) {
    if (sim == NULL) return;
    sim->botMgr.frameStartCounter = counter;
}

/* -brain-model-clock: the real per-bot target formula with the profile's
 * numbers: (20 - serial - reserve - 2) x runners / active bots, capped at
 * the budget. serial is a fixed per-profile term (the desktop's measured
 * serial EWMA x speed), not this PC's EWMA, reserve is the profile's fixed
 * reserve (or -brain-sim-reserve <ms>), not this PC's measured one, and
 * runners come from the profile, not this PC's pool, so the target is the
 * same on any PC. */
static double botMcTargetMs(int activeBots) {
    if (activeBots <= 0) return kTickMs;
    double brainBudget = kTickMs - (double)s_mcProfile->serialUs / 1000.0
                         - botMcSimReserveMs() - kSafetyMs;
    if (brainBudget < 1.0) brainBudget = 1.0;
    double perBot = brainBudget * (double)s_mcProfile->runners / (double)activeBots;
    if (perBot > brainBudget) perBot = brainBudget;
    return perBot;
}

void botManagerFlushBrainLogs(ServerSim *sim) {
    if (sim == NULL) return;
    for (BYTE i = 0; i < MAX_TANKS; i++) {
        BotContext *bot = &sim->botMgr.bots[i];
        if (!bot->active || bot->brain.L == NULL) continue;
        lua_State *L = bot->brain.L;
        int top = lua_gettop(L);
        brainCoreGetGlobalRaw(L, "__brain_flush_logs");
        if (lua_isfunction(L, -1)) {
            /* Best-effort: a flush failure must never disturb the sim. */
            (void)lua_pcall(L, 0, 0, 0);
        } else {
            lua_pop(L, 1);
        }
        lua_settop(L, top);
    }
}

void botManagerRecordSerialMs(ServerSim *sim, double ms) {
    if (sim == NULL) return;
    if (sim->botMgr.serialMsEwma <= 0.0) {
        sim->botMgr.serialMsEwma = ms;
    } else {
        sim->botMgr.serialMsEwma = kAlpha * ms
                                   + (1.0 - kAlpha) * sim->botMgr.serialMsEwma;
    }
}

bool botManagerInit(int threads) {
    /* Eager-init the shared sin/cos tables before any worker thread
     * could touch them. Single-threaded context here. */
    wsim_init_tables();

    int cores = SDL_GetNumLogicalCPUCores();
    if (threads <= 0) {
        threads = cores;
    }
    if (threads > cores) {
        WB_LOG_ERROR(WB_LOG_CAT_PLATFORM,
                     "botManagerInit: threads=%d exceeds %d logical cores",
                     threads, cores);
        return false;
    }
    if (threads > MAX_TANKS) {
        threads = MAX_TANKS;
    }

#if (defined(__APPLE__) && defined(TARGET_OS_IOS) && TARGET_OS_IOS) || defined(__ANDROID__)
    /* Leave headroom for the GPU/rendering thread on small devices:
     * cap at 4 total runners (3 workers + producer). */
    if (threads > 4) {
        threads = 4;
    }
#endif

    /* `threads` counts total runners including the producer; the pool
     * holds threads-1 workers and the producer runs one job inline. */
    int workers = threads - 1;
    if (workers > 0 && !botWorkerPoolCreate(workers)) {
        return false;
    }
    return true;
}

void botManagerInitInSim(BotManager *bm, ServerSim *sim, int threads) {
    if (bm == NULL) return;
    memset(bm, 0, sizeof(*bm));
    bm->sim = sim;
    bm->pendingThreads = -1;
    botManagerHostTierReset(&bm->hostTier, 0);
    bm->hostCfg.dropHoldS  = 1.0;
    bm->hostCfg.raiseHoldS = 10.0;
    bm->hostCfg.dropRatio  = 1.2;
    bm->hostCfg.raiseRatio = 0.7;
    bm->hostCfg.cheaperOnly = 1.0;
    bm->hostCfg.cheaperMin  = 0.05;
    if (threads <= 0) {
        int pool = botWorkerPoolGetSize();
        bm->threadsConfig = (pool > 0) ? pool + 1 : 1;
    } else {
        int cores = SDL_GetNumLogicalCPUCores();
        if (threads > cores)    threads = cores;
        if (threads > MAX_TANKS) threads = MAX_TANKS;
        bm->threadsConfig = threads;
    }
}

/* ── Bot difficulty ─────────────────────────────────────────────── */

const char *botDifficultyName(uint8_t difficulty) {
    switch (difficulty) {
        case BOT_DIFFICULTY_EASY:   return "easy";
        case BOT_DIFFICULTY_MEDIUM: return "medium";
        default:                    return "hard";
    }
}

bool botDifficultyFromName(const char *name, uint8_t *out) {
    if (name == NULL || out == NULL) return false;
    if (SDL_strcasecmp(name, "easy") == 0)   { *out = BOT_DIFFICULTY_EASY;   return true; }
    if (SDL_strcasecmp(name, "medium") == 0 ||
        SDL_strcasecmp(name, "normal") == 0) { *out = BOT_DIFFICULTY_MEDIUM; return true; }
    if (SDL_strcasecmp(name, "hard") == 0)   { *out = BOT_DIFFICULTY_HARD;   return true; }
    return false;
}

bool botInitArgAppendToken(char *arg, size_t argSz, const char *token) {
    size_t have, tokLen, sep;
    if (arg == NULL || argSz == 0 || token == NULL || token[0] == '\0') return false;
    have   = strlen(arg);
    tokLen = strlen(token);
    sep    = (have > 0) ? 1u : 0u;   /* ';' between tokens, none at the start */
    /* have + sep + tokLen characters plus the NUL have to fit. */
    if (have + sep + tokLen + 1u > argSz) return false;
    if (sep) arg[have++] = ';';
    memcpy(arg + have, token, tokLen + 1u);
    return true;
}

/* Stage BRAIN_INIT_ARG for the brain create that follows, with this
 * slot's lobby mode and difficulty appended as the two tokens
 * "mode=<modekey>;difficulty=<levelkey>".
 *
 * The keys are the brain's OWN, read from its modes.txt manifest
 * (brain_list.h) for the brain this bot is about to load. Only a brain that
 * ships that manifest gets the tokens at all — botManagerStageInitArg makes
 * that call — so a brain that never asked to be told its mode keeps its
 * init arg exactly as staged. The slot's stored bytes are indices into the
 * manifest's list and are clamped against it here, so a stale index (the
 * host switched the bot to a brain with fewer modes) falls back to the
 * default rather than naming a mode the brain never declared.
 *
 * Whatever the caller already staged (a CLI -bot-init "[preset=keel;...]"
 * suffix) is kept and the tokens are added after it, so a bench keeps its
 * overrides and still gets told the mode and difficulty. If the existing
 * arg is so long that a token would not fit, that token is DROPPED whole
 * and logged — never truncated, because "difficulty=ha" would parse as
 * garbage. The two are appended independently (mode first), so a very long
 * arg loses the difficulty token and keeps the mode one.
 *
 * Declared in internal/bot_manager.h, which is where the argument contract
 * lives; the unit test drives it directly. */
void botInitArgAppendModeTokens(char *arg, size_t argSz,
                                const BrainModes *modes,
                                uint8_t modeIdx, uint8_t levelIdx,
                                int playerNumForLog) {
    char token[64];
    if (arg == NULL || argSz == 0 || modes == NULL || modes->modeCount <= 0) {
        return;
    }
    if (modeIdx >= (uint8_t)modes->modeCount) modeIdx = 0;
    const BrainMode *mode = &modes->modes[modeIdx];
    if (mode->levelCount <= 0) return;
    if (levelIdx >= (uint8_t)mode->levelCount) {
        levelIdx = (uint8_t)mode->defaultLevel;
    }

    /* An explicit token already in the staged arg wins over the lobby
     * config: a -bot-init "[difficulty=medium]" from ab_bench, or a
     * scenario's spawn_bot init string, names the level ON PURPOSE, and the
     * brain applies tokens in order with the last write winning — so
     * appending the lobby's "difficulty=hard" after it would silently turn
     * every benched bot into a Hard one. Each key is skipped independently. */
    if (!botInitArgHasKey(arg, "mode=")) {
        SDL_snprintf(token, sizeof(token), "mode=%s", mode->key);
        if (!botInitArgAppendToken(arg, argSz, token)) {
            WB_LOG_WARN(WB_LOG_CAT_SIM,
                    "botManager: bot %d init arg '%s' has no room for '%s'; "
                    "mode token dropped",
                    playerNumForLog, arg, token);
        }
    }
    if (!botInitArgHasKey(arg, "difficulty=")) {
        SDL_snprintf(token, sizeof(token), "difficulty=%s",
                     mode->levels[levelIdx].key);
        if (!botInitArgAppendToken(arg, argSz, token)) {
            WB_LOG_WARN(WB_LOG_CAT_SIM,
                    "botManager: bot %d init arg '%s' has no room for '%s'; "
                    "difficulty token dropped",
                    playerNumForLog, arg, token);
        }
    }
}

/* Does the ';'/','-separated init arg already carry a token starting with
 * `key` (e.g. "difficulty=")? Matches at the start of a token only, so
 * "cfg=DIFFICULTY=easy" does not count as a difficulty= token. */
bool botInitArgHasKey(const char *arg, const char *key) {
    size_t klen;
    const char *p;
    if (arg == NULL || key == NULL || key[0] == '\0') return false;
    klen = strlen(key);
    p = arg;
    for (;;) {
        while (*p == ';' || *p == ',' || *p == ' ') p++;
        if (*p == '\0') return false;
        if (SDL_strncasecmp(p, key, klen) == 0) return true;
        while (*p != '\0' && *p != ';' && *p != ',') p++;
    }
}

/* The gate and append of botManagerStageInitArg (see bot_manager.h). */
void botInitArgAppendForBrainPath(char *arg, size_t argSz,
                                  const char *brainPath,
                                  uint8_t modeIdx, uint8_t levelIdx,
                                  int playerNumForLog) {
    BrainModes modes;
    if (brainListLoadModesForPath(brainPath, &modes)) {
        botInitArgAppendModeTokens(arg, argSz, &modes, modeIdx, levelIdx,
                                   playerNumForLog);
    }
}

/* Stage BRAIN_INIT_ARG for the brain create that follows: whatever the
 * caller already staged, plus this slot's mode and difficulty as the token
 * pair above, read against the manifest of the brain at `brainPath`.
 *
 * Called from both brain-create paths (add and reload), so a bot picks the
 * mode and difficulty up at the round start after the host changed them in
 * the lobby (botManagerOnGameStart reloads every brain). */
void botManagerBuildInitArg(struct ServerSim *sim, BYTE playerNum,
                            const char *brainPath, const char *staged,
                            char *arg, size_t argSz) {
    uint8_t modeIdx  = 0;
    uint8_t levelIdx = BOT_DIFFICULTY_HARD;

    if (sim != NULL && playerNum < MAX_TANKS) {
        modeIdx  = sim->botConfigs[playerNum].mode;
        levelIdx = sim->botConfigs[playerNum].difficulty;
    }
    SDL_strlcpy(arg, (staged != NULL) ? staged : "", argSz);
    /* Only a brain that SHIPS a modes.txt gets the tokens. The manifest is
     * the brain saying "I read mode= and difficulty=". A brain without one
     * (the scripted tests/brains/ *.lua, a third-party brain) may treat its
     * whole init arg as one opaque value — park_at.lua parses "mx,my" and
     * nothing else — and appending to it would break that parse. Such a
     * brain still shows the synthesized Default mode in the lobby; picking
     * a level there changes nothing, which is the honest outcome. */
    botInitArgAppendForBrainPath(arg, argSz, brainPath, modeIdx,
                                 levelIdx, (int)playerNum);
}

static void botManagerStageInitArg(struct ServerSim *sim, BYTE playerNum,
                                   const char *brainPath) {
    char arg[BRAIN_INIT_ARG_MAX];

    botManagerBuildInitArg(sim, playerNum, brainPath,
                           luaBrainsPeekNextInitArg(), arg, sizeof(arg));
    luaBrainsSetNextInitArg(arg);
    /* One stderr line per brain creation naming the arg the brain is about
     * to read. A brain's own print() goes nowhere in a headless game, so
     * this is the only confirmation the difficulty token landed — and the
     * server log is where anyone debugging a bot looks first. */
    WB_CONSOLE_INFO(WB_LOG_CAT_LUA,
                    "Bot %d: brain init arg '%s'", (int)playerNum, arg);
}

/* Extract a display name from a brain path. The path convention is
 *   "Brains/<DirName>/init.lua"
 * so the display name is the directory segment. Falls back to the
 * basename (sans .lua) when the path doesn't fit that shape. */
static void botManagerBrainNameFromPath(const char *brainPath,
                                         char *out, size_t outCap) {
    if (!out || outCap == 0) return;
    out[0] = '\0';
    if (!brainPath) return;
    size_t len = strlen(brainPath);
    if (len == 0) return;
    /* fname = last segment after a / or \. */
    const char *fname = brainPath + len;
    while (fname > brainPath && fname[-1] != '/' && fname[-1] != '\\') {
        fname--;
    }
    if (fname == brainPath) {
        SDL_strlcpy(out, brainPath, outCap);
        size_t ol = strlen(out);
        if (ol > 4 && SDL_strcasecmp(out + ol - 4, ".lua") == 0) {
            out[ol - 4] = '\0';
        }
        return;
    }
    /* The directory segment, with a stripped opt/ copy named for the brain
     * above it ("Brains/GoalHunter/opt/init.lua" -> "GoalHunter"). */
    brainListNameFromPath(brainPath, out, outCap);
}

void botRunnerWireBrain(BotContext *bot) {
    if (bot->brain.L != NULL) {
        *(BotContext **)lua_getextraspace(bot->brain.L) = bot;
    }
    SDL_SetAtomicInt(&bot->abort_flag, 0);
    bot->thinkDeadlineCounter = 0;
    bot->killSite[0] = '\0';
    bot->wasKilled = false;
    if (bot->brain.pathfinder != NULL) {
        brainPathfinderSetAbortFlag(bot->brain.pathfinder, &bot->abort_flag);
    }
    if (bot->brain.worldsim != NULL) {
        brainWorldSimSetAbortFlag(bot->brain.worldsim, &bot->abort_flag);
    }
}

/* Tear down a bot's brain instance and re-load it from `brainPath`.
 * Re-wires lua_getextraspace + abort flag + pathfinder/worldsim
 * abort plumbing — same setup botManagerAddBot does on first load.
 * Bot's transport / ClientSim / subscriber registration / lobby
 * slot stay intact. Returns false on brain-load failure; on failure
 * the bot's brain is inactive and caller should remove the bot. */
static bool botManagerReloadBrain(ServerSim *sim, BotContext *bot,
                                  const char *brainPath) {
    if (!sim || !bot || !brainPath) return false;
    char brainName[64];
    botManagerBrainNameFromPath(brainPath, brainName, sizeof(brainName));

    if (bot->brain.L != NULL || bot->brain.running) {
        luaBrainInstanceDestroy(&bot->brain);
    }

    /* The round-start reload passes the bot's own buffer; strlcpy with the
     * same source and destination trips the overlap check in a Debug build
     * of SDL, so copy only when the path comes from elsewhere. */
    if (brainPath != bot->brainPath) {
        SDL_strlcpy(bot->brainPath, brainPath, sizeof(bot->brainPath));
    }

    if (s_noLocalBrains) {
        /* -bothostsonly: no brain here. The seat waits for a Bot Host. */
        botNoLocalWait(bot);
        WB_LOG_INFO(WB_LOG_CAT_SIM,
                "botManager: bot %d gets no brain in this process "
                "(-bothostsonly); it waits for a Bot Host",
                (int)bot->playerNum);
        return false;
    }

    /* Hand the fresh brain the game clock so its own tick counter continues
     * the session instead of restarting at 0 (see BRAIN_START_ENGINE_TICK). */
    luaBrainsSetNextStartEngineTick((unsigned int)serverSimGetTick(sim));
    /* Re-stage the mode / difficulty tokens. A reload creates a brand-new
     * Lua state, which reads BRAIN_INIT_ARG at load, so the round-start
     * reload is where a mode or difficulty the host set in the lobby
     * actually reaches the brain. */
    botManagerStageInitArg(sim, bot->playerNum, brainPath);

    if (!luaBrainInstanceCreate(&bot->brain, brainPath, brainName,
                                bot->cs, bot->ai,
                                sim->botMgr.defaultDebugMode,
                                (int)bot->playerNum, &bot->initTable)) {
        WB_LOG_WARN(WB_LOG_CAT_SIM,
                "botManager: failed to reload brain '%s' for bot %d",
                brainPath, (int)bot->playerNum);
        return false;
    }

    botRunnerWireBrain(bot);
    WB_LOG_INFO(WB_LOG_CAT_SIM,
            "botManager: bot %d reloaded with brain '%s'",
            (int)bot->playerNum, brainName);
    return true;
}

/* Swap the brain script for an already-added bot. Destroys the
 * existing Lua VM and re-loads from the disk path resolved through
 * the server's catalogue mirror so the bot starts ticking the chosen
 * brain immediately. No-op when the path is unchanged (avoids a
 * redundant reload on roster resyncs or duplicate UI events). */
bool botManagerSetBrainIdx(ServerSim *sim, BYTE playerNum,
                           uint8_t brainIdx) {
    const char *brainPath;
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    if (!sim->botMgr.bots[playerNum].active) return false;
    brainPath = serverSimGetBrainPathForIdx(sim, brainIdx);
    if (brainPath == NULL) return false;
    if (SDL_strcasecmp(sim->botMgr.bots[playerNum].brainPath, brainPath) == 0) {
        return true;
    }
    if (sim->botMgr.bots[playerNum].remote ||
        sim->botMgr.bots[playerNum].waitHost) {
        /* The brain is on a Bot Host, or waits for one and is never built
           here. The path is the seat's record; the Bot Host side sees it
           change and has the host rebuild, or builds it there first. */
        SDL_strlcpy(sim->botMgr.bots[playerNum].brainPath, brainPath,
                    sizeof(sim->botMgr.bots[playerNum].brainPath));
        return true;
    }
    return botManagerReloadBrain(sim, &sim->botMgr.bots[playerNum], brainPath);
}

/* Two init tables are the same when they carry the same pairs in the same
 * order. Compared pair by pair rather than as bytes: only the first `count`
 * entries mean anything and each string is read to its terminator. A table
 * that spells the same configuration in another order reads as different,
 * which costs a rebuild the wave did not need but never hands a brain a
 * configuration it was not built with. */
static bool botInitTablesSame(const ScnTable *a, const ScnTable *b) {
    uint8_t i;

    if (a->count != b->count) return false;
    for (i = 0; i < a->count && i < SCN_TABLE_MAX; i++) {
        if (strcmp(a->kv[i].key, b->kv[i].key) != 0) return false;
        if (strcmp(a->kv[i].value, b->kv[i].value) != 0) return false;
    }
    return true;
}

/* Whether the runner parked in this context was built for the spawn now
 * asking for the seat. The brain path chooses the script the VM is running
 * and the init table was read at that VM's first breath, so a spawn naming
 * either differently needs a VM of its own. The path is compared exactly: it
 * names a file, and on the platforms the server runs on two paths that differ
 * only in case are two different files.
 *
 * Says which of the two differed, at WARN: a script varying its init table
 * by accident should read as a line in the log rather than as lag on the
 * wave that pays for the rebuild. The exception is a warmed runner, which was
 * built before the round with the template's table, which may be empty: where
 * it is empty and the spawn carries one, the script has varied nothing — the
 * table was never on the team — so that rebuild is reported at INFO. A team
 * that gives its seats an init has already had it warmed in, and a spawn
 * naming that seat with the same table or with none matches. */
static bool botParkedRunnerMatches(const BotContext *bot,
                                   const char *brainPath,
                                   const ScnTable *init) {
    const char *wanted = (brainPath != NULL) ? brainPath : "";
    ScnTable    none;

    if (strcmp(bot->brainPath, wanted) != 0) {
        WB_LOG_WARN(WB_LOG_CAT_SIM,
                "botManager: bot %d parked on brain '%s' and refielded with "
                "'%s'; building a fresh runner",
                (int)bot->playerNum, bot->brainPath, wanted);
        return false;
    }
    if (init == NULL) {
        memset(&none, 0, sizeof(none));
        init = &none;
    }
    /* Against the table the VM was BUILT with, not the one it was last told.
       game.bot_init replaces the live record mid-life — which is the whole
       point of it — and a script that tunes a seat each time it fields it
       would otherwise never match its own warmed runner again. */
    if (!botInitTablesSame(&bot->builtInit, init)) {
        if (bot->warmed && bot->builtInit.count == 0 && init->count != 0) {
            WB_LOG_INFO(WB_LOG_CAT_SIM,
                    "botManager: seat %d was warmed without the table the "
                    "spawn carries; building its runner now",
                    (int)bot->playerNum);
            return false;
        }
        WB_LOG_WARN(WB_LOG_CAT_SIM,
                "botManager: bot %d parked with a different init table than "
                "the refield carries; building a fresh runner",
                (int)bot->playerNum);
        return false;
    }
    return true;
}

/* Hand one bot the recording block that is open now.
 *
 * A recording block publishes DEBUG_SESSION_DIR to every bot as it OPENS
 * (server_lifecycle.c, serverLifecycleOpenBraindbgBlock). A bot that reaches
 * the field after that publish missed it, and a brain with no session dir
 * scatters its print2 and jsonl files into the cwd instead of the block,
 * where BrainTest's session browser never finds them.
 *
 * Two kinds of bot miss it, and both come through here: one BUILT mid-round
 * (a host's Add Bot, a scenario spawn onto an empty seat) and one RESUMED
 * from a runner the countdown warmed. The warmed one missed the publish for
 * a second reason as well — its runner was parked rather than active when
 * the block opened — which is why the resume calls this and not only the
 * build. Without it a lobby-hosted round with held seats recorded a block
 * holding a .btr and a perf log and not one print2_bot*.log: every bot that
 * took the field in that round was a resume. */
static void botHandLiveSessionDir(ServerSim *sim, BotContext *bot,
                                  BYTE playerNum) {
    const char *sdir;

    if (!brainRecordIsEnabled() || bot->brain.L == NULL) {
        return;
    }
    sdir = brainRecordGetSessionDir();
    if (sdir == NULL || sdir[0] == '\0') {
        return;
    }
    botManagerSetLuaGlobalString(sim, playerNum, "DEBUG_SESSION_DIR", sdir);
    botManagerExecLua(sim, playerNum,
        "local ok,p=pcall(require,'print2'); "
        "if ok and p.reset_log then p.reset_log() end");
  /* The brain's jsonl follows it too, for a runner whose logger opened in
   * an earlier block. */
  botManagerExecLua(sim, playerNum,
        "local ok,l=pcall(require,'logger'); "
        "if ok and type(l)=='table' and l.reopen_in_session_dir then l.reopen_in_session_dir() end");
}

/* Hand a parked runner back to the seat it belongs to. The ClientSim, the
 * passive transport, the control subscription and the brain instance are all
 * still here, so this is a tank spawn and a map reload rather than a build.
 *
 * What it still has to do:
 *  - serverSimAddBot, as the full build does. Its occupied-seat branch is
 *    what fields the seat and builds the server-side tank, the man and the
 *    base timer for a fielding inside a round.
 *  - reload the bot's map. A parked ClientSim pulls no snapshots, so its copy
 *    of the world is as old as the park; this is the one expensive step left,
 *    and it is far cheaper than a VM.
 *  - destroy and recreate the bot's own tank on its ClientSim, as
 *    botManagerOnGameStart does for a round start.
 *  - put the ClientSim's prediction state back the way a fresh one has it:
 *    the predicted-tank latch off, the input history ring and its tick
 *    counters cleared, and the render-only error offset zeroed. The park
 *    left the latch set and newestInput holding the last tick of the life
 *    that ended, and the unfield zeroed the server's lastProcessedInput for
 *    the seat, so without this the first snapshot after a refield takes
 *    clientApplySnapshot's reconcile branch and replays that dead life's
 *    inputs onto the tank just built, instead of taking the first-snapshot
 *    branch. A round start gets this from clientSimApplyControl's
 *    CTRL_GAME_PHASE_LOBBY arm; a refield inside a round reaches neither
 *    that nor clientSimCreate.
 *  - nothing to the brain's tick numbers. Its own state table survives the
 *    park, so its tick counter and everything else it knows about the round
 *    carry over, and nothing is re-seeded; the BRAIN_START_ENGINE_TICK global
 *    is read only inside Brain.open, which a resumed VM does not run again.
 *  - flag isFirst. The tank genuinely is new, and the brain is handed
 *    newtank=TRUE for it the way a respawn is; without it a resumed raider
 *    would drive its new tank at the goal its previous life was chasing until
 *    it replanned. */
static bool botResumeParkedRunner(ServerSim *sim, BotContext *bot,
                                  const char *brainName, aiType ai,
                                  gameType game, bool hiddenMines, BYTE team) {
    BYTE playerNum = bot->playerNum;

    {
        ServerSimBotConfig cfg = {
            .brainPath   = bot->brainPath,
            .brainName   = brainName,
            .ai          = ai,
            .gameType    = game,
            .hiddenMines = hiddenMines,
            .teamNumber  = team,
        };
        if (!serverSimAddBot(sim, playerNum, &cfg)) {
            return false;
        }
    }

    /* Failure from here on empties the seat exactly as the full build's does,
       so the caller's re-seat path is the same either way. */
    if (!botLoadMapFromServer(bot, sim)) {
        WB_LOG_WARN(WB_LOG_CAT_SIM,
                "botManager: failed to reload the map for parked bot %d",
                (int)playerNum);
        bot->parked = false;
        bot->warmed = false;
        botTearDownRunner(sim, bot);
        serverSimRemovePlayer(sim, playerNum);
        return false;
    }

    if (MY_TANK(bot->cs) != NULL) {
        tankDestroy(clientSimGetGameSim(bot->cs), &MY_TANK(bot->cs));
        MY_TANK(bot->cs) = NULL;
    }
    tankCreate(clientSimGetGameSim(bot->cs), &MY_TANK(bot->cs));
    botLagReset(bot);

    /* Prediction state as a fresh ClientSim has it: hasPredictedTank FALSE,
       the input history ring empty and its tick counters back to 0, so the
       first snapshot on the new tank takes the first-snapshot branch rather
       than reconciling against the life that ended at the park. */
    clientStateCreate(&bot->cs->clientState);

    /* The render-only error offset belongs to that life too — the corrections
       it accumulated were measured against a tank that no longer exists. */
    bot->cs->errX     = 0.0f;
    bot->cs->errY     = 0.0f;
    bot->cs->errAngle = 0.0f;

    bot->ai = ai;
    *clientSimGetAllowComputerTanks(bot->cs) = ai;

    bot->brain.isFirst = true;

    /* The think scratch belongs to a life, not to a runner: a bot parked
       part-way to the crash kick starts its next life on nothing. */
    SDL_SetAtomicInt(&bot->abort_flag, 0);
    bot->thinkDeadlineCounter = 0;
    bot->killSite[0]          = '\0';
    bot->wasKilled            = false;
    bot->consecutiveCrashes   = 0;

    /* The think telemetry is one window: the overrun count, the calls it is a
       rate over, and the peak behind it have to describe the same stretch of
       thinking. botManagerOnGameStart resets the three together at a round
       start; a resumed runner starts its next stretch here. */
    bot->overrunCount         = 0;
    bot->thinkCount           = 0;
    bot->maxThinkMs           = 0.0;

    bot->parked = false;
    bot->warmed = false;
    bot->active = true;
    sim->botMgr.numBots++;

    /* The server's alliance matrix, for the same reason the fresh build
       takes it below: a resume is a seat coming back onto the field mid-round
       and its ClientSim's matrix is as old as the park. The seat may also
       have changed sides while it was off. */
    botManagerSyncClientAlliances(sim);

    /* And the recording block, for the same reason the fresh build takes it:
       this VM was warmed before the block opened, so it has never been told
       where the round's debug files go. */
    botHandLiveSessionDir(sim, bot, playerNum);

    WB_LOG_INFO(WB_LOG_CAT_SIM,
            "botManager: bot %d back on the field on its parked runner",
            (int)playerNum);
    return true;
}

void botManagerReleaseParkedRunner(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->parked) return;

    bot->parked = false;
    bot->warmed = false;
    botTearDownRunner(sim, bot);
    WB_LOG_INFO(WB_LOG_CAT_SIM,
            "botManager: bot %d parked runner released", (int)playerNum);
}

void botManagerReleaseParkedRunners(ServerSim *sim) {
    BYTE i;
    if (sim == NULL) return;
    for (i = 0; i < MAX_TANKS; i++) {
        botManagerReleaseParkedRunner(sim, i);
    }
}

/* The context's identity, written before a build and left alone by it: the
 * fields every later read of this bot depends on, and none of what the build
 * produces. Zeroes the rest, so a slot reused after a removal starts clean. */
static void botResetContextForBuild(ServerSim *sim, BotContext *bot,
                                    BYTE playerNum, const char *brainPath,
                                    aiType ai, const ScnTable *init) {
    memset(bot, 0, sizeof(BotContext));
    bot->sim        = sim;
    bot->playerNum  = playerNum;
    bot->ai         = ai;
    bot->controlSub = SUBSCRIBER_HANDLE_INVALID;
    if (brainPath != NULL) {
        SDL_strlcpy(bot->brainPath, brainPath, sizeof(bot->brainPath));
    }
    /* Our own copy of the caller's init table (the memset above already left
     * an empty one), so the brain and any later reload read this bot's
     * configuration and no one else's. */
    if (init != NULL) {
        bot->initTable = *init;
    }
    /* And a second copy that game.bot_init never writes, which is what a
     * round start puts initTable back to. */
    bot->addedInit = bot->initTable;
}

/* Build the three things a runner is — the ClientSim with its transport and
 * its bindings, the control subscription, and the brain instance — into a
 * context botResetContextForBuild has just prepared.
 *
 * Leaves it built but NOT active: the caller says where the runner goes,
 * onto the field (botManagerAddBot) or straight into the park
 * (botManagerWarmRunner). On failure it takes back whatever it managed to
 * build and returns false, and it never touches the roster — the seat is the
 * caller's, and the two callers want opposite things done with it. */
static bool botBuildRunner(ServerSim *sim, BotContext *bot,
                           const char *brainPath, const char *brainName,
                           aiType ai) {
    BYTE playerNum = bot->playerNum;

    /* Create the bot's ClientSim */
    bot->cs = clientSimAlloc();
    if (bot->cs == NULL) {
        return false;
    }
    clientSimCreate(bot->cs);
    clientSimSetIsBot(bot->cs, true);
    clientSimSetPlayerNum(bot->cs, playerNum);
    /* Chat send: override the default clientSimDefaultChatSend with our
     * own callback that QUEUES the chat as a pending CMD_CHAT on the
     * bot's BotJobCtx instead of calling clientSimSubmitCommand
     * directly.  The default path acquires threadsMutex inside
     * clientSimSubmitCommand, which would deadlock against the producer
     * thread (timer) that's currently holding it while waiting for the
     * worker to finish.  Stage 3 of botManagerTick drains the queue
     * serially under the held mutex. */
    clientSimSetChatSendFunc(bot->cs, botManagerQueueingChatSendCallback);

    /* Load map data from the server before tankCreate so the bot's local
     * starts/pills/bases are populated when startsGetStart() runs — without
     * starts loaded it early-returns on numStarts==0, leaving tankCreate's
     * out-params undefined. */
    if (!botLoadMapFromServer(bot, sim)) {
        WB_LOG_WARN(WB_LOG_CAT_SIM, "botManager: failed to load map for bot %d", playerNum);
        clientSimDestroy(bot->cs);
        bot->cs = NULL;
        return false;
    }

    /* Set this bot's identity (creates the tank and writes the self
     * record on the bot's local ClientSim) */
    clientSimSetupSelf(bot->cs, playerNum, brainName, 0, 0);

    /* Set AI type on the ClientSim */
    *clientSimGetAllowComputerTanks(bot->cs) = ai;

    /* Create passive transport (does NOT tick the server). Bot
     * ClientSims drive their own snapshot pull through the existing
     * bot_manager loop rather than the per-tick auto-apply, so pass
     * NULL for cs to skip the localTick snapshot-apply hook. */
    bot->transport = transportLocalCreatePassive(sim, NULL, playerNum);

    /* Bind the transport into the bot's ClientSim so client_net.h
     * send wrappers (clientSimNetSendChat in particular) actually
     * fire instead of bailing on `!cs->hasTransport`.  Mirrors the
     * field setup at the bottom of clientSimNetConnectLocalSim
     * (client_net.c:199-204) — keep this sequence in lockstep with
     * that one so the host's local ClientSim and a bot's local
     * ClientSim look identical from the sim's POV.  Without these
     * bindings, brain.sendmessage was silently dropped at the
     * clientSimNetSendChat hasTransport check — the symptom was
     * info.messages always empty on every bot. */
    bot->cs->transport      = bot->transport;
    bot->cs->hasTransport   = true;
    bot->cs->isUdpTransport = false;
    clientSimSetBoundServerSim(bot->cs, sim);
    clientSimSetLocalTransport(bot->cs, true);
    clientSimSetNetType(bot->cs, netSingle);

    /* Register this bot's ClientSim as a control-event subscriber so
     * out-of-band roster/lobby/phase state from the server reaches it
     * the same way snapshots do. Sync runs inside register and uses the
     * dispatcher's self-skip to leave the playersSetSelf record above
     * untouched. */
    /* Arm the join-replay sound guard: the synchronous sync replay inside
     * register ends with CTRL_LOBBY_SYNC_COMPLETE, which re-sets it true. */
    bot->cs->lobbySyncSettled = false;
    bot->controlSub = serverSimRegisterClientSubscriber(sim, bot->cs);

    /* Initialize the brain map (fog-of-war) */
    /* screenBrainMapCreate already called by clientSimCreate,
     * which sets brainMap to TERRAIN_UNKNOWN. The bot's sim.brainMap
     * pointer is already set. */

    if (s_noLocalBrains) {
        /* -bothostsonly: the runner is built without a brain. The seat waits
         * for a Bot Host to take it, its tank braking. */
        botNoLocalWait(bot);
        bot->builtInit = bot->initTable;
        sim->botMgr.runnerBuilds++;
        WB_LOG_INFO(WB_LOG_CAT_SIM,
                "botManager: bot %d has no brain in this process "
                "(-bothostsonly); it waits for a Bot Host", (int)playerNum);
        return true;
    }

    /* Create the Lua brain instance. debug_mode comes from the static
     * default (host-controlled): BrainTest sets it to true; the release
     * game leaves it false so brains load from stripped opt/ source.
     * The staged start tick is the game clock at creation: a bot added
     * mid-game (a Survival wave spawn) seeds its brain tick counter from
     * it rather than restarting at 0 (see BRAIN_START_ENGINE_TICK). */
    luaBrainsSetNextStartEngineTick((unsigned int)serverSimGetTick(sim));
    /* Append this slot's lobby mode and difficulty to whatever init arg
     * the caller staged (a CLI -bot-init [..] suffix, or nothing at all). */
    botManagerStageInitArg(sim, playerNum, brainPath);
    if (!luaBrainInstanceCreate(&bot->brain, brainPath, brainName,
                                bot->cs, ai, sim->botMgr.defaultDebugMode,
                                playerNum, &bot->initTable)) {
        WB_LOG_WARN(WB_LOG_CAT_SIM, "botManager: failed to create brain for bot %d", playerNum);
        serverSimUnregisterSubscriber(sim, bot->controlSub);
        bot->controlSub = SUBSCRIBER_HANDLE_INVALID;
        /* Transport ownership moved to bot->cs (see binding above);
         * clientSimDestroy will tear it down via cs->transport. */
        clientSimDestroy(bot->cs);
        bot->cs = NULL;
        /* clientSimDestroy freed the context through the ClientSim, so the
         * copy here names memory that has gone. */
        memset(&bot->transport, 0, sizeof(bot->transport));
        return false;
    }

    /* Stash BotContext* in lua_getextraspace so the count hook and
     * cpf_/wsim_/NA bindings can recover bot->abort_flag and
     * bot->thinkDeadlineCounter from a bare lua_State without per-
     * binding plumbing. Set exactly once here. */
    botRunnerWireBrain(bot);

    /* The table this VM came into the world reading, kept apart from the
       live one so a later game.bot_init cannot move the park key out from
       under the next fielding of the same seat. Written here because this is
       the one place a VM is created, and read only by the park test. */
    bot->builtInit = bot->initTable;
    sim->botMgr.runnerBuilds++;
    return true;
}

bool botManagerWarmRunner(ServerSim *sim, BYTE playerNum,
                          const char *brainPath, const char *brainName,
                          aiType ai, const ScnTable *init) {
    BotContext *bot;

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    if (brainPath == NULL || brainPath[0] == '\0') return false;

    bot = &sim->botMgr.bots[playerNum];
    /* Already has a runner, on the field or parked — nothing to build. */
    if (bot->active || bot->parked) return false;
    /* -bothostsonly: a runner here has no brain to warm. */
    if (s_noLocalBrains) return false;

    /* Built with the seat's own table, which is the template's, so a spawn
       naming this seat with that table or with none of its own matches and
       resumes. A spawn carrying a different one still rebuilds, which is what
       a script handing the same seat two tables costs. */
    botResetContextForBuild(sim, bot, playerNum, brainPath, ai, init);
    if (!botBuildRunner(sim, bot, brainPath, brainName, ai)) {
        WB_LOG_WARN(WB_LOG_CAT_SIM,
                "botManager: could not warm a runner for seat %d on brain '%s'",
                (int)playerNum, brainPath);
        return false;
    }

    /* Parked exactly as an unfielded seat's runner is, so the fielding that
     * takes it back is the ordinary resume and not a case of its own. Marked
     * warmed as well, so a spawn carrying an init table onto a seat whose
     * template gave it none reads as this runner having been built before
     * there was a table rather than as the seat's table changing. */
    bot->parked = true;
    bot->warmed = true;
    WB_LOG_INFO(WB_LOG_CAT_SIM,
            "botManager: seat %d warmed on brain '%s'",
            (int)playerNum, brainName);
    return true;
}

bool botManagerAddBot(ServerSim *sim, BYTE playerNum,
                      const char *brainPath, const char *brainName,
                      aiType ai, gameType game, bool hiddenMines,
                      BYTE team, const ScnTable *init) {
    BotContext *bot;

    if (sim == NULL || playerNum >= MAX_TANKS) {
        return false;
    }

    bot = &sim->botMgr.bots[playerNum];
    /* A seat whose runner was parked across an unfielding takes it back,
       which is what a wave transition costs instead of a ClientSim, a
       subscriber registration and a brain VM per seat. A runner built on
       another brain or another configuration cannot serve this spawn, so it
       goes and the build below runs. */
    if (bot->parked) {
        if (botParkedRunnerMatches(bot, brainPath, init)) {
            return botResumeParkedRunner(sim, bot, brainName, ai, game,
                                         hiddenMines, team);
        }
        botManagerReleaseParkedRunner(sim, playerNum);
    }
    if (bot->active) {
        botManagerRemoveBot(sim, playerNum);
    }

    botResetContextForBuild(sim, bot, playerNum, brainPath, ai, init);

    {
        /* The team goes in with the rest of the config rather than being
         * written onto the slot afterwards: serverSimAddBot writes it and
         * then picks the slot's start from it, clustering the new bot near
         * its team's reservations. A team set after that call has already
         * missed the pick. */
        ServerSimBotConfig cfg = {
            .brainPath   = bot->brainPath,
            .brainName   = brainName,
            .ai          = ai,
            .gameType    = game,
            .hiddenMines = hiddenMines,
            .teamNumber  = team,
        };
        if (!serverSimAddBot(sim, playerNum, &cfg)) {
            return false;
        }
    }

    /* An add that gets part-way and then fails takes the seat with it, which
       is the contract scenarioAddBotInSeat's re-seat path is written against.
       The build takes back its own allocations; the roster is this call's. */
    if (!botBuildRunner(sim, bot, brainPath, brainName, ai)) {
        serverSimRemovePlayer(sim, playerNum);
        /* Taking a seat does not set hadPlayersEver (only a human player
           seen by serverSimCheckAutoClose does), so there is nothing to put
           back here: a server whose bots all fail to build (an unreadable
           brain) does not close under -autoclose, or rotate under
           -maprotate, with nobody having connected. The unit test
           autoclose_failed_bot_add_leaves_check_armed checks this. */
        return false;
    }

    bot->active = true;
    sim->botMgr.numBots++;

    /* The server's alliance matrix into the ClientSim this add just built.
     *
     * A bot decides who is an enemy from its OWN client-side players object,
     * not from the server's, and the two only meet where something copies
     * one into the other. At a round start that is
     * serverSimReapplyTeamAlliances, which ends in this same call — but a
     * bot born MID-ROUND (a scenario wave fielding a held seat, a host's Add
     * Bot during play) is built long after the last one, and nothing else
     * fills its matrix in.
     *
     * The subscriber replay does not: it hands the new ClientSim one
     * CTRL_PLAYER_JOIN per player carrying that player's allies, and
     * playersSetPlayer (players.c, the `iMyPlayerNum == iPlayerNum` branch)
     * stores only the location for the client's OWN slot — the row a bot
     * reads to answer "who is on my side" is the one row the replay cannot
     * write. A wave attacker therefore came ashore believing it was allied
     * with nobody, and shot its own team's tanks and the pillboxes they had
     * built.
     *
     * Every active bot rather than this one alone, which is what the round
     * start does too: the matrix is the server's either way, so a bot
     * already holding it is written the same bits back. */
    botManagerSyncClientAlliances(sim);

    botHandLiveSessionDir(sim, bot, playerNum);

    WB_LOG_INFO(WB_LOG_CAT_SIM, "botManager: bot %d started with brain '%s'",
            playerNum, brainName);
    return true;
}

/* The snapshot's EXPLOSION and TK_EXPLOSION events add an explosion or a
 * fireball to the ClientSim, for drawing. A player's ClientSim ages them
 * away in clientUiOnTick, but nothing runs a display tick for a bot's
 * ClientSim, so the two lists only grew: about 460 explosions a minute with
 * 8 bots, each one a malloc that stayed until the round ended. Nothing reads
 * the lists for a bot (the brain's world comes from the snapshot and the
 * brain map; BrainTest draws its own GameSim), so drop them after each sync
 * rather than animate them. tkExplosionUpdate is not the way: it also
 * changes the ClientSim's map (trees, craters) as a fireball moves. */
static void botDropDisplayExplosions(ClientSim *cs) {
    GameSim *bgs = clientSimGetGameSim(cs);
    explosionsDestroy(&bgs->expl);
    tkExplosionDestroy(&bgs->tankExplosions);
}

/* Per-bot snapshot pull + ClientSim sync + brain-map refresh, run on
 * the worker thread. Reads the ServerSim (immutable during the brain
 * phase — serverSimTick already ran and inputs aren't applied until
 * Stage 3) and the shared game map read-only; writes only this bot's
 * own job buffers and ClientSim, so it parallelises safely across the
 * pool. Always returns true now (even for a dead tank): the dead tank still
 * gets a think (with info.dead set) so the brain can reset for respawn, and
 * runBotThinkJobImpl drops its output so no input is sent. */
static bool botSyncSnapshotForJob(BotJobCtx *j) {
    BotContext *bot = j->bot;
    ServerSim *sim  = j->sim;
    GameSim *gs     = serverSimGetGameSim(sim);
    struct BotLagState *lag = botLagState(bot);
    BotLagFrame *lagCur  = NULL;
    BotLagFrame *lagSeen = NULL;

    bot->transport.getSnapshot(bot->transport.ctx, bot->playerNum,
                               &j->hdr, j->tanks, MAX_TANKS,
                               j->shells, MAX_SNAPSHOT_SHELLS,
                               j->tkExplosions, MAX_SNAPSHOT_TK_EXPLOSIONS,
                               j->bases, MAX_SNAPSHOT_BASES,
                               j->pills, MAX_SNAPSHOT_PILLS,
                               j->events, MAX_SNAPSHOT_EVENTS);

    if (lag != NULL) {
        /* -brain-lag-ms: this frame's snapshot goes into the ring as "sent",
         * and the bot reads the one sent s_brainLagDown frames ago (the
         * oldest it has, for the first frames of a round). */
        uint32_t back = (lag->captured < (uint32_t)s_brainLagDown)
                            ? lag->captured : (uint32_t)s_brainLagDown;
        lagCur  = &lag->frames[lag->captured % BOT_LAG_RING];
        lagSeen = &lag->frames[(lag->captured - back) % BOT_LAG_RING];
        lagCur->hdr = j->hdr;
        memcpy(lagCur->tanks, j->tanks, sizeof(j->tanks));
        memcpy(lagCur->shells, j->shells, sizeof(j->shells));
        memcpy(lagCur->tkExplosions, j->tkExplosions, sizeof(j->tkExplosions));
        memcpy(lagCur->bases, j->bases, sizeof(j->bases));
        memcpy(lagCur->pills, j->pills, sizeof(j->pills));
        memcpy(lagCur->events, j->events, sizeof(j->events));
        if (lagSeen != lagCur) {
            j->hdr = lagSeen->hdr;
            memcpy(j->tanks, lagSeen->tanks, sizeof(j->tanks));
            memcpy(j->shells, lagSeen->shells, sizeof(j->shells));
            memcpy(j->tkExplosions, lagSeen->tkExplosions, sizeof(j->tkExplosions));
            memcpy(j->bases, lagSeen->bases, sizeof(j->bases));
            memcpy(j->pills, lagSeen->pills, sizeof(j->pills));
            memcpy(j->events, lagSeen->events, sizeof(j->events));
        }
        bot->cs->brainPingMs = (uint16_t)s_brainLagMs;
    }

    clientSimSyncFromSnapshot(bot->cs, &j->hdr,
                              j->tanks, j->hdr.tankCount,
                              j->shells, j->hdr.shellCount,
                              j->tkExplosions, j->hdr.tkExplosionCount,
                              j->bases, j->hdr.baseCount,
                              j->pills, j->hdr.pillCount,
                              j->events, j->hdr.reliableEventCount,
                              bot->playerNum);

    if (lag != NULL && lag->captured > 0) {
        /* Put back the brain map as the server's terrain left it last frame,
         * so the refresh in botRunnerPrepareThink builds on the live map,
         * not the late one. */
        memcpy(clientSimGetBrainMap(bot->cs),
               lag->frames[(lag->captured - 1) % BOT_LAG_RING].brainMap,
               sizeof(lagCur->brainMap));
    }

    /* The tank's modifiers come from the ServerSim, which is immutable
     * during the brain phase. */
    {
        TankModifiers mods;
        memset(&mods, 0, sizeof(mods));
        if (bot->playerNum < MAX_TANKS && gs->tanks[bot->playerNum] != NULL) {
            tankGetModifiers(gs->tanks[bot->playerNum], &mods);
        }
        botRunnerPrepareThink(bot, gs, &mods);
    }
    if (lag != NULL) {
        /* Keep this frame's map, and show the brain the one as old as the
         * snapshot it read. */
        memcpy(lagCur->brainMap, clientSimGetBrainMap(bot->cs),
               sizeof(lagCur->brainMap));
        memcpy(clientSimGetBrainMap(bot->cs), lagSeen->brainMap,
               sizeof(lagSeen->brainMap));
        lag->captured++;
    }
    return true;
}

void botRunnerPrepareThink(BotContext *bot, GameSim *world,
                           const TankModifiers *mods) {
    botDropDisplayExplosions(bot->cs);

    if (bot->ai == aiFull && bot->brain.isFirst) {
        /* Full map on first tick */
        screenBrainMapFillFromMap(bot->cs, &world->mp, &world->mns);
    }
    botUpdateBrainMap(bot, world);

    /* Hand the pathfinder this tank's acceleration modifier and the game's
     * rules before the think, so cpf_predict_stop brakes at the rate the
     * engine will and the shot simulator flies the shell the engine will
     * fire, rather than the classic ones. */
    if (bot->brain.pathfinder != NULL) {
        brainPathfinderSetAccelPct(bot->brain.pathfinder, mods->accel);
        brainPathfinderSetMoveRules(bot->brain.pathfinder,
                                    world->rules.tank_brake_rate,
                                    world->rules.tank_decel_rate,
                                    world->rules.tank_min_move);
        brainPathfinderSetShellRules(bot->brain.pathfinder,
                                     world->rules.shell_life,
                                     world->rules.shell_speed,
                                     world->rules.shell_start_add,
                                     world->rules.gunsight_max);
        brainPathfinderSetShotRules(bot->brain.pathfinder,
                                    world->rules.pill_fire_length,
                                    world->rules.tank_hit_radius);
    }

    /* NOTE: dead tanks (waiting to respawn) used to skip the think entirely.
     * We now still run the think so the brain can reset its own state for a
     * clean respawn. brainDataMakeInfo sets info.dead, the brain early-returns
     * without acting, and runBotThinkJobImpl drops the output (no input sent
     * for a dead tank). So this no longer early-returns on death. */

    /* Reset key state before brain runs */
    *clientSimGetBrainHoldKeys(bot->cs) = 0;
    *clientSimGetBrainTapKeys(bot->cs) = 0;
    {
        BuildInfo **bi = clientSimGetBrainBuildInfo(bot->cs);
        if (*bi != NULL) {
            (*bi)->action = 0;
        }
    }
}

/* Run brain.think for the bot, with the count hook already armed and
 * a deadline already populated by the wrapper. Single return point in
 * the wrapper guarantees the hook is uninstalled regardless of which
 * exit path this function takes. */
static void runBotThinkJobImpl(BotJobCtx *j, BotContext *bot, Uint64 t0,
                               uint32_t tick) {
    bool ok = luaBrainInstanceTick(&bot->brain);
    Uint64 t1 = SDL_GetPerformanceCounter();

    bot->lastThinkMs = (double)(t1 - t0) * 1000.0
                       / (double)SDL_GetPerformanceFrequency();
    /* Per-think telemetry, recorded for every think (including the abort
     * path below — lastThinkMs is the real wall-clock spent either way).
     * This bot's worker is the sole writer of these fields; the producer
     * reads them at /info time under the pool's done-semaphore acquire,
     * the same visibility model as lastThinkMs. */
    bot->thinkCount++;
    if (bot->lastThinkMs > bot->maxThinkMs) {
        bot->maxThinkMs = bot->lastThinkMs;
    }

    if (!ok) {
        /* Two failure modes:
         *   1. Budget abort (brain.wasKilled + atomic abort flag set
         *      by brainBudgetHook). Recoverable. brain.wasKilled
         *      signals the bot next tick so it can self-throttle.
         *      Does NOT count against the crash-streak — slow ticks
         *      aren't bugs, they're throttle signals.
         *   2. Real Lua error in brain.think(). A single error skips
         *      this tick — most are transient (one bad pill-take
         *      config, a rare race) and the bot recovers next frame.
         *      braincore.c writes a rate-limited crash file with the
         *      full traceback.
         *      We count consecutive Lua errors; once we hit
         *      BOT_CRASH_KICK_THRESHOLD in a row (= 2 s at 50 Hz of
         *      uninterrupted crashing), the brain is unrecoverable
         *      and we set needRemove for the producer phase to kick
         *      with a network broadcast.  A single successful tick
         *      resets the streak. */
        if (bot->brain.wasKilled &&
            SDL_GetAtomicInt(&bot->abort_flag) != 0) {
            j->wasKilled = true;
        } else {
            bot->consecutiveCrashes++;
            if (!s_slowMoDebug &&
                bot->consecutiveCrashes >= BOT_CRASH_KICK_THRESHOLD) {
                /* Producer broadcasts + removes — never call
                 * botManagerRemoveBot or serverSimPublishControl
                 * from a worker thread. Suppressed in slow-mo debug so a
                 * crashing bot stays put for inspection. */
                j->needRemove = true;
            }
        }
        /* Skip this tick. j->hasInput stays false → no input packet
         * built → bot is idle this frame but still in the roster. */
        return;
    }

    /* Successful tick — clear the crash streak so a flaky brain that
     * recovers between crashes never trips the kick threshold. */
    bot->consecutiveCrashes = 0;

    /* Dead-tick: the think ran only so the brain could reset its own state.
     * A dead tank can't act, so drop the output entirely — build no input
     * packet (j->hasInput stays false → producer sends nothing this frame). */
    if (bot->brain.bInfo.dead) {
        return;
    }

    if (MY_TANK(bot->cs) != NULL) {
        MY_TANK(bot->cs)->newTank = FALSE;
    }

    /* Build both InputPackets into per-bot scratch — packets are
     * thread-local to this ctx so two workers cannot collide. */
    bool firstIsGame = (tick % 2) == 0;
    /* -brain-lag-ms: number the inputs for the half-steps they will land
     * on, s_brainLagUp frames on (two half-steps a frame, so the parity is
     * the same). No change when the option is off. */
    uint32_t sendTick = tick;
    if (bot->lag != NULL) {
        sendTick += 2u * (uint32_t)s_brainLagUp;
    }
    clientBuildInputPacket(bot->cs, &j->pkt1, 0, FALSE, FALSE,
                             TRUE, firstIsGame, bot->playerNum,
                             sendTick);
    clientBuildInputPacket(bot->cs, &j->pkt2, 0, FALSE, FALSE,
                             TRUE, !firstIsGame, bot->playerNum,
                             sendTick + 1);
    if (bot->lag != NULL) {
        /* As a UDP client does: stamp the view age and the ping, then
         * predict the own tank over both inputs, in tick order, so the
         * next think sees it where these inputs will put it. The next
         * snapshot's reconcile replays whatever the server has not yet
         * applied. */
        InputPacket *pk[2];
        int n;
        pk[0] = &j->pkt1;
        pk[1] = &j->pkt2;
        for (n = 0; n < 2; n++) {
            pk[n]->viewTick = clientSimGetViewTick(bot->cs);
            pk[n]->pingMs   = (uint16_t)s_brainLagMs;
            if ((pk[n]->tick % 2) == 1) {
                clientSimKeysTick(bot->cs, pk[n]);
            } else {
                clientSimGameTick(bot->cs, pk[n], TRUE);
            }
        }
    }
    j->hasInput = true;
}

void botRunnerThink(BotJobCtx *j, double targetMs, uint32_t tick) {
    BotContext *bot = j->bot;

    /* Compute this bot's absolute deadline and arm the count hook
     * before the tick. Capturing t0 here (after the pre-think hook)
     * means lastThinkMs measures only the brain work itself. */
    Uint64 t0   = SDL_GetPerformanceCounter();
    Uint64 freq = SDL_GetPerformanceFrequency();
    bot->thinkDeadlineCounter =
        t0 + (Uint64)(targetMs * (double)freq / 1000.0);
    bot->killByModel = 0;
    /* Think-start gap measure (log only): t0 on the real us clock and this
     * thread's CPU time at t0. */
    double gapT0Us  = (double)t0 / (double)freq * 1000000.0;
    double gapCpu0  = brainThreadCpuUs();

    /* Install for brain.think() only — brain.open() (one-time init,
     * called from luaBrainInstanceCreate) is allowed to be unbounded. */
#if BRAIN_BUDGET_ENFORCE
    if (bot->brain.L != NULL && !s_mcNoHook) {
        lua_sethook(bot->brain.L, brainBudgetHook, LUA_MASKCOUNT, 1000);
    }
#endif

    /* Model clock study and -brain-model-clock (bot pool only: a Bot Host
     * never turns g_brainUnitsOn on, so this is inert there). The bot's
     * slot is its playerNum. */
    int botIndex = (int)bot->playerNum;
    uint64_t mcCpu0 = 0;
    int mcGc0 = 0;
    if (g_brainUnitsOn) {
        memset(g_brainUnits, 0, sizeof(g_brainUnits));
        t_buHookFires = 0;
        if (bot->brain.L != NULL) mcGc0 = lua_gc(bot->brain.L, LUA_GCCOUNT, 0);
        t_mcDead = bot->brain.bInfo.dead ? 1 : 0;
        if (g_modelClockOn) {
            t_mcBaseNs = (bot->mcEndNs > s_mcIdleNs) ? bot->mcEndNs : s_mcIdleNs;
            t_mcInThink = 1;
#if BRAIN_BUDGET_ENFORCE
            /* -brain-model-kill: watch the units for the limit (only
             * with the budget hook on; it is what raises the kill). */
            if (s_mcKillNs != 0 && bot->brain.L != NULL && !s_mcNoHook) {
                t_mcAccPs = 0;   /* units only; the fixed share is botMcFixedSoFarPs */
                t_mcKillL = bot->brain.L;
                if (t_mcSafeN < 0) botMcSafeInit(t_mcKillL);
                g_buKillArmed = 1;
                if (botManagerModelKillDue(botMcPsToNs(t_mcAccPs), s_mcKillNs)) {
                    botMcKillReached();
                }
            }
#endif
        }
        mcCpu0 = botMcThreadCpu();
    }

    /* The kill deadline in brainClockUs units, for the brain's own slicer
     * (brain.deadline_us): the real deadline above, or with the model clock
     * the think's model start plus its model kill limit (the target when the
     * model kill is off). Also the last think's Lua return time and the C
     * time after it (brain.last_ret_us / last_post_us). */
    {
        double dlUs;
        if (g_modelClockOn && g_brainUnitsOn) {
            uint64_t lim = s_mcKillNs != 0 ? s_mcKillNs
                                           : (uint64_t)(s_mcTargetMs * 1000000.0);
            dlUs = (double)(t_mcBaseNs + lim) / 1000.0;
        } else {
            dlUs = (double)bot->thinkDeadlineCounter / (double)freq * 1000000.0;
        }
        luaBrainSetDeadline(&bot->brain, dlUs, bot->lastRetUs, bot->lastPostUs);
        luaBrainSetGap(&bot->brain, &bot->lastGap);
    }
    double callUs0 = brainClockUs();

    runBotThinkJobImpl(j, bot, t0, tick);

    /* The gap parts of this think, for the next one (brain.gap_*). Stamps
     * from before this think's t0 belong to another think: not valid. */
    {
        LuaBrainGap *g = &bot->lastGap;
        double cu = brainCoreLastCallRealUs();
        memset(g, 0, sizeof(*g));
        if (cu >= gapT0Us && bot->brain.gapEnterUs >= gapT0Us &&
            bot->brain.gapMapUs >= bot->brain.gapInfoUs && cu >= bot->brain.gapMapUs) {
            double cc = brainCoreLastCallCpuUs();
            g->preUs  = bot->brain.gapEnterUs - gapT0Us;
            g->infoUs = bot->brain.gapInfoUs - bot->brain.gapEnterUs;
            g->mapUs  = bot->brain.gapMapUs - bot->brain.gapInfoUs;
            g->pushUs = cu - bot->brain.gapMapUs;
            g->wallUs = cu - gapT0Us;
            g->cpuUs  = (gapCpu0 >= 0.0 && cc >= gapCpu0) ? cc - gapCpu0 : -1.0;
            g->callUs = cu;
            g->valid  = 1;
        }
        g->coast = bot->brain.pathfinder != NULL
                       ? brainPathfinderCoastalBuilds(bot->brain.pathfinder) : 0;
    }

    /* Measured before the model clock leaves the think, so both ends are on
     * the same clock as brain.deadline_us. A return time from before this
     * think is another think's on this thread (no Lua call ran): none. */
    bot->lastRetUs = brainCoreLastReturnUs();
    if (bot->lastRetUs < callUs0) {
        bot->lastRetUs = 0;
        bot->lastPostUs = 0;
    } else {
        bot->lastPostUs = brainClockUs() - bot->lastRetUs;
        if (bot->lastPostUs < 0) bot->lastPostUs = 0;
    }

    if (g_brainUnitsOn) {
        uint64_t mns = botMcModelNs(g_brainUnits, t_mcDead);
        if (g_modelClockOn) {
            t_mcInThink = 0;
            g_buKillArmed = 0;
            t_mcKillL = NULL;
            bot->mcEndNs = t_mcBaseNs + mns;
            bot->mcLastModelMs = (double)mns / 1000000.0;
        }
        if (botIndex >= 0 && botIndex < MAX_TANKS) {
            s_mc[botIndex].dead = t_mcDead;
            s_mc[botIndex].modelNs = mns;
        }
    }

    if (g_brainUnitsOn && botIndex >= 0 && botIndex < MAX_TANKS) {
        BotModelClockRec *r = &s_mc[botIndex];
        r->cpu = botMcThreadCpu() - mcCpu0;
        r->wallMs = bot->lastThinkMs;
        r->hook = t_buHookFires;
        r->gcKb = (bot->brain.L != NULL) ? lua_gc(bot->brain.L, LUA_GCCOUNT, 0) - mcGc0 : 0;
        memcpy(r->u, g_brainUnits, sizeof(r->u));
        r->valid = 1;
    }

    /* Single uninstall point. Leaking the hook into the next tick would
     * fire against a stale deadline and abort spuriously, so this must
     * run on the success path AND the error/budget-kill path. */
#if BRAIN_BUDGET_ENFORCE
    if (bot->brain.L != NULL) {
        lua_sethook(bot->brain.L, NULL, 0, 0);
    }
#endif
}

void botRunnerBeginTick(BotContext *bot, double targetMs, int pinTier,
                        int hostTier) {
    /* wasKilled is a one-tick edge signal: pass the persisted flag
     * from the previous tick, then reset so it does not stick. The
     * worker may set bot->wasKilled = true again if the count hook
     * fires this tick. */
    /* -brain-model-clock: the brain sees model times (bot pool only;
     * g_modelClockOn is never on in a Bot Host). */
    luaBrainSetTickInputs(&bot->brain,
                          g_modelClockOn ? bot->mcLastModelMs : bot->lastThinkMs,
                          g_modelClockOn ? s_mcTargetMs : targetMs,
                          bot->wasKilled, pinTier, hostTier);
    bot->wasKilled = false;
    /* Clean abort flag so the worker starts each tick unflagged.
     * Atomic store pairs with the worker's atomic load on the
     * other side of the pool's release/acquire on dispatch. */
    SDL_SetAtomicInt(&bot->abort_flag, 0);
}

double botRunnerTargetMs(double serialMsEwma, int runners, int activeBots) {
    return botRunnerTargetMsReserve(serialMsEwma, kReservedSimMs, runners,
                                    activeBots);
}

double botRunnerTargetMsReserve(double serialMsEwma, double reservedSimMs,
                                int runners, int activeBots) {
    if (s_slowMoDebug) {
        return BOT_SLOWMO_BUDGET_MS;
    }
    if (activeBots <= 0) {
        return kTickMs;
    }
    double brainBudget = kTickMs - serialMsEwma - reservedSimMs - kSafetyMs;
    if (brainBudget < 1.0) {
        brainBudget = 1.0;
    }
    double perBot = brainBudget * (double)runners / (double)activeBots;
    if (perBot > brainBudget) {
        perBot = brainBudget;
    }
    return perBot;
}

int botRunnerRunnersKeepOne(int runners) {
    return runners > 1 ? runners - 1 : 1;
}

double botRunnerEwma(double prev, double sample) {
    if (prev <= 0.0) return sample;
    return 0.1 * sample + 0.9 * prev;
}

/* A bot's frame while the bots are paused (botMgr.paused). The sync before
 * this has already cleared the brain keys and the build order, so nothing
 * the brain asked for last frame carries over. The brain is not run, and no
 * budget hook is armed, so the bot cannot be budget-killed; lastThinkMs and
 * the think count stay as they were, so the resume starts from the last
 * real think and has no backlog of time to make up. The tank is sent a
 * brake-only input: an empty frame would make the server repeat the last
 * held buttons and keep the tank driving and turning. A brake never fires,
 * lays a mine or builds, and the builder does what the engine does with no
 * orders. */
void botRunnerBrakeInput(BotJobCtx *j, uint32_t tick) {
    BotContext *bot = j->bot;
    /* A dead tank gets no input, as in the normal job: it cannot act. The
     * normal job clears newTank after a think, so the brain sees a respawn
     * once. No think runs here, so newTank is left for the first think
     * after the resume to see. */
    if (bot == NULL || bot->cs == NULL || MY_TANK(bot->cs) == NULL ||
        tankGetDeathWait(&MY_TANK(bot->cs)) > 0) {
        return;
    }
    {
        /* No build order the brain gave last frame carries over. */
        BuildInfo **bi = clientSimGetBrainBuildInfo(bot->cs);
        if (*bi != NULL) (*bi)->action = 0;
    }
    unsigned long hold = 0;
    setkey(hold, KEY_slower);
    *clientSimGetBrainHoldKeys(bot->cs) = (uint32_t)hold;
    *clientSimGetBrainTapKeys(bot->cs) = 0;
    bool firstIsGame = (tick % 2) == 0;
    clientBuildInputPacket(bot->cs, &j->pkt1, 0, FALSE, FALSE,
                             TRUE, firstIsGame, bot->playerNum, tick);
    clientBuildInputPacket(bot->cs, &j->pkt2, 0, FALSE, FALSE,
                             TRUE, !firstIsGame, bot->playerNum, tick + 1);
    *clientSimGetBrainHoldKeys(bot->cs) = 0;
    j->hasInput = true;
}

static void runBotPausedJob(BotJobCtx *j, BotContext *bot) {
    (void)bot;
    botRunnerBrakeInput(j, serverSimGetTick(j->sim));
}

static void runBotThinkJob(int botIndex, void *userData) {
    ServerSim *sim = (ServerSim *)userData;
    BotJobCtx *j = &sim->botMgr.jobs[botIndex];
    BotContext *bot = j->bot;

    /* Pull this bot's snapshot, sync its ClientSim, and refresh its
     * brain map — formerly serial Stage-1 work, now parallelised here.
     * A dead bot (respawn wait) syncs state but skips the think. Runs
     * before t0/hook so its cost lands in the brain-phase wall-clock,
     * not the per-bot think deadline (lastThinkMs stays brain-only). */
    if (!botSyncSnapshotForJob(j)) {
        return;
    }

    /* Read once: the flag only changes on the producer thread between
     * ticks, under the server mutex. */
    if (sim->botMgr.paused) {
        if (j->poolJson) { free(j->poolJson); j->poolJson = NULL; }
        runBotPausedJob(j, bot);
        return;
    }

    /* Optional pre-think hook (BrainTest viz). NULL in WinBoloDS.
     * Set once at host init and never modified after, so reading the
     * function pointer here from a worker thread is safe. */
    if (sim->botMgr.preThinkHook) sim->botMgr.preThinkHook(botIndex);

    botRunnerThink(j, sim->botMgr.lastTargetMs, serverSimGetTick(sim));

    /* Pool-JSON prefetch (parallel): when the recorder will want this
     * bot's pool breakdown this tick, build it HERE on the worker — the
     * serialization measured 2-3 ms per bot, which is >1 tick budget in
     * aggregate when done serially in brainRecordTick, but disappears
     * into the worker fan-out. Runs after the budget hook is disarmed so
     * it can neither be budget-killed nor count against lastThinkMs.
     * Skipped after a budget kill (partial brain state); the recorder
     * falls back to its inline eval. Producer moves the string to
     * brain_record in stage 3. */
    if (j->poolJson) { free(j->poolJson); j->poolJson = NULL; }
    if (!j->wasKilled && brainRecordPoolCaptureWanted(sim, bot->playerNum)) {
        uint64_t _tp0 = SDL_GetPerformanceCounter();
        j->poolJson = botManagerEvalLuaString(sim, bot->playerNum,
                          brainRecordPoolExpr());
        brainRecordAddPoolEvalMs(bot->playerNum,
            (double)(SDL_GetPerformanceCounter() - _tp0) * 1000.0
            / (double)SDL_GetPerformanceFrequency());
    }

    /* With more bots than runners, a queued bot would wait behind this
     * GC; the tick runs it after all thinks instead (runBotGcJob). */
    if (!sim->botMgr.deferGc) {
        botRunnerCollectGarbage(bot);
    }

    if (sim->botMgr.preThinkHook) sim->botMgr.preThinkHook(-1);
}

/* The after-think GC of one bot, run after every think of the frame (bots >
 * runners). Its window ends at the frame deadline, and is never longer than
 * a think target from when it starts, as the in-job GC window was never
 * longer than the bot's target; brainGcAfterThink keeps its own margin and
 * its forced-collection rules. */
static void runBotGcJob(int botIndex, void *userData) {
    ServerSim *sim = (ServerSim *)userData;
    BotContext *bot = sim->botMgr.jobs[botIndex].bot;
    if (bot == NULL || bot->brain.L == NULL || !bot->brain.running) return;
    Uint64 now = SDL_GetPerformanceCounter();
    Uint64 cap = now + (Uint64)(sim->botMgr.lastTargetMs *
                                (double)SDL_GetPerformanceFrequency() / 1000.0);
    Uint64 deadline = sim->botMgr.gcDeadlineCounter;
    if (cap < deadline) deadline = cap;
    brainGcAfterThink(bot->brain.L, deadline, (int)bot->playerNum, NULL);
}

void botRunnerCollectGarbage(BotContext *bot) {
    /* Lua collection in the time this bot has left before its think
     * deadline (brain_gc.c), for a brain that asked for it. After the think
     * and after the pool capture, so it is never in lastThinkMs and never
     * under the budget hook; it ends BRAIN_GC_MARGIN_MS before the deadline,
     * so the bot's share of the tick is not made longer. */
    if (bot->brain.L != NULL && bot->brain.running) {
        brainGcAfterThink(bot->brain.L, bot->thinkDeadlineCounter,
                          (int)bot->playerNum, NULL);
    }
}

/* The bot-comms debug log's flush and close (defined beside botMsgDebugLog). */
static void botMsgDebugLogFlush(void);
static void botMsgDebugLogClose(void);

void botManagerTick(ServerSim *sim, aiType ai) {
    int activeCount = 0;

    if (sim == NULL) return;

    /* Apply any pending thread-pool resize from the BrainTest panel.
     * Lands here, before dispatch, so the pool destroy/create gap is
     * always between ticks — never mid-flight. */
    applyPendingThreadResize(sim);

    /* Capture the start of the serial setup stage. The EWMA of serial
     * cost is (brainStart - setupStart) + (sendEnd - brainEnd), i.e.
     * everything inside this function that is not the dispatched
     * brain-think stage. */
    Uint64 setupStart = SDL_GetPerformanceCounter();

    GameSim *gs = serverSimGetGameSim(sim);

    /* ---- Stage 1: select active bots (serial, cheap) ----
     * Only decide which bots tick this frame. The heavy per-bot work —
     * snapshot pull, ClientSim sync, and brain-map refresh — used to run
     * here on the producer thread and dominated the serial budget; it
     * now runs inside the worker job (botSyncSnapshotForJob), so it
     * parallelises across the pool instead of draining the 20ms tick.
     *
     * One consequence: the dead-bot (respawn-wait) skip moved into the
     * worker, because it reads ClientSim state that only exists after
     * the sync. So a respawning bot is briefly counted in activeCount
     * here (diluting the per-bot budget for the few ticks it's dead),
     * but its worker early-returns before the think, so it costs no
     * brain time. */
    for (BYTE i = 0; i < MAX_TANKS; i++) {
        BotContext *bot = &sim->botMgr.bots[i];
        if (!bot->active) continue;
        /* This runs once each frame of a running game that is not paused:
         * the time a seat waits for a Bot Host (botManagerWaitedTooLong).
         * Not while the AI players are paused either. */
        if (bot->waitHost && !sim->botMgr.paused &&
            bot->waitHostFrames < UINT32_MAX) {
            bot->waitHostFrames++;
        }
        if (gs->tanks[i] == NULL) continue;
        /* A seat whose brain runs on a Bot Host thinks there, and a held
         * seat has no brain to think with. Neither takes a share of the
         * budget. */
        if (bot->remote || bot->held) continue;

        BotJobCtx *j = &sim->botMgr.jobs[i];
        j->bot = bot;
        j->sim = sim;
        j->needRemove = false;
        j->hasInput   = false;
        j->wasKilled  = false;
        j->pendingCmdCount = 0;
        j->pendingOrderStatusCount = 0;
        j->pendingInternalMsgCount = 0;

        sim->botMgr.jobIndices[activeCount++] = i;
    }

    /* Compute this tick's per-bot brain budget once, before dispatch.
     * Saved into sim->botMgr.lastTargetMs so the input-send overrun check
     * below (and any future server info command) reads the same value
     * the brains were given. */
    sim->botMgr.lastTargetMs = botLivePerBotTargetMs(sim, activeCount);
    sim->botMgr.lastReserveMs = botManagerGetSimReserveMs(sim);
    botMcInit();
    if (g_modelClockOn) {
        /* Model time: the brain plans on the profile's host. The real
         * lastTargetMs (the slow-mo 1000 ms) still drives the watchdog. */
        s_mcIdleNs   = (uint64_t)serverSimGetTick(sim) * 20000000ull;
        s_mcTargetMs = botMcTargetMs(activeCount);
        s_mcKillNs   = botManagerGetModelKillOn()
                       ? botManagerModelKillLimitNs(s_mcTargetMs) : 0;
        /* A model target at or below the fixed think cost: an alive think
         * of a typical length or more (BOT_MC_SPREAD_FIRES_ALIVE hook fires)
         * is killed part way, at the fire where the share charged so far
         * (botMcFixedSoFarPs) and its C work reach the target. A shorter
         * think with little C work can end with no kill. Said once. */
        {
            static int s_mcLowWarned = 0;
            if (s_mcKillNs != 0 && !s_mcLowWarned && s_mcKillNs <= botMcPsToNs(kBctFixedPs)) {
                s_mcLowWarned = 1;
                WB_LOG_WARN(WB_LOG_CAT_LUA,
                            "model clock: the model target %.2f ms is at or below the fixed think cost "
                            "%.2f ms (%d bots); a think of %u or more hook fires is killed part way, "
                            "a shorter one with little C work can end with no kill",
                            s_mcTargetMs, (double)botMcPsToNs(kBctFixedPs) / 1000000.0, activeCount,
                            BOT_MC_SPREAD_FIRES_ALIVE);
            }
        }
    }
    /* The host tier reads this tick's wasKilled flags, so it runs before
     * the loop below clears them. */
    botHostTierUpdate(sim, activeCount);
    for (int k = 0; k < activeCount; k++) {
        int i = sim->botMgr.jobIndices[k];
        /* A pinned tier: -brain-tier-player for this player, else -brain-tier.
         * It holds for the whole game; the brain applies it over every other
         * rule. Said once per bot per round on stderr, so a bench can show
         * which tier each player ran at. */
        int pin = s_playerTierPin[i] != 0 ? s_playerTierPin[i] : s_brainTierOverride;
        if (pin != 0 && !sim->botMgr.bots[i].tierPinLogged) {
            sim->botMgr.bots[i].tierPinLogged = true;
            fprintf(stderr, "bot %d: capacity tier pinned to %d for the whole game (%s)\n",
                    i, pin, s_playerTierPin[i] != 0 ? "-brain-tier-player" : "-brain-tier");
        }
        botRunnerBeginTick(&sim->botMgr.bots[i], sim->botMgr.lastTargetMs, pin,
                           sim->botMgr.hostTier.tier);
    }

    /* ---- Stage 2: brain tick (parallel via pool, serial on first tick) ----
     * BrainTest first-tick rule: if any bot's brain hasn't run yet,
     * registration callbacks (panel / overlay_detail / shotsim_poi) may
     * fire during this tick, and they read globals that are only safe to
     * touch from one thread at a time. Run all jobs serially on this
     * tick to give those callbacks a deterministic, single-threaded
     * registration window. */
    bool anyFirstTick = false;
    for (int k = 0; k < activeCount; k++) {
        if (sim->botMgr.bots[sim->botMgr.jobIndices[k]].brain.isFirst) {
            anyFirstTick = true;
            break;
        }
    }
    /* The frame's start: the host's (before the sim tick), else ours.
     * Taken once so a stale value never carries into the next frame. */
    Uint64 frameStart = sim->botMgr.frameStartCounter != 0
                        ? (Uint64)sim->botMgr.frameStartCounter : setupStart;
    sim->botMgr.frameStartCounter = 0;

    /* More bots than runners: the after-think GC leaves the think jobs, so
     * no queued think waits behind another bot's GC. Not under slow-mo or
     * the model clock (their targets are not wall time), and not on a
     * first tick (serial). */
    int runners = botWorkerPoolGetSize() + 1;
    if (sim->botMgr.threadsConfig > runners) runners = sim->botMgr.threadsConfig;
    sim->botMgr.deferGc = !anyFirstTick && !s_slowMoDebug && !g_modelClockOn &&
                          activeCount > runners;

    /* Longest-first (LPT) dispatch order by each bot's last think, ties by
     * slot, so a long think starts early instead of last. Only the start
     * order changes: each job is one bot's own work, and every serial
     * stage below still walks jobIndices in slot order. */
    for (int k = 0; k < activeCount; k++) {
        int i = sim->botMgr.jobIndices[k];
        double ms = sim->botMgr.bots[i].lastThinkMs;
        int m = k;
        while (m > 0) {
            int o = sim->botMgr.dispatchOrder[m - 1];
            double oms = sim->botMgr.bots[o].lastThinkMs;
            if (oms > ms || (oms == ms && o < i)) break;
            sim->botMgr.dispatchOrder[m] = o;
            m--;
        }
        sim->botMgr.dispatchOrder[m] = i;
    }

    Uint64 brainStart = SDL_GetPerformanceCounter();
    if (anyFirstTick) {
        for (int k = 0; k < activeCount; k++) {
            runBotThinkJob(sim->botMgr.jobIndices[k], sim);
        }
    } else {
        /* botWorkerPoolRun has its own serial fallback when the pool
         * has 0 workers, so the panel resize-to-1 case Just Works
         * without an extra check here. */
        botWorkerPoolRun(sim->botMgr.dispatchOrder, activeCount,
                         runBotThinkJob, sim);
        if (sim->botMgr.deferGc) {
            /* Every think is done: GC on the free runners, up to the frame
             * deadline: 20 ms from the frame start, less the sim reserve
             * this frame's thinks kept free and the safety margin, so the
             * GC never takes the reserve. Inside the brain phase, as the
             * in-job GC was. */
            double freqD = (double)SDL_GetPerformanceFrequency();
            double gcMs = kTickMs - sim->botMgr.lastReserveMs - kSafetyMs;
            if (gcMs < 0.0) gcMs = 0.0;
            sim->botMgr.gcDeadlineCounter =
                frameStart + (Uint64)(gcMs * freqD / 1000.0);
            /* The GC list starts one bot further on each frame, so the bots
             * at the end of the think order (the shortest thinks) are not
             * always the last to get a runner before the deadline. */
            int gcOrder[MAX_TANKS];
            int rot = (int)(serverSimGetTick(sim) % (unsigned)activeCount);
            for (int k = 0; k < activeCount; k++) {
                gcOrder[k] = sim->botMgr.dispatchOrder[(k + rot) % activeCount];
            }
            botWorkerPoolRun(gcOrder, activeCount, runBotGcJob, sim);
        }
    }
    Uint64 brainEnd = SDL_GetPerformanceCounter();
    if (s_mcLog != NULL) {
        for (int k = 0; k < activeCount; k++) {
            int i = sim->botMgr.jobIndices[k];
            botMcProbe(i, sim->botMgr.bots[i].brain.L);
        }
    }
    botMcWrite(sim, sim->botMgr.jobIndices, activeCount);

    /* ---- Stage 3: input dispatch (serial, on producer thread) ----
     * The pool's signal/wait pair on each worker's done semaphore acts
     * as a release/acquire, so every per-bot field a worker wrote
     * (j->pkt1, j->pkt2, j->needRemove, j->hasInput, bot->lastThinkMs)
     * is visible here without explicit barriers. */
    for (int k = 0; k < activeCount; k++) {
        int i = sim->botMgr.jobIndices[k];
        BotJobCtx *j = &sim->botMgr.jobs[i];

        /* -brain-lag-ms: land the inputs whose time has come, whatever this
         * frame's think did (a dead or killed think sends nothing new, but
         * what it sent earlier is still in flight). */
        if (sim->botMgr.bots[i].lag != NULL) {
            botLagReleaseInputs(sim, &sim->botMgr.bots[i]);
        }

        /* Hand the worker-prefetched pool JSON (built in parallel on the
         * bot's own worker, right after its think) to the recorder BEFORE
         * any of the skip-continues below — a killed/idle bot may still
         * carry a stash from this or an earlier tick. Ownership moves to
         * brain_record. */
        if (j->poolJson) {
            brainRecordStashPoolJson((BYTE)i, j->poolJson);
            j->poolJson = NULL;
        }

        /* The think time for the lobby's CPU estimate: only a think that
         * ran (a dead bot's worker returns before it). */
        {
            BotContext *tb = &sim->botMgr.bots[i];
            if (tb->thinkCount != tb->thinkCountSeen) {
                tb->thinkCountSeen = tb->thinkCount;
                sim->botMgr.thinkMsTotal += tb->lastThinkMs;
            }
        }

        /* Fan out this bot's deferred internal (dest=0) messages into every
         * allied bot's inbox. Serial, on the producer thread, walking
         * jobIndices in ascending slot order — so both WHEN a message lands
         * (always the next tick) and the ORDER senders are processed in are
         * fixed, whatever the workers did. Doing this on the worker was the
         * cross-bot race: it wrote into another bot's MessageState while that
         * bot's worker was reading and clearing the same unlocked ring.
         *
         * Placed BEFORE the skip-continues below for the same reason as the
         * poolJson stash: a bot whose think was budget-killed or produced no
         * input may still have queued a message earlier in the tick, and
         * dropping it here would be a silent comms loss. */
        if (j->pendingInternalMsgCount > 0) {
            for (int m = 0; m < j->pendingInternalMsgCount; m++) {
                botManagerDeliverInternalMessage(sim, (BYTE)i,
                                                 j->pendingInternalMsg[m]);
            }
            j->pendingInternalMsgCount = 0;
        }

        if (j->needRemove) {
            /* Crash-streak kick. Broadcast a server-text message to all
             * connected clients (UDP + in-process subscribers) BEFORE
             * removing the bot, so the kick reason is visible and other
             * players know why a tank just disappeared. fromPlayer=0xFE
             * (server-originated English) is implicit in CTRL_SERVER_TEXT;
             * the codec produces PACKET_CHAT_BROADCAST on the UDP path
             * and in-process subscribers (the host's own newswire / chat
             * window) handle the event directly. */
            char msg[128];
            SDL_snprintf(msg, sizeof(msg),
                         "Bot at slot %d kicked: brain crashed %u ticks in a row",
                         i, (unsigned)sim->botMgr.bots[i].consecutiveCrashes);
            ControlEvent evt;
            memset(&evt, 0, sizeof(evt));
            evt.type = CTRL_SERVER_TEXT;
            SDL_strlcpy(evt.u.serverText.text, msg,
                        sizeof(evt.u.serverText.text));
            evt.u.serverText.destPlayer = 0xFF;  /* everyone, not slot 0 */
            serverSimPublishControl(sim, &evt);

            WB_LOG_WARN(WB_LOG_CAT_LUA,
                        "bot %d kicked: %u consecutive brain crashes",
                        i, (unsigned)sim->botMgr.bots[i].consecutiveCrashes);
            botManagerRemoveBot(sim, (BYTE)i);
            continue;
        }
        if (j->wasKilled) {
            /* Tick aborted by the budget hook. The bot stays alive; a
             * partial cs state isn't safe to convert into an input
             * packet, so j->hasInput stays false above. Surface the
             * kill to next tick's brain.wasKilled and bump the overrun
             * counter — these always go together. */
            sim->botMgr.bots[i].wasKilled = true;
            sim->botMgr.bots[i].overrunCount++;
            botLogKill(sim, i);
            if ((serverSimGetTick(sim) - sim->botMgr.bots[i].lastOverrunWarnTick) > 50) {
                WB_LOG_WARN(WB_LOG_CAT_LUA,
                            "bot %d think aborted (%sbudget %.1fms exceeded; overruns=%u)",
                            i, sim->botMgr.bots[i].killByModel ? "model " : "",
                            sim->botMgr.bots[i].killByModel ? s_mcTargetMs : sim->botMgr.lastTargetMs,
                            sim->botMgr.bots[i].overrunCount);
                sim->botMgr.bots[i].lastOverrunWarnTick = serverSimGetTick(sim);
            }
            continue;
        }
        if (!j->hasInput) {
            continue;
        }

        if (sim->botMgr.bots[i].lag != NULL) {
            botLagQueueInput(&sim->botMgr.bots[i], &j->pkt1);
            botLagQueueInput(&sim->botMgr.bots[i], &j->pkt2);
            botLagReleaseInputs(sim, &sim->botMgr.bots[i]);
        } else {
            sim->botMgr.bots[i].transport.sendInput(sim->botMgr.bots[i].transport.ctx, &j->pkt1);
            sim->botMgr.bots[i].transport.sendInput(sim->botMgr.bots[i].transport.ctx, &j->pkt2);
        }

        /* Drain any commands the worker queued via
         * botManagerQueueingChatSendCallback.  We're on the producer
         * thread here with threadsMutex already held (the timer
         * callback acquired it before dispatching serverInstanceTick),
         * so serverSimApplyCommand can run inline. */
        for (int q = 0; q < j->pendingCmdCount; q++) {
            (void)serverSimApplyCommand(sim, i, &j->pendingCmds[q]);
        }
        j->pendingCmdCount = 0;
        j->pendingOrderStatusCount = 0;

        /* Budget-overrun telemetry: every overrun bumps the per-bot
         * counter; logging is rate-limited to once per ~50 ticks per
         * bot so a chronically slow bot doesn't flood. Reads
         * bot->lastThinkMs which the worker wrote — visible here via
         * the pool's release/acquire on the done semaphore. */
        double ms = sim->botMgr.bots[i].lastThinkMs;
        if (!sim->botMgr.paused && ms > sim->botMgr.lastTargetMs * 1.5) {
            sim->botMgr.bots[i].overrunCount++;
            if ((serverSimGetTick(sim) - sim->botMgr.bots[i].lastOverrunWarnTick) > 50) {
                WB_LOG_WARN(WB_LOG_CAT_LUA,
                            "bot %d think %.1fms over target %.1fms (overruns=%u)",
                            i, ms, sim->botMgr.lastTargetMs, sim->botMgr.bots[i].overrunCount);
                sim->botMgr.bots[i].lastOverrunWarnTick = serverSimGetTick(sim);
            }
        }
    }

    /* End of the input-send stage. Feed the EWMA with the serial cost
     * (everything in this function except the dispatched brain-think
     * stage), and stash that stage's wall-clock for future use. */
    Uint64 sendEnd = SDL_GetPerformanceCounter();
    double freq = (double)SDL_GetPerformanceFrequency();
    sim->botMgr.lastBrainPhaseMs = (double)(brainEnd - brainStart) * 1000.0 / freq;
    if (sim->botMgr.brainPhaseMsEwma <= 0.0) {
        sim->botMgr.brainPhaseMsEwma = sim->botMgr.lastBrainPhaseMs;
    } else {
        sim->botMgr.brainPhaseMsEwma = kAlpha * sim->botMgr.lastBrainPhaseMs
                                + (1.0 - kAlpha) * sim->botMgr.brainPhaseMsEwma;
    }
    double serialMs = ((double)(brainStart - setupStart)
                       + (double)(sendEnd - brainEnd)) * 1000.0 / freq;
    sim->botMgr.lastSerialMs = serialMs;
    botManagerRecordSerialMs(sim, serialMs);

    /* Brain-decision recorder (winbolods -braindebug). Inert unless enabled.
     * Runs here, after the worker pool joined and input was dispatched, so
     * every bot's overlay buffer + Lua state is settled and single-thread
     * safe to read/eval. It runs while the bots are paused too, so the world
     * (and a human's play) stays in the recording; brainRecordTick writes no
     * decision data for a paused bot. */
    brainRecordTick(sim);

    /* Bot-comms debug log (-braindebug only): write out this tick's buffered
     * lines here, outside every bot's timed think. */
    botMsgDebugLogFlush();

    (void)ai;
}

void botManagerOnGameStart(ServerSim *sim) {
    BYTE i;
    if (sim == NULL) return;
    sim->botMgr.gameStarts++;
    /* Round start: the sim reserve goes back to the fixed 6 ms for the first
     * frames while the envelope collects this round's frames. */
    sim->botMgr.nonBrainEnvMs = 0.0;
    sim->botMgr.reserveFrames = 0;
    /* Round start: the host tier starts again at 10, and the brains send
     * their host tier values again. */
    botManagerHostTierReset(&sim->botMgr.hostTier, serverSimGetTick(sim));
    sim->botMgr.hostCfgSet = false;
    for (i = 0; i < MAX_TANKS; i++) {
        BotContext *bot = &sim->botMgr.bots[i];
        bot->tierPinLogged = false;
        /* A parked runner is not this function's to deal with. It is released
         * at the round END (serverSimReturnToLobby, the rotation and the
         * empty reset), not here: this runs only when the pool already holds
         * an active bot, so a round whose bots were all parked — every
         * Wave Defense round, which unfields its last wave before it ends —
         * would never reach it. */
        if (!bot->active) continue;

        /* Per-game timing telemetry resets at each round start so peak and
         * the overrun rate describe the current game, not an accumulation
         * across map rotations. Reset together to keep the rate coherent
         * (overruns/thinks must share one window). Placed before the
         * map-reload bail-out below so it always runs for active bots. */
        bot->overrunCount = 0;
        bot->thinkCount   = 0;
        bot->maxThinkMs   = 0.0;
        botLagReset(bot);

        /* Reload the bot's ClientSim map from the server (map was reset) */
        if (!botLoadMapFromServer(bot, sim)) {
            WB_LOG_WARN(WB_LOG_CAT_SIM, "botManager: failed to reload map for bot %d on game start", i);
            continue;
        }

        /* Destroy and recreate the bot's tank */
        if (MY_TANK(bot->cs) != NULL) {
            tankDestroy(clientSimGetGameSim(bot->cs), &MY_TANK(bot->cs));
            MY_TANK(bot->cs) = NULL;
        }
        tankCreate(clientSimGetGameSim(bot->cs), &MY_TANK(bot->cs));

        /* Fresh Lua VM for the new round. Flagging isFirst on the old state
         * (the previous behaviour) only re-ran the full-map fill and handed
         * the brain one newtank=TRUE, which GoalHunter treats as a RESPAWN:
         * its whole `state` table survived — tick counter, goal, last-known
         * base/pill owners, influence, refuel target — so a game opened
         * with the bot chasing a base from the previous map at brain tick
         * ~1000 (debug session 20260903_030637 bot2 t=1087: goal
         * refuel_at_base #8 (109,137) on a map whose base #8 is at
         * (114,140)). Destroy + recreate instead: Brain.close on the old
         * state, luaL_newstate + Brain.open on the new one, with the same
         * seed/tier/debug wiring botManagerAddBot did (seeding happens
         * inside luaBrainInstanceCreate; the budget hook and tier override
         * are applied per think). Done AFTER the map + tank rebuild so
         * Brain.open reads the new round's world. DEBUG_SESSION_DIR is not
         * handed over here: the recorder opens the round's block on the
         * first running tick, before any think, and publishes it to every
         * bot then (serverLifecycleOpenBraindbgBlock) — exactly what a
         * bot born at server startup gets. */
        /* A bot with no brain path never had a brain to rebuild: the unit
         * tests wire ClientSims straight into bots[] without one (and main's
         * game start only flags the old state first-tick). Keep that
         * behaviour for such a bot instead of failing the reload and tearing
         * down a slot that was never fully built. */
        if (bot->brainPath[0] == '\0') {
            bot->brain.isFirst = true;
            continue;
        }
        /* A seat that waits for a Bot Host after the server's child was
         * lost gets no brain here: it keeps its new tank and waits. With
         * -bothostsonly its time to wait starts again at the game start. */
        if (bot->waitHost) {
            if (s_noLocalBrains) bot->waitHostFrames = 0;
            continue;
        }
        /* A seat on a Bot Host gets its fresh brain there. The hook sends
         * the host the reload; false means the seat is no longer on a host
         * and is rebuilt here like any other. */
        if (bot->remote) {
            if (sim->botMgr.remoteHooks.roundStart != NULL &&
                sim->botMgr.remoteHooks.roundStart(
                    sim->botMgr.remoteHooks.ctx, i)) {
                continue;
            }
            bot->remote = false;
            bot->remoteStatsValid = false;
        }
        if (s_noLocalBrains) {
            /* -bothostsonly: it waits for a Bot Host, from this start. */
            botNoLocalWait(bot);
            continue;
        }
        if (!botManagerReloadBrain(sim, bot, bot->brainPath)) {
            if (bot->held) {
                /* Came back from a Bot Host and still cannot be built: it
                 * keeps its seat and its stats and waits for the next
                 * round start. */
                WB_LOG_WARN(WB_LOG_CAT_SIM,
                        "botManager: held bot %d still has no brain",
                        (int)i);
                continue;
            }
            WB_LOG_WARN(WB_LOG_CAT_SIM,
                    "botManager: bot %d could not get a fresh brain for the new round; removing it",
                    (int)i);
            botManagerRemoveBot(sim, i);
            continue;
        }
        bot->held = false;
    }
}

void botManagerSetTeams(ServerSim *sim, const BYTE *teamOf, BYTE numPlayers) {
    if (sim == NULL || teamOf == NULL || numPlayers < 2) return;
    if (numPlayers > MAX_TANKS) numPlayers = MAX_TANKS;

    for (BYTE i = 0; i < numPlayers; i++) {
        for (BYTE j = 0; j < numPlayers; j++) {
            if (i == j || teamOf[i] != teamOf[j]) continue;

            allienceAdd(&serverSimGetGameSim(sim)->plyrs->item[i].allie, j);

            for (BYTE k = 0; k < MAX_TANKS; k++) {
                if (!sim->botMgr.bots[k].active) continue;
                allienceAdd(&clientSimGetGameSim(sim->botMgr.bots[k].cs)->plyrs->item[i].allie, j);
            }
        }
    }
}

void botManagerDeliverInternalMessage(ServerSim *sim, BYTE fromPlayer,
                                      const char *msg) {
    if (sim == NULL || msg == NULL || msg[0] == '\0') return;
    if (fromPlayer >= MAX_TANKS) return;
    GameSim *gs = serverSimGetGameSim(sim);
    if (gs == NULL || gs->plyrs == NULL) return;

    /* Author's own alliance bitmap is authoritative for "who is on my
     * team right now" — same source the broadcast path used when the
     * message still went out over the chat wire. Includes self; we
     * skip the self bit below. */
    PlayerBitMap allies = playersGetAlliesBitMap(&gs->plyrs, fromPlayer);

    int delivered = 0;
    for (BYTE i = 0; i < MAX_TANKS; i++) {
        if (i == fromPlayer) continue;
        if (!(allies & ((PlayerBitMap)1u << i))) continue;
        BotContext *bc = &sim->botMgr.bots[i];
        /* Human allies (or any non-bot slot) are skipped intentionally:
         * the whole point of the internal channel is that humans never
         * see it. botMgr only has entries for managed bot slots so
         * `active` doubles as a "this is a bot we host" gate. */
        if (!bc->active || bc->cs == NULL) continue;
        if (bc->remote) {
            if (sim->botMgr.remoteHooks.teamMsg != NULL) {
                sim->botMgr.remoteHooks.teamMsg(sim->botMgr.remoteHooks.ctx,
                                                i, fromPlayer, msg);
                delivered++;
            }
            continue;
        }
        MessageState *ms = clientSimGetMessages(bc->cs);
        if (ms == NULL) continue;
        /* messageInboxPushLine does the Pascal-stringify and the clamp — the
         * one producer messages.c and the server's stub file also call,
         * rather than a fourth hand-written copy of it here. */
        messageInboxPushLine(ms, fromPlayer, msg);
        delivered++;
    }
    /* Audit hook: shows whether the internal fan-out actually reached anyone.
     * delivered=0 with a populated allies map = teammates aren't hosted bots or
     * their inbox is missing; allies=self-only (e.g. 0x20 from p5) = the bots
     * were never allied (no -allybots / no lobby teams) -> comms can't work. */
    botMsgDebugLog("BOTMSG fan-out from p%u: allies=0x%X delivered=%d: %.48s",
                   (unsigned)fromPlayer, (unsigned)allies, delivered, msg);
}

/* Everything the pool holds for one bot: the brain, the control
 * subscription and the ClientSim. The caller deactivates the context
 * before calling in here; the player itself is the caller's to deal
 * with — botManagerRemoveBot takes it out of the game, and
 * botManagerRemoveBotKeepSeat leaves it in the roster. */
static void botTearDownRunner(ServerSim *sim, BotContext *bot) {
    free(bot->lag);
    bot->lag = NULL;
    luaBrainInstanceDestroy(&bot->brain);
    serverSimUnregisterSubscriber(sim, bot->controlSub);
    bot->controlSub = SUBSCRIBER_HANDLE_INVALID;
    /* Transport ownership moved to bot->cs (botManagerAddBot binds
     * bot->cs->transport = bot->transport); clientSimDestroy tears it
     * down via cs->transport.  Don't call transportLocalDestroy on
     * bot->transport here — it's the same underlying TransportLocalCtx
     * and would double-free. */
    clientSimDestroy(bot->cs);
    bot->cs = NULL;
}

/* Worker-safe front end to the fan-out above. Writes ONLY into the sending
 * bot's own job slot, which no other thread touches during Stage 2, so it
 * cannot race with a receiver reading its inbox. Stage 3 does the real
 * delivery serially. See botManagerQueueInternalMessage in bot_manager.h and
 * the BotJobCtx pendingInternalMsg comment for the next-tick semantics. */
void botManagerQueueInternalMessage(ServerSim *sim, BYTE fromPlayer,
                                    const char *msg) {
    BotJobCtx *j;

    if (sim == NULL || msg == NULL || msg[0] == '\0') return;
    if (fromPlayer >= MAX_TANKS) return;

    j = &sim->botMgr.jobs[fromPlayer];

    if (j->pendingInternalMsgCount >= BOT_PENDING_INTERNAL_MSG_MAX) {
        /* Drop the OLDEST so the freshest coordination state still ships —
         * a stale /info slate is worth less than the current one. Shift the
         * survivors down one slot. */
        botMsgDebugLog("BOTMSG p%u internal queue full (%d) -> oldest dropped: %.48s",
                       (unsigned)fromPlayer, BOT_PENDING_INTERNAL_MSG_MAX,
                       j->pendingInternalMsg[0]);
        memmove(j->pendingInternalMsg[0], j->pendingInternalMsg[1],
                (size_t)(BOT_PENDING_INTERNAL_MSG_MAX - 1) * BRAIN_INBOX_MSG_LEN);
        j->pendingInternalMsgCount = BOT_PENDING_INTERNAL_MSG_MAX - 1;
    }

    SDL_strlcpy(j->pendingInternalMsg[j->pendingInternalMsgCount], msg,
                BRAIN_INBOX_MSG_LEN);
    j->pendingInternalMsgCount++;
}

/* A bot's own smart ping. Worker-safe in the same way the chat callback
 * above is: it writes only into this bot's job slot and its own BotContext,
 * and Stage 3 hands the queued command to serverSimApplyCommand on the
 * producer thread. From there the ping is a ping — the dispatcher does not
 * ask whether the sender is a bot, so the marker is filtered to the team,
 * drawn and recorded exactly like a person's. */
void botManagerQueuePing(ServerSim *sim, BYTE fromPlayer,
                         uint8_t kind, uint16_t worldX, uint16_t worldY) {
    BotJobCtx  *j;
    BotContext *bot;
    uint32_t    now;

    if (sim == NULL) return;
    if (fromPlayer >= MAX_TANKS) return;

    bot = &sim->botMgr.bots[fromPlayer];
    /* The slot has to BE a hosted bot. The brain API reaches this through a
     * ClientSim, and a human running a local brain on a client-hosted game
     * has a ClientSim of its own in a slot the bot manager never filled —
     * without this test its ping would write lastPingTick and a pending
     * command into another seat's bot-manager state, where nothing on the
     * producer side is ever going to drain them. */
    if (!bot->active) return;
    /* Reading the sim tick from a worker thread, which is safe for the same
     * reason runBotThinkJobImpl's own reads are (it stamps both InputPackets
     * with serverSimGetTick a few lines above its dispatch): sim->tick is
     * written only by the producer thread, in serverSimTick, and while the
     * brains are thinking that thread is parked inside botWorkerPoolRun
     * waiting for every worker to finish. Nothing advances the tick for the
     * length of Stage 2, so every worker reads the same number the producer
     * left there. */
    now = serverSimGetTick(sim);
    /* Stored as tick+1 so zero can mean "never": tick 0 is a real tick. */
    if (bot->lastPingTick != 0 &&
        (now + 1 - bot->lastPingTick) < BOT_PING_MIN_GAP_TICKS) {
        return;
    }

    j = &sim->botMgr.jobs[fromPlayer];
    if (j->pendingCmdCount - j->pendingOrderStatusCount >=
        BOT_PENDING_CMD_MAX) {
        /* Queue full. A dropped marker is better than an unbounded queue,
         * and the brain will ask again when it still wants to. */
        return;
    }

    bot->lastPingTick = now + 1;

    {
        ClientCommand *cmd = &j->pendingCmds[j->pendingCmdCount++];
        memset(cmd, 0, sizeof(*cmd));
        cmd->type = CMD_PING;
        cmd->u.ping.kind   = kind;
        cmd->u.ping.worldX = worldX;
        cmd->u.ping.worldY = worldY;
    }
}

/* A bot's report on the order a person gave it. Worker-safe as the ping
 * above is: it writes only this bot's own job slot. */
void botManagerQueueOrderStatus(ServerSim *sim, BYTE fromPlayer,
                                const CmdBotOrderStatus *status) {
    BotJobCtx     *j;
    ClientCommand *cmd;

    if (sim == NULL || status == NULL) return;
    if (fromPlayer >= MAX_TANKS) return;
    /* The slot has to be a hosted bot, for the reason botManagerQueuePing
     * gives. */
    if (!sim->botMgr.bots[fromPlayer].active) return;

    j = &sim->botMgr.jobs[fromPlayer];
    if (j->pendingOrderStatusCount >= BOT_PENDING_ORDER_STATUS_MAX) return;
    j->pendingOrderStatusCount++;

    cmd = &j->pendingCmds[j->pendingCmdCount++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->type = CMD_BOT_ORDER_STATUS;
    cmd->u.botOrderStatus = *status;
}

void botManagerRemoveBot(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active) return;

    /* A seat on a Bot Host, or on its way to one: the host is told to let it
     * go and its bot connection is released without a word, before the seat
     * itself goes. The hook does nothing for a seat no host was offered. */
    if (sim->botMgr.remoteHooks.released != NULL) {
        sim->botMgr.remoteHooks.released(sim->botMgr.remoteHooks.ctx,
                                         playerNum);
    }
    if (bot->remote) {
        bot->remote = false;
        bot->remoteStatsValid = false;
    }
    bot->held = false;
    bot->waitHost = false;
    bot->waitHostFrames = 0;

    /* Deactivate FIRST: serverSimRemovePlayer below publishes and can
     * re-enter walkers (all-ready checks, scenario hooks) that iterate
     * active bots — none of them may see this half-torn-down context
     * (active with cs == NULL was the Ready-click start crash). */
    bot->active = false;
    sim->botMgr.numBots--;

    botTearDownRunner(sim, bot);

    /* The context is already deactivated, so the bot check inside
     * serverSimRemovePlayer can no longer see this leaver was a bot —
     * flag the slot for the duration of the call. */
    sim->botMgr.removingBotSlot = (BYTE)(playerNum + 1);
    serverSimRemovePlayer(sim, playerNum);
    sim->botMgr.removingBotSlot = 0;

    WB_LOG_INFO(WB_LOG_CAT_SIM, "botManager: bot %d removed", playerNum);
}

void botManagerRemoveBotKeepSeat(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active) return;

    /* A parked runner keeps its brain for the next fielding, so a seat on a
     * Bot Host comes back in-process first and parks like any other. */
    if (sim->botMgr.remoteHooks.released != NULL) {
        sim->botMgr.remoteHooks.released(sim->botMgr.remoteHooks.ctx,
                                         playerNum);
    }
    if (bot->remote && sim->botMgr.remoteHooks.noBrainHere != NULL &&
        sim->botMgr.remoteHooks.noBrainHere(sim->botMgr.remoteHooks.ctx)) {
        /* No brain may be built here (the server's own child is away, or
         * -bothostsonly): none is built for the park. The seat is held, so
         * its runner goes below. */
        bot->remote           = false;
        bot->remoteStatsValid = false;
        bot->held             = true;
    } else if (bot->remote) {
        (void)botManagerClearRemote(sim, playerNum);
    }

    /* Deactivate first, for the same reason botManagerRemoveBot does:
     * nothing the park reaches may walk a context that is still active. */
    bot->active = false;
    sim->botMgr.numBots--;

    /* The runner stays built. The seat is off the field, not gone — the
     * tank, the man and the base timer go back to the caller because the
     * tank leaves the world, but the ClientSim, the control subscription and
     * the brain wait here for the next fielding of this seat. botManagerAddBot
     * hands them back when the spawn names the same brain and the same init
     * table; the round ending, a destroy, or the seat leaving the roster
     * releases them instead. */
    bot->parked = true;

    if (bot->held) {
        /* A held seat has no brain to keep: its runner goes, and the next
         * fielding builds a fresh one. */
        bot->held = false;
        bot->waitHost = false;
        bot->waitHostFrames = 0;
        botManagerReleaseParkedRunner(sim, playerNum);
        return;
    }

    WB_LOG_INFO(WB_LOG_CAT_SIM,
            "botManager: bot %d off the field, runner parked", playerNum);
}

void botManagerDestroy(ServerSim *sim) {
    BYTE i;
    if (sim == NULL) return;
    botManagerLostClear(sim);
    for (i = 0; i < MAX_TANKS; i++) {
        if (sim->botMgr.bots[i].active) {
            botManagerRemoveBot(sim, i);
        } else {
            /* A seat can hold a parked runner with no active bot in front of
             * it, and the branch above would walk straight past it. */
            botManagerReleaseParkedRunner(sim, i);
        }
    }
    botMsgDebugLogClose();
}

BYTE botManagerGetNumBots(const ServerSim *sim) {
    return sim ? (BYTE)sim->botMgr.numBots : 0;
}

bool botManagerIsBot(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    return sim->botMgr.bots[playerNum].active;
}

bool botManagerHasRunner(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    return sim->botMgr.bots[playerNum].active ||
           sim->botMgr.bots[playerNum].parked;
}

BrainPathfinder *botManagerGetBrainPathfinder(const ServerSim *sim,
                                              BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return NULL;
    if (!sim->botMgr.bots[playerNum].active) return NULL;
    return sim->botMgr.bots[playerNum].brain.pathfinder;
}

OverlayCmdBuffer *botManagerGetOverlayCmds(const ServerSim *sim,
                                           BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return NULL;
    if (!sim->botMgr.bots[playerNum].active) return NULL;
    /* The brain instance owns the buffer; return a pointer into it
     * so callers can read this tick's commands. The buffer is
     * populated by overlay_* Lua calls during brain.think(). */
    if (!sim->botMgr.bots[playerNum].brain.running) return NULL;
    /* Cast away const for the return — the buffer itself is mutable
     * (BrainTest pumps commands into it); we just promise not to
     * mutate the BotManager. */
    return (OverlayCmdBuffer *)&sim->botMgr.bots[playerNum].brain.overlay;
}

double botManagerGetLastThinkMs(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return 0.0;
    if (!sim->botMgr.bots[playerNum].active) return 0.0;
    return sim->botMgr.bots[playerNum].lastThinkMs;
}

bool botManagerHasAnyBot(const ServerSim *sim) {
    if (sim == NULL) return false;
    for (int i = 0; i < MAX_TANKS; i++) {
        if (sim->botMgr.bots[i].active) return true;
    }
    return false;
}

/* [ALLY-AUDIT] support: one row of a bot's CLIENT-side alliance matrix.
 * The renderer colors tanks from the followed bot's ClientSim players
 * object (client_render → screenTanksPrepare → playersMakeScreenTanks
 * reads item[count].allie of cs->sim.plyrs), NOT the server matrix — so
 * the allies-rendered-red bug needs both sides watched. Returns 0 for
 * missing bot / row out of range. */
uint32_t botManagerRunnerBuildCount(const ServerSim *sim) {
    if (sim == NULL) return 0;
    return sim->botMgr.runnerBuilds;
}

uint32_t botManagerGetClientAllieRow(const ServerSim *sim, BYTE botPlayer, BYTE row) {
    if (sim == NULL || botPlayer >= MAX_TANKS || row >= MAX_TANKS) return 0;
    const BotContext *bot = &sim->botMgr.bots[botPlayer];
    if (!bot->active || bot->cs == NULL) return 0;
    players plrs = bot->cs->sim.plyrs;
    if (plrs == NULL) return 0;
    return (uint32_t)plrs->item[row].allie;
}

/* Copy the SERVER alliance matrix into every in-process bot ClientSim's
 * players object. The tank renderer colours sprites from the followed
 * bot's CLIENT-side matrix (playersMakeScreenTanks reads
 * cs->sim.plyrs->item[count].allie); when that copy never receives its
 * alliance bits, allies render as red enemies (seen in 20260704_005544:
 * server matrix perfect, all tanks evil from every follow view). The
 * CTRL_ALLIANCE_RESET control event remains the path for real remote
 * clients — this direct sync makes the in-process bots deterministic
 * regardless of control-event timing/processing at startup. */
void botManagerSyncClientAlliances(ServerSim *sim) {
    int synced = 0;
    if (sim == NULL) return;
    players srv = sim->sim.plyrs;
    if (srv == NULL) return;
    for (int b = 0; b < MAX_TANKS; b++) {
        BotContext *bot = &sim->botMgr.bots[b];
        if (!bot->active || bot->cs == NULL) continue;
        players cli = bot->cs->sim.plyrs;
        if (cli == NULL) continue;
        for (int i = 0; i < MAX_TANKS; i++) {
            /* allience is a PlayerBitMap, so this is a value copy of the server's
             * row, self-bit included: main's alliance-reset tests pin that a bot's
             * client table matches the server's bit for bit. (An older rebuild here
             * re-added every bit but the bot's own; it predates allience becoming a
             * bitmap and its heap-list warning no longer applies.) */
            cli->item[i].allie = srv->item[i].allie;
        }
        synced++;
    }
    (void)synced;
}

/* A brain's identity from its script path: the file's basename with .lua
 * taken off, and for an init.lua the brain folder's name instead. */
static void botBrainIdentityFromPath(const char *brainPath, char *out,
                                     size_t outCap) {
    const char *fwd  = strrchr(brainPath, '/');
    const char *bwd  = strrchr(brainPath, '\\');
    const char *sep  = fwd;
    const char *base;
    size_t blen;
    if (bwd != NULL && (sep == NULL || bwd > sep)) {
        sep = bwd;
    }
    base = (sep != NULL) ? sep + 1 : brainPath;
    SDL_strlcpy(out, base, outCap);
    blen = SDL_strlen(out);
    if (blen >= 4 && SDL_strcasecmp(out + blen - 4, ".lua") == 0) {
        out[blen - 4] = '\0';
    }
    /* Brains in this repo are conventionally laid out as
     * brains/<Name>/init.lua. The bare basename in that case is
     * "init", which is unhelpful — walk up to the parent directory
     * for the actual brain identity. */
    if (sep != NULL && SDL_strcmp(out, "init") == 0) {
        /* brainListNameFromPath also names a stripped opt/ copy for the
         * brain above it, so the [BOT] line reads GoalHunter, not opt. */
        char parent[64];
        if (brainListNameFromPath(brainPath, parent, sizeof(parent)) &&
            parent[0] != '\0') {
            SDL_strlcpy(out, parent, outCap);
        }
        /* If the parent-dir lookup fails (e.g. just "init.lua" with
         * no parent), leave the name as "init" — still better than
         * blank. */
    }
}

void botManagerSeatBrainName(const ServerSim *sim, BYTE playerNum, char *out,
                             size_t outCap) {
    if (out == NULL || outCap == 0) return;
    out[0] = '\0';
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (sim->botMgr.bots[playerNum].brainPath[0] == '\0') return;
    botBrainIdentityFromPath(sim->botMgr.bots[playerNum].brainPath, out, outCap);
}

bool botManagerGetBotInfo(const ServerSim *sim, BYTE playerNum, BotInfo *out) {
    if (out == NULL) return false;
    if (sim == NULL || playerNum >= MAX_TANKS ||
        !sim->botMgr.bots[playerNum].active) {
        memset(out, 0, sizeof(*out));
        return false;
    }

    const BotContext *bot = &sim->botMgr.bots[playerNum];

    /* Active count drives the per-bot target the next tick will use.
     * The console command is rare; recompute on each call rather than
     * caching. */
    int active = 0;
    for (int i = 0; i < MAX_TANKS; i++) {
        if (sim->botMgr.bots[i].active) active++;
    }

    memset(out, 0, sizeof(*out));
    out->isBot        = true;
    /* A bot with a live brain thinks whatever the game's computer tank
     * setting is: bot->ai is that setting (it decides how much of the map
     * the brain sees), not whether the bot has a brain. Testing it for
     * aiFull here left every bot of a game without "-ai yesfull" with no
     * think numbers in info, the overrun lines and the round log. */
    out->hasBrain     = bot->brain.running;
    out->lastThinkMs  = bot->lastThinkMs;
    out->maxThinkMs   = bot->maxThinkMs;
    out->targetMs     = botLivePerBotTargetMs(sim, active);
    out->overrunCount = bot->overrunCount;
    out->thinkCount   = bot->thinkCount;
    out->remote       = bot->remote;
    out->held         = bot->held;
    out->waitHost     = bot->waitHost;
    if (bot->remote) {
        /* The think runs on the Bot Host; its last report is the truth. */
        out->hasBrain = true;
        if (bot->remoteStatsValid) {
            const CmdBotStats *st = &bot->remoteStats;
            out->lastThinkMs  = st->lastThinkTenths / 10.0;
            out->avgThinkMs   = st->avgThinkTenths / 10.0;
            out->maxThinkMs   = st->maxThinkTenths / 10.0;
            out->targetMs     = st->targetTenths / 10.0;
            out->overrunCount = st->overrunCount;
            out->thinkCount   = st->thinkCount;
            out->killCount    = st->killCount;
            out->tier         = st->tier;
            SDL_strlcpy(out->hostName, st->hostName, sizeof(out->hostName));
        } else {
            out->lastThinkMs  = 0.0;
            out->maxThinkMs   = 0.0;
            out->overrunCount = 0;
            out->thinkCount   = 0;
        }
        /* The host's name as the lobby's rows show it, from the server's
         * own table, so a seat has it before the host's first report. */
        if (sim->botMgr.remoteHooks.hostName != NULL) {
            char name[sizeof(out->hostName)];
            if (sim->botMgr.remoteHooks.hostName(sim->botMgr.remoteHooks.ctx,
                                                 playerNum, name,
                                                 sizeof(name))) {
                SDL_strlcpy(out->hostName, name, sizeof(out->hostName));
            }
        }
    }

    /* Brain identity: basename of the brain script path (multiple bots
     * commonly share one brain, so the player display name is the wrong
     * source — bot->brainPath was captured at botManagerAddBot time). */
    if (out->hasBrain && bot->brainPath[0] != '\0') {
        botBrainIdentityFromPath(bot->brainPath, out->brainName,
                                 sizeof(out->brainName));
    } else {
        SDL_strlcpy(out->brainName, "(none)", sizeof(out->brainName));
    }
    return true;
}

void botManagerGetPoolStats(const ServerSim *sim, BotPoolStats *out) {
    if (out == NULL) return;
    if (sim == NULL) {
        memset(out, 0, sizeof(*out));
        out->brainCapacity = -1;
        out->hostBotCapacity = -1;
        return;
    }

    int      active        = 0;
    uint32_t totalOverruns = 0;
    uint32_t totalThinks   = 0;
    double   maxThinkMs    = 0.0;
    int      capacity      = -1;
    for (int i = 0; i < MAX_TANKS; i++) {
        if (sim->botMgr.bots[i].active) {
            int c = sim->botMgr.bots[i].brain.capacity;
            if (c >= 0 && (capacity < 0 || c < capacity)) {
                capacity = c;
            }
            active++;
            totalOverruns += sim->botMgr.bots[i].overrunCount;
            totalThinks   += sim->botMgr.bots[i].thinkCount;
            if (sim->botMgr.bots[i].maxThinkMs > maxThinkMs) {
                maxThinkMs = sim->botMgr.bots[i].maxThinkMs;
            }
        }
    }

    out->workerCount      = botWorkerPoolGetSize();
    out->activeBots       = active;
    out->ewmaSerialMs     = sim->botMgr.serialMsEwma;
    out->currentTargetMs  = botLivePerBotTargetMs(sim, active);
    out->currentReserveMs = botManagerGetSimReserveMs(sim);
    out->lastTargetMs     = sim->botMgr.lastTargetMs;
    out->lastReserveMs    = sim->botMgr.lastReserveMs;
    out->lastBrainPhaseMs = sim->botMgr.lastBrainPhaseMs;
    out->ewmaBrainPhaseMs = sim->botMgr.brainPhaseMsEwma;
    out->lastSerialMs     = sim->botMgr.lastSerialMs;
    out->maxThinkMs       = maxThinkMs;
    out->totalOverruns    = totalOverruns;
    out->totalThinks      = totalThinks;
    out->brainCapacity    = capacity;
    out->hostBotCapacity  = serverSimGetHostBotCapacity(sim);
}

int botManagerGetActiveBotCount(const ServerSim *sim) {
    int active = 0;
    if (sim == NULL) return 0;
    for (int i = 0; i < MAX_TANKS; i++) {
        if (sim->botMgr.bots[i].active) active++;
    }
    return active;
}

/* Gate + sink for the bot-comms debug log. Enabled by SetDefaultDebugMode
 * (-braindebug). Appends one line per call to botmsg_debug.log in the CWD;
 * a no-op when off, so production pays nothing.
 *
 * The inbox line comes once per bot per tick (about 70k lines a game), and it
 * is written from inside each bot's timed think. So the file is opened once
 * (on the first line, so no empty file when nothing is logged) with a 64 KB
 * buffer, and botManagerTick flushes it on the main thread after the bot
 * phase. A mutex keeps whole lines in time order across the worker threads.
 * botManagerDestroy (and turning the log off) closes it; the next line opens
 * it again in append mode. */
static bool g_botMsgDebugLog = false;
static SDL_Mutex *g_botMsgLogMutex = NULL;
static FILE *g_botMsgLogFile = NULL;
static char g_botMsgLogBuf[64 * 1024];

void botMsgDebugLog(const char *fmt, ...) {
    if (!g_botMsgDebugLog || g_botMsgLogMutex == NULL) return;
    SDL_LockMutex(g_botMsgLogMutex);
    if (g_botMsgLogFile == NULL) {
        g_botMsgLogFile = fopen("botmsg_debug.log", "a");
        if (g_botMsgLogFile != NULL) {
            setvbuf(g_botMsgLogFile, g_botMsgLogBuf, _IOFBF, sizeof(g_botMsgLogBuf));
        }
    }
    if (g_botMsgLogFile != NULL) {
        va_list ap;
        va_start(ap, fmt);
        vfprintf(g_botMsgLogFile, fmt, ap);
        va_end(ap);
        fputc('\n', g_botMsgLogFile);
    }
    SDL_UnlockMutex(g_botMsgLogMutex);
}

/* Main thread, after the bot phase of each tick: write out the buffered lines
 * so the file stays current while the game runs. */
static void botMsgDebugLogFlush(void) {
    if (g_botMsgLogMutex == NULL) return;
    SDL_LockMutex(g_botMsgLogMutex);
    if (g_botMsgLogFile != NULL) fflush(g_botMsgLogFile);
    SDL_UnlockMutex(g_botMsgLogMutex);
}

static void botMsgDebugLogClose(void) {
    if (g_botMsgLogMutex == NULL) return;
    SDL_LockMutex(g_botMsgLogMutex);
    if (g_botMsgLogFile != NULL) {
        fclose(g_botMsgLogFile);
        g_botMsgLogFile = NULL;
    }
    SDL_UnlockMutex(g_botMsgLogMutex);
}

void botManagerSetDefaultDebugMode(ServerSim *sim, bool enabled) {
    if (sim == NULL) return;
    sim->botMgr.defaultDebugMode = enabled;
    sim->botMgr.brainDebugMode   = enabled;
    /* Made here, on the main thread, before any bot thinks with the log on. */
    if (enabled && g_botMsgLogMutex == NULL) g_botMsgLogMutex = SDL_CreateMutex();
    if (!enabled) botMsgDebugLogClose();
    g_botMsgDebugLog             = enabled;
}

bool botManagerToggleAllBrainDebugMode(ServerSim *sim) {
    if (sim == NULL) return false;
    sim->botMgr.brainDebugMode = !sim->botMgr.brainDebugMode;
    for (int i = 0; i < MAX_TANKS; i++) {
        if (sim->botMgr.bots[i].active && sim->botMgr.bots[i].brain.running) {
            luaBrainInstanceSetDebugMode(&sim->botMgr.bots[i].brain,
                                         sim->botMgr.brainDebugMode);
        }
    }
    return sim->botMgr.brainDebugMode;
}

bool botManagerExecLua(ServerSim *sim, BYTE playerNum, const char *src) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    /* A PARKED runner counts. Its VM is as real as an active one — the park
       keeps the whole Lua state so the next fielding can resume it — and the
       one thing that reaches a bot between rounds is exactly this: the
       recording block publishing DEBUG_SESSION_DIR to every seat as it
       opens. Asking only for `active` dropped that publish on every seat the
       countdown had warmed, and the round then recorded no print2 log for
       any of them. The two lines below are what actually decide whether
       there is a state to run in. */
    if (!botManagerHasRunner(sim, playerNum)) return false;
    if (sim->botMgr.bots[playerNum].remote) {
        WB_LOG_INFO(WB_LOG_CAT_LUA,
                    "[bothost] Lua for bot %d: not available for remote bot",
                    (int)playerNum);
        return false;
    }
    if (!sim->botMgr.bots[playerNum].brain.running) return false;
    return botBrainExecLua(sim->botMgr.bots[playerNum].brain.L, src);
}

bool botBrainExecLua(lua_State *L, const char *src) {
    if (!L || !src) return false;
    /* Compile + run a chunk of Lua in this bot's state. Used by
     * BrainTest to push viz toggle state into the brain's globals
     * each frame. Errors are swallowed (best-effort push). */
    if (luaL_loadstring(L, src) != LUA_OK) {
        lua_pop(L, 1);
        return false;
    }
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        lua_pop(L, 1);
        return false;
    }
    return true;
}

bool botManagerScenarioHint(ServerSim *sim, BYTE playerNum,
                            const ScnTable *hint) {
    char err[256];
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    if (!sim->botMgr.bots[playerNum].active) return false;
    if (sim->botMgr.bots[playerNum].remote) {
        /* The brain is on a Bot Host: the hint goes there, and the host's
           brain answers it the same way. */
        if (hint == NULL || sim->botMgr.remoteHooks.hint == NULL) return false;
        sim->botMgr.remoteHooks.hint(sim->botMgr.remoteHooks.ctx, playerNum,
                                     hint);
        return true;
    }
    if (!sim->botMgr.bots[playerNum].brain.running) return false;
    lua_State *L = sim->botMgr.bots[playerNum].brain.L;
    if (!L || !hint) return false;
    /* The same four guards and the same VM lookup botManagerExecLua makes
     * above, and then the opposite of what it does with them: the pairs are
     * pushed onto the stack and on_scenario_hint is called with the table
     * they built, never compiled as a source chunk. The keys and the values
     * are a scenario author's bytes, and a chunk composed out of them would
     * be an author's text running as code inside this bot's VM. */
    switch (brainCoreCallScenarioHint(L, hint, err, sizeof(err))) {
        case BRAIN_HINT_DELIVERED:
            return true;
        case BRAIN_HINT_ERROR:
            WB_LOG_WARN(WB_LOG_CAT_LUA, "brain %d: on_scenario_hint error: %s",
                        playerNum, err);
            return false;
        case BRAIN_HINT_NO_HANDLER:
        default:
            /* A brain that does not take hints. Said nowhere: a server runs
               whatever brains it has, and most will never define one. */
            return false;
    }
}

bool botManagerSetLuaGlobalString(ServerSim *sim, BYTE playerNum,
                                  const char *name, const char *value) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    /* Parked counts here too, and for the same reason: see botManagerExecLua
       above. This is the call the session-dir publish actually goes through. */
    if (!botManagerHasRunner(sim, playerNum)) return false;
    if (sim->botMgr.bots[playerNum].remote) {
        WB_LOG_INFO(WB_LOG_CAT_LUA,
                    "[bothost] Lua for bot %d: not available for remote bot",
                    (int)playerNum);
        return false;
    }
    if (!sim->botMgr.bots[playerNum].brain.running) return false;
    lua_State *L = sim->botMgr.bots[playerNum].brain.L;
    if (!L || !name || !value) return false;
    /* Set the global through the stack, never by pasting the value into
     * a source chunk: a Windows path such as C:\dbg\2026 holds \d and \2,
     * which are not Lua escapes, so the chunk would fail to load and the
     * global would silently stay unset. */
    lua_pushstring(L, value);
    brainCoreSetGlobalRaw(L, name);
    return true;
}

/* Hand a bot that is already playing a new init table.
 *
 * Two things happen and both matter. The bot's own copy is replaced, so a
 * brain swap later in the round builds its VM from the table the bot holds
 * NOW rather than from the one it was spawned with. Then the running VM is
 * told: BRAIN_INIT is rebuilt and the brain's Brain.on_init is called with
 * it, which is what makes the change act rather than merely be readable.
 *
 * Called on the producer thread from the scenario's roster drain, which runs
 * between ticks. Nothing here may be called while the worker threads are in
 * the brain-think stage: the VM being written into is theirs for that
 * window.
 *
 * A seat off the field is written too, so long as its runner is still here:
 * the unfielding parks the runner and leaves the VM standing, so the global
 * is rebuilt where it sits and the refield finds it already carrying the new
 * table. That refield still resumes rather than rebuilds, because what it
 * compares itself against is builtInit — the table the VM was made with —
 * and this writes initTable, which is the live record. A wave that retunes a
 * seat between fieldings therefore costs nothing.
 *
 * A bot whose brain is not running keeps the table and is answered true: the
 * record is what the next VM is built from, so the script's change is not
 * lost. False means the seat has no runner to hold the table for, or the
 * brain refused the call — its on_init raised — and the console carries the
 * reason. */
bool botManagerSetBotInitTable(ServerSim *sim, BYTE playerNum,
                               const ScnTable *init) {
    BotContext *bot;
    char        why[256];

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    if (!botManagerHasRunner(sim, playerNum)) return false;
    bot = &sim->botMgr.bots[playerNum];

    if (init != NULL) {
        bot->initTable = *init;
    } else {
        scnTableClear(&bot->initTable);
    }

    if (bot->remote) {
        /* The brain is on a Bot Host. The host is sent the new table and
           runs the same on_init update there. */
        if (sim->botMgr.remoteHooks.initTable != NULL) {
            sim->botMgr.remoteHooks.initTable(sim->botMgr.remoteHooks.ctx,
                                              playerNum);
        }
        return true;
    }

    if (!bot->brain.running || bot->brain.L == NULL) {
        return true;
    }
    if (brainCoreUpdateInitTable(bot->brain.L, &bot->initTable, why,
                                 sizeof(why))) {
        WB_LOG_INFO(WB_LOG_CAT_LUA,
                    "brain %d: init table replaced, on_init ran",
                    (int)playerNum);
        return true;
    }
    if (why[0] != '\0') {
        WB_LOG_WARN(WB_LOG_CAT_LUA,
                    "brain %d: on_init raised: %s", (int)playerNum, why);
        return false;
    }
    /* No on_init: the global is the whole contract for this brain, and it is
       written. Worth a line either way, because "the brain was not told" is
       the first thing anybody debugging a bot_init wants to know. */
    WB_LOG_INFO(WB_LOG_CAT_LUA,
                "brain %d: init table replaced, the brain has no on_init",
                (int)playerNum);
    return true;
}

/* Undo every game.bot_init at a round start.
 *
 * A table handed with game.bot_init is the scenario's, and it is for the
 * round that scenario is playing. Nothing else ever took it back, so it
 * outlived the scenario: the round-start reload builds each brain from
 * initTable, and a bot handed the horde's orders in a Virus round played the
 * next plain round on the same server still under them — it never went for
 * a base and played the round with no shells.
 *
 * Put back to the table the bot was added with rather than emptied, because
 * that one is not the scenario's: a -bot-init table given on the command
 * line has to survive every round, scenario or not.
 *
 * Every round start, the same scenario's included. A scenario boots a fresh
 * Lua state each round and keeps nothing of the last one, so a script that
 * wants a bot on a table hands it again in the new round; the Virus script
 * does this for every bot. A table kept from the last round would be one the
 * new round's script never asked for.
 *
 * Only a bot on the field. Its brain is rebuilt at the reload that follows,
 * from the table written here. A parked runner is released at the round end,
 * and its VM, which has been told whatever it was told, is not touched here,
 * so its record is not either. */
void botManagerResetInitTablesToAdded(ServerSim *sim) {
    BYTE i;

    if (sim == NULL) return;
    for (i = 0; i < MAX_TANKS; i++) {
        BotContext *bot = &sim->botMgr.bots[i];
        if (!bot->active) continue;
        bot->initTable = bot->addedInit;
    }
}

void botManagerForgetAddedInit(ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return;
    if (!sim->botMgr.bots[playerNum].active) return;
    scnTableClear(&sim->botMgr.bots[playerNum].addedInit);
}

const ScnTable *botManagerGetBotInitTable(ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return NULL;
    /* The same seats the setter takes. A parked runner holds its table as
       much as a fielded one does, and a reader that could be written to but
       not read back would be the odd one out. */
    if (!botManagerHasRunner(sim, playerNum)) return NULL;
    return &sim->botMgr.bots[playerNum].initTable;
}

char *botManagerEvalLuaString(ServerSim *sim, BYTE playerNum, const char *src) {
    if (sim == NULL || playerNum >= MAX_TANKS) return NULL;
    if (!sim->botMgr.bots[playerNum].active) return NULL;
    if (sim->botMgr.bots[playerNum].remote) {
        WB_LOG_INFO(WB_LOG_CAT_LUA,
                    "[bothost] Lua eval for bot %d: not available for remote bot",
                    (int)playerNum);
        return NULL;
    }
    if (!sim->botMgr.bots[playerNum].brain.running) return NULL;
    return botBrainEvalLuaString(sim->botMgr.bots[playerNum].brain.L, src);
}

char *botBrainEvalLuaString(lua_State *L, const char *src) {
    if (!L || !src) return NULL;
    /* Caller-owned heap copy of whatever string the chunk returns.
     * On any error path (compile fail, runtime fail, non-string
     * result) we return NULL — the panel renderer treats that as
     * "no fresh data, keep showing the previous text".
     *
     * Errors are logged with rate limiting so a recurring brain bug
     * doesn't flood the console; without this the panel just goes
     * silent and the user can't tell why. */
    static Uint64 sLastErrLogMs = 0;
    if (luaL_loadstring(L, src) != LUA_OK) {
        Uint64 now = SDL_GetTicks();
        if (now - sLastErrLogMs > 2000) {
            WB_LOG_WARN(WB_LOG_CAT_LUA, "brain: panel eval compile error: %s",
                    lua_tostring(L, -1));
            sLastErrLogMs = now;
        }
        lua_pop(L, 1);
        return NULL;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        Uint64 now = SDL_GetTicks();
        if (now - sLastErrLogMs > 2000) {
            WB_LOG_WARN(WB_LOG_CAT_LUA, "brain: panel eval runtime error: %s",
                    lua_tostring(L, -1));
            sLastErrLogMs = now;
        }
        lua_pop(L, 1);
        return NULL;
    }
    char *result = NULL;
    if (lua_isstring(L, -1)) {
        size_t len = 0;
        const char *s = lua_tolstring(L, -1, &len);
        /* A raw pool block holds NUL bytes; this escapes them so the C
         * string keeps the whole block (see pool_render_host.h). Any other
         * string is copied as before. */
        if (s) result = poolRenderDupBrainString(s, len);
    }
    lua_pop(L, 1);
    return result;
}

/* ------------------------------------------------------------------ */
/* Lua state query helpers for goal info                               */
/* ------------------------------------------------------------------ */

/* Read a string field from table at stack index tblIdx */
static void luaReadStringField(lua_State *L, int tblIdx, const char *key,
                                char *out, size_t outLen) {
    lua_getfield(L, tblIdx, key);
    if (lua_isstring(L, -1)) {
        const char *s = lua_tostring(L, -1);
        strncpy(out, s, outLen - 1);
        out[outLen - 1] = '\0';
    } else {
        out[0] = '\0';
    }
    lua_pop(L, 1);
}

/* Read an integer field from table at stack index tblIdx */
static int luaReadIntField(lua_State *L, int tblIdx, const char *key) {
    lua_getfield(L, tblIdx, key);
    int v = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1)
          : lua_isnumber(L, -1)  ? (int)lua_tonumber(L, -1)
          : 0;
    lua_pop(L, 1);
    return v;
}

bool botManagerGetGoalInfo(const ServerSim *sim, BYTE playerNum,
                           BrainGoalInfo *out) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    if (!sim->botMgr.bots[playerNum].active) return false;
    return botBrainGetGoalInfo(sim->botMgr.bots[playerNum].brain.L, out);
}

bool botBrainGetGoalInfo(lua_State *L, BrainGoalInfo *out) {
    if (!L || !out) return false;

    memset(out, 0, sizeof(BrainGoalInfo));

    /* Call brain.get_debug_info() which returns a table with
     * kind, mx, my, substate, pool.
     * The brain table is stored as lowercase "brain" global
     * (set by luaBrainInstanceCreate). */
    brainCoreGetGlobalRaw(L, "brain");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return false; }

    lua_getfield(L, -1, "get_debug_info");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 2); return false; }

    if (lua_pcall(L, 0, 1, 0) != 0) {
        /* Lua error — discard error message */
        lua_pop(L, 2); /* error msg + Brain table */
        return false;
    }

    /* Result table is on top of stack, Brain table below */
    if (!lua_istable(L, -1)) { lua_pop(L, 2); return false; }

    luaReadStringField(L, -1, "kind", out->kind, sizeof(out->kind));
    out->mx = luaReadIntField(L, -1, "mx");
    out->my = luaReadIntField(L, -1, "my");
    out->target_id = luaReadIntField(L, -1, "target_id");
    luaReadStringField(L, -1, "substate", out->substate, sizeof(out->substate));

    /* Read pool array */
    lua_getfield(L, -1, "pool");
    if (lua_istable(L, -1)) {
        int n = (int)lua_rawlen(L, -1);
        if (n > BRAIN_GOAL_MAX_CANDIDATES) n = BRAIN_GOAL_MAX_CANDIDATES;
        out->num_candidates = n;
        for (int i = 1; i <= n; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_istable(L, -1)) {
                luaReadStringField(L, -1, "desc",
                    out->candidates[i-1].desc,
                    sizeof(out->candidates[i-1].desc));

                lua_getfield(L, -1, "cost");
                out->candidates[i-1].cost = lua_isnumber(L, -1)
                    ? (float)lua_tonumber(L, -1) : 0.0f;
                lua_pop(L, 1);

                lua_getfield(L, -1, "winner");
                out->candidates[i-1].winner = lua_toboolean(L, -1);
                lua_pop(L, 1);

                lua_getfield(L, -1, "phase_weight");
                out->candidates[i-1].phase_weight = lua_isnumber(L, -1)
                    ? (float)lua_tonumber(L, -1) : 1.0f;
                lua_pop(L, 1);
            }
            lua_pop(L, 1); /* pop candidate table */
        }
    }
    lua_pop(L, 1); /* pop pool */

    lua_pop(L, 2); /* pop result table + Brain table */
    return true;
}

/* ------------------------------------------------------------------ */
/* Bot Host seats                                                      */
/* ------------------------------------------------------------------ */

void botManagerSetRemoteHooks(ServerSim *sim, const BotRemoteHooks *hooks) {
    if (sim == NULL) return;
    if (hooks != NULL) {
        sim->botMgr.remoteHooks = *hooks;
    } else {
        memset(&sim->botMgr.remoteHooks, 0, sizeof(sim->botMgr.remoteHooks));
    }
}

uint32_t botManagerGameStarts(const ServerSim *sim) {
    return sim != NULL ? sim->botMgr.gameStarts : 0;
}

double botManagerThinkMsTotal(const ServerSim *sim) {
    return sim != NULL ? sim->botMgr.thinkMsTotal : 0.0;
}

bool botManagerDefaultDebugMode(const ServerSim *sim) {
    return sim != NULL && sim->botMgr.defaultDebugMode;
}

bool botManagerIsRemote(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    return sim->botMgr.bots[playerNum].active &&
           sim->botMgr.bots[playerNum].remote;
}

bool botManagerIsHeld(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    return sim->botMgr.bots[playerNum].active &&
           sim->botMgr.bots[playerNum].held;
}

const char *botManagerGetBrainPath(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return NULL;
    if (!sim->botMgr.bots[playerNum].active) return NULL;
    return sim->botMgr.bots[playerNum].brainPath;
}

aiType botManagerGetBotAi(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return aiNone;
    return sim->botMgr.bots[playerNum].ai;
}

bool botManagerSetRemote(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active || bot->parked || bot->remote) return false;

    /* The brain goes; everything that makes the seat a seat stays: the
       player, the tank, the ClientSim and its control subscription. Those
       are what the seat comes back to when the host goes away. */
    if (bot->brain.L != NULL || bot->brain.running) {
        luaBrainInstanceDestroy(&bot->brain);
    }
    SDL_SetAtomicInt(&bot->abort_flag, 0);
    bot->thinkDeadlineCounter = 0;
    bot->killSite[0]          = '\0';
    bot->wasKilled            = false;
    bot->consecutiveCrashes   = 0;
    bot->remote               = true;
    bot->held                 = false;
    bot->waitHost             = false;
    bot->waitHostFrames       = 0;
    bot->remoteStatsValid     = false;
    memset(&bot->remoteStats, 0, sizeof(bot->remoteStats));
    {
        BotJobCtx *j = &sim->botMgr.jobs[playerNum];
        j->pendingCmdCount = 0;
        j->pendingOrderStatusCount = 0;
        j->pendingInternalMsgCount = 0;
        if (j->poolJson != NULL) {
            free(j->poolJson);
            j->poolJson = NULL;
        }
    }
    WB_LOG_INFO(WB_LOG_CAT_SIM, "[bothost] bot %d now runs on a Bot Host",
                (int)playerNum);
    return true;
}

static bool botManagerBuildHere(ServerSim *sim, BotContext *bot,
                                BYTE playerNum, const char *from);

bool botManagerHoldRemote(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active || !bot->remote) return false;

    bot->remote           = false;
    bot->remoteStatsValid = false;
    bot->held             = true;
    bot->waitHost         = true;
    bot->waitHostFrames   = 0;
    WB_LOG_INFO(WB_LOG_CAT_SIM,
                "[bothost] bot %d held with no brain: it waits for a Bot "
                "Host", (int)playerNum);
    return true;
}

bool botManagerIsWaitingHost(const ServerSim *sim, BYTE playerNum) {
    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    return sim->botMgr.bots[playerNum].active &&
           sim->botMgr.bots[playerNum].waitHost;
}

bool botManagerWaitedTooLong(const ServerSim *sim, BYTE playerNum) {
    if (!botManagerIsWaitingHost(sim, playerNum)) return false;
    return sim->botMgr.bots[playerNum].waitHostFrames >=
           BOT_WAIT_HOST_MAX_FRAMES;
}

bool botManagerNoLocalWaitedTooLong(const ServerSim *sim, BYTE playerNum) {
    uint32_t frames;
    if (!botManagerIsWaitingHost(sim, playerNum)) return false;
    frames = s_noLocalWaitMs / (uint32_t)(GAME_TICK_LENGTH * 2);
    return sim->botMgr.bots[playerNum].waitHostFrames >= frames;
}

bool botManagerBuildWaiting(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active || !bot->waitHost) return false;
    bot->waitHost = false;
    bot->waitHostFrames = 0;
    return botManagerBuildHere(sim, bot, playerNum,
                               "waited for the server's Bot Host child");
}

void botManagerLoseBot(ServerSim *sim, BYTE playerNum) {
    BotManager *bm;
    BotContext *bot;
    BotLostSeat *e = NULL;
    const LobbyBotConfig *cfg;
    int i;

    if (sim == NULL || playerNum >= MAX_TANKS) return;
    bm = &sim->botMgr;
    bot = &bm->bots[playerNum];
    if (!bot->active) return;
    for (i = 0; i < bm->lostCount; i++) {
        if (bm->lost[i].slot == playerNum) e = &bm->lost[i];
    }
    if (e == NULL && bm->lostCount < MAX_TANKS) e = &bm->lost[bm->lostCount++];
    if (e != NULL) {
        memset(e, 0, sizeof(*e));
        e->slot = playerNum;
        playersGetPlayerName(&sim->sim.plyrs, playerNum, e->name,
                             sizeof(e->name), TRUE);
        SDL_strlcpy(e->brainPath, bot->brainPath, sizeof(e->brainPath));
        e->ai = bot->ai;
        e->team = sim->lobbyPlayers[playerNum].teamNumber;
        cfg = serverSimGetBotConfig(sim, playerNum);
        if (cfg != NULL) e->cfg = *cfg;
        /* The table the bot was added with, not the live one: a
         * game.bot_init table is the scenario's, for this game only
         * (botManagerResetInitTablesToAdded). */
        e->init = bot->addedInit;
    }
    botManagerRemoveBot(sim, playerNum);
}

int botManagerLostCount(const ServerSim *sim) {
    return sim != NULL ? sim->botMgr.lostCount : 0;
}

const BotLostSeat *botManagerLostGet(const ServerSim *sim, int i) {
    if (sim == NULL || i < 0 || i >= sim->botMgr.lostCount) return NULL;
    return &sim->botMgr.lost[i];
}

void botManagerLostClear(ServerSim *sim) {
    if (sim == NULL) return;
    sim->botMgr.lostCount = 0;
    memset(sim->botMgr.lost, 0, sizeof(sim->botMgr.lost));
}

bool botManagerClearRemote(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active || !bot->remote) return false;

    bot->remote           = false;
    bot->remoteStatsValid = false;
    return botManagerBuildHere(sim, bot, playerNum, "back from its Bot Host");
}

/* Builds the brain of a seat that had none here (it ran on a Bot Host).
 * False leaves the seat held until the next round start. */
static bool botManagerBuildHere(ServerSim *sim, BotContext *bot,
                                BYTE playerNum, const char *from) {
    if (s_noLocalBrains) {
        /* -bothostsonly: no brain is built here. The seat waits for a Bot
           Host with its tank braking. */
        botNoLocalWait(bot);
        WB_LOG_INFO(WB_LOG_CAT_SIM,
                    "[bothost] bot %d %s: no brain in this process "
                    "(-bothostsonly); it waits for a Bot Host",
                    (int)playerNum, from);
        return false;
    }
    /* The ClientSim pulled no snapshots while the seat had no brain here, so
       its world is as old as the hand-over. Bring it back the way a resumed
       runner comes back: the map, the own tank and the prediction state. */
    if (bot->cs != NULL && botLoadMapFromServer(bot, sim)) {
        GameSim *bgs = clientSimGetGameSim(bot->cs);
        if (MY_TANK(bot->cs) != NULL) {
            tankDestroy(bgs, &MY_TANK(bot->cs));
            MY_TANK(bot->cs) = NULL;
        }
        tankCreate(bgs, &MY_TANK(bot->cs));
        clientStateCreate(&bot->cs->clientState);
        bot->cs->errX     = 0.0f;
        bot->cs->errY     = 0.0f;
        bot->cs->errAngle = 0.0f;
        botManagerSyncClientAlliances(sim);
    }

    if (bot->cs == NULL || bot->brainPath[0] == '\0' ||
        !botManagerReloadBrain(sim, bot, bot->brainPath)) {
        /* No brain here either. The seat keeps its tank, its name and its
           score, and is built again at the next round start. */
        bot->held = true;
        WB_LOG_WARN(WB_LOG_CAT_SIM,
                    "[bothost] bot %d %s but its brain could not be built "
                    "here; seat held",
                    (int)playerNum, from);
        return false;
    }
    bot->held = false;
    botHandLiveSessionDir(sim, bot, playerNum);
    WB_LOG_INFO(WB_LOG_CAT_SIM, "[bothost] bot %d back in-process",
                (int)playerNum);
    return true;
}

bool botManagerRemotePingAllowed(ServerSim *sim, BYTE playerNum) {
    BotContext *bot;
    uint32_t    now;

    if (sim == NULL || playerNum >= MAX_TANKS) return false;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active || !bot->remote) return false;
    /* The same gap botManagerQueuePing holds an in-process bot to. */
    now = serverSimGetTick(sim);
    if (bot->lastPingTick != 0 &&
        (now + 1 - bot->lastPingTick) < BOT_PING_MIN_GAP_TICKS) {
        return false;
    }
    bot->lastPingTick = now + 1;
    return true;
}

void botManagerSetRemoteStats(ServerSim *sim, BYTE playerNum,
                              const CmdBotStats *st) {
    BotContext *bot;

    if (sim == NULL || st == NULL || playerNum >= MAX_TANKS) return;
    bot = &sim->botMgr.bots[playerNum];
    if (!bot->active || !bot->remote) return;
    bot->remoteStats      = *st;
    bot->remoteStats.hostName[sizeof(bot->remoteStats.hostName) - 1] = '\0';
    bot->remoteStatsValid = true;
}
