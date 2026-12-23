-- =========================================================================
-- test_trepair_reach.lua — standalone unit tests (2026-12-05) for
-- C.TREPAIR_REACH_CHECK (constants.lua): the builder.lua terrain-repair
-- dispatch asks lgm_can_reach before it sends the ROAD order.
--
-- The case: debug session 20261205_025622_1_helm_vs_mast_bcb bot0. At
-- t=4225 demine.lua started a road repair at (116,139); at t=4226
-- base_shield built a wall at (116,140) between the tank (116,141) and the
-- tile. The dispatch never re-checked reach, so the builder was sent 11
-- times, walked into the wall and came back, until the 400-tick timeout.
-- Checks: unreachable ends the job, puts the tile on the 500-tick cooldown
-- and prints one TREPAIR_DONE ... unreachable line; reachable dispatches;
-- the verdict is cached (one walk sim per TREPAIR_REACH_CACHE_TICKS, and a
-- new tank square asks again); knob off: no walk sim, the old dispatch.
-- No engine: terrain is grass, the walk sim is a stub that counts calls.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_trepair_reach.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end

-- Walk sim stub: counts the walks to the job tile; REACH says the answer.
local JX, JY = 103, 100
local REACH, SIMS = true, 0
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  if dx == JX and dy == JY then
    SIMS = SIMS + 1
    if not REACH then return -1 end
  end
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end
_G.cpf_lgm_walk_path = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local x, y = sx * 256 + 128, sy * 256 + 128
  local tx, ty = dx * 256 + 128, dy * 256 + 128
  local n = 0
  while (x ~= tx or y ~= ty) and n < maxt do
    if x ~= tx then x = x + (tx > x and 16 or -16)
    else y = y + (ty > y and 16 or -16) end
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end

local C      = require("constants")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
require("pill_cover").pill_on_square = function() return nil end
require("cpathfinder").influence_at = function() return 1 end
BP.rung = function() return nil end
danger.tank_fire_age = function() return nil, nil end
danger.lgm_path_safe_enhanced = function() return true end
danger.lgm_certain_death = function() return nil end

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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

-- Tank at (100,100), job tile (103,100): a crater, 3 tiles east (not next to
-- the tank, so the reach check runs the walk sim).
local function mk(tick)
  local info = { tankx = 100 * 256 + 128, tanky = 100 * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = 15, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 40, armour = 40,
                 player_number = 0, objects = {} }
  local state = { tick = tick or 4226, goal = { kind = "none", mx = 0, my = 0 },
                  builder = { mode = "infrastructure", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, pill_threats = {}, enemy_tanks = {} },
                  _trepair_job = { mx = JX, my = JY, start = 4225, tree_cost = 2 } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end
local function reset()
  for i = #LOG, 1, -1 do LOG[i] = nil end
  SIMS, REACH = 0, true
end
TER[JY * 256 + JX] = C.T_CRATER

print("knobs")
check("TREPAIR_REACH_CHECK default true", C.TREPAIR_REACH_CHECK == true)
check("TREPAIR_REACH_CACHE_TICKS = 25", C.TREPAIR_REACH_CACHE_TICKS == 25,
      C.TREPAIR_REACH_CACHE_TICKS)
check("mast preset sets TREPAIR_REACH_CHECK false", C.PRESETS.mast.TREPAIR_REACH_CHECK == false)
check("keel preset sets TREPAIR_REACH_CHECK false", C.PRESETS.keel.TREPAIR_REACH_CHECK == false)

print("reachable")
do
  reset()
  local st, w, inf = mk()
  local cmd = B.decide(st, w, inf, st.tick)
  check("reachable: ROAD order to the job tile",
        cmd and cmd.x == JX and cmd.y == JY and cmd.action == BUILDMODE_ROAD,
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  check("reachable: one walk sim", SIMS == 1, SIMS)
  check("reachable: job kept", st._trepair_job ~= nil)
  -- Cache: the same square, 24 ticks later -> no new sim; 25 later -> a sim.
  for t = st.tick + 1, st.tick + 24 do
    B.decide(st, w, inf, t)
  end
  check("cache: no new sim for 24 more ticks", SIMS == 1, SIMS)
  cmd = B.decide(st, w, inf, st.tick + 25)
  check("cache: a new sim at +25 ticks", SIMS == 2, SIMS)
  check("cache: still dispatches", cmd and cmd.action == BUILDMODE_ROAD)
  -- A new tank square asks again at once.
  inf.tankx = 101 * 256 + 128
  B.decide(st, w, inf, st.tick + 26)
  check("cache: new tank square -> a new sim", SIMS == 3, SIMS)
  -- A new job tile asks again at once.
  inf.tankx = 100 * 256 + 128
  B.decide(st, w, inf, st.tick + 27)
  TER[(JY + 1) * 256 + JX] = C.T_CRATER
  st._trepair_job = { mx = JX, my = JY + 1, start = 4250 }
  local s0 = st._trepair_reach
  B.decide(st, w, inf, st.tick + 28)
  check("cache: new job tile -> a new verdict",
        st._trepair_reach ~= s0 and st._trepair_reach.my == JY + 1,
        st._trepair_reach and st._trepair_reach.my)
  TER[(JY + 1) * 256 + JX] = nil
  check("reachable: no TREPAIR_DONE line", count_log("^TREPAIR_DONE") == 0, LOG[1])
end

print("unreachable")
do
  reset()
  REACH = false
  local st, w, inf = mk()
  local cmd = B.decide(st, w, inf, st.tick)
  check("unreachable: no ROAD order to the job tile",
        not (cmd and cmd.x == JX and cmd.y == JY),
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  check("unreachable: job ended", st._trepair_job == nil)
  local cd = st._trepair_cooldown and st._trepair_cooldown[JY * 256 + JX]
  check("unreachable: tile cooldown until t+500", cd == st.tick + 500, cd)
  if HAS_PRINT2 then
    check("unreachable: one TREPAIR_DONE line",
          count_log("^TREPAIR_DONE t=4226 tile@%(103,100%) unreachable age=1$") == 1, LOG[1])
  end
  B.decide(st, w, inf, st.tick + 1)
  check("unreachable: no more sims once the job is gone", SIMS == 1, SIMS)
  if HAS_PRINT2 then
    check("unreachable: still one TREPAIR_DONE line", count_log("^TREPAIR_DONE") == 1)
  end
end

print("no job / builder busy: no sim")
do
  reset()
  local st, w, inf = mk()
  st._trepair_job = nil
  B.decide(st, w, inf, st.tick)
  check("no job: no sim", SIMS == 0, SIMS)
  st, w, inf = mk()
  inf.man_status = C.LGM_MOVING
  inf.man_x, inf.man_y = inf.tankx, inf.tanky
  B.decide(st, w, inf, st.tick)
  check("builder out: no sim to the job tile", SIMS == 0, SIMS)
end

print("base-shield wall square: no road (BASE_SHIELD_V2_SCHED)")
do
  reset()
  local DM = require("demine")
  -- The tile is not on a tank route (this test has none): the route rule
  -- (C.TREPAIR_ON_ROUTE, test_trepair_on_route.lua) is off here.
  local saved_route = C.TREPAIR_ON_ROUTE
  C.TREPAIR_ON_ROUTE = false
  local st, w, inf = mk()
  st._trepair_job = nil
  TER[JY * 256 + JX] = C.T_RUBBLE
  local mx, my = DM._find_repair_target(st, w, inf)
  check("rubble, no shield plan: repair target", mx == JX and my == JY,
        mx and string.format("(%d,%d)", mx, my))
  st._bss = { walls = { { mx = JX, my = JY } } }
  mx, my = DM._find_repair_target(st, w, inf)
  check("rubble on the shield wall square: no road", mx == nil,
        mx and string.format("(%d,%d)", mx, my))
  local saved = C.BASE_SHIELD_V2_SCHED
  C.BASE_SHIELD_V2_SCHED = false
  mx, my = DM._find_repair_target(st, w, inf)
  check("knob off: the old road", mx == JX and my == JY, mx and string.format("(%d,%d)", mx, my))
  C.BASE_SHIELD_V2_SCHED = saved
  C.TREPAIR_ON_ROUTE = saved_route
  TER[JY * 256 + JX] = C.T_CRATER
end

print("knob off")
do
  local saved = C.TREPAIR_REACH_CHECK
  C.TREPAIR_REACH_CHECK = false
  reset()
  REACH = false
  local st, w, inf = mk()
  local cmd = B.decide(st, w, inf, st.tick)
  check("knob off: ROAD order sent (old dispatch)",
        cmd and cmd.x == JX and cmd.y == JY and cmd.action == BUILDMODE_ROAD,
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  check("knob off: no walk sim", SIMS == 0, SIMS)
  check("knob off: job kept", st._trepair_job ~= nil)
  check("knob off: no cache written", st._trepair_reach == nil)
  C.TREPAIR_REACH_CHECK = saved
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
