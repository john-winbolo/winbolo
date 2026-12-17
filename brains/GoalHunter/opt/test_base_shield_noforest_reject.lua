-- =========================================================================
-- test_base_shield_noforest_reject.lua -- standalone unit tests
-- (2026-12-10) for C.BASE_SHIELD_NOFOREST_REJECT_TICKS (Andrew approved
-- 7 s = 350 brain ticks). Debug session 20261209_223606_9_helm100c_g010
-- bot0, 61.7 min:
--   BASE_SHIELD_SUSTAIN t=185060 give_up pad=(137,130) why=no_forest trees=0 need=3
--   REFUEL_FINALIZE t=185110 ... winner=4 cost=590 (pad (137,130) again)
-- Checks: knobs; the give-up blocks the pad 350 ticks and logs, a running
-- block is not extended, 0 = no block; both refuel paths (pool 1 and
-- nearest_resupply_base) skip the blocked current base even when it is the
-- cheapest and REFUEL_BASE_STICK_MARGIN would keep it; pool 1 drops a
-- winner priced before the block (REFUEL_BLOCKED_DROP); knob 0 = old pick.
-- Refuel harness copied from test_refuel_base_stick.lua.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_noforest_reject.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...)
    local t = {}
    for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
    LOG[#LOG + 1] = table.concat(t)
  end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
local TMX, TMY = 146, 121
-- Base #6 at (140,121), base #14 at (152,121): both 6 tiles from the tank.
local B6X, B14X, BY = 140, 152, 121
local COST = { [6] = 100, [14] = 100 }
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  if x == TMX and y == TMY then return 0 end
  local d6 = math.abs(x - B6X) + math.abs(y - BY)
  local d14 = math.abs(x - B14X) + math.abs(y - BY)
  return (d6 <= d14) and COST[6] or COST[14]
end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = _G.cpf_dijkstra_trace_path_by_kind or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end  -- grass everywhere

local C = require("constants")
local G = require("goals")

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
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

local function mkworld()
  return { tanks = {}, pills = {}, bases = {
    [6]  = { mx = B6X, my = BY, owner = "friendly", health = 90,
             armour = 90, shells = 40, last_seen = 50150 },
    [14] = { mx = B14X, my = BY, owner = "friendly", health = 90,
             armour = 90, shells = 40, last_seen = 50150 },
  } }
end
-- cur = base id of the current refuel_at_base goal (nil = no refuel goal).
local function mkstate(cur)
  local goal = { kind = "none" }
  if cur then
    local x = (cur == 6) and B6X or B14X
    goal = { kind = "refuel_at_base", mx = x, my = BY, target_id = cur }
  end
  return { tick = 50153, cost_cache = {}, armour_target = 40, shell_target = 40,
    goal = goal,
    perc = { friendly_pills_damaged = 0, attackable_pill_count = 0,
             neutral_base_count = 0, hostile_base_count = 0,
             friendly_base_count = 2, enemy_tanks = {},
             dead_neutral_pill_count = 0, threat_at_tank = 0 } }
end
local function mkinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, man_status = C.LGM_INTANK,
    trees = 5, shells = 14, mines = 0, armour = 10, player_number = 1 }
end

local function run_finalize(cur)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info, world = mkstate(cur), mkinfo(), mkworld()
  local ok, err = pcall(G.build_eval_queue, state, world, info)
  if ok then
    for _ = 1, 400 do
      ok, err = pcall(G.step_eval_queue, state, world, info)
      if not ok then break end
    end
  end
  if ok then ok, err = pcall(G.finalize_pools, state, world, info) end
  if not ok then return nil, err end
  return state
end
local function run_eval(cur)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info, world = mkstate(cur), mkinfo(), mkworld()
  local ok, err = pcall(G.fill_pool_cache, state, world, info)
  if not ok then return nil, err end
  return state
end
local function pick(state)
  local pc1 = state and state.pool_cache and state.pool_cache[1]
  return pc1 and pc1.goal and pc1.goal.target_id or nil
end

local U = require("util")
local Bld = require("builder")
local KEY6 = U.mkey(B6X, BY)

print("knobs")
check("BASE_SHIELD_NOFOREST_REJECT_TICKS default 350", C.BASE_SHIELD_NOFOREST_REJECT_TICKS == 350)
check("keel 0", C.PRESETS.keel.BASE_SHIELD_NOFOREST_REJECT_TICKS == 0)
check("mast 0", C.PRESETS.mast.BASE_SHIELD_NOFOREST_REJECT_TICKS == 0)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has BASE_SHIELD_NOFOREST_REJECT_TICKS", seen.BASE_SHIELD_NOFOREST_REJECT_TICKS)
end

print("give-up block")
do
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st = { tick = 185060 }
  local S = { bmx = 137, bmy = 130 }
  Bld.bss_no_forest_reject(st, S)
  local k = U.mkey(137, 130)
  check("pad blocked until 185410", st.blocked and st.blocked[k] == 185410, st.blocked and st.blocked[k])
  if HAS_PRINT2 then
    check("BASE_SHIELD_NOFOREST_REJECT line",
          log_has("^BASE_SHIELD_NOFOREST_REJECT t=185060 pad=%(137,130%) until=185410"), LOG[#LOG])
  end
  check("refuel_pad_blocked true", G.refuel_pad_blocked(st, 137, 130) == true)
  st.tick = 185200
  Bld.bss_no_forest_reject(st, S)
  check("running block not extended", st.blocked[k] == 185410, st.blocked[k])
  st.tick = 185410
  check("block over at 185410", G.refuel_pad_blocked(st, 137, 130) == false)
  Bld.bss_no_forest_reject(st, S)
  check("a new give-up after the block: new block", st.blocked[k] == 185760, st.blocked[k])
  C.BASE_SHIELD_NOFOREST_REJECT_TICKS = 0
  local st0 = { tick = 185060 }
  Bld.bss_no_forest_reject(st0, S)
  check("knob 0: no block", st0.blocked == nil)
  C.BASE_SHIELD_NOFOREST_REJECT_TICKS = 350
end

-- mkstate with the current base #6 blocked by a no_forest give-up.
local base_mkstate = mkstate
local BLOCK = true
mkstate = function(cur)
  local st = base_mkstate(cur)
  if BLOCK then Bld.bss_no_forest_reject(st, { bmx = B6X, bmy = BY }) end
  return st
end

for _, path in ipairs({ { "pool1", run_finalize }, { "eval_refuel", run_eval } }) do
  local pname, run = path[1], path[2]
  print(pname)
  -- #6 is the current goal and the cheapest base.
  COST[6], COST[14] = 100, 105
  BLOCK = true
  local st, err = run(6)
  check(pname .. ": runs", st ~= nil, err)
  check(pname .. ": blocked current #6 not picked, #14", pick(st) == 14, pick(st))
  check(pname .. ": no REFUEL_STICK on the blocked base", not log_has("^REFUEL_STICK"),
        log_has("^REFUEL_STICK"))
  -- Stick margin would keep #6 with #14 cheaper by 5.
  COST[6], COST[14] = 105, 100
  st = run(6)
  check(pname .. ": stick does not keep blocked #6", pick(st) == 14, pick(st))
  -- Knob 0: no block, the old pick.
  C.BASE_SHIELD_NOFOREST_REJECT_TICKS = 0
  COST[6], COST[14] = 100, 105
  st = run(6)
  check(pname .. " knob 0: old pick #6", pick(st) == 6, pick(st))
  C.BASE_SHIELD_NOFOREST_REJECT_TICKS = 350
end

print("pool1: winner priced before the block")
do
  BLOCK = false
  COST[6], COST[14] = 100, 105
  local function mid(knob)
    C.BASE_SHIELD_NOFOREST_REJECT_TICKS = knob
    for i = #LOG, 1, -1 do LOG[i] = nil end
    local state, info, world = mkstate(6), mkinfo(), mkworld()
    G.build_eval_queue(state, world, info)
    for _ = 1, 400 do G.step_eval_queue(state, world, info) end
    -- The give-up lands after #6 was priced (U.set_blocked directly, so
    -- knob 0 shows the old finalize with the same block).
    U.set_blocked(state, KEY6, state.tick + 350, "test")
    G.finalize_pools(state, world, info)
    return state
  end
  local st = mid(350)
  check("knob on: #14", pick(st) == 14, pick(st))
  if HAS_PRINT2 then
    check("knob on: REFUEL_BLOCKED_DROP base#6 next=#14",
          log_has("^REFUEL_BLOCKED_DROP t=%d+ base#6 @%(140,121%) blocked until=%d+ next=#14"),
          log_has("REFUEL_BLOCKED_DROP"))
  end
  st = mid(0)
  check("knob 0: old finalize keeps #6", pick(st) == 6, pick(st))
  check("knob 0: no REFUEL_BLOCKED_DROP", not log_has("REFUEL_BLOCKED_DROP"))
  C.BASE_SHIELD_NOFOREST_REJECT_TICKS = 350
end

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
