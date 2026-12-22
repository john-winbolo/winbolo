-- =========================================================================
-- test_cliff_mask_final.lua -- unit checks for two 2026-12-22 fixes:
--
--   CLIFF_MASK_FINAL_KEYS (sweepwall s40): the kill_lgm crosshair search in
--   init.lua runs after steering and could put KEY_FASTER back on a think
--   where the deep-sea mask had taken it off; p0 drove into deep sea.
--   steering.cliff_mask_final applies the mask again on the final keys.
--
--   BUILDER_POOL_STARTUP_HOLD (sweepwall p40 t=51): the builder pool opened
--   a job while init.lua's startup hold zeroed every LGM order, and the job
--   waited for a man who never left. builder.lua keeps the winner unsent.
--
-- The game checks are the ROOST pairs tests/scenario/roost_cliff_mask_final_
-- {on,off} and tests/scenario/roost_startup_hold_{on,off}.
--
-- Run from this directory:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_cliff_mask_final.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local bit = require('bitcompat')
local LOG = {}
_G.print2 = function(s) LOG[#LOG + 1] = s end
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.KEY_FASTER, _G.KEY_SLOWER = _G.KEY_FASTER or 0x01, _G.KEY_SLOWER or 0x02
_G.KEY_TURNLEFT, _G.KEY_TURNRIGHT = _G.KEY_TURNLEFT or 0x04, _G.KEY_TURNRIGHT or 0x08
_G.BRAIN_DEBUG_MODE = true

local C = require("constants")
_G.get_terrain = function() return C.T_GRASS end
require("util")
local cpf = require("cpathfinder")
cpf.SHOT_TANK = cpf.SHOT_TANK or 0
local steer = require("steering")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local function read(p)
  local f = assert(io.open(p, "rb")); local s = f:read("*a"); f:close(); return s
end

local FASTER, SLOWER, LEFT = KEY_FASTER, KEY_SLOWER, KEY_TURNLEFT

print("a. CLIFF_MASK_FINAL_KEYS defaults and presets")
check("CLIFF_MASK_FINAL_KEYS default on", C.CLIFF_MASK_FINAL_KEYS == true)
check("CLIFF_MASK_FINAL_KEYS keel off", C.PRESETS.keel and C.PRESETS.keel.CLIFF_MASK_FINAL_KEYS == false)
check("CLIFF_MASK_FINAL_KEYS mast off", C.PRESETS.mast and C.PRESETS.mast.CLIFF_MASK_FINAL_KEYS == false)

print("b. cliff_mask_final on the final keys")
do
  local st = { tick = 100, _cliff_hold_tick = 100, _cliff_hold_mx = 141, _cliff_hold_my = 109 }
  local info = { inboat = false, speed = 0 }
  LOG = {}
  local k, t = steer.cliff_mask_final(st, info, bit.bor(FASTER, LEFT), FASTER)
  check("held this think: FASTER off the keys", bit.band(k, FASTER) == 0, k)
  check("held this think: SLOWER on", bit.band(k, SLOWER) ~= 0, k)
  check("held this think: the turn key stays", bit.band(k, LEFT) ~= 0, k)
  check("held this think: FASTER off the taps", bit.band(t, FASTER) == 0, t)
  check("held this think: CLIFF_MASK_FINAL logged", #LOG == 1 and LOG[1]:find("CLIFF_MASK_FINAL t=100 tile=(141,109)", 1, true) ~= nil, LOG[1])

  st._cliff_hold_tick = 99
  k = steer.cliff_mask_final(st, info, FASTER, 0)
  check("held last think only: keys unchanged", k == FASTER, k)

  st._cliff_hold_tick = 100
  k = steer.cliff_mask_final(st, { inboat = true, speed = 0 }, FASTER, 0)
  check("in a boat: keys unchanged", k == FASTER, k)

  C.CLIFF_MASK_FINAL_KEYS = false
  k = steer.cliff_mask_final(st, info, FASTER, 0)
  check("knob off: keys unchanged", k == FASTER, k)
  C.CLIFF_MASK_FINAL_KEYS = true
end

print("c. CLIFF_MASK_FINAL_KEYS wiring")
do
  local src = read("init.lua")
  local a = src:find("keys, taps = ORD.decoy_keys(state, info, keys, taps)", 1, true)
  local b = src:find("keys, taps = steer.cliff_mask_final(state, info, keys, taps)", 1, true)
  local c = src:find("require(\"lgm_aim\").search(", 1, true)
  check("cliff_mask_final runs after decoy_keys", a ~= nil and b ~= nil and b > a)
  check("cliff_mask_final runs after the kill_lgm aim search", c ~= nil and b ~= nil and b > c)
  local s = read("steering.lua")
  local _, n = s:gsub("state%._cliff_hold_tick = state%.tick or 0", "")
  check("both deep-sea masks mark the hold", n == 2, n)
end

print("d. BUILDER_POOL_STARTUP_HOLD")
check("BUILDER_POOL_STARTUP_HOLD default on", C.BUILDER_POOL_STARTUP_HOLD == true)
check("BUILDER_POOL_STARTUP_HOLD keel off", C.PRESETS.keel and C.PRESETS.keel.BUILDER_POOL_STARTUP_HOLD == false)
check("BUILDER_POOL_STARTUP_HOLD mast off", C.PRESETS.mast and C.PRESETS.mast.BUILDER_POOL_STARTUP_HOLD == false)
do
  local src = read("builder.lua")
  local a = src:find("if C.BUILDER_POOL_STARTUP_HOLD and bp and bp.dispatch", 1, true)
  local h = src:find("now - (state.birth_tick or 0) <= (C.STARTUP_HOLD_TICKS or 0)", 1, true)
  local d = src:find("bp.dispatch = nil", a or 1, true)
  local r = src:find("local bp_cmd = bpool.rung(state, world, info, now)", 1, true)
  check("the hold test uses the brain's age and STARTUP_HOLD_TICKS", a ~= nil and h ~= nil and h > a)
  check("the winner is dropped, not sent", d ~= nil and r ~= nil and d < r)
  local i = read("init.lua")
  check("init.lua still zeroes LGM orders in the hold",
    i:find("if age <= C.STARTUP_HOLD_TICKS then\n    keys, taps, build_cmd = 0, 0, -1", 1, true) ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
