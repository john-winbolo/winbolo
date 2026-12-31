-- =========================================================================
-- test_forest_shot_first_hit.lua — unit tests for C.FOREST_SHOT_FIRST_HIT:
--   * steering.forest_shot_first_hit — the first square a tank shell fired
--     from land stops on (bot's view): live pill, base that can be hit,
--     building, half building, forest, boat. Own square skipped.
--   * steering.forest_shot_lag_check — the same test from the pose now and
--     each pose the tank can reach before the shoot key lands.
-- The bug: shakedown_bcb bot0 brain tick 1661 fired the forest lane-clear
-- shot and the shell hit the boat it was about to use (boat -> river).
-- No engine: terrain and the shot path are stubbed.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_forest_shot_first_hit.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local U = require("util")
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

-- Terrain map: key my*256+mx -> type; default grass.
local MAP = {}
local function tt(mx, my) return MAP[my * 256 + mx] or C.T_GRASS end
local function set(mx, my, t) MAP[my * 256 + mx] = t end
local function clear() MAP = {} end

-- A straight shot path east from (100,50): own square then 101..108.
local function east_path(x0)
  local p = {}
  for mx = x0, x0 + 8 do p[#p + 1] = { mx = mx, my = 50 } end
  return p
end

local empty_world = { pill_at = {}, base_at = {}, pills = {} }

print("forest_shot_first_hit")
do
  clear(); set(100, 50, C.T_FOREST); set(102, 50, C.T_FOREST)
  local mx, my, kind = S.forest_shot_first_hit(empty_world, east_path(100), tt)
  check("forest first -> forest at (102,50)", kind == "forest" and mx == 102 and my == 50, kind)

  clear(); set(100, 50, C.T_FOREST); set(102, 50, C.T_BOAT); set(104, 50, C.T_FOREST)
  mx, my, kind = S.forest_shot_first_hit(empty_world, east_path(100), tt)
  check("boat first -> boat at (102,50)", kind == "boat" and mx == 102, kind)

  clear(); set(100, 50, C.T_FOREST); set(101, 50, C.T_BUILDING); set(103, 50, C.T_FOREST)
  mx, my, kind = S.forest_shot_first_hit(empty_world, east_path(100), tt)
  check("building first -> building", kind == "building" and mx == 101, kind)

  clear(); set(100, 50, C.T_FOREST); set(101, 50, C.T_HALFBUILD)
  mx, my, kind = S.forest_shot_first_hit(empty_world, east_path(100), tt)
  check("half building first -> halfbuild", kind == "halfbuild", kind)

  clear(); set(100, 50, C.T_BOAT)
  set(101, 50, C.T_RIVER); set(102, 50, C.T_ROAD); set(103, 50, C.T_SWAMP)
  set(104, 50, C.T_DEEPSEA); set(105, 50, C.T_FOREST)
  mx, my, kind = S.forest_shot_first_hit(empty_world, east_path(100), tt)
  check("own square skipped; river/road/swamp/deep sea pass", kind == "forest" and mx == 105, kind)

  clear()
  mx, my, kind = S.forest_shot_first_hit(empty_world, east_path(100), tt)
  check("nothing in range -> nil", kind == nil, kind)

  -- Live pill on (102,50) stops the shell before the forest on (103,50).
  clear(); set(103, 50, C.T_FOREST)
  local pill = { mx = 102, my = 50, health = 5 }
  local w = { pills = { [1] = pill }, pill_at = { [50 * 256 + 102] = { { id = 1, pill = pill } } }, base_at = {} }
  mx, my, kind = S.forest_shot_first_hit(w, east_path(100), tt)
  check("live pill first -> pill", kind == "pill" and mx == 102, kind)
  pill.health = 0
  mx, my, kind = S.forest_shot_first_hit(w, east_path(100), tt)
  check("dead pill passes -> forest", kind == "forest" and mx == 103, kind)

  -- A neutral base lets the shell pass (whatever the terrain); hostile stops.
  local base = { owner = "neutral", health = 10 }
  w = { pills = {}, pill_at = {}, base_at = { [50 * 256 + 102] = { base = base } } }
  set(102, 50, C.T_BUILDING)
  mx, my, kind = S.forest_shot_first_hit(w, east_path(100), tt)
  check("neutral base passes -> forest", kind == "forest" and mx == 103, kind)
  base.owner = "hostile"
  mx, my, kind = S.forest_shot_first_hit(w, east_path(100), tt)
  check("hostile base first -> base", kind == "base" and mx == 102, kind)
end

print("forest_shot_lag_check")
do
  -- Tank in the middle of forest square (100,50), heading east (64).
  local info = { tankx = 100 * 256 + 128, tanky = 50 * 256 + 128,
                 tank_angle = 64, direction = 64, speed = 0 }
  -- sim stub: a path from the pose's own square, east.
  local calls = {}
  local function sim(x, y, a)
    calls[#calls + 1] = { x = x, y = y, a = a }
    return east_path(math.floor(x / 256))
  end

  clear(); set(100, 50, C.T_FOREST); set(102, 50, C.T_FOREST)
  local ok, poses, lag = S.forest_shot_lag_check(info, empty_world, 0, sim, tt)
  check("forest first at every pose -> fire", ok == true, ok)
  check("lag is fast_setup.LAG_TICKS (4)", lag == require("fast_setup").LAG_TICKS and lag == 4, lag)
  check("poses k=0..lag", #poses == lag + 1, #poses)

  clear(); set(100, 50, C.T_FOREST); set(102, 50, C.T_BOAT)
  local bad
  ok, poses, lag, bad = S.forest_shot_lag_check(info, empty_world, 0, sim, tt)
  check("boat first -> held", ok == false and bad and bad.kind == "boat", bad and bad.kind)

  clear(); set(100, 50, C.T_FOREST); set(101, 50, C.T_BUILDING)
  ok, poses, lag, bad = S.forest_shot_lag_check(info, empty_world, 0, sim, tt)
  check("building first -> held", ok == false and bad and bad.kind == "building", bad and bad.kind)

  -- Lag-forward pose hits a boat: the tank moves fast enough to reach the
  -- next square (101,50) within the lag. The shell from the pose now stops
  -- on forest first; from the moved pose it flies a slightly different line
  -- and stops on a boat first.
  info.speed = 4 * 40    -- 40 wu per engine tick: 160 wu in 4 ticks
  local function sim2(x, y, a)
    local mx = math.floor(x / 256)
    if mx == 100 then
      return { { mx = 100, my = 50 }, { mx = 101, my = 50 }, { mx = 102, my = 50 } }
    end
    -- The moved pose: its shell flies on a slightly different line.
    return { { mx = mx, my = 50 }, { mx = mx + 1, my = 51 }, { mx = mx + 2, my = 51 } }
  end
  clear(); set(100, 50, C.T_FOREST); set(101, 50, C.T_FOREST)
  set(102, 51, C.T_BOAT)
  ok, poses, lag, bad = S.forest_shot_lag_check(info, empty_world, 0, sim2, tt)
  check("now pose forest first", poses[1].kind == "forest", poses[1].kind)
  check("lag-forward pose hits boat -> held", ok == false and bad and bad.kind == "boat" and bad.k > 0,
        bad and (bad.kind .. " k=" .. bad.k))
  check("lag pose moved east", poses[#poses].x > info.tankx, poses[#poses].x)

  -- Turn key: poses turn right (angle up) and add a no-turn lag pose.
  info.speed = 0
  calls = {}
  clear(); set(100, 50, C.T_FOREST); set(102, 50, C.T_FOREST)
  _G.KEY_TURNRIGHT = _G.KEY_TURNRIGHT or 8
  ok, poses, lag = S.forest_shot_lag_check(info, empty_world, _G.KEY_TURNRIGHT, sim, tt)
  check("turn right: lag+2 poses", #poses == lag + 2, #poses)
  check("turn right: lag pose angle above 64", poses[lag + 1].a > 64, poses[lag + 1].a)
  check("turn right: extra pose has no turn", poses[lag + 2].a == 64, poses[lag + 2].a)
end

print("knob")
do
  check("FOREST_SHOT_FIRST_HIT default true", C.FOREST_SHOT_FIRST_HIT == true, C.FOREST_SHOT_FIRST_HIT)
  check("mast preset false", C.PRESETS.mast.FOREST_SHOT_FIRST_HIT == false, C.PRESETS.mast.FOREST_SHOT_FIRST_HIT)
  check("keel preset false", C.PRESETS.keel.FOREST_SHOT_FIRST_HIT == false, C.PRESETS.keel.FOREST_SHOT_FIRST_HIT)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
