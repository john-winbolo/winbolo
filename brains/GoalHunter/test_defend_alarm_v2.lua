-- =========================================================================
-- test_defend_alarm_v2.lua -- standalone unit tests (2026-12-06) for
-- C.DEFEND_ALARM_V2 (constants.lua, defend_alarm_v2.lua), from Chew Toy 3
-- Corners bot0 t=30826. Our pill #10 at (130,112):
--   * p3 at (121,114) facing 3: d 9.2, off 10.0 deg, limit 40.5 deg -> aims;
--   * p2 at (122,111) facing 1: off 74.6 deg, limit 45.2 deg -> no aim.
-- Covers: the aim test (and the north 0/360 wrap), the hold / off streaks
-- (per pill and tank id, across update gaps), condition 1 + the LOW / FULL
-- level and its cost add (+50, +25 with 2 tanks), the LGM path, the
-- PLACE_ALARM_SUPPORT gate, the knob, the presets and C_NAMES.
-- No engine. The LOW switch / commitment half is in
-- test_defend_uncovered_no_hyst.lua (section 3).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_defend_alarm_v2.lua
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
_G.KIND_NORMAL = 0

local C   = require("constants")
local U   = require("util")
local cpf = require("cpathfinder")
local threat = require("threat")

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
local function near(a, b, tol) return a and math.abs(a - b) <= (tol or 0.05) end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("DEFEND_ALARM_V2 default true", C.DEFEND_ALARM_V2 == true)
check("keel DEFEND_ALARM_V2 = false", C.PRESETS.keel.DEFEND_ALARM_V2 == false)
check("mast DEFEND_ALARM_V2 = false", C.PRESETS.mast.DEFEND_ALARM_V2 == false)
check("AIM_TILES 10", C.DEFEND_ALARM_V2_AIM_TILES == 10)
check("AIM_RADIUS 4.5", C.DEFEND_ALARM_V2_AIM_RADIUS == 4.5)
check("AIM_HALF_DEG 11.25", C.DEFEND_ALARM_V2_AIM_HALF_DEG == 11.25)
check("AIM_HOLD_TICKS 50", C.DEFEND_ALARM_V2_AIM_HOLD_TICKS == 50)
check("AIM_OFF_TICKS 50", C.DEFEND_ALARM_V2_AIM_OFF_TICKS == 50)
check("NO_HIT_COST 50", C.DEFEND_ALARM_V2_NO_HIT_COST == 50)
check("NO_HIT_COST_MULTI 25", C.DEFEND_ALARM_V2_NO_HIT_COST_MULTI == 25)
check("LOW_SWITCH_MULT 0.5", C.DEFEND_ALARM_V2_LOW_SWITCH_MULT == 0.5)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_ALARM_V2", seen.DEFEND_ALARM_V2)
end

local DV = require("defend_alarm_v2")

-- ── 1. aim test ──────────────────────────────────────────────────────────
print("1. aim test")
do
  local hit, d, off, lim = DV.aim_hit(121, 114, 3, 130, 112, 4.5, 11.25)
  check("p3 (121,114) dir 3 -> pill (130,112): hit", hit == true)
  check("  d 9.22", near(d, 9.22, 0.01), d)
  check("  off 10.0 deg", near(off, 10.0, 0.05), off)
  check("  limit 40.5 deg (11.25 + asin(4.5/9.22))", near(lim, 40.47, 0.05), lim)
  hit, d, off, lim = DV.aim_hit(122, 111, 1, 130, 112, 4.5, 11.25)
  check("p2 (122,111) dir 1 -> pill: miss", hit == false)
  check("  off 74.6 deg", near(off, 74.6, 0.05), off)
  check("  limit 45.2 deg", near(lim, 45.2, 0.05), lim)
  -- North wrap: pill 10 north and 1 east of the tank (phi 5.7 deg).
  hit, d, off = DV.aim_hit(100, 110, 15, 101, 100, 4.5, 11.25)
  check("wrap: dir 15 (337.5) -> phi 5.7: off 28.2, hit", hit == true and near(off, 28.21, 0.05), off)
  hit, d, off = DV.aim_hit(100, 110, 0, 101, 100, 4.5, 11.25)
  check("wrap: dir 0 -> off 5.7, hit", hit == true and near(off, 5.71, 0.05), off)
  hit, d, off = DV.aim_hit(100, 110, 1, 99, 100, 4.5, 11.25)
  check("wrap: phi -5.7 (354.3), dir 1 (22.5) -> off 28.2, hit", hit == true and near(off, 28.21, 0.05), off)
  hit = DV.aim_hit(100, 110, 4, 101, 100, 4.5, 11.25)
  check("wrap: dir 4 (east) -> miss", hit == false)
  hit, d = DV.aim_hit(128, 112, 8, 130, 112, 4.5, 11.25)
  check("inside the 4.5 circle: hit whatever the facing", hit == true and near(d, 2, 0.001))
end

-- ── Fixture ──────────────────────────────────────────────────────────────
local PID, PMX, PMY = 10, 130, 112
local TMX, TMY = 100, 128          -- our tank: 34 tiles off (condition 3 holds)
local NOW = 30826
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end

local function tank(id, mx, my, dir)
  return { id = id, mx = mx, my = my, dist = 20, obj = { idnum = id, direction = dir } }
end
local function world(hit)
  return { pills = {
             [PID] = { owner = "friendly", mx = PMX, my = PMY, health = 12, last_seen = NOW,
                       _alarm_hits = hit and { { t = NOW - 10, src = "tank" } } or nil },
           },
           bases = {}, tanks = {}, pill_at = {}, base_at = {} }
end
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 0, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x1 }
end
-- Run the per-tick streak update from t0 to t1 (step) with `tanks(t)`.
local function drive(st, w, t0, t1, tanks, step)
  for t = t0, t1, step or 1 do
    st.tick = t
    st.perc = st.perc or {}
    st.perc.enemy_tanks = tanks(t)
    DV.tick(st, w, t)
  end
end

local G = require("goals")
C.DEFEND_ALARM_MODE = true

-- ── 2. streaks ───────────────────────────────────────────────────────────
print("2. hold / off streaks")
do
  local w = world()
  local st = { perc = {} }
  local p3 = function() return { tank(3, 121, 114, 3) } end
  drive(st, w, 1000, 1049, p3)
  check("49 ticks of aim: not held", #DV.passing(st, PID, 1049) == 0)
  drive(st, w, 1050, 1050, p3)
  local l = DV.passing(st, PID, 1050)
  check("50 ticks of aim: p3 passes", #l == 1 and l[1].id == 3 and l[1].held == 50, l[1] and l[1].held)
  -- p3 turns away (dir 8 = south) at 1051..: kept 50 ticks after 1050.
  local away = function() return { tank(3, 121, 114, 8) } end
  drive(st, w, 1051, 1100, away)
  l = DV.passing(st, PID, 1100)
  check("off 50 ticks after the aim: still passes", #l == 1 and l[1].off_age == 50,
        l[1] and l[1].off_age)
  drive(st, w, 1101, 1101, away)
  check("off 51 ticks: gone", #DV.passing(st, PID, 1101) == 0)
  -- Out of view counts as off too.
  st = { perc = {} }
  drive(st, w, 2000, 2050, p3)
  drive(st, w, 2051, 2100, function() return {} end)
  check("out of view, 50 ticks after: still passes", #DV.passing(st, PID, 2100) == 1)
  drive(st, w, 2101, 2101, function() return {} end)
  check("out of view, 51 ticks after: gone", #DV.passing(st, PID, 2101) == 0)
  -- Replan gaps: updates every 10 ticks continue the run.
  st = { perc = {} }
  drive(st, w, 3000, 3040, p3, 10)
  check("gaps: 40 ticks: not held", #DV.passing(st, PID, 3040) == 0)
  drive(st, w, 3050, 3050, p3)
  check("gaps: 50 ticks (updates 10 apart): held", #DV.passing(st, PID, 3050) == 1)
  -- One update without the aim breaks the run.
  st = { perc = {} }
  drive(st, w, 4000, 4030, p3)
  drive(st, w, 4031, 4031, away)
  drive(st, w, 4032, 4081, p3)
  check("break at 4031: 49 ticks since, not held", #DV.passing(st, PID, 4081) == 0)
  drive(st, w, 4082, 4082, p3)
  check("   50 ticks since: held", #DV.passing(st, PID, 4082) == 1)
  -- Another tank id does not continue the run.
  st = { perc = {} }
  drive(st, w, 5000, 5030, p3)
  drive(st, w, 5031, 5060, function() return { tank(7, 121, 114, 3) } end)
  check("id change at 5031: p7 29 ticks, p3 gone: none", #DV.passing(st, PID, 5060) == 0)
  -- p2's facing misses; out of range 10 misses.
  st = { perc = {} }
  drive(st, w, 6000, 6060, function() return { tank(2, 122, 111, 1) } end)
  check("p2 (dir 1) 60 ticks: never passes", #DV.passing(st, PID, 6060) == 0)
  st = { perc = {} }
  drive(st, w, 6000, 6060, function() return { tank(4, 130, 123, 0) } end)  -- d 11, facing the pill
  check("tank 11 tiles off facing the pill: never passes", #DV.passing(st, PID, 6060) == 0)
  st = { perc = {} }
  drive(st, w, 6000, 6060, function() return { tank(4, 130, 122, 0) } end)  -- d 10
  check("tank 10 tiles off facing the pill: passes", #DV.passing(st, PID, 6060) == 1)
end

-- ── 3. condition 1 + level ───────────────────────────────────────────────
print("3. alarm status: LOW / FULL")
local function status(hit, tanks, hold)
  local w = world(hit)
  local st = { perc = {}, phase = "middle", cost_cache = {} }
  drive(st, w, NOW - (hold or 60), NOW, tanks)
  local on, why, key, a = G.defend_alarm_status(st, w, info(), w.pills[PID], NOW, TMX, TMY)
  return on, why, key, a, st, w
end
local P3 = function() return { tank(3, 121, 114, 3) } end
do
  local on, why, key, a = status(false, P3)
  check("p3 aims 60t, no hit: alarm ON", on == true, why)
  check("  level LOW, +50", a.level == "low" and a.v2_add == 50, a.level)
  check("  enemy = p3", a.enemy and a.enemy.id == 3)
  check("  label", DV.label(a) == "LOW aim p3 60t +50", DV.label(a))
  on, why, key, a = status(true, P3)
  check("p3 aims 60t, hit: alarm ON, FULL, no add", on == true and a.level == "full" and a.v2_add == nil,
        a.level)
  on, why, key, a = status(false, P3, 40)
  check("p3 aims 40t: alarm OFF no_enemy_near", on == false and key == "no_enemy_near", key)
  on, why, key, a = status(true, function() return { tank(2, 122, 111, 1) } end)
  check("p2 (no aim) + hit: alarm OFF no_enemy_near", on == false and key == "no_enemy_near", key)
  on, why, key, a = status(false, function()
    return { tank(3, 121, 114, 3), tank(5, 136, 106, 10) } end)
  check("p3 + p5 aim, no hit: LOW, +25 (2 tanks)", on == true and a.level == "low"
        and a.v2_add == 25 and a.aim_n == 2, a.v2_add)
  check("  representative = nearer tank p5 (d 8.5 vs 9.2)", a.enemy and a.enemy.id == 5,
        a.enemy and a.enemy.id)
  -- LGM path unchanged: no tank, hostile LGM within 5 -> FULL (lgm trigger).
  do
    local w = world(false)
    local st = { tick = NOW, perc = { enemy_tanks = {}, enemy_lgms = { { mx = 132, my = 112 } } } }
    on, why, key, a = G.defend_alarm_status(st, w, info(), w.pills[PID], NOW, TMX, TMY)
    check("LGM within 5, no tank: alarm ON, FULL", on == true and a.level == "full"
          and a.trig_lgm ~= nil, why)
  end
  -- Knob off: the old ring-11 test; no hit = no_trigger reject.
  C.DEFEND_ALARM_V2 = false
  on, why, key, a = status(false, P3)
  check("knob off: p3 in ring 11, no hit: OFF no_trigger", on == false and key ~= "no_enemy"
        and key ~= "no_enemy_near" and a.level == nil, key)
  on, why, key, a = status(true, function() return { tank(2, 122, 111, 1) } end)
  check("knob off: p2 (no aim) in ring 11 + hit: ON, no level", on == true and a.level == nil, why)
  C.DEFEND_ALARM_V2 = true
end

-- ── 4. pool row: cost add, goal level, logs ──────────────────────────────
print("4. defend pool row")
local function replan(hit, tanks, no_hit_cost)
  local w = world(hit)
  local st = { perc = {}, phase = "middle", cost_cache = {} }
  drive(st, w, NOW - 60, NOW, tanks)
  local s = C.DEFEND_ALARM_V2_NO_HIT_COST
  if no_hit_cost then C.DEFEND_ALARM_V2_NO_HIT_COST = no_hit_cost end
  LOG = {}
  _G.BRAIN_DEBUG_MODE = true
  local ok, d = pcall(G._eval_defend_pill, st, w, info(), TMX, TMY, false, 40)
  _G.BRAIN_DEBUG_MODE = nil
  C.DEFEND_ALARM_V2_NO_HIT_COST = s
  if not ok then print("    defend error: " .. tostring(d)); d = nil end
  return d, st
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat, 1, true) then return s end end
  return nil
end
do
  local d, st = replan(false, P3)
  check("LOW: defend row for #10", d and d.goal.target_id == PID)
  check("  goal.alarm_level low", d and d.goal.alarm_level == "low", d and d.goal.alarm_level)
  local l = logged("DEFEND_ALARM_ON") or ""
  if HAS_PRINT2 then
    check("  DEFEND_ALARM_ON says net{150 = 100 - 0x10 + low 50} level=LOW aim=p3/60t/off0t n_aim=1 low_add=50",
          l:find("net{150 = 100 - 0x10 + low 50}", 1, true) ~= nil
          and l:find("level=LOW aim=p3/60t/off0t n_aim=1 low_add=50", 1, true) ~= nil, l)
  end
  check("  stash _alarm_lvl[10] = low", st._alarm_lvl and st._alarm_lvl[PID] == "low")
  check("  REPOSITION_HANDOFF stash has #10 (LOW counts)",
        st._alarm_sup and st._alarm_sup.list[1] and st._alarm_sup.list[1].id == PID)
  local d0 = replan(false, P3, 0)
  check("  cost - cost(NO_HIT_COST 0) = 50", d and d0 and near(d.cost - d0.cost, 50, 0.01),
        d and d0 and (d.cost - d0.cost))
  d = replan(true, P3)
  check("FULL: goal.alarm_level full", d and d.goal.alarm_level == "full")
  l = logged("DEFEND_ALARM_ON") or ""
  if HAS_PRINT2 then
    check("  log level=FULL low_add=0", l:find("level=FULL", 1, true) ~= nil and l:find("low_add=0", 1, true) ~= nil, l)
  end
  -- Knob off: no level on the goal, no level in the log.
  C.DEFEND_ALARM_V2 = false
  d = replan(true, P3)
  check("knob off: goal.alarm_level nil", d and d.goal.alarm_level == nil)
  l = logged("DEFEND_ALARM_ON") or ""
  if HAS_PRINT2 then
    check("knob off: no level token", l ~= "" and l:find("level=", 1, true) == nil, l)
  end
  C.DEFEND_ALARM_V2 = true
end

-- ── 5. PLACE_ALARM_SUPPORT is off while v2 is on ─────────────────────────
print("5. PLACE_ALARM_SUPPORT gate")
do
  local src = io.open("goals.lua"):read("*a")
  local n = 0
  for _ in src:gmatch("%(C%.PLACE_ALARM_SUPPORT and not C%.DEFEND_ALARM_V2%)") do n = n + 1 end
  check("goals.lua: 6 gated reads", n == 6, n)
  local isrc = io.open("init.lua"):read("*a")
  check("init.lua: als broadcast gated",
        isrc:find("(C.PLACE_ALARM_SUPPORT and not C.DEFEND_ALARM_V2) and state.goal.kind", 1, true) ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
