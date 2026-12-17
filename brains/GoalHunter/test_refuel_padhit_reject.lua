-- =========================================================================
-- test_refuel_padhit_reject.lua — standalone unit tests (2026-12-05) for
-- C.REFUEL_PADHIT_REJECT (constants.lua).
--
-- The case: debug session 20261205_025622_1_helm_vs_mast_bcb bot0,
-- t=1800-2040. Refuel picked base #7 (125,137) with live pill #14 at
-- (125,138) reaching the pad (padhit{#14 reaches: 1.0 <= 8.71}). Danger only
-- added to the cost, so the tank sat on the base at armour 0-5 for 240 ticks.
-- Andrew 2026-12-05 correction: only a live hostile/neutral pill DIRECTLY
-- BESIDE the base on a cardinal side (N/S/E/W) rejects it; a diagonal pill
-- does not; a pill farther off that still
-- reaches the pad only costs danger (the first version rejected every base
-- in fire range, so on Bob's Country Bunker HELM never refuelled).
-- With the knob on, a base with such a pill beside it is not a refuel pick,
-- in both refuel paths:
--   * pool 1 (build/step_eval_queue + finalize_pools), the cost_cache row
--     gets _reject = "padadj{...}";
--   * nearest_resupply_base (eval_refuel through fill_pool_cache), the
--     candidate gets score -1 and reject "padadj{...}".
-- Checks: hostile or neutral pill on a cardinal side -> rejected and the
-- other base is picked; diagonal pill (hostile or neutral) -> not rejected;
-- pill at distance 2, or farther but in fire range
-- -> not rejected; every base rejected -> no pick; a dead pill, a pill in a
-- tank or a friendly pill does not reject; two pills beside -> lowest id;
-- knob off gives the old pick; a neutral base beside a pill is still a
-- capture_base pick (pool 3) with the knob on.
-- No engine: path cost is 10 per Manhattan tile from the tank, the threat
-- grids read 0.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_refuel_padhit_reject.lua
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
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  return (math.abs(x - TMX) + math.abs(y - TMY)) * 10
end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
-- smart_cost_split traces the Dijkstra path (f5ca8ad06; the refuel base pick
-- calls it since cc4afc55f, Dec 15): no route without the engine.
_G.cpf_dijkstra_trace_path_by_kind = _G.cpf_dijkstra_trace_path_by_kind or function() return nil end
-- A* (the dead-pill pools ask it): no route without the engine.
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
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

-- Base #1 at (140,121), 6 tiles from the tank: the cheap one. Pill #14 one
-- tile south of it by default (opts.pmx/pmy move it). Base #2 at
-- (156,121), 10 tiles: no pill beside it.
local function mkworld(opts)
  opts = opts or {}
  local w = { tanks = {}, pills = {}, bases = {
    [1] = { mx = 140, my = 121, owner = opts.owner1 or "friendly", health = 90,
            armour = 90, shells = 40, last_seen = 50150 },
    [2] = { mx = 156, my = 121, owner = "friendly", health = 90,
            armour = 90, shells = 40, last_seen = 50150 },
  } }
  w.pills[14] = { mx = opts.pmx or 140, my = opts.pmy or 122,
                  owner = opts.pill_owner or "hostile",
                  health = opts.pill_hp or 8, in_tank = opts.in_tank }
  if opts.hit2 then
    w.pills[15] = { mx = 156, my = 122, owner = "neutral", health = 5 }
  end
  if opts.second then
    w.pills[20] = { mx = 139, my = 121, owner = "hostile", health = 8 }
  end
  return w
end
local function mkstate(neutral_bases)
  return { tick = 50153, cost_cache = {}, armour_target = 40, shell_target = 40,
    goal = { kind = "none" },
    perc = { friendly_pills_damaged = 0, attackable_pill_count = 0,
             neutral_base_count = neutral_bases or 0,
             hostile_base_count = 0, friendly_base_count = 2, enemy_tanks = {},
             dead_neutral_pill_count = 0, threat_at_tank = 0 } }
end
local function mkinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128, man_status = C.LGM_INTANK,
    trees = 5, shells = 35, mines = 0, armour = 10, player_number = 0 }
end

-- Pool 1 through the incremental queue and finalize_pools.
local function run_finalize(world, neutral_bases)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info = mkstate(neutral_bases), mkinfo()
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
-- eval_refuel (nearest_resupply_base) through fill_pool_cache.
local function run_eval(world)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info = mkstate(), mkinfo()
  local ok, err = pcall(G.fill_pool_cache, state, world, info)
  if not ok then return nil, err end
  return state
end
local function pick(state)
  local pc1 = state and state.pool_cache and state.pool_cache[1]
  return pc1 and pc1.goal and pc1.goal.target_id or nil
end

print("knobs")
check("REFUEL_PADHIT_REJECT default true", C.REFUEL_PADHIT_REJECT == true)
check("mast preset sets REFUEL_PADHIT_REJECT false",
      C.PRESETS.mast.REFUEL_PADHIT_REJECT == false)
check("keel preset sets REFUEL_PADHIT_REJECT false",
      C.PRESETS.keel.REFUEL_PADHIT_REJECT == false)

for _, path in ipairs({ { "pool1", run_finalize }, { "eval_refuel", run_eval } }) do
  local pname, run = path[1], path[2]
  print(pname)
  local KNOB = C.REFUEL_PADHIT_REJECT

  -- 1. Knob off: the old pick, the near base #1 under the pill.
  -- REFUEL_REJECT_UNSHIELDABLE (9a549e67d, Dec 11) also rejects #1 (no square
  -- beside its pad takes a wall): off here, so this block shows the pick
  -- before both rules.
  local UNSH = C.REFUEL_REJECT_UNSHIELDABLE
  C.REFUEL_PADHIT_REJECT = false
  C.REFUEL_REJECT_UNSHIELDABLE = false
  local st, err = run(mkworld())
  check(pname .. " knob off: runs", st ~= nil, err)
  check(pname .. " knob off: near padhit base #1 picked (old pick)", pick(st) == 1, pick(st))
  check(pname .. " knob off: no padadj REJECT line", not log_has("REJECT padadj"),
        log_has("REJECT padadj"))
  C.REFUEL_PADHIT_REJECT = KNOB
  C.REFUEL_REJECT_UNSHIELDABLE = UNSH

  -- 2. Knob on: hostile pill beside #1 -> #1 rejected, #2 picked.
  st, err = run(mkworld())
  check(pname .. " knob on: runs", st ~= nil, err)
  check(pname .. " hostile beside: base #2 picked", pick(st) == 2, pick(st))
  if pname == "pool1" then
    local ce = st and st.cost_cache["1:1"]
    check(pname .. " #1 row _reject padadj{#14 beside base}",
          ce and ce._reject == "padadj{#14 beside base}", ce and ce._reject)
    check(pname .. " #1 row cost INF", ce and ce.cost >= 1e29, ce and ce.cost)
  else
    if HAS_PRINT2 then
      check(pname .. " REFUEL_CAND REJECT line for #1",
            log_has("^REFUEL_CAND base#1 @%(140,121%) REJECT padadj{#14 beside base}$") ~= nil,
            LOG[1])
    end
  end

  -- 2b. Neutral pill beside -> rejected too.
  st = run(mkworld({ pill_owner = "neutral" }))
  check(pname .. " neutral beside: base #2 picked", pick(st) == 2, pick(st))
  -- 2c. Cardinal sides N/E/W (S is the default above) -> rejected.
  st = run(mkworld({ pmy = 120 }))
  check(pname .. " hostile north: base #2 picked", pick(st) == 2, pick(st))
  st = run(mkworld({ pmx = 141, pmy = 121, pill_owner = "neutral" }))
  check(pname .. " neutral east: base #2 picked", pick(st) == 2, pick(st))
  st = run(mkworld({ pmx = 139, pmy = 121 }))
  check(pname .. " hostile west: base #2 picked", pick(st) == 2, pick(st))
  -- 2c'. Diagonal neighbour -> NOT rejected (cardinal only; a blocker pill
  -- can still be built there).
  st = run(mkworld({ pmx = 141, pmy = 122 }))
  check(pname .. " hostile diagonal: #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld({ pmx = 139, pmy = 120, pill_owner = "neutral" }))
  check(pname .. " neutral diagonal: #1 picked", pick(st) == 1, pick(st))
  if pname == "pool1" then
    st = run(mkworld({ pmx = 141, pmy = 122 }))
    local ce = st and st.cost_cache["1:1"]
    check(pname .. " diagonal: #1 row has no padadj reject",
          ce and not tostring(ce._reject):find("^padadj"), ce and ce._reject)
  end
  -- 2d. Distance 2 (hostile) and 2 diagonal (neutral) -> not rejected.
  st = run(mkworld({ pmy = 123 }))
  check(pname .. " hostile at distance 2: #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld({ pmx = 142, pmy = 123, pill_owner = "neutral" }))
  check(pname .. " neutral at Chebyshev 2: #1 picked", pick(st) == 1, pick(st))
  -- 2e. In fire range but not beside (5 tiles, padhit) -> not rejected.
  st = run(mkworld({ pmy = 126 }))
  check(pname .. " hostile in fire range (5 tiles): #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld({ pmy = 126, pill_owner = "neutral" }))
  check(pname .. " neutral in fire range (5 tiles): #1 picked", pick(st) == 1, pick(st))
  -- 2f. Two pills beside -> the tag names the lowest id.
  st = run(mkworld({ second = true }))
  if pname == "pool1" then
    local ce = st and st.cost_cache["1:1"]
    check(pname .. " two beside: tag names #14", ce and ce._reject == "padadj{#14 beside base}",
          ce and ce._reject)
  else
    if HAS_PRINT2 then
      check(pname .. " two beside: line names #14",
            log_has("REJECT padadj{#14 beside base}") ~= nil, LOG[1])
    end
  end

  -- 3. Every base hit: no refuel pick.
  st, err = run(mkworld({ hit2 = true }))
  check(pname .. " all rejected: runs", st ~= nil, err)
  check(pname .. " all rejected: no refuel pick", st and pick(st) == nil, pick(st))

  -- 4. A dead pill, or a pill in a tank, does not reject.
  st = run(mkworld({ pill_hp = 0 }))
  check(pname .. " pill health 0: #1 picked", pick(st) == 1, pick(st))
  st = run(mkworld({ in_tank = true }))
  check(pname .. " pill in a tank: #1 picked", pick(st) == 1, pick(st))
  -- A friendly pill does not reject.
  st = run(mkworld({ pill_owner = "friendly" }))
  check(pname .. " friendly pill: #1 picked", pick(st) == 1, pick(st))
end

-- 5. Capture is not changed: a NEUTRAL base #1 beside the live pill is still
--    the capture_base pick (pool 3), while pool 1 rejects it as a refuel base.
print("capture_base")
do
  local st, err = run_finalize(mkworld({ owner1 = "neutral" }), 1)
  check("capture: runs", st ~= nil, err)
  local pc3 = st and st.pool_cache and st.pool_cache[3]
  check("capture: neutral padadj base #1 is the capture_base pick",
        pc3 and pc3.goal and pc3.goal.kind == "capture_base" and pc3.goal.target_id == 1,
        pc3 and pc3.goal and (tostring(pc3.goal.kind) .. "#" .. tostring(pc3.goal.target_id)))
  local ce3 = st and st.cost_cache["3:1"]
  check("capture: pool-3 row has no reject", ce3 and not ce3._reject and ce3.cost < 1e29,
        ce3 and tostring(ce3._reject) .. "/" .. tostring(ce3.cost))
  check("capture: same base rejected as a refuel pick",
        st and st.cost_cache["1:1"] and tostring(st.cost_cache["1:1"]._reject):find("^padadj") ~= nil)
  check("capture: refuel picks base #2", pick(st) == 2, pick(st))
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
