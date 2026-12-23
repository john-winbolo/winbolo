-- =========================================================================
-- test_attack_tank_alarm_any_shells.lua -- standalone unit tests (2026-12-14)
-- for C.ATTACK_TANK_ALARM_ANY_SHELLS (attack.alarm_any_shells).
-- Case: hvm9 g18 bot1 (HELM), brain ticks 9897-10105. Pill #14 has a
-- defend alarm caused by enemy tank #3. Bot1 holds 9 shells, so
-- eval_attack_tank rejects both tanks low_shells(9<10) and pill #14 dies.
--   1. the knobs and the presets;
--   2. the alarm pass records the trigger enemy (state._alarm_enemy);
--   3. eval_attack_tank: 9 shells, the trigger enemy is a candidate, a
--      non-trigger enemy is still low_shells; knob off: both rejected;
--      0 shells: both rejected;
--   4. the shells-on-arrival skip is waived for the trigger enemy only;
--   5. the heat-pill shells check (attack_tank and defend heat).
-- No engine: grass everywhere, LOS always clear.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_attack_tank_alarm_any_shells.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local lines = {}
_G.print2 = function(s) lines[#lines + 1] = s end
package.loaded["print2"] = _G.print2
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path = function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.KIND_NORMAL = 0
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

local C   = require("constants")
C.DEFEND_ALARM_V2 = false   -- the plain alarm rule: nearest tank within 11 + a hit
local U   = require("util")
local cpf = require("cpathfinder")
local A   = require("attack")
local G   = require("goals")
cpf.smart_cost_dij_only = function() return 10 end
cpf.influence_at = function() return 0 end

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
local function has_line(pat)
  for _, l in ipairs(lines) do if l:find(pat, 1, true) then return true end end
  return false
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("default true", C.ATTACK_TANK_ALARM_ANY_SHELLS == true)
check("keel: false", C.PRESETS.keel.ATTACK_TANK_ALARM_ANY_SHELLS == false)
check("mast: false", C.PRESETS.mast.ATTACK_TANK_ALARM_ANY_SHELLS == false)
check("TANK_COMBAT_MIN_SHELLS still 10", C.TANK_COMBAT_MIN_SHELLS == 10, C.TANK_COMBAT_MIN_SHELLS)

-- ── 2. the alarm pass records the trigger enemy ──────────────────────────
-- Our pill #14 at (120,100) took a tank hit 10 ticks ago; enemy #3 sits 5
-- tiles from it. Enemy #5 is far from every pill. We are at (100,100).
local NOW = 9897
local function alarm_state()
  local world = { pills = {
    [14] = { mx = 120, my = 100, owner = "friendly", health = 12, last_seen = NOW,
             last_hit_tick = NOW - 10, attack_damage = 3,
             _alarm_hits = { { t = NOW - 10, src = "tank" } } },
  }, bases = {}, tanks = {} }
  local state = { tick = NOW, phase = "middle", cost_cache = {},
    perc = { enemy_tanks = { { id = 3, mx = 125, my = 100 }, { id = 5, mx = 60, my = 60 } },
             friendly_pills_damaged = 1 } }
  local info = { tankx = U.m2w(100), tanky = U.m2w(100), man_status = C.LGM_INTANK,
    trees = 5, shells = 9, mines = 0, armour = 40, player_number = 0,
    allies = 0x1, player_bots = 0x1 }
  return state, world, info
end

print("2. the alarm pass records the trigger enemy")
local ALARM
do
  local state, world, info = alarm_state()
  local ok, err = pcall(G._eval_defend_pill, state, world, info, 100, 100, false, 9)
  check("alarm pass runs", ok, err)
  local ae = state._alarm_enemy
  check("enemy #3 -> pill #14", ae and ae.by and ae.by[3] == 14, ae and ae.by and ae.by[3])
  check("enemy #5 not recorded", ae and ae.by and ae.by[5] == nil)
  check("stamped with the tick", ae and ae.tick == NOW, ae and ae.tick)
  ALARM = ae
  C.ATTACK_TANK_ALARM_ANY_SHELLS = false
  local s2, w2, i2 = alarm_state()
  pcall(G._eval_defend_pill, s2, w2, i2, 100, 100, false, 9)
  check("knob off: no stash", s2._alarm_enemy == nil, s2._alarm_enemy)
  C.ATTACK_TANK_ALARM_ANY_SHELLS = true
end

print("2b. attack.alarm_any_shells")
do
  local st = { _alarm_enemy = ALARM }
  check("trigger, 9 shells -> 14", A.alarm_any_shells(st, 3, 9) == 14)
  check("trigger, 1 shell -> 14", A.alarm_any_shells(st, 3, 1) == 14)
  check("trigger, 0 shells -> nil", A.alarm_any_shells(st, 3, 0) == nil)
  check("non-trigger -> nil", A.alarm_any_shells(st, 5, 9) == nil)
  check("nil id -> nil", A.alarm_any_shells(st, nil, 9) == nil)
  check("no stash -> nil", A.alarm_any_shells({}, 3, 9) == nil)
  C.ATTACK_TANK_ALARM_ANY_SHELLS = false
  check("knob off -> nil", A.alarm_any_shells(st, 3, 9) == nil)
  C.ATTACK_TANK_ALARM_ANY_SHELLS = true
end

-- ── 3. eval_attack_tank ──────────────────────────────────────────────────
-- We sit at (118,100). Enemy #3 (the trigger) at (125,100), 7 tiles east;
-- enemy #5 (no alarm) at (118,107), 7 tiles south. Both outside the
-- ATTACK_TANK_CLOSE_RADIUS (4.5) exception and inside the LOS engage range.
local function et_of(id, mx, my, dist)
  return { id = id, mx = mx, my = my, wx = U.m2w(mx), wy = U.m2w(my),
           dist = dist, speed = 0 }
end
local function run_eval(shells, tanks)
  local state = { tick = NOW, phase = "middle", cost_cache = {},
                  _alarm_enemy = ALARM,
                  perc = { enemy_tanks = tanks or { et_of(3, 125, 100, 7), et_of(5, 118, 107, 7) },
                           ghost_tanks = {} } }
  local world = { pills = { [14] = { mx = 120, my = 100, owner = "friendly", health = 12 } },
                  bases = {}, tanks = {} }
  local info = { tankx = U.m2w(118), tanky = U.m2w(100), direction = 0, gunrange = 14,
                 man_status = C.LGM_INTANK, trees = 5, shells = shells, mines = 0,
                 armour = 40, player_number = 0, inboat = false, speed = 0 }
  local ok, r = pcall(G._eval_attack_tank, state, world, info, 118, 100, false, shells)
  local rows = {}
  for _, b in ipairs(state.attack_tank_breakdown or {}) do rows[b.id] = b end
  return ok, r, rows
end

print("3. eval_attack_tank, 9 shells")
do
  lines = {}
  _G.BRAIN_DEBUG_MODE = true
  local ok, r, rows = run_eval(9)
  _G.BRAIN_DEBUG_MODE = nil
  check("runs", ok, r)
  check("trigger #3 is a candidate", rows[3] and rows[3].skipped == nil and rows[3].cost < 1e29,
        rows[3] and tostring(rows[3].skipped))
  check("trigger row names the pill", rows[3] and rows[3].alarm_any == 14, rows[3] and rows[3].alarm_any)
  check("non-trigger #5 still low_shells", rows[5] and rows[5].skipped == "low_shells(9<10)",
        rows[5] and rows[5].skipped)
  check("winner returned", ok and r ~= nil)
  if HAS_PRINT2 then
    check("ALARM_ANY_SHELLS line", has_line("ALARM_ANY_SHELLS t=9897 attack_tank enemy=#3"))
  end
  -- the low-shells cost term still applies (cost terms stay as normal)
  check("low-shells penalty still charged", rows[3] and (rows[3].low_shells_penalty or 0) > 0,
        rows[3] and rows[3].low_shells_penalty)
end

print("3b. knob off: both rejected")
do
  C.ATTACK_TANK_ALARM_ANY_SHELLS = false
  local ok, r, rows = run_eval(9)
  check("runs", ok, r)
  check("#3 low_shells", rows[3] and rows[3].skipped == "low_shells(9<10)", rows[3] and rows[3].skipped)
  check("#5 low_shells", rows[5] and rows[5].skipped == "low_shells(9<10)", rows[5] and rows[5].skipped)
  check("no winner", r == nil)
  C.ATTACK_TANK_ALARM_ANY_SHELLS = true
end

print("3c. 0 shells: both rejected")
do
  local ok, r, rows = run_eval(0)
  check("runs", ok, r)
  check("#3 low_shells", rows[3] and rows[3].skipped == "low_shells(0<10)", rows[3] and rows[3].skipped)
  check("#5 low_shells", rows[5] and rows[5].skipped == "low_shells(0<10)", rows[5] and rows[5].skipped)
  check("no winner", r == nil)
end

print("3d. other gates stay: peace list still rejects the trigger")
do
  local saved = A.peace_spared
  A.peace_spared = function(_, id) return id == 3 end
  local ok, r, rows = run_eval(9)
  A.peace_spared = saved
  check("runs", ok, r)
  check("#3 peace", rows[3] and rows[3].skipped == "peace", rows[3] and rows[3].skipped)
end

-- ── 4. shells-on-arrival skip (standoff path) ────────────────────────────
-- Both enemies 12 tiles out (no LOS fast-engage). The standoff stub says we
-- arrive with 5 shells (walls to clear on the way), or with 0.
print("4. shells-on-arrival skip")
do
  local saved = A.evaluate_tank_standoff
  local arrive = 5
  A.evaluate_tank_standoff = function(et)
    return et.mx - 5, et.my, 0, 30, arrive, {}, 0
  end
  local far = { et_of(3, 125, 112, 12), et_of(5, 106, 100, 12) }
  local ok, r, rows = run_eval(12, far)
  check("runs", ok, r)
  check("12 shells, arrive 5: trigger kept", rows[3] and rows[3].skipped == nil,
        rows[3] and tostring(rows[3].skipped))
  check("12 shells, arrive 5: non-trigger low_shells", rows[5] and rows[5].skipped == "low_shells",
        rows[5] and rows[5].skipped)
  arrive = 0
  ok, r, rows = run_eval(12, far)
  check("arrive 0: trigger skipped", rows[3] and rows[3].skipped == "low_shells(alarm,arrive0)",
        rows[3] and rows[3].skipped)
  arrive = 5
  C.ATTACK_TANK_ALARM_ANY_SHELLS = false
  ok, r, rows = run_eval(12, far)
  check("knob off, arrive 5: trigger low_shells", rows[3] and rows[3].skipped == "low_shells",
        rows[3] and rows[3].skipped)
  C.ATTACK_TANK_ALARM_ANY_SHELLS = true
  A.evaluate_tank_standoff = saved
end

-- ── 5. heat-pill shells check ────────────────────────────────────────────
-- Us (100,100), our pill (104,100) full and calm, enemy (108,100). Heat
-- needs more shots than the 2 shells we hold.
print("5. heat-pill shells check")
do
  local function los_clear() return true end
  local world = { pills = { [14] = { mx = 104, my = 100, owner = "friendly", health = 15, anger = 0 } } }
  local info = { tankx = U.m2w(100), tanky = U.m2w(100), gunrange = 14,
                 shells = 2, speed = 0, direction = 0, inboat = false }
  local need = A.heat_pill_shots_needed(0)
  check("needs more than 2 shots", need > 2, need)
  local trig = { id = 3, mx = 108, my = 100 }
  local other = { id = 5, mx = 108, my = 100 }
  local st = { _alarm_enemy = ALARM, perc = { enemy_tanks = { trig } } }
  check("attack_tank heat: trigger available",
        A.heat_pill_available(st, world, info, trig, NOW, 100, 100, los_clear) == true)
  check("attack_tank heat: non-trigger low_shells",
        A.heat_pill_available(st, world, info, other, NOW, 100, 100, los_clear) == false)
  info.shells = 0
  check("attack_tank heat: 0 shells -> no",
        A.heat_pill_available(st, world, info, trig, NOW, 100, 100, los_clear) == false)
  info.shells = 2
  C.ATTACK_TANK_ALARM_ANY_SHELLS = false
  check("attack_tank heat: knob off -> no",
        A.heat_pill_available(st, world, info, trig, NOW, 100, 100, los_clear) == false)
  C.ATTACK_TANK_ALARM_ANY_SHELLS = true

  -- defend heat: D = pill #14 (engaged: never D), N = pill #2 beside it.
  local w2 = { pills = { [14] = { mx = 104, my = 100, owner = "friendly", health = 15, anger = 0 },
                         [2]  = { mx = 103, my = 102, owner = "friendly", health = 15, anger = 0 } } }
  local best, rows = A.defend_heat_pick(st, w2, info, 14, trig, true, NOW, los_clear, true)
  check("defend heat: trigger picks N", best and best.id == 2 and best.waived == 14,
        best and best.id)
  best, rows = A.defend_heat_pick(st, w2, info, 14, other, true, NOW, los_clear, true)
  local r2
  for _, r in ipairs(rows) do if r.id == 2 then r2 = r end end
  check("defend heat: non-trigger low_shells", best == nil and r2 and r2.reason == "low_shells",
        r2 and r2.reason)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
