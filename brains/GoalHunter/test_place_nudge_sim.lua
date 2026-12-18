-- =========================================================================
-- test_place_nudge_sim.lua -- standalone unit tests (2026-12-17) for
-- C.PLACE_NUDGE_SIM, part 1: fast_setup.nudge_circle, the port of the
-- engine's circle push (src/bolo/tank.c tankNudgeCircleCore). The send
-- check part (danger.pill_shot_predict) is in test_builder_pill_fire_hold.lua
-- section 18.
-- Each case is worked by hand from tankNudgeCircleCore with R = 112 (the
-- classic tank_hit_radius) and one solid square (10,10): the box
-- x 2560..2816, y 2560..2816.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_nudge_sim.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C  = require("constants")
local FS = require("fast_setup")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function xy(x, y) return string.format("(%s,%s)", tostring(x), tostring(y)) end

local R, ITERS = 112, 5
local function one(mx, my) return mx == 10 and my == 10 end
local function none() return false end

print("0. knob")
check("PLACE_NUDGE_SIM default true", C.PLACE_NUDGE_SIM == true)
check("PRESETS.keel off", C.PRESETS.keel.PLACE_NUDGE_SIM == false)
check("PRESETS.mast off", C.PRESETS.mast.PLACE_NUDGE_SIM == false)

print("1. edge overlap: push along the closest-point vector")
do
  -- Centre (2504, 2688): closest point (2560, 2688), d = 56 < 112.
  -- scale = (112 - 56) / 56 = 1, so the push is dx = -56: x 2448.
  -- Pass 2: d = 112, not < 112: no move, the loop ends.
  local x, y, moved = FS.nudge_circle(2504, 2688, R, ITERS, one)
  check("west edge: (2448,2688)", x == 2448 and y == 2688, xy(x, y))
  check("west edge: moved", moved == true)
  -- The same from the south: centre (2688, 2860), d = 44.
  -- scale = 68 / 44; dy * scale = 44 * 68 / 44 = 68: y 2928.
  x, y = FS.nudge_circle(2688, 2860, R, ITERS, one)
  check("south edge: (2688,2928)", x == 2688 and y == 2928, xy(x, y))
end

print("2. corner overlap: C truncation toward 0")
do
  -- Centre (2520, 2530): closest point is the corner (2560, 2560),
  -- (dx, dy) = (-40, -30), d = 50. scale = (112 - 50) / 50 = 1.24.
  -- dx * scale = -49.6, cast to int = -49; dy * scale = -37.2 = -37.
  -- Centre (2471, 2493). Pass 2: (-89, -67), d = 111.40 < 112: scale
  -- 0.0054, pushes -0.48 and -0.36 both cast to 0. No change on any pass.
  local x, y, moved = FS.nudge_circle(2520, 2530, R, ITERS, one)
  check("corner: (2471,2493)", x == 2471 and y == 2493, xy(x, y))
  check("corner: moved", moved == true)
end

print("3. centre inside the box: out through the shallowest edge")
do
  -- Centre (2570, 2700): depths left 10, right 246, top 140, bottom 116.
  -- Left is the shallowest: x = 2570 - (10 + 112) = 2448.
  local x, y = FS.nudge_circle(2570, 2700, R, ITERS, one)
  check("inside, left edge nearest: (2448,2700)", x == 2448 and y == 2700, xy(x, y))
  -- Centre (2700, 2800): depths left 140, right 116, top 240, bottom 16.
  -- Bottom: y = 2800 + (16 + 112) = 2928.
  x, y = FS.nudge_circle(2700, 2800, R, ITERS, one)
  check("inside, bottom edge nearest: (2700,2928)", x == 2700 and y == 2928, xy(x, y))
end

print("4. no overlap: no move")
do
  -- Centre (2400, 2688): d = 160 >= 112.
  local x, y, moved = FS.nudge_circle(2400, 2688, R, ITERS, one)
  check("clear: (2400,2688)", x == 2400 and y == 2688, xy(x, y))
  check("clear: not moved", moved == false)
  -- Exactly R away: d2 = R*R is not < R*R.
  x, y, moved = FS.nudge_circle(2448, 2688, R, ITERS, one)
  check("d = R: not moved", moved == false and x == 2448, xy(x, y))
  -- No solid square at all.
  x, y, moved = FS.nudge_circle(2570, 2700, R, ITERS, none)
  check("no solid square: not moved", moved == false and x == 2570 and y == 2700, xy(x, y))
end

print("5. the ex20_pdt_dodge push (brain t=9012 to 9013)")
do
  -- Our tank at (32233, 30872); the new pill on (126,120): box x 32256..
  -- 32512, y 30720..30976. d = 23; scale = 89 / 23; dx * scale = -89.
  -- The engine moved the tank to (32144, 30875) on the next tick (the
  -- drive added 3 wu south; the push is the 89 wu west).
  local function pill(mx, my) return mx == 126 and my == 120 end
  local x, y = FS.nudge_circle(32233, 30872, R, ITERS, pill)
  check("pushed 89 wu west: (32144,30872)", x == 32144 and y == 30872, xy(x, y))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
