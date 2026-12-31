-- =========================================================================
-- test_bsv2_park_body_fit.lua -- C.BSV2_PARK_BODY_FIT (2026-12-11)
--
-- Arena ex14_harv_on t=2238-2440: pad (102,131), hostile pill (101,132),
-- shield wall (101,131). The v2 plan parked the tank at grid (1,1),
-- (102.325, 131.325), 83 wu from the wall. The engine keeps the tank's
-- centre 112 wu (tank_hit_radius) from every solid square, so the tank
-- could never reach that point: it rested at x 102.438 (grid (2,1)) and
-- never counted as arrived, so steering drove circles on the pad while the
-- pill's shells hit it.
--
-- Checks:
--   1. knob: on by default, off in KEEL, every keel_* preset and MAST.
--   2. wall standing, knob on: the park point is covered and the body fits.
--   3. wall standing, knob off: the old pick (1,1), body does not fit.
--   4. no wall yet, knob on: the planned wall counts as solid; park fits.
--   5. steering: the tank at its rest spot against the wall is arrived
--      (knob on), but chases the old point (knob off).
--
-- Run from this directory:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_bsv2_park_body_fit.lua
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
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local V2     = require("base_shield_v2")
local U      = require("util")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
local PILLSQ = {}
-- A bare true marks a live pill (fast_setup's solid test reads a pill table).
require("pill_cover").pill_on_square = function(_, mx, my)
  local p = PILLSQ[my * 256 + mx]
  if p == true then return { mx = mx, my = my, health = 15 } end
  return p
end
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

local TX, TY = 102, 131
local function mk(pills, opts)
  opts = opts or {}
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 8, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 25, armour = 10,
                 player_number = 1, objects = {}, base = { x = TX, y = TY } }
  local goal = { kind = opts.kind or "refuel_at_base", mx = TX, my = TY, target_id = 12 }
  local pt = {}
  for i, p in ipairs(pills) do
    local pill = { mx = p[1], my = p[2], anger = p.anger or 0, owner = "hostile", health = 15 }
    pt[#pt + 1] = { pill = pill, id = 14 + i, dist = math.abs(p[1] - TX) + math.abs(p[2] - TY),
                    anger = pill.anger }
  end
  local state = { tick = 2197, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {}, pill_threats = pt } }
  local b12 = { mx = TX, my = TY, owner = "friendly" }
  local world = { pills = {}, bases = { [12] = b12 }, pill_at = {},
                  base_at = { [TY * 256 + TX] = { id = 12, base = b12 } } }
  return state, world, info, goal
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for k in pairs(PILLSQ) do PILLSQ[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = true
  C.BASE_SHIELD_CLOSE_PILL = true
  C.BASE_SHIELD_CLOSE_PARK = true
  C.BASE_SHIELD_SUSTAIN = false
  C.BASE_SHIELD_V2_PLAN = true
  C.BASE_SHIELD_V2_SCHED = false
  C.BASE_SHIELD_V2_STAY = false
  C.SHOT_SIM_ENGINE_EXACT = true
end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end
local function sq(w) return w and string.format("(%d,%d)", w.mx, w.my) or "nil" end
-- park point and its in-grid neighbours all covered (pk.cov bits)
local function nine_covered(pk)
  for dj = -1, 1 do
    for di = -1, 1 do
      local i, j = pk.i + di, pk.j + dj
      if i >= 0 and i <= 4 and j >= 0 and j <= 4
         and bit.band(pk.cov, bit.lshift(1, j * 5 + i)) == 0 then return false end
    end
  end
  return true
end
local function plan(pmx, pmy, others)
  local st, w = mk({ { pmx, pmy } })
  return V2.plan(st, w, { mx = pmx, my = pmy }, TX, TY, others)
end


local FS = require("fast_setup")
local S = require("steering")
local PMX, PMY, WMX, WMY = 101, 132, 101, 131

-- plan with the pill and (when wall) the wall standing; returns walls, pk, world
local function plan_case(wall)
  reset()
  if wall then TER[WMY * 256 + WMX] = C.T_BUILDING end
  PILLSQ[PMY * 256 + PMX] = { mx = PMX, my = PMY, health = 15 }
  local st, w, inf, goal = mk({ { PMX, PMY } })
  local walls, pk = V2.plan(st, w, { mx = PMX, my = PMY }, TX, TY, nil)
  return walls, pk, w, st, inf, goal
end
-- the body fits at the park point, with the planned walls counted solid
local function park_fits(pk, w, walls)
  local solid0 = FS._solid_fn(w)
  local solid = function(mx, my)
    for _, s in ipairs(walls or {}) do
      if s.mx == mx and s.my == my then return true end
    end
    return solid0(mx, my)
  end
  local _, _, wx, wy = V2.grid_point(TX, TY, pk.i, pk.j)
  return FS.body_fit(wx, wy, C.TANK_HIT_RADIUS_WU or 112, solid)
end
local function park_covered(pk)
  return bit.band(pk.cov, bit.lshift(1, pk.j * 5 + pk.i)) ~= 0
end

local K0 = C.BSV2_PARK_BODY_FIT
print("1. knob")
check("default on", C.BSV2_PARK_BODY_FIT == true)
check("KEEL off", C.PRESETS.keel.BSV2_PARK_BODY_FIT == false)
check("MAST off", C.PRESETS.mast.BSV2_PARK_BODY_FIT == false)
for name, p in pairs(C.PRESETS) do
  if type(p) == "table" and name:match("^keel") then
    check("preset " .. name .. " off", p.BSV2_PARK_BODY_FIT == false, p.BSV2_PARK_BODY_FIT)
  end
end

print("2. wall standing, knob on")
C.BSV2_PARK_BODY_FIT = true
do
  local walls, pk, w = plan_case(true)
  check("a plan", pk ~= nil)
  if pk then
    check("park covered", park_covered(pk))
    check("body fits at the park point", park_fits(pk, w, walls), pk.i .. "," .. pk.j)
    check("pk.fit = true", pk.fit == true, pk.fit)
    check("park (2,1)", pk.i == 2 and pk.j == 1, pk.i .. "," .. pk.j)
  end
end

print("3. wall standing, knob off (old pick)")
C.BSV2_PARK_BODY_FIT = false
do
  local walls, pk, w = plan_case(true)
  check("a plan", pk ~= nil)
  if pk then
    check("park (1,1)", pk.i == 1 and pk.j == 1, pk.i .. "," .. pk.j)
    check("body does not fit (the bug)", not park_fits(pk, w, walls))
    check("pk.fit unset", pk.fit == nil, pk.fit)
  end
end

print("4. no wall yet, knob on: the planned wall counts as solid")
C.BSV2_PARK_BODY_FIT = true
do
  local walls, pk, w = plan_case(false)
  check("plans wall (101,131)", walls and walls[1] and walls[1].mx == WMX and walls[1].my == WMY,
        walls and walls[1] and (walls[1].mx .. "," .. walls[1].my))
  if pk then
    check("park covered", park_covered(pk))
    check("body fits with the wall up", park_fits(pk, w, walls), pk.i .. "," .. pk.j)
  end
  C.BSV2_PARK_BODY_FIT = false
  local walls0, pk0, w0 = plan_case(false)
  check("knob off: same wall", walls0 and walls0[1] and walls0[1].mx == WMX and walls0[1].my == WMY)
  check("knob off: park does not fit with the wall up", pk0 and not park_fits(pk0, w0, walls0))
end

print("5. steering at the rest spot against the wall")
-- ex14_harv_on t=2188: the tank at (102.438, 131.312), pressed on the wall.
local RX, RY = TX * 256 + 112, TY * 256 + 80
for _, on in ipairs({ true, false }) do
  C.BSV2_PARK_BODY_FIT = on
  local _, pk, _, st, inf, goal = plan_case(true)
  inf.tankx, inf.tanky = RX, RY
  local x, y = S.bsc_park_target(st, inf, goal, pk)
  if on then
    check("knob on: arrived (brake, nil)", x == nil, x)
  else
    check("knob off: still chases the point", x ~= nil, x)
  end
end

C.BSV2_PARK_BODY_FIT = K0
print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
