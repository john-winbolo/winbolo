-- =========================================================================
-- test_refuel_capture_carry.lua -- standalone unit tests (2026-12-18) for
-- REFUEL_COMPETE_FLOOR and CAPTURE_CARRY_ENEMY (constants.lua; goals.lua
-- M.refuel_compete_floor, M.capture_carry_enemy_pen, M.capture_free_check,
-- compute_pool4_cost).
-- Case: hvm20 r01_g29_oil p0 at brain t=3350. Armour 5, shells 5, no pills
-- aboard, no enemy tank near. Two dead pills (#1, #7) lay next to the tank;
-- their capture cost 8. Refuel cost 74 x 0.10 (critical urgency) - 18.4
-- (deficit bonus) = -11.0, won, and MAST took the pills back.
--   1. the refuel floor: -11.0 -> 10, so the capture at 8 wins;
--   2. the carry price, Andrew's four rows (6 squares, +15 a carried pill);
--   3. a carry-priced capture is not free (the free caps keep the price);
--   4. the price lands on the capture cost, after the free cap;
--   5. knobs off, presets and C_NAMES.
-- The pathfinder and the sim are stubs (as test_capture_free_pill_wsim).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_refuel_capture_carry.lua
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
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.KIND_NORMAL = 0

local C      = require("constants")
local cpf    = require("cpathfinder")
local wsim   = require("cworldsim")
local threat = require("threat")
local G      = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

if not G.capture_free_check then
  check("goals.capture_free_check exists", false, nil)
  print(string.format("\n%d passed, %d failed", pass, fail))
  os.exit(1)
end

-- ---------------------------------------------------------------- stubs
local TMX, TMY = 137, 109           -- bot2 on base #14
local PILL = { mx = 124, my = 113, health = 0, owner = "friendly" }
local DX, DY = 125, 112             -- the probe's destination (log: dest=(125,112))

-- A straight-ish 8-way path from (x0,y0) to (x1,y1), source first.
local function line(x0, y0, x1, y1)
  local p = { x0, y0 }
  local x, y = x0, y0
  while x ~= x1 or y ~= y1 do
    if x ~= x1 then x = x + (x1 > x and 1 or -1) end
    if y ~= y1 then y = y + (y1 > y and 1 or -1) end
    p[#p + 1] = x; p[#p + 1] = y
  end
  return p
end

-- Our route: 12 squares after the source (log: path=12), cost 15.
local OUR_PATH = line(TMX, TMY, DX, DY)
-- (137,109)->(125,112) is 12 Chebyshev steps.
-- Enemy A* answers: [ "x,y" ] = n squares (a path of n + 1 waypoints).
local ENEMY_N = {}
local AS = { scale = 0, from = nil, calls = 0 }
cpf.set_config = function(k, v) if k == "danger_scale" then AS.scale = v end end
cpf.cost_to_astar = function(sx, sy)
  AS.calls = AS.calls + 1
  AS.from = sx .. "," .. sy
  if sx == TMX and sy == TMY then return 15 end
  local n = ENEMY_N[AS.from]
  if not n then return 1e30 end
  return n * 1.0
end
cpf.trace_last_search = function()
  if AS.from == TMX .. "," .. TMY then return OUR_PATH end
  local n = ENEMY_N[AS.from]
  local p = {}
  for i = 0, n do p[#p + 1] = 0; p[#p + 1] = i end
  return p
end
cpf.cheapest_adjacent_dij = function() return 1, DX, DY end
cpf.dijkstra_cost_at = function() return 1e30 end
cpf.smart_cost = function() return 15 end

local SIM = {}
wsim.snapshot = function() end
wsim.set_exit_start = function() end
-- The capture sim drives onto the pill and then a 10-square exit leg.
wsim.capture_exit_path = function(path) return path, #path / 2, 10 end
wsim.run = function()
  return { killed = SIM.killed or false, damage = SIM.damage or 0,
           exit_damage = SIM.exit_damage or 0, exit_ticks = SIM.exit_ticks or 0,
           arrival = SIM.arrival or -1, truncated = SIM.truncated or false }
end

local sv_at, sv_contrib, sv_rebuild = threat.at, threat.pill_contrib, threat.last_rebuild_tick
threat.at = function() return 0 end
threat.pill_contrib = nil
threat.last_rebuild_tick = 0

local saved = {}
for _, k in ipairs({ "CAPTURE_ROUTE_DIRECT", "CAPTURE_ROUTE_LONG_PRICE", "CAPTURE_ROUTE_MIN_TIER",
                     "WSIM_ENABLED", "WSIM_CAPTURE_EXIT_MAX", "CAPTURE_NO_LGM_ROUTE_STRICT",
                     "CAPTURE_FREE_PILL_WSIM", "WSIM_CAPTURE_EXIT_MULT" }) do
  saved[k] = C[k]
end
-- The exit leg sim (WSIM_CAPTURE_EXIT_MULT 0): this test checks that the
-- trip-in damage leaves the exit leg out (test_wsim_capture_refit.lua has
-- the no-exit-leg sim).
C.WSIM_CAPTURE_EXIT_MULT = 0
C.CAPTURE_ROUTE_DIRECT = true
C.CAPTURE_ROUTE_LONG_PRICE = true
C.WSIM_ENABLED = true
C.WSIM_CAPTURE_EXIT_MAX = 10

local function mk_state(enemies)
  return { tick = 4613, _capacity_tier = 10,
           perc = { enemy_tanks = enemies or {} } }
end
local function mk_info(armour, carried)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, inboat = false,
           armour = armour or 20, shells = 0, trees = 0, mines = 0,
           carried_pills = carried or 0 }
end
local WORLD = { pills = { [0] = PILL }, bases = {} }
local function probe(st, info)
  SIM = { damage = 0, exit_damage = 0, exit_ticks = 0, arrival = 52 }
  LOG = {}
  G._capture_route_probe(st, WORLD, info, PILL, 0, TMX, TMY)
  return st.capture_route and st.capture_route[PILL.my * 256 + PILL.mx]
end

print("0. knobs")
check("REFUEL_COMPETE_FLOOR on (HELM)", C.REFUEL_COMPETE_FLOOR == true)
check("floor 10", C.REFUEL_COMPETE_FLOOR_COST == 10, C.REFUEL_COMPETE_FLOOR_COST)
check("CAPTURE_CARRY_ENEMY on (HELM)", C.CAPTURE_CARRY_ENEMY == true)
check("radius 6", C.CAPTURE_CARRY_ENEMY_RADIUS == 6, C.CAPTURE_CARRY_ENEMY_RADIUS)
check("15 a pill", C.CAPTURE_CARRY_ENEMY_PER_PILL == 15, C.CAPTURE_CARRY_ENEMY_PER_PILL)

print("1. the refuel floor (g29 t=3350)")
local g29 = 74 * 0.10 - 25 * (19 - 5) / 19
check("g29 refuel before the floor = -11.0", math.abs(g29 + 11.0) < 0.05, g29)
check("-11.0 -> 10", G.refuel_compete_floor(g29) == 10, G.refuel_compete_floor(g29))
check("the 2-pill capture at 8 now beats refuel", 8 < G.refuel_compete_floor(g29))
check("7.4 -> 10", G.refuel_compete_floor(7.4) == 10)
check("10 stays 10", G.refuel_compete_floor(10) == 10)
check("25 stays 25", G.refuel_compete_floor(25) == 25)
C.REFUEL_COMPETE_FLOOR = false
check("knob off: -11.0 stays", G.refuel_compete_floor(g29) == g29)
C.REFUEL_COMPETE_FLOOR = true

print("2. the carry price (enemy within 6 squares of our tank, +15 a pill)")
local function pen(carried, ex, ey)
  local ets = ex and { { id = 3, mx = ex, my = ey } } or {}
  return (G.capture_carry_enemy_pen(mk_state(ets), mk_info(20, carried), TMX, TMY))
end
check("no pills, no enemy: 0", pen(0) == 0)
check("no pills, enemy 4 away: 0", pen(0, TMX + 4, TMY) == 0)
check("2 pills, enemy 7 away: 0", pen(2, TMX - 7, TMY + 3) == 0)
check("2 pills, no enemy: 0", pen(2) == 0)
check("1 pill, enemy 6 away: 15", pen(1, TMX + 6, TMY - 6) == 15, pen(1, TMX + 6, TMY - 6))
check("2 pills, enemy 3 away: 30", pen(2, TMX, TMY + 3) == 30, pen(2, TMX, TMY + 3))
check("4 pills, enemy 1 away: 60", pen(4, TMX + 1, TMY) == 60)
C.CAPTURE_CARRY_ENEMY = false
check("knob off: 0", pen(2, TMX, TMY + 3) == 0)
C.CAPTURE_CARRY_ENEMY = true

print("3. free check")
local NEAR = { id = 3, mx = TMX + 4, my = TMY }     -- 4 from us, 12 from the pill
local ent0 = { into_dmg = 0, into_arrived = true, npath = 12, dx = DX, dy = DY,
               rivals = { [3] = { n = 40, mx = NEAR.mx, my = NEAR.my } } }
local ok, why = G.capture_free_check(mk_state({ NEAR }), mk_info(20, 0), PILL, ent0)
check("no pills, enemy near (not a rival): free", ok == true, why)
ok, why = G.capture_free_check(mk_state({ NEAR }), mk_info(20, 2), PILL, ent0)
check("2 pills, enemy near: not free (carry_enemy)", ok == false and why == "carry_enemy", why)
ok, why = G.capture_free_check(mk_state({}), mk_info(20, 2), PILL, ent0)
check("2 pills, no enemy: free", ok == true, why)

print("4. the capture cost")
local st = mk_state({})
local ent = probe(st, mk_info(20, 2))
check("probe free", ent and G.capture_free_check(st, mk_info(20, 2), PILL, ent))
local c_free = G.kill_pickup_score(st, WORLD, mk_info(20, 2), PILL)
check("2 pills, no enemy: cost = cap 8", c_free == 8, c_free)
st.perc.enemy_tanks = { { id = 3, mx = TMX + 4, my = TMY } }
st.capture_route[PILL.my * 256 + PILL.mx].rivals = { [3] = { n = 40, mx = TMX + 4, my = TMY } }
local c_carry = G.kill_pickup_score(st, WORLD, mk_info(20, 2), PILL)
check("2 pills, enemy 4 away: cost > 8 + 30 (no cap, +30)", c_carry >= 38, c_carry)
local c_empty = G.kill_pickup_score(st, WORLD, mk_info(20, 0), PILL)
check("no pills, same enemy: cost = cap 8", c_empty == 8, c_empty)
C.CAPTURE_CARRY_ENEMY = false
local c_off = G.kill_pickup_score(st, WORLD, mk_info(20, 2), PILL)
C.CAPTURE_CARRY_ENEMY = true
check("knob off, 2 pills, enemy near: cost = cap 8", c_off == 8, c_off)

print("5. presets, C_NAMES")
for _, k in ipairs({ "REFUEL_COMPETE_FLOOR", "CAPTURE_CARRY_ENEMY" }) do
  check("keel " .. k .. " off", C.PRESETS.keel[k] == false)
  check("mast " .. k .. " off", C.PRESETS.mast[k] == false)
end
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has the five names", seen.REFUEL_COMPETE_FLOOR and seen.REFUEL_COMPETE_FLOOR_COST
    and seen.CAPTURE_CARRY_ENEMY and seen.CAPTURE_CARRY_ENEMY_RADIUS and seen.CAPTURE_CARRY_ENEMY_PER_PILL)
end

for k, v in pairs(saved) do C[k] = v end
threat.at, threat.pill_contrib, threat.last_rebuild_tick = sv_at, sv_contrib, sv_rebuild
print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
