-- =========================================================================
-- test_take_cover_out_of_range.lua -- standalone unit tests (2026-12-09)
-- for C.TAKE_COVER_OUT_OF_RANGE (with TAKE_COVER_PATH_DANGER_W 0.05).
-- ROOST take_cover_safer_pick, HELM with path danger alone: t=97 the pick
-- was (126,128), beside enemy pill #9 (125,125), margin +7.9, path_danger
-- 342; out of #9's range at f+401 (limit 300).
-- Wanted: a tile inside an enemy pill's range (PILL_RANGE_MAP 9) never wins
-- over a tile outside every pill's range; the sticky pick does not hold an
-- in-range tile then; no out-of-range tile = the old ranking.
-- Test tiles around the tank at (126,125), #9 hostile at (125,125):
--   (126,128) ring3: in range (3.2). expo 60 -> safety -9.0,
--             travel 100 (path danger 96): adj -9 - 0.6*4 - 0.05*96 = -16.2
--   (132,131) ring9: out of range (9.2). expo 0 -> safety 0.0,
--             travel 600 (path danger 560): adj 0 - 0.6*40 - 0.05*560 = -52.0
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_take_cover_out_of_range.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local function cap() end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.cpf_dijkstra_trace_path = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

local TMX, TMY = 126, 125
local DIJ = {}      -- key -> { total, path_danger }
local function key(x, y) return y * 256 + x end
_G.cpf_dijkstra_lookup_by_kind = function(_, x, y)
  local e = DIJ[key(x, y)]
  return e and e[1] or 1e30
end
_G.cpf_dijkstra_trace_path_by_kind = function(_, x, y)
  if not DIJ[key(x, y)] then return nil end
  return { TMX, TMY, x, y }
end
_G.cpf_danger_at = function() return 100 end
_G.cpf_dijkstra_lookup_subtract_by_kind = function(_, x, y)
  local e = DIJ[key(x, y)]
  return e[1] - e[2]
end
_G.cpf_cost_to = function() return 1e30 end
_G.cpf_trace_last_search = function() return {} end

local C      = require("constants")
local G      = require("goals")
local danger = require("danger")
local threat = require("threat")
G.warm_ready = function() return true end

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
local function near(a, b) return a and math.abs(a - b) < 1e-6 end

danger.cover_weight = function() return 0 end
local EXPO = { [key(TMX, TMY)] = 200, [key(126, 128)] = 60, [key(127, 124)] = 20 }
threat.pill_at = function(x, y) return EXPO[key(x, y)] or 0 end

local PILL9 = { mx = 125, my = 125, owner = "hostile", health = 15, anger = 1 }
local function world() return { pills = { [9] = PILL9 }, bases = {}, tanks = {} } end
local function info()
  return { player_number = 1, allies = 0x2, num_players = 4, objects = {},
           tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, inboat = false,
           man_status = 2, trees = 8, shells = 17, mines = 11, armour = 10,
           carried_pills = 0 }
end
local function scan()
  local state = { tick = 97, perc = { enemy_tanks = {} } }
  return G.find_cover_tile(state, world(), info(), TMX, TMY)
end
local function row(cands, mx, my)
  for _, c in ipairs(cands) do
    if not c.reject and c.mx == mx and c.my == my then return c end
  end
end
local function reset_dij()
  DIJ = {}
  DIJ[key(126, 128)] = { 100, 96 }
  DIJ[key(132, 131)] = { 600, 560 }
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("TAKE_COVER_OUT_OF_RANGE default true", C.TAKE_COVER_OUT_OF_RANGE == true)
check("TAKE_COVER_PATH_DANGER_W still 0.05", C.TAKE_COVER_PATH_DANGER_W == 0.05)
check("keel = false", C.PRESETS.keel.TAKE_COVER_OUT_OF_RANGE == false)
check("mast = false", C.PRESETS.mast.TAKE_COVER_OUT_OF_RANGE == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has TAKE_COVER_OUT_OF_RANGE", seen.TAKE_COVER_OUT_OF_RANGE)
end

-- ── 1. in range vs out of range ──────────────────────────────────────────
print("1. tc_in_pill_range")
check("(126,128) in #9 range", G.tc_in_pill_range(world(), 126, 128) == true)
check("(132,131) out of range (9.2 > 9)", G.tc_in_pill_range(world(), 132, 131) == false)
check("(134,125) at 9.0 is in range", G.tc_in_pill_range(world(), 134, 125) == true)
PILL9.health = 0
check("dead pill: no range", G.tc_in_pill_range(world(), 126, 128) == false)
PILL9.health = 15
PILL9.owner = "friendly"
check("own pill: no range", G.tc_in_pill_range(world(), 126, 128) == false)
PILL9.owner = "neutral"
check("neutral pill: in range", G.tc_in_pill_range(world(), 126, 128) == true)
PILL9.owner = "hostile"

-- ── 2. the scan pick ─────────────────────────────────────────────────────
print("2. find_cover_tile")
-- The scan sections test the OUT_OF_RANGE ranking alone (armour 10 beside
-- an angry pill): TAKE_COVER_LETHAL_PATH has its own test
-- (test_take_cover_lethal_path.lua).
C.TAKE_COVER_LETHAL_PATH = false
reset_dij()
do
  local _, best, _, cands = scan()
  local inr, outr = row(cands, 126, 128), row(cands, 132, 131)
  print(string.format("     in-range (126,128) adj %.1f, out-of-range (132,131) adj %.1f",
                      inr.adj, outr.adj))
  check("in-range adj -16.2", near(inr.adj, -16.2), inr.adj)
  check("out-of-range adj -52.0", near(outr.adj, -52.0), outr.adj)
  check("rows flagged", inr.in_range == true and outr.in_range == false)
  check("knob on: best (132,131)", best.mx == 132 and best.my == 131,
        best.mx .. "," .. best.my)

  C.TAKE_COVER_OUT_OF_RANGE = false
  _, best = scan()
  check("knob off: best (126,128)", best.mx == 126 and best.my == 128,
        best.mx .. "," .. best.my)
  C.TAKE_COVER_OUT_OF_RANGE = true
end

print("3. no out-of-range tile: old ranking")
do
  DIJ[key(132, 131)] = nil
  DIJ[key(130, 129)] = { 300, 290 }   -- ring6, in range (6.4), adj -0.6*10-0.05*290 = -20.5
  local _, best, _, cands = scan()
  check("(130,129) in range", row(cands, 130, 129).in_range == true)
  check("fallback: best (126,128)", best.mx == 126 and best.my == 128,
        best.mx .. "," .. best.my)
  reset_dij()
end

-- ── 4. the sticky hold ───────────────────────────────────────────────────
print("4. sticky pick")
danger.panic_scores = function() return true, 20.0, "test" end
danger.should_panic_build = function() return false, nil, "lgm_out" end
local function eval(spot)
  local state = { tick = 97, vuln = 37.5, imdanger = 20.0,
                  perc = { enemy_tanks = {} },
                  _cover_spot = { mx = spot[1], my = spot[2], tick = 90, safety = spot[3] } }
  G._eval_take_cover(state, world(), info(), TMX, TMY, false, 28)
  return state._cover_spot
end
do
  -- (127,124): in #9 range, expo 20 -> safety -3.0 >= best 0.0 - 4: the
  -- old rule holds it.
  DIJ[key(127, 124)] = { 30, 28 }
  local cs = eval({ 127, 124, -3.0 })
  check("knob on: in-range sticky (127,124) dropped for (132,131)",
        cs.mx == 132 and cs.my == 131, cs.mx .. "," .. cs.my)
  C.TAKE_COVER_OUT_OF_RANGE = false
  cs = eval({ 127, 124, -3.0 })
  check("knob off: in-range sticky (127,124) held",
        cs.mx == 127 and cs.my == 124, cs.mx .. "," .. cs.my)
  C.TAKE_COVER_OUT_OF_RANGE = true
  -- (135,127): out of range (9.2), safety 0.0: held.
  DIJ[key(135, 127)] = { 40, 0 }
  cs = eval({ 135, 127, 0.0 })
  check("knob on: out-of-range sticky (135,127) held",
        cs.mx == 135 and cs.my == 127, cs.mx .. "," .. cs.my)
end

C.TAKE_COVER_LETHAL_PATH = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
