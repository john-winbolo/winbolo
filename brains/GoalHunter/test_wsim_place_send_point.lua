-- =========================================================================
-- test_wsim_place_send_point.lua -- unit tests (2026-12-10) for knob
-- C.WSIM_PLACE_SEND_POINT: the world sim of a place_pill_strategic row ends
-- at the builder's send point when a hostile pill covers the drop square.
--
-- Recorded case (debug session 20261210_051927_4_helm100d_g066, bot1,
-- t=42797): drop square (124,132), 3 tiles from enemy pill #10 (121,132).
-- The sim drove onto it and dwelt 80 ticks: "wsim:42dmg ... KILL", +100,000,
-- so the support pill for our pill #13 lost to defend_pill. The real
-- dispatch (builder.set_mode, PLACE_COVERAGE_DRIVE_CLOSER) sends the builder
-- from leash distance <= PLACE_COVERAGE_SEND_DIST (5) or from the first
-- covered square, and never drives onto the drop square.
--
-- Parts:
--   a. knob and presets
--   b. cworldsim.place_send_path (pure)
--   c. goals wsim_evaluate_goal: the path the sim gets, and the dwell
--
-- Run from this directory:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_wsim_place_send_point.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local U = require("util")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local function last(path)
  local n = math.floor(#path / 2)
  if n == 0 then return nil end
  return path[2 * n - 1] .. "," .. path[2 * n]
end

-- ── a. knob ───────────────────────────────────────────────────────────────
print("a. knob")
check("WSIM_PLACE_SEND_POINT on", C.WSIM_PLACE_SEND_POINT == true)
check("PRESETS.mast off", C.PRESETS.mast.WSIM_PLACE_SEND_POINT == false)
check("PRESETS.keel off", C.PRESETS.keel.WSIM_PLACE_SEND_POINT == false)
check("PLACE_COVERAGE_SEND_DIST 5 (reused)", C.PLACE_COVERAGE_SEND_DIST == 5)
check("PLACE_DISPATCH_MAX_DIST 15 (reused)", C.PLACE_DISPATCH_MAX_DIST == 15)

-- ── b. place_send_path ────────────────────────────────────────────────────
print("b. place_send_path")
local wsim = require("cworldsim")
local edist = function(a, b, c, d) return math.sqrt((a - c) ^ 2 + (b - d) ^ 2) end
local none = function() return false end

-- g066: tank (117,138) to drop (124,132), a diagonal then straight path.
local P = { 118,137, 119,136, 120,135, 121,134, 122,133, 123,132, 124,132 }
do
  local out, i = wsim.place_send_path(P, 117, 138, 124, 132, none, edist, 5, 15)
  -- (121,134): edist to (124,132) = 3.6 <= 5; (120,135) = 5.0 <= 5.
  check("g066 path ends at the first square within 5", last(out) == "120,135", last(out))
  check("  cut index 3", i == 3, i)
  check("  input not changed", #P == 14, #P)
end
do
  -- A covered square earlier on the path sends first.
  local cov = function(x, y) return x == 119 and y == 136 end
  local out, i = wsim.place_send_path(P, 117, 138, 124, 132, cov, edist, 5, 15)
  check("covered square on the path sends", last(out) == "119,136" and i == 2, last(out))
end
do
  -- The tank's own square is asked first.
  local out, i = wsim.place_send_path(P, 121, 135, 124, 132, none, edist, 5, 15)
  check("tank square within 5: path = the tank square", last(out) == "121,135" and #out == 2 and i == 0,
        last(out) .. " n=" .. #out)
  local cov = function(x, y) return x == 117 and y == 138 end
  out, i = wsim.place_send_path(P, 117, 138, 124, 132, cov, edist, 5, 15)
  check("tank square covered: path = the tank square", #out == 2 and i == 0, #out)
end
do
  -- A covered square beyond PLACE_DISPATCH_MAX_DIST does not send.
  local far = {}
  for x = 101, 124 do far[#far + 1] = x; far[#far + 1] = 132 end
  local cov = function(x, y) return x <= 105 end
  local out, i = wsim.place_send_path(far, 100, 132, 124, 132, cov, edist, 5, 15)
  check("covered beyond max dist: no send there", last(out) == "119,132" and i == 19, last(out))
end
do
  -- Drive-closer off: send dist = max dist, the first square within 15.
  local far = {}
  for x = 101, 124 do far[#far + 1] = x; far[#far + 1] = 132 end
  local out = wsim.place_send_path(far, 100, 132, 124, 132, none, edist, 15, 15)
  check("send dist 15: first square within 15", last(out) == "109,132", last(out))
end
do
  local out, i = wsim.place_send_path({}, 117, 138, 124, 132, none, edist, 5, 15)
  check("empty path, tank far: unchanged, no cut", #out == 0 and i == nil, i)
end

-- ── c. wsim_evaluate_goal ─────────────────────────────────────────────────
print("c. wsim_evaluate_goal")
_G.clock_us = function() return 0 end
local threat = require("threat")
local cpf = require("cpathfinder")
local COV = {}
threat.coverage_at = function(x, y) return COV[y * 256 + x] or 0 end
local G = require("goals")
local seen = {}
cpf.dijkstra_trace_path = function() return { 117,138, 118,137, 119,136, 120,135, 121,134, 122,133, 123,132, 124,132 } end
wsim.snapshot = function(world, info, path) seen.path = path end
wsim.set_dwell = function(d) seen.dwell = d end
wsim.set_exit_start = function() end
wsim.run = function() return { damage = 0, ticks = 100, armour = 40, killed = false } end
local info = { tankx = 117 * 256 + 128, tanky = 138 * 256 + 128, armour = 40 }
local goal = { kind = "place_pill_strategic", mx = 124, my = 132 }

local function run()
  seen = {}
  local _, _, desc = G._wsim_evaluate_goal(goal, { pills = {} }, info)
  return desc or ""
end

-- Drop square not covered: the sim drives onto it (unchanged).
local d = run()
check("drop not covered: path ends on the drop square", last(seen.path) == "124,132", last(seen.path))
check("  dwell = the floor (walk 0)", seen.dwell == C.WSIM_DWELL_MIN_TICKS, seen.dwell)
check("  no send@ in the desc", not d:find("send@"), d)

-- g066: the drop square is covered by enemy pill #10.
COV[132 * 256 + 124] = 1; COV[132 * 256 + 123] = 1; COV[133 * 256 + 122] = 1
local _range_euclid = C.RANGE_EUCLID
C.RANGE_EUCLID = false
d = run()
check("covered: path ends at the send point (120,135)", last(seen.path) == "120,135", last(seen.path))
local walk = 4   -- C.RANGE_EUCLID off: Chebyshev (120,135) -> (124,132)
local want = math.max(C.WSIM_DWELL_MIN_TICKS, math.min(C.WSIM_DWELL_MAX_TICKS,
  2 * walk * C.WSIM_DWELL_TICKS_PER_TILE + C.WSIM_DWELL_BUILD_TICKS))
check("  off: dwell priced from the send point (Chebyshev walk 4)", seen.dwell == want, seen.dwell .. " want " .. want)
C.RANGE_EUCLID = true
d = run()
check("  on: path still ends at the send point (120,135)", last(seen.path) == "120,135", last(seen.path))
walk = 5         -- C.RANGE_EUCLID on: straight line (4,3) = 5
want = math.max(C.WSIM_DWELL_MIN_TICKS, math.min(C.WSIM_DWELL_MAX_TICKS,
  2 * walk * C.WSIM_DWELL_TICKS_PER_TILE + C.WSIM_DWELL_BUILD_TICKS))
check("  on: dwell priced from the send point (straight walk 5)", seen.dwell == want, seen.dwell .. " want " .. want)
C.RANGE_EUCLID = _range_euclid
check("  desc says send@(120,135)", d:find("send@%(120,135%)") ~= nil, d)

-- Tank already within 5: the sim sits on the tank square.
info.tankx, info.tanky = 121 * 256 + 128, 135 * 256 + 128
cpf.dijkstra_trace_path = function() return { 121,135, 122,134, 123,133, 124,132 } end
d = run()
check("tank within 5: path = the tank square", #seen.path == 2 and last(seen.path) == "121,135",
      tostring(last(seen.path)))
check("  desc says here", d:find("send@%(121,135%)here") ~= nil, d)

-- Focused spike row: unchanged (wsim_goal ends it at the stand place).
info.tankx, info.tanky = 117 * 256 + 128, 138 * 256 + 128
cpf.dijkstra_trace_path = function() return { 117,138, 118,137, 119,136, 120,135, 121,134, 122,133, 123,132, 124,132 } end
goal._focus_spike = true
run()
check("focused spike: path ends on the goal square", last(seen.path) == "124,132", last(seen.path))
goal._focus_spike = nil

-- Not a place row: unchanged.
goal.kind = "capture_base"
run()
check("capture_base: path ends on the goal square", last(seen.path) == "124,132", last(seen.path))
goal.kind = "place_pill_strategic"

-- Knob off: drives onto the drop square.
C.WSIM_PLACE_SEND_POINT = false
d = run()
check("knob off: path ends on the drop square", last(seen.path) == "124,132", last(seen.path))
check("  knob off: no send@", not d:find("send@"), d)
C.WSIM_PLACE_SEND_POINT = true

-- Drive-closer off: the send point is the first square within 15 (the tank square here).
C.PLACE_COVERAGE_DRIVE_CLOSER = false
run()
check("drive closer off: sends from the tank square", #seen.path == 2 and last(seen.path) == "117,138",
      tostring(last(seen.path)))
C.PLACE_COVERAGE_DRIVE_CLOSER = true

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
