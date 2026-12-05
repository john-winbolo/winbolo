-- =========================================================================
-- test_commit_release.lua — standalone unit tests (2026-12-05) for
-- C.COMMIT_RELEASE_ON_DONE and its helper goals.commit_release.
--
-- The case: debug session 20261205_155332_1_shakedown_chew bot1 t=14797.
-- bot1 sat on refuel_at_base #2 (109,126) with armour 40/40, shells 22 and a
-- pill in hand. Its refuel row said "x5.00 notlow(arm=40,sh=22)", yet
-- place_pill_strategic@(112,132) paid pen 119.0 (sw 30 + cmt 75 + history
-- 14.0) = 119.7 on base 0.8, and the hysteresis-exempt capture_pill
-- reposition BID (97.4) won.
-- Checks: refuel current + not low -> commitment 0; refuel current + low
-- (armour or shells at the LOW line) -> commitment as before; another goal
-- kind -> as before; knob off -> as before; the not-low test is the same
-- one the refuel row's notlow term uses; t=14797 now picks the placement
-- (0.8 + 30 + 14.0 = 44.8 < 97.4); knob on by default, off in PRESETS.keel
-- and PRESETS.mast.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_commit_release.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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

local REFUEL = { kind = "refuel_at_base", mx = 109, my = 126 }

print("1. refuel current + not low -> commitment 0")
do
  local cm, why = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75)
  check("commit 0", cm == 0, cm)
  check("why names refuel_notlow", why and why:find("refuel_notlow", 1, true) ~= nil, why)
  check("why shows arm/sh", why and why:find("arm=40>", 1, true) and why:find("sh=22>", 1, true), why)
  local cm2 = G.commit_release(REFUEL, { armour = C.ARMOUR_LOW + 1, shells = C.SHELLS_LOW + 1 }, 40)
  check("just above both LOW lines: 0", cm2 == 0, cm2)
end

print("2. refuel current + low -> commitment as before")
do
  local cm, why = G.commit_release(REFUEL, { armour = C.ARMOUR_LOW, shells = 22 }, 75)
  check("armour at ARMOUR_LOW: 75", cm == 75 and why == nil, cm)
  cm, why = G.commit_release(REFUEL, { armour = 40, shells = C.SHELLS_LOW }, 75)
  check("shells at SHELLS_LOW: 75", cm == 75 and why == nil, cm)
  cm = G.commit_release(REFUEL, { armour = 3, shells = 2 }, 33.5)
  check("both low: 33.5", cm == 33.5, cm)
end

print("3. other current goals -> as before")
for _, k in ipairs({ "flee_to_base", "repair_pill", "attack_pill", "capture_pill" }) do
  local cm, why = G.commit_release({ kind = k, mx = 1, my = 1 }, { armour = 40, shells = 40 }, 75)
  check(k .. ": 75", cm == 75 and why == nil, cm)
end
check("nil goal: as before", G.commit_release(nil, { armour = 40, shells = 40 }, 75) == 75)
check("nil info: as before", G.commit_release(REFUEL, nil, 75) == 75)

print("4. knob off -> as before")
do
  local saved = C.COMMIT_RELEASE_ON_DONE
  C.COMMIT_RELEASE_ON_DONE = false
  local cm, why = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75)
  check("off: 75", cm == 75 and why == nil, cm)
  C.COMMIT_RELEASE_ON_DONE = saved
end

print("5. same test as the refuel row's notlow term")
for _, p in ipairs({ { 40, 22 }, { 16, 20 }, { 15, 40 }, { 40, 19 }, { 0, 0 } }) do
  local a, s = p[1], p[2]
  local row_notlow = G.refuel_notlow_mult(a, s) ~= 1.0
  local released = G.commit_release(REFUEL, { armour = a, shells = s }, 75) == 0
  check(string.format("arm=%d sh=%d: row notlow=%s == released", a, s, tostring(row_notlow)),
        row_notlow == released, released)
end

print("6. t=14797 numbers")
do
  local base_place, hist = 0.8, 14.0
  local old_total = base_place + C.GOAL_SWITCH_PENALTY + 75 + hist
  check("old place total 119.8 ~ log 119.7 (base rounded)", math.abs(old_total - 119.7) < 0.2, old_total)
  check("old: capture 97.4 wins", 97.4 < old_total)
  local cm = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75)
  local new_total = base_place + C.GOAL_SWITCH_PENALTY + cm + hist
  check("new place total 44.8", math.abs(new_total - 44.8) < 1e-9, new_total)
  check("new: placement beats capture 97.4", new_total < 97.4, new_total)
  check("new: placement passes the ratio bar vs refuel 632.5",
        new_total <= 632.5 * C.GOAL_SWITCH_RATIO, 632.5 * C.GOAL_SWITCH_RATIO)
end

print("7. knob and presets")
check("default on", C.COMMIT_RELEASE_ON_DONE == true, C.COMMIT_RELEASE_ON_DONE)
check("keel off", C.PRESETS.keel.COMMIT_RELEASE_ON_DONE == false, C.PRESETS.keel.COMMIT_RELEASE_ON_DONE)
check("mast off", C.PRESETS.mast.COMMIT_RELEASE_ON_DONE == false, C.PRESETS.mast.COMMIT_RELEASE_ON_DONE)

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
