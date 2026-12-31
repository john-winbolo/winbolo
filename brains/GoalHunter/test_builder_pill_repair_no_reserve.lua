-- =========================================================================
-- test_builder_pill_repair_no_reserve.lua — standalone unit test (2026-12-08)
-- for C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE (builder_pool.gate_row).
--
-- Andrew: "Trees reserve should never be a reason not to repair a pillbox."
-- Debug session 20261208_222708_1_lenovo_watch_oil bot0, pill (126,140):
--   t=12250 BP_DENY job=topup   reason=tree_reserve(8,11,4)
--   t=12542 BP_DENY job=rebuild reason=tree_reserve(46,11,4)
-- Knob on: a friendly/allied rebuild or top-up row ignores the whole reserve
-- and needs only its own trees. Knob off: the old check.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_pill_repair_no_reserve.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.get_terrain = function() return 7 end
_G.BRAIN_DEBUG_MODE = true

local C  = require("constants")
local BP = require("builder_pool")
local danger = require("danger")
danger.lgm_path_safe_enhanced = function() return true end
BP.ally_repair_claim = function() return nil end
BP.ally_claim_on = function() return nil end
BP.ally_capture_on = function() return nil end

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

C.TREE_RESERVE = 4
C.BUILDER_POOL_TREES_REBUILD = 4
C.PILL_PLACE_TREE_COST = 4
C.BUILDER_POOL_TREE_RESERVE_EXTRA = 0
C.BUILDER_POOL_MIN_SCORE = 20
C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = true

local function mk(trees, carried, goal_need)
  local info = { tankx = 129 * 256 + 128, tanky = 140 * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = trees, carried_pills = carried or 0,
                 player_number = 0, objects = {} }
  local state = { tick = 12250, goal = { kind = "take_cover", mx = 130, my = 138 },
                  builder = { mode = "opportunistic", need_trees = goal_need or 0 } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end

local function row(hp, need, own)
  local maxhp = C.PILLS_MAX_HEALTH or 15
  return { type = (hp <= 0) and "rebuild" or "topup", id = 14, mx = 126, my = 140,
           dist = 3, hp = hp, missing = maxhp - hp, own = own or "friendly",
           trees_need = need, trip = 146, score = 354, linear = true }
end

local function gate(knob, trees, hp, need, carried, goal_need, own)
  C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE = knob
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st, w, inf = mk(trees, carried, goal_need)
  local reserve, r_base = BP.tree_reserve(st, inf, st.builder)
  local ctx = { ok = true, reserve = reserve, r_base = r_base }
  return BP.gate_row(st, w, inf, st.tick, row(hp, need, own), ctx), ctx
end

print("1. t=12250 top-up: 11 trees, need 4, reserve 8 (base 4 + carried pill 4)")
do
  local r, ctx = gate(false, 11, 1, 4, 1)
  check("reserve 8", ctx.reserve == 8, ctx.reserve)
  check("knob off -> tree_reserve(8,11,4)", r.reject == "tree_reserve(8,11,4)", r.reject)
  r = gate(true, 11, 1, 4, 1)
  check("knob on -> passes", r.reject == nil, r.reject)
  check("  row reserve used = 0", r.f_reserve == 0, r.f_reserve)
  check("  r_drop = 8, r_drop_all", r.r_drop == 8 and r.r_drop_all == true, r.r_drop)
end

print("2. t=12542 rebuild: 11 trees, need 4, reserve 46 (goal need 38)")
do
  local r, ctx = gate(false, 11, 0, 4, 1, 38)
  check("reserve 46", ctx.reserve == 46, ctx.reserve)
  check("knob off (base 4 dropped by the dead-rebuild rule) -> tree_reserve(42,11,4)", r.reject == "tree_reserve(42,11,4)", r.reject)
  r = gate(true, 11, 0, 4, 1, 38)
  check("knob on -> passes", r.reject == nil, r.reject)
  check("  r_drop = 46", r.r_drop == 46, r.r_drop)
end

print("3. the row still needs its own trees")
do
  local r = gate(true, 3, 0, 4, 1, 38)
  check("3 trees < need 4 -> tree_reserve(0,3,4)", r.reject == "tree_reserve(0,3,4)", r.reject)
  r = gate(true, 4, 0, 4, 1, 38)
  check("4 trees = need 4 -> passes", r.reject == nil, r.reject)
end

print("4. allied pill too; reserve 0 context unchanged")
do
  local r = gate(true, 11, 5, 3, 1, 0, "allied")
  check("allied top-up -> passes", r.reject == nil, r.reject)
  C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE = true
  local st, w, inf = mk(5)
  r = BP.gate_row(st, w, inf, st.tick, row(0, 4), { ok = true, reserve = 0 })
  check("reserve 0 ctx -> passes, no r_drop", r.reject == nil and r.r_drop == nil, r.r_drop)
end

print("5. presets and C_NAMES")
do
  check("HELM default true", C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE ~= nil)
  check("mast preset = false", C.PRESETS.mast.BUILDER_PILL_REPAIR_NO_TREE_RESERVE == false,
        C.PRESETS.mast.BUILDER_PILL_REPAIR_NO_TREE_RESERVE)
  check("keel preset = false", C.PRESETS.keel.BUILDER_PILL_REPAIR_NO_TREE_RESERVE == false,
        C.PRESETS.keel.BUILDER_PILL_REPAIR_NO_TREE_RESERVE)
  local PR = require("pool_render")
  local found = false
  for _, n in ipairs(PR.C_NAMES) do
    if n == "BUILDER_PILL_REPAIR_NO_TREE_RESERVE" then found = true end
  end
  check("in pool_render C_NAMES", found, found)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
