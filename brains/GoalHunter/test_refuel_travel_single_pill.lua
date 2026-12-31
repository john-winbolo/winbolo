-- =========================================================================
-- test_refuel_travel_single_pill.lua -- standalone unit tests (2026-12-14)
-- for C.REFUEL_TRAVEL_WEIGHT and C.REFUEL_SINGLE_PILL_FREE (constants.lua;
-- goals.lua M.refuel_tw, M.refuel_travel_part, M.refuel_single_pill_free,
-- nearest_resupply_base, the pool-1 branch of step_eval_queue,
-- finalize_pools; haul_avoid.lua M.flee_pick; refuel_fire_fallback.lua
-- M.shield_priced_pill).
--
-- Andrew: "can we also just weigh the travel distance a bit more in base
-- recharges, and drop the penalty we give in range of a single pill since
-- we have pretty decent wall blocker tech now?" and "if we price it too
-- high the bot won't travel to a safe base when it really does need to (no
-- close options)". Then: "if it has no builder and there's already a bunch
-- of walls it's ok to use though".
--
-- Travel weight checks:
--   * the weighted rank changes the pick: near base N (path 100, of which
--     70 is route danger) vs far base F (path 90, all travel). Plain cost:
--     F. Weighted (1.2, Andrew Dec 15): N (rank 106 vs 108). Pool 1 and
--     eval_refuel.
--   * the winner's pool row cost is its unweighted cost;
--   * a far-only base is still picked, at the same cost as with the knob off;
--   * haul flee pick: the cost tie-break uses the rank, returns the cost.
-- Single pill free checks (helper and pool 1):
--   * one pill, blocker possible: free; knob off: old price (x danger);
--   * two pills: unchanged; pill beside the base: still rejected;
--   * no blocker possible (too angry): old penalty;
--   * no builder but a wall already blocks the line: free;
--   * the route fire check leaves the free pill out.
-- Armour floor C.REFUEL_TW_SPF_MIN_ARMOUR (Andrew, Dec 15 2026: "Travel
-- weight and single pill free should both apply only for tanks with 20
-- armour or more"): armour 19 = both rules off (the pick before them),
-- armour 20 = on. Single pill free counts neutral AND enemy pills: one of
-- either is free, one neutral + one enemy is two (no free).
-- No engine: fixed path costs, threat grids stubbed.
--
-- Run from this directory with the LuaJIT built beside the game:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_refuel_travel_single_pill.lua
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
-- The REFUEL_P1 / REFUEL_FINALIZE log lines print only in debug mode.
BRAIN_DEBUG_MODE = true
local TMX, TMY = 146, 121
-- Bases: id -> position, path cost, and the route-danger part of it.
local BASES = {}
local function nearest_base(x, y)
  local bid, bd = nil, math.huge
  for id, b in pairs(BASES) do
    local d = math.abs(x - b.x) + math.abs(y - b.y)
    if d < bd or (d == bd and id < bid) then bid, bd = id, d end
  end
  return bid
end
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  if x == TMX and y == TMY then return 0 end
  local id = nearest_base(x, y)
  return id and BASES[id].cost or 1e30
end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = _G.cpf_dijkstra_trace_path_by_kind or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
local WALLS = {}
_G.get_terrain = function(x, y) return WALLS[y * 256 + x] or 7 end  -- grass
-- BSV2.exact_sim reads this global.
_G.cpf_simulate_shot_with_tanks = function() return nil end

local C = require("constants")
local G = require("goals")
local B = require("builder")
local BSV2 = require("base_shield_v2")
local HA = require("haul_avoid")
local threat = require("threat")
local cpf = require("cpathfinder")

-- The travel / route-danger split: cost and the danger part per base.
cpf.smart_cost_split = function(kind, sx, sy, dx, dy)
  local id = nearest_base(dx, dy)
  if not id then return 1e30, 0, "dij" end
  return BASES[id].cost, BASES[id].dp or 0, "dij"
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
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat, 1, true) then return LOG[i] end end
  return nil
end

local function mkworld(pills)
  local w = { tanks = {}, pills = pills or {}, bases = {} }
  for id, b in pairs(BASES) do
    w.bases[id] = { mx = b.x, my = b.y, owner = b.owner or "friendly", health = 90,
                    armour = 90, shells = 40, last_seen = 50150 }
  end
  return w
end
local function mkstate()
  return { tick = 50153, cost_cache = {}, armour_target = 40, shell_target = 40,
    goal = { kind = "none" },
    perc = { friendly_pills_damaged = 0, attackable_pill_count = 0,
             neutral_base_count = 0, hostile_base_count = 0,
             friendly_base_count = 2, enemy_tanks = {},
             dead_neutral_pill_count = 0, threat_at_tank = 0 } }
end
-- Armour 20 by default: C.REFUEL_TW_SPF_MIN_ARMOUR, the lowest armour
-- at which both rules apply.
local function mkinfo(man, trees, armour)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
    man_status = man or C.LGM_INTANK, trees = trees or 10, shells = 14, mines = 0,
    armour = armour or 20, player_number = 1 }
end

local function run_finalize(world, info)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state = mkstate()
  info = info or mkinfo()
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
local function run_eval(world, info)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state = mkstate()
  local ok, err = pcall(G.fill_pool_cache, state, world, info or mkinfo())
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
check("REFUEL_TRAVEL_WEIGHT default 1.2", C.REFUEL_TRAVEL_WEIGHT == 1.2, C.REFUEL_TRAVEL_WEIGHT)
check("REFUEL_TW_SPF_MIN_ARMOUR default 20", C.REFUEL_TW_SPF_MIN_ARMOUR == 20, C.REFUEL_TW_SPF_MIN_ARMOUR)
check("mast REFUEL_TW_SPF_MIN_ARMOUR 0", C.PRESETS.mast.REFUEL_TW_SPF_MIN_ARMOUR == 0)
check("keel REFUEL_TW_SPF_MIN_ARMOUR 0", C.PRESETS.keel.REFUEL_TW_SPF_MIN_ARMOUR == 0)
check("REFUEL_SINGLE_PILL_FREE default true", C.REFUEL_SINGLE_PILL_FREE == true)
check("mast REFUEL_TRAVEL_WEIGHT 1.0", C.PRESETS.mast.REFUEL_TRAVEL_WEIGHT == 1.0)
check("keel REFUEL_TRAVEL_WEIGHT 1.0", C.PRESETS.keel.REFUEL_TRAVEL_WEIGHT == 1.0)
check("mast REFUEL_SINGLE_PILL_FREE false", C.PRESETS.mast.REFUEL_SINGLE_PILL_FREE == false)
check("keel REFUEL_SINGLE_PILL_FREE false", C.PRESETS.keel.REFUEL_SINGLE_PILL_FREE == false)

print("refuel_tw / refuel_travel_part")
check("1.2 -> 1.2", G.refuel_tw(mkinfo()) == 1.2)
check("armour 20 -> 1.2", G.refuel_tw(mkinfo(nil, nil, 20)) == 1.2)
check("armour 19 -> off", G.refuel_tw(mkinfo(nil, nil, 19)) == nil)
check("armour 0 -> off", G.refuel_tw(mkinfo(nil, nil, 0)) == nil)
check("no info -> off", G.refuel_tw(nil) == nil)
C.REFUEL_TW_SPF_MIN_ARMOUR = 0
check("floor 0: armour 0 -> 1.2", G.refuel_tw(mkinfo(nil, nil, 0)) == 1.2)
C.REFUEL_TW_SPF_MIN_ARMOUR = 20
C.REFUEL_TRAVEL_WEIGHT = 1.0
check("1.0 -> off", G.refuel_tw(mkinfo()) == nil)
C.REFUEL_TRAVEL_WEIGHT = 0.5
check("0.5 -> off (acts as 1)", G.refuel_tw(mkinfo()) == nil)
C.REFUEL_TRAVEL_WEIGHT = 1.2
BASES = { [6] = { x = 140, y = 121, cost = 100, dp = 70 } }
local tv, dp = G.refuel_travel_part(TMX, TMY, 140, 121, 0, mkinfo(), 100)
check("travel = total - route danger", tv == 30 and dp == 70, tv)
BASES[6].dp = 500
tv = G.refuel_travel_part(TMX, TMY, 140, 121, 0, mkinfo(), 100)
check("danger part clamped to total", tv == 0, tv)
tv = G.refuel_travel_part(TMX, TMY, 140, 121, 0, mkinfo(), 1e30)
check("no path: total back", tv == 1e30, tv)

-- Near base N #6 (140,121): path 100, 70 of it route danger (travel 30).
-- Far base F #14 (160,121): path 90, all travel.
local function two_bases()
  BASES = { [6] = { x = 140, y = 121, cost = 100, dp = 70 },
            [14] = { x = 160, y = 121, cost = 90, dp = 0 } }
end
local function far_only()
  BASES = { [14] = { x = 160, y = 121, cost = 90, dp = 0 } }
end
local function near_only()
  BASES = { [6] = { x = 140, y = 121, cost = 100, dp = 70 } }
end

for _, path in ipairs({ { "pool1", run_finalize }, { "eval_refuel", run_eval } }) do
  local name, run = path[1], path[2]
  print(name .. ": weighted rank changes the pick")
  two_bases()
  C.REFUEL_TRAVEL_WEIGHT = 1.0
  local s, err = run(mkworld())
  check(name .. " knob off runs", s ~= nil, err)
  check(name .. " knob off: far #14 (cheaper cost)", pick(s) == 14, pick(s))
  C.REFUEL_TRAVEL_WEIGHT = 1.2
  s, err = run(mkworld())
  check(name .. " 1.2 runs", s ~= nil, err)
  check(name .. " 1.2: near #6 (lower rank)", pick(s) == 6, pick(s))
  local c_two = pcost(s)
  if name == "pool1" then
    if HAS_PRINT2 then
      check("pool1 REFUEL_FINALIZE has the tw rank chip",
        log_has("tw{x1.2 rank=[") ~= nil, log_has("REFUEL_FINALIZE"))
      check("pool1 REFUEL_P1 tw chip", log_has("tw{x1.2 travel 30 rank") ~= nil, log_has("REFUEL_P1"))
    end
  else
    if HAS_PRINT2 then
      check("eval REFUEL_CAND tw chip", log_has("tw{x1.2 travel 30.0 rank 106.0}") ~= nil,
        log_has("REFUEL_CAND"))
    end
  end
  print(name .. ": armour floor (REFUEL_TW_SPF_MIN_ARMOUR 20)")
  s, err = run(mkworld(), mkinfo(nil, nil, 19))
  check(name .. " armour 19 runs", s ~= nil, err)
  check(name .. " armour 19: far #14 (no weight, the old pick)", pick(s) == 14, pick(s))
  check(name .. " armour 19: no tw chip", log_has("tw{x") == nil, log_has("tw{x"))
  s, err = run(mkworld(), mkinfo(nil, nil, 20))
  check(name .. " armour 20: near #6 (weighted)", pick(s) == 6, pick(s))
  print(name .. ": winner row cost is unweighted")
  near_only()
  C.REFUEL_TRAVEL_WEIGHT = 1.0
  s = run(mkworld())
  check(name .. " cost = near-only cost with the knob off",
    c_two ~= nil and pcost(s) ~= nil and math.abs(c_two - pcost(s)) < 1e-6,
    tostring(c_two) .. " vs " .. tostring(pcost(s)))
  C.REFUEL_TRAVEL_WEIGHT = 1.2
  print(name .. ": far-only base still picked, same price")
  far_only()
  C.REFUEL_TRAVEL_WEIGHT = 1.0
  s = run(mkworld())
  local c_off = pcost(s)
  C.REFUEL_TRAVEL_WEIGHT = 1.2
  s = run(mkworld())
  check(name .. " far-only: #14 picked", pick(s) == 14, pick(s))
  check(name .. " far-only: cost unchanged",
    c_off ~= nil and pcost(s) ~= nil and math.abs(c_off - pcost(s)) < 1e-6,
    tostring(c_off) .. " vs " .. tostring(pcost(s)))
end

print("haul flee pick: cost tie-break on the rank")
do
  two_bases()
  local real_rs, real_fp = HA.route_score, HA.fire_pills
  HA.route_score = function() return 0, 0, 0 end
  HA.fire_pills = function() return {} end
  local w = mkworld()
  local cands = {
    { id = 6, score = 100, rank = 115, travel = 100 },
    { id = 14, score = 90, rank = 135, travel = 90 },
  }
  local b, bid, cost = HA.flee_pick(mkstate(), w, mkinfo(), TMX, TMY, false,
    w.bases[14], 14, 90, cands, nil, nil)
  check("flee pick #6 (rank 115 < 135)", bid == 6, bid)
  check("flee cost unweighted (100)", cost == 100, cost)
  cands[1].rank, cands[2].rank = nil, nil
  b, bid, cost = HA.flee_pick(mkstate(), w, mkinfo(), TMX, TMY, false,
    w.bases[14], 14, 90, cands, nil, nil)
  check("no rank (knob off): #14 on cost", bid == 14 and cost == 90, bid)
  HA.route_score, HA.fire_pills = real_rs, real_fp
end

-- ── single pill free ─────────────────────────────────────────────────────
-- Base #1 at (140,121). Pill #20 at (140,126), 5 tiles south: open line.
C.REFUEL_TRAVEL_WEIGHT = 1.0
local BMX, BMY = 140, 121
local PILL_K = 126 * 256 + 140
local function one_base()
  BASES = { [1] = { x = BMX, y = BMY, cost = 60, dp = 0 } }
end
local function pill20() return { mx = 140, my = 126, owner = "hostile", health = 8, anger = 0 } end
local ANGRY = false
local real_angry = BSV2.pill_angry_skip
BSV2.pill_angry_skip = function()
  if ANGRY then return true, 6, "model", 6, "model", 100 end
  return false, 100, "model"
end
local real_forests = B.bss_forests
B.bss_forests = function() return {} end
-- Shield plan stub: pill #20 gets one wall at (140,122), builder walk 40
-- gt each way (the shielded-price fixture). Case (a) adds this trip.
local real_plan = BSV2.plan
BSV2.plan = function(state, world, pill)
  if pill.mx == 140 and pill.my == 126 then
    return { { mx = 140, my = 122 } }, { v2 = true, walk = 40 }
  end
  return nil
end
local TRIP_GT = 2 * 40 + C.BSV2_ONSQUARE_GT
local TRIP = TRIP_GT / C.REPAIR_DEAD_GRASS_TICKS_PER_TILE
local real_at, real_pill_at = threat.at, threat.pill_at
local TK = BMY * 256 + BMX
local PAD_PILL = 300
threat.at = function(x, y) if y * 256 + x == TK then return PAD_PILL end return 0 end
threat.pill_at = function(x, y) if y * 256 + x == TK then return PAD_PILL end return 0 end
local function reset()
  ANGRY = false
  for k in pairs(WALLS) do WALLS[k] = nil end
  C.REFUEL_SINGLE_PILL_FREE = true
  one_base()
end
local function spf(world, info)
  return G.refuel_single_pill_free({ tick = 50000 }, world, info or mkinfo(),
    world.bases[1], TMX, TMY, 50000)
end

print("helper: one pill, builder in the tank, trees, calm")
reset()
local ok, r = spf(mkworld({ [20] = pill20() }))
check("free", ok == true, r)
check("chip", ok and r.chip:find(string.format("single_pill_free{#20 at 5.0, land wall trees=10 trip %dgt walls 1 cost %.1f}", TRIP_GT, TRIP), 1, true), ok and r.chip)
check("(a) trip cost = shielded-price trip", ok and math.abs(r.cost - TRIP) < 1e-9, ok and r.cost)
print("helper: builder out on a job")
ok = spf(mkworld({ [20] = pill20() }), mkinfo(C.LGM_MOVING))
check("free (he walks back)", ok == true, ok)
print("helper: knob off / no pill / two pills")
C.REFUEL_SINGLE_PILL_FREE = false
ok, r = spf(mkworld({ [20] = pill20() }))
check("knob off: nil", ok == nil and r == nil, ok)
C.REFUEL_SINGLE_PILL_FREE = true
local far = pill20(); far.my = 135
ok = spf(mkworld({ [20] = far }))
check("out of reach: nil", ok == nil, ok)
ok = spf(mkworld({ [20] = pill20(), [21] = { mx = 136, my = 126, owner = "neutral", health = 5 } }))
check("two pills: nil (no change)", ok == nil, ok)
print("helper: one hostile = neutral OR enemy; 2+ = no free (Andrew, Dec 15)")
local neu = pill20(); neu.owner = "neutral"
ok = spf(mkworld({ [20] = neu }))
check("one neutral pill alone: free", ok == true, ok)
ok = spf(mkworld({ [20] = pill20() }))
check("one enemy pill alone: free", ok == true, ok)
ok = spf(mkworld({ [20] = neu, [21] = { mx = 136, my = 126, owner = "hostile", health = 5 } }))
check("one neutral + one enemy = 2: nil", ok == nil, ok)
ok = spf(mkworld({ [20] = pill20(), [21] = { mx = 136, my = 126, owner = "hostile", health = 5 } }))
check("two enemy pills: nil", ok == nil, ok)
ok = spf(mkworld({ [20] = pill20(), [21] = { mx = 136, my = 126, owner = "friendly", health = 5 } }))
check("one enemy + one of ours: free (ours does not count)", ok == true, ok)
print("helper: armour floor (REFUEL_TW_SPF_MIN_ARMOUR 20)")
ok, r = spf(mkworld({ [20] = pill20() }), mkinfo(nil, nil, 19))
check("armour 19: nil, no chip", ok == nil and r == nil, ok)
ok, r = spf(mkworld({ [20] = pill20() }), mkinfo(nil, nil, 0))
check("armour 0: nil, no chip", ok == nil and r == nil, ok)
ok = spf(mkworld({ [20] = pill20() }), mkinfo(nil, nil, 20))
check("armour 20: free", ok == true, ok)
WALLS[123 * 256 + 140] = C.T_BUILDING
ok = spf(mkworld({ [20] = pill20() }), mkinfo(C.LGM_DEAD, 0, 19))
check("armour 19, walled line: still nil", ok == nil, ok)
WALLS[123 * 256 + 140] = nil
print("helper: no blocker possible")
reset(); ANGRY = true
ok, r = spf(mkworld({ [20] = pill20() }))
check("too angry: old price", ok == false and r:find("too angry", 1, true), r)
reset()
ok, r = spf(mkworld({ [20] = pill20() }), mkinfo(C.LGM_DEAD))
check("builder dead, open line: old price", ok == false and r:find("builder_dead", 1, true), r)
reset()
ok, r = spf(mkworld({ [20] = pill20() }), mkinfo(nil, 0))
check("no trees, no forest: old price", ok == false and r:find("no_wood", 1, true), r)
reset()
local w_n = mkworld({ [20] = pill20() }); w_n.bases[1].owner = "neutral"
ok, r = spf(w_n)
check("not our base: old price", ok == false and r:find("not our base", 1, true), r)
reset()
local plan_stub = BSV2.plan
BSV2.plan = function() return nil end
ok, r = spf(mkworld({ [20] = pill20() }))
check("(a) no wall plan: old price", ok == false and r:find("no wall plan", 1, true), r)
BSV2.plan = plan_stub
print("helper: no builder, a wall already blocks the line (Andrew case b)")
reset()
WALLS[123 * 256 + 140] = C.T_BUILDING
ok, r = spf(mkworld({ [20] = pill20() }), mkinfo(C.LGM_DEAD, 0))
check("walled, builder dead, no trees: free", ok == true, r)
check("walled chip", ok and r.chip:find("walled", 1, true), ok and r.chip)
check("(b) no trip cost", ok and r.cost == 0, ok and r.cost)
reset(); ANGRY = true
WALLS[123 * 256 + 140] = C.T_BUILDING
ok = spf(mkworld({ [20] = pill20() }))
check("walled: anger does not matter", ok == true, ok)

print("pool 1: free price vs old price")
local function p1(world, info)
  local s, err = run_finalize(world, info)
  local ce = s and s.cost_cache and s.cost_cache["1:1"]
  return s, ce, err
end
reset()
local s, ce, err = p1(mkworld({ [20] = pill20() }))
check("on: runs", s ~= nil, err)
check("on: picked", pick(s) == 1, pick(s))
check("on: pad pill danger off", ce and ce._dv == 0, ce and ce._dv)
check("on: no x danger", ce and ce._safe_refuel == true, ce and ce._safe_refuel)
if HAS_PRINT2 then
  check("on: P1 chip", log_has("single_pill_free{#20") ~= nil, log_has("REFUEL_P1"))
end
check("on: no x danger chip", not (log_has("REFUEL_P1") or ""):find("×danger", 1, true), log_has("REFUEL_P1"))
check("on (a): cost = raw + base + wall trip", ce and math.abs(ce.cost - (60 + C.REFUEL_BASE_COST + TRIP)) < 1e-6, ce and ce.cost)
local cost_on = ce and ce.cost
-- Old price = both rules off (the mast values); the shielded price would
-- otherwise take this calm pill.
C.REFUEL_SINGLE_PILL_FREE = false
C.REFUEL_SHIELDED_PRICE = false
s, ce = p1(mkworld({ [20] = pill20() }))
C.REFUEL_SHIELDED_PRICE = true
check("off: x danger applied", ce and not ce._safe_refuel and ce._dv == PAD_PILL, ce and ce._dv)
check("off: dearer", ce and cost_on and ce.cost > cost_on, ce and ce.cost)
local want_off = (60 + C.REFUEL_BASE_COST + PAD_PILL * C.REFUEL_DANGER_WEIGHT) * C.REFUEL_DANGER_PENALTY
check("off: old formula", ce and math.abs(ce.cost - want_off) < 1e-6, ce and ce.cost)

print("pool 1: armour 19 = the price before the rule")
reset()
s, ce = p1(mkworld({ [20] = pill20() }), mkinfo(nil, nil, 19))
local c19_on = ce and ce.cost
check("armour 19: no free chip", log_has("single_pill_free{") == nil, log_has("single_pill_free{"))
check("armour 19: no skip chip", log_has("single_pill_free_skip{") == nil, log_has("single_pill_free_skip{"))
-- With the shielded price on too, armour 19 may still get that (older)
-- price; with it off, the pad pill keeps its danger and the x penalty.
C.REFUEL_SHIELDED_PRICE = false
s, ce = p1(mkworld({ [20] = pill20() }), mkinfo(nil, nil, 19))
C.REFUEL_SHIELDED_PRICE = true
check("armour 19, shielded price off: old formula (x danger)",
  ce and not ce._safe_refuel and math.abs(ce.cost - want_off) < 1e-6, ce and ce.cost)
C.REFUEL_SINGLE_PILL_FREE = false
s, ce = p1(mkworld({ [20] = pill20() }), mkinfo(nil, nil, 19))
check("armour 19: same cost as the rule off", c19_on and ce and c19_on == ce.cost,
  tostring(c19_on) .. " vs " .. tostring(ce and ce.cost))
reset()

print("pool 1: two pills unchanged")
reset()
local two = { [20] = pill20(), [21] = { mx = 136, my = 126, owner = "neutral", health = 5, anger = 0 } }
WALLS[124 * 256 + 137] = C.T_BUILDING   -- #21 behind a wall: no unshieldable reject
WALLS[123 * 256 + 138] = C.T_BUILDING
C.REFUEL_SHIELDED_PRICE = false   -- this check is about the free rule only
s, ce = p1(mkworld(two))
local c2_on = ce and ce.cost
C.REFUEL_SINGLE_PILL_FREE = false
s, ce = p1(mkworld(two))
C.REFUEL_SHIELDED_PRICE = true
check("two pills: same cost on and off", c2_on and ce and c2_on == ce.cost and c2_on > cost_on,
  tostring(c2_on) .. " vs " .. tostring(ce and ce.cost))

print("pool 1: pill beside the base still rejected")
reset()
s, ce = p1(mkworld({ [22] = { mx = 141, my = 121, owner = "hostile", health = 8, anger = 0 } }))
check("padadj reject", ce and ce._reject ~= nil, ce and ce._reject)
check("padadj: no free chip", log_has("single_pill_free{") == nil, log_has("single_pill_free{"))
check("padadj: not picked", pick(s) == nil, pick(s))

print("pool 1: no blocker possible keeps the penalty")
reset(); ANGRY = true
s, ce = p1(mkworld({ [20] = pill20() }))
check("angry: x danger kept", ce and not ce._safe_refuel and ce._dv == PAD_PILL, ce and ce._dv)
if HAS_PRINT2 then
  check("angry: skip chip", log_has("single_pill_free_skip{#20") ~= nil, log_has("REFUEL_P1"))
end

print("pool 1: no wall plan keeps the penalty")
reset()
BSV2.plan = function() return nil end
s, ce = p1(mkworld({ [20] = pill20() }))
check("no plan: x danger kept", ce and not ce._safe_refuel and ce._dv == PAD_PILL, ce and ce._dv)
if HAS_PRINT2 then
  check("no plan: skip chip", log_has("single_pill_free_skip{#20 no wall plan}") ~= nil, log_has("REFUEL_P1"))
end
BSV2.plan = plan_stub

print("pool 1: no builder, wall blocks the line: free")
reset()
WALLS[123 * 256 + 140] = C.T_BUILDING
s, ce = p1(mkworld({ [20] = pill20() }), mkinfo(C.LGM_DEAD, 0))
check("walled + dead builder: picked", pick(s) == 1, pick(s))
check("walled + dead builder: no x danger", ce and ce._safe_refuel == true and ce._dv == 0, ce and ce._dv)
check("walled (b): cost = raw + base, no trip", ce and math.abs(ce.cost - (60 + C.REFUEL_BASE_COST)) < 1e-6, ce and ce.cost)

print("eval_refuel (nearest_resupply_base): free price, pad pill danger off")
reset()
s = run_eval(mkworld({ [20] = pill20() }))
if HAS_PRINT2 then
  check("eval: REFUEL_CAND free chip", log_has("single_pill_free{#20") ~= nil, log_has("REFUEL_CAND"))
  check("eval: padcut", log_has("padcut{-300.0") ~= nil, log_has("REFUEL_CAND"))
end

print("route fire check leaves the free pill out")
reset()
local RFF = require("refuel_fire_fallback")
local wf = mkworld({ [20] = pill20() })
local got = RFF.shield_priced_pill({}, wf, mkinfo(), { target_id = 1, mx = BMX, my = BMY }, TMX, TMY, 50000)
check("free pill returned", got == wf.pills[20], got)
C.REFUEL_SHIELDED_PRICE = false
got = RFF.shield_priced_pill({}, wf, mkinfo(nil, nil, 19), { target_id = 1, mx = BMX, my = BMY }, TMX, TMY, 50000)
C.REFUEL_SHIELDED_PRICE = true
check("armour 19: pill counted on the route (nil)", got == nil, got)
ANGRY = true
got = RFF.shield_priced_pill({}, wf, mkinfo(), { target_id = 1, mx = BMX, my = BMY }, TMX, TMY, 50000)
check("not free: nil", got == nil, got)

BSV2.pill_angry_skip, B.bss_forests, BSV2.plan = real_angry, real_forests, real_plan
threat.at, threat.pill_at = real_at, real_pill_at

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
