-- =========================================================================
-- test_nav_piss_pill_range.lua -- standalone unit tests (2026-12-18) for
-- C.NAV_PISS_ENEMY_IN_PILL_RANGE.
--
-- The drive-by "piss" shot (steering.lua, "Friendly pills") shoots our own
-- pill so it fires faster at an enemy. It fired whenever an enemy tank was
-- near OUR tank, even one the pill could not reach (defend_alarm_B,
-- allbot1217: enemy 8 from us, 12 from the pill; 3 shots, pill 15 -> 12).
-- steering.piss_enemy_in_pill_range() now asks for an enemy within
-- PILL_FIRE_RANGE of the pill.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_nav_piss_pill_range.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")

_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function(mx, my) return C.T_GRASS end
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
local PILL = { 126, 126 }

local function perc_with(list)
  local t = {}
  for i, q in ipairs(list) do t[i] = { mx = q[1], my = q[2], dist = 0 } end
  return { enemy_tanks = t }
end

local saved = C.NAV_PISS_ENEMY_IN_PILL_RANGE
C.NAV_PISS_ENEMY_IN_PILL_RANGE = true

print("\n-- 1. the arena case: enemy 12 from the pill")
local r = steer.piss_enemy_in_pill_range(perc_with({ { 126, 114 } }), PILL[1], PILL[2])
check("no piss for an enemy the pill cannot reach", r == false, r)

print("\n-- 2. an enemy inside the pill's fire range")
r = steer.piss_enemy_in_pill_range(perc_with({ { 126, 120 } }), PILL[1], PILL[2])
check("piss for an enemy 6 from the pill", r == true, r)
r = steer.piss_enemy_in_pill_range(perc_with({ { 126, 114 }, { 130, 126 } }), PILL[1], PILL[2])
check("any one enemy in range is enough", r == true, r)
r = steer.piss_enemy_in_pill_range(perc_with({ { 126, 126 + (C.PILL_FIRE_RANGE or 8) } }), PILL[1], PILL[2])
check("an enemy exactly at the fire range counts", r == true, r)

print("\n-- 3. no enemy seen")
r = steer.piss_enemy_in_pill_range(perc_with({}), PILL[1], PILL[2])
check("empty list: no piss", r == false, r)
r = steer.piss_enemy_in_pill_range(nil, PILL[1], PILL[2])
check("no perception: no piss", r == false, r)

print("\n-- 4. the knob")
C.NAV_PISS_ENEMY_IN_PILL_RANGE = false
r = steer.piss_enemy_in_pill_range(perc_with({ { 126, 114 } }), PILL[1], PILL[2])
check("knob off: the old rule (always true)", r == true, r)
check("KEEL preset turns it off", C.PRESETS.keel.NAV_PISS_ENEMY_IN_PILL_RANGE == false,
      C.PRESETS.keel.NAV_PISS_ENEMY_IN_PILL_RANGE)
check("MAST preset turns it off", C.PRESETS.mast.NAV_PISS_ENEMY_IN_PILL_RANGE == false,
      C.PRESETS.mast.NAV_PISS_ENEMY_IN_PILL_RANGE)
C.NAV_PISS_ENEMY_IN_PILL_RANGE = saved
check("HELM default is on", saved == true, saved)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
