-- =========================================================================
-- test_base_shield_pick_order.lua -- standalone unit tests (2026-12-11) for
-- C.BASE_SHIELD_PICK_ORDER. The base shield's fallback rules (the far-pill
-- side wall and the close-pill plan, used when the v2 plan has none) rank
-- the wall choices in the v2 order: a safe park spot (all 8 grid
-- neighbours covered), fewer new walls, no forest square, shorter builder
-- walk (road and grass the same), then more covered pad points. Both rules
-- give the tank a park spot on the covered part of the pad.
--   1. knobs: default true, KEEL and MAST false.
--   2. firing pill at (2,1): side wall (1,0), park on a covered point with
--      8 covered neighbours (the 5 open points are not the park point).
--   3. firing pill at (2,2): diagonal wall (1,1), covers all 25 points.
--   4. calm far pill at (5,5): diagonal wall (1,1) with a park point (the
--      side wall gives no safe spot); knob off: side square, no park.
--   5. calm far pill at (5,2): side wall (1,0) and a park point.
--   6. ties (synthetic shells): side beats diagonal at equal cover; a
--      forest square ranks lower; road and grass tie (square order).
--   7. fewest walls: two walls only when no single wall gives a safe spot.
--   8. knob off: the old picks ((2,2) close plan; (3,1) two walls).
-- The shell walk is test_base_shield_close_pill.lua's Lua port of the
-- engine's (shells.c, util.c, classic rules).
--
-- Run from this directory with the LuaJIT built beside the game:
--   luajit test_base_shield_pick_order.lua
-- =========================================================================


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
-- the fallback rules only (v2 has its own tests)
C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = false, false, false
local B      = require("builder")
require("pill_cover").pill_on_square = function() return nil end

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

local TX, TY = 102, 131
local function reset(knob)
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_PICK_ORDER = knob
end
local function world_of()
  return { pills = {}, bases = {}, pill_at = {},
           base_at = { [TY * 256 + TX] = { id = 1, base = { owner = "friendly" } } } }
end
-- base_shield_pick for one pill at offset (dx,dy) from the pad.
local function pick(dx, dy, anger)
  local pill = { mx = TX + dx, my = TY + dy, anger = anger, owner = "hostile" }
  local state = { tick = 1, perc = { pill_threats = {
    { pill = pill, dist = math.sqrt(dx * dx + dy * dy), anger = anger } } } }
  local p, d, wx, wy, walls, pk = B.base_shield_pick(state, TX, TY, world_of())
  return p, wx, wy, walls, pk
end
local function ws(walls)
  local t = {}
  for _, w in ipairs(walls or {}) do t[#t + 1] = string.format("(%d,%d)", w.mx - TX, w.my - TY) end
  return table.concat(t, "+")
end
local function covered(pk, i, j)
  return bit.band(pk.cov, bit.lshift(1, j * 5 + i)) ~= 0
end

print("1. knobs")
do
  local C0 = dofile("constants.lua")
  check("default true", C0.BASE_SHIELD_PICK_ORDER == true, C0.BASE_SHIELD_PICK_ORDER)
  check("KEEL false", C0.PRESETS.keel.BASE_SHIELD_PICK_ORDER == false)
  check("MAST false", C0.PRESETS.mast.BASE_SHIELD_PICK_ORDER == false)
end

print("2. firing pill at (2,1): side wall, park on the covered part")
do
  reset(true)
  local p, wx, wy, walls, pk = pick(2, 1, 1.0)
  check("picks the pill", p ~= nil)
  check("one wall (1,0)", ws(walls) == "(1,0)", ws(walls))
  check("first wall (103,131)", wx == 103 and wy == 131, tostring(wx) .. "," .. tostring(wy))
  check("park point set", pk ~= nil)
  check("park point covered", pk and covered(pk, pk.i, pk.j))
  check("park point: 8 covered neighbours", pk and pk.nb == 8, pk and pk.nb)
  check("5 points stay open", pk and pk.n - pk.ncov == 5, pk and (pk.n - pk.ncov))
  check("park world point on the pad", pk and math.floor(pk.wx / 256) == TX
        and math.floor(pk.wy / 256) == TY)
  check("wall mask is the side square only", pk and pk.wmask == bit.lshift(1, 2), pk and pk.wmask)
end

print("3. firing pill at (2,2): diagonal wall")
do
  reset(true)
  local _, wx, wy, walls, pk = pick(2, 2, 1.0)
  check("one wall (1,1)", ws(walls) == "(1,1)", ws(walls))
  check("covers all 25", pk and pk.ncov == 25, pk and pk.ncov)
end

print("4. calm far pill at (5,5): diagonal wall + park")
do
  reset(true)
  local p, wx, wy, walls, pk = pick(5, 5, 0)
  check("picks the pill", p ~= nil)
  check("one wall (1,1)", ws(walls) == "(1,1)", ws(walls))
  check("first wall (103,132)", wx == 103 and wy == 132, tostring(wx) .. "," .. tostring(wy))
  check("park point, 8 covered neighbours", pk and pk.nb == 8, pk and pk.nb)
  check("no SKIP line (quiet)", #LOG == 0, LOG[1])
  reset(false)
  p, wx, wy, walls, pk = pick(5, 5, 0)
  check("knob off: side square (103,131)", wx == 103 and wy == 131,
        tostring(wx) .. "," .. tostring(wy))
  check("knob off: no wall list, no park", walls == nil and pk == nil)
  reset(true)
  TER[(TY + 1) * 256 + TX + 1] = C.T_FOREST
  p, wx, wy, walls, pk = pick(5, 5, 0)
  check("forest on (1,1): still (1,1) (cover ranks first)", ws(walls) == "(1,1)", ws(walls))
end

print("5. calm far pill at (5,2): side wall + park")
do
  reset(true)
  local _, wx, wy, walls, pk = pick(5, 2, 0)
  check("one wall (1,0)", ws(walls) == "(1,0)", ws(walls))
  check("park point, 8 covered neighbours", pk and pk.nb == 8, pk and pk.nb)
end

-- Synthetic shells: masks[k] is the bit set of pad-neighbour squares
-- (BSC order: 1 N, 2 NE, 3 E, 4 SE, 5 S, 6 SW, 7 W, 8 NW) each shell enters.
local E, SE, S, N = 4, 8, 16, 1
local function masks_of(f)
  local m = {}
  for j = 0, 4 do for i = 0, 4 do m[#m + 1] = f(i, j) end end
  return m
end
local FAR = { mx = TX - 6, my = TY - 6 }   -- off every pad neighbour
local function order(masks)
  return B.bsc_order_plan({ tick = 1 }, world_of(), FAR, TX, TY, 8, masks, 1, true)
end

print("6. ties")
do
  reset(true)
  local walls = order(masks_of(function() return E + SE end))
  check("E or SE cover all: side (1,0) wins", ws(walls) == "(1,0)", ws(walls))
  TER[TY * 256 + TX + 1] = C.T_FOREST
  walls = order(masks_of(function() return E + SE end))
  check("E is forest: diagonal (1,1) wins", ws(walls) == "(1,1)", ws(walls))
  reset(true)
  TER[TY * 256 + TX + 1] = C.T_FOREST
  walls = order(masks_of(function() return E + S end))
  check("E forest, S grass: (0,1)", ws(walls) == "(0,1)", ws(walls))
  reset(true)
  TER[TY * 256 + TX + 1] = C.T_ROAD
  walls = order(masks_of(function() return E + S end))
  check("E road, S grass: tie, square order (1,0)", ws(walls) == "(1,0)", ws(walls))
  reset(true)
  TER[(TY + 1) * 256 + TX] = C.T_ROAD
  walls = order(masks_of(function() return E + S end))
  check("E grass, S road: tie, square order (1,0)", ws(walls) == "(1,0)", ws(walls))
  reset(true)
  TER[TY * 256 + TX + 1] = C.T_BUILDING
  walls = order(masks_of(function() return E end))
  check("E wall stands and covers all: shielded (nil)", walls == nil, ws(walls))
end

print("7. fewest walls")
do
  reset(true)
  -- checkerboard: no single wall gives a safe spot, E + S does
  local walls, pk = order(masks_of(function(i, j) return (i + j) % 2 == 0 and E or S end))
  check("two walls (1,0)+(0,1)", ws(walls) == "(1,0)+(0,1)", ws(walls))
  check("park: 8 covered neighbours", pk and pk.nb == 8, pk and pk.nb)
  -- odd points no wall can cover: no pair is safe either, so one wall
  walls, pk = order(masks_of(function(i, j) return (i + j) % 2 == 0 and E or 0 end))
  check("no safe spot at all: one wall (1,0)", ws(walls) == "(1,0)", ws(walls))
  check("park on a covered point", pk and covered(pk, pk.i, pk.j))
  -- nothing coverable: no plan
  walls = order(masks_of(function() return 0 end))
  check("nothing coverable: nil", walls == nil)
end

print("8. knob off: old picks")
do
  reset(false)
  local _, wx, wy, walls, pk = pick(2, 2, 1.0)
  check("(2,2): old close plan (1,1), no park", ws(walls) == "(1,1)" and pk == nil, ws(walls))
  _, wx, wy, walls, pk = pick(3, 1, 1.0)
  check("(3,1): old two walls (1,0)+(1,1)", ws(walls) == "(1,0)+(1,1)", ws(walls))
  reset(true)
  _, wx, wy, walls, pk = pick(3, 1, 1.0)
  check("(3,1) knob on: one wall (1,0) with a safe park", ws(walls) == "(1,0)" and pk and pk.nb == 8,
        ws(walls))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
