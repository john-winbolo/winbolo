-- =========================================================================
-- test_steal_near_dead_refuel_first.lua -- standalone unit tests (2026-12-14)
-- for C.STEAL_KEEP_NEAR_DEAD (goals.lua M.steal_keep_near_dead, read by the
-- steal holder reply in init.lua) and C.REFUEL_BEFORE_NEW_TAKE (goals.lua
-- M.refuel_first_base, read by the pool-6 rejects).
--
-- hvm12 g31 p1: t=3351 p1 gave pill #1 (1 HP, in range, shells to spare) to
-- p0's cheaper steal request; p0 never finished it. t=3397 p1 started a new
-- take on #15 (14 HP) at armour 20 with base #12 nearby. Arena
-- g31p1_steal_on: p1's kill_hardline on #1 (1 HP) fired 3 shells off the
-- line (8-brad gate) before one hit.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_local/luajit_src/src/luajit.exe test_steal_near_dead_refuel_first.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

-- print2 goes through a hook so a test can read the lines a module logs.
_G.print2 = function(...) if _G.__p2hook then _G.__p2hook(...) end end
package.loaded["print2"] = _G.print2
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end

local C = require("constants")
local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end

print("a) knob defaults")
for _, k in ipairs({ "STEAL_KEEP_NEAR_DEAD", "REFUEL_BEFORE_NEW_TAKE", "HARDLINE_AIM_NEAR_DEAD" }) do
  check(k .. " HELM default is true", C[k] == true, C[k])
  check(k .. " MAST preset is false", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
  check(k .. " KEEL preset is false", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
end

print("b) steal_keep_near_dead")
local K = G.steal_keep_near_dead
check("g31: 1 HP, 27 shells, 9 tiles -> keep", K(1, 27, 9.0) == true)
check("3 HP (TANK_FINISH_MAX_HP) in range -> keep", K(3, 10, 5) == true)
check("4 HP -> cost decides", K(4, 27, 5) == false)
check("dead pill (0 HP) -> cost decides", K(0, 27, 5) == false)
check("out of range -> cost decides", K(1, 27, 9.6) == false)
check("shells below HP -> cost decides", K(3, 2, 5) == false)
check("bad input -> false", K(nil, 27, 5) == false)
C.STEAL_KEEP_NEAR_DEAD = false
check("knob off -> false", K(1, 27, 5) == false)
C.STEAL_KEEP_NEAR_DEAD = true

print("c) refuel_first_base")
local R = G.refuel_first_base
local function st(over)
  local s = { goal = nil, cost_cache = {
    ["1:12"] = { _p = 1, _id = 12, _mx = 112, _my = 115, cost = 542, raw = 6, _pad_safe = true },
    ["1:2"]  = { _p = 1, _id = 2,  _mx = 109, _my = 126, cost = 600, raw = 20, _pad_safe = true },
    ["6:15"] = { _p = 6, _id = 15, cost = 42, raw = 40 },
  } }
  for k, v in pairs(over or {}) do s[k] = v end
  return s
end
local function e15(over)
  local e = { _id = 15, _mx = 119, _my = 120, _hpv = 14, _travel = 11 }
  for k, v in pairs(over or {}) do e[k] = v end
  return e
end
local b = R(st(), e15(), 20, false)
check("g31: armour 20, HP 14, base #12 nearer -> base #12", b and b._id == 12, b and b._id)
check("armour 30 (ARMOUR_COMBAT) -> nil", R(st(), e15(), 30, false) == nil)
local b12 = R(st(), e15({ _hpv = 12 }), 20, false)
check("f4 t=669: pill HP 12 (#10) -> base #12", b12 and b12._id == 12, b12 and b12._id)
check("HP 5 -> base #12", (R(st(), e15({ _hpv = 5 }), 20, false) or {})._id == 12)
check("near dead (FINISH_RUN_MAX_ARMOUR 4) -> nil",
      R(st(), e15({ _hpv = C.FINISH_RUN_MAX_ARMOUR }), 20, false) == nil)
check("skip (helper/suicider) -> nil", R(st(), e15(), 20, true) == nil)
local bz = R(st({ squad_joinable_pills = { [15] = { mx = 119, my = 120 } } }), e15({ _blitz = true }), 20, false)
check("f4 t=547: open blitz on the pill -> still base #12", bz and bz._id == 12, bz and bz._id)
check("current take on this pill -> nil",
      R(st({ goal = { kind = "attack_pill", target_id = 15, mx = 119, my = 120 } }), e15(), 20, false) == nil)
local b2 = R(st({ goal = { kind = "attack_pill", target_id = 1, mx = 111, my = 127 } }), e15(), 20, false)
check("another take is current -> still a new take", b2 and b2._id == 12, b2 and b2._id)
check("bases farther than the pill -> nil", R(st(), e15({ _travel = 5 }), 20, false) == nil)
-- With a tank position the test is tiles, not path cost.
-- f5 t=747: tank (113,127), base #2 (109,126) 4 tiles, pill #15 (119,120) 9 tiles,
-- firing-spot cost 10.0 < base cost 11.0.
local function st747()
  return { goal = nil, cost_cache = {
    ["1:2"] = { _p = 1, _id = 2, _mx = 109, _my = 126, cost = 56, raw = 11, _pad_safe = true },
  } }
end
local tank = { tankx = 113.5 * 256, tanky = 127.5 * 256 }
local bp = R(st747(), e15({ _travel = 10 }), 20, false, tank)
check("f5 t=747: spot cost below base cost, base 4 tiles vs pill 9 -> base #2", bp and bp._id == 2, bp and bp._id)
check("  tiles logged", bp and math.abs(bp._rf_tiles - 4.12) < 0.01 and math.abs(bp._rf_pill_tiles - 9.22) < 0.01,
      bp and (bp._rf_tiles .. "/" .. bp._rf_pill_tiles))
local far = { tankx = 125.5 * 256, tanky = 118.5 * 256 }
check("base farther in tiles than the pill -> nil", R(st747(), e15({ _travel = 10 }), 20, false, far) == nil)
local s2 = st(); s2.cost_cache["1:12"]._pad_safe = nil
local b3 = R(s2, e15({ _travel = 25 }), 20, false)
check("unsafe pad skipped, next safe base used", b3 and b3._id == 2, b3 and b3._id)
local s3 = st(); s3.cost_cache["1:12"]._reject = "danger"; s3.cost_cache["1:2"].cost = 1e30
check("rejected / INF rows -> nil", R(s3, e15(), 20, false) == nil)
check("pill unreachable -> nil", R(st(), e15({ _travel = 1e30 }), 20, false) == nil)
C.REFUEL_BEFORE_NEW_TAKE = false
check("knob off -> nil", R(st(), e15(), 20, false) == nil)
C.REFUEL_BEFORE_NEW_TAKE = true

print("c2) refuel_first_leak_check")
local logged = {}
_G.__p2hook = function(s) logged[#logged + 1] = s end
_G.BRAIN_DEBUG_MODE = true
local function leak_state(goal)
  local s = st({ goal = goal, tick = 547 })
  s.cost_cache["6:15"] = e15({ _p = 6, cost = 42 })
  return s
end
local info = { armour = 20, shells = 24 }
local ls = leak_state({ kind = "attack_pill", target_id = 15, mx = 119, my = 120 })
G.refuel_first_leak_check(ls, info)
if HAS_PRINT2 then
  check("new take on HP 14 at armour 20, base nearer -> LEAK line", #logged == 1 and logged[1]:find("REFUEL_FIRST_LEAK", 1, true) ~= nil, logged[1])
end
G.refuel_first_leak_check(ls, info)
if HAS_PRINT2 then
  check("same target again -> no 2nd line", #logged == 1, #logged)
end
logged = {}
G.refuel_first_leak_check(leak_state({ kind = "attack_pill", target_id = 15, mx = 119, my = 120 }), { armour = 30, shells = 24 })
check("armour 30 -> no line", #logged == 0, #logged)
G.refuel_first_leak_check(leak_state({ kind = "refuel_at_base" }), info)
check("not an attack_pill goal -> no line", #logged == 0, #logged)
G.refuel_first_leak_check(leak_state({ kind = "attack_pill", target_id = 15 }), { armour = 20, shells = 0 })
check("ammoless helper -> no line", #logged == 0, #logged)
_G.__p2hook = nil

print("d) hardline_aim_near_dead")
_G.TERRAIN_MASK = _G.TERRAIN_MASK or 0x0F
_G.TERRAIN_MINE_FLAG = _G.TERRAIN_MINE_FLAG or 0x40
_G.get_terrain = _G.get_terrain or function() return C.T_GRASS end
local S = require("steering")
local A = S.hardline_aim_near_dead
check("g31p1: #1 at 1 HP -> aim mode", A(1) == true)
check("FINISH_RUN_MAX_ARMOUR (4) -> aim mode", A(C.FINISH_RUN_MAX_ARMOUR) == true)
check("5 HP -> old gate", A(C.FINISH_RUN_MAX_ARMOUR + 1) == false)
check("dead pill (0) -> false", A(0) == false)
check("bad input -> false", A(nil) == false)
C.HARDLINE_AIM_NEAR_DEAD = false
check("knob off -> false", A(1) == false)
C.HARDLINE_AIM_NEAR_DEAD = true
-- The aim-mode fire gate keeps the shell line inside the hit half-width:
-- tol = atan(half / dist) brads, so dist * sin(tol) <= half at every range.
local half = C.SUICIDE_AIM_HIT_HALF_TILES
for _, d in ipairs({ 1.0, 4.6, 6.7, 7.2 }) do
  local tol = math.max(1, math.atan(half / d) * 256 / C.TWO_PI)
  local miss = d * math.sin(tol * C.TWO_PI / 256)
  check(string.format("gate at %.1f tiles: miss %.2f <= %.1f (or the 1-brad floor)", d, miss, half),
        miss <= half + 1e-9 or tol == 1, miss)
end
-- The old 8-brad gate at the g31p1 shot ranges lets the line pass > half.
check("old gate at 7.2 tiles misses by > 0.4", 7.2 * math.sin(7.3 * C.TWO_PI / 256) > half)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
