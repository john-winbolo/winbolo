-- =========================================================================
-- test_ally_fire_lane.lua -- standalone unit tests (2026-12-12) for
-- C.BUILD_OFF_ALLY_FIRE_LINE (ally_fire_lane.lua; arenas allyfire_a_on /
-- allyfire_a_off):
--   1. knob and presets
--   2. a human ally's shell at pill A: lane to A only; crossfire pill B is
--      not a lane until his shells turn to it (double take)
--   3. lane squares, the pill and tank squares not on it, off-lane squares
--   4. a bot ally's shell gives no lane (human only)
--   5. the lane ends after ORDER_HUMAN_SHOOTING_WINDOW_TICKS with no shot
--   6. a player's own place order (goal pill_place) is exempt
--   7. knob off: no lane
-- No engine.
--
-- Run from this directory:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_ally_fire_lane.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
local C   = require("constants")
local AFL = require("ally_fire_lane")
local logs = {}
getmetatable(require("print2")).__call = function(_, s) logs[#logs + 1] = s end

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

local function W(m) return m * 256 + 128 end

-- The arena layout: ally (seat 1) at (126,126), enemy pill A (126,120),
-- enemy pill B (132,126), the ally's own pill (127,124), our seat 0.
local function world()
  return { pills = {
    [1] = { mx = 126, my = 120, owner = "hostile", health = 15 },
    [2] = { mx = 132, my = 126, owner = "hostile", health = 15 },
    [3] = { mx = 127, my = 124, owner = "allied",  health = 15 },
    [4] = { mx = 140, my = 140, owner = "hostile", health = 15 },  -- out of reach
  } }
end

local function info(owner_bots)
  return {
    player_number = 0, allies = 3, player_bots = owner_bots or 0,
    objects = {
      { type = 0, idnum = 1, x = W(126), y = W(126) },
      -- his shell, one square north of him, flying north (angle 0) at A
      { type = 1, owner = 1, x = W(126), y = W(125), angle = 0, life = 50 },
    },
  }
end

local function no_shot(inf)
  inf.objects[2] = nil
  return inf
end

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("BUILD_OFF_ALLY_FIRE_LINE default true", C.BUILD_OFF_ALLY_FIRE_LINE == true)
check("PRESETS.mast = false", C.PRESETS.mast.BUILD_OFF_ALLY_FIRE_LINE == false)
check("PRESETS.keel = false", C.PRESETS.keel.BUILD_OFF_ALLY_FIRE_LINE == false)

-- ── 2./3. lanes ──────────────────────────────────────────────────────────
print("2. active lane only; crossfire is not a lane")
do
  local st, w = { goal = { kind = "place_pill_strategic" } }, world()
  AFL.update(st, w, info(), 100)
  for y = 121, 125 do
    check(string.format("lane A (126,%d)", y), AFL.on_lane(st, 126, y) ~= nil, AFL.on_lane(st, 126, y))
  end
  for x = 127, 131 do
    check(string.format("crossfire (%d,126): cover allowed", x), AFL.on_lane(st, x, 126) == nil)
  end
  check("lane A label names pill #1", AFL.on_lane(st, 126, 123) == "p1>#1", AFL.on_lane(st, 126, 123))
  print("3. not lane squares")
  check("pill A square", AFL.on_lane(st, 126, 120) == nil)
  check("pill B square", AFL.on_lane(st, 132, 126) == nil)
  check("his tank square", AFL.on_lane(st, 126, 126) == nil)
  check("support square (129,128)", AFL.on_lane(st, 129, 128) == nil)
  check("support square (124,123)", AFL.on_lane(st, 124, 123) == nil)
  check("far pill #4 gives no lane", AFL.on_lane(st, 133, 133) == nil)
  local seen = false
  for _, s in ipairs(logs) do if s:find("ALLY_FIRE_LANE t=100 p1@%(126,126%):#1 ") then seen = true end end
  if HAS_PRINT2 then
    check("ALLY_FIRE_LANE log names pill #1 only", seen, logs[#logs])
  end
  -- he turns east to B: B's lane starts; A's holds until the window ends
  local inf = info()
  inf.objects[2] = { type = 1, owner = 1, x = W(127), y = W(126), angle = 64, life = 50 }
  AFL.update(st, w, inf, 110)
  check("after the turn: lane B (129,126)", AFL.on_lane(st, 129, 126) == "p1>#2", AFL.on_lane(st, 129, 126))
  AFL.update(st, w, inf, 101 + C.ORDER_HUMAN_SHOOTING_WINDOW_TICKS)
  check("after the turn + window: lane A ends", AFL.on_lane(st, 126, 123) == nil)
  check("  lane B holds", AFL.on_lane(st, 129, 126) ~= nil)
  AFL.update(st, w, info(), 100)
  -- an ally pill is not a target: nothing past our own pill #3 is laned
  check("ctx is the lane set", AFL.ctx(st) ~= nil)

  print("5. window")
  local win = C.ORDER_HUMAN_SHOOTING_WINDOW_TICKS
  AFL.update(st, w, no_shot(info()), 100 + win)
  check("still a lane at the window's end", AFL.on_lane(st, 126, 123) ~= nil)
  AFL.update(st, w, no_shot(info()), 101 + win)
  check("no lane after the window", AFL.on_lane(st, 126, 123) == nil)

  print("6. own place order exempt")
  AFL.update(st, w, info(), 400)
  st.goal = { kind = "pill_place" }
  check("pill_place: no lane", AFL.on_lane(st, 126, 123) == nil)
  st.goal = { kind = "place_pill_strategic" }
  check("place_pill_strategic: lane", AFL.on_lane(st, 126, 123) ~= nil)
end

print("4. bot ally: no lane")
do
  local st = {}
  AFL.update(st, world(), info(2), 100)
  check("bot ally shell gives no lane", AFL.on_lane(st, 126, 123) == nil)
  local saved = C.HUMAN_DECOY_TEST_HUMANS
  C.HUMAN_DECOY_TEST_HUMANS = 2
  AFL.update(st, world(), info(2), 101)
  check("test seam seat counts as human", AFL.on_lane(st, 126, 123) ~= nil)
  C.HUMAN_DECOY_TEST_HUMANS = saved
end

print("7. knob off")
do
  C.BUILD_OFF_ALLY_FIRE_LINE = false
  local st = {}
  AFL.update(st, world(), info(), 100)
  check("knob off: no state", st._afl == nil)
  check("knob off: no lane", AFL.on_lane(st, 126, 123) == nil)
  C.BUILD_OFF_ALLY_FIRE_LINE = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
