-- =========================================================================
-- test_repair_split_fallback.lua — standalone unit test (Dec 20 2026) for
-- C.REPAIR_SPLIT_FALLBACK (builder_pool.split_fallback, the per-tile repair
-- refusal record in builder_pool.update, and the repair_pill split in
-- goals.lua pool 5).
--
-- hvm23 r01_g19_chew p0 (HELM), brain t=16280: pill #15 at (123,124) at
-- 11/15, the tank at (121,117) with 14 trees and the builder aboard. The
-- split took the repair_pill row to INF (builder_can, leash 11, eta 187).
-- Then the pool denied the topup 15 times (below_min_score, trip_race,
-- out_of_leash) while p0 drove to base (126,109). Nobody repaired the pill.
-- Knob on: a soft pool refusal gives the row back to the tank goal.
--
-- Run from this directory:
--   <luajit.exe> test_repair_split_fallback.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local danger = require("danger")
local squad  = require("squad")
local ally_state = require("ally_state")
local G      = require("goals")
local BP     = require("builder_pool")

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

-- ── Engine stand-ins (as test_repair_split_small_topup.lua) ──────────────
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
danger.tank_fire_age = function() return nil, nil end
squad.blitz_shot_lines = function() return nil end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.KIND_NORMAL = 0
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
ally_state.init()

-- g19: out 143 + build 20 + back 143 (the eta on REPAIR_SPLIT was 187).
BP.lgm_trip = function() return 187, 306, nil end
BP.front_distance = function() return 5 end
C.HUMAN_ALLY_BOOST_TEST_FORCE = false
C.REPAIR_SMALL_TOPUP = false
C.BUILDER_POOL_REPAIR_LINEAR = true

local T0  = 16280               -- brain tick of the g19 REPAIR_SPLIT line
local PID = 15                  -- brain pill id (Log Viewer #16)
local PX, PY = 123, 124
local TX, TY = 121, 117

-- ── 1. knob and presets ──────────────────────────────────────────────────
print("knob")
check("REPAIR_SPLIT_FALLBACK default true", C.REPAIR_SPLIT_FALLBACK == true)
check("REPAIR_SPLIT_FALLBACK_TICKS = 150", C.REPAIR_SPLIT_FALLBACK_TICKS == 150)
for _, pn in ipairs({ "keel", "mast" }) do
  local p = C.PRESETS and C.PRESETS[pn]
  check(pn .. ": REPAIR_SPLIT_FALLBACK false",
        p and p.REPAIR_SPLIT_FALLBACK == false, p and p.REPAIR_SPLIT_FALLBACK)
end

local function info_at(mx, my, trees)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 20, shells = 16, trees = trees or 14, mines = 0,
           player_number = 0, allies = 0x3, player_bots = 0xF }
end

-- ── 2. the g19 geometry: builder_can_repair says yes ─────────────────────
print("builder_can_repair (g19 geometry)")
do
  local st = { tick = T0, perc = { enemy_tanks = {} },
               _spike = { pair = nil, watch = {}, care = {}, cool = {} } }
  local p = { mx = PX, my = PY, owner = "friendly", health = 11 }
  local inf = info_at(TX, TY)
  check("leash distance (121,117)->(123,124) inside the repair leash",
        BP.leash_dist(TX, TY, PX, PY) <= BP.repair_leash(), BP.leash_dist(TX, TY, PX, PY))
  check("builder_can_repair -> eta 187", BP.builder_can_repair(st, nil, inf, p) == 187)
end

-- ── 3. split_fallback: which refusals count ──────────────────────────────
print("split_fallback")
do
  local p = { mx = PX, my = PY }
  local function with(reason, age)
    local st = { _bp_rdeny = { [PY * 256 + PX] = {
      t = T0 - (age or 0), why = string.match(reason, "^[a-z_]+"), reason = reason } } }
    return BP.split_fallback(st, p, T0)
  end
  -- The g19 refusals, as BP_DENY printed them.
  check("below_min_score(20 < 20) -> fallback", with("below_min_score(20 < 20)") ~= nil)
  check("trip_race(p3 ...) -> fallback",
        with("trip_race(p3 danger=0.71 5/7 max=0.50 push=0.0)") ~= nil)
  check("out_of_leash (11.0 > 11) -> fallback", with("out_of_leash (11.0 > 11)") ~= nil)
  check("trip_limit(...) -> fallback", with("trip_limit(p2 L=9.0 L_max=6.0 d_min=4.0 n=0)") ~= nil)
  check("reserve(0 < trip 346) -> fallback", with("reserve(0 < trip 346)") ~= nil)
  check("unreachable -> fallback", with("unreachable") ~= nil)
  -- Hard refusals keep the old split.
  check("discovery:friendly_fire -> no fallback", with("discovery:friendly_fire") == nil)
  check("discovery:take_blocker -> no fallback", with("discovery:take_blocker") == nil)
  check("ally_repairing -> no fallback", with("ally_repairing (p1 eta 80t)") == nil)
  check("tree_reserve -> no fallback", with("tree_reserve(8,3,1)") == nil)
  check("enemy_keepout -> no fallback", with("enemy_keepout(p2 tank d=3.0 r=6 on=target)") == nil)
  check("pill_shot -> no fallback", with("pill_shot(pill #3 fired +4t ends +9t hit)") == nil)
  check("shell_will_hit -> no fallback", with("shell_will_hit (shell from p2 at +5t, hull)") == nil)
  -- Freshness.
  check("age 150 -> fallback", with("below_min_score(20 < 20)", 150) ~= nil)
  check("age 151 -> stale, no fallback", with("below_min_score(20 < 20)", 151) == nil)
  check("no record -> nil", BP.split_fallback({}, p, T0) == nil)
  C.REPAIR_SPLIT_FALLBACK = false
  check("knob off -> nil", with("below_min_score(20 < 20)") == nil)
  C.REPAIR_SPLIT_FALLBACK = true
end

-- ── 4. the pool-5 tank row ───────────────────────────────────────────────
print("pool 5 tank row")
local function run(rdeny)
  local world = { pills = {
    [PID] = { mx = PX, my = PY, owner = "friendly", health = 11, last_seen = T0 - 1 },
  }, bases = {}, tanks = {} }
  local state = { tick = T0, cost_cache = {}, _bp_rdeny = rdeny,
    _spike = { pair = nil, watch = {}, care = {}, cool = {} },
    perc = { friendly_pills_damaged = 1, attackable_pill_count = 0, neutral_base_count = 0,
             hostile_base_count = 0, enemy_tanks = {}, threat_at_tank = 0 } }
  local info = info_at(TX, TY)
  local ok, err = pcall(G.build_eval_queue, state, world, info)
  if not ok then return nil, err end
  for _ = 1, 40 do
    ok, err = pcall(G.step_eval_queue, state, world, info)
    if not ok then return nil, err end
  end
  return state.cost_cache["5:" .. PID], err
end
local function deny(reason, t)
  return { [PY * 256 + PX] = { t = t or (T0 - 3), why = string.match(reason, "^[a-z_]+"),
                               reason = reason } }
end
do
  local e0, err0 = run(nil)
  check("no pool refusal -> row INF (builder_can, unchanged)", e0 and e0.cost >= 1e29,
        e0 and e0.cost or err0)
  LOG = {}
  local e1, err1 = run(deny("below_min_score(20 < 20)"))
  check("below_min_score refusal -> row kept (finite)", e1 and e1.cost < 1e29, e1 and e1.cost or err1)
  if HAS_PRINT2 then
    local l = log_has("REPAIR_SPLIT_FALLBACK t=16280 pill=%(123,124%) id=15 hp=11"
                      .. " deny=below_min_score%(20 < 20%) deny_t=16277 leash=11 eta=187")
    check("REPAIR_SPLIT_FALLBACK log line", l ~= nil, LOG[#LOG])
    check("no REPAIR_SPLIT REJECT line", log_has("REPAIR_SPLIT t=%d+ pill#15.-REJECT") == nil)
  end
  local e2 = run(deny("trip_race(p3 danger=0.71 5/7 max=0.50 push=0.0)"))
  check("trip_race refusal -> row kept (finite)", e2 and e2.cost < 1e29, e2 and e2.cost)
  local e3 = run(deny("out_of_leash (11.0 > 11)"))
  check("out_of_leash refusal -> row kept (finite)", e3 and e3.cost < 1e29, e3 and e3.cost)
  local e4 = run(deny("discovery:friendly_fire"))
  check("friendly_fire refusal -> row INF (hard, old split)", e4 and e4.cost >= 1e29, e4 and e4.cost)
  local e5 = run(deny("below_min_score(20 < 20)", T0 - 200))
  check("stale refusal (200 ticks) -> row INF", e5 and e5.cost >= 1e29, e5 and e5.cost)
  C.REPAIR_SPLIT_FALLBACK = false
  local o1 = run(deny("below_min_score(20 < 20)"))
  check("knob off (mast): refusal -> row INF (old split)", o1 and o1.cost >= 1e29, o1 and o1.cost)
  C.REPAIR_SPLIT_FALLBACK = true
end

-- ── 5. the record: builder_pool.update notes a refused repair row ────────
-- The pool runs for real here, at the g19 geometry. The pill is 11/15
-- (missing 4, a topup row); the trip is the g19 one with the walk back to
-- the base (out 143, build 20, back 239 = 402): score 120 - 0.25 x 402 =
-- 19.5, below BUILDER_POOL_MIN_SCORE 20.
print("pool record (builder_pool.update)")
do
  BP.lgm_trip = function() return 143, 402, nil end
  local world = { pills = {
    [PID] = { mx = PX, my = PY, owner = "friendly", health = 11, last_seen = T0 - 1 },
  }, bases = {}, tanks = {} }
  local state = { tick = T0, _spike = { pair = nil, watch = {}, care = {}, cool = {} },
                  goal = { kind = "refuel_at_base", mx = 126, my = 109 },
                  builder = { mode = "opportunistic" },
                  perc = { enemy_tanks = {}, threat_at_tank = 0 } }
  local info = info_at(TX, TY)
  local ok, err = pcall(BP.update, state, world, info, T0)
  if not ok then
    check("builder_pool.update runs with the test stand-ins", false, err)
  else
    local rows = state._builder_pool and state._builder_pool.rows or {}
    local row
    for _, r in ipairs(rows) do if r.type == "topup" and r.mx == PX and r.my == PY then row = r end end
    check("topup row for (123,124) found", row ~= nil, #rows)
    check("topup row refused below_min_score",
          row and row.reject and row.reject:find("^below_min_score") ~= nil, row and row.reject)
    local rec = state._bp_rdeny and state._bp_rdeny[PY * 256 + PX]
    check("record kept by tile", rec and rec.why == "below_min_score" and rec.t == T0,
          rec and (rec.why .. "@" .. rec.t))
    check("split_fallback reads it", BP.split_fallback(state, world.pills[PID], T0 + 10) ~= nil)
    C.REPAIR_SPLIT_FALLBACK = false
    local st2 = { tick = T0, _spike = state._spike, goal = state.goal, perc = state.perc,
                  builder = { mode = "opportunistic" } }
    pcall(BP.update, st2, world, info, T0)
    check("knob off: no record", st2._bp_rdeny == nil)
    C.REPAIR_SPLIT_FALLBACK = true
  end
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
