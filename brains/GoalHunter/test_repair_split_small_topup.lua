-- =========================================================================
-- test_repair_split_small_topup.lua — standalone unit test (Dec 10 2026) for
-- C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS (builder_pool.builder_can_repair, the
-- repair_pill split in goals.lua).
--
-- Debug session 20261209_235434_1_helm100c_g016 bot1: pill #3 sat at 12/15
-- (missing 3) from brain tick 10280 to 17643 (3.4-5.9 min). The split took
-- the tank's repair_pill row to INF ("the man can walk it"), but the builder
-- pool makes no topup row below BUILDER_POOL_TOPUP_MIN_MISSING (4), so
-- nobody repaired it. Knob on: a bots-only team keeps the tank row for a
-- pill missing less than the pool minimum. Knob off: the old hand-off.
--
-- Run from this directory:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_repair_split_small_topup.lua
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

-- ── Engine stand-ins (as test_repair_boost.lua) ──────────────────────────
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

BP.lgm_trip = function() return 50, 100, nil end
BP.front_distance = function() return 5 end
C.HUMAN_ALLY_BOOST_TEST_FORCE = false
C.REPAIR_SMALL_TOPUP = false
C.BUILDER_POOL_REPAIR_LINEAR = true
local MAXHP = C.PILLS_MAX_HEALTH or 15

-- ── 1. knob and presets ──────────────────────────────────────────────────
print("knob")
check("REPAIR_SPLIT_TOPUP_MIN_ALWAYS default true", C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS == true)
check("BUILDER_POOL_TOPUP_MIN_MISSING still 4", C.BUILDER_POOL_TOPUP_MIN_MISSING == 4)
for _, pn in ipairs({ "keel", "mast" }) do
  local p = C.PRESETS and C.PRESETS[pn]
  check(pn .. ": REPAIR_SPLIT_TOPUP_MIN_ALWAYS false",
        p and p.REPAIR_SPLIT_TOPUP_MIN_ALWAYS == false, p and p.REPAIR_SPLIT_TOPUP_MIN_ALWAYS)
end

-- ── 2. builder_can_repair, bots only ─────────────────────────────────────
print("builder_can_repair (bots only)")
local function info_at(mx, my, trees)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = 0, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = trees or 22, mines = 0,
           player_number = 1, allies = 0x3, player_bots = 0xF }
end
local function fresh_state(tick)
  return { tick = tick or 11497, perc = { enemy_tanks = {} },
           _spike = { pair = nil, watch = {}, care = {}, cool = {} } }
end
do
  local st = fresh_state()
  local inf = info_at(137, 116)                -- 7.6 tiles from the pill, as g016
  check("bots only: no human-ally boost", U.human_ally_boost(inf) == false)
  local function can(hp)
    local w = { pills = { [3] = { mx = 134, my = 123, owner = "friendly", health = hp } }, bases = {} }
    return BP.builder_can_repair(st, w, inf, w.pills[3])
  end
  C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS = true
  check("on: missing 3 -> nil (tank goal keeps it)", can(MAXHP - 3) == nil)
  local l = log_has("REPAIR_SPLIT t=%d+ pill@%(134,123%) hp=12 KEEP small_topup missing=3 min=4")
  if HAS_PRINT2 then
    check("on: KEEP log line", l ~= nil, LOG[#LOG])
  end
  local n = #LOG
  can(MAXHP - 3)
  check("on: KEEP log is edge-triggered", #LOG == n, #LOG - n)
  check("on: missing 5 -> eta (unchanged hand-off)", can(MAXHP - 5) ~= nil)
  check("on: missing 4 -> eta (at the pool minimum)", can(MAXHP - 4) ~= nil)
  check("on: dead pill -> eta (rebuild row)", can(0) ~= nil)
  C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS = false
  check("off (mast): missing 3 -> eta (old hand-off)", can(MAXHP - 3) ~= nil)
  check("off (mast): missing 5 -> eta", can(MAXHP - 5) ~= nil)
  C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS = true
end

-- ── 3. the pool-5 tank row ───────────────────────────────────────────────
print("pool 5 tank row")
local function run(hp)
  local world = { pills = {
    [3] = { mx = 134, my = 123, owner = "friendly", health = hp, last_seen = 11496 },
  }, bases = {}, tanks = {} }
  local state = { tick = 11497, cost_cache = {},
    _spike = { pair = nil, watch = {}, care = {}, cool = {} },
    perc = { friendly_pills_damaged = 1, attackable_pill_count = 0, neutral_base_count = 0,
             hostile_base_count = 0, enemy_tanks = {}, threat_at_tank = 0 } }
  local info = info_at(137, 116)
  local ok, err = pcall(G.build_eval_queue, state, world, info)
  if not ok then return nil, err end
  for _ = 1, 40 do
    ok, err = pcall(G.step_eval_queue, state, world, info)
    if not ok then return nil, err end
  end
  return state.cost_cache["5:3"], err
end
do
  local e3, err = run(MAXHP - 3)
  check("on: missing 3 -> row kept (finite)", e3 and e3.cost < 1e29, e3 and e3.cost or err)
  local e5 = run(MAXHP - 5)
  check("on: missing 5 -> row INF (pool takes it, unchanged)", e5 and e5.cost >= 1e29, e5 and e5.cost)
  C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS = false
  local o3 = run(MAXHP - 3)
  check("off (mast): missing 3 -> row INF (old rule)", o3 and o3.cost >= 1e29, o3 and o3.cost)
  C.REPAIR_SPLIT_TOPUP_MIN_ALWAYS = true
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
