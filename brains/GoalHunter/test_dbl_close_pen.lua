-- =========================================================================
-- test_dbl_close_pen.lua -- standalone unit tests (2026-12-12) for
-- C.PT2_DBL_CLOSE_PENALTY (Andrew Dec 12, K = 10): a double take's chain
-- price gets K x max(0, (PILL_FIRE_RANGE - d) / PILL_FIRE_RANGE), d =
-- squares from the standoff point to the nearest live chain pill.
--   0. knobs: on by default, K = 10, off in KEEL and MAST.
--   1. close_pen: the formula, the nearest live pill, dead and carried
--      pills skipped, no standoff = 0.
--   2. fill_entry keeps the standoff point (e.so).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_dbl_close_pen.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.print2 = function() end
package.loaded["print2"] = _G.print2
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = function() return os.clock() * 1e6 end
_G.BRAIN_TICKS_PER_SEC = _G.BRAIN_TICKS_PER_SEC or 50
_G.get_terrain = function() return 4 end
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C = require("constants")
local D = require("pt2_dbl")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function near(a, b) return a and math.abs(a - b) < 1e-6 end

print("0. knobs")
check("PT2_DBL_CLOSE_PENALTY on", C.PT2_DBL_CLOSE_PENALTY == true)
check("PT2_DBL_CLOSE_K = 10", C.PT2_DBL_CLOSE_K == 10)
check("keel off", C.PRESETS.keel.PT2_DBL_CLOSE_PENALTY == false)
check("mast off", C.PRESETS.mast.PT2_DBL_CLOSE_PENALTY == false)
check("PILL_FIRE_RANGE = 8", C.PILL_FIRE_RANGE == 8)

print("1. close_pen")
do
  -- g13n pair #12 (129,122), #13 (130,122); centres (129.5,122.5), (130.5,122.5)
  local W = { pills = {
    [12] = { mx = 129, my = 122, health = 13, owner = "neutral" },
    [13] = { mx = 130, my = 122, health = 15, owner = "neutral" } } }
  local e = { ids = { 12, 13 }, so = { 134.5, 122.5 } }
  local pen, d = D.close_pen(W, e)
  check("d = 4 to #13", near(d, 4), d)
  check("pen = 10 x (8-4)/8 = 5", near(pen, 5), pen)
  W.pills[13].health = 0
  pen, d = D.close_pen(W, e)
  check("#13 dead: d = 5 to #12", near(d, 5), d)
  check("pen = 10 x 3/8 = 3.75", near(pen, 3.75), pen)
  W.pills[13].health = 15
  W.pills[13].in_tank = true
  pen, d = D.close_pen(W, e)
  check("#13 carried: skipped", near(d, 5), d)
  W.pills[13].in_tank = nil
  e.so = { 130.5, 130.5 }
  pen, d = D.close_pen(W, e)
  check("d = 8: pen 0", near(pen, 0) and near(d, 8), pen)
  e.so = { 140.5, 140.5 }
  pen = D.close_pen(W, e)
  check("past range: pen 0 (not below)", near(pen, 0), pen)
  e.so = { 130.5, 122.5 }
  pen = D.close_pen(W, e)
  check("on the pill: pen = K", near(pen, 10), pen)
  e.so = nil
  pen, d = D.close_pen(W, e)
  check("no standoff: 0, nil", pen == 0 and d == nil)
  W.pills[12].health, W.pills[13].health = 0, 0
  e.so = { 134.5, 122.5 }
  pen, d = D.close_pen(W, e)
  check("no live chain pill: 0, nil", pen == 0 and d == nil)
  local k = C.PT2_DBL_CLOSE_K
  C.PT2_DBL_CLOSE_K = 20
  W.pills[12].health = 13
  pen = D.close_pen(W, e)
  check("K read at call time (K=20, d=5: 7.5)", near(pen, 7.5), pen)
  C.PT2_DBL_CLOSE_K = k
end

print("2. fill_entry keeps the standoff")
do
  local e = { ids = { 12 }, hp = { 13 }, owner = { "neutral" }, pos = { { 129, 122 } },
              walls = 0, pills = 0 }
  D._fill_entry(e, { best = { cx = 136.25, cy = 119.75, kills = 2, chain = {} } }, { ids = {} }, 12)
  check("e.so = (136.25,119.75)", e.so and near(e.so[1], 136.25) and near(e.so[2], 119.75))
  local e2 = { ids = { 12 }, hp = {}, owner = {}, pos = {}, walls = 0, pills = 0 }
  D._fill_entry(e2, { best = { kills = 0 } }, { ids = {} }, 12)
  check("no cx: e.so nil", e2.so == nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
