-- =========================================================================
-- test_inf_ghost_stamp.lua -- standalone unit tests (2026-12-12) for
-- C.INF_GHOST_STAMP (bug fix, Andrew; debug session
-- 20261212_113145_1_g13_oil_helmloss): a pill our team picks up stops
-- stamping influence at once, so the front line falls back into the hole
-- and the place scan puts the pill down at or near the tile it left.
--   1. knob and presets
--   2. ghost_update: a ghost starts when our pill goes into our tank
--   3. an ally carrying an ally pill also starts a ghost
--   4. the enemy takes our pill: no ghost; a live ghost ends
--   5. the ghost ends when the pill is placed, or when it fades
--   6. ghost_stamp: linear strength, radius, signature
--   7. knob off: no ghost, state cleared
-- No engine: the stamp function is a recorder.
--
-- Run from this directory:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_inf_ghost_stamp.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C  = require("constants")
local RV = require("reposition_vote")
getmetatable(require("print2")).__call = function() end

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

local function pill(mx, my, owner, in_tank, health)
  return { mx = mx, my = my, owner = owner or "friendly", in_tank = in_tank or false,
           health = health or 15 }
end
local FADE = C.INF_GHOST_FADE_TICKS

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("INF_GHOST_STAMP default true", C.INF_GHOST_STAMP == true, C.INF_GHOST_STAMP)
check("INF_GHOST_FADE_TICKS = 1500", C.INF_GHOST_FADE_TICKS == 1500, C.INF_GHOST_FADE_TICKS)
check("PRESETS.mast = false", C.PRESETS.mast.INF_GHOST_STAMP == false, C.PRESETS.mast.INF_GHOST_STAMP)
check("PRESETS.keel = false", C.PRESETS.keel.INF_GHOST_STAMP == false, C.PRESETS.keel.INF_GHOST_STAMP)

-- ── 2. own pickup ────────────────────────────────────────────────────────
print("2. our pill into our tank starts a ghost")
do
  local st = {}
  local w = { pills = { [3] = pill(128, 138, "friendly", false, 0), [5] = pill(140, 138) } }
  check("pills on the map: no ghost", RV.ghost_update(st, w, 100) == false, st._inf_ghosts)
  w.pills[3] = pill(128, 138, "friendly", true)   -- dead own pill picked up
  check("pickup: live", RV.ghost_update(st, w, 101) == true)
  local g = st._inf_ghosts and st._inf_ghosts[3]
  check("  ghost at the tile it left (128,138)", g and g.mx == 128 and g.my == 138,
        g and (g.mx .. "," .. g.my))
  check("  ghost start tick", g and g.t0 == 101, g and g.t0)
  check("  no ghost for the pill still on the map", st._inf_ghosts[5] == nil)
  RV.ghost_update(st, w, 300)
  check("  same ghost a later think (t0 kept)", st._inf_ghosts[3].t0 == 101, st._inf_ghosts[3].t0)
end

-- ── 3. ally carrier ──────────────────────────────────────────────────────
print("3. an ally carries an ally pill")
do
  local st = {}
  local w = { pills = { [7] = pill(110, 120) } }
  RV.ghost_update(st, w, 10)
  w.pills[7] = pill(110, 120, "allied", true)
  RV.ghost_update(st, w, 11)
  check("ally pickup: ghost", st._inf_ghosts and st._inf_ghosts[7] ~= nil)
end

-- ── 4. enemy takes it ────────────────────────────────────────────────────
print("4. the enemy takes our pill")
do
  local st = {}
  local w = { pills = { [2] = pill(120, 130) } }
  RV.ghost_update(st, w, 10)
  w.pills[2] = pill(120, 130, "hostile", true)
  check("enemy pickup: no ghost", RV.ghost_update(st, w, 11) == false, st._inf_ghosts)
  -- Enemy pill on the map, then picked up by its owner: never a ghost.
  st = {}
  w = { pills = { [4] = pill(118, 118, "hostile") } }
  RV.ghost_update(st, w, 10)
  w.pills[4] = pill(118, 118, "hostile", true)
  RV.ghost_update(st, w, 11)
  check("enemy pill picked up by the enemy: no ghost", st._inf_ghosts == nil, st._inf_ghosts)
  -- A live ghost ends when the carrier shows as the enemy.
  st = {}
  w = { pills = { [2] = pill(120, 130) } }
  RV.ghost_update(st, w, 10)
  w.pills[2] = pill(120, 130, "friendly", true)
  RV.ghost_update(st, w, 11)
  w.pills[2] = pill(120, 130, "hostile", true)
  check("ghost ends on enemy carrier: true on the end think", RV.ghost_update(st, w, 12) == true)
  check("  ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
  check("  next think: false", RV.ghost_update(st, w, 13) == false)
end

-- ── 5. placed / faded ────────────────────────────────────────────────────
print("5. the ghost ends when placed or faded")
do
  local st = {}
  local w = { pills = { [3] = pill(128, 138) } }
  RV.ghost_update(st, w, 100)
  w.pills[3] = pill(128, 138, "friendly", true)
  RV.ghost_update(st, w, 101)
  w.pills[3] = pill(129, 126)                     -- placed forward
  check("placed: true on the end think", RV.ghost_update(st, w, 400) == true)
  check("  ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
  check("  new tile remembered", st._inf_gh_prev[3] == 126 * 256 + 129, st._inf_gh_prev[3])

  st = {}
  w = { pills = { [3] = pill(128, 138) } }
  RV.ghost_update(st, w, 100)
  w.pills[3] = pill(128, 138, "friendly", true)
  RV.ghost_update(st, w, 101)
  check("live one tick before the fade", RV.ghost_update(st, w, 100 + FADE) == true
        and st._inf_ghosts ~= nil)
  check("faded: true on the end think", RV.ghost_update(st, w, 101 + FADE) == true)
  check("  ghost gone", st._inf_ghosts == nil, st._inf_ghosts)
  check("  no new ghost while still carried", RV.ghost_update(st, w, 102 + FADE) == false)
end

-- ── 6. ghost_stamp ───────────────────────────────────────────────────────
print("6. ghost_stamp")
do
  local calls = {}
  local function rec(mx, my, r, s) calls[#calls + 1] = { mx, my, r, s } end
  local st = { _inf_ghosts = { [3] = { mx = 128, my = 138, t0 = 1000 } } }
  local sig0 = RV.ghost_stamp(st, 1000, rec)
  check("full strength at start", calls[1] and calls[1][4] == C.PILL_INFLUENCE_STRENGTH, calls[1] and calls[1][4])
  check("  radius PILL_INFLUENCE_RADIUS", calls[1] and calls[1][3] == C.PILL_INFLUENCE_RADIUS, calls[1] and calls[1][3])
  check("  at the old tile", calls[1] and calls[1][1] == 128 and calls[1][2] == 138)
  calls = {}
  local sig1 = RV.ghost_stamp(st, 1000 + FADE / 2, rec)
  check("half strength at half the fade", calls[1] and calls[1][4] == math.floor(C.PILL_INFLUENCE_STRENGTH / 2 + 0.5),
        calls[1] and calls[1][4])
  check("  signature does not change with age", sig0 == sig1 and sig0 ~= 0, sig1)
  calls = {}
  RV.ghost_stamp(st, 1000 + FADE, rec)
  check("zero strength at the end: no stamp", #calls == 0, #calls)
  calls = {}
  RV.ghost_stamp(st, 1000, nil)
  check("nil stamp: no call", #calls == 0, #calls)
  check("no ghosts: signature 0", RV.ghost_stamp({}, 1000, rec) == 0)
end

-- ── 7. knob off ──────────────────────────────────────────────────────────
print("7. knob off")
do
  C.INF_GHOST_STAMP = false
  local st = { _inf_ghosts = { [3] = { mx = 1, my = 1, t0 = 0 } }, _inf_gh_prev = { [3] = 5 } }
  local w = { pills = { [3] = pill(128, 138, "friendly", true) } }
  check("knob off: false", RV.ghost_update(st, w, 10) == false)
  check("  state cleared", st._inf_ghosts == nil and st._inf_gh_prev == nil)
  C.INF_GHOST_STAMP = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
