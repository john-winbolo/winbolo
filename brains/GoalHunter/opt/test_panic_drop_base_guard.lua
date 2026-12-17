-- =========================================================================
-- test_panic_drop_base_guard.lua — standalone unit tests (2026-12-15) for
-- C.PANIC_DROP_BASE_GUARD (constants.lua; Andrew, hvm15 g04 p0 t=90441: "why
-- didn't it put a pill to the right of b7?"). With a friendly base within 4
-- squares (Chebyshev) of the tank, the offensive / panic guard drop looks at
-- the squares within 2 of that base first (builder.base_guard_spot), and in
-- a firefight sends the first one the send check passes.
-- Geometry: the hvm15 g04 case (tank (143,139), base 7 (140,137), enemy
-- (136,142)).
-- No engine: terrain, the walk sim and the certain-death answer are stubs
-- (the same stubs as test_builder_certain_death.lua).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_panic_drop_base_guard.lua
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
-- C.FIREFIGHT_SEND_CHECKS (2026-12-16): the base squares get the keep-out
-- and the trip race too. Sections 1-5 test the drop as it was (knob off);
-- section 6 tests the knob on.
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
-- opt/ (strip.sh) drops the print2 lines: the log checks run only where
-- builder.lua still has them.
local function builder_logs()
  local f = io.open("builder.lua", "r")
  if not f then return false end
  local src = f:read("*a"); f:close()
  return src:find('"BASE_GUARD_SPOT t=', 1, true) ~= nil
end
local HAS_BG_LOGS = builder_logs()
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


local TX, TY, EX, EY = 143, 139, 136, 142
local BX, BY = 140, 137
local function mk(goal_base)
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = 23, carried_pills = 1, speed = 0,
                 direction = 0, mines = 22, shells = 8, armour = 5,
                 player_number = 0, objects = {} }
  local state = { tick = 1000,
                  goal = { kind = "place_pill_strategic", mx = 142, my = 139,
                           _place_forced = true, _base_guard = goal_base },
                  builder = { mode = "place_pill", need_trees = 0,
                              pill_target = { mx = 142, my = 139 } },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, pill_threats = {},
                           enemy_tanks = { { mx = EX, my = EY, dist = 7.6 } } } }
  local world = { pills = {}, bases = { [7] = { mx = BX, my = BY, owner = "friendly" } },
                  pill_at = {}, base_at = { [BY * 256 + BX] = 7 } }
  return state, world, info
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  FIRE_AGE, SAFE = nil, true
  DEATH = function() return false end
end
local function cmdstr(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) or "nil" end
local function cheb(x, y) return math.max(math.abs(x - BX), math.abs(y - BY)) end

print("1. knobs")
check("PANIC_DROP_BASE_GUARD default on", C.PANIC_DROP_BASE_GUARD == true)
check("PANIC_DROP_BASE_GUARD_TANK_DIST = 4", C.PANIC_DROP_BASE_GUARD_TANK_DIST == 4)
check("PANIC_DROP_BASE_GUARD_RADIUS = 2", C.PANIC_DROP_BASE_GUARD_RADIUS == 2)
check("  PRESETS.mast off", C.PRESETS.mast.PANIC_DROP_BASE_GUARD == false)
check("  PRESETS.keel off", C.PRESETS.keel.PANIC_DROP_BASE_GUARD == false)

print("2. base pick")
do
  local _, w = mk()
  local b = B.base_guard_base(w, TX, TY)
  check("base 7 (Chebyshev 3 from the tank) picked", b and b.id == 7 and b.mx == BX, b and b.id)
  check("  5 away (Chebyshev): none", B.base_guard_base(w, BX + 5, BY) == nil)
  check("  4 away (Chebyshev, 4.47 euclid): picked", B.base_guard_base(w, BX + 4, BY + 2) ~= nil)
  w.bases[7].owner = "hostile"
  check("  hostile base: none", B.base_guard_base(w, TX, TY) == nil)
  w.bases[7].owner = "friendly"
  w.bases[3] = { mx = TX + 1, my = TY, owner = "friendly" }
  check("  the nearer of two bases", B.base_guard_base(w, TX, TY).id == 3)
  C.PANIC_DROP_BASE_GUARD = false
  check("  knob off: none", B.base_guard_base(w, TX, TY) == nil)
  C.PANIC_DROP_BASE_GUARD = true
end

print("3. order")
do
  local L = B.base_guard_order(BX, BY, TX, TY, EX, EY)
  local all_in, no_base, ring = true, true, true
  for _, c in ipairs(L) do
    if cheb(c.mx, c.my) > 2 then all_in = false end
    if c.mx == BX and c.my == BY then no_base = false end
    if c.td < C.DEFENSIVE_BUILD_MIN_DIST or c.td > C.DEFENSIVE_BUILD_MAX_DIST then ring = false end
  end
  check("every square within 2 of the base", all_in)
  check("  never the base square", no_base)
  check("  every square 1..5 from the tank", ring)
  -- (139,138) and (138,139) both sit 135 deg from the base, 6.3 deg off
  -- base -> enemy; (139,138) is the nearer to the tank (4 against 5).
  check("  first: (139,138), the base's enemy side, nearer the tank", L[1].mx == 139 and L[1].my == 138,
        string.format("(%d,%d)", L[1].mx, L[1].my))
  local mono = true
  for i = 2, #L do if L[i].deg < L[i - 1].deg then mono = false end end
  check("  angle off base -> enemy never falls", mono)
  local L2 = B.base_guard_order(BX, BY, TX, TY, EX, EY)
  local same = #L == #L2
  for i = 1, #L do if L[i].mx ~= L2[i].mx or L[i].my ~= L2[i].my then same = false end end
  check("  the same order twice", same)
end

print("4. base_guard_spot")
do
  reset()
  local st, w, inf = mk()
  local x, y, tier, base = B.base_guard_spot(w, inf, TX, TY, EX, EY, st)
  check("clear field: (139,138) tier 1", x == 139 and y == 138 and tier == 1 and base.id == 7,
        string.format("(%s,%s) %s", tostring(x), tostring(y), tostring(tier)))
  -- Water on the first square: the next one.
  TER[138 * 256 + 139] = 10
  x, y = B.base_guard_spot(w, inf, TX, TY, EX, EY, st)
  check("  first square not placeable: another square by the base",
        x and not (x == 139 and y == 138) and cheb(x, y) <= 2,
        string.format("(%s,%s)", tostring(x), tostring(y)))
  reset()
  -- accept turns the first square down: the next.
  x, y = B.base_guard_spot(w, inf, TX, TY, EX, EY, st,
                           function(cx, cy) return not (cx == 139 and cy == 138) end)
  check("  send check refuses the first: the next square by the base",
        x and not (x == 139 and y == 138) and cheb(x, y) <= 2,
        string.format("(%s,%s)", tostring(x), tostring(y)))
  x = B.base_guard_spot(w, inf, TX, TY, EX, EY, st, function() return false end)
  check("  send check refuses all: nil", x == nil, x)
  local fw = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  check("  no friendly base: nil", B.base_guard_spot(fw, inf, TX, TY, EX, EY, st) == nil)
end

print("5. decide (firefight block)")
do
  reset()
  local st, w, inf = mk({ id = 7, mx = BX, my = BY })
  st.goal.mx, st.goal.my = 139, 138
  st.builder.pill_target = { mx = 139, my = 138 }
  local cmd = B.decide(st, w, inf, st.tick)
  check("base guard goal: sends (139,138)", cmd and cmd.action == BUILDMODE_PBOX
        and cmd.x == 139 and cmd.y == 138, cmdstr(cmd))
  if HAS_BG_LOGS then
    check("  BASE_GUARD_SPOT line", log_has("^BASE_GUARD_SPOT t=1000 site=firefight base=%(140,137%)") ~= nil)
  end
  -- (138,139) is certain death: another square by the base.
  reset()
  st, w, inf = mk({ id = 7, mx = BX, my = BY })
  st.goal.mx, st.goal.my = 139, 138
  DEATH = function(mx, my) return mx == 139 and my == 138 end
  cmd = B.decide(st, w, inf, st.tick)
  check("  first refused: another square by the base", cmd and cheb(cmd.x, cmd.y) <= 2
        and not (cmd.x == 139 and cmd.y == 138), cmdstr(cmd))
  -- Every base square certain death: the firefight squares (old path).
  reset()
  st, w, inf = mk({ id = 7, mx = BX, my = BY })
  DEATH = function(mx, my) return cheb(mx, my) <= 2 end
  cmd = B.decide(st, w, inf, st.tick)
  check("  all base squares refused: a firefight square", cmd and cheb(cmd.x, cmd.y) > 2, cmdstr(cmd))
  if HAS_BG_LOGS then
    check("  BUILDER_FIREFIGHT_SPOT line", log_has("^BUILDER_FIREFIGHT_SPOT t=1000") ~= nil)
  end
  -- No _base_guard on the goal (knob off in goals.lua): old firefight path.
  reset()
  st, w, inf = mk(nil)
  cmd = B.decide(st, w, inf, st.tick)
  check("  no base guard on the goal: firefight path (not a base square)",
        cmd and cheb(cmd.x, cmd.y) > 2 and log_has("^BASE_GUARD_SPOT") == nil, cmdstr(cmd))
end

print("6. FIREFIGHT_SEND_CHECKS on")
do
  -- Enemy (136,142): the keep-out (radius 6) refuses the base squares nearer
  -- the enemy, (139,138) first. (142,139), a base square 1 from the tank
  -- and 6.7 from the enemy, passes the full send checks and gets the pill.
  C.FIREFIGHT_SEND_CHECKS = true
  reset()
  local st, w, inf = mk({ id = 7, mx = BX, my = BY })
  local cmd = B.decide(st, w, inf, st.tick)
  check("on: (139,138) refused (keep-out), base square (142,139) sent",
        cmd and cmd.action == BUILDMODE_PBOX and cmd.x == 142 and cmd.y == 139, cmdstr(cmd))
  if HAS_BG_LOGS then
    check("  BASE_GUARD_SPOT: send (142,139)",
          log_has("^BASE_GUARD_SPOT t=1000 site=firefight base=%(140,137%).* %-> send %(142,139%)") ~= nil)
  end
  if HAS_PRINT2 then
    check("  keep-out refused (139,138)",
          log_has("^BUILDER_KEEPOUT t=1000 job=place_pill target=%(139,138%)") ~= nil)
  end
  C.FIREFIGHT_SEND_CHECKS = false
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
