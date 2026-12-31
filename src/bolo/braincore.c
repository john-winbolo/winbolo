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
 *Name:          Brain Core
 *Filename:      braincore.c
 *Author:        John Morrison
 *Purpose:
 *  Shared Lua brain helpers used by both client and server.
 *  Extracted from luabrainshandler.c — no client globals.
 *********************************************************/

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <stdarg.h>
#include <stdint.h>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <process.h>  /* _getpid */
#define brc_getpid() _getpid()
#else
#include <unistd.h>
#define brc_getpid() getpid()
#endif
#if defined(_WIN32)
/* brainThreadCpuUs's thread CPU read, declared here (as in bot_manager.c)
 * to keep windows.h out of this file. */
__declspec(dllimport) int __stdcall QueryThreadCycleTime(void *thread, unsigned long long *cycles);
__declspec(dllimport) void * __stdcall GetCurrentThread(void);
#endif
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>

#include "global.h"
#include "brain.h"
#include "brain_overlay.h"
#include "shells.h"
#include "client_enums.h"  /* sndEffects */
#include "util.h"
#include "braincore.h"
#include "brain_pathfinder.h"
/* botManagerLastKillSite() — the budget hook's captured "<src>:<line>",
 * used to label the partial print2 flush on the kill path below. Same
 * static lib (bolo_static), so no new link dependency. */
#include "bot_manager.h"
#include "brain_units.h"  /* brainClockUs: the model clock (-brain-model-clock) */
#include "tank.h"  /* tankModPct. The movement rates themselves arrive on
                    * the pathfinder each think, so the stop predictor and
                    * the engine cannot drift apart */
#include "../common/wb_log.h"

/* C-side pill_grid from the gh_threat brain module (same link unit). */
extern float *naThreatGetPillGrid(lua_State *L);

/* ------------------------------------------------------------------ */
/* clock_us — high-resolution timer for Lua profiling                  */
/* ------------------------------------------------------------------ */

/* bt_yield — calls host event-pump callback; no-op if not set. */
static void (*g_yield_cb)(void) = NULL;
void brainCoreSetYieldCallback(void (*cb)(void)) { g_yield_cb = cb; }
static int l_bt_yield(lua_State *L) {
  (void)L;
  if (g_yield_cb) g_yield_cb();
  return 0;
}

static int l_clock_us(lua_State *L) {
  /* Microseconds as a Lua number (double has 53 bits of mantissa, good
   * for ~285 years of microseconds before precision loss). The real
   * high-resolution clock, or with -brain-model-clock the model clock. */
  lua_pushnumber(L, brainClockUs());
  return 1;
}

/* os.clock under -brain-model-clock: model seconds, so the model clock is
 * the only clock the brain sees. */
static int l_model_os_clock(lua_State *L) {
  lua_pushnumber(L, brainClockUs() / 1000000.0);
  return 1;
}

/* ------------------------------------------------------------------ */
/* get_terrain C closure with upvalue                                   */
/* ------------------------------------------------------------------ */

static int l_get_terrain_upvalue(lua_State *L) {
  const BYTE **worldPtrPtr = (const BYTE **)lua_touserdata(L, lua_upvalueindex(1));
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  if (worldPtrPtr == NULL || *worldPtrPtr == NULL || x < 0 || x > 255 || y < 0 || y > 255) {
    lua_pushinteger(L, 0);
  } else {
    lua_pushinteger(L, (*worldPtrPtr)[y * 256 + x]);
  }
  return 1;
}

/* ------------------------------------------------------------------ */
/* Per-brain init table                                                */
/* ------------------------------------------------------------------ */

void brainCoreGetGlobalRaw(lua_State *L, const char *name) {
#ifdef WINBOLO_LUAJIT
  lua_pushvalue(L, LUA_GLOBALSINDEX);
#else
  lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
#endif
  lua_pushstring(L, name);
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

void brainCoreSetGlobalRaw(lua_State *L, const char *name) {
#ifdef WINBOLO_LUAJIT
  lua_pushvalue(L, LUA_GLOBALSINDEX);
#else
  lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
#endif
  lua_pushstring(L, name);
  lua_pushvalue(L, -3);
  lua_rawset(L, -3);
  lua_pop(L, 2);
}

/* Push t[key] for the table on the stack top, with no metamethod. */
static void brc_raw_field(lua_State *L, const char *key) {
  lua_pushstring(L, key);
  lua_rawget(L, -2);
}

/* t[key] for arguments t and key, under a lua_pcall, so a brain that inherits a
 * method through __index still gets it and one whose __index raises only fails
 * this call. */
static int brc_protected_field(lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_getfield(L, 1, luaL_checkstring(L, 2));
  return 1;
}

void brainCoreSetInitTable(lua_State *L, const ScnTable *init) {
  int n = (init != NULL) ? (int)init->count : 0;
  int i;

  if (n > SCN_TABLE_MAX) n = SCN_TABLE_MAX;
  lua_createtable(L, 0, n);
  for (i = 0; i < n; i++) {
    if (init->kv[i].key[0] == '\0') continue;
    /* A key the table holds more than once (the -bot-init text keeps each
     * cfg=NAME=VALUE token as its own pair) becomes one field that reads
     * back as the original tokens: "A=1;cfg=B=2". A brain that flattens
     * BRAIN_INIT to "key=value" text and splits it on ';' then sees
     * cfg=A=1;cfg=B=2, every token, in the order written. */
    lua_getfield(L, -1, init->kv[i].key);
    if (lua_isstring(L, -1)) {
      lua_pushliteral(L, ";");
      lua_pushstring(L, init->kv[i].key);
      lua_pushliteral(L, "=");
      lua_pushstring(L, init->kv[i].value);
      lua_concat(L, 5);
    } else {
      lua_pop(L, 1);
      lua_pushstring(L, init->kv[i].value);
    }
    lua_setfield(L, -2, init->kv[i].key);
  }
  brainCoreSetGlobalRaw(L, "BRAIN_INIT");
}

/* The same table, handed to a brain that is already running.

   Two steps, and the first of them always happens: BRAIN_INIT is rebuilt, so
   a brain that reads the global anywhere reads the new pairs from here on.
   Then, if the brain has written a Brain.on_init, it is called with that same
   table, which is how a brain acts on the change rather than waiting to be
   asked for the global again.

   A brain without one is not a fault: the global is the contract and on_init
   is the invitation. A brain whose on_init raises is not the caller's fault
   either — the error is reported and the round carries on, because a scenario
   handing a bot new orders must not be able to kill it.

   Answers whether on_init ran to completion, which is what a caller that
   wants to log the difference reads. Everything else — no state, no Brain
   table, an on_init that is not a function — answers false with the global
   written all the same. */
bool brainCoreUpdateInitTable(lua_State *L, const ScnTable *init,
                              char *why, size_t whyLen) {
  int top;

  if (why != NULL && whyLen > 0) why[0] = '\0';
  if (L == NULL) return false;

  brainCoreSetInitTable(L, init);

  /* The brain's own table is the global 'brain', which the loader sets from
     what the brain's chunk returned — the same global brainCoreCallThink
     reads think off. A brain file usually calls its own table Brain; that
     name is a local of the file and is not here. */
  top = lua_gettop(L);
  brainCoreGetGlobalRaw(L, "brain");
  if (!lua_istable(L, -1)) {
    lua_settop(L, top);
    return false;
  }
  lua_pushcfunction(L, brc_protected_field);
  lua_pushvalue(L, -2);
  lua_pushstring(L, "on_init");
  if (lua_pcall(L, 2, 1, 0) != LUA_OK) {
    if (why != NULL && whyLen > 0) {
      const char *msg = lua_tostring(L, -1);
      snprintf(why, whyLen, "%s", msg != NULL ? msg : "unknown error");
    }
    lua_settop(L, top);
    return false;
  }
  if (!lua_isfunction(L, -1)) {
    lua_settop(L, top);
    return false;
  }
  /* The argument is the global just written rather than a second build of the
     same pairs, so what the brain is handed and what it reads back off
     BRAIN_INIT are one table. */
  brainCoreGetGlobalRaw(L, "BRAIN_INIT");
  if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
    if (why != NULL && whyLen > 0) {
      const char *msg = lua_tostring(L, -1);
      snprintf(why, whyLen, "%s", msg != NULL ? msg : "unknown error");
    }
    lua_settop(L, top);
    return false;
  }
  lua_settop(L, top);
  return true;
}

/* ------------------------------------------------------------------ */
/* The hint table, and the handler it is handed to                     */
/* ------------------------------------------------------------------ */

BrainHintResult brainCoreCallScenarioHint(lua_State *L, const ScnTable *hint,
                                          char *err, size_t errCap) {
  int n = (hint != NULL) ? (int)hint->count : 0;
  int i;

  if (err != NULL && errCap > 0) err[0] = '\0';
  if (L == NULL) return BRAIN_HINT_NO_HANDLER;
  if (n > SCN_TABLE_MAX) n = SCN_TABLE_MAX;

  brainCoreGetGlobalRaw(L, "on_scenario_hint");
  if (!lua_isfunction(L, -1)) {
    /* A brain that does not take hints. The scenario named a seat, not a
       brain, and it cannot know which brains a server runs, so this is
       nothing happening rather than something going wrong. */
    lua_pop(L, 1);
    return BRAIN_HINT_NO_HANDLER;
  }

  /* The pairs go onto the stack one at a time and the handler is called with
     the table they built. Never as a source chunk: the keys and the values
     are a scenario author's bytes, and composing Lua out of them would be
     running an author's text as code inside the brain's VM. It is also the
     reason brainCoreSetInitTable above builds its table this way. */
  lua_createtable(L, 0, n);
  for (i = 0; i < n; i++) {
    if (hint->kv[i].key[0] == '\0') continue;
    lua_pushstring(L, hint->kv[i].value);
    lua_setfield(L, -2, hint->kv[i].key);
  }

  if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
    if (err != NULL && errCap > 0) {
      const char *msg = lua_tostring(L, -1);
      snprintf(err, errCap, "%s", (msg != NULL) ? msg : "(no message)");
    }
    lua_pop(L, 1);
    return BRAIN_HINT_ERROR;
  }
  return BRAIN_HINT_DELIVERED;
}

/* ------------------------------------------------------------------ */
/* Constant registration                                               */
/* ------------------------------------------------------------------ */

void brainCoreRegisterConstants(lua_State *L) {
  /* Key command bits */
  lua_pushinteger(L, 1 << KEY_faster);    lua_setglobal(L, "KEY_FASTER");
  lua_pushinteger(L, 1 << KEY_slower);    lua_setglobal(L, "KEY_SLOWER");
  lua_pushinteger(L, 1 << KEY_turnleft);  lua_setglobal(L, "KEY_TURNLEFT");
  lua_pushinteger(L, 1 << KEY_turnright); lua_setglobal(L, "KEY_TURNRIGHT");
  lua_pushinteger(L, 1 << KEY_morerange); lua_setglobal(L, "KEY_MORERANGE");
  lua_pushinteger(L, 1 << KEY_lessrange); lua_setglobal(L, "KEY_LESSRANGE");
  lua_pushinteger(L, 1 << KEY_shoot);     lua_setglobal(L, "KEY_SHOOT");
  lua_pushinteger(L, 1 << KEY_dropmine);  lua_setglobal(L, "KEY_DROPMINE");
  lua_pushinteger(L, 1 << KEY_TankView);  lua_setglobal(L, "KEY_TANKVIEW");
  lua_pushinteger(L, 1 << KEY_PillView);  lua_setglobal(L, "KEY_PILLVIEW");

  /* Build modes */
  lua_pushinteger(L, BUILDMODE_FARM);     lua_setglobal(L, "BUILDMODE_FARM");
  lua_pushinteger(L, BUILDMODE_ROAD);     lua_setglobal(L, "BUILDMODE_ROAD");
  lua_pushinteger(L, BUILDMODE_BUILD);    lua_setglobal(L, "BUILDMODE_BUILD");
  lua_pushinteger(L, BUILDMODE_PBOX);     lua_setglobal(L, "BUILDMODE_PBOX");
  lua_pushinteger(L, BUILDMODE_MINE);     lua_setglobal(L, "BUILDMODE_MINE");

  /* Terrain type values */
  lua_pushinteger(L, BBUILDING);          lua_setglobal(L, "TERRAIN_BUILDING");
  lua_pushinteger(L, BRIVER);             lua_setglobal(L, "TERRAIN_RIVER");
  lua_pushinteger(L, BSWAMP);             lua_setglobal(L, "TERRAIN_SWAMP");
  lua_pushinteger(L, BCRATER);            lua_setglobal(L, "TERRAIN_CRATER");
  lua_pushinteger(L, BROAD);              lua_setglobal(L, "TERRAIN_ROAD");
  lua_pushinteger(L, BFOREST);            lua_setglobal(L, "TERRAIN_FOREST");
  lua_pushinteger(L, BRUBBLE);            lua_setglobal(L, "TERRAIN_RUBBLE");
  lua_pushinteger(L, BGRASS);             lua_setglobal(L, "TERRAIN_GRASS");
  lua_pushinteger(L, BHALFBUILDING);      lua_setglobal(L, "TERRAIN_HALFBUILDING");
  lua_pushinteger(L, BBOAT);              lua_setglobal(L, "TERRAIN_BOAT");
  lua_pushinteger(L, BDEEPSEA);           lua_setglobal(L, "TERRAIN_DEEPSEA");
  lua_pushinteger(L, BREFBASE_T);         lua_setglobal(L, "TERRAIN_REFBASE");
  lua_pushinteger(L, BPILLBOX_T);         lua_setglobal(L, "TERRAIN_PILLBOX");

  /* Terrain flag bits */
  lua_pushinteger(L, TERRAIN_MASK);       lua_setglobal(L, "TERRAIN_MASK");
  lua_pushinteger(L, TERRAIN_TANK_VIS);   lua_setglobal(L, "TERRAIN_TANK_VIS");
  lua_pushinteger(L, TERRAIN_PILL_VIS);   lua_setglobal(L, "TERRAIN_PILL_VIS");
  lua_pushinteger(L, TERRAIN_MINE);       lua_setglobal(L, "TERRAIN_MINE_FLAG");

  /* Object types */
  lua_pushinteger(L, OBJECT_TANK);        lua_setglobal(L, "OBJECT_TANK");
  lua_pushinteger(L, OBJECT_SHOT);        lua_setglobal(L, "OBJECT_SHOT");
  lua_pushinteger(L, OBJECT_PILLBOX);     lua_setglobal(L, "OBJECT_PILLBOX");
  lua_pushinteger(L, OBJECT_REFBASE);     lua_setglobal(L, "OBJECT_REFBASE");
  lua_pushinteger(L, OBJECT_BUILDMAN);    lua_setglobal(L, "OBJECT_BUILDMAN");
  lua_pushinteger(L, OBJECT_PARACHUTE);   lua_setglobal(L, "OBJECT_PARACHUTE");

  /* Object info flags */
  lua_pushinteger(L, OBJECT_HOSTILE);     lua_setglobal(L, "OBJECT_HOSTILE");
  lua_pushinteger(L, OBJECT_NEUTRAL);     lua_setglobal(L, "OBJECT_NEUTRAL");

  /* Neutral player sentinel */
  lua_pushinteger(L, NEUTRAL_PLAYER);     lua_setglobal(L, "NEUTRAL_PLAYER");

  /* Game event type constants */
  lua_pushinteger(L, EVENT_PILL_CAPTURED);   lua_setglobal(L, "EVENT_PILL_CAPTURED");
  lua_pushinteger(L, EVENT_BASE_CAPTURED);   lua_setglobal(L, "EVENT_BASE_CAPTURED");
  lua_pushinteger(L, EVENT_TANK_KILLED);     lua_setglobal(L, "EVENT_TANK_KILLED");
  lua_pushinteger(L, EVENT_SOUND);           lua_setglobal(L, "EVENT_SOUND");
  lua_pushinteger(L, EVENT_PILL_UPDATE);     lua_setglobal(L, "EVENT_PILL_UPDATE");
  lua_pushinteger(L, EVENT_BASE_UPDATE);     lua_setglobal(L, "EVENT_BASE_UPDATE");
  lua_pushinteger(L, EVENT_BASE_STOCK);      lua_setglobal(L, "EVENT_BASE_STOCK");
  lua_pushinteger(L, EVENT_PLAYER_LEAVE);    lua_setglobal(L, "EVENT_PLAYER_LEAVE");
  lua_pushinteger(L, EVENT_ASSISTANT_MSG);   lua_setglobal(L, "EVENT_ASSISTANT_MSG");
  lua_pushinteger(L, EVENT_LGM_LOST);        lua_setglobal(L, "EVENT_LGM_LOST");
  lua_pushinteger(L, EVENT_SOUND_TANK_HIT);  lua_setglobal(L, "EVENT_SOUND_TANK_HIT");
  lua_pushinteger(L, EVENT_SOUND_SHOOT);     lua_setglobal(L, "EVENT_SOUND_SHOOT");
  lua_pushinteger(L, EVENT_PING);            lua_setglobal(L, "EVENT_PING");
  /* data: [mx, my, layer]; bit 7 of layer = shown to everyone. */
  lua_pushinteger(L, EVENT_MINE_VISIBLE);    lua_setglobal(L, "EVENT_MINE_VISIBLE");
  /* data: [player, mx, my]; the brain gets it for its own team only. */
  lua_pushinteger(L, EVENT_LGM_LANDED);      lua_setglobal(L, "EVENT_LGM_LANDED");

  /* Smart-ping kinds. A brain reads them off an EVENT_PING's data[2] — the
     event carries [sender, kind, xHi, xLo, yHi, yLo] in WORLD units — so a
     bot can act on the Bot Command ping its team sends it. */
  lua_pushinteger(L, PING_KIND_STANDARD);    lua_setglobal(L, "PING_KIND_STANDARD");
  lua_pushinteger(L, PING_KIND_CAUTION);     lua_setglobal(L, "PING_KIND_CAUTION");
  lua_pushinteger(L, PING_KIND_ASSIST);      lua_setglobal(L, "PING_KIND_ASSIST");
  lua_pushinteger(L, PING_KIND_ATTACK);      lua_setglobal(L, "PING_KIND_ATTACK");
  lua_pushinteger(L, PING_KIND_ON_MY_WAY);   lua_setglobal(L, "PING_KIND_ON_MY_WAY");
  lua_pushinteger(L, PING_KIND_BOT_COMMAND); lua_setglobal(L, "PING_KIND_BOT_COMMAND");

  /* Assistant message ID constants */
  lua_pushinteger(L, ASSIST_MSG_MAN_DEAD);           lua_setglobal(L, "ASSIST_MSG_MAN_DEAD");
  lua_pushinteger(L, ASSIST_MSG_NO_TREE);            lua_setglobal(L, "ASSIST_MSG_NO_TREE");
  lua_pushinteger(L, ASSIST_MSG_NO_BUILD);           lua_setglobal(L, "ASSIST_MSG_NO_BUILD");
  lua_pushinteger(L, ASSIST_MSG_NO_BUILD_BOAT);      lua_setglobal(L, "ASSIST_MSG_NO_BUILD_BOAT");
  lua_pushinteger(L, ASSIST_MSG_INSUFFICIENT_TREES);  lua_setglobal(L, "ASSIST_MSG_INSUFFICIENT_TREES");
  lua_pushinteger(L, ASSIST_MSG_BUILDTANK);          lua_setglobal(L, "ASSIST_MSG_BUILDTANK");
  lua_pushinteger(L, ASSIST_MSG_PILL_NO_REPAIR);     lua_setglobal(L, "ASSIST_MSG_PILL_NO_REPAIR");
  lua_pushinteger(L, ASSIST_MSG_NO_PILLS);           lua_setglobal(L, "ASSIST_MSG_NO_PILLS");
  lua_pushinteger(L, ASSIST_MSG_INSUFFICIENT_MINES);  lua_setglobal(L, "ASSIST_MSG_INSUFFICIENT_MINES");
  lua_pushinteger(L, ASSIST_MSG_PILL_ON_MINE);       lua_setglobal(L, "ASSIST_MSG_PILL_ON_MINE");
  lua_pushinteger(L, ASSIST_MSG_TANK_SUNK);          lua_setglobal(L, "ASSIST_MSG_TANK_SUNK");

  /* Sound effect constants */
  lua_pushinteger(L, shootSelf);          lua_setglobal(L, "SND_SHOOT_SELF");
  lua_pushinteger(L, shootNear);          lua_setglobal(L, "SND_SHOOT_NEAR");
  lua_pushinteger(L, shotTreeNear);       lua_setglobal(L, "SND_SHOT_TREE_NEAR");
  lua_pushinteger(L, shotTreeFar);        lua_setglobal(L, "SND_SHOT_TREE_FAR");
  lua_pushinteger(L, shotBuildingNear);   lua_setglobal(L, "SND_SHOT_BUILDING_NEAR");
  lua_pushinteger(L, shotBuildingFar);    lua_setglobal(L, "SND_SHOT_BUILDING_FAR");
  lua_pushinteger(L, hitTankNear);        lua_setglobal(L, "SND_HIT_TANK_NEAR");
  lua_pushinteger(L, hitTankFar);         lua_setglobal(L, "SND_HIT_TANK_FAR");
  lua_pushinteger(L, hitTankSelf);        lua_setglobal(L, "SND_HIT_TANK_SELF");
  lua_pushinteger(L, bubbles);            lua_setglobal(L, "SND_BUBBLES");
  lua_pushinteger(L, tankSinkNear);       lua_setglobal(L, "SND_TANK_SINK_NEAR");
  lua_pushinteger(L, tankSinkFar);        lua_setglobal(L, "SND_TANK_SINK_FAR");
  lua_pushinteger(L, bigExplosionNear);   lua_setglobal(L, "SND_BIG_EXPLOSION_NEAR");
  lua_pushinteger(L, bigExplosionFar);    lua_setglobal(L, "SND_BIG_EXPLOSION_FAR");
  lua_pushinteger(L, farmingTreeNear);    lua_setglobal(L, "SND_FARMING_TREE_NEAR");
  lua_pushinteger(L, farmingTreeFar);     lua_setglobal(L, "SND_FARMING_TREE_FAR");
  lua_pushinteger(L, manBuildingNear);    lua_setglobal(L, "SND_MAN_BUILDING_NEAR");
  lua_pushinteger(L, manBuildingFar);     lua_setglobal(L, "SND_MAN_BUILDING_FAR");
  lua_pushinteger(L, manDyingNear);       lua_setglobal(L, "SND_MAN_DYING_NEAR");
  lua_pushinteger(L, manDyingFar);        lua_setglobal(L, "SND_MAN_DYING_FAR");
  lua_pushinteger(L, manLayingMineNear);  lua_setglobal(L, "SND_MAN_LAYING_MINE_NEAR");
  lua_pushinteger(L, mineExplosionNear);  lua_setglobal(L, "SND_MINE_EXPLOSION_NEAR");
  lua_pushinteger(L, mineExplosionFar);   lua_setglobal(L, "SND_MINE_EXPLOSION_FAR");
  lua_pushinteger(L, shootFar);           lua_setglobal(L, "SND_SHOOT_FAR");

  /* High-resolution timer for profiling */
  lua_pushcfunction(L, l_clock_us);       lua_setglobal(L, "clock_us");
  if (g_modelClockOn) {
    lua_getglobal(L, "os");
    if (lua_istable(L, -1)) {
      lua_pushcfunction(L, l_model_os_clock);
      lua_setfield(L, -2, "clock");
    }
    lua_pop(L, 1);
  }

  /* bt_yield() — calls the host event-pump callback if set.
   * BrainTest registers SDL_PumpEvents so Brain.open() stays responsive.
   * Non-BrainTest hosts leave the callback NULL; bt_yield() is a no-op. */
  lua_pushcfunction(L, l_bt_yield);       lua_setglobal(L, "bt_yield");
}

void brainCoreRegisterGetTerrain(lua_State *L, const BYTE **worldPtr) {
  lua_pushlightuserdata(L, (void *)worldPtr);
  lua_pushcclosure(L, l_get_terrain_upvalue, 1);
  lua_setglobal(L, "get_terrain");
  /* Also stash the worldPtr-pointer in the Lua registry under a known
   * key so other C modules (e.g. brains/<bot>/c / *) can read raw terrain
   * without going through the get_terrain Lua closure. */
  lua_pushlightuserdata(L, (void *)worldPtr);
  lua_setfield(L, LUA_REGISTRYINDEX, "winbolo_world_ptr_ptr");
}

const BYTE **brainCoreGetWorldPtrPtr(lua_State *L) {
  lua_getfield(L, LUA_REGISTRYINDEX, "winbolo_world_ptr_ptr");
  const BYTE **p = (const BYTE **)lua_touserdata(L, -1);
  lua_pop(L, 1);
  return p;
}

/* ------------------------------------------------------------------ */
/* Counting allocator wrapper (per-think allocation profiling)         */
/* ------------------------------------------------------------------ */

/* Context threaded as the ud of the wrapping lua_Alloc. Delegates every
 * request to the original allocator and tallies fresh allocations and
 * growths so a benchmark can read per-think heap churn. */
typedef struct BrcAllocCounter {
  lua_Alloc   origAlloc;   /* allocator this wrapper delegates to */
  void       *origUd;      /* ud the original allocator expects */
  lua_Integer allocN;      /* fresh + grow events since last reset */
  lua_Integer allocBytes;  /* net new bytes since last reset */
} BrcAllocCounter;

/* lua_Alloc wrapper: delegate faithfully, then count. Only successful
 * fresh allocations and growths are tallied; shrinks and frees are not.
 * In Lua 5.4 osize carries the object type tag (not a byte size) when
 * ptr is NULL, so a fresh alloc counts the whole nsize. */
static void *brc_counting_alloc(void *ud, void *ptr, size_t osize,
                                size_t nsize) {
  BrcAllocCounter *ctx = (BrcAllocCounter *)ud;
  void *res = ctx->origAlloc(ctx->origUd, ptr, osize, nsize);
  if (nsize == 0) {
    return res; /* free — not counted */
  }
  if (res != NULL) {
    if (ptr == NULL) {
      ctx->allocN++;
      ctx->allocBytes += (lua_Integer)nsize;
    } else if (nsize > osize) {
      ctx->allocN++;
      ctx->allocBytes += (lua_Integer)(nsize - osize);
    }
    /* shrink (nsize <= osize): counted as neither */
  }
  return res;
}

/* brain_alloc_stats() Lua global — returns (allocN, allocBytes) tallied
 * since the last reset. The counter context rides as a light-userdata
 * upvalue so this closure needs no globals. */
static int brc_alloc_stats(lua_State *L) {
  BrcAllocCounter *ctx =
      (BrcAllocCounter *)lua_touserdata(L, lua_upvalueindex(1));
  lua_pushinteger(L, ctx->allocN);
  lua_pushinteger(L, ctx->allocBytes);
  return 2;
}

void brainCoreInstallAllocCounter(lua_State *L) {
  BrcAllocCounter *ctx = (BrcAllocCounter *)malloc(sizeof(BrcAllocCounter));
  if (ctx == NULL) return;
  ctx->origAlloc = lua_getallocf(L, &ctx->origUd);
  ctx->allocN = 0;
  ctx->allocBytes = 0;
  lua_setallocf(L, brc_counting_alloc, ctx);
  lua_pushlightuserdata(L, ctx);
  lua_pushcclosure(L, brc_alloc_stats, 1);
  brainCoreSetGlobalRaw(L, "brain_alloc_stats");
}

void brainCoreUninstallAllocCounter(lua_State *L) {
  void *ud = NULL;
  lua_Alloc cur = lua_getallocf(L, &ud);
  if (cur != brc_counting_alloc) return; /* wrapper not installed */
  BrcAllocCounter *ctx = (BrcAllocCounter *)ud;
  lua_setallocf(L, ctx->origAlloc, ctx->origUd);
  free(ctx);
}

/* ------------------------------------------------------------------ */
/* BrainInfo marshaling                                                */
/* ------------------------------------------------------------------ */

/* Per-state scratch pool for brainCorePushInfo.
 *
 * brainCorePushInfo runs once per think for every brain, and the info tree it
 * marshals is entirely transient — nothing survives to the next push. Building
 * the whole tree fresh each call (outer table, player_names, one table per
 * visible object, per-message and per-event tables with a nested data array
 * each, gameinfo, base, singular message) turned every push into a wave of
 * short-lived tables charged to that brain's Lua GC.
 *
 * Instead each lua_State keeps one scratch table T in its registry, keyed by
 * the address of the file-static below. The registry is per-State and each
 * brain has its own State, so T is naturally per-brain. T holds:
 *   T.info    — the pooled info table left on the stack for the caller. Its
 *               array/table fields (player_names, gameinfo, objects, messages,
 *               events, and each event's nested data array) are themselves
 *               persistent and reused.
 *   T.base    — pooled table for info.base (a nil-or-table field). Anchored in
 *               T so it survives while info.base is toggled to nil.
 *   T.message — pooled table for info.message (singular; nil-or-table),
 *               likewise anchored in T.
 *   T.rules_last — a userdata holding a copy of the BrainRules last written
 *               into info.rules (BrcRulesCache). The rules change only when a
 *               scenario changes them, so info.rules is written again only
 *               when the new rules differ from this copy.
 * The first call per State builds everything; later calls fetch T and overwrite
 * in place — lua_setfield on an existing key allocates nothing, so the only
 * per-call allocations are viewdata and any genuinely new (non-interned)
 * strings.
 *
 * Contract preserved: this function still leaves exactly one value on the stack
 * — the info table — with the same field names, types and nil semantics a
 * freshly built tree produced, so callers are unchanged.
 *
 * Hazard: because the tables are overwritten in place on the next push, a brain
 * must not retain a reference to an info sub-table (info.objects, info.messages,
 * info.events, info.base, info.message, info.player_names, info.gameinfo, ...)
 * across thinks and expect it to keep that think's snapshot — the next push
 * mutates it. Reading fields and copying scalars/strings out remains safe.
 */
static const char brc_info_pool_key;

/* T.rules_last: the rules last written into info.rules. valid is 0 until the
 * first write, so the first push of a new State always writes the table. */
typedef struct {
  int        valid;
  BrainRules rules;
} BrcRulesCache;

/* Every BrainRules field, in struct order: I for an int32_t, F for a
 * float. brainCorePushInfo writes info.rules from this list. */
#define BRC_RULES_FIELDS(I, F) \
  I(tank_reload_ticks) \
  I(tank_full_shells) \
  I(tank_full_mines) \
  I(tank_full_trees) \
  I(tank_full_armour) \
  I(tank_death_ticks) \
  I(tank_water_ticks) \
  I(mine_damage) \
  I(just_fired_ticks) \
  I(tank_min_move) \
  F(tank_accel_rate) \
  F(tank_decel_rate) \
  F(tank_brake_rate) \
  F(tank_autoslow_rate) \
  I(speed_road) \
  I(speed_grass) \
  I(speed_forest) \
  I(speed_river) \
  I(speed_swamp) \
  I(speed_crater) \
  I(speed_rubble) \
  I(speed_boat) \
  I(speed_deep_sea) \
  I(speed_refuel_base) \
  F(turn_road) \
  F(turn_grass) \
  F(turn_forest) \
  F(turn_river) \
  F(turn_swamp) \
  F(turn_crater) \
  F(turn_rubble) \
  F(turn_boat) \
  F(turn_deep_sea) \
  F(turn_refuel_base) \
  I(pill_max_armour) \
  I(pill_attack_ticks) \
  I(pill_attack_min_ticks) \
  I(base_full_armour) \
  I(base_full_shells) \
  I(base_full_mines) \
  I(shell_damage) \
  I(shell_life) \
  I(shell_speed) \
  I(gunsight_max) \
  I(tree_hide_distance) \
  I(pill_cooldown_ticks) \
  I(pill_repair_amount) \
  I(pill_range) \
  I(pill_shell_damage) \
  I(pill_angry_divisor) \
  I(base_capture_armour) \
  I(base_hit_armour) \
  I(base_regen_ticks) \
  I(lgm_build_ticks) \
  I(lgm_cost_road) \
  I(lgm_cost_building) \
  I(lgm_cost_pill_repair) \
  I(lgm_cost_boat) \
  I(lgm_cost_pill_new) \
  I(lgm_cost_mine) \
  I(lgm_gather_trees) \
  F(lgm_helicopter_speed) \
  I(man_speed_road) \
  I(man_speed_grass) \
  I(man_speed_forest) \
  I(man_speed_river) \
  I(man_speed_swamp) \
  I(man_speed_crater) \
  I(man_speed_rubble) \
  I(man_speed_boat) \
  I(man_speed_deep_sea) \
  I(man_speed_refuel_base) \
  I(building_life) \
  I(lgm_blast_shape) \
  I(shell_start_add) \
  I(tank_hit_radius) \
  F(pill_fire_length) \
  I(tank_slide_step) \
  I(tank_bump_decay_shift) \
  I(tank_slide_mac) \
  I(tank_slide_armour_bonus) \
  I(tank_nudge_iterations) \
  I(tank_nudge_threshold) \
  I(tank_nudge_amount) \
  I(tank_collision_mac) \
  F(tank_wall_glide) \
  I(pill_aim_iterations) \
  I(pill_massage_range) \
  F(pill_massage_cosine) \
  I(pill_aim_mac) \
  I(lgm_return_tolerance) \
  I(lgm_boat_return_offset) \
  I(man_dead_pill_terrain_speed) \
  I(lgm_arrive_tolerance) \
  I(lgm_cost_repair_building) \
  I(base_min_armour) \
  I(base_min_shells) \
  I(base_min_mines) \
  I(base_armour_give) \
  I(base_shells_give) \
  I(base_mines_give) \
  I(base_refuel_armour_ticks) \
  F(base_refuel_shells_ticks) \
  F(base_refuel_mines_ticks) \
  I(mine_damage_range) \
  I(gunsight_min) \
  I(pill_base_defend_range) \
  I(tank_collision_distance)

/* rules_last is compared with memcmp, which is only safe while BrainRules
 * has no padding bytes. The sum of the listed field sizes must equal the
 * struct size, so this fails on padding and on a field missing from the
 * list. */
#define BRC_RULE_SIZE(f) sizeof(((const BrainRules *)0)->f) +
BOLO_STATIC_ASSERT(sizeof(BrainRules) ==
                   BRC_RULES_FIELDS(BRC_RULE_SIZE, BRC_RULE_SIZE) 0,
                   brain_rules_has_no_padding);
#undef BRC_RULE_SIZE

/* Leave info.<key> on the stack top, with the info table on top on entry. The
 * brain holds this table between thinks and can put anything in it, and the
 * raw writes below would treat a non-table as a table, so one it replaced is
 * made again. Raw access: a metatable it set runs nothing here. */
static void brc_info_subtable(lua_State *L, const char *key) {
  lua_pushstring(L, key);
  lua_rawget(L, -2);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushstring(L, key);
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);
  }
}

void brainCorePushInfo(lua_State *L, const BrainInfo *info) {
  int i;
  int t_idx;

  /* Fetch (or lazily build) this State's scratch pool, leaving T on top. */
  lua_rawgetp(L, LUA_REGISTRYINDEX, (void *)&brc_info_pool_key);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);                                  /* T */
    lua_newtable(L);                                  /* T.info */
    lua_newtable(L); lua_setfield(L, -2, "player_names");
    lua_newtable(L); lua_setfield(L, -2, "gameinfo");
    lua_newtable(L); lua_setfield(L, -2, "objects");
    lua_newtable(L); lua_setfield(L, -2, "messages");
    lua_newtable(L); lua_setfield(L, -2, "events");
    lua_newtable(L); lua_setfield(L, -2, "rules");
    lua_newtable(L); lua_setfield(L, -2, "mods");
    lua_setfield(L, -2, "info");                      /* T.info = info */
    lua_newtable(L); lua_setfield(L, -2, "base");     /* T.base */
    lua_newtable(L); lua_setfield(L, -2, "message");  /* T.message */
    {
      BrcRulesCache *rc = (BrcRulesCache *)lua_newuserdata(L, sizeof(*rc));
      memset(rc, 0, sizeof(*rc));
      lua_setfield(L, -2, "rules_last");              /* T.rules_last */
    }
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, (void *)&brc_info_pool_key);
  }
  t_idx = lua_gettop(L);                 /* T */
  lua_getfield(L, t_idx, "info");        /* info — kept on the stack top below */

  /* Version */
  lua_pushinteger(L, info->BoloVersion);    lua_setfield(L, -2, "bolo_version");
  lua_pushinteger(L, info->InfoVersion);    lua_setfield(L, -2, "info_version");

  /* Player roster */
  lua_pushinteger(L, info->player_number);  lua_setfield(L, -2, "player_number");
  lua_pushinteger(L, info->num_players);    lua_setfield(L, -2, "num_players");
  lua_pushinteger(L, info->max_players);    lua_setfield(L, -2, "max_players");
  lua_pushinteger(L, info->max_pillboxes);  lua_setfield(L, -2, "max_pillboxes");
  lua_pushinteger(L, info->max_refbases);   lua_setfield(L, -2, "max_refbases");

  /* Player names — persistent array; overwrite 1..max_players and nil any tail
   * left by a previous, larger roster (max_players is stable in practice). */
  {
    int old_n, count = 0;
    brc_info_subtable(L, "player_names");
    old_n = (int)lua_rawlen(L, -1);
    if (info->playernames != NULL) {
      const u_char *base = (const u_char *)info->playernames;
      for (i = 0; i < info->max_players; i++) {
        const u_char *ps  = base + (size_t)i * PLAYER_NAME_LEN;
        int           len = (int)ps[0];
        if (len > 0 && len < PLAYER_NAME_LEN) {
          lua_pushlstring(L, (const char *)(ps + 1), (size_t)len);
        } else {
          lua_pushstring(L, "");
        }
        lua_rawseti(L, -2, i + 1);
      }
      count = info->max_players;
    }
    for (i = count; i < old_n; i++) {
      lua_pushnil(L);
      lua_rawseti(L, -2, i + 1);
    }
    lua_pop(L, 1);
  }

  /* Alliance bitmask */
  lua_pushinteger(L, info->allies ? *(info->allies) : 0);
  lua_setfield(L, -2, "allies");

  /* Per-slot PLAYER_FLAG_BOT bitmap (bit N = slot N is a brain).
   * Brains intersect with `allies` (and invert) to address allied
   * humans only — see the human-goal-change broadcast in
   * GoalHunter. */
  lua_pushinteger(L, info->player_bots ? *(info->player_bots) : 0);
  lua_setfield(L, -2, "player_bots");

  /* Tank state */
  lua_pushinteger(L, info->tankx);          lua_setfield(L, -2, "tankx");
  lua_pushinteger(L, info->tanky);          lua_setfield(L, -2, "tanky");
  lua_pushinteger(L, info->direction);      lua_setfield(L, -2, "direction");
  lua_pushnumber(L,  info->tank_angle);     lua_setfield(L, -2, "tank_angle");
  lua_pushinteger(L, info->speed);          lua_setfield(L, -2, "speed");
  lua_pushboolean(L, info->inboat);         lua_setfield(L, -2, "inboat");
  lua_pushboolean(L, info->hidden);         lua_setfield(L, -2, "hidden");
  lua_pushinteger(L, info->shells);         lua_setfield(L, -2, "shells");
  lua_pushinteger(L, info->mines);          lua_setfield(L, -2, "mines");
  lua_pushinteger(L, info->armour);         lua_setfield(L, -2, "armour");
  lua_pushinteger(L, info->trees);          lua_setfield(L, -2, "trees");
  lua_pushinteger(L, info->carriedpills);   lua_setfield(L, -2, "carried_pills");
  lua_pushinteger(L, info->carriedbases);   lua_setfield(L, -2, "carried_bases");
  /* Bit n set: pill (base) n, 0 based, is on the map. A brain that keeps
     its own list of items drops the ones whose bit is clear. */
  lua_pushinteger(L, (lua_Integer)info->pills_on_map); lua_setfield(L, -2, "pills_on_map");
  lua_pushinteger(L, (lua_Integer)info->bases_on_map); lua_setfield(L, -2, "bases_on_map");
  lua_pushinteger(L, info->gunrange);       lua_setfield(L, -2, "gunrange");
  lua_pushboolean(L, info->reload != 0);    lua_setfield(L, -2, "reload");
  lua_pushboolean(L, info->newtank != 0);   lua_setfield(L, -2, "newtank");
  lua_pushboolean(L, info->tankobstructed != 0); lua_setfield(L, -2, "tank_obstructed");

  /* Nearest friendly base, or nil — toggle the pooled T.base in/out of info. */
  if (info->base != NULL) {
    lua_getfield(L, t_idx, "base");
    lua_pushinteger(L, info->base->x >> 8); lua_setfield(L, -2, "x");
    lua_pushinteger(L, info->base->y >> 8); lua_setfield(L, -2, "y");
    lua_pushinteger(L, info->base->idnum);  lua_setfield(L, -2, "idnum");
    lua_pushinteger(L, info->base_shells);  lua_setfield(L, -2, "shells");
    lua_pushinteger(L, info->base_mines);   lua_setfield(L, -2, "mines");
    lua_pushinteger(L, info->base_armour);  lua_setfield(L, -2, "armour");
    lua_setfield(L, -2, "base");            /* info.base = T.base */
  } else {
    lua_pushnil(L);
    lua_setfield(L, -2, "base");
  }

  /* Builder man (LGM) state */
  lua_pushinteger(L, info->man_status);     lua_setfield(L, -2, "man_status");
  lua_pushinteger(L, info->man_direction);  lua_setfield(L, -2, "man_direction");
  lua_pushinteger(L, info->man_x);          lua_setfield(L, -2, "man_x");
  lua_pushinteger(L, info->man_y);          lua_setfield(L, -2, "man_y");
  lua_pushinteger(L, info->manobstructed);  lua_setfield(L, -2, "man_obstructed");

  /* View rectangle */
  lua_pushinteger(L, info->view_top);       lua_setfield(L, -2, "view_top");
  lua_pushinteger(L, info->view_left);      lua_setfield(L, -2, "view_left");
  lua_pushinteger(L, info->view_height);    lua_setfield(L, -2, "view_height");
  lua_pushinteger(L, info->view_width);     lua_setfield(L, -2, "view_width");

  /* pillview */
  lua_pushinteger(L, info->pillview ? *(info->pillview) : 0x8000);
  lua_setfield(L, -2, "pillview");

  /* viewdata — a fresh per-tick string (accepted allocation) */
  if (info->viewdata != NULL) {
    lua_pushlstring(L, (const char *)info->viewdata,
                    (size_t)(info->view_width * info->view_height));
  } else {
    lua_pushstring(L, "");
  }
  lua_setfield(L, -2, "viewdata");

  /* Visible objects — persistent array of per-object tables. Overwrite each
   * element's fields in place, creating an element table only when the array
   * grows; nil any slots beyond this tick's count. */
  {
    int old_n, n = info->num_objects;
    brc_info_subtable(L, "objects");
    old_n = (int)lua_rawlen(L, -1);
    for (i = 0; i < n; i++) {
      lua_rawgeti(L, -1, i + 1);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, i + 1);
      }
      lua_pushinteger(L, info->objects[i].object);    lua_setfield(L, -2, "type");
      lua_pushinteger(L, info->objects[i].x);         lua_setfield(L, -2, "x");
      lua_pushinteger(L, info->objects[i].y);         lua_setfield(L, -2, "y");
      lua_pushinteger(L, info->objects[i].idnum);     lua_setfield(L, -2, "idnum");
      lua_pushinteger(L, info->objects[i].direction); lua_setfield(L, -2, "direction");
      lua_pushinteger(L, info->objects[i].info);      lua_setfield(L, -2, "info");
      lua_pushinteger(L, info->objects[i].speed);     lua_setfield(L, -2, "speed");
      /* Shell extras. brain_data.c packs the three facts ObjectInfo has no
       * field for onto idnum/speed (which are both dead for a shell), so the
       * classic fields keep their historical values and a brain reads the
       * good ones by name:
       *   angle — the EXACT 8-bit bradian the shell flies on, not the
       *           16-compass-point `direction` snap (+-11.25 deg);
       *   owner — the firing player's number, NEUTRAL (0xFF) for a pillbox;
       *   life  — remaining flight in ENGINE ticks (shells.h `length`); at
       *           SHELL_SPEED 32 WU/tick that is 32 x life WU of flight left.
       * TODO (Andrew, Nov 24): a human cannot see who fired a shell. Consider
       * hiding `owner` from the regular "allow bots" AI level (aiYes) and
       * giving it only to the levels that are told to give bots an
       * advantage. Kept for now.
       * Written for every object (0 on non-shells) because the element tables
       * are reused across ticks — a stale `life` on a slot that now holds a
       * tank would be a lie. */
      if (info->objects[i].object == OBJECT_SHOT) {
        lua_pushinteger(L, (info->objects[i].idnum >> 8) & 0xFF);
        lua_setfield(L, -2, "angle");
        lua_pushinteger(L, info->objects[i].idnum & 0xFF);
        lua_setfield(L, -2, "owner");
        lua_pushinteger(L, info->objects[i].speed);
        lua_setfield(L, -2, "life");
      } else {
        lua_pushinteger(L, 0); lua_setfield(L, -2, "angle");
        lua_pushinteger(L, 0); lua_setfield(L, -2, "owner");
        lua_pushinteger(L, 0); lua_setfield(L, -2, "life");
      }
      lua_pop(L, 1);
    }
    for (i = n; i < old_n; i++) {
      lua_pushnil(L);
      lua_rawseti(L, -2, i + 1);
    }
    lua_pop(L, 1);
  }

  /* Received messages — full per-tick inbox, a persistent array of
   * {sender=N, receivers=N, text="..."} tables (same overwrite/nil-tail scheme
   * as objects). info.message (singular) below is a separate nil-or-table field
   * for legacy brains not yet ported to iterate info.messages. */
  {
    char msgBuf[256];
    int old_n, n = (int)info->num_messages;
    brc_info_subtable(L, "messages");
    old_n = (int)lua_rawlen(L, -1);
    for (i = 0; i < n; i++) {
      const MessageInfo *m = &info->messages[i];
      lua_rawgeti(L, -1, i + 1);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, i + 1);
      }
      lua_pushinteger(L, m->sender);
      lua_setfield(L, -2, "sender");
      lua_pushinteger(L, m->receivers ? *(m->receivers) : 0);
      lua_setfield(L, -2, "receivers");
      if (m->message != NULL && m->message[0] != 0) {
        utilPtoCString((char *)m->message, msgBuf);
        lua_pushstring(L, msgBuf);
      } else {
        lua_pushstring(L, "");
      }
      lua_setfield(L, -2, "text");
      lua_pop(L, 1);
    }
    for (i = n; i < old_n; i++) {
      lua_pushnil(L);
      lua_rawseti(L, -2, i + 1);
    }
    lua_pop(L, 1);
  }
  /* info.message (singular) — toggle the separate pooled T.message in/out,
   * matching the freshly built tree (never aliased to messages[1]). */
  if (info->message != NULL) {
    char msgBuf[256];
    lua_getfield(L, t_idx, "message");
    lua_pushinteger(L, info->message->sender);
    lua_setfield(L, -2, "sender");
    lua_pushinteger(L, info->message->receivers ? *(info->message->receivers) : 0);
    lua_setfield(L, -2, "receivers");
    if (info->message->message != NULL && info->message->message[0] != 0) {
      utilPtoCString((char *)info->message->message, msgBuf);
      lua_pushstring(L, msgBuf);
    } else {
      lua_pushstring(L, "");
    }
    lua_setfield(L, -2, "text");
    lua_setfield(L, -2, "message");         /* info.message = T.message */
  } else {
    lua_pushnil(L);
    lua_setfield(L, -2, "message");
  }

  /* Game info — persistent table, overwrite its fields. */
  {
    brc_info_subtable(L, "gameinfo");
    lua_pushstring(L, (const char *)info->gameinfo.mapname.c);
    lua_setfield(L, -2, "mapname");
    lua_pushinteger(L, info->gameinfo.gametype);          lua_setfield(L, -2, "gametype");
    lua_pushinteger(L, info->gameinfo.hidden_mines);      lua_setfield(L, -2, "hidden_mines");
    lua_pushboolean(L, info->gameinfo.allow_AI);          lua_setfield(L, -2, "allow_ai");
    lua_pushboolean(L, info->gameinfo.assist_AI);         lua_setfield(L, -2, "assist_ai");
    lua_pushinteger(L, info->gameinfo.start_delay);       lua_setfield(L, -2, "start_delay");
    lua_pushinteger(L, info->gameinfo.time_limit);        lua_setfield(L, -2, "time_limit");
    /* The lobby's positional sound option, as a human player's client has
     * it: off, a human hears only near or far of each sound (no side). */
    lua_pushboolean(L, info->positional_sound);           lua_setfield(L, -2, "positional_sound");
    /* The map's live start squares: gameinfo.starts = { x1, y1, x2, y2,
     * ... } (map squares, as the bases'). A persistent table, overwritten
     * in place; slots past the count are cleared. */
    {
      int i;
      int n = info->num_starts;
      if (n > BRAIN_MAX_STARTS) n = BRAIN_MAX_STARTS;
      lua_getfield(L, -1, "starts");
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_createtable(L, 2 * BRAIN_MAX_STARTS, 0);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, "starts");
      }
      for (i = 0; i < n; i++) {
        lua_pushinteger(L, info->start_x[i]); lua_rawseti(L, -2, 2 * i + 1);
        lua_pushinteger(L, info->start_y[i]); lua_rawseti(L, -2, 2 * i + 2);
      }
      for (i = 2 * n + 1; i <= 2 * BRAIN_MAX_STARTS; i++) {
        lua_pushnil(L); lua_rawseti(L, -2, i);
      }
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
  }

  /* Current key state */
  lua_pushinteger(L, info->holdkeys ? *(info->holdkeys) : 0);
  lua_setfield(L, -2, "holdkeys");
  lua_pushinteger(L, info->tapkeys ? *(info->tapkeys) : 0);
  lua_setfield(L, -2, "tapkeys");

  /* Server tick and assistant message */
  lua_pushinteger(L, info->server_tick);
  lua_setfield(L, -2, "server_tick");
  lua_pushinteger(L, info->assistant_msg);
  lua_setfield(L, -2, "assistant_msg");
  /* Dead-tick hook: brain runs while the tank is dead so it can reset its own
   * state for a clean respawn; it should early-return without acting. */
  lua_pushboolean(L, info->dead);
  lua_setfield(L, -2, "dead");
  /* The network round trip, in ms, of a bot that a Bot Host runs (the host
   * sets it from the bot's own connection to the server). Pushed only when
   * set, so a bot that the server runs builds the very same info table. */
  if (info->ping_ms != 0) {
    lua_pushinteger(L, info->ping_ms);
    lua_setfield(L, -2, "ping_ms");
  }

  /* The rules this sim runs on (info.rules) and this tank's own modifiers
   * (info.mods, percent, 100 = classic) — persistent tables, overwritten in
   * place. A brain reads these rather than assuming the classic numbers.
   * info.rules is written only when the rules differ from the copy in
   * T.rules_last: they change only when a scenario changes them. info.mods
   * and info.reload_ticks are written every think, since a scenario such as
   * Rule Roulette can change them on any tick. A brain's own write into
   * info.rules stays until the rules change. */
  {
    const BrainRules *r = &info->rules;
    BrcRulesCache *rc;
    lua_getfield(L, t_idx, "rules_last");
    rc = (BrcRulesCache *)lua_touserdata(L, -1);
    lua_pop(L, 1);  /* still anchored in T */
    if (rc == NULL || !rc->valid || memcmp(&rc->rules, r, sizeof(*r)) != 0) {
      brc_info_subtable(L, "rules");
#define BRC_RULE_I(f) lua_pushinteger(L, r->f); lua_setfield(L, -2, #f);
#define BRC_RULE_F(f) lua_pushnumber(L, r->f);  lua_setfield(L, -2, #f);
      BRC_RULES_FIELDS(BRC_RULE_I, BRC_RULE_F)
#undef BRC_RULE_I
#undef BRC_RULE_F
      lua_pop(L, 1);
      if (rc != NULL) {
        rc->rules = *r;
        rc->valid = 1;
      }
    }

    brc_info_subtable(L, "mods");
    lua_pushinteger(L, info->mods.speed);  lua_setfield(L, -2, "speed");
    lua_pushinteger(L, info->mods.accel);  lua_setfield(L, -2, "accel");
    lua_pushinteger(L, info->mods.turn);   lua_setfield(L, -2, "turn");
    lua_pushinteger(L, info->mods.reload); lua_setfield(L, -2, "reload");
    lua_pushinteger(L, info->mods.dealt);  lua_setfield(L, -2, "dealt");
    lua_pushinteger(L, info->mods.taken);  lua_setfield(L, -2, "taken");
    lua_pop(L, 1);

    lua_pushinteger(L, info->reload_ticks);
    lua_setfield(L, -2, "reload_ticks");
  }

  /* Game events — persistent array; each element holds a persistent nested
   * data array. Overwrite type and data[1..dlen] in place, nil each data tail
   * (dlen varies by event type) and the events tail. */
  {
    int old_n, n = info->num_events;
    brc_info_subtable(L, "events");
    old_n = (int)lua_rawlen(L, -1);
    for (i = 0; i < n; i++) {
      int dlen, old_d, j;
      lua_rawgeti(L, -1, i + 1);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);                    /* event table */
        lua_newtable(L);                    /* its data array */
        lua_setfield(L, -2, "data");
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, i + 1);
      }
      lua_pushinteger(L, info->events[i].type);
      lua_setfield(L, -2, "type");
      brc_info_subtable(L, "data");
      dlen  = gameEventDataSize(info->events[i].type);
      old_d = (int)lua_rawlen(L, -1);
      for (j = 0; j < dlen; j++) {
        lua_pushinteger(L, info->events[i].data[j]);
        lua_rawseti(L, -2, j + 1);
      }
      for (j = dlen; j < old_d; j++) {
        lua_pushnil(L);
        lua_rawseti(L, -2, j + 1);
      }
      lua_pop(L, 1);                         /* drop data */
      lua_pop(L, 1);                         /* drop event table */
    }
    for (i = n; i < old_n; i++) {
      lua_pushnil(L);
      lua_rawseti(L, -2, i + 1);
    }
    lua_pop(L, 1);
  }

  /* Drop the scratch pool T, leaving exactly the info table on the stack top. */
  lua_remove(L, t_idx);
}

/* ------------------------------------------------------------------ */
/* Output extraction                                                   */
/* ------------------------------------------------------------------ */

/* Reads one integer field of the table on the stack top into *out. A field
 * that is not there takes def, or fails when def is negative. False for a
 * value that is not an integer from lo to hi. */
static bool brcByteField(lua_State *L, const char *name, int def, int lo,
                         int hi, BYTE *out) {
  lua_Integer v = def;
  bool ok = true;
  lua_getfield(L, -1, name);
  if (lua_isnil(L, -1)) {
    ok = def >= 0;
  } else if (lua_isinteger(L, -1)) {
    v = lua_tointeger(L, -1);
    ok = v >= lo && v <= hi;
  } else {
    ok = false;
  }
  lua_pop(L, 1);
  if (ok) *out = (BYTE)v;
  return ok;
}

/* Reads the optional route of the order_status table on the stack top: a flat
 * list of x, y map squares. False when it is there and is not one, or is
 * longer than BOT_ORDER_ROUTE_MAX corners. */
static bool brcRouteField(lua_State *L, BYTE *xy, BYTE *count) {
  size_t n, i;
  bool ok = true;
  *count = 0;
  lua_getfield(L, -1, "route");
  if (!lua_isnil(L, -1)) {
    ok = lua_istable(L, -1);
    n = ok ? (size_t)lua_rawlen(L, -1) : 0;
    if (n % 2 != 0 || n > 2 * BOT_ORDER_ROUTE_MAX) ok = false;
    for (i = 0; ok && i < n; i++) {
      lua_Integer v;
      lua_rawgeti(L, -1, (int)i + 1);
      v = lua_isinteger(L, -1) ? lua_tointeger(L, -1) : -1;
      lua_pop(L, 1);
      if (v < 0 || v > 255) ok = false;
      else xy[i] = (BYTE)v;
    }
    if (ok) *count = (BYTE)(n / 2);
  }
  lua_pop(L, 1);
  return ok;
}

void brainCoreExtractOutput(lua_State *L, BrainInfo *info) {
  if (!lua_istable(L, -1)) {
    return;
  }

  /* holdkeys */
  lua_getfield(L, -1, "holdkeys");
  if (lua_isinteger(L, -1) && info->holdkeys) {
    *(info->holdkeys) = (uint32_t)lua_tointeger(L, -1);
  }
  lua_pop(L, 1);

  /* tapkeys */
  lua_getfield(L, -1, "tapkeys");
  if (lua_isinteger(L, -1) && info->tapkeys) {
    *(info->tapkeys) = (uint32_t)lua_tointeger(L, -1);
  }
  lua_pop(L, 1);

  /* build */
  lua_getfield(L, -1, "build");
  if (lua_istable(L, -1) && info->build) {
    lua_getfield(L, -1, "x");
    info->build->x = (MAP_X)lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, -1, "y");
    info->build->y = (MAP_Y)lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, -1, "action");
    info->build->action = (BUILDMODE)lua_tointeger(L, -1);
    lua_pop(L, 1);
  }
  lua_pop(L, 1);

  /* wantallies */
  lua_getfield(L, -1, "wantallies");
  if (lua_isinteger(L, -1) && info->wantallies) {
    *(info->wantallies) = (PlayerBitMap)lua_tointeger(L, -1);
  }
  lua_pop(L, 1);

  /* messagedest */
  lua_getfield(L, -1, "messagedest");
  if (lua_isinteger(L, -1) && info->messagedest) {
    *(info->messagedest) = (PlayerBitMap)lua_tointeger(L, -1);
  }
  lua_pop(L, 1);

  /* sendmessage */
  lua_getfield(L, -1, "sendmessage");
  if (lua_isstring(L, -1) && info->sendmessage) {
    size_t      len;
    const char *s = lua_tolstring(L, -1, &len);
    if (len > 0 && len <= 253) {
      info->sendmessage[0] = (u_char)len;
      memcpy(info->sendmessage + 1, s, len);
      info->sendmessage[len + 1] = '\0';
    }
  }
  lua_pop(L, 1);

  /* ping_kind / ping_x / ping_y — one smart ping the brain wants on the
   * map this think. All three must be integers for the request to count,
   * which is why the pending flag is set here rather than derived from the
   * kind: PING_KIND_STANDARD is 0, so a kind of zero is a real kind and
   * cannot double as "no ping". ping_pending was cleared when the engine
   * built this BrainInfo, so a brain that says nothing places nothing. */
  {
    lua_Integer pk = 0, px = 0, py = 0;
    int haveKind, haveX, haveY;
    lua_getfield(L, -1, "ping_kind");
    haveKind = lua_isinteger(L, -1);
    if (haveKind) pk = lua_tointeger(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, -1, "ping_x");
    haveX = lua_isinteger(L, -1);
    if (haveX) px = lua_tointeger(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, -1, "ping_y");
    haveY = lua_isinteger(L, -1);
    if (haveY) py = lua_tointeger(L, -1);
    lua_pop(L, 1);
    if (haveKind && haveX && haveY && pk >= 0 && pk < 256 &&
        px >= 0 && px <= 0xFFFF && py >= 0 && py <= 0xFFFF) {
      info->ping_pending = 1;
      info->ping_kind    = (BYTE)pk;
      info->ping_x       = (WORLD_X)px;
      info->ping_y       = (WORLD_Y)py;
    }
  }

  /* order_status = { to=, state=, reason=, kind=, id=, mx=, my=, eta=,
   * route= } — one
   * status for the player whose order this bot holds. to, state, reason and
   * kind must be there; one bad value drops the whole request. */
  lua_getfield(L, -1, "order_status");
  if (lua_istable(L, -1)) {
    BYTE to, state, reason, kind, id, mx, my, eta, corners;
    BYTE route[2 * BOT_ORDER_ROUTE_MAX];
    if (brcByteField(L, "to", -1, 0, MAX_TANKS - 1, &to) &&
        brcByteField(L, "state", -1, 0, 255, &state) &&
        brcByteField(L, "reason", -1, 0, 255, &reason) &&
        brcByteField(L, "kind", -1, 0, 255, &kind) &&
        brcByteField(L, "id", BOT_ORDER_NO_ID, 0, 255, &id) &&
        brcByteField(L, "mx", 0, 0, 255, &mx) &&
        brcByteField(L, "my", 0, 0, 255, &my) &&
        brcByteField(L, "eta", BOT_ORDER_NO_ETA, 0, 255, &eta) &&
        brcRouteField(L, route, &corners) &&
        botOrderStatusInRange(state, reason, kind)) {
      info->order_status_pending = 1;
      info->order_status_to      = to;
      info->order_status_state   = state;
      info->order_status_reason  = reason;
      info->order_status_kind    = kind;
      info->order_status_id      = id;
      info->order_status_mx      = mx;
      info->order_status_my      = my;
      info->order_status_eta     = eta;
      info->order_status_route_count = corners;
      memcpy(info->order_status_route, route, 2 * (size_t)corners);
    }
  }
  lua_pop(L, 1);
}

/* ------------------------------------------------------------------ */
/* Brain crash logging                                                 */
/* ------------------------------------------------------------------ */
/* Lua error in brain.think() causes the producer in bot_manager.c to
 * remove the bot from the game (j->needRemove). Without crash logging
 * the disappearance is silent. These helpers:
 *   1. Install a debug.traceback message handler so pcall returns the
 *      full Lua stack.
 *   2. Write a unique file per crash — never overwritten — with a
 *      searchable banner "===== BRAIN CRASH =====" and [BRAIN_CRASH]
 *      tagged lines. Filename embeds UTC timestamp, PID, lua_State
 *      pointer, and (if readable) state.bot_index.
 *   3. Also tag stderr lines with [BRAIN_CRASH] so debugger consoles
 *      surface the failure without grepping log files.
 * No CLI switch — always on.
 */

/* The text the per-think budget hook in bot_manager.c raises. Lua puts
 * "<chunk>:<line>: " in front of it, so it is matched as a substring. */
#define BRC_BUDGET_KILL_TEXT "tick_budget_exceeded"

/* Not static so tests/unit/test_brain_crash_log.c can call it through a
 * lua_pcall of its own. */
int brc_traceback_msgh(lua_State *L) {
  const char *msg = lua_tostring(L, 1);
  /* A budget kill's message is thrown away by the caller, so building a
   * traceback for it only costs time. The budget hook raises only while it
   * is installed, so a message that merely mentions the text with no hook
   * (brain.open / brain.close) keeps its traceback. */
  if (msg != NULL && lua_gethook(L) != NULL &&
      strstr(msg, BRC_BUDGET_KILL_TEXT) != NULL) {
    return 1;
  }
  if (msg == NULL) {
    if (luaL_callmeta(L, 1, "__tostring") && lua_type(L, -1) == LUA_TSTRING) {
      return 1;
    }
    msg = lua_pushfstring(L, "(error object is a %s value)",
                           luaL_typename(L, 1));
  }
  luaL_traceback(L, L, msg, 1);
  return 1;
}

/* Best-effort read of state.bot_index (Lua-side identifier matching
 * print2_botN.log / playerN.jsonl). Returns -1 if unavailable. Never
 * raises. */
static int brc_read_bot_index(lua_State *L) {
  int top = lua_gettop(L);
  int idx = -1;
  brainCoreGetGlobalRaw(L, "state");
  if (lua_istable(L, -1)) {
    brc_raw_field(L, "bot_index");
    if (lua_isnumber(L, -1)) {
      idx = (int)lua_tointeger(L, -1);
    }
  }
  lua_settop(L, top);
  return idx;
}

/* Best-effort read of an integer field from the global "state" table.
 * Returns -1 if missing / not a number. */
static int brc_read_state_int(lua_State *L, const char *field) {
  int top = lua_gettop(L);
  int v = -1;
  brainCoreGetGlobalRaw(L, "state");
  if (lua_istable(L, -1)) {
    brc_raw_field(L, field);
    if (lua_isnumber(L, -1)) v = (int)lua_tointeger(L, -1);
  }
  lua_settop(L, top);
  return v;
}

static bool brc_debug_mode(lua_State *L);

/* Best-effort copy of _G.DEBUG_SESSION_DIR into out (NUL-terminated).
 * Returns true if set & non-empty. A brain can write that global, so it counts
 * only on a host that runs the brain in debug mode. */
static bool brc_read_session_dir(lua_State *L, char *out, size_t outsz) {
  int top = lua_gettop(L);
  bool ok = false;
  out[0] = '\0';
  if (!brc_debug_mode(L)) return false;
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

/* The host's word on debug mode, in the registry where a brain cannot write
 * it, unlike its BRAIN_DEBUG_MODE global. */
static const char brc_host_debug_key = 0;

void brainCoreSetHostDebugMode(lua_State *L, bool on) {
  lua_pushboolean(L, on);
  lua_rawsetp(L, LUA_REGISTRYINDEX, &brc_host_debug_key);
}

/* Production hosts (WinBolo / WinBoloDS) say no at brain creation, so brains
 * there write NO crash/error files to disk — stderr surfacing still fires
 * regardless. */
static bool brc_debug_mode(lua_State *L) {
  int top = lua_gettop(L);
  lua_rawgetp(L, LUA_REGISTRYINDEX, &brc_host_debug_key);
  bool on = lua_toboolean(L, -1) != 0;
  lua_settop(L, top);
  return on;
}

/* Rate-limit key in the Lua registry: stores the last UNIX timestamp
 * a crash file was written for this brain. Per-brain (each brain has
 * its own lua_State + registry) so two brains crashing at the same
 * time both get logged; only repeats from the SAME brain are throttled.
 * Address-of a static is the standard light-userdata key idiom. */
static const char kBrcCrashRateLimitKey;

/* Crashes within this many seconds of a previous crash on the same
 * brain get suppressed (stderr still fires, file is skipped). 30s
 * is short enough that a transient crash from one tick re-arms quickly
 * but long enough that a chronic per-tick crash can't fill the disk
 * (50 ticks/sec × 30s = at most 1 file per 1500 crashes). */
#define BRC_CRASH_RATE_LIMIT_SECS 30

/* Returns true if this crash should be suppressed (rate-limited).
 * Updates the registry timestamp on a non-suppressed call so the next
 * caller can see we just logged. */
static bool brc_should_suppress_crash_file(lua_State *L, time_t now) {
  lua_pushlightuserdata(L, (void *)&kBrcCrashRateLimitKey);
  lua_rawget(L, LUA_REGISTRYINDEX);
  time_t last = (time_t)lua_tointeger(L, -1);
  lua_pop(L, 1);

  if (last != 0 && (now - last) < BRC_CRASH_RATE_LIMIT_SECS) {
    return true;
  }
  lua_pushlightuserdata(L, (void *)&kBrcCrashRateLimitKey);
  lua_pushinteger(L, (lua_Integer)now);
  lua_rawset(L, LUA_REGISTRYINDEX);
  return false;
}

/* Write a brain crash report. err_or_traceback is the pcall payload
 * (error string + "\nstack traceback:\n..." from the msgh). method is
 * "think" / "init" / whatever — used in the banner and filename. Not
 * static so the unit test in tests/unit/test_brain_crash_log.c can
 * invoke it directly without standing up a full BrainInfo. */
/* Set by the host once the brain C bindings are registered; see
 * brainCoreSetLogFlushHook. NULL in binaries that don't link them. */
static void (*s_log_flush_hook)(void) = NULL;

void brainCoreSetLogFlushHook(void (*fn)(void)) { s_log_flush_hook = fn; }

/* Set the same way; closes the brain log writer's open files. */
static void (*s_log_release_hook)(void) = NULL;

void brainCoreSetLogReleaseHook(void (*fn)(void)) { s_log_release_hook = fn; }

void brainCoreReleaseLogFiles(void) {
  if (s_log_release_hook) s_log_release_hook();
}

/* The end of the stderr crash line: what happened to the crash file. A host
 * not in brain debug mode writes no file at all, so the line must not name
 * one. A debug host whose fopen failed names the path it could not write.
 * Not static so tests/unit/test_brain_crash_log.c can check each case. */
void brc_crash_file_note(bool debug_mode, bool suppress_file,
                         bool file_written, const char *path,
                         char *out, size_t outsz) {
  if (out == NULL || outsz == 0) return;
  if (!debug_mode) {
    SDL_snprintf(out, outsz,
                 "no crash file written; the full error is on the next line");
  } else if (suppress_file) {
    SDL_snprintf(out, outsz,
                 "file SUPPRESSED (rate-limit: same brain crashed within %ds)",
                 BRC_CRASH_RATE_LIMIT_SECS);
  } else if (!file_written) {
    SDL_snprintf(out, outsz, "could not write %s", path ? path : "?");
  } else {
    SDL_snprintf(out, outsz, "see %s", path ? path : "?");
  }
}

void brc_write_crash_log(lua_State *L,
                         const char *method,
                         const char *err_or_traceback) {
  brc_write_crash_log_to(L, method, err_or_traceback, stderr);
}

void brc_write_crash_log_to(lua_State *L,
                            const char *method,
                            const char *err_or_traceback,
                            FILE *err_out) {
  if (err_out == NULL) err_out = stderr;
  if (err_or_traceback == NULL) err_or_traceback = "(no error message)";
  if (method == NULL) method = "?";

  /* Push the brain's own buffered log output to disk BEFORE writing the crash
   * report. The threaded writer batches roughly a second of print2 at a time,
   * so without this the lines that explain the crash can still be sitting in
   * the queue when the process goes down right after this function. */
  if (s_log_flush_hook) s_log_flush_hook();

  /* Timestamps: UTC (for filenames + cross-host comparison) and local
   * (for at-a-glance reading next to other session logs). */
  time_t now = time(NULL);
  struct tm tm_utc, tm_local;
#ifdef _WIN32
  gmtime_s(&tm_utc, &now);
  localtime_s(&tm_local, &now);
#else
  gmtime_r(&now, &tm_utc);
  localtime_r(&now, &tm_local);
#endif
  char ts_utc[32], ts_local[32];
  strftime(ts_utc,   sizeof(ts_utc),   "%Y%m%d_%H%M%SZ",     &tm_utc);
  strftime(ts_local, sizeof(ts_local), "%Y-%m-%d %H:%M:%S",  &tm_local);

  int bot_idx = brc_read_bot_index(L);
  int tick    = brc_read_state_int(L, "tick");
  int pid     = brc_getpid();
  uintptr_t lptr = (uintptr_t)L;

  char session_dir[512];
  bool has_session = brc_read_session_dir(L, session_dir, sizeof(session_dir));

  /* File writes are gated to debug hosts (BRAIN_DEBUG_MODE, set by -brain-debug);
   * production WinBolo / WinBoloDS write NO crash files to disk. The stderr
   * surface below still fires so a production crash is never silent. */
  bool debug_mode = brc_debug_mode(L);

  /* Rate-limit: if this brain crashed within the last
   * BRC_CRASH_RATE_LIMIT_SECS, skip the file write so a perpetually-
   * crashing brain (we no longer remove the bot on Lua error — see
   * bot_manager.c runBotThinkJobImpl) can't fill the disk. Stderr
   * still fires below so the crash is never invisible. */
  bool suppress_file = brc_should_suppress_crash_file(L, now);

  /* Filename: bot index if known, else lua_State pointer. Goes inside
   * DEBUG_SESSION_DIR if BrainTest set one (so each session's crashes
   * are colocated with its other logs); else CWD. Unique per crash. */
  char path[1024];
  const char *prefix = has_session ? session_dir : ".";
  if (bot_idx >= 0) {
    SDL_snprintf(path, sizeof(path),
                 "%s/brain_crash_%s_pid%d_bot%d.log",
                 prefix, ts_utc, pid, bot_idx);
  } else {
    SDL_snprintf(path, sizeof(path),
                 "%s/brain_crash_%s_pid%d_L%p.log",
                 prefix, ts_utc, pid, (void *)lptr);
  }

  /* Per-crash file: debug hosts only, and rate-limited so a chronically-
   * crashing brain can't fill the disk. Production (debug off) writes nothing;
   * the stderr surface below still fires. */
  FILE *f = (suppress_file || !debug_mode) ? NULL : fopen(path, "wb");
  bool file_written = (f != NULL);
  if (f) {
    fprintf(f, "===== BRAIN CRASH =====\n");
    fprintf(f, "[BRAIN_CRASH] method=brain.%s\n", method);
    fprintf(f, "[BRAIN_CRASH] timestamp_utc=%s\n", ts_utc);
    fprintf(f, "[BRAIN_CRASH] timestamp_local=%s\n", ts_local);
    fprintf(f, "[BRAIN_CRASH] debug_session_dir=%s\n",
            has_session ? session_dir : "(none)");
    fprintf(f, "[BRAIN_CRASH] pid=%d\n", pid);
    fprintf(f, "[BRAIN_CRASH] lua_state=%p\n", (void *)lptr);
    fprintf(f, "[BRAIN_CRASH] bot_index=%d\n", bot_idx);
    fprintf(f, "[BRAIN_CRASH] state.tick=%d\n", tick);
    fprintf(f, "[BRAIN_CRASH] ----- error + traceback below -----\n");
    fprintf(f, "%s\n", err_or_traceback);
    fprintf(f, "===== END BRAIN CRASH =====\n");
    fflush(f);
    fclose(f);
  }

  /* Combined append-only crash log: EVERY Lua crash's full traceback appended
   * here (ignoring the per-crash-file rate-limit) so one file is the complete
   * chronological record of a run. Debug hosts only (-brain-debug); one growing
   * file rather than 1500 separate ones, bounded in practice by bot_manager
   * kicking a brain that crashes every tick. Same prefix as the per-crash files
   * (session dir if set, else CWD). */
  if (debug_mode) {
    char all_path[1024];
    SDL_snprintf(all_path, sizeof(all_path), "%s/brain_crashes.log", prefix);
    FILE *af = fopen(all_path, "ab");
    if (af) {
      fprintf(af, "===== BRAIN CRASH =====\n");
      fprintf(af, "[BRAIN_CRASH] method=brain.%s\n", method);
      fprintf(af, "[BRAIN_CRASH] timestamp_utc=%s\n", ts_utc);
      fprintf(af, "[BRAIN_CRASH] timestamp_local=%s\n", ts_local);
      fprintf(af, "[BRAIN_CRASH] pid=%d bot_index=%d state.tick=%d lua_state=%p\n",
              pid, bot_idx, tick, (void *)lptr);
      fprintf(af, "[BRAIN_CRASH] ----- error + traceback below -----\n");
      fprintf(af, "%s\n", err_or_traceback);
      fprintf(af, "===== END BRAIN CRASH =====\n\n");
      fflush(af);
      fclose(af);
    }
  }

  /* Stderr surface so the failure is visible without grepping. Always
   * fires (even when the file was suppressed) so a chronically-crashing
   * brain stays loud in the console — just with a clear note that the
   * file isn't being re-emitted, or that none is written at all when the
   * host is not in brain debug mode. */
  char file_note[1200];
  brc_crash_file_note(debug_mode, suppress_file, file_written, path,
                      file_note, sizeof(file_note));
  fprintf(err_out,
          "[BRAIN_CRASH] brain.%s() crashed at %s (bot_index=%d tick=%d L=%p) — %s\n",
          method, ts_local, bot_idx, tick, (void *)lptr, file_note);
  fprintf(err_out, "[BRAIN_CRASH] %s\n", err_or_traceback);
  fflush(err_out);

  /* One-line index entry in brain_error.log (inside the session dir if
   * applicable) for tail-watchers; back-points at the full crash file, or
   * says "(not written)" when that file could not be opened.
   * Skipped on rate-limit so the index doesn't grow without bound, and
   * skipped entirely in production (BRAIN_DEBUG_MODE off). */
  if (!suppress_file && debug_mode) {
    char idx_path[1024];
    SDL_snprintf(idx_path, sizeof(idx_path), "%s/brain_error.log", prefix);
    FILE *idx = fopen(idx_path, "a");
    if (idx) {
      fprintf(idx,
              "[BRAIN_CRASH] %s (%s) bot=%d tick=%d pid=%d L=%p method=%s file=%s\n",
              ts_utc, ts_local, bot_idx, tick, pid, (void *)lptr, method,
              file_written ? path : "(not written)");
      fclose(idx);
    }
  }
}

/* ------------------------------------------------------------------ */
/* Brain method invocation                                             */
/* ------------------------------------------------------------------ */

/* What a budget kill needs afterwards, wherever it was caught.
 *
 * The budget hook is STILL ARMED here: bot_manager.c's runBotThinkJob()
 * uninstalls it only after brainCoreCallThink returns (its "single uninstall
 * point" sits after runBotThinkJobImpl). Running any more Lua with a hook whose
 * deadline is already in the past would re-fire and kill us mid-flush, so disarm
 * first. The wrapper's own lua_sethook(L, NULL, 0, 0) then runs as a harmless
 * idempotent repeat, and states without a hook (BrainTest's singleton brain) are
 * unaffected.
 *
 * Then flush the killed tick's buffered print2 lines. Without this the whole
 * tick's log -- exactly the lines needed to see WHY it blew the budget -- is
 * discarded by the next tick's print2.set_tick(). The brain publishes
 * _G.brain_flush_killed in Brain.open; it's a no-op when the buffer is empty, so
 * opt/ and non-debug runs cost one global lookup. Errors here are swallowed: a
 * broken flush must never turn a recoverable budget kill into a crash. */
static void brc_finish_kill(lua_State *L, int top) {
  lua_sethook(L, NULL, 0, 0);
  lua_settop(L, top);
  brainCoreGetGlobalRaw(L, "brain_flush_killed");
  if (lua_isfunction(L, -1)) {
    lua_pushstring(L, botManagerLastKillSite(L));
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
      lua_pop(L, 1); /* discard the error object */
    }
  } else {
    lua_pop(L, 1);
  }
  lua_settop(L, top);
}

/* brainClockUs at the return of this thread's last brain.think() Lua call. */
static BU_TLS double t_brcRetUs;
double brainCoreLastReturnUs(void) { return t_brcRetUs; }

/* Think-start gap measure (log only): the real clock and this thread's CPU
 * time just before the last brain.think() lua_pcall on this thread. */
static BU_TLS double t_brcCallRealUs;
static BU_TLS double t_brcCallCpuUs;
double brainCoreLastCallRealUs(void) { return t_brcCallRealUs; }
double brainCoreLastCallCpuUs(void) { return t_brcCallCpuUs; }

double brainRealUs(void) {
  return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency() * 1000000.0;
}

#if defined(_WIN32) && defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
/* QueryThreadCycleTime counts TSC ticks. The TSC rate comes from the TSC
 * and the performance counter since the first call (no wait): unknown (-1)
 * for the first 200 ms of the process. */
static SDL_AtomicInt s_tscAnchorSet;
static volatile uint64_t s_tscAnchor, s_qpcAnchor;
static volatile double s_tscPerUs;
#endif

double brainThreadCpuUs(void) {
#if defined(_WIN32) && defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  unsigned long long c = 0;
  double r = s_tscPerUs;
  if (r <= 0.0) {
    Uint64 q = SDL_GetPerformanceCounter();
    uint64_t tsc = __rdtsc();
    if (SDL_CompareAndSwapAtomicInt(&s_tscAnchorSet, 0, 1)) {
      s_qpcAnchor = q;
      s_tscAnchor = tsc;
      SDL_SetAtomicInt(&s_tscAnchorSet, 2);
      return -1.0;
    }
    if (SDL_GetAtomicInt(&s_tscAnchorSet) != 2) return -1.0;
    {
      double us = (double)(q - s_qpcAnchor) / (double)SDL_GetPerformanceFrequency() * 1000000.0;
      if (us < 200000.0) return -1.0;
      r = (double)(tsc - s_tscAnchor) / us;
      if (us >= 2000000.0) s_tscPerUs = r;  /* fixed from 2 s on */
    }
  }
  QueryThreadCycleTime(GetCurrentThread(), &c);
  return (double)c / r;
#elif defined(_WIN32)
  return -1.0;
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return -1.0;
  return (double)ts.tv_sec * 1000000.0 + (double)ts.tv_nsec / 1000.0;
#endif
}

static bool brc_call_think(lua_State *L, BrainInfo *info, bool *out_killed) {
  int top = lua_gettop(L);

  if (out_killed) *out_killed = false;

  /* Reset the per-think allocation counters, but only on states that
   * actually carry the counting wrapper — identity-checked so states
   * without it (e.g. the lua_strip tool) are untouched. */
  {
    void *allocUd = NULL;
    if (lua_getallocf(L, &allocUd) == brc_counting_alloc && allocUd) {
      BrcAllocCounter *ctx = (BrcAllocCounter *)allocUd;
      ctx->allocN = 0;
      ctx->allocBytes = 0;
    }
  }

  brainCoreGetGlobalRaw(L, "brain");
  if (!lua_istable(L, -1)) {
    WB_CONSOLE_WARN(WB_LOG_CAT_LUA, "brainCore: 'brain' global is not a table");
    if (brc_debug_mode(L)) { FILE *ef = fopen("brain_error.log", "a"); if (ef) { fprintf(ef, "brain global is not a table (type=%d)\n", lua_type(L, -1)); fclose(ef); } }
    lua_settop(L, top);
    return false;
  }

  lua_getfield(L, -1, "think");
  if (!lua_isfunction(L, -1)) {
    WB_CONSOLE_WARN(WB_LOG_CAT_LUA, "brainCore: brain.think is not a function");
    if (brc_debug_mode(L)) { FILE *ef = fopen("brain_error.log", "a"); if (ef) { fprintf(ef, "brain.think is not a function (type=%d)\n", lua_type(L, -1)); fclose(ef); } }
    lua_settop(L, top);
    return false;
  }

  /* Push traceback msgh BELOW the function so lua_pcall reports full
   * stack on error. Stack before pcall:
   *   [brain, msgh, brain.think, info_arg]
   * msgh_idx is the absolute index of msgh. */
  lua_pushcfunction(L, brc_traceback_msgh);  /* [brain, think, msgh] */
  lua_insert(L, -2);                          /* [brain, msgh, think] */
  int msgh_idx = lua_gettop(L) - 1;           /* msgh is one below top */

  brainCorePushInfo(L, info);                 /* [brain, msgh, think, info] */

  t_brcCallRealUs = brainRealUs();
  t_brcCallCpuUs = brainThreadCpuUs();
  int callRc = lua_pcall(L, 1, 1, msgh_idx);
  t_brcRetUs = brainClockUs();
  if (callRc != LUA_OK) {
    const char *errMsg = lua_tostring(L, -1);
    /* Budget-hook sentinel: Lua prepends "<chunkname>:<line>: " to
     * luaL_error messages, so the suffix is the stable match point.
     * On a kill we report the abort to the producer (returns false
     * with *out_killed = true) but do NOT log to brain_error.log or
     * pipe through Lua print() — the bot is going to keep running,
     * and a chronically slow brain would otherwise flood the log
     * with the same line every tick. The producer's rate-limited
     * overrun warning covers operator visibility. */
    bool killed = (out_killed != NULL && errMsg != NULL &&
                   strstr(errMsg, BRC_BUDGET_KILL_TEXT) != NULL);
    if (killed) {
      *out_killed = true;
      brc_finish_kill(L, top);
      return false;
    }
    /* Full crash report: timestamped per-bot file with traceback + a
     * stderr/[BRAIN_CRASH] surface. errMsg here is the value returned
     * by brc_traceback_msgh, i.e. "<err>\nstack traceback:\n...". */
    brc_write_crash_log(L, "think", errMsg);
    /* Route error through Lua print() so BrainTest Print Output captures it.
     * Wrap in pcall so a busted print() can't re-enter this same path. */
    brainCoreGetGlobalRaw(L, "print");
    if (lua_isfunction(L, -1)) {
      lua_pushfstring(L, "[BRAIN_CRASH] brain.think() error: %s",
                      errMsg ? errMsg : "(unknown)");
      lua_pcall(L, 1, 0, 0);
    } else {
      lua_pop(L, 1);
    }
    lua_settop(L, top);
    return false;
  }

  brainCoreExtractOutput(L, info);
  lua_settop(L, top);
  return true;
}

static bool brc_call_method(lua_State *L, BrainInfo *info, const char *method) {
  int top = lua_gettop(L);

  brainCoreGetGlobalRaw(L, "brain");
  if (!lua_istable(L, -1)) {
    lua_settop(L, top);
    return false;
  }

  lua_getfield(L, -1, method);
  if (!lua_isfunction(L, -1)) {
    lua_settop(L, top);
    return true; /* optional — not an error */
  }

  /* Install traceback msgh below the function so errors include the
   * full Lua stack. Stack: [brain, msgh, method_fn, info_arg]. */
  lua_pushcfunction(L, brc_traceback_msgh);
  lua_insert(L, -2);
  int msgh_idx = lua_gettop(L) - 1;

  brainCorePushInfo(L, info);

  if (lua_pcall(L, 1, 0, msgh_idx) != LUA_OK) {
    const char *errMsg = lua_tostring(L, -1);
    brc_write_crash_log(L, method, errMsg);
    lua_settop(L, top);
    return false;
  }

  lua_settop(L, top);
  return true;
}

/* The brain holds tables these two read and write outside its own pcall: its
 * globals, the brain table, the info tree and what think returned. A metamethod
 * it set on one of them can raise there, and an error with no pcall to catch it
 * ends the whole program, every other game on a server included. So the whole
 * call runs protected, and such an error is a failed call like any other.
 *
 * These two are on the Lua stack below the brain's think, so a VM with the full
 * debug library can get them from debug.getinfo and call them with anything.
 * The sandbox hides function objects from getinfo, and each still checks its
 * argument, since any other value would be read here as a BrcCallArgs. A
 * sandboxed brain cannot make a light userdata. With --allow-unsafe-brains the
 * full debug library can, but a brain run that way can already do anything. */
typedef struct {
  BrainInfo  *info;
  bool       *outKilled;
  const char *method;
  bool        result;
} BrcCallArgs;

static int brc_protected_think(lua_State *L) {
  BrcCallArgs *a;
  if (!lua_islightuserdata(L, 1)) return 0;
  a = (BrcCallArgs *)lua_touserdata(L, 1);
  a->result = brc_call_think(L, a->info, a->outKilled);
  return 0;
}

static int brc_protected_method(lua_State *L) {
  BrcCallArgs *a;
  if (!lua_islightuserdata(L, 1)) return 0;
  a = (BrcCallArgs *)lua_touserdata(L, 1);
  a->result = brc_call_method(L, a->info, a->method);
  return 0;
}

static bool brc_run_protected(lua_State *L, lua_CFunction fn, BrcCallArgs *a) {
  int top = lua_gettop(L);
  bool result = false;
  int msgh;
  lua_pushcfunction(L, brc_traceback_msgh);
  msgh = lua_gettop(L);
  lua_pushcfunction(L, fn);
  lua_pushlightuserdata(L, a);
  if (lua_pcall(L, 1, 0, msgh) == LUA_OK) {
    result = a->result;
  } else {
    const char *err = lua_tostring(L, -1);
    if (a->outKilled != NULL && err != NULL &&
        strstr(err, BRC_BUDGET_KILL_TEXT) != NULL) {
      /* The budget hook fired in a metamethod. */
      *a->outKilled = true;
      brc_finish_kill(L, top);
    } else {
      brc_write_crash_log(L, a->method, err);
    }
  }
  lua_settop(L, top);
  return result;
}

bool brainCoreCallThink(lua_State *L, BrainInfo *info, bool *out_killed) {
  BrcCallArgs a;
  a.info = info;
  a.outKilled = out_killed;
  a.method = "think";
  a.result = false;
  return brc_run_protected(L, brc_protected_think, &a);
}

bool brainCoreCallMethod(lua_State *L, BrainInfo *info, const char *method) {
  BrcCallArgs a;
  a.info = info;
  a.outKilled = NULL;
  a.method = method;
  a.result = false;
  return brc_run_protected(L, brc_protected_method, &a);
}

/* ------------------------------------------------------------------ */
/* C Pathfinder Lua wrappers (cpf_* globals)                           */
/* ------------------------------------------------------------------ */

/* Helper: extract BrainPathfinder* from upvalue 1 (pointer-to-pointer) */
#define CPF_GET(L) \
  BrainPathfinder **ppf = (BrainPathfinder **)lua_touserdata(L, lua_upvalueindex(1)); \
  BrainPathfinder *pf = (ppf && *ppf) ? *ppf : NULL; \
  if (!pf) return 0

static int l_cpf_set_terrain_cost(lua_State *L) {
  CPF_GET(L);
  int type = (int)luaL_checkinteger(L, 1);
  float cost = (float)luaL_checknumber(L, 2);
  brainPathfinderSetTerrainCost(pf, type, cost);
  return 0;
}

static int l_cpf_set_boat_cost(lua_State *L) {
  CPF_GET(L);
  int type = (int)luaL_checkinteger(L, 1);
  float cost = (float)luaL_checknumber(L, 2);
  brainPathfinderSetBoatCost(pf, type, cost);
  return 0;
}

static int l_cpf_set_terrain_speed(lua_State *L) {
  CPF_GET(L);
  int type = (int)luaL_checkinteger(L, 1);
  float speed = (float)luaL_checknumber(L, 2);
  brainPathfinderSetTerrainSpeed(pf, type, speed);
  return 0;
}

static int l_cpf_set_config(lua_State *L) {
  CPF_GET(L);
  const char *key = luaL_checkstring(L, 1);
  float value = (float)luaL_checknumber(L, 2);
  brainPathfinderSetConfig(pf, key, value);
  return 0;
}

static int l_cpf_clear_danger(lua_State *L) {
  CPF_GET(L);
  brainPathfinderClearDanger(pf);
  return 0;
}

static int l_cpf_stamp_pill(lua_State *L) {
  CPF_GET(L);
  int cx = (int)luaL_checkinteger(L, 1);
  int cy = (int)luaL_checkinteger(L, 2);
  int radius = (int)luaL_checkinteger(L, 3);
  float base_danger = (float)luaL_checknumber(L, 4);
  float anger = (float)luaL_checknumber(L, 5);
  brainPathfinderStampPill(pf, cx, cy, radius, base_danger, anger);
  return 0;
}

static int l_cpf_set_danger(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  float value = (float)luaL_checknumber(L, 3);
  brainPathfinderSetDanger(pf, x, y, value);
  return 0;
}

/* cpf_load_pill_danger_from_threat() — C-to-C danger load.
 * Reads naThreatGetPillGrid() directly (no Lua table iteration).
 * Replaces cpf_load_danger(threat.pill_grid) now that pill_grid lives in C. */
static int l_cpf_load_pill_danger_from_threat(lua_State *L) {
  CPF_GET(L);
  float *pg = naThreatGetPillGrid(L);
  brainPathfinderClearDanger(pf);
  if (!pg) return 0;
  for (int k = 0; k < 65536; k++) {
    if (pg[k] > 0.0f) {
      int x = k & 255;
      int y = (k >> 8) & 255;
      brainPathfinderSetDanger(pf, x, y, pg[k]);
    }
  }
  return 0;
}

/* Batch-load the entire danger grid from a Lua table keyed by mkey
 * (my*256 + mx) -> value. Clears the grid first. One C call replaces
 * the per-entry cpf_set_danger loop driven from Lua. */
static int l_cpf_load_danger(lua_State *L) {
  CPF_GET(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  brainPathfinderClearDanger(pf);
  lua_pushnil(L);
  while (lua_next(L, 1) != 0) {
    lua_Integer k = luaL_checkinteger(L, -2);
    float v = (float)luaL_checknumber(L, -1);
    int x = (int)(k & 255);
    int y = (int)((k >> 8) & 255);
    brainPathfinderSetDanger(pf, x, y, v);
    lua_pop(L, 1);
  }
  return 0;
}

static int l_cpf_set_overlay(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  float value = (float)luaL_checknumber(L, 3);
  brainPathfinderSetOverlay(pf, x, y, value);
  return 0;
}

static int l_cpf_clear_overlay(lua_State *L) {
  CPF_GET(L);
  brainPathfinderClearOverlay(pf);
  return 0;
}

static int l_cpf_get_overlay(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  lua_pushnumber(L, (double)brainPathfinderGetOverlay(pf, x, y));
  return 1;
}

static int l_cpf_get_danger(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  lua_pushnumber(L, (double)brainPathfinderGetDanger(pf, x, y));
  return 1;
}

static int l_cpf_astar_log_enable(lua_State *L) {
  const char *path = luaL_optstring(L, 1, NULL);
  brainPathfinderEnableLogPath(path);
  return 0;
}

static int l_cpf_astar_log_set_tick(lua_State *L) {
  int tick = (int)luaL_checkinteger(L, 1);
  brainPathfinderSetLogTick(tick);
  return 0;
}

/* cpf_set_danger_offset(x, y, value) — set per-tile danger offset (negative = subtract) */
static int l_cpf_set_danger_offset(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  int v = (int)luaL_checknumber(L, 3);
  if (v < -32768) v = -32768;
  if (v >  32767) v =  32767;
  brainPathfinderSetDangerOffset(pf, x, y, (int16_t)v);
  return 0;
}

/* cpf_clear_danger_offset() — zero all danger offsets */
static int l_cpf_clear_danger_offset(lua_State *L) {
  CPF_GET(L);
  brainPathfinderClearDangerOffset(pf);
  return 0;
}

/* cpf_load_danger_offset(table [, scale]) — bulk-load offsets from mkey-keyed
 * Lua table. Optional scale multiplier (default 1.0); pass -1 to subtract a
 * pill contrib table. Clears first. */
static int l_cpf_load_danger_offset(lua_State *L) {
  CPF_GET(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  float scale = (float)luaL_optnumber(L, 2, 1.0);
  brainPathfinderClearDangerOffset(pf);
  lua_pushnil(L);
  while (lua_next(L, 1) != 0) {
    lua_Integer k = luaL_checkinteger(L, -2);
    int v = (int)((float)luaL_checknumber(L, -1) * scale);
    int x = (int)(k & 255);
    int y = (int)((k >> 8) & 255);
    if (v < -32768) v = -32768;
    if (v >  32767) v =  32767;
    brainPathfinderSetDangerOffset(pf, x, y, (int16_t)v);
    lua_pop(L, 1);
  }
  return 0;
}

static int l_cpf_clear_influence(lua_State *L) {
  CPF_GET(L);
  brainPathfinderClearInfluence(pf);
  return 0;
}

static int l_cpf_stamp_influence(lua_State *L) {
  CPF_GET(L);
  int cx = (int)luaL_checkinteger(L, 1);
  int cy = (int)luaL_checkinteger(L, 2);
  int radius = (int)luaL_checkinteger(L, 3);
  int strength = (int)luaL_checkinteger(L, 4);
  brainPathfinderStampInfluence(pf, cx, cy, radius, strength);
  return 0;
}

static int l_cpf_influence_at(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  int16_t value = brainPathfinderInfluenceAt(pf, x, y);
  lua_pushinteger(L, (int)value);
  return 1;
}

/* pill_portfolio.lua's front tests in C (PP_FRONT_C), on the same grid
 * as cpf_influence_at. A square's numbers are truncated to integers as
 * luaL_checkinteger does in cpf_influence_at. */
static int cpfOnFrontLine(BrainPathfinder *pf, double tx, double ty) {
  if (tx < 1 || tx > 254 || ty < 1 || ty > 254) return 0;
  int x = (int)tx, y = (int)ty;
  int v = brainPathfinderInfluenceAt(pf, x, y);
  if (v == 0) return 0;
  int n = brainPathfinderInfluenceAt(pf, x, (int)(ty - 1));
  int s = brainPathfinderInfluenceAt(pf, x, (int)(ty + 1));
  int w = brainPathfinderInfluenceAt(pf, (int)(tx - 1), y);
  int e = brainPathfinderInfluenceAt(pf, (int)(tx + 1), y);
  if (v > 0) return n < 0 || s < 0 || w < 0 || e < 0;
  return n > 0 || s > 0 || w > 0 || e > 0;
}

/* cpf_on_front_line(tx, ty) -> bool: PP.on_front_line */
static int l_cpf_on_front_line(lua_State *L) {
  CPF_GET(L);
  lua_pushboolean(L, cpfOnFrontLine(pf, luaL_checknumber(L, 1), luaL_checknumber(L, 2)));
  return 1;
}

/* cpf_near_front(mx, my, r) -> bool: PP.near_front, the same loops
 * (dy, then dx, from -r to r by 1) */
static int l_cpf_near_front(lua_State *L) {
  CPF_GET(L);
  double mx = luaL_checknumber(L, 1), my = luaL_checknumber(L, 2);
  double r = luaL_checknumber(L, 3);
  double r2 = r * r;
  for (double dy = -r; dy <= r; dy += 1) {
    for (double dx = -r; dx <= r; dx += 1) {
      if (dx * dx + dy * dy <= r2 && cpfOnFrontLine(pf, mx + dx, my + dy)) {
        lua_pushboolean(L, 1);
        return 1;
      }
    }
  }
  lua_pushboolean(L, 0);
  return 1;
}

/* cpf_neg_neighbours(mx, my) -> n: how many of the 8 squares around
 * (mx, my) have influence < 0 (PP after_front) */
static int l_cpf_neg_neighbours(lua_State *L) {
  CPF_GET(L);
  double mx = luaL_checknumber(L, 1), my = luaL_checknumber(L, 2);
  int neg = 0;
  for (int dy = -1; dy <= 1; dy++)
    for (int dx = -1; dx <= 1; dx++)
      if (!(dx == 0 && dy == 0)
          && brainPathfinderInfluenceAt(pf, (int)(mx + dx), (int)(my + dy)) < 0)
        neg++;
  lua_pushinteger(L, neg);
  return 1;
}

static int l_cpf_clear_neutral_zones(lua_State *L) {
  CPF_GET(L);
  brainPathfinderClearNeutralZones(pf);
  return 0;
}

static int l_cpf_stamp_neutral_zone(lua_State *L) {
  CPF_GET(L);
  brainPathfinderStampNeutralZone(pf, (int)luaL_checkinteger(L, 1),
                                  (int)luaL_checkinteger(L, 2),
                                  (int)luaL_checkinteger(L, 3));
  return 0;
}

static int l_cpf_rebuild_influence_tail(lua_State *L) {
  CPF_GET(L);
  brainPathfinderRebuildInfluenceTail(pf, (int)luaL_checkinteger(L, 1),
                                      (int)luaL_checkinteger(L, 2),
                                      (int)luaL_checkinteger(L, 3),
                                      (int)luaL_checkinteger(L, 4),
                                      (int)luaL_checkinteger(L, 5),
                                      /* deep_margin: optional, so brains that
                                       * predate it (GoalHunter 1.6 and older,
                                       * which must stay bit-for-bit) keep the
                                       * old no-margin behaviour. */
                                      (int)luaL_optinteger(L, 6, 0),
                                      /* enemy_tail: optional and defaults to 1
                                       * (both sides grow) for the same reason
                                       * -- a brain that does not pass it keeps
                                       * the old behaviour. */
                                      (int)luaL_optinteger(L, 7, 1));
  return 0;
}

static int l_cpf_merge_influence_tail(lua_State *L) {
  CPF_GET(L);
  brainPathfinderMergeInfluenceTail(pf);
  return 0;
}

static int l_cpf_influence_tail_stats(lua_State *L) {
  CPF_GET(L);
  int s[7] = {0,0,0,0,0,0,0};
  int i;
  brainPathfinderInfluenceTailStats(pf, s);
  for (i = 0; i < 7; i++) lua_pushinteger(L, s[i]);
  return 7;
}

/* Standoff influence grid (GoalHunter INF_STANDOFF_GRID) */
static int l_cpf_standoff_mirror(lua_State *L) {
  CPF_GET(L);
  brainPathfinderStandoffMirror(pf);
  return 0;
}

static int l_cpf_standoff_clear(lua_State *L) {
  CPF_GET(L);
  brainPathfinderStandoffClear(pf);
  return 0;
}

static int l_cpf_standoff_stamp(lua_State *L) {
  CPF_GET(L);
  brainPathfinderStandoffStamp(pf, (int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2),
                               (int)luaL_checkinteger(L, 3), (int)luaL_checkinteger(L, 4));
  return 0;
}

static int l_cpf_standoff_rebuild_tail(lua_State *L) {
  CPF_GET(L);
  brainPathfinderStandoffRebuildTail(pf, (int)luaL_checkinteger(L, 1),
                                     (int)luaL_checkinteger(L, 2),
                                     (int)luaL_checkinteger(L, 3),
                                     (int)luaL_checkinteger(L, 4),
                                     (int)luaL_checkinteger(L, 5),
                                     (int)luaL_optinteger(L, 6, 0),
                                     (int)luaL_optinteger(L, 7, 1));
  return 0;
}

static int l_cpf_standoff_merge(lua_State *L) {
  CPF_GET(L);
  brainPathfinderStandoffMerge(pf);
  return 0;
}

static int l_cpf_standoff_influence_at(lua_State *L) {
  CPF_GET(L);
  lua_pushinteger(L, brainPathfinderStandoffInfluenceAt(pf, (int)luaL_checkinteger(L, 1),
                                                        (int)luaL_checkinteger(L, 2)));
  return 1;
}

static int l_cpf_influence_tail_at(lua_State *L) {
  CPF_GET(L);
  lua_pushinteger(L, (int)brainPathfinderInfluenceTailAt(pf, (int)luaL_checkinteger(L, 1),
                                                         (int)luaL_checkinteger(L, 2)));
  return 1;
}

static int l_cpf_path_to(lua_State *L) {
  int next_x = -1, next_y = -1;
  int status;
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  int dx = (int)luaL_checkinteger(L, 3);
  int dy = (int)luaL_checkinteger(L, 4);
  int in_boat = (int)luaL_checkinteger(L, 5);
  int shells = (int)luaL_checkinteger(L, 6);
  int trees = (int)luaL_checkinteger(L, 7);
  int mines = (int)luaL_optinteger(L, 8, 0);
  int armour = (int)luaL_optinteger(L, 9, 40);
  int budget = (int)luaL_optinteger(L, 10, 1500);

  /* Log Lua stack trace to A* log if enabled */
  if (pf->astarLog) {
    FILE *alog = (FILE *)pf->astarLog;
    luaL_traceback(L, L, NULL, 1);
    fprintf(alog, "CALLER: boat=%d %s\n", in_boat, lua_tostring(L, -1));
    lua_pop(L, 1);
    fflush(alog);
  }

  status = brainPathfinderPathTo(pf, sx, sy, dx, dy,
                                  in_boat, shells, trees,
                                  mines, armour, budget,
                                  &next_x, &next_y);
  lua_pushinteger(L, status);
  lua_pushinteger(L, next_x);
  lua_pushinteger(L, next_y);
  return 3;
}

static int l_cpf_cost_to(lua_State *L) {
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  int dx = (int)luaL_checkinteger(L, 3);
  int dy = (int)luaL_checkinteger(L, 4);
  int in_boat = (int)luaL_checkinteger(L, 5);
  int shells = (int)luaL_checkinteger(L, 6);
  int trees = (int)luaL_checkinteger(L, 7);
  int mines = (int)luaL_checkinteger(L, 8);
  int armour = (int)luaL_checkinteger(L, 9);
  int budget = (int)luaL_optinteger(L, 10, 4000);
  int allow_boat = (int)luaL_optinteger(L, 11, 1);
  /* Optional 12/13 (GoalHunter trip race): max_cost (nil = no cap) and
   * enemy_view (truthy = price tiles as an enemy tank sees them). Both
   * absent = the CostToEx search exactly. */
  float max_cost = lua_isnoneornil(L, 12) ? -1.0f : (float)luaL_checknumber(L, 12);
  int enemy_view = lua_toboolean(L, 13);

  /* Capture Lua traceback so the astar log shows who called this.
   * Only when logging is actually enabled — building a traceback string
   * walks the whole Lua stack and allocates, and cost_to is a hot path
   * (bulk candidate eval), so this must be free when the log is off. */
  if (brainPathfinderIsLogEnabled()) {
    lua_getglobal(L, "debug");
    if (lua_istable(L, -1)) {
      lua_getfield(L, -1, "traceback");
      if (lua_isfunction(L, -1)) {
        lua_pushstring(L, "");
        lua_pushinteger(L, 2);
        if (lua_pcall(L, 2, 1, 0) == LUA_OK && lua_isstring(L, -1)) {
          brainPathfinderSetLogCaller(lua_tostring(L, -1));
        }
        lua_pop(L, 1);  /* traceback result or error */
      } else {
        lua_pop(L, 1);  /* non-function */
      }
    }
    lua_pop(L, 1);  /* debug table */
  }

  float cost = (max_cost < 0.0f && !enemy_view)
    ? brainPathfinderCostToEx(pf, sx, sy, dx, dy, in_boat,
                              shells, trees, mines, armour,
                              budget, allow_boat)
    : brainPathfinderCostToView(pf, sx, sy, dx, dy, in_boat,
                                shells, trees, mines, armour,
                                budget, allow_boat, max_cost, enemy_view);
  lua_pushnumber(L, (double)cost);
  return 1;
}

/* cpf_last_search_best() -> x, y, g | nil
 * The last capped cpf_cost_to's closed node nearest its destination (by
 * the search heuristic; ties: the lower cost). nil after an uncapped
 * search. Trace to it with cpf_trace_last_search(x, y). */
static int l_cpf_last_search_best(lua_State *L) {
  CPF_GET(L);
  int x, y;
  float g;
  if (!brainPathfinderLastSearchBest(pf, &x, &y, &g)) {
    lua_pushnil(L);
    return 1;
  }
  lua_pushinteger(L, x);
  lua_pushinteger(L, y);
  lua_pushnumber(L, (double)g);
  return 3;
}

/* cpf_load_enemy_danger(x0, y0, size, vals[, add]) -- vals nil = clear only
 * Loads the enemy-view danger window (row-major size x size from
 * (x0, y0)) used by cpf_cost_to(..., enemy_view = true) and
 * cpf_reach_flood; every square outside the window(s) has 0 enemy-view
 * danger. size is capped at 64. add truthy (BUILDER_TRIP_RACE_REACH): put
 * this window on top of the loaded ones (a union) instead of clearing
 * them first. */
static int l_cpf_load_enemy_danger(lua_State *L) {
  CPF_GET(L);
  int x0 = (int)luaL_checkinteger(L, 1);
  int y0 = (int)luaL_checkinteger(L, 2);
  int size = (int)luaL_checkinteger(L, 3);
  float vals[64 * 64];
  if (size > 64) size = 64;
  if (size <= 0 || !lua_istable(L, 4)) {
    brainPathfinderLoadEnemyDangerWindow(pf, 0, 0, 0, NULL);
    return 0;
  }
  for (int i = 0; i < size * size; i++) {
    lua_rawgeti(L, 4, i + 1);
    vals[i] = (float)lua_tonumber(L, -1);
    lua_pop(L, 1);
  }
  if (lua_toboolean(L, 5))
    brainPathfinderAddEnemyDangerWindow(pf, x0, y0, size, vals);
  else
    brainPathfinderLoadEnemyDangerWindow(pf, x0, y0, size, vals);
  return 0;
}

/* cpf_reach_flood(sx, sy, t_cap, speed[, block[, time_order]]) -> { [y * 256 + x] = tick }, n
 * GoalHunter BUILDER_TRIP_RACE_REACH: every square an enemy tank on
 * square (sx, sy) can drive to by tick t_cap, with its arrival tick
 * (brainPathfinderReachFlood; enemy-view cost from the loaded windows,
 * the armour drain never closes a square). speed: table by terrain type
 * 0..15, wu per tick (C.MAP_SPEED). block: optional array of squares
 * (y * 256 + x) no tank drives onto (live pills); at most 1024 are read.
 * time_order: true or nonzero = order the flood by drive time
 * (C.TRIP_RACE_REACH_TIME_ORDER); missing or false = by cost. */
static int l_cpf_reach_flood(lua_State *L) {
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  float t_cap = (float)luaL_checknumber(L, 3);
  float speed[16];
  int32_t block[1024];
  int n, i, nb = 0;
  luaL_checktype(L, 4, LUA_TTABLE);
  if (lua_istable(L, 5)) {
    int len = (int)lua_objlen(L, 5);
    for (i = 1; i <= len && nb < 1024; i++) {
      lua_rawgeti(L, 5, i);
      if (lua_isnumber(L, -1)) block[nb++] = (int32_t)lua_tointeger(L, -1);
      lua_pop(L, 1);
    }
  }
  for (i = 0; i < 16; i++) {
    lua_rawgeti(L, 4, i);
    speed[i] = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : 0.0f;
    lua_pop(L, 1);
  }
  int time_order = lua_isnumber(L, 6) ? (lua_tointeger(L, 6) != 0) : lua_toboolean(L, 6);
  n = brainPathfinderReachFlood(pf, sx, sy, speed, t_cap, block, nb, time_order);
  lua_createtable(L, 0, n);
  for (i = 0; i < n; i++) {
    lua_pushnumber(L, (double)pf->reach_t[i]);
    lua_rawseti(L, -2, pf->reach_sq[i]);
  }
  lua_pushinteger(L, n);
  return 2;
}

static int l_cpf_cost_to_reset(lua_State *L) {
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  int in_boat = (int)luaL_checkinteger(L, 3);
  int shells = (int)luaL_checkinteger(L, 4);
  int trees = (int)luaL_checkinteger(L, 5);
  int mines = (int)luaL_checkinteger(L, 6);
  int armour = (int)luaL_checkinteger(L, 7);
  brainPathfinderCostToReset(pf, sx, sy, in_boat, shells, trees, mines, armour);
  return 0;
}

static int l_cpf_cost_to_incremental(lua_State *L) {
  CPF_GET(L);
  int dx = (int)luaL_checkinteger(L, 1);
  int dy = (int)luaL_checkinteger(L, 2);
  int budget = (int)luaL_optinteger(L, 3, 16000);
  float cost = brainPathfinderCostToIncremental(pf, dx, dy, budget);
  lua_pushnumber(L, (double)cost);
  return 1;
}

/* cpf_dijkstra_from(sx, sy, in_boat, shells, trees, mines, armour)
 * Runs full Dijkstra from the source. Returns three values:
 *   us       - wall-clock microseconds the search took
 *   expanded - number of nodes expanded
 *   peak_open - peak heap size during the search
 * After it returns, internal g_cost holds min cost to every reachable tile,
 * but no lookup helper is exposed yet — this is a perf-measurement entry. */
static int l_cpf_dijkstra_from(lua_State *L) {
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  int in_boat = (int)luaL_checkinteger(L, 3);
  int shells = (int)luaL_checkinteger(L, 4);
  int trees = (int)luaL_checkinteger(L, 5);
  int mines = (int)luaL_checkinteger(L, 6);
  int armour = (int)luaL_checkinteger(L, 7);
  int expanded = 0, peak_open = 0;
  double us = brainPathfinderDijkstraFrom(pf, sx, sy, in_boat,
                                           shells, trees, mines, armour,
                                           &expanded, &peak_open);
  lua_pushnumber(L, us);
  lua_pushinteger(L, expanded);
  lua_pushinteger(L, peak_open);
  return 3;
}

/* cpf_dijkstra_start(slate, tick, sx, sy, in_boat, shells, trees, mines, armour,
 *                    max_cost, exact, danger_scale, kind[, allow_boat[, heading]])
 * allow_boat defaults to 1 (boat transitions enabled). Pass 0 to restrict
 * the search to land nodes only (no T_BOAT pickup, no water expansion).
 * heading: the tank's Bolo direction 0..255 at the root. Used only while
 * the "start_heading" config key is on; nil or absent = no heading. */
static int l_cpf_dijkstra_start(lua_State *L) {
  CPF_GET(L);
  int slate = (int)luaL_checkinteger(L, 1);
  uint32_t tick = (uint32_t)luaL_checkinteger(L, 2);
  int sx = (int)luaL_checkinteger(L, 3);
  int sy = (int)luaL_checkinteger(L, 4);
  int in_boat = (int)luaL_checkinteger(L, 5);
  int shells = (int)luaL_checkinteger(L, 6);
  int trees = (int)luaL_checkinteger(L, 7);
  int mines = (int)luaL_checkinteger(L, 8);
  int armour = (int)luaL_checkinteger(L, 9);
  float max_cost = (float)luaL_optnumber(L, 10, 0.0);
  int exact;
  if (lua_isnoneornil(L, 11)) {
    exact = 1;
  } else if (lua_isboolean(L, 11)) {
    exact = lua_toboolean(L, 11) ? 1 : 0;
  } else {
    exact = (int)luaL_checkinteger(L, 11) != 0 ? 1 : 0;
  }
  float danger_scale = (float)luaL_optnumber(L, 12, 1.0);
  int kind = (int)luaL_optinteger(L, 13, 0);
  int allow_boat = (int)luaL_optinteger(L, 14, 1);
  brainPathfinderDijkstraStart(pf, slate, tick, sx, sy, in_boat,
                                shells, trees, mines, armour,
                                max_cost, exact, danger_scale, kind, allow_boat);
  if (!lua_isnoneornil(L, 15)) {
    brainPathfinderDijkstraSetSourceHeading(pf, slate,
                                            (int)luaL_checkinteger(L, 15));
  }
  return 0;
}

/* cpf_dijkstra_step(slate, tick, budget) */
static int l_cpf_dijkstra_step(lua_State *L) {
  CPF_GET(L);
  int slate = (int)luaL_checkinteger(L, 1);
  uint32_t tick = (uint32_t)luaL_checkinteger(L, 2);
  int budget = (int)luaL_checkinteger(L, 3);
  int done = brainPathfinderDijkstraStep(pf, slate, tick, budget);
  int expanded = 0, peak_open = 0, d = 0;
  brainPathfinderDijkstraStatus(pf, slate, &expanded, &peak_open, &d);
  lua_pushboolean(L, done);
  lua_pushinteger(L, expanded);
  lua_pushinteger(L, peak_open);
  return 3;
}

/* cpf_dijkstra_cost_at(slate, x, y, boat) */
static int l_cpf_dijkstra_cost_at(lua_State *L) {
  CPF_GET(L);
  int slate = (int)luaL_checkinteger(L, 1);
  int x = (int)luaL_checkinteger(L, 2);
  int y = (int)luaL_checkinteger(L, 3);
  int boat = (int)luaL_optinteger(L, 4, 0);
  float cost = brainPathfinderDijkstraCostAt(pf, slate, x, y, boat);
  lua_pushnumber(L, (double)cost);
  return 1;
}

/* cpf_dijkstra_lookup_by_kind(kind, x, y, boat)
 * Searches all slates of given kind in started_tick descending order,
 * returns first finite cost. Newer searches win even if still running. */
static int l_cpf_dijkstra_lookup_by_kind(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  int x = (int)luaL_checkinteger(L, 2);
  int y = (int)luaL_checkinteger(L, 3);
  int boat = (int)luaL_optinteger(L, 4, 0);
  float cost = brainPathfinderDijkstraLookupByKind(pf, kind, x, y, boat);
  lua_pushnumber(L, (double)cost);
  return 1;
}

/* Pcontrib lookup callback: reads pcontrib[tile_key] from the Lua
 * table at the configured stack index. Numeric value or 0 if absent. */
typedef struct {
  lua_State *L;
  int        table_idx; /* absolute stack index */
} PcontribLuaCtx;

static float pcontrib_lua_lookup(void *user, int tile_key) {
  PcontribLuaCtx *ctx = (PcontribLuaCtx *)user;
  lua_rawgeti(ctx->L, ctx->table_idx, tile_key);
  float v = 0.0f;
  if (lua_isnumber(ctx->L, -1)) v = (float)lua_tonumber(ctx->L, -1);
  lua_pop(ctx->L, 1);
  return v;
}

/* cpf_dijkstra_lookup_subtract_by_kind(kind, x, y, boat, pcontrib_table)
 * Same as lookup_by_kind, but also walks the slate's realized path back
 * to the source and subtracts pcontrib_table[tile_key] * danger_scale *
 * inv_speed[tile] at each non-source tile — the exact "as-if-target-
 * pill-were-dead" cost. pcontrib_table is the per-pill contribution map
 * the brain already produces in M.pill_contrib. Pass nil to skip the
 * subtraction (equivalent to lookup_by_kind). Result is clamped >= 0. */
static int l_cpf_dijkstra_lookup_subtract_by_kind(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  int x = (int)luaL_checkinteger(L, 2);
  int y = (int)luaL_checkinteger(L, 3);
  int boat = (int)luaL_optinteger(L, 4, 0);

  if (lua_isnoneornil(L, 5)) {
    float c = brainPathfinderDijkstraLookupByKind(pf, kind, x, y, boat);
    lua_pushnumber(L, (double)c);
    return 1;
  }

  luaL_checktype(L, 5, LUA_TTABLE);
  PcontribLuaCtx ctx;
  ctx.L = L;
  ctx.table_idx = 5;
  float cost = brainPathfinderDijkstraLookupSubtractByKind(
      pf, kind, x, y, boat, pcontrib_lua_lookup, &ctx);
  lua_pushnumber(L, (double)cost);
  return 1;
}

/* cpf_dijkstra_next_step(kind, sx, sy, dx, dy [, obstacles, penalty, in_boat])
 * → nx, ny or nil
 * obstacles: optional flat array of packed tile keys (y*256+x) to dodge at trace
 * time; penalty: extra cost added to those tiles (default large).
 * in_boat: the tank's LIVE boat state (0/1) for the on-foot deep-sea rule;
 * omit it (or pass nil) when the caller does not know and the slate's own seed
 * state should be used instead. */
#define CPF_MAX_OBSTACLES 64
static int l_cpf_dijkstra_next_step(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  int sx = (int)luaL_checkinteger(L, 2);
  int sy = (int)luaL_checkinteger(L, 3);
  int dx = (int)luaL_checkinteger(L, 4);
  int dy = (int)luaL_checkinteger(L, 5);
  int obstacles[CPF_MAX_OBSTACLES];
  int n_obs = 0;
  float penalty = (float)luaL_optnumber(L, 7, 1.0e6);
  /* -1 = "caller does not know". Both a boolean and a 0/1 number are accepted:
   * lua_toboolean alone would read the NUMBER 0 as true (only false and nil
   * are falsy in Lua), which would silently tell the rule every tank is
   * afloat. */
  int in_boat = -1;
  if (!lua_isnoneornil(L, 8)) {
    in_boat = lua_isboolean(L, 8) ? (lua_toboolean(L, 8) ? 1 : 0)
                                  : ((lua_tointeger(L, 8) != 0) ? 1 : 0);
  }
  if (lua_istable(L, 6)) {
    int len = (int)lua_rawlen(L, 6);
    if (len > CPF_MAX_OBSTACLES) len = CPF_MAX_OBSTACLES;
    for (int i = 1; i <= len; i++) {
      lua_rawgeti(L, 6, i);
      obstacles[n_obs++] = (int)lua_tointeger(L, -1);
      lua_pop(L, 1);
    }
  }
  int nx = -1, ny = -1;
  if (brainPathfinderDijkstraNextStep(pf, kind, sx, sy, dx, dy,
                                      n_obs > 0 ? obstacles : NULL, n_obs, penalty,
                                      in_boat, &nx, &ny)) {
    lua_pushinteger(L, nx);
    lua_pushinteger(L, ny);
    return 2;
  }
  lua_pushnil(L);
  return 1;
}

/* cpf_sea_veto() → seq, from_x, from_y, rej_x, rej_y, pick_x, pick_y
 *
 * Debug read-out for the on-foot deep-sea rule in cpf_dijkstra_next_step
 * (config key "nextstep_foot_sea_rule"). seq counts vetoes since the
 * pathfinder was created, so the caller tells a fresh veto from a stale
 * record by comparing it with the last seq it saw. pick is (-1,-1) when the
 * rule left nothing legal to step to. Observation only. */
static int l_cpf_sea_veto(lua_State *L) {
  CPF_GET(L);
  int fx = -1, fy = -1, rx = -1, ry = -1, px = -1, py = -1;
  uint32_t seq = brainPathfinderGetSeaVeto(pf, &fx, &fy, &rx, &ry, &px, &py);
  lua_pushinteger(L, (lua_Integer)seq);
  lua_pushinteger(L, fx);
  lua_pushinteger(L, fy);
  lua_pushinteger(L, rx);
  lua_pushinteger(L, ry);
  lua_pushinteger(L, px);
  lua_pushinteger(L, py);
  return 7;
}

/* cpf_dijkstra_answer() → slate, started_tick, version, fresh, mode or nil
 *
 * Which slate gave the last cpf_dijkstra_next_step answer (route keep,
 * GoalHunter PF_REROUTE_KEEP_MARGIN). nil when that call gave no step.
 * fresh: true when the most recently started slate of the kind answered.
 * mode: 1 chain step, 2 veer, 3 chain-rank pick off the chain, 4 lowest-g
 * neighbour off the chain. */
static int l_cpf_dijkstra_answer(lua_State *L) {
  CPF_GET(L);
  if (!pf->ns_valid) {
    lua_pushnil(L);
    return 1;
  }
  lua_pushinteger(L, pf->ns_slate);
  lua_pushinteger(L, (lua_Integer)pf->ns_started);
  lua_pushinteger(L, (lua_Integer)pf->ns_version);
  lua_pushboolean(L, pf->ns_fresh);
  lua_pushinteger(L, pf->ns_mode);
  return 5;
}

/* cpf_dijkstra_route_save() → length of the saved route (0 = none)
 * Saves the chain of the last cpf_dijkstra_next_step answer. */
static int l_cpf_dijkstra_route_save(lua_State *L) {
  CPF_GET(L);
  lua_pushinteger(L, brainPathfinderDijkstraRouteSave(pf));
  return 1;
}

/* cpf_dijkstra_route_reprice(x, y) → cost of the saved route from (x,y) to
 * its destination with the current grids (about 1e30 when (x,y) is not on
 * it). */
static int l_cpf_dijkstra_route_reprice(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  lua_pushnumber(L, (double)brainPathfinderDijkstraRouteReprice(pf, x, y));
  return 1;
}

/* cpf_dijkstra_keep_check(tx, ty, ox, oy, dx, dy) → rc, g_new, g_keep
 * rc 0: g_new and g_keep are set. rc 1..5: a reason not to keep the old
 * step (see brainPathfinderDijkstraKeepCheck); g_new and g_keep are 0. */
static int l_cpf_dijkstra_keep_check(lua_State *L) {
  CPF_GET(L);
  int tx = (int)luaL_checkinteger(L, 1);
  int ty = (int)luaL_checkinteger(L, 2);
  int ox = (int)luaL_checkinteger(L, 3);
  int oy = (int)luaL_checkinteger(L, 4);
  int dx = (int)luaL_checkinteger(L, 5);
  int dy = (int)luaL_checkinteger(L, 6);
  float g_new = 0.0f, g_keep = 0.0f;
  int rc = brainPathfinderDijkstraKeepCheck(pf, tx, ty, ox, oy, dx, dy,
                                            &g_new, &g_keep);
  if (rc != 0) { g_new = 0.0f; g_keep = 0.0f; }
  lua_pushinteger(L, rc);
  lua_pushnumber(L, (double)g_new);
  lua_pushnumber(L, (double)g_keep);
  return 3;
}

/* cpf_dijkstra_trace_path(kind, dx, dy) → flat array {x1,y1,x2,y2,...} or nil */
static int l_cpf_dijkstra_trace_path(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  int dx = (int)luaL_checkinteger(L, 2);
  int dy = (int)luaL_checkinteger(L, 3);
  int slate = brainPathfinderDijkstraFindBest(pf, kind);
  if (slate < 0) { lua_pushnil(L); return 1; }
  int path_x[64], path_y[64];
  int n = brainPathfinderDijkstraTracePath(pf, slate, dx, dy, path_x, path_y, 64);
  if (n <= 0) { lua_pushnil(L); return 1; }
  lua_createtable(L, n * 2, 0);
  for (int i = 0; i < n; i++) {
    lua_pushinteger(L, path_x[i]);
    lua_rawseti(L, -2, 2 * i + 1);
    lua_pushinteger(L, path_y[i]);
    lua_rawseti(L, -2, 2 * i + 2);
  }
  return 1;
}

/* cpf_dijkstra_trace_path_by_kind(kind, dx, dy [, max_steps]) → flat array
 * {x1,y1,...} or nil.
 * Multi-slate: walks slates of given kind in recency order, picks the
 * first where (dx,dy) is reachable, traces from THAT slate. Use when
 * the cost was found via lookup_by_kind's older-slate fallback — the
 * single-slate trace_path picks "best" which may be a newer slate that
 * hasn't reached (dx,dy) yet, returning nil.
 * max_steps (optional, default 64, at most 2048): the path is cut to its
 * first max_steps tiles from the source. The focused spike route risk
 * (focus_vote.lua) asks for the whole path to the stand place. */
#define CPF_TRACE_MAX_STEPS 2048
static int l_cpf_dijkstra_trace_path_by_kind(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  int dx   = (int)luaL_checkinteger(L, 2);
  int dy   = (int)luaL_checkinteger(L, 3);
  int max_steps = (int)luaL_optinteger(L, 4, 64);
  if (max_steps < 1) max_steps = 1;
  if (max_steps > CPF_TRACE_MAX_STEPS) max_steps = CPF_TRACE_MAX_STEPS;
  int path_x[CPF_TRACE_MAX_STEPS], path_y[CPF_TRACE_MAX_STEPS];
  int n = brainPathfinderDijkstraTracePathByKind(pf, kind, dx, dy,
                                                  path_x, path_y, max_steps);
  if (n <= 0) { lua_pushnil(L); return 1; }
  lua_createtable(L, n * 2, 0);
  for (int i = 0; i < n; i++) {
    lua_pushinteger(L, path_x[i]);
    lua_rawseti(L, -2, 2 * i + 1);
    lua_pushinteger(L, path_y[i]);
    lua_rawseti(L, -2, 2 * i + 2);
  }
  return 1;
}

/* cpf_dijkstra_pick_reuse_slate(kind)
 * Returns the slate index the brain should reuse next when starting a
 * search of the given kind. Picks an unused slate first, then the
 * oldest slate of matching kind, then the oldest slate overall. */
static int l_cpf_dijkstra_pick_reuse_slate(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  lua_pushinteger(L, brainPathfinderDijkstraPickReuseSlate(pf, kind));
  return 1;
}

/* cpf_dijkstra_find_best(kind) → slate index of freshest slate, or -1. */
static int l_cpf_dijkstra_find_best(lua_State *L) {
  CPF_GET(L);
  int kind = (int)luaL_checkinteger(L, 1);
  lua_pushinteger(L, brainPathfinderDijkstraFindBest(pf, kind));
  return 1;
}

/* cpf_dijkstra_status(slate)
 * Returns: started, done, kind, started_tick, completed_tick,
 *          expanded, peak_open, src_x, src_y, in_boat, danger_scale.
 * started: true iff brainPathfinderDijkstraStart has been called at
 * least once on this slate. (Pre-preheat this was equivalent to
 * "g_cost allocated"; after preheat that allocation happens at brain
 * creation time, so we use started_tick > 0 instead — otherwise Lua
 * code that checks `if not active then start() end` skips the very
 * first start because preheat already allocated g_cost.) */
static int l_cpf_dijkstra_status(lua_State *L) {
  CPF_GET(L);
  int slate = (int)luaL_checkinteger(L, 1);
  const DijkstraSlate *s = brainPathfinderDijkstraGetSlate(pf, slate);
  if (!s) {
    /* Push 11 nils so the caller can rely on the count */
    for (int i = 0; i < 11; i++) lua_pushnil(L);
    return 11;
  }
  lua_pushboolean(L, s->started_tick > 0);
  lua_pushboolean(L, s->done);
  lua_pushinteger(L, s->kind);
  lua_pushinteger(L, s->started_tick);
  lua_pushinteger(L, s->completed_tick);
  lua_pushinteger(L, s->expanded);
  lua_pushinteger(L, s->peak_open);
  lua_pushinteger(L, s->src_x);
  lua_pushinteger(L, s->src_y);
  lua_pushinteger(L, s->in_boat);
  lua_pushnumber(L, s->danger_scale);
  return 11;
}

/* cpf_dijkstra_copy_slate(src, dst) — copy src's cost arrays + metadata to
 * dst so dst can serve as a read-only fallback while src recomputes. */
static int l_cpf_dijkstra_copy_slate(lua_State *L) {
  CPF_GET(L);
  int src = (int)luaL_checkinteger(L, 1);
  int dst = (int)luaL_checkinteger(L, 2);
  brainPathfinderDijkstraCopySlate(pf, src, dst);
  return 0;
}

/* cpf_rebuild_edge_costs()
 * Force a rebuild of the precomputed neighbor edge cost grid. Normally
 * happens lazily on the first Dijkstra start after a map change; this
 * lets the brain trigger it explicitly (e.g. after a base capture or
 * pillbox demolition that changes terrain). */
static int l_cpf_rebuild_edge_costs(lua_State *L) {
  CPF_GET(L);
  brainPathfinderRebuildEdgeCosts(pf);
  return 0;
}

/* cpf_simulate_shot(origin_wx, origin_wy, target_wx, target_wy,
 *                   shooter_type=TANK, sight_len=0)
 *   -> { {mx=..., my=...}, ... }
 * Wrapper over brainPathfinderSimulateShot. It keeps no state of its
 * own, but it does read this sim's shell rules off the pathfinder the
 * bot manager pushes to each think — the same upvalue cpf_predict_stop
 * takes its movement rules from. The angle is derived from
 * origin → target via atan2 + lroundf. For sub-brad precision matching
 * the engine's actual shell flight, use cpf_simulate_shot_angle with
 * BrainInfo.tank_angle (a float). */
static int l_cpf_simulate_shot(lua_State *L) {
  CPF_GET(L);
  WORLD ox = (WORLD)luaL_checkinteger(L, 1);
  WORLD oy = (WORLD)luaL_checkinteger(L, 2);
  WORLD tx = (WORLD)luaL_checkinteger(L, 3);
  WORLD ty = (WORLD)luaL_checkinteger(L, 4);
  int shooter   = (int)luaL_optinteger(L, 5, BRAIN_SHOT_SHOOTER_TANK);
  int sight_len = (int)luaL_optinteger(L, 6, 0);
  /* 7: SHOT_SIM_ENGINE_EXACT, when given (cpathfinder.lua passes it). */
  if (!lua_isnoneornil(L, 7)) brainPathfinderSetShotSimExact(pf, lua_toboolean(L, 7));

  BrainShotTile tiles[64];
  int n = brainPathfinderSimulateShot(pf, ox, oy, tx, ty, shooter, sight_len,
                                      tiles, (int)(sizeof(tiles)/sizeof(tiles[0])));
  lua_createtable(L, n, 0);
  for (int i = 0; i < n; i++) {
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, tiles[i].mx); lua_setfield(L, -2, "mx");
    lua_pushinteger(L, tiles[i].my); lua_setfield(L, -2, "my");
    lua_rawseti(L, -2, i + 1);
  }
  return 1;
}

/* cpf_simulate_shot_angle(origin_wx, origin_wy, angle,
 *                          shooter_type=TANK, sight_len=0)
 *   -> { {mx=..., my=...}, ... }
 * Same as cpf_simulate_shot but takes the firing angle directly
 * (0..255 bradians, FLOAT). Use this with BrainInfo.tank_angle
 * for a bit-exact match to a real shell — the engine's
 * shellsAddItem fires at the float tank.angle, so a brain that
 * predicts using the BYTE-floored direction will be off by up to
 * one brad. */
static int l_cpf_simulate_shot_angle(lua_State *L) {
  CPF_GET(L);
  WORLD ox = (WORLD)luaL_checkinteger(L, 1);
  WORLD oy = (WORLD)luaL_checkinteger(L, 2);
  float angle  = (float)luaL_checknumber(L, 3);
  int shooter  = (int)luaL_optinteger(L, 4, BRAIN_SHOT_SHOOTER_TANK);
  int sight_len= (int)luaL_optinteger(L, 5, 0);
  /* 6: SHOT_SIM_ENGINE_EXACT, when given (cpathfinder.lua passes it). */
  if (!lua_isnoneornil(L, 6)) brainPathfinderSetShotSimExact(pf, lua_toboolean(L, 6));

  BrainShotTile tiles[64];
  int n = brainPathfinderSimulateShotAngle(pf, ox, oy, angle, shooter, sight_len,
                                           tiles, (int)(sizeof(tiles)/sizeof(tiles[0])));
  lua_createtable(L, n, 0);
  for (int i = 0; i < n; i++) {
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, tiles[i].mx); lua_setfield(L, -2, "mx");
    lua_pushinteger(L, tiles[i].my); lua_setfield(L, -2, "my");
    lua_rawseti(L, -2, i + 1);
  }
  return 1;
}

/* cpf_predict_stop(tankx, tanky, angle, speed [, terrain_cap])
 *   -> stop_wx, stop_wy
 * Predicts where the tank comes to rest if it begins braking THIS tick,
 * mirroring the engine's exact decel + residual-move model (tank.c tankAccel
 * + tankMoveUnified) so the brain can decide whether a stop here lands it in
 * firing range of a pill:
 *   - brake = tank_brake_rate per tick; a further tank_decel_rate
 *     applies WHILE speed > terrain_cap (terrain only drags speed down to its
 *     cap, never below). Auto-slowdown is the same rate and does NOT stack
 *     with the brake key, so a brake-to-stop is a flat ramp on uniform
 *     terrain. Both rates take this tank's acceleration modifier, so a
 *     modified bot predicts against the rate it will actually brake at.
 *   - each tick (decel first, then move): residual += floor(speed); when
 *     residual >= tank_min_move advance `residual` wu along
 *     utilGet16Dir(angle) (16-dir quantized) via utilCalcDistance, reset.
 * residualSpeed is assumed 0 at entry (the brain can't observe it → the stop
 * can be up to one sub-move, <6 wu, short of reality). terrain_cap defaults to
 * 255 (no terrain term: uniform terrain at/under cap) and is treated as
 * constant for the short stop — a mid-stop speed-boundary crossing isn't
 * modeled. */
static int l_cpf_predict_stop(lua_State *L) {
  /* Both rates take this tank's acceleration modifier, as tankAccel and the
   * auto-slow do; the bot manager pushed it in before the think. The minimum
   * move is sub-move granularity and stays absolute, as it does in tank.c.
   * The terrain cap arrives as an argument, so no speed modifier is needed
   * here. */
  BrainPathfinder **ppfRates = (BrainPathfinder **)lua_touserdata(L, lua_upvalueindex(1));
  BrainPathfinder *pfRates = (ppfRates && *ppfRates) ? *ppfRates : NULL;
  const int accelPct = tankModPct(pfRates ? pfRates->accel_pct : 0);
  const double BRAKE_RATE   = (pfRates ? pfRates->brake_rate : 0.0f) * accelPct / 100;
  const double TERRAIN_RATE = (pfRates ? pfRates->terrain_decel_rate : 0.0f) * accelPct / 100;
  const int    MIN_MOVE     = pfRates ? (int) pfRates->min_move : 0;

  WORLD x  = (WORLD)luaL_checkinteger(L, 1);
  WORLD y  = (WORLD)luaL_checkinteger(L, 2);
  float angle  = (float)luaL_checknumber(L, 3);
  double speed = luaL_checknumber(L, 4);
  double cap   = luaL_optnumber(L, 5, 255.0);
  /* min_speed (7th arg): stop the sim once speed drops to/below this instead of
   * all the way to 0, dropping the slow sub-MIN_MOVE creep tail that the brain
   * can't really observe anyway. 0 = full ramp to rest (original behaviour). */
  double min_speed = luaL_optnumber(L, 7, 0.0);

  /* Optional per-step trace (6th arg true): returns a 3rd value, an array of
   * {speed, decel, dist, after, resid} sub-tables — one per simulation tick —
   * so the brain can print exactly how the brake ramp + 16-dir residual moves
   * played out. Off by default (existing callers pass 5 args). */
  int want_trace = lua_toboolean(L, 6);
  int trace_idx = 0, n = 0;
  if (want_trace) { lua_newtable(L); trace_idx = lua_gettop(L); }

  BYTE dir = utilGet16Dir((TURNTYPE)angle);
  int residual = 0;
  int guard = 0;
  while (speed > min_speed && guard++ < 4096) {
    double s_before = speed;
    double decel = BRAKE_RATE;
    if (speed > cap) { speed -= TERRAIN_RATE; decel += TERRAIN_RATE; } /* over-cap terrain drag */
    speed -= BRAKE_RATE;                       /* brake key (== auto-slow) */
    if (speed < 0.0) speed = 0.0;
    residual += (int)speed;                    /* (BYTE)speed → floor */
    int moved = 0;
    if (residual >= MIN_MOVE) {
      int dx = 0, dy = 0;
      utilCalcDistance(&dx, &dy, (TURNTYPE)dir, residual);
      x = (WORLD)((int)x + dx);
      y = (WORLD)((int)y + dy);
      moved = residual;
      residual = 0;
    }
    if (want_trace) {
      lua_newtable(L);
      lua_pushnumber(L, s_before);  lua_setfield(L, -2, "speed");  /* speed entering this tick */
      lua_pushnumber(L, decel);     lua_setfield(L, -2, "decel");  /* total decel applied */
      lua_pushinteger(L, moved);    lua_setfield(L, -2, "dist");   /* wu advanced this tick (0 = sub-move held) */
      lua_pushnumber(L, speed);     lua_setfield(L, -2, "after");  /* speed after decel */
      lua_pushinteger(L, residual); lua_setfield(L, -2, "resid");  /* residual carried to next tick */
      lua_pushinteger(L, (lua_Integer)x); lua_setfield(L, -2, "x"); /* tank wu pos after this tick */
      lua_pushinteger(L, (lua_Integer)y); lua_setfield(L, -2, "y");
      lua_rawseti(L, trace_idx, ++n);
    }
  }
  lua_pushinteger(L, (lua_Integer)x);
  lua_pushinteger(L, (lua_Integer)y);
  if (want_trace) { lua_pushvalue(L, trace_idx); return 3; }  /* x, y, trace */
  return 2;
}

/* cpf_simulate_shot_with_tanks(origin_wx, origin_wy, target_wx, target_wy,
 *                              shooter_type, sight_len, tanks_table, owner_player)
 *   -> { {mx=, my=, hit_type=, hit_id=}, ... }
 * tanks_table is an array of {wx=, wy=, player_num=} entries.
 * hit_type: 0=tile, 1=tank hit. hit_id: player number (when hit_type==1). */
static int l_cpf_simulate_shot_with_tanks(lua_State *L) {
  CPF_GET(L);
  WORLD ox = (WORLD)luaL_checkinteger(L, 1);
  WORLD oy = (WORLD)luaL_checkinteger(L, 2);
  WORLD tx = (WORLD)luaL_checkinteger(L, 3);
  WORLD ty = (WORLD)luaL_checkinteger(L, 4);
  int shooter    = (int)luaL_optinteger(L, 5, BRAIN_SHOT_SHOOTER_TANK);
  int sight_len  = (int)luaL_optinteger(L, 6, 0);
  luaL_checktype(L, 7, LUA_TTABLE);
  uint8_t owner  = (uint8_t)luaL_checkinteger(L, 8);
  /* 9: SHOT_SIM_ENGINE_EXACT, when given (cpathfinder.lua passes it). */
  if (!lua_isnoneornil(L, 9)) brainPathfinderSetShotSimExact(pf, lua_toboolean(L, 9));

  /* Read tanks table */
  BrainShotTankPos tanks[MAX_TANKS];
  int num_tanks = 0;
  int tlen = (int)lua_rawlen(L, 7);
  for (int i = 1; i <= tlen && num_tanks < MAX_TANKS; i++) {
    lua_rawgeti(L, 7, i);
    lua_getfield(L, -1, "wx");
    lua_getfield(L, -2, "wy");
    lua_getfield(L, -3, "player_num");
    tanks[num_tanks].wx         = (WORLD)lua_tointeger(L, -3);
    tanks[num_tanks].wy         = (WORLD)lua_tointeger(L, -2);
    tanks[num_tanks].player_num = (uint8_t)lua_tointeger(L, -1);
    lua_pop(L, 4);  /* pop 3 fields + table entry */
    num_tanks++;
  }

  BrainShotTile tiles[64];
  int n = brainPathfinderSimulateShotWithTanks(pf, ox, oy, tx, ty,
            shooter, sight_len, tanks, num_tanks, owner,
            tiles, (int)(sizeof(tiles)/sizeof(tiles[0])));
  lua_createtable(L, n, 0);
  for (int i = 0; i < n; i++) {
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, tiles[i].mx);       lua_setfield(L, -2, "mx");
    lua_pushinteger(L, tiles[i].my);       lua_setfield(L, -2, "my");
    lua_pushinteger(L, tiles[i].hit_type); lua_setfield(L, -2, "hit_type");
    lua_pushinteger(L, tiles[i].hit_id);   lua_setfield(L, -2, "hit_id");
    lua_rawseti(L, -2, i + 1);
  }
  return 1;
}

static int l_cpf_estimate_cost(lua_State *L) {
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  int dx = (int)luaL_checkinteger(L, 3);
  int dy = (int)luaL_checkinteger(L, 4);
  int in_boat = (int)luaL_checkinteger(L, 5);
  float cost = brainPathfinderEstimateCost(pf, sx, sy, dx, dy, in_boat);
  lua_pushnumber(L, (double)cost);
  return 1;
}

static int l_cpf_danger_at(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  float value = brainPathfinderDangerAt(pf, x, y);
  lua_pushnumber(L, (double)value);
  return 1;
}

static int l_cpf_lgm_travel_ticks(lua_State *L) {
  CPF_GET(L);
  WORLD sx = (WORLD)luaL_checkinteger(L, 1);
  WORLD sy = (WORLD)luaL_checkinteger(L, 2);
  WORLD dx = (WORLD)luaL_checkinteger(L, 3);
  WORLD dy = (WORLD)luaL_checkinteger(L, 4);
  BYTE blessX = (BYTE)luaL_checkinteger(L, 5);
  BYTE blessY = (BYTE)luaL_checkinteger(L, 6);
  int maxTicks = (int)luaL_checkinteger(L, 7);
  int stuckTicks = (int)luaL_checkinteger(L, 8);
  int result = brainPathfinderLgmTravelTicks(pf, sx, sy, dx, dy,
                                              blessX, blessY,
                                              maxTicks, stuckTicks);
  lua_pushinteger(L, result);
  return 1;
}

static int l_cpf_lgm_travel_ticks_map(lua_State *L) {
  CPF_GET(L);
  BYTE smx = (BYTE)luaL_checkinteger(L, 1);
  BYTE smy = (BYTE)luaL_checkinteger(L, 2);
  BYTE dmx = (BYTE)luaL_checkinteger(L, 3);
  BYTE dmy = (BYTE)luaL_checkinteger(L, 4);
  BYTE blessX = (BYTE)luaL_checkinteger(L, 5);
  BYTE blessY = (BYTE)luaL_checkinteger(L, 6);
  int maxTicks = (int)luaL_checkinteger(L, 7);
  int stuckTicks = (int)luaL_checkinteger(L, 8);
  int result = brainPathfinderLgmTravelTicksMap(pf, smx, smy, dmx, dmy,
                                                 blessX, blessY,
                                                 maxTicks, stuckTicks);
  lua_pushinteger(L, result);
  return 1;
}

/* cpf_lgm_walk_path(smx, smy, dmx, dmy, blessX, blessY, maxTicks, stuckTicks,
 *                   out) -> n
 *
 * The LGM walk sim again, but handing back WHERE the man is on each of the
 * first `maxTicks` ticks rather than only how long the trip takes. `out` is a
 * caller-owned table the results are written into as a FLAT pair list —
 * out[2i-1] = world x, out[2i] = world y after tick i — and n is how many
 * pairs were written. The caller reuses one table, so a gate that runs every
 * tick allocates nothing.
 *
 * Same walk as cpf_lgm_travel_ticks_map: the positions are the ones behind
 * that call's tick count, not a second, differently-behaved simulation. */
static int l_cpf_lgm_walk_path(lua_State *L) {
  CPF_GET(L);
  BYTE smx = (BYTE)luaL_checkinteger(L, 1);
  BYTE smy = (BYTE)luaL_checkinteger(L, 2);
  BYTE dmx = (BYTE)luaL_checkinteger(L, 3);
  BYTE dmy = (BYTE)luaL_checkinteger(L, 4);
  BYTE blessX = (BYTE)luaL_checkinteger(L, 5);
  BYTE blessY = (BYTE)luaL_checkinteger(L, 6);
  int maxTicks = (int)luaL_checkinteger(L, 7);
  int stuckTicks = (int)luaL_checkinteger(L, 8);
  WORLD px[BRAIN_LGM_WALK_PATH_MAX];
  WORLD py[BRAIN_LGM_WALK_PATH_MAX];
  int n, i;
  luaL_checktype(L, 9, LUA_TTABLE);
  if (maxTicks < 0) maxTicks = 0;
  if (maxTicks > BRAIN_LGM_WALK_PATH_MAX) maxTicks = BRAIN_LGM_WALK_PATH_MAX;
  n = brainPathfinderLgmWalkPathMap(pf, smx, smy, dmx, dmy, blessX, blessY,
                                     maxTicks, stuckTicks, px, py, maxTicks);
  for (i = 0; i < n; i++) {
    lua_pushinteger(L, px[i]); lua_rawseti(L, 9, i * 2 + 1);
    lua_pushinteger(L, py[i]); lua_rawseti(L, 9, i * 2 + 2);
  }
  lua_pushinteger(L, n);
  return 1;
}

/* cpf_lgm_walk_path_wu(sx, sy, dmx, dmy, blessX, blessY, maxTicks,
 *                      stuckTicks, out) -> n
 *
 * cpf_lgm_walk_path with the start in WORLD units (sx, sy) instead of a map
 * square. The engine starts the builder on the tank's own position moved
 * towards his target (lgm.c lgmApplyStartOffset), which can be most of a
 * square away from the centre the map form starts on. Same walk, same flat
 * pair list in `out`. */
static int l_cpf_lgm_walk_path_wu(lua_State *L) {
  CPF_GET(L);
  WORLD sx = (WORLD)luaL_checkinteger(L, 1);
  WORLD sy = (WORLD)luaL_checkinteger(L, 2);
  BYTE dmx = (BYTE)luaL_checkinteger(L, 3);
  BYTE dmy = (BYTE)luaL_checkinteger(L, 4);
  BYTE blessX = (BYTE)luaL_checkinteger(L, 5);
  BYTE blessY = (BYTE)luaL_checkinteger(L, 6);
  int maxTicks = (int)luaL_checkinteger(L, 7);
  int stuckTicks = (int)luaL_checkinteger(L, 8);
  WORLD px[BRAIN_LGM_WALK_PATH_MAX];
  WORLD py[BRAIN_LGM_WALK_PATH_MAX];
  int n, i;
  luaL_checktype(L, 9, LUA_TTABLE);
  if (maxTicks < 0) maxTicks = 0;
  if (maxTicks > BRAIN_LGM_WALK_PATH_MAX) maxTicks = BRAIN_LGM_WALK_PATH_MAX;
  n = brainPathfinderLgmWalkPath(pf, sx, sy, dmx, dmy, blessX, blessY,
                                  maxTicks, stuckTicks, px, py, maxTicks);
  for (i = 0; i < n; i++) {
    lua_pushinteger(L, px[i]); lua_rawseti(L, 9, i * 2 + 1);
    lua_pushinteger(L, py[i]); lua_rawseti(L, 9, i * 2 + 2);
  }
  lua_pushinteger(L, n);
  return 1;
}

/* cpf_lgm_man_speed(mx, my) -> speed
 *
 * The builder's walk speed on square (mx, my) as the LGM walk sim sees it
 * (terrain speed, 0 on a square stamped LGM-impassable). 0 = he cannot walk
 * there. Lets the brain ask the same "can he step there" question the
 * engine's start offset asks. */
static int l_cpf_lgm_man_speed(lua_State *L) {
  CPF_GET(L);
  BYTE mx = (BYTE)luaL_checkinteger(L, 1);
  BYTE my = (BYTE)luaL_checkinteger(L, 2);
  lua_pushinteger(L, brainPathfinderLgmManSpeed(pf, mx, my));
  return 1;
}

/* cpf_set_man_speed(type, speed) -- the man's walk speed on terrain `type`
 * (0..15), or on his blessed tile when `type` is -1, for the LGM walk sim
 * (cpf_lgm_travel_ticks*, cpf_lgm_walk_path). The pathfinder starts on the
 * classic speeds, so a brain that never calls this walks the classic man. */
static int l_cpf_set_man_speed(lua_State *L) {
  CPF_GET(L);
  int type  = (int)luaL_checkinteger(L, 1);
  int speed = (int)luaL_checkinteger(L, 2);
  brainPathfinderSetManSpeed(pf, type, speed);
  return 0;
}

/* cpf_set_lgm_arrive(tolerance) -- the man's arrival box half-size in world
 * units (the lgm_arrive_tolerance rule) for the LGM walk sim. The pathfinder
 * starts on the classic LGM_MAX_GOAL 16. */
static int l_cpf_set_lgm_arrive(lua_State *L) {
  CPF_GET(L);
  brainPathfinderSetLgmArrive(pf, (int)luaL_checkinteger(L, 1));
  return 0;
}

/* Mark every { mx, my } pair in the table at stack index `idx` with `mark`,
 * one of the brainPathfinderSetLgm* setters. Anything but a table is no
 * tiles. */
static void cpfStampLgmTiles(lua_State *L, BrainPathfinder *pf, int idx,
                             void (*mark)(BrainPathfinder *, BYTE, BYTE)) {
  if (lua_istable(L, idx)) {
    int n = (int)lua_rawlen(L, idx);
    int i;
    for (i = 1; i <= n; i++) {
      lua_rawgeti(L, idx, i);        /* push tiles[i] */
      if (lua_istable(L, -1)) {
        BYTE mx, my;
        lua_rawgeti(L, -1, 1); mx = (BYTE)luaL_checkinteger(L, -1); lua_pop(L, 1);
        lua_rawgeti(L, -1, 2); my = (BYTE)luaL_checkinteger(L, -1); lua_pop(L, 1);
        mark(pf, mx, my);
      }
      lua_pop(L, 1);                 /* pop tiles[i] */
    }
  }
}

/* cpf_set_lgm_blocked(tiles [, road_tiles]) — each is an array of { mx, my }
 * pairs (each a 2-element table). Clears the LGM overlay, then marks each
 * tile of `tiles` so the LGM travel sim treats it as a wall, and each tile of
 * `road_tiles` so it walks at road speed whatever the terrain. The bot's
 * brain map is PURE TERRAIN (botUpdateBrainMap stamps no pills/bases), so the
 * sim can't see them — the brain stamps live pills and enemy bases as walls
 * and dead pills as road here each tick to match the engine's mapGetManSpeed
 * (see brain_pathfinder.c lgmGetBrainManSpeed). Walls are stamped first, and
 * a road mark never replaces one. */
static int l_cpf_set_lgm_blocked(lua_State *L) {
  CPF_GET(L);
  brainPathfinderClearLgmBlock(pf);
  cpfStampLgmTiles(L, pf, 1, brainPathfinderSetLgmBlock);
  cpfStampLgmTiles(L, pf, 2, brainPathfinderSetLgmRoad);
  return 0;
}

static int l_cpf_estimate_tank_travel_ticks(lua_State *L) {
  CPF_GET(L);
  int sx = (int)luaL_checkinteger(L, 1);
  int sy = (int)luaL_checkinteger(L, 2);
  int dx = (int)luaL_checkinteger(L, 3);
  int dy = (int)luaL_checkinteger(L, 4);
  int in_boat = (int)luaL_checkinteger(L, 5);
  int maxTicks = (int)luaL_optinteger(L, 6, 4000);
  int stuckTicks = (int)luaL_optinteger(L, 7, 200);
  int result = brainPathfinderEstimateTankTravelTicks(pf, sx, sy, dx, dy,
                                                       in_boat,
                                                       maxTicks, stuckTicks);
  lua_pushinteger(L, result);
  return 1;
}

static int l_cpf_find_front_line(lua_State *L) {
  int i;
  int max_points = 512;
  int out_x[512], out_y[512];
  int count;
  CPF_GET(L);
  count = brainPathfinderFindFrontLine(pf, out_x, out_y, max_points);

  lua_createtable(L, count * 2, 0);
  for (i = 0; i < count; i++) {
    lua_pushinteger(L, out_x[i]);
    lua_rawseti(L, -2, i * 2 + 1);
    lua_pushinteger(L, out_y[i]);
    lua_rawseti(L, -2, i * 2 + 2);
  }
  return 1;
}

/* cpf_dijkstra_shells_at(kind, x, y)
 * Returns shells remaining on arrival at (x,y) from the freshest Dijkstra
 * slate of the given kind, or nil if no slate has a finite cost there.
 * Valid after smart_cost when Dijkstra was the source of the cost. */
static int l_cpf_dijkstra_shells_at(lua_State *L) {
  CPF_GET(L);
  int kind  = (int)luaL_checkinteger(L, 1);
  int x     = (int)luaL_checkinteger(L, 2);
  int y     = (int)luaL_checkinteger(L, 3);
  int best  = brainPathfinderDijkstraFindBest(pf, kind);
  if (best < 0) { lua_pushnil(L); return 1; }
  DijkstraSlate *s = &pf->dij_slates[best];
  if (!s->shells_at) { lua_pushnil(L); return 1; }
  if (x < 0 || x > 255 || y < 0 || y > 255) { lua_pushnil(L); return 1; }
  int node = y * 256 + x;  /* land node (boat=0) */
  float g = s->g_cost ? s->g_cost[node] : 1e30f;
  if (g >= 1e29f) { lua_pushnil(L); return 1; }  /* slate hasn't reached tile */
  lua_pushinteger(L, (lua_Integer)s->shells_at[node]);
  return 1;
}

/* cpf_astar_shells_at(x, y)
 * Returns shells remaining on arrival at (x,y) from the last cost_to call.
 * Valid after smart_cost when A* was used (Dijkstra off or tile not yet reached). */
static int l_cpf_astar_shells_at(lua_State *L) {
  CPF_GET(L);
  int x = (int)luaL_checkinteger(L, 1);
  int y = (int)luaL_checkinteger(L, 2);
  if (x < 0 || x > 255 || y < 0 || y > 255) { lua_pushnil(L); return 1; }
  int node = y * 256 + x;  /* land node */
  lua_pushinteger(L, (lua_Integer)pf->shells_at[node]);
  return 1;
}

/* shell_debug_hits() → array of tables {wx=, wy=, owner=}
 * Returns the ring buffer of recent shell-collision world positions as
 * recorded by shellsUpdate in the C sim. The brain calls this each tick
 * and redraws overlays — because overlay commands are recorded per-frame,
 * replay scrubbing shows the exact set known at that historical tick. */
static int l_shell_debug_hits(lua_State *L) {
  int n = shellsDebugHitLogCount();
  lua_createtable(L, n, 0);
  for (int i = 0; i < n; i++) {
    int wx = 0, wy = 0;
    uint32_t tk = 0;
    uint8_t owner = 0;
    if (!shellsDebugHitLogGet(i, &wx, &wy, &tk, &owner)) continue;
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, wx);    lua_setfield(L, -2, "wx");
    lua_pushinteger(L, wy);    lua_setfield(L, -2, "wy");
    lua_pushinteger(L, owner); lua_setfield(L, -2, "owner");
    lua_rawseti(L, -2, i + 1);
  }
  return 1;
}

static int l_cpf_trace_path(lua_State *L) {
  CPF_GET(L);
  int path_x[64], path_y[64];
  int count = brainPathfinderTracePath(pf, path_x, path_y, 64);
  lua_createtable(L, count * 2, 0);
  for (int i = 0; i < count; i++) {
    lua_pushinteger(L, path_x[i]);
    lua_rawseti(L, -2, 2 * i + 1);
    lua_pushinteger(L, path_y[i]);
    lua_rawseti(L, -2, 2 * i + 2);
  }
  return 1;
}

/* cpf_trace_last_search(dx, dy) -> flat array {x1,y1,x2,y2,...}
 * Trace the most-recent A* search's parent chain to (dx, dy) without
 * the status==1 gate. Use after cost_to() — its end-of-call cleanup
 * zaps status/dest so cpf_trace_path() returns empty, but the
 * closed/parent state is still good enough to reconstruct the path. */
static int l_cpf_trace_last_search(lua_State *L) {
  CPF_GET(L);
  int dx = (int)luaL_checkinteger(L, 1);
  int dy = (int)luaL_checkinteger(L, 2);
  int path_x[64], path_y[64];
  int count = brainPathfinderTraceLastSearchPath(pf, dx, dy, path_x, path_y, 64);
  lua_createtable(L, count * 2, 0);
  for (int i = 0; i < count; i++) {
    lua_pushinteger(L, path_x[i]);
    lua_rawseti(L, -2, 2 * i + 1);
    lua_pushinteger(L, path_y[i]);
    lua_rawseti(L, -2, 2 * i + 2);
  }
  return 1;
}

/* cpf_serialize() -> string
 * Returns binary blob of the full pathfinder state (grids + Dijkstra slates). */
static int l_cpf_serialize(lua_State *L) {
  BrainPathfinder **pfPtr = (BrainPathfinder **)lua_touserdata(L, lua_upvalueindex(1));
  BrainPathfinder *pf = pfPtr ? *pfPtr : NULL;
  if (!pf) { lua_pushnil(L); return 1; }
  size_t blobSize = 0;
  unsigned char *blob = brainPathfinderSerialize(pf, &blobSize);
  if (!blob) { lua_pushnil(L); return 1; }
  lua_pushlstring(L, (const char *)blob, blobSize);
  free(blob);
  return 1;
}

/* cpf_deserialize(string) -> bool
 * Restores pathfinder state from a blob returned by cpf_serialize(). */
static int l_cpf_deserialize(lua_State *L) {
  BrainPathfinder **pfPtr = (BrainPathfinder **)lua_touserdata(L, lua_upvalueindex(1));
  BrainPathfinder *pf = pfPtr ? *pfPtr : NULL;
  if (!pf) { lua_pushboolean(L, 0); return 1; }
  size_t len = 0;
  const char *data = luaL_checklstring(L, 1, &len);
  int ok = brainPathfinderDeserialize(pf, (const unsigned char *)data, len);
  lua_pushboolean(L, ok);
  return 1;
}

void brainCoreRegisterPathfinder(lua_State *L, BrainPathfinder **pfPtr) {
  static const struct { const char *name; lua_CFunction func; } funcs[] = {
    { "cpf_set_terrain_cost",  l_cpf_set_terrain_cost },
    { "cpf_set_boat_cost",     l_cpf_set_boat_cost },
    { "cpf_set_terrain_speed", l_cpf_set_terrain_speed },
    { "cpf_set_config",        l_cpf_set_config },
    { "cpf_clear_danger",      l_cpf_clear_danger },
    { "cpf_stamp_pill",        l_cpf_stamp_pill },
    { "cpf_set_danger",        l_cpf_set_danger },
    { "cpf_load_danger",                    l_cpf_load_danger },
    { "cpf_load_pill_danger_from_threat",   l_cpf_load_pill_danger_from_threat },
    { "cpf_set_overlay",          l_cpf_set_overlay },
    { "cpf_get_overlay",          l_cpf_get_overlay },
    { "cpf_get_danger",           l_cpf_get_danger },
    { "cpf_astar_log_enable",     l_cpf_astar_log_enable },
    { "cpf_astar_log_set_tick",   l_cpf_astar_log_set_tick },
    { "cpf_clear_overlay",        l_cpf_clear_overlay },
    { "cpf_set_danger_offset",    l_cpf_set_danger_offset },
    { "cpf_clear_danger_offset",  l_cpf_clear_danger_offset },
    { "cpf_load_danger_offset",   l_cpf_load_danger_offset },
    { "cpf_clear_influence",   l_cpf_clear_influence },
    { "cpf_stamp_influence",   l_cpf_stamp_influence },
    { "cpf_influence_at",      l_cpf_influence_at },
    { "cpf_on_front_line",     l_cpf_on_front_line },
    { "cpf_near_front",        l_cpf_near_front },
    { "cpf_neg_neighbours",    l_cpf_neg_neighbours },
    { "cpf_clear_neutral_zones",    l_cpf_clear_neutral_zones },
    { "cpf_stamp_neutral_zone",     l_cpf_stamp_neutral_zone },
    { "cpf_rebuild_influence_tail", l_cpf_rebuild_influence_tail },
    { "cpf_merge_influence_tail",   l_cpf_merge_influence_tail },
    { "cpf_influence_tail_at",      l_cpf_influence_tail_at },
    { "cpf_influence_tail_stats",   l_cpf_influence_tail_stats },
    { "cpf_standoff_mirror",        l_cpf_standoff_mirror },
    { "cpf_standoff_clear",         l_cpf_standoff_clear },
    { "cpf_standoff_stamp",         l_cpf_standoff_stamp },
    { "cpf_standoff_rebuild_tail",  l_cpf_standoff_rebuild_tail },
    { "cpf_standoff_merge",         l_cpf_standoff_merge },
    { "cpf_standoff_influence_at",  l_cpf_standoff_influence_at },
    { "cpf_path_to",           l_cpf_path_to },
    { "cpf_cost_to",           l_cpf_cost_to },
    { "cpf_last_search_best",  l_cpf_last_search_best },
    { "cpf_load_enemy_danger", l_cpf_load_enemy_danger },
    { "cpf_reach_flood",       l_cpf_reach_flood },
    { "cpf_cost_to_reset",     l_cpf_cost_to_reset },
    { "cpf_cost_to_incremental", l_cpf_cost_to_incremental },
    { "cpf_dijkstra_from",     l_cpf_dijkstra_from },
    { "cpf_dijkstra_start",         l_cpf_dijkstra_start },
    { "cpf_dijkstra_step",          l_cpf_dijkstra_step },
    { "cpf_dijkstra_cost_at",       l_cpf_dijkstra_cost_at },
    { "cpf_dijkstra_lookup_by_kind", l_cpf_dijkstra_lookup_by_kind },
    { "cpf_dijkstra_lookup_subtract_by_kind", l_cpf_dijkstra_lookup_subtract_by_kind },
    { "cpf_dijkstra_next_step",     l_cpf_dijkstra_next_step },
    { "cpf_dijkstra_answer",        l_cpf_dijkstra_answer },
    { "cpf_dijkstra_route_save",    l_cpf_dijkstra_route_save },
    { "cpf_dijkstra_route_reprice", l_cpf_dijkstra_route_reprice },
    { "cpf_dijkstra_keep_check",    l_cpf_dijkstra_keep_check },
    { "cpf_sea_veto",               l_cpf_sea_veto },
    { "cpf_dijkstra_trace_path",    l_cpf_dijkstra_trace_path },
    { "cpf_dijkstra_trace_path_by_kind", l_cpf_dijkstra_trace_path_by_kind },
    { "cpf_dijkstra_pick_reuse_slate", l_cpf_dijkstra_pick_reuse_slate },
    { "cpf_dijkstra_find_best",     l_cpf_dijkstra_find_best },
    { "cpf_dijkstra_status",        l_cpf_dijkstra_status },
    { "cpf_dijkstra_copy_slate",    l_cpf_dijkstra_copy_slate },
    { "cpf_rebuild_edge_costs", l_cpf_rebuild_edge_costs },
    { "cpf_estimate_cost",     l_cpf_estimate_cost },
    { "cpf_simulate_shot",        l_cpf_simulate_shot },
    { "cpf_simulate_shot_angle",  l_cpf_simulate_shot_angle },
    { "cpf_predict_stop",         l_cpf_predict_stop },
    { "cpf_simulate_shot_with_tanks", l_cpf_simulate_shot_with_tanks },
    { "cpf_danger_at",             l_cpf_danger_at },
    { "cpf_lgm_travel_ticks",      l_cpf_lgm_travel_ticks },
    { "cpf_lgm_travel_ticks_map",  l_cpf_lgm_travel_ticks_map },
    { "cpf_lgm_walk_path",         l_cpf_lgm_walk_path },
    { "cpf_lgm_walk_path_wu",      l_cpf_lgm_walk_path_wu },
    { "cpf_lgm_man_speed",         l_cpf_lgm_man_speed },
    { "cpf_set_lgm_blocked",       l_cpf_set_lgm_blocked },
    { "cpf_set_man_speed",         l_cpf_set_man_speed },
    { "cpf_set_lgm_arrive",        l_cpf_set_lgm_arrive },
    { "cpf_estimate_tank_travel_ticks", l_cpf_estimate_tank_travel_ticks },
    { "cpf_dijkstra_shells_at",    l_cpf_dijkstra_shells_at },
    { "cpf_astar_shells_at",       l_cpf_astar_shells_at },
    { "cpf_trace_path",            l_cpf_trace_path },
    { "cpf_trace_last_search",     l_cpf_trace_last_search },
    { "shell_debug_hits",          l_shell_debug_hits },
    { "cpf_find_front_line",       l_cpf_find_front_line },
    { "cpf_serialize",             l_cpf_serialize },
    { "cpf_deserialize",           l_cpf_deserialize },
    { NULL, NULL }
  };
  int i;
  for (i = 0; funcs[i].name != NULL; i++) {
    lua_pushlightuserdata(L, (void *)pfPtr);
    lua_pushcclosure(L, funcs[i].func, 1);
    lua_setglobal(L, funcs[i].name);
  }
  /* Same pointer-to-pointer in the registry, for C the brains link in
   * alongside this file (brains/<brain>/c). Those modules register their
   * own Lua functions, so they have no cpf_* upvalue to read, and the
   * pathfinder is what the shot and movement rules hang off. Kept in
   * step with the upvalue because it IS the upvalue: one pfPtr, stored
   * twice. */
  lua_pushlightuserdata(L, (void *)pfPtr);
  lua_setfield(L, LUA_REGISTRYINDEX, BRAINCORE_PATHFINDER_REGKEY);
}

BrainPathfinder *brainCoreGetPathfinder(lua_State *L) {
  BrainPathfinder **ppf;
  lua_getfield(L, LUA_REGISTRYINDEX, BRAINCORE_PATHFINDER_REGKEY);
  ppf = (BrainPathfinder **)lua_touserdata(L, -1);
  lua_pop(L, 1);
  return (ppf != NULL) ? *ppf : NULL;
}

BrainPathfinder *brainCoreLgmWalkPathfinder(lua_State *L, int idx) {
  BrainPathfinder **ppf;
  if (lua_tocfunction(L, idx) != l_cpf_lgm_travel_ticks_map) return NULL;
  if (lua_getupvalue(L, idx, 1) == NULL) return NULL;
  ppf = (BrainPathfinder **)lua_touserdata(L, -1);
  lua_pop(L, 1);
  return (ppf != NULL) ? *ppf : NULL;
}

/* ------------------------------------------------------------------ */
/* C World Simulator Lua wrappers (wsim_* globals)                     */
/* ------------------------------------------------------------------ */

#define WSIM_GET(L) \
  BrainWorldSim **pps = (BrainWorldSim **)lua_touserdata(L, lua_upvalueindex(1)); \
  BrainWorldSim *ws = (pps && *pps) ? *pps : NULL; \
  if (!ws) return 0

static int l_wsim_clear(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimClear(ws);
  return 0;
}

static int l_wsim_set_terrain_speed(lua_State *L) {
  WSIM_GET(L);
  int type = (int)luaL_checkinteger(L, 1);
  float speed = (float)luaL_checknumber(L, 2);
  brainWorldSimSetTerrainSpeed(ws, type, speed);
  return 0;
}

/* wsim_set_rules{ shell_damage=, pill_range=, pill_attack_ticks=,
 *   pill_attack_min_ticks=, pill_cooldown_ticks=, pill_hit_damage=,
 *   shoot_interval=, forest_range=, shell_speed=, tank_slide_step=,
 *   tank_bump_decay_shift=, tank_nudge_iterations=, tank_hit_radius=,
 *   lgm_arrive_tolerance= } --
 * push live rule numbers into the forward model. A missing field (or 0)
 * keeps the current value; tank_slide_step and tank_bump_decay_shift take
 * 0 as a value and only a missing field keeps them. */
static int brc_opt_field_int(lua_State *L, int idx, const char *key) {
  int v = 0;
  lua_getfield(L, idx, key);
  if (lua_isnumber(L, -1)) v = (int)lua_tointeger(L, -1);
  lua_pop(L, 1);
  return v;
}

/* The same with `missing` for an absent field, for a rule where 0 is a
 * value. */
static int brc_opt_field_int_or(lua_State *L, int idx, const char *key,
                                int missing) {
  int v = missing;
  lua_getfield(L, idx, key);
  if (lua_isnumber(L, -1)) v = (int)lua_tointeger(L, -1);
  lua_pop(L, 1);
  return v;
}

static int l_wsim_set_rules(lua_State *L) {
  WSIM_GET(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  brainWorldSimSetRules(ws,
                        brc_opt_field_int(L, 1, "shell_damage"),
                        brc_opt_field_int(L, 1, "pill_range"),
                        brc_opt_field_int(L, 1, "pill_attack_ticks"),
                        brc_opt_field_int(L, 1, "pill_attack_min_ticks"),
                        brc_opt_field_int(L, 1, "pill_cooldown_ticks"),
                        brc_opt_field_int(L, 1, "pill_hit_damage"),
                        brc_opt_field_int(L, 1, "shoot_interval"),
                        brc_opt_field_int(L, 1, "forest_range"));
  brainWorldSimSetShellSpeed(ws, brc_opt_field_int(L, 1, "shell_speed"));
  brainWorldSimSetPushRules(ws,
                            brc_opt_field_int_or(L, 1, "tank_slide_step", -1),
                            brc_opt_field_int_or(L, 1, "tank_bump_decay_shift", -1),
                            brc_opt_field_int(L, 1, "tank_nudge_iterations"),
                            brc_opt_field_int(L, 1, "tank_hit_radius"));
  brainWorldSimSetLgmArrive(ws, brc_opt_field_int(L, 1, "lgm_arrive_tolerance"));
  return 0;
}

/* wsim_set_fixes{ drive_while_sliding=bool, hit_full_dist=squares,
 *   hit_far_frac=0..1 } -- the knob fixes of the forward model (see
 * BrainWorldSim). A missing field is the old value (false / 0). */
static int l_wsim_set_fixes(lua_State *L) {
  int drive;
  float full = 0.0f, far_frac = 0.0f;
  WSIM_GET(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_getfield(L, 1, "drive_while_sliding");
  drive = lua_toboolean(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, 1, "hit_full_dist");
  if (lua_isnumber(L, -1)) full = (float)lua_tonumber(L, -1);
  lua_pop(L, 1);
  lua_getfield(L, 1, "hit_far_frac");
  if (lua_isnumber(L, -1)) far_frac = (float)lua_tonumber(L, -1);
  lua_pop(L, 1);
  brainWorldSimSetFixes(ws, drive, full, far_frac);
  /* pill_cooldown_step (WSIM_PILL_COOLDOWN_STEP): missing = old model. */
  lua_getfield(L, 1, "pill_cooldown_step");
  brainWorldSimSetCooldownStep(ws, lua_toboolean(L, -1));
  lua_pop(L, 1);
  /* route_rejoin (WSIM_OWN_PILLS_SOLID): missing = old model. */
  lua_getfield(L, 1, "route_rejoin");
  brainWorldSimSetRouteRejoin(ws, lua_toboolean(L, -1));
  lua_pop(L, 1);
  return 0;
}

/* wsim_add_solid(mx, my) -- a square our drive never enters
 * (WSIM_OWN_PILLS_SOLID: an own or allied live pill). */
static int l_wsim_add_solid(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimAddSolid(ws, (int)luaL_checkinteger(L, 1),
                        (int)luaL_checkinteger(L, 2));
  return 0;
}

static int l_wsim_add_pill(lua_State *L) {
  WSIM_GET(L);
  int mx     = (int)luaL_checkinteger(L, 1);
  int my     = (int)luaL_checkinteger(L, 2);
  int health = (int)luaL_checkinteger(L, 3);
  float anger = (float)luaL_checknumber(L, 4);
  int owner  = (int)luaL_checkinteger(L, 5);
  int pill_id = (int)luaL_checkinteger(L, 6);
  brainWorldSimAddPill(ws, mx, my, health, anger, owner, pill_id);
  /* 8th and 9th args (WSIM_CAPTURE_ENGAGED_PILLS): the hits the pill has
   * taken (halvings) and the ticks since the last one; the interval then
   * comes from the engine's rule. Absent = the old linear map. */
  if (lua_type(L, 8) == LUA_TNUMBER)
    brainWorldSimSetLastPillAngerSteps(ws, (int)lua_tointeger(L, 8),
                                       (int)luaL_optinteger(L, 9, 0));
  /* 7th arg (WSIM_CAPTURE_ENGAGED_PILLS): the pill has already seen our
   * tank. A number = sim ticks since its last shot at us (the first sim
   * shot comes at interval - that); true = due on tick 1. Absent or false
   * = the old rule (a first-sight tick, then a full reload). */
  if (lua_type(L, 7) == LUA_TNUMBER)
    brainWorldSimSetLastPillEngaged(ws, (int)lua_tointeger(L, 7));
  else if (lua_toboolean(L, 7))
    brainWorldSimSetLastPillEngaged(ws, -1);
  return 0;
}

static int l_wsim_add_tank(lua_State *L) {
  WSIM_GET(L);
  int wx      = (int)luaL_checkinteger(L, 1);
  int wy      = (int)luaL_checkinteger(L, 2);
  int dir     = (int)luaL_checkinteger(L, 3);
  int speed   = (int)luaL_checkinteger(L, 4);
  int is_ours = lua_toboolean(L, 5);
  int owner   = (int)luaL_checkinteger(L, 6);
  int armour  = (int)luaL_checkinteger(L, 7);
  brainWorldSimAddTank(ws, wx, wy, dir, speed, is_ours, owner, armour);
  return 0;
}

static int l_wsim_set_path(lua_State *L) {
  WSimPathPoint pts[WSIM_MAX_PATH];
  int i;
  WSIM_GET(L);

  luaL_checktype(L, 1, LUA_TTABLE);
  int total = (int)lua_rawlen(L, 1);  /* flat: x1,y1,x2,y2,... */
  int npts = total / 2;
  if (npts > WSIM_MAX_PATH) npts = WSIM_MAX_PATH;

  for (i = 0; i < npts; i++) {
    lua_rawgeti(L, 1, 2 * i + 1);
    pts[i].mx = (uint8_t)lua_tointeger(L, -1);
    lua_pop(L, 1);
    lua_rawgeti(L, 1, 2 * i + 2);
    pts[i].my = (uint8_t)lua_tointeger(L, -1);
    lua_pop(L, 1);
  }

  brainWorldSimSetPath(ws, pts, npts);
  return 0;
}

static int l_wsim_set_attack_target(lua_State *L) {
  WSIM_GET(L);
  int idx = (int)luaL_checkinteger(L, 1);
  brainWorldSimSetAttackTarget(ws, idx);
  return 0;
}

static int l_wsim_set_lgm(lua_State *L) {
  WSIM_GET(L);
  int dispatch_tick = (int)luaL_checkinteger(L, 1);
  int dest_mx       = (int)luaL_checkinteger(L, 2);
  int dest_my       = (int)luaL_checkinteger(L, 3);
  int speed         = (int)luaL_optinteger(L, 4, 4);
  brainWorldSimSetLGM(ws, dispatch_tick, dest_mx, dest_my, speed);
  return 0;
}

/* wsim_set_dwell(ticks) — keep simulating for `ticks` after the tank
 * reaches the end of its path, standing still on the destination tile.
 * 0 (the default, restored by wsim_clear) = stop on arrival. */
static int l_wsim_set_dwell(lua_State *L) {
  WSIM_GET(L);
  int dwell_ticks = (int)luaL_optinteger(L, 1, 0);
  brainWorldSimSetDwell(ws, dwell_ticks);
  return 0;
}

/* wsim_set_exit_start(n) -- path waypoints 1..n are the incoming path
 * (the arrival is waypoint n), the rest are the exit leg (see
 * BrainWorldSim::exit_start). 0 (the default, restored by wsim_clear) =
 * no exit leg. Call it after wsim_set_path. */
static int l_wsim_set_exit_start(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimSetExitStart(ws, (int)luaL_optinteger(L, 1, 0));
  return 0;
}

/* wsim_set_real_speed(on [, accel_rate, decel_rate, min_move]) -- our tank
 * starts at its BrainInfo speed and speeds up or slows down at the engine's
 * rates (see BrainWorldSim::real_speed). Off (the default, restored by
 * wsim_clear) = the old model. A missing or non-positive rate takes the
 * classic rule. Call it after the snapshot (its wsim_clear turns it off). */
static int l_wsim_set_real_speed(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimSetRealSpeed(ws, lua_toboolean(L, 1),
                            (float)luaL_optnumber(L, 2, 0.0),
                            (float)luaL_optnumber(L, 3, 0.0),
                            (int)luaL_optinteger(L, 4, 0));
  return 0;
}

/* Of the four hold-keys / engine-push bindings below, the brain calls
 * wsim_set_hold_keys only (see brainWorldSimSetHoldKeys); the other
 * three are test-only. */

/* wsim_set_hold_keys(on [, turn, accel, brake_rate]) -- our tank holds
 * fixed keys for the whole run instead of driving its path (see
 * BrainWorldSim::hold_keys). turn: -1 left, 0 none, 1 right; accel: 1
 * accelerate, 0 none, -1 brake. A missing or non-positive rate takes the
 * classic rule. Call it after wsim_set_real_speed and wsim_set_real_turn
 * (it uses their rates). */
static int l_wsim_set_hold_keys(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimSetHoldKeys(ws, lua_toboolean(L, 1),
                           (int)luaL_optinteger(L, 2, 0),
                           (int)luaL_optinteger(L, 3, 0),
                           (float)luaL_optnumber(L, 4, 0.0));
  return 0;
}

/* wsim_set_engine_push(on [, hit_radius, nudge_iter]) -- the engine's
 * push and building nudge on our tank (see BrainWorldSim::engine_push). */
static int l_wsim_set_engine_push(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimSetEnginePush(ws, lua_toboolean(L, 1),
                             (int)luaL_optinteger(L, 2, 0),
                             (int)luaL_optinteger(L, 3, 0));
  return 0;
}

/* wsim_add_push(tick, angle) -- a shell hit on our tank on run tick `tick`
 * from shell angle `angle` (bradians), for hold keys. */
static int l_wsim_add_push(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimAddPush(ws, (int)luaL_checkinteger(L, 1),
                       (float)luaL_checknumber(L, 2));
  return 0;
}

/* wsim_add_hold_solid(mx, my) -- a square the hold-keys building nudge
 * treats as solid (a live pill, a base our tank cannot drive on). */
static int l_wsim_add_hold_solid(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimAddHoldSolid(ws, (int)luaL_checkinteger(L, 1),
                            (int)luaL_checkinteger(L, 2));
  return 0;
}

/* wsim_set_real_turn(on [, pct [, rates]]): pct = the tank's turn
 * modifier (100 = none); rates = a table of 16 turn rates by terrain type
 * (index 0..15), nil = the classic rates. */
static int l_wsim_set_real_turn(lua_State *L) {
  float rates[16];
  int i, have = 0;
  WSIM_GET(L);
  if (lua_istable(L, 3)) {
    for (i = 0; i < 16; i++) {
      lua_rawgeti(L, 3, i);
      rates[i] = (float)luaL_optnumber(L, -1, 0.0);
      lua_pop(L, 1);
    }
    have = 1;
  }
  brainWorldSimSetRealTurn(ws, lua_toboolean(L, 1), have ? rates : NULL,
                           (int)luaL_optinteger(L, 2, 100));
  return 0;
}

/* wsim_set_turn_cap(base, start, floor): the turn speed cap (WU/tick,
 * bradians, WU/tick); base 0 = off. A clear turns it off. */
static int l_wsim_set_turn_cap(lua_State *L) {
  WSIM_GET(L);
  brainWorldSimSetTurnCap(ws, (float)luaL_optnumber(L, 1, 0.0),
                          (float)luaL_optnumber(L, 2, 10.0),
                          (float)luaL_optnumber(L, 3, 0.0));
  return 0;
}

/* wsim_dodge(rules, mods, st) -- C.BUILDER_OUT_DODGE: the one-pass run of
 * each candidate (brainWorldSimDodgePick). rules: info.rules (every
 * BrainRules field; a missing one is an error). mods: info.mods. st:
 *   player, tank_x, tank_y, tank_dir, tank_speed, tank_armour, tank_onboat,
 *   horizon, path = { mx, my, ... }, cap_base, cap_start, cap_floor,
 *   man_x, man_y, phase (0 go, 1 dwell, 2 back), dest_mx, dest_my,
 *   dwell_left, go = { x, y, ... }, bless_x, bless_y, stuck_bless,
 *   plan_fallback, margin_wu,
 *   jitter_down, rewind_max,
 *   shells = { x, y, angle, life, owner, pill, onboat, base_class, id, ... },
 *   pills  = { mx, my, alive, fires, reload, wait, id, ... },
 *   bases  = { mx, my, stop0, stop1, stop2, stop3, tank_ok, man_ok, ... },
 *   tanks  = { x, y, player, ... },
 *   cands  = { plan, turn, accel, ... } (the plan first),
 *   out    = { {}, {}, ... } (one table per candidate, filled in).
 * Returns pick (1-based; nil = none), rule (0 plan, 1 clean, 2 latest,
 * 3 keep),
 * runs, kept, dropped. */
static int brc_dodge_num(lua_State *L, int idx, const char *key, double dflt) {
  double v = dflt;
  lua_getfield(L, idx, key);
  if (lua_isnumber(L, -1)) v = lua_tonumber(L, -1);
  lua_pop(L, 1);
  return (int) v;
}

static double brc_dodge_numf(lua_State *L, int idx, const char *key) {
  double v = 0.0;
  lua_getfield(L, idx, key);
  if (lua_isnumber(L, -1)) v = lua_tonumber(L, -1);
  lua_pop(L, 1);
  return v;
}

/* The array st[key] (a table of numbers): its length, and it left on the
 * stack top (pop it after). 0 and a nil on top when missing. */
static int brc_dodge_arr(lua_State *L, int idx, const char *key) {
  lua_getfield(L, idx, key);
  if (!lua_istable(L, -1)) return 0;
  return (int) lua_objlen(L, -1);
}

static double brc_dodge_at(lua_State *L, int i) {
  double v;
  lua_rawgeti(L, -1, i);
  v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0;
  lua_pop(L, 1);
  return v;
}

static int brc_dodge_rule_missing(lua_State *L, const char *f) {
  return luaL_error(L, "wsim_dodge: rules.%s is missing", f);
}

static int l_wsim_dodge(lua_State *L) {
  BrainRules rules;
  WSimDodgeIn *in;
  WSimDodgeCand cands[WSIM_DODGE_MAX_CANDS];
  WSimDodgeOut outs[WSIM_DODGE_MAX_CANDS];
  int n, i, nc = 0, n_run = 0, rule = 0, kept = 0, dropped = 0, pick;
  WSIM_GET(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checktype(L, 2, LUA_TTABLE);
  luaL_checktype(L, 3, LUA_TTABLE);

  memset(&rules, 0, sizeof(rules));
#define BRC_DODGE_I(f) \
  lua_getfield(L, 1, #f); \
  if (!lua_isnumber(L, -1)) return brc_dodge_rule_missing(L, #f); \
  rules.f = (int32_t) lua_tointeger(L, -1); lua_pop(L, 1);
#define BRC_DODGE_F(f) \
  lua_getfield(L, 1, #f); \
  if (!lua_isnumber(L, -1)) return brc_dodge_rule_missing(L, #f); \
  rules.f = (float) lua_tonumber(L, -1); lua_pop(L, 1);
  BRC_RULES_FIELDS(BRC_DODGE_I, BRC_DODGE_F)
#undef BRC_DODGE_I
#undef BRC_DODGE_F

  in = (WSimDodgeIn *) calloc(1, sizeof(*in));
  if (!in) return 0;
  in->rules = &rules;
  in->mod_speed = brc_dodge_num(L, 2, "speed", 0);
  in->mod_accel = brc_dodge_num(L, 2, "accel", 0);
  in->mod_turn  = brc_dodge_num(L, 2, "turn", 0);
  in->mod_taken = brc_dodge_num(L, 2, "taken", 0);
  in->player      = brc_dodge_num(L, 3, "player", 0);
  in->tank_x      = brc_dodge_num(L, 3, "tank_x", 0);
  in->tank_y      = brc_dodge_num(L, 3, "tank_y", 0);
  in->tank_dir    = brc_dodge_num(L, 3, "tank_dir", 0);
  in->tank_speed  = brc_dodge_num(L, 3, "tank_speed", 0);
  in->tank_armour = brc_dodge_num(L, 3, "tank_armour", 0);
  in->tank_onboat = brc_dodge_num(L, 3, "tank_onboat", 0);
  in->horizon     = brc_dodge_num(L, 3, "horizon", 0);
  in->turn_cap_base  = (float) brc_dodge_numf(L, 3, "cap_base");
  in->turn_cap_start = (float) brc_dodge_numf(L, 3, "cap_start");
  in->turn_cap_floor = (float) brc_dodge_numf(L, 3, "cap_floor");
  in->man_x       = brc_dodge_num(L, 3, "man_x", 0);
  in->man_y       = brc_dodge_num(L, 3, "man_y", 0);
  in->phase       = brc_dodge_num(L, 3, "phase", WSIM_DODGE_BACK);
  in->dest_mx     = (uint8_t) brc_dodge_num(L, 3, "dest_mx", 0);
  in->dest_my     = (uint8_t) brc_dodge_num(L, 3, "dest_my", 0);
  in->dwell_left  = brc_dodge_num(L, 3, "dwell_left", 0);
  in->bless_x     = (uint8_t) brc_dodge_num(L, 3, "bless_x", 0);
  in->bless_y     = (uint8_t) brc_dodge_num(L, 3, "bless_y", 0);
  in->stuck_bless = brc_dodge_num(L, 3, "stuck_bless", 0) != 0;
  in->plan_fallback = brc_dodge_num(L, 3, "plan_fallback", 0) != 0;
  in->margin_wu = brc_dodge_num(L, 3, "margin_wu", 0);
  in->jitter_down = brc_dodge_num(L, 3, "jitter_down", 0);
  in->rewind_max  = brc_dodge_num(L, 3, "rewind_max", 1);

  n = brc_dodge_arr(L, 3, "path") / 2;
  for (i = 0; i < n && i < WSIM_MAX_PATH; i++) {
    in->path[i].mx = (uint8_t) brc_dodge_at(L, 2 * i + 1);
    in->path[i].my = (uint8_t) brc_dodge_at(L, 2 * i + 2);
    in->n_path = i + 1;
  }
  lua_pop(L, 1);
  n = brc_dodge_arr(L, 3, "go") / 2;
  for (i = 0; i < n && i < WSIM_DODGE_MAX_WALK; i++) {
    in->go_x[i] = (int32_t) brc_dodge_at(L, 2 * i + 1);
    in->go_y[i] = (int32_t) brc_dodge_at(L, 2 * i + 2);
    in->go_n = i + 1;
  }
  lua_pop(L, 1);
  n = brc_dodge_arr(L, 3, "shells") / 9;
  for (i = 0; i < n && i < WSIM_DODGE_MAX_SHELLS; i++) {
    WSimDodgeShell *s = &in->shells[i];
    int b = 9 * i;
    s->x = (int32_t) brc_dodge_at(L, b + 1);
    s->y = (int32_t) brc_dodge_at(L, b + 2);
    s->angle = (float) brc_dodge_at(L, b + 3);
    s->life = (int16_t) brc_dodge_at(L, b + 4);
    s->owner = (uint8_t) brc_dodge_at(L, b + 5);
    s->pill = (uint8_t) brc_dodge_at(L, b + 6);
    s->onboat = (uint8_t) brc_dodge_at(L, b + 7);
    s->base_class = (uint8_t) brc_dodge_at(L, b + 8);
    s->id = (int32_t) brc_dodge_at(L, b + 9);
    in->n_shells = i + 1;
  }
  lua_pop(L, 1);
  n = brc_dodge_arr(L, 3, "pills") / 7;
  for (i = 0; i < n && i < WSIM_DODGE_MAX_PILLS; i++) {
    WSimDodgePill *p = &in->pills[i];
    int b = 7 * i;
    p->mx = (uint8_t) brc_dodge_at(L, b + 1);
    p->my = (uint8_t) brc_dodge_at(L, b + 2);
    p->alive = (uint8_t) brc_dodge_at(L, b + 3);
    p->fires = (uint8_t) brc_dodge_at(L, b + 4);
    p->reload = (int16_t) brc_dodge_at(L, b + 5);
    p->wait = (int16_t) brc_dodge_at(L, b + 6);
    p->id = (int32_t) brc_dodge_at(L, b + 7);
    in->n_pills = i + 1;
  }
  lua_pop(L, 1);
  n = brc_dodge_arr(L, 3, "bases") / 8;
  for (i = 0; i < n && i < WSIM_DODGE_MAX_BASES; i++) {
    WSimDodgeBase *b = &in->bases[i];
    int k = 8 * i;
    b->mx = (uint8_t) brc_dodge_at(L, k + 1);
    b->my = (uint8_t) brc_dodge_at(L, k + 2);
    b->stops[0] = (uint8_t) brc_dodge_at(L, k + 3);
    b->stops[1] = (uint8_t) brc_dodge_at(L, k + 4);
    b->stops[2] = (uint8_t) brc_dodge_at(L, k + 5);
    b->stops[3] = (uint8_t) brc_dodge_at(L, k + 6);
    b->tank_ok = (uint8_t) brc_dodge_at(L, k + 7);
    b->man_ok = (uint8_t) brc_dodge_at(L, k + 8);
    in->n_bases = i + 1;
  }
  lua_pop(L, 1);
  n = brc_dodge_arr(L, 3, "tanks") / 3;
  for (i = 0; i < n && i < WSIM_DODGE_MAX_TANKS; i++) {
    in->tanks[i].x = (int32_t) brc_dodge_at(L, 3 * i + 1);
    in->tanks[i].y = (int32_t) brc_dodge_at(L, 3 * i + 2);
    in->tanks[i].player = (uint8_t) brc_dodge_at(L, 3 * i + 3);
    in->n_tanks = i + 1;
  }
  lua_pop(L, 1);
  n = brc_dodge_arr(L, 3, "cands") / 3;
  for (i = 0; i < n && i < WSIM_DODGE_MAX_CANDS; i++) {
    cands[i].plan = (int) brc_dodge_at(L, 3 * i + 1);
    cands[i].turn = (int) brc_dodge_at(L, 3 * i + 2);
    cands[i].accel = (int) brc_dodge_at(L, 3 * i + 3);
    nc = i + 1;
  }
  lua_pop(L, 1);

  memset(outs, 0, sizeof(outs));
  pick = brainWorldSimDodgePick(ws, in, cands, nc, outs, &n_run, &rule, &kept, &dropped);
  free(in);

  lua_getfield(L, 3, "out");
  if (lua_istable(L, -1)) {
    for (i = 0; i < n_run; i++) {
      const WSimDodgeOut *o = &outs[i];
      lua_rawgeti(L, -1, i + 1);
      if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_createtable(L, 0, 13);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, i + 1);
      }
#define BRC_DODGE_OUT(f) lua_pushinteger(L, o->f); lua_setfield(L, -2, #f);
      lua_pushboolean(L, o->dead); lua_setfield(L, -2, "dead");
      BRC_DODGE_OUT(tick) BRC_DODGE_OUT(how) BRC_DODGE_OUT(src)
      BRC_DODGE_OUT(src_id) BRC_DODGE_OUT(fire_tick) BRC_DODGE_OUT(rewind)
      BRC_DODGE_OUT(blast_x) BRC_DODGE_OUT(blast_y) BRC_DODGE_OUT(man_x)
      BRC_DODGE_OUT(man_y) BRC_DODGE_OUT(damage) BRC_DODGE_OUT(hits)
      BRC_DODGE_OUT(ticks)
#undef BRC_DODGE_OUT
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);

  if (pick >= 0) lua_pushinteger(L, pick + 1); else lua_pushnil(L);
  lua_pushinteger(L, rule);
  lua_pushinteger(L, n_run);
  lua_pushinteger(L, kept);
  lua_pushinteger(L, dropped);
  return 5;
}

static int l_wsim_run(lua_State *L) {
  WSimResult r;
  int i;
  WSIM_GET(L);

  int max_ticks = (int)luaL_optinteger(L, 1, 300);
  r = brainWorldSimRun(ws, max_ticks);

  /* Build result table */
  lua_createtable(L, 0, 10);

  lua_pushinteger(L, r.armour_remaining);
  lua_setfield(L, -2, "armour");

  lua_pushinteger(L, r.damage_taken);
  lua_setfield(L, -2, "damage");

  /* Subset of `damage` taken while parked at the destination, so Lua can
   * tell drive damage from dwell damage. 0 when no dwell was requested. */
  lua_pushinteger(L, r.damage_during_dwell);
  lua_setfield(L, -2, "dwell_damage");

  /* Exit leg: its damage (a subset of `damage`) and its ticks. */
  lua_pushinteger(L, r.exit_damage);
  lua_setfield(L, -2, "exit_damage");
  lua_pushinteger(L, r.exit_ticks);
  lua_setfield(L, -2, "exit_ticks");

  lua_pushinteger(L, r.ticks_simulated);
  lua_setfield(L, -2, "ticks");

  lua_pushinteger(L, r.arrival_tick);
  lua_setfield(L, -2, "arrival");

  lua_pushboolean(L, r.killed);
  lua_setfield(L, -2, "killed");

  /* Ran out of ticks rather than reaching a natural end. A truncated run
   * is UNKNOWN, not SAFE — a low `damage` here proves nothing. */
  lua_pushboolean(L, r.truncated);
  lua_setfield(L, -2, "truncated");

  /* LGM fields: only present if LGM was dispatched */
  if (r.lgm_survived > 0) {
    lua_pushboolean(L, r.lgm_survived == 1);
    lua_setfield(L, -2, "lgm_survived");

    if (r.lgm_arrival_tick >= 0) {
      lua_pushinteger(L, r.lgm_arrival_tick);
      lua_setfield(L, -2, "lgm_arrival");
    }
    if (r.lgm_death_tick >= 0) {
      lua_pushinteger(L, r.lgm_death_tick);
      lua_setfield(L, -2, "lgm_death");
    }
  }

  /* Per-pill results array (only pills that were added) */
  lua_createtable(L, ws->num_pills, 0);
  for (i = 0; i < ws->num_pills; i++) {
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, ws->pills[i].pill_id);
    lua_setfield(L, -2, "id");
    lua_pushinteger(L, r.pill_shots[i]);
    lua_setfield(L, -2, "shots");
    lua_pushinteger(L, r.pill_final_health[i]);
    lua_setfield(L, -2, "health");
    lua_pushinteger(L, r.pill_final_speed[i]);
    lua_setfield(L, -2, "speed");
    lua_rawseti(L, -2, i + 1);
  }
  lua_setfield(L, -2, "pills");

  /* Per-hit position log */
  lua_createtable(L, r.num_hits, 0);
  for (i = 0; i < r.num_hits; i++) {
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, r.hits[i].mx);
    lua_setfield(L, -2, "mx");
    lua_pushinteger(L, r.hits[i].my);
    lua_setfield(L, -2, "my");
    lua_pushinteger(L, r.hits[i].armour_after);
    lua_setfield(L, -2, "armour");
    lua_pushinteger(L, r.hits[i].tick);
    lua_setfield(L, -2, "tick");
    lua_pushinteger(L, r.hits[i].pill_idx);
    lua_setfield(L, -2, "pill");
    lua_rawseti(L, -2, i + 1);
  }
  lua_setfield(L, -2, "hits");

  return 1;
}

/* Push our tank's track from the last wsim_run, at most `cap` ticks: see
 * wsim_our_track below. */
static int wsim_push_track(lua_State *L, BrainWorldSim *ws, int cap) {
  int32_t wx[WSIM_TRACK_LONG_MAX], wy[WSIM_TRACK_LONG_MAX];
  int n, i, max_ticks;
  max_ticks = (int)luaL_optinteger(L, 1, cap);
  if (max_ticks > cap) max_ticks = cap;
  n = brainWorldSimOurTrack(ws, max_ticks, wx, wy);
  if (lua_istable(L, 2)) {
    lua_pushvalue(L, 2);
  } else {
    lua_createtable(L, n * 2, 0);
  }
  for (i = 0; i < n; i++) {
    lua_pushinteger(L, wx[i]);
    lua_rawseti(L, -2, 2 * i + 1);
    lua_pushinteger(L, wy[i]);
    lua_rawseti(L, -2, 2 * i + 2);
  }
  lua_pushinteger(L, n);
  lua_insert(L, -2);
  return 2;
}

/* wsim_our_track(max_ticks [, out]) -> n, out -- our tank's track from the
 * last wsim_run: out[2t-1], out[2t] = its world x, y at the end of sim tick
 * t, for t = 1 .. n (n <= max_ticks, n <= WSIM_TRACK_MAX). `out` is reused
 * when given (no table per call); a new one is made when it is not. Entries
 * past 2n are left as they were. C.LGM_SHELL_HULL_TRACK. */
static int l_wsim_our_track(lua_State *L) {
  WSIM_GET(L);
  return wsim_push_track(L, ws, WSIM_TRACK_MAX);
}

/* wsim_our_track_long(max_ticks [, out]) -> n, out -- as wsim_our_track,
 * up to WSIM_TRACK_LONG_MAX ticks: the whole builder trip, for the pill
 * shot prediction (C.BUILDER_HOLD_UNDER_PILL_FIRE) only. */
static int l_wsim_our_track_long(lua_State *L) {
  WSIM_GET(L);
  return wsim_push_track(L, ws, WSIM_TRACK_LONG_MAX);
}

void brainCoreRegisterWorldSim(lua_State *L, BrainWorldSim **wsPtr) {
  static const struct { const char *name; lua_CFunction func; } funcs[] = {
    { "wsim_clear",             l_wsim_clear },
    { "wsim_set_terrain_speed", l_wsim_set_terrain_speed },
    { "wsim_set_rules",         l_wsim_set_rules },
    { "wsim_set_fixes",         l_wsim_set_fixes },
    { "wsim_add_pill",          l_wsim_add_pill },
    { "wsim_add_solid",         l_wsim_add_solid },
    { "wsim_add_tank",          l_wsim_add_tank },
    { "wsim_set_path",          l_wsim_set_path },
    { "wsim_set_attack_target", l_wsim_set_attack_target },
    { "wsim_set_lgm",           l_wsim_set_lgm },
    { "wsim_set_dwell",         l_wsim_set_dwell },
    { "wsim_set_exit_start",    l_wsim_set_exit_start },
    { "wsim_set_real_speed",    l_wsim_set_real_speed },
    { "wsim_set_real_turn",     l_wsim_set_real_turn },
    { "wsim_set_turn_cap",      l_wsim_set_turn_cap },
    { "wsim_set_hold_keys",     l_wsim_set_hold_keys },
    { "wsim_set_engine_push",   l_wsim_set_engine_push },
    { "wsim_add_push",          l_wsim_add_push },
    { "wsim_add_hold_solid",    l_wsim_add_hold_solid },
    { "wsim_dodge",             l_wsim_dodge },
    { "wsim_run",               l_wsim_run },
    { "wsim_our_track",         l_wsim_our_track },
    { "wsim_our_track_long",    l_wsim_our_track_long },
    { NULL, NULL }
  };
  int i;
  for (i = 0; funcs[i].name != NULL; i++) {
    lua_pushlightuserdata(L, (void *)wsPtr);
    lua_pushcclosure(L, funcs[i].func, 1);
    lua_setglobal(L, funcs[i].name);
  }
}

/* ------------------------------------------------------------------ */
/* Overlay drawing Lua wrappers (overlay_* globals)                    */
/* ------------------------------------------------------------------ */

#define OVL_GET(L) \
  OverlayCmdBuffer **ppb = (OverlayCmdBuffer **)lua_touserdata(L, lua_upvalueindex(1)); \
  OverlayCmdBuffer *buf = (ppb && *ppb) ? *ppb : NULL; \
  if (!buf) return 0

/* overlay_clear() */
static int l_overlay_clear(lua_State *L) {
  OVL_GET(L);
  overlayCmdBufferClear(buf);
  return 0;
}

/* overlay_line(x1, y1, x2, y2, r, g, b [, a [, viz_idx]])
 * viz_idx: optional uint8 index into BrainTest's VIZ_TOGGLES array,
 *          set by viz.lua wrappers so the renderer can filter
 *          recorded commands during playback. Defaults to 0xFF
 *          ("no viz_id" — never filtered). */
static int l_overlay_line(lua_State *L) {
  OVL_GET(L);
  float x1 = (float)luaL_checknumber(L, 1);
  float y1 = (float)luaL_checknumber(L, 2);
  float x2 = (float)luaL_checknumber(L, 3);
  float y2 = (float)luaL_checknumber(L, 4);
  int r = luaL_checkinteger(L, 5);
  int g = luaL_checkinteger(L, 6);
  int b = luaL_checkinteger(L, 7);
  int a = luaL_optinteger(L, 8, 255);
  int viz_idx = luaL_optinteger(L, 9, OVERLAY_VIZ_IDX_NONE);
  overlayCmdLine(buf, x1, y1, x2, y2, r, g, b, a);
  overlayCmdSetLastVizIdx(buf, (uint8_t)viz_idx);
  return 0;
}

/* overlay_rect(x1, y1, x2, y2, r, g, b [, a [, filled]]) */
static int l_overlay_rect(lua_State *L) {
  OVL_GET(L);
  float x1 = (float)luaL_checknumber(L, 1);
  float y1 = (float)luaL_checknumber(L, 2);
  float x2 = (float)luaL_checknumber(L, 3);
  float y2 = (float)luaL_checknumber(L, 4);
  int r = luaL_checkinteger(L, 5);
  int g = luaL_checkinteger(L, 6);
  int b = luaL_checkinteger(L, 7);
  int a = luaL_optinteger(L, 8, 255);
  int filled = lua_toboolean(L, 9);
  /* 10th arg (optional, default false): if true and rect is filled,
   * the overlay is drawn at full 1/256-tile precision instead of
   * being floored to the game-pixel grid. Used by overlays that
   * track sub-wu sprites (e.g. the LGM, which renders at sub-wu). */
  int subpixel = lua_toboolean(L, 10);
  /* 11th arg (optional): viz_idx for playback-time filtering. */
  int viz_idx = luaL_optinteger(L, 11, OVERLAY_VIZ_IDX_NONE);
  overlayCmdRect(buf, x1, y1, x2, y2, r, g, b, a, filled);
  if (subpixel && filled && buf && buf->count > 0) {
    buf->cmds[buf->count - 1].type = OVERLAY_CMD_RECT_FILL_SUBPIXEL;
  }
  overlayCmdSetLastVizIdx(buf, (uint8_t)viz_idx);
  return 0;
}

/* overlay_circle(cx, cy, radius, r, g, b [, a [, viz_idx [, subpixel [, filled]]]])
 * subpixel (optional, default false): if true the circle's center
 * uses 1/256-tile precision instead of being floored to the game-pixel
 * grid. Use for markers that pin to a sub-game-pixel position (e.g.
 * shell hit dot) where the standard 1-gp quantization is visible.
 * filled (optional, default false): draw a filled disc instead of an
 * outline ring. Mutually exclusive with subpixel (filled wins). */
static int l_overlay_circle(lua_State *L) {
  OVL_GET(L);
  float cx = (float)luaL_checknumber(L, 1);
  float cy = (float)luaL_checknumber(L, 2);
  float radius = (float)luaL_checknumber(L, 3);
  int r = luaL_checkinteger(L, 4);
  int g = luaL_checkinteger(L, 5);
  int b = luaL_checkinteger(L, 6);
  int a = luaL_optinteger(L, 7, 255);
  int viz_idx  = luaL_optinteger(L, 8, OVERLAY_VIZ_IDX_NONE);
  int subpixel = lua_toboolean(L, 9);
  int filled   = lua_toboolean(L, 10);
  overlayCmdCircle(buf, cx, cy, radius, r, g, b, a);
  if (buf && buf->count > 0) {
    if (filled) {
      buf->cmds[buf->count - 1].type = OVERLAY_CMD_CIRCLE_FILL;
    } else if (subpixel) {
      buf->cmds[buf->count - 1].type = OVERLAY_CMD_CIRCLE_SUBPIXEL;
    }
  }
  overlayCmdSetLastVizIdx(buf, (uint8_t)viz_idx);
  return 0;
}

/* overlay_text(x, y, text [, anchor [, r, g, b [, a]]])
 * anchor: "topleft", "topright", "bottomleft", "bottomright", "center" */
static int l_overlay_text(lua_State *L) {
  OVL_GET(L);
  float x = (float)luaL_checknumber(L, 1);
  float y = (float)luaL_checknumber(L, 2);
  const char *text = luaL_checkstring(L, 3);
  const char *anchorStr = luaL_optstring(L, 4, "topleft");
  int r = luaL_optinteger(L, 5, 255);
  int g = luaL_optinteger(L, 6, 255);
  int b = luaL_optinteger(L, 7, 255);
  int a = luaL_optinteger(L, 8, 255);
  float scale = (float)luaL_optnumber(L, 9, 1.0);
  int viz_idx = luaL_optinteger(L, 10, OVERLAY_VIZ_IDX_NONE);

  uint8_t anchor = OVERLAY_ANCHOR_TOPLEFT;
  if (strcmp(anchorStr, "topright") == 0)         anchor = OVERLAY_ANCHOR_TOPRIGHT;
  else if (strcmp(anchorStr, "bottomleft") == 0)  anchor = OVERLAY_ANCHOR_BOTTOMLEFT;
  else if (strcmp(anchorStr, "bottomright") == 0) anchor = OVERLAY_ANCHOR_BOTTOMRIGHT;
  else if (strcmp(anchorStr, "center") == 0)      anchor = OVERLAY_ANCHOR_CENTER;

  overlayCmdText(buf, x, y, text, anchor, r, g, b, a);
  /* Store scale in the radius field (unused for text) */
  if (buf && buf->count > 0) {
    buf->cmds[buf->count - 1].radius = scale;
  }
  overlayCmdSetLastVizIdx(buf, (uint8_t)viz_idx);
  return 0;
}

/* overlay_hud_text(offset_x, offset_y, text, anchor, r, g, b [, a])
 * anchor: "topleft", "topright", "bottomleft", "bottomright"
 * x/y are pixel offsets from the chosen corner */
static int l_overlay_hud_text(lua_State *L) {
  OVL_GET(L);
  float x = (float)luaL_checknumber(L, 1);
  float y = (float)luaL_checknumber(L, 2);
  const char *text = luaL_checkstring(L, 3);
  const char *anchorStr = luaL_optstring(L, 4, "topleft");
  int r = luaL_optinteger(L, 5, 255);
  int g = luaL_optinteger(L, 6, 255);
  int b = luaL_optinteger(L, 7, 255);
  int a = luaL_optinteger(L, 8, 255);
  int viz_idx = luaL_optinteger(L, 9, OVERLAY_VIZ_IDX_NONE);

  uint8_t anchor = OVERLAY_ANCHOR_TOPLEFT;
  if (strcmp(anchorStr, "topright") == 0)         anchor = OVERLAY_ANCHOR_TOPRIGHT;
  else if (strcmp(anchorStr, "bottomleft") == 0)  anchor = OVERLAY_ANCHOR_BOTTOMLEFT;
  else if (strcmp(anchorStr, "bottomright") == 0) anchor = OVERLAY_ANCHOR_BOTTOMRIGHT;
  else if (strcmp(anchorStr, "center") == 0)      anchor = OVERLAY_ANCHOR_CENTER;

  overlayCmdHudText(buf, x, y, text, anchor, r, g, b, a);
  overlayCmdSetLastVizIdx(buf, (uint8_t)viz_idx);
  return 0;
}

/* overlay_hud_rect(offset_x, offset_y, w, h, anchor, r, g, b [, a [, filled [, viz_idx]]])
 * Same anchor scheme / pixel-offset coords as overlay_hud_text. filled != 0
 * draws a solid fill (background), else a 1px outline (border). */
static int l_overlay_hud_rect(lua_State *L) {
  OVL_GET(L);
  float x = (float)luaL_checknumber(L, 1);
  float y = (float)luaL_checknumber(L, 2);
  float w = (float)luaL_checknumber(L, 3);
  float h = (float)luaL_checknumber(L, 4);
  const char *anchorStr = luaL_optstring(L, 5, "topleft");
  int r = luaL_optinteger(L, 6, 255);
  int g = luaL_optinteger(L, 7, 255);
  int b = luaL_optinteger(L, 8, 255);
  int a = luaL_optinteger(L, 9, 255);
  int filled  = luaL_optinteger(L, 10, 0);
  int viz_idx = luaL_optinteger(L, 11, OVERLAY_VIZ_IDX_NONE);

  uint8_t anchor = OVERLAY_ANCHOR_TOPLEFT;
  if (strcmp(anchorStr, "topright") == 0)         anchor = OVERLAY_ANCHOR_TOPRIGHT;
  else if (strcmp(anchorStr, "bottomleft") == 0)  anchor = OVERLAY_ANCHOR_BOTTOMLEFT;
  else if (strcmp(anchorStr, "bottomright") == 0) anchor = OVERLAY_ANCHOR_BOTTOMRIGHT;
  else if (strcmp(anchorStr, "center") == 0)      anchor = OVERLAY_ANCHOR_CENTER;

  overlayCmdHudRect(buf, x, y, w, h, anchor, r, g, b, a, filled);
  overlayCmdSetLastVizIdx(buf, (uint8_t)viz_idx);
  return 0;
}

/* Registers overlay_* Lua globals (debug-shape drawing) backed by a
 * per-brain OverlayCmdBuffer. luabrainshandler.c calls this after creating
 * the brain instance. Where nothing calls it, the brain's viz.lua wrappers
 * see overlay_* as nil and silently no-op (`if not overlay_text then
 * return end`). */
void brainCoreRegisterOverlay(lua_State *L, OverlayCmdBuffer **bufPtr) {
  static const struct { const char *name; lua_CFunction func; } funcs[] = {
    { "overlay_clear",    l_overlay_clear },
    { "overlay_line",     l_overlay_line },
    { "overlay_rect",     l_overlay_rect },
    { "overlay_circle",   l_overlay_circle },
    { "overlay_text",     l_overlay_text },
    { "overlay_hud_text", l_overlay_hud_text },
    { "overlay_hud_rect", l_overlay_hud_rect },
    { NULL, NULL }
  };
  int i;
  for (i = 0; funcs[i].name != NULL; i++) {
    lua_pushlightuserdata(L, (void *)bufPtr);
    lua_pushcclosure(L, funcs[i].func, 1);
    lua_setglobal(L, funcs[i].name);
  }
}

/* ── viz_detail registry hook ─────────────────────────────────────── */
/*
 * The brain calls overlay_detail / overlay_detail_text each tick to
 * register clickable map primitives with rich text bodies. The host
 * (BrainTest) implements the actual registry; under non-host runtimes
 * (game client, headless server) the callbacks stay NULL and these
 * bindings silently no-op so the brain doesn't have to gate on
 * "am I in BrainTest". */

static BrainVizDetailRegisterFunc g_vizDetailRegisterCb = NULL;
static BrainVizDetailAppendBodyFunc g_vizDetailAppendBodyCb = NULL;
static BrainVizDetailClearFunc g_vizDetailClearCb = NULL;

void brainCoreSetVizDetailRegisterCallback(BrainVizDetailRegisterFunc cb) {
  g_vizDetailRegisterCb = cb;
}
void brainCoreSetVizDetailAppendBodyCallback(BrainVizDetailAppendBodyFunc cb) {
  g_vizDetailAppendBodyCb = cb;
}
void brainCoreSetVizDetailClearCallback(BrainVizDetailClearFunc cb) {
  g_vizDetailClearCb = cb;
}

/* overlay_detail(detail_id, kind, x1, y1, x2, y2, label) */
static int l_overlay_detail(lua_State *L) {
  const char *id    = luaL_checkstring(L, 1);
  const char *kind  = luaL_checkstring(L, 2);
  float       x1    = (float)luaL_checknumber(L, 3);
  float       y1    = (float)luaL_checknumber(L, 4);
  float       x2    = (float)luaL_checknumber(L, 5);
  float       y2    = (float)luaL_checknumber(L, 6);
  const char *label = luaL_optstring(L, 7, "");
  int idx = -1;
  if (g_vizDetailRegisterCb) {
    idx = g_vizDetailRegisterCb(id, kind, x1, y1, x2, y2, label);
  }
  lua_pushinteger(L, idx);
  return 1;
}

/* overlay_detail_text(detail_id, line) */
static int l_overlay_detail_text(lua_State *L) {
  const char *id   = luaL_checkstring(L, 1);
  const char *line = luaL_checkstring(L, 2);
  int idx = -1;
  if (g_vizDetailAppendBodyCb) {
    idx = g_vizDetailAppendBodyCb(id, line);
  }
  lua_pushinteger(L, idx);
  return 1;
}

/* overlay_detail_clear() — wipe the entire registry. Brains call
 * once at the top of think() so each tick rebuilds from scratch. */
static int l_overlay_detail_clear(lua_State *L) {
  (void)L;
  if (g_vizDetailClearCb) g_vizDetailClearCb();
  return 0;
}

void brainCoreRegisterVizDetail(lua_State *L) {
  lua_pushcfunction(L, l_overlay_detail);       lua_setglobal(L, "overlay_detail");
  lua_pushcfunction(L, l_overlay_detail_text);  lua_setglobal(L, "overlay_detail_text");
  lua_pushcfunction(L, l_overlay_detail_clear); lua_setglobal(L, "overlay_detail_clear");
}

/* NOTE: pill_contrib bindings moved to brains/GoalHunter/c/
 * gh_overlay_pillcontrib.c — they were specific to GoalHunter's
 * BrainTest overlay and shouldn't live in the generic brain runtime. */

/* ------------------------------------------------------------------ */
/* Print capture (override Lua's print to also call a callback)        */
/* ------------------------------------------------------------------ */

typedef struct {
    BrainPrintCaptureFunc cb;
    void *ud;
    const uint32_t *tickPtr;
} PrintCaptureCtx;

static int l_captured_print(lua_State *L) {
  PrintCaptureCtx *ctx = (PrintCaptureCtx *)lua_touserdata(L, lua_upvalueindex(1));

  /* Build the output string (same as Lua's default print) */
  int n = lua_gettop(L);
  char buf[4096];
  int pos = 0;
  for (int i = 1; i <= n; i++) {
    if (i > 1 && pos < (int)sizeof(buf) - 1) buf[pos++] = '\t';
    const char *s = luaL_tolstring(L, i, NULL);
    if (s) {
      int slen = (int)strlen(s);
      int room = (int)sizeof(buf) - pos - 1;
      if (slen > room) slen = room;
      memcpy(buf + pos, s, slen);
      pos += slen;
    }
    lua_pop(L, 1); /* pop the tostring result */
  }
  buf[pos] = '\0';

  /* Write to stderr as usual */
  WB_CONSOLE_INFO(WB_LOG_CAT_LUA, "%s", buf);

  /* Call the capture callback */
  if (ctx->cb) {
    uint32_t tick = ctx->tickPtr ? *ctx->tickPtr : 0;
    ctx->cb(tick, buf, ctx->ud);
  }

  return 0;
}

/* Global print capture — applied to all new brain instances */
/* UNUSED ON THIS BRANCH — kept in lockstep with the BrainTest source.
 * Lua print() override that mirrors output to a callback (used by
 * BrainTest's log window to capture per-bot prints with tick context).
 * No caller invokes brainCoreSetGlobalPrintCapture or
 * brainCoreRegisterPrintCapture here, so Lua's print() retains its
 * default stderr behavior. */
BrainPrintCaptureFunc g_printCb = NULL;
void *g_printCbUd = NULL;
const uint32_t *g_printTickPtr = NULL;

void brainCoreSetGlobalPrintCapture(BrainPrintCaptureFunc cb, void *ud,
                                     const uint32_t *tickPtr) {
  g_printCb = cb;
  g_printCbUd = ud;
  g_printTickPtr = tickPtr;
}

void brainCoreRegisterPrintCapture(lua_State *L, BrainPrintCaptureFunc cb,
                                    void *ud, const uint32_t *tickPtr) {
  /* Allocate context as Lua userdata so it lives as long as the Lua state */
  PrintCaptureCtx *ctx = (PrintCaptureCtx *)lua_newuserdata(L, sizeof(PrintCaptureCtx));
  ctx->cb = cb;
  ctx->ud = ud;
  ctx->tickPtr = tickPtr;
  lua_pushcclosure(L, l_captured_print, 1);
  lua_setglobal(L, "print");
}

/* ── braintest_viz_register binding + callback hook ─────────────────
 * Brains call `braintest_viz_register(id, label, short, long, default)`
 * to surface their viz_ids in BrainTest's V dialog. The host
 * (BrainTest) sets a callback that actually populates the registry;
 * other hosts (WinBolo client, headless server) leave the callback
 * NULL and the binding silently returns -1, which the Lua wrapper
 * treats as "not running under BrainTest, fine, do nothing". */
static BrainVizRegisterFunc g_vizRegisterCb = NULL;

void brainCoreSetVizRegisterCallback(BrainVizRegisterFunc cb) {
  g_vizRegisterCb = cb;
}

static int l_braintest_viz_register(lua_State *L) {
  const char *id         = luaL_checkstring(L, 1);
  const char *label      = luaL_optstring(L, 2, id);
  const char *short_desc = luaL_optstring(L, 3, "");
  const char *long_desc  = luaL_optstring(L, 4, "");
  int default_on         = lua_toboolean(L, 5);
  /* When the 5th arg isn't supplied, lua_toboolean returns 0 (off).
   * Treat "missing" as "default to ON" — most viz_ids start visible.
   * Detect via lua_isnoneornil. */
  if (lua_isnoneornil(L, 5)) default_on = 1;
  int idx = -1;
  if (g_vizRegisterCb) {
    idx = g_vizRegisterCb(id, label, short_desc, long_desc, default_on);
  }
  lua_pushinteger(L, idx);
  return 1;
}

void brainCoreRegisterVizRegister(lua_State *L) {
  lua_pushcfunction(L, l_braintest_viz_register);
  lua_setglobal(L, "braintest_viz_register");
}

/* ── braintest_panel_register host hook (parallel of viz register) ── */
static BrainPanelRegisterFunc g_panelRegisterCb = NULL;

void brainCoreSetPanelRegisterCallback(BrainPanelRegisterFunc cb) {
  g_panelRegisterCb = cb;
}

static int l_braintest_panel_register(lua_State *L) {
  /* Signature: braintest_panel_register(name, type, lua_expr [, opts]).
   *   `type`     — optional ("text" if nil); namespaced by host
   *   `lua_expr` — required; Lua chunk that returns the body string
   *   `opts`     — optional table; recognized keys:
   *                  shortcut = "T"   → panel gets its own SDL window
   *                                      toggled by this key. Empty /
   *                                      missing → tab in the P window.
   *
   * Two-arg form (name, lua_expr) still supported for older brains:
   * type defaults to "text", no opts. */
  const char *name = luaL_checkstring(L, 1);
  const char *type = NULL;
  const char *lua_expr = NULL;
  const char *shortcut = NULL;
  int top = lua_gettop(L);
  if (top >= 3) {
    if (!lua_isnoneornil(L, 2)) type = luaL_checkstring(L, 2);
    lua_expr = luaL_checkstring(L, 3);
    if (top >= 4 && lua_istable(L, 4)) {
      lua_getfield(L, 4, "shortcut");
      if (lua_isstring(L, -1)) shortcut = lua_tostring(L, -1);
      lua_pop(L, 1);
    }
  } else {
    lua_expr = luaL_checkstring(L, 2);
  }
  int idx = -1;
  if (g_panelRegisterCb) {
    idx = g_panelRegisterCb(name, type, lua_expr, shortcut);
  }
  lua_pushinteger(L, idx);
  return 1;
}

void brainCoreRegisterPanelRegister(lua_State *L) {
  lua_pushcfunction(L, l_braintest_panel_register);
  lua_setglobal(L, "braintest_panel_register");
}

/* ── braintest_shotsim_poi_register host hook ─────────────────────── */
static BrainShotSimPoiRegisterFunc g_shotSimPoiRegisterCb = NULL;

void brainCoreSetShotSimPoiRegisterCallback(BrainShotSimPoiRegisterFunc cb) {
  g_shotSimPoiRegisterCb = cb;
}

static int l_braintest_shotsim_poi_register(lua_State *L) {
  /* Signature: braintest_shotsim_poi_register(name, lua_expr).
   *   lua_expr — Lua chunk that returns (wx, wy) or nil.
   * Returns the slot index, or -1 if the host isn't listening. */
  const char *name     = luaL_checkstring(L, 1);
  const char *lua_expr = luaL_checkstring(L, 2);
  int idx = -1;
  if (g_shotSimPoiRegisterCb) {
    idx = g_shotSimPoiRegisterCb(name, lua_expr);
  }
  lua_pushinteger(L, idx);
  return 1;
}

void brainCoreRegisterShotSimPoiRegister(lua_State *L) {
  lua_pushcfunction(L, l_braintest_shotsim_poi_register);
  lua_setglobal(L, "braintest_shotsim_poi_register");
}
