/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 */

/*********************************************************
 *Name:          Brain Lua Glue
 *Filename:      brain_lua_glue.h
 *Purpose:
 *  Public surface for the GUI Lua-brain glue
 *  (src/gui/sdl3/luabrainshandler.{h,c}). Consolidates the
 *  pathfinder, world-sim, brain-core registration, and
 *  ml-brain interfaces the GUI consumes into a single
 *  public header. The deeper internal headers
 *  (brain_pathfinder.h, brain_worldsim.h, braincore.h,
 *  ml_brain.h) stay internal — only the surface the GUI
 *  actually invokes is exposed here, via opaque forward
 *  decls plus function prototypes.
 *********************************************************/

#ifndef BRAIN_LUA_GLUE_H
#define BRAIN_LUA_GLUE_H

#include "global.h"
#include "brain.h"           /* For BrainInfo */
#include "brain_overlay.h"   /* For OverlayCmdBuffer */
#include "scenario_table.h"  /* ScnTable — the brain's init table */

#ifdef __cplusplus
extern "C" {
#endif

struct lua_State;
struct ClientSim;

/* Opaque pointer types — full definitions live in the internal headers. */
#ifndef BRAINPATHFINDER_TYPEDEF
#define BRAINPATHFINDER_TYPEDEF
typedef struct BrainPathfinder BrainPathfinder;
#endif
#ifndef BRAINWORLDSIM_TYPEDEF
#define BRAINWORLDSIM_TYPEDEF
typedef struct BrainWorldSim   BrainWorldSim;
#endif
typedef struct MLBrainInstance MLBrainInstance;

/* ---- Pathfinder lifecycle (brain_pathfinder.c) ---- */
BrainPathfinder *brainPathfinderCreate(void);
void             brainPathfinderDestroy(BrainPathfinder *pf);
void             brainPathfinderSetMap(BrainPathfinder *pf, const BYTE *map);
int              brainPathfinderCoastalBuilds(const BrainPathfinder *pf);
void             brainPathfinderSetHeights(BrainPathfinder *pf,
                                           const BYTE *heights, int stepBlock);
void             brainPathfinderDijkstraPreheat(BrainPathfinder *pf);

/* ---- World-sim lifecycle (brain_worldsim.c) ---- */
BrainWorldSim *brainWorldSimCreate(void);
void           brainWorldSimDestroy(BrainWorldSim *sim);
void           brainWorldSimSetMap(BrainWorldSim *sim, const BYTE *map);

/* ---- Brain core: Lua-side registration + invocation (braincore.c) ----
 *
 * Each Register* function installs a binding into the given Lua VM.
 * CallThink / CallMethod run the brain's think / named function and
 * marshal BrainInfo in/out. */
void brainCoreRegisterConstants(struct lua_State *L);
void brainCoreSetInitTable(struct lua_State *L, const ScnTable *init);
bool brainCoreUpdateInitTable(struct lua_State *L, const ScnTable *init,
                              char *why, size_t whyLen);
void brainCoreRegisterGetTerrain(struct lua_State *L, const BYTE **worldPtr);
void brainCoreRegisterPathfinder(struct lua_State *L, BrainPathfinder **pfPtr);
/* Registry key brainCoreRegisterPathfinder parks the pathfinder under, and
 * the reader for it. For C that a brain links in beside braincore
 * (brains/<brain>/c): those modules register Lua functions of their own, so
 * they have no cpf_* upvalue, and every shot and movement rule hangs off the
 * pathfinder. NULL before a pathfinder is registered, or after it is torn
 * down; callers must handle that the way the cpf_* wrappers do. */
#define BRAINCORE_PATHFINDER_REGKEY "braincore_pathfinder"
BrainPathfinder *brainCoreGetPathfinder(struct lua_State *L);
/* The pathfinder the value at stack index `idx` walks on, when that value
 * is braincore's cpf_lgm_travel_ticks_map C function; NULL for any other
 * value, or when its pathfinder is gone. Lets brain C run that same walk
 * (brainPathfinderLgmTravelTicksMap) itself, with the answer the Lua call
 * would give, and keep the Lua call when a test or a replay put its own
 * function in that global. */
BrainPathfinder *brainCoreLgmWalkPathfinder(struct lua_State *L, int idx);
void brainCoreRegisterWorldSim(struct lua_State *L, BrainWorldSim **wsPtr);
void brainCoreRegisterOverlay(struct lua_State *L, OverlayCmdBuffer **bufPtr);
void brainCoreRegisterVizRegister(struct lua_State *L);
void brainCoreRegisterPanelRegister(struct lua_State *L);
void brainCoreRegisterShotSimPoiRegister(struct lua_State *L);
void brainCoreRegisterVizDetail(struct lua_State *L);
/* Flush hook the crash-log writer calls before it writes, so a brain's own
 * buffered output reaches disk first. Installed by the same frontend code
 * that registers the bindings above (luabrainshandler.c hands it the brain
 * C library's naOptLogFlushSync), which is why the declaration belongs here
 * and not only on internal/braincore.h — that header is T2 and a frontend
 * never sees it. Full contract documented there. */
void brainCoreSetLogFlushHook(void (*fn)(void));
/* The same for the hook that closes the writer's open files (see
 * internal/braincore.h, brainCoreSetLogReleaseHook). */
void brainCoreSetLogReleaseHook(void (*fn)(void));
/* Close the writer's open files now (a no-op with no hook). The Bot Host
 * calls it before it gzips a finished block's logs. */
void brainCoreReleaseLogFiles(void);
/* Whether the host runs this brain in debug mode, which alone lets a crash
 * write files. The host says so here, out of the brain's reach, because the
 * brain can write its BRAIN_DEBUG_MODE and DEBUG_SESSION_DIR globals. */
void brainCoreSetHostDebugMode(struct lua_State *L, bool on);
/* Read or write a global without running a metatable the brain set on _G. Get
 * pushes the value; Set pops it. For host code outside any lua_pcall, where an
 * error from such a metatable would end the program. */
void brainCoreGetGlobalRaw(struct lua_State *L, const char *name);
void brainCoreSetGlobalRaw(struct lua_State *L, const char *name);
bool brainCoreCallThink(struct lua_State *L, BrainInfo *info, bool *out_killed);
bool brainCoreCallMethod(struct lua_State *L, BrainInfo *info, const char *method);

/* Per-think Lua allocation counter (braincore.c). Install swaps in a
 * counting allocator after brain.open; Uninstall must run before
 * lua_close so the counter context is freed. */
void brainCoreInstallAllocCounter(struct lua_State *L);
void brainCoreUninstallAllocCounter(struct lua_State *L);

/* ---- ONNX ML brain (ml_brain.c) ----
 *
 * All three functions are no-ops when compiled without
 * HAVE_ONNXRUNTIME (matching the stub pattern in the
 * internal ml_brain.h). The Singleton wrappers used by the
 * GUI live in luabrainshandler.c on top of these. */
#if defined(HAVE_ONNXRUNTIME) && !defined(__EMSCRIPTEN__)
MLBrainInstance *mlBrainCreate(const char *onnx_path);
bool             mlBrainTick(MLBrainInstance *inst, struct ClientSim *cs, BrainInfo *info);
void             mlBrainDestroy(MLBrainInstance *inst);
#else
static inline MLBrainInstance *mlBrainCreate(const char *onnx_path) {
    (void)onnx_path;
    return NULL;
}
static inline bool mlBrainTick(MLBrainInstance *inst, struct ClientSim *cs, BrainInfo *info) {
    (void)inst; (void)cs; (void)info;
    return false;
}
static inline void mlBrainDestroy(MLBrainInstance *inst) {
    (void)inst;
}
#endif

#ifdef __cplusplus
}
#endif

#endif /* BRAIN_LUA_GLUE_H */
