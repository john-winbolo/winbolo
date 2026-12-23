-- =========================================================================
-- test_refuel_fire_fallback.lua -- standalone unit tests (2026-12-11) for
-- C.REFUEL_FIRE_FALLBACK (refuel_fire_fallback.lua).
--
-- Checks: pad under pill fire with a shield possible -> stays, holds the
-- goal and logs REFUEL_FIRE_SHIELD_WAIT; builder dead -> abort; no wall
-- spot -> abort; no trees and no forest -> abort; arrival with no plan ->
-- no action; a pill hit on the way with a cleaner base -> re-pick (block
-- + clear); no cleaner base -> keep; the route check runs once per goal;
-- knob off -> nothing happens; both presets set the knob false.
-- builder, attack and haul_avoid are stubs: these tests check the
-- decisions, not the shield planner or the slate trace.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_refuel_fire_fallback.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end
_G.BRAIN_DEBUG_MODE = true
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end

-- ---- stubs -------------------------------------------------------------
local PICK = {}            -- return values of base_shield_pick
local FORESTS = {}
local BUILDER = {
  base_shield_pick = function() return unpack(PICK) end,
  bss_forests = function() return FORESTS end,
}
package.loaded["builder"] = BUILDER

local CLEARED = {}
package.loaded["attack"] = {
  clear_attack_goal = function(state, reason)
    CLEARED[#CLEARED + 1] = reason
    state.goal = { kind = "none" }
  end,
}

-- Routes: a key "mx,my" -> flat route list; how "path".
local ROUTES = {}
local ROUTE_CALLS = 0
local FIRE = {}            -- "x,y" -> { [pill id] = true }
package.loaded["haul_avoid"] = {
  route = function(tmx, tmy, dmx, dmy)
    ROUTE_CALLS = ROUTE_CALLS + 1
    local r = ROUTES[dmx .. "," .. dmy]
    if not r then return {}, "line" end
    return r, "path"
  end,
  fire_pills = function(world)
    local t = {}
    for id, p in pairs(world.pills) do
      if (p.owner == "hostile" or p.owner == "neutral") and (p.health or 0) > 0 then
        t[#t + 1] = { id = id, mx = p.mx, my = p.my }
      end
    end
    table.sort(t, function(a, b) return a.id < b.id end)
    return t
  end,
  fires_on = function(p, x, y)
    local f = FIRE[x .. "," .. y]
    return f and f[p.id] or false
  end,
}

local C = require("constants")
-- C.REFUEL_SINGLE_PILL_FREE (2026-12-14) off: these route cases use one
-- pill that reaches the pad, which the free price would leave off the
-- route; test_refuel_travel_single_pill.lua tests that part.
C.REFUEL_SINGLE_PILL_FREE = false
local U = require("util")
local RFF = require("refuel_fire_fallback")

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

local NOW = 5000
local PAD_X, PAD_Y = 100, 100
local function wu(m) return m * 256 + 128 end

-- A pill 5 tiles east of the pad, angry, firing at the tank on the pad.
local function setup(tmx, tmy)
  LOG, CLEARED = {}, {}
  ROUTES, FIRE, FORESTS = {}, {}, {}
  ROUTE_CALLS = 0
  PICK = {}
  local pill = { mx = PAD_X + 5, my = PAD_Y, owner = "hostile", health = 8, anger = 0.9 }
  local world = {
    pills = { [7] = pill },
    bases = {
      [3] = { mx = PAD_X, my = PAD_Y, owner = "friendly" },
      [4] = { mx = 60, my = 60, owner = "friendly" },
    },
  }
  local state = {
    tick = NOW,
    goal = { kind = "refuel_at_base", mx = PAD_X, my = PAD_Y, target_id = 3 },
    builder = { mode = "idle" },
    took_damage_this_tick = true,
    perc = {
      fire_source_mx = pill.mx, fire_source_my = pill.my,
      pill_threats = { { pill = pill, id = 7, dist = 5, anger = 0.9 } },
    },
  }
  local info = { tankx = wu(tmx or PAD_X), tanky = wu(tmy or PAD_Y),
                 armour = 20, trees = 10, man_status = C.LGM_INTANK }
  return state, world, info, pill
end

C.REFUEL_PAD_PARK = false   -- the park pass needs the C grid

print("knob")
check("knob default true", C.REFUEL_FIRE_FALLBACK == true)
check("PRESETS.keel false", C.PRESETS.keel.REFUEL_FIRE_FALLBACK == false)
check("PRESETS.mast false", C.PRESETS.mast.REFUEL_FIRE_FALLBACK == false)

print("pad under fire, shield possible")
do
  local state, world, info, pill = setup()
  PICK = { pill, 5, PAD_X + 1, PAD_Y, { { mx = PAD_X + 1, my = PAD_Y } }, nil }
  RFF.tick(state, world, info, NOW)
  check("goal kept", state.goal.kind == "refuel_at_base", state.goal.kind)
  check("no clear", #CLEARED == 0, CLEARED[1])
  check("holding", RFF.holding(state, info) == true)
  if HAS_PRINT2 then
    check("SHIELD_WAIT logged why=shield", logged("REFUEL_FIRE_SHIELD_WAIT.*why=shield"), LOG[1])
  end
  check("no block", not (state.blocked and state.blocked[U.mkey(PAD_X, PAD_Y)]))
  -- no forest, but enough trees: still a shield
  FORESTS = {}
  info.trees = 2
  state.took_damage_this_tick = true
  RFF.tick(state, world, info, NOW + 1)
  check("2 trees for one wall: still waits", state.goal.kind == "refuel_at_base")
  -- builder out building the wall (trees spent): waits
  info.trees = 0
  state.builder.mode = "base_shield"
  RFF.tick(state, world, info, NOW + 2)
  check("builder building: waits", state.goal.kind == "refuel_at_base")
  if HAS_PRINT2 then
    check("why=building logged", logged("why=building"))
  end
  -- the tank leaves the pad: no hold
  local info2 = { tankx = wu(PAD_X - 3), tanky = wu(PAD_Y), armour = 20, trees = 0,
                  man_status = C.LGM_INTANK }
  state.took_damage_this_tick = false
  RFF.tick(state, world, info2, NOW + 3)
  check("off the pad: no hold", RFF.holding(state, info2) == false)
end

print("pad under fire, trees short but a forest to harvest")
do
  local state, world, info, pill = setup()
  info.trees = 0
  FORESTS = { { mx = PAD_X - 3, my = PAD_Y, d = 3 } }
  PICK = { pill, 5, PAD_X + 1, PAD_Y, { { mx = PAD_X + 1, my = PAD_Y } }, nil }
  RFF.tick(state, world, info, NOW)
  check("forest: waits", state.goal.kind == "refuel_at_base" and #CLEARED == 0)
end

print("pad under fire, standing wall")
do
  local state, world, info, pill = setup()
  PICK = { nil, nil, nil, nil, nil, nil, { pill = pill, mx = PAD_X + 1, my = PAD_Y } }
  RFF.tick(state, world, info, NOW)
  check("wall standing: waits", state.goal.kind == "refuel_at_base")
  if HAS_PRINT2 then
    check("why=wall_standing", logged("why=wall_standing"))
  end
end

print("builder dead -> abort")
do
  local state, world, info, pill = setup()
  info.man_status = C.LGM_DEAD
  PICK = { pill, 5, PAD_X + 1, PAD_Y, { { mx = PAD_X + 1, my = PAD_Y } }, nil }
  RFF.tick(state, world, info, NOW)
  check("goal cleared", state.goal.kind == "none", state.goal.kind)
  -- C.REFUEL_REJECT_UNSHIELDABLE: an unusable pad is blocked 30 s
  -- (REFUEL_UNUSABLE_BLOCK_TICKS); off: the old 200.
  check("pad blocked (30 s with the knob, else 200)", state.blocked
        and state.blocked[U.mkey(PAD_X, PAD_Y)] == NOW + (C.REFUEL_REJECT_UNSHIELDABLE and 1500 or 200))
  if HAS_PRINT2 then
    check("ABORT why=builder_dead", logged("REFUEL_FIRE_ABORT.*why=builder_dead"), LOG[#LOG])
  end
end

print("no wall spot -> abort")
do
  local state, world, info = setup()
  PICK = {}
  RFF.tick(state, world, info, NOW)
  check("goal cleared", state.goal.kind == "none", state.goal.kind)
  if HAS_PRINT2 then
    check("ABORT why=no_wall_spot", logged("REFUEL_FIRE_ABORT.*why=no_wall_spot"), LOG[#LOG])
  end
end

print("no trees, no forest -> abort")
do
  local state, world, info, pill = setup()
  info.trees = 1
  PICK = { pill, 5, PAD_X + 1, PAD_Y, { { mx = PAD_X + 1, my = PAD_Y } }, nil }
  RFF.tick(state, world, info, NOW)
  check("goal cleared", state.goal.kind == "none", state.goal.kind)
  if HAS_PRINT2 then
    check("ABORT why=no_wood", logged("REFUEL_FIRE_ABORT.*why=no_wood"), LOG[#LOG])
  end
end

print("arrival, pill reaches the pad, no plan, no hit -> no action")
do
  local state, world, info = setup()
  state.took_damage_this_tick = false
  PICK = {}
  RFF.tick(state, world, info, NOW)
  check("goal kept", state.goal.kind == "refuel_at_base")
  check("no abort", not logged("REFUEL_FIRE_ABORT"))
  if HAS_PRINT2 then
    check("no_plan logged", logged("why=no_plan"))
  end
  check("not holding", RFF.holding(state, info) == false)
  -- a later tick on the pad with no hit: nothing is checked again
  LOG = {}
  RFF.tick(state, world, info, NOW + 1)
  check("no recheck without a hit", #LOG == 0, LOG[1])
end

print("hit on the way, a base with a clean route -> re-pick")
do
  local state, world, info = setup(PAD_X - 6, PAD_Y)
  ROUTES[PAD_X .. "," .. PAD_Y] = { PAD_X - 5, PAD_Y, PAD_X - 4, PAD_Y, PAD_X, PAD_Y }
  ROUTES["60,60"] = { 93, 99, 60, 60 }
  FIRE[PAD_X .. "," .. PAD_Y] = { [7] = true }
  RFF.tick(state, world, info, NOW)
  check("goal cleared", state.goal.kind == "none", state.goal.kind)
  check("base blocked 200", state.blocked and state.blocked[U.mkey(PAD_X, PAD_Y)] == NOW + 200)
  if HAS_PRINT2 then
    check("REROUTE logged with pill id", logged("REFUEL_FIRE_REROUTE.*trig=hit#7 pill#7.*base#4 route_pills=0"), LOG[#LOG])
  end
end

print("hit on the way, no cleaner base -> keep")
do
  local state, world, info = setup(PAD_X - 6, PAD_Y)
  ROUTES[PAD_X .. "," .. PAD_Y] = { PAD_X - 5, PAD_Y, PAD_X, PAD_Y }
  ROUTES["60,60"] = { 93, 99, 60, 60 }
  FIRE[PAD_X .. "," .. PAD_Y] = { [7] = true }
  FIRE["60,60"] = { [7] = true }
  RFF.tick(state, world, info, NOW)
  check("goal kept", state.goal.kind == "refuel_at_base")
  if HAS_PRINT2 then
    check("KEEP logged", logged("REFUEL_FIRE_KEEP.*pill#7 route_pills=1"), LOG[#LOG])
  end
  -- the same pill hits again: not checked again
  LOG = {}
  local calls = ROUTE_CALLS
  RFF.tick(state, world, info, NOW + 1)
  check("same pill again: no recheck", ROUTE_CALLS == calls and #LOG == 0, ROUTE_CALLS - calls)
end

print("blocked base is not a re-pick choice")
do
  local state, world, info = setup(PAD_X - 6, PAD_Y)
  ROUTES[PAD_X .. "," .. PAD_Y] = { PAD_X, PAD_Y }
  ROUTES["60,60"] = { 60, 60 }
  FIRE[PAD_X .. "," .. PAD_Y] = { [7] = true }
  state.blocked = { [U.mkey(60, 60)] = NOW + 50 }
  RFF.tick(state, world, info, NOW)
  check("goal kept", state.goal.kind == "refuel_at_base")
end

print("route check on a new goal (no hit), once")
do
  local state, world, info = setup(PAD_X - 6, PAD_Y)
  state.took_damage_this_tick = false
  -- slate not ready: no decision, checked again next tick
  RFF.tick(state, world, info, NOW)
  check("no slate route: no action", state.goal.kind == "refuel_at_base" and #LOG == 0)
  ROUTES[PAD_X .. "," .. PAD_Y] = { PAD_X, PAD_Y }
  ROUTES["60,60"] = { 60, 60 }
  FIRE[PAD_X .. "," .. PAD_Y] = { [7] = true }
  RFF.tick(state, world, info, NOW + 1)
  check("route through fire: re-pick", state.goal.kind == "none")
  if HAS_PRINT2 then
    check("REROUTE trig=route", logged("REFUEL_FIRE_REROUTE.*trig=route pill#7"), LOG[#LOG])
  end
end

print("route clear: checked once only")
do
  local state, world, info = setup(PAD_X - 6, PAD_Y)
  state.took_damage_this_tick = false
  ROUTES[PAD_X .. "," .. PAD_Y] = { PAD_X, PAD_Y }
  RFF.tick(state, world, info, NOW)
  local calls = ROUTE_CALLS
  RFF.tick(state, world, info, NOW + 1)
  check("no second route trace", ROUTE_CALLS == calls, ROUTE_CALLS - calls)
end

print("knob off = old behaviour")
do
  C.REFUEL_FIRE_FALLBACK = false
  local state, world, info = setup()
  info.man_status = C.LGM_DEAD
  PICK = {}
  RFF.tick(state, world, info, NOW)
  check("pad: goal kept", state.goal.kind == "refuel_at_base")
  check("pad: no block", state.blocked == nil)
  check("pad: no log", #LOG == 0, LOG[1])
  check("pad: no state", state._rff == nil)
  check("holding false", RFF.holding(state, info) == false)
  local s2, w2, i2 = setup(PAD_X - 6, PAD_Y)
  ROUTES[PAD_X .. "," .. PAD_Y] = { PAD_X, PAD_Y }
  ROUTES["60,60"] = { 60, 60 }
  FIRE[PAD_X .. "," .. PAD_Y] = { [7] = true }
  RFF.tick(s2, w2, i2, NOW)
  check("way: goal kept", s2.goal.kind == "refuel_at_base")
  check("way: no route trace", ROUTE_CALLS == 0, ROUTE_CALLS)
  C.REFUEL_FIRE_FALLBACK = true
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
