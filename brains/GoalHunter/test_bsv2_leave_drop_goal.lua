-- =========================================================================
-- test_bsv2_leave_drop_goal.lua -- standalone unit tests (2026-12-11) for
-- C.BSV2_LEAVE_DROP_GOAL (base_shield_v2.lua M.leave, M.leave_drops_goal;
-- init.lua's committed-goal check).
-- Arenas ex9_iv42_off (BASE_SHIELD_V2_LEAVE t=521, REFUEL_GOAL_REJECT
-- t=554) and ex9_lag_on (-brain-lag-ms 200; leave t=1181, reject t=1255):
-- the leave blocked the pad, but the committed refuel_at_base goal stayed
-- until a later refuel pass marked the base _reject=blocked, and the tank
-- sat on the pad under the pill's fire.
--   1. knob: on by default, off in KEEL and MAST.
--   2. M.leave marks the pad (knob on); a repeat leave (pad already
--      blocked) marks it again; knob off: no mark.
--   3. M.leave_drops_goal: the refuel goal on the left pad while the
--      leave's block runs = drop; the mark is used once.
--   4. no drop: another pad, another goal kind, no goal, the block ran
--      out, knob off (the mark is still used up).
--   5. init.lua asks M.leave_drops_goal in the refuel goal check and logs
--      REFUEL_GOAL_REJECT ... _reject=bsv2_leave.
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_bsv2_leave_drop_goal.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.get_terrain = function() return 7 end

local C = require("constants")
local U = require("util")
local BSV2 = require("base_shield_v2")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end

local PAD_X, PAD_Y = 102, 131
local function refuel_goal(mx, my)
  return { kind = "refuel_at_base", target_id = 0, mx = mx or PAD_X, my = my or PAD_Y }
end
local K0 = C.BSV2_LEAVE_DROP_GOAL

print("1. knob")
do
  check("on by default", K0 == true, K0)
  check("KEEL off", C.PRESETS.keel.BSV2_LEAVE_DROP_GOAL == false, C.PRESETS.keel.BSV2_LEAVE_DROP_GOAL)
  check("MAST off", C.PRESETS.mast.BSV2_LEAVE_DROP_GOAL == false, C.PRESETS.mast.BSV2_LEAVE_DROP_GOAL)
end

print("2. M.leave marks the pad")
do
  C.BSV2_LEAVE_DROP_GOAL = true
  local st = { tick = 521 }
  LOG = {}
  BSV2.leave(st, PAD_X, PAD_Y, "last_hit iv=42 rest=495", 521)
  local lv = st._bsv2_leave
  check("mark", lv and lv.mx == PAD_X and lv.my == PAD_Y and lv.t == 521
        and lv.why == "last_hit iv=42 rest=495", lv and lv.t)
  check("pad blocked for BSV2_LEAVE_HOLD_GT",
        st.blocked[U.mkey(PAD_X, PAD_Y)] == 521 + C.BSV2_LEAVE_HOLD_GT, st.blocked[U.mkey(PAD_X, PAD_Y)])
  local n = 0
  for _, l in ipairs(LOG) do if l:find("^BASE_SHIELD_V2_LEAVE t=521 ") then n = n + 1 end end
  if HAS_PRINT2 then
    check("one LEAVE line", n == 1, n)
  end
  st._bsv2_leave = nil
  BSV2.leave(st, PAD_X, PAD_Y, "last_hit iv=42 rest=495", 522)
  check("repeat leave (already blocked): marked again", st._bsv2_leave and st._bsv2_leave.t == 522)
  C.BSV2_LEAVE_DROP_GOAL = false
  local st2 = { tick = 521 }
  BSV2.leave(st2, PAD_X, PAD_Y, "last_hit", 521)
  check("knob off: no mark", st2._bsv2_leave == nil)
  check("knob off: still blocked", (st2.blocked[U.mkey(PAD_X, PAD_Y)] or 0) > 521)
  C.BSV2_LEAVE_DROP_GOAL = true
end

print("3. drop")
do
  local st = { tick = 521 }
  BSV2.leave(st, PAD_X, PAD_Y, "last_hit", 521)
  local lv = BSV2.leave_drops_goal(st, refuel_goal(), 522)
  check("refuel goal on the left pad: drop", lv and lv.mx == PAD_X and lv.why == "last_hit", lv)
  check("mark used", st._bsv2_leave == nil)
  check("asked again: no drop", BSV2.leave_drops_goal(st, refuel_goal(), 523) == nil)
end

print("4. no drop")
do
  local function fresh()
    local st = { tick = 521 }
    BSV2.leave(st, PAD_X, PAD_Y, "last_hit", 521)
    return st
  end
  local st = fresh()
  check("refuel at another pad", BSV2.leave_drops_goal(st, refuel_goal(110, 120), 522) == nil)
  check("mark used anyway", st._bsv2_leave == nil)
  st = fresh()
  check("flee_to_base goal", BSV2.leave_drops_goal(st, { kind = "flee_to_base", mx = PAD_X, my = PAD_Y }, 522) == nil)
  st = fresh()
  check("no goal", BSV2.leave_drops_goal(st, nil, 522) == nil)
  st = fresh()
  check("block ran out", BSV2.leave_drops_goal(st, refuel_goal(), 521 + C.BSV2_LEAVE_HOLD_GT) == nil)
  st = fresh()
  C.BSV2_LEAVE_DROP_GOAL = false
  check("knob off", BSV2.leave_drops_goal(st, refuel_goal(), 522) == nil)
  check("knob off: mark used", st._bsv2_leave == nil)
  C.BSV2_LEAVE_DROP_GOAL = true
  check("no mark", BSV2.leave_drops_goal({ tick = 1 }, refuel_goal(), 2) == nil)
end

print("5. init.lua wiring")
do
  local f = io.open("init.lua", "rb")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  local i = src:find('gk == "refuel_at_base" or gk == "flee_to_base"', 1, true)
  local j = src:find('require("base_shield_v2").leave_drops_goal(state, state.goal, now)', 1, true)
  check("the refuel goal check asks leave_drops_goal", i and j and j > i, j)
  if HAS_PRINT2 then
    check("log line", src:find("REFUEL_GOAL_REJECT t=%d base#%s @(%d,%d) now _reject=bsv2_leave", 1, true) ~= nil)
  end
end

C.BSV2_LEAVE_DROP_GOAL = K0
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
