-- =========================================================================
-- test_attack_pp_hold_spot.lua -- standalone unit tests (2026-12-11) for
-- C.ATTACK_PP_HOLD_SAFE_SPOT: the plan_position hold for a man out of the
-- tank (attack.lua PP_HOLD_LGM) waits on the wait_for_lgm spot, not in place.
-- g06 (hvm1211, brain 7f727bdcb) bot2, brain t=11219: attack_pill #3
-- (neutral, (139,124)) went to plan_position with a new builder walking back
-- from his respawn. The hold braked the tank at (136,122), 3.6 squares from
-- the pill; it stood to t=11660 and the pill hit it at 11293, 11397, 11501
-- and 11604 (40 -> 20 armour).
--   0. knob: on by default, off in KEEL and MAST.
--   1. knob off: the hold keeps no spot (the tank brakes in place: the bug).
--   2. knob on: the hold picks a spot out of the pill's fire range and logs
--      PP_HOLD_SPOT; the spot stays while the hold goes on.
--   3. knob on, the tank's own square safe and not under fire: no spot.
--   4. the man is back in the tank: the hold ends and the spot is cleared.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_attack_pp_hold_spot.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap

local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")

-- ── Engine stand-ins: all road; the cost is 16 per square. ──────────────
U.ttype      = function() return C.T_ROAD end
U.ttype_peek = function() return C.T_ROAD end
cpf.smart_cost = function(kind, ax, ay, bx, by)
  return 16 * math.max(math.abs(ax - bx), math.abs(ay - by))
end
_G.KIND_NORMAL = _G.KIND_NORMAL or 0
_G.OBJECT_TANK = _G.OBJECT_TANK or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
-- Pill #3 (neutral) at (139,124) covers every square within its fire range.
local PMX, PMY, PID = 139, 124, 3
local SAFE = false
threat.at = function(mx, my)
  if SAFE then return 0 end
  local dx, dy = mx + 0.5 - (PMX + 0.5), my + 0.5 - (PMY + 0.5)
  return (dx * dx + dy * dy <= C.PILL_FIRE_RANGE * C.PILL_FIRE_RANGE) and 1 or 0
end

local G = require("goals")
local A = require("attack")
A.advance_pill_eval_chunk = A.advance_pill_eval_chunk or function() return "in_progress" end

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
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- The brain at t=11300: tank still at (136,122), armour 35, man walking
-- back from the north-west.
local function world()
  return { pills = { [PID] = { mx = PMX, my = PMY, health = 15, owner = "neutral", anger = 0.2 } },
           pill_at = {}, bases = {}, tanks = {}, base_at = {} }
end
local function goal()
  return { kind = "attack_pill", target_id = PID, mx = PMX, my = PMY, substate = "plan_position" }
end
local function state(g, t)
  return { tick = t, phase = "mid", goal = g, perc = { under_fire = true },
           builder = {}, _pill_eval_cache = {}, _pill_eval_progress = {} }
end
local function info(man)
  return { player_number = 2, armour = 35, shells = 26, carried_pills = 0, mines = 0, trees = 2,
           tankx = 136 * 256 + 128, tanky = 122 * 256 + 128,
           man_status = man or C.LGM_MOVING, man_x = 127 * 256 + 128, man_y = 116 * 256 + 128,
           objects = {}, gameinfo = {}, direction = 72, tank_angle = 72, speed = 0, inboat = false }
end
local function run(g, st, inf)
  local DBG = _G.BRAIN_DEBUG_MODE
  _G.BRAIN_DEBUG_MODE = true
  local ok, err = xpcall(function() return A.update_attack_substate(g, st, world(), inf) end,
                         debug.traceback)
  _G.BRAIN_DEBUG_MODE = DBG
  return ok, err
end
local function pdist(sp)
  local dx, dy = sp.mx - PMX, sp.my - PMY
  return math.sqrt(dx * dx + dy * dy)
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("ATTACK_PP_HOLD_SAFE_SPOT default true", C.ATTACK_PP_HOLD_SAFE_SPOT == true)
check("PRESETS.keel off", C.PRESETS.keel.ATTACK_PP_HOLD_SAFE_SPOT == false)
check("PRESETS.mast off", C.PRESETS.mast.ATTACK_PP_HOLD_SAFE_SPOT == false)
check("goals.pick_wait_spot exported", type(G.pick_wait_spot) == "function")

-- ── 1. knob off: brake in place ──────────────────────────────────────────
print("1. knob off: g06 t=11300 hold in place")
do
  LOG = {}
  C.ATTACK_PP_HOLD_SAFE_SPOT = false
  local g = goal()
  local ok, err = run(g, state(g, 11300), info())
  check("no error", ok, err)
  if HAS_PRINT2 then
    check("holds (PP_HOLD_LGM)", g._pp_hold_since == 11300 and logged("^PP_HOLD_LGM t=11300") ~= nil, LOG[1])
  end
  check("no spot: brakes at (136,122), in range", g._pp_hold_spot == nil)
  check("no PP_HOLD_SPOT log", logged("PP_HOLD_SPOT") == nil)
  C.ATTACK_PP_HOLD_SAFE_SPOT = true
end

-- ── 2. knob on: a spot out of the pill's range ───────────────────────────
print("2. knob on: spot out of range")
local g2, st2
do
  LOG = {}
  g2 = goal()
  st2 = state(g2, 11300)
  local ok, err = run(g2, st2, info())
  check("no error", ok, err)
  local sp = g2._pp_hold_spot
  if HAS_PRINT2 then
    check("still holds for the man", g2._pp_hold_since == 11300)
  end
  check("spot picked", sp ~= nil)
  check("spot out of pill #3 fire range", sp and pdist(sp) > C.PILL_FIRE_RANGE,
        sp and string.format("(%d,%d) d=%.1f", sp.mx, sp.my, pdist(sp)))
  if sp then print(string.format("     spot (%d,%d) d=%.1f", sp.mx, sp.my, pdist(sp))) end
  check("spot is not the tank's square", sp and not (sp.mx == 136 and sp.my == 122))
  if HAS_PRINT2 then
    check("PP_HOLD_SPOT log", logged("^PP_HOLD_SPOT t=11300 pill=%(139,124%) tank=%(136,122%) spot=%(%d+,%d+%) why=moved armour=35$") ~= nil,
          LOG[#LOG])
  end
  -- Next tick, tank one square on: the spot stays (sticky), no new log.
  LOG = {}
  st2.tick = 11301
  local inf = info()
  inf.tankx = 135 * 256 + 128
  ok, err = run(g2, st2, inf)
  check("next tick: no error", ok, err)
  check("next tick: same spot", g2._pp_hold_spot and sp and g2._pp_hold_spot.mx == sp.mx
        and g2._pp_hold_spot.my == sp.my)
  check("next tick: no new log", logged("PP_HOLD_SPOT") == nil, LOG[1])
end

-- ── 3. knob on: safe here ────────────────────────────────────────────────
print("3. knob on: own square safe, not under fire")
do
  LOG = {}
  SAFE = true
  local g = goal()
  local st = state(g, 11300)
  st.perc.under_fire = false
  local ok, err = run(g, st, info())
  check("no error", ok, err)
  if HAS_PRINT2 then
    check("holds, no spot", g._pp_hold_since == 11300 and g._pp_hold_spot == nil)
  end
  check("no PP_HOLD_SPOT log", logged("PP_HOLD_SPOT") == nil)
  SAFE = false
end

-- ── 4. man back: the hold ends, the spot is cleared ──────────────────────
print("4. man back in the tank")
do
  LOG = {}
  st2.tick = 11601
  local ok, err = run(g2, st2, info(C.LGM_INTANK))
  check("no error", ok, err)
  check("hold ended, spot cleared", g2._pp_hold_since == nil and g2._pp_hold_spot == nil,
        tostring(g2._pp_hold_spot))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
