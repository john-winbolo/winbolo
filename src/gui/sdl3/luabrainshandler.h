/*
 * $Id$
 *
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
*Name:          luaBrainsHandler
*Filename:      luabrainshandler.h
*Author:        John Morrison
*Creation Date: 09/03/26
*Last Modified: 09/03/26
*Purpose:
*  SDL3 cross-platform brain handler using embedded Lua 5.4.
*  Replaces win32/brainsHandler.c for the SDL3 build.
*  Brains are .lua files loaded from the Brains/ directory
*  rather than Win32 DLLs.
*
*  Brain scripts must return a table with at minimum a
*  think(info) function. open(info) and close(info) are
*  optional.
*
*  Requires Lua 5.4 headers at third_party/lua-5.4/src/.
*********************************************************/

#ifndef LUA_BRAINS_HANDLER_H
#define LUA_BRAINS_HANDLER_H

#include "global.h"
#include "brain.h"  /* For BrainInfo, aiType */
#include "brain_lua_glue.h"  /* BrainPathfinder, BrainWorldSim, brainCore*, mlBrain* */
#include "scenario_table.h"  /* ScnTable — a bot's init table */
#include "brain_overlay.h"

/* Forward declarations */
struct ClientSim;
struct lua_State;

#ifdef __cplusplus
extern "C" {
#endif

/* Brain type tag — used to dispatch between Lua and ONNX brains */
typedef enum { BRAIN_TYPE_LUA, BRAIN_TYPE_ONNX } BrainType;

/* Directory and file extension constants */
#define LUA_BRAINS_DIR        "Brains"
#define LUA_BRAINS_DEV_DIR    "../brains"  /* Source tree brains for dev */
#define LUA_BRAINS_EXT        ".lua"
#define LUA_BRAINS_EXT_LEN    4
#define LUA_BRAINS_MAX        64
#define LUA_BRAINS_NAME_MAX   256
#define LUA_BRAINS_PATH_MAX   512


/*********************************************************
*NAME:          luaBrainLoadBrains
*PURPOSE:
*  Scans the Brains/ directory for .lua files and
*  populates the internal brain list. Must be called
*  before any other luaBrain* function.
*  Returns whether at least the directory was accessible.
*
*ARGUMENTS: none
*********************************************************/
bool luaBrainLoadBrains(void);

/*********************************************************
*NAME:          luaBrainStart
*PURPOSE:
*  Loads and starts a brain from the given .lua file path.
*  Creates a fresh Lua state, registers all game constants,
*  executes the script, and calls brain.open(info).
*  Returns whether the brain started successfully.
*
*ARGUMENTS:
*  path - Full path to the .lua brain file
*  name - Display name of the brain (for logging)
*********************************************************/
bool luaBrainStart(const char *path, const char *name, struct ClientSim *cs);

/*********************************************************
*NAME:          luaBrainRun
*PURPOSE:
*  Executes the brain's think(info) callback for one game
*  tick. Acquires the client mutex, populates BrainInfo,
*  calls brain.think(), extracts outputs, then releases
*  the mutex. No-op if no brain is running.
*
*ARGUMENTS: none
*********************************************************/
void luaBrainRun(void);

/*********************************************************
*NAME:          luaBrainStop
*PURPOSE:
*  Calls brain.close(info) and destroys the Lua state.
*  Safe to call when no brain is running.
*
*ARGUMENTS: none
*********************************************************/
void luaBrainStop(void);

/*********************************************************
*NAME:          luaBrainShutdown
*PURPOSE:
*  Shuts down the brain subsystem on game exit.
*  Equivalent to brainsHandlerShutdown().
*
*ARGUMENTS: none
*********************************************************/
void luaBrainShutdown(void);

/*********************************************************
*NAME:          luaBrainIsRunning
*PURPOSE:
*  Returns whether a brain is currently active.
*
*ARGUMENTS: none
*********************************************************/
bool luaBrainIsRunning(void);

/*********************************************************
*NAME:          luaBrainGetNum
*PURPOSE:
*  Returns the number of .lua brains found in Brains/.
*
*ARGUMENTS: none
*********************************************************/
int luaBrainGetNum(void);

/*********************************************************
*NAME:          luaBrainGetName
*PURPOSE:
*  Returns the display name (filename without .lua) of
*  the brain at the given index. Returns NULL if out of
*  range.
*
*ARGUMENTS:
*  index - Zero-based index into the brain list
*********************************************************/
const char *luaBrainGetName(int index);

/*********************************************************
*NAME:          luaBrainGetPath
*PURPOSE:
*  Returns the full file path of the brain at the given
*  index. Returns NULL if out of range.
*
*ARGUMENTS:
*  index - Zero-based index into the brain list
*********************************************************/
const char *luaBrainGetPath(int index);

/*********************************************************
*NAME:          luaBrainGetRunningIndex
*PURPOSE:
*  Returns the index of the currently running brain, or
*  -1 if no brain is active.
*
*ARGUMENTS: none
*********************************************************/
int luaBrainGetRunningIndex(void);

/*********************************************************
*NAME:          luaBrainGetType
*PURPOSE:
*  Returns the BrainType (LUA or ONNX) of the brain at
*  the given index. Returns BRAIN_TYPE_LUA if out of range.
*
*ARGUMENTS:
*  index - Zero-based index into the brain list
*********************************************************/
BrainType luaBrainGetType(int index);


/* ------------------------------------------------------------------ */
/* ML brain singleton (ONNX)                                           */
/* ------------------------------------------------------------------ */

/*********************************************************
*NAME:          mlBrainStartSingleton
*PURPOSE:
*  Loads an ONNX model and starts it as the active brain.
*  Stops any currently running brain first.
*  Returns true on success.
*
*ARGUMENTS:
*  path - Path to the .onnx model file
*  name - Display name (for logging)
*  cs   - ClientSim to drive
*********************************************************/
bool mlBrainStartSingleton(const char *path, const char *name, struct ClientSim *cs);

/*********************************************************
*NAME:          mlBrainStopSingleton
*PURPOSE:
*  Stops the active ONNX brain and frees resources.
*  Safe to call when no ONNX brain is running.
*
*ARGUMENTS: none
*********************************************************/
void mlBrainStopSingleton(void);

/*********************************************************
*NAME:          mlBrainRunSingleton
*PURPOSE:
*  Runs one inference tick for the active ONNX brain.
*  No-op if no ONNX brain is running.
*  Returns true on success.
*
*ARGUMENTS:
*  cs - ClientSim to read/write
*********************************************************/
bool mlBrainRunSingleton(struct ClientSim *cs);

/*********************************************************
*NAME:          mlBrainSingletonIsRunning
*PURPOSE:
*  Returns whether an ONNX brain is currently active.
*
*ARGUMENTS: none
*********************************************************/
bool mlBrainSingletonIsRunning(void);

/* ------------------------------------------------------------------ */
/* Brain settings descriptor                                           */
/* ------------------------------------------------------------------ */

/* Setting value types supported by the UI */
typedef enum {
  LUA_BRAIN_SETTING_BOOL,   /* bool  — rendered as a checkbox      */
  LUA_BRAIN_SETTING_INT,    /* int   — rendered as a slider/input  */
  LUA_BRAIN_SETTING_FLOAT,  /* float — rendered as a slider/input  */
  LUA_BRAIN_SETTING_STRING  /* string — rendered as a text input   */
} LuaBrainSettingType;

/* A single brain setting descriptor */
typedef struct {
  char                id[64];    /* Opaque key passed to set_setting()    */
  char                label[128];/* Human-readable label shown in the UI  */
  LuaBrainSettingType type;

  /* Current value — only the field matching type is valid */
  union {
    bool   b;
    int    i;
    float  f;
    char   s[256];
  } value;

  /* Optional range hint for int/float (ignored when min == max == 0) */
  float range_min;
  float range_max;
} LuaBrainSetting;

/*********************************************************
*NAME:          luaBrainGetSettings
*PURPOSE:
*  Calls brain.settings() on the currently running brain
*  and returns a heap-allocated array of LuaBrainSetting
*  descriptors.  Returns NULL if the brain has no
*  settings() function or no brain is running.
*  The caller must free the array with luaBrainFreeSettings().
*
*ARGUMENTS:
*  out_count - receives the number of entries in the array
*********************************************************/
LuaBrainSetting *luaBrainGetSettings(int *out_count);

/*********************************************************
*NAME:          luaBrainSetSetting
*PURPOSE:
*  Calls brain.set_setting(id, value) on the currently
*  running brain. value is passed as the appropriate Lua
*  type for the setting's declared type.
*
*ARGUMENTS:
*  setting - The setting descriptor (id + type + new value)
*********************************************************/
void luaBrainSetSetting(const LuaBrainSetting *setting);

/*********************************************************
*NAME:          luaBrainFreeSettings
*PURPOSE:
*  Frees an array previously returned by luaBrainGetSettings().
*
*ARGUMENTS:
*  settings - Array to free (may be NULL)
*********************************************************/
void luaBrainFreeSettings(LuaBrainSetting *settings);

/* ------------------------------------------------------------------ */
/* Multi-instance brain API                                            */
/* ------------------------------------------------------------------ */

/* A standalone brain instance bound to a specific ClientSim.
 * Multiple instances can coexist (e.g. one per bot).
 * The singleton GUI brain uses this internally. */
typedef struct {
    struct lua_State *L;        /* Lua VM for this brain */
    struct ClientSim *cs;       /* ClientSim this brain drives */
    bool running;               /* Is the brain active? */
    bool isFirst;               /* First THINK flag */
    const BYTE *worldPtr;       /* get_terrain upvalue (updated per-tick) */
    BrainPathfinder *pathfinder; /* C pathfinder instance (cpf_* globals) */
    BrainWorldSim *worldsim;     /* C world simulator instance (wsim_* globals) */
    /* Per-brain overlay command buffer + the pointer-to-pointer the
     * Lua overlay_* closures hold as upvalue. brainCoreRegisterOverlay
     * captures &overlayPtr so we could swap buffers per tick (we
     * don't, but the indirection is what the API expects). */
    OverlayCmdBuffer  overlay;
    OverlayCmdBuffer *overlayPtr;
    BrainInfo bInfo;            /* Per-instance BrainInfo */
    /* True iff the most recent luaBrainInstanceTick aborted via the
     * tick-budget count hook (Lua error suffix
     * "tick_budget_exceeded"). The producer reads this after the
     * worker returns to decide between the survive-with-wasKilled
     * path and the real-error remove-the-bot path. Reset to false at
     * the top of each tick. */
    bool wasKilled;
    /* How many bots of this brain this machine can run at full strength:
     * the brain's Brain.capacity answer, kept by brain name + version
     * (brain_capacity.h). BRAIN_CAPACITY_UNKNOWN (-1) when not asked. */
    int capacity;
    /* Think-start gap measure (log only): the real clock (us) at
     * luaBrainInstanceTick's entry, after brainDataMakeInfo and after the
     * pathfinder / world sim map set, in the most recent tick. */
    double gapEnterUs;
    double gapInfoUs;
    double gapMapUs;
} LuaBrainInstance;

/* The last think's C time before its Lua call, in parts (us, real clock;
 * log only). Written to the brain's table by luaBrainSetGap. */
typedef struct {
    double preUs;    /* host t0 to luaBrainInstanceTick entry */
    double infoUs;   /* brainDataMakeInfo */
    double mapUs;    /* brainPathfinderSetMap + brainWorldSimSetMap */
    double pushUs;   /* map set to just before the Lua call (info push) */
    double wallUs;   /* host t0 to just before the Lua call */
    double cpuUs;    /* this thread's CPU time over the same span; -1 unknown */
    double callUs;   /* the real clock just before the Lua call */
    int    coast;    /* coastal mask builds so far on this brain */
    int    valid;    /* 1 when the last think reached its Lua call */
} LuaBrainGap;

/*********************************************************
*NAME:          luaBrainInstanceCreate
*PURPOSE:
*  Creates a Lua VM, loads the brain script, registers
*  constants and get_terrain, and calls brain.open().
*  The instance is bound to the given ClientSim.
*  Caller must hold any necessary locks.
*  Returns true on success.
*
*  init is this bot's configuration, read into the
*  BRAIN_INIT Lua global before the brain script runs. It
*  belongs to this VM alone, so bots created one after
*  another each see their own pairs. NULL means no pairs,
*  and BRAIN_INIT is then an empty table.
*********************************************************/
bool luaBrainInstanceCreate(LuaBrainInstance *inst, const char *path,
                            const char *name, struct ClientSim *cs,
                            aiType aiMode, bool debug_mode,
                            int player_num, const ScnTable *init);

/*********************************************************
*NAME:          luaBrainQueryCapacity
*PURPOSE:
*  Loads the brain at path without a game (no brain.open)
*  and returns its capacity answer: how many bots of it
*  this machine can run (brain_capacity.h). The answer is
*  kept, so a later load of the same brain name and
*  version does not ask again. BRAIN_CAPACITY_UNKNOWN (-1)
*  when the brain does not load. For -cputest.
*********************************************************/
int luaBrainQueryCapacity(const char *path, const char *name);

/*********************************************************
*NAME:          luaBrainInstanceCreateSandboxed
*PURPOSE:
*  luaBrainInstanceCreate, but the VM is sandboxed even
*  when --allow-unsafe-brains is on. For the Bot Host
*  inside a client: brains a server placed on a player's
*  computer never get the unsafe libraries.
*********************************************************/
bool luaBrainInstanceCreateSandboxed(LuaBrainInstance *inst, const char *path,
                                     const char *name, struct ClientSim *cs,
                                     aiType aiMode, bool debug_mode,
                                     int player_num, const ScnTable *init);

/*********************************************************
*NAME:          luaBrainInstanceCreateLimited
*PURPOSE:
*  luaBrainInstanceCreate (sandboxed: as
*  luaBrainInstanceCreateSandboxed) for a Bot Host: the
*  brain's top-level code with the modules it requires,
*  its capacity code and brain.open run without the
*  LuaJIT compiler (brainCapacityJitOff) and stop with
*  an error once budgetMs pass for all three together (0:
*  no time limit; the capacity code also keeps its own
*  BRAIN_CAPACITY_LUA_BUDGET_MS) or once *abortFlag is
*  not 0 (NULL: none). The JIT is as it was again for
*  the game, on every way out.
*********************************************************/
struct SDL_AtomicInt;
bool luaBrainInstanceCreateLimited(LuaBrainInstance *inst, const char *path,
                                   const char *name, struct ClientSim *cs,
                                   aiType aiMode, bool debug_mode,
                                   int player_num, const ScnTable *init,
                                   bool sandboxed, unsigned budgetMs,
                                   struct SDL_AtomicInt *abortFlag);

/*********************************************************
*NAME:          luaBrainQueryCapacityLimited
*PURPOSE:
*  luaBrainQueryCapacity for the Bot Host inside a client:
*  the VM is sandboxed, runs without the LuaJIT compiler,
*  and the brain's chunk and capacity code together stop
*  with an error after budgetMs (0: no time limit) or once
*  *abortFlag is not 0 (NULL: none). A brain that errors,
*  loops, or throws from an __index cannot crash or freeze
*  the caller; the answer is then BRAIN_CAPACITY_UNKNOWN or
*  the default.
*********************************************************/
struct SDL_AtomicInt;
int luaBrainQueryCapacityLimited(const char *path, const char *name,
                                 unsigned budgetMs,
                                 struct SDL_AtomicInt *abortFlag);

/*********************************************************
*NAME:          luaBrainsSetRunScript
*PURPOSE:
*  Sets a Lua script path for --run-script mode.
*  When non-empty, RUN_SCRIPT_PATH is injected as a Lua
*  global so Brain.open can dofile() the script and exit.
*  Call before any brain instance is created.
*
*  Threading: set once at startup, before any brain instance
*  is created. The path is captured into the per-brain
*  RUN_SCRIPT_PATH Lua global at luaBrainInstanceCreate()
*  time; modification after the first instance exists has no
*  effect on already-created brains.
*********************************************************/
void luaBrainsSetRunScript(const char *path);

/*********************************************************
*NAME:          luaBrainsSetProfile
*PURPOSE:
*  Three-flag profiling toggle:
*    profile     — drives BRAIN_PROFILE Lua global. When true,
*                  the brain emits opt() phase markers and
*                  populates opt.last_sections so the BrainTest
*                  Y panel time bar has data.
*    profile_log — drives BRAIN_PROFILE_LOG. When true, optimize.lua
*                  flushes per-tick blocks to optimize.log and
*                  performance.ticks.log. Implies profile.
*    pool_viz    — drives BRAIN_POOL_VIZ (OR'd with debug mode).
*                  When true, the brain builds pool-breakdown
*                  strings so a recording's "P" replay window has
*                  data. Decoupled from profile_log so a headless
*                  profiling run (winbolods -profile-log) can ask
*                  for timings ONLY, without the pool-string GC
*                  cost skewing the numbers it's measuring.
*
*  Threading: set once at startup, before any brain instance
*  is created. Captured into the per-brain Lua globals at
*  luaBrainInstanceCreate() time; later modification has no
*  effect on already-created brains.
*********************************************************/
void luaBrainsSetProfile(int profile, int profile_log, int pool_viz);

/* Selective brain-debug output streams (winbolods -bd-noviz / -bd-nopool /
 * -bd-noprint2 / -bd-nojsonl). -brain-debug implies all four ON; call before
 * bots are created to silence individual streams while BRAIN_DEBUG_MODE
 * stays on. print2 → _PRINT2_ENABLED, pool → BRAIN_POOL_VIZ,
 * viz → _BT_VIZ_COLLECT="off", jsonl → BRAIN_LOG_JSON/_JSONL_LOGGER_ENABLED. */
void luaBrainsSetDebugParts(int print2_on, int pool_on, int viz_on, int jsonl_on);
void luaBrainsGetDebugParts(int *print2_on, int *pool_on, int *viz_on,
                            int *jsonl_on);

/* A folder sandboxed brains may also open files in (NULL or "" for none).
 * The Bot Host sets its recordings folder so print2 logs can be written
 * there; nothing else sets it. */
void luaBrainsSetExtraWriteRoot(const char *dir);

/* Drives the BRAIN_INSTR_PROFILE Lua global. When set, GoalHunter runs its
 * sampling profiler around each think and writes per-bot p<N>_profile.tsv.
 * Set once at startup before any brain instance is created. */
void luaBrainsSetInstrProfile(int enabled);

/*********************************************************
*NAME:          luaBrainsSetLogJson
*PURPOSE:
*  Drives the BRAIN_LOG_JSON Lua global. When true, the
*  brain opens its JSONL behavior trace files (brain_p<N>.jsonl,
*  goal_player<N>.log) and emits per-tick decision events.
*  Independent of profile/profile-log: behavior trace is about
*  decisions, not performance.
*********************************************************/
void luaBrainsSetLogJson(int enable);

/*********************************************************
*NAME:          luaBrainsSetAllowUnsafe
*PURPOSE:
*  Opt-out switch for the brain Lua sandbox. When 0 (the
*  default for the GUI client and dedicated server), each
*  brain VM is created with a restricted standard library:
*  no io, no os.execute/remove/rename/exit, no load/loadfile/
*  dofile, no package.loadlib or native loaders, and only
*  debug.traceback/getinfo. File access is limited to the
*  brain's own directory via brain_read()/brain_load_data().
*  When non-zero, the full luaL_openlibs() surface is opened
*  (legacy behavior) — for trusted hosts (BrainTest) or users
*  who pass --allow-unsafe-brains.
*
*  Threading: set once at startup, before any brain instance
*  is created. Captured per-brain at luaBrainInstanceCreate()
*  time; later modification has no effect on existing brains.
*********************************************************/
void luaBrainsSetAllowUnsafe(int enable);

/*********************************************************
*NAME:          luaBrainsSetNextInitArg
*PURPOSE:
*  Stages an optional per-bot init argument for the NEXT
*  brain instance created. When non-empty, the string is
*  injected as the BRAIN_INIT_ARG Lua global (nil otherwise)
*  before the brain's init script runs, so a brain can branch
*  on it "if it supports it". Drives the [..] suffix of the
*  shared -bot-init CLI flag.
*
*  Consume-once: luaBrainInstanceCreate() reads the staged
*  value, sets BRAIN_INIT_ARG, then clears it — so it applies
*  only to the immediately-following create and the next brain
*  defaults back to nil unless re-staged. Set it right before
*  each botManagerAddBot / serverSimCreateBot call.
*********************************************************/
void luaBrainsSetNextInitArg(const char *arg);

/*********************************************************
*NAME:          luaBrainsPeekNextInitArg
*PURPOSE:
*  Reads back whatever luaBrainsSetNextInitArg last staged
*  (an empty string when nothing is staged, never NULL) so a
*  caller can APPEND to it rather than clobber it. bot_manager
*  uses this to add the lobby's per-bot "difficulty=" token to
*  a CLI -bot-init arg instead of replacing it.
*
*  Read-only: the value is still consumed (and cleared) by the
*  next luaBrainInstanceCreate. The returned pointer is the
*  module's own buffer, valid until the next Set/create call.
*********************************************************/
const char *luaBrainsPeekNextInitArg(void);

/*********************************************************
*NAME:          luaBrainsSetNextStartEngineTick
*PURPOSE:
*  Stages the server sim's current tick for the NEXT brain
*  instance created; luaBrainInstanceCreate() injects it as
*  the BRAIN_START_ENGINE_TICK Lua global.
*
*  A brain's own tick counter restarts at 0 on every create,
*  so in a game where bots are re-created mid-session (a
*  Survival wave respawn) every life re-uses the same tick
*  numbers and the logs of five lives are indistinguishable.
*  With this the brain seeds its counter from the game clock
*  instead, and its tick numbers are unique for the session.
*
*  Consume-once: the create reads the staged value, injects
*  it, then resets it to 0 — so a host that never stages one
*  gets 0, the correct game-start value. The global is always
*  a number, never nil. Set it right before each
*  botManagerAddBot / botManagerReloadBrain call.
*********************************************************/
void luaBrainsSetNextStartEngineTick(unsigned int tick);

/* Buffer size for a BRAIN_INIT_ARG string — 127 usable bytes plus the NUL.
 * The staged buffer inside luabrainshandler.c and every BotInitSlot.arg use
 * this one size, so a token that fits one fits the other. */
#define BRAIN_INIT_ARG_MAX 128

/* One resolved bot from a -bot-init spec. Indexed by player id. The [..]
 * suffix is kept twice on purpose: `init` is the parsed BRAIN_INIT table a
 * scenario-aware host reads, `arg` is the same text unparsed, which is what
 * the GoalHunter brains read as BRAIN_INIT_ARG and what bot_manager appends
 * its mode= / difficulty= tokens to. */
typedef struct {
  char     path[512];              /* brain/init.lua path for this bot   */
  char     arg[BRAIN_INIT_ARG_MAX];/* BRAIN_INIT_ARG text, or "" if none */
  ScnTable init;                   /* BRAIN_INIT pairs, empty if none    */
  int      covered;                /* 1 if a -bot-init entry named this id */
  char     name[SCN_TABLE_VALUE_LEN]; /* the [name=..] key, "" if none; taken
                                         out of init and arg so the brain
                                         never sees it */
} BotInitSlot;

/*********************************************************
*NAME:          luaBrainsParseBotInitSpec
*PURPOSE:
*  Parses the shared -bot-init CLI spec into a per-player-id
*  table so winbolods and BrainTest behave identically. Spec
*  is a comma-separated list of:
*
*     <id-range>=<path>[<arg>]
*
*  where <id-range> is "a-b" (inclusive) or a single "n",
*  <path> is a literal brain/init.lua path, and the optional
*  bracketed [<arg>] becomes that bot's init table, through
*  scnTableFromArgText: ';'-separated "key=value" pairs, a
*  bare token being the value "1". E.g.
*
*     0-3=brains/GoalHunter/init.lua,4-5=brains/Foo/init.lua[llm]
*
*  The caller pre-fills `slots` for every id with the default
*  brain path and an empty table; this overwrites only the ids
*  named in the spec and sets their `covered` flag. Commas
*  separate entries, so paths must not contain commas — which
*  is why an [<arg>] with several pairs separates them with
*  ';' (e.g. [ammoless;deprive=100]).
*
*  One key is the host's, not the brain's: [name=HELM] goes into
*  the slot's `name` and is removed from `init` and `arg`, so a
*  bot given a name gets the same init table, byte for byte, as
*  one without. winbolods names such a bot "<name> p<id>".
*
*  Returns true on a well-formed spec; on a malformed entry it
*  logs to stderr and returns false (leaving slots partially
*  applied — caller should treat false as fatal).
*********************************************************/
bool luaBrainsParseBotInitSpec(const char *spec, BotInitSlot *slots, int maxN);

/*********************************************************
*NAME:          luaBrainInstanceTick
*PURPOSE:
*  Runs one brain think cycle: populates BrainInfo from
*  the bound ClientSim, calls brain.think(), extracts
*  outputs back into the ClientSim. Returns false on
*  Lua error (caller should destroy the instance).
*********************************************************/
bool luaBrainInstanceTick(LuaBrainInstance *inst);

/*********************************************************
*NAME:          luaBrainInstanceDestroy
*PURPOSE:
*  Calls brain.close() and destroys the Lua VM.
*  Safe to call on an already-destroyed or zero-init'd
*  instance.
*********************************************************/
void luaBrainInstanceDestroy(LuaBrainInstance *inst);

/*********************************************************
*NAME:          luaBrainSetTickInputs
*PURPOSE:
*  Writes the per-tick host-provided inputs onto the brain's
*  Lua table:
*    brain.lastThinkMs - wall-clock cost of the previous tick
*    brain.targetMs    - per-bot budget for the current tick
*    brain.wasKilled   - set when the previous tick was forced
*                        to abort (always false today; see plan
*                        for the kill-on-overrun follow-up)
*  Brains may read these to scale their work voluntarily; they
*  are not required to do so.
*
*  Producer-thread only — pushes / pops on the brain's own
*  lua_State while the bot's worker thread is idle, so no
*  cross-thread Lua access happens. Stack-balanced (pops every
*  value it pushes).
*
*  tierOverride (1..10) pins the brain's capacity tier by setting
*  the _BT_TIER_OVERRIDE global the brain already honours; 0 clears
*  it and restores the dynamic controller.
*
*  hostTier (1..10) is written as brain.host_tier: the one tier the
*  host picked for all its bots (CAPACITY_HOST_TIER). Anything else
*  writes nothing.
*********************************************************/
void luaBrainSetTickInputs(LuaBrainInstance *inst,
                           double lastThinkMs,
                           double targetMs,
                           bool   wasKilled,
                           int    tierOverride,
                           int    hostTier);

/*********************************************************
*NAME:          luaBrainGetHostTierCfg
*PURPOSE:
*  Reads the host tier values a brain sent on its brain table:
*  out[0] brain.host_drop_hold_s, out[1] host_raise_hold_s,
*  out[2] host_drop_ratio, out[3] host_raise_ratio,
*  out[4] host_drop_cheaper_only (0/1), out[5]
*  host_drop_cheaper_min. False (out
*  partly written) when the brain has not sent all four.
*  Producer-thread only, like luaBrainSetTickInputs.
*********************************************************/
bool luaBrainGetHostTierCfg(LuaBrainInstance *inst, double out[6]);

/*********************************************************
*NAME:          luaBrainSetDeadline
*PURPOSE:
*  Writes this think's kill deadline and the last think's
*  return times onto the brain's Lua table, all in brainClockUs
*  units (us):
*    brain.deadline_us  - the clock value at which this think is
*                         killed (real or model clock)
*    brain.last_ret_us  - the clock when the last think's Lua
*                         call returned
*    brain.last_post_us - the C time after that return up to the
*                         last think's end
*  Called on the bot's worker just before the think, on the
*  brain's own lua_State. Raw writes; stack-balanced.
*********************************************************/
void luaBrainSetDeadline(LuaBrainInstance *inst, double deadlineUs,
                         double lastRetUs, double lastPostUs);

/*********************************************************
*NAME:          luaBrainSetGap
*PURPOSE:
*  Writes the last think's C time before its Lua call onto the
*  brain's table (log only): brain.gap_pre_us, gap_info_us,
*  gap_map_us, gap_push_us, gap_wall_us, gap_cpu_us, gap_call_us,
*  gap_coast, gap_valid. Called on the bot's worker before the
*  think, next to luaBrainSetDeadline. Raw writes; stack-balanced.
*********************************************************/
void luaBrainSetGap(LuaBrainInstance *inst, const LuaBrainGap *g);

/*********************************************************
*NAME:          luaBrainSeedRandom
*PURPOSE:
*  Calls math.randomseed(seed) on the brain's Lua state, so
*  math.random is reproducible across runs. Best-effort: a brain
*  without a math table, or an erroring randomseed, is ignored.
*
*  Call once per instance, after creation. Producer-thread only.
*********************************************************/
void luaBrainSeedRandom(LuaBrainInstance *inst, long seed);

/*********************************************************
*NAME:          luaBrainSetDefaultRandomSeed
*PURPOSE:
*  Host-controlled base seed applied inside luaBrainInstanceCreate,
*  BEFORE brain.open runs; 0 (the default) leaves the VM alone.
*  Each instance gets base + its player number.
*
*  Must be applied before open, not after create returns: brains
*  draw during open (GoalHunter's replan_offset staggers its whole
*  replan cadence off one such draw), and those draws are exactly
*  what needs to be reproducible.
*********************************************************/
void luaBrainSetDefaultRandomSeed(long base);

/*********************************************************
*NAME:          luaBrainSetDefaultJitOff
*PURPOSE:
*  1: each new brain VM turns the LuaJIT JIT off before any brain code
*  runs (-brain-model-kill, so the count hook is never skipped inside
*  compiled code). 0 (the default) leaves the VM alone. No-op under
*  PUC Lua.
*********************************************************/
void luaBrainSetDefaultJitOff(int off);

/*********************************************************
*NAME:          luaBrainInstanceSetDebugMode
*PURPOSE:
*  Updates the BRAIN_DEBUG_MODE Lua global on this instance's
*  VM. Lets BrainTest toggle between "viz-supporting work
*  active" and "production-mode skip" at runtime, so the user
*  can feel the perf cost of debug-only allocations without
*  reloading the brain.
*
*  Note: the brain source itself is whichever was loaded at
*  construction (brains/<bot>/init.lua for debug=true,
*  brains/<bot>/opt/init.lua for debug=false). This setter
*  only flips the runtime gate — `if BRAIN_DEBUG_MODE then`
*  blocks in the un-stripped source will start/stop executing.
*  In stripped opt/ source those blocks were removed by
*  lua_strip and the toggle has no effect.
*********************************************************/
void luaBrainInstanceSetDebugMode(LuaBrainInstance *inst, bool enabled);

/*********************************************************
*NAME:          luaBrainInstanceGetSettings
*PURPOSE:
*  Calls brain.settings() on this instance's Lua VM.
*  Returns a heap-allocated array (free with
*  luaBrainFreeSettings). NULL if no settings function.
*********************************************************/
LuaBrainSetting *luaBrainInstanceGetSettings(LuaBrainInstance *inst,
                                             int *out_count);

/*********************************************************
*NAME:          luaBrainInstanceSetSetting
*PURPOSE:
*  Calls brain.set_setting(id, value) on this instance.
*********************************************************/
void luaBrainInstanceSetSetting(LuaBrainInstance *inst,
                                const LuaBrainSetting *setting);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LUA_BRAINS_HANDLER_H */
