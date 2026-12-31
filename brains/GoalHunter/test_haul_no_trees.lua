-- =========================================================================
-- test_haul_no_trees.lua -- standalone unit tests (2026-12-20) for
-- C.HAUL_NO_TREES (Andrew: extra careful when carrying pills without the
-- trees to place them).
-- Debug series 20261219_112125_1_hvm22_r02_g26_oil_LOSS p0: 4 pills aboard,
-- 1 tree, capture_base#14 (137,109) IMMINENT cost 5 beat the haul flee and
-- drove at MAST p2 on (133,110); p0 died and MAST took all 4 pills.
-- Checks: the state test (carry >= HAUL_NO_TREES_MIN_CARRY, trees <
-- PILL_PLACE_TREE_COST), the pool pass (capture_base / attack_tank rejected
-- with an enemy within HAUL_NO_TREES_ENEMY_RADIUS of goal or route), the
-- flee hold with no expiry, and the seek_trees row marker. No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_haul_no_trees.lua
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
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end
_G.cpf_dijkstra_trace_path = function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

local C  = require("constants")
local G  = require("goals")
G.warm_ready = function() return true end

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

local NOW = 105591
local TMX, TMY = 137, 117      -- p0, g26 engine 211000

local function info(trees, carry)
  return { trees = trees, carried_pills = carry, man_status = C.LGM_INTANK, armour = 30 }
end
local function state(tanks)
  return { tick = NOW, perc = { enemy_tanks = tanks } }
end
local P2 = { id = 2, mx = 133, my = 110 }   -- 8.1 from the base (137,109)

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("HAUL_NO_TREES default true", C.HAUL_NO_TREES == true)
check("MIN_CARRY 2", C.HAUL_NO_TREES_MIN_CARRY == 2)
check("ENEMY_RADIUS 10", C.HAUL_NO_TREES_ENEMY_RADIUS == 10)
check("keel = false", C.PRESETS.keel.HAUL_NO_TREES == false)
check("mast = false", C.PRESETS.mast.HAUL_NO_TREES == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has HAUL_NO_TREES", seen.HAUL_NO_TREES)
end

-- ── 1. state ─────────────────────────────────────────────────────────────
print("1. state")
check("carry 4, trees 1: on", G.haul_no_trees(info(1, 4)) == true)
check("carry 2, trees 3: on", G.haul_no_trees(info(3, 2)) == true)
check("carry 1, trees 0: off (min carry 2)", G.haul_no_trees(info(0, 1)) == false)
check("carry 4, trees 4: off (one place cost)", G.haul_no_trees(info(4, 4)) == false)
do
  local saved = C.HAUL_NO_TREES
  C.HAUL_NO_TREES = false
  check("knob off: off", G.haul_no_trees(info(1, 4)) == false)
  C.HAUL_NO_TREES = saved
end

-- ── 2. pool pass ─────────────────────────────────────────────────────────
print("2. pool pass")
local function pool()
  return {
    { cost = 5,  goal = { kind = "capture_base", mx = 137, my = 109 } },
    { cost = 42, goal = { kind = "attack_tank", mx = 133, my = 110, target_id = 2 } },
    { cost = 40, goal = { kind = "flee_to_base", mx = 137, my = 122 } },
    { cost = 24, goal = { kind = "place_pill_strategic", mx = 120, my = 108, substate = "seek_trees" } },
  }
end
local REJ = C.POOL_REJECT_COST or 1e30
do
  LOG = {}
  local st, p = state({ P2 }), pool()
  G.no_trees_pool_pass(st, info(1, 4), TMX, TMY, p)
  check("capture_base rejected (p2 8.1 from goal)", p[1].cost == REJ, p[1].cost)
  check("attack_tank rejected", p[2].cost == REJ, p[2].cost)
  check("flee kept", p[3].cost == 40, p[3].cost)
  check("seek_trees (120,108): route by p2, rejected", p[4].cost == REJ, p[4].cost)
  check("tick marked", st._haul_nt_tick == NOW, st._haul_nt_tick)
  check("seek_trees row free", G.haul_nt_trees_row(st, p[4].goal) == true)
  check("flee row not the trees row", G.haul_nt_trees_row(st, p[3].goal) == false)
  local s, r
  for _, l in ipairs(LOG) do
    if l:find("HAUL_NO_TREES t=" .. NOW .. " state=start", 1, true) then s = l end
    if l:find("HAUL_NO_TREES_REJECT", 1, true) then r = l end
  end
  if HAS_PRINT2 then
    check("HAUL_NO_TREES start logged", s ~= nil, LOG[1])
    check("HAUL_NO_TREES_REJECT logged", r ~= nil, LOG[#LOG])
  end

  -- Enemy far from the goal but by the route (route = straight line, no
  -- dijkstra in the test): base (137,100), tank (127,110) is 10 from (137,110).
  st, p = state({ { id = 3, mx = 127, my = 110 } }), pool()
  p[1].goal.my = 100
  G.no_trees_pool_pass(st, info(1, 4), TMX, TMY, p)
  check("route within 10: capture_base rejected", p[1].cost == REJ, p[1].cost)
  check("desc names the route", (p[1].desc or ""):find("at route", 1, true) ~= nil, p[1].desc)

  -- seek_trees by an enemy tank: arena on run, forest (121,126), p3 (122,130).
  st, p = state({ { id = 3, mx = 122, my = 130 } }), pool()
  p[4].goal.mx, p[4].goal.my = 121, 126
  G.no_trees_pool_pass(st, info(1, 4), 138, 126, p)
  check("forest 4.1 from p3: seek_trees rejected", p[4].cost == REJ, p[4].cost)

  st, p = state({ { id = 3, mx = 120, my = 140 } }), pool()
  G.no_trees_pool_pass(st, info(1, 4), TMX, TMY, p)
  check("tank far: capture_base kept", p[1].cost == 5, p[1].cost)

  st, p = state({ P2 }), pool()
  p[1].goal._ordered = true
  G.no_trees_pool_pass(st, info(1, 4), TMX, TMY, p)
  check("ordered capture kept", p[1].cost == 5, p[1].cost)

  st, p = state({ P2 }), pool()
  G.no_trees_pool_pass(st, info(4, 4), TMX, TMY, p)
  check("trees 4: capture_base kept", p[1].cost == 5, p[1].cost)
  check("trees 4: no tick mark", st._haul_nt_tick == nil, st._haul_nt_tick)
end

-- ── 3. flee hold ─────────────────────────────────────────────────────────
print("3. flee hold")
do
  local h = { level = 1.0, carry = 4, triggered = true, low_trees = 7.2 }
  local q = { level = 1.0, carry = 4, triggered = false }
  local st = { tick = NOW }
  check("trigger: flee", G.haul_flee_hold(st, info(1, 4), h, true, false) == true)
  st.tick = NOW + (C.HAUL_FLEE_HOLD_TICKS or 150) + 500
  check("no trees, past the hold: still flee", G.haul_flee_hold(st, info(1, 4), q, false, false) == true)
  check("hold left 0", st._haul_flee_hold_left == 0, st._haul_flee_hold_left)
  check("trees 4, past the hold: expired", G.haul_flee_hold(st, info(4, 4), q, false, false) == false)
  check("stamp cleared", st._haul_flee_hold_until == nil, st._haul_flee_hold_until)

  local saved = C.HAUL_NO_TREES
  C.HAUL_NO_TREES = false
  st = { tick = NOW }
  G.haul_flee_hold(st, info(1, 4), h, true, false)
  st.tick = NOW + (C.HAUL_FLEE_HOLD_TICKS or 150) + 1
  check("knob off: hold expires", G.haul_flee_hold(st, info(1, 4), q, false, false) == false)
  C.HAUL_NO_TREES = saved
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
