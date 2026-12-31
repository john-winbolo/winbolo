-- =========================================================================
-- test_place_defense_need.lua -- standalone unit tests (2026-12-06) for
-- C.PLACE_DEFENSE_NEED_RADIUS: the strategic placement sc2 "base defense
-- need" term counts friendly live pills within this radius (Manhattan,
-- count_pills_near), 4 by default, 8 in PRESETS.mast / keel (the old
-- STRATEGIC_PLACE_DEFENSE_RADIUS). sc2 = UNDERDEFENDED_BONUS x (2 - count)
-- when count < 2. Eval scan and heatmap mirror. No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_defense_need.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
local function cap(s) LOG[#LOG + 1] = tostring(s) end
package.loaded["print2"] = cap
_G.print2 = cap

local C  = require("constants")
local U  = require("util")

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
local function K(mx, my) return my * 256 + mx end
local function peek() return C.T_GRASS end

print("1. knobs")
check("PLACE_DEFENSE_NEED_RADIUS default 4", C.PLACE_DEFENSE_NEED_RADIUS == 4, C.PLACE_DEFENSE_NEED_RADIUS)
check("PRESETS.keel = 8", C.PRESETS.keel.PLACE_DEFENSE_NEED_RADIUS == 8, C.PRESETS.keel.PLACE_DEFENSE_NEED_RADIUS)
check("PRESETS.mast = 8", C.PRESETS.mast.PLACE_DEFENSE_NEED_RADIUS == 8, C.PRESETS.mast.PLACE_DEFENSE_NEED_RADIUS)
check("STRATEGIC_PLACE_DEFENSE_RADIUS still 8", C.STRATEGIC_PLACE_DEFENSE_RADIUS == 8, C.STRATEGIC_PLACE_DEFENSE_RADIUS)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has PLACE_DEFENSE_NEED_RADIUS", seen.PLACE_DEFENSE_NEED_RADIUS)
end

-- ── 2. through eval_place_pill_strategic ─────────────────────────────────
print("2. eval scan and heatmap")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.is_placeable_peek = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = peek
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0

local G = require("goals")
C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE = false
C.FOCUS_SPIKE_PILL_RULE = false
C.FOCUS_SPIKE_PAIR      = "off"
C.FOCUS_SPIKE_ENABLED   = false
C.PILL_PLACE_TURTLE     = false
C.PLACE_FRONT_FALLBACK  = false
C.LONG_BUILD_TERMS      = false
C.PLACE_SUPPORT_TERMS   = false
C.PLACE_SCAN_PILL_LINE  = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(0, 1, 0, 0, "test")
PP.place_classify = function() return "front" end

local eval_pps
do
  local i = 1
  while true do
    local n, v = debug.getupvalue(G.score_place_tile, i)
    if not n then break end
    if n == "eval_place_pill_strategic" then eval_pps = v end
    i = i + 1
  end
end
check("eval_place_pill_strategic reachable", eval_pps ~= nil)

-- Tank at (103,100): the R = 4 scan square (99..107, 96..104) holds the
-- deep sea (100,100) and squares at d = 1 .. 7.
C.PLACE_DEEP_SEA_PENALTY = false

-- Tank at (130,128). Friendly live pills at (133,128) (Manhattan 3 from
-- the test square (130,128)) and (130,134) (Manhattan 6).
local TMX, TMY = 130, 128
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0 }
end
local function new_state() return { tick = 100, perc = { enemy_tanks = {} }, _capacity = { place_r = 4 } } end
local function world()
  return { pills = { [1] = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY },
                     [2] = { owner = "friendly", health = 15, mx = 133, my = 128 },
                     [3] = { owner = "friendly", health = 15, mx = 130, my = 134 } },
           bases = {}, pill_at = {}, base_at = {} }
end
local function rescore(mx, my)
  local ok, r = pcall(eval_pps, new_state(), world(), info(), TMX, TMY, false, 40, { mx = mx, my = my, sc7 = 0 })
  if not ok then print("    eval error: " .. tostring(r)); return nil end
  return r
end
local function heat()
  local ok, hm = pcall(G.get_strategic_place_heatmap, new_state(), world(), info())
  if not ok or type(hm) ~= "string" then return nil end
  local t = {}
  for x, y, s in hm:gmatch("\n(%d+)\t(%d+)\t(%-?[%d.]+)") do t[K(tonumber(x), tonumber(y))] = tonumber(s) end
  return t
end

local W = C.STRATEGIC_PLACE_UNDERDEFENDED_BONUS
-- The cases below are the Manhattan ones: C.RANGE_EUCLID off.
local _range_euclid = C.RANGE_EUCLID
C.RANGE_EUCLID = false
do
  C.PLACE_DEFENSE_NEED_RADIUS = 8
  local e8, h8 = rescore(130, 128), heat()
  C.PLACE_DEFENSE_NEED_RADIUS = 4
  local e4, h4 = rescore(130, 128), heat()
  -- radius 8: 2 pills -> sc2 0; radius 4: 1 pill (the Manhattan-6 one is out) -> +W
  check(string.format("eval (130,128): r4 - r8 = +%d (one pill out of range)", W),
        e4 and e8 and math.abs((e4 - e8) - W) < 1e-6, e4 and e8 and (e4 - e8))
  check("heatmap (130,128): r4 - r8 = same", h4 and h8 and math.abs((h4[K(130, 128)] - h8[K(130, 128)]) - W) < 0.11,
        h4 and h8 and (h4[K(130, 128)] - h8[K(130, 128)]))
  -- (130,130): Manhattan 5 to (133,128) and 4 to (130,134): r4 counts 1, r8 counts 2
  local a = rescore(130, 130)
  C.PLACE_DEFENSE_NEED_RADIUS = 8
  local b = rescore(130, 130)
  C.PLACE_DEFENSE_NEED_RADIUS = 4
  check("(130,130): Manhattan 4 counts (inclusive), 5 does not: +W", a and b and math.abs((a - b) - W) < 1e-6, a and b and (a - b))
  -- every scan square: heatmap delta = eval delta
  local same, n = true, 0
  for cy = TMY - 4, TMY + 4 do
    for cx = TMX - 4, TMX + 4 do
      local k = K(cx, cy)
      if h4 and h8 and h4[k] and h8[k] then
        n = n + 1
        C.PLACE_DEFENSE_NEED_RADIUS = 8
        local x8 = rescore(cx, cy)
        C.PLACE_DEFENSE_NEED_RADIUS = 4
        local x4 = rescore(cx, cy)
        if math.abs((h4[k] - h8[k]) - (x4 - x8)) > 0.11 then
          same = false
          print(string.format("    mirror (%d,%d) heat %.2f eval %.2f", cx, cy, h4[k] - h8[k], x4 - x8))
        end
      end
    end
  end
  check(string.format("heatmap sc2 change = eval sc2 change on all %d scan squares", n), same and n == 81, n)
end
C.RANGE_EUCLID = _range_euclid

print("3. C.RANGE_EUCLID on (straight line)")
do
  C.RANGE_EUCLID = true
  -- (130,130): 3.61 to (133,128) and 4 to (130,134). Both count at r4, so
  -- r4 and r8 both count 2 pills: no +W (Manhattan 5 left one out).
  C.PLACE_DEFENSE_NEED_RADIUS = 4
  local a = rescore(130, 130)
  C.PLACE_DEFENSE_NEED_RADIUS = 8
  local b = rescore(130, 130)
  C.PLACE_DEFENSE_NEED_RADIUS = 4
  check("(130,130) on: 3.61 and 4 both count at r4: r4 - r8 = 0", a and b and math.abs(a - b) < 1e-6, a and b and (a - b))
  -- (130,128): 3 and 6 on the axes, the same as Manhattan: +W
  local e4 = rescore(130, 128)
  C.PLACE_DEFENSE_NEED_RADIUS = 8
  local e8 = rescore(130, 128)
  C.PLACE_DEFENSE_NEED_RADIUS = 4
  check("(130,128) on: r4 - r8 = +W (axis pills, same as off)", e4 and e8 and math.abs((e4 - e8) - W) < 1e-6, e4 and e8 and (e4 - e8))
  C.RANGE_EUCLID = _range_euclid
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
