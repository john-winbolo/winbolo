-- =========================================================================
-- test_capture_route_long.lua -- standalone unit tests (2026-12-10) for
-- CAPTURE_ROUTE_LONG_PRICE (constants.lua; goals.lua capture_route_probe and
-- the M.capture_route_* helpers). g066 capture #11: a dead pill 27 tiles
-- away was priced by the slate alone ("NOT PROBED").
--   1. helpers: reaches, long_refuse, pills_near, shots;
--   2. the probe on a far pill: knob off = no probe; knob on = the same
--      direct A* + wsim; a complete safe run keeps the direct cost; a
--      truncated sim, a short path or a kill goes to the danger A*;
--   3. a short route keeps the old rule (a truncated sim is not a refusal).
-- The pathfinder and the sim are stubs: the test is about the decision.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_capture_route_long.lua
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
local LOG = {}
_G.print2 = function(s) LOG[#LOG + 1] = s end
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.KIND_NORMAL = 0

local C   = require("constants")
local cpf = require("cpathfinder")
local wsim = require("cworldsim")
cpf.set_config = function() end
cpf.smart_cost = cpf.smart_cost or function() return 20 end
local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ---------------------------------------------------------------- stubs
-- A* answers by danger_scale: 0 = the direct route, 1 = the danger route.
local AS = { direct = 30, danger = 70, calls = 0, scale = nil }
local PATH = {}     -- flat {x1,y1,...} the trace hands back
cpf.set_config = function(k, v) if k == "danger_scale" then AS.scale = v end end
cpf.cost_to_astar = function()
  AS.calls = AS.calls + 1
  return AS.scale == 0 and AS.direct or AS.danger
end
cpf.trace_last_search = function() return PATH end
cpf.cheapest_adjacent_dij = function(_, mx, my) return 1, mx + 1, my end
local SIM = { killed = false, damage = 0, truncated = false, pills = nil, runs = 0 }
wsim.snapshot = function() end
wsim.set_exit_start = function() end
wsim.capture_exit_path = function(path) return path, 0, 0 end
wsim.run = function()
  SIM.runs = SIM.runs + 1
  return { killed = SIM.killed, damage = SIM.damage, truncated = SIM.truncated, pills = SIM.pills }
end

-- A straight path from (tx,ty) west to (dx,dy).
local function line(tx, ty, dx, dy)
  local p = {}
  local x = tx
  while true do
    p[#p + 1] = x; p[#p + 1] = ty
    if x == dx then break end
    x = x + (dx < tx and -1 or 1)
  end
  if dy ~= ty then p[#p + 1] = dx; p[#p + 1] = dy end
  return p
end

local saved = {}
for _, k in ipairs({ "CAPTURE_ROUTE_DIRECT", "CAPTURE_ROUTE_LONG_PRICE", "CAPTURE_ROUTE_MIN_TIER",
                     "WSIM_ENABLED", "WSIM_CAPTURE_EXIT_MAX", "CAPTURE_NO_LGM_ROUTE_STRICT" }) do
  saved[k] = C[k]
end
C.CAPTURE_ROUTE_DIRECT = true
C.WSIM_ENABLED = true
C.WSIM_CAPTURE_EXIT_MAX = 0

local function run_probe(pill, tmx, tmy, world, st)
  st = st or { tick = 100, _capacity_tier = 10 }
  G._capture_route_probe(st, world or { pills = {} }, { armour = 40 }, pill, 11, tmx, tmy)
  return st, st.capture_route and st.capture_route[pill.my * 256 + pill.mx]
end

local function reset(o)
  AS.calls, SIM.runs = 0, 0
  SIM.killed, SIM.damage, SIM.truncated, SIM.pills = false, 0, false, nil
  for k, v in pairs(o or {}) do SIM[k] = v end
  LOG = {}
end

print("1. helpers")
check("reaches: last square is the destination", G.capture_route_reaches({ 1, 1, 2, 1, 3, 1 }, 3, 1) == true)
check("reaches: stops short", G.capture_route_reaches({ 1, 1, 2, 1 }, 3, 1) == false)
check("reaches: no path", G.capture_route_reaches(nil, 3, 1) == false)
local r, why = G.capture_route_long_refuse(false, false, false, false)
check("long_refuse: complete, safe -> keep direct", r == false and why == "complete", why)
r, why = G.capture_route_long_refuse(true, false, false, true)
check("long_refuse: killed -> refuse", r == true and why == "killed", why)
r, why = G.capture_route_long_refuse(false, false, false, true)
check("long_refuse: strict damage -> refuse", r == true and why == "damage", why)
r, why = G.capture_route_long_refuse(false, true, false, false)
check("long_refuse: sim out of ticks -> refuse", r == true and why == "sim_truncated", why)
r, why = G.capture_route_long_refuse(false, false, true, false)
check("long_refuse: path short -> refuse", r == true and why == "path_short", why)
-- g066 pills near the straight line (129,115)->(118,131), roughly.
local W = { pills = {
  [11] = { mx = 118, my = 131, owner = "hostile", health = 0 },   -- the target
  [8]  = { mx = 120, my = 130, owner = "hostile", health = 14 },
  [3]  = { mx = 120, my = 119, owner = "hostile", health = 15 },
  [4]  = { mx = 126, my = 124, owner = "hostile", health = 15 },
  [13] = { mx = 122, my = 131, owner = "friendly", health = 13 },
  [6]  = { mx = 126, my = 138, owner = "hostile", health = 15, in_tank = true },
  [1]  = { mx = 160, my = 160, owner = "hostile", health = 15 },  -- far off
  [2]  = { mx = 121, my = 125, owner = "hostile", health = 0 },   -- dead
} }
local lp = { 129, 115, 125, 120, 121, 126, 119, 131 }
check("pills_near: 3 live enemy pills (target, friendly, carried, dead, far left out)",
  G.capture_route_pills_near(W, lp, 11) == 3, G.capture_route_pills_near(W, lp, 11))
check("pills_near: range is PILL_FIRE_RANGE (8)",
  G.capture_route_pills_near({ pills = { [1] = { mx = 8, my = 0, owner = "hostile", health = 1 },
                                         [2] = { mx = 9, my = 0, owner = "hostile", health = 1 } } },
                             { 0, 0 }, nil) == 1)
check("shots: pills that fired", G.capture_route_shots({ { id = 8, shots = 3 }, { id = 4, shots = 0 },
                                                       { id = 7, shots = 1 } }) == "8:3,7:1")
check("shots: none", G.capture_route_shots({ { id = 8, shots = 0 } }) == nil)

print("2. far pill (20 tiles)")
local far = { mx = 100, my = 100 }   -- tank at (120,100): Manhattan 20
PATH = line(120, 100, 101, 100)      -- ends on the A* destination (101,100)
C.CAPTURE_ROUTE_LONG_PRICE = false
reset()
local st, ent = run_probe(far, 120, 100)
check("knob off: no A*, no sim, no verdict", AS.calls == 0 and SIM.runs == 0 and ent == nil)
C.CAPTURE_ROUTE_LONG_PRICE = true
reset()
st, ent = run_probe(far, 120, 100)
check("knob on: one A* and one sim", AS.calls == 1 and SIM.runs == 1, AS.calls .. "/" .. SIM.runs)
check("complete safe run: direct at the direct cost", ent and ent.mode == "direct" and ent.cost == 30,
  ent and ent.mode)
check("verdict marked long (20 tiles), no trunc/partial", ent and ent.long == 20 and not ent.trunc and not ent.partial)
local saw = false
for _, l in ipairs(LOG) do if l:find("CAPTURE_ROUTE_LONG t=100 pill#11 tiles=20", 1, true)
  and l:find("why=complete -> direct", 1, true) then saw = true end end
if HAS_PRINT2 then
  check("CAPTURE_ROUTE_LONG line logged", saw)
end

reset({ truncated = true })
st, ent = run_probe(far, 120, 100)
check("sim out of ticks: pending_danger", ent and ent.mode == "pending_danger", ent and ent.mode)
check("  marked trunc", ent and ent.trunc == true)
reset()
st, ent = run_probe(far, 120, 100, nil, st)
check("  next think: danger A* prices it (70)", ent and ent.mode == "danger" and ent.cost == 70 and AS.calls == 1,
  ent and ent.mode)

PATH = line(120, 100, 110, 100)      -- the trace stops 9 squares short
reset()
st, ent = run_probe(far, 120, 100)
check("path stops short: pending_danger", ent and ent.mode == "pending_danger" and ent.partial == true,
  ent and ent.mode)

PATH = line(120, 100, 101, 100)
reset({ killed = true, damage = 40, pills = { { id = 8, shots = 4 } } })
st, ent = run_probe(far, 120, 100)
check("killed: pending_danger", ent and ent.mode == "pending_danger" and ent.killed == true)
check("  shots kept for the log", ent and ent.shots == "8:4", ent and ent.shots)

print("3. short pill (5 tiles): the old rule")
local near = { mx = 115, my = 100 }
PATH = line(120, 100, 116, 100)
reset({ truncated = true })
st, ent = run_probe(near, 120, 100)
check("truncated sim on a short route stays direct", ent and ent.mode == "direct" and ent.long == nil,
  ent and ent.mode)
reset({ killed = true })
st, ent = run_probe(near, 120, 100)
check("killed on a short route: pending_danger", ent and ent.mode == "pending_danger")

for k, v in pairs(saved) do C[k] = v end
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
