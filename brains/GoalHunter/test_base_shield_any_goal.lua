-- =========================================================================
-- test_base_shield_any_goal.lua -- standalone unit tests (2026-12-06) for
-- C.BASE_SHIELD_ANY_GOAL. builder.set_mode arms the base shield each tick
-- when the tank sits on a friendly base pad under flee_to_base (the pad is
-- that goal's base) or refuel_at_base (any friendly pad). Debug session
-- 20261206_014555_1_shakedown_bcb bot0: tank on base #15 (116,141), pill #1
-- (117,135) firing, dist 6, 16-22 trees, goal flee_to_base #15 or
-- refuel_at_base #14 (118,114); no wall until 19181.
--   1. knobs: default true, KEEL and MAST false.
--   2. flee_to_base on its base, firing pill 6 away: base_shield, wall
--      (116,140), decide() BUILD there, BASE_SHIELD_ANY_GOAL logged once.
--   3. refuel_at_base #14 with the tank on friendly pad #15: base_shield.
--   4. knob off: neither goal takes base_shield.
--   5. tank one square off the pad: no shield; goal wall fields cleared.
--   6. flee_to_base to another base while on a friendly pad: no shield.
--   7. hostile pad: no shield.
--   8. pill rules: firing pill 3 away no; calm pill 3 away yes; pill 2 away no.
--   9. too few trees: no shield.
--  10. other goal kinds (capture_pill) on the pad: no shield.
-- No engine: terrain and the walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_any_goal.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end

-- brain.h values.
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

-- Terrain: grass everywhere, plus what a test sets.
local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end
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
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

local C      = require("constants")
local cpf    = require("cpathfinder")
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
cpf.influence_at = function() return 1 end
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

-- Case map: base #15 (friendly) at (116,141) = the tank square; base #14
-- (friendly) at (118,114); firing pill #1 at (117,135), dist 6.
local TX, TY = 116, 141
local function mk(kind, gmx, gmy, opts)
  opts = opts or {}
  local tx, ty = opts.tx or TX, opts.ty or TY
  local info = { tankx = tx * 256 + 128, tanky = ty * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 16, carried_pills = 1, speed = 8,
                 direction = 0, mines = 0, shells = 11, armour = 10,
                 player_number = 0, objects = {} }
  local goal = { kind = kind, mx = gmx, my = gmy, target_id = opts.tid or 15 }
  local pill = { mx = opts.pmx or 117, my = opts.pmy or 135,
                 anger = opts.anger or 1.0, owner = "hostile", health = 15 }
  local state = { tick = 18451, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {},
                           pill_threats = { { pill = pill, id = 1,
                             dist = opts.pdist or 6, anger = pill.anger } } } }
  local b15 = { mx = 116, my = 141, owner = opts.owner or "friendly" }
  local b14 = { mx = 118, my = 114, owner = "friendly" }
  local world = { pills = {}, bases = { [15] = b15, [14] = b14 }, pill_at = {},
                  base_at = { [141 * 256 + 116] = { id = 15, base = b15 },
                              [114 * 256 + 118] = { id = 14, base = b14 } } }
  return state, world, info, goal
end
local function reset(knob)
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = knob
end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) end
local function wall_is(b, x, y)
  return b.wall_target and b.wall_target.mx == x and b.wall_target.my == y
end

-- 1. knobs
print("1. knobs")
check("BASE_SHIELD_ANY_GOAL default true", C.BASE_SHIELD_ANY_GOAL == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.BASE_SHIELD_ANY_GOAL == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.BASE_SHIELD_ANY_GOAL == false)
check("pool_render C_NAMES lists it", (function()
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "BASE_SHIELD_ANY_GOAL" then return true end
  end
  return false
end)())

-- 2. flee_to_base on its base
print("2. flee_to_base on its base")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  local b = st.builder
  check("b.mode == base_shield", b.mode == "base_shield", b.mode)
  check("wall target (116,140)", wall_is(b, 116, 140),
        b.wall_target and (b.wall_target.mx .. "," .. b.wall_target.my))
  check("goal wall fields set", goal.shield_wall_mx == 116 and goal.shield_wall_my == 140)
  check("goal.base_shield not set (old path untouched)", goal.base_shield == nil)
  local saved_rung = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved_rung
  check("decide: BUILD on (116,140)", c and c.action == BUILDMODE_BUILD and c.x == 116 and c.y == 140, fmt(c))
  B.set_mode(st, w, inf, goal)
  check("BASE_SHIELD_ANY_GOAL logged once",
        count_log("^BASE_SHIELD_ANY_GOAL t=18451 goal=flee_to_base#15 goal_base=%(116,141%) pad=%(116,141%) base#15 wall=%(116,140%) pill=%(117,135%) dist=6.0 anger=1.00 trees=16$") == 1
        and count_log("BASE_SHIELD_ANY_GOAL") == 1, count_log("BASE_SHIELD_ANY_GOAL"))
end

-- 3. refuel_at_base #14 with the tank on pad #15
print("3. refuel_at_base for another base, tank on a friendly pad")
do
  reset(true)
  local st, w, inf, goal = mk("refuel_at_base", 118, 114, { tid = 14 })
  B.set_mode(st, w, inf, goal)
  check("b.mode == base_shield", st.builder.mode == "base_shield", st.builder.mode)
  check("wall target (116,140)", wall_is(st.builder, 116, 140))
  check("log names pad and goal base",
        count_log("goal=refuel_at_base#14 goal_base=%(118,114%) pad=%(116,141%) base#15") == 1)
end

-- 4. knob off
print("4. knob off")
for _, g in ipairs({ { "flee_to_base", 116, 141 }, { "refuel_at_base", 118, 114 } }) do
  reset(false)
  local st, w, inf, goal = mk(g[1], g[2], g[3])
  B.set_mode(st, w, inf, goal)
  check(g[1] .. ": not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check(g[1] .. ": no log", count_log("BASE_SHIELD_ANY_GOAL") == 0)
end

-- 5. off the pad
print("5. tank off the pad")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  check("on pad first: base_shield", st.builder.mode == "base_shield", st.builder.mode)
  inf.tanky = 142 * 256 + 128
  B.set_mode(st, w, inf, goal)
  check("one square south: not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check("goal wall fields cleared", goal.shield_wall_mx == nil and goal._bsa == nil)
end

-- 6. flee_to_base to another base
print("6. flee_to_base to another base, tank on a pad")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 118, 114, { tid = 14 })
  B.set_mode(st, w, inf, goal)
  check("not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- 7. hostile pad
print("7. hostile pad")
do
  reset(true)
  local st, w, inf, goal = mk("refuel_at_base", 118, 114, { owner = "hostile" })
  B.set_mode(st, w, inf, goal)
  check("not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- 8. pill rules (same as goals.lua)
print("8. pill rules")
-- The old rules: BASE_SHIELD_CLOSE_PILL off (test_base_shield_close_pill.lua).
C.BASE_SHIELD_CLOSE_PILL = false
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141, { pdist = 3, pmy = 138 })
  B.set_mode(st, w, inf, goal)
  check("firing pill 3 away: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  reset(true)
  st, w, inf, goal = mk("flee_to_base", 116, 141, { pdist = 3, pmy = 138, anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("calm pill 3 away: base_shield", st.builder.mode == "base_shield", st.builder.mode)
  reset(true)
  st, w, inf, goal = mk("flee_to_base", 116, 141, { pdist = 2, pmy = 139, anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("pill 2 away: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  reset(true)
  TER[140 * 256 + 116] = C.T_BUILDING
  st, w, inf, goal = mk("flee_to_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  check("wall square already a wall: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
end
C.BASE_SHIELD_CLOSE_PILL = true

-- 9. too few trees
print("9. too few trees")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141, { trees = C.BASE_SHIELD_BUILD_COST - 1 })
  B.set_mode(st, w, inf, goal)
  check("not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- 10. other goal kinds
print("10. other goal kinds on the pad")
do
  reset(true)
  local st, w, inf, goal = mk("capture_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  check("capture_base: not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

C.BASE_SHIELD_ANY_GOAL = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
