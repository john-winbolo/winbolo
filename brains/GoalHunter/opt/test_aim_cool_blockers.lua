-- =========================================================================
-- test_aim_cool_blockers.lua -- standalone unit tests (2026-12-05) for
-- C.PT2_AIM_COOL_BY_BLOCKERS (Andrew, 2026-12-05): standing blockers of the
-- take cut the aim block's anger cool-down wait (attack.lua M.aim_cool_points,
-- M.aim_cool_hold). points = 5 per wall + 15 per live friendly / allied pill
-- on the take's blocker squares; frac = min(1, points / 15); the hold goes on
-- while anger > 0.65 + (start - 0.65) * frac.
-- Case: 20261205_025622_1_helm_vs_mast_bcb bot1 (665-tick hold behind a
-- built blocker pill on a 3-hp pill).
-- No engine: a hand-made grass map.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_aim_cool_blockers.lua
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.print2 = function(s) LOG[#LOG + 1] = s end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.OBJECT_NEUTRAL = _G.OBJECT_NEUTRAL or 4

local C = require("constants")
local U = require("util")
local A = require("attack")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function near(a, b) return math.abs(a - b) < 1e-9 end

-- ── Map and stubs ────────────────────────────────────────────────────────
local WALLS = {}
U.ttype = function(mx, my)
  local t = WALLS[my * 256 + mx]
  return t or C.T_GRASS
end
U.ttype_peek = U.ttype

-- The take's blocker squares: three potential (build) squares and one
-- existing wall on the line.
local SQ = { { mx = 50, my = 40 }, { mx = 51, my = 40 }, { mx = 52, my = 40 } }
local function new_goal()
  return { kind = "attack_pill", substate = "aim",
    _shield_scan = { best = { best_aim_idx = 1, aims = { {
      blockers = { { mx = 53, my = 40, kind = "wall_full" } },
      potential_blockers = { SQ[1], SQ[2], SQ[3] },
    } } } },
    _wall_build_list = { SQ[1], SQ[2] },   -- copy of potentials: no double count
  }
end
local function reset() WALLS = {}; LOG = {} end
local function wall(mx, my, half) WALLS[my * 256 + mx] = half and C.T_HALFBUILD or C.T_BUILDING end
local function pill_world(mx, my, owner, hp)
  local w = { pill_at = {} }
  if mx then
    w.pill_at[my * 256 + mx] = { { id = 7, pill = { mx = mx, my = my, owner = owner, health = hp } } }
  end
  return w
end

check("knob default on", C.PT2_AIM_COOL_BY_BLOCKERS == true, C.PT2_AIM_COOL_BY_BLOCKERS)
check("points 5 / 15 / 15",
  C.AIM_COOL_WALL_POINTS == 5 and C.AIM_COOL_PILL_POINTS == 15 and C.AIM_COOL_FULL_POINTS == 15)

-- ── 1. points ────────────────────────────────────────────────────────────
print("1. aim_cool_points")
do
  reset()
  local g = new_goal()
  local w, p, pts = A.aim_cool_points(g, pill_world())
  check("nothing standing = 0", w == 0 and p == 0 and pts == 0, pts)
  wall(50, 40); wall(51, 40, true)
  w, p, pts = A.aim_cool_points(g, pill_world())
  check("building + half building = 2 walls, 10 (no double count with build list)", w == 2 and pts == 10, pts)
  wall(53, 40)
  w, p, pts = A.aim_cool_points(g, pill_world())
  check("existing line wall counts too", w == 3 and pts == 15, pts)
  reset()
  w, p, pts = A.aim_cool_points(g, pill_world(52, 40, "friendly", 3))
  check("live friendly pill = 15", p == 1 and pts == 15, pts)
  w, p, pts = A.aim_cool_points(g, pill_world(52, 40, "allied", 1))
  check("allied pill = 15", p == 1 and pts == 15, pts)
  w, p, pts = A.aim_cool_points(g, pill_world(52, 40, "friendly", 0))
  check("dead pill = 0", pts == 0, pts)
  w, p, pts = A.aim_cool_points(g, pill_world(52, 40, "hostile", 15))
  check("hostile pill = 0", pts == 0, pts)
  w, p, pts = A.aim_cool_points(g, pill_world(60, 60, "friendly", 15))
  check("pill off the take's squares = 0", pts == 0, pts)
  w, p, pts = A.aim_cool_points({ kind = "attack_pill" }, pill_world())
  check("no scan, no list = 0", pts == 0, pts)
end

-- ── 2. the gate ──────────────────────────────────────────────────────────
print("2. aim_cool_hold")
do
  -- 0 points: the old 0.65 gate.
  reset()
  local g, wd = new_goal(), pill_world()
  check("0 pts: anger 1.00 holds", A.aim_cool_hold(g, wd, 1.0, 100) == true)
  check("0 pts: anger 0.66 holds", A.aim_cool_hold(g, wd, 0.66, 101) == true)
  check("0 pts: start kept", g._aim_cool and g._aim_cool.start == 1.0)
  check("0 pts: anger 0.65 opens", A.aim_cool_hold(g, wd, 0.65, 102) == false)

  -- 1 wall (5 points): one third of the wait cut. start 1.0, need 0.7667.
  reset(); wall(50, 40)
  g = new_goal()
  check("1 wall: anger 1.00 holds", A.aim_cool_hold(g, wd, 1.0, 200) == true)
  check("1 wall: anger 0.77 holds", A.aim_cool_hold(g, wd, 0.77, 201) == true)
  check("1 wall: anger 0.766 opens (need 0.65 + 0.35 / 3 = 0.7667: 1/3 of the wait cut)",
    A.aim_cool_hold(g, wd, 0.766, 202) == false)
  if HAS_PRINT2 then
    check("1 wall: AIM_COOL line", LOG[1] and LOG[1]:find(
      "AIM_COOL t=200 walls=1 pills=0 points=5 frac=0.33 need<=0.77 anger=1.00 start=1.00", 1, true) ~= nil, LOG[1])
    check("1 wall: edge-triggered (one line)", #LOG == 1, #LOG)
  end

  -- 1 pill (15 points): no wait at all.
  reset()
  g, wd = new_goal(), pill_world(52, 40, "friendly", 15)
  check("1 pill: anger 1.00 does not hold", A.aim_cool_hold(g, wd, 1.0, 300) == false)

  -- 3 walls (15 points): no wait at all.
  reset(); wall(50, 40); wall(51, 40); wall(52, 40)
  g, wd = new_goal(), pill_world()
  check("3 walls: anger 1.00 does not hold", A.aim_cool_hold(g, wd, 1.0, 400) == false)

  -- Blocker lost: the wait returns.
  reset(); wall(50, 40); wall(51, 40)
  g, wd = new_goal(), pill_world()
  check("2 walls: anger 1.00 holds", A.aim_cool_hold(g, wd, 1.0, 500) == true)
  check("2 walls: anger 0.89 holds (need 0.65 + 0.35 * 2/3 = 0.8833)", A.aim_cool_hold(g, wd, 0.89, 501) == true)
  do
    local g2 = new_goal()
    A.aim_cool_hold(g2, wd, 1.0, 490)
    check("2 walls: anger 0.88 opens (2/3 of the wait cut)", A.aim_cool_hold(g2, wd, 0.88, 491) == false)
  end
  WALLS = {}
  check("walls lost: anger 0.80 holds (need back to 0.65)", A.aim_cool_hold(g, wd, 0.80, 502) == true)
  check("walls lost: anger 0.70 holds", A.aim_cool_hold(g, wd, 0.70, 503) == true)
  if HAS_PRINT2 then
    check("walls lost: new AIM_COOL line points=0",
      LOG[#LOG]:find("points=0 frac=0.00 need<=0.65", 1, true) ~= nil, LOG[#LOG])
  end

  reset()
  g, wd = new_goal(), pill_world(52, 40, "friendly", 3)
  check("pill alive: no hold", A.aim_cool_hold(g, wd, 1.0, 600) == false)
  g._aim_cool.tick = nil   -- the aim block ends the hold this way
  wd.pill_at[40 * 256 + 52][1].pill.health = 0
  check("pill killed: holds again", A.aim_cool_hold(g, wd, 0.99, 601) == true)

  -- A hold not seen for over 2 ticks starts again with a new start anger.
  reset(); wall(50, 40)
  g, wd = new_goal(), pill_world()
  A.aim_cool_hold(g, wd, 1.0, 700)
  A.aim_cool_hold(g, wd, 0.90, 710)
  check("stale hold restarts start anger", g._aim_cool.start == 0.90, g._aim_cool.start)
  local t1 = g._aim_cool
  A.aim_cool_hold(g, wd, 0.89, 711)
  g._aim_cool.tick = nil
  A.aim_cool_hold(g, wd, 0.88, 712)
  check("one table per goal (reused, no per-tick table)", g._aim_cool == t1)
  check("ended hold restarts start anger", g._aim_cool.start == 0.88, g._aim_cool.start)
end

-- ── 3. knob off and presets ──────────────────────────────────────────────
print("3. knob off / presets / wiring")
do
  check("PRESETS.mast false", C.PRESETS.mast.PT2_AIM_COOL_BY_BLOCKERS == false)
  check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.PT2_AIM_COOL_BY_BLOCKERS == false)
  local f = io.open((SRC and (SRC .. "/") or "") .. "attack.lua", "rb")
  local s = f:read("*a"); f:close()
  check("old condition kept as the knob-off gate", s:find(
    'local _cool_hold = anger > 0.65 and not goal._charge_now and not (goal._pt2 and goal._pt2.finish)', 1, true) ~= nil)
  check("blocker cut only behind the knob", s:find(
    'if _cool_hold and C.PT2_AIM_COOL_BY_BLOCKERS then\n        _cool_hold = M.aim_cool_hold(goal, world, anger, now)', 1, true) ~= nil
    or s:find(
    'if _cool_hold and C.PT2_AIM_COOL_BY_BLOCKERS then\r\n        _cool_hold = M.aim_cool_hold(goal, world, anger, now)', 1, true) ~= nil)
  -- Knob off: the gate is exactly anger > 0.65 (replica of the aim block).
  C.PT2_AIM_COOL_BY_BLOCKERS = false
  reset(); wall(50, 40); wall(51, 40); wall(52, 40)
  local g, wd = new_goal(), pill_world(52, 40, "friendly", 15)
  local function gate(anger, now)
    local h = anger > 0.65 and not g._charge_now and not (g._pt2 and g._pt2.finish)
    if h and C.PT2_AIM_COOL_BY_BLOCKERS then h = A.aim_cool_hold(g, wd, anger, now) end
    if not h and g._aim_cool then g._aim_cool.tick = nil end
    return h
  end
  check("knob off: 15+ points still hold at 1.00", gate(1.0, 800) == true)
  check("knob off: hold at 0.66", gate(0.66, 801) == true)
  check("knob off: open at 0.65", gate(0.65, 802) == false)
  check("knob off: no AIM_COOL line, no goal state", #LOG == 0 and g._aim_cool == nil, #LOG)
  C.PT2_AIM_COOL_BY_BLOCKERS = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
