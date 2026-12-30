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
_G.KEY_TURNLEFT, _G.KEY_TURNRIGHT = _G.KEY_TURNLEFT or 0x04, _G.KEY_TURNRIGHT or 0x08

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
  check("C_NAMES has DEFEND_STAY_ROAM_RADIUS", seen.DEFEND_STAY_ROAM_RADIUS)
end
check("HELM DEFEND_STAY_ROAM_RADIUS = 12", C.DEFEND_STAY_ROAM_RADIUS == 12)
check("mast/keel DEFEND_STAY_ROAM_RADIUS set",
      C.PRESETS.mast.DEFEND_STAY_ROAM_RADIUS == 12 and C.PRESETS.keel.DEFEND_STAY_ROAM_RADIUS == 12)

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

print("e. outside DEFEND_ARRIVE_RADIUS, not reached yet: a safe square inside the radius")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  local mx, my, why, from = G.defend_stay_spot({}, w, info(140, 131), goal, w.pills[13], 100)
  check("spot given", mx ~= nil, why)
  check("  not the pill square", mx and not (mx == PMX and my == PMY))
  check("  inside the radius", mx and U.edist(mx, my, PMX, PMY) <= C.DEFEND_ARRIVE_RADIUS,
        mx and U.edist(mx, my, PMX, PMY))
  check("  no enemy pill reaches it", mx and not red_reaches(mx, my))
  check("  nearest to us: on our side of the pill", mx and mx >= PMX + 9, mx)
  check("  from=out why=outside_radius", from == "out" and why == "outside_radius", tostring(from) .. " " .. tostring(why))
  check("  goal not marked reached", goal._stay_reached == nil)
end

print("e2. drift to 10.05 squares before reaching: a nudge back to a safe square <= 10")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  local mx, my, why, from = G.defend_stay_spot({}, w, info(123, 141), goal, w.pills[13], 100)
  check("spot given", mx ~= nil, why)
  check("  inside the radius", mx and U.edist(mx, my, PMX, PMY) <= 10, mx and U.edist(mx, my, PMX, PMY))
  check("  no enemy pill reaches it (not toward #10)", mx and not red_reaches(mx, my))
  check("  a short nudge (<= 1.5 squares)", mx and U.edist(mx, my, 123, 141) <= 1.5,
        mx and U.edist(mx, my, 123, 141))
  check("  from=out", from == "out", from)
end

print("e3. hysteresis: reached, drift to 11.5 = no change; past 12.2 = back inside 10")
do
  local goal = { kind = "defend_pill", target_id = 13 }
  local w = world(true)
  -- Reach: (122,141) is 10.0 from #13 and out of #10's reach.
  local mx, my, why, from = G.defend_stay_spot({}, w, info(122, 141), goal, w.pills[13], 100)
  check("reached at 10.0: here_safe, from=in", why == "here_safe" and from == "in", why)
  check("  goal marked reached", goal._stay_reached == true)
  -- Drift to (125,142): 11.40 squares.  No pull-back: own square kept.
  local m2, y2, why2, from2 = G.defend_stay_spot({}, w, info(125, 142), goal, w.pills[13], 110)
  check("11.4: from=roam", from2 == "roam", from2)
  check("  target is our own square (no pull-back)", m2 == 125 and y2 == 142, tostring(m2) .. "," .. tostring(y2))
  -- Sticky spot case: a red pill reaches our roam square; the kept spot holds.
  local g2 = { kind = "defend_pill", target_id = 13,
               _stay_reached = true,
               _stay = { mx = 122, my = 141, pmx = PMX, pmy = PMY, why = "x", lim = 10 } }
  local w2 = world(true)
  w2.pills[30] = { owner = "hostile", mx = 131, my = 146, health = 15 }
  local m3, y3, _, from3 = G.defend_stay_spot({}, w2, info(125, 142), g2, w2.pills[13], 110)
  check("11.4 in red, kept spot: no target change", m3 == 122 and y3 == 141 and from3 == "roam",
        tostring(m3) .. "," .. tostring(y3))
  -- Drift to (126,143): 12.65 squares.  Past ROAM: nearest safe square <= 10.
  local m4, y4, why4, from4 = G.defend_stay_spot({}, w, info(126, 143), goal, w.pills[13], 120)
  check("12.65: from=out", from4 == "out", from4)
  check("  target inside 10", m4 and U.edist(m4, y4, PMX, PMY) <= 10, m4 and U.edist(m4, y4, PMX, PMY))
  check("  target safe", m4 and not red_reaches(m4, y4))
  check("  why outside_radius", why4 == "outside_radius", why4)
  -- (124,143) is 12.17 squares: also past ROAM.
  local g3 = { kind = "defend_pill", target_id = 13, _stay_reached = true }
  local m5, y5, _, from5 = G.defend_stay_spot({}, w, info(124, 143), g3, w.pills[13], 120)
  check("12.17: from=out, target <= 10", from5 == "out" and m5 and U.edist(m5, y5, PMX, PMY) <= 10, from5)
end

print("e4. under fire from an enemy tank at the current spot: re-pick away from it")
do
  local w = world(false)
  local ET = { id = 2, mx = 124, my = 141, dist = 2 }
  local st = { tick = 200, perc = { under_fire = true, enemy_tanks = { ET } } }
  local goal = { kind = "defend_pill", target_id = 13, _stay_reached = true }
  local inf = info(122, 141)
  inf.objects = {}
  local mx, my, why, from = G.defend_stay_spot(st, w, inf, goal, w.pills[13], 200)
  check("new spot", mx ~= nil and not (mx == 122 and my == 141), tostring(mx) .. "," .. tostring(my))
  check("  why=under_fire", why == "under_fire", why)
  check("  within ROAM of the pill", mx and U.edist(mx, my, PMX, PMY) <= 12)
  check("  out of the tank's near range (> IMD_ODDS_NEAR_TILES)",
        mx and U.edist(mx, my, ET.mx, ET.my) > C.IMD_ODDS_NEAR_TILES, mx and U.edist(mx, my, ET.mx, ET.my))
  check("  not closer to the tank than we are", mx and U.edist(mx, my, ET.mx, ET.my) >= 2)
  -- Held while we travel (still under fire, not on it), no re-pick churn.
  local m2, y2, why2 = G.defend_stay_spot(st, w, info(122, 140), goal, w.pills[13], 201)
  check("  held on the way", m2 == mx and y2 == my and why2 == "under_fire", why2)
  -- Not under fire on the spot: the normal rule (own square safe).
  st.perc.under_fire = false
  local m3, y3, why3 = G.defend_stay_spot(st, w, info(mx, my), goal, w.pills[13], 230)
  check("  reached, calm: here_safe", m3 == mx and y3 == my and why3 == "here_safe", why3)
end

print("h. DEFEND_STAY_ASHORE: afloat, our boat square is no stay spot (allbot1218 seeded_repair)")
check("HELM DEFEND_STAY_ASHORE = true", C.DEFEND_STAY_ASHORE == true)
check("mast DEFEND_STAY_ASHORE = false", C.PRESETS.mast.DEFEND_STAY_ASHORE == false)
check("keel DEFEND_STAY_ASHORE = false", C.PRESETS.keel.DEFEND_STAY_ASHORE == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_STAY_ASHORE", seen.DEFEND_STAY_ASHORE)
end
do
  -- seeded_repair_A: tank in its boat on the deep-sea spawn (128,126), our
  -- pill (127,126) one square west, no enemy pill. Sea at (128,126) only.
  local old_tt = U.ttype
  U.ttype = function(mx, my)
    if mx == 128 and my == 126 then return C.T_DEEPSEA end
    return old_tt(mx, my)
  end
  local w = { pills = { [0] = { owner = "friendly", mx = 127, my = 126, health = 14 } } }
  local inf = info(128, 126)
  inf.inboat = true
  local goal = { kind = "defend_pill", target_id = 0 }
  local mx, my, why = G.defend_stay_spot({}, w, inf, goal, w.pills[0], 100)
  check("afloat: spot is not our boat square", mx ~= nil and not (mx == 128 and my == 126),
        tostring(mx) .. "," .. tostring(my))
  check("  why here_afloat", why == "here_afloat", why)
  check("  spot is land", mx and U.ttype(mx, my) == C.T_GRASS)
  check("  spot is next to us", mx and U.edist(mx, my, 128, 126) <= 1.5)
  -- Ashore on that square: here_safe again.
  local inf2 = info(mx or 0, my or 0)
  local goal2 = { kind = "defend_pill", target_id = 0 }
  local m2, y2, why2 = G.defend_stay_spot({}, w, inf2, goal2, w.pills[0], 101)
  check("  ashore: here_safe on that square", m2 == mx and y2 == my and why2 == "here_safe", why2)
  -- Knob off: the old rule, our boat square.
  C.DEFEND_STAY_ASHORE = false
  local goal3 = { kind = "defend_pill", target_id = 0 }
  local m3, y3, why3 = G.defend_stay_spot({}, w, inf, goal3, w.pills[0], 102)
  check("knob off: our boat square, here_safe", m3 == 128 and y3 == 126 and why3 == "here_safe", why3)
  C.DEFEND_STAY_ASHORE = true
  U.ttype = old_tt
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

print("g2. DEFEND_DEAD_GUARD_CLOSE: a dead pill is guarded from inside gun range")
do
  check("HELM true, 7 tiles", C.DEFEND_DEAD_GUARD_CLOSE == true and C.DEFEND_DEAD_GUARD_TILES == 7)
  check("mast / keel false", C.PRESETS.mast.DEFEND_DEAD_GUARD_CLOSE == false
        and C.PRESETS.keel.DEFEND_DEAD_GUARD_CLOSE == false)
  local w = world(false)
  local p = w.pills[13]; p.health = 0
  local function goal() return { kind = "defend_pill", target_id = 13, dead_pill = true } end
  local function dist(mx, my) return mx and U.edist(mx, my, PMX, PMY) end
  -- 9 tiles out, all squares safe: the old rule stays there, the new one closes in.
  C.DEFEND_DEAD_GUARD_CLOSE = false
  local ox, oy, owhy = G.defend_stay_spot({}, w, info(PMX + 9, PMY), goal(), p, 100)
  check("knob off: stays 9 tiles out", ox == PMX + 9 and oy == PMY and owhy == "here_safe", owhy)
  C.DEFEND_DEAD_GUARD_CLOSE = true
  local mx, my = G.defend_stay_spot({}, w, info(PMX + 9, PMY), goal(), p, 100)
  check("knob on: spot within 7 tiles", mx and dist(mx, my) <= 7, dist(mx, my))
  local sx, sy, swhy = G.defend_stay_spot({}, w, info(PMX + 5, PMY), goal(), p, 100)
  check("knob on: already 5 tiles out, stays", sx == PMX + 5 and sy == PMY and swhy == "here_safe", swhy)
  local live = goal(); live.dead_pill = nil
  local lx = G.defend_stay_spot({}, w, info(PMX + 9, PMY), live, p, 100)
  check("a live pill keeps the old distance", lx == PMX + 9, lx)
  -- An older far spot on the goal is not taken as a close one.
  local g0 = goal()
  g0._stay = { mx = PMX + 9, my = PMY, pmx = PMX, pmy = PMY, why = "x", lim = 10 }
  local fx, fy = G.defend_stay_spot({}, w, info(PMX + 9, PMY), g0, p, 100)
  check("older far spot replaced by a close one", fx and dist(fx, fy) <= 7, dist(fx, fy))
  -- The pill range is the real one, 8: a square 8.5 from an enemy pill is safe.
  check("range argument", G.tc_in_pill_range({ pills = { { owner = "hostile", health = 5, mx = 100, my = 100 } } }, 108, 103) == true
        and G.tc_in_pill_range({ pills = { { owner = "hostile", health = 5, mx = 100, my = 100 } } }, 108, 103, 8) == false)
  -- Enemy pills all round: no safe square, so the fewest pills in range.
  local w2 = world(false)
  w2.pills = { [13] = w2.pills[13] }
  local q = w2.pills[13]; q.health = 0
  local function foe(dx, dy)
    local n = 20; while w2.pills[n] do n = n + 1 end
    w2.pills[n] = { owner = "hostile", health = 15, mx = PMX + dx, my = PMY + dy } end
  foe(1, 0); foe(0, 1); foe(6, 0)
  local function cnt(x, y) local n = 0
    for id, e in pairs(w2.pills) do if id >= 20 and U.edist(x, y, e.mx, e.my) <= 8 then n = n + 1 end end
    return n end
  local g = goal()
  local lx2, ly2, lwhy = G.defend_stay_spot({}, w2, info(PMX - 9, PMY), g, q, 100)
  check("no safe square: takes the least exposed one", lx2 and lwhy:find("^least_exposed") ~= nil, lwhy)
  check("  inside gun range, not the pill square", lx2 and dist(lx2, ly2) <= 7 and dist(lx2, ly2) > 0)
  local least = 9
  for dx = -7, 7 do for dy = -7, 7 do
    if dx * dx + dy * dy <= 49 and (dx ~= 0 or dy ~= 0) then least = math.min(least, cnt(PMX + dx, PMY + dy)) end
  end end
  check("  no square has fewer pills in range", lx2 and cnt(lx2, ly2) == least, lx2 and cnt(lx2, ly2))
  local lx3, ly3 = G.defend_stay_spot({}, w2, info(lx2, ly2), g, q, 130)
  check("  stays there", lx3 == lx2 and ly3 == ly2)
  local weak = info(PMX - 9, PMY); weak.armour = 14
  local _, _, wwhy = G.defend_stay_spot({}, w2, weak, goal(), q, 100)
  check("under 15 armour: does not go in", not tostring(wwhy):find("least_exposed"), wwhy)
  -- The fight: a tank near the dead pill we guard.
  local st = { tick = 100, goal = goal() }
  local function tank(d) return { id = 3, mx = PMX + d, my = PMY } end
  local me = info(PMX - 6, PMY); me.armour = 40
  check("fights a tank 5 tiles from the pill", G.dead_guard_fight(st, w2, me, tank(5)) == true)
  check("not one 7 tiles away", G.dead_guard_fight(st, w2, me, tank(7)) == false)
  st.goal = { kind = "attack_tank", target_id = 3 }
  check("goes on during the tank fight", G.dead_guard_fight(st, w2, me, tank(5)) == true)
  me.armour = 14
  check("not under 15 armour", G.dead_guard_fight(st, w2, me, tank(5)) == false)
  me.armour = 40; st.goal = { kind = "refuel" }
  check("ends with another goal", G.dead_guard_fight(st, w2, me, tank(5)) == false and st._dead_fight == nil)
  st.goal = goal(); q.owner = "hostile"
  check("ends when the pill is taken", G.dead_guard_fight(st, w2, me, tank(5)) == false)
  q.owner = "friendly"
  -- Final ranking: the fight goes ahead of the guard only.
  local function rows(top) return { top, { cost = 90, goal = { kind = "attack_tank", target_id = 3, _dead_fight = true } } } end
  local r = rows({ cost = 20, goal = goal() })
  check("fight ahead of the guard", G.dead_guard_first({ tick = 1 }, r) and r[1].goal.kind == "attack_tank" and #r == 2)
  r = rows({ cost = 20, goal = { kind = "refuel" } })
  check("not ahead of another goal", not G.dead_guard_first({ tick = 1 }, r) and r[1].goal.kind == "refuel")
  r = rows({ cost = 20, goal = goal() }); r[2].wsim_killed = true
  check("not when the drive in kills us", not G.dead_guard_first({ tick = 1 }, r))
  local sa = { tick = 100, goal = goal(), perc = { enemy_tanks = { tank(5) } } }
  G.dead_guard_alert(sa, w2, me, 100)
  check("a coming tank asks for a replan", sa._force_replan_reason == "dead_guard_fight")
  -- Parking: a safe square within 6 squares comes before one at 7.
  local ng = goal()
  local nx, ny = G.defend_stay_spot({}, { pills = { [13] = q } }, info(PMX - 9, PMY), ng, q, 100)
  check("parks within DEFEND_DEAD_GUARD_NEAR_TILES (6)", C.DEFEND_DEAD_GUARD_NEAR_TILES == 6 and nx and dist(nx, ny) <= 6, dist(nx, ny))
  -- Steering: aim while parked, and the straight way to the tank.
  local S = require("steering")
  local pi2 = info(PMX - 6, PMY); pi2.speed, pi2.direction, pi2.gunrange = 0, 0, 14
  local ag = goal(); ag._stay_mx, ag._stay_my = PMX - 6, PMY
  local sp = { perc = { enemy_tanks = { tank(8) } } }
  local ak, at = S.dead_guard_aim(sp, w2, pi2, ag)
  check("parked: turns to a tank 8 tiles from the pill", ak ~= nil and (ak ~= 0 or at ~= 0))
  sp.perc.enemy_tanks[1] = tank(11)
  check("  not to one 11 tiles away", S.dead_guard_aim(sp, w2, pi2, ag) == nil)
  sp.perc.enemy_tanks[1] = tank(8); ag._stay_mx = PMX - 5
  check("  not on the way to the guard square", S.dead_guard_aim(sp, w2, pi2, ag) == nil)
  check("straight way is clear", S.straight_way({ pills = {} }, pi2, tank(3)) == true)
  check("  a live pill blocks it", S.straight_way({ pills = { { mx = PMX - 2, my = PMY, health = 5 } } }, pi2, tank(3)) == false)
  WALLS[(PMX - 2) .. "," .. PMY] = true
  check("  a wall blocks it", S.straight_way({ pills = {} }, pi2, tank(3)) == false)
  WALLS[(PMX - 2) .. "," .. PMY] = nil
  sa._force_replan_reason = nil; G.dead_guard_alert(sa, w2, me, 110)
  check("  at most one per 25 ticks", sa._force_replan_reason == nil)
  C.DEFEND_DEAD_GUARD_CLOSE = false
  check("knob off: no fight rule", G.dead_guard_fight(st, w2, me, tank(5)) == false)
  C.DEFEND_DEAD_GUARD_CLOSE = true
  UNREACH = {}
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
