-- =========================================================================
-- test_tank_combat_close_no_park.lua -- standalone unit test for knob
-- C.TANK_COMBAT_CLOSE_NO_PARK (2026-12-13): in the attack_tank "close"
-- substate a standoff square under the tank (the rounding picked a square
-- a little past engage range) sends the tank at the enemy, not to a stop.
-- The g21 shape: tank at (113,132), enemy at (109,126), 7.3 squares.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_tank_combat_close_no_park.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end
local S = require("steering")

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

local info = { tankx = 113 * 256 + 128, tanky = 132 * 256 + 128 }
local target = { mx = 109, my = 126 }

print("knob defaults")
check("TANK_COMBAT_CLOSE_NO_PARK on (HELM)", C.TANK_COMBAT_CLOSE_NO_PARK == true,
      C.TANK_COMBAT_CLOSE_NO_PARK)
check("PRESETS.mast off", C.PRESETS.mast.TANK_COMBAT_CLOSE_NO_PARK == false,
      C.PRESETS.mast.TANK_COMBAT_CLOSE_NO_PARK)
check("PRESETS.keel off", C.PRESETS.keel.TANK_COMBAT_CLOSE_NO_PARK == false,
      C.PRESETS.keel.TANK_COMBAT_CLOSE_NO_PARK)

print("knob on")
local x, y = S.close_nav(info, target, 113, 132)
check("standoff under the tank = drive at the enemy", x == 109 and y == 126,
      tostring(x) .. "," .. tostring(y))
x, y = S.close_nav(info, target, 112, 131)
check("other standoff square kept", x == 112 and y == 131,
      tostring(x) .. "," .. tostring(y))

print("knob off")
C.TANK_COMBAT_CLOSE_NO_PARK = false
x, y = S.close_nav(info, target, 113, 132)
check("off: standoff under the tank kept (old park)", x == 113 and y == 132,
      tostring(x) .. "," .. tostring(y))
C.TANK_COMBAT_CLOSE_NO_PARK = true

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
