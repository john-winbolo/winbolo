-- =========================================================================
-- test_defend_stay_spot.lua -- standalone unit tests (2026-12-10) for
-- C.DEFEND_STAY_SPOT (goals.lua M.defend_stay_spot).
--
-- Game g066_defend_13_final p1: the defend_pill nav drove onto the pill's
-- own square, beside enemy pill #10, and the bot died in its fire.  New rule
-- (HELM), goal + distance only: while the goal is defend_pill and we are
-- inside DEFEND_ARRIVE_RADIUS of the pill, the nav target is a stay spot:
-- our own square when no enemy pill reaches it, else the nearest reachable
-- square within the radius that no enemy pill reaches.  None: the old
-- target.  The alarm and its holds never change the nav (part g).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_defend_stay_spot.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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
local U   = require("util")
local G   = require("goals")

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

-- Open grass everywhere; WALLS = set of "x,y" squares that are buildings.
local WALLS = {}
U.in_map = function() return true end
U.ttype = function(mx, my)
  if WALLS[mx .. "," .. my] then return C.T_BUILDING end
  return C.T_GRASS
end
-- Travel: reachable unless listed in UNREACH.
local UNREACH = {}
local n_travel = 0
G.tc_travel = function(_, _, cx, cy)
  n_travel = n_travel + 1
  if UNREACH[cx .. "," .. cy] then return 1e30 end
  return 10
end

-- g066 layout: our pill #13 at (122,131), enemy pill #10 at (121,132).
local PMX, PMY = 122, 131
local function world(red)
  local w = { pills = { [13] = { owner = "friendly", mx = PMX, my = PMY, health = 15 } } }
  if red then w.pills[10] = { owner = "hostile", mx = 121, my = 132, health = 15 } end
  return w
end
local function info(mx, my)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128, armour = 25,
           shells = 20, trees = 0, mines = 0, inboat = false }
end
local R9 = C.PILL_RANGE_MAP or 9
local function red_reaches(mx, my) return U.edist(mx, my, 121, 132) <= R9 end

print("0. knobs")
check("HELM DEFEND_STAY_SPOT = true", C.DEFEND_STAY_SPOT == true)
check("mast DEFEND_STAY_SPOT = false", C.PRESETS.mast.DEFEND_STAY_SPOT == false)
check("keel DEFEND_STAY_SPOT = false", C.PRESETS.keel.DEFEND_STAY_SPOT == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_STAY_SPOT", seen.DEFEND_STAY_SPOT)
end

print("a. no enemy pill reaches our square: stay here")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(false)
  local mx, my, why = G.defend_stay_spot({}, w, info(123, 132), goal, w.pills[13], 100)
  check("spot = our square (123,132)", mx == 123 and my == 132, tostring(mx) .. "," .. tostring(my))
  check("  why here_safe", why == "here_safe", why)
end

print("b. g066: enemy #10 reaches our square: nearest safe square")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  n_travel = 0
  local mx, my, why = G.defend_stay_spot({}, w, info(123, 132), goal, w.pills[13], 100)
  check("a spot is found", mx ~= nil, why)
  check("  not the pill square", not (mx == PMX and my == PMY))
  check("  no enemy pill reaches it", mx and not red_reaches(mx, my), mx and U.edist(mx, my, 121, 132))
  check("  inside DEFEND_ARRIVE_RADIUS", mx and U.edist(mx, my, PMX, PMY) <= C.DEFEND_ARRIVE_RADIUS)
  check("  why names pill #10", why and why:find("#10", 1, true) ~= nil, why)
  -- Nearest: no safe square in the radius is closer to us.
  local best = math.huge
  for dy = -10, 10 do for dx = -10, 10 do
    local x, y = PMX + dx, PMY + dy
    if dx * dx + dy * dy <= 100 and not red_reaches(x, y) then
      best = math.min(best, U.edist(123, 132, x, y))
    end
  end end
  check("  nearest safe square", mx and math.abs(U.edist(123, 132, mx, my) - best) < 1e-9,
        mx and U.edist(123, 132, mx, my))
  check("  one travel search", n_travel == 1, n_travel)
  -- Sticky: the next tick keeps the same spot, no new search.
  n_travel = 0
  local mx2, my2 = G.defend_stay_spot({}, w, info(124, 132), goal, w.pills[13], 101)
  check("  kept next tick", mx2 == mx and my2 == my)
  check("  no new search", n_travel == 0, n_travel)
  -- A wall on the kept spot: picked again.
  WALLS[mx .. "," .. my] = true
  local mx3, my3 = G.defend_stay_spot({}, w, info(124, 132), goal, w.pills[13], 102)
  check("  wall on kept spot: new spot", mx3 and not (mx3 == mx and my3 == my))
  WALLS = {}
end

print("c. unreachable squares are skipped")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  local mx0, my0 = G.defend_stay_spot({}, w, info(123, 132), { }, w.pills[13], 100)
  UNREACH[mx0 .. "," .. my0] = true
  local mx, my = G.defend_stay_spot({}, w, info(123, 132), goal, w.pills[13], 100)
  check("first choice unreachable: another spot", mx and not (mx == mx0 and my == my0))
  UNREACH = {}
end

print("d. no safe square: nil (old target)")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  -- Enemy pills all around: nothing within the radius is out of range.
  local id = 20
  for _, o in ipairs({ { 0, 0 }, { 8, 0 }, { -8, 0 }, { 0, 8 }, { 0, -8 },
                       { 7, 7 }, { -7, 7 }, { 7, -7 }, { -7, -7 } }) do
    w.pills[id] = { owner = "hostile", mx = PMX + o[1], my = PMY + o[2] + 1, health = 15 }
    id = id + 1
  end
  local mx, _, why = G.defend_stay_spot({}, w, info(123, 132), goal, w.pills[13], 100)
  check("no spot", mx == nil, mx)
  check("  why no_spot", why and why:find("no_spot", 1, true) ~= nil, why)
end

print("e. outside DEFEND_ARRIVE_RADIUS: nil (still travelling)")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  local mx, _, why = G.defend_stay_spot({}, w, info(140, 131), goal, w.pills[13], 100)
  check("no spot", mx == nil, mx)
  check("  why outside_radius", why == "outside_radius", why)
end

print("f. a dead or carried enemy pill does not count")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  w.pills[10].health = 0
  local mx, my, why = G.defend_stay_spot({}, w, info(123, 132), goal, w.pills[13], 100)
  check("dead #10: stay here", mx == 123 and my == 132 and why == "here_safe", why)
end

print("g. 9.1 squares, raw alarm ON: still the stay spot (no flip at the 9 ring)")
do
  local AS = require("ally_state")
  AS.init()
  C.DEFEND_ALARM_MODE = true
  C.DEFEND_ALARM_V2 = false
  local NOW = 40000
  local w = world(true)
  local p = w.pills[13]
  p.last_seen = NOW
  p._alarm_hits = { { t = NOW - 10, src = "tank" } }
  -- Our tank at (121,140): 9.06 squares from #13, outside MIN_DIST 9.
  local inf = info(121, 140)
  inf.player_number, inf.allies, inf.num_players = 0, 0x1, 2
  inf.objects, inf.carried_pills, inf.man_status = {}, 0, C.LGM_INTANK
  local st = { tick = NOW, goal = { kind = "defend_pill", target_id = 13,
                                    mx = PMX, my = PMY }, phase = "middle", cost_cache = {},
               perc = { enemy_tanks = { { id = 2, mx = 126, my = 131, dist = 4 } } } }
  local on, why = G._defend_alarm_status_raw(st, w, inf, p, NOW, 121, 140)
  check("raw alarm ON at 9.06 squares", on == true, why)
  local mx, my, swhy = G.defend_stay_spot(st, w, inf, st.goal, p, NOW)
  check("  stay spot given anyway", mx ~= nil, swhy)
  check("  not the pill square", mx and not (mx == PMX and my == PMY))
  check("  no enemy pill reaches it", mx and not red_reaches(mx, my))
  -- The helper never reads the alarm: same answer with the alarm OFF.
  p._alarm_hits = {}
  st.perc.enemy_tanks = {}
  st.goal._stay = nil
  local on2 = G._defend_alarm_status_raw(st, w, inf, p, NOW, 121, 140)
  local mx2, my2 = G.defend_stay_spot(st, w, inf, st.goal, p, NOW)
  check("raw alarm OFF: same spot", on2 == false and mx2 == mx and my2 == my)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
