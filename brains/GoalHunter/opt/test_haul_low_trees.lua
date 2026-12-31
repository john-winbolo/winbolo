-- =========================================================================
-- test_haul_low_trees.lua -- standalone unit tests (2026-12-06) for
-- C.HAUL_LOW_TREES_NO_ENGAGE (Andrew: "engaging without enough trees to
-- panic build is stupid choice").
-- Debug session 20261206_140605_1_shakedown_chew bot1 t=20447: 1 pill aboard,
-- builder in tank, trees 3 (a pill place needs 4), enemy tank #2 at 5.3.
-- Goal place_pill_strategic/seek_trees. The pool:
--   attack_tank@118,114   total=61.3  hyst=-   (attack_tank is HYST_EXEMPT)
--   place_pill_strategic  total=66.3  (incumbent; raw 40.4)
--   take_cover@125,125    total=122.7 base 10 [haul] sw=30 cmt=75
-- attack_tank won; the haul did not.
-- Wanted: carry >= 1, trees < 4, enemy tank within OFF_BUILD_THREAT_RANGE =
-- no attack_tank; the haul (take_cover / flee) wins. Trees 4: old behaviour.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_haul_low_trees.lua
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

local NOW = 20447
local TMX, TMY = 121, 119      -- our tank
local EMX, EMY = 118, 114      -- enemy tank #2, Euclidean 5.8

local function world()
  return { pills = {}, bases = {}, tanks = {} }
end
local function info(trees, carry)
  return { player_number = 1, allies = 0x5, num_players = 4, objects = {},
           tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           man_x = TMX * 256 + 128, man_y = TMY * 256 + 128,
           man_status = C.LGM_INTANK, trees = trees, gun_angle = 0, angle = 0,
           speed = 0, shells = 23, mines = 4, armour = 40,
           carried_pills = carry or 1 }
end
local function place_goal()
  return { kind = "place_pill_strategic", mx = 113, my = 111, substate = "seek_trees" }
end
local function tank_goal()
  return { kind = "attack_tank", mx = EMX, my = EMY, target_id = 2, substate = "close" }
end
local function cover_goal()
  return { kind = "take_cover", mx = 125, my = 125, _tc_trigger = "haul", _tc_margin = 15 }
end
local function state(emx, emy)
  local et = { { id = 2, mx = emx or EMX, my = emy or EMY, dist = 8 } }
  return { tick = NOW, goal = place_goal(), goal_set_tick = NOW - 2000,
           perc = { enemy_tanks = et, nearest_hostile_tank = { dist = 8 } } }
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("HAUL_LOW_TREES_NO_ENGAGE default true", C.HAUL_LOW_TREES_NO_ENGAGE == true)
check("keel = false", C.PRESETS.keel.HAUL_LOW_TREES_NO_ENGAGE == false)
check("mast = false", C.PRESETS.mast.HAUL_LOW_TREES_NO_ENGAGE == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has HAUL_LOW_TREES_NO_ENGAGE", seen.HAUL_LOW_TREES_NO_ENGAGE)
end

-- ── 1. haul_low_trees / haul_flee_eval ───────────────────────────────────
print("1. haul trigger")
do
  local et, d = G.haul_low_trees(state(), info(3), TMX, TMY)
  check("trees 3, tank 5.8: rule holds", et ~= nil and et.id == 2, et)
  check("distance 5.8", d and math.abs(d - math.sqrt(34)) < 1e-6, d)
  check("trees 4: no rule", G.haul_low_trees(state(), info(4), TMX, TMY) == nil)
  check("carry 0: no rule", G.haul_low_trees(state(), info(3, 0), TMX, TMY) == nil)
  check("tank 9 squares away: no rule",
        G.haul_low_trees(state(TMX - 9, TMY), info(3), TMX, TMY) == nil)
  check("tank 8 squares away: rule", G.haul_low_trees(state(TMX - 8, TMY), info(3), TMX, TMY) ~= nil)

  LOG = {}
  local st = state()
  local h = G.haul_flee_eval(st, info(3), TMX, TMY, world())
  check("trees 3: haul triggered", h.triggered == true, h.triggered)
  check("trees 3: level >= 0.25", h.level >= 0.25, h.level)
  check("trees 3: low_trees set", h.low_trees ~= nil, h.low_trees)
  local l
  for _, s in ipairs(LOG) do if s:find("HAUL_LOW_TREES t=20447 tank=2", 1, true) then l = s end end
  if HAS_PRINT2 then
    check("HAUL_LOW_TREES logged", l ~= nil, LOG[#LOG])
  end

  h = G.haul_flee_eval(state(), info(4), TMX, TMY, world())
  check("trees 4: no low_trees", h.low_trees == nil, h.low_trees)
  check("trees 4: not triggered (no shell)", not h.triggered, h.triggered)

  local saved = C.HAUL_LOW_TREES_NO_ENGAGE
  C.HAUL_LOW_TREES_NO_ENGAGE = false
  h = G.haul_flee_eval(state(), info(3), TMX, TMY, world())
  check("knob off, trees 3: not triggered", not h.triggered, h.triggered)
  C.HAUL_LOW_TREES_NO_ENGAGE = saved
end

-- ── 2. goal_selection at t=20447 ─────────────────────────────────────────
print("2. goal_selection, t=20447")
C.WSIM_ENABLED = false
local function run(knob, trees)
  local saved = C.HAUL_LOW_TREES_NO_ENGAGE
  C.HAUL_LOW_TREES_NO_ENGAGE = knob
  local st = state()
  st.phase = "middle"
  st.cost_cache, st.builder, st.blocked, st.history = {}, {}, {}, {}
  st.perc.friendly_pills_damaged, st.perc.attackable_pill_count = 0, 0
  st.perc.neutral_base_count, st.perc.hostile_base_count = 0, 0
  st.perc.friendly_base_count, st.perc.dead_neutral_pill_count = 0, 0
  st.perc.threat_at_tank = 0
  st.armour_target, st.shell_target = 40, 20
  st.pool_cache = {
    [8]  = { cost = 40.4, goal = place_goal(), desc = "seek_trees@(113,111)" },
    [9]  = { cost = 30.7, goal = tank_goal(), desc = "attack_tank@(118,114)" },
    [14] = { cost = 10, goal = cover_goal(), desc = "take_cover@(125,125) [haul]" },
  }
  LOG = {}
  _G.BRAIN_DEBUG_MODE = true
  local ok, res = pcall(G.pick_goal, st, world(), info(trees), false)
  _G.BRAIN_DEBUG_MODE = nil
  C.HAUL_LOW_TREES_NO_ENGAGE = saved
  return ok, ok and res or {}, ok and "" or res
end
local function row(kind)
  for _, l in ipairs(LOG) do
    if l:find("] " .. kind .. "@", 1, true) and l:find("total=", 1, true) then return l end
  end
  return nil
end
do
  -- Knob off: the logged outcome, attack_tank wins.
  local ok, pick, err = run(false, 3)
  check("off: pick_goal ran", ok, err)
  check("off, trees 3: attack_tank (old rule)", pick.kind == "attack_tank", pick.kind)
  local tc = row("take_cover") or ""
  if HAS_PRINT2 then
    check("off: take_cover pays sw 30", tc:find("sw=30.0", 1, true) ~= nil, tc)
  end

  -- Knob on, trees 3: no attack_tank, the haul take_cover wins.
  ok, pick, err = run(true, 3)
  check("on: pick_goal ran", ok, err)
  check("on, trees 3: not attack_tank", pick.kind ~= "attack_tank", pick.kind)
  check("on, trees 3: take_cover (haul) wins", pick.kind == "take_cover", pick.kind)
  local at = row("attack_tank") or ""
  if HAS_PRINT2 then
    check("on: attack_tank row rejected", at:find("haul_low_trees", 1, true) ~= nil
          or at:find("total=1e+30", 1, true) ~= nil, at)
  end
  tc = row("take_cover") or ""
  if HAS_PRINT2 then
    check("on: take_cover hyst none:low_trees sw 0 cmt 0",
          tc:find("hyst=none:low_trees sw=0.0 cmt=0.0", 1, true) ~= nil, tc)
  end

  -- Knob on, trees 4: old behaviour, attack_tank wins.
  ok, pick, err = run(true, 4)
  check("on, trees 4: attack_tank (old behaviour)", pick.kind == "attack_tank", pick.kind)
  tc = row("take_cover") or ""
  if HAS_PRINT2 then
    check("on, trees 4: take_cover pays sw 30", tc:find("sw=30.0", 1, true) ~= nil, tc)
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
