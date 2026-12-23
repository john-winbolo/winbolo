-- =========================================================================
-- test_gun_angle_float.lua -- standalone unit tests (2026-12-05) for
-- C.AIM_FLOAT_ANGLE and U.gun_angle(info): every gun heading check uses the
-- engine's float gun angle (info.tank_angle), not the floored byte
-- info.direction.
--   1. knob: on by default, off in KEEL and MAST.
--   2. knob on: the float; nil tank_angle falls back to direction.
--   3. knob off: info.direction always (the old behaviour).
--   4. the seen charge case: direction 255, tank_angle 255.5, aim 254.3.
--      Knob on: |corr| > 1, a left turn tap. Knob off: |corr| < 1, no tap.
--   5. U.note_info stamps info.gun_angle (init.lua reads the field).
--   6. steering.lua and the other edited files load.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_gun_angle_float.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
package.loaded["print2"] = setmetatable({ set_tick = function() end }, { __call = function() end })
_G.print2 = _G.print2 or function() end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4
_G.KEY_TURNLEFT  = _G.KEY_TURNLEFT  or 4
_G.KEY_TURNRIGHT = _G.KEY_TURNRIGHT or 8

local C = require("constants")
local U = require("util")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

print("1. knob")
check("AIM_FLOAT_ANGLE default true", C.AIM_FLOAT_ANGLE == true, C.AIM_FLOAT_ANGLE)
check("keel false", C.PRESETS.keel.AIM_FLOAT_ANGLE == false, C.PRESETS.keel.AIM_FLOAT_ANGLE)
check("mast false", C.PRESETS.mast.AIM_FLOAT_ANGLE == false, C.PRESETS.mast.AIM_FLOAT_ANGLE)
check("U.gun_angle exists", type(U.gun_angle) == "function", type(U.gun_angle))

print("2. knob on")
C.AIM_FLOAT_ANGLE = true
check("float returned", U.gun_angle({ direction = 255, tank_angle = 255.5 }) == 255.5,
      U.gun_angle({ direction = 255, tank_angle = 255.5 }))
check("nil tank_angle -> direction", U.gun_angle({ direction = 37 }) == 37,
      U.gun_angle({ direction = 37 }))
check("both nil -> nil", U.gun_angle({}) == nil, U.gun_angle({}))

print("3. knob off")
C.AIM_FLOAT_ANGLE = false
check("direction returned", U.gun_angle({ direction = 255, tank_angle = 255.5 }) == 255,
      U.gun_angle({ direction = 255, tank_angle = 255.5 }))
check("nil tank_angle -> direction", U.gun_angle({ direction = 37 }) == 37,
      U.gun_angle({ direction = 37 }))

print("4. charge case: direction 255, tank_angle 255.5, aim 254.3")
local info = { direction = 255, tank_angle = 255.5 }
local AIM = 254.3
C.AIM_FLOAT_ANGLE = true
local corr_on = U.adiff(U.gun_angle(info), AIM)
local h_on, t_on = U.aim_turn_bits(corr_on, 6, 1)
check("knob on: |corr| > 1", math.abs(corr_on) > 1, corr_on)
check("knob on: corr ~ -1.2", math.abs(corr_on - (-1.2)) < 1e-9, corr_on)
check("knob on: left turn tap", h_on == 0 and t_on == KEY_TURNLEFT,
      tostring(h_on) .. "/" .. tostring(t_on))
C.AIM_FLOAT_ANGLE = false
local corr_off = U.adiff(U.gun_angle(info), AIM)
local h_off, t_off = U.aim_turn_bits(corr_off, 6, 1)
check("knob off: |corr| < 1 (the old stall)", math.abs(corr_off) < 1, corr_off)
check("knob off: no turn key", h_off == 0 and t_off == 0,
      tostring(h_off) .. "/" .. tostring(t_off))
-- Wrap: float 0.4 against aim 255.6 is 0.8 brad left, not 255.
C.AIM_FLOAT_ANGLE = true
local cw = U.adiff(U.gun_angle({ direction = 0, tank_angle = 0.4 }), 255.6)
check("wrap at 0/256", math.abs(cw - (-0.8)) < 1e-9, cw)
-- U.note_info: think's per-think stamp, read by init.lua's aim checks.
local w = {}
local i1 = { direction = 255, tank_angle = 255.5 }
U.note_info(w, i1)
check("note_info knob on: info.gun_angle = 255.5", i1.gun_angle == 255.5, i1.gun_angle)
C.AIM_FLOAT_ANGLE = false
local i2 = { direction = 255, tank_angle = 255.5 }
U.note_info(w, i2)
check("note_info knob off: info.gun_angle = 255", i2.gun_angle == 255, i2.gun_angle)
C.AIM_FLOAT_ANGLE = true

print("6. edited files load")
for _, f in ipairs({ "steering.lua", "attack.lua", "init.lua", "goals.lua", "bpc.lua",
                     "decoy_getaway.lua", "demine.lua", "lgm_aim.lua",
                     "shot_tracker.lua", "util.lua", "constants.lua" }) do
  local chunk, err = loadfile(f)
  check("loadfile " .. f, chunk ~= nil, err)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
