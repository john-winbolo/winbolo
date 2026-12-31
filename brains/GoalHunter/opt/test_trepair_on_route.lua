-- =========================================================================
-- test_trepair_on_route.lua -- standalone unit tests (2026-12-17) for
-- C.TREPAIR_ON_ROUTE (constants.lua): the road repair (demine.lua
-- find_repair_target) paves only the tank's own square (route step 0) or
-- route steps 1..C.TREPAIR_ON_ROUTE_AHEAD (3).
--
-- The case: g06 hvm1211 bot2 t=7278. On capture_pill after a kill the
-- repair picked rubble 3 squares from the tank that the tank would not
-- drive over, and the builder went out under pill fire.
--
-- Checks: step 0 allowed (the old "under tank" reject is lifted), steps 1,
-- 2 and 3 allowed, step 4 refused, a tile off the route refused (overlay
-- reason "off route", one TREPAIR_OFF_ROUTE line, rate-limited), the route
-- tile wins over a nearer off-route tile, no route = only step 0, a chain of
-- another goal adds nothing past the next square, DM.update makes no job
-- off the route, and knob off = the old pick.
-- No engine: terrain is grass, the walk sim is a stub.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_trepair_on_route.lua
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
_G.BRAIN_DEBUG_MODE = true   -- the overlay candidates (dbg.cands) are filled

local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

local C      = require("constants")
local danger = require("danger")
local B      = require("builder")
local DM     = require("demine")

require("cpathfinder").influence_at = function() return 1 end
danger.lgm_path_safe_enhanced = function() return true end
B.road_tree_reserve = function() return 0 end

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
local function sq(mx, my) return mx and string.format("(%d,%d)", mx, my) or "nil" end

-- The tank at (100,100) on capture_pill #12. Its route (a bend so step 4 is
-- still inside TREPAIR_RADIUS 3):
--   step 0 (100,100) tank, 1 (101,100) the nav's next square,
--   2 (101,101), 3 (101,102), 4 (102,102), 5 (103,102).
local CHAIN = { 100, 100, 101, 100, 101, 101, 101, 102, 102, 102, 103, 102 }
local STEP = { [0] = { 100, 100 }, { 101, 100 }, { 101, 101 }, { 101, 102 }, { 102, 102 } }
local OFF = { 98, 98 }   -- off the route, 2 squares from the tank

local function mk(tick)
  local info = { tankx = 100 * 256 + 128, tanky = 100 * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = 15, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 40, armour = 40,
                 player_number = 0, objects = {} }
  local state = { tick = tick or 7278,
                  goal = { kind = "capture_pill", target_id = 12, mx = 104, my = 103 },
                  builder = { mode = "infrastructure", need_trees = 0 },
                  pf = { next_mx = 101, next_my = 100, status = "done",
                         path_chain = CHAIN, chain_goal_kind = "capture_pill",
                         chain_goal_tid = 12 },
                  perc = { threat_at_tank = 0, pill_threats = {}, enemy_tanks = {} } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
end
local function rubble(x, y) TER[y * 256 + x] = C.T_RUBBLE end
local function cand_rej(st, x, y)
  local v = st._trepair_viz
  if not v then return "no viz" end
  for _, c in ipairs(v.cands) do
    if c.mx == x and c.my == y then return c.rej or "ok" end
  end
  return "not a candidate"
end
local function with_knob(on, f)
  local saved = C.TREPAIR_ON_ROUTE
  C.TREPAIR_ON_ROUTE = on
  f()
  C.TREPAIR_ON_ROUTE = saved
end

check("HELM default: TREPAIR_ON_ROUTE on", C.TREPAIR_ON_ROUTE == true, C.TREPAIR_ON_ROUTE)
check("HELM default: 3 route steps", C.TREPAIR_ON_ROUTE_AHEAD == 3, C.TREPAIR_ON_ROUTE_AHEAD)
check("MAST preset: off", C.PRESETS.mast.TREPAIR_ON_ROUTE == false, C.PRESETS.mast.TREPAIR_ON_ROUTE)
check("KEEL preset: off", C.PRESETS.keel.TREPAIR_ON_ROUTE == false, C.PRESETS.keel.TREPAIR_ON_ROUTE)

print("route_ahead")
do
  local st, _, inf = mk()
  local r = DM._route_ahead(st, inf, 3)
  check("step 1 is the nav's next square", r[100 * 256 + 101] == 1, r[100 * 256 + 101])
  check("step 2 from the chain", r[101 * 256 + 101] == 2, r[101 * 256 + 101])
  check("step 3 from the chain", r[102 * 256 + 101] == 3, r[102 * 256 + 101])
  check("step 4 not in the set", r[102 * 256 + 102] == nil, r[102 * 256 + 102])
  check("the tank's square not in the set (step 0 is allowed apart)", r[100 * 256 + 100] == nil)
  st.pf.next_mx, st.pf.next_my = -1, -1
  r = DM._route_ahead(st, inf, 3)
  check("no next square: walk the chain from the tank's square",
        r[100 * 256 + 101] == 1 and r[102 * 256 + 101] == 3 and r[102 * 256 + 102] == nil)
end

print("knob on: steps 0..3 allowed")
with_knob(true, function()
  for s = 0, 3 do
    reset()
    rubble(STEP[s][1], STEP[s][2])
    local st, w, inf = mk()
    local mx, my = DM._find_repair_target(st, w, inf)
    check(string.format("route step %d %s: repaired", s, sq(STEP[s][1], STEP[s][2])),
          mx == STEP[s][1] and my == STEP[s][2], sq(mx, my))
    check(string.format("route step %d: no TREPAIR_OFF_ROUTE line", s),
          count_log("TREPAIR_OFF_ROUTE") == 0, count_log("TREPAIR_OFF_ROUTE"))
  end
end)

print("knob on: step 4 and off the route refused")
with_knob(true, function()
  reset()
  rubble(STEP[4][1], STEP[4][2])
  local st, w, inf = mk()
  local mx, my = DM._find_repair_target(st, w, inf)
  check("route step 4 (102,102): refused", mx == nil, sq(mx, my))
  check("route step 4: overlay says off route", cand_rej(st, 102, 102) == "off route",
        cand_rej(st, 102, 102))

  reset()
  rubble(OFF[1], OFF[2])
  st, w, inf = mk()
  mx, my = DM._find_repair_target(st, w, inf)
  check("off-route (98,98): refused", mx == nil, sq(mx, my))
  check("off-route: overlay says off route", cand_rej(st, 98, 98) == "off route", cand_rej(st, 98, 98))
  if HAS_PRINT2 then
    check("off-route: one TREPAIR_OFF_ROUTE line", count_log("TREPAIR_OFF_ROUTE t=7278 tile@%(98,98%)") == 1,
          LOG[1])
    check("off-route line says no repair", count_log("%-> no repair") == 1, LOG[1])
  end
  DM._find_repair_target(st, w, inf)
  if HAS_PRINT2 then
    check("same tile, same tick: no second line", count_log("TREPAIR_OFF_ROUTE") == 1,
          count_log("TREPAIR_OFF_ROUTE"))
  end
  st.tick = 7278 + C.TREPAIR_OFF_ROUTE_LOG_TICKS
  DM._find_repair_target(st, w, inf)
  if HAS_PRINT2 then
    check("same tile after the log gap: a second line", count_log("TREPAIR_OFF_ROUTE") == 2,
          count_log("TREPAIR_OFF_ROUTE"))
  end
end)

print("knob on: a route tile wins over a nearer off-route tile")
with_knob(true, function()
  reset()
  rubble(99, 99)                       -- 1 diagonal square, off the route
  rubble(STEP[3][1], STEP[3][2])       -- route step 3, 2 squares
  local st, w, inf = mk()
  local mx, my = DM._find_repair_target(st, w, inf)
  check("route step 3 picked", mx == STEP[3][1] and my == STEP[3][2], sq(mx, my))
  if HAS_PRINT2 then
    check("the line names the refused tile and the route tile",
          count_log("tile@%(99,99%).*%-> route tile@%(101,102%)") == 1, LOG[1])
  end
end)

print("knob on: no route = only the tank's square")
with_knob(true, function()
  reset()
  rubble(STEP[1][1], STEP[1][2])
  local st, w, inf = mk()
  st.pf = { next_mx = -1, next_my = -1, status = "failed" }
  local mx, my = DM._find_repair_target(st, w, inf)
  check("no route: step-1 square refused", mx == nil, sq(mx, my))
  rubble(100, 100)
  mx, my = DM._find_repair_target(st, w, inf)
  check("no route: the tank's own square repaired", mx == 100 and my == 100, sq(mx, my))
end)

print("knob on: a chain of another goal adds nothing past the next square")
with_knob(true, function()
  reset()
  rubble(STEP[2][1], STEP[2][2])
  local st, w, inf = mk()
  st.pf.chain_goal_kind, st.pf.chain_goal_tid = "attack_pill", 12
  local mx, my = DM._find_repair_target(st, w, inf)
  check("stale chain: step 2 refused", mx == nil, sq(mx, my))
  reset()
  rubble(STEP[1][1], STEP[1][2])
  mx, my = DM._find_repair_target(st, w, inf)
  check("stale chain: the nav's next square still repaired", mx == 101 and my == 100, sq(mx, my))
end)

print("knob on: a river under a tank on a boat stays refused")
with_knob(true, function()
  reset()
  TER[100 * 256 + 100] = C.T_RIVER
  rubble(99, 100)   -- land beside it, so the river square is a bridge candidate
  TER[100 * 256 + 99] = GRASS
  local st, w, inf = mk()
  inf.inboat = true
  local mx = DM._find_repair_target(st, w, inf)
  check("boat on river: tank square not paved", mx == nil and cand_rej(st, 100, 100) == "under tank",
        cand_rej(st, 100, 100))
end)

print("knob on: DM.update makes no job off the route (g06 t=7278)")
with_knob(true, function()
  reset()
  rubble(103, 98)   -- like g06 (134,119): 3 squares out, not on the route
  local st, w, inf = mk()
  DM.update(st, w, inf)
  check("no TREPAIR_JOB off the route", st._trepair_job == nil and count_log("TREPAIR_JOB") == 0,
        st._trepair_job and sq(st._trepair_job.mx, st._trepair_job.my))
  if HAS_PRINT2 then
    check("one TREPAIR_OFF_ROUTE line", count_log("TREPAIR_OFF_ROUTE") == 1, count_log("TREPAIR_OFF_ROUTE"))
  end
  reset()
  rubble(STEP[2][1], STEP[2][2])
  st, w, inf = mk(7290)
  DM.update(st, w, inf)
  check("a job on route step 2", st._trepair_job and st._trepair_job.mx == 101 and st._trepair_job.my == 101,
        st._trepair_job and sq(st._trepair_job.mx, st._trepair_job.my))
end)

print("knob off: the old pick")
with_knob(false, function()
  reset()
  rubble(100, 100)
  local st, w, inf = mk()
  local mx, my = DM._find_repair_target(st, w, inf)
  check("off: the tank's square refused (under tank)", mx == nil and cand_rej(st, 100, 100) == "under tank",
        cand_rej(st, 100, 100))
  reset()
  rubble(OFF[1], OFF[2])
  mx, my = DM._find_repair_target(st, w, inf)
  check("off: the off-route tile repaired", mx == OFF[1] and my == OFF[2], sq(mx, my))
  reset()
  rubble(STEP[4][1], STEP[4][2])
  mx, my = DM._find_repair_target(st, w, inf)
  check("off: route step 4 repaired", mx == 102 and my == 102, sq(mx, my))
  reset()
  rubble(99, 99); rubble(STEP[3][1], STEP[3][2])
  mx, my = DM._find_repair_target(st, w, inf)
  check("off: the nearest tile wins", mx == 99 and my == 99, sq(mx, my))
  check("off: no TREPAIR_OFF_ROUTE line", count_log("TREPAIR_OFF_ROUTE") == 0, count_log("TREPAIR_OFF_ROUTE"))
  reset()
  rubble(103, 98)
  st, w, inf = mk()
  DM.update(st, w, inf)
  check("off: DM.update makes the old job (103,98)",
        st._trepair_job and st._trepair_job.mx == 103 and st._trepair_job.my == 98,
        st._trepair_job and sq(st._trepair_job.mx, st._trepair_job.my))
end)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
