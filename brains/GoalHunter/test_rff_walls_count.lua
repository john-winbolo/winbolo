-- =========================================================================
-- test_rff_walls_count.lua -- standalone unit test (2026-12-11) for the
-- REFUEL_FIRE_SHIELD_WAIT wall count (refuel_fire_fallback.lua
-- M.shield_verdict).
--
-- On the base shield V2 path base_shield_pick returns only the NEW walls to
-- build; the standing wall squares of the plan are in park.wsq. The log
-- counted only the new ones and printed walls=0 with a wall standing (seen
-- live in ex8_fire_wait_on). Checks:
--   1. one standing wall, no new wall: walls=1 new=0 standing=1 need=0,
--      why=shield (no wood needed to keep a standing wall);
--   2. one new wall that is also in wsq, plus one standing: walls=2 new=1
--      standing=1, need = BASE_SHIELD_BUILD_COST;
--   3. no_wood still fires on the new walls only: one new wall, 0 trees,
--      no forest -> abort why=no_wood;
--   4. old side-square plan (no list, no park): walls=1 new=1 standing=0.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_rff_walls_count.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.BRAIN_DEBUG_MODE = true
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end

local PICK, FORESTS = {}, {}
package.loaded["builder"] = {
  base_shield_pick = function() return unpack(PICK) end,
  bss_forests = function() return FORESTS end,
}
package.loaded["attack"] = {
  clear_attack_goal = function(state) state.goal = { kind = "none" } end,
}
package.loaded["haul_avoid"] = {
  route = function() return {}, "line" end,
  fire_pills = function() return {} end,
  fires_on = function() return false end,
}

local C = require("constants")
local RFF = require("refuel_fire_fallback")
C.REFUEL_FIRE_FALLBACK = true
C.REFUEL_PAD_PARK = false

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function wu(m) return m * 256 + 128 end

local NOW, PX, PY = 5000, 131, 118
local pill = { mx = 135, my = 120, owner = "neutral", health = 15, anger = 0 }
-- Arrive on the pad with the given pick and trees; returns the first log line.
local function arrive(pick, trees)
  LOG, PICK = {}, pick
  local state = {
    tick = NOW, goal = { kind = "refuel_at_base", mx = PX, my = PY, target_id = 0 },
    builder = { mode = "idle" }, took_damage_this_tick = false, perc = { pill_threats = {} },
  }
  local world = { pills = { [1] = pill }, bases = { [0] = { mx = PX, my = PY, owner = "friendly" } } }
  local info = { tankx = wu(PX), tanky = wu(PY), armour = 8, trees = trees, man_status = 0 }
  RFF.tick(state, world, info, NOW)
  return LOG[1] or "", state
end
local function num(s, k) return tonumber(s:match(" " .. k .. "=(%d+)")) end

print("1. one standing wall, no new wall (V2)")
do
  local pk = { v2 = true, tx = 131.5, ty = 118.5, wsq = { { mx = 132, my = 118 } } }
  local s = arrive({ pill, 4.5, nil, nil, {}, pk }, 8)
  print("    log: " .. s)
  if HAS_PRINT2 then
    check("1: why=shield", s:find("REFUEL_FIRE_SHIELD_WAIT") and s:find("why=shield"), s)
    check("1: walls=1", num(s, "walls") == 1, num(s, "walls"))
    check("1: new=0 standing=1", num(s, "new") == 0 and num(s, "standing") == 1, s)
    check("1: need=0", num(s, "need") == 0, num(s, "need"))
  end
end

print("2. one new wall (also in wsq) plus one standing (V2)")
do
  local pk = { v2 = true, tx = 131.5, ty = 118.5,
               wsq = { { mx = 132, my = 118 }, { mx = 132, my = 119 } } }
  local s = arrive({ pill, 4.5, 132, 119, { { mx = 132, my = 119 } }, pk }, 8)
  print("    log: " .. s)
  if HAS_PRINT2 then
    check("2: walls=2", num(s, "walls") == 2, num(s, "walls"))
    check("2: new=1 standing=1", num(s, "new") == 1 and num(s, "standing") == 1, s)
    check("2: need = BASE_SHIELD_BUILD_COST", num(s, "need") == C.BASE_SHIELD_BUILD_COST, num(s, "need"))
  end
end

print("3. no_wood counts only the new wall")
do
  FORESTS = {}
  local pk = { v2 = true, tx = 131.5, ty = 118.5,
               wsq = { { mx = 132, my = 118 }, { mx = 132, my = 119 } } }
  local s, state = arrive({ pill, 4.5, 132, 119, { { mx = 132, my = 119 } }, pk }, 0)
  print("    log: " .. s)
  if HAS_PRINT2 then
    check("3: abort why=no_wood", s:find("REFUEL_FIRE_ABORT") and s:find("why=no_wood"), s)
  end
  check("3: goal cleared", state.goal.kind == "none", state.goal.kind)
  local s2 = arrive({ pill, 4.5, nil, nil, {}, { v2 = true, tx = 131.5, ty = 118.5, wsq = { { mx = 132, my = 118 } } } }, 0)
  if HAS_PRINT2 then
    check("3: standing wall only, 0 trees -> no no_wood abort", s2:find("why=shield") ~= nil, s2)
  end
end

print("4. old side-square plan (no list, no park)")
do
  local s = arrive({ pill, 4.5, 132, 118 }, 8)
  print("    log: " .. s)
  if HAS_PRINT2 then
    check("4: walls=1 new=1 standing=0", num(s, "walls") == 1 and num(s, "new") == 1 and num(s, "standing") == 0, s)
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
