-- =========================================================================
-- test_refuel_base_stick.lua — standalone unit tests (Dec 10 2026) for
-- C.REFUEL_BASE_STICK_MARGIN (constants.lua).
--
-- The case: debug session 20261209_235434_1_helm100c_g016 bot1, brain ticks
-- 10247-10797. The refuel winner flipped between base #6 and base #14 at
-- every replan (cost gaps 2-8); the tank left base #6's pad and refuelled at
-- #14 about 600 ticks later. The fix keeps the current refuel / flee target
-- unless another base is cheaper by MORE than the margin, in both refuel
-- paths:
--   * pool 1 (build/step_eval_queue + finalize_pools);
--   * nearest_resupply_base (eval_refuel through fill_pool_cache).
-- Checks: no current target -> cheapest base; current target with a rival
-- 2, 5, 8 or 15 cheaper -> current kept, REFUEL_STICK logged; rival 16 or 25
-- cheaper -> rival; current already cheapest -> no REFUEL_STICK; margin 0
-- (the mast / keel value) -> the old pick; the kept base keeps its own cost.
-- No engine: each base has a fixed path cost (the tiles round it read the
-- cost of the nearest base), the threat grids read 0.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_refuel_base_stick.lua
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
-- C.REFUEL_TRAVEL_WEIGHT (2026-12-14) off: these cases test the margin on
-- plain costs; test_refuel_travel_single_pill.lua tests the weighted rank.
C.REFUEL_TRAVEL_WEIGHT = 1.0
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
local function pcost(state)
  local pc1 = state and state.pool_cache and state.pool_cache[1]
  return pc1 and pc1.cost or nil
end

print("knobs")
check("REFUEL_BASE_STICK_MARGIN default 15", C.REFUEL_BASE_STICK_MARGIN == 15,
      C.REFUEL_BASE_STICK_MARGIN)
check("mast preset sets REFUEL_BASE_STICK_MARGIN 0",
      C.PRESETS.mast.REFUEL_BASE_STICK_MARGIN == 0, C.PRESETS.mast.REFUEL_BASE_STICK_MARGIN)
check("keel preset sets REFUEL_BASE_STICK_MARGIN 0",
      C.PRESETS.keel.REFUEL_BASE_STICK_MARGIN == 0, C.PRESETS.keel.REFUEL_BASE_STICK_MARGIN)

local KNOB = C.REFUEL_BASE_STICK_MARGIN
for _, path in ipairs({ { "pool1", run_finalize }, { "eval_refuel", run_eval } }) do
  local pname, run = path[1], path[2]
  print(pname)
  C.REFUEL_BASE_STICK_MARGIN = KNOB

  -- 1. No current refuel goal: the cheapest base wins (#14, 5 cheaper).
  COST[6], COST[14] = 105, 100
  local st, err = run(nil)
  check(pname .. " no current target: runs", st ~= nil, err)
  check(pname .. " no current target: cheapest #14", pick(st) == 14, pick(st))
  check(pname .. " no current target: no REFUEL_STICK", not log_has("^REFUEL_STICK"),
        log_has("^REFUEL_STICK"))

  -- 2. Current #6, rival #14 cheaper by 2 / 5 / 8 / 15: #6 kept.
  for _, gap in ipairs({ 2, 5, 8, 15 }) do
    COST[6], COST[14] = 100 + gap, 100
    st, err = run(6)
    check(string.format("%s gap %d: runs", pname, gap), st ~= nil, err)
    check(string.format("%s gap %d: current #6 kept", pname, gap), pick(st) == 6, pick(st))
    local l = log_has("^REFUEL_STICK")
    if HAS_PRINT2 then
      check(string.format("%s gap %d: REFUEL_STICK keep=#6 best=#14 margin=15", pname, gap),
            l and l:find("keep=#6 ") and l:find("best=#14 ") and l:find("margin=15$"), l)
    end
  end

  -- 2b. The kept base keeps its own cost (no discount): same pool-1 cost
  --     as a run where #6 is the cheapest base at that cost.
  COST[6], COST[14] = 108, 100
  st = run(6)
  local kept = pcost(st)
  COST[6], COST[14] = 108, 200
  local st2 = run(nil)
  check(pname .. " kept base keeps its real cost", kept and pcost(st2) and
        math.abs(kept - pcost(st2)) < 1e-9, tostring(kept) .. " vs " .. tostring(pcost(st2)))

  -- 3. Rival cheaper by more than the margin (16 / 25): rival wins.
  for _, gap in ipairs({ 16, 25 }) do
    COST[6], COST[14] = 100 + gap, 100
    st = run(6)
    check(string.format("%s gap %d: rival #14 wins", pname, gap), pick(st) == 14, pick(st))
    check(string.format("%s gap %d: no REFUEL_STICK", pname, gap),
          not log_has("^REFUEL_STICK"), log_has("^REFUEL_STICK"))
  end

  -- 4. Current already cheapest: picked, no REFUEL_STICK line.
  COST[6], COST[14] = 100, 105
  st = run(6)
  check(pname .. " current cheapest: #6", pick(st) == 6, pick(st))
  check(pname .. " current cheapest: no REFUEL_STICK", not log_has("^REFUEL_STICK"),
        log_has("^REFUEL_STICK"))

  -- 5. Current #14, rival #6 cheaper by 5: #14 kept (either direction).
  COST[6], COST[14] = 100, 105
  st = run(14)
  check(pname .. " current #14, gap 5: #14 kept", pick(st) == 14, pick(st))

  -- 6. Margin 0 (the mast / keel value): the old pick, the cheapest base.
  C.REFUEL_BASE_STICK_MARGIN = 0
  for _, gap in ipairs({ 2, 5, 8 }) do
    COST[6], COST[14] = 100 + gap, 100
    st = run(6)
    check(string.format("%s margin 0, gap %d: cheapest #14 (old pick)", pname, gap),
          pick(st) == 14, pick(st))
    check(string.format("%s margin 0, gap %d: no REFUEL_STICK", pname, gap),
          not log_has("^REFUEL_STICK"), log_has("^REFUEL_STICK"))
  end
  C.REFUEL_BASE_STICK_MARGIN = KNOB
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
