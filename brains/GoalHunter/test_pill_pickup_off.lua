-- =========================================================================
-- test_pill_pickup_off.lua -- standalone unit tests (2026-12-28) for
-- C.PILL_PICKUP_OFF and C.PILL_REPAIR_OFF: a script (Build and Defend) tells the bot to leave dead
-- pills on the ground and to repair none. Run from this directory with the LuaJIT built beside
-- the game.
-- =========================================================================
package.path = "./?.lua;" .. package.path
_G.print2 = _G.print2 or function() end
local C = require("constants")
local goals = require("goals")

local pass, fail = 0, 0
local function check(name, cond)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name) end
end

local state = { tick = 100 }
local function dead() return { mx = 100, my = 100, health = 0, last_seen = 100 } end
local function why(obj)
  local r = goals.filter_capture_pill(obj, state)
  return r and r.reason or nil
end

check("off by default", C.PILL_PICKUP_OFF == false)
check("default: a dead pill can be taken", why(dead()) == nil)

-- The pick guard: a pickup chosen ahead of the pool is replaced by a wait on
-- the tank's own square; any other goal passes through.
local info = { tankx = 50 * 256 + 128, tanky = 60 * 256 + 128, carried_pills = 0,
               man_status = C.LGM_INTANK }
local inner = goals._pick_goal_inner
local pick
goals._pick_goal_inner = function() return pick end
pick = { kind = "capture_pill", mx = 100, my = 100, target_id = 3 }
check("default: the pickup goal stands",
      goals.pick_goal(state, {}, info, true).kind == "capture_pill")

C.PILL_PICKUP_OFF = true
check("on: a dead pill is refused", why(dead()) == "pickup_off")
local carried = dead(); carried.in_tank = true
check("on: a carried pill keeps its own reason", why(carried) == "in_tank")
local g = goals.pick_goal(state, {}, info, true)
check("on: the pickup goal becomes a wait here",
      g.kind == "explore" and g.mx == 50 and g.my == 60)
pick = { kind = "refuel_at_base", mx = 90, my = 90, target_id = 1 }
check("on: another goal passes through",
      goals.pick_goal(state, {}, info, true) == pick)
C.PILL_PICKUP_OFF = false
check("lifted: a dead pill can be taken again", why(dead()) == nil)
goals._pick_goal_inner = inner

-- The build guard: no order on a pillbox's square while repairs are off.
local builder = require("builder")
builder._decide_inner = function() return { action = "pill", x = 20, y = 21 } end
C.CAPTURE_FREE_NO_BUILDER_TRIPS, C.CAPTURE_KEEP_BUILDER, C.BASE_SHIELD_V2_PLAN = false, false, false
local world = { pills = { [4] = { mx = 20, my = 21, health = 5, owner = "friendly" } } }
check("repair off by default", C.PILL_REPAIR_OFF == false)
check("default: the repair order stands", builder.decide(state, world, info, 100) ~= nil)
C.PILL_REPAIR_OFF = true
check("on: no order on a pillbox's square", builder.decide(state, world, info, 100) == nil)
world.pills[4].mx = 30
check("on: an order on another square stands", builder.decide(state, world, info, 100) ~= nil)
C.PILL_REPAIR_OFF = false

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
