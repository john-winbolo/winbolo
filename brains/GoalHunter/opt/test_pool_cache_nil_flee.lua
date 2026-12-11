-- =========================================================================
-- test_pool_cache_nil_flee.lua -- standalone unit test (2026-12-10) for the
-- helm100 fleet crash (g042 lenovo, g044 i5):
--   goals.lua: attempt to index field 'pool_cache' (a nil value)
-- in goal_selection's critical flee_to_base injection. init.lua sets
-- state.pool_cache = nil on respawn and on boat loss; a tick can reach
-- goal_selection before the pools are rebuilt. The injection then read and
-- wrote state.pool_cache[1] on nil.
--   1. pool_cache nil + critical armour: pick_goal runs, picks flee_to_base.
--   2. pool_cache nil, armour fine: pick_goal runs (no injection).
--   3. pool_cache with a cheaper pool 1: the flee keeps min(40, prior).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_pool_cache_nil_flee.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

package.loaded["print2"] = setmetatable({ set_tick = function() end }, { __call = function() end })
_G.print2 = function() end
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

local C  = require("constants")
local G  = require("goals")
local AS = require("ally_state")
G.warm_ready = function() return true end
C.WSIM_ENABLED = false

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local NOW = 40000
local BID, BMX, BMY = 7, 120, 116
local function world()
  return { pills = {},
           bases = { [BID] = { mx = BMX, my = BMY, owner = "friendly",
                               armour = 90, shells = 40, mines = 40 } },
           tanks = {} }
end
local function info(armour)
  return { player_number = 0, allies = 0x5, num_players = 4, objects = {},
           tankx = 135 * 256, tanky = 116 * 256, man_x = 135 * 256, man_y = 116 * 256,
           man_status = C.LGM_INTANK, trees = 5, gun_angle = 0, angle = 0, speed = 0,
           shells = 20, mines = 0, armour = armour }
end
local function state()
  return { tick = NOW, goal = { kind = "explore", mx = 140, my = 116 },
           goal_set_tick = NOW - 300, phase = "middle",
           perc = { enemy_tanks = {}, friendly_pills_damaged = 0, attackable_pill_count = 0,
                    neutral_base_count = 0, hostile_base_count = 0,
                    friendly_base_count = 1, dead_neutral_pill_count = 0,
                    threat_at_tank = 0 },
           cost_cache = {}, builder = {}, blocked = {}, history = {},
           armour_target = 40, shell_target = 20 }
end
local function run(st, armour)
  AS.init()
  local saved = C.CRITICAL_FLEE_ENABLED
  C.CRITICAL_FLEE_ENABLED = true
  local ok, res = pcall(G.pick_goal, st, world(), info(armour), false)
  C.CRITICAL_FLEE_ENABLED = saved
  return ok, res
end

print("1. pool_cache nil + critical armour")
do
  local st = state()
  st.pool_cache = nil
  local ok, res = run(st, 1)
  check("pick_goal ran (no nil index)", ok, res)
  check("picked flee_to_base", ok and res and res.kind == "flee_to_base", ok and res and res.kind or res)
  check("flee target is the base", ok and res and res.target_id == BID, ok and res and res.target_id)
  check("pool 1 holds the flee at cost 40",
        st.pool_cache and st.pool_cache[1] and st.pool_cache[1].cost == 40,
        st.pool_cache and st.pool_cache[1] and st.pool_cache[1].cost)
end

print("2. pool_cache nil, armour fine")
do
  local st = state()
  st.pool_cache = nil
  local ok, res = run(st, 40)
  check("pick_goal ran", ok, res)
  check("no flee injected", not (ok and res and res.kind == "flee_to_base"), ok and res and res.kind)
end

print("3. pool_cache set, cheaper pool 1")
do
  local st = state()
  st.pool_cache = { [1] = { cost = 25, goal = { kind = "refuel_at_base", mx = BMX, my = BMY,
                                                target_id = BID }, desc = "refuel" } }
  local ok, res = run(st, 1)
  check("pick_goal ran", ok, res)
  check("pool 1 flee keeps min(40, 25) = 25",
        st.pool_cache[1] and st.pool_cache[1].cost == 25, st.pool_cache[1] and st.pool_cache[1].cost)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
