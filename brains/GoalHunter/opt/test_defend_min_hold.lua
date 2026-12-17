-- =========================================================================
-- test_defend_min_hold.lua -- standalone unit tests (2026-12-09) for
-- C.DEFEND_ALARM_MIN_HOLD (goals.lua M.defend_alarm_status wrapper).
--
-- Game 20261209_185641_3_helm10b_g08 bot0: the defend_pill alarm for pill #4
-- went off 32 ticks after it turned on (arrive_hold), with an enemy tank 9.9
-- tiles away.  New rule (HELM): once the alarm turns ON for a pill it stays
-- on for at least DEFEND_ALARM_MIN_HOLD (250 brain ticks = 5 s) while the
-- pill is alive and ours.  The pill dying or changing owner ends it at once.
-- Knob 0 (MAST / KEEL): the raw test exactly.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_defend_min_hold.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.cpf_influence_at = function() return 0 end
_G.KIND_NORMAL = 0

local C   = require("constants")
local cpf = require("cpathfinder")
cpf.influence_at        = function() return 0 end
cpf.smart_cost_dij_only = function() return 10 end
local G   = require("goals")
local AS  = require("ally_state")
C.DEFEND_ALARM_MODE = true
C.DEFEND_ALARM_V2   = false   -- the plain ring-11 condition 1
AS.init()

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

-- Fixture: our pill #7 at (100,100), hit 10 ticks ago; enemy tank #2 six
-- tiles east of it.  Our tank at (80,100), 20 tiles off: alarm ON.
local NOW = 40000
local PID, PMX, PMY = 7, 100, 100
local TMX, TMY = 80, 100
local function world()
  return { pills = { [PID] = { owner = "friendly", mx = PMX, my = PMY, health = 10,
                               last_seen = NOW,
                               _alarm_hits = { { t = NOW - 10, src = "tank" } } } },
           bases = {}, tanks = {}, pill_at = {}, base_at = {} }
end
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, player_number = 0,
           allies = 0x1, num_players = 2, objects = {}, carried_pills = 0,
           man_status = C.LGM_INTANK, inboat = false, armour = 40, shells = 40,
           trees = 10, mines = 0 }
end
local function state(now, enemy)
  return { tick = now, goal = nil, phase = "middle", cost_cache = {},
           perc = { enemy_tanks = enemy and { { id = 2, mx = 106, my = 100, dist = 6 } } or {} } }
end
local function status(w, now, enemy)
  return G.defend_alarm_status(state(now, enemy), w, info(), w.pills[PID], now, TMX, TMY)
end
local function has(s, sub) return s ~= nil and s:find(sub, 1, true) ~= nil end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("DEFEND_ALARM_MIN_HOLD default 250", C.DEFEND_ALARM_MIN_HOLD == 250, C.DEFEND_ALARM_MIN_HOLD)
check("mast DEFEND_ALARM_MIN_HOLD = 0", C.PRESETS.mast.DEFEND_ALARM_MIN_HOLD == 0)
check("keel DEFEND_ALARM_MIN_HOLD = 0", C.PRESETS.keel.DEFEND_ALARM_MIN_HOLD == 0)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_ALARM_MIN_HOLD", seen.DEFEND_ALARM_MIN_HOLD)
end

-- ── a. held for the 5 s, released after ──────────────────────────────────
print("a. held during the hold, released after")
do
  local w = world()
  local p = w.pills[PID]
  local on = status(w, NOW, true)
  check("raw ON at t0", on == true)
  check("  on tick stamped", p._alarm_on_tick == NOW, p._alarm_on_tick)
  -- The enemy leaves: the raw test says no_enemy, the hold keeps it on.
  check("raw test alone is OFF", G._defend_alarm_status_raw(state(NOW + 30, false), w, info(),
        p, NOW + 30, TMX, TMY) == false)
  local on2, why2, key2, a2 = status(w, NOW + 30, false)
  check("t0+30, no enemy: held ON", on2 == true, why2)
  check("  min_hold 220 left", a2 and a2.min_hold == 220, a2 and a2.min_hold)
  check("  raw reason kept", a2 and has(a2.min_hold_why, "no_enemy"), a2 and a2.min_hold_why)
  -- A second turn-on inside the hold does not restart it.
  status(w, NOW + 40, true)
  check("  re-on inside hold keeps t0", p._alarm_on_tick == NOW, p._alarm_on_tick)
  -- Arrive hold (the g08 reason) is held too.
  p._alarm_hold_until = NOW + 300
  local on3, why3, _, a3 = status(w, NOW + 100, true)
  check("t0+100, arrive_hold: held ON", on3 == true, why3)
  check("  raw reason arrive_hold", a3 and has(a3.min_hold_why, "arrive_hold"), a3 and a3.min_hold_why)
  check("t0+249: still held", (status(w, NOW + 249, false)) == true)
  local on4, why4 = status(w, NOW + 250, false)
  check("t0+250: released, OFF", on4 == false, why4)
  check("  on tick cleared", p._alarm_on_tick == nil, p._alarm_on_tick)
  check("t0+251: still OFF", (status(w, NOW + 251, false)) == false)
end

-- ── b. pill dies / changes owner: released at once ───────────────────────
print("b. pill dies or changes owner")
do
  local w = world()
  local p = w.pills[PID]
  status(w, NOW, true)
  p.health = 0
  local on, why = status(w, NOW + 10, false)
  check("pill dead at t0+10: OFF", on == false, why)
  check("  on tick cleared", p._alarm_on_tick == nil)
  w = world(); p = w.pills[PID]
  status(w, NOW, true)
  p.owner = "hostile"
  check("pill now hostile at t0+10: OFF", (status(w, NOW + 10, false)) == false)
end

-- ── b2. allies cover the pill (well_defended): released at once ──────────
print("b2. well_defended ends the hold")
do
  local w = world()
  local p = w.pills[PID]
  status(w, NOW, true)
  local real = G._defend_alarm_status_raw
  G._defend_alarm_status_raw = function()
    return false, "well_defended(foes 1 <= allies 2 x 1)", "well_defended",
           { wd_held = true }
  end
  local on, why, key, a = status(w, NOW + 10, false)
  G._defend_alarm_status_raw = real
  check("well_defended at t0+10: OFF", on == false, why)
  check("  key well_defended", key == "well_defended", key)
  check("  no min_hold", a and a.min_hold == nil)
  check("  on tick cleared", p._alarm_on_tick == nil)
  -- arrive_hold with allies covering: also released (wd_held is counted
  -- before any early return, so it rides on every off reason).
  w = world(); p = w.pills[PID]
  status(w, NOW, true)
  G._defend_alarm_status_raw = function()
    return false, "arrive_hold(40 left)", "arrive_hold", { wd_held = true }
  end
  local on2 = status(w, NOW + 10, false)
  G._defend_alarm_status_raw = real
  check("arrive_hold + well_defended: OFF", on2 == false)
end

-- ── c. the pool line logs the hold ───────────────────────────────────────
print("c. DEFEND_ALARM_ON line says min_hold")
do
  local w = world()
  status(w, NOW, true)
  LOG = {}
  local st = state(NOW + 30, false)
  local ok, d = pcall(G._eval_defend_pill, st, w, info(), TMX, TMY, false, 40)
  if not ok then print("    defend error: " .. tostring(d)); d = nil end
  check("pool: defend row for #7 while held", d and d.goal and d.goal.target_id == PID,
        d and d.goal and d.goal.target_id)
  local l
  for _, s in ipairs(LOG) do if has(s, "DEFEND_ALARM_ON") then l = s end end
  if HAS_PRINT2 then
    check("pool: DEFEND_ALARM_ON has min_hold(220 left)", has(l, "min_hold(220 left)"), l)
    check("pool: raw reason on the line", has(l, "raw=alarm_off:no_enemy"), l)
  end
end

-- ── d. knob 0 = old behaviour ────────────────────────────────────────────
print("d. knob 0")
do
  local old = C.DEFEND_ALARM_MIN_HOLD
  C.DEFEND_ALARM_MIN_HOLD = 0
  local w = world()
  local p = w.pills[PID]
  check("raw ON at t0", (status(w, NOW, true)) == true)
  check("  no on tick stamped", p._alarm_on_tick == nil)
  local on, why, key, a = status(w, NOW + 1, false)
  check("t0+1, no enemy: OFF at once", on == false, why)
  check("  key no_enemy", key ~= nil and has(key, "no_enemy"), key)
  check("  no min_hold", a and a.min_hold == nil)
  C.DEFEND_ALARM_MIN_HOLD = old
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
