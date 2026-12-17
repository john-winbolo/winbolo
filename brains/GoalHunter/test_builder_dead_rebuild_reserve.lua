-- =========================================================================
-- test_builder_dead_rebuild_reserve.lua — standalone unit test (2026-12-05)
-- for C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE (builder_pool.gate_row).
--
-- Debug session 20261205_213607_4_shakedown_bcb bot0 t=75678: a friendly
-- pill died 3 tiles away, the tank held 5 trees, the rebuild needs 4, and the
-- base TREE_RESERVE 4 refused it: BP_DENY tree_reserve(4,5,4).
--   * knob on:  a dead-pill rebuild drops the base part -> passes;
--   * knob off: the old check -> tree_reserve(4,5,4);
--   * a damaged (alive) pill top-up keeps the full reserve;
--   * a carried pill / the goal's need_trees still count.
-- No engine: the ally claim / capture tests find no ally.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_dead_rebuild_reserve.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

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
C.BUILDER_SEND_CERTAIN_DEATH_ONLY = true
-- This file tests the base-only rule; the whole-reserve rule has its own test.
C.BUILDER_PILL_REPAIR_NO_TREE_RESERVE = false

-- Tank at (114,125), dead pill #13 at (111,126) as in the session.
local function mk(trees, carried, goal_need)
  local info = { tankx = 114 * 256 + 128, tanky = 125 * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = trees, carried_pills = carried or 0,
                 player_number = 0, objects = {} }
  local state = { tick = 75678, goal = { kind = "take_cover", mx = 127, my = 125 },
                  builder = { mode = "opportunistic", need_trees = goal_need or 0 } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end

-- The ordinary context, built the way builder_pool's update builds it.
local function ctx_for(state, info)
  local reserve, r_base = BP.tree_reserve(state, info, state.builder)
  return { ok = true, reserve = reserve, r_base = r_base }
end

local function row(hp, own)
  local maxhp = C.PILLS_MAX_HEALTH or 15
  return { type = (hp <= 0) and "rebuild" or "topup", id = 13, mx = 111, my = 126,
           dist = 3, hp = hp, missing = maxhp - hp, own = own or "friendly",
           trees_need = (hp <= 0) and 4
                        or math.max(1, math.ceil((maxhp - hp) / 4)),
           trip = 134, score = 200, linear = true }
end

local function gate(knob, trees, hp, carried, goal_need, own)
  C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = knob
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st, w, inf = mk(trees, carried, goal_need)
  local ctx = ctx_for(st, inf)
  return BP.gate_row(st, w, inf, st.tick, row(hp, own), ctx), ctx, st, w, inf
end

print("1. dead pill, 5 trees, need 4, base reserve 4")
do
  local r, ctx = gate(true, 5, 0)
  check("reserve is base only (4)", ctx.reserve == 4 and ctx.r_base == 4, ctx.reserve)
  check("knob on -> passes", r.reject == nil, r.reject)
  check("  row reserve used = 0", r.f_reserve == 0, r.f_reserve)
  check("  r_drop = 4", r.r_drop == 4, r.r_drop)
  if HAS_PRINT2 then
    check("  BP_DEAD_REBUILD_RESERVE logged",
          log_has("^BP_DEAD_REBUILD_RESERVE t=75678 pill#13@%(111,126%) have=5 need=4"
                  .. " reserve_full=4 reserve_used=0 %(base 4 dropped%) %-> pass") ~= nil,
          LOG[1])
  end
  r = gate(false, 5, 0)
  check("knob off -> tree_reserve(4,5,4)", r.reject == "tree_reserve(4,5,4)", r.reject)
  check("  row reserve used = 4", r.f_reserve == 4, r.f_reserve)
  check("  no BP_DEAD_REBUILD_RESERVE line", log_has("^BP_DEAD_REBUILD_RESERVE") == nil, LOG[1])
  r = gate(true, 3, 0)
  check("knob on, 3 trees < need 4 -> tree_reserve(0,3,4)",
        r.reject == "tree_reserve(0,3,4)", r.reject)
  r = gate(true, 5, 0, 0, 0, "allied")
  check("allied dead pill -> passes", r.reject == nil, r.reject)
end

print("2. log once per pill while the numbers stay the same")
do
  C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = true
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local st, w, inf = mk(5)
  local ctx = ctx_for(st, inf)
  BP.gate_row(st, w, inf, st.tick, row(0), ctx)
  BP.gate_row(st, w, inf, st.tick + 1, row(0), ctx)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find("^BP_DEAD_REBUILD_RESERVE") then n = n + 1 end end
  if HAS_PRINT2 then
    check("two ticks, same numbers -> one line", n == 1, n)
  end
  inf.trees = 6
  BP.gate_row(st, w, inf, st.tick + 2, row(0), ctx)
  n = 0
  for i = 1, #LOG do if LOG[i]:find("^BP_DEAD_REBUILD_RESERVE") then n = n + 1 end end
  if HAS_PRINT2 then
    check("trees change -> a second line", n == 2, n)
  end
end

print("3. damaged (alive) pill top-up keeps the full reserve")
do
  -- hp 3: missing 12 -> need 3. 5 - 4 = 1 < 3.
  local r = gate(true, 5, 3)
  check("knob on, top-up -> tree_reserve(4,5,3)", r.reject == "tree_reserve(4,5,3)", r.reject)
  check("  no r_drop", r.r_drop == nil, r.r_drop)
  check("  no BP_DEAD_REBUILD_RESERVE line", log_has("^BP_DEAD_REBUILD_RESERVE") == nil, LOG[1])
  -- hp 11: need 1. 5 - 4 = 1 >= 1 passes either way.
  r = gate(true, 5, 11)
  check("knob on, 1-tree top-up with 5 trees -> passes", r.reject == nil, r.reject)
end

print("4. carried pill and goal need still count")
do
  local r, ctx = gate(true, 5, 0, 1)
  check("carried pill: reserve 8", ctx.reserve == 8, ctx.reserve)
  check("carried pill, 5 trees -> tree_reserve(4,5,4)", r.reject == "tree_reserve(4,5,4)", r.reject)
  if HAS_PRINT2 then
    check("  log says still_short",
          log_has("reserve_full=8 reserve_used=4 %(base 4 dropped%) %-> still_short") ~= nil, LOG[1])
  end
  r = gate(true, 8, 0, 1)
  check("carried pill, 8 trees -> passes", r.reject == nil, r.reject)
  r = gate(false, 8, 0, 1)
  check("carried pill, 8 trees, knob off -> tree_reserve(8,8,4)",
        r.reject == "tree_reserve(8,8,4)", r.reject)
  r, ctx = gate(true, 5, 0, 0, 4)
  check("goal need 4: reserve 8", ctx.reserve == 8, ctx.reserve)
  check("goal need 4, 5 trees -> tree_reserve(4,5,4)", r.reject == "tree_reserve(4,5,4)", r.reject)
end

print("5. contexts with no base part (seed / quick / forced) are unchanged")
do
  C.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = true
  local st, w, inf = mk(5)
  local r = BP.gate_row(st, w, inf, st.tick, row(0), { ok = true, reserve = 0 })
  check("reserve 0 ctx -> passes, no r_drop", r.reject == nil and r.r_drop == nil, r.reject)
end

print("6. presets")
do
  check("mast preset = false", C.PRESETS.mast.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE == false,
        C.PRESETS.mast.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE)
  check("keel preset = false", C.PRESETS.keel.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE == false,
        C.PRESETS.keel.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE)
  local PR = require("pool_render")
  local found = false
  for _, n in ipairs(PR.C_NAMES) do
    if n == "BUILDER_DEAD_REBUILD_NO_BASE_RESERVE" then found = true end
  end
  check("in pool_render C_NAMES", found, found)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
