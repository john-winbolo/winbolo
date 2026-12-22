-- =========================================================================
-- test_wsim_capture_refit.lua -- unit tests (2026-12-16) for the capture
-- world sim REFIT knobs:
--   WSIM_OWN_PILLS_SOLID     (own/allied live pills solid, route rejoin)
--   WSIM_CAPTURE_REAL_MOTION (capture sims at real speed and turn)
--   WSIM_CAPTURE_EXIT_MULT   (no exit leg; price = trip-in damage x mult)
--
-- Recorded case: hvm16 g02 bot0 (HELM p0), brain t=7751. The capture probe
-- for dead pill #11 (127,141) crawled across our live pill #12's square
-- (131,140), which the sim treated as open rubble, and never arrived. The
-- pool priced the capture with an exit leg, so the bot left two free pills.
-- The C side is tested in WinBoloUnitTests (wsim_own_pills_solid,
-- wsim_route_rejoin).
--
-- Parts:
--   a. knob defaults, KEEL / MAST old values
--   b. push_fixes sends route_rejoin with WSIM_OWN_PILLS_SOLID
--   c. snapshot adds own live map pills as solid squares (knob on only)
--   d. capture_in_path and set_capture_motion
--   e. goals wsim_evaluate_goal: capture price on and off
--   f. goals capture probe: no exit leg, real motion, trip-in damage
--   g. CAPTURE_FREE_PILL_CLUSTER_TICKS: probe sim length by cluster size
--   h. CAPTURE_FREE_PILL_CAP_TOTAL: free cap after the wsim add
--   i. CAPTURE_FREE_NO_BUILDER_TRIPS: no new builder trip on a free capture
--
-- Run from this directory:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_wsim_capture_refit.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end
local LOG = {}
_G.print2 = function(s) LOG[#LOG + 1] = s end
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = function() return 0 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.KIND_NORMAL = 0

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- C sim stubs: record what the Lua side sends.
local CALLS = {}
local function rec(name) return function(...) CALLS[#CALLS + 1] = { name, ... } end end
local function count(name)
  local n = 0
  for _, c in ipairs(CALLS) do if c[1] == name then n = n + 1 end end
  return n
end
_G.wsim_clear = rec("clear")
_G.wsim_add_pill = rec("add_pill")
_G.wsim_add_tank = rec("add_tank")
_G.wsim_set_path = rec("set_path")
_G.wsim_add_solid = rec("add_solid")
_G.wsim_set_attack_target = rec("set_attack_target")
_G.wsim_set_real_speed = rec("set_real_speed")
_G.wsim_set_real_turn = rec("set_real_turn")
_G.wsim_set_turn_cap = rec("set_turn_cap")
local FIXES = {}
_G.wsim_set_fixes = function(t) FIXES[#FIXES + 1] = t end

local C = require("constants")
local wsim = require("cworldsim")

-- ── a. knobs ──────────────────────────────────────────────────────────────
print("a. knobs")
check("WSIM_OWN_PILLS_SOLID on (HELM)", C.WSIM_OWN_PILLS_SOLID == true, C.WSIM_OWN_PILLS_SOLID)
check("WSIM_CAPTURE_REAL_MOTION on (HELM)", C.WSIM_CAPTURE_REAL_MOTION == true, C.WSIM_CAPTURE_REAL_MOTION)
check("WSIM_CAPTURE_EXIT_MULT 2 (HELM)", C.WSIM_CAPTURE_EXIT_MULT == 2, C.WSIM_CAPTURE_EXIT_MULT)
for _, p in ipairs({ "keel", "mast" }) do
  local t = C.PRESETS[p]
  check(p .. ": old sim", t.WSIM_OWN_PILLS_SOLID == false and t.WSIM_CAPTURE_REAL_MOTION == false
        and t.WSIM_CAPTURE_EXIT_MULT == 0, p)
  check(p .. ": no free cap total, no cluster ticks", t.CAPTURE_FREE_PILL_CAP_TOTAL == false
        and t.CAPTURE_FREE_PILL_CLUSTER_TICKS == false, p)
  check(p .. ": builder trips on capture", t.CAPTURE_FREE_NO_BUILDER_TRIPS == false, p)
end
check("CAPTURE_FREE_PILL_CAP_TOTAL on (HELM)", C.CAPTURE_FREE_PILL_CAP_TOTAL == true)
check("CAPTURE_FREE_PILL_CLUSTER_TICKS on (HELM)", C.CAPTURE_FREE_PILL_CLUSTER_TICKS == true)
check("CAPTURE_FREE_NO_BUILDER_TRIPS on (HELM)", C.CAPTURE_FREE_NO_BUILDER_TRIPS == true)

-- ── b. push_fixes ─────────────────────────────────────────────────────────
print("b. push_fixes")
wsim.reset_fixes()
FIXES = {}
wsim.push_fixes()
check("on: route_rejoin sent true", FIXES[1] and FIXES[1].route_rejoin == true, FIXES[1] and FIXES[1].route_rejoin)
C.WSIM_OWN_PILLS_SOLID = false
wsim.push_fixes()
check("a change sends again: route_rejoin false", #FIXES == 2 and FIXES[2].route_rejoin == false, #FIXES)
wsim.push_fixes()
check("no change: not sent again", #FIXES == 2, #FIXES)
C.WSIM_OWN_PILLS_SOLID = true

-- ── c. snapshot ───────────────────────────────────────────────────────────
print("c. snapshot solid squares")
local WORLD = { pills = {
  [12] = { mx = 131, my = 140, health = 15, owner = "friendly" },      -- live, ours (g02 #12)
  [13] = { mx = 130, my = 120, health = 0,  owner = "friendly" },      -- dead
  [14] = { mx = 0,   my = 0,   health = 15, owner = "allied", in_tank = true },
  [15] = { mx = 140, my = 140, health = 15, owner = "friendly", carrier = 1 },
  [11] = { mx = 127, my = 141, health = 0,  owner = "neutral" },
  [10] = { mx = 126, my = 141, health = 15, owner = "hostile", anger = 0.5 },
} }
local INFO = { tankx = 135 * 256 + 128, tanky = 137 * 256 + 128, direction = 0, speed = 32,
               player_number = 0, armour = 40,
               rules = { tank_accel_rate = 1, tank_decel_rate = 1, tank_min_move = 1 } }
local function solids()
  local t = {}
  for _, c in ipairs(CALLS) do if c[1] == "add_solid" then t[#t + 1] = c[2] .. "," .. c[3] end end
  return t
end
CALLS = {}
wsim.snapshot(WORLD, INFO, { 134, 138 }, nil)
local s = solids()
check("on: one solid square, our live pill (131,140)", #s == 1 and s[1] == "131,140", table.concat(s, " "))
check("on: the hostile pill is still a pill", count("add_pill") == 1, count("add_pill"))
C.WSIM_OWN_PILLS_SOLID = false
CALLS = {}
wsim.snapshot(WORLD, INFO, { 134, 138 }, nil)
check("off: no solid squares", #solids() == 0, #solids())
C.WSIM_OWN_PILLS_SOLID = true
local keep = _G.wsim_add_solid
_G.wsim_add_solid = nil
local ok = pcall(wsim.snapshot, WORLD, INFO, { 134, 138 }, nil)
check("an exe without wsim_add_solid is fine", ok, ok)
_G.wsim_add_solid = keep

-- ── d. capture_in_path, set_capture_motion ────────────────────────────────
print("d. capture_in_path, set_capture_motion")
local function last(p) local n = #p return n >= 2 and (p[n - 1] .. "," .. p[n]) or "-" end
local G02 = { 134,138, 133,139, 132,139, 131,139, 130,140, 129,141, 128,142 }
local out, st, n = wsim.capture_in_path(G02, 135, 137, 127, 141)
check("g02 path: onto the pill square (127,141), no exit", last(out) == "127,141" and #out == 16
      and st == 0 and n == 0, last(out) .. " " .. #out .. " " .. st .. " " .. n)
out, st, n = wsim.capture_in_path({ 134,138, 133,139 }, 135, 137, 127, 141)
check("path not next to the pill: unchanged", #out == 4 and n == 0, #out)
CALLS = {}
wsim.set_capture_motion(true, INFO)
check("motion on: real speed and real turn on", count("set_real_speed") == 1 and count("set_real_turn") == 1
      and CALLS[1][2] == true, #CALLS)
CALLS = {}
wsim.set_capture_motion(false)
check("motion off: both off", count("set_real_speed") == 1 and count("set_real_turn") == 1
      and CALLS[1][2] == false and CALLS[2][2] == false, #CALLS)

-- ── e. wsim_evaluate_goal ─────────────────────────────────────────────────
print("e. wsim_evaluate_goal (goal pool)")
local threat = require("threat")
local cpf = require("cpathfinder")
threat.coverage_at = function() return 0 end
local G = require("goals")
local seen = {}
cpf.dijkstra_trace_path = function() return { 135,137, 134,138, 133,139, 132,139, 131,139, 130,140,
                                              129,141, 128,142, 127,141 } end
local real_snapshot = wsim.snapshot
local real_motion = wsim.set_capture_motion
wsim.snapshot = function(_, _, path) seen.path = path end
wsim.set_dwell = function() end
wsim.set_exit_start = function(k) seen.exit_start = k end
wsim.set_capture_motion = function(on) seen.motion = seen.motion or {}; seen.motion[#seen.motion + 1] = on end
-- The g02 trip: 12 in. With an exit leg the sim reports 30 with 18 out.
wsim.run = function()
  if seen.exit_start then
    return { damage = 30, exit_damage = 18, exit_ticks = 95, ticks = 200, armour = 10, killed = false, arrival = 105 }
  end
  return { damage = 12, ticks = 105, armour = 28, killed = false, arrival = 105 }
end
local goal = { kind = "capture_pill", mx = 127, my = 141 }
local function eval()
  seen = {}
  local extra, killed, desc = G._wsim_evaluate_goal(goal, WORLD, INFO)
  return extra, desc or ""
end
local extra, desc = eval()
check("on: path ends on the pill square, no exit leg", last(seen.path) == "127,141" and seen.exit_start == nil,
      last(seen.path) .. " " .. tostring(seen.exit_start))
check("on: price = 12 in x 2 x " .. C.WSIM_DAMAGE_COST_WEIGHT, extra == 12 * 2 * C.WSIM_DAMAGE_COST_WEIGHT, extra)
check("on: real motion on for the run, then off", seen.motion and seen.motion[1] == true and seen.motion[2] == false,
      seen.motion and #seen.motion)
check("on: desc says in_x2, no exit", desc:find("in_x2") ~= nil and not desc:find("exit:"), desc)
C.WSIM_CAPTURE_EXIT_MULT = 0
C.WSIM_CAPTURE_REAL_MOTION = false
extra, desc = eval()
check("off: exit leg sim", seen.exit_start ~= nil and desc:find("exit:") ~= nil, desc)
check("off: the old price (12 + 18 x 0.5) x W", extra == wsim.damage_cost(30, 18, C.WSIM_DAMAGE_COST_WEIGHT,
      C.WSIM_CAPTURE_EXIT_DMG_WEIGHT), extra)
check("off: no real motion", seen.motion == nil, seen.motion and #seen.motion)
C.WSIM_CAPTURE_EXIT_MULT = 2
C.WSIM_CAPTURE_REAL_MOTION = true
goal.kind = "capture_base"
eval()
check("capture_base: no real motion, no mult", seen.motion == nil and seen.exit_start == nil)
goal.kind = "capture_pill"

-- ── f. capture probe ──────────────────────────────────────────────────────
print("f. capture probe")
if G._capture_route_probe then
  local PATH = { 135,137, 134,138, 133,139, 132,139, 131,139, 130,140, 129,141, 128,142 }
  cpf.set_config = function() end
  cpf.cost_to_astar = function() return 9 end
  cpf.trace_last_search = function() return PATH end
  cpf.cheapest_adjacent_dij = function() return 1, 128, 142 end
  cpf.dijkstra_cost_at = function() return 1e30 end
  cpf.smart_cost = function() return 15 end
  threat.at = function() return 0 end
  threat.pill_contrib = nil
  threat.last_rebuild_tick = 0
  C.CAPTURE_ROUTE_DIRECT = true
  C.WSIM_ENABLED = true
  local PILL = WORLD.pills[11]
  local function probe()
    seen = {}
    local st0 = { tick = 7751, _capacity_tier = 10, perc = { enemy_tanks = {} } }
    G._capture_route_probe(st0, WORLD, INFO, PILL, 11, 135, 137)
    local ent
    for _, e in pairs(st0.capture_route or {}) do ent = e end
    return ent
  end
  local ent = probe()
  check("on: sim path onto (127,141), no exit leg", seen.path and last(seen.path) == "127,141"
        and seen.exit_start == nil, seen.path and last(seen.path))
  check("on: real motion on, then off", seen.motion and seen.motion[1] == true and seen.motion[2] == false)
  check("on: trip-in damage 12, arrived", ent and ent.into_dmg == 12 and ent.into_arrived == true,
        ent and ent.into_dmg)
  C.WSIM_CAPTURE_EXIT_MULT = 0
  C.WSIM_CAPTURE_REAL_MOTION = false
  ent = probe()
  check("off: exit leg, trip-in = 30 - 18", seen.exit_start ~= nil and ent and ent.into_dmg == 12,
        ent and ent.into_dmg)
  check("off: no real motion", seen.motion == nil)
  C.WSIM_CAPTURE_EXIT_MULT = 2
  C.WSIM_CAPTURE_REAL_MOTION = true
  -- A probe refresh keeps the old entry's free verdict until the next free
  -- check (after3 brain t=350: the refresh at 336 dropped the total cap).
  do
    seen = {}
    local key = PILL.my * 256 + PILL.mx
    local st1 = { tick = 7751, _capacity_tier = 10, perc = { enemy_tanks = {} },
                  capture_route = { [key] = { id = 11, tick = 7600, tmx = 135, tmy = 137,
                                              mode = "direct", free_t = 7650 } } }
    G._capture_route_probe(st1, WORLD, INFO, PILL, 11, 135, 137)
    local e1 = st1.capture_route[key]
    check("refresh keeps free_t until the next check", e1 and e1.tick == 7751 and e1.free_t == 7650,
          e1 and (tostring(e1.tick) .. " " .. tostring(e1.free_t)))
  end
else
  check("goals._capture_route_probe exists", false, nil)
end

-- ── g. cluster ticks ─────────────────────────────────────────────────────
print("g. cluster ticks")
do
  local real_at = G.capture_cluster_at
  local CL = nil
  G.capture_cluster_at = function() return CL end
  local st = { tick = 7751 }
  local dead = { mx = 127, my = 141, health = 0 }
  local T = C.WSIM_MAX_TICKS
  check("lone pill: WSIM_MAX_TICKS", G.capture_probe_ticks(st, WORLD, dead) == T)
  CL = { n = 2 }
  check("2-pill cluster: 2 x WSIM_MAX_TICKS", G.capture_probe_ticks(st, WORLD, dead) == 2 * T,
        G.capture_probe_ticks(st, WORLD, dead))
  CL = { n = 20 }
  check("20-pill cluster: capped at CAPTURE_CLUSTER_DIVISOR_MAX",
        G.capture_probe_ticks(st, WORLD, dead) == C.CAPTURE_CLUSTER_DIVISOR_MAX * T)
  CL = { n = 2 }
  check("live pill: WSIM_MAX_TICKS", G.capture_probe_ticks(st, WORLD, { mx = 1, my = 1, health = 5 }) == T)
  C.CAPTURE_FREE_PILL_CLUSTER_TICKS = false
  check("off: WSIM_MAX_TICKS", G.capture_probe_ticks(st, WORLD, dead) == T)
  C.CAPTURE_FREE_PILL_CLUSTER_TICKS = true
  -- The probe passes the length to wsim.run.
  if G._capture_route_probe then
    local got
    local run0 = wsim.run
    wsim.run = function(n) got = n; return run0(n) end
    local st0 = { tick = 7751, _capacity_tier = 10, perc = { enemy_tanks = {} } }
    G._capture_route_probe(st0, WORLD, INFO, WORLD.pills[11], 11, 135, 137)
    check("probe: wsim.run gets 2 x WSIM_MAX_TICKS", got == 2 * T, got)
    wsim.run = run0
  end
  -- The real cluster grouping: #11 (127,141) and #3 (127,142) are one.
  G.capture_cluster_at = real_at
  local W2 = { pills = {
    [11] = { mx = 127, my = 141, health = 0, owner = "neutral" },
    [3]  = { mx = 127, my = 142, health = 0, owner = "neutral" } } }
  local ok, n = pcall(G.capture_probe_ticks, { tick = 7751 }, W2, W2.pills[11])
  check("real grouping: #11 + #3 = 2 x WSIM_MAX_TICKS", ok and n == 2 * T, tostring(n))
end

-- ── h. free cap total ────────────────────────────────────────────────────
print("h. free cap total")
do
  local cap = C.CAPTURE_FREE_PILL_COST_CAP
  local st = { tick = 7751, capture_route = { [141 * 256 + 127] = { free_t = 7751 } } }
  local function row(cost, add)
    return { goal = { kind = "capture_pill", mx = 127, my = 141 }, cost = cost, wsim_add = add }
  end
  local c = row(cap + 240, 240)
  check("on, free: capped at " .. cap .. " after the wsim add",
        G.free_cap_total(st, c, false) and c.cost == cap and c.wsim_add == 0, c.cost .. " " .. c.wsim_add)
  c = row(cap + 240, 240)
  check("on, free, killed: not cut", not G.free_cap_total(st, c, true) and c.cost == cap + 240)
  c = row(cap + 240, 240)
  st.capture_route[141 * 256 + 127].free_t = 7700
  check("on, free at an earlier check (cached base): cut", G.free_cap_total(st, c, false) and c.cost == cap)
  c = row(cap + 240, 240)
  st.capture_route[141 * 256 + 127].free_t = nil
  check("on, not free: not cut", not G.free_cap_total(st, c, false) and c.cost == cap + 240)
  st.capture_route[141 * 256 + 127].free_t = 7751
  c = row(5, 0)
  check("on, under the cap: unchanged", not G.free_cap_total(st, c, false) and c.cost == 5)
  c = row(cap + 240, 240)
  c.goal.kind = "capture_base"
  check("capture_base: not cut", not G.free_cap_total(st, c, false))
  C.CAPTURE_FREE_PILL_CAP_TOTAL = false
  c = row(cap + 240, 240)
  check("off: the wsim add stays (old rule)", not G.free_cap_total(st, c, false) and c.cost == cap + 240)
  C.CAPTURE_FREE_PILL_CAP_TOTAL = true
end

-- -- i. CAPTURE_FREE_NO_BUILDER_TRIPS ------------------------------------------
print("i. CAPTURE_FREE_NO_BUILDER_TRIPS")
do
  local CKB = require("capture_keep_builder")
  local B = require("builder")
  local st = { tick = 7751, goal = { kind = "capture_pill", mx = 127, my = 141, target_id = 11 },
               capture_route = { [141 * 256 + 127] = { free_t = 7751 } }, builder = { mode = "idle" } }
  local intank = { man_status = C.LGM_INTANK }
  check("on, free capture, builder in tank: blocked", CKB.free_trip_block(st, intank) ~= nil)
  check("send_refused refuses a farm", B._send_refused(st, nil, intank, 7751, "onpath_farm", 134, 143)
        and st._builder_no_dispatch and tostring(st._builder_no_dispatch.why):find("capture_free_no_trips") ~= nil,
        st._builder_no_dispatch and st._builder_no_dispatch.why)
  st._bp_job = { type = "topup", phase = "outbound", free_exempt = "repair_low_hp" }
  check("CAPTURE_FREE_TRIP_REPAIR_HP: low-hp topup job goes", CKB.free_trip_block(st, intank) == nil)
  st._bp_job = { type = "topup", phase = "outbound", hp_at_dispatch = 3 }
  check("CAPTURE_FREE_TRIP_REPAIR_HP: topup sent before the free check goes", CKB.free_trip_block(st, intank) == nil)
  st._bp_job = { type = "topup", phase = "outbound", hp_at_dispatch = 9 }
  check("CAPTURE_FREE_TRIP_REPAIR_HP: hp 9 topup still held", CKB.free_trip_block(st, intank) ~= nil)
  st._bp_job = nil
  check("builder out: not held (his protection stays)",
        CKB.free_trip_block(st, { man_status = C.LGM_INTANK + 1 }) == nil)
  st.capture_route[141 * 256 + 127].free_t = nil
  check("not free: trips as before", CKB.free_trip_block(st, intank) == nil)
  st.capture_route[141 * 256 + 127].free_t = 7751
  st.goal.kind = "defend_pill"
  check("other goal: trips as before", CKB.free_trip_block(st, intank) == nil)
  st.goal.kind = "capture_pill"
  C.CAPTURE_FREE_NO_BUILDER_TRIPS = false
  check("off: trips as before", CKB.free_trip_block(st, intank) == nil)
  C.CAPTURE_FREE_NO_BUILDER_TRIPS = true
  -- CAPTURE_FREE_SEA_JOBS (absence seizure, hvm20 g60 p0, Dec 19): the sea
  -- plan's own gather, mine and boat are the capture, not a side trip.
  st.goal.sea = { cluster = 1 }
  for _, sub in ipairs({ "seek_trees", "lay_mine", "build_boat" }) do
    st.goal.substate = sub
    check("sea " .. sub .. ": not blocked", CKB.free_trip_block(st, intank) == nil)
  end
  st.goal.substate = "approach_F"
  check("sea approach_F: other trips still blocked", CKB.free_trip_block(st, intank) ~= nil)
  st.goal.substate = "build_boat"
  C.CAPTURE_FREE_SEA_JOBS = false
  check("sea jobs off: the boat is blocked (old rule)", CKB.free_trip_block(st, intank) ~= nil)
  C.CAPTURE_FREE_SEA_JOBS = true
  st.goal.sea, st.goal.substate = nil, nil
end

wsim.snapshot = real_snapshot
wsim.set_capture_motion = real_motion

-- WSIM_FOR_<GOAL>: each knob switches its own goal kind and no other.
print("WSIM_FOR_<GOAL> knobs")
do
  local n = 0
  for kind, knob in pairs(G._WSIM_FOR_KNOB) do
    n = n + 1
    local def = C[knob]
    check(knob .. " on (HELM), off in MAST and KEEL", def == true
          and C.PRESETS.mast[knob] == false and C.PRESETS.keel[knob] == false, def)
    C[knob] = false
    local only = not G._wsim_for_goal(kind)
    for other in pairs(G._WSIM_FOR_KNOB) do
      if other ~= kind and not G._wsim_for_goal(other) then only = false end
    end
    check(knob .. " off: only " .. kind .. " is off", only, only)
    C[knob] = def
  end
  check("six knobs", n == 6, n)
  check("attack_pill has no in-range knob", G._wsim_for_goal("attack_pill") == false, G._wsim_for_goal("attack_pill"))
  local near = { pills = { [1] = { mx = 137, my = 137, health = 15, owner = "hostile" } } }
  local own  = { pills = { [1] = { mx = 137, my = 137, health = 15, owner = "friendly" } } }
  check("hostile pill 2 squares away: in range", G._wsim_tank_in_pill_range(near, INFO) == true, false)
  check("own pill 2 squares away: not in range", G._wsim_tank_in_pill_range(own, INFO) == false, true)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
