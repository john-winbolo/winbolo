-- =========================================================================
-- test_builder_firefight_spot.lua — standalone unit tests (2026-12-11) for
-- C.BUILDER_FIREFIGHT_SPOT (constants.lua; Andrew, hvm1211 g06 bot2 t14992):
-- the emergency drop beside our tank (goal._place_forced) under enemy tank
-- fire. When the send check refuses the one guard spot, builder.firefight_spot
-- tries the other squares round the tank, behind +-30 degrees from the enemy
-- first, and sends the first one the send checks pass.
-- No engine: terrain, the walk sim and the certain-death answer are stubs
-- (the same stubs as test_builder_certain_death.lua).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_builder_firefight_spot.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
-- init.lua's two-argument math.atan (LuaJIT's takes one).
do
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

-- brain.h values.
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

-- Terrain: grass everywhere, plus what a test sets.
local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end

-- Walk sim: 16 world units a tick from the tank square's centre, along x
-- then y, written as the flat (x1, y1, x2, y2, ...) list the C sim gives.
_G.cpf_lgm_walk_path = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local x, y = sx * 256 + 128, sy * 256 + 128
  local tx, ty = dx * 256 + 128, dy * 256 + 128
  local n = 0
  while (x ~= tx or y ~= ty) and n < maxt do
    if x ~= tx then x = x + (tx > x and 16 or -16)
    else y = y + (ty > y and 16 or -16) end
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

local C      = require("constants")
local U      = require("util")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local DM     = require("demine")

-- No blitz window, no blitz shot lines, no spike vote, no pill on a square.
local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
require("pill_cover").pill_on_square = function() return nil end
require("cpathfinder").influence_at = function() return 1 end
-- The pool picks nothing: the decide() sites under test are below its rung.
BP.rung = function() return nil end

-- Fire clock and danger sample, set per test.
local FIRE_AGE, SAFE = nil, true
danger.tank_fire_age = function() return FIRE_AGE, FIRE_AGE and "hit" or nil end
danger.lgm_path_safe_enhanced = function() return SAFE end

-- The certain-death answer for the decide() tests: DEATH(mx, my) true means
-- a shell will kill the builder on that errand. The real model is tested in
-- section 2 through REAL.
local REAL = danger.lgm_certain_death
local DEATH = function() return false end
danger.lgm_certain_death = function(world, info, mx, my)
  if DEATH(mx, my) then
    return { t = 7, sx = 0, sy = 0, lx = 0, ly = 0, src = "p3", how = "tank",
             solid = false, walk_n = 3 }
  end
  return nil
end

local function has_logs()
  local f = io.open("danger.lua", "r")
  if not f then return false end
  local src = f:read("*a"); f:close()
  return src:find('"BUILDER_CERTAIN_DEATH t=', 1, true) ~= nil
end
local HAS_LOGS = has_logs()
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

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

-- Tank at (100,100), enemy tank 6 squares south at (100,106): "behind" is
-- north. The guard spot toward the enemy is (100,102).
local TX, TY, EX, EY = 100, 100, 100, 106
local function mk(forced)
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = 8, carried_pills = 1, speed = 0,
                 direction = 0, mines = 0, shells = 40, armour = 25,
                 player_number = 2, objects = {} }
  local state = { tick = 1000,
                  goal = { kind = "place_pill_strategic", mx = 100, my = 102,
                           _place_forced = forced },
                  builder = { mode = "place_pill", need_trees = 0,
                              pill_target = { mx = 100, my = 102 } },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, pill_threats = {},
                           enemy_tanks = { { mx = EX, my = EY, dist = 6 } } } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  FIRE_AGE, SAFE = nil, true
  DEATH = function() return false end
end
local function always() return true end
local function cmdstr(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) or "nil" end
-- Bearing of (mx,my) from the tank, degrees off north (behind), 0..180.
local function off_north(mx, my)
  local a = U.aim_at_f(TX, TY, mx, my) % 256
  if a >= 128 then a = a - 256 end
  return math.abs(a) * 360 / 256
end

-- ── 1. knob values ───────────────────────────────────────────────────────
print("1. knobs")
check("BUILDER_FIREFIGHT_SPOT default on", C.BUILDER_FIREFIGHT_SPOT == true)
check("BUILDER_FIREFIGHT_SPOT_ANGLE_DEG = 30", C.BUILDER_FIREFIGHT_SPOT_ANGLE_DEG == 30)
check("  PRESETS.mast off", C.PRESETS.mast.BUILDER_FIREFIGHT_SPOT == false)
check("  PRESETS.keel off", C.PRESETS.keel.BUILDER_FIREFIGHT_SPOT == false)

-- ── 2. candidate order ───────────────────────────────────────────────────
print("2. order")
do
  local L = B.firefight_spot_order(TX, TY, EX, EY)
  local a, b = L[1], L[2]
  check("first two: behind +-30 deg, within 5 (whole squares; one each side)",
        math.abs(a.deg - 30) < 5 and math.abs(b.deg - 30) < 5
        and (a.mx - TX) * (b.mx - TX) < 0,
        string.format("(%d,%d) %.1f / (%d,%d) %.1f", a.mx, a.my, a.deg, b.mx, b.my, b.deg))
  check("  both north of the tank (away from the enemy)", a.my < TY and b.my < TY)
  check("  the nearer of equal angles first", a.dist <= L[3].dist or math.abs(L[3].key - a.key) > 1e-6)
  local mono = true
  for i = 2, #L do if L[i].key + 1e-6 < L[i - 1].key then mono = false end end
  check("  keys never fall (outwards in angle)", mono)
  local last = L[#L]
  check("  last: toward the enemy (> 150 deg off behind)", last.deg > 150, last.deg)
  local inring = true
  for _, c in ipairs(L) do
    if c.dist < C.DEFENSIVE_BUILD_MIN_DIST or c.dist > C.DEFENSIVE_BUILD_MAX_DIST then inring = false end
  end
  check("  every square in DEFENSIVE_BUILD_MIN_DIST..MAX_DIST", inring)
  -- An enemy east: behind is west; the first spot is west of the tank.
  local E = B.firefight_spot_order(TX, TY, TX + 6, TY)
  check("enemy east: first spot west of the tank", E[1].mx < TX, E[1].mx)
end

-- ── 3. decide(): the t14992 case ─────────────────────────────────────────
-- Every square on the enemy's side (my >= 100) is certain death; the north
-- squares are not.
print("3. decide")
local function enemy_side(mx, my) return my >= TY end
do
  reset()
  local st, w, inf = mk(true)
  DEATH = enemy_side
  local cmd = B.decide(st, w, inf, st.tick)
  check("forced drop refused at (100,102) -> sends another spot",
        cmd and cmd.action == BUILDMODE_PBOX and cmd.y < TY, cmdstr(cmd))
  check("  about 30 deg off behind", cmd and math.abs(off_north(cmd.x, cmd.y) - 30) < 8,
        cmd and off_north(cmd.x, cmd.y))
  check("  pill_target and goal follow the spot",
        cmd and st.builder.pill_target.mx == cmd.x and st.builder.pill_target.my == cmd.y
        and st.goal.mx == cmd.x and st.goal.my == cmd.y)
  check("  no bail left", st._builder_no_dispatch == nil)
  check("  one BUILDER_FIREFIGHT_SPOT line, send",
        log_has("^BUILDER_FIREFIGHT_SPOT t=1000 refused=%(100,102%) enemy=%(100,106%) tried=%d+ %-> send") ~= nil,
        LOG[#LOG])
  if HAS_LOGS then
    local n = 0
    for i = 1, #LOG do if LOG[i]:find("^BUILDER_CERTAIN_DEATH") then n = n + 1 end end
    check("  one BUILDER_CERTAIN_DEATH line (the first spot; the search is quiet)", n == 1, n)
  end

  -- Knob off: the old wait.
  reset()
  st, w, inf = mk(true)
  DEATH = enemy_side
  C.BUILDER_FIREFIGHT_SPOT = false
  cmd = B.decide(st, w, inf, st.tick)
  C.BUILDER_FIREFIGHT_SPOT = true
  check("knob off: no send (the old bug)", cmd == nil, cmdstr(cmd))
  check("  bail shell_will_hit", st._builder_no_dispatch and st._builder_no_dispatch.why == "shell_will_hit")

  -- Not a forced drop (a plain strategic place): no retry.
  reset()
  st, w, inf = mk(nil)
  DEATH = enemy_side
  cmd = B.decide(st, w, inf, st.tick)
  check("plain place (not forced): no retry", cmd == nil, cmdstr(cmd))

  -- No enemy tank in view: no retry.
  reset()
  st, w, inf = mk(true)
  st.perc.enemy_tanks = {}
  DEATH = enemy_side
  cmd = B.decide(st, w, inf, st.tick)
  check("no enemy tank in view: no retry", cmd == nil, cmdstr(cmd))

  -- Every square certain death: no send, the bail stays.
  reset()
  st, w, inf = mk(true)
  DEATH = always
  cmd = B.decide(st, w, inf, st.tick)
  check("every square refused: no send", cmd == nil, cmdstr(cmd))
  check("  bail shell_will_hit kept",
        st._builder_no_dispatch and st._builder_no_dispatch.why == "shell_will_hit")
  check("  log -> none", log_has("^BUILDER_FIREFIGHT_SPOT .*%-> none") ~= nil, LOG[#LOG])

  -- The spot itself not refused: sent as before, no search.
  reset()
  st, w, inf = mk(true)
  cmd = B.decide(st, w, inf, st.tick)
  check("first spot fine: sent there", cmd and cmd.x == 100 and cmd.y == 102, cmdstr(cmd))
  check("  no search", log_has("^BUILDER_FIREFIGHT_SPOT") == nil)

  -- A forest or wall square is not a candidate: block the two 30-degree squares.
  reset()
  st, w, inf = mk(true)
  DEATH = enemy_side
  local L = B.firefight_spot_order(TX, TY, EX, EY)
  TER[L[1].my * 256 + L[1].mx] = C.T_FOREST
  TER[L[2].my * 256 + L[2].mx] = C.T_FOREST
  cmd = B.decide(st, w, inf, st.tick)
  check("30-deg squares forest: the next candidate",
        cmd and not (cmd.x == L[1].mx and cmd.y == L[1].my)
        and not (cmd.x == L[2].mx and cmd.y == L[2].my) and cmd.y < TY, cmdstr(cmd))
end

-- ── 4. the plug-in test (a future next-shot predictor) ──────────────────
print("4. extra test")
do
  reset()
  local st, w, inf = mk(true)
  local L = B.firefight_spot_order(TX, TY, EX, EY)
  local function refuse_none() return false end
  local x1, y1 = B.firefight_spot(st, w, inf, 1000, refuse_none, EX, EY, nil, nil)
  check("no refusal: the first candidate", x1 == L[1].mx and y1 == L[1].my,
        string.format("%s,%s", tostring(x1), tostring(y1)))
  local x2, y2 = B.firefight_spot(st, w, inf, 1000, refuse_none, EX, EY, nil, nil,
    function(mx, my) if mx == L[1].mx and my == L[1].my then return "next_shot" end end)
  check("extra rejects the first: the second", x2 == L[2].mx and y2 == L[2].my,
        string.format("%s,%s", tostring(x2), tostring(y2)))
  local x3, _, _, n = B.firefight_spot(st, w, inf, 1000, function() return true end, EX, EY)
  check("all refused: nil, every candidate asked", x3 == nil and n and n > 20, n)
  -- A refused square's steer (danger.pill_send_check side effect) is undone;
  -- the sent square's stays.
  st._send_steer = nil
  local k = 0
  local x4, y4 = B.firefight_spot(st, w, inf, 1000, function(site, mx, my)
    k = k + 1
    st._send_steer = { mx = mx, my = my }
    return k < 3
  end, EX, EY)
  check("refused squares leave no steer; the sent one keeps its own",
        st._send_steer and st._send_steer.mx == x4 and st._send_steer.my == y4
        and x4 == L[3].mx and y4 == L[3].my,
        st._send_steer and string.format("%d,%d", st._send_steer.mx, st._send_steer.my))
  B.firefight_spot(st, w, inf, 1000, function(site, mx, my)
    st._send_steer = { mx = mx, my = my }; return true end, EX, EY)
  check("all refused: the steer from before the search stays",
        st._send_steer and st._send_steer.mx == x4 and st._send_steer.my == y4)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
