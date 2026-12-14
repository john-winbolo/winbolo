-- =========================================================================
-- test_place_forest_penalty.lua -- standalone unit test (2026-12-12) for
-- C.PLACE_FOREST_PENALTY (goals.lua M.forest_term, place-scan term 22).
-- A forest place tile scores PLACE_FOREST_PENALTY_SC (60) lower: the
-- builder must cut the tree first and place the pill on a second trip.
-- Scores: the placeflip arena (g13 field): A (131,126) is forest and
-- scores about 400; B (129,134) is grass and scores 363-383.
-- No engine: util.ttype is stubbed from a small terrain table.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_forest_penalty.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

local U   = require("util")
local G   = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

local TERR = { ["131,126"] = C.T_FOREST, ["129,134"] = C.T_GRASS, ["128,133"] = C.T_ROAD,
               ["130,130"] = C.T_SWAMP }
local real_ttype = U.ttype
U.ttype = function(mx, my) return TERR[mx .. "," .. my] or C.T_GRASS end

print("defaults and presets")
check("PLACE_FOREST_PENALTY default true", C.PLACE_FOREST_PENALTY == true)
check("PLACE_FOREST_PENALTY_SC 60", C.PLACE_FOREST_PENALTY_SC == 60)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": PLACE_FOREST_PENALTY false", C.PRESETS[pn].PLACE_FOREST_PENALTY == false)
end

print("term 22")
check("forest A: -60", G.forest_term(131, 126) == -60, G.forest_term(131, 126))
check("grass B: 0", G.forest_term(129, 134) == 0, G.forest_term(129, 134))
check("road B2: 0", G.forest_term(128, 133) == 0)
check("swamp: 0", G.forest_term(130, 130) == 0)

-- The pick: plain best of (raw score + term 22).
local function pick(rows)
  local best, bs = nil, -math.huge
  for _, r in ipairs(rows) do
    local s = r[3] + G.forest_term(r[1], r[2])
    if s > bs then best, bs = r, s end
  end
  return best, bs
end

print("a similar grass tile wins")
local b, s = pick({ { 131, 126, 399.5 }, { 129, 134, 382.5 } })
check("A 399.5 forest (339.5) vs B 382.5 grass: B", b[1] == 129 and b[2] == 134, b[1] .. "," .. b[2])
b = pick({ { 131, 126, 442 }, { 129, 134, 383 } })
check("A 442 (382) vs B 383: B (gap 59 < 60)", b[1] == 129)

print("a clearly better forest tile still wins")
b, s = pick({ { 131, 126, 444 }, { 129, 134, 383 } })
check("A 444 (384) vs B 383: A (gap 61 > 60)", b[1] == 131 and math.abs(s - 384) < 1e-9, s)
b = pick({ { 131, 126, 625.9 }, { 129, 134, 362.7 } })
check("A 625.9 vs B 362.7: A", b[1] == 131)

print("knob off")
C.PLACE_FOREST_PENALTY = false
check("off: forest A 0", G.forest_term(131, 126) == 0)
b = pick({ { 131, 126, 399.5 }, { 129, 134, 382.5 } })
check("off: A 399.5 vs B 382.5: A (old pick)", b[1] == 131)
C.PLACE_FOREST_PENALTY = true
U.ttype = real_ttype

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
