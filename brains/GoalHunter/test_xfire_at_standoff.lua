-- =========================================================================
-- test_xfire_at_standoff.lua -- standalone unit tests (2026-12-12) for
-- C.XFIRE_AT_STANDOFF (Andrew Dec 12: "Yes, let's make that a switch we
-- can turn on or off."). The pool-6 crossfire term measures from
-- goals.xfire_point:
--   0. knobs: on by default, off in KEEL and MAST.
--   1. knob on: a double take's chain standoff (floored), else the single
--      take's firing spot (best_spot), else the pill's square.
--   2. knob off: always the pill's square.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_xfire_at_standoff.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end
local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function pt(...) return table.concat({ ... }, ",") end

print("0. knobs")
check("XFIRE_AT_STANDOFF on", C.XFIRE_AT_STANDOFF == true)
check("keel off", C.PRESETS.keel.XFIRE_AT_STANDOFF == false)
check("mast off", C.PRESETS.mast.XFIRE_AT_STANDOFF == false)

-- g13n: pill #13 (130,122); its chain standoff (136.52,120.88) (np13)
local obj  = { mx = 130, my = 122 }
local dbl  = { e = { so = { 136.52, 120.88 } } }
local spot = { mx = 135, my = 119 }

print("1. knob on")
check("double take: chain standoff square (136,120)",
      pt(G.xfire_point(obj, dbl, spot)) == "136,120,dbl", pt(G.xfire_point(obj, dbl, spot)))
check("chain with no standoff: firing spot",
      pt(G.xfire_point(obj, { e = {} }, spot)) == "135,119,spot", pt(G.xfire_point(obj, { e = {} }, spot)))
check("single take: firing spot (135,119)",
      pt(G.xfire_point(obj, nil, spot)) == "135,119,spot", pt(G.xfire_point(obj, nil, spot)))
check("no spot yet: the pill's square",
      pt(G.xfire_point(obj, nil, nil)) == "130,122,pill", pt(G.xfire_point(obj, nil, nil)))

print("2. knob off")
C.XFIRE_AT_STANDOFF = false
check("double take: the pill's square",
      pt(G.xfire_point(obj, dbl, spot)) == "130,122,pill", pt(G.xfire_point(obj, dbl, spot)))
check("single take: the pill's square",
      pt(G.xfire_point(obj, nil, spot)) == "130,122,pill", pt(G.xfire_point(obj, nil, spot)))
C.XFIRE_AT_STANDOFF = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
