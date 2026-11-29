/*
 * brain_units.h -- the model clock study counters (log only).
 *
 * WINBOLO_MODELCLOCK_LOG=<file> turns them on (off when unset). Each
 * think then logs its wall ms, its thread CPU ms and counts of the work
 * it did: Lua VM instructions (the budget count hook, 1 fire = 1000
 * instructions run in the interpreter; JIT traces are not counted), the
 * pill take v2 C function calls (one slot per zone profiler section) and
 * the pathfinder heap pops. Nothing reads the counts back into play.
 *
 * The array is per thread: a think runs start to end on one worker
 * thread, and bot_manager.c zeroes it before each think.
 */
#ifndef BRAIN_UNITS_H
#define BRAIN_UNITS_H

#include <stdint.h>

#define BU_PT2_BASE   0    /* 0..95: pill take v2 zone sections (P_*) */
#define BU_PF_POP     96   /* A* heap pops (brain_pathfinder.c heap_pop) */
#define BU_DIJ_POP    97   /* Dijkstra slate heap pops */
#define BU_N          100

#if defined(_MSC_VER)
#define BU_TLS __declspec(thread)
#else
#define BU_TLS __thread
#endif

extern int g_brainUnitsOn;
extern BU_TLS uint32_t g_brainUnits[BU_N];

#define BU_ADD(i, n) do { if (g_brainUnitsOn) g_brainUnits[(i)] += (uint32_t)(n); } while (0)

#endif
