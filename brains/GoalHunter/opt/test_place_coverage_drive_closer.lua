-- =========================================================================
-- test_place_coverage_drive_closer.lua — unit tests (2026-12-07) for knob
-- C.PLACE_COVERAGE_DRIVE_CLOSER in builder.set_mode (place_pill_strategic).
--
-- Recorded case (20261207_003915_2_shakedown_oil, bot1, t=27997): the spot
-- (122,118) was under a hostile pill ("coverage" trigger), so the builder was
-- sent from (117,124), a 7.8-tile walk, and an enemy tank shot it. With the
-- knob on, a "coverage" send waits until the leash distance is
-- <= PLACE_COVERAGE_SEND_DIST (5) or the tank's own square is covered.
-- "vuln" / "imdanger" sends are unchanged.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_coverage_drive_closer.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C      = require("constants")
local U      = require("util")
local threat = require("threat")
local danger = require("danger")
local squad  = require("squad")
local B      = require("builder")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

U.ttype      = function() return 4 end
U.ttype_peek = function() return 4 end
local COVERED = {}
threat.coverage_at = function(x, y) return COVERED[y * 256 + x] or 0 end
threat.at          = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
C.BLITZ_NO_BUILD_ACTIVE = false
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0

local function info_at(mx, my)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 1 }
end
local function setmode(tmx, tmy, vuln)
  local st = { tick = 1000, builder = {}, vuln = vuln or 100, imdanger = 100 }
  local goal = { kind = "place_pill_strategic", mx = 122, my = 118 }
  B.set_mode(st, { pills = {}, bases = {} }, info_at(tmx, tmy), goal)
  return st.builder.mode
end

print("knob")
check("PLACE_COVERAGE_DRIVE_CLOSER default true", C.PLACE_COVERAGE_DRIVE_CLOSER == true)
check("PLACE_COVERAGE_SEND_DIST = 5", C.PLACE_COVERAGE_SEND_DIST == 5)
check("PRESETS.mast off", C.PRESETS.mast.PLACE_COVERAGE_DRIVE_CLOSER == false)

print("recorded: spot (122,118) covered, tank at (117,124)")
COVERED[118 * 256 + 122] = 1
check("7.8 tiles out, tank not covered: no send (drive on)", setmode(117, 124) ~= "place_pill", setmode(117, 124))
check("4.2 tiles out (119,121): send", setmode(119, 121) == "place_pill", setmode(119, 121))
COVERED[124 * 256 + 117] = 1
check("7.8 tiles out, tank square covered: send", setmode(117, 124) == "place_pill", setmode(117, 124))
COVERED[124 * 256 + 117] = nil
check("vuln trigger at 7.8 tiles: long send kept", setmode(117, 124, 20) == "place_pill", setmode(117, 124, 20))

print("knob off")
C.PLACE_COVERAGE_DRIVE_CLOSER = false
check("7.8 tiles out: long send (old rule)", setmode(117, 124) == "place_pill", setmode(117, 124))
C.PLACE_COVERAGE_DRIVE_CLOSER = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
