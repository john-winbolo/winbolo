-- =========================================================================
-- test_place_forest_spiral.lua -- standalone unit test (2026-12-13) for
-- C.PLACE_FOREST_SPIRAL (goals.lua M.place_forest_spiral): a forest place
-- pick takes the first non-forest tile in a spiral out to
-- PLACE_FOREST_SPIRAL_R (3) that scores within PLACE_PICK_HOLD_MARGIN
-- (15 %) of the forest tile's score without the forest penalty.
-- No engine: util.ttype is stubbed from a terrain table, and try() returns
-- rows from a score table.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_forest_spiral.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C   = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end
-- print2 stub: keep the last line (the module is a callable table).
package.loaded["print2"] = setmetatable({}, {
  __call = function(_, s) _G._last_p2 = s end,
  __index = function() return function() end end })

local U   = require("util")
local G   = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

local TERR
U.ttype = function(mx, my) return TERR[mx .. "," .. my] or C.T_GRASS end

-- A forest pick at (100,100), raw 400, penalised 340: need = 400 - 60 = 340.
local function pick() return { mx = 100, my = 100, score = 340, sc_forest = -60 } end
local function run(scores, cands, terr)
  TERR = terr or { ["100,100"] = C.T_FOREST }
  local calls = {}
  local st = {}
  local r = G.place_forest_spiral(st, cands or {}, pick(), function(cx, cy)
    calls[#calls + 1] = cx .. "," .. cy
    local s = scores[cx .. "," .. cy]
    if s then return { mx = cx, my = cy, score = s } end
    return nil
  end, 7)
  return r, calls, st
end

print("defaults and presets")
check("PLACE_FOREST_SPIRAL default true", C.PLACE_FOREST_SPIRAL == true)
check("PLACE_FOREST_SPIRAL_R 3", C.PLACE_FOREST_SPIRAL_R == 3)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": PLACE_FOREST_SPIRAL false", C.PRESETS[pn].PLACE_FOREST_SPIRAL == false)
end

print("ring order")
local r1 = G.pfs_ring(1)
check("ring 1 has 8 squares", #r1 == 8)
check("ring 1 starts top-left", r1[1][1] == -1 and r1[1][2] == -1)
check("ring 1 second is top-middle", r1[2][1] == 0 and r1[2][2] == -1)
check("ring 1 ends left-middle", r1[8][1] == -1 and r1[8][2] == 0)
check("ring 3 has 24 squares", #G.pfs_ring(3) == 24)

print("pick")
local r, calls = run({ ["101,99"] = 345, ["99,99"] = 360 })
check("first match in order (99,99) 360", r.mx == 99 and r.my == 99, r.mx .. "," .. r.my)
check("one try call", #calls == 1, #calls)
r = run({ ["101,99"] = 345 })
check("(101,99) 345 >= need 340", r.mx == 101 and r.my == 99)
r = run({ ["99,99"] = 339 })
check("339 < need 340: keep forest", r.mx == 100 and r.my == 100)
r, calls = run({ ["100,103"] = 341 })
check("ring 3 match (100,103)", r.mx == 100 and r.my == 103)
check("tried all of rings 1-2 first (24 tries + ring 3 up to it)", #calls > 24, #calls)
r, calls = run({ ["100,104"] = 500 })
check("outside radius 3: keep forest", r.mx == 100 and r.my == 100)
check("48 squares tried", #calls == 48, #calls)

print("need is against the raw score (no penalty)")
r = run({ ["99,99"] = 341 })
check("341: match (raw 400 x 0.85 = 340)", r.mx == 99)
r = run({ ["99,99"] = 290 })
check("290 (>= 340 x 0.85 = 289 but < 340): no match", r.mx == 100)

print("forest tiles are skipped")
r, calls = run({ ["99,99"] = 999, ["100,99"] = 350 }, nil, { ["100,100"] = C.T_FOREST, ["99,99"] = C.T_FOREST })
check("forest (99,99) skipped, (100,99) taken", r.mx == 100 and r.my == 99)
check("forest tile not tried", calls[1] == "100,99", calls[1])

print("rows the scan already scored are used, not re-scored")
r, calls = run({}, { { mx = 99, my = 99, score = 380 } })
check("scan row (99,99) 380 taken", r.mx == 99 and r.my == 99)
check("no try call", #calls == 0, #calls)
r, calls = run({ ["99,99"] = 999 }, { { mx = 99, my = 99, score = 100 } })
check("scan row 100 wins over try (not called for it)", calls[1] ~= "99,99")

print("not forest: nothing happens")
TERR = {}
local p = pick()
local n = 0
local rr = G.place_forest_spiral({}, {}, p, function() n = n + 1 end, 7)
check("grass pick returned as is", rr == p and n == 0)

print("log line")
run({ ["99,99"] = 360 })
if HAS_PRINT2 then
  check("print2 PLACE_FOREST_SPIRAL", _G._last_p2 and _G._last_p2:find("PLACE_FOREST_SPIRAL t=7 from=%(100,100%)") ~= nil, _G._last_p2)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
