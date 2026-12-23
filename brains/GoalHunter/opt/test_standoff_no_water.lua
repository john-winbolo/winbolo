-- =========================================================================
-- test_standoff_no_water.lua -- standalone unit tests (2026-12-05) for
-- C.STANDOFF_NO_WATER (standoff_terrain.lua and its callers).
--
-- Bob's Country Bunker bot1 attacking pill #9 (118,124): the blitz engage
-- spot (bes) was (122.47,119.23), a BOAT square. A tank that drives onto a
-- boat square picks up the boat, and a shell fired from a boat stops on the
-- first land square, so the shot could never land.
--
-- Rule with the knob on: BOAT and DEEPSEA squares are always rejected; a
-- RIVER square is rejected unless the pill health is <=
-- STANDOFF_NO_WATER_PILL_HP (3), and then it stays a candidate but pays the
-- river penalty (C.STANDOFF_RIVER_LOWHP_PENALTY in score_standoff).
--   1. knobs: defaults, off in KEEL and MAST.
--   2. helper truth table: every terrain, hp 1 / 3 / 4 / none, knob off.
--   3. blitz_pick_from_scan: the best scan spot is a boat square, the pick
--      takes the next land spot; knob off picks the boat square (old pick).
--   4. score_standoff: a river square, pill hp 3, scores the penalty worse
--      than the same square as grass (so the land spot wins); pill hp 4 on
--      river and any boat square score math.huge.
--   5. STANDOFF_WATER log: one line per new reason, quiet on a repeat.
--   6. charge pull: water squares refused; a river pull (pill hp <= 3) keeps
--      a planned spot that is on land.
--   7. kill_hardline neighbour: water squares out; a river tile (pill hp <= 3)
--      only when no land tile qualifies.
--   8. shield scan: score_candidate square check and _pick_best (the C
--      scan_c pick), knob on and off.
-- No engine: a hand-made map, stubbed pathfinder and threat.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_standoff_no_water.lua
-- Against the stripped production copies, run it from opt/:
--   cd opt && <luajit> ../test_standoff_no_water.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call  = function(_, s) LOG[#LOG + 1] = tostring(s) end,
  __index = function() return function() end end,
})
_G.print2 = _G.print2 or function() end
_G._PRINT2_ENABLED = true
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

local C   = require("constants")
local U   = require("util")
local TH  = require("threat")
local cpf = require("cpathfinder")
local ST  = require("standoff_terrain")
local A   = require("attack")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── Map and stubs ────────────────────────────────────────────────────────
local TILES = {}
local function set_tt(mx, my, tt) TILES[my * 256 + mx] = tt end
U.ttype      = function(mx, my) return TILES[my * 256 + mx] or C.T_GRASS end
U.ttype_peek = U.ttype
TH.at = function() return 0 end
cpf.simulate_shot = function() return nil end      -- "sim unavailable": clear shot
cpf.dijkstra_lookup_by_kind = function() return 10 end
cpf.estimate_cost = function() return 10 end
cpf.influence_at = function() return 0 end

-- The stripped production copies (opt/) have no print2 lines: skip the log
-- checks there.
local HAS_LOG = true
do
  local path = package.searchpath and package.searchpath("standoff_terrain", package.path)
  local f = path and io.open(path, "rb")
  if f then HAS_LOG = f:read("*a"):find("STANDOFF_WATER t=", 1, true) ~= nil; f:close() end
end
local function check_log(name, cond, got)
  if HAS_LOG then check(name, cond, got) else print("  skip " .. name .. " (stripped copy)") end
end

local KNOB0 = C.STANDOFF_NO_WATER
local function knob(on) C.STANDOFF_NO_WATER = on end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("STANDOFF_NO_WATER on by default", KNOB0 == true, KNOB0)
check("STANDOFF_NO_WATER_PILL_HP = 3", C.STANDOFF_NO_WATER_PILL_HP == 3, C.STANDOFF_NO_WATER_PILL_HP)
check("STANDOFF_RIVER_LOWHP_PENALTY = 150", C.STANDOFF_RIVER_LOWHP_PENALTY == 150, C.STANDOFF_RIVER_LOWHP_PENALTY)
check("KEEL: off", C.PRESETS.keel.STANDOFF_NO_WATER == false, C.PRESETS.keel.STANDOFF_NO_WATER)
check("MAST: off", C.PRESETS.mast.STANDOFF_NO_WATER == false, C.PRESETS.mast.STANDOFF_NO_WATER)

-- ── 2. helper truth table ────────────────────────────────────────────────
print("2. helper truth table")
knob(true)
local NAMES = {
  [C.T_BUILDING] = "BUILDING", [C.T_RIVER] = "RIVER", [C.T_SWAMP] = "SWAMP",
  [C.T_CRATER] = "CRATER", [C.T_ROAD] = "ROAD", [C.T_FOREST] = "FOREST",
  [C.T_RUBBLE] = "RUBBLE", [C.T_GRASS] = "GRASS", [C.T_HALFBUILD] = "HALFBUILD",
  [C.T_BOAT] = "BOAT", [C.T_DEEPSEA] = "DEEPSEA", [C.T_REFBASE] = "REFBASE",
  [C.T_PILLBOX] = "PILLBOX",
}
local function expect(tt, hp)
  if tt == C.T_BOAT or tt == C.T_DEEPSEA then return true end
  if tt == C.T_RIVER then return (hp or 15) > 3 end
  return false
end
for tt, name in pairs(NAMES) do
  set_tt(50, 50, tt)
  for _, hp in ipairs({ 1, 3, 4, 15, false }) do
    local pill = hp and { health = hp } or {}
    local got = ST.water_spot_rejected(50, 50, pill)
    local want = expect(tt, hp or nil)
    check(string.format("%s hp=%s -> %s", name, hp and tostring(hp) or "none",
      want and "rejected" or "allowed"), got == want, got)
  end
end
set_tt(50, 50, C.T_BOAT)
check("BOAT, no pill table at all -> rejected", ST.water_spot_rejected(50, 50, nil) == true)
set_tt(50, 50, C.T_RIVER)
check("RIVER, no pill table at all -> rejected (full health)", ST.water_spot_rejected(50, 50, nil) == true)
knob(false)
for _, tt in ipairs({ C.T_BOAT, C.T_DEEPSEA, C.T_RIVER }) do
  set_tt(50, 50, tt)
  check("knob off: " .. NAMES[tt] .. " hp=15 -> allowed",
    ST.water_spot_rejected(50, 50, { health = 15 }) == false)
end
-- knob off reads no terrain at all
local reads = 0
local tt_saved = U.ttype
U.ttype = function(...) reads = reads + 1; return tt_saved(...) end
ST.water_spot_rejected(50, 50, { health = 15 })
U.ttype = tt_saved
check("knob off: no terrain read", reads == 0, reads)
TILES = {}

-- ── 3. blitz_pick_from_scan ──────────────────────────────────────────────
print("3. blitz_pick_from_scan (scan level)")
local PMX, PMY = 118, 124
C.BLITZ_SPOT_LOS_MARGIN = 0
local world = { pill_at = {}, pills = {}, bases = {} }
local pill9 = { mx = PMX, my = PMY, health = 8, owner = "hostile", id = 9 }
world.pill_at[PMY * 256 + PMX] = { { pill = pill9, id = 9 } }
world.pills[9] = pill9
set_tt(122, 119, C.T_BOAT)
set_tt(121, 119, C.T_ROAD)
local spots = {
  { mx = 122, my = 119, cx = 122.47, cy = 119.23, has_los = true, total_score = 5,  deg = 37 },
  { mx = 112, my = 121, cx = 112.40, cy = 121.60, has_los = true, total_score = 20, deg = 290 },
  { mx = 124, my = 128, cx = 124.10, cy = 128.30, has_los = true, total_score = 90, deg = 125 },
}
local function pick()
  local st = { tick = 100, goal = { target_id = 9 } }
  local mx, my = A._blitz_pick_from_scan(spots, st, 130, 110, nil, PMX, PMY, world, {})
  return mx, my
end
knob(true)
LOG = {}
local mx, my = pick()
check("knob on: boat spot (122,119) skipped, next land spot (112,121) taken",
  mx == 112 and my == 121, tostring(mx) .. "," .. tostring(my))
local logged = false
for _, l in ipairs(LOG) do
  if l:find("STANDOFF_WATER", 1, true) and l:find("src=blitz_pick", 1, true)
     and l:find("spot=(122,119)", 1, true) and l:find("pill=#9", 1, true) then logged = true end
end
check_log("knob on: STANDOFF_WATER line for the boat spot", logged, LOG[1])
knob(false)
mx, my = pick()
check("knob off: boat spot (122,119) picked (old pick)", mx == 122 and my == 119,
  tostring(mx) .. "," .. tostring(my))
-- every spot on water: no spot (the existing no-spot path runs)
knob(true)
set_tt(112, 121, C.T_DEEPSEA)
set_tt(124, 128, C.T_RIVER)
mx = pick()
check("knob on: every spot on boat / deep sea / river (hp 8) -> nil", mx == nil, mx)
-- a nearly dead pill: the river spot is a candidate again
pill9.health = 3
mx, my = pick()
check("knob on, pill hp 3: river spot (124,128) is a candidate", mx == 124 and my == 128,
  tostring(mx) .. "," .. tostring(my))
pill9.health = 8
TILES = {}

-- ── 4. score_standoff (river penalty) ────────────────────────────────────
print("4. score_standoff: river penalty")
local SS = A._score_standoff
local wpill = { mx = 100, my = 100, health = 3, owner = "hostile" }
local sworld = { pills = {}, bases = {}, pill_at = {} }
local info = { tankx = 90 * 256 + 128, tanky = 100 * 256 + 128, shells = 40, mines = 0 }
-- The spot (94,100) west of the pill; the river runs along row 100 from the
-- spot to the pill, so a boat shell has an all-water line to the pill.
for x = 95, 99 do set_tt(x, 100, C.T_RIVER) end
knob(true)
set_tt(94, 100, C.T_GRASS)
local s_land = SS(sworld, 94, 100, wpill, info)
set_tt(94, 100, C.T_RIVER)
local s_river = SS(sworld, 94, 100, wpill, info)
check("land spot scores finite", s_land < math.huge, s_land)
check("river spot, pill hp 3: a candidate (finite score)", s_river < math.huge, s_river)
check("river spot, pill hp 3: worse than the same spot as grass by the penalty",
  math.abs((s_river - s_land) - C.STANDOFF_RIVER_LOWHP_PENALTY) < 1e-6, s_river - s_land)
check("so the land spot wins the pick", s_land < s_river)
C.STANDOFF_RIVER_LOWHP_PENALTY = 400
local s_river400 = SS(sworld, 94, 100, wpill, info)
check("penalty knob 400: river - land = 400", math.abs((s_river400 - s_land) - 400) < 1e-6, s_river400 - s_land)
C.STANDOFF_RIVER_LOWHP_PENALTY = 150
wpill.health = 4
check("river spot, pill hp 4: rejected (math.huge)", SS(sworld, 94, 100, wpill, info) == math.huge)
set_tt(94, 100, C.T_BOAT)
wpill.health = 1
check("boat spot, pill hp 1: rejected (math.huge)", SS(sworld, 94, 100, wpill, info) == math.huge)
set_tt(94, 100, C.T_DEEPSEA)
check("deep sea spot, pill hp 1: rejected (math.huge)", SS(sworld, 94, 100, wpill, info) == math.huge)
knob(false)
set_tt(94, 100, C.T_RIVER)
wpill.health = 15
local s_off = SS(sworld, 94, 100, wpill, info)
check("knob off: river spot hp 15 scores finite, old 150 penalty",
  s_off < math.huge and math.abs((s_off - s_land) - 150) < 1e-6, s_off - s_land)
set_tt(94, 100, C.T_BOAT)
check("knob off: boat spot scores finite (old pick)", SS(sworld, 94, 100, wpill, info) < math.huge)
TILES = {}

-- ── 5. log edge trigger ──────────────────────────────────────────────────
print("5. STANDOFF_WATER log")
knob(true)
_G._PRINT2_ENABLED = true
set_tt(60, 60, C.T_BOAT)
local st = { tick = 7 }
LOG = {}
ST.skip(st, "plan_position", 60, 60, { health = 10 }, 4)
ST.skip(st, "plan_position", 60, 60, { health = 10 }, 4)
check_log("same reason twice: one line", #LOG == 1, #LOG)
check_log("line text", LOG[1] == "STANDOFF_WATER t=7 src=plan_position spot=(60,60) tt=9 pill=#4 hp=10 -> skip", LOG[1])
ST.skip(st, "plan_position", 60, 60, { health = 9 }, 4)
check_log("pill health changed: a new line", #LOG == 2, #LOG)
ST.skip(st, "shield_adopt", 60, 60, { health = 9 }, 4)
check_log("other source: a new line", #LOG == 3, #LOG)
set_tt(60, 60, C.T_GRASS)
ST.skip(st, "plan_position", 60, 60, { health = 9 }, 4)
check_log("land square: no line", #LOG == 3, #LOG)
TILES = {}

-- ── 6. steering charge pull ──────────────────────────────────────────────
-- Pill at (100,100), planned spot 7.4 tiles due east (107.9,100.5). The pull
-- to 7.0 tiles lands at (107.5,100.5) = square (107,100); the planned spot
-- sits on square (107,100) too, so put the water there and check the pull
-- is refused (spot unchanged) or taken.
print("6. steering charge pull")
local S = require("steering")
local cpill = { mx = 100, my = 100, health = 8 }
local cworld = { pills = { [5] = cpill } }
local function pull()
  local g = { mx = 100, my = 100, target_id = 5, standoff_fx = 107.9, standoff_fy = 100.5 }
  S._charge_pull({ tick = 1 }, cworld, g)
  return g
end
local R2 = C.ATTACK_PILL_STANDOFF_CHARGE or 7.0
local function pulled(g) return math.abs(g.standoff_fx - (100.5 + R2)) < 1e-9 end
knob(true)
local g = pull()
check("knob on, grass: pull taken", pulled(g) and g._charge_pulled == true, g.standoff_fx)
set_tt(107, 100, C.T_BOAT)
g = pull()
check("knob on, boat: pull refused, planned spot kept", g.standoff_fx == 107.9 and g._charge_pulled == true, g.standoff_fx)
set_tt(107, 100, C.T_DEEPSEA)
g = pull()
check("knob on, deep sea: pull refused", g.standoff_fx == 107.9, g.standoff_fx)
set_tt(107, 100, C.T_RIVER)
g = pull()
check("knob on, river, pill hp 8: pull refused", g.standoff_fx == 107.9, g.standoff_fx)
cpill.health = 3
g = pull()
check("knob on, river, pill hp 3: pull taken", pulled(g), g.standoff_fx)
cpill.health = 8
set_tt(107, 100, C.T_BOAT)
knob(false)
g = pull()
check("knob off, boat: pull taken (old pull)", pulled(g), g.standoff_fx)
TILES = {}
-- River pull vs land planned spot: planned (108.2,100.5) = square (108,100),
-- the pull lands on (107,100). Pill hp 3, so a river pull square is allowed.
local function pull2()
  local g2 = { mx = 100, my = 100, target_id = 5, standoff_fx = 108.2, standoff_fy = 100.5 }
  S._charge_pull({ tick = 1 }, cworld, g2)
  return g2
end
cpill.health = 3
knob(true)
set_tt(107, 100, C.T_RIVER)
g = pull2()
check("knob on, river pull, hp 3, planned on land: planned spot kept",
  g.standoff_fx == 108.2 and g._charge_pulled == true, g.standoff_fx)
check_log("river pull kept planned: one STANDOFF_WATER line",
  LOG[#LOG] and LOG[#LOG]:find("src=charge_pull spot=(107,100)", 1, true) ~= nil, LOG[#LOG])
set_tt(108, 100, C.T_RIVER)
g = pull2()
check("knob on, river pull, hp 3, planned on river too: pull taken", pulled(g), g.standoff_fx)
set_tt(108, 100, C.T_BOAT)
g = pull2()
check("knob on, river pull, hp 3, planned on boat: pull taken", pulled(g), g.standoff_fx)
set_tt(108, 100, C.T_GRASS)
set_tt(107, 100, C.T_GRASS)
g = pull2()
check("knob on, land pull, planned on land: pull taken", pulled(g), g.standoff_fx)
set_tt(107, 100, C.T_RIVER)
knob(false)
g = pull2()
check("knob off, river pull, planned on land: pull taken (old pull)", pulled(g), g.standoff_fx)
cpill.health = 8
TILES = {}

-- ── 7. steering kill_hardline neighbour pick ─────────────────────────────
-- Pill at (100,100), tank east at (104.5,100.5): the nearest neighbour is
-- (101,100), the next nearest (101,99) / (101,101).
print("7. steering kill_hardline neighbour pick")
local hpill = { mx = 100, my = 100, health = 8 }
local hinfo = { tankx = 104 * 256 + 128, tanky = 100 * 256 + 128 }
local function hpick()
  local c = S._hardline_pick_neighbour({ tick = 1 }, { target_id = 6, _hardline_bad = {} }, hpill, hinfo)
  return c and (c.mx .. "," .. c.my) or "nil"
end
knob(true)
check("knob on, grass: nearest (101,100)", hpick() == "101,100", hpick())
set_tt(101, 100, C.T_BOAT)
local p = hpick()
check("knob on, boat at (101,100): next land tile", p == "101,99" or p == "101,101", p)
set_tt(101, 100, C.T_DEEPSEA)
p = hpick()
check("knob on, deep sea at (101,100): next land tile", p == "101,99" or p == "101,101", p)
set_tt(101, 100, C.T_RIVER)
p = hpick()
check("knob on, river, pill hp 8: next land tile", p == "101,99" or p == "101,101", p)
hpill.health = 3
p = hpick()
check("knob on, river, pill hp 3: nearer river tile loses to the next land tile",
  p == "101,99" or p == "101,101", p)
knob(false)
check("knob off, river, pill hp 3: nearest river tile (old pick)", hpick() == "101,100", hpick())
knob(true)
-- Only the far side is land: (99,100) grass, every other tile boat, the
-- near tile (101,100) river. Land still wins over the nearer river tile.
for ddx = -1, 1 do for ddy = -1, 1 do
  if not (ddx == 0 and ddy == 0) then set_tt(100 + ddx, 100 + ddy, C.T_BOAT) end
end end
set_tt(101, 100, C.T_RIVER)
set_tt(99, 100, C.T_GRASS)
check("knob on, river hp 3 near, land only on the far side: far land tile", hpick() == "99,100", hpick())
-- No land tile at all: river all round -> the nearest river tile.
for ddx = -1, 1 do for ddy = -1, 1 do
  if not (ddx == 0 and ddy == 0) then set_tt(100 + ddx, 100 + ddy, C.T_RIVER) end
end end
check("knob on, river all round, hp 3: nearest river tile", hpick() == "101,100", hpick())
-- River and boat only: the river tile (river beats nothing).
set_tt(101, 100, C.T_BOAT); set_tt(101, 99, C.T_BOAT); set_tt(101, 101, C.T_BOAT)
p = hpick()
check("knob on, no land, hp 3: nearest river tile", p == "100,99" or p == "100,101", p)
hpill.health = 8
TILES = {}
for ddx = -1, 1 do for ddy = -1, 1 do
  if not (ddx == 0 and ddy == 0) then set_tt(100 + ddx, 100 + ddy, C.T_BOAT) end
end end
check("knob on, boat all round: no tile (kill_hardline aborts)", hpick() == "nil", hpick())
knob(false)
check("knob off, boat all round: nearest (101,100) (old pick)", hpick() == "101,100", hpick())
TILES = {}

-- ── 8. shield scan: candidate square and best pick ───────────────────────
-- attack_shield score_candidate (is the square a valid tile) and _pick_best
-- (the C scan_c pick, naShieldStandoffWaterPick). Knob off: river and deep
-- sea are out in score_candidate, a boat square is in, and the pick is the
-- plain highest score. Knob on: boat / deep sea out, river out while the pill
-- health is above 3; a river square kept ranks by score - 150, raw score kept.
print("8. shield scan: candidate square and best pick")
local SH = require("attack_shield")
local function valid(tt, hp)
  set_tt(70, 70, tt)
  local cand = { mx = 70, my = 70, cx = 70.5, cy = 70.5, deg = 90, aims = {},
                 valid_tile = false, score = 0 }
  -- Only valid_tile matters here; it is set before the aim scoring, so an
  -- error from the stubbed world later on does not change it.
  pcall(SH._score_candidate, cand, { mx = 77, my = 70, health = hp },
        { pill_at = {}, pills = {}, bases = {} }, 77 * 256 + 128, 70 * 256 + 128,
        false, 0, 3.0)
  return cand.valid_tile
end
knob(false)
check("knob off: river hp 3 square out (old rule)", valid(C.T_RIVER, 3) == false)
check("knob off: deep sea square out (old rule)", valid(C.T_DEEPSEA, 3) == false)
check("knob off: boat square in (old rule)", valid(C.T_BOAT, 15) == true)
check("knob off: grass square in", valid(C.T_GRASS, 15) == true)
knob(true)
check("knob on: river hp 3 square in", valid(C.T_RIVER, 3) == true)
check("knob on: river hp 8 square out", valid(C.T_RIVER, 8) == false)
check("knob on: deep sea square out", valid(C.T_DEEPSEA, 1) == false)
check("knob on: boat square out", valid(C.T_BOAT, 1) == false)
check("knob on: grass square in", valid(C.T_GRASS, 15) == true)
-- pick: land (40,40) score 100, water (41,40) score s2
local function pk(tt, hp, s2, water_first)
  set_tt(40, 40, C.T_GRASS); set_tt(41, 40, tt)
  local land  = { mx = 40, my = 40, score = 100 }
  local water = { mx = 41, my = 40, score = s2 }
  local list = water_first and { water, land } or { land, water }
  local b = SH._pick_best(list, { health = hp })
  return b == land and "land" or b == water and "water" or "nil", b
end
knob(true)
check("knob on: river hp 3, 200 (rank 50) < land 100 -> land", pk(C.T_RIVER, 3, 200) == "land")
local w, wb = pk(C.T_RIVER, 3, 300)
check("knob on: river hp 3, 300 (rank 150) > land 100 -> river", w == "water", w)
check("knob on: river winner keeps its raw score 300", wb and wb.score == 300, wb and wb.score)
check("knob on: river hp 3, 250 (rank 100) ties land 100, land first -> land",
  pk(C.T_RIVER, 3, 250) == "land")
check("knob on: same tie, river first -> river", pk(C.T_RIVER, 3, 250, true) == "water")
check("knob on: river hp 8, 300 -> land", pk(C.T_RIVER, 8, 300) == "land")
check("knob on: deep sea 300 -> land", pk(C.T_DEEPSEA, 1, 300) == "land")
check("knob on: boat 300 -> land", pk(C.T_BOAT, 1, 300) == "land")
set_tt(41, 40, C.T_RIVER)
local only = { mx = 41, my = 40, score = 50 }
check("knob on: only a river candidate, rank -100 -> still picked",
  SH._pick_best({ only }, { health = 3 }) == only)
check("knob on: banned river angle never picked",
  SH._pick_best({ { mx = 41, my = 40, score = 900, banned_angle = true } }, { health = 3 }) == nil)
knob(false)
check("knob off: boat 300 > land 100 -> boat (old pick)", pk(C.T_BOAT, 1, 300) == "water")
check("knob off: river 200 > land 100 -> river (old pick, no penalty)", pk(C.T_RIVER, 3, 200) == "water")
check("knob off: tie 100 / 100, land first -> land", pk(C.T_DEEPSEA, 1, 100) == "land")
TILES = {}

C.STANDOFF_NO_WATER = KNOB0
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
