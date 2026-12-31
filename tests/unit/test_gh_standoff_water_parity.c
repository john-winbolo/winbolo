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
 * GoalHunter knob STANDOFF_NO_WATER, C next to Lua.
 *
 * The Lua rule is brains/GoalHunter/standoff_terrain.lua
 * water_spot_rejected: a standoff never sits on a boat or deep sea square,
 * and sits on a river square only when the pill health is <=
 * STANDOFF_NO_WATER_PILL_HP. Two C copies:
 *
 *   1. gh_shield scan_c (gh_shield_stamp.c) uses
 *      naShieldStandoffWaterClass. For every terrain code and pill health
 *      (and a pill with no health field), the C class must give the same
 *      reject answer as the Lua helper, and "river kept" exactly where Lua
 *      keeps a river square.
 *   2. gh_attack evaluate_pill_difficulty (gh_attack.c eval_parity) skips
 *      boat squares with arg 10. On a map whose standoff ring is boat
 *      except one grass arc, the C sweep with the knob on must pick the
 *      same spot as attack.lua's Lua sweep, and not a boat square; with the
 *      knob off the C pick must be a boat square (the rule really bites).
 *   3. gh_shield scan_c best pick (naShieldStandoffWaterPick, knob on) next
 *      to attack_shield.lua _pick_best: on the same candidate lists (a land
 *      square and a river / deep sea / boat square, scores around the
 *      river penalty, both orders, pill health none / 1 / 3 / 4 / 8 / 15)
 *      both pick the same candidate. Named cases: river at hp 3 ranks by
 *      score - 150, river at hp 8, deep sea and boat lose to land. With the
 *      knob off the Lua pick is the old one (highest score, water or not);
 *      the C knob-off loop in scan_c is not touched by the knob.
 *   4. Knob SETUP_NO_WATER (setup_water.lua spot_cost, gh_attack.c
 *      setup_leg_river, sweep args 11..13). On 60 seeded maps with river
 *      and boat squares around the pill, the C sweep with the setup leg
 *      args must pick the same spot as the Lua sweep. The rule must change
 *      the pick on some maps (it really bites), and the knob-on pick never
 *      has a boat / deep sea square or more than SETUP_RIVER_ROAD_MAX river
 *      squares on its leg.
 *
 * A real Lua state, the real GoalHunter modules from the source tree and
 * again from opt/, and the real gh_attack module.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#include "global.h"
#include "brain_pathfinder.h"
#include "braincore.h"
#include "gh_attack.h"
#include "gh_shield_stamp.h"
#include "test_harness.h"

#ifndef WB_REPO_ROOT_DIR
#define WB_REPO_ROOT_DIR "."
#endif

/* Terrain codes, as constants.lua has them. */
#define GSW_T_GRASS 7
#define GSW_T_BOAT  9

#define GSW_PMX 128
#define GSW_PMY 128

static BYTE        s_gswMap[256 * 256];
static const BYTE *s_gswMapPtr = s_gswMap;

/* c_water_class(tt, pill_hp, hp_max, t_river, t_boat, t_deepsea) */
static int gsw_c_water_class(lua_State *L) {
    lua_pushinteger(L, naShieldStandoffWaterClass(
        (int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2),
        (int)luaL_checkinteger(L, 3), (int)luaL_checkinteger(L, 4),
        (int)luaL_checkinteger(L, 5), (int)luaL_checkinteger(L, 6)));
    return 1;
}

/* c_water_pick(aims, totals, tts, pill_hp, hp_max, pen, t_river, t_boat,
 * t_deepsea) -> 0-based index (-1 = none), rank */
static int gsw_c_water_pick(lua_State *L) {
    int    aim[32], tt[32];
    double tot[32];
    int n = (int)lua_rawlen(L, 1);
    if (n > 32) n = 32;
    for (int i = 0; i < n; i++) {
        lua_rawgeti(L, 1, i + 1); aim[i] = (int)lua_tointeger(L, -1); lua_pop(L, 1);
        lua_rawgeti(L, 2, i + 1); tot[i] = lua_tonumber(L, -1);       lua_pop(L, 1);
        lua_rawgeti(L, 3, i + 1); tt[i]  = (int)lua_tointeger(L, -1); lua_pop(L, 1);
    }
    double rank = 0.0;
    int ci = naShieldStandoffWaterPick(n, aim, tot, tt,
        (int)luaL_checkinteger(L, 4), (int)luaL_checkinteger(L, 5),
        luaL_checknumber(L, 6), (int)luaL_checkinteger(L, 7),
        (int)luaL_checkinteger(L, 8), (int)luaL_checkinteger(L, 9), &rank);
    lua_pushinteger(L, ci);
    lua_pushnumber(L, rank);
    return 2;
}

/* ── 3. the shield scan best pick, C next to Lua ── */
static const char *s_gswPickLua =
"local C  = require('constants')\n"
"local ST = require('standoff_terrain')\n"
"local SH = require('attack_shield')\n"
"local KNOB0 = C.STANDOFF_NO_WATER\n"
"local n, bad, first = 0, 0, nil\n"
/* Candidate i sits on square (30 + i, 30). list = { {tt, score}, ... }. */
"local function picks(list, hp)\n"
"  local cands, aims, tots, tts = {}, {}, {}, {}\n"
"  for i, e in ipairs(list) do\n"
"    set_tt(30 + i, 30, e[1])\n"
"    cands[i] = { mx = 30 + i, my = 30, score = e[2] }\n"
"    aims[i] = (e[2] > 0) and 1 or 0\n"
"    tots[i] = e[2]\n"
"    tts[i] = e[1]\n"
"  end\n"
"  local pill = { mx = 50, my = 50 }\n"
"  if hp then pill.health = hp end\n"
"  local b = SH._pick_best(cands, pill)\n"
"  local li = -1\n"
"  for i, c in ipairs(cands) do if c == b then li = i - 1 end end\n"
"  local ci = c_water_pick(aims, tots, tts, ST.pill_hp(pill),\n"
"    C.STANDOFF_NO_WATER_PILL_HP or 3, C.STANDOFF_RIVER_LOWHP_PENALTY or 150,\n"
"    C.T_RIVER, C.T_BOAT, C.T_DEEPSEA)\n"
"  return li, ci, b\n"
"end\n"
"C.STANDOFF_NO_WATER = true\n"
"local WATER = { C.T_RIVER, C.T_DEEPSEA, C.T_BOAT, C.T_GRASS }\n"
"local HPS = { false, 1, 3, 4, 8, 15 }\n"
"local SCORES = { 0, 50, 100, 149, 200, 249, 250, 251, 300, 400 }\n"
"for _, wt in ipairs(WATER) do\n"
"  for _, hp in ipairs(HPS) do\n"
"    for _, sc in ipairs(SCORES) do\n"
"      for order = 1, 3 do\n"
"        local list\n"
"        if order == 1 then list = { { C.T_GRASS, 100 }, { wt, sc } }\n"
"        elseif order == 2 then list = { { wt, sc }, { C.T_GRASS, 100 } }\n"
"        else list = { { wt, sc } } end\n"
"        local li, ci = picks(list, hp)\n"
"        n = n + 1\n"
"        if li ~= ci then\n"
"          bad = bad + 1\n"
"          first = first or string.format('tt=%d hp=%s score=%d order=%d LUA %d C %d',\n"
"            wt, tostring(hp), sc, order, li, ci)\n"
"        end\n"
"      end\n"
"    end\n"
"  end\n"
"end\n"
/* Named cases: land 100 first, the water square second with score 300. */
"local named = ''\n"
"local function want(name, tt, hp, sc, expect)\n"
"  local li, ci, b = picks({ { C.T_GRASS, 100 }, { tt, sc } }, hp)\n"
"  if li ~= expect or ci ~= expect then\n"
"    named = named .. string.format('%s: want %d LUA %d C %d; ', name, expect, li, ci)\n"
"  elseif b and b.score ~= sc and expect == 1 then\n"
"    named = named .. name .. ': score not raw; '\n"
"  end\n"
"end\n"
"want('on river hp 3 score 300 (rank 150)', C.T_RIVER, 3, 300, 1)\n"
"want('on river hp 3 score 200 (rank 50)', C.T_RIVER, 3, 200, 0)\n"
"want('on river hp 3 score 250 (tie, land first)', C.T_RIVER, 3, 250, 0)\n"
"want('on river hp 8', C.T_RIVER, 8, 300, 0)\n"
"want('on deep sea', C.T_DEEPSEA, 1, 300, 0)\n"
"want('on boat', C.T_BOAT, 1, 300, 0)\n"
/* Knob off: the Lua pick is the old one, highest score, water or not. */
"C.STANDOFF_NO_WATER = false\n"
"for _, wt in ipairs({ C.T_RIVER, C.T_DEEPSEA, C.T_BOAT }) do\n"
"  local li = picks({ { C.T_GRASS, 100 }, { wt, 300 } }, 15)\n"
"  if li ~= 1 then named = named .. string.format('off tt=%d: want 1 LUA %d; ', wt, li) end\n"
"end\n"
"C.STANDOFF_NO_WATER = KNOB0\n"
"return n, bad, first or '', named\n";

static const char *s_gswLua =
"local C  = require('constants')\n"
"local ST = require('standoff_terrain')\n"
"local A  = require('attack')\n"
"local PMX, PMY = ...\n"
"local KNOB0 = C.STANDOFF_NO_WATER\n"
/* ── 1. the terrain rule, every terrain code and pill health ── */
"C.STANDOFF_NO_WATER = true\n"
"local n, bad, first, kept = 0, 0, nil, 0\n"
"local hps = { false }\n"
"for hp = 0, 16 do hps[#hps + 1] = hp end\n"
"for tt = 0, 15 do\n"
"  set_tt(10, 10, tt)\n"
"  for _, hp in ipairs(hps) do\n"
"    local pill = { mx = 20, my = 20 }\n"
"    if hp then pill.health = hp end\n"
"    local l_rej = ST.water_spot_rejected(10, 10, pill) and true or false\n"
"    local cls = c_water_class(tt, ST.pill_hp(pill), C.STANDOFF_NO_WATER_PILL_HP or 3,\n"
"                              C.T_RIVER, C.T_BOAT, C.T_DEEPSEA)\n"
"    local c_rej = (cls == 1)\n"
"    local l_river = (not l_rej) and tt == C.T_RIVER\n"
"    local c_river = (cls == 2)\n"
"    if c_river then kept = kept + 1 end\n"
"    n = n + 1\n"
"    if l_rej ~= c_rej or l_river ~= c_river then\n"
"      bad = bad + 1\n"
"      first = first or string.format('tt=%d hp=%s LUA rej=%s river=%s C class=%d',\n"
"        tt, tostring(hp), tostring(l_rej), tostring(l_river), cls)\n"
"    end\n"
"  end\n"
"end\n"
"set_tt(10, 10, C.T_GRASS)\n"
/* ── 2. the pill sweep, C next to Lua ── */
"local world = { pills = {}, pill_at = {}, base_at = {} }\n"
"local pill = { id = 1, mx = PMX, my = PMY, owner = 'hostile', health = 15 }\n"
"world.pills[1] = pill\n"
"world.pill_at[PMY * 256 + PMX] = { { id = 1, pill = pill } }\n"
"gh_attack.sync_pill_at(world, PMX, PMY)\n"
"local function c_pick(knob)\n"
"  local s, mx, my, deg = gh_attack.evaluate_pill_difficulty(PMX, PMY, 5, false,\n"
"    PMX + 20, PMY, nil, 0, nil, knob,\n"
/* The knob-off pick is the old one: no setup leg rule either (a boat leg
 * would reject the boat spot this half checks for). */
"    knob and C.SETUP_NO_WATER and (C.SETUP_RIVER_PENALTY or 150) or nil,\n"
"    C.SETUP_RIVER_ROAD_MAX or 3, C.ATTACK_APPROACH_OFFSET or 2.25)\n"
"  return mx, my, deg\n"
"end\n"
"local on_mx, on_my, on_deg = c_pick(true)\n"
"local off_mx, off_my = c_pick(false)\n"
"local GA = gh_attack\n"
"gh_attack = nil\n"
"local ok, l_score, _, l_spot = pcall(A.evaluate_pill_difficulty, pill, world, false, 5, 'midgame', nil,\n"
"  PMX + 20, PMY)\n"
"gh_attack = GA\n"
"local sweep = ''\n"
"if not ok then sweep = 'Lua sweep error: ' .. tostring(l_score)\n"
"elseif not l_spot then sweep = string.format('Lua sweep found no spot (score %s; C on (%d,%d) off (%d,%d))',\n"
"  tostring(l_score), on_mx, on_my, off_mx, off_my)\n"
"elseif l_spot.mx ~= on_mx or l_spot.my ~= on_my or l_spot.deg ~= on_deg then\n"
"  sweep = string.format('C (%d,%d,%d) LUA (%d,%d,%d)', on_mx, on_my, on_deg,\n"
"    l_spot.mx, l_spot.my, l_spot.deg)\n"
"elseif on_mx < 0 or get_tt(on_mx, on_my) == C.T_BOAT then\n"
"  sweep = string.format('knob on: C pick (%d,%d) is no land spot', on_mx, on_my)\n"
"elseif off_mx < 0 or get_tt(off_mx, off_my) ~= C.T_BOAT then\n"
"  sweep = string.format('knob off: C pick (%d,%d) is not a boat square', off_mx, off_my)\n"
"end\n"
"C.STANDOFF_NO_WATER = KNOB0\n"
"return n, bad, first or '', kept, sweep\n";

/* ── 4. the setup leg rule (SETUP_NO_WATER), C sweep next to Lua ── */
static const char *s_gswSetupLua =
"local C  = require('constants')\n"
"local A  = require('attack')\n"
"local PMX, PMY = ...\n"
"if C.SETUP_NO_WATER == nil then return 0, 0, '', 0, 'knob not in this tree' end\n"
"local SW = require('setup_water')\n"
"local KNOB0, SNW0 = C.SETUP_NO_WATER, C.STANDOFF_NO_WATER\n"
"C.STANDOFF_NO_WATER = true\n"
"local world = { pills = {}, pill_at = {}, base_at = {} }\n"
"local pill = { id = 1, mx = PMX, my = PMY, owner = 'hostile', health = 15 }\n"
"world.pills[1] = pill\n"
"world.pill_at[PMY * 256 + PMX] = { { id = 1, pill = pill } }\n"
"local function c_pick(on)\n"
"  local s, mx, my, deg = gh_attack.evaluate_pill_difficulty(PMX, PMY, 5, false,\n"
"    PMX + 20, PMY, nil, 0, nil, true,\n"
"    on and (C.SETUP_RIVER_PENALTY or 150) or nil,\n"
"    C.SETUP_RIVER_ROAD_MAX or 3, C.ATTACK_APPROACH_OFFSET or 2.25)\n"
"  return mx, my, deg, s\n"
"end\n"
"local function l_pick()\n"
"  local GA = gh_attack\n"
"  gh_attack = nil\n"
"  local ok, sc, _, sp = pcall(A.evaluate_pill_difficulty, pill, world, false, 5, 'midgame', nil,\n"
"    PMX + 20, PMY)\n"
"  gh_attack = GA\n"
"  if not ok then error(sc) end\n"
"  if not sp then return -1, -1, -1, sc end\n"
"  return sp.mx, sp.my, sp.deg, sc\n"
"end\n"
"math.randomseed(12149145)\n"
"local n, bad, first, changed, legbad = 0, 0, nil, 0, ''\n"
"for case = 1, 60 do\n"
"  for dy = -13, 13 do for dx = -13, 13 do\n"
"    local d = math.sqrt(dx * dx + dy * dy)\n"
"    local tt = C.T_GRASS\n"
"    if d >= 5 then\n"
"      local r = math.random()\n"
"      if r < 0.30 then tt = C.T_RIVER elseif r < 0.36 then tt = C.T_BOAT\n"
"      elseif r < 0.38 then tt = C.T_DEEPSEA end\n"
"    end\n"
"    set_tt(PMX + dx, PMY + dy, tt)\n"
"  end end\n"
"  gh_attack.sync_pill_at(world, PMX, PMY)\n"
"  C.SETUP_NO_WATER = true\n"
"  local cmx, cmy, cdeg, cs = c_pick(true)\n"
"  local lmx, lmy, ldeg, ls = l_pick()\n"
"  local omx, omy, odeg = c_pick(false)\n"
"  n = n + 1\n"
"  if cmx ~= lmx or cmy ~= lmy or cdeg ~= ldeg then\n"
"    bad = bad + 1\n"
"    first = first or string.format('case %d C (%d,%d,%d %s) LUA (%d,%d,%d %s)', case,\n"
"      cmx, cmy, cdeg, tostring(cs), lmx, lmy, ldeg, tostring(ls))\n"
"  end\n"
"  if odeg ~= cdeg then changed = changed + 1 end\n"
"  if cdeg >= 0 then\n"
"    local r = math.rad(cdeg)\n"
"    local R = C.ATTACK_PILL_STANDOFF\n"
"    local cx, cy = PMX + 0.5 + math.sin(r) * R, PMY + 0.5 - math.cos(r) * R\n"
"    if not SW.spot_cost(cx, cy, math.sin(r), -math.cos(r)) then\n"
"      legbad = legbad .. string.format('case %d deg %d leg not usable; ', case, cdeg)\n"
"    end\n"
"  end\n"
"end\n"
"for dy = -13, 13 do for dx = -13, 13 do set_tt(PMX + dx, PMY + dy, C.T_GRASS) end end\n"
"C.SETUP_NO_WATER, C.STANDOFF_NO_WATER = KNOB0, SNW0\n"
"return n, bad, first or '', changed, legbad\n";

static int gsw_set_tt(lua_State *L) {
    int mx = (int)luaL_checkinteger(L, 1), my = (int)luaL_checkinteger(L, 2);
    s_gswMap[my * 256 + mx] = (BYTE)luaL_checkinteger(L, 3);
    return 0;
}

static int gsw_get_tt(lua_State *L) {
    int mx = (int)luaL_checkinteger(L, 1), my = (int)luaL_checkinteger(L, 2);
    lua_pushinteger(L, s_gswMap[my * 256 + mx] & 0x0F);
    return 1;
}

static int gsw_run(const char *brainDir) {
    /* Grass map; every square 6..9 tiles from the pill centre is a boat
     * square, except an arc from 100 to 140 degrees (clockwise from north,
     * as the sweep measures) that stays grass. */
    memset(s_gswMap, GSW_T_GRASS, sizeof(s_gswMap));
    for (int dy = -10; dy <= 10; dy++) {
        for (int dx = -10; dx <= 10; dx++) {
            /* Square centre to pill centre is (dx, dy) tiles. */
            double d = sqrt((double)(dx * dx + dy * dy));
            if (d < 6.0 || d > 9.0) continue;
            double deg = atan2((double)dx, (double)-dy) * 180.0 / 3.14159265358979323846;
            if (deg < 0) deg += 360.0;
            if (deg >= 100.0 && deg <= 140.0) continue;
            s_gswMap[(GSW_PMY + dy) * 256 + (GSW_PMX + dx)] = GSW_T_BOAT;
        }
    }

    BrainPathfinder *pf = brainPathfinderCreate();
    UT_ASSERT(pf != NULL);
    brainPathfinderSetMap(pf, s_gswMap);

    lua_State *L = luaL_newstate();
    UT_ASSERT(L != NULL);
    *(void **)lua_getextraspace(L) = NULL;
    luaL_openlibs(L);
    brainCoreRegisterConstants(L);
    lua_pushboolean(L, 0); lua_setglobal(L, "BRAIN_DEBUG_MODE");
    lua_pushboolean(L, 0); lua_setglobal(L, "_PRINT2_ENABLED");
    lua_pushstring(L, brainDir); lua_setglobal(L, "BRAIN_DIR");
    brainCoreRegisterGetTerrain(L, &s_gswMapPtr);
    brainCoreRegisterPathfinder(L, &pf);
    naAttackRegister(L);
    lua_register(L, "c_water_class", gsw_c_water_class);
    lua_register(L, "c_water_pick", gsw_c_water_pick);
    lua_register(L, "set_tt", gsw_set_tt);
    lua_register(L, "get_tt", gsw_get_tt);

    lua_getglobal(L, "package");
    lua_pushfstring(L, "%s/?.lua;%s/?/init.lua", brainDir, brainDir);
    lua_setfield(L, -2, "path");
    lua_pop(L, 1);

    /* The same two-argument math.atan init.lua installs on LuaJIT. */
    (void)luaL_dostring(L,
        "if math.atan2 then local a1, a2 = math.atan, math.atan2\n"
        "  math.atan = function(y, x) if x == nil then return a1(y) end return a2(y, x) end\n"
        "end");

    int rc = 0;
    if (luaL_loadbuffer(L, s_gswLua, strlen(s_gswLua), "=gh_standoff_water_parity") != 0) {
        fprintf(stderr, "FAIL load: %s\n", lua_tostring(L, -1));
        rc = 1;
    } else {
        lua_pushinteger(L, GSW_PMX);
        lua_pushinteger(L, GSW_PMY);
        if (lua_pcall(L, 2, 5, 0) != 0) {
            fprintf(stderr, "FAIL run (%s): %s\n", brainDir, lua_tostring(L, -1));
            rc = 1;
        } else {
            int n           = (int)lua_tointeger(L, -5);
            int bad         = (int)lua_tointeger(L, -4);
            const char *f   = lua_tostring(L, -3);
            int kept        = (int)lua_tointeger(L, -2);
            const char *swp = lua_tostring(L, -1);
            printf("gh_standoff_water_parity (%s): %d rule checks, %d mismatches, "
                   "%d river keeps; sweep %s\n",
                   brainDir, n, bad, kept, (swp && swp[0]) ? swp : "same land spot");
            if (bad > 0) {
                fprintf(stderr, "FAIL first mismatch: %s\n", f ? f : "");
                rc = 1;
            }
            if (n == 0 || kept == 0) {
                fprintf(stderr, "FAIL no river square kept: the case does not "
                                "test the pill health exception\n");
                rc = 1;
            }
            if (swp && swp[0]) {
                fprintf(stderr, "FAIL sweep: %s\n", swp);
                rc = 1;
            }
        }
    }
    lua_settop(L, 0);
    if (luaL_loadbuffer(L, s_gswPickLua, strlen(s_gswPickLua), "=gh_standoff_water_pick") != 0) {
        fprintf(stderr, "FAIL load pick: %s\n", lua_tostring(L, -1));
        rc = 1;
    } else if (lua_pcall(L, 0, 4, 0) != 0) {
        fprintf(stderr, "FAIL run pick (%s): %s\n", brainDir, lua_tostring(L, -1));
        rc = 1;
    } else {
        int n           = (int)lua_tointeger(L, -4);
        int bad         = (int)lua_tointeger(L, -3);
        const char *f   = lua_tostring(L, -2);
        const char *nm  = lua_tostring(L, -1);
        printf("gh_standoff_water_parity (%s): %d shield pick checks, %d mismatches; "
               "named %s\n", brainDir, n, bad, (nm && nm[0]) ? nm : "all ok");
        if (n == 0 || bad > 0) {
            fprintf(stderr, "FAIL shield pick first mismatch: %s\n", f ? f : "");
            rc = 1;
        }
        if (nm && nm[0]) {
            fprintf(stderr, "FAIL shield pick named: %s\n", nm);
            rc = 1;
        }
    }
    lua_settop(L, 0);
    if (luaL_loadbuffer(L, s_gswSetupLua, strlen(s_gswSetupLua), "=gh_setup_water_parity") != 0) {
        fprintf(stderr, "FAIL load setup: %s\n", lua_tostring(L, -1));
        rc = 1;
    } else {
        lua_pushinteger(L, GSW_PMX);
        lua_pushinteger(L, GSW_PMY);
        if (lua_pcall(L, 2, 5, 0) != 0) {
            fprintf(stderr, "FAIL run setup (%s): %s\n", brainDir, lua_tostring(L, -1));
            rc = 1;
        } else {
            int n           = (int)lua_tointeger(L, -5);
            int bad         = (int)lua_tointeger(L, -4);
            const char *f   = lua_tostring(L, -3);
            int changed     = (int)lua_tointeger(L, -2);
            const char *lb  = lua_tostring(L, -1);
            printf("gh_standoff_water_parity (%s): %d setup leg maps, %d mismatches, "
                   "%d picks changed by the rule; %s\n", brainDir, n, bad, changed,
                   (lb && lb[0]) ? lb : "every pick has a usable leg");
            if (n > 0) {
                if (bad > 0) {
                    fprintf(stderr, "FAIL setup leg first mismatch: %s\n", f ? f : "");
                    rc = 1;
                }
                if (changed == 0) {
                    fprintf(stderr, "FAIL setup leg: the rule changed no pick\n");
                    rc = 1;
                }
                if (lb && lb[0]) {
                    fprintf(stderr, "FAIL setup leg: %s\n", lb);
                    rc = 1;
                }
            }
        }
    }
    lua_close(L);
    brainPathfinderDestroy(pf);
    return rc;
}

int run_gh_standoff_water_parity(void) {
    int rc = 0;

    /* Truth table of the C helper alone (terrain codes as constants.lua). */
    UT_ASSERT(naShieldStandoffWaterClass(9, 1, 3, 1, 9, 10) == NA_SHIELD_WATER_REJECT);
    UT_ASSERT(naShieldStandoffWaterClass(10, 1, 3, 1, 9, 10) == NA_SHIELD_WATER_REJECT);
    UT_ASSERT(naShieldStandoffWaterClass(1, 4, 3, 1, 9, 10) == NA_SHIELD_WATER_REJECT);
    UT_ASSERT(naShieldStandoffWaterClass(1, 3, 3, 1, 9, 10) == NA_SHIELD_WATER_RIVER);
    UT_ASSERT(naShieldStandoffWaterClass(1, 0, 3, 1, 9, 10) == NA_SHIELD_WATER_RIVER);
    UT_ASSERT(naShieldStandoffWaterClass(7, 15, 3, 1, 9, 10) == NA_SHIELD_WATER_LAND);

    /* The knob-on best pick alone: land 100 then river 300 at hp 3 (rank
     * 150) -> river; river 250 (rank 100, a tie) -> land (first); boat 300
     * -> land; nothing kept -> -1. */
    {
        int    aim[2] = { 1, 1 };
        double tot[2] = { 100.0, 300.0 };
        int    tt[2]  = { 7, 1 };
        double rank   = 0.0;
        UT_ASSERT(naShieldStandoffWaterPick(2, aim, tot, tt, 3, 3, 150.0, 1, 9, 10, &rank) == 1);
        UT_ASSERT(rank == 150.0);
        tot[1] = 250.0;
        UT_ASSERT(naShieldStandoffWaterPick(2, aim, tot, tt, 3, 3, 150.0, 1, 9, 10, NULL) == 0);
        tt[1] = 9; tot[1] = 300.0;
        UT_ASSERT(naShieldStandoffWaterPick(2, aim, tot, tt, 3, 3, 150.0, 1, 9, 10, NULL) == 0);
        tt[0] = 10;
        UT_ASSERT(naShieldStandoffWaterPick(2, aim, tot, tt, 3, 3, 150.0, 1, 9, 10, NULL) == -1);
    }

    rc |= gsw_run(WB_REPO_ROOT_DIR "/brains/GoalHunter");
    rc |= gsw_run(WB_REPO_ROOT_DIR "/brains/GoalHunter/opt");
    return rc;
}
