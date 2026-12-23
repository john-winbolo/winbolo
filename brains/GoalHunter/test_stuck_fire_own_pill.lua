-- =========================================================================
-- test_stuck_fire_own_pill.lua — standalone unit tests (2026-12-17) for
-- C.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL.
--
-- The engage stuck-fire (steering.lua tank_combat) fired through whatever
-- refused the shot line after 30 blocked ticks. With our own pill on the
-- line every shell landed on that pill (heat_pill_B, B2, F: period 100 -> 13,
-- 6, 12). steering.shot_path_clear now records when the refusal is one of
-- our own (friendly) pills, and steering.stuck_fire_spares_own_pill() tells
-- the stuck-fire to hold.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_stuck_fire_own_pill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")

_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function(mx, my) return C.T_GRASS end
_G.OBJECT_TANK = _G.OBJECT_TANK or 0
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

local cpf = require("cpathfinder")

-- Shell walk stub: one entry per tile on the straight line east.
local function walk(ox, oy, tx, ty)
  local out = {}
  local my = math.floor(oy / 256)
  for mx = math.floor(ox / 256) + 1, math.floor(tx / 256) do
    out[#out + 1] = { mx = mx, my = my }
  end
  return out
end
cpf.simulate_shot = function(ox, oy, tx, ty) return walk(ox, oy, tx, ty) end
cpf.simulate_shot_with_tanks = function(ox, oy, tx, ty) return walk(ox, oy, tx, ty) end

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

-- heat_pill_B layout: our tank (124,125), our pill (126,125), enemy (129,125).
local OX, OY = 124 * 256 + 128, 125 * 256 + 128
local TX, TY = 129 * 256 + 128, 125 * 256 + 128
local function world_with(owner)
  local W = { pill_at = {}, base_at = {}, pills = {}, bases = {} }
  if owner then
    W.pill_at[125 * 256 + 126] = { { pill = { health = 6, owner = owner } } }
  end
  return W
end
local info = { tankx = OX, tanky = OY, objects = {}, player_number = 0 }

local saved = C.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL

print("\n-- 1. our own pill on the line")
C.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL = true
check("1a shot refused", steer.shot_path_clear(info, world_with("friendly"), TX, TY, 129, 125) == false)
check("1b stuck-fire holds", steer.stuck_fire_spares_own_pill() == true)

print("\n-- 2. a hostile or neutral pill on the line: stuck-fire as before")
steer.shot_path_clear(info, world_with("hostile"), TX, TY, 129, 125)
check("2a hostile pill: no hold", steer.stuck_fire_spares_own_pill() == false)
steer.shot_path_clear(info, world_with("neutral"), TX, TY, 129, 125)
check("2b neutral pill: no hold", steer.stuck_fire_spares_own_pill() == false)

print("\n-- 3. the flag resets on every check")
steer.shot_path_clear(info, world_with("friendly"), TX, TY, 129, 125)
check("3a clear line after an own-pill refusal",
      steer.shot_path_clear(info, world_with(nil), TX, TY, 129, 125) == true)
check("3b no hold", steer.stuck_fire_spares_own_pill() == false)

print("\n-- 4. the knob")
C.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL = false
steer.shot_path_clear(info, world_with("friendly"), TX, TY, 129, 125)
check("4a knob off: no hold (the old way)", steer.stuck_fire_spares_own_pill() == false)
C.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL = saved
check("4b default on", C.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL == true)
check("4c MAST off", C.PRESETS.mast.TANK_COMBAT_STUCK_FIRE_SPARE_OWN_PILL == false)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
