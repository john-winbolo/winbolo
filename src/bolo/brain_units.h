/*
 * brain_units.h -- the brain work counters, and the model clock.
 *
 * The counters: WINBOLO_MODELCLOCK_LOG=<file> or -brain-model-clock turns
 * them on (off otherwise). Each think then counts the work it did: the
 * pill take v2 C function calls (one slot per zone profiler section) and
 * the pathfinder heap pops. The log also has the think's wall ms, its
 * thread CPU ms, the Lua VM instructions (the budget count hook, 1 fire =
 * 1000 instructions run in the interpreter; JIT traces are not counted)
 * and the Lua heap growth.
 *
 * The array is per thread: a think runs start to end on one worker
 * thread, and bot_manager.c zeroes it before each think.
 *
 * The model clock (-brain-model-clock <profile>, measurement runs only):
 * the brain's clocks (clock_us, os.clock, brain.lastThinkMs,
 * brain.targetMs) read MODEL time made from these integer counts and the
 * cost table (brain_cost_table.h) times the profile's speed, so a seeded
 * game is the same game on any PC and the brain plans as on the chosen
 * host. Off (the default): nothing reads the counts back into play.
 */
#ifndef BRAIN_UNITS_H
#define BRAIN_UNITS_H

#include <stdint.h>

#define BU_PT2_BASE   0    /* 0..95: pill take v2 zone sections (P_*) */
#define BU_PF_POP     96   /* A* heap pops (brain_pathfinder.c heap_pop) */
#define BU_DIJ_POP    97   /* Dijkstra slate heap pops */
#define BU_PT2_BEGIN  98   /* pill take v2 evaluate begins (log only, not in the model) */
#define BU_PT2_STEP   99   /* pill take v2 evaluate steps (log only, not in the model) */
#define BU_N          100

#if defined(_MSC_VER)
#define BU_TLS __declspec(thread)
#else
#define BU_TLS __thread
#endif

extern int g_brainUnitsOn;
extern BU_TLS uint32_t g_brainUnits[BU_N];

/* -brain-model-kill: 1 on a runner while its think has a model kill limit
 * and has not yet reached it. botMcUnitsStep adds the unit's model cost and,
 * on the add that reaches the limit, sets the budget hook to fire on the
 * next Lua instruction, so the kill lands at a point fixed by the work, not
 * by where a 1000-instruction count happens to end. 0 in every real game. */
extern BU_TLS int g_buKillArmed;
void botMcUnitsStep(int unit, uint32_t n);

#define BU_ADD(i, n) do { if (g_brainUnitsOn) { g_brainUnits[(i)] += (uint32_t)(n); \
    if (g_buKillArmed) botMcUnitsStep((i), (uint32_t)(n)); } } while (0)

/* Model clock on (-brain-model-clock). 0 in every real game. */
extern int g_modelClockOn;

/* The clock the brain sees, in microseconds: the real high-resolution
 * clock when the model clock is off; the model clock when it is on (the
 * think's model start plus the model cost of the work counted so far, or
 * the tick's model time outside a think). bot_manager.c. */
double brainClockUs(void);

/* brainClockUs read just after this thread's last brain.think() Lua call
 * returned (or was killed). braincore.c. */
double brainCoreLastReturnUs(void);

/* Think-start gap measure (log only, braincore.c). brainRealUs: the real
 * high-resolution clock in us (never the model clock). brainThreadCpuUs:
 * this thread's CPU time in us, -1 when not known. The other two: those
 * values read just before this thread's last brain.think() lua_pcall. */
double brainRealUs(void);
double brainThreadCpuUs(void);
double brainCoreLastCallRealUs(void);
double brainCoreLastCallCpuUs(void);

#endif
