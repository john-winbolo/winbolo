-- =========================================================================
-- test_base_shield_close_pill.lua -- standalone unit tests (2026-12-06) for
-- C.BASE_SHIELD_CLOSE_PILL. The base shield (BASE_SHIELD_ANY_GOAL) also
-- takes a pill closer than BASE_SHIELD_MIN_DIST, or a firing pill 3 away,
-- when walls next to the pad stop its shells to the whole pad. Debug session
-- 20261206_014555_1_shakedown_bcb bot1: refuel_at_base #12 (102,131), pill
-- #15 (101,132) on the pad corner, 8 trees, no wall, dead at 2410.
--   1. knobs: default true, KEEL and MAST false, C_NAMES.
--   2. the case: pill on the pad corner (101,132), BASE_SHIELD_CLOSE_PARK
--      off. No wall next to the pad stops every shell (the pad centre stays
--      open), so no shield; BASE_SHIELD_CLOSE_SKIP logged once, open=7/25.
--   3. straight dist 2 (100,131): wall (101,131), decide BUILD there,
--      BASE_SHIELD_CLOSE logged once.
--   4. firing pill 3 straight (99,131): wall (101,131).
--   5. firing pill (100,132), dist 3: wall (101,132), the corner square.
--   6. pill next to the pad (101,131): skip.
--   7. knob off: dist 2 straight -> no shield (old rule).
--   8. wall already up: no shield. Wall square is river: skip.
--   9. two-wall plan (planner, pill (99,132)): (101,131)+(101,132); with
--      the first built, the plan is the second.
--  10. BUILDER_CERTAIN_DEATH still stops the trip.
--  11. took-damage pick in decide keeps the close plan's wall.
--  12. BASE_SHIELD_CLOSE_PARK (2026-12-06): knobs; the case builds the
--      corner wall (102,132) and parks on grid (3,3); log; edge-to-edge pill
--      still skips; wall up -> park only, with no trees; steering
--      refuel_park_target drives to the point, brakes there, stays on a
--      covered point, aims again from an open one; other pad: no override.
-- The shell walk is a Lua port of the engine's (shells.c, util.c, classic
-- rules) standing in for cpf_simulate_shot_with_tanks. Terrain and the LGM
-- walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_close_pill.lua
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

-- Engine pill-shell walk (classic rules: shell_speed 32, shell_start_add 5,
-- shell_life 8, pill_fire_length 8.375, tank_hit_radius 112). utilCalcAngle
-- aim, utilCalcDistance start offset, 24.8 step, tank circle before the
-- square on each step (brain_pathfinder.c simulate_shot_walk_tanks).
local R2PI = 2.0 * 3.14159
local function rnd(v) if v >= 0 then return math.floor(v + 0.5) else return -math.floor(-v + 0.5) end end
local function calc_angle(x1, y1, x2, y2)
  local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
  local a = (gy ~= 0) and math.atan(gx / gy) or math.pi / 2
  local r = (256.0 / 360.0) * ((a / R2PI) * 360.0)
  if x2 - x1 <= 0 and y2 - y1 <= 0 then r = 256.0 - r
  elseif x2 - x1 > 0 and y2 - y1 >= 0 then r = 128.0 - r
  elseif x2 - x1 <= 0 and y2 - y1 >= 0 then r = r + 128.0 end
  return r
end
local SIM_CALLS = 0
_G.cpf_simulate_shot_with_tanks = function(ox, oy, tx, ty, shooter, sight, tanks, owner)
  SIM_CALLS = SIM_CALLS + 1
  local ang = calc_angle(ox, oy, tx, ty) - 64
  if ang < 0 then ang = ang + 256.0 end
  local d = ((360.0 / 256.0) * ang / 360.0) * R2PI
  local x = ox + 5 * rnd(32 * math.cos(d))
  local y = oy + 5 * rnd(32 * math.sin(d))
  local xs, ys = rnd(32 * math.cos(d) * 256.0), rnd(32 * math.sin(d) * 256.0)
  local xa, ya = 0, 0
  local out = { { mx = math.floor(ox / 256), my = math.floor(oy / 256), hit_type = 0, hit_id = 0 } }
  local lx, ly = out[1].mx, out[1].my
  local mx, my = math.floor(x / 256), math.floor(y / 256)
  if mx ~= lx or my ~= ly then
    out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
  end
  for _ = 1, 1 + math.floor(8 * 8.375) - 5 do
    xa, ya = xa + xs, ya + ys
    local xm, ym = math.floor(xa / 256), math.floor(ya / 256)
    xa, ya = xa - xm * 256, ya - ym * 256
    x, y = x + xm, y + ym
    for i = 1, #tanks do
      local t = tanks[i]
      if t.player_num ~= owner then
        local dx, dy = t.wx - x, t.wy - y
        if math.abs(dx) < 112 and math.abs(dy) < 112 and dx * dx + dy * dy < 112 * 112 then
          out[#out + 1] = { mx = math.floor(x / 256), my = math.floor(y / 256), hit_type = 1, hit_id = t.player_num }
          return out
        end
      end
    end
    mx, my = math.floor(x / 256), math.floor(y / 256)
    if mx ~= lx or my ~= ly then
      out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
    end
  end
  return out
end

local C      = require("constants")
-- 2026-12-06: these checks pin the rules before BASE_SHIELD_V2_* (the v2
-- rules have their own tests, test_base_shield_v2*.lua).
C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = false, false, false
-- 2026-12-11: and the old fallback wall picks (test_base_shield_pick_order.lua
-- has the BASE_SHIELD_PICK_ORDER checks).
C.BASE_SHIELD_PICK_ORDER = false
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

-- Case map: friendly base #12 at (102,131) = the tank square.
local TX, TY = 102, 131
local function mk(pmx, pmy, opts)
  opts = opts or {}
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 8, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 25, armour = 10,
                 player_number = 1, objects = {},
                 base = { x = TX, y = TY } }
  local goal = { kind = opts.kind or "refuel_at_base", mx = TX, my = TY, target_id = 12 }
  local pill = { mx = pmx, my = pmy, anger = opts.anger or 0, owner = "hostile", health = 15 }
  local pdist = math.abs(pmx - TX) + math.abs(pmy - TY)   -- perception: U.mdist
  local state = { tick = 2197, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {},
                           pill_threats = { { pill = pill, id = 15,
                             dist = pdist, anger = pill.anger } } } }
  local b12 = { mx = TX, my = TY, owner = "friendly" }
  local world = { pills = {}, bases = { [12] = b12 }, pill_at = {},
                  base_at = { [TY * 256 + TX] = { id = 12, base = b12 } } }
  return state, world, info, goal
end
local function reset(knob)
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = true
  C.BASE_SHIELD_CLOSE_PILL = knob
end
local function wall_is(b, x, y)
  return b.wall_target and b.wall_target.mx == x and b.wall_target.my == y
end
local function wt(b) return b.wall_target and (b.wall_target.mx .. "," .. b.wall_target.my) or "nil" end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end

print("1. knobs")
check("BASE_SHIELD_CLOSE_PILL default true", C.BASE_SHIELD_CLOSE_PILL == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.BASE_SHIELD_CLOSE_PILL == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.BASE_SHIELD_CLOSE_PILL == false)
check("pool_render C_NAMES lists it", (function()
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "BASE_SHIELD_CLOSE_PILL" then return true end
  end
  return false
end)())

print("2. the case: pill (101,132) on the pad corner (park knob off)")
for _, anger in ipairs({ 0, 1.0 }) do
  reset(true)
  C.BASE_SHIELD_CLOSE_PARK = false
  local st, w, inf, goal = mk(101, 132, { anger = anger })
  B.set_mode(st, w, inf, goal)
  check("anger " .. anger .. ": no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("anger " .. anger .. ": SKIP logged once, open 7/25",
          count_log("^BASE_SHIELD_CLOSE_SKIP t=2197 pad=%(102,131%) pill=%(101,132%) dist=2 anger=" ..
                    string.format("%.2f", anger) .. " open=7/25") == 1
          and count_log("BASE_SHIELD_CLOSE_SKIP") == 1, LOG[1])
  end
  check("anger " .. anger .. ": no BASE_SHIELD_CLOSE", count_log("^BASE_SHIELD_CLOSE t=") == 0)
end

C.BASE_SHIELD_CLOSE_PARK = true

print("3. straight dist 2 (100,131)")
do
  reset(true)
  local st, w, inf, goal = mk(100, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  local b = st.builder
  check("base_shield", b.mode == "base_shield", b.mode)
  check("wall (101,131)", wall_is(b, 101, 131), wt(b))
  check("b.close_shield", b.close_shield == true)
  local c = decide(st, w, inf)
  check("decide: BUILD on (101,131)", c and c.action == BUILDMODE_BUILD and c.x == 101 and c.y == 131, fmt(c))
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("BASE_SHIELD_CLOSE logged once",
          count_log("^BASE_SHIELD_CLOSE t=2197 pad=%(102,131%) pill=%(100,131%) dist=2 anger=0.00 walls=%(101,131%) trees=8$") == 1
          and count_log("^BASE_SHIELD_CLOSE ") == 1, count_log("BASE_SHIELD_CLOSE"))
  end
  local n = SIM_CALLS
  B.set_mode(st, w, inf, goal)
  check("shell walks cached (no new walks)", SIM_CALLS == n, SIM_CALLS - n)
end

print("4. firing pill 3 straight (99,131)")
do
  reset(true)
  local st, w, inf, goal = mk(99, 131, { anger = 1.0 })
  B.set_mode(st, w, inf, goal)
  check("base_shield, wall (101,131)", st.builder.mode == "base_shield" and wall_is(st.builder, 101, 131), wt(st.builder))
  reset(false)
  B.set_mode(st, w, inf, goal)
  check("knob off: no shield (old rule: firing needs 4)", st.builder.mode ~= "base_shield", st.builder.mode)
end

print("5. firing pill (100,132), dist 3")
do
  reset(true)
  local st, w, inf, goal = mk(100, 132, { anger = 1.0 })
  B.set_mode(st, w, inf, goal)
  check("base_shield, wall (101,132)", st.builder.mode == "base_shield" and wall_is(st.builder, 101, 132), wt(st.builder))
end

print("6. pill next to the pad (101,131)")
do
  reset(true)
  local st, w, inf, goal = mk(101, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  if HAS_PRINT2 then
    check("SKIP open=25/25", count_log("pill=%(101,131%) dist=1 anger=0.00 open=25/25") == 1, LOG[1])
  end
end

print("7. knob off: dist 2 straight")
do
  reset(false)
  local st, w, inf, goal = mk(100, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check("no close logs", count_log("BASE_SHIELD_CLOSE") == 0)
end

print("8. wall already up / wall square is river")
do
  reset(true)
  TER[131 * 256 + 101] = C.T_BUILDING
  local st, w, inf, goal = mk(100, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("wall up: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check("wall up: no SKIP log", count_log("BASE_SHIELD_CLOSE_SKIP") == 0)
  reset(true)
  TER[131 * 256 + 101] = C.T_RIVER
  st, w, inf, goal = mk(100, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("river: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  if HAS_PRINT2 then
    check("river: SKIP logged", count_log("BASE_SHIELD_CLOSE_SKIP") == 1)
  end
end

print("9. two-wall plan (planner, pill (99,132))")
do
  reset(true)
  local st, w = mk(99, 132, { anger = 1.0 })
  local walls = B.base_shield_close_plan(st, w, { mx = 99, my = 132, anger = 1.0 }, 102, 131, 4)
  check("two walls", walls and #walls == 2, walls and #walls)
  local set = {}
  for _, q in ipairs(walls or {}) do set[q.mx .. "," .. q.my] = true end
  check("(101,131) and (101,132)", set["101,131"] and set["101,132"])
  TER[walls[1].my * 256 + walls[1].mx] = C.T_BUILDING
  local w2 = B.base_shield_close_plan(st, w, { mx = 99, my = 132, anger = 1.0 }, 102, 131, 4)
  check("first built: plan is the other one", w2 and #w2 == 1 and w2[1].mx == walls[2].mx and w2[1].my == walls[2].my,
        w2 and #w2)
  check("both exits kept: exit_ok", B.base_shield_exit_ok(w, 102, 131, 101, 131, 101, 132) == true)
end

print("10. BUILDER_CERTAIN_DEATH still stops the trip")
do
  reset(true)
  local st, w, inf, goal = mk(100, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  local saved = danger.lgm_certain_death
  danger.lgm_certain_death = function() return { why = "shell_will_hit", src = "pill", eta = 3 } end
  local c = decide(st, w, inf)
  danger.lgm_certain_death = saved
  check("no BUILD on (101,131)", not (c and c.action == BUILDMODE_BUILD and c.x == 101 and c.y == 131), fmt(c))
end

print("11. took-damage pick keeps the close wall")
do
  reset(true)
  local st, w, inf, goal = mk(100, 131, { anger = 0 })
  -- A second, far pill the old took-damage pick would face.
  st.perc.pill_threats[2] = { pill = { mx = 102, my = 136, anger = 0, owner = "hostile", health = 15 },
                              id = 3, dist = 5, anger = 0 }
  B.set_mode(st, w, inf, goal)
  st.took_damage_this_tick = true
  local c = decide(st, w, inf)
  check("BUILD on (101,131)", c and c.action == BUILDMODE_BUILD and c.x == 101 and c.y == 131, fmt(c))
end

print("12. BASE_SHIELD_CLOSE_PARK")
check("BASE_SHIELD_CLOSE_PARK default true", C.BASE_SHIELD_CLOSE_PARK == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.BASE_SHIELD_CLOSE_PARK == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.BASE_SHIELD_CLOSE_PARK == false)
check("pool_render C_NAMES lists it", (function()
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "BASE_SHIELD_CLOSE_PARK" then return true end
  end
  return false
end)())
local S = require("steering")
local PARK_LOG = "^BASE_SHIELD_CLOSE_PARK t=2197 pad=%(102,131%) pill=%(101,132%) walls=%(102,132%) "
  .. "park=%(102%.675,131%.675%) grid=%(3,3%) covered=9/25 nbrs=7$"
for _, anger in ipairs({ 0, 1.0 }) do
  reset(true)
  local st, w, inf, goal = mk(101, 132, { anger = anger })
  B.set_mode(st, w, inf, goal)
  local b = st.builder
  check("anger " .. anger .. ": base_shield, wall (102,132)", b.mode == "base_shield" and wall_is(b, 102, 132), wt(b))
  local P = goal._bsc_park
  check("anger " .. anger .. ": park grid (3,3) on pad 12", P and P.i == 3 and P.j == 3 and P.bmx == 102 and P.bmy == 131,
        P and (P.i .. "," .. P.j))
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("anger " .. anger .. ": PARK logged once", count_log(PARK_LOG) == 1 and count_log("BASE_SHIELD_CLOSE_PARK") == 1, LOG[1])
    check("anger " .. anger .. ": BASE_SHIELD_CLOSE logged, no SKIP",
          count_log("^BASE_SHIELD_CLOSE t=2197 .* walls=%(102,132%) ") == 1 and count_log("SKIP") == 0)
  end
  local c = decide(st, w, inf)
  check("anger " .. anger .. ": decide BUILD on (102,132)", c and c.action == BUILDMODE_BUILD and c.x == 102 and c.y == 132, fmt(c))
end
do
  -- wall built, no trees left: park point only, no shield, no SKIP
  reset(true)
  TER[132 * 256 + 102] = C.T_BUILDING
  local st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  B.set_mode(st, w, inf, goal)
  check("wall up, 0 trees: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  local P = goal._bsc_park
  check("wall up, 0 trees: park grid (3,3)", P and P.i == 3 and P.j == 3)
  if HAS_PRINT2 then
    check("wall up: PARK logged", count_log(PARK_LOG) == 1, LOG[1])
  end
  -- half-built wall still counts
  reset(true)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  B.set_mode(st, w, inf, goal)
  check("half wall: park grid (3,3)", goal._bsc_park and goal._bsc_park.i == 3)
  -- other corner already a wall: it is the cover, park in its triangle
  reset(true)
  TER[131 * 256 + 101] = C.T_BUILDING
  st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  B.set_mode(st, w, inf, goal)
  P = goal._bsc_park
  check("(101,131) up: no new wall, park grid (1,1)", st.builder.mode ~= "base_shield" and P and P.i == 1 and P.j == 1,
        P and (P.i .. "," .. P.j))
  -- (102,132) is river: wall (101,131), park (1,1)
  reset(true)
  TER[132 * 256 + 102] = C.T_RIVER
  st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  B.set_mode(st, w, inf, goal)
  P = goal._bsc_park
  check("(102,132) river: wall (101,131), park (1,1)",
        wall_is(st.builder, 101, 131) and P and P.i == 1 and P.j == 1, wt(st.builder))
  -- too few trees and no wall up: no park
  reset(true)
  st, w, inf, goal = mk(101, 132, { anger = 1.0, trees = 0 })
  B.set_mode(st, w, inf, goal)
  check("no trees, no wall: no park", goal._bsc_park == nil)
  -- edge to edge: no cover from any wall, skip
  reset(true)
  st, w, inf, goal = mk(101, 131, { anger = 1.0 })
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("edge pill (101,131): no park, SKIP open=25/25",
          goal._bsc_park == nil and count_log("pill=%(101,131%) dist=1 anger=1.00 open=25/25") == 1, LOG[1])
  end
  -- full plan cases keep no park point
  reset(true)
  st, w, inf, goal = mk(100, 131, { anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("full plan (100,131): no park point", goal._bsc_park == nil and wall_is(st.builder, 101, 131))
  -- flee_to_base on that pad
  reset(true)
  st, w, inf, goal = mk(101, 132, { anger = 1.0, kind = "flee_to_base" })
  B.set_mode(st, w, inf, goal)
  check("flee_to_base: park grid (3,3)", goal._bsc_park and goal._bsc_park.i == 3)
  -- knob off: no park
  reset(true)
  C.BASE_SHIELD_CLOSE_PARK = false
  st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  goal._bsc_park = { bmx = 102, bmy = 131 }
  B.set_mode(st, w, inf, goal)
  check("knob off: no shield, park cleared", st.builder.mode ~= "base_shield" and goal._bsc_park == nil)
  C.BASE_SHIELD_CLOSE_PARK = true
end
do
  -- steering: the park point overrides the refuel park
  reset(true)
  local st, w, inf, goal = mk(101, 132, { anger = 1.0 })
  B.set_mode(st, w, inf, goal)
  local P = goal._bsc_park
  inf.tankx, inf.tanky = TX * 256 + 128, TY * 256 + 128   -- pad centre (2,2): open
  local px, py = S.refuel_park_target(st, w, inf, goal)
  check("centre: drive to the park point", px == P.wx and py == P.wy, tostring(px) .. "," .. tostring(py))
  inf.tankx, inf.tanky = P.wx + 10, P.wy - 10                -- at the point
  px = S.refuel_park_target(st, w, inf, goal)
  check("at the point: brake (nil)", px == nil and goal._bsc_arrived == true, px)
  inf.tankx, inf.tanky = math.floor((TX + 0.85) * 256), math.floor((TY + 0.85) * 256)  -- (4,4) covered
  px = S.refuel_park_target(st, w, inf, goal)
  check("coast to covered (4,4): still braked", px == nil, px)
  inf.tankx, inf.tanky = math.floor((TX + 0.5) * 256), math.floor((TY + 0.5) * 256)    -- (2,2) open
  px = S.refuel_park_target(st, w, inf, goal)
  check("coast to open (2,2): aim again", px == P.wx and goal._bsc_arrived == nil, px)
  inf.tankx, inf.tanky = math.floor((TX + 0.85) * 256), math.floor((TY + 0.85) * 256)
  px = S.refuel_park_target(st, w, inf, goal)
  check("not arrived, on covered (4,4): keep driving to (3,3)", px == P.wx, px)
  goal.mx, goal.my = 110, 120   -- refuel goal for another base
  px = S.refuel_park_target(st, w, inf, goal)
  check("other goal base: no shield override", px ~= P.wx, px)
end

C.BASE_SHIELD_CLOSE_PILL = true
C.BASE_SHIELD_CLOSE_PARK = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
