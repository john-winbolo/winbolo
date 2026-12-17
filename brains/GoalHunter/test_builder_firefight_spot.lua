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
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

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
-- C.FIREFIGHT_SEND_CHECKS (2026-12-16) adds the keep-out and the trip race
-- to every drop square. Sections 1-5 test the drop as it was (knob off);
-- section 6 tests the knob on.
local FSC_DEFAULT = C.FIREFIGHT_SEND_CHECKS
C.FIREFIGHT_SEND_CHECKS = false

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
check("BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK = 12", C.BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK == 12)
check("BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK = 4", C.BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK == 4)
check("BUILDER_FIREFIGHT_SPOT_BAND_DEG = 15", C.BUILDER_FIREFIGHT_SPOT_BAND_DEG == 15)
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
  local mono, near = true, true
  for i = 2, #L do
    if L[i].band < L[i - 1].band then mono = false end
    if L[i].band == L[i - 1].band and L[i].dist < L[i - 1].dist then near = false end
  end
  check("  bands never fall (15-deg steps of |angle - 30|)", mono)
  check("  inside a band: nearer first", near)
  check("  band 0 = 15..45 deg off behind", L[1].band == 0 and L[1].key < 15)
  -- 2 away at ~27 deg beats 5 away at ~31 deg (the pure angle order had
  -- them the other way round).
  -- Find an enemy bearing that puts a 2-away square near 27 deg and a
  -- 5-away square near 31 deg off behind.
  local i27, i31, geo
  for ex = TX - 9, TX + 9 do
    for ey = TY + 5, TY + 9 do
      if not i27 then
        local G = B.firefight_spot_order(TX, TY, ex, ey)
        local a2, a5
        for i, c in ipairs(G) do
          if c.dist == 2 and c.deg > 26 and c.deg < 28.5 and not a2 then a2 = i end
          if c.dist == 5 and c.deg > 30.2 and c.deg < 32 and not a5 then a5 = i end
        end
        if a2 and a5 then i27, i31, geo = a2, a5, string.format("enemy (%d,%d)", ex, ey) end
      end
    end
  end
  check("  2 away at 27 deg before 5 away at 31 deg", i27 and i31 and i27 < i31,
        string.format("%s / %s %s", tostring(i27), tostring(i31), tostring(geo)))
  local ob = C.BUILDER_FIREFIGHT_SPOT_BAND_DEG
  C.BUILDER_FIREFIGHT_SPOT_BAND_DEG = 0
  local L0 = B.firefight_spot_order(TX, TY, EX, EY)
  C.BUILDER_FIREFIGHT_SPOT_BAND_DEG = ob
  local keys_ok = true
  for i = 2, #L0 do if L0[i].key + 1e-6 < L0[i - 1].key then keys_ok = false end end
  check("  band knob 0: pure angle order", keys_ok)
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
  check("forced drop, guard spot (100,102) refused -> sends a firefight square",
        cmd and cmd.action == BUILDMODE_PBOX and cmd.y < TY, cmdstr(cmd))
  check("  about 30 deg off behind", cmd and math.abs(off_north(cmd.x, cmd.y) - 30) < 8,
        cmd and off_north(cmd.x, cmd.y))
  check("  pill_target and goal follow the spot",
        cmd and st.builder.pill_target.mx == cmd.x and st.builder.pill_target.my == cmd.y
        and st.goal.mx == cmd.x and st.goal.my == cmd.y)
  check("  no bail left", st._builder_no_dispatch == nil)
  if HAS_PRINT2 then
    check("  one BUILDER_FIREFIGHT_SPOT line, send",
          log_has("^BUILDER_FIREFIGHT_SPOT t=1000 guard=%(100,102%) enemy=%(100,106%) tried=%d+ %-> send") ~= nil,
          LOG[#LOG])
  end
  if HAS_LOGS then
    local n = 0
    for i = 1, #LOG do if LOG[i]:find("^BUILDER_CERTAIN_DEATH") then n = n + 1 end end
    check("  no BUILDER_CERTAIN_DEATH line (the search comes first and is quiet)", n == 0, n)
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
  check("  bail shell_will_hit (the guard spot fallback)",
        st._builder_no_dispatch and st._builder_no_dispatch.why == "shell_will_hit")
  if HAS_PRINT2 then
    check("  log -> guard spot, 12 looked at",
          log_has("^BUILDER_FIREFIGHT_SPOT .*%-> guard spot .*looked=12 from=1 ") ~= nil, LOG[#LOG])
  end
  check("  the shuffled cursor goes on at 9 (4 top + 8 walked)",
        st._ff_cur and st._ff_cur.i == 9, st._ff_cur and st._ff_cur.i)
  -- The same guard spot, enemy and result next tick: no second line.
  st._builder_no_dispatch = nil
  st.tick = st.tick + 1
  B.decide(st, w, inf, st.tick)
  local nff = 0
  for i = 1, #LOG do if LOG[i]:find("^BUILDER_FIREFIGHT_SPOT") then nff = nff + 1 end end
  if HAS_PRINT2 then
    check("  same decision next tick: still one BUILDER_FIREFIGHT_SPOT line", nff == 1, nff)
  end
  -- The enemy moves: a new line.
  st.perc.enemy_tanks = { { mx = EX + 1, my = EY, dist = 6 } }
  st._builder_no_dispatch = nil
  st.tick = st.tick + 1
  B.decide(st, w, inf, st.tick)
  nff = 0
  for i = 1, #LOG do if LOG[i]:find("^BUILDER_FIREFIGHT_SPOT") then nff = nff + 1 end end
  if HAS_PRINT2 then
    check("  enemy moved: a second line", nff == 2, nff)
  end
  -- The block does not run for a while (gap past PLACE_GATE_STALE_TICKS),
  -- then the same case comes back: the key was cleared, a third line.
  st._builder_no_dispatch = nil
  st.tick = st.tick + (C.PLACE_GATE_STALE_TICKS or 2) + 1
  B.decide(st, w, inf, st.tick)
  nff = 0
  for i = 1, #LOG do if LOG[i]:find("^BUILDER_FIREFIGHT_SPOT") then nff = nff + 1 end end
  if HAS_PRINT2 then
    check("  same case after a gap: a third line", nff == 3, nff)
  end

  -- This tick's 12 squares refused, the guard spot fine: the guard spot.
  reset()
  st, w, inf = mk(true)
  DEATH = function(mx, my) return not (mx == 100 and my == 102) end
  cmd = B.decide(st, w, inf, st.tick)
  check("only the guard spot clear: the guard spot",
        cmd and cmd.x == 100 and cmd.y == 102, cmdstr(cmd))

  -- First choice: nothing refused, the firefight square still beats the
  -- guard spot toward the enemy.
  reset()
  st, w, inf = mk(true)
  local L1 = B.firefight_spot_order(TX, TY, EX, EY)
  cmd = B.decide(st, w, inf, st.tick)
  check("first choice: the 30-deg square, not the guard spot",
        cmd and cmd.x == L1[1].mx and cmd.y == L1[1].my, cmdstr(cmd))
  if HAS_PRINT2 then
    check("  log -> send", log_has("^BUILDER_FIREFIGHT_SPOT .*%-> send") ~= nil, LOG[#LOG])
  end
  check("  cursor reset after a send", st._ff_cur == nil)

  -- Knob off, nothing refused: the guard spot, no search.
  reset()
  st, w, inf = mk(true)
  C.BUILDER_FIREFIGHT_SPOT = false
  cmd = B.decide(st, w, inf, st.tick)
  C.BUILDER_FIREFIGHT_SPOT = true
  check("knob off: guard spot", cmd and cmd.x == 100 and cmd.y == 102, cmdstr(cmd))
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
  check("all refused: nil, 12 asked (the cap)", x3 == nil and n == 12, n)
  st._ff_cur = nil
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

-- 5. the per-tick cap, the top squares, the shuffled sweep
print("5. cap, top 4, shuffled sweep")
do
  reset()
  local st, w, inf = mk(true)
  st.replan_draw = 37
  local L = B.firefight_spot_order(TX, TY, EX, EY)
  local N = #L
  local idx = {}
  for i, c in ipairs(L) do idx[c.my * 256 + c.mx] = i end
  local ticks = {}
  local function no_all(site, mx, my)
    local t = ticks[#ticks]; t[#t + 1] = idx[my * 256 + mx]; return true
  end
  local function tick(t, ex, ey)
    ticks[#ticks + 1] = {}
    local _, _, _, n, r = B.firefight_spot(st, w, inf, t, no_all, ex or EX, ey or EY)
    return n, r
  end
  local n1, r1 = tick(1000)
  check("tick 1: 12 looked at", n1 == 12 and r1.checked == 12, n1)
  local nsweep = math.ceil((N - 4) / 8)
  for t = 2, nsweep do tick(999 + t) end
  local top_ok = true
  for _, t in ipairs(ticks) do
    for j = 1, 4 do if t[j] ~= j then top_ok = false end end
  end
  check("top 4 looked at every tick, first", top_ok)
  local seen, dup, cnt = {}, false, 0
  for _, t in ipairs(ticks) do
    for j = 5, #t do
      if seen[t[j]] then dup = true end
      seen[t[j]] = true; cnt = cnt + 1
    end
  end
  local all = true
  for j = 5, N do if not seen[j] then all = false end end
  check("one sweep: every other square once", all and not dup and cnt == N - 4,
        string.format("%d of %d", cnt, N - 4))
  local inorder = true
  for j = 6, #ticks[1] do if ticks[1][j] < ticks[1][j - 1] then inorder = false end end
  check("  the walk is shuffled (not the list order)", not inorder)
  local s1 = {}
  for j = 5, #ticks[1] do s1[#s1 + 1] = ticks[1][j] end
  local _, r2 = tick(1100)
  check("  after a full sweep: a new sweep from 1", r2.from == 1, r2.from)
  local same = true
  for j = 5, #ticks[#ticks] do if ticks[#ticks][j] ~= s1[j - 4] then same = false end end
  check("  the new sweep has a new shuffle", not same)
  tick(1101)
  check("  (cursor at 17 before the move)", st._ff_cur.i == 17, st._ff_cur.i)
  inf.tankx = (TX + 1) * 256 + 128
  local _, r4 = tick(1102)
  check("our tank changes square: from 1", r4.from == 1, r4.from)
  tick(1103)
  local _, r5 = tick(1104, EX + 1, EY)
  check("enemy tank changes square: from 1", r5.from == 1, r5.from)
  local _, r6 = tick(1105, EX + 1, EY)
  check("same squares: carries on at 9", r6.from == 9, r6.from)

  -- Same seed (replan_draw, player) = same walk; another seed = another.
  local function walk(ro)
    reset()
    local s2, w2, i2 = mk(true)
    s2.replan_draw = ro
    local out = {}
    for t = 1, 3 do
      B.firefight_spot(s2, w2, i2, 1000 + t, function(site, mx, my)
        out[#out + 1] = my * 256 + mx; return true end, EX, EY)
    end
    return table.concat(out, ",")
  end
  check("same seed: same walk", walk(37) == walk(37))
  check("another seed: another walk", walk(37) ~= walk(38))
  local mr, drawn = math.random, false
  math.random = function(...) drawn = true; return mr(...) end
  walk(5)
  math.random = mr
  check("no math.random draw on this path", not drawn)
end

-- ── 6. C.FIREFIGHT_SEND_CHECKS (Andrew 2026-12-16, hvm19 g45 b90871) ────
-- Enemy tank 6 squares south: the keep-out (radius 6) covers the tank's own
-- square, so every firefight square's walk is refused. The guard spot is
-- the fallback: within FIREFIGHT_PANIC_EXEMPT_RADIUS it keeps the
-- emergency exemption, farther out it gets the full send checks.
print("6. send checks")
do
  check("FIREFIGHT_SEND_CHECKS default on", FSC_DEFAULT == true)
  check("FIREFIGHT_PANIC_EXEMPT_RADIUS = 2.0", C.FIREFIGHT_PANIC_EXEMPT_RADIUS == 2.0)
  check("  PRESETS.mast off", C.PRESETS.mast.FIREFIGHT_SEND_CHECKS == false)
  check("  PRESETS.keel off", C.PRESETS.keel.FIREFIGHT_SEND_CHECKS == false)
  C.FIREFIGHT_SEND_CHECKS = true

  -- Guard spot (100,102), 2.0 from the tank, no shell kills him: sent there.
  reset()
  local st, w, inf = mk(true)
  local cmd = B.decide(st, w, inf, st.tick)
  check("on: firefight squares refused (keep-out), guard spot 2.0 away sent",
        cmd and cmd.action == BUILDMODE_PBOX and cmd.x == 100 and cmd.y == 102, cmdstr(cmd))
  if HAS_LOGS then
    check("  log: emergency exemption",
          log_has("^FIREFIGHT_SEND_CHECKS t=1000 guard=%(100,102%) tank=%(100,100%) dist=2.00 radius=2.0 %-> emergency exemption") ~= nil)
    check("  log: firefight search found nothing",
          log_has("^BUILDER_FIREFIGHT_SPOT t=1000 guard=%(100,102%) enemy=%(100,106%) tried=%d+ %-> guard spot") ~= nil)
  end

  -- Same, but a shell kills him on the guard spot: no send this tick.
  reset()
  st, w, inf = mk(true)
  DEATH = enemy_side
  cmd = B.decide(st, w, inf, st.tick)
  check("on: guard spot refused too -> pill stays in the tank", cmd == nil, cmdstr(cmd))

  -- Guard spot (100,103), 3.0 from the tank: full checks, keep-out refuses.
  reset()
  st, w, inf = mk(true)
  st.goal.my, st.builder.pill_target.my = 103, 103
  cmd = B.decide(st, w, inf, st.tick)
  check("on: guard spot 3.0 away gets the keep-out -> no send", cmd == nil, cmdstr(cmd))
  check("  bail enemy_keepout", st._builder_no_dispatch and st._builder_no_dispatch.why == "enemy_keepout",
        st._builder_no_dispatch and st._builder_no_dispatch.why)
  if HAS_LOGS then
    check("  log: full send checks",
          log_has("^FIREFIGHT_SEND_CHECKS t=1000 guard=%(100,103%) tank=%(100,100%) dist=3.00 radius=2.0 %-> full send checks") ~= nil)
  end
  check("  _ff_full_check cleared", st._ff_full_check == nil)

  -- Knob off, same 3.0 guard spot: the old exemption sends a square.
  reset()
  st, w, inf = mk(true)
  st.goal.my, st.builder.pill_target.my = 103, 103
  C.FIREFIGHT_SEND_CHECKS = false
  cmd = B.decide(st, w, inf, st.tick)
  check("off: the drop goes out with the exemption (the old drop)",
        cmd and cmd.action == BUILDMODE_PBOX, cmdstr(cmd))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
