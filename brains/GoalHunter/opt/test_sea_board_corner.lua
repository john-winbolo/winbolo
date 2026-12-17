-- =========================================================================
-- test_sea_board_corner.lua -- standalone unit test (2026-12-15) for
-- C.SEA_BOARD_NO_CORNER_CUT.
--
-- hvm14 r01_g50_bcb bot0 (HELM), brain t=31899-57965: the sea plan picked a
-- boarding tile F diagonal to the river tile S, with both squares that share
-- the corner river. The engine only lets the man onto the blessed square
-- along a row or column he already shares with it (lgm.c lgmMoveAway), so the
-- boat was never built. build_boat timed out every 3000 ticks and the same
-- plan came back: standstills of 122, 147 and 119 s.
--
-- Terrain is the recording's map around the two plans (part 9 snapshot,
-- engine tick 84000; roads were built over the river by then):
--   S=(101,101) F=(102,102)   and   S=(100,102) F=(101,103)
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_sea_board_corner.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

_G.OBJECT_TANK     = _G.OBJECT_TANK or 1
_G.OBJECT_SHOT     = _G.OBJECT_SHOT or 2
_G.OBJECT_BUILDMAN = _G.OBJECT_BUILDMAN or 3
_G.OBJECT_HOSTILE  = _G.OBJECT_HOSTILE or 1
_G.TERRAIN_MASK      = _G.TERRAIN_MASK or 0x0F
_G.TERRAIN_MINE_FLAG = _G.TERRAIN_MINE_FLAG or 0x40

local C = require("constants")

-- Rows y = 99..106, columns x = 96..109 (brainrec_map.bin, part 9).
-- 255 in the recording is unknown; it reads as deep sea here.
local ROWS = {
  [99]  = { 10,10,10,10,10,10,10,10,10,10,10,10,10,10 },
  [100] = { 10,10,10,10,10, 1, 1, 1, 1,10,10, 1, 1, 1 },
  [101] = { 10,10,10,10,10, 1, 1, 4, 1, 1, 1, 1, 1, 1 },
  [102] = { 10,10,10,10, 1, 1, 4, 4, 4, 1, 1, 1, 1, 1 },
  [103] = { 10,10,10,10, 1, 4, 4, 4, 4, 7, 7, 7, 7, 7 },
  [104] = { 10,10,10,10, 1, 1, 7, 4, 7, 8, 8, 0, 0, 0 },
  [105] = { 10,10,10,10, 1, 1, 5, 4, 4, 4, 4, 4, 4, 0 },
  [106] = { 10,10,10,10, 1, 1, 5, 7, 7, 4, 4, 4, 4, 0 },
}
_G.get_terrain = function(mx, my)
  local r = ROWS[my]
  if not r then return 10 end
  return r[mx - 95] or 10
end
_G.gh_threat = setmetatable({}, { __index = function()
  return function() return 0 end
end })

local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function tile(b) return b and string.format("(%d,%d)", b.mx, b.my) or "nil" end

local world = { pill_at = {}, base_at = {} }
local saved = C.SEA_BOARD_NO_CORNER_CUT

print("1. knob on (HELM)")
C.SEA_BOARD_NO_CORNER_CUT = true
check("corner cut: (102,102) to S (101,101)", G._sea_board_corner_cut(101, 101, 102, 102) == true)
check("corner cut: (101,103) to S (100,102)", G._sea_board_corner_cut(100, 102, 101, 103) == true)
check("orthogonal is never a corner cut", G._sea_board_corner_cut(101, 102, 102, 102) == false)
-- S (101,102): diagonal (102,103) shares (102,102) road -> walkable corner.
check("diagonal with one walkable side is fine", G._sea_board_corner_cut(101, 102, 102, 103) == false)
local b = G._sea_pick_board_from(world, 101, 101)
check("S (101,101): no boarding tile (no land access)", b == nil, tile(b))
b = G._sea_pick_board_from(world, 100, 102)
check("S (100,102): no boarding tile (no land access)", b == nil, tile(b))
b = G._sea_pick_board_from(world, 101, 102)
check("S (101,102): boards from an orthogonal or open diagonal tile",
      b ~= nil and not G._sea_board_corner_cut(101, 102, b.mx, b.my), tile(b))

print("2. knob off (MAST / KEEL): the old pick")
C.SEA_BOARD_NO_CORNER_CUT = false
b = G._sea_pick_board_from(world, 101, 101)
check("S (101,101): old pick (102,102)", b and b.mx == 102 and b.my == 102, tile(b))
b = G._sea_pick_board_from(world, 100, 102)
check("S (100,102): old pick (101,103)", b and b.mx == 101 and b.my == 103, tile(b))

print("3. presets")
check("default (HELM) on", saved == true, saved)
check("PRESETS.mast off", C.PRESETS.mast.SEA_BOARD_NO_CORNER_CUT == false)
check("PRESETS.keel off", C.PRESETS.keel.SEA_BOARD_NO_CORNER_CUT == false)
C.SEA_BOARD_NO_CORNER_CUT = saved

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
