-- =========================================================================
-- test_pill_war_real.lua -- standalone unit tests (2026-12-05) for
-- C.PILL_WAR_REAL (goals.lua detect_pill_war_zone). Case: debug session
-- 20261205_145101_1_shakedown_bcb bot0 t=20200: own #10 (128,118) paired with
-- NEUTRAL full-health #3 (131,130), midpoint (130,124). With the knob on, a
-- neutral pill counts only when our view saw it shot within
-- PILL_WAR_SHOT_TICKS (p.last_hit_tick).
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_pill_war_real.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local function cap() end
package.loaded["print2"] = cap
_G.print2 = cap

local C = require("constants")
local G = require("goals")
-- These cases test the neutral-pill rule with the old first-pair pick.
-- PILL_WAR_BY_NEED (2026-12-06) has its own test, test_pill_war_by_need.lua.
C.PILL_WAR_BY_NEED = false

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

print("0. knobs")
check("PILL_WAR_REAL default true", C.PILL_WAR_REAL == true, C.PILL_WAR_REAL)
check("PILL_WAR_SHOT_TICKS = 9000", C.PILL_WAR_SHOT_TICKS == 9000, C.PILL_WAR_SHOT_TICKS)
check("PRESETS.keel PILL_WAR_REAL = false", C.PRESETS.keel.PILL_WAR_REAL == false, C.PRESETS.keel.PILL_WAR_REAL)
check("PRESETS.mast PILL_WAR_REAL = false", C.PRESETS.mast.PILL_WAR_REAL == false, C.PRESETS.mast.PILL_WAR_REAL)

local NOW = 20200
-- The t=20200 world (KWDIAG). Index order matters for the old rule: pairs()
-- over an array part walks ids in order, so #10 is the first friendly pill.
local function world_t20200(hit3)
  local function pill(owner, x, y, hp, hit)
    return { owner = owner, mx = x, my = y, health = hp or 15,
             in_tank = false, last_hit_tick = hit or 0 }
  end
  local pills = {}
  pills[0]  = pill("hostile", 135, 138)
  pills[1]  = pill("neutral", 117, 135)
  pills[2]  = pill("neutral", 128, 147)
  pills[3]  = pill("neutral", 131, 130, 15, hit3)
  pills[9]  = pill("neutral", 118, 124)
  pills[10] = pill("friendly", 128, 118)
  pills[11] = pill("neutral", 137, 106)
  pills[13] = pill("friendly", 129, 121)
  pills[14] = pill("neutral", 125, 138)
  return { tick = NOW, pills = pills }
end

local function run(w)
  local x, y = G._detect_pill_war_zone(w)
  return x, y, (x and (x .. "," .. y) or "nil")
end

print("1. knob on")
C.PILL_WAR_REAL = true
do
  local x, _, s = run(world_t20200(0))
  check("t=20200, no pill seen shot: no war", x == nil, s)
  local x2, y2, s2 = run(world_t20200(NOW - 1000))
  check("#3 shot 1000 ticks ago: (130,124)", x2 == 130 and y2 == 124, s2)
  local _, _, s3 = run(world_t20200(NOW - 9000))
  check("#3 shot 9000 ticks ago (edge, inclusive): (130,124)", s3 == "130,124", s3)
  local x4, _, s4 = run(world_t20200(NOW - 9001))
  check("#3 shot 9001 ticks ago: nil", x4 == nil, s4)
  -- a hostile pill in range still counts, shot or not
  local w = world_t20200(0)
  w.pills[3].owner = "hostile"
  local _, _, s5 = run(w)
  check("#3 hostile, never shot: (130,124)", s5 == "130,124", s5)
  -- a neutral pill seen shot but now in a tank does not count
  local w6 = world_t20200(NOW - 100)
  w6.pills[3].in_tank = true
  local x6, _, s6 = run(w6)
  check("#3 shot but in a tank: nil", x6 == nil, s6)
  -- a dead neutral pill never counts
  local w7 = world_t20200(NOW - 100)
  w7.pills[3].health = 0
  local x7, _, s7 = run(w7)
  check("#3 shot, health 0: nil", x7 == nil, s7)
end

print("2. knob off (old rule)")
C.PILL_WAR_REAL = false
do
  local x, y, s = run(world_t20200(0))
  check("t=20200, knob off: (130,124)", x == 130 and y == 124, s)
  local _, _, s2 = run(world_t20200(NOW - 9001))
  check("knob off, shot long ago: (130,124)", s2 == "130,124", s2)
end
C.PILL_WAR_REAL = true

print("3. PILL_WAR_BY_NEED on")
C.PILL_WAR_BY_NEED = true
do
  -- #10 and #13 both have 1 friend in range; #13/#3 is the closer pair
  -- (mdist 11 vs 15), so the midpoint moves to (130,126).
  local _, _, s = run(world_t20200(NOW - 1000))
  check("#3 shot, by need: #13/#3 (130,126)", s == "130,126", s)
end
C.PILL_WAR_BY_NEED = false

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
