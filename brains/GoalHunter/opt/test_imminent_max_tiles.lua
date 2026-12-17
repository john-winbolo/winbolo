-- =========================================================================
-- test_imminent_max_tiles.lua — standalone unit tests (2026-12-01) for
-- IMMINENT_CAPTURE_MAX_TILES (constants.lua): the imminent-capture floor
-- (cost cut to IMMINENT_CAPTURE_FLOOR) applies to a dead pill only when the
-- pill is at most this many Manhattan tiles from the tank.
--   * the knob and the MAST preset value (0 = no limit);
--   * goals.imminent_pill_in_range on its own;
--   * eval_capture_pill (pool 4 evaluator): near pill with a cheap path is
--     floored and IMMINENT; a pill 20 tiles away with a path cost under
--     IMMINENT_CAPTURE_PATH_COST keeps its real cost; knob 0 / false = the
--     old rule (floored at any distance).
-- No engine: cpf.smart_cost is stubbed to a fixed path cost.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-xc/_deps/luajit_src-src/src/luajit.exe test_imminent_max_tiles.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

_G.print2 = _G.print2 or function() end
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.KIND_NORMAL = 0

local C   = require("constants")
local cpf = require("cpathfinder")
-- goals.lua copies cpf.smart_cost into a local when it loads, so the stub
-- must be in place before the require.
local PATH_COST = 20
cpf.smart_cost = function() return PATH_COST end
cpf.set_config = function() end
local G   = require("goals")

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

local eval_capture_pill = G._POOL_EVALUATORS[4]
local TMX, TMY = 120, 120

local function run(pill_mx, pill_my)
  local state = { tick = 1000, perc = { dead_neutral_pill_count = 1 } }
  local world = { pills = { [3] = { mx = pill_mx, my = pill_my, owner = "neutral",
                                    health = 0 } }, bases = {} }
  local info  = { armour = 40, shells = 40, trees = 0, mines = 0 }
  return eval_capture_pill(state, world, info, TMX, TMY, false, 40)
end

print("knob and preset")
check("IMMINENT_CAPTURE_MAX_TILES default is 5", C.IMMINENT_CAPTURE_MAX_TILES == 5,
      C.IMMINENT_CAPTURE_MAX_TILES)
check("PRESETS.mast sets 0 (no limit, the 2.2.1 rule)",
      C.PRESETS.mast.IMMINENT_CAPTURE_MAX_TILES == 0, C.PRESETS.mast.IMMINENT_CAPTURE_MAX_TILES)
check("eval_capture_pill is pool 4", G._POOL_EVALUATOR_NAMES[4] == "eval_capture_pill",
      G._POOL_EVALUATOR_NAMES[4])

print("imminent_pill_in_range, C.RANGE_EUCLID off (Manhattan)")
local _range_euclid = C.RANGE_EUCLID
C.RANGE_EUCLID = false
do
  local ok, d, mx = G.imminent_pill_in_range(120, 120, 123, 122)
  check("5 Manhattan tiles is in range", ok and d == 5 and mx == 5, tostring(ok) .. " " .. tostring(d))
  ok, d = G.imminent_pill_in_range(120, 120, 123, 123)
  check("6 Manhattan tiles is out of range", (not ok) and d == 6, tostring(ok) .. " " .. tostring(d))
  ok, d = G.imminent_pill_in_range(120, 120, 140, 120)
  check("20 tiles is out of range", (not ok) and d == 20, tostring(ok) .. " " .. tostring(d))
end
C.RANGE_EUCLID = _range_euclid

print("imminent_pill_in_range, C.RANGE_EUCLID on (straight line)")
do
  local saved = C.RANGE_EUCLID
  C.RANGE_EUCLID = true
  local ok, d = G.imminent_pill_in_range(120, 120, 124, 123)
  check("5.0 straight-line tiles is in range", ok and d == 5, tostring(ok) .. " " .. tostring(d))
  ok, d = G.imminent_pill_in_range(120, 120, 123, 123)
  check("(3,3) = 4.24 is in range (Manhattan 6 was out)", ok and math.abs(d - math.sqrt(18)) < 1e-9,
        tostring(ok) .. " " .. tostring(d))
  ok, d = G.imminent_pill_in_range(120, 120, 124, 124)
  check("(4,4) = 5.66 is out of range", (not ok) and d > 5, tostring(ok) .. " " .. tostring(d))
  C.RANGE_EUCLID = saved
end

print("eval_capture_pill, knob 5")
_G.BRAIN_POOL_VIZ = true
do
  PATH_COST = 20
  local r = run(123, 122)                      -- 5 tiles
  check("near pill: cost floored to 5", r and r.cost == C.IMMINENT_CAPTURE_FLOOR, r and r.cost)
  check("near pill: imminent", r and r.imminent == true, r and r.imminent)
  check("near pill: desc says IMMINENT", r and r.desc:find(" IMMINENT", 1, true) ~= nil, r and r.desc)

  PATH_COST = 28                               -- road path: under 30
  r = run(140, 120)                            -- 20 tiles
  check("far pill: real cost kept", r and r.cost == 28, r and r.cost)
  check("far pill: not imminent", r and r.imminent == false, r and r.imminent)
  check("far pill: desc says NOT-IMMINENT(20 tiles > 5)",
        r and r.desc:find("NOT-IMMINENT(20 tiles > 5)", 1, true) ~= nil, r and r.desc)

  PATH_COST = 40                               -- over 30: no floor anyway
  r = run(123, 122)
  check("near pill, path cost over 30: real cost", r and r.cost == 40, r and r.cost)
  check("near pill, path cost over 30: no NOT-IMMINENT note",
        r and r.desc:find("NOT-IMMINENT", 1, true) == nil, r and r.desc)
end

print("eval_capture_pill, knob off (old rule)")
do
  local saved = C.IMMINENT_CAPTURE_MAX_TILES
  for _, off in ipairs({ 0, false }) do
    C.IMMINENT_CAPTURE_MAX_TILES = off
    PATH_COST = 28
    local r = run(140, 120)                    -- 20 tiles
    check(string.format("knob %s: far pill floored to 5", tostring(off)),
          r and r.cost == C.IMMINENT_CAPTURE_FLOOR, r and r.cost)
    check(string.format("knob %s: far pill imminent", tostring(off)),
          r and r.imminent == true, r and r.imminent)
  end
  C.IMMINENT_CAPTURE_MAX_TILES = nil
  local r = run(140, 120)
  check("knob nil: far pill floored to 5", r and r.cost == C.IMMINENT_CAPTURE_FLOOR, r and r.cost)
  C.IMMINENT_CAPTURE_MAX_TILES = saved
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
