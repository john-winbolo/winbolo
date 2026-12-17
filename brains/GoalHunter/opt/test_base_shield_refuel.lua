-- =========================================================================
-- test_base_shield_refuel.lua -- standalone unit tests (2026-12-05) for
-- C.BASE_SHIELD_REFUEL_KIND_FIX. goals.lua sets goal.base_shield and the
-- wall square on the refuel_at_base goal, but builder.set_mode only took
-- base_shield mode for goal kind "none", so the proactive wall was never
-- built. Debug session 20261205_131558_1_shakedown_bcb player0: pick=
-- base_shield every tick from brain tick 2400, builder home, 6 trees.
--   1. knobs: default true, KEEL and MAST false.
--   2. knob on: refuel_at_base + base_shield fields -> b.mode base_shield
--      with the wall target; decide() sends BUILD on the wall square; the
--      builder pool reads the mode as mode_owned (no pool job over it).
--   3. knob off: b.mode stays opportunistic, no wall target (old gate).
--   4. knob on, too few trees: no base_shield mode.
--   5. knob on, the wall would leave the tank no way off the base: no
--      base_shield mode, BASE_SHIELD_NO_EXIT logged once.
--   6. kind "none" still takes base_shield (old path), knob on or off.
-- No engine: terrain and the walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_refuel.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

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

-- Base (and tank) at (100,100); calm pill to the north at (100,93); the
-- goals.lua wall square is (100,99).
local BX, BY, WX, WY = 100, 100, 100, 99
local function mk(kind, trees)
  local info = { tankx = BX * 256 + 128, tanky = BY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = trees or 6, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 40, armour = 40,
                 player_number = 0, objects = {} }
  local goal = { kind = kind, mx = BX, my = BY,
                 base_shield = true, shield_wall_mx = WX, shield_wall_my = WY }
  local state = { tick = 2400, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, pill_threats = {},
                           enemy_tanks = {} } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info, goal
end
local function reset(knob)
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_REFUEL_KIND_FIX = knob
end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("BASE_SHIELD_REFUEL_KIND_FIX default true", C.BASE_SHIELD_REFUEL_KIND_FIX == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.BASE_SHIELD_REFUEL_KIND_FIX == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.BASE_SHIELD_REFUEL_KIND_FIX == false)

-- ── 2. knob on: refuel_at_base takes base_shield and builds ──────────────
print("2. knob on, refuel_at_base")
do
  reset(true)
  local st, w, inf, goal = mk("refuel_at_base", 6)
  B.set_mode(st, w, inf, goal)
  local b = st.builder
  check("b.mode == base_shield", b.mode == "base_shield", b.mode)
  check("wall target (100,99)", b.wall_target and b.wall_target.mx == WX and b.wall_target.my == WY,
        b.wall_target and (b.wall_target.mx .. "," .. b.wall_target.my))
  local ok, why = BP.eligibility(st, w, inf, st.tick)
  check("builder pool: mode_owned (base_shield)", ok == false and tostring(why):find("mode_owned %(base_shield%)") ~= nil,
        tostring(ok) .. " " .. tostring(why))
  local saved_rung = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved_rung
  check("decide: BUILD on (100,99)", c and c.action == BUILDMODE_BUILD and c.x == WX and c.y == WY, fmt(c))
end

-- ── 3. knob off: old gate ────────────────────────────────────────────────
print("3. knob off")
do
  reset(false)
  local st, w, inf, goal = mk("refuel_at_base", 6)
  B.set_mode(st, w, inf, goal)
  check("b.mode not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check("b.mode opportunistic (refuel_at_base default)", st.builder.mode == "opportunistic", st.builder.mode)
  check("no wall target", st.builder.wall_target == nil)
end

-- ── 4. knob on, too few trees ────────────────────────────────────────────
print("4. knob on, too few trees")
do
  reset(true)
  local st, w, inf, goal = mk("refuel_at_base", C.BASE_SHIELD_BUILD_COST - 1)
  B.set_mode(st, w, inf, goal)
  check("b.mode not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- ── 5. knob on, the wall would trap the tank on the base ─────────────────
print("5. knob on, no way off the base")
do
  reset(true)
  TER[BY * 256 + (BX + 1)] = C.T_BUILDING
  TER[BY * 256 + (BX - 1)] = C.T_DEEPSEA
  TER[(BY + 1) * 256 + BX] = C.T_HALFBUILD
  local st, w, inf, goal = mk("refuel_at_base", 6)
  B.set_mode(st, w, inf, goal)
  check("b.mode not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("BASE_SHIELD_NO_EXIT logged once",
          count_log("^BASE_SHIELD_NO_EXIT t=2400 base=%(100,100%) wall=%(100,99%)$") == 1
          and count_log("BASE_SHIELD_NO_EXIT") == 1, count_log("BASE_SHIELD_NO_EXIT"))
  end
  -- one river square is enough to drive off
  reset(true)
  TER[BY * 256 + (BX + 1)] = C.T_BUILDING
  TER[BY * 256 + (BX - 1)] = C.T_DEEPSEA
  TER[(BY + 1) * 256 + BX] = C.T_RIVER
  st, w, inf, goal = mk("refuel_at_base", 6)
  B.set_mode(st, w, inf, goal)
  check("river exit left: base_shield", st.builder.mode == "base_shield", st.builder.mode)
  check("exit_ok: only the wall side open -> false",
        (function()
          reset(true)
          TER[BY * 256 + (BX + 1)] = C.T_BUILDING
          TER[BY * 256 + (BX - 1)] = C.T_BUILDING
          TER[(BY + 1) * 256 + BX] = C.T_BUILDING
          return B.base_shield_exit_ok({ pills = {}, pill_at = {} }, BX, BY, WX, WY) == false
        end)())
end

-- ── 6. kind "none": the old path ─────────────────────────────────────────
print("6. kind none")
for _, knob in ipairs({ true, false }) do
  reset(knob)
  local st, w, inf, goal = mk("none", 6)
  B.set_mode(st, w, inf, goal)
  check("kind none, knob " .. tostring(knob) .. ": base_shield", st.builder.mode == "base_shield", st.builder.mode)
end

C.BASE_SHIELD_REFUEL_KIND_FIX = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
