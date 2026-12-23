-- =========================================================================
-- test_bp_lgm_trip_start.lua — standalone unit test (2026-12-05) for
-- builder_pool.lgm_trip's outbound walk start.
--
-- The case: debug session 20261204_221649_1_helm_vs_mast_bcb (Bob's Country
-- Bunker), bot1, brain ticks 8322-8349. The tank sat on (113,112); the
-- rebuild job for our dead pill #9 at (117,121) read `unreachable`.
-- cpf_lgm_travel_ticks_map starts the man on the CENTRE of the tank's
-- square, and from there the greedy walk goes into the crater (115,115) with
-- buildings to the south and east and sticks. The engine puts him down at
-- the tank's world position moved 16 WU toward the job (lgm.c
-- lgmApplyStartOffset), and from there he gets through.
--
-- The walk sim below is a Lua copy of brain_pathfinder.c lgmTravelTicksCore
-- (with the float TURNTYPE of utilCalcAngle / utilCalcDistance), run on the
-- terrain the recording holds at that tick (engine tick 16644). Live pill #5
-- at (119,117) blocks the man.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_bp_lgm_trip_start.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function() end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40

-- Round a double to the nearest float (TURNTYPE is a float), ties to even.
local function f32(v)
  if v == 0 then return 0 end
  local m, e = math.frexp(v)
  local s = m * 16777216
  local r = math.floor(s + 0.5)
  if r - s == 0.5 and r % 2 == 1 then r = r - 1 end
  return math.ldexp(r / 16777216, e)
end

-- Terrain x = 106..124, y = 106..124 (hex digit = terrain type), engine tick
-- 16644 of the recording. Grass outside it.
local X0, Y0 = 106, 106
local ROWS = {
  "4444877775757777777", -- y=106
  "4444477777777765557", -- y=107
  "4477474777777755551", -- y=108
  "8077444444444775571", -- y=109
  "7777777777774755711", -- y=110
  "5775557557774777711", -- y=111
  "5005755770004000711", -- y=112
  "5775575770044400711", -- y=113
  "5575577743744477741", -- y=114
  "7750877733044408144", -- y=115
  "5777777740004080119", -- y=116
  "5777777777774774414", -- y=117
  "7777700777774744111", -- y=118
  "7777777777774444911", -- y=119
  "4111117777777744911", -- y=120
  "1111111175777771114", -- y=121
  "4111111111777777111", -- y=122
  "4755551111117777111", -- y=123
  "7500555541117777114", -- y=124
}
local function terrain(mx, my)
  local row = ROWS[my - Y0 + 1]
  if not row or mx < X0 or mx >= X0 + #row then return 7 end
  return tonumber(row:sub(mx - X0 + 1, mx - X0 + 1), 16)
end
_G.get_terrain = terrain

-- brain_pathfinder.c lgm_man_speed[], plus the perception stamps: live pill
-- #5 blocks, dead pill #9 walks at road speed.
local MAN = { [0] = 0, 0, 4, 4, 16, 8, 4, 16, 0, 16, 0, 16, 0, 8, 0, 0 }
local function man_speed(mx, my)
  if mx == 119 and my == 117 then return 0 end
  if mx == 117 and my == 121 then return 16 end
  return MAN[terrain(mx, my)]
end
_G.cpf_lgm_man_speed = man_speed

local RAD = 2.0 * 3.14159
local function calc_angle(x1, y1, x2, y2)
  local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
  local a = math.atan(gx / gy)              -- gy == 0 gives pi/2, as in C
  a = (a / RAD) * 360.0
  local r = f32((256.0 / 360.0) * a)
  if x2 - x1 <= 0 and y2 - y1 <= 0 then r = f32(256.0 - r)
  elseif x2 - x1 > 0 and y2 - y1 >= 0 then r = f32(128 - r)
  elseif x2 - x1 <= 0 and y2 - y1 >= 0 then r = f32(r + 128) end
  return r
end
local function rnd(n) if n >= 0 then return math.floor(n + 0.5) end return -math.floor(-n + 0.5) end
local function calc_dist(angle, speed)
  angle = f32(angle - 64)
  if angle < 0 then angle = f32(angle + 256) end
  local d = ((360.0 / 256.0) * angle / 360.0) * RAD
  return rnd(speed * math.cos(d)), rnd(speed * math.sin(d))
end

-- lgmTravelTicksCore, from a world position.
local function walk(x, y, dx, dy, bx, by, maxt, stuck)
  local lbx, lby = bx, by
  local lastx, lasty = math.floor(x / 256), math.floor(y / 256)
  local same = 0
  for t = 1, maxt do
    local bmx, bmy = math.floor(x / 256), math.floor(y / 256)
    local was = (lbx ~= 0 or lby ~= 0) and bmx == lbx and bmy == lby
    local s
    if bmx == lbx and bmy == lby then s = 16 else s = man_speed(bmx, bmy) end
    if s == 0 then return -1 end
    local xa, ya = calc_dist(calc_angle(x, y, dx, dy), s)
    local nby = math.floor((y + ya) / 256)
    if man_speed(bmx, nby) > 0 or (bmx == lbx and nby == lby) then y = y + ya end
    local nbx = math.floor((x + xa) / 256)
    bmy = math.floor(y / 256)
    if man_speed(nbx, bmy) > 0 or (nbx == lbx and bmy == lby) then x = x + xa end
    if was and (math.floor(x / 256) ~= lbx or math.floor(y / 256) ~= lby) then
      lbx, lby = 0, 0
    end
    local cx, cy = math.floor(x / 256), math.floor(y / 256)
    if cx == lastx and cy == lasty then
      same = same + 1
      if same >= stuck then return -1 end
    else
      same, lastx, lasty = 0, cx, cy
    end
    if x - dx >= -16 and x - dx <= 16 and y - dy >= -16 and y - dy <= 16 then
      return t
    end
  end
  return -1
end

local CALLS = { map = 0, world = 0 }
_G.cpf_lgm_travel_ticks_map = function(smx, smy, dmx, dmy, bx, by, maxt, stuck)
  CALLS.map = CALLS.map + 1
  return walk(smx * 256 + 128, smy * 256 + 128, dmx * 256 + 128, dmy * 256 + 128,
              bx, by, maxt, stuck)
end
_G.cpf_lgm_travel_ticks = function(sx, sy, dx, dy, bx, by, maxt, stuck)
  CALLS.world = CALLS.world + 1
  return walk(sx, sy, dx, dy, bx, by, maxt, stuck)
end

local C  = require("constants")
local BP = require("builder_pool")

local pass, fail = 0, 0
local function check(name, cond, msg)
  if cond then pass = pass + 1; print("PASS  " .. name)
  else fail = fail + 1; print("FAIL  " .. name .. (msg and ("  " .. msg) or "")) end
end

local function trip(tankx, tanky)
  CALLS.map, CALLS.world = 0, 0
  local state = { tick = 8322 }
  local info = { tankx = tankx, tanky = tanky, inboat = false }
  return BP.lgm_trip(state, info, 117, 121)
end

-- 1. The bug as the brain saw it: from the centre of (113,112) the walk sim
--    sticks in the crater pocket at (115,115).
check("centre walk from (113,112) sticks",
      cpf_lgm_travel_ticks_map(113, 112, 117, 121, 117, 121, 2000, 150) == -1)
CALLS.map = 0

-- 2. t=8322: tank at world (29024, 28865) on (113,112). The job is reachable
--    from where the engine puts the man down.
do
  local out, total = trip(29024, 28865)
  check("t=8322 job is reachable", out ~= nil, "lgm_trip returned nil")
  check("t=8322 outbound about 204 ticks", out and out >= 195 and out <= 215,
        "out=" .. tostring(out))
  check("t=8322 round trip = 2 x out + build", out and total ==
        2 * out + (C.LGM_BUILD_TIME or 20), "total=" .. tostring(total))
  check("t=8322 second walk is from the real start", CALLS.world == 1,
        "world calls=" .. CALLS.world)
end

-- 3. t=8349: still on (113,112), world (28929, 28909). Reachable.
check("t=8349 job is reachable", trip(28929, 28909) ~= nil)

-- 4. t=8350: tank on (112,112). The centre walk works and keeps its own
--    number (the logged out=223); no second walk.
do
  local out = trip(28923, 28906)
  check("t=8350 centre number kept", out == 223, "out=" .. tostring(out))
  check("t=8350 no second walk", CALLS.world == 0, "world calls=" .. CALLS.world)
end

-- 5. t=8305: tank on (113,112) at world (29020, 28758). From there the real
--    man also walks into the pocket: still unreachable.
check("t=8305 truly stuck stays unreachable", trip(29020, 28758) == nil)

-- 6. C.LGM_TRIP_REAL_START = false (PRESETS.mast / keel): the old rule, the
--    centre walk only. t=8322 reads unreachable again, with no second walk.
do
  local saved = C.LGM_TRIP_REAL_START
  C.LGM_TRIP_REAL_START = false
  local out = trip(29024, 28865)
  check("knob off: t=8322 unreachable (old result)", out == nil,
        "out=" .. tostring(out))
  check("knob off: no second walk", CALLS.world == 0,
        "world calls=" .. CALLS.world)
  check("knob off: t=8350 centre number kept", trip(28923, 28906) == 223)
  C.LGM_TRIP_REAL_START = saved
end
check("mast preset sets LGM_TRIP_REAL_START false",
      C.PRESETS.mast.LGM_TRIP_REAL_START == false)
check("keel preset sets LGM_TRIP_REAL_START false",
      C.PRESETS.keel.LGM_TRIP_REAL_START == false)

-- 7. builder.lua: lgm_can_reach (place_tile_valid and the send gates) and
--    guard_build_spot's walk both go through lgm_walk_from_tank, the same
--    rule as lgm_trip. The man-to-tank return walk (lgm_eta) starts at the
--    man, not the tank, and is not changed.
local B = require("builder")
local function reach(tankx, tanky)
  CALLS.map, CALLS.world = 0, 0
  return B._lgm_can_reach({ tankx = tankx, tanky = tanky }, 117, 121)
end
local function walk_ft(tankx, tanky, smx, smy)
  CALLS.map, CALLS.world = 0, 0
  return B._lgm_walk_from_tank({ tankx = tankx, tanky = tanky }, smx, smy, 117, 121)
end
check("builder t=8322 lgm_can_reach true", reach(29024, 28865) == true)
check("builder t=8322 second walk is from the real start", CALLS.world == 1,
      "world calls=" .. CALLS.world)
do
  local t = walk_ft(29024, 28865, 113, 112)
  local out = trip(29024, 28865)
  check("builder walk number = lgm_trip number", t == out,
        "builder=" .. tostring(t) .. " lgm_trip=" .. tostring(out))
end
check("builder t=8350 centre number kept", walk_ft(28923, 28906, 112, 112) == 223)
check("builder t=8350 no second walk", CALLS.world == 0, "world calls=" .. CALLS.world)
check("builder t=8305 truly stuck stays unreachable", reach(29020, 28758) == false)
do
  local t = walk_ft(28923, 28906, 113, 112)
  check("builder start square not the tank's: no second walk",
        t == -1 and CALLS.world == 0, "t=" .. tostring(t) .. " world=" .. CALLS.world)
end
do
  local saved = C.LGM_TRIP_REAL_START
  C.LGM_TRIP_REAL_START = false
  check("builder knob off: t=8322 lgm_can_reach false (old result)",
        reach(29024, 28865) == false)
  check("builder knob off: no second walk", CALLS.world == 0,
        "world calls=" .. CALLS.world)
  check("builder knob off: one centre walk", CALLS.map == 1, "map calls=" .. CALLS.map)
  C.LGM_TRIP_REAL_START = saved
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
