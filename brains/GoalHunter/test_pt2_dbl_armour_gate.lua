-- =========================================================================
-- test_pt2_dbl_armour_gate.lua -- standalone unit tests (2026-12-15) for
-- PT2_DBL_MIN_ARMOUR_GATE (pt2_dbl.lua M.armour_ok / M.qualifies /
-- M.armour_inp, pt2_attack.build_inp).
--
-- Andrew, Dec 15 2026: "Yes set the same minimum". A double take needs our
-- armour >= ATTACK_PILL_RISKY_ARMOUR. Below it the double take is not
-- chosen; single takes keep today's rules.
--
--   * armour 30 (= floor)  -> double take allowed
--   * armour 29, 20        -> no discount (qualifies "armour"), chains off
--   * the floor is read from ATTACK_PILL_RISKY_ARMOUR, not a copy
--   * the real goal latches its first answer (no abort midway)
--   * the shadow run (goal {}) asks each time
--   * a cached entry is dropped when the gate's answer flips
--   * knob off and preset=mast: the old answer
--
-- Run from this directory:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl_armour_gate.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

print2 = print2 or function() end
local C = require("constants")
local D = require("pt2_dbl")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

local DEFAULT = C.PT2_DBL_MIN_ARMOUR_GATE
local FLOOR = C.ATTACK_PILL_RISKY_ARMOUR
check("HELM default on", DEFAULT == true)
check("floor is ATTACK_PILL_RISKY_ARMOUR (30)", FLOOR == 30, FLOOR)

-- a safe two-pill chain on blockers already standing
local function entry()
  return { safe = true, kills = 2, ids = { 4, 5 }, have = 0, need = 10,
           trees = 0, trees_need = 0, walls = 0, pills = 0, carried = 0 }
end
local function info(arm) return { armour = arm, man_status = C.LGM_INTANK } end

-- a v2 input with chains on (A and its id as build_inp sets them)
local function inp()
  local A = { mx = 141, my = 126 }
  return { chains = true, A = A, ids = { [A] = 4 } }
end

print("knob on: qualifies (pool-6 discount, no_blitz shadow sign)")
C.PT2_DBL_MIN_ARMOUR_GATE = true
check("armour 30: qualifies", D.qualifies(entry(), info(30)) == true)
check("armour 40: qualifies", D.qualifies(entry(), info(40)) == true)
do
  local q, why = D.qualifies(entry(), info(29))
  check("armour 29: no double take", q == false and why == "armour", why)
  q, why = D.qualifies(entry(), info(20))
  check("armour 20 (g04 t=1047): no double take", q == false and why == "armour", why)
end
check("no info (old caller): qualifies", D.qualifies(entry()) == true)
check("an earlier reason wins (unsafe)", select(2, D.qualifies(
  (function() local e = entry(); e.safe = false; return e end)(), info(20))) == "unsafe")
do
  local ok, arm, need = D.armour_ok(info(29))
  check("armour_ok 29 -> false, need 30", ok == false and arm == 29 and need == 30)
end

print("knob on: the floor follows ATTACK_PILL_RISKY_ARMOUR")
C.ATTACK_PILL_RISKY_ARMOUR = 34
check("floor 34: armour 30 gated", D.qualifies(entry(), info(30)) == false)
check("floor 34: armour 34 allowed", D.qualifies(entry(), info(34)) == true)
C.ATTACK_PILL_RISKY_ARMOUR = FLOOR

print("knob on: build_inp gate (armour_inp)")
do
  local st = { tick = 0 }
  local i = inp()
  D.armour_inp(st, {}, info(20), i, 1047)
  check("shadow, armour 20: chains off", i.chains == false)
  i = inp()
  D.armour_inp(st, {}, info(29), i, 1048)
  check("shadow, armour 29: chains off", i.chains == false)
  i = inp()
  D.armour_inp(st, {}, info(30), i, 1049)
  check("shadow, armour 30: chains kept", i.chains == true)
  -- an input with chains already off (cross_inp) stays off, no change
  i = inp(); i.chains = false
  D.armour_inp(st, {}, info(40), i, 1050)
  check("chains already off: stays off", i.chains == false)

  -- the real goal latches its first answer
  local g = { kind = "attack_pill", target_id = 4 }
  i = inp()
  D.armour_inp(st, g, info(20), i, 1047)
  check("goal first plan at 20: chains off, latched false", i.chains == false and g._dbl_arm_ok == false)
  i = inp()
  D.armour_inp(st, g, info(40), i, 1060)
  check("goal latched false: stays single at 40", i.chains == false)

  local g2 = { kind = "attack_pill", target_id = 4 }
  i = inp()
  D.armour_inp(st, g2, info(35), i, 1047)
  check("goal first plan at 35: chains on, latched true", i.chains == true and g2._dbl_arm_ok == true)
  i = inp()
  D.armour_inp(st, g2, info(20), i, 1080)
  check("double take in progress, armour falls to 20: not dropped", i.chains == true)
end

print("knob on: a cached entry is dropped when the answer flips")
do
  -- stale_why is local; drive it through M.peek with a stub store
  local st = { _pt2_dbl = { by_id = {} } }
  local world = { pills = { [4] = { mx = 141, my = 126, health = 15, owner = "neutral" } } }
  local function e(ok)
    return { tick = 1000, carried = 0, trees = 0, ids = { 4 }, hp = { 15 }, owner = { "neutral" },
             pos = { { 141, 126 } }, safe = true, kills = 2, arm_ok = ok }
  end
  local x = e(true); st._pt2_dbl.by_id[4] = x
  check("made at 40, now 40: entry kept", D.peek(st, world, info(40), 4, 1002) == x)
  check("made at 40, now 20: entry dropped", D.peek(st, world, info(20), 4, 1003) == nil)
  x = e(false); st._pt2_dbl.by_id[4] = x
  check("made at 20, now 20: entry kept", D.peek(st, world, info(20), 4, 1004) == x)
  check("made at 20, now 40 (refuelled): entry dropped", D.peek(st, world, info(40), 4, 1005) == nil)
  x = e(nil); st._pt2_dbl.by_id[4] = x
  check("made with knob off (nil): kept", D.peek(st, world, info(20), 4, 1006) == x)
end

print("knob off")
C.PT2_DBL_MIN_ARMOUR_GATE = false
check("knob off: armour 20 qualifies (old answer)", D.qualifies(entry(), info(20)) == true)
do
  local i = inp()
  D.armour_inp({ tick = 0 }, { kind = "attack_pill" }, info(20), i, 1047)
  check("knob off: armour 20 keeps chains", i.chains == true)
end

print("preset=mast")
for k, v in pairs(C.PRESETS.mast) do C[k] = v end
check("preset mast: gate off", C.PT2_DBL_MIN_ARMOUR_GATE == false)
check("preset mast: armour 20 qualifies", D.qualifies(entry(), info(20)) == true)
C.PT2_DBL_MIN_ARMOUR_GATE = DEFAULT

print("wiring")
check("keel off", C.PRESETS.keel.PT2_DBL_MIN_ARMOUR_GATE == false)
check("mast off", C.PRESETS.mast.PT2_DBL_MIN_ARMOUR_GATE == false)
local function src(name)
  local f = io.open(name, "r")
  local s = f and f:read("*a") or ""
  if f then f:close() end
  return s
end
local cs = src("constants.lua")
check("constants: no copied number (no `or 30` in the gate)", not src("pt2_dbl.lua"):find("ATTACK_PILL_RISKY_ARMOUR or", 1, true))
check("constants defines the knob", cs:find("M.PT2_DBL_MIN_ARMOUR_GATE = true", 1, true) ~= nil)
check("build_inp calls armour_inp", src("pt2_attack.lua"):find('require("pt2_dbl").armour_inp(state, goal, info, inp, now)', 1, true) ~= nil)
check("pt2_dbl logs PT2_DBL_ARMOUR_GATE", src("pt2_dbl.lua"):find("PT2_DBL_ARMOUR_GATE", 1, true) ~= nil)
check("pool_render C_NAMES lists the knob", src("pool_render.lua"):find('"PT2_DBL_MIN_ARMOUR_GATE",', 1, true) ~= nil)

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
