-- =========================================================================
-- test_capture_free_pill_wsim.lua -- standalone unit tests (2026-12-11) for
-- CAPTURE_FREE_PILL_WSIM (constants.lua; goals.lua capture_route_probe,
-- M.capture_free_rivals, M.capture_free_check and compute_pool4_cost).
-- Case: 20261211_084947_1_hvm1211_g06 bot2 t=4613 (brain tick). Bot2 sat
-- on base (137,109) with armour 20, 0 shells, 1 pill aboard. Our dead pill
-- #0 at (124,113) was 12 path tiles away; the probe said
-- "DIRECT-A*=15 path=12 wsim dmg=0 killed=false -> direct", but the capture
-- cost lost to an on-base refuel. Enemy p1 was at (111,134).
--   1. the t4613 probe stores the trip-in damage and the arrival;
--   2. the free check passes, and the capture cost is capped at
--      CAPTURE_FREE_PILL_COST_CAP (knob off: the old, higher cost);
--   3. damage rule: arriving at 0 armour is OK, damage > armour is not;
--      the exit leg is not counted; no arrival is not free;
--   4. rivals: an enemy path <= ours + CAPTURE_FREE_PILL_RIVAL_MARGIN;
--   5. knob off: no verdict fields, no cap; presets and C_NAMES.
-- The pathfinder and the sim are stubs: the test is about the decision.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capture_free_pill_wsim.lua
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

check("knob default on (HELM)", C.CAPTURE_FREE_PILL_WSIM == true, C.CAPTURE_FREE_PILL_WSIM)
check("rival margin 3", C.CAPTURE_FREE_PILL_RIVAL_MARGIN == 3, C.CAPTURE_FREE_PILL_RIVAL_MARGIN)
check("cost cap 8", C.CAPTURE_FREE_PILL_COST_CAP == 8, C.CAPTURE_FREE_PILL_COST_CAP)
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
local function mk_info(armour)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, inboat = false,
           armour = armour or 20, shells = 0, trees = 0, mines = 0 }
end
local WORLD = { pills = { [0] = PILL }, bases = {} }
local P1 = { id = 1, mx = 111, my = 134 }     -- enemy p1 at t=4613

local function probe(st, info, sim)
  SIM = sim or { damage = 0, exit_damage = 0, exit_ticks = 0, arrival = 52 }
  LOG = {}
  G._capture_route_probe(st, WORLD, info, PILL, 0, TMX, TMY)
  return st.capture_route and st.capture_route[PILL.my * 256 + PILL.mx]
end
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat, 1, true) then return l end end
  return nil
end

print("1. the t4613 probe")
local st, info = mk_state({ P1 }), mk_info(20)
local ent = probe(st, info)
check("verdict direct, path 12", ent and ent.mode == "direct" and ent.npath == 12,
  ent and (tostring(ent.mode) .. "/" .. tostring(ent.npath)))
check("trip-in damage 0, arrived", ent and ent.into_dmg == 0 and ent.into_arrived == true,
  ent and tostring(ent.into_dmg))
check("p1 too far for an A* (no rival entry)", ent and ent.rivals == nil and AS.calls == 1, AS.calls)

print("2. free: cost capped")
local ok, why = G.capture_free_check(st, info, PILL, ent)
check("free check passes", ok == true and why == "free", why)
LOG = {}
local cost_on = G.kill_pickup_score(st, WORLD, info, PILL)
check("capture cost = cap 8", cost_on == 8, cost_on)
-- opt/ strips print2: check the line only where the source logs.
if #LOG > 0 then
  check("CAPTURE_FREE line logged", logged("CAPTURE_FREE t=4613 pill@(124,113) free into_dmg=0 arm=20"),
    LOG[1])
end
check("verdict marked free this tick (for the influence pass)", ent.free_t == 4613, ent.free_t)
C.CAPTURE_FREE_PILL_WSIM = false
local cost_off = G.kill_pickup_score(st, WORLD, info, PILL)
C.CAPTURE_FREE_PILL_WSIM = true
check("knob off at pricing: old cost, above the cap (t4613: 23)", cost_off > 8, cost_off)

print("3. the damage rule")
st = mk_state({ P1 })
ent = probe(st, info, { damage = 20, exit_damage = 0, exit_ticks = 0, arrival = 52 })
ok, why = G.capture_free_check(st, info, PILL, ent)
check("damage 20 = armour 20: free (arrive at 0)", ok == true, why)
st = mk_state({ P1 })
ent = probe(st, info, { damage = 25, exit_damage = 0, exit_ticks = 0, arrival = 52 })
ok, why = G.capture_free_check(st, info, PILL, ent)
check("damage 25 > armour 20: not free", ok == false and why == "lethal", why)
check("  lethal: cost not capped", G.kill_pickup_score(st, WORLD, info, PILL) > 8)
st = mk_state({ P1 })
ent = probe(st, info, { killed = true, damage = 40, exit_damage = 30, exit_ticks = 12, arrival = 52 })
ok, why = G.capture_free_check(st, info, PILL, ent)
check("killed on the exit leg, 10 in: free (no exit check)", ok == true and ent.into_dmg == 10, why)
st = mk_state({ P1 })
ent = probe(st, info, { killed = true, damage = 20, exit_damage = 0, exit_ticks = 0, arrival = -1 })
ok, why = G.capture_free_check(st, info, PILL, ent)
check("sim never stood on the pill: not free", ok == false and why == "no_arrival", why)
local live = { mx = 124, my = 113, health = 3 }
ok, why = G.capture_free_check(st, info, live, { into_dmg = 0, into_arrived = true, npath = 12 })
check("live pill: not free", ok == false and why == "not_dead", why)
ok, why = G.capture_free_check(st, info, PILL, { mode = "none" })
check("no sim: not free", ok == false and why == "no_sim", why)

print("4. rivals (ours 12 + margin 3 = 15)")
local E = { id = 2, mx = 125, my = 128 }      -- Chebyshev 16 to (125,112)
st = mk_state({ E })
AS.calls = 0
ent = probe(st, info)
check("enemy floor 16 > 15: no A*, free", AS.calls == 1 and G.capture_free_check(st, info, PILL, ent))
E = { id = 2, mx = 125, my = 126 }            -- Chebyshev 14
ENEMY_N["125,126"] = 16                       -- but a wall: path 16
st = mk_state({ E })
AS.calls = 0
ent = probe(st, info)
check("enemy floor 14, path 16: one A*, free", AS.calls == 2 and ent.rivals and ent.rivals[2].n == 16
  and G.capture_free_check(st, info, PILL, ent), AS.calls)
ENEMY_N["125,126"] = 15
st = mk_state({ E })
ent = probe(st, info)
ok, why = G.capture_free_check(st, info, PILL, ent)
check("enemy path 15 = ours + 3: not free", ok == false and why == "rival", why)
check("  rival: cost not capped", G.kill_pickup_score(st, WORLD, info, PILL) > 8)
ENEMY_N["125,126"] = 16
st = mk_state({ E })
ent = probe(st, info)
E.mx, E.my = 125, 124                         -- moved 2 squares closer
ok, why = G.capture_free_check(st, info, PILL, ent)
check("enemy moved 2 closer (16 - 2 = 14): not free", ok == false and why == "rival", why)
st = mk_state({ P1 })
ent = probe(st, info)
st.perc.enemy_tanks = { P1, { id = 3, mx = 130, my = 112 } }
ok, why = G.capture_free_check(st, info, PILL, ent)
check("enemy unseen at the probe, now 5 away: not free", ok == false and why == "rival", why)
ENEMY_N["125,126"] = nil
st = mk_state({ { id = 2, mx = 125, my = 126 } })
ent = probe(st, info)
ok, why = G.capture_free_check(st, info, PILL, ent)
check("enemy in the margin with no A* route: not free", ok == false and why == "rival", why)

print("5. knob off, presets")
C.CAPTURE_FREE_PILL_WSIM = false
st = mk_state({ P1 })
ent = probe(st, info)
check("knob off: probe stores no trip-in fields", ent and ent.into_dmg == nil and ent.rivals == nil)
check("knob off: cost not capped", G.kill_pickup_score(st, WORLD, info, PILL) > 8)
C.CAPTURE_FREE_PILL_WSIM = true
check("keel off", C.PRESETS.keel.CAPTURE_FREE_PILL_WSIM == false, C.PRESETS.keel.CAPTURE_FREE_PILL_WSIM)
check("mast off", C.PRESETS.mast.CAPTURE_FREE_PILL_WSIM == false, C.PRESETS.mast.CAPTURE_FREE_PILL_WSIM)
do
  local okr, PR = pcall(require, "pool_render")
  local seen = {}
  if okr and PR.C_NAMES then
    for _, n in ipairs(PR.C_NAMES) do seen[n] = true end
  end
  check("C_NAMES has the three names", seen.CAPTURE_FREE_PILL_WSIM and seen.CAPTURE_FREE_PILL_RIVAL_MARGIN
    and seen.CAPTURE_FREE_PILL_COST_CAP)
end

for k, v in pairs(saved) do C[k] = v end
threat.at, threat.pill_contrib, threat.last_rebuild_tick = sv_at, sv_contrib, sv_rebuild
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
