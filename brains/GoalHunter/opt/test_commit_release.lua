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
-- Checks: refuel current at its armour target with shells > SHELLS_LOW ->
-- commitment 0; below the target or shells at/below SHELLS_LOW -> as before
-- (peer review PR #664: "not low" released a half-filled tank and bounced);
-- the yield cap (ARMOUR_COMBAT) lowers the target while its stamp is fresh;
-- a dry goal base releases; another goal kind -> as before; knob off -> as
-- before; t=14797 now picks the placement (0.8 + 30 + 14.0 = 44.8 < 97.4);
-- goal_selection's quiet calls leave state._commit_release_key alone; knob
-- on by default, off in PRESETS.keel and PRESETS.mast.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_commit_release.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

-- Engine stubs for the goal_selection-level test (section 8). The C threat
-- grids read 0, every path costs 100, every tile is grass.
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end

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

local ST = { armour_target = 40, tick = 14797 }

print("1. refuel current + at armour target + shells > SHELLS_LOW -> commitment 0")
do
  local cm, why = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75, ST, 14797)
  check("arm 40 sh 22: commit 0", cm == 0, cm)
  check("why names refuel_done", why and why:find("refuel_done", 1, true) ~= nil, why)
  check("why shows arm/sh", why and why:find("arm=40>=40", 1, true) and why:find("sh=22>", 1, true), why)
  local cm2 = G.commit_release(REFUEL, { armour = 40, shells = C.SHELLS_LOW + 1 }, 40, ST, 14797)
  check("shells just above SHELLS_LOW: 0", cm2 == 0, cm2)
  local cm3 = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75)
  check("no state: target TANK_FULL_ARMOUR, arm 40 releases", cm3 == 0, cm3)
end

print("2. refuel current + not done -> commitment as before")
do
  local cm, why = G.commit_release(REFUEL, { armour = 20, shells = 20 }, 75, ST, 14797)
  check("arm 20 sh 20 (not low, half filled): 75", cm == 75 and why == nil, cm)
  cm, why = G.commit_release(REFUEL, { armour = 35, shells = 40 }, 75, ST, 14797)
  check("arm 35 < target 40: 75", cm == 75 and why == nil, cm)
  cm, why = G.commit_release(REFUEL, { armour = 40, shells = C.SHELLS_LOW }, 75, ST, 14797)
  check("shells at SHELLS_LOW: 75", cm == 75 and why == nil, cm)
  cm = G.commit_release(REFUEL, { armour = 3, shells = 2 }, 33.5, ST, 14797)
  check("both low: 33.5", cm == 33.5, cm)
end

print("3. low again after a release (one pill hit) -> commitment back")
do
  local cm = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75, ST, 14797)
  check("released at 40/22", cm == 0, cm)
  cm = G.commit_release(REFUEL, { armour = 35, shells = 22 }, 75, ST, 14798)
  check("hit to 35: back to 75", cm == 75, cm)
  cm = G.commit_release(REFUEL, { armour = 40, shells = 19 }, 75, ST, 14799)
  check("shells to 19: back to 75", cm == 75, cm)
end

print("4. yield cap and dry base")
do
  local sy = { armour_target = 40, tick = 500, _refuel_yield_tick = 490 }
  local cm, why = G.commit_release(REFUEL, { armour = C.ARMOUR_COMBAT, shells = 30 }, 75, sy, 500)
  check("fresh yield stamp: target ARMOUR_COMBAT, releases", cm == 0, cm)
  check("why shows capped target", why and why:find("arm=" .. C.ARMOUR_COMBAT .. ">=" .. C.ARMOUR_COMBAT, 1, true), why)
  cm = G.commit_release(REFUEL, { armour = C.ARMOUR_COMBAT, shells = 30 }, 75, sy, 600)
  check("stale yield stamp (110 ticks): 75", cm == 75, cm)
  local tx, ty = REFUEL.mx * 256 + 128, REFUEL.my * 256 + 128
  cm, why = G.commit_release(REFUEL, { armour = 25, shells = 30, tankx = tx, tanky = ty,
                                       base = { armour = 0 } }, 75, ST, 14797)
  check("on dry goal base: 0", cm == 0, cm)
  check("why names refuel_base_dry", why and why:find("refuel_base_dry", 1, true) ~= nil, why)
  cm = G.commit_release(REFUEL, { armour = 25, shells = 30, tankx = tx + 256, tanky = ty,
                                  base = { armour = 0 } }, 75, ST, 14797)
  check("next to a dry base, not on goal: 75", cm == 75, cm)
  cm = G.commit_release(REFUEL, { armour = 25, shells = 30, tankx = tx, tanky = ty,
                                  base = { armour = 6 } }, 75, ST, 14797)
  check("on goal base with armour: 75", cm == 75, cm)
  cm = G.commit_release(REFUEL, { armour = 25, shells = 15, tankx = tx, tanky = ty,
                                  base = { armour = 0 } }, 75, ST, 14797)
  check("dry base but shells low: 75", cm == 75, cm)
end

print("5. other current goals, nil args, knob off -> as before")
for _, k in ipairs({ "flee_to_base", "repair_pill", "attack_pill", "capture_pill" }) do
  local cm, why = G.commit_release({ kind = k, mx = 1, my = 1 }, { armour = 40, shells = 40 }, 75, ST, 1)
  check(k .. ": 75", cm == 75 and why == nil, cm)
end
check("nil goal: as before", G.commit_release(nil, { armour = 40, shells = 40 }, 75) == 75)
check("nil info: as before", G.commit_release(REFUEL, nil, 75) == 75)
do
  local saved = C.COMMIT_RELEASE_ON_DONE
  C.COMMIT_RELEASE_ON_DONE = false
  local cm, why = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75, ST, 14797)
  check("knob off: 75", cm == 75 and why == nil, cm)
  C.COMMIT_RELEASE_ON_DONE = saved
end

print("6. t=14797 numbers")
do
  local base_place, hist = 0.8, 14.0
  local old_total = base_place + C.GOAL_SWITCH_PENALTY + 75 + hist
  check("old place total 119.8 ~ log 119.7 (base rounded)", math.abs(old_total - 119.7) < 0.2, old_total)
  check("old: capture 97.4 wins", 97.4 < old_total)
  local cm = G.commit_release(REFUEL, { armour = 40, shells = 22 }, 75, ST, 14797)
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

print("8. goal_selection: the release key and the quiet gate")
do
  -- One friendly base; the current goal is refuel_at_base on it, set long
  -- ago (full commitment). The key state._commit_release_key is written
  -- only when the release fires on a non-quiet call.
  local saved_warm, saved_topoff = G.warm_ready, C.REFUEL_TOPOFF_CANDIDATE
  G.warm_ready = function() return true end
  C.REFUEL_TOPOFF_CANDIDATE = true
  local function run(arm, sh, quiet)
    local world = { pills = {}, tanks = {}, bases = {
      [1] = { mx = 136, my = 121, owner = "friendly", armour = 90, shells = 40,
              obs_armour = 90, obs_shells = 40, obs_tick = 50150, last_seen = 50150 } } }
    local state = { tick = 50153, cost_cache = {}, armour_target = 40, shell_target = 40,
      goal = { kind = "refuel_at_base", mx = 136, my = 121, target_id = 1 },
      goal_set_tick = 49000, builder = {}, blocked = {}, history = {},
      perc = { friendly_pills_damaged = 0, attackable_pill_count = 0, neutral_base_count = 0,
               hostile_base_count = 0, friendly_base_count = 1, enemy_tanks = {},
               dead_neutral_pill_count = 0, threat_at_tank = 0 } }
    local info = { tankx = 146 * 256, tanky = 121 * 256, man_x = 146 * 256, man_y = 121 * 256,
      man_status = C.LGM_INTANK, trees = 5, shells = sh, mines = 0, armour = arm,
      player_number = 0, objects = {}, gun_angle = 0, angle = 0, speed = 0 }
    pcall(G.build_eval_queue, state, world, info)
    for _ = 1, 40 do pcall(G.step_eval_queue, state, world, info) end
    pcall(G.finalize_pools, state, world, info)
    local ok, err = pcall(G.pick_goal, state, world, info, quiet)
    return ok, state, err
  end
  local ok, st, err = run(40, 22, false)
  check("arm 40 sh 22, not quiet: pick_goal ran", ok, err)
  check("arm 40 sh 22, not quiet: key written", st._commit_release_key == "49000:refuel_at_base",
        st._commit_release_key)
  ok, st, err = run(40, 22, true)
  check("arm 40 sh 22, quiet: pick_goal ran", ok, err)
  check("arm 40 sh 22, quiet: key not written", st._commit_release_key == nil, st._commit_release_key)
  ok, st, err = run(20, 20, false)
  check("arm 20 sh 20, not quiet: no release, no key", ok and st._commit_release_key == nil,
        st._commit_release_key or err)
  G.warm_ready, C.REFUEL_TOPOFF_CANDIDATE = saved_warm, saved_topoff
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
