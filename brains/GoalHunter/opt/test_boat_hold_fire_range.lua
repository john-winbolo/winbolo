-- =========================================================================
-- test_boat_hold_fire_range.lua -- standalone unit tests (2026-12-18) for
-- C.BOAT_HOLD_FIRE_OUT_OF_RANGE and C.BOAT_FIRE_RANGE_MARGIN.
--
-- Since TANK_COMBAT_CLOSE_NO_PARK the tank drives at a boat it cannot reach
-- and fires all the way. lead_aim_boat_measured: 38 of 46 shots at a boat
-- were past shell range, 3 hit. steering.boat_shot_out_of_range() now holds
-- the shot when the target is on water and the lead point is more than shell
-- range + BOAT_FIRE_RANGE_MARGIN squares away.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_boat_hold_fire_range.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")

-- The target's square decides "on water": column 120 and up is deep sea,
-- 110-119 river, the rest grass.
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function(mx, my)
  if mx >= 120 then return C.T_DEEPSEA end
  if mx >= 110 then return C.T_RIVER end
  return C.T_GRASS
end
_G.OBJECT_TANK = _G.OBJECT_TANK or 0
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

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

local steer = require("steering")

-- Our tank on grass at square (100, 100), gunsight at full (14).
local info = { tankx = 100 * 256 + 128, tanky = 100 * 256 + 128, gunrange = 14 }
local reach = steer.combat_reach_wu(info) - 64      -- shell range in wu
local margin = (C.BOAT_FIRE_RANGE_MARGIN or 1) * 256

-- A target on square (mx, 100); its lead point lies `lead` wu from our tank
-- straight along y (so the lead distance is exact).
local function hold(mx, lead)
  local twx, twy = mx * 256 + 128, 100 * 256 + 128
  return steer.boat_shot_out_of_range(info, twx, twy, info.tankx, info.tanky + lead)
end

local saved = C.BOAT_HOLD_FIRE_OUT_OF_RANGE
C.BOAT_HOLD_FIRE_OUT_OF_RANGE = true

print(string.format("\n(shell range %d wu = %.1f squares, margin %d wu)", reach, reach / 256, margin))
check("approved margin is 1 square", C.BOAT_FIRE_RANGE_MARGIN == 1, C.BOAT_FIRE_RANGE_MARGIN)

print("\n-- 1. a boat on deep sea")
local r = hold(125, reach + margin + 300)
check("lead point past range + 1 square: hold", r == true, r)
r = hold(125, reach + margin + 1)
check("just past range + 1 square: hold", r == true, r)
r = hold(125, reach + margin)
check("exactly range + 1 square: fire", r == false, r)
r = hold(125, reach + 100)
check("inside the 1-square margin: fire (it may drive in)", r == false, r)
r = hold(125, reach - 200)
check("inside shell range: fire", r == false, r)

print("\n-- 2. a tank on a river")
r = hold(115, reach + margin + 300)
check("river, far: hold", r == true, r)
r = hold(115, reach - 200)
check("river, in range: fire", r == false, r)

print("\n-- 3. a land tank keeps the old rule")
r = hold(105, reach + margin + 800)
check("grass, far: no hold", r == false, r)

print("\n-- 4. a shorter gunsight bursts sooner")
info.gunrange = 8
local short = steer.combat_reach_wu(info) - 64
r = hold(125, short + margin + 50)
check("sight 8: past its burst + 1 square: hold", r == true, r)
r = hold(125, short + margin - 50)
check("sight 8: inside its burst + 1 square: fire", r == false, r)
info.gunrange = 14

print("\n-- 5. the knob")
C.BOAT_HOLD_FIRE_OUT_OF_RANGE = false
r = hold(125, reach + margin + 800)
check("knob off: the old rule (never hold)", r == false, r)
check("KEEL preset turns it off", C.PRESETS.keel.BOAT_HOLD_FIRE_OUT_OF_RANGE == false,
      C.PRESETS.keel.BOAT_HOLD_FIRE_OUT_OF_RANGE)
check("MAST preset turns it off", C.PRESETS.mast.BOAT_HOLD_FIRE_OUT_OF_RANGE == false,
      C.PRESETS.mast.BOAT_HOLD_FIRE_OUT_OF_RANGE)
check("Joust preset keeps fire-at-any-range", C.PRESETS.joust.BOAT_HOLD_FIRE_OUT_OF_RANGE == false,
      C.PRESETS.joust.BOAT_HOLD_FIRE_OUT_OF_RANGE)
C.BOAT_HOLD_FIRE_OUT_OF_RANGE = saved
check("HELM default is on", saved == true, saved)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
