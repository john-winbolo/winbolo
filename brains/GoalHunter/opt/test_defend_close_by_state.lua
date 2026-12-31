-- =========================================================================
-- test_defend_close_by_state.lua -- standalone unit tests (2026-12-07) for
-- C.DEFEND_ALARM_CLOSE_BY_STATE (goals.lua M.defend_close_by_state and
-- condition 3 of M.defend_alarm_status).
--
-- Game g06: the close interrupt's "defend_pill/held" clause never ended, the
-- plain defend_pill drove onto the pill square and drew a neighbouring enemy
-- pill's fire onto our own pill.  New rule (knob on, HELM):
--   * inside DEFEND_ALARM_MIN_DIST (9) the alarm is off ONLY while the
--     current goal already defends the pill; any other goal keeps it on;
--   * a plain defend_pill on the pill inside MIN_DIST has ARRIVED: off, and
--     the pill holds its alarm off for DEFEND_ALARM_ARRIVE_HOLD_TICKS (50);
--   * the close interrupt never fires.
-- Knob off (MAST / KEEL): the old rule exactly.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_defend_close_by_state.lua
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
C.DEFEND_ALARM_V2   = false   -- the plain ring-11 condition 1 (v2 has its own test)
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
-- tiles east of it (106,100).
local NOW = 40000
local PID, PMX, PMY = 7, 100, 100
local function world()
  return { pills = { [PID] = { owner = "friendly", mx = PMX, my = PMY, health = 10,
                               last_seen = NOW,
                               _alarm_hits = { { t = NOW - 10, src = "tank" } } } },
           bases = {}, tanks = {}, pill_at = {}, base_at = {} }
end
local function info(tmx, tmy)
  return { tankx = tmx * 256 + 128, tanky = tmy * 256 + 128, player_number = 0,
           allies = 0x1, num_players = 2, objects = {}, carried_pills = 0,
           man_status = C.LGM_INTANK, inboat = false, armour = 40, shells = 40,
           trees = 10, mines = 0 }
end
local function state(goal, extra_tanks)
  local et = { { id = 2, mx = 106, my = 100, dist = 6 } }
  for _, t in ipairs(extra_tanks or {}) do et[#et + 1] = t end
  return { tick = NOW, goal = goal, phase = "middle", cost_cache = {},
           perc = { enemy_tanks = et } }
end
local function status(st, w, tmx, tmy, now, inf)
  return G.defend_alarm_status(st, w, inf or info(tmx, tmy), w.pills[PID],
                               now or NOW, tmx, tmy)
end
local function has(s, sub) return s ~= nil and s:find(sub, 1, true) ~= nil end
local function cap_goal() return { kind = "capture_base", mx = 120, my = 120, target_id = 3 } end
local function defend_goal()
  return { kind = "defend_pill", mx = PMX, my = PMY, target_id = PID, alarm = true,
           pill_mx = PMX, pill_my = PMY }
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("DEFEND_ALARM_CLOSE_BY_STATE default true", C.DEFEND_ALARM_CLOSE_BY_STATE == true)
check("keel DEFEND_ALARM_CLOSE_BY_STATE = false", C.PRESETS.keel.DEFEND_ALARM_CLOSE_BY_STATE == false)
check("mast DEFEND_ALARM_CLOSE_BY_STATE = false", C.PRESETS.mast.DEFEND_ALARM_CLOSE_BY_STATE == false)
check("DEFEND_ALARM_ARRIVE_HOLD_TICKS default 50", C.DEFEND_ALARM_ARRIVE_HOLD_TICKS == 50)
check("keel ARRIVE_HOLD_TICKS = 0", C.PRESETS.keel.DEFEND_ALARM_ARRIVE_HOLD_TICKS == 0)
check("mast ARRIVE_HOLD_TICKS = 0", C.PRESETS.mast.DEFEND_ALARM_ARRIVE_HOLD_TICKS == 0)
check("DEFEND_ALARM_MIN_DIST back to 9", C.DEFEND_ALARM_MIN_DIST == 9)
check("mast DEFEND_ALARM_MIN_DIST = 9", C.PRESETS.mast.DEFEND_ALARM_MIN_DIST == 9)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_ALARM_CLOSE_BY_STATE", seen.DEFEND_ALARM_CLOSE_BY_STATE)
  check("C_NAMES has DEFEND_ALARM_ARRIVE_HOLD_TICKS", seen.DEFEND_ALARM_ARRIVE_HOLD_TICKS)
end

-- ── a. capture_base drive-past at 8.6 tiles: alarm ON ────────────────────
print("a. capture_base, 8.6 tiles, hits")
do
  local w = world()
  local on, why, key, a = status(state(cap_goal()), w, 105, 107)
  check("alarm ON", on == true, why)
  check("  dist 8.6", a and math.abs(a.dist - 8.60) < 0.01, a and a.dist)
  check("  no close interrupt", a and a.close_interrupt == nil)
  check("  close_why open", a and a.close_why == "open", a and a.close_why)
  check("  no hold stamped", w.pills[PID]._alarm_hold_until == nil)
  -- The pool row bids, priced the normal (travel) way, no close tag.
  LOG = {}
  local st = state(cap_goal())
  local ok, d = pcall(G._eval_defend_pill, st, w, info(105, 107), 105, 107, false, 40)
  if not ok then print("    defend error: " .. tostring(d)); d = nil end
  check("  pool: defend row for #7", d and d.goal.target_id == PID, d and d.goal.target_id)
  check("  pool: goal has no close_interrupt", d and d.goal.close_interrupt == nil)
  local l
  for _, s in ipairs(LOG) do if has(s, "DEFEND_ALARM_ON") then l = s end end
  if HAS_PRINT2 then
    check("  pool: DEFEND_ALARM_ON without close_interrupt", l and not has(l, "close_interrupt"), l)
  end
  -- Capture pill reposition (an old close-interrupt goal) is NOT a defending
  -- state either: alarm ON.
  on = status(state({ kind = "capture_pill", reposition = true, substate = "reposition_nav",
                      mx = 90, my = 90 }), world(), 105, 107)
  check("capture_pill reposition, 8.6: alarm ON (interrupt superseded)", on == true)
  check("defend_close_interrupt returns nil while the knob is on",
        G.defend_close_interrupt(state({ kind = "capture_pill", reposition = true,
                                         substate = "reposition_nav" }), w.pills[PID]) == nil)
end

-- ── b. attack_tank: defending states ─────────────────────────────────────
print("b. attack_tank")
do
  local on, why, key, a = status(state({ kind = "attack_tank", target_id = 2, mx = 106, my = 100 }),
                                 world(), 94, 100)
  check("attack_tank on E, 6 tiles: OFF", on == false, why)
  check("  key too_close", key == "too_close", key)
  check("  reason too_close(6.0<=9 cur=attack_tank#2)", why == "too_close(6.0<=9 cur=attack_tank#2)", why)
  check("  al_dist chip text", a and a.close_why == "cur=attack_tank#2", a and a.close_why)
  -- Another enemy tank near the pill (#3 at 104,104, 5.7 tiles).
  on, why = status(state({ kind = "attack_tank", target_id = 3, mx = 104, my = 104 },
                         { { id = 3, mx = 104, my = 104 } }), world(), 94, 100)
  check("attack_tank on #3 near P: OFF cur=attack_tank#3", on == false and has(why, "cur=attack_tank#3"), why)
  -- An enemy tank far from the pill (#4 at 130,130): alarm stays on.
  on, why = status(state({ kind = "attack_tank", target_id = 4, mx = 130, my = 130 },
                         { { id = 4, mx = 130, my = 130 } }), world(), 94, 100)
  check("attack_tank on far #4: alarm ON", on == true, why)
  -- Seen at 130,130 but the goal's stale tile is near: the sighting wins.
  on = status(state({ kind = "attack_tank", target_id = 4, mx = 101, my = 101 },
                    { { id = 4, mx = 130, my = 130 } }), world(), 94, 100)
  check("attack_tank: this tick's sighting beats the goal tile", on == true)
end

-- ── b2. the other defending states ───────────────────────────────────────
print("b2. kill_lgm / heat / repair / builder")
do
  local on, why = status(state({ kind = "kill_lgm", target_id = 11, mx = 103, my = 102,
                                 _lgm_track = { mx = 103, my = 102 } }), world(), 94, 100)
  check("kill_lgm near P: OFF cur=kill_lgm#11", on == false and has(why, "cur=kill_lgm#11"), why)
  on = status(state({ kind = "kill_lgm", target_id = 11, mx = 130, my = 100 }), world(), 94, 100)
  check("kill_lgm 30 tiles off: alarm ON", on == true)
  local w = world()
  local g = defend_goal(); g.heat = true
  on, why = status(state(g), w, 94, 100)
  check("defend_pill heat on P: OFF cur=defend_pill/heat", on == false and has(why, "cur=defend_pill/heat"), why)
  check("  heat: no hold stamped", w.pills[PID]._alarm_hold_until == nil)
  on, why = status(state({ kind = "repair_pill", mx = PMX, my = PMY }), world(), 94, 100)
  check("repair_pill on P: OFF cur=repair_pill", on == false and has(why, "cur=repair_pill"), why)
  on = status(state({ kind = "repair_pill", mx = 110, my = 110 }), world(), 94, 100)
  check("repair_pill on another pill: alarm ON", on == true)
  -- Builder out on a wall dispatch 2 tiles from P, tank goal capture_base.
  local st = state(cap_goal())
  st._lgm_dispatch = { x = 102, y = 100, tick = NOW - 5, eta_tick = NOW + 20 }
  st.builder = { last_action = 3 }
  local inf = info(94, 100); inf.man_status = 0   -- not LGM_INTANK: out
  if C.LGM_INTANK == 0 then inf.man_status = 1 end
  on, why = status(st, world(), 94, 100, NOW, inf)
  check("builder out on a wall 2 tiles from P: OFF cur=builder/wall@2.0",
        on == false and has(why, "cur=builder/wall@2.0"), why)
  on = status(st, world(), 94, 100, NOW, info(94, 100))
  check("same record, man back in the tank: alarm ON", on == true)
  st.builder.last_action = 1
  on = status(st, world(), 94, 100, NOW, inf)
  check("builder out farming: alarm ON", on == true)
  st.builder.last_action = 3
  st._lgm_dispatch.x = 106
  on = status(st, world(), 94, 100, NOW, inf)
  check("builder wall 6 tiles from P: alarm ON", on == true)
end

-- ── c. plain defend_pill arrives: off + hold ─────────────────────────────
print("c. plain defend_pill arrives, then the hold")
do
  -- 2026-12-10: this section pins the arrive-hold mechanics. Enemy tank
  -- #2 sits 6 tiles from P, so DEFEND_ALARM_THREAT_TILES would keep the
  -- alarm on; it has its own test (test_defend_threat_hold.lua).
  local tt0 = C.DEFEND_ALARM_THREAT_TILES
  C.DEFEND_ALARM_THREAT_TILES = 0
  local w = world()
  local on, why, key = status(state(defend_goal()), w, 100, 108)
  check("plain defend_pill on P, 8 tiles: OFF", on == false, why)
  check("  reason too_close(8.0<=9 arrived)", why == "too_close(8.0<=9 arrived)", why)
  check("  key too_close", key == "too_close", key)
  check("  hold stamped NOW + 50", w.pills[PID]._alarm_hold_until == NOW + 50,
        w.pills[PID]._alarm_hold_until)
  -- Same tick, second caller (the validity hook after the pool): hold.
  on, why, key = status(state(defend_goal()), w, 100, 108)
  check("  same tick again: OFF arrive_hold(50 left), stamp unchanged",
        on == false and why == "arrive_hold(50 left)" and key == "arrive_hold"
        and w.pills[PID]._alarm_hold_until == NOW + 50, why)
  -- 10 ticks on, capture_base, 8.6 tiles: still off on the hold.
  local st = state(cap_goal()); st.tick = NOW + 10
  on, why, key = status(st, w, 105, 107, NOW + 10)
  check("t+10 capture_base: OFF arrive_hold(40 left)", on == false and why == "arrive_hold(40 left)", why)
  -- The hold does not care about distance either.
  on, why = status(st, w, 100, 130, NOW + 49)
  check("t+49 30 tiles off: OFF arrive_hold(1 left)", on == false and why == "arrive_hold(1 left)", why)
  -- t+50: the hold is over; capture_base inside 9 keeps the alarm on.
  st.tick = NOW + 50
  on, why = status(st, w, 105, 107, NOW + 50)
  check("t+50 capture_base 8.6: alarm ON", on == true, why)
  -- Pool row during the hold: rejected alarm_off:arrive_hold.
  local w2 = world()
  status(state(defend_goal()), w2, 100, 108)
  LOG = {}
  _G.BRAIN_POOL_VIZ = true
  local ok, d = pcall(G._eval_defend_pill, state(cap_goal()), w2, info(105, 107), 105, 107, false, 40)
  _G.BRAIN_POOL_VIZ = nil
  check("pool during the hold: no defend row", ok and d == nil, ok and d or d)
  local l
  for _, s in ipairs(LOG) do if has(s, "DEFEND_ALARM_OFF") then l = s end end
  if HAS_PRINT2 then
    check("  DEFEND_ALARM_OFF REJECT alarm_off:arrive_hold(50 left)",
          has(l, "REJECT alarm_off:arrive_hold(50 left)"), l)
  end
  -- Hold ticks 0: no stamp.
  local h0 = C.DEFEND_ALARM_ARRIVE_HOLD_TICKS
  C.DEFEND_ALARM_ARRIVE_HOLD_TICKS = 0
  local w3 = world()
  on, why = status(state(defend_goal()), w3, 100, 108)
  check("ARRIVE_HOLD_TICKS 0: OFF arrived, no stamp",
        on == false and has(why, "arrived") and w3.pills[PID]._alarm_hold_until == nil, why)
  C.DEFEND_ALARM_ARRIVE_HOLD_TICKS = h0
  -- Plain defend_pill 12 tiles off: travelling, alarm on, no stamp.
  local w4 = world()
  on = status(state(defend_goal()), w4, 100, 112)
  check("plain defend_pill 12 tiles off: alarm ON, no stamp",
        on == true and w4.pills[PID]._alarm_hold_until == nil)
  C.DEFEND_ALARM_THREAT_TILES = tt0
end

-- ── d. knob off: the old rule ────────────────────────────────────────────
print("d. knob off")
do
  C.DEFEND_ALARM_CLOSE_BY_STATE = false
  -- MAST turns the minimum hold off too; this section reuses one pill.
  local old_min_hold = C.DEFEND_ALARM_MIN_HOLD
  C.DEFEND_ALARM_MIN_HOLD = 0
  local w = world()
  local on, why, key, a = status(state(cap_goal()), w, 105, 107)
  check("capture_base 8.6: OFF too_close(8.6<=9)", on == false and why == "too_close(8.6<=9)"
        and key == "too_close", why)
  check("  no close_why", a and a.close_why == nil)
  on, why, key, a = status(state({ kind = "attack_tank", target_id = 2 }), w, 94, 100)
  check("attack_tank on E 6 tiles: OFF too_close(6.0<=9)", on == false and why == "too_close(6.0<=9)", why)
  on, why, key, a = status(state({ kind = "capture_pill", reposition = true,
                                   substate = "reposition_nav", mx = 90, my = 90 }), w, 105, 107)
  check("capture_pill reposition 8.6: close interrupt ON",
        on == true and a.close_interrupt == "capture_pill/reposition:reposition_nav", a and a.close_interrupt)
  local g = defend_goal(); g.close_interrupt = true
  on, why, key, a = status(state(g), w, 100, 108)
  check("defend_pill close_interrupt goal 8 tiles: ON defend_pill/held",
        on == true and a.close_interrupt == "defend_pill/held", why)
  on, why = status(state(defend_goal()), w, 100, 108)
  check("plain defend_pill 8 tiles: OFF too_close(8.0<=9)", on == false and why == "too_close(8.0<=9)", why)
  check("  no hold ever stamped", w.pills[PID]._alarm_hold_until == nil)
  -- A stale hold on the pill is not read with the knob off.
  w.pills[PID]._alarm_hold_until = NOW + 40
  on = status(state(cap_goal()), w, 120, 120)
  check("stale hold not read: far capture_base ON", on == true)
  -- Pool row on the close interrupt keeps its close tag.
  LOG = {}
  local ok, d = pcall(G._eval_defend_pill,
                      state({ kind = "capture_pill", reposition = true, substate = "reposition_nav" }),
                      world(), info(105, 107), 105, 107, false, 40)
  check("pool: close interrupt goal carries close_interrupt",
        ok and d and d.goal.close_interrupt == true, ok and d or d)
  C.DEFEND_ALARM_CLOSE_BY_STATE = true
  C.DEFEND_ALARM_MIN_HOLD = old_min_hold
end

-- ── e. place_pill_strategic ──────────────────────────────────────────────
print("e. place_pill_strategic")
do
  local on, why = status(state({ kind = "place_pill_strategic", mx = 103, my = 100 }), world(), 100, 108)
  check("place spot 3 tiles from P: OFF", on == false and has(why, "cur=place_pill_strategic@3.0"), why)
  on, why = status(state({ kind = "place_pill_strategic", mx = 106, my = 100 }), world(), 100, 108)
  check("place spot 6 tiles from P: alarm ON", on == true, why)
  on = status(state({ kind = "place_pill_strategic", mx = 103, my = 103 }), world(), 100, 108)
  check("place spot 4.24 tiles: OFF", on == false)
  on = status(state({ kind = "place_pill_strategic", substate = "seek_trees", mx = 102, my = 100 }),
              world(), 100, 108)
  check("seek_trees forest 2 tiles: not a spot, alarm ON", on == true)
end

-- ── f. the row chip and the "How computed" text ───────────────────────────
print("f. detail text")
do
  _G.BRAIN_POOL_VIZ = true
  LOG = {}
  local st = state(cap_goal())
  local ok, d = pcall(G._eval_defend_pill, st, world(), info(105, 107), 105, 107, false, 40)
  local f = ok and st.defend_breakdown and st.defend_breakdown.rows[1]
            and st.defend_breakdown.rows[1].formula
  check("row chip al_dist{8.6<=9 open}", has(f, "al_dist{8.6<=9 open}"), f and f:sub(1, 200))
  check("row text says CLOSE_BY_STATE and alarm stays on",
        has(f, "condition 3 (DEFEND_ALARM_CLOSE_BY_STATE)")
        and has(f, "does not defend this pill, so the alarm stays on"), f and #f)
  _G.BRAIN_POOL_VIZ = nil
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
