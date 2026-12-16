-- =========================================================================
-- test_wsim_capture_engaged.lua -- unit tests (2026-12-16 overnight REFIT)
-- for the capture world sim prediction knobs:
--   WSIM_CAPTURE_ENGAGED_PILLS (a pill already in range of our tank starts
--                               engaged: no first-sight tick, reload phase
--                               from the last shot, engine anger map)
--   WSIM_CAPTURE_SHELLS_IN_AIR (shells already flying at us add their hits)
--
-- Recorded cases (hvm17, combined-test 912724280):
--   g01 p0 brain t=25368-25490: enemy builder rebuilt pill #4 (124,108) two
--     squares from p0; every capture probe for #7 said dmg=0 while #4 shot
--     p0 from 25 to 5 armour.
--   g01 p1 brain t=39954: probe into_dmg=16, the real trip cost 20.
--   g04 p1 brain t=6355-6409: pill #2 died with its shells still flying;
--     the probes said 0 and p1 took five of them.
-- The C side is tested in WinBoloUnitTests (wsim_engaged_pill).
--
-- Run from this directory:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_wsim_capture_engaged.lua
-- =========================================================================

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

_G.OBJECT_TANK = _G.OBJECT_TANK or 0
_G.OBJECT_SHOT = _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 2

-- ── a. knobs ──────────────────────────────────────────────────────────────
print("a. knobs")
check("WSIM_CAPTURE_ENGAGED_PILLS on (HELM)", C.WSIM_CAPTURE_ENGAGED_PILLS == true)
check("WSIM_CAPTURE_SHELLS_IN_AIR on (HELM)", C.WSIM_CAPTURE_SHELLS_IN_AIR == true)
for _, p in ipairs({ "keel", "mast" }) do
  local t = C.PRESETS[p]
  check(p .. ": both off", t.WSIM_CAPTURE_ENGAGED_PILLS == false and t.WSIM_CAPTURE_SHELLS_IN_AIR == false, p)
end

-- ── b. snapshot engaged arg ───────────────────────────────────────────────
print("b. snapshot: engaged pills")
-- g01 p0 at brain t=25390: tank (124,110), pill #4 (124,108) two squares
-- away, pill #9 far off (140,90).
local WORLD = { pills = {
  [4] = { mx = 124, my = 108, health = 15, owner = "hostile", anger = 0 },
  [5] = { mx = 121, my = 110, health = 15, owner = "hostile", anger = 0 },   -- in range, quiet
  [9] = { mx = 140, my = 90,  health = 15, owner = "hostile", anger = 0 },
  [7] = { mx = 126, my = 111, health = 0,  owner = "neutral" },
} }
local INFO = { tankx = 124 * 256 + 128, tanky = 110 * 256 + 128, direction = 0, speed = 0,
               player_number = 0, armour = 20, objects = {},
               rules = { tank_accel_rate = 1, tank_decel_rate = 1, tank_min_move = 1 } }
local function engaged_of(id)
  for _, c in ipairs(CALLS) do
    if c[1] == "add_pill" and c[7] == id then return c[8] end
  end
  return "absent"
end
local function bump_of(id)
  for _, c in ipairs(CALLS) do
    if c[1] == "add_pill" and c[7] == id then return c[9], c[10] end
  end
  return "absent"
end
-- note_pill_fire: #4's shell one square north of us, flying south (dir 128).
local perception = require("perception")
local NOW = 1000
wsim.fire_seen = {}
local INFO_SHOT = {}
for k, v in pairs(INFO) do INFO_SHOT[k] = v end
INFO_SHOT.objects = { { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = INFO.tankx, y = INFO.tanky - 256,
                        direction = 128 } }
local n_st = wsim.note_pill_fire(WORLD, INFO_SHOT, NOW, require("danger"), perception.shell_source_class)
-- The shell is one square (256 WU) from #4's centre: 256 / SHELL_SPEED 32 =
-- 8 brain ticks of flight, so the shot was at NOW - 8.
local FLIGHT = math.floor(256 / (C.SHELL_SPEED or 32))
check("note_pill_fire: #4 stamped at the shot's tick (NOW - flight)",
      wsim.fire_seen[4] == NOW - FLIGHT and n_st == 1, wsim.fire_seen[4])
check("note_pill_fire: quiet #5 not stamped", wsim.fire_seen[5] == nil)
check("note_pill_fire: no shells, no stamp",
      wsim.note_pill_fire(WORLD, INFO, NOW + 1, require("danger"), perception.shell_source_class) == 0)
-- An older shell (further from the pill, so shot earlier) keeps the newest stamp.
local INFO_OLD = {}
for k, v in pairs(INFO) do INFO_OLD[k] = v end
INFO_OLD.objects = { { type = OBJECT_SHOT, info = OBJECT_HOSTILE, x = INFO.tankx, y = INFO.tanky - 64,
                       direction = 128 } }
wsim.note_pill_fire(WORLD, INFO_OLD, NOW + 1, require("danger"), perception.shell_source_class)
check("note_pill_fire: an older shot keeps the newer stamp", wsim.fire_seen[4] == NOW - FLIGHT,
      wsim.fire_seen[4])
CALLS = {}
wsim.set_capture_engaged(true, NOW + 50)
wsim.snapshot(WORLD, INFO, { 125, 110 }, nil)
wsim.set_capture_engaged(false)
check("on: #4 engaged, arg 7 = brain ticks since its shot (50 + flight)",
      engaged_of(4) == 50 + FLIGHT, engaged_of(4))
check("on: #5 in range but quiet is not", engaged_of(5) == false, engaged_of(5))
check("on: #9 out of range is not", engaged_of(9) == false, engaged_of(9))
check("on: dead #7 is not a sim pill", engaged_of(7) == "absent", engaged_of(7))
check("on: last_engaged = 1", wsim.last_engaged == 1, wsim.last_engaged)
check("on: every sim pill gets the engine anger rule (arg 8 = 0 hits when calm)",
      bump_of(4) == 0 and bump_of(5) == 0 and bump_of(9) == 0, bump_of(9))
-- anger_steps: two hits (anger 0.6666 at the last hit), 290 ticks ago ->
-- anger now 0.6666 - 290 / PILL_ANGER_DECAY; steps 2, since 290.
do
  local now = 5000
  local pm = { anger = 2 * C.PILL_ANGER_BUMP - 290 / C.PILL_ANGER_DECAY, last_hit_tick = now - 290 }
  local st, since = wsim.anger_steps(pm, now)
  check("anger_steps: 2 hits 290 ticks ago", st == 2 and since == 290, tostring(st) .. "/" .. tostring(since))
  st = wsim.anger_steps({ anger = C.PILL_ANGER_BUMP, last_hit_tick = now }, now)
  check("anger_steps: 1 hit now", st == 1, st)
  st = wsim.anger_steps({ anger = 1.0, last_hit_tick = now - 10 }, now)
  check("anger_steps: saturated anger = 3 hits", st == 3, st)
  st, since = wsim.anger_steps({ anger = 0, last_hit_tick = now - 10 }, now)
  check("anger_steps: calm = 0 hits", st == 0 and since == 0, st)
  -- The arena wsimcap_on case: anger 0.579 at t=316 -> 2 hits.
  st = wsim.anger_steps({ anger = 0.579, last_hit_tick = 25 }, 316)
  check("anger_steps: anger 0.579, last hit t=25, now 316 -> 2 hits", st == 2, st)
  -- The snapshot passes them as args 8 and 9.
  WORLD.pills[4].anger, WORLD.pills[4].last_hit_tick = pm.anger, now - 290
  CALLS = {}
  wsim.set_capture_engaged(true, now)
  wsim.snapshot(WORLD, INFO, { 125, 110 }, nil)
  wsim.set_capture_engaged(false)
  local a8, a9 = bump_of(4)
  check("snapshot: angry #4 -> args 8, 9 = 2, 290", a8 == 2 and a9 == 290, tostring(a8) .. "/" .. tostring(a9))
  WORLD.pills[4].anger, WORLD.pills[4].last_hit_tick = 0, nil
end
-- The phase case: the last shot 10 brain ticks ago -> arg 7 = 10. The C sim
-- (wsim_engaged_pill) then fires its first shot at interval - 10.
CALLS = {}
wsim.set_capture_engaged(true, NOW - FLIGHT + 10)
wsim.snapshot(WORLD, INFO, { 125, 110 }, nil)
wsim.set_capture_engaged(false)
check("phase: last shot 10 ticks ago -> since = 10", engaged_of(4) == 10, engaged_of(4))
CALLS = {}
wsim.set_capture_engaged(true, NOW - FLIGHT + (C.WSIM_CAPTURE_ENGAGED_WINDOW or 100))
wsim.snapshot(WORLD, INFO, { 125, 110 }, nil)
wsim.set_capture_engaged(false)
check("on: stamp at the window edge is engaged", engaged_of(4) == (C.WSIM_CAPTURE_ENGAGED_WINDOW or 100),
      engaged_of(4))
CALLS = {}
wsim.set_capture_engaged(true, NOW - FLIGHT + (C.WSIM_CAPTURE_ENGAGED_WINDOW or 100) + 1)
wsim.snapshot(WORLD, INFO, { 125, 110 }, nil)
wsim.set_capture_engaged(false)
check("on: stale stamp (window + 1) is not engaged", engaged_of(4) == false, engaged_of(4))
CALLS = {}
wsim.snapshot(WORLD, INFO, { 125, 110 }, nil)
check("flag off: #4 not engaged", engaged_of(4) == false, engaged_of(4))
check("flag off: no anger rule args (the old linear map)", bump_of(4) == nil, bump_of(4))
check("flag off: last_engaged = 0", wsim.last_engaged == 0, wsim.last_engaged)
check("range edge: 8 squares is in (inclusive)", wsim.pill_covers_tank(124, 118, INFO) == true)
check("range edge: 8 squares + 1 WU is out",
      wsim.pill_covers_tank(124, 118, { tankx = INFO.tankx, tanky = INFO.tanky - 1 }) == false)

-- ── c. shells in the air ──────────────────────────────────────────────────
print("c. shells_in_air_damage")
local danger = require("danger")
local TX, TY = INFO.tankx, INFO.tanky
local function shot(dx, dy, dir, info)
  return { type = OBJECT_SHOT, info = info or OBJECT_NEUTRAL, x = TX + dx, y = TY + dy, direction = dir }
end
-- g04 p1: shells from a dead pill to the north, flying south at us.
INFO.objects = { shot(0, -3 * 256, 128), shot(20, -5 * 256, 128) }
local add, hits = wsim.shells_in_air_damage(INFO, danger)
check("two neutral shells flying at us: 2 hits, 10 damage", hits == 2 and add == 10, add)
INFO.objects = { shot(0, -3 * 256, 0) }
add, hits = wsim.shells_in_air_damage(INFO, danger)
check("a shell flying away: 0", hits == 0 and add == 0, add)
INFO.objects = { shot(0, -3 * 256, 128, 0) }
add = wsim.shells_in_air_damage(INFO, danger)
check("our own shell: 0", add == 0, add)
INFO.objects = { shot(6 * 256, -3 * 256, 128) }
add = wsim.shells_in_air_damage(INFO, danger)
check("a shell passing 6 squares wide: 0", add == 0, add)

-- ── d. capture_add_shells_in_air ──────────────────────────────────────────
print("d. capture_add_shells_in_air")
local threat = require("threat")
local cpf = require("cpathfinder")
threat.coverage_at = function() return 0 end
local G = require("goals")
INFO.objects = { shot(0, -3 * 256, 128), shot(20, -5 * 256, 128) }
local r = { damage = 0, armour = 20, killed = false }
add, hits = G.capture_add_shells_in_air(r, INFO)
check("on: r.damage 0 -> 10, armour 20 -> 10", r.damage == 10 and r.armour == 10 and not r.killed
      and add == 10 and hits == 2, r.damage)
r = { damage = 5, armour = 5, killed = false }
G.capture_add_shells_in_air(r, INFO)
check("on: armour 5 - 10 <= 0 is killed", r.killed == true and r.damage == 15, r.armour)
C.WSIM_CAPTURE_SHELLS_IN_AIR = false
r = { damage = 0, armour = 20, killed = false }
add = G.capture_add_shells_in_air(r, INFO)
check("off: no change", add == 0 and r.damage == 0 and r.armour == 20, r.damage)
C.WSIM_CAPTURE_SHELLS_IN_AIR = true

-- ── e. goal pool sim ──────────────────────────────────────────────────────
print("e. wsim_evaluate_goal")
local seen = {}
cpf.dijkstra_trace_path = function() return { 124,110, 125,110, 126,111 } end
local real_snapshot = wsim.snapshot
wsim.snapshot = function(_, _, path) seen.path = path; seen.engaged = wsim.capture_engaged end
wsim.set_dwell = function() end
wsim.set_exit_start = function() end
wsim.set_capture_motion = function() end
wsim.run = function() return { damage = 0, ticks = 20, armour = 20, killed = false, arrival = 20 } end
local goal = { kind = "capture_pill", mx = 126, my = 111 }
local extra, killed, desc = G._wsim_evaluate_goal(goal, WORLD, INFO)
check("on: snapshot taken with engaged on", seen.engaged == true, seen.engaged)
check("on: engaged off after the snapshot", wsim.capture_engaged == false, wsim.capture_engaged)
check("on: price = (0 + 10 shells) x 2 x W", extra == 10 * 2 * C.WSIM_DAMAGE_COST_WEIGHT, extra)
check("on: desc names the shells", (desc or ""):find("air_shells=2%(%+10%)") ~= nil, desc)
C.WSIM_CAPTURE_ENGAGED_PILLS = false
C.WSIM_CAPTURE_SHELLS_IN_AIR = false
extra, killed, desc = G._wsim_evaluate_goal(goal, WORLD, INFO)
check("off: snapshot not engaged", seen.engaged == false, seen.engaged)
check("off: price 0", extra == 0, extra)
C.WSIM_CAPTURE_ENGAGED_PILLS = true
C.WSIM_CAPTURE_SHELLS_IN_AIR = true
goal.kind = "capture_base"
seen = {}
extra = G._wsim_evaluate_goal(goal, WORLD, INFO)
check("capture_base: not engaged, no shells", seen.engaged == false and extra == 0, extra)
goal.kind = "capture_pill"

-- ── f. capture probe ──────────────────────────────────────────────────────
print("f. capture probe")
if G._capture_route_probe then
  cpf.set_config = function() end
  cpf.cost_to_astar = function() return 2 end
  cpf.trace_last_search = function() return { 124,110, 125,110 } end
  cpf.cheapest_adjacent_dij = function() return 1, 125, 110 end
  cpf.dijkstra_cost_at = function() return 1e30 end
  cpf.smart_cost = function() return 3 end
  threat.at = function() return 0 end
  threat.pill_contrib = nil
  threat.last_rebuild_tick = 0
  C.CAPTURE_ROUTE_DIRECT = true
  C.WSIM_ENABLED = true
  local PILL = WORLD.pills[7]
  local function probe()
    seen = {}
    local st0 = { tick = 6356, _capacity_tier = 10, perc = { enemy_tanks = {} } }
    G._capture_route_probe(st0, WORLD, INFO, PILL, 7, 124, 110)
    local ent
    for _, e in pairs(st0.capture_route or {}) do ent = e end
    return ent
  end
  local ent = probe()
  check("on: probe snapshot engaged", seen.engaged == true, seen.engaged)
  check("on: trip-in damage 0 + 10 shells = 10", ent and ent.into_dmg == 10, ent and ent.into_dmg)
  C.WSIM_CAPTURE_ENGAGED_PILLS = false
  C.WSIM_CAPTURE_SHELLS_IN_AIR = false
  ent = probe()
  check("off: not engaged, trip-in damage 0", seen.engaged == false and ent and ent.into_dmg == 0,
        ent and ent.into_dmg)
  C.WSIM_CAPTURE_ENGAGED_PILLS = true
  C.WSIM_CAPTURE_SHELLS_IN_AIR = true
else
  check("goals._capture_route_probe exists", false, nil)
end
wsim.snapshot = real_snapshot

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
