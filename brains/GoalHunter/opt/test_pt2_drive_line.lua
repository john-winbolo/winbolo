-- =========================================================================
-- test_pt2_drive_line.lua -- standalone unit tests (2026-12-12) for
-- PT2_WALL_OFF_DRIVE_LINE: no planned blocker on the tank's drive line
-- (pilltake_v2_old.on_drive_line, used by the old and v2 slot_ok).
-- Case: the g13n 0-8 double take (Andrew's bug report). Standoff
-- (124.39,134.39), bearing 197, hold (121.54,143.71). The old search put
-- the wall for pill #5 on (124,135), on the drive line.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pt2_drive_line.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local OLD = require("pilltake_v2_old")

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

print("knob")
check("PT2_WALL_OFF_DRIVE_LINE default true", C.PT2_WALL_OFF_DRIVE_LINE == true)
for _, pn in ipairs({ "mast", "keel" }) do
  check(pn .. ": PT2_WALL_OFF_DRIVE_LINE false", C.PRESETS[pn].PT2_WALL_OFF_DRIVE_LINE == false)
end
local inp = OLD.knob_inp(C, {})
check("inp.drive_line on", inp.drive_line == true)
inp.pill_range = inp.pill_range or 2048
local save = C.PT2_WALL_OFF_DRIVE_LINE
C.PT2_WALL_OFF_DRIVE_LINE = false
check("inp.drive_line off with the knob off", OLD.knob_inp(C, {}).drive_line == false)
C.PT2_WALL_OFF_DRIVE_LINE = save

print("the g13n 0-8 line (standoff 124.39,134.39, bearing 197)")
local deg, px, py = 197, math.floor(124.39 * 256), math.floor(134.39 * 256)
local function on(mx, my) return OLD.on_drive_line(inp, deg, px, py, mx, my) end
check("the standoff square (124,134)", on(124, 134))
check("the old wall square (124,135)", on(124, 135))
check("(123,136): the approach point's square", on(123, 136))
check("(123,138): on the way to the hold", on(123, 138))
-- the hold (121.54,143.71) is 9.75 squares out: inside the line's reach
check("(121,143): the hold's square", on(121, 143))
check("(124,136): beside the line, free", not on(124, 136))
check("(124,137): on #5's path, free", not on(124, 137))
check("(123,140): on #5's path, free", not on(123, 140))
check("(125,133): ahead of the standoff, free", not on(125, 133))
check("(126,127): pill #0's square, free", not on(126, 127))
-- past the hold walk's reach (approach_offset + one pill range)
local len = inp.approach_offset + (inp.pill_range + inp.range_margin) / 256
local fx = 124.39 + math.sin(math.rad(deg)) * (len + 2)
local fy = 134.39 - math.cos(math.rad(deg)) * (len + 2)
check("past the line's end, free", not on(math.floor(fx), math.floor(fy)))

print("straight lines (no divide by zero)")
local function on2(d, mx, my) return OLD.on_drive_line(inp, d, 100.5 * 256, 100.5 * 256, mx, my) end
check("bearing 0 (north): (100,98)", on2(0, 100, 98))
check("bearing 0: (101,98) free", not on2(0, 101, 98))
check("bearing 0: (100,102) behind, free", not on2(0, 100, 102))
check("bearing 90 (east): (103,100)", on2(90, 103, 100))
check("bearing 180 (south): (100,103)", on2(180, 100, 103))
check("bearing 270 (west): (97,100)", on2(270, 97, 100))

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
