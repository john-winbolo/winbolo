/*
 * The limit on a brain's code while a Bot Host makes its game VM
 * (luaBrainInstanceCreateLimited in luabrainshandler.c).
 *
 * The unit binary has a stub in place of luabrainshandler.c, so these
 * cases make a plain VM and take it through the same steps that function
 * takes for a game VM with a limit, with the same calls from
 * brain_capacity_lua.c: brainCapacityJitOff and brainCapacityLimitSet, the
 * brain's top-level code, its capacity code under a limit of its own,
 * brain.open under the time left, then brainCapacityLimitClear and
 * brainCapacityJitRestore on every way out. No file is written.
 *
 * run_brain_limit_open_loop_stopped
 *      a brain.open that never returns, also one that calls jit.on()
 *      first, is stopped inside the limit; so is one stopped by the host's
 *      stop flag with no time limit; a capacity() that turns the JIT on
 *      and never returns gives the default and the brain still opens.
 * run_brain_limit_chunk_pcall_loop_stopped
 *      top-level code that runs a loop inside pcall, again and again, is
 *      stopped inside the limit; so is a loop inside a coroutine that a
 *      pcall catches (on PUC-Lua each coroutine has its own hook).
 * run_brain_limit_jit_state_restored
 *      a normal brain loads; while its code runs, "jit" is still a table
 *      and jit.off(true, true) for one function works; afterwards the
 *      brain has its own jit table back, the JIT is on or off as before,
 *      and no hook is left. A brain that calls jit.off() for the whole
 *      engine gets the JIT off afterwards. On PUC-Lua only the load and
 *      the hook are checked.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#include "brain_capacity.h"
#include "test_harness.h"

/* The limit the cases use: long enough for a normal brain, short enough
 * that each case ends well inside a second. */
#define BL_LIMIT_MS 200u
/* A stopped case must end inside this, with room for a loaded machine. */
#define BL_MAX_MS 3000u

typedef enum {
    BL_OPENED = 0,  /* the brain loaded and brain.open returned */
    BL_CHUNK_FAILED,
    BL_NO_TABLE,
    BL_OPEN_FAILED
} BlResult;

/* The JIT engine state: 1 on, 0 off, -1 no jit library (PUC-Lua). */
static int bl_jit_status(lua_State *L) {
    int on = -1;
    lua_getglobal(L, "jit");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "status");
        if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0) {
            on = lua_toboolean(L, -1) ? 1 : 0;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return on;
}

static int bl_left(unsigned budgetMs, Uint64 start) {
    Uint64 used = SDL_GetTicks() - start;
    if (budgetMs == 0) return 0;
    return used >= budgetMs ? 1 : (int)(budgetMs - (unsigned)used);
}

/* The steps of brain_instance_create for a game VM with a limit, on L. */
static BlResult bl_create(lua_State *L, const char *src, unsigned budgetMs,
                          SDL_AtomicInt *abortFlag) {
    Uint64 start = SDL_GetTicks();
    bool wasOn;
    BlResult r = BL_OPENED;
    unsigned capMs;
    int top = lua_gettop(L);

    wasOn = brainCapacityJitOff(L);
    brainCapacityLimitSet(L, budgetMs, abortFlag);
    if (luaL_loadstring(L, src) != 0 || lua_pcall(L, 0, 1, 0) != 0) {
        r = BL_CHUNK_FAILED;
        goto end;
    }
    if (!lua_istable(L, -1)) {
        r = BL_NO_TABLE;
        goto end;
    }
    lua_setglobal(L, "brain");

    capMs = (unsigned)bl_left(budgetMs, start);
    if (capMs == 0 || capMs > BRAIN_CAPACITY_LUA_BUDGET_MS) {
        capMs = BRAIN_CAPACITY_LUA_BUDGET_MS;
    }
    brainCapacityLimitClear(L);
    (void)brainCapacityResolveLuaEx(L, NULL, "brain_limit_test", capMs, abortFlag);
    brainCapacityLimitSet(L, (unsigned)bl_left(budgetMs, start), abortFlag);

    lua_getglobal(L, "brain");
    lua_getfield(L, -1, "open");
    if (lua_isfunction(L, -1)) {
        if (lua_pcall(L, 0, 0, 0) != 0) r = BL_OPEN_FAILED;
    }
end:
    brainCapacityLimitClear(L);
    brainCapacityJitRestore(L, wasOn);
    lua_settop(L, top);
    return r;
}

static void bl_setup(void) {
    brainCapacityClear();
    brainCapacitySetMachineFromTest("Ut CPU", 6, 6, 30000.0, 150000.0);
}

/* Makes a VM, runs src through bl_create, and closes it. *ms: the time it
 * took; *hookLeft: a hook was still set after. */
static BlResult bl_run(const char *src, unsigned budgetMs,
                       SDL_AtomicInt *abortFlag, unsigned *ms,
                       bool *hookLeft) {
    lua_State *L = luaL_newstate();
    Uint64 t0;
    BlResult r;

    if (L == NULL) return BL_CHUNK_FAILED;
    luaL_openlibs(L);
    t0 = SDL_GetTicks();
    r = bl_create(L, src, budgetMs, abortFlag);
    if (ms != NULL) *ms = (unsigned)(SDL_GetTicks() - t0);
    if (hookLeft != NULL) *hookLeft = lua_gethook(L) != NULL;
    lua_close(L);
    return r;
}

int run_brain_limit_open_loop_stopped(void) {
    SDL_AtomicInt stop;
    unsigned ms = 0;
    bool hookLeft = true;
    BlResult r;

    bl_setup();

    /* brain.open never returns. */
    r = bl_run("return { open = function() while true do end end }",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_OPEN_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);
    UT_ASSERT(!hookLeft);

    /* brain.open turns the JIT on first, then never returns. */
    r = bl_run("return { open = function()\n"
               "  if jit and jit.on then jit.on() end\n"
               "  local n = 0\n"
               "  while true do n = n + 1 end\n"
               "end }",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_OPEN_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);
    UT_ASSERT(!hookLeft);

    /* brain.open catches the stop with pcall and goes on. */
    r = bl_run("return { open = function()\n"
               "  while true do pcall(function() while true do end end) end\n"
               "end }",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_OPEN_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);

    /* The host's stop flag, with no time limit. */
    SDL_SetAtomicInt(&stop, 1);
    r = bl_run("return { open = function() while true do end end }",
               0, &stop, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_OPEN_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);
    UT_ASSERT(!hookLeft);

    /* capacity() turns the JIT on and never returns: the default answer,
     * and the brain still opens. */
    r = bl_run("return { version = '1',\n"
               "  capacity = function()\n"
               "    if jit and jit.on then jit.on() end\n"
               "    local n = 0\n"
               "    while true do n = n + 1 end\n"
               "  end,\n"
               "  open = function() end }",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_OPENED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);
    UT_ASSERT(!hookLeft);

    brainCapacityClear();
    return 0;
}

int run_brain_limit_chunk_pcall_loop_stopped(void) {
    unsigned ms = 0;
    bool hookLeft = true;
    BlResult r;

    bl_setup();

    /* Top-level code: a loop inside pcall, run again each time it stops. */
    r = bl_run("while true do pcall(function() while true do end end) end\n"
               "return {}",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_CHUNK_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);
    UT_ASSERT(!hookLeft);

    /* The same with xpcall and a handler that returns. */
    r = bl_run("while true do\n"
               "  xpcall(function() while true do end end,\n"
               "         function(e) return e end)\n"
               "end\n"
               "return {}",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_CHUNK_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);

    /* A loop inside a coroutine, the error caught by pcall. */
    r = bl_run("while true do\n"
               "  pcall(coroutine.wrap(function() while true do end end))\n"
               "end\n"
               "return {}",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_CHUNK_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);

    /* A loop inside a coroutine made by the chunk and run by brain.open. */
    r = bl_run("local co = coroutine.create(function() while true do end end)\n"
               "return { open = function()\n"
               "  while true do coroutine.resume(co) end\n"
               "end }",
               BL_LIMIT_MS, NULL, &ms, &hookLeft);
    UT_ASSERT_MSG(r == BL_OPEN_FAILED, "result %d", (int)r);
    UT_ASSERT_MSG(ms < BL_MAX_MS, "took %u ms", ms);

    brainCapacityClear();
    return 0;
}

int run_brain_limit_jit_state_restored(void) {
    lua_State *L;
    int before, after, during = -2, ref;
    bool same = false, hookLeft = true;
    BlResult r;

    bl_setup();

    L = luaL_newstate();
    UT_ASSERT(L != NULL);
    luaL_openlibs(L);
    before = bl_jit_status(L);
    lua_getglobal(L, "jit");
    ref = luaL_ref(L, LUA_REGISTRYINDEX);
    r = bl_create(L,
        /* What a module of GoalHunter does at its top level, and what its
         * brain.open reads. */
        "if jit and jit.off then jit.off(true, true) end\n"
        "SEEN_JIT = jit ~= nil\n"
        "SEEN_STATUS = jit and jit.status and jit.status() or false\n"
        "local function work() local s = 0 for i = 1, 1000 do s = s + i end"
        " return s end\n"
        "return { version = '1',\n"
        "  capacity = function() return 2 end,\n"
        "  open = function() OPEN_JIT = jit ~= nil; OPENED = work() end }",
        BL_LIMIT_MS * 10, NULL);
    after = bl_jit_status(L);
    hookLeft = lua_gethook(L) != NULL;
    lua_getglobal(L, "jit");
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    same = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    luaL_unref(L, LUA_REGISTRYINDEX, ref);
    lua_getglobal(L, "OPENED");
    UT_ASSERT_MSG(r == BL_OPENED, "result %d", (int)r);
    UT_ASSERT(lua_tointeger(L, -1) == 500500);
    lua_pop(L, 1);
    if (before >= 0) {
        lua_getglobal(L, "SEEN_JIT");
        lua_getglobal(L, "OPEN_JIT");
        lua_getglobal(L, "SEEN_STATUS");
        during = lua_toboolean(L, -1) ? 1 : 0;
        UT_ASSERT(lua_toboolean(L, -3) && lua_toboolean(L, -2));
        lua_pop(L, 3);
        /* The engine was off while the brain's code ran. */
        UT_ASSERT_MSG(during == 0, "status while held %d", during);
    }
    lua_close(L);
    UT_ASSERT(!hookLeft);
    UT_ASSERT(same);
    UT_ASSERT_MSG(after == before, "JIT before %d, after %d", before, after);

    /* A brain that turns the whole engine off keeps it off. */
    if (before == 1) {
        L = luaL_newstate();
        UT_ASSERT(L != NULL);
        luaL_openlibs(L);
        r = bl_create(L,
            "jit.off()\n"
            "return { open = function() end }",
            BL_LIMIT_MS * 10, NULL);
        after = bl_jit_status(L);
        lua_close(L);
        UT_ASSERT_MSG(r == BL_OPENED, "result %d", (int)r);
        UT_ASSERT_MSG(after == 0, "JIT after %d", after);
    }

    brainCapacityClear();
    return 0;
}
